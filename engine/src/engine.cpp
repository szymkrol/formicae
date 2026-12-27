// engine.cpp - lifecycle, tick pipeline, ant slots. Owner: P1 (M1).
#include "formicae/engine.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "formicae/ai.hpp"
#include "formicae/colony.hpp"
#include "formicae/combat.hpp"
#include "formicae/types.hpp"

namespace formicae {

void Metrics::resize(int species) {
    for (auto *v : {&population, &births, &kills, &deaths_combat, &deaths_hazard, &deaths_age,
                    &deaths_orphan, &deaths_starvation, &colonies_alive, &deliveries,
                    &return_steps_sum, &colonies_founded, &colonies_rebuilt})
        v->assign(species, 0);
    terrain_changes = 0;
    population_caste.assign(static_cast<size_t>(species) * MAX_CASTES, 0);
}

Engine::Engine(Config cfg) : cfg_(std::move(cfg)) {
    cfg_.apply_defaults();
    cfg_.validate();
    species_table_.build(cfg_);
    rng_.reseed(cfg_.sim_seed);
    metrics_.resize(static_cast<int>(cfg_.species.size()));
}

void Engine::initialize(const MapData &map) {
    if (map.width <= 0 || map.height <= 0)
        throw std::invalid_argument("map size must be positive");
    const size_t n = static_cast<size_t>(map.width) * map.height;
    if (map.terrain.size() != n || map.food_volume.size() != n || map.food_density.size() != n)
        throw std::invalid_argument("map arrays must have width * height elements");
    initial_map_ = map;

    grid_.allocate(map.width, map.height, static_cast<int>(cfg_.species.size()));
    grid_.terrain = map.terrain;
    grid_.food_volume = map.food_volume;
    grid_.food_density = map.food_density;
    if (cfg_.enable_heatmaps) {
        grid_.traffic.assign(grid_.cells(), 0);
        grid_.combat.assign(grid_.cells(), 0);
    } else {
        grid_.traffic.clear();
        grid_.combat.clear();
    }
    if (cfg_.paths.path_wear > 0.0f) {
        grid_.wear.assign(grid_.cells(), 0.0f);
        grid_.natural_terrain = map.terrain;
    } else {
        grid_.wear.clear();
        grid_.natural_terrain.clear();
    }
    build_derived_layers();

    diffusion_buffer_.resize(grid_.cells());
    rebuild_decay_factors();

    ants_.clear();
    ants_.reserve(static_cast<size_t>(cfg_.max_ants_total));
    free_slots_.clear();
    pending_deaths_.clear();
    next_ant_id_ = 0;
    tick_ = 0;
    rain_left_ = 0;
    activity_ = 1.0f;
    rng_.reseed(cfg_.sim_seed);
    metrics_.resize(static_cast<int>(cfg_.species.size()));
    place_hills(map.colonies);
    update_metrics();
    initialized_ = true;
}

void Engine::reset() {
    if (!initialized_)
        throw std::logic_error("engine is not initialized");
    const MapData copy = initial_map_;
    initialize(copy);
}

void Engine::build_derived_layers() {
    const int n = grid_.cells();
    for (int i = 0; i < n; ++i) {
        const TerrainDef &t = cfg_.terrain[grid_.terrain[i]];
        grid_.move_cost[i] = t.move_cost;
        grid_.evap_mod[i] = t.evap_mod;
        grid_.hazard[i] = t.hazard_damage;
        grid_.passable[i] = t.passable ? 1 : 0;
    }
}

int Engine::push_colony(int x, int y, int species, double energy) {
    ColonyRecord c{};
    c.stored_energy = energy;
    c.health = c.max_health = cfg_.colony.max_health;
    c.population = 0;
    c.x = static_cast<int16_t>(x);
    c.y = static_cast<int16_t>(y);
    c.species = static_cast<uint8_t>(species);
    c.alive = 1;
    c.hill_radius = static_cast<uint8_t>(cfg_.colony.hill_radius);
    colonies_.push_back(c);
    colony_extra_.emplace_back();
    colony_extra_.back().caste_ratio = cfg_.species[species].caste_ratio;
    metrics_.colonies_alive[species] += 1;
    return static_cast<int>(colonies_.size()) - 1;
}

void Engine::place_hills(const std::vector<MapData::Hill> &hills) {
    if (hills.size() > static_cast<size_t>(cfg_.colony.max_colonies))
        throw std::invalid_argument("map has more hills than colony.max_colonies");
    colonies_.clear();
    colony_extra_.clear();
    // Founding appends colonies during step(); reserving keeps it allocation-free (spec 3).
    colonies_.reserve(static_cast<size_t>(cfg_.colony.max_colonies));
    colony_extra_.reserve(static_cast<size_t>(cfg_.colony.max_colonies));
    const int r = cfg_.colony.hill_radius;
    for (const auto &h : hills) {
        const int idx = push_colony(h.x, h.y, h.species, cfg_.colony.initial_energy);
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx)
                if (grid_.in_bounds(h.x + dx, h.y + dy))
                    grid_.hill_id[grid_.idx(h.x + dx, h.y + dy)] = static_cast<int16_t>(idx);
    }
}

