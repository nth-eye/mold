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
//  2. Shared shortest core: fpfmt::shortest_impl is parameterized by its prescale
//     lookup, so compact uses the exact same unfused shortest-decimal logic
//     without copying it. The former shift-add fusion now lives with the
//     full table in fpfmt_fast.h: it was slower on OoO, and the corrected M33
//     probe showed its real pair shifts/carries outweigh the four saved limb
//     multiplies in static code size.
//
// Unrounded algebra, parsing, and digit formatting are shared through
// fpfmt_shared.h. Same author attribution and scope notes apply.

#ifndef MOLD_CONV_FPFMT_COMPACT_H
#define MOLD_CONV_FPFMT_COMPACT_H

#include "fpfmt_shared.h"
#include "fpfmt_compact_table.h"

namespace fpfmt_compact {

using fpfmt::decimal_t;
using fpfmt::scaler_t;
using fpfmt::unrounded;
using fpfmt::uint128_t;
using fpfmt::u128_mul;
using fpfmt::u128_add64;
using fpfmt::u128_or64;
using fpfmt::u128_shl1;
using fpfmt::u128_hi;
using fpfmt::u128_lo;

// ---------------------------------------------------------------------------
// Compact prescale: table lookup or runtime reconstruction.
// ---------------------------------------------------------------------------

// Exact floor(p/27) over the scaler table domain [-343,341]. Shifting the
// domain positive turns signed division into one 32-bit multiply and shift.
constexpr int floor_div27(int p)
{
    return int((uint32_t(p + 351) * 607) >> 14) - 13;
}

constexpr bool floor_div27_valid()
{
    for (int p = fpfmt::k_pow10_min; p <= fpfmt::k_pow10_max; ++p) {
        int q = floor_div27(p);
        if (27 * q > p || p >= 27 * (q + 1)) return false;
    }
    return true;
}
static_assert(floor_div27_valid());

constexpr scaler_t prescale(int e, int p, int lp)
{
    uint64_t hi, lo;
    if (-27 <= p && p <= 27) {
        // Exact band: negative powers need both words; nonnegative powers
        // are normalized 5^p with an exactly-zero low correction word.
        if (p < 0) {
            hi = k_exact_neg[p + 27].hi;
            lo = k_exact_neg[p + 27].lo;
        } else {
            hi = k_pow5_norm[p];
            lo = 0;
        }
    } else if (p == k_exc_key[0] || p == k_exc_key[1] || p == k_exc_key[2] || p == k_exc_key[3]) {
        int i = (p == k_exc_key[0]) ? 0 : (p == k_exc_key[1]) ? 1 : (p == k_exc_key[2]) ? 2 : 3;
        hi = k_exc[i].hi;
        lo = k_exc[i].lo;
    } else {
        // p = 27j + k, k in [0, 26]; floor division for negative p.
        int j = floor_div27(p);
        int k = p - 27 * j;
        const u64_pair_t b = k_base[(j < 0) ? j + 13 : j + 11];
        uint64_t factor = k_pow5_norm[k];

        // 192-bit product base * factor; keep top 128 with one-sided ceiling.
        uint128_t ph = u128_mul(b.hi, factor);
        uint128_t pl = u128_mul(b.lo, factor);
        uint128_t top = u128_add64(ph, u128_hi(pl));      // ph + (pl >> 64)
        uint64_t low = u128_lo(pl);

        // Normalize to [2^127, 2^128) with a one-sided ceiling. Uses only
        // CONSTANT shifts: the "branchless" variable-shift form (sh<<var) was
        // measured neutral on OoO (dependency-bound, not branch-bound) and
        // *worse* on Cortex-M33, where a 64-bit variable shift lowers to
        // IT-guarded Thumb sequences (7 IT blocks vs 1 here). Constant shifts
        // win on both. The branch below is the only conditional and is cheap.
        uint128_t result;
        if ((u128_hi(top) >> 63) & 1) {               // top >> 127
            result = u128_add64(top, low != 0);            // t = 64
        } else {
            result = u128_or64(u128_shl1(top), low >> 63); // t = 63
            result = u128_add64(result, (low << 1) != 0);
        }
        // Verified offline: result in [2^127, 2^128 - 2^64) for every reachable p,
        // so the ceiling increments cannot overflow.
        hi = u128_hi(result) + (u128_lo(result) != 0);
        lo = (uint64_t)(0 - u128_lo(result));              // hi*2^64 - result
    }
    return {hi, lo, -(e + lp + 3)};
}


// Compact table + shared unfused core.
constexpr decimal_t shortest(float f) { return fpfmt::shortest_impl<prescale>(f); }
constexpr decimal_t shortest(double f) { return fpfmt::shortest_impl<prescale>(f); }

// ---------------------------------------------------------------------------
// parse: identical algorithm, compact prescale.
// ---------------------------------------------------------------------------

constexpr float parse32(uint64_t d, int p)
{
    return fpfmt::parse_impl<prescale, float>(d, p);
}

constexpr double parse(uint64_t d, int p)
{
    return fpfmt::parse_impl<prescale, double>(d, p);
}

// ---------------------------------------------------------------------------
// Caller-facing wrappers.
// ---------------------------------------------------------------------------

constexpr int to_chars(float v, char* buf)
{
    return fpfmt::to_chars_impl<float, shortest>(v, buf);
}

constexpr int to_chars(double v, char* buf)
{
    return fpfmt::to_chars_impl<double, shortest>(v, buf);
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
