#pragma once

#include <cstdint>

namespace dbl
{
// Stateless, position-addressed randomness: same (seed, index, salt) always yields the same value.
uint64_t hash64(uint64_t seed, int64_t index, uint32_t salt) noexcept;

// Uniform in [-1, 1].
float randSigned(uint64_t seed, int64_t index, uint32_t salt) noexcept;
} // namespace dbl
