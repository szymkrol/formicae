// ai.cpp - ant behaviour (spec sections 5.3 and 5.4). Owner: P2 (M2).
#include "formicae/ai.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

#include "formicae/combat.hpp"
#include "formicae/defense.hpp"
#include "formicae/engine.hpp"
#include "formicae/founding.hpp"

namespace formicae {

namespace {

constexpr float kGradMin = 0.5f;
constexpr float kGradMax = 2.0f;
// N, E, S, W as 1/256 of a turn (0 = north, increasing clockwise).
constexpr uint8_t kDirHeading[4] = {0, 64, 128, 192};
constexpr float kTwoPi = 6.283185307179586f;

uint8_t angle_u8(float dx, float dy) {
    // atan2(dx, -dy): north (0,-1) -> 0, east (1,0) -> +pi/2.
    const float turns = std::atan2(dx, -dy) / kTwoPi;
    const int raw = static_cast<int>(std::lround(turns * 256.0f));
    return static_cast<uint8_t>((raw % 256 + 256) % 256);
}

float heading_align(uint8_t heading, int dir) {
    const int delta = static_cast<int>(kDirHeading[dir]) - static_cast<int>(heading);
    return std::cos(kTwoPi * static_cast<float>(delta) / 256.0f);
}

bool on_friendly_hill(const Engine &e, const Ant &a, int cell) {
    const int hill = e.grid().hill_at(cell);
    return hill != NO_HILL && e.colonies()[hill].alive && e.colonies()[hill].species == a.species;
}

void resume_foraging(Ant &a) {
    a.state =
        static_cast<uint8_t>(a.carried_volume > 0.0f ? AntState::Returning : AntState::Searching);
}

void reverse_heading(Ant &a) {
    a.last_dir = static_cast<int8_t>(opposite(static_cast<Dir>(a.last_dir)));
}

bool is_lost(const Ant &a, const ResolvedStats &st) {
    if (st.lost_mult <= 0.0f)
        return false;
    const float limit =
        st.lost_mult * (a.state == static_cast<uint8_t>(AntState::Searching) ? st.trail_len_home
                                                                             : st.trail_len_food);
    return static_cast<float>(a.trail_age) >= limit;
}

bool has_food_memory(const Ant &a);

void deposit_trail(Engine &e, const Ant &a, const ResolvedStats &st, int cell) {
    if (a.state == static_cast<uint8_t>(AntState::Fleeing)) {
        e.deposit(a.species, Channel::Danger, cell, e.config().pheromone.hazard_alarm);
        return;
    }

    const bool searching = a.state == static_cast<uint8_t>(AntState::Searching);
    const float length = searching ? st.trail_len_home : st.trail_len_food;
    const float fade = std::max(0.0f, 1.0f - a.trail_age / length);
    const float amount =
        searching ? st.a_home * fade
                  : st.a_food * fade *
                        std::min(1.0f, a.carried_density / e.config().pheromone.food_density_ref);
    if (searching && !st.deposit_home_while_searching)
        return;
    if (!searching && !has_food_memory(a))
        return;
    e.deposit(a.species, searching ? Channel::Home : Channel::Food, cell, amount);
}

// Bookkeeping after an ant entered `cell`: trail age, home reset, trail deposit, traffic counter.
void finish_step(Engine &e, Ant &a, const ResolvedStats &st, int cell) {
    // Saturation prevents old trails from becoming fresh again after uint16_t wraps.
    if (a.trail_age < std::numeric_limits<uint16_t>::max())
        ++a.trail_age;
    if (a.state == static_cast<uint8_t>(AntState::Searching) && on_friendly_hill(e, a, cell))
        a.trail_age = 0;
    deposit_trail(e, a, st, cell);
    e.count_traffic(cell);
    e.tread(cell);
}

// Jam avoidance (stretch, MovementParams::friendly_swap). Called only when the ant has no free
// neighbour: if the cell straight ahead holds a moving same-species ant heading straight back,
// the two pass each other by swapping cells. Both pay their move cost; no random numbers are used.
void try_friendly_swap(Engine &e, int slot, const ResolvedStats &st) {
    Ant &a = e.ants()[slot];
    if (a.last_dir < 0)
        return;
    Grid &g = e.grid();
    const int from = g.idx(a.x, a.y);
    const Dir ahead = static_cast<Dir>(a.last_dir);
    const int to = g.neighbors4(from).cell[a.last_dir];
    if (to < 0 || g.occupant(to) == NO_ANT)
        return;
    const int other = g.occupant(to);
    Ant &b = e.ants()[other];
    if (!is_alive(b) || b.species != a.species ||
        b.state == static_cast<uint8_t>(AntState::Fighting) ||
        b.last_dir != static_cast<int8_t>(opposite(ahead)))
        return;
    const ResolvedStats &sb = e.stats_of(b);
    const float cost_a = g.cost_at(to);
    const float cost_b = g.cost_at(from);
    if (a.move_acc < cost_a || b.move_acc < cost_b)
        return;

    a.move_acc -= cost_a;
    b.move_acc -= cost_b;
    g.occupancy[from] = other;
    g.occupancy[to] = slot;
    std::swap(a.x, b.x);
    std::swap(a.y, b.y);
    finish_step(e, a, st, to);
    finish_step(e, b, sb, from);
}

bool has_food_memory(const Ant &a) { return a.food_x >= 0 && a.food_y >= 0; }

void clear_food_memory(Ant &a) {
    a.food_x = -1;
    a.food_y = -1;
}

bool goal_mode_active(const Ant &a, const ResolvedStats &) {
    return a.state == static_cast<uint8_t>(AntState::Searching) && a.carried_volume <= 0.0f &&
           has_food_memory(a) && a.explore_timer == 0;
}

bool near_remembered_food(const Ant &a) {
    if (!has_food_memory(a))
        return false;
    const int dx = std::abs(static_cast<int>(a.x) - a.food_x);
    const int dy = std::abs(static_cast<int>(a.y) - a.food_y);
    return std::max(dx, dy) <= 1;
}

void erase_local_food(Engine &e, Ant &a, const ResolvedStats &st, int cell) {
    Grid &g = e.grid();
    float &p = g.plane(a.species, static_cast<int>(Channel::Food))[cell];
    p *= std::clamp(st.food_erase_factor, 0.0f, 1.0f);
    a.explore_timer = static_cast<uint8_t>(std::max<int>(a.explore_timer, st.explore_ticks));
}

bool maybe_active_erase(Engine &e, Ant &a, const ResolvedStats &st, int cell, bool picked_food) {
    if (picked_food || a.state != static_cast<uint8_t>(AntState::Searching) ||
        on_friendly_hill(e, a, cell) || a.explore_timer != 0)
        return false;
    Grid &g = e.grid();
    if (g.food_volume[cell] > 0.0f)
        return false;
    for (int n : g.neighbors4(cell).cell)
        if (n >= 0 && g.food_volume[n] > 0.0f)
            return false;
    float *food = g.plane(a.species, static_cast<int>(Channel::Food));
    const float cur = food[cell];
    if (cur < st.food_erase_tau)
        return false;
    float max_n = cur;
    for (int n : g.neighbors4(cell).cell)
        if (n >= 0)
            max_n = std::max(max_n, food[n]);
    if (max_n - cur > st.food_erase_delta)
        return false;
    erase_local_food(e, a, st, cell);
    return true;
}

void move_ant(Engine &e, int slot, const ResolvedStats &st) {
    Ant &a = e.ants()[slot];
    Grid &g = e.grid();
    const int from = g.idx(a.x, a.y);
    const Neighbors4 neighbors = g.neighbors4(from);
    const int reverse = static_cast<int>(opposite(static_cast<Dir>(a.last_dir)));
    std::array<int, 4> directions{};
    int count = 0;
    int fallback = -1;
    for (int dir = 0; dir < 4; ++dir) {
        const int cell = neighbors.cell[dir];
        if (cell < 0 || !g.is_passable(cell) || g.occupant(cell) != NO_ANT)
            continue;
        const int hill = g.hill_at(cell);
        if (hill != NO_HILL && e.colonies()[hill].species != a.species)
            continue;
        if (dir == reverse)
            fallback = dir;
        else
            directions[count++] = dir;
    }
    if (count == 0 && fallback >= 0)
        directions[count++] = fallback;
    if (count == 0) {
        if (e.config().movement.friendly_swap)
            try_friendly_swap(e, slot, st);
        return;
    }

    const bool fleeing = a.state == static_cast<uint8_t>(AntState::Fleeing);
    const bool searching = a.state == static_cast<uint8_t>(AntState::Searching);
    const bool returning = a.state == static_cast<uint8_t>(AntState::Returning);
    const bool lost = (searching || returning) && is_lost(a, st);
    const bool goal_mode = goal_mode_active(a, st);
    const bool lost_searching = searching && lost && !goal_mode && a.carried_volume <= 0.0f;
    const bool ignore_food_pher = searching && a.explore_timer > 0;
    const Channel channel = (searching && !lost_searching && !goal_mode) ? Channel::Food : Channel::Home;
    const PheromoneParams &pp = e.config().pheromone;
    const MovementParams &mv = e.config().movement;
    const float *plane = g.plane(a.species, static_cast<int>(channel));
    auto tau_at = [&](int dx, int dy) {
        const int x = a.x + dx;
        const int y = a.y + dy;
        if (ignore_food_pher && channel == Channel::Food)
            return 0.0f;
        return g.in_bounds(x, y) ? plane[g.idx(x, y)] : 0.0f;
    };
    float tau_max = 0.0f;
    float tau_min = 1.0f;
    float nx = 0.0f;
    float ny = 0.0f;
    if (pp.grad_beta > 0.0f) {
        const float nw = tau_at(-1, -1), n = tau_at(0, -1), ne = tau_at(1, -1);
        const float w = tau_at(-1, 0), c = tau_at(0, 0), e0 = tau_at(1, 0);
        const float sw = tau_at(-1, 1), s = tau_at(0, 1), se = tau_at(1, 1);
        tau_max = std::clamp(std::max({nw, n, ne, w, c, e0, sw, s, se}), 0.0f, 1.0f);
        tau_min = std::clamp(std::min({nw, n, ne, w, c, e0, sw, s, se}), 0.0f, 1.0f);
        const float gx = (ne + 2.0f * e0 + se) - (nw + 2.0f * w + sw);
        const float gy = (sw + 2.0f * s + se) - (nw + 2.0f * n + ne);
        nx = gx * 0.25f;
        ny = gy * 0.25f;
    } else {
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const float tau = tau_at(dx, dy);
                tau_max = std::max(tau_max, tau);
                tau_min = std::min(tau_min, tau);
            }
        tau_max = std::clamp(tau_max, 0.0f, 1.0f);
        tau_min = std::clamp(tau_min, 0.0f, 1.0f);
    }

