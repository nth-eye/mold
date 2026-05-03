# Number Conversion Research

Context: this note looks at using the private `nth-eye/nth` work and Cassio
Neri's Teju Jagua work as a basis for two mold goals:

- wider JSON key support for `field_t<>`-style keys that CBOR and MessagePack
  can already represent natively;
- replacing `vsnprintf`-based JSON number output with small, deterministic,
  no-locale conversion primitives.

No code changes were made from this investigation.

## Sources Reviewed

- Private `nth-eye/nth`, local clone at `/Users/ilya.makarov/Documents/ntheye/nth`,
  branch `pure` at `097ccaf`.
- Private `nth-eye/nth`, branch `feature/teju`, especially commits
  `4815c5c`, `551ad43`, `e85f6c1`.
- Public Teju Jagua reference repository:
  <https://github.com/cassioneri/teju_jagua>, checked locally at `4403283`.
- GCC patch discussion for replacing Ryu with Teju Jagua:
  <https://gcc.gnu.org/pipermail/gcc-patches/2024-August/659782.html>.
- Rust `teju` crate docs:
  <https://docs.rs/teju/latest/teju/>.

## Why This Matters For Mold

CBOR and MessagePack map keys can be real integers, but JSON object keys are
always strings. If mold wants `field_t<123, T>`, enum keys, bool keys, or
eventually float-ish keys to behave consistently across all formats, JSON needs
a compile-time "key value to string" path.

Separately, runtime JSON values currently go through `sink_t::write_vfmt()`:
`%lld`, `%llu`, and `%g`. That pulls in libc formatting behavior, is not
constexpr, is locale-sensitive in principle, and is often a large `.text` cost
on embedded libc builds. The same conversion primitives solve both problems:
compile-time key spelling and runtime JSON number emission.

## Findings From `nth` Branch `pure`

The useful part is `inc/nth/util/string.h`.

Integer to string is a solid starting point:

- decimal output uses a `"00".."99"` digit pair table and emits backwards by
  repeatedly dividing by 100;
- bases 2, 4, 8, 16, and 32 use bit shifts and masks instead of division;
- arbitrary bases fall back to division/modulo;
- the public wrapper writes into caller storage and returns the produced length;
- the `to_string<N>` wrapper demonstrates compile-time integer-to-literal
  storage.

Integer parsing exists too, with selected fast paths for power-of-two bases and
base 10. For mold, this is useful, but it should be tightened into a
`from_chars`-style API that reports overflow and end pointer. The current `nth`
API intentionally returns `0` or a partial value in several failure cases,
which is wrong for mold's schema validation path.

The float parser in `pure` is not good enough for mold as-is. It accumulates
integer and fractional pieces into `int64_t`, tracks at most the direct decimal
pieces it stores, and scales with integer `pow(10, n)` unless configured to use
`std::pow`. That is fine as a small experiment, but it is not a correct
round-trip JSON parser for arbitrary `double`. It can overflow internally and
does not implement the hard decimal-to-binary rounding rules.

The generic print engine is interesting but not the first thing to import:

- `format_ct.h` builds a consteval parse cache for format strings;
- `format_rt.h` validates format strings at compile time but parses at runtime;
- `formatter.h` implements integer, char, bool, and string formatting with
  width/alignment/sign/base flags.

This is useful design material, but it is more machinery than mold currently
needs. Also, its signed integer path uses `-val` before casting to unsigned,
which has undefined behavior for the minimum signed value. Mold should fix that
at the primitive conversion layer, not copy this exact detail.

## Findings From `nth` Branch `feature/teju`

This branch is not a usable float printer.

What it has:

- IEEE-754 trait scaffolding in `inc/nth/teju/ieee754.h`;
- a `teju_process()` skeleton that extracts mantissa/exponent bits;
- decimal digit length experiments in `inc/nth/util/string.h`;
- several lookup-table variants for fast `log10`/digit-count estimation.

What it does not have:

- an implemented Teju algorithm;
- float-to-decimal mantissa/exponent conversion;
- final decimal/scientific string layout;
- JSON-compatible special value handling.

The most useful piece here is the small digit-count approach:

```cpp
size_t log10 = (std::bit_width(x) * 77u) >> 8u;
return log10 + (x >= powers_of_10[log10]);
```

That is more mold-friendly than the larger LUT experiments. It is compact,
constexpr, and good enough for buffer sizing.

## Findings From Public Teju Jagua

