// colony.hpp - colony records (spec section 7.1). Owner: P3 (M2).
#pragma once
#include <array>
#include <cstdint>

#include "formicae/types.hpp"

namespace formicae {

// Exposed to Python as colonies() (32 bytes, see COLONY_DTYPE in python/antsim_ui/types.py).
struct ColonyRecord {
  double stored_energy;   //  0
  float health;           //  8
  float max_health;       // 12
  uint32_t population;    // 16
  int16_t x, y;           // 20, 22  center cell
  uint8_t species;        // 24
  uint8_t alive;          // 25
  uint8_t starving;       // 26  1 while the store cannot pay this tick's upkeep (7.5)
  uint8_t hill_radius;    // 27  current footprint half-size, grows with the colony (7.7)
  uint8_t pad[4];         // 28
};
static_assert(sizeof(ColonyRecord) == 32, "ColonyRecord must stay 32 bytes");

// Engine-internal colony data, parallel array to ColonyRecord.
struct ColonyExtra {
  uint8_t spawn_cooldown = 0;
  std::array<float, MAX_CASTES> caste_ratio{1.f, 0.f, 0.f, 0.f};
  // Live ants of this colony per caste; sums to ColonyRecord::population. Upkeep is priced per
  // caste (7.5), so the engine keeps it current in spawn_ant() / kill_ant().
  std::array<uint32_t, MAX_CASTES> caste_population{};
  // Decaying sums over ~caste_adapt_tau ticks that drive the adaptive caste weights (7.6).
  float recent_combat_losses = 0.0f;
  double recent_income = 0.0;  // energy delivered
  double recent_upkeep = 0.0;  // upkeep owed, whether or not it could be paid
  uint32_t found_cooldown = 0;  // ticks until this colony may send the next founder (7.8)
  uint32_t rebuild_timer = 0;   // ticks after destruction before survivors may rebuild (7.9)
  // Defense (7.11). guard_scale is recomputed by every colony_update(), so snapshots skip it.
  float guard_scale = 0.0f;     // factor on guard_share that keeps guards within the hill's posts
  int16_t alarm_x = 0, alarm_y = 0;  // last attack, valid while alarm_timer > 0
  uint32_t alarm_timer = 0;     // ticks until the alarm fades
};

}  // namespace formicae

// ---------------------------------------------------------------------------------------------
// Entry points implemented by M2 (P3) and called by the engine (spec section 9.4).
// ---------------------------------------------------------------------------------------------
namespace formicae {
class Engine;

// Pipeline step 2, once per live colony: defense (7.11), upkeep (7.5), hill growth (7.7), founding (7.8), then
// the spawn rule (7.2).
void colony_update(Engine& e, int colony);

// First free cell of the colony's footprint, scanning from a random offset (7.2); -1 when full.
int find_free_footprint_cell(Engine& e, int colony);

// Spawn weights of `colony` right now: caste_ratio plus each caste's war_weight and
// famine_weight scaled by the colony's war and famine pressure (7.6). Zero beyond caste_count.
std::array<float, MAX_CASTES> effective_caste_ratio(const Engine& e, int colony);

// Energy the hill of `colony` can hold at its current size (7.10); 0 = unlimited.
double pantry_capacity(const Engine& e, int colony);

// Adds `energy` to the store as far as it fits in the pantry (7.10); the rest is lost.
void store_energy(Engine& e, int colony, double energy);

// Pipeline step 2, once per destroyed colony: rebuild by survivors (7.9).
void ruin_update(Engine& e, int colony);

// Called when a colony's health drops to 0 or below: loot food, clear footprint (7.3).
void on_colony_destroyed(Engine& e, int colony);
}  // namespace formicae
