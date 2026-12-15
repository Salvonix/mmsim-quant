"""Download intraday bars and option chains from Yahoo Finance (yfinance).

Only the ``fetch_*`` functions touch the network. The conversion helpers work on plain
DataFrames, so they are tested offline. Every failure is raised as ``RuntimeError`` with a
message that says what was being downloaded.
"""
from __future__ import annotations

import time
from typing import Callable, TypeVar

import numpy as np
import pandas as pd

from mmsim.data.schema import BAR_COLUMNS, CHAIN_COLUMNS, EXPIRY_HOUR, EXPIRY_TZ

try:  # optional dependency: pip install -e ".[collector]"
    import yfinance as yf
except ImportError:  # pragma: no cover
    yf = None

T_ = TypeVar("T_")

SECONDS_PER_YEAR = 365.0 * 24 * 3600


def _require_yfinance() -> None:
    if yf is None:
        raise RuntimeError('yfinance is not installed; run pip install -e ".[collector]"')


def with_retry(fn: Callable[[], T_], what: str, attempts: int = 3,
               base_delay: float = 2.0, sleep: Callable[[float], None] = time.sleep) -> T_:
    """Call ``fn``; on failure wait ``base_delay * 2**k`` seconds and try again.

    After the last attempt the error is raised as ``RuntimeError`` naming ``what``.
    """
    last: Exception | None = None
    for k in range(attempts):
        try:
            return fn()
        except Exception as exc:  # network, rate limits, parsing, library changes
            last = exc
            if k < attempts - 1:
                sleep(base_delay * 2 ** k)
    raise RuntimeError(f"failed to download {what} after {attempts} attempts: {last}") from last


# ---------------------------------------------------------------- bars

def bars_from_history(hist: pd.DataFrame) -> pd.DataFrame:
    """Turn a yfinance ``history()`` frame into the mmsim bar schema."""
    if hist is None or len(hist) == 0:
        raise RuntimeError("empty price history")
    idx = pd.DatetimeIndex(hist.index)
    idx = idx.tz_localize("UTC") if idx.tz is None else idx.tz_convert("UTC")
    cols = {c.lower(): c for c in hist.columns}
    out = pd.DataFrame({"ts": idx})
    for name in BAR_COLUMNS[1:]:
        out[name] = pd.to_numeric(hist[cols[name]].to_numpy(), errors="coerce")
    out["volume"] = out["volume"].fillna(0).astype("int64")
    return out[BAR_COLUMNS]


def fetch_bars(symbol: str = "SPY", interval: str = "1m", period: str = "1d") -> pd.DataFrame:
    """Download intraday bars. Yahoo keeps only a short history for small intervals."""
    _require_yfinance()
    hist = with_retry(lambda: yf.Ticker(symbol).history(period=period, interval=interval),
                      f"{symbol} {interval} bars")
    try:
        return bars_from_history(hist)
    except RuntimeError as exc:
        raise RuntimeError(f"no {interval} bars returned for {symbol}") from exc


# ---------------------------------------------------------------- chains

def expiry_close_utc(expiry: str | pd.Timestamp) -> pd.Timestamp:
    """The expiry date at 16:00 New York time, in UTC (handles daylight saving)."""
    day = pd.Timestamp(expiry).normalize().tz_localize(None)
    return (day + pd.Timedelta(hours=EXPIRY_HOUR)).tz_localize(EXPIRY_TZ).tz_convert("UTC")


def chain_side_frame(raw: pd.DataFrame, side: str, expiry: str | pd.Timestamp,
                     snapshot_ts: pd.Timestamp, spot: float) -> pd.DataFrame:
    """Convert one side (calls or puts) of a yfinance ``option_chain`` to the mmsim schema."""
    snapshot_ts = pd.Timestamp(snapshot_ts).tz_convert("UTC")
    expiry_ts = expiry_close_utc(expiry)
    num = lambda col: pd.to_numeric(raw[col], errors="coerce").astype(float)  # noqa: E731
    bid, ask = num("bid"), num("ask")
    last_trade = pd.to_datetime(raw["lastTradeDate"], errors="coerce", utc=True)
    return pd.DataFrame({
        "snapshot_ts": snapshot_ts,
        "asof": snapshot_ts.tz_localize(None).normalize(),
        "expiry": pd.Timestamp(expiry).normalize().tz_localize(None),
        "T": (expiry_ts - snapshot_ts).total_seconds() / SECONDS_PER_YEAR,
        "strike": num("strike"),
        "type": side,
        "bid": bid,
        "ask": ask,
        "mid": (bid + ask) / 2.0,
        "last": num("lastPrice"),
        "volume": num("volume").fillna(0).astype("int64"),
        "open_interest": num("openInterest").fillna(0).astype("int64"),
        "implied_vol": num("impliedVolatility"),
        "contract": raw["contractSymbol"].astype(str),
        "last_trade_ts": last_trade,
        "spot": float(spot),
    })[CHAIN_COLUMNS]


def fetch_chain(symbol: str = "SPY", max_days: int | None = None,
                now: pd.Timestamp | None = None) -> pd.DataFrame:
    """Download every expiry's calls and puts (raw, uncleaned).

    Short-dated expiries are kept, because they are the most traded. ``max_days`` limits how
    far out to go; ``None`` takes every listed expiry.
    """
    _require_yfinance()
    tk = yf.Ticker(symbol)
    snapshot_ts = pd.Timestamp.now(tz="UTC") if now is None else pd.Timestamp(now).tz_convert("UTC")

    spot = with_retry(lambda: float(tk.fast_info["last_price"]), f"{symbol} spot")
    if not np.isfinite(spot) or spot <= 0:
        raise RuntimeError(f"no usable {symbol} spot price")

    expiries = with_retry(lambda: list(tk.options), f"{symbol} expiry list")
    frames = []
    for e in expiries:
        if expiry_close_utc(e) <= snapshot_ts:
            continue
        if max_days is not None and (pd.Timestamp(e) - snapshot_ts.tz_localize(None)).days > max_days:
            continue
        oc = with_retry(lambda e=e: tk.option_chain(e), f"{symbol} chain {e}")
        for side, raw in (("C", oc.calls), ("P", oc.puts)):
            if raw is not None and len(raw) > 0:
                frames.append(chain_side_frame(raw, side, e, snapshot_ts, spot))
    if not frames:
        raise RuntimeError(f"{symbol} option chain came back empty")
    return pd.concat(frames, ignore_index=True)
