#pragma once
// The words under a video (OurEngine.SubtitlesResourceObject), painted with a font of the game. 82A0BF18

#include "byte_reader.h"
#include "drawing.h"
#include "fields.h"

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace Native
{
    // An Engine.Font: where its letters are on its pictures
    struct LetterFont
    {
        struct Letter
        {
            int32_t left = 0, top = 0, width = 0, height = 0, lower = 0; // in its picture; how far below the line's upper edge it begins
            uint8_t page = 0;
        };
        std::vector<Letter> letters;
        std::map<char16_t, uint16_t> places; // of characters in `letters`; if there are none, a character's own number is its place
        bool placed = false;
        std::vector<std::array<int32_t, 2>> sizes;  // of the pictures
        std::shared_ptr<Flash::Movie> movie;        // has them as its pictures, by their numbers
        int32_t between = 0;                        // letters, added to their width
        int32_t highest = 0;                        // letter
        float size = 0;                             // that it was made with

        const Letter* Of(char16_t c) const;
        std::array<int32_t, 2> Measure(const std::u16string& line) const; // 827BD3D0
    };
    // What a font keeps behind its variables: pairs of a character and its place. Both throw FormatError
    std::map<char16_t, uint16_t> ReadPlaces(ByteReader in);
    LetterFont ReadFont(ScriptMachine& m, ScriptObject& font);

    class VideoWords
    {
    public:
        static constexpr float kWidth = 1280, kHeight = 720; // of the picture that Draw is for

        // The font, and what the settings say. `language` as in INT
        void Prepare(ScriptMachine& m, const std::u16string& language);
        const LetterFont& Font() const { return m_font; }
        const std::u16string& Pictures() const { return m_path; } // the path of Font().movie, if it were an object
        // Those of the video in this file, if it has any. 82A0B698
        void Take(ScriptMachine& m, const std::u16string& language, const std::u16string& file);
        std::vector<Flash::Command> Draw(double seconds) const;

    private:
        struct Record
        {
            std::u16string text;
            float from = 0, to = 0;
        };
        LetterFont m_font;
        std::u16string m_path;
        std::vector<Record> m_records;
        float m_size = 24, m_place = 0.9f; // FontSize, VerticalAlign
        int32_t m_apart = 0;               // LinesVerticalSpacing
    };
}
