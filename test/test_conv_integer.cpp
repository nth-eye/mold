#include "test_common.h"
#include <mold/conv/integer.h>
#include <climits>
#include <cstdint>
#include <string>

using mold::error_t;
using mold::int_max_chars;
using mold::to_chars;
using mold::to_integer;

namespace {

// Format `value` into a fresh string. Returns std::nullopt on error.
template<class T>
std::string format(T value, unsigned base = 10)
{
    char buf[64] = {};
    std::span<char> dst = buf;
    auto orig = dst.size();
    auto err = to_chars(dst, value, base);
    REQUIRE(err == error_t::ok);
    return std::string(buf, orig - dst.size());
}

// Parse `text` into T. Returns the residual string_view via reference.
template<class T>
error_t parse(std::string_view& text, T& out, unsigned base = 10)
{
    return to_integer(out, text, base);
}

}  // namespace

// --------------------------------------------------------------------
// to_chars: round-trip via std::to_string
// --------------------------------------------------------------------

TEST_CASE("to_chars decimal — basic values")
{
    CHECK(format(0) == "0");
    CHECK(format(1) == "1");
    CHECK(format(-1) == "-1");
    CHECK(format(9) == "9");
    CHECK(format(10) == "10");
    CHECK(format(99) == "99");
    CHECK(format(100) == "100");
    CHECK(format(123456789) == "123456789");
    CHECK(format(-123456789) == "-123456789");
}

TEST_CASE("to_chars decimal — limit values")
{
    CHECK(format(int8_t(INT8_MIN)) == "-128");
    CHECK(format(int8_t(INT8_MAX)) == "127");
    CHECK(format(uint8_t(UINT8_MAX)) == "255");
    CHECK(format(int16_t(INT16_MIN)) == "-32768");
    CHECK(format(int16_t(INT16_MAX)) == "32767");
    CHECK(format(uint16_t(UINT16_MAX)) == "65535");
    CHECK(format(int32_t(INT32_MIN)) == "-2147483648");
    CHECK(format(int32_t(INT32_MAX)) == "2147483647");
    CHECK(format(uint32_t(UINT32_MAX)) == "4294967295");
    CHECK(format(int64_t(INT64_MIN)) == "-9223372036854775808");
    CHECK(format(int64_t(INT64_MAX)) == "9223372036854775807");
    CHECK(format(uint64_t(UINT64_MAX)) == "18446744073709551615");
}

TEST_CASE("to_chars binary, octal, hex")
{
    CHECK(format(0xdeadbeefu, 2) == "11011110101011011011111011101111");
    CHECK(format(0xdeadbeefu, 8) == "33653337357");
    CHECK(format(0xdeadbeefu, 16) == "deadbeef");
    CHECK(format(uint64_t(0xdeadbeefcafebabeull), 16) == "deadbeefcafebabe");
    CHECK(format(0u, 2) == "0");
    CHECK(format(0u, 16) == "0");
    CHECK(format(0u, 8) == "0");
}

TEST_CASE("to_chars arbitrary bases (3, 7, 36)")
{
    CHECK(format(255u, 3) == "100110");
    CHECK(format(255u, 7) == "513");
    CHECK(format(35u, 36) == "z");
    CHECK(format(36u, 36) == "10");
    CHECK(format(uint32_t(46655u), 36) == "zzz");
}

TEST_CASE("to_chars buffer too small")
{
    char buf2[2];
    std::span<char> dst = buf2;
    CHECK(to_chars(dst, 100) == error_t::unexpected_eof);   // 3 bytes needed
    dst = buf2;
    CHECK(to_chars(dst, -10) == error_t::unexpected_eof);   // "-10" = 3 bytes
    dst = buf2;
    CHECK(to_chars(dst, -1) == error_t::ok);                // "-1" = 2 bytes — fits
    CHECK(std::string_view(buf2, 2) == "-1");
    char buf3[3];
    std::span<char> dst3 = buf3;
    CHECK(to_chars(dst3, -10) == error_t::ok);
    CHECK(std::string_view(buf3, 3) == "-10");
}

