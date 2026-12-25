// NVIDIA Neural Radiance Cache (NRC SDK v0.16.0.0) in the D3D12 backend (d3d12_upscalers.h,
// Rhi::RadianceCache). The SDK (runtime/thirdparty/nrc, tools/fetch_sdks.py; NVIDIA RTX SDKs
// License) ships NRC_D3D12.dll with the CUDA runtime and NVRTC DLLs it uses, all copied next
// to the executable; NRC_D3D12.dll is delay-loaded, so the game starts without it and the
// cache reports itself unavailable. The network runs on CUDA through D3D12 interop: no
// shader model 6.10 is needed, but an NVIDIA GPU is.

#include "d3d12_upscalers.h"

#include "log.h"

#if defined(DOWNPOUR_HAS_NRC)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOGDI
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#endif
#include <windows.h>

#include <NrcD3d12.h>

#include <cstring>
#include <filesystem>
#endif

namespace Rhi::D3D12
{
#if defined(DOWNPOUR_HAS_NRC)
    namespace
    {
        static_assert(sizeof(NrcConstants) == kRadianceCacheConstantsBytes, "NrcConstants size");

        void NrcLog(const char* message, nrc::LogLevel level)
        {
            std::string text = message;
            while (!text.empty() && (text.back() == '\n' || text.back() == ' '))
                text.pop_back();
            if (level >= nrc::LogLevel::Error)
                LOG_GPU(ERROR, "NRC: %s", text.c_str());
            else if (level == nrc::LogLevel::Warning)
                LOG_GPU(WARN, "NRC: %s", text.c_str());
            else if (level == nrc::LogLevel::Info)
                LOG_GPU(INFO, "NRC: %s", text.c_str());
        }

        const char* StatusName(nrc::Status s)
        {
            switch (s)
            {
            case nrc::Status::OK: return "OK";
            case nrc::Status::SDKVersionMismatch: return "SDK version mismatch";
            case nrc::Status::AlreadyInitialized: return "already initialised";
            case nrc::Status::SDKNotInitialized: return "not initialised";
            case nrc::Status::InternalError: return "internal error";
            case nrc::Status::MemoryNotProvided: return "memory not provided";
            case nrc::Status::OutOfMemory: return "out of memory";
            case nrc::Status::AllocationFailed: return "allocation failed";
            case nrc::Status::ErrorParsingJSON: return "JSON error";
            case nrc::Status::WrongParameter: return "wrong parameter";
            case nrc::Status::UnsupportedDriver: return "the driver is not supported";
            case nrc::Status::UnsupportedHardware: return "the GPU is not supported";
            }
            return "unknown status";
        }

        constexpr nrc::BufferIdx kShaderBuffers[6] = {nrc::BufferIdx::QueryPathInfo, nrc::BufferIdx::TrainingPathInfo,
                                                      nrc::BufferIdx::TrainingPathVertices, nrc::BufferIdx::QueryRadianceParams,
                                                      nrc::BufferIdx::Counter, nrc::BufferIdx::QueryRadiance};

        class NrcCache final : public RadianceCacheBackend
        {
        public:
            ~NrcCache() override
            {
                if (m_context != nullptr)
                    nrc::d3d12::Context::Destroy(*m_context);
                nrc::d3d12::Shutdown();
            }

            bool Init(ID3D12Device5* device, std::string& error)
            {
                // The CUDA runtime DLLs it loads are next to the executable.
                wchar_t exe[MAX_PATH] = {};
                GetModuleFileNameW(nullptr, exe, MAX_PATH);
                m_deps = std::filesystem::path(exe).parent_path().wstring();
                nrc::GlobalSettings gs;
                gs.loggerFn = NrcLog;
                gs.depsDirectoryPath = m_deps.c_str();
                gs.maxNumFramesInFlight = 3;
                nrc::Status s = nrc::d3d12::Initialize(gs);
                if (s != nrc::Status::OK)
                {
                    error = std::string("NRC did not start: ") + StatusName(s);
                    return false;
                }
                s = nrc::d3d12::Context::Create(device, m_context);
                if (s != nrc::Status::OK || m_context == nullptr)
                {
                    error = std::string("NRC context: ") + StatusName(s);
                    m_context = nullptr;
                    return false;
                }
                return true;
            }

            const std::string& Name() const override { return m_name; }

