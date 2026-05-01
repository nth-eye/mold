# refactor.md — review batch 1

Summary of the first refactoring/security batch driven from a code review of the
mold library. Captures what was changed, what was deliberately discarded, and what
remains open. Measurements were taken with `measure.sh` against an `-Os` build
of `exec_mold` and `test_mold` on macOS arm64 / GCC 14.3.0, with
`-fdata-sections -ffunction-sections`.

## Branches

All work is local; nothing is pushed.

| Branch | Contents | Recommendation |
|---|---|---|
| `refactor/review-batch-1` | Points 2, 3, 20, 14 + this `refactor.md`. | Merge candidate. |
| `refactor/review-batch-1-p15-light` | Adds the light P15 helper-extraction commit on top of P14. | Hold. Per-`_impl` symbols shrink (−160 B summed) but section `.text` and `.eh_frame` grow; net is a small loss. Kept for reference and future revisit. |
| `refactor/review-batch-1-p15-heavy` | Branches from p15-light. Replaces the binary writers with a `binary_write_impl<Policy>` template in `include/mold/refl/write_common.h`. | Hold. Saves only 8 B `.text` vs. light. Templates do not actually share generated code — each instantiation is fully distinct. Not worth the extra abstraction. |

## Baseline (commit `8ad18ad`, before any work)

| Metric | Value |
|---|---|
| `__text` | 28332 B |
| `__TEXT __const` (rodata) | 3824 B |
| `__DATA_CONST __const` | 6688 B |
| `__eh_frame` | 13072 B |
| Stripped binary | 169920 B |
| `sizeof(parse_frame_t)` | 56 B |
| `sizeof(reflection_t)` | 88 B (with `MOLD_REFLECTION_CBOR_FIELD_KEYS=true`) |
| `sizeof(parse_state_t)` | 1 B |
| Tests | 124 cases, 636 assertions, all pass |

## Work applied to `refactor/review-batch-1`

Each point landed as one atomic commit. All four pass the full test suite.

### Point 2 — `fix(base64): reject "=" outside trailing padding positions`

`include/mold/util/base64.h`. Before this fix, `base64_decode_table[61]` (the
ASCII slot for `=`) mapped to `0`, so a malformed input like `"==CD"` decoded
silently as if the first quad were `"AAAA"`. Two things now apply:

- The decode table maps `=` to the `255` sentinel like any other invalid
  character.
- `base64_decode` validates `=` placement explicitly: padding may only appear
  as a suffix of the final quad (`xx==` or `xxx=`), and the pattern `X=Y` with
  `Y != '='` is rejected.

Tests added in [test/test_util.cpp](test/test_util.cpp): `==CD`, `A=CD`,
`AA=B`, mid-quad `=` in `AA==YWJj` and `YWJ=YWJj`, `====`, `A===`, plus
positive-case round-trips for the legitimate forms.

| Metric | Δ |
|---|---|
| `__text` | __+40 B__ (cost of placement-check branches) |
| Stripped | 0 |
| `sizeof(parse_frame_t)` | 0 |

### Point 3 — `fix(base64): reject non-multiple-of-4 lengths in base64_decoded_size`

`include/mold/util/base64.h`. The previous implementation only short-circuited
on empty input, then unconditionally read `sv[size-1]` and `sv[size-2]`. For
`size == 1` the second read was out of bounds. Reject any size that is not a
positive multiple of 4 up front.

Tests added: lengths 0, 1, 2, 3, 5 all return 0 without out-of-bounds reads;
positive cases for 4, 4-with-padding, and 8-byte inputs.

| Metric | Δ vs. P2 |
|---|---|
| `__text` | __+8 B__ |
| Stripped | 0 |

### Point 20 — `refactor(parse): collapse parse_state_t to a post_item bool`

`include/mold/refl/parse_common.h` and the three parsers. The enum had only two
states (`initial`, `post_item`) and was already 1 byte. Replacing it with a
plain `bool post_item` is purely a simplification. No layout change.

| Metric | Δ vs. P3 |
|---|---|
| `__text` | __−32 B__ |
| `sizeof(parse_frame_t)` | 0 |

### Point 14 — `refactor(parse): shrink parse_frame_t from 56 B to 32 B`

`include/mold/refl/parse_common.h`, `include/mold/cbor/cbor_parse.h`,
`include/mold/msgpack/msgpack_parse.h`.

