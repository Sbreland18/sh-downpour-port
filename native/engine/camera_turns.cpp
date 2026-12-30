// How the sticks turn the player's camera (SHGame.SHPlayerCamera, function 964: 82B462E8). Each way to look has its own turn, and what the
// player sees is a blend of them.

#include "camera_parts.h"
#include "aims.h"
#include "components.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "teleport.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Native
{
    using namespace Steps;

    bool LookAlong(Matrix& to, const Vector& way, const Vector& origin)
    {
        constexpr double kHardly = 0x1.5798ee2308c3ap-27; // 1e-8
        const float square = MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y));
        if (!(square > kHardly))
            return false;
        const float by = 1.0f / std::sqrt(square);
        const float x = way.x * by, y = by * way.y, z = by * way.z;
        float side = -y, up = x;
        if (const float flat = MulAdd(side, side, x * x); flat > kHardly)
        {
            const float level = 1.0f / std::sqrt(flat);
            side = side * level;
            up = x * level;
        }
        else
            side = 1.0f, up = 0.0f;
        to.m[0] = { x, y, z, 0.0f };
        to.m[1] = { side, up, 0.0f, 0.0f };
        to.m[2] = { MulSub(y, 0.0f, z * up), MulSub(z, side, x * 0.0f), MulSub(up, x, side * y), 0.0f };
        to.m[3] = { origin.x, origin.y, origin.z, 1.0f };
        return true;
    }

    Vector AlongArc(const Vector& from, const Vector& to, float part)
    {
        const float likeness = MulAdd(to.z, from.z, MulAdd(from.x, to.x, from.y * to.y));
        const float angle = float(Acos(double(std::max(std::min(likeness, 1.0f), -1.0f))));
        constexpr double kHalfTurn = 3.141592653589793, kNothing = 0x1.5798ee2308c3ap-27;
        if (!(angle > kNothing) || !(kHalfTurn - angle > kNothing))
            return to;
        const float scale = 1.0f / float(Sin(double(angle)));
        const float a = float(Sin(double((1.0f - part) * angle))) * scale, b = float(Sin(double(angle * part))) * scale;
        return { to.x * b + from.x * a, b * to.y + from.y * a, to.z * b + a * from.z };
    }

    namespace
    {
        constexpr double kNothing = 0x1.5798ee2308c3ap-27; // 1e-8
        constexpr float kUnits = 0x1.6c16c2p+7f;           // 65,536 / 360
        constexpr float kDegrees = 0x1.68p-8f;             // 360 / 65,536

        // 823438B8: each angle within half a turn of 0
        Rotator Near(const Rotator& r)
        {
            const auto one = [](int32_t a) { return int32_t(int16_t(uint16_t(uint32_t(a)))); };
            return { one(r.pitch), one(r.yaw), one(r.roll) };
        }
        int32_t Plus(int32_t a, int32_t b) { return int32_t(uint32_t(a) + uint32_t(b)); }
        Rotator Less(const Rotator& a, const Rotator& b) { return { Plus(a.pitch, -b.pitch), Plus(a.yaw, -b.yaw), Plus(a.roll, -b.roll) }; }

        ScriptObject* PlayersBody(ScriptMachine& m, ScriptObject& camera)
        {
            ScriptObject* const player = m.Use(Field<ScriptObject*>(m, camera, u"PCOwner"));
            return player ? m.Use(Field<ScriptObject*>(m, *player, u"Pawn")) : nullptr;
        }

        // 82B494C8, function 324: what the sticks ask for, by the speeds of a way to look
        Rotator AskedOf(ScriptMachine& m, ScriptObject& mode, const Rotator& input)
        {
            return { WholeNumber(Field<float>(m, mode, u"VerticalSpeedRate") * float(input.pitch)), WholeNumber(float(input.yaw) * Field<float>(m, mode, u"HorizontalSpeedRate")), input.roll };
        }
        Rotator Sum(const Rotator& a, const Rotator& b) { return { Plus(a.pitch, b.pitch), Plus(a.yaw, b.yaw), Plus(a.roll, b.roll) }; }
        void AddTurn(ScriptMachine& m, ScriptObject& mode, const Rotator& input)
        {
            Rotator& now = Field<Rotator>(m, mode, u"Rotation");
            now = Sum(now, AskedOf(m, mode, input));
        }
        // An angle within two limits in degrees; the lower one counts if they are the wrong way round
        int32_t Within(ScriptMachine& m, ScriptObject& mode, int32_t angle, const char16_t* most, const char16_t* least)
        {
            return std::max(std::min(angle, WholeNumber(Field<float>(m, mode, most) * kUnits)), WholeNumber(Field<float>(m, mode, least) * kUnits));
        }
        void TurnWithin(ScriptMachine& m, ScriptObject& mode, Rotator& now, const Rotator& by)
        {
            now.pitch = Within(m, mode, Plus(now.pitch, by.pitch), u"AngleUpLimit", u"AngleDownLimit");
            now.yaw = Within(m, mode, Plus(now.yaw, by.yaw), u"AngleRightLimit", u"AngleLeftLimit");
        }

        // 82B4CAA0: through a door that is ajar
        void TurnAtDoor(ScriptMachine& m, ScriptObject& mode, const Rotator& input)
        {
            Rotator& own = Field<Rotator>(m, mode, u"LocalRotation");
            TurnWithin(m, mode, own, input);
            Field<Rotator>(m, mode, u"Rotation") = Sum(Field<Rotator>(m, mode, u"CameraRotation"), own);
        }

        // 82B51EB0: while the player pushes something. Without the sticks the view soon goes back to straight ahead.
        void TurnAtPushed(ScriptMachine& m, ScriptObject& mode, float seconds, const Rotator& input)
        {
            Rotator& own = Field<Rotator>(m, mode, u"LocalRotation");
            TurnWithin(m, mode, own, AskedOf(m, mode, input));
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, mode, u"Camera"));
            if (!camera)
                throw ScriptError("a way to look without its camera");
            if (ScriptObject* body = PlayersBody(m, *camera))
                Field<Rotator>(m, mode, u"Rotation") = { 0, Field<Rotator>(m, *body, u"Rotation").yaw, 0 };
            float& wait = Field<float>(m, mode, u"LocalRotationZeroTimer");
            if (input.pitch != 0 || input.yaw != 0)
            {
                wait = 0.75f;
                return;
            }
            wait -= seconds;
            if (!(wait < kNothing))
                return;
            wait = 0.0f;
            const float left = 1.0f - (seconds < 0.5f ? seconds * 2.0f : 1.0f);
            const auto back = [&](int32_t angle) { return WholeNumber(float(angle) * kDegrees * left * kUnits); };
            own.pitch = back(own.pitch), own.yaw = back(own.yaw);
        }

        // 82B4DFE8: around the player. Somebody who walks to a side turns the view there slowly, unless the player turns it.
        void TurnOrbit(ScriptMachine& m, ScriptObject& mode, float seconds, const Rotator& input)
        {
            const auto f = [&](const char16_t* name) -> float& { return Field<float>(m, mode, name); };
            Rotator& now = Field<Rotator>(m, mode, u"Rotation");
            Field<Rotator>(m, mode, u"PrevRotation") = now;
            AddTurn(m, mode, input);
            now.pitch = Within(m, mode, now.pitch, u"AngleUpLimit", u"AngleDownLimit");
            if (!Field<bool>(m, mode, u"bAllowInputRotation"))
                return;
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, mode, u"Camera"));
            if (!camera)
                throw ScriptError("a way to look without its camera");
            ScriptObject* const body = As(m, PlayersBody(m, *camera), u"SHGame.SHPawn");
            if (!body)
                return;
            const Vector &stick = Field<Vector>(m, *body, u"InputMove"), &way = Field<Vector>(m, *body, u"Velocity");
            const float push = MulAdd(stick.y, stick.y, stick.x * stick.x);
            float &speed = f(u"InputRotationSpeed"), &wait = f(u"AllowInputRotationDelay");
            const auto usual_wait = [&] { // of the class itself, 82B3A108
                const DefinitionId id = m.Program().Find(u"SHGame.CameraModeOrbit");
                return Field<float>(m, *m.DefaultObject(m.World().Refer(id.package, id.object)), u"AllowInputRotationDelay");
            };
            if (input.yaw != 0)
                speed = 0.0f, wait = usual_wait();
            else if (push > kNothing && (Field<bool>(m, mode, u"bAllowInputRotationInStand") || MulAdd(way.y, way.y, way.x * way.x) > 25.0f))
            {
                const float scale = 1.0f / std::sqrt(push);
                const float x = stick.x * scale, y = stick.y * scale, z = stick.z * scale;
                const Matrix a = Matrix::FromRotationAndOrigin({ 0, now.yaw, 0 }, {});
                const auto one = [&](size_t i) { return MulAdd(a.m[3][i], 0.0f, MulAdd(a.m[0][i], x, MulAdd(a.m[2][i], z, a.m[1][i] * y))); };
                Field<Vector>(m, mode, u"DstDirection") = { one(0), one(1), one(2) };
                const float aside = std::fabs(y);
                if (!Field<bool>(m, mode, u"bDoNotRotateWhenOppositeMove"))
                    speed = (1.0f - x) * 0.5f;
                else if (!(x < 0.0f))
                    speed = aside - 0.5f >= 0.0f ? aside : 0.5f;
                else
                    speed = aside > 0.2f ? aside : 0.0f;
                const float left = wait - seconds;
                wait = -left >= 0.0f ? 0.0f : left;
                const float usual = usual_wait();
                speed *= usual > kNothing ? 1.0f - wait / usual : 1.0f;
            }
            if (!(speed > kNothing))
                return;
            const Matrix a = Matrix::FromRotationAndOrigin({ 0, now.yaw, 0 }, {}); // 8234FF38
            const float time = f(u"InputRotationTime");
            now.yaw = ToRotator(AlongArc({ a.m[0][0], a.m[0][1], a.m[0][2] }, Field<Vector>(m, mode, u"DstDirection"), speed / (time > kNothing ? time : 0.8f) * seconds)).yaw;
            if (push < kNothing)
            {
                const float slows = f(u"InputRotationSpeedTime");
                speed = LessMul(speed, seconds < slows ? seconds / slows : 1.0f, speed);
            }
        }

        // 82B52440: beside a target, which the view turns to by itself
        void TurnBeside(ScriptMachine& m, ScriptObject& mode, float seconds, Rotator input)
        {
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, mode, u"Camera"));
            if (!camera)
                throw ScriptError("a way to look without its camera");
            ScriptObject *const target = m.Use(Field<ScriptObject*>(m, *camera, u"CameraTarget")), *const body = target ? PlayersBody(m, *camera) : nullptr;
            if (body)
            {
                const Vector &there = Field<Vector>(m, *target, u"Location"), &here = Field<Vector>(m, *body, u"Location");
                const Rotator to = ToRotator({ there.x - here.x, there.y - here.y, there.z - here.z });
                Rotator& now = Field<Rotator>(m, mode, u"Rotation");
                const float degrees = std::fabs(float(Near(Less(to, Near(now))).yaw) * kDegrees), lasts = degrees * Field<float>(m, mode, u"TargetRotationTime") * 0x1.6c16c2p-8f; // 1 / 180
                now.yaw = BetweenTurns(now, to, seconds < lasts ? seconds / lasts : 1.0f).yaw;
                input.yaw = 0;
            }
            TurnOrbit(m, mode, seconds, input);
        }

        // Function 304 of a way to look
        void Turn(ScriptMachine& m, ScriptObject& mode, float seconds, const Rotator& input)
        {
            if (Is(m, mode, u"SHGame.CameraModeOrbit"))
            {
                if (Is(m, mode, u"SHGame.CameraModeStrafe"))
                    return TurnBeside(m, mode, seconds, input);
                const bool fights = Is(m, mode, u"SHGame.CameraModeCombat"); // 82B4A430
                if (fights && Field<bool>(m, mode, u"bEnableFinishAttackFOV"))
                    return;
                TurnOrbit(m, mode, seconds, input);
                if (fights && input.yaw != 0)
                    Field<bool>(m, mode, u"bDisableTargetRotation") = true;
                if (Is(m, mode, u"SHGame.CameraModeMove")) // 82B4D308
                    Field<float>(m, mode, u"InputViewAngularSpeed") = float(input.yaw) * kDegrees * (seconds > kNothing ? 1.0f / seconds : 0.0f);
                return;
            }
            for (const char16_t* still : { u"SHGame.CameraModeDeath", u"SHGame.CameraModeFixedEye", u"SHGame.CameraModeLinked", u"SHGame.CameraModePath", u"SHGame.CameraModeReverse" }) // 82A0BD40
                if (Is(m, mode, still))
                    return;
            if (Is(m, mode, u"SHGame.CameraModeDoorExt"))
                return TurnAtDoor(m, mode, input);
            if (Is(m, mode, u"SHGame.CameraModePushObject"))
                return TurnAtPushed(m, mode, seconds, input);
            if (Is(m, mode, u"SHGame.CameraModeTrajectory")) // 82B52690
                return TurnWithin(m, mode, Field<Rotator>(m, mode, u"LocalRotation"), AskedOf(m, mode, input));
            if (Is(m, mode, u"SHGame.CameraModeFixed")) // 82B4CBE0
            {
                Rotator& now = Field<Rotator>(m, mode, u"Rotation");
                const Rotator by = AskedOf(m, mode, input);
                now.pitch = Within(m, mode, Plus(now.pitch, by.pitch), u"AngleUpLimit", u"AngleDownLimit"), now.yaw = Plus(now.yaw, by.yaw);
                return;
            }
            AddTurn(m, mode, input); // 82B49528
        }

        // Function 312, 82B495A0: a way to look only counts for the turn to the sides
        Rotator TurnedBy(ScriptMachine& m, ScriptObject& mode)
        {
            if (Is(m, mode, u"SHGame.CameraModeTrajectory")) // 82B527A0: as the body is
            {
                ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, mode, u"Camera"));
                if (!camera)
                    throw ScriptError("a way to look without its camera");
                if (ScriptObject* body = PlayersBody(m, *camera))
                    return { 0, Field<Rotator>(m, *body, u"Rotation").yaw, 0 };
            }
            return { 0, Field<Rotator>(m, mode, u"Rotation").yaw, 0 };
        }

        // 82B44F60: one sound begins unless it plays, and the other one ends. 82B439C0 has the second part four times.
        void Quiet(ScriptMachine& m, EngineState& state, ScriptObject& actor, const char16_t* name)
        {
            ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, actor, name));
            if (sound && Field<ScriptObject*>(m, *sound, u"SoundCue") && Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished") &&
                !(Field<float>(m, *sound, u"PlaybackTime") < Field<float>(m, *sound, u"FadeOutStopTime")))
                FadeSoundOut(m, state, *sound, Field<float>(m, actor, u"AudioComponent_FadeOutTime"), 0.0f);
        }
    }

    void CameraParts::Heard(ScriptMachine& m, EngineState& state, ScriptObject& actor, int32_t way, const char16_t* more, const char16_t* less)
    {
        if (way == 0)
            return Quiet(m, state, actor, more), Quiet(m, state, actor, less);
        ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, actor, way > 0 ? more : less));
        if (sound && Field<ScriptObject*>(m, *sound, u"SoundCue") && !(Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished") &&
                                                                     Field<float>(m, *sound, u"PlaybackTime") > Field<float>(m, *sound, u"FadeOutStopTime")))
            FadeSoundIn(m, state, *sound, Field<float>(m, actor, u"AudioComponent_FadeInTime"), 1.0f);
        Quiet(m, state, actor, way > 0 ? less : more);
    }

    namespace
    {
        // Function 888 of a level's camera, 82B439C0: the sticks turn it within its limits, and something else along with it, such as a searchlight
        void TurnLevelsCamera(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Rotator& input)
        {
            if (!Field<bool>(m, actor, u"bRotationControlledByPlayerCamera"))
                return;
            struct Names
            {
                const char16_t *now, *up, *down, *right, *left, *vertical, *horizontal;
            };
            const auto turn = [&](const Names& n) {
                const auto f = [&](const char16_t* name) { return Field<float>(m, actor, name); };
                Rotator& now = Field<Rotator>(m, actor, n.now);
                const Rotator was = now;
                const Rotator to = Near(Sum(was, { WholeNumber(f(n.vertical) * float(input.pitch)), WholeNumber(f(n.horizontal) * float(input.yaw)), input.roll }));
                const auto within = [&](int32_t angle, float least, float most) {
                    const float a = float(angle) * kDegrees;
                    return WholeNumber((a < least ? least : a < most ? a : most) * kUnits);
                };
                now = { within(to.pitch, f(n.down), f(n.up)), within(to.yaw, f(n.left), f(n.right)), to.roll };
                return Less(now, was);
            };
            const Rotator by = turn({ u"LocalRotation", u"AngleUpLimit", u"AngleDownLimit", u"AngleRightLimit", u"AngleLeftLimit", u"VerticalSpeedRate", u"HorizontalSpeedRate" });
            const auto of = [](const Rotator& r) { return Matrix::FromRotationAndOrigin(r, {}); };
            Rotator to = Field<Rotator>(m, actor, u"Rotation");
            if (ScriptObject* base = m.Use(Field<ScriptObject*>(m, actor, u"Base")))
            {
                const Matrix below = of(Field<Rotator>(m, *base, u"Rotation"));
                if (Field<bool>(m, actor, u"bHardAttach"))
                {
                    Rotator& on_it = Field<Rotator>(m, actor, u"RelativeRotation");
                    on_it = Near(Sum(on_it, by));
                    to = (of(on_it) * below).ToRotator();
                }
                else
                    to = (of(Sum((of(to) * below.Inverse()).ToRotator(), by)) * below).ToRotator();
            }
            else
                to = Sum(to, by);
            MoveActor(m, state, actor, {}, to);
            if (ScriptObject* led = m.Use(Field<ScriptObject*>(m, actor, u"ControlledActor")))
            {
                const Rotator with = turn({ u"ControlledActorRotation", u"ControlledActorAngleUpLimit", u"ControlledActorAngleDownLimit", u"ControlledActorAngleRightLimit", u"ControlledActorAngleLeftLimit",
                                            u"ControlledActorVerticalSpeedRate", u"ControlledActorHorizontalSpeedRate" });
                MoveActor(m, state, *led, {}, Sum(Field<Rotator>(m, *led, u"Rotation"), with));
                led = m.Use(Field<ScriptObject*>(m, actor, u"ControlledActor"));
                if (Field<bool>(m, actor, u"bAttachCameraToControlledActor"))
                {
                    if (!led)
                        throw ScriptError("a camera on nothing");
                    const Matrix a = ActorToWorld(m, *led);
                    const Vector at = Field<Vector>(m, actor, u"LocalOffsetToControlledActor");
                    const auto one = [&](size_t i) { return MulAdd(at.x, a.m[0][i], MulAdd(a.m[2][i], at.z, a.m[1][i] * at.y)) + a.m[3][i]; };
                    PutAt(m, state, actor, { one(0), one(1), one(2) });
                }
            }
            CameraParts::Heard(m, state, actor, by.yaw, u"AudioComponent_TurnRight", u"AudioComponent_TurnLeft");
            CameraParts::Heard(m, state, actor, by.pitch, u"AudioComponent_TurnUp", u"AudioComponent_TurnDown");
        }
    }

    Rotator BetweenTurns(const Rotator& from, const Rotator& to, float part)
    {
        if (!(part > 0.0f))
            return from;
        if (part >= 1.0f)
            return to;
        const Rotator a = Near(from), d = Near(Less(Near(to), a));
        const auto one = [&](int32_t start, int32_t way) { return Plus(WholeNumber(float(way) * part), start); };
        return Near({ one(a.pitch, d.pitch), one(a.yaw, d.yaw), one(a.roll, d.roll) });
    }

    // 82B462E8
    void TurnCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, Rotator& view, Rotator& input)
    {
        int32_t& tag = Field<int32_t>(m, camera, u"UpdateTag");
        tag = Plus(tag, 1);
        if (Field<bool>(m, camera, u"bDebugCamera"))
            throw NotWritten("a camera that flies for the makers");
        Field<Rotator>(m, camera, u"InputRotation") = input;
        ScriptObject* const active = m.Use(ActiveMode(m, camera));
        const bool own_view = active && (Is(m, *active, u"SHGame.CameraModeFixedEye") || Is(m, *active, u"SHGame.CameraModeLinked")); // function 340
        const ScriptArray &paths = Field<ScriptArray>(m, camera, u"CameraPaths"), &actors = Field<ScriptArray>(m, camera, u"CameraActors"), &blends = Field<ScriptArray>(m, camera, u"CameraBlendList");
        const auto one = [&](const char16_t* list, const ScriptArray& all, int32_t i) { return InList(m, camera, list, all, i); };
        const auto mode_of = [&](const Members& blend) -> ScriptObject& {
            ScriptObject* const mode = m.Use(blend.Get<ScriptObject*>(u"CameraMode"));
            if (!mode)
                throw ScriptError("a blend without a way to look");
            return *mode;
        };
        bool alone = true;
        for (int32_t i = 0; i < paths.count; i++)
            alone = alone && !(one(u"CameraPaths", paths, i).Get<float>(u"TargetWeight") > 0.0f);
        for (int32_t i = 0; i < actors.count; i++)
            alone = alone && !(one(u"CameraActors", actors, i).Get<float>(u"TargetWeight") > 0.0f);
        for (int32_t i = 0; i < blends.count; i++)
        {
            const Members blend = one(u"CameraBlendList", blends, i);
            ScriptObject& mode = mode_of(blend);
            if (int32_t& done = Field<int32_t>(m, mode, u"UpdateTag"); done != tag)
            {
                Turn(m, mode, seconds, alone && &mode == active ? input : Rotator{});
                done = tag;
            }
            view = BetweenTurns(view, TurnedBy(m, mode), i == 0 ? 1.0f : blend.Get<float>(u"Weight"));
        }
        for (int32_t i = 0; i < paths.count; i++)
        {
            const Members blend = one(u"CameraPaths", paths, i);
            Turn(m, mode_of(blend), seconds, input);
            if (!own_view)
                view = BetweenTurns(view, TurnedBy(m, mode_of(blend)), blend.Get<float>(u"Weight"));
        }
        for (int32_t i = 0; i < actors.count; i++)
        {
            const Members blend = one(u"CameraActors", actors, i);
            ScriptObject* const actor = m.Use(blend.Get<ScriptObject*>(u"CameraActor"));
            if (!actor)
                continue;
            if (Is(m, *actor, u"SHGame.SHCameraActor"))
                TurnLevelsCamera(m, state, *actor, input);
            if (blend.Get<bool>(u"bCinematicMode"))
                continue;
            view = BetweenTurns(view, LookFromEyes(m, *actor, {}), blend.Get<float>(u"Weight"));
        }
        input = {};
    }
}