    const float s_trail = std::min(1.0f, tau_max / mv.noise_tau_ref);
    const float trail_directionality =
        std::min(1.0f, (tau_max - tau_min) / mv.noise_tau_ref);
    const float nav_confidence =
        1.0f - tau_max * (0.5f + 0.5f * trail_directionality);
    const float damp_eff = std::clamp(st.noise_damp * mv.noise_damp_scale, 0.0f, 1.0f);
    const float p_rnd = st.random_move_prob * (1.0f - damp_eff * s_trail) *
                         (goal_mode ? std::clamp(st.goal_random_move_frac, 0.0f, 1.0f) : 1.0f);
    const float r = e.rng().next_float();
    // Bare-ground exploration: SEARCHING ants with a weak FOOD trail.
    const bool exploring = searching && a.carried_volume <= 0.0f && !goal_mode && !lost_searching &&
                           s_trail < 1.0f;

    std::array<float, 4> nest_align{0.0f, 0.0f, 0.0f, 0.0f};
    bool have_nest_align = false;
    if (e.colonies()[a.colony].alive) {
        const ColonyRecord &home = e.colonies()[a.colony];
        const float hx = static_cast<float>(home.x - a.x);
        const float hy = static_cast<float>(home.y - a.y);
        const float d2 = hx * hx + hy * hy;
        if (d2 > 0.0f) {
            const float inv = 1.0f / std::sqrt(d2);
            nest_align = {-hy * inv, hx * inv, hy * inv, -hx * inv};
            have_nest_align = true;
        }
    }

