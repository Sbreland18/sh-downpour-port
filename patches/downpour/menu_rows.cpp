// The port's rows in the title's own menus: PC SETTINGS in the main menu and the pause menu
// (graphics.ini PcSettingsInOptions), ACHIEVEMENTS in the pause menu (AchievementsInPauseMenu), and
// the QUIT row both menus already have but hide on a console.
//
// The menus are Scaleform movies inside the title's packages. Their bytes reach the movie player
// through sub_829812B0(r3 opener, r4 path), which finds the movie object and makes a memory file:
//   82981538 lwz r11,64(r30) / lwz r9,60(r30) / ... / stw r11,12(r31) (size) / stw r9,8(r31) (bytes)
// For the two menus, known by a hash of their bytes, the file is pointed at an edited copy in
// memory: one more button object for each row, one more script block for the frame. Nothing is
// written to disk, and a menu whose bytes differ is left as it is.
//
// The scripts talk to the title through flash.external.ExternalInterface.call("Translate", key),
// as the title's own buttons do for their text. It arrives in UGuiClient::execTranslate:
//   82A34AD0 mflr r12 / bl 0x82fe9724 / stwu r1,-176(r1) / lwz r11,24(r4) / ... / mr r27,r5
//   82A34BC8 addi r4,r1,104 / mr r3,r27 / bl 0x823efc40      (the text goes to the FString at r5)
// A key the title does not know comes back inside the text, so the port's own keys are found there:
// "downpour.text.*" gets the row's name and "downpour.open.*" opens the page.

#include "achievement_list.h"
#include "guest_memory.h"
#include "log.h"
#include "pc_settings.h"
#include "port_config.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

extern "C" void __imp__sub_829812B0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_82A34AD0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_8230DDB8(PPCContext& ctx, uint8_t* base); // FString(const char*)
extern "C" void __imp__sub_823EFC40(PPCContext& ctx, uint8_t* base); // FString::operator=
extern "C" void __imp__sub_82B24318(PPCContext& ctx, uint8_t* base); // ~FString

namespace
{
    using Bytes = std::vector<uint8_t>;

    void Put16(Bytes& b, uint32_t v) { b.push_back(uint8_t(v)), b.push_back(uint8_t(v >> 8)); }
    void Put32(Bytes& b, uint32_t v) { Put16(b, v), Put16(b, v >> 16); }
    void PutText(Bytes& b, const std::string& s) { b.insert(b.end(), s.c_str(), s.c_str() + s.size() + 1); }
    void Append(Bytes& b, const Bytes& more) { b.insert(b.end(), more.begin(), more.end()); }
    uint32_t Get16(const Bytes& b, size_t at) { return b[at] | b[at + 1] << 8; }
    uint32_t Get32(const Bytes& b, size_t at) { return Get16(b, at) | Get16(b, at + 2) << 16; }
    void Set32(Bytes& b, size_t at, uint32_t v)
    {
        for (int i = 0; i < 4; i++)
            b[at + size_t(i)] = uint8_t(v >> (8 * i));
    }

    // ActionScript 2 bytecode (SWF file format, version 8).
    struct Script
    {
        Bytes code;
        Script& Op(uint8_t op) { return code.push_back(op), *this; }
        Script& Push(const Bytes& value)
        {
            Op(0x96), Put16(code, uint32_t(value.size()));
            return Append(code, value), *this;
        }
        Script& Text(const std::string& s)
        {
            Bytes v{0};
            return PutText(v, s), Push(v);
        }
        Script& Int(int32_t n)
        {
            Bytes v{7};
            return Put32(v, uint32_t(n)), Push(v);
        }
        Script& Bool(bool on) { return Push({5, uint8_t(on)}); }
        Script& Variable(const std::string& s) { return Text(s).Op(0x1C); }
        Script& Member(const std::string& s) { return Text(s).Op(0x4E); }
        Script& SetVariable() { return Op(0x1D); }
        Script& SetMember() { return Op(0x4F); }
        // With the arguments, their number and the object on the stack.
        Script& Call(const std::string& method) { return Text(method).Op(0x52).Op(0x17); }
        Script& Function(const std::string& name, const Script& body)
        {
            Bytes head;
            PutText(head, name), Put16(head, 0), Put16(head, uint32_t(body.code.size()));
            Op(0x9B), Put16(code, uint32_t(head.size()));
            Append(code, head), Append(code, body.code);
            return *this;
        }
        // name.member = value
        Script& Place(const std::string& name, int32_t y) { return Variable(name).Text("_y").Int(y).SetMember(); }
        Script& Show(const std::string& name) { return Variable(name).Text("visible").Bool(true).SetMember(); }
    };

