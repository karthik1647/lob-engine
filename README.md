# High-Performance Limit Order Book & Matching Engine

A deterministic, ultra-low latency **Limit Order Book (LOB)** and **event-driven backtesting engine** implemented in modern C++17. Built to match the price-time priority constraints used in live trading systems at exchanges and proprietary trading firms.

---

## Architecture

The core insight of this engine is a **three-layer hybrid data structure** that decouples each operation's cost:

```
┌──────────────────────────────────────────────────────────────────┐
│                      OrderBook                                   │
│                                                                  │
│  std::map<price, PriceLevel, std::greater>   ← O(log M) lookup  │
│  ┌────────────────────────────────────────┐                      │
│  │  BID 99.50  [Order A] ↔ [Order B] ↔ … │  ← O(1) FIFO queue  │
│  │  BID 99.00  [Order C]                  │                      │
│  │  ASK 100.00 [Order D] ↔ [Order E]      │                      │
│  │  ASK 100.50 [Order F]                  │                      │
│  └────────────────────────────────────────┘                      │
│                                                                  │
│  std::unordered_map<OrderID, Order*>         ← O(1) cancel/mod  │
└──────────────────────────────────────────────────────────────────┘
```

| Operation         | Complexity | Data Structure Used                      |
|-------------------|------------|------------------------------------------|
| Insert order      | O(log M)*  | `std::map` price lookup + linked list append |
| Cancel order      | O(1)       | Hash map → direct pointer unlink         |
| Best bid/ask      | O(1)       | `map::begin()`                           |
| Match (fill)      | O(F)       | Iterate front of linked list, F = fills  |
| Depth snapshot    | O(K)       | Iterate top-K price levels               |

*M = distinct price levels (typically O(1) amortised in practice since M << N)*

---

## Key Components

### `ObjectPool<T>` — Custom Memory Allocator
Pre-allocates a contiguous slab of `Order` nodes at startup. `acquire()` and `release()` are O(1) pointer operations that never touch the OS allocator during live trading simulation, eliminating `malloc()` latency spikes on every order event.

```cpp
ObjectPool<Order> pool(1'000'000);  // pre-allocate 1M order slots
Order* o = pool.acquire();          // O(1), no syscall
pool.release(o);                    // O(1), returned to free list
```

### `PriceLevel` — Intrusive Doubly-Linked List
Each price point maintains orders in FIFO (time-priority) order. Removal of an arbitrary order is O(1) because the hash map stores a raw pointer directly into the list node — no search required.

```cpp
// O(1) unlink — the key advantage over a sorted vector or deque
void PriceLevel::remove(Order* o) noexcept {
    if (o->prev) o->prev->next = o->next;
    else         head_          = o->next;
    // ...
}
```

### `OrderBook` — Matching Engine
Implements standard **price-time priority**:
1. **Price priority** — best bid (highest) and best ask (lowest) match first.
2. **Time priority** — within a price level, earlier orders fill first (FIFO via linked list head).

### `Backtester` — Event-Driven Simulation
Single-threaded, deterministic replay loop:
- Streams historical tick data (CSV or in-memory vector)
- Calls a user-defined `StrategyFn` on each tick
- Feeds resulting order requests into the live LOB
- Tracks fills, computes PnL, slippage, max drawdown, and annualised Sharpe ratio

---

## Build

**Requirements:** C++17 compiler, CMake ≥ 3.16

```bash
git clone https://github.com/YOUR_USERNAME/lob-engine.git
cd lob-engine

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

**Run the demo:**
```bash
python3 generate_ticks.py   # generates data/ticks.csv
./build/lob_demo
```

**Run unit tests:**
```bash
./build/lob_tests
# or via CTest:
cd build && ctest --output-on-failure
```

**Debug build with AddressSanitizer:**
```bash
cmake -S . -B build_debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build_debug
./build_debug/lob_tests
```

---

## Demo Output

```
── Demo 1: Order insertion & matching ──

