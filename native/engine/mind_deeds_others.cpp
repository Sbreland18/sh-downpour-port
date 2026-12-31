// What a character does to carry out the commands of a mind that are not only a player's (82CE2950), and to make use of what a thing in the level
// offers them (function 356, 82CEA870 and 82CE51E8).

#include "mind_deeds.h"
#include "../core/scalar_math.h"
#include "../core/text.h"
#include "ai_orders.h"
#include "aims.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "hands.h"
#include "minds.h"
#include "newcomers.h"
#include "pickup_places.h"
#include "player_turn.h"
#include "reach.h"
#include "teleport.h"
#include "thinking.h"
#include "level_steps.h"
#include "conditions.h"
#include "hand_attacks.h"
#include "mind_body.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace Deeds
    {
        namespace
        {
            enum Offer : uint8_t // SHGame.SHInteractionInterface.E_InteractionID
            {
                kUsePoint = 1, kEnterHidespot = 2, kLeaveHidespot = 3, kTakeOut = 4, kEnterTrajectory = 5, kLeaveTrajectory = 6, kPickUp = 7, kCheckDoor = 8, kOpen = 10, kClose = 11, kLock = 12,
                kUnlock = 13, kExamine = 14, kInteract = 15, kUse = 16, kInventory = 17, kPushStart = 19, kPushStop = 20, kEnterPoint = 21, kLeavePoint = 22, kCheck = 26
            };

            ScriptObject& TargetOf(ScriptMachine& m, ScriptObject& offer) { return Needed(m, offer, u"m_Target"); }
            uint8_t KindOfPerson(ScriptMachine& m, ScriptObject& person) { return Field<uint8_t>(m, person, u"m_PawnType"); }
            bool IsNone(const ScriptName& name) { return name == ScriptName(); }
            template <typename T> void Take(ScriptMachine& m, ScriptObject& to, const char16_t* what, const Members& from, const char16_t* which) { Field<T>(m, to, what) = from.Get<T>(which); }
            template <typename T> void Take(ScriptMachine& m, ScriptObject& to, const char16_t* what, ScriptObject& from, const char16_t* which) { Field<T>(m, to, what) = Field<T>(m, from, which); }

            // Of a list for different kinds of people, the element for one of them
            std::optional<Members> For(ScriptMachine& m, ScriptObject& o, const char16_t* list, uint8_t kind)
            {
                const ScriptArray& all = Field<ScriptArray>(m, o, list);
                for (int32_t i = 0; i < all.count; i++)
                    if (const Members one = InList(m, o, list, all, i); one.Get<uint8_t>(u"m_PawnType") == kind)
                        return one;
                return {};
            }

            void Append(ScriptMachine& m, ScriptObject& to, const char16_t* list, ScriptObject* one)
            {
                ScriptArray& all = Field<ScriptArray>(m, to, list);
                InsertInArray(ElementOf(m, to, list), all, all.count, 1);
                reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = one;
            }

            uint8_t TeamOf(ScriptMachine& m, ScriptObject& controller) // function 332, 82548220
            {
                constexpr uint8_t kNone = 255;
                if (ScriptObject* const player = m.Use(Field<ScriptObject*>(m, controller, u"PlayerReplicationInfo")))
                {
                    ScriptObject* const team = m.Use(Field<ScriptObject*>(m, *player, u"Team"));
                    return team ? uint8_t(Field<int32_t>(m, *team, u"TeamIndex")) : kNone;
                }
                const ScriptFunction* const asks = m.FindFunction(controller, m.NameFrom(u"ScriptGetTeamNum"));
                if (!asks)
                    throw ScriptError("a controller that knows no team");
                uint8_t team = 0;
                m.Event(controller, *asks, {}, {}, reinterpret_cast<std::byte*>(&team));
                return team;
            }

            void StandAsNow(ScriptMachine& m, ScriptObject& action, ScriptObject& person, bool on_ground) // where somebody is
            {
                Vector at = Field<Vector>(m, person, u"Location");
                if (on_ground)
                    at.z -= Field<float>(m, Needed(m, person, u"CylinderComponent"), u"CollisionHeight");
                Field<Vector>(m, action, u"m_StartPos") = at, Field<Vector>(m, action, u"m_StartDir") = Persons::Ahead(Field<Rotator>(m, person, u"Rotation"));
            }

            // How an SHGame.ActionPoint2 is entered and left
            void AsPointSays(ScriptMachine& m, ScriptObject& action, const Members& user)
            {
                Field<bool>(m, action, u"DisableActorCollision") = !user.Get<bool>(u"m_CollideWithActors"), Field<bool>(m, action, u"DisableWorldCollision") = !user.Get<bool>(u"m_CollideWithWorld");
                Take<float>(m, action, u"NewPawnCylinderHeight", user, u"m_CollCylinderHeight"), Take<float>(m, action, u"NewPawnCylinderRadius", user, u"m_CollCylinderRadius");
            }

            uint8_t HowHard(ScriptMachine& m, EngineState& state) // 82B93250
            {
                ScriptObject* const world = WorldInfo(state);
                ScriptObject* const game = world ? As(m, Field<ScriptObject*>(m, *world, u"Game"), u"SHGame.SHGameInfo") : nullptr;
                return game ? GameDifficulty(m, state, *game) : 0;
            }

            // ---- What an offer comes to ----

            ScriptObject* UsePoint(ScriptMachine& m, EngineState& state, ScriptObject& offer) // 82B1F0B0
            {
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionActionPointUse", offer);
                ScriptObject* const data = As(m, Field<ScriptObject*>(m, offer, u"m_Data"), u"SHGame.SHInteractionData_ActionPointUse");
                if (!data)
                    return &action;
                Field<bool>(m, action, u"DueToItemsUsage") = false;
                Take<ScriptName>(m, action, u"AnimName", *data, u"AnimUseName"), Take<ScriptName>(m, action, u"CustomIdle", *data, u"AnimIdleName");
                constexpr std::pair<const char16_t*, const char16_t*> kReals[] = { { u"AnimationBlendTime", u"AnimUseBlendTime" }, { u"AnimationIdleBlendTime", u"AnimIdleBlendTime" }, { u"ApproachSpeed", u"ApproachSpeed" }, { u"NewPawnCylinderHeight", u"NewPawnCylinderHeight" }, { u"NewPawnCylinderRadius", u"NewPawnCylinderRadius" } };
                for (const auto& [to, from] : kReals)
                    Take<float>(m, action, to, *data, from);
                constexpr std::pair<const char16_t*, const char16_t*> kBits[] = { { u"bDoNotFinish", u"DoNotFinish" }, { u"bActivateRightHandAnim", u"FixRightHand" }, { u"SnapToTerrain", u"SnapToTerrain" }, { u"InstantTeleportOnEntryPosition", u"TeleportOnEntryPosition" }, { u"DisableActorCollision", u"DisableActorCollision" }, { u"DisableWorldCollision", u"DisableWorldCollision" } };
                for (const auto& [to, from] : kBits)
                    Take<bool>(m, action, to, *data, from);
                ScriptObject* const point = As(m, &TargetOf(m, offer), u"SHGame.ActionPoint2");
                if (!point)
                    return &action;
                // The things that move along with it. 82B1FD10
                std::vector<ScriptObject*> meshes;
                const ScriptArray& actors = Field<ScriptArray>(m, *point, u"m_AnimAnimActors");
                for (int32_t i = actors.count; i-- > 0;)
                    if (ScriptObject* const actor = m.Use(At(actors, i)))
                        for (int32_t k = Field<ScriptArray>(m, *actor, u"Components").count; k-- > 0;)
                            if (ScriptObject* const mesh = As(m, At(Field<ScriptArray>(m, *actor, u"Components"), k), u"Engine.SkeletalMeshComponent"))
                                meshes.push_back(mesh);
                if (!meshes.empty())
                    Empty(m, action, u"OtherMeshes");
                for (ScriptObject* const mesh : meshes)
                    Append(m, action, u"OtherMeshes", mesh);
                return &action;
            }

            ScriptObject* PickUp(ScriptMachine& m, EngineState& state, ScriptObject& offer, int32_t at, bool keep) // 82BA2EE0
            {
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionPickUp", offer);
                Field<int32_t>(m, action, u"m_AttachIndex") = at, Field<bool>(m, action, u"m_KeepInHand") = keep;
                ScriptObject& target = TargetOf(m, offer);
                ScriptObject*& item = Field<ScriptObject*>(m, action, u"m_Item");
                if (Is(m, target, u"SHGame.SHPickup"))
                    item = Field<ScriptObject*>(m, target, u"m_Item");
                else if (Is(m, target, u"SHGame.SHPickupFactory") || Is(m, target, u"SHGame.SHPickupStack"))
                    item = ThingFrom(m, state, target);
                if (!item)
                    return nullptr; // the original notes in its log that there is nothing to pick up
                Field<ScriptObject*>(m, *m.Use(item), u"m_Owner") = &target;
                if (keep || at != 0)
                    return &action;
                ScriptObject *const person = Person(m, Field<ScriptObject*>(m, offer, u"m_Instigator")), *const weapon = As(m, item, u"SHGame.SHInventory_Weapon");
                if (person && weapon && Inside(m, KindOf(m, *weapon), u"m_XFire").Get<bool>(u"m_Allowed")
                    && PlaceInBag(m, Needed(m, *person, u"m_InventoryManager"), Inside(m, Needed(m, *weapon, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID")) != -1)
                    Field<bool>(m, action, u"m_KeepAnimSet") = true;
                return &action;
            }

            ScriptObject* EnterHidespot(ScriptMachine& m, EngineState& state, ScriptObject& offer) // 82BA2A68
            {
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionHidespotEnter", offer);
                ScriptObject &target = TargetOf(m, offer), *const data = m.Use(Field<ScriptObject*>(m, offer, u"m_Data"));
                if (Is(m, target, u"SHGame.ActionPoint2_HideSpot"))
                {
                    const auto user = For(m, target, u"m_DataHide", KindOfPerson(m, Needed(m, offer, u"m_Instigator")));
                    if (!user)
                        return nullptr;
                    Take<ScriptName>(m, action, u"m_AnimName", *user, u"m_AnimEnter"), Take<ScriptName>(m, action, u"m_AnimNameIdle", *user, u"m_AnimIdle");
                    Take<bool>(m, action, u"m_SnapToTerrain", Inside(m, target, u"m_Tweaks"), u"m_Snap");
                    return &action;
                }
                if (!Is(m, target, u"SHGame.Hidespot") || !data)
                    return nullptr;
                Take<ScriptName>(m, action, u"m_AnimName", *data, u"AnimName"), Take<ScriptName>(m, action, u"m_AnimNameIdle", *data, u"AnimNameIdle");
                return &action;
            }

            ScriptObject* LeaveHidespot(ScriptMachine& m, EngineState& state, ScriptObject& offer) // 82BA2B68
            {
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionHidespotLeave", offer);
                ScriptObject &target = TargetOf(m, offer), *const data = m.Use(Field<ScriptObject*>(m, offer, u"m_Data"));
                if (Is(m, target, u"SHGame.ActionPoint2_HideSpot"))
                {
                    const auto user = For(m, target, u"m_DataHide", KindOfPerson(m, Needed(m, offer, u"m_Instigator")));
                    if (!user)
                        return nullptr;
                    Take<ScriptName>(m, action, u"m_AnimName", *user, u"m_AnimLeave");
                    return &action;
                }
                if (!Is(m, target, u"SHGame.Hidespot") || !data)
                    return nullptr;
                Take<ScriptName>(m, action, u"m_AnimName", *data, u"AnimName");
                return &action;
            }

            ScriptObject* TakeOutOfHidespot(ScriptMachine& m, EngineState& state, ScriptObject& offer) // 82BA2C38
            {
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionHidespotTakeOut", offer);
                ScriptObject &target = TargetOf(m, offer), *const data = m.Use(Field<ScriptObject*>(m, offer, u"m_Data"));
                if (Is(m, target, u"SHGame.ActionPoint2_HideSpot"))
                {
                    ScriptObject* const hidden = Field<ScriptObject*>(m, target, u"m_HiddenPawn");
                    const auto hides = Field<ScriptArray>(m, target, u"m_DataHide").count ? For(m, target, u"m_DataHide", KindOfPerson(m, The(m, hidden))) : std::nullopt;
                    const auto pulls = For(m, target, u"m_DataPull", KindOfPerson(m, Needed(m, offer, u"m_Instigator")));
                    if (!hides || !pulls)
                        return nullptr;
                    Take<ScriptName>(m, action, u"m_AnimName", *pulls, u"m_AnimTakeOut"), Take<ScriptName>(m, action, u"m_HiddenPawnAnimName", *hides, u"m_AnimTakeOut");
                    Field<ScriptObject*>(m, action, u"m_HiddenPawn") = hidden;
                    return &action;
                }
                if (!Is(m, target, u"SHGame.Hidespot") || !data)
                    return nullptr;
                Take<ScriptName>(m, action, u"m_AnimName", *data, u"AnimNameEnemy"), Take<ScriptName>(m, action, u"m_HiddenPawnAnimName", *data, u"AnimNamePlayer");
                Field<ScriptObject*>(m, action, u"m_HiddenPawn") = Person(m, Field<ScriptObject*>(m, target, u"Intruder")); // function 952, 82B1A200
                return &action;
            }

            constexpr const char16_t* kOnTrajectory[] = { u"m_Idle", u"m_IdleLeft", u"m_IdleRight", u"m_Forward", u"m_ForwardLeft", u"m_ForwardRight", u"m_Backward", u"m_BackwardLeft", u"m_BackwardRight", u"m_FallLeft", u"m_FallRight", u"m_LeaveForward", u"m_LeaveBackward" };
            constexpr const char16_t* kBalance[] = { u"m_BalanceChangeSpeed", u"m_BalanceChangeMinTime", u"m_BalanceChangeMaxTime", u"m_FallTimeout" };

            ScriptObject* EnterTrajectory(ScriptMachine& m, EngineState& state, ScriptObject& offer) // 82BA3400
            {
                constexpr uint8_t kSettings = 3; // for easy, normal and hard
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionTrajectoryEnter", offer);
                ScriptObject& target = TargetOf(m, offer);
                const auto settings = [&](const char16_t* name) {
                    const uint8_t hard = HowHard(m, state);
                    if (hard >= kSettings)
                        throw ScriptError("a balance for no known difficulty");
                    const ObjectVariable& all = VariableOf(m, *target.type, name);
                    return Members(m, *all.structure, target.data + all.offset + size_t(hard) * all.element_size);
                };
                if (Is(m, target, u"SHGame.ActionPoint2_Trajectory"))
                {
                    const auto user = WalkerOf(m, target, Needed(m, offer, u"m_Instigator"));
                    if (!user)
                        throw ScriptError("a trajectory for somebody whom it does not know");
                    const Members balance = settings(u"m_Settings"), tweaks = Inside(m, target, u"m_Tweaks");
                    CopyValue(VariableOf(m, *action.type, u"m_Path"), action.data + VariableOf(m, *action.type, u"m_Path").offset, target.data + VariableOf(m, *target.type, u"m_Path").offset);
                    Take<bool>(m, action, u"m_SnapToTerrain", tweaks, u"m_Snap"), Take<bool>(m, action, u"m_TeleportOnEntryPosition", tweaks, u"m_Teleport"), Take<float>(m, action, u"m_ApproachSpeed", tweaks, u"m_ApproachSpeed");
                    for (const char16_t* const name : kOnTrajectory)
                        Take<ScriptName>(m, action, name, *user, name);
                    Take<ScriptName>(m, action, u"m_Enter", *user, u"m_Enter"), Take<ScriptName>(m, action, u"m_Death", *user, u"m_Death");
                    for (const char16_t* const name : { u"m_FixRightHand", u"m_CollideWithActors", u"m_CollideWithWorld" })
                        Take<bool>(m, action, name, *user, name);
                    Take<float>(m, action, u"m_NewPawnCylinderHeight", *user, u"m_CollCylinderHeight"), Take<float>(m, action, u"m_NewPawnCylinderRadius", *user, u"m_CollCylinderRadius");
                    Take<bool>(m, action, u"m_ShouldBalance", balance, u"m_Balance");
                    for (const char16_t* const name : kBalance)
                        Take<float>(m, action, name, balance, name);
                    return &action;
                }
                ScriptObject* const data = As(m, Field<ScriptObject*>(m, offer, u"m_Data"), u"SHGame.SHInteractionData_ActionPointUse");
                if (!Is(m, target, u"SHGame.ActionPointMoveOnTrajectory") || !data)
                    return nullptr;
                Take<bool>(m, action, u"m_TeleportOnEntryPosition", *data, u"TeleportOnEntryPosition");
                Field<bool>(m, action, u"m_CollideWithActors") = !Field<bool>(m, *data, u"DisableActorCollision"), Field<bool>(m, action, u"m_CollideWithWorld") = !Field<bool>(m, *data, u"DisableWorldCollision");
                Take<float>(m, action, u"m_NewPawnCylinderHeight", *data, u"NewPawnCylinderHeight"), Take<float>(m, action, u"m_NewPawnCylinderRadius", *data, u"NewPawnCylinderRadius");
                const ScriptArray& points = Field<ScriptArray>(m, target, u"m_AssociatedPathPoints");
                for (int32_t i = 0; i < points.count; i++)
                    if (ScriptObject* const point = At(points, i))
                        Append(m, action, u"m_Path", point);
                Take<ScriptName>(m, action, u"m_Enter", target, u"m_EnterForward");
                for (const char16_t* const name : kOnTrajectory)
                    Take<ScriptName>(m, action, name, target, name);
                const Members balance = settings(u"DifficultyProperties");
                Take<bool>(m, action, u"m_ShouldBalance", balance, u"m_ShouldBalance");
                for (const char16_t* const name : kBalance)
                    Take<float>(m, action, name, balance, name);
                return &action;
            }

            // 82CE51E8 for the last kinds: an SHGame.ActionPoint2 with an action of its own begins or ends
            ScriptObject* OwnAction(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& command, ScriptObject& offer, uint8_t id)
            {
                ScriptObject* const data = As(m, Field<ScriptObject*>(m, offer, u"m_Data"), u"SHGame.SHInteractionData_CustomAction");
                ScriptObject* const what = As(m, Field<ScriptObject*>(m, Needed(m, command, u"m_Interaction"), u"m_WrappedObject"), u"Engine.Actor");
                ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionActionPointUse", MakeOffer(m, state, id, person, The(m, what), 2, 0, Field<ScriptObject*>(m, offer, u"m_ExecDesc")));
                const Members user = UserOfPlace(m, TargetOf(m, offer), Inside(m, The(m, data), u"m_Data").Get<int32_t>(u"Dummy"));
                const bool enters = id == kEnterPoint;
                Take<ScriptName>(m, action, u"AnimName", user, enters ? u"m_AnimEntry" : u"m_AnimLeave");
                Field<ScriptName>(m, action, u"CustomIdle") = enters ? user.Get<ScriptName>(u"m_AnimAction") : ScriptName();
                Field<bool>(m, action, u"bDoNotFinish") = enters;
                if (ScriptObject& target = TargetOf(m, offer); Is(m, target, u"SHGame.ActionPoint2"))
                {
                    const Members tweaks = Inside(m, target, u"m_Tweaks");
                    Take<bool>(m, action, u"SnapToTerrain", tweaks, u"m_Snap"), Take<bool>(m, action, u"InstantTeleportOnEntryPosition", tweaks, u"m_Teleport"), Take<float>(m, action, u"ApproachSpeed", tweaks, u"m_ApproachSpeed");
                }
                AsPointSays(m, action, user);
                return &action;
            }
        }

        ScriptObject& UseOfPlace(ScriptMachine& m, EngineState& state, ScriptObject& offer) { return *UsePoint(m, state, offer); }

        ScriptObject* Offered(ScriptMachine& m, EngineState& state, const Mind& mind, ScriptObject& command, ScriptObject& offer)
        {
            const uint8_t id = Field<uint8_t>(m, offer, u"m_ID");
            const auto simply = [&](const char16_t* cls) { return &ToDo(m, state, cls, offer); };
            ScriptObject* const data = m.Use(Field<ScriptObject*>(m, offer, u"m_Data"));
            switch (id)
            {
            case kInventory: return simply(u"SHGame.PawnActionOpenInventory");
            case kEnterTrajectory: return EnterTrajectory(m, state, offer);
            case kPushStart: return simply(u"SHGame.PawnActionPushStart");
            case kPushStop: return simply(u"SHGame.PawnActionPushStop");
            case kPickUp:
                if (Is(m, command, u"SHGameAI.SHAICommandPickUp"))
                    return PickUp(m, state, offer, Field<int32_t>(m, command, u"m_AttachmentIndex"), Field<bool>(m, command, u"m_KeepInHandRequired"));
                return PickUp(m, state, offer, 0, true);
            case kUsePoint: return UsePoint(m, state, offer);
            case kEnterHidespot: return EnterHidespot(m, state, offer);
            case kLeaveHidespot: return LeaveHidespot(m, state, offer);
            case kUse: return simply(u"SHGame.PawnActionUse");
            case kCheckDoor: case kCheck: case kOpen: case kClose:
            {
                ScriptObject* const action = simply(id == kOpen ? u"SHGame.PawnActionOpen" : id == kClose ? u"SHGame.PawnActionClose" : u"SHGame.PawnActionCheck");
                if (As(m, data, u"SHGame.SHInteractionData_DoorOpen"))
                    Field<uint8_t>(m, *action, id == kClose ? u"m_CloseType" : u"m_OpenType") = Field<uint8_t>(m, *data, u"DoorOpenType") == 1 ? 1 : 2;
                return action;
            }
            case kLock: return simply(u"SHGame.PawnActionLock");
            case kUnlock: return simply(u"SHGame.PawnActionUnlock");
            case kExamine:
            {
                ScriptObject* const action = simply(u"SHGame.PawnActionExamine");
                if (As(m, data, u"SHGame.SHInteractionData_Examine"))
                    Take<std::u16string>(m, *action, u"m_SpeechID", *data, u"m_SpeechID"), Take<bool>(m, *action, u"m_SpeechIsGeneric", *data, u"m_GenericSpeech");
                return action;
            }
            case kTakeOut:
            {
                enum : uint8_t { kAgrees = 2, kRefuses = 3 };
                ScriptObject* const asked = As(m, KeptInMind(m, state, mind.Memory(), m.NameFrom(u"AI_MemTag_TakeHimOutOfHidespot")), u"SHGameAI.SHAIGlobalRequest");
                if (!asked)
                    return nullptr;
                ScriptObject* const action = TakeOutOfHidespot(m, state, offer);
                Field<uint8_t>(m, *asked, u"m_Status") = action ? kAgrees : kRefuses;
                if (action)
                    Take<ScriptName>(m, *asked, u"m_TheChosensAnswer", *action, u"m_HiddenPawnAnimName");
                return action;
            }
            case kInteract: return simply(u"SHGame.PawnActionInteraction");
            case kEnterPoint: case kLeavePoint: return OwnAction(m, state, The(m, Person(m, Field<ScriptObject*>(m, mind.Bridge(), u"m_Pawn"))), command, offer, id);
            default: return nullptr;
            }
        }
        ScriptObject& ToDo(ScriptMachine& m, EngineState& state, const char16_t* cls, ScriptObject& offer)
        {
            ScriptObject& action = Make(m, state, cls);
            Field<ScriptObject*>(m, action, u"m_Desc") = &offer;
            if (ScriptObject* const places = m.Use(Field<ScriptObject*>(m, offer, u"m_ExecDesc")); places && Field<ScriptArray>(m, *places, u"m_Points").count)
            {
                const Members first = InList(m, *places, u"m_Points", Field<ScriptArray>(m, *places, u"m_Points"), 0);
                Take<Vector>(m, action, u"m_StartPos", first, u"m_Pos"), Take<Vector>(m, action, u"m_StartDir", first, u"m_Dir");
            }
            return action;
        }

        ScriptObject* LeaveTrajectory(ScriptMachine& m, EngineState& state, ScriptObject& person, bool at_end)
        {
            constexpr uint32_t kTrajectory = 10; // of m_PawnStateData
            ScriptObject& data = Make(m, state, u"SHGame.SHInteractionData_TrajectoryLeave");
            Field<bool>(m, data, u"m_AtTheEnd") = at_end;
            ScriptObject& target = The(m, As(m, reinterpret_cast<ScriptObject**>(person.data + VariableOf(m, *person.type, u"m_PawnStateData").offset)[kTrajectory], u"Engine.Actor"));
            ScriptObject& action = ToDo(m, state, u"SHGame.PawnActionTrajectoryLeave", MakeOffer(m, state, kLeaveTrajectory, person, target, 2, 0, nullptr, &data));
            StandAsNow(m, action, person, false);
            const char16_t* const which = at_end ? u"m_LeaveForward" : u"m_LeaveBackward";
            if (Is(m, target, u"SHGame.ActionPoint2_Trajectory"))
            {
                const auto user = WalkerOf(m, target, person);
                if (!user)
                    throw ScriptError("a trajectory for somebody whom it does not know");
                Take<ScriptName>(m, action, u"m_AnimLeave", *user, which);
            }
            else if (Is(m, target, u"SHGame.ActionPointMoveOnTrajectory"))
                Take<ScriptName>(m, action, u"m_AnimLeave", target, which);
            else
                return nullptr;
            return &action;
        }

        namespace
        {
            struct Anybody
            {
                ScriptMachine& m;
                EngineState& state;
                ScriptObject& service;
                ScriptObject& command;
                const Mind mind;
                ScriptObject& bridge;

                Anybody(ScriptMachine& machine, EngineState& s, ScriptObject& part, ScriptObject& one) : m(machine), state(s), service(part), command(one), mind{ m, part }, bridge(mind.Bridge()) {}

                bool Is(const char16_t* cls) const { return Steps::Is(m, command, cls); }
                template <typename T> T& Of(const char16_t* name) const { return Field<T>(m, command, name); }
                ScriptObject& Body() const { return The(m, Field<ScriptObject*>(m, bridge, u"m_Pawn")); }
                ScriptObject& Whom() const { return The(m, Person(m, &Body())); }
                ScriptObject* Success() const { return Field<ScriptObject*>(m, service, u"m_ActionSuccess"); }
                ScriptObject* Failure() const { return Field<ScriptObject*>(m, service, u"m_ActionFail"); }
                ScriptObject& Own(const char16_t* cls) const { return Make(m, state, cls, &service); }
                ScriptObject* Wrapped(ScriptObject& agent) const { return m.Use(Field<ScriptObject*>(m, agent, u"m_WrappedObject")); }
                ScriptObject* Enemy() const { return Field<ScriptObject*>(m, mind.Memory(), u"m_PriorityEnemy"); }
                const Vector& Position() const { return Field<Vector>(m, Needed(m, service, u"m_Position"), u"m_Act"); }

                // The meshes with bones of others, who take part. 82CB6D78
                void Others(ScriptObject& action) const
                {
                    const ScriptArray& all = Of<ScriptArray>(u"m_OtherActors");
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        ScriptObject* const agent = m.Use(At(all, i));
                        ScriptObject* const one = agent ? Wrapped(*agent) : nullptr;
                        ScriptObject* const mesh = !one ? nullptr : Steps::Is(m, *one, u"Engine.SkeletalMeshActor") ? Field<ScriptObject*>(m, *one, u"SkeletalMeshComponent") : Person(m, one) ? Field<ScriptObject*>(m, *one, u"Mesh") : nullptr;
                        if (mesh)
                            Append(m, action, u"OtherMeshes", mesh);
                    }
                }
            };

            ScriptObject* Interact(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                ScriptObject& agent = Needed(m, d.command, u"m_Interaction");
                ScriptObject* const what = d.Wrapped(agent);
                if (!what || !CanBeUsed(m, *what))
                    return nullptr;
                std::vector<ScriptObject*> offers; // 82B11B38
                OffersOf(m, d.state, *what, d.Body(), offers);
                const auto offer = std::ranges::find(offers.rbegin(), offers.rend(), Field<uint8_t>(m, agent, u"m_InteractionId"), [&](ScriptObject* one) { return Field<uint8_t>(m, The(m, one), u"m_ID"); });
                if (offer == offers.rend())
                    return nullptr;
                ScriptObject* const action = Offered(m, d.state, d.mind, d.command, **offer);
                if (!action)
                    return nullptr;
                if (ScriptObject* const about = m.Use(Field<ScriptObject*>(m, *action, u"m_Desc")))
                    if (ScriptObject* const target = m.Use(Field<ScriptObject*>(m, *about, u"m_Target")); target && Is(m, *target, u"SHGame.ActionPoint2")) // function 52 of the interface, 8303D038
                    {
                        const ScriptArray& sets = Field<ScriptArray>(m, *target, u"m_AnimSets");
                        for (int32_t i = 0; i < sets.count; i++)
                            Append(m, *action, u"m_AnimSets", At(sets, i));
                    }
                ScriptObject* const places = m.Use(Field<ScriptObject*>(m, **offer, u"m_ExecDesc"));
                if (!places || Field<ScriptArray>(m, *places, u"m_Points").count <= 0) // from where one is
                {
                    Field<Vector>(m, *action, u"m_StartPos") = d.Position(), Field<Vector>(m, *action, u"m_StartDir") = Field<Vector>(m, Needed(m, d.service, u"m_DirBody"), u"m_Act");
                    return action;
                }
                const ScriptArray& points = Field<ScriptArray>(m, *places, u"m_Points");
                const Vector& at = d.Position();
                int32_t nearest = 0;
                const auto distance = [&](int32_t i) {
                    const Vector p = InList(m, *places, u"m_Points", points, i).Get<Vector>(u"m_Pos");
                    const float x = p.x - at.x, y = p.y - at.y, z = p.z - at.z;
                    return MulAdd(y, y, MulAdd(x, x, z * z));
                };
                const auto best = [&](int32_t i) { // the one that is the best so far is measured in another order
                    const Vector p = InList(m, *places, u"m_Points", points, i).Get<Vector>(u"m_Pos");
                    const float x = p.x - at.x, y = p.y - at.y, z = p.z - at.z;
                    return MulAdd(x, x, MulAdd(z, z, y * y));
                };
                for (int32_t i = 1; i < points.count; i++)
                    if (distance(i) < best(nearest))
                        nearest = i;
                const Members point = InList(m, *places, u"m_Points", points, nearest);
                Take<Vector>(m, *action, u"m_StartPos", point, u"m_Pos"), Take<Vector>(m, *action, u"m_StartDir", point, u"m_Dir");
                return action;
            }

            ScriptObject* Attack(const Anybody& d) // by somebody who is no player
            {
                enum How : uint8_t { kBest, kStrike, kThrown, kFired };
                ScriptMachine& m = d.m;
                ScriptObject& person = d.Whom();
                ScriptObject* const weapon = WeaponInHand(m, person);
                if (!weapon)
                    return nullptr;
                ScriptObject& target = Needed(m, d.command, u"m_Target");
                const Vector& from = Field<Vector>(m, Needed(m, d.service, u"m_PosBody"), u"m_Act");
                const Vector at = PlaceOf(m, target), way = UnitTo(from, at), spot = WeakSpotOf(m, d.state, target);
                const uint8_t how = d.Of<uint8_t>(u"m_Type");
                if (how == kStrike)
                    return Strike(m, d.state, person, way, at);
                if (how == kThrown)
                    return &Throw(m, d.state, way, spot, {}, -1.0f);
                if (how != kBest && how != kFired)
                    return nullptr;
                if (Inside(m, KindOf(m, *weapon), u"m_XFire").Get<bool>(u"m_Allowed") && Field<int32_t>(m, *weapon, u"m_Ammo") > 0)
                    return &Shoot(m, d.state, way, spot);
                ScriptObject* const action = Strike(m, d.state, person, way, at);
                if (ScriptObject* const agent = As(m, &target, u"SHGameAI.AIAgentActor"))
                    Field<ScriptObject*>(m, The(m, action), u"m_Target") = As(m, d.Wrapped(*agent), u"Engine.Actor");
                return action;
            }

            ScriptObject* Given(const Anybody& d) // SHAICommandPawnAction: an action that is there already
            {
                ScriptMachine& m = d.m;
                ScriptObject* const action = d.Of<ScriptObject*>(u"m_PawnAction");
                ScriptObject* const enemy = d.Enemy();
                const auto wrapped = [&] { return As(m, d.Wrapped(*enemy), u"Engine.Actor"); };
                if (ScriptObject* const attack = As(m, action, u"SHGame.PawnActionAttack"))
                {
                    if (Field<ScriptObject*>(m, *attack, u"m_Target"))
                        return action;
                    const Vector aim = Persons::AimOf(m, d.state, *attack);
                    if (aim.x == 0.0f && aim.y == 0.0f && aim.z == 0.0f && enemy)
                        Field<ScriptObject*>(m, *attack, u"m_Target") = wrapped();
                }
                else if (ScriptObject* const socket = As(m, action, u"SHGame.PawnActionSocketData"))
                {
                    if (enemy)
                        Field<ScriptObject*>(m, *socket, u"m_Target") = wrapped();
                }
                else if (ScriptObject* const turn = As(m, action, u"SHGame.PawnActionTurn"); turn && enemy)
                {
                    const Vector at = PlaceOf(m, *enemy), &from = d.Position();
                    const Vector v{ at.x - from.x, at.y - from.y, at.z - from.z };
                    const float square = MulAdd(v.x, v.x, v.y * v.y);
                    Vector way = UnitVector({ v.x, v.y, 0.0f }, square);
                    way.z = square == 1.0f && v.z == 0.0f ? v.z : 0.0f;
                    Field<Vector>(m, *turn, u"m_DesiredDirection") = way;
                }
                return action;
            }

            ScriptObject* BeHurt(const Anybody& d)
            {
                enum Change : uint8_t { kLight = 1, kStays = 2, kLess = 3, kDies = 4 };
                enum : uint8_t { kHeavy = 3, kMiddle = 2 };
                ScriptMachine& m = d.m;
                ScriptObject& action = d.Own(u"SHGame.PawnActionDamage");
                const Members info = Inside(m, action, u"m_PawnDamageInfo");
                CopyValues(info.Type(), info.Data(), Inside(m, Needed(m, d.command, u"m_DamageInfo"), u"m_PawnDamageInfo").Data());
                const auto reacts = [&](uint8_t how) { info.Get<ScriptObject*>(u"m_DamageType") = nullptr, info.Get<int32_t>(u"m_Reaction") = how; };
                switch (d.Of<uint8_t>(u"m_DamageModification"))
                {
                case kLight: reacts(kHeavy); break;
                case kStays: reacts(kHeavy), Field<bool>(m, action, u"bPermanentKnockDown") = true; break;
                case kLess:
                    if (info.Get<int32_t>(u"m_Reaction") == kHeavy)
                        reacts(kMiddle);
                    break;
                case kDies: Field<bool>(m, action, u"bKill") = true; break;
                default: break;
                }
                return &action;
            }

            ScriptObject* Blend(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                ScriptObject& action = Make(m, d.state, u"SHGame.PawnActionStartProgress");
                constexpr std::pair<const char16_t*, const char16_t*> kNames[] = { { u"ProgressAnim0", u"m_Pose0" }, { u"ProgressAnim1", u"m_Pose1" }, { u"ProgressIdle0", u"m_IdleProgress0" }, { u"ProgressIdle1", u"m_IdleProgress1" }, { u"AttachmentBone", u"m_AttachmentBone" } };
                for (const auto& [to, from] : kNames)
                    Take<ScriptName>(m, action, to, d.command, from);
                d.Others(action);
                Take<uint8_t>(m, action, u"AnimProgressType", d.command, u"m_ProgressType"), Take<uint8_t>(m, action, u"AttachmentType", d.command, u"m_AttachmentType");
                return &action;
            }

            ScriptObject* Scripted(const Anybody& d) // SHAICommandScriptedInput
            {
                ScriptMachine& m = d.m;
                ScriptObject& person = d.Whom();
                ScriptObject& action = ToDo(m, d.state, u"SHGame.PawnActionActionPointUse", MakeOffer(m, d.state, kUsePoint, person, person));
                const Members how = Inside(m, d.command, u"m_AnimationInfo");
                for (const char16_t* const name : { u"InstantTeleportOnEntryPosition", u"DisableActorCollision", u"DisableWorldCollision" })
                    Field<bool>(m, action, name) = true;
                Take<float>(m, action, u"AnimationBlendTime", how, u"m_AnimationBlendTime"), Take<float>(m, action, u"AnimationEndDelta", how, u"m_AnimationEndDelta"), Take<float>(m, action, u"AnimationIdleBlendTime", how, u"m_AnimationIdleBlendTime");
                Take<ScriptName>(m, action, u"AnimName", how, u"m_Animation"), Take<ScriptName>(m, action, u"CustomIdle", how, u"m_AnimationIdle");
                const ScriptArray& sets = d.Of<ScriptArray>(u"m_AnimSets");
                Empty(m, action, u"m_AnimSets");
                for (int32_t i = 0; i < sets.count; i++)
                    if (At(sets, i))
                        Append(m, action, u"m_AnimSets", At(sets, i));
                StandAsNow(m, action, person, true);
                d.Others(action);
                Take<bool>(m, action, u"bDoNotFinish", d.command, u"m_DoNotFinish");
                return &action;
            }

            ScriptObject* Inform(const Anybody& d) // a step of the level's events hears of what is done
            {
                constexpr uint8_t kFinished = 2;
                ScriptMachine& m = d.m;
                ScriptObject* const step = As(m, d.Wrapped(Needed(m, d.command, u"m_Target")), u"SHGameAI.ScriptControl_ScriptedInputBase");
                if (!step)
                    return d.Success();
                const std::u16string action = Folded(m.World().Names().Text(d.Of<ScriptName>(u"m_ActionName")));
                const ScriptName status = d.Of<ScriptName>(u"m_ActionStatus");
                // Function 444, 82CDE560. It is told whether the status is "Start", but makes nothing of it.
                const ScriptArray& links = Links(m, *step, u"OutputLinks");
                for (int32_t i = 0; i < links.count; i++)
                    if (const Members link = InList(m, *step, u"OutputLinks", links, i); Folded(link.Get<std::u16string>(u"LinkDesc")) == action && !link.Get<bool>(u"bDisabled"))
                        link.Get<bool>(u"bHasImpulse") = true;
                if (status == m.NameFrom(u"FinishContest"))
                    Field<uint8_t>(m, *step, u"m_Status") = kFinished;
                return d.Success();
            }

            ScriptObject* Gesture(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                ScriptObject& action = d.Own(u"SHGame.PawnActionGesture");
                Take<ScriptName>(m, action, u"m_Animation", d.command, u"m_AnimName"), Take<ScriptName>(m, action, u"m_ID", d.command, u"m_ID"), Take<bool>(m, action, u"m_IsGeneric", d.command, u"m_Generic");
                if (ScriptObject* const set = d.Of<ScriptObject*>(u"m_AnimSet"))
                    Append(m, action, u"m_AnimSets", set);
                Take<bool>(m, action, u"bFullBodyAnim", d.command, u"m_FullBodyAnimation"), Take<bool>(m, action, u"bDoNotFinish", d.command, u"m_DoNotFinishRequired");
                return &action;
            }

            ScriptObject* Progress(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                ScriptObject& action = Make(m, d.state, u"SHGame.PawnActionSetProgress");
                Take<float>(m, action, u"m_Progress", d.command, u"m_Progress"), Take<int32_t>(m, action, u"m_Phase", d.command, u"m_Phase");
                d.Others(action);
                ScriptObject* const agent = m.Use(d.Of<ScriptObject*>(u"m_Instigator"));
                if (ScriptObject* const contest = agent ? As(m, d.Wrapped(*agent), u"SHGameAI.ScriptControl_ScriptedInputContest") : nullptr)
                {
                    const std::u16string name = u"Progress";
                    for (float* const value : Floats(m, *contest, &name))
                        *value = d.Of<float>(u"m_Progress");
                }
                return &action;
            }

            // ---- Commands with a name ----

            ScriptObject* Reload(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                ScriptObject& person = d.Whom();
                ScriptObject* const weapon = WeaponInHand(m, person);
                ScriptObject* const spec = weapon ? m.Use(Field<ScriptObject*>(m, *weapon, u"m_WeaponSpec")) : nullptr;
                if (!spec)
                    return nullptr;
                const Members fires = Inside(m, *spec, u"m_30Fire"), holds = fires.Inside(u"m_XAmmo");
                ScriptObject& bag = Needed(m, person, u"m_InventoryManager");
                const ScriptArray& slots = Field<ScriptArray>(m, bag, u"m_Slots");
                int32_t there = 0;
                for (int32_t i = 0; i < slots.count; i++)
                    if (const Members slot = InList(m, bag, u"m_Slots", slots, i); ScriptObject* const ammo = As(m, slot.Get<ScriptObject*>(u"m_Item"), u"SHGame.SHInventory_Ammo"))
                        if (Field<uint8_t>(m, Needed(m, *ammo, u"m_AmmoDef"), u"m_GunType") == fires.Get<uint8_t>(u"m_GunType"))
                            there += slot.Get<int32_t>(u"m_Amount");
                ScriptObject& action = Make(m, d.state, u"SHGame.PawnActionReload");
                Field<int32_t>(m, action, u"m_AmmoAmout") = std::min(there, holds.Get<int32_t>(u"m_ClipAmmo") - Field<int32_t>(m, *weapon, u"m_Ammo"));
                Take<bool>(m, action, u"m_AllAtOnce", holds, u"m_ReloadAtOnce"), Field<int32_t>(m, action, u"m_AttachIndex") = 0;
                return &action;
            }

            ScriptObject* LeavePoint(const Anybody& d) // LeaveCurrentAP
            {
                constexpr float kReach = 100.0f;
                ScriptMachine& m = d.m;
                ScriptObject& person = d.Whom();
                ScriptObject* const agent = As(m, Field<ScriptObject*>(m, d.mind.State(), u"m_ActionPoint"), u"SHGameAI.AIAgentActor");
                ScriptObject* const point = agent ? As(m, d.Wrapped(*agent), u"SHGame.ActionPoint2") : nullptr;
                const int32_t active = point ? Field<int32_t>(m, *point, u"m_ActiveCompIndex") : -1;
                ScriptObject* const part = active == -1 ? nullptr : As(m, At(Field<ScriptArray>(m, *point, u"m_CompList"), active), u"SHGame.ActionPoint2Component_CustomAction");
                const auto user = part ? For(m, *part, u"m_AllowedUsers", KindOfPerson(m, person)) : std::nullopt; // 82B255D8
                if (!user || IsNone(user->Get<ScriptName>(u"m_AnimAction")))
                    return d.Failure();
                ScriptObject& place = Make(m, d.state, u"SHGame.SHInteractionExecDesc");
                Take<Vector>(m, place, u"m_Origin", person, u"Location"), Field<float>(m, place, u"m_Distance") = kReach;
                ScriptObject& action = ToDo(m, d.state, u"SHGame.PawnActionActionPointUse", MakeOffer(m, d.state, kLeavePoint, person, *point, 2, 0, &place));
                Take<ScriptName>(m, action, u"AnimName", *user, u"m_AnimLeave"), Field<ScriptName>(m, action, u"CustomIdle") = {};
                Field<bool>(m, action, u"bDoNotFinish") = false, Field<bool>(m, action, u"InstantTeleportOnEntryPosition") = false;
                const Members tweaks = Inside(m, *point, u"m_Tweaks");
                Take<bool>(m, action, u"SnapToTerrain", tweaks, u"m_Snap"), Take<float>(m, action, u"ApproachSpeed", tweaks, u"m_ApproachSpeed");
                AsPointSays(m, action, *user);
                StandAsNow(m, action, person, true);
                return &action;
            }

            // 82B9D9A8: what friends are told about a fight, by who the enemies are
            int32_t KindOfFight(ScriptMachine& m, ScriptObject& presence, const std::vector<ScriptObject*>& enemies)
            {
                enum : size_t { kAll = 0, kKinds = 12, kFirstOfThree = 9 };
                int32_t count[kKinds]{}, most = 0;
                const ScriptArray& kinds = Field<ScriptArray>(m, presence, u"m_PawnTypeIndex");
                for (size_t i = enemies.size(); i-- > 0;)
                {
                    const int32_t type = KindOfPerson(m, *enemies[i]), kind = type < kinds.count ? reinterpret_cast<const int32_t*>(kinds.data)[type] : -1;
                    if (kind < 0 || kind >= int32_t(kKinds))
                        throw ScriptError("an enemy of a kind that friends cannot be told");
                    count[kAll]++;
                    most = std::max(most, ++count[kind]);
                }
                for (size_t i = kFirstOfThree; i < kKinds; i++) // these are always said
                    if (count[i] > 0)
                        return int32_t(i);
                if (most != count[kAll])
                    return 0;
                count[2] = count[1] - 1, count[5] = count[4] - 1, count[8] = count[7] - 1; // more than one of a kind
                for (size_t i = kFirstOfThree - 1; i > 0; i--)
                    if (count[i] > 0)
                        return int32_t(i);
                return 0;
            }

            ScriptObject* Fight(const Anybody& d, bool begins)
            {
                constexpr uint32_t kInCombat = 28;
                ScriptMachine& m = d.m;
                ScriptObject* const body = Field<ScriptObject*>(m, d.bridge, u"m_Pawn");
                if (body)
                    SetPawnState(m, *body, kInCombat, begins, nullptr); // functions 1300 and 1304
                ScriptObject* const presence = d.state.presence;
                if (!presence || (begins && !body) || (!begins && !Field<bool>(m, *presence, u"m_InCombat")))
                    return d.Success();
                if (begins)
                {
                    std::vector<ScriptObject*> enemies;
                    ScriptObject& memory = d.mind.Memory();
                    const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_MyEnemies");
                    for (int32_t i = 0; i < all.count; i++)
                        if (ScriptObject* const one = Person(m, d.Wrapped(The(m, At(all, i)))))
                            enemies.push_back(one);
                    Field<int32_t>(m, *presence, u"m_CombatVal") = KindOfFight(m, *presence, enemies);
                }
                Field<bool>(m, *presence, u"m_InCombat") = begins;
                TellFriends(m, d.state, *presence);
                return d.Success();
            }

            ScriptObject* Named(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                const ScriptName id = d.Of<ScriptName>(u"m_AnimID");
                const auto is = [&](const char16_t* name) { return id == m.NameFrom(name); };
                constexpr std::pair<const char16_t*, const char16_t*> kOwn[] = { { u"Drop", u"SHGame.PawnActionDrop" }, { u"StunStart", u"SHGame.PawnActionStartStun" }, { u"BlockStop", u"SHGame.PawnActionBlockStop" }, { u"StunStop", u"SHGame.PawnActionStopStun" }, { u"Unequip", u"SHGame.PawnActionUnequip" } },
                    kNobodys[] = { { u"ScriptedInputStop", u"SHGame.PawnActionStopActionPointUse" }, { u"ExternalControlStart", u"SHGame.PawnActionExternalControlStart" }, { u"ExternalControlStop", u"SHGame.PawnActionExternalControlStop" } },
                    kStyles[] = { { u"CombatStart", u"SHGame.LocomotionStyleCombat" }, { u"CombatStop", u"SHGame.LocomotionStyleNormal" }, { u"StrafeStart", u"SHGame.LocomotionStyleStrafe" }, { u"StrafeStop", u"SHGame.LocomotionStyleCombat" } };
                for (const auto& [name, cls] : kOwn)
                    if (is(name))
                        return &d.Own(cls);
                for (const auto& [name, cls] : kNobodys)
                    if (is(name))
                        return &Make(m, d.state, cls);
                for (const auto& [name, style] : kStyles)
                    if (is(name))
                        return &ChangeStyle(m, d.state, style);
                if (const bool wins = is(u"CloseCombatEndWinner"); wins || is(u"CloseCombatEndLooser"))
                {
                    ScriptObject& action = d.Own(u"SHGame.PawnActionStopCloseCombat");
                    Field<uint8_t>(m, action, u"Status") = wins ? 1 : 2;
                    return &action;
                }
                constexpr const char16_t* kLamp[] = { u"FlashlightXOn", u"FlashlightXOff", u"ToggleFlashLight" };
                for (size_t i = 0; i < std::size(kLamp); i++)
                    if (is(kLamp[i]))
                    {
                        ScriptObject& action = d.Own(u"SHGame.PawnActionSwitchFlashLight");
                        Field<uint8_t>(m, action, u"SwitchType") = uint8_t(i);
                        return &action;
                    }
                if (is(u"Reload"))
                    return Reload(d);
                if (is(u"LeaveCurrentAP"))
                    return LeavePoint(d);
                if (is(u"BeingTakenOut"))
                {
                    ScriptObject* const asked = As(m, KeptInMind(m, d.state, d.mind.Memory(), m.NameFrom(u"AI_MemTag_TakeMeOutOfHidespot")), u"SHGameAI.SHAIGlobalRequest");
                    if (!asked)
                        return nullptr;
                    ScriptObject& action = Make(m, d.state, u"SHGame.PawnActionHidespotTakenOut");
                    Take<ScriptName>(m, action, u"m_AnimName", *asked, u"m_TheChosensAnswer");
                    Field<ScriptObject*>(m, action, u"m_Enemy") = Person(m, d.Wrapped(Needed(m, *asked, u"m_TheChosenOne")));
                    return &action;
                }
                if (const bool begins = is(u"CombatStarted"); begins || is(u"CombatEnded"))
                    return Fight(d, begins);
                return nullptr;
            }
        }

        namespace
        {
            // Somebody whom a mind calls into the level: 82CE3C28
            void BringToLife(const Anybody& d, ScriptObject& person, const Vector& at)
            {
                ScriptMachine& m = d.m;
                CountInFrame(m, d.state, person);
                ScriptObject* const controller = MakeActor(m, d.state, Persons::ClassObject(m, m.Program().Find(u"SHGame.SHAIController")), nullptr, {}, at, ToRotator(Field<Vector>(m, Needed(m, d.service, u"m_DirBody"), u"m_Act")), nullptr, false, nullptr);
                if (!controller)
                    return;
                m.Tell(*controller, u"SetTeam", int32_t(TeamOf(m, The(m, As(m, Field<ScriptObject*>(m, d.bridge, u"m_Controller"), u"Engine.Controller")))));
                m.Tell(*controller, u"Possess", &person, false);
                m.Tell(Needed(m, Needed(m, person, u"WorldInfo"), u"Game"), u"AddDefaultInventory", &person);
                ScriptObject& memory = d.mind.Memory();
                if (d.Of<bool>(u"m_SetEnemyRequired")) // the caller's enemies are theirs, too
                    for (int32_t i = 0; i < Field<ScriptArray>(m, memory, u"m_MyEnemies").count; i++)
                    {
                        const auto enemy = [&]() -> ScriptObject& { return The(m, At(Field<ScriptArray>(m, memory, u"m_MyEnemies"), i)); };
                        PassOrder(m, *controller, EnemyRequest(m, d.state, &enemy()));
                        m.Event(*controller, u"SeePlayer", As(m, Field<ScriptObject*>(m, enemy(), u"m_WrappedObject"), u"Engine.Pawn"));
                    }
                if (d.Of<bool>(u"m_LinkHealthRequired"))
                    if (ScriptObject* const shadow = As(m, &person, u"SHGame.SHPawnShadowBase"))
                        Field<ScriptObject*>(m, *shadow, u"m_PawnHeart") = Field<ScriptObject*>(m, d.bridge, u"m_Pawn");
            }

            ScriptObject* Call(const Anybody& d)
            {
                ScriptMachine& m = d.m;
                ScriptObject& memory = d.mind.Memory();
                Vector at = Field<Vector>(m, Needed(m, d.service, u"m_PosBody"), u"m_Act");
                // The original always asks for this name, whatever the command's m_SpawnPointsMemoryTag says
                if (ScriptObject* const places = As(m, KeptInMind(m, d.state, memory, m.NameFrom(u"SpawnPoints")), u"SHGameAI.UtilArrayOfAgents"))
                {
                    ScriptArray& all = Field<ScriptArray>(m, *places, u"m_Array");
                    for (int32_t i = 0; i < all.count; i++)
                        if (!IsThere(m, The(m, At(all, i))))
                            RemoveFromArray(ElementOf(m, *places, u"m_Array"), all, i++, 1); // and it does not look at the two that follow: a quirk of the original
                    if (all.count > 0)
                        if (ScriptObject* const place = As(m, At(all, int32_t(float(m.random.Next()) * float(all.count) * 0x1p-15f)), u"SHGameAI.AIAgentActor")) // 82343E20
                            at = PlaceOf(m, *place);
                }
                const ScriptName name = d.Of<ScriptName>(u"m_MemoryTag");
                if (d.Of<bool>(u"m_OnlyTeleportRequired"))
                {
                    ScriptObject* const known = As(m, KeptInMind(m, d.state, memory, name), u"SHGameAI.AIAgentActor");
                    if (!known || !IsThere(m, *known))
                        return d.Failure();
                    ScriptObject& actor = The(m, As(m, Field<ScriptObject*>(m, *known, u"m_WrappedObject"), u"Engine.Actor"));
                    Teleport(m, d.state, actor, at, Field<Rotator>(m, actor, u"Rotation"), true, false, nullptr);
                    return d.Success();
                }
                ScriptObject* const made = MakeActor(m, d.state, d.Of<ScriptObject*>(u"m_ActorClass"), nullptr, {}, at, ToRotator(Field<Vector>(m, Needed(m, d.service, u"m_DirBody"), u"m_Act")), nullptr, true, nullptr);
                if (!made)
                    return d.Failure();
                if (ScriptObject* const person = As(m, made, u"SHGame.SHPawn"))
                    BringToLife(d, *person, at);
                if (!IsNone(name))
                    KeepInMind(m, d.state, memory, name, AgentOf(m, d.state, made)); // 82B12628
                return d.Success();
            }
        }

        ScriptObject* DeedForAnybody(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& command)
        {
            const Anybody d(m, state, service, command);
            if (d.Is(u"SHGameAI.SHAICommandInteract"))
                return Interact(d);
            if (d.Is(u"SHGameAI.SHAICommandBlock"))
            {
                ScriptObject& action = d.Own(u"SHGame.PawnActionBlockStart");
                Field<Vector>(m, action, u"m_Direction") = ToWhere(m, service, Needed(m, command, u"m_Target"));
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandAttack"))
                return Attack(d);
            if (d.Is(u"SHGameAI.SHAICommandSetCamera"))
            {
                ScriptObject& action = Make(m, state, u"SHGame.PawnActionSetCamera");
                Take<ScriptObject*>(m, action, u"m_Mode", command, u"m_Mode");
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandDodge"))
            {
                ScriptObject& action = Make(m, state, u"SHGame.PawnActionDodge");
                Take<int32_t>(m, action, u"DodgeIndex", command, u"m_DodgeIndex");
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandPawnAction"))
                return Given(d);
            if (d.Is(u"SHGameAI.SHAICommandTurnAnimated"))
            {
                const Vector at = PlaceOf(m, Needed(m, command, u"m_Target")), &from = d.Position();
                Vector way{ at.x - from.x, at.y - from.y, 0.0f };
                way.Normalize(kTiny);
                ScriptObject& action = d.Own(u"SHGame.PawnActionTurn");
                Field<Vector>(m, action, u"m_DesiredDirection") = way;
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandDamage"))
                return BeHurt(d);
            if (d.Is(u"SHGameAI.SHAICommandBlendStart"))
                return Blend(d);
            if (d.Is(u"SHGameAI.SHAICommandScriptedInput"))
                return Scripted(d);
            if (d.Is(u"SHGameAI.SHAICommandInformAboutActionStatus"))
                return Inform(d);
            if (d.Is(u"SHGameAI.SHAICommandVibrate"))
            {
                if (ScriptObject* const player = As(m, Field<ScriptObject*>(m, d.bridge, u"m_Controller"), u"Engine.PlayerController"))
                {
                    ScriptObject* const wave = d.Of<ScriptObject*>(u"m_WaveForm");
                    m.Tell(*player, u"ClientStopForceFeedbackWaveform", wave);
                    m.Tell(*player, u"ClientPlayForceFeedbackWaveform", wave, static_cast<ScriptObject*>(nullptr));
                }
                return d.Success();
            }
            if (d.Is(u"SHGameAI.SHAICommandSpawnActor"))
                return Call(d);
            if (d.Is(u"SHGameAI.SHAICommandShaderValue"))
            {
                if (d.Of<ScriptName>(u"m_ID") != m.NameFrom(u"ShadeCloseToMe"))
                    return d.Success();
                ScriptObject& action = Make(m, state, u"SHGame.PawnActionSpecialEffect");
                Field<ScriptName>(m, action, u"m_ID") = m.NameFrom(u"ShadeClose");
                Take<float>(m, action, u"m_FloatValue1", command, u"m_FloatValue1"), Take<bool>(m, action, u"m_BoolValue1", command, u"m_BoolValue1");
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandGesture"))
                return Gesture(d);
            if (d.Is(u"SHGameAI.SHAICommandSpeech"))
            {
                ScriptObject& action = d.Own(u"SHGame.PawnActionSpeech");
                Take<ScriptName>(m, action, u"m_ID", command, u"m_ID"), Take<bool>(m, action, u"m_IsGeneric", command, u"m_Generic");
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandProgress"))
                return Progress(d);
            if (d.Is(u"SHGameAI.SHAICommandCloseCombatStart"))
            {
                ScriptObject& action = d.Own(u"SHGame.PawnActionStartCloseCombat");
                Field<ScriptObject*>(m, action, u"m_Enemy") = Person(m, d.Wrapped(Needed(m, command, u"m_Enemy")));
                Take<bool>(m, action, u"m_AmIAnAttacker", command, u"m_Attacker"), Take<int32_t>(m, action, u"m_Phase", command, u"m_Phase");
                return &action;
            }
            if (d.Is(u"SHGameAI.SHAICommandTriggerKismetEvent")) // 82CDF8C0
            {
                ScriptObject* const body = Field<ScriptObject*>(m, d.bridge, u"m_Pawn");
                const std::vector<ScriptObject*> events = AllInside(m, state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0], u"SHGameAI.SeqEvent_AIEvent");
                for (size_t i = events.size(); i-- > 0;)
                    if (Field<uint8_t>(m, *events[i], u"m_EventType") == d.Of<uint8_t>(u"m_EventType"))
                        RaiseEvent(m, state, *events[i], body, body, 0);
                return d.Success();
            }
            return d.Is(u"SHGameAI.SHAICommandBodyAnim") ? Named(d) : nullptr;
        }
    }
}
