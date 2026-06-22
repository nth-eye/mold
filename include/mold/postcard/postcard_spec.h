#ifndef MOLD_POSTCARD_SPEC_H
#define MOLD_POSTCARD_SPEC_H

/**
 * @file
 * @brief Postcard adapter vtable and `postcard_spec_t<T>` auto-generated from `spec_t<T>`.
 *
 * Because postcard is non-self-describing, decoding is type-driven: the
 * type-instantiated handler reads the exact bytes for `T` from a cursor under
 * the `decode_value` event. Width-sensitive scalars (`u8`/`i8` raw, `f32`,
 * signed zigzag) are encoded/decoded here in one place via `postcard_emit_scalar`
 * / `postcard_decode_generic` rather than through the value-normalized
 * `io_sink_t`, which would lose width. Types whose byte framing is bespoke
 * (`uuid_t`, byte buffers) provide `postcard_read` / `postcard_emit`.
 *
 * Unlike CBOR/MessagePack, postcard never reuses the shared `spec_handler_t`
 * (that handler does not implement `decode_value`), so every postcard-capable
 * type gets its own `format_handler_fn`.
 */

#include <bit>
#include <optional>
#include <type_traits>
#include "mold/postcard/postcard_sink.h"
#include "mold/postcard/postcard_util.h"
#include "mold/refl/spec.h"

