// SHGame.AnimStatePush: somebody pushes or pulls a heavy thing. They are part of it meanwhile: it moves, and takes them along (pushed_things.h).
#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "components.h"
#include "player_camera.h"
#include "pushed_things.h"
#include "scalar_math.h"
#include "sequences.h"
#include "teleport.h"

#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint8_t kNone = 0;
        constexpr uint32_t kKeepsThings = 1024; // what a state may forbid: the hands are not free anyway
        constexpr double kNothing = 1e-8;
        constexpr float kSpeed = 10.0f, kMostTurn = 45.0f, kInTurns = 0x1.6c16c2p-6f; // units and degrees in a second

        float& Number(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<float>(m, state, name); }
        Vector Row(const Matrix& a, size_t i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }
        float AlongZXY(const Vector& a, const Vector& b) { return MulAdd(a.y, b.y, MulAdd(a.x, b.x, a.z * b.z)); }

        // 82A9C5B8: how fast somebody moves with an animation; those that are blended count with their weight.
        float SpeedOfNode(ScriptMachine& m, ScriptObject* node)
        {
            if (!node)
                return 0.0f;
            if (Is(m, *node, u"OurGameAnim.AnimNodeBlendByVelocity"))
                return Field<float>(m, *node, u"MaxVelocity");
            if (Is(m, *node, u"OurGameAnim.AnimNodeCustomSequence"))
                return Field<float>(m, *node, u"Speed");
            if (!Is(m, *node, u"Engine.AnimNodeBlendBase"))
                return 0.0f;
            const Children all(m, *node);
            if (Is(m, *node, u"Engine.AnimNodeAdditiveBlending"))
                return SpeedOfNode(m, all.Node(0));
            float r = 0.0f;
            for (int32_t i = 0; i < all.Count(); i++)
                r = MulAdd(all.Weight(i), SpeedOfNode(m, all.Node(i)), r);
            return r;
        }
        float SpeedOf(ScriptMachine& m, ScriptObject& tree, const char16_t* child) // 82BE0E40
        {
            const int32_t at = ChildNamed(m, tree, Named(m, child), false);
            if (at == -1)
                return kSpeed;
            const Children all(m, tree);
            const float speed = at >= 0 && at < all.Count() ? SpeedOfNode(m, all.Node(at)) : 0.0f;
            return kSpeed - speed >= 0.0f ? kSpeed : speed;
        }

        // How long the stage takes to go over to what it shows last
        float LastBlend(ScriptMachine& m, ScriptObject& stage)
        {
            const ScriptArray& active = Field<ScriptArray>(m, stage, u"ActiveChild");
            return active.count ? InList(m, stage, u"ActiveChild", active, active.count - 1).Get<float>(u"BlendTime") : 0.0f;
        }
        ScriptObject* Mode(ScriptMachine& m, const char16_t* cls) { return ClassObject(m, m.Program().Find(cls)); }
        ScriptObject* PushTree(ScriptMachine& m, ScriptObject& stage) { return BranchNamed(m, stage, Named(m, u"Push")); }

        float Sign(float a) { return a >= 0.0f ? 1.0f : -1.0f; }
        float Wanted(float a) { return std::fabs(a) > 0.5f ? Sign(a) : 0.0f; }

        // The animation that goes with how it moves now, and how fast that plays
        void Show(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, ScriptObject& object, const char16_t* name, bool turns, float rate, float seconds)
        {
            const int32_t child = ChildNamed(m, tree, Named(m, name), false);
            if (child != ShownChild(m, tree))
            {
                PlayOnBranch(m, engine, tree, child, 0.2f, true, false, false);
                HearPushing(m, engine, object, turns);
            }
            float& now = Number(m, state, u"AnimRate");
            now = MulAdd(rate - now, seconds < 0.4f ? seconds * 2.5f : 1.0f, now);
            SetRate(m, tree, child, now);
            Field<float>(m, object, u"m_SpeedCoef") = now;
        }
    }

    void EnterPush(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE0758
    {
        Field<bool>(m, state, u"bTransitionFinished") = true;
        Field<ScriptObject*>(m, state, u"Object") = nullptr;
        for (const char16_t* speed : { u"MoveSpeedX", u"MoveSpeedY", u"TurnSpeed", u"ActMoveSpeedX", u"ActMoveSpeedY" })
            Number(m, state, speed) = 0.0f;
        Number(m, state, u"AnimRate") = 1.0f;
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        Field<uint8_t>(m, state, u"OldPhysics") = Field<uint8_t>(m, *who.person, u"Physics");
        SetPhysics(m, engine, *who.person, kNone, Field<ScriptObject*>(m, *who.person, u"Base"));
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionPushStart");
        if (!action)
            return;
        ScriptObject *const use = Field<ScriptObject*>(m, *action, u"m_Desc"), *const object = use ? As(m, Field<ScriptObject*>(m, *use, u"m_Target"), u"SHGame.PushableObject") : nullptr;
        ScriptObject* const body = Field<ScriptObject*>(m, *who.person, u"CylinderComponent");
        if (!object || !body || !mesh)
            throw ScriptError("somebody pushes nothing");
        Field<ScriptObject*>(m, state, u"Object") = object;
        Field<bool>(m, *object, u"bCollideComplex") = false;
        Vector place = Field<Vector>(m, *action, u"m_StartPos");
        place.z += Field<float>(m, *body, u"CollisionHeight");
        const Rotator turn{ 0, ToRotator(Field<Vector>(m, *action, u"m_StartDir")).yaw, 0 };
        PutAt(m, engine, *who.person, place);
        TurnAtOnce(m, engine, *who.person, turn);
        TellBoth(m, engine, *action);
        TakeHold(m, engine, *object, *who.person);

        ScriptObject* const tree = PushTree(m, *who.stage);
        if (!tree)
            return;
        Number(m, state, u"MaxSpeedLeft") = SpeedOf(m, *tree, u"Left");
        Number(m, state, u"MaxSpeedRight") = SpeedOf(m, *tree, u"Right");
        Number(m, state, u"MaxSpeedPush") = SpeedOf(m, *tree, u"Push");
        Number(m, state, u"MaxSpeedPull") = SpeedOf(m, *tree, u"Pull");
        PlayChild(m, engine, *tree, u"Idle", 0.2f, true);
        if (const float wait = Number(m, state, u"WaitForFullBlendTime") = LastBlend(m, *who.stage); double(wait) < kNothing)
            Finish(m, ActionOf(m, *who.stage));
        StopLooking(m, *mesh);
        if (!IsForbidden(m, *mesh, kKeepsThings))
            if (ScriptObject* const things = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                if (ScriptObject* const stage = StageOn(m, *things))
                    FadeStage(m, *stage, 0.0f);
        if (ScriptObject* const camera = CameraOf(m, *who.person))
        {
            SetMode(m, engine, *camera, Mode(m, u"SHGame.CameraModePushObject"), 0.6f);
            Freeze(m, *camera, true);
        }
        Field<bool>(m, state, u"bTransitionFinished") = false;
    }

    void TickPush(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BDFCE8
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const object = who ? Field<ScriptObject*>(m, state, u"Object") : nullptr;
        if (!object)
            return;
        if (ScriptObject* const action = ActionOf(m, *who.stage); action && Is(m, *action, u"SHGame.PawnActionPushStop"))
        {
            Field<bool>(m, state, u"bTransitionFinished") = true;
            ScriptObject* const camera = CameraOf(m, *who.person);
            if (ScriptObject* const mode = camera ? ModeOf(m, *camera, Mode(m, u"SHGame.CameraModePushObject")) : nullptr) // once the camera is back
                Field<bool>(m, state, u"bTransitionFinished") = double(Field<float>(m, *mode, u"Weight")) < kNothing;
            return;
        }
        if (float& wait = Number(m, state, u"WaitForFullBlendTime"); wait > 0.0f)
            if (wait = wait - seconds; double(wait) < kNothing)
                Finish(m, ActionOf(m, *who.stage)), wait = 0.0f;
        ScriptObject* const tree = PushTree(m, *who.stage);
        if (!tree)
            return;

        // All of it goes by where the person looks; only what the thing may not do goes by the thing itself
        const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *who.person, u"Rotation"), {}), its = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *object, u"Rotation"), {});
        const Vector x = Row(axes, 0), y = Row(axes, 1), z = Row(axes, 2), stick = Field<Vector>(m, *who.person, u"InputMove");
        const auto together = [](float a, float by, float b, float with, float c, float and_) { return MulAdd(c, and_, MulAdd(a, by, b * with)) + 0.0f; };
        Vector wish{ together(x.x, stick.x, y.x, stick.y, z.x, stick.z), together(x.y, stick.x, y.y, stick.y, z.y, stick.z), together(x.z, stick.x, y.z, stick.y, z.z, stick.z) };
        const Members ways = Inside(m, *object, u"m_Movenment");
        const bool may_turn = ways.Get<bool>(u"m_Rotation"), along = ways.Get<bool>(u"m_TranslationX"), side = ways.Get<bool>(u"m_TranslationY");
        const float told = ways.Get<float>(u"m_AnimSpeed"), rate = told < 0.1f ? 0.1f : told < 5.0f ? told : 5.0f, slow = Number(m, state, u"SpeedInterpTime");
        float &move_x = Number(m, state, u"MoveSpeedX"), &move_y = Number(m, state, u"MoveSpeedY"), &turn = Number(m, state, u"TurnSpeed");
        // A part of the way to a speed, or all of it if there is time enough
        const auto towards = [&](float& speed, float to, float time) {
            const float way = to - speed;
            speed = MulAdd(way, seconds < time ? seconds / time : 1.0f, speed);
        };
        const auto off = [](float to, float speed) { return std::fabs(to - speed); };

        bool turns = false;
        if (may_turn)
        {
            const float to = Wanted(AlongZXY(y, wish)) * kMostTurn * rate;
            towards(turn, to, off(to, turn) * slow * kInTurns);
            if (double(std::fabs(turn)) > kNothing)
            {
                Field<Vector>(m, *object, u"PhysDeltaRotationAxis") = { 0.0f, 0.0f, 1.0f };
                Field<float>(m, *object, u"PhysDeltaRotationAngle") = float(double(turn * seconds) * 0x1.1df46a2529d39p-6);
                Show(m, engine, state, *tree, *object, turn < 0.0f ? u"Left" : u"Right", true, std::fabs(turn) * kInTurns, seconds);
                move_x = move_y = 0.0f;
                turns = true;
            }
        }
        float most_x = kSpeed, most_y = kSpeed;
        if (along || side)
        {
            const auto without = [&](const Vector& axis) {
                const float by = AlongZXY(axis, wish);
                wish = { wish.x - axis.x * by, wish.y - axis.y * by, wish.z - axis.z * by };
            };
            if (!along)
                without(Row(its, 0));
            if (!side)
                without(Row(its, 1));
            const float ahead = AlongZXY(x, wish), right = AlongZXY(y, wish);
            most_x = Number(m, state, ahead < 0.0f ? u"MaxSpeedPull" : u"MaxSpeedPush");
            most_y = Number(m, state, right < 0.0f ? u"MaxSpeedLeft" : u"MaxSpeedRight");
            if (!may_turn)
            {
                const float to_x = Wanted(ahead) * rate * most_x, to_y = Wanted(right) * rate * most_y;
                towards(move_x, to_x, off(to_x, move_x) / most_x * slow);
                towards(move_y, to_y, off(to_y, move_y) / most_y * slow);
            }
            else if (!turns)
            {
                const float to = Wanted(ahead) * rate * most_x;
                towards(move_x, to, off(to, move_x) * (slow / most_x));
            }
            const float by_y = move_y * seconds, by_x = move_x * seconds;
            const auto part = [&](float a, float b, float c) { return MulAdd(c, 0.0f, MulAdd(a, by_x, b * by_y)) + 0.0f; };
            Field<Vector>(m, *object, u"PhysDeltaTranslation") = { part(x.x, y.x, z.x), part(x.y, y.y, z.y), part(x.z, y.z, z.z) };
        }
        if (turns)
            return;

        // How fast it really goes, for something may be in the way
        const Vector speed = SpeedOfPushed(m, engine, *object);
        float &act_x = Number(m, state, u"ActMoveSpeedX"), &act_y = Number(m, state, u"ActMoveSpeedY");
        const float soon = seconds < 0.2f ? seconds * 5.0f : 1.0f;
        act_x = MulAdd(AlongZXY(x, speed) - act_x, soon, act_x);
        act_y = MulAdd(AlongZXY(y, speed) - act_y, soon, act_y);
        const float fast_x = std::fabs(act_x), fast_y = std::fabs(act_y);
        if (!(fast_x > 1.0f) && !(fast_y > 1.0f))
        {
            if (IsCalled(m, *tree, ShownChild(m, *tree), u"Idle"))
                return;
            PlayChild(m, engine, *tree, u"Idle", 0.2f, false);
            HushPushing(m, engine, *object);
            Field<float>(m, *object, u"m_SpeedCoef") = 0.0f;
            return;
        }
        if (fast_x > fast_y)
            Show(m, engine, state, *tree, *object, act_x > 0.0f ? u"Push" : u"Pull", false, fast_x / most_x, seconds);
        else
            Show(m, engine, state, *tree, *object, act_y > 0.0f ? u"Right" : u"Left", false, fast_y / most_y, seconds);
    }

    void LeavePush(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE0AE0
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody stops pushing");
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        if (!mesh)
            throw ScriptError("somebody without a body stops pushing");
        if (ScriptObject* const action = ActionOf(m, *who.stage))
            Finish(m, action);
        if (ScriptObject* const camera = CameraOf(m, *who.person))
            Freeze(m, *camera, false);
        if (ScriptObject* const object = Field<ScriptObject*>(m, state, u"Object"))
            LetGo(m, engine, *object, *who.person);
        SetPhysics(m, engine, *who.person, Field<uint8_t>(m, state, u"OldPhysics"));
        if (!IsForbidden(m, *mesh, kKeepsThings))
            if (ScriptObject* const things = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *things, 0, 0.0f, true, true, false);
    }

    void PushHearsOfEnd(ScriptMachine&, EngineState&, ScriptObject&, ScriptObject&, ScriptObject&, ScriptObject&) {} // 82A0BD40

    bool PushTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BE0C48
    {
        if (action && Is(m, *action, u"SHGame.PawnActionDamage")) // they do not feel it
        {
            Finish(m, action);
            return true;
        }
        if (!action || !Is(m, *action, u"SHGame.PawnActionPushStop"))
            return false;
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody stops pushing");
        if (ScriptObject* const now = ActionOf(m, *who.stage))
            Finish(m, now);
        Begin(m, *who.stage, *action);
        if (ScriptObject* const stand = BranchNamed(m, *who.stage, Named(m, u"Stand")))
            PlayOnBranch(m, engine, *stand, 0, 0.6f, true, true, true);
        if (ScriptObject* const camera = CameraOf(m, *who.person))
        {
            SetMode(m, engine, *camera, Mode(m, u"SHGame.CameraModeOrbit"), LastBlend(m, *who.stage));
            Freeze(m, *camera, true);
        }
        return true;
    }
}
