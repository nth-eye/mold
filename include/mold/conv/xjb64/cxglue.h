#ifndef MOLD_CONV_XJB64_CXGLUE_H
#define MOLD_CONV_XJB64_CXGLUE_H

/**
 * @file
 * @brief Constexpr-evaluation glue for xjb64.
 *
 * xjb's hot path uses `memcpy` for unaligned stores, inline asm to pin values to registers, 
 * and runtime endianness probes - none of which are usable in a constexpr context. This 
 * header provides drop-in helpers that branch on `std::is_constant_evaluated()`: at runtime 
 * they collapse to the original `memcpy` / asm calls (bit-identical codegen); at compile 
 * time they fall back to byte loops with the same observable semantics.
 */

#include <cstdint>
#include <cstring>
#include <bit>
#include <array>
#include <algorithm>
#include <type_traits>

namespace xjb_cx {

/**
 * @brief Constexpr-friendly `memcpy` for char buffers.
 *
 * `std::copy` is constexpr since C++20; for `char*` it dispatches to
 * `__builtin_memmove` at runtime, which compiles to the same instructions
 * as `memcpy` for the compile-time-known small sizes used by xjb.
 *
 * @param dst Destination buffer
 * @param src Source buffer
 * @param len Number of bytes to copy
 */
constexpr void cmemcpy(char* dst, const char* src, size_t len) noexcept
{
    std::copy(src, src + len, dst);
}

/**
 * @brief Constexpr-friendly `memmove` for char buffers (overlap-safe).
 *
 * @param dst Destination buffer
 * @param src Source buffer
 * @param len Number of bytes to move
 */
constexpr void cmemmove(char* dst, const char* src, size_t len) noexcept
{
    if (std::is_constant_evaluated()) {
        if (dst < src) {
            std::copy(src, src + len, dst);
        } else {
            std::copy_backward(src, src + len, dst + len);
        }
    } else {
        std::memmove(dst, src, len);
    }
}

/**
 * @brief Compile-time-known endianness probe.
 *
 * Replaces xjb's runtime `*(char*)&n == 1` check, which isn't constexpr.
 * Used by xjb's algorithm at sites that branch on endianness; the
 * store/load helpers in this header don't need it because their byte
 * order is implicit in `std::bit_cast`.
 *
 * @return `true` on little-endian hosts
 */
constexpr bool host_is_little_endian() noexcept
{
    return std::endian::native == std::endian::little;
}

/**
 * @brief IEEE-754 bit pattern of a `double` as `uint64_t`.
 *
 * @param v Value
 * @return Raw 64-bit representation of `v`
 */
constexpr uint64_t double_bits(double v) noexcept
{
    return std::bit_cast<uint64_t>(v);
}

/**
 * @brief IEEE-754 bit pattern of a `float` as `uint32_t`.
 *
 * @param v Value
 * @return Raw 32-bit representation of `v`
 */
constexpr uint32_t float_bits(float v) noexcept
{
    return std::bit_cast<uint32_t>(v);
}

/**
 * @brief Store a `uint64_t` as host-endian bytes.
 *
 * Equivalent to `memcpy(dst, &v, 8)` but constexpr-evaluable. The byte
 * order is implicit in the `bit_cast` — the bytes come out in their native
 * in-memory layout, which is host-endian by definition.
 *
 * @param dst Output pointer; 8 bytes written
 * @param v Value to store
 */
constexpr void store_u64_host(char* dst, uint64_t v) noexcept
{
    auto bytes = std::bit_cast<std::array<char, 8>>(v);
    std::copy(bytes.begin(), bytes.end(), dst);
}

/**
 * @brief Store a `uint32_t` as host-endian bytes.
 *
 * @param dst Output pointer; 4 bytes written
 * @param v Value to store
 */
constexpr void store_u32_host(char* dst, uint32_t v) noexcept
{
    auto bytes = std::bit_cast<std::array<char, 4>>(v);
    std::copy(bytes.begin(), bytes.end(), dst);
}

/**
 * @brief Load a host-endian `uint64_t` from a byte buffer.
 *
 * Inverse of `store_u64_host`.
 *
 * @param src Input pointer; 8 bytes read
 * @return Loaded value
 */
constexpr uint64_t load_u64_host(const char* src) noexcept
{
    std::array<char, 8> bytes{};
    std::copy(src, src + 8, bytes.begin());
    return std::bit_cast<uint64_t>(bytes);
}

/**
 * @brief Register-residency hint; runtime-only.
 *
 * Compiles to xjb's original `asm volatile("" : "+r"(x))` at runtime and
 * to a no-op at compile time. Prevents the optimiser from reloading `x`
 * from memory in a hot loop without affecting compile-time evaluation.
 *
 * @tparam T Type of the variable to keep in a register
 * @param x  The variable
 */
template<class T>
constexpr void asm_keep_in_register(T& x) noexcept
{
    if (!std::is_constant_evaluated()) {
#if defined(__GNUC__) || defined(__clang__)
        asm volatile("" : "+r"(x));
#endif
    }
}

}

#endif
