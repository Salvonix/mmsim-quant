import pandas as pd
import pytest

from mmsim.collector import storage
from mmsim.collector.validate import validate_bars, validate_chain
from mmsim.data.source import BarEvent, ChainEvent, MarketState, ReplaySource, main


def store_chain(root, chain, ts):
    """Store ``chain`` as a clean snapshot taken at ``ts``."""
    ts = pd.Timestamp(ts)
    chain = chain.copy()
    chain["snapshot_ts"] = ts
    chain["last_trade_ts"] = ts - pd.Timedelta(minutes=1)   # traded that day, like a real snapshot
    clean, _ = validate_chain(chain)
    storage.write_parquet(clean, storage.snapshot_path(root, "SPY", "chain", ts, "clean"))


@pytest.fixture
def store(tmp_path, raw_bars, raw_chain):
    """30 bars from 14:30 to 14:59 UTC, and chains at 14:40:30, 14:45:00 and 14:50:59."""
    clean, _ = validate_bars(raw_bars)
    storage.write_parquet(clean, storage.snapshot_path(tmp_path, "SPY", "bars",
                                                       pd.Timestamp("2026-12-14 15:00", tz="UTC"), "clean"))
    for t in ("14:40:30", "14:45:00", "14:50:59"):
        store_chain(tmp_path, raw_chain, pd.Timestamp(f"2026-12-14 {t}", tz="UTC"))
    return tmp_path


def test_events_come_in_time_order(store):
    events = list(ReplaySource(root=store))
    assert sum(isinstance(e, BarEvent) for e in events) == 30
    assert sum(isinstance(e, ChainEvent) for e in events) == 3
    times = [e.ts for e in events]
    assert times == sorted(times)


def test_bar_is_known_only_when_it_closes(store):
    first = next(iter(ReplaySource(root=store, kinds=("bars",))))
    assert first.bar_start == pd.Timestamp("2026-12-14 14:30", tz="UTC")
    assert first.ts == pd.Timestamp("2026-12-14 14:31", tz="UTC")


def test_chain_follows_the_bar_of_the_same_minute(store):
    events = list(ReplaySource(root=store))
    i = next(k for k, e in enumerate(events) if isinstance(e, ChainEvent)
             and e.ts == pd.Timestamp("2026-12-14 14:45", tz="UTC"))
    # The bar that started 14:44 closes at 14:45:00, the same instant: the bar comes first.
    assert isinstance(events[i - 1], BarEvent)
    assert events[i - 1].ts == events[i].ts
    # And the chain at 14:50:59 comes after the 14:50 close and before the 14:51 close.
    j = next(k for k, e in enumerate(events) if isinstance(e, ChainEvent)
             and e.ts.minute == 50)
    assert events[j - 1].ts == pd.Timestamp("2026-12-14 14:50", tz="UTC")
    assert events[j + 1].ts == pd.Timestamp("2026-12-14 14:51", tz="UTC")


def test_start_and_end_use_exact_times(store):
    src = ReplaySource(root=store, start="2026-12-14 14:40:31", end="2026-12-14 14:50:30")
    events = list(src)
    chains = [e.ts for e in events if isinstance(e, ChainEvent)]
    assert chains == [pd.Timestamp("2026-12-14 14:45", tz="UTC")]   # 14:40:30 and 14:50:59 excluded
    bars = [e.ts for e in events if isinstance(e, BarEvent)]
    assert bars[0] == pd.Timestamp("2026-12-14 14:41", tz="UTC")
    assert bars[-1] == pd.Timestamp("2026-12-14 14:50", tz="UTC")


def test_replay_covers_several_days_in_order(store, raw_chain):
    store_chain(store, raw_chain, pd.Timestamp("2026-12-15 15:00", tz="UTC"))
    events = list(ReplaySource(root=store))
    assert events[-1].ts == pd.Timestamp("2026-12-15 15:00", tz="UTC")
    assert len(list(ReplaySource(root=store, end="2026-12-14 23:59"))) == 33


def test_empty_store_replays_nothing(tmp_path):
    assert list(ReplaySource(root=tmp_path)) == []


def test_unknown_kind_is_rejected(tmp_path):
    with pytest.raises(ValueError):
        ReplaySource(root=tmp_path, kinds=("trades",))


def test_market_state_tracks_latest_spot_and_chain(store, raw_chain):
    state = MarketState()
    assert state.spot is None and state.quote("anything") is None
    contract = raw_chain["contract"].iloc[0]
    for e in ReplaySource(root=store, end="2026-12-14 14:46"):
        state.apply(e)
    assert state.now == pd.Timestamp("2026-12-14 14:46", tz="UTC")
    assert state.spot == pytest.approx(600 + 15 * 0.05)      # bar that started 14:45
    assert state.chain_ts == pd.Timestamp("2026-12-14 14:45", tz="UTC")
    assert state.quote(contract)["bid"] == pytest.approx(2.0)
    assert state.quote("NOT_A_CONTRACT") is None


def test_market_state_rejects_events_out_of_order(store):
    events = list(ReplaySource(root=store))
    state = MarketState()
    state.apply(events[5])
    with pytest.raises(ValueError):
        state.apply(events[0])


def test_summary_and_cli(store, capsys):
    summary = ReplaySource(root=store).summary()
    assert summary.loc["2026-12-14", "bars"] == 30
    assert summary.loc["2026-12-14", "chains"] == 3
    assert main(["--root", str(store)]) == 0
    assert "2026-12-14" in capsys.readouterr().out


def test_cli_reports_empty_store(tmp_path, capsys):
    assert main(["--root", str(tmp_path)]) == 1
    assert "no clean SPY data" in capsys.readouterr().out


def test_start_inside_a_snapshot_minute_keeps_that_snapshot(store):
    # The 14:50:59 snapshot is stored as ..._1450.parquet; a start of 14:50:30 must still find it.
    chains = [e.ts for e in ReplaySource(root=store, start="2026-12-14 14:50:30", kinds=("chain",))]
    assert chains == [pd.Timestamp("2026-12-14 14:50:59", tz="UTC")]