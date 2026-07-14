// Rough Cortex-M33 ISA probe for the fpfmt kernels (static instruction
// analysis, NOT cycle timing — no cycle-accurate M-profile sim was available
// and QEMU is functional-only, so wall-clock under it would be meaningless).
//
// Purpose: mold targets Cortex-M33 (32-bit, in-order, minimal branch
// prediction, no hardware 64x64->128). Two facts this probe establishes:
//
//   1. The fpfmt/​fpfmt_compact headers use __int128, which clang REJECTS for
//      32-bit M-profile ("__int128 is not supported on this target"). A real
//      M33 build needs a portable u128 (uint64/uint32-limb) layer first. The
//      mul64() below is a stand-in for that layer.
//
//   2. With 64x64->128 expanded to limbs, the algorithmic choices flip vs the
//      OoO M4 measurements:
//        - Fused Short HALVES the wide-multiply count (1 mul64 vs 2), i.e.
//          ~4 vs ~8 UMULL-class instructions. On M4 fusion was neutral/slightly
//          negative (independent muls ran in parallel); on M33 it is a clear win.
//        - The "branchless" variable-shift normalize is WORSE on M33: a 64-bit
//          variable shift lowers to IT-guarded Thumb sequences (~7 IT blocks vs
//          1 branch for the constant-shift form). It was reverted in
//          fpfmt_compact.h as a result (neutral on OoO, worse on M33).
//
// Reproduce:
//   clang++ --target=arm-none-eabi -mcpu=cortex-m33 -mthumb -mfloat-abi=soft \
//           -ffreestanding -O2 -std=c++23 -S m33_isa_probe.cpp -o m33.s
//   then count UMULL/UMLAL/UMAAL/MUL and conditional-branch/IT ops per function.
//
// Measured counts (clang 21, arm-none-eabi, -O2):
//   recon_branchy       insns~53  mul=8  cond-branch/IT=1
//   recon_branchless    insns~75  mul=8  cond-branch/IT=7   <- worse
//   short_unfused       insns~29  mul=8
//   short_fused         insns~21  mul=4                     <- half the muls

using u32 = unsigned int;
using u64 = unsigned long long;
struct u128 { u64 hi, lo; };

// Portable 64x64 -> 128 via 32-bit limbs (the layer an M33 build needs in
// place of __int128; clang folds this to UMULL/UMLAL on M-profile).
__attribute__((always_inline)) inline u128 mul64(u64 a, u64 b) {
    u32 al = (u32)a, ah = (u32)(a >> 32), bl = (u32)b, bh = (u32)(b >> 32);
    u64 ll = (u64)al * bl, lh = (u64)al * bh, hl = (u64)ah * bl, hh = (u64)ah * bh;
    u64 mid = (ll >> 32) + (u32)lh + (u32)hl;
    return { hh + (lh >> 32) + (hl >> 32) + (mid >> 32), (mid << 32) | (u32)ll };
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

// Short core multiply structure: unfused (2 wide muls) vs fused (1 wide mul).
__attribute__((noinline)) u64 short_unfused(u64 m, u64 dlo, u64 dhi, u64 hi) {
    u128 amn = mul64(m - dlo, hi), amx = mul64(m + dhi, hi);
    return amn.hi ^ amx.hi;
}
__attribute__((noinline)) u64 short_fused(u64 m, u64 dlo, u64 dhi, u64 hi) {
    u128 a = mul64(m, hi);
    u64 amn_hi = a.hi - (hi >> dlo);   // model: shift-add off the shared product
    u64 amx_hi = a.hi + (hi >> dhi);
    return amn_hi ^ amx_hi;
}
