"""Command line: download, store raw, validate, store clean.

    python -m mmsim.collector --symbol SPY --what bars,chain --root data

Bars: the last 7 days are downloaded and every complete session not yet stored is saved (see
``backfill``). Chain: one snapshot, stored under the current time.

Exit code 0 if every requested kind succeeded, 1 otherwise. A chain's raw download is stored
even when validation fails, so nothing fetched is lost.
"""
from __future__ import annotations

import argparse
import sys

import pandas as pd

from mmsim.collector import backfill, fetch, storage, validate


def run(symbol: str, kinds: list[str], root: str, interval: str, max_days: int | None,
        now: pd.Timestamp | None = None) -> int:
    now = pd.Timestamp.now(tz="UTC") if now is None else now
    failures = 0
    for kind in kinds:
        try:
            if kind == "bars":
                raw = fetch.fetch_bars(symbol, interval=interval, period="7d")
                for line in backfill.store_sessions(raw, root, symbol, now):
                    print(line)
                continue
            raw = fetch.fetch_chain(symbol, max_days=max_days, now=now)
            storage.write_parquet(raw, storage.snapshot_path(root, symbol, kind, now, "raw"))
            clean, report = validate.validate_chain(raw)
            path = storage.write_parquet(clean, storage.snapshot_path(root, symbol, kind, now, "clean"))
            print(f"{report} -> {path}")
        except RuntimeError as exc:  # includes ValidationError
            failures += 1
            print(f"{kind}: FAILED: {exc}", file=sys.stderr)
    return 1 if failures else 0


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="python -m mmsim.collector", description=__doc__.splitlines()[0])
    p.add_argument("--symbol", default="SPY")
    p.add_argument("--what", default="bars,chain", help="comma-separated: bars, chain")
    p.add_argument("--root", default="data", help="data folder (default: data)")
    p.add_argument("--interval", default="1m", help="bar interval (default: 1m)")
    p.add_argument("--max-days", type=int, default=None, help="farthest expiry, in days")
    a = p.parse_args(argv)
    kinds = [k.strip() for k in a.what.split(",") if k.strip()]
    bad = [k for k in kinds if k not in storage.KINDS]
    if bad:
        p.error(f"unknown kind(s): {', '.join(bad)}")
    return run(a.symbol, kinds, a.root, a.interval, a.max_days)


if __name__ == "__main__":
    sys.exit(main())
