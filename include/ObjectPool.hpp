#pragma once
#include <cstddef>
#include <cstdlib>
#include <cassert>
#include <stdexcept>
#include "Order.hpp"

/**
 * ObjectPool<T>
 * -------------
 * Pre-allocates a contiguous block of N objects at construction time.
 * acquire() / release() are O(1) and never touch the OS allocator during
 * normal operation — eliminating the malloc() latency spikes that would
 * otherwise appear on every order insertion.
 *
 * Implementation: singly-linked free-list threaded through the objects
 * themselves (no extra allocation).
 */
template <typename T>
class ObjectPool {
public:
    explicit ObjectPool(size_t capacity)
        : capacity_(capacity)
    {
        // Allocate raw aligned storage for `capacity` objects.
        pool_ = static_cast<T*>(
            ::operator new[](sizeof(T) * capacity));
        if (!pool_) throw std::bad_alloc();

        // Thread the free list through the raw storage using the first
        // sizeof(T*) bytes of each slot (objects are not yet constructed).
        free_head_ = nullptr;
        for (size_t i = capacity; i-- > 0; ) {
            // Treat each raw slot as a pointer-sized cell for the free list.
            *reinterpret_cast<void**>(&pool_[i]) = free_head_;
            free_head_ = &pool_[i];
        }
    }

    ~ObjectPool() {
        ::operator delete[](pool_);
    }

    // Non-copyable, non-movable (pointers into pool_ would dangle).
    ObjectPool(const ObjectPool&)            = delete;
    ObjectPool& operator=(const ObjectPool&) = delete;

    /**
     * Placement-construct a T in the next free slot.
     * Returns nullptr if the pool is exhausted (caller must handle).
     */
    template <typename... Args>
    T* acquire(Args&&... args) noexcept {
        if (!free_head_) return nullptr;   // pool exhausted
        void* slot = free_head_;
        free_head_  = *reinterpret_cast<void**>(slot);
        ++in_use_;
        return new (slot) T(std::forward<Args>(args)...);
    }

    /**
     * Destroy the object and return its slot to the free list.
     */
    void release(T* obj) noexcept {
        if (!obj) return;
        obj->~T();                         // explicit destructor
        *reinterpret_cast<void**>(obj) = free_head_;
        free_head_ = obj;
        --in_use_;
    }

    size_t capacity() const noexcept { return capacity_; }
    size_t in_use()   const noexcept { return in_use_;   }
    size_t available() const noexcept { return capacity_ - in_use_; }

private:
    T*      pool_      = nullptr;
    void*   free_head_ = nullptr;
    size_t  capacity_  = 0;
    size_t  in_use_    = 0;
};
