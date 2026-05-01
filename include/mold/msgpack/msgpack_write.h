#ifndef MOLD_MSGPACK_WRITE_H
#define MOLD_MSGPACK_WRITE_H

/**
 * @file
 * @brief Reflection-driven MessagePack serialization.
 */

#include "mold/refl/write_common.h"
#include "mold/types/vector.h"

namespace mold {

#if (MOLD_REFLECTION_MSGPACK_ENABLED)

/**
 * @brief MessagePack write policy for the shared binary write template.
 *
 */
struct msgpack_write_policy_t {
    using sink_t = msgpack_sink_t;
    using type_t = msgpack_type_t;
    static constexpr io_handler_t reflection_t::* handler_member = &reflection_t::msgpack_handler;
    static constexpr type_t reflection_t::* type_member = &reflection_t::msgpack_type;
    static bool type_has(type_t mask, type_t bit) { return msgpack_type_has(mask, bit); }
    static const io_sink_t::vtable_t* sink_vtable() { return &detail::msgpack_sink_vtable; }
    static error_t write_null(const sink_t& w) { return w.write_null(); }
    static error_t write_map(const sink_t& w, size_t n) { return w.write_map(n); }
    static error_t write_array(const sink_t& w, size_t n) { return w.write_array(n); }
    static error_t emit_key(const sink_t& w, const reflection_t& m)
    {
        return w.write_text(m.name);
    }
};

inline error_t msgpack_write_impl(const msgpack_sink_t& w, const reflection_t* refl, const void* base)
{
    return binary_write_impl<msgpack_write_policy_t>(w, refl, base);
}

inline error_t msgpack_write_fields_impl(const msgpack_sink_t& w, const reflection_t* refl, const void* base)
{
    return binary_write_fields_impl<msgpack_write_policy_t>(w, refl, base);
}

/**
 * @brief Encode only the key-value pairs of a struct (no map header).
 *
 * Use with indefinite-length map APIs for incremental map composition
 * from multiple structs.
 *
 * @tparam T Aggregate type
 * @param instance Instance of the aggregate
 * @param sink_fn Callback to output byte
 * @param user_ctx User context for the callback
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t msgpack_from_fields(const T& instance, sink_cb_t sink_fn, void* user_ctx)
{
    msgpack_sink_t sink(sink_fn, user_ctx);
    return msgpack_write_fields_impl(sink, &type_info_t<T>::self(), &instance);
}

/**
 * @brief Encode an aggregate to MessagePack using a callback with context.
 *
 * @tparam T Aggregate type
 * @param instance Instance of the aggregate
 * @param sink_fn Callback to output byte
 * @param user_ctx User context for the callback
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t msgpack_from(const T& instance, sink_cb_t sink_fn, void* user_ctx)
{
    msgpack_sink_t sink(sink_fn, user_ctx);
    return msgpack_write_impl(sink, &type_info_t<T>::self(), &instance);
}

/**
 * @brief Encode an aggregate to MessagePack into a buffer.
 *
 * @tparam T Aggregate type
 * @param instance Instance of the aggregate
 * @param buffer Buffer to write output to (updated to reflect written portion)
 * @return Status of the encoding operation
 */
template<is_aggregate T>
error_t msgpack_from(const T& instance, std::span<uint8_t>& buffer)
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
    auto status = msgpack_from(instance, [] (uint8_t b, void* p) {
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
 * @brief Encode an aggregate to MessagePack into a fixed-size array.
 *
 * @tparam T Aggregate type
 * @tparam N Array size
 * @param instance Instance of the aggregate
 * @param buffer Array buffer to write to
 * @param written_size Output parameter for number of bytes written
 * @return Status of the encoding operation
 */
template<is_aggregate T, size_t N>
error_t msgpack_from(const T& instance, std::array<uint8_t, N>& buffer, size_t& written_size)
{
    std::span<uint8_t> span = buffer;
    auto status = msgpack_from(instance, span);
    written_size = span.size();
    return status;
}

/**
 * @brief Fixed-capacity MessagePack encoder with built-in buffer storage.
 *
 * Combines `msgpack_sink_t` primitives (`write_uint`, `write_text`,
 * etc.) with `vector_t` buffer management, concept-dispatched `write()`
 * for primitives and enums, and reflection-driven `write()` /
 * `write_fields()` for aggregates.
 *
 * @tparam N Maximum buffer capacity in bytes
 */
template<size_t N>
struct msgpack_writer_t : msgpack_sink_t, vector_t<uint8_t, N> {

    msgpack_writer_t() : msgpack_sink_t(put_cb, this) {}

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
            return msgpack_write_impl(*this, &type_info_t<T>::self(), &val);
        } else {
            static_assert(!sizeof(T), "Unsupported type for write()");
        }
    }

    /**
     * @brief Encode only the key-value pairs of a struct (no map header).
     *
     * Use with `write_map()` for incremental map composition
     * from multiple structs.
     *
     * @tparam T Aggregate type
     * @param instance Instance to encode
     * @return `error_t::ok` on success
     */
    template<class T>
        requires (is_aggregate<T> && !is_string<T>)
    error_t write_fields(const T& instance)
    {
        return msgpack_write_fields_impl(*this, &type_info_t<T>::self(), &instance);
    }

private:
    static bool put_cb(uint8_t b, void* ctx)
    {
        auto self = static_cast<msgpack_writer_t*>(ctx);
        if (self->full())
            return false;
        self->push_back(b);
        return true;
    }
};

#endif

}

#endif
