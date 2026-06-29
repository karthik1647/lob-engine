/**
 * tests/test_orderbook.cpp
 * ─────────────────────────
 * Self-contained unit tests — no external test framework required.
 * Compile and run independently; exit code 0 = all pass.
 */

#include <iostream>
#include <cassert>
#include <vector>
#include "OrderBook.hpp"
#include "ObjectPool.hpp"

#define TEST(name) \
    void name(); \
    struct _Reg_##name { _Reg_##name() { tests.push_back({#name, name}); } } _reg_##name; \
    void name()

static std::vector<std::pair<std::string, void(*)()>> tests;
static int passed = 0, failed = 0;

void run_all() {
    for (auto& [name, fn] : tests) {
        try {
            fn();
            std::cout << "  [PASS] " << name << "\n";
            ++passed;
        } catch (const std::exception& e) {
            std::cout << "  [FAIL] " << name << " — " << e.what() << "\n";
            ++failed;
        } catch (...) {
            std::cout << "  [FAIL] " << name << " — unknown exception\n";
            ++failed;
        }
    }
}

// ─── Helper assert ─────────────────────────────────────────────────────────

void expect(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

// ─── Tests ─────────────────────────────────────────────────────────────────

TEST(pool_basic_acquire_release) {
    ObjectPool<Order> pool(10);
    expect(pool.available() == 10, "initial available != 10");

    Order* o = pool.acquire();
    expect(o != nullptr,        "acquire returned null");
    expect(pool.in_use() == 1,  "in_use should be 1 after acquire");

    pool.release(o);
    expect(pool.available() == 10, "available should be 10 after release");
    expect(pool.in_use() == 0,  "in_use should be 0 after release");
}

TEST(pool_exhaustion_returns_nullptr) {
    ObjectPool<Order> pool(2);
    pool.acquire();
    pool.acquire();
    Order* o = pool.acquire();
    expect(o == nullptr, "pool should return nullptr when exhausted");
}

TEST(book_no_match_resting_orders) {
    OrderBook book;
    std::vector<Trade> trades;
    book.set_trade_handler([&](const Trade& t) { trades.push_back(t); });

    book.add_order(Side::BUY,   99.0, 100);
    book.add_order(Side::SELL, 101.0, 100);

    expect(trades.empty(),               "no trades should occur (crossed spread)");
    expect(book.order_count() == 2,      "both orders should rest");
    expect(book.best_bid().value() == 99.0,  "best bid = 99");
    expect(book.best_ask().value() == 101.0, "best ask = 101");
}

TEST(book_aggressive_buy_triggers_match) {
    OrderBook book;
    std::vector<Trade> trades;
    book.set_trade_handler([&](const Trade& t) { trades.push_back(t); });

    book.add_order(Side::SELL, 100.0, 100);    // resting ask
    book.add_order(Side::BUY,  100.0, 100);    // aggressive buy

    expect(trades.size() == 1,              "exactly one trade");
    expect(trades[0].quantity == 100,       "full fill qty=100");
    expect(trades[0].price == 100.0,        "fill at ask price");
    expect(book.order_count() == 0,         "book should be empty after full fill");
}

TEST(book_partial_fill) {
    OrderBook book;
    std::vector<Trade> trades;
    book.set_trade_handler([&](const Trade& t) { trades.push_back(t); });

    book.add_order(Side::SELL, 100.0, 50);     // resting ask qty=50
    book.add_order(Side::BUY,  100.0, 150);    // aggressive buy qty=150

    expect(trades.size() == 1,              "one trade (partial)");
    expect(trades[0].quantity == 50,        "fill qty = 50 (resting side)");
    expect(book.order_count() == 1,         "partially filled buy still rests");
    expect(book.best_bid().value() == 100.0,"remainder rests at 100");
}

TEST(book_cancel_removes_order) {
    OrderBook book;
    uint64_t id = book.add_order(Side::BUY, 99.0, 100);
    expect(book.order_count() == 1, "one resting order");

    bool ok = book.cancel_order(id);
    expect(ok,                       "cancel should succeed");
    expect(book.order_count() == 0,  "book should be empty after cancel");
    expect(!book.best_bid().has_value(), "no best bid after cancel");
}

TEST(book_cancel_nonexistent_returns_false) {
    OrderBook book;
    bool ok = book.cancel_order(9999);
    expect(!ok, "cancel of non-existent order should return false");
}

TEST(book_time_priority_fifo) {
    OrderBook book;
    std::vector<Trade> trades;
    book.set_trade_handler([&](const Trade& t) { trades.push_back(t); });

    // Three resting asks at the same price — should fill in FIFO order.
    uint64_t id1 = book.add_order(Side::SELL, 100.0, 10);
    uint64_t id2 = book.add_order(Side::SELL, 100.0, 10);
    /*uint64_t id3 =*/ book.add_order(Side::SELL, 100.0, 10);

    // Buy enough to consume first two.
    book.add_order(Side::BUY, 100.0, 20);

    expect(trades.size() == 2,           "two fills (FIFO)");
    expect(trades[0].sell_order_id == id1, "first fill: order 1");
    expect(trades[1].sell_order_id == id2, "second fill: order 2");
    // id3 still rests
    expect(book.order_count() == 1, "one resting ask remains");
}

TEST(book_spread_and_mid) {
    OrderBook book;
    book.add_order(Side::BUY,  99.0, 10);
    book.add_order(Side::SELL, 101.0, 10);

    auto spread = book.spread();
    auto mid    = book.mid_price();
    expect(spread.has_value() && std::abs(*spread - 2.0) < 1e-9, "spread = 2.0");
    expect(mid.has_value()    && std::abs(*mid    - 100.0) < 1e-9, "mid = 100.0");
}

TEST(book_price_priority_asks) {
    OrderBook book;
    std::vector<Trade> trades;
    book.set_trade_handler([&](const Trade& t) { trades.push_back(t); });

    // Lower ask should fill first.
    book.add_order(Side::SELL, 101.0, 10);
    book.add_order(Side::SELL, 100.0, 10);  // better (lower) ask

    book.add_order(Side::BUY, 102.0, 10);   // aggressive, should match 100.0

    expect(trades.size() == 1,              "one fill");
    expect(trades[0].price == 100.0,        "filled at best ask (100.0)");
}

// ─── Entry point ─────────────────────────────────────────────────────────────

int main() {
    std::cout << "════════════════════════════════════════\n";
    std::cout << "  LOB Engine — Unit Tests\n";
    std::cout << "════════════════════════════════════════\n";

    run_all();

    std::cout << "────────────────────────────────────────\n";
    std::cout << "  Results: " << passed << " passed, " << failed << " failed\n";
    std::cout << "════════════════════════════════════════\n";

    return failed == 0 ? 0 : 1;
}