namespace mold {
namespace detail {

/**
 * @brief Vtable bridging `io_sink_t` to `postcard_sink_t` writers.
 *
 * Used by the generic `spec_t<T>::emit` path (bool, strings); width-sensitive
 * scalars bypass this and call `postcard_sink_t` directly.
 */
inline constexpr io_sink_t::vtable_t postcard_sink_vtable = {
    [](const void* p, bool v) {
        return static_cast<const postcard_sink_t*>(p)->write_bool(v);
    },
    [](const void* p, int64_t v) {
        return static_cast<const postcard_sink_t*>(p)->write_sint(v);
    },
    [](const void* p, uint64_t v) {
        return static_cast<const postcard_sink_t*>(p)->write_uint(v);
    },
    [](const void* p, double v) {
        return static_cast<const postcard_sink_t*>(p)->write_floating(v);
    },
    [](const void* p, std::string_view v) {
        return static_cast<const postcard_sink_t*>(p)->write_string(v);
    },
};

/**
 * @brief Strip a single `std::optional` wrapper (postcard-local).
 *
 * Defined here rather than reusing `decay_optional_t` because `reflection.h`
 * includes this header before `decay_optional_t` is declared. Only
 * `std::optional` is unwrapped; `nullable_t` scalars are not a postcard target.
 *
 * @tparam T Input type
 */
template<class T> struct pc_unwrap { using type = std::remove_cvref_t<T>; };
template<class T> struct pc_unwrap<std::optional<T>> { using type = std::remove_cvref_t<T>; };
template<class T> using pc_unwrap_t = typename pc_unwrap<std::remove_cvref_t<T>>::type;

/**
 * @brief Encode an `error_t` as the handler's `void*` return convention.
 *
 * @param e Error code
 * @return nullptr if ok, otherwise the error encoded in a pointer
 */
inline void* postcard_enc(error_t e)
{
    return e == error_t::ok ? nullptr : reinterpret_cast<void*>(static_cast<uintptr_t>(e));
}

}

/**
 * @brief Leaf scalar kinds postcard can encode/decode generically from the C++ type.
 *
 * @tparam V Unwrapped value type
 */
template<class V>
concept is_postcard_scalar =
    is_boolean<V> || is_integer<V> || is_floating<V> || is_enumeration<V> || is_string<V>;

/**
 * @brief Check whether `spec_t<T>` provides a postcard-native cursor read.
 *
 * @tparam T Value type
 */
template<class T>
concept has_spec_postcard_read = requires(T& t, io_cursor_t& c) { spec_t<T>::postcard_read(t, c); };

/**
 * @brief Check whether `spec_t<T>` provides a postcard-native emit.
 *
 * @tparam T Value type
 */
template<class T>
concept has_spec_postcard_emit = requires(const T& t, const postcard_sink_t& s) { spec_t<T>::postcard_emit(t, s); };

/**
 * @brief Call `spec_t<T>::postcard_read` and normalise the return to `void*`.
 *
 * @tparam T Value type
 * @param obj Target object to populate
 * @param cur Byte cursor
 * @return nullptr on success, encoded `error_t` on failure
 */
template<class T>
inline void* postcard_invoke_read(T& obj, io_cursor_t& cur)
{
    if constexpr (requires { { spec_t<T>::postcard_read(obj, cur) } -> std::convertible_to<error_t>; }) {
        return detail::postcard_enc(spec_t<T>::postcard_read(obj, cur));
    } else {
        spec_t<T>::postcard_read(obj, cur);
        return nullptr;
    }
}

/**
 * @brief Call `spec_t<T>::postcard_emit` and normalise the return to `void*`.
 *
 * @tparam T Value type
 * @param obj Source object
 * @param sink Output sink
 * @return nullptr on success, encoded `error_t` on failure
 */
template<class T>
inline void* postcard_invoke_emit(const T& obj, const postcard_sink_t& sink)
{
    if constexpr (requires { { spec_t<T>::postcard_emit(obj, sink) } -> std::convertible_to<error_t>; }) {
        return detail::postcard_enc(spec_t<T>::postcard_emit(obj, sink));
    } else {
        spec_t<T>::postcard_emit(obj, sink);
        return nullptr;
    }
}

/**
 * @brief Encode a width-sensitive scalar (integer/float/enum) to postcard bytes.
 *
 * `u8`/`i8` are raw single bytes; wider integers are LEB128 varints (signed
 * zigzagged); `f32`/`f64` are 4/8 little-endian bytes; enums encode as their
 * underlying integer.
 *
 * @tparam V Scalar type
 * @param v Value
 * @param s Output sink
 * @return `error_t::ok` on success
 */
template<class V>
error_t postcard_emit_scalar(const V& v, const postcard_sink_t& s)
{
    if constexpr (is_enumeration<V>) {
        using U = std::underlying_type_t<V>;
        return postcard_emit_scalar<U>(static_cast<U>(v), s);
    } else if constexpr (is_boolean<V>) {
        return s.write_bool(v);
    } else if constexpr (is_integer<V>) {
        if constexpr (sizeof(V) == 1) {
            return s.write_raw_byte(uint8_t(v));
        } else if constexpr (std::is_unsigned_v<V>) {
            return s.write_varint_u(uint64_t(v));
        } else {
            return s.write_varint_s(int64_t(v));
        }
    } else if constexpr (is_floating<V>) {
        if constexpr (sizeof(V) == 4) {
            return s.write_f32(float(v));
        } else {
            return s.write_f64(double(v));
        }
    } else {
        return error_t::handler_failure;
    }
}

/**
 * @brief Decode a leaf scalar from the cursor into a format-agnostic primitive.
 *
 * The resulting `primitive_t` is fed to the existing `spec_t<T>::read`, reusing
 * its range-checking (integers) and per-type storage (strings). `T` may be an
 * `std::optional` wrapper; the inner type drives the wire decoding.
 *
 * @tparam T Field type (possibly `std::optional`-wrapped)
 * @param cur Byte cursor
 * @return Decoded primitive; `cur.err` is set on failure
 */
template<class T>
constexpr primitive_t postcard_decode_generic(io_cursor_t& cur)
{
    using V = detail::pc_unwrap_t<T>;
    if constexpr (is_enumeration<V>) {
        return postcard_decode_generic<std::underlying_type_t<V>>(cur);
    } else if constexpr (is_boolean<V>) {
        uint8_t b = 0;
        if (!postcard_read_byte(cur, b)) {
            return primitive_t(format_t::postcard);
        }
        if (b > 1) {
            cur.err = error_t::handler_failure;
            return primitive_t(format_t::postcard);
        }
        return primitive_t(format_t::postcard, bool(b));
    } else if constexpr (is_integer<V>) {
        if constexpr (sizeof(V) == 1) {
            uint8_t b = 0;
            if (!postcard_read_byte(cur, b)) {
                return primitive_t(format_t::postcard);
            }
            if constexpr (std::is_unsigned_v<V>) {
                return primitive_t(format_t::postcard, uint64_t(b));
            } else {
                return primitive_t(format_t::postcard, int64_t(int8_t(b)));
            }
        } else {
            uint64_t u = 0;
            if (!postcard_read_varint(cur, u, sizeof(V) * 8u)) {
                return primitive_t(format_t::postcard);
            }
            if constexpr (std::is_unsigned_v<V>) {
                return primitive_t(format_t::postcard, u);
            } else {
                return primitive_t(format_t::postcard, postcard_unzigzag(u));
            }
        }
    } else if constexpr (is_floating<V>) {
        std::span<const uint8_t> b;
        if constexpr (sizeof(V) == 4) {
            if (!postcard_read_raw(cur, 4, b)) {
                return primitive_t(format_t::postcard);
            }
            uint32_t bits = uint32_t(b[0]) | (uint32_t(b[1]) << 8) |
                            (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
            return primitive_t(format_t::postcard, double(std::bit_cast<float>(bits)));
        } else {
            if (!postcard_read_raw(cur, 8, b)) {
                return primitive_t(format_t::postcard);
            }
            uint64_t bits = 0;
            for (int i = 0; i < 8; ++i) {
                bits |= uint64_t(b[size_t(i)]) << (8 * i);
            }
            return primitive_t(format_t::postcard, std::bit_cast<double>(bits));
        }
    } else if constexpr (is_string<V>) {
        uint64_t n = 0;
        if (!postcard_read_varint(cur, n, 64)) {
            return primitive_t(format_t::postcard);
        }
        std::span<const uint8_t> b;
        if (!postcard_read_raw(cur, size_t(n), b)) {
            return primitive_t(format_t::postcard);
        }
        return primitive_t(format_t::postcard,
            std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
    } else {
        cur.err = error_t::handler_failure;
        return primitive_t(format_t::postcard);
    }
}

/**
 * @brief Auto-generated postcard handler from `spec_t<T>`.
 *
 * @tparam T Value type
 */
template<class T>
struct postcard_spec_t {
private:
    using canonical = detail::io_canonical_t<T>;
    using value_t = detail::pc_unwrap_t<canonical>;

    static constexpr bool is_canonical_ = std::is_same_v<T, canonical>;

    static void* format_handler_fn(io_type_t type, io_data_t data)
    {
        switch (type)
        {
        case io_type_t::prepare_value:
            if constexpr (has_spec_prepare<canonical>) {
                return spec_t<canonical>::prepare(*static_cast<canonical*>(data.mptr), data.slot_idx);
            }
            return nullptr;

        case io_type_t::decode_value: {
            if (data.previous_element == nullptr) {
                // Reset signal (Option None): clear via a null primitive read.
                if constexpr (has_spec_read<canonical>) {
                    return spec_invoke_read(*static_cast<canonical*>(data.mptr), primitive_t(format_t::postcard));
                }
                return nullptr;
            }
            io_cursor_t& cur = *static_cast<io_cursor_t*>(const_cast<void*>(data.previous_element));
            if constexpr (has_spec_postcard_read<canonical>) {
                return postcard_invoke_read(*static_cast<canonical*>(data.mptr), cur);
            } else if constexpr (is_postcard_scalar<value_t> && has_spec_read<canonical>) {
                primitive_t v = postcard_decode_generic<canonical>(cur);
                if (cur.err != error_t::ok) {
                    return detail::postcard_enc(cur.err);
                }
                return spec_invoke_read(*static_cast<canonical*>(data.mptr), v);
            } else {
                return detail::postcard_enc(error_t::handler_failure);
            }
        }

        case io_type_t::emit_or_next:
            if constexpr (has_spec_postcard_emit<canonical>) {
                MOLD_ASSERT(data.io_sink);
                return postcard_invoke_emit(
                    *static_cast<const canonical*>(data.cptr),
                    *static_cast<const postcard_sink_t*>(data.io_sink->impl));
            } else if constexpr (is_integer<value_t> || is_floating<value_t> || is_enumeration<value_t>) {
                MOLD_ASSERT(data.io_sink);
                const auto& ps = *static_cast<const postcard_sink_t*>(data.io_sink->impl);
                if constexpr (is_optional<canonical>) {
                    const auto& o = *static_cast<const canonical*>(data.cptr);
                    if (o.has_value()) {
                        return detail::postcard_enc(postcard_emit_scalar<value_t>(*o, ps));
                    }
                    return nullptr;
                } else {
                    return detail::postcard_enc(postcard_emit_scalar<value_t>(*static_cast<const value_t*>(data.cptr), ps));
                }
            } else if constexpr (has_spec_emit<canonical>) {
                MOLD_ASSERT(data.io_sink);
                return spec_invoke_emit(*static_cast<const canonical*>(data.cptr), *data.io_sink);
            } else if constexpr (has_spec_next<canonical>) {
                return spec_t<canonical>::next(*static_cast<const canonical*>(data.cptr), data.previous_element);
            }
            return nullptr;

        case io_type_t::visit_nullable:
            if constexpr (has_spec_nullable<canonical>) {
                return spec_t<canonical>::nullable(*static_cast<canonical*>(data.mptr), data.slot_idx);
            }
            return nullptr;

        default:
            return nullptr;
        }
    }

    static constexpr bool has_any_ =
        has_spec_postcard_read<canonical> || has_spec_postcard_emit<canonical> ||
        has_spec_read<canonical>          || has_spec_emit<canonical>          ||
        has_spec_prepare<canonical>       || has_spec_next<canonical>          ||
        has_spec_nullable<canonical>;

public:
    static constexpr io_handler_t handler = [] {
        if constexpr (!is_canonical_) {
            return postcard_spec_t<canonical>::handler;
        } else if constexpr (has_any_) {
            return &format_handler_fn;
        } else {
            return io_handler_t(nullptr);
        }
    }();
    static constexpr postcard_type_t expected = postcard_type_t(+spec_t<T>::cbor_type);
};

}

#endif