void Engine::rebuild_decay_factors() {
    const int n = grid_.cells();
    for (int c = 0; c < NUM_CHANNELS; ++c) {
        decay_factors_[c].resize(n);
        const float rho = cfg_.pheromone.decay[c] * cfg_.pheromone.decay_scale;
        for (int i = 0; i < n; ++i) {
            float f = 1.0f - rho * grid_.evap_mod[i];
            decay_factors_[c][i] = f < 0.0f ? 0.0f : f;
        }
    }
}

uint64_t Engine::step(int n) {
    if (!initialized_)
        throw std::logic_error("engine is not initialized");
    for (int k = 0; k < n; ++k) {
        climate_update();   // 0
        spawn_food_step();  // 1
        colony_phase();     // 2
        ant_phase();        // 3
        cleanup_dead();     // 4
        pheromone_update(); // 5
        path_update();      // 5b
        update_metrics();   // 6
        ++tick_;
    }
    return tick_;
}

void Engine::colony_phase() {
    for (int c = 0; c < static_cast<int>(colonies_.size()); ++c)
        if (colonies_[c].alive)
            colony_update(*this, c);
        else
            ruin_update(*this, c);
}

void Engine::ant_phase() {
    // Sequential, in place; direction alternates every tick to avoid order bias (spec section 3).
    const int count = static_cast<int>(ants_.size());
    if (tick_ % 2 == 0) {
        for (int s = 0; s < count; ++s)
            if (is_alive(ants_[s]))
                ant_update(*this, s);
    } else {
        for (int s = count - 1; s >= 0; --s)
            if (is_alive(ants_[s]))
                ant_update(*this, s);
    }
}

void Engine::cleanup_dead() {
    for (const PendingDeath &d : pending_deaths_) {
        on_ant_death(*this, d.slot, d.cause, d.killer_species);
        free_slots_.push_back(d.slot);
    }
    pending_deaths_.clear();
    if (tick_ > 0 && tick_ % 1000 == 0) {
        compact_ant_array();
    }
}

void Engine::compact_ant_array() {
    if (free_slots_.empty())
        return;

    std::sort(free_slots_.begin(), free_slots_.end(), std::greater<int>());

    for (int dead_slot : free_slots_) {
        int last_slot = static_cast<int>(ants_.size()) - 1;

        while (last_slot > dead_slot &&
               ants_[last_slot].state == static_cast<uint8_t>(AntState::Dead)) {
            ants_.pop_back();
            --last_slot;
        }

        if (last_slot <= dead_slot) {
            if (last_slot == dead_slot)
                ants_.pop_back();
            continue;
        }

        ants_[dead_slot] = ants_[last_slot];
        ants_.pop_back();

        const Ant &moved = ants_[dead_slot];
        grid_.occupancy[grid_.idx(moved.x, moved.y)] = dead_slot;
    }

    free_slots_.clear();
}

