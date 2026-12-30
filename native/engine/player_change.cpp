#include "player_change.h"

#include "books.h"
#include "engine.h"
#include "hands.h"
#include "level_steps.h"
#include "notices.h"
#include "saved_games.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum : uint8_t { kFinished, kFailed, kChanging }; // m_State

        ScriptObject* ClassOf(ScriptMachine& m, const ScriptObject& o) { return m.World().Refer(o.type->id.package, o.type->id.object); }
        ScriptObject* PlayedBy(ScriptMachine& m, ScriptObject& controller) { return m.Use(Field<ScriptObject*>(m, controller, u"Pawn")); }

        // 82C01278: who it is to be, and whether anybody
        bool ChooseClass(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& person)
        {
            ScriptObject* const game = GameOf(m, state);
            if (!game)
                return false;
            constexpr const char16_t* kBefore = u"CurrentPawnClasses"; // two kinds of persons, and the package with the first
            ScriptObject* const wanted = m.Use(Field<ScriptObject*>(m, op, u"m_NewPawnClass"));
            ScriptObject*& chosen = Field<ScriptObject*>(m, op, u"m_PawnClassToChangeTo");
            ScriptObject* const now = ClassOf(m, person);
            const bool allows_back = Field<bool>(m, op, u"m_AllowRestorePreviousPawn");
            ScriptArray& before = Field<ScriptArray>(m, *game, kBefore);
            if (now != wanted)
            {
                if (allows_back)
                {
                    ResizeArray(ElementOf(m, *game, kBefore), before, 0);
                    ResizeArray(ElementOf(m, *game, kBefore), before, 3);
                    auto* const texts = reinterpret_cast<std::u16string*>(before.data);
                    texts[0] = PathOf(m, now), texts[1] = PathOf(m, wanted), texts[2] = Field<std::u16string>(m, *game, u"m_DefaultPawnClassPackage");
                }
                chosen = wanted;
                FireNamed(m, op, u"New Pawn");
            }
            else if (!allows_back)
            {
                chosen = nullptr, Field<uint8_t>(m, op, u"m_State") = kFinished;
                FireNamed(m, op, u"New Pawn");
            }
            else if (before.count > 2) // back to the one before. Their package is there: World::Find loads it.
            {
                ScriptObject* const found = m.World().Find(reinterpret_cast<const std::u16string*>(before.data)[0]);
                chosen = found && m.Program().IsClass(found->stored) ? found : nullptr;
                FireNamed(m, op, u"Previous Pawn");
            }
            return chosen != nullptr;
        }

        ScriptObject* Shelf(ScriptMachine& m, EngineState& state) // 82AE83D0
        {
            ScriptObject* const game = GameOf(m, state);
            return game ? m.Use(Field<ScriptObject*>(m, *game, u"BookCase")) : nullptr;
        }

        // 82C00E08: what the one before had
        void Remember(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const person = m.Use(Field<ScriptObject*>(m, op, u"m_Lastpawn"));
            Field<int32_t>(m, op, u"m_Health") = person ? Field<int32_t>(m, *person, u"Health") : 100;
            if (ScriptObject* const shelf = Shelf(m, state))
                PutBooksAway(m, state, *shelf);
            if (!Field<bool>(m, op, u"m_TransferInventory") || !person)
                return;
            if (ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryManager")))
                SaveBag(m, *bag, *(Field<ScriptObject*>(m, op, u"m_InventoryManagerSaveData") = m.MakeObject(m.Program().Find(u"SHGame.SHInventoryManagerSaveData"), &op, {}, nullptr)));
            if (ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryController")))
                SaveHands(m, *hands, *(Field<ScriptObject*>(m, op, u"m_InventoryControllerSaveData") = m.MakeObject(m.Program().Find(u"SHGame.SHInventoryControllerSaveData"), &op, {}, nullptr)));
        }

        // 82C00F58
        void Change(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const info = WorldInfo(state);
            ScriptObject* const game = info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"Engine.GameInfo") : nullptr;
            if (!game)
                return;
            Field<ScriptObject*>(m, *game, u"DefaultPawnClass") = Field<ScriptObject*>(m, op, u"m_PawnClassToChangeTo");
            ScriptObject &player = *m.Use(Field<ScriptObject*>(m, op, u"m_LastController")), &before = *m.Use(Field<ScriptObject*>(m, op, u"m_Lastpawn"));
            Field<bool>(m, player, u"bOnlyChangingPawn") = true;
            Field<Rotator>(m, player, u"bFormerPawnRotation") = Field<Rotator>(m, before, u"Rotation");
            Field<Vector>(m, player, u"bFormerPawnLocation") = Field<Vector>(m, before, u"Location");
            m.Tell(op, u"CallPlayerRespawn", &player);
            ScriptObject* now = PlayedBy(m, player);
            if (!now)
                return;
            const Rotator turned = Field<Rotator>(m, before, u"Rotation");
            const Vector place = Field<Vector>(m, before, u"Location");
            Rotator& its_turn = Field<Rotator>(m, *now, u"Rotation");
            Vector& its_place = Field<Vector>(m, *now, u"Location");
            if (its_turn.pitch != turned.pitch || its_turn.yaw != turned.yaw || its_turn.roll != turned.roll || !(its_place.x == place.x) || !(its_place.y == place.y) || !(its_place.z == place.z))
            {
                m.Warn("whoever is played now is not where the one before was");
                its_turn = turned, its_place = place;
            }
            if (Field<bool>(m, op, u"m_AllowHealthTransfer"))
                Field<int32_t>(m, *now, u"Health") = Field<int32_t>(m, op, u"m_Health");
        }

        void Activate(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            uint8_t& now = Field<uint8_t>(m, op, u"m_State");
            now = kFailed;
            if (!Field<ScriptObject*>(m, op, u"m_NewPawnClass"))
                return;
            ScriptObject* const who = m.Use(Field<ScriptObject*>(m, op, u"m_AffectedPawn"));
            ScriptObject* const played = As(m, who, u"Engine.Controller");
            ScriptObject* const person = As(m, played ? Field<ScriptObject*>(m, *played, u"Pawn") : who, u"SHGame.SHPawn");
            Field<ScriptObject*>(m, op, u"m_Lastpawn") = person;
            ScriptObject* const player = person ? As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"SHGame.SHPlayerController") : nullptr;
            Field<ScriptObject*>(m, op, u"m_LastController") = player;
            if (!player || !ChooseClass(m, state, op, *person))
                return;
            now = kChanging;
            Remember(m, state, op);
            Change(m, state, op);
        }

        // 82C01148: the new one is there
        void Arrive(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (ScriptObject* const screen = Notices(m, state))
            {
                // Functions 312 and 316 of the screen: for once it shows everything that it can
                const Members layout = Inside(m, *screen, u"LayoutType");
                const auto show = [&](int32_t which) { layout.Get<int32_t>(u"PendingType") = which, Field<bool>(m, *screen, u"bIsDirty") = true; };
                const uint8_t before = uint8_t(layout.Get<int32_t>(u"CurrentType"));
                show(3);
                if (state.show_notices)
                    state.show_notices(*screen, 0.0f);
                show(before);
            }
            if (ScriptObject* const shelf = Shelf(m, state))
                PrepareBooks(m, state, *shelf);
            ScriptObject* const player = m.Use(Field<ScriptObject*>(m, op, u"m_LastController"));
            ScriptObject* const person = Field<bool>(m, op, u"m_TransferInventory") && player ? As(m, PlayedBy(m, *player), u"SHGame.SHPawn") : nullptr;
            if (!person)
                return;
            const auto part = [&](ScriptObject& of, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, of, name)); };
            if (ScriptObject *const data = part(op, u"m_InventoryManagerSaveData"), *const bag = part(*person, u"m_InventoryManager"); data && bag)
                FillBag(m, state, *bag, data);
            if (ScriptObject *const data = part(op, u"m_InventoryControllerSaveData"), *const hands = part(*person, u"m_InventoryController"); data && hands)
                FillHands(m, state, *hands, data);
        }

        void Forget(ScriptMachine& m, ScriptObject& op)
        {
            for (const char16_t* const name : { u"m_Lastpawn", u"m_LastController", u"m_InventoryManagerSaveData", u"m_InventoryControllerSaveData" })
                Field<ScriptObject*>(m, op, name) = nullptr;
        }
    }

    bool ActivateChangeStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82C00CC0)
            return false;
        Activate(m, state, op);
        return true;
    }

    std::optional<bool> UpdateChangeStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82C00C30)
            return std::nullopt;
        uint8_t& now = Field<uint8_t>(m, op, u"m_State");
        if (now != kChanging)
            return true;
        if (ScriptObject* const player = m.Use(Field<ScriptObject*>(m, op, u"m_LastController")); player && Field<bool>(m, *player, u"bOnlyChangingPawn"))
            return false;
        Arrive(m, state, op);
        Forget(m, op), now = kFinished;
        return true;
    }

    bool DeactivateChangeStep(ScriptMachine& m, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82C00D80)
            return false;
        if (const uint8_t now = Field<uint8_t>(m, op, u"m_State"); now <= kFailed)
            FireNamed(m, op, now == kFinished ? u"Finish" : u"Failed");
        Forget(m, op), Field<ScriptObject*>(m, op, u"m_PawnClassToChangeTo") = nullptr;
        if (Field<bool>(m, op, u"bAutoActivateOutputLinks")) // 826D4858
            for (int32_t i = 0, outputs = Links(m, op, u"OutputLinks").count; i < outputs; i++)
                Fire(Output(m, op, i));
        return true;
    }
}
