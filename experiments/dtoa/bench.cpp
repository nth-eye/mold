// Benchmark harness for shortest-decimal float-to-string algorithms.
//
// Measures Dragonbox-full, Dragonbox-compact, xjb64-full, xjb64-compressed,
// and Schubfach-mini against a fixed dataset of doubles. Each implementation
// is wrapped in a thin lambda that writes into a 64-byte buffer; the timing
// loop is identical across implementations.
//
// Sanity: every output is parsed back via `std::strtod` and compared against
// the source value byte-for-byte (NaN handled via bit-equal comparison).

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "dragonbox/dragonbox_to_chars.h"
#include "third_party/schubfach_mini/schubfach.h"
#include "third_party/xjb/ftoa.h"
#include "third_party/xjb_constexpr/xjb64_comp.h"
#include "third_party/fpfmt/fpfmt_fast.h"
#include "third_party/fpfmt/fpfmt_compact.h"

// xjb compressed lives in a different namespace.
namespace xjb_comp {
char* xjb64_comp(double v, char* buf);
}

namespace {

// ---------------------------------------------------------------------------
// Dataset construction
// ---------------------------------------------------------------------------

// 10^k for k in [1,6], for building k-significant-digit test values.
static uint32_t kPow10U64Small(int k)
{
    uint32_t v = 1;
    for (int j = 0; j < k; ++j) v *= 10;
    return v;
}

// When DTOA_TYPICAL is set in the environment, all values come from the
// "typical" bucket ([1e-10, 1e10] log-uniform) — models real JSON traffic
// where decimal exponents cluster near zero.
std::vector<double> make_dataset(size_t n)
{
    std::mt19937_64 rng(0xC0FFEE);
    std::vector<double> out;
    out.reserve(n);

    // 60% typical doubles in [1e-10, 1e10] uniformly distributed in log space.
    std::uniform_real_distribution<double> log_typical(-10.0, 10.0);
    // 20% small magnitudes [1e-300, 1e-10].
    std::uniform_real_distribution<double> log_small(-300.0, -10.0);
    // 20% large magnitudes [1e10, 1e300].
    std::uniform_real_distribution<double> log_large(10.0, 300.0);

    // DTOA_SHORT: model real sensor/config/JSON values — few significant
    // digits (1..6). Build each from a short decimal string so its SHORTEST
    // form is genuinely short (e.g. "23.5", "1013.25", "0.042"). This is the
    // workload the fixed-17 formatter over-serves and where length-adaptive
    // emission should pay off.
    const bool short_mode = std::getenv("DTOA_SHORT");
    std::uniform_int_distribution<int> nsig(1, 6);
    std::uniform_int_distribution<int> dexp(-4, 4);
    for (size_t i = 0; i < n; ++i) {
        double sign = (rng() & 1) ? 1.0 : -1.0;
        double v = 0.0;
        if (short_mode) {
            int k = nsig(rng);
            uint32_t mant = 1 + rng() % kPow10U64Small(k);   // k-digit mantissa
            char buf[32];
            std::snprintf(buf, sizeof buf, "%ue%d", mant, dexp(rng) - (k - 1));
            out.push_back(sign * std::strtod(buf, nullptr));
            continue;
        }
        uint32_t bucket = std::getenv("DTOA_TYPICAL") ? 0 : rng() % 100;
        if (bucket < 60) {
            v = std::pow(10.0, log_typical(rng));
        } else if (bucket < 80) {
            v = std::pow(10.0, log_small(rng));
        } else {
            v = std::pow(10.0, log_large(rng));
        }
        out.push_back(sign * v);
    }

    // Edge cases appended at the tail.
    out.push_back(0.0);
    out.push_back(-0.0);
    out.push_back(1.0);
    out.push_back(0.1);
    out.push_back(0.2);
    out.push_back(0.3);
    out.push_back(1e-300);
    out.push_back(1e300);
    out.push_back(std::numeric_limits<double>::min());            // smallest normal
    out.push_back(std::numeric_limits<double>::denorm_min());     // smallest subnormal
    out.push_back(std::numeric_limits<double>::max());
    out.push_back(123.456789);
    out.push_back(1.2345e23);
    out.push_back(2.2250738585072014e-308);                       // edge of subnormal
    out.push_back(1234567890.123456);

    return out;
}

// ---------------------------------------------------------------------------
// Implementation wrappers
// ---------------------------------------------------------------------------

using write_fn = size_t (*)(double, char*);

size_t write_dragonbox_full(double v, char* buf)
{
    char* end = jkj::dragonbox::to_chars_n(v, buf, jkj::dragonbox::policy::cache::full);
    return size_t(end - buf);
}

size_t write_dragonbox_compact(double v, char* buf)
{
    char* end = jkj::dragonbox::to_chars_n(v, buf, jkj::dragonbox::policy::cache::compact);
    return size_t(end - buf);
}

size_t write_xjb_full(double v, char* buf)
{
    char* end = xjb_ftoa(v, buf);
    return size_t(end - buf);  // xjb_ftoa returns pointer to null terminator
}

size_t write_xjb_compressed(double v, char* buf)
{
    char* end = xjb_comp::xjb64_comp(v, buf);
    return size_t(end - buf);
}

size_t write_xjb_constexpr(double v, char* buf)
{
    char* end = xjb_cx_comp::xjb64_comp(v, buf);
    return size_t(end - buf);
}

size_t write_schubfach_mini(double v, char* buf)
{
    schubfach::dtoa(v, buf);
    return std::strlen(buf);
}

size_t write_fpfmt(double v, char* buf)
{
    return size_t(fpfmt_fast::to_chars(v, buf));
}

size_t write_fpfmt_compact(double v, char* buf)
{
    return size_t(fpfmt_compact::to_chars(v, buf));
}

size_t write_fpfmt_fused(double v, char* buf)
{
    return size_t(fpfmt_fast::to_chars_fused(v, buf));
}

// Core-only ablations: conversion without digit formatting. Not
// round-trip-verifiable (raw integers in the buffer), flagged no_verify.
size_t core_fpfmt(double v, char* buf)
{
    auto [d, p] = fpfmt_fast::shortest(v);
    std::memcpy(buf, &d, 8);
    std::memcpy(buf + 8, &p, 4);
    return 12;
}

size_t core_fpfmt_compact(double v, char* buf)
{
    auto [d, p] = fpfmt_compact::shortest(v);
    std::memcpy(buf, &d, 8);
    std::memcpy(buf + 8, &p, 4);
    return 12;
}

size_t core_dragonbox(double v, char* buf)
{
    if (v == 0.0 || !std::isfinite(v)) { buf[0] = '0'; return 1; }
    auto dec = jkj::dragonbox::to_decimal(v, jkj::dragonbox::policy::cache::full);
    std::memcpy(buf, &dec.significand, 8);
    std::memcpy(buf + 8, &dec.exponent, 4);
    return 12;
}

struct impl_t {
    const char* name;
    write_fn fn;
    bool no_verify = false;
};

const impl_t kImpls[] = {
    {"dragonbox-full",    write_dragonbox_full},
    {"dragonbox-compact", write_dragonbox_compact},
    {"xjb64-full",        write_xjb_full},
    {"xjb64-compressed",  write_xjb_compressed},
    {"xjb64-constexpr",   write_xjb_constexpr},
    {"schubfach-mini",    write_schubfach_mini},
    {"fpfmt",             write_fpfmt},
    {"fpfmt-compact",     write_fpfmt_compact},
    {"fpfmt-fused",       write_fpfmt_fused},
    {"core-fpfmt",        core_fpfmt, true},
    {"core-fpfmt-compact", core_fpfmt_compact, true},
    {"core-dragonbox",    core_dragonbox, true},
};

// ---------------------------------------------------------------------------
// Round-trip verification
// ---------------------------------------------------------------------------

bool bit_equal(double a, double b)
{
    return std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b);
}

bool round_trip_ok(write_fn fn, const std::vector<double>& data, size_t& failures, std::string& first_diff)
{
    failures = 0;
    char buf[64];
    for (double v : data) {
        std::memset(buf, 0, sizeof(buf));
        size_t n = fn(v, buf);
        // Ensure null termination for strtod.
        if (n < sizeof(buf)) {
            buf[n] = '\0';
        } else {
            buf[sizeof(buf) - 1] = '\0';
        }
        // Skip non-finite — implementations may legitimately differ on inf/nan spelling
        // but parsing nan/inf back as a double depends on locale. Keep the round-trip
        // check restricted to finite values, since that's the only case the algorithms
        // claim correctly-rounded shortest decimal for.
        if (!std::isfinite(v)) continue;

        char* end = nullptr;
        double parsed = std::strtod(buf, &end);
        if (!bit_equal(v, parsed)) {
            ++failures;
            if (first_diff.empty()) {
                char src[64];
                std::snprintf(src, sizeof(src), "%.17g", v);
                first_diff = std::string("input=") + src + " output=" + buf;
            }
        }
    }
    return failures == 0;
}

// ---------------------------------------------------------------------------
// Benchmark
// ---------------------------------------------------------------------------

struct bench_result_t {
    double mean_ns;
    double median_ns;
    double stddev_ns;
    double min_ns;
};

bench_result_t run_bench(write_fn fn, const std::vector<double>& data, size_t inner_iters, size_t outer_runs)
{
    char buf[64];
    // Warmup.
    for (size_t i = 0; i < 3; ++i) {
        for (double v : data) {
            fn(v, buf);
        }
    }

    std::vector<double> samples;
    samples.reserve(outer_runs);
    using clk = std::chrono::steady_clock;
    for (size_t r = 0; r < outer_runs; ++r) {
        auto t0 = clk::now();
        for (size_t inner = 0; inner < inner_iters; ++inner) {
            for (double v : data) {
                size_t n = fn(v, buf);
                // Defeat dead-store elimination of the buffer.
                asm volatile("" ::"r"(buf[0]), "r"(n) : "memory");
            }
        }
        auto t1 = clk::now();
        double total_ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        double per_call_ns = total_ns / double(data.size() * inner_iters);
        samples.push_back(per_call_ns);
    }

    std::sort(samples.begin(), samples.end());
    bench_result_t out{};
    out.median_ns = samples[samples.size() / 2];
    out.min_ns = samples.front();
    double sum = 0;
    for (double s : samples) sum += s;
    out.mean_ns = sum / samples.size();
    double var = 0;
    for (double s : samples) {
        double d = s - out.mean_ns;
        var += d * d;
    }
    out.stddev_ns = std::sqrt(var / samples.size());
    return out;
}

}  // namespace

int main()
{
    std::printf("# dtoa shootout\n\n");
    std::printf("Dataset: 1,000,015 doubles (1M random + 15 edge cases)\n");
    std::printf("Outer runs: 11; inner iterations per run: 4\n");
    std::printf("Compiler: ");
#if defined(__clang__)
    std::printf("clang %d.%d.%d\n", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
    std::printf("gcc %d.%d.%d\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
    std::printf("unknown\n");
#endif

    auto data = make_dataset(1'000'000);

    std::printf("\n## Round-trip verification\n\n");
    std::printf("| Implementation     | Failures | First mismatch                                    |\n");
    std::printf("|--------------------|---------:|---------------------------------------------------|\n");
    bool all_ok = true;
    for (const auto& impl : kImpls) {
        if (impl.no_verify) continue;
        size_t failures = 0;
        std::string first;
        round_trip_ok(impl.fn, data, failures, first);
        if (failures != 0) all_ok = false;
        std::printf("| %-18s | %8zu | %-49s |\n", impl.name, failures,
                    first.empty() ? "—" : first.c_str());
    }
    if (!all_ok) {
        std::fprintf(stderr, "\nWARNING: at least one implementation failed round-trip.\n");
    }

    std::printf("\n## Throughput\n\n");
    std::printf("| Implementation     | min ns/call | median ns/call | mean ns/call | stddev |\n");
    std::printf("|--------------------|------------:|---------------:|-------------:|-------:|\n");
    for (const auto& impl : kImpls) {
        bench_result_t r = run_bench(impl.fn, data, 4, 11);
        std::printf("| %-18s | %11.2f | %14.2f | %12.2f | %6.2f |\n",
                    impl.name, r.min_ns, r.median_ns, r.mean_ns, r.stddev_ns);
    }

    return all_ok ? 0 : 1;
}
