"""Where snapshots live on disk, and how they are written.

Layout: ``<root>/<stage>/<YYYY-MM-DD>/<SYMBOL>_<kind>_<HHMM>.parquet``, with the date and time
in UTC. ``stage`` is ``raw`` (exactly what was downloaded) or ``clean`` (after validation).
"""
from __future__ import annotations

import os
import tempfile
from pathlib import Path

import pandas as pd

STAGES = ("raw", "clean")
KINDS = ("bars", "chain")


def snapshot_path(root: str | os.PathLike, symbol: str, kind: str, ts: pd.Timestamp,
                  stage: str = "raw") -> Path:
    if stage not in STAGES:
        raise ValueError(f"stage must be one of {STAGES}, got {stage!r}")
    if kind not in KINDS:
        raise ValueError(f"kind must be one of {KINDS}, got {kind!r}")
    ts = pd.Timestamp(ts)
    ts = ts.tz_localize("UTC") if ts.tzinfo is None else ts.tz_convert("UTC")
    return Path(root) / stage / ts.strftime("%Y-%m-%d") / f"{symbol.upper()}_{kind}_{ts:%H%M}.parquet"


def write_parquet(df: pd.DataFrame, path: str | os.PathLike) -> Path:
    """Write ``df`` to ``path`` atomically: a crash never leaves a half-written file."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=path.parent, prefix=path.name + ".", suffix=".tmp")
    os.close(fd)
    try:
        df.to_parquet(tmp, index=False)
        os.replace(tmp, path)
    except BaseException:
        Path(tmp).unlink(missing_ok=True)
        raise
    return path
