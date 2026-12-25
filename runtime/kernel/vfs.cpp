#include "vfs.h"
#include "log.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace
{
    std::filesystem::path g_game_dir = "source/downpour/game";
    std::filesystem::path g_save_dir;
    std::filesystem::path g_mods_dir;
    std::mutex g_mods_mutex;
    std::set<std::string> g_mods_reported;
    std::mutex g_content_mutex;
    std::map<std::string, std::filesystem::path> g_content_mounts; // lower-case root -> host

    std::string Lower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    }

    struct Mount
    {
        const char* prefix; // lower-case, no trailing separator
        bool writable;
    };
    // Longest prefixes first: d:\save must win over d:.
    const Mount kMounts[] = {
        {"d:\\save", true},
        {"d:", false},
        {"game:", false},
        {"\\device\\cdrom0", false},
    };

    // A guest path's components: split on '\\' and '/', empty and "." parts dropped.
    std::vector<std::string> Components(const std::string& rest)
    {
        std::vector<std::string> parts;
        size_t at = 0;
        while (at <= rest.size())
        {
            const size_t end = rest.find_first_of("\\/", at);
            std::string part = rest.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!part.empty() && part != ".")
                parts.push_back(std::move(part));
            if (end == std::string::npos)
                break;
            at = end + 1;
        }
        return parts;
    }

    // Strip `n` prefix characters and leading separators; refuse '..'.
    bool Remainder(const std::string& path, size_t n, const std::string& guest_path, std::string& rest)
    {
        rest = path.substr(n);
        while (!rest.empty() && rest.front() == '\\')
            rest.erase(rest.begin());
        for (const std::string& part : Components(rest))
        {
            if (part == "..")
            {
                LOG_KERNEL(WARN, "VFS: refusing path with '..': %s", guest_path.c_str());
                return false;
            }
        }
        return true;
    }

#ifndef _WIN32
    // The host's case-sensitive file systems: a directory's names by their lower case, read
    // again when a name is not found (files the game writes appear later).
    std::mutex g_names_mutex;
    std::map<std::string, std::map<std::string, std::string>> g_names; // directory -> lower -> real

    std::string FindName(const std::filesystem::path& dir, const std::string& name)
    {
        std::error_code ec;
        if (std::filesystem::exists(dir / name, ec))
            return name;
        const std::string lower = Lower(name);
        std::lock_guard lock(g_names_mutex);
        auto& names = g_names[dir.string()];
        if (auto it = names.find(lower); it != names.end() && std::filesystem::exists(dir / it->second, ec))
            return it->second;
        names.clear();
        for (auto it = std::filesystem::directory_iterator(dir, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec))
        {
            const std::string real = it->path().filename().string();
            names.emplace(Lower(real), real);
        }
        if (auto it = names.find(lower); it != names.end())
            return it->second;
        return name; // not there (yet): the guest's spelling, for a file about to be made
    }
#endif

    // root joined with a guest path's remainder ('\\' or '/' separated), component by component.
    // On Windows the file system ignores case; elsewhere each component takes the spelling of an
    // existing entry that matches it ignoring ASCII case.
    std::filesystem::path Join(const std::filesystem::path& root, const std::string& rest)
    {
        std::filesystem::path out = root;
        for (const std::string& part : Components(rest))
        {
#ifdef _WIN32
            out /= part;
#else
            out /= FindName(out, part);
#endif
        }
        return out;
    }
}

namespace Vfs
{
    void SetGameDirectory(const std::filesystem::path& dir)
    {
        g_game_dir = dir;
        LOG_KERNEL(INFO, "VFS: d:\\ and game:\\ -> %s (read-only)", std::filesystem::absolute(dir).string().c_str());
    }

    void SetSaveDirectory(const std::filesystem::path& dir)
    {
        g_save_dir = dir;
        LOG_KERNEL(INFO, "VFS: d:\\Save -> %s (writable)", std::filesystem::absolute(dir).string().c_str());
    }

