// ai_checks.cpp - M2 AI state machine, movement and foraging regression checks. Owner: P2.
#undef NDEBUG
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

#include "formicae/ai.hpp"
#include "formicae/engine.hpp"

using namespace formicae;

namespace {

bool close(float a, float b) {
    return std::abs(a - b) < 0.00001f;
}

Config test_config() {
    Config cfg;
    cfg.species = {{"Swarmer", SpeciesStats{}}, {"Enemy", SpeciesStats{}}};
    cfg.colony.hill_radius = 0;
    cfg.colony.initial_energy = 0;
    cfg.food.spawn_prob = 0;
    cfg.pheromone.decay_scale = 0;
    cfg.pheromone.diffusion = 0.0f;
    cfg.max_ants_total = 100;
    cfg.species[0].stats.random_move_prob = 0;
    cfg.species[0].stats.accuracy = 1;
    cfg.species[0].stats.a_home = 0.04f;
    cfg.species[0].stats.a_food = 0.12f;
    cfg.species[0].stats.trail_len_home = 400.0f;
    cfg.species[0].stats.trail_len_food = 400.0f;
    cfg.species[0].stats.nav_beta = 0.0f;
    cfg.species[0].stats.noise_damp = 0.0f;
    cfg.species[0].stats.lost_mult = 0.0f;
    cfg.species[1].stats.nav_beta = 0.0f;
    cfg.species[1].stats.noise_damp = 0.0f;
    cfg.species[1].stats.lost_mult = 0.0f;
    return cfg;
}

MapData test_map(Terrain terrain = Terrain::Grass) {
    MapData m;
    m.width = m.height = 16;
    m.terrain.assign(256, static_cast<uint8_t>(terrain));
    m.food_volume.assign(256, 0);
    m.food_density.assign(256, 0);
    m.colonies = {{2, 2, 0}, {13, 13, 1}, {2, 13, 0}};
    return m;
}

int spawn(Engine &e, int x = 8, int y = 8, int colony = 0, int caste = 0) {
    const int slot = e.spawn_ant(colony, caste, e.grid().idx(x, y));
    assert(slot >= 0);
    return slot;
}

void at(const Engine &e, int slot, int x, int y) {
    assert(e.ants()[slot].x == x && e.ants()[slot].y == y);
    assert(e.grid().occupant(e.grid().idx(x, y)) == slot);
}

float pher(const Engine &e, Channel channel, int x, int y) {
    return e.grid().pher_at(0, static_cast<int>(channel), e.grid().idx(x, y));
}

void block(Engine &e, int x, int y) {
    e.set_terrain(x, y, Terrain::Rock);
}

void returning(Ant &a) {
    a.state = static_cast<uint8_t>(AntState::Returning);
    a.carried_volume = 2;
    a.carried_density = 25;
}

void test_candidates_and_backtracking() {
    Engine e(test_config());
    e.initialize(test_map());
    const int slot = spawn(e);
    Ant &a = e.ants()[slot];
    a.last_dir = static_cast<int8_t>(Dir::E);
    block(e, 8, 7);
    e.set_terrain(8, 9, Terrain::Water);
    ant_update(e, slot);
    at(e, slot, 9, 8); // reverse is excluded while forward is open
    assert(e.grid().occupant(e.grid().idx(8, 8)) == NO_ANT);
    block(e, 9, 7);
    block(e, 10, 8);
    block(e, 9, 9);
    ant_update(e, slot);
    at(e, slot, 8, 8); // reverse becomes legal in a dead end
    assert(a.last_dir == static_cast<int8_t>(Dir::W));

    block(e, 7, 8);
    const int friend_slot = spawn(e, 9, 8);
    a.move_acc = 0;
    for (int tick = 0; tick < 4; ++tick)
        ant_update(e, slot);
    at(e, slot, 8, 8);
    at(e, friend_slot, 9, 8);
    assert(a.move_acc == 2);
    assert(a.trail_age == 2); // waiting consumes neither movement points nor trail steps

    Engine edge(test_config());
    edge.initialize(test_map());
    const int corner = spawn(edge, 0, 0);
    block(edge, 1, 0);
    ant_update(edge, corner);
    at(edge, corner, 0, 1);
}

void test_hill_access() {
    Config cfg = test_config();
    cfg.hostile[1][0] = true; // species 0 is peaceful toward species 1, but cannot enter its hill
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e, 12, 13);
    block(e, 12, 12);
    block(e, 12, 14);
    ant_update(e, slot);
    at(e, slot, 11, 13);

    const int ally = spawn(e, 3, 13);
    block(e, 3, 12);
    block(e, 4, 13);
    block(e, 3, 14);
    ant_update(e, ally);
    at(e, ally, 2, 13); // another colony of the same species is friendly
    assert(e.ants()[ally].trail_age == 0);
}

