"""Cut real stored snapshots down to small test fixtures.

    python -m mmsim.data.fixtures --root data --day 2026-12-21

Writes ``tests/fixtures/SPY_bars_sample.parquet`` (the session's first 30 bars) and
``tests/fixtures/SPY_chain_sample.parquet`` (one snapshot: the 2 nearest expiries, calls and puts,
the 10 strikes on each side of spot). A few kilobytes of real Yahoo data, small enough to
commit, so tests can check the code against the real format and not only hand-made frames.
"""
from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

import pandas as pd

from mmsim.data.loader import load_bars, load_chain
from mmsim.data.schema import BAR_COLUMNS, CHAIN_COLUMNS

FIXTURES = Path("tests/fixtures")


def trim_chain(chain: pd.DataFrame, expiries: int = 2, strikes_each_side: int = 10) -> pd.DataFrame:
    spot = float(chain["spot"].iloc[0])
    keep_exp = sorted(chain["expiry"].unique())[:expiries]
    out = []
    for (_, _), g in chain[chain["expiry"].isin(keep_exp)].groupby(["expiry", "type"], sort=True):
        g = g.sort_values("strike")
        below = g[g["strike"] <= spot].tail(strikes_each_side)
        above = g[g["strike"] > spot].head(strikes_each_side)
        out.append(pd.concat([below, above]))
    return pd.concat(out, ignore_index=True)[CHAIN_COLUMNS]


def make_fixtures(symbol: str = "SPY", day=None, time: str | None = None,
                  root: str | os.PathLike = "data", out: str | os.PathLike = FIXTURES,
                  bars: int = 30) -> tuple[Path, Path]:
    chain = load_chain(symbol, day=day, time=time, root=root)
    snap_day = pd.Timestamp(chain["snapshot_ts"].iloc[0]).strftime("%Y-%m-%d")
    day_bars = load_bars(symbol, start=snap_day, end=pd.Timestamp(snap_day) + pd.Timedelta("1D"),
                         root=root)
    if day_bars.empty:
        raise FileNotFoundError(f"no {symbol} bars stored for {snap_day}")
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    bars_path = out / f"{symbol.upper()}_bars_sample.parquet"
    chain_path = out / f"{symbol.upper()}_chain_sample.parquet"
    day_bars.head(bars)[BAR_COLUMNS].to_parquet(bars_path, index=False)
    trim_chain(chain).to_parquet(chain_path, index=False)
    return bars_path, chain_path


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="python -m mmsim.data.fixtures", description=__doc__.splitlines()[0])
    p.add_argument("--symbol", default="SPY")
    p.add_argument("--root", default="data")
    p.add_argument("--day", help="YYYY-MM-DD (default: the latest day stored)")
    p.add_argument("--time", help="HHMM UTC: last snapshot at or before (default: the day's last)")
    p.add_argument("--out", default=str(FIXTURES))
    a = p.parse_args(argv)
    for path in make_fixtures(a.symbol, a.day, a.time, a.root, a.out):
        print(f"{path}  ({path.stat().st_size / 1024:.1f} KiB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())