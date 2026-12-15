import pandas as pd
import pytest

from mmsim.collector import storage
from mmsim.data.loader import list_chain_snapshots, load_bars, load_chain
from mmsim.data.schema import CHAIN_COLUMNS


def test_snapshot_path_layout(tmp_path):
    ts = pd.Timestamp("2026-12-14 10:00", tz="America/New_York")
    p = storage.snapshot_path(tmp_path, "spy", "chain", ts, "clean")
    assert p == tmp_path / "clean" / "2026-12-14" / "SPY_chain_1500.parquet"
    with pytest.raises(ValueError):
        storage.snapshot_path(tmp_path, "SPY", "ticks", ts)


def test_write_is_atomic_and_leaves_no_temp_files(tmp_path, raw_bars):
    path = storage.write_parquet(raw_bars, tmp_path / "a" / "x.parquet")
    assert [p.name for p in path.parent.iterdir()] == ["x.parquet"]
    pd.testing.assert_frame_equal(pd.read_parquet(path), raw_bars)


def test_load_chain_picks_snapshot_by_day_and_time(tmp_path, raw_chain):
    for day, hhmm, spot in [("2026-12-14", "1500", 600.0), ("2026-12-14", "1800", 601.0),
                            ("2026-12-15", "1500", 602.0)]:
        df = raw_chain.assign(spot=spot)
        ts = pd.Timestamp(f"{day} {hhmm[:2]}:{hhmm[2:]}", tz="UTC")
        storage.write_parquet(df, storage.snapshot_path(tmp_path, "SPY", "chain", ts, "clean"))

    assert len(list_chain_snapshots(root=tmp_path)) == 3
    assert load_chain(root=tmp_path)["spot"].iloc[0] == 602.0                       # latest day
    assert load_chain(day="2026-12-14", root=tmp_path)["spot"].iloc[0] == 601.0     # day's last
    assert load_chain(day="2026-12-14", time="1700", root=tmp_path)["spot"].iloc[0] == 600.0
    assert list(load_chain(root=tmp_path).columns) == CHAIN_COLUMNS
    with pytest.raises(FileNotFoundError):
        load_chain(day="2026-12-14", time="1400", root=tmp_path)
    with pytest.raises(FileNotFoundError):
        load_chain(day="2026-12-20", root=tmp_path)


def test_load_bars_merges_overlapping_downloads(tmp_path, raw_bars):
    first, second = raw_bars.iloc[:20], raw_bars.iloc[10:].assign(volume=2000)
    storage.write_parquet(first, storage.snapshot_path(tmp_path, "SPY", "bars", first["ts"].iloc[-1], "clean"))
    storage.write_parquet(second, storage.snapshot_path(tmp_path, "SPY", "bars", second["ts"].iloc[-1], "clean"))
    bars = load_bars(root=tmp_path)
    assert len(bars) == 30 and bars["ts"].is_unique
    assert (bars["volume"].iloc[10:] == 2000).all()        # later download wins on overlap
    window = load_bars(start="2026-12-14 14:35", end="2026-12-14 14:39", root=tmp_path)
    assert len(window) == 5


def test_load_bars_empty_store(tmp_path):
    assert load_bars(root=tmp_path).empty
