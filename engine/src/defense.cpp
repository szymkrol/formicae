// defense.cpp - hill guards and alarm recruitment (spec section 7.11). Owner: P3 (M2).
#include "formicae/defense.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>

#include "formicae/engine.hpp"
#include "formicae/steering.hpp"

namespace formicae {

namespace {

constexpr int SAME_FIGHT_DISTANCE = 5;   // hits this close to the alarm point move it along
constexpr int RALLY_DISTANCE = 2;        // responders this close to the alarm point mill about
constexpr float ALARM_BETA = 2.0f;       // pull of the alarm point on a responder's step
constexpr float PATROL_FORWARD = 4.0f;   // guards walk on along the edge instead of dithering
constexpr float PATROL_BACKWARD = 0.1f;
constexpr float PATROL_RETURN = 4.0f;    // step weight back toward the patrol band
constexpr float PATROL_LEAVE = 0.05f;    // and away from it
constexpr uint32_t GUARD_SALT = 0x5bd1e995u;
constexpr uint32_t ALARM_SALT = 0x1b873593u;

// Fixed pseudo-random number in [0, 1) per ant and role. Roles need no storage in Ant and no RNG
// draw, and an ant keeps its role while the share that is compared against stays the same.
float role_draw(uint32_t id, uint32_t salt) {
  uint32_t h = (id ^ salt) * 0x9e3779b1u;
  h = (h ^ (h >> 16)) * 0x85ebca6bu;
  h ^= h >> 13;
  return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

// Cells between (x, y) and the square hill of `c`: 1 next to it, <= 0 inside.
int hill_distance(const ColonyRecord& c, int x, int y) {
  return std::max(std::abs(x - c.x), std::abs(y - c.y)) - c.hill_radius;
}

int64_t dist2(int ax, int ay, int bx, int by) {
  const int64_t dx = ax - bx, dy = ay - by;
  return dx * dx + dy * dy;
}

// How far from the hill a guard still counts as being at its post.
int guard_reach(const Engine& e) { return 2 * e.config().colony.guard_radius; }

bool is_guard(const Engine& e, const Ant& a) {
  const float share = e.config().castes[a.species][a.caste].guard_share;
  return share > 0.0f &&
         role_draw(a.id, GUARD_SALT) < share * e.colony_extra(a.colony).guard_scale &&
         hill_distance(e.colonies()[a.colony], a.x, a.y) <= guard_reach(e);
}

// Whether the colony's alarm calls this ant. Guards only leave the edge for a fight at the hill.
bool answers_alarm(const Engine& e, const Ant& a, bool guard) {
  const ColonyExtra& extra = e.colony_extra(a.colony);
  if (extra.alarm_timer == 0) return false;
  const int64_t r = e.config().colony.alarm_radius;
  if (dist2(a.x, a.y, extra.alarm_x, extra.alarm_y) > r * r) return false;
  if (guard)
    return hill_distance(e.colonies()[a.colony], extra.alarm_x, extra.alarm_y) <= guard_reach(e);
  return role_draw(a.id, ALARM_SALT) < e.config().castes[a.species][a.caste].alarm_response;
}

float hazard_factor(const Engine& e, int cell) {
  return e.grid().hazard[cell] > 0.0f ? HAZARD_WEIGHT : 1.0f;
}

bool rally_step(Engine& e, int slot) {
  const Ant& a = e.ants()[slot];
  const ColonyExtra& extra = e.colony_extra(a.colony);
  const bool arrived = std::max(std::abs(extra.alarm_x - a.x), std::abs(extra.alarm_y - a.y)) <=
                       RALLY_DISTANCE;
  const std::array<float, 4> align = align_to(a, extra.alarm_x, extra.alarm_y);
  const float forward = e.stats_of(a).forward_bonus;
  const int heading = a.last_dir;
  return steer_step(e, slot, [&, arrived](int dir, int cell) {
    const float pull = arrived ? 1.0f : std::clamp(1.0f + ALARM_BETA * align[dir], 0.1f, 3.0f);
    return pull * (dir == heading ? std::max(forward, 0.1f) : 1.0f) * hazard_factor(e, cell);
  });
}

bool patrol_step(Engine& e, int slot) {
  const Ant& a = e.ants()[slot];
  const ColonyRecord& home = e.colonies()[a.colony];
  const Grid& g = e.grid();
  const int width = e.config().colony.guard_radius;
  // Cells outside the patrol band of 1..guard_radius cells from the hill; 0 inside the band.
  auto off_band = [&](int x, int y) {
    const int d = hill_distance(home, x, y);
    return d < 1 ? 1 - d : std::max(0, d - width);
  };
  const int here = off_band(a.x, a.y);
  const int heading = a.last_dir;
  const int back = static_cast<int>(opposite(static_cast<Dir>(a.last_dir)));
  return steer_step(e, slot, [&, here, heading, back](int dir, int cell) {
    const int there = off_band(g.x_of(cell), g.y_of(cell));
    if (there < here) return PATROL_RETURN * hazard_factor(e, cell);  // even if it means turning
    float w = there > here ? PATROL_LEAVE : 1.0f;
    if (dir == heading) w *= PATROL_FORWARD;
    if (dir == back) w *= PATROL_BACKWARD;
    return w * hazard_factor(e, cell);
  });
}

}  // namespace

void defense_update(Engine& e, int colony) {
  ColonyExtra& extra = e.colony_extra(colony);
  if (extra.alarm_timer > 0) --extra.alarm_timer;

  const ColonyRecord& c = e.colonies()[colony];
  const std::vector<CasteDef>& castes = e.config().castes[c.species];
  float wanted = 0.0f;
  for (int k = 0; k < e.species_table().caste_count(c.species); ++k)
    wanted += castes[k].guard_share * static_cast<float>(extra.caste_population[k]);
  // One guard per guard_spacing cells of the innermost ring, so guards never wall in the foragers.
  const float posts =
      static_cast<float>(8 * (c.hill_radius + 1)) / static_cast<float>(e.config().colony.guard_spacing);
  extra.guard_scale = wanted > posts ? posts / wanted : 1.0f;
}

void raise_alarm(Engine& e, int colony, int cell) {
  const ColonyParams& params = e.config().colony;
  const ColonyRecord& c = e.colonies()[colony];
  if (params.alarm_radius <= 0 || !c.alive) return;
  ColonyExtra& extra = e.colony_extra(colony);
  const int x = e.grid().x_of(cell), y = e.grid().y_of(cell);
  if (extra.alarm_timer > 0) {
    // One alarm per colony: it follows its fight, and only a fight closer to the hill replaces it.
    const bool same_fight =
        std::max(std::abs(x - extra.alarm_x), std::abs(y - extra.alarm_y)) <= SAME_FIGHT_DISTANCE;
    const bool closer =
        dist2(x, y, c.x, c.y) < dist2(extra.alarm_x, extra.alarm_y, c.x, c.y);
    if (!same_fight && !closer) return;
  }
  extra.alarm_x = static_cast<int16_t>(x);
  extra.alarm_y = static_cast<int16_t>(y);
  extra.alarm_timer = static_cast<uint32_t>(params.alarm_ticks);
}

bool defender_update(Engine& e, int slot) {
  Ant& a = e.ants()[slot];
  bool guard = false, alarmed = false;
  if (e.colonies()[a.colony].alive) {
    guard = is_guard(e, a);
    alarmed = answers_alarm(e, a, guard);
  }
  if (!guard && !alarmed) {
    a.state = static_cast<uint8_t>(AntState::Searching);
    return false;
  }
  a.state = static_cast<uint8_t>(alarmed ? AntState::Alarmed : AntState::Guarding);
  const bool moved = alarmed ? rally_step(e, slot) : patrol_step(e, slot);
  // trail_age keeps counting, so an ant released far from home knows whether it is lost (5.4).
  if (e.grid().hill_at(e.grid().idx(a.x, a.y)) == a.colony)
    a.trail_age = 0;
  else if (moved && a.trail_age < std::numeric_limits<uint16_t>::max())
    ++a.trail_age;
  return true;
}

}  // namespace formicae
