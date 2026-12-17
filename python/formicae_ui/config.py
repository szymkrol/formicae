"""Configuration loading and validation (spec section 11, interface I5). Owner: P4 (M0)."""

from __future__ import annotations

import json
import math
from pathlib import Path
from typing import Any

from formicae_ui.types import MAX_CASTES, MAX_COLONIES, MAX_HILL_RADIUS, S_MAX

SECTIONS = {
    "world",
    "time",
    "pheromone",
    "movement",
    "food",
    "terrain",
    "species",
    "colony",
    "paths",
    "climate",
    "hostility",
    "render",
    "analytics",
    "seeds",
    "max_ants_total",
    "enable_heatmaps",
}

SECTION_KEYS = {
    "world": {"width", "height", "n_colonies"},
    "time": {"base_tps", "frame_budget_ms"},
    "pheromone": {
        "decay",
        "decay_scale",
        "diffusion",
        "cutoff",
        "hit_alarm",
        "death_alarm",
        "hazard_alarm",
        "home_beacon",
        "food_density_ref",
        "epsilon",
        "grad_beta",
        "tau_cap",
    },
    "movement": {"nav_min", "nav_max", "noise_tau_ref", "friendly_swap"},
    "food": {
        "spawn_interval",
        "spawn_prob",
        "max_food_cells",
        "cluster_radius_min",
        "cluster_radius_max",
        "volume_min",
        "volume_max",
        "density_min",
        "density_max",
    },
    "colony": {
        "hill_radius",
        "max_health",
        "initial_energy",
        "max_population",
        "spawn_cooldown",
        "loot_density",
        "upkeep_rate",
        "starvation_loss",
        "upkeep_free_population",
        "upkeep_reserve_ticks",
        "caste_adapt_tau",
        "war_ref",
        "hill_growth_population",
        "hill_growth_cost",
        "hill_ring_health",
        "found_energy",
        "found_endowment",
        "found_min_population",
        "found_cooldown",
        "found_min_distance",
        "found_max_distance",
        "found_enemy_distance",
        "found_max_ticks",
        "max_colonies",
        "queen_income",
        "queen_income_population",
        "rebuild_min_population",
        "rebuild_delay",
        "rebuild_enemy_radius",
        "pantry_per_cell",
        "guard_radius",
        "guard_spacing",
        "alarm_radius",
        "alarm_ticks",
    },
    "paths": {"path_wear", "path_overgrow", "path_wear_halflife"},
    "climate": {
        "year_length",
        "season_food_swing",
        "winter_wither",
        "day_length",
        "night_activity",
        "rain_interval",
        "rain_duration",
        "rain_activity",
        "rain_washout",
    },
    "seeds": {"sim_seed"},
    "render": {"window", "sidebar_width", "target_fps"},
    "analytics": {"sample_every_ticks", "redraw_seconds", "history_samples"},
}
TERRAIN_KEYS = {"name", "move_cost", "evap_mod", "passable", "hazard_damage"}
SPECIES_KEYS = {
    "name",
    "castes",
    "max_health",
    "max_age",
    "flee_threshold",
    "flee_ticks",
    "speed",
    "random_move_prob",
    "alpha",
    "forward_bonus",
    "nav_beta",
    "noise_damp",
    "damage",
    "armor",
    "accuracy",
    "defend_while_carrying",
    "cost",
    "carry_capacity",
    "a_home",
    "a_food",
    "trail_len_home",
    "trail_len_food",
    "danger_k",
    "danger_k_home",
    "orphan_loss",
    "lost_mult",
    "p_fid",
    "goal_beta",
    "goal_random_move_frac",
    "explore_ticks",
    "food_erase_factor",
    "food_erase_tau",
    "food_erase_delta",
    "deposit_home_while_searching",
    "out_beta",
    "fresh_k",
    "heading_beta",
    "heading_turn",
    "caste_ratio",
}
CASTE_KEYS = {
    "name",
    "max_health_mul",
    "damage_mul",
    "armor_mul",
    "speed_mul",
    "carry_mul",
    "cost_mul",
    "random_move_prob_add",
    "a_home_mul",
    "a_food_mul",
    "danger_k_add",
    "defend_while_carrying",
    "war_weight",
    "famine_weight",
    "guard_share",
    "alarm_response",
}
# Terrain ids of spec section 2: the engine indexes the terrain table by id, so order matters.
TERRAIN_NAMES = ("GRASS", "SAND", "MUD", "PATH", "ROCK", "WATER", "THORNS")
SPECIES_RANGES = {
    "max_health": (0, None, False),
    "max_age": (1, 2**32 - 1, True),
    "flee_threshold": (0, 1, False),
    "flee_ticks": (0, 255, True),
    "speed": (0, 1, False),
    "random_move_prob": (0, 1, False),
    "alpha": (0, None, False),
    "forward_bonus": (0, None, False),
    "nav_beta": (0, 8, False),
    "noise_damp": (0, 1, False),
    "p_fid": (0, 1, False),
    "goal_beta": (0, None, False),
    "goal_random_move_frac": (0, 1, False),
    "explore_ticks": (0, 255, True),
    "food_erase_factor": (0, 1, False),
    "food_erase_tau": (0, 1, False),
    "food_erase_delta": (0, 1, False),
    "out_beta": (0, None, False),
    "fresh_k": (0, None, False),
    "heading_beta": (0, None, False),
    "heading_turn": (0, 128, True),
    "damage": (0, None, False),
    "armor": (0, None, False),
    "accuracy": (0, 1, False),
    "cost": (0, None, False),
    "carry_capacity": (0, None, False),
    "a_home": (0, None, False),
    "a_food": (0, None, False),
    "trail_len_home": (0, None, False),
    "trail_len_food": (0, None, False),
    "danger_k": (None, None, False),
    "danger_k_home": (None, None, False),
    "orphan_loss": (0, 1, False),
    "lost_mult": (0, None, False),
}
CASTE_RANGES = {
    "max_health_mul": (0, None, False),
    "damage_mul": (0, None, False),
    "armor_mul": (0, None, False),
    "speed_mul": (0, None, False),
    "carry_mul": (0, None, False),
    "cost_mul": (0, None, False),
    "random_move_prob_add": (None, None, False),
    "a_home_mul": (0, None, False),
    "a_food_mul": (0, None, False),
    "danger_k_add": (None, None, False),
    "war_weight": (0, None, False),
    "famine_weight": (0, None, False),
    "guard_share": (0, 1, False),
    "alarm_response": (0, 1, False),
}


