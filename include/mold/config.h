#ifndef MOLD_CONFIG_H
#define MOLD_CONFIG_H

/**
 * @file
 * @brief Compile-time feature flags and configuration.
 */

#ifndef MOLD_REFLECTION_JSON_ENABLED
#define MOLD_REFLECTION_JSON_ENABLED        true
#endif
#ifndef MOLD_REFLECTION_CBOR_ENABLED
#define MOLD_REFLECTION_CBOR_ENABLED        true
#endif
#ifndef MOLD_REFLECTION_MSGPACK_ENABLED
#define MOLD_REFLECTION_MSGPACK_ENABLED     true
#endif
#ifndef MOLD_REFLECTION_POSTCARD_ENABLED
#define MOLD_REFLECTION_POSTCARD_ENABLED    true
#endif
#ifndef MOLD_REFLECTION_FIELD_KEYS
#define MOLD_REFLECTION_FIELD_KEYS          false
#endif
#ifndef MOLD_REFLECTION_DIAGNOSTIC_ENABLED
#define MOLD_REFLECTION_DIAGNOSTIC_ENABLED  false
#endif

#ifndef MOLD_PRINT_ENABLED
#define MOLD_PRINT_ENABLED                  true
#endif
#ifndef MOLD_DEBUG_ENABLED
#define MOLD_DEBUG_ENABLED                  false
#endif

/**
 * @brief True when the C++ identifier should be carried in reflection.
 *
 * Required as the runtime text-key fallback whenever `MOLD_REFLECTION_FIELD_KEYS`
 * is off (every format encodes member names as text). Also implied by
 * `MOLD_REFLECTION_DIAGNOSTIC_ENABLED` (carry diagnostic metadata) and
 * `MOLD_DEBUG_ENABLED` (`MOLD_DEBUG_LOG` references `diag_name`).
 */
#define MOLD_REFLECTION_DIAG_NAME_NEEDED (  \
    !MOLD_REFLECTION_FIELD_KEYS ||          \
    MOLD_REFLECTION_DIAGNOSTIC_ENABLED ||    \
    MOLD_DEBUG_ENABLED)

/**
 * @brief True when string-keyed `find_member` is needed.
 *
 * Internal macro — gates the text-keyed lookup helper in the parse stack.
 * JSON always uses it; CBOR/MessagePack use it only when field-key
 * pre-encoding is disabled.
 */
#define MOLD_REFLECTION_TEXT_KEY_NEEDED (   \
    MOLD_REFLECTION_JSON_ENABLED ||         \
    (MOLD_REFLECTION_CBOR_ENABLED && !MOLD_REFLECTION_FIELD_KEYS) || \
    (MOLD_REFLECTION_MSGPACK_ENABLED && !MOLD_REFLECTION_FIELD_KEYS))

#endif
