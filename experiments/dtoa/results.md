# dtoa shootout — results

## Hardware / toolchain

| Field        | Value                                        |
|--------------|----------------------------------------------|
| CPU          | __Apple M4 Pro__                             |
| OS           | macOS 26.4.1 (Darwin 25.4.0), arm64          |
| Compiler     | Apple clang 21.0.0 (`Apple clang-2100.0.123.102`) |
| Build flags  | `-O2 -DNDEBUG -fno-rtti -std=c++20`          |
| SIMD knobs   | `XJB_USE_SIMD=0`, `USE_NEON_SSE2=0` (xjb explicit intrinsics off) |

The numbers below were stable across runs (median stddev ≈ 0.1 ns/call).

## Correctness

A separate test driver (`dtoa_test`, see [test.cpp](test.cpp)) runs four
verification layers; results below are from M4 Pro / clang 21.

### 1. Round-trip — 10 million doubles + 54 edge cases

Every output, parsed via `std::strtod`, must equal the source bit-for-bit.

| Implementation     | Failures (of 10 000 054) |
|--------------------|------------------------:|
| dragonbox-full     |                       0 |
| dragonbox-compact  |                       0 |
| xjb64-full         |                       0 |
| xjb64-compressed   |                       0 |
| schubfach-mini     |                       0 |

### 2. Round-trip — 1 million floats + 12 edge cases

| Implementation     | Failures (of 1 000 012) |
|--------------------|------------------------:|
| dragonbox-full     |                       0 |
| dragonbox-compact  |                       0 |
| xjb32-full         |                       0 |
| xjb32-compressed   |                       0 |

### 3. Cross-implementation agreement — 10 million doubles

For every input, parsing each of the five implementations' outputs back
to a double via `std::strtod` must yield the same `double` across all
implementations. Catches "impl-A and impl-B emit decimal strings that
round to different values."

| Disagreements |
|--------------:|
|             0 |

### 4. Exhaustive float — all 2³² bit patterns

Every IEEE-754 `binary32` value in turn (4 294 967 296 inputs total),
including all subnormals and the full normal range. Inf/NaN skipped per
IEEE convention.

| Implementation     | Round-trip fails of 4.29 G | Time   |
|--------------------|-------------------------:|-------:|
| dragonbox-full     |                        0 | 120.4 s |
| dragonbox-compact  |                        0 | 129.1 s |
| xjb32-full         |                        0 | 102.9 s |
| xjb32-compressed   |                        0 | 117.4 s |

(`schubfach-mini` has no `float` API and was skipped.)

__All five implementations pass all correctness layers cleanly.__ For
xjb specifically, the exhaustive float test exercises every possible
float input — finding any bug there would mean the algorithm is wrong
on at least one of those 4.3 billion specific bit patterns, and we
don't see one.

This is a strong empirical correctness signal but not the same as
formal proof. See "Production deployments and correctness pedigree"
below for the qualitative differences between implementations.

## Throughput (ns per `double` conversion)

Lower is better. Dataset was held identical across implementations.

| Implementation     | min   | median | mean  | stddev |
|--------------------|------:|-------:|------:|-------:|
| __xjb64-full__     |  6.73 |   6.81 |  6.81 |   0.05 |
| __xjb64-compressed__ | 11.80 | 11.93 | 11.92 |   0.07 |
| __dragonbox-full__ | 17.03 |  17.12 | 17.27 |   0.31 |
| __dragonbox-compact__ | 19.80 | 19.95 | 19.96 |   0.11 |
| __schubfach-mini__ | 24.20 |  24.33 | 24.35 |   0.08 |

xjb64-full's 6.81 ns is __genuine scalar__ — passing
`-fno-vectorize -fno-slp-vectorize` (`-DDTOA_NO_VECTORIZE=ON`) leaves
the number essentially unchanged (6.78 ns). That's the "branchless
multi-step" engineering paying off. xjb's compressed-table variant
loses ~5 ns to the extra indirection but is still faster than
Dragonbox.

For cross-reference: Champagne-Gareau et al. (Wiley SP&E 2026) reported
M4-class numbers of __7.7–12 ns__ for Dragonbox and __7.2–14 ns__ for
the Schubfach reference, which is the same band our Dragonbox-full lands
in (17.12 ns median). The 5-ish-ns offset between their numbers and
ours is likely the cost of going through `to_chars_n` (with its policy
dispatch) versus the bare `to_decimal` core measured in the review.

## Binary footprint

Per-implementation rodata extracted from the linked `dtoa_bench`
binary's symbol table (`nm`-derived). Sizes are rounded to the byte.

| Symbol                                                                 | Bytes | Owner                |
|------------------------------------------------------------------------|------:|----------------------|
| `xjb` `double_table` (full)                                            | 17 728 | xjb64-full           |
| Dragonbox `cache_holder<double>::cache` (full)                         |  9 904 | dragonbox-full       |
| Schubfach-mini `pow10_significands`                                    |  9 872 | schubfach-mini       |
| (anonymous-namespace) `pow10` helper                                   |  4 496 | schubfach-mini       |
| Dragonbox `compressed_cache_holder<double>::cache`                     |    368 | dragonbox-compact    |
| `xjb_comp::xjb64_comp` `pow10_base_and_pow5_rlz`                       |    368 | xjb64-compressed     |
| Dragonbox `radix_100_head_table`                                       |    232 | dragonbox (both)     |
| Dragonbox `compressed_cache_holder<double>::pow5_table`                |    216 | dragonbox-compact    |
| Dragonbox `radix_100_table`                                            |    200 | dragonbox (both)     |
| `xjb` `constants_double`                                               |    168 | xjb (both)           |

Roll-up by implementation, double-precision only:

| Implementation     | Cache table | Auxiliary tables    | __Total rodata__ |
|--------------------|------------:|--------------------:|-----------------:|
| xjb64-full         | 17 728      | 168                 | __17 896 B__     |
| schubfach-mini     |  9 872      | 4 496               | __14 368 B__     |
| dragonbox-full     |  9 904      | 432 (radix-100)     | __10 336 B__     |
| dragonbox-compact  |    584 (368 + 216) | 432 (radix-100) | __1 016 B__       |
| xjb64-compressed   |    368      | 168                 | __536 B__        |

Per-public-function code size (entry point only — does not include
transitive callees that may be shared/inlined elsewhere):