TEST_CASE("to_chars invalid base")
{
    char buf[32];
    std::span<char> dst = buf;
    CHECK(to_chars(dst, 42, 1) == error_t::invalid_argument);
    dst = buf;
    CHECK(to_chars(dst, 42, 37) == error_t::invalid_argument);
}

TEST_CASE("to_chars INT_MIN safety")
{
    // Would be UB on negate; verify `abs_unsigned` handles it.
    CHECK(format(INT32_MIN) == "-2147483648");
    CHECK(format(INT64_MIN) == "-9223372036854775808");
    CHECK(format(int8_t(INT8_MIN)) == "-128");
}

// --------------------------------------------------------------------
// to_integer: round-trip + edge cases
// --------------------------------------------------------------------

TEST_CASE("to_integer decimal — basic values")
{
    auto roundtrip = [](auto v) {
        std::string s = format(v);
        std::string_view sv = s;
        decltype(v) parsed;
        REQUIRE(parse(sv, parsed) == error_t::ok);
        CHECK(parsed == v);
        CHECK(sv.empty());
    };
    roundtrip(0);
    roundtrip(1);
    roundtrip(-1);
    roundtrip(123456789);
    roundtrip(-123456789);
    roundtrip(uint64_t(UINT64_MAX));
    roundtrip(int64_t(INT64_MIN));
    roundtrip(int64_t(INT64_MAX));
}

TEST_CASE("to_integer rejects empty input")
{
    std::string_view sv = "";
    int x = 99;
    CHECK(parse(sv, x) == error_t::invalid_argument);
    sv = "+";
    CHECK(parse(sv, x) == error_t::invalid_argument);
    sv = "-";
    CHECK(parse(sv, x) == error_t::invalid_argument);
}

TEST_CASE("to_integer rejects no digits")
{
    std::string_view sv = "abc";
    int x = 99;
    CHECK(parse(sv, x) == error_t::invalid_argument);
}

TEST_CASE("to_integer detects overflow — decimal")
{
    {
        std::string_view sv = "256";
        int8_t x = 0;
        CHECK(parse(sv, x) == error_t::value_overflow);
    }
    {
        std::string_view sv = "65536";
        uint16_t x = 0;
        CHECK(parse(sv, x) == error_t::value_overflow);
    }
    {
        std::string_view sv = "9223372036854775808";  // INT64_MAX + 1
        int64_t x = 0;
        CHECK(parse(sv, x) == error_t::value_overflow);
    }
    {
        std::string_view sv = "18446744073709551616";  // UINT64_MAX + 1
        uint64_t x = 0;
        CHECK(parse(sv, x) == error_t::value_overflow);
    }
    {
        // Signed-min boundary: INT64_MIN exactly should NOT overflow.
        std::string_view sv = "-9223372036854775808";
        int64_t x = 0;
        REQUIRE(parse(sv, x) == error_t::ok);
        CHECK(x == INT64_MIN);
    }
    {
        // INT64_MIN - 1 should overflow.
        std::string_view sv = "-9223372036854775809";
        int64_t x = 0;
        CHECK(parse(sv, x) == error_t::value_overflow);
    }
}

TEST_CASE("to_integer rejects negative for unsigned target")
{
    std::string_view sv = "-1";
    uint32_t x = 0;
    CHECK(parse(sv, x) == error_t::invalid_argument);
}

TEST_CASE("to_integer prefix consumption — leaves trailing chars")
{
    std::string_view sv = "42abc";
    int x = 0;
    REQUIRE(parse(sv, x) == error_t::ok);
    CHECK(x == 42);
    CHECK(sv == "abc");
}

