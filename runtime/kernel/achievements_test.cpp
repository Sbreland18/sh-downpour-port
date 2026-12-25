// Achievements (achievements.h) without game data: a small XDBF built here, parsed; unlocks
// saved to a file and read back; damaged input rejected.
#include "achievements.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

#define CHECK(cond)                                                              \
    do                                                                           \
    {                                                                            \
        if (!(cond))                                                             \
        {                                                                        \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            g_failures++;                                                        \
        }                                                                        \
    } while (0)

    void Put16(std::vector<uint8_t>& v, uint32_t x)
    {
        v.push_back(uint8_t(x >> 8));
        v.push_back(uint8_t(x));
    }
    void Put32(std::vector<uint8_t>& v, uint32_t x)
    {
        Put16(v, x >> 16);
        Put16(v, x & 0xFFFF);
    }
    void Put64(std::vector<uint8_t>& v, uint64_t x)
    {
        Put32(v, uint32_t(x >> 32));
        Put32(v, uint32_t(x));
    }

    struct Resource
    {
        uint16_t ns;
        uint64_t id;
        std::vector<uint8_t> data;
    };

    // An XDBF with the given resources, entry table sized exactly, no free-space entries.
    std::vector<uint8_t> BuildXdbf(const std::vector<Resource>& resources)
    {
        std::vector<uint8_t> out;
        Put32(out, 0x58444246);
        Put32(out, 0x10000);
        Put32(out, uint32_t(resources.size())); // entry table length
        Put32(out, uint32_t(resources.size())); // entries
        Put32(out, 0);                          // free-space table length
        Put32(out, 0);
        uint32_t offset = 0;
        for (const Resource& r : resources)
        {
            Put16(out, r.ns);
            Put64(out, r.id);
            Put32(out, offset);
            Put32(out, uint32_t(r.data.size()));
            offset += uint32_t(r.data.size());
        }
        for (const Resource& r : resources)
            out.insert(out.end(), r.data.begin(), r.data.end());
        return out;
    }

    std::vector<uint8_t> Strings(const std::vector<std::pair<uint16_t, std::string>>& strings)
    {
        std::vector<uint8_t> out;
        Put32(out, 0x58535452);
        Put32(out, 1);
        Put32(out, 0);
        Put16(out, uint32_t(strings.size()));
        for (const auto& [id, text] : strings)
        {
            Put16(out, id);
            Put16(out, uint32_t(text.size()));
            out.insert(out.end(), text.begin(), text.end());
        }
        return out;
    }

    std::vector<uint8_t> Xach()
    {
        std::vector<uint8_t> out;
        Put32(out, 0x58414348);
        Put32(out, 1);
        Put32(out, 0);
        Put16(out, 2);
        // id 27: name 1, unlocked 2, locked 3, image 100, 50 G, flags 0xB
        Put16(out, 27), Put16(out, 1), Put16(out, 2), Put16(out, 3), Put32(out, 100), Put16(out, 50), Put16(out, 0);
        Put32(out, 0xB);
        out.insert(out.end(), 16, 0);
        // id 33: name 4, unlocked 5, locked 0xFFFF (none), image 101 (absent), 10 G, flags 0x6
        Put16(out, 33), Put16(out, 4), Put16(out, 5), Put16(out, 0xFFFF), Put32(out, 101), Put16(out, 10), Put16(out, 0);
        Put32(out, 0x6);
        out.insert(out.end(), 16, 0);
        return out;
    }
}