void test_movement_costs() {
    Config cfg = test_config();
    cfg.species[0].stats.speed = 0.5f;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e);
    block(e, 8, 7);
    block(e, 8, 9);
    block(e, 7, 8);
    ant_update(e, slot);
    at(e, slot, 8, 8);
    assert(e.ants()[slot].move_acc == 0.5f);
    assert(e.ants()[slot].trail_age == 0 && pher(e, Channel::Home, 8, 8) == 0);
    ant_update(e, slot);
    at(e, slot, 9, 8);
    assert(e.ants()[slot].move_acc == 0);

    Engine mud(test_config());
    mud.initialize(test_map(Terrain::Mud));
    const int slow = spawn(mud);
    ant_update(mud, slow);
    at(mud, slow, 8, 8);
    ant_update(mud, slow);
    assert(mud.ants()[slow].trail_age == 1 && mud.ants()[slow].move_acc == 0);

    Engine path(test_config());
    path.initialize(test_map(Terrain::Path));
    const int fast = spawn(path);
    for (int tick = 1; tick <= 3; ++tick) {
        ant_update(path, fast);
        assert(path.ants()[fast].trail_age == tick);
        assert(close(path.ants()[fast].move_acc, 0.3f * tick));
    }
}

// Reuse one ant and sample independent decisions with a fixed RNG stream. Broad intervals check
// the specified distribution without tying the tests to individual PCG draws or rounding details.
std::array<int, 4> sample_moves(Engine &e, int slot, AntState state, int heading = -1) {
    std::array<int, 4> counts{};
    Grid &g = e.grid();
    Ant &a = e.ants()[slot];
    const int start = g.idx(8, 8);
    for (int n = 0; n < 12000; ++n) {
        g.occupancy[g.idx(a.x, a.y)] = NO_ANT;
        a.x = a.y = 8;
        g.occupancy[start] = slot;
        a.age = 0;
        a.state = static_cast<uint8_t>(state);
        a.last_dir = static_cast<int8_t>(heading);
        a.timer = 10;
        a.move_acc = 0;
        ant_update(e, slot);
        assert(a.last_dir >= 0);
        ++counts[a.last_dir];
    }
    return counts;
}

void test_movement_weights() {
    Config cfg = test_config();
    // Prevent the sampler's deposits from changing the environment under observation.
    cfg.species[0].stats.a_home = cfg.species[0].stats.a_food = 0;
    cfg.pheromone.hazard_alarm = 0;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e);
    auto counts = sample_moves(e, slot, AntState::Searching, static_cast<int>(Dir::N));
    assert(counts[2] == 0);
    assert(counts[0] > 4800 && counts[0] < 5500); // forward bonus: 3/7
    assert(counts[1] > 3100 && counts[1] < 3800);
    e.deposit(0, Channel::Food, e.grid().idx(9, 8), 0.4f);
    counts = sample_moves(e, slot, AntState::Searching, static_cast<int>(Dir::N));
    assert(counts[1] > 11400); // the example in spec 5.4 gives east about 97%

    e.deposit(0, Channel::Home, e.grid().idx(7, 8), 1);
    counts = sample_moves(e, slot, AntState::Returning);
    assert(counts[3] > 11700); // RETURNING follows HOME, not FOOD

    cfg.species[0].stats.random_move_prob = 1;
    Engine random(cfg);
    random.initialize(test_map());
    const int explorer = spawn(random);
    random.deposit(0, Channel::Food, random.grid().idx(9, 8), 1);
    counts = sample_moves(random, explorer, AntState::Searching);
    for (int count : counts)
        assert(count > 2700 && count < 3300);

    Engine other_species(test_config());
    other_species.initialize(test_map());
    const int isolated = spawn(other_species);
    other_species.deposit(1, Channel::Food, other_species.grid().idx(9, 8), 1);
    counts = sample_moves(other_species, isolated, AntState::Searching);
    for (int count : counts)
        assert(count > 2700 && count < 3300);
}

void test_saturated_home_patch_keeps_nest_guidance() {
    Config cfg = test_config();
    cfg.species[0].stats.a_home = cfg.species[0].stats.a_food = 0;
    cfg.species[0].stats.nav_beta = 1.5f;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e);
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            e.deposit(0, Channel::Home, e.grid().idx(8 + dx, 8 + dy), 1.0f);

    const auto counts = sample_moves(e, slot, AntState::Returning, static_cast<int>(Dir::E));
    assert(counts[0] > 6200); // uniform saturation cannot suppress north-west nest guidance
    assert(counts[1] < 3500); // an outward heading cannot dominate the nest direction
}

void test_extreme_movement_weights() {
    Config cfg = test_config();
    cfg.species[0].stats.alpha = 1000;
    cfg.species[0].stats.a_home = 0;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e);
    auto counts = sample_moves(e, slot, AntState::Searching);
    for (int count : counts)
        assert(count > 2700 && count < 3300); // bare ground still has equal, nonzero weights
    e.deposit(0, Channel::Food, e.grid().idx(9, 8), 1);
    counts = sample_moves(e, slot, AntState::Searching);
    assert(counts[1] == 12000);

    cfg.species[0].stats.forward_bonus = 0;
    Engine no_forward(cfg);
    no_forward.initialize(test_map());
    const int walker = spawn(no_forward);
    no_forward.deposit(0, Channel::Food, no_forward.grid().idx(8, 7), 1);
    counts = sample_moves(no_forward, walker, AntState::Searching, static_cast<int>(Dir::N));
    assert(counts[0] == 0 && counts[2] == 0);
    assert(counts[1] > 5700 && counts[1] < 6300);
}

