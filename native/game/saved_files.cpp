#include "saved_files.h"

#include <fstream>
#include <iterator>
#include <system_error>

namespace Native
{
    namespace
    {
        constexpr const char16_t* kEnding = u".save";

        // Letters and digits stay, so that the files can be told from each other; everything else is written as its number
        std::u16string FileOf(const std::u16string& name)
        {
            constexpr const char16_t* kDigits = u"0123456789abcdef";
            std::u16string file;
            for (const char16_t c : name)
                if ((c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'_' || c == u'-')
                    file += c;
                else
                    file += u'%', file += kDigits[c >> 12], file += kDigits[c >> 8 & 15], file += kDigits[c >> 4 & 15], file += kDigits[c & 15];
            return file + kEnding;
        }
        std::u16string NameOf(const std::u16string& file)
        {
            std::u16string name;
            for (size_t i = 0; i < file.size(); i++)
            {
                if (file[i] != u'%' || i + 4 >= file.size())
                {
                    name += file[i];
                    continue;
                }
                uint32_t c = 0;
                for (size_t k = 1; k <= 4; k++)
                    c = c * 16 + uint32_t(file[i + k] <= u'9' ? file[i + k] - u'0' : file[i + k] - u'a' + 10);
                name += char16_t(c), i += 4;
            }
            return name;
        }
    }

    SavedFiles ReadSavedFiles(const std::filesystem::path& folder)
    {
        SavedFiles files;
        std::error_code error;
        for (const auto& one : std::filesystem::directory_iterator(folder, error))
        {
            const std::u16string title = one.path().filename().u16string(); // whole: a file whose name begins with the dot has no ending for the library
            if (!one.is_regular_file(error) || !title.ends_with(kEnding))
                continue;
            std::ifstream in(one.path(), std::ios::binary);
            const std::vector<char> bytes{ std::istreambuf_iterator<char>(in), {} };
            if (in.bad() || !in.is_open())
                continue;
            std::vector<std::byte>& file = files[NameOf(title.substr(0, title.size() - std::char_traits<char16_t>::length(kEnding)))];
            for (const char c : bytes)
                file.push_back(std::byte(c));
        }
        return files;
    }

    bool WriteSavedFiles(const std::filesystem::path& folder, const SavedFiles& now, SavedFiles& known)
    {
        bool good = true;
        for (const auto& [name, file] : now)
        {
            if (const auto before = known.find(name); before != known.end() && before->second == file)
                continue;
            std::error_code error;
            std::filesystem::create_directories(folder, error);
            const std::filesystem::path to = folder / FileOf(name);
            std::filesystem::path beside = to;
            beside += u".new";
            {
                std::ofstream out(beside, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
                if (!out.flush())
                {
                    good = false;
                    continue;
                }
            }
            std::filesystem::rename(beside, to, error);
            if (error)
                good = false, std::filesystem::remove(beside, error);
            else
                known[name] = file;
        }
        for (auto it = known.begin(); it != known.end();)
        {
            std::error_code error;
            if (!now.contains(it->first) && (std::filesystem::remove(folder / FileOf(it->first), error), !error))
                it = known.erase(it);
            else
                good = good && now.contains(it->first), ++it;
        }
        return good;
    }
}
