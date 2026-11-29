"""Benchmark SEARCHING-ant exploration (coverage, food discovery, nest distance).

Usage:
  uv run python tools/exploration_bench.py --config configs/default.json \\
    --seeds 1-10 --ticks 5000 --out artifacts/exploration_baseline
  uv run python tools/exploration_bench.py --set species.0.out_beta=1.5 \\
    --set species.0.fresh_k=2.0 --out artifacts/exploration_out_fresh
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

from formicae_ui.analytics.exploration_diagnostics import (
    apply_dotted_overrides,
    build_exploration_config,
    make_exploration_map,
    plot_coverage_distance,
    sample_run,
    summarize_runs,
    write_run_csv,
)
from formicae_ui.config import load_config


def parse_seeds(spec: str) -> list[int]:
    """Parse `1-10` or `1,2,5` into a list of ints."""
    seeds: list[int] = []
    for part in spec.split(","):
        part = part.strip()
        if "-" in part:
            a, b = part.split("-", 1)
            seeds.extend(range(int(a), int(b) + 1))
        else:
            seeds.append(int(part))
    return seeds


def load_sim(cfg: dict, map_data: dict, use_mock: bool = False):
    # No silent fallback: a mock run must never be reported as a C++ result.
    if use_mock:
        import formicae_mock as formicae
    else:
        import formicae
    sim = formicae.Simulation(cfg)
    sim.initialize(map_data)
    return sim


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--config", default="configs/default.json")
    ap.add_argument("--seeds", default="1-10")
    ap.add_argument("--ticks", type=int, default=5000)
    ap.add_argument("--sample-every", type=int, default=100)
    ap.add_argument("--width", type=int, default=256)
    ap.add_argument("--height", type=int, default=256)
    ap.add_argument("--out", default="artifacts/exploration")
    ap.add_argument("--set", dest="overrides", action="append", default=[])
    ap.add_argument("--mock", action="store_true")
    ap.add_argument("--species", type=int, default=0, help="Species index from --config")
    ap.add_argument("--two-colonies", action="store_true", help="Enemy-discovery variant")
    args = ap.parse_args(argv)

    seeds = parse_seeds(args.seeds)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)

    base = load_config(args.config)
    if args.species:
        species = base["species"]
        others = [s for i, s in enumerate(species) if i != args.species]
        base = {**base, "species": [species[args.species], *others]}
    cfg = build_exploration_config(base, width=args.width, height=args.height)
    if args.two_colonies:
        cfg["world"]["n_colonies"] = 2
        if len(base.get("species", [])) >= 2:
            cfg["species"] = [base["species"][0], base["species"][1]]
    cfg = apply_dotted_overrides(cfg, args.overrides)

    map_data, clusters = make_exploration_map(
        width=args.width,
        height=args.height,
        hill_radius=int(cfg.get("colony", {}).get("hill_radius", 2)),
        n_colonies=int(cfg["world"]["n_colonies"]),
        second_species=1 if len(cfg["species"]) > 1 else 0,
    )

    runs = []
    for seed in seeds:
        run_cfg = apply_dotted_overrides(cfg, [f"seeds.sim_seed={seed}"])
        sim = load_sim(run_cfg, map_data, use_mock=args.mock)
        run = sample_run(
            sim,
            map_data=map_data,
            clusters=clusters,
            hill_radius=int(cfg.get("colony", {}).get("hill_radius", 2)),
            sample_every=args.sample_every,
            ticks=args.ticks,
        )
        write_run_csv(out / f"seed_{seed}.csv", run, seed)
        (out / f"seed_{seed}_discovery.json").write_text(
            json.dumps(
                {
                    "seed": seed,
                    "first_discovery": {str(k): v for k, v in run.first_discovery.items()},
                    "first_combat_tick": run.first_combat_tick,
                },
                indent=2,
            ),
            encoding="utf-8",
        )
        runs.append(run)

    interest = tuple(sorted({2000, 5000, args.ticks}))
    summary = {
        "engine": "mock" if args.mock else "c++",
        "ticks": args.ticks,
        "seeds": seeds,
        "species": args.species,
        "overrides": args.overrides,
        "n_clusters": len(clusters),
        "summary": summarize_runs(runs, ticks_of_interest=interest),
    }
    (out / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    plot_coverage_distance(out / "coverage_distance.png", runs, labels=seeds)
    print(json.dumps({"out": str(out), "summary": summary["summary"]}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
