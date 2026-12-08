cmake_minimum_required(VERSION 3.20)
project(conv_size LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Os -DNDEBUG -fno-rtti -fno-exceptions)

# 5 binaries, each forces one of the conversion functions to be emitted
# under a unique extern symbol so we can `size` it.
foreach(N to_chars_safe to_chars_unsafe to_integer_safe int_max_chars
          to_chars_double_safe to_chars_double_unsafe to_chars_float_safe
          to_floating_double to_floating_float)
    add_executable(${N} probe.cpp)
    target_compile_definitions(${N} PRIVATE PROBE_${N}=1)
    target_include_directories(${N} PRIVATE ${CMAKE_SOURCE_DIR}/../../include)
endforeach()
