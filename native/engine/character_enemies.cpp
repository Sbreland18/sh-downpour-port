// The blows of enemies that have no way of their own (SHGame.AnimStateAttackNPC) and those of screamers, who also jump at somebody or hold on to them (AnimStateAttackScreamer):
// 82BC8EB0 to 82BCB6A8.
#include "monster_parts.h"

#include "animation_nodes.h"
#include "animations.h"
#include "components.h"
#include "player_camera.h"
#include "player_turn.h"
#include "weapon_animations.h"
#include "world_checks.h"

namespace Native::Persons
{
    using namespace Monsters;
    namespace
    {
        enum ScreamersPart : uint8_t // InternalState
        {
            kPlain,
            kJumps,    // with a blow
            kPullsOut, // somebody out of where they hide
            kGrabs,
        };
        constexpr uint32_t kHeldOut = 2; // a state of whoever was struck

        bool& Over(ScriptMachine& m, ScriptObject& state) { return Flag(m, state, u"bAttackFinished"); }
        bool IsScreamer(ScriptMachine& m, ScriptObject& state) { return Is(m, state, u"SHGame.AnimStateAttackScreamer"); }
        ScriptObject*& NodeOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"ActiveSequenceNode"); }
        void Show(ScriptMachine& m, const Whose& who)
        {
            if (ScriptObject* mesh = TitleMesh(m, who.mesh))
                StopLooking(m, *mesh);
        }

        // ---- Directions ----

        // Function 428, 82BC9E70: along the ground, to where the blow goes
        Vector DirectionOfBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            const Whose who = WhoseIs(m, state, u"Engine.Actor");
            if (!who)
                throw ScriptError("nobody strikes");
            if (ScriptObject* attack = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionAttack"))
            {
                Vector way = Towards(m, engine, *who.person, *attack);
                const float square = MulAdd(way.y, way.y, way.x * way.x);
                if (square == 1.0f)
                    way.z = way.z == 0.0f ? way.z : 0.0f;
                else if (square < kTinyPlain)
                    way = {};
                else
                {
                    const float by = float(1.0 / std::sqrt(double(square)));
                    way = { by * way.x, way.y * by, 0.0f };
                }
                if (!(std::fabs(way.x) < 0.0001f) || !(std::fabs(way.y) < 0.0001f) || !(std::fabs(way.z) < 0.0001f))
                    return way;
            }
            return Ahead({ 0, Field<Rotator>(m, *who.person, u"Rotation").yaw, 0 });
        }

        // 82BCA420: to where the blow goes, or will go in `seconds` if who it is for goes on like this
        Vector DirectionSoon(ScriptMachine& m, EngineState& engine, ScriptObject* attack, ScriptObject* person, const Vector& now, float seconds)
        {
            if (!attack || !person)
                return now;
            const Vector aim = AimOf(m, engine, *attack), &at = Field<Vector>(m, *person, u"Location");
            ScriptObject* const target = Field<ScriptObject*>(m, *attack, u"m_Target");
            const Vector speed = target ? Field<Vector>(m, *target, u"Velocity") : Vector{};
            Rotator to{ 0, ToRotator({ aim.x - at.x, aim.y - at.y, aim.z - at.z }).yaw, 0 };
            if (seconds > 0.0f && double(MulAdd(speed.y, speed.y, speed.x * speed.x)) > kTiny)
            {
                constexpr float kMost = 20.0f;
                const Vector way{ speed.x * seconds + aim.x - at.x, speed.y * seconds + aim.y - at.y, speed.z * seconds + aim.z - at.z };
                const float angle = DegreesTo(to, { 0, ToRotator(way).yaw, 0 }), turn = angle < -kMost ? -kMost : angle >= kMost ? kMost : angle;
                to.yaw = int16_t(uint16_t(uint32_t(int32_t(turn * 0x1.6c16c2p+7f)) + uint32_t(to.yaw))); // 823438B8
            }
            return Ahead(to);
        }

        void TurnByBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BCA2E8
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            Vector& way = Field<Vector>(m, state, u"AttackDirection");
            if (ScriptObject* attack = Doing(m, state, u"SHGame.PawnActionAttack"))
                way = DirectionSoon(m, engine, attack, who.person, way, Flag(m, state, u"bPredictTargetLocation") ? seconds : 0.0f);
            const float speed = Field<float>(m, state, u"RotationSpeed");
            if (!(double(speed) > kLittle))
                return;
            if (!who)
                throw ScriptError("nobody turns with a blow");
            const Rotator now = Field<Rotator>(m, *who.person, u"Rotation"), to{ 0, ToRotator(way).yaw, 0 };
            const float time = std::fabs(DegreesTo(now, to)) / speed;
            TurnTo(m, engine, *who.person, BetweenTurns(now, to, seconds < time ? seconds / time : 1.0f));
        }

        // ---- How blows begin ----

        void SetRates(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& tree, int32_t child, float rate) // 82BC54D8
        {
            const float by = ByDifficulty(m, engine, person, u"AttackAnimRate", 1.0f);
            for (ScriptObject* one : SequencesBelow(m, tree, child))
            {
                ScriptObject* const blow = BlowIn(m, *one);
                Field<float>(m, *one, u"Rate") = blow && Field<bool>(m, *blow, u"bAllowAttackAnimRateChange") ? by * rate : rate;
            }
        }

        // One of the animations of a child of "Combat", but not the last one again. 82BCA038, 82BCB3F0
        bool BeginOneOf(ScriptMachine& m, EngineState& engine, ScriptObject& state, const char16_t* name, const char16_t* action)
        {
            const Whose who = WhoseIs(m, state);
            ScriptObject* const tree = who && As(m, ActionOf(m, *who.stage), action) ? TreeOf(m, state, u"Combat") : nullptr;
            const int32_t child = tree ? ChildNamed(m, *tree, Named(m, name), false) : -1;
            if (child == -1)
                return false;
            ScriptObject* const node = NodeOf(m, state) = ChooseOne(m, engine, state, *tree, child, Choice::AnyStrike);
            if (!node)
                return false;
            PlayOnBranch(m, engine, *tree, child, 0.2f, false, false, false);
            PlayAnimation(m, engine, *node, false, RateOfBlow(m, engine, *who.person, *node, true) * Field<float>(m, state, u"AfterHitAnimRate"), 0.0f);
            Show(m, who);
            return true;
        }
        bool BeginPlain(ScriptMachine& m, EngineState& engine, ScriptObject& state) { return BeginOneOf(m, engine, state, u"Attack", u"SHGame.PawnActionAttackStandard"); } // function 432, 82BCA038
        bool BeginSpecial(ScriptMachine& m, EngineState& engine, ScriptObject& state) // function 436, 82BCA1A8
        {
            const Whose who = WhoseIs(m, state);
            ScriptObject* const tree = who && As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionAttackSpecial") ? TreeOf(m, state, u"Combat") : nullptr;
            const int32_t child = tree ? ChildNamed(m, *tree, Named(m, u"AttackSpecial"), false) : -1;
            if (child == -1)
                return false;
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
            SetRates(m, engine, *who.person, *tree, child, Field<float>(m, state, u"AfterHitAnimRate"));
            if (ScriptObject* mesh = TitleMesh(m, who.mesh))
                LetLook(m, *mesh, false); // function 748
            Flag(m, state, u"bUpdatePawnRotation") = Flag(m, state, u"bChekNotifyRotation") = true, Flag(m, state, u"bPredictTargetLocation") = false;
            return true;
        }
        bool BeginJump(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCB3F0
        {
            if (!BeginOneOf(m, engine, state, u"AttackScreamer", u"SHGame.ScreamerActionAttack"))
                return false;
            Flag(m, state, u"bUpdatePawnRotation") = Flag(m, state, u"bPredictTargetLocation") = true;
            Field<uint8_t>(m, state, u"InternalState") = kJumps;
            return true;
        }
        bool BeginGrab(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCB570
        {
            const Whose who = WhoseIs(m, state);
            ScriptObject* const tree = who ? TreeOf(m, state, u"CloseCombat") : nullptr;
            const int32_t child = tree ? ChildNamed(m, *tree, Named(m, u"GrabJump"), false) : -1;
            if (child == -1 || !(NodeOf(m, state) = FirstSequence(m, *tree, child)))
                return false;
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
            Show(m, who);
            Flag(m, state, u"bPredictTargetLocation") = true;
            Field<uint8_t>(m, state, u"InternalState") = kGrabs;
            return true;
        }
        bool BeginPullingOut(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCB210
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            ScriptObject* const action = who ? As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionHidespotTakeOut") : nullptr;
            ScriptObject* const tree = action ? TreeOf(m, state, u"Hide") : nullptr;
            if (!tree)
                return false;
            if (ScriptObject* node = FirstSequence(m, *tree, ChildNamed(m, *tree, Named(m, u"PullOut"), false)))
                SetSequenceFrom(m, engine, *node, Field<ScriptName>(m, *action, u"m_AnimName"), nullptr);
            if (!Play(m, engine, *tree, u"PullOut"))
                return false;
            const Vector &at = Field<Vector>(m, *who.person, u"Location"), &from = Field<Vector>(m, *action, u"m_StartPos");
            PutActor(m, engine, *who.person, { at.x + (from.x - at.x), at.y + (from.y - at.y), at.z }, false, false);
            TurnTo(m, engine, *who.person, ToRotator(Field<Vector>(m, *action, u"m_StartDir")));
            Show(m, who);
            Field<uint8_t>(m, state, u"InternalState") = kPullsOut;
            return true;
        }

        void Processes(ScriptMachine& m, ScriptObject& state, ScriptObject& attack, ScriptObject& mesh)
        {
            Field<bool>(m, attack, u"m_IsBeingProcessed") = true;
            SetRootMotion(m, mesh, 3, 0);
            Over(m, state) = false;
        }
        void BeginEnemysBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC9C00
        {
            Over(m, state) = true;
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            if (!who)
                return;
            Field<Vector>(m, state, u"AttackDirection") = DirectionOfBlow(m, engine, state);
            ScriptObject* const action = ActionOf(m, *who.stage);
            if (ScriptObject* attack = As(m, action, u"SHGame.PawnActionAttackStandard"))
            {
                if (BeginPlain(m, engine, state))
                    Processes(m, state, *attack, *who.mesh);
            }
            else if (As(m, action, u"SHGame.PawnActionAttackSpecial") && BeginSpecial(m, engine, state))
            {
                SetRootMotion(m, *who.mesh, 3, 1);
                Over(m, state) = false;
            }
        }
        void BeginScreamersBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCB038
        {
            Over(m, state) = true;
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            if (!who)
                return;
            Field<uint8_t>(m, state, u"InternalState") = kPlain;
            ScriptObject* const action = ActionOf(m, *who.stage);
            if (ScriptObject* attack = As(m, action, u"SHGame.ScreamerActionAttack"))
            {
                Field<Vector>(m, state, u"AttackDirection") = DirectionOfBlow(m, engine, state);
                const uint8_t type = Field<uint8_t>(m, *attack, u"m_AttackType");
                if (type == 1 ? BeginGrab(m, engine, state) : type == 0 && BeginJump(m, engine, state))
                    Processes(m, state, *attack, *who.mesh);
            }
            else if (As(m, action, u"SHGame.PawnActionHidespotTakeOut"))
            {
                Field<Vector>(m, state, u"AttackDirection") = DirectionOfBlow(m, engine, state);
                if (BeginPullingOut(m, engine, state))
                    SetRootMotion(m, *who.mesh, 0, 1), Over(m, state) = false;
            }
            else
                BeginEnemysBlow(m, engine, state);
        }
        void BeginBlowOf(ScriptMachine& m, EngineState& engine, ScriptObject& state) // function 420
        {
            IsScreamer(m, state) ? BeginScreamersBlow(m, engine, state) : BeginEnemysBlow(m, engine, state);
        }

        // Function 424, 82BC9D40 and 82BCB1C0: somebody turns to the enemy first. Whether they do.
        bool TurnsFirst(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            const bool always = IsScreamer(m, state) && Doing(m, state, u"SHGame.PawnActionAttackSpecial");
            if (!always && !Flag(m, state, u"bTurnToTarget"))
                return false;
            ScriptObject* const attack = Doing(m, state, u"SHGame.PawnActionAttack");
            if (!attack)
                return false;
            const Whose who = WhoseIs(m, state);
            if (!who)
                throw ScriptError("nobody turns before a blow");
            TurnWish wish{ Inside(m, state, u"AttackTurnInfo"), TreeOf(m, state, u"Stand"), attack, 0.3f };
            wish.strafes = wish.may_slide = true, wish.link = Named(m, u"Turn");
            StartTurn(m, engine, *who.person, wish);
            uint8_t& turn = wish.turn.Get<uint8_t>(u"TurnState");
            if (turn == kSliding)
                turn = kStill;
            if (turn == kStill)
                return false;
            SetRootMotion(m, *m.Use(Field<ScriptObject*>(m, *who.person, u"Mesh")), 3, 1);
            Flag(m, state, u"bUpdatePawnRotation") = false;
            return true;
        }

        // ---- Where a blow takes somebody ----

        void SetMove(ScriptMachine& m, ScriptObject& mesh, const Vector& way)
        {
            SetRootMotion(m, mesh, 3, 0);
            Field<uint8_t>(m, mesh, u"PreviousRMM") = 3;
            const Members move = Inside(m, mesh, u"RootMotionDelta");
            move.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, move.Get<float>(u"Scale") = 1.0f, move.Get<Vector>(u"Translation") = way;
        }

        // The state's animation, the stage and everybody else whom a move needs
        struct Mover
        {
            ScriptObject *node = nullptr, *sequence = nullptr, *attack = nullptr;
            Whose who;
            explicit operator bool() const { return attack != nullptr; }
        };
        Mover MoverOf(ScriptMachine& m, ScriptObject& state)
        {
            Mover it;
            it.node = NodeOf(m, state), it.sequence = it.node ? Field<ScriptObject*>(m, *it.node, u"AnimSeq") : nullptr;
            if (it.sequence && Field<ScriptObject*>(m, state, u"m_AnimStageNode"))
                it.who = WhoseIs(m, state);
            if (it.who)
                it.attack = As(m, ActionOf(m, *it.who.stage), u"SHGame.PawnActionAttackStandard");
            return it;
        }

        void MoveByJump(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BCA890: a screamer jumps at somebody to hold on to them
        {
            const Mover it = MoverOf(m, state);
            if (!it)
                return;
            ScriptObject &person = *it.who.person, &mesh = *it.who.mesh, &node = *it.node;
            const float weight = Field<float>(m, node, u"NodeTotalWeight"), earlier = Field<float>(m, node, u"PreviousTime"), now = Field<float>(m, node, u"CurrentTime");
            TurnByBlow(m, engine, state, seconds);
            ScriptObject* const target = As(m, Field<ScriptObject*>(m, *it.attack, u"m_Target"), u"Engine.Pawn");
            const float until = ToldAt(m, node, kGrabsUntil, Field<float>(m, *it.sequence, u"SequenceLength")), before = until - 0.2f;
            const float from = ToldAt(m, node, kGrabsFrom, before >= 0.0f ? before : 0.0f);
            if (ScriptObject* attack = As(m, it.attack, u"SHGame.ScreamerActionAttack"))
                Field<bool>(m, *attack, u"m_CloseCombatInitPhasePossible") = !(now < from) && !(now > until);
            Vector move;
            if (target && !(now > from))
            {
                const Vector ahead = Ahead(Field<Rotator>(m, person, u"Rotation")), &at = Field<Vector>(m, person, u"Location"), &there = Field<Vector>(m, *target, u"Location");
                const float x = there.x - at.x, y = there.y - at.y, distance = std::sqrt(MulAdd(x, x, y * y)), by = 1.0f / distance;
                const Vector way = double(distance) > kTiny ? Vector{ by * x, by * y, 0.0f } : ahead;
                const float left = from - now, part = seconds < left ? seconds / left : 1.0f;
                const float room = distance - (RadiusOf(m, person, kRoom) + RadiusOf(m, *target, kRoom)), gap = -room >= 0.0f ? 0.0f : room;
                const float along = MulAdd(ahead.y, way.y * gap * part, MulAdd(way.x * gap * part, ahead.x, ahead.z * (way.z * gap * part)));
                const float far_away = (-along >= 0.0f ? 0.0f : along) * weight;
                move = { ahead.x * far_away, ahead.y * far_away, ahead.z * far_away };
            }
            else // as the animation has it
            {
                const Vector a = RootAt(m, mesh, *it.sequence, earlier).place, b = RootAt(m, mesh, *it.sequence, now).place;
                const auto of = Field<Matrix>(m, mesh, u"LocalToWorld").m;
                const float x = b.x - a.x, y = b.y - a.y, z = b.z - a.z;
                const auto along = [&](size_t i) { return MulAdd(of[3][i], 0.0f, MulAdd(of[0][i], x, MulAdd(of[2][i], z, of[1][i] * y))); };
                move = { along(0), along(1), along(2) };
            }
            SetMove(m, mesh, move);
        }

        void MoveByBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BC9078
        {
            if (Flag(m, state, u"bUpdatePawnRotation"))
            {
                ScriptObject* const node = Flag(m, state, u"bChekNotifyRotation") ? NodeOf(m, state) : nullptr;
                if (ScriptObject* sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr)
                {
                    const float from = ToldAt(m, *node, kTurnsFrom, 0.0f), until = ToldAt(m, *node, kTurnsUntil, Field<float>(m, *sequence, u"SequenceLength")), now = Field<float>(m, *node, u"CurrentTime");
                    if (now < from || now > until)
                        return;
                }
                return TurnByBlow(m, engine, state, seconds);
            }

            const Mover it = MoverOf(m, state);
            if (!it)
                return;
            ScriptObject &person = *it.who.person, &mesh = *it.who.mesh, &node = *it.node, &attack = *it.attack;
            Vector& way = Field<Vector>(m, state, u"AttackDirection");
            way = DirectionSoon(m, engine, &attack, &person, way, seconds);
            const float weight = Field<float>(m, node, u"NodeTotalWeight"), earlier = Field<float>(m, node, u"PreviousTime"), now = Field<float>(m, node, u"CurrentTime");
            const float least = ToldAt(m, node, kTurnsFrom, 0.0f) + 0.001f, told = ToldAt(m, node, kTurnsUntil, 0.4f), until = least - told >= 0.0f ? least : told;
            const float time = now < until ? until - now : 0.0f, part = seconds < time ? weight / time * seconds : 1.0f;
            {
                const auto of = ActorToWorld(m, person).m; // function 408
                const float x = MulAdd(of[0][1], way.y, MulAdd(way.x, of[0][0], of[0][2] * way.z)), y = MulAdd(of[1][1], way.y, MulAdd(of[1][0], way.x, of[1][2] * way.z));
                const Vector v = FromAngle(float(Atan2(double(y), double(x))) * part);
                const Vector to{ MulAdd(v.z, of[2][0], MulAdd(v.x, of[0][0], v.y * of[1][0])), MulAdd(of[0][1], v.x, MulAdd(v.y, of[1][1], v.z * of[2][1])), MulAdd(of[0][2], v.x, MulAdd(v.y, of[1][2], v.z * of[2][2])) };
                TurnTo(m, engine, person, { 0, ToRotator(to).yaw, 0 });
            }

            // What the root bone does leads to where the blow goes.
            const Vector before = RootAt(m, mesh, *it.sequence, earlier).place, root = RootAt(m, mesh, *it.sequence, now).place;
            const float x = root.x - before.x, y = root.y - before.y, z = root.z - before.z;
            Vector move{ x * way.x + -way.y * y, way.y * x + way.x * y, way.z * x + y * 0.0f + z };
            if (Field<ScriptObject*>(m, attack, u"m_Target"))
            {
                const float begins = ToldAt(m, node, kShiftsFrom, 0.0f), ends = ToldAt(m, node, kShiftsUntil, 0.0f);
                if (ScriptObject* blow = !(now < begins) && !(now > ends) ? BlowIn(m, node) : nullptr)
                {
                    const float usual = Field<float>(m, attack, u"m_AnimShiftCoef"), by = double(usual) > kTiny ? usual : 1.0f;
                    const float reach = std::fabs(Field<Vector>(m, *blow, u"RelativeAttackTargetLocation").x - root.x);
                    const Vector there = Towards(m, engine, person, attack);
                    const float along = MulAdd(way.x, move.x, MulAdd(way.z, move.z, way.y * move.y)), distance = MulAdd(way.x, there.x, MulAdd(way.z, there.z, way.y * there.y));
                    const float most = ByDifficulty(m, engine, person, u"MaxAllowedAttackShift", 0.0f) * by;
                    float gap = (-distance >= 0.0f ? 0.0f : distance) - (-reach >= 0.0f ? 0.0f : reach);
                    if (gap > 0.0f)
                        gap = gap - most >= 0.0f ? most : gap;
                    else
                        gap = gap - -most >= 0.0f ? gap : -most;
                    const float left = ends - now;
                    float shift = (seconds < left ? seconds / left : 1.0f) * gap;
                    if (const float back = -(-along >= 0.0f ? 0.0f : along); shift < 0.0f && shift < back) // not backwards
                        shift = back;
                    float& all = Field<float>(m, state, u"AccumulatedAttackShift");
                    all += shift;
                    if (all > most)
                        shift -= all - most, all = most;
                    move = { shift * way.x + move.x, way.y * shift + move.y, way.z * shift + move.z };
                }
            }
            SetMove(m, mesh, move);
        }
    }

    // ---- Enemies without a way of their own ----

    void EnterAttackNPC(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC96F8
    {
        Over(m, state) = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        for (const char16_t* one : { u"bInterrupted", u"bUpdatePawnRotation", u"bChekNotifyRotation", u"bPredictTargetLocation", u"bAfterHit" })
            Flag(m, state, one) = false;
        NodeOf(m, state) = Field<ScriptObject*>(m, state, u"IgnoredTarget") = nullptr;
        Field<float>(m, state, u"AccumulatedAttackShift") = 0.0f, Field<float>(m, state, u"AfterHitAnimRate") = 1.0f;
        Field<Vector>(m, state, u"AttackDirection") = Ahead(Field<Rotator>(m, *who.person, u"Rotation"));
        Inside(m, state, u"AttackTurnInfo").Get<uint8_t>(u"TurnState") = kStill;
        if (ScriptObject* action = ActionOf(m, *who.stage); !action || IsOver(m, *action))
            return;
        if (TurnsFirst(m, engine, state))
            Over(m, state) = false;
        else
            BeginBlowOf(m, engine, state);
    }

    void TickAttackNPC(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BC8EB0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        if (ScriptObject* attack = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionAttack"); attack && HasFailed(m, *attack))
        {
            Over(m, state) = true;
            return;
        }
        if (!Flag(m, state, u"bAfterHit"))
            return;
        Recover(m, state, seconds);
        ScriptObject* const person = As(m, who.person, u"SHGame.SHPawn");
        if (!person)
            throw ScriptError("somebody strikes who is no person of this game");
        const float rate = Field<float>(m, state, u"AfterHitAnimRate");
        if (ScriptObject* node = NodeOf(m, state))
            Field<float>(m, *node, u"Rate") = RateOfBlow(m, engine, *person, *node, true) * rate;
        else if (ScriptObject* tree = TreeOf(m, state, u"Combat"))
            SetRates(m, engine, *person, *tree, ShownChild(m, *tree), rate);
    }

    void MoveByAttackNPC(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) { MoveByBlow(m, engine, state, seconds); }

    void LeaveAttackNPC(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BC9828
    {
        ScriptObject& stage = StageOf(m, state);
        ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent");
        FinishIfBusy(m, ActionOf(m, stage));
        if (!mesh)
            throw ScriptError("a blow ends without a body");
        if (ScriptObject* target = Field<ScriptObject*>(m, state, u"IgnoredTarget"))
            StopIgnoring(m, *mesh, *target);
        SetRootMotion(m, *mesh, 0, 0);
    }

    void AttackNPCHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BC98D0
    {
        if (const Members turn = Inside(m, state, u"AttackTurnInfo"); turn.Get<uint8_t>(u"TurnState") != kStill && IsEndOfTurn(m, turn, branch, node))
            return BeginBlowOf(m, engine, state);
        if (&stage == &StageOf(m, state))
        {
            if (!IsNamed(m, branch, u"Combat"))
                return;
            const int32_t child = ChildOf(m, branch, node);
            if (IsCalled(m, branch, child, u"Attack") || IsCalled(m, branch, child, u"AttackSpecial"))
                Over(m, state) = true;
        }
        else if (IsNamed(m, branch, u"Damage")) // a stage above shows a blow that somebody took meanwhile
            if (ScriptObject* above = FirstAbove(m, stage); As(m, above, u"OurGameAnim.AnimStageNode") && LastBranch(m, stage) == &branch)
                FadeStage(m, stage, 0.1f);
    }

    bool AttackNPCTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BC9A40
    {
        if (!action)
            throw ScriptError("an enemy is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionAttack"))
        {
            Finish(m, action, false);
            return true;
        }
        if (Is(m, *action, u"SHGame.PawnActionDamage"))
        {
            Finish(m, ActionOf(m, StageOf(m, state)), false);
            Over(m, state) = true;
            return false;
        }
        if (!Is(m, *action, u"SHGame.PawnActionHit"))
            return false;
        if (const Whose who = WhoseIs(m, state); who && Field<bool>(m, *who.person, u"bAfterHitInAttack"))
            if (ScriptObject* other = As(m, Field<ScriptObject*>(m, *action, u"m_Actor"), u"SHGame.SHPawn"); other && HasPawnState(m, *other, kHeldOut))
                SlowDown(m, state, *who.person);
        Finish(m, action);
        return true;
    }

    // ---- Screamers ----

    void EnterAttackScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state) { EnterAttackNPC(m, engine, state); } // 82BCACF8
    void TickAttackScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) { TickAttackNPC(m, engine, state, seconds); } // 82BCA7A8

    void MoveByAttackScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BCA818
    {
        ScriptObject* const mesh = TitleMesh(m, Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent"));
        if (mesh && Field<bool>(m, *mesh, u"bTickedFromOtherMeshComp"))
            return;
        if (Field<uint8_t>(m, state, u"InternalState") == kGrabs)
            MoveByJump(m, engine, state, seconds);
        else
            MoveByBlow(m, engine, state, seconds);
    }

    void LeaveAttackScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BCAD00
    {
        if (ScriptObject* attack = Doing(m, state, u"SHGame.ScreamerActionAttack"))
            Field<bool>(m, *attack, u"m_CloseCombatInitPhasePossible") = false;
        LeaveAttackNPC(m, engine, state);
    }

    void AttackScreamerHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BCAD50
    {
        AttackNPCHearsOfEnd(m, engine, state, stage, branch, node);
        if (Over(m, state) || &stage != &StageOf(m, state))
            return;
        const uint8_t part = Field<uint8_t>(m, state, u"InternalState");
        const auto was = [&](const char16_t* child) { return IsCalled(m, branch, ChildOf(m, branch, node), child); };
        if (IsNamed(m, branch, u"Combat"))
        {
            if (part == kJumps && was(u"AttackScreamer"))
                Over(m, state) = true;
        }
        else if (IsNamed(m, branch, u"Hide"))
        {
            if (part == kPullsOut && was(u"PullOut"))
                Over(m, state) = true;
        }
        else if (IsNamed(m, branch, u"CloseCombat"))
        {
            if (part == kGrabs && was(u"GrabJump"))
                Over(m, state) = true;
            else if (was(u"Grab"))
            {
                if (ScriptObject* hold = Doing(m, state, u"SHGame.PawnActionStartCloseCombat"))
                    Finish(m, hold);
            }
            else if ((was(u"GrabBiteFail") || was(u"GrabBiteSuccess")) && Doing(m, state, u"SHGame.PawnActionStopCloseCombat"))
                Over(m, state) = true;
        }
    }

    bool AttackScreamerTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BCAF70
    {
        if (!action || !Is(m, *action, u"SHGame.PawnActionStartCloseCombat"))
            return AttackNPCTakes(m, engine, state, action);
        if (Field<uint8_t>(m, state, u"InternalState") != kGrabs)
            m.Warn("a screamer holds on to somebody without having jumped at them");
        Over(m, state) = true;
        return false;
    }
}
