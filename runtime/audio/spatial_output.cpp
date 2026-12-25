#include "spatial_output.h"

#include "log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <spatialaudioclient.h>
#include <wrl/client.h>
#undef ERROR // wingdi.h; clashes with the log severity

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace Audio
{
    namespace
    {
        constexpr uint32_t kChannels = Kernel::kAudioFrameChannels;
        constexpr uint32_t kFrameSamples = Kernel::kAudioFrameSamples;
        // Ring capacity in render-driver frames; more than any queue depth the driver asks for.
        constexpr uint32_t kRingFrames = 32;
        constexpr uint32_t kRingSamples = kRingFrames * kFrameSamples;

        // One static object per channel of the render-driver frame (FL, FR, FC, LFE, BL, BR).
        constexpr std::array<AudioObjectType, kChannels> kObjectTypes = {
            AudioObjectType_FrontLeft,   AudioObjectType_FrontRight, AudioObjectType_FrontCenter,
            AudioObjectType_LowFrequency, AudioObjectType_BackLeft,  AudioObjectType_BackRight,
        };

        WAVEFORMATEX ObjectFormat()
        {
            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            format.nChannels = 1;
            format.nSamplesPerSec = Kernel::kAudioSampleRate;
            format.wBitsPerSample = 32;
            format.nBlockAlign = 4;
            format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
            format.cbSize = 0;
            return format;
        }

        unsigned Hr(HRESULT hr)
        {
            return static_cast<unsigned>(hr);
        }
    }

    struct SpatialOutput::Impl
    {
        bool require_spatial_format = false;
        WAVEFORMATEX format = ObjectFormat();
        HANDLE event = nullptr;
        std::thread thread;
        std::atomic<bool> running{false};

        // Owned by the render thread.
        ComPtr<ISpatialAudioClient> client;
        ComPtr<ISpatialAudioObjectRenderStream> stream;
        std::array<ComPtr<ISpatialAudioObject>, kChannels> objects;

        // Interleaved sample ring, shared with Submit/WaitForSpace.
        std::mutex mutex;
        std::condition_variable cv;
        std::vector<float> ring = std::vector<float>(static_cast<size_t>(kRingSamples) * kChannels);
        uint32_t read_pos = 0, count = 0; // in samples (one sample = kChannels floats)
        bool started = false;             // first frame submitted (underruns before it are expected)
        uint64_t submitted = 0, dropped = 0, underrun_samples = 0, reopens = 0;

        uint32_t QueuedFrames() const
        {
            return (count + kFrameSamples - 1) / kFrameSamples;
        }

        void Close()
        {
            if (stream)
                stream->Stop();
            for (auto& object : objects)
                object.Reset();
            stream.Reset();
            client.Reset();
        }

        // Activates the client and a static-bed stream on the current default render device.
        bool Open(bool log_failures)
        {
            Close();
            ComPtr<IMMDeviceEnumerator> enumerator;
            HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                          IID_PPV_ARGS(&enumerator));
            ComPtr<IMMDevice> device;
            if (SUCCEEDED(hr))
                hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
            if (FAILED(hr))
            {
                if (log_failures)
                    LOG_AUDIO(WARN, "Spatial audio: no default render device (0x%08X)", Hr(hr));
                return false;
            }
            hr = device->Activate(__uuidof(ISpatialAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                  reinterpret_cast<void**>(client.GetAddressOf()));
            if (FAILED(hr))
            {
                if (log_failures)
                    LOG_AUDIO(WARN, "Spatial audio: ISpatialAudioClient unavailable (0x%08X)", Hr(hr));
                return false;
            }
            UINT32 max_dynamic = 0;
            client->GetMaxDynamicObjectCount(&max_dynamic);
            AudioObjectType native_mask = AudioObjectType_None;
            client->GetNativeStaticObjectTypeMask(&native_mask);
            if (require_spatial_format && max_dynamic == 0)
            {
                if (log_failures)
                    LOG_AUDIO(INFO, "Spatial audio: no spatial format (Windows Sonic, Dolby Atmos, DTS:X) is on for "
                                    "the output device");
                client.Reset();
                return false;
            }
            hr = client->IsAudioObjectFormatSupported(&format);
            if (FAILED(hr))
            {
                if (log_failures)
                    LOG_AUDIO(WARN, "Spatial audio: mono float 48 kHz objects not supported (0x%08X)", Hr(hr));
                client.Reset();
                return false;
            }

            AudioObjectType mask = AudioObjectType_None;
            for (AudioObjectType type : kObjectTypes)
                mask |= type;
            SpatialAudioObjectRenderStreamActivationParams params{};
            params.ObjectFormat = &format;
            params.StaticObjectTypeMask = mask;
            params.MinDynamicObjectCount = 0;
            params.MaxDynamicObjectCount = 0;
            params.Category = AudioCategory_GameEffects;
            params.EventHandle = event;
            params.NotifyObject = nullptr;
            PROPVARIANT activation;
            PropVariantInit(&activation);
            activation.vt = VT_BLOB;
            activation.blob.cbSize = sizeof(params);
            activation.blob.pBlobData = reinterpret_cast<BYTE*>(&params);
            hr = client->ActivateSpatialAudioStream(&activation, IID_PPV_ARGS(&stream));
            if (FAILED(hr))
            {
                if (log_failures)
                    LOG_AUDIO(WARN, "Spatial audio: ActivateSpatialAudioStream failed (0x%08X)", Hr(hr));
                client.Reset();
                return false;
            }
            for (size_t i = 0; i < kChannels; ++i)
            {
                hr = stream->ActivateSpatialAudioObject(kObjectTypes[i], &objects[i]);
                if (FAILED(hr))
                {
                    if (log_failures)
                        LOG_AUDIO(WARN, "Spatial audio: ActivateSpatialAudioObject(0x%X) failed (0x%08X)",
                                  static_cast<unsigned>(kObjectTypes[i]), Hr(hr));
                    Close();
                    return false;
                }
            }
            hr = stream->Start();
            if (FAILED(hr))
            {
                if (log_failures)
                    LOG_AUDIO(WARN, "Spatial audio: stream Start failed (0x%08X)", Hr(hr));
                Close();
                return false;
            }
            LOG_AUDIO(INFO,
                      "Spatial audio output: 6 static objects (FL FR FC LFE BL BR), float 48 kHz; renderer offers "
                      "%u dynamic objects, native static mask 0x%X",
                      max_dynamic, static_cast<unsigned>(native_mask));
            return true;
        }

        // One device period: copy (and deinterleave) queued samples into the objects' buffers.
        bool RenderPass()
        {
            UINT32 available_dynamic = 0, frame_count = 0;
            HRESULT hr = stream->BeginUpdatingAudioObjects(&available_dynamic, &frame_count);
            if (FAILED(hr))
            {
                LOG_AUDIO(WARN, "Spatial audio: BeginUpdatingAudioObjects failed (0x%08X); reopening", Hr(hr));
                return false;
            }
            std::array<float*, kChannels> out{};
            uint32_t frames = frame_count;
            for (size_t i = 0; i < kChannels; ++i)
            {
                BYTE* buffer = nullptr;
                UINT32 length = 0;
                hr = objects[i]->GetBuffer(&buffer, &length);
                if (FAILED(hr) || buffer == nullptr)
                {
                    LOG_AUDIO(WARN, "Spatial audio: object GetBuffer failed (0x%08X); reopening", Hr(hr));
                    stream->EndUpdatingAudioObjects();
                    return false;
                }
                out[i] = reinterpret_cast<float*>(buffer);
                frames = std::min<uint32_t>(frames, length / sizeof(float));
            }
            {
                std::lock_guard lock(mutex);
                const uint32_t take = std::min(frames, count);
                for (uint32_t s = 0; s < take; ++s)
                {
                    const float* in = &ring[static_cast<size_t>((read_pos + s) % kRingSamples) * kChannels];
                    for (size_t c = 0; c < kChannels; ++c)
                        out[c][s] = in[c];
                }
                for (size_t c = 0; c < kChannels; ++c)
                    std::fill(out[c] + take, out[c] + frames, 0.0f);
                read_pos = (read_pos + take) % kRingSamples;
                count -= take;
                if (started)
                    underrun_samples += frames - take;
                cv.notify_all();
            }
            stream->EndUpdatingAudioObjects();
            return true;
        }

        void Run(std::promise<bool> opened)
        {
            const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            const bool ok = Open(true);
            opened.set_value(ok);
            if (!ok)
            {
                if (SUCCEEDED(co))
                    CoUninitialize();
                return;
            }
            auto next_reopen = std::chrono::steady_clock::now();
            while (running.load())
            {
                WaitForSingleObject(event, 100);
                if (!running.load())
                    break;
                if (!stream)
                {
                    // Invalidated (device or format change): retry twice a second; the title's
                    // frames are dropped meanwhile (WaitForSpace times out, Submit drops).
                    const auto now = std::chrono::steady_clock::now();
                    if (now < next_reopen)
                        continue;
                    next_reopen = now + std::chrono::milliseconds(500);
                    if (Open(false))
                        ++reopens;
                    continue;
                }
                if (!RenderPass())
                {
                    Close();
                    std::lock_guard lock(mutex);
                    count = 0;
                    cv.notify_all();
                }
            }
            Close();
            if (SUCCEEDED(co))
                CoUninitialize();
        }
    };

    SpatialOutput::SpatialOutput() : m_impl(std::make_unique<Impl>()) {}

    SpatialOutput::~SpatialOutput()
    {
        if (m_impl->thread.joinable())
        {
            m_impl->running = false;
            SetEvent(m_impl->event);
            m_impl->thread.join();
        }
        if (m_impl->event != nullptr)
            CloseHandle(m_impl->event);
        if (m_impl->submitted != 0)
            LOG_AUDIO(INFO,
                      "Spatial audio output: %llu frames played, %llu dropped (ring full), %llu samples of underrun, "
                      "%llu reopens",
                      static_cast<unsigned long long>(m_impl->submitted), static_cast<unsigned long long>(m_impl->dropped),
                      static_cast<unsigned long long>(m_impl->underrun_samples),
                      static_cast<unsigned long long>(m_impl->reopens));
    }

    bool SpatialOutput::Init(bool require_spatial_format)
    {
        m_impl->require_spatial_format = require_spatial_format;
        m_impl->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (m_impl->event == nullptr)
        {
            LOG_AUDIO(ERROR, "Spatial audio: CreateEvent failed (%lu)", GetLastError());
            return false;
        }
        // COM activation, the stream and its objects all live on the render thread (MTA).
        std::promise<bool> opened;
        std::future<bool> result = opened.get_future();
        m_impl->running = true;
        m_impl->thread = std::thread([impl = m_impl.get(), p = std::move(opened)]() mutable { impl->Run(std::move(p)); });
        if (!result.get())
        {
            m_impl->running = false;
            m_impl->thread.join();
            return false;
        }
        return true;
    }

    uint32_t SpatialOutput::WaitForSpace(uint32_t max_queued, uint32_t timeout_ms)
    {
        std::unique_lock lock(m_impl->mutex);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        m_impl->cv.wait_until(lock, deadline, [&] { return m_impl->QueuedFrames() < max_queued; });
        return m_impl->QueuedFrames();
    }

    void SpatialOutput::Submit(const float* interleaved)
    {
        std::lock_guard lock(m_impl->mutex);
        if (m_impl->count + kFrameSamples > kRingSamples)
        {
            ++m_impl->dropped;
            return;
        }
        uint32_t write = (m_impl->read_pos + m_impl->count) % kRingSamples;
        for (uint32_t s = 0; s < kFrameSamples; ++s, write = (write + 1) % kRingSamples)
            std::copy_n(interleaved + static_cast<size_t>(s) * kChannels, kChannels,
                        &m_impl->ring[static_cast<size_t>(write) * kChannels]);
        m_impl->count += kFrameSamples;
        m_impl->started = true;
        if (++m_impl->submitted == 2000) // about 10.7 s of audio: one health line for the log
            LOG_AUDIO(INFO, "Spatial audio: 2000 frames submitted, %llu dropped, %llu samples of underrun so far",
                      static_cast<unsigned long long>(m_impl->dropped),
                      static_cast<unsigned long long>(m_impl->underrun_samples));
    }
}