void test_danger_weights() {
    Config cfg = test_config();
    cfg.species[0].stats.a_home = cfg.species[0].stats.a_food = 0;
    cfg.species[0].stats.danger_k = 2;
    cfg.species[0].stats.danger_k_home = -1;
    cfg.pheromone.hazard_alarm = 0;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e);
    e.deposit(0, Channel::Danger, e.grid().idx(9, 8), 1);
    auto counts = sample_moves(e, slot, AntState::Searching);
    assert(counts[1] > 120 && counts[1] < 280); // danger factor clamps to 0.05
    e.deposit(0, Channel::Home, e.grid().idx(8, 8), 0.9f);
    counts = sample_moves(e, slot, AntState::Searching);
    assert(counts[1] > 4500 && counts[1] < 5100); // near home, danger attracts defenders
    counts = sample_moves(e, slot, AntState::Fleeing);
    for (int count : counts)
        assert(count > 2700 && count < 3300); // fleeing ignores danger

    e.deposit(0, Channel::Home, e.grid().idx(8, 7), 1);
    counts = sample_moves(e, slot, AntState::Fleeing);
    assert(counts[0] > 11700);
}

void test_pickup_and_delivery() {
    Engine e(test_config());
    e.initialize(test_map());
    const int slot = spawn(e, 2, 13);
    Ant &a = e.ants()[slot];
    a.last_dir = static_cast<int8_t>(Dir::E);
    e.add_food(e.grid().idx(2, 13), 1, 50);
    e.add_food(e.grid().idx(3, 13), 3, 25);
    e.add_food(e.grid().idx(3, 12), 100, 50); // diagonal is out of reach
    ant_update(e, slot);
    at(e, slot, 2, 13);
    assert(a.state == static_cast<uint8_t>(AntState::Returning));
    assert(a.carried_volume == 2 && a.carried_density == 25 && a.trail_age == 0);
    assert(a.last_dir == static_cast<int8_t>(Dir::W));
    assert(e.grid().food_volume[e.grid().idx(3, 13)] == 1);
    assert(e.grid().food_density[e.grid().idx(3, 13)] == 25);
    assert(close(pher(e, Channel::Food, 2, 13), 0.06f));
    assert(e.colonies()[2].stored_energy == 0); // pickup and delivery are separate actions

    ant_update(e, slot);
    at(e, slot, 2, 13);
    assert(a.state == static_cast<uint8_t>(AntState::Searching));
    assert(a.carried_volume == 0 && a.carried_density == 0 && a.trail_age == 0);
    assert(a.last_dir == static_cast<int8_t>(Dir::E));
    assert(e.colonies()[0].stored_energy == 0 && e.colonies()[2].stored_energy == 50);

    ant_update(e, slot); // ties prefer the current cell, then N/E/S/W
    assert(a.carried_volume == 1 && a.carried_density == 50);
    assert(e.grid().food_volume[e.grid().idx(2, 13)] == 0);
    assert(e.grid().food_density[e.grid().idx(2, 13)] == 0);
    assert(close(pher(e, Channel::Food, 2, 13), 0.18f));
}

void test_trail_aging() {
    Config cfg = test_config();
    cfg.species[0].stats.trail_len_home = 2;
    cfg.species[0].stats.trail_len_food = 2;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e, 2, 2);
    Ant &a = e.ants()[slot];
    a.trail_age = 200;
    ant_update(e, slot);
    assert(a.trail_age == 1);
    assert(close(pher(e, Channel::Home, a.x, a.y), 0.02f));
    ant_update(e, slot);
    assert(a.trail_age == 2);
    assert(pher(e, Channel::Home, a.x, a.y) == 0);

    returning(a);
    a.food_x = a.x;
    a.food_y = a.y;
    a.trail_age = 0;
    ant_update(e, slot);
    assert(a.trail_age == 1);
    assert(close(pher(e, Channel::Food, a.x, a.y), 0.03f));
    a.trail_age = std::numeric_limits<uint16_t>::max();
    ant_update(e, slot);
    assert(a.trail_age == std::numeric_limits<uint16_t>::max());
    assert(pher(e, Channel::Food, a.x, a.y) == 0);

    Engine rich(test_config());
    rich.initialize(test_map());
    const int gatherer = spawn(rich);
    rich.add_food(rich.grid().idx(8, 8), 1, 100);
    rich.deposit(0, Channel::Food, rich.grid().idx(8, 8), 0.95f);
    ant_update(rich, gatherer);
    assert(pher(rich, Channel::Food, 8, 8) == 1);
    assert(rich.ants()[gatherer].last_dir == static_cast<int8_t>(Dir::None));
}

