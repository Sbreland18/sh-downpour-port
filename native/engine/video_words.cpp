#include "video_words.h"

#include "settings_files.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string_view>
#include <variant>

namespace Native
{
    namespace
    {
        bool IsGap(char16_t c) { return c == 0 || c == u' ' || c == u'\t'; }

        float NumberOf(const std::u16string& text) { return float(std::atof(std::string(text.begin(), text.end()).c_str())); }
    }

    std::map<char16_t, uint16_t> ReadPlaces(ByteReader in)
    {
        std::map<char16_t, uint16_t> places;
        for (uint32_t count = in.Count(4); count; count--)
        {
            const char16_t c = in.U16();
            places[c] = in.U16();
        }
        return places;
    }

    const LetterFont::Letter* LetterFont::Of(char16_t c) const
    {
        constexpr size_t kUnknown = 127; // 827BC638: li r11,127
        size_t place = c;
        if (placed)
        {
            const auto one = places.find(c);
            place = one == places.end() ? kUnknown : one->second;
        }
        else if (c >= letters.size() || (letters[c].height == 0 && c >= u' '))
            place = kUnknown;
        return place < letters.size() && letters[place].page < sizes.size() ? &letters[place] : nullptr;
    }

    std::array<int32_t, 2> LetterFont::Measure(const std::u16string& line) const
    {
        int32_t width = 0;
        for (size_t i = 0; i < line.size(); i++)
            if (const Letter* const letter = Of(line[i]))
                width += letter->width + (IsGap(i + 1 < line.size() ? line[i + 1] : u'\0') ? 0 : between);
        return { width, line.empty() ? 0 : highest };
    }

    LetterFont ReadFont(ScriptMachine& m, ScriptObject& font)
    {
        LetterFont made;
        const ScriptArray& letters = Field<ScriptArray>(m, font, u"Characters");
        for (int32_t i = 0; i < letters.count; i++)
        {
            const Members one = InList(m, font, u"Characters", letters, i);
            made.letters.push_back({ one.Get<int32_t>(u"StartU"), one.Get<int32_t>(u"StartV"), one.Get<int32_t>(u"USize"), one.Get<int32_t>(u"VSize"), one.Get<int32_t>(u"VerticalOffset"), one.Get<uint8_t>(u"TextureIndex") });
            made.highest = std::max(made.highest, made.letters.back().height);
        }
        made.placed = Field<int32_t>(m, font, u"IsRemapped") != 0;
        if (made.placed && font.stored)
        {
            const Package& package = m.Program().PackageAt(font.stored.package);
            const PackageExport& object = package.Exports()[size_t(font.stored.object) - 1];
            made.places = ReadPlaces(ByteReader(package.Data(object), package.EndOfValues(object)));
        }
        made.between = Field<int32_t>(m, font, u"Kerning");
        made.size = Inside(m, font, u"ImportOptions").Get<float>(u"Height");
        made.movie = std::make_shared<Flash::Movie>();
        const ScriptArray& pictures = Field<ScriptArray>(m, font, u"Textures");
        for (int32_t i = 0; i < pictures.count; i++)
        {
            ScriptObject* const picture = m.Use(reinterpret_cast<ScriptObject* const*>(pictures.data)[i]);
            if (!picture)
                throw FormatError("a font without one of its pictures");
            const std::array size{ Field<int32_t>(m, *picture, u"SizeX"), Field<int32_t>(m, *picture, u"SizeY") };
            if (size[0] <= 0 || size[1] <= 0)
                throw FormatError("a font with an empty picture");
            made.sizes.push_back(size);
            Flash::Picture one;
            one.file = picture->path.substr(picture->path.rfind(u'.') + 1), one.width = uint16_t(size[0]), one.height = uint16_t(size[1]);
            made.movie->characters.emplace(uint16_t(i), std::move(one));
        }
        return made;
    }

