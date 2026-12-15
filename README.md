# mmsim

A C++ options market-making simulator. A limit order book matches orders from a simulated market; a market maker quotes options around fair values and Greeks from [optlib](https://github.com/Salvonix/optlib-quant), delta-hedges its inventory, and a backtester splits the P&L into spread earned, hedging cost and volatility P&L. Market data comes from real SPY bars and option chains collected from Yahoo Finance, or from synthetic paths.

> Status: early scaffold. The phases below are the plan, not finished features.

## Architecture

| Layer | Language | Role | Uses optlib |
|---|---|---|---|
| Data | Python | Collect, validate and store SPY bars and option chains; load them for the simulator | no |
| Simulation core | C++ | Event loop, price paths, order flow, limit order book and matching | no |
| Strategy | C++ | Quoter (bid/ask around fair value) and risk manager (Greeks, delta hedge) | yes, C++ library via CMake |
| Analysis | Python | Backtests through pybind11, P&L attribution, notebooks | yes, Python package |
| UI | React | Replays the event log written by a backtest | no |

The simulator reads market data through one interface with two implementations, real (Yahoo replay) and synthetic, so a run switches between them by configuration. Only analytic Black-Scholes is called inside the simulation loop; Monte Carlo, trees and finite differences stay offline.

## Roadmap

0. Data collector: SPY bar and option-chain snapshots (collector done; scheduling next)---(DONE)
1. Limit order book: price-time priority, add / cancel / modify / match, tests and latency benchmarks
2. Simulator and a fixed-spread quoter
3. Greeks-aware quoting and delta hedging with optlib
4. Backtester and P&L attribution, with notebooks and design notes
5. Replay UI

## Build and test

Requires a C++ compiler, CMake 3.21 or newer, and Python 3.11 or newer.

Building C++ part:
```
cmake -S . -B build -DMMSIM_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On Linux or macOS with a single-config generator, drop `-C Release` and `--config Release` (or pass `-DCMAKE_BUILD_TYPE=Release`). The test build fetches doctest with CMake FetchContent, so it needs network access the first time it is configured.

Linking optlib is off until optlib exports a CMake target; turn it on with `-DMMSIM_WITH_OPTLIB=ON`.

Python package:

```
pip install -e ".[dev]"
pytest -q
```

Run python tests:

```
pytest -q
```

Run python collector:

```
python -m mmsim.collector --root data
```

Look what have been collected:

```
python -c "from mmsim.data.loader import load_chain, load_bars; c = load_chain(root='data'); print(c.head()); print(len(c), 'quotes'); print(load_bars(root='data').tail())"
```


## Layout

```
data/                 collected data (raw and clean); only small samples are committed
cpp/include/mmsim/    public headers
cpp/src/              implementations
cpp/tests/            C++ unit tests (run through ctest)
bindings/             pybind11 module
python/mmsim/         Python layer
  collector/          Yahoo Finance collector: fetch, validate, store (python -m mmsim.collector)
  data/               schema and loader for collected data
tests/                pytest suite and small offline fixtures
notebooks/            experiments, outputs committed
docs/                 design notes
```

Tests never touch the network; they run on small Yahoo-shaped frames built in `tests/conftest.py`.