void test_food_memory_persists_after_delivery() {
    Config cfg = test_config();
    cfg.species[0].stats.p_fid = 1.0f;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e, 2, 13, 2);
    Ant &a = e.ants()[slot];
    a.state = static_cast<uint8_t>(AntState::Returning);
    a.carried_volume = 2.0f;
    a.carried_density = 25.0f;
    a.food_x = 5;
    a.food_y = 5;
    a.last_dir = static_cast<int8_t>(Dir::W);

    ant_update(e, slot); // deliver on friendly hill
    assert(a.state == static_cast<uint8_t>(AntState::Searching));
    assert(a.carried_volume == 0.0f);
    assert(a.food_x == 5 && a.food_y == 5);

    cfg.species[0].stats.p_fid = 0.0f;
    Engine e2(cfg);
    e2.initialize(test_map());
    const int slot2 = spawn(e2, 2, 13, 2);
    Ant &b = e2.ants()[slot2];
    b.state = static_cast<uint8_t>(AntState::Returning);
    b.carried_volume = 2.0f;
    b.carried_density = 25.0f;
    b.food_x = 5;
    b.food_y = 5;
    b.last_dir = static_cast<int8_t>(Dir::W);
    ant_update(e2, slot2);
    assert(b.state == static_cast<uint8_t>(AntState::Searching));
    assert(b.food_x == -1 && b.food_y == -1);
}

void test_combat_transitions() {
    Engine e(test_config());
    e.initialize(test_map());
    const int slot = spawn(e);
    const int enemy = spawn(e, 9, 8, 1);
    e.add_food(e.grid().idx(8, 8), 10, 20);
    ant_update(e, slot);
    at(e, slot, 8, 8);
    assert(e.ants()[slot].state == static_cast<uint8_t>(AntState::Fighting));
    assert(e.ants()[slot].carried_volume == 0); // attacking takes precedence over pickup
    assert(e.ants()[enemy].health < 10);
    e.kill_ant(enemy, DeathCause::Combat, 0);
    ant_update(e, slot);
    assert(e.ants()[slot].state == static_cast<uint8_t>(AntState::Returning));
    assert(e.ants()[slot].carried_volume == 2); // fight ends and foraging resumes

    for (bool defend : {false, true}) {
        Config cfg = test_config();
        cfg.species[0].stats.defend_while_carrying = defend;
        Engine carrier(cfg);
        carrier.initialize(test_map());
        const int c = spawn(carrier);
        const int foe = spawn(carrier, 9, 8, 1);
        returning(carrier.ants()[c]);
        ant_update(carrier, c);
        assert((carrier.ants()[c].state == static_cast<uint8_t>(AntState::Fighting)) == defend);
        assert((carrier.ants()[foe].health < 10) == defend);
        assert(carrier.ants()[c].carried_volume == 2);
        if (defend) {
            carrier.kill_ant(foe, DeathCause::Combat, 0);
            ant_update(carrier, c);
            assert(carrier.ants()[c].state == static_cast<uint8_t>(AntState::Returning));
        }
    }

    Engine hill(test_config());
    hill.initialize(test_map());
    const int raider = spawn(hill, 12, 13);
    ant_update(hill, raider);
    at(hill, raider, 12, 13);
    assert(hill.ants()[raider].state == static_cast<uint8_t>(AntState::Fighting));
    assert(hill.colonies()[1].health < hill.colonies()[1].max_health);
}

void test_fleeing() {
    Config cfg = test_config();
    cfg.species[0].stats.flee_ticks = 3;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e);
    const int enemy = spawn(e, 9, 8, 1);
    Ant &a = e.ants()[slot];
    a.health = 2;
    returning(a);
    block(e, 8, 7);
    block(e, 8, 9);
    ant_update(e, slot);
    at(e, slot, 7, 8);
    assert(a.state == static_cast<uint8_t>(AntState::Fleeing) && a.timer == 2);
    assert(a.carried_volume == 2 && e.ants()[enemy].health == 10);
    assert(close(pher(e, Channel::Danger, 7, 8), 0.3f));
    assert(pher(e, Channel::Food, 7, 8) == 0);
    ant_update(e, slot);
    assert(a.state == static_cast<uint8_t>(AntState::Fleeing) && a.timer == 1);
    ant_update(e, slot);
    assert(a.state == static_cast<uint8_t>(AntState::Returning) && a.timer == 0);

    const int sheltered = spawn(e, 3, 2);
    Ant &b = e.ants()[sheltered];
    b.state = static_cast<uint8_t>(AntState::Fleeing);
    b.timer = 10;
    block(e, 3, 1);
    block(e, 4, 2);
    block(e, 3, 3);
    ant_update(e, sheltered);
    at(e, sheltered, 2, 2);
    assert(b.state == static_cast<uint8_t>(AntState::Searching) && b.timer == 0);
    assert(b.trail_age == 0);

    const int trapped = spawn(e, 10, 3);
    Ant &c = e.ants()[trapped];
    c.state = static_cast<uint8_t>(AntState::Fleeing);
    c.timer = 1;
    block(e, 10, 2);
    block(e, 11, 3);
    block(e, 10, 4);
    block(e, 9, 3);
    ant_update(e, trapped);
    at(e, trapped, 10, 3);
    assert(c.state == static_cast<uint8_t>(AntState::Searching) && c.timer == 0);
    assert(pher(e, Channel::Danger, 10, 3) == 0); // deposits happen only after moving

    c.state = static_cast<uint8_t>(AntState::Fleeing);
    c.timer = 0;
    ant_update(e, trapped);
    assert(c.timer == 0); // no unsigned underflow for a zero-duration retreat
}