| Public function                          | Bytes |
|------------------------------------------|------:|
| `jkj::dragonbox::detail::to_chars<double>` | 1 896 |
| `xjb_comp::xjb64_comp(double, char*)`    | 1 472 |
| `xjb_ftoa(double, char*)`                |   956 |
| `schubfach::dtoa(double, char*)`         |   576 |

These are __not__ the full `.text` cost of choosing each algorithm —
each implementation pulls in supporting helpers, and Dragonbox in
particular has a lot of inline-instantiated machinery that lands
elsewhere. To get a true "this is the cost if I only use Dragonbox" or
"only xjb-compressed" number you'd link separate binaries; the
single-binary symbol-table approach above understates the per-impl
total. As a sanity bound, the full `dtoa_bench` binary's `__TEXT __text`
is 15 724 B for all five implementations together, so a rough upper
bound for any individual one is ~3 000 B of its own code (less if it
shares helpers, more if shared helpers wouldn't be otherwise needed).

## Comparison vs. published numbers

| Source                                      | Dragonbox-full | xjb64-full | Schubfach-mini |
|---------------------------------------------|---------------:|-----------:|---------------:|
| __This run, M4 Pro__                        | 17.12 ns       | 6.81 ns    | 24.33 ns       |
| dtoa-benchmark on M1 Pro (xjb's README)     | 28.95 ns (full cache) | 6.99 ns | 24.72 ns |
| Champagne-Gareau et al. M4 (`to_decimal` only) | 7.7–12 ns   | not measured | 7.2–14 ns (Schubfach reference) |

Our M4 numbers are higher than the academic review for two reasons:
(1) we measure the `to_chars_n` boundary, including string-emission and
buffer-copy steps; the review measures `to_decimal` (just the math
core), which is roughly half the work; (2) we run on `m4 Pro`, not the
`M4 Max` they used. The relative ordering matches.

Our xjb64-full at 6.81 ns matches the M1 published number (6.99 ns)
very closely — we expected M4 to be faster than M1, and it is, by ~3 %.
That's consistent with xjb's claim that the algorithm is doing ~1 mul
in the hot path; clock-to-clock across generations.

## Headline trade-offs (sorted by primary axis)

__Smallest table:__

```
xjb64-compressed (536 B) ≪ dragonbox-compact (1 016 B) ≪ dragonbox-full (10 KB) ≈ schubfach-mini (14 KB) ≪ xjb64-full (18 KB)
```

__Fastest:__

```
xjb64-full (6.8 ns) ≪ xjb64-compressed (11.9 ns) ≪ dragonbox-full (17.1 ns) ≪ dragonbox-compact (20.0 ns) ≪ schubfach-mini (24.3 ns)
```

__Smallest source:__

```
schubfach-mini (~880 LOC, table inlined) ≪ dragonbox-compact (single TU + header pulls in a lot) ≈ xjb-compressed (~1 270 LOC) ≪ xjb-full (~1 510 LOC)
```

## xjb-constexpr — local fork that adds compile-time evaluation

The original xjb-compressed has heavy `memcpy` + inline-asm + `static const`
patterns that block `constexpr`. We forked it under
[third_party/xjb_constexpr/](third_party/xjb_constexpr/) and patched it
to be constexpr-evaluable. Result: __compile-time evaluation works, and
the runtime hot path is essentially unaffected__.

### Patches applied

| Site                                | Original                                  | Patched                                                     |
|-------------------------------------|-------------------------------------------|-------------------------------------------------------------|
| Function-level `static inline`      | runtime-only                              | `static inline constexpr` on every helper in the call graph |
| `memcpy(&u64, &double_val, 8)`      | bit-cast via memcpy                       | `std::bit_cast<uint64_t>(double_val)`                       |
| `memcpy(buf, &u64_val, 8)`          | host-byte-order store                     | `xjb_cx::store_u64_host` — `if !is_constant_evaluated` branches to memcpy at runtime, byte loop at compile time |
| `memcpy(buf, "literal", N)`         | string-literal write                      | `xjb_cx::cmemcpy` — same dual branch                        |
| `memmove(buf, ..., 16)`             | overlapping move                          | `xjb_cx::cmemmove` — same dual branch                       |
| `asm("" : "+r"(reg))`               | register-residency hint                   | `xjb_cx::asm_keep_in_register` — `if !is_constant_evaluated` keeps the asm at runtime, no-op at compile time |
| `static const u64 lut[…]` (in fn)   | runtime-init local array                  | `static constexpr` (C++23 standard, C++20 extension)        |
| `is_little_endian` (runtime probe)  | `*(char*)&n == 1`                          | `std::endian::native == std::endian::little` (constexpr)    |
| `__builtin_clzll(0)` / `ctzll(0)`   | UB but ignored downstream                 | early-return 64 — keeps constexpr eval safe                 |

The constexpr fork uses `if (std::is_constant_evaluated())` (C++20) to
keep the runtime path bit-identical to the original. At runtime the
compiler picks the asm/memcpy branch; at compile time it picks the
byte-loop branch. Same behaviour, different codegen.

### Results

__Compile-time evaluation works__ (probed by [test_constexpr.cpp](test_constexpr.cpp)):

```
dragonbox-full    constexpr OK -> "3.14E0"
dragonbox-compact constexpr OK -> "3.14E0"
xjb-constexpr     constexpr OK -> "3.14"
```

__Runtime correctness__ — passes all 10 M-double round-trip + cross-impl
agreement tests on the M4 Pro alongside the original implementations:

```
| xjb64-constexpr    |        0 |  (round-trip failures)
| Disagreements: 0    (vs all four other impls)
```

__Runtime throughput__ on M4 Pro — within 1 % of the original:

| Impl              | min ns | median ns | mean ns |
|-------------------|------:|---------:|--------:|
| xjb64-compressed  | 11.79 |    11.88 |   11.91 |
| __xjb64-constexpr__   | 11.85 |    11.94 |   11.95 |

The 0.06 ns gap is well inside the run-to-run noise (stddev 0.07–0.08 ns
for both). Effectively zero perf cost for the constexpr capability.

### Build requirement

Bumped to C++23 (`-std=c++23` / `-std=c++2b`). Apple clang 21 supports
this. The single C++23-specific feature used is `static constexpr`
inside a constexpr function body — clang accepts it as a __C++20 extension
with `-Wno-c++23-extensions`__, so a strict-C++20 build is also possible
by suppressing that warning.

### Float path

`xjb_cx_comp::xjb32_comp(float, char*)` is patched to the same standard
as the double path. Compile-time evaluation:

```
xjb-constexpr     (double)  constexpr OK -> "3.14"
xjb-constexpr     (float)   constexpr OK -> "3.14"
```

Runtime correctness: __passes the exhaustive 2³² float test (0 of 4.29 G
fails)__ alongside dragonbox and the original xjb32-compressed.

| Implementation     | Exhaustive 2³² fails | Time     |
|--------------------|---------------------:|---------:|
| dragonbox-full     |                    0 | 119.5 s  |
| dragonbox-compact  |                    0 | 127.5 s  |
| xjb32-full         |                    0 | 105.7 s  |
| xjb32-compressed   |                    0 | 118.7 s  |
| __xjb32-constexpr__ |                   0 | __120.8 s__ |

Float-side runtime is ~1.7 % slower than the original — the only
non-trivial patch was the `(char *)pow10_base_table_pow5` byte-cast read,
which became arithmetic extraction (`u64 word = table[5+...]; u32 lo =
word; u32 hi = word >> 32`). The compiler's job is harder there but the
delta is well inside acceptable.

Float-path patches added beyond the double path:

- `static constexpr u64 pow10_base_table_pow5[…]` (was `static const`)
- `xjb_cx::float_bits(v)` for `memcpy(&u32, &float, 4)`
- Arithmetic extraction for the table-byte reads (replacing
  `memcpy(&pow5_base, char*-cast-pointer, 4)`)
- `xjb_cx::store_u32_host` / `xjb_cx::store_u64_host` /
  `xjb_cx::cmemmove` / `xjb_cx::load_u64_host` for the buffer
  manipulation tail
- `constexpr` on `to_ascii8_xjb_comp`, `compute_float_dec_sig_len_xjb_comp`

### Caveats

1. __Local fork__: any upstream xjb update has to be re-merged manually.
   The patches are mechanical (~25 sites of substitution across the two
   paths), but they're not zero maintenance.

2. __Used in production by no one__. The original xjb's only known
   real-world deployment is ssrJSON beta. Adding a local constexpr
   fork on top doesn't increase the algorithm's pedigree; it only
   adds compile-time ergonomics on a still-research-stage codebase.

### Recommendation

If mold pursues compile-time JSON `field_t<>` key stringification:

- __Dragonbox-compact__ remains the safest pick (constexpr-clean
  upstream, production-hardened, ~1 KB rodata).
- __xjb-constexpr__ is now also a viable pick (local 1.5 KLOC fork,
  constexpr-clean, 536 B rodata, 1.7× faster than Dragonbox-compact at
  runtime). The cost is the local-fork maintenance burden against an
  already-research-stage upstream. Not recommended unless the speed/size
  difference is measurably load-bearing in your specific use case.

## Constexpr compatibility

For mold's use case it matters whether each implementation can run at
compile time — e.g., to stringify a `field_t<3.14, T>` key. The probe
in [test_constexpr.cpp](test_constexpr.cpp) forces compile-time
evaluation by initialising a `static constexpr std::array` from each
implementation's output; if the impl isn't constexpr-compatible, the
build fails.

| Implementation     | Constexpr-OK upstream? | What would need to change |
|--------------------|:-----------------------|---------------------------|
| dragonbox-full     | __yes__                | nothing — `JKJ_CONSTEXPR20` annotations already cover the call graph |
| dragonbox-compact  | __yes__                | nothing — same as above |
| schubfach-mini     | no                     | header doesn't declare `dtoa` as `constexpr`; internals use 3 × `memcpy` (pre-C++23 blocker). Adding the qualifier + replacing memcpy with `std::bit_cast` / byte loops is a small patch (~880 LOC source) |
| xjb full           | no                     | __4__ inline-asm sites, __55__ `memcpy`/`memmove`, __4__ `throw` table sanity checks. ~50 sites of invasive patching |
| xjb compressed     | no                     | __3__ inline-asm sites, __43__ `memcpy`/`memmove`. ~50 sites of invasive patching — __actually done in `third_party/xjb_constexpr/`, see "xjb-constexpr" section below__ |

The inline-asm sites are usually `asm("" : "+r"(reg))` no-op barriers
that hint to the compiler to keep a constant in a register; they're
codegen quality, not correctness. They could be guarded with
`if (!std::is_constant_evaluated())` to skip at compile time.

The `memcpy` sites in xjb are mostly load/store of small structs and
fixed-byte string literals (e.g., `memcpy(buf, "inf\0\0\0\0", 4)`).
Each one is mechanically replaceable with `std::bit_cast` (typed
loads) or a constexpr byte-by-byte copy helper (string literals), but
the sheer count means it's a ~2–4 hour fork-and-maintain task per file.

Upstream xjb shows __no signs of pursuing constexpr__ — the comments
and codegen style suggest the author optimised heavily for runtime
ILP rather than compile-time evaluation.

__For mold__: if you want compile-time use (constant `field_t` key
stringification, schema-time precomputation), Dragonbox is the only
candidate that works without local modifications.

## Production deployments and correctness pedigree

The performance numbers are real, but they're not the only axis. For an
embedded JSON library that has to be trusted, _how thoroughly verified_
matters as much as _how fast_.

| Algorithm   | Mathematical proof / formal verification | Used in production by |
|-------------|------------------------------------------|------------------------|
| __Schubfach__ | Giulietti's paper has a worked-out proof; sections 2–10 of "The Schubfach way to render doubles" were checked end-to-end with the __ACL2 theorem prover__ ([Nadezhin's verify-todec project](https://github.com/nadezhin/verify-todec)) | __OpenJDK__ — `java.lang.Double.toString` since [JDK-4511638](https://bugs.openjdk.org/browse/JDK-4511638) integration (2021); also `java.text.DecimalFormat` |
| __Dragonbox__ | Mathematical proof in [Jeon's paper](https://github.com/jk-jeon/dragonbox/blob/master/other_files/Dragonbox.pdf); "confirmed correct round-trip for all possible IEEE-754 binary32 floats" via Jeon's own exhaustive testing | __{fmt} library__ (the entire C++ formatting ecosystem); __Nim__ stdlib's `std/private/dragonbox`; Rust `dragonbox` crate; many JSON libraries |
| __Ryū__ | PLDI 2018 paper with proof, exhaustive float testing | __libc++__ (Apple/LLVM); __libstdc++__ (GCC) — both `std::to_chars`; Go runtime; V8 |
| __Teju Jagua__ | Mathematical arguments in Cassio's papers and the GCC RFC | Pending — RFC for libstdc++ (Aug 2024), not merged as of mid-2026 |
| __yy__ (yyjson) | Inherits Schubfach's correctness; yyjson has its own extensive CI | yyjson library (most-deployed C JSON library); Python/Go/many bindings |
| __Schubfach-mini__ (Zverovich) | New (Nov 2025); inherits Schubfach's correctness; under review for {fmt} integration | {fmt} pending |
| __xjb__ | Schubfach derivative; the [xjb preprint](https://www.preprints.org/manuscript/202511.1698) is __unrefereed__ (preprints.org "v2", awaiting MDPI publication); the xjb-specific optimisations have no independent formal proof | __ssrJSON__ — a 37-star, self-described "__beta__" Python JSON library; jsoniter-scala __cites it as inspiration only__, doesn't use it at runtime |
| __Żmij__ | New (Nov 2025); Schubfach-derivative + SIMD; under review for {fmt} integration | {fmt} pending |

The pedigree gap between __Dragonbox__ and __xjb__ is real:

- Dragonbox: peer-reviewed paper, exhaustive-float CI, in production in
  the most-deployed C++ formatting library and at least one major
  language stdlib. Bugs have shown up and been fixed under the kind of
  scrutiny that catches things.
- xjb: clean derivation from Schubfach, plausible algorithmic claims,
  one preprint awaiting peer review, deployed in one beta library. The
  algorithm probably __is__ correct (Schubfach inheritance is solid),
  but the surface area for an unknown bug is larger than for Dragonbox
  or for the OpenJDK Schubfach implementation.

For mold specifically: when you ship code for embedded targets, "this
algorithm has the same level of trust as my libc" is a real value.
Dragonbox-compact and the OpenJDK Schubfach lineage clear that bar.
xjb-compressed __doesn't, yet__.

## What this means for mold

The two implementations that meet your "table under 1 KB" criterion
both work and pass round-trip:

- __xjb64-compressed__ at __536 B__ rodata, __11.9 ns__ — the only
  implementation that delivers Dragonbox-class throughput in a sub-1 KB
  table footprint. Apache-2.0. Ships with explicit JSON-shaped output
  format.
- __dragonbox-compact__ at __1 016 B__ rodata (cache + pow5 + digit
  pairs), __20.0 ns__ — slower and roughly twice the rodata, but the
  most-deployed and most-reviewed code in this set. Apache-2.0.

If __pure throughput__ trumps table size, `xjb64-full` is in a class of
its own (6.8 ns) but at 18 KB rodata it doesn't fit mold's profile.

`schubfach-mini` is the slowest of the five and its rodata footprint is
14 KB once you count the auxiliary `pow10` helper. Its win was
supposed to be source-line simplicity for embedded auditing, and
`schubfach.cc` at 880 LOC is the smallest implementation in the set —
but the speed and table cost mean it's not the right pick if you
already have the audit budget for one of the others.

__Recommendation for mold__: __dragonbox-compact__.

The earlier provisional pick of xjb64-compressed was based purely on
performance and rodata size. After researching production status and
formal verification, the picture changed:

- xjb's win on performance / table size is __real__ (1.7× / 1.9× over
  dragonbox-compact, see above) and our 10 M-double round-trip,
  cross-implementation agreement, and exhaustive 2³² (= 4.29 G) float
  tests on M4 Pro found __zero correctness failures__ at any layer.
- But xjb's pedigree is __ssrJSON beta + algorithm preprint + jsoniter
  citation__. Dragonbox has __{fmt}, Nim stdlib, Rust__, plus
  exhaustive-float CI in jk-jeon's repo since 2020.

For an embedded JSON library that someone has to trust on a sensor
board they can't easily reflash, the saved 480 B of rodata and 8 ns
per double don't outweigh five years of production-hardening across
many languages and platforms. Dragonbox-compact is the safer pick.

__If you want xjb-compressed anyway__, our exhaustive float test
demonstrates it's correct on 100 % of the 2^32 float values, and the
compact-cache rodata footprint is the smallest in the field. It's a
reasonable choice if performance trumps lineage. Note the constexpr
caveat: xjb is not compile-time-evaluable upstream and forking to add
constexpr support is ~50 sites of patching per file.

__Dragonbox-compact__ is the only candidate that works in `constexpr`
contexts without modification. If mold wants to stringify `field_t`
keys at compile time, this single fact pushes Dragonbox from "safer
but slower" to "the only viable choice."

## Addendum: fpfmt (Cox's unrounded scaling) vs the field — print AND parse

Russ Cox published "Floating-Point Printing and Parsing Can Be Simple And
Fast" (research.swtch.com/fp, Jan 2026; ships in Go 1.27). One primitive
(`uscale`: 64×128-bit scaled multiply keeping IEEE-style round/sticky bits)
serves shortest printing, fixed-width printing (≤18 digits), and parsing
(≤19 digits) from a single 685-entry × 16 B table.

We ported it to C++ ([../../include/mold/conv/fpfmt/](../../include/mold/conv/fpfmt/), table
generated by exact big-int math and cross-validated against CPython dtoa on
~860k differential conversions before this shootout) and wired it into
`dtoa_bench` plus a new `parse_bench` (strtod / vendored eisel-lemire /
fpfmt; inputs are the standard 1M-value dataset stringified two ways).

### Print (same harness/hardware as tables above, M4 Pro, clang 21)

| Implementation     | median ns | round-trip fails of 1,000,015 |
|--------------------|----------:|------------------------------:|
| xjb64-full         |      7.12 |                              0 |
| xjb64-compressed   |     12.61 |                              0 |
| dragonbox-full     |     17.70 |                              0 |
| __fpfmt__          | __20.60__ |                          __0__ |
| dragonbox-compact  |     20.89 |                              0 |
| schubfach-mini     |     25.69 |                              0 |

fpfmt's core conversion is competitive (Cox measured ~tie with Dragonbox's
`to_decimal`), but at the string boundary its plain formatter loses to the
per-length dispatch formatters — same reason dragonbox-full beats it here.
Output is always-exponential (`1.2345e+04`), which is strtod-clean but not
mold's JSON house style.

### Parse (parse_bench, 1,000,013 inputs, bit-exact verification)

| Input set              | strtod | eisel-lemire (vendored, compact) | fpfmt |
|------------------------|-------:|---------------------------------:|------:|
| shortest JSON-style    | 29.8 ns | 23.2 ns | __22.3 ns__ |
| 17-digit scientific    | 24.9 ns | 20.1 ns | __17.6 ns__ |

Zero failures everywhere. fpfmt parse ≈ eisel-lemire on realistic input,
~12 % faster on worst-case-width input — confirming Cox's Apple-silicon
numbers on ours.

### Size (nm address-diff, arm64 -O2)

| Component                          | text (code) | rodata (tables) | total |
|------------------------------------|------------:|----------------:|------:|
| fpfmt print+parse (one table)      |     ~2.7 KB |         11.3 KB | ~14 KB |
| eisel-lemire parse (compact cfg)   |      8.9 KB |          1.3 KB | 10.2 KB |
| xjb64-compressed print             |     ~1.5 KB |           536 B | ~2.0 KB |
| dragonbox-compact print            |     ~1.9 KB+ |        1 016 B | ~3 KB |

Note the composition inversion: eisel-lemire is code-heavy (its 8.9 KB is
dominated by the bigint digit-comparison fallback for >19-digit inputs),
fpfmt is table-heavy (1.1 KB of parse code, no fallback — it __rejects__
>19 significant digits).

### Verdict for mold

- __fpfmt's unified-table pitch does not pay off for mold.__ It beats
  full-table stacks (11 KB vs ~26 KB), but mold's chosen configs are the
  compressed ones: xjb64-compressed (536 B) + eisel-lemire-compact
  (1.3 KB rodata) ≈ __1.8 KB of tables vs fpfmt's 11.3 KB__, and both of
  those beat or match fpfmt on speed in their direction.
- __Parse can't drop the fallback anyway.__ JSON payloads may legally
  carry arbitrarily many digits; correctly-rounded parsing of >19-digit
  input needs the bigint path fast_float already has. fpfmt-as-parser
  would need the same machinery added back.
- __Port scope__: double only (float32 would need its own analog; xjb
  ships a dedicated 64 B-table float32 path). Not constexpr-audited.
- Where fpfmt __would__ win: a system that also needs fixed-width
  printing (Ryū Printf's tables for that are ~105 KB) or wants one
  auditable ~300-line implementation for everything at a relaxed size
  budget. Neither is mold's situation.

## Addendum: fpfmt-compact — R&D on table compression + multiplication fusion

Research question: can fpfmt's 10,960 B unified table be compressed
Dragonbox-style *without* losing the exactness contract that makes its
`uscale` primitive serve parsing and fixed-width printing (not just
shortest printing, where Schubfach-lineage slack makes compression easy)?

### Theory (all machine-checked, exact arithmetic)

1. __Exactness is localized.__ A scaled result `x·2^e·10^p` can be an
   exact quarter-integer only for `p ∈ [-27, 27]`: negative p needs
   `5^|p| | x` (impossible for 64-bit x beyond 5^27), positive p forces
   the uscale shift `s ≤ 62 − 2.32p < 1` past p = 26-27 (using the ≥ 11
   trailing-zero bits of print mantissas). Outside the band, sticky ≡ 1
   and only a one-sided error margin is needed.
2. __Margins scale with 2^(s+tz).__ Enumerating every caller
   (FixedWidth n ≤ 18, `shortest` incl. skewed/subnormal, `parse` d ≤ 19
   digits) gives per-entry reachability classes (p, s, tz) where tz =
   guaranteed trailing zeros of x. Worst class anywhere: s + tz = 8.
3. __Per-entry worst case, exactly.__ For each of 1,737 Pareto-minimal
   classes, the exact minimum distance of `x·pm_true` below the next
   `2^(128+s)` grid point over all reachable x was computed with a
   continued-fraction ladder (`min_mod`: exact min of `a·x mod m`,
   validated brute-force). Requirement: distance > (ε+1)·2^64 where ε is
   the reconstruction error.
4. __Reconstruction is one-sided.__ Entries rebuilt at runtime as
   `ceil(base(10^27j) · lj(5^k) / 2^t)` from exact-ceiling bases satisfy
   `pm_r ∈ [true, true + 2.52)`; ceiling composition preserves the
   one-sidedness the carry-blocking argument needs.
5. __Four exceptions.__ p ∈ {198, 199, 205, −184} lack decoupled
   headroom and are stored exactly (72 B). Notably κ(199) = 0.77: even
   the *full* table has < 1 ulp of decoupled margin there (`parse` b=64
   class) — it is correct only through coupled analysis. Worst-case
   inputs derived from the ladder pass for both tables, but exceptions
   cost nothing and keep the proof decoupled.

### Layout (1,560 B, 7.0× smaller; 9.9× possible without the hot-band merge)

| Piece | Size | Role |
|---|---:|---|
| `k_exact[55]` | 880 B | p ∈ [−27,27] exact (the only exactness-capable band; single range check = predictable hot path for real JSON traffic) |
| `k_pow5[28]` | 224 B | reconstruction multipliers |
| `k_base[24]` | 384 B | every 27th power, exact 128-bit ceilings |
| `k_exc[4]` + keys | 72 B | margin exceptions |

### Verification

- Python model: reconstructed lookup ≡ layout for all 685 entries;
  per-entry adversarial worst-x (both grid sides, from the CF ladder):
  0 failures; full differential suites vs CPython (`shortest` 172k incl. all
  2^k and subnormals, `parse` 150k + underflow band, FixedWidth 60k,
  round-trip 50k): 0 mismatches.
- Fused `shortest` ≡ unfused `shortest` on 232k values: bit-identical.
- C++ harness: 1M-value print round-trip 0 failures; both parse sets 0.
- Bonus: the reachability enumeration exposed a port bug in fpfmt_fast.h
  (shift ≥ 64 for extreme-underflow parses like `1e-343`; Go semantics
  return 0, the `s & 63` mask did not) — fixed and regression-tested.
- A second underflow regression found after production integration exposed
  `pack64`'s exponent precondition at decimal magnitude `10^-324`
  (`1.003e-324` incorrectly produced a nonzero payload; `9e-324` rounded to
  one rather than two subnormal units). `parse_impl` now classifies the two
  exact subnormal midpoints before scaling. Public-adapter differential tests:
  1,000,000 mixed decimal prefixes plus 815,936 digit-count/exponent boundary
  cases per fpfmt table policy, 0 mismatches against Eisel-Lemire.

### Results (M4 Pro, clang 21, same harness)

| Variant | Table rodata | Print uniform | Print typical | Parse shortest | Parse 17-digit |
|---|---:|---:|---:|---:|---:|
| fpfmt (full, unfused)   | 10,960 B | 20.8 ns | 19.1 ns | 22.8 ns | 17.4 ns |
| fpfmt-fused (full)      | 10,960 B | 22.1 ns | 20.3 ns | — | — |
| __fpfmt-compact__ (fused) | __1,560 B__ | 26.5 ns | 22.3 ns | 25.4 ns | 20.0 ns |
| xjb64-compressed        |    536 B | 12.8 ns |  9.9 ns | — | — |
| eisel-lemire (compact)  |  1,256 B | — | — | 23.7 ns | 20.3 ns |

- __Compression cost__: ≈ +3–4 ns on uniform exponents, ≈ +2 ns on
  typical traffic (exact band needs no reconstruction).
- __Fusion finding (negative result worth having)__: replacing `shortest`'s
  2–3 independent wide multiplies with 1 multiply + shift-adds is ~1.3 ns
  *slower* on the M4 — the multiplies were independent and executed in
  parallel; fusion trades throughput work for a serial dependency chain.
  xjb's speed comes from shorter dependency chains, not fewer
  multiplications. On in-order Cortex-M (where 64×64→128 is 4+ real
  multiplies) the fused kernel should invert to a win — unmeasured,
  needs a target build.
- __Parse parity__: fpfmt-compact parse ≈ eisel-lemire-compact speed at
  comparable table size — while the same 1.5 KB table also serves
  printing. The missing piece for mold remains a >19-significant-digit
  fallback (JSON legality), which fast_float carries ~8.9 KB of bigint
  code for.

### Standalone footprint (both directions)

fpfmt-compact: ~1.9 KB rodata (1,560 + digit tables) + ~2.5 KB text.
For comparison: xjb-comp print + eisel-lemire-compact parse ≈ 1.8 KB
rodata + ~10.4 KB text.

### Open items

- float32 analog (xjb ships one in 64 B; the same analysis applies).
- In-order-core measurement of the fused kernel (Cortex-M33 target).
- The four exception entries would vanish under a coupled per-entry
  proof (Cox's Ivy-style); 72 B says it isn't worth the proof debt.

## Addendum: closing the gap to xjb — what moved, what didn't, and why

Goal: shrink fpfmt vs xjb without adding algorithmic/code complexity;
non-CPU-specific levers first. Method: an ablation split (`core-*`
bench entries return the raw `(d,p)` integer, skipping digit emission)
to localize the cost before touching anything. M4 Pro, clang 21.

### Where the time actually is (ablation)

| Stage | ns (uniform) |
|---|---:|
| fpfmt `shortest` core only | 10.2 |
| dragonbox `to_decimal` core only | 8.3 |
| fpfmt formatting layer (`to_chars − core`) | ~9.7 |
| xjb64-full *entire* pipeline | 7.1 |

The core is within 2 ns of Dragonbox. The dominant fpfmt cost is the
**formatting layer** — larger than xjb's whole pipeline. That is the
target.

### What moved (kept)

1. __Fixed-work formatter__ (`format_base10_17`, shared by all three
   variants). The old emitter walked a `while nd>=8 / if>=4 / if>=2`
   ladder — data-dependent branches on random digit counts. Replaced
   with constant work: left-justify `u = d·10^(17−nd)` (exact, <2^57)
   and emit a fixed 1+8+8 pattern via the pair table, hierarchically
   split (`u→hi9,lo8`; halves independent). Output byte-identical
   (top `nd` digits unchanged; trailing zeros overwritten by the
   exponent). ~1 ns.
2. __Branchless exponent sign__: `p<0` was a coin flip on
   mixed-magnitude data; folded into the sign bit
   (`'+' − 2·(p>>31)`, `|p|` branch-free). No output change. ~0.2 ns.
3. __Branchless reconstruction normalize__ (compact): the shift
   `t∈{63,64}` was a ~50/50 branch; folded to `sh = 1 − (top>>127)`,
   bit-identical (verified vs the exact reference over all 630
   reconstructed entries).

Result (median ns):

| Variant | print uniform | print typical |
|---|---:|---:|
| fpfmt (before) | 20.8 | 19.1 |
| __fpfmt (after)__ | __19.8__ | __18.1__ |
| fpfmt-compact (before) | 26.5 | 22.3 |
| __fpfmt-compact (after)__ | __25.5__ | __20.9__ |

`parse` is untouched by these (formatter-only) and stays at
eisel-lemire parity (17.4 / 22.8 ns).

### What didn't move (negative results, kept for the record)

- __Branchless normalize is neutral on the M4__ (core-compact
  17.6→17.6). The reconstruction is *dependency-bound*, not
  *branch-bound* — the OoO core already hid the misprediction. Kept
  anyway: bit-identical, cleaner, and it should help the in-order
  Cortex-M33 (mold's target), where mispredicts aren't absorbed and
  there's no OoO to overlap the chain. Same caveat as the fused kernel.
- __jeaiii-style multiply formatter: analysed, not implemented.__ It is
  a *throughput* optimisation (no division ports contended). This
  workload converts one value at a time and is *latency*-bound; the
  current hierarchical division-split is already ~4-deep in the
  dependency graph (parallel halves) vs jeaiii's ~9-deep sequential
  digit peel. jeaiii would not help here and adds code. Skipped on
  merit, not effort.

### The wall (honest)

xjb's 2.7× on print is __architectural, not ISA__:
- __One multiply, not two.__ fpfmt's `shortest` scales `min` and `max`
  (two independent `uscale`) then reconciles; xjb/Schubfach scale once
  and derive digits by comparison. Fusing fpfmt's two into one was
  measured *slower* on OoO (dependency chain vs parallel multiplies).
- __No separate stringify pass.__ fpfmt materialises a shortest integer
  `d` then converts it to ASCII; xjb generates digits *inside* the core
  from the fixed-point form, never materialising `d`.

Both together are why xjb's whole pipeline (7 ns) beats fpfmt's
formatter alone (~10 ns). Closing them means adopting Schubfach's
single-multiply digit generation — i.e. reimplementing xjb, which is
the complexity this exercise is explicitly avoiding. No simple
CPU-specific trick closes a two-pass-vs-fused gap; the only ISA lever
left is SIMD digit emission (what Żmij adds over xjb), which is severe
complexity and was ruled out.

__Verdict__: ~5 % shaved with clean, portable, output-identical changes
that also serve mold's in-order target; the remaining gap is a
deliberate architecture/complexity trade, not low-hanging fruit. For
mold, fpfmt-compact now prints at 20.9 ns typical and parses at
eisel-lemire parity from a 1.5 KB table serving both directions — the
relevant win remains size-per-capability, not raw print throughput
(where xjb-compressed's 9.9 ns is unbeaten without its complexity).

## Addendum: rough Cortex-M33 check (static ISA, not cycles)

mold's real target is Cortex-M33 (32-bit, in-order, minimal branch
prediction, no HW 64x64->128). No cycle-accurate M-profile sim was on
hand and QEMU is functional-only, so instead of fake "ns" this is a
static instruction count of the hot kernels cross-compiled with clang
(`--target=arm-none-eabi -mcpu=cortex-m33 -mthumb`,
`experiments/dtoa/m33_isa_probe.cpp`). Two findings, one of them a
blocker:

### Blocker: the port doesn't build for M33 as-is

`__int128` is rejected by clang for 32-bit M-profile
("not supported on this target"). fpfmt/​fpfmt_compact use `__uint128_t`
throughout (uscale, reconstruction, fused kernel), so an M33 build
needs a portable u128 (uint64/uint32-limb) layer first — a
`mul64()->{hi,lo}` folding to UMULL/UMLAL/UMAAL. Not hard, but real work
that the x86/ARM64 `__int128` shortcut hides. The probe includes the
stand-in layer.

### The OoO conclusions partly invert on M33 (static mul / IT counts)

| kernel | wide muls | IT / cond-branch |
|---|---:|---:|
| recon (constant-shift, shipped) | 8 | 1 |
| recon (variable-shift "branchless") | 8 | 7 |
| `shortest` core unfused (2 uscale) | 8 | 0 |
| `shortest` core fused (1 mul + shift-adds) | 4 | 4 |

- __Fused `shortest` halves the multiply count (4 vs 8).__ On the OoO M4 the
  two unfused multiplies were independent and ran in parallel, so fusion
  was neutral/slightly negative; on M33, where each 64x64 is ~4
  UMULL-class ops and there is no OoO overlap, halving the wide-multiply
  count is a real win. So compact's fused kernel — chosen "for the
  in-order target" on faith earlier — is now backed by the count.
- __The variable-shift "branchless" normalize is worse everywhere__:
  neutral on OoO (dependency-bound), and on M33 the 64-bit variable shift
  lowers to IT-guarded Thumb (7 IT blocks vs 1 branch). __Reverted__ to
  the constant-shift branchy form, which is best on both. A bet that
  measurement killed — the value of actually looking.

Caveat: static counts, not cycles; the fused kernel's own variable
shift-adds add a few IT blocks, but multiplies dominate M33 cost so it
still nets ahead. A cycle-accurate run on real M33 silicon is the
honest way to close this, and is the remaining open item.

## Addendum: length-adaptive formatting — the win the benchmarks were hiding

"Is there nothing left?" There was, and the uniform/typical benchmarks
were the wrong yardstick. `shortest` returns the shortest digit string with
trailing zeros trimmed, so real decimals — sensor readings, config,
JSON (`23.5`, `1013.25`, `0.042`) — have few significant digits
(nd = 2..6). The fixed-17 formatter padded and emitted all 17 anyway.

Fix (one predictable branch): nd <= 8 emits a single 8-digit block;
else the full 1+8+8. Work now proportional to output length. Added a
`DTOA_SHORT` dataset that builds values from short decimal strings so
their shortest form is genuinely short (models mold's traffic).

| distribution | fpfmt | fpfmt-compact | dragonbox-full | xjb64-comp |
|---|---:|---:|---:|---:|
| uniform (random ~17-digit) | 20.5 | 26.6 | 18.2 | 12.8 |
| typical (log-uniform reals) | 18.6 | 21.5 | 16.9 | 10.0 |
| __short-decimal (mold)__ | __16.4__ | __19.3__ | 17.2 | 10.2 |

- On short decimals fpfmt drops to __16.4 ns — faster than
  dragonbox-full__ — and fpfmt-compact to 19.3 (small |p| also stays in
  the exact band, so no reconstruction *and* adaptive formatting).
- Cost: ~0.6 ns on uniform (the branch, always not-taken there). That
  distribution is random 17-digit reals — not what an embedded JSON
  serializer emits. Net win for the actual target; a wash-to-tiny-cost
  elsewhere.
- 0 round-trip failures on 1M values in every distribution.

Lesson: the "architectural wall" is real for beating xjb on *random*
doubles, but "nothing left" was wrong — matching the work to the data
distribution recovered ~2 ns exactly where mold spends its time. The
remaining gap to xjb-compressed on short data (16.4 vs 10.2) is still
the single-multiply + fused-digit-gen architecture, unchanged.

## Addendum: u128 portability layer — compiles for Cortex-M33

The M33 blocker from the ISA probe (clang rejects `__int128` on 32-bit
M-profile) is resolved with a tiny dual-path shim,
`../../include/mold/conv/fpfmt/fpfmt_u128.h`:

- native `__uint128_t` when `__SIZEOF_INT128__` is defined
  (x86-64, ARM64) — every primitive folds to 1-2 instructions, so the
  M4 bench and desktop path are unchanged;
- an explicit `{hi,lo}` struct with schoolbook arithmetic otherwise
  (Cortex-M33), reachable anywhere via `-DFPFMT_NO_INT128`.

The kernels (`uscale`, compact `prescale`/`uscale_from_product`/`shortest`) were
rewritten to route their nine 128-bit operations through the shim
(`u128_mul`, `u128_add/sub/add64/or64/shl1/shl64`, `u128_hi/lo`). Same
source both ways.

Validation:
- __Correctness of both paths__: a differential harness (to_chars ->
  strtod round-trip + full/compact string agreement) over ~2,000,000
  random doubles plus short-decimal/edge cases — __0 failures on the
  native path AND 0 on the forced-portable path__ (`-DFPFMT_NO_INT128`),
  identical output.
- __M4 regression__: bench round-trip still 0 failures, timings
  unchanged (native primitives inline to the prior code).
- __M33 ISA acceptance__: the portable shim cross-compiles for
  `-mcpu=cortex-m33 -mthumb` and lowers the 64x64->128 multiply to __4
  hardware multiply instructions, with zero `__int128` references and
  zero compiler-rt libcalls__ (`__multi3`/`__aeabi_*`) — self-contained
  M-profile code, no runtime-library dependency for the 128-bit math.
  (Cross-compiled here by stubbing `<cstdint>`, which this host lacks
  for bare metal but mold's Zephyr toolchain provides.)

Net: fpfmt-compact now builds for mold's actual target. The remaining
open item (real-silicon cycle timing) is unchanged; everything the
static probe predicted — fused kernel halves M33 multiplies, constant
shifts beat variable — now sits on a base that actually compiles there.

## Addendum: second compact pass — remove duplicated data and latent work

The previous compact result still had four small inefficiencies. This pass
kept only changes that survived direct ablation and preserved the existing
one-sided reconstruction proof; no cache approximation or shortest-bound
inequality changed.

### Retained

1. __Store normalized powers of five.__ Reconstruction consumed
   `5^k << countl_zero(5^k)` but stored raw `5^k`. `k_pow5_norm` stores the
   consumed value directly: same 224 B, one fewer CLZ and 64-bit variable
   shift on every reconstructed lookup. This matters more on 32-bit M33
   than ARM64.
2. __Deduplicate the nonnegative exact band.__ For every `p in [0,27]`,
   the exact scaler is `{k_pow5_norm[p], 0}`. Those 28 pairs duplicated the
   normalized table. `k_exact_neg[27]` now stores only `p in [-27,-1]`;
   nonnegative exact lookups reuse `k_pow5_norm`. The power table is now
   __1,112 B instead of 1,560 B__ (-448 B, -28.7%), enforced by a
   `static_assert`. This also removes the second table load on the common
   positive-exact path. Immediate typical-path A/B: compact print
   21.59 -> 20.90 ns and compact core 13.68 -> 12.94 ns; short-decimal
   print 19.68 -> 19.06 ns and core 8.97 -> 8.38 ns.
3. __Replace signed floor division by 27.__ Over the complete scaler domain
   `p in [-343,341]`,
   `floor(p/27) = (((p+351)*607)>>14)-13`. A compile-time exhaustive
   inequality check proves all 685 inputs. This replaces the signed
   correction/division sequence with one 32-bit multiply and shift.
   Reconstruction-heavy compact core improved about 0.6 ns in the direct
   uniform-exponent ablation; exact-band traffic stayed flat.
4. __Add a six-digit formatter tier.__ Mold's sensor/config values have
   1-6 significant digits, but the adaptive path still emitted eight.
   `write6` removes one div/mod stage and two stores; 7-8 digits retain
   `write8`, and 16-17-digit inputs retain the same outer branch and
   fixed-17 path. Immediate A/B with Dragonbox stable: fpfmt
   15.86 -> 15.39 ns and compact 18.51 -> 17.91 ns on `DTOA_SHORT`.
5. __Remove an unreachable portable-u128 branch.__ Compact `shortest`'s only
   `u128_shl64` calls have shifts in `[9,62]`; the `s==0` arm was dead.
   The M33 lowering drops the compare/branch and zero-case moves. Native
   `unsigned __int128` code is unchanged.

Frequency drift across the longer sweep made absolute start/end timings
misleading, so per-change claims above use adjacent A/B runs. Relative to
full-table fpfmt, compact's median overhead still narrowed consistently:
about 1.6 ns on reconstruction-heavy core measurements and 0.5-0.9 ns on
typical/short paths.

### Rejected after measurement

- __Carry digit count out of `shortest`__: the extra trim bookkeeping moved work
  onto the critical path; short-decimal fpfmt regressed 16.9 -> 18.3 ns and
  compact 19.1 -> 21.6 ns. Fully reverted.
- __Dedicated high-half portable multiply__: clang emitted byte-equivalent
  Cortex-M33 assembly for `high(full_mul)` and `mul_hi`; source duplication
  bought nothing. Reverted.
- __Fast path for reconstruction `k==0`__: only 1/27 reconstructed entries;
  compact core changed 17.23 -> 17.33 ns. The added branch was not worth it.
- __Explicitly share equal min/max offsets__: the corrected M33 probe has a
  shorter common path, but M4 regressed slightly (core 8.10 -> 8.24 ns).
  Leave this as a real-silicon M33 experiment, not a universal change.

### Verification

- Native and forced-portable (`FPFMT_NO_INT128`) focused suites each checked
  5,026,307 finite float64 bit patterns (random plus every exponent with
  boundary significands), exact full/compact output agreement, and
  bit-identical `strtod` round-trip: __0 failures__.
- Each path also checked 3,000,000 random `(19-digit d, p)` `parse` cases over
  all 685 table exponents against full-table fpfmt: __0 mismatches__.
- `fmt` was compared byte-for-byte with an independent reference for every
  integer `d in [1,999999]`: __999,999/999,999 exact__.
- The normal benchmark and parse benchmark still report zero failures.

Remaining high-value work is target evidence, not another speculative
rewrite: run compact fused/unfused and the equal-offset variant on real M33
silicon. A path histogram (exact/exception/reconstructed and digit-length
bins) should accompany it. The other large print gap remains Schubfach/xjb's
single-scaled-value, in-core digit generation; transplanting that is still
an algorithm replacement, not a compact fpfmt cleanup.

### Correction: fused `shortest` is not the M33 default

The earlier M33 probe modeled fused min/max products using only a shifted
high word. The real operation shifts a 64-bit scaler into a `{hi,lo}` pair,
then performs 128-bit add/sub with carry/borrow. After correcting the probe:

| `shortest` kernel | Thumb instructions | limb multiplies | conditional / IT |
|---|---:|---:|---:|
| unfused (two full products) | 49 | 8 | 3 |
| fused (one product + two pair shifts) | 76 | 4 | 9 |

This reverses the previous M33 recommendation: fewer multiplies do not make
the longer shift/carry dependency chain cheaper. M4 had already measured
fusion slower. `fpfmt::shortest_impl` is a prescale-parameterized template and
compact calls that same unfused core, avoiding both fusion and a copied
algorithm. The fused implementation remains only behind the existing
full-table ablation.

Adjacent/relative benchmarks avoid the machine-frequency drift during this
long run. Switching only compact's `shortest` core narrowed its overhead versus
full fpfmt by roughly __1.0-1.3 ns__ on uniform/typical core measurements;
on short decimals the compact core gap fell from about __1.8 ns to 0.6 ns__.
The persisted `dtoa_test` now covers all three fpfmt print paths across
10,000,054 doubles and checks full/compact/fused output byte-for-byte; both
contracts passed with zero failures. Parse verification also remained at
zero failures. Real M33 timing is still required, but the static evidence no
longer justifies shipping the larger fused dependency chain by default.