void Engine::update_metrics() {
    metrics_.tick = tick_;
    double total_vol = 0.0;
    double total_nrg = 0.0;

    const int n = grid_.cells();
    const float *vol_array = grid_.food_volume.data();
    const float *den_array = grid_.food_density.data();

    for (int i = 0; i < n; ++i) {
        const float v = vol_array[i];
        if (v > 0.0f) {
            total_vol += v;
            total_nrg += static_cast<double>(v) * static_cast<double>(den_array[i]);
        }
    }

    metrics_.food_total_volume = total_vol;
    metrics_.food_total_energy = total_nrg;
}

int Engine::spawn_ant(int colony, int caste, int cell) {
    if (grid_.occupancy[cell] != NO_ANT || !grid_.is_passable(cell))
        return -1;
    int slot;
    if (!free_slots_.empty()) {
        slot = free_slots_.back();
        free_slots_.pop_back();
    } else {
        if (static_cast<int>(ants_.size()) >= cfg_.max_ants_total)
            return -1;
        slot = static_cast<int>(ants_.size());
        ants_.emplace_back();
    }
    const ColonyRecord &col = colonies_[colony];
    Ant &a = ants_[slot];
    a = Ant{};
    a.id = next_ant_id_++;
    a.x = static_cast<int16_t>(grid_.x_of(cell));
    a.y = static_cast<int16_t>(grid_.y_of(cell));
    a.colony = static_cast<uint16_t>(colony);
    a.species = col.species;
    a.caste = static_cast<uint8_t>(caste);
    a.state = static_cast<uint8_t>(AntState::Searching);
    a.last_dir = static_cast<int8_t>(Dir::None);
    a.health = species_table_.get(a.species, a.caste).max_health;
    a.explore_timer = 0;
    a.fidelity_fail = 0;
    a.heading = 0;
    a.food_x = -1;
    a.food_y = -1;
    grid_.occupancy[cell] = slot;
    colonies_[colony].population += 1;
    colony_extra_[colony].caste_population[a.caste] += 1;
    metrics_.population[a.species] += 1;
    metrics_.population_caste[a.species * MAX_CASTES + a.caste] += 1;
    metrics_.births[a.species] += 1;
    return slot;
}

int Engine::add_colony(int x, int y, int species, double energy) {
    if (colonies_.size() >= static_cast<size_t>(cfg_.colony.max_colonies))
        return -1;
    const int idx = push_colony(x, y, species, energy);
    const int r = cfg_.colony.hill_radius;
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx)
            if (grid_.in_bounds(x + dx, y + dy)) {
                const int cell = grid_.idx(x + dx, y + dy);
                if (grid_.hill_id[cell] == NO_HILL)
                    grid_.hill_id[cell] = static_cast<int16_t>(idx);
            }
    metrics_.colonies_founded[species] += 1;
    return idx;
}

void Engine::revive_colony(int colony) {
    ColonyRecord &c = colonies_[colony];
    ColonyExtra &x = colony_extra_[colony];
    c.alive = 1;
    c.starving = 0;
    c.health = c.max_health = cfg_.colony.max_health;
    c.hill_radius = static_cast<uint8_t>(cfg_.colony.hill_radius);
    c.stored_energy = 0.0;
    const int r = cfg_.colony.hill_radius;
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx) {
            if (!grid_.in_bounds(c.x + dx, c.y + dy))
                continue;
            const int cell = grid_.idx(c.x + dx, c.y + dy);
            if (grid_.hill_id[cell] != NO_HILL || !grid_.is_passable(cell))
                continue;
            grid_.hill_id[cell] = static_cast<int16_t>(colony);
            // Survivors reclaim whatever loot is still lying on their old hill.
            c.stored_energy +=
                static_cast<double>(grid_.food_volume[cell]) * grid_.food_density[cell];
            grid_.food_volume[cell] = 0.0f;
            grid_.food_density[cell] = 0.0f;
        }
    x.spawn_cooldown = 0;
    x.recent_combat_losses = 0.0f;
    x.recent_income = x.recent_upkeep = 0.0;
    x.rebuild_timer = 0;
    x.alarm_timer = 0;
    metrics_.colonies_alive[c.species] += 1;
    metrics_.colonies_rebuilt[c.species] += 1;
}

