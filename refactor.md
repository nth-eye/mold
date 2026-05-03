# refactor.md — review batch 1

Summary of the first refactoring/security batch driven from a code review of the
mold library. Captures what was changed, what was deliberately discarded, and what
remains open. Measurements were taken with `measure.sh` against an `-Os` build
of `exec_mold` and `test_mold` on macOS arm64 / GCC 14.3.0, with
`-fdata-sections -ffunction-sections`.

See "Other branches" further down for the full branch table.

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

## Status of all 22 review items

The original review listed 22 items. After the explicit batch (P2/3/14/20),
the Codex pass, and the Frame 3 merge, the breakdown is:

### Closed

| # | Item | Where it landed |
|---|---|---|
| 1 | Iterative `*_skip_value` (DoS via recursion) | Codex pass (`27fb83e`) |
| 2 | `base64_decode` accepts `=` outside padding | Batch P2 (`611f1bd`) |
| 3 | `base64_decoded_size` OOB read on size 1 | Batch P3 (`b086ff9`) |
| 4 | JSON number parsing strictness/precision | Codex pass (`27fb83e`) |
| 5 | `json_skip_value` doesn't validate | Codex pass (`27fb83e`) |
| 13 | Single-handler `reflection_t` (descriptor extraction) | Frame 3 merge (`bd5734d`) |
| 14 | Shrink `parse_frame_t` 56 B → 32 B | Batch P14 (`4f652f0`) |
| 16 | MsgPack indefinite-length plumbing | Dropped — investigation showed there was nothing to dedupe |
| 18 | Split borrowed bytes from writable byte buffers | Local follow-up (uncommitted) |
| 20 | Collapse `parse_state_t` to `bool post_item` | Batch P20 (`475d841`) |
| 21 | `MOLD_TRY` identifier shadowing | Codex pass (`27fb83e`) |

Frame 2 (unify `*_primitive_t` + kill `io_value_t` vtable, `4e2409a`) was a
new structural item that fell out of the int/uint discussion — not on the
original list, but it's the single biggest binary win achieved (−2412 B).

### Held — pending user decision

- __Point 8 — bulk `write_run` on the sink ABI__. The cleanest fix is adding
  `bool (*put_run)(const uint8_t*, size_t, void*)` alongside `put`, with a
  default fallback to looping over `put`. Shaves the per-byte indirect call
  cost on `write_str` / `write_bytes` / `write_repeat` / base64 encode loops.

### Open — not yet attempted

| # | Item | Estimated payoff | Effort |
|---|---|---|---|
| 6 | `\uXXXX` left literal in result `string_view` (downstream expects UTF-8) | Correctness; tiny binary | Small (BMP subset is ~30 lines) |
| 7 | Two-pass CBOR encoder; add `size(const T&)` to `spec_t` | ~30–100 B `.text`; better runtime for known-size containers | Small (extends `spec_t` API) |
| 9 | Replace `vsnprintf`-based number formatting with `itoa` + Grisu2/Errol4-lite `dtoa` | __5–15 KB `.text`__ on Cortex-M with newlib; drops libc printf dependency | Large (correct `dtoa` is genuinely hard) |
| 10 | `%g` round-trip (`%.17g` / `%.9g`) | Trivial in isolation; subsumed if #9 lands | Trivial |
| 11 | Compile-time perfect hash for `find_member` | Only relevant for >16-field structs | Medium |
| 19 | `vector_t` STL-grade size — extract minimal `static_vector<T,N>` for internal use | Compile-time only; zero binary impact | Medium |
| 22 | Cleanup tied to #7 | N/A standalone |  |

__Highest-value remaining:__ #9 — the only remaining item that recovers more
binary than every refactor in this batch combined. Worth a dedicated branch.

## Post-merge polish

After Frame 3 was merged, four small commits landed that don't touch
behaviour but tighten the result. None affects measurements meaningfully.

