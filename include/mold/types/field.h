#ifndef MOLD_TYPES_FIELD_H
#define MOLD_TYPES_FIELD_H

/**
 * @file
 * @brief Transparent wrapper associating a compile-time map key with a struct member.
 *
 * Format coverage of `field_t<Key, T>` (gated by
 * `MOLD_REFLECTION_FIELD_KEYS`):
 * - CBOR:        uses `Key` directly.
 * - MessagePack: uses `Key` directly.
 * - JSON:        always ignores `Key`; uses the reflected member name.
 */

#include <type_traits>
#include <bit>
#include "mold/refl/spec.h"
#include "mold/cbor/cbor_sink.h"
#include "mold/msgpack/msgpack_sink.h"

namespace mold {

/**
 * @brief Transparent wrapper carrying a compile-time CBOR map key.
 *
 * When CBOR serialization encounters a `field_t` member, it uses `Key` as
 * the map key instead of the member name string. JSON always ignores the
 * key and uses the reflected member name.
 *
 * @tparam Key Compile-time key value (integer, float, or structural type via `auto`)
 * @tparam T Wrapped value type
 */
template<auto Key, class T>
struct field_t {

    using value_type = T;

    static constexpr auto key = Key;

    T value{};

    constexpr field_t() = default;
    constexpr field_t(const T& v) : value(v) {}
    constexpr field_t(T&& v) : value(std::move(v)) {}

    constexpr operator T&()                 { return value; }
    constexpr operator const T&() const     { return value; }
    constexpr T& operator*()                { return value; }
    constexpr const T& operator*() const    { return value; }
};

namespace detail {

/**
 * @brief Detect `std::array` specializations for recursive key encoding.
 *
 */
template<class T>
struct is_std_array_impl : std::false_type {};

template<class V, size_t N>
struct is_std_array_impl<std::array<V, N>> : std::true_type {};

template<class T>
concept is_std_array = is_std_array_impl<std::remove_cvref_t<T>>::value;

/**
 * @brief Detect `std::array<char, N>` for CBOR text string encoding.
 *
 */
template<class T>
struct is_char_array_impl : std::false_type {};

template<size_t N>
struct is_char_array_impl<std::array<char, N>> : std::true_type {};

template<class T>
concept is_char_array = is_char_array_impl<std::remove_cvref_t<T>>::value;

/**
 * @brief Encoder tag for CBOR field-keys.
 *
 * Provides `static encode<Val>(W&)` that emits `Val` into a generic byte-writer
 * `W` using CBOR wire encoding. Supports integers, floating-point,
 * `std::array<char, N>` (text string), generic `std::array` (CBOR array with
 * each element recursively encoded), and enums.
 *
 * Used as a non-type template-class argument to the format-agnostic
 * `key_storage_t<Encoder, Key>` and `extract_key<Encoder, T>()`.
 */
struct cbor_encoder {
    template<auto Val, class W>
    static constexpr void encode(W& w)
    {
        using K = std::remove_cvref_t<decltype(Val)>;
        if constexpr (std::is_floating_point_v<K>) {
            if constexpr (sizeof(K) <= 4) {
                cbor_write_base(w,
                    uint8_t(+cbor_mt_t::simple | +cbor_simple_t::float32),
                    std::bit_cast<uint32_t>(float(Val)), 4);
            } else {
                cbor_write_base(w,
                    uint8_t(+cbor_mt_t::simple | +cbor_simple_t::float64),
                    std::bit_cast<uint64_t>(double(Val)), 8);
            }
        } else if constexpr (is_char_array<K>) {
            constexpr auto N = std::tuple_size_v<K>;
            constexpr auto text_len = (N > 0 && Val[N - 1] == '\0') ? N - 1 : N;
            cbor_write_head(w, +cbor_mt_t::text, text_len);
            for (size_t i = 0; i < text_len; ++i) {
                w.write_byte(static_cast<uint8_t>(Val[i]));
            }
        } else if constexpr (is_std_array<K>) {
            constexpr auto N = std::tuple_size_v<K>;
            cbor_write_head(w, +cbor_mt_t::arr, N);
            [&]<size_t... I>(std::index_sequence<I...>) {
                (encode<Val[I]>(w), ...);
            }(std::make_index_sequence<N>());
        } else if constexpr (is_enumeration<K>) {
            encode<+Val>(w);
        } else if constexpr (std::is_signed_v<K>) {
            cbor_write_sint(w, int64_t(Val));
        } else {
            cbor_write_uint(w, uint64_t(Val));
        }
    }
};

/**
 * @brief Encoder tag for MessagePack field-keys.
 *
 * MsgPack analogue of `cbor_encoder`. Same supported key shapes (integer /
 * floating / `std::array<char, N>` as str / `std::array` as array / enum).
 */
struct msgpack_encoder {
    template<auto Val, class W>
    static constexpr void encode(W& w)
    {
        using K = std::remove_cvref_t<decltype(Val)>;
        if constexpr (std::is_floating_point_v<K>) {
            if constexpr (sizeof(K) <= 4) {
                w.write_byte(0xca);
                msgpack_write_be(w, std::bit_cast<uint32_t>(float(Val)), 4);
            } else {
                w.write_byte(0xcb);
                msgpack_write_be(w, std::bit_cast<uint64_t>(double(Val)), 8);
            }
        } else if constexpr (is_char_array<K>) {
            constexpr auto N = std::tuple_size_v<K>;
            constexpr auto text_len = (N > 0 && Val[N - 1] == '\0') ? N - 1 : N;
            if constexpr (text_len <= 31) {
                w.write_byte(uint8_t(0xa0 | text_len));
            } else if constexpr (text_len <= 0xff) {
                w.write_byte(0xd9);
                w.write_byte(uint8_t(text_len));
            } else if constexpr (text_len <= 0xffff) {
                w.write_byte(0xda);
                msgpack_write_be(w, uint64_t(text_len), 2);
            } else {
                w.write_byte(0xdb);
                msgpack_write_be(w, uint64_t(text_len), 4);
            }
            for (size_t i = 0; i < text_len; ++i) {
                w.write_byte(static_cast<uint8_t>(Val[i]));
            }
        } else if constexpr (is_std_array<K>) {
            constexpr auto N = std::tuple_size_v<K>;
            if constexpr (N <= 15) {
                w.write_byte(uint8_t(0x90 | N));
            } else if constexpr (N <= 0xffff) {
                w.write_byte(0xdc);
                msgpack_write_be(w, uint64_t(N), 2);
            } else {
                w.write_byte(0xdd);
                msgpack_write_be(w, uint64_t(N), 4);
            }
            [&]<size_t... I>(std::index_sequence<I...>) {
                (encode<Val[I]>(w), ...);
            }(std::make_index_sequence<N>());
        } else if constexpr (is_enumeration<K>) {
            encode<+Val>(w);
        } else if constexpr (std::is_signed_v<K>) {
            msgpack_write_sint(w, int64_t(Val));
        } else {
            msgpack_write_uint(w, uint64_t(Val));
        }
    }
};

/**
 * @brief Concept: key shapes that have a sensible JSON-text encoding.
 *
 * Used to decide whether `extract_text_key` materializes a JSON key or returns
 * an empty view. Shapes outside this set (floats, structural arrays) keep the
 * field unreachable from JSON but remain usable from CBOR/MessagePack with
 * `MOLD_REFLECTION_FIELD_KEYS` enabled.
 */
template<class K>
concept is_json_name_supported =
    is_char_array<K> ||
    is_enumeration<K> ||
    std::is_integral_v<K>;

/**
 * @brief Encoder tag for JSON object-key text.
 *
 * Emits the wire-form characters that go inside the JSON string quotes (no
 * quoting, no escaping — supported key shapes produce safe ASCII). Shared
 * with CBOR/MessagePack as the runtime text fallback when `MOLD_REFLECTION_FIELD_KEYS`
 * is off. Supported shapes are constrained by `is_json_name_supported`.
 */
struct json_name_encoder {
    template<auto Val, class W>
    static constexpr void encode(W& w)
    {
        using K = std::remove_cvref_t<decltype(Val)>;
        if constexpr (is_char_array<K>) {
            constexpr auto N = std::tuple_size_v<K>;
            constexpr auto text_len = (N > 0 && Val[N - 1] == '\0') ? N - 1 : N;
            for (size_t i = 0; i < text_len; ++i) {
                w.write_byte(static_cast<uint8_t>(Val[i]));
            }
        } else if constexpr (is_enumeration<K>) {
            encode<+Val>(w);
        } else if constexpr (std::is_integral_v<K>) {
            using U = std::make_unsigned_t<K>;
            U v;
            if constexpr (std::is_signed_v<K>) {
                if (Val < 0) {
                    w.write_byte(uint8_t('-'));
                    v = U(0) - U(Val);
                } else {
                    v = U(Val);
                }
            } else {
                v = U(Val);
            }
            char buf[24];
            size_t n = 0;
            if (v == 0) {
                buf[n++] = '0';
            } else {
                while (v) {
                    buf[n++] = char('0' + v % 10);
                    v /= 10;
                }
            }
            for (size_t i = 0; i < n; ++i) {
                w.write_byte(static_cast<uint8_t>(buf[n - 1 - i]));
            }
        }
    }
};

/**
 * @brief Static storage for the format-encoded key of a compile-time value.
 *
 * Two-pass constexpr: first counts bytes via the encoder, then writes into an
 * exactly-sized array. One template handles all formats; the encoder tag
 * (e.g. `cbor_encoder`, `msgpack_encoder`, `json_name_encoder`) selects the
 * wire format. The `Byte` parameter selects the storage element type — use
 * `char` for text keys, `uint8_t` for binary keys.
 *
 * @tparam Encoder Encoder tag with `template<auto Val, class W> static encode(W&)`.
 * @tparam Key     Compile-time key value.
 * @tparam Byte    Storage element type (`uint8_t` or `char`).
 */
template<class Encoder, auto Key, class Byte = uint8_t>
struct key_storage_t {
    static constexpr size_t len = [] {
        struct counter_t {
            size_t n = 0;
            constexpr error_t write_byte(uint8_t) { 
                ++n; 
                return error_t::ok; 
            }
        } c;
        Encoder::template encode<Key>(c);
        return c.n;
    }();
    static constexpr auto encoded = [] {
        struct writer_t {
            std::array<Byte, len> data{};
            size_t pos = 0;
            constexpr error_t write_byte(uint8_t b) { 
                data[pos++] = static_cast<Byte>(b); 
                return error_t::ok; 
            }
        } w;
        Encoder::template encode<Key>(w);
        return w.data;
    }();
};

/**
 * @brief Detect whether a type is a `field_t` specialization.
 *
 */
template<class T>
struct is_field_impl : std::false_type {};

template<auto Key, class T>
struct is_field_impl<field_t<Key, T>> : std::true_type {};

}

/**
 * @brief True if `T` is a `field_t<Key, U>` specialization.
 *
 */
template<class T>
concept is_field = detail::is_field_impl<std::remove_cvref_t<T>>::value;

/**
 * @brief Strip `field_t` wrapper, returning the inner type (or `T` unchanged).
 *
 */
template<class T>
struct decay_field {
    using type = T;
};

template<auto Key, class T>
struct decay_field<field_t<Key, T>> {
    using type = T;
};

template<class T>
using decay_field_t = typename decay_field<std::remove_cvref_t<T>>::type;

/**
 * @brief Extract pre-encoded key bytes for a type using the given format encoder.
 *
 * Returns a span over the format-encoded key for `field_t` types, or an empty
 * span for non-field types. Single template covers every format — pass
 * `detail::cbor_encoder` / `detail::msgpack_encoder` to select.
 *
 * @tparam Encoder Encoder tag (see `detail::cbor_encoder`, `detail::msgpack_encoder`).
 * @tparam T       Type to inspect (may or may not be a `field_t`).
 * @return Span of format-encoded key bytes, or empty.
 */
template<class Encoder, class T>
constexpr std::span<const uint8_t> extract_key()
{
    if constexpr (is_field<T>) {
        constexpr auto& s = detail::key_storage_t<Encoder, std::remove_cvref_t<T>::key>::encoded;
        return {s.data(), s.size()};
    } else {
        return {};
    }
}

/**
 * @brief Extract pre-encoded JSON-text key for a `field_t` type.
 *
 * Returns a `std::string_view` over the chars that go inside JSON object-key
 * quotes (no quoting, no escaping). For non-`field_t` types, returns an empty
 * view — the caller is expected to fall back to the C++ member name.
 *
 * @tparam T Type to inspect (may or may not be a `field_t`).
 * @return  String view of pre-encoded JSON-text key bytes, or empty.
 */
template<class T>
constexpr std::string_view extract_text_key()
{
    if constexpr (is_field<T>) {
        using K = std::remove_cvref_t<decltype(std::remove_cvref_t<T>::key)>;
        if constexpr (detail::is_json_name_supported<K>) {
            constexpr auto& s = detail::key_storage_t<detail::json_name_encoder, std::remove_cvref_t<T>::key, char>::encoded;
            return {s.data(), s.size()};
        } else {
            return {};
        }
    } else {
        return {};
    }
}

/**
 * @brief Specialization for `field_t` - delegates everything to `spec_t<T>`.
 *
 */
template<auto Key, class T>
struct spec_t<field_t<Key, T>> {

    static constexpr json_type_t json_type = spec_t<T>::json_type;
    static constexpr cbor_type_t cbor_type = spec_t<T>::cbor_type;
    static constexpr bool write_null = spec_write_null_v<T>;

    static void read(field_t<Key, T>& out, const io_value_t& val)
        requires has_spec_read<T>
    {
        spec_t<T>::read(out.value, val);
    }

    static error_t emit(const field_t<Key, T>& in, const io_sink_t& sink)
        requires has_spec_emit<T>
    {
        return error_t(reinterpret_cast<uintptr_t>(spec_invoke_emit(in.value, sink)));
    }

    static void* prepare(field_t<Key, T>& out, size_t slot_idx)
        requires has_spec_prepare<T>
    {
        return spec_t<T>::prepare(out.value, slot_idx);
    }

    static void* next(const field_t<Key, T>& in, const void* prev)
        requires has_spec_next<T>
    {
        return spec_t<T>::next(in.value, prev);
    }

    static void* nullable(field_t<Key, T>& out, size_t slot_idx)
        requires has_spec_nullable<T>
    {
        return spec_t<T>::nullable(out.value, slot_idx);
    }
};

}

#endif
