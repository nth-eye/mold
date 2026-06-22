#ifndef MOLD_POSTCARD_PARSE_H
#define MOLD_POSTCARD_PARSE_H

/**
 * @file
 * @brief Reflection-driven (schema-driven) postcard deserialization.
 *
 * Postcard is non-self-describing, so decoding is a recursive descent over the
 * reflection tree rather than a token-driven state machine: the schema decides
 * what to read next. Structs/tuples/fixed-arrays read fields/elements in order
 * with no header; dynamic sequences read a varint count first; `Option<T>`
 * reads a 1-byte presence tag. Leaf scalars are decoded type-first through the
 * handler's `decode_value` event (see `postcard_spec.h`).
 */

#include "mold/refl/reflection.h"
#include "mold/types/vector.h"

namespace mold {

#if (MOLD_REFLECTION_POSTCARD_ENABLED)

/**
 * @brief Core postcard decode logic for one reflection node.
 *
 * @param cur Byte cursor (advanced as bytes are consumed)
 * @param refl Reflection info for the current node
 * @param base Pointer to the destination value
 * @return Error code
 */
MOLD_NOINLINE inline error_t postcard_read_impl(io_cursor_t& cur, const reflection_t* refl, void* base)
{
    if (!refl || !refl->desc) {
        return error_t::internal_logic_error;
    }
    io_handler_t handler = refl->desc->postcard_handler;
    postcard_type_t mask = refl->desc->postcard_type;

    // Option<T>: 1-byte presence tag, then (if present) the value.
    if (postcard_type_has(mask, postcard_type_t::null)) {
        uint8_t tag = 0;
        if (!postcard_read_byte(cur, tag)) {
            return cur.err;
        }
        if (tag == 0) {
            // None: clear any prior value so decode is deterministic regardless
            // of the destination's prior state (a null `previous_element` is the
            // reset signal; see `postcard_spec_t`'s `decode_value`).
            if (handler) {
                handler(io_type_t::decode_value, {.mptr = base, .previous_element = nullptr});
            }
            return error_t::ok;
        }
        if (tag > 1) {
            return error_t::handler_failure;
        }
        postcard_type_t inner_mask = mask & ~postcard_type_t::null;
        if (postcard_type_has(inner_mask, postcard_type_t::object) ||
            postcard_type_has(inner_mask, postcard_type_t::array))
        {
            if (!handler) {
                return error_t::internal_logic_error;
            }
            void* p = handler(io_type_t::visit_nullable, {.mptr = base, .slot_idx = 1});
            if (!p) {
                return error_t::handler_failure;
            }
            base = p;
            mask = inner_mask;
        } else {
            // Primitive inner: the optional's handler emplaces and reads the value.
            if (!handler) {
                return error_t::internal_logic_error;
            }
            auto err_ptr = handler(io_type_t::decode_value, {.mptr = base, .previous_element = &cur});
            if (err_ptr) {
                return error_t(reinterpret_cast<uintptr_t>(err_ptr));
            }
            return cur.err;
        }
    }

    // Struct: fields in declaration order, no header.
    if (postcard_type_has(mask, postcard_type_t::object)) {
        for (size_t i = 0; i < refl->members.size(); ++i) {
            const reflection_t& m = refl->members[i];
            MOLD_TRY(postcard_read_impl(cur, &m, static_cast<char*>(base) + m.offset));
        }
        return error_t::ok;
    }

    // Array: dynamic seq -> varint(count) + elements; fixed array / tuple -> known count.
    if (postcard_type_has(mask, postcard_type_t::array)) {
        if (handler) { // Homogeneous container
            if (refl->members.empty()) {
                MOLD_DEBUG_LOG("FAIL: Homogeneous array missing element reflection during postcard decode.");
                return error_t::internal_logic_error;
            }
            const reflection_t* elem = &refl->members[0];
            size_t count = 0;
            if (refl->element_count == reflection_t::dynamic_count) {
                uint64_t n = 0;
                if (!postcard_read_varint(cur, n, 64)) {
                    return cur.err;
                }
                count = size_t(n);
            } else {
                count = refl->element_count;
            }
            for (size_t i = 0; i < count; ++i) {
                void* slot = handler(io_type_t::prepare_value, {.mptr = base, .slot_idx = i});
                if (!slot) {
                    MOLD_DEBUG_LOG("FAIL: Container prepare returned null during postcard decode.");
                    return error_t::handler_failure;
                }
                MOLD_TRY(postcard_read_impl(cur, elem, slot));
            }
        } else { // Heterogeneous tuple
            for (size_t i = 0; i < refl->members.size(); ++i) {
                const reflection_t& m = refl->members[i];
                MOLD_TRY(postcard_read_impl(cur, &m, static_cast<char*>(base) + m.offset));
            }
        }
        return error_t::ok;
    }

    // Primitive leaf.
    if (!handler) {
        return error_t::internal_logic_error;
    }
    auto err_ptr = handler(io_type_t::decode_value, {.mptr = base, .previous_element = &cur});
    if (err_ptr) {
        return error_t(reinterpret_cast<uintptr_t>(err_ptr));
    }
    return cur.err;
}

/**
 * @brief Decode postcard bytes into an aggregate using its compile-time schema.
 *
 * @tparam T Aggregate type to populate
 * @param instance Target instance
 * @param data Postcard input; the consumed prefix is removed on return
 * @return `error_t::ok` on success, or a specific error code
 */
template<is_aggregate T>
error_t postcard_to(T& instance, std::span<const uint8_t>& data)
{
    io_cursor_t cur { 
        .ptr = data.data(), 
        .end = data.data() + data.size(), 
        .err = error_t::ok 
    };
    error_t status = postcard_read_impl(cur, &type_info_t<T>::self(), &instance);
    
    if (status == error_t::ok && cur.ptr != cur.end) {
        status = error_t::trailing_data;
    }
    size_t consumed = size_t(cur.ptr - data.data());
    data = data.subspan(consumed);
    return status;
}

#endif

}

#endif
