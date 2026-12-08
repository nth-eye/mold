// fpfmt: C++ port of Russ Cox's unrounded-scaling float conversion.
//
// Source algorithm and reference Go code:
//   "Floating-Point Printing and Parsing Can Be Simple And Fast"
//   https://research.swtch.com/fp (January 2026), code at rsc.io/fpfmt
//   (BSD-3-Clause, Copyright Russ Cox / Go Authors).
//
// This follows the post's Go functions (unpack64/pack64, uscale with the
// omit-needless-multiplications optimization, shortest, parse, parse_text,
// trim_zeros, and fmt). The production port adds explicit range guards and
// an exact 10^-324 underflow edge; power-table policies live in the variant
// headers, while shared conversion machinery lives here.
//
// Scope matches the post: shortest (shortest round-trip), parse (<= 19
// digits), and fmt (exponential layout). Zero/inf/nan/sign are handled by the
// caller-facing wrappers at the bottom.

#ifndef MOLD_CONV_FPFMT_SHARED_H
#define MOLD_CONV_FPFMT_SHARED_H

#include <cstring>
#include <bit>
#include <limits>
#include "fpfmt_u128.h"

namespace fpfmt {

// ---------------------------------------------------------------------------
// Unrounded numbers: integer value << 2 | half-bit | sticky-bit.
// ---------------------------------------------------------------------------

using unrounded = uint64_t;

constexpr uint64_t u_floor(unrounded u) { return u >> 2; }
constexpr uint64_t u_round(unrounded u) { return (u + 1 + ((u >> 2) & 1)) >> 2; }
constexpr uint64_t u_ceil(unrounded u) { return (u + 3) >> 2; }

// unmin returns the minimum unrounded that rounds to x.
constexpr unrounded u_min(uint64_t x) { return (x << 2) - 2; }

// Bit packing (binary32/binary64 <-> m * 2^e with m left-justified).
// ---------------------------------------------------------------------------

template <typename Float>
struct binary_traits;

template <>
struct binary_traits<float> {
    using bits_t = uint32_t;
    static constexpr int precision = 24;
    static constexpr int fraction_bits = 23;
    static constexpr int exponent_bits = 8;
    static constexpr int mant_shift = 64 - precision;
    static constexpr int min_subnormal_power = 149;
    static constexpr int min_left_exp = -(min_subnormal_power + mant_shift);
    static constexpr int max_pack_exp = 104;
    static constexpr int pack_bias = 150;
    static constexpr int min_decimal_magnitude = -46;
    static constexpr int max_decimal_magnitude = 38;
    static constexpr bits_t sign_mask = bits_t(1) << 31;
    static constexpr bits_t fraction_mask = (bits_t(1) << fraction_bits) - 1;
    static constexpr bits_t exponent_mask =
        ((bits_t(1) << exponent_bits) - 1) << fraction_bits;
};

template <>
struct binary_traits<double> {
    using bits_t = uint64_t;
    static constexpr int precision = 53;
    static constexpr int fraction_bits = 52;
    static constexpr int exponent_bits = 11;
    static constexpr int mant_shift = 64 - precision;
    static constexpr int min_subnormal_power = 1074;
    static constexpr int min_left_exp = -(min_subnormal_power + mant_shift);
    static constexpr int max_pack_exp = 971;
    static constexpr int pack_bias = 1075;
    static constexpr int min_decimal_magnitude = -324;
    static constexpr int max_decimal_magnitude = 308;
    static constexpr bits_t sign_mask = bits_t(1) << 63;
    static constexpr bits_t fraction_mask = (bits_t(1) << fraction_bits) - 1;
    static constexpr bits_t exponent_mask =
        ((bits_t(1) << exponent_bits) - 1) << fraction_bits;
};

struct unpacked_t {
    uint64_t m;
    int e;
};

// unpack_fp returns m, e such that f = m * 2^e, with m's high bit set.
// Zero and non-finite values are handled by the caller.
template <typename Float>
constexpr unpacked_t unpack_fp(Float f)
{
    using traits = binary_traits<Float>;
    using bits_t = typename traits::bits_t;
    bits_t bits = std::bit_cast<bits_t>(f);
    uint64_t m =
        (uint64_t(1) << 63) |
        (uint64_t(bits & traits::fraction_mask) << traits::mant_shift);
    int e = int((bits & traits::exponent_mask) >> traits::fraction_bits);
    if (e == 0) {
        m &= ~(uint64_t(1) << 63);
        int s = std::countl_zero(m);
        return {m << s, traits::min_left_exp - s};
    }
    return {m, (e - 1) + traits::min_left_exp};
}

// pack_fp takes a precision-bit mantissa m and exponent e and returns m*2^e.
// The caller guarantees that e is in range for the rounded mantissa.
template <typename Float>
constexpr Float pack_fp(uint64_t m, int e)
{
    using traits = binary_traits<Float>;
    using bits_t = typename traits::bits_t;
    constexpr uint64_t hidden_bit = uint64_t(1) << (traits::precision - 1);
    if ((m & hidden_bit) == 0) {
        return std::bit_cast<Float>(bits_t(m));
    }
    uint64_t bits =
        (m & ~hidden_bit) |
        (uint64_t(traits::pack_bias + e) << traits::fraction_bits);
    return std::bit_cast<Float>(bits_t(bits));
}

constexpr unpacked_t unpack32(float f) { return unpack_fp(f); }
constexpr unpacked_t unpack64(double f) { return unpack_fp(f); }
constexpr float pack32(uint64_t m, int e) { return pack_fp<float>(m, e); }
constexpr double pack64(uint64_t m, int e) { return pack_fp<double>(m, e); }

inline constexpr int k_pow10_min = -343;
inline constexpr int k_pow10_max = 341;

// ---------------------------------------------------------------------------
// Fixed-point log approximations (exact over required domains).
// ---------------------------------------------------------------------------

constexpr int log10_pow2(int x) { return (x * 78913) >> 18; }
constexpr int log2_pow10(int x) { return (x * 108853) >> 15; }

// skewed computes ⌊e*log10(2) - log10(4/3)⌋ for power-of-two footprints.
constexpr int skewed(int e) { return (e * 631305 - 261663) >> 21; }

// ---------------------------------------------------------------------------
// Fast unrounded scaling: uscale(x, e, p) = <x * 2^e * 10^p>.
// ---------------------------------------------------------------------------

struct scaler_t {
    uint64_t hi, lo;    // pm = hi*2^64 - lo (128-bit ceiling of 10^p / 2^pe)
    int s;              // right shift applied to the top product word
};


// uscale returns unround(x * 2^e * 10^p) for c from a prescale policy.
// The caller must left-justify x so its high bit is set.
// s stays in (0, 64) over all reachable inputs (see post's proof; also
// asserted over the differential test domain).
constexpr unrounded uscale(uint64_t x, scaler_t c)
{
    const unsigned s = unsigned(c.s) & 63;
    uint128_t full = u128_mul(x, c.hi);
    uint64_t hi = u128_hi(full);
    uint64_t mid = u128_lo(full);
    uint64_t sticky = 1;
    if ((hi & ((uint64_t(1) << s) - 1)) == 0) {
        uint64_t mid2 = u128_hi(u128_mul(x, c.lo));
        sticky = uint64_t(mid - mid2) > 1;
        hi -= (mid < mid2);
    }
    return (hi >> s) | sticky;
}

// ---------------------------------------------------------------------------
// trim_zeros: exact-division zero trimming (Dragonbox-style, from the post).
// ---------------------------------------------------------------------------

struct decimal_t {
    uint64_t d;
    int p;      // value = d * 10^p
};

constexpr decimal_t trim_zeros(uint64_t x, int p)
{
    constexpr uint64_t k_max = ~uint64_t(0);
    constexpr uint64_t inv5p8 = 0xc767074b22e90e21;    // inverse of 5^8
    constexpr uint64_t inv5p4 = 0xd288ce703afb7e91;    // inverse of 5^4
    constexpr uint64_t inv5p2 = 0x8f5c28f5c28f5c29;    // inverse of 5^2
    constexpr uint64_t inv5 = 0xcccccccccccccccd;      // inverse of 5

    // Cut 1 zero, or else return.
    if (uint64_t d = std::rotr(x * inv5, 1); d <= k_max / 10) {
        x = d;
        p += 1;
    } else {
        return {x, p};
    }
    // Cut 8 zeros, then 4, then 2, then 1.
    if (uint64_t d = std::rotr(x * inv5p8, 8); d <= k_max / 100000000) {
        x = d;
        p += 8;
    }
    if (uint64_t d = std::rotr(x * inv5p4, 4); d <= k_max / 10000) {
        x = d;
        p += 4;
    }
    if (uint64_t d = std::rotr(x * inv5p2, 2); d <= k_max / 100) {
        x = d;
        p += 2;
    }
    if (uint64_t d = std::rotr(x * inv5, 1); d <= k_max / 10) {
        x = d;
        p += 1;
    }
    return {x, p};
}

// ---------------------------------------------------------------------------
// shortest: shortest decimal d * 10^p that round-trips to f.
// Caller guarantees f is finite, positive, and non-zero.
// ---------------------------------------------------------------------------

template <scaler_t (*prescale_fn)(int, int, int), typename Float>
constexpr decimal_t shortest_impl(Float f)
{
    using traits = binary_traits<Float>;
    auto [m, e] = unpack_fp(f);

    uint64_t min;
    int p;
    int z = traits::mant_shift;
    if (m == (uint64_t(1) << 63) && e > traits::min_left_exp) {
        p = -skewed(e + z);
        min = m - (uint64_t(1) << (z - 2));
    } else {
        if (e < traits::min_left_exp) {
            z += traits::min_left_exp - e;
        }
        p = -log10_pow2(e + z);
        min = m - (uint64_t(1) << (z - 1));
    }
    uint64_t max = m + (uint64_t(1) << (z - 1));
    unrounded odd = (m >> z) & 1;

    const scaler_t pre = prescale_fn(e, p, log2_pow10(p));
    uint64_t dmin = u_ceil(uscale(min, pre) + odd);
    uint64_t dmax = u_floor(uscale(max, pre) - odd);

    if (uint64_t d = dmax / 10; d * 10 >= dmin) {
        return trim_zeros(d, -(p - 1));
    }
    uint64_t d = dmin;
    if (d < dmax) {
        d = u_round(uscale(m, pre));
    }
    return {d, -p};
}


// parse: round d * 10^p to the nearest binary32 or binary64 value.
// d has at most 19 digits. Decimal underflow edges are classified before
// entering the scaling table because their required shift is at least 64.
// ---------------------------------------------------------------------------

template <scaler_t (*prescale_fn)(int, int, int), typename Float>
constexpr Float parse_impl(uint64_t d, int p)
{
    using traits = binary_traits<Float>;
    using bits_t = typename traits::bits_t;
    if (d == 0) {
        return Float(0);
    }

    int decimal_digits = 1;
    for (uint64_t n = d; n >= 10; n /= 10) {
        ++decimal_digits;
    }
    const int magnitude_power = p + decimal_digits - 1;
    if (magnitude_power < traits::min_decimal_magnitude) {
        return Float(0);
    }
    if (magnitude_power == traits::min_decimal_magnitude) {
        uint64_t normalized = d;
        for (int i = decimal_digits; i < 19; ++i) {
            normalized *= 10;
        }

        uint64_t mantissa;
        if constexpr (sizeof(Float) == 4) {
            // 2^-150 * 10^64 = 7006492321624085354.618...
            constexpr uint64_t k_first_midpoint = 7006492321624085354;
            mantissa = uint64_t(normalized > k_first_midpoint);
        } else {
            // The 0↔1 and 1↔2 binary64 subnormal midpoints, scaled to a
            // 19-digit integer. Neither is itself a finite decimal.
            constexpr uint64_t k_first_midpoint = 2470328229206232720;
            constexpr uint64_t k_second_midpoint = 7410984687618698162;
            mantissa =
                uint64_t(normalized > k_first_midpoint) +
                uint64_t(normalized > k_second_midpoint);
        }
        return std::bit_cast<Float>(bits_t(mantissa));
    }
    if (magnitude_power > traits::max_decimal_magnitude) {
        return std::numeric_limits<Float>::infinity();
    }

    int b = 64 - std::countl_zero(d);
    int lp = log2_pow10(p);
    int e = traits::precision - b - lp;
    if (e > traits::min_subnormal_power) {
        e = traits::min_subnormal_power;
    }
    unrounded u = uscale(d << (64 - b), prescale_fn(e - (64 - b), p, lp));

    // Branch-free handling of one extra mantissa bit.
    int s = u >= u_min(uint64_t(1) << traits::precision);
    u = (u >> s) | (u & 1);
    e -= s;

    if (e < -traits::max_pack_exp) {
        return std::numeric_limits<Float>::infinity();
    }
    return pack_fp<Float>(u_round(u), -e);
}

// ---------------------------------------------------------------------------
// Digit formatting (from the post: 2-digit pair table, unrolled).
// ---------------------------------------------------------------------------

inline constexpr char k_i2a[201] =
    "00010203040506070809"
    "10111213141516171819"
    "20212223242526272829"
    "30313233343536373839"
    "40414243444546474849"
    "50515253545556575859"
    "60616263646566676869"
    "70717273747576777879"
    "80818283848586878889"
    "90919293949596979899";

inline constexpr uint64_t k_pow10_u64[20] = {
    1ull, 10ull, 100ull, 1000ull, 10000ull, 100000ull, 1000000ull,
    10000000ull, 100000000ull, 1000000000ull, 10000000000ull,
    100000000000ull, 1000000000000ull, 10000000000000ull,
    100000000000000ull, 1000000000000000ull, 10000000000000000ull,
    100000000000000000ull, 1000000000000000000ull, 10000000000000000000ull,
};

// digits returns the number of decimal digits in d (d > 0).
constexpr int digits(uint64_t d)
{
    int nd = log10_pow2(64 - std::countl_zero(d));
    return nd + (d >= k_pow10_u64[nd]);
}

// write8 emits exactly 8 decimal digits of x (x < 10^8) into a[0..8),
// branch-free, MSB-first, via the 2-digit pair table.
constexpr void write8(char* a, uint32_t x)
{
    uint32_t hi = x / 10000, lo = x % 10000;
    uint32_t h1 = (hi / 100) * 2, h0 = (hi % 100) * 2;
    uint32_t l1 = (lo / 100) * 2, l0 = (lo % 100) * 2;
    a[0] = k_i2a[h1];     a[1] = k_i2a[h1 + 1];
    a[2] = k_i2a[h0];     a[3] = k_i2a[h0 + 1];
    a[4] = k_i2a[l1];     a[5] = k_i2a[l1 + 1];
    a[6] = k_i2a[l0];     a[7] = k_i2a[l0 + 1];
}

// write6 emits exactly 6 decimal digits of x (x < 10^6). Sensor/config
// values fit this tier; compared with write8 it removes one div/mod pair.
constexpr void write6(char* a, uint32_t x)
{
    uint32_t hi = (x / 10000) * 2, lo = x % 10000;
    uint32_t l1 = (lo / 100) * 2, l0 = (lo % 100) * 2;
    a[0] = k_i2a[hi];     a[1] = k_i2a[hi + 1];
    a[2] = k_i2a[l1];     a[3] = k_i2a[l1 + 1];
    a[4] = k_i2a[l0];     a[5] = k_i2a[l0 + 1];
}

// format_base10_17 writes exactly 17 digits of u (u < 10^17) into a[0..17),
// constant work, zero data-dependent branches. Callers needing fewer
// significant digits left-justify u = d * 10^(17-nd); the trailing
// positions hold zeros and are overwritten by the exponent field.
constexpr void format_base10_17(char* a, uint64_t u)
{
    uint64_t hi9 = u / 100000000;                  // top 9 digits (< 10^9)
    uint32_t lo8 = uint32_t(u % 100000000);        // low 8 digits
    a[0] = char('0' + uint32_t(hi9 / 100000000));  // leading digit
    write8(a + 1, uint32_t(hi9 % 100000000));      // digits 2..9
    write8(a + 9, lo8);                            // digits 10..17
}

// fmt formats d * 10^p (nd = digits(d)) into s in exponential notation
// ("3.14159e+00"). Returns bytes written.
constexpr int fmt(char* s, uint64_t d, int p, int nd)
{
    // Work proportional to output length. The <=6 tier matches mold's
    // sensor/config values; 7-8 digits use one full block; random doubles
    // (16-17 digits) retain the same single outer branch and fixed-17 path.
    if (nd <= 8) {
        if (nd <= 6) {
            write6(s + 1, uint32_t(d) * uint32_t(k_pow10_u64[6 - nd]));
        } else {
            write8(s + 1, uint32_t(d) * uint32_t(k_pow10_u64[8 - nd]));
        }
    } else {
        format_base10_17(s + 1, d * k_pow10_u64[17 - nd]);
    }
    p += nd - 1;

    s[0] = s[1];
    int n = nd;
    if (n > 1) {
        s[1] = '.';
        n++;
    }

    s[n] = 'e';
    // Branchless sign: '+'=0x2B, '-'=0x2D differ by 2; the p<0 test was a
    // coin flip on mixed-magnitude data. Sign char and |p| both via the
    // sign bit, no branch.
    int m = p >> (sizeof(int) * 8 - 1);   // 0 if p>=0, -1 if p<0
    s[n + 1] = char('+' - 2 * m);         // '+' or '-'
    p = (p ^ m) - m;                      // |p|
    if (p < 100) {
        s[n + 2] = k_i2a[p * 2];
        s[n + 3] = k_i2a[p * 2 + 1];
        return n + 4;
    }
    s[n + 2] = char('0' + p / 100);
    s[n + 3] = k_i2a[(p % 100) * 2];
    s[n + 4] = k_i2a[(p % 100) * 2 + 1];
    return n + 5;
}

// ---------------------------------------------------------------------------
// Caller-facing wrappers.
// ---------------------------------------------------------------------------

// to_chars: shortest round-trip form of any finite binary32/binary64 value
// plus inf/nan spellings, in exponential layout. Returns bytes written.
template <typename Float, decimal_t (*shortest_fn)(Float)>
constexpr int to_chars_impl(Float v, char* buf)
{
    using traits = binary_traits<Float>;
    using bits_t = typename traits::bits_t;
    char* s = buf;
    bits_t bits = std::bit_cast<bits_t>(v);
    if (bits & traits::sign_mask) {
        *s++ = '-';
        bits &= ~traits::sign_mask;
        v = std::bit_cast<Float>(bits);
    }
    if (bits == 0) {
        *s++ = '0';
        return int(s - buf);
    }
    if ((bits & traits::exponent_mask) == traits::exponent_mask) {
        const char* t = (bits & traits::fraction_mask) ? "nan" : "inf";
        s[0] = t[0];
        s[1] = t[1];
        s[2] = t[2];
        return int(s - buf) + 3;
    }
    auto [d, p] = shortest_fn(v);
    return int(s - buf) + fmt(s, d, p, digits(d));
}

// parse_text: parse an unsigned decimal string per the post's grammar
// [0-9]*(\.[0-9]*)?([Ee][+-]?[0-9]{1,3})?, <= 19 significant digits.
// Returns false on malformed/out-of-scope input.
template <scaler_t (*prescale_fn)(int, int, int), typename Float>
constexpr bool parse_text_impl(const char* s, size_t len, Float& out)
{
    constexpr int k_max_digits = 19;
    auto is_digit = [](char c) { return uint8_t(c - '0') <= 9; };

    uint64_t d = 0;
    int frac = 0;
    int sig = 0;
    bool seen = false;
    size_t i = 0;

    while (i < len && s[i] == '0') {
        i++;
        seen = true;
    }
    for (; i < len && is_digit(s[i]); i++, sig++) {
        d = d * 10 + uint64_t(s[i] - '0');
    }
    if (sig > k_max_digits) {
        return false;
    }
    if (i < len && s[i] == '.') {
        i++;
        if (d == 0) {
            while (i < len && s[i] == '0') {
                i++;
                frac++;
                seen = true;
            }
        }
        for (; i < len && is_digit(s[i]); i++, sig++, frac++) {
            d = d * 10 + uint64_t(s[i] - '0');
            seen = true;
        }
        if (sig > k_max_digits) {
            return false;
        }
    }
    if (!seen && sig == 0) {
        return false;
    }

    int p = 0;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        int sign = +1;
        if (i < len) {
            if (s[i] == '-') {
                sign = -1;
                i++;
            } else if (s[i] == '+') {
                i++;
            }
        }
        if (i >= len || len - i > 3) {
            return false;
        }
        for (; i < len && is_digit(s[i]); i++) {
            p = p * 10 + (s[i] - '0');
        }
        p *= sign;
    }
    if (i != len) {
        return false;
    }
    out = parse_impl<prescale_fn, Float>(d, p - frac);
    return true;
}

}

#endif
