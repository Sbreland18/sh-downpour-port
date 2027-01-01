// What the monsters with attacks of their own do for a command (mind_deeds.h): SHGameAI.SHAIServiceResources of each.

#include "ai_orders.h"
#include "conditions.h"
#include "hand_attacks.h"
#include "mind_deeds.h"
#include "scalar_math.h"
#include "world_checks.h"

#include <optional>
#include <tuple>
#include <utility>

namespace Native
{
    using namespace Steps;
    using namespace Minds;
    using namespace Deeds;

    namespace
    {
        struct Monster
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject &service, &command;
            ScriptName name{}; // what the command asks for

            bool Is(const char16_t* what) const { return name == m.NameFrom(what); }
            ScriptObject& Body() const { return The(m, Person(m, Field<ScriptObject*>(m, Mind{ m, service }.Bridge(), u"m_Pawn"))); }
            ScriptObject& Target() const { return Needed(m, command, u"m_Target"); }
            ScriptObject* Wrapped(ScriptObject* agent) const // who an agent stands for
            {
                ScriptObject* const one = As(m, agent, u"SHGameAI.AIAgentActor");
                return one ? As(m, Field<ScriptObject*>(m, *one, u"m_WrappedObject"), u"Engine.Actor") : nullptr;
            }
            ScriptObject& Simply(const char16_t* cls) const { return Make(m, state, cls); }
            ScriptObject& Attack(const char16_t* cls, bool own, const char16_t* which = nullptr, uint8_t kind = 0) const // at the command's target
            {
                ScriptObject& action = Make(m, state, cls, own ? &service : nullptr);
                if (ScriptObject* const one = As(m, &Target(), u"SHGameAI.AIAgentActor"))
                    Field<ScriptObject*>(m, action, u"m_Target") = Wrapped(one);
                Field<Vector>(m, action, u"m_TargetPosition") = PlaceOf(m, Target());
                if (which)
                    Field<uint8_t>(m, action, which) = kind;
                return action;
            }
            ScriptObject& Special(const char16_t* cls, uint8_t kind) const // a gesture towards somebody
            {
                ScriptObject& action = Simply(cls);
                Field<uint8_t>(m, action, u"m_ActionType") = kind;
                ScriptObject* const to = m.Use(Field<ScriptObject*>(m, command, u"m_Target"));
                Field<ScriptObject*>(m, action, u"m_Target") = to ? As(m, Field<ScriptObject*>(m, *to, u"m_WrappedObject"), u"Engine.Actor") : nullptr;
                return action;
            }
            ScriptObject* Otherwise() const { return DeedForAnybody(m, state, service, command); }
        };
        enum class Asks { Attack, Gesture, Pose, Other };
        struct Choice
        {
            const char16_t* name;
            uint8_t kind;
        };

