"""Decide what the scheduled collector should download right now.

GitHub's cron runs in UTC, knows nothing about New York daylight saving time or market holidays,
and often starts scheduled runs late or skips them. So the workflow fires often and asks this
module what is worth doing:

    python -m mmsim.collector.schedule          # prints e.g. "what=bars,chain"

* The option chain: only while today's session is open (until 15 minutes after the close,
  when SPY options stop trading). A chain is a snapshot, so a missed run cannot be made up.
* Bars: on every run. The collector downloads the last 7 days of 1-minute bars and stores only
  complete sessions it does not have yet, so any run that gets through fills the gaps.
"""
from __future__ import annotations

import os
import sys
from datetime import datetime, timedelta

import pandas as pd

from mmsim.collector.market_calendar import NY, is_trading_day, session_bounds

CHAIN_GRACE = timedelta(minutes=15)   # SPY options trade until 16:15 New York time


def _ny(now: pd.Timestamp | None) -> datetime:
    now = pd.Timestamp.now(tz="UTC") if now is None else pd.Timestamp(now)
    if now.tzinfo is None:
        now = now.tz_localize("UTC")
    return now.tz_convert(NY).to_pydatetime()


def market_open(now: pd.Timestamp | None = None) -> bool:
    """Whether today's session (plus the grace period) is under way at ``now``."""
    ny = _ny(now)
    if not is_trading_day(ny.date()):
        return False
    start, end = session_bounds(ny.date())
    return start <= ny <= end + CHAIN_GRACE


def plan(now: pd.Timestamp | None = None) -> list[str]:
    """Kinds to collect at ``now`` (any timezone; naive means UTC; default: the current time)."""
    return ["bars", "chain"] if market_open(now) else ["bars"]


def main() -> int:
    kinds = plan()
    line = f"what={','.join(kinds)}"
    print(line)
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a", encoding="utf-8") as f:
            f.write(line + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
