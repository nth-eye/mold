#ifndef MOLD_CONV_INTEGER_H
#define MOLD_CONV_INTEGER_H

/**
 * @file
 * @brief Integer <-> string conversion primitives.
 */

#include <cstdint>
#include <bit>
#include <span>
#include <limits>
#include <concepts>
#include <string_view>
#include <type_traits>
#include "mold/util/error.h"

namespace mold {
namespace detail {

/**
 * @brief Compile-time predicate: B is a power of two >= 2.
 *
 */
template<unsigned B>
concept is_pow2 = (B >= 2) && ((B & (B - 1)) == 0);

/**
 * @brief B has a base-specific optimal writer/parser (10 or a power of two)
 *
 */
template<unsigned B>
concept is_optimal_base = (B == 10) || is_pow2<B>;

inline constexpr char digits_lower[] = "0123456789abcdefghijklmnopqrstuvwxyz";
inline constexpr char digits_upper[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
inline constexpr char digits_100[] =
    "00010203040506070809"
    "10111213141516171819"
    "20212223242526272829"
    "30313233343536373839"
    "40414243444546474849"
    "50515253545556575859"
    "60616263646566676869"
    "70717273747576777879"
    "80818283848586878889"
    "90919293949596979899";

inline constexpr uint8_t ascii_to_digit[256] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
};

inline constexpr uint64_t pow10_table[20] = {
    1ull,                   10ull,                100ull,
    1000ull,                10000ull,             100000ull,
    1000000ull,             10000000ull,          100000000ull,
    1000000000ull,          10000000000ull,       100000000000ull,
    1000000000000ull,       10000000000000ull,    100000000000000ull,
    1000000000000000ull,    10000000000000000ull, 100000000000000000ull,
    1000000000000000000ull, 10000000000000000000ull,
};

/**
 * @brief True iff `base` is a valid radix for `to_chars` / `to_integer`.
 *
 * @param base Base
 * @return `true` if `base` ∈ [2, 36]
 */
constexpr bool valid_base(unsigned base)
{
    return base >= 2 && base <= 36;
}

/**
 * @brief Decimal digit count of `x`. Returns 1 for x == 0.
 *
 * @param x Value
 * @return Digit count (≥ 1)
 */
constexpr size_t uint_length_decimal(std::unsigned_integral auto x)
{
    if (x) {
        int bw = std::bit_width(x);
        int approx = (bw * 1233) >> 12;
        return size_t(approx) + (uint64_t(x) >= pow10_table[approx]);
    }
    return 1;
}

/**
 * @brief Digit count in a power-of-2 base.
 *
 * @tparam B Base, must be a power of two
 * @tparam T Integer type
 * @param x Value
 * @return Digit count (≥ 1)
 */
template<unsigned B, std::unsigned_integral T> requires is_pow2<B>
constexpr size_t uint_length_pow2(T x)
{
    constexpr int bits = std::countr_zero(B);
    int bw = std::bit_width(T(x | T(1)));
    return (bw + bits - 1) / bits;
}

/**
 * @brief Digit count for arbitrary base via comparison tree.
 *
 * @tparam T Integer type
 * @param x Value
 * @param base Base
 * @return Digit count (≥ 1)
 */
template<std::unsigned_integral T>
constexpr size_t uint_length_general(T x, unsigned base)
{
    size_t l = 1;
    const T b2 = T(base) * base;
    const T b3 = b2 * base;
    const T b4 = b3 * base;
    while (true) {
        if (x < base) return l;
        if (x < b2)   return l + 1;
        if (x < b3)   return l + 2;
        if (x < b4)   return l + 3;
        x /= b4;
        l += 4;
    }
}

/**
 * @brief Length dispatcher: select base-specific implementation.
 *
 * @param x Value
 * @param base Base in [2, 36]
 * @return Digit count (≥ 1)
 */
constexpr auto uint_length(std::unsigned_integral auto x, unsigned base)
{
    switch (base) {
        case 2:  return uint_length_pow2<2>(x);
        case 4:  return uint_length_pow2<4>(x);
        case 8:  return uint_length_pow2<8>(x);
        case 10: return uint_length_decimal(x);
        case 16: return uint_length_pow2<16>(x);
        case 32: return uint_length_pow2<32>(x);
        default: return uint_length_general(x, base);
    }
}

/**
 * @brief INT_MIN-safe magnitude of a signed integer.
 *
 * @tparam T Signed integer type
 * @param val Value
 * @return `|val|` computed in unsigned arithmetic
 */
template<std::signed_integral T>
constexpr auto abs_unsigned(T val)
{
    using U = std::make_unsigned_t<T>;
    return U(val < 0 ? U(0) - U(val) : U(val));
}

/**
 * @brief Split an integer into unsigned magnitude and sign flag.
 *
 * @tparam T Integer type
 * @param value Value
 * @return `{|value|, value < 0}`; `negative` is always false for unsigned `T`
 */
template<std::integral T>
constexpr auto magnitude(T value)
{
    using U = std::make_unsigned_t<T>;
    struct result_t { U mag; bool negative; };
    if constexpr (std::is_signed_v<T>) {
        return result_t{ abs_unsigned(value), value < 0 };
    } else {
        return result_t{ U(value), false };
    }
}

/**
 * @brief Write `val` backwards from `p` in base `B`. `p` is end-exclusive.
 *
 * @tparam B Base (10 or power of two)
 * @tparam U Uppercase letters for B > 10
 * @param p End-exclusive output pointer
 * @param val Value to format
 * @return Pointer to first written character
 */
template<unsigned B, bool U = false> requires is_optimal_base<B>
constexpr auto uint_str_optimal(char* p, std::unsigned_integral auto val)
{
    static_assert(B > 10 || !U, "Upper case only meaningful for bases > 10");
    if constexpr (B == 10) {
        while (val >= 100) {
            auto i = size_t(val % 100) * 2;
            val /= 100;
            *--p = digits_100[i + 1];
            *--p = digits_100[i];
        }
        auto i = size_t(val) * 2;
        *--p = digits_100[i + 1];
        if (val >= 10) {
            *--p = digits_100[i];
        }
    } else {
        constexpr int bits = std::countr_zero(B);
        constexpr unsigned mask = B - 1;
        do {
            if constexpr (B <= 8) {
                *--p = char('0' + (val & mask));
            } else {
                *--p = (U ? digits_upper : digits_lower)[val & mask];
            }
        } while (val >>= bits);
    }
    return p;
}

/**
 * @brief Write `val` backwards from `p` in arbitrary `base`.
 *
 * @tparam U Uppercase letters for base > 10
 * @param p End-exclusive output pointer
 * @param val Value to format
 * @param base Base in [2, 36]
 * @return Pointer to first written character
 */
template<bool U = false>
constexpr auto uint_str_general(char* p, std::unsigned_integral auto val, unsigned base)
{
    do {
        *--p = (U ? digits_upper : digits_lower)[val % base];
    } while (val /= base);
    return p;
}

/**
 * @brief Write dispatcher: select base-specific implementation.
 *
 * @tparam U Uppercase letters for base > 10
 * @param p End-exclusive output pointer
 * @param val Value to format
 * @param base Base in [2, 36]
 * @return Pointer to first written character
 */
template<bool U = false>
constexpr auto uint_str_select(char* p, std::unsigned_integral auto val, unsigned base)
{
    switch (base) {
        case 2:  return uint_str_optimal<2>(p, val);
        case 4:  return uint_str_optimal<4>(p, val);
        case 8:  return uint_str_optimal<8>(p, val);
        case 10: return uint_str_optimal<10>(p, val);
        case 16: return uint_str_optimal<16, U>(p, val);
        case 32: return uint_str_optimal<32, U>(p, val);
        default: return uint_str_general<U>(p, val, base);
    }
}

/**
 * @brief Skip remaining valid digits at `p` (used after overflow detection).
 *
 * @param p Begin pointer
 * @param end End-exclusive pointer
 * @param base Base in [2, 36]
 * @return End pointer (one past last digit, or first non-digit)
 */
constexpr auto skip_digits(const char* p, const char* end, unsigned base)
{
    for (; p != end; ++p) {
        if (ascii_to_digit[uint8_t(*p)] >= base) {
            break;
        }
    }
    return p;
}

/**
 * @brief Parse base-`B` integer from `[p, end)` into `out`. 
 *
 * Stops at first non-digit. Sets `overflow` if magnitude exceeds T.
 *
 * @tparam B Base (10 or power of two)
 * @tparam T Integer type
 * @param p Begin pointer
 * @param end End-exclusive pointer
 * @param out Parsed value
 * @param overflow Set true if magnitude exceeds T
 * @return End pointer (one past last consumed digit, or first non-digit)
 */
template<unsigned B, std::unsigned_integral T> requires is_optimal_base<B>
constexpr auto str_uint_optimal(const char* p, const char* end, T& out, bool& overflow)
{
    overflow = false;
    T res = 0;
    if constexpr (B == 10) {
        constexpr T limit = std::numeric_limits<T>::max();
        constexpr T limit_div = limit / 10;
        constexpr T limit_mod = limit % 10;
        for (; p != end; ++p) {
            unsigned c = unsigned(uint8_t(*p)) - unsigned('0');
            if (c >= 10) {
                break;
            }
            if (res > limit_div || (res == limit_div && T(c) > limit_mod)) {
                overflow = true;
                return skip_digits(p, end, B);
            }
            res = res * 10 + T(c);
        }
    } else {
        constexpr int bits = std::countr_zero(B);
        constexpr int max_bits = std::numeric_limits<T>::digits;
        constexpr T overflow_mask = (bits >= max_bits) ? T(0) : T(~T(0) << (max_bits - bits));
        for (; p != end; ++p) {
            uint8_t c = ascii_to_digit[uint8_t(*p)];
            if (c >= B) {
                break;
            }
            if (res & overflow_mask) {
                overflow = true;
                return skip_digits(p, end, B);
            }
            res = (res << bits) | T(c);
        }
    }
    out = res;
    return p;
}

/**
 * @brief Parse arbitrary-base integer from `[p, end)` into `out`.
 *
 * @tparam T Integer type
 * @param p Begin pointer
 * @param end End-exclusive pointer
 * @param out Parsed value
 * @param base Base in [2, 36]
 * @param overflow Set true if magnitude exceeds T
 * @return End pointer (one past last consumed digit, or first non-digit)
 */
template<std::unsigned_integral T>
constexpr auto str_uint_general(const char* p, const char* end, T& out, T base, bool& overflow)
{
    const T limit_div = std::numeric_limits<T>::max() / base;
    const T limit_mod = std::numeric_limits<T>::max() % base;
    T res = 0;
    overflow = false;
    for (; p != end; ++p) {
        T c = T(ascii_to_digit[uint8_t(*p)]);
        if (c >= base) {
            break;
        }
        if (res > limit_div || (res == limit_div && c > limit_mod)) {
            overflow = true;
            return skip_digits(p, end, unsigned(base));
        }
        res = res * base + c;
    }
    out = res;
    return p;
}

/**
 * @brief Parse dispatcher: select base-specific implementation.
 *
 * @tparam T Integer type
 * @param p Begin pointer
 * @param end End-exclusive pointer
 * @param out Parsed value
 * @param base Base in [2, 36]
 * @param overflow Set true if magnitude exceeds T
 * @return End pointer (one past last consumed digit, or first non-digit)
 */
template<std::unsigned_integral T>
constexpr auto str_uint_select(const char* p, const char* end, T& out, unsigned base, bool& overflow)
{
    switch (base) {
        case 2:  return str_uint_optimal<2>(p, end, out, overflow);
        case 4:  return str_uint_optimal<4>(p, end, out, overflow);
        case 8:  return str_uint_optimal<8>(p, end, out, overflow);
        case 10: return str_uint_optimal<10>(p, end, out, overflow);
        case 16: return str_uint_optimal<16>(p, end, out, overflow);
        case 32: return str_uint_optimal<32>(p, end, out, overflow);
        default: return str_uint_general(p, end, out, T(base), overflow);
    }
}

}

/**
 * @brief Exact char count `to_chars` would write for `value` in `base`.
 *
 * @tparam T Integer type
 * @param value Value
 * @param base Base in [2, 36]
 * @return Char count including sign for negative values
 */
template<std::integral T>
constexpr size_t int_length(T value, unsigned base = 10)
{
    auto m = detail::magnitude(value);
    return detail::uint_length(m.mag, base) + size_t(m.negative);
}

/**
 * @brief Worst-case `to_chars` buffer size for `T` in `base`.
 *
 * @tparam T Integer type
 * @param base Base in [2, 36]
 * @return Maximum number of chars `to_chars` may write (includes sign for signed `T`)
 */
template<std::integral T>
constexpr size_t int_max_chars(unsigned base = 10)
{
    constexpr T worst = std::is_signed_v<T>
        ? std::numeric_limits<T>::min()
        : std::numeric_limits<T>::max();
    return int_length(worst, base);
}

/**
 * @brief Parse a base-`base` integer prefix from `src` into `out`.
 *
 * Accepts optional leading `+` or `-`. Stops at the first non-digit.
 * On success `src` is advanced past the consumed digits.
 *
 * @tparam T Integer type
 * @param out Parsed value
 * @param src Input view; advanced past consumed prefix on success
 * @param base Base in [2, 36]
 * @return `error_t::ok` | `invalid_argument` | `value_overflow`
 */
template<std::integral T>
constexpr error_t to_integer(T& out, std::string_view& src, unsigned base = 10)
{
    using U = std::make_unsigned_t<T>;

    if (src.empty() || !detail::valid_base(base)) {
        return error_t::invalid_argument;
    }
    const char* p = src.data();
    const char* end = p + src.size();
    bool overflow = false;
    bool negative = false;
    U mag = 0;

    if (*p == '+') {
        ++p;
    } else if constexpr (std::is_signed_v<T>) {
        if (*p == '-') {
            negative = true;
            ++p;
        }
    }
    const char* digits_start = p;
    p = detail::str_uint_select(p, end, mag, base, overflow);

    if (p == digits_start) {
        return error_t::invalid_argument;
    }
    if (overflow) {
        return error_t::value_overflow;
    }
    if constexpr (std::is_signed_v<T>) {
        constexpr U pos_max = U(std::numeric_limits<T>::max());
        if (mag > pos_max + U(negative)) {
            return error_t::value_overflow;
        }
        out = negative ? T(U(0) - mag) : T(mag);
    } else {
        out = mag;
    }
    src.remove_prefix(size_t(p - src.data()));
    return error_t::ok;
}

/**
 * @brief Write `value` as base-`base` chars ending at `dst_end`. No checks.
 *
 * Writes backwards from `dst_end`. Caller must guarantee `base` is in [2, 36]
 * and at least `int_length(value, base)` bytes are writable below `dst_end`.
 *
 * @tparam Upper Uppercase letters for base > 10
 * @tparam T Integer type
 * @param dst_end One-past-last output pointer
 * @param value Value to format
 * @param base Base in [2, 36]
 * @return Pointer to the first written character
 */
template<bool Upper = false, std::integral T>
constexpr auto to_chars_unsafe(char* dst_end, T value, unsigned base = 10)
{
    auto m = detail::magnitude(value);
    auto p = detail::uint_str_select<Upper>(dst_end, m.mag, base);
    if (m.negative) {
        *--p = '-';
    }
    return p;
}

/**
 * @brief Write `value` as base-`base` chars into `dst`. Lowercase digits.
 *
 * On success `dst` is sliced past the written chars.
 *
 * @tparam T Integer type
 * @param dst Output buffer; sliced past written chars on success
 * @param value Value to format
 * @param base Base in [2, 36]
 * @return `error_t::ok` | `invalid_argument` | `unexpected_eof`
 */
template<std::integral T>
constexpr error_t to_chars(std::span<char>& dst, T value, unsigned base = 10)
{
    if (!detail::valid_base(base)) {
        return error_t::invalid_argument;
    }
    size_t need = int_length(value, base);

    if (need > dst.size()) {
        return error_t::unexpected_eof;
    }
    to_chars_unsafe(dst.data() + need, value, base);
    dst = dst.subspan(need);
    return error_t::ok;
}

}

#endif
