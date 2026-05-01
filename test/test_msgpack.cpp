#include "test_common.h"

// ---------------------------------------------------------------
// MessagePack tests
// ---------------------------------------------------------------

TEST_CASE("MessagePack encode complex struct")
{
    auto instance = make_outer_instance();
    uint8_t buf[4096];
    std::span<uint8_t> bytes = buf;
    REQUIRE(mold::msgpack_from(instance, bytes) == mold::error_t::ok);
    CHECK(bytes.size() > 0);
}

TEST_CASE("MessagePack round-trip complex struct")
{
    auto instance = make_outer_instance();
    outer_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);

    CHECK(decoded.first == instance.first);
    CHECK(decoded.second == instance.second);
    CHECK(decoded.third == instance.third);
    CHECK(decoded.fourth.i8 == instance.fourth.i8);
    CHECK(decoded.fourth.i32 == instance.fourth.i32);
    CHECK(decoded.fourth.u32 == instance.fourth.u32);
    CHECK(decoded.fourth.u64 == instance.fourth.u64);
    CHECK(decoded.fourth.deep.regular_double == instance.fourth.deep.regular_double);
    CHECK(decoded.eighth == instance.eighth);
    CHECK(decoded.thirteenth == instance.thirteenth);
    CHECK(decoded.fourteenth == instance.fourteenth);
    CHECK(decoded.optional_int.value() == 42);
    CHECK(decoded.optional_deepnest_absent.has_value() == false);
    CHECK(decoded.optional_string_present.value() == "Hello Optional");
    CHECK(decoded.optional_vector.value() == instance.optional_vector.value());
    CHECK(decoded.nullable_int.value() == 99);
    CHECK(decoded.nullable_string_absent.has_value() == false);
    CHECK(decoded.nullable_string_present.value() == "Hello Nullable");
}

// ---------------------------------------------------------------
// uint64_t max value (MessagePack)
// ---------------------------------------------------------------

struct msgpack_u64_struct_t {
    uint64_t val;
};

TEST_CASE("uint64_t max MessagePack round-trip")
{
    msgpack_u64_struct_t instance = { .val = 18446744073709551615ULL };
    msgpack_u64_struct_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.val == 18446744073709551615ULL);
}

// ---------------------------------------------------------------
// Simple structs
// ---------------------------------------------------------------

struct msgpack_simple_t {
    int x;
    double y;
    std::string name;
    bool flag;
};

TEST_CASE("MessagePack round-trip simple struct")
{
    msgpack_simple_t instance = {42, 3.14, "hello", true};
    msgpack_simple_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.x == 42);
    CHECK(decoded.y == doctest::Approx(3.14));
    CHECK(decoded.name == "hello");
    CHECK(decoded.flag == true);
}

// ---------------------------------------------------------------
// Nested structs
// ---------------------------------------------------------------

struct msgpack_inner_t {
    int a;
    int b;
};

struct msgpack_nested_t {
    msgpack_inner_t inner;
    std::string label;
};

TEST_CASE("MessagePack round-trip nested struct")
{
    msgpack_nested_t instance = {{10, 20}, "nested"};
    msgpack_nested_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.inner.a == 10);
    CHECK(decoded.inner.b == 20);
    CHECK(decoded.label == "nested");
}

// ---------------------------------------------------------------
// Vector round-trip
// ---------------------------------------------------------------

struct msgpack_vec_t {
    std::vector<int> nums;
};

TEST_CASE("MessagePack round-trip vector")
{
    msgpack_vec_t instance = {{1, 2, 3, 4, 5}};
    msgpack_vec_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.nums == instance.nums);
}

// ---------------------------------------------------------------
// Tuple round-trip
// ---------------------------------------------------------------

struct msgpack_tuple_t {
    std::tuple<int, float, std::string> data;
};

TEST_CASE("MessagePack round-trip tuple")
{
    msgpack_tuple_t instance = {{42, 1.5f, "tuple"}};
    msgpack_tuple_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(std::get<0>(decoded.data) == 42);
    CHECK(std::get<1>(decoded.data) == doctest::Approx(1.5f));
    CHECK(std::get<2>(decoded.data) == "tuple");
}

// ---------------------------------------------------------------
// Negative integers
// ---------------------------------------------------------------

struct msgpack_negint_t {
    int8_t a;
    int16_t b;
    int32_t c;
    int64_t d;
};

TEST_CASE("MessagePack round-trip negative integers")
{
    msgpack_negint_t instance = {-1, -128, -32768, -2147483648LL};
    msgpack_negint_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.a == -1);
    CHECK(decoded.b == -128);
    CHECK(decoded.c == -32768);
    CHECK(decoded.d == -2147483648LL);
}

// ---------------------------------------------------------------
// Empty struct
// ---------------------------------------------------------------

TEST_CASE("MessagePack round-trip empty struct")
{
    empty_t instance = {};
    empty_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
}

// ---------------------------------------------------------------
// Allow unexpected keys
// ---------------------------------------------------------------

struct msgpack_partial_t {
    int x;
};

