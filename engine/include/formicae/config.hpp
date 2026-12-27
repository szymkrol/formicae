// config.hpp - validated configuration structs (spec sections 5.2, 7, 11). Owner: P1 (M1);
// species/caste fields are owned by P2, colony/food fields by P3.
// The Python side loads and validates the JSON (python/antsim_ui/config.py) and passes a dict;
// bindings/module.cpp converts that dict into a Config.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "formicae/types.hpp"

namespace formicae {

struct TerrainDef {
    std::string name;
    float move_cost = 1.0f;
    float evap_mod = 1.0f;
    bool passable = true;
    float hazard_damage = 0.0f; // damage per tick to ants standing here
};

// One species' base stats (spec 5.2). Castes rescale these (see CasteDef, SpeciesTable).
struct SpeciesStats {
    // survival
    float max_health = 10;
    uint32_t max_age = 4000;
    float flee_threshold = 0.3f;
    int flee_ticks = 15;
    // movement
    float speed = 1.0f; // cells per tick, (0, 1]
    float random_move_prob = 0.10f;
    float alpha = 2.0f;
    float forward_bonus = 1.5f;
    // navigation
    float nav_beta = 1.5f;
    float noise_damp = 0.8f;
    // memory / mill mitigation
    float p_fid = 0.95f;
    float goal_beta = 2.0f;
    float goal_random_move_frac = 1.0f / 3.0f;
    int explore_ticks = 40;
    float food_erase_factor = 0.3f;
    float food_erase_tau = 0.1f;
    float food_erase_delta = 0.02f;
    bool deposit_home_while_searching = true;
    // Exploration (SEARCHING, bare ground). Defaults 0 keep legacy movement bit-identical.
    float out_beta = 0.0f;       // push away from nest
    float fresh_k = 0.0f;        // avoid own HOME pheromone
    float heading_beta = 0.0f;   // persistent heading strength
    int heading_turn = 16;       // max random turn per tick, units of 1/256 of a circle
    // combat
    float damage = 2;
    float armor = 0;
    float accuracy = 0.7f;
    bool defend_while_carrying = false;
    // economy
    float cost = 60;
    float carry_capacity = 2;
    // pheromones
    float a_home = 0.3f;
    float a_food = 0.6f;
    float trail_len_home = 600;
    float trail_len_food = 600;
    float danger_k = 0.8f;
    float danger_k_home = -0.5f;
    // colony
    float orphan_loss = 0.01f; // fraction of max_health lost per tick without a live colony
    // lost-ant threshold multiplier: 0 disables
    float lost_mult = 1.0f;
};

struct SpeciesDef {
    std::string name;
    SpeciesStats stats;
    // Spawn weights per caste for this species' colonies (spec 5.2, 7.1); STANDARD only by default.
    std::array<float, MAX_CASTES> caste_ratio{1.0f, 0.0f, 0.0f, 0.0f};
};

// A caste is a role variant inside one species (spec 5.2). Index 0 is STANDARD (all neutral).
struct CasteDef {
    std::string name = "STANDARD";
    float max_health_mul = 1, damage_mul = 1, armor_mul = 1, speed_mul = 1, carry_mul = 1,
          cost_mul = 1;
    float random_move_prob_add = 0;
    float a_home_mul = 1, a_food_mul = 1;
    float danger_k_add = 0;
    int defend_while_carrying = -1; // -1 inherit, 0 no, 1 yes
    // Adaptive spawn weights (spec 7.6): added to caste_ratio[c] scaled by the colony's war and
    // famine pressure (each in [0, 1]). 0 keeps the caste's weight fixed.
    float war_weight = 0, famine_weight = 0;
    // Defense (spec 7.11), shares in [0, 1] of this caste: ants that patrol the edge of their hill,
    // and ants that come when their colony is attacked.
    float guard_share = 0, alarm_response = 0;
};

struct PheromoneParams {
    std::array<float, NUM_CHANNELS> decay = {0.0015f, 0.001f,
                                             0.015f}; // rho per channel (HOME, FOOD, DANGER)
    float decay_scale = 1.0f;                         // runtime tunable
    float diffusion = 0.03f;                          // runtime tunable, 0 = off
    float cutoff = 0.001f;                            // values below become 0
    float hit_alarm = 0.4f;                           // DANGER deposited at a hit (both species)
    float death_alarm = 0.5f;    // DANGER deposited at a death (victim's species)
    float hazard_alarm = 0.3f;   // DANGER deposited by an ant on THORNS / while fleeing
    float home_beacon = P_MAX;   // HOME value kept on own hill cells
    float food_density_ref = 50; // D_REF
    float epsilon = 0.05f;       // floor in movement weights
    float grad_beta = 2.0f;      // gradient bias strength (0 = no bias, default 2.0)
    float tau_cap = 1.0f;        // soft cap for HOME/FOOD deposits; 1.0 = legacy hard cap
};

struct MovementParams {
    float nav_min = 0.3f;
    float nav_max = 2.0f;
    float noise_tau_ref = 0.3f;
    float nav_scale = 1.0f;        // runtime-only, not JSON
    float noise_damp_scale = 1.0f; // runtime-only, not JSON
    // Jam avoidance (stretch, spec 13.2 P2): an ant with no free cell may swap places with a
    // same-species ant heading straight at it. Off by default, so default runs are unchanged.
    bool friendly_swap = false;
};

struct FoodParams {
    int spawn_interval = 50; // runtime tunable
    float spawn_prob = 0.5f; // runtime tunable
    int max_food_cells = 2000;
    int cluster_radius_min = 1, cluster_radius_max = 3;
    float volume_min = 50, volume_max = 200;
    float density_min = 10, density_max = 50;
};

struct ColonyParams {
    int hill_radius = 2; // starting footprint is (2r+1)^2 cells
    float max_health = 1000;
    float initial_energy = 600;
    uint32_t max_population = 30000;
    int spawn_cooldown = 2;  // ticks between two spawns
    float loot_density = 25; // energy per volume unit when a colony is destroyed
    // Upkeep (spec 7.5): every tick a colony pays upkeep_rate x the spawn cost of each live ant,
    // scaled by the share of its population above upkeep_free_population (young nests live off
    // their reserves). When the store cannot pay, it is emptied and the colony starves: its ants
    // lose starvation_loss x max_health per tick. Spawning keeps upkeep_reserve_ticks of upkeep
    // in the store. upkeep_rate 0 disables upkeep.
    float upkeep_rate = 0.0f;
    float starvation_loss = 0.005f;
    uint32_t upkeep_free_population = 0;
    float upkeep_reserve_ticks = 100.0f;
    // Adaptive castes (spec 7.6): recent combat losses, income and upkeep are decaying sums with
    // time constant caste_adapt_tau ticks; war pressure is losses / (losses + war_ref).
    float caste_adapt_tau = 500.0f;
    float war_ref = 10.0f;
    // Hill growth (spec 7.7): ring k (1-based) is added once population reaches
    // hill_growth_population[k-1] and the store holds hill_growth_cost; each ring adds
    // hill_ring_health to max_health and health. Empty list = fixed footprint.
    std::vector<uint32_t> hill_growth_population;
    float hill_growth_cost = 0.0f;
    float hill_ring_health = 0.0f;
    // Colony founding (spec 7.8). A colony holding found_energy (0 = off) and at least
    // found_min_population ants sends a founder with found_endowment energy to a free site
    // found_min_distance..found_max_distance cells away, at least found_enemy_distance from
    // hostile hills; at most one founder per found_cooldown ticks, found_max_ticks of travel.
    float found_energy = 0.0f;
    float found_endowment = 1000.0f;
    uint32_t found_min_population = 200;
    int found_cooldown = 3000;
    int found_min_distance = 40;
    int found_max_distance = 120;
    int found_enemy_distance = 60;
    int found_max_ticks = 1500;
    int max_colonies = 32; // includes the map's hills
    // Recovery (spec 7.9). A queen feeds a small nest: while population < queen_income_population
    // the store gains queen_income per tick, so a nest that lost its ants can restart. A destroyed
    // colony is rebuilt on its old site by its survivors after rebuild_delay ticks, once at least
    // rebuild_min_population of its ants live (0 = never) and no hostile ant is within
    // rebuild_enemy_radius cells (Chebyshev) of the center.
    float queen_income = 0.0f;
    uint32_t queen_income_population = 20;
    uint32_t rebuild_min_population = 0;
    int rebuild_delay = 500;
    int rebuild_enemy_radius = 8;
    // Pantry (spec 7.10): a hill of half-size r holds pantry_per_cell x (2r + 1)^2 energy; a
    // delivery that does not fit is lost. 0 = unlimited.
    float pantry_per_cell = 0.0f;
    // Defense (spec 7.11). Guards (CasteDef::guard_share) patrol 1..guard_radius cells from the
    // hill, at most one per guard_spacing cells of its edge. A hit on a colony calls its defenders
    // (CasteDef::alarm_response) within alarm_radius cells (0 = off) to the spot until no hit has
    // landed there for alarm_ticks.
    int guard_radius = 2;
    int guard_spacing = 4;
    int alarm_radius = 0;
    int alarm_ticks = 60;
    int max_hill_radius() const {
        return hill_radius + static_cast<int>(hill_growth_population.size());
    }
};

// Worn paths (spec 2.1): every ant step adds 1 to the cell's wear, which halves every
// path_wear_halflife ticks. GRASS, SAND and MUD cells (not hills) whose wear reaches path_wear
// become PATH; a worn PATH whose wear falls below path_overgrow returns to its natural terrain.
// path_wear 0 disables wear.
struct PathParams {
    float path_wear = 0.0f;
    float path_overgrow = 30.0f;
    float path_wear_halflife = 3000.0f;
};

// Seasons, day and night, rain (spec 3.1). Every cycle is off while its length or interval is 0.
struct ClimateParams {
    // Year: warmth runs from 0 (tick 0, mid-spring) over 1 (midsummer) to -1 (midwinter). Food
    // spawns with probability x (1 + season_food_swing x warmth); in the cold half of the year
    // each food cell on the ground withers away with probability up to winter_wither per tick.
    int year_length = 0;
    float season_food_swing = 0.8f;
    float winter_wither = 0.0005f;
    // Day: ant speed falls from full at noon to night_activity at midnight; tick 0 is a morning.
    int day_length = 0;
    float night_activity = 0.4f;
    // Rain: showers start on average rain_interval dry ticks apart and last about rain_duration.
    // They scale ant speed by rain_activity and wash rain_washout of all pheromone away per tick.
    int rain_interval = 0;
    int rain_duration = 200;
    float rain_activity = 0.6f;
    float rain_washout = 0.01f;
};

struct Config {
    uint64_t sim_seed = 1;
    int max_ants_total = 150000;
    bool enable_heatmaps = false;    // stretch
    std::vector<TerrainDef> terrain; // indexed by Terrain id
    std::vector<SpeciesDef> species; // size <= S_MAX
    std::vector<std::vector<CasteDef>>
        castes; // [species] -> up to MAX_CASTES; empty = STANDARD only
    std::array<std::array<bool, S_MAX>, S_MAX>
        hostile{}; // hostile[a][b]; default: different species
    PheromoneParams pheromone;
    MovementParams movement;
    FoodParams food;
    ColonyParams colony;
    PathParams paths;
    ClimateParams climate;

    // Fills defaults (terrain table of spec 2, hostility matrix) for unset parts.
    void apply_defaults();
    // Throws std::invalid_argument listing every problem (bad ranges, S > S_MAX, ...).
    void validate() const;
};

} // namespace formicae
