// p3_checks.cpp - checks for M2 combat, colonies and food. Owner: P3. Same style as engine_smoke.cpp.
#undef NDEBUG  // keep assert() active in Release builds, the checks are the whole point
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "formicae/ai.hpp"
#include "formicae/combat.hpp"
#include "formicae/defense.hpp"
#include "formicae/engine.hpp"

using namespace formicae;

namespace {

Config two_species_config() {
  Config cfg;
  SpeciesStats swarmer;  // defaults = Swarmer
  SpeciesStats tank;
  tank.max_health = 60; tank.damage = 6; tank.armor = 2; tank.accuracy = 0.6f; tank.cost = 400;
  cfg.species = {{"Swarmer", swarmer}, {"Tank", tank}};
  return cfg;
}

MapData open_map(int w, int h) {
  MapData m;
  m.width = w; m.height = h;
  const size_t n = static_cast<size_t>(w) * h;
  m.terrain.assign(n, static_cast<uint8_t>(Terrain::Grass));
  m.food_volume.assign(n, 0.0f);
  m.food_density.assign(n, 0.0f);
  return m;
}

int food_cells(const Engine& e) {
  int n = 0;
  for (float v : e.grid().food_volume) n += v > 0.0f;
  return n;
}

void test_spawning() {
  Engine e(two_species_config());
  MapData m = open_map(64, 64);
  m.colonies = {{10, 10, 0}, {50, 50, 1}};
  e.initialize(m);

  // Swarmer: 600 energy / 60 cost, one ant every spawn_cooldown + 1 ticks, stops when energy is gone.
  for (int tick = 0; tick < 200; ++tick) {
    colony_update(e, 0);
    colony_update(e, 1);
  }
  assert(e.colonies()[0].population == 10);
  assert(e.colonies()[0].stored_energy < 60.0);
  // Tank: cost 400, only one affordable from 600.
  assert(e.colonies()[1].population == 1);
  assert(e.metrics().births[0] == 10 && e.metrics().births[1] == 1);
  // Isolate spawning from AI: every new ant starts on its own footprint.
  for (const Ant& a : e.ants()) assert(e.grid().hill_at(e.grid().idx(a.x, a.y)) == a.colony);
}

void test_hill_full_postpones() {
  Config cfg = two_species_config();
  cfg.colony.hill_radius = 0;  // 1-cell footprint
  cfg.colony.initial_energy = 10000;
  Engine e(cfg);
  MapData m = open_map(16, 16);
  m.colonies = {{8, 8, 0}};
  e.initialize(m);
  for (int tick = 0; tick < 50; ++tick) colony_update(e, 0);
  assert(e.colonies()[0].population == 1);  // cell stays occupied -> no further spawn, energy kept
  assert(e.colonies()[0].stored_energy == 10000 - 60);
}

void test_combat_and_counters() {
  Engine e(two_species_config());
  MapData m = open_map(32, 32);
  m.colonies = {{4, 4, 0}, {28, 28, 1}};
  e.initialize(m);
  Grid& g = e.grid();

  const int a = e.spawn_ant(0, 0, g.idx(15, 15));  // swarmer
  const int w1 = e.spawn_ant(1, 0, g.idx(16, 15)); // wounded tank
  const int w2 = e.spawn_ant(1, 0, g.idx(15, 16)); // healthier tank
  e.ants()[w1].health = 5;
  e.ants()[w2].health = 20;
  Target t = find_target(e, a);
  assert(t.kind == Target::Kind::Ant && t.index == w1);  // lowest health wins

  // A friend and nothing else adjacent -> no target.
  const int friend_slot = e.spawn_ant(0, 0, g.idx(10, 10));
  (void)e.spawn_ant(0, 0, g.idx(11, 10));
  assert(find_target(e, friend_slot).kind == Target::Kind::None);

  // Keep hitting the wounded tank until dead. Armor 2 vs damage 2 -> min damage 0.5, so this is slow.
  int hits_guard = 0;
  while (is_alive(e.ants()[w1]) && hits_guard++ < 1000) resolve_attack(e, a, t);
  assert(!is_alive(e.ants()[w1]));
  assert(g.occupant(g.idx(16, 15)) == NO_ANT);

  e.ants()[w2].carried_volume = 3.0f;  // death drops the load
  e.ants()[w2].carried_density = 20.0f;
  e.kill_ant(w2, DeathCause::Hazard);
  const float danger_before = g.pher_at(1, static_cast<int>(Channel::Danger), g.idx(15, 16));
  e.step(1);
  assert(e.metrics().deaths_combat[1] == 1 && e.metrics().deaths_hazard[1] == 1);
  assert(e.metrics().kills[0] == 1);
  assert(g.food_volume[g.idx(15, 16)] == 3.0f && g.food_density[g.idx(15, 16)] == 20.0f);
  assert(g.pher_at(1, static_cast<int>(Channel::Danger), g.idx(15, 16)) > danger_before);
  (void)danger_before;
}

void test_hill_destruction() {
  Engine e(two_species_config());
  MapData m = open_map(32, 32);
  m.colonies = {{4, 4, 0}, {20, 20, 1}};
  e.initialize(m);
  Grid& g = e.grid();
  e.colonies()[1].stored_energy = 500;

  // Attacker on the edge of the enemy footprint (radius 2 -> footprint x in [18,22]).
  const int a = e.spawn_ant(0, 0, g.idx(17, 20));
  Target t = find_target(e, a);
  assert(t.kind == Target::Kind::Hill && t.index == 1);
  int guard = 0;
  while (e.colonies()[1].alive && guard++ < 100000) resolve_attack(e, a, t);
  assert(!e.colonies()[1].alive);
  assert(e.metrics().colonies_alive[1] == 0 && e.metrics().colonies_alive[0] == 1);
  assert(g.hill_at(g.idx(20, 20)) == NO_HILL && g.hill_at(g.idx(18, 18)) == NO_HILL);
  assert(g.food_volume[g.idx(20, 20)] == 500.0f / 25.0f && g.food_density[g.idx(20, 20)] == 25.0f);
  assert(e.colonies()[1].stored_energy == 0.0);
  assert(find_target(e, a).kind == Target::Kind::None);  // destroyed hill is no longer a target
  // Own species never targets its own hill.
  const int b = e.spawn_ant(0, 0, g.idx(7, 4));
  assert(find_target(e, b).kind == Target::Kind::None);
}

void test_food_spawning() {
  Config cfg = two_species_config();
  cfg.food.spawn_interval = 5;
  cfg.food.spawn_prob = 1.0f;
  cfg.food.max_food_cells = 300;
  cfg.colony.initial_energy = 0;  // isolate food spawning from foraging and combat drops
  auto run = [&](uint64_t seed) {
    cfg.sim_seed = seed;
    Engine e(cfg);
    MapData m = open_map(128, 128);
    m.colonies = {{10, 10, 0}};
    e.initialize(m);
    return e;
  };
  Engine a = run(5), b = run(5), c = run(6);
  a.step(500); b.step(500); c.step(500);
  assert(food_cells(a) > 0 && food_cells(a) <= 300);  // cap is strict
  assert(a.grid().food_volume == b.grid().food_volume && a.grid().food_density == b.grid().food_density);
  assert(a.grid().food_volume != c.grid().food_volume);  // different seed, different food
  for (int y = 8; y <= 12; ++y)
    for (int x = 8; x <= 12; ++x) assert(a.grid().food_volume[a.grid().idx(x, y)] == 0.0f);  // never on hills
  for (int i = 0; i < a.grid().cells(); ++i)
    if (a.grid().food_volume[i] > 0.0f) assert(a.grid().food_volume[i] >= 50.f && a.grid().food_density[i] >= 10.f && a.grid().food_density[i] <= 50.f);
}

}  // namespace