void Engine::apply_terrain(int cell, Terrain t) {
    const TerrainDef &def = cfg_.terrain[static_cast<int>(t)];
    grid_.terrain[cell] = static_cast<uint8_t>(t);
    grid_.move_cost[cell] = def.move_cost;
    grid_.evap_mod[cell] = def.evap_mod;
    grid_.hazard[cell] = def.hazard_damage;
    grid_.passable[cell] = def.passable ? 1 : 0;
    for (int c = 0; c < NUM_CHANNELS; ++c) {
        const float f = 1.0f - cfg_.pheromone.decay[c] * cfg_.pheromone.decay_scale * def.evap_mod;
        decay_factors_[c][cell] = f < 0.0f ? 0.0f : f;
    }
}

void Engine::path_update() {
    // Wear decays and terrain changes every kPathInterval ticks; the decay factor is the one of
    // kPathInterval ticks at half-life path_wear_halflife.
    constexpr int kPathInterval = 50;
    if (grid_.wear.empty() || (tick_ + 1) % kPathInterval != 0)
        return;
    const PathParams &pp = cfg_.paths;
    const float keep = std::exp2(-static_cast<float>(kPathInterval) / pp.path_wear_halflife);
    const auto path = static_cast<uint8_t>(Terrain::Path);
    const int n = grid_.cells();
    for (int i = 0; i < n; ++i) {
        float &w = grid_.wear[i];
        w *= keep;
        const uint8_t t = grid_.terrain[i];
        if (t == path) {
            if (grid_.natural_terrain[i] != path && w < pp.path_overgrow) {
                apply_terrain(i, static_cast<Terrain>(grid_.natural_terrain[i]));
                ++metrics_.terrain_changes;
            }
        } else if (w >= pp.path_wear && grid_.hill_id[i] == NO_HILL &&
                   (t == static_cast<uint8_t>(Terrain::Grass) ||
                    t == static_cast<uint8_t>(Terrain::Sand) ||
                    t == static_cast<uint8_t>(Terrain::Mud))) {
            apply_terrain(i, Terrain::Path);
            ++metrics_.terrain_changes;
        }
    }
}

void Engine::reassign_ant(int slot, int colony) {
    Ant &a = ants_[slot];
    colonies_[a.colony].population -= 1;
    colony_extra_[a.colony].caste_population[a.caste] -= 1;
    a.colony = static_cast<uint16_t>(colony);
    colonies_[colony].population += 1;
    colony_extra_[colony].caste_population[a.caste] += 1;
}

void Engine::kill_ant(int slot, DeathCause cause, int killer_species) {
    Ant &a = ants_[slot];
    if (!is_alive(a))
        return;
    grid_.occupancy[grid_.idx(a.x, a.y)] = NO_ANT;
    colonies_[a.colony].population -= 1;
    colony_extra_[a.colony].caste_population[a.caste] -= 1;
    metrics_.population[a.species] -= 1;
    metrics_.population_caste[a.species * MAX_CASTES + a.caste] -= 1;
    // The ant keeps x, y, species, carried_* until on_ant_death() ran (pipeline step 4).
    a.state = static_cast<uint8_t>(AntState::Dead);
    pending_deaths_.push_back({slot, cause, killer_species});
}

} // namespace formicae
