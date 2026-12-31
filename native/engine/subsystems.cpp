#include "subsystems.h"

#include "achievements.h"
#include "character_parts.h"
#include "collectibles.h"
#include "engine.h"
#include "level_steps.h"
#include "loading.h"
#include "loading_game.h"
#include "pickups.h"
#include "player_settings.h"
#include "saving.h"
#include "sequences.h"
#include "sign_in.h"

#include <algorithm>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("something that has to be there is missing"); }

        constexpr std::pair<const char16_t*, const char16_t*> kSignInListeners[] = { { u"SignedInDelegates", u"OnUserSignedIn" }, { u"SignedOutDelegates", u"OnUserSignedOut" }, { u"CanSignInDelegates", u"CanSignIn" }, { u"CanSignOutDelegates", u"CanSignOut" } };

        void Ends(ScriptMachine& m, EngineState& state, ScriptObject& service) // 296
        {
            if (Is(m, service, u"SHGame.SHAchievements")) // 82A51358
                EndAchievements(m, state, service);
            else if (Is(m, service, u"SHGame.PuzzleManager")) // 82AD5C30
            {
                if (state.saves)
                    RemoveFromSaves(m, *m.Use(state.saves), &service, Persons::ClassObject(m, m.Program().Find(u"SHGame.PuzzleSaveData")));
            }
            else if (Is(m, service, u"OurGameOnlineSubsystem.OurSignInManager")) // 82A51ED8
                EndSignIns(m, state, service);
            else if (Is(m, service, u"SHGame.SHGameSaveMgr")) // 82C58E10
            {
                ForgetSavedLevels(m, state);
                ScriptObject& signs = Needed(Subsystem(m, state, u"OurGameOnlineSubsystem.OurSignInManager"));
                for (const auto& [list, function] : kSignInListeners)
                    RemoveListener(m, signs, list, service, function);
                m.Tell(service, u"UnregisterOnlineSubsystemDelegates");
            }
            // VERIFIED_NOOP: SHGame.SHDiscCacheMgr, 82C6B1C8, stops copying the disc to the console's hard drive (0x830053C0). Here nothing is copied.
        }

        void MapChanges(ScriptMachine& m, EngineState& state, ScriptObject& service) // 300
        {
            if (Is(m, service, u"SHGame.PuzzleManager")) // 82AD5C88
            {
                ResizeArray(ElementOf(m, service, u"Store"), Field<ScriptArray>(m, service, u"Store"), 0);
                Field<std::u16string>(m, service, u"ActivePuzzle").clear();
            }
            else if (Is(m, service, u"OurGameOnlineSubsystem.OurSignInManager")) // 82A51FF8
                ForgetSignInKeys(m, state, service);
        }

        // 82C58A70: nothing is saved or read yet
        void BeginSaves(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            EngineState::SavedGames& saved = state.saved;
            saved.levels.reset(), saved.game.reset();
            saved.returned.clear(), saved.areas.clear();
            saved.asks_for_levels_in = saved.goes_on_in = saved.gives_up_in = 0;
            saved.changes_map = false;
            Field<bool>(m, service, u"LoadInProgress") = Field<bool>(m, service, u"SaveInProgress") = false;
            Field<ScriptObject*>(m, service, u"CurrentSaveDetails") = nullptr;
            m.Tell(service, u"RegisterOnlineSubsystemDelegates");
            ScriptObject& signs = Needed(Subsystem(m, state, u"OurGameOnlineSubsystem.OurSignInManager"));
            for (const auto& [list, function] : kSignInListeners)
                AddListener(m, signs, list, service, function);
            m.Tell(service, u"RegisterOnlineSubsystemDelegates");
        }

        bool Begins(ScriptMachine& m, EngineState& state, ScriptObject& service) // 292
        {
            if (Is(m, service, u"SHGame.SHAchievements"))
                BeginAchievements(m, state, service);
            else if (Is(m, service, u"SHGame.Gallery"))
                BeginGallery(m, service);
            else if (Is(m, service, u"SHGame.Collectibles")) // 82B9DF88
                SetCollectibles(m, service, PlayerSetting(m, state, int32_t(Setting::Collectibles)));
            else if (Is(m, service, u"SHGame.PuzzleManager")) // 82AD5BD0
                KeepInSaves(m, state, service, u"SHGame.PuzzleSaveData");
            else if (Is(m, service, u"OurGameOnlineSubsystem.OurSignInManager"))
                BeginSignIns(m, state, service);
            else if (Is(m, service, u"SHGame.SHGameSaveMgr"))
                BeginSaves(m, state, service);
            else if (Is(m, service, u"SHGame.SHDiscCacheMgr")) // 82C6ADA8: a game that is on a hard drive already, as it is here, needs no copy there
                Field<bool>(m, service, u"bIsPlayedFromHardDrive") = true;
            return true;
        }

        bool WantsTurn(ScriptMachine& m, EngineState& state, ScriptObject& service) // 284
        {
            if (Is(m, service, u"OurGameOnlineSubsystem.OurAchievements")) // 82C41790
                return CanGiveAchievements(m, state);
            if (Is(m, service, u"SHGame.SHDiscCacheMgr")) // 82C6C828
                return Field<bool>(m, service, u"bTickMe");
            return Inside(m, service, u"Details").Get<bool>(u"bIsTickable"); // 8293A180
        }

        void Turn(ScriptMachine& m, EngineState& state, ScriptObject& service, float seconds) // 288
        {
            if (Is(m, service, u"SHGame.SHAchievements"))
                TickAchievements(m, state, service);
            else if (Is(m, service, u"SHGame.Gallery"))
                TickGallery(m, state, service);
            else if (Is(m, service, u"SHGame.LoadingSubsystem"))
                BringWaiting(m, state, service);
            else if (Is(m, service, u"SHGame.SHSignInManager"))
                TickSignIns(m, state, service);
            else if (Is(m, service, u"SHGame.SHGameSaveMgr")) // 82C56748. What the registrator does besides only prepares names that are looked up here when they are needed.
                TickSaving(m, state, seconds), TickLoading(m, state);
            else if (Is(m, service, u"SHGame.SHDiscCacheMgr")) // 82C6B3C0
            {
                float& wait = Field<float>(m, service, u"DelayBeforeCaching");
                if (wait > 0.0f)
                    wait -= seconds;
                else if (!Field<bool>(m, service, u"bIsPlayedFromHardDrive")) // rlwinm r10,r11,0,0,0 / bne: only then 82C6B1E0
                    throw NotWritten("copying the disc to a hard drive");
                else
                    Field<bool>(m, service, u"bTickMe") = false; // rlwinm r10,r11,0,3,1: once is enough
            }
        }

        void Forget(const Members& entry)
        {
            entry.Get<float>(u"Delta") = 0, entry.Get<ScriptObject*>(u"Instance") = nullptr, entry.Get<bool>(u"bIsActive") = false;
        }

        void End(ScriptMachine& m, EngineState& state, const Members& entry) // 8293AEF8
        {
            ScriptObject* const service = m.Use(entry.Get<ScriptObject*>(u"Instance"));
            if (!service)
                return;
            if (entry.Get<bool>(u"bIsActive"))
            {
                m.Warn("a service is about to end");
                MapChanges(m, state, *service), Ends(m, state, *service);
                m.Warn("a service has ended");
            }
            Forget(entry);
            std::erase(state.subsystems, service);
        }

        bool Make(ScriptMachine& m, ScriptObject& manager, const Members& entry, uint8_t group) // 8293AC58
        {
            ScriptObject* const cls = m.Use(entry.Get<ScriptObject*>(u"Class"));
            if (!cls || entry.Get<uint8_t>(u"TickGroup") != group)
                return false;
            if (!cls->stored)
                throw ScriptError("a service of no class");
            ScriptObject* const made = m.MakeObject(cls->stored, &manager, m.World().Names().Text(entry.Get<ScriptName>(u"Identifier")), nullptr, 0, nullptr, true);
            entry.Get<ScriptObject*>(u"Instance") = made;
            if (!made)
                return false;
            const Members details = Inside(m, *made, u"Details");
            for (const auto& [name, v] : details.Type().by_name)
                CopyValue(*v, details.Data() + v->offset, entry.Data() + entry.Type().by_name.at(name)->offset);
            return true;
        }

        bool Begin(ScriptMachine& m, EngineState& state, const Members& entry) // 8293AD90
        {
            if (!entry.Get<ScriptObject*>(u"Class"))
                return false;
            m.Warn("a service is about to begin");
            const bool begun = Begins(m, state, Needed(m.Use(entry.Get<ScriptObject*>(u"Instance"))));
            entry.Get<float>(u"Delta") = 0;
            if (!begun)
                entry.Get<ScriptObject*>(u"Class") = nullptr, Forget(entry);
            entry.Get<bool>(u"bIsActive") = begun;
            m.Warn(begun ? "a service has begun" : "a service could not begin");
            return begun;
        }

        Members GroupOf(ScriptMachine& m, ScriptObject& manager, uint32_t which)
        {
            const ObjectVariable& groups = VariableOf(m, *manager.type, u"TickGroups");
            if (which >= groups.count)
                throw ScriptError("a group of services that there is not");
            return Members(m, *groups.structure, manager.data + groups.offset + size_t(which) * groups.element_size);
        }

        void List(ScriptMachine& m, EngineState& state, ScriptObject& manager) // in the order in which 8293BA98 looks through them
        {
            state.subsystems.clear();
            for (uint32_t g = 0; g < VariableOf(m, *manager.type, u"TickGroups").count; g++)
            {
                const Members group = GroupOf(m, manager, g);
                for (int32_t i = 0; i < group.Get<ScriptArray>(u"Subsystems").count; i++)
                    if (ScriptObject* const one = group.InList(u"Subsystems", i).Get<ScriptObject*>(u"Instance"))
                        state.subsystems.push_back(one);
            }
        }

        // 8293B038: those without a class go, and those that are not there are made
        void Tidy(ScriptMachine& m, EngineState& state, ScriptObject& manager, const Members& group, uint8_t which)
        {
            ScriptArray& all = group.Get<ScriptArray>(u"Subsystems");
            for (int32_t i = all.count; i-- > 0;)
            {
                const Members entry = group.InList(u"Subsystems", i);
                if (!entry.Get<ScriptObject*>(u"Class"))
                {
                    End(m, state, entry);
                    const Members last = group.InList(u"Subsystems", all.count - 1); // which takes its place
                    if (last.Data() != entry.Data())
                        std::swap_ranges(entry.Data(), entry.Data() + group.ElementOf(u"Subsystems").element_size, last.Data());
                    RemoveFromArray(group.ElementOf(u"Subsystems"), all, all.count - 1, 1);
                }
                else if (entry.Get<ScriptObject*>(u"Instance") || !Make(m, manager, entry, which))
                    continue;
                group.Get<bool>(u"bDirty") = true;
            }
        }

        void Sort(const Members& group) // the lowest priority first
        {
            const ObjectVariable& element = group.ElementOf(u"Subsystems");
            ScriptArray& all = group.Get<ScriptArray>(u"Subsystems");
            for (int32_t last = all.count - 1; last > 0;)
            {
                int32_t moved = 0;
                for (int32_t i = 0; i < last; i++)
                {
                    const Members one = group.InList(u"Subsystems", i), next = group.InList(u"Subsystems", i + 1);
                    if (!one.Get<ScriptObject*>(u"Instance") || !next.Get<ScriptObject*>(u"Instance") || one.Get<int32_t>(u"Priority") <= next.Get<int32_t>(u"Priority")) // 8293B138
                        continue;
                    std::swap_ranges(one.Data(), one.Data() + element.element_size, next.Data());
                    moved = i;
                }
                last = moved;
            }
        }
    }

    void ListServices(ScriptMachine& m, EngineState& state, const std::vector<std::u16string>& classes)
    {
        ScriptObject& manager = Needed(m.Use(Field<ScriptObject*>(m, *state.engine, u"SubsystemManager")));
        const DefinitionId kind = m.Program().Find(u"Engine.SubsystemBase");
        for (const std::u16string& path : classes)
        {
            const DefinitionId id = m.Program().Find(path);
            if (!id || !m.Program().IsA(id, kind)) // 8293B1E0, 8293B454
            {
                m.Warn("the settings name a service that there is not");
                continue;
            }
            ScriptObject& cls = Needed(Persons::ClassObject(m, id)); // 8293B188: what its class says about it
            const Members details = Inside(m, Needed(m.DefaultObject(&cls)), u"Details");
            const uint8_t which = details.Get<uint8_t>(u"TickGroup");
            const Members group = GroupOf(m, manager, which);
            ScriptArray& all = group.Get<ScriptArray>(u"Subsystems"); // 8293B9F0
            InsertInArray(group.ElementOf(u"Subsystems"), all, all.count, 1);
            const Members entry = group.InList(u"Subsystems", all.count - 1);
            for (const auto& [name, v] : details.Type().by_name)
                CopyValue(*v, entry.Data() + entry.Type().by_name.at(name)->offset, details.Data() + v->offset);
            entry.Get<ScriptObject*>(u"Class") = &cls;
            Make(m, manager, entry, kServicesFirst);
        }
        List(m, state, manager);
    }

    void TickServices(ScriptMachine& m, EngineState& state, float seconds, uint8_t which)
    {
        ScriptObject* const manager = m.Use(Field<ScriptObject*>(m, *state.engine, u"SubsystemManager"));
        if (!manager || which > kServicesAtEnd)
            return;
        if (which == kServicesBeforeWorld || which == kServicesAfterWorld)
        {
            ScriptObject* const info = WorldInfo(state);
            if (!info || WorldWaits(m, state))
                return;
            seconds = std::clamp(Field<float>(m, *info, u"TimeDilation") * seconds, 0.0005f, 0.4f);
        }
        const Members group = GroupOf(m, *manager, which);
        Tidy(m, state, *manager, group, which);
        if (group.Get<bool>(u"bDirty"))
        {
            Sort(group), List(m, state, *manager);
            group.Get<bool>(u"bDirty") = false;
        }
        for (int32_t i = 0, all = group.Get<ScriptArray>(u"Subsystems").count; i < all; i++)
        {
            const Members entry = group.InList(u"Subsystems", i);
            ScriptObject* const service = m.Use(entry.Get<ScriptObject*>(u"Instance"));
            if (!service)
                continue;
            const bool begins = !entry.Get<bool>(u"bIsActive");
            if (begins && !Begin(m, state, entry))
                continue;
            if (!entry.Get<bool>(u"bIsTickable") || !WantsTurn(m, state, *service))
                continue;
            float& since = entry.Get<float>(u"Delta");
            since += seconds;
            if (!begins && since < entry.Get<float>(u"TickLatency"))
                continue;
            Turn(m, state, *service, begins ? 0.0f : since);
            group.InList(u"Subsystems", i).Get<float>(u"Delta") = 0;
        }
    }

    void ServicesBeforeMap(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const manager = m.Use(Field<ScriptObject*>(m, *state.engine, u"SubsystemManager"));
        if (!manager)
            throw ScriptError("an engine without its services");
        for (uint32_t g = VariableOf(m, *manager->type, u"TickGroups").count; g-- > 0;)
        {
            const Members group = GroupOf(m, *manager, g);
            const ScriptArray& all = group.Get<ScriptArray>(u"Subsystems");
            for (int32_t i = all.count; i-- > 0;)
            {
                const Members one = group.InList(u"Subsystems", i);
                ScriptObject* const service = m.Use(one.Get<ScriptObject*>(u"Instance"));
                if (!service)
                    continue;
                if (!one.Get<bool>(u"bReactivateOnMapChange"))
                {
                    MapChanges(m, state, *service);
                    continue;
                }
                End(m, state, one);
            }
        }
    }
}
