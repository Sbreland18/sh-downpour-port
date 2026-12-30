#include "subsystems.h"

#include "character_parts.h"
#include "engine.h"
#include "pickups.h"
#include "sequences.h"
#include "sign_in.h"

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject* LocalOf(ScriptMachine& m, const EngineState& state) // the first who plays, 824B14A0 of the engine's 880
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            return players.count > 0 ? As(m, At(players, 0), u"Engine.LocalPlayer") : nullptr;
        }

        // 82A514B0: those that the player has earned, but that nobody was told of yet
        void GiveEarned(ScriptMachine& m, const EngineState& state, ScriptObject& service, ScriptObject& local)
        {
            enum : uint8_t { kEarned = 1, kGiven = 2 };
            ScriptObject* const online = As(m, Field<ScriptObject*>(m, *state.engine, u"OnlineSubsystem"), u"Engine.OnlineSubsystem"); // 82A515C0
            if (!online || !Field<ScriptObject*>(m, *online, u"PlayerInterface"))
                return;
            const ScriptArray& all = Field<ScriptArray>(m, service, u"Achievements");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, service, u"Achievements", all, i); one.Get<uint8_t>(u"State") == kEarned)
                    if (m.AskWith(service, u"UnlockUsingOnlineSubSystem", &local, one.Get<int32_t>(u"Id")))
                        InList(m, service, u"Achievements", all, i).Get<uint8_t>(u"State") = kGiven;
        }

        void Ends(ScriptMachine& m, EngineState& state, ScriptObject& service) // 296
        {
            if (Is(m, service, u"SHGame.SHAchievements")) // 82A51358
            {
                ScriptObject* const local = LocalOf(m, state);
                if (local && m.AskWith(service, u"IsPlayerSignedIn", Field<int32_t>(m, *local, u"ControllerId")))
                    GiveEarned(m, state, service, *local);
                m.Tell(service, u"UnregisterCallbacks", local);
            }
            else if (Is(m, service, u"SHGame.PuzzleManager")) // 82AD5C30
            {
                if (state.saves)
                    RemoveFromSaves(m, *m.Use(state.saves), &service, Persons::ClassObject(m, m.Program().Find(u"SHGame.PuzzleSaveData")));
            }
            else if (Is(m, service, u"OurGameOnlineSubsystem.OurSignInManager")) // 82A51ED8
                EndSignIns(m, state, service);
            else if (Is(m, service, u"SHGame.SHDiscCacheMgr") || Is(m, service, u"SHGame.SHGameSaveMgr")) // 82C6B1C8, 82C58E10
                throw NotWritten("a service that ends");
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
    }

    void ServicesBeforeMap(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const manager = m.Use(Field<ScriptObject*>(m, *state.engine, u"SubsystemManager"));
        if (!manager)
            throw ScriptError("an engine without its services");
        const ObjectVariable& groups = VariableOf(m, *manager->type, u"TickGroups");
        const Members first = Inside(m, *manager, u"TickGroups");
        for (uint32_t g = groups.count; g-- > 0;)
        {
            const Members group(m, first.Type(), first.Data() + g * groups.element_size);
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
                if (one.Get<bool>(u"bIsActive"))
                {
                    m.Warn("a service is about to end");
                    MapChanges(m, state, *service), Ends(m, state, *service);
                    m.Warn("a service has ended");
                }
                one.Get<float>(u"Delta") = 0, one.Get<ScriptObject*>(u"Instance") = nullptr, one.Get<bool>(u"bIsActive") = false;
                std::erase(state.subsystems, service);
            }
        }
    }
}
