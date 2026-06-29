#pragma once
#include <map>
#include <unordered_map>
#include <vector>
#include <functional>
#include <stdexcept>
#include <optional>
#include <algorithm>

#include "Order.hpp"
#include "PriceLevel.hpp"
#include "ObjectPool.hpp"

/**
 * OrderBook
 * ---------
 * Hybrid data structure achieving amortised O(1) order manipulation:
 *
 *   bids_  : std::map<double, PriceLevel, std::greater<double>>
 *             Price-sorted descending (best bid = begin()).
 *
 *   asks_  : std::map<double, PriceLevel>
 *             Price-sorted ascending  (best ask = begin()).
 *
 *   index_ : std::unordered_map<uint64_t, Order*>
 *             O(1) lookup from OrderID -> Order node in the linked list.
 *
 * Because we store a raw pointer into the linked list node (inside PriceLevel),
 * cancellations and modifications skip re-searching the tree entirely.
 *
 * Trades are delivered via a callback (trade_handler_) so the book stays
 * independent of I/O / storage concerns.
 */
class OrderBook {
public:
    using TradeHandler = std::function<void(const Trade&)>;

    explicit OrderBook(size_t pool_capacity = 1'000'000)
        : pool_(pool_capacity), next_order_id_(1), next_trade_id_(1) {}

    void set_trade_handler(TradeHandler h) { trade_handler_ = std::move(h); }

    // ---- Public API ---------------------------------------------------------

    /**
     * add_order()
     * Places a new limit order into the book.
     * Returns the assigned order_id.
     * Immediately attempts matching against the opposite side.
     */
    uint64_t add_order(Side side, double price, uint64_t quantity) {
        Order* o = pool_.acquire();
        if (!o) throw std::runtime_error("Order pool exhausted");

        o->order_id   = next_order_id_++;
        o->timestamp  = now_ns();
        o->price      = price;
        o->quantity   = quantity;
        o->filled_qty = 0;
        o->side       = side;
        o->type       = OrderType::LIMIT;
        o->status     = OrderStatus::OPEN;
        o->prev       = o->next = nullptr;

        index_[o->order_id] = o;

        // Attempt matching before resting in the book.
        if (side == Side::BUY)  match_buy(o);
        else                    match_sell(o);

        if (o->is_active()) {
            insert_resting(o);
        } else {
            // Fully filled — remove from index, return to pool.
            index_.erase(o->order_id);
            pool_.release(o);
        }

        return o->order_id;
    }

    /**
     * cancel_order()
     * O(1): look up pointer in index_, unlink from PriceLevel, release to pool.
     */
    bool cancel_order(uint64_t order_id) {
        auto it = index_.find(order_id);
        if (it == index_.end()) return false;

        Order* o = it->second;
        if (!o->is_active()) return false;

        if (o->side == Side::BUY) {
            auto lvl_it = bids_.find(o->price);
            if (lvl_it != bids_.end()) {
                lvl_it->second.reduce_qty(o->remaining());
                lvl_it->second.remove(o);
                if (lvl_it->second.empty()) bids_.erase(lvl_it);
            }
        } else {
            auto lvl_it = asks_.find(o->price);
            if (lvl_it != asks_.end()) {
                lvl_it->second.reduce_qty(o->remaining());
                lvl_it->second.remove(o);
                if (lvl_it->second.empty()) asks_.erase(lvl_it);
            }
        }

        o->status = OrderStatus::CANCELLED;
        index_.erase(it);
        pool_.release(o);
        return true;
    }

    // ---- Accessors ----------------------------------------------------------

    std::optional<double> best_bid() const {
        if (bids_.empty()) return std::nullopt;
        return bids_.begin()->first;
    }

    std::optional<double> best_ask() const {
        if (asks_.empty()) return std::nullopt;
        return asks_.begin()->first;
    }

    std::optional<double> mid_price() const {
        auto b = best_bid(), a = best_ask();
        if (!b || !a) return std::nullopt;
        return (*b + *a) / 2.0;
    }

