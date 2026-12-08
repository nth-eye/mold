#include <mold/mold.h>

struct empty_t {

};

struct float_nest_t {
    mold::float16_t fp16;
    mold::float32_t fp32;
    mold::float64_t fp64;
    float native_float;
    double native_double;
};

struct integer_nest_t {
    int8_t i8;
    int16_t i16;
    int32_t i32;
    int64_t i64;
    uint8_t u8;
    uint16_t u16;
    uint32_t u32;
    uint64_t u64;
    float_nest_t floats;
};

struct outer_t {
    // Primitives
    mold::null_t null_val;
    bool bool_val;
    char char_val;
    size_t size_val;
    // Constrained types
    mold::irange_t<0, 1000> irange_val;
    mold::frange_t<0.0, 1e12> frange_val;
    // Nested structs
    empty_t empty_val;
    integer_nest_t integers;
    // Strings
    std::string_view string_view_val;
    std::string string_val;
    mold::string_t<64> fixed_string;
    // Containers
    std::array<uint16_t, 10> array_u16;
    std::array<float_nest_t, 3> array_struct;
    std::array<std::array<int, 4>, 3> nested_array;
    std::tuple<int, float, double> tuple_val;
    std::vector<int> vector_int;
    mold::vector_t<int, 8> static_vector;
    // Bytes
    mold::bytes_t<128> bytes_fixed;
    // Custom types
    mold::uuid_t uuid_val;
    // Optionals (skipped when absent)
    std::optional<int> opt_int;
    std::optional<float_nest_t> opt_struct_present;
    std::optional<std::string> opt_string_absent;
    std::optional<std::string> opt_string_present;
    std::optional<std::vector<int>> opt_vector;
    // Nullables (explicit null when absent)
    mold::nullable_t<int> nul_int;
    mold::nullable_t<std::string> nul_string_absent;
    mold::nullable_t<std::string> nul_string_present;
    // CBOR field_t keys (integer, negative, structural)
#if (MOLD_REFLECTION_FIELD_KEYS)
    mold::field_t<1, int32_t> field_int_key;
    mold::field_t<-1, bool> field_neg_key;
    mold::field_t<99, std::string> field_string_val;
    std::optional<mold::field_t<std::array<int,2>{10,20}, uint16_t>> field_array_key;
#endif
};

static outer_t make_instance()
{
    static uint8_t raw_bytes[] = { 0xde, 0xad, 0xbe, 0xef, 0xca, 0xfe, 0xba, 0xbe };

    outer_t instance = {};
    instance.bool_val = true;
    instance.char_val = 65;
    instance.size_val = 123456789;
    instance.irange_val = 999;
    instance.frange_val = mold::float32_t(1234.5);
    instance.integers.i8 = -128;
    instance.integers.i16 = 32767;
    instance.integers.i32 = 2147483647;
    instance.integers.i64 = 9223372036854775807LL;
    instance.integers.u8 = 255;
    instance.integers.u16 = 65535;
    instance.integers.u32 = 4294967295U;
    instance.integers.u64 = 18446744073709551615ULL;
    instance.integers.floats = {mold::float16_t(1.5), mold::float32_t(2.25), mold::float64_t(3.125), 4.5f, 5.75};
    instance.string_view_val = "Hello, world!";
    instance.string_val = "owned string";
    instance.fixed_string = "fixed";
    instance.array_u16 = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    instance.array_struct = {{
        {mold::float16_t(1.0), mold::float32_t(2.0), mold::float64_t(3.0), 4.0f, 5.0},
        {mold::float16_t(1.5), mold::float32_t(2.5), mold::float64_t(3.5), 4.5f, 5.5},
        {mold::float16_t(1.25), mold::float32_t(2.25), mold::float64_t(3.25), 4.25f, 5.25},
    }};
    instance.nested_array = {{{1,2,3,4}, {5,6,7,8}, {9,10,11,12}}};
    instance.tuple_val = {42, 3.14f, 2.718};
    instance.vector_int = {69, 70, 71, 100};
    instance.static_vector = {42, 43, 44};
    instance.bytes_fixed = std::span<const uint8_t>(raw_bytes, sizeof(raw_bytes));
    instance.uuid_val = {{
        0xf8, 0x1d, 0x4f, 0xae, 0x7d, 0xec, 0x11, 0xd0,
        0xa7, 0x65, 0x00, 0xa0, 0xc9, 0x1e, 0x6b, 0xf6}};
    instance.opt_int = 42;
    instance.opt_struct_present = float_nest_t{mold::float16_t(1.0), mold::float32_t(2.0), mold::float64_t(3.0), 4.0f, 5.0};
    instance.opt_string_present = "Hello Optional";
    instance.opt_vector = std::vector<int>{10, 20, 30};
    instance.nul_int = 99;
    instance.nul_string_present = "Hello Nullable";
#if (MOLD_REFLECTION_FIELD_KEYS)
    instance.field_int_key = -7;
    instance.field_neg_key = true;
    instance.field_string_val = {"keyed"};
    instance.field_array_key = 42;
#endif
    return instance;
}

// Postcard is non-self-describing and schema-driven, so it does not support the
// constrained/nullable/half-float/field-key types `outer_t` exercises. This
// struct mirrors the shape of a typical Rust `postcard` message using the
// supported subset.
enum class device_state_t : uint8_t {
    idle,
    operational,
    scanning,
};

