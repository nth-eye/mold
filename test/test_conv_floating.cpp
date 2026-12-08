#include "test_common.h"
#include <mold/conv/floating.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>

using mold::error_t;
using mold::float_max_chars;
using mold::to_chars;
using mold::to_chars_unsafe;
using mold::to_floating;

namespace {

template<class T>
std::string format(T value)
{
    char buf[64] = {};
    std::span<char> dst = buf;
    auto orig = dst.size();
    auto err = to_chars(dst, value);
    REQUIRE(err == error_t::ok);
    return std::string(buf, orig - dst.size());
}

template<class T>
T parse_back(std::string_view s)
{
    T v = T{};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    REQUIRE(ec == std::errc{});
    REQUIRE(ptr == s.data() + s.size());
    return v;
}

}  // namespace

// --------------------------------------------------------------------
// float_max_chars sanity
// --------------------------------------------------------------------

TEST_CASE("float_max_chars covers algorithm requirement")
{
    CHECK(float_max_chars<float>()  >= 17);
    CHECK(float_max_chars<double>() >= 33);
}

// --------------------------------------------------------------------
// to_chars / to_chars_unsafe — basic finite values
// --------------------------------------------------------------------

TEST_CASE("to_chars writes finite double values")
{
    double values[] = {
        0.0, 1.0, -1.0, 0.5, -0.5,
        1.7976931348623157e+308,    // ~max
        2.2250738585072014e-308,    // smallest normal
    };
    for (double v : values) {
        CHECK(parse_back<double>(format(v)) == v);
    }
}

TEST_CASE("to_chars writes finite float values")
{
    // Exact spelling is backend policy and may differ between float/double
    // paths. Verify round-trip equality instead.
    float values[] = { 0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 3.4028235e+38f, 1.1754944e-38f };
    for (float v : values) {
        CHECK(parse_back<float>(format(v)) == v);
    }
}

// --------------------------------------------------------------------
// Round-trip — our API contract: any value formatted by `to_chars`
// must parse back to the same bit pattern via std::from_chars.
// Backend differential suites cover the algorithms exhaustively.
// --------------------------------------------------------------------

TEST_CASE("double round-trip via std::from_chars")
{
    double values[] = {
        0.0, -0.0,
        1.0, -1.0,
        0.5, -0.5,
        0.1, 0.2, 0.3,
        3.141592653589793,
        2.718281828459045,
        1e-100, 1e100,
        1e-300, 1e300,
        1.7976931348623157e+308,    // ~max
        2.2250738585072014e-308,    // smallest normal
        9007199254740992.0,         // 2^53
        9007199254740993.0,         // 2^53 + 1 (rounds to 2^53)
        12345.6789,
        -987654321.123456,
    };
    for (double v : values) {
        std::string s = format(v);
        double r = parse_back<double>(s);
        // Use bit-exact comparison so signed zero and value-equal NaN treat correctly.
        // (No NaNs in this list, so == works for all entries here.)
        CHECK(r == v);
    }
}

TEST_CASE("float round-trip via std::from_chars")
{
    float values[] = {
        0.0f, -0.0f,
        1.0f, -1.0f,
        0.5f, -0.5f,
        0.1f, 0.2f, 0.3f,
        3.1415927f,
        1e-30f, 1e30f,
        3.4028235e+38f,
        1.1754944e-38f,
        12345.678f,
    };
    for (float v : values) {
        std::string s = format(v);
        float r = parse_back<float>(s);
        CHECK(r == v);
    }
}

TEST_CASE("negative zero formats with explicit sign")
{
    // IEEE-754 -0.0 is distinct from +0.0; the formatter should preserve sign.
    std::string s = format(-0.0);
    CHECK(s.front() == '-');
    // round-trip preserves the sign bit
    double r = parse_back<double>(s);
    CHECK(std::signbit(r));
}

// --------------------------------------------------------------------
// Special values — pass-through, format-agnostic.
// --------------------------------------------------------------------

TEST_CASE("special values produce canonical lowercase spellings")
{
    using std::numeric_limits;

    CHECK(format(numeric_limits<double>::infinity())  == "inf");
    CHECK(format(-numeric_limits<double>::infinity()) == "-inf");
    CHECK(format(numeric_limits<double>::quiet_NaN()) == "nan");

    CHECK(format(numeric_limits<float>::infinity())   == "inf");
    CHECK(format(-numeric_limits<float>::infinity())  == "-inf");
    CHECK(format(numeric_limits<float>::quiet_NaN())  == "nan");
}

