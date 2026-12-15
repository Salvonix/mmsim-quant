"""Column definitions shared by the collector and the loader.

Bars
    ``ts`` (UTC, tz-aware), ``open``, ``high``, ``low``, ``close``, ``volume``.

Option chains
    The columns optlib uses (``asof, expiry, T, strike, type, bid, ask, mid, open_interest, spot``)
    keep optlib's names, so optlib's cleaning and smile tools accept an mmsim chain as it is.
    mmsim adds the intraday fields a market maker needs:

    * ``snapshot_ts``: when the chain was downloaded (UTC, tz-aware).
    * ``asof``: the snapshot's calendar date (naive, normalized), as in optlib.
    * ``T``: years from ``snapshot_ts`` to expiry at 16:00 New York time, fractional
      (calendar days / 365), so an intraday snapshot gets the right time to expiry.
    * ``last``, ``volume``, ``implied_vol`` (Yahoo's), ``contract`` (OCC symbol),
      ``last_trade_ts`` (UTC).
"""
from __future__ import annotations

BAR_COLUMNS = ["ts", "open", "high", "low", "close", "volume"]

CHAIN_COLUMNS = [
    "snapshot_ts", "asof", "expiry", "T", "strike", "type",
    "bid", "ask", "mid", "last", "volume", "open_interest", "implied_vol",
    "contract", "last_trade_ts", "spot",
]

EXPIRY_TZ = "America/New_York"
EXPIRY_HOUR = 16