int main()
{
    const std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 1, 2, 3};
    const std::vector<uint8_t> xdbf = BuildXdbf({
        {1, 0x58414348, Xach()},
        {2, 100, png},
        {3, 1, Strings({{1, "Gold Badge"}, {2, "You found it"}, {3, "Find it"}, {4, "Chapter 1"}, {5, "Finished"}})},
        {3, 3, Strings({{1, "Goldabzeichen"}})},
    });

    std::vector<Achievements::Info> list;
    std::string error;
    CHECK(Achievements::ParseXdbf(xdbf.data(), xdbf.size(), 1, list, error));
    CHECK(list.size() == 2);
    if (list.size() == 2)
    {
        CHECK(list[0].id == 27 && list[0].name == "Gold Badge" && list[0].unlocked_desc == "You found it");
        CHECK(list[0].locked_desc == "Find it" && list[0].gamerscore == 50 && list[0].flags == 0xB);
        CHECK(list[0].image_png == png);
        CHECK(list[1].id == 33 && list[1].name == "Chapter 1" && list[1].locked_desc.empty());
        CHECK(list[1].image_png.empty() && list[1].gamerscore == 10);
    }
    // Another language's table.
    CHECK(Achievements::ParseXdbf(xdbf.data(), xdbf.size(), 3, list, error));
    CHECK(list.size() == 2 && list[0].name == "Goldabzeichen" && list[1].name.empty());
    // A language with no table, a cut-off blob, a wrong signature.
    CHECK(!Achievements::ParseXdbf(xdbf.data(), xdbf.size(), 2, list, error));
    for (size_t cut : {size_t(10), size_t(40), xdbf.size() - 30})
        CHECK(!Achievements::ParseXdbf(xdbf.data(), cut, 1, list, error) || list.size() <= 2);
    std::vector<uint8_t> bad = xdbf;
    bad[0] = 'Y';
    CHECK(!Achievements::ParseXdbf(bad.data(), bad.size(), 1, list, error));

    // Unlocks: saved, read back after a reload, a second unlock is not a new one, unknown ids
    // are refused, and each new unlock is queued once for the pop-up.
    CHECK(Achievements::ParseXdbf(xdbf.data(), xdbf.size(), 1, list, error));
    const auto dir = std::filesystem::temp_directory_path() / "downpour_achievements_test";
    std::filesystem::remove_all(dir);
    const auto file = dir / "profile" / "534507EF" / "achievements.json";
    Achievements::LoadFrom(list, file, 0x534507EF);
    CHECK(Achievements::TotalGamerscore() == 60 && Achievements::EarnedGamerscore() == 0);
    CHECK(Achievements::Unlock(33) == Achievements::UnlockResult::Unlocked);
    CHECK(Achievements::Unlock(33) == Achievements::UnlockResult::AlreadyEarned);
    CHECK(Achievements::Unlock(99) == Achievements::UnlockResult::Unknown);
    uint16_t popped = 0;
    CHECK(Achievements::PopUnlocked(popped) && popped == 33);
    CHECK(!Achievements::PopUnlocked(popped));
    const uint64_t time = Achievements::UnlockTime(33);
    CHECK(time > 133'000'000'000'000'000ull); // after 2022
    CHECK(Achievements::EarnedGamerscore() == 10);
    CHECK(std::filesystem::exists(file));

    Achievements::LoadFrom(list, file, 0x534507EF);
    CHECK(Achievements::UnlockTime(33) == time && Achievements::UnlockTime(27) == 0);
    CHECK(!Achievements::PopUnlocked(popped)); // loading queues nothing

    // A damaged file keeps what it can read.
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << "{ \"achievements\": [ { \"id\": 27, \"unlocked\": 133500000000000000 }, { \"id\": \"x\" }, { garbage";
    }
    Achievements::LoadFrom(list, file, 0x534507EF);
    CHECK(Achievements::UnlockTime(27) == 133500000000000000ull && Achievements::UnlockTime(33) == 0);

    // Multiplayer-only achievements leave the offline total.
    std::vector<Achievements::Info> marked = list;
    marked[0].multiplayer = true;
    Achievements::LoadFrom(marked, file, 0x534507EF);
    CHECK(Achievements::TotalGamerscore() == 60 && Achievements::OfflineGamerscore() == 60u - marked[0].gamerscore);

    std::filesystem::remove_all(dir);
    if (g_failures == 0)
        std::printf("achievements: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
