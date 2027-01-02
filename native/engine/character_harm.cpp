// SHGame.AnimStateDamage: a character that is hit, falls to the ground and stands up again.
#include "character_parts.h"

#include "ai_orders.h"
#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "character_states.h"
#include "components.h"
#include "player_camera.h"
#include "player_turn.h"
#include "ragdolls.h"
#include "scalar_math.h"
#include "weapon_animations.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kLies = 11; // the state of a person
        constexpr int32_t kStrongest = 5, kSuperstrong = 3, kStrong = 2;
        constexpr double kUnit = 1.0;
        constexpr float kTiny = 0x1.5798eep-27f;

        bool& Over(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bDamageFinished"); }
        ScriptObject* HarmOf(ScriptMachine& m, ScriptObject* action) { return As(m, action, u"SHGame.PawnActionDamage"); }
        Members About(ScriptMachine& m, ScriptObject& action) { return Inside(m, action, u"m_PawnDamageInfo"); }

        // 82BCD9A8: how strong a blow looks, 0 to 5
        int32_t Strength(ScriptMachine& m, const Members& blow)
        {
            ScriptObject* const cls = blow.Get<ScriptObject*>(u"m_DamageType");
            ScriptObject* const kind = cls ? As(m, m.DefaultObject(cls), u"SHGame.SHDamageType") : nullptr;
            const int32_t of_kind = kind ? Field<int32_t>(m, *kind, u"HitReaction") : -1, reaction = of_kind >= 0 ? of_kind : blow.Get<int32_t>(u"m_Reaction");
            return std::clamp(reaction, 0, kStrongest);
        }

        // 82BCEF50: the animation for a blow, by its strength and where it comes from. -1 if there is none.
        int32_t ByDirection(ScriptMachine& m, ScriptObject& person, ScriptObject& action, ScriptObject& tree, int32_t strength)
        {
            static constexpr const char16_t* kFrontLeft[] = { u"Hit Front From Left Soft", u"Hit Front From Left Medium", u"Hit Front From Left Strong", u"Hit Front From Left Superstrong", u"Hit Front From Left Boss1", u"Hit Front From Left Boss2" };
            static constexpr const char16_t* kFrontRight[] = { u"Hit Front From Right Soft", u"Hit Front From Right Medium", u"Hit Front From Right Strong", u"Hit Front From Right Superstrong", u"Hit Front From Right Boss1", u"Hit Front From Right Boss2" };
            static constexpr const char16_t* kBackLeft[] = { u"Hit Back From Left Soft", u"Hit Back From Left Medium", u"Hit Back From Left Strong", u"Hit Back From Left Superstrong", u"Hit Back From Left Boss1", u"Hit Back From Left Boss2" };
            static constexpr const char16_t* kBackRight[] = { u"Hit Back From Right Soft", u"Hit Back From Right Medium", u"Hit Back From Right Strong", u"Hit Back From Right Superstrong", u"Hit Back From Right Boss1", u"Hit Back From Right Boss2" };
            constexpr uint8_t kFromLeftHand = 3; // of an attack

            const auto at = ActorToWorld(m, person).m;
            const Members blow = About(m, action);
            ScriptObject* const who = blow.Get<ScriptObject*>(u"m_Instigator");
            const Vector from = who ? Field<Vector>(m, *who, u"Location") : blow.Get<Vector>(u"m_Location");
            Vector way{ from.x - at[3][0], from.y - at[3][1], from.z - at[3][2] };
            if (const float square = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)); square != 1.0f)
            {
                const float by = square < kTiny ? 0.0f : float(kUnit / std::sqrt(double(square)));
                way = { by * way.x, way.y * by, way.z * by };
            }
            const float ahead = MulAdd(at[0][0], way.x, MulAdd(at[0][2], way.z, at[0][1] * way.y)), right = MulAdd(at[1][0], way.x, MulAdd(at[1][2], way.z, at[1][1] * way.y));
            const bool other = blow.Get<uint8_t>(u"m_AttackType") == kFromLeftHand;
            const char16_t* const* const all[] = { kFrontLeft, kFrontRight, kBackLeft, kBackRight };
            const char16_t* const* const names = all[SideOfBlow(ahead, right, other)];
            return ChildNamed(m, tree, Named(m, names[strength == -1 ? Strength(m, blow) : strength]), false);
        }

        // 82BCDA30, 82BCFCB0: whether the ground around somebody is so even that they can lie there
        bool HasRoomToLie(ScriptMachine& m, EngineState& engine, ScriptObject& person)
        {
            constexpr float kDepth = 150.0f;
            ScriptObject& body = *Field<ScriptObject*>(m, person, u"CylinderComponent");
            const float radius = Field<float>(m, body, u"CollisionRadius") - 1.0f;
            const Vector place = Field<Vector>(m, person, u"Location");
            const auto axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, person, u"Rotation"), {}).m;
            std::array<Vector, 5> ground{ Vector{}, { radius, 0, 0 }, { -radius, 0, 0 }, { 0, radius, 0 }, { 0, -radius, 0 } };
            for (Vector& one : ground)
            {
                const auto along = [&](size_t i) { return MulAdd(axes[3][i], 0.0f, MulAdd(axes[0][i], one.x, MulAdd(axes[2][i], one.z, axes[1][i] * one.y))); };
                const Vector from{ place.x + along(0), place.y + along(1), place.z + along(2) };
                one = { from.x, from.y, from.z - (Field<float>(m, body, u"CollisionHeight") + kDepth) };
                for (const LineHit& hit : WorldHits(m, engine, &person, from, one, {}, 8351)) // 82BD9820
                    if (!hit.actor || Stops(m, engine, person, *hit.actor, hit.component))
                    {
                        one = hit.location;
                        break;
                    }
            }
            const float least = float(Cos(0x1.65718482fd4fp-2)); // 20 degrees
            const auto scaled = [](const Vector& v, float square) {
                if (square == 1.0f)
                    return v;
                const float by = square < kTiny ? 0.0f : float(kUnit / std::sqrt(double(square)));
                return Vector{ by * v.x, v.y * by, v.z * by };
            };
            for (size_t i = 1; i < ground.size(); i++)
            {
                Vector way{ ground[i].x - ground[0].x, ground[i].y - ground[0].y, ground[i].z - ground[0].z };
                way = scaled(way, MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)));
                Vector side{ way.z * 0.0f - way.y, way.x - way.z * 0.0f, MulSub(way.y, 0.0f, way.x * 0.0f) };
                side = scaled(side, MulAdd(side.x, side.x, MulAdd(side.z, side.z, side.y * side.y)));
                if (MulSub(side.y, way.x, way.y * side.x) < least)
                    return false;
            }
            return true;
        }

        // The next of the numbers by which blows are chosen: 30 that are thought up when the game starts, 82BC2FD0, one after the other
        int32_t NextStrike(ScriptMachine& m, EngineState& engine)
        {
            std::vector<int32_t>& order = engine.strikes.order;
            const bool thinks = order.empty();
            while (thinks && order.size() < 30)
            {
                const auto any = [&] { return int32_t(float(m.random.Next()) * 0x1.200240p-12f); }; // 0 to 9
                int32_t one = any();
                for (int32_t tries = 5; !order.empty() && one == order.back() && tries; tries--)
                    one = any();
                order.push_back(one);
            }
            int32_t& now = engine.strikes.now;
            const int32_t one = order.at(size_t(now));
            now = (now + 1) % int32_t(order.size());
            return one;
        }

        ScriptObject* PlayerOf(ScriptMachine& m, ScriptObject& person) { return As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController"); }

        bool BeginHarm(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCF3B0
        {
            constexpr uint8_t kOnWalls = 8, kWalking = 1;
            const Whose who = WhoseIs(m, state);
            if (!who)
                return false;
            ScriptObject &person = *who.person, *const tree = Field<ScriptObject*>(m, state, u"DamageTreeNode") = BranchNamed(m, *who.stage, Field<ScriptName>(m, state, u"m_Name"));
            if (!tree)
                return false;
            const bool player = PlayerOf(m, person) != nullptr;
            for (const char16_t* flag : { u"bCollideWorld", u"bCollideActors", u"bBlockActors" })
                Field<bool>(m, person, flag) = true;
            if (Field<uint8_t>(m, person, u"Physics") != kOnWalls)
                SetPhysics(m, engine, person, kWalking, Field<ScriptObject*>(m, person, u"Base"), { 0, 0, 1 });
            ScriptObject* const action = HarmOf(m, ActionOf(m, *who.stage));
            if (!action)
                return false;
            const Members blow = About(m, *action);

            // An animation of its own
            if (const ScriptName own = blow.Get<ScriptName>(u"m_Animation"); own != ScriptName{})
            {
                const int32_t child = ChildNamed(m, *tree, Named(m, u"Custom"), false);
                if (ScriptObject* node = FirstSequence(m, *tree, child))
                {
                    ScriptObject* set = blow.Get<ScriptObject*>(u"m_AnimSet");
                    ScriptArray sets;
                    sets.data = reinterpret_cast<std::byte*>(&set), sets.count = 1;
                    SetSequenceFrom(m, engine, *node, own, set ? &sets : nullptr);
                    if (Field<ScriptObject*>(m, *node, u"AnimSeq"))
                    {
                        PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
                        return true;
                    }
                }
            }
            const auto show = [&](int32_t child) -> ScriptObject* {
                ScriptObject* const node = child != -1 ? ChooseOne(m, engine, state, *tree, child, Choice::Harm) : nullptr;
                if (node)
                {
                    PlayOnBranch(m, engine, *tree, child, 0.1f, false, false, false);
                    PlayAnimation(m, engine, *node, false, Field<float>(m, *node, u"Rate"), 0.0f);
                }
                return node;
            };
            if (blow.Get<bool>(u"m_Blocked"))
                return show(ChildNamed(m, *tree, Named(m, blow.Get<int32_t>(u"m_Reaction") ? u"BlockedPartial" : u"BlockedFull"), false)) != nullptr;

            const int32_t strength = Strength(m, blow);
            int32_t instead = -1;
            if (!player && !Field<bool>(m, state, u"bDoNotCheckKnockdown") && strength == kSuperstrong && !HasRoomToLie(m, engine, person))
            {
                if (Field<bool>(m, *action, u"bPermanentKnockDown"))
                {
                    DieLying(m, engine, state, person, action);
                    Field<bool>(m, *action, u"bHasBeenHandled") = true;
                    return false;
                }
                instead = kStrong;
            }
            ScriptObject* const node = show(ByDirection(m, person, *action, *tree, instead));
            if (!node)
                return false;
            if (ScriptObject* controller = As(m, Field<ScriptObject*>(m, person, u"Controller"), u"SHGame.SHPlayerController"))
                if (ScriptObject* camera = As(m, Field<ScriptObject*>(m, *controller, u"PlayerCamera"), u"SHGame.SHPlayerCamera"))
                    ShakeCamera(m, engine, *camera, blow.Get<int32_t>(u"m_Damage"));
            if (ScriptObject* other = As(m, blow.Get<ScriptObject*>(u"m_Instigator"), u"SHGame.SHPawn"))
            {
                if (Field<bool>(m, person, u"bAfterHitInDamage")) // it lasts a moment
                {
                    Field<bool>(m, state, u"bAfterHit") = true;
                    for (const char16_t* one : { u"AfterHitAnimRate", u"AfterHitAnimRateHoldTime", u"AfterHitAnimRateRecoveryTime" })
                        Field<float>(m, state, one) = Field<float>(m, *other, one);
                    Field<float>(m, *node, u"Rate") = Field<float>(m, *other, u"AfterHitAnimRate");
                }
                // They may turn to who hit them, or away.
                const bool to = !(ToldAt(m, *node, 14, -1.0f) < 0.0f);
                if (to || !(ToldAt(m, *node, 15, -1.0f) < 0.0f))
                {
                    Field<bool>(m, state, u"bRotatePawn") = true;
                    const Vector &a = Field<Vector>(m, to ? *other : person, u"Location"), &b = Field<Vector>(m, to ? person : *other, u"Location");
                    const float x = a.x - b.x, y = a.y - b.y, square = MulAdd(y, y, x * x), by = square == 1.0f ? 1.0f : square < kTiny ? 0.0f : float(kUnit / std::sqrt(double(square)));
                    Field<Vector>(m, state, u"RotateDirection") = { by * x, y * by, 0.0f };
                }
            }
            Field<bool>(m, state, u"bKnockdownSequence") = !player && strength == kSuperstrong && instead == -1;
            Field<bool>(m, state, u"bInKnockdown") = false;
            return true;
        }

        // The child of the branch that shows, if that is the branch that its stage went to last, or -1
        int32_t Showing(ScriptMachine& m, ScriptObject& tree)
        {
            ScriptObject* const stage = StageAbove(m, tree);
            return stage && LastBranch(m, *stage) == &tree ? Field<int32_t>(m, tree, u"ActiveChildIndex") : -1;
        }
        bool IsOneOf(ScriptMachine& m, ScriptObject& tree, int32_t child, std::initializer_list<const char16_t*> names)
        {
            const Children children(m, tree);
            return child >= 0 && child < children.Count() && std::ranges::any_of(names, [&](const char16_t* name) { return InList(m, tree, u"Children", Field<ScriptArray>(m, tree, u"Children"), child).Get<ScriptName>(u"Name") == Named(m, name); });
        }
        ScriptObject& TreeOf(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const tree = Field<ScriptObject*>(m, state, u"DamageTreeNode");
            return tree ? *tree : throw ScriptError("somebody who is hit without animations for it");
        }
    }

    size_t SideOfBlow(float ahead, float right, bool from_left_hand)
    {
        constexpr size_t kFrontLeft = 0, kFrontRight = 1, kBackLeft = 2, kBackRight = 3;
        if (right > 0.0f && right > std::fabs(ahead))
            return from_left_hand ? kFrontRight : kBackRight;
        if (right < 0.0f && -right > std::fabs(ahead))
            return from_left_hand ? kBackLeft : kFrontLeft;
        if (ahead > 0.0f)
            return from_left_hand ? kFrontRight : kFrontLeft;
        return from_left_hand ? kBackRight : kBackLeft;
    }

    bool TurnTowards(ScriptMachine& m, EngineState& engine, ScriptObject& person, const Vector& to, float seconds, bool ahead_first)
    {
        const auto at = ActorToWorld(m, person).m;
        const float angle = float(Atan2(MulAdd(to.z, at[1][2], MulAdd(to.x, at[1][0], to.y * at[1][1])), MulAdd(to.x, at[0][0], MulAdd(to.y, at[0][1], to.z * at[0][2]))));
        const float time = float(double(std::fabs(angle) * 0.3f) * 0x1.45f306dc9c883p-2); // half a turn in 0.3 seconds
        if (!(seconds < time))
            return TurnTo(m, engine, person, ToRotator(to)), true;
        const float part = seconds / time * angle, y = float(Sin(part)), x = float(Cos(part));
        const auto along = [&](size_t i) {
            const float flat = ahead_first ? MulAdd(at[1][i], y, MulAdd(at[0][i], x, at[2][i] * 0.0f)) : MulAdd(at[0][i], x, MulAdd(at[2][i], 0.0f, at[1][i] * y));
            return MulAdd(at[3][i], 0.0f, flat);
        };
        TurnTo(m, engine, person, ToRotator({ along(0), along(1), along(2) }));
        return false;
    }

    ScriptObject* ChooseOne(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, int32_t child, Choice how)
    {
        if (child < 0 || child >= Children(m, tree).Count())
            return nullptr;
        const ScriptArray& infos = Field<ScriptArray>(m, tree, u"SubTreeInfos");
        const float seconds = child < infos.count ? InList(m, tree, u"SubTreeInfos", infos, child).Get<float>(u"BlendTime") : 0.1f;
        const std::vector<ScriptObject*> all = SequencesBelow(m, tree, child);
        if (all.empty())
            return nullptr;
        const int32_t count = int32_t(all.size()), first = (how == Choice::Harm ? m.random.Next() : NextStrike(m, engine)) % count;
        int32_t* const last_child = how == Choice::AnyStrike ? nullptr : &Field<int32_t>(m, state, how == Choice::Harm ? u"PrevLinkIndex" : u"PrevAttackLinkIndex");
        int32_t &last_node = Field<int32_t>(m, state, u"PrevSeqNodeIndex"), index = 0;
        ScriptObject* chosen = nullptr;
        for (int32_t i = 0; i < count; i++)
        {
            const int32_t at = (first + i) % count;
            ScriptObject& one = *all[size_t(at)];
            if (!Field<ScriptObject*>(m, one, u"AnimSeq"))
                SetSequence(m, engine, one, Field<ScriptName>(m, one, u"AnimSeqName"));
            if (Field<ScriptObject*>(m, one, u"AnimSeq"))
                chosen = &one, index = at;
            if (chosen && ((last_child && *last_child != child) || last_node != index))
                break;
        }
        if (!chosen)
            return nullptr;
        for (ScriptObject *node = chosen, *above = FirstAbove(m, *node); above && above != &tree; node = above, above = FirstAbove(m, *node))
        {
            if (!Is(m, *above, u"Engine.AnimNodeBlendList") || m.Program().Path(above->type->id) != u"Engine.AnimNodeBlendList")
                return nullptr;
            const Children children(m, *above);
            for (int32_t i = 0; i < children.Count(); i++)
                if (children.Node(i) == node)
                {
                    ChooseChild(m, engine, *above, i, seconds);
                    break;
                }
        }
        if (last_child)
            *last_child = child;
        last_node = index;
        return chosen;
    }

    void EnterDamage(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCE130
    {
        Over(m, state) = true;
        for (const char16_t* one : { u"bRotatePawn", u"bAfterHit", u"bKnockdownSequence", u"bInKnockdown", u"bPawnKilled" })
            Field<bool>(m, state, one) = false;
        Field<ScriptObject*>(m, state, u"Attacker") = nullptr;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const action = who ? HarmOf(m, ActionOf(m, *who.stage)) : nullptr;
        if (!action || Field<bool>(m, *action, u"bKill"))
            return;
        if (!StageAbove(m, *who.stage))
        {
            if (!BeginHarm(m, engine, state))
                return;
            Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 1, Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 3; // they go where the animation goes
            StopLooking(m, *who.mesh);
            SetLeftHand(m, *who.mesh, false, false);
        }
        else
        {
            ScriptObject* const tree = BranchNamed(m, *who.stage, Named(m, u"Damage"));
            const int32_t child = tree ? ByDirection(m, *who.person, *action, *tree, -1) : -1;
            if (child == -1)
                return;
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
        }
        Field<bool>(m, *action, u"bHasBeenHandled") = true;
        Over(m, state) = false;
    }

    void TickDamage(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BCDE88
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        if (bool& slowed = Field<bool>(m, state, u"bAfterHit"))
        {
            float &rate = Field<float>(m, state, u"AfterHitAnimRate"), &holds = Field<float>(m, state, u"AfterHitAnimRateHoldTime"), &left = Field<float>(m, state, u"AfterHitAnimRateRecoveryTime");
            bool waits = false;
            if (holds > 0.0f)
            {
                holds = holds - seconds;
                waits = holds > 0.0f;
                if (!waits)
                    left = holds + left, holds = 0.0f;
            }
            if (!waits)
            {
                if (seconds < left)
                    rate = MulAdd(seconds / left, 1.0f - rate, rate), left = left - seconds;
                else
                    rate = 1.0f, left = 0.0f, slowed = false;
            }
            ScriptObject& tree = TreeOf(m, state);
            SetRate(m, tree, Showing(m, tree), rate);
        }
        if (bool& turns = Field<bool>(m, state, u"bRotatePawn"); turns && TurnTowards(m, engine, *who.person, Field<Vector>(m, state, u"RotateDirection"), seconds, false))
            turns = false;
    }

    void LeaveDamage(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BCE2E0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        if (ScriptObject* action = ActionOf(m, *who.stage))
            Finish(m, action);
        if (StageAbove(m, *who.stage))
        {
            FadeStage(m, *who.stage, 0.1f);
            ActionOf(m, *who.stage) = nullptr;
            return;
        }
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 2, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
        if (ScriptObject* other = Field<ScriptObject*>(m, state, u"Attacker"))
            StopIgnoring(m, *who.mesh, *other);
        if (Is(m, *who.person, u"SHGame.SHPawn"))
            SetPawnState(m, *who.person, kLies, false, nullptr);
        SetLeftHand(m, *who.mesh, true, false);
    }

    void DamageHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BCE408
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Field<ScriptName>(m, state, u"m_Name")))
            return;
        const int32_t child = ChildOf(m, branch, node);
        if (IsOneOf(m, branch, child, { u"HitOnGroundFront", u"HitOnGroundBack" }))
        {
            PlayChild(m, engine, branch, IsOneOf(m, branch, child, { u"HitOnGroundFront" }) ? u"FinishedFront" : u"FinishedBack", 0.5f, true);
            if (ScriptObject* action = ActionOf(m, stage))
                Finish(m, action);
            return;
        }
        ScriptObject* const sequence = As(m, &node, u"Engine.AnimNodeSequence");
        if (Field<bool>(m, state, u"bKnockdownSequence") && sequence && !(ToldAt(m, *sequence, 8, -1.0f) < 0.0f))
        {
            ScriptObject* const person = As(m, WhoseIs(m, state, u"Engine.Actor").person, u"SHGame.SHPawn");
            PlayChild(m, engine, branch, IsOneOf(m, branch, child, { u"Hit Front From Left Superstrong", u"Hit Front From Right Superstrong" }) ? u"FinishedFront" : u"FinishedBack", 0.3f, true);
            if (!person)
                throw ScriptError("nobody is knocked down");
            Field<bool>(m, *person, u"bBlockActors") = false;
            LieDown(m, engine, *person);
            Field<bool>(m, state, u"bInKnockdown") = true;
            return;
        }
        if (const int32_t shows = Showing(m, branch); shows >= 0 && shows < Children(m, branch).Count()) // function 488, 82A9E808
            if (const auto all = NodesBelow(m, Children(m, branch).Node(shows)); std::ranges::find(all, &node) != all.end())
            {
                Over(m, state) = true;
                return;
            }
        if (IsOneOf(m, branch, child, { u"Death" }))
        {
            if (ScriptObject* mesh = TitleMesh(m, Field<ScriptObject*>(m, stage, u"SkelComponent")))
                LoosenDoll(m, engine, *mesh);
            Over(m, state) = false;
        }
    }

    bool DamageTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* given) // 82BCE908
    {
        if (!given)
            throw ScriptError("somebody who is hit is asked to do nothing");
        ScriptObject &action = *given, &stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
        const bool lies = Field<bool>(m, state, u"bInKnockdown");
        const auto on_the_back = [&](ScriptObject& tree) { return IsOneOf(m, tree, Showing(m, tree), { u"Hit Front From Left Superstrong", u"Hit Front From Right Superstrong", u"FinishedFront" }); };
        const auto goes_on = [&] {
            Finish(m, ActionOf(m, stage));
            Begin(m, stage, action);
        };
        if (is(u"SHGame.PawnActionDamage"))
        {
            if (lies)
            {
                goes_on();
                ScriptObject& tree = TreeOf(m, state);
                PlayChild(m, engine, tree, on_the_back(tree) ? u"HitOnGroundFront" : u"HitOnGroundBack", 0.1f, false);
                Field<bool>(m, action, u"bHasBeenHandled") = true;
                return true;
            }
            if (Field<bool>(m, state, u"bKnockdownSequence"))
                return Finish(m, &action), true;
            const ScriptArray& queue = Field<ScriptArray>(m, stage, u"m_ActionQueue");
            for (int32_t i = 0; i < queue.count; i++) // an attack that is going to come, whatever happens
                if (ScriptObject* attack = As(m, At(queue, i), u"SHGame.PawnActionAttackName"); attack && !Field<bool>(m, *attack, u"m_BreakableByDamage"))
                    return false;
            goes_on();
            EnterDamage(m, engine, state);
            return true;
        }
        if (is(u"SHGame.PawnActionStandUp"))
        {
            if (!lies)
                return Finish(m, &action, false), true;
            ScriptObject& tree = TreeOf(m, state);
            PlayChild(m, engine, tree, on_the_back(tree) ? u"StandUpFront" : u"StandUpBack", 0.1f, false);
            ScriptObject* const person = WhoseIs(m, state).person;
            if (!person)
                throw ScriptError("nobody stands up");
            SetPawnState(m, *person, kLies, false, nullptr);
            Field<bool>(m, *person, u"bBlockActors") = true;
            Field<bool>(m, state, u"bInKnockdown") = false;
            goes_on();
            return true;
        }
        if (is(u"SHGame.PawnActionStartCloseCombat") || is(u"SHGame.PawnActionActionPointUse"))
        {
            Over(m, state) = true;
            return false;
        }
        if (is(u"SHGame.PawnActionSetLocomotionStyle"))
        {
            ScriptObject* const mesh = TitleMesh(m, Field<ScriptObject*>(m, stage, u"SkelComponent"));
            if (!mesh)
                return false;
            SetStyle(m, engine, *mesh, Field<ScriptObject*>(m, action, u"Style"));
            return Finish(m, &action), true;
        }
        const bool fails = is(u"SHGame.PawnActionPushStart") || (is(u"SHGame.PawnActionAttackName") ? Field<bool>(m, action, u"m_BreakableByDamage") : is(u"SHGame.PawnActionAttackStandard"));
        if (fails)
            Finish(m, &action, false);
        return fails;
    }

    uint32_t DamageForbids(ScriptMachine& m, ScriptObject& state) // 82BD02A8
    {
        const bool out = Field<bool>(m, state, u"bPawnKilled") && Field<bool>(m, state, u"bKnockdownSequence") && !Field<bool>(m, state, u"bInKnockdown");
        return (Over(m, state) ? 1 : 513) | (out ? 16 : 0);
    }

    bool DamageMayBegin(ScriptMachine& m, ScriptObject& state) // 82BCE838
    {
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        if (!StageAbove(m, *stage))
            return true;
        // With a part of the body only while the whole of it attacks
        ScriptObject* const mesh = Field<ScriptObject*>(m, *stage, u"SkelComponent");
        ScriptObject* const first = mesh ? FirstStage(m, *mesh) : nullptr;
        ScriptObject* const attack = first ? As(m, Field<ScriptObject*>(m, *first, u"m_TransitionState"), u"SHGame.AnimStateAttack") : nullptr;
        return attack && !Field<bool>(m, *attack, u"bAttackFinished");
    }

    // What a person holds to ward off a blow
    static ScriptObject* Wards(ScriptMachine& m, ScriptObject& person)
    {
        ScriptObject* const hands = Field<ScriptObject*>(m, person, u"m_InventoryController");
        if (!hands)
            return nullptr;
        const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints");
        const auto weapon = [&](int32_t i) { return i < points.count ? InList(m, *hands, u"m_AttachPoints", points, i).Get<ScriptObject*>(u"m_Weapon") : nullptr; };
        ScriptObject* const held = weapon(0);
        return held || !Is(m, person, u"SHGame.SHPlayerPawn") ? held : weapon(2); // function 1460, 82C3A080: the bare hands
    }

    void HurtPerson(ScriptMachine& m, EngineState& engine, ScriptObject& person, const std::function<void(const Members&)>& tell)
    {
        enum Blow : uint8_t { kFromRight = 3, kFromLeft = 4 }; // m_AttackType
        ScriptObject* const decides = TakesOrders(m, Field<ScriptObject*>(m, person, u"Controller"));
        if (!decides)
            return;
        ScriptObject& news = *m.MakeObject(m.Program().Find(u"SHGameAI.SHAIDamageInfo"), engine.transient, {}, nullptr);
        const Members harm = Inside(m, news, u"m_PawnDamageInfo");
        tell(harm);

        ScriptObject* const by = As(m, harm.Get<ScriptObject*>(u"m_Instigator"), u"Engine.Actor"); // not only a person
        uint8_t& kind = harm.Get<uint8_t>(u"m_AttackType");
        harm.Get<uint8_t>(u"m_OriginalAttackType") = kind;
        if (by && kind != kFromRight && kind != kFromLeft) // nobody has said yet from which side
        {
            const Vector from = Field<Vector>(m, *by, u"Location"), at = Field<Vector>(m, person, u"Location");
            const Vector way = FlatUnit({ from.x - at.x, from.y - at.y, from.z - at.z });
            const auto right = Matrix::FromRotationAndOrigin(Field<Rotator>(m, person, u"Rotation"), {}).m[1];
            kind = MulAdd(right[0], way.x, MulAdd(right[2], way.z, right[1] * way.y)) > 0.0f ? kFromRight : kFromLeft;
        }

        ScriptObject*& type = harm.Get<ScriptObject*>(u"m_DamageType");
        bool& blocked = harm.Get<bool>(u"m_Blocked");
        if (ScriptObject* const like = blocked && type ? As(m, m.DefaultObject(type), u"SHGame.SHDamageType") : nullptr)
        {
            blocked = false;
            if (ScriptObject* const weapon = Field<bool>(m, *like, u"CanBeBlocked") ? Wards(m, person) : nullptr)
            {
                ScriptObject* const spec = Field<ScriptObject*>(m, *weapon, u"m_WeaponSpec");
                if (!spec)
                    throw ScriptError("a weapon that nothing is known of");
                const Members block = Inside(m, *spec, u"m_15Block");
                float rest = 1.0f - block.Get<float>(u"m_Reduction");
                rest = rest < 0.0f ? 0.0f : rest < 1.0f ? rest : 1.0f;
                int32_t& points = harm.Get<int32_t>(u"m_Damage");
                points = WholeNumber(float(std::floor(double(MulAdd(float(points), rest, 0.5f)))));
                harm.Get<int32_t>(u"m_Reaction") = block.Get<uint8_t>(u"m_Quality") != 1;
                harm.Get<int32_t>(u"m_WearOut") = block.Get<int32_t>(u"m_WearOut");
                type = nullptr, blocked = true;
            }
        }
        ScriptObject& request = *m.MakeObject(m.Program().Find(u"SHGameAI.SHAIServiceRequestDamage"), engine.transient, {}, nullptr);
        Field<ScriptObject*>(m, request, u"m_DamageInfo") = &news;
        PassOrder(m, *decides, request);
    }

    bool FlinchInPassing(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action)
    {
        ScriptObject* const harm = HarmOf(m, action);
        if (!harm || Field<bool>(m, *harm, u"bHasBeenHandled"))
            return false;
        const Whose who = WhoseIs(m, state);
        if (!who)
            return false;
        ScriptObject* tree = nullptr;
        const ScriptArray& all = Field<ScriptArray>(m, state, u"PawnStateSubTrees");
        for (int32_t i = 0; i < all.count && !tree; i++)
            if (const Members one = InList(m, state, u"PawnStateSubTrees", all, i); HasPawnState(m, *who.person, one.Get<uint8_t>(u"PawnState")))
                tree = BranchNamed(m, *who.stage, one.Get<ScriptName>(u"SubTreeName"));
        if (!tree)
        {
            Finish(m, harm);
            return false;
        }
        Field<bool>(m, *harm, u"bHasBeenHandled") = true;
        if (const int32_t child = ByDirection(m, *who.person, *harm, *tree, -1); child != -1)
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
        Finish(m, harm);
        return true;
    }

    bool MinerFlinches(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action)
    {
        constexpr std::pair<uint8_t, const char16_t*> kPoses[] = { { 19, u"Stand" }, { 21, u"Crouch" }, { 22, u"Crawl" } };
        ScriptObject* const harm = HarmOf(m, action);
        const Whose who = WhoseIs(m, state);
        if (!harm || Field<bool>(m, *harm, u"bHasBeenHandled") || !who)
            return false;
        ScriptObject* tree = nullptr;
        for (const auto& [pose, name] : kPoses)
            if (HasPawnState(m, *who.person, pose))
                tree = BranchNamed(m, *who.stage, Named(m, name));
        if (!tree)
            return false;
        Field<bool>(m, *harm, u"bHasBeenHandled") = true;
        if (const int32_t child = ByDirection(m, *who.person, *harm, *tree, -1); child != -1)
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
        Finish(m, action);
        return true;
    }

    void DamageHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state)
    {
        if (!Field<bool>(m, state, u"bKnockdownSequence") || Field<bool>(m, state, u"bDoNotCheckKnockdown"))
            return;
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody falls down");
        if (!HasRoomToLie(m, engine, *who.person))
            DieLying(m, engine, state, *who.person, HarmOf(m, ActionOf(m, *who.stage)));
    }
}