class ConfigError(ValueError):
    """Raised with a message listing every problem found."""


def load_config(path: str | Path) -> dict[str, Any]:
    """Read the JSON file, reject unknown keys, check ranges, return the validated dict."""
    with open(path, encoding="utf-8") as fh:
        cfg = json.load(fh)
    problems = validate_config(cfg)
    if problems:
        raise ConfigError("\n".join(problems))
    return cfg


def validate_config(cfg: Any) -> list[str]:
    """Return all schema and range problems; return an empty list for a valid config."""
    if not isinstance(cfg, dict):
        return ["configuration must be a JSON object"]

    problems: list[str] = []
    for key in cfg:
        if key not in SECTIONS:
            problems.append(f"unknown top-level key '{key}'")

    for section, allowed in SECTION_KEYS.items():
        if section in cfg:
            _check_object(cfg[section], section, allowed, problems)

    _check_int_range(cfg, "max_ants_total", "max_ants_total", problems, 1, 2**31 - 1)
    _check_bool(cfg, "enable_heatmaps", "enable_heatmaps", problems)

    world = cfg.get("world")
    if isinstance(world, dict):
        _check_int_range(world, "width", "world.width", problems, 64, 2048)
        _check_int_range(world, "height", "world.height", problems, 64, 2048)
        _check_int_range(world, "n_colonies", "world.n_colonies", problems, 1, None)

    time = cfg.get("time")
    if isinstance(time, dict):
        _check_number_range(
            time, "base_tps", "time.base_tps", problems, 0, None, low_inclusive=False
        )
        _check_number_range(
            time, "frame_budget_ms", "time.frame_budget_ms", problems, 0, None, low_inclusive=False
        )

    pheromone = cfg.get("pheromone")
    if isinstance(pheromone, dict):
        if "decay" in pheromone:
            decay = pheromone["decay"]
            if not isinstance(decay, list) or len(decay) != 3:
                problems.append("pheromone.decay must be an array of 3 values")
            else:
                for index, value in enumerate(decay):
                    _check_value_range(value, f"pheromone.decay[{index}]", problems, 0, 1)
        for key, low, high in (
            ("decay_scale", 0, 10),
            ("diffusion", 0, 0.2),
            ("cutoff", 0, 1),
            ("hit_alarm", 0, 1),
            ("death_alarm", 0, 1),
            ("hazard_alarm", 0, 1),
            ("home_beacon", 0, 1),
            ("food_density_ref", 0, None),
            ("epsilon", 0, None),
            ("grad_beta", 0, 8),
            ("tau_cap", 0, 1),
        ):
            _check_number_range(
                pheromone,
                key,
                f"pheromone.{key}",
                problems,
                low,
                high,
                low_inclusive=key not in {"food_density_ref", "epsilon", "tau_cap"},
            )

    food = cfg.get("food")
    if isinstance(food, dict):
        for key, low, high in (
            ("spawn_interval", 1, 10000),
            ("max_food_cells", 0, None),
            ("cluster_radius_min", 1, 3),
            ("cluster_radius_max", 1, 3),
        ):
            _check_int_range(food, key, f"food.{key}", problems, low, high)
        for key, low, high in (
            ("spawn_prob", 0, 1),
            ("volume_min", 50, 200),
            ("volume_max", 50, 200),
            ("density_min", 10, 50),
            ("density_max", 10, 50),
        ):
            _check_number_range(
                food,
                key,
                f"food.{key}",
                problems,
                low,
                high,
            )
        _check_order(food, "cluster_radius_min", "cluster_radius_max", "food", problems)
        _check_order(food, "volume_min", "volume_max", "food", problems)
        _check_order(food, "density_min", "density_max", "food", problems)

    movement = cfg.get("movement")
    if isinstance(movement, dict):
        _check_bool(movement, "friendly_swap", "movement.friendly_swap", problems)
        _check_number_range(
            movement, "nav_min", "movement.nav_min", problems, 0, None, low_inclusive=False
        )
        _check_number_range(
            movement, "nav_max", "movement.nav_max", problems, 0, None, low_inclusive=False
        )
        _check_number_range(
            movement,
            "noise_tau_ref",
            "movement.noise_tau_ref",
            problems,
            0,
            None,
            low_inclusive=False,
        )
        if (
            _is_finite_number(movement.get("nav_min"))
            and _is_finite_number(movement.get("nav_max"))
            and movement["nav_min"] > movement["nav_max"]
        ):
            problems.append("movement.nav_min must be <= movement.nav_max")

    colony = cfg.get("colony")
    if isinstance(colony, dict):
        for key, low, high in (
            ("hill_radius", 0, None),
            ("max_population", 1, 2**32 - 1),
            ("spawn_cooldown", 0, 255),
        ):
            _check_int_range(colony, key, f"colony.{key}", problems, low, high)
        for key, low, high in (
            ("max_health", 0, None),
            ("initial_energy", 0, None),
            ("loot_density", 0, None),
        ):
            _check_number_range(
                colony,
                key,
                f"colony.{key}",
                problems,
                low,
                high,
                low_inclusive=key == "initial_energy",
            )
        for key in ("upkeep_rate", "starvation_loss"):
            _check_number_range(colony, key, f"colony.{key}", problems, 0, 1)
        _check_int_range(
            colony, "upkeep_free_population", "colony.upkeep_free_population", problems, 0,
            2**32 - 1,
        )
        _check_number_range(
            colony, "upkeep_reserve_ticks", "colony.upkeep_reserve_ticks", problems, 0, None
        )
        _check_number_range(colony, "caste_adapt_tau", "colony.caste_adapt_tau", problems, 1, None)
        _check_number_range(
            colony, "war_ref", "colony.war_ref", problems, 0, None, low_inclusive=False
        )
        for key in ("hill_growth_cost", "hill_ring_health"):
            _check_number_range(colony, key, f"colony.{key}", problems, 0, None)
        _check_hill_growth(colony, problems)
        _check_founding(colony, problems)
        for key in ("queen_income", "pantry_per_cell"):
            _check_number_range(colony, key, f"colony.{key}", problems, 0, None)
        for key, low, high in (
            ("queen_income_population", 0, 2**32 - 1),
            ("rebuild_min_population", 0, 2**32 - 1),
            ("rebuild_delay", 0, 1_000_000),
            ("rebuild_enemy_radius", 0, 4096),
            ("guard_radius", 1, 64),
            ("guard_spacing", 1, 1000),
            ("alarm_radius", 0, 4096),
            ("alarm_ticks", 1, 1_000_000),
        ):
            _check_int_range(colony, key, f"colony.{key}", problems, low, high)

    paths = cfg.get("paths")
    if isinstance(paths, dict):
        for key in ("path_wear", "path_overgrow"):
            _check_number_range(paths, key, f"paths.{key}", problems, 0, None)
        _check_number_range(
            paths, "path_wear_halflife", "paths.path_wear_halflife", problems, 0, None,
            low_inclusive=False,
        )
        wear, overgrow = paths.get("path_wear", 0), paths.get("path_overgrow", 30)
        if (
            _is_finite_number(wear) and _is_finite_number(overgrow)
            and wear > 0 and overgrow >= wear
        ):
            problems.append("paths.path_overgrow must be < paths.path_wear")

    climate = cfg.get("climate")
    if isinstance(climate, dict):
        for key, low, high in (
            ("year_length", 0, 100_000_000),
            ("day_length", 0, 100_000_000),
            ("rain_interval", 0, 100_000_000),
            ("rain_duration", 1, 1_000_000),
        ):
            _check_int_range(climate, key, f"climate.{key}", problems, low, high)
        for key in (
            "season_food_swing", "winter_wither", "night_activity", "rain_activity", "rain_washout",
        ):
            _check_number_range(climate, key, f"climate.{key}", problems, 0, 1)

    seeds = cfg.get("seeds")
    if isinstance(seeds, dict):
        _check_int_range(seeds, "sim_seed", "seeds.sim_seed", problems, 0, 2**64 - 1)

    render = cfg.get("render")
    if isinstance(render, dict):
        if "window" in render:
            window = render["window"]
            if (
                not isinstance(window, list)
                or len(window) != 2
                or any(not _is_int(value) or value <= 0 for value in window)
            ):
                problems.append("render.window must be an array of 2 positive integers")
        for key in ("sidebar_width", "target_fps"):
            _check_int_range(render, key, f"render.{key}", problems, 1, None)
        if (
            isinstance(render.get("window"), list)
            and len(render["window"]) == 2
            and _is_int(render["window"][0])
        ):
            sidebar_width = render.get("sidebar_width")
            if _is_int(sidebar_width) and sidebar_width >= render["window"][0]:
                problems.append("render.sidebar_width must be less than render.window[0]")

    analytics = cfg.get("analytics")
    if isinstance(analytics, dict):
        _check_int_range(
            analytics, "sample_every_ticks", "analytics.sample_every_ticks", problems, 1, None
        )
        _check_int_range(
            analytics, "history_samples", "analytics.history_samples", problems, 1, None
        )
        _check_number_range(
            analytics,
            "redraw_seconds",
            "analytics.redraw_seconds",
            problems,
            0,
            None,
            low_inclusive=False,
        )

    if "terrain" in cfg:
        terrain = cfg["terrain"]
        if not isinstance(terrain, list):
            problems.append("terrain must be an array of 7 terrain definitions")
        else:
            if len(terrain) != 7:
                problems.append("terrain must contain exactly 7 terrain definitions")
            for index, item in enumerate(terrain):
                path = f"terrain[{index}]"
                if not _check_object(item, path, TERRAIN_KEYS, problems):
                    continue
                if index < len(TERRAIN_NAMES) and item.get("name") != TERRAIN_NAMES[index]:
                    problems.append(
                        f"{path}.name must be {TERRAIN_NAMES[index]} (terrain ids are fixed)"
                    )
                _check_number_range(
                    item, "move_cost", f"{path}.move_cost", problems, 0, None, low_inclusive=False
                )
                _check_number_range(item, "evap_mod", f"{path}.evap_mod", problems, 0, None)
                _check_bool(item, "passable", f"{path}.passable", problems)
                _check_number_range(
                    item, "hazard_damage", f"{path}.hazard_damage", problems, 0, None
                )

    species = cfg.get("species")
    if not isinstance(species, list):
        problems.append("species must be an array")
        species = []
    if not 1 <= len(species) <= S_MAX:
        problems.append(f"species: need 1..{S_MAX} entries, got {len(species)}")
    for index, item in enumerate(species):
        path = f"species[{index}]"
        if not _check_object(item, path, SPECIES_KEYS, problems):
            continue
        if not isinstance(item.get("name"), str) or not item["name"].strip():
            problems.append(f"{path}.name must be a non-empty string")
        for key, (low, high, integer) in SPECIES_RANGES.items():
            if integer:
                _check_int_range(item, key, f"{path}.{key}", problems, int(low), int(high))
            else:
                _check_number_range(
                    item,
                    key,
                    f"{path}.{key}",
                    problems,
                    low,
                    high,
                    low_inclusive=key
                    not in {
                        "max_health",
                        "speed",
                        "cost",
                        "carry_capacity",
                        "trail_len_home",
                        "trail_len_food",
                    },
                    high_inclusive=True,
                )
        _check_bool(item, "defend_while_carrying", f"{path}.defend_while_carrying", problems)
        _check_bool(
            item,
            "deposit_home_while_searching",
            f"{path}.deposit_home_while_searching",
            problems,
        )
        castes = item.get("castes", [])
        if not isinstance(castes, list):
            problems.append(f"{path}.castes must be an array")
            continue
        _check_caste_ratio(item, path, max(1, len(castes)), problems)
        if len(castes) > MAX_CASTES:
            problems.append(f"{path}.castes must contain at most {MAX_CASTES} entries")
        for caste_index, caste in enumerate(castes):
            caste_path = f"{path}.castes[{caste_index}]"
            if not _check_object(caste, caste_path, CASTE_KEYS, problems):
                continue
            if "name" in caste and (
                not isinstance(caste["name"], str) or not caste["name"].strip()
            ):
                problems.append(f"{caste_path}.name must be a non-empty string")
            for key, (low, high, _) in CASTE_RANGES.items():
                _check_number_range(caste, key, f"{caste_path}.{key}", problems, low, high)
            if "defend_while_carrying" in caste:
                value = caste["defend_while_carrying"]
                if not (isinstance(value, bool) or (_is_int(value) and value in (-1, 0, 1))):
                    problems.append(
                        f"{caste_path}.defend_while_carrying must be true, false, or -1 (inherit)"
                    )

    if "hostility" in cfg:
        hostility = cfg["hostility"]
        if not isinstance(hostility, list) or len(hostility) != len(species):
            problems.append(f"hostility must be a square matrix for {len(species)} species")
        else:
            for row_index, row in enumerate(hostility):
                if not isinstance(row, list) or len(row) != len(species):
                    problems.append(f"hostility[{row_index}] must contain {len(species)} entries")
                    continue
                for col_index, value in enumerate(row):
                    if not (isinstance(value, bool) or (_is_int(value) and value in (0, 1))):
                        problems.append(f"hostility[{row_index}][{col_index}] must be 0 or 1")

    return problems


