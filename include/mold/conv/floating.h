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
 * Currently backed by the constexpr-friendly fork of the xjb shortest-
 * decimal algorithm (`mold/conv/xjb64/`). The wrapper API does not depend
 * on that choice and the backend may be swapped without breaking callers.
 */

#include <span>
#include <concepts>
#include "mold/util/error.h"

// xjb is vendored as-is. Suppress its warnings at the include site so the
// surrounding mold build stays clean.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wc++23-extensions"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "mold/conv/xjb64/impl.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace mold {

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
        // Longest double spelling: "-1.7976931348623157e+308" = 24 chars.
        // xjb requires buf >= 33 bytes; we honour that.
        return 33;
    } else {
        // Longest float spelling: "-3.4028235e+38" = 14 chars.
        // xjb requires buf >= 17 bytes.
        return 17;
    }
}

/**
 * @brief Write `value` as shortest round-trip decimal chars starting at `dst`.
 *        No checks.
 *
 * Writes forwards from `dst`. Caller must guarantee at least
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
    if constexpr (sizeof(T) == 8) {
        return xjb_cx_comp::xjb64_comp(value, dst);
    } else {
        return xjb_cx_comp::xjb32_comp(value, dst);
    }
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

}

#endif
