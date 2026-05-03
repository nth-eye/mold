// Verify which dtoa implementations work in a constant-evaluated context.
//
// Strategy: try to construct a `constexpr std::array<char, N>` whose
// contents come from each implementation. If the compiler accepts the
// `constexpr` qualifier, the implementation is compile-time-evaluable.
// If it rejects (with "non-constexpr function called"), it isn't.

#include <array>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "dragonbox/dragonbox_to_chars.h"
#include "third_party/schubfach_mini/schubfach.h"
#include "third_party/xjb_constexpr/xjb64_comp.h"

extern "C++" char* xjb_ftoa(double v, char* buf);
namespace xjb_comp { char* xjb64_comp(double v, char* buf); }

// ---------------------------------------------------------------------------
// Wrappers that the compiler will try to evaluate at compile time.
// Each returns a fixed-size array containing the encoded value plus length
// in [0]; the rest is padded.
// ---------------------------------------------------------------------------

template<auto encode_fn>
constexpr auto try_encode(double v) noexcept
{
    std::array<char, 32> out{};
    char tmp[32]{};
    char* end = encode_fn(v, tmp);
    size_t n = size_t(end - tmp);
    out[0] = char(n);
    for (size_t i = 0; i < n && i + 1 < out.size(); ++i) {
        out[i + 1] = tmp[i];
    }
    return out;
}

constexpr auto try_dragonbox_full(double v) noexcept
{
    std::array<char, 32> out{};
    char tmp[32]{};
    char* end = jkj::dragonbox::to_chars_n(v, tmp, jkj::dragonbox::policy::cache::full);
    size_t n = size_t(end - tmp);
    out[0] = char(n);
    for (size_t i = 0; i < n && i + 1 < out.size(); ++i) {
        out[i + 1] = tmp[i];
    }
    return out;
}

constexpr auto try_dragonbox_compact(double v) noexcept
{
    std::array<char, 32> out{};
    char tmp[32]{};
    char* end = jkj::dragonbox::to_chars_n(v, tmp, jkj::dragonbox::policy::cache::compact);
    size_t n = size_t(end - tmp);
    out[0] = char(n);
    for (size_t i = 0; i < n && i + 1 < out.size(); ++i) {
        out[i + 1] = tmp[i];
    }
    return out;
}

constexpr auto try_schubfach(double v) noexcept
{
    std::array<char, 32> out{};
    char tmp[32]{};
    schubfach::dtoa(v, tmp);
    // strlen-equivalent at compile time
    size_t n = 0;
    while (n < sizeof(tmp) && tmp[n]) ++n;
    out[0] = char(n);
    for (size_t i = 0; i < n && i + 1 < out.size(); ++i) {
        out[i + 1] = tmp[i];
    }
    return out;
}

// ---------------------------------------------------------------------------
// Force constant evaluation. Each `static constexpr` triggers compile-time
// execution; if the function isn't actually constexpr-compatible, the
// compiler will reject with "non-constexpr function called".
//
// Comment out the lines you want to disable while diagnosing.
// ---------------------------------------------------------------------------

#define TRY_DRAGONBOX_FULL    1
#define TRY_DRAGONBOX_COMPACT 1
#define TRY_SCHUBFACH         0  // header doesn't declare dtoa as constexpr
#define TRY_XJB_FULL          0  // Has inline asm + throw + memcpy — definitely no
#define TRY_XJB_COMPRESSED    0  // Has inline asm + heavy memcpy — definitely no
#define TRY_XJB_CONSTEXPR     1  // Local fork of xjb-compressed, patched for constexpr

constexpr auto try_xjb_constexpr(double v) noexcept
{
    std::array<char, 32> out{};
    char tmp[32]{};
    char* end = xjb_cx_comp::xjb64_comp(v, tmp);
    size_t n = size_t(end - tmp);
    out[0] = char(n);
    for (size_t i = 0; i < n && i + 1 < out.size(); ++i) {
        out[i + 1] = tmp[i];
    }
    return out;
}

constexpr auto try_xjb_constexpr_f(float v) noexcept
{
    std::array<char, 32> out{};
    char tmp[32]{};
    char* end = xjb_cx_comp::xjb32_comp(v, tmp);
    size_t n = size_t(end - tmp);
    out[0] = char(n);
    for (size_t i = 0; i < n && i + 1 < out.size(); ++i) {
        out[i + 1] = tmp[i];
    }
    return out;
}

#if TRY_DRAGONBOX_FULL
static constexpr auto k_dragonbox_full = try_dragonbox_full(3.14);
#endif
#if TRY_DRAGONBOX_COMPACT
static constexpr auto k_dragonbox_compact = try_dragonbox_compact(3.14);
#endif
#if TRY_SCHUBFACH
static constexpr auto k_schubfach = try_schubfach(3.14);
#endif
#if TRY_XJB_CONSTEXPR
static constexpr auto k_xjb_constexpr = try_xjb_constexpr(3.14);
static constexpr auto k_xjb_constexpr_f = try_xjb_constexpr_f(3.14f);
#endif

int main()
{
#if TRY_DRAGONBOX_FULL
    std::printf("dragonbox-full    constexpr OK -> \"%.*s\"\n",
                int(k_dragonbox_full[0]), k_dragonbox_full.data() + 1);
#endif
#if TRY_DRAGONBOX_COMPACT
    std::printf("dragonbox-compact constexpr OK -> \"%.*s\"\n",
                int(k_dragonbox_compact[0]), k_dragonbox_compact.data() + 1);
#endif
#if TRY_SCHUBFACH
    std::printf("schubfach-mini    constexpr OK -> \"%.*s\"\n",
                int(k_schubfach[0]), k_schubfach.data() + 1);
#endif
#if TRY_XJB_CONSTEXPR
    std::printf("xjb-constexpr     (double)  constexpr OK -> \"%.*s\"\n",
                int(k_xjb_constexpr[0]), k_xjb_constexpr.data() + 1);
    std::printf("xjb-constexpr     (float)   constexpr OK -> \"%.*s\"\n",
                int(k_xjb_constexpr_f[0]), k_xjb_constexpr_f.data() + 1);
#endif
    std::printf("xjb-full         not attempted: requires removing inline asm + throw + memcpy\n");
    std::printf("xjb-compressed   not attempted: requires removing inline asm + memcpy\n");
    return 0;
}