void test_upkeep_and_starvation() {
  Config cfg = two_species_config();
  CasteDef fighter;
  fighter.name = "FIGHTER";
  fighter.cost_mul = 2.0f;
  cfg.castes = {{CasteDef{}, fighter}, {}};
  cfg.colony.upkeep_rate = 0.01f;
  cfg.colony.starvation_loss = 0.1f;
  Engine e(cfg);
  MapData m = open_map(32, 32);
  m.colonies = {{8, 8, 0}};
  e.initialize(m);
  Grid& g = e.grid();
  const int standard = e.spawn_ant(0, 0, g.idx(20, 20));
  const int heavy = e.spawn_ant(0, 1, g.idx(22, 22));
  assert(e.colony_extra(0).caste_population[0] == 1 && e.colony_extra(0).caste_population[1] == 1);

  // Upkeep is priced per caste: 0.01 x (60 + 120) = 1.8 per tick.
  ColonyRecord& c = e.colonies()[0];
  c.stored_energy = 4.0;
  colony_update(e, 0);
  assert(std::abs(c.stored_energy - 2.2) < 1e-6 && !c.starving);
  colony_update(e, 0);
  assert(std::abs(c.stored_energy - 0.4) < 1e-6 && !c.starving);
  colony_update(e, 0);  // cannot pay: the store is emptied and the colony starves
  assert(c.stored_energy == 0.0 && c.starving);

  ant_update(e, standard);
  assert(std::abs(e.ants()[standard].health - 9.0f) < 1e-5f);  // 0.1 x max_health 10

  // A delivery large enough to pay ends the famine on the next colony update (below spawn cost).
  c.stored_energy = 50.0;
  colony_update(e, 0);
  assert(!c.starving);

  // Starving ants die with their own cause and the colony stops paying for them.
  c.stored_energy = 0.0;
  e.ants()[standard].health = 0.5f;
  e.ants()[heavy].health = 0.5f;
  e.step(1);
  assert(e.metrics().deaths_starvation[0] == 2 && c.population == 0);
  assert(e.colony_extra(0).caste_population[0] == 0 && e.colony_extra(0).caste_population[1] == 0);
}

