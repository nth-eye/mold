cmake_minimum_required(VERSION 3.20)
project(dtoa_shootout LANGUAGES CXX)

# C++23 because the constexpr xjb fork uses static-const tables inside a
# constexpr function (an extension in C++20, standard in C++23).
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Standard release flags. -O2 is the benchmark default; switch to -O3 with
# `-DDTOA_O3=ON` if you want to compare codegen at the more aggressive tier.
# xjb's ftoa.cpp throws C strings as table-build sanity checks; drop -fno-exceptions.
add_compile_options(-O2 -DNDEBUG -fno-rtti)
option(DTOA_O3 "Build with -O3 instead of -O2" OFF)
if(DTOA_O3)
    add_compile_options(-O3)
endif()

# We want scalar comparisons. The implementations that branch on SIMD macros
# (xjb's auto-detection, Dragonbox's per-architecture intrinsics) will still
# do whatever the compiler produces from generic C++ on the target. We do
# NOT pass any -march flag here; relying on the host's default.

set(DTOA_SOURCES
    third_party/dragonbox/dragonbox_to_chars.cpp
    third_party/xjb/ftoa.cpp
    third_party/xjb/ftoa_comp.cpp
    third_party/schubfach_mini/schubfach.cc
    # xjb_constexpr is header-only (xjb64_comp.h #includes the .hpp impl).
)
set(DTOA_INCLUDES
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/dragonbox
)
# Disable xjb's SIMD path so the comparison is algorithm-pure. The same
# define neutralises both ftoa.cpp and ftoa_comp.cpp.
set(DTOA_DEFS XJB_USE_SIMD=0 USE_NEON_SSE2=0)

add_executable(dtoa_bench bench.cpp ${DTOA_SOURCES})
target_include_directories(dtoa_bench PRIVATE ${DTOA_INCLUDES})
target_compile_definitions(dtoa_bench PRIVATE ${DTOA_DEFS})

add_executable(dtoa_test  test.cpp  ${DTOA_SOURCES})
target_include_directories(dtoa_test PRIVATE ${DTOA_INCLUDES})
target_compile_definitions(dtoa_test PRIVATE ${DTOA_DEFS})

# Parse-side shootout: strtod vs eisel-lemire (mold vendored fast_float) vs
# fpfmt. Needs the mold include tree for the vendored fast_float, and xjb's
# ftoa.cpp to stringify the dataset in shortest JSON form.
add_executable(parse_bench parse_bench.cpp third_party/xjb/ftoa.cpp)
target_include_directories(parse_bench PRIVATE
    ${DTOA_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
)
target_compile_definitions(parse_bench PRIVATE ${DTOA_DEFS})

# Constexpr probe: builds an executable whose static initialisers force
# compile-time evaluation of each implementation. If a header/.cpp pair is
# not constexpr-compatible, the build fails — that's the test result.
add_executable(dtoa_constexpr test_constexpr.cpp ${DTOA_SOURCES})
target_include_directories(dtoa_constexpr PRIVATE ${DTOA_INCLUDES})
target_compile_definitions(dtoa_constexpr PRIVATE ${DTOA_DEFS})

# Optional: disable compiler autovectorization to compare purely scalar codegen.
option(DTOA_NO_VECTORIZE "Disable compiler autovectorization for scalar-only comparison" OFF)
if(DTOA_NO_VECTORIZE)
    target_compile_options(dtoa_bench PRIVATE -fno-vectorize -fno-slp-vectorize)
endif()
