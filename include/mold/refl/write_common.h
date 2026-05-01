#ifndef MOLD_REFL_WRITE_COMMON_H
#define MOLD_REFL_WRITE_COMMON_H

/**
 * @file
 * @brief Shared template body for the binary (CBOR/MessagePack) writers.
 *
 * The two binary formats are structurally identical: nullable unwrap,
 * map header + fields, array header + elements, primitive emit. They
 * differ only in: handler/type members, null/array/map header writers,
 * sink vtable, and key emission (CBOR's `field_t` bypass).
 *
 * Each format provides a `Policy` struct exposing those hooks; the
 * shared `binary_write_impl<Policy>` body covers the rest.
 */

#include "mold/refl/reflection.h"

namespace mold {

template<class Policy>
MOLD_NOINLINE inline error_t binary_write_impl(const typename Policy::sink_t& w,
                                                const reflection_t* refl,
                                                const void* base);

/**
 * @brief Iterate object members, emit keys, and recurse into values.
 *
 * Skips fields that report null via `should_skip`.
 */
template<class Policy>
MOLD_NOINLINE inline error_t binary_write_fields_impl(const typename Policy::sink_t& w,
                                                      const reflection_t* refl,
                                                      const void* base)
{
    for (size_t i = 0; i < refl->members.size(); ++i) {
        const reflection_t& m = refl->members[i];
        if (should_skip(m, base, Policy::handler_member)) {
            continue;
        }
        MOLD_TRY(Policy::emit_key(w, m));
        MOLD_TRY(binary_write_impl<Policy>(w, &m, static_cast<const char*>(base) + m.offset));
    }
    return error_t::ok;
}

/**
 * @brief Format-agnostic body of the binary writers.
 *
 * Drives nullable unwrap, map / array headers, recursion, and primitive
 * emission via `Policy`. JSON has its own writer because it streams
 * separators rather than emitting a count up front.
 */
template<class Policy>
MOLD_NOINLINE inline error_t binary_write_impl(const typename Policy::sink_t& w,
                                                const reflection_t* refl,
                                                const void* base)
{
    using type_t = typename Policy::type_t;
    if (!refl) {
        return error_t::internal_logic_error;
    }
    io_handler_t handler = refl->*(Policy::handler_member);
    type_t type = refl->*(Policy::type_member);

    if (Policy::type_has(type, type_t::null)) {
        if (!handler ||
            !handler(io_type_t::visit_nullable, {.cptr = base, .slot_idx = 0}))
        {
            return Policy::write_null(w);
        }
    }
    if (Policy::type_has(type, type_t::object)) {
        size_t n = count_non_skipped(refl, base, Policy::handler_member);
        MOLD_TRY(Policy::write_map(w, n));
        return binary_write_fields_impl<Policy>(w, refl, base);
    }
    if (Policy::type_has(type, type_t::array)) {
        if (handler) { // Homogeneous
            if (refl->members.empty()) {
                MOLD_DEBUG_LOG("FAIL: Homogeneous array missing element reflection during encode.");
                return error_t::internal_logic_error;
            }
            size_t cnt = count_homogeneous_elements(handler, base);
            MOLD_TRY(Policy::write_array(w, cnt));
            io_data_t ed {.cptr = base, .previous_element = nullptr};
            for (size_t i = 0; i < cnt; ++i) {
                ed.previous_element = handler(io_type_t::emit_or_next, ed);
                if (!ed.previous_element) {
                    break;
                }
                MOLD_TRY(binary_write_impl<Policy>(w, &refl->members[0], ed.previous_element));
            }
            if (refl->element_count != reflection_t::dynamic_count &&
                refl->element_count != cnt)
            {
                MOLD_DEBUG_LOG("FAIL: Encoded homogeneous array '%s' count mismatch. Expected %u, wrote %zu.",
                    refl->name.data(), refl->element_count, cnt);
                return error_t::array_size_mismatch;
            }
        } else { // Tuple
            MOLD_TRY(Policy::write_array(w, refl->members.size()));
            for (size_t i = 0; i < refl->members.size(); ++i) {
                const reflection_t& m = refl->members[i];
                MOLD_TRY(binary_write_impl<Policy>(w, &m, static_cast<const char*>(base) + m.offset));
            }
        }
        return error_t::ok;
    }
    MOLD_ASSERT(handler);
    io_sink_t sink{Policy::sink_vtable(), &w};
    handler(io_type_t::emit_or_next, {.cptr = base, .io_sink = &sink});
    return error_t::ok;
}

}

#endif
