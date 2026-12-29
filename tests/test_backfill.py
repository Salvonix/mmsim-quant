from datetime import date

import numpy as np
import pandas as pd

from mmsim.collector import storage
from mmsim.collector.backfill import complete_sessions, store_sessions
from mmsim.data.loader import load_bars


def session_bars(day: str, minutes: int = 390, start_utc: str = "14:30") -> pd.DataFrame:
    """1-minute bars from the open, in UTC (14:30 UTC = 09:30 New York in winter)."""
    ts = pd.date_range(f"{day} {start_utc}", periods=minutes, freq="1min", tz="UTC")
    close = 600 + np.arange(minutes) * 0.01
    return pd.DataFrame({"ts": ts, "open": close, "high": close + 0.05, "low": close - 0.05,
                         "close": close, "volume": 1000})


def week() -> pd.DataFrame:
    # Christmas week 2026: full sessions on the 22nd and 23rd, an early close on the 24th.
    return pd.concat([session_bars("2026-12-22"), session_bars("2026-12-23"),
                      session_bars("2026-12-24", minutes=210)], ignore_index=True)


def test_only_finished_sessions_are_kept():
    # 15:00 New York on the 23rd: the 22nd is complete, the 23rd still trading.
    now = pd.Timestamp("2026-12-23 20:00", tz="UTC")
    sessions = complete_sessions(week(), now)
    assert list(sessions) == [date(2026, 12, 22)]
    assert len(sessions[date(2026, 12, 22)]) == 390


def test_early_close_counts_as_complete_after_13_00():
    now = pd.Timestamp("2026-12-24 19:00", tz="UTC")   # 14:00 New York
    sessions = complete_sessions(week(), now)
    assert date(2026, 12, 24) in sessions
    assert len(sessions[date(2026, 12, 24)]) == 210


def test_bars_outside_regular_hours_are_dropped():
    bars = session_bars("2026-12-22", minutes=400, start_utc="14:25")   # 5 minutes pre-open
    sessions = complete_sessions(bars, pd.Timestamp("2026-12-23 12:00", tz="UTC"))
    assert len(sessions[date(2026, 12, 22)]) == 390


def test_store_then_skip_then_improve(tmp_path):
    now = pd.Timestamp("2026-12-28 12:00", tz="UTC")
    lines = store_sessions(week(), tmp_path, "SPY", now)
    assert [line.split(":")[0] for line in lines] == ["bars 2026-12-22", "bars 2026-12-23",
                                                       "bars 2026-12-24"]
    assert len(load_bars(root=tmp_path)) == 390 + 390 + 210

    # The same download again: nothing new.
    assert all("already stored" in line for line in store_sessions(week(), tmp_path, "SPY", now))

    # A session stored with gaps is replaced when a later download has more bars.
    path = storage.session_path(tmp_path, "SPY", date(2026, 12, 22), "clean")
    storage.write_parquet(pd.read_parquet(path).head(300), path)
    lines = store_sessions(week(), tmp_path, "SPY", now)
    assert lines[0].startswith("bars 2026-12-22: 390/390 stored")
    assert len(pd.read_parquet(path)) == 390


def test_incomplete_session_is_flagged(tmp_path):
    bars = session_bars("2026-12-22", minutes=300)
    lines = store_sessions(bars, tmp_path, "SPY", pd.Timestamp("2026-12-28", tz="UTC"))
    assert "WARNING: incomplete session" in lines[0]


def test_no_complete_session(tmp_path):
    bars = session_bars("2026-12-23")
    lines = store_sessions(bars, tmp_path, "SPY", pd.Timestamp("2026-12-23 18:00", tz="UTC"))
    assert lines == ["bars: no complete session in the download"]
