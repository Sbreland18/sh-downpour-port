# Phase 8 (CLAUDE.md, 11A): the game as ordinary C++. DownpourNative must not depend on the recompiled code, the
# kernel shims or the guest memory; only the parity test links both sides.
add_library(DownpourNative STATIC
    core/array_growth.cpp
    core/scalar_math.cpp
    core/text.cpp
    core/vector_math.cpp
    package/package.cpp
    script/script_code.cpp
    "${PROJECT_SOURCE_DIR}/runtime/kernel/lzx_decoder.cpp" # host code without guest dependencies
)
target_include_directories(DownpourNative PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/core" "${CMAKE_CURRENT_SOURCE_DIR}/package"
                                                 "${CMAKE_CURRENT_SOURCE_DIR}/script")
# The decoder's header alone, not the folder with the kernel shims.
configure_file("${PROJECT_SOURCE_DIR}/runtime/kernel/lzx_decoder.h" "${CMAKE_CURRENT_BINARY_DIR}/include/lzx_decoder.h" COPYONLY)
target_include_directories(DownpourNative PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/include")
# Results must not depend on the compiler joining a multiplication and an addition.
if(MSVC) # clang-cl
    target_compile_options(DownpourNative PRIVATE /W4 /clang:-ffp-contract=off)
else()
    target_compile_options(DownpourNative PRIVATE -Wall -Wextra -ffp-contract=off)
endif()

# Checks that need no game data.
add_executable(NativeCoreTest core/core_test.cpp)
target_link_libraries(NativeCoreTest PRIVATE DownpourNative)
add_test(NAME native_core COMMAND NativeCoreTest)
add_executable(NativePackageTest package/package_test.cpp)
target_link_libraries(NativePackageTest PRIVATE DownpourNative)
add_test(NAME native_package COMMAND NativePackageTest)

# Lists packages; tools/check_packages.py compares it with tools/upk.py.
add_executable(NativePackageList package/package_list.cpp)
target_link_libraries(NativePackageList PRIVATE DownpourNative)

# The original functions against the native ones, on the same inputs.
if(NOT DOWNPOUR_HOST_ONLY AND TARGET DownpourRecompLib)
    add_executable(NativeParityTest parity/parity_test.cpp)
    target_link_libraries(NativeParityTest PRIVATE DownpourNative DownpourKernel)
    add_test(NAME native_parity COMMAND NativeParityTest "${DOWNPOUR_SOURCE_ROOT}/downpour/default_unpacked.xex")
    set_tests_properties(native_parity PROPERTIES SKIP_RETURN_CODE 77)
endif()
