// What a mind does while something lasts (behaviours.h): moving, aiming, commands that it keeps, being hurt, doors, shades. With a made-up mind and no
// game data. The comparison with the original is native/parity/mind_parity.inl.

#include "ai_commands.h"
#include "mind_world.h"
#include "minds.h"
#include "player_turn.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    bool Near(const Vector& a, const Vector& b, float most = 1e-2f) { return std::abs(a.x - b.x) < most && std::abs(a.y - b.y) < most && std::abs(a.z - b.z) < most; }

    struct Test : BehavingWorld
    {
        ScriptObject& InTheAir() { return Make(u"SHGameAI.AIAgentPseudoActor"); }
        const Vector& Place(ScriptObject& behaviour, const char16_t* target = u"m_TargetAim") { return Way(*In(behaviour, target), u"m_PseudoPosition"); }

        void Moving()
        {
            ScriptObject& moves = Behaviour(u"PlayerMove");
            Way(*input, u"m_InputMoveGlobal") = { 0.6f, 0.8f, 0 }, Real(moves, u"m_MaximalSpeedCoefficient") = 0.5f, Real(moves, u"m_DelayToMaximalSpeed") = 2;
            Begin(moves), GoOn(moves);
            ScriptObject* one = OneGiven();
            const bool slow = IsA(one, u"SHGameAI.SHAICommandPlayerMove") && Near(Way(*one, u"m_Acceleration"), { 0.3f, 0.4f, 0 }) && Real(*one, u"m_MaximalRelativeSpeed") == 5;
            Time(13), GoOn(moves), one = OneGiven();
            const bool fast = one && Near(Way(*one, u"m_Acceleration"), { 0.6f, 0.8f, 0 });
            Way(*input, u"m_InputMoveGlobal") = { 0.3f, 0, 0 }, GoOn(moves), one = OneGiven();
            const bool walks = one && Near(Way(*one, u"m_Acceleration"), { 0.3f, 0, 0 }) && Real(moves, u"m_MaximalInputSpeedUsedSinceThisTime") == 13;
            Way(*input, u"m_InputMoveGlobal") = {}, GoOn(moves);
            Expect(slow && fast && walks && Given().empty(), "walking, and running only after a while");

            ScriptObject &free = Behaviour(u"PlayerFreeMove"), &reverts = *In(*body, u"m_CameraReverting");
            In(free, u"m_TargetAim") = &InTheAir(), In(free, u"m_TargetTurn") = &InTheAir(), Real(free, u"m_MaximalSpeedCoefficient") = 2;
            Way(*input, u"m_CameraRotation") = { 0, 1, 0 }, Way(*input, u"m_InputRotation") = { 0, 0, 1 };
            const auto parts = [&] {
                GoOn(free);
                ScriptObject* const all = OneGiven();
                std::vector<const ObjectType*> kinds;
                if (all && Byte(*all, u"m_ParallelType") == 1)
                    for (ScriptObject* part : PartsOf(*all))
                        kinds.push_back(part->type);
                return kinds;
            };
            const auto kind = [&](const char16_t* name) { return Default(name).type; };
            const ObjectType *const aim = kind(u"SHGameAI.SHAICommandAimAt"), *const turn = kind(u"SHGameAI.SHAICommandTurnAt"), *const move = kind(u"SHGameAI.SHAICommandPlayerMove");
            using Kinds = std::vector<const ObjectType*>;
            Begin(free);
            const bool stands = parts() == Kinds{ aim, turn } && Near(Place(free), { 0, 1000, 0 }) && Near(Place(free, u"m_TargetTurn"), { 1000, 0, 0 });
            Way(*input, u"m_InputMoveGlobal") = { 1, 0, 0 };
            const bool goes = parts() == Kinds{ turn, aim, move } && Near(Place(free, u"m_TargetTurn"), { 0, 1000, 0 });
            Yes(reverts, u"m_Act") = true, parts();
            const bool back = Near(Place(free), { 0, 0, 1000 });
            Yes(*input, u"m_CameraStatic") = true, parts();
            Expect(stands && goes && back && Near(Place(free), { 1000, 0, 0 }), "moving with the camera behind");
            GoOn(free), Given();

            // As one of the player's reactions, the one who looks back turns round
            ScriptObject &buttons = Behaviour(u"PlayerCustomizable"), &reaction = Make(u"SHGameAI.PlayerComplexReactionFreeMove");
            In(reaction, u"m_TargetAim") = &InTheAir(), In(reaction, u"m_TargetTurn") = &InTheAir(), Put(buttons, u"m_AllowedComplexReaction", { &reaction }), Yes(*input, u"m_CameraStatic") = false;
            Begin(buttons), GoOn(buttons);
            Expect(Real(reaction, u"m_MaximalInputSpeedUsedSinceThisTime") == 13 && Given().size() == 1 && Near(Place(reaction), { -1000, 0, 0 }, 1), "looking back");
        }

        void Aiming()
        {
            ScriptObject &aims = Behaviour(u"PlayerAim"), &there = *(In(aims, u"m_TargetAim") = &InTheAir());
            Way(*input, u"m_CameraRotation") = { 0, 1, 0 }, Way(*input, u"m_InputRotation") = { 0, 0, -2 }, Way(*input, u"m_LastMoveGlobal") = { 0, -3, 0 };
            Begin(aims);
            const auto aim = [&](uint8_t type, uint8_t to, const char16_t* command) {
                Byte(aims, u"m_AimType") = type, Byte(aims, u"m_ApplyTo") = to, GoOn(aims);
                ScriptObject* const one = OneGiven();
                return command ? IsA(one, command) && In(*one, u"m_Target") == &there && Real(*one, u"m_MaximalDuration") == 0.01f : !one;
            };
            const auto at = [&](const Vector& v) { return Near(Way(there, u"m_PseudoPosition"), v, 0.5f); };
            const bool ahead = aim(0, 0, u"SHGameAI.SHAICommandLookAt") && at({ 1000, 0, 0 }), camera = aim(1, 1, u"SHGameAI.SHAICommandAimAt") && at({ 0, 1000, 0 });
            Real(aims, u"m_ZAngleOffsetAim") = 90;
            const bool higher = aim(1, 1, u"SHGameAI.SHAICommandAimAt") && at({ 0, 0, 1000 }), stick = aim(2, 2, u"SHGameAI.SHAICommandTurnAt") && at({ 0, 0, -1000 });
            const bool moved = aim(3, 0, u"SHGameAI.SHAICommandLookAt") && at({ 0, -1000, 0 }), behind = aim(4, 3, nullptr) && at({ -1000, 0, 0 });
            Yes(aims, u"m_HoldLastDirectionRequested") = true, Real(aims, u"m_DeadZone") = 2.5f, aim(2, 0, nullptr);
            const bool held = at({ -1000, 0, 0 });
            aim(3, 0, nullptr);
            Expect(ahead && camera && higher && stick && moved && behind && held && at({ 0, -1000, 0 }), "aiming ahead, with the camera or the stick, and backwards");

            ScriptObject &from = Behaviour(u"PlayerAimExtended"), &target = *(In(from, u"m_TargetAim") = &InTheAir());
            Way(*In(*body, u"m_DirBody"), u"m_Act") = { 0, 1, 0 }, Byte(from, u"m_ApplyTo") = 2, Real(from, u"m_DeadZone") = 0.1f;
            Begin(from);
            const bool nothing = Near(Way(from, u"m_ReferenceDirection"), { 0, 1, 0 }) && Near(Way(from, u"m_LastInputDirection"), { 1, 0, 0 });
            Way(*input, u"m_InputMoveLocal") = { 0, 1, 0 }, GoOn(from);
            ScriptObject* const one = OneGiven();
            const auto now_at = [&](const Vector& v) { return Near(Way(target, u"m_PseudoPosition"), v, 0.5f); };
            const bool right = IsA(one, u"SHGameAI.SHAICommandTurnAt") && now_at({ -1000, 0, 0 });
            // It counts from somewhere else, and still aims at the same place
            Byte(from, u"m_ReferenceType") = 2, Yes(from, u"m_ResetZ") = true, Way(*input, u"m_LastMoveGlobal") = { 1, 0, 5 }, Way(*input, u"m_InputMoveLocal") = {}, GoOn(from);
            Expect(nothing && right && now_at({ -1000, 0, 0 }) && Near(Way(from, u"m_ReferenceDirection"), { 1, 0, 0 }), "aiming from a direction");
            Yes(from, u"m_ResetReferenceOnInputCloseToInitialPosition") = true, Real(from, u"m_InputCloseValue") = 2, Real(from, u"m_InputCloseToInitialPositionMinimalTime") = 0.15f;
            Way(*input, u"m_InputMoveLocal") = { 1, 0, 0 }, Way(*input, u"m_LastMoveGlobal") = { 0, 1, 0 }, GoOn(from);
            const bool not_yet = Near(Way(from, u"m_ReferenceDirection"), { 1, 0, 0 });
            GoOn(from);
            const bool again = Near(Way(from, u"m_ReferenceDirection"), { 0, 1, 0 });
            Real(from, u"m_InputCloseValue") = 0.5f, GoOn(from);
            Expect(not_yet && again && Real(from, u"m_InputCloseToInitialPositionTimer") == 0, "it begins anew after a while");
            Byte(from, u"m_ReferenceType") = 0, Way(*input, u"m_InputRotation") = { 1, 0, 0 }, Way(from, u"m_LastInputDirection") = { 0, 1, 0 }, Begin(from);
            Expect(Near(Way(from, u"m_LastInputDirection"), { 1, 0, 0 }) && Near(Way(from, u"m_ReferenceDirection"), { 0, 1, 0 }), "it begins while the stick is held");
            Byte(from, u"m_InputType") = 2;
            const bool input_kind = Refused([&] { GoOn(from); }, "another kind of input");
            Byte(from, u"m_InputType") = 0, Byte(from, u"m_ReferenceType") = 3, Way(*input, u"m_InputMoveLocal") = {};
            Expect(input_kind && Refused([&] { GoOn(from); }, "another kind of direction"), "other kinds");
            Given();

            ScriptObject &looks = Behaviour(u"PlayerLookAtInterestingPoints"), &around = Make(u"SHGameAI.UtilArrayOfAgents"), &thing = Agent(info, u"SHGameAI.AIAgentActor");
            Begin(looks), GoOn(looks);
            const bool none = Given().empty();
            KeepInMind(machine, state, *memory, Name(u"AI_InterestingEntities"), &around), GoOn(looks);
            const bool empty = Given().empty();
            Put(around, u"m_Array", { &thing }), GoOn(looks);
            ScriptObject* const look = OneGiven();
            Expect(none && empty && IsA(look, u"SHGameAI.SHAICommandLookAt") && In(*look, u"m_Target") == &thing, "looking at what is interesting");
        }

        void Commands()
        {
            const auto simple = [&](uint8_t type, const char16_t* kind) {
                ScriptObject& does = Behaviour(u"ExecuteSimpleCommand");
                Byte(does, u"m_ActionType") = type, Of<ScriptName>(does, u"m_ActionIdentifier") = Name(u"Wave"), Begin(does);
                ScriptObject* const one = OneGiven();
                const bool goes = GoOn(does) == kGoesOn && IsA(one, kind) && Of<ScriptName>(*one, u"m_AnimID") == Name(u"Wave");
                Byte(*one, u"m_Status") = 3;
                return goes && GoOn(does) == kEnds;
            };
            Expect(simple(0, u"SHGameAI.SHAICommandHandAnim") && simple(1, u"SHGameAI.SHAICommandBodyAnim") && simple(3, u"SHGameAI.SHAICommandSpecialAnim"), "one command");

            ScriptObject &follows = Behaviour(u"ExecuteCommandFromMemory"), &first = Make(u"SHGameAI.SHAICommandWait"), &second = Make(u"SHGameAI.SHAICommandWait");
            const auto keep = [&](const char16_t* name, ScriptObject* what) { KeepInMind(machine, state, *memory, Name(name), what); };
            Byte(first, u"m_Status") = Byte(second, u"m_Status") = 1, Of<ScriptName>(follows, u"m_MemoryTag") = Name(u"Kept"), keep(u"Kept", &first), Begin(follows), GoOn(follows);
            const bool begins = OneGiven() == &first && GoOn(follows) == kGoesOn && Given().empty();
            keep(u"Kept", &second), GoOn(follows);
            const bool other = OneGiven() == &second;
            Byte(second, u"m_Status") = 3;
            Expect(begins && other && GoOn(follows) == kEnds, "the command that the mind keeps");

            ScriptObject& script = Behaviour(u"ScriptDriven");
            Of<ScriptName>(script, u"m_MemoryDataIndex") = Name(u"Script"), Byte(second, u"m_Status") = 1, keep(u"Script", &first), Begin(script), GoOn(script);
            const bool takes = OneGiven() == &first && !KeptInMind(machine, state, *memory, Name(u"Script"));
            keep(u"Script", &second), GoOn(script);
            const bool both = OneGiven() == &second && Count(script, u"m_ScriptCommands") == 2;
            Byte(first, u"m_Status") = 3;
            const bool one_left = GoOn(script) == kGoesOn && Count(script, u"m_ScriptCommands") == 1;
            Byte(second, u"m_Status") = 4;
            Expect(takes && both && one_left && GoOn(script) == kEnds, "the commands of a script");

            ScriptObject &kept = Behaviour(u"CreateAndTickBehaviourFromMemory"), &deed = Make(u"OurGameAI.AIBehaviourEmpty"), &next = Make(u"OurGameAI.AIBehaviourEmpty");
            Of<ScriptName>(kept, u"m_MemoryTag") = Name(u"Deed"), Byte(deed, u"m_Status") = Byte(next, u"m_Status") = kNew;
            const bool nothing = Begin(kept) == kGone;
            keep(u"Deed", &deed);
            const bool does = Begin(kept) == kGoesOn && In(deed, u"m_BrainWrapper") == mind && GoOn(kept) == kGoesOn && Byte(deed, u"m_Status") == kGoesOn;
            keep(u"Deed", &next);
            const bool stays = GoOn(kept) == kGoesOn && In(kept, u"m_SubBehaviour") == &deed;
            Yes(kept, u"m_WhenMemoryChangesChangeBehaviour") = true;
            const bool changes = GoOn(kept) == kGoesOn && In(kept, u"m_SubBehaviour") == &next && Byte(deed, u"m_Status") == kGone && Byte(next, u"m_Status") == kGoesOn;
            keep(u"Deed", nullptr);
            Expect(nothing && does && stays && changes && GoOn(kept) == kEnds, "the behaviour that the mind keeps");

            ScriptObject &search = Behaviour(u"EntitiesAroundMe"), &like = Make(u"SHGameAI.SHAIServiceRequestInformationEntities"), &position = *In(*body, u"m_Position");
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestInformation"), u"m_ServiceID") = Of<ScriptName>(like, u"m_ServiceID") = Name(u"CollectInfo"), Way(position, u"m_Act") = { 1, 2, 3 }, Begin(search);
            const bool plain = IsA(In(search, u"m_EntitiesRequest"), u"SHGameAI.SHAIServiceRequestInformation");
            In(search, u"m_EntitiesRequestTemplate") = &like, Begin(search);
            ScriptObject& request = *In(search, u"m_EntitiesRequest");
            const bool asks = &request != &like && request.type == like.type && Way(request, u"m_Position") == Vector{ 1, 2, 3 } && Yes(request, u"m_Persistent") && Count(*around, u"m_Requests") == 2;
            Way(position, u"m_Act") = { 4, 5, 6 };
            const bool waits = GoOn(search) == kGoesOn && Way(request, u"m_Position") == Vector{ 4, 5, 6 };
            Byte(request, u"m_Status") = 1;
            Expect(plain && asks && waits && GoOn(search) == kEnds, "who is around");
            ScriptObject& stops = Behaviour(u"StopStaticCamera");
            Begin(stops);
            Expect(GoOn(stops) == kEnds, "the camera is let go");
        }

        ScriptObject *hurt = nullptr;
        Members Harm(int32_t much) // somebody wants to hurt the one with the mind
        {
            ScriptObject &request = Make(u"SHGameAI.SHAIServiceRequestDamage"), &harm = Make(u"SHGameAI.SHAIDamageInfo");
            In(request, u"m_DamageInfo") = &harm, Steps::Append(machine, *input, u"m_OtherRequests", &request);
            const Members how = Inside(machine, harm, u"m_PawnDamageInfo");
            how.Get<int32_t>(u"m_Damage") = much;
            return how;
        }
        struct Outcome
        {
            std::vector<int32_t> damages;
            int change = -1;
            bool operator==(const Outcome&) const = default;
        };
        Outcome Suffer()
        {
            GoOn(*hurt);
            Outcome all;
            for (ScriptObject* one : Given())
                all.damages.push_back(Inside(machine, *In(*one, u"m_DamageInfo"), u"m_PawnDamageInfo").Get<int32_t>(u"m_Damage")), all.change = Byte(*one, u"m_DamageModification");
            Asked();
            return all;
        }

        void Damage()
        {
            hurt = &Behaviour(u"Damage");
            const auto number = [&](const char16_t* name) -> float& { return Real(*hurt, name); };
            const auto by_difficulty = [&](const char16_t* list, float by) { std::fill_n(&Real(*game, list), 3, by); };
            by_difficulty(u"m_ReceivedDamageMultiplierPlayer", 2), by_difficulty(u"m_ReceivedDamageMultiplierAIMelee", 3), by_difficulty(u"m_ReceivedDamageMultiplierAIThrown", 4), by_difficulty(u"m_ReceivedDamageMultiplierAIGunshot", 5);
            const Members finish = Inside(machine, *hurt, u"m_NumberOfFinishAttacksForKill");
            finish.Get<int32_t>(u"m_MinValue") = finish.Get<int32_t>(u"m_MaxValue") = 2;
            number(u"m_GeneralDamageMultiplier") = 1, number(u"m_BackstabDamageMultiplier") = 3, number(u"m_MaxBackstabAngle") = 45;
            using Many = std::vector<int32_t>;
            Begin(*hurt);
            const bool nothing = Suffer() == Outcome{};
            Harm(30);
            Expect(nothing && Suffer() == Outcome{ Many{ 60 }, 3 }, "harm by the difficulty of the game");
            Yes(*hurt, u"m_AllowFallFromReaction") = true, Yes(*hurt, u"m_DisabledAsAnAttacker") = Yes(*now, u"m_CanBeAnAttacker") = true, Harm(30).Get<bool>(u"m_DoNotApplyDifficultyModifiers") = true, Harm(0);
            Expect(Suffer() == Outcome{ Many{ 30, 0 }, 0 } && !Yes(*now, u"m_CanBeAnAttacker"), "or not; and no attacking meanwhile");
            Put(*hurt, u"m_IgnoredDamageTypes", { nullptr, Class(u"SHGame.SHDamageType_NoAnimReaction") });
            Harm(10).Get<ScriptObject*>(u"m_DamageType") = Class(u"SHGame.SHDamageType_NoAnimReaction");
            const bool ignored = Suffer() == Outcome{};
            Harm(10).Get<ScriptObject*>(u"m_DamageType") = Class(u"SHGame.SHDamageType");
            Expect(ignored && Suffer() == Outcome{ Many{ 20 }, 0 }, "some kinds do no harm");
            ScriptObject& enemy = Person(u"SHGame.SHPawn", { -100, 0, 0 });
            Agent(&enemy), Harm(10).Get<ScriptObject*>(u"m_Instigator") = &enemy;
            const bool behind = Suffer() == Outcome{ Many{ 60 }, 0 };
            Way(enemy, u"Location") = { 100, 0, 0 }, Harm(10).Get<ScriptObject*>(u"m_Instigator") = &enemy;
            Expect(behind && Suffer() == Outcome{ Many{ 20 }, 0 }, "from behind it is worse");
            number(u"m_MinimalHealthPercentage") = 50, Harm(30), Harm(30);
            const bool least = Suffer() == Outcome{ Many{ 50, 0 }, 0 };
            number(u"m_MinimalHealthPercentage") = 0, SetPawnState(machine, *murphy, 9, true, nullptr), Harm(30);
            Expect(least && Suffer() == Outcome{ Many{ 0 }, 0 }, "health does not go below a part; some cannot be hurt");
            SetPawnState(machine, *murphy, 9, false, nullptr), Harm(50);
            Expect(Suffer() == Outcome{ Many{ 100 }, 4 }, "death");

            // Falling
            const Members a_while = Inside(machine, *hurt, u"m_CurveTemporary"), for_good = Inside(machine, *hurt, u"m_CurvePermanent");
            const auto falls = [&] { return Harm(10), Suffer().change; };
            Yes(*hurt, u"m_FallEnabledTemporary") = Yes(*hurt, u"m_FallEnabledPermanent") = true;
            const bool no_curve = falls() == 0;
            Points(a_while, { { 0, 100 } });
            const bool short_one = falls() == 1;
            Of<ScriptName>(*hurt, u"m_MemoryTagTemporaryFallDisabled") = Name(u"Stands"), KeepInMind(machine, state, *memory, Name(u"Stands"), info);
            const bool disabled = falls() == 0;
            Points(for_good, { { 0, 100 } });
            const bool long_one = falls() == 2;
            Points(for_good, { { 5, 100 }, { 0, 100 } });
            const bool out_of_order = falls() == 0;
            Points(for_good, { { 5, 100 }, { 5, 100 }, { 9, 0 } });
            const bool twice = falls() == 0;
            Points(for_good, { { 0, 100 }, { 5, 100 }, { 5, 100 }, { 5, 100 } }), for_good.InList(u"m_Points", 2).Get<bool>(u"XIncluded") = false;
            const bool three = falls() == 0;
            KeepInMind(machine, state, *memory, Name(u"Stands"), nullptr), Points(for_good, { { 0, 100 } });
            bool seen[5] = {};
            for (int i = 0; i < 60; i++)
                seen[falls()] = true;
            Expect(no_curve && short_one && disabled && long_one && out_of_order && twice && three && seen[1] && seen[2] && !seen[0] && !seen[3] && !seen[4], "one may fall, for a while or for good");

            // Who lies on the ground
            Yes(*now, u"m_KnockedDown") = true, number(u"m_PowerAttackThreshold") = 0.5f, number(u"m_PowerAttackFinishingWeight") = 5, number(u"m_ActualNumberOfAttacks") = 0;
            const auto warned = [&] { return KeptInMind(machine, state, *memory, Name(u"AI_OneMoreHitToFinish")) == me; };
            const bool before = !warned(), one_more = falls() == 0 && warned(), last = falls() == 4;
            number(u"m_ActualNumberOfAttacks") = 0, Harm(10).Get<uint8_t>(u"m_OriginalAttackType") = 1;
            Expect(before && one_more && last && Suffer().change == 4 && number(u"m_ActualNumberOfAttacks") == 5, "the last blows");

            // Somebody who is no player
            Yes(*now, u"m_KnockedDown") = false, Yes(*hurt, u"m_FallEnabledTemporary") = Yes(*hurt, u"m_FallEnabledPermanent") = false, In(*murphy, u"Controller") = nullptr;
            Harm(1), Harm(1).Get<uint8_t>(u"m_OriginalAttackType") = 1, Harm(1).Get<uint8_t>(u"m_OriginalAttackType") = 2;
            const bool by_kind = Suffer().damages == Many{ 3, 5, 4 };
            In(*info, u"Game") = nullptr, Harm(7);
            Expect(by_kind && Suffer().damages == Many{ 7 }, "others by the kind of attack");
        }

        void Doors()
        {
            ScriptObject &peeks = Behaviour(u"Door"), &door = Make(u"SHGame.Door"), &stops = Part(u"SHGameAI.SHAIStateCinematicMode"), &fast = Part(u"SHGameAI.SHAIStateGameReady");
            In(peeks, u"m_StopPeekingState") = &stops, In(peeks, u"m_FastOpenState") = &fast, Real(peeks, u"m_SpeedModifier") = 1, Real(peeks, u"m_StopPeekingCloseLimit") = 0.5f, Real(peeks, u"m_Progress") = 9;
            const bool begins = Begin(peeks) == kGoesOn && Real(peeks, u"m_Progress") == 0;
            const auto goes = [&] { return GoOn(peeks), OneGiven(); };
            Way(*input, u"m_InputMoveLocal") = { 1, 0, 0 }, Way(*input, u"m_InputMoveGlobal") = { 2, 0, 0 };
            const bool no_door = !goes();
            In(*now, u"m_DoorPeeked") = &Agent(&door, u"SHGameAI.AIAgentDoor");
            ScriptObject* const first = goes();
            const bool ajar = IsA(first, u"SHGameAI.SHAICommandPeekDoor") && std::abs(Real(*first, u"m_Progress") - 0.2f) < 1e-5f && !goes();
            Way(*input, u"m_InputMoveLocal") = Way(*input, u"m_InputMoveGlobal") = {};
            const bool still = !goes();
            Byte(*first, u"m_Status") = 3;
            const auto ends = [&](const char16_t* how, float progress) {
                ScriptObject* const all = goes();
                const std::vector<ScriptObject*> parts = all && IsA(all, u"OurGameAI.AICommandSerial") ? PartsOf(*all) : std::vector<ScriptObject*>{};
                const bool right = parts.size() == 2 && Real(*parts[0], u"m_Progress") == progress && Of<ScriptName>(*parts[1], u"m_AnimID") == Name(how);
                return right && !goes() && Begin(peeks) == kGoesOn;
            };
            Yes(*now, u"m_CinematicMode") = true;
            const bool closes = ends(u"ClosePeekedDoor", 0);
            Real(peeks, u"m_Progress") = 0.6f;
            const bool opens = ends(u"OpenPeekedDoor", 1);
            Yes(*now, u"m_CinematicMode") = false, Yes(*now, u"m_GameReady") = true;
            const bool at_once = ends(u"OpenPeekedDoor", 1);
            Yes(*now, u"m_GameReady") = false, Way(*input, u"m_InputMoveLocal") = { 1, 0, 0 }, Way(*input, u"m_InputMoveGlobal") = { -1, 0, 0 };
            const bool back = ends(u"ClosePeekedDoor", 0);
            Way(*input, u"m_InputMoveGlobal") = { 20, 0, 0 };
            Expect(begins && no_door && ajar && still && closes && opens && at_once && back && ends(u"OpenPeekedDoor", 1), "looking through a door, which opens or closes");
        }

        void Shade()
        {
            ScriptObject &near_it = Behaviour(u"ShadeClose"), &enemy = Person(u"SHGame.SHPawn", { 300, 0, 0 }), &his = Agent(&enemy), &sets = Make(u"Engine.AnimSet"), &kind = Make(u"SHGameAI.AIActorTypeNone");
            Put(near_it, u"m_FunctionAppliedOnDistance", { &Curve({ { 0, 0 }, { 1000, 1000 } }) }), Put(near_it, u"m_FunctionAppliedOnHealthPercentage", { &Curve({ { 0, 2 } }) });
            Put(near_it, u"m_FunctionAppliedOnDistanceForDrainingPerSecond", { &Curve({ { 0, 24 } }) }), Put(near_it, u"m_FunctionAppliedOnDistanceForGameSpeed", { &Curve({ { 0, 0.5f } }) });
            Of<ScriptName>(near_it, u"m_DeadAnimation") = Name(u"Dies"), In(near_it, u"m_AnimSet") = &sets, In(near_it, u"m_EnemyType") = &kind;
            Begin(near_it), Put(*memory, u"m_MyEnemies", { &Agent(nullptr), &his }), GoOn(near_it);
            const bool other_kind = Given().empty();
            In(near_it, u"m_EnemyType") = nullptr, GoOn(near_it);
            std::vector<ScriptObject*> all = Given();
            const auto look = [&] { return all.size() < 2 ? -99.0f : Real(*all[all.size() - 2], u"m_FloatValue1"); };
            const bool hurts = all.size() == 3 && IsA(all[0], u"SHGameAI.SHAICommandDamage") && IsA(all[1], u"SHGameAI.SHAICommandShaderValue") && IsA(all[2], u"SHGameAI.SHAICommandPawnAction");
            if (!hurts)
                return Expect(false, "a shade that is near");
            const Members how = Inside(machine, *In(*all[0], u"m_DamageInfo"), u"m_PawnDamageInfo");
            const bool drains = how.Get<int32_t>(u"m_Damage") == 2 && how.Get<ScriptObject*>(u"m_Instigator") == &enemy && how.Get<ScriptObject*>(u"m_DamageType") == Class(u"SHGame.SHDamageType_NoAnimReaction") && std::abs(Real(near_it, u"m_ActualHitpointsToLoose") - 0.4f) < 1e-5f;
            Expect(other_kind && drains && look() == 2 && Real(*In(*all[2], u"m_PawnAction"), u"m_GameSpeed") == 0.5f, "a shade that is near drains life, and slows the game");
            Byte(*all[0], u"m_Status") = 3;
            const auto with = [&](uint8_t how_so) { return Byte(near_it, u"m_OperationOnShaderModificators") = how_so, GoOn(near_it), all = Given(), look(); };
            Points(Inside(machine, *At(near_it, u"m_FunctionAppliedOnDistanceForDrainingPerSecond"), u"m_Curve"), { { 0, 0 } });
            const bool sums = with(1) == 300 && with(2) == 302 && with(3) == 600 && with(4) == 302 && with(5) == 600 && with(6) == 300;
            Points(Inside(machine, *At(near_it, u"m_FunctionAppliedOnHealthPercentage"), u"m_Curve"), { { 0, -2 } });
            const bool less = with(0) == -2 && with(4) == -1 && with(5) == -1;
            // Nearer where it looks
            Yes(near_it, u"m_UseElipseRequired") = true, Real(near_it, u"m_ElipseShortestRatio") = 0.5f;
            const bool aside = with(1) == 600;
            Of<Rotator>(enemy, u"Rotation").yaw = 32768;
            Expect(sums && less && aside && std::abs(with(1) - 300) < 0.1f, "how it looks");
            Points(Inside(machine, *At(near_it, u"m_FunctionAppliedOnDistanceForDrainingPerSecond"), u"m_Curve"), { { 0, 2000 } }), with(0);
            const Members last = Inside(machine, *In(*all.at(0), u"m_DamageInfo"), u"m_PawnDamageInfo");
            const bool dies = Byte(*all[0], u"m_DamageModification") == 4 && last.Get<ScriptName>(u"m_Animation") == Name(u"Dies") && last.Get<ScriptObject*>(u"m_AnimSet") == &sets && Yes(near_it, u"m_Killed") && Yes(*all[1], u"m_BoolValue1");
            Byte(*all[0], u"m_Status") = 3, with(0);
            Expect(dies && all.size() == 2, "until death");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Moving, &Test::Aiming, &Test::Commands, &Test::Damage, &Test::Doors, &Test::Shade })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
