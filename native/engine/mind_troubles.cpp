// What happens to somebody (SHGameAI.SHAIBehaviour...): they are hurt, a shade comes near them, or they peek through a door.

#include "behaviour_parts.h"
#include "character_parts.h"
#include "conditions.h"
#include "doors.h"
#include "mind_body.h"
#include "mind_deeds.h"
#include "reach.h"
#include "scalar_math.h"
#include "vector_math.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Native::Behaviours
{
    namespace
    {
        // 82D114C8: how much of a damage arrives. The game has numbers for each difficulty
        float ByDifficulty(const Behaviour& b, const Members& how)
        {
            enum Attack : uint8_t { kGunshot = 1, kThrown = 2 }; // m_OriginalAttackType
            ScriptMachine& m = b.m;
            ScriptObject* const info = m.Use(WorldInfo(b.state));
            ScriptObject* const game = info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
            if (!game)
                return 1.0f;
            const bool player = As(m, Field<ScriptObject*>(m, Needed(m, b.mind.Bridge(), u"m_Pawn"), u"Controller"), u"SHGame.SHPlayerController") != nullptr;
            const uint8_t type = how.Get<uint8_t>(u"m_OriginalAttackType");
            const char16_t* const list = player ? u"m_ReceivedDamageMultiplierPlayer" : type == kGunshot ? u"m_ReceivedDamageMultiplierAIGunshot" : type == kThrown ? u"m_ReceivedDamageMultiplierAIThrown" : u"m_ReceivedDamageMultiplierAIMelee";
            const uint8_t difficulty = GameDifficulty(m, b.state, *game);
            return difficulty < 3 ? (&Field<float>(m, *game, list))[difficulty] : throw ScriptError("another difficulty of the game");
        }
    }

    int32_t DamageToMind(const Behaviour& b, ScriptObject& now, const Members& how, float damage)
    {
        constexpr uint32_t kInvulnerable = 9; // a state of a person
        if (!(damage > 0.0f))
            return 0;
        if (ScriptObject* const me = As(b.m, Field<ScriptObject*>(b.m, Needed(b.m, now, u"m_Me"), u"m_WrappedObject"), u"SHGame.SHPawn"); me && HasState(b.m, *me, kInvulnerable))
            return 0;
        return std::max(WholeNumber(how.Get<bool>(u"m_DoNotApplyDifficultyModifiers") ? damage : ByDifficulty(b, how) * damage), 1);
    }

    namespace
    {
        // ---- Being hurt ----

        bool FromBehind(const Behaviour& b, const Members& how) // 82CCF308
        {
            ScriptMachine& m = b.m;
            ScriptObject& resources = b.mind.Resources();
            ScriptObject* const enemy = As(m, how.Get<ScriptObject*>(u"m_Instigator"), u"SHGame.SHPawn");
            ScriptObject* const agent = enemy ? As(m, AgentOf(m, b.state, enemy), u"SHGameAI.AIAgentPawn") : nullptr;
            if (!agent)
                return false;
            Vector to = From(Field<Vector>(m, Needed(m, resources, u"m_PosBody"), u"m_Act"), PlaceOf(m, *agent));
            to.Normalize(0x1.5798eep-27f);
            const Vector ahead = Field<Vector>(m, Needed(m, resources, u"m_DirBody"), u"m_Act");
            const float least = float(Cos(double(float(double(b.Of<float>(u"m_MaxBackstabAngle")) * 0x1.1df46a2529d39p-6))));
            return MulAdd(-ahead.x, to.x, MulAdd(-ahead.z, to.z, -ahead.y * to.y)) > least;
        }
        bool IsIgnored(const Behaviour& b, const Members& how)
        {
            const ScriptObject* const type = how.Get<ScriptObject*>(u"m_DamageType");
            const ScriptArray& ignored = b.Of<ScriptArray>(u"m_IgnoredDamageTypes");
            for (int32_t i = 0; type && i < ignored.count; i++)
                if (ScriptObject* const one = b.m.Use(At(ignored, i)); one && b.m.Program().IsA(b.m.Use(const_cast<ScriptObject*>(type))->stored, one->stored))
                    return true;
            return false;
        }
        int32_t Drawn(ScriptMachine& m, const Members& chance) // 82AB25F8, SRandomIntValue
        {
            int32_t& value = chance.Get<int32_t>(u"m_TossedValue");
            if (chance.Get<bool>(u"m_TossOnce") && chance.Get<bool>(u"m_Tossed"))
                return value;
            const int32_t least = chance.Get<int32_t>(u"m_MinValue"), count = chance.Get<int32_t>(u"m_MaxValue") - least + 1;
            chance.Get<bool>(u"m_Tossed") = true;
            return value = least + (count > 0 ? int32_t(float(m.random.Next()) * float(count) * 0x1p-15f) : 0); // 82343E20
        }
        bool IsCurve(const Members& curve) // 82C770A8: its points are in order, and of two at one place only one counts
        {
            const ScriptArray& all = curve.Get<ScriptArray>(u"m_Points");
            const auto x = [&](int32_t i) { return curve.InList(u"m_Points", i).Get<float>(u"X"); };
            const auto counts = [&](int32_t i) { return curve.InList(u"m_Points", i).Get<bool>(u"XIncluded"); };
            for (int32_t i = 1; i < all.count; i++)
            {
                if (x(i - 1) > x(i) || (x(i - 1) == x(i) && counts(i - 1) == counts(i)))
                    return false;
                if (i > 1 && x(i - 1) == x(i) && x(i - 2) == x(i) && (counts(i - 2) || !counts(i - 1) || counts(i)))
                    return false;
            }
            return all.count > 0;
        }

        // What the body does about it: nothing special, fall for a while, fall for good, never fall, or die
        enum Change : uint8_t { kUsual = 0, kFallsForAWhile = 1, kFallsForGood = 2, kDoesNotFall = 3, kFinished = 4 }; // m_DamageModification
        uint8_t ChangeOf(const Behaviour& b, ScriptObject& now, int32_t left, float health)
        {
            constexpr float kPart = 0.01f;
            if (left <= 0)
                return kFinished;
            if (Field<bool>(b.m, now, u"m_KnockedDown"))
                return kUsual;
            const float hurt = 100.0f - health;
            float a_while = 0.0f, for_good = 0.0f;
            if (b.Of<bool>(u"m_FallEnabledTemporary") && IsCurve(b.Part(u"m_CurveTemporary")) && !KeptInMind(b.m, b.state, b.mind.Memory(), b.Of<ScriptName>(u"m_MemoryTagTemporaryFallDisabled")))
                a_while = AlongCurve(b.Part(u"m_CurveTemporary"), hurt) * kPart;
            if (b.Of<bool>(u"m_FallEnabledPermanent") && IsCurve(b.Part(u"m_CurvePermanent")))
                for_good = AlongCurve(b.Part(u"m_CurvePermanent"), hurt) * kPart;
            if (const float sum = for_good + a_while; sum > 1.0f)
                for_good = for_good / sum, a_while = 1.0f - for_good;
            float chance = MulAdd(float(b.m.random.Next()), 0x1.0002p-15f, 0.0f) - a_while; // 82463C90
            if (chance < 0.0f)
                return kFallsForAWhile;
            if (chance -= for_good; chance < 0.0f)
                return kFallsForGood;
            return !(hurt < 100.0f) ? kFinished : b.Of<bool>(u"m_AllowFallFromReaction") ? kUsual : kDoesNotFall;
        }

        void SufferOn(const Behaviour& b) // 82CCEBF0
        {
            ScriptMachine& m = b.m;
            ScriptObject &input = b.Input(), &now = b.mind.State();
            const auto of_state = [&](const char16_t* name) { return Field<float>(m, now, name); };
            const auto how_of = [&](ScriptObject& holder) { return Inside(m, Needed(m, holder, u"m_DamageInfo"), u"m_PawnDamageInfo"); };
            float &attacks = b.Of<float>(u"m_ActualNumberOfAttacks"), sum = 0.0f;
            std::vector<ScriptObject*> hurts;
            const ScriptArray& others = Field<ScriptArray>(m, input, u"m_OtherRequests");
            for (int32_t i = 0; i < others.count; i++)
            {
                ScriptObject& request = The(m, At(others, i));
                if (!Is(m, request, u"SHGameAI.SHAIServiceRequestDamage"))
                    continue;
                const Members how = how_of(request);
                if (IsIgnored(b, how))
                    continue;
                ScriptObject& command = MakeThought(m, b.state, u"SHGameAI.SHAICommandDamage"); // 82CB02E8
                Field<ScriptObject*>(m, command, u"m_DamageInfo") = Field<ScriptObject*>(m, request, u"m_DamageInfo");
                int32_t& damage = how.Get<int32_t>(u"m_Damage");
                float much = float(damage) * b.Of<float>(u"m_GeneralDamageMultiplier");
                if (FromBehind(b, how))
                    much = b.Of<float>(u"m_BackstabDamageMultiplier") * much;
                const float whole = float(DamageToMind(b, now, how, much));
                damage = WholeNumber(whole);
                sum = whole + sum;
                if (!Field<bool>(m, now, u"m_KnockedDown") || !(b.Of<bool>(u"m_FallEnabledPermanent") || b.Of<bool>(u"m_FallEnabledTemporary")))
                    attacks = 0.0f;
                else // on the ground, some count more
                    attacks = attacks + (how.Get<float>(u"m_PowerAttackCharge") > b.Of<float>(u"m_PowerAttackThreshold") || how.Get<uint8_t>(u"m_OriginalAttackType") == 1 ? b.Of<float>(u"m_PowerAttackFinishingWeight") : 1.0f);
                hurts.push_back(&command);
            }
            if (!hurts.empty())
            {
                float health = LessMul(sum / of_state(u"m_HealthMax"), 100.0f, of_state(u"m_HealthPercentage"));
                if (const float least = b.Of<float>(u"m_MinimalHealthPercentage"); least > health)
                    health = least;
                const float before = attacks;
                const int32_t left = WholeNumber(float(Drawn(m, Inside(m, b.self, u"m_NumberOfFinishAttacksForKill"))) - before);
                if (left == 1)
                    KeepInMind(m, b.state, b.mind.Memory(), m.NameFrom(u"AI_OneMoreHitToFinish"), Field<ScriptObject*>(m, now, u"m_Me"));
                const uint8_t change = ChangeOf(b, now, left, health);
                float still = of_state(u"m_HealthPercentage");
                bool over = false;
                for (ScriptObject* command : hurts) // no more than what brings it to that health
                {
                    int32_t& damage = how_of(*command).Get<int32_t>(u"m_Damage");
                    const float most = of_state(u"m_HealthMax"), part = float(damage) * (100.0f / most);
                    if (over)
                        damage = 0;
                    else if (part + health > still)
                        damage = std::max(WholeNumber((still - health) * most * 0.01f), 0), over = true;
                    else
                        still = still - part;
                    Field<uint8_t>(m, *command, u"m_DamageModification") = change;
                    b.Give(*command), Hold(m, b.Place(u"m_Command"), command);
                }
            }
            if (IsUnderWay(LookAfter(m, b.Place(u"m_Command"))) && b.Of<bool>(u"m_DisabledAsAnAttacker"))
                Field<bool>(m, now, u"m_CanBeAnAttacker") = false;
        }

        // ---- A door that somebody peeks through ----

        ScriptObject* Asked(const Behaviour& b, const char16_t* which) { return b.m.Use(b.Of<ScriptObject*>(which)); }
        uint8_t BeginPeeking(const Behaviour& b) // 82CBC8C0
        {
            Status(b.m, b.self) = kGoesOn;
            for (const char16_t* which : { u"m_StopPeekingState", u"m_FastOpenState" })
                if (ScriptObject* const asked = Asked(b, which))
                    b.Begin(*asked);
            b.Of<float>(u"m_Progress") = 0.0f;
            Hold(b.m, b.Place(u"m_FinishingCommand"), nullptr), Hold(b.m, b.Place(u"m_ProgressCommand"), nullptr);
            return kGoesOn;
        }
        void PeekOn(const Behaviour& b) // 82CBC540
        {
            ScriptMachine& m = b.m;
            ScriptObject &now = b.mind.State(), &input = b.Input();
            const auto holds = [&](const char16_t* which) {
                ScriptObject* const asked = Asked(b, which);
                if (!asked)
                    return false;
                ReplaceSettings(m, *asked), GoOnThinking(m, b.state, *asked);
                return HoldsAsWanted(m, b.state, *asked);
            };
            const bool stops = holds(u"m_StopPeekingState"), opens = holds(u"m_FastOpenState");
            ScriptObject* const agent = m.Use(Field<ScriptObject*>(m, now, u"m_DoorPeeked"));
            if (!agent || !IsThere(m, *agent) || !IsReadyBehindDoor(m, b.state, The(m, As(m, Field<ScriptObject*>(m, *agent, u"m_WrappedObject"), u"SHGame.Door")))) // 82CBB3A0
                return;
            if ((!(std::fabs(double(Field<Vector>(m, input, u"m_InputMoveLocal").x)) > 0x1.a36e2eb1c432dp-14) && !stops && !opens) || IsUnderWay(LookAfter(m, b.Place(u"m_FinishingCommand"))))
                return;
            const Vector way = Field<Vector>(m, input, u"m_InputMoveGlobal"), ahead = Field<Vector>(m, Needed(m, b.mind.Resources(), u"m_DirBody"), u"m_Act");
            float& progress = b.Of<float>(u"m_Progress");
            const float along = MulAdd(ahead.x, way.x, MulAdd(way.y, ahead.y, way.z * ahead.z));
            progress = MulAdd(along / b.Of<float>(u"m_SpeedModifier"), Field<float>(m, now, u"m_DeltaTime"), progress);
            const auto peek = [&](float how_far) -> ScriptObject& { // 82CB0740
                ScriptObject& command = MakeThought(m, b.state, u"SHGameAI.SHAICommandPeekDoor");
                Field<float>(m, command, u"m_Progress") = how_far;
                return command;
            };
            const bool open = !(progress < 1.0f) || opens || (stops && progress > b.Of<float>(u"m_StopPeekingCloseLimit"));
            if (!open && progress > 0.0f && !stops)
            {
                if (!IsUnderWay(LookAfter(m, b.Place(u"m_ProgressCommand"))))
                    b.HoldAndGive(u"m_ProgressCommand", peek(progress));
                return;
            }
            ScriptObject& all = MakeThought(m, b.state, u"OurGameAI.AICommandSerial");
            const HeldCommand held(m, &all);
            AddCommand(m, all, peek(open ? 1.0f : 0.0f), true);
            ScriptObject& moves = MakeThought(m, b.state, u"SHGameAI.SHAICommandBodyAnim");
            Field<ScriptName>(m, moves, u"m_AnimID") = m.NameFrom(open ? u"OpenPeekedDoor" : u"ClosePeekedDoor");
            AddCommand(m, all, moves, false);
            b.HoldAndGive(u"m_FinishingCommand", all);
        }

        // ---- A shade that comes near ----

        uint8_t BeginShade(const Behaviour& b) // 82CD89B8
        {
            Status(b.m, b.self) = kGoesOn;
            b.Of<bool>(u"m_Killed") = false, b.Of<float>(u"m_ActualHitpointsToLoose") = 0.0f;
            for (const char16_t* list : { u"m_FunctionAppliedOnDistance", u"m_FunctionAppliedOnDistanceForGameSpeed", u"m_FunctionAppliedOnHealthPercentage", u"m_FunctionAppliedOnDistanceForDrainingPerSecond" })
                b.BeginAll(list);
            return kGoesOn;
        }
        float Together(uint8_t how, float x, float y) // 82D05168
        {
            enum Operation : uint8_t { kLess, kMore, kSum, kProduct, kSumOfReal, kProductOfReal }; // m_OperationOnShaderModificators
            constexpr float kNone = -1.0f;
            switch (how)
            {
            case kLess: return x - y >= 0.0f ? y : x;
            case kMore: return x - y >= 0.0f ? x : y;
            case kSum: return x + y;
            case kProduct: return x * y;
            case kSumOfReal: return x < 0.0f || y < 0.0f ? kNone : x + y;
            case kProductOfReal: return x < 0.0f || y < 0.0f ? kNone : x * y;
            }
            return x;
        }
        void DrainLife(const Behaviour& b, ScriptObject& now, ScriptObject& shade)
        {
            constexpr uint8_t kDies = 4; // m_DamageModification
            ScriptMachine& m = b.m;
            float& hurt = b.Of<float>(u"m_ActualHitpointsToLoose");
            const int32_t whole = WholeNumber(hurt);
            ScriptObject &info = MakeThought(m, b.state, u"SHGameAI.SHAIDamageInfo"), &command = MakeThought(m, b.state, u"SHGameAI.SHAICommandDamage");
            Field<ScriptObject*>(m, command, u"m_DamageInfo") = &info;
            const CommandPlace place = b.Place(u"m_DamageCommand");
            Hold(m, place, &command);
            const Members how = Inside(m, info, u"m_PawnDamageInfo");
            std::memset(how.Data(), 0, VariableOf(m, *info.type, u"m_PawnDamageInfo").element_size);
            how.Get<ScriptObject*>(u"m_Instigator") = As(m, Field<ScriptObject*>(m, shade, u"m_WrappedObject"), u"SHGame.SHPawn");
            how.Get<int32_t>(u"m_Damage") = whole;
            how.Get<bool>(u"m_WithoutHUDEffect") = how.Get<bool>(u"m_WithoutInjurySound") = true;
            if (double(MulSub(Field<float>(m, now, u"m_HealthMax"), Field<float>(m, now, u"m_HealthPercentage"), hurt * 100.0f)) > 1.0e-8)
                how.Get<ScriptObject*>(u"m_DamageType") = Persons::ClassObject(m, m.Program().Find(u"SHGame.SHDamageType_NoAnimReaction"));
            else
            {
                how.Get<ScriptName>(u"m_Animation") = b.Of<ScriptName>(u"m_DeadAnimation"), how.Get<ScriptObject*>(u"m_AnimSet") = b.Of<ScriptObject*>(u"m_AnimSet");
                Field<uint8_t>(m, command, u"m_DamageModification") = kDies;
                b.Of<bool>(u"m_Killed") = true;
            }
            b.Give(command, place.status);
            hurt = hurt - float(whole);
        }
        void NearShade(const Behaviour& b) // 82CD8A28
        {
            ScriptMachine& m = b.m;
            const Vector body = Field<Vector>(m, Needed(m, b.mind.Resources(), u"m_Position"), u"m_Act");
            ScriptObject*& shade = b.Of<ScriptObject*>(u"m_Shade");
            const auto there = [&](ScriptObject* agent) { return agent && IsThere(m, *m.Use(agent)); };
            if (!there(shade))
            {
                const ScriptArray& enemies = Field<ScriptArray>(m, b.mind.Memory(), u"m_MyEnemies");
                ScriptObject* const kind = m.Use(b.Of<ScriptObject*>(u"m_EnemyType"));
                for (int32_t i = 0; i < enemies.count; i++)
                    if (ScriptObject* const one = At(enemies, i); there(one) && (!kind || IsOfKind(m, b.state, *kind, As(m, Field<ScriptObject*>(m, *one, u"m_WrappedObject"), u"SHGame.SHPawn"))))
                    {
                        shade = one;
                        break;
                    }
            }
            if (!there(shade))
                return;
            ScriptObject& now = b.mind.State();
            const Vector off = From(PlaceOf(m, *shade), body);
            float distance = std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)));
            if (b.Of<bool>(u"m_UseElipseRequired")) // nearer ahead of the shade
            {
                ScriptObject* const actor = As(m, Field<ScriptObject*>(m, *shade, u"m_WrappedObject"), u"Engine.Actor"); // function 328, 82CBAF88
                const Vector ahead = actor ? Persons::Ahead(Field<Rotator>(m, *actor, u"Rotation")) : Vector{ 1.0f, 0.0f, 0.0f };
                Vector way = off;
                way.Normalize(0x1.5798eep-27f);
                const float same = MulAdd(way.x, ahead.x, MulAdd(ahead.z, way.z, ahead.y * way.y)), least = b.Of<float>(u"m_ElipseShortestRatio");
                distance = distance / MulAdd(1.0f - least, same < 0.0f ? 0.0f : same < 1.0f ? same : 1.0f, least);
            }
            float& hurt = b.Of<float>(u"m_ActualHitpointsToLoose");
            const float seconds = Field<float>(m, now, u"m_DeltaTime");
            hurt = MulAdd(ConvertedBy(b, u"m_FunctionAppliedOnDistanceForDrainingPerSecond", distance), seconds, hurt);
            if (!IsUnderWay(LookAfter(m, b.Place(u"m_DamageCommand"))) && !(hurt < 1.0f) && !b.Of<bool>(u"m_Killed"))
                DrainLife(b, now, *shade);
            const float near_by = ConvertedBy(b, u"m_FunctionAppliedOnDistance", distance), healthy = ConvertedBy(b, u"m_FunctionAppliedOnHealthPercentage", Field<float>(m, now, u"m_HealthPercentage"));
            ScriptObject& looks = MakeThought(m, b.state, u"SHGameAI.SHAICommandShaderValue"); // 82CB0478
            Field<ScriptName>(m, looks, u"m_ID") = m.NameFrom(u"ShadeCloseToMe");
            Field<float>(m, looks, u"m_FloatValue1") = Together(b.Of<uint8_t>(u"m_OperationOnShaderModificators"), near_by, healthy);
            Field<bool>(m, looks, u"m_BoolValue1") = b.Of<bool>(u"m_Killed");
            b.Give(looks);
            const float speed = ConvertedBy(b, u"m_FunctionAppliedOnDistanceForGameSpeed", distance);
            ScriptObject &slows = Deeds::Make(m, b.state, u"SHGame.PawnActionSetGameSpeed"), &command = MakeThought(m, b.state, u"SHGameAI.SHAICommandPawnAction");
            Field<float>(m, slows, u"m_GameSpeed") = Field<float>(m, slows, u"m_TimeDilatation") = speed;
            Field<ScriptObject*>(m, command, u"m_PawnAction") = &slows; // 82CB0018
            b.Give(command);
        }
    }

    const KindsOfThese& Troubles()
    {
        static const KindsOfThese kAll = {
            { u"SHAIBehaviourDamage", { nullptr, SufferOn } },
            { u"SHAIBehaviourDoor", { BeginPeeking, PeekOn } },
            { u"SHAIBehaviourShadeClose", { BeginShade, NearShade } },
        };
        return kAll;
    }
}
