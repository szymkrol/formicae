// founding.hpp - new colonies founded by founder ants (spec section 7.8). Owner: P3 (M2).
#pragma once

namespace formicae {
class Engine;

// Called from colony_update(): when `colony` is rich, populous and off its founding cooldown,
// spawns a founder on its hill that carries found_endowment energy to a chosen site. Returns
// true when a founder left (the caller then skips this tick's normal spawn).
bool try_send_founder(Engine& e, int colony);

// Called from ant_update() for a FOUNDING ant after the death checks: walks toward the site and
// founds the colony on arrival (or wherever it stands at its travel limit, if that spot is
// valid); dies at the travel limit otherwise, dropping the endowment as food.
void founder_update(Engine& e, int slot);

}  // namespace formicae
