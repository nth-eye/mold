#ifndef MOLD_POSTCARD_UTIL_H
#define MOLD_POSTCARD_UTIL_H

/**
 * @file
 * @brief Postcard wire-format helpers: type bitmask, LEB128 varint + zigzag codec.
 *
 * Postcard is the non-self-describing serialization format from the Rust
 * embedded ecosystem (https://github.com/jamesmunns/postcard). Integers are
 * LEB128 varints (`u8`/`i8` are raw single bytes), signed integers are zigzag
 * encoded, floats are fixed little-endian, sequences/strings/bytes are
 * varint-length prefixed, and `Option<T>` is a 1-byte presence tag plus the
 * value. Structs/tuples/fixed-arrays carry no header - fields are concatenated
 * in declaration order.
 *
 * The codec is `error_t`-returning constexpr free functions over `mold`'s
 * `sink_t` writer and `io_cursor_t` reader, with careful decoder handling of
 * varint overflow/truncation and `INT_MIN` zigzag UB-avoidance.
 */

#include <cstdint>
#include <span>
#include "mold/util/error.h"
#include "mold/util/enum.h"
#include "mold/refl/io.h"

namespace mold {

/**
 * @brief Postcard schema-side type categories.
 *
 * Same bit layout as `cbor_type_t` so `postcard_spec_t<T>::expected` can be
 * derived directly from `spec_t<T>::cbor_type` (the categories are identical:
 * null / boolean / integer / floating / string / bytes / object / array).
 */
enum class postcard_type_t : uint8_t {
    null        = 1u << 0,
    boolean     = 1u << 1,
    integer     = 1u << 2,
    floating    = 1u << 3,
    string      = 1u << 4,
    bytes       = 1u << 5,
    object      = 1u << 6,  ///< Struct: fields concatenated in order, no header.
    array       = 1u << 7,  ///< Seq/tuple/fixed-array.
    primitive   = boolean | integer | floating | string | bytes,
};
MOLD_ENABLE_ENUM_BITWISE_OPERATORS(postcard_type_t)

/**
 * @brief Check if a postcard type bitmask contains a specific bit.
 *
 * @param type Type mask to test
 * @param mask Bit to look for
 * @return true if the bit is set
 */
constexpr bool postcard_type_has(postcard_type_t type, postcard_type_t mask)
{
    return static_cast<bool>(type & mask);
}

/**
 * @brief Zigzag-encode a signed integer to its unsigned varint form.
 *
 * Maps small-magnitude signed values to small unsigned values (-1 -> 1,
 * 1 -> 2, -2 -> 3, ...) so LEB128 stays compact for negatives. Casts to
 * unsigned before shifting to avoid signed-shift UB on `INT64_MIN`.
 *
 * @param v Signed value
 * @return Zigzag-encoded unsigned value
 */
constexpr uint64_t postcard_zigzag(int64_t v)
{
    return (uint64_t(v) << 1) ^ uint64_t(v >> 63);
}

/**
 * @brief Inverse of `postcard_zigzag`.
 *
 * @param u Zigzag-encoded unsigned value
 * @return Original signed value
 */
constexpr int64_t postcard_unzigzag(uint64_t u)
{
    return int64_t(u >> 1) ^ -int64_t(u & 1u);
}

/**
 * @brief Encode an unsigned integer as an LEB128 varint.
 *
 * @tparam W Type with `constexpr error_t write_byte(uint8_t)`
 * @param w Byte writer
 * @param v Value to encode
 * @return `error_t::ok` on success
 */
template<class W>
constexpr error_t postcard_write_varint(W& w, uint64_t v)
{
    while (v >= 0x80u) {
        MOLD_TRY(w.write_byte(uint8_t(v) | 0x80u));
        v >>= 7;
    }
    return w.write_byte(uint8_t(v));
}

/**
 * @brief Read a single raw byte from the cursor.
 *
 * @param cur Byte cursor (advanced on success)
 * @param out Destination byte
 * @return true on success, false on underflow (sets `cur.err`)
 */
constexpr bool postcard_read_byte(io_cursor_t& cur, uint8_t& out)
{
    if (cur.ptr >= cur.end) {
        cur.err = error_t::unexpected_eof;
        return false;
    }
    out = *cur.ptr++;
    return true;
}

/**
 * @brief Read an LEB128 varint bounded to `width_bits` significant bits.
 *
 * Rejects truncated varints (continuation bit set at end of buffer) and values
 * whose encoding exceeds the target width. Non-canonical encodings within the
 * width bound are accepted, matching the canonical Rust postcard decoder.
 *
 * @param cur Byte cursor (advanced on success)
 * @param out Decoded value
 * @param width_bits Target width in bits (16, 32, or 64)
 * @return true on success, false on underflow/overflow (sets `cur.err`)
 */
constexpr bool postcard_read_varint(io_cursor_t& cur, uint64_t& out, unsigned width_bits)
{
    uint64_t result = 0;
    unsigned shift = 0;
    while (true) {
        if (cur.ptr >= cur.end) {
            cur.err = error_t::unexpected_eof;
            return false;
        }
        const uint8_t b = *cur.ptr++;
        const uint64_t chunk = b & 0x7fu;
        if (shift >= width_bits) {
            if (chunk != 0) {
                cur.err = error_t::value_overflow;
                return false;
            }
        } else {
            if (shift + 7u > width_bits && (chunk >> (width_bits - shift)) != 0) {
                cur.err = error_t::value_overflow;
                return false;
            }
            result |= chunk << shift;
        }
        if (!(b & 0x80u)) {
            break;
        }
        shift += 7u;
        if (shift >= width_bits + 7u) {
            cur.err = error_t::value_overflow;
            return false;
        }
    }
    out = result;
    return true;
}

/**
 * @brief Read `n` raw bytes as a view into the cursor's buffer.
 *
 * @param cur Byte cursor (advanced on success)
 * @param n Number of bytes to view
 * @param out Destination span (points into the input buffer)
 * @return true on success, false on underflow (sets `cur.err`)
 */
constexpr bool postcard_read_raw(io_cursor_t& cur, size_t n, std::span<const uint8_t>& out)
{
    if (size_t(cur.end - cur.ptr) < n) {
        cur.err = error_t::unexpected_eof;
        return false;
    }
    out = std::span<const uint8_t>{cur.ptr, n};
    cur.ptr += n;
    return true;
}

}

#endif
