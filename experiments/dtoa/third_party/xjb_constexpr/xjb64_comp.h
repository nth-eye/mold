// Constexpr-friendly fork of xjb_comp from
// https://github.com/xjb714/xjb (Apache-2.0). Patches preserve correctness
// and runtime semantics; under `if (!std::is_constant_evaluated())` the
// original `memcpy` / inline-asm paths are still taken at runtime.
//
// Public API in `namespace xjb_cx_comp`:
//   constexpr char* xjb64_comp(double v, char* buf);  // buf >= 33 bytes
//   constexpr char* xjb32_comp(float  v, char* buf);  // buf >= 17 bytes
// Both return a pointer to the null terminator (one past the last char).

#ifndef XJB_CX_COMP_H
#define XJB_CX_COMP_H

#include "xjb64_comp_impl.hpp"

#endif
