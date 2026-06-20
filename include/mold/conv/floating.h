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

#include <concepts>
#include <span>
#include <string_view>
#include <system_error>
#include "mold/util/error.h"
#include "mold/conv/xjb/impl.h"
#include "mold/conv/eisel_lemire/fast_float.hpp"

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
    if constexpr (sizeof(T) == 8) {
        return mold::xjb::xjb64_comp(value, dst);
    } else {
        return mold::xjb::xjb32_comp(value, dst);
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

/**
 * @brief Parse a `T` value from the start of `src`.
 *
 * Accepts decimal and scientific (and hex via `0x`-prefix) IEEE-754 spellings.
 * On success `src` is advanced past the consumed prefix.
 *
 * Backed by the Eisel-Lemire algorithm (`mold/conv/eisel_lemire/`).
 *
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