    void PutTag(Bytes& b, uint32_t tag, const Bytes& body)
    {
        Put16(b, tag << 6 | 63), Put32(b, uint32_t(body.size()));
        Append(b, body);
    }

    // PlaceObject2 of button `character` with the settings the title's own rows have.
    Bytes PlaceButton(uint32_t character, uint32_t depth, int32_t x, int32_t y, const std::string& name, const std::string& key)
    {
        Bytes b{0xA6}; // clip actions, name, matrix, character
        Put16(b, depth), Put16(b, character);
        // The matrix: no scale, no rotation, then the width of the numbers and the place in twips.
        const uint32_t tx = uint32_t(x * 20) & 0x1FFFF, ty = uint32_t(y * 20) & 0x1FFFF;
        const uint64_t bits = (uint64_t(17) << 34 | uint64_t(tx) << 17 | ty) << 7; // 2 + 5 + 17 + 17 bits in 48
        for (int i = 5; i >= 0; i--)
            b.push_back(uint8_t(bits >> (8 * i)));
        PutText(b, name);
        Script s;
        for (const char* off : {"disableConstraints", "disabled", "disableFocus", "toggle"})
            s.Text(off).Bool(false).SetVariable();
        s.Text("labelID").Text(key).SetVariable();
        s.Text("visible").Bool(true).SetVariable().Op(0);
        constexpr uint32_t kConstruct = 0x00040000;
        Put16(b, 0), Put32(b, kConstruct), Put32(b, kConstruct), Put32(b, uint32_t(s.code.size()));
        Append(b, s.code), Put32(b, 0);
        return b;
    }

    struct Row
    {
        const char* name;
        int32_t y;
        const char* text = nullptr; // a new row: its text and what it opens
        const char* open = nullptr;
    };

    // Adds the new rows to the sprite that holds the menu, before the end of its first frame.
    bool Edit(Bytes& movie, uint32_t sprite, uint32_t button, int32_t x, uint32_t depth, const std::vector<Row>& rows)
    {
        Bytes add;
        Script script;
        for (const Row& row : rows)
        {
            if (row.text)
            {
                PutTag(add, 26, PlaceButton(button, depth++, x, row.y, row.name, row.text));
                const std::string handler = std::string("Open_") + row.name;
                script.Function(handler, Script().Text(row.open).Text("Translate").Int(2).Variable("flash").Member("external")
                                             .Member("ExternalInterface").Call("call"));
                script.Text(handler).Variable("this").Text("press").Int(3).Variable(row.name).Call("addEventListener");
            }
            else
                script.Place(row.name, row.y);
        }
        script.Show("btnQuit").Op(0);
        PutTag(add, 12, script.code);

        const uint32_t rect_bits = movie[8] >> 3;
        for (size_t at = 8 + (5 + 4 * rect_bits + 7) / 8 + 4; at + 6 < movie.size();)
        {
            const uint32_t head = Get16(movie, at);
            const bool wide = (head & 63) == 63;
            const size_t body = at + (wide ? 6 : 2), size = wide ? Get32(movie, at + 2) : head & 63;
            if (head >> 6 != 39 || Get16(movie, body) != sprite)
            {
                at = body + size;
                continue;
            }
            for (size_t in = body + 4; in + 2 <= body + size;)
            {
                const uint32_t h = Get16(movie, in);
                if (h >> 6 == 1) // ShowFrame
                {
                    if (!wide)
                        return false;
                    movie.insert(movie.begin() + ptrdiff_t(in), add.begin(), add.end());
                    Set32(movie, at + 2, uint32_t(size + add.size()));
                    Set32(movie, 4, uint32_t(movie.size()));
                    return true;
                }
                in += (h & 63) == 63 ? 6 + Get32(movie, in + 2) : 2 + (h & 63);
            }
            return false;
        }
        return false;
    }

    constexpr Row kPcSettings{"btnPcSettings", 0, "downpour.text.pc_settings", "downpour.open.pc_settings"};
    constexpr Row kAchievements{"btnAchievements", 0, "downpour.text.achievements", "downpour.open.achievements"};

