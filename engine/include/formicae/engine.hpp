// engine.hpp - the simulation engine: tick pipeline, ant slots, runtime controls (spec sections 3,
// 9). Owner: P1 (M1). M2 code receives an Engine& and may only use the public API below.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "formicae/ant.hpp"
#include "formicae/colony.hpp"
#include "formicae/config.hpp"
#include "formicae/grid.hpp"
#include "formicae/rng.hpp"
#include "formicae/species.hpp"
#include "formicae/types.hpp"

namespace formicae {

// Input of Engine::initialize (spec 8.3). Arrays are row-major [H, W].
struct MapData {
    struct Hill {
        int x, y, species;
    };
    int width = 0, height = 0;
    std::vector<uint8_t> terrain;
    std::vector<float> food_volume, food_density;
    std::vector<Hill> colonies;
};

// Counters exposed as metrics() (spec 9.3). All vectors have one entry per species.
struct Metrics {
    uint64_t tick = 0;
    std::vector<int64_t> population, births, kills;
    std::vector<int64_t> deaths_combat, deaths_hazard, deaths_age, deaths_orphan,
        deaths_starvation;
    std::vector<int64_t> colonies_alive, deliveries, return_steps_sum;
    std::vector<int64_t> colonies_founded; // colonies created by founders (spec 7.8)
    std::vector<int64_t> colonies_rebuilt; // destroyed colonies rebuilt by survivors (spec 7.9)
    int64_t terrain_changes = 0;           // cells turned into or back from worn PATH (spec 2.1)
    std::vector<int64_t> population_caste; // live ants, [species * MAX_CASTES + caste] (spec 5.2)
    double food_total_volume = 0, food_total_energy = 0;
    void resize(int species);
};

class Engine {
  public:
    explicit Engine(Config cfg);

    // --- lifecycle (I1) -----------------------------------------------------------------------
    void initialize(const MapData &map); // copies the map, builds derived layers, places hills
    void reset();                        // back to the state right after initialize()
    uint64_t step(int n = 1);            // runs n ticks, returns the new tick number
    uint64_t tick() const { return tick_; }
    bool initialized() const { return initialized_; }

    // --- snapshots (spec 9.3 save/load, implemented in io.cpp) ---------------------------------
    // Binary "ANTS" snapshot of the complete state (config, RNG, layers, ants, colonies, metrics).
    // save() throws std::logic_error before initialize(), std::invalid_argument on I/O errors.
    void save(const std::string &path) const;
    // Returns the engine stored in `path`; throws std::invalid_argument for unreadable or invalid
    // files. A loaded engine continues exactly like the one that was saved.
    static Engine load(const std::string &path);
    // 64-bit fingerprint of everything a snapshot stores: equal hashes mean equal states, so
    // same-seed runs, save/load round trips and resets can be compared cheaply (spec 3).
    uint64_t state_hash() const;

    // --- runtime controls (I4); throw std::invalid_argument on bad input -----------------------
    void set_param(const std::string &name,
                   double value); // decay_scale, diffusion, food_spawn_prob, food_spawn_interval,
                                  // grad_beta, nav_scale, noise_damp_scale
    int spawn_food(int x, int y, int radius, float volume, float density); // returns cells changed
    void set_terrain(int x, int y, Terrain t);

    // --- state access (I2/I3) ------------------------------------------------------------------
    const Config &config() const { return cfg_; }
    Grid &grid() { return grid_; }
    const Grid &grid() const { return grid_; }
    std::vector<Ant> &ants() { return ants_; } // all slots; state == Dead marks free ones
    const std::vector<Ant> &ants() const { return ants_; }
    std::vector<ColonyRecord> &colonies() { return colonies_; }
    const std::vector<ColonyRecord> &colonies() const { return colonies_; }
    ColonyExtra &colony_extra(int i) { return colony_extra_[i]; }
    const ColonyExtra &colony_extra(int i) const { return colony_extra_[i]; }
    const SpeciesTable &species_table() const { return species_table_; }
    const ResolvedStats &stats_of(const Ant &a) const {
        return species_table_.get(a.species, a.caste);
    }
    Rng &rng() { return rng_; }
    Metrics &metrics() { return metrics_; }
    const Metrics &metrics() const { return metrics_; }
    bool hostile(int species_a, int species_b) const { return cfg_.hostile[species_a][species_b]; }

