import pandas as pd

from mmsim.collector import __main__ as cli
from mmsim.collector import fetch
from mmsim.data.loader import load_bars, load_chain


def test_cli_stores_raw_and_clean(tmp_path, monkeypatch, raw_bars, raw_chain, capsys):
    monkeypatch.setattr(fetch, "fetch_bars", lambda symbol, interval, period: raw_bars)
    monkeypatch.setattr(fetch, "fetch_chain", lambda symbol, max_days, now: raw_chain)
    assert cli.main(["--root", str(tmp_path)]) == 0
    assert len(list((tmp_path / "raw").rglob("*.parquet"))) == 2
    assert len(load_bars(root=tmp_path)) == 30
    assert len(load_chain(root=tmp_path)) == 240
    assert "chain: 240 rows in, 240 kept" in capsys.readouterr().out


def test_cli_keeps_raw_when_validation_fails(tmp_path, monkeypatch, raw_chain):
    monkeypatch.setattr(fetch, "fetch_chain", lambda symbol, max_days, now: raw_chain.head(10))
    assert cli.main(["--what", "chain", "--root", str(tmp_path)]) == 1
    assert len(list((tmp_path / "raw").rglob("*.parquet"))) == 1
    assert not (tmp_path / "clean").exists()


def test_cli_rejects_unknown_kind(tmp_path):
    import pytest
    with pytest.raises(SystemExit):
        cli.main(["--what", "ticks", "--root", str(tmp_path)])