void test_hazards_and_deaths() {
    Engine e(test_config());
    e.initialize(test_map());
    const int slot = spawn(e);
    const int enemy = spawn(e, 9, 8, 1);
    e.set_terrain(8, 8, Terrain::Thorns);
    e.ants()[slot].health = 3.5f;
    ant_update(e, slot);
    assert(e.ants()[slot].state == static_cast<uint8_t>(AntState::Fleeing));
    assert(e.ants()[slot].health == 2.5f && e.ants()[enemy].health == 10);
    assert(close(pher(e, Channel::Danger, 8, 8), 0.3f));

    const int victim = spawn(e, 4, 4);
    returning(e.ants()[victim]);
    e.set_terrain(4, 4, Terrain::Thorns);
    e.ants()[victim].health = 1;
    e.step();
    assert(!is_alive(e.ants()[victim]));
    assert(e.metrics().deaths_hazard[0] == 1);
    assert(e.grid().occupant(e.grid().idx(4, 4)) == NO_ANT);
    assert(e.grid().food_volume[e.grid().idx(4, 4)] == 2);
    assert(close(pher(e, Channel::Danger, 4, 4), 0.8f));

    Engine aged(test_config());
    aged.initialize(test_map());
    const int old = spawn(aged);
    aged.ants()[old].age = aged.stats_of(aged.ants()[old]).max_age - 1;
    aged.set_terrain(8, 8, Terrain::Thorns);
    aged.step();
    assert(aged.metrics().deaths_age[0] == 1 && aged.metrics().deaths_hazard[0] == 0);
    assert(close(pher(aged, Channel::Danger, 8, 8), 0.5f));
    const uint32_t age = aged.ants()[old].age;
    ant_update(aged, old);
    assert(aged.ants()[old].age == age); // dead slots cannot act or die twice

    Engine orphan(test_config());
    orphan.initialize(test_map());
    const int survivor = spawn(orphan);
    on_colony_destroyed(orphan, 0);
    ant_update(orphan, survivor);
    assert(orphan.ants()[survivor].health == 10); // a second same-species hill remains
    on_colony_destroyed(orphan, 2);
    ant_update(orphan, survivor);
    assert(close(orphan.ants()[survivor].health, 9.9f));
    orphan.ants()[survivor].health = 0.05f;
    orphan.step();
    assert(orphan.metrics().deaths_orphan[0] == 1 && !is_alive(orphan.ants()[survivor]));
}

void test_resolved_castes() {
    Config cfg = test_config();
    CasteDef fighter;
    fighter.name = "FIGHTER";
    fighter.carry_mul = 0;
    fighter.max_health_mul = 2;
    fighter.speed_mul = 0.5f;
    fighter.a_home_mul = 2;
    cfg.castes = {{CasteDef{}, fighter}};
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e, 8, 8, 0, 1);
    e.add_food(e.grid().idx(8, 8), 10, 50);
    ant_update(e, slot);
    at(e, slot, 8, 8);
    assert(e.ants()[slot].health == 20 && e.ants()[slot].carried_volume == 0);
    assert(e.ants()[slot].state == static_cast<uint8_t>(AntState::Searching));
    ant_update(e, slot);
    const Ant &a = e.ants()[slot];
    assert(a.trail_age == 1);
    assert(close(pher(e, Channel::Home, a.x, a.y), 0.08f * (1 - 1.0f / 400)));
    assert(e.grid().food_volume[e.grid().idx(8, 8)] == 10);
}

void test_gradient_biases_uphill() {
    auto run = [](float grad_beta) {
        Config cfg = test_config();
        cfg.species[0].stats.a_home = 0;
        cfg.species[0].stats.a_food = 0;
        cfg.pheromone.hazard_alarm = 0;
        cfg.pheromone.grad_beta = grad_beta;
        Engine e(cfg);
        e.initialize(test_map());
        const int slot = spawn(e, 8, 8);
        e.deposit(0, Channel::Food, e.grid().idx(9, 8), 0.3f); // E
        e.deposit(0, Channel::Food, e.grid().idx(8, 7), 0.3f); // N
        e.deposit(0, Channel::Food, e.grid().idx(9, 7), 0.9f); // NE
        e.deposit(0, Channel::Food, e.grid().idx(9, 9), 0.9f); // SE
        return sample_moves(e, slot, AntState::Searching, static_cast<int>(Dir::N));
    };

    const auto counts0 = run(0.0f);
    assert(counts0[0] > counts0[1]); // north wins with forward bonus and no gradient
    const auto counts2 = run(2.0f);
    assert(counts2[1] > counts2[0]); // east wins with uphill gradient
    assert(counts2[1] > counts0[1]); // stronger east preference at default beta
}

