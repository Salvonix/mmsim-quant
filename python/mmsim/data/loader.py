"""Read stored snapshots back (offline; never touches the network)."""
from __future__ import annotations

import os
from pathlib import Path

import pandas as pd

from mmsim.data.schema import BAR_COLUMNS, CHAIN_COLUMNS


def _files(root, stage: str, symbol: str, kind: str, day: str | None = None) -> list[Path]:
    base = Path(root) / stage
    pattern = f"{day or '*'}/{symbol.upper()}_{kind}_*.parquet"
    return sorted(base.glob(pattern))


def _utc(ts) -> pd.Timestamp:
    ts = pd.Timestamp(ts)
    return ts.tz_localize("UTC") if ts.tzinfo is None else ts.tz_convert("UTC")


def load_bars(symbol: str = "SPY", start=None, end=None, root: str | os.PathLike = "data",
              stage: str = "clean") -> pd.DataFrame:
    """All stored bars between ``start`` and ``end`` (inclusive, UTC), de-duplicated by time.

    Bars are downloaded several times a day with overlapping windows; the latest download of
    each timestamp wins.
    """
    files = _files(root, stage, symbol, "bars")
    if not files:
        return pd.DataFrame(columns=BAR_COLUMNS)
    df = pd.concat([pd.read_parquet(f) for f in files], ignore_index=True)
    df = df.drop_duplicates("ts", keep="last").sort_values("ts")
    if start is not None:
        df = df[df["ts"] >= _utc(start)]
    if end is not None:
        df = df[df["ts"] <= _utc(end)]
    return df.reset_index(drop=True)[BAR_COLUMNS]


def list_chain_snapshots(symbol: str = "SPY", day=None, root: str | os.PathLike = "data",
                         stage: str = "clean") -> list[Path]:
    """Chain snapshot files, oldest first; ``day`` (YYYY-MM-DD or a date) limits to one day."""
    d = None if day is None else pd.Timestamp(day).strftime("%Y-%m-%d")
    return _files(root, stage, symbol, "chain", d)


def load_chain(symbol: str = "SPY", day=None, time: str | None = None,
               root: str | os.PathLike = "data", stage: str = "clean") -> pd.DataFrame:
    """One chain snapshot.

    ``day`` picks the date (default: the most recent day stored). ``time`` ("HHMM", UTC) picks
    the last snapshot at or before that time; without it, the day's last snapshot.
    """
    files = list_chain_snapshots(symbol, day, root, stage)
    if not files:
        raise FileNotFoundError(f"no {stage} {symbol} chain snapshots"
                                + (f" on {pd.Timestamp(day):%Y-%m-%d}" if day is not None else ""))
    if day is None:
        last_day = files[-1].parent.name
        files = [f for f in files if f.parent.name == last_day]
    if time is not None:
        files = [f for f in files if f.stem.rsplit("_", 1)[-1] <= time]
        if not files:
            raise FileNotFoundError(f"no {symbol} chain snapshot at or before {time} UTC")
    return pd.read_parquet(files[-1])[CHAIN_COLUMNS]