    void VideoWords::Prepare(ScriptMachine& m, const std::u16string& language)
    {
        // 82A0B128 and 82A0B698
        const SettingsFiles* const settings = m.World().Settings();
        if (const SettingsSection* const about = settings ? settings->Find(SettingsFiles::FileFor(u"Engine"), u"VideoPlayerSubtitles") : nullptr)
        {
            const auto read = [&](const char16_t* key, auto& to) {
                if (const std::u16string* const text = about->Find(key))
                    to = std::remove_reference_t<decltype(to)>(NumberOf(*text));
            };
            read(u"FontSize", m_size), read(u"VerticalAlign", m_place), read(u"LinesVerticalSpacing", m_apart);
        }
        const std::u16string path = language == u"JPN" ? u"SubtitleResources.SubtitleFont_Unicode_jpn" : u"SubtitleResources.SubtitleFont_Unicode";
        if (ScriptObject* const font = m.World().Find(path))
            m_font = ReadFont(m, *m.Use(font)), m_path = path + u".Pictures";
    }

    void VideoWords::Take(ScriptMachine& m, const std::u16string& language, const std::u16string& file)
    {
        m_records.clear();
        const std::u16string name = file.substr(file.rfind(u'\\') + 1);
        ScriptObject* const words = m.Use(m.World().Find(u"SubtitleResources." + language + name.substr(0, name.find(u'.'))));
        if (!words)
            return;
        const ScriptArray& all = Field<ScriptArray>(m, *words, u"Records");
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, *words, u"Records", all, i);
            m_records.push_back({ one.Get<std::u16string>(u"Text"), one.Get<float>(u"StartTime"), one.Get<float>(u"EndTime") });
        }
    }

    std::vector<Flash::Command> VideoWords::Draw(double seconds) const
    {
        // 82A0BD50 halves the list, which is in order; the first that fits is found here, and no two do
        const auto now = std::ranges::find_if(m_records, [&](const Record& one) { return one.from <= float(seconds) && float(seconds) <= one.to; });
        if (now == m_records.end() || m_font.size <= 0)
            return {};
        std::vector<std::u16string> lines;
        for (std::u16string_view rest = now->text; !rest.empty();)
        {
            const size_t end = std::min(rest.find(u'\n'), rest.size());
            if (end > 0) // none that are empty
                lines.emplace_back(rest.substr(0, end));
            rest.remove_prefix(std::min(end + 1, rest.size()));
        }
        if (lines.empty())
            return {};
        const float scale = float(int(std::floor(m_size / m_font.size * std::min(1.0f, kWidth / 1280) * 10))) * 0.1f;
        int32_t y = int32_t(std::floor(kHeight * m_place)) - int32_t(float(int32_t(lines.size() - 1) * m_font.Measure(lines[0])[1]) * scale * 0.75f);

        std::map<uint8_t, Flash::Command> pages;
        for (const std::u16string& line : lines)
        {
            const auto [width, height] = m_font.Measure(line);
            float x = std::floor(kWidth * 0.5f) - float(width) * scale * 0.5f;
            for (size_t i = 0; i < line.size(); i++)
            {
                const LetterFont::Letter* const letter = m_font.Of(line[i]);
                if (!letter)
                    continue;
                if (letter->width > 0 && letter->height > 0)
                {
                    Flash::Command& to = pages[letter->page];
                    const std::array<int32_t, 2>& size = m_font.sizes[letter->page];
                    const uint32_t first = uint32_t(to.corners.size());
                    for (const auto& [right, low] : { std::array{ 0, 0 }, std::array{ 1, 0 }, std::array{ 1, 1 }, std::array{ 0, 1 } })
                        to.corners.push_back({ x + float(right * letter->width) * scale, float(y) + float(letter->lower + low * letter->height) * scale,
                                               float(letter->left + right * letter->width) / float(size[0]), float(letter->top + low * letter->height) / float(size[1]) });
                    for (const uint32_t corner : { 0u, 1u, 2u, 0u, 2u, 3u })
                        to.triangles.push_back(first + corner);
                }
                x += float(letter->width + (IsGap(i + 1 < line.size() ? line[i + 1] : u'\0') ? 0 : m_font.between)) * scale;
            }
            y += m_apart + int32_t(float(height) * scale * 0.75f);
        }
        std::vector<Flash::Command> made;
        for (auto& [page, command] : pages)
        {
            command.paint.kind = Flash::Fill::Clipped, command.paint.movie = m_font.movie, command.paint.part = { 0, 0, 1, 1 };
            command.paint.picture = &std::get<Flash::Picture>(m_font.movie->characters.at(page));
            made.push_back(std::move(command));
        }
        return made;
    }
}