            bool Configure(const RadianceCacheSettings& settings, ID3D12CommandQueue* queue) override
            {
                nrc::ContextSettings cs;
                cs.learnIrradiance = false;
                cs.includeDirectLighting = settings.include_direct;
                cs.requestReset = settings.reset;
                cs.sceneBoundsMin = {settings.bounds_min[0], settings.bounds_min[1], settings.bounds_min[2]};
                cs.sceneBoundsMax = {settings.bounds_max[0], settings.bounds_max[1], settings.bounds_max[2]};
                cs.smallestResolvableFeatureSize = settings.feature_size;
                cs.frameDimensions = {settings.width, settings.height};
                cs.trainingDimensions = nrc::ComputeIdealTrainingDimensions(cs.frameDimensions, 0);
                cs.samplesPerPixel = 1;
                cs.maxPathVertices = settings.max_path_vertices;
                if (m_configured && cs == m_settings && !settings.reset)
                    return true;
                // The SDK reallocates its buffers: the last frame is closed first.
                if (m_frame_open)
                    m_context->EndFrame(queue);
                m_frame_open = false;
                const nrc::Status s = m_context->Configure(cs);
                if (s != nrc::Status::OK)
                {
                    LOG_GPU(ERROR, "NRC: Configure failed: %s", StatusName(s));
                    m_configured = false;
                    return false;
                }
                cs.requestReset = false;
                m_settings = cs;
                m_configured = true;
                m_generation++;
                m_frame_open = false;
                return true;
            }

            void TrainingSize(uint32_t& width, uint32_t& height) const override
            {
                width = m_settings.trainingDimensions.x;
                height = m_settings.trainingDimensions.y;
            }

            bool BeginFrame(ID3D12GraphicsCommandList4* list, ID3D12CommandQueue* queue, float max_radiance) override
            {
                if (!m_configured)
                    return false;
                if (m_frame_open)
                    m_context->EndFrame(queue);
                nrc::FrameSettings fs;
                fs.maxExpectedAverageRadianceValue = max_radiance;
                m_frame = fs;
                const nrc::Status s = m_context->BeginFrame(list, fs);
                m_frame_open = s == nrc::Status::OK;
                if (!m_frame_open)
                    LOG_GPU(ERROR, "NRC: BeginFrame failed: %s", StatusName(s));
                return m_frame_open;
            }

            void EndFrame(ID3D12CommandQueue* queue) override
            {
                if (!m_frame_open)
                    return;
                m_context->EndFrame(queue);
                m_frame_open = false;
            }

            void Constants(void* out) const override
            {
                NrcConstants c{};
                if (m_configured)
                    m_context->PopulateShaderConstants(c);
                std::memcpy(out, &c, sizeof(c));
            }

            ID3D12Resource* ShaderBuffer(uint32_t index, uint64_t& size) const override
            {
                size = 0;
                if (!m_configured || index >= 6)
                    return nullptr;
                const nrc::d3d12::Buffers* b = m_context->GetBuffers();
                if (b == nullptr)
                    return nullptr;
                const nrc::d3d12::BufferInfo& info = (*b)[kShaderBuffers[index]];
                size = info.allocatedSize;
                return info.resource;
            }

            uint64_t Generation() const override { return m_generation; }

            bool QueryAndTrain(ID3D12GraphicsCommandList4* list) override
            {
                if (!m_frame_open)
                    return false;
                const nrc::Status s = m_context->QueryAndTrain(list, nullptr);
                if (s != nrc::Status::OK)
                {
                    LOG_GPU(ERROR, "NRC: QueryAndTrain failed: %s", StatusName(s));
                    return false;
                }
                return true;
            }

        private:
            std::string m_name = "NVIDIA Neural Radiance Cache 0.16";
            std::wstring m_deps;
            nrc::d3d12::Context* m_context = nullptr;
            nrc::ContextSettings m_settings;
            nrc::FrameSettings m_frame;
            bool m_configured = false, m_frame_open = false;
            uint64_t m_generation = 0;
        };
    }

    std::unique_ptr<RadianceCacheBackend> CreateNrcRadianceCache(ID3D12Device5* device, std::string& error)
    {
        if (device == nullptr)
        {
            error = "no DXR device";
            return nullptr;
        }
        // NRC_D3D12.dll is delay-loaded: look for it (and what it loads) first, so a missing
        // file is a message rather than a delay-load fault.
        HMODULE module = LoadLibraryExW(L"NRC_D3D12.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (module == nullptr)
        {
            error = "NRC_D3D12.dll (or the CUDA runtime it needs) is not next to the executable (run tools/fetch_sdks.py)";
            return nullptr;
        }
        auto cache = std::make_unique<NrcCache>();
        if (!cache->Init(device, error))
            return nullptr;
        return cache;
    }
#else
    std::unique_ptr<RadianceCacheBackend> CreateNrcRadianceCache(ID3D12Device5* device, std::string& error)
    {
        (void)device;
        error = "this build has no NRC SDK (run tools/fetch_sdks.py)";
        return nullptr;
    }
#endif
}
