// config.cpp - Config defaults and validation. Owner: P1 (M1), validation rules extended by P4
// (M0).
#include <array>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "formicae/config.hpp"

namespace formicae {

namespace {

// Terrain table order is fixed by the terrain ids of spec section 2.
constexpr std::array<const char *, 7> TERRAIN_NAMES = {"GRASS", "SAND",  "MUD",   "PATH",
                                                       "ROCK",  "WATER", "THORNS"};

std::string fmt(double v) {
    std::ostringstream out;
    out << v;
    return out.str();
}

} // namespace

void Config::apply_defaults() {
    if (terrain.empty()) {
        terrain = {
            {"GRASS", 1.0f, 1.0f, true, 0.0f},  {"SAND", 1.5f, 2.0f, true, 0.0f},
            {"MUD", 2.0f, 0.5f, true, 0.0f},    {"PATH", 0.7f, 1.2f, true, 0.0f},
            {"ROCK", 1.0f, 1.0f, false, 0.0f},  {"WATER", 1.0f, 1.0f, false, 0.0f},
            {"THORNS", 1.5f, 1.0f, true, 1.0f},
        };
    }
    castes.resize(species.size());
    for (auto &list : castes)
        if (list.empty())
            list.push_back(CasteDef{}); // STANDARD
    // Default hostility: different species are hostile, same species are allies.
    bool any = false;
    for (auto &row : hostile)
        for (bool b : row)
            any = any || b;
    if (!any)
        for (int a = 0; a < S_MAX; ++a)
            for (int b = 0; b < S_MAX; ++b)
                hostile[a][b] = (a != b);
}

void Config::validate() const {
    std::vector<std::string> problems;
    auto bad = [&](const std::string &msg) { problems.push_back(msg); };
    // Range checks written as !(in range) so that NaN is rejected as well.
    auto at_least = [&](const std::string &path, double v, double lo) {
        if (!(v >= lo) || !std::isfinite(v))
            bad(path + " must be >= " + fmt(lo));
    };
    auto above = [&](const std::string &path, double v, double lo) {
        if (!(v > lo) || !std::isfinite(v))
            bad(path + " must be > " + fmt(lo));
    };
    auto within = [&](const std::string &path, double v, double lo, double hi) {
        if (!(v >= lo && v <= hi))
            bad(path + " must be in [" + fmt(lo) + ", " + fmt(hi) + "]");
    };
    auto finite = [&](const std::string &path, double v) {
        if (!std::isfinite(v))
            bad(path + " must be a finite number");
    };

    if (species.empty() || species.size() > static_cast<size_t>(S_MAX))
        bad("species: need 1.." + std::to_string(S_MAX) + " entries, got " +
            std::to_string(species.size()));
    if (max_ants_total <= 0)
        bad("max_ants_total must be positive");

    if (terrain.size() != TERRAIN_NAMES.size())
        bad("terrain: need the 7 terrain definitions of spec section 2");
    for (size_t i = 0; i < terrain.size(); ++i) {
        const std::string path = "terrain[" + std::to_string(i) + "]";
        const TerrainDef &t = terrain[i];
        // The engine indexes this table by terrain id, so the order is fixed (spec section 2).
        if (i < TERRAIN_NAMES.size() && t.name != TERRAIN_NAMES[i])
            bad(path + ".name must be " + TERRAIN_NAMES[i] + " (terrain ids are fixed)");
        above(path + ".move_cost", t.move_cost, 0);
        at_least(path + ".evap_mod", t.evap_mod, 0);
        at_least(path + ".hazard_damage", t.hazard_damage, 0);
    }

    for (size_t i = 0; i < species.size(); ++i) {
        const std::string path = "species[" + std::to_string(i) + "]";
        const SpeciesStats &s = species[i].stats;
        if (species[i].name.empty())
            bad(path + ".name must be a non-empty string");
        above(path + ".max_health", s.max_health, 0);
        if (s.max_age < 1)
            bad(path + ".max_age must be >= 1");
        within(path + ".flee_threshold", s.flee_threshold, 0, 1);
        within(path + ".flee_ticks", s.flee_ticks, 0, 255); // stored in the u8 Ant.timer
        if (!(s.speed > 0.0f && s.speed <= 1.0f))
            bad(path + ".speed must be in (0, 1]");
        within(path + ".random_move_prob", s.random_move_prob, 0, 1);
        at_least(path + ".alpha", s.alpha, 0);
        at_least(path + ".forward_bonus", s.forward_bonus, 0);
        within(path + ".nav_beta", s.nav_beta, 0, 8);
        within(path + ".noise_damp", s.noise_damp, 0, 1);
        within(path + ".p_fid", s.p_fid, 0, 1);
        at_least(path + ".goal_beta", s.goal_beta, 0);
        within(path + ".goal_random_move_frac", s.goal_random_move_frac, 0, 1);
        within(path + ".explore_ticks", s.explore_ticks, 0, 255);
        within(path + ".food_erase_factor", s.food_erase_factor, 0, 1);
        within(path + ".food_erase_tau", s.food_erase_tau, 0, 1);
        within(path + ".food_erase_delta", s.food_erase_delta, 0, 1);
        at_least(path + ".damage", s.damage, 0);
        at_least(path + ".armor", s.armor, 0);
        within(path + ".accuracy", s.accuracy, 0, 1);
        above(path + ".cost", s.cost, 0);
        above(path + ".carry_capacity", s.carry_capacity, 0);
        at_least(path + ".a_home", s.a_home, 0);
        at_least(path + ".a_food", s.a_food, 0);
        above(path + ".trail_len_home", s.trail_len_home, 0);
        above(path + ".trail_len_food", s.trail_len_food, 0);
        finite(path + ".danger_k", s.danger_k);
        finite(path + ".danger_k_home", s.danger_k_home);
        within(path + ".orphan_loss", s.orphan_loss, 0, 1);
        at_least(path + ".lost_mult", s.lost_mult, 0);
        at_least(path + ".out_beta", s.out_beta, 0);
        at_least(path + ".fresh_k", s.fresh_k, 0);
        at_least(path + ".heading_beta", s.heading_beta, 0);
        within(path + ".heading_turn", s.heading_turn, 0, 128);

        float ratio_total = 0.0f;
        for (int c = 0; c < MAX_CASTES; ++c) {
            const float w = species[i].caste_ratio[c];
            const std::string rpath = path + ".caste_ratio[" + std::to_string(c) + "]";
            at_least(rpath, w, 0);
            if (w > 0.0f && i < castes.size() && static_cast<size_t>(c) >= castes[i].size())
                bad(rpath + " weights a caste the species does not define");
            if (w > 0.0f)
                ratio_total += w;
        }
        if (!(ratio_total > 0.0f))
            bad(path + ".caste_ratio needs at least one positive weight");

        if (i >= castes.size())
            continue;
        if (castes[i].size() > static_cast<size_t>(MAX_CASTES))
            bad(path + ".castes: at most " + std::to_string(MAX_CASTES) + " entries");
        for (size_t c = 0; c < castes[i].size(); ++c) {
            const std::string cpath = path + ".castes[" + std::to_string(c) + "]";
            const CasteDef &cd = castes[i][c];
            if (cd.name.empty())
                bad(cpath + ".name must be a non-empty string");
            at_least(cpath + ".max_health_mul", cd.max_health_mul, 0);
            at_least(cpath + ".damage_mul", cd.damage_mul, 0);
            at_least(cpath + ".armor_mul", cd.armor_mul, 0);
            at_least(cpath + ".speed_mul", cd.speed_mul, 0);
            at_least(cpath + ".carry_mul", cd.carry_mul, 0);
            at_least(cpath + ".cost_mul", cd.cost_mul, 0);
            at_least(cpath + ".a_home_mul", cd.a_home_mul, 0);
            at_least(cpath + ".a_food_mul", cd.a_food_mul, 0);
            finite(cpath + ".random_move_prob_add", cd.random_move_prob_add);
            finite(cpath + ".danger_k_add", cd.danger_k_add);
            within(cpath + ".defend_while_carrying", cd.defend_while_carrying, -1, 1);
            at_least(cpath + ".war_weight", cd.war_weight, 0);
            at_least(cpath + ".famine_weight", cd.famine_weight, 0);
            within(cpath + ".guard_share", cd.guard_share, 0, 1);
            within(cpath + ".alarm_response", cd.alarm_response, 0, 1);
        }
    }

    const PheromoneParams &p = pheromone;
    for (int c = 0; c < NUM_CHANNELS; ++c)
        within("pheromone.decay[" + std::to_string(c) + "]", p.decay[c], 0, 1);
    within("pheromone.decay_scale", p.decay_scale, 0, 10);
    within("pheromone.diffusion", p.diffusion, 0, 0.2);
    within("pheromone.cutoff", p.cutoff, 0, 1);
    within("pheromone.hit_alarm", p.hit_alarm, 0, 1);
    within("pheromone.death_alarm", p.death_alarm, 0, 1);
    within("pheromone.hazard_alarm", p.hazard_alarm, 0, 1);
    within("pheromone.home_beacon", p.home_beacon, 0, 1);
    above("pheromone.food_density_ref", p.food_density_ref, 0);
    above("pheromone.epsilon", p.epsilon, 0);
    within("pheromone.grad_beta", p.grad_beta, 0, 8);
    above("pheromone.tau_cap", p.tau_cap, 0);
    within("pheromone.tau_cap", p.tau_cap, 0, 1);

    above("movement.nav_min", movement.nav_min, 0);
    if (!(movement.nav_max >= movement.nav_min))
        bad("movement.nav_max must be >= movement.nav_min");
    above("movement.noise_tau_ref", movement.noise_tau_ref, 0);
    within("movement.nav_scale", movement.nav_scale, 0, 4);
    within("movement.noise_damp_scale", movement.noise_damp_scale, 0, 2);

    within("food.spawn_interval", food.spawn_interval, 1, 10000);
    within("food.spawn_prob", food.spawn_prob, 0, 1);
    at_least("food.max_food_cells", food.max_food_cells, 0);
    within("food.cluster_radius_min", food.cluster_radius_min, 1, 3);
    within("food.cluster_radius_max", food.cluster_radius_max, 1, 3);
    within("food.volume_min", food.volume_min, 50, 200);
    within("food.volume_max", food.volume_max, 50, 200);
    within("food.density_min", food.density_min, 10, 50);
    within("food.density_max", food.density_max, 10, 50);
    if (food.cluster_radius_min > food.cluster_radius_max)
        bad("food.cluster_radius_min must be <= food.cluster_radius_max");
    if (food.volume_min > food.volume_max)
        bad("food.volume_min must be <= food.volume_max");
    if (food.density_min > food.density_max)
        bad("food.density_min must be <= food.density_max");

    at_least("colony.hill_radius", colony.hill_radius, 0);
    if (colony.max_hill_radius() > MAX_HILL_RADIUS)
        bad("colony.hill_radius plus the number of hill_growth_population entries must be <= " +
            std::to_string(MAX_HILL_RADIUS));
    for (size_t k = 0; k < colony.hill_growth_population.size(); ++k) {
        const std::string gpath = "colony.hill_growth_population[" + std::to_string(k) + "]";
        if (colony.hill_growth_population[k] < 1)
            bad(gpath + " must be >= 1");
        if (k > 0 && colony.hill_growth_population[k] < colony.hill_growth_population[k - 1])
            bad(gpath + " must not be smaller than the previous entry");
    }
    at_least("colony.hill_growth_cost", colony.hill_growth_cost, 0);
    at_least("colony.found_energy", colony.found_energy, 0);
    above("colony.found_endowment", colony.found_endowment, 0);
    if (colony.found_energy > 0.0f && colony.found_endowment > colony.found_energy)
        bad("colony.found_endowment must be <= colony.found_energy");
    within("colony.found_cooldown", colony.found_cooldown, 0, 1000000);
    within("colony.found_min_distance", colony.found_min_distance, 1, 4096);
    within("colony.found_max_distance", colony.found_max_distance, 1, 4096);
    if (colony.found_min_distance > colony.found_max_distance)
        bad("colony.found_min_distance must be <= colony.found_max_distance");
    within("colony.found_enemy_distance", colony.found_enemy_distance, 0, 4096);
    within("colony.found_max_ticks", colony.found_max_ticks, 1, 65535); // u16 Ant.trail_age
    within("colony.max_colonies", colony.max_colonies, 1, MAX_COLONIES);
    at_least("colony.queen_income", colony.queen_income, 0);
    within("colony.rebuild_delay", colony.rebuild_delay, 0, 1000000);
    within("colony.rebuild_enemy_radius", colony.rebuild_enemy_radius, 0, 4096);

    at_least("colony.pantry_per_cell", colony.pantry_per_cell, 0);
    within("colony.guard_radius", colony.guard_radius, 1, 64);
    within("colony.guard_spacing", colony.guard_spacing, 1, 1000);
    within("colony.alarm_radius", colony.alarm_radius, 0, 4096);
    within("colony.alarm_ticks", colony.alarm_ticks, 1, 1000000);

    within("climate.year_length", climate.year_length, 0, 100000000);
    within("climate.season_food_swing", climate.season_food_swing, 0, 1);
    within("climate.winter_wither", climate.winter_wither, 0, 1);
    within("climate.day_length", climate.day_length, 0, 100000000);
    within("climate.night_activity", climate.night_activity, 0, 1);
    within("climate.rain_interval", climate.rain_interval, 0, 100000000);
    within("climate.rain_duration", climate.rain_duration, 1, 1000000);
    within("climate.rain_activity", climate.rain_activity, 0, 1);
    within("climate.rain_washout", climate.rain_washout, 0, 1);

    at_least("paths.path_wear", paths.path_wear, 0);
    at_least("paths.path_overgrow", paths.path_overgrow, 0);
    if (paths.path_wear > 0.0f && !(paths.path_overgrow < paths.path_wear))
        bad("paths.path_overgrow must be < paths.path_wear");
    above("paths.path_wear_halflife", paths.path_wear_halflife, 0);
    at_least("colony.hill_ring_health", colony.hill_ring_health, 0);
    above("colony.max_health", colony.max_health, 0);
    at_least("colony.initial_energy", colony.initial_energy, 0);
    if (colony.max_population < 1)
        bad("colony.max_population must be >= 1");
    within("colony.spawn_cooldown", colony.spawn_cooldown, 0, 255); // stored in a u8 cooldown
    above("colony.loot_density", colony.loot_density, 0);
    within("colony.upkeep_rate", colony.upkeep_rate, 0, 1);
    within("colony.starvation_loss", colony.starvation_loss, 0, 1);
    at_least("colony.upkeep_reserve_ticks", colony.upkeep_reserve_ticks, 0);
    at_least("colony.caste_adapt_tau", colony.caste_adapt_tau, 1);
    above("colony.war_ref", colony.war_ref, 0);

    if (!problems.empty()) {
        std::string msg = "invalid config:";
        for (const auto &line : problems)
            msg += "\n  " + line;
        throw std::invalid_argument(msg);
    }
}

} // namespace formicae
