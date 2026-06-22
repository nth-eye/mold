#ifndef MOLD_TYPES_BYTES_H
#define MOLD_TYPES_BYTES_H

/**
 * @file
 * @brief Byte buffer helpers with base64 (JSON) / binary (CBOR/MessagePack) serialization.
 */

#include <span>
#include <algorithm>
#include "mold/refl/spec.h"
#include "mold/util/base64.h"

namespace mold {

/**
 * @brief Convenience alias for borrowed read-only bytes.
 *
 * Serializes as a base64 string in JSON and as a byte string in CBOR and
 * MessagePack. CBOR/MessagePack deserialization is zero-copy: the view points
 * into the input buffer. JSON deserialization is not supported for this type
 * because base64 decoding needs caller-provided writable storage.
 *
 * Users can write `std::span<const uint8_t>` directly; this alias only keeps
 * byte-oriented declarations short.
 */
using bytes_view_t = std::span<const uint8_t>;

/**
 * @brief Caller-owned mutable byte buffer with tracked used length.
 *
 * Serializes the first `len` bytes of `ptr`. Deserialization decodes/copies
 * into the `ptr`/`cap` buffer and updates `len`.
 */
struct bytes_buffer_t {

    constexpr bytes_buffer_t() = default;
    constexpr bytes_buffer_t(std::span<uint8_t> s)
        : ptr(s.data()), cap(s.size()) {}
    constexpr bytes_buffer_t(uint8_t* p, size_t n)
        : ptr(p), cap(n) {}

    constexpr std::span<const uint8_t> span() const
    {
        return {ptr, len};
    }

    constexpr size_t size() const
    {
        return len;
    }

    constexpr size_t capacity() const
    {
        return cap;
    }

    constexpr bool empty() const
    {
        return len == 0;
    }

    uint8_t* ptr = nullptr;
    size_t len = 0;
    size_t cap = 0;
};

/**
 * @brief Specialization for borrowed byte views (base64 in JSON, raw bytes in CBOR).
 *
 */
template<>
struct spec_t<bytes_view_t> {

#if (MOLD_REFLECTION_JSON_ENABLED)
    static constexpr json_type_t json_type = json_type_t::string;
#endif
    static constexpr cbor_type_t cbor_type = cbor_type_t::bytes;

#if (MOLD_REFLECTION_JSON_ENABLED)

    static error_t json_read(bytes_view_t& out, const json_primitive_t& val)
    {
        (void)out;
        (void)val;
        return error_t::handler_failure;
    }

    static error_t json_emit(const bytes_view_t& in, const json_sink_t& sink)
    {
        constexpr size_t chunk = 48;
        MOLD_TRY(sink.write_byte('"'));
        char buf[64];
        for (size_t i = 0; i < in.size(); i += chunk) {
            size_t n = std::min(chunk, in.size() - i);
            size_t written = base64_encode(in.data() + i, n, buf);
            MOLD_TRY(sink.write_str({buf, written}));
        }
        return sink.write_byte('"');
    }

#endif

    static error_t cbor_read(bytes_view_t& out, const cbor_primitive_t& val)
    {
        out = val.bytes();
        return error_t::ok;
    }

    static error_t cbor_emit(const bytes_view_t& in, const cbor_sink_t& sink)
    {
        return sink.write_data(in);
    }

#if (MOLD_REFLECTION_MSGPACK_ENABLED)

    static error_t msgpack_read(bytes_view_t& out, const msgpack_primitive_t& val)
    {
        out = val.bytes();
        return error_t::ok;
    }

    static error_t msgpack_emit(const bytes_view_t& in, const msgpack_sink_t& sink)
    {
        return sink.write_data(in);
    }

#endif

#if (MOLD_REFLECTION_POSTCARD_ENABLED)

    static error_t postcard_read(bytes_view_t& out, io_cursor_t& cur)
    {
        uint64_t n = 0;
        if (!postcard_read_varint(cur, n, 64)) {
            return cur.err;
        }
        std::span<const uint8_t> bytes;
        if (!postcard_read_raw(cur, size_t(n), bytes)) {
            return cur.err;
        }
        out = bytes;
        return error_t::ok;
    }