// --------------------------------------------------------------------
// Buffer-size contract.
// --------------------------------------------------------------------

TEST_CASE("to_chars returns unexpected_eof when buffer too small")
{
    char buf[8];   // smaller than float_max_chars<float>() (17)
    std::span<char> dst = buf;
    auto orig = dst;
    CHECK(to_chars(dst, 1.0f)  == error_t::unexpected_eof);
    CHECK(to_chars(dst, 1.0)   == error_t::unexpected_eof);
    // dst is untouched on error
    CHECK(dst.data() == orig.data());
    CHECK(dst.size() == orig.size());
}

TEST_CASE("to_chars accepts a buffer of exactly float_max_chars size")
{
    char buf[float_max_chars<double>()];
    std::span<char> dst = buf;
    auto orig = dst.size();
    REQUIRE(to_chars(dst, -1.7976931348623157e+308) == error_t::ok);
    CHECK(orig - dst.size() <= float_max_chars<double>());
    CHECK(orig - dst.size() >  0);
}

TEST_CASE("to_chars advances dst by the number of bytes written")
{
    char buf[64];
    std::span<char> dst = buf;
    auto orig = dst.size();
    REQUIRE(to_chars(dst, 3.14) == error_t::ok);
    auto consumed = orig - dst.size();
    // Whatever the spelling is, it must match the written prefix.
    std::string written(buf, consumed);
    CHECK(parse_back<double>(written) == 3.14);
}

// --------------------------------------------------------------------
// Unsafe path: returns past-end pointer; safe and unsafe agree.
// --------------------------------------------------------------------

TEST_CASE("to_chars_unsafe returns pointer past last written char")
{
    char buf[64];
    char* end = to_chars_unsafe(buf, 42.5);
    CHECK(end > buf);
    CHECK(end <= buf + sizeof(buf));
    std::string written(buf, size_t(end - buf));
    CHECK(parse_back<double>(written) == 42.5);
}

TEST_CASE("safe and unsafe paths produce the same bytes")
{
    double values[] = { 0.0, 1.0, -3.14, 1e100, 1e-100 };
    for (double v : values) {
        char a[64] = {};
        char b[64] = {};
        std::span<char> dst = a;
        auto orig = dst.size();
        REQUIRE(to_chars(dst, v) == error_t::ok);
        size_t a_len = orig - dst.size();

        char* b_end = to_chars_unsafe(b, v);
        size_t b_len = size_t(b_end - b);

        CHECK(a_len == b_len);
        CHECK(std::string_view(a, a_len) == std::string_view(b, b_len));
    }
}

// --------------------------------------------------------------------
// constexpr — `to_chars` must be evaluable at compile time.
// --------------------------------------------------------------------

TEST_CASE("to_chars is constexpr")
{
    constexpr auto compile_time_format = []() {
        char buf[64] = {};
        std::span<char> dst = buf;
        auto err = mold::to_chars(dst, 3.14);
        // produces a non-empty string starting with '3'
        return err == mold::error_t::ok && buf[0] == '3' && dst.size() < 64;
    }();
    static_assert(compile_time_format, "to_chars(double) must be constexpr");

    constexpr auto compile_time_unsafe = []() {
        char buf[64] = {};
        char* end = mold::to_chars_unsafe(buf, 1.5f);
        return end > buf && buf[0] == '1';
    }();
    static_assert(compile_time_unsafe, "to_chars_unsafe(float) must be constexpr");
}

// --------------------------------------------------------------------
// to_floating — string → IEEE-754 (selected backend).
// --------------------------------------------------------------------

TEST_CASE("to_floating parses basic finite doubles")
{
    double v = 0;
    std::string_view sv = "3.14159";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 3.14159);
    CHECK(sv.empty());

    sv = "-0.5";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == -0.5);

    sv = "1e10";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1e10);

    sv = "0";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 0.0);
}

TEST_CASE("to_floating parses basic finite floats")
{
    float f = 0;
    std::string_view sv = "3.14";
    REQUIRE(to_floating(f, sv) == error_t::ok);
    CHECK(f == 3.14f);
}

