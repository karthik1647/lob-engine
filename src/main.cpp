#include <iostream>
#include <iomanip>
#include <vector>
#include "OrderBook.hpp"
#include "Backtester.hpp"

// ─── Utility: print depth ─────────────────────────────────────────────────────

void print_book(const OrderBook& book, size_t levels = 5) {
    auto depth = book.depth_snapshot(levels);
    std::cout << "\n┌─────────────────────────────┐\n";
    std::cout << "│        ORDER  BOOK          │\n";
    std::cout << "├─────────────┬───────────────┤\n";
    std::cout << "│    Price    │      Qty      │\n";
    std::cout << "├─────────────┼───────────────┤\n";

    // Asks (worst → best, so reverse for display)
    auto asks = depth.asks;
    std::reverse(asks.begin(), asks.end());
    for (auto& e : asks)
        std::cout << "│ ASK " << std::setw(7) << std::fixed << std::setprecision(2)
                  << e.price << " │ " << std::setw(13) << e.qty << " │\n";

    std::cout << "├─────────────┼───────────────┤\n";

    for (auto& e : depth.bids)
        std::cout << "│ BID " << std::setw(7) << std::fixed << std::setprecision(2)
                  << e.price << " │ " << std::setw(13) << e.qty << " │\n";

    std::cout << "└─────────────┴───────────────┘\n";

    if (auto mid = book.mid_price())
        std::cout << "  Mid: " << std::fixed << std::setprecision(4) << *mid
                  << "  Spread: " << *book.spread() << "\n";
    std::cout << "  Active orders: " << book.order_count()
              << "  Pool in use: "  << book.pool_in_use() << "\n";
}

// ─── Simple market-making strategy ───────────────────────────────────────────
// Posts a bid below best-bid and an ask above best-ask each tick.

std::vector<OrderRequest> market_maker_strategy(
    const TickEvent& tick, const OrderBook& book)
{
    (void)book;
    double half_spread = 0.05;
    double mid = (tick.bid_price + tick.ask_price) / 2.0;

    return {
        { Side::BUY,  mid - half_spread, 10 },
        { Side::SELL, mid + half_spread, 10 }
    };
}

// ─── Main ─────────────────────────────────────────────────────────────────────

int main() {
    std::cout << "════════════════════════════════════════════════════\n";
    std::cout << "  High-Performance Limit Order Book — Demo\n";
    std::cout << "════════════════════════════════════════════════════\n\n";

    // ── Demo 1: Basic order operations ────────────────────────────────────────
    {
        std::cout << "── Demo 1: Order insertion & matching ──\n";
        OrderBook book;

        std::vector<Trade> trades;
        book.set_trade_handler([&trades](const Trade& t) {
            trades.push_back(t);
            std::cout << "  [TRADE] id=" << t.trade_id
                      << " price=" << std::fixed << std::setprecision(2) << t.price
                      << " qty=" << t.quantity << "\n";
        });

        // Resting limit orders on the bid side.
        book.add_order(Side::BUY, 99.00, 100);
        book.add_order(Side::BUY, 99.50, 200);
        book.add_order(Side::BUY, 98.50,  50);
        book.add_order(Side::BUY, 99.50, 150);   // same level, second in queue

        // Resting limit orders on the ask side.
        book.add_order(Side::SELL, 100.00, 100);
        book.add_order(Side::SELL, 100.50, 200);
        book.add_order(Side::SELL, 101.00,  75);

        print_book(book);

        // Aggressive buy that crosses the spread → immediate match.
        std::cout << "\n  Submitting aggressive BUY @ 100.00 qty=150 ...\n";
        book.add_order(Side::BUY, 100.00, 150);
        print_book(book);

        // Cancel a resting order.
        std::cout << "\n  Cancelling order id=1 (BUY @ 99.00) ...\n";
        bool ok = book.cancel_order(1);
        std::cout << "  Cancel " << (ok ? "succeeded" : "failed") << "\n";
        print_book(book);

        std::cout << "\n  Total fills generated: " << trades.size() << "\n";
    }

    // ── Demo 2: Backtester with synthetic tick data ───────────────────────────
    {
        std::cout << "\n── Demo 2: Event-driven backtest (synthetic data) ──\n";

        // Build synthetic ticks: slow upward drift in mid.
        std::vector<TickEvent> ticks;
        double mid = 100.0;
        for (int i = 0; i < 200; ++i) {
            mid += (i % 2 == 0) ? 0.02 : -0.01;   // biased random walk
            ticks.push_back({
                static_cast<uint64_t>(i * 1'000'000),
                mid - 0.05,  10,
                mid + 0.05,  10,
                mid
            });
        }

        Backtester bt(market_maker_strategy, 100'000);
        auto m = bt.run_from_vector(ticks);
        m.print();
    }

    // ── Demo 3: CSV backtest (if data/ticks.csv exists) ───────────────────────
    {
        std::cout << "── Demo 3: CSV backtest ──\n";
        try {
            Backtester bt(market_maker_strategy, 500'000);
            auto m = bt.run_from_csv("data/ticks.csv");
            m.print();
        } catch (const std::exception& e) {
            std::cout << "  (Skipped: " << e.what() << ")\n\n";
        }
    }

    return 0;
}