void test_upkeep_free_population_and_reserve() {
  Config cfg = two_species_config();
  cfg.colony.upkeep_rate = 0.01f;
  cfg.colony.upkeep_free_population = 2;
  cfg.colony.upkeep_reserve_ticks = 10.0f;
  Engine e(cfg);
  MapData m = open_map(32, 32);
  m.colonies = {{8, 8, 0}};
  e.initialize(m);
  Grid& g = e.grid();
  e.spawn_ant(0, 0, g.idx(20, 20));
  e.spawn_ant(0, 0, g.idx(22, 22));
  ColonyRecord& c = e.colonies()[0];

  // Two ants are within the free allowance: no upkeep, no reserve, so a third is spawned.
  c.stored_energy = 100.0;
  colony_update(e, 0);
  assert(c.population == 3 && std::abs(c.stored_energy - 40.0) < 1e-9);

  // Three ants: only the share above the allowance pays, 0.01 x 180 x 1/3 = 0.6 per tick.
  c.stored_energy = 1000.0;
  colony_update(e, 0);  // still in cooldown
  assert(std::abs(c.stored_energy - 999.4) < 1e-4);

  // Spawning must leave 10 ticks of upkeep (6) on top of the cost (60) after paying this tick.
  e.colony_extra(0).spawn_cooldown = 0;
  c.stored_energy = 66.6 - 0.01;
  colony_update(e, 0);
  assert(c.population == 3);
  e.colony_extra(0).spawn_cooldown = 0;
  c.stored_energy = 66.6 + 0.01;
  colony_update(e, 0);
  assert(c.population == 4 && !c.starving);
}

