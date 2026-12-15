"""Small, deterministic frames shaped like what yfinance returns, so tests never need the network."""
import numpy as np
import pandas as pd
import pytest

from mmsim.collector.fetch import chain_side_frame

SNAP = pd.Timestamp("2026-12-14 15:00", tz="UTC")  # 10:00 New York time
SPOT = 600.0


def yahoo_side(strikes, bid, ask, prefix="SPY261218C"):
    n = len(strikes)
    return pd.DataFrame({
        "contractSymbol": [f"{prefix}{int(k * 1000):08d}" for k in strikes],
        "lastTradeDate": pd.Timestamp("2026-12-12 20:59", tz="UTC"),
        "strike": strikes,
        "lastPrice": np.asarray(bid, float) + 0.01,
        "bid": bid,
        "ask": ask,
        "volume": [10.0] * n,
        "openInterest": [100] * n,
        "impliedVolatility": [0.2] * n,
    })


@pytest.fixture
def raw_chain():
    """Two expiries x calls and puts x 60 strikes: 240 clean quotes."""
    strikes = np.arange(570.0, 630.0, 1.0)
    bid = np.full(len(strikes), 2.0)
    ask = bid + 0.1
    frames = []
    for expiry in ("2026-12-18", "2027-01-15"):
        for side in ("C", "P"):
            raw = yahoo_side(strikes, bid, ask, prefix=f"SPY{expiry[2:4]}{expiry[5:7]}{expiry[8:]}{side}")
            frames.append(chain_side_frame(raw, side, expiry, SNAP, SPOT))
    return pd.concat(frames, ignore_index=True)


@pytest.fixture
def raw_bars():
    ts = pd.date_range("2026-12-14 14:30", periods=30, freq="1min", tz="UTC")
    close = 600 + np.arange(30) * 0.05
    return pd.DataFrame({"ts": ts, "open": close - 0.02, "high": close + 0.05,
                         "low": close - 0.05, "close": close, "volume": 1000})