    std::filesystem::path DefaultSaveDirectory()
    {
        char* appdata = nullptr;
        size_t len = 0;
        std::filesystem::path root = ".";
#ifdef _WIN32
        if (_dupenv_s(&appdata, &len, "LOCALAPPDATA") == 0 && appdata != nullptr)
        {
            root = appdata;
            free(appdata);
        }
#else
        (void)appdata;
        (void)len;
        if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && *xdg != '\0')
            root = xdg;
        else if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0')
            root = std::filesystem::path(home) / ".local" / "share";
#endif
        // One folder per disc (saves/<disc>/, CLAUDE.md §7.3): the three games never share saves,
        // and a disc's CharacterTool.xex shares its game's (the same title ID).
        return root / "DOWNPOURRecomp" / "saves" / DOWNPOUR_DISC_ID;
    }

    void SetModsDirectory(const std::filesystem::path& dir)
    {
        g_mods_dir = dir;
        if (dir.empty())
            return;
        size_t files = 0;
        std::error_code ec;
        for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
            files += it->is_regular_file(ec) ? 1 : 0;
        LOG_KERNEL(INFO, "VFS: mods %s (%zu files override the disc)", std::filesystem::absolute(dir).string().c_str(), files);
    }

    std::filesystem::path ModsDirectory()
    {
        return g_mods_dir;
    }

    bool HasModFile(const std::string& relative)
    {
        if (g_mods_dir.empty() || relative.empty())
            return false;
        std::error_code ec;
        return std::filesystem::is_regular_file(Join(g_mods_dir, relative), ec);
    }

    std::filesystem::path SaveDirectory()
    {
        if (g_save_dir.empty())
            SetSaveDirectory(DefaultSaveDirectory());
        std::error_code ec;
        std::filesystem::create_directories(g_save_dir, ec);
        return g_save_dir;
    }

    bool MountContent(const std::string& root, const std::filesystem::path& host)
    {
        std::lock_guard lock(g_content_mutex);
        if (!g_content_mounts.emplace(Lower(root), host).second)
            return false;
        LOG_KERNEL(INFO, "VFS: %s:\\ -> %s (content package, writable)", root.c_str(), host.string().c_str());
        return true;
    }

    bool UnmountContent(const std::string& root)
    {
        std::lock_guard lock(g_content_mutex);
        return g_content_mounts.erase(Lower(root)) != 0;
    }

    bool Resolve(const std::string& guest_path, std::filesystem::path& host, bool* writable)
    {
        host.clear();
        if (writable != nullptr)
            *writable = false;
        std::string p = guest_path;
        std::replace(p.begin(), p.end(), '/', '\\');
        const std::string lower = Lower(p);

        if (const size_t colon = lower.find(':'); colon != std::string::npos && colon > 0)
        {
            std::lock_guard lock(g_content_mutex);
            if (auto it = g_content_mounts.find(lower.substr(0, colon)); it != g_content_mounts.end())
            {
                std::string rest;
                if (!Remainder(p, colon + 1, guest_path, rest))
                    return false;
                host = Join(it->second, rest);
                if (writable != nullptr)
                    *writable = true;
                return true;
            }
        }

        for (const Mount& m : kMounts)
        {
            const size_t n = strlen(m.prefix);
            if (lower.compare(0, n, m.prefix) != 0 || (lower.size() > n && lower[n] != '\\'))
                continue;
            std::string rest;
            if (!Remainder(p, n, guest_path, rest))
                return false;
            if (m.writable)
            {
                const std::filesystem::path save = SaveDirectory();
                host = Join(save, rest);
            }
            else
            {
                host = Join(g_game_dir, rest);
                // The disc's Game folder is the engine's loose-file root (default.archcfg lists
                // d:\Game before the archives), so d:\Game\<path> takes <mods>\<path>, the
                // same file name a mod of an archive file uses; <mods>\<rest> also wins.
                std::error_code ec;
                std::filesystem::path mod;
                if (!g_mods_dir.empty() && !rest.empty())
                {
                    if (Lower(rest).rfind("game\\", 0) == 0 && rest.size() > 5 &&
                        std::filesystem::is_regular_file(Join(g_mods_dir, rest.substr(5)), ec))
                        mod = Join(g_mods_dir, rest.substr(5));
                    else if (std::filesystem::is_regular_file(Join(g_mods_dir, rest), ec))
                        mod = Join(g_mods_dir, rest);
                }
                if (!mod.empty())
                {
                    host = mod;
                    std::lock_guard lock(g_mods_mutex);
                    if (g_mods_reported.insert(Lower(rest)).second)
                        LOG_KERNEL(INFO, "VFS: %s replaced by mod file %s", guest_path.c_str(), host.string().c_str());
                }
            }
            if (writable != nullptr)
                *writable = m.writable;
            return true;
        }

        static std::mutex mutex;
        static std::set<std::string> reported;
        std::lock_guard lock(mutex);
        const std::string device = lower.substr(0, lower.find('\\'));
        if (reported.insert(device).second)
            LOG_KERNEL(WARN, "VFS: device not mapped: \"%s\" (first path: %s)", device.c_str(), guest_path.c_str());
        return false;
    }

    namespace
    {
        // Function-local, so filters registered by static initializers in other files find it built.
        std::vector<ReadFilter>& ReadFilters()
        {
            static std::vector<ReadFilter> filters;
            return filters;
        }
        std::mutex& ReadFilterMutex()
        {
            static std::mutex mutex;
            return mutex;
        }
    }

    void AddReadFilter(ReadFilter filter)
    {
        std::lock_guard lock(ReadFilterMutex());
        ReadFilters().push_back(filter);
    }

    void ApplyReadFilters(const std::string& guest_path, uint64_t offset, uint8_t* data, uint32_t size)
    {
        std::vector<ReadFilter> filters;
        {
            std::lock_guard lock(ReadFilterMutex());
            filters = ReadFilters();
        }
        for (ReadFilter filter : filters)
            filter(guest_path, offset, data, size);
    }
}