    // --- climate (spec 3.1) ---------------------------------------------------------------------
    float warmth() const;         // -1 midwinter .. 1 midsummer; 0 without seasons
    int season() const;           // 0 spring, 1 summer, 2 autumn, 3 winter; -1 without seasons
    float daylight() const;       // 0 midnight .. 1 noon; 1 without day and night
    bool raining() const { return rain_left_ > 0; }
    float activity() const { return activity_; } // factor on every ant's speed this tick
    float food_abundance() const;                // factor on the food spawn probability

    // --- ant and food helpers used by M2 -------------------------------------------------------
    // Creates an ant of `colony` on free cell `cell`; returns its slot or -1 (cap reached / cell
    // taken).
    int spawn_ant(int colony, int caste, int cell);
    // Marks the ant dead now (state = Dead, cell freed) and queues on_ant_death() for pipeline
    // step 4.
    void kill_ant(int slot, DeathCause cause, int killer_species = -1);
    // Appends a live colony centered on (x, y) with `energy` in store (spec 7.8); claims only
    // footprint cells that belong to no hill. Returns its index, or -1 at colony.max_colonies.
    int add_colony(int x, int y, int species, double energy);
    // Moves a live ant to another colony of its species, keeping all population counters right.
    void reassign_ant(int slot, int colony);
    // Adds food to a cell, merging density volume-weighted.
    void add_food(int cell, float volume, float density);
    void deposit(int species, Channel ch, int cell, float amount) {
        const float cap = ch == Channel::Danger ? P_MAX : cfg_.pheromone.tau_cap;
        grid_.deposit(species, static_cast<int>(ch), cell, amount, cap);
    }
    // Heatmap counters (stretch): no-ops unless enable_heatmaps is set; saturate instead of wrap.
    void count_traffic(int cell) { bump(grid_.traffic, cell); }
    // An ant entered `cell`: wears the ground toward PATH (spec 2.1); no-op when wear is off.
    void tread(int cell) {
        if (!grid_.wear.empty())
            grid_.wear[cell] += 1.0f;
    }
    // Revives destroyed colony `colony` on its old site (spec 7.9); the caller checked the site.
    void revive_colony(int colony);
    void count_hit(int cell) { bump(grid_.combat, cell); }

  private:
    struct PendingDeath {
        int slot;
        DeathCause cause;
        int killer_species;
    };

    // Pipeline steps of spec section 3.
    void climate_update();  // 0  P1: rain, activity, winter food loss (3.1)
    void wither_food();
    void spawn_food_step(); // 1  P3: dynamic food spawning (7.4)
    void colony_phase();    // 2  calls colony_update() for every live colony
    void ant_phase();       // 3  calls ant_update() for every live ant, direction alternates
    void cleanup_dead();    // 4  calls on_ant_death(), frees slots
    void compact_ant_array();
    void pheromone_update(); // 5  P1: optional diffusion, then decay
    void path_update();      // 5b P1: wear decay and worn-path terrain changes (spec 2.1)
    // Sets terrain of `cell` and every layer derived from it, including its decay factors.
    void apply_terrain(int cell, Terrain t);
    void update_metrics();   // 6

    void build_derived_layers();
    void place_hills(const std::vector<MapData::Hill> &hills);
    int push_colony(int x, int y, int species, double energy); // record + extra + counter

    void rebuild_decay_factors();
    // Writes every piece of state that a snapshot stores, in file order (io.cpp).
    template <class Archive> void write_state(Archive &ar) const;
    static void bump(std::vector<uint32_t> &layer, int cell) {
        if (!layer.empty() && layer[cell] != UINT32_MAX)
            ++layer[cell];
    }

    Config cfg_;
    Grid grid_;
    SpeciesTable species_table_;
    Rng rng_;
    Metrics metrics_;

    // Pheromone buffers
    std::vector<float> diffusion_buffer_;
    std::array<std::vector<float>, NUM_CHANNELS> decay_factors_;

    std::vector<Ant> ants_;
    std::vector<int> free_slots_;
    std::vector<PendingDeath> pending_deaths_;
    std::vector<ColonyRecord> colonies_;
    std::vector<ColonyExtra> colony_extra_;
    MapData initial_map_; // kept for reset()
    uint64_t tick_ = 0;
    uint32_t next_ant_id_ = 0;
    uint32_t rain_left_ = 0; // remaining ticks of the current shower
    float activity_ = 1.0f;  // recomputed by climate_update()
    bool initialized_ = false;
};

} // namespace formicae