    // Rows top to bottom, `step` apart.
    std::vector<Row> Stack(std::vector<Row> rows, double top, double step)
    {
        for (size_t i = 0; i < rows.size(); i++)
            rows[i].y = int32_t(top + step * double(i));
        return rows;
    }

    // Main menu: movie "main_menu", sprite 3, buttons are character 2 at x -340, from -35 to 232.
    bool EditMainMenu(Bytes& movie)
    {
        std::vector<Row> rows{{"btnContinue", 0}, {"btnNewGame", 0}, {"btnLoadGame", 0}, {"btnOptions", 0}};
        if (Port::Config::Get().pc_settings_in_options)
            rows.push_back(kPcSettings);
        rows.push_back({"btnExtras", 0}), rows.push_back({"btnQuit", 0});
        return Edit(movie, 3, 2, -340, 20, Stack(rows, -58, 290.0 / double(rows.size() - 1)));
    }

    // Pause menu: movie "ingame_menu", sprite 4, buttons are character 2 at x -350, from -300 to -50.
    bool EditPauseMenu(Bytes& movie)
    {
        std::vector<Row> rows{{"btnResume", 0}, {"btnLoadGame", 0}, {"btnOptions", 0}};
        if (Port::Config::Get().pc_settings_in_options)
            rows.push_back(kPcSettings);
        if (Port::Config::Get().achievements_in_pause_menu)
            rows.push_back(kAchievements);
        rows.push_back({"btnStats", 0}), rows.push_back({"btnMainMenu", 0}), rows.push_back({"btnQuit", 0});
        return Edit(movie, 4, 2, -350, 20, Stack(rows, -320, 315.0 / double(rows.size() - 1)));
    }

    // In-game HUD: movie "PersistentGui.Resources.HUD". The subtitles are the main sprite's object
    //   PlaceObject2 depth 9 character 34 name "subtitles", at 0x16CF, its matrix at 0x16DA:
    //   C8 FF FE 40 00 10 3A 98 40 38      18 bit scale 0.99997, 1.0, no rotation, 16 bit place 15000, 16440
    // Character 34 holds a text field 1095 by 80, DefineEditText at 0xF5C: font height 640 at 0xF71 and
    // size="32" in its first text. The object's scale only widens the field (its script keeps the letters'
    // size), to the right and down, so it takes the font's growth and the place moves back by half of it.
    bool EditSubtitles(Bytes& movie)
    {
        constexpr uint8_t kMatrix[] = {0xC8, 0xFF, 0xFE, 0x40, 0x00, 0x10, 0x3A, 0x98, 0x40, 0x38};
        constexpr size_t kAt = 0x16DA;
        constexpr size_t kHeight = 0xF71, kText = 0xF5C, kTextEnd = 0xFFB;
        constexpr char kSize[] = "size=\"32\"";
        const auto size = std::search(movie.begin() + kText, movie.begin() + kTextEnd, kSize, kSize + sizeof(kSize) - 1);
        if (std::memcmp(movie.data() + kAt, kMatrix, sizeof(kMatrix)) != 0 || Get16(movie, kHeight) != 640 || size == movie.begin() + kTextEnd)
            return false;
        const double scale = Port::Config::Get().subtitle_size == Port::Config::SubtitleSize::Large ? 1.2 : 1.35;
        const uint32_t s = uint32_t(scale * 65536.0), x = uint32_t(15000 - (scale - 1.0) * 547.5 * 20), y = uint32_t(16440 - (scale - 1.0) * 40 * 20);
        const uint32_t points = uint32_t(32 * scale + 0.5);
        movie[kHeight] = uint8_t(points * 20), movie[kHeight + 1] = uint8_t(points * 20 >> 8);
        size[6] = uint8_t('0' + points / 10), size[7] = uint8_t('0' + points % 10);
        const std::pair<uint32_t, int> fields[] = {{1, 1}, {18, 5}, {s, 18}, {s, 18}, {0, 1}, {16, 5}, {x, 16}, {y, 16}};
        size_t bit = 0;
        for (const auto& [value, count] : fields)
            for (int i = count - 1; i >= 0; i--, bit++)
            {
                uint8_t& b = movie[kAt + bit / 8];
                const uint8_t mask = uint8_t(0x80 >> (bit % 8));
                b = uint8_t((value >> i & 1) != 0 ? b | mask : b & ~mask);
            }
        return true;
    }

