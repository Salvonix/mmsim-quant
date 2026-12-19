from pathlib import Path

import pandas as pd
import pytest

from mmsim.collector import storage
from mmsim.collector.validate import validate_bars, validate_chain
from mmsim.data.fixtures import main, make_fixtures, trim_chain
from mmsim.data.schema import BAR_COLUMNS, CHAIN_COLUMNS

from conftest import SNAP, SPOT

REAL = Path(__file__).parent / "fixtures"


def test_trim_chain_keeps_nearest_expiries_and_strikes(raw_chain):
    out = trim_chain(raw_chain, expiries=1, strikes_each_side=3)
    assert list(out.columns) == CHAIN_COLUMNS
    assert out["expiry"].nunique() == 1
    assert out["expiry"].iloc[0] == raw_chain["expiry"].min()
    for _, g in out.groupby("type"):
        assert sorted(g["strike"]) == [SPOT - 2, SPOT - 1, SPOT, SPOT + 1, SPOT + 2, SPOT + 3]


def test_make_fixtures_from_a_store(tmp_path, raw_bars, raw_chain, capsys):
    bars, _ = validate_bars(raw_bars)
    chain, _ = validate_chain(raw_chain)
    storage.write_parquet(bars, storage.snapshot_path(tmp_path / "data", "SPY", "bars", SNAP, "clean"))
    storage.write_parquet(chain, storage.snapshot_path(tmp_path / "data", "SPY", "chain", SNAP, "clean"))

    bars_path, chain_path = make_fixtures(root=tmp_path / "data", out=tmp_path / "fx", bars=10)
    assert len(pd.read_parquet(bars_path)) == 10
    assert len(pd.read_parquet(chain_path)) == 2 * 2 * 20      # 2 expiries x C/P x 20 strikes

    assert main(["--root", str(tmp_path / "data"), "--out", str(tmp_path / "fx2")]) == 0
    assert "SPY_chain_sample.parquet" in capsys.readouterr().out


def test_make_fixtures_without_data_fails(tmp_path):
    with pytest.raises(FileNotFoundError):
        make_fixtures(root=tmp_path, out=tmp_path / "fx")


# --- Real Yahoo samples (made with `python -m mmsim.data.fixtures`); skipped until committed.

real_bars = REAL / "SPY_bars_sample.parquet"
real_chain = REAL / "SPY_chain_sample.parquet"
needs_real = pytest.mark.skipif(not (real_bars.exists() and real_chain.exists()),
                                reason="no real samples in tests/fixtures yet")


@needs_real
def test_real_samples_match_the_schema_and_pass_validation():
    bars = pd.read_parquet(real_bars)
    chain = pd.read_parquet(real_chain)
    assert list(bars.columns) == BAR_COLUMNS
    assert list(chain.columns) == CHAIN_COLUMNS
    clean_bars, _ = validate_bars(bars)
    clean_chain, _ = validate_chain(chain, min_rows=1)
    assert len(clean_bars) == len(bars)
    assert len(clean_chain) == len(chain)


@needs_real
def test_real_samples_are_sane():
    chain = pd.read_parquet(real_chain)
    assert (chain["ask"] >= chain["bid"]).all()
    assert chain["T"].between(0, 1).all()
    assert set(chain["type"]) <= {"C", "P", "call", "put"}
    assert chain["snapshot_ts"].nunique() == 1