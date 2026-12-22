"""The C++ simulator through Python (mmsim._core and mmsim.sim).

Skipped when the extension is not built (it needs CMake with -DMMSIM_BUILD_PYTHON=ON).
"""
import math

import numpy as np
import pandas as pd
import pytest

core = pytest.importorskip("mmsim._core", reason="mmsim._core not built (-DMMSIM_BUILD_PYTHON=ON)")
from mmsim import sim  # noqa: E402

needs_optlib = pytest.mark.skipif(not sim.WITH_OPTLIB, reason="built without optlib")


def test_run_returns_totals_and_an_event_log():
    r = sim.run(1, duration_minutes=30, record_every=10)
    assert r.raw.mm.fills > 0
    assert len(r.samples) == pytest.approx(30 * 6 + 1, rel=0.02)
    assert r.samples.index.name == "minute"
    assert r.samples.index[0] == 0.0
    assert r.samples.index[-1] == pytest.approx(30.0)
    last = r.samples.iloc[-1]
    assert last.pnl == pytest.approx(r.raw.total_pnl_hedged)
    assert last.position == r.raw.final_position
    assert len(r.fills) == r.raw.mm.fills


def test_prices_are_in_dollars_and_fill_edges_add_up():
    r = sim.run(1, duration_minutes=30)
    assert r.samples.fair.iloc[0] == pytest.approx(5.00)  # the random walk starts at $5.00
    assert r.fills.edge.sum() == pytest.approx(r.raw.edge_pnl)
    assert set(r.fills.side.unique()) <= {1, -1}
    positions = (r.fills.side * r.fills.qty).cumsum()
    assert (positions.to_numpy() == r.fills.position.to_numpy()).all()


def test_same_seed_same_session_and_no_log_when_off():
    a = sim.run(3, duration_minutes=20, record_every=0)
    b = sim.run(3, duration_minutes=20, record_every=5)
    assert a.raw.total_pnl == b.raw.total_pnl
    assert a.samples.empty and a.fills.empty
    assert not b.samples.empty


def test_run_many_gives_one_row_per_seed():
    df = sim.run_many(range(1, 4), duration_minutes=15)
    assert list(df.index) == [1, 2, 3]
    assert {"fills", "edge", "total"} <= set(df.columns)
    assert df.edge.nunique() == 3  # different seeds, different sessions


def test_bad_options_raise_value_error():
    with pytest.raises(ValueError, match="mode"):
        sim.run(1, "bogus")
    with pytest.raises(ValueError, match="optlib"):
        sim.run(1, "random", hedge=100)  # hedging needs a delta
    c = core.BacktestConfig()
    c.record_every = -1.0
    with pytest.raises(ValueError):
        core.run_backtest(c)


def test_durations_are_seconds_on_the_python_side():
    c = core.BacktestConfig()
    assert c.duration == pytest.approx(390 * 60)
    c.flow.informed_horizon = 2.5
    assert c.flow.informed_horizon == pytest.approx(2.5)
    assert c.start_unix == pytest.approx(1_797_258_600)  # 2026-12-14 14:30 UTC


@needs_optlib
def test_optlib_session_attribution_adds_up():
    r = sim.run(1, "optlib", hedge=500, informed=0.3, duration_minutes=60)
    a = r.attribution
    parts = a.drop(["total", "markout"]).sum()
    assert parts == pytest.approx(a["total"], rel=1e-9)
    assert a["total"] == pytest.approx(r.raw.total_pnl_hedged, rel=1e-9)
    assert a["markout"] < 0  # informed traders: prices move against the fills


@needs_optlib
def test_vol_estimate_climbs_to_the_market_vol():
    r = sim.run(1, "optlib", hedge=500, mmvol=0.14, learnvol=True, duration_minutes=60, record_every=30)
    vol = r.samples.mm_vol
    assert vol.iloc[0] == pytest.approx(0.14)
    assert vol.iloc[-1] == pytest.approx(0.15, abs=0.005)
    assert np.isfinite(r.samples.spot).all()
    assert not math.isnan(r.summary()["mm_final_vol"])