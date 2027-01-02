#include "chapters.h"

#include "blows.h"
#include "engine.h"
#include "game_begins.h"
#include "level_areas.h"
#include "level_steps.h"
#include "loading_game.h"
#include "loading_screens.h"
#include "map_changes.h"
#include "map_marks.h"
#include "mind_ends.h"
#include "minds.h"
#include "notices.h"
#include "particles.h"
#include "saved_games.h"
#include "saving.h"
#include "sequences.h"
#include "text.h"
#include "world_checks.h"
#include "world_loading.h"

#include <algorithm>
#include <chrono>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a chapter needs something that is not there"); }

        // 82C651F0: SHGameInfo.TownTravel for this chapter
        int32_t TownTravelOf(const std::u16string& chapter)
        {
            const std::u16string name = Folded(chapter);
            if (name == u"00_pe_radiostation" || name == u"00_pe_rds_otw" || name == u"00_pe_monastery")
                return 1;
            return name == u"t00_pe_town" ? 2 : 0;
        }

        ScriptObject* PartNamed(ScriptMachine& m, EngineState& state, ScriptName name) // 82A03170
        {
            const ScriptArray& all = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)); one && Field<ScriptName>(m, *one, u"PackageName") == name)
                    return one;
            return nullptr;
        }

        // 82BFF4C8: what is heard of the level in between, or belongs to no level, goes on while the game stands still, as the sounds of menus do, or not any more
        void KeepSounding(ScriptMachine& m, EngineState& state, const std::u16string& level, bool on)
        {
            if (!state.audio)
                return;
            for (ScriptObject* const sound : state.heard)
                if (const std::u16string package = Folded(PackageOf(m, sound)); package == u"transient" || package == u"shsuper" || package == Folded(level))
                    Field<bool>(m, *sound, u"bIsUISound") = on;
        }

        // The level in between belongs to no world while the maps change: none looks after it, and its event graphs have no parent
        void SetFree(ScriptMachine& m, EngineState& state, ScriptObject& part, ScriptObject& level)
        {
            ScriptObject& info = *WorldInfo(state);
            ScriptArray& parts = Field<ScriptArray>(m, info, u"StreamingLevels");
            for (int32_t i = parts.count; i-- > 0;)
                if (At(parts, i) == &part)
                {
                    RemoveFromArray(ElementOf(m, info, u"StreamingLevels"), parts, i, 1);
                    break;
                }
            Level* const known = FindLevel(state, &level); // hidden if two parts of the world have it, and it just went with the other one
            if (!known)
                throw ScriptError("a level that is shown, but nobody knows it");
            for (size_t i = known->graphs.size(); i-- > 0;)
            {
                ScriptObject& graph = *m.Use(known->graphs[i]);
                ScriptObject*& parent = Field<ScriptObject*>(m, graph, u"ParentSequence");
                if (!parent)
                    continue;
                for (const char16_t* const list : { u"SequenceObjects", u"NestedSequences" })
                {
                    ScriptArray& all = Field<ScriptArray>(m, *m.Use(parent), list);
                    for (int32_t k = all.count; k-- > 0;)
                        if (At(all, k) == &graph)
                            RemoveFromArray(ElementOf(m, *parent, list), all, k, 1);
                }
                parent = nullptr;
            }
        }

        // 82BFF340: the event graph that those of a part belong to: that of the lasting level which names the part, or else of the world's own
        ScriptObject* GraphAround(ScriptMachine& m, EngineState& state, ScriptObject& part)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
            const ScriptObject* const own = Field<ScriptObject*>(m, part, u"LoadedLevel");
            for (int32_t i = 0; i < parts.count; i++)
            {
                ScriptObject* const one = As(m, At(parts, i), u"Engine.LevelStreamingPersistent");
                const ScriptObject* const level = one ? Field<ScriptObject*>(m, *one, u"LoadedLevel") : nullptr;
                const Level* const known = level && level != own ? FindLevel(state, level) : nullptr;
                ScriptObject* const info = known && !known->graphs.empty() && known->graphs[0] && !known->actors.empty() ? m.Use(known->actors[0]) : nullptr;
                if (!info)
                    continue;
                const ScriptArray& named = Field<ScriptArray>(m, *info, u"StreamingLevels");
                for (int32_t k = 0; k < named.count; k++)
                    if (Field<ScriptName>(m, Needed(m.Use(At(named, k))), u"PackageName") == Field<ScriptName>(m, part, u"PackageName"))
                        return known->graphs[0];
            }
            const Level& first = state.levels.at(0);
            return first.graphs.empty() ? nullptr : first.graphs[0];
        }

        // 82C00680: a journey begins, with a film over it if the step wants one
        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (Field<bool>(m, op, u"bShowLoadingScreen") && As(m, state.engine, u"OurEngine.OurEngine"))
                ShowLoadingScreen(m, state);
            Field<bool>(m, op, u"bLatentExecution") = true;
            Field<float>(m, op, u"UpdateDelay") = Field<float>(m, op, u"InitialUpdateDelay");
            Field<uint8_t>(m, op, u"ChapterTravelState") = 1;
            state.chapter.entry = Inside(m, op, u"m_Data").Get<int32_t>(u"m_EntryID");
            state.chapter_was_chosen = true;
            state.chapter.since = ChapterClock(state);
        }

        // 82BFF698: the game is told where it goes on
        void PrepareChapter(ScriptMachine& m, EngineState& state, ScriptObject& op, bool travels)
        {
            state.chapter.arrives = false, state.chapter_was_chosen = false;
            CallTargets(m, state, op);
            if (Field<bool>(m, op, u"m_Invalid"))
                return;
            ScriptObject& game = Needed(GameOf(m, state));
            const Members data = Inside(m, op, u"m_Data");
            const std::u16string chapter = data.Get<std::u16string>(u"m_Chapter"), entry = data.Get<std::u16string>(u"m_Entry");
            int32_t& travel = Field<int32_t>(m, game, u"TownTravel");
            travel = TownTravelOf(chapter);
            if (travel != 1)
                ForgetSavedLevels(m, state);
            ScriptObject* level = nullptr;
            if (!entry.empty())
            {
                ScriptObject* const part = PartNamed(m, state, m.NameFrom(entry));
                level = part ? m.Use(Field<ScriptObject*>(m, *part, u"LoadedLevel")) : nullptr;
                if (!level || !Field<bool>(m, *part, u"bIsVisible"))
                    return; // a mistake in the level's script, which the original only writes down
                if (level->pending_kill)
                    return m.Warn("the level between two chapters is about to be cleared away"); // another part of the world had it too. The original would go on without it
                KeepSounding(m, state, entry, true);
                SetFree(m, state, *part, *level);
            }
            const Members next = Inside(m, game, u"m_ChapterTransitionData");
            next.Get<std::u16string>(u"m_Chapter") = chapter, next.Get<int32_t>(u"m_EntryID") = data.Get<int32_t>(u"m_EntryID");
            next.Get<ScriptObject*>(u"m_EntryLevel") = level, next.Get<std::u16string>(u"m_EntryPackage") = entry;
            next.Get<bool>(u"m_Teleport") = data.Get<bool>(u"m_Teleport");
            const Members pending = Inside(m, Needed(As(m, state.engine, u"OurGameFramework.OurGameEngine")), u"PendingChapter");
            pending.Get<std::u16string>(u"ChapterName") = chapter, pending.Get<bool>(u"bIsDirty") = true, pending.Get<bool>(u"bShowLoadingScreen") = false;
            if (travels) // function 440
                Leave(m, state, op);
        }

        // 82C002F0
        void TravelTo(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            Field<uint8_t>(m, op, u"ChapterTravelState") = 0;
            Field<bool>(m, op, u"bLatentExecution") = false;
            state.chapter.entry = 0, state.chapter.is_saved = false;
            PrepareChapter(m, state, op, true);
            state.chapter.arrives = true;
        }

        enum : uint8_t { kIdle, kWaitsForParts, kSaves, kLoads, kLeaves }; // ChapterTravelState

        // 82C00450: once everything is there the game is saved. False if it can't be.
        bool SaveForTravel(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            Field<float>(m, op, u"UpdateDelay") = Field<float>(m, op, u"StreamUpdateDelay");
            if (WaitsForParts(m, state))
                return true;
            ScriptObject* const manager = SaveManager(m, state);
            if (!manager)
                return false;
            state.chapter.entry = Inside(m, op, u"m_Data").Get<int32_t>(u"m_EntryID");
            if (!SaveTheGame(m, state, *manager, Field<std::u16string>(m, op, u"SaveName"), SaveKind::Kept))
                return false;
            Field<uint8_t>(m, op, u"ChapterTravelState") = kLoads;
            return true;
        }

        // 82C00520: a second after that it is loaded again, in the new part of the world
        bool LoadForTravel(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            Field<float>(m, op, u"UpdateDelay") = Field<float>(m, op, u"SaveUpdateDelay");
            ScriptObject* const manager = SaveManager(m, state);
            if (!manager)
                return false;
            if (Field<bool>(m, *manager, u"SaveInProgress"))
                return true;
            float& saved = Field<float>(m, op, u"SaveFinished");
            if (saved == 0.0f)
            {
                saved = float(ChapterClock(state));
                return true;
            }
            if (ChapterClock(state) - double(saved) < 1.0)
                return true;
            ScriptObject* const details = SavedAs(m, *manager, Field<std::u16string>(m, op, u"SaveName"));
            if (!details)
                return false;
            state.chapter.entry = Inside(m, op, u"m_Data").Get<int32_t>(u"m_EntryID");
            if (!LoadTheGame(m, state, *manager, Field<std::u16string>(m, *details, u"save_path_short")))
                return false;
            saved = 0.0f;
            Field<uint8_t>(m, op, u"ChapterTravelState") = kLeaves;
            state.chapter.is_saved = true;
            return true;
        }

        // 82C00358; whether the step is over
        bool UpdateTravel(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
        {
            float& wait = Field<float>(m, op, u"UpdateDelay");
            wait -= seconds;
            if (wait > 0.0f)
                return false;
            uint8_t& now = Field<uint8_t>(m, op, u"ChapterTravelState");
            bool goes_on = false;
            switch (now)
            {
            case kIdle:
            case kLeaves: return true;
            case kWaitsForParts:
                wait = Field<float>(m, op, u"TravelUpdateDelay");
                // The next parts are on their way. Here they can be there before this looks again, and the journey would never end: see WatchForReadiness
                if (state.chapter.level_was_asked_for || WaitsForParts(m, state))
                    now = kSaves;
                return false;
            case kSaves: goes_on = SaveForTravel(m, state, op); break;
            case kLoads: goes_on = LoadForTravel(m, state, op); break;
            default: break;
            }
            if (goes_on)
                return false;
            if (Field<bool>(m, op, u"bShowLoadingScreen"))
                EndFilm(m, state, 0.0f, false, true);
            now = kIdle;
            return false;
        }

        // 82C00040
        void TellEntry(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            Field<int32_t>(m, op, u"m_EntryID") = state.chapter_was_chosen ? state.chapter.entry : Inside(m, Needed(GameOf(m, state)), u"m_ChapterTransitionData").Get<int32_t>(u"m_EntryID");
            FireIf(m, op, 0);
        }

        // 82A5A220: what the address of the map says about something. The original reads the world's own copy of it (World + 220).
        void ReadAddress(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const auto value = OptionOf(Inside(m, *state.engine, u"LastURL"), Folded(Field<std::u16string>(m, op, u"ParamName")) + u"=");
            if (value)
                Field<std::u16string>(m, op, u"StringResult") = *value;
            FireIf(m, op, value ? 0 : 1);
        }

        // 82C65C38
        void LoadByName(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            bool loads = false;
            if (ScriptObject* const manager = SaveManager(m, state))
            {
                ScriptObject* found = nullptr;
                const std::u16string name = Folded(Field<std::u16string>(m, op, u"Filename"));
                for (ScriptObject* const one : OwnSaves(m, state))
                    if (!found && Folded(Field<std::u16string>(m, *one, u"save_name")) == name)
                        found = one;
                if (found)
                {
                    state.chapter_was_chosen = false;
                    loads = LoadTheGame(m, state, *manager, Field<std::u16string>(m, *found, u"save_path_short"));
                }
            }
            FireNamed(m, op, loads ? u"Succeeded" : u"Failed");
        }
    }

    bool WaitsForParts(ScriptMachine& m, EngineState& state)
    {
        std::vector<ScriptName> wanted;
        if (ScriptObject* const player = m.Use(FirstPlayer(m, state))) // 82C001E0: around the place from where they see it
        {
            const Vector place = PlaceForAreas(m, *player);
            for (ScriptObject* const area : ActorsOf(m, state, u"Engine.LevelStreamingVolume"))
            {
                if (Field<bool>(m, *area, u"bEditorPreVisOnly") || Field<bool>(m, *area, u"bDisabled"))
                    continue;
                if (!IsInArea(m, state, *area, place)) // 82C00100
                    continue;
                const ScriptArray& parts = Field<ScriptArray>(m, *area, u"StreamingLevels");
                for (int32_t i = 0; i < parts.count; i++)
                    if (ScriptObject* const part = m.Use(At(parts, i)); part && std::ranges::find(wanted, Field<ScriptName>(m, *part, u"PackageName")) == wanted.end())
                        wanted.push_back(Field<ScriptName>(m, *part, u"PackageName"));
            }
        }
        // 8269FE78: those that are shown
        const ScriptArray& parts = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels");
        for (int32_t i = 0; i < parts.count; i++)
        {
            ScriptObject* const part = m.Use(At(parts, i));
            if (!part || (Is(m, *part, u"Engine.LevelStreamingAlwaysLoaded") && Field<bool>(m, *part, u"bIsProceduralBuildingLODLevel")))
                continue;
            const ScriptName name = Field<ScriptName>(m, *part, u"PackageName");
            const ScriptObject* const level = name == ScriptName{} || Field<bool>(m, *part, u"bHasUnloadRequestPending") ? nullptr : Field<ScriptObject*>(m, *part, u"LoadedLevel");
            if (level && std::ranges::any_of(state.levels, [&](const Level& l) { return l.object == level && !l.leaving; }))
                std::erase(wanted, name);
        }
        return !wanted.empty();
    }

    bool LoadChapter(ScriptMachine& m, EngineState& state, const std::u16string& chapter, std::u16string& error)
    {
        ScriptObject& engine = Needed(state.engine);
        ScriptObject& game = Needed(GameOf(m, state));
        Field<int32_t>(m, game, u"TownTravel") = TownTravelOf(chapter);
        if (Folded(PresentMap(m, state)) == Folded(chapter))
            return true;
        SetReady(m, state, game, false);
        if (Field<ScriptArray>(m, engine, u"LevelsToLoadForPendingMapChange").count > 0) // 82A625F8
        {
            CancelMapChange(m, state);
            if (state.clean)
                state.clean(true);
        }
        const auto tell = [&](const char16_t* name) {
            const ScriptFunction& f = *m.FindFunction(game, m.NameFrom(name));
            m.Event(game, f, [&](std::byte* block) { *reinterpret_cast<std::u16string*>(block + f.parameters.at(0)->offset) = chapter; });
        };
        const auto fails = [&](const char16_t* what) {
            error = std::u16string(u"LoadChapter/") + what + u" failed (" + chapter + u")";
            return false;
        };
        tell(u"PreChapterLoad");
        if (!PrepareMapChange(m, state, { m.NameFrom(chapter) }))
            return fails(u"PrepareMapChange");
        WaitForLoading(state);
        if (!CommitMapChange(m, state))
            return fails(u"CommitMapChange");
        if (!Field<bool>(m, engine, u"bAsyncChapterLoads"))
            WaitForLoading(state);
        tell(u"PostChapterLoad"), ArriveInChapter(m, state, chapter);
        return true;
    }

    double ChapterClock(const EngineState& state) // 82FFDAE8, in seconds
    {
        using namespace std::chrono;
        return state.chapter.clock ? state.chapter.clock() : duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    void ArriveInChapter(ScriptMachine& m, EngineState& state, const std::u16string& chapter)
    {
        ScriptObject& game = Needed(GameOf(m, state));
        const Members next = Inside(m, game, u"m_ChapterTransitionData");
        if (Folded(next.Get<std::u16string>(u"m_Chapter")) != Folded(chapter))
            return;
        ScriptObject* const level = m.Use(next.Get<ScriptObject*>(u"m_EntryLevel"));
        const ScriptName entry = m.NameFrom(next.Get<std::u16string>(u"m_EntryPackage"));
        if (level)
        {
            // The original puts it into the world's list once more, although it never left it: some lists of its things are then gone through twice.
            // Once is enough: whatever has had its turn in a frame has none again.
            ScriptObject& part = Needed(PartNamed(m, state, entry));
            Field<ScriptObject*>(m, part, u"LoadedLevel") = level;
            const Level* const known = FindLevel(state, level);
            if (!known)
                throw ScriptError("a level between two chapters that nobody knows");
            // One that had gone with another part of the world comes back as any level does. The original only puts it into the list, without its bodies.
            Field<bool>(m, part, u"bShouldBeLoaded") = Field<bool>(m, part, u"bShouldBeVisible") = true;
            const bool is_there = std::ranges::any_of(state.levels, [&](const Level& l) { return l.object == level; });
            Field<bool>(m, part, u"bIsVisible") = Field<bool>(m, part, u"bHasBeenAddedToWorld") = is_there;
            KeepSounding(m, state, next.Get<std::u16string>(u"m_EntryPackage"), false);
            if (ScriptObject* const thoughts = m.Use(state.thoughts)) // the mind that all have in common begins anew: functions 308 and 300, 826F0AD0
                StopMind(m, state, *thoughts), StartMind(m, state, *thoughts), state.thoughts = thoughts;
            if (!known->graphs.empty())
                if (ScriptObject& around = Needed(GraphAround(m, state, part)); true)
                    for (size_t i = known->graphs.size(); i-- > 0;)
                    {
                        AppendNew(m, around, u"SequenceObjects", known->graphs[i]), AppendNew(m, around, u"NestedSequences", known->graphs[i]);
                        Field<ScriptObject*>(m, Needed(m.Use(known->graphs[i])), u"ParentSequence") = &around;
                    }
        }
        next.Get<std::u16string>(u"m_Chapter").clear(), next.Get<ScriptObject*>(u"m_EntryLevel") = nullptr, next.Get<std::u16string>(u"m_EntryPackage").clear();
        state.game_was_loaded = false;
        ChoosePerson(m, state, game, &chapter);
        if (state.blows)
            ForgetOldBlows(m, *m.Use(state.blows));
        if (ScriptObject* const pool = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"MyEmitterPool"), u"SHGame.SHEmitterPool"))
            EmptyEffectPool(m, state, *pool);
        if (entry == ScriptName{})
            return;
        const std::vector<ScriptObject*> steps = AllInside(m, &Needed(GraphAround(m, state, Needed(PartNamed(m, state, entry)))), u"SHGame.SeqAct_Chapter");
        for (size_t i = steps.size(); i-- > 0;)
        {
            const Members data = Inside(m, *steps[i], u"m_Data");
            if (Folded(data.Get<std::u16string>(u"m_Chapter")) != Folded(chapter) || !Is(m, *steps[i], u"SHGame.SeqAct_ChapterTravel") || !state.chapter.arrives)
                continue;
            state.chapter.entry = data.Get<int32_t>(u"m_EntryID"); // 82C00730
            state.chapter_was_chosen = true, state.chapter.arrives = false;
        }
    }

    bool ActivateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82BFF698: PrepareChapter(m, state, op, false); return true;
        case 0x82C002F0: TravelTo(m, state, op); return true;
        case 0x82C00040: TellEntry(m, state, op); return true;
        case 0x82A5A220: ReadAddress(m, state, op); return true;
        case 0x82C65C38: LoadByName(m, state, op); return true;
        default: return false;
        }
    }

    std::optional<bool> UpdateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        return function == 0x82C00358 ? std::optional(UpdateTravel(m, state, op, seconds)) : std::nullopt;
    }
}
