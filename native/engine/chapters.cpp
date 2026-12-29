#include "chapters.h"

#include "engine.h"
#include "level_steps.h"
#include "loading_game.h"
#include "loading_screens.h"
#include "map_marks.h"
#include "notices.h"
#include "saved_games.h"
#include "saving.h"
#include "sequences.h"
#include "text.h"
#include "world_checks.h"

#include <algorithm>
#include <chrono>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a chapter needs something that is not there"); }

        double Now(const EngineState& state) // 82FFDAE8, in seconds
        {
            using namespace std::chrono;
            return state.chapter.clock ? state.chapter.clock() : duration<double>(steady_clock::now().time_since_epoch()).count();
        }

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

        // 82BFF4C8: what is heard of the level in between, or belongs to no level, goes on while the game stands still, as the sounds of menus do
        void KeepSounding(ScriptMachine& m, EngineState& state, const std::u16string& level)
        {
            if (!state.audio)
                return;
            for (ScriptObject* const sound : state.heard)
                if (const std::u16string package = Folded(PackageOf(m, sound)); package == u"transient" || package == u"shsuper" || package == Folded(level))
                    Field<bool>(m, *sound, u"bIsUISound") = true;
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
            const auto known = std::ranges::find_if(state.levels, [&](const Level& l) { return l.object == &level; });
            if (known == state.levels.end())
                throw ScriptError("a level that is shown, but not in the world");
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
            state.chapter.since = Now(state);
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
                KeepSounding(m, state, entry);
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
        void Travel(ScriptMachine& m, EngineState& state, ScriptObject& op)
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
                saved = float(Now(state));
                return true;
            }
            if (Now(state) - double(saved) < 1.0)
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
                if (WaitsForParts(m, state)) // the next parts are on their way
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
                ScriptObject& list = Needed(m.Use(Field<ScriptObject*>(m, *manager, u"Savelist")));
                const ScriptArray& all = Field<ScriptArray>(m, list, u"List");
                for (int32_t i = 0; i < all.count && !found; i++) // 82C64AF0
                    if (ScriptObject* const one = m.Use(At(all, i)); one && Field<uint8_t>(m, *one, u"save_type") == 0 && Folded(Field<std::u16string>(m, *one, u"save_name")) == name &&
                        (!state.saved.is_own || state.saved.is_own(Field<std::u16string>(m, *one, u"save_path_short"))))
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
            const ScriptFunction* const f = m.FindFunction(*player, m.NameFrom(u"GetViewPointForStreamingVolume"));
            if (!f || f->parameters.empty())
                throw ScriptError("a player who does not know which parts of the world they need");
            Vector place;
            m.Event(*player, *f, {}, [&](const std::byte* values) { place = *reinterpret_cast<const Vector*>(values + f->parameters[0]->offset); });
            for (ScriptObject* const area : ActorsOf(m, state, u"Engine.LevelStreamingVolume"))
            {
                if (Field<bool>(m, *area, u"bEditorPreVisOnly") || Field<bool>(m, *area, u"bDisabled"))
                    continue;
                ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *area, u"CollisionComponent")); // 82C00100, 82693290
                if (!shape || !ComponentOverlaps(m, state, *shape, place, {}, 0))
                {
                    if (Field<bool>(m, *area, u"bTestDistanceToVolume") && Field<ScriptObject*>(m, *area, u"BrushComponent"))
                        throw NotWritten("how far it is to an area in which parts of the world are shown");
                    continue;
                }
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

    bool ActivateChapterStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82BFF698: PrepareChapter(m, state, op, false); return true;
        case 0x82C002F0: Travel(m, state, op); return true;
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