void test_gradient_zero_on_uniform_field() {
    auto run = [](float grad_beta) {
        Config cfg = test_config();
        cfg.species[0].stats.a_home = 0;
        cfg.species[0].stats.a_food = 0;
        cfg.pheromone.hazard_alarm = 0;
        cfg.pheromone.grad_beta = grad_beta;
        Engine e(cfg);
        e.initialize(test_map());
        const int slot = spawn(e, 8, 8);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0)
                    continue;
                e.deposit(0, Channel::Food, e.grid().idx(8 + dx, 8 + dy), 0.5f);
            }
        return sample_moves(e, slot, AntState::Searching, static_cast<int>(Dir::N));
    };

    const auto counts0 = run(0.0f);
    const auto counts2 = run(2.0f);
    assert(counts0 == counts2); // uniform field => zero gradient
}

void test_gradient_clamp_finite_and_corner() {
    {
        Config cfg = test_config();
        cfg.species[0].stats.a_home = 0;
        cfg.species[0].stats.a_food = 0;
        cfg.pheromone.hazard_alarm = 0;
        cfg.pheromone.grad_beta = 8.0f;
        Engine e(cfg);
        e.initialize(test_map());
        const int slot = spawn(e, 8, 8);
        e.deposit(0, Channel::Food, e.grid().idx(9, 8), 1.0f);
        e.deposit(0, Channel::Food, e.grid().idx(9, 7), 1.0f);
        e.deposit(0, Channel::Food, e.grid().idx(9, 9), 1.0f);
        e.deposit(0, Channel::Food, e.grid().idx(7, 8), 0.0f);
        const auto counts = sample_moves(e, slot, AntState::Searching, static_cast<int>(Dir::N));
        int total = 0;
        for (int c : counts) {
            assert(c >= 0 && c <= 12000);
            total += c;
        }
        assert(total == 12000);
    }

    {
        Config cfg = test_config();
        cfg.pheromone.grad_beta = 2.0f;
        Engine e(cfg);
        e.initialize(test_map());
        const int corner = spawn(e, 0, 0);
        for (int tick = 0; tick < 8; ++tick)
            ant_update(e, corner);
        const Ant &a = e.ants()[corner];
        assert(a.x >= 0 && a.x < 16 && a.y >= 0 && a.y < 16);
        assert(e.grid().in_bounds(a.x, a.y));
        assert(e.grid().occupant(e.grid().idx(a.x, a.y)) == corner);
    }
}

void check_occupancy(const Engine &e) {
    int live = 0;
    for (int slot = 0; slot < static_cast<int>(e.ants().size()); ++slot) {
        const Ant &a = e.ants()[slot];
        if (!is_alive(a))
            continue;
        ++live;
        const int cell = e.grid().idx(a.x, a.y);
        assert(e.grid().in_bounds(a.x, a.y) && e.grid().is_passable(cell));
        assert(e.grid().occupant(cell) == slot);
        const int hill = e.grid().hill_at(cell);
        assert(hill == NO_HILL || e.colonies()[hill].species == a.species);
    }
    int occupied = 0;
    for (int cell = 0; cell < e.grid().cells(); ++cell) {
        const int slot = e.grid().occupant(cell);
        if (slot == NO_ANT)
            continue;
        ++occupied;
        assert(slot >= 0 && slot < static_cast<int>(e.ants().size()));
        const Ant &a = e.ants()[slot];
        assert(is_alive(a) && e.grid().idx(a.x, a.y) == cell);
    }
    assert(live == occupied);
    for (float value : e.grid().pher)
        assert(std::isfinite(value) && value >= 0 && value <= 1);
}

