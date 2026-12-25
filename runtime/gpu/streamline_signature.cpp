// The one definition of Streamline's signature check (sl_security.h defines its functions in
// the header, so exactly one file in the program may include it), for both backends'
// Streamline code (d3d12_streamline.cpp, vulkan_streamline.cpp): streamline_signature.h.

#include "streamline_signature.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <sl_security.h>

bool Rhi::StreamlineSigned(const wchar_t* path) { return sl::security::verifyEmbeddedSignature(path); }