struct pc_message_t {
    // Custom type: 16 raw bytes (no length prefix).
    mold::uuid_t uuid;
    // Integers: u8/i8 are raw bytes; wider ints are LEB128 varints (signed zigzagged).
    uint16_t node_id;
    int16_t temperature;
    uint32_t uptime_ms;
    bool online;
    // Fieldless enum -> underlying integer (varint(u32)-compatible for small values).
    device_state_t state;
    // Option<T>: 1-byte presence tag, then (if present) the value.
    std::optional<uint16_t> etx;        // present
    std::optional<int16_t> tx_power;    // absent
    // Floats: fixed little-endian (4 / 8 bytes).
    float battery;
    // Fixed array: elements concatenated, no length prefix.
    std::array<uint8_t, 4> outputs;
    // String / dynamic sequence: varint length prefix + bytes.
    std::string name;
    std::vector<uint8_t> payload;
};

static pc_message_t make_pc_message()
{
    pc_message_t msg = {};
    msg.uuid = {{
        0xf8, 0x1d, 0x4f, 0xae, 0x7d, 0xec, 0x11, 0xd0,
        0xa7, 0x65, 0x00, 0xa0, 0xc9, 0x1e, 0x6b, 0xf6}};
    msg.node_id = 7;
    msg.temperature = -40;
    msg.uptime_ms = 123456789;
    msg.online = true;
    msg.state = device_state_t::operational;
    msg.etx = 200;
    msg.tx_power = std::nullopt;
    msg.battery = 3.7f;
    msg.outputs = {1, 2, 3, 4};
    msg.name = "device-01";
    msg.payload = {0xde, 0xad, 0xbe, 0xef};
    return msg;
}

// Encode `instance` into `first_buf`, show the encoded bytes/text, decode it back,
// re-encode into `second_buf`, and verify byte/text equality.
template<class T, class Byte, size_t N, class Encode, class Decode, class Show>
static int run_roundtrip(const char* label, const T& instance,
    Byte (&first_buf)[N],
    Byte (&second_buf)[N],
    Encode encode,
    Decode decode, Show show)
{
    std::span<Byte> first{first_buf};
    std::span<Byte> second{second_buf};

    auto status = encode(instance, first);
    if (status != mold::error_t::ok) {
        printf("FAIL: %s encode: %s\n", label, mold::error_str(status));
        return 1;
    }
    printf("\n%s encode: OK (%zu bytes)\n\n", label, first.size());
    show(first);

    T decoded = {};

    status = decode(decoded, first);
    if (status != mold::error_t::ok) {
        printf("FAIL: %s decode: %s\n", label, mold::error_str(status));
        return 1;
    }
    status = encode(decoded, second);
    if (status != mold::error_t::ok) {
        printf("FAIL: %s re-encode: %s\n", label, mold::error_str(status));
        return 1;
    }
    bool match = first.size() == second.size() && memcmp(first.data(), second.data(), first.size()) == 0;
    printf("\n%s round-trip: %s (orig=%zu re-encoded=%zu)\n",
        label, match ? "OK" : "MISMATCH", first.size(), second.size());
    return 0;
}

int main()
{
    uint8_t byte_buf[4096];
    uint8_t byte_buf_check[4096];
    char text_buf[8192];
    char text_buf_check[8192];

#if (MOLD_REFLECTION_JSON_ENABLED)
    printf("\n======== JSON ========\n");
    if (run_roundtrip("JSON", make_instance(), text_buf, text_buf_check,
        [](const outer_t& i, std::span<char>& s) { 
            return mold::json_from(i, s, 0);
        },
        [](outer_t& o, std::span<char> s) {
            std::string_view v{s.data(), s.size()};
            return mold::json_to(o, v);
        },
        [](std::span<char> s) { 
            printf("%.*s\n", int(s.size()), s.data()); 
        }))
    {
        return 1;
    }
#endif

#if (MOLD_REFLECTION_CBOR_ENABLED)
    printf("\n======== CBOR ========\n");
    if (run_roundtrip("CBOR", make_instance(), byte_buf, byte_buf_check,
        [](const outer_t& i, std::span<uint8_t>& s) { 
            return mold::cbor_from(i, s); 
        },
        [](outer_t& o, std::span<uint8_t> s) {
            std::span<const uint8_t> v{s.data(), s.size()};
            return mold::cbor_to(o, v);
        },
        [](std::span<uint8_t> s) { 
            mold::cbor_pretty(s, 0); 
            printf("\n"); 
        }))
    {
        return 1;
    }
#endif

#if (MOLD_REFLECTION_MSGPACK_ENABLED)
    printf("\n====== MSGPACK =======\n");
    if (run_roundtrip("MessagePack", make_instance(), byte_buf, byte_buf_check,
        [](const outer_t& i, std::span<uint8_t>& s) { 
            return mold::msgpack_from(i, s); 
        },
        [](outer_t& o, std::span<uint8_t> s) {
            std::span<const uint8_t> v{s.data(), s.size()};
            return mold::msgpack_to(o, v);
        },
        [](std::span<uint8_t> s) { 
            mold::msgpack_pretty(s, 0); 
            printf("\n"); 
        }))
    {
        return 1;
    }
#endif
#if (MOLD_REFLECTION_POSTCARD_ENABLED)
    printf("\n====== POSTCARD ======\n");
    if (run_roundtrip("Postcard", make_pc_message(), byte_buf, byte_buf_check,
        [](const pc_message_t& i, std::span<uint8_t>& s) {
            return mold::postcard_from(i, s);
        },
        [](pc_message_t& o, std::span<uint8_t> s) {
            std::span<const uint8_t> v{s.data(), s.size()};
            return mold::postcard_to(o, v);
        },
        [](std::span<uint8_t> s) {
            mold::print_hex(s.data(), s.size());
        }))
    {
        return 1;
    }
#endif

#if (MOLD_REFLECTION_DIAGNOSTIC_ENABLED)
    mold::print_reflection<outer_t>();
#endif
}
