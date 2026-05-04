#ifndef MOLD_CONV_COMMON_H
#define MOLD_CONV_COMMON_H

#include <bit>
#include <cstdint>

#ifdef _MSC_VER
#  include <intrin.h>
#endif

namespace mold::conv {

[[nodiscard]] constexpr uint64_t double_bits(double v) noexcept
{
    return std::bit_cast<uint64_t>(v);
}

[[nodiscard]] constexpr uint32_t float_bits(float v) noexcept
{
    return std::bit_cast<uint32_t>(v);
}

[[nodiscard]] constexpr int u64_lz_bits(uint64_t x) noexcept
{
    return std::countl_zero(x);
}

[[nodiscard]] constexpr int u64_tz_bits(uint64_t x) noexcept
{
    return std::countr_zero(x);
}

struct uint128_t {
    uint64_t low;
    uint64_t high;
    constexpr uint128_t(uint64_t low_, uint64_t high_) noexcept : low(low_), high(high_) {}
    constexpr uint128_t() noexcept : low(0), high(0) {}
};

namespace detail {

[[nodiscard]] constexpr uint128_t umul128_generic(uint64_t a, uint64_t b) noexcept
{
    uint64_t a_lo = uint32_t(a), a_hi = a >> 32;
    uint64_t b_lo = uint32_t(b), b_hi = b >> 32;
    uint64_t lo_lo = a_lo * b_lo;
    uint64_t lo_hi = a_lo * b_hi;
    uint64_t hi_lo = a_hi * b_lo;
    uint64_t hi_hi = a_hi * b_hi;
    uint64_t mid = (lo_lo >> 32) + uint32_t(lo_hi) + uint32_t(hi_lo);
    uint64_t lo  = (mid << 32) | uint32_t(lo_lo);
    uint64_t hi  = hi_hi + (lo_hi >> 32) + (hi_lo >> 32) + (mid >> 32);
    return {lo, hi};
}

} // namespace detail

[[nodiscard]] constexpr uint128_t full_multiplication(uint64_t a, uint64_t b) noexcept
{
    if (std::is_constant_evaluated()) {
        return detail::umul128_generic(a, b);
    }
#if defined(__SIZEOF_INT128__)
    __uint128_t p = static_cast<__uint128_t>(a) * b;
    return {uint64_t(p), uint64_t(p >> 64)};
#elif defined(_M_ARM64) && !defined(__MINGW32__)
    return {a * b, __umulh(a, b)};
#elif defined(_MSC_VER) && defined(_M_X64)
    unsigned long long hi;
    uint64_t lo = _umul128(a, b, &hi);
    return {lo, hi};
#else
    return detail::umul128_generic(a, b);
#endif
}

// High 64 bits of `a * b`. On MSVC, uses `__umulh` to avoid computing the
// unused low half — saves one mov vs `full_multiplication(a, b).high`.
// On GCC/Clang, `__uint128_t` codegen is identical to `full_multiplication`'s
// (compiler DCEs the unused low half).
[[nodiscard]] constexpr uint64_t umul128_hi64(uint64_t a, uint64_t b) noexcept
{
    if (std::is_constant_evaluated()) {
        return detail::umul128_generic(a, b).high;
    }
#if defined(__SIZEOF_INT128__)
    return uint64_t((__uint128_t(a) * b) >> 64);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    return __umulh(a, b);
#else
    return detail::umul128_generic(a, b).high;
#endif
}

} // namespace mold::conv

#endif