    std::optional<double> spread() const {
        auto b = best_bid(), a = best_ask();
        if (!b || !a) return std::nullopt;
        return *a - *b;
    }

    size_t bid_levels()  const { return bids_.size();   }
    size_t ask_levels()  const { return asks_.size();   }
    size_t order_count() const { return index_.size();  }

    struct DepthEntry { double price; uint64_t qty; };
    struct Depth {
        std::vector<DepthEntry> bids;  // best -> worst
        std::vector<DepthEntry> asks;  // best -> worst
    };

    Depth depth_snapshot(size_t levels = 5) const {
        Depth d;
        size_t n = 0;
        for (auto& [p, lvl] : bids_) {
            if (n++ == levels) break;
            d.bids.push_back({p, lvl.total_qty()});
        }
        n = 0;
        for (auto& [p, lvl] : asks_) {
            if (n++ == levels) break;
            d.asks.push_back({p, lvl.total_qty()});
        }
        return d;
    }

    size_t pool_in_use()    const { return pool_.in_use();    }
    size_t pool_available() const { return pool_.available(); }

private:
    // ---- Matching -----------------------------------------------------------

    void match_buy(Order* aggressor) {
        while (aggressor->is_active() && !asks_.empty()) {
            auto best_it    = asks_.begin();
            PriceLevel& lvl = best_it->second;

            if (aggressor->price < lvl.price()) break;  // price check

            fill_at_level(aggressor, lvl);
            if (lvl.empty()) asks_.erase(best_it);
        }
    }

    void match_sell(Order* aggressor) {
        while (aggressor->is_active() && !bids_.empty()) {
            auto best_it    = bids_.begin();
            PriceLevel& lvl = best_it->second;

            if (aggressor->price > lvl.price()) break;  // price check

            fill_at_level(aggressor, lvl);
            if (lvl.empty()) bids_.erase(best_it);
        }
    }

    void fill_at_level(Order* aggressor, PriceLevel& lvl) {
        while (aggressor->is_active() && !lvl.empty()) {
            Order*   resting = lvl.front();
            uint64_t fill    = std::min(aggressor->remaining(), resting->remaining());

            Trade t;
            t.trade_id      = next_trade_id_++;
            t.price         = resting->price;
            t.quantity      = fill;
            t.timestamp     = now_ns();
            t.buy_order_id  = (aggressor->side == Side::BUY)
                                  ? aggressor->order_id : resting->order_id;
            t.sell_order_id = (aggressor->side == Side::SELL)
                                  ? aggressor->order_id : resting->order_id;

            if (trade_handler_) trade_handler_(t);

            aggressor->filled_qty += fill;
            resting->filled_qty   += fill;
            lvl.reduce_qty(fill);

            if (resting->remaining() == 0) {
                resting->status = OrderStatus::FILLED;
                lvl.remove(resting);
                index_.erase(resting->order_id);
                pool_.release(resting);
            } else {
                resting->status = OrderStatus::PARTIALLY_FILLED;
            }

            aggressor->status = (aggressor->remaining() == 0)
                ? OrderStatus::FILLED
                : OrderStatus::PARTIALLY_FILLED;
        }
    }

    void insert_resting(Order* o) {
        if (o->side == Side::BUY) {
            auto [it, _] = bids_.try_emplace(o->price, o->price);
            it->second.append(o);
        } else {
            auto [it, _] = asks_.try_emplace(o->price, o->price);
            it->second.append(o);
        }
    }

    static uint64_t now_ns() {
        using namespace std::chrono;
        return static_cast<uint64_t>(
            duration_cast<nanoseconds>(
                steady_clock::now().time_since_epoch()).count());
    }

    // ---- State --------------------------------------------------------------

    std::map<double, PriceLevel, std::greater<double>> bids_;
    std::map<double, PriceLevel>                       asks_;
    std::unordered_map<uint64_t, Order*>               index_;
    ObjectPool<Order>                                  pool_;
    TradeHandler                                       trade_handler_;

    uint64_t next_order_id_;
    uint64_t next_trade_id_;
};
