#pragma once

#include <atomic>
#include <cstdint>

namespace dbl
{
// Lock-free single-producer single-consumer queue of N slots (N a power of two).
template <class T, int N>
class SpscRing
{
    static_assert(N > 0 && (N & (N - 1)) == 0, "SpscRing size must be a power of two");

public:
    // producer side; false if full (the item is dropped)
    bool push(const T& v) noexcept
    {
        const uint32_t h = head_.load(std::memory_order_relaxed);
        if (h - tail_.load(std::memory_order_acquire) >= static_cast<uint32_t>(N))
        {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        items_[h & kMask] = v;
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

    // consumer side
    bool pop(T& v) noexcept
    {
        const uint32_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire))
            return false;
        v = items_[t & kMask];
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }

    // consumer side only: discards everything pushed so far
    void clear() noexcept { tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release); }

    uint32_t dropped() const noexcept { return dropped_.load(std::memory_order_relaxed); }

private:
    static constexpr uint32_t kMask = static_cast<uint32_t>(N - 1);

    T items_[N] {};
    std::atomic<uint32_t> head_ { 0 };
    std::atomic<uint32_t> tail_ { 0 };
    std::atomic<uint32_t> dropped_ { 0 };
};
} // namespace dbl
