#include "saving.h"

#include "notices.h"
#include "player_settings.h"
#include "reach.h"
#include "saved_games.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sha1.h"
#include "speech.h"
#include "statistics.h"
#include "text.h"

#include <algorithm>
#include <map>
#include <set>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kManager = u"SHGame.SHGameSaveMgr";
        constexpr const char16_t* kDetails = u"SHGame.SHGameSaveDetails";

        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("saving needs something that is not there"); }
        std::u16string NameText(ScriptMachine& m, ScriptName name) { return m.World().Names().Text(name); }

        std::u16string Digits(int32_t value, int width) // "%0*d"
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%0*d", width, value);
            return { text, text + std::char_traits<char>::length(text) };
        }

        // 8230CBA8, 8230CD50: small and capital letters, also those with accents
        std::u16string Lowered(std::u16string text)
        {
            for (char16_t& c : text)
                if ((c >= u'A' && c <= u'Z') || (c >= 192 && c < 223 && c != 208))
                    c = char16_t(c + 32);
                else if (c == 140 || c == 159)
                    c = c == 140 ? 156 : 255;
            return text;
        }
        std::u16string Capitals(std::u16string text)
        {
            for (char16_t& c : text)
                if ((c >= u'a' && c <= u'z') || (c > 223 && c < 255 && c != 240 && c != 247))
                    c = char16_t(c - 32);
                else if (c == 156 || c == 255)
                    c = c == 156 ? 140 : 159;
            return text;
        }

        void Refer(ScriptMachine& m, ScriptObject& manager, const char16_t* what, ScriptObject* to)
        {
            ScriptObject*& now = Field<ScriptObject*>(m, manager, what);
            KeepObject(m, now, false), KeepObject(m, to, true);
            now = to;
        }

        // The address that the game was begun with: its map, and one of its options
        std::optional<Members> Address(ScriptMachine& m, const EngineState& state)
        {
            ScriptObject* const engine = As(m, state.engine, u"Engine.GameEngine");
            return engine ? std::optional(Inside(m, *engine, u"LastURL")) : std::nullopt;
        }
        std::u16string Option(const Members& address, const std::u16string& name) { return OptionOf(address, name).value_or(address.Get<std::u16string>(u"Map")); }

        // The saved games that the manager knows
        ScriptArray& Known(ScriptMachine& m, ScriptObject& manager, ScriptObject*& list)
        {
            list = &Needed(m.Use(Field<ScriptObject*>(m, manager, u"Savelist")));
            return Field<ScriptArray>(m, *list, u"List");
        }

        // 82C5D840: when, why, and after how long
        void StampDetails(ScriptMachine& m, EngineState& state, ScriptObject& details, SaveKind kind)
        {
            const EngineState::SavedGames::Time now = state.saved.now();
            const Members when = Inside(m, details, u"save_timestamp");
            const std::pair<const char16_t*, int32_t> parts[] = { { u"Year", now.year }, { u"Month", now.month }, { u"Day", now.day }, { u"Hour", now.hour }, { u"Minute", now.minute }, { u"Second", now.second } };
            for (const auto& [name, value] : parts)
                when.Get<int32_t>(name) = value;
            Field<uint8_t>(m, details, u"save_type") = uint8_t(kind);
            if (ScriptObject* const info = WorldInfo(state))
                Field<float>(m, details, u"save_elapsed") = Field<float>(m, *info, u"TimeSeconds");
        }

        // 82C5D8F0
        void Describe(ScriptMachine& m, EngineState& state, ScriptObject& details, const std::u16string& name, const std::u16string& path, const std::u16string& path_short, SaveKind kind)
        {
            EngineState::SavedGames& saved = state.saved;
            const auto text = [&](const char16_t* which) -> std::u16string& { return Field<std::u16string>(m, details, which); };
            const std::optional<Members> address = Address(m, state);
            text(u"save_map") = address ? Option(*address, u"chapter=") : u"unknown";
            text(u"save_name") = name, text(u"save_path") = path, text(u"save_path_short") = path_short;
            std::u16string number;
            if (!state.new_number)
                throw ScriptError("a saved game without a number");
            for (const int32_t part : state.new_number())
            {
                char digits[16];
                std::snprintf(digits, sizeof(digits), "%08X", static_cast<unsigned int>(part));
                number.append(digits, digits + 8);
            }
            text(u"save_guid") = number;
            Field<int32_t>(m, details, u"branch_id") = saved.branch, text(u"branch_base") = saved.branch_base;
            text(u"Owner") = saved.owner ? saved.owner() : u"<unknown>"; // 82C65070
            StampDetails(m, state, details, kind);
            Field<int32_t>(m, details, u"save_seq_no") = saved.made++;
            saved.branch_base.clear();
        }

        // 82AE3F88: the notice of a kind that says what goes on
        void ShowActivity(ScriptMachine& m, ScriptObject& screen, ScriptName line, bool shown)
        {
            const ScriptArray& all = Field<ScriptArray>(m, screen, u"PendingInfos");
            if (all.count <= 0)
                throw ScriptError("the screen has no place for notices");
            const Members first = InList(m, screen, u"PendingInfos", all, 0);
            ScriptName& what = first.Get<ScriptName>(u"TextID");
            if (shown ? what != ScriptName{} && what != Field<ScriptName>(m, screen, u"GameSavingTextID") : what != line)
                return;
            what = shown ? line : ScriptName{};
            if (shown)
                first.Get<bool>(u"bIsPlainText") = true;
            first.Get<std::u16string>(u"Image") = shown ? u"show" : u"";
            first.Get<bool>(u"bIsDirty") = Field<bool>(m, screen, u"bIsDirty") = true;
        }

        // Function 380 of what draws over the game, 82AE3F20: the sign that the game is being saved
        // ---- How far the player is ----

        using Lines = std::map<ScriptName, Members>;

        bool HasTag(const Members& line, ScriptName tag)
        {
            const ScriptArray& tags = line.Get<ScriptArray>(u"Tags");
            for (int32_t i = 0; i < tags.count; i++)
                if (reinterpret_cast<const ScriptName*>(tags.data)[i] == tag)
                    return true;
            return false;
        }

        // 82C53568: of the texts for saved games, those with a tag
        Lines LinesWith(ScriptMachine& m, const EngineState& state, ScriptName tag)
        {
            Lines lines;
            for (const auto& [name, package] : state.texts)
            {
                ScriptObject* const table = Folded(name) != u"loc_gamesave" || !package ? nullptr : m.Use(Field<ScriptObject*>(m, *m.Use(package), u"mLocalizationTable"));
                if (!table)
                    continue;
                const ScriptArray& all = Field<ScriptArray>(m, *table, u"Chunks");
                for (int32_t i = 0; i < all.count; i++)
                    if (const Members line = InList(m, *table, u"Chunks", all, i); HasTag(line, tag))
                        lines.erase(line.Get<ScriptName>(u"Token")), lines.emplace(line.Get<ScriptName>(u"Token"), line);
            }
            return lines;
        }

        // 82B656F8: into how many saved games the points of a part of the story are divided
        int32_t Shares(ScriptMachine& m, const EngineState& state, const std::u16string& part, ScriptName story)
        {
            constexpr std::u16string_view kStart = u"00_pe_";
            const size_t at = Folded(part).find(kStart);
            if (at == std::u16string::npos)
                return 0;
            const Lines lines = LinesWith(m, state, m.NameFrom(part.substr(at + kStart.size())));
            return int32_t(std::ranges::count_if(lines, [&](const auto& line) { return HasTag(line.second, story); }));
        }

        // 82B65428
        float PointsOf(ScriptMachine& m, EngineState& state, ScriptName save, ScriptName story)
        {
            const std::u16string name = NameText(m, save), part = name.substr(0, name.find(u'.') == std::u16string::npos ? 0 : name.find(u'.'));
            const std::optional<Members> line = LineNamed(m, state, m.NameFrom(u"gamesave." + Lowered(part)));
            if (!line)
                return 0.0f;
            const ScriptArray& tags = line->Get<ScriptArray>(u"Tags"); // the first number among them
            for (int32_t i = 0; i < tags.count; i++)
                if (const float points = ParseFloat(NameText(m, reinterpret_cast<const ScriptName*>(tags.data)[i])); points > 0.0f)
                {
                    const int32_t shares = Shares(m, state, part, story);
                    return shares > 0 ? points * 100.0f / float(shares) : 0.0f;
                }
            return 0.0f;
        }

        // 82B65938
        void AddPercent(ScriptMachine& m, ScriptObject& all, const char16_t* what, float more)
        {
            const ScriptName name = m.NameFrom(what);
            const float sum = NumberOf(m, all, name) + more;
            SetStatistic(m, all, name, sum > 99.0f ? 100.0f : sum);
        }

        // 82B68788, and function 1060 of the game: 82B68228
        void DescribeGame(ScriptMachine& m, EngineState& state, ScriptObject& game, ScriptObject& details)
        {
            Field<int32_t>(m, details, u"difficulty_game") = GameDifficulty(m, state, game);
            Field<int32_t>(m, details, u"difficulty_puzzle") = AdventureDifficulty(m, state, game);
            Field<int32_t>(m, details, u"world_type") = Inside(m, Needed(m.Use(Field<ScriptObject*>(m, game, u"WorldState"))), u"WorldType").Get<uint8_t>(u"Current");
            if (ScriptObject* const all = Statistics(m, state))
            {
                CountProgress(m, state, details);
                KeepStatistics(m, *all, details);
                const int32_t percent = std::clamp(WholeNumber(float(Floor(NumberOf(m, *all, m.NameFrom(u"player.progress")) + 0.5f))), 0, 100);
                if (PlayerSetting(m, state, int32_t(Setting::Progress)) < percent)
                    if (ScriptObject* const settings = SettingsOfPlayer(m, state))
                        ChangeSetting(m, *settings, int32_t(Setting::Progress), percent);
                Field<float>(m, details, u"save_elapsed") = NumberOf(m, *all, m.NameFrom(u"player.spendtime.*"));
            }
            StoreSettings(m, state);
        }

        // ---- The parts ----

        enum Part : int32_t
        {
            kThings = 1, // of a level
            kValues = 2, // that its event graph keeps
            kLevels = 3,
            kGame = 4 // what belongs to no level
        };

        // 82A01F50: the levels around the player that are loaded, by the first of their name. The one that is always there is not among them.
        std::vector<std::u16string> LoadedLevels(ScriptMachine& m, EngineState& state)
        {
            const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
            const std::u16string always = PackageOf(m, WorldInfo(state));
            std::vector<std::pair<ScriptName, bool>> found; // the last one with a name says whether it is loaded
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)))
                    if (const ScriptName name = Field<ScriptName>(m, *one, u"PackageName"); name != ScriptName{} && Folded(NameText(m, name)) != Folded(always))
                    {
                        const bool loaded = Field<ScriptObject*>(m, *one, u"LoadedLevel") && !Field<bool>(m, *one, u"bHasUnloadRequestPending");
                        if (const auto before = std::ranges::find(found, name, &std::pair<ScriptName, bool>::first); before != found.end())
                            before->second = loaded;
                        else
                            found.push_back({ name, loaded });
                    }
            std::vector<std::u16string> names;
            for (const auto& [name, loaded] : found)
                if (loaded)
                    names.push_back(NameText(m, name));
            return names;
        }

        // The parts of all levels and of the game. 82C5BC50 leaves out the things while the main menu is there, and then waits for them forever.
        void WriteParts(ScriptMachine& m, EngineState& state, ScriptObject& manager)
        {
            const std::optional<Members> address = Address(m, state);
            const bool in_menu = address && Folded(address->Get<std::u16string>(u"Map")) == u"shmenu";
            SaveWriter levels, game;
            WriteLevels(m, state, levels);
            PutPart(m, state, manager, kLevels, u"T_PART_VISIBILITY", u"T_PART_VISIBILITY", levels.Bytes());
            state.saving = true;
            WriteGame(m, state, game);
            PutPart(m, state, manager, kGame, u"T_TRANSIENT", u"T_TRANSIENT", game.Bytes());
            for (const std::u16string& name : LoadedLevels(m, state))
            {
                if (HasThings(m, state, name) && !in_menu)
                    KeepThings(m, state, manager, name);
                KeepValues(m, state, manager, name);
            }
            state.saving = false;
        }

        // The name of an older saved game that is written over: the one with the same name, or the oldest one that may go
        std::u16string OldPlace(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name, SaveKind kind)
        {
            ScriptObject* list = nullptr;
            ScriptArray& known = Known(m, manager, list);
            if (ScriptObject* const one = SavedAs(m, manager, name))
            {
                StampDetails(m, state, *one, kind);
                return Field<std::u16string>(m, *one, u"save_path_short");
            }
            if (kind == SaveKind::Kept || known.count < 5)
                return NewSaveName(state);
            int32_t oldest = -1;
            const auto number = [&](int32_t i) { return Field<int32_t>(m, Needed(At(known, i)), u"save_seq_no"); };
            for (int32_t i = 0; i < known.count; i++)
                if (Field<uint8_t>(m, Needed(m.Use(At(known, i))), u"save_type") != uint8_t(SaveKind::Kept) && (oldest < 0 || number(i) < number(oldest)))
                    oldest = i;
            if (oldest < 0)
                throw ScriptError("none of the saved games may make room"); // the original reads the name at address 144
            const std::u16string place = Field<std::u16string>(m, *At(known, oldest), u"save_path_short");
            KeepObject(m, At(known, oldest), false);
            RemoveFromArray(ElementOf(m, *list, u"List"), known, oldest, 1);
            return place;
        }

        // 82C55E00: into the list, in place of the one that was written over
        void Enter(ScriptMachine& m, ScriptObject& manager, ScriptObject& details)
        {
            ScriptObject* list = nullptr;
            ScriptArray& known = Known(m, manager, list);
            const auto same = [&](ScriptObject& one, const char16_t* what) { return Folded(Field<std::u16string>(m, one, what)) == Folded(Field<std::u16string>(m, details, what)); };
            for (int32_t i = 0; i < known.count; i++)
                if (ScriptObject& one = Needed(m.Use(At(known, i))); same(one, u"save_path") || same(one, u"save_name"))
                {
                    reinterpret_cast<ScriptObject**>(known.data)[i] = &details;
                    return;
                }
            Append(m, *list, u"List", &details), KeepObject(m, &details, true);
        }

        // 82C5CED8. The sign stays for a second altogether, or for three if it has been there for more than one.
        void Finish(ScriptMachine& m, ScriptObject& manager)
        {
            Enter(m, manager, Needed(m.Use(Field<ScriptObject*>(m, manager, u"CurrentSaveDetails"))));
            Field<bool>(m, manager, u"SaveInProgress") = false;
            Refer(m, manager, u"CurrentSaveDetails", nullptr);
            const float shown = Field<float>(m, manager, u"SaveIconShowTime");
            Field<float>(m, manager, u"SaveIconTimeToHide") = !(shown > 1.0f) ? 1.0f - shown : !(shown > 3.0f) ? 3.0f - shown : 0.0f;
        }
    }

    void ShowSaving(ScriptMachine& m, EngineState& state, bool shown)
    {
        ScriptObject* const screen = Notices(m, state);
        if (!screen)
            return;
        ShowActivity(m, *screen, Field<ScriptName>(m, *screen, u"GameSavingTextID"), shown);
        if (shown)
            Field<int32_t>(m, *screen, u"GameSavedTimes")++;
    }

    // 82C65490. A part that is there already keeps its place.
    void PutPart(ScriptMachine& m, EngineState& state, ScriptObject& manager, int32_t kind, const std::u16string& name, const std::u16string& name_short, std::span<const std::byte> bytes)
    {
        auto& parts = state.saved.parts;
        auto part = std::ranges::find_if(parts, [&](const auto& one) { return one.kind == kind && Folded(one.name) == Folded(name); });
        if (part == parts.end())
            part = parts.insert(part, { kind, name, {} });
        part->bytes.assign(bytes.begin(), bytes.end());

        ScriptObject& list = Needed(m.Use(Field<ScriptObject*>(m, manager, u"Templist")));
        ScriptArray& all = Field<ScriptArray>(m, list, u"List");
        int32_t i = 0;
        for (; i < all.count; i++)
            if (const Members one = InList(m, list, u"List", all, i); one.Get<int32_t>(u"save_type") == kind && Folded(one.Get<std::u16string>(u"Path")) == Folded(name))
                break;
        const bool is_new = i == all.count;
        if (is_new)
            InsertInArray(ElementOf(m, list, u"List"), all, i, 1);
        const Members entry = InList(m, list, u"List", all, i);
        if (is_new)
            entry.Get<int32_t>(u"save_type") = kind, entry.Get<std::u16string>(u"Path") = name;
        entry.Get<std::u16string>(u"ShortPath") = name_short, entry.Get<int32_t>(u"Size") = int32_t(bytes.size());
    }

    ScriptObject* SavedAs(ScriptMachine& m, ScriptObject& manager, const std::u16string& name)
    {
        ScriptObject* list = nullptr;
        const ScriptArray& known = Known(m, manager, list);
        for (int32_t i = 0; i < known.count; i++)
            if (ScriptObject* const one = m.Use(At(known, i)); one && Folded(Field<std::u16string>(m, *one, u"save_name")) == Folded(name))
                return one;
        return nullptr;
    }

    std::optional<std::u16string> OptionOf(const Members& address, const std::u16string& name)
    {
        const ScriptArray& options = address.Get<ScriptArray>(u"Op");
        for (int32_t i = 0; i < options.count; i++)
            if (const std::u16string& one = reinterpret_cast<const std::u16string*>(options.data)[i]; Folded(one.substr(0, name.size())) == name)
                return one.substr(name.size());
        return std::nullopt;
    }

    std::u16string LevelPart(bool values, const std::u16string& package) { return (values ? u"T_V_" : u"T_R_") + Capitals(package); }

    void KeepThings(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& package)
    {
        const std::u16string own = NewSaveName(state);
        SaveWriter things;
        WriteThings(m, state, package, things);
        PutPart(m, state, manager, kThings, LevelPart(false, package), own, things.Bytes());
    }

    bool KeepValues(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& package)
    {
        const std::vector<ScriptObject*> events = KeptValues(m, state, package);
        if (events.empty())
            return false;
        const std::u16string own = NewSaveName(state);
        SaveWriter values;
        WriteValues(m, events, values);
        PutPart(m, state, manager, kValues, LevelPart(true, package), own, values.Bytes());
        return true;
    }

    void KeepLastDetails(ScriptMachine& m, ScriptObject& manager, ScriptObject& details) { Refer(m, manager, u"LastSaveDetails", &details); }

    void KeepObject(ScriptMachine& m, ScriptObject* o, bool stays)
    {
        constexpr uint32_t kRoot = 0x4000;
        if (!o)
            return;
        uint32_t& flags = Inside(m, *m.Use(o), u"ObjectFlags").Get<uint32_t>(u"B");
        flags = stays ? flags | kRoot : flags & ~kRoot;
    }

    ScriptObject* SaveManager(ScriptMachine& m, EngineState& state)
    {
        for (ScriptObject* const one : state.subsystems)
            if (As(m, one, kManager))
                return m.Use(one);
        return nullptr;
    }

    std::u16string NewSaveName(EngineState& state)
    {
        const EngineState::SavedGames::Time now = state.saved.now();
        std::u16string name = Digits(now.year, 4);
        for (const int32_t part : { now.month, now.day, now.hour, now.minute, now.second })
            name += Digits(part, 2);
        return name + u'_' + Digits(int32_t(uint32_t(state.saved.named++) % 100), 2);
    }

    std::u16string LongSaveName(ScriptMachine& m, const EngineState& state, const std::u16string& name)
    {
        const std::optional<Members> address = Address(m, state);
        if (!address)
            return name;
        const std::u16string chapter = Option(*address, u"chapter=");
        return name.empty() ? chapter : Digits(state.saved.branch, 3) + u'_' + chapter + u'_' + name;
    }

    void CountProgress(ScriptMachine& m, EngineState& state, ScriptObject& details)
    {
        ScriptObject* const all = Statistics(m, state);
        if (!all)
            return;
        const std::u16string name = Lowered(Field<std::u16string>(m, details, u"save_map")) + u'.' + Lowered(Field<std::u16string>(m, details, u"save_name"));
        const ScriptName times = m.NameFrom(u"gamesave." + name);
        if (WholeStatistic(m, *all, times) <= 0)
        {
            // 82B64D10: the saved games of the story, and those of what the player may do besides
            const ScriptName save = m.NameFrom(name), story = m.NameFrom(u"story");
            const Lines main = LinesWith(m, state, story), besides = LinesWith(m, state, m.NameFrom(u"sq"));
            const float points = save == m.NameFrom(u"00_pe_prison.Anne_Boss") ? 100.0f : main.contains(save) ? PointsOf(m, state, save, story) : 0.0f; // 82B64BA8
            AddPercent(m, *all, u"player.progress", points);
            AddPercent(m, *all, u"player.complete", main.contains(save) || besides.contains(save) ? 100.0f / float(main.size() + besides.size()) : 0.0f);
        }
        AddToWholeStatistic(m, *all, times, 1);
    }

    std::vector<std::byte> SavedGameFile(ScriptMachine& m, const EngineState& state, ScriptObject& manager, ScriptObject& details)
    {
        SaveWriter file, about;
        WriteVariables(m, details, about);
        file.Int(2); // the version
        const size_t sum = file.Place();
        file.Raw(std::array<std::byte, 20>{});
        file.Int(int32_t(about.Bytes().size())), file.Raw(about.Bytes());
        ScriptObject& list = Needed(m.Use(Field<ScriptObject*>(m, manager, u"Templist")));
        const ScriptArray& all = Field<ScriptArray>(m, list, u"List");
        file.Int(all.count);
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members entry = InList(m, list, u"List", all, i);
            const std::u16string& name = entry.Get<std::u16string>(u"Path");
            const auto part = std::ranges::find_if(state.saved.parts, [&](const auto& one) { return one.kind == entry.Get<int32_t>(u"save_type") && Folded(one.name) == Folded(name); });
            if (part == state.saved.parts.end())
                throw ScriptError("a part of the saved game is missing");
            file.Int(part->kind), file.Text(name), file.Text(entry.Get<std::u16string>(u"ShortPath"));
            file.Int(int32_t(part->bytes.size())), file.Raw(part->bytes);
        }
        std::vector<std::byte> bytes = file.Bytes();
        std::ranges::copy(Sha1(bytes), bytes.begin() + std::ptrdiff_t(sum)); // of the file without it
        return bytes;
    }

    ScriptObject& NewSaveDetails(ScriptMachine& m, ScriptObject& outer)
    {
        ScriptObject& details = Needed(m.MakeObject(m.Program().Find(kDetails), &outer, {}, nullptr));
        for (const auto& [name, variable] : details.type->by_name) // 82C63A78 runs after the defaults have been copied, and empties the texts
            if (variable->type == VariableType::String)
                *reinterpret_cast<std::u16string*>(details.data + variable->offset) = {};
        return details;
    }

    std::vector<ScriptObject*> OwnSaves(ScriptMachine& m, EngineState& state)
    {
        std::vector<ScriptObject*> out;
        ScriptObject* const manager = SaveManager(m, state);
        ScriptObject* const list = manager ? m.Use(Field<ScriptObject*>(m, *manager, u"Savelist")) : nullptr;
        if (!list)
            return out;
        const ScriptArray& all = Field<ScriptArray>(m, *list, u"List");
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const one = m.Use(At(all, i)); one && Field<uint8_t>(m, *one, u"save_type") == uint8_t(SaveKind::Asked) && (!state.saved.is_own || state.saved.is_own(Field<std::u16string>(m, *one, u"save_path_short"))))
                out.push_back(one);
        return out;
    }

    ScriptObject* OwnSaveNamed(ScriptMachine& m, EngineState& state, const std::u16string& file)
    {
        for (ScriptObject* const one : OwnSaves(m, state))
            if (Folded(Field<std::u16string>(m, *one, u"save_path_short")) == Folded(file))
                return one;
        return nullptr;
    }

    bool IsSavedBefore(ScriptMachine& m, ScriptObject& one, ScriptObject& other)
    {
        const auto when = [&](ScriptObject& details) {
            const Members time = Inside(m, details, u"save_timestamp");
            const auto part = [&](const char16_t* name) { return time.Get<int32_t>(name); };
            const int32_t year = part(u"Year"), month = part(u"Month"), wrap = (month - 14) / 12; // which day it was, counted from long ago
            const int32_t day = 1461 * (year + 4800 + wrap) / 4 + 367 * (month - 2 - 12 * wrap) / 12 - 3 * ((year + 4900 + wrap) / 100) / 4 + part(u"Day") - 32075;
            return std::pair(day, (part(u"Hour") * 60 + part(u"Minute")) * 60 + part(u"Second"));
        };
        return when(one) < when(other);
    }

    ScriptObject* NewestSave(ScriptMachine& m, EngineState& state, int32_t branch)
    {
        constexpr int32_t kAny = -1;
        const auto fits = [&](ScriptObject& one) { return branch == kAny || Field<int32_t>(m, one, u"branch_id") == branch; };
        ScriptObject* const manager = SaveManager(m, state);
        ScriptObject* newest = manager ? m.Use(Field<ScriptObject*>(m, *manager, u"LastSaveDetails")) : nullptr;
        if (newest && fits(*newest))
            return newest;
        for (ScriptObject* const one : OwnSaves(m, state)) // the last one of another way stays if none is newer, as in the original
            if (fits(*one) && (!newest || !IsSavedBefore(m, *one, *newest)))
                newest = one;
        return newest;
    }

    bool SaveTheGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name, SaveKind kind)
    {
        EngineState::SavedGames& saved = state.saved;
        ScriptObject* const last = m.Use(Field<ScriptObject*>(m, manager, u"LastSaveDetails"));
        if (!saved.store || (last && Folded(Field<std::u16string>(m, *last, u"save_name")) == Folded(name)))
            return false;
        // Function 376, 82C5DCE0. Without room the original also asks the player what to do, which is left to who keeps the files here.
        if (Field<bool>(m, manager, u"SaveInProgress") || (saved.ready && !saved.ready()))
            return false;
        if (Field<ScriptArray>(m, manager, u"StreamingLevels").count > 0 || Field<bool>(m, manager, u"LoadInProgress"))
            return false;
        const std::u16string place = OldPlace(m, state, manager, name, kind);
        if (ScriptObject* const settings = SettingsOfPlayer(m, state)) // 82C0CED0
            ChangeSetting(m, state, *settings, int32_t(Setting::LastSaved), place);
        const std::u16string path = LongSaveName(m, state, place);
        Field<bool>(m, manager, u"SaveInProgress") = true;
        Field<std::u16string>(m, manager, u"CurrentSaveName") = name, Field<std::u16string>(m, manager, u"CurrentFilename") = path, Field<std::u16string>(m, manager, u"CurrentFilenameShort") = place;
        ShowSaving(m, state, true);
        Field<bool>(m, manager, u"SaveIconIsShown") = true, Field<float>(m, manager, u"SaveIconShowTime") = 0.0f;

        ScriptObject& details = NewSaveDetails(m, manager);
        Refer(m, manager, u"CurrentSaveDetails", &details);
        Describe(m, state, details, name, path, place, kind);
        if (ScriptObject* const game = GameOf(m, state))
            DescribeGame(m, state, *game, details);
        WriteParts(m, state, manager);

        // 82C5C6F8, once all parts are written
        const std::vector<std::byte> file = SavedGameFile(m, state, manager, details);
        if (kind == SaveKind::Asked) // 82C5DE30
            Refer(m, manager, u"LastSaveDetails", &details);
        saved.store(place, file);
        return true;
    }

    void TickSaving(ScriptMachine& m, EngineState& state, float seconds)
    {
        ScriptObject* const manager = SaveManager(m, state);
        if (!manager)
            return;
        const bool& saves = Field<bool>(m, *manager, u"SaveInProgress");
        if (saves && Field<ScriptObject*>(m, *manager, u"CurrentSaveDetails") && (!state.saved.stored || state.saved.stored()))
            Finish(m, *manager);
        bool& shown = Field<bool>(m, *manager, u"SaveIconIsShown");
        if (!shown)
            return;
        if (saves)
        {
            Field<float>(m, *manager, u"SaveIconShowTime") += seconds;
            return;
        }
        float& left = Field<float>(m, *manager, u"SaveIconTimeToHide");
        left -= seconds;
        if (left > 0.0f)
            return;
        shown = false;
        ShowSaving(m, state, false);
    }

    bool ActivateSaveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82C65E18)
            return false;
        CallTargets(m, state, op);
        Field<float>(m, op, u"DelayBeforeFinished") = 1.0f;
        ScriptObject* const manager = SaveManager(m, state);
        const bool saves = manager && SaveTheGame(m, state, *manager, Field<std::u16string>(m, op, u"Filename"), SaveKind::Asked);
        FireNamed(m, op, u"Out");
        if (!saves)
            FireNamed(m, op, u"Failed");
        return true;
    }

    std::optional<bool> UpdateSaveStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        if (function != 0x82C65EF0)
            return std::nullopt;
        ScriptObject* const manager = SaveManager(m, state);
        if (!manager)
            return true;
        if (Field<bool>(m, *manager, u"SaveInProgress"))
            return false;
        float& left = Field<float>(m, op, u"DelayBeforeFinished");
        left -= seconds;
        if (left > 0.0f)
            return false;
        FireNamed(m, op, u"Finished");
        return true;
    }
}
