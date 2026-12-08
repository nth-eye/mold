// Each binary forces exactly one of mold's conversion entry points to be
// emitted under a unique extern symbol. Build, then `size <bin>` to compare.

#include <span>
#include <string_view>
#include "mold/conv/integer.h"
#include "mold/conv/floating.h"

using namespace mold;

#if defined(PROBE_to_chars_safe)
extern "C" int probe(char* buf, size_t cap, long long value, unsigned base)
{
    std::span<char> dst{buf, cap};
    auto err = to_chars(dst, value, base);
    return int(err);
}
#elif defined(PROBE_to_chars_unsafe)
extern "C" char* probe(char* buf, long long value, unsigned base)
{
    return to_chars_unsafe(buf, value, base);
}
#elif defined(PROBE_to_integer_safe)
extern "C" int probe(long long* out, const char* p, size_t n, unsigned base)
{
    std::string_view src{p, n};
    long long v = 0;
    auto err = to_integer(v, src, base);
    *out = v;
    return int(err);
}
#elif defined(PROBE_int_max_chars)
extern "C" size_t probe(unsigned base)
{
    return int_max_chars<long long>(base);
}
#elif defined(PROBE_to_chars_double_safe)
extern "C" int probe(char* buf, size_t cap, double value)
{
    std::span<char> dst{buf, cap};
    auto err = to_chars(dst, value);
    return int(err);
}
#elif defined(PROBE_to_chars_double_unsafe)
extern "C" char* probe(char* buf, double value)
{
    return to_chars_unsafe(buf, value);
}
#elif defined(PROBE_to_chars_float_safe)
extern "C" int probe(char* buf, size_t cap, float value)
{
    std::span<char> dst{buf, cap};
    auto err = to_chars(dst, value);
    return int(err);
}
#elif defined(PROBE_to_floating_double)
extern "C" int probe(double* out, const char* p, size_t n)
{
    std::string_view src{p, n};
    double v = 0;
    auto err = to_floating(v, src);
    *out = v;
    return int(err);
}
#elif defined(PROBE_to_floating_float)
extern "C" int probe(float* out, const char* p, size_t n)
{
    std::string_view src{p, n};
    float v = 0;
    auto err = to_floating(v, src);
    *out = v;
    return int(err);
}
#else
#error "Define one of PROBE_*"
#endif

int main() { return 0; }
