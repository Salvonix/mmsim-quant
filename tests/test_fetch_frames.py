import numpy as np
import pandas as pd
import pytest

from mmsim.collector.fetch import (
    bars_from_history, chain_side_frame, expiry_close_utc, with_retry,
)
from mmsim.data.schema import BAR_COLUMNS, CHAIN_COLUMNS

from conftest import SNAP, SPOT, yahoo_side


def test_expiry_close_follows_new_york_daylight_saving():
    assert expiry_close_utc("2026-12-18") == pd.Timestamp("2026-12-18 21:00", tz="UTC")  # EST
    assert expiry_close_utc("2026-07-17") == pd.Timestamp("2026-07-17 20:00", tz="UTC")  # EDT


def test_chain_side_frame_schema_and_intraday_T():
    raw = yahoo_side([590.0, 600.0], [3.0, 2.0], [3.2, 2.1])
    df = chain_side_frame(raw, "C", "2026-12-18", SNAP, SPOT)
    assert list(df.columns) == CHAIN_COLUMNS
    # 15:00 UTC on 12-14 to 21:00 UTC on 12-18 is 4 days and 6 hours
    assert df["T"].iloc[0] == pytest.approx((4 + 6 / 24) / 365)
    assert df["asof"].iloc[0] == pd.Timestamp("2026-12-14")
    assert df["mid"].tolist() == pytest.approx([3.1, 2.05])
    assert (df["type"] == "C").all() and (df["spot"] == SPOT).all()


def test_chain_side_frame_coerces_bad_numbers():
    raw = yahoo_side([600.0], [2.0], [2.1])
    raw["bid"] = raw["bid"].astype(object)
    raw.loc[0, "bid"] = "n/a"
    raw.loc[0, "volume"] = np.nan
    df = chain_side_frame(raw, "P", "2026-12-18", SNAP, SPOT)
    assert np.isnan(df["bid"].iloc[0]) and df["volume"].iloc[0] == 0


def test_bars_from_history_converts_to_utc():
    idx = pd.date_range("2026-12-14 09:30", periods=3, freq="1min", tz="America/New_York")
    hist = pd.DataFrame({"Open": 1.0, "High": 2.0, "Low": 0.5, "Close": 1.5,
                         "Volume": [1.0, np.nan, 3.0], "Dividends": 0.0}, index=idx)
    bars = bars_from_history(hist)
    assert list(bars.columns) == BAR_COLUMNS
    assert bars["ts"].iloc[0] == pd.Timestamp("2026-12-14 14:30", tz="UTC")
    assert bars["volume"].tolist() == [1, 0, 3]


def test_bars_from_history_rejects_empty():
    with pytest.raises(RuntimeError):
        bars_from_history(pd.DataFrame())


def test_with_retry_backs_off_then_succeeds():
    calls, waits = [], []

    def flaky():
        calls.append(1)
        if len(calls) < 3:
            raise ConnectionError("rate limited")
        return "ok"

    assert with_retry(flaky, "x", attempts=3, base_delay=1.0, sleep=waits.append) == "ok"
    assert waits == [1.0, 2.0]


def test_with_retry_gives_up_with_runtime_error():
    def always_fails():
        raise ConnectionError("down")

    with pytest.raises(RuntimeError, match="failed to download SPY spot after 2 attempts"):
        with_retry(always_fails, "SPY spot", attempts=2, sleep=lambda s: None)
