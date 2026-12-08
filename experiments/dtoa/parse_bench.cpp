// Benchmark harness for string-to-double parsing.
//
// Contenders:
//   - strtod            (libc baseline)
//   - eisel-lemire      (mold's vendored fast_float, mold::eisel_lemire::from_chars)
//   - fpfmt             (unrounded scaling, research.swtch.com/fp)
//
// Two input sets, both derived from the same value distribution as bench.cpp
// (mt19937_64 seed 0xC0FFEE):
//   - "shortest": each double printed in shortest JSON-style form via
//     xjb_ftoa — the realistic mold workload;
//   - "17-digit": each double printed as %.16e — the pessimal fixed-width
//     form other libraries commonly emit.
//
// Correctness: every parser's output must be bit-equal to the source double
// (all inputs are exact representations, so correctly-rounded parsing must
// recover the original bits).

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "mold/conv/eisel_lemire/fast_float.hpp"
#include "mold/conv/fpfmt/fpfmt_fast.h"
#include "mold/conv/fpfmt/fpfmt_compact.h"
#include "third_party/xjb/ftoa.h"

namespace {

std::vector<double> make_dataset(size_t n)
{
    std::mt19937_64 rng(0xC0FFEE);
    std::vector<double> out;
    out.reserve(n);

    std::uniform_real_distribution<double> log_typical(-10.0, 10.0);
    std::uniform_real_distribution<double> log_small(-300.0, -10.0);
    std::uniform_real_distribution<double> log_large(10.0, 300.0);

    for (size_t i = 0; i < n; ++i) {
        double sign = (rng() & 1) ? 1.0 : -1.0;
        double v = 0.0;
        uint32_t bucket = rng() % 100;
        if (bucket < 60) {
            v = std::pow(10.0, log_typical(rng));
        } else if (bucket < 80) {
            v = std::pow(10.0, log_small(rng));
        } else {
            v = std::pow(10.0, log_large(rng));
        }
        out.push_back(sign * v);
    }

    out.push_back(0.0);
    out.push_back(1.0);
    out.push_back(0.1);
    out.push_back(0.3);
    out.push_back(1e-300);
    out.push_back(1e300);
    out.push_back(std::numeric_limits<double>::min());
    out.push_back(std::numeric_limits<double>::denorm_min());
    out.push_back(std::numeric_limits<double>::max());
    out.push_back(123.456789);
    out.push_back(1.2345e23);
    out.push_back(2.2250738585072014e-308);
    out.push_back(1234567890.123456);

    return out;
}

struct input_t {
    std::string text;
    double want;
};

// Parsers. Each returns the parsed value; sign is handled by the wrapper for
// fpfmt (parse_text follows the post and takes the unsigned payload).

using parse_fn = double (*)(const input_t&);

double parse_strtod(const input_t& in)
{
    return std::strtod(in.text.c_str(), nullptr);
}

double parse_eisel_lemire(const input_t& in)
{
    double v = 0;
    auto r = mold::eisel_lemire::from_chars(in.text.data(), in.text.data() + in.text.size(), v);
    (void)r;
    return v;
}

double parse_fpfmt(const input_t& in)
{
    const char* s = in.text.data();
    size_t len = in.text.size();
    bool neg = len && s[0] == '-';
    if (neg) {
        s++;
        len--;
    }
    double v = 0;
    if (!fpfmt_fast::parse_text(s, len, v)) {
        return std::nan("");
    }
    return neg ? -v : v;
}

double parse_fpfmt_compact(const input_t& in)
{
    const char* s = in.text.data();
    size_t len = in.text.size();
    bool neg = len && s[0] == '-';
    if (neg) {
        s++;
        len--;
    }
    double v = 0;
    if (!fpfmt_compact::parse_text(s, len, v)) {
        return std::nan("");
    }
    return neg ? -v : v;
}

struct impl_t {
    const char* name;
    parse_fn fn;
};

const impl_t kImpls[] = {
    {"strtod",       parse_strtod},
    {"eisel-lemire", parse_eisel_lemire},
    {"fpfmt",        parse_fpfmt},
    {"fpfmt-compact", parse_fpfmt_compact},
};

bool bit_equal(double a, double b)
{
    return std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b);
}

size_t verify(parse_fn fn, const std::vector<input_t>& inputs, std::string& first_diff)
{
    size_t failures = 0;
    for (const auto& in : inputs) {
        double got = fn(in);
        if (!bit_equal(got, in.want)) {
            ++failures;
            if (first_diff.empty()) {
                char msg[128];
                std::snprintf(msg, sizeof(msg), "input=%s want=%.17g got=%.17g",
                    in.text.c_str(), in.want, got);
                first_diff = msg;
            }
        }
    }
    return failures;
}

struct bench_result_t {
    double mean_ns;
    double median_ns;
    double stddev_ns;
    double min_ns;
};

bench_result_t run_bench(parse_fn fn, const std::vector<input_t>& inputs,
    size_t inner_iters, size_t outer_runs)
{
    // Warmup.
    double sink = 0;
    for (size_t i = 0; i < 3; ++i) {
        for (const auto& in : inputs) {
            sink += fn(in);
        }
    }

    std::vector<double> samples;
    samples.reserve(outer_runs);
    using clk = std::chrono::steady_clock;
    for (size_t r = 0; r < outer_runs; ++r) {
        auto t0 = clk::now();
        for (size_t inner = 0; inner < inner_iters; ++inner) {
            for (const auto& in : inputs) {
                double v = fn(in);
                asm volatile("" ::"r"(v) : "memory");
            }
        }
        auto t1 = clk::now();
        double total_ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        samples.push_back(total_ns / double(inputs.size() * inner_iters));
    }
    (void)sink;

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

void run_set(const char* label, const std::vector<input_t>& inputs)
{
    std::printf("\n## %s (%zu inputs)\n\n", label, inputs.size());
    std::printf("| Implementation | Failures | min ns | median ns | mean ns | stddev |\n");
    std::printf("|----------------|---------:|-------:|----------:|--------:|-------:|\n");
    for (const auto& impl : kImpls) {
        std::string diff;
        size_t failures = verify(impl.fn, inputs, diff);
        auto r = run_bench(impl.fn, inputs, 4, 11);
        std::printf("| %-14s | %8zu | %6.2f | %9.2f | %7.2f | %6.2f |\n",
            impl.name, failures, r.min_ns, r.median_ns, r.mean_ns, r.stddev_ns);
        if (failures && !diff.empty()) {
            std::printf("|   first: %s\n", diff.c_str());
        }
    }
}

}    // namespace

int main()
{
    std::printf("# parse shootout\n");

    auto data = make_dataset(1'000'000);

    // Shortest JSON-style strings (xjb_ftoa output).
    std::vector<input_t> shortest;
    shortest.reserve(data.size());
    char buf[64];
    for (double v : data) {
        char* end = xjb_ftoa(v, buf);
        shortest.push_back({std::string(buf, end), v});
    }

    // Explicit underflow-boundary regressions. fpfmt's pack64 helper assumes
    // an in-range exponent; parse_impl must classify this edge first.
    shortest.push_back({"1.003e-324", 0.0});
    shortest.push_back({"2.470328229206232720e-324", 0.0});
    shortest.push_back({
        "2.470328229206232721e-324",
        std::numeric_limits<double>::denorm_min(),
    });
    shortest.push_back({
        "-2.470328229206232721e-324",
        -std::numeric_limits<double>::denorm_min(),
    });

    // 17-significant-digit fixed-width scientific strings.
    std::vector<input_t> wide;
    wide.reserve(data.size());
    for (double v : data) {
        int n = std::snprintf(buf, sizeof(buf), "%.16e", v);
        wide.push_back({std::string(buf, buf + n), v});
    }

    run_set("shortest (JSON-realistic)", shortest);
    run_set("17-digit scientific", wide);

    return 0;
}
