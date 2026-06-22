#ifndef MOLD_REFL_IO_H
#define MOLD_REFL_IO_H

/**
 * @file
 * @brief Format-agnostic ABI types shared between spec callbacks and format-specific glue.
 */

#include <cstdint>
#include <string_view>
#include "mold/util/error.h"
#include "mold/refl/primitive.h"

namespace mold {

/**
 * @brief Decoded primitive value passed to `spec_t<T>::read`.
 *
 * After Frame 2 this is `primitive_t` directly - the previous vtable shim
 * existed only to type-erase three near-identical format-specific primitive
 * types into a uniform interface, and the unified `primitive_t` makes that
 * shim unnecessary.
 */
using io_value_t = primitive_t;

/**
 * @brief Abstract sink for emitting a primitive value.
 *
 * Stack-allocated 2-pointer wrapper created by the JSON/CBOR glue layer
 * and passed into `spec_t<T>::emit`. Hides the format-specific sink type
 * (`json_sink_t` / `cbor_sink_t`) behind a uniform interface. `write_string` 
 * emits a properly quoted/encoded string for the active format.
 */
struct io_sink_t {

    /**
     * @brief Vtable for format-specific primitive emitters.
     *
     */
    struct vtable_t {
        error_t (*write_bool)   (const void*, bool);
        error_t (*write_sint)   (const void*, int64_t);
        error_t (*write_uint)   (const void*, uint64_t);
        error_t (*write_float)  (const void*, double);
        error_t (*write_string) (const void*, std::string_view);
    };

    error_t write_bool(bool v) const                { return vt->write_bool  (impl, v); }
    error_t write_sint(int64_t v) const             { return vt->write_sint  (impl, v); }
    error_t write_uint(uint64_t v) const            { return vt->write_uint  (impl, v); }
    error_t write_float(double v) const             { return vt->write_float (impl, v); }
    error_t write_string(std::string_view v) const  { return vt->write_string(impl, v); }

    const vtable_t* vt;
    const void* impl;
};

/**
 * @brief Event type for the unified format-agnostic handler dispatch.
 *
 * Both JSON and CBOR parsers/writers call handlers through this enum.
 */
enum class io_type_t : uint8_t {
    prepare_value,
    emit_or_next,
    visit_nullable,
    decode_value,   ///< Postcard only: type-driven decode of a leaf from a byte cursor.
};

/**
 * @brief Mutable byte cursor for non-self-describing (schema-driven) decoding.
 *
 * Postcard has no wire type tags - the number of bytes to read for a leaf is
 * fixed by the static C++ type, so the type-instantiated handler must do the
 * decoding itself. The cursor is passed to handlers via `io_data_t`'s
 * `previous_element` arm under the `decode_value` event; the handler advances
 * `ptr` and sets `err` on failure. Other formats never emit `decode_value`,
 * so this type is inert to them.
 */
struct io_cursor_t {
    const uint8_t* ptr = nullptr;   ///< Current read position (advanced by handlers).
    const uint8_t* end = nullptr;   ///< One past the last readable byte.
    error_t err = error_t::ok;      ///< Sticky decode error.
};

/**
 * @brief Tagged payload passed to io_handler_t.
 *
 * Only a subset of the members is valid for a given event type:
 * - `prepare_value`: `io_val` wraps the parsed primitive (or `slot_idx` for containers).
 * - `emit_or_next`: `io_sink` wraps the output sink (or `previous_element` for iteration).
 * - `visit_nullable`: `slot_idx` is 1 to initialize, 0 to peek.
 */
struct io_data_t {
    union {
        void* mptr;
        const void* cptr;
    };
    union {
        size_t slot_idx;
        const io_value_t* io_val;
        const io_sink_t* io_sink;
        const void* previous_element;
    };
};
static_assert(sizeof(io_data_t) == sizeof(void*) * 2);

/**
 * @brief Unified handler signature for both decoding and encoding.
 *
 * The handler returns a pointer whose meaning depends on the event
 * (slot pointer, next element pointer, nullable inner pointer, etc.).
 */
using io_handler_t = void* (*)(io_type_t type, io_data_t data);

}

#endif
