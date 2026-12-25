// HLSL -> SPIR-V for the Vulkan backend, with the DirectX Shader Compiler that XenosRecomp ships
// (tools/XenosRecomp/thirdparty/dxc-bin, dxcompiler.dll, or libdxcompiler.so on Linux, copied
// next to the executable at build time; this build of it has the SPIR-V code generator, which
// the Windows SDK's does not).
//
// Register mapping: DXC's default, register(xN, spaceM) -> descriptor set M, binding N, so the
// D3D12 backend's spaces (xenos_shader_common.h: bindless textures t0 space0-2, samplers s0
// space3, constant blocks b0-b3 space4) become sets 0-4. Constant buffers keep D3D12's packing
// (-fvk-use-dx-layout), so the constant data the renderer writes is the same for both backends.
// SV_Position.w in pixel shaders is w, as in D3D (-fvk-use-dx-position-w).
//
// Stage interface: D3D links the vertex shader's outputs to the pixel shader's inputs, and the
// input layout to the vertex shader's inputs, by semantic; Vulkan by location, which DXC numbers
// in declaration order. So vertex and pixel shaders are compiled with their semantics
// (-fspv-reflect), and LinkBySemantic gives every non-system input and output the location of
// its semantic (TEXCOORDn: n; COLORn: 24 + n), then removes the semantics (and the extensions
// that carry them), which drivers need not know. CreatePipeline then places vertex element
// TEXCOORDn at location n.

#include "vulkan_backend.h"
#include "vulkan_common.h"
#include "log.h"
#include "present_shaders.h"

#ifdef _WIN32
#include <objidl.h> // IStream, excluded by WIN32_LEAN_AND_MEAN
#include <dxcapi.h>
#include <wrl/client.h>
#else
#include <dlfcn.h>
#include <filesystem>
#include <dxcapi.h> // with DXC's WinAdapter.h: COM types, IID_PPV_ARGS and CComPtr
#endif

#include <cctype>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
using Microsoft::WRL::ComPtr;
#else
namespace
{
    // WRL's ComPtr is Windows-only; DXC's CComPtr (WinAdapter.h) with the two names used here.
    template <class T> class ComPtr : public CComPtr<T>
    {
    public:
        T* Get() const { return this->p; }
        void Reset() { this->Release(); }
    };
}
#endif

namespace
{
    // One compiler per thread (an IDxcCompiler3 is not to be shared between threads).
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
#ifdef _WIN32
                HMODULE module = LoadLibraryExW(L"dxcompiler.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
                if (module == nullptr)
                    LOG_GPU(ERROR, "Vulkan: dxcompiler.dll not found next to the executable: shaders cannot be compiled");
                else
                    g_create = reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(module, "DxcCreateInstance"));
#else
                std::error_code ec;
                const auto exe_dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
                const std::string path = (exe_dir / "libdxcompiler.so").string();
                void* module = ec ? nullptr : dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
                if (module == nullptr)
                    LOG_GPU(ERROR, "Vulkan: %s could not be loaded (%s): shaders cannot be compiled", path.c_str(),
                            ec ? ec.message().c_str() : dlerror());
                else
                    g_create = reinterpret_cast<DxcCreateInstanceProc>(dlsym(module, "DxcCreateInstance"));
#endif
            }
        }
        if (g_create == nullptr || FAILED(g_create(CLSID_DxcCompiler, IID_PPV_ARGS(&t_compiler))))
        {
            LOG_GPU(ERROR, "Vulkan: DxcCreateInstance failed: shaders cannot be compiled");
            t_compiler.Reset();
            return false;
        }
        return true;
    }

    std::string LiteralString(const std::vector<uint32_t>& words, size_t first, size_t count)
    {
        std::string s;
        for (size_t i = first; i < first + count; ++i)
            for (int b = 0; b < 4; ++b)
            {
                const char c = char((words[i] >> (8 * b)) & 0xFF);
                if (c == '\0')
                    return s;
                s += c;
            }
        return s;
    }

    // SPIR-V opcodes and decorations used below (SPIR-V 1.6 specification).
    constexpr uint32_t kOpExtension = 10, kOpEntryPoint = 15, kOpExecutionMode = 16, kOpCapability = 17, kOpVariable = 59,
                       kOpDecorate = 71, kOpDecorateId = 332, kOpDecorateString = 5632, kOpMemberDecorateString = 5633;
    constexpr uint32_t kDecorationBuiltIn = 11, kDecorationLocation = 30, kDecorationOffset = 35, kDecorationXfbBuffer = 36,
                       kDecorationXfbStride = 37, kDecorationCounterBuffer = 5634, kDecorationUserSemantic = 5635,
                       kDecorationUserType = 5636;
    constexpr uint32_t kBuiltInPosition = 0, kCapabilityTransformFeedback = 53, kExecutionModeXfb = 11;
    constexpr uint32_t kStorageInput = 1, kStorageOutput = 3;

    bool ReadWords(const std::vector<uint8_t>& spirv, std::vector<uint32_t>& words, std::string& error)
    {
        if (spirv.size() % 4 != 0 || spirv.size() < 20)
        {
            error = "SPIR-V of an odd size";
            return false;
        }
        words.resize(spirv.size() / 4);
        std::memcpy(words.data(), spirv.data(), spirv.size());
        if (words[0] != 0x07230203u)
        {
            error = "not SPIR-V (magic number)";
            return false;
        }
        for (size_t i = 5; i < words.size();)
        {
            const uint32_t count = words[i] >> 16;
            if (count == 0 || i + count > words.size())
            {
                error = "malformed SPIR-V instruction";
                return false;
            }
            i += count;
        }
        return true;
    }

    void WriteWords(const std::vector<uint32_t>& words, std::vector<uint8_t>& spirv)
    {
        spirv.assign(reinterpret_cast<const uint8_t*>(words.data()), reinterpret_cast<const uint8_t*>(words.data() + words.size()));
    }

    // A literal string's words (nul-terminated, padded to a word).
    std::vector<uint32_t> StringWords(const char* text)
    {
        const size_t length = std::strlen(text) + 1;
        std::vector<uint32_t> words((length + 3) / 4, 0);
        std::memcpy(words.data(), text, length);
        return words;
    }

    bool LinkBySemantic(std::vector<uint8_t>& spirv, std::string& error)
    {
        std::vector<uint32_t> words;
        if (!ReadWords(spirv, words, error))
            return false;
        std::unordered_map<uint32_t, std::string> semantics;
        std::unordered_map<uint32_t, uint32_t> storage;
        std::unordered_map<uint32_t, size_t> location_word; // id -> its Location literal in out
        std::vector<uint32_t> out(words.begin(), words.begin() + 5);
        for (size_t i = 5; i < words.size();)
        {
            const uint32_t count = words[i] >> 16, op = words[i] & 0xFFFF;
            bool drop = false;
            if (op == kOpExtension)
            {
                const std::string name = LiteralString(words, i + 1, count - 1);
                drop = name == "SPV_GOOGLE_hlsl_functionality1" || name == "SPV_GOOGLE_user_type";
            }
            else if (op == kOpDecorateString && count >= 3)
            {
                if (words[i + 2] == kDecorationUserSemantic)
                    semantics[words[i + 1]] = LiteralString(words, i + 3, count - 3);
                drop = words[i + 2] == kDecorationUserSemantic || words[i + 2] == kDecorationUserType;
            }
            else if (op == kOpMemberDecorateString && count >= 4)
                drop = words[i + 3] == kDecorationUserSemantic || words[i + 3] == kDecorationUserType;
            else if (op == kOpDecorateId && count >= 3)
                drop = words[i + 2] == kDecorationCounterBuffer;
            else if (op == kOpDecorate && count >= 4 && words[i + 2] == kDecorationLocation)
                location_word[words[i + 1]] = out.size() + 3;
            else if (op == kOpVariable && count >= 4)
                storage[words[i + 2]] = words[i + 3];
            if (!drop)
                out.insert(out.end(), words.begin() + std::ptrdiff_t(i), words.begin() + std::ptrdiff_t(i + count));
            i += count;
        }
        for (const auto& [id, word] : location_word)
        {
            const auto st = storage.find(id);
            const auto se = semantics.find(id);
            if (st == storage.end() || (st->second != kStorageInput && st->second != kStorageOutput) || se == semantics.end())
                continue;
            std::string name = se->second;
            for (char& c : name)
                c = char(std::toupper(static_cast<unsigned char>(c)));
            if (name.rfind("SV_", 0) == 0)
                continue;
            size_t digits = name.size();
            while (digits > 0 && std::isdigit(static_cast<unsigned char>(name[digits - 1])))
                --digits;
            const uint32_t index = digits < name.size() ? uint32_t(std::stoul(name.substr(digits))) : 0;
            name.resize(digits);
            if (name == "TEXCOORD" && index < 24)
                out[word] = index;
            else if (name == "COLOR" && index < 4)
                out[word] = 24 + index;
            else
            {
                error = "semantic " + se->second + " has no Vulkan location (vulkan_shader_compiler.cpp)";
                return false;
            }
        }
        WriteWords(out, spirv);
        return true;
    }
}

bool Rhi::Vulkan::AddTransformFeedback(std::vector<uint8_t>& spirv, uint32_t stride, std::string& error)
{
    std::vector<uint32_t> words;
    if (!ReadWords(spirv, words, error))
        return false;
    std::unordered_map<uint32_t, uint32_t> storage, location;
    std::vector<uint32_t> builtin_position;
    for (size_t i = 5; i < words.size(); i += words[i] >> 16)
    {
        const uint32_t count = words[i] >> 16, op = words[i] & 0xFFFF;
        if (op == kOpVariable && count >= 4)
            storage[words[i + 2]] = words[i + 3];
        else if (op == kOpDecorate && count >= 4 && words[i + 2] == kDecorationBuiltIn && words[i + 3] == kBuiltInPosition)
            builtin_position.push_back(words[i + 1]);
        else if (op == kOpDecorate && count >= 4 && words[i + 2] == kDecorationLocation)
            location[words[i + 1]] = words[i + 3];
    }
    auto is_output = [&](uint32_t id) {
        const auto it = storage.find(id);
        return it != storage.end() && it->second == kStorageOutput;
    };
    uint32_t position = 0, texcoord = 0;
    for (uint32_t id : builtin_position)
        if (is_output(id))
            position = id;
    for (const auto& [id, n] : location)
        if (n == 0 && is_output(id))
            texcoord = id;
    if (position == 0)
    {
        error = "the capture shader writes no position";
        return false;
    }
    std::vector<uint32_t> decorations;
    for (const auto& [id, offset] : {std::pair{position, 0u}, std::pair{texcoord, 16u}})
    {
        if (id == 0)
            continue; // no TEXCOORD0: its 16 bytes are left as they are
        const uint32_t d[] = {(4u << 16) | kOpDecorate, id, kDecorationXfbBuffer, 0,
                              (4u << 16) | kOpDecorate, id, kDecorationXfbStride, stride,
                              (4u << 16) | kOpDecorate, id, kDecorationOffset, offset};
        decorations.insert(decorations.end(), std::begin(d), std::end(d));
    }
    std::vector<uint32_t> out(words.begin(), words.begin() + 5);
    bool capability = false, mode = false, decorated = false;
    for (size_t i = 5; i < words.size(); i += words[i] >> 16)
    {
        const uint32_t count = words[i] >> 16, op = words[i] & 0xFFFF;
        if (!decorated && (op == kOpDecorate || op == kOpDecorateId || op == kOpDecorateString))
        {
            out.insert(out.end(), decorations.begin(), decorations.end()); // the annotation section
            decorated = true;
        }
        out.insert(out.end(), words.begin() + std::ptrdiff_t(i), words.begin() + std::ptrdiff_t(i + count));
        if (!capability && op == kOpCapability)
        {
            out.insert(out.end(), {(2u << 16) | kOpCapability, kCapabilityTransformFeedback});
            capability = true;
        }
        else if (!mode && op == kOpEntryPoint && count >= 3)
        {
            out.insert(out.end(), {(3u << 16) | kOpExecutionMode, words[i + 2], kExecutionModeXfb});
            mode = true;
        }
    }
    if (!capability || !mode || !decorated)
    {
        error = "the capture shader's SPIR-V has no capability, entry point or decoration section";
        return false;
    }
    WriteWords(out, spirv);
    return true;
}

bool Rhi::Vulkan::UnknownStorageFormats(std::vector<uint8_t>& spirv, std::string& error)
{
    constexpr uint32_t kOpUndef = 1, kOpName = 5, kOpTypeImage = 25, kOpTypeSampledImage = 27, kOpTypeArray = 28,
                       kOpTypeRuntimeArray = 29, kOpTypePointer = 32, kOpTypeFunction = 33, kOpFunction = 54,
                       kOpFunctionParameter = 55, kOpFunctionCall = 57, kOpLoad = 61, kOpCompositeExtract = 81, kOpCopyObject = 83,
                       kOpSelect = 169, kOpPhi = 245;
    constexpr uint32_t kCapabilityReadWithoutFormat = 55, kCapabilityWriteWithoutFormat = 56;
    std::vector<uint32_t> words;
    if (!ReadWords(spirv, words, error))
        return false;
    // Storage images (Sampled = 2) to the Unknown format; image types that become alike merge
    // into the first (SPIR-V allows no two non-aggregate types with the same operands).
    std::map<std::vector<uint32_t>, uint32_t> images;
    std::unordered_map<uint32_t, uint32_t> merged;
    std::unordered_set<uint32_t> capabilities;
    bool changed = false;
    for (size_t i = 5; i < words.size(); i += words[i] >> 16)
    {
        const uint32_t count = words[i] >> 16, op = words[i] & 0xFFFF;
        if (op == kOpCapability && count >= 2)
            capabilities.insert(words[i + 1]);
        if (op != kOpTypeImage || count < 9)
            continue;
        if (words[i + 7] == 2 && words[i + 8] != 0)
        {
            words[i + 8] = 0;
            changed = true;
        }
        std::vector<uint32_t> key(words.begin() + std::ptrdiff_t(i + 2), words.begin() + std::ptrdiff_t(i + count));
        const auto [it, made] = images.try_emplace(key, words[i + 1]);
        if (!made)
            merged[words[i + 1]] = it->second;
    }
    if (!changed)
        return true;
    auto remap = [&](uint32_t& id) {
        if (const auto it = merged.find(id); it != merged.end())
            id = it->second;
    };
    std::vector<uint32_t> out(words.begin(), words.begin() + 5);
    bool added = false;
    for (size_t i = 5; i < words.size(); i += words[i] >> 16)
    {
        const uint32_t count = words[i] >> 16, op = words[i] & 0xFFFF;
        if (op == kOpTypeImage && merged.count(words[i + 1]) != 0)
            continue; // merged into an earlier one
        std::vector<uint32_t> inst(words.begin() + std::ptrdiff_t(i), words.begin() + std::ptrdiff_t(i + count));
        switch (op)
        {
        case kOpName: remap(inst[1]); break;
        case kOpTypePointer: if (count >= 4) remap(inst[3]); break;
        case kOpTypeSampledImage:
        case kOpTypeArray:
        case kOpTypeRuntimeArray: if (count >= 3) remap(inst[2]); break;
        case kOpTypeFunction:
            for (size_t w = 2; w < inst.size(); ++w)
                remap(inst[w]);
            break;
        case kOpUndef: case kOpFunction: case kOpFunctionParameter: case kOpFunctionCall: case kOpLoad: case kOpCompositeExtract:
        case kOpCopyObject: case kOpSelect: case kOpPhi:
            if (count >= 2)
                remap(inst[1]); // the result type
            break;
        default: break;
        }
        out.insert(out.end(), inst.begin(), inst.end());
        if (!added && op == kOpCapability)
        {
            for (uint32_t c : {kCapabilityReadWithoutFormat, kCapabilityWriteWithoutFormat})
                if (capabilities.count(c) == 0)
                    out.insert(out.end(), {(2u << 16) | kOpCapability, c});
            added = true;
        }
    }
    WriteWords(out, spirv);
    return true;
}

bool Rhi::Vulkan::RenameExtension(std::vector<uint8_t>& spirv, const char* from, const char* to)
{
    std::vector<uint32_t> words;
    std::string error;
    if (!ReadWords(spirv, words, error))
        return false;
    std::vector<uint32_t> out(words.begin(), words.begin() + 5);
    bool found = false;
    for (size_t i = 5; i < words.size(); i += words[i] >> 16)
    {
        const uint32_t count = words[i] >> 16, op = words[i] & 0xFFFF;
        if (op == kOpExtension && LiteralString(words, i + 1, count - 1) == from)
        {
            const std::vector<uint32_t> name = StringWords(to);
            out.push_back((uint32_t(name.size() + 1) << 16) | kOpExtension);
            out.insert(out.end(), name.begin(), name.end());
            found = true;
            continue;
        }
        out.insert(out.end(), words.begin() + std::ptrdiff_t(i), words.begin() + std::ptrdiff_t(i + count));
    }
    if (found)
        WriteWords(out, spirv);
    return found;
}

bool Rhi::Vulkan::CompileSpirv(const std::string& hlsl, const wchar_t* profile, std::vector<uint8_t>& spirv, std::string& error,
                               const std::vector<std::wstring>& extra)
{
    spirv.clear();
    if (!LoadCompiler())
    {
        error = "no shader compiler";
        return false;
    }
    // XenosRecomp gives some vertex inputs fixed [[vk::location(n)]] attributes (UnleashedRecomp's
    // table, only for the usages it lists; DXC refuses a shader where only some inputs have
    // one). Locations are assigned from the semantics instead (LinkBySemantic, after the
    // compile), so the attributes are dropped here.
    std::string text = hlsl;
    for (size_t at = text.find("[[vk::location("); at != std::string::npos; at = text.find("[[vk::location(", at))
    {
        const size_t end = text.find(")]]", at);
        if (end == std::string::npos)
            break;
        text.erase(at, end + 3 - at);
    }
    DxcBuffer source{};
    source.Ptr = text.data();
    source.Size = text.size();
    source.Encoding = DXC_CP_UTF8;
    const std::wstring target = std::wstring(L"-T ") + profile;
    const bool graphics = profile[0] == L'v' || profile[0] == L'p';
    std::vector<const wchar_t*> args = {
        target.c_str(),
        L"-HV 2021",
        L"-spirv",
        L"-fspv-target-env=vulkan1.3",
        L"-fvk-use-dx-layout",
        L"-fvk-use-dx-position-w",
        L"-Wno-ignored-attributes",
    }; // (-Qstrip_reflect and -Qstrip_debug are D3D-only: SPIR-V output carries no reflection blob)
    if (graphics)
        args.push_back(L"-fspv-reflect"); // the semantics, for LinkBySemantic
    for (const std::wstring& a : extra)
        args.push_back(a.c_str());
    ComPtr<IDxcResult> result;
    if (FAILED(t_compiler->Compile(&source, args.data(), UINT(args.size()), nullptr, IID_PPV_ARGS(&result))))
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
        error = "no SPIR-V output";
        return false;
    }
    const auto* p = static_cast<const uint8_t*>(object->GetBufferPointer());
    spirv.assign(p, p + object->GetBufferSize());
    return !graphics || LinkBySemantic(spirv, error);
}

bool Rhi::CompileVulkanPresentShaders(std::string& error, bool& built)
{
    built = true;
    using namespace Rhi::PresentShaders;
    const std::string common = kBlitCommon;
    std::vector<uint8_t> spirv;
    return Rhi::Vulkan::CompileSpirv(common + kBlitVertex, L"vs_6_0", spirv, error) &&
           Rhi::Vulkan::CompileSpirv(common + kBlitPixel, L"ps_6_0", spirv, error) &&
           Rhi::Vulkan::CompileSpirv(common + kPq + kBlitPixelHdr, L"ps_6_0", spirv, error) &&
           Rhi::Vulkan::CompileSpirv(common + kOverlayPixel, L"ps_6_0", spirv, error) &&
           Rhi::Vulkan::CompileSpirv(common + kPq + kOverlayPixelHdr, L"ps_6_0", spirv, error);
}