    if (exploring && st.heading_beta > 0.0f) {
        if (on_friendly_hill(e, a, from)) {
            if (have_nest_align) {
                const ColonyRecord &home = e.colonies()[a.colony];
                a.heading = angle_u8(static_cast<float>(a.x - home.x),
                                     static_cast<float>(a.y - home.y));
            } else if (a.last_dir >= 0) {
                a.heading = kDirHeading[a.last_dir];
            } else {
                a.heading = static_cast<uint8_t>(e.rng().next_int(256));
            }
        } else if (st.heading_turn > 0) {
            const int span = 2 * st.heading_turn + 1;
            const int delta = e.rng().next_int(span) - st.heading_turn;
            a.heading = static_cast<uint8_t>((static_cast<int>(a.heading) + delta) & 255);
        }
    }

    int choice = 0;
    bool used_random = false;
    if (r < p_rnd) {
        choice = e.rng().next_int(count);
        used_random = true;
    } else {
        std::array<float, 4> nav{1.0f, 1.0f, 1.0f, 1.0f};
        const bool use_nav = fleeing || returning || lost_searching;
        const float beta_eff = st.nav_beta * mv.nav_scale;
        if (use_nav && !goal_mode && beta_eff > 0.0f && have_nest_align) {
            const float conf = 1.0f;
            const float k = beta_eff * conf * nav_confidence;
            for (int dir = 0; dir < 4; ++dir)
                nav[dir] = std::clamp(1.0f + k * nest_align[dir], mv.nav_min, mv.nav_max);
        }

        std::array<float, 4> goal{1.0f, 1.0f, 1.0f, 1.0f};
        if (goal_mode && st.goal_beta > 0.0f) {
            const float gx = static_cast<float>(a.food_x - a.x);
            const float gy = static_cast<float>(a.food_y - a.y);
            const float d2 = gx * gx + gy * gy;
            if (d2 > 0.0f) {
                const float inv = 1.0f / std::sqrt(d2);
                const std::array<float, 4> align{-gy * inv, gx * inv, gy * inv, -gx * inv};
                for (int dir = 0; dir < 4; ++dir)
                    goal[dir] = std::clamp(1.0f + st.goal_beta * align[dir], 0.3f, 3.0f);
            }
        }

        std::array<float, 4> out{1.0f, 1.0f, 1.0f, 1.0f};
        if (exploring && st.out_beta > 0.0f && have_nest_align) {
            const float k = st.out_beta * (1.0f - s_trail);
            for (int dir = 0; dir < 4; ++dir)
                out[dir] = std::clamp(1.0f - k * nest_align[dir], mv.nav_min, mv.nav_max);
        }

        std::array<float, 4> head{1.0f, 1.0f, 1.0f, 1.0f};
        if (exploring && st.heading_beta > 0.0f) {
            for (int dir = 0; dir < 4; ++dir)
                head[dir] =
                    std::clamp(1.0f + st.heading_beta * heading_align(a.heading, dir), 0.2f, 3.0f);
        }

        const float danger_k = g.pher_at(a.species, static_cast<int>(Channel::Home), from) >= 0.9f
                                   ? st.danger_k_home
                                   : st.danger_k;
        std::array<double, 4> weights{};
        double largest_trail = 0.0;
        for (int k = 0; k < count; ++k) {
            const int dir = directions[k];
            if (dir == a.last_dir && st.forward_bonus == 0.0f)
                continue;
            const float pher = (ignore_food_pher && channel == Channel::Food)
                                   ? 0.0f
                                   : g.pher_at(a.species, static_cast<int>(channel),
                                               neighbors.cell[dir]);
            weights[k] = static_cast<double>(e.config().pheromone.epsilon) + pher;
            largest_trail = std::max(largest_trail, weights[k]);
        }
        double total = 0.0;
        for (int k = 0; k < count; ++k) {
            if (weights[k] == 0.0)
                continue;
            const int dir = directions[k];
            const int cell = neighbors.cell[dir];
            const float fwd = dir == a.last_dir ? st.forward_bonus : 1.0f;
            const float alarm = g.pher_at(a.species, static_cast<int>(Channel::Danger), cell);
            const float danger = fleeing ? 1.0f : std::clamp(1.0f - danger_k * alarm, 0.05f, 3.0f);
            // Divide out a common factor so even large alpha values retain a nonzero total.
            weights[k] = std::pow(weights[k] / largest_trail, st.alpha) * fwd * danger;
            if (pp.grad_beta > 0.0f && !(ignore_food_pher && channel == Channel::Food)) {
                const float align_g = nx * DX[dir] + ny * DY[dir];
                const float grad = std::clamp(1.0f + pp.grad_beta * align_g, kGradMin, kGradMax);
                weights[k] *= grad;
            }
            float fresh = 1.0f;
            if (exploring && st.fresh_k > 0.0f) {
                // Ignore HOME only on the ant's own hill beacon. Saturated HOME elsewhere is
                // still strongly explored ground and must remain unattractive.
                if (!on_friendly_hill(e, a, cell)) {
                    const float home_p =
                        g.pher_at(a.species, static_cast<int>(Channel::Home), cell);
                    fresh = std::max(0.1f, std::exp(-st.fresh_k * home_p));
                }
            }
            weights[k] *= nav[dir] * goal[dir] * out[dir] * head[dir] * fresh;
            total += weights[k];
        }
        double roll = e.rng().next_float() * total;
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
    if (a.move_acc < cost)
        return;

    a.move_acc -= cost;
    g.occupancy[from] = NO_ANT;
    g.occupancy[to] = slot;
    a.x = static_cast<int16_t>(g.x_of(to));
    a.y = static_cast<int16_t>(g.y_of(to));
    a.last_dir = static_cast<int8_t>(dir);
    if (exploring && st.heading_beta > 0.0f && used_random)
        a.heading = kDirHeading[dir];
    finish_step(e, a, st, to);
}

bool pick_up_food(Engine &e, Ant &a, const ResolvedStats &st, int cell) {
    if (a.carried_volume > 0.0f || st.carry_capacity <= 0.0f)
        return false;

    Grid &g = e.grid();
    int source = cell;
    for (int neighbor : g.neighbors4(cell).cell)
        if (neighbor >= 0 && g.food_volume[neighbor] > g.food_volume[source])
            source = neighbor;
    if (g.food_volume[source] <= 0.0f)
        return false;

    a.carried_volume = std::min(st.carry_capacity, g.food_volume[source]);
    a.carried_density = g.food_density[source];
    g.food_volume[source] -= a.carried_volume;
    if (g.food_volume[source] == 0.0f)
        g.food_density[source] = 0.0f;
    a.state = static_cast<uint8_t>(AntState::Returning);
    a.trail_age = 0;
    a.food_x = static_cast<int16_t>(g.x_of(source));
    a.food_y = static_cast<int16_t>(g.y_of(source));
    a.fidelity_fail = 0;
    a.explore_timer = 0;
    reverse_heading(a);
    deposit_trail(e, a, st, cell);
    return true;
}

} // namespace

void ant_update(Engine &e, int slot) {
    Ant &a = e.ants()[slot];
    if (!is_alive(a))
        return;
    const ResolvedStats &st = e.stats_of(a);
    if (a.explore_timer > 0)
        --a.explore_timer;
    if (a.health <= 0.0f) {
        e.kill_ant(slot, DeathCause::Combat);
        return;
    }
    if (a.age >= st.max_age || ++a.age >= st.max_age) {
        e.kill_ant(slot, DeathCause::Age);
        return;
    }
    // Orphanhood is species-wide: another colony can support survivors of a destroyed nest.
    if (e.metrics().colonies_alive[a.species] == 0) {
        a.health -= st.orphan_loss * st.max_health;
        if (a.health <= 0.0f) {
            e.kill_ant(slot, DeathCause::Orphan);
            return;
        }
    }
    // A colony whose store cannot pay upkeep starves all of its ants (spec 7.5).
    if (e.colonies()[a.colony].starving) {
        a.health -= e.config().colony.starvation_loss * st.max_health;
        if (a.health <= 0.0f) {
            e.kill_ant(slot, DeathCause::Starvation);
            return;
        }
    }

    Grid &g = e.grid();
    const int cell = g.idx(a.x, a.y);
    a.move_acc = std::min(2.0f, a.move_acc + st.speed * e.activity());
    if (g.hazard[cell] > 0.0f) {
        a.health -= g.hazard[cell];
        e.deposit(a.species, Channel::Danger, cell, e.config().pheromone.hazard_alarm);
        if (a.health <= 0.0f) {
            e.kill_ant(slot, DeathCause::Hazard);
            return;
        }
    }
    // Founders neither fight nor forage: they only travel to their site (spec 7.8).
    if (a.state == static_cast<uint8_t>(AntState::Founding)) {
        founder_update(e, slot);
        return;
    }

    const Target target = find_target(e, slot);
    const bool enemy_adjacent = target.kind != Target::Kind::None;
    if (enemy_adjacent && a.health / st.max_health < st.flee_threshold) {
        a.state = static_cast<uint8_t>(AntState::Fleeing);
        a.timer = static_cast<uint8_t>(std::clamp(st.flee_ticks, 0, 255));
    }
    // Fleeing must take precedence over attacking, including the tick that starts the retreat.
    if (a.state == static_cast<uint8_t>(AntState::Fleeing)) {
        if (a.timer > 0 && !on_friendly_hill(e, a, cell))
            move_ant(e, slot, st);
        if (a.timer > 0)
            --a.timer;
        const bool at_home = on_friendly_hill(e, a, g.idx(a.x, a.y));
        if (a.timer == 0 || at_home) {
            a.timer = 0;
            resume_foraging(a);
            if (at_home && a.carried_volume == 0.0f)
                a.trail_age = 0;
        }
        return;
    }
    if (enemy_adjacent &&
        (a.state != static_cast<uint8_t>(AntState::Returning) || st.defend_while_carrying)) {
        a.state = static_cast<uint8_t>(AntState::Fighting);
        resolve_attack(e, slot, target);
        return;
    }
    if (a.state == static_cast<uint8_t>(AntState::Fighting))
        resume_foraging(a);
    // Guards and ants called by an alarm do not forage (spec 7.11).
    if (a.state != static_cast<uint8_t>(AntState::Returning) && a.carried_volume <= 0.0f &&
        defender_update(e, slot))
        return;

    if (a.state == static_cast<uint8_t>(AntState::Searching)) {
        if (on_friendly_hill(e, a, cell))
            a.trail_age = 0;
        if (goal_mode_active(a, st) && is_lost(a, st)) {
            clear_food_memory(a);
            a.explore_timer = static_cast<uint8_t>(std::max<int>(a.explore_timer, st.explore_ticks));
            a.fidelity_fail = static_cast<uint8_t>(std::min<int>(255, a.fidelity_fail + 1));
        }
        const bool goal_before = goal_mode_active(a, st);
        const bool picked = pick_up_food(e, a, st, cell);
        if (picked)
            return;
        if (goal_before && near_remembered_food(a) && has_food_memory(a)) {
            clear_food_memory(a);
            a.explore_timer = static_cast<uint8_t>(std::max<int>(a.explore_timer, st.explore_ticks));
            a.fidelity_fail = static_cast<uint8_t>(std::min<int>(255, a.fidelity_fail + 1));
            erase_local_food(e, a, st, cell);
        }
        maybe_active_erase(e, a, st, cell, false);
    } else if (a.state == static_cast<uint8_t>(AntState::Returning) &&
               on_friendly_hill(e, a, cell)) {
        e.metrics().deliveries[a.species] += 1;
        e.metrics().return_steps_sum[a.species] += a.trail_age;
        const int hill = g.hill_at(cell);
        const double energy = static_cast<double>(a.carried_volume) * a.carried_density;
        store_energy(e, hill, energy);
        // The full load counts as income even when the pantry is full: that is no famine.
        e.colony_extra(hill).recent_income += energy;  // feeds the caste feedback (spec 7.6)
        a.carried_volume = 0.0f;
        a.carried_density = 0.0f;
        a.state = static_cast<uint8_t>(AntState::Searching);
        a.trail_age = 0;
        reverse_heading(a);
        if (!has_food_memory(a) || e.rng().next_float() >= st.p_fid)
            clear_food_memory(a);
        return;
    }
    move_ant(e, slot, st);
}

} // namespace formicae
