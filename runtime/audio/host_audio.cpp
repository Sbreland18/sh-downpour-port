#include "host_audio.h"

#include "ui_sound.h"

#include "log.h"
#ifdef _WIN32
#include "spatial_output.h"
#include "xaudio2_output.h"
#else
#include "sdl_output.h"
#endif

#include <cstdio>
#include <cstring>

namespace Audio
{
    namespace
    {
        // Channel index of LFE in a render-driver frame (FL, FR, FC, LFE, BL, BR; audio_sink.h).
        constexpr int kLfeChannel = 3;
    }

    HostAudio::HostAudio() = default;
    HostAudio::~HostAudio() = default;

    bool HostAudio::Init(const Settings& settings, bool muted, const std::string& path)
    {
        m_settings = settings;
        m_path = path;
        m_volume = settings.volume;
        m_mute_on_focus_loss = settings.mute_on_focus_loss;
        m_muted = muted;
        m_dynamics.SetPreset(settings.dynamic_range);

#ifdef _WIN32
        if (settings.output != OutputMode::XAudio2)
        {
            auto spatial = std::make_unique<SpatialOutput>();
            if (spatial->Init(settings.output == OutputMode::Auto))
            {
                m_backend = std::move(spatial);
                m_backend_name = "spatial";
            }
            else if (settings.output == OutputMode::Spatial)
                LOG_AUDIO(WARN, "Output = spatial, but spatial audio is unavailable: using XAudio2");
        }
        if (m_backend == nullptr)
        {
            auto xaudio = std::make_unique<XAudio2Output>();
            if (!xaudio->Init())
                return false;
            m_backend = std::move(xaudio);
            m_backend_name = "xaudio2";
        }
#else
        // XAudio2 and Windows spatial audio are Windows-only: every Output setting uses SDL here.
        if (settings.output != OutputMode::Auto)
            LOG_AUDIO(INFO, "Output setting is Windows-only on this system: using SDL audio");
        auto sdl = std::make_unique<SdlOutput>();
        if (!sdl->Init())
            return false;
        m_backend = std::move(sdl);
        m_backend_name = "sdl";
#endif
        LOG_AUDIO(INFO, "Audio: %s output, dynamic range %s, volume %.2f%s, mute on focus loss %s", m_backend_name,
                  DynamicRangeName(settings.dynamic_range), static_cast<double>(settings.volume),
                  muted ? " (muted by --mute)" : "", settings.mute_on_focus_loss ? "on" : "off");
        return true;
    }

    void HostAudio::SetFocused(bool focused)
    {
        if (m_focused.exchange(focused) != focused && m_mute_on_focus_loss.load())
            LOG_AUDIO(INFO, "Audio %s (window focus %s)", focused ? "unmuted" : "muted", focused ? "gained" : "lost");
    }

    const char* HostAudio::BackendName() const
    {
        return m_backend_name;
    }

    float HostAudio::TargetGain() const
    {
        if (m_muted || (m_mute_on_focus_loss.load() && !m_focused.load()))
            return 0.0f;
        return m_volume.load();
    }

    namespace
    {
        // The settings of audio.ini set from PC Settings, as the file writes them.
        std::string SettingText(const Settings& s, const char* name)
        {
            char text[32] = "";
            if (_stricmp(name, "Volume") == 0)
                snprintf(text, sizeof(text), "%g", double(s.volume));
            else if (_stricmp(name, "DynamicRange") == 0)
                return DynamicRangeName(s.dynamic_range);
            else if (_stricmp(name, "MuteOnFocusLoss") == 0)
                return s.mute_on_focus_loss ? "on" : "off";
            return text;
        }
    }

    std::string HostAudio::GetSetting(const char* name) const
    {
        return SettingText(m_settings, name);
    }

    bool HostAudio::SetSetting(const char* name, const std::string& value)
    {
        const std::string before = SettingText(m_settings, name);
        if (before.empty() || m_path.empty() || !Port::WriteIniValue(m_path, name, value))
            return false;
        // The whole file read again, so the value is checked as at start-up.
        const Settings s = LoadSettings(m_path);
        const bool ok = SettingText(s, name) != before || value == before;
        m_settings.volume = s.volume;
        m_settings.dynamic_range = s.dynamic_range;
        m_settings.mute_on_focus_loss = s.mute_on_focus_loss; // Output: at the next start
        m_volume = s.volume;
        m_mute_on_focus_loss = s.mute_on_focus_loss;
        m_new_preset = int(s.dynamic_range);
        return ok;
    }

    uint32_t HostAudio::WaitForSpace(uint32_t max_queued, uint32_t timeout_ms)
    {
        return m_backend != nullptr ? m_backend->WaitForSpace(max_queued, timeout_ms) : 0;
    }

    void HostAudio::Submit(const float* interleaved)
    {
        if (m_backend == nullptr)
            return;
        if (const int preset = m_new_preset.exchange(-1); preset >= 0)
            m_dynamics.SetPreset(DynamicRange(preset));
        std::memcpy(m_frame.data(), interleaved, sizeof(m_frame));
        m_dynamics.Process(m_frame.data(), Kernel::kAudioFrameSamples, Kernel::kAudioFrameChannels, kLfeChannel,
                           TargetGain());
        UiSound::MixInto(m_frame.data(), Kernel::kAudioFrameSamples, Kernel::kAudioFrameChannels, TargetGain());
        m_backend->Submit(m_frame.data());
    }
}
