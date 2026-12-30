#include "main_menu_lists.h"

#include "collectibles.h"
#include "film_texts.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "level_steps.h"
#include "loading_game.h"
#include "loading_screens.h"
#include "main_menu.h"
#include "notices.h"
#include "player_settings.h"
#include "saving.h"
#include "sequences.h"
#include "sounds.h"
#include "statistics.h"
#include "text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        std::u16string Wide(std::string_view text) { return std::u16string(text.begin(), text.end()); }

        // 82ADD670 and 82ADDAA0: each of these letters in `form` becomes a number: a small one as it is, a large one with a zero before it
        struct Letter { char16_t small; int32_t value; };
        std::u16string InForm(std::u16string form, std::initializer_list<Letter> letters)
        {
            for (const auto& [small, value] : letters)
                form = Replaced(Replaced(form, std::u16string(1, small), Number(value)), std::u16string(1, char16_t(small - 32)), Wide(std::format("{:02}", value)));
            return form;
        }
        std::u16string TimeText(const std::u16string& form, int32_t hours, int32_t minutes, int32_t seconds) { return InForm(form, { { u'h', hours }, { u'm', minutes }, { u's', seconds } }); }
        std::u16string DateText(const std::u16string& form, int32_t day, int32_t month, int32_t year)
        {
            return Replaced(Replaced(InForm(form, { { u'd', day }, { u'm', month } }), u"y", Wide(std::format("{:02}", year % 100))), u"Y", Wide(std::format("{:04}", year)));
        }
        std::u16string LengthText(const std::u16string& form, float seconds) // 82ADDDF0
        {
            constexpr float kHours = 0x1.23456ap-12f, kMinutes = 0x1.111112p-6f; // -32244:19608, 18224
            const int32_t whole = WholeNumber(seconds), rest = whole - whole / 3600 * 3600;
            return TimeText(form, WholeNumber(float(whole) * kHours), WholeNumber(float(rest) * kMinutes), rest - rest / 60 * 60);
        }

        std::u16string Line(ScriptMachine& m, EngineState& state, const std::u16string& name) { return TextOf(m, state, m.NameFrom(name)); }

        // ---- What the game has counted: 82AC0C40 ----
        enum class Kind : uint8_t { Whole, Fraction, Time, Distance, Percents };
        struct Counted { const char16_t *of, *name; Kind kind; }; // `of`: the one before it that tells how much there is in all
        constexpr const char16_t *kTimes = u"player.spendtime.*", *kWays = u"player.distance.*", *kFound = u"items.pickedup.*", *kLamps = u"gadgets.used.*", *kKilled = u"enemy.killed.*";
        constexpr Counted kHealth = { nullptr, u"player.health", Kind::Percents }; // not in the main menu
        constexpr Counted kCounted[] = { // 82AC0880
            { nullptr, u"player.progress", Kind::Percents }, { nullptr, u"sidequest.*.finished", Kind::Whole },
            { nullptr, kTimes, Kind::Time }, { kTimes, u"player.spendtime.realworld", Kind::Time }, { kTimes, u"player.spendtime.otherworld", Kind::Time }, { kTimes, u"player.spendtime.diary", Kind::Time },
            { kTimes, u"player.spendtime.inventory", Kind::Time }, { kTimes, u"player.spendtime.books", Kind::Time },
            { nullptr, kWays, Kind::Distance }, { kWays, u"player.distance.walking", Kind::Distance }, { kWays, u"player.distance.running", Kind::Distance }, { kWays, u"player.distance.falling", Kind::Distance },
            { kWays, u"player.distance.sliding", Kind::Distance },
            { nullptr, u"puzzles.accomplished", Kind::Whole },
            { nullptr, kFound, Kind::Whole }, { kFound, u"items.pickedup.mystery", Kind::Whole }, { kFound, u"items.pickedup.puzzle", Kind::Whole }, { kFound, u"items.pickedup.gadget", Kind::Whole },
            { kFound, u"items.pickedup.map", Kind::Whole }, { kFound, u"items.pickedup.medikit", Kind::Whole }, { kFound, u"items.pickedup.weapon", Kind::Whole }, { kFound, u"items.pickedup.ammo", Kind::Whole },
            { nullptr, u"items.used.*", Kind::Whole },
            { nullptr, kLamps, Kind::Time }, { kLamps, u"gadgets.used.lighter", Kind::Time }, { kLamps, u"gadgets.used.flashlight", Kind::Time }, { kLamps, u"gadgets.used.uvlight", Kind::Time },
            { nullptr, u"items.smashed.weapon", Kind::Whole },
            { nullptr, kKilled, Kind::Whole }, { kKilled, u"enemy.killed.firearm.*", Kind::Whole }, { kKilled, u"enemy.killed.melee.*", Kind::Whole },
        };
        void AnswerStatistics(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question)
        {
            ScriptObject* const all = Statistics(m, state);
            if (!all)
                return;
            std::vector<Counted> wanted;
            if (IsInMainMenu(m, state))
            {
                if (ScriptObject* const last = NewestSave(m, state, -1))
                    RecallStatistics(m, *all, *last);
            }
            else
                wanted.push_back(kHealth);
            wanted.insert(wanted.end(), std::begin(kCounted), std::end(kCounted));
            std::map<std::u16string_view, float> values;
            Answers answers;
            for (const Counted& one : wanted)
            {
                float value = NumberOf(m, *all, m.NameFrom(one.name));
                values[one.name] = value;
                const auto rounded = [&] { return Number(WholeNumber(std::floor(value + 0.5f))); };
                std::u16string exact, text;
                const char16_t* kind = u"";
                switch (one.kind)
                {
                case Kind::Whole: exact = text = rounded(), kind = u"int"; break;
                case Kind::Fraction: exact = text = Wide(std::format("{:.2f}", double(value))), kind = u"float"; break;
                case Kind::Time: exact = Wide(std::format("{:.2f}", double(value))), text = LengthText(u"H:M:S", value), kind = u"time"; break;
                case Kind::Distance:
                    exact = Wide(std::format("{:.2f}", double(value))), kind = u"distance";
                    text = Wide(value < 1000.0f ? std::format("{:.1f}m", double(value)) : std::format("{:.1f}km", double(value) * 0.001));
                    break;
                case Kind::Percents:
                    value = value < 0.0f ? 0.0f : value >= 100.0f ? 100.0f : value;
                    exact = Wide(std::format("{:.2f}", double(value))), text = rounded() + u"%", kind = u"percents";
                }
                const std::u16string name = std::u16string(u"stats.") + one.name;
                std::u16string about;
                Say(about, u"ident", name), Say(about, u"label", Line(m, state, name)), Say(about, u"value", exact), Say(about, u"text", text), Say(about, u"type", std::u16string(kind));
                if (one.of)
                    if (const auto total = values.find(one.of); total != values.end())
                        Say(about, u"total", Wide(std::format("{:f}", double(total->second))));
                answers.push_back(Flash::Value(about));
            }
            Respond(m, state, client, question, std::move(answers));
        }

        // ---- What the player has won: 82AC49C8 ----
        void AnswerCollected(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question, const std::u16string& kind)
        {
            Answers answers;
            if (Folded(kind) == u"collectibles") // 82AC4650
            {
                constexpr int32_t kThings = 10;
                ScriptObject* const things = Collectibles(m, state);
                if (!things)
                    return;
                const ScriptArray& all = Field<ScriptArray>(m, *things, u"Items");
                for (int32_t i = 0; i < kThings; i++)
                {
                    const Members one = InList(m, *things, u"Items", all, i < all.count ? i : throw ScriptError("fewer things to collect than there are"));
                    const std::u16string name = one.Get<std::u16string>(u"TextID");
                    std::u16string about;
                    Say(about, u"image", u"image" + Number(i + 1));
                    for (const char16_t* const part : { u"label", u"text", u"desc" })
                        Say(about, part, Line(m, state, name + u"." + part));
                    Say(about, u"unlocked", one.Get<bool>(u"bUnlocked"));
                    answers.push_back(Flash::Value(about));
                }
            }
            else if (Folded(kind) == u"gallery")
            {
                const auto there = std::ranges::find_if(state.subsystems, [&](ScriptObject* one) { return As(m, one, u"SHGame.Gallery") != nullptr; });
                if (there == state.subsystems.end())
                    return;
                const uint32_t won = uint32_t(PlayerSetting(m, state, int32_t(Setting::Pictures)));
                const ScriptArray& all = Field<ScriptArray>(m, **there, u"Items");
                for (int32_t i = 0; i < all.count; i++)
                {
                    std::u16string name = m.World().Names().Text(reinterpret_cast<const ScriptName*>(all.data)[i]);
                    if (Folded(name) == u"vatragames")
                        name = u"vatragames.finished";
                    std::u16string about;
                    Say(about, u"image", u"image" + Number(i + 1));
                    for (const char16_t* const part : { u"label", u"desc" })
                        Say(about, part, Line(m, state, u"gameglobaltexts.gallery." + Replaced(name, u"finished", part)));
                    Say(about, u"unlocked", (won >> (uint32_t(i) % 32) & 1) != 0);
                    answers.push_back(Flash::Value(about));
                }
            }
            else
                return;
            Respond(m, state, client, question, std::move(answers));
        }

        // ---- Saved games: 82AC2B00, the oldest first ----
        void AnswerSaves(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question)
        {
            const std::u16string date = Line(m, state, u"formating.date"), time = Line(m, state, u"formating.time");
            std::vector<ScriptObject*> saves = OwnSaves(m, state);
            std::ranges::stable_sort(saves, [&](ScriptObject* one, ScriptObject* other) { return IsSavedBefore(m, *one, *other); });
            Answers answers;
            for (ScriptObject* const save : saves)
            {
                const auto text = [&](const char16_t* name) { return Field<std::u16string>(m, *save, name); };
                const auto whole = [&](const char16_t* name) { return Field<int32_t>(m, *save, name); };
                const Members saved = Inside(m, *save, u"save_timestamp");
                const auto when = [&](const char16_t* name) { return saved.Get<int32_t>(name); };
                int32_t progress = 0;
                const auto *keys = reinterpret_cast<const std::u16string*>(Field<ScriptArray>(m, *save, u"gamestats_keys").data), *values = reinterpret_cast<const std::u16string*>(Field<ScriptArray>(m, *save, u"gamestats_values").data);
                for (int32_t i = 0; i < Field<ScriptArray>(m, *save, u"gamestats_keys").count; i++)
                    if (Folded(keys[i]) == u"player.progress")
                    {
                        progress = std::clamp(WholeNumber(std::floor(ParseFloat(values[i]) + 0.5f)), 0, 100);
                        break;
                    }
                const auto difficulty = [&](const char16_t* kind, const char16_t* name) {
                    static constexpr const char16_t* kNames[] = { u"easy", u"normal", u"hard", u"unknown_difficulty" };
                    return Line(m, state, std::u16string(u"menu.new_game.") + kind + u"_difficulty." + kNames[std::min(uint32_t(whole(name)), 3u)]);
                };
                const std::u16string map = text(u"save_map"), name = text(u"save_name");
                std::u16string about;
                Say(about, u"maplabel", Line(m, state, u"gamesave." + map)), Say(about, u"mapdesc", Line(m, state, u"gamesave." + map + u"." + name));
                Say(about, u"map", map), Say(about, u"name", name), Say(about, u"file", text(u"save_path_short"));
                Say(about, u"savedate", DateText(date, when(u"Day"), when(u"Month"), when(u"Year")));
                Say(about, u"savetime", TimeText(time, when(u"Hour"), when(u"Minute"), when(u"Second")));
                Say(about, u"elapsed", LengthText(time, Field<float>(m, *save, u"save_elapsed")));
                Say(about, u"progress", Number(progress)), Say(about, u"branch_id", Number(whole(u"branch_id"))), Say(about, u"branch_base", text(u"branch_base"));
                Say(about, u"difficulty_game", difficulty(u"act", u"difficulty_game")), Say(about, u"difficulty_puzzle", difficulty(u"adv", u"difficulty_puzzle"));
                answers.push_back(Flash::Value(about));
            }
            Respond(m, state, client, question, std::move(answers));
        }

        // 82AC4238: whether there is a saved game with this name, or any if there is none
        bool HasSave(ScriptMachine& m, EngineState& state, const std::u16string& file) { return file.empty() ? !OwnSaves(m, state).empty() : OwnSaveNamed(m, state, file) != nullptr; }

        // 82766CF0: the map, or the part of the story that is always there with it
        std::u16string MapName(ScriptMachine& m, const EngineState& state)
        {
            ScriptObject* outermost = state.world;
            while (ScriptObject* const outer = outermost && outermost->type ? Field<ScriptObject*>(m, *outermost, u"Outer") : nullptr) // a package may have none
                outermost = outer;
            const ScriptArray& parts = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* const part = As(m, At(parts, i), u"Engine.LevelStreamingPersistent"))
                    return m.World().Names().Text(Field<ScriptName>(m, *part, u"PackageName"));
            return outermost ? m.NameOf(outermost) : std::u16string();
        }

        // ---- Maps that one can begin with: 82ABF5F0 ----
        std::u16string Given(const std::u16string& line, const std::u16string& what) // 8235AC30: what stands after it, with or without quotes
        {
            const size_t at = Folded(line).find(Folded(what));
            if (at == std::u16string::npos)
                return {};
            const size_t from = at + what.size();
            if (from < line.size() && line[from] == u'"')
                return line.substr(from + 1, line.find(u'"', from + 1) - from - 1);
            return line.substr(from, line.find_first_of(u" ,)", from) - from);
        }
        void AnswerMaps(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question)
        {
            const SettingsFiles* const files = m.World().Settings();
            const SettingsSection* const section = files ? files->Find(SettingsFiles::FileFor(u"Game"), u"MapList") : nullptr;
            Answers answers;
            for (const std::u16string* const line : section ? section->List(u"Map") : std::vector<const std::u16string*>())
            {
                if (const std::u16string here = Folded(Given(*line, u"X360=")); here == u"0" || here == u"false" || here == u"no" || here == u"off")
                    continue;
                const std::u16string name = Given(*line, u"Name="), before = u"chapter=";
                std::u16string label = Given(*line, u"Label="), package = name;
                if (const size_t at = package.find(before); at != std::u16string::npos)
                    package = package.substr(at + before.size());
                if (state.has_package && !state.has_package(package))
                    continue;
                if (label.empty())
                    label = Line(m, state, package);
                std::u16string about;
                Say(about, u"label", label), Say(about, u"name", name);
                answers.push_back(Flash::Value(about));
            }
            Respond(m, state, client, question, std::move(answers));
        }
    }

    ScriptObject* LanguagesOf(ScriptMachine& m, const EngineState& state)
    {
        ScriptObject* const all = m.World().Find(PathOf(m, state.engine) + u".LocalizationManager_0");
        return As(m, all, u"SHGame.LocalizationManager");
    }

    void RegisterMenuLists(ScriptMachine& machine, EngineState& state)
    {
        using C = NativeCall;
        using M = ScriptMachine;
        using S = EngineState;
        using O = ScriptObject;
        const auto menu = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(u"SHGame.GuiClient_Frontend.") + name, [&state, body](NativeCall& call) { body(call, call.machine, state, *call.self); });
        };
        menu(u"IsInMainMenu", [](C& call, M& m, S& s, O&) { call.Return(IsInMainMenu(m, s)); });
        menu(u"CollectGameStats", [](C& call, M& m, S& s, O& client) { AnswerStatistics(m, s, client, call.Get<int32_t>(0)); });
        menu(u"CollectItems", [](C& call, M& m, S& s, O& client) { AnswerCollected(m, s, client, call.Get<int32_t>(0), call.Get<std::u16string>(1)); });
        menu(u"CollectSaves", [](C& call, M& m, S& s, O& client) { AnswerSaves(m, s, client, call.Get<int32_t>(0)); });
        menu(u"CollectMapList", [](C& call, M& m, S& s, O& client) { AnswerMaps(m, s, client, call.Get<int32_t>(0)); });
        menu(u"CanContinueGame", [](C& call, M& m, S& s, O& client) { // 82AC2A38
            Respond(m, s, client, call.Get<int32_t>(0), { Flash::Value(HasSave(m, s, {}) ? u"true" : u"false") });
        });
        menu(u"GetDateTimeFormating", [](C& call, M& m, S& s, O& client) { // 82AC1B30
            std::u16string about;
            Say(about, u"date", DateText(Line(m, s, u"formating.date"), 0, 0, 0)), Say(about, u"time", TimeText(Line(m, s, u"formating.time"), 0, 0, 0));
            Respond(m, s, client, call.Get<int32_t>(0), { Flash::Value(about) });
        });
        menu(u"GetActionInfo", [](C& call, M& m, S& s, O& client) { // 82ABF348
            const std::u16string which = Folded(call.Get<std::u16string>(0));
            const auto cannot = [&] {
                if (which == u"continue")
                    return !HasSave(m, s, {});
                if (which == u"quickload")
                {
                    const std::u16string chapter = OptionOf(Inside(m, *s.engine, u"LastURL"), u"chapter=").value_or(std::u16string());
                    return !HasSave(m, s, chapter.empty() ? MapName(m, s) : chapter);
                }
                return which == u"consoleevent"; // function 548 says that there is no such menu
            };
            std::u16string about;
            if (!cannot())
                if (ScriptObject* const screen = ScreenOf(m, client, u"SHGame.GuiScreenSH")) // 82AB7030
                {
                    const ScriptArray& all = Field<ScriptArray>(m, *screen, u"Actions");
                    const ScriptName wanted = m.NameFrom(call.Get<std::u16string>(0));
                    for (int32_t i = 0; i < all.count && about.empty(); i++)
                        if (const Members one = InList(m, *screen, u"Actions", all, i); one.Get<ScriptName>(u"Ident") == wanted)
                            about = ActionText(m, s, one);
                }
            call.Return(about);
        });
        menu(u"GetLanguages", [](C& call, M& m, S& s, O& client) { // 82AC16C0
            ScriptObject* const all = LanguagesOf(m, s);
            if (!all)
                throw ScriptError("a main menu without languages");
            const ScriptArray& codes = Field<ScriptArray>(m, *all, u"mLanguageList");
            s.menu_languages.clear();
            Answers answers;
            for (int32_t i = codes.count; i-- > 0;)
            {
                s.menu_languages.push_back(reinterpret_cast<const std::u16string*>(codes.data)[i]);
                answers.push_back(Flash::Value(Line(m, s, u"languages." + s.menu_languages.back())));
            }
            Respond(m, s, client, call.Get<int32_t>(0), std::move(answers));
        });
        menu(u"AllowFramePacked3D", [](C& call, M&, S&, O&) { call.Return(false); }); // 82ABF0D8 asks the television, which has two pictures for a frame only on the console
    }
}
