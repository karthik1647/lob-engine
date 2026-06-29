#pragma once
#include <cstdint>
#include <cassert>
#include "Order.hpp"

/**
 * PriceLevel
 * ----------
 * Represents a single price point in the order book.
 * Maintains a doubly-linked list of Order* in FIFO (time-priority) order.
 *
 * All operations are O(1):
 *   - append()  : add order at tail         O(1)
 *   - remove()  : unlink order by pointer   O(1)  ← key insight vs vector
 *   - front()   : peek oldest order         O(1)
 */
class PriceLevel {
public:
    explicit PriceLevel(double price)
        : price_(price), total_qty_(0), head_(nullptr), tail_(nullptr) {}

    // ── Mutators ─────────────────────────────────────────────────────────────

    void append(Order* o) noexcept {
        assert(o);
        o->prev = tail_;
        o->next = nullptr;
        if (tail_) tail_->next = o;
        else       head_       = o;
        tail_       = o;
        total_qty_ += o->remaining();
    }

    void remove(Order* o) noexcept {
        assert(o);
        if (o->prev) o->prev->next = o->next;
        else         head_          = o->next;
        if (o->next) o->next->prev = o->prev;
        else         tail_          = o->prev;
        o->prev = o->next = nullptr;

        // total_qty_ is kept in sync by the matching engine via
        // reduce_qty() when partial fills occur.
    }

    void reduce_qty(uint64_t qty) noexcept { total_qty_ -= qty; }

    // ── Accessors ─────────────────────────────────────────────────────────────

    double   price()     const noexcept { return price_;     }
    uint64_t total_qty() const noexcept { return total_qty_; }
    bool     empty()     const noexcept { return head_ == nullptr; }
    Order*   front()           noexcept { return head_;      }
    const Order* front() const noexcept { return head_;      }

private:
    double   price_;
    uint64_t total_qty_;
    Order*   head_;
    Order*   tail_;
};
