// steering.hpp - one goal-directed step, shared by ants that travel to or patrol a place instead
// of following trails: founders (spec 7.8), guards and alarm responders (7.11). Owner: P3 (M2).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

#include "formicae/engine.hpp"

namespace formicae {

constexpr float HAZARD_WEIGHT = 0.2f;  // step weight factor of THORNS cells

// Cosine between each step direction (N, E, S, W) and the direction from `a` to (x, y); zeros when
// the ant already stands there.
inline std::array<float, 4> align_to(const Ant& a, int x, int y) {
  const float gx = static_cast<float>(x - a.x);
  const float gy = static_cast<float>(y - a.y);
  const float d = std::sqrt(gx * gx + gy * gy);
  const float inv = d > 0.0f ? 1.0f / d : 0.0f;
  return {-gy * inv, gx * inv, gy * inv, -gx * inv};
}

// Moves the ant to one of its enterable neighbour cells, drawn with weight_of(dir, cell) > 0, or
// uniformly with the species' random_move_prob. Pays the move cost; leaves no trail. Returns false
// when the ant stays put (no free cell, or not enough movement points yet).
template <class WeightFn>
bool steer_step(Engine& e, int slot, WeightFn&& weight_of) {
  Ant& a = e.ants()[slot];
  Grid& g = e.grid();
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
  if (count == 0) return false;

  int choice = 0;
  if (e.rng().next_float() < e.stats_of(a).random_move_prob) {
    choice = e.rng().next_int(count);
  } else {
    std::array<float, 4> weights{};
    float total = 0.0f;
    for (int k = 0; k < count; ++k) {
      weights[k] = weight_of(directions[k], neighbors.cell[directions[k]]);
      total += weights[k];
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
  if (a.move_acc < cost) return false;
  a.move_acc -= cost;
  g.occupancy[from] = NO_ANT;
  g.occupancy[to] = slot;
  a.x = static_cast<int16_t>(g.x_of(to));
  a.y = static_cast<int16_t>(g.y_of(to));
  a.last_dir = static_cast<int8_t>(dir);
  e.count_traffic(to);
  e.tread(to);
  return true;
}

}  // namespace formicae