void test_adaptive_caste_weights() {
  Config cfg = two_species_config();
  CasteDef gatherer, fighter;
  gatherer.name = "GATHERER";
  gatherer.famine_weight = 2.0f;
  fighter.name = "FIGHTER";
  fighter.war_weight = 3.0f;
  cfg.castes = {{CasteDef{}, gatherer, fighter}, {}};
  cfg.colony.war_ref = 10.0f;
  cfg.colony.caste_adapt_tau = 100.0f;
  Engine e(cfg);
  MapData m = open_map(32, 32);
  m.colonies = {{8, 8, 0}, {24, 24, 1}};
  e.initialize(m);

  // Calm and fed: the configured ratio [1, 0, 0] alone.
  auto w = effective_caste_ratio(e, 0);
  assert(w[0] == 1.0f && w[1] == 0.0f && w[2] == 0.0f && w[3] == 0.0f);

  // Combat deaths of the colony's own ants raise war pressure: 10 losses = war_ref -> 0.5.
  Grid& g = e.grid();
  for (int k = 0; k < 10; ++k) {
    const int slot = e.spawn_ant(0, 0, g.idx(12 + k, 20));
    e.kill_ant(slot, DeathCause::Combat, 1);
    on_ant_death(e, slot, DeathCause::Combat, 1);
  }
  w = effective_caste_ratio(e, 0);
  assert(std::abs(w[2] - 1.5f) < 1e-6f && w[1] == 0.0f);

  // Income covering a third of the upkeep owed -> famine pressure 0.25 -> GATHERER 2 x 0.25.
  ColonyExtra& x = e.colony_extra(0);
  x.recent_upkeep = 1.0;
  x.recent_income = 3.0;
  w = effective_caste_ratio(e, 0);
  assert(std::abs(w[1] - 0.5f) < 1e-6f);

  // The sums fade with time constant caste_adapt_tau.
  x.recent_upkeep = x.recent_income = 0.0;
  e.colonies()[0].stored_energy = 0.0;  // no spawn
  colony_update(e, 0);
  assert(std::abs(x.recent_combat_losses - 10.0f * 0.99f) < 1e-4f);

  // A species without castes keeps its single caste.
  w = effective_caste_ratio(e, 1);
  assert(w[0] == 1.0f && w[1] == 0.0f);
}

int hill_cells(const Engine& e, int colony) {
  int n = 0;
  for (int16_t h : e.grid().hill_id) n += h == colony;
  return n;
}

void test_hill_growth() {
  Config cfg = two_species_config();
  cfg.colony.hill_radius = 1;
  cfg.colony.hill_growth_population = {3, 5};
  cfg.colony.hill_growth_cost = 100.0f;
  cfg.colony.hill_ring_health = 500.0f;
  Engine e(cfg);
  MapData m = open_map(40, 40);
  m.colonies = {{16, 16, 0}, {34, 34, 1}};
  // Obstacles on ring 3 of colony 0: rock, food, and (below) a hostile ant.
  m.terrain[19 * 40 + 16] = static_cast<uint8_t>(Terrain::Rock);  // (16, 19)
  m.food_volume[19 * 40 + 19] = 50.0f;                             // corner (19, 19)
  m.food_density[19 * 40 + 19] = 20.0f;
  e.initialize(m);
  Grid& g = e.grid();
  ColonyRecord& c = e.colonies()[0];
  assert(c.hill_radius == 1 && hill_cells(e, 0) == 9);

  for (int k = 0; k < 3; ++k) e.spawn_ant(0, 0, g.idx(25 + k, 5));
  c.stored_energy = 50.0;  // populous enough but too poor
  colony_update(e, 0);
  assert(c.hill_radius == 1);

  c.stored_energy = 150.0;  // the ring costs 100, leaving less than one ant's cost
  colony_update(e, 0);
  assert(c.hill_radius == 2 && hill_cells(e, 0) == 25);
  assert(std::abs(c.stored_energy - 50.0) < 1e-9);
  assert(c.max_health == 1500.0f && c.health == 1500.0f);

  c.stored_energy = 150.0;
  colony_update(e, 0);
  assert(c.hill_radius == 2);  // ring 3 needs population 5

  for (int k = 0; k < 2; ++k) e.spawn_ant(0, 0, g.idx(25 + k, 7));
  e.spawn_ant(1, 0, g.idx(13, 16));  // hostile ant standing on ring 3
  e.spawn_ant(0, 0, g.idx(16, 13));  // friendly ant on ring 3 does not block it
  c.stored_energy = 150.0;            // the previous update spent energy on a spawn
  colony_update(e, 0);
  assert(c.hill_radius == 3);
  assert(hill_cells(e, 0) == 49 - 3);  // rock, food and the hostile ant's cell stay outside
  assert(g.hill_at(g.idx(16, 19)) == NO_HILL && g.hill_at(g.idx(19, 19)) == NO_HILL);
  assert(g.hill_at(g.idx(13, 16)) == NO_HILL && g.hill_at(g.idx(16, 13)) == 0);

  c.stored_energy = 1000.0;  // fully grown: no further rings
  colony_update(e, 0);
  assert(c.hill_radius == 3);

  on_colony_destroyed(e, 0);
  assert(hill_cells(e, 0) == 0);
}

