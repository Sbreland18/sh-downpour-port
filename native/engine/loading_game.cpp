#include "loading_game.h"

#include "character_parts.h"
#include "components.h"
#include "game_turn.h"
#include "level_steps.h"
#include "notices.h"
#include "player_settings.h"
#include "saved_games.h"
#include "saving.h"
#include "sequences.h"
#include "sha1.h"
#include "solid_bodies.h"
#include "statistics.h"
#include "text.h"
#include "world_checks.h"

#include <algorithm>
#include <array>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kNoLevel = u"SHSuper";
        constexpr int32_t kTownTravel = 1, kTownArrival = 2; // SHGameInfo.TownTravel, as 82C5C568 and 82C655F8 ask for it

        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("loading a game needs something that is not there"); }
        std::u16string NameText(ScriptMachine& m, ScriptName name) { return m.World().Names().Text(name); }

        // 82C655F8 and 82C658F8: parts of levels that are no longer wanted. On the way to the town its own stay.
        void ForgetParts(ScriptMachine& m, EngineState& state, ScriptObject& manager, bool but_town)
        {
            const auto stays = [&](const std::u16string& name) { return but_town && (Folded(name).starts_with(u"t_v_t") || Folded(name).starts_with(u"t_r_t")); };
            ScriptObject& list = Needed(m.Use(Field<ScriptObject*>(m, manager, u"Templist")));
            ScriptArray& all = Field<ScriptArray>(m, list, u"List");
            for (int32_t i = all.count; i-- > 0; m.Warn("a part of a saved game goes, or stays"))
                if (!stays(InList(m, list, u"List", all, i).Get<std::u16string>(u"Path")))
                    RemoveFromArray(ElementOf(m, list, u"List"), all, i, 1);
            std::erase_if(state.saved.parts, [&](const auto& part) { return !stays(part.name); });
        }

        // 82C5C568: a sign on the screen says that the game is busy, and what was kept of the levels goes
        void BeginAnew(ScriptMachine& m, EngineState& state, ScriptObject& manager)
        {
            const int32_t travel = Field<int32_t>(m, Needed(GameOf(m, state)), u"TownTravel");
            if (travel == kTownTravel)
                return;
            if (bool& shown = Field<bool>(m, manager, u"SaveIconIsShown"); !shown)
                ShowSaving(m, state, true), shown = true;
            Field<float>(m, manager, u"SaveIconShowTime") = state.turn.save_shows = 1.0f;
            ForgetParts(m, state, manager, travel == kTownArrival);
        }

        ScriptObject* DetailsOf(ScriptMachine& m, ScriptObject& manager, const std::u16string& name) // 82C55F28
        {
            ScriptObject& list = Needed(m.Use(Field<ScriptObject*>(m, manager, u"Savelist")));
            const ScriptArray& known = Field<ScriptArray>(m, list, u"List");
            for (int32_t i = 0; i < known.count; i++)
                if (ScriptObject* const one = m.Use(At(known, i)); one && Folded(Field<std::u16string>(m, *one, u"save_path_short")) == Folded(name))
                    return one;
            return nullptr;
        }

        const std::vector<std::byte>* PartOf(ScriptMachine& m, const EngineState& state, ScriptObject& manager, const std::u16string& name) // 82C63570
        {
            ScriptObject& list = Needed(m.Use(Field<ScriptObject*>(m, manager, u"Templist")));
            const ScriptArray& all = Field<ScriptArray>(m, list, u"List");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, list, u"List", all, i); Folded(one.Get<std::u16string>(u"Path")) == Folded(name))
                {
                    if (one.Get<std::u16string>(u"ShortPath").empty())
                        return nullptr;
                    for (const auto& part : state.saved.parts)
                        if (Folded(part.name) == Folded(name))
                            return &part.bytes;
                    throw ScriptError("a part of the saved game is missing");
                }
            return nullptr;
        }

        ScriptObject* Streamed(ScriptMachine& m, EngineState& state, ScriptName name) // the first with this name
        {
            const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)); one && Field<ScriptName>(m, *one, u"PackageName") == name)
                    return one;
            return nullptr;
        }

        // 82C5A8D8: the things of a level, if anything is known of them. Not while the main menu is there.
        void ReadThings(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name, ScriptObject* level, LoadFor which)
        {
            if (IsInMainMenu(m, state) || !level)
                return;
            if (const std::vector<std::byte>* const part = PartOf(m, state, manager, LevelPart(false, name)))
            {
                const std::vector<std::byte> bytes = *part; // whoever comes back may have the parts changed
                SaveReader in(bytes);
                LoadThings(m, state, in, PackageOf(m, level), which);
            }
        }

        // How the pieces for the levels and for the game begin. The original puts the player there also if there is nobody, which is nothing.
        void PutPlayer(ScriptMachine& m, EngineState& state, SaveReader& in, uint8_t physics)
        {
            Vector at;
            at.x = in.Float(), at.y = in.Float(), at.z = in.Float();
            Rotator turn;
            turn.pitch = in.Int(), turn.yaw = in.Int(), turn.roll = in.Int();
            ScriptObject* const player = m.Use(FirstPlayer(m, state));
            ScriptObject* const person = player ? As(m, m.Use(Field<ScriptObject*>(m, *player, u"Pawn")), u"SHGame.SHPawn") : nullptr; // 82C64FF0
            if (!person)
                return;
            PutActor(m, state, *person, at, true, false);
            MoveActor(m, state, *person, {}, turn);
            SetPhysics(m, state, *person, physics);
            if (ScriptObject* const mesh = As(m, m.Use(Field<ScriptObject*>(m, *person, u"Mesh")), u"SHGame.SHAnimSkelMeshComponent")) // function 736, 82BB41F0
                PutInPlace(m, state, *mesh), LeadBones(m, state, *mesh, true, true);
        }

        ScriptArray& Wanted(ScriptMachine& m, ScriptObject& manager) { return Field<ScriptArray>(m, manager, u"StreamingLevels"); }

        // 82C567B8: those that have been back for three frames
        void ReadReturned(ScriptMachine& m, EngineState& state, ScriptObject& manager)
        {
            auto& waiting = state.saved.returned;
            for (size_t i = 0; i < waiting.size();)
            {
                const ScriptName name = waiting[i].first;
                const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
                bool there = false;
                for (int32_t k = 0; k < all.count && !there; k++)
                    if (ScriptObject* const one = m.Use(At(all, k)); one && Field<ScriptName>(m, *one, u"PackageName") == name)
                        there = Field<ScriptObject*>(m, *one, u"LoadedLevel") && Field<bool>(m, *one, u"bHasBeenAddedToWorld");
                if (!there || waiting[i].second-- > 0)
                {
                    i++;
                    continue;
                }
                ReadThings(m, state, manager, NameText(m, name), m.Use(Field<ScriptObject*>(m, *Streamed(m, state, name), u"LoadedLevel")), LoadFor::Loaded);
                const ScriptArray& wanted = Wanted(m, manager);
                for (int32_t k = 0; k < wanted.count; k++)
                    if (const Members one = InList(m, manager, u"StreamingLevels", wanted, k); one.Get<ScriptName>(u"LevelName") == name)
                    {
                        one.Get<bool>(u"bShouldBeLoaded") = false; // it needs no second time
                        break;
                    }
                waiting.erase(waiting.begin() + std::ptrdiff_t(i));
            }
        }

        // The end of 82C567B8: everything is there
        void Finish(ScriptMachine& m, EngineState& state, ScriptObject& manager)
        {
            EngineState::SavedGames& saved = state.saved;
            ScriptObject* const details = DetailsOf(m, manager, Field<std::u16string>(m, manager, u"CurrentFilenameShort"));
            if (ScriptObject* const game = GameOf(m, state); game && details)
                GoOnAs(m, state, *game, *details);
            const std::vector<std::byte> bytes = std::move(*saved.game);
            saved.game.reset();
            SaveReader in(bytes);
            ReadGame(m, state, in);

            constexpr const char16_t* kArea = u"Engine.LevelStreamingVolume";
            for (ScriptObject* const area : ActorsOf(m, state, kArea))
                Field<bool>(m, *area, u"bDisabled") = false;
            for (const std::u16string& name : saved.areas)
                if (ScriptObject* const area = As(m, FindObject(m, name, nullptr, false), kArea))
                    Field<bool>(m, *area, u"bDisabled") = true;
            saved.areas.clear();
            for (int32_t i = 0; i < Wanted(m, manager).count; i++)
                if (const Members one = InList(m, manager, u"StreamingLevels", Wanted(m, manager), i); one.Get<bool>(u"bShouldBeLoaded"))
                {
                    const ScriptName name = one.Get<ScriptName>(u"LevelName");
                    ScriptObject* const level = Streamed(m, state, name);
                    ReadThings(m, state, manager, NameText(m, name), level ? m.Use(Field<ScriptObject*>(m, *level, u"LoadedLevel")) : nullptr, LoadFor::Loaded);
                }
            ResizeArray(ElementOf(m, manager, u"StreamingLevels"), Wanted(m, manager), 0);
            Field<bool>(m, manager, u"LoadInProgress") = false;
        }
    }

    void ForgetThings(ScriptMachine& m, ScriptObject& saves) { ResizeArray(ElementOf(m, saves, u"RegistredEntries"), Field<ScriptArray>(m, saves, u"RegistredEntries"), 0); }

    bool LoadTheGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, const std::u16string& name)
    {
        EngineState::SavedGames& saved = state.saved;
        if (Field<bool>(m, manager, u"LoadInProgress") || !saved.fetch || Field<bool>(m, manager, u"SaveInProgress"))
            return false;
        ClearUp(m, state);
        ScriptObject& details = Needed(DetailsOf(m, manager, name)); // without them the original reads their name at address 120
        Field<int32_t>(m, Needed(GameOf(m, state)), u"TownTravel") = 0;
        ForgetThings(m, Needed(m.Use(state.saves)));
        BeginAnew(m, state, manager);
        saved.sign_is_there = true;
        if (saved.silence)
            saved.silence(true);
        if (ScriptObject* const player = m.Use(FirstPlayer(m, state)))
            m.Tell(manager, u"PauseGame", player, true);
        Field<bool>(m, manager, u"LoadInProgress") = true;
        Field<std::u16string>(m, manager, u"CurrentSaveName") = Field<std::u16string>(m, details, u"save_name");
        Field<std::u16string>(m, manager, u"CurrentFilename") = LongSaveName(m, state, name), Field<std::u16string>(m, manager, u"CurrentFilenameShort") = name;
        if (ScriptObject* const settings = SettingsOfPlayer(m, state)) // 82C0CED0
            ChangeSetting(m, state, *settings, int32_t(Setting::LastSaved), Field<std::u16string>(m, details, u"save_path_short"));
        saved.fetch(name);
        return true;
    }

    bool LoadOwnSave(ScriptMachine& m, EngineState& state, const std::u16string& file)
    {
        EngineState::SavedGames& saved = state.saved;
        ScriptObject* const manager = file.empty() ? nullptr : SaveManager(m, state);
        ScriptObject* const details = manager ? OwnSaveNamed(m, state, file) : nullptr;
        if (!details)
            return false;
        saved.branch = Field<int32_t>(m, *details, u"branch_id"), state.chapter_was_chosen = false;
        if (LoadTheGame(m, state, *manager, Field<std::u16string>(m, *details, u"save_path_short")))
            return true;
        saved.branch = 0, saved.branch_base.clear();
        m.Warn("a saved game that does not load");
        return false;
    }

    bool TakeSavedGame(ScriptMachine& m, EngineState& state, ScriptObject& manager, std::span<const std::byte> file)
    {
        constexpr size_t kSum = 4, kSumSize = 20;
        std::vector<std::byte> whole(file.begin(), file.end());
        if (whole.size() >= kSum + kSumSize)
            std::fill_n(whole.begin() + std::ptrdiff_t(kSum), kSumSize, std::byte{});
        if (whole.size() < kSum + kSumSize || !std::ranges::equal(Sha1(whole), file.subspan(kSum, kSumSize)))
        {
            Field<bool>(m, manager, u"ShouldCancelLoading") = true;
            state.saved.gives_up_in = 10;
            return false;
        }
        SaveReader in(file);
        in.GoTo(kSum + kSumSize);
        in.Int(); // the size of what follows, which nobody asks for
        ScriptObject& details = NewSaveDetails(m, manager);
        if (ReadVariables(m, details, in))
            KeepLastDetails(m, manager, details);
        for (int32_t left = in.Int(); left > 0; left--)
        {
            const int32_t kind = in.Int();
            const std::u16string name = in.Text(), name_short = in.Text();
            const int32_t size = in.Int();
            if (size < 0 || size_t(size) > file.size() - in.Place())
                throw FormatError("a part of a saved game that is longer than the file");
            PutPart(m, state, manager, kind, name, name_short, file.subspan(in.Place(), size_t(size)));
            in.GoTo(in.Place() + size_t(size));
        }
        const std::vector<std::byte>* const levels = PartOf(m, state, manager, u"T_PART_VISIBILITY");
        state.saved.levels = levels ? *levels : throw ScriptError("a saved game that does not say where it was");
        return true;
    }

    void TickLoading(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const manager = SaveManager(m, state);
        if (!manager)
            return;
        EngineState::SavedGames& saved = state.saved;
        if (saved.gives_up_in > 0 && --saved.gives_up_in == 0)
            saved.broken = true;
        ReadReturned(m, state, *manager);
        bool asks_for_game = false;
        if (Field<bool>(m, *manager, u"LoadInProgress") && saved.levels && !saved.levels->empty())
        {
            const std::vector<std::byte> bytes = std::move(*saved.levels);
            saved.levels.reset();
            SaveReader in(bytes);
            ReadLevels(m, state, *manager, in);
            asks_for_game = true;
        }
        if (saved.asks_for_levels_in > 0 && --saved.asks_for_levels_in == 0 && Wanted(m, *manager).count > 0)
            AskForLevels(m, state, *manager), saved.goes_on_in = 3;
        if (Wanted(m, *manager).count > 0 && LevelsAreThere(m, state, *manager) && saved.game && !saved.game->empty() && --saved.goes_on_in == 0)
            Finish(m, state, *manager);
        if (asks_for_game) // whose file is never there in the same turn
            if (const std::vector<std::byte>* const game = PartOf(m, state, *manager, u"T_TRANSIENT"))
                saved.game = *game;
    }

    void StopLoading(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        EngineState::SavedGames& saved = state.saved;
        saved.levels.reset(), saved.game.reset();
        saved.returned.clear(), saved.areas.clear();
        ForgetThings(m, Needed(m.Use(state.saves)));
        ClearUp(m, state);
        Field<bool>(m, manager, u"LoadInProgress") = false;
    }

    void ReadLevels(ScriptMachine& m, EngineState& state, ScriptObject& manager, SaveReader& in)
    {
        EngineState::SavedGames& saved = state.saved;
        ScriptArray& wanted = Wanted(m, manager);
        const ObjectVariable& element = ElementOf(m, manager, u"StreamingLevels");
        ResizeArray(element, wanted, 0);
        constexpr uint8_t kFlying = 4;
        PutPlayer(m, state, in, kFlying); // so that they don't fall while there is no ground yet
        const int32_t levels = in.Int();
        for (int32_t i = 0; i < levels; i++)
        {
            const std::u16string name = in.Text();
            in.Byte(), in.Byte(); // a one, and whether it should have been visible
            const uint8_t visible = in.Byte();
            ResizeArray(element, wanted, i + 1);
            const Members one = InList(m, manager, u"StreamingLevels", wanted, i);
            one.Get<ScriptName>(u"LevelName") = m.NameFrom(name);
            one.Get<bool>(u"bShouldBeVisible") = visible & 1, one.Get<bool>(u"bShouldBeLoaded") = true;
        }
        saved.areas.clear();
        for (int32_t left = in.Int(); left > 0; left--)
            saved.areas.push_back(in.Text()), in.Byte();
        if (levels <= 0)
            return;

        // The map that all levels belong to begins anew, as if the chapter had been chosen from which the first of them is
        state.areas_wait = 1;
        Field<bool>(m, *WorldInfo(state), u"bRequestedBlockOnAsyncLoading") = false;
        ScriptObject& saves = Needed(m.Use(state.saves));
        ForgetGone(m, saves), ForgetThings(m, saves);
        state.game_was_loaded = true;
        if (!saved.go_to)
            throw ScriptError("nobody can load a map");
        saved.changes_map = true;
        saved.go_to(u"SHSuper?chapter=" + NameText(m, InList(m, manager, u"StreamingLevels", wanted, 0).Get<ScriptName>(u"LevelName")));
        saved.changes_map = false;
        ClearUp(m, state);
        for (ScriptObject* const area : ActorsOf(m, state, u"Engine.LevelStreamingVolume"))
            Field<bool>(m, *area, u"bDisabled") = true;
        saved.asks_for_levels_in = 1;
    }

    void AskForLevels(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        ScriptObject& info = *WorldInfo(state);
        const ScriptArray& all = Field<ScriptArray>(m, info, u"StreamingLevels");
        for (int32_t i = 1; i < all.count; i++)
        {
            ScriptObject& one = Needed(m.Use(At(all, i)));
            Field<bool>(m, one, u"bShouldBeLoaded") = false, Field<bool>(m, one, u"bShouldBeVisible") = false;
        }
        if (ScriptObject* const engine = As(m, state.engine, u"Engine.GameEngine")) // 825C63D0: another change of maps that was prepared
        {
            for (const char16_t* const list : { u"LevelsToLoadForPendingMapChange", u"LoadedLevelsForPendingMapChange" })
                ResizeArray(ElementOf(m, *engine, list), Field<ScriptArray>(m, *engine, list), 0);
            Field<std::u16string>(m, *engine, u"PendingMapChangeFailureDescription").clear();
            Field<bool>(m, *engine, u"bShouldCommitPendingMapChange") = false;
            ResizeArray(ElementOf(m, info, u"PreparingLevelNames"), Field<ScriptArray>(m, info, u"PreparingLevelNames"), 0);
        }
        const ScriptArray& wanted = Wanted(m, manager);
        for (int32_t i = 0; i < wanted.count; i++)
        {
            const Members entry = InList(m, manager, u"StreamingLevels", wanted, i);
            if (ScriptObject* const one = Streamed(m, state, entry.Get<ScriptName>(u"LevelName")))
                Field<bool>(m, *one, u"bShouldBeLoaded") = entry.Get<bool>(u"bShouldBeLoaded"), Field<bool>(m, *one, u"bShouldBeVisible") = entry.Get<bool>(u"bShouldBeVisible");
        }
    }

    bool LevelsAreThere(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        const ScriptArray& wanted = Wanted(m, manager);
        const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
        bool ready = true;
        for (int32_t i = 0; i < wanted.count && ready; i++)
        {
            const Members entry = InList(m, manager, u"StreamingLevels", wanted, i);
            for (int32_t k = 0; k < all.count; k++)
            {
                ScriptObject& one = Needed(m.Use(At(all, k)));
                bool &loaded = Field<bool>(m, one, u"bShouldBeLoaded"), &shows = Field<bool>(m, one, u"bShouldBeVisible");
                const bool visible = Field<bool>(m, one, u"bIsVisible");
                if (loaded && shows && !visible)
                    return false;
                if (Field<ScriptName>(m, one, u"PackageName") != entry.Get<ScriptName>(u"LevelName") || !entry.Get<bool>(u"bShouldBeLoaded"))
                    continue;
                if (!loaded)
                {
                    loaded = true, state.areas_wait = 1;
                    return false;
                }
                if (!entry.Get<bool>(u"bShouldBeVisible"))
                    continue;
                if (shows)
                {
                    ready = ready && visible;
                    continue;
                }
                shows = true, state.areas_wait = 1, ready = false;
                if (const ScriptObject* const level = Field<ScriptObject*>(m, one, u"LoadedLevel"))
                    state.levels_to_show.insert(level);
            }
        }
        return ready;
    }

    void ReadGame(ScriptMachine& m, EngineState& state, SaveReader& in)
    {
        constexpr uint8_t kFalling = 2;
        PutPlayer(m, state, in, kFalling);
        if (GameOf(m, state))
            LoadThings(m, state, in, kNoLevel, LoadFor::All);
    }

    void ReadGameAgain(ScriptMachine& m, EngineState& state, ScriptObject& manager)
    {
        const std::vector<std::byte>* const part = PartOf(m, state, manager, u"T_TRANSIENT"); // 82C64A40
        if (!part)
            return;
        if (part->empty()) // saved while the player had no body; the original goes on with whatever its memory holds
            return m.Warn("a player who comes back to a game that was saved without a player");
        const std::vector<std::byte> bytes = *part; // whoever comes back may have the parts changed
        SaveReader in(bytes);
        ReadGame(m, state, in);
    }

    void GoOnAs(ScriptMachine& m, EngineState& state, ScriptObject& game, ScriptObject& details)
    {
        Field<uint8_t>(m, game, u"SHGameDifficulty") = uint8_t(Field<int32_t>(m, details, u"difficulty_game"));
        Field<uint8_t>(m, game, u"SHAdventureDifficulty") = uint8_t(Field<int32_t>(m, details, u"difficulty_puzzle"));
        m.Tell(Needed(m.Use(Field<ScriptObject*>(m, game, u"WorldState"))), u"SwitchWorldType", uint8_t(Field<int32_t>(m, details, u"world_type")), 0.0f); // 82B6A5F0
        Field<float>(m, Needed(WorldInfo(state)), u"TimeSeconds") = Field<float>(m, details, u"save_elapsed");
        if (ScriptObject* const all = m.Use(Field<ScriptObject*>(m, game, u"GameStats")))
            RecallStatistics(m, *all, details), state.saved.check_achievements = true;
        SayThatSettingsChanged(m, state, game, false);
    }

    void LevelComes(ScriptMachine& m, EngineState& state, ScriptObject& level)
    {
        EngineState::SavedGames& saved = state.saved;
        ScriptObject* const manager = SaveManager(m, state);
        const std::u16string package = PackageOf(m, &level);
        const ScriptName name = m.NameFrom(package);
        if (!manager || std::ranges::find(saved.present, name) != saved.present.end())
            return;
        ReadThings(m, state, *manager, package, &level, LoadFor::Returned);
        saved.returned.push_back({ name, 3 });
        if (const std::vector<std::byte>* const part = PartOf(m, state, *manager, LevelPart(true, package))) // 82C599E8
        {
            const std::vector<std::byte> bytes = *part;
            SaveReader in(bytes);
            ReadValues(m, in, KeptValues(m, state, package));
        }
        saved.present.push_back(name);
    }

    void LevelGoes(ScriptMachine& m, EngineState& state, ScriptObject& level)
    {
        EngineState::SavedGames& saved = state.saved;
        ScriptObject* const manager = SaveManager(m, state);
        const std::u16string package = PackageOf(m, &level);
        if (!manager || saved.changes_map || std::erase(saved.present, m.NameFrom(package)) == 0)
            return;
        const bool values = KeepValues(m, state, *manager, package), things = HasThings(m, state, package);
        if (things && !IsInMainMenu(m, state))
            KeepThings(m, state, *manager, package);
        if (things || values)
            ClearUp(m, state);
        ForgetThingsOf(m, state, package); // 82C612D8
    }

    void ForgetSavedLevels(ScriptMachine& m, EngineState& state)
    {
        if (ScriptObject* const manager = SaveManager(m, state))
            ForgetParts(m, state, *manager, Field<int32_t>(m, Needed(GameOf(m, state)), u"TownTravel") == kTownArrival);
        state.saved.present.clear();
    }

    void AllLevelsGo(ScriptMachine& m, EngineState& state)
    {
        EngineState::SavedGames& saved = state.saved;
        ScriptObject* const manager = SaveManager(m, state);
        if (!manager || Field<int32_t>(m, Needed(GameOf(m, state)), u"TownTravel") == kTownTravel)
            return;
        saved.present.clear();
        if (!saved.sign_is_there && Folded(saved.next_map) != u"shmenu")
            BeginAnew(m, state, *manager);
        else
            saved.sign_is_there = false;
    }

    void MapGoes(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const manager = SaveManager(m, state);
        if (!manager)
            return;
        ScriptObject& saves = Needed(m.Use(state.saves));
        ForgetGone(m, saves), ForgetThings(m, saves);
        if (!state.saved.sign_is_there && Folded(state.saved.next_map) != u"shmenu")
            BeginAnew(m, state, *manager);
    }
}
