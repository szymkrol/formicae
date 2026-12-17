// engine_smoke.cpp - minimal C++ checks without a test framework. Owner: P1; extend as needed.
#undef NDEBUG  // keep assert() active in Release builds, the checks are the whole point
#include <cassert>
#include <cmath>
#include <cstdio>

#include "formicae/engine.hpp"

using namespace formicae;

int main() {
  static_assert(sizeof(Ant) == 44 && sizeof(ColonyRecord) == 32);

  Config cfg;
  cfg.species = {{"Swarmer", SpeciesStats{}}};
  Engine engine(cfg);

  MapData map;
  map.width = 32;
  map.height = 32;
  const size_t n = 32u * 32u;
  map.terrain.assign(n, static_cast<uint8_t>(Terrain::Grass));
  map.food_volume.assign(n, 0.0f);
  map.food_density.assign(n, 0.0f);
  map.colonies.push_back({16, 16, 0});
  engine.initialize(map);

  // Slot storage: spawn an ant on a free footprint cell, kill it, run the pipeline.
  const int cell = engine.grid().idx(16, 16);
  const int slot = engine.spawn_ant(0, 0, cell);
  assert(slot >= 0 && engine.grid().occupant(cell) == slot);
  engine.kill_ant(slot, DeathCause::Age);
  assert(engine.grid().occupant(cell) == NO_ANT);
  engine.step(10);
  assert(engine.tick() == 10);

  // Pheromone cap and decay.
  engine.deposit(0, Channel::Food, 0, 5.0f);
  assert(engine.grid().pher_at(0, static_cast<int>(Channel::Food), 0) == P_MAX);
  engine.step(1);
  assert(engine.grid().pher_at(0, static_cast<int>(Channel::Food), 0) < P_MAX);

  // set_param("decay_scale") takes effect at the next tick (precomputed decay factors rebuilt).
  {
    Engine slow(cfg), fast(cfg);
    slow.initialize(map);
    fast.initialize(map);
    fast.set_param("decay_scale", 10.0);
    slow.deposit(0, Channel::Food, 0, 1.0f);
    fast.deposit(0, Channel::Food, 0, 1.0f);
    slow.step(1);
    fast.step(1);
    const int food = static_cast<int>(Channel::Food);
    assert(fast.grid().pher_at(0, food, 0) < slow.grid().pher_at(0, food, 0));
  }

  // Determinism: same seed, same random numbers.
  Rng a(7), b(7);
  for (int i = 0; i < 100; ++i) assert(a.next_u32() == b.next_u32());

  // Worn paths (spec 2.1): wear turns GRASS into PATH, and an abandoned PATH grows back.
  {
    Config pc = cfg;
    pc.colony.initial_energy = 0.0f;  // no ants: only the explicit treads below wear the ground
    pc.paths.path_wear = 10.0f;
    pc.paths.path_overgrow = 2.0f;
    pc.paths.path_wear_halflife = 100.0f;
    MapData pm = map;
    pm.terrain[pm.width * 3 + 3] = static_cast<uint8_t>(Terrain::Rock);
    Engine worn(pc);
    worn.initialize(pm);
    const Grid& g = worn.grid();
    const int grass = g.idx(5, 5), rock = g.idx(3, 3), hill = g.idx(16, 16);
    for (int k = 0; k < 20; ++k)
      for (int c : {grass, rock, hill}) worn.tread(c);
    worn.step(50);  // one wear interval: 20 x 2^(-50/100) = 14.1 >= 10
    assert(g.terrain[grass] == static_cast<uint8_t>(Terrain::Path));
    assert(g.move_cost[grass] == worn.config().terrain[static_cast<int>(Terrain::Path)].move_cost);
    assert(g.terrain[rock] == static_cast<uint8_t>(Terrain::Rock));
    assert(g.terrain[hill] == static_cast<uint8_t>(Terrain::Grass));  // hills are never worn
    assert(worn.metrics().terrain_changes == 1);
    worn.step(250);  // wear 14.1 / 2^2.5 = 2.5, then below 2 at the next interval
    assert(g.terrain[grass] == static_cast<uint8_t>(Terrain::Path));
    worn.step(50);
    assert(g.terrain[grass] == static_cast<uint8_t>(Terrain::Grass));
    assert(worn.metrics().terrain_changes == 2);

    // A painted PATH is permanent: set_terrain also sets the natural terrain.
    worn.set_terrain(7, 7, Terrain::Path);
    worn.step(100);
    assert(g.terrain[g.idx(7, 7)] == static_cast<uint8_t>(Terrain::Path));
  }

  // set_terrain() also updates the cell's pheromone decay (SAND evaporates twice as fast).
  {
    Config dc = cfg;
    dc.colony.initial_energy = 0.0f;
    dc.pheromone.diffusion = 0.0f;  // decay only
    Engine painted(dc);
    painted.initialize(map);
    painted.set_terrain(4, 4, Terrain::Sand);
    const int sand = painted.grid().idx(4, 4), grass = painted.grid().idx(6, 4);
    painted.deposit(0, Channel::Food, sand, 1.0f);
    painted.deposit(0, Channel::Food, grass, 1.0f);
    painted.step(1);
    const float rho = dc.pheromone.decay[static_cast<int>(Channel::Food)];
    const float at_sand = painted.grid().pher_at(0, static_cast<int>(Channel::Food), sand);
    const float at_grass = painted.grid().pher_at(0, static_cast<int>(Channel::Food), grass);
    assert(at_sand < at_grass && std::abs((1.0f - at_sand) - 2.0f * rho) < 1e-4f);
  }

  std::puts("engine_smoke: OK");
  return 0;
}