def _check_hill_growth(colony: dict, problems: list[str]) -> None:
    """Population thresholds of the extra hill rings (spec 7.7): ints >= 1, non-decreasing, and
    the fully grown radius within MAX_HILL_RADIUS."""
    if "hill_growth_population" not in colony:
        return
    steps = colony["hill_growth_population"]
    if not isinstance(steps, list):
        problems.append("colony.hill_growth_population must be an array")
        return
    for index, value in enumerate(steps):
        path = f"colony.hill_growth_population[{index}]"
        if not _is_int(value) or not 1 <= value <= 2**32 - 1:
            problems.append(f"{path} must be an integer in 1..{2**32 - 1}")
        elif index > 0 and _is_int(steps[index - 1]) and value < steps[index - 1]:
            problems.append(f"{path} must not be smaller than the previous entry")
    if _is_int(colony.get("hill_radius", 2)) and max_hill_radius(colony) > MAX_HILL_RADIUS:
        problems.append(
            "colony.hill_radius plus the number of hill_growth_population entries must be "
            f"<= {MAX_HILL_RADIUS}"
        )


def _check_founding(colony: dict, problems: list[str]) -> None:
    """Colony founding keys (spec 7.8)."""
    _check_number_range(colony, "found_energy", "colony.found_energy", problems, 0, None)
    _check_number_range(
        colony, "found_endowment", "colony.found_endowment", problems, 0, None,
        low_inclusive=False,
    )
    for key, low, high in (
        ("found_min_population", 0, 2**32 - 1),
        ("found_cooldown", 0, 1_000_000),
        ("found_min_distance", 1, 4096),
        ("found_max_distance", 1, 4096),
        ("found_enemy_distance", 0, 4096),
        ("found_max_ticks", 1, 65535),
        ("max_colonies", 1, MAX_COLONIES),
    ):
        _check_int_range(colony, key, f"colony.{key}", problems, low, high)
    _check_order(colony, "found_min_distance", "found_max_distance", "colony", problems)
    energy, endowment = colony.get("found_energy", 0), colony.get("found_endowment", 1000)
    if (
        _is_finite_number(energy) and _is_finite_number(endowment)
        and energy > 0 and endowment > energy
    ):
        problems.append("colony.found_endowment must be <= colony.found_energy")


