#pragma once
// Whether the DLL at path carries valid Windows and NVIDIA signatures (Streamline's
// sl::security::verifyEmbeddedSignature; streamline_signature.cpp). Streamline's guide asks for
// the check on sl.interposer.dll, by full path, before it is loaded.

namespace Rhi
{
    bool StreamlineSigned(const wchar_t* path);
}