Config founding_config() {
  Config cfg = two_species_config();
  cfg.colony.hill_radius = 1;
  cfg.colony.initial_energy = 0.0f;  // no ants unless a test spawns them
  cfg.colony.found_energy = 500.0f;
  cfg.colony.found_endowment = 300.0f;
  cfg.colony.found_min_population = 1;
  cfg.colony.found_cooldown = 50;
  cfg.colony.found_min_distance = 10;
  cfg.colony.found_max_distance = 14;
  cfg.colony.found_enemy_distance = 12;
  cfg.colony.found_max_ticks = 400;
  cfg.colony.max_colonies = 3;
  cfg.food.spawn_prob = 0.0f;
  return cfg;
}

int founder_slot(const Engine& e) {
  for (size_t s = 0; s < e.ants().size(); ++s)
    if (e.ants()[s].state == static_cast<uint8_t>(AntState::Founding)) return static_cast<int>(s);
  return -1;
}

void test_colony_founding() {
  Engine e(founding_config());
  MapData m = open_map(64, 64);
  m.colonies = {{20, 20, 0}, {34, 20, 1}};  // a hostile hill 14 cells east of the parent
  e.initialize(m);
  Grid& g = e.grid();
  e.spawn_ant(0, 0, g.idx(20, 40));

  // A poor colony keeps its energy; a rich one sends a founder with the endowment.
  e.colonies()[0].stored_energy = 50.0;  // below found_energy and below one ant's cost
  colony_update(e, 0);
  assert(founder_slot(e) < 0);
  e.colonies()[0].stored_energy = 1000.0;
  colony_update(e, 0);
  const int f = founder_slot(e);
  assert(f >= 0 && e.ants()[f].colony == 0 && e.colony_extra(0).found_cooldown == 50);
  assert(std::abs(e.colonies()[0].stored_energy - 700.0) < 1e-9);
  const Ant& founder = e.ants()[f];
  assert(std::abs(founder.carried_volume * founder.carried_density - 300.0f) < 1e-3f);
  // The site lies in the 10..14 annulus and keeps 12 cells from the hostile hill.
  const int dx = founder.food_x - 20, dy = founder.food_y - 20;
  assert(dx * dx + dy * dy >= 100 && dx * dx + dy * dy <= 196);
  const int ex = founder.food_x - 34, ey = founder.food_y - 20;
  assert(ex * ex + ey * ey >= 144);

  // The founder walks there and founds a colony of its species; it becomes its first worker.
  e.colonies()[0].stored_energy = 0.0;  // keep the parent from spawning meanwhile
  for (int t = 0; t < 400 && e.colonies().size() == 2; ++t) e.step(1);
  assert(e.colonies().size() == 3);
  const ColonyRecord& born = e.colonies()[2];
  assert(born.alive && born.species == 0 && born.population == 1);
  assert(std::abs(born.stored_energy - 300.0) < 1e-3);
  assert(hill_cells(e, 2) == 9 && e.ants()[f].colony == 2);
  assert(e.ants()[f].state == static_cast<uint8_t>(AntState::Searching));
  assert(e.ants()[f].carried_volume == 0.0f);
  assert(e.colonies()[0].population == 1);
  assert(e.metrics().colonies_founded[0] == 1 && e.metrics().colonies_alive[0] == 2);

  // max_colonies = 3 is reached: no further founder leaves.
  e.colonies()[0].stored_energy = 1000.0;
  e.colony_extra(0).found_cooldown = 0;
  colony_update(e, 0);
  assert(founder_slot(e) < 0);
}