        ScriptObject* Bogeyman(const Monster& b, Asks asks) // 82CE6DF0
        {
            if (asks != Asks::Attack)
                return b.Otherwise();
            for (const Choice& one : { Choice{ u"BogeymanAttackNormal", 0 }, { u"BogeymanAttackSwing", 1 }, { u"BogeymanAttackShockWave", 2 }, { u"BogeymanAttackHeal", 3 } })
                if (b.Is(one.name))
                {
                    ScriptObject& action = b.Attack(u"SHGame.BogeymanActionAttack", false, u"m_AttackType", one.kind);
                    const Vector to = PlaceOf(b.m, b.Target()), from = Field<Vector>(b.m, Needed(b.m, b.service, u"m_PosBody"), u"m_Act");
                    const Vector way{ to.x - from.x, to.y - from.y, to.z - from.z };
                    Field<Vector>(b.m, action, u"m_Direction") = UnitVector(way, MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)));
                    return &action;
                }
            return nullptr;
        }

        ScriptObject* Flirt(const Monster& b, Asks asks) // 82CE7138
        {
            if (asks == Asks::Attack)
                for (const Choice& one : { Choice{ u"GeneralCloseAttack", 4 }, { u"GeneralMediumAttack", 0 }, { u"FlirtFarAttackRunAndKick", 1 }, { u"FlirtFarAttackFlipAndKick", 0 }, { u"FlirtFarAttackRunAndJumpOver", 3 }, { u"FlirtFarAttackFlipAndJumpOver", 2 } })
                    if (b.Is(one.name))
                        return &b.Attack(u"SHGame.FlirtActionAttack", true, u"AttackType", one.kind);
            return b.Otherwise();
        }

        // 82A02428: how far up or down something blocks the way, as a part of it
        std::optional<float> Blocked(const Monster& b, ScriptObject& body, float up)
        {
            constexpr uint32_t kFlags = 8350;
            const Vector at = Field<Vector>(b.m, body, u"Location");
            Vector extent = ActorExtent(b.m, body);
            extent.z = 0.0f;
            for (const LineHit& hit : WorldHits(b.m, b.state, nullptr, at, { at.x, at.y, at.z + up }, extent, kFlags))
                if (!hit.actor || (Field<bool>(b.m, *b.m.Use(hit.actor), u"bBlockActors") && !Native::Is(b.m, *hit.actor, u"SHGame.SHPickup")))
                    return hit.time;
            return {};
        }

        ScriptObject* Miner(const Monster& b, Asks asks) // 82CE7378
        {
            constexpr const char16_t* kAttack = u"SHGame.MinerActionAttack";
            constexpr const char16_t* kKind = u"m_AttackType";
            constexpr float kHigh = 5000.0f, kDeep = 1000.0f, kLeast = 200.0f;
            ScriptMachine& m = b.m;
            if (asks == Asks::Attack)
            {
                ScriptObject& action = b.Attack(kAttack, false, kKind, 0); // made before he knows whether there is such an attack
                for (const Choice& one : { Choice{ u"MinerCloseAttackFast", 0 }, { u"MinerCloseAttackSlow", 1 }, { u"GeneralFarAttack", 2 } })
                    if (b.Is(one.name))
                        return Field<uint8_t>(m, action, kKind) = one.kind, &action;
                if (!b.Is(u"MinerAttackFromTheRoof"))
                    return nullptr;
                Field<ScriptObject*>(m, action, u"m_Target") = nullptr;
                const Vector way = Field<Vector>(m, Needed(m, b.service, u"m_DirHead"), u"m_Act"), from = Field<Vector>(m, Needed(m, b.service, u"m_PosHead"), u"m_Act");
                Field<Vector>(m, action, u"m_TargetPosition") = { way.x * 200.0f + from.x, from.y + way.y * 200.0f, from.z + way.z * 200.0f };
                return &action;
            }
            if (asks != Asks::Pose)
                return b.Otherwise();
            if (b.Is(u"Stand"))
                return &b.Simply(u"SHGame.PawnActionStand");
            if (b.Is(u"StandLow"))
                return &b.Simply(u"SHGame.PawnActionStandLow");
            if (b.Is(u"Crouch"))
                return &b.Simply(u"SHGame.PawnActionCrouch");
            if (const bool up = b.Is(u"JumpUp"); up || b.Is(u"JumpDown"))
            {
                ScriptObject& body = b.Body();
                const float most = up ? kHigh : kDeep;
                const std::optional<float> part = Blocked(b, body, up ? most : -most);
                if (!part || !(*part * most > kLeast))
                    return up ? Field<ScriptObject*>(m, b.service, u"m_ActionFail") : b.Otherwise();
                const float far = *part * most;
                Vector to = Field<Vector>(m, body, u"Location");
                to.z = up ? far + to.z : -far + to.z;
                ScriptObject& action = b.Simply(up ? u"SHGame.MinerActionJumpUp" : u"SHGame.MinerActionJumpDown");
                Field<Vector>(m, action, u"m_Destination") = to;
                return &action;
            }
            if (b.Is(u"GetOffThePawnIAmStandingOn"))
                if (ScriptObject* const below = Person(m, Field<ScriptObject*>(m, b.Body(), u"Base")))
                {
                    ScriptObject& action = b.Simply(kAttack);
                    Field<ScriptObject*>(m, action, u"m_Target") = below, Field<uint8_t>(m, action, kKind) = 3;
                    Field<Vector>(m, action, u"m_TargetPosition") = Field<Vector>(m, *below, u"Location");
                    return &action;
                }
            return b.Otherwise();
        }

        ScriptObject* Napier(const Monster& b, Asks asks) // 82CE7BD0
        {
            return asks == Asks::Gesture && b.Is(u"GenericScaredAnimation") ? &b.Special(u"SHGame.NapierActionSpecial", 0) : b.Otherwise();
        }

        ScriptObject* Prisoner(const Monster& b, Asks asks) // 82CED578
        {
            if (asks == Asks::Pose)
                for (const auto& [name, action] : { std::pair{ u"CombatPose", u"SHGame.PawnActionCombatStart" }, { u"NormalPose", u"SHGame.PawnActionNormalStart" }, { u"ChargePose", u"SHGame.PawnActionChargeStart" }, { u"Crouch", u"SHGame.PawnActionCrouch" } })
                    if (b.Is(name))
                        return &b.Simply(action);
            if ((asks == Asks::Pose || asks == Asks::Gesture) && b.Is(u"PrisonerGestureAfterAttack"))
                return &b.Simply(u"SHGame.PawnActionPlayGesture");
            return b.Otherwise();
        }

        ScriptObject* Screamer(const Monster& b, Asks asks) // 82CED800
        {
            constexpr const char16_t* kSpecial = u"SHGame.ScreamerActionSpecial";
            ScriptMachine& m = b.m;
            const auto special = [&](uint8_t kind) {
                ScriptObject& action = b.Simply(kSpecial);
                Field<uint8_t>(m, action, u"m_ActionType") = kind;
                return &action;
            };
            switch (asks)
            {
            case Asks::Attack:
                if (b.Is(u"ScreamerScream"))
                    return &b.Attack(u"SHGame.PawnActionAttackSpecial", true);
                if (const bool bites = b.Is(u"ScreamerMediumAttackWithBite"); bites || b.Is(u"ScreamerMediumAttack"))
                    return &b.Attack(u"SHGame.ScreamerActionAttack", true, u"m_AttackType", bites);
                if (b.Is(u"ScreamerBite")) // whoever holds still for it is hurt at once
                {
                    ScriptObject* const victim = Person(m, b.Wrapped(&b.Target()));
                    if (!victim)
                        return nullptr;
                    ScriptObject& news = b.Simply(u"SHGameAI.SHAIDamageInfo");
                    const Vector at = Field<Vector>(m, b.Body(), u"Location");
                    Inside(m, news, u"m_PawnDamageInfo").Get<Vector>(u"m_Location") = { at.x, at.y, at.z + 140.0f };
                    ScriptObject& request = MakeThought(m, b.state, u"SHGameAI.SHAIServiceRequestDamage");
                    Field<ScriptObject*>(m, request, u"m_DamageInfo") = &news;
                    if (ScriptObject* const decides = TakesOrders(m, victim))
                        PassOrder(m, *decides, request);
                    return nullptr;
                }
                if (b.Is(u"ScreamerJump"))
                    if (ScriptObject* const enemy = As(m, &b.Target(), u"SHGameAI.AIAgentPawn"))
                    {
                        ScriptObject& action = Make(m, b.state, u"SHGame.PawnActionStartCloseCombat", &b.service);
                        Field<ScriptObject*>(m, action, u"m_Enemy") = Person(m, Field<ScriptObject*>(m, *enemy, u"m_WrappedObject")), Field<bool>(m, action, u"m_AmIAnAttacker") = true;
                        return &action;
                    }
                break;
            case Asks::Gesture:
                if (const bool looks = b.Is(u"GenericLookAtEnemyAnimation"); looks || b.Is(u"GenericScaredAnimation"))
                    return &b.Special(kSpecial, looks ? 2 : 5);
                break;
            case Asks::Pose:
                if (const bool idles = b.Is(u"GenericIdleAnimation"); idles || b.Is(u"GenericLookAroundAnimation"))
                    return special(idles ? 0 : 1);
                break;
            default: break;
            }
            return b.Otherwise();
        }

        ScriptObject* ShadowDoll(const Monster& b, Asks asks) // 82CEDEE8
        {
            return asks == Asks::Pose && b.Is(u"ChangePose") ? &b.Simply(u"SHGame.ShadowActionSpecial") : b.Otherwise();
        }
    }

    bool Deeds::MonstersOwn(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& command, ScriptObject*& action)
    {
        struct Kind
        {
            const char16_t* service;
            ScriptObject* (*does)(const Monster&, Asks);
        };
        for (const auto& [kind, does] : { Kind{ u"SHGameAI.SHAIServiceResourcesBogeyman", Bogeyman }, { u"SHGameAI.SHAIServiceResourcesFlirt", Flirt }, { u"SHGameAI.SHAIServiceResourcesMiner", Miner }, { u"SHGameAI.SHAIServiceResourcesNapier", Napier },
                                          { u"SHGameAI.SHAIServiceResourcesPrisoner", Prisoner }, { u"SHGameAI.SHAIServiceResourcesScreamer", Screamer }, { u"SHGameAI.SHAIServiceResourcesShadowDoll", ShadowDoll } })
            if (IsJust(m, service, kind)) // Anne Marie, 82CE6D60, does nothing of her own
            {
                Monster who{ m, state, service, command };
                Asks asks = Asks::Other;
                for (const auto& [cls, name, what] : { std::tuple{ u"SHGameAI.SHAICommandAttack", u"m_Weapon", Asks::Attack }, { u"SHGameAI.SHAICommandGesture", u"m_AnimName", Asks::Gesture }, { u"SHGameAI.SHAICommandBodyAnim", u"m_AnimID", Asks::Pose } })
                    if (asks == Asks::Other && Is(m, command, cls)) // an attack is also a movement
                        who.name = Field<ScriptName>(m, command, name), asks = what;
                action = does(who, asks);
                return true;
            }
        return false;
    }
}
