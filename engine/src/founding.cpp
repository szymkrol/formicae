// founding.cpp - new colonies founded by founder ants (spec section 7.8). Owner: P3 (M2).
#include "formicae/founding.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>

#include "formicae/colony.hpp"
#include "formicae/engine.hpp"

namespace formicae {

namespace {

constexpr int kSiteTries = 24;        // candidate sites drawn per departure
constexpr float kGoalBeta = 2.0f;     // pull of the site on the founder's step choice
constexpr float kDangerAvoid = 2.0f;  // founders shy away from their species' DANGER trail
constexpr float kHazardWeight = 0.2f; // and from THORNS

int64_t dist2(int ax, int ay, int bx, int by) {
  const int64_t dx = ax - bx, dy = ay - by;
  return dx * dx + dy * dy;
}

// Squared distance from (x, y) to the nearest live hill hostile to `species`; INT64_MAX if none.
int64_t nearest_hostile_hill2(const Engine& e, int species, int x, int y) {
  int64_t best = std::numeric_limits<int64_t>::max();
  for (const ColonyRecord& c : e.colonies())
    if (c.alive && e.hostile(species, c.species)) best = std::min(best, dist2(x, y, c.x, c.y));
  return best;
}

// Whether a new hill of `species` may be centered on (x, y) (spec 7.8): its starting footprint
// lies in bounds on passable, hazard-free, food-free cells of no hill and holds no hostile ant; no
// live colony is closer than found_min_distance and no live hostile hill closer than
// found_enemy_distance.
bool site_ok(const Engine& e, int species, int x, int y) {
  const Grid& g = e.grid();
  const ColonyParams& p = e.config().colony;
  const int r = p.hill_radius;
  for (int dy = -r; dy <= r; ++dy)
    for (int dx = -r; dx <= r; ++dx) {
      if (!g.in_bounds(x + dx, y + dy)) return false;
      const int cell = g.idx(x + dx, y + dy);
      if (!g.is_passable(cell) || g.hazard[cell] > 0.0f || g.food_volume[cell] > 0.0f ||
          g.hill_at(cell) != NO_HILL)
        return false;
      const int occupant = g.occupant(cell);
      if (occupant != NO_ANT && e.hostile(species, e.ants()[occupant].species)) return false;
    }
  const int64_t min2 = static_cast<int64_t>(p.found_min_distance) * p.found_min_distance;
  const int64_t enemy2 = static_cast<int64_t>(p.found_enemy_distance) * p.found_enemy_distance;
  for (const ColonyRecord& c : e.colonies()) {
    if (!c.alive) continue;
    const int64_t d2 = dist2(x, y, c.x, c.y);
    if (d2 < min2 || (e.hostile(species, c.species) && d2 < enemy2)) return false;
  }
  return true;
}

// Draws kSiteTries offsets in the found_min_distance..found_max_distance annulus around the
// parent and keeps the valid site farthest from hostile hills. False when none is valid.
bool choose_site(Engine& e, const ColonyRecord& parent, int& site_x, int& site_y) {
  const ColonyParams& p = e.config().colony;
  const int reach = p.found_max_distance;
  const int64_t min2 = static_cast<int64_t>(p.found_min_distance) * p.found_min_distance;
  const int64_t max2 = static_cast<int64_t>(reach) * reach;
  int64_t best = -1;
  for (int k = 0; k < kSiteTries; ++k) {
    const int dx = e.rng().next_int(2 * reach + 1) - reach;
    const int dy = e.rng().next_int(2 * reach + 1) - reach;
    const int64_t d2 = static_cast<int64_t>(dx) * dx + static_cast<int64_t>(dy) * dy;
    if (d2 < min2 || d2 > max2) continue;
    const int x = parent.x + dx, y = parent.y + dy;
    if (!site_ok(e, parent.species, x, y)) continue;
    const int64_t score = nearest_hostile_hill2(e, parent.species, x, y);
    if (score > best) {
      best = score;
      site_x = x;
      site_y = y;
    }
  }
  return best >= 0;
}

// One step toward the site: weights favor directions aligned with it and the current heading,
// and avoid DANGER and THORNS; with random_move_prob the step is uniform. No trail is deposited.
void move_founder(Engine& e, int slot) {
  Ant& a = e.ants()[slot];
  Grid& g = e.grid();
  const ResolvedStats& st = e.stats_of(a);
  const int from = g.idx(a.x, a.y);
  const Neighbors4 neighbors = g.neighbors4(from);
  std::array<int, 4> directions{};
  int count = 0;
  for (int dir = 0; dir < 4; ++dir) {
    const int cell = neighbors.cell[dir];
    if (cell < 0 || !g.is_passable(cell) || g.occupant(cell) != NO_ANT) continue;
    const int hill = g.hill_at(cell);
    if (hill != NO_HILL && e.colonies()[hill].species != a.species) continue;
    directions[count++] = dir;
  }
  if (count == 0) return;

  int choice = 0;
  if (e.rng().next_float() < st.random_move_prob) {
    choice = e.rng().next_int(count);
  } else {
    const float gx = static_cast<float>(a.food_x - a.x);
    const float gy = static_cast<float>(a.food_y - a.y);
    const float d = std::sqrt(gx * gx + gy * gy);
    const float inv = d > 0.0f ? 1.0f / d : 0.0f;
    const std::array<float, 4> align{-gy * inv, gx * inv, gy * inv, -gx * inv};  // N, E, S, W
    std::array<float, 4> weights{};
    float total = 0.0f;
    for (int k = 0; k < count; ++k) {
      const int dir = directions[k];
      const int cell = neighbors.cell[dir];
      const float alarm = g.pher_at(a.species, static_cast<int>(Channel::Danger), cell);
      float w = std::clamp(1.0f + kGoalBeta * align[dir], 0.1f, 3.0f);
      w *= dir == a.last_dir ? st.forward_bonus : 1.0f;
      w *= std::clamp(1.0f - kDangerAvoid * alarm, 0.05f, 1.0f);
      w *= g.hazard[cell] > 0.0f ? kHazardWeight : 1.0f;
      weights[k] = w;
      total += w;
    }
    float roll = e.rng().next_float() * total;
    choice = count - 1;
    for (int k = 0; k < count; ++k) {
      roll -= weights[k];
      if (roll < 0.0f) {
        choice = k;
        break;
      }
    }
  }

  const int dir = directions[choice];
  const int to = neighbors.cell[dir];
  const float cost = g.cost_at(to);
  if (a.move_acc < cost) return;
  a.move_acc -= cost;
  g.occupancy[from] = NO_ANT;
  g.occupancy[to] = slot;
  a.x = static_cast<int16_t>(g.x_of(to));
  a.y = static_cast<int16_t>(g.y_of(to));
  a.last_dir = static_cast<int8_t>(dir);
  e.count_traffic(to);
  e.tread(to);
}

// Turns the founder's endowment into a new colony centered on its cell; the founder becomes the
// new colony's first worker. Dies (dropping the endowment) if the colony cap was reached meanwhile.
void found_here(Engine& e, int slot) {
  Ant& a = e.ants()[slot];
  const double energy = static_cast<double>(a.carried_volume) * a.carried_density;
  const int colony = e.add_colony(a.x, a.y, a.species, energy);
  if (colony < 0) {
    e.kill_ant(slot, DeathCause::Age);
    return;
  }
  e.reassign_ant(slot, colony);
  a.carried_volume = 0.0f;
  a.carried_density = 0.0f;
  a.state = static_cast<uint8_t>(AntState::Searching);
  a.food_x = a.food_y = -1;
  a.trail_age = 0;
  a.last_dir = static_cast<int8_t>(Dir::None);
}

}  // namespace

bool try_send_founder(Engine& e, int colony) {
  const ColonyParams& p = e.config().colony;
  if (p.found_energy <= 0.0f) return false;
  ColonyExtra& extra = e.colony_extra(colony);
  if (extra.found_cooldown > 0) {
    --extra.found_cooldown;
    return false;
  }
  ColonyRecord& c = e.colonies()[colony];
  if (c.stored_energy < p.found_energy || c.population < p.found_min_population) return false;
  if (e.colonies().size() >= static_cast<size_t>(p.max_colonies)) return false;

  // Restart the cooldown even without a site, so a crowded map is not resampled every tick.
  extra.found_cooldown = static_cast<uint32_t>(p.found_cooldown);
  int site_x = 0, site_y = 0;
  if (!choose_site(e, c, site_x, site_y)) return false;
  const int cell = find_free_footprint_cell(e, colony);
  if (cell < 0) return false;
  const int slot = e.spawn_ant(colony, 0, cell);
  if (slot < 0) return false;

  Ant& a = e.ants()[slot];
  a.state = static_cast<uint8_t>(AntState::Founding);
  a.food_x = static_cast<int16_t>(site_x);
  a.food_y = static_cast<int16_t>(site_y);
  // The endowment travels as food cargo, so a killed founder leaves it behind as loot (spec 6).
  a.carried_density = e.config().colony.loot_density;
  a.carried_volume = p.found_endowment / a.carried_density;
  c.stored_energy -= p.found_endowment;
  return true;
}

void founder_update(Engine& e, int slot) {
  Ant& a = e.ants()[slot];
  const ColonyParams& p = e.config().colony;
  if (a.trail_age < std::numeric_limits<uint16_t>::max()) ++a.trail_age;
  const bool arrived = std::max(std::abs(a.food_x - a.x), std::abs(a.food_y - a.y)) <= 1;
  const bool out_of_time = a.trail_age >= p.found_max_ticks;
  if ((arrived || out_of_time) && site_ok(e, a.species, a.x, a.y)) {
    found_here(e, slot);
    return;
  }
  if (out_of_time) {
    e.kill_ant(slot, DeathCause::Age);
    return;
  }
  move_founder(e, slot);
}

}  // namespace formicae
