#pragma once
#include <cstdint>
#include <chrono>
#include <string>

// ─── Enumerations ──────────────────────────────────────────────────────────────

enum class Side : uint8_t {
    BUY  = 0,
    SELL = 1
};

enum class OrderType : uint8_t {
    LIMIT  = 0,
    MARKET = 1
};

enum class OrderStatus : uint8_t {
    OPEN        = 0,
    PARTIALLY_FILLED = 1,
    FILLED      = 2,
    CANCELLED   = 3
};

// ─── Core Order POD ───────────────────────────────────────────────────────────
// Kept as a plain struct for cache-line friendliness.
// Fits within 64 bytes (one cache line) intentionally.

struct alignas(64) Order {
    uint64_t    order_id;
    uint64_t    timestamp;      // nanoseconds since epoch
    double      price;
    uint64_t    quantity;
    uint64_t    filled_qty;
    Side        side;
    OrderType   type;
    OrderStatus status;

    // Intrusive doubly-linked list pointers (used by PriceLevel queue).
    // Raw pointers are deliberate: the memory pool owns lifetime.
    Order*      prev = nullptr;
    Order*      next = nullptr;

    // Convenience
    uint64_t remaining() const noexcept { return quantity - filled_qty; }
    bool     is_active()  const noexcept { return status == OrderStatus::OPEN ||
                                                  status == OrderStatus::PARTIALLY_FILLED; }
};

// ─── Trade / Fill record ──────────────────────────────────────────────────────

struct Trade {
    uint64_t trade_id;
    uint64_t buy_order_id;
    uint64_t sell_order_id;
    double   price;
    uint64_t quantity;
    uint64_t timestamp;
};
