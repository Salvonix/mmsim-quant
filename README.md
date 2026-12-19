# mmsim

A C++ options market-making simulator. A limit order book matches orders from a simulated market; a market maker quotes options around fair values and Greeks from [optlib](https://github.com/Salvonix/optlib-quant), delta-hedges its inventory, and a backtester splits the P&L into spread earned, hedging cost and volatility P&L. Market data comes from real SPY bars and option chains collected from Yahoo Finance, or from synthetic paths.

> Status: work in progress. The data layer, order book, simulator and a fixed-spread market maker work, and the option is priced with optlib. Delta hedging and P&L attribution are next.

## Architecture

| Layer | Language | Role | Uses optlib |
|---|---|---|---|
| Data | Python | Collect, validate and store SPY bars and option chains; replay them in time order | no |
| Simulation core | C++ | Event loop, price paths, order flow, limit order book and matching | yes, to price the option's fair value |
| Strategy | C++ | Quoter (bid/ask around fair value) and risk manager (Greeks, delta hedge) | yes, C++ library via CMake |
| Analysis | Python | Backtests through pybind11, P&L attribution, notebooks | yes, Python package |
| UI | React | Replays the event log written by a backtest | no |

The simulator reads market data through one interface with two implementations, real (Yahoo replay) and synthetic, so a run switches between them by configuration. Only analytic Black-Scholes is called inside the simulation loop; Monte Carlo, trees and finite differences stay offline.

## Roadmap

0. **Done.** Data collector for SPY bars and option-chain snapshots, scheduled collection, replay in time order
1. **Done.** Limit order book: price-time priority, add / cancel / modify / match, randomized reference tests (latency benchmarks still to do)
2. **Done.** Simulator with simulated order flow, and a fixed-spread market maker
3. **In progress.** Fair value priced by optlib from the SPY price (done); Greeks-aware quoting and delta hedging (next)
4. Backtester and P&L attribution, with notebooks and design notes
5. Replay UI

## Build and test

Requires a C++23 compiler (MSVC 19.40+ / Visual Studio 2022 17.10+, GCC 13+, or Clang 17+), CMake 3.21 or newer, and Python 3.11 or newer.

### C++

```
cmake -S . -B build -DMMSIM_BUILD_TESTS=ON -DMMSIM_WITH_OPTLIB=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

| Option | Default | What it does |
|---|---|---|
| `MMSIM_BUILD_TESTS` | OFF | Builds `mmsim_tests` (fetches doctest) |
| `MMSIM_WITH_OPTLIB` | OFF | Fetches [optlib](https://github.com/Salvonix/optlib-quant) v0.1.1 and enables option pricing with it |

On Linux or macOS with a single-config generator, drop `-C Release` and `--config Release` and pass `-DCMAKE_BUILD_TYPE=Release` instead. The first configure needs network access to fetch doctest and optlib.

### Run a backtest

`mmsim_backtest [seed] [mode]` simulates one 6h30 session: simulated traders send orders around a fair value, and the market maker quotes around the same fair value.

| Command | Fair value |
|---|---|
| `mmsim_backtest` | Random walk of the option price, seed 1 |
| `mmsim_backtest 7` | Random walk, seed 7 (fair value and simulated traders) |
| `mmsim_backtest 7 constant` | Never moves: no price risk, so the P&L is all spread |
| `mmsim_backtest 7 optlib` | SPY follows a random path and optlib prices the option from it (needs `-DMMSIM_WITH_OPTLIB=ON`) |

The executable is in `build/Release/` with Visual Studio, `build/` otherwise. The same choice in code is `BacktestConfig::fair_source` (`RandomWalk`, `Constant`, `Optlib`).

### Python

```
pip install -e ".[dev]"
pytest -q
```

Collect SPY bars and the option chain from Yahoo Finance (stored under `data/`):

```
python -m mmsim.collector --root data
```

See what has been collected, per day:

```
python -m mmsim.data.source --root data
```

Replay it in time order (each event is timestamped when it became known, so there is no look-ahead):

```python
from mmsim.data.source import ReplaySource, MarketState

state = MarketState()
for event in ReplaySource("SPY", start="2026-12-21", end="2026-12-22", root="data"):
    state.apply(event)
    print(event.ts, state.spot)
```

Cut a real day down to small test fixtures, which turns on the tests that use real data:

```
python -m mmsim.data.fixtures --root data
```

### Scheduled collection

`.github/workflows/collect.yml` runs the collector on weekdays during US market hours: the chain every hour, plus the day's bars after the close. It commits the clean files to the `data` branch, so `main` stays code-only. Run it by hand from Actions → Collect market data → Run workflow.

## Layout

```
data/                 collected data (raw and clean); only small samples are committed
cpp/include/mmsim/    public headers
cpp/src/              implementations
cpp/tests/            C++ unit tests (run through ctest)
cpp/apps/             mmsim_backtest
bindings/             pybind11 module
python/mmsim/         Python layer
  collector/          Yahoo Finance collector and its schedule (python -m mmsim.collector)
  data/               schema, loader, replay source, fixture tool
tests/                pytest suite and small offline fixtures
notebooks/            experiments, outputs committed
docs/                 design notes
```

Tests never touch the network; they run on small Yahoo-shaped frames built in `tests/conftest.py`, and on real Yahoo samples in `tests/fixtures/` once they are added.