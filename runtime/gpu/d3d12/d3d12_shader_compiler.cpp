// HLSL -> DXIL for the D3D12 backend, with the DirectX Shader Compiler that XenosRecomp ships
// (tools/XenosRecomp/thirdparty/dxc-bin, Microsoft-signed dxcompiler.dll and dxil.dll, copied
// next to the executable at build time). dxil.dll signs the output, which D3D12 requires.
// Options as XenosRecomp's own DXIL build (dxc_compiler.cpp), minus the library target.

#include "d3d12_backend.h"
#include "log.h"

#include <mutex>
#include <string>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <windows.h>
#include <objidl.h> // IStream, excluded by WIN32_LEAN_AND_MEAN
#include <dxcapi.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace
{
    // One compiler per thread (an IDxcCompiler3 is not to be shared between threads), so the
    // render thread and the launch-time shader prebuild (shader_prebuild.h) compile at once.
    std::mutex g_mutex; // guards loading the DLL
    bool g_tried = false;
    DxcCreateInstanceProc g_create = nullptr;
    thread_local ComPtr<IDxcCompiler3> t_compiler;

    bool LoadCompiler()
    {
        if (t_compiler != nullptr)
            return true;
        {
            std::lock_guard lock(g_mutex);
            if (!g_tried)
            {
                g_tried = true;
                HMODULE module = LoadLibraryExW(L"dxcompiler.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
                if (module == nullptr)
                    LOG_GPU(ERROR, "dxcompiler.dll not found next to the executable: shaders cannot be compiled");
                else
                    g_create = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(module, "DxcCreateInstance"));
            }
        }
        if (g_create == nullptr || FAILED(g_create(CLSID_DxcCompiler, IID_PPV_ARGS(&t_compiler))))
        {
            LOG_GPU(ERROR, "DxcCreateInstance failed: shaders cannot be compiled");
            t_compiler.Reset();
            return false;
        }
        return true;
    }
}

bool Rhi::CompileD3D12Shader(const std::string& hlsl, bool pixel, std::vector<uint8_t>& bytecode, std::string& error, bool sm65)
{
    return CompileD3D12ShaderProfile(hlsl, pixel ? (sm65 ? L"ps_6_5" : L"ps_6_0") : (sm65 ? L"vs_6_5" : L"vs_6_0"), bytecode, error);
}

bool Rhi::CompileD3D12ShaderProfile(const std::string& hlsl, const wchar_t* profile, std::vector<uint8_t>& bytecode,
                                    std::string& error)
{
    bytecode.clear();
    if (!LoadCompiler())
    {
        error = "no shader compiler";
        return false;
    }
    DxcBuffer source{};
    source.Ptr = hlsl.data();
    source.Size = hlsl.size();
    source.Encoding = DXC_CP_UTF8;
    const std::wstring target = std::wstring(L"-T ") + profile;
    // Shader model 6.10 (the LinAlg matrix API's half-precision matrices) needs 16-bit types,
    // as does a shader that asks for them (the NRC SDK's HLSL, runtime/rt/rt_nrc.cpp).
    const bool sm610 = std::wstring(profile).ends_with(L"_6_10") || hlsl.find("#define DOWNPOUR_16BIT_TYPES") != std::string::npos;
    const wchar_t* args[] = {
        target.c_str(),
        L"-HV 2021",
        L"-all-resources-bound",
        L"-Wno-ignored-attributes",
        L"-Qstrip_reflect",
        L"-Qstrip_debug",
        L"-enable-16bit-types",
    };
    const UINT count = UINT(std::size(args)) - (sm610 ? 0 : 1);
    ComPtr<IDxcResult> result;
    if (FAILED(t_compiler->Compile(&source, args, count, nullptr, IID_PPV_ARGS(&result))))
    {
        error = "IDxcCompiler3::Compile failed";
        return false;
    }
    HRESULT status = E_FAIL;
    result->GetStatus(&status);
    if (FAILED(status))
    {
        ComPtr<IDxcBlobUtf8> errors;
        if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr)) && errors != nullptr)
            error.assign(errors->GetStringPointer(), errors->GetStringLength());
        else
            error = "compilation failed";
        return false;
    }
    ComPtr<IDxcBlob> object;
    if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&object), nullptr)) || object == nullptr)
    {
        error = "no DXIL output";
        return false;
    }
    const auto* p = static_cast<const uint8_t*>(object->GetBufferPointer());
    bytecode.assign(p, p + object->GetBufferSize());
    return true;
}