TEST_CASE("to_floating round-trips with to_chars (double)")
{
    char buf[64];
    double values[] = {
        0.0, -0.0, 1.0, -1.0, 0.5, -0.5,
        0.1, 0.2, 0.3, 3.141592653589793, 2.718281828459045,
        1e-100, 1e100, 1.7976931348623157e+308, 2.2250738585072014e-308,
        9007199254740992.0, 9007199254740993.0,
    };
    for (double in : values) {
        char* end = to_chars_unsafe(buf, in);
        std::string_view sv{buf, size_t(end - buf)};
        double out = 0;
        REQUIRE(to_floating(out, sv) == error_t::ok);
        // Bit-exact round-trip.
        CHECK(std::bit_cast<uint64_t>(out) == std::bit_cast<uint64_t>(in));
    }
}

TEST_CASE("to_floating round-trips with to_chars (float)")
{
    char buf[64];
    float values[] = {
        0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f,
        3.1415927f, 1e-30f, 1e30f, 3.4028235e+38f, 1.1754944e-38f,
    };
    for (float in : values) {
        char* end = to_chars_unsafe(buf, in);
        std::string_view sv{buf, size_t(end - buf)};
        float out = 0;
        REQUIRE(to_floating(out, sv) == error_t::ok);
        CHECK(std::bit_cast<uint32_t>(out) == std::bit_cast<uint32_t>(in));
    }
}

TEST_CASE("to_floating rejects empty input")
{
    double v = 0;
    std::string_view sv = "";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
}

TEST_CASE("to_floating rejects garbage")
{
    double v = 0;
    std::string_view sv = "abc";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
    CHECK(sv == "abc");  // src untouched on error
}

TEST_CASE("to_floating reports value_overflow on absurd magnitudes")
{
    double v = 0;
    std::string_view sv = "1e500";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
}

TEST_CASE("to_floating consumes prefix only, leaves trailing chars")
{
    double v = 0;
    std::string_view sv = "12.5xyz";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 12.5);
    CHECK(sv == "xyz");
}

// --------------------------------------------------------------------
// Decimal/scientific prefix edge cases — every backend must agree on
// what counts as a valid prefix, since parsing is a shared contract.
// --------------------------------------------------------------------

TEST_CASE("to_floating accepts bare-dot, trailing-dot, and dot+exponent decimal forms")
{
    double v = 0;
    std::string_view sv;

    sv = ".5";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 0.5);
    CHECK(sv.empty());

    sv = "-.5";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == -0.5);
    CHECK(sv.empty());

    sv = "5.";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 5.0);
    CHECK(sv.empty());

    sv = "1.e5";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 100000.0);
    CHECK(sv.empty());

    sv = ".5xyz";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 0.5);
    CHECK(sv == "xyz");
}

TEST_CASE("to_floating rejects dot-only/sign-only prefixes, leaving src and out untouched")
{
    double v = 42.0;
    std::string_view sv;

    sv = ".";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
    CHECK(sv == ".");
    CHECK(v == 42.0);

    sv = "-.";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
    CHECK(sv == "-.");
    CHECK(v == 42.0);

    sv = "-";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
    CHECK(sv == "-");
    CHECK(v == 42.0);

    // A leading '+' is not part of the accepted grammar (C++17 20.19.3.7.1).
    sv = "+0.5";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
    CHECK(sv == "+0.5");
    CHECK(v == 42.0);

    // A bare exponent marker with no leading mantissa digit is not a number.
    sv = "e5";
    CHECK(to_floating(v, sv) == error_t::invalid_argument);
    CHECK(sv == "e5");
    CHECK(v == 42.0);
}

TEST_CASE("to_floating invalid_argument leaves src and out untouched (float and double)")
{
    double d = 3.5;
    std::string_view dsv = "not-a-number";
    CHECK(to_floating(d, dsv) == error_t::invalid_argument);
    CHECK(dsv == "not-a-number");
    CHECK(d == 3.5);

    float f = -2.5f;
    std::string_view fsv = "???";
    CHECK(to_floating(f, fsv) == error_t::invalid_argument);
    CHECK(fsv == "???");
    CHECK(f == -2.5f);
}

// --------------------------------------------------------------------
// Malformed exponent — a digit-less 'e'/'E' marker is not an error; the
// parser backs off to the fixed-point value it already has and leaves
// the marker (and anything after it) as an unconsumed suffix.
// --------------------------------------------------------------------

TEST_CASE("to_floating treats a digit-less exponent marker as an unconsumed suffix, not an error")
{
    double v = 0;
    std::string_view sv;

    sv = "1e";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1.0);
    CHECK(sv == "e");

    sv = "1E";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1.0);
    CHECK(sv == "E");

    sv = "1e+";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1.0);
    CHECK(sv == "e+");

    sv = "1e-";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1.0);
    CHECK(sv == "e-");

    sv = "1efoo";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1.0);
    CHECK(sv == "efoo");

    sv = "1e+bar";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1.0);
    CHECK(sv == "e+bar");

    sv = "2.5e";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 2.5);
    CHECK(sv == "e");

    // Same contract for float.
    float f = 0;
    std::string_view fsv = "3e+what";
    REQUIRE(to_floating(f, fsv) == error_t::ok);
    CHECK(f == 3.0f);
    CHECK(fsv == "e+what");
}

// --------------------------------------------------------------------
// Exponents longer than three digits (leading zeros or wide magnitudes)
// must still parse to the exact same value as a compact spelling.
// --------------------------------------------------------------------

TEST_CASE("to_floating parses exponents longer than three digits")
{
    double v = 0;
    std::string_view sv;

    sv = "1e0308";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 1e308);
    CHECK(sv.empty());

    sv = "2e00005";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 200000.0);
    CHECK(sv.empty());

    sv = "3e-00005";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 3e-5);
    CHECK(sv.empty());

    sv = "4e+000010tail";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(v == 4e10);
    CHECK(sv == "tail");
}

// --------------------------------------------------------------------
// Overflow / underflow: both collapse to `value_overflow`, and `src`
// must stay exactly where it was (the wrapper never advances past a
// magnitude it can't represent).
// --------------------------------------------------------------------

TEST_CASE("to_floating reports value_overflow on double overflow/underflow without advancing src")
{
    double v = 0;
    std::string_view sv;

    sv = "1e400";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "1e400");

    sv = "-1e400";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "-1e400");

    sv = "1e-400";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "1e-400");

    sv = "-1e-400";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "-1e-400");
}

TEST_CASE("to_floating rounds the half-denorm_min boundary correctly")
{
    double v = 0;

    // 2^-1075 * 10^324 starts 2.470328229206232720882... .
    // The lower 19-digit decimal rounds to even zero.
    std::string_view sv = "2.470328229206232720e-324";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "2.470328229206232720e-324");

    // The next representable 19-digit decimal is above the midpoint.
    sv = "2.470328229206232721e-324";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(sv.empty());
    CHECK(std::bit_cast<uint64_t>(v) ==
          std::bit_cast<uint64_t>(std::numeric_limits<double>::denorm_min()));

    sv = "-2.470328229206232721e-324";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(sv.empty());
    CHECK(std::bit_cast<uint64_t>(v) ==
          std::bit_cast<uint64_t>(-std::numeric_limits<double>::denorm_min()));
}

TEST_CASE("to_floating reports value_overflow on float overflow/underflow without advancing src")
{
    float v = 0;
    std::string_view sv;

    sv = "1e40";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "1e40");

    sv = "-1e40";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "-1e40");

    sv = "1e-50";
    CHECK(to_floating(v, sv) == error_t::value_overflow);
    CHECK(sv == "1e-50");
}

// --------------------------------------------------------------------
// Correctly-rounded parsing of inputs with more than nineteen
// significant digits. Each literal below is the exact (finite) binary64
// decimal expansion of a nearby double, or the exact midpoint between two
// adjacent doubles — a correctly-rounded parser has only one right answer.
// --------------------------------------------------------------------

TEST_CASE("to_floating correctly rounds decimal input with more than nineteen significant digits")
{
    double v = 0;

    // Exact binary64 expansion of 0.1 (55 significant decimal digits).
    std::string_view sv = "0.1000000000000000055511151231257827021181583404541015625";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(sv.empty());
    CHECK(std::bit_cast<uint64_t>(v) == std::bit_cast<uint64_t>(0.1));

    // Exact midpoint between 1.0 and its successor: round-half-to-even
    // picks 1.0, whose mantissa is even.
    sv = "1.00000000000000011102230246251565404236316680908203125";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::bit_cast<uint64_t>(v) == std::bit_cast<uint64_t>(1.0));

    // Exact midpoint one step further up: round-half-to-even now picks the
    // successor, whose mantissa is the even one this time.
    sv = "1.00000000000000033306690738754696212708950042724609375";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::bit_cast<uint64_t>(v) == std::bit_cast<uint64_t>(1.0000000000000004));

    // Trailing junk past a >19-digit mantissa must still leave a clean
    // unconsumed suffix.
    sv = "0.1000000000000000055511151231257827021181583404541015625xyz";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(sv == "xyz");
    CHECK(std::bit_cast<uint64_t>(v) == std::bit_cast<uint64_t>(0.1));
}

// --------------------------------------------------------------------
// float max/min/subnormal and double subnormal round trips through our
// own to_chars/to_floating pair (not std::from_chars).
// --------------------------------------------------------------------

TEST_CASE("float max/min/subnormal values round-trip through to_chars and to_floating")
{
    char buf[64];
    float values[] = {
        std::numeric_limits<float>::max(),
        -std::numeric_limits<float>::max(),
        std::numeric_limits<float>::min(),          // smallest positive normal
        -std::numeric_limits<float>::min(),
        std::numeric_limits<float>::denorm_min(),    // smallest positive subnormal
        -std::numeric_limits<float>::denorm_min(),
    };
    for (float in : values) {
        char* end = to_chars_unsafe(buf, in);
        std::string_view sv{buf, size_t(end - buf)};
        float out = 0;
        REQUIRE(to_floating(out, sv) == error_t::ok);
        CHECK(sv.empty());
        CHECK(std::bit_cast<uint32_t>(out) == std::bit_cast<uint32_t>(in));
    }
}

TEST_CASE("double subnormal values round-trip through to_chars and to_floating")
{
    char buf[64];
    double values[] = {
        std::numeric_limits<double>::denorm_min(),                  // smallest positive subnormal
        -std::numeric_limits<double>::denorm_min(),
        std::numeric_limits<double>::denorm_min() * 1000.0,         // mid-range subnormal
        std::nextafter(std::numeric_limits<double>::min(), 0.0),    // largest subnormal
        -std::nextafter(std::numeric_limits<double>::min(), 0.0),
    };
    for (double in : values) {
        char* end = to_chars_unsafe(buf, in);
        std::string_view sv{buf, size_t(end - buf)};
        double out = 0;
        REQUIRE(to_floating(out, sv) == error_t::ok);
        CHECK(sv.empty());
        CHECK(std::bit_cast<uint64_t>(out) == std::bit_cast<uint64_t>(in));
    }
}

// --------------------------------------------------------------------
// Special-value parsing: case-insensitive inf/infinity/nan spellings,
// each consuming only the prefix that actually matched.
// --------------------------------------------------------------------

TEST_CASE("to_floating parses inf/nan spellings case-insensitively, consuming only the matched prefix")
{
    double v = 0;
    std::string_view sv;

    sv = "INF";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isinf(v));
    CHECK(!std::signbit(v));
    CHECK(sv.empty());

    sv = "-INFINITY";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isinf(v));
    CHECK(std::signbit(v));
    CHECK(sv.empty());

    sv = "infxyz";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isinf(v));
    CHECK(sv == "xyz");

    sv = "infinityz";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isinf(v));
    CHECK(sv == "z");

    // "infinit" matches the 3-letter "inf" prefix but not the full
    // "infinity" spelling, so only "inf" is consumed.
    sv = "infinit";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isinf(v));
    CHECK(sv == "init");

    sv = "NAN";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isnan(v));
    CHECK(sv.empty());

    sv = "-nan";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isnan(v));
    CHECK(std::signbit(v));
    CHECK(sv.empty());

    sv = "nan(123)";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isnan(v));
    CHECK(sv.empty());

    // Unterminated n-char-seq: the '(' and everything after it is left
    // unconsumed rather than accepted or rejected outright.
    sv = "nan(";
    REQUIRE(to_floating(v, sv) == error_t::ok);
    CHECK(std::isnan(v));
    CHECK(sv == "(");

    // Same contract for float.
    float f = 0;
    std::string_view fsv = "Infinity";
    REQUIRE(to_floating(f, fsv) == error_t::ok);
    CHECK(std::isinf(f));
    CHECK(fsv.empty());
}