Cassio's repository is the real reference implementation, under Apache-2.0.
It is serious work, but it is explicitly partial. The README says Teju Jagua
computes the main shortest-decimal step for finite, strictly positive floating
point values. It does not handle sign, zero, infinities, NaNs, or final string
assembly; callers must add those layers.

The public C code exposes generated per-type entry points such as
`teju_double_to_decimal()`, which returns decimal fields rather than a final
string. Internally it has the expected shortest-decimal machinery: binary
mantissa/exponent decoding, small-integer fast path, centered/uncentered cases,
power-of-5 divisibility checks, modular inverses, and generated tables.

The GCC mailing list discussion is a good signal but not a proof we can drop it
into mold. Cassio reports tests matching Ryu/Dragonbox and performance wins,
plus smaller table needs. That makes Teju worth an experiment. It does not make
it a low-risk dependency for a small embedded serialization library.

The Rust `teju` crate is worth watching separately because it wraps the core
algorithm into a usable API that performs final formatting and offers decimal
or scientific notation. It is Rust, not something to import directly, but it
shows the missing layer mold would need to build around Cassio's C core.

## Recommended Mold Path

Do not start with a generic `printf`.

Start with a tiny conversion header, likely `include/mold/util/conv.h`, with
no heap, no locale, no exceptions, and no `std::format`.

Phase 1: integer output.

- `to_chars_uint(char* first, char* last, uint64_t v, unsigned base = 10)`;
- `to_chars_int(char* first, char* last, int64_t v, unsigned base = 10)`;
- use `digits_100` for decimal and bit paths for power-of-two bases;
- handle `INT64_MIN` by converting magnitude in unsigned arithmetic:
  `uint64_t mag = uint64_t(0) - uint64_t(v)`;
- return `{ptr, error_t}` or a small local equivalent, not `0` as ambiguous
  failure.

This immediately supports compile-time JSON spelling for integer `field_t<>`
keys and runtime replacement of `%lld`/`%llu`.

Phase 2: integer parsing.

- replace the current hand-rolled JSON integer accumulation with a shared
  `from_chars` primitive;
- preserve the current signed/unsigned distinction in `primitive_t`;
- reject overflow explicitly at parse time.

Phase 3: minimal JSON key spelling.

- support string keys, integer keys, enum keys, and bool keys first;
- defer floating keys unless there is a real use case. JSON allows string keys,
  but float key spelling policy is a design question: shortest, fixed,
  scientific, special values, and `-0` all need a chosen canonical form.

Phase 4: float output experiment.

- wrap Teju Jagua behind a mold-local API that returns a JSON number string;
- add sign, zero, negative zero, finite-only handling, and policy for rejecting
  or spelling NaN/inf;
- add final decimal/scientific layout;
- test against `std::to_chars`/`from_chars` on host builds, exhaustive `float`
  if feasible, and randomized `double`.

Phase 5: float input.

- this is separate from Teju; Teju is float-to-string.
- either keep using a simple current parser with known limitations for now, or
  later implement/import a proper decimal-to-binary parser. The current parser
  is stricter than before but not a full correctly-rounded conversion.

Phase 6: compile-time checked formatting.

- only after conversion primitives are stable.
- the `nth` format parser is useful inspiration, but mold probably wants a much
  smaller internal formatter, mostly for diagnostics and JSON number emission.

## Expected Difficulty

Integer conversion: small. A focused port should be a low-risk few-hundred-line
change plus tests. It should reduce dependence on libc formatting and enable
integer JSON key spelling.

Float output: medium to large. Teju gives the hard shortest-decimal core, but
mold still needs the final formatting layer, special-value policy, and a lot of
tests. This is a dedicated branch, not a drive-by cleanup.

Float input: large if the target is correctness comparable to `std::from_chars`.
The `nth` parser is not that. It is useful as a sketch, not as a correctness
foundation.

Generic compile-time `printf`: medium, but strategically later. It is attractive
engineering, but it does not directly solve mold's highest-value problem until
integer and float conversion primitives exist underneath it.

## Bottom Line

Legit:

- port/adapt the `nth` integer conversion primitives;
- use the small digit-count method from `feature/teju`;
- treat Cassio's Teju Jagua as the basis for a float-output experiment;
- build mold's own narrow conversion API before any formatter API.

Bullshit or premature:

- importing the `nth` formatting engine wholesale;
- using the `nth` float parser for production JSON correctness;
- treating the local `feature/teju` branch as an implementation;
- adding floating JSON keys before deciding canonical spelling policy.

The next practical step is integer-only: replace JSON `%lld`/`%llu`, add
constexpr key spelling for integral/enum `field_t<>`, and measure the binary
effect. Float output should be the next isolated experiment after that.

## Addendum (May 2026): Algorithm-pure comparison

The previous version of this addendum mixed the SIMD-driven Żmij/xjb
benchmark numbers with algorithm-pure comparisons. That was unfair —
Żmij's M1 lead is mostly a SIMD win, not an algorithmic one. This
revision separates "what the algorithm does" from "what a particular
implementation does on a particular CPU."

### How many shortest-decimal algorithms exist?

Roughly __nine__, broken into three generations:

__Gen 1 — exact, slow (1990s).__ Use big-integer arithmetic. Always
correct, but ~1500–5000 instructions per conversion.

| Algorithm | Year | Idea |
|---|---|---|
| Steele–White / Dragon2 | 1990 | First correctly-rounded shortest, FP arithmetic |
| Dragon4 (Burger–Dybvig) | 1996 | Big-integer scaling, no FP error |
| dtoa (David Gay) | 1990 | The widespread C implementation, FP-first with correction |

__Gen 2 — fast with caveats (2010–2018).__ Precomputed tables of powers
of 10 + fixed-precision arithmetic. Either occasionally wrong (Grisu),
or correct via fallback (Grisu3 → Dragon4), or unconditionally correct
(Errol, Ryu).

| Algorithm | Year | Idea |
|---|---|---|
| Grisu / Grisu2 / Grisu3 (Loitsch) | 2010 | First fast algorithm; Grisu3 falls back to Dragon4 ~0.5 % |
| Errol3 / Errol4 (Andrysco et al.) | 2016 | Tighter Grisu variant, lower fallback rate |
| Ryū (Adams, PLDI 2018) | 2018 | First fast algorithm with no fallback path; large tables |

__Gen 3 — Schubfach family (2018–2026).__ All descend from Raffaello
Giulietti's __Schubfach__ paper. The differences between members are
about engineering: which table layout, how many multiplications per
hot path, branchless vs branchful, what tail layout. The core
shortest-decimal mathematics is shared.

| Algorithm / impl | Year | Origin / role |
|---|---|---|
| Schubfach (Giulietti reference) | 2018 | Foundation; the cleanest mathematical statement |
| Grisu-Exact (Jeon) | 2018–20 | Schubfach idea independently rediscovered, Grisu-shaped API |
| Dragonbox (Jeon) | 2020 | Schubfach productionised; the de-facto fast reference |
| __yy__ (= ibireme/yyjson, Yaoyuan Guo) | ~2022 | Schubfach implementation tuned for JSON; cited as "yy" in dtoa-benchmark |
| Teju Jagua (Neri) | 2024 | Smaller / shareable tables, simpler dispatch |
| Schubfach-mini (Zverovich) | 2025 | Smallest correct implementation in the family |
| __xjb / xjb64__ (XiangJunBo) | 2025 | "1 multiplication instead of 3" + branchless + compact tables; `xjb64` is the double variant |
| Żmij (Zverovich) | 2025 | xjb's algorithmic refinements + SIMD digit-emission |

So: from 2018 onward, every fast algorithm is Schubfach with different
engineering trade-offs. There's no fundamentally new approach being
proposed in 2026 — the activity is __compression and refinement__.

The dtoa-benchmark ladder confused me on the first pass: most entries
on it (`schubfach`, `dragonbox`, `yy`, `xjb64`, `zmij`) are __different
implementations of the same Gen-3 math__, not different algorithms.
"yy" and "xjb64" specifically:

- `yy` = the float-output code in
  [ibireme/yyjson](https://github.com/ibireme/yyjson),
  function `f64_bin_to_dec`. The source comment cites
  "Raffaello Giulietti, The Schubfach way to render doubles, 2022."
- `xjb64` = the 64-bit-double specialisation of
  [xjb714/xjb](https://github.com/xjb714/xjb)
  (`xjb32` is the same algorithm at single precision).

### What each Schubfach-family member actually changes

- __Schubfach (reference)__: the core. Pigeonhole-principle exponent
  determination + Nadezhin's correctness theorem letting fixed-precision
  integer overestimates of `10^k` replace big-integer arithmetic.
- __Dragonbox__: same math; different table layout that lets the hot
  path do one 64×64→128 multiplication then a small comparison. Adds a
  "compact cache" mode that compresses the table 17× at a small speed
  cost.
- __Teju Jagua__: same math; tables for smaller floating-point types
  __overlap__ with the table for the largest type, so a build only needs
  the largest. Trades dispatch complexity for shared rodata. Also
  factors out the "centred / uncentred" cases more cleanly than
  Dragonbox.
- __Schubfach-mini__: same math, ~200 lines, large pow-10 table inlined
  (617 × 16 B). Uses the Nadezhin overestimate trick to avoid
  arbitrary-precision math entirely. No SIMD, no fast paths, no
  micro-optimisations — just the straight math.
- __xjb__: claims algorithmic refinements over Schubfach: 1 multiply per
  common case (Schubfach takes 3), branchless predicates, compressed
  log10 estimator. Provides both full and compressed tables.
- __Żmij__: xjb's algorithmic refinements + a SIMD codepath for
  emitting decimal digits two at a time on x86 (SSE) and ARM (NEON).
  The algorithmic part is xjb-class; the headline benchmark number is
  the SIMD part.

### Full comparison matrix (Gen 3, algorithm-pure where possible)

All numbers are for the __double-precision__ specialisation. LOC are
counted from upstream sources; "core LOC" excludes inlined tables
where the source separates them. Table sizes are byte counts of the
primary power-of-10 cache. Speeds in the "scalar M4" column come from
Champagne-Gareau et al.'s 2026 experimental review, Apple M4 Max, scalar
paths only. Speeds in the "M1 dtoa-benchmark" column come from the
public dtoa-benchmark ladder on Apple M1 Pro and __include any
SIMD/intrinsic paths the implementation enables by default__ — that's
the column where Żmij wins because of NEON, not algorithm.

For the older algorithms (Gen 1–2) I include only the rows the user
might want to compare against; the focus is Gen 3.

| # | Implementation | Year | License | Core LOC | Table size | Has special-case handling? | Scalar ns/double (M4) | M1 dtoa-bench ns/double | Includes SIMD by default | Fallback path |
|---|---|---|---|---:|---:|:---:|---:|---:|:---:|:---:|
| 1 | Dragon4 (Drachennest) | 1996 | BSL-1.0 | 867 | none (big-int) | yes | 69–190 | — | no | n/a |
| 2 | Grisu3 (Drachennest) | 2010 | BSL-1.0 | 1 231 | ~1.3 KB | yes | 10–26 | — | no | __yes__ → Dragon4 |
| 3 | Ryū-64 (Drachennest) | 2018 | BSL-1.0 | 2 396 | ~11 KB | yes | 9.9–13 | 46.07 | no | no |
| 4 | Schubfach reference (Drachennest) | 2018 | BSL-1.0 | 1 354 | ~9.9 KB | yes | 7.2–14 | 53.62 | no | no |
| 5 | Grisu-Exact (jk-jeon) | 2018–20 | Apache-2.0 | (similar to Schubfach) | similar to Schubfach | yes | 11–18 | — | no | no |
| 6 | __Schubfach-mini__ (vitaut/schubfach) | Nov 2025 | MIT | __~263__ (algo) | ~9.9 KB (617 × 16 B) | yes | __≈Schubfach reference__ (24.7 ns on M1 dtoa-bench) | 24.72 | no | no |
| 7 | __yy__ = yyjson f64\_bin\_to\_dec | ~2022 | MIT | bundled inside yyjson | ~9.9 KB | yes | not measured separately | 14.01 | no | no |
| 8 | Dragonbox-full (jk-jeon) | 2020+ | Apache-2.0 | 1 526 | ~10.3 KB (644 × 16 B) | yes | 7.7–12 | 28.95 (full-cache) | no | no |
| 9 | Dragonbox-compact | 2020+ | Apache-2.0 | 1 526 | __584 B__ | yes | slightly slower than full | — | no | no |
| 10 | Teju Jagua (Neri, double) | 2024 | Apache-2.0 | ~1 925 (core 1 228 + table 697) | ~10 KB, shared with smaller types | yes | ≈Dragonbox per author | not in benchmark | no | no |
| 11 | xjb64-full (XiangJunBo) | 2025 | Apache-2.0 | ~1 542 | 15 336 B | yes | not in M4 review | 6.99 (M1) | no (branchless only) | no |
| 12 | xjb64-compressed | 2025 | Apache-2.0 | ~1 542 | __368 B__ | yes | not in M4 review | slightly slower than full | no (branchless only) | no |
| 13 | Żmij (vitaut/zmij) | 2025 | MIT | ~1 258 | ~9.9 KB | yes | algorithm core ≈ xjb without SIMD | __6.45 (M1)__ | __yes__ (NEON + SSE2/SSE4; toggleable via `-DZMIJ_USE_SIMD=0`) | no |

Notes and honest gaps:

- The M1 column intentionally mixes implementations with and without
  SIMD because that's how the dtoa-benchmark publishes its numbers.
  When the SIMD path is the headline (rows 13), the "advantage" over
  rows 8/11 isn't algorithmic.
- Schubfach-mini's reported core LOC of ~263 is the algorithm body
  excluding the 617-entry generated `pow10_significands` table; the
  table itself is ~617 lines of structured initialisers. Total file
  size in the upstream repo is 880 LOC for `schubfach.cc`.
- The "scalar M4" column is from
  [Champagne-Gareau et al. SP&E 2026](https://onlinelibrary.wiley.com/doi/10.1002/spe.70056)
  /
  [arXiv 2603.06581](https://arxiv.org/html/2603.06581).
  That review predates xjb and Żmij. For Teju Jagua I rely on the
  algorithm author's own measurements ([GCC patch cover letter](https://gcc.gnu.org/pipermail/gcc-patches/2024-August/659362.html)),
  which put it at ~2× Ryū for double — i.e. the same cluster as
  Schubfach/Dragonbox.
- The "yy" entry has __no separate LOC__ in the table because it lives
  inside yyjson's monolithic source rather than as a standalone
  library. From the source it's roughly Schubfach reference complexity.
- LOC for xjb and Żmij include the primary `.cc` file; both bundle the
  algorithm with their cache table, so a strict algorithm-only LOC
  would be smaller.

### What this means for the three axes

The previous addendum's qualitative ranking holds, with Schubfach-mini
explicitly placed:

__Pure-scalar throughput__ (M4 ns/double, lower is better):

```
   ~7         ~10        ~14        ~25        ~70+
   ├─Dragonbox─┼──Ryū──┼──Grisu3──┼─Schubfach-mini─┼──Dragon4──┤
        Schubfach          Grisu-Exact   (≈Schubfach-ref)
        (incl. yy, xjb64-scalar, Żmij-scalar all in this band)
```

The 5 ns spread between the leaders is real but small relative to the
overhead of even one cache miss elsewhere. For a serialization library,
algorithm choice within Gen 3 is a single-digit-percent decision unless
SIMD enters the picture.

__Source LOC__ (smaller = easier audit):

```
  smallest                                                                  largest
   │ Schubfach-mini ─ Dragon4 ─ Grisu3 ─ Schubfach-ref ─ Dragonbox ─ xjb ─ Żmij ─ Teju ─ Ryū-64 │
   │      (263)        (867)    (1231)     (1354)        (1526)    (1542)(1258) (1925) (2396)  │
```

Schubfach-mini is the clear smallest. Note that "Żmij is small (1 258)"
is misleading — its smallness is partly because it bundles the
correctness layer cleanly with the SIMD optimisations rather than
splitting across files.

__Table size__ (smaller = better for embedded `.rodata`):

```
  smallest                                                                largest
   │ xjb64-comp ─ Dragonbox-comp ─ Schubfach-ref ─ Schubfach-mini ─ Dragonbox-full ─ Ryū-64 ─ xjb64-full │
   │  (368 B)        (584 B)         (~9.9 KB)        (~9.9 KB)        (~10.3 KB)    (~11 KB) (15.3 KB) │
```

Compact-cache builds of Dragonbox and xjb are the only sub-1-KB tables.
That's a 25× footprint difference vs the full-cache options.

### Updated recommendation (with empirical verification)

The picture below is __after__ measuring all five candidates on
Apple M4 Pro / clang 21 — full numbers and methodology in
[experiments/dtoa/results.md](experiments/dtoa/results.md). Two
estimates from the previous version of this note didn't survive
empirical contact:

- Schubfach-mini's __real__ rodata footprint on M4 is __14.4 KB__,
  not 9.9 KB (an auxiliary `pow10` helper of ~4.5 KB I missed when
  reading just the upstream README). It's also the slowest of the
  five at 24.3 ns/double.
- xjb's table sizes per the README (15 336 B full, 368 B compressed)
  describe the __cache table only__; the actual on-disk rodata for
  full xjb on M4 is 17.9 KB (extra 168 B `constants_double`).
  Compressed xjb is 536 B total, not 368 B.

For mold the empirical priority order is:

1. __Dragonbox-compact (Apache-2.0, 1 016 B rodata, 19.95 ns/double)__.
   Production-hardened: in {fmt} since 2020, in Nim's stdlib, in Rust
   crates, with Jeon's exhaustive 2³² float CI. Dragonbox itself has
   formal proof in Jeon's paper. Lower-risk pick.

2. __xjb64-compressed (Apache-2.0, 536 B rodata, 11.93 ns/double)__.
   Strictly faster (1.7×) and smaller (1.9×) than Dragonbox-compact.
   Empirically clean on our M4 Pro testing — passed all 4.29 G float
   bit patterns plus 10 M-double round-trip plus cross-implementation
   agreement. But: xjb has no peer-reviewed paper (preprint v2 only,
   awaiting MDPI), no formal proof of its specific optimisations, and
   is used in production by exactly __one__ beta-stage Python library
   (ssrJSON, 37 stars). Pick this if the speed/size win matters more
   than production-hardening lineage.

3. __Schubfach-mini (MIT, 14 368 B rodata, 24.33 ns/double)__. The
   smallest source (~263 LOC algorithm + bundled tables = 880 LOC)
   and full IEEE-754 coverage in a small auditable package. But its
   table is bigger than the full Dragonbox cache (10.3 KB) and it's
   the slowest of the five. Pick this only if "smallest source you
   can read in one sitting" is the primary axis.

4. __Teju Jagua__ remains a viable reference for the math, but as a
   drop-in implementation it doesn't beat Dragonbox or xjb on mold's
   axes. Its table-sharing trick wants you to be serializing several
   FP types, which mold isn't.

5. __Żmij__ is the wrong fit for mold — its lead comes from SIMD on
   desktop CPUs that mold doesn't target.

__Correctness signal across all four layers__ (round-trip 10 M
doubles, round-trip 1 M floats, cross-impl agreement, exhaustive
2³² float bit patterns): __every implementation passed cleanly with
zero failures__. xjb's correctness is empirically verified at the
"every possible float input" level even though it lacks formal proof.

The earlier "Phase 4: float output experiment" still stands. Concrete
candidate is now Dragonbox-compact for production safety, or
xjb-compressed if the speed/size advantage tips the balance.

### Sources

- __Empirical measurements (M4 Pro, May 2026)__ — see
  [experiments/dtoa/results.md](experiments/dtoa/results.md) and
  [experiments/dtoa/test.cpp](experiments/dtoa/test.cpp) for the
  full benchmark + correctness suite.
- Champagne-Gareau, M. and Larin, A.,
  "Converting Binary Floating-Point Numbers to Shortest Decimal Strings:
  An Experimental Review", _Software: Practice and Experience_, 2026 —
  <https://onlinelibrary.wiley.com/doi/10.1002/spe.70056>
  ([arXiv HTML](https://arxiv.org/html/2603.06581))
- abolz/Drachennest (reference implementations for fair LOC comparison) —
  <https://github.com/abolz/Drachennest>
- vitaut/schubfach (200-line minimal Schubfach) —
  <https://github.com/vitaut/schubfach>
- vitaut.net, "The smallest state-of-the-art double-to-string implementation"
  (Nov 2025) — <https://vitaut.net/posts/2025/smallest-dtoa/>
- vitaut/zmij (Żmij; SIMD on by default) —
  <https://github.com/vitaut/zmij>
- xjb714/xjb — <https://github.com/xjb714/xjb>
- xjb preprint, manuscript 202511.1698 —
  <https://www.preprints.org/manuscript/202511.1698>
- jk-jeon/dragonbox — <https://github.com/jk-jeon/dragonbox>
- cassioneri/teju_jagua — <https://github.com/cassioneri/teju_jagua>
- Teju Jagua libstdc++ RFC (Aug 2024) —
  <https://gcc.gnu.org/pipermail/gcc-patches/2024-August/659362.html>
- Lemire, "Converting floats to strings quickly" (Feb 2026) —
  <https://lemire.me/blog/2026/02/01/converting-floats-to-strings-quickly/>
