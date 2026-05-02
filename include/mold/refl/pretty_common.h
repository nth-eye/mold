#ifndef MOLD_REFL_PRETTY_COMMON_H
#define MOLD_REFL_PRETTY_COMMON_H

/**
 * @file
 * @brief Shared helpers for the format-specific pretty printers in
 *        `cbor_debug.h` and `msgpack_debug.h`.
 *
 * The two debug pretty-printers have format-specific dispatch (CBOR's
 * mt/ai byte pair vs. MessagePack's single header byte), but all the
 * leaf actions are identical:
 *
 *   - format a `double` with NaN/Inf/-0.0 special cases,
 *   - emit a quoted, escape-aware string,
 *   - emit a `h'...'` hex byte sequence,
 *   - emit a definite-length array / map skeleton with indentation.
 *
 * The schema printers (`*_print_schema`) are also nearly identical
 * across formats; they're unified via a `Policy` template.
 */

#include <cmath>
#include <cctype>
#include "mold/util/sink.h"
#include "mold/refl/reflection.h"

namespace mold {

/**
 * @brief Emit a `double`, handling NaN, +/-Infinity, and -0.0 specially.
 *
 * Special cases (in order): NaN -> `"NaN"`, +Inf -> `"Infinity"`,
 * -Inf -> `"-Infinity"`, -0.0 -> `"-0.0"`. Anything else goes through
 * `sink_t::write_fmt_g` (`%g`).
 *
 * @param w   Sink to emit to.
 * @param val Floating-point value to format.
 * @return `error_t::ok` on success; sink errors propagate.
 */
inline error_t pretty_emit_floating(const sink_t& w, double val)
{
    if (std::isnan(val)) {
        return w.write_literal("NaN");
    }
    if (std::isinf(val)) {
        return w.write_literal(val > 0 ? "Infinity" : "-Infinity");
    }
    if (val == 0 && std::signbit(val)) {
        return w.write_literal("-0.0");
    }
    return w.write_fmt_g(val);
}

/**
 * @brief Emit a quoted string with `\"`, `\\`, and `\xHH` escaping.
 *
 * Reads `len` bytes starting at `ptr`. On success, advances `ptr` past the
 * consumed bytes. Output is wrapped in `"..."` quotes. Inside the quotes:
 * `"` becomes `\"`, `\` becomes `\\`, non-printable bytes become `\xHH`,
 * everything else is emitted verbatim.
 *
 * @param w   Sink to emit to.
 * @param ptr Source byte cursor (advanced by `len` on success).
 * @param end One past the last valid source byte.
 * @param len Number of bytes to read from `ptr`.
 * @return `error_t::ok` on success; `unexpected_eof` if `ptr + len > end`;
 *         sink errors propagate.
 */
inline error_t pretty_emit_string(const sink_t& w, const uint8_t*& ptr, const uint8_t* end, size_t len)
{
    if (ptr + len > end) {
        return error_t::unexpected_eof;
    }
    MOLD_TRY(w.write_byte('"'));
    for (size_t i = 0; i < len; ++i) {
        char c = char(ptr[i]);
        if (c == '"') {
            MOLD_TRY(w.write_literal("\\\""));
        } else if (c == '\\') {
            MOLD_TRY(w.write_literal("\\\\"));
        } else if (std::isprint(static_cast<unsigned char>(c))) {
            MOLD_TRY(w.write_byte(uint8_t(c)));
        } else {
            MOLD_TRY(w.write_vfmt("\\x%02x", (unsigned char) c));
        }
    }
    MOLD_TRY(w.write_byte('"'));
    ptr += len;
    return error_t::ok;
}

/**
 * @brief Emit a `h'XX...'` hex byte sequence.
 *
 * Reads `len` bytes starting at `ptr`. On success, advances `ptr` past the
 * consumed bytes. Each byte is rendered as two lowercase hex digits.
 *
 * @param w   Sink to emit to.
 * @param ptr Source byte cursor (advanced by `len` on success).
 * @param end One past the last valid source byte.
 * @param len Number of bytes to render.
 * @return `error_t::ok` on success; `unexpected_eof` if `ptr + len > end`;
 *         sink errors propagate.
 */
inline error_t pretty_emit_bytes(const sink_t& w, const uint8_t*& ptr, const uint8_t* end, size_t len)
{
    if (ptr + len > end) {
        return error_t::unexpected_eof;
    }
    MOLD_TRY(w.write_literal("h'"));
    for (size_t i = 0; i < len; ++i) {
        MOLD_TRY(w.write_vfmt("%02x", ptr[i]));
    }
    MOLD_TRY(w.write_byte('\''));
    ptr += len;
    return error_t::ok;
}

/**
 * @brief Function pointer matching the signature of `*_pretty_impl`.
 *
 * Both `cbor_pretty_impl` and `msgpack_pretty_impl` already have this exact
 * signature (modulo the byte-pointer typedef). Using a plain function pointer
 * (rather than a template-on-callable) keeps `pretty_emit_array_def` and
 * `pretty_emit_map_def` as __single__ instances in the binary, shared
 * across formats.
 *
 * Parameters of the pointed-to function:
 *   @param w             Sink to emit to.
 *   @param ptr           Source byte cursor (advanced past the consumed value).
 *   @param end           One past the last valid source byte.
 *   @param indent        Spaces per indentation level (0 = compact).
 *   @param depth         Current indentation depth.
 *   @param skip_leading  If `true`, skip the leading indent for this value
 *                        (used for map values that follow `: `).
 *   @return `error_t::ok` on success.
 */
using pretty_recurse_fn_t = error_t (*)(const sink_t& w, const uint8_t*& ptr, const uint8_t* end,
    int indent, int depth, bool skip_leading);

/**
 * @brief Emit a definite-length array `[ a, b, c ]`, recursing per element.
 *
 * Wraps `n` recursive calls to `recurse` between `[` and `]`, with `,`
 * separators and (when `indent > 0`) newlines + indentation. On entry,
 * `ptr` is expected to already be past the array header byte; `recurse`
 * advances `ptr` past each element it consumes.
 *
 * @param w       Sink to emit to.
 * @param ptr     Source byte cursor (advanced as elements are consumed).
 * @param end     One past the last valid source byte.
 * @param n       Number of elements to emit.
 * @param indent  Spaces per indentation level (0 = compact, no newlines).
 * @param depth   Current indentation depth.
 * @param recurse Recursive emit function for the format being printed.
 * @return `error_t::ok` on success; sink errors and recurse errors propagate.
 */
inline error_t pretty_emit_array_def(const sink_t& w, const uint8_t*& ptr, const uint8_t* end,
    size_t n, int indent, int depth, pretty_recurse_fn_t recurse)
{
    MOLD_TRY(w.write_byte('['));
    for (size_t i = 0; i < n; ++i) {
        if (i > 0) {
            MOLD_TRY(w.write_byte(','));
        }
        if (indent) {
            MOLD_TRY(w.write_byte('\n'));
        }
        MOLD_TRY(recurse(w, ptr, end, indent, depth + indent, false));
    }
    if (indent && n > 0) {
        MOLD_TRY(w.write_byte('\n'));
        MOLD_TRY(w.write_repeat(' ', depth));
    }
    MOLD_TRY(w.write_byte(']'));
    return error_t::ok;
}

/**
 * @brief Emit a definite-length map `{ k: v, ... }`.
 *
 * Wraps `n` key-value pairs between `{` and `}`. For each pair, `recurse`
 * is called twice: once for the key (`skip_leading = false`, takes the
 * leading indent), once for the value (`skip_leading = true`, sits
 * immediately after the `: ` separator).
 *
 * @param w       Sink to emit to.
 * @param ptr     Source byte cursor (advanced as pairs are consumed).
 * @param end     One past the last valid source byte.
 * @param n       Number of key-value pairs to emit.
 * @param indent  Spaces per indentation level (0 = compact, no newlines).
 * @param depth   Current indentation depth.
 * @param recurse Recursive emit function for the format being printed.
 * @return `error_t::ok` on success; sink errors and recurse errors propagate.
 */
inline error_t pretty_emit_map_def(const sink_t& w, const uint8_t*& ptr, const uint8_t* end,
    size_t n, int indent, int depth, pretty_recurse_fn_t recurse)
{
    MOLD_TRY(w.write_byte('{'));
    for (size_t i = 0; i < n; ++i) {
        if (i > 0) {
            MOLD_TRY(w.write_byte(','));
        }
        if (indent) {
            MOLD_TRY(w.write_byte('\n'));
        }
        MOLD_TRY(recurse(w, ptr, end, indent, depth + indent, false));
        MOLD_TRY(w.write_literal(indent ? ": " : ":"));
        MOLD_TRY(recurse(w, ptr, end, indent, depth + indent, true));
    }
    if (indent && n > 0) {
        MOLD_TRY(w.write_byte('\n'));
        MOLD_TRY(w.write_repeat(' ', depth));
    }
    MOLD_TRY(w.write_byte('}'));
    return error_t::ok;
}

/**
 * @brief Print the schema's accepted type set + nested members.
 *
 * Walks `refl`'s type bitmask and emits a human-readable description of
 * which JSON-like types are accepted at this position, recursing into
 * `members` for object/array nodes. `Policy` selects which format's type
 * bits and handler to read from the underlying `type_descriptor_t`.
 *
 * Output goes to `MOLD_PUTCHAR` via `MOLD_PRINT` -- this is a debug
 * helper, not a sink-based emitter.
 *
 * @tparam Policy Format selector. Must expose:
 *   - `static constexpr auto null_bit / boolean_bit / integer_bit /
 *      floating_bit / string_bit / bytes_bit / object_bit / array_bit`
 *      -- the format's type-mask bits (e.g. `cbor_type_t::null`).
 *   - `static bool has(const reflection_t&, decltype(null_bit))` --
 *      masked-bit test against the node's descriptor.
 *   - `static io_handler_t handler(const reflection_t&)` -- the
 *      format's handler from the node's descriptor.
 *
 * @param refl   Reflection node to print.
 * @param indent Spaces per indentation level (0 = compact, no newlines).
 * @param depth  Current indentation depth.
 */
template<class Policy>
inline void pretty_print_schema(const reflection_t& refl, int indent, int depth = 0)
{
    bool printed_any = false;
    auto print_sep = [&] {
        if (printed_any) {
            MOLD_PRINT(" | ");
        }
        printed_any = true;
    };
    if (Policy::has(refl, Policy::null_bit))     { print_sep(); MOLD_PRINT("null"); }
    if (Policy::has(refl, Policy::boolean_bit))  { print_sep(); MOLD_PRINT("bool"); }
    if (Policy::has(refl, Policy::integer_bit))  { print_sep(); MOLD_PRINT("int"); }
    if (Policy::has(refl, Policy::floating_bit)) { print_sep(); MOLD_PRINT("float"); }
    if (Policy::has(refl, Policy::string_bit))   { print_sep(); MOLD_PRINT("string"); }
    if (Policy::has(refl, Policy::bytes_bit))    { print_sep(); MOLD_PRINT("bytes"); }

    if (Policy::has(refl, Policy::object_bit)) {
        print_sep();
        MOLD_PRINT("{");
        if (indent) {
            MOLD_PRINT("\n");
        }
        for (size_t i = 0; i < refl.members.size(); ++i) {
            const auto& m = refl.members[i];
            print_indent(indent, depth + 1);
#if (MOLD_REFLECTION_DIAG_NAME_NEEDED)
            MOLD_PRINT("\"%.*s\":", int(m.diag_name.size()), m.diag_name.data());
#else
            MOLD_PRINT("\"\":");
#endif
            if (indent) {
                MOLD_PRINT(" ");
            }
            pretty_print_schema<Policy>(m, indent, depth + 1);
            if (i < refl.members.size() - 1) {
                MOLD_PRINT(",");
            }
            if (indent) {
                MOLD_PRINT("\n");
            }
        }
        print_indent(indent, depth);
        MOLD_PRINT("}");
    }
    if (Policy::has(refl, Policy::array_bit)) {
        print_sep();
        MOLD_PRINT("[");
        if (indent) {
            MOLD_PRINT("\n");
        }
        if (Policy::handler(refl)) { // homogeneous
            print_indent(indent, depth + 1);
            if (!refl.members.empty()) {
                pretty_print_schema<Policy>(refl.members[0], indent, depth + 1);
            } else {
                MOLD_PRINT("<missing>");
            }
            if (refl.element_count != reflection_t::dynamic_count) {
                MOLD_PRINT(" * %u", refl.element_count);
            } else {
                MOLD_PRINT(" * ...");
            }
            if (indent) {
                MOLD_PRINT("\n");
            }
        } else { // tuple
            for (size_t i = 0; i < refl.members.size(); ++i) {
                const auto& m = refl.members[i];
                print_indent(indent, depth + 1);
                pretty_print_schema<Policy>(m, indent, depth + 1);
                if (i < refl.members.size() - 1) {
                    MOLD_PRINT(",");
                }
                if (indent) {
                    MOLD_PRINT("\n");
                }
            }
        }
        print_indent(indent, depth);
        MOLD_PRINT("]");
    }
    if (!printed_any) {
        MOLD_PRINT("any");
    }
}

}

#endif
