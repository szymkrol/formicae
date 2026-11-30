"""Exploration coverage metrics and a controlled map for SEARCHING-ant benchmarks."""
from __future__ import annotations

import copy
import math
from dataclasses import dataclass, field
from typing import Any

import numpy as np

from formicae_ui.types import Terrain

# Eight compass directions for placing food on rings around the nest.
RING_DIRS = (
    (1, 0),
    (1, 1),
    (0, 1),
    (-1, 1),
    (-1, 0),
    (-1, -1),
    (0, -1),
    (1, -1),
)


@dataclass
class ClusterSpec:
    """One food cluster and the mask used to detect first discovery."""

    index: int
    radius: int
    cx: int
    cy: int
    mask: np.ndarray  # bool HxW
    initial_volume: float


@dataclass
class ExplorationSample:
    tick: int
    coverage: float
    mean_dist: float
    p90_dist: float
    deliveries: int
    population: int
    stored_energy: float
    combat_deaths: int
    discovered: list[bool]


@dataclass
class ExplorationRun:
    samples: list[ExplorationSample] = field(default_factory=list)
    first_discovery: dict[int, int | None] = field(default_factory=dict)
    cluster_ring: dict[int, int] = field(default_factory=dict)
    first_combat_tick: int | None = None


def apply_dotted_overrides(cfg: dict, overrides: list[str]) -> dict:
    """Apply `key.path=value` overrides (bool/int/float/str) onto a deep-copied config."""
    import ast

    out = copy.deepcopy(cfg)
    for item in overrides:
        if "=" not in item:
            raise ValueError(f"override must be key=value, got {item!r}")
        dotted, raw = item.split("=", 1)
        try:
            value: Any = ast.literal_eval(raw)
        except (SyntaxError, ValueError):
            value = raw
        parts = dotted.split(".")
        cur: Any = out
        for part in parts[:-1]:
            if part.isdigit():
                cur = cur[int(part)]
            else:
                if part not in cur or not isinstance(cur[part], (dict, list)):
                    cur[part] = {}
                cur = cur[part]
        leaf = parts[-1]
        if leaf.isdigit():
            cur[int(leaf)] = value
        else:
            cur[leaf] = value
    return out


def build_exploration_config(
    base_cfg: dict[str, Any], *, width: int = 256, height: int = 256
) -> dict:
    """Single-species exploration config: no dynamic food spawn, heatmaps on."""
    cfg = copy.deepcopy(base_cfg)
    cfg["world"] = {"width": width, "height": height, "n_colonies": 1}
    cfg.setdefault("seeds", {}).setdefault("sim_seed", 7)
    cfg["enable_heatmaps"] = True
    if len(cfg.get("species", [])) > 1:
        cfg["species"] = [cfg["species"][0]]
    cfg.setdefault("food", {})
    cfg["food"]["spawn_prob"] = 0.0
    cfg["food"]["spawn_interval"] = 10_000
    cfg["food"]["max_food_cells"] = 10_000
    cfg.setdefault("colony", {})
    # Enough energy to keep spawning explorers during a short bench.
    cfg["colony"].setdefault("initial_energy", 4000)
    return cfg


