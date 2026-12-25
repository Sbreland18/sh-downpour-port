#include "xaudio2_output.h"

#include "log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xaudio2.h>
#include <mmreg.h>
#undef ERROR // wingdi.h; clashes with the log severity

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace Audio
{
    namespace
    {
        constexpr uint32_t kFrameFloats = Kernel::kAudioFrameChannels * Kernel::kAudioFrameSamples;
        // Ring of frame buffers owned by this class; XAudio2 reads them until OnBufferEnd.
        // Larger than any queue depth the render driver asks for.
        constexpr uint32_t kBufferCount = 32;
        // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT (ksmedia.h): the WAVE_FORMAT_IEEE_FLOAT (3) subtype GUID.
        constexpr GUID kSubtypeIeeeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};
    }

    struct XAudio2Output::Impl final : public IXAudio2VoiceCallback
    {
        IXAudio2* xaudio = nullptr;
        IXAudio2MasteringVoice* master = nullptr;
        IXAudio2SourceVoice* voice = nullptr;
        bool com_initialized = false;
        std::array<std::array<float, kFrameFloats>, kBufferCount> buffers{};
        uint32_t next_buffer = 0;
        std::mutex mutex;
        std::condition_variable cv;
        uint64_t submitted = 0, dropped = 0;

        uint32_t Queued()
        {
            XAUDIO2_VOICE_STATE state{};
            voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            return state.BuffersQueued;
        }

        // IXAudio2VoiceCallback (called on XAudio2's processing thread).
        void STDMETHODCALLTYPE OnBufferEnd(void*) noexcept override
        {
            std::lock_guard lock(mutex);
            cv.notify_all();
        }
        void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}
        void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
        void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
        void STDMETHODCALLTYPE OnBufferStart(void*) noexcept override {}
        void STDMETHODCALLTYPE OnLoopEnd(void*) noexcept override {}
        void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT error) noexcept override
        {
            LOG_AUDIO(ERROR, "XAudio2 voice error 0x%08X", static_cast<unsigned>(error));
        }
    };

    XAudio2Output::XAudio2Output() : m_impl(std::make_unique<Impl>()) {}

    XAudio2Output::~XAudio2Output()
    {
        if (m_impl->voice != nullptr)
        {
            m_impl->voice->Stop();
            m_impl->voice->DestroyVoice();
        }
        if (m_impl->master != nullptr)
            m_impl->master->DestroyVoice();
        if (m_impl->xaudio != nullptr)
            m_impl->xaudio->Release();
        if (m_impl->com_initialized)
            CoUninitialize();
        if (m_impl->submitted != 0)
            LOG_AUDIO(INFO, "XAudio2 output: %llu frames played, %llu dropped (queue full)",
                      static_cast<unsigned long long>(m_impl->submitted), static_cast<unsigned long long>(m_impl->dropped));
    }

    bool XAudio2Output::Init()
    {
        // XAudio2 needs COM on the creating thread; any apartment works (SDL may already have
        // made this thread single-threaded, which is RPC_E_CHANGED_MODE and fine).
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        m_impl->com_initialized = SUCCEEDED(co);
        HRESULT hr = XAudio2Create(&m_impl->xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR);
        if (FAILED(hr))
        {
            LOG_AUDIO(ERROR, "XAudio2Create failed (0x%08X): no audio output", static_cast<unsigned>(hr));
            return false;
        }
        hr = m_impl->xaudio->CreateMasteringVoice(&m_impl->master);
        if (FAILED(hr))
        {
            LOG_AUDIO(ERROR, "XAudio2 CreateMasteringVoice failed (0x%08X): no audio device?", static_cast<unsigned>(hr));
            return false;
        }
        WAVEFORMATEXTENSIBLE format{};
        format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        format.Format.nChannels = Kernel::kAudioFrameChannels;
        format.Format.nSamplesPerSec = Kernel::kAudioSampleRate;
        format.Format.wBitsPerSample = 32;
        format.Format.nBlockAlign = format.Format.nChannels * 4;
        format.Format.nAvgBytesPerSec = format.Format.nSamplesPerSec * format.Format.nBlockAlign;
        format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        format.Samples.wValidBitsPerSample = 32;
        format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER | SPEAKER_LOW_FREQUENCY |
                               SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;
        format.SubFormat = kSubtypeIeeeFloat;
        hr = m_impl->xaudio->CreateSourceVoice(&m_impl->voice, &format.Format, 0, XAUDIO2_DEFAULT_FREQ_RATIO, m_impl.get());
        if (FAILED(hr))
        {
            LOG_AUDIO(ERROR, "XAudio2 CreateSourceVoice failed (0x%08X)", static_cast<unsigned>(hr));
            return false;
        }
        m_impl->voice->Start();
        XAUDIO2_VOICE_DETAILS details{};
        m_impl->master->GetVoiceDetails(&details);
        LOG_AUDIO(INFO, "XAudio2 output: 5.1 float 48 kHz source -> device %u channels at %u Hz", details.InputChannels,
                  details.InputSampleRate);
        return true;
    }

    void XAudio2Output::SetVolume(float volume)
    {
        if (m_impl->master != nullptr)
            m_impl->master->SetVolume(volume);
    }

    uint32_t XAudio2Output::WaitForSpace(uint32_t max_queued, uint32_t timeout_ms)
    {
        if (m_impl->voice == nullptr)
            return 0;
        std::unique_lock lock(m_impl->mutex);
        uint32_t queued = m_impl->Queued();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (queued >= max_queued && m_impl->cv.wait_until(lock, deadline) != std::cv_status::timeout)
            queued = m_impl->Queued();
        return queued >= max_queued ? m_impl->Queued() : queued;
    }

    void XAudio2Output::Submit(const float* interleaved)
    {
        if (m_impl->voice == nullptr)
            return;
        if (m_impl->Queued() >= kBufferCount)
        {
            ++m_impl->dropped; // every ring buffer is still in use: XAudio2 may be reading it
            return;
        }
        auto& buffer = m_impl->buffers[m_impl->next_buffer];
        m_impl->next_buffer = (m_impl->next_buffer + 1) % kBufferCount;
        std::memcpy(buffer.data(), interleaved, sizeof(buffer));
        XAUDIO2_BUFFER desc{};
        desc.AudioBytes = sizeof(buffer);
        desc.pAudioData = reinterpret_cast<const BYTE*>(buffer.data());
        const HRESULT hr = m_impl->voice->SubmitSourceBuffer(&desc);
        if (FAILED(hr))
        {
            LOG_AUDIO(ERROR, "XAudio2 SubmitSourceBuffer failed (0x%08X)", static_cast<unsigned>(hr));
            return;
        }
        ++m_impl->submitted;
    }
}
