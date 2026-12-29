import pandas as pd
import pytest

from mmsim.collector.schedule import main, market_open, plan


def ny(text):
    return pd.Timestamp(text, tz="America/New_York")


@pytest.mark.parametrize("when, expected", [
    (ny("2026-12-14 09:05"), ["bars"]),                 # Monday, before the open
    (ny("2026-12-14 09:30"), ["bars", "chain"]),        # the open
    (ny("2026-12-14 12:05"), ["bars", "chain"]),
    (ny("2026-12-14 16:10"), ["bars", "chain"]),        # options still trade until 16:15
    (ny("2026-12-14 16:20"), ["bars"]),
    (ny("2026-12-19 12:05"), ["bars"]),                 # Saturday
    (ny("2026-12-25 12:05"), ["bars"]),                 # Christmas: no chain
    (ny("2026-12-24 12:55"), ["bars", "chain"]),        # early close at 13:00
    (ny("2026-12-24 13:20"), ["bars"]),
])
def test_plan(when, expected):
    assert plan(when) == expected


@pytest.mark.parametrize("utc, is_open", [
    ("2026-12-14 14:05", False),   # winter (EST, UTC-5): 09:05 New York
    ("2026-12-14 15:05", True),    # winter: 10:05
    ("2026-07-13 14:05", True),    # summer (EDT, UTC-4): 10:05
    ("2026-07-13 20:05", True),    # summer: 16:05, within the grace period
    ("2026-07-13 20:20", False),   # summer: 16:20
    ("2026-12-14 21:10", True),    # winter: 16:10
])
def test_session_in_both_seasons(utc, is_open):
    assert market_open(pd.Timestamp(utc, tz="UTC")) is is_open


def test_naive_time_is_utc():
    assert plan(pd.Timestamp("2026-07-13 14:05")) == ["bars", "chain"]


def test_main_writes_github_output(tmp_path, monkeypatch, capsys):
    out = tmp_path / "out.txt"
    monkeypatch.setenv("GITHUB_OUTPUT", str(out))
    monkeypatch.setattr("mmsim.collector.schedule.plan", lambda: ["bars", "chain"])
    assert main() == 0
    assert out.read_text() == "what=bars,chain\n"
    assert capsys.readouterr().out == "what=bars,chain\n"