    static error_t postcard_emit(const bytes_view_t& in, const postcard_sink_t& sink)
    {
        return sink.write_bytes_prefixed(in);
    }

#endif
};

/**
 * @brief Specialization for `bytes_buffer_t` (base64 in JSON, raw bytes in CBOR).
 *
 */
template<>
struct spec_t<bytes_buffer_t> {

#if (MOLD_REFLECTION_JSON_ENABLED)
    static constexpr json_type_t json_type = json_type_t::string;
#endif
    static constexpr cbor_type_t cbor_type = cbor_type_t::bytes;

#if (MOLD_REFLECTION_JSON_ENABLED)

    static error_t json_read(bytes_buffer_t& out, const json_primitive_t& val)
    {
        std::string_view sv = val.string();
        size_t decoded_size = base64_decoded_size(sv);

        if (decoded_size == 0 && !sv.empty()) {
            return error_t::handler_failure;
        }
        if (decoded_size > out.cap) {
            return error_t::handler_failure;
        }
        size_t n = base64_decode(sv, out.ptr);

        if (n == 0 && !sv.empty()) {
            return error_t::handler_failure;
        }
        out.len = n;
        return error_t::ok;
    }

    static error_t json_emit(const bytes_buffer_t& in, const json_sink_t& sink)
    {
        constexpr size_t chunk = 48;
        MOLD_TRY(sink.write_byte('"'));
        char buf[64];
        auto bytes = in.span();
        for (size_t i = 0; i < bytes.size(); i += chunk) {
            size_t n = std::min(chunk, bytes.size() - i);
            size_t written = base64_encode(bytes.data() + i, n, buf);
            MOLD_TRY(sink.write_str({buf, written}));
        }
        return sink.write_byte('"');
    }

#endif

    static error_t cbor_read(bytes_buffer_t& out, const cbor_primitive_t& val)
    {
        auto bytes = val.bytes();
        if (bytes.size() > out.cap) {
            return error_t::handler_failure;
        }
        std::copy_n(bytes.data(), bytes.size(), out.ptr);
        out.len = bytes.size();
        return error_t::ok;
    }

    static error_t cbor_emit(const bytes_buffer_t& in, const cbor_sink_t& sink)
    {
        return sink.write_data(in.span());
    }

#if (MOLD_REFLECTION_MSGPACK_ENABLED)

    static error_t msgpack_read(bytes_buffer_t& out, const msgpack_primitive_t& val)
    {
        auto bytes = val.bytes();
        if (bytes.size() > out.cap) {
            return error_t::handler_failure;
        }
        std::copy_n(bytes.data(), bytes.size(), out.ptr);
        out.len = bytes.size();
        return error_t::ok;
    }

    static error_t msgpack_emit(const bytes_buffer_t& in, const msgpack_sink_t& sink)
    {
        return sink.write_data(in.span());
    }

#endif

#if (MOLD_REFLECTION_POSTCARD_ENABLED)

    static error_t postcard_read(bytes_buffer_t& out, io_cursor_t& cur)
    {
        uint64_t n = 0;
        if (!postcard_read_varint(cur, n, 64)) {
            return cur.err;
        }
        std::span<const uint8_t> bytes;
        if (!postcard_read_raw(cur, size_t(n), bytes)) {
            return cur.err;
        }
        if (bytes.size() > out.cap) {
            return error_t::handler_failure;
        }
        std::copy_n(bytes.data(), bytes.size(), out.ptr);
        out.len = bytes.size();
        return error_t::ok;
    }

    static error_t postcard_emit(const bytes_buffer_t& in, const postcard_sink_t& sink)
    {
        return sink.write_bytes_prefixed(in.span());
    }

#endif
};

/**
 * @brief In-place byte buffer of at most N bytes.
 *
 * Serializes as a base64 string in JSON and as a byte string in CBOR and MessagePack.
 *
 * @tparam N Maximum capacity in bytes
 */
template<size_t N>
struct bytes_t {

