cmake_minimum_required(VERSION 3.25)

project(DOWNPOURRecomp LANGUAGES C CXX)

# The titles: id | CMake name | window title | disc (source/<disc>/) | xex stem. The shared runtime
# is built per title (runtime/CMakeLists.txt); this port has one.
set(DOWNPOUR_TITLES
    "downpour|Downpour|Silent Hill: Downpour|downpour|default")
option(DOWNPOUR_BUILD_DOWNPOUR "Build the game (needs recomp/downpour/generated)" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(WARNING "This project is developed with clang; other compilers are untested.")
endif()

option(DOWNPOUR_BUILD_TOOLS "Build XenonRecomp / XenonAnalyse from tools/XenonRecomp" OFF)
# D3D12 is Windows-only; Vulkan is the backend elsewhere (Linux, Steam Deck; Phase 6). The
# Vulkan backend is always built (with its headers fetched by tools/fetch_sdks.py; without them
# only its entry point, which says so).
if(WIN32)
    set(DOWNPOUR_D3D12_DEFAULT ON)
else()
    set(DOWNPOUR_D3D12_DEFAULT OFF)
endif()
option(DOWNPOUR_RHI_D3D12 "Build the D3D12 RHI backend (primary, Windows)" ${DOWNPOUR_D3D12_DEFAULT})
if(DOWNPOUR_RHI_D3D12 AND NOT WIN32)
    message(FATAL_ERROR "DOWNPOUR_RHI_D3D12 needs Windows: configure with -DDOWNPOUR_RHI_D3D12=OFF")
endif()
# Host-only: the runtime libraries, the renderer and the unit tests without the recompiled game
# code (recomp/generated is local, translated game code, never committed). On when that code is
# not there; can be forced on to check the path where it is.
option(DOWNPOUR_HOST_ONLY "Build without the recompiled game code (runtime libraries and unit tests only)" OFF)
# Where the local game data and the recompiled code are (never committed). The defaults are the
# repository's own git-ignored folders; the launcher (Phase 7) points them at its build folder.
set(DOWNPOUR_SOURCE_ROOT "${PROJECT_SOURCE_DIR}/source" CACHE PATH
    "Local game data: <game>/default_unpacked.xex and <game>/game/ (never committed)")
set(DOWNPOUR_RECOMP_ROOT "${PROJECT_SOURCE_DIR}/recomp" CACHE PATH
    "Parent of each title's XenonRecomp output, <game>/generated/ (never committed)")

if(DOWNPOUR_BUILD_TOOLS)
    add_subdirectory(tools/XenonRecomp)
endif()

enable_testing()

# Recompiled game code (recomp/<game>/generated, local only) -> <Name>RecompLib static libraries
if(NOT DOWNPOUR_HOST_ONLY)
    add_subdirectory(recomp)
endif()

# Shared runtime (one instance per title, see runtime/CMakeLists.txt).
add_subdirectory(runtime)

# The game as ordinary C++ (Phase 8, native/README.md).
add_subdirectory(native)
