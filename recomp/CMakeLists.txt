# Recompiled game code: one static library per title (<Name>RecompLib), built from XenonRecomp's
# output in recomp/<game>/generated/ (git-ignored: translated game code; never edit it by hand,
# CLAUDE.md §2). Produce it locally with `tools/recomp.ps1 -Game <game>` before configuring.
# A title that is disabled (DOWNPOUR_BUILD_<GAME>=OFF) or has nothing generated is skipped, so players
# who own one or two of the discs build only those. Flags follow UnleashedRecompLib.

function(downpour_add_recomp game name)
    set(ppc_dir "${DOWNPOUR_RECOMP_ROOT}/${game}/generated")
    file(GLOB ppc_sources CONFIGURE_DEPENDS "${ppc_dir}/ppc_recomp.*.cpp")
    if(NOT ppc_sources)
        message(STATUS "${name}: recomp/${game}/generated is empty (run tools/recomp.ps1 -Game ${game}); skipped")
        return()
    endif()
    list(LENGTH ppc_sources ppc_count)
    message(STATUS "${name}RecompLib: ${ppc_count} generated translation units")

    add_library(${name}RecompLib STATIC ${ppc_sources} "${ppc_dir}/ppc_func_mapping.cpp")
    # simde is PUBLIC: ppc_context.h includes it, and the runtime includes ppc_context.h.
    target_include_directories(${name}RecompLib PUBLIC
        "${ppc_dir}"
        "${PROJECT_SOURCE_DIR}/tools/XenonRecomp/thirdparty/simde")
    target_compile_options(${name}RecompLib PRIVATE -fno-strict-aliasing)
    if(MSVC) # clang-cl
        target_compile_options(${name}RecompLib PRIVATE /fp:strict /arch:AVX)
    else()
        target_compile_options(${name}RecompLib PRIVATE -ffp-model=strict -march=sandybridge)
    endif()
    # indirect_call.h replaces PPC_CALL_INDIRECT_FUNC with a range-checked version; it must come
    # after ppc_recomp_shared.h (which defines PPC_CODE_BASE / PPC_CODE_SIZE).
    target_precompile_headers(${name}RecompLib PRIVATE
        "${ppc_dir}/ppc_recomp_shared.h"
        "${PROJECT_SOURCE_DIR}/recomp/indirect_call.h")
endfunction()

foreach(entry IN LISTS DOWNPOUR_TITLES)
    string(REPLACE "|" ";" fields "${entry}")
    list(GET fields 0 game)
    list(GET fields 1 name)
    list(GET fields 3 disc)
    string(TOUPPER "${disc}" upper) # a disc's second executable follows its disc's switch
    if(DOWNPOUR_BUILD_${upper})
        add_subdirectory(${game})
    endif()
endforeach()
