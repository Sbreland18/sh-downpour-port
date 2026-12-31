#include "content.h"

#include "text.h"

namespace Native
{
    GameContent::GameContent(const std::filesystem::path& folder) : m_folder(folder)
    {
        for (const auto& file : std::filesystem::directory_iterator(folder))
            if (file.is_regular_file() && Folded(file.path().extension().u16string()) == u".xxx")
                m_files.emplace(Folded(file.path().stem().u16string()), file.path());
    }

    const std::filesystem::path* GameContent::Find(const std::u16string& package) const
    {
        const auto found = m_files.find(Folded(package));
        return found == m_files.end() ? nullptr : &found->second;
    }
}