TEST_CASE("MessagePack skip unknown keys")
{
    // Encode a struct with more fields
    msgpack_simple_t full = {42, 3.14, "hello", true};
    uint8_t buf[1024];
    std::span<uint8_t> bytes = buf;
    REQUIRE(mold::msgpack_from(full, bytes) == mold::error_t::ok);

    // Decode into a struct with fewer fields (allow_unexpected = true)
    std::span<const uint8_t> msgpack_in = {bytes.data(), bytes.size()};
    msgpack_partial_t decoded = {};
    REQUIRE(mold::msgpack_to(decoded, msgpack_in, true) == mold::error_t::ok);
    CHECK(decoded.x == 42);
}

// ---------------------------------------------------------------
// msgpack_from_fields
// ---------------------------------------------------------------

struct msgpack_part_a_t { int32_t x; };
struct msgpack_part_b_t { std::string name; };
struct msgpack_combined_t { int32_t x; std::string name; };

TEST_CASE("MessagePack msgpack_from_fields composes structs")
{
    // Manually build a map: fixmap(2) + fields from a + fields from b
    std::vector<uint8_t> out;
    auto cb = [](uint8_t b, void* ctx) {
        static_cast<std::vector<uint8_t>*>(ctx)->push_back(b);
        return true;
    };

    // fixmap header for 2 entries
    mold::msgpack_sink_t sink(cb, &out);
    REQUIRE(sink.write_map(2) == mold::error_t::ok);

    msgpack_part_a_t a{42};
    REQUIRE(mold::msgpack_from_fields(a, cb, &out) == mold::error_t::ok);
    msgpack_part_b_t b{"hello"};
    REQUIRE(mold::msgpack_from_fields(b, cb, &out) == mold::error_t::ok);

    // Decode the composed map as a struct with both fields
    std::span<const uint8_t> input(out.data(), out.size());
    msgpack_combined_t decoded{};
    REQUIRE(mold::msgpack_to(decoded, input) == mold::error_t::ok);
    CHECK(decoded.x == 42);
    CHECK(decoded.name == "hello");
}

struct msgpack_i64_struct_t {
    int64_t val;
};

struct msgpack_emit_int_t {
    int value;
};

TEST_CASE("MessagePack rejects uint64 values that do not fit signed targets")
{
    const uint8_t bytes[] = {
        0x81, 0xa3, 'v', 'a', 'l',
        0xcf, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    std::span<const uint8_t> input = bytes;
    msgpack_i64_struct_t instance = {};
    CHECK(mold::msgpack_to(instance, input) == mold::error_t::handler_failure);
}

TEST_CASE("MessagePack validates skipped unexpected values")
{
    const uint8_t bytes[] = {
        0x82,
        0xa1, 'x', 0x01,
        0xa5, 'e', 'x', 't', 'r', 'a',
        0x92, 0x01
    };
    std::span<const uint8_t> input = bytes;
    msgpack_partial_t instance = {};
    CHECK(mold::msgpack_to(instance, input, true) == mold::error_t::unexpected_eof);
}

TEST_CASE("MessagePack propagates primitive emit sink failures")
{
    struct fail_once_t {
        size_t count = 0;
        size_t fail_at = 7;
    } state;

    msgpack_emit_int_t instance = {.value = 123456789};
    auto err = mold::msgpack_from(instance, [](uint8_t, void* ctx) {
        auto* s = static_cast<fail_once_t*>(ctx);
        if (s->count++ == s->fail_at) {
            return false;
        }
        return true;
    }, &state);

    CHECK(err == mold::error_t::unexpected_eof);
}

// ---------------------------------------------------------------
// field_t MessagePack key tests (mirrors the CBOR coverage in test_cbor.cpp)
// ---------------------------------------------------------------

#if (MOLD_REFLECTION_FIELD_KEYS)

struct mp_cose_like_t {
    mold::field_t<1, int32_t> alg;
    mold::field_t<4, std::string> kid;
};

TEST_CASE("field_t MessagePack round-trip with integer keys")
{
    mp_cose_like_t instance = {.alg = -7, .kid = {"our-key"}};
    mp_cose_like_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.alg.value == -7);
    CHECK(decoded.kid.value == "our-key");
}

TEST_CASE("field_t MessagePack wire format uses integer keys")
{
    mp_cose_like_t instance = {.alg = -7, .kid = {"our-key"}};
    uint8_t buf[128];
    std::span<uint8_t> bytes = buf;
    REQUIRE(mold::msgpack_from(instance, bytes) == mold::error_t::ok);

    // fixmap of 2: 0x82
    CHECK(bytes[0] == 0x82);
    // Key 1 (positive fixint): 0x01
    CHECK(bytes[1] == 0x01);
    // Value -7 (negative fixint): int8_t(-7) cast to uint8 is 0xf9
    CHECK(bytes[2] == uint8_t(int8_t(-7)));
    // Key 4 (positive fixint): 0x04
    CHECK(bytes[3] == 0x04);
    // Value "our-key" — fixstr(7): 0xa7 then 7 chars
    CHECK(bytes[4] == 0xa7);
}

