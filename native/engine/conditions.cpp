#include "conditions.h"

#include "ai_orders.h"
#include "sequences.h"
#include "thinking.h"

#include <array>
#include <iterator>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kBegins = 1, kGoesOn = 2; // m_Status of what a brain consists of
        constexpr uint8_t kAwake = 2;               // m_Status of a mind

        ScriptObject& The(ScriptMachine& m, ScriptObject* o)
        {
            if (!o)
                throw ScriptError("something that a condition needs is not there");
            return *m.Use(o);
        }
        ScriptObject& Needed(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return The(m, Field<ScriptObject*>(m, o, name)); }
        bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }
        bool IsOf(ScriptMachine& m, ScriptObject& o, ScriptObject* cls) { return !cls || m.Program().IsA(m.Use(&o)->type->id, m.Use(cls)->stored); } // of any class, if there is none

        // The services that a condition asks. 82D03908, 82C03C70, 82D03878, 82D037E8, 82D046E0
        struct Services
        {
            ScriptMachine& m;
            ScriptObject& condition;

            ScriptObject* Find(const char16_t* name, const char16_t* cls) const
            {
                return As(m, ServiceOf(m, Needed(m, Needed(m, condition, u"m_BrainWrapper"), u"m_Services"), name), cls);
            }
            ScriptObject& State() const { return The(m, Find(u"State", u"SHGameAI.SHAIServiceState")); }
            ScriptObject& Memory() const { return The(m, Find(u"Memory", u"SHGameAI.SHAIServiceMemory")); }
            ScriptObject& Resources() const { return The(m, Find(u"Resources", u"SHGameAI.SHAIServiceResources")); }
            ScriptObject* Input() const { return Find(u"Input", u"SHGameAI.SHAIServiceInput"); }
            ScriptObject* PlayerResources() const { return Find(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer"); }
        };

        // Function 316 of an agent: where it is
        Vector PlaceOf(ScriptMachine& m, ScriptObject& agent)
        {
            if (Is(m, agent, u"SHGameAI.AIAgentInteract") || Is(m, agent, u"SHGameAI.AIAgentInventory") || Is(m, agent, u"SHGameAI.AIAgentPseudoActor"))
                throw NotWritten("where an agent of another kind is");
            ScriptObject* const actor = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"Engine.Actor"); // 82CBAEF8, 82CBBA88
            return actor ? Field<Vector>(m, *actor, u"Location") : Vector{};
        }
        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject& agent) { return As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.SHPawn"); }

        // Whether somebody is of a kind (SHGameAI.AIActorTypeBase). 82CAEAD0
        bool IsOfKind(ScriptMachine& m, EngineState& state, ScriptObject& kind, ScriptObject* who)
        {
            bool is = false;
            if (IsJust(m, kind, u"SHGameAI.AIActorTypeDirect")) // 82CB8568
            {
                enum How : uint8_t { kAll, kAny };
                const ScriptArray& classes = Field<ScriptArray>(m, kind, u"m_ActorType");
                int32_t fits = 0;
                for (int32_t i = 0; who && i < classes.count; i++) // 82D03AE0
                    fits += IsOf(m, *who, At(classes, i));
                const uint8_t how = Field<uint8_t>(m, kind, u"m_Operation");
                is = who && (how == kAny ? fits > 0 : how == kAll && fits == classes.count);
            }
            else if (IsJust(m, kind, u"SHGameAI.AIActorTypePawn")) // 82CB9070: what that person's own mind says
            {
                ScriptObject* const person = As(m, who, u"SHGame.SHPawn");
                if (ScriptObject* const orders = person ? TakesOrders(m, person) : nullptr)
                {
                    ScriptObject& condition = Needed(m, kind, u"m_State");
                    JoinMind(m, condition, Field<ScriptObject*>(m, *orders, u"m_BrainWrapper"));
                    ReplaceSettings(m, condition), BeginThought(m, state, condition);
                    ReplaceSettings(m, condition), GoOnThinking(m, state, condition);
                    is = HoldsAsWanted(m, state, condition);
                    Finish(m, state, condition);
                    LeaveMind(m, condition);
                }
            }
            else
                throw NotWritten("whether somebody is of another kind");
            return is != Field<bool>(m, kind, u"m_Negated");
        }

        // 82CEF590, 82CEF4B0
        bool IsEnemyClose(ScriptMachine& m, EngineState& state, ScriptObject& condition, const Services& ask)
        {
            ScriptObject& resources = ask.Resources();
            ScriptObject& memory = ask.Memory();
            const Vector here = Field<Vector>(m, Needed(m, resources, u"m_Position"), u"m_Act");
            const auto close = [&](ScriptObject* enemy) {
                if (!enemy || !IsThere(m, The(m, enemy)))
                    return false;
                const Vector there = PlaceOf(m, *enemy);
                const float x = here.x - there.x, y = here.y - there.y, z = here.z - there.z, most = Field<float>(m, condition, u"m_Distance");
                if (!(MulAdd(x, x, MulAdd(z, z, y * y)) < most * most))
                    return false;
                ScriptObject* const kind = Field<ScriptObject*>(m, condition, u"m_EnemyType");
                return !kind || IsOfKind(m, state, The(m, kind), PersonOf(m, *enemy));
            };
            if (!Field<bool>(m, condition, u"m_UnknownEnemyCheckRequired"))
                return close(Field<ScriptObject*>(m, memory, u"m_PriorityEnemy"));
            const ScriptArray& all = Field<ScriptArray>(m, memory, u"m_MyEnemies");
            for (int32_t i = 0; i < all.count; i++)
                if (close(At(all, i)))
                    return true;
            return false;
        }

        // 82CBC020: whether a person is in one of their states
        bool IsInState(ScriptMachine& m, ScriptObject* agent, uint8_t which)
        {
            ScriptObject* const person = agent ? PersonOf(m, The(m, agent)) : nullptr;
            if (!person || which >= 64)
                return false;
            const auto words = Field<std::array<uint32_t, 2>>(m, *person, u"m_PawnState"); // 82C1A710
            return (uint64_t(words[0]) << 32 | words[1]) >> which & 1;
        }

        // 82CF4748
        bool HasWeapon(ScriptMachine& m, ScriptObject& condition, ScriptObject& now)
        {
            const auto wants = [&](const char16_t* what) { return Field<bool>(m, condition, what); };
            const auto has = [&](const char16_t* what) { return Field<bool>(m, now, what); };
            if ((has(u"m_ThrowWeaponReady") && wants(u"m_Throw")) || (has(u"m_WeaponReady") && wants(u"m_Melee")))
                return true;
            return has(u"m_FireWeaponReady") && wants(u"m_Fire") && (!wants(u"m_FireAmmoLoaded") || Field<int32_t>(m, now, u"m_FireWeaponAmmoActual") > 0) &&
                   (!wants(u"m_FireAmmoAvailable") || Field<int32_t>(m, now, u"m_FireWeaponAmmoAvailable") > 0);
        }

        // 82CEE0F8, 82CF0B80
        bool ComparesTo(ScriptMachine& m, ScriptObject& condition, uint8_t now)
        {
            enum How : uint8_t { kLess = 0, kSame = 2, kMore = 4 };
            const uint8_t how = Field<uint8_t>(m, condition, u"m_DifficultyCompare"), wanted = Field<uint8_t>(m, condition, u"m_Difficulty");
            return (how == kSame && now == wanted) || (how == kLess && now < wanted) || (how == kMore && now > wanted);
        }

        // 82CF38C8: whether the player moves a stick further than that
        bool HasInput(ScriptMachine& m, ScriptObject& condition, ScriptObject* input)
        {
            if (!input)
                return false;
            constexpr const char16_t* kWays[] = { u"m_InputMoveGlobal", u"m_CameraRotation", u"m_CameraInputVector" };
            const uint8_t which = Field<uint8_t>(m, condition, u"m_Direction");
            const Vector way = which < std::size(kWays) ? Field<Vector>(m, *input, kWays[which]) : Vector{};
            const float least = Field<float>(m, condition, u"m_DeadZone");
            return MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)) > least * least;
        }

        // 82CF3A70, 82CF3AE8: what is asked for, or else what goes on
        bool IsPlaying(ScriptMachine& m, ScriptObject& resources, const char16_t* which)
        {
            ScriptObject& holder = Needed(m, resources, which);
            ScriptObject* const action = Field<ScriptObject*>(m, holder, Field<ScriptObject*>(m, holder, u"m_KeyOwner") ? u"m_Req" : u"m_Act");
            return action && Field<uint8_t>(m, The(m, action), u"m_Status") == kBegins;
        }

        // 82CF3B60: whether an attack may still become a fight at close quarters
        bool MayBecomeClose(ScriptMachine& m, ScriptObject& resources)
        {
            constexpr uint8_t kGrabs = 1; // m_AttackType
            ScriptObject* const agent = Field<ScriptObject*>(m, resources, u"m_AttackInProgress");
            ScriptObject* const attack = agent ? As(m, Field<ScriptObject*>(m, The(m, agent), u"m_WrappedObject"), u"SHGame.ScreamerActionAttack") : nullptr;
            return attack && Field<uint8_t>(m, *attack, u"m_AttackType") == kGrabs && Field<bool>(m, *attack, u"m_CloseCombatInitPhasePossible");
        }

        // Conditions that are one yes or no of what the service about a character's state knows
        struct Flag
        {
            const char16_t* cls;
            const char16_t* name;
        };
        constexpr Flag kFlags[] = {
            { u"SHGameAI.SHAIStateCinematicMode", u"m_CinematicMode" },              // 82CEE960
            { u"SHGameAI.SHAIStateGameReady", u"m_GameReady" },                      // 82CF0C20
            { u"SHGameAI.SHAIStateHasWeaponFire", u"m_FireWeaponReady" },            // 82CF0DB8
            { u"SHGameAI.SHAIStateIAmAttacker", u"m_Attacker" },                     // 82CF0EF0
            { u"SHGameAI.SHAIStateIsBlocking", u"m_Blocking" },                      // 82CF4A70
            { u"SHGameAI.SHAIStateIsInCombat", u"m_InCombat" },                      // 82CF4AA0
            { u"SHGameAI.SHAIStateIsInStrafeMode", u"m_InStrafeMode" },              // 82CF4B48
            { u"SHGameAI.SHAIStateIsInteracting", u"m_Interacting" },                // 82CF4B78
            { u"SHGameAI.SHAIStateIsKnockedDown", u"m_KnockedDown" },                // 82CF4BA8
            { u"SHGameAI.SHAIStateIsLookAtEnabled", u"m_LookAtEnabled" },            // 82CF1B10
            { u"SHGameAI.SHAIStateIsStunned", u"m_Stunned" },                        // 82CF4C88
            { u"SHGameAI.SHAIStateLocomotionFrozen", u"m_LocomotionStyleFrozen" },   // 82CF1FB8
            { u"SHGameAI.SHAIStatePlayer", u"m_PlayerDriven" },                      // 82CF35B8
            { u"SHGameAI.SHAIStateScriptDriven", u"m_ScriptDriven" },                // 82CF4CB8
        };

        // What the player asks for, or what is done of it
        struct Request
        {
            const char16_t* cls;
            const char16_t* asked;
            const char16_t* done;
        };
        constexpr Request kRequests[] = {
            { u"SHGameAI.SHAIStateBlocking", u"m_BlockingDesired", u"m_Blocking" },                  // 82CEE5A0
            { u"SHGameAI.SHAIStateCameraReverted", u"m_CameraRevertingDesired", u"m_CameraReverting" }, // 82CEE7A8
            { u"SHGameAI.SHAIStateCameraZoomed", u"m_CameraZoomingDesired", u"m_CameraZooming" },    // 82CEE8E0
            { u"SHGameAI.SHAIStateRunning", u"m_RunningDesired", u"m_Running" },                     // 82CF4108
            { u"SHGameAI.SHAIStateStrafing", u"m_StrafingDesired", u"m_Strafing" },                  // 82CF42F0
        };

        enum class Kind { kNone, kAll, kAny, kClause, kDamage, kFlag, kRequest, kSimple };
        struct Entry
        {
            Kind kind = Kind::kNone;
            const Flag* flag = nullptr;
            const Request* request = nullptr;
            bool (*holds)(ScriptMachine&, EngineState&, ScriptObject&, const Services&) = nullptr;

            bool IsMany() const { return kind == Kind::kAll || kind == Kind::kAny || kind == Kind::kClause; }
        };
        struct Simple
        {
            const char16_t* cls;
            bool (*holds)(ScriptMachine&, EngineState&, ScriptObject&, const Services&);
        };
        const Simple kSimple[] = {
            { u"OurGameAI.AIStateAlwaysIn", [](ScriptMachine&, EngineState&, ScriptObject&, const Services&) { return true; } }, // 82A84CA8
            { u"SHGameAI.SHAIStateHealthPercentage", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF0DE8
                 return !(Field<float>(m, ask.State(), u"m_HealthPercentage") > Field<float>(m, condition, u"m_HealthPercentage")) == Field<bool>(m, condition, u"m_LowerOrEqual");
             } },
            { u"SHGameAI.SHAIStateEnemyClose", IsEnemyClose },
            { u"SHGameAI.SHAIStateMy", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF0C50, 82CF2BC0
                 return IsInState(m, Field<ScriptObject*>(m, ask.State(), u"m_Me"), Field<uint8_t>(m, condition, u"m_PawnState"));
             } },
            { u"SHGameAI.SHAIStateEnemy", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CEF120
                 return IsInState(m, Field<ScriptObject*>(m, ask.Memory(), u"m_PriorityEnemy"), Field<uint8_t>(m, condition, u"m_PawnState"));
             } },
            { u"SHGameAI.SHAIStateHasEnemy", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<ScriptObject*>(m, ask.Memory(), u"m_PriorityEnemy") != nullptr; } }, // 82CF0D58
            { u"SHGameAI.SHAIStateHasLeader", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<ScriptObject*>(m, ask.Memory(), u"m_Leader") != nullptr; } }, // 82CF0D88
            { u"SHGameAI.SHAIStateHasWeapon", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return HasWeapon(m, condition, ask.State()); } },
            { u"SHGameAI.SHAIStateAdventureDifficulty", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return ComparesTo(m, condition, Field<uint8_t>(m, ask.State(), u"m_AdventureDifficulty")); } },
            { u"SHGameAI.SHAIStateGameDifficulty", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return ComparesTo(m, condition, Field<uint8_t>(m, ask.State(), u"m_GameDifficulty")); } },
            { u"SHGameAI.SHAIStateLocomotion", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF1E28
                 return Field<ScriptObject*>(m, ask.State(), u"m_LocomotionStyle") == Field<ScriptObject*>(m, condition, u"m_LocomotionStyleType");
             } },
            { u"SHGameAI.SHAIStateIsInCloseCombat", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { // 82CF1718
                 ScriptObject* const enemy = Field<ScriptObject*>(m, ask.State(), u"m_CloseCombatEnemy");
                 ScriptObject* const person = enemy ? PersonOf(m, The(m, enemy)) : nullptr;
                 return person && IsOf(m, *person, Field<ScriptObject*>(m, condition, u"m_SpecificPawn"));
             } },
            { u"SHGameAI.SHAIStateIsPushingObject", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CF4C28
                 ScriptObject* const pushed = Field<ScriptObject*>(m, ask.State(), u"m_PushedObject");
                 return pushed && IsThere(m, The(m, pushed));
             } },
            { u"SHGameAI.SHAIStateIsPeeking", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CF4BD8
                 ScriptObject* const door = Field<ScriptObject*>(m, ask.State(), u"m_DoorPeeked");
                 return door && Field<ScriptObject*>(m, The(m, door), u"m_WrappedObject");
             } },
            { u"SHGameAI.SHAIStateIsBeingInjured", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<ScriptObject*>(m, ask.Resources(), u"m_DamageInProgress") != nullptr; } }, // 82CF16E8
            { u"SHGameAI.SHAIStatePotentialCloseCombatInitiation", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return MayBecomeClose(m, ask.Resources()); } },
            { u"SHGameAI.SHAIStatePlayingBodyAnimation", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return IsPlaying(m, ask.Resources(), u"m_AnimBody"); } },
            { u"SHGameAI.SHAIStatePlayingHandAnimation", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return IsPlaying(m, ask.Resources(), u"m_AnimHands"); } },
            { u"SHGameAI.SHAIStatePlayerInput", [](ScriptMachine& m, EngineState&, ScriptObject& condition, const Services& ask) { return HasInput(m, condition, ask.Input()); } },
            { u"SHGameAI.SHAIStateIsMoving", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CF1B58
                 const Vector way = Field<Vector>(m, The(m, ask.Input()), u"m_LastMoveGlobal");
                 return MulAdd(way.z, way.z, MulAdd(way.y, way.y, way.x * way.x)) > 0.0f;
             } },
            { u"SHGameAI.SHAIStateCameraFrozen", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { // 82CEE760
                 ScriptObject* const input = ask.Input();
                 return input && Field<bool>(m, *input, u"m_CameraFrozen");
             } },
            { u"SHGameAI.SHAIStateStaticCamera", [](ScriptMachine& m, EngineState&, ScriptObject&, const Services& ask) { return Field<bool>(m, The(m, ask.Input()), u"m_CameraStatic"); } }, // 82CF4208
        };

        // What kind of condition it is. kNone if it is none
        Entry KindOf(ScriptMachine& m, ScriptObject& o)
        {
            if (!Is(m, o, u"OurGameAI.AIState"))
                return {};
            const auto just = [&](const char16_t* cls) { return IsJust(m, o, cls); };
            if (just(u"OurGameAICommon.AIStateAnd"))
                return { Kind::kAll };
            if (just(u"OurGameAICommon.AIStateOr"))
                return { Kind::kAny };
            if (just(u"SHGameAI.SHAIStateClause"))
                return { Kind::kClause };
            if (just(u"SHGameAI.SHAIStateReceivedDamage"))
                return { Kind::kDamage };
            for (const Flag& one : kFlags)
                if (just(one.cls))
                    return { Kind::kFlag, &one };
            for (const Request& one : kRequests)
                if (just(one.cls))
                    return { Kind::kRequest, nullptr, &one };
            for (const Simple& one : kSimple)
                if (just(one.cls))
                    return { Kind::kSimple, nullptr, nullptr, one.holds };
            const std::u16string name = m.Program().Name(m.Use(&o)->type->id);
            throw NotWritten("the condition " + std::string(name.begin(), name.end()));
        }

        bool Holds(ScriptMachine& m, EngineState& state, ScriptObject& condition) // function 336
        {
            const Entry entry = KindOf(m, condition);
            const Services ask{ m, condition };
            switch (entry.kind)
            {
            case Kind::kAll: // 82AB4EC0
            case Kind::kAny: // 82AB5AE8
            {
                const bool until = entry.kind == Kind::kAny;
                const ScriptArray& all = Field<ScriptArray>(m, condition, u"m_MyStates");
                for (int32_t i = 0; i < all.count; i++)
                    if (HoldsAsWanted(m, state, The(m, At(all, i))) == until)
                        return until;
                return !until;
            }
            case Kind::kClause: // 82CEE990
            {
                enum How : uint8_t { kAll, kAny };
                const uint8_t how = Field<uint8_t>(m, condition, u"m_Operation");
                const ScriptArray& all = Field<ScriptArray>(m, condition, u"m_MyStates");
                bool holds = how == kAll;
                for (int32_t i = 0; i < all.count; i++)
                {
                    const bool one = HoldsAsWanted(m, state, The(m, At(all, i)));
                    holds = how == kAll ? holds && one : holds || one;
                    if ((how == kAny && holds) || (how == kAll && !holds))
                        break;
                }
                return holds;
            }
            case Kind::kDamage: return Field<bool>(m, condition, u"m_ReceivedNow"); // 82CF3ED8
            case Kind::kFlag: return Field<bool>(m, ask.State(), entry.flag->name);
            case Kind::kRequest:
            {
                ScriptObject* const by = Field<bool>(m, condition, u"m_PlayerRequest") ? ask.Input() : ask.PlayerResources();
                if (!by)
                    return false;
                return Field<bool>(m, condition, u"m_PlayerRequest") ? Field<bool>(m, *by, entry.request->asked) : Field<bool>(m, Needed(m, *by, entry.request->done), u"m_Act");
            }
            case Kind::kSimple: return entry.holds(m, state, condition, ask);
            default: throw ScriptError("a condition that is none");
            }
        }

        // What belongs to a wish or a condition
        template <typename Use> void EachCondition(ScriptMachine& m, ScriptObject& of, const Use& use)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, of, u"m_MyStates").count; i++)
                use(The(m, At(Field<ScriptArray>(m, of, u"m_MyStates"), i)));
        }

        enum class Wish { kNone, kSimple, kConditional };
        Wish WishOf(ScriptMachine& m, ScriptObject& o)
        {
            if (IsJust(m, o, u"OurGameAI.AIDesireSimple"))
                return Wish::kSimple;
            if (IsJust(m, o, u"OurGameAI.AIDesireEnvelopeIsInState"))
                return Wish::kConditional;
            if (Is(m, o, u"OurGameAI.AIDesire"))
                throw NotWritten("another kind of wish");
            return Wish::kNone;
        }
        float& Strength(ScriptMachine& m, ScriptObject& wish) { return Field<float>(m, wish, u"m_ActualDesirability"); } // function 348
        uint8_t& Status(ScriptMachine& m, ScriptObject& o) { return Field<uint8_t>(m, o, u"m_Status"); }
        void EndAll(ScriptMachine& m, EngineState& state, ScriptObject& of) { EachCondition(m, of, [&](ScriptObject& one) { Finish(m, state, one); }); }
    }

    void JoinMind(ScriptMachine& m, ScriptObject& thought, ScriptObject* mind)
    {
        const Wish wish = WishOf(m, thought);
        const bool many = wish == Wish::kNone && KindOf(m, thought).IsMany();
        Field<ScriptObject*>(m, thought, u"m_BrainWrapper") = mind; // 82C94168
        Status(m, thought) = kBegins;
        if (wish == Wish::kSimple) // 82A79578
        {
            ScriptObject& behaviour = Needed(m, thought, u"m_AssociatedBehaviour");
            if (!IsJust(m, behaviour, u"OurGameAI.AIBehaviourEmpty"))
                throw NotWritten("a wish with a behaviour of another kind");
            Field<ScriptObject*>(m, behaviour, u"m_BrainWrapper") = mind;
            Status(m, behaviour) = kBegins;
            ReplaceSettings(m, behaviour);
        }
        else if (wish == Wish::kConditional) // 82A79BB0
        {
            ScriptObject& inner = Needed(m, thought, u"m_InnerDesire");
            JoinMind(m, inner, mind);
            ReplaceSettings(m, inner);
            EachCondition(m, thought, [&](ScriptObject& one) { JoinMind(m, one, mind); });
        }
        else // 82A7B7F8, 82CEECB0
        {
            ReplaceSettings(m, thought);
            if (many)
                EachCondition(m, thought, [&](ScriptObject& one) { JoinMind(m, one, mind); });
        }
    }

    void LeaveMind(ScriptMachine& m, ScriptObject& thought)
    {
        Field<ScriptObject*>(m, thought, u"m_BrainWrapper") = nullptr; // 82A75898
        if (KindOf(m, thought).IsMany()) // 82AB5300
            EachCondition(m, thought, [&](ScriptObject& one) { LeaveMind(m, one); });
    }

    bool BeginJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        const auto begin = [&](ScriptObject& one) { ReplaceSettings(m, one), BeginThought(m, state, one); };
        const Wish wish = WishOf(m, thought);
        if (wish != Wish::kNone)
        {
            Status(m, thought) = kGoesOn;
            if (wish == Wish::kConditional) // 82A79AB8, 82A79780
            {
                ScriptObject& inner = Needed(m, thought, u"m_InnerDesire");
                begin(inner);
                Status(m, thought) = Status(m, inner);
                EachCondition(m, thought, begin);
            }
            return true;
        }
        const Entry entry = KindOf(m, thought);
        if (entry.kind == Kind::kNone)
            return false;
        Status(m, thought) = kGoesOn; // 82A776D8
        if (entry.IsMany()) // 82AB51F8
            EachCondition(m, thought, begin);
        if (entry.kind == Kind::kDamage) // 82CF3E10
        {
            Field<float>(m, thought, u"m_LastHealthState") = Field<float>(m, Services{ m, thought }.State(), u"m_HealthPercentage");
            Field<bool>(m, thought, u"m_ReceivedNow") = false;
        }
        return true;
    }

    bool GoOnJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        const auto go_on = [&](ScriptObject& one) { ReplaceSettings(m, one), GoOnThinking(m, state, one); };
        const Wish wish = WishOf(m, thought);
        if (wish == Wish::kSimple) // 82A795C8
            Strength(m, thought) = Field<float>(m, thought, u"m_BaseDesirability");
        else if (wish == Wish::kConditional) // 82A799C0, 82A797E8
        {
            ScriptObject& inner = Needed(m, thought, u"m_InnerDesire");
            go_on(inner);
            float& strength = Strength(m, thought);
            strength = IsWanted(m, inner) ? Field<float>(m, thought, u"m_BaseDesirability") : 0.0f;
            Status(m, thought) = Status(m, inner);
            EachCondition(m, thought, go_on);
            const ScriptArray& all = Field<ScriptArray>(m, thought, u"m_MyStates");
            for (int32_t i = 0; i < all.count && strength > 0.0f; i++)
                if (!HoldsAsWanted(m, state, The(m, At(all, i))))
                    strength = 0.0f;
        }
        if (wish != Wish::kNone)
            return true;
        const Entry entry = KindOf(m, thought);
        if (entry.IsMany()) // 82AB4F48
            EachCondition(m, thought, go_on);
        if (entry.kind == Kind::kDamage) // 82CF3E60
        {
            float& last = Field<float>(m, thought, u"m_LastHealthState");
            const float now = Field<float>(m, Services{ m, thought }.State(), u"m_HealthPercentage");
            Field<bool>(m, thought, u"m_ReceivedNow") = last - now > Field<float>(m, thought, u"m_MinimalHealthPercentageLost");
            last = now;
        }
        return entry.kind != Kind::kNone;
    }

    bool EndJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought)
    {
        const Wish wish = WishOf(m, thought);
        if (wish == Wish::kSimple) // 82A795D8, 82A796B8
        {
            if (ScriptObject& behaviour = Needed(m, thought, u"m_AssociatedBehaviour"); Status(m, behaviour) == kGoesOn)
                Finish(m, state, behaviour);
        }
        else if (wish == Wish::kConditional) // 82A79B20
            EndAll(m, state, thought), Finish(m, state, Needed(m, thought, u"m_InnerDesire"));
        if (wish != Wish::kNone)
            return true;
        const Entry entry = KindOf(m, thought);
        if (entry.IsMany()) // 82AB5268
            EndAll(m, state, thought);
        return entry.kind != Kind::kNone;
    }

    bool HoldsAsWanted(ScriptMachine& m, EngineState& state, ScriptObject& condition) { return Holds(m, state, condition) != Field<bool>(m, condition, u"m_Negated"); }
    bool IsWanted(ScriptMachine& m, ScriptObject& wish) { return Strength(m, wish) > 0.0f; }

    void DoWanted(ScriptMachine& m, EngineState& state, ScriptObject& wish)
    {
        if (WishOf(m, wish) == Wish::kConditional) // 82A798B0
            DoWanted(m, state, Needed(m, wish, u"m_InnerDesire"));
        else // 82A79618
            TakeTurn(m, state, Needed(m, wish, u"m_AssociatedBehaviour"));
    }

    void CommandAll(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        ScriptObject* const like = Field<ScriptObject*>(m, op, u"m_StateToCheck");
        if (!like || !Field<ScriptObject*>(m, op, u"m_CommandToExecute"))
            return;
        ScriptObject& condition = MakeThoughtLike(m, state, *like); // 82D05990
        ScriptObject& nothing = MakeThought(m, state, u"OurGameAI.AIBehaviourEmpty");
        ScriptObject& inner = MakeThought(m, state, u"OurGameAI.AIDesireSimple");
        Field<ScriptObject*>(m, inner, u"m_AssociatedBehaviour") = &nothing;
        ScriptObject& wish = *m.MakeObject(m.Program().Find(u"OurGameAI.AIDesireEnvelopeIsInState"), state.transient, {}, nullptr);
        Append(m, wish, u"m_MyStates", &condition);
        Field<ScriptObject*>(m, wish, u"m_InnerDesire") = &inner;
        ScriptObject* const info = WorldInfo(state);
        for (ScriptObject* one = info ? Field<ScriptObject*>(m, *info, u"PawnList") : nullptr; one; one = Field<ScriptObject*>(m, *one, u"NextPawn"))
        {
            ScriptObject* const orders = As(m, one, u"SHGame.SHPawn") ? TakesOrders(m, one) : nullptr;
            if (!orders)
                continue;
            JoinMind(m, wish, Field<ScriptObject*>(m, *orders, u"m_BrainWrapper"));
            ReplaceSettings(m, wish);
            BeginThought(m, state, wish);
            ReplaceSettings(m, wish);
            GoOnThinking(m, state, wish);
            if (IsWanted(m, wish))
            {
                ScriptObject& command = MakeThoughtLike(m, state, Needed(m, op, u"m_CommandToExecute")); // 82D03E48
                PassOrder(m, *orders, RequestFor(m, state, command, Field<uint8_t>(m, op, u"m_CommandPriority")));
            }
            Finish(m, state, wish);
            Field<ScriptObject*>(m, wish, u"m_BrainWrapper") = nullptr;
        }
    }

    bool WatchMind(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        ScriptObject*& watched = Field<ScriptObject*>(m, op, u"m_ActualPawn");
        ScriptObject*& wish = Field<ScriptObject*>(m, op, u"m_ActualDesire");
        ScriptObject* const target = Field<ScriptObject*>(m, op, u"m_Target");
        ScriptObject* const controller = As(m, target, u"Engine.Controller");
        ScriptObject* const person = As(m, controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : target, u"SHGame.SHPawn");
        const auto awake = [&](ScriptObject* orders) { // their mind, if it is
            ScriptObject* const mind = orders ? m.Use(Field<ScriptObject*>(m, *orders, u"m_BrainWrapper")) : nullptr;
            return mind && Status(m, *mind) == kAwake ? mind : nullptr;
        };
        const bool stops = HasImpulse(m, op, 1);
        bool is_new = false;
        ScriptObject* const before_them = TakesOrders(m, watched);
        if (person != watched || stops || !awake(before_them))
        {
            if (wish)
            {
                if (before_them)
                    Finish(m, state, The(m, wish));
                Field<ScriptObject*>(m, The(m, wish), u"m_BrainWrapper") = nullptr;
                wish = watched = nullptr;
            }
            if (stops)
                return true;
            if (ScriptObject* const mind = awake(TakesOrders(m, person)))
            {
                ScriptObject& like = Needed(m, op, u"m_DesireToCheck");
                ScriptObject& made = *m.MakeObject(like.type->id, state.transient, {}, &like);
                JoinMind(m, made, mind);
                ReplaceSettings(m, made);
                BeginThought(m, state, made);
                wish = &made, watched = person;
                is_new = true;
            }
        }
        if (!wish)
            return false;
        ScriptObject& now = The(m, wish);
        const bool before = IsWanted(m, now);
        ReplaceSettings(m, now);
        GoOnThinking(m, state, now);
        const bool after = IsWanted(m, now);
        if (after)
            DoWanted(m, state, now);
        for (int32_t* value : Named(Bools, m, op, u"Value"))
            *value = after;
        if (before != after || is_new)
            FireNamed(m, op, after ? u"Activated" : u"Terminated");
        return false;
    }
}
