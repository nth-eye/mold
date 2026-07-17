// Correctness test suite for the vendored dtoa implementations.
//
// Four layers of verification:
//
//   1. Round-trip: every output, parsed via std::strtod, must equal the source
//      bit-for-bit. Tests 10 M random doubles + comprehensive edge cases.
//   2. Cross-implementation agreement on the represented double.
//   3. Exact output equality among fpfmt full, compact, and fused-ablation
//      paths. Compact table reconstruction must be unobservable to callers.
//   4. Exhaustive float (float APIs only). Disabled by default because it
//      takes ~30 s per implementation; enable with --exhaustive-float.

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "dragonbox/dragonbox_to_chars.h"
#include "third_party/schubfach_mini/schubfach.h"
#include "third_party/xjb/ftoa.h"
#include "third_party/xjb_constexpr/xjb64_comp.h"
#include "third_party/fpfmt/fpfmt.h"
#include "third_party/fpfmt/fpfmt_compact.h"

namespace xjb_comp {
char* xjb64_comp(double v, char* buf);
char* xjb32_comp(float v, char* buf);
}

namespace {

using d_write_fn = size_t (*)(double, char*);
using f_write_fn = size_t (*)(float, char*);

// ---------------------------------------------------------------------------
// Implementation wrappers (double + float where supported)
// ---------------------------------------------------------------------------

size_t d_dragonbox_full(double v, char* buf)
{
    char* end = jkj::dragonbox::to_chars_n(v, buf, jkj::dragonbox::policy::cache::full);
    return size_t(end - buf);
}
size_t d_dragonbox_compact(double v, char* buf)
{
    char* end = jkj::dragonbox::to_chars_n(v, buf, jkj::dragonbox::policy::cache::compact);
    return size_t(end - buf);
}
size_t d_xjb_full(double v, char* buf)         { return size_t(xjb_ftoa(v, buf) - buf); }
size_t d_xjb_compressed(double v, char* buf)   { return size_t(xjb_comp::xjb64_comp(v, buf) - buf); }
size_t d_xjb_constexpr(double v, char* buf)    { return size_t(xjb_cx_comp::xjb64_comp(v, buf) - buf); }
size_t d_schubfach_mini(double v, char* buf)   { schubfach::dtoa(v, buf); return std::strlen(buf); }
size_t d_fpfmt_full(double v, char* buf)       { return size_t(fpfmt::to_chars(v, buf)); }
size_t d_fpfmt_compact(double v, char* buf)    { return size_t(fpfmt_compact::to_chars(v, buf)); }
size_t d_fpfmt_fused(double v, char* buf)      { return size_t(fpfmt_compact::to_chars_fulltab_fused(v, buf)); }

size_t f_dragonbox_full(float v, char* buf)
{
    char* end = jkj::dragonbox::to_chars_n(v, buf, jkj::dragonbox::policy::cache::full);
    return size_t(end - buf);
}
size_t f_dragonbox_compact(float v, char* buf)
{
    char* end = jkj::dragonbox::to_chars_n(v, buf, jkj::dragonbox::policy::cache::compact);
    return size_t(end - buf);
}
size_t f_xjb_full(float v, char* buf)        { return size_t(xjb_ftoa(v, buf) - buf); }
size_t f_xjb_compressed(float v, char* buf)  { return size_t(xjb_comp::xjb32_comp(v, buf) - buf); }
size_t f_xjb_constexpr(float v, char* buf)   { return size_t(xjb_cx_comp::xjb32_comp(v, buf) - buf); }
// schubfach-mini doesn't expose a float API.

struct dimpl_t { const char* name; d_write_fn fn; };
struct fimpl_t { const char* name; f_write_fn fn; };

const dimpl_t kDouble[] = {
    {"dragonbox-full",    d_dragonbox_full},
    {"dragonbox-compact", d_dragonbox_compact},
    {"xjb64-full",        d_xjb_full},
    {"xjb64-compressed",  d_xjb_compressed},
    {"xjb64-constexpr",   d_xjb_constexpr},
    {"schubfach-mini",    d_schubfach_mini},
    {"fpfmt",             d_fpfmt_full},
    {"fpfmt-compact",     d_fpfmt_compact},
    {"fpfmt-fused",       d_fpfmt_fused},
};
const fimpl_t kFloat[] = {
    {"dragonbox-full",    f_dragonbox_full},
    {"dragonbox-compact", f_dragonbox_compact},
    {"xjb32-full",        f_xjb_full},
    {"xjb32-compressed",  f_xjb_compressed},
    {"xjb32-constexpr",   f_xjb_constexpr},
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

bool bit_equal(double a, double b) { return std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b); }
bool bit_equal(float a, float b)   { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }

template<class T>
double parse_double(const char* s) { return std::strtod(s, nullptr); }
template<>
double parse_double<float>(const char* s) { return double(std::strtof(s, nullptr)); }

// Number of significand digits needed to identify the value, regardless of
// notation. Defined as the count of digits between the first and last
// non-zero digit in the mantissa (inclusive). Independent of leading/trailing
// zeros, decorative `.0`, scientific vs fixed-point form, or sign.
size_t significand_digit_count(std::string_view s)
{
    auto e = s.find_first_of("eE");
    std::string_view sig = (e == std::string_view::npos) ? s : s.substr(0, e);

    size_t first = std::string_view::npos;
    for (size_t i = 0; i < sig.size(); ++i) {
        char c = sig[i];
        if (c >= '1' && c <= '9') { first = i; break; }
    }
    if (first == std::string_view::npos) return 0;  // value is zero

    size_t last = first;
    for (size_t i = sig.size(); i > first; --i) {
        char c = sig[i - 1];
        if (c >= '1' && c <= '9') { last = i - 1; break; }
    }

    size_t count = 0;
    for (size_t i = first; i <= last; ++i) {
        if (sig[i] >= '0' && sig[i] <= '9') ++count;
    }
    return count;
}

// ---------------------------------------------------------------------------
// Test 1: Round-trip
// ---------------------------------------------------------------------------

template<class T, class Impl>
size_t check_roundtrip(const Impl& impl, const std::vector<T>& data, std::string& first_diff)
{
    char buf[64];
    size_t failures = 0;
    for (T v : data) {
        if (!std::isfinite(v)) continue;  // Inf/NaN spelling is impl-defined.
        std::memset(buf, 0, sizeof(buf));
        size_t n = impl.fn(v, buf);
        if (n < sizeof(buf)) buf[n] = '\0';
        T parsed;
        if constexpr (std::is_same_v<T, double>) parsed = std::strtod(buf, nullptr);
        else                                     parsed = std::strtof(buf, nullptr);
        if (!bit_equal(v, parsed)) {
            ++failures;
            if (first_diff.empty()) {
                char src[64];
                std::snprintf(src, sizeof(src), "%.17g", double(v));
                first_diff = std::string("input=") + src + " output=" + buf;
            }
        }
    }
    return failures;
}

// ---------------------------------------------------------------------------
// Test 2: Cross-implementation agreement on the represented value
//
// For every input, parse each implementation's output back to a double via
// `std::strtod` and verify all parsed values are bit-equal across all
// implementations. (The combination of "all round-trip to the source" plus
// "all parse to the same double" is the strongest cross-check we can do
// without exhaustive enumeration of all doubles.)
// ---------------------------------------------------------------------------

size_t check_cross_agreement(const std::vector<double>& data, std::string& first_diff)
{
    char bufs[std::size(kDouble)][64];
    size_t disagreements = 0;
    for (double v : data) {
        if (!std::isfinite(v)) continue;
        for (size_t i = 0; i < std::size(kDouble); ++i) {
            std::memset(bufs[i], 0, sizeof(bufs[i]));
            size_t n = kDouble[i].fn(v, bufs[i]);
            if (n < sizeof(bufs[i])) bufs[i][n] = '\0';
        }
        // Compare each parsed value to the first one.
        double v0 = std::strtod(bufs[0], nullptr);
        for (size_t i = 1; i < std::size(kDouble); ++i) {
            double vi = std::strtod(bufs[i], nullptr);
            if (!bit_equal(v0, vi)) {
                ++disagreements;
                if (first_diff.empty()) {
                    char src[64];
                    std::snprintf(src, sizeof(src), "%.17g", v);
                    first_diff = std::string("input=") + src
                        + " " + kDouble[0].name + "=\"" + bufs[0] + "\""
                        + " " + kDouble[i].name + "=\"" + bufs[i] + "\"";
                }
                break;  // Only count one mismatch per input.
            }
        }
    }
    return disagreements;
}

// ---------------------------------------------------------------------------
// Test 3: compact reconstruction and fused ablation are byte-transparent
// ---------------------------------------------------------------------------

size_t check_fpfmt_equivalence(const std::vector<double>& data, std::string& first_diff)
{
    char full[64], compact[64], fused[64];
    size_t failures = 0;
    for (double v : data) {
        size_t nf = d_fpfmt_full(v, full);
        size_t nc = d_fpfmt_compact(v, compact);
        size_t na = d_fpfmt_fused(v, fused);
        if (nf == nc && nf == na &&
            std::memcmp(full, compact, nf) == 0 &&
            std::memcmp(full, fused, nf) == 0) {
            continue;
        }
        ++failures;
        if (first_diff.empty()) {
            char src[64];
            std::snprintf(src, sizeof(src), "%.17g", v);
            first_diff = std::string("input=") + src
                + " full=\"" + std::string(full, nf) + "\""
                + " compact=\"" + std::string(compact, nc) + "\""
                + " fused=\"" + std::string(fused, na) + "\"";
        }
    }
    return failures;
}

// ---------------------------------------------------------------------------
// Dataset construction
// ---------------------------------------------------------------------------

std::vector<double> make_double_dataset(size_t n_random)
{
    std::mt19937_64 rng(0xC0FFEE);
    std::vector<double> out;
    out.reserve(n_random + 64);

    // 60 % typical, 20 % small, 20 % large (log-uniform).
    std::uniform_real_distribution<double> log_typical(-10.0, 10.0);
    std::uniform_real_distribution<double> log_small(-300.0, -10.0);
    std::uniform_real_distribution<double> log_large(10.0, 300.0);
    for (size_t i = 0; i < n_random; ++i) {
        double sign = (rng() & 1) ? 1.0 : -1.0;
        uint32_t b = rng() % 100;
        double v = (b < 60) ? std::pow(10.0, log_typical(rng))
                  : (b < 80) ? std::pow(10.0, log_small(rng))
                              : std::pow(10.0, log_large(rng));
        out.push_back(sign * v);
    }

    // Edge cases.
    out.push_back(0.0);
    out.push_back(-0.0);
    out.push_back(1.0);
    out.push_back(-1.0);
    out.push_back(0.1);
    out.push_back(0.2);
    out.push_back(0.3);
    out.push_back(0.5);
    out.push_back(2.0);
    out.push_back(10.0);
    out.push_back(100.0);
    out.push_back(1e-300);
    out.push_back(1e300);
    out.push_back(std::numeric_limits<double>::min());
    out.push_back(std::numeric_limits<double>::denorm_min());
    out.push_back(std::numeric_limits<double>::max());
    out.push_back(2.2250738585072014e-308);
    out.push_back(123.456789);
    out.push_back(1.2345e23);
    out.push_back(1234567890.123456);

    // Historic dtoa-bug values (see Steele/White, Loitsch, Adams).
    out.push_back(2.2250738585072013830902327173324040642192159804623318306e-308);  // pre-2010 strtod bug
    out.push_back(0.000123);
    out.push_back(123e-300);
    out.push_back(9.999999999999998e-300);
    out.push_back(1.7976931348623157e308);                                          // DBL_MAX
    out.push_back(4.9406564584124654e-324);                                         // smallest subnormal
    out.push_back(5e-324);
    out.push_back(1e-200);
    out.push_back(1e-100);
    out.push_back(1e-50);
    out.push_back(1e-22);
    out.push_back(1.2345678e30);
    out.push_back(2.5e-323);                                                        // mid-subnormal
    out.push_back(7.5e-323);

    // Powers of 2 (exact representations).
    for (int e = -1074; e <= 1023; e += 137) {
        out.push_back(std::ldexp(1.0, e));
    }

    // Halfway values (round-to-even tie-breaking torture).
    out.push_back(2.5);
    out.push_back(3.5);
    out.push_back(0.125);
    out.push_back(0.625);

    return out;
}

std::vector<float> make_float_dataset(size_t n_random)
{
    std::mt19937 rng(0xC0FFEE);
    std::vector<float> out;
    out.reserve(n_random + 32);
    std::uniform_real_distribution<float> log_typical(-10.0f, 10.0f);
    for (size_t i = 0; i < n_random; ++i) {
        float sign = (rng() & 1) ? 1.0f : -1.0f;
        out.push_back(sign * std::pow(10.0f, log_typical(rng)));
    }
    out.push_back(0.0f);
    out.push_back(-0.0f);
    out.push_back(1.0f);
    out.push_back(0.1f);
    out.push_back(0.2f);
    out.push_back(0.3f);
    out.push_back(std::numeric_limits<float>::min());
    out.push_back(std::numeric_limits<float>::denorm_min());
    out.push_back(std::numeric_limits<float>::max());
    out.push_back(123.456f);
    out.push_back(1.2345e23f);
    out.push_back(std::ldexp(1.0f, -149));  // smallest subnormal
    return out;
}

// ---------------------------------------------------------------------------
// Test 5: Exhaustive float (4 G iterations, opt-in)
// ---------------------------------------------------------------------------

template<class Impl>
size_t exhaustive_float(const Impl& impl, std::string& first_diff, size_t* shortness_failures)
{
    char buf[64];
    size_t roundtrip_fails = 0;
    *shortness_failures = 0;
    constexpr uint32_t total = uint32_t(-1);
    auto t0 = std::chrono::steady_clock::now();
    for (uint64_t i = 0; i <= total; ++i) {
        uint32_t bits = uint32_t(i);
        float v = std::bit_cast<float>(bits);
        if (!std::isfinite(v)) continue;
        std::memset(buf, 0, sizeof(buf));
        size_t n = impl.fn(v, buf);
        if (n < sizeof(buf)) buf[n] = '\0';
        float parsed = std::strtof(buf, nullptr);
        if (!bit_equal(v, parsed)) {
            ++roundtrip_fails;
            if (first_diff.empty()) {
                char src[64];
                std::snprintf(src, sizeof(src), "%.9g", double(v));
                first_diff = std::string("bits=0x") + std::to_string(bits) + " input=" + src + " output=" + buf;
            }
        }
        if ((i & 0x0FFFFFFFull) == 0 && i != 0) {
            auto dt = std::chrono::steady_clock::now() - t0;
            double pct = 100.0 * double(i) / double(total);
            std::printf("    progress %5.1f%%  %lld ms\n", pct,
                        (long long)std::chrono::duration_cast<std::chrono::milliseconds>(dt).count());
        }
    }
    return roundtrip_fails;
}

}  // namespace

int main(int argc, char** argv)
{
    bool exhaustive = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--exhaustive-float") exhaustive = true;
    }

    std::printf("# dtoa correctness tests\n\n");
    std::printf("Compiler: ");
#if defined(__clang__)
    std::printf("clang %d.%d.%d\n\n", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
    std::printf("gcc %d.%d.%d\n\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
    std::printf("unknown\n\n");
#endif

    constexpr size_t kDoubleN = 10'000'000;
    constexpr size_t kFloatN = 1'000'000;
    std::printf("Dataset sizes: %zu doubles, %zu floats\n\n", kDoubleN, kFloatN);

    auto ddata = make_double_dataset(kDoubleN);
    auto fdata = make_float_dataset(kFloatN);

    bool all_ok = true;

    // ---- Test 1: round-trip (double) ----
    std::printf("## 1. Round-trip (double, %zu inputs)\n\n", ddata.size());
    std::printf("| Implementation     | Failures | First mismatch |\n");
    std::printf("|--------------------|---------:|----------------|\n");
    for (const auto& impl : kDouble) {
        std::string first;
        size_t fails = check_roundtrip(impl, ddata, first);
        if (fails) all_ok = false;
        std::printf("| %-18s | %8zu | %s |\n", impl.name, fails, first.empty() ? "—" : first.c_str());
    }

    // ---- Test 1b: round-trip (float) ----
    std::printf("\n## 1b. Round-trip (float, %zu inputs)\n\n", fdata.size());
    std::printf("| Implementation     | Failures | First mismatch |\n");
    std::printf("|--------------------|---------:|----------------|\n");
    for (const auto& impl : kFloat) {
        std::string first;
        size_t fails = check_roundtrip(impl, fdata, first);
        if (fails) all_ok = false;
        std::printf("| %-18s | %8zu | %s |\n", impl.name, fails, first.empty() ? "—" : first.c_str());
    }

    // ---- Test 2: cross-implementation agreement ----
    std::printf("\n## 2. Cross-implementation agreement (double, %zu inputs)\n\n", ddata.size());
    std::printf("Each impl's output is parsed via `std::strtod`; all parsed doubles must be bit-equal.\n");
    std::printf("Catches \"impl-A and impl-B emit different decimal strings that round to different doubles\".\n\n");
    {
        std::string first;
        size_t disagreements = check_cross_agreement(ddata, first);
        if (disagreements) all_ok = false;
        std::printf("| Disagreements | First mismatch |\n");
        std::printf("|--------------:|----------------|\n");
        std::printf("| %13zu | %s |\n", disagreements, first.empty() ? "—" : first.c_str());
    }

    // ---- Test 3: compact/fused output must equal full fpfmt byte-for-byte ----
    std::printf("\n## 3. fpfmt output equivalence (full / compact / fused)\n\n");
    {
        std::string first;
        size_t failures = check_fpfmt_equivalence(ddata, first);
        if (failures) all_ok = false;
        std::printf("| Failures | First mismatch |\n");
        std::printf("|---------:|----------------|\n");
        std::printf("| %8zu | %s |\n", failures, first.empty() ? "—" : first.c_str());
    }

    // ---- Test 4: exhaustive float (opt-in) ----
    if (exhaustive) {
        std::printf("\n## 4. Exhaustive float (all 2^32 bit patterns)\n\n");
        std::printf("| Implementation     | Round-trip fails |  Time   |\n");
        std::printf("|--------------------|-----------------:|--------:|\n");
        for (const auto& impl : kFloat) {
            auto t0 = std::chrono::steady_clock::now();
            std::string first;
            size_t shortness = 0;
            size_t fails = exhaustive_float(impl, first, &shortness);
            auto dt = std::chrono::steady_clock::now() - t0;
            double sec = std::chrono::duration<double>(dt).count();
            if (fails) all_ok = false;
            std::printf("| %-18s | %16zu | %5.1f s |\n", impl.name, fails, sec);
            if (!first.empty()) std::printf("    First mismatch: %s\n", first.c_str());
        }
    } else {
        std::printf("\n## 4. Exhaustive float — SKIPPED (run with `--exhaustive-float` to enable; ~30 s per impl)\n");
    }

    std::printf("\n%s\n", all_ok ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
    return all_ok ? 0 : 1;
}
