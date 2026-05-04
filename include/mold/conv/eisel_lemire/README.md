# Eisel-Lemire — string to floating-point

Vendored backend for `mold::to_floating` (string → float / double).

## Provenance

Files are copied verbatim from Boost.Charconv 1.90.0
(`boost/charconv/detail/fast_float/`), which itself is a derivative of
Daniel Lemire's standalone `fast_float` library:

- Upstream: <https://github.com/fastfloat/fast_float>
- Boost adaptation: Matt Borland
- License: BSL-1.0 (see `LICENSE`)

The algorithm is Eisel-Lemire (Lemire, _Number parsing at a gigabyte per
second_, 2021). Round-trip safe for every IEEE-754 binary32/binary64;
fast path covers ~99% of real-world inputs in 5–15 ns/parse on M-class.

## Current state

__Vendored as-is. Not yet wired up.__ Files retain their original
namespacing (`boost::charconv::detail::fast_float::`) and Boost-prefixed
macros (`BOOST_CHARCONV_FASTFLOAT_*`). Before integration:

1. Rename namespace to `mold::eisel_lemire::detail`.
2. Replace Boost macros with mold equivalents (most are thin wrappers
   around `if (cond) return error;` and `assert()`).
3. Adjust `#include` paths from `<boost/...>` to relative.
4. Add a thin wrapper at `include/mold/conv/floating.h` exposing
   `mold::to_floating` analogous to the existing `to_chars`.

## Files

| File | LoC | Purpose |
|---|---:|---|
| `fast_float.hpp` | 48 | Public entry — `from_chars(first, last, value, fmt)` |
| `parse_number.hpp` | 247 | Top-level parsing dispatch |
| `ascii_number.hpp` | 288 | Character-level digit scanning |
| `decimal_to_binary.hpp` | 196 | Eisel-Lemire fast path math |
| `bigint.hpp` | 623 | Slow-path arbitrary-precision fallback |
| `digit_comparison.hpp` | 442 | Slow-path digit-by-digit comparison |
| `fast_table.hpp` | __708__ | __pow10 lookup table — ~10 KB rodata__ |
| `float_common.hpp` | 628 | Shared types and utilities |
| `constexpr_feature_detect.hpp` | 47 | Compile-time feature gates |
| __Total__ | __3 227__ | |

## Compactness target

The full pow10 table in `fast_table.hpp` is __~10 KB rodata__ — the dominant
contributor to footprint. The compact-ification plan mirrors what xjb
already does for dtoa:

1. Store every Nth pow10 entry (compression ratio ~27).
2. Recover intermediate values via multiplication by `pow5[offset]`.
3. Aim for total rodata ≤ __1 KB__, comparable to dragonbox-compact and
   matching mold's existing dtoa size budget.

This is a follow-up step. The full table is vendored first to establish
correctness; compactness is an optimization with measurable trade-offs
(speed cost ≈ 0–1 ns per slow-lane call).

Possible further win: see if xjb's existing `pow10_base_and_pow5_rlz`
table from `mold/conv/xjb64/impl.h` is reusable for the parsing side.
The ranges overlap (xjb covers [-297, +297], Eisel-Lemire needs [-342,
+308]) but the alignment may differ. Worth investigating before
duplicating ~600 B of rodata.