void test_foraging_pipeline_and_determinism() {
    Config cfg = test_config();
    cfg.colony.max_population = 1;
    MapData m = test_map(Terrain::Rock);
    m.colonies = {{2, 2, 0}};
    for (int x = 2; x <= 8; ++x)
        m.terrain[2 * m.width + x] = static_cast<uint8_t>(Terrain::Grass);
    m.food_volume[2 * m.width + 8] = 20;
    m.food_density[2 * m.width + 8] = 50;
    Engine corridor(cfg);
    corridor.initialize(m);
    spawn(corridor, 2, 2);
    corridor.step(11);
    assert(corridor.colonies()[0].stored_energy == 0);
    corridor.step();
    assert(corridor.colonies()[0].stored_energy == 100);
    assert(corridor.grid().food_volume[2 * m.width + 8] == 18);
    assert(pher(corridor, Channel::Home, 5, 2) > 0);
    assert(pher(corridor, Channel::Food, 5, 2) > 0);
    check_occupancy(corridor);

    cfg = test_config();
    cfg.colony.initial_energy = 600;
    cfg.species[0].stats.max_age = 250;
    cfg.species[1].stats.max_age = 250;
    m = test_map();
    for (int y = 4; y < 12; ++y) {
        m.terrain[y * m.width + 7] = static_cast<uint8_t>(Terrain::Thorns);
        m.food_volume[y * m.width + 5] = 30;
        m.food_density[y * m.width + 5] = 25;
    }
    Engine a(cfg), b(cfg);
    a.initialize(m);
    b.initialize(m);
    for (int tick = 0; tick < 1100; ++tick) {
        a.step();
        b.step();
        check_occupancy(a);
        assert(a.ants().size() == b.ants().size());
        for (size_t slot = 0; slot < a.ants().size(); ++slot)
            assert(std::memcmp(&a.ants()[slot], &b.ants()[slot], sizeof(Ant)) == 0);
        assert(a.grid().occupancy == b.grid().occupancy);
        assert(a.grid().pher == b.grid().pher);
        assert(a.grid().food_volume == b.grid().food_volume);
        assert(a.rng().state() == b.rng().state());
    }
}

} // namespace

void test_lost_searcher_moves_toward_nest() {
    Config cfg = test_config();
    cfg.species[0].stats.lost_mult = 1.0f;
    cfg.species[0].stats.trail_len_home = 50.0f;
    cfg.species[0].stats.nav_beta = 3.0f;
    cfg.pheromone.grad_beta = 0.0f;
    cfg.colony.hill_radius = 0;
    Engine e(cfg);
    MapData m;
    m.width = m.height = 64;
    m.terrain.assign(64 * 64, static_cast<uint8_t>(Terrain::Grass));
    m.food_volume.assign(64 * 64, 0);
    m.food_density.assign(64 * 64, 0);
    m.colonies = {{10, 10, 0}, {50, 50, 1}};
    e.initialize(m);
    const int slot = spawn(e, 40, 40, 0);
    Ant &a = e.ants()[slot];
    a.state = static_cast<uint8_t>(AntState::Searching);
    a.trail_age = 60;
    a.last_dir = static_cast<int8_t>(Dir::E);
    auto dist2 = [&](const Ant &ant) {
        const int dx = ant.x - 10;
        const int dy = ant.y - 10;
        return dx * dx + dy * dy;
    };
    int total0 = 0, total1 = 0;
    const int trials = 200;
    for (int t = 0; t < trials; ++t) {
        Engine run(cfg);
        run.initialize(m);
        const int s2 = spawn(run, 40, 40, 0);
        Ant &ra = run.ants()[s2];
        ra.state = static_cast<uint8_t>(AntState::Searching);
        ra.trail_age = 60;
        ra.last_dir = static_cast<int8_t>(Dir::E);
        total0 += dist2(ra);
        for (int step = 0; step < 40; ++step)
            ant_update(run, s2);
        total1 += dist2(run.ants()[s2]);
    }
    assert(total1 < total0);
}

void test_lost_mult_zero_regression_simple() {
    Config cfg = test_config();
    cfg.species[0].stats.lost_mult = 0.0f;
    Engine e(cfg);
    e.initialize(test_map());
    const int slot = spawn(e, 8, 8);
    Ant &a = e.ants()[slot];
    a.state = static_cast<uint8_t>(AntState::Searching);
    a.trail_age = 10000;
    ant_update(e, slot);
    assert(e.ants()[slot].state == static_cast<uint8_t>(AntState::Searching));
}

double mean_nest_distance(const Engine &e, int nest_x, int nest_y) {
    double sum = 0.0;
    int n = 0;
    for (const Ant &a : e.ants()) {
        if (!is_alive(a))
            continue;
        sum += std::hypot(static_cast<double>(a.x - nest_x), static_cast<double>(a.y - nest_y));
        ++n;
    }
    return n ? sum / n : 0.0;
}

void test_exploration_keys_off_leave_movement_untouched() {
    // With all exploration strengths at 0 the heading never draws from the RNG, so
    // heading_turn must not change any ant byte (legacy movement stays bit-identical).
    auto run = [](int heading_turn) {
        Config cfg = test_config();
        cfg.sim_seed = 42;
        cfg.species[0].stats.random_move_prob = 0.3f;
        cfg.species[0].stats.heading_turn = heading_turn;
        auto e = std::make_unique<Engine>(cfg);
        e->initialize(test_map());
        for (int i = 0; i < 8; ++i)
            spawn(*e, 4 + (i % 4), 4 + (i / 4));
        for (int t = 0; t < 200; ++t)
            e->step();
        return e;
    };
    const auto a = run(16);
    const auto b = run(128);
    assert(a->ants().size() == b->ants().size());
    assert(std::memcmp(a->ants().data(), b->ants().data(), a->ants().size() * sizeof(Ant)) ==
           0);
    for (const Ant &ant : a->ants())
        assert(ant.heading == 0);
}

