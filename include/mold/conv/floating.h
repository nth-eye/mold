#ifndef MOLD_CONV_FLOATING_H
#define MOLD_CONV_FLOATING_H

/**
 * @file
 * @brief IEEE-754 binary float <-> string conversion primitives.
 *
 * Format-agnostic: NaN, ±inf, ±0, and subnormals are passed through as
 * canonical decimal-or-special spellings produced by the underlying
 * algorithm. Format-specific policy (e.g. JSON's rejection of NaN/inf) is
 * the caller's responsibility.
 *
 * The compile-time `MOLD_FLOAT_CONVERSION_BACKEND` setting selects both
 * binary32 and binary64 conversion implementations. The fpfmt configurations
 * use native-precision fpfmt for decimal inputs of at most 19 significant
 * digits; longer inputs and special-value syntax use the shared Eisel-Lemire
 * parser to preserve the public correctly-rounded, arbitrary-length contract.
 */

#include <concepts>
#include <limits>
#include <span>
#include <string_view>
#include <system_error>
#include "mold/config.h"
#include "mold/util/error.h"
#include "mold/conv/xjb/impl.h"
#include "mold/conv/eisel_lemire/fast_float.hpp"

#if MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_FAST
#include "mold/conv/fpfmt/fpfmt_fast.h"
#elif MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_COMPACT
#include "mold/conv/fpfmt/fpfmt_compact.h"
#endif