def make_exploration_map(
    *,
    width: int = 256,
    height: int = 256,
    hill_radius: int = 2,
    species_id: int = 0,
    ring_radii: tuple[int, ...] = (40, 80, 120),
    food_cells_per_cluster: int = 12,
    food_volume: float = 120.0,
    food_density: float = 30.0,
    n_colonies: int = 1,
    second_species: int = 1,
) -> tuple[dict[str, Any], list[ClusterSpec]]:
    """Flat GRASS map with ROCK border; food clusters on rings around the nest."""
    terrain = np.full((height, width), int(Terrain.GRASS), dtype=np.uint8)
    terrain[0, :] = terrain[-1, :] = terrain[:, 0] = terrain[:, -1] = int(Terrain.ROCK)
    fv = np.zeros((height, width), dtype=np.float32)
    fd = np.zeros((height, width), dtype=np.float32)
    cx, cy = width // 2, height // 2
    colonies = [[cx, cy, species_id]]
    if n_colonies >= 2:
        # Second nest opposite the first, for an enemy-discovery variant.
        colonies.append(
            [
                max(hill_radius + 2, width // 4),
                max(hill_radius + 2, height // 4),
                second_species,
            ]
        )
    colonies_arr = np.array(colonies, dtype=np.int32)

    clusters: list[ClusterSpec] = []
    idx = 0
    for radius in ring_radii:
        for dx, dy in RING_DIRS:
            norm = math.hypot(dx, dy) or 1.0
            fx = int(round(cx + dx / norm * radius))
            fy = int(round(cy + dy / norm * radius))
            fx = max(1, min(width - 2, fx))
            fy = max(1, min(height - 2, fy))
            r = max(1, int(math.ceil(math.sqrt(food_cells_per_cluster / math.pi))))
            mask = np.zeros((height, width), dtype=bool)
            placed = 0
            for yy in range(fy - r - 1, fy + r + 2):
                for xx in range(fx - r - 1, fx + r + 2):
                    if not (1 <= xx < width - 1 and 1 <= yy < height - 1):
                        continue
                    if abs(xx - cx) <= hill_radius and abs(yy - cy) <= hill_radius:
                        continue
                    if (xx - fx) ** 2 + (yy - fy) ** 2 <= r * r and placed < food_cells_per_cluster:
                        fv[yy, xx] = food_volume
                        fd[yy, xx] = food_density
                        mask[yy, xx] = True
                        placed += 1
            if placed == 0:
                continue
            clusters.append(
                ClusterSpec(
                    index=idx,
                    radius=radius,
                    cx=fx,
                    cy=fy,
                    mask=mask,
                    initial_volume=float(fv[mask].sum()),
                )
            )
            idx += 1

    map_data = {
        "width": width,
        "height": height,
        "terrain": terrain,
        "food_volume": fv,
        "food_density": fd,
        "colonies": colonies_arr,
        "effective_seed": 0,
        "stats": {
            "hill_center": (cx, cy),
            "n_clusters": len(clusters),
            "ring_radii": list(ring_radii),
        },
    }
    return map_data, clusters


def _tick(sim) -> int:
    t = sim.tick
    return int(t() if callable(t) else t)


def _passable_mask(terrain: np.ndarray) -> np.ndarray:
    # ROCK=4, WATER=5 are impassable in the default terrain table.
    return (terrain != int(Terrain.ROCK)) & (terrain != int(Terrain.WATER))


def coverage_fraction(sim, terrain: np.ndarray) -> float:
    traffic = np.asarray(sim.traffic())
    mask = _passable_mask(terrain)
    visited = (traffic > 0) & mask
    total = int(mask.sum())
    return float(visited.sum() / total) if total else 0.0


def nest_distances(sim, colonies: np.ndarray, hill_radius: int) -> tuple[float, float]:
    ants = np.asarray(sim.ants())
    alive = ants[ants["state"] != 255]
    if len(alive) == 0 or len(colonies) == 0:
        return 0.0, 0.0
    # Use nest of each ant's colony when available.
    dists = []
    for a in alive:
        col = int(a["colony"])
        if col < 0 or col >= len(colonies):
            continue
        hx, hy = int(colonies[col, 0]), int(colonies[col, 1])
        # Skip ants still on the hill footprint.
        if abs(int(a["x"]) - hx) <= hill_radius and abs(int(a["y"]) - hy) <= hill_radius:
            continue
        dists.append(math.hypot(int(a["x"]) - hx, int(a["y"]) - hy))
    if not dists:
        return 0.0, 0.0
    arr = np.asarray(dists, dtype=np.float64)
    return float(arr.mean()), float(np.percentile(arr, 90))


def cluster_volumes(sim, clusters: list[ClusterSpec]) -> list[float]:
    fv = np.asarray(sim.food_volume())
    return [float(fv[c.mask].sum()) for c in clusters]


def sample_run(
    sim,
    *,
    map_data: dict,
    clusters: list[ClusterSpec],
    hill_radius: int,
    sample_every: int = 100,
    ticks: int = 2000,
) -> ExplorationRun:
    """Step the sim and collect exploration samples."""
    run = ExplorationRun(
        first_discovery={c.index: None for c in clusters},
        cluster_ring={c.index: c.radius for c in clusters},
    )
    terrain = np.asarray(map_data["terrain"])
    colonies = np.asarray(map_data["colonies"])
    initial = cluster_volumes(sim, clusters)

    def record() -> None:
        tick = _tick(sim)
        metrics = sim.metrics()
        deliveries = int(np.asarray(metrics.get("deliveries", [0])).sum())
        population = int(np.asarray(metrics.get("population", [0])).sum())
        combat = int(np.asarray(metrics.get("deaths_combat", [0])).sum())
        energy = float(np.asarray(sim.colonies())["stored_energy"].sum())
        mean_d, p90_d = nest_distances(sim, colonies, hill_radius)
        vols = cluster_volumes(sim, clusters)
        discovered = []
        for c, vol0, vol in zip(clusters, initial, vols, strict=True):
            found = vol < vol0 - 1e-3
            discovered.append(found)
            if found and run.first_discovery[c.index] is None:
                run.first_discovery[c.index] = tick
        if combat > 0 and run.first_combat_tick is None:
            run.first_combat_tick = tick
        run.samples.append(
            ExplorationSample(
                tick=tick,
                coverage=coverage_fraction(sim, terrain),
                mean_dist=mean_d,
                p90_dist=p90_d,
                deliveries=deliveries,
                population=population,
                stored_energy=energy,
                combat_deaths=combat,
                discovered=discovered,
            )
        )

    record()
    while _tick(sim) < ticks:
        step = min(sample_every, ticks - _tick(sim))
        sim.step(step)
        record()
    return run


def summarize_runs(
    runs: list[ExplorationRun], ticks_of_interest: tuple[int, ...] = (2000, 5000)
) -> dict:
    """Median / IQR summary across seeds."""

    def _series(getter):
        vals = [getter(r) for r in runs]
        vals = [v for v in vals if v is not None]
        if not vals:
            return {"median": None, "q25": None, "q75": None, "n": 0}
        arr = np.asarray(vals, dtype=np.float64)
        return {
            "median": float(np.median(arr)),
            "q25": float(np.percentile(arr, 25)),
            "q75": float(np.percentile(arr, 75)),
            "n": int(len(arr)),
        }

    def coverage_at(run: ExplorationRun, tick: int) -> float | None:
        # Nearest sample at or after `tick`, else last.
        for s in run.samples:
            if s.tick >= tick:
                return s.coverage
        return run.samples[-1].coverage if run.samples else None

    def deliveries_at(run: ExplorationRun, tick: int) -> float | None:
        for s in run.samples:
            if s.tick >= tick:
                return float(s.deliveries)
        return float(run.samples[-1].deliveries) if run.samples else None

    def population_at(run: ExplorationRun, tick: int) -> float | None:
        for s in run.samples:
            if s.tick >= tick:
                return float(s.population)
        return float(run.samples[-1].population) if run.samples else None

    def found_share(run: ExplorationRun, ring: int) -> float | None:
        # Unfound clusters count as misses, unlike first-discovery ticks.
        ids = [i for i, r in run.cluster_ring.items() if r == ring]
        if not ids:
            return None
        return sum(run.first_discovery.get(i) is not None for i in ids) / len(ids)

    rings = sorted({r for run in runs for r in run.cluster_ring.values()})

    discovery_ticks = []
    for run in runs:
        for t in run.first_discovery.values():
            if t is not None:
                discovery_ticks.append(t)

    out: dict[str, Any] = {
        "n_runs": len(runs),
        "coverage": {
            str(t): _series(lambda r, tt=t: coverage_at(r, tt)) for t in ticks_of_interest
        },
        "deliveries": {
            str(t): _series(lambda r, tt=t: deliveries_at(r, tt)) for t in ticks_of_interest
        },
        "population": {
            str(t): _series(lambda r, tt=t: population_at(r, tt)) for t in ticks_of_interest
        },
        "found_share_by_ring": {
            str(ring): _series(lambda r, rr=ring: found_share(r, rr)) for ring in rings
        },
        "mean_first_discovery": _series(
            lambda r: (
                float(np.mean([t for t in r.first_discovery.values() if t is not None]))
                if any(t is not None for t in r.first_discovery.values())
                else None
            )
        ),
        "first_combat": _series(lambda r: r.first_combat_tick),
        "final_mean_dist": _series(lambda r: r.samples[-1].mean_dist if r.samples else None),
        "final_p90_dist": _series(lambda r: r.samples[-1].p90_dist if r.samples else None),
    }
    if discovery_ticks:
        arr = np.asarray(discovery_ticks, dtype=np.float64)
        out["median_first_discovery_all"] = {
            "median": float(np.median(arr)),
            "q25": float(np.percentile(arr, 25)),
            "q75": float(np.percentile(arr, 75)),
            "n": int(len(arr)),
        }
    else:
        out["median_first_discovery_all"] = {"median": None, "q25": None, "q75": None, "n": 0}
    return out


def write_run_csv(path, run: ExplorationRun, seed: int) -> None:
    import csv

    with open(path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(
            [
                "seed",
                "tick",
                "coverage",
                "mean_dist",
                "p90_dist",
                "deliveries",
                "population",
                "stored_energy",
                "combat_deaths",
                "n_discovered",
            ]
        )
        for s in run.samples:
            w.writerow(
                [
                    seed,
                    s.tick,
                    f"{s.coverage:.6f}",
                    f"{s.mean_dist:.3f}",
                    f"{s.p90_dist:.3f}",
                    s.deliveries,
                    s.population,
                    f"{s.stored_energy:.3f}",
                    s.combat_deaths,
                    sum(1 for d in s.discovered if d),
                ]
            )


def plot_coverage_distance(
    path, runs: list[ExplorationRun], labels: list[int] | None = None
) -> None:
    """Optional matplotlib plot of coverage and mean distance vs tick."""
    try:
        import matplotlib

        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        return
    fig, axes = plt.subplots(1, 2, figsize=(10, 4))
    for i, run in enumerate(runs):
        ticks = [s.tick for s in run.samples]
        label = str(labels[i]) if labels else f"run{i}"
        axes[0].plot(ticks, [s.coverage for s in run.samples], alpha=0.7, label=label)
        axes[1].plot(ticks, [s.mean_dist for s in run.samples], alpha=0.7, label=label)
    axes[0].set_title("Coverage")
    axes[0].set_xlabel("tick")
    axes[0].set_ylabel("fraction visited")
    axes[1].set_title("Mean nest distance")
    axes[1].set_xlabel("tick")
    axes[1].set_ylabel("cells")
    axes[0].legend(fontsize=7, loc="best")
    fig.tight_layout()
    fig.savefig(path)
    plt.close(fig)
