import pandas as pd
import pytest

from mmsim.collector.schedule import main, plan


def ny(text):
    return pd.Timestamp(text, tz="America/New_York")


@pytest.mark.parametrize("when, expected", [
    (ny("2026-12-14 09:05"), []),                       # Monday, before the open
    (ny("2026-12-14 09:30"), ["chain"]),                # the open
    (ny("2026-12-14 12:05"), ["chain"]),
    (ny("2026-12-14 16:05"), ["bars", "chain"]),        # after the close: also the day's bars
    (ny("2026-12-14 16:31"), ["bars", "chain"]),        # late run after the close: still collects
    (ny("2026-12-14 17:01"), []),
    (ny("2026-12-19 12:05"), []),                       # Saturday
    (ny("2026-12-20 12:05"), []),                       # Sunday
])
def test_plan(when, expected):
    assert plan(when) == expected


@pytest.mark.parametrize("utc, expected", [
    ("2026-12-14 14:05", []),                  # winter (EST, UTC-5): 09:05 NY, before the open
    ("2026-12-14 15:05", ["chain"]),           # winter: 10:05 NY
    ("2026-07-13 14:05", ["chain"]),           # summer (EDT, UTC-4): 10:05 NY
    ("2026-07-13 20:05", ["bars", "chain"]),   # summer: 16:05 NY
    ("2026-12-14 21:05", ["bars", "chain"]),   # winter: 16:05 NY
    ("2026-07-13 21:05", []),                  # summer: 17:05 NY
])
def test_cron_hours_in_both_seasons(utc, expected):
    assert plan(pd.Timestamp(utc, tz="UTC")) == expected


def test_naive_time_is_utc():
    assert plan(pd.Timestamp("2026-07-13 14:05")) == ["chain"]


def test_main_writes_github_output(tmp_path, monkeypatch, capsys):
    out = tmp_path / "out.txt"
    monkeypatch.setenv("GITHUB_OUTPUT", str(out))
    monkeypatch.setattr("mmsim.collector.schedule.plan", lambda: ["chain"])
    assert main() == 0
    assert out.read_text() == "what=chain\n"
    assert capsys.readouterr().out == "what=chain\n"