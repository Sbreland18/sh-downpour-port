#pragma once
// The title's settings (.ini) and texts (.int). On the console all of them are in one file per language, CookedXenon/Coalesced_<language>.bin:
// counts and lengths big-endian, texts as 16-bit characters with the low byte first and a closing zero, their length negative.
//   u32 files; each: name, u32 sections; each: name, u32 entries; each: key, value
// A key may be there several times: that is a list.

#include <cstdint>
#include <deque>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Native
{
    // Names of files, sections and keys do not tell capitals from small letters.
    class SettingsSection
    {
    public:
        // The value of the last such entry; null if there is none.
        const std::u16string* Find(const std::u16string& key) const;
        // All values of a list, in the file's order.
        std::vector<const std::u16string*> List(const std::u16string& key) const;
        void Add(std::u16string key, std::u16string value);
        void Remove(const std::u16string& key); // all of a list
        // Changes the last such entry, or adds one. A value that differs only in capitals stays as it is.
        void Set(const std::u16string& key, const std::u16string& value);
        const std::vector<std::pair<std::u16string, std::u16string>>& Entries() const { return m_entries; }

    private:
        std::vector<std::pair<std::u16string, std::u16string>> m_entries;
        std::vector<std::u16string> m_folded; // the keys in small letters
    };

    class SettingsFiles
    {
    public:
        // Throws FormatError.
        static SettingsFiles Parse(std::span<const uint8_t> bytes);

        const SettingsSection* Find(const std::u16string& file, const std::u16string& section) const;
        SettingsSection& Make(const std::u16string& file, const std::u16string& section);
        // For changing: a new section if there is none, but null when there is no such file. 823051C4: with all files in one the original
        // makes no others.
        SettingsSection* Change(const std::u16string& file, const std::u16string& section);
        // The settings file that a class with `config(name)` uses: "..\..\SHGame\Config\Xe-SHEngine.ini" for Engine.
        static std::u16string FileFor(const std::u16string& config_name);
        // One setting of the class's section there, or null, and whether it says yes (823070D0)
        const std::u16string* Setting(const std::u16string& config_name, const std::u16string& section, const std::u16string& key) const;
        static bool IsOn(const std::u16string* setting);

        struct File
        {
            std::u16string name;
            std::deque<std::pair<std::u16string, SettingsSection>> sections;
        };
        const std::deque<File>& Files() const { return m_files; }
        size_t Changes() const { return m_changes; } // how often a section was asked for to change it

    private:
        std::deque<File> m_files;
        size_t m_changes = 0;
    };
}
