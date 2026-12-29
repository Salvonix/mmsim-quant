# mmsim

A C++23 options market-making simulator. A limit order book matches orders from simulated traders; a market maker quotes a SPY option around a fair value priced by [optlib](https://github.com/Salvonix/optlib-quant) (my options pricing library), delta-hedges with SPY, leans against its inventory, estimates the market's implied volatility from quotes, and a backtester explains where every dollar of P&L came from. A Python layer collects real SPY bars and option chains from Yahoo Finance and replays them without look-ahead.

> Status: the simulator, strategy and analysis tools work end to end, from C++ and from Python (phases 0 to 4). Next: replaying recorded SPY data in the C++ simulator, and a replay UI.

## What it shows

Each result below comes from a program in this repository; the commands are further down.

- **Order book speed.** An add takes about 100 ns and a cancel about 75 ns, roughly flat from 100 to 100,000 resting orders. A full simulated trading day (about 117,000 market events) runs in 63 ms, about 1.9 million events per second.
- **Delta hedging works, and costs.** Hedging with SPY removes about 98% of the options' delta P&L. But the hedge's cost depends mostly on how often the market maker's position flips, not on the rebalancing band.
- **Adverse selection is invisible at the fill.** With half the aggressive traders knowing the price 10 seconds ahead, the spread earned stays the same, but the price then moves against the fills: the 10-second markout gets about 8 times worse.
- **One vol point is fatal; estimating it fixes it.** A market maker that prices at 14% vol when the market uses 15% quotes 26 ticks too low (the option's vega), gets filled on one side until it hits its limit, and trades 28 times all day instead of about 17,000. Estimating the market's vol from other traders' quotes (with optlib's implied-vol solver) brings it back to 15% and recovers about 91–93% of the profit of a market maker that knew the vol.
- **The P&L adds up.** Every session splits into spread earned, delta, gamma, theta, tick rounding, hedge moves and hedge cost, and the lines sum exactly to the total.

The charts below come from [`notebooks/mmsim_tour.ipynb`](notebooks/mmsim_tour.ipynb).

**One trading day**, hedged, with a market maker that starts at the wrong vol and estimates the right one: almost all the profit is spread; the options' and the hedge's price moves cancel out.

![One trading day](docs/figures/one_day.png)

**The first 20 minutes** of that day: the theo starts 26 ticks low, the market maker sells to its limit at once and stays stuck there for about 7 minutes, until its vol estimate is close enough to trade both sides again.

![The first 20 minutes](docs/figures/first_minutes.png)

**Finding the market's vol** from other traders' quotes, from four wrong starting points:

![Vol estimate converging to 15%](docs/figures/vol_convergence.png)

**Hedging is a trade-off** between the spread paid on SPY and the risk left (20 sessions per band):

![Hedge band: cost against risk](docs/figures/hedge_band.png)

**Adverse selection**: informed traders leave the spread earned unchanged, but the price then moves against the fills:

![Informed traders and markouts](docs/figures/informed.png)

## What is built

| Phase | Status | Contents |
|---|---|---|
| 0. Data | Done | Yahoo Finance collector for SPY bars and option chains, validation, Parquet storage, replay in time order without look-ahead, scheduled collection on GitHub Actions with an NYSE calendar and bars backfill |
| 1. Order book | Done | Price-time priority, add / cancel / reduce / modify / match, IOC, randomized differential tests against a reference book, latency benchmarks |
| 2. Simulator | Done | Simulated venue behind a `Venue` interface (a real broker can replace it), Poisson order flow, fair value models, a fixed-spread market maker, full-session backtest |
| 3. Strategy | Done | Fair value from optlib (Black-Scholes on a simulated SPY path), delta hedging, inventory skew, informed traders, a market maker vol different from the market's, vol estimation from quotes |
| 4. Analysis | Done | P&L attribution with markouts, an event log (CSV or pandas), sweep programs, pybind11 bindings (`mmsim.sim`), a notebook with charts |
| 5. Replay UI | To do | React app replaying a backtest's event log |

## Architecture

```
   Python                         C++ (mmsim library)
 ┌──────────────┐        ┌───────────────────────────────────────────────────┐
 │ collector    │        │  FairValueModel ── random walk / constant /       │
 │ (Yahoo)      │        │                    optlib (Black-Scholes on SPY)  │
 │ validate     │ Parquet│        │                                          │
 │ storage      │───────▶│  OrderFlowGenerator ──▶ SimVenue ──▶ OrderBook    │
 │ replay       │ (next) │  (simulated traders,     (Venue       (matching)  │
 └──────────────┘        │   some informed)          interface)              │
                         │                              │ fills, quotes      │
                         │                              ▼                    │
                         │  SimpleMarketMaker ◀── VolEstimator (optlib IV)   │
                         │        │                                          │
                         │        └──▶ DeltaHedger (SPY)                     │
                         │                                                   │
                         │  run_backtest ──▶ BacktestResult + PnlAttribution │
                         └───────────────────────────────────────────────────┘
```

- **Ports and adapters.** The strategy talks to a `Venue` interface. `SimVenue` is the simulated exchange; a broker adapter (for example moomoo's OpenAPI with paper trading) can implement the same interface later without touching the strategy.
- **optlib inside the loop.** Only analytic Black-Scholes and the implied-vol solver run per event; Monte Carlo, trees and finite differences stay offline.
- **Copies instead of peeking.** The market, the market maker's model and the informed traders' view of the future are separate copies of the same seeded model, so one never moves another forward.

## Build and test

Requires a C++23 compiler (MSVC 19.40+ / Visual Studio 2022 17.10+, GCC 13+ or Clang 17+), CMake 3.21 or newer, and Python 3.11 or newer.

### C++

```
cmake -S . -B build -DMMSIM_BUILD_TESTS=ON -DMMSIM_WITH_OPTLIB=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

| Option | Default | What it does |
|---|---|---|
| `MMSIM_BUILD_TESTS` | OFF | Builds `mmsim_tests` (fetches doctest) |
| `MMSIM_WITH_OPTLIB` | OFF | Fetches [optlib](https://github.com/Salvonix/optlib-quant) v0.1.1: option pricing, Greeks, hedging, vol estimation |
| `MMSIM_BUILD_BENCHMARKS` | OFF | Builds `mmsim_bench` (fetches Google Benchmark) |
| `MMSIM_BUILD_PYTHON` | OFF | Builds the Python module `mmsim._core` into `python/mmsim/` (fetches pybind11) |

With Visual Studio the programs are in `build/Release/`; with a single-config generator (Linux, macOS), drop `-C Release` and `--config Release`, pass `-DCMAKE_BUILD_TYPE=Release`, and find them in `build/`. The first configure needs network access to fetch doctest, optlib and Google Benchmark.

### Python

```
pip install -e ".[dev]"          # add ",collector" to collect from Yahoo Finance
pytest -q
```

## Commands

### `mmsim_backtest`: one simulated trading day

```
mmsim_backtest [seed] [mode] [options...]
```

The seed drives both the fair value path and the simulated traders: the same seed gives the same day.

| Mode | Fair value |
|---|---|
| `random` (default) | The option price itself does a random walk |
| `constant` | Never moves: no price risk, so the P&L is all spread |
| `optlib` | SPY follows a random path (15% vol) and optlib prices the call from it (needs `MMSIM_WITH_OPTLIB`) |

| Option | What it does | Needs |
|---|---|---|
| `hedge [band]` | Delta-hedge with SPY, rebalancing when the hedge is more than `band` shares off (default 100) | `optlib` |
| `skew X` | Move both quotes X ticks per contract held, against the position | any mode |
| `informed X` | Share X (0 to 1) of the aggressive traders know the fair value 10 s ahead | `random`, `optlib` |
| `mmvol X` | The market maker prices with vol X (the market uses 0.15) | `optlib` |
| `learnvol` | The market maker estimates the market's vol from other traders' quotes | `optlib` |
| `csv NAME [secs]` | Write the event log: `NAME_samples.csv` every *secs* seconds (default 5) and `NAME_fills.csv` | any mode |

Examples:

```
mmsim_backtest 1                                  # random walk, seed 1
mmsim_backtest 1 constant                         # pure spread capture
mmsim_backtest 1 optlib hedge 500                 # optlib pricing, hedged
mmsim_backtest 1 random informed 0.5              # adverse selection
mmsim_backtest 1 optlib hedge 500 mmvol 0.14      # wrong vol: the market maker freezes
mmsim_backtest 1 optlib hedge 500 mmvol 0.14 learnvol   # ...and recovers
mmsim_backtest 1 optlib hedge 500 skew 0.1 mmvol 0.14 informed 0.3 learnvol
```

The report shows the market (SPY, fair value, order counts), the market maker (fills, positions), the P&L (spread earned and inventory), the hedge, and with `optlib` a full attribution:

```
where the P&L came from (against the market's fair value)
  spread earned (edge)          +140223 $
  options: delta                 -64183 $
  options: gamma                    +72 $
  options: theta                    -10 $
  options: other                     -0 $
  options: tick rounding          -2474 $
  hedge: SPY moves               +50239 $
  hedge: spread paid              -9719 $
  total                         +114149 $
  ----
  direction left (delta+hedge)     -13944 $
  vol P&L (gamma+theta)             +63 $
  markout                        -82196 $   (fair value move 10 s after our fills; part of delta)
```

(seed 1, `optlib hedge 500 informed 0.5`). P&L is in ticks × contracts, which reads as dollars: 1 tick ($0.01) on 1 contract (100 shares) is $1.

### Sweeps: one setting, many sessions

Each sweep runs the same seeds for every row, so rows compare the same markets. The first argument is the number of sessions per row (more is slower and less noisy). All except the hedge sweep's `none` row need `MMSIM_WITH_OPTLIB`.

| Command | Question it answers |
|---|---|
| `mmsim_hedge_sweep [sessions] [bands...]` | How wide should the hedge band be? Cost against remaining risk |
| `mmsim_skew_sweep [sessions] [band] [skews...]` | How hard should the market maker lean against its inventory? |
| `mmsim_informed_sweep [sessions] [band]` | How much do informed traders cost, and does skew help against them? |
| `mmsim_vol_sweep [sessions]` | Can the market maker find the market's vol by itself, and how fast? |

Example, `mmsim_vol_sweep 20` (market at 15%, hedged; extract):

```
 start   estimate   end vol   vol sd     fills     edge $    total $
   15%      fixed    15.00%     0.00     17124     134030     121419
   14%      fixed    14.00%     0.00        28       -751      -3052
   14% learn 0.02    14.98%     0.20     19981      76238      64057
   14% learn 0.001   14.97%     0.13     17148     122530     112562
   17%      fixed    17.00%     0.00        16      -1583       1010
   17% learn 0.001   14.96%     0.12     17004     120366     110006
```

Fast estimation (weight 0.02) corrects quickly but makes the theo jumpy; slow estimation (0.0002) is steady but late. 0.001 is the default.

### Python: run sessions and get pandas tables

Build the module first (with the virtual environment active, so CMake uses the same Python):

```
cmake -S . -B build -DMMSIM_WITH_OPTLIB=ON -DMMSIM_BUILD_PYTHON=ON
cmake --build build --config Release
```

This writes `python/mmsim/_core.*` (a `.pyd` on Windows, `.so` elsewhere). Then:

```python
from mmsim import sim

r = sim.run(1, "optlib", hedge=500, mmvol=0.14, learnvol=True)   # same options as mmsim_backtest
r.summary()       # headline numbers
r.attribution     # where the P&L came from (pandas Series)
r.samples         # the state every 5 seconds (DataFrame indexed by minute)
r.fills           # every fill, with its edge in dollars

sim.run_many(range(1, 21), "optlib", hedge=500)   # one summary row per seed
```

A full session takes about 0.1 s. `notebooks/mmsim_tour.ipynb` runs every study above and saves the charts to `docs/figures/` (`pip install -e ".[notebooks]"`, then `jupyter lab`; about a minute to run).

### `mmsim_bench`: latency benchmarks

```
mmsim_bench --benchmark_repetitions=5 --benchmark_report_aggregates_only=true
mmsim_bench --benchmark_filter=BM_Add          # one benchmark
```

### Python: data

```
python -m mmsim.collector --root data          # collect SPY bars and the option chain now
python -m mmsim.data.source --root data        # what has been collected, per day
python -m mmsim.data.fixtures --root data      # cut a real day into small test fixtures
```

Replay in time order; each event is timestamped when it became known (a 1-minute bar only at its close), so there is no look-ahead:

```python
from mmsim.data.source import ReplaySource, MarketState

state = MarketState()
for event in ReplaySource("SPY", start="2026-12-21", end="2026-12-22", root="data"):
    state.apply(event)
    print(event.ts, state.spot)
```

`.github/workflows/collect.yml` collects automatically and commits the clean files to the `data` branch, so `main` stays code-only. GitHub often starts scheduled runs late or skips them, so every run is safe to repeat: the option chain is taken every 10 minutes while the New York session is open (the collector knows the NYSE holiday calendar and early closes), and the 1-minute bars are backfilled on every run, storing each complete session of the past 7 days that is missing. Each run's summary lists the sessions stored. Run it by hand from Actions → Collect market data → Run workflow.

## Performance

Measured with Google Benchmark (Release build, median of 5 runs) on Windows 10 with MSVC 19.52, on a AMD Ryzen 7 5800x 8-Core.

Order book, time per operation. The book holds 100 to 100,000 resting orders over 50 price levels a side.

| Operation | 100 orders | 10,000 | 100,000 |
|---|---|---|---|
| Add a passive order | 119 ns | 103 ns | 137 ns |
| Cancel a random order | 70 ns | 77 ns | 86 ns |
| Reduce quantity in place | | 21 ns | |
| Add + match, 1 execution | 222 ns | 231 ns | 281 ns |
| Realistic mix (50% add, 25% cancel, 15% aggressive, 10% reduce) | 333 ns | 339 ns | 332 ns |

An order sweeping several price levels (including adding those levels first): 224 ns for 1 level, 1.2 µs for 5, 4.5 µs for 20.

Whole simulated session (6h30, about 117,000 market events through the venue, the book and the market maker):

| Setup | Time | Events per second |
|---|---|---|
| Random-walk fair value | 63 ms | 1.9 M |
| optlib pricing + delta hedge | 76 ms | 1.5 M |
| Everything on (vol estimation, informed traders, skew) | 131 ms | 0.9 M |

Book size barely changes the cost: price levels are found in a `std::map` (50 levels) and orders in an `unordered_map`. Most of the time goes to memory allocation (a `std::list` node per order, a `std::map` node per new price level); a node pool and a flat price-level array are the next optimizations. A 100,000-order book no longer fits in the CPU caches, which is why that column is a little slower and less steady.

## Testing

- **C++:** about 105 doctest cases. They include a randomized differential test that runs 20 seeds × 5,000 operations against a simple reference book, P&L identities checked to one part in a billion, and statistical checks over many simulated sessions. Also run under AddressSanitizer and UBSan.
- **Python:** about 60 pytest cases, including the bindings (`tests/test_sim.py`). They never touch the network; they run on small Yahoo-shaped frames and, once added, real samples in `tests/fixtures/`.
- **CI:** GitHub Actions builds with optlib and the Python module, and runs the C++ and Python tests on Linux (GCC) and Windows (MSVC).

Random numbers come from the standard library, whose distributions are not identical between compilers, so the same seed gives slightly different paths on MSVC and GCC; tests check sizes and relationships, not exact values.

## Limitations

- The market is simulated: SPY follows a geometric Brownian motion at a constant 15% vol, and the option's "true" value is Black-Scholes at that vol. There are no vol smiles, jumps or vol changes yet.
- One option, one market maker, no exchange fees, no latency between the market maker and the venue.
- The simulated traders are simple: random passive and aggressive orders, plus informed traders who know the fair value a fixed time ahead.
- Recorded Yahoo data is collected and replayable in Python but not yet fed into the C++ simulator.
- The charts come from simulated sessions: they show how the strategies behave in this model, not on real markets.

## Layout

```
cpp/include/mmsim/    public headers
  core/               prices, ticks, timestamps, option contracts (OCC symbols, expiry)
  book/               limit order book
  venue/              Venue interface, messages, clocks
  sim/                SimVenue, order flow, fair value models, SPY paths, optlib fair value
  strategy/           market maker, delta hedger, vol estimator
  backtest/           session runner and P&L attribution
cpp/src/              implementations
cpp/apps/             mmsim_backtest and the four sweep programs
cpp/bench/            Google Benchmark latency benchmarks
cpp/tests/            C++ unit tests (run through ctest)
bindings/             pybind11 module mmsim._core
python/mmsim/
  sim.py              run sessions from Python, results as pandas tables
  collector/          Yahoo Finance collector and its schedule (python -m mmsim.collector)
  data/               schema, loader, replay source, fixture tool
tests/                pytest suite and small offline fixtures
notebooks/            mmsim_tour.ipynb: the studies, with charts (outputs committed)
docs/figures/         charts saved by the notebook, shown in this README
.github/workflows/    CI and the scheduled collector
data/                 collected data (raw and clean); kept out of main
```

## Related

- [optlib-quant](https://github.com/Salvonix/optlib-quant): the options pricing library used here (Black-Scholes, binomial trees, finite differences, Monte Carlo, implied vol, Greeks; C++ with Python bindings).
