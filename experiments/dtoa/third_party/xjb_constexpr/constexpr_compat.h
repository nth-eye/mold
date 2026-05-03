#ifndef XJB_CONSTEXPR_COMPAT_H
#define XJB_CONSTEXPR_COMPAT_H

// Helpers that bridge runtime hot paths (memcpy, inline asm) to constexpr
// contexts. At runtime these collapse to the original calls; at compile
// time they fall back to byte-loops.

#include <bit>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace xjb_cx {

// byte-by-byte copy in constexpr; memcpy at runtime
constexpr void cmemcpy(char* dst, const char* src, size_t n) noexcept
{
    if (std::is_constant_evaluated()) {
        for (size_t i = 0; i < n; ++i) dst[i] = src[i];
    } else {
        std::memcpy(dst, src, n);
    }
}

constexpr void cmemcpy(unsigned char* dst, const char* src, size_t n) noexcept
{
    if (std::is_constant_evaluated()) {
        for (size_t i = 0; i < n; ++i) dst[i] = static_cast<unsigned char>(src[i]);
    } else {
        std::memcpy(dst, src, n);
    }
}

constexpr void cmemmove(char* dst, const char* src, size_t n) noexcept
{
    if (std::is_constant_evaluated()) {
        if (dst < src) {
            for (size_t i = 0; i < n; ++i) dst[i] = src[i];
        } else {
            for (size_t i = n; i > 0; --i) dst[i - 1] = src[i - 1];
        }
    } else {
        std::memmove(dst, src, n);
    }
}

// Bit-pattern view of a double as uint64_t.
constexpr uint64_t double_bits(double v) noexcept
{
    return std::bit_cast<uint64_t>(v);
}

constexpr uint32_t float_bits(float v) noexcept
{
    return std::bit_cast<uint32_t>(v);
}

// Store a uint64_t as host-endian bytes into a char buffer.
// At runtime this is std::memcpy; at compile time it's a byte loop that
// reproduces the same byte order so semantics match.
constexpr void store_u64_host(char* dst, uint64_t v) noexcept
{
    if (std::is_constant_evaluated()) {
        if constexpr (std::endian::native == std::endian::little) {
            for (int i = 0; i < 8; ++i) {
                dst[i] = static_cast<char>((v >> (i * 8)) & 0xff);
            }
        } else {
            for (int i = 0; i < 8; ++i) {
                dst[7 - i] = static_cast<char>((v >> (i * 8)) & 0xff);
            }
        }
    } else {
        std::memcpy(dst, &v, 8);
    }
}

constexpr void store_u32_host(char* dst, uint32_t v) noexcept
{
    if (std::is_constant_evaluated()) {
        if constexpr (std::endian::native == std::endian::little) {
            for (int i = 0; i < 4; ++i) {
                dst[i] = static_cast<char>((v >> (i * 8)) & 0xff);
            }
        } else {
            for (int i = 0; i < 4; ++i) {
                dst[3 - i] = static_cast<char>((v >> (i * 8)) & 0xff);
            }
        }
    } else {
        std::memcpy(dst, &v, 4);
    }
}

constexpr uint64_t load_u64_host(const char* src) noexcept
{
    if (std::is_constant_evaluated()) {
        uint64_t v = 0;
        if constexpr (std::endian::native == std::endian::little) {
            for (int i = 0; i < 8; ++i) {
                v |= static_cast<uint64_t>(static_cast<unsigned char>(src[i])) << (i * 8);
            }
        } else {
            for (int i = 0; i < 8; ++i) {
                v |= static_cast<uint64_t>(static_cast<unsigned char>(src[7 - i])) << (i * 8);
            }
        }
        return v;
    } else {
        uint64_t v;
        std::memcpy(&v, src, 8);
        return v;
    }
}

// Compile-time-known endianness; xjb's runtime check is defeated.
constexpr bool host_is_little_endian() noexcept
{
    return std::endian::native == std::endian::little;
}

// Inline-asm memory barrier — no-op at compile time, kept at runtime.
template<class T>
constexpr void asm_keep_in_register(T& x) noexcept
{
    if (!std::is_constant_evaluated()) {
#if defined(__GNUC__) || defined(__clang__)
        asm volatile("" : "+r"(x));
#endif
    }
}

}  // namespace xjb_cx

#endif
