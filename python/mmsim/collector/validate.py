"""Validation rules applied before data is stored as ``clean``.

The rules remove rows that are broken, not rows that are merely unattractive: wide spreads and
strikes with no open interest are kept, because a market maker quotes there. Use optlib's
``clean_chain`` in the analysis layer when a smile fit needs stricter filtering.
"""
from __future__ import annotations

from dataclasses import dataclass, field

import numpy as np
import pandas as pd


class ValidationError(RuntimeError):
    """The download is unusable as a whole (too small, or a side is missing)."""


@dataclass
class Report:
    kind: str
    rows_in: int
    rows_out: int = 0
    dropped: dict[str, int] = field(default_factory=dict)

    def __str__(self) -> str:
        parts = ", ".join(f"{k}: {v}" for k, v in self.dropped.items() if v) or "none"
        return f"{self.kind}: {self.rows_in} rows in, {self.rows_out} kept (dropped {parts})"


def _apply(df: pd.DataFrame, rules: dict[str, pd.Series], report: Report) -> pd.DataFrame:
    keep = pd.Series(True, index=df.index)
    for name, bad in rules.items():
        bad = bad.fillna(True) & keep  # count each row once, under the first rule it breaks
        report.dropped[name] = int(bad.sum())
        keep &= ~bad
    return df[keep]


def validate_bars(df: pd.DataFrame, min_rows: int = 1) -> tuple[pd.DataFrame, Report]:
    """Drop bars with missing or non-positive prices, high below low, or a repeated timestamp."""
    rep = Report("bars", len(df))
    px = df[["open", "high", "low", "close"]]
    out = _apply(df, {
        "missing price": px.isna().any(axis=1),
        "non-positive price": (px <= 0).any(axis=1),
        "high below low": df["high"] < df["low"],
        "duplicate ts": df["ts"].duplicated(keep="last"),
    }, rep)
    out = out.sort_values("ts").reset_index(drop=True)
    rep.rows_out = len(out)
    if rep.rows_out < min_rows:
        raise ValidationError(f"only {rep.rows_out} usable bars (need {min_rows})")
    return out, rep


def validate_chain(df: pd.DataFrame, min_rows: int = 100) -> tuple[pd.DataFrame, Report]:
    """Drop broken quotes; raise ValidationError if the chain looks incomplete.

    A row is dropped when the strike is missing or not positive, bid or ask is negative or missing,
    both bid and ask are zero, the quote is crossed (bid > ask with ask > 0), T is not positive,
    or the same contract appears twice. ``mid`` is recomputed. The whole chain is rejected
    when no contract traded on the snapshot's own day (a holiday or pre-open snapshot).
    """
    rep = Report("chain", len(df))
    bid, ask = df["bid"], df["ask"]
    out = _apply(df, {
        "bad strike": ~(df["strike"] > 0),
        "missing quote": bid.isna() | ask.isna(),
        "negative quote": (bid < 0) | (ask < 0),
        "no quote": (bid == 0) & (ask == 0),
        "crossed": (ask > 0) & (bid > ask),
        "expired": ~(df["T"] > 0),
        "duplicate contract": df.duplicated(["expiry", "strike", "type"], keep="last"),
    }, rep).copy()
    out["mid"] = (out["bid"] + out["ask"]) / 2.0
    out = out.sort_values(["expiry", "type", "strike"]).reset_index(drop=True)
    rep.rows_out = len(out)
    if rep.rows_out < min_rows:
        raise ValidationError(f"only {rep.rows_out} usable quotes (need {min_rows})")
    sides = set(out["type"])
    if sides != {"C", "P"}:
        raise ValidationError(f"chain has sides {sorted(sides)}, expected both C and P")
    if not np.isfinite(out["spot"]).all():
        raise ValidationError("chain has no usable spot price")
    _require_fresh(out)
    return out, rep


def _require_fresh(chain: pd.DataFrame) -> None:
    """Reject a chain with no trade on the snapshot's own New York day.

    On a holiday, or before the open, Yahoo still serves the last session's quotes; storing
    them under today's date would look like a real snapshot.
    """
    ny = "America/New_York"
    snap_day = pd.Timestamp(chain["snapshot_ts"].iloc[0]).tz_convert(ny).date()
    newest = pd.to_datetime(chain["last_trade_ts"], utc=True).max()
    if pd.isna(newest) or newest.tz_convert(ny).date() != snap_day:
        when = "never" if pd.isna(newest) else f"{newest.tz_convert(ny):%Y-%m-%d %H:%M} New York"
        raise ValidationError(f"stale chain: newest trade {when}, snapshot taken on {snap_day}")
