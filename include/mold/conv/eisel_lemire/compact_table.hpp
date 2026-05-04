// Compact pow5 cache for Eisel-Lemire — derived from `fast_table.hpp`.
//
// Stores every 27th entry of `power_of_five_128` (~24 of 651) plus a
// 27-entry pow5 table for offset multiplication. Saves ~10 KB rodata
// vs the full table at the cost of a 128×64→128 mul on the slow lane.
//
// Recovery:
//   pow5[q] = (pow5[base_q] × 5^offset) >> alpha,  with +1 rounding
//
// where alpha = L(q) - L(base_q),  L(k) = floor(k * log2(5)).
//
// fast_float stores its `power(q) = floor(q * log2(10)) + 63 = L(q) + q + 63`,
// so alpha = power(q) - power(base_q) - offset. We use that directly.
//
// Empirical verification: round-trips against full-table reference. NOT
// formally proven against Eisel-Lemire's bound check — kept the full
// table behind FASTFLOAT_USE_COMPACT_TABLE=0 as fallback.

#ifndef FASTFLOAT_COMPACT_TABLE_HPP
#define FASTFLOAT_COMPACT_TABLE_HPP

#include "fast_table.hpp"
#include <cstdint>

namespace fast_float {

namespace compact {

constexpr int compression_ratio = 27;
constexpr int compressed_table_size =
    (powers::largest_power_of_five - powers::smallest_power_of_five + compression_ratio) / compression_ratio;

// Holder structs so we can build the tables via constexpr functions
// without depending on <array>.
struct cache_holder { uint64_t v[compressed_table_size * 2]; };
struct pow5_holder  { uint64_t v[compression_ratio]; };

constexpr cache_holder build_cache() {
    cache_holder c{};
    for (int i = 0; i < compressed_table_size; ++i) {
        const int src = 2 * (i * compression_ratio);
        c.v[i * 2]     = powers::power_of_five_128[src];
        c.v[i * 2 + 1] = powers::power_of_five_128[src + 1];
    }
    return c;
}

constexpr pow5_holder build_pow5() {
    pow5_holder t{};
    uint64_t p = 1;
    for (int i = 0; i < compression_ratio; ++i) {
        t.v[i] = p;
        p *= 5;
    }
    return t;
}

inline constexpr cache_holder cache = build_cache();
inline constexpr pow5_holder  pow5  = build_pow5();

// fast_float's existing magic-constant power function.
//   power(q) = floor(q * log2(10)) + 63 = L(q) + q + 63
constexpr int power_of_q(int q) { return (((152170 + 65536) * q) >> 16) + 63; }

// 64×64 → 128 multiplication.
struct u128_pair { uint64_t high, low; };
constexpr u128_pair umul128(uint64_t a, uint64_t b) {
    uint64_t a_lo = uint32_t(a), a_hi = a >> 32;
    uint64_t b_lo = uint32_t(b), b_hi = b >> 32;
    uint64_t ll = a_lo * b_lo;
    uint64_t lh = a_lo * b_hi;
    uint64_t hl = a_hi * b_lo;
    uint64_t hh = a_hi * b_hi;
    uint64_t mid = (ll >> 32) + uint32_t(lh) + uint32_t(hl);
    uint64_t low = (mid << 32) | uint32_t(ll);
    uint64_t high = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    return {high, low};
}

// Recover pow5[q] = {high, low} for q in [smallest_power_of_five, largest_power_of_five].
constexpr u128_pair get_pow5_128(int q) {
    const int idx = q - powers::smallest_power_of_five;
    const int base_idx = idx / compression_ratio;
    const int offset = idx - base_idx * compression_ratio;

    const uint64_t base_high = cache.v[base_idx * 2];
    const uint64_t base_low  = cache.v[base_idx * 2 + 1];

    if (offset == 0) {
        return {base_high, base_low};
    }

    const uint64_t mul = pow5.v[offset];
    // alpha = L(q) - L(base_q) = power(q) - power(base_q) - offset.
    const int base_q = powers::smallest_power_of_five + base_idx * compression_ratio;
    const int alpha = power_of_q(q) - power_of_q(base_q) - offset;

    // 192-bit product of (base_high, base_low) × mul.
    u128_pair high_part = umul128(base_high, mul);
    u128_pair low_part  = umul128(base_low, mul);

    // Fold low_part.high into high_part's low half.
    uint64_t mid_low = high_part.low + low_part.high;
    uint64_t carry   = (mid_low < high_part.low) ? 1 : 0;
    uint64_t mid_high = high_part.high + carry;

    // Shift the 192-bit product (mid_high : mid_low : low_part.low) right
    // by alpha and take the high 128 bits. Bit positions of the shifted
    // result's high 64 are [alpha..alpha+63] of the original, which span
    // mid_low's bits [alpha..63] plus mid_high's bits [0..alpha-1] (which
    // become the high `alpha` bits of the new high lane).
    const int s = 64 - alpha;
    uint64_t out_high = (mid_low >> alpha) | (mid_high << s);
    uint64_t out_low  = (low_part.low >> alpha) | (mid_low << s);
    return {out_high, out_low};
}

}  // namespace compact

}  // namespace fast_float

#endif
