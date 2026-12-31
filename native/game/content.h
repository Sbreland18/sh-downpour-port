#pragma once
// The folder with the game's packages (CookedXenon).

#include <filesystem>
#include <map>
#include <string>

namespace Native
{
    class GameContent
    {
    public:
        explicit GameContent(const std::filesystem::path& folder); // throws std::filesystem::filesystem_error

        const std::filesystem::path* Find(const std::u16string& package) const; // by its name without the ending, in small or in capital letters
        bool Has(const std::u16string& package) const { return Find(package) != nullptr; }
        const std::filesystem::path& Folder() const { return m_folder; }
        size_t Count() const { return m_files.size(); }

    private:
        std::filesystem::path m_folder;
        std::map<std::u16string, std::filesystem::path> m_files;
    };
}
