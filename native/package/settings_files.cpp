#include "settings_files.h"

#include "byte_reader.h"
#include "text.h"

namespace Native
{
    const std::u16string* SettingsSection::Find(const std::u16string& key) const
    {
        const std::u16string wanted = Folded(key);
        for (size_t i = m_folded.size(); i-- > 0;)
            if (m_folded[i] == wanted)
                return &m_entries[i].second;
        return nullptr;
    }

    std::vector<const std::u16string*> SettingsSection::List(const std::u16string& key) const
    {
        const std::u16string wanted = Folded(key);
        std::vector<const std::u16string*> values;
        for (size_t i = 0; i < m_folded.size(); i++)
            if (m_folded[i] == wanted)
                values.push_back(&m_entries[i].second);
        return values;
    }

    void SettingsSection::Add(std::u16string key, std::u16string value)
    {
        m_folded.push_back(Folded(key));
        m_entries.emplace_back(std::move(key), std::move(value));
    }

    void SettingsSection::Remove(const std::u16string& key)
    {
        const std::u16string wanted = Folded(key);
        for (size_t i = m_folded.size(); i-- > 0;)
            if (m_folded[i] == wanted)
            {
                m_folded.erase(m_folded.begin() + ptrdiff_t(i));
                m_entries.erase(m_entries.begin() + ptrdiff_t(i));
            }
    }

    void SettingsSection::Set(const std::u16string& key, const std::u16string& value) // 82306590
    {
        if (std::u16string* present = const_cast<std::u16string*>(Find(key)); !present)
            Add(key, value);
        else if (Folded(*present) != Folded(value))
            *present = value;
    }

    namespace
    {
        std::u16string ReadText(ByteReader& in)
        {
            const int32_t length = in.I32();
            if (length > 0 || size_t(-int64_t(length)) > in.Left() / 2)
                throw FormatError("a text of the settings has an impossible length at " + std::to_string(in.At() - 4));
            const auto bytes = in.Take(size_t(-int64_t(length)) * 2);
            std::u16string text;
            for (size_t i = 0; i < bytes.size(); i += 2)
                text.push_back(char16_t(bytes[i] | bytes[i + 1] << 8));
            if (!text.empty())
            {
                if (text.back() != 0)
                    throw FormatError("a text of the settings without its end at " + std::to_string(in.At()));
                text.pop_back();
            }
            return text;
        }
    }

    SettingsFiles SettingsFiles::Parse(std::span<const uint8_t> bytes)
    {
        SettingsFiles all;
        ByteReader in(bytes);
        for (uint32_t files = in.Count(8); files > 0; files--)
        {
            const std::u16string file = ReadText(in);
            for (uint32_t sections = in.Count(8); sections > 0; sections--)
            {
                SettingsSection& section = all.Make(file, ReadText(in));
                for (uint32_t entries = in.Count(8); entries > 0; entries--)
                {
                    std::u16string key = ReadText(in);
                    section.Add(std::move(key), ReadText(in));
                }
            }
        }
        if (in.Left() != 0)
            throw FormatError("the settings go on after their end");
        return all;
    }

    const SettingsSection* SettingsFiles::Find(const std::u16string& file, const std::u16string& section) const
    {
        const std::u16string wanted_file = Folded(file), wanted = Folded(section);
        for (const File& f : m_files)
            if (Folded(f.name) == wanted_file)
                for (const auto& [name, s] : f.sections)
                    if (Folded(name) == wanted)
                        return &s;
        return nullptr;
    }

    SettingsSection& SettingsFiles::Make(const std::u16string& file, const std::u16string& section)
    {
        if (const SettingsSection* s = Find(file, section))
            return const_cast<SettingsSection&>(*s);
        const std::u16string wanted = Folded(file);
        File* f = nullptr;
        for (File& known : m_files)
            if (Folded(known.name) == wanted)
                f = &known;
        if (!f)
        {
            f = &m_files.emplace_back();
            f->name = file;
        }
        return f->sections.emplace_back(section, SettingsSection()).second;
    }

    SettingsSection* SettingsFiles::Change(const std::u16string& file, const std::u16string& section)
    {
        const std::u16string wanted = Folded(file);
        for (const File& f : m_files)
            if (Folded(f.name) == wanted)
            {
                m_changes++;
                return &Make(file, section);
            }
        return nullptr;
    }

    // 82343110; the four names that it compares first (Engine, Editor's place aside, Input, Game, UI) lead to texts of this form too.
    std::u16string SettingsFiles::FileFor(const std::u16string& config_name) { return u"..\\..\\SHGame\\Config\\Xe-SH" + config_name + u".ini"; }

    const std::u16string* SettingsFiles::Setting(const std::u16string& config_name, const std::u16string& section, const std::u16string& key) const
    {
        const SettingsSection* const about = Find(FileFor(config_name), section);
        return about ? about->Find(key) : nullptr;
    }

    bool SettingsFiles::IsOn(const std::u16string* setting)
    {
        const std::u16string text = setting ? Folded(*setting) : std::u16string();
        return text == u"true" || text == u"yes" || text == u"on" || text == u"1";
    }
}
