#include "audio_settings.h"

#include "log.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace Audio
{
    namespace
    {
        constexpr char kDefaultFile[] = R"(# Audio settings. Edit and restart the game; all but Output are also in
# PC Settings > Audio (Options > PC SETTINGS, the pause menu, F10 or Back + Start).

# auto: Windows spatial audio (Windows Sonic, Dolby Atmos, DTS:X) when one is turned on for the
# output device in Windows sound settings, otherwise XAudio2. spatial / xaudio2 force one.
Output = auto

# home_theater: the full dynamic range of the original mix.
# headphones: gentle compression (2:1 above -20 dBFS) so quiet sounds carry on headphones.
# night: strong compression (4:1 above -30 dBFS) and half-level bass for low volumes.
DynamicRange = home_theater

# Silence the game while its window is not focused.
MuteOnFocusLoss = on

Volume = 1.0
)";

        std::string Trim(const std::string& s)
        {
            size_t a = 0, b = s.size();
            while (a < b && isspace(static_cast<unsigned char>(s[a])))
                a++;
            while (b > a && isspace(static_cast<unsigned char>(s[b - 1])))
                b--;
            return s.substr(a, b - a);
        }

        bool Is(const std::string& a, const char* b)
        {
            return _stricmp(a.c_str(), b) == 0;
        }

        void Apply(std::istream& in, const char* source, Settings& s)
        {
            std::string line;
            for (int number = 1; std::getline(in, line); number++)
            {
                line = Trim(line);
                if (line.empty() || line[0] == '#')
                    continue;
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                {
                    LOG_AUDIO(WARN, "%s:%d: expected Name = value", source, number);
                    continue;
                }
                const std::string name = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
                bool ok = true;
                if (Is(name, "Output"))
                {
                    if (Is(value, "auto")) s.output = OutputMode::Auto;
                    else if (Is(value, "spatial")) s.output = OutputMode::Spatial;
                    else if (Is(value, "xaudio2")) s.output = OutputMode::XAudio2;
                    else ok = false;
                }
                else if (Is(name, "DynamicRange"))
                {
                    if (Is(value, "home_theater")) s.dynamic_range = DynamicRange::HomeTheater;
                    else if (Is(value, "headphones")) s.dynamic_range = DynamicRange::Headphones;
                    else if (Is(value, "night")) s.dynamic_range = DynamicRange::Night;
                    else ok = false;
                }
                else if (Is(name, "MuteOnFocusLoss"))
                {
                    if (Is(value, "on") || Is(value, "true") || value == "1") s.mute_on_focus_loss = true;
                    else if (Is(value, "off") || Is(value, "false") || value == "0") s.mute_on_focus_loss = false;
                    else ok = false;
                }
                else if (Is(name, "Volume"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    if (end != value.c_str() && v >= 0 && v <= 1) s.volume = v;
                    else ok = false;
                }
                else
                {
                    LOG_AUDIO(WARN, "%s:%d: unknown setting \"%s\"", source, number, name.c_str());
                    continue;
                }
                if (!ok)
                    LOG_AUDIO(WARN, "%s:%d: invalid value \"%s\" for %s", source, number, value.c_str(), name.c_str());
            }
        }

        const char* OutputName(OutputMode m)
        {
            return m == OutputMode::Auto ? "auto" : m == OutputMode::Spatial ? "spatial" : "xaudio2";
        }
    }

    Settings LoadSettings(const std::string& path)
    {
        Settings s;
        std::istringstream defaults(kDefaultFile);
        Apply(defaults, "default audio settings", s);
        std::ifstream file(path);
        if (!file)
        {
            if (std::ofstream(path) << kDefaultFile)
                LOG_AUDIO(INFO, "Audio settings: wrote the defaults to %s", path.c_str());
            else
                LOG_AUDIO(WARN, "Audio settings: %s could not be written; using the defaults", path.c_str());
        }
        else
            Apply(file, path.c_str(), s);
        LOG_AUDIO(INFO, "Audio settings: output %s, dynamic range %s, mute on focus loss %s, volume %.2f",
                  OutputName(s.output), DynamicRangeName(s.dynamic_range), s.mute_on_focus_loss ? "on" : "off", s.volume);
        return s;
    }
}
