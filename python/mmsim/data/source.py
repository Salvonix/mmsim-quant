"""Replay stored market data as one stream of events in time order.

    for event in ReplaySource("SPY", start="2026-12-14", end="2026-12-15"):
        state.apply(event)          # what the market looks like *now*
        ...                         # strategy decides using state only

Each event carries ``ts``: the moment the information became **known**, never earlier.

* A 1-minute bar stamped 14:30 covers 14:30-14:31, so its close is only known at 14:31.
  Its event time is therefore ``bar start + bar_interval``. Using the start time would let a
  backtest see a price one minute before it happened (look-ahead bias).
* A chain snapshot is known at ``snapshot_ts``, the moment it was downloaded.

When a bar and a chain arrive in the same minute, the bar comes first, so a strategy reacting
to a chain already sees the latest spot. Chains are read from disk only when their turn comes,
so replaying many days does not load every snapshot into memory.
"""
from __future__ import annotations

import argparse
import os
import sys
from collections.abc import Iterator
from dataclasses import dataclass
from pathlib import Path

import pandas as pd

from mmsim.data.loader import _utc, list_chain_snapshots, load_bars
from mmsim.data.schema import CHAIN_COLUMNS


@dataclass(frozen=True)
class BarEvent:
    ts: pd.Timestamp          # when the bar closed (known time)
    bar_start: pd.Timestamp
    open: float
    high: float
    low: float
    close: float
    volume: float


@dataclass(frozen=True)
class ChainEvent:
    ts: pd.Timestamp          # snapshot_ts: when the chain was downloaded
    chain: pd.DataFrame       # CHAIN_COLUMNS
    path: Path


MarketEvent = BarEvent | ChainEvent


def _file_time(path: Path) -> pd.Timestamp:
    """Snapshot time from the file name (``<day>/<SYM>_chain_<HHMM>.parquet``), to the minute."""
    hhmm = path.stem.rsplit("_", 1)[-1]
    return pd.Timestamp(f"{path.parent.name} {hhmm[:2]}:{hhmm[2:]}", tz="UTC")


class ReplaySource:
    """Bars and chain snapshots for ``symbol`` between ``start`` and ``end`` (UTC, inclusive).

    ``start``/``end`` accept anything ``pd.Timestamp`` does; a naive time is taken as UTC, and a
    bare date as midnight UTC. ``end=None`` replays everything stored after ``start``.
    """

    def __init__(self, symbol: str = "SPY", start=None, end=None,
                 root: str | os.PathLike = "data", stage: str = "clean",
                 bar_interval: str | pd.Timedelta = "1min",
                 kinds: tuple[str, ...] = ("bars", "chain")):
        bad = [k for k in kinds if k not in ("bars", "chain")]
        if bad:
            raise ValueError(f"unknown kind(s): {bad}")
        self.symbol = symbol.upper()
        self.start = None if start is None else _utc(start)
        self.end = None if end is None else _utc(end)
        self.root = Path(root)
        self.stage = stage
        self.bar_interval = pd.Timedelta(bar_interval)
        self.kinds = kinds

    def _in_range(self, ts: pd.Timestamp) -> bool:
        return (self.start is None or ts >= self.start) and (self.end is None or ts <= self.end)

    def bar_events(self) -> list[BarEvent]:
        if "bars" not in self.kinds:
            return []
        bars = load_bars(self.symbol, root=self.root, stage=self.stage)
        events = [BarEvent(ts=row.ts + self.bar_interval, bar_start=row.ts,
                           open=float(row.open), high=float(row.high), low=float(row.low),
                           close=float(row.close), volume=float(row.volume))
                  for row in bars.itertuples(index=False)]
        return [e for e in events if self._in_range(e.ts)]

    def chain_files(self) -> list[Path]:
        """Chain snapshots whose file time falls in range, oldest first (nothing is read)."""
        if "chain" not in self.kinds:
            return []
        files = list_chain_snapshots(self.symbol, root=self.root, stage=self.stage)
        # The file name is floored to the minute, so widen the start by one minute here and
        # apply the exact check on snapshot_ts once the file is read.
        lo = None if self.start is None else self.start - pd.Timedelta("1min")
        return sorted((f for f in files
                       if (lo is None or _file_time(f) >= lo)
                       and (self.end is None or _file_time(f) <= self.end)), key=_file_time)

    def __iter__(self) -> Iterator[MarketEvent]:
        bars = self.bar_events()
        chains = self.chain_files()
        i = j = 0
        while i < len(bars) or j < len(chains):
            # Bars close on whole minutes; a chain's file minute is its snapshot_ts floored.
            # So "bar first on a tie" here gives the same order as comparing exact times.
            take_bar = j == len(chains) or (i < len(bars) and bars[i].ts <= _file_time(chains[j]))
            if take_bar:
                yield bars[i]
                i += 1
                continue
            path = chains[j]
            j += 1
            chain = pd.read_parquet(path)[CHAIN_COLUMNS]
            if chain.empty:
                continue
            ts = _utc(chain["snapshot_ts"].iloc[0])
            if self._in_range(ts):
                yield ChainEvent(ts=ts, chain=chain, path=path)

    def summary(self) -> pd.DataFrame:
        """Bars and chain snapshots per UTC day; reads only the bars, not the chains."""
        bars = pd.Series([e.ts.strftime("%Y-%m-%d") for e in self.bar_events()], dtype=object)
        chains = pd.Series([f.parent.name for f in self.chain_files()], dtype=object)
        out = pd.DataFrame({"bars": bars.value_counts(), "chains": chains.value_counts()})
        return out.fillna(0).astype(int).sort_index().rename_axis("day")


class MarketState:
    """The latest known market: last bar (spot) and last chain. Feed it every event in order."""

    def __init__(self) -> None:
        self.now: pd.Timestamp | None = None
        self.last_bar: BarEvent | None = None
        self.chain: pd.DataFrame | None = None
        self.chain_ts: pd.Timestamp | None = None

    def apply(self, event: MarketEvent) -> None:
        if self.now is not None and event.ts < self.now:
            raise ValueError(f"event at {event.ts} arrived after {self.now}: replay out of order")
        self.now = event.ts
        if isinstance(event, BarEvent):
            self.last_bar = event
        else:
            self.chain, self.chain_ts = event.chain, event.ts

    @property
    def spot(self) -> float | None:
        """Last traded underlying price: the latest bar's close."""
        return None if self.last_bar is None else self.last_bar.close

    def quote(self, contract: str) -> pd.Series | None:
        """The latest chain row for one OCC contract symbol, or None if not in the chain."""
        if self.chain is None:
            return None
        rows = self.chain[self.chain["contract"] == contract]
        return None if rows.empty else rows.iloc[0]


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="python -m mmsim.data.source",
                                description="Show what stored data a replay would see.")
    p.add_argument("--symbol", default="SPY")
    p.add_argument("--root", default="data")
    p.add_argument("--start")
    p.add_argument("--end")
    a = p.parse_args(argv)
    summary = ReplaySource(a.symbol, a.start, a.end, root=a.root).summary()
    if summary.empty:
        print(f"no clean {a.symbol.upper()} data under {a.root}/clean")
        return 1
    print(summary.to_string())
    return 0


if __name__ == "__main__":
    sys.exit(main())