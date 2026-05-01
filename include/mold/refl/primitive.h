#ifndef MOLD_REFL_PRIMITIVE_H
#define MOLD_REFL_PRIMITIVE_H

/**
 * @file
 * @brief Format-agnostic primitive value carrier shared by JSON/CBOR/MessagePack.
 *
 * Frame 2 of the refactor: replaces the three near-identical
 * `json_primitive_t` / `cbor_primitive_t` / `msgpack_primitive_t` types
 * with a single `primitive_t` carrying a `format_t` tag. Eliminates the
 * `io_value_t` vtable layer (each format had a distinct vtable shimming
 * its primitive into a uniform interface; with one primitive type, the
 * shim is unnecessary).
 */

#include <cstdint>
#include <span>
#include <string_view>
#include <cmath>
#include "mold/util/concepts.h"

namespace mold {

/**
 * @brief Source format that produced a parsed primitive value.
 */
enum class format_t : uint8_t {
    json,
    cbor,
    msgpack,
};

/**
 * @brief Concrete kind of a parsed primitive value.
 *
 * One value at a time — never composed. Distinct from the schema-side
 * `*_type_t` bitmask (which encodes "expected types" and may compose
 * `T | null` for nullable fields).
 */
enum class kind_t : uint8_t {
    null,
    boolean,
    uinteger,   ///< Unsigned wire form (CBOR mt=0, MsgPack positive fixint, JSON `N`).
    integer,    ///< Signed wire form (CBOR mt=1, MsgPack negative fixint, JSON `-N`).
    floating,
    string,
    bytes,      ///< CBOR/MessagePack only (JSON parsers never produce this kind).
};

/**
 * @brief Format-agnostic decoded primitive value.
 *
 * Tagged union of `bool`, `int64_t`, `uint64_t`, `double`, `string_view`,
 * `span<const uint8_t>` plus a `format_t` source tag and a `kind_t` value
 * tag. The format tag survives parsing so that types whose wire shape
 * differs by format (e.g. `uuid_t` is hex-string in JSON and 16 bytes in
 * CBOR/MessagePack) can dispatch on it inside their `read` implementation.
 */
struct primitive_t {
    constexpr primitive_t() : kind_{kind_t::null}, fmt_{format_t::json} {}
    constexpr primitive_t(format_t f) : kind_{kind_t::null}, fmt_{f} {}
    constexpr primitive_t(format_t f, is_boolean auto v) : boolean_{v}, kind_{kind_t::boolean}, fmt_{f} {}
    constexpr primitive_t(format_t f, int64_t v) : integer_{v}, kind_{kind_t::integer}, fmt_{f} {}
    constexpr primitive_t(format_t f, uint64_t v) : uinteger_{v}, kind_{kind_t::uinteger}, fmt_{f} {}
    constexpr primitive_t(format_t f, is_floating auto v) : floating_{double(v)}, kind_{kind_t::floating}, fmt_{f} {}
    constexpr primitive_t(format_t f, std::string_view v) : string_{v}, kind_{kind_t::string}, fmt_{f} {}
    constexpr primitive_t(format_t f, std::span<const uint8_t> v) : bytes_{v}, kind_{kind_t::bytes}, fmt_{f} {}

    constexpr format_t fmt() const  { return fmt_; }
    constexpr kind_t kind() const   { return kind_; }
    constexpr bool null() const     { return kind_ == kind_t::null; }
    constexpr bool is(kind_t k) const { return kind_ == k; }

    constexpr bool boolean() const  { return boolean_; }
    constexpr int64_t integer() const  { return kind_ == kind_t::uinteger ? int64_t(uinteger_) : integer_; }
    constexpr uint64_t uinteger() const { return kind_ == kind_t::uinteger ? uinteger_ : uint64_t(integer_); }
    constexpr bool negative_integer() const { return kind_ == kind_t::integer && integer_ < 0; }
    constexpr bool unsigned_integer() const { return kind_ == kind_t::uinteger; }
    constexpr double floating() const { return floating_; }
    constexpr std::string_view string() const { return string_; }
    constexpr std::span<const uint8_t> bytes() const { return bytes_; }
    constexpr double number() const
    {
        if (kind_ == kind_t::integer)  return double(integer_);
        if (kind_ == kind_t::uinteger) return double(uinteger_);
        return floating_;
    }

private:
    union {
        bool boolean_;
        int64_t integer_;
        uint64_t uinteger_;
        double floating_;
        std::string_view string_;
        std::span<const uint8_t> bytes_;
    };
    kind_t kind_;
    format_t fmt_;
};

}

#endif