def colony_slots(colony: dict, n_map_hills: int) -> int:
    """Upper bound on the number of colonies in a run: the map's hills, or colony.max_colonies
    when founding is enabled (spec 7.8). Sizes per-colony analytics columns."""
    if colony.get("found_energy", 0) > 0:
        return max(n_map_hills, int(colony.get("max_colonies", 32)))
    return n_map_hills


def max_hill_radius(colony: dict) -> int:
    """Footprint half-size of a fully grown hill (spec 7.7); sizes map-generator spacing."""
    return int(colony.get("hill_radius", 2)) + len(colony.get("hill_growth_population", []))


def _check_caste_ratio(species: dict, path: str, n_castes: int, problems: list[str]) -> None:
    """Spawn weights per caste (spec 5.2): non-negative, one positive, only for defined castes."""
    if "caste_ratio" not in species:
        return
    ratio = species["caste_ratio"]
    if not isinstance(ratio, list) or not 1 <= len(ratio) <= MAX_CASTES:
        problems.append(f"{path}.caste_ratio must be an array of 1..{MAX_CASTES} weights")
        return
    for index, value in enumerate(ratio):
        _check_value_range(value, f"{path}.caste_ratio[{index}]", problems, 0, None)
        if _is_finite_number(value) and value > 0 and index >= n_castes:
            problems.append(
                f"{path}.caste_ratio[{index}] weights a caste the species does not define"
            )
    if not any(_is_finite_number(value) and value > 0 for value in ratio):
        problems.append(f"{path}.caste_ratio needs at least one positive weight")