┌─────────────────────────────┐
│        ORDER  BOOK          │
├─────────────┬───────────────┤
│    Price    │      Qty      │
├─────────────┼───────────────┤
│ ASK  101.00 │            75 │
│ ASK  100.50 │           200 │
│ ASK  100.00 │           100 │
├─────────────┼───────────────┤
│ BID   99.50 │           350 │
│ BID   99.00 │           100 │
│ BID   98.50 │            50 │
└─────────────┴───────────────┘
  Mid: 99.7500  Spread: 0.5000

  Submitting aggressive BUY @ 100.00 qty=150 ...
  [TRADE] id=1 price=100.00 qty=100
```

```
── Backtest Results (2000 ticks, market-maker strategy) ──

  Total Trades   : 1833
  Total Qty      : 18330
  Realized PnL   : 305741.20
  Total Slippage : 5.72
  Max Drawdown   : 1.93
  Sharpe Ratio   : 3.37
```

---

## Writing Your Own Strategy

Implement the `StrategyFn` signature:

```cpp
using StrategyFn = std::function<
    std::vector<OrderRequest>(const TickEvent&, const OrderBook&)>;
```

Example — simple mean-reversion strategy:
```cpp
auto mean_reversion = [](const TickEvent& tick, const OrderBook& book) {
    std::vector<OrderRequest> orders;
    auto mid = book.mid_price();
    if (!mid) return orders;

    // If current ask is well above historical mean, sell.
    if (tick.ask_price > *mid * 1.001)
        orders.push_back({ Side::SELL, tick.ask_price, 10 });

    // If current bid is well below historical mean, buy.
    if (tick.bid_price < *mid * 0.999)
        orders.push_back({ Side::BUY, tick.bid_price, 10 });

    return orders;
};

Backtester bt(mean_reversion);
auto metrics = bt.run_from_csv("data/ticks.csv");
metrics.print();
```

---

## Free Tick Data Sources

| Source | Format | Notes |
|--------|--------|-------|
| [Lobster](https://lobsterdata.com/) | CSV | NASDAQ Level-2, academic access |
| [Deribit](https://docs.deribit.com/) | JSON/WebSocket | Crypto options, real-time & historical |
| [Binance Public Data](https://data.binance.vision/) | CSV | Spot/futures tick data, free bulk download |
| [Alpaca Markets](https://alpaca.markets/data) | REST/WebSocket | US equities, free tier |

Adapt `Backtester::parse_tick()` to match whichever format you use.

---

## Project Structure

```
lob-engine/
├── include/
│   ├── Order.hpp          # Order POD struct, Trade record, enums
│   ├── ObjectPool.hpp     # Custom slab allocator (O(1) acquire/release)
│   ├── PriceLevel.hpp     # Intrusive doubly-linked list at each price
│   ├── OrderBook.hpp      # Core matching engine — hybrid data structure
│   └── Backtester.hpp     # Event-driven simulation loop + metrics
├── src/
│   └── main.cpp           # Demo: order operations + backtest runs
├── tests/
│   └── test_orderbook.cpp # 10 unit tests (no external dependencies)
├── data/                  # Generated tick CSV (gitignored)
├── generate_ticks.py      # Synthetic tick data generator (GBM)
└── CMakeLists.txt
```

---

## Potential Extensions

- **Lock-free SPSC queue** — feed orders from a network thread to the matching thread without mutex contention
- **Binary market data feed** — replace CSV with ITCH/OUCH or FIX protocol parser for realistic latency profiling
- **Valgrind Cachegrind** — profile `lob_demo` to visualise cache-miss hot spots on the matching path
- **Order modifications** — implement `modify_order()` with cancel-and-reinsert preserving time priority
- **Multi-instrument** — wrap `OrderBook` instances in a `MatchingEngine` router keyed by instrument ID

---

## License

MIT