void test_killed_founder_drops_its_endowment() {
  Engine e(founding_config());
  MapData m = open_map(64, 64);
  m.colonies = {{20, 20, 0}};
  e.initialize(m);
  e.spawn_ant(0, 0, e.grid().idx(20, 40));
  e.colonies()[0].stored_energy = 1000.0;
  colony_update(e, 0);
  const int f = founder_slot(e);
  assert(f >= 0);
  const int cell = e.grid().idx(e.ants()[f].x, e.ants()[f].y);
  e.colonies()[0].stored_energy = 0.0;
  e.ants()[f].health = 0.0f;
  e.step(1);  // dies in the ant phase, drops its cargo in cleanup
  assert(e.metrics().deaths_combat[0] == 1 && e.colonies().size() == 1);
  assert(std::abs(e.grid().food_volume[cell] * e.grid().food_density[cell] - 300.0f) < 1e-2f);
}

void test_queen_income_restarts_an_empty_nest() {
  Config cfg = two_species_config();
  cfg.colony.initial_energy = 200.0f;  // half a Tank: the nest cannot spawn by itself
  cfg.colony.queen_income = 1.0f;
  cfg.colony.queen_income_population = 1;
  Engine e(cfg);
  MapData m = open_map(32, 32);
  m.colonies = {{16, 16, 1}};
  e.initialize(m);
  for (int t = 0; t < 199; ++t) colony_update(e, 0);
  assert(e.colonies()[0].population == 0 && e.colonies()[0].stored_energy == 399.0);
  colony_update(e, 0);  // 400 reached: the queen's savings buy the first ant
  assert(e.colonies()[0].population == 1 && e.colonies()[0].stored_energy == 0.0);
  colony_update(e, 0);  // population 1 is no longer fed by the queen
  assert(e.colonies()[0].stored_energy == 0.0);
}

void test_survivors_rebuild_a_destroyed_colony() {
  Config cfg = two_species_config();
  cfg.colony.hill_radius = 1;
  cfg.colony.initial_energy = 0.0f;
  cfg.colony.rebuild_min_population = 2;
  cfg.colony.rebuild_delay = 5;
  cfg.colony.rebuild_enemy_radius = 4;
  Engine e(cfg);
  MapData m = open_map(48, 48);
  m.colonies = {{10, 10, 0}, {40, 40, 1}};
  e.initialize(m);
  Grid& g = e.grid();
  e.spawn_ant(0, 0, g.idx(20, 20));
  const int enemy = e.spawn_ant(1, 0, g.idx(13, 10));  // hostile ant near the hill
  e.colonies()[0].stored_energy = 1000.0;
  on_colony_destroyed(e, 0);  // loot: 1000 energy on the center cell
  assert(!e.colonies()[0].alive && e.colony_extra(0).rebuild_timer == 5);

  for (int t = 0; t < 10; ++t) ruin_update(e, 0);
  assert(!e.colonies()[0].alive);  // one survivor is too few
  e.spawn_ant(0, 0, g.idx(22, 20));
  ruin_update(e, 0);
  assert(!e.colonies()[0].alive);  // an enemy is within 4 cells
  e.kill_ant(enemy, DeathCause::Combat);
  on_ant_death(e, enemy, DeathCause::Combat, -1);
  ruin_update(e, 0);

  const ColonyRecord& c = e.colonies()[0];
  assert(c.alive && c.health == c.max_health && c.hill_radius == 1 && hill_cells(e, 0) == 9);
  assert(std::abs(c.stored_energy - 1000.0) < 1e-2);  // the loot was reclaimed
  assert(g.food_volume[g.idx(10, 10)] == 0.0f);
  assert(e.metrics().colonies_alive[0] == 1 && e.metrics().colonies_rebuilt[0] == 1);
}