    // Pointing at a button selects it (menu_mouse.cpp). The title's movies share one button class. Its
    // handleMouseRollOver only changes the button's look, while its handleMousePress gives it the focus:
    //   Push this, '_disableFocus' / GetMember / Not / Not / If +20 / Push this, 1, 'Selection' / GetVariable /
    //   Push 'setFocus' / CallMethod / Pop
    // Those 35 bytes, which have no address in them, replace the start of the first function's work, and a
    // jump skips the rest of it. Both functions are checked whole; -1 is the number of a word, which differs.
    void SelectOnRollOver(uint8_t* data, size_t size)
    {
        static constexpr int16_t kRollOver[] = {
            0x96, 4, 0, 4, 1, 8, -1, 0x4E, 0x12, 0x4C, 0x12, 0x9D, 2, 0, 10, 0, 0x17,                      // not focused, or
            0x96, 4, 0, 4, 1, 8, -1, 0x4E, 0x12, 0x4C, 0x9D, 2, 0, 15, 0, 0x17,                            // not shown focused
            0x96, 4, 0, 4, 1, 8, -1, 0x4E, 0x96, 1, 0, 2, 0x49, 0x12, 0x12, 0x9D, 2, 0, 16, 0,             // and an indicator
            0x96, 11, 0, 8, -1, 7, 1, 0, 0, 0, 4, 1, 8, -1, 0x52, 0x17,                                    // setState("over")
            0x96, 13, 0, 8, -1, 8, -1, 8, -1, 4, 2, 7, 2, 0, 0, 0, 0x43,                                   // {type: "rollOver", ...}
            0x96, 9, 0, 7, 1, 0, 0, 0, 4, 1, 8, -1, 0x52, 0x17};                                           // dispatchEvent
        static constexpr int16_t kFocus[] = {0x96, 4, 0, 4, 1, 8, -1, 0x4E, 0x12, 0x12, 0x9D, 2, 0, 20, 0, 0x96, 9, 0, 4, 1,
                                             7, 1, 0, 0, 0, 8, -1, 0x1C, 0x96, 2, 0, 8, -1, 0x52, 0x17};
        constexpr size_t kLength = std::size(kRollOver), kPress = 308; // from one to the other
        static_assert(kLength == 100 && std::size(kFocus) == 35);
        const auto matches = [](const uint8_t* at, const auto& what)
        {
            for (size_t i = 0; i < std::size(what); i++)
                if (what[i] >= 0 && at[i] != what[i])
                    return false;
            return true;
        };
        for (size_t at = 0; at + kPress + std::size(kFocus) <= size; at++)
            if (data[at] == 0x96 && matches(data + at, kRollOver) && matches(data + at + kPress, kFocus))
            {
                std::memcpy(data + at, data + at + kPress, std::size(kFocus));
                const uint8_t jump[] = {0x99, 2, 0, uint8_t(kLength - std::size(kFocus) - 5), 0};
                std::memcpy(data + at + std::size(kFocus), jump, sizeof(jump));
                static uint32_t s_count = 0;
                if (s_count++ == 0)
                    LOG_PATCH(INFO, "Menu mouse: pointing at a button selects it");
                return;
            }
    }

    uint64_t Hash(const uint8_t* data, size_t size)
    {
        uint64_t h = 0xCBF29CE484222325ull; // FNV-1a
        for (size_t i = 0; i < size; i++)
            h = (h ^ data[i]) * 0x100000001B3ull;
        return h;
    }

    struct Menu
    {
        const char* name;
        uint32_t size;
        uint64_t hash;
        bool (*edit)(Bytes&);
        const char* what = "added the port's rows";
    };
    constexpr Menu kMenus[] = {{"main menu", 17518, 0x12F5477E297AB13Aull, EditMainMenu},
                               {"pause menu", 17742, 0x0716F28B5E6AC919ull, EditPauseMenu},
                               {"subtitles", 93689, 0x5012691BEBD64A50ull, EditSubtitles, "larger"}};

    // Row names in the title's languages (port_config.h language), as UTF-16.
    struct Names
    {
        uint32_t language;
        const char16_t *settings, *achievements;
    };
    constexpr Names kNames[] = {{1, u"PC Settings", u"Achievements"},
                                {3, u"PC-Einstellungen", u"Erfolge"},
                                {4, u"Param\u00E8tres PC", u"Succ\u00E8s"},
                                {5, u"Ajustes de PC", u"Logros"},
                                {6, u"Impostazioni PC", u"Obiettivi"},
                                {9, u"Configura\u00E7\u00F5es do PC", u"Conquistas"}};

