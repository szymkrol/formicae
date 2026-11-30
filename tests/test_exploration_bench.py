"""Smoke test for the exploration benchmark helpers (mock engine)."""
from pathlib import Path

from formicae_ui.analytics.exploration_diagnostics import (
    ExplorationRun,
    apply_dotted_overrides,
    build_exploration_config,
    make_exploration_map,
    sample_run,
    summarize_runs,
    write_run_csv,
)
from formicae_ui.config import load_config


def test_apply_dotted_overrides_nested():
    cfg = {"species": [{"forward_bonus": 1.5}], "seeds": {"sim_seed": 1}}
    out = apply_dotted_overrides(cfg, ["species.0.forward_bonus=5.0", "seeds.sim_seed=9"])
    assert out["species"][0]["forward_bonus"] == 5.0
    assert out["seeds"]["sim_seed"] == 9
    assert cfg["species"][0]["forward_bonus"] == 1.5


def test_exploration_bench_mock(tmp_path: Path):
    import formicae_mock

    base = load_config(Path(__file__).parent.parent / "configs" / "default.json")
    cfg = build_exploration_config(base, width=64, height=64)
    cfg = apply_dotted_overrides(cfg, ["seeds.sim_seed=3"])
    map_data, clusters = make_exploration_map(
        width=64,
        height=64,
        hill_radius=int(cfg["colony"]["hill_radius"]),
        ring_radii=(12, 20),
        food_cells_per_cluster=4,
    )
    assert len(clusters) >= 8
    sim = formicae_mock.Simulation(cfg)
    sim.initialize(map_data)
    run = sample_run(
        sim,
        map_data=map_data,
        clusters=clusters,
        hill_radius=int(cfg["colony"]["hill_radius"]),
        sample_every=10,
        ticks=40,
    )
    assert len(run.samples) >= 2
    assert 0.0 <= run.samples[-1].coverage <= 1.0
    csv_path = tmp_path / "seed_3.csv"
    write_run_csv(csv_path, run, seed=3)
    text = csv_path.read_text(encoding="utf-8")
    assert "coverage" in text
    assert "mean_dist" in text
    assert "population" in text
    summary = summarize_runs([run], ticks_of_interest=(40,))
    assert summary["n_runs"] == 1
    assert "40" in summary["coverage"]
    assert summary["population"]["40"]["median"] >= 1
    assert set(summary["found_share_by_ring"]) == {"12", "20"}
    for series in summary["found_share_by_ring"].values():
        assert 0.0 <= series["median"] <= 1.0


def test_found_share_counts_unfound_clusters():
    run = ExplorationRun(
        first_discovery={0: 100, 1: None, 2: None, 3: 300},
        cluster_ring={0: 40, 1: 40, 2: 80, 3: 80},
    )
    shares = summarize_runs([run], ticks_of_interest=())["found_share_by_ring"]
    assert shares["40"]["median"] == 0.5
    assert shares["80"]["median"] == 0.5
