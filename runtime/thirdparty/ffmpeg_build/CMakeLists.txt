# FFmpeg (LGPL 2.1+), submodule runtime/thirdparty/FFmpeg pinned to release n9.1.
#
# Only libavutil + libavcodec with the XMA1/XMA2/WMA Pro decoders are built, as Xenia does
# for its XMA decoder, and WMA 2 and Windows Media Video 9 (WMV3) for films. FFmpeg's own build is configure + make; instead, configure was run
# once (configure.cmd here) and its outputs are kept in config/: config.h,
# config_components.h, libavutil/avconfig.h, libavcodec/{codec,parser,bsf}_list.c, plus
# libavutil/ffversion.h. sources.cmake is the object list FFmpeg's Makefiles select for that
# configuration, written by gen_sources.py. Re-run both after moving the submodule.
#
# Linked statically and unmodified, as the LGPL allows; see docs/third-party-licenses.md.

set(FFMPEG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../FFmpeg")
include("${CMAKE_CURRENT_SOURCE_DIR}/sources.cmake")

list(TRANSFORM FFMPEG_LIBAVUTIL_SOURCES PREPEND "${FFMPEG_DIR}/")
list(TRANSFORM FFMPEG_LIBAVCODEC_SOURCES PREPEND "${FFMPEG_DIR}/")

if(NOT WIN32)
    # libavcodec/file_open.c only wraps libavutil's file_open on Windows DLL builds.
    list(FILTER FFMPEG_LIBAVCODEC_SOURCES EXCLUDE REGEX "libavcodec/file_open\\.c$")
endif()

add_library(DOWNPOURFFmpeg STATIC ${FFMPEG_LIBAVUTIL_SOURCES} ${FFMPEG_LIBAVCODEC_SOURCES})
# config/ first: it supplies config.h and the generated files FFmpeg's sources include.
target_include_directories(DOWNPOURFFmpeg BEFORE PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${FFMPEG_DIR}"
    "${FFMPEG_DIR}/compat/stdbit")
if(NOT WIN32)
    # Linux: the config.h FFmpeg's configure wrote for --target-os=linux with the same options
    # (pthreads, posix_memalign, unistd.h); every other generated file is identical.
    target_include_directories(DOWNPOURFFmpeg BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/config-linux")
endif()
target_include_directories(DOWNPOURFFmpeg SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${FFMPEG_DIR}")
# The CPPFLAGS configure chose (ffbuild/config.mak), plus HAVE_AV_CONFIG_H as FFmpeg's
# Makefiles pass it to every library source.
target_compile_definitions(DOWNPOURFFmpeg PRIVATE
    HAVE_AV_CONFIG_H _ISOC11_SOURCE _FILE_OFFSET_BITS=64 _LARGEFILE_SOURCE WIN32_LEAN_AND_MEAN
    _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS PIC)
# Third-party code: built with FFmpeg's own language level and without our warning set.
set_target_properties(DOWNPOURFFmpeg PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)
target_compile_options(DOWNPOURFFmpeg PRIVATE -w $<$<STREQUAL:${CMAKE_C_COMPILER_FRONTEND_VARIANT},MSVC>:/utf-8>)
if(WIN32)
    target_link_libraries(DOWNPOURFFmpeg PUBLIC bcrypt user32 ole32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(DOWNPOURFFmpeg PUBLIC Threads::Threads m)
endif()
