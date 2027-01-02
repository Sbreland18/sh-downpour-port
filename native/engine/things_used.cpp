#include "things_used.h"
#include "character_parts.h"
#include "components.h"
#include "diary.h"
#include "doors.h"
#include "game_turn.h"
#include "interface_films.h"
#include "mind_deeds.h"
#include "notices.h"
#include "offers.h"
#include "player_turn.h"
#include "pushed_things.h"
#include "reach.h"
#include "saving.h"
#include "sequences.h"
#include "solid_bodies.h"

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        enum Use : uint8_t // SHGame.SHInteractionInterface.E_InteractionID
        {
            kUsePlace = 1, kEnterWay = 5, kLeaveWay = 6, kCheck = 8, kOpen = 10, kClose = 11, kLock = 12, kUnlock = 13, kExamine = 14, kUseItem = 17, kStartPushing = 19, kStopPushing = 20, kBeginOwn = 21, kEndOwn = 22, kTryLocked = 26
        };

        struct Used
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& what;

            template <typename T> T& Of(const char16_t* name) const { return Field<T>(m, what, name); }
            bool Is(const char16_t* cls) const { return Steps::Is(m, what, cls); }
            ScriptObject* Current() const { return m.Use(Of<ScriptObject*>(u"m_CurrInteraction")); }
            void Raise(const char16_t* kind, int32_t exit) const
            {
                ScriptObject* const use = Current();
                RaiseEvents(m, state, what, kind, use ? Field<ScriptObject*>(m, *use, u"m_Instigator") : nullptr, exit);
            }
        };

        void Loading(const Used& u, bool shown) // function 384 of the notices, 82AE3F78: that the parts of the world behind a door are not there yet
        {
            if (ScriptObject* const screen = Notices(u.m, u.state))
                ShowActivity(u.m, *screen, Field<ScriptName>(u.m, *screen, u"GameLoadingTextID"), shown);
        }

        // ---- Doors ----

        void DoorBegins(const Used& u, ScriptObject& use) // 82B2AEE8
        {
            ScriptMachine& m = u.m;
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use;
            u.Of<bool>(u"UsedByPlayer") = true;
            ScriptObject* const who = As(m, Field<ScriptObject*>(m, use, u"m_Instigator"), u"Engine.Actor");
            switch (Field<uint8_t>(m, use, u"m_ID"))
            {
            case kCheck:
            case kTryLocked:
                u.Of<bool>(u"OpenToMin") = DoorOpensToMin(m, u.what, who);
                CheckDoor(m, u.state, u.what);
                return;
            case kOpen:
                u.Of<bool>(u"OpenToMin") = DoorOpensToMin(m, u.what, who);
                u.Of<bool>(u"IsPeeking") = false;
                ShutDoorQuietly(m, u.state, u.what);
                if (Field<ScriptObject*>(m, use, u"m_Data"))
                    u.Raise(u"SHGame.SeqEvent_Door_Peek", 0), m.Warn("somebody looks through a door");
                else // from looking through it
                {
                    u.Raise(u"SHGame.SeqEvent_Door_Peek", 1), m.Warn("nobody looks through a door any more");
                    u.Raise(u"SHGame.SeqEvent_Door_Open", 0), m.Warn("somebody opens a door");
                }
                if (u.Of<ScriptArray>(u"StreamingLevels").count > 0)
                    Loading(u, !IsReadyBehindDoor(m, u.state, u.what));
                return;
            case kClose: Loading(u, false), CloseDoor(m, u.state, u.what); return;
            case kLock: TurnLock(m, u.state, u.what, true, true); return;
            case kUnlock: TurnLock(m, u.state, u.what, false, true); return;
            default: u.Of<bool>(u"UsedByPlayer") = false;
            }
        }

        void DoorEnds(const Used& u) // 82B2B270
        {
            if (ScriptObject* const use = u.Current())
            {
                const bool other = Field<ScriptObject*>(u.m, *use, u"m_Data") != nullptr;
                const char16_t* over = nullptr;
                switch (Field<uint8_t>(u.m, *use, u"m_ID"))
                {
                case kCheck: over = u"SHGame.SeqEvent_Door_Check"; break;
                case kOpen: over = other ? nullptr : u"SHGame.SeqEvent_Door_Open"; break;
                case kClose: over = other ? u"SHGame.SeqEvent_Door_Close" : u"SHGame.SeqEvent_Door_Peek"; break;
                case kLock: over = u"SHGame.SeqEvent_Door_Lock"; break;
                case kUnlock: over = u"SHGame.SeqEvent_Door_Unlock"; break;
                }
                if (over)
                    u.Raise(over, 1), u.m.Warn("somebody is done with a door");
            }
            u.Of<ScriptObject*>(u"m_CurrInteraction") = nullptr;
        }

        // ---- What is examined for the first time goes into the diary ----

        void Note(const Used& u, const Members& first)
        {
            const ScriptName record = first.Get<ScriptName>(u"m_DiaryID");
            if (ScriptObject* const notes = record == ScriptName{} ? nullptr : DiaryPart(u.m, u.state, u"Notes", u"SHGame.Notes"))
                AddNote(u.m, u.state, *notes, record, first.Get<bool>(u"m_DiaryNotify"), false);
        }

        // ---- Places for actions of the older kind (SHGame.ActionPoint), with what they offer (SHGame.OfferInteraction) ----

        // Which event of a level is about an offer: function 300 (82B1BF70, 82B1AE18, 82B1BC18, 82B1C158) and 304
        uint8_t EventOfOffer(ScriptMachine& m, ScriptObject& offer, uint8_t way)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, offer, cls); };
            if (is(u"SHGame.OfferSimpleActionPointUse"))
                return way == kUsePlace ? 4 : 0;
            if (is(u"SHGame.OfferInventoryOpen"))
                return way == kUseItem ? 3 : way == kUsePlace ? 4 : 0;
            if (is(u"SHGame.OfferTrajectory"))
                return way == kEnterWay ? 14 : way == kLeaveWay ? 15 : 0;
            return 0;
        }

        void OldPlace(const Used& u, ScriptObject& use, bool begins, bool well)
        {
            ScriptMachine& m = u.m;
            const uint8_t way = Field<uint8_t>(m, use, u"m_ID");
            const ScriptArray& offers = u.Of<ScriptArray>(u"m_OfferInteractions");
            for (int32_t i = offers.count; i-- > 0;)
            {
                ScriptObject& offer = The(m, At(offers, i));
                if (Is(m, offer, u"SHGame.OfferExamine"))
                {
                    if (way != kExamine)
                        continue;
                    int32_t& times = Field<int32_t>(m, offer, u"m_ExecutionsNum");
                    if (begins && ++times == 1)
                        Note(u, Inside(m, offer, u"m_FirstExecution"));
                    TellOldPlace(m, u.state, u.what, use, times == 1 ? 1 : 2, begins ? 0 : well ? 2 : 1);
                }
                else if (const uint8_t what = EventOfOffer(m, offer, way))
                {
                    if (Is(m, offer, u"SHGame.OfferInventoryOpen"))
                    {
                        if (begins && way == kUsePlace)
                            Field<bool>(m, offer, u"m_Used") = true;
                        if (!begins && way == kUseItem && well) // 82B1BDD8, function 948
                            throw NotWritten("something out of the bag is used at an old place");
                    }
                    TellOldPlace(m, u.state, u.what, use, what, begins ? 0 : well ? 2 : 1);
                }
            }
        }

        // ---- Places for actions (SHGame.ActionPoint2): functions 308 and 312 of the part that is in use ----

        void Item(const Used& u, ScriptObject& part, ScriptObject& use, bool begins, bool well) // 82B265F8, 82B26680
        {
            ScriptMachine& m = u.m;
            const uint8_t way = Field<uint8_t>(m, use, u"m_ID");
            if (way != kUseItem && way != kUsePlace)
                return;
            ScriptObject& who = The(m, Field<ScriptObject*>(m, use, u"m_Instigator"));
            const uint8_t what = way == kUseItem ? 5 : 4;
            if (Is(m, who, u"SHGame.SHPawn") && (begins ? way == kUseItem : way == kUsePlace || !well)) // nobody is hurt from opening the bag until it is over
                Field<bool>(m, who, u"CanBeInjured") = !begins;
            if (begins || way == kUsePlace || !well)
                return TellPlace(m, u.state, part, use, what, begins ? 0 : well ? 2 : 3);
            Field<bool>(m, part, u"m_Used") = true;
            ScriptObject& bag = The(m, As(m, Field<ScriptObject*>(m, use, u"m_Data"), u"SHGame.SHInteractionData_OpenInventory"));
            TellPlace(m, u.state, part, use, what, 2, &Field<int32_t>(m, bag, u"m_UsedSetIndex"));
            ScriptObject& offer = MakeOffer(m, u.state, kUsePlace, who, u.what, 1, 0, PlacesToBegin(m, u.state, u.what, &who), DataOfItem(m, u.state, part, who));
            ScriptObject& next = Deeds::UseOfPlace(m, u.state, offer);
            Field<bool>(m, next, u"DueToItemsUsage") = true;
            ScriptArray& sets = Field<ScriptArray>(m, next, u"m_AnimSets");
            const ScriptArray& known = u.Of<ScriptArray>(u"m_AnimSets"); // function 52
            Empty(m, next, u"m_AnimSets");
            for (int32_t i = 0; i < known.count; i++)
                if (ScriptObject* const one = At(known, i))
                {
                    InsertInArray(ElementOf(m, next, u"m_AnimSets"), sets, sets.count, 1);
                    reinterpret_cast<ScriptObject**>(sets.data)[sets.count - 1] = one;
                }
            Append(m, who, u"m_NewActions", &next); // function 1228
        }

        void Place(const Used& u, ScriptObject& use, bool begins, bool well)
        {
            ScriptMachine& m = u.m;
            const ScriptArray& parts = u.Of<ScriptArray>(u"m_CompList");
            const int32_t now = u.Of<int32_t>(u"m_ActiveCompIndex");
            if (now < 0 || now >= parts.count)
                throw ScriptError("a place for an action that has none");
            ScriptObject& part = The(m, At(parts, now));
            const uint8_t way = Field<uint8_t>(m, use, u"m_ID");
            const int32_t exit = begins ? 0 : well ? 2 : 3;
            const auto tell = [&](uint8_t what, int32_t by) { TellPlace(m, u.state, part, use, what, by); };
            if (Is(m, part, u"SHGame.ActionPoint2Component_Use")) // 82B26198, 82B261C8
            {
                if (way == kUsePlace)
                    tell(4, exit);
            }
            else if (Is(m, part, u"SHGame.ActionPoint2Component_UseItem"))
                Item(u, part, use, begins, well);
            else if (Is(m, part, u"SHGame.ActionPoint2Component_Examine")) // 82B25738, 82B25848
            {
                if (way != kExamine)
                    return;
                int32_t& times = Field<int32_t>(m, part, u"m_ExecutionsNum");
                if (begins && ++times == 1)
                    Note(u, Inside(m, part, u"m_FirstExecution"));
                if (!begins && !well)
                    m.Warn("something is examined, but not to the end"); // the original takes it as done all the same
                tell(times == 1 ? 2 : 3, begins ? 0 : 2);
            }
            else if (Is(m, part, u"SHGame.ActionPoint2Component_Trajectory")) // 82B25F20, 82B25F80
            {
                if (way == kEnterWay)
                    tell(13, exit);
                else if (way == kLeaveWay)
                    tell(Field<bool>(m, The(m, As(m, Field<ScriptObject*>(m, use, u"m_Data"), u"SHGame.SHInteractionData_TrajectoryLeave")), u"m_AtTheEnd") ? 15 : 14, exit);
            }
            else if (Is(m, part, u"SHGame.ActionPoint2Component_CustomAction") && (way == kBeginOwn || way == kEndOwn)) // 82B25448, 82B254C0
            {
                if (begins && way == kBeginOwn)
                    Field<ScriptObject*>(m, part, u"m_CurrentUser") = As(m, Field<ScriptObject*>(m, use, u"m_Instigator"), u"SHGame.SHPawn");
                if (!begins && way == kEndOwn)
                    Field<ScriptObject*>(m, part, u"m_CurrentUser") = nullptr;
                tell(way == kBeginOwn ? 6 : 7, exit);
            }
        }
    }

    void TellOldPlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject& use, uint8_t what, int32_t exit)
    {
        RaiseEvents(m, state, place, u"SHGame.SeqEvent_ActionPoint", Field<ScriptObject*>(m, use, u"m_Instigator"), exit, [&](ScriptObject& event) { return Field<uint8_t>(m, event, u"m_Event") == what; });
    }

    void TellPlace(ScriptMachine& m, EngineState& state, ScriptObject& part, ScriptObject& use, uint8_t what, int32_t exit, const int32_t* item)
    {
        constexpr uint8_t kItemUsed = 5;
        ScriptObject* const place = Field<ScriptObject*>(m, part, u"m_Owner");
        if (!place)
            throw ScriptError("a way to use something that is nowhere");
        const int32_t which = Field<int32_t>(m, part, u"m_Index");
        RaiseEvents(m, state, *place, u"SHGame.SeqEvent_ActionPoint2", Field<ScriptObject*>(m, use, u"m_Instigator"), exit, [&](ScriptObject& event) {
            const Members asked = Inside(m, event, u"m_Settings");
            if (asked.Get<uint8_t>(u"m_Event") != what || asked.Get<int32_t>(u"m_CompIndex") != which)
                return false;
            if (item && what == kItemUsed)
                Field<int32_t>(m, event, u"m_DataInt") = *item;
            return true;
        });
    }

    void UseBegins(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& use)
    {
        constexpr uint8_t kTaken = 4; // m_State
        const Used u{ m, state, what };
        if (u.Is(u"SHGame.Door"))
            return DoorBegins(u, use);
        if (u.Is(u"SHGame.SHPickup")) // 82C33C08
        {
            u.Of<ScriptObject*>(u"m_Interaction") = &use, u.Of<uint8_t>(u"m_State") = kTaken;
            ScriptObject& body = Needed(m, what, u"CollisionComponent");
            Inside(m, body, u"RBCollideWithChannels").Get<bool>(u"Pawn") = false;
            return RenewBodyKind(m, state, body); // function 552
        }
        if (u.Is(u"SHGame.SHPickupFactory")) // 82C366B0
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use, u.Of<uint8_t>(u"m_State") = kTaken;
        else if (u.Is(u"SHGame.SHPickupStack")) // 82C3C028
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use;
        else if (u.Is(u"SHGame.SHTrigger") || u.Is(u"SHGame.SHTriggerVolume")) // 82C3CA98, 82C3D088
            RaiseEvents(m, state, what, u"SHGame.SeqEvent_OnUse", Field<ScriptObject*>(m, use, u"m_Instigator"), 0); // 82C11B08
        else if (u.Is(u"SHGame.ActionPoint2")) // 82B1CC48
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use, Place(u, use, true, true);
        else if (u.Is(u"SHGame.ActionPoint")) // 82B19D18
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use, OldPlace(u, use, true, true);
        else if (u.Is(u"SHGame.PushableObject")) // 82B30CB0
        {
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use;
            const bool starts = Field<uint8_t>(m, use, u"m_ID") == kStartPushing;
            ScriptObject*& holds = u.Of<ScriptObject*>(u"m_Manipulator");
            if (starts)
            {
                ScriptObject& mesh = Needed(m, what, u"m_SkelMesh");
                ScriptObject* const person = As(m, Field<ScriptObject*>(m, use, u"m_Instigator"), u"SHGame.SHPawn");
                holds = person ? person : throw ScriptError("something pushed by nobody");
                Field<ScriptObject*>(m, mesh, u"ShadowParent") = Field<ScriptObject*>(m, *person, u"Mesh");
                SetLightEnvironment(m, state, mesh, Field<ScriptObject*>(m, *person, u"LightEnvironment"));
            }
            else
                HushPushing(m, state, what);
            RaiseEvents(m, state, what, u"SHGame.SeqEvent_PushableObject", holds, starts ? 0 : 1); // 82C12B48
            if (starts && state.touched)
                EndGlow(m, *state.touched, &what, true);
        }
        else if (u.Is(u"SHGame.EntityBaseInteractions")) // 83134968
            u.Of<ScriptObject*>(u"m_CurrInteraction") = &use;
    }

    void UseEnds(ScriptMachine& m, EngineState& state, ScriptObject& what, bool well)
    {
        enum : uint8_t { kReady = 2, kLies = 3, kTaken = 4 }; // m_State
        const Used u{ m, state, what };
        if (u.Is(u"SHGame.Door"))
            return DoorEnds(u);
        if (u.Is(u"SHGame.SHPickup")) // 82C33C38
        {
            u.Of<ScriptObject*>(u"m_Interaction") = nullptr;
            if (!u.Of<bool>(u"bDeleteMe") && !what.pending_kill) // function 48, 823A6148
                u.Of<uint8_t>(u"m_State") = kLies;
            return;
        }
        if (u.Is(u"SHGame.SHPickupFactory")) // 82C366C0
        {
            if (u.Is(u"SHGame.SHPickupFactory_Mystery")) // 82C3A960
                if (ScriptObject*& film = u.Of<ScriptObject*>(u"m_MoviePlayer"))
                    CloseMovie(m, state, *m.Use(film), true), film = nullptr;
            u.Of<ScriptObject*>(u"m_CurrInteraction") = nullptr;
            if (uint8_t& now = u.Of<uint8_t>(u"m_State"); now == kTaken)
                now = kReady;
            return;
        }
        if (u.Is(u"SHGame.PushableObject")) // 82B30D98
        {
            if (Field<uint8_t>(m, The(m, u.Current()), u"m_ID") == kStopPushing)
            {
                PlaceHolds(m, state, what);
                ScriptObject &mesh = Needed(m, what, u"m_SkelMesh"), &light = Needed(m, what, u"m_DynLightEnv");
                Field<ScriptObject*>(m, mesh, u"ShadowParent") = nullptr;
                SetLightEnvironment(m, state, mesh, &light);
                if (const auto s = state.surroundings.find(&light); s != state.surroundings.end())
                    s->second.first = true; // worked out anew
                u.Of<ScriptObject*>(u"m_Manipulator") = nullptr;
                u.Of<bool>(u"m_OfferHack") = true;
            }
            u.Of<ScriptObject*>(u"m_CurrInteraction") = nullptr;
            return;
        }
        const bool place = u.Is(u"SHGame.ActionPoint2");
        if (place || u.Is(u"SHGame.ActionPoint")) // 82B1CC70, 82B19D78
        {
            ScriptObject& use = The(m, u.Current());
            place ? Place(u, use, false, well) : OldPlace(u, use, false, well);
        }
        if (place || u.Is(u"SHGame.SHPickupStack") || u.Is(u"SHGame.EntityBaseInteractions")) // 82C3C030, 82AD7F18
            u.Of<ScriptObject*>(u"m_CurrInteraction") = nullptr;
    }

    namespace
    {
        template <typename Tells> void Both(ScriptMachine& m, ScriptObject& use, const Tells& tells) // what is used, and then who uses it; people do nothing here
        {
            for (const char16_t* who : { u"m_Target", u"m_Instigator" }) // 82B23F70, 82B23F18
                if (ScriptObject* const one = m.Use(Field<ScriptObject*>(m, use, who)); one && CanBeUsed(m, *one))
                    tells(*one);
        }
        void Reach(ScriptMachine& m, EngineState& state, ScriptObject& use, uint8_t to) // of a player: what is near them does not matter while they use something
        {
            ScriptObject* const who = As(m, Field<ScriptObject*>(m, use, u"m_Instigator"), u"SHGame.SHPawn");
            if (ScriptObject* const reach = who ? m.Use(Field<ScriptObject*>(m, *who, u"m_InteractionManager")) : nullptr)
                SetReachState(m, state, *reach, to);
        }
    }

    void BeginUse(ScriptMachine& m, EngineState& state, ScriptObject& action)
    {
        ScriptObject& use = Needed(m, action, u"m_Desc");
        Reach(m, state, use, 1);
        Both(m, use, [&](ScriptObject& one) { UseBegins(m, state, one, use); });
    }

    void EndUse(ScriptMachine& m, EngineState& state, ScriptObject& action)
    {
        constexpr int32_t kDidNotSucceed = 4; // m_Status
        ScriptObject& use = Needed(m, action, u"m_Desc");
        const bool well = Field<int32_t>(m, action, u"m_Status") != kDidNotSucceed; // function 308, 82A61358
        Both(m, use, [&](ScriptObject& one) { UseEnds(m, state, one, well); });
        Reach(m, state, use, 0);
        Field<ScriptObject*>(m, action, u"m_Desc") = nullptr;
    }

    void RegisterUses(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.PawnActionAttack.GetTargetPosition", [&state](NativeCall& call) { call.Return(Persons::AimOf(call.machine, state, *call.self)); }); // 82B887A8
        machine.Register(u"SHGame.PawnActionInteraction.OnStart", [&state](NativeCall& call) { BeginUse(call.machine, state, *call.self); });
        machine.Register(u"SHGame.PawnActionInteraction.OnEnd", [&state](NativeCall& call) { EndUse(call.machine, state, *call.self); }); // 82B88798
        machine.Register(u"SHGame.SHPlayerPawn.OnInteractionEnd", [&state](NativeCall& call) { UseEnds(call.machine, state, *call.self, call.Get<bool>(0)); }); // 82B89730
        machine.Register(u"SHGame.SHPawn.PawnStateSet", [&state](NativeCall& call) { // 82B8A0C8, 82C1A738
            constexpr uint8_t kLies = 11;
            const uint8_t which = call.Get<uint8_t>(0);
            if (which == kLies)
                LieDown(call.machine, state, *call.self);
            SetPawnState(call.machine, *call.self, which, true, call.Get<ScriptObject*>(1));
        });
        machine.Register(u"SHGame.SHPawn.PawnStateClear", [](NativeCall& call) { SetPawnState(call.machine, *call.self, call.Get<uint8_t>(0), false, nullptr); }); // 82B8A188
    }
}