| Commit | Subject | Impact |
|---|---|---|
| `9c87271` | Swap `kind_t::uinteger` and `kind_t::integer` order | Zero binary; matches CBOR mt=0 / MsgPack positive-fixint wire ordering |
| `597f1ec` | Rename `negative_integer()` → `is_negative()`, `unsigned_integer()` → `is_unsigned()`, `null()` → `is_null()`; tighten layout | Zero binary; symmetry with `is(kind_t)` |
| `9933b2b` | Normalise `main.cpp` demo formatting; collapse `number()` ternary | Zero binary; fixes asymmetric headers and the suspect `double(bool)` ternary |
| `f55b500` | Collapse `msgpack_demo_t` into `outer_t` + `make_instance()` | −44 lines in `main.cpp`; MsgPack demo now exercises the full struct |
| `222e7ed` | Idea 3a — unify CBOR/MsgPack pretty-printers via shared helpers in `pretty_common.h` (function-pointer recurse callback) | −236 B binary; −37 source lines |
| `cce2313` | Idea 3c.b — extend `field_t<>` keys to MessagePack; unify `MOLD_REFLECTION_FIELD_KEYS` flag | +1072 B binary __with flag on__; zero off; MsgPack `outer_t` wire shrinks 968 → 913 B per emit |
| `5f79b86` | 3c.b follow-up: 10 MsgPack `field_t` test cases mirroring `test_cbor.cpp` | +10 cases / +46 assertions; tests now 148 / 709 |
| `0a38644` | `refactor(field)`: consolidate field-keys infrastructure across formats | Source-only; zero behavioural change |
| `184e1d0` | `feat(refl)`: JSON `field_t<>` keys + diagnostic-flag consolidation (this commit) | JSON wire keys for `field_t<>` are now stringified `Key`; reflection grew `m.json_key` / `m.diag_name` / `m.type_name`; consolidated `SIZE_ENABLED` + `TYPE_NAME_ENABLED` + `DIAG_NAME_ENABLED` into single `MOLD_REFLECTION_DIAGNOSTIC_ENABLED`; latent `TYPE_NAME=true` build bug fixed; tests 147 / 703 |

### Point 18 — split borrowed byte views from writable byte buffers

Local follow-up, not committed yet. The old `bytes_view_t` mixed two
different states in one 24 B object:

- borrowed read-only bytes / zero-copy CBOR+MessagePack input (`cap == 0`);
- caller-owned writable decode target (`ptr`, `len`, `cap`).

That sentinel is gone. The new shape is:

- `bytes_view_t = std::span<const uint8_t>` — convenience alias for borrowed
  read-only bytes. JSON emit works; JSON read returns `handler_failure` because
  base64 decoding needs storage. CBOR/MessagePack read is zero-copy.
- `bytes_buffer_t` — explicit `uint8_t* ptr`, `size_t len`, `size_t cap`.
  JSON reads decode base64 into caller storage; CBOR/MessagePack reads copy
  bytes into caller storage. Emits use the first `len` bytes.
- `bytes_t<N>` unchanged — fixed inline owning byte buffer.

Measurements against the immediately previous local state:

| Metric | Before | After | Δ |
|---|---:|---:|---:|
| `sizeof(bytes_view_t)` | 24 | __16__ | __−8 B__ |
| `sizeof(bytes_buffer_t)` | N/A | 24 | same footprint as old writable `bytes_view_t` |
| `sizeof(bytes_t<128>)` | 132 | 132 | 0 |
| `sizeof(reflection_t)` | 80 | 80 | 0 |
| `sizeof(parse_frame_t)` | 32 | 32 | 0 |
| `exec_mold __text` | 30744 | 30744 | 0 |
| `exec_mold __DATA` | 8 | 8 | 0 |

`test_mold` grows because it now instantiates both APIs and one extra test
case: `__text` +2052 B versus the pre-split measurement; static RAM unchanged
(`__DATA` total still 2042 B). This is test-only signal for the current demo
workload; `exec_mold` does not instantiate these byte helper paths.

## Ideas surfaced during the work

Things that came up during the refactor that weren't on the original review
list.

- __`cbor_pretty_impl` and `msgpack_pretty_impl` are structural near-twins.__
  __Closed__ in `222e7ed` (commit listed above). New `pretty_common.h` carries
  the shared helpers; per-impl files keep only the format-specific dispatch.

- __`field_t<K, T>` semantic asymmetry across formats.__ Originally posed as
  two options: (a) document more loudly, (b) provide uniform keys across
  formats. Resolution split:
  - __MessagePack__ (b)-ish path landed in `cce2313`. With
    `MOLD_REFLECTION_FIELD_KEYS=true`, MsgPack now emits/matches the
    compile-time `Key` directly, mirroring CBOR's existing behaviour. The
    flag was unified across both binary formats (no per-format split — there
    was no realistic use case for asymmetric per-format choice).
  - __JSON__ resolved in `184e1d0`. JSON now emits the stringified `Key`
    (`{"1": ..., "4": ...}`) when `MOLD_REFLECTION_FIELD_KEYS=true`,
    using a new `json_name_encoder` (compile-time itoa for integers,
    char-array passthrough, enum recursion). Floating-point and
    structural-array keys are intended to be unreachable from JSON, but the
    current implementation silently leaves `m.json_key` empty and therefore
    serializes those fields as `""`. That is a real follow-up bug, not just a
    documentation issue. Reflection layout grew to carry both wire-form key
    chars (`m.json_key`) and the C++ identifier (`m.diag_name`) when both are
    needed; honest cost is +16 B per reflection node when
    `DIAGNOSTIC_ENABLED=true` is also set.

