// Rough Cortex-M33 ISA probe for the fpfmt kernels (static instruction
// analysis, NOT cycle timing — no cycle-accurate M-profile sim was available
// and QEMU is functional-only, so wall-clock under it would be meaningless).
//
// Purpose: mold targets Cortex-M33 (32-bit, in-order, minimal branch
// prediction, no hardware 64x64->128). fpfmt_u128.h now supplies the
// portable {hi,lo} fallback that clang needs because native __int128 is
// unavailable on 32-bit M-profile. This standalone file mirrors that
// fallback so the hot arithmetic can be inspected without a bare-metal C++
// standard library.
//
// Two static-codegen conclusions:
//   - Fused `shortest` halves the wide-multiply count (1 mul64 vs 2), i.e. about
//     4 vs 8 UMULL-class instructions. The corrected model below also includes
//     the real 128-bit offset shifts and add/sub carry propagation; counts are
//     instruction proxies, not a claim about target cycles.
//   - The "branchless" variable-shift normalize is worse on M33: a 64-bit
//     variable shift lowers to IT-guarded Thumb sequences (~7 IT blocks vs
//     1 branch for the constant-shift form). It was reverted in
//     fpfmt_compact.h (neutral on OoO, worse on M33).
//
// Reproduce:
//   clang++ --target=arm-none-eabi -mcpu=cortex-m33 -mthumb -mfloat-abi=soft \
//           -ffreestanding -O2 -std=c++23 -S m33_isa_probe.cpp -o m33.s
//   then count UMULL/UMLAL/UMAAL/MUL and conditional-branch/IT ops per function.
//
// Static counts (clang 21, arm-none-eabi, -O2; includes prologue/epilogue):
//   recon_branchy       insns=53  mul=8  conditional/IT=2
//   recon_branchless    insns=75  mul=8  conditional/IT=7
//   short_unfused       insns=49  mul=8  conditional/IT=3
//   short_fused         insns=76  mul=4  conditional/IT=9
// Fusion halves limb multiplies but is larger overall once the real pair
// shifts and carry/borrow propagation are included. This corrects the old
// high-word-only stand-in; real target cycles remain the final authority.

using u32 = unsigned int;
using u64 = unsigned long long;
struct u128 { u64 hi, lo; };

// Portable 64x64 -> 128 via 32-bit limbs, matching fpfmt_u128.h. Clang folds
// this to UMULL/UMLAL/UMAAL on M-profile.
__attribute__((always_inline)) inline u128 mul64(u64 a, u64 b) {
    u32 al = (u32)a, ah = (u32)(a >> 32), bl = (u32)b, bh = (u32)(b >> 32);
    u64 ll = (u64)al * bl, lh = (u64)al * bh, hl = (u64)ah * bl, hh = (u64)ah * bh;
    u64 mid = (ll >> 32) + (u32)lh + (u32)hl;
    return { hh + (lh >> 32) + (hl >> 32) + (mid >> 32), (mid << 32) | (u32)ll };
}

__attribute__((always_inline)) inline u128 shl64(u64 v, u32 s) {
    return {v >> (64 - s), v << s};
}
__attribute__((always_inline)) inline u128 add128(u128 a, u128 b) {
    u64 lo = a.lo + b.lo;
    return {a.hi + b.hi + (lo < a.lo), lo};
}
__attribute__((always_inline)) inline u128 sub128(u128 a, u128 b) {
    u64 lo = a.lo - b.lo;
    return {a.hi - b.hi - (a.lo < b.lo), lo};
}

static inline u128 topsum(u128 ph, u128 pl, u64& low) {
    u64 th = ph.hi, tl = ph.lo + pl.hi;
    if (tl < ph.lo) th++;
    low = pl.lo;
    return { th, tl };
}

// Reconstruction normalize: constant-shift (shipped) vs variable-shift.
__attribute__((noinline)) u128 recon_branchy(u64 bhi, u64 blo, u64 F) {
    u64 low; u128 t = topsum(mul64(bhi, F), mul64(blo, F), low);
    u64 rhi, rlo;
    if (t.hi >> 63) { rhi = t.hi; rlo = t.lo; u64 c = (low != 0); rlo += c; if (rlo < c) rhi++; }
    else { rhi = (t.hi << 1) | (t.lo >> 63); rlo = (t.lo << 1) | (low >> 63);
           u64 c = ((low << 1) != 0); rlo += c; if (rlo < c) rhi++; }
    return { rhi, rlo };
}
__attribute__((noinline)) u128 recon_branchless(u64 bhi, u64 blo, u64 F) {
    u64 low; u128 t = topsum(mul64(bhi, F), mul64(blo, F), low);
    u64 sh = 1u - (u32)(t.hi >> 63);
    u64 rhi = (t.hi << sh) | ((t.lo >> 63) & sh);
    u64 rlo = (t.lo << sh) | ((low >> 63) & sh);
    u64 c = ((low << sh) != 0); rlo += c; if (rlo < c) rhi++;
    return { rhi, rlo };
}

// `shortest` core multiply structure: same min/max products, formed either by two
// full multiplies or by one center multiply plus exact 128-bit shift-adds.
__attribute__((noinline)) u64 short_unfused(u64 m, u32 lo_sh, u32 hi_sh, u64 hi) {
    u128 amn = mul64(m - (u64(1) << lo_sh), hi);
    u128 amx = mul64(m + (u64(1) << hi_sh), hi);
    return amn.hi ^ amn.lo ^ amx.hi ^ amx.lo;
}
__attribute__((noinline)) u64 short_fused(u64 m, u32 lo_sh, u32 hi_sh, u64 hi) {
    u128 a = mul64(m, hi);
    u128 amn = sub128(a, shl64(hi, lo_sh));
    u128 amx = add128(a, shl64(hi, hi_sh));
    return amn.hi ^ amn.lo ^ amx.hi ^ amx.lo;
}