namespace mold {

#if MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_FAST || \
    MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_COMPACT
namespace detail {

struct fpfmt_prefix_t {
    size_t length;
    uint64_t digits;
    int power;
    bool negative;
    bool compatible;
};

/**
 * @brief Scan and accumulate a decimal prefix for the selected fpfmt parser.
 *
 * Inputs with more than 19 significant digits deliberately return
 * `compatible == false`: correct rounding then requires an exact long-mantissa
 * slow path, which the shared Eisel-Lemire parser provides. Returning the
 * accumulated integer and decimal power avoids rescanning common inputs.
 */
constexpr fpfmt_prefix_t scan_fpfmt_prefix(std::string_view src)
{
    if (src.empty()) {
        return {};
    }

    const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t i = 0;
    bool negative = false;
    if (src[i] == '-') {
        negative = true;
        if (++i == src.size()) {
            return {};
        }
    }
    const size_t unsigned_offset = i;

    uint64_t digits = 0;
    size_t significant_digits = 0;
    size_t fractional_digits = 0;
    bool saw_digit = false;

    // Integer leading zeros are not significant.
    while (i < src.size() && src[i] == '0') {
        saw_digit = true;
        ++i;
    }
    while (i < src.size() && is_digit(src[i])) {
        saw_digit = true;
        if (significant_digits < 19) {
            digits = digits * 10 + uint64_t(src[i] - '0');
        }
        ++significant_digits;
        ++i;
    }

    if (i < src.size() && src[i] == '.') {
        ++i;
        // Fractional leading zeros affect the decimal power, not precision.
        if (digits == 0) {
            while (i < src.size() && src[i] == '0') {
                saw_digit = true;
                ++fractional_digits;
                ++i;
            }
        }
        while (i < src.size() && is_digit(src[i])) {
            saw_digit = true;
            if (significant_digits < 19) {
                digits = digits * 10 + uint64_t(src[i] - '0');
            }
            ++significant_digits;
            ++fractional_digits;
            ++i;
        }
    }
    if (!saw_digit) {
        return {};
    }

    int exponent = 0;
    bool exponent_negative = false;
    if (i < src.size() && (src[i] == 'e' || src[i] == 'E')) {
        const size_t exponent_mark = i++;
        if (i < src.size() && (src[i] == '+' || src[i] == '-')) {
            exponent_negative = src[i] == '-';
            ++i;
        }
        const size_t exponent_start = i;
        constexpr int k_exponent_saturation = 65536;
        while (i < src.size() && is_digit(src[i])) {
            const int digit = src[i] - '0';
            if (exponent < k_exponent_saturation) {
                if (exponent > (k_exponent_saturation - digit) / 10) {
                    exponent = k_exponent_saturation;
                } else {
                    exponent = exponent * 10 + digit;
                }
            }
            ++i;
        }
        if (i == exponent_start) {
            i = exponent_mark;
            exponent = 0;
            exponent_negative = false;
        }
    }

    // fpfmt uses signed-int counters internally. C++ guarantees INT_MAX is
    // at least 32767; larger prefixes take the exact long-input slow path.
    const bool counters_fit = i - unsigned_offset <= 32767;
    const bool compatible = counters_fit && significant_digits <= 19;
    int power = 0;
    if (compatible) {
        power = (exponent_negative ? -exponent : exponent) -
                int(fractional_digits);
    }
    return {i, digits, power, negative, compatible};
}

}    // namespace detail
#endif

/**
 * @brief Worst-case `to_chars` buffer size for floating-point `T`.
 *
 * Includes the largest finite spelling (sign + mantissa + exponent) and is
 * large enough for every special-value spelling produced by `to_chars`.
 *
 * @tparam T `float` or `double`
 * @return Maximum number of chars `to_chars` may write
 */
template<std::floating_point T>
constexpr size_t float_max_chars()
{
    static_assert(sizeof(T) == 4 || sizeof(T) == 8, "Only float and double are supported");
    if constexpr (sizeof(T) == 8) {
        // Stable public bound. It covers fpfmt's longest binary64 spelling
        // and xjb's 33-byte physical output-buffer requirement.
        return 33;
    } else {
        // Covers both native fpfmt and xjb binary32 output.
        return 17;
    }
}

/**
 * @brief Write `value` as shortest round-trip decimal chars starting at `dst`.
 *        
 * No checks. Writes forwards from `dst`. Caller must guarantee at least
 * `float_max_chars<T>()` bytes are writable from `dst`.
 *
 * @tparam T `float` or `double`
 * @param dst Output start pointer
 * @param value Value to format
 * @return Pointer one past the last written character
 */
template<std::floating_point T>
constexpr auto to_chars_unsafe(char* dst, T value)
{
    static_assert(sizeof(T) == 4 || sizeof(T) == 8, "Only float and double are supported");
#if MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_FAST
    return dst + fpfmt_fast::to_chars(value, dst);
#elif MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_COMPACT
    return dst + fpfmt_compact::to_chars(value, dst);
#else
    if constexpr (sizeof(T) == 8) {
        return mold::xjb::xjb64_comp(value, dst);
    } else {
        return mold::xjb::xjb32_comp(value, dst);
    }
#endif
}

/**
 * @brief Write `value` as shortest round-trip decimal chars into `dst`.
 *
 * On success `dst` is sliced past the written chars.
 *
 * @tparam T `float` or `double`
 * @param dst Output buffer; sliced past written chars on success
 * @param value Value to format
 * @return `error_t::ok` | `unexpected_eof`
 */
template<std::floating_point T>
constexpr error_t to_chars(std::span<char>& dst, T value)
{
    if (dst.size() < float_max_chars<T>()) {
        return error_t::unexpected_eof;
    }
    char* end = to_chars_unsafe(dst.data(), value);
    dst = dst.subspan(size_t(end - dst.data()));
    return error_t::ok;
}

/**
 * @brief Parse a `T` value from the start of `src`.
 *
 * Accepts decimal and scientific IEEE-754 spellings plus the special values
 * supported by Eisel-Lemire. On success `src` is advanced past the consumed
 * prefix.
 *
 * Selected fpfmt configurations use native binary32/binary64 fpfmt for
 * decimal prefixes with at most 19 significant digits. Longer significands
 * require exact digit comparison and use Eisel-Lemire's bigint slow path;
 * special-value syntax is also delegated to that shared lexical parser.
 * @tparam T `float` or `double`
 * @param out Parsed value
 * @param src Input view; advanced past consumed prefix on success
 * @return `error_t::ok` | `invalid_argument` | `value_overflow`
 */
template<std::floating_point T>
error_t to_floating(T& out, std::string_view& src)
{
    static_assert(sizeof(T) == 4 || sizeof(T) == 8, "Only float and double are supported");
    if (src.empty()) {
        return error_t::invalid_argument;
    }

#if MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_FAST || \
    MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_COMPACT
    const detail::fpfmt_prefix_t prefix = detail::scan_fpfmt_prefix(src);
    if (prefix.compatible) {
        T parsed = 0;
        if (prefix.digits != 0) {
#if MOLD_FLOAT_CONVERSION_BACKEND == MOLD_FLOAT_CONVERSION_BACKEND_FPFMT_FAST
            if constexpr (sizeof(T) == 8) {
                parsed = fpfmt_fast::parse(prefix.digits, prefix.power);
            } else {
                parsed = fpfmt_fast::parse32(prefix.digits, prefix.power);
            }
#else
            if constexpr (sizeof(T) == 8) {
                parsed = fpfmt_compact::parse(prefix.digits, prefix.power);
            } else {
                parsed = fpfmt_compact::parse32(prefix.digits, prefix.power);
            }
#endif
            if (parsed == std::numeric_limits<T>::infinity() || parsed == T(0)) {
                return error_t::value_overflow;
            }
        }
        if (prefix.negative) {
            parsed = -parsed;
        }
        out = parsed;
        src.remove_prefix(prefix.length);
        return error_t::ok;
    }
#endif

    auto r = mold::eisel_lemire::from_chars(src.data(), src.data() + src.size(), out);
    if (r.ec == std::errc::invalid_argument) {
        return error_t::invalid_argument;
    }
    if (r.ec == std::errc::result_out_of_range) {
        return error_t::value_overflow;
    }
    src.remove_prefix(size_t(r.ptr - src.data()));
    return error_t::ok;
}

}

#endif
