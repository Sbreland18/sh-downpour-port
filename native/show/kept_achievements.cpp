#include "kept_achievements.h"

#include "../../runtime/kernel/achievements.h" // the engine has a file of that name, too
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Native::Show
{
    Earned KeepAchievements(const std::filesystem::path& file, const std::filesystem::path& data)
    {
        constexpr uint32_t kTitle = 0x4B4E0823, kEnglish = 1;
        constexpr uint16_t kMost = 100;
        std::vector<::Achievements::Info> all;
        if (data.empty())
            for (uint16_t id = 1; id <= kMost; id++) // kept all the same
                all.emplace_back().id = id;
        else
        {
            std::ifstream from(data, std::ios::binary);
            const std::vector<char> bytes{ std::istreambuf_iterator<char>(from), {} };
            if (std::string why; !::Achievements::ParseXdbf(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), kEnglish, all, why))
                throw std::runtime_error("the achievements' names cannot be read: " + why);
        }
        ::Achievements::LoadFrom(all, file, kTitle);
        Earned earned;
        for (const ::Achievements::Info& one : all)
            if (const uint64_t when = ::Achievements::UnlockTime(one.id))
                earned[one.id] = when;
        return earned;
    }

    void KeepNew(const Earned& now)
    {
        for (const auto& [id, when] : now)
            if (!::Achievements::UnlockTime(uint16_t(id)))
                ::Achievements::Unlock(uint16_t(id));
    }
}