TEST_CASE("to_integer hex / binary / octal")
{
    {
        std::string_view sv = "deadbeef";
        uint32_t x = 0;
        REQUIRE(parse(sv, x, 16) == error_t::ok);
        CHECK(x == 0xdeadbeefu);
        CHECK(sv.empty());
    }
    {
        std::string_view sv = "DEADBEEF";  // uppercase
        uint32_t x = 0;
        REQUIRE(parse(sv, x, 16) == error_t::ok);
        CHECK(x == 0xdeadbeefu);
    }
    {
        std::string_view sv = "1100101";
        uint32_t x = 0;
        REQUIRE(parse(sv, x, 2) == error_t::ok);
        CHECK(x == 0b1100101u);
    }
    {
        std::string_view sv = "777";
        uint32_t x = 0;
        REQUIRE(parse(sv, x, 8) == error_t::ok);
        CHECK(x == 0777u);
    }
}

TEST_CASE("to_integer hex overflow")
{
    std::string_view sv = "100000000";  // 9 hex digits = 33 bits
    uint32_t x = 0;
    CHECK(parse(sv, x, 16) == error_t::value_overflow);
}

// --------------------------------------------------------------------
// Round-trip across the full int8_t / uint8_t domain (exhaustive)
// --------------------------------------------------------------------

TEST_CASE("to_chars / to_integer exhaustive int8_t round-trip")
{
    for (int v = INT8_MIN; v <= INT8_MAX; ++v) {
        int8_t i = int8_t(v);
        std::string s = format(i);
        std::string_view sv = s;
        int8_t parsed = 0;
        REQUIRE(parse(sv, parsed) == error_t::ok);
        CHECK(parsed == i);
        CHECK(sv.empty());
    }
}

TEST_CASE("to_chars / to_integer exhaustive uint16_t round-trip")
{
    for (int v = 0; v <= UINT16_MAX; ++v) {
        uint16_t u = uint16_t(v);
        std::string s = format(u);
        std::string_view sv = s;
        uint16_t parsed = 0;
        REQUIRE(parse(sv, parsed) == error_t::ok);
        CHECK(parsed == u);
    }
}

// --------------------------------------------------------------------
// int_max_chars sanity
// --------------------------------------------------------------------

TEST_CASE("int_max_chars covers worst case")
{
    // Decimal
    CHECK(int_max_chars<uint8_t>()       >= 3);   // "255"
    CHECK(int_max_chars<int8_t>()        >= 4);   // "-128"
    CHECK(int_max_chars<uint64_t>()      >= 20);  // "18446744073709551615"
    CHECK(int_max_chars<int64_t>()       >= 20);  // "-9223372036854775808"
    // Binary
    CHECK(int_max_chars<uint8_t>(2)      >= 8);
    CHECK(int_max_chars<uint64_t>(2)     >= 64);
    // Hex
    CHECK(int_max_chars<uint8_t>(16)     >= 2);
    CHECK(int_max_chars<uint64_t>(16)    >= 16);
}

TEST_CASE("int_length matches to_chars output")
{
    using mold::int_length;

    // Direct values
    CHECK(int_length(0)            == 1);   // "0"
    CHECK(int_length(9)            == 1);
    CHECK(int_length(10)           == 2);
    CHECK(int_length(99)           == 2);
    CHECK(int_length(100)          == 3);
    CHECK(int_length(-1)           == 2);   // "-1"
    CHECK(int_length(int8_t(-128)) == 4);   // "-128"
    CHECK(int_length(INT64_MIN)    == 20);  // 19 digits + sign
    CHECK(int_length(UINT64_MAX)   == 20);

    // Non-decimal bases
    CHECK(int_length(uint8_t(0xff), 16) == 2);   // "ff"
    CHECK(int_length(uint8_t(0xff), 2)  == 8);   // "11111111"
    CHECK(int_length(int8_t(-128),  2)  == 9);   // "-10000000"
    CHECK(int_length(uint64_t(0),  16)  == 1);   // "0"

    // Cross-check: int_length must match what to_chars actually writes
    char buf[64];
    int values[] = { 0, 1, -1, 42, -42, 12345, -98765, INT_MAX, INT_MIN };
    for (int v : values) {
        std::span<char> dst{buf};
        auto orig = dst.size();
        REQUIRE(mold::to_chars(dst, v) == error_t::ok);
        CHECK(int_length(v) == orig - dst.size());
    }
}

