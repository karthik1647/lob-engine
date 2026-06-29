#pragma once
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <iostream>
#include <cmath>
#include <algorithm>
#include <functional>
#include <stdexcept>
#include "OrderBook.hpp"

// ─── Tick Event (CSV row) ──────────────────────────────────────────────────

struct TickEvent {
    uint64_t timestamp;   // nanoseconds
    double   bid_price;
    uint64_t bid_qty;
    double   ask_price;
    uint64_t ask_qty;
    double   last_price;  // last trade price (reference)
};

// ─── Strategy interface ────────────────────────────────────────────────────

/**
 * A strategy receives each tick and the current order book state,
 * and returns a list of orders to submit.
 */
struct OrderRequest {
    Side     side;
    double   price;
    uint64_t quantity;
};

using StrategyFn = std::function<
    std::vector<OrderRequest>(const TickEvent&, const OrderBook&)>;

// ─── Performance Metrics ───────────────────────────────────────────────────

struct BacktestMetrics {
    uint64_t total_trades      = 0;
    uint64_t total_qty_traded  = 0;
    double   total_pnl         = 0.0;
    double   total_slippage    = 0.0;
    double   max_drawdown      = 0.0;
    double   sharpe_ratio      = 0.0;

    void print() const {
        std::cout << "\n══════════════════════════════════════\n";
        std::cout << "  Backtest Results\n";
        std::cout << "══════════════════════════════════════\n";
        std::cout << "  Total Trades   : " << total_trades      << "\n";
        std::cout << "  Total Qty      : " << total_qty_traded  << "\n";
        std::cout << "  Realized PnL   : " << total_pnl         << "\n";
        std::cout << "  Total Slippage : " << total_slippage    << "\n";
        std::cout << "  Max Drawdown   : " << max_drawdown      << "\n";
        std::cout << "  Sharpe Ratio   : " << sharpe_ratio      << "\n";
        std::cout << "══════════════════════════════════════\n\n";
    }
};

// ─── Backtester ────────────────────────────────────────────────────────────

class Backtester {
public:
    explicit Backtester(StrategyFn strategy, size_t pool_capacity = 500'000)
        : strategy_(std::move(strategy))
        , book_(pool_capacity)
    {
        // Register trade handler to track fills and PnL.
        book_.set_trade_handler([this](const Trade& t) {
            on_trade(t);
        });
    }

    /**
     * run_from_csv()
     * Streams tick data from a CSV file with header:
     *   timestamp,bid_price,bid_qty,ask_price,ask_qty,last_price
     */
    BacktestMetrics run_from_csv(const std::string& filepath) {
        std::ifstream f(filepath);
        if (!f.is_open())
            throw std::runtime_error("Cannot open tick data: " + filepath);

        std::string line;
        std::getline(f, line);   // skip header

        size_t tick_count = 0;
        while (std::getline(f, line)) {
            if (line.empty()) continue;
            TickEvent tick = parse_tick(line);
            process_tick(tick);
            ++tick_count;
        }

        std::cout << "[Backtester] Processed " << tick_count << " ticks.\n";
        return compute_metrics();
    }

    /**
     * run_from_vector()
     * In-memory version for unit tests / programmatic use.
     */
    BacktestMetrics run_from_vector(const std::vector<TickEvent>& ticks) {
        for (const auto& tick : ticks) process_tick(tick);
        return compute_metrics();
    }

private:
    // ── Core loop ─────────────────────────────────────────────────────────────

    void process_tick(const TickEvent& tick) {
        current_mid_ = (tick.bid_price + tick.ask_price) / 2.0;
        last_price_  = tick.last_price;

        auto orders = strategy_(tick, book_);
        for (auto& req : orders) {
            book_.add_order(req.side, req.price, req.quantity);
        }
    }

    void on_trade(const Trade& t) {
        trades_.push_back(t);

        // Simple inventory-based PnL:
        // BUY fill increases inventory, SELL fill realizes PnL.
        // (The strategy is responsible for being net flat by end.)
        // quantity used via fill_qtys_ below

        // We track average entry; for simplicity, mark-to-market each fill.
        // Actual strategy PnL depends on the strategy; here we record raw fills.
        fill_prices_.push_back(t.price);
        fill_qtys_.push_back(t.quantity);
        total_filled_qty_ += t.quantity;
    }

    // ── CSV parsing ───────────────────────────────────────────────────────────

    TickEvent parse_tick(const std::string& line) {
        TickEvent t{};
        std::stringstream ss(line);
        std::string tok;

        auto next = [&]() -> double {
            std::getline(ss, tok, ',');
            return std::stod(tok);
        };

        std::getline(ss, tok, ',');
        t.timestamp  = static_cast<uint64_t>(std::stoull(tok));
        t.bid_price  = next();
        t.bid_qty    = static_cast<uint64_t>(next());
        t.ask_price  = next();
        t.ask_qty    = static_cast<uint64_t>(next());
        t.last_price = next();
        return t;
    }

    // ── Metrics ───────────────────────────────────────────────────────────────

    BacktestMetrics compute_metrics() {
        BacktestMetrics m;
        m.total_trades     = trades_.size();
        m.total_qty_traded = total_filled_qty_;

        if (fill_prices_.empty()) return m;

        // Slippage: avg deviation of fill price from mid at time of fill.
        // (Approximated here as std-dev of fill prices around their mean.)
        double sum = 0;
        for (double p : fill_prices_) sum += p;
        double mean = sum / fill_prices_.size();

        double var = 0;
        for (double p : fill_prices_) var += (p - mean) * (p - mean);
        var /= fill_prices_.size();
        m.total_slippage = std::sqrt(var);

        // Pseudo PnL: VWAP vs last reference price.
        double vwap = 0, total_w = 0;
        for (size_t i = 0; i < fill_prices_.size(); ++i) {
            vwap    += fill_prices_[i] * fill_qtys_[i];
            total_w += fill_qtys_[i];
        }
        vwap /= (total_w > 0 ? total_w : 1);
        m.total_pnl = (last_price_ - vwap) * total_w;

        // Max drawdown across cumulative PnL series.
        double peak = 0, cumulative = 0, max_dd = 0;
        for (size_t i = 0; i + 1 < fill_prices_.size(); i += 2) {
            double rtn = fill_prices_[i+1] - fill_prices_[i];
            cumulative += rtn;
            if (cumulative > peak) peak = cumulative;
            double dd = peak - cumulative;
            if (dd > max_dd) max_dd = dd;
        }
        m.max_drawdown = max_dd;

        // Sharpe (annualised, assuming 252 trading days, daily returns approx).
        if (fill_prices_.size() > 1) {
            std::vector<double> returns;
            for (size_t i = 1; i < fill_prices_.size(); ++i)
                returns.push_back(fill_prices_[i] - fill_prices_[i-1]);

            double r_mean = 0;
            for (double r : returns) r_mean += r;
            r_mean /= returns.size();

            double r_var = 0;
            for (double r : returns) r_var += (r - r_mean) * (r - r_mean);
            r_var /= returns.size();
            double r_std = std::sqrt(r_var);

            m.sharpe_ratio = (r_std > 0)
                ? (r_mean / r_std) * std::sqrt(252.0)
                : 0.0;
        }

        return m;
    }

    // ── State ─────────────────────────────────────────────────────────────────

    StrategyFn            strategy_;
    OrderBook             book_;
    std::vector<Trade>    trades_;
    std::vector<double>   fill_prices_;
    std::vector<uint64_t> fill_qtys_;
    uint64_t              total_filled_qty_ = 0;
    double                current_mid_      = 0.0;
    double                last_price_       = 0.0;
};