    // Gives the FString at `text` a new value, the way execTranslate does with its own result.
    void SetText(PPCContext& ctx, uint8_t* base, uint32_t text, const std::u16string& value)
    {
        static const uint32_t s_letters = GuestMemory::Alloc(64);
        if (s_letters == 0 || value.size() >= 64)
            return;
        for (uint32_t i = 0; i < 64; i++)
            PPC_STORE_U8(s_letters + i, i < value.size() ? 'x' : 0);
        PPCContext call = ctx;
        call.r1.u64 = ctx.r1.u32 - 256;
        const uint32_t temporary = call.r1.u32 + 128;
        call.r3.u64 = temporary, call.r4.u64 = s_letters;
        __imp__sub_8230DDB8(call, base);
        for (uint32_t i = 0; i < value.size(); i++)
            PPC_STORE_U16(PPC_LOAD_U32(temporary) + i * 2, value[i]);
        call.r3.u64 = text, call.r4.u64 = temporary;
        __imp__sub_823EFC40(call, base);
        call.r3.u64 = temporary;
        __imp__sub_82B24318(call, base);
    }
}

PPC_FUNC(sub_829812B0)
{
    __imp__sub_829812B0(ctx, base);
    const uint32_t file = ctx.r3.u32;
    if (file == 0 || PPC_LOAD_U32(file) != 0x821B9690u) // the memory file's class: lis r10,-32228 / addi r7,r10,-26992
        return;
    const uint32_t bytes = PPC_LOAD_U32(file + 8), size = PPC_LOAD_U32(file + 12);
    for (const Menu& menu : kMenus)
    {
        if (size != menu.size || Hash(base + bytes, size) != menu.hash)
            continue;
        static std::mutex s_lock;
        // Kept for the run: the title keeps pointers into them.
        static std::map<std::pair<const char*, int>, std::pair<uint32_t, uint32_t>> s_edited;
        const auto subtitles = Port::Config::Get().subtitle_size;
        if (menu.edit == EditSubtitles && subtitles == Port::Config::SubtitleSize::Normal)
            break;
        std::lock_guard lock(s_lock);
        auto [it, fresh] = s_edited.try_emplace({menu.name, menu.edit == EditSubtitles ? int(subtitles) : 0}, 0u, 0u);
        if (fresh)
        {
            Bytes movie(base + bytes, base + bytes + size);
            const uint32_t copy = menu.edit(movie) ? GuestMemory::Alloc(uint32_t(movie.size())) : 0;
            if (copy != 0)
            {
                std::memcpy(base + copy, movie.data(), movie.size());
                it->second = {copy, uint32_t(movie.size())};
                LOG_PATCH(INFO, "%s: %s (%u bytes, was %u)", menu.name, menu.what, uint32_t(movie.size()), size);
            }
            else
                LOG_PATCH(ERROR, "%s: could not be changed; left as it is", menu.name);
        }
        if (it->second.first != 0)
        {
            PPC_STORE_U32(file + 8, it->second.first);
            PPC_STORE_U32(file + 12, it->second.second);
        }
        break;
    }
    SelectOnRollOver(base + PPC_LOAD_U32(file + 8), PPC_LOAD_U32(file + 12));
}

PPC_FUNC(sub_82A34AD0)
{
    const uint32_t result = ctx.r5.u32;
    __imp__sub_82A34AD0(ctx, base);
    const uint32_t letters = PPC_LOAD_U32(result), count = PPC_LOAD_U32(result + 4);
    if (letters == 0 || count < 10 || count > 200)
        return;
    std::string text;
    for (uint32_t i = 0; i + 1 < count; i++)
        text += char(PPC_LOAD_U16(letters + i * 2));
    const size_t key = text.find("downpour.");
    if (key == std::string::npos)
        return;
    const bool settings = text.find("pc_settings", key) != std::string::npos;
    if (text.compare(key + 9, 5, "open.") == 0)
    {
        LOG_PATCH(INFO, "menu row: opening %s", settings ? "PC Settings" : "the achievement list");
        if (settings)
            Port::PcSettings::RequestOpen();
        else if (!Port::AchievementList::IsOpen())
            Port::AchievementList::RequestToggle();
        return;
    }
    const Names* names = &kNames[0];
    for (const Names& n : kNames)
        if (n.language == Port::Config::Get().language)
            names = &n;
    SetText(ctx, base, result, settings ? names->settings : names->achievements);
}