void test_pantry_grows_with_the_hill() {
  Config cfg = two_species_config();
  cfg.colony.hill_radius = 1;
  cfg.colony.pantry_per_cell = 10.0f;
  cfg.colony.initial_energy = 0.0f;
  Engine e(cfg);
  MapData m = open_map(32, 32);
  m.colonies = {{16, 16, 0}};
  e.initialize(m);
  ColonyRecord& c = e.colonies()[0];
  assert(pantry_capacity(e, 0) == 90.0);  // 10 x 3 x 3

  // A returning ant delivers 2 x 50 = 100 energy: 90 fit, the rest is lost, all of it is income.
  const int slot = e.spawn_ant(0, 0, e.grid().idx(16, 16));
  Ant& a = e.ants()[slot];
  a.state = static_cast<uint8_t>(AntState::Returning);
  a.carried_volume = 2.0f;
  a.carried_density = 50.0f;
  ant_update(e, slot);
  assert(a.state == static_cast<uint8_t>(AntState::Searching) && a.carried_volume == 0.0f);
  assert(c.stored_energy == 90.0 && e.colony_extra(0).recent_income == 100.0);

  c.hill_radius = 2;
  store_energy(e, 0, 1000.0);
  assert(c.stored_energy == 250.0);
  c.stored_energy = 400.0;  // above capacity: kept, but nothing is added
  store_energy(e, 0, 1.0);
  assert(c.stored_energy == 400.0);
}

Config defense_config() {
  Config cfg = two_species_config();
  CasteDef fighter;
  fighter.name = "FIGHTER";
  fighter.carry_mul = 0.0f;
  cfg.castes = {{CasteDef{}, fighter}, {}};
  cfg.colony.initial_energy = 0.0f;  // only the ants a test spawns
  cfg.food.spawn_prob = 0.0f;
  return cfg;
}

int count_state(const Engine& e, AntState state) {
  int n = 0;
  for (const Ant& a : e.ants()) n += a.state == static_cast<uint8_t>(state);
  return n;
}

void test_guards_patrol_the_edge_of_the_hill() {
  Config cfg = defense_config();
  cfg.castes[0][1].guard_share = 1.0f;
  cfg.colony.guard_radius = 2;
  cfg.colony.guard_spacing = 4;
  Engine e(cfg);
  MapData m = open_map(48, 48);
  m.colonies = {{24, 24, 0}};
  e.initialize(m);
  const Grid& g = e.grid();
  // 3 fighters guard; foragers never do. Radius 2 has 24 / 4 = 6 posts, so all three get one.
  for (int k = 0; k < 3; ++k) e.spawn_ant(0, 1, g.idx(23 + k, 24));
  for (int k = 0; k < 3; ++k) e.spawn_ant(0, 0, g.idx(23 + k, 23));
  e.step(50);
  std::vector<bool> visited(static_cast<size_t>(g.cells()), false);
  int in_band = 0, samples = 0, sides = 0;
  for (int t = 0; t < 600; ++t) {
    e.step(1);
    assert(count_state(e, AntState::Guarding) == 3);
    for (const Ant& a : e.ants()) {
      if (a.state != static_cast<uint8_t>(AntState::Guarding)) continue;
      assert(a.caste == 1);
      const int d = std::max(std::abs(a.x - 24), std::abs(a.y - 24)) - 2;
      in_band += d >= 1 && d <= 2;
      ++samples;
      visited[g.idx(a.x, a.y)] = true;
    }
  }
  assert(in_band > samples * 8 / 10);
  // They walk all the way around instead of standing at one spot.
  for (int cell : {g.idx(24, 21), g.idx(27, 24), g.idx(24, 27), g.idx(21, 24)}) sides += visited[cell];
  assert(sides == 4);

  // Guards leave the foragers room: many fighters, still about one guard per post.
  for (int k = 0; k < 40; ++k) e.spawn_ant(0, 1, g.idx(2 + k, 2));
  colony_update(e, 0);
  assert(std::abs(e.colony_extra(0).guard_scale * 43.0f - 6.0f) < 1e-4f);

  // Without a hill there is nothing to guard.
  on_colony_destroyed(e, 0);
  e.step(1);
  assert(count_state(e, AntState::Guarding) == 0);
}

