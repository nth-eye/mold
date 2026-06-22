#ifndef MOLD_POSTCARD_WRITE_H
#define MOLD_POSTCARD_WRITE_H

/**
 * @file
 * @brief Reflection-driven postcard serialization.
 *
 * Recursive walk over the reflection tree (mirroring `cbor_write_impl`) but
 * with postcard framing: structs/tuples/fixed-arrays emit fields/elements in
 * order with no header or keys; dynamic sequences are varint-length prefixed;
 * `Option<T>` always emits a 1-byte presence tag.
 */

#include "mold/refl/reflection.h"
#include "mold/types/vector.h"

namespace mold {

#if (MOLD_REFLECTION_POSTCARD_ENABLED)

/**
 * @brief Internal implementation of postcard encoding using reflection.
 *
 * @param w Postcard sink for output
 * @param refl Reflection info for the current value
 * @param base Pointer to the value
 * @return Error code
 */
MOLD_NOINLINE inline error_t postcard_write_impl(const postcard_sink_t& w, const reflection_t* refl, const void* base)
{
    if (!refl || !refl->desc) {
        return error_t::internal_logic_error;
    }
    io_handler_t handler = refl->desc->postcard_handler;
    postcard_type_t mask = refl->desc->postcard_type;

    // Option<T>: 1-byte presence tag, then (if present) the value.
    if (postcard_type_has(mask, postcard_type_t::null)) {
        void* inner = handler
            ? handler(io_type_t::visit_nullable, {.cptr = base, .slot_idx = 0})
            : nullptr;
        MOLD_TRY(w.write_byte(inner ? 1u : 0u));
        if (!inner) {
            return error_t::ok;
        }
        postcard_type_t inner_mask = mask & ~postcard_type_t::null;
        if (postcard_type_has(inner_mask, postcard_type_t::object) ||
            postcard_type_has(inner_mask, postcard_type_t::array))
        {
            // Structural inner: recurse on the materialized inner pointer.
            base = inner;
            mask = inner_mask;
        } else {
            // Primitive inner: the optional's handler unwraps and emits the value.
            io_sink_t sink{&detail::postcard_sink_vtable, &w};
            auto err_ptr = handler(io_type_t::emit_or_next, {.cptr = base, .io_sink = &sink});
            if (err_ptr) {
                return error_t(reinterpret_cast<uintptr_t>(err_ptr));
            }
            return error_t::ok;
        }
    }

    // Struct: fields in declaration order, no header, no keys.
    if (postcard_type_has(mask, postcard_type_t::object)) {
        for (size_t i = 0; i < refl->members.size(); ++i) {
            const reflection_t& m = refl->members[i];
            MOLD_TRY(postcard_write_impl(w, &m, static_cast<const char*>(base) + m.offset));
        }
        return error_t::ok;
    }

    // Array: dynamic seq -> varint(count) + elements; fixed array / tuple -> no count.
    if (postcard_type_has(mask, postcard_type_t::array)) {
        if (handler) { // Homogeneous container
            if (refl->members.empty()) {
                MOLD_DEBUG_LOG("FAIL: Homogeneous array missing element reflection during postcard encode.");
                return error_t::internal_logic_error;
            }
            size_t cnt = 0;
            io_data_t count_data {.cptr = base, .previous_element = nullptr};
            while (true) {
                count_data.previous_element = handler(io_type_t::emit_or_next, count_data);
                if (!count_data.previous_element) {
                    break;
                }
                ++cnt;
            }
            if (refl->element_count == reflection_t::dynamic_count) {
                MOLD_TRY(w.write_varint_u(cnt));
            } else if (refl->element_count != cnt) {
                MOLD_DEBUG_LOG("FAIL: Fixed array count mismatch during postcard encode.");
                return error_t::array_size_mismatch;
            }
            io_data_t ed {.cptr = base, .previous_element = nullptr};
            for (size_t i = 0; i < cnt; ++i) {
                ed.previous_element = handler(io_type_t::emit_or_next, ed);
                if (!ed.previous_element) {
                    break;
                }
                MOLD_TRY(postcard_write_impl(w, &refl->members[0], ed.previous_element));
            }
        } else { // Heterogeneous tuple
            for (size_t i = 0; i < refl->members.size(); ++i) {
                const reflection_t& m = refl->members[i];
                MOLD_TRY(postcard_write_impl(w, &m, static_cast<const char*>(base) + m.offset));
            }
        }
        return error_t::ok;
    }

    // Primitive leaf.
    MOLD_ASSERT(handler);
    if (!handler) {
        return error_t::internal_logic_error;
    }
    io_sink_t sink{&detail::postcard_sink_vtable, &w};
    auto err_ptr = handler(io_type_t::emit_or_next, {.cptr = base, .io_sink = &sink});
    if (err_ptr) {
        return error_t(reinterpret_cast<uintptr_t>(err_ptr));
    }
    return error_t::ok;
}

/**
 * @brief Encode an aggregate to postcard via a byte-sink callback.
 *
 * @tparam T Aggregate type
 * @param instance Instance to encode
 * @param sink_fn Callback to output a byte
 * @param user_ctx User context for the callback
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t postcard_from(const T& instance, sink_cb_t sink_fn, void* user_ctx)
{
    postcard_sink_t sink(sink_fn, user_ctx);
    return postcard_write_impl(sink, &type_info_t<T>::self(), &instance);
}

/**
 * @brief Encode an aggregate to postcard into a byte buffer.
 *
 * @tparam T Aggregate type
 * @param instance Instance to encode
 * @param buffer Output buffer (updated to the written portion)
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t postcard_from(const T& instance, std::span<uint8_t>& buffer)
{
    if (buffer.empty()) {
        return error_t::invalid_argument;
    }
    struct buffer_sink_state_t {
        uint8_t* pos;
        uint8_t* end;
    } sink_state {
        .pos = buffer.data(),
        .end = buffer.data() + buffer.size()
    };
    auto status = postcard_from(instance, [] (uint8_t b, void* p) {
        auto state = static_cast<buffer_sink_state_t*>(p);
        if (state->pos < state->end) {
            state->pos[0] = b;
            state->pos++;
            return true;
        }
        return false;
    }, &sink_state);

    buffer = {buffer.data(), sink_state.pos};
    return status;
}

/**
 * @brief Encode an aggregate to postcard into a fixed-size array.
 *
 * @tparam T Aggregate type
 * @tparam N Array size
 * @param instance Instance to encode
 * @param buffer Array buffer to write to
 * @param written_size Output parameter for the number of bytes written
 * @return Status of the encoding operation
 */
template<is_aggregate T, size_t N>
error_t postcard_from(const T& instance, std::array<uint8_t, N>& buffer, size_t& written_size)
{
    std::span<uint8_t> span = buffer;
    auto status = postcard_from(instance, span);
    written_size = span.size();
    return status;
}

#endif

}

#endif