void test_out_beta_increases_nest_distance() {
    Config cfg = test_config();
    cfg.sim_seed = 11;
    cfg.species[0].stats.forward_bonus = 1.0f;
    cfg.species[0].stats.random_move_prob = 0.0f;
    cfg.species[0].stats.deposit_home_while_searching = false;
    Engine base(cfg);
    base.initialize(test_map());
    // Spawn around colony 0 at (2,2) without stacking on one cell.
    const int spots[][2] = {{3, 2}, {2, 3}, {3, 3}, {4, 2}, {2, 4}, {4, 3},
                            {3, 4}, {4, 4}, {5, 2}, {2, 5}, {5, 3}, {3, 5}};
    for (const auto &p : spots)
        spawn(base, p[0], p[1]);
    for (int t = 0; t < 400; ++t)
        base.step();
    const double d0 = mean_nest_distance(base, 2, 2);

    cfg.species[0].stats.out_beta = 2.0f;
    Engine out(cfg);
    out.initialize(test_map());
    for (const auto &p : spots)
        spawn(out, p[0], p[1]);
    for (int t = 0; t < 400; ++t)
        out.step();
    const double d1 = mean_nest_distance(out, 2, 2);
    assert(d1 > d0);
}

void test_fresh_k_avoids_home_pheromone() {
    int baseline_east = 0;
    int fresh_east = 0;
    for (uint64_t seed = 1; seed <= 64; ++seed) {
        Config cfg = test_config();
        cfg.sim_seed = seed;
        cfg.species[0].stats.random_move_prob = 0.0f;
        cfg.species[0].stats.forward_bonus = 1.0f;
        cfg.species[0].stats.deposit_home_while_searching = false;
        cfg.pheromone.grad_beta = 0.0f;

        auto moved_east = [&](float fresh_k) {
            cfg.species[0].stats.fresh_k = fresh_k;
            Engine e(cfg);
            e.initialize(test_map());
            const int slot = spawn(e, 8, 8);
            block(e, 8, 7);
            block(e, 8, 9);
            // Saturated HOME outside every hill must still count as explored.
            e.deposit(0, Channel::Home, e.grid().idx(9, 8), 1.0f);
            e.ants()[slot].last_dir = static_cast<int8_t>(Dir::None);
            ant_update(e, slot);
            return e.ants()[slot].x == 9;
        };
        baseline_east += moved_east(0.0f) ? 1 : 0;
        fresh_east += moved_east(8.0f) ? 1 : 0;
    }
    assert(fresh_east < baseline_east);
}

void test_heading_beta_prefers_straight() {
    Config cfg = test_config();
    cfg.sim_seed = 7;
    cfg.species[0].stats.random_move_prob = 0.0f;
    cfg.species[0].stats.forward_bonus = 1.0f;
    cfg.species[0].stats.heading_beta = 0.0f;
    cfg.species[0].stats.heading_turn = 0;
    Engine base(cfg);
    base.initialize(test_map());
    const int s0 = spawn(base, 8, 8);
    base.ants()[s0].last_dir = static_cast<int8_t>(Dir::E);
    base.ants()[s0].heading = 64; // east
    int straight0 = 0;
    for (int t = 0; t < 40; ++t) {
        const int8_t before = base.ants()[s0].last_dir;
        ant_update(base, s0);
        if (base.ants()[s0].last_dir == before)
            ++straight0;
    }

    cfg.species[0].stats.heading_beta = 4.0f;
    Engine head(cfg);
    head.initialize(test_map());
    const int s1 = spawn(head, 8, 8);
    head.ants()[s1].last_dir = static_cast<int8_t>(Dir::E);
    head.ants()[s1].heading = 64;
    int straight1 = 0;
    for (int t = 0; t < 40; ++t) {
        const int8_t before = head.ants()[s1].last_dir;
        ant_update(head, s1);
        if (head.ants()[s1].last_dir == before)
            ++straight1;
    }
    assert(straight1 >= straight0);
}

int main() {
#ifdef _MSC_VER
    // Report assertion failures to CTest instead of opening an unattended Windows dialog.
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    test_candidates_and_backtracking();
    test_hill_access();
    test_movement_costs();
    test_movement_weights();
    test_saturated_home_patch_keeps_nest_guidance();
    test_extreme_movement_weights();
    test_danger_weights();
    test_gradient_biases_uphill();
    test_gradient_zero_on_uniform_field();
    test_gradient_clamp_finite_and_corner();
    test_pickup_and_delivery();
    test_trail_aging();
    test_combat_transitions();
    test_fleeing();
    test_hazards_and_deaths();
    test_resolved_castes();
    test_lost_searcher_moves_toward_nest();
    test_lost_mult_zero_regression_simple();
    test_food_memory_persists_after_delivery();
    test_foraging_pipeline_and_determinism();
    test_exploration_keys_off_leave_movement_untouched();
    test_out_beta_increases_nest_distance();
    test_fresh_k_avoids_home_pheromone();
    test_heading_beta_prefers_straight();
    std::puts("ai_checks: OK");
}