TEST_CASE("to_integer rejects invalid base")
{
    int x = 0;
    for (unsigned b : { 0u, 1u, 37u, 100u, 1000u }) {
        std::string_view sv = "123";
        CHECK(to_integer(x, sv, b) == error_t::invalid_argument);
        CHECK(sv == "123");  // src must not advance on error
    }
}

TEST_CASE("to_integer arbitrary bases (3, 7, 36)")
{
    {
        std::string_view sv = "21102";  // 2*81 + 1*27 + 1*9 + 0*3 + 2 = 200
        int x = 0;
        REQUIRE(parse(sv, x, 3) == error_t::ok);
        CHECK(x == 200);
        CHECK(sv.empty());
    }
    {
        std::string_view sv = "404";  // 4*49 + 0*7 + 4 = 200
        int x = 0;
        REQUIRE(parse(sv, x, 7) == error_t::ok);
        CHECK(x == 200);
    }
    {
        std::string_view sv = "1z";  // 1*36 + 35 = 71
        unsigned x = 0;
        REQUIRE(parse(sv, x, 36) == error_t::ok);
        CHECK(x == 71u);
    }
    {
        std::string_view sv = "1Z";  // uppercase accepted
        unsigned x = 0;
        REQUIRE(parse(sv, x, 36) == error_t::ok);
        CHECK(x == 71u);
    }
    {
        // Round-trip via to_chars(base=7) → to_integer(base=7)
        char buf[16];
        std::span<char> dst = buf;
        auto orig = dst.size();
        REQUIRE(to_chars(dst, -12345, 7) == error_t::ok);
        std::string_view sv{buf, orig - dst.size()};
        int x = 0;
        REQUIRE(parse(sv, x, 7) == error_t::ok);
        CHECK(x == -12345);
    }
}

// --------------------------------------------------------------------
// Compile-time evaluation
// --------------------------------------------------------------------

// --------------------------------------------------------------------
// Unsafe variants
// --------------------------------------------------------------------

TEST_CASE("to_chars_unsafe writes backwards from end, returns start pointer")
{
    char buf[32];
    char* tail = buf + sizeof(buf);

    char* p = mold::to_chars_unsafe(tail, 12345);
    CHECK(std::string_view(p, size_t(tail - p)) == "12345");

    p = mold::to_chars_unsafe(tail, INT64_MIN);
    CHECK(std::string_view(p, size_t(tail - p)) == "-9223372036854775808");

    p = mold::to_chars_unsafe(tail, uint32_t(0xdeadbeef), 16);
    CHECK(std::string_view(p, size_t(tail - p)) == "deadbeef");

    p = mold::to_chars_unsafe<true>(tail, uint32_t(0xdeadbeef), 16);
    CHECK(std::string_view(p, size_t(tail - p)) == "DEADBEEF");
}

TEST_CASE("to_chars_unsafe / to_integer round-trip")
{
    char buf[32];
    char* tail = buf + sizeof(buf);
    int64_t values[] = { 0, 1, -1, 42, -42, INT64_MAX, INT64_MIN, 123456789 };
    for (int64_t v : values) {
        char* p = mold::to_chars_unsafe(tail, v);
        int64_t parsed = 0;
        std::string_view src{p, size_t(tail - p)};
        auto err = mold::to_integer(parsed, src);
        CHECK(err == mold::error_t::ok);
        CHECK(parsed == v);
        CHECK(src.empty());
    }
}

TEST_CASE("to_chars / to_integer are constexpr")
{
    constexpr auto compile_time_format = []() {
        char buf[8] = {};
        std::span<char> dst = buf;
        auto err = mold::to_chars(dst, 12345);
        return err == mold::error_t::ok && dst.size() == 3 && buf[0] == '1' && buf[4] == '5';
    }();
    static_assert(compile_time_format, "to_chars must be constexpr");

    constexpr auto compile_time_parse = []() {
        std::string_view sv = "9876";
        int v = 0;
        auto err = mold::to_integer(v, sv);
        return err == mold::error_t::ok && v == 9876 && sv.empty();
    }();
    static_assert(compile_time_parse, "to_integer must be constexpr");
}