struct mp_mixed_keys_t {
    mold::field_t<1, bool> enabled;
    std::string name;
    mold::field_t<3, uint16_t> version;
};

TEST_CASE("field_t MessagePack mixed keys (integer + string)")
{
    mp_mixed_keys_t instance = {.enabled = true, .name = "test", .version = 42};
    mp_mixed_keys_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.enabled.value == true);
    CHECK(decoded.name == "test");
    CHECK(decoded.version.value == 42);
}

TEST_CASE("field_t MessagePack wire format mixed keys")
{
    mp_mixed_keys_t instance = {.enabled = true, .name = "test", .version = 42};
    uint8_t buf[128];
    std::span<uint8_t> bytes = buf;
    REQUIRE(mold::msgpack_from(instance, bytes) == mold::error_t::ok);

    // fixmap of 3: 0x83
    CHECK(bytes[0] == 0x83);
    // Key 1 (positive fixint): 0x01
    CHECK(bytes[1] == 0x01);
    // Value true: 0xc3
    CHECK(bytes[2] == 0xc3);
    // Key "name" (fixstr len 4): 0xa4 then 'n','a','m','e'
    CHECK(bytes[3] == 0xa4);
    CHECK(bytes[4] == 'n');
}

struct mp_negative_key_t {
    mold::field_t<-1, int32_t> val;
};

TEST_CASE("field_t MessagePack negative integer key")
{
    mp_negative_key_t instance = {.val = 100};
    mp_negative_key_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.val.value == 100);
}

enum class msgpack_key_e : int16_t { alg = 1, kid = 4 };

struct mp_enum_key_t {
    mold::field_t<msgpack_key_e::alg, int32_t> alg;
    mold::field_t<msgpack_key_e::kid, std::string> kid;
};

TEST_CASE("field_t MessagePack enum key")
{
    mp_enum_key_t instance = {.alg = -7, .kid = {"our-key"}};
    mp_enum_key_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.alg.value == -7);
    CHECK(decoded.kid.value == "our-key");
}

TEST_CASE("field_t JSON round-trip ignores MessagePack key, uses member names")
{
    mp_cose_like_t instance = {.alg = -7, .kid = {"our-key"}};
    char buf[256];
    std::span<char> text = buf;
    REQUIRE(mold::json_from(instance, text, 0) == mold::error_t::ok);

    std::string_view json_sv = {text.data(), text.size()};
    // JSON uses member names "alg" and "kid", not integer keys.
    CHECK(json_sv.find("\"alg\"") != std::string_view::npos);
    CHECK(json_sv.find("\"kid\"") != std::string_view::npos);

    mp_cose_like_t decoded = {};
    std::string_view sv2 = {text.data(), text.size()};
    REQUIRE(mold::json_to(decoded, sv2) == mold::error_t::ok);
    CHECK(decoded.alg.value == -7);
    CHECK(decoded.kid.value == "our-key");
}

struct mp_field_container_t {
    mold::field_t<1, std::vector<int>> items;
    mold::field_t<2, std::array<uint8_t, 3>> triple;
};

TEST_CASE("field_t MessagePack with container types")
{
    mp_field_container_t instance = {
        .items = std::vector<int>{10, 20, 30},
        .triple = {std::array<uint8_t, 3>{1, 2, 3}}
    };
    mp_field_container_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.items.value == instance.items.value);
    CHECK(decoded.triple.value == instance.triple.value);
}

struct mp_array_key_t {
    mold::field_t<std::array<int, 3>{1, 2, 3}, bool> flag;
    mold::field_t<std::array<int, 2>{10, 20}, int32_t> val;
};

TEST_CASE("field_t MessagePack with std::array as map key")
{
    mp_array_key_t instance = {.flag = true, .val = 42};
    mp_array_key_t decoded = {};
    REQUIRE(msgpack_roundtrip(instance, decoded) == mold::error_t::ok);
    CHECK(decoded.flag.value == true);
    CHECK(decoded.val.value == 42);
}

TEST_CASE("field_t MessagePack wire format with array key")
{
    mp_array_key_t instance = {.flag = true, .val = 42};
    uint8_t buf[128];
    std::span<uint8_t> bytes = buf;
    REQUIRE(mold::msgpack_from(instance, bytes) == mold::error_t::ok);

    // fixmap of 2: 0x82
    CHECK(bytes[0] == 0x82);
    // Key [1,2,3] — fixarray(3): 0x93 then 0x01 0x02 0x03
    CHECK(bytes[1] == 0x93);
    CHECK(bytes[2] == 0x01);
    CHECK(bytes[3] == 0x02);
    CHECK(bytes[4] == 0x03);
    // Value true: 0xc3
    CHECK(bytes[5] == 0xc3);
    // Key [10,20] — fixarray(2): 0x92 then 0x0a 0x14
    CHECK(bytes[6] == 0x92);
    CHECK(bytes[7] == 0x0a);
    CHECK(bytes[8] == 0x14);
}

#endif // MOLD_REFLECTION_FIELD_KEYS
