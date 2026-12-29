"""Store each complete session of 1-minute bars once, whenever a run gets through.

Yahoo serves the last 7 days of 1-minute bars in one download. Splitting that download by New
York session and storing the sessions not yet stored means a skipped or late run costs nothing:
the next run that gets through fills every gap of the past week.
"""
from __future__ import annotations

from datetime import date, timedelta
from pathlib import Path

import pandas as pd

from mmsim.collector import storage
from mmsim.collector.market_calendar import NY, is_trading_day, session_bounds, session_minutes
from mmsim.collector.validate import ValidationError, validate_bars

SETTLE = timedelta(minutes=30)   # leave Yahoo time to publish a session's last bars


def complete_sessions(bars: pd.DataFrame, now: pd.Timestamp) -> dict[date, pd.DataFrame]:
    """Split bars by New York session, keeping only sessions that ended at least SETTLE ago.

    Bars outside regular hours are dropped.
    """
    now_ny = pd.Timestamp(now).tz_convert(NY)
    ts_ny = pd.to_datetime(bars["ts"], utc=True).dt.tz_convert(NY)
    out: dict[date, pd.DataFrame] = {}
    for day in sorted(set(ts_ny.dt.date)):
        if not is_trading_day(day):
            continue
        start, end = session_bounds(day)
        if now_ny < pd.Timestamp(end) + SETTLE:
            continue
        inside = (ts_ny >= pd.Timestamp(start)) & (ts_ny < pd.Timestamp(end))
        if inside.any():
            out[day] = bars[inside.to_numpy()].reset_index(drop=True)
    return out


def _stored_rows(path: Path) -> int:
    return len(pd.read_parquet(path, columns=["ts"])) if path.exists() else 0


def store_sessions(bars: pd.DataFrame, root, symbol: str, now: pd.Timestamp) -> list[str]:
    """Store complete sessions that are missing, or that this download has more bars for.

    Returns one line per session, for the log. Raises ValidationError if a session's bars are
    unusable (nothing is stored for that session).
    """
    lines = []
    for day, raw in complete_sessions(bars, now).items():
        clean, report = validate_bars(raw)
        path = storage.session_path(root, symbol, day, "clean")
        have = _stored_rows(path)
        expected = session_minutes(day)
        if have >= len(clean):
            lines.append(f"bars {day}: already stored ({have}/{expected})")
            continue
        storage.write_parquet(raw, storage.session_path(root, symbol, day, "raw"))
        storage.write_parquet(clean, path)
        gap = "" if len(clean) >= 0.95 * expected else "  WARNING: incomplete session"
        lines.append(f"bars {day}: {len(clean)}/{expected} stored ({report}){gap}")
    if not lines:
        lines.append("bars: no complete session in the download")
    return lines


__all__ = ["complete_sessions", "store_sessions", "ValidationError"]
