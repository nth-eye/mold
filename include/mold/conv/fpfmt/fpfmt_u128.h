// Minimal 128-bit shim for fpfmt.
//
// The kernels need a handful of 64x64->128 operations. On targets with a
// native 128-bit integer (x86-64, ARM64) we alias `unsigned __int128` and
// every primitive folds to one or two instructions. On 32-bit targets that
// lack it -- notably Cortex-M33, mold's deployment target, where clang
// rejects `__int128` outright -- we fall back to an explicit {hi,lo} pair
// with schoolbook arithmetic (UMULL/UMLAL on M-profile).
//
// Force the portable path anywhere with -DFPFMT_NO_INT128 (used to validate
// the fallback's correctness on the host via the round-trip harness).

#ifndef MOLD_CONV_FPFMT_U128_H
#define MOLD_CONV_FPFMT_U128_H

#include <cstdint>

namespace fpfmt {

struct u64_pair_t {
    uint64_t hi;
    uint64_t lo;
};

#if defined(__SIZEOF_INT128__) && !defined(FPFMT_NO_INT128)

using uint128_t = __uint128_t;

constexpr uint128_t u128_mul(uint64_t a, uint64_t b)
{
    return (uint128_t)a * b;
}

constexpr uint128_t u128_shl64(uint64_t v, unsigned s)
{
    return (uint128_t)v << s;
}

constexpr uint128_t u128_add(uint128_t a, uint128_t b)
{
    return a + b;
}

constexpr uint128_t u128_sub(uint128_t a, uint128_t b)
{
    return a - b;
}

constexpr uint128_t u128_add64(uint128_t a, uint64_t b)
{
    return a + b;
}

constexpr uint128_t u128_or64(uint128_t a, uint64_t b)
{
    return a | b;
}

constexpr uint128_t u128_shl1(uint128_t a)
{
    return a << 1;
}

constexpr uint64_t u128_hi(uint128_t a)
{
    return uint64_t(a >> 64);
}

constexpr uint64_t u128_lo(uint128_t a)
{
    return uint64_t(a);
}

#else

using uint128_t = u64_pair_t;

// 64x64 -> 128 via 32-bit limbs (folds to UMULL/UMLAL/UMAAL on M-profile).
constexpr uint128_t u128_mul(uint64_t a, uint64_t b)
{
    uint32_t al = (uint32_t)a, ah = (uint32_t)(a >> 32);
    uint32_t bl = (uint32_t)b, bh = (uint32_t)(b >> 32);
    uint64_t ll = (uint64_t)al * bl, lh = (uint64_t)al * bh;
    uint64_t hl = (uint64_t)ah * bl, hh = (uint64_t)ah * bh;
    uint64_t mid = (ll >> 32) + (uint32_t)lh + (uint32_t)hl;
    return { hh + (lh >> 32) + (hl >> 32) + (mid >> 32), (mid << 32) | (uint32_t)ll };
}

// v << s into 128 bits. Compact shortest's two call sites prove s in [9,62].
constexpr uint128_t u128_shl64(uint64_t v, unsigned s)
{
    return { v >> (64 - s), v << s };
}

constexpr uint128_t u128_add(uint128_t a, uint128_t b)
{
    uint64_t lo = a.lo + b.lo;
    return { a.hi + b.hi + (lo < a.lo), lo };
}

constexpr uint128_t u128_sub(uint128_t a, uint128_t b)
{
    uint64_t lo = a.lo - b.lo;
    return { a.hi - b.hi - (a.lo < b.lo), lo };
}

constexpr uint128_t u128_add64(uint128_t a, uint64_t b)
{
    uint64_t lo = a.lo + b;
    return { a.hi + (lo < a.lo), lo };
}

constexpr uint128_t u128_or64(uint128_t a, uint64_t b)
{
    return { a.hi, a.lo | b };
}

constexpr uint128_t u128_shl1(uint128_t a)
{
    return { (a.hi << 1) | (a.lo >> 63), a.lo << 1 };
}

constexpr uint64_t u128_hi(uint128_t a)
{
    return a.hi;
}

constexpr uint64_t u128_lo(uint128_t a)
{
    return a.lo;
}

#endif

}

#endif