void test_alarm_calls_defenders_to_the_attack() {
  Config cfg = defense_config();
  cfg.castes[0][1].alarm_response = 1.0f;
  cfg.colony.alarm_radius = 20;
  cfg.colony.alarm_ticks = 30;
  Engine e(cfg);
  MapData m = open_map(64, 64);
  m.colonies = {{16, 32, 0}, {60, 60, 1}};
  e.initialize(m);
  const Grid& g = e.grid();
  const int near_fighter = e.spawn_ant(0, 1, g.idx(22, 32));
  const int far_fighter = e.spawn_ant(0, 1, g.idx(36, 5));
  const int worker = e.spawn_ant(0, 0, g.idx(22, 36));
  const int victim = e.spawn_ant(0, 0, g.idx(36, 32));
  const int attacker = e.spawn_ant(1, 0, g.idx(37, 32));
  e.ants()[victim].health = 10.0f;

  const ColonyExtra& x = e.colony_extra(0);
  assert(x.alarm_timer == 0);
  while (x.alarm_timer == 0) resolve_attack(e, attacker, Target{Target::Kind::Ant, victim});
  assert(x.alarm_x == 36 && x.alarm_y == 32 && x.alarm_timer == 30);
  assert(e.colony_extra(1).alarm_timer == 0);  // the attacker's own colony is not alarmed

  // A hit farther from the hill does not distract the colony, one closer to it does.
  raise_alarm(e, 0, g.idx(50, 32));
  assert(x.alarm_x == 36);
  e.kill_ant(attacker, DeathCause::Age);  // keep the fight from disturbing the walk
  for (int t = 0; t < 25; ++t) e.step(1);
  assert(e.ants()[near_fighter].state == static_cast<uint8_t>(AntState::Alarmed));
  assert(std::abs(e.ants()[near_fighter].x - 36) <= 4 && std::abs(e.ants()[near_fighter].y - 32) <= 4);
  assert(e.ants()[far_fighter].state == static_cast<uint8_t>(AntState::Searching));
  assert(e.ants()[worker].state == static_cast<uint8_t>(AntState::Searching));
  raise_alarm(e, 0, g.idx(20, 32));
  assert(x.alarm_x == 20 && x.alarm_timer == 30);

  for (int t = 0; t < 31; ++t) e.step(1);  // no further hit: the alarm fades
  assert(x.alarm_timer == 0 && count_state(e, AntState::Alarmed) == 0);
}

void test_guards_only_leave_the_edge_for_an_attack_on_the_hill() {
  Config cfg = defense_config();
  cfg.castes[0][1].guard_share = 1.0f;
  cfg.castes[0][1].alarm_response = 1.0f;
  cfg.colony.alarm_radius = 40;
  Engine e(cfg);
  MapData m = open_map(64, 64);
  m.colonies = {{32, 32, 0}};
  e.initialize(m);
  e.spawn_ant(0, 1, e.grid().idx(32, 29));
  raise_alarm(e, 0, e.grid().idx(50, 32));
  e.step(1);
  assert(count_state(e, AntState::Guarding) == 1);
  raise_alarm(e, 0, e.grid().idx(35, 32));  // at the hill's edge
  e.step(1);
  assert(count_state(e, AntState::Alarmed) == 1);
}

int main() {
  test_spawning();
  test_hill_full_postpones();
  test_combat_and_counters();
  test_hill_destruction();
  test_food_spawning();
  test_upkeep_and_starvation();
  test_upkeep_free_population_and_reserve();
  test_adaptive_caste_weights();
  test_hill_growth();
  test_colony_founding();
  test_killed_founder_drops_its_endowment();
  test_queen_income_restarts_an_empty_nest();
  test_survivors_rebuild_a_destroyed_colony();
  test_pantry_grows_with_the_hill();
  test_guards_patrol_the_edge_of_the_hill();
  test_alarm_calls_defenders_to_the_attack();
  test_guards_only_leave_the_edge_for_an_attack_on_the_hill();
  std::puts("p3_checks: OK");
  return 0;
}
