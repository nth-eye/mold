#ifndef MOLD_CONV_MATH_H
#define MOLD_CONV_MATH_H

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace mold::math {

[[nodiscard]] constexpr uint64_t fp64_bits(double v) noexcept
{
    return std::bit_cast<uint64_t>(v);
}

[[nodiscard]] constexpr uint32_t fp32_bits(float v) noexcept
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

// Compile-time endianness probe. Used at sites that need to byteswap
// memcpy'd integer-of-bytes constructions (digit blocks, struct stores).
// `if constexpr (!host_is_little_endian())` keeps the BE byteswap path
// dead-stripped on LE targets.
[[nodiscard]] constexpr bool host_is_little_endian() noexcept
{
    return std::endian::native == std::endian::little;
}

// Reverses the byte order of a 64-bit value. Dispatches to the compiler
// intrinsic when available (single-instruction `rev`/`bswap`) and falls
// back to the bit-shift form otherwise. (`std::byteswap` is C++23.)
[[nodiscard]] constexpr uint64_t byteswap64(uint64_t x) noexcept
{
#if defined(__has_builtin) && __has_builtin(__builtin_bswap64)
    return __builtin_bswap64(x);
#elif defined(_MSC_VER)
    if (!std::is_constant_evaluated()) {
        return _byteswap_uint64(x);
    }
    return ((x & 0xFF00000000000000ULL) >> 56) | ((x & 0x00FF000000000000ULL) >> 40)
         | ((x & 0x0000FF0000000000ULL) >> 24) | ((x & 0x000000FF00000000ULL) >> 8)
         | ((x & 0x00000000FF000000ULL) << 8)  | ((x & 0x0000000000FF0000ULL) << 24)
         | ((x & 0x000000000000FF00ULL) << 40) | ((x & 0x00000000000000FFULL) << 56);
#else
    return ((x & 0xFF00000000000000ULL) >> 56) | ((x & 0x00FF000000000000ULL) >> 40)
         | ((x & 0x0000FF0000000000ULL) >> 24) | ((x & 0x000000FF00000000ULL) >> 8)
         | ((x & 0x00000000FF000000ULL) << 8)  | ((x & 0x0000000000FF0000ULL) << 24)
         | ((x & 0x000000000000FF00ULL) << 40) | ((x & 0x00000000000000FFULL) << 56);
#endif
}

// Constexpr load/store of a `uint64_t` to/from a `char` buffer in
// host-endian byte order. Equivalent to `memcpy(&val, src, 8)` but
// constexpr-uniform — `std::bit_cast` + `std::copy` are constexpr in
// C++20, so no `is_constant_evaluated()` branch is needed.
//
// To get little-endian semantics on big-endian hosts, compose with
// `byteswap64`: `if constexpr (!host_is_little_endian()) v = byteswap64(v);`.
[[nodiscard]] constexpr uint64_t load_u64_host(const char* src) noexcept
{
    std::array<char, 8> bytes{};
    std::copy(src, src + 8, bytes.begin());
    return std::bit_cast<uint64_t>(bytes);
}

constexpr void store_u64_host(char* dst, uint64_t v) noexcept
{
    auto bytes = std::bit_cast<std::array<char, 8>>(v);
    std::copy(bytes.begin(), bytes.end(), dst);
}

struct uint128_value_t {
    uint64_t low;
    uint64_t high;
    constexpr uint128_value_t(uint64_t low_, uint64_t high_) noexcept : low(low_), high(high_) {}
    constexpr uint128_value_t() noexcept : low(0), high(0) {}
};

[[nodiscard]] constexpr uint128_value_t umul128_generic(uint64_t a, uint64_t b) noexcept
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

[[nodiscard]] constexpr uint128_value_t full_multiplication(uint64_t a, uint64_t b) noexcept
{
#if defined(__SIZEOF_INT128__)
    // `__uint128_t` arithmetic is constexpr-eligible on GCC/Clang.
    __uint128_t p = static_cast<__uint128_t>(a) * b;
    return {uint64_t(p), uint64_t(p >> 64)};
#elif defined(_M_ARM64) && !defined(__MINGW32__)
    if (std::is_constant_evaluated()) {
        return umul128_generic(a, b);
    }
    return {a * b, __umulh(a, b)};
#elif defined(_MSC_VER) && defined(_M_X64)
    if (std::is_constant_evaluated()) {
        return umul128_generic(a, b);
    }
    unsigned long long hi;
    uint64_t lo = _umul128(a, b, &hi);
    return {lo, hi};
#else
    return umul128_generic(a, b);
#endif
}

// High 64 bits of `a * b`. On MSVC, uses `__umulh` to avoid computing the
// unused low half — saves one mov vs `full_multiplication(a, b).high`.
// On GCC/Clang, `__uint128_t` codegen is identical to `full_multiplication`'s
// (compiler DCEs the unused low half).
[[nodiscard]] constexpr uint64_t umul128_hi64(uint64_t a, uint64_t b) noexcept
{
#if defined(__SIZEOF_INT128__)
    return uint64_t((__uint128_t(a) * b) >> 64);
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64))
    if (std::is_constant_evaluated()) {
        return umul128_generic(a, b).high;
    }
    return __umulh(a, b);
#else
    return umul128_generic(a, b).high;
#endif
}

// Replicates a byte across all 8 bytes of a `uint64_t`.
// E.g. `broadcast_byte_u64('0') == 0x3030303030303030ULL`. Useful for SWAR
// digit operations and constant-pad initialization.
[[nodiscard]] constexpr uint64_t broadcast_byte_u64(uint8_t b) noexcept
{
    return uint64_t(b) * 0x0101010101010101ULL;
}

// 1e0 through 1e19 as uint64. `pow10_table[19] = 10^19` is the largest
// power of 10 that fits in 64 bits (10^19 < 2^64 < 10^20). Used by both
// integer to_chars/to_integer and the fast_float bigint chunk multiplier.
inline constexpr uint64_t pow10_table[20] = {
    1ull,                   10ull,                100ull,
    1000ull,                10000ull,             100000ull,
    1000000ull,             10000000ull,          100000000ull,
    1000000000ull,          10000000000ull,       100000000000ull,
    1000000000000ull,       10000000000000ull,    100000000000000ull,
    1000000000000000ull,    10000000000000000ull, 100000000000000000ull,
    1000000000000000000ull, 10000000000000000000ull,
};

// Fused multiply-add: `(a * b) + c` as a 128-bit value. Always fits since
// `(2^64-1)^2 + (2^64-1) < 2^128`. Used by `u128_madd_hi64` (xjb) and
// `scalar_mul` (fast_float bigint).
[[nodiscard]] constexpr uint128_value_t mul_add_128(uint64_t a, uint64_t b, uint64_t c) noexcept
{
#if defined(__SIZEOF_INT128__)
    __uint128_t z = static_cast<__uint128_t>(a) * b + c;
    return {uint64_t(z), uint64_t(z >> 64)};
#else
    uint128_value_t p = full_multiplication(a, b);
    uint64_t lo = p.low + c;
    return {lo, p.high + (lo < c)};
#endif
}

}

#endif