def _check_object(value: Any, path: str, allowed: set[str], problems: list[str]) -> bool:
    if not isinstance(value, dict):
        problems.append(f"{path} must be an object")
        return False
    for key in value:
        if key not in allowed:
            problems.append(f"unknown key '{path}.{key}'")
    return True


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_finite_number(value: Any) -> bool:
    return not isinstance(value, bool) and isinstance(value, (int, float)) and math.isfinite(value)


def _check_bool(data: dict[str, Any], key: str, path: str, problems: list[str]) -> None:
    if key in data and not isinstance(data[key], bool):
        problems.append(f"{path} must be a boolean")


def _check_int_range(
    data: dict[str, Any],
    key: str,
    path: str,
    problems: list[str],
    low: int | None,
    high: int | None,
) -> None:
    if key not in data:
        return
    value = data[key]
    if not _is_int(value):
        problems.append(f"{path} must be an integer")
    elif (low is not None and value < low) or (high is not None and value > high):
        problems.append(f"{path} must be in {low}..{high if high is not None else 'unbounded'}")


def _check_number_range(
    data: dict[str, Any],
    key: str,
    path: str,
    problems: list[str],
    low: float | None,
    high: float | None,
    *,
    low_inclusive: bool = True,
    high_inclusive: bool = True,
) -> None:
    if key not in data:
        return
    _check_value_range(
        data[key],
        path,
        problems,
        low,
        high,
        low_inclusive=low_inclusive,
        high_inclusive=high_inclusive,
    )


def _check_value_range(
    value: Any,
    path: str,
    problems: list[str],
    low: float | None,
    high: float | None,
    *,
    low_inclusive: bool = True,
    high_inclusive: bool = True,
) -> None:
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
        problems.append(f"{path} must be a finite number")
        return
    below = low is not None and (value < low or (not low_inclusive and value == low))
    above = high is not None and (value > high or (not high_inclusive and value == high))
    if below or above:
        lower = f"{'[' if low_inclusive else '('}{low}" if low is not None else "(-inf"
        upper = f"{high}{']' if high_inclusive else ')'}" if high is not None else "inf)"
        problems.append(f"{path} must be in {lower}, {upper}")


def _check_order(
    data: dict[str, Any], lower_key: str, upper_key: str, path: str, problems: list[str]
) -> None:
    lower, upper = data.get(lower_key), data.get(upper_key)

    def is_number(value: Any) -> bool:
        return (
            not isinstance(value, bool) and isinstance(value, (int, float)) and math.isfinite(value)
        )

    if is_number(lower) and is_number(upper) and lower > upper:
        problems.append(f"{path}.{lower_key} must be <= {path}.{upper_key}")
