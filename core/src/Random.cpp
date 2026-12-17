#include "double/Random.h"

namespace dbl
{
namespace
{
constexpr uint64_t splitmix64(uint64_t z) noexcept
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
} // namespace

uint64_t hash64(uint64_t seed, int64_t index, uint32_t salt) noexcept
{
    return splitmix64(splitmix64(seed ^ (static_cast<uint64_t>(salt) << 32))
                      ^ static_cast<uint64_t>(index));
}

float randSigned(uint64_t seed, int64_t index, uint32_t salt) noexcept
{
    const auto bits = hash64(seed, index, salt) >> 40;
    return static_cast<float>(static_cast<double>(bits) / 16777215.0 * 2.0 - 1.0);
}
} // namespace dbl
