// fpfmt-compact: research variant of fpfmt (research.swtch.com/fp) with
//
//  1. Compressed power table: 1,112 B instead of 10,960 B (9.9x).
//     Exactness-critical entries (|p| <= 27, the only band where scaled
//     results can be exact quarter-integers) plus four margin-exception
//     entries are stored exactly; every other entry is reconstructed at
//     runtime as ceil(base(10^27j) * lj(5^k) / 2^t) -- a one-sided
//     approximation with error < 2.52 ulp, verified admissible per entry
//     by exact continued-fraction worst-case analysis over all reachable
//     scaled inputs (see results.md).
//
//  2. Fused Short: the three uscale calls share one 64x64->128 multiply.
//     min/max = m -/+ 2^(z-1) (2^(z-2) skewed), so their 128-bit products
//     are exact shift-adds of the center product: (m+/-d)*hi = m*hi +/- (hi<<log2 d).
//     Bit-identical to the unfused algorithm by construction.
//
// Everything else (unrounded algebra, Parse, digit formatting) is shared
// with fpfmt.h. Same author attribution and scope notes apply.

#pragma once

#include <bit>
#include <cstdint>

#include "fpfmt.h"
#include "fpfmt_compact_table.h"

namespace fpfmt_compact {

using fpfmt::decimal_t;
using fpfmt::scaler_t;
using fpfmt::unrounded;
using fpfmt::u128;
using fpfmt::u128_mul;
using fpfmt::u128_shl64;
using fpfmt::u128_add;
using fpfmt::u128_sub;
using fpfmt::u128_add64;
using fpfmt::u128_or64;
using fpfmt::u128_shl1;
using fpfmt::u128_hi;
using fpfmt::u128_lo;

// ---------------------------------------------------------------------------
// Compact prescale: table lookup or runtime reconstruction.
// ---------------------------------------------------------------------------

constexpr scaler_t prescale(int e, int p, int lp)
{
    uint64_t hi, lo;
    if (-27 <= p && p <= 27) {
        // Exact band: the only entries whose scaled results can be exact
        // quarter-integers. One range check keeps real-world (small-|p|)
        // traffic on a uniform, predictable path.
        hi = kExact[p + 27].hi;
        lo = kExact[p + 27].lo;
    } else if (p == kExcKey[0] || p == kExcKey[1] || p == kExcKey[2] || p == kExcKey[3]) {
        int i = (p == kExcKey[0]) ? 0 : (p == kExcKey[1]) ? 1 : (p == kExcKey[2]) ? 2 : 3;
        hi = kExc[i].hi;
        lo = kExc[i].lo;
    } else {
        // p = 27j + k, k in [0, 26]; floor division for negative p.
        int j = (p >= 0) ? p / 27 : -((-p + 26) / 27);
        int k = p - 27 * j;
        const pm_pair_t b = kBase[(j < 0) ? j + 13 : j + 11];
        uint64_t f5 = kPow5[k];
        uint64_t F = f5 << std::countl_zero(f5);

        // 192-bit product base * F; keep top 128 with one-sided ceiling.
        u128 ph = u128_mul(b.hi, F);
        u128 pl = u128_mul(b.lo, F);
        u128 top = u128_add64(ph, u128_hi(pl));      // ph + (pl >> 64)
        uint64_t low = u128_lo(pl);

        // Normalize to [2^127, 2^128) with a one-sided ceiling. Uses only
        // CONSTANT shifts: the "branchless" variable-shift form (sh<<var) was
        // measured neutral on OoO (dependency-bound, not branch-bound) and
        // *worse* on Cortex-M33, where a 64-bit variable shift lowers to
        // IT-guarded Thumb sequences (7 IT blocks vs 1 here). Constant shifts
        // win on both. The branch below is the only conditional and is cheap.
        u128 R;
        if ((u128_hi(top) >> 63) & 1) {               // top >> 127
            R = u128_add64(top, low != 0);            // t = 64
        } else {
            R = u128_or64(u128_shl1(top), low >> 63); // t = 63
            R = u128_add64(R, (low << 1) != 0);
        }
        // Verified offline: R in [2^127, 2^128 - 2^64) for every reachable p,
        // so the ceiling increments cannot overflow.
        hi = u128_hi(R) + (u128_lo(R) != 0);
        lo = (uint64_t)(0 - u128_lo(R));              // hi*2^64 - R
    }
    return {hi, lo, -(e + lp + 3)};
}

// ---------------------------------------------------------------------------
// uscale on a precomputed 128-bit product A = x * c.hi (fused Short helper).
// Semantics identical to fpfmt::uscale.
// ---------------------------------------------------------------------------

constexpr unrounded uscale_from_A(u128 A, uint64_t x, scaler_t c)
{
    const unsigned s = unsigned(c.s) & 63;
    uint64_t hi = u128_hi(A);
    uint64_t mid = u128_lo(A);
    uint64_t sticky = 1;
    if ((hi & ((uint64_t(1) << s) - 1)) == 0) {
        uint64_t mid2 = u128_hi(u128_mul(x, c.lo));
        sticky = uint64_t(mid - mid2) > 1;
        hi -= (mid < mid2);
    }
    return ((c.s < 64) ? (hi >> s) : 0) | sticky;
}

// ---------------------------------------------------------------------------
// Fused Short: one wide multiply for all three scaled values.
// ---------------------------------------------------------------------------

template <scaler_t (*Prescale)(int, int, int)>
constexpr decimal_t Short_impl(double f)
{
    constexpr int kShortMinExp = -1085;

    auto [m, e] = fpfmt::unpack64(f);

    int p;
    int z = 11;
    int lo_sh;                                   // log2 of the min-side offset
    if (m == (uint64_t(1) << 63) && e > kShortMinExp) {
        p = -fpfmt::skewed(e + z);
        lo_sh = z - 2;
    } else {
        if (e < kShortMinExp) {
            z = 11 + (kShortMinExp - e);
        }
        p = -fpfmt::log10Pow2(e + z);
        lo_sh = z - 1;
    }
    const int hi_sh = z - 1;
    const unrounded odd = (m >> z) & 1;

    const scaler_t pre = Prescale(e, p, fpfmt::log2Pow10(p));

    const u128 A = u128_mul(m, pre.hi);                     // the one multiply
    const u128 Amn = u128_sub(A, u128_shl64(pre.hi, lo_sh));
    const u128 Amx = u128_add(A, u128_shl64(pre.hi, hi_sh));

    uint64_t dmin = fpfmt::u_ceil(uscale_from_A(Amn, m - (uint64_t(1) << lo_sh), pre) + odd);
    uint64_t dmax = fpfmt::u_floor(uscale_from_A(Amx, m + (uint64_t(1) << hi_sh), pre) - odd);

    if (uint64_t d = dmax / 10; d * 10 >= dmin) {
        return fpfmt::trimZeros(d, -(p - 1));
    }
    uint64_t d = dmin;
    if (d < dmax) {
        d = fpfmt::u_round(uscale_from_A(A, m, pre));
    }
    return {d, -p};
}

// Compact table + fused kernel (the headline variant).
constexpr decimal_t Short(double f) { return Short_impl<prescale>(f); }

// Ablation: full 10.9 KB table + fused kernel (isolates fusion from
// reconstruction cost).
constexpr decimal_t Short_fulltab(double f) { return Short_impl<fpfmt::prescale>(f); }

constexpr int to_chars_fulltab_fused(double v, char* buf)
{
    char* s = buf;
    uint64_t bits = std::bit_cast<uint64_t>(v);
    if (bits >> 63) {
        *s++ = '-';
        bits &= ~(uint64_t(1) << 63);
        v = std::bit_cast<double>(bits);
    }
    if (bits == 0) {
        *s++ = '0';
        return int(s - buf);
    }
    if ((bits >> 52) == 0x7ff) {
        const char* t = (bits << 12) ? "nan" : "inf";
        s[0] = t[0]; s[1] = t[1]; s[2] = t[2];
        return int(s - buf) + 3;
    }
    auto [d, p] = Short_fulltab(v);
    return int(s - buf) + fpfmt::Fmt(s, d, p, fpfmt::Digits(d));
}

// ---------------------------------------------------------------------------
// Parse: identical algorithm, compact prescale.
// ---------------------------------------------------------------------------

constexpr double Parse(uint64_t d, int p)
{
    int b = 64 - std::countl_zero(d);
    int lp = fpfmt::log2Pow10(p);
    int e = 53 - b - lp;
    if (e > 1074) e = 1074;
    unrounded u = fpfmt::uscale(d << (64 - b), prescale(e - (64 - b), p, lp));

    int s = u >= fpfmt::u_min(uint64_t(1) << 53);
    u = (u >> s) | (u & 1);
    e = e - s;

    if (e < -971) {
        return __builtin_huge_val();
    }
    return fpfmt::pack64(fpfmt::u_round(u), -e);
}

// ---------------------------------------------------------------------------
// Caller-facing wrappers (mirror fpfmt.h, dispatch to compact internals).
// ---------------------------------------------------------------------------

constexpr int to_chars(double v, char* buf)
{
    char* s = buf;
    uint64_t bits = std::bit_cast<uint64_t>(v);
    if (bits >> 63) {
        *s++ = '-';
        bits &= ~(uint64_t(1) << 63);
        v = std::bit_cast<double>(bits);
    }
    if (bits == 0) {
        *s++ = '0';
        return int(s - buf);
    }
    if ((bits >> 52) == 0x7ff) {
        const char* t = (bits << 12) ? "nan" : "inf";
        s[0] = t[0]; s[1] = t[1]; s[2] = t[2];
        return int(s - buf) + 3;
    }
    auto [d, p] = Short(v);
    return int(s - buf) + fpfmt::Fmt(s, d, p, fpfmt::Digits(d));
}

constexpr bool ParseText(const char* s, size_t len, double& out)
{
    constexpr int kMaxDigits = 19;
    auto isDigit = [](char c) { return uint8_t(c - '0') <= 9; };

    uint64_t d = 0;
    int frac = 0;
    int sig = 0;
    bool seen = false;
    size_t i = 0;

    while (i < len && s[i] == '0') { i++; seen = true; }
    for (; i < len && isDigit(s[i]); i++, sig++) {
        d = d * 10 + uint64_t(s[i] - '0');
    }
    if (sig > kMaxDigits) return false;
    if (i < len && s[i] == '.') {
        i++;
        if (d == 0) {
            while (i < len && s[i] == '0') { i++; frac++; seen = true; }
        }
        for (; i < len && isDigit(s[i]); i++, sig++, frac++) {
            d = d * 10 + uint64_t(s[i] - '0');
            seen = true;
        }
        if (sig > kMaxDigits) return false;
    }
    if (!seen && sig == 0) return false;

    int p = 0;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        int sign = +1;
        if (i < len) {
            if (s[i] == '-') { sign = -1; i++; }
            else if (s[i] == '+') { i++; }
        }
        if (i >= len || len - i > 3) return false;
        for (; i < len && isDigit(s[i]); i++) {
            p = p * 10 + (s[i] - '0');
        }
        p *= sign;
    }
    if (i != len) return false;
    p -= frac;
    if (d == 0) { out = 0.0; return true; }
    if (p < fpfmt::kPow10Min) { out = 0.0; return true; }
    if (p > 309) { out = __builtin_huge_val(); return true; }
    out = Parse(d, p);
    return true;
}

}    // namespace fpfmt_compact