- __Branch hygiene at merge time.__ Once `refactor/review-batch-1` lands on
  master, the five sibling branches (`p15-light`, `p15-heavy`, `frame-1`,
  `frame-2`, `frame-3`) become git archaeology. Easy cleanup at merge time
  — just delete them.

- __Single-workload measurements.__ Every `__text` number in this document
  comes from `exec_mold`, which exercises one schema. Reproducible but a
  single point. A "wide schema" + "narrow schema" pair would give a fuller
  picture of how mold scales with schema complexity. Probably not necessary
  right now — but worth knowing the limitation.

- __Stripped binary size unchanged across all commits.__ Every measurement
  shows the stripped binary at exactly 169920 B. The exec_mold target is
  small enough that strip-driven changes fall inside the alignment cell.
  `__text` is the more sensitive metric for this codebase.

## Codex pass — hardening, strictness, error propagation

A Codex run landed several review items in a single follow-up commit on this
branch. They share enough plumbing (`*_primitive_t`, `io_value_t`, `io_sink_t`,
every `spec_t<T>`) that splitting was not worth the churn.

### What landed

- __Iterative `*_skip_value` (review point 1)__. `cbor_skip_value`,
  `msgpack_skip_value`, and `json_skip_value` rewritten as bounded-depth
  iterative state machines (cap 64). Closes the recursion-via-skip stack-overflow
  DoS path the README implicitly disclaimed. `json_skip_value` also gained
  proper comma/colon/key validation in skipped regions instead of bracket-
  counting only — fixes the related "skip accepts malformed" issue (point 5).
- __JSON parser strictness (point 4)__. `json_parse_number` overflow-checks
  the integer accumulator, rejects leading zeros, and requires at least one
  digit after `.` and `e`/`E`. Mantissas larger than `INT64_MAX` promote to
  `uint64_t`. `json_parse_string` rejects raw control characters (< 0x20).
- __CBOR parser strictness__. `cbor_parse_primitive` rejects `_indef` AI on
  the `uint`/`nint` major types. Unknown simple values now return
  `invalid_simple` instead of silently decoding as null.
- __Sink errors propagate__. `io_sink_t::write_*` returns `error_t`. Every
  `spec_t<T>::emit` and per-format `*_emit` returns `error_t`. `*_write_impl`
  checks the handler's return through a new `spec_invoke_emit` helper.
  Sink-full ("buffer too small") now surfaces as `unexpected_eof` instead of
  being silently dropped.
- __Signed/unsigned integer split in `*_primitive_t`__. Adds
  `negative_integer()` / `unsigned_integer()` accessors plus a runtime
  `unsigned_integer_` flag; two new entries in `io_value_t::vtable_t` expose
  the predicates. `spec_t<is_integer T>::read` refuses negative values for
  unsigned targets and `> INT64_MAX` unsigned values for signed targets.
  Closes a silent-misinterpretation hole on CBOR `mt=0` values in the
  `2^63..2^64-1` range.
- __`MOLD_TRY` hygiene (point 21)__. Wrapped in `do { ... } while(0)` and
  renamed the introduced variable to `_mold_err`.

### Measurements (Codex pass vs. P14 baseline)

| Metric | After P14 | After Codex pass | Δ |
|---|---|---|---|
| `__text` | 28336 | 30648 | __+2312 B__ |
| `__TEXT __const` | 3824 | 3824 | 0 |
| `__DATA_CONST __const` | 6688 | __6736__ | __+48 B__ |
| `__eh_frame` | 13080 | 13920 | +840 |
| Stripped binary | 169920 | (rebuilt; same alignment cell) | ~0 |
| `sizeof(parse_frame_t)` | 32 | 32 | 0 |
| `sizeof(reflection_t)` | 88 | 88 | 0 |
| Tests | 125 / 645 | __138 / 663__ | +13 cases |

The +48 B in `.rodata` is the two extra `io_value_t::vtable_t` entries
(`negative_integer`, `unsigned_integer`) × 3 vtables × 8 B. The +2.3 KB in
`.text` is the cost of the iterative skip routines (~700 B), the tightened
JSON number parser (~400 B), the error-propagation plumbing across every
emit path (~800 B), and assorted strictness branches. All paid once.