    constexpr bytes_t() = default;

    constexpr bytes_t(std::span<const uint8_t> s)
        : len(uint32_t(std::min(s.size(), N)))
    {
        std::copy_n(s.data(), len, data);
    }

    constexpr std::span<const uint8_t> span() const
    {
        return {data, len};
    }

    constexpr size_t size() const
    {
        return len;
    }

    constexpr size_t capacity() const
    {
        return N;
    }

    constexpr bool empty() const
    {
        return len == 0;
    }

    constexpr bool operator==(const bytes_t& o) const
    {
        if (len != o.len) {
            return false;
        }
        return std::equal(data, data + len, o.data);
    }

    uint8_t data[N] = {};
    uint32_t len = 0;
};

/**
 * @brief Specialization for `bytes_t` (base64 in JSON, raw bytes in CBOR).
 *
 * @tparam N Maximum capacity
 */
template<size_t N>
struct spec_t<bytes_t<N>> {

#if (MOLD_REFLECTION_JSON_ENABLED)
    static constexpr json_type_t json_type = json_type_t::string;
#endif
    static constexpr cbor_type_t cbor_type = cbor_type_t::bytes;

#if (MOLD_REFLECTION_JSON_ENABLED)

    static error_t json_read(bytes_t<N>& out, const json_primitive_t& val)
    {
        std::string_view sv = val.string();
        size_t decoded_size = base64_decoded_size(sv);
        if (decoded_size > N) {
            return error_t::handler_failure;
        }
        size_t n = base64_decode(sv, out.data);
        if (n == 0 && !sv.empty()) {
            return error_t::handler_failure;
        }
        out.len = uint32_t(n);
        return error_t::ok;
    }

    static error_t json_emit(const bytes_t<N>& in, const json_sink_t& sink)
    {
        char buf[base64_encoded_size(N)];
        size_t n = base64_encode(in.data, in.len, buf);
        return sink.write_escaped_string({buf, n});
    }

#endif

    static error_t cbor_read(bytes_t<N>& out, const cbor_primitive_t& val)
    {
        auto bytes = val.bytes();
        if (bytes.size() > N) {
            return error_t::handler_failure;
        }
        out.len = uint32_t(bytes.size());
        std::copy_n(bytes.data(), bytes.size(), out.data);
        return error_t::ok;
    }

    static error_t cbor_emit(const bytes_t<N>& in, const cbor_sink_t& sink)
    {
        return sink.write_data({in.data, in.len});
    }

#if (MOLD_REFLECTION_MSGPACK_ENABLED)

    static error_t msgpack_read(bytes_t<N>& out, const msgpack_primitive_t& val)
    {
        auto bytes = val.bytes();
        if (bytes.size() > N) {
            return error_t::handler_failure;
        }
        out.len = uint32_t(bytes.size());
        std::copy_n(bytes.data(), bytes.size(), out.data);
        return error_t::ok;
    }

    static error_t msgpack_emit(const bytes_t<N>& in, const msgpack_sink_t& sink)
    {
        return sink.write_data({in.data, in.len});
    }

#endif

#if (MOLD_REFLECTION_POSTCARD_ENABLED)

    static error_t postcard_read(bytes_t<N>& out, io_cursor_t& cur)
    {
        uint64_t n = 0;
        if (!postcard_read_varint(cur, n, 64)) {
            return cur.err;
        }
        std::span<const uint8_t> bytes;
        if (!postcard_read_raw(cur, size_t(n), bytes)) {
            return cur.err;
        }
        if (bytes.size() > N) {
            return error_t::handler_failure;
        }
        out.len = uint32_t(bytes.size());
        std::copy_n(bytes.data(), bytes.size(), out.data);
        return error_t::ok;
    }

    static error_t postcard_emit(const bytes_t<N>& in, const postcard_sink_t& sink)
    {
        return sink.write_bytes_prefixed({in.data, in.len});
    }

#endif
};

}

#endif