- `member_idx`, `container_size` → `uint32_t` (4 B elements is far beyond any
  realistic embedded schema; MessagePack's wire format already caps at uint32).
- `flags_offset`, `saved_flags_offset` → `uint16_t` (the flags buffer is bounded
  by total schema member count).
- `parse_stack_t::next_flags_offset` narrowed to `uint16_t`.
- `msgpack_decode_container_size` signature updated to write a `uint32_t&`.
- CBOR's `decode_size` lambda now explicitly rejects values larger than `uint32_t`
  with `array_size_mismatch` rather than silently wrapping. CBOR can encode up to
  `uint64_t` on the wire, but no realistic embedded use case needs more than 4 G
  elements; an attacker sending a giant size now fails fast.

| Metric | Baseline | After P14 | Δ |
|---|---|---|---|
| __`sizeof(parse_frame_t)`__ | __56 B__ | __32 B__ | __−24 B (−43%)__ |
| `__text` | 28332 | 28336 | +4 |
| `__eh_frame` | 13072 | 13080 | +8 |

This is the headline RAM win. For schema depth 10, the parser's stack frame
buffer drops 240 B per `*_to` call.

## Final state of `refactor/review-batch-1`

| Metric | Baseline | HEAD | Δ |
|---|---|---|---|
| `__text` | 28332 | 28336 | +4 |
| `__TEXT __const` | 3824 | 3824 | 0 |
| `__DATA_CONST __const` | 6688 | 6688 | 0 |
| `__eh_frame` | 13072 | 13080 | +8 |
| Stripped binary | 169920 | 169920 | 0 |
| __`sizeof(parse_frame_t)`__ | 56 | __32__ | __−24 (−43%)__ |
| `sizeof(reflection_t)` | 88 | 88 | 0 |
| Tests | 124 / 636 | 125 / 645 | +1 case, +9 assertions |

The +12 B in `.text + .eh_frame` is the cost of the new validation in `base64`
and the explicit overflow check in CBOR's `decode_size` — both pay-for-once
security/correctness improvements. The rest of the work is net-zero on code
size and net-positive on stack RAM.

## Sibling branches: P15 attempts

### `refactor/review-batch-1-p15-light`

One commit on top of P14. Adds two `inline` helpers in
`include/mold/refl/reflection.h`:

- `invoke_primitive_handler(handler, base, vtable, prim_ptr) -> error_t`
  collapses the post-primitive-parse handoff in all three parsers.
- `count_homogeneous_elements(handler, base) -> size_t` removes the duplicated
  count loop in CBOR and MessagePack writers.

Per-symbol effect (all `_impl` functions are `MOLD_NOINLINE`):

| Function | Before | After light | Δ |
|---|---|---|---|
| `json_parse_impl` | 1672 | 1632 | −40 |
| `cbor_parse_impl` | 1628 | 1592 | −36 |
| `msgpack_parse_impl` | 1316 | 1272 | −44 |
| `cbor_write_impl` | 508 | 488 | −20 |
| `msgpack_write_impl` | 584 | 564 | −20 |
| __sum__ | | | __−160 B__ |

Section-level effect:

| Metric | After P14 | After light | Δ |
|---|---|---|---|
| `__text` | 28336 | 28388 | __+52__ |
| `__eh_frame` | 13080 | 13232 | +152 |
| `__got` | 1072 | 1088 | +16 |
| `__stubs` | 1380 | 1404 | +24 |

The two helpers were fully inlined (no separate symbols emitted), so the
per-impl shrink is real. But the new lambda boundaries and slight codegen
shape change cost +152 B of unwind tables and a few extra GOT slots, leaving
section `.text` 52 B larger overall. Net: a clarity improvement, but a small
size loss. Held in a sibling branch rather than merged.

### `refactor/review-batch-1-p15-heavy`

Branches from p15-light. Moves the body of CBOR's and MessagePack's
`*_write_impl` / `*_write_fields_impl` into a single
`binary_write_impl<Policy>` / `binary_write_fields_impl<Policy>` template in
`include/mold/refl/write_common.h`. Each format provides a small policy struct
exposing handler/type members, sink type, header-write methods, sink vtable,
and an `emit_key` callable for CBOR's `field_t` bypass.

| Metric | Light | Heavy | Δ |
|---|---|---|---|
| `__text` | 28388 | 28380 | −8 |
| `binary_write_impl<cbor>` | 488 (`cbor_write_impl`) | 484 | −4 |
| `binary_write_impl<msgpack>` | 564 (`msgpack_write_impl`) | 560 | −4 |

Each `binary_write_impl<Policy>` instantiation is a fully separate function in
the binary. The compiler inlines policy hooks into each instance, producing
two distinct functions indistinguishable in size from two hand-written
specializations. Templating only moves the duplication from C++ source to the
linker output; it does not actually share generated code.

The parser equivalent (a `binary_parse_impl<Policy>` for CBOR + MessagePack)
was deliberately not attempted. CBOR and MessagePack diverge more in the
parsers than in the writers (different header decoding, different size
encoding, CBOR indefinite-length, CBOR non-text keys). Based on the writer
outcome — templates didn't share generated code — parsers would behave the
same way: each instantiation distinct, no real `.text` win, plus a much
messier policy surface.

Held in a sibling branch. Recommendation: __do not merge__.

## Discarded for this batch / open follow-ups

The original review listed 22 items; this batch took 6 (or 7 counting both P15
flavours). The remaining items, with current disposition:

### Held for design discussion

- __Point 1 — iterative `cbor_skip_value` / `msgpack_skip_value`__. The README
  promises "non-recursive, stack-based parsers" but both skip routines recurse
  through nested arrays/maps. Adversarial input with deep nesting + a single
  unknown key (with `allow_unexpected=true`) is a stack-overflow DoS path.
  Fix: rewrite as iterative with a depth counter. Real security item; held only
  because it touches the wire-format walkers and wants careful test coverage.
- __Point 7 — two-pass CBOR encoder__. Definite-length CBOR requires a count
  up front, so the encoder walks members for `count_non_skipped`, then again
  to emit; for arrays it iterates the whole sequence twice. Two-line cure: add
  a `size(const T&)` callback to `spec_t` (containers with O(1) size opt in;
  others fall back to walking). Cleanly extends the `spec_t` surface, which is
  why it's held — wants alignment on the API addition first.
- __Point 13 — single-handler `reflection_t`__. Three handler pointers + three
  type masks per node (`json_handler`, `cbor_handler`, `msgpack_handler`).
  Saving 16 B/node × deep schema = real `.rodata` win. Tradeoff: handlers grow
  slightly because they branch on format. Big refactor; want to validate
  expected savings on a representative workload before committing.

### Held pending user decision

- __Point 8 — bulk `write_run` on the sink ABI__. User asked to think about it.
  The cleanest fix is adding `bool (*put_run)(const uint8_t*, size_t, void*)`
  alongside `put`, with a default fallback to looping over `put`. Shaves the
  per-byte indirect call cost on `write_str` / `write_bytes` / `write_repeat`
  / base64 encode loops.

### Out of scope for this batch (review pointed at; not implemented)

- __Point 4 — JSON number parsing strictness/precision__. Several issues:
  silent `uint64_t` wrap on > 20-digit mantissas, no clamp on exponent
  accumulation, accepts `1e` (no digits after exponent), accepts `01` (leading
  zero), and `decimal / pow(10, dot)` is lossy for `0.1`-style inputs. Fix is
  a pre-computed `pow10` table + accumulator pattern. Worth doing; needs a
  thorough test corpus including RFC 8259 negative cases.
- __Point 5 — `json_skip_value` doesn't validate__. With `allow_unexpected=true`,
  malformed sub-documents pass as long as bracket depth balances. Fix is to
  reuse the proper primitive parsers for non-bracket tokens.
- __Point 6 — `\uXXXX` left literal in the result `string_view`__. Documented
  limitation; downstream consumers expecting UTF-8 see the literal escape.
  At minimum decode the BMP subset to UTF-8.
- __Point 9 — replace `vsnprintf`-based number formatting__. Biggest standalone
  `.text` win available (5–15 KB on Cortex-M with newlib). A custom `itoa` and
  a Grisu2/Errol4-lite `dtoa` would also remove the libc dependency entirely.
  Big change; worth a dedicated branch.
- __Point 10 — `%g` round-trip__. Tied to #9: `%.17g` for `double`,
  `%.9g` for `float` to guarantee `parse(emit(x)) == x`.
- __Point 11 — compile-time perfect hash for `find_member`__. O(N) per key,
  O(N²) per object. Fine for ≤16 fields; only worth it for wide structs.
- __Point 18 — `bytes_view_t` `cap == 0` "read-only" sentinel__. Subtle and not
  enforced. Cleaner: split into `bytes_view_t` (read) and `bytes_buf_t` (write).
- __Point 19 — `vector_t` is 1024 lines for a serialization library__. The lib
  only needs `push_back`/`size`/`data`/`full`. Extract a minimal
  `static_vector<T,N>` (~100 lines) for internal use; ship the full `vector_t`
  separately. Compile-time impact only — zero binary impact.
- __Point 21 — `MOLD_TRY` name shadowing risk__. Macro re-uses identifier `e`;
  inside scopes already containing an `auto e`, the second use shadows.
  Rename to `_mold_e` or wrap in `do { ... } while(0)` with a hygienic name.
- __Point 22 — cleanup tied to #7__.

### Dropped

- __Point 16 — duplicated `write_indef_*` plumbing in CBOR and MsgPack__.
  Re-investigated and confirmed wrong: MessagePack's wire format has no
  indefinite-length encoding, so `msgpack_sink_t` does not have `write_indef_*`
  and there is nothing to dedupe.

## Notes on methodology

- Build configuration: `-DCMAKE_CXX_COMPILER=g++-14` `-DCMAKE_CXX_FLAGS="-Os -DNDEBUG -fdata-sections -ffunction-sections"`.
  No explicit `--gc-sections` — that's the default linker behaviour with
  `-Wl,-dead_strip` on macOS.
- Per-symbol sizes from `nm -n` post-processed via `measure.sh` (computes
  sizes from address differences on macOS).
- Struct sizes captured with a tiny stand-alone probe TU compiled against the
  installed headers, so they reflect the `MOLD_REFLECTION_CBOR_FIELD_KEYS=true`
  build that the project uses.
- Test counts in this document follow `doctest`'s definition: `TEST_CASE`s,
  not `SUBCASE`s. The fix commits added `SUBCASE`s into existing test cases
  for P2 and a new `TEST_CASE` for P3, so the case count grew by 1 and the
  assertion count by 9.
