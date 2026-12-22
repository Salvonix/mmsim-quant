"""Run the C++ simulator from Python and get pandas tables back.

    from mmsim import sim

    r = sim.run(seed=1, mode="optlib", hedge=500, mmvol=0.14, learnvol=True)
    r.summary()          # one row of headline numbers
    r.attribution        # where the P&L came from, as a pandas Series
    r.samples            # the state every 5 seconds: DataFrame indexed by minute
    r.fills              # every fill of the market maker

    sim.run_many(range(1, 21), mode="optlib", hedge=500)   # one summary row per seed

Needs the compiled module mmsim._core: build it with CMake, -DMMSIM_BUILD_PYTHON=ON (see the
README). The same options as `mmsim_backtest` on the command line.
"""
from __future__ import annotations

from collections.abc import Iterable
from dataclasses import dataclass
from typing import Any

import numpy as np
import pandas as pd

try:
    from mmsim import _core
except ImportError as e:  # pragma: no cover - depends on the local build
    raise ImportError(
        "mmsim._core is not built. Build it with CMake:\n"
        "  cmake -S . -B build -DMMSIM_WITH_OPTLIB=ON -DMMSIM_BUILD_PYTHON=ON\n"
        "  cmake --build build --config Release --target _core\n"
        "using the same Python as this one (activate the virtual environment first)."
    ) from e

MODES = {
    "random": _core.FairValueSource.RandomWalk,
    "constant": _core.FairValueSource.Constant,
    "optlib": _core.FairValueSource.Optlib,
}
TICKS_PER_DOLLAR = 100
WITH_OPTLIB: bool = _core.with_optlib


def config(seed: int = 1, mode: str = "random", *, hedge: float | None = None, skew: float = 0.0,
           mmvol: float = 0.0, informed: float = 0.0, learnvol: bool = False,
           record_every: float = 5.0, duration_minutes: float = 390.0) -> _core.BacktestConfig:
    """A BacktestConfig from the same options as the command line. hedge=None: no hedge;
    a number: hedge with that band in shares. record_every=0: no event log."""
    if mode not in MODES:
        raise ValueError(f"mode must be one of {sorted(MODES)}, not {mode!r}")
    c = _core.BacktestConfig()
    c.fair_source = MODES[mode]
    c.fair_seed = seed
    c.flow.seed = seed
    c.duration = duration_minutes * 60.0
    c.record_every = record_every
    if hedge is not None:
        c.hedge.enabled = True
        c.hedge.band_shares = float(hedge)
    c.mm.skew_per_contract = skew
    c.mm_vol = mmvol
    c.flow.informed_share = informed
    c.vol_estimator.enabled = learnvol
    return c


@dataclass
class Result:
    """One simulated session."""

    config: Any       # the _core.BacktestConfig it ran with
    raw: Any          # the _core.BacktestResult: every number the C++ side computed
    samples: pd.DataFrame
    fills: pd.DataFrame

    @property
    def attribution(self) -> pd.Series:
        """Where the P&L came from, in dollars (empty without the optlib fair value)."""
        a = self.raw.attribution
        if not a.available:
            return pd.Series(dtype=float)
        return pd.Series({
            "edge": a.edge, "delta": a.delta, "gamma": a.gamma, "theta": a.theta, "other": a.other,
            "tick rounding": a.ticks, "hedge moves": a.hedge_move, "hedge cost": -a.hedge_cost,
            "total": a.total(), "markout": a.markout,
        })

    def summary(self) -> dict[str, float]:
        """Headline numbers, one dict per session (a row of run_many's table)."""
        r = self.raw
        return {
            "seed": self.config.fair_seed,
            "fills": r.mm.fills,
            "mean_abs_position": r.mm.mean_abs_position,
            "edge": float(r.edge_pnl),
            "inventory": float(r.inventory_pnl),
            "hedge_pnl": r.hedge_pnl,
            "hedge_cost": r.hedge.cost,
            "total": r.total_pnl_hedged,
            "start_spot": r.start_spot,
            "final_spot": r.final_spot,
            "mm_final_vol": r.mm_final_vol,
            "markout": r.attribution.markout,
        }


def _samples_frame(columns: dict[str, np.ndarray]) -> pd.DataFrame:
    df = pd.DataFrame(columns)
    if df.empty:
        return df
    for col in ("fair", "mm_theo", "bid", "ask"):  # ticks -> dollars per share
        df[col] = df[col] / TICKS_PER_DOLLAR
    df.index = pd.Index(df.pop("seconds") / 60.0, name="minute")
    return df


def _fills_frame(columns: dict[str, np.ndarray]) -> pd.DataFrame:
    df = pd.DataFrame(columns)
    if df.empty:
        return df
    for col in ("price", "fair"):
        df[col] = df[col] / TICKS_PER_DOLLAR
    # What each fill earned against fair value: + bought below / sold above it. Dollars:
    # 1 tick on 1 contract is $1.
    df["edge"] = df["side"] * (df["fair"] - df["price"]) * TICKS_PER_DOLLAR * df["qty"]
    df.index = pd.Index(df.pop("seconds") / 60.0, name="minute")
    return df


def run_config(c: _core.BacktestConfig) -> Result:
    """Run a hand-built BacktestConfig."""
    raw, samples, fills = _core.run_backtest(c)
    return Result(c, raw, _samples_frame(samples), _fills_frame(fills))


def run(seed: int = 1, mode: str = "random", **options: Any) -> Result:
    """Run one session; options as in config()."""
    return run_config(config(seed, mode, **options))


def run_many(seeds: Iterable[int], mode: str = "random", **options: Any) -> pd.DataFrame:
    """One session per seed, without event logs; one summary row each, indexed by seed."""
    options.setdefault("record_every", 0.0)
    rows = [run(seed, mode, **options).summary() for seed in seeds]
    return pd.DataFrame(rows).set_index("seed")