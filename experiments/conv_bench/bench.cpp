// Microbench for mold::to_chars (dtoa) and mold::to_floating (atof).
// Reports median of N runs over a 1M-element dataset.
//
// Build with: clang++ -std=c++20 -O2 -DNDEBUG -I../../include bench.cpp -o bench

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mold/conv/floating.h"

namespace {

template <typename T>
std::vector<T> make_doubles(size_t n)
{
    std::mt19937_64 rng(0xC0FFEE);
    std::vector<T> out;
    out.reserve(n);
    std::uniform_real_distribution<double> log_typ(-10.0, 10.0);
    std::uniform_real_distribution<double> log_sml(-30.0, -10.0);
    std::uniform_real_distribution<double> log_lrg(10.0, 30.0);
    for (size_t i = 0; i < n; ++i) {
        double sign = (rng() & 1) ? 1.0 : -1.0;
        uint32_t b = rng() % 100;
        double v;
        if (b < 60)      v = std::pow(10.0, log_typ(rng));
        else if (b < 80) v = std::pow(10.0, log_sml(rng));
        else             v = std::pow(10.0, log_lrg(rng));
        out.push_back(static_cast<T>(sign * v));
    }
    return out;
}

template <typename T>
std::vector<std::string> make_strings(const std::vector<T>& src)
{
    std::vector<std::string> out;
    out.reserve(src.size());
    char buf[64];
    for (T v : src) {
        char* end = mold::to_chars_unsafe(buf, v);
        out.emplace_back(buf, end);
    }
    return out;
}

using clk = std::chrono::steady_clock;

template <typename Fn>
double median_ns_per_op(Fn body, size_t ops, int runs = 7)
{
    std::vector<double> times;
    times.reserve(runs);
    for (int r = 0; r < runs; ++r) {
        auto t0 = clk::now();
        body();
        auto t1 = clk::now();
        double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
        times.push_back(ns / double(ops));
    }
    std::sort(times.begin(), times.end());
    return times[times.size() / 2];
}

} // namespace

int main()
{
    constexpr size_t N = 1'000'000;
    auto doubles = make_doubles<double>(N);
    auto floats  = make_doubles<float>(N);
    auto dstrs   = make_strings(doubles);
    auto fstrs   = make_strings(floats);

    char buf[64];
    volatile char sink = 0;

    auto bench_to_chars = [&](auto& src) {
        for (auto v : src) {
            char* end = mold::to_chars_unsafe(buf, v);
            sink ^= static_cast<char>(end - buf);
        }
    };
    auto bench_to_floating = [&](auto& src, auto value_tag) {
        using V = decltype(value_tag);
        for (auto& s : src) {
            std::string_view sv = s;
            V v = 0;
            (void)mold::to_floating(v, sv);
            sink ^= static_cast<char>(std::bit_cast<
                std::conditional_t<sizeof(V) == 8, uint64_t, uint32_t>>(v));
        }
    };

    double dtoa_d = median_ns_per_op([&]{ bench_to_chars(doubles); }, N);
    double dtoa_f = median_ns_per_op([&]{ bench_to_chars(floats);  }, N);
    double atof_d = median_ns_per_op([&]{ bench_to_floating(dstrs, double{}); }, N);
    double atof_f = median_ns_per_op([&]{ bench_to_floating(fstrs, float{});  }, N);

    std::printf("dtoa double : %6.2f ns/op\n", dtoa_d);
    std::printf("dtoa float  : %6.2f ns/op\n", dtoa_f);
    std::printf("atof double : %6.2f ns/op\n", atof_d);
    std::printf("atof float  : %6.2f ns/op\n", atof_f);
    return sink ? 0 : 0;
}
