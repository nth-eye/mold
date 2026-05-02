#ifndef MOLD_CBOR_DEBUG_H
#define MOLD_CBOR_DEBUG_H

/**
 * @file
 * @brief Debug utilities for printing CBOR schemas and parsed data.
 */

#include "mold/refl/pretty_common.h"

namespace mold {

#if (MOLD_REFLECTION_CBOR_ENABLED)

/**
 * @brief Pretty-print policy for CBOR - selects `cbor_type_t` bits and the
 *        CBOR handler from the reflection node's descriptor.
 */
struct cbor_pretty_policy_t {

    static constexpr auto null_bit     = cbor_type_t::null;
    static constexpr auto boolean_bit  = cbor_type_t::boolean;
    static constexpr auto integer_bit  = cbor_type_t::integer;
    static constexpr auto floating_bit = cbor_type_t::floating;
    static constexpr auto string_bit   = cbor_type_t::string;
    static constexpr auto bytes_bit    = cbor_type_t::bytes;
    static constexpr auto object_bit   = cbor_type_t::object;
    static constexpr auto array_bit    = cbor_type_t::array;

    static bool has(const reflection_t& r, cbor_type_t bit)
    {
        return r.desc && cbor_type_has(r.desc->cbor_type, bit);
    }
    static io_handler_t handler(const reflection_t& r)
    {
        return r.desc ? r.desc->cbor_handler : nullptr;
    }
};

/**
 * @brief Print static schema definition (types and structure) for CBOR.
 *
 * @param refl Reflection info for the current node
 * @param indent Spaces per indentation level (0 = compact, no newlines)
 * @param depth Current indentation depth level
 */
MOLD_NOINLINE inline void cbor_print_schema(const reflection_t& refl, int indent, int depth = 0)
{
    pretty_print_schema<cbor_pretty_policy_t>(refl, indent, depth);
}

/**
 * @brief Serialize CBOR bytes to diagnostic notation.
 *
 * @param w Sink to write to
 * @param ptr Pointer to the current position in the data
 * @param end Pointer to the end of the data
 * @param indent Indentation level
 * @param depth Depth of the current node
 * @return error_t::ok on success
 */
MOLD_NOINLINE inline error_t cbor_pretty_impl(const sink_t& w, cbor_ptr_t& ptr, cbor_ptr_t end, int indent, int depth, bool skip_leading_indent = false)
{
    if (ptr >= end) {
        return error_t::unexpected_eof;
    }
    if (!skip_leading_indent) {
        MOLD_TRY(w.write_repeat(' ', depth));
    }
    uint8_t header = *ptr;
    uint8_t mt = header & 0xe0;
    uint8_t ai = header & 0x1f;
    ptr++;
    uint64_t val = ai;

    if (ai >= +cbor_ai_t::_1 && 
        ai <= +cbor_ai_t::_8) 
    {
        size_t len = 1 << (ai - +cbor_ai_t::_1);
        if (ptr + len > end) {
            return error_t::unexpected_eof;
        }
        val = 0;
        for (size_t i = 0; i < len; ++i) {
            val = (val << 8) | *ptr++;
        }
    } else if (ai > 27 && ai < 31) {
        MOLD_TRY(w.write_literal("<reserved-ai>"));
        return error_t::reserved_ai;
    }
    switch (mt)
    {
    case +cbor_mt_t::uint:
        MOLD_TRY(w.write_fmt_llu(val));
    break;
    case +cbor_mt_t::nint:
        MOLD_TRY(w.write_fmt_lld(~val));
    break;
    case +cbor_mt_t::data:
        if (ai == +cbor_ai_t::_indef) {
            MOLD_TRY(w.write_literal("(_ "));
            bool first = true;
            while (ptr < end && *ptr != 0xff) {
                if (!first) {
                    MOLD_TRY(w.write_literal(", "));
                }
                first = false;
                MOLD_TRY(cbor_pretty_impl(w, ptr, end, 0, 0));
            }
            if (ptr >= end) {
                return error_t::unexpected_eof;
            }
            ptr++; // skip break
            MOLD_TRY(w.write_byte(')'));
        } else {
            MOLD_TRY(pretty_emit_bytes(w, ptr, end, val));
        }
    break;
    case +cbor_mt_t::text:
        if (ai == +cbor_ai_t::_indef) {
            MOLD_TRY(w.write_literal("(_ "));
            bool first = true;
            while (ptr < end && *ptr != 0xff) {
                if (!first) {
                    MOLD_TRY(w.write_literal(", "));
                }
                first = false;
                MOLD_TRY(cbor_pretty_impl(w, ptr, end, 0, 0));
            }
            if (ptr >= end) {
                return error_t::unexpected_eof;
            }
            ptr++; // skip break
            MOLD_TRY(w.write_byte(')'));
        } else {
            MOLD_TRY(pretty_emit_string(w, ptr, end, val));
        }
    break;
    case +cbor_mt_t::arr: {
        if (ai == +cbor_ai_t::_indef) {
            MOLD_TRY(w.write_byte('['));
            MOLD_TRY(w.write_literal("_ "));
            bool first = true;
            while (1) {
                if (ptr < end && *ptr == 0xff) {
                    ptr++;
                    break;
                }
                if (ptr >= end) {
                    return error_t::unexpected_eof;
                }
                if (!first) {
                    MOLD_TRY(w.write_byte(','));
                }
                first = false;
                if (indent) {
                    MOLD_TRY(w.write_byte('\n'));
                }
                MOLD_TRY(cbor_pretty_impl(w, ptr, end, indent, depth + indent));
            }
            if (indent && !first) {
                MOLD_TRY(w.write_byte('\n'));
                MOLD_TRY(w.write_repeat(' ', depth));
            }
            MOLD_TRY(w.write_byte(']'));
        } else {
            MOLD_TRY(pretty_emit_array_def(w, ptr, end, val, indent, depth, &cbor_pretty_impl));
        }
    }
    break;
    case +cbor_mt_t::map: {
        if (ai == +cbor_ai_t::_indef) {
            MOLD_TRY(w.write_byte('{'));
            MOLD_TRY(w.write_literal("_ "));
            bool first = true;
            while (1) {
                if (ptr < end && *ptr == 0xff) {
                    ptr++;
                    break;
                }
                if (ptr >= end) {
                    return error_t::unexpected_eof;
                }
                if (!first) {
                    MOLD_TRY(w.write_byte(','));
                }
                first = false;
                if (indent) {
                    MOLD_TRY(w.write_byte('\n'));
                }
                MOLD_TRY(cbor_pretty_impl(w, ptr, end, indent, depth + indent));
                MOLD_TRY(w.write_literal(indent ? ": " : ":"));
                MOLD_TRY(cbor_pretty_impl(w, ptr, end, indent, depth + indent, true));
            }
            if (indent && !first) {
                MOLD_TRY(w.write_byte('\n'));
                MOLD_TRY(w.write_repeat(' ', depth));
            }
            MOLD_TRY(w.write_byte('}'));
        } else {
            MOLD_TRY(pretty_emit_map_def(w, ptr, end, val, indent, depth, &cbor_pretty_impl));
        }
    }
    break;
    case +cbor_mt_t::tag:
        MOLD_TRY(w.write_fmt_llu(val));
        MOLD_TRY(w.write_byte('('));
        MOLD_TRY(cbor_pretty_impl(w, ptr, end, 0, 0));
        MOLD_TRY(w.write_byte(')'));
    break;
    case +cbor_mt_t::simple:
        switch (ai)
        {
        case +cbor_simple_t::bool_false: MOLD_TRY(w.write_literal("false"));     break;
        case +cbor_simple_t::bool_true:  MOLD_TRY(w.write_literal("true"));      break;
        case +cbor_simple_t::null:       MOLD_TRY(w.write_literal("null"));      break;
        case +cbor_simple_t::undefined:  MOLD_TRY(w.write_literal("undefined")); break;
        case +cbor_simple_t::float16:    MOLD_TRY(pretty_emit_floating(w, uint_to_float(uint16_t(val)))); break;
        case +cbor_simple_t::float32:    MOLD_TRY(pretty_emit_floating(w, uint_to_float(uint32_t(val)))); break;
        case +cbor_simple_t::float64:    MOLD_TRY(pretty_emit_floating(w, uint_to_float(uint64_t(val)))); break;
        default:
            if (ai < 24 || ai > 31) {
                MOLD_TRY(w.write_literal("simple("));
                MOLD_TRY(w.write_fmt_llu(val));
                MOLD_TRY(w.write_byte(')'));
            } else {
                MOLD_TRY(w.write_literal("<illegal-simple>"));
            }
        break;
        }
    break;
    default:
        MOLD_TRY(w.write_literal("<unknown-mt>"));
        return error_t::internal_logic_error;
    }
    return error_t::ok;
}

/**
 * @brief Serialize CBOR bytes to diagnostic notation using callback.
 *
 * @param cbor CBOR byte data
 * @param sink_fn Callback to output bytes
 * @param user_ctx User context for the callback
 * @param indent Spaces per indentation level (0 for compact)
 * @return error_t::ok on success
 */
inline error_t cbor_pretty(std::span<const uint8_t> cbor, sink_cb_t sink_fn, void* user_ctx, int indent = 0)
{
    sink_t w(sink_fn, user_ctx);
    cbor_ptr_t ptr = cbor.data();
    cbor_ptr_t end = cbor.data() + cbor.size();
    while (ptr < end) {
        MOLD_TRY(cbor_pretty_impl(w, ptr, end, indent, 0));
        if (ptr < end) {
            MOLD_TRY(w.write_byte('\n'));
        }
    }
    return error_t::ok;
}

/**
 * @brief Serialize CBOR bytes to diagnostic notation to buffer.
 *
 * @param cbor CBOR byte data
 * @param buffer Output buffer (updated to reflect written portion)
 * @param indent Spaces per indentation level (0 for compact)
 * @return error_t::ok on success
 */
inline error_t cbor_pretty(std::span<const uint8_t> cbor, std::span<char>& buffer, int indent = 0)
{
    if (buffer.empty()) {
        return error_t::invalid_argument;
    }
    struct buffer_sink_state_t {
        char* pos;
        char* end;
    } sink_state {
        .pos = buffer.data(),
        .end = buffer.data() + buffer.size()
    };
    auto status = cbor_pretty(cbor, [] (uint8_t b, void* p) {
        auto state = static_cast<buffer_sink_state_t*>(p);
        if (state->pos < state->end) {
            state->pos[0] = b;
            state->pos++;
            return true;
        }
        return false;
    }, &sink_state, indent);

    if (status == error_t::ok) {
        size_t written = sink_state.pos - buffer.data();
        buffer = buffer.subspan(0, written);
    }
    return status;
}

#if (MOLD_PRINT_ENABLED)

/**
 * @brief Wrapper for `cbor_pretty` to send output via `MOLD_PUTCHAR`.
 *
 * @param cbor CBOR byte data
 * @param indent Spaces per indentation level (0 for compact)
 * @return error_t::ok on success
 */
inline error_t cbor_pretty(std::span<const uint8_t> cbor, int indent = 0)
{
    return cbor_pretty(cbor, [] (uint8_t b, void*) {
        return MOLD_PUTCHAR(b) != EOF;
    }, nullptr, indent);
}

#endif

#endif

}

#endif
