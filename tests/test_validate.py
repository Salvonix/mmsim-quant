import numpy as np
import pandas as pd
import pytest

from mmsim.collector.validate import ValidationError, validate_bars, validate_chain


def test_clean_chain_passes_untouched(raw_chain):
    clean, rep = validate_chain(raw_chain)
    assert rep.rows_in == rep.rows_out == len(raw_chain) == 240
    assert sum(rep.dropped.values()) == 0


def test_broken_quotes_are_dropped_each_counted_once(raw_chain):
    df = raw_chain.copy()
    df.loc[0, ["bid", "ask"]] = [2.5, 2.0]           # crossed
    df.loc[1, ["bid", "ask"]] = [0.0, 0.0]           # no quote
    df.loc[2, "bid"] = -0.1                          # negative
    df.loc[3, "ask"] = np.nan                        # missing
    df.loc[4, "strike"] = np.nan                     # bad strike (also counted only once)
    df.loc[4, "bid"] = -1.0
    clean, rep = validate_chain(df)
    assert rep.rows_out == 235
    assert rep.dropped["crossed"] == 1
    assert rep.dropped["no quote"] == 1
    assert rep.dropped["negative quote"] == 1
    assert rep.dropped["missing quote"] == 1
    assert rep.dropped["bad strike"] == 1


def test_wide_spreads_and_zero_open_interest_are_kept(raw_chain):
    df = raw_chain.copy()
    df.loc[0, ["bid", "ask"]] = [0.05, 1.00]         # very wide, but a real quote
    df.loc[1, ["bid", "ask"]] = [0.0, 0.05]          # bid of zero, ask quoted
    df.loc[2, "open_interest"] = 0
    clean, rep = validate_chain(df)
    assert rep.rows_out == 240


def test_mid_is_recomputed(raw_chain):
    df = raw_chain.copy()
    df["mid"] = 999.0
    clean, _ = validate_chain(df)
    assert clean["mid"].to_numpy() == pytest.approx(((clean["bid"] + clean["ask"]) / 2).to_numpy())


def test_duplicate_contract_keeps_latest(raw_chain):
    df = raw_chain.copy()
    dup = df.iloc[[0]].copy()
    dup["bid"] = 2.05
    df = __import__("pandas").concat([df, dup], ignore_index=True)
    clean, rep = validate_chain(df)
    assert rep.dropped["duplicate contract"] == 1
    row = clean[(clean["expiry"] == dup["expiry"].iloc[0]) & (clean["strike"] == dup["strike"].iloc[0])
                & (clean["type"] == dup["type"].iloc[0])]
    assert row["bid"].iloc[0] == 2.05


def test_small_or_one_sided_chain_is_rejected(raw_chain):
    with pytest.raises(ValidationError, match="usable quotes"):
        validate_chain(raw_chain.head(50))
    with pytest.raises(ValidationError, match="both C and P"):
        validate_chain(raw_chain[raw_chain["type"] == "C"])


def test_bars_rules(raw_bars):
    df = raw_bars.copy()
    df.loc[0, "close"] = np.nan
    df.loc[1, "low"] = -1.0
    df.loc[2, ["high", "low"]] = [1.0, 2.0]
    df = __import__("pandas").concat([df, df.iloc[[10]]], ignore_index=True)
    clean, rep = validate_bars(df)
    assert rep.rows_out == 27
    assert clean["ts"].is_monotonic_increasing and clean["ts"].is_unique
    assert "27 kept" in str(rep)


def test_stale_chain_is_rejected(raw_chain):
    # A holiday snapshot: Yahoo still serves the previous session's quotes.
    stale = raw_chain.copy()
    stale["last_trade_ts"] = pd.Timestamp("2026-12-11 20:59", tz="UTC")
    with pytest.raises(ValidationError, match="stale chain"):
        validate_chain(stale)
