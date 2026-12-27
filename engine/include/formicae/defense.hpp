// defense.hpp - hill guards and alarm recruitment (spec section 7.11). Owner: P3 (M2).
#pragma once

namespace formicae {
class Engine;

// Called from colony_update(): counts down the alarm and sets how many ants stand guard.
void defense_update(Engine& e, int colony);

// Called for every hit on an ant or the hill of `colony`: calls its defenders to `cell`.
void raise_alarm(Engine& e, int colony, int cell);

// Called from ant_update() for an empty-handed ant with no enemy adjacent. Puts it on guard or on
// the way to an alarm and moves it; returns false when it has no such duty and should forage.
bool defender_update(Engine& e, int slot);

}  // namespace formicae
