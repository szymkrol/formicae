// climate.cpp - seasons, day and night, rain (spec section 3.1). Owner: P1 (M1).
#include <algorithm>
#include <cmath>

#include "formicae/engine.hpp"

namespace formicae {

namespace {

constexpr double TWO_PI = 6.283185307179586;
constexpr int WITHER_INTERVAL = 50; // ticks between two winter passes over the food layer

double cycle_phase(uint64_t tick, int length) {
    return static_cast<double>(tick % static_cast<uint64_t>(length)) / length;
}

} // namespace

float Engine::warmth() const {
    const int year = cfg_.climate.year_length;
    return year > 0 ? static_cast<float>(std::sin(TWO_PI * cycle_phase(tick_, year))) : 0.0f;
}

int Engine::season() const {
    const int year = cfg_.climate.year_length;
    // Summer and winter are centered on the warmth extremes; tick 0 is the middle of spring.
    return year > 0 ? static_cast<int>(cycle_phase(tick_, year) * 4.0 + 0.5) % 4 : -1;
}

float Engine::daylight() const {
    const int day = cfg_.climate.day_length;
    return day > 0 ? static_cast<float>(0.5 + 0.5 * std::sin(TWO_PI * cycle_phase(tick_, day)))
                   : 1.0f;
}

float Engine::food_abundance() const {
    return 1.0f + cfg_.climate.season_food_swing * warmth();
}

void Engine::climate_update() {
    const ClimateParams &cp = cfg_.climate;
    if (rain_left_ > 0) {
        --rain_left_;
    } else if (cp.rain_interval > 0 &&
               rng_.next_float() * static_cast<float>(cp.rain_interval) < 1.0f) {
        // Uniform in 0.5 .. 1.5 x rain_duration.
        rain_left_ = static_cast<uint32_t>(
            std::max(1, cp.rain_duration / 2 + rng_.next_int(cp.rain_duration + 1)));
    }
    activity_ = cp.day_length > 0
                    ? cp.night_activity + (1.0f - cp.night_activity) * daylight()
                    : 1.0f; // exactly 1, so runs without a climate stay bit-identical
    if (raining())
        activity_ *= cp.rain_activity;
    if (tick_ % WITHER_INTERVAL == 0)
        wither_food();
}

void Engine::wither_food() {
    const float rate = cfg_.climate.winter_wither * -warmth();
    if (rate <= 0.0f)
        return;
    // Whole cells wither rather than shrink: remains would keep counting toward food.max_food_cells
    // and block the spring growth.
    const float lost = 1.0f - std::pow(1.0f - rate, static_cast<float>(WITHER_INTERVAL));
    const int n = grid_.cells();
    for (int i = 0; i < n; ++i)
        if (grid_.food_volume[i] > 0.0f && rng_.next_float() < lost)
            grid_.food_volume[i] = grid_.food_density[i] = 0.0f;
}

} // namespace formicae
