// Achievements (see achievements.h).
#include "achievements.h"

#include "log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <system_error>

namespace
{
    namespace fs = std::filesystem;

    // XDBF (xdbf.h): header of six u32 (signature 'XDBF', version, entry table length, entry
    // count, free-space table length, free-space entry count), then the entry table (18-byte
    // entries: u16 namespace, u64 resource id, u32 offset, u32 length, `entry table length`
    // of them), the free-space table (8-byte entries), then the content the offsets count from.
    constexpr uint32_t kXdbfSignature = 0x58444246; // 'XDBF'
    constexpr uint32_t kXachSignature = 0x58414348; // 'XACH'
    constexpr uint32_t kXstrSignature = 0x58535452; // 'XSTR'
    constexpr uint16_t kNamespaceMetadata = 1, kNamespaceImage = 2, kNamespaceStrings = 3;

    uint16_t Be16(const uint8_t* p)
    {
        return uint16_t(p[0] << 8 | p[1]);
    }
    uint32_t Be32(const uint8_t* p)
    {
        return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    }
    uint64_t Be64(const uint8_t* p)
    {
        return uint64_t(Be32(p)) << 32 | Be32(p + 4);
    }

    struct Block
    {
        const uint8_t* data = nullptr;
        size_t size = 0;
    };

    std::mutex g_mutex;
    std::vector<Achievements::Info> g_list;
    std::map<uint16_t, uint64_t> g_unlocked; // id -> FILETIME
    std::deque<uint16_t> g_popups;
    fs::path g_file;
    uint32_t g_title_id = 0;

    std::string JsonEscape(const std::string& s)
    {
        std::string out;
        for (const char c : s)
        {
            if (c == '"' || c == '\\')
                out += '\\', out += c;
            else if (static_cast<unsigned char>(c) < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", unsigned(static_cast<unsigned char>(c)));
                out += buf;
            }
            else
                out += c;
        }
        return out;
    }

    std::string Utc(uint64_t filetime)
    {
        // FILETIME 0 is 1601-01-01; Unix time 0 is 11644473600 s later.
        const int64_t unix_s = int64_t(filetime / 10'000'000ull) - 11'644'473'600ll;
        const std::time_t t = static_cast<std::time_t>(unix_s);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &t);
#else
        gmtime_r(&t, &tm);
#endif
        char buf[32];
        std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
        return buf;
    }

    // Caller holds g_mutex.
    void SaveLocked()
    {
        if (g_file.empty())
            return;
        std::error_code ec;
        fs::create_directories(g_file.parent_path(), ec);
        std::ostringstream json;
        char title[16];
        snprintf(title, sizeof(title), "%08X", g_title_id);
        json << "{\n  \"title_id\": \"" << title << "\",\n  \"achievements\": [";
        bool first = true;
        for (const auto& [id, time] : g_unlocked)
        {
            std::string name;
            for (const Achievements::Info& a : g_list)
                if (a.id == id)
                    name = a.name;
            json << (first ? "\n" : ",\n") << "    { \"id\": " << id << ", \"name\": \"" << JsonEscape(name)
                 << "\", \"unlocked\": " << time << ", \"unlocked_utc\": \"" << Utc(time) << "\" }";
            first = false;
        }
        json << (first ? "]\n}\n" : "\n  ]\n}\n");
        // Written beside the file, then moved over it, so a crash never leaves half a file.
        fs::path temp = g_file;
        temp += ".tmp";
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            out << json.str();
            if (!out)
            {
                LOG_KERNEL(ERROR, "Achievements: could not write %s", temp.string().c_str());
                return;
            }
        }
        fs::rename(temp, g_file, ec);
        if (ec)
            LOG_KERNEL(ERROR, "Achievements: could not replace %s (%s)", g_file.string().c_str(), ec.message().c_str());
    }

    // Reads the file SaveLocked writes: each object's "id" and "unlocked" numbers. Caller
    // holds g_mutex.
    void LoadUnlocksLocked()
    {
        g_unlocked.clear();
        std::ifstream in(g_file, std::ios::binary);
        if (!in)
            return;
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        size_t at = 0, bad = 0;
        while ((at = text.find('{', at + 1)) != std::string::npos)
        {
            const size_t end = text.find('}', at);
            if (end == std::string::npos)
                break;
            const std::string object = text.substr(at, end - at);
            const size_t id_at = object.find("\"id\":"), time_at = object.find("\"unlocked\":");
            if (id_at == std::string::npos || time_at == std::string::npos)
            {
                bad++;
                continue;
            }
            const unsigned long id = std::strtoul(object.c_str() + id_at + 5, nullptr, 10);
            const unsigned long long time = std::strtoull(object.c_str() + time_at + 11, nullptr, 10);
            if (id == 0 || id > 0xFFFF || time == 0)
            {
                bad++;
                continue;
            }
            g_unlocked[uint16_t(id)] = time;
        }
        if (bad != 0)
            LOG_KERNEL(WARN, "Achievements: %zu unreadable entries in %s skipped", bad, g_file.string().c_str());
    }
}