### Open follow-up: int/uint type-system cleanup

The runtime `unsigned_integer_` flag is functional but architecturally
backwards: the sign-track is a property the parser already knows at the
type level. Three options were surveyed; see "Frame plan" below for the
chosen direction.

## Frame plan — primitive-type-system simplification

Following the Codex pass, the int/uint flag plus the broader question
"is the per-format primitive layer doing too much?" suggested a deeper
look at the type-system shape. Five frames were considered:

- __Frame 1 — type descriptors__. Extract per-type metadata (3 handlers,
  3 type masks, `skip_null`) from `reflection_t` into a static
  `type_descriptor_t` referenced by pointer. Each unique C++ type yields
  one descriptor in `.rodata`; reflection nodes carry an 8-byte pointer
  instead of ~28 B of inline type info. With `skip_null` moved into the
  descriptor (it is purely a per-type property), the alignment slot
  collapses cleanly: `reflection_t` shrinks from 88 B to 64 B
  (with `MOLD_REFLECTION_CBOR_FIELD_KEYS=true`).
- __Frame 2 — unified `primitive_t` and kill `io_value_t`__. Replace the
  three near-identical `json_primitive_t` / `cbor_primitive_t` /
  `msgpack_primitive_t` with one `primitive_t` carrying a `format_t` tag.
  Drop `io_value_t` entirely — handlers take `primitive_t&` directly.
  Generic types (`int`, `bool`, `string_view`, ...) collapse from three
  near-duplicate `*_read` callbacks to one. Format-specific types (uuid,
  bytes_view) keep per-format dispatch via `v.fmt`.
- __Frame 3 — Frame 1 + Frame 2__. Combined, the descriptor holds one
  handler (because the unified primitive_t means one handler per type
  covers all formats) plus per-format type masks. Net: `reflection_t`
  even smaller, descriptors smaller, vtable layer gone.
- __Frame 4 — eliminate the type field entirely__. Derive object/array/
  primitive from `(handler, members)`. Loses precision in error reporting.
  Rejected as worse than Frame 1.
- __Frame 5 — fully template-based, no reflection tree__. Tried in an
  earlier version of the library; the binary-size and compile-time costs
  were unacceptable. Rejected by user history.

Frames 1, 2, 3 are being explored on sibling branches — see "Other
branches" below.

## Other branches

All work is local; nothing is pushed.

| Branch | Contents | Disposition |
|---|---|---|
| `refactor/review-batch-1` | Points 2, 3, 20, 14 + Codex pass + Frames 1+2 (Frame 3 contents) + `refactor.md`. | Merge candidate. |
| `refactor/review-batch-1-p15-light` | Light P15 helper-extraction (over P14, pre-Codex). | Held. Per-impl shrinks but section `.text` grows; net loss. |
| `refactor/review-batch-1-p15-heavy` | Templated `binary_write_impl` (over light, pre-Codex). | Held. Templates do not actually share generated code. |
| `refactor/review-batch-1-frame-1` | Frame 1 prototype (descriptors only, over Codex pass). | Superseded by Frame 3 merge into batch. Kept for archaeology. |
| `refactor/review-batch-1-frame-2` | Frame 2 prototype (unified primitive, over Codex pass). | Superseded by Frame 3 merge into batch. Kept for archaeology. |
| `refactor/review-batch-1-frame-3` | Frame 3 prototype (Frames 1+2 combined, over Codex pass). | __Merged__ into `refactor/review-batch-1` as two commits (`4e2409a` Frame 2, `bd5734d` Frame 1 layered). |

## Frame measurements

All frames build cleanly and pass the full test suite (138 cases, 663
assertions). Numbers below are taken with `measure.sh` against the
Codex pass as baseline (commit `27fb83e`).

### Section sizes

| Metric | Codex base | Frame 1 | Frame 2 | Frame 3 |
|---|---:|---:|---:|---:|
| `__text` | 30648 | 30856 (+208) | __29948 (−700)__ | 30156 (−492) |
| `__TEXT __const` (rodata) | 3824 | 4080 (+256) | 3840 (+16) | 4096 (+272) |
| `__DATA_CONST __const` | 6736 | 6200 (−536) | 6544 (−192) | __6008 (−728)__ |
| `__eh_frame` | 13920 | 14000 (+80) | __12712 (−1208)__ | 12792 (−1128) |
| `__stubs` | 1548 | 1572 (+24) | 1500 (−48) | 1524 (−24) |
| `__got` | 1184 | 1200 (+16) | 1128 (−56) | 1144 (−40) |
| __Sum of `.text` + read-only data__ | __58084__ | __57908 (−176)__ | __55672 (−2412)__ | __55720 (−2364)__ |

