#ifndef MOLD_CBOR_WRITE_H
#define MOLD_CBOR_WRITE_H

/**
 * @file
 * @brief Reflection-driven CBOR serialization.
 */

#include "mold/refl/write_common.h"
#include "mold/types/vector.h"

namespace mold {

#if (MOLD_REFLECTION_CBOR_ENABLED)

/**
 * @brief CBOR write policy for the shared binary write template.
 *
 */
struct cbor_write_policy_t {
    using sink_t = cbor_sink_t;
    using type_t = cbor_type_t;
    static constexpr io_handler_t reflection_t::* handler_member = &reflection_t::cbor_handler;
    static constexpr type_t reflection_t::* type_member = &reflection_t::cbor_type;
    static bool type_has(type_t mask, type_t bit) { return cbor_type_has(mask, bit); }
    static const io_sink_t::vtable_t* sink_vtable() { return &detail::cbor_sink_vtable; }
    static error_t write_null(const sink_t& w) { return w.write_null(); }
    static error_t write_map(const sink_t& w, size_t n) { return w.write_map(n); }
    static error_t write_array(const sink_t& w, size_t n) { return w.write_array(n); }
    static error_t emit_key(const sink_t& w, const reflection_t& m)
    {
#if (MOLD_REFLECTION_CBOR_FIELD_KEYS)
        if (!m.cbor_key.empty()) {
            return w.write_bytes(m.cbor_key);
        }
#endif
#if (MOLD_REFLECTION_NAME_NEEDED)
        return w.write_text(m.name);
#else
        return error_t::ok;
#endif
    }
};

inline error_t cbor_write_impl(const cbor_sink_t& w, const reflection_t* refl, const void* base)
{
    return binary_write_impl<cbor_write_policy_t>(w, refl, base);
}

inline error_t cbor_write_fields_impl(const cbor_sink_t& w, const reflection_t* refl, const void* base)
{
    return binary_write_fields_impl<cbor_write_policy_t>(w, refl, base);
}

/**
 * @brief Encode only the key-value pairs of a struct (no map header).
 *
 * Use with `cbor_sink_t::write_indef_map()` / `write_break()` for
 * incremental map composition from multiple structs.
 *
 * @tparam T Aggregate type
 * @param instance Instance of the aggregate
 * @param sink_fn Callback to output byte
 * @param user_ctx User context for the callback
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t cbor_from_fields(const T& instance, sink_cb_t sink_fn, void* user_ctx)
{
    cbor_sink_t sink(sink_fn, user_ctx);
    return cbor_write_fields_impl(sink, &type_info_t<T>::self(), &instance);
}

/**
 * @brief Basic encoding function to send output using a callback with context.
 * 
 * @tparam T Aggregate type
 * @param instance Instance of the aggregate
 * @param sink_fn Callback to output byte
 * @param user_ctx User context for the callback
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t cbor_from(const T& instance, sink_cb_t sink_fn, void* user_ctx)
{
    cbor_sink_t sink(sink_fn, user_ctx);
    error_t status = cbor_write_impl(sink, &type_info_t<T>::self(), &instance);
    return status;
}

/**
 * @brief Wrapper for `cbor_from` to write output to buffer.
 * 
 * @tparam T Aggregate type
 * @param instance Instance of the aggregate
 * @param buffer Buffer to write output to (updated to reflect written portion)
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t cbor_from(const T& instance, std::span<uint8_t>& buffer)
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
    auto status = cbor_from(instance, [] (uint8_t b, void* p) {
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
 * @brief Wrapper for `cbor_from` to write to a fixed-size array.
 * 
 * @tparam T Aggregate type
 * @tparam N Array size
 * @param instance Instance of the aggregate
 * @param buffer Array buffer to write to
 * @param written_size Output parameter for number of bytes written
 * @return Status of the encoding operation
 */
template<is_aggregate T, size_t N>
error_t cbor_from(const T& instance, std::array<uint8_t, N>& buffer, size_t& written_size)
{
    std::span<uint8_t> span = buffer;
    auto status = cbor_from(instance, span);
    written_size = span.size();
    return status;
}

/**
 * @brief Fixed-capacity CBOR encoder with built-in buffer storage.
 *
 * Combines `cbor_sink_t` primitives (`write_uint`, `write_text`,
 * `write_indef_map`, etc.) with `vector_t` buffer management,
 * concept-dispatched `write()` for primitives and enums, and
 * reflection-driven `write()` / `write_fields()` for aggregates.
 *
 * @tparam N Maximum buffer capacity in bytes
 */
template<size_t N>
struct cbor_writer_t : cbor_sink_t, vector_t<uint8_t, N> {

    cbor_writer_t() : cbor_sink_t(put_cb, this) {}

    /**
     * @brief View the encoded buffer as a byte span.
     *
     */
    operator std::span<const uint8_t>() const
    {
        return {this->data(), this->size()};
    }

    /**
     * @brief Write any value, dispatching by type.
     *
     * Accepts primitives (integers, floats, booleans, strings),
     * enumerations, and aggregate structs.
     *
     * @param val Value to encode
     * @return `error_t::ok` on success
     */
    error_t write(auto&& val)
    {
        using T = std::remove_cvref_t<decltype(val)>;
        if constexpr (is_boolean<T>) {
            return write_bool(val);
        } else if constexpr (is_unsigned<T>) {
            return write_uint(val);
        } else if constexpr (is_signed<T>) {
            return write_sint(val);
        } else if constexpr (is_floating<T>) {
            return write_float64(val);
        } else if constexpr (is_string<T>) {
            return write_text(val);
        } else if constexpr (is_enumeration<T>) {
            if constexpr (std::is_signed_v<decltype(+val)>) {
                return write_sint(+val);
            } else {
                return write_uint(+val);
            }
        } else if constexpr (is_aggregate<T>) {
            return cbor_write_impl(*this, &type_info_t<T>::self(), &val);
        } else {
            static_assert(!sizeof(T), "Unsupported type for write()");
        }
    }

    /**
     * @brief Encode only the key-value pairs of a struct (no map header).
     *
     * Use with `write_indef_map()` / `write_break()` for incremental
     * map composition from multiple structs.
     *
     * @tparam T Aggregate type
     * @param instance Instance to encode
     * @return `error_t::ok` on success
     */
    template<class T>
        requires (is_aggregate<T> && !is_string<T>)
    error_t write_fields(const T& instance)
    {
        return cbor_write_fields_impl(*this, &type_info_t<T>::self(), &instance);
    }

private:
    static bool put_cb(uint8_t b, void* ctx)
    {
        auto self = static_cast<cbor_writer_t*>(ctx);
        if (self->full())
            return false;
        self->push_back(b);
        return true;
    }
};

#endif

}

#endif
