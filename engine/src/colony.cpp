// colony.cpp - colony lifecycle (spec sections 7.2, 7.3, 7.5-7.10). Owner: P3 (M2).
#include "formicae/colony.hpp"

#include <algorithm>

#include "formicae/defense.hpp"
#include "formicae/engine.hpp"
#include "formicae/founding.hpp"

namespace formicae {

namespace {

// Picks a caste index according to the effective spawn weights (7.6), restricted to the castes
// the species really has. Draws from the RNG only when more than one caste has a positive weight,
// so a run with the default ratio [1, 0, 0, 0] and no adaptive weights is bit-identical to one
// without castes (spec 5.2 acceptance).
int pick_caste(Engine& e, int colony) {
  const int castes = e.species_table().caste_count(e.colonies()[colony].species);
  if (castes <= 1) return 0;

  const std::array<float, MAX_CASTES> ratio = effective_caste_ratio(e, colony);
  float total = 0.0f;
  int weighted = 0, only = 0;
  for (int c = 0; c < castes; ++c) {
    if (ratio[c] <= 0.0f) continue;
    total += ratio[c];
    ++weighted;
    only = c;
  }
  if (weighted == 0) return 0;
  if (weighted == 1) return only;

  float roll = e.rng().next_float() * total;
  for (int c = 0; c < castes; ++c) {
    roll -= std::max(0.0f, ratio[c]);
    if (roll < 0.0f) return c;
  }
  return castes - 1;  // float rounding at the upper edge
}

// Ages the decaying sums behind the adaptive caste weights by one tick (7.6).
void decay_caste_feedback(Engine& e, ColonyExtra& extra) {
  const float keep = 1.0f - 1.0f / e.config().colony.caste_adapt_tau;
  extra.recent_combat_losses *= keep;
  extra.recent_income *= keep;
  extra.recent_upkeep *= keep;
}

// Whether ring cell `cell` may join the footprint of `colony` (spec 7.7): passable, no hazard, no
// food, no other hill, no hostile ant on it, and 4-adjacent to the colony's footprint.
bool can_claim(const Engine& e, int colony, int cell) {
  const Grid& g = e.grid();
  if (!g.is_passable(cell) || g.hazard[cell] > 0.0f || g.food_volume[cell] > 0.0f ||
      g.hill_at(cell) != NO_HILL)
    return false;
  const int occupant = g.occupant(cell);
  const int species = e.colonies()[colony].species;
  if (occupant != NO_ANT && e.hostile(species, e.ants()[occupant].species)) return false;
  for (int n : g.neighbors4(cell).cell)
    if (n >= 0 && g.hill_at(n) == colony) return true;
  return false;
}

// Claims every eligible cell of the square ring at Chebyshev distance `r` from the center. Two
// sweeps let corners and cells behind a blocked inner cell attach through ring cells claimed in
// the first sweep. Returns the number of cells claimed.
int claim_ring(Engine& e, int colony, int r) {
  Grid& g = e.grid();
  const ColonyRecord& c = e.colonies()[colony];
  int claimed = 0;
  for (int sweep = 0; sweep < 2; ++sweep)
    for (int dy = -r; dy <= r; ++dy)
      for (int dx = -r; dx <= r; dx += (dy == -r || dy == r) ? 1 : 2 * r) {
        if (!g.in_bounds(c.x + dx, c.y + dy)) continue;
        const int cell = g.idx(c.x + dx, c.y + dy);
        if (!can_claim(e, colony, cell)) continue;
        g.hill_id[cell] = static_cast<int16_t>(colony);
        ++claimed;
      }
  return claimed;
}

// Adds the next ring once the colony is populous and rich enough (spec 7.7). A ring with no
// eligible cell is retried on later ticks and costs nothing until it succeeds.
void grow_hill(Engine& e, int colony) {
  ColonyRecord& c = e.colonies()[colony];
  const ColonyParams& params = e.config().colony;
  const size_t ring = static_cast<size_t>(c.hill_radius - params.hill_radius);
  if (ring >= params.hill_growth_population.size()) return;
  if (c.population < params.hill_growth_population[ring]) return;
  if (c.stored_energy < params.hill_growth_cost) return;
  if (claim_ring(e, colony, c.hill_radius + 1) == 0) return;

  c.hill_radius += 1;
  c.stored_energy -= params.hill_growth_cost;
  c.max_health += params.hill_ring_health;
  c.health += params.hill_ring_health;
}

// This tick's upkeep (spec 7.5): upkeep_rate x the spawn cost of every live ant, priced per
// caste, scaled by the share of the population above upkeep_free_population.
double colony_upkeep(const Engine& e, int colony) {
  const ColonyParams& params = e.config().colony;
  const ColonyRecord& c = e.colonies()[colony];
  if (params.upkeep_rate <= 0.0f || c.population <= params.upkeep_free_population) return 0.0;

  const ColonyExtra& extra = e.colony_extra(colony);
  const SpeciesTable& table = e.species_table();
  double cost_sum = 0.0;
  for (int k = 0; k < table.caste_count(c.species); ++k)
    cost_sum += static_cast<double>(extra.caste_population[k]) *
                table.get(c.species, static_cast<uint8_t>(k)).cost;
  const double paying_share =
      static_cast<double>(c.population - params.upkeep_free_population) / c.population;
  return params.upkeep_rate * cost_sum * paying_share;
}

// Pays `upkeep` from the store. A store that cannot pay is emptied and the colony starves until it
// can pay again.
void pay_upkeep(Engine& e, int colony, double upkeep) {
  ColonyRecord& c = e.colonies()[colony];
  e.colony_extra(colony).recent_upkeep += upkeep;
  if (c.stored_energy >= upkeep) {
    c.stored_energy -= upkeep;
    c.starving = 0;
  } else {
    c.stored_energy = 0.0;
    c.starving = 1;
  }
}

}  // namespace

int find_free_footprint_cell(Engine& e, int colony_index) {
  const Grid& g = e.grid();
  const ColonyRecord& colony = e.colonies()[colony_index];
  const int r = colony.hill_radius;
  const int side = 2 * r + 1;
  const int total = side * side;

  const int offset = e.rng().next_int(total);
  for (int k = 0; k < total; ++k) {
    const int n = (offset + k) % total;
    const int x = colony.x - r + n % side;
    const int y = colony.y - r + n / side;
    if (!g.in_bounds(x, y)) continue;
    const int cell = g.idx(x, y);
    // hill_at() check: footprints of two colonies may overlap or be clipped by the map edge.
    if (g.hill_at(cell) == colony_index && g.is_passable(cell) && g.occupant(cell) == NO_ANT) return cell;
  }
  return -1;
}

std::array<float, MAX_CASTES> effective_caste_ratio(const Engine& e, int colony) {
  const ColonyRecord& c = e.colonies()[colony];
  const ColonyExtra& extra = e.colony_extra(colony);
  const ColonyParams& params = e.config().colony;

  const float losses = extra.recent_combat_losses;
  const float war = losses > 0.0f ? losses / (losses + params.war_ref) : 0.0f;
  // Share of the colony's recent needs that its income did not cover: 0 when deliveries far exceed
  // upkeep, 0.5 when they just match, 1 with no income at all. Needs upkeep_rate > 0.
  const double owed = extra.recent_upkeep;
  const float famine =
      owed > 0.0 ? static_cast<float>(owed / (owed + extra.recent_income)) : 0.0f;

  std::array<float, MAX_CASTES> ratio{};
  const std::vector<CasteDef>* castes =
      c.species < e.config().castes.size() ? &e.config().castes[c.species] : nullptr;
  const int count = e.species_table().caste_count(c.species);
  for (int k = 0; k < count; ++k) {
    ratio[k] = extra.caste_ratio[k];
    if (castes != nullptr && k < static_cast<int>(castes->size()))
      ratio[k] += (*castes)[k].war_weight * war + (*castes)[k].famine_weight * famine;
  }
  return ratio;
}

double pantry_capacity(const Engine& e, int colony) {
  const int side = 2 * e.colonies()[colony].hill_radius + 1;
  return static_cast<double>(e.config().colony.pantry_per_cell) * side * side;
}

void store_energy(Engine& e, int colony, double energy) {
  double& stored = e.colonies()[colony].stored_energy;
  const double capacity = pantry_capacity(e, colony);
  // A store above capacity (starting energy, reclaimed loot) is kept, but takes nothing more.
  if (capacity > 0.0) energy = std::clamp(capacity - stored, 0.0, energy);
  stored += energy;
}

// Whether survivors of destroyed `colony` may rebuild now (spec 7.9): its center cell is free of
// other hills and no hostile ant is within rebuild_enemy_radius cells (Chebyshev).
bool ruin_is_safe(const Engine& e, int colony) {
  const Grid& g = e.grid();
  const ColonyRecord& c = e.colonies()[colony];
  if (g.hill_at(g.idx(c.x, c.y)) != NO_HILL) return false;
  const int r = e.config().colony.rebuild_enemy_radius;
  for (int y = std::max(0, c.y - r); y <= std::min(g.H - 1, c.y + r); ++y)
    for (int x = std::max(0, c.x - r); x <= std::min(g.W - 1, c.x + r); ++x) {
      const int slot = g.occupant(g.idx(x, y));
      if (slot != NO_ANT && e.hostile(c.species, e.ants()[slot].species)) return false;
    }
  return true;
}

void ruin_update(Engine& e, int colony) {
  const ColonyParams& params = e.config().colony;
  if (params.rebuild_min_population == 0) return;
  ColonyExtra& extra = e.colony_extra(colony);
  if (extra.rebuild_timer > 0) {
    --extra.rebuild_timer;
    return;
  }
  if (e.colonies()[colony].population < params.rebuild_min_population) return;
  if (ruin_is_safe(e, colony)) e.revive_colony(colony);
}

void colony_update(Engine& e, int colony) {
  ColonyExtra& extra = e.colony_extra(colony);
  ColonyRecord& c = e.colonies()[colony];
  const ColonyParams& params = e.config().colony;
  // The queen keeps a small nest going, so one that lost its ants can restart (7.9).
  if (c.population < params.queen_income_population) store_energy(e, colony, params.queen_income);
  decay_caste_feedback(e, extra);
  defense_update(e, colony);
  const double upkeep = colony_upkeep(e, colony);
  pay_upkeep(e, colony, upkeep);
  grow_hill(e, colony);
  if (try_send_founder(e, colony)) return;  // the founder used this tick's spawn (7.8)

  if (extra.spawn_cooldown > 0) {
    --extra.spawn_cooldown;
    return;
  }

  if (c.population >= params.max_population) return;

  const int caste = pick_caste(e, colony);
  const float cost = e.species_table().get(c.species, static_cast<uint8_t>(caste)).cost;
  // Keep upkeep_reserve_ticks of upkeep in the store: do not breed into a famine (7.5).
  if (c.stored_energy < cost + params.upkeep_reserve_ticks * upkeep) return;

  const int cell = find_free_footprint_cell(e, colony);
  if (cell < 0) return;  // hill is full: postpone, no cooldown is started

  if (e.spawn_ant(colony, caste, cell) < 0) return;  // global ant cap reached: postpone
  c.stored_energy -= cost;
  extra.spawn_cooldown = static_cast<uint8_t>(std::clamp(params.spawn_cooldown, 0, 255));
}

void on_colony_destroyed(Engine& e, int colony) {
  Grid& g = e.grid();
  ColonyRecord& c = e.colonies()[colony];
  if (!c.alive) return;  // already handled (two attackers killing it in the same tick)

  c.alive = 0;
  c.health = 0.0f;
  c.starving = 0;  // survivors fall under the orphan rule instead
  e.colony_extra(colony).alarm_timer = 0;
  e.colony_extra(colony).rebuild_timer = static_cast<uint32_t>(e.config().colony.rebuild_delay);

  // Clear only cells that still belong to this colony (footprints may overlap).
  const int r = c.hill_radius;
  for (int dy = -r; dy <= r; ++dy)
    for (int dx = -r; dx <= r; ++dx) {
      if (!g.in_bounds(c.x + dx, c.y + dy)) continue;
      const int cell = g.idx(c.x + dx, c.y + dy);
      if (g.hill_at(cell) == colony) g.hill_id[cell] = NO_HILL;
    }

  // Stored energy becomes loot on the center cell for the enemy to carry away.
  const float loot_density = e.config().colony.loot_density;
  if (c.stored_energy > 0.0 && loot_density > 0.0f)
    e.add_food(g.idx(c.x, c.y), static_cast<float>(c.stored_energy / loot_density), loot_density);
  c.stored_energy = 0.0;

  --e.metrics().colonies_alive[c.species];
}

}  // namespace formicae