### RAM (struct sizes)

| Type | Codex base | Frame 1 | Frame 2 | Frame 3 |
|---|---:|---:|---:|---:|
| `sizeof(reflection_t)` | 88 | __64 (−24)__ | 88 | __64 (−24)__ |
| `sizeof(parse_frame_t)` | 32 | 32 | 32 | 32 |

### Tests

| Frame | Cases | Assertions | Status |
|---|---:|---:|:---:|
| Codex base | 138 | 663 | PASS |
| Frame 1 | 138 | 663 | PASS |
| Frame 2 | 138 | 663 | PASS |
| Frame 3 | 138 | 663 | PASS |

### Reading the numbers

__Frame 1 (descriptors only):__ Saves __−24 B per `reflection_t` node__ in
RAM/`.rodata` (88 → 64). Section-level the picture is mixed: `.rodata` shifts
between segments because reflection nodes lose their function-pointer
relocations and migrate from `__DATA_CONST __const` to `__TEXT __const`.
Net read-only-data shrinks by ~280 B and `.text` grows by ~208 B (one
extra indirection per access). __Net binary: −176 B.__ The headline
RAM win is real and the extra `.text` cost stays in proportion to schema
complexity.

__Frame 2 (unified primitive + kill `io_value_t`):__ The biggest single
binary win: __−700 B `.text`__, __−1.2 KB `.eh_frame`__, modest moves
elsewhere. `sizeof(reflection_t)` is unchanged because Frame 2 doesn't
touch reflection nodes — only the parse-time `*_primitive_t` types and
the spec/handler dispatch layer. The `.eh_frame` drop is the single
largest signal: with three vtables collapsed to zero and per-format
`*_value_vtable` lambdas eliminated, the unwind tables shed a lot of
synthetic functions. __Net binary: −2412 B.__

__Frame 3 (1 + 2 combined):__ Stacks both wins. `.text` is between the
two (−492 B from baseline) — Frame 1's per-access indirection cost is
still paid, but Frame 2's net `.text` removal of ~700 B mostly absorbs
it. `__DATA_CONST __const` records the largest single-segment drop
(−728 B), since both Frame 1's descriptor sharing and Frame 2's vtable
removal hit the same constant region. __sizeof(reflection_t)__ retains
Frame 1's __−24 B per node__. __Net binary: −2364 B.__

### Trade-off summary

| Frame | Δ binary | Δ `sizeof(reflection_t)` | Δ source-line-count | Risk |
|---|---:|---:|---:|---|
| 1 | −176 B | __−24 B (−27%)__ | +50 lines (descriptor declaration + indirections) | Low — purely additive |
| 2 | __−2412 B__ | 0 | __−180 lines__ (3 vtables + 3 primitive types) | Medium — ABI change for `spec_t<T>::*_read` signature |
| 3 | −2364 B | __−24 B (−27%)__ | __−130 lines__ net | Medium |

### Decision (merged)

Frame 3 (Frames 1 + 2 combined) was merged into
`refactor/review-batch-1` as two commits replaying the conceptual
narrative:

- `4e2409a` — Frame 2: unify `*_primitive_t`, kill `io_value_t` vtable.
- `bd5734d` — Frame 1 layered: extract `type_descriptor_t`.

Final state on `refactor/review-batch-1`:

| Metric | Codex base | After merge | Δ |
|---|---:|---:|---:|
| `__text` | 30648 | 30156 | __−492 B__ |
| `__TEXT __const` | 3824 | 4096 | +272 |
| `__DATA_CONST __const` | 6736 | 6008 | __−728 B__ |
| `__eh_frame` | 13920 | 12792 | __−1128 B__ |
| Sum of `.text` + read-only data | 58084 | 55720 | __−2364 B__ |
| `sizeof(reflection_t)` | 88 | __64__ | __−24 B (−27%)__ |
| `sizeof(parse_frame_t)` | 32 | 32 | 0 |
| Tests | 138 / 663 | 138 / 663 | 0 |

The merged change resolves the structural debt the Codex pass
deliberately deferred (the runtime `unsigned_integer_` flag), reclaims
the bulk of the binary win Frame 2 was responsible for, and lands the
per-node RAM saving Frame 1 carried — all in one self-consistent merge
without disturbing any test.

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
