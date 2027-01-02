# Per-title runtime instance (included once per enabled title by runtime/CMakeLists.txt, or once
# for a host-only build). The kernel shims and everything above them are compiled against that
# title's own ppc_config.h / ppc_context.h (PPC_CODE_BASE etc. differ per title), so their
# targets carry the title's prefix ${DOWNPOUR_T}; third-party libraries are built once (DOWNPOUR_SHARED_DONE).
# Inputs: DOWNPOUR_T, DOWNPOUR_GAME, DOWNPOUR_GAME_NAME, DOWNPOUR_GAME_TITLE, DOWNPOUR_GAME_CODE, DOWNPOUR_RECOMP_LIBRARY,
#         DOWNPOUR_DATA_DIR (source/<disc>), DOWNPOUR_DISC, DOWNPOUR_XEX_STEM (default, or CharacterTool for a
#         disc's second executable), DOWNPOUR_LAUNCH_MAP, DOWNPOUR_FIRST_INSTANCE.
set(DOWNPOUR_XEX_FILE "${DOWNPOUR_DATA_DIR}/${DOWNPOUR_XEX_STEM}_unpacked.xex")

if(NOT DOWNPOUR_SHARED_DONE)
add_subdirectory(thirdparty/ffmpeg_build)

endif() # NOT DOWNPOUR_SHARED_DONE
# Import table (DOWNPOUR_IMPORT_FUNC / _IMPL / _VAR lines): generated per title from that title's own
# default_unpacked.xex by tools/gen_import_stubs.py, so it always matches the xex being built and
# no title's guest addresses are committed or shared. A host-only instance has no imports.
set(DOWNPOUR_IMPORT_TABLE_FILE "${CMAKE_CURRENT_BINARY_DIR}/${DOWNPOUR_GAME}/import_table.inc")
if(DOWNPOUR_GAME_CODE)
    find_package(Python3 COMPONENTS Interpreter)
    if(NOT Python3_Interpreter_FOUND)
        message(FATAL_ERROR "${DOWNPOUR_GAME_TITLE}: Python 3 is needed to generate the import table")
    endif()
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${DOWNPOUR_GAME}")
    file(GLOB DOWNPOUR_KERNEL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/kernel/*.cpp")
    add_custom_command(OUTPUT "${DOWNPOUR_IMPORT_TABLE_FILE}"
        COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/gen_import_stubs.py"
                "${DOWNPOUR_XEX_FILE}"
                "${PROJECT_SOURCE_DIR}/tools/XenonRecomp/XenonUtils/xbox"
                "${DOWNPOUR_IMPORT_TABLE_FILE}" "${CMAKE_CURRENT_SOURCE_DIR}/kernel"
        DEPENDS "${DOWNPOUR_XEX_FILE}" "${PROJECT_SOURCE_DIR}/tools/gen_import_stubs.py"
                ${DOWNPOUR_KERNEL_SOURCES}
        COMMENT "${DOWNPOUR_GAME_TITLE}: generating the import table"
        VERBATIM)
else()
    set(DOWNPOUR_EMPTY_IMPORT_TABLE "// Host-only build: no xex, so no imports.\n")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${DOWNPOUR_GAME}")
    if(NOT EXISTS "${DOWNPOUR_IMPORT_TABLE_FILE}")
        file(WRITE "${DOWNPOUR_IMPORT_TABLE_FILE}" "${DOWNPOUR_EMPTY_IMPORT_TABLE}")
    endif()
endif()

add_library(${DOWNPOUR_T}Kernel STATIC
    kernel/log.cpp
    kernel/guest_memory.cpp
    kernel/imports.cpp
    kernel/kernel_audio.cpp
    kernel/kernel_core.cpp
    kernel/kernel_exceptions.cpp
    kernel/kernel_net.cpp
    kernel/kernel_crypto.cpp
    kernel/kernel_input.cpp
    kernel/kernel_io.cpp
    kernel/kernel_objects.cpp
    kernel/kernel_rtl.cpp
    kernel/kernel_strings.cpp
    kernel/kernel_video.cpp
    kernel/kernel_video_info.cpp
    kernel/kernel_xam_content.cpp
    kernel/kernel_xam_misc.cpp
    kernel/achievements.cpp
    kernel/achievements_xex.cpp
    kernel/achievement_list.cpp
    kernel/pc_settings.cpp
    kernel/menu_pointer.cpp
    kernel/menu_mouse.cpp
    kernel/menu_films.cpp
    kernel/kernel_xam_user.cpp
    kernel/kernel_xma.cpp
    kernel/port_config.cpp
    kernel/game_pause.cpp
    kernel/photo_mode.cpp
    kernel/game_archive.cpp
    kernel/lzx_decoder.cpp
    audio/xma_codec.cpp
    audio/asf_reader.cpp
    audio/wma_stream.cpp
    audio/film_stream.cpp
    kernel/xmp_music.cpp
    audio/ui_sound.cpp
    kernel/host_file.cpp
    kernel/host_os.cpp
    kernel/vfs.cpp
)
if(DOWNPOUR_GAME_CODE)
    target_sources(${DOWNPOUR_T}Kernel PRIVATE kernel/runner.cpp) # the recompiled function table
endif()
target_include_directories(${DOWNPOUR_T}Kernel PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/kernel")
target_sources(${DOWNPOUR_T}Kernel PRIVATE "${DOWNPOUR_IMPORT_TABLE_FILE}")
target_compile_definitions(${DOWNPOUR_T}Kernel PRIVATE DOWNPOUR_IMPORT_TABLE="${DOWNPOUR_IMPORT_TABLE_FILE}")
# The title this instance is built for (window title, log name, save/mod roots): every port target
# links the kernel, so they all see it.
target_compile_definitions(${DOWNPOUR_T}Kernel PUBLIC DOWNPOUR_GAME_ID="${DOWNPOUR_GAME}" DOWNPOUR_GAME_TITLE="${DOWNPOUR_GAME_TITLE}"
                                                 DOWNPOUR_DISC_ID="${DOWNPOUR_DISC}" DOWNPOUR_LAUNCH_MAP="${DOWNPOUR_LAUNCH_MAP}")
target_include_directories(${DOWNPOUR_T}Kernel PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_link_libraries(${DOWNPOUR_T}Kernel PUBLIC ${DOWNPOUR_RECOMP_LIBRARY} PRIVATE DOWNPOURFFmpeg)
if(MSVC) # clang-cl
    # ppc_context.h uses AVX intrinsics through simde; match the recomp library's flags.
    target_compile_options(${DOWNPOUR_T}Kernel PUBLIC /arch:AVX)
else()
    target_compile_options(${DOWNPOUR_T}Kernel PUBLIC -march=sandybridge)
endif()
# Outside Windows: kernel/host_compat.h gives the few Win32 / MSVC CRT names the port's own
# sources use for plain host services POSIX equivalents (forced in, so those call sites stay as
# they are). PUBLIC: every port target links the kernel; third-party targets do not.
set(DOWNPOUR_HOST_COMPAT "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/kernel/host_compat.h>")
if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_compile_options(${DOWNPOUR_T}Kernel PUBLIC "${DOWNPOUR_HOST_COMPAT}")
    target_link_libraries(${DOWNPOUR_T}Kernel PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
endif()

if(DOWNPOUR_GAME_CODE)
    add_executable(${DOWNPOUR_GAME_NAME}Headless kernel/headless_main.cpp)
    target_link_libraries(${DOWNPOUR_GAME_NAME}Headless PRIVATE ${DOWNPOUR_T}Kernel)
endif()

if(NOT DOWNPOUR_SHARED_DONE)

# The DirectX Shader Compiler (Microsoft-signed binaries from the XenosRecomp submodule: the
# Windows DLLs, or the Linux shared libraries) next to a target that loads it at run time.
set(XENOS_RECOMP_DIR "${PROJECT_SOURCE_DIR}/tools/XenosRecomp")
# On Windows the pinned DXC 1.10 (tools/fetch_sdks.py, runtime/thirdparty/dxc-1.10) is used when
# it was fetched: Shader Model 6.9 (DXR 1.2 Shader Execution Reordering, RtSer) and 6.10 need it.
# Without it, the submodule's DXC 1.8 (shader model 6.8 and lower; RtSer stays off).
set(DOWNPOUR_DXC110_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/dxc-1.10/bin/x64")
if(WIN32 AND EXISTS "${DOWNPOUR_DXC110_DIR}/dxcompiler.dll" AND EXISTS "${DOWNPOUR_DXC110_DIR}/dxil.dll")
    set(DOWNPOUR_DXC_FILES "${DOWNPOUR_DXC110_DIR}/dxcompiler.dll" "${DOWNPOUR_DXC110_DIR}/dxil.dll")
    message(STATUS "DXC: 1.10 (runtime/thirdparty/dxc-1.10)")
elseif(WIN32)
    set(DOWNPOUR_DXC_FILES "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/bin/x64/dxcompiler.dll"
                            "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/bin/x64/dxil.dll")
    message(STATUS "DXC: 1.8 (the XenosRecomp submodule's; run tools/fetch_sdks.py for 1.10)")
else()
    set(DOWNPOUR_DXC_FILES "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/lib/x64/libdxcompiler.so"
                            "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/lib/x64/libdxil.so")
    message(STATUS "DXC: 1.8 (the XenosRecomp submodule's Linux libdxcompiler.so; shader model 6.8 and lower, RtSer stays off)")
endif()
# The DirectX 12 Agility SDK runtime (tools/fetch_sdks.py), copied into the D3D12 folder next
# to a target that exports D3D12SDKVersion (game_main.cpp). Without it the game uses
# Windows's own D3D12 runtime.
set(DOWNPOUR_AGILITY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/agility/build/native/bin/x64")
function(downpour_copy_agility target)
    if(WIN32 AND EXISTS "${DOWNPOUR_AGILITY_DIR}/D3D12Core.dll")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/D3D12"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${DOWNPOUR_AGILITY_DIR}/D3D12Core.dll"
                    "${DOWNPOUR_AGILITY_DIR}/d3d12SDKLayers.dll" "$<TARGET_FILE_DIR:${target}>/D3D12")
    endif()
endfunction()

function(downpour_copy_dxc target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${DOWNPOUR_DXC_FILES} "$<TARGET_FILE_DIR:${target}>")
endfunction()

# Windowed runner: SDL3 (submodule runtime/thirdparty/SDL, static) + the RHI backends (D3D12 on
# Windows, Vulkan everywhere).
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(thirdparty/SDL EXCLUDE_FROM_ALL)

# Shader translator: the XenosRecomp fork's recompiler (submodule tools/XenosRecomp,
# branch condemned), built from its sources as a third-party library (its own warning
# settings are not ours: -w). Its precompiled header pch.h pulls in fmt and the headers
# of its other dependencies; only fmt is linked.
if(NOT TARGET fmt::fmt)
    add_subdirectory("${XENOS_RECOMP_DIR}/thirdparty/fmt" "${CMAKE_BINARY_DIR}/thirdparty/fmt" EXCLUDE_FROM_ALL)
endif()
add_library(DOWNPOURXenosRecomp STATIC
    "${XENOS_RECOMP_DIR}/XenosRecomp/microcode_container.cpp"
    "${XENOS_RECOMP_DIR}/XenosRecomp/shader_recompiler.cpp"
)
target_include_directories(DOWNPOURXenosRecomp SYSTEM PUBLIC
    "${XENOS_RECOMP_DIR}/XenosRecomp"
    "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/inc"
    "${XENOS_RECOMP_DIR}/thirdparty/smol-v/source"
    "${XENOS_RECOMP_DIR}/thirdparty/xxHash"
    "${XENOS_RECOMP_DIR}/thirdparty/zstd/lib")
target_link_libraries(DOWNPOURXenosRecomp PUBLIC fmt::fmt)
target_compile_definitions(DOWNPOURXenosRecomp PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX)
target_precompile_headers(DOWNPOURXenosRecomp PRIVATE "${XENOS_RECOMP_DIR}/XenosRecomp/pch.h")
target_compile_options(DOWNPOURXenosRecomp PRIVATE -w)
if(NOT WIN32)
    target_compile_options(DOWNPOURXenosRecomp PUBLIC -fms-extensions)
endif()
if(TARGET fmt)
    target_compile_options(fmt PRIVATE -w)
endif()

# Dear ImGui (runtime/thirdparty/imgui, submodule pinned to a release; MIT, see
# docs/third-party-licenses.md): the core, API-neutral, for the performance overlay; its
# D3D12 backend is compiled into ${DOWNPOUR_T}GpuD3D12's helper below. Third-party code: -w.
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/imgui")
add_library(DOWNPOURImGui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
)
target_include_directories(DOWNPOURImGui SYSTEM PUBLIC "${IMGUI_DIR}")
target_compile_options(DOWNPOURImGui PRIVATE -w)

# Windows display queries both backends use (gpu/display_info.h): the HDR state of the
# window's display through DXGI's outputs, and the SDR content brightness (DisplayConfig).
# OS display state, not graphics API calls. Elsewhere a stub that reports them unknown.
endif() # NOT DOWNPOUR_SHARED_DONE
if(WIN32)
    add_library(${DOWNPOUR_T}DisplayInfo STATIC gpu/display_info_win32.cpp)
    target_link_libraries(${DOWNPOUR_T}DisplayInfo PRIVATE dxgi)
else()
    add_library(${DOWNPOUR_T}DisplayInfo STATIC gpu/display_info_posix.cpp)
endif()
target_include_directories(${DOWNPOUR_T}DisplayInfo PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/gpu")
target_link_libraries(${DOWNPOUR_T}DisplayInfo PRIVATE ${DOWNPOUR_T}Kernel)

# What the GPU can do and the DLSS 5 slot's folder (API-neutral; render_caps.h, dlss5_slot.h):
# used by the backends and the renderer alike.
add_library(${DOWNPOUR_T}GpuCaps STATIC gpu/render_caps.cpp gpu/dlss5_slot.cpp)
target_include_directories(${DOWNPOUR_T}GpuCaps PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/gpu")

if(DOWNPOUR_RHI_D3D12)
    add_library(${DOWNPOUR_T}ImGuiD3D12 STATIC "${IMGUI_DIR}/backends/imgui_impl_dx12.cpp")
    target_include_directories(${DOWNPOUR_T}ImGuiD3D12 SYSTEM PUBLIC "${IMGUI_DIR}/backends")
    target_link_libraries(${DOWNPOUR_T}ImGuiD3D12 PUBLIC DOWNPOURImGui PRIVATE d3d12 dxgi)
    target_compile_options(${DOWNPOUR_T}ImGuiD3D12 PRIVATE -w)

    # D3D12 RHI backend: the only target that includes D3D12 headers or links D3D12 (CLAUDE.md
    # §2, RHI boundary); the Vulkan backend is its sibling below.
    add_library(${DOWNPOUR_T}GpuD3D12 STATIC
        gpu/d3d12/d3d12_device.cpp
        gpu/d3d12/d3d12_shader_compiler.cpp
        gpu/d3d12/d3d12_upscaler_fsr.cpp
        gpu/d3d12/d3d12_ray_regeneration.cpp
        gpu/d3d12/d3d12_upscaler_xess.cpp
        gpu/d3d12/d3d12_streamline.cpp
        gpu/d3d12/d3d12_framegen_fsr.cpp
        gpu/d3d12/d3d12_framegen_xess.cpp
        gpu/d3d12/d3d12_antilag.cpp
        gpu/d3d12/d3d12_direct_storage.cpp
        gpu/d3d12/d3d12_radiance_cache.cpp
        gpu/d3d12/d3d12_ntc.cpp
    )
    target_include_directories(${DOWNPOUR_T}GpuD3D12 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gpu")
    # The device itself compiles against the Agility SDK's d3d12.h (the runtime it ships with),
    # for interfaces newer than the Windows SDK's (ID3D12Device16::CheckFeatureSupport1).
    set_source_files_properties(gpu/d3d12/d3d12_device.cpp PROPERTIES INCLUDE_DIRECTORIES
                                "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/agility/build/native/include")
    # Upscaler SDKs (tools/fetch_sdks.py fetches the pinned files into git-ignored folders;
    # docs/third-party-licenses.md). Each is compiled in only when its files are present.
    set(FSR_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/fidelityfx")
    if(EXISTS "${FSR_SDK_DIR}/upscalers/include/ffx_upscale.h" AND EXISTS "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_loader_dx12.dll")
        set(DOWNPOUR_HAS_FSR ON)
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_FSR=1)
        target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${FSR_SDK_DIR}/api/include" "${FSR_SDK_DIR}/upscalers/include")
        message(STATUS "AMD FSR SDK: found (${FSR_SDK_DIR})")
        # FSR Ray Regeneration (the SDK's denoiser), from the same release.
        if(EXISTS "${FSR_SDK_DIR}/denoisers/include/ffx_denoiser.h" AND EXISTS "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_denoiser_dx12.dll")
            set(DOWNPOUR_HAS_FSR_DENOISER ON)
            target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_FSR_DENOISER=1)
            target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${FSR_SDK_DIR}/denoisers/include")
            message(STATUS "AMD FSR Ray Regeneration: found")
        else()
            set(DOWNPOUR_HAS_FSR_DENOISER OFF)
            message(STATUS "AMD FSR Ray Regeneration: not found, left out (run tools/fetch_sdks.py)")
        endif()
        # FSR Frame Generation and its swap chain, from the same release.
        if(EXISTS "${FSR_SDK_DIR}/framegeneration/include/ffx_framegeneration.h"
           AND EXISTS "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_framegeneration_dx12.dll")
            set(DOWNPOUR_HAS_FSR_FG ON)
            target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_FSR_FG=1)
            target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${FSR_SDK_DIR}/framegeneration/include")
            message(STATUS "AMD FSR Frame Generation: found")
        else()
            set(DOWNPOUR_HAS_FSR_FG OFF)
            message(STATUS "AMD FSR Frame Generation: not found, left out (run tools/fetch_sdks.py)")
        endif()
    else()
        set(DOWNPOUR_HAS_FSR OFF)
        message(STATUS "AMD FSR SDK: not found, FSR is left out (run tools/fetch_sdks.py)")
    endif()
    set(XESS_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/xess")
    if(EXISTS "${XESS_SDK_DIR}/inc/xess/xess_d3d12.h" AND EXISTS "${XESS_SDK_DIR}/bin/libxess.dll")
        set(DOWNPOUR_HAS_XESS ON)
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_XESS=1)
        target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${XESS_SDK_DIR}/inc")
        message(STATUS "Intel XeSS SDK: found (${XESS_SDK_DIR})")
        # XeSS Frame Generation and Xe Low Latency, from the same release.
        if(EXISTS "${XESS_SDK_DIR}/inc/xess_fg/xefg_swapchain_d3d12.h" AND EXISTS "${XESS_SDK_DIR}/inc/xell/xell_d3d12.h"
           AND EXISTS "${XESS_SDK_DIR}/bin/libxess_fg.dll" AND EXISTS "${XESS_SDK_DIR}/bin/libxell.dll")
            set(DOWNPOUR_HAS_XESS_FG ON)
            target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_XESS_FG=1)
            message(STATUS "Intel XeSS Frame Generation + Xe Low Latency: found")
        else()
            set(DOWNPOUR_HAS_XESS_FG OFF)
            message(STATUS "Intel XeSS Frame Generation: not found, left out (run tools/fetch_sdks.py)")
        endif()
    else()
        set(DOWNPOUR_HAS_XESS_FG OFF)
        set(DOWNPOUR_HAS_XESS OFF)
        message(STATUS "Intel XeSS SDK: not found, XeSS is left out (run tools/fetch_sdks.py)")
    endif()
    # Microsoft DirectStorage 1.4.0: the header, and its two DLLs next to the executable (loaded
    # at run time).
    set(DIRECTSTORAGE_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/directstorage/native")
    if(EXISTS "${DIRECTSTORAGE_SDK_DIR}/include/dstorage.h" AND EXISTS "${DIRECTSTORAGE_SDK_DIR}/bin/x64/dstorage.dll")
        set(DOWNPOUR_HAS_DIRECTSTORAGE ON)
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_DIRECTSTORAGE=1)
        target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${DIRECTSTORAGE_SDK_DIR}/include")
        message(STATUS "Microsoft DirectStorage: found (${DIRECTSTORAGE_SDK_DIR})")
    else()
        set(DOWNPOUR_HAS_DIRECTSTORAGE OFF)
        message(STATUS "Microsoft DirectStorage: not found, /mods/ files are read directly (run tools/fetch_sdks.py)")
    endif()
    # AMD Anti-Lag 2 SDK: one header; the driver does the work.
    set(ANTILAG2_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/antilag2")
    if(EXISTS "${ANTILAG2_SDK_DIR}/ffx_antilag2_dx12.h")
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_ANTILAG2=1)
        target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${ANTILAG2_SDK_DIR}")
        message(STATUS "AMD Anti-Lag 2 SDK: found (${ANTILAG2_SDK_DIR})")
    else()
        message(STATUS "AMD Anti-Lag 2 SDK: not found, Anti-Lag 2 is left out (run tools/fetch_sdks.py)")
    endif()
    set(STREAMLINE_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/streamline")
    set(STREAMLINE_DLLS sl.interposer.dll sl.common.dll sl.dlss.dll nvngx_dlss.dll sl.dlss_d.dll nvngx_dlssd.dll sl.reflex.dll sl.pcl.dll)
    if(EXISTS "${STREAMLINE_SDK_DIR}/include/sl.h" AND EXISTS "${STREAMLINE_SDK_DIR}/bin/x64/sl.interposer.dll")
        set(DOWNPOUR_HAS_STREAMLINE ON)
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_STREAMLINE=1)
        # DLSS Frame Generation (the same release): its plugin and NGX model.
        if(EXISTS "${STREAMLINE_SDK_DIR}/include/sl_dlss_g.h" AND EXISTS "${STREAMLINE_SDK_DIR}/bin/x64/sl.dlss_g.dll"
           AND EXISTS "${STREAMLINE_SDK_DIR}/bin/x64/nvngx_dlssg.dll")
            target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_DLSS_G=1)
            list(APPEND STREAMLINE_DLLS sl.dlss_g.dll nvngx_dlssg.dll)
            message(STATUS "NVIDIA DLSS Frame Generation: found")
        else()
            message(STATUS "NVIDIA DLSS Frame Generation: not found, left out (run tools/fetch_sdks.py)")
        endif()
        target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${STREAMLINE_SDK_DIR}/include")
        # Streamline's signature check, defined once for both backends (streamline_signature.h).
        add_library(${DOWNPOUR_T}StreamlineSignature STATIC gpu/streamline_signature.cpp)
        target_include_directories(${DOWNPOUR_T}StreamlineSignature PUBLIC gpu)
        target_include_directories(${DOWNPOUR_T}StreamlineSignature SYSTEM PRIVATE "${STREAMLINE_SDK_DIR}/include")
        target_link_libraries(${DOWNPOUR_T}StreamlineSignature PRIVATE wintrust crypt32)
        target_link_libraries(${DOWNPOUR_T}GpuD3D12 PRIVATE ${DOWNPOUR_T}StreamlineSignature)
        message(STATUS "NVIDIA Streamline SDK: found (${STREAMLINE_SDK_DIR})")
    else()
        set(DOWNPOUR_HAS_STREAMLINE OFF)
        message(STATUS "NVIDIA Streamline SDK: not found, DLSS is left out (run tools/fetch_sdks.py)")
    endif()
    # NVIDIA Neural Radiance Cache SDK v0.16.0.0: headers and import library; NRC_D3D12.dll
    # is delay-loaded (the ${DOWNPOUR_GAME_NAME}Recomp target below) and copied with the CUDA runtime DLLs it
    # ships with. The path tracer's shaders take the SDK's HLSL (rt/rt_nrc.cpp).
    set(NRC_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/nrc")
    set(NRC_DLLS NRC_D3D12.dll cudart64_13.dll nvrtc64_130_0.dll nvrtc-builtins64_134.dll)
    if(EXISTS "${NRC_SDK_DIR}/Include/NrcD3d12.h" AND EXISTS "${NRC_SDK_DIR}/Lib/x64/NRC_D3D12.lib"
       AND EXISTS "${NRC_SDK_DIR}/Bin/x64/NRC_D3D12.dll" AND EXISTS "${NRC_SDK_DIR}/Include/Nrc.hlsli")
        set(DOWNPOUR_HAS_NRC ON)
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_NRC=1)
        target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${NRC_SDK_DIR}/Include")
        target_link_libraries(${DOWNPOUR_T}GpuD3D12 PRIVATE "${NRC_SDK_DIR}/Lib/x64/NRC_D3D12.lib")
        # Every executable that links the D3D12 backend (the game and the unit tests) loads
        # NRC_D3D12.dll only on first use, so tests without the DLL beside them still start
        # (without this, ButtonGlyphsTest etc. died with STATUS_DLL_NOT_FOUND in build-host).
        target_link_options(${DOWNPOUR_T}GpuD3D12 INTERFACE "/DELAYLOAD:NRC_D3D12.dll")
        target_link_libraries(${DOWNPOUR_T}GpuD3D12 INTERFACE delayimp)
        message(STATUS "NVIDIA NRC SDK: found (${NRC_SDK_DIR})")
    else()
        set(DOWNPOUR_HAS_NRC OFF)
        message(STATUS "NVIDIA NRC SDK: not found, the Neural Radiance Cache is left out (run tools/fetch_sdks.py)")
    endif()
    # NVIDIA Neural Texture Compression: LibNTC 0.10.1 from source (runtime/thirdparty/ntc,
    # tools/fetch_sdks.py), built as its own CMake project with MSVC (nvcc needs it as host
    # compiler), into libntc.dll: delay-loaded by the game (gpu/d3d12/d3d12_ntc.cpp) and
    # linked by the ntc_pack tool. With the CUDA 13.3.1 redistributable zips in
    # runtime/thirdparty/cuda (no install) LibNTC can also compress (ntc_pack); without them it
    # only decodes. Its shaders are compiled by ShaderMake with the pinned DXC 1.10: no compiler
    # is downloaded. The Vulkan part is on (gpu/vulkan/vulkan_ntc.cpp) with the pinned
    # Vulkan-Headers; its one Slang shader (the CoopVec FP8 decoder, which the port never asks
    # for: both backends decode with Int8) is left out, by two checked edits to a copy of the
    # LibNTC sources in the build folder (the fetched tree is not touched).
    set(NTC_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/ntc")
    set(CUDA_REDIST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/cuda")
    if(EXISTS "${NTC_SOURCE_DIR}/libntc/include/libntc/ntc.h" AND EXISTS "${NTC_SOURCE_DIR}/libntc/external/libdeflate/libdeflate.h"
       AND EXISTS "${NTC_SOURCE_DIR}/shadermake/CMakeLists.txt" AND EXISTS "${NTC_SOURCE_DIR}/directx-headers/CMakeLists.txt"
       AND EXISTS "${DOWNPOUR_DXC110_DIR}/dxc.exe")
        # MSVC's environment for the LibNTC build (this build uses clang-cl without it):
        # vcvars64.bat of the newest Visual Studio with the C++ tools, through a small wrapper.
        find_program(DOWNPOUR_VSWHERE vswhere HINTS "C:/Program Files (x86)/Microsoft Visual Studio/Installer")
        if(DOWNPOUR_VSWHERE)
            execute_process(COMMAND "${DOWNPOUR_VSWHERE}" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64
                            -property installationPath OUTPUT_VARIABLE DOWNPOUR_VS_DIR OUTPUT_STRIP_TRAILING_WHITESPACE)
        endif()
    endif()
    if(DEFINED DOWNPOUR_VS_DIR AND EXISTS "${DOWNPOUR_VS_DIR}/VC/Auxiliary/Build/vcvars64.bat")
        include(ExternalProject)
        set(NTC_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libntc-build") # (libntc-src is its copy of the sources)
        file(TO_NATIVE_PATH "${DOWNPOUR_VS_DIR}/VC/Auxiliary/Build/vcvars64.bat" NTC_VCVARS)
        set(NTC_ENV "${CMAKE_CURRENT_BINARY_DIR}/libntc-msvc-env.cmd")
        file(WRITE "${NTC_ENV}" "@call \"${NTC_VCVARS}\" >nul 2>&1 || exit /b 1\r\n@%*\r\n")
        set(NTC_ARGS
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl
            -DNTC_WITH_DX12=ON -DNTC_WITH_PREBUILT_SHADERS=ON
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON
            "-DFETCHCONTENT_SOURCE_DIR_DIRECTX-HEADERS=${NTC_SOURCE_DIR}/directx-headers"
            "-DFETCHCONTENT_SOURCE_DIR_SHADERMAKE=${NTC_SOURCE_DIR}/shadermake"
            -DSHADERMAKE_FIND_COMPILERS=OFF "-DSHADERMAKE_DXC_PATH=${DOWNPOUR_DXC110_DIR}/dxc.exe")
        if(EXISTS "${CUDA_REDIST_DIR}/bin/nvcc.exe" AND EXISTS "${CUDA_REDIST_DIR}/nvvm" AND EXISTS "${CUDA_REDIST_DIR}/include/cuda_runtime.h")
            set(DOWNPOUR_NTC_CUDA ON)
            list(APPEND NTC_ARGS -DNTC_WITH_CUDA=ON "-DCMAKE_CUDA_COMPILER=${CUDA_REDIST_DIR}/bin/nvcc.exe"
                 "-DCUDAToolkit_ROOT=${CUDA_REDIST_DIR}")
            message(STATUS "NVIDIA LibNTC: found, with CUDA 13.3.1 (runtime/thirdparty/cuda): decoding and compressing")
        else()
            set(DOWNPOUR_NTC_CUDA OFF)
            list(APPEND NTC_ARGS -DNTC_WITH_CUDA=OFF)
            message(STATUS "NVIDIA LibNTC: found, without CUDA: decoding only (ntc_pack is left out)")
        endif()
        # The build folder's copy of LibNTC, with the CoopVec SPIR-V shader (Slang) left out. A
        # file is written only when its contents change, so a configure does not rebuild LibNTC.
        set(NTC_COPY_DIR "${CMAKE_CURRENT_BINARY_DIR}/libntc-src")
        set(NTC_EDITED src/CMakeLists.txt src/Shaders.cpp)
        file(COPY "${NTC_SOURCE_DIR}/libntc/" DESTINATION "${NTC_COPY_DIR}" REGEX "/src/(CMakeLists\\.txt|Shaders\\.cpp)$" EXCLUDE)
        file(READ "${NTC_SOURCE_DIR}/libntc/src/CMakeLists.txt" NTC_LISTS)
        file(READ "${NTC_SOURCE_DIR}/libntc/src/Shaders.cpp" NTC_SHADERS)
        set(NTC_VULKAN ON)
        foreach(NTC_ANCHOR "add_custom_command(TARGET libntc-shaders PRE_BUILD BYPRODUCTS \${shader_byproducts_coopvec_spirv}" "-D __SLANG__=1)")
            string(FIND "${NTC_LISTS}" "${NTC_ANCHOR}" NTC_AT)
            if(NTC_AT LESS 0)
                set(NTC_VULKAN OFF)
            endif()
        endforeach()
        foreach(NTC_ANCHOR "#include <DecompressCoopVecFP8.spirv.h>" "        SET_SHADER_BYTECODE(g_DecompressCoopVecFP8_spirv);")
            string(FIND "${NTC_SHADERS}" "${NTC_ANCHOR}" NTC_AT)
            if(NTC_AT LESS 0)
                set(NTC_VULKAN OFF)
            endif()
        endforeach()
        if(NTC_VULKAN)
            string(REPLACE "add_custom_command(TARGET libntc-shaders PRE_BUILD BYPRODUCTS \${shader_byproducts_coopvec_spirv}"
                           "if (NTC_WITH_VULKAN_COOPVEC) # Condemned 2 port: no Slang\n        add_custom_command(TARGET libntc-shaders PRE_BUILD BYPRODUCTS \${shader_byproducts_coopvec_spirv}"
                           NTC_LISTS "${NTC_LISTS}")
            string(REPLACE "-D __SLANG__=1)" "-D __SLANG__=1)\n        endif()" NTC_LISTS "${NTC_LISTS}")
            string(REPLACE "#include <DecompressCoopVecFP8.spirv.h>"
                           "#if NTC_WITH_VULKAN_COOPVEC // Condemned 2 port: no Slang\n#include <DecompressCoopVecFP8.spirv.h>\n#endif" NTC_SHADERS
                           "${NTC_SHADERS}")
            string(REPLACE "        SET_SHADER_BYTECODE(g_DecompressCoopVecFP8_spirv);"
                           "#if NTC_WITH_VULKAN_COOPVEC\n        SET_SHADER_BYTECODE(g_DecompressCoopVecFP8_spirv);\n#else\n        *pOutData = nullptr;\n        *pOutSize = 0;\n#endif"
                           NTC_SHADERS "${NTC_SHADERS}")
        else()
            message(STATUS "NVIDIA LibNTC: the sources are not the 0.10.1 the build knows; its Vulkan part is left out")
        endif()
        foreach(NTC_PAIR "src/CMakeLists.txt|NTC_LISTS" "src/Shaders.cpp|NTC_SHADERS")
            string(REPLACE "|" ";" NTC_PAIR "${NTC_PAIR}")
            list(GET NTC_PAIR 0 NTC_FILE)
            list(GET NTC_PAIR 1 NTC_VAR)
            set(NTC_OLD "")
            if(EXISTS "${NTC_COPY_DIR}/${NTC_FILE}")
                file(READ "${NTC_COPY_DIR}/${NTC_FILE}" NTC_OLD)
            endif()
            if(NOT NTC_OLD STREQUAL "${${NTC_VAR}}")
                file(WRITE "${NTC_COPY_DIR}/${NTC_FILE}" "${${NTC_VAR}}")
            endif()
        endforeach()
        if(NTC_VULKAN)
            list(APPEND NTC_ARGS -DNTC_WITH_VULKAN=ON "-DFETCHCONTENT_SOURCE_DIR_VULKAN-HEADERS=${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/vulkan/headers")
        else()
            list(APPEND NTC_ARGS -DNTC_WITH_VULKAN=OFF)
        endif()
        if(NOT TARGET libntc_build)
        ExternalProject_Add(libntc_build
            SOURCE_DIR "${NTC_COPY_DIR}"
            BINARY_DIR "${NTC_BINARY_DIR}"
            CONFIGURE_COMMAND "${NTC_ENV}" "${CMAKE_COMMAND}" -G Ninja ${NTC_ARGS} -S <SOURCE_DIR> -B <BINARY_DIR>
            BUILD_COMMAND "${NTC_ENV}" "${CMAKE_COMMAND}" --build <BINARY_DIR>
            INSTALL_COMMAND ""
            BUILD_BYPRODUCTS "${NTC_BINARY_DIR}/bin/libntc.lib" "${NTC_BINARY_DIR}/bin/libntc.dll")
        endif()
        add_library(${DOWNPOUR_T}LibNtc INTERFACE)
        add_dependencies(${DOWNPOUR_T}LibNtc libntc_build)
        target_include_directories(${DOWNPOUR_T}LibNtc SYSTEM INTERFACE "${NTC_COPY_DIR}/include")
        target_link_libraries(${DOWNPOUR_T}LibNtc INTERFACE "${NTC_BINARY_DIR}/bin/libntc.lib")
        set(DOWNPOUR_HAS_NTC ON)
        target_compile_definitions(${DOWNPOUR_T}GpuD3D12 PRIVATE DOWNPOUR_HAS_NTC=1)
        target_link_libraries(${DOWNPOUR_T}GpuD3D12 PRIVATE ${DOWNPOUR_T}LibNtc)
    else()
        set(DOWNPOUR_HAS_NTC OFF)
        message(STATUS "NVIDIA LibNTC: not found (run tools/fetch_sdks.py) or no Visual Studio C++ tools to build it; .ntc textures are left out")
    endif()
    target_include_directories(${DOWNPOUR_T}GpuD3D12 SYSTEM PRIVATE "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/inc"
                                                        "${XENOS_RECOMP_DIR}/thirdparty/xxHash")
    target_link_libraries(${DOWNPOUR_T}GpuD3D12 PRIVATE ${DOWNPOUR_T}Kernel ${DOWNPOUR_T}ImGuiD3D12 ${DOWNPOUR_T}DisplayInfo d3d12 dxgi dxguid
                          PUBLIC ${DOWNPOUR_T}GpuCaps)
endif() # DOWNPOUR_RHI_D3D12

# Vulkan RHI backend (Phase 6, docs/phase6-vulkan.md): the only target that will include
# Vulkan headers. The loader (vulkan-1.dll) comes with the GPU driver and is loaded at run time.
# Vulkan-Headers, volk and Vulkan Memory Allocator are fetched by tools/fetch_sdks.py into
# thirdparty/vulkan; without them the backend is only the entry point, which says so.
set(VULKAN_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/vulkan")
if(EXISTS "${VULKAN_SDK_DIR}/headers/include/vulkan/vulkan_core.h" AND EXISTS "${VULKAN_SDK_DIR}/volk/volk.h"
   AND EXISTS "${VULKAN_SDK_DIR}/vma/include/vk_mem_alloc.h")
    add_library(${DOWNPOUR_T}GpuVulkan STATIC gpu/vulkan/vulkan_device.cpp gpu/vulkan/vulkan_libs.cpp
                                          gpu/vulkan/vulkan_shader_compiler.cpp gpu/vulkan/vulkan_upscaler_fsr.cpp
                                          gpu/vulkan/vulkan_upscaler_xess.cpp gpu/vulkan/vulkan_streamline.cpp
                                          gpu/vulkan/vulkan_ntc.cpp)
if(NOT WIN32)
    # DXC's dxcapi.h (WinAdapter.h) needs Microsoft extensions outside Windows.
    target_compile_options(${DOWNPOUR_T}GpuVulkan PRIVATE -fms-extensions)
endif()
    target_include_directories(${DOWNPOUR_T}GpuVulkan SYSTEM PRIVATE "${VULKAN_SDK_DIR}/headers/include" "${VULKAN_SDK_DIR}/volk"
                                                           "${VULKAN_SDK_DIR}/vma/include"
                                                           "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/inc"
                                                           "${XENOS_RECOMP_DIR}/thirdparty/xxHash")
    # Dear ImGui's Vulkan backend (the overlay), with its functions from volk.
    add_library(${DOWNPOUR_T}ImGuiVulkan STATIC "${IMGUI_DIR}/backends/imgui_impl_vulkan.cpp")
    target_include_directories(${DOWNPOUR_T}ImGuiVulkan SYSTEM PUBLIC "${IMGUI_DIR}/backends" "${VULKAN_SDK_DIR}/headers/include"
                                                             "${VULKAN_SDK_DIR}/volk")
    target_compile_definitions(${DOWNPOUR_T}ImGuiVulkan PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK)
    target_link_libraries(${DOWNPOUR_T}ImGuiVulkan PUBLIC DOWNPOURImGui)
    target_compile_options(${DOWNPOUR_T}ImGuiVulkan PRIVATE -w)
    target_link_libraries(${DOWNPOUR_T}GpuVulkan PRIVATE ${DOWNPOUR_T}ImGuiVulkan ${DOWNPOUR_T}DisplayInfo)
    if(DOWNPOUR_HAS_NTC AND NTC_VULKAN)
        # LibNTC's Vulkan part (built above): the neural texture decoder (gpu/vulkan/vulkan_ntc.cpp).
        target_compile_definitions(${DOWNPOUR_T}GpuVulkan PRIVATE DOWNPOUR_HAS_NTC=1)
        target_link_libraries(${DOWNPOUR_T}GpuVulkan PRIVATE ${DOWNPOUR_T}LibNtc)
        message(STATUS "NVIDIA LibNTC for Vulkan: on (neural textures decoded on the GPU)")
    endif()
    message(STATUS "Vulkan backend: Vulkan-Headers, volk and VMA found")
    # The upscaler SDKs' Vulkan parts (milestone 5), from the same pinned releases as D3D12's.
    if(DOWNPOUR_HAS_FSR AND EXISTS "${FSR_SDK_DIR}/api/include/vk/ffx_api_vk.h"
       AND EXISTS "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_loader_vk.dll")
        set(DOWNPOUR_HAS_FSR_VK ON)
        target_compile_definitions(${DOWNPOUR_T}GpuVulkan PRIVATE DOWNPOUR_HAS_FSR_VK=1)
        target_include_directories(${DOWNPOUR_T}GpuVulkan SYSTEM PRIVATE "${FSR_SDK_DIR}/api/include" "${FSR_SDK_DIR}/upscalers/include")
        message(STATUS "AMD FSR SDK for Vulkan: found")
    else()
        set(DOWNPOUR_HAS_FSR_VK OFF)
        if(WIN32)
            message(STATUS "AMD FSR SDK for Vulkan: not found, left out (run tools/fetch_sdks.py)")
        else()
            message(STATUS "AMD FSR SDK for Vulkan: not available on this OS (the pinned SDK ships Windows binaries only)")
        endif()
    endif()
    if(DOWNPOUR_HAS_XESS AND EXISTS "${XESS_SDK_DIR}/inc/xess/xess_vk.h")
        target_compile_definitions(${DOWNPOUR_T}GpuVulkan PRIVATE DOWNPOUR_HAS_XESS_VK=1)
        target_include_directories(${DOWNPOUR_T}GpuVulkan SYSTEM PRIVATE "${XESS_SDK_DIR}/inc")
        message(STATUS "Intel XeSS SDK for Vulkan: found")
    else()
        if(WIN32)
            message(STATUS "Intel XeSS SDK for Vulkan: not found, left out (run tools/fetch_sdks.py)")
        else()
            message(STATUS "Intel XeSS SDK for Vulkan: not available on this OS (the pinned SDK ships Windows binaries only)")
        endif()
    endif()
    if(DOWNPOUR_HAS_STREAMLINE AND EXISTS "${STREAMLINE_SDK_DIR}/include/sl_helpers_vk.h")
        target_compile_definitions(${DOWNPOUR_T}GpuVulkan PRIVATE DOWNPOUR_HAS_STREAMLINE_VK=1)
        target_include_directories(${DOWNPOUR_T}GpuVulkan SYSTEM PRIVATE "${STREAMLINE_SDK_DIR}/include")
        target_link_libraries(${DOWNPOUR_T}GpuVulkan PRIVATE ${DOWNPOUR_T}StreamlineSignature)
        message(STATUS "NVIDIA Streamline SDK for Vulkan: found")
    else()
        if(WIN32)
            message(STATUS "NVIDIA Streamline SDK for Vulkan: not found, DLSS is left out on Vulkan (run tools/fetch_sdks.py)")
        else()
            message(STATUS "NVIDIA Streamline SDK for Vulkan: not available on this OS (Windows binaries only); no DLSS")
        endif()
    endif()
else()
    add_library(${DOWNPOUR_T}GpuVulkan STATIC gpu/vulkan/vulkan_missing.cpp)
    message(STATUS "Vulkan backend: Vulkan-Headers, volk or VMA not found, left out (run tools/fetch_sdks.py)")
endif()
target_include_directories(${DOWNPOUR_T}GpuVulkan PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gpu")
target_link_libraries(${DOWNPOUR_T}GpuVulkan PRIVATE ${DOWNPOUR_T}Kernel)

# Called only on a CPU with AVX2 (command_processor_draw.cpp, GuestHash).
if(MSVC)
    set_source_files_properties(gpu/fast_hash_avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
else()
    set_source_files_properties(gpu/fast_hash_avx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2")
endif()

# API-neutral renderer: RHI backend selection, command processor, presenter.
add_library(${DOWNPOUR_T}Gpu STATIC
    gpu/command_processor.cpp
    gpu/command_processor_draw.cpp
    gpu/fast_hash_avx2.cpp
    gpu/material_overrides.cpp
    gpu/button_glyphs.cpp
    gpu/perf_overlay.cpp
    gpu/achievement_popup.cpp
    gpu/pc_settings_panel.cpp
    gpu/graphics_preset.cpp
    gpu/element_masks.cpp
    gpu/presenter.cpp
    gpu/scene_buffers.cpp
    gpu/rhi.cpp
    gpu/object_motion_shader.cpp
    gpu/material_shader.cpp
    gpu/xenos_shader.cpp
    gpu/shader_prebuild.cpp
    gpu/worker_pool.cpp
)
if(DOWNPOUR_GAME_CODE)
    set(DOWNPOUR_ICON_NAME ${DOWNPOUR_DISC}) # a disc's second executable shows its game's icon
else()
    set(DOWNPOUR_ICON_NAME downpour)
endif()
target_compile_definitions(${DOWNPOUR_T}Gpu PRIVATE DOWNPOUR_WINDOW_ICON_INC="window_icon_${DOWNPOUR_ICON_NAME}.inc")
target_include_directories(${DOWNPOUR_T}Gpu PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/gpu")
target_include_directories(${DOWNPOUR_T}Gpu SYSTEM PRIVATE "${XENOS_RECOMP_DIR}/thirdparty/xxHash")
target_link_libraries(${DOWNPOUR_T}Gpu PUBLIC ${DOWNPOUR_T}Kernel DOWNPOURXenosRecomp ${DOWNPOUR_T}GpuCaps SDL3::SDL3-static PRIVATE ${DOWNPOUR_T}GpuVulkan DOWNPOURImGui)
if(DOWNPOUR_RHI_D3D12)
    target_link_libraries(${DOWNPOUR_T}Gpu PRIVATE ${DOWNPOUR_T}GpuD3D12)
    target_compile_definitions(${DOWNPOUR_T}Gpu PRIVATE DOWNPOUR_RHI_D3D12=1)
endif()

# Ray tracing / path tracing (Phase 5): uses the renderer only through the RHI and the scene
# capture interface (gpu/scene_capture.h); the renderer does not depend on it.
add_library(${DOWNPOUR_T}Rt STATIC rt/rt_scene.cpp rt/rt_denoiser.cpp rt/rt_linalg.cpp rt/rt_nrc.cpp)
target_include_directories(${DOWNPOUR_T}Rt PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/rt")
target_link_libraries(${DOWNPOUR_T}Rt PUBLIC ${DOWNPOUR_T}Gpu)
# The NRC SDK's HLSL (Nrc.hlsli, with the two files it includes put in place) as a string for
# the path tracer's shaders, generated at configure time from the fetched SDK (never committed).
set(NRC_HLSL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/nrc/Include")
if(EXISTS "${NRC_HLSL_DIR}/Nrc.hlsli" AND EXISTS "${NRC_HLSL_DIR}/NrcHelpers.hlsli" AND EXISTS "${NRC_HLSL_DIR}/NrcStructures.h")
    file(READ "${NRC_HLSL_DIR}/NrcStructures.h" NRC_STRUCTURES)
    file(READ "${NRC_HLSL_DIR}/NrcHelpers.hlsli" NRC_HELPERS)
    file(READ "${NRC_HLSL_DIR}/Nrc.hlsli" NRC_MAIN)
    string(REPLACE "#include \"NrcStructures.h\"" "${NRC_STRUCTURES}" NRC_HELPERS "${NRC_HELPERS}")
    string(REPLACE "#include \"NrcHelpers.hlsli\"" "${NRC_HELPERS}" NRC_MAIN "${NRC_MAIN}")
    string(REPLACE "#pragma once" "" NRC_MAIN "${NRC_MAIN}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/nrc_hlsl.h"
         CONTENT "// Generated from the NRC SDK's HLSL (runtime/CMakeLists.txt). Do not commit.\n#pragma once\nconstexpr char kNrcHlsl[] = R\"NRCHLSL(\n@NRC_MAIN@\n)NRCHLSL\";\n"
         @ONLY)
    target_include_directories(${DOWNPOUR_T}Rt PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_compile_definitions(${DOWNPOUR_T}Rt PRIVATE DOWNPOUR_HAS_NRC_HLSL=1)
endif()

if(DOWNPOUR_FIRST_INSTANCE)
add_executable(LinAlgTest rt/rt_linalg_test.cpp)
target_link_libraries(LinAlgTest PRIVATE ${DOWNPOUR_T}Rt)
add_test(NAME rt_linalg COMMAND LinAlgTest)
endif()

# NVIDIA NRD v4.18.0 (runtime/thirdparty/nrd and its build's helpers in nrd-deps, fetched by
# tools/fetch_sdks.py; docs/third-party-licenses.md): ReBLUR denoises the ray-traced GI
# (rt/rt_denoiser.cpp). Built here as a static library with its shaders as DXIL and SPIR-V, NRI off,
# nothing downloaded at build time; without the files the denoiser option reports itself
# unavailable.
set(NRD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/nrd")
set(NRD_DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/nrd-deps")
# On Windows its shaders are DXIL (the newest Windows SDK's dxc.exe) and SPIR-V; elsewhere SPIR-V
# only, compiled by XenosRecomp's Linux dxc (the Vulkan backend is the only one there).
if(WIN32)
    set(NRD_DXC_VK "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/bin/x64/dxc.exe")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # dxc-linux's RPATH ($ORIGIN/../lib) misses the submodule's lib/x64, where libdxcompiler.so
    # is: a wrapper in the build folder runs it with that folder on LD_LIBRARY_PATH.
    set(NRD_DXC_VK "${CMAKE_BINARY_DIR}/generated/dxc-linux.sh")
    file(WRITE "${NRD_DXC_VK}" "#!/bin/sh\nLD_LIBRARY_PATH=\"${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/lib/x64\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}\" exec \"${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/bin/x64/dxc-linux\" \"\$@\"\n")
    file(CHMOD "${NRD_DXC_VK}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
else()
    set(NRD_DXC_VK "")
endif()
if(EXISTS "${NRD_DIR}/Include/NRD.h" AND CMAKE_VERSION VERSION_LESS 3.30)
    # NRD's own CMakeLists.txt requires CMake 3.30.
    message(STATUS "NVIDIA NRD: needs CMake 3.30 or newer (this is ${CMAKE_VERSION}), left out; the RT denoiser is unavailable")
elseif(NRD_DXC_VK AND EXISTS "${NRD_DIR}/Include/NRD.h" AND EXISTS "${NRD_DEPS_DIR}/shadermake/CMakeLists.txt"
   AND EXISTS "${NRD_DEPS_DIR}/mathlib/ml.h")
    if(WIN32)
        # The newest Windows SDK's DXC compiles NRD's DXIL shaders (XenosRecomp's, older, otherwise).
        file(GLOB NRD_SDK_DXC "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/10.*/x64/dxc.exe")
        list(SORT NRD_SDK_DXC COMPARE NATURAL)
        list(POP_BACK NRD_SDK_DXC NRD_DXC)
        if(NOT NRD_DXC)
            set(NRD_DXC "${XENOS_RECOMP_DIR}/thirdparty/dxc-bin/bin/x64/dxc.exe")
        endif()
    else()
        set(NRD_DXC "${NRD_DXC_VK}")
        set(NRD_EMBEDS_DXIL_SHADERS OFF CACHE BOOL "" FORCE)
    endif()
    set(NRD_STATIC_LIBRARY ON CACHE BOOL "" FORCE)
    set(NRD_NRI OFF CACHE BOOL "" FORCE)
    # SPIR-V too, for the Vulkan backend (Phase 6), with XenosRecomp's DXC: the Windows SDK's
    # has no SPIR-V code generator.
    set(NRD_EMBEDS_SPIRV_SHADERS ON CACHE BOOL "" FORCE)
    set(NRD_EMBEDS_DXBC_SHADERS OFF CACHE BOOL "" FORCE)
    set(NRD_SHADERS_PATH "${CMAKE_BINARY_DIR}/nrd/shaders" CACHE STRING "" FORCE)
    set(FETCHCONTENT_SOURCE_DIR_SHADERMAKE "${NRD_DEPS_DIR}/shadermake" CACHE PATH "" FORCE)
    set(FETCHCONTENT_SOURCE_DIR_MATHLIB "${NRD_DEPS_DIR}/mathlib" CACHE PATH "" FORCE)
    set(SHADERMAKE_FIND_DXC OFF CACHE BOOL "" FORCE)
    set(SHADERMAKE_FIND_DXC_VK OFF CACHE BOOL "" FORCE)
    set(SHADERMAKE_FIND_FXC OFF CACHE BOOL "" FORCE)
    set(SHADERMAKE_DXC_PATH "${NRD_DXC}" CACHE FILEPATH "" FORCE)
    set(SHADERMAKE_DXC_VK_PATH "${NRD_DXC_VK}" CACHE FILEPATH "" FORCE)
    if(NOT TARGET NRD)
        add_subdirectory("${NRD_DIR}" "${CMAKE_BINARY_DIR}/nrd" EXCLUDE_FROM_ALL)
    endif()
    # MathLib's SSE3/SSSE3 paths; the port requires AVX.
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        target_compile_options(NRD PRIVATE /arch:AVX)
    else()
        target_compile_options(NRD PRIVATE -mavx)
    endif()
    # NRD's front-end HLSL (NRD.hlsli with its configuration inlined), for the shaders that
    # pack its inputs and unpack its output.
    file(READ "${NRD_DIR}/Shaders/NRD.hlsli" NRD_HLSLI)
    file(READ "${NRD_DIR}/Shaders/NRDConfig.hlsli" NRD_CONFIG_HLSLI)
    string(REPLACE "#include \"NRDConfig.hlsli\"" "${NRD_CONFIG_HLSLI}" NRD_HLSLI "${NRD_HLSLI}")
    file(WRITE "${CMAKE_BINARY_DIR}/generated/nrd_hlsl.h.tmp"
         "// Generated by runtime/CMakeLists.txt from runtime/thirdparty/nrd/Shaders/NRD.hlsli.
#pragma once
"
         "constexpr char kNrdHlsl[] = R\"NRDHLSL(${NRD_HLSLI})NRDHLSL\";
")
    configure_file("${CMAKE_BINARY_DIR}/generated/nrd_hlsl.h.tmp" "${CMAKE_BINARY_DIR}/generated/nrd_hlsl.h" COPYONLY)
    target_include_directories(${DOWNPOUR_T}Rt PRIVATE "${CMAKE_BINARY_DIR}/generated")
    target_compile_definitions(${DOWNPOUR_T}Rt PRIVATE DOWNPOUR_HAS_NRD=1)
    target_link_libraries(${DOWNPOUR_T}Rt PRIVATE NRD)
    message(STATUS "NVIDIA NRD: found (${NRD_DIR}), shaders compiled with ${NRD_DXC}")
else()
    message(STATUS "NVIDIA NRD: not found (tools/fetch_sdks.py) or no DXC for this OS; the RT denoiser is unavailable")
endif()

# Host input (SDL3): gamepads, keyboard and mouse behind Kernel::InputProvider.
add_library(${DOWNPOUR_T}Input STATIC input/bindings.cpp input/host_input.cpp)
target_include_directories(${DOWNPOUR_T}Input PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/input")
target_compile_definitions(${DOWNPOUR_T}Input PRIVATE DOWNPOUR_DEFAULT_BINDINGS_INC="default_bindings_${DOWNPOUR_DISC}.inc")
target_link_libraries(${DOWNPOUR_T}Input PUBLIC ${DOWNPOUR_T}Kernel PRIVATE SDL3::SDL3-static)

# Host audio output behind Kernel::AudioSink: spatial audio or XAudio2 on Windows, SDL3 audio
# elsewhere.
add_library(${DOWNPOUR_T}Audio STATIC audio/host_audio.cpp audio/audio_settings.cpp audio/dynamic_range.cpp)
target_include_directories(${DOWNPOUR_T}Audio PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/audio")
target_link_libraries(${DOWNPOUR_T}Audio PUBLIC ${DOWNPOUR_T}Kernel)
if(WIN32)
    target_sources(${DOWNPOUR_T}Audio PRIVATE audio/xaudio2_output.cpp audio/spatial_output.cpp)
    target_compile_definitions(${DOWNPOUR_T}Audio PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(${DOWNPOUR_T}Audio PRIVATE xaudio2 ole32)
else()
    target_sources(${DOWNPOUR_T}Audio PRIVATE audio/sdl_output.cpp)
    target_link_libraries(${DOWNPOUR_T}Audio PRIVATE SDL3::SDL3-static)
endif()

if(DOWNPOUR_GAME_CODE)
    # Game patches (/patches): PPC_FUNC overrides of recompiled functions. An object library, so
    # every patch is linked and replaces the recompiled function's weak definition.
    # Every hook is re-derived from this title's own disassembly (spec §2, §3): patches/<game>/
    # holds the title's hooks, patches/common/ host-side helpers with no guest addresses.
    file(GLOB DOWNPOUR_PATCH_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../patches/${DOWNPOUR_GAME}/*.cpp"
                                                 "${CMAKE_CURRENT_SOURCE_DIR}/../patches/common/*.cpp")
    add_library(${DOWNPOUR_T}Patches OBJECT ${DOWNPOUR_PATCH_SOURCES})
    target_link_libraries(${DOWNPOUR_T}Patches PRIVATE ${DOWNPOUR_T}Kernel)
    if(WIN32)
        target_link_libraries(${DOWNPOUR_T}Patches PRIVATE winmm) # timeBeginPeriod (common/frame_pacing.cpp)
    endif()

    add_executable(${DOWNPOUR_GAME_NAME}Recomp game_main.cpp)
    if(WIN32 AND EXISTS "${PROJECT_SOURCE_DIR}/tools/icon/${DOWNPOUR_DISC}.ico")
        # The exe's icon (original art, tools/icon/make_icon.py): Explorer, shortcuts, and the
        # window and taskbar, since SDL gives its window class the exe's first icon.
        set(DOWNPOUR_ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/${DOWNPOUR_GAME}_icon.rc")
        file(WRITE "${DOWNPOUR_ICON_RC}.in" "1 ICON \"${PROJECT_SOURCE_DIR}/tools/icon/${DOWNPOUR_DISC}.ico\"\n")
        configure_file("${DOWNPOUR_ICON_RC}.in" "${DOWNPOUR_ICON_RC}" COPYONLY)
        target_sources(${DOWNPOUR_GAME_NAME}Recomp PRIVATE "${DOWNPOUR_ICON_RC}")
        set_property(SOURCE "${DOWNPOUR_ICON_RC}" APPEND PROPERTY OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/tools/icon/${DOWNPOUR_DISC}.ico")
    endif()
    target_link_libraries(${DOWNPOUR_GAME_NAME}Recomp PRIVATE ${DOWNPOUR_T}Gpu ${DOWNPOUR_T}Rt ${DOWNPOUR_T}Input ${DOWNPOUR_T}Audio ${DOWNPOUR_T}Patches)
    # The DirectX Shader Compiler is loaded at run time from the executable's folder.
    downpour_copy_dxc(${DOWNPOUR_GAME_NAME}Recomp)
    downpour_copy_agility(${DOWNPOUR_GAME_NAME}Recomp)
    if(WIN32)
        # d3d12.dll is loaded at the first D3D12 call, after graphics.ini is read, so that
        # AgilitySdk = off can still point D3D12SDKPath away from the Agility SDK runtime
        # (Windows reads the exports when d3d12.dll loads).
        target_link_options(${DOWNPOUR_GAME_NAME}Recomp PRIVATE "/DELAYLOAD:d3d12.dll")
        target_link_libraries(${DOWNPOUR_GAME_NAME}Recomp PRIVATE delayimp)
    endif()
    if(DOWNPOUR_HAS_NRC)
        # NVIDIA's NRC DLL and the CUDA runtime and NVRTC DLLs it ships with, from the
        # executable's folder; delay-loaded, so the game starts without them.
        target_link_options(${DOWNPOUR_GAME_NAME}Recomp PRIVATE "/DELAYLOAD:NRC_D3D12.dll")
        list(TRANSFORM NRC_DLLS PREPEND "${NRC_SDK_DIR}/Bin/x64/" OUTPUT_VARIABLE NRC_DLL_PATHS)
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${NRC_DLL_PATHS} "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_NTC)
        # LibNTC, built above; delay-loaded, so the game starts without it.
        target_link_options(${DOWNPOUR_GAME_NAME}Recomp PRIVATE "/DELAYLOAD:libntc.dll")
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${NTC_BINARY_DIR}/bin/libntc.dll" "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_DIRECTSTORAGE)
        # Microsoft's DirectStorage DLLs (redistributable), loaded at run time.
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${DIRECTSTORAGE_SDK_DIR}/bin/x64/dstorage.dll"
                "${DIRECTSTORAGE_SDK_DIR}/bin/x64/dstoragecore.dll"
                "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_FSR)
        # AMD-signed FSR DLLs, loaded at run time from the executable's folder.
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_loader_dx12.dll"
                "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_upscaler_dx12.dll"
                "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_FSR_VK)
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_loader_vk.dll"
                "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_upscaler_vk.dll" "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_FSR_DENOISER)
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_denoiser_dx12.dll" "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_FSR_FG)
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${FSR_SDK_DIR}/signedbin/amd_fidelityfx_framegeneration_dx12.dll" "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_XESS_FG)
        # Intel-signed XeSS Frame Generation and Xe Low Latency DLLs.
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${XESS_SDK_DIR}/bin/libxess_fg.dll" "${XESS_SDK_DIR}/bin/libxell.dll"
                "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_XESS)
        # Intel-signed XeSS DLL, loaded at run time from the executable's folder.
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${XESS_SDK_DIR}/bin/libxess.dll" "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
    if(DOWNPOUR_HAS_STREAMLINE)
        # NVIDIA-signed Streamline interposer, plugins and DLSS, loaded from the executable's folder.
        list(TRANSFORM STREAMLINE_DLLS PREPEND "${STREAMLINE_SDK_DIR}/bin/x64/" OUTPUT_VARIABLE STREAMLINE_DLL_PATHS)
        add_custom_command(TARGET ${DOWNPOUR_GAME_NAME}Recomp POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STREAMLINE_DLL_PATHS} "$<TARGET_FILE_DIR:${DOWNPOUR_GAME_NAME}Recomp>")
    endif()
endif() # DOWNPOUR_GAME_CODE
if(DOWNPOUR_FIRST_INSTANCE)

# Present-pass shaders (SDR and HDR10) compile, to DXIL (D3D12 builds) and SPIR-V, with the
# DirectX Shader Compiler copied next to the test.
add_executable(PresentShaderTest gpu/present_shader_test.cpp)
target_link_libraries(PresentShaderTest PRIVATE ${DOWNPOUR_T}GpuVulkan ${DOWNPOUR_T}Kernel)
if(DOWNPOUR_RHI_D3D12)
    target_link_libraries(PresentShaderTest PRIVATE ${DOWNPOUR_T}GpuD3D12)
    target_compile_definitions(PresentShaderTest PRIVATE DOWNPOUR_RHI_D3D12=1)
endif()
target_include_directories(PresentShaderTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gpu")
downpour_copy_dxc(PresentShaderTest)
add_test(NAME present_shaders COMMAND PresentShaderTest WORKING_DIRECTORY "$<TARGET_FILE_DIR:PresentShaderTest>")

# Material overrides (gpu/material_overrides.h): DDS files, material text, texture identities.
add_executable(MaterialOverridesTest gpu/material_overrides_test.cpp)
target_link_libraries(MaterialOverridesTest PRIVATE ${DOWNPOUR_T}Gpu)
add_test(NAME material_overrides COMMAND MaterialOverridesTest)
add_executable(MaterialShaderTest gpu/material_shader_test.cpp gpu/material_shader.cpp)
target_include_directories(MaterialShaderTest PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gpu")
add_test(NAME material_shader COMMAND MaterialShaderTest)
# ntc_pack (tools/ntc_pack.cpp): makes material overrides' .ntc files with LibNTC on CUDA and
# checks them against the game's own D3D12 decoder (--verify). Only with the CUDA zips.
if(DOWNPOUR_HAS_NTC AND DOWNPOUR_NTC_CUDA)
    add_executable(ntc_pack tools/ntc_pack.cpp gpu/d3d12/d3d12_ntc.cpp)
    target_compile_definitions(ntc_pack PRIVATE DOWNPOUR_HAS_NTC=1)
    target_include_directories(ntc_pack PRIVATE gpu)
    target_link_libraries(ntc_pack PRIVATE ${DOWNPOUR_T}Gpu ${DOWNPOUR_T}LibNtc d3d12 dxgi)
    add_custom_command(TARGET ntc_pack POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${NTC_BINARY_DIR}/bin/libntc.dll" "$<TARGET_FILE_DIR:ntc_pack>")
endif()
# Button prompts for PlayStation pads and the keyboard (gpu/button_glyphs.h): the drawn pictures.
add_executable(ButtonGlyphsTest gpu/button_glyphs_test.cpp)
target_link_libraries(ButtonGlyphsTest PRIVATE ${DOWNPOUR_T}Gpu)
target_include_directories(ButtonGlyphsTest SYSTEM PRIVATE "${XENOS_RECOMP_DIR}/thirdparty/xxHash")
add_test(NAME button_glyphs COMMAND ButtonGlyphsTest)
# Graphics presets (gpu/graphics_preset.h): detection and the settings of each level.
add_executable(GraphicsPresetTest gpu/graphics_preset_test.cpp)
target_link_libraries(GraphicsPresetTest PRIVATE ${DOWNPOUR_T}Gpu)
add_test(NAME graphics_preset COMMAND GraphicsPresetTest)

find_package(Python3 COMPONENTS Interpreter)
# tools/xex_unpack.py, the cross-platform stand-in for XexTool (CLAUDE.md §10): its AES against
# FIPS-197 / SP 800-38A, and its LZX decoder (tools/lzx.py) against libmspack's test
# cabinets. The check of its output for this title is below.
if(Python3_Interpreter_FOUND)
    add_test(NAME xex_unpack_self_test COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/xex_unpack.py" --self-test)
    # Its output against the recorded default_unpacked.xex (docs/phase0.md); 77 = skipped where
    # source/downpour/game is not on this machine (game data is never committed).
    set(DOWNPOUR_UNPACKED_SHA256 ED1E6ED9BFFC7C4D80176011B62138FDF08D348FFB98A91868841FA3A00692BD)
    if(DOWNPOUR_UNPACKED_SHA256)
        add_test(NAME xex_unpack_downpour
                 COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/xex_unpack.py" --check
                         "${PROJECT_SOURCE_DIR}/source/downpour/game/default.xex" ${DOWNPOUR_UNPACKED_SHA256})
        set_tests_properties(xex_unpack_downpour PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    # tools/fetch_sdks.py's git fallback for source trees, against a local repository (no
    # network; 77 = skipped without git).
    add_test(NAME fetch_sdks_git COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/fetch_sdks.py" --self-test)
    set_tests_properties(fetch_sdks_git PROPERTIES SKIP_RETURN_CODE 77)
endif()
endif() # DOWNPOUR_FIRST_INSTANCE

# Tests that run the title. They need the local game data (never committed); without it the runner
# exits with 77 and ctest reports them as skipped. Each has its own scratch save folder, so they can
# run at the same time.
if(DOWNPOUR_GAME_CODE)
    set(DOWNPOUR_TEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/${DOWNPOUR_GAME}")
    file(MAKE_DIRECTORY "${DOWNPOUR_TEST_DIR}/test_mods") # scratch, empty
    foreach(milestone main_loop front_end)
        if(milestone STREQUAL "main_loop")
            set(stop --timeout 60 --exit-after-swaps 300)
        else()
            set(stop --timeout 90 --exit-on-open "01_front_start") # the main menu's level (docs/phase1-boot.md)
        endif()
        add_test(NAME boot_reaches_${milestone}
            COMMAND ${DOWNPOUR_GAME_NAME}Headless "${DOWNPOUR_XEX_FILE}" --game-dir "${DOWNPOUR_DATA_DIR}/game"
                    --save-dir "${DOWNPOUR_TEST_DIR}/test_save_${milestone}" --mods-dir "${DOWNPOUR_TEST_DIR}/test_mods"
                    --log "${DOWNPOUR_TEST_DIR}/test_boot_${milestone}.log" ${stop})
        set_tests_properties(boot_reaches_${milestone} PROPERTIES
            SKIP_RETURN_CODE 77 TIMEOUT 150 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
    endforeach()
    # Windowed runs (docs/phase2-render.md). A frame check wants a number of distinct colours and a share of
    # pixels that are not near black; the title's measured values are in that page.
    # They count frames, so they run at the title's own 30 a second.
    set(to_level --press START@20 --press A@27 --press A@32 --press A@37 --press A@42 --press A@47)
    foreach(render windowed_presents_swaps title_screen_renders level_renders level_renders_vulkan level_audio_plays)
        set(backend d3d12)
        if(render STREQUAL "windowed_presents_swaps")
            set(stop --timeout 60 --exit-after-swaps 120)
        elseif(render STREQUAL "level_audio_plays") # what the game mixes, whatever the PC plays (docs/phase3-playable.md)
            set(stop ${to_level} --timeout 120 --check-audio 60:15)
        elseif(render STREQUAL "title_screen_renders")
            set(stop --timeout 60 --check-frame 700 --check-min-colours 5000 --check-min-lit 10)
        else()
            set(stop ${to_level} --timeout 120 --check-frame 1900 --check-min-colours 10000 --check-min-lit 50)
            if(render STREQUAL "level_renders_vulkan")
                set(backend vulkan)
            endif()
        endif()
        file(WRITE "${DOWNPOUR_TEST_DIR}/test_config_${render}/graphics.ini" "Backend = ${backend}\nAspectRatio = 16:9\nFrameRateLimit = 30\n")
        add_test(NAME ${render}
            COMMAND ${DOWNPOUR_GAME_NAME}Recomp "${DOWNPOUR_XEX_FILE}" --game-dir "${DOWNPOUR_DATA_DIR}/game"
                    --save-dir "${DOWNPOUR_TEST_DIR}/test_save_${render}" --mods-dir "${DOWNPOUR_TEST_DIR}/test_mods"
                    --config-dir "${DOWNPOUR_TEST_DIR}/test_config_${render}" --log "${DOWNPOUR_TEST_DIR}/test_${render}.log"
                    --mute --no-pause-unfocused --no-streamline ${stop})
        set_tests_properties(${render} PROPERTIES
            SKIP_RETURN_CODE 77 TIMEOUT 180 WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
        if(render MATCHES "^level_") # the level must be there after a number of frames: beside other tests it loads too late
            set_tests_properties(${render} PROPERTIES RUN_SERIAL ON)
        endif()
    endforeach()
endif()
if(DOWNPOUR_FIRST_INSTANCE)

# Dynamic-range presets (audio/dynamic_range.h): portable, no game data needed.
add_executable(DynamicRangeTest audio/dynamic_range_test.cpp audio/dynamic_range.cpp)
add_test(NAME audio_dynamic_range COMMAND DynamicRangeTest)
add_executable(AsfReaderTest audio/asf_reader_test.cpp audio/asf_reader.cpp)
add_test(NAME audio_asf_reader COMMAND AsfReaderTest)

# Pause on focus loss (kernel/game_pause.h): the title's clocks stand still while paused.
add_executable(GamePauseTest kernel/game_pause_test.cpp kernel/game_pause.cpp kernel/log.cpp)
target_include_directories(GamePauseTest PRIVATE kernel)
if(NOT WIN32)
    target_compile_options(GamePauseTest PRIVATE "${DOWNPOUR_HOST_COMPAT}")
endif()
add_test(NAME game_pause_clocks COMMAND GamePauseTest)

# Achievements (kernel/achievements.h): XDBF parsing and the per-profile unlock file, with a
# made-up XDBF built in the test (no game data needed).
add_executable(AchievementsTest kernel/achievements_test.cpp kernel/achievements.cpp kernel/log.cpp)
target_include_directories(AchievementsTest PRIVATE kernel)
if(NOT WIN32)
    target_compile_options(AchievementsTest PRIVATE "${DOWNPOUR_HOST_COMPAT}")
endif()
add_test(NAME achievements COMMAND AchievementsTest)

# asf_audio_levels (tools/asf_audio_levels.cpp): decodes an ASF file's audio stream (.wma, a .wmv's
# audio) with the runtime's WMA decoder and prints its level over time (read-only).
if(NOT TARGET AsfAudioLevels)
    add_executable(AsfAudioLevels tools/asf_audio_levels.cpp audio/asf_reader.cpp audio/wma_stream.cpp kernel/log.cpp)
    target_include_directories(AsfAudioLevels PRIVATE audio kernel)
    target_link_libraries(AsfAudioLevels PRIVATE DOWNPOURFFmpeg)
    if(NOT WIN32)
        target_compile_options(AsfAudioLevels PRIVATE "${DOWNPOUR_HOST_COMPAT}")
    endif()
endif()

# /mods/ loose files (kernel/vfs.h): <mods>\<archive path> wins over the disc; a made-up disc
# and mods folder in a temporary directory (no game data needed).
add_executable(VfsModsTest kernel/vfs_mods_test.cpp kernel/game_archive.cpp kernel/lzx_decoder.cpp kernel/vfs.cpp kernel/log.cpp)
target_compile_definitions(VfsModsTest PRIVATE DOWNPOUR_DISC_ID="host") # vfs.cpp names the default save folder by disc
target_include_directories(VfsModsTest PRIVATE kernel)
if(NOT WIN32)
    target_compile_options(VfsModsTest PRIVATE "${DOWNPOUR_HOST_COMPAT}")
endif()
add_test(NAME vfs_mods COMMAND VfsModsTest)

# The packages' LZX decoder (kernel/lzx_decoder.h), on streams the test writes itself.
add_executable(LzxDecoderTest kernel/lzx_decoder_test.cpp kernel/lzx_decoder.cpp)
target_include_directories(LzxDecoderTest PRIVATE kernel)
if(NOT WIN32)
    target_compile_options(LzxDecoderTest PRIVATE "${DOWNPOUR_HOST_COMPAT}")
endif()
add_test(NAME lzx_decoder COMMAND LzxDecoderTest)

add_executable(GuestMemoryTest kernel/guest_memory_test.cpp)
target_link_libraries(GuestMemoryTest PRIVATE ${DOWNPOUR_T}Kernel)
add_test(NAME guest_memory_views COMMAND GuestMemoryTest)

# Stopping and resuming host threads (kernel/host_os.h).
add_executable(HostThreadsTest kernel/host_threads_test.cpp)
target_link_libraries(HostThreadsTest PRIVATE ${DOWNPOUR_T}Kernel)
add_test(NAME host_threads COMMAND HostThreadsTest)

# The rendering-tier choice (gpu/render_caps.h); no GPU needed.
add_executable(RenderCapsTest gpu/render_caps_test.cpp gpu/render_caps.cpp gpu/dlss5_slot.cpp)
if(NOT WIN32)
    target_compile_options(RenderCapsTest PRIVATE "${DOWNPOUR_HOST_COMPAT}")
endif()
add_test(NAME render_caps COMMAND RenderCapsTest)

endif() # DOWNPOUR_FIRST_INSTANCE
set(DOWNPOUR_SHARED_DONE ON)