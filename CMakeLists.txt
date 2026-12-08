cmake_minimum_required(VERSION 3.20.0 FATAL_ERROR)
project(mold VERSION 0.1.0 LANGUAGES CXX)

set(MOLD_FLOAT_CONVERSION_BACKEND "xjb+eisel" CACHE STRING
    "Floating-point conversion backend used by mold::to_chars/to_floating for double (fpfmt-fast, fpfmt-compact, xjb+eisel)")
set_property(CACHE MOLD_FLOAT_CONVERSION_BACKEND PROPERTY STRINGS
    "fpfmt-fast" "fpfmt-compact" "xjb+eisel")

if(MOLD_FLOAT_CONVERSION_BACKEND STREQUAL "fpfmt-fast")
    set(MOLD_FLOAT_CONVERSION_BACKEND_ID 1)
elseif(MOLD_FLOAT_CONVERSION_BACKEND STREQUAL "fpfmt-compact")
    set(MOLD_FLOAT_CONVERSION_BACKEND_ID 2)
elseif(MOLD_FLOAT_CONVERSION_BACKEND STREQUAL "xjb+eisel")
    set(MOLD_FLOAT_CONVERSION_BACKEND_ID 3)
else()
    message(FATAL_ERROR
        "Invalid MOLD_FLOAT_CONVERSION_BACKEND '${MOLD_FLOAT_CONVERSION_BACKEND}'; "
        "accepted values are: fpfmt-fast, fpfmt-compact, xjb+eisel")
endif()

add_library(mold INTERFACE)
target_include_directories(mold INTERFACE include)
target_compile_features(mold INTERFACE cxx_std_20)
target_compile_definitions(mold INTERFACE MOLD_FLOAT_CONVERSION_BACKEND=${MOLD_FLOAT_CONVERSION_BACKEND_ID})
target_compile_options(mold INTERFACE 
    "-Wall" 
    "-Wextra" 
    "-Wpedantic"
    # "-fdata-sections"
    # "-ffunction-sections"
    # "-fvisibility=hidden"
)

if(CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
    add_executable(exec_mold main.cpp)
    target_link_libraries(exec_mold PRIVATE mold)
    target_compile_features(exec_mold PRIVATE cxx_std_20)
    target_compile_definitions(exec_mold PRIVATE MOLD_REFLECTION_FIELD_KEYS=true)
    target_compile_options(exec_mold PRIVATE
        "-Wall"
        "-Wextra"
        "-Wpedantic"
    )

    add_executable(test_mold
        test/test_main.cpp
        test/test_json.cpp
        test/test_cbor.cpp
        test/test_msgpack.cpp
        test/test_postcard.cpp
        test/test_types.cpp
        test/test_util.cpp
        test/test_vector.cpp
        test/test_conv_integer.cpp
        test/test_conv_floating.cpp
    )
    target_include_directories(test_mold PRIVATE test)
    target_link_libraries(test_mold PRIVATE mold)
    target_compile_features(test_mold PRIVATE cxx_std_20)
    target_compile_definitions(test_mold PRIVATE MOLD_REFLECTION_FIELD_KEYS=true)
    target_compile_options(test_mold PRIVATE
        "-Wall"
        "-Wextra"
        "-Wpedantic"
    )
endif()