"""Decide what the scheduled collector should download right now.

GitHub's cron runs in UTC and knows nothing about New York daylight saving time, so the
workflow fires every hour of a wide UTC window and asks this module whether to collect:

    python -m mmsim.collector.schedule          # prints e.g. "what=chain"

* Weekends, and outside 09:30-16:30 New York time: nothing.
* During the session: the option chain (one snapshot per run).
* From 16:00 New York time: the chain and the day's 1-minute bars. Yahoo serves the whole
  day's bars in one download, so one bars run per day is enough.

US market holidays are not known here; on a holiday the collector stores a chain whose quotes
are the previous session's. Their ``last_trade_ts`` shows it.
"""
from __future__ import annotations

import os
import sys

import pandas as pd

NY = "America/New_York"
OPEN = (9, 30)
LAST_RUN = (16, 30)      # leave room for a run that GitHub starts a little late
BARS_FROM = (16, 0)


def plan(now: pd.Timestamp | None = None) -> list[str]:
    """Kinds to collect at ``now`` (any timezone; default: the current time)."""
    now = pd.Timestamp.now(tz="UTC") if now is None else pd.Timestamp(now)
    if now.tzinfo is None:
        now = now.tz_localize("UTC")
    ny = now.tz_convert(NY)
    hm = (ny.hour, ny.minute)
    if ny.weekday() >= 5 or not (OPEN <= hm <= LAST_RUN):
        return []
    return ["bars", "chain"] if hm >= BARS_FROM else ["chain"]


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