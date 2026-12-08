// fpfmt-fast: full-table binding for the shared unrounded-scaling algorithm.
// Source attribution, algorithm notes, and common implementation live in
// fpfmt_shared.h.

#ifndef MOLD_CONV_FPFMT_FAST_H
#define MOLD_CONV_FPFMT_FAST_H

#include "fpfmt_shared.h"
#include "fpfmt_fast_table.h"

namespace fpfmt_fast {

constexpr fpfmt::scaler_t prescale(int e, int p, int lp)
{
    const u64_pair_t pm = k_pow10_tab[p - fpfmt::k_pow10_min];
    return {pm.hi, pm.lo, -(e + lp + 3)};
}

// Full-table research ablation: scale the midpoint and both bounds from one
// wide product. This is slower than the shared unfused core on measured hosts.
constexpr fpfmt::unrounded uscale_from_product(
    fpfmt::uint128_t product, uint64_t x, fpfmt::scaler_t c)
{
    const unsigned s = unsigned(c.s) & 63;
    uint64_t hi = fpfmt::u128_hi(product);
    uint64_t mid = fpfmt::u128_lo(product);
    uint64_t sticky = 1;
    if ((hi & ((uint64_t(1) << s) - 1)) == 0) {
        uint64_t mid2 = fpfmt::u128_hi(fpfmt::u128_mul(x, c.lo));
        sticky = uint64_t(mid - mid2) > 1;
        hi -= (mid < mid2);
    }
    return ((c.s < 64) ? (hi >> s) : 0) | sticky;
}

template <fpfmt::scaler_t (*prescale_fn)(int, int, int)>
constexpr fpfmt::decimal_t shortest_fused_impl(double f)
{
    constexpr int k_short_min_exp = -1085;

    auto [m, e] = fpfmt::unpack64(f);

    int p;
    int z = 11;
    int lo_sh;
    if (m == (uint64_t(1) << 63) && e > k_short_min_exp) {
        p = -fpfmt::skewed(e + z);
        lo_sh = z - 2;
    } else {
        if (e < k_short_min_exp) {
            z = 11 + (k_short_min_exp - e);
        }
        p = -fpfmt::log10_pow2(e + z);
        lo_sh = z - 1;
    }
    const int hi_sh = z - 1;
    const fpfmt::unrounded odd = (m >> z) & 1;

    const fpfmt::scaler_t pre = prescale_fn(e, p, fpfmt::log2_pow10(p));

    const fpfmt::uint128_t product = fpfmt::u128_mul(m, pre.hi);
    const fpfmt::uint128_t min_product =
        fpfmt::u128_sub(product, fpfmt::u128_shl64(pre.hi, lo_sh));
    const fpfmt::uint128_t max_product =
        fpfmt::u128_add(product, fpfmt::u128_shl64(pre.hi, hi_sh));

    uint64_t dmin = fpfmt::u_ceil(
        uscale_from_product(min_product, m - (uint64_t(1) << lo_sh), pre) + odd);
    uint64_t dmax = fpfmt::u_floor(
        uscale_from_product(max_product, m + (uint64_t(1) << hi_sh), pre) - odd);

    if (uint64_t d = dmax / 10; d * 10 >= dmin) {
        return fpfmt::trim_zeros(d, -(p - 1));
    }
    uint64_t d = dmin;
    if (d < dmax) {
        d = fpfmt::u_round(uscale_from_product(product, m, pre));
    }
    return {d, -p};
}

constexpr fpfmt::decimal_t shortest_fused(double f)
{
    return shortest_fused_impl<prescale>(f);
}

constexpr fpfmt::decimal_t shortest(float f)
{
    return fpfmt::shortest_impl<prescale>(f);
}

constexpr fpfmt::decimal_t shortest(double f)
{
    return fpfmt::shortest_impl<prescale>(f);
}

constexpr float parse32(uint64_t d, int p)
{
    return fpfmt::parse_impl<prescale, float>(d, p);
}

constexpr double parse(uint64_t d, int p)
{
    return fpfmt::parse_impl<prescale, double>(d, p);
}

constexpr int to_chars(float v, char* buf)
{
    return fpfmt::to_chars_impl<float, shortest>(v, buf);
}

constexpr int to_chars(double v, char* buf)
{
    return fpfmt::to_chars_impl<double, shortest>(v, buf);
}

constexpr int to_chars_fused(double v, char* buf)
{
    return fpfmt::to_chars_impl<double, shortest_fused>(v, buf);
}

constexpr bool parse_text(const char* s, size_t len, float& out)
{
    return fpfmt::parse_text_impl<prescale>(s, len, out);
}

constexpr bool parse_text(const char* s, size_t len, double& out)
{
    return fpfmt::parse_text_impl<prescale>(s, len, out);
}

}

#endif
