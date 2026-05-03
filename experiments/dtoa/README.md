# dtoa shootout

Vendored implementations of three Schubfach-family shortest-decimal
algorithms, plus a shared benchmark harness, for the purpose of choosing
which one (if any) to import into mold for JSON float-output.

## What's vendored

| Directory                    | Source                                  | License    | Files                                                  |
|------------------------------|-----------------------------------------|------------|--------------------------------------------------------|
| `third_party/dragonbox/`     | <https://github.com/jk-jeon/dragonbox>  | Apache-2.0 | `dragonbox/dragonbox.h`, `dragonbox/dragonbox_to_chars.h`, `dragonbox_to_chars.cpp`, `LICENSE` |
| `third_party/xjb/`           | <https://github.com/xjb714/xjb>         | Apache-2.0 | `ftoa.h`, `ftoa.cpp` (full table), `ftoa_comp.cpp` (compressed table), `LICENSE` |
| `third_party/schubfach_mini/` | <https://github.com/vitaut/schubfach>   | MIT        | `schubfach.h`, `schubfach.cc`, `LICENSE`               |

Local modifications to vendored code:

- `xjb/ftoa_comp.cpp` — added an `#ifndef`-guard around its built-in
  `#define USE_NEON_SSE2 1` so the build can override it from the
  command line. Otherwise the source is unchanged.

Nothing under `experiments/` is referenced by the main `mold` library
or its test build. The `experiments/dtoa/` subtree is self-contained
and deletable.

## Build

```
cmake -S experiments/dtoa -B experiments/dtoa/build -G Ninja
cmake --build experiments/dtoa/build
experiments/dtoa/build/dtoa_bench
```

CMake options:

- `-DDTOA_O3=ON` — use `-O3` instead of the default `-O2`.
- `-DDTOA_NO_VECTORIZE=ON` — pass `-fno-vectorize -fno-slp-vectorize` to
  block clang's autovectorizer. On aarch64 this turned out to make no
  measurable difference (the implementations' generated code was already
  scalar), but the option is available for sceptics.

The CMake config also sets `XJB_USE_SIMD=0` and `USE_NEON_SSE2=0` to
defeat xjb's explicit NEON/SSE intrinsics. All numbers reported in
[results.md](results.md) were collected with these defines on.

## Methodology summary

- 1,000,015-double dataset: 1 M random doubles biased towards typical
  magnitudes (60 % in `[1e-10, 1e10]`, 20 % small, 20 % large), plus 15
  edge cases (zeros, ±inf, NaN, subnormals, max/min representable, a few
  hand-picked values).
- Each implementation goes through 3 warmup passes, then 11 outer runs of
  4 inner iterations each. Per-run nanoseconds-per-call is computed; we
  report min / median / mean / stddev.
- Round-trip check: every output is re-parsed with `std::strtod` and
  compared bit-for-bit against the source value (finite values only;
  inf/nan spelling is not verified because the algorithms don't claim a
  canonical form for those). All five implementations pass with zero
  failures across the full 1 M dataset.
