// Generated: compact power table for fpfmt unrounded scaling.
// Layout (research: see results.md 'fpfmt-compact'):
//   kExact[55]     exact ceil pm, p in [-27,27], uscale (hi,lo) form (880 B)
//                  -- the only band where scaled results can be exact;
//                     single range check keeps the hot path uniform.
//   kPow5[28]      exact 5^k for runtime reconstruction          (224 B)
//   kBase[24]      exact ceil pm at p=27j, j in [-13,-2] u [1,12], plain 128-bit (384 B)
//   kExc[4]        margin-exception entries p in {-184,198,199,205} (72 B)
// Entries outside these sets are reconstructed at runtime as
// ceil(base * lj(5^k) / 2^t): one-sided error < 2.52 ulp, admissible per
// entry by exact continued-fraction worst-case margin analysis.
#pragma once
#include <cstdint>

namespace fpfmt_compact {

struct pm_pair_t { uint64_t hi, lo; };

// p in [-27, 27]: exact ceilings in uscale (hi*2^64 - lo) form; index = p + 27
inline constexpr pm_pair_t kExact[55] = {
    {0x9e74d1b791e07e49, 0x88a15d9b30aacb82}, // 1e-27
    {0xc612062576589ddb, 0x6ac9b501fcd57e62}, // 1e-26
    {0xf79687aed3eec552, 0xc57c22427c0addfb}, // 1e-25
    {0x9abe14cd44753b53, 0x3b6d95698d86cabd}, // 1e-24
    {0xc16d9a0095928a28, 0x8a48fac3f0e87d6c}, // 1e-23
    {0xf1c90080baf72cb2, 0xacdb3974ed229cc7}, // 1e-22
    {0x971da05074da7bef, 0x2c0903e91435a1fc}, // 1e-21
    {0xbce5086492111aeb, 0x770b44e359430a7b}, // 1e-20
    {0xec1e4a7db69561a6, 0xd4ce161c2f93cd1a}, // 1e-19
    {0x9392ee8e921d5d08, 0xc500cdd19dbc6030}, // 1e-18
    {0xb877aa3236a4b44a, 0xf6410146052b783d}, // 1e-17
    {0xe69594bec44de15c, 0xb3d141978676564c}, // 1e-16
    {0x901d7cf73ab0acda, 0xf062c8feb409f5ef}, // 1e-15
    {0xb424dc35095cd810, 0xac7b7b3e610c736b}, // 1e-14
    {0xe12e13424bb40e14, 0xd79a5a0df94f9046}, // 1e-13
    {0x8cbccc096f5088cc, 0x06c07848bbd1ba2c}, // 1e-12
    {0xafebff0bcb24aaff, 0x0870965aeac628b7}, // 1e-11
    {0xdbe6fecebdedd5bf, 0x4a8cbbf1a577b2e4}, // 1e-10
    {0x89705f4136b4a598, 0xce97f577076acfcf}, // 1e-9
    {0xabcc77118461cefd, 0x023df2d4c94583c2}, // 1e-8
    {0xd6bf94d5e57a42bd, 0xc2cd6f89fb96e4b3}, // 1e-7
    {0x8637bd05af6c69b6, 0x59c065b63d3e4ef0}, // 1e-6
    {0xa7c5ac471b478424, 0xf0307f23cc8de2ac}, // 1e-5
    {0xd1b71758e219652c, 0x2c3c9eecbfb15b57}, // 1e-4
    {0x83126e978d4fdf3c, 0x9ba5e353f7ced916}, // 1e-3
    {0xa3d70a3d70a3d70b, 0xc28f5c28f5c28f5c}, // 1e-2
    {0xcccccccccccccccd, 0x3333333333333333}, // 1e-1
    {0x8000000000000000, 0x0000000000000000}, // 1e0
    {0xa000000000000000, 0x0000000000000000}, // 1e1
    {0xc800000000000000, 0x0000000000000000}, // 1e2
    {0xfa00000000000000, 0x0000000000000000}, // 1e3
    {0x9c40000000000000, 0x0000000000000000}, // 1e4
    {0xc350000000000000, 0x0000000000000000}, // 1e5
    {0xf424000000000000, 0x0000000000000000}, // 1e6
    {0x9896800000000000, 0x0000000000000000}, // 1e7
    {0xbebc200000000000, 0x0000000000000000}, // 1e8
    {0xee6b280000000000, 0x0000000000000000}, // 1e9
    {0x9502f90000000000, 0x0000000000000000}, // 1e10
    {0xba43b74000000000, 0x0000000000000000}, // 1e11
    {0xe8d4a51000000000, 0x0000000000000000}, // 1e12
    {0x9184e72a00000000, 0x0000000000000000}, // 1e13
    {0xb5e620f480000000, 0x0000000000000000}, // 1e14
    {0xe35fa931a0000000, 0x0000000000000000}, // 1e15
    {0x8e1bc9bf04000000, 0x0000000000000000}, // 1e16
    {0xb1a2bc2ec5000000, 0x0000000000000000}, // 1e17
    {0xde0b6b3a76400000, 0x0000000000000000}, // 1e18
    {0x8ac7230489e80000, 0x0000000000000000}, // 1e19
    {0xad78ebc5ac620000, 0x0000000000000000}, // 1e20
    {0xd8d726b7177a8000, 0x0000000000000000}, // 1e21
    {0x878678326eac9000, 0x0000000000000000}, // 1e22
    {0xa968163f0a57b400, 0x0000000000000000}, // 1e23
    {0xd3c21bcecceda100, 0x0000000000000000}, // 1e24
    {0x84595161401484a0, 0x0000000000000000}, // 1e25
    {0xa56fa5b99019a5c8, 0x0000000000000000}, // 1e26
    {0xcecb8f27f4200f3a, 0x0000000000000000}, // 1e27
};

inline constexpr uint64_t kPow5[28] = {
    1ull, 5ull, 25ull, 125ull,
    625ull, 3125ull, 15625ull, 78125ull,
    390625ull, 1953125ull, 9765625ull, 48828125ull,
    244140625ull, 1220703125ull, 6103515625ull, 30517578125ull,
    152587890625ull, 762939453125ull, 3814697265625ull, 19073486328125ull,
    95367431640625ull, 476837158203125ull, 2384185791015625ull, 11920928955078125ull,
    59604644775390625ull, 298023223876953125ull, 1490116119384765625ull, 7450580596923828125ull,
};

// bases: plain 128-bit exact ceilings of 10^(27j); index j: [-13..-2] -> 0..11, [1..12] -> 12..23
inline constexpr pm_pair_t kBase[24] = {
    {0x8049a4ac0c5811ae, 0x205b896d777d6279}, // 1e-351
    {0xcf42894a5dce35ea, 0x52064cac828675ba}, // 1e-324
    {0xa76c582338ed2621, 0xaf2af2b80af6f24f}, // 1e-297
    {0x873e4f75e2224e68, 0x5a7744a6e804a292}, // 1e-270
    {0xda7f5bf590966848, 0xaf39a475506a899f}, // 1e-243
    {0xb080392cc4349dec, 0xbd8d794d96aacfb4}, // 1e-216
    {0x8e938662882af53e, 0x547eb47b7282ee9d}, // 1e-189
    {0xe65829b3046b0afa, 0x0cb4a5a3112a5113}, // 1e-162
    {0xba121a4650e4ddeb, 0x92f34d62616ce414}, // 1e-135
    {0x964e858c91ba2655, 0x3a6a07f8d510f870}, // 1e-108
    {0xf2d56790ab41c2a2, 0xfae27299423fb9c4}, // 1e-81
    {0xc428d05aa4751e4c, 0xaa97e14c3c26b887}, // 1e-54
    {0xcecb8f27f4200f3a, 0x0000000000000000}, // 1e27
    {0xa70c3c40a64e6c51, 0x999090b65f67d924}, // 1e54
    {0x86f0ac99b4e8dafd, 0x69a028bb3ded71a4}, // 1e81
    {0xda01ee641a708de9, 0xe80e6f4820cc9496}, // 1e108
    {0xb01ae745b101e9e4, 0x5ec05dcff72e7f90}, // 1e135
    {0x8e41ade9fbebc27d, 0x14588f13be847308}, // 1e162
    {0xe5d3ef282a242e81, 0x8f1668c8a86da5fb}, // 1e189
    {0xb9a74a0637ce2ee1, 0x6d953e2bd7173693}, // 1e216
    {0x95f83d0a1fb69cd9, 0x4abdaf101564f98f}, // 1e243
    {0xf24a01a73cf2dccf, 0xbc633b39673c8ced}, // 1e270
    {0xc3b8358109e84f07, 0x0a862f80ec4700c9}, // 1e297
    {0x9e19db92b4e31ba9, 0x6c07a2c26a8346d2}, // 1e324
};

// margin exceptions (insufficient decoupled headroom): exact, uscale form
inline constexpr int16_t kExcKey[4] = {-184, 198, 199, 205};
inline constexpr pm_pair_t kExc[4] = {
    {0xd98ddaee19068c77, 0xc45229db2264f6a8}, // 1e-184
    {0xd60b3bd56a5586f2, 0x758e1ddc272c4f8b}, // 1e198
    {0x85c7056562757457, 0x0978d2a9987bb1b6}, // 1e199
    {0xff290242c83396cf, 0x8198fb8e8a5ead8e}, // 1e205
};

} // namespace fpfmt_compact
