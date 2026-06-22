#ifndef MOLD_POSTCARD_SINK_H
#define MOLD_POSTCARD_SINK_H

/**
 * @file
 * @brief Postcard encoding primitives and output sink.
 *
 * `postcard_sink_t` extends `sink_t` with width-aware postcard encoders. Width
 * matters in postcard: `u8`/`i8` are raw single bytes while `u16+`/`i16+` are
 * varints, and `f32`/`f64` are 4/8 little-endian bytes - distinctions the
 * value-normalized `io_sink_t` cannot make, so the postcard handler routes
 * integers/floats here directly with the concrete static type.
 */

#include <span>
#include <string_view>
#include "mold/util/sink.h"
#include "mold/conv/math.h"
#include "mold/postcard/postcard_util.h"

namespace mold {

/**
 * @brief Output sink for postcard encoding.
 *
 * The `write_uint`/`write_sint`/`write_floating`/`write_string` names mirror the
 * `io_sink_t` vtable so generic `spec_t<T>::emit` (bool, strings) can route
 * through the shared vtable; the `write_raw_byte`/`write_f32`/`write_varint_*`
 * methods are used by the postcard handler for width-sensitive scalars.
 */
struct postcard_sink_t : sink_t {

    using sink_t::sink_t;

    /**
     * @brief Write a single raw byte (`u8` / `i8`).
     *
     * @param b Byte to emit
     * @return `error_t::ok` on success
     */
    constexpr error_t write_raw_byte(uint8_t b) const
    {
        return write_byte(b);
    }

    /**
     * @brief Write a boolean as a single byte (0x00 / 0x01).
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_bool(bool v) const
    {
        return write_byte(v ? 1u : 0u);
    }

    /**
     * @brief Write an unsigned integer as an LEB128 varint.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_varint_u(uint64_t v) const
    {
        return postcard_write_varint(*this, v);
    }

    /**
     * @brief Write a signed integer as zigzag + LEB128 varint.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_varint_s(int64_t v) const
    {
        return postcard_write_varint(*this, postcard_zigzag(v));
    }

    /**
     * @brief Write a 32-bit float as 4 little-endian bytes.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_f32(float v) const
    {
        uint32_t bits = mold::math::fp32_bits(v);
        for (int i = 0; i < 4; ++i) {
            MOLD_TRY(write_byte(uint8_t(bits >> (8 * i))));
        }
        return error_t::ok;
    }

    /**
     * @brief Write a 64-bit float as 8 little-endian bytes.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_f64(double v) const
    {
        uint64_t bits = mold::math::fp64_bits(v);
        for (int i = 0; i < 8; ++i) {
            MOLD_TRY(write_byte(uint8_t(bits >> (8 * i))));
        }
        return error_t::ok;
    }

    /**
     * @brief Write raw bytes with no length prefix (fixed-size fields).
     *
     * @param data Bytes to emit
     * @return `error_t::ok` on success
     */
    constexpr error_t write_raw_bytes(std::span<const uint8_t> data) const
    {
        return write_bytes(data);
    }

    /**
     * @brief Write a byte sequence as varint(length) + raw bytes.
     *
     * @param data Bytes to emit
     * @return `error_t::ok` on success
     */
    constexpr error_t write_bytes_prefixed(std::span<const uint8_t> data) const
    {
        MOLD_TRY(write_varint_u(data.size()));
        return write_bytes(data);
    }

    // ---- io_sink_t vtable-facing names (generic emit path) ----

    /**
     * @brief Write an unsigned integer (varint). Mirrors `io_sink_t::write_uint`.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_uint(uint64_t v) const
    {
        return write_varint_u(v);
    }

    /**
     * @brief Write a signed integer (zigzag varint). Mirrors `io_sink_t::write_sint`.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_sint(int64_t v) const
    {
        return write_varint_s(v);
    }

    /**
     * @brief Write a double (8 LE bytes). Mirrors `io_sink_t::write_float`.
     *
     * @param v Value
     * @return `error_t::ok` on success
     */
    constexpr error_t write_floating(double v) const
    {
        return write_f64(v);
    }

    /**
     * @brief Write a string as varint(length) + UTF-8 bytes.
     *
     * @param sv String to emit
     * @return `error_t::ok` on success
     */
    constexpr error_t write_string(std::string_view sv) const
    {
        MOLD_TRY(write_varint_u(sv.size()));
        return write_str(sv);
    }
};

}

#endif