namespace Achievements
{
    bool ParseXdbf(const uint8_t* data, size_t size, uint32_t language, std::vector<Info>& out, std::string& error)
    {
        out.clear();
        if (data == nullptr || size < 24 || Be32(data) != kXdbfSignature)
        {
            error = "no XDBF signature";
            return false;
        }
        const uint32_t table_length = Be32(data + 8), entry_count = Be32(data + 12), free_length = Be32(data + 16);
        const uint64_t content = 24 + uint64_t(table_length) * 18 + uint64_t(free_length) * 8;
        if (entry_count > table_length || content > size)
        {
            error = "entry table larger than the data";
            return false;
        }
        auto find = [&](uint16_t ns, uint64_t id) -> Block {
            for (uint32_t i = 0; i < entry_count; i++)
            {
                const uint8_t* e = data + 24 + size_t(i) * 18;
                if (Be16(e) != ns || Be64(e + 2) != id)
                    continue;
                const uint64_t offset = content + Be32(e + 10), length = Be32(e + 14);
                if (offset + length > size)
                    return {};
                return {data + offset, size_t(length)};
            }
            return {};
        };

        // Strings: 'XSTR' header (signature, version, size, u16 count), then {u16 id, u16
        // length, bytes} entries.
        std::map<uint16_t, std::string> strings;
        const Block table = find(kNamespaceStrings, language);
        if (table.data == nullptr || table.size < 14 || Be32(table.data) != kXstrSignature)
        {
            error = "no string table for language " + std::to_string(language);
            return false;
        }
        const uint16_t string_count = Be16(table.data + 12);
        size_t at = 14;
        for (uint16_t i = 0; i < string_count; i++)
        {
            if (at + 4 > table.size)
                break;
            const uint16_t id = Be16(table.data + at), length = Be16(table.data + at + 2);
            if (at + 4 + length > table.size)
                break;
            strings[id] = std::string(reinterpret_cast<const char*>(table.data + at + 4), length);
            at += 4 + size_t(length);
        }
        auto text = [&](uint16_t id) {
            const auto it = strings.find(id);
            return it != strings.end() ? it->second : std::string();
        };

        // 'XACH': header (signature, version, size, u16 count), then 36-byte entries: u16 id,
        // u16 name, u16 unlocked description, u16 locked description, u32 image id, u16
        // Gamerscore, 2 bytes padding, u32 flags, 16 bytes padding.
        const Block list = find(kNamespaceMetadata, kXachSignature);
        if (list.data == nullptr || list.size < 14 || Be32(list.data) != kXachSignature)
        {
            error = "no XACH achievement list";
            return false;
        }
        const uint16_t count = Be16(list.data + 12);
        if (14 + size_t(count) * 36 > list.size)
        {
            error = "XACH list shorter than its count";
            return false;
        }
        for (uint16_t i = 0; i < count; i++)
        {
            const uint8_t* e = list.data + 14 + size_t(i) * 36;
            Info a;
            a.id = Be16(e);
            a.name = text(Be16(e + 2));
            a.unlocked_desc = text(Be16(e + 4));
            a.locked_desc = text(Be16(e + 6));
            a.image_id = Be32(e + 8);
            a.gamerscore = Be16(e + 12);
            a.flags = Be32(e + 16);
            if (const Block image = find(kNamespaceImage, a.image_id); image.data != nullptr)
                a.image_png.assign(image.data, image.data + image.size);
            out.push_back(std::move(a));
        }
        return true;
    }

    void LoadFrom(std::vector<Info> list, const std::filesystem::path& file, uint32_t title_id)
    {
        std::lock_guard lock(g_mutex);
        g_list = std::move(list);
        g_file = file;
        g_title_id = title_id;
        g_popups.clear();
        LoadUnlocksLocked();
    }

    std::vector<Info> List()
    {
        std::lock_guard lock(g_mutex);
        return g_list;
    }

    bool Find(uint16_t id, Info& info)
    {
        std::lock_guard lock(g_mutex);
        for (const Info& a : g_list)
            if (a.id == id)
            {
                info = a;
                return true;
            }
        return false;
    }

    uint64_t UnlockTime(uint16_t id)
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_unlocked.find(id);
        return it != g_unlocked.end() ? it->second : 0;
    }

    uint32_t EarnedGamerscore()
    {
        std::lock_guard lock(g_mutex);
        uint32_t total = 0;
        for (const Info& a : g_list)
            if (g_unlocked.count(a.id) != 0)
                total += a.gamerscore;
        return total;
    }

    uint32_t TotalGamerscore()
    {
        std::lock_guard lock(g_mutex);
        uint32_t total = 0;
        for (const Info& a : g_list)
            total += a.gamerscore;
        return total;
    }

    uint32_t OfflineGamerscore()
    {
        std::lock_guard lock(g_mutex);
        uint32_t total = 0;
        for (const Info& a : g_list)
            total += a.multiplayer ? 0 : a.gamerscore;
        return total;
    }

    UnlockResult Unlock(uint16_t id)
    {
        std::lock_guard lock(g_mutex);
        const auto it = std::find_if(g_list.begin(), g_list.end(), [&](const Info& a) { return a.id == id; });
        if (it == g_list.end())
        {
            LOG_KERNEL(WARN, "Achievements: unlock of %u, which is not in the title's list (%zu achievements); ignored", id,
                       g_list.size());
            return UnlockResult::Unknown;
        }
        if (g_unlocked.count(id) != 0)
            return UnlockResult::AlreadyEarned;
        g_unlocked[id] = NowFileTime();
        LOG_KERNEL(INFO, "Achievement unlocked: %u \"%s\" (%u G)", id, it->name.c_str(), it->gamerscore);
        SaveLocked();
        g_popups.push_back(id);
        return UnlockResult::Unlocked;
    }

    bool PopUnlocked(uint16_t& id)
    {
        std::lock_guard lock(g_mutex);
        if (g_popups.empty())
            return false;
        id = g_popups.front();
        g_popups.pop_front();
        return true;
    }

    uint64_t NowFileTime()
    {
        const auto since_epoch = std::chrono::system_clock::now().time_since_epoch();
        const int64_t ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(since_epoch).count() / 100;
        return uint64_t(ticks) + 116'444'736'000'000'000ull;
    }
}
