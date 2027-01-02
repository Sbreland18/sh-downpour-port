// The ways of the player's camera to look (SHGame.CameraMode): from where, to where and how wide each of them sees at a moment.

#include "camera_parts.h"
#include "character_parts.h"
#include "components.h"
#include "curves.h"
#include "poses.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace CameraParts;

    namespace
    {
        constexpr float kNearlyNothing = 0x1.5798eep-27f; // 1e-8, as a float
        constexpr double kSmall = 0x1.a36e2eb1c432dp-14;  // 0.0001
        constexpr uint32_t kInTheWay = kTracePawns | kTraceMovers | kTraceLevel | kTraceVolumes | kTraceOthers | kTraceLevelGeometry | kTraceTerrain;
        static_assert(kInTheWay == 8351);

        float Part(float seconds, float time) { return seconds < time ? seconds / time : 1.0f; } // of a change that takes a while

        Matrix Turn(const Rotator& r) { return Matrix::FromRotationAndOrigin(r, {}); }
        const Matrix& PlayerFrame(ScriptMachine& m, ScriptObject& camera) { return Field<Matrix>(m, camera, u"PawnMatrix"); }
        Rotator SeenNow(ScriptMachine& m, ScriptObject& camera) { return Inside(m, camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation"); } // function 972
        Vector SeenFrom(ScriptMachine& m, ScriptObject& camera) { return Inside(m, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"); }   // function 968

        // With a length of 1. `square` is that of the length now; every place adds it up in its own order.
        Vector Unit(const Vector& v, float square)
        {
            if (square == 1.0f)
                return v;
            if (square < kNearlyNothing)
                return {};
            const float by = float(1.0 / std::sqrt(double(square)));
            return { v.x * by, v.y * by, v.z * by };
        }

        // 82B46C80: how much wider than usual a mode sees
        float WidthScale(ScriptMachine& m, ScriptObject& mode)
        {
            ScriptObject& camera = CameraOf(m, mode);
            const float scale = Field<float>(m, camera, u"CameraFOVModifier");
            const ScriptArray& classes = Field<ScriptArray>(m, camera, u"CameraFOVModifierClasses");
            if (scale == 1.0f || classes.count <= 0)
                return scale;
            for (int32_t i = 0; i < classes.count; i++)
                if (Counts(m, mode, Steps::At(classes, i)))
                    return scale;
            return 1.0f;
        }

        // 82B49DC0: a place at the player that is certainly in no wall, on the camera's side of them
        Vector SafePoint(ScriptMachine& m, ScriptObject& mode, const Matrix& player, const Vector& eye)
        {
            const Vector& safe = Field<Vector>(m, mode, u"SafeLocation");
            const float square = MulAdd(safe.y, safe.y, safe.x * safe.x);
            if (!(square > kSmall))
                return FromPlayer(player, safe);
            const Vector origin = Origin(player);
            Vector way{ eye.x - origin.x, eye.y - origin.y, 0.0f };
            way = Unit(way, MulAdd(way.y, way.y, way.x * way.x));
            const float length = std::sqrt(square);
            const auto& up = player.m[2];
            return { (up[0] * safe.z + origin.x) + way.x * length, (up[1] * safe.z + origin.y) + way.y * length, (up[2] * safe.z + origin.z) + way.z * length };
        }

        // The eye as a mode is turned, relative to the point that it turns around
        Matrix EyeOf(ScriptMachine& m, ScriptObject& mode) { return Field<Matrix>(m, mode, u"CameraMatrix") * Turn(Field<Rotator>(m, mode, u"Rotation")); }
        Vector PivotOf(ScriptMachine& m, ScriptObject& mode) { return FromPlayer(PlayerFrame(m, CameraOf(m, mode)), Field<Vector>(m, mode, u"PivotLocation")); }

        void Clear(ScriptMachine& m, EngineState& state, ScriptObject& mode, Look& look)
        {
            if (KeepsClear(m, mode))
                KeepClear(m, state, mode, look.target, look.at);
        }

        // 82B495D0
        Look Plain(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            const Matrix eye = EyeOf(m, mode);
            Look look;
            look.at = Origin(eye) + PivotOf(m, mode);
            look.turned = eye.ToRotator();
            look.target = SafePoint(m, mode, PlayerFrame(m, CameraOf(m, mode)), look.at);
            look.fov = WidthScale(m, mode) * Field<float>(m, mode, u"FOV");
            Clear(m, state, mode, look);
            return look;
        }

        // 82B4DC08: how far somebody can go before something is in their way, as a part of it
        float FreeWay(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& from, const Vector& by)
        {
            const float step = Field<float>(m, person, u"MaxStepHeight") * 0.5f;
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, person, u"CylinderComponent"));
            if (!body)
                throw ScriptError("somebody without a size");
            const Vector start{ from.x, from.y, from.z + step }, end{ by.x + from.x, by.y + from.y, by.z + start.z };
            const float radius = Field<float>(m, *body, u"CollisionRadius");
            const auto hit = FirstInWay(m, state, person, start, end, { radius, radius, Field<float>(m, *body, u"CollisionHeight") - step }, kInTheWay);
            return hit ? hit->time : 1.0f;
        }

        // 82B4DAE0: the axis of a turn, and its angle as the original finds it: from the square of the sine
        Vector AxisOf(const Quaternion& q, float& angle)
        {
            const float square = MulAdd(q.z, q.z, MulAdd(q.x, q.x, q.y * q.y));
            angle = 0.0f;
            if (!(square > kNothing))
                return { 1.0f, 0.0f, 0.0f };
            const float by = float(1.0 / double(std::sqrt(square)));
            angle = float(Asin(double(square < -1.0f ? -1.0f : square < 1.0f ? square : 1.0f))) * 2.0f;
            return { q.x * by, q.y * by, q.z * by };
        }

        // 82B4E708: something that will be between the camera and the player in 0.3 seconds already brings it closer
        void Foresee(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds, const Matrix& eye)
        {
            ScriptObject& camera = CameraOf(m, mode);
            if (!KeepsClear(m, mode) || !(seconds > kNothing) || ActiveMode(m, camera) != &mode)
                return;
            ScriptObject* const person = PawnOf(m, camera);
            if (!person)
                throw ScriptError("a camera around nobody");
            constexpr float kAhead = 0x1.333334p-2f; // 0.3 seconds
            const Matrix& player = PlayerFrame(m, camera);
            const Vector& velocity = Field<Vector>(m, *person, u"Velocity");
            const float speed = std::sqrt(MulAdd(velocity.z, velocity.z, MulAdd(velocity.x, velocity.x, velocity.y * velocity.y)));
            const bool moves = speed > kNothing;
            Vector direction;
            if (moves)
            {
                const float by = 1.0f / speed;
                direction = { velocity.x * by, velocity.y * by, velocity.z * by };
            }
            const Rotator &now = Field<Rotator>(m, mode, u"Rotation"), &before = Field<Rotator>(m, mode, u"PrevRotation");
            float angle;
            const Vector axis = AxisOf(ToQuaternion(Turn({ Plus(now.pitch, -before.pitch), Plus(now.yaw, -before.yaw), Plus(now.roll, -before.roll) })), angle);
            const bool turns = angle > kNothing;
            if (!moves && !turns)
                return;

            const Vector pivot = PivotOf(m, mode);
            float ahead = 0.0f, turn = 0.0f;
            if (moves)
            {
                const float way = speed * kAhead;
                ahead = 100.0f - way >= 0.0f ? 100.0f : way; // at least that far
            }
            if (ahead > 0.0f)
                ahead = FreeWay(m, state, *person, Origin(player), { direction.x * ahead, direction.y * ahead, direction.z * ahead }) * ahead;
            if (turns)
            {
                constexpr float kLeast = 0x1.0c1524p-1f; // 30 degrees
                const float way = (angle / seconds) * kAhead;
                turn = kLeast - way >= 0.0f ? kLeast : way;
            }
            const Vector arm = Origin(Field<Matrix>(m, mode, u"CameraMatrix"));
            const float reach = std::sqrt(MulAdd(arm.y, arm.y, MulAdd(arm.x, arm.x, arm.z * arm.z)));
            const int32_t steps = std::min(WholeNumber(MulAdd(reach, turn, ahead) / (Field<float>(m, camera, u"CameraRadius") * 2.0f) + 0.5f), 5);
            float closest = 1.0f, when = kAhead;
            for (int32_t i = 1; i <= steps; i++)
            {
                const float part = float(i) / float(steps);
                Matrix there = eye, body = player;
                Vector around = pivot;
                if (turns)
                {
                    const float half = (part * turn) * 0.5f, sine = float(Sin(double(half))), cosine = float(Cos(double(half)));
                    there = eye * ToMatrix({ axis.x * sine, axis.y * sine, axis.z * sine, cosine });
                }
                if (moves)
                {
                    const float way = part * ahead;
                    const Vector by{ way * direction.x, direction.y * way, direction.z * way };
                    body.m[3][0] = body.m[3][0] + by.x, body.m[3][1] = body.m[3][1] + by.y, body.m[3][2] = body.m[3][2] + by.z;
                    around = by + pivot;
                }
                const Vector at = Origin(there) + around, target = SafePoint(m, mode, body, at);
                Vector free = at;
                float left = 1.0f;
                if (KeepClear(m, state, mode, target, free))
                {
                    const float whole = std::sqrt(SquareXzy(Less(at, target)));
                    left = whole > kNothing ? std::sqrt(SquareXzy(Less(free, target))) / whole : 0.0f;
                }
                if (left < closest)
                    closest = left, when = part * kAhead;
            }
            float& distance = Field<float>(m, mode, u"CollisionTime");
            distance = MulAdd(closest - distance, Part(seconds, when), distance);
        }

        // What modes around the player have in common
        Look Around(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            const Matrix eye = EyeOf(m, mode);
            Foresee(m, state, mode, seconds, eye);
            Look look;
            look.at = Origin(eye) + PivotOf(m, mode);
            look.turned = eye.ToRotator();
            look.target = SafePoint(m, mode, PlayerFrame(m, CameraOf(m, mode)), look.at);
            if (const float distance = Field<float>(m, mode, u"CollisionTime"); distance < 1.0f)
            {
                const Vector way = Less(look.at, look.target);
                look.at = { way.x * distance + look.target.x, way.y * distance + look.target.y, way.z * distance + look.target.z };
            }
            return look;
        }

        // 82B4E390
        Look Orbit(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            Look look = Around(m, state, mode, seconds);
            look.fov = WidthScale(m, mode) * Field<float>(m, mode, u"FOV");
            KeepClear(m, state, mode, look.target, look.at);
            return look;
        }

        // 82B4D398: somebody who runs is seen from farther away, the camera moves with their steps and looks a little to where they go
        Look Moving(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            ScriptObject& camera = CameraOf(m, mode);
            ScriptObject* const person = As(m, PawnOf(m, camera), u"SHGame.SHPawn");
            if (!person)
                throw ScriptError("a camera that moves with nobody");
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, mode, name); };
            float sway = 0.0f, fov = number(u"FOV");
            if (Field<bool>(m, mode, u"bAffectedByPawnSpeed"))
            {
                float speed = 0.0f;
                if (Field<bool>(m, *person, u"bNormalizedMoveVelocity"))
                {
                    const Vector& v = Field<Vector>(m, *person, u"MoveVelocity");
                    speed = std::sqrt(MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y))) - 1.0f;
                    speed = speed < 0.0f ? 0.0f : speed < 1.0f ? speed : 1.0f;
                }
                float &ratio = number(u"SpeedRatio"), &wanted = number(u"TargetSpeedRatio"), &time = number(u"SpeedRatioInterpTime");
                if (const float change = std::fabs(speed - wanted); change > 0.0f)
                {
                    wanted = speed;
                    time = change * 0x1.333334p-2f;
                }
                if (seconds < time)
                {
                    const float part = seconds / time;
                    time = time - seconds;
                    ratio = MulAdd(wanted - ratio, part, ratio);
                }
                else
                    ratio = wanted;
                fov = MulAdd(number(u"MaxSpeedFOV") - fov, ratio, fov);
                if (number(u"BobAmplitude") > 0.0f && ratio > 0.0f)
                {
                    float wave = 0.0f;
                    ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *person, u"Mesh"));
                    if (ScriptObject* const tree = As(m, mesh ? Field<ScriptObject*>(m, *mesh, u"Animations") : nullptr, u"Engine.AnimTree")) // function 376
                    {
                        const ScriptArray& groups = Field<ScriptArray>(m, *tree, u"AnimGroups");
                        const ScriptName walking = m.NameFrom(u"Locomotion");
                        for (int32_t i = 0; i < groups.count; i++)
                            if (const Members group = InList(m, *tree, u"AnimGroups", groups, i); group.Get<ScriptName>(u"GroupName") == walking)
                                wave = float(Sin(double(float(double(group.Get<float>(u"SynchPctPosition")) * 6.283185307179586))));
                    }
                    sway = (ratio * number(u"BobAmplitude")) * wave;
                }
                if (ScriptObject* const usual = As(m, m.DefaultObject(Field<ScriptObject*>(m, mode, u"Class")), u"SHGame.CameraModeMove"))
                {
                    const Vector from = Field<Vector>(m, *usual, u"CameraOffset"), way = Less(Field<Vector>(m, mode, u"MaxSpeedCameraOffset"), from);
                    const Vector to{ way.x * ratio + from.x, way.y * ratio + from.y, way.z * ratio + from.z };
                    if (Vector& offset = Field<Vector>(m, mode, u"CameraOffset"); !(to == offset))
                    {
                        offset = to;
                        PlaceEye(m, mode);
                    }
                }
            }

            float push = Field<Vector>(m, *person, u"InputMove").x;
            push = push * push;
            push = push < 0.0f ? 0.0f : push < 1.0f ? push : 1.0f;
            const auto forwards = Turn(SeenNow(m, camera)).m[0], body = PlayerFrame(m, camera).m[0];
            const float side = MulAdd(forwards[0], body[0], MulAdd(forwards[2], body[2], forwards[1] * body[1])) > 0.0f ? 1.0f : -1.0f;
            float turning = number(u"InputViewAngularSpeed") * 0x1.6c16c2p-7f; // of 90 degrees a second
            turning = turning < -1.0f ? -1.0f : turning < 1.0f ? turning : 1.0f;
            float& aside = number(u"MoveYawRatio");
            const float change = (turning * side) * push - aside;
            aside = MulAdd(change, Part(seconds, std::fabs(change) * 0.5f), aside);

            Look look = Around(m, state, mode, seconds);
            Clear(m, state, mode, look);
            if (std::fabs(sway) > 0.0f || std::fabs(aside) > 0.0f)
            {
                look.turned.roll = Plus(WholeNumber(sway * kUnits), look.turned.roll);
                look.turned.yaw = Plus(WholeNumber((number(u"MaxMoveYaw") * aside) * kUnits), look.turned.yaw);
            }
            look.fov = WidthScale(m, mode) * fov;
            return look;
        }

        // ---- Fights ----

        constexpr const char16_t* kFight = u"SHGame.CameraModeCombat";
        float Usual(ScriptMachine& m, const char16_t* name) { return Field<float>(m, *m.DefaultObject(ClassNamed(m, kFight)), name); }

        // 82B4B2C0: how long it takes to turn to somewhere
        float TimeToTurn(ScriptMachine& m, ScriptObject& mode, const Rotator& to)
        {
            constexpr float kLeast = 0x1.99999ap-4f;
            const float way = std::fabs(Persons::DegreesTo(to, Field<Rotator>(m, mode, u"Rotation")));
            const float time = (Usual(m, u"TargetRotationInterpTime") * way) * 0x1.6c16c2p-8f;
            return time - kLeast >= 0.0f ? time : kLeast;
        }

        // 82B4B0B8: how much of its distance a camera has if it is turned like this
        float DistanceAt(ScriptMachine& m, EngineState& state, ScriptObject& mode, const Rotator& turned)
        {
            const Rotator& now = Field<Rotator>(m, mode, u"Rotation");
            const Vector pivot = PivotOf(m, mode);
            Vector at = Origin(Field<Matrix>(m, mode, u"CameraMatrix") * Turn({ now.pitch, turned.yaw, now.roll })) + pivot;
            const float length = std::sqrt(SquareXzy(Less(at, pivot)));
            if (!(length > kSmall) || !KeepClear(m, state, mode, pivot, at))
                return 1.0f;
            return std::sqrt(SquareXzy(Less(at, pivot))) / length;
        }

        Rotator Aside(const Rotator& r, int32_t yaw) { return { r.pitch, Plus(r.yaw, yaw), r.roll }; }

        // 82B4AEA8: a turn that still shows an attack and has more of the distance than `best`
        Rotator BetterTurn(ScriptMachine& m, EngineState& state, ScriptObject& mode, const Rotator& attack, const Rotator& wanted, float& best)
        {
            constexpr float kEnough = 0x1.ccccccp-1f;
            const int32_t off = WholeNumber(Field<float>(m, mode, u"ViewAngle") * kUnits);
            Rotator a = Near(Aside(attack, off)), b = Near(Aside(attack, -off));
            const Rotator& now = Field<Rotator>(m, mode, u"Rotation");
            if (std::fabs(Persons::DegreesTo(now, a)) > std::fabs(Persons::DegreesTo(now, b)))
                std::swap(a, b);
            Rotator r = wanted;
            const auto look = [&](const Rotator& from, const Rotator& to, int32_t steps) {
                for (int32_t i = 0; i < steps && !(best >= kEnough); i++)
                {
                    const Rotator turned = BetweenTurns(from, to, float(i) * 0.25f);
                    if (const float distance = DistanceAt(m, state, mode, turned); distance > best)
                        best = distance, r = turned;
                }
            };
            look(a, attack, 4);
            look(attack, b, 5);
            return r;
        }

        // 82B4ACA8: the player attacks, or keeps something off, to there
        void AimAt(ScriptMachine& m, ScriptObject& mode, const Rotator& to, bool exactly)
        {
            const Rotator attack = Field<Rotator>(m, mode, u"AttackRotation") = to;
            Rotator& target = Field<Rotator>(m, mode, u"TargetRotation");
            const Rotator before = target, now = Field<Rotator>(m, mode, u"Rotation");
            if (exactly)
                target = attack;
            else if (const float most = Field<float>(m, mode, u"ViewAngle"); std::fabs(Persons::DegreesTo(target, attack)) > most)
            {
                const int32_t off = WholeNumber(most * kUnits);
                const Rotator a = Aside(attack, off), b = Aside(attack, -off);
                target = Near(std::fabs(Persons::DegreesTo(now, a)) < std::fabs(Persons::DegreesTo(now, b)) ? a : b);
            }
            const float way = Persons::DegreesTo(attack, target), least = Field<float>(m, mode, u"ViewAngleBias");
            if (std::fabs(way) < least) // never straight from behind
            {
                const int32_t off = WholeNumber(least * kUnits);
                target = Near(Aside(attack, way > 0.0f ? off : -off));
            }
            if (!(target == before))
                Field<float>(m, mode, u"TargetRotationInterpTime") = TimeToTurn(m, mode, target);
        }

        // 8266DCE8
        Rotator PartWay(const Rotator& a, const Rotator& b, float part)
        {
            const auto one = [&](int32_t from, int32_t to) { return Plus(from, WholeNumber(float(Plus(to, -from)) * part)); };
            return { one(a.pitch, b.pitch), one(a.yaw, b.yaw), one(a.roll, b.roll) };
        }

        // 82B4A490: turns to what the player fights with, but not so that something is in the way
        Look Fighting(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            ScriptObject& camera = CameraOf(m, mode);
            ScriptObject* const person = As(m, PawnOf(m, camera), u"SHGame.SHPawn");
            if (!person)
                throw ScriptError("a camera for nobody's fight");
            const auto flag = [&](const char16_t* name) -> bool& { return Field<bool>(m, mode, name); };
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, mode, name); };
            const auto turn = [&](const char16_t* name) -> Rotator& { return Field<Rotator>(m, mode, name); };

            ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, *person, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent");
            ScriptObject* node = nullptr;
            if (ScriptObject* const tree = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Animations"), u"OurGameAnim.CustomAnimTree") : nullptr)
                if (const ScriptArray& children = Field<ScriptArray>(m, *tree, u"Children"); children.count != 0)
                    node = As(m, InList(m, *tree, u"Children", children, 0).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimStageNode");

            Rotator to = turn(u"AttackRotation");
            bool attacks = false, blocks = false, runs = false;
            if (flag(u"bEnableAttack") && node)
                if (ScriptObject* const attack = As(m, Persons::ActionOf(m, *node), u"SHGame.PawnActionAttack"); attack && !Persons::IsOver(m, *attack))
                {
                    const Vector way = Less(Persons::AimOf(m, state, *attack), Field<Vector>(m, *person, u"Location"));
                    if (std::fabs(double(way.x)) > kSmall || std::fabs(double(way.y)) > kSmall)
                        to = { 0, ToRotator(way).yaw, 0 }, attacks = true;
                }
            if (flag(u"bEnableBlock") && !attacks && mesh)
                if (ScriptObject* const style = Field<ScriptObject*>(m, *mesh, u"LocomotionStyle"))
                {
                    if (!style->stored)
                        throw NotWritten("a way to move that no package has");
                    if (m.Program().IsA(style->stored, m.Program().Find(u"SHGame.LocomotionStyleBlock")))
                        to = { 0, ToRotator(Field<Vector>(m, *person, u"BodyDirection")).yaw, 0 }, blocks = true;
                }
            const bool exactly = blocks && flag(u"bForceBlockDirection");
            if (attacks || blocks)
            {
                if (!flag(u"bDisableTargetRotation"))
                    AimAt(m, mode, to, exactly);
                else if ((attacks && !flag(u"bPrevTickAttackFound")) || (blocks && !flag(u"bPrevTickBlockFound")))
                {
                    turn(u"TargetRotation").yaw = turn(u"Rotation").yaw;
                    AimAt(m, mode, to, exactly);
                    flag(u"bDisableTargetRotation") = false;
                }
            }
            else if (node)
            {
                ScriptObject* moves = m.Use(Field<ScriptObject*>(m, *node, u"m_TransitionState"));
                if (!moves)
                    moves = m.Use(Field<ScriptObject*>(m, *node, u"m_ActiveState"));
                const Vector& v = Field<Vector>(m, *person, u"Velocity");
                runs = As(m, moves, u"SHGame.AnimStateMove") && MulAdd(v.x, v.x, v.y * v.y) > 2500.0f;
            }

            if (!flag(u"bDisableTargetRotation"))
            {
                Rotator& target = turn(u"TargetRotation");
                float& distance = number(u"CurrentCollDistRatio");
                distance = DistanceAt(m, state, mode, target);
                if (!(distance >= number(u"CollisionDistanceRatio")))
                    if (const Rotator better = BetterTurn(m, state, mode, turn(u"AttackRotation"), target, distance); !(better == target))
                    {
                        target = better;
                        number(u"TargetRotationInterpTime") = TimeToTurn(m, mode, target);
                    }
                Rotator& now = turn(u"Rotation");
                now.yaw = BetweenTurns(now, target, Part(seconds, number(u"TargetRotationInterpTime"))).yaw;
            }

            Look look = Orbit(m, state, mode, seconds);
            if (flag(u"bUseFocusPoint"))
            {
                float& shown = number(u"FocusPointSwitchTime");
                if (!flag(u"bDisableTargetRotation") && !runs)
                {
                    const float most = Usual(m, u"FocusPointSwitchTime"), time = shown + seconds;
                    shown = time - most >= 0.0f ? most : time;
                }
                else
                {
                    const float time = shown - seconds;
                    shown = time >= 0.0f ? time : 0.0f;
                }
                Vector &target = Field<Vector>(m, mode, u"TargetFocusPoint"), &current = Field<Vector>(m, mode, u"CurrentFocusPoint");
                const bool first = target.x == 0.0f && target.y == 0.0f && target.z == 0.0f;
                const auto axes = Turn(turn(u"AttackRotation")).m;
                const Vector& p = Field<Vector>(m, mode, u"FocusPoint");
                const auto one = [&](size_t i) { return MulAdd(axes[3][i], 0.0f, MulAdd(axes[0][i], p.x, MulAdd(axes[2][i], p.z, axes[1][i] * p.y))); };
                target = { one(0), one(1), one(2) };
                const float time = number(u"FocusPointInterpTime"), part = seconds < time && !first ? seconds / time : 1.0f;
                const Vector way = Less(target, current);
                current = { way.x * part + current.x, way.y * part + current.y, way.z * part + current.z };
                const float much = shown / Usual(m, u"FocusPointSwitchTime");
                const float closer = float(Sin(double(float(double(1.0f - number(u"CurrentCollDistRatio")) * 1.5707963267948966))));
                look.turned = BetweenTurns(look.turned, ToRotator(Less(Origin(PlayerFrame(m, camera)) + current, look.at)), closer * much);
            }
            if (flag(u"bEnableFinishAttackFOV"))
            {
                const float width = number(u"FinishAttackFOV");
                const auto to_it = [&] { return ToRotator(Less(Field<Vector>(m, mode, u"FinishAttackLocation"), look.at)); };
                const auto count_down = [&](const char16_t* name) { // which part of it is over
                    float& left = number(name);
                    left = left - seconds >= 0.0f ? left - seconds : 0.0f;
                    return 1.0f - left / Usual(m, name);
                };
                if (number(u"bFinishAttackOn") != 0.0f)
                {
                    const float part = count_down(u"FinishAttackFOVTimeIn");
                    look.fov = MulAdd(width - look.fov, part, look.fov);
                    look.turned = PartWay(look.turned, to_it(), part);
                }
                else
                {
                    flag(u"bEnableFinishAttackFOV") = number(u"FinishAttackFOVTimeOut") > seconds;
                    const float part = count_down(u"FinishAttackFOVTimeOut");
                    look.fov = MulAdd(look.fov - width, part, width);
                    look.turned = PartWay(to_it(), look.turned, part);
                }
            }
            flag(u"bPrevTickAttackFound") = attacks;
            flag(u"bPrevTickBlockFound") = blocks;
            return look;
        }

        // ---- Views of their own ----

        // 82B4CE20
        Look Fixed(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            Look look = Plain(m, state, mode);
            const auto axes = Turn(look.turned).m;
            const float right = Field<float>(m, mode, u"PanY"), up = Field<float>(m, mode, u"PanZ");
            const auto by = [&](size_t i) { return MulAdd(axes[2][i], up, MulAdd(axes[3][i] + axes[0][i], 0.0f, axes[1][i] * right)); };
            look.at = look.at + Vector{ by(0), by(1), by(2) };
            const float scale = WidthScale(m, mode);
            look.fov = look.fov * (scale > kNothing ? 1.0f / scale : 1.0f); // it is as wide as it was made
            return look;
        }

        void Roll(ScriptMachine& m, ScriptObject& mode, Look& look)
        {
            if (const float angle = Field<float>(m, mode, u"RollAngle"); std::fabs(double(angle)) > kNothing)
                look.turned.roll = Plus(WholeNumber(angle * kUnits), look.turned.roll);
        }

        // 82B4B980: another side of a contest, if something is between it and the camera
        void ChooseSide(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            Rotator &rotation = Field<Rotator>(m, mode, u"Rotation"), &target = Field<Rotator>(m, mode, u"TargetRotation"), &now = Field<Rotator>(m, mode, u"ActualRotation");
            for (int32_t i = 0; i < 6; i++)
            {
                const Rotator turned = Aside(rotation, WholeNumber((float(i) * 60.0f) * kUnits));
                Vector at = Origin(Field<Matrix>(m, mode, u"CameraMatrix") * Turn(turned)) + PivotOf(m, mode);
                const Vector from = SafePoint(m, mode, PlayerFrame(m, CameraOf(m, mode)), at), way = Less(at, from);
                const float length = std::sqrt(MulAdd(way.z, way.z, MulAdd(way.y, way.y, way.x * way.x)));
                bool free = !KeepClear(m, state, mode, from, at);
                if (!free && length > kNothing)
                {
                    const Vector left = Less(at, from);
                    free = std::sqrt(MulAdd(left.y, left.y, MulAdd(left.x, left.x, left.z * left.z))) / length > 0.75f;
                }
                if (!free)
                    continue;
                target = turned;
                break;
            }
            rotation = now = BetweenTurns(now, target, seconds < 0.5f ? seconds * 2.0f : 1.0f);
        }

        // 82B4B658: two people hold on to each other. A film moves the camera around them.
        Look Contest(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            ScriptObject& camera = CameraOf(m, mode);
            ScriptObject *const player = m.Use(Field<ScriptObject*>(m, camera, u"PCOwner")), *const person = PawnOf(m, camera);
            Field<Rotator>(m, mode, u"Rotation") = player ? Field<Rotator>(m, person ? *person : *player, u"Rotation") : Rotator{};
            Matrix& eye = Field<Matrix>(m, mode, u"CameraMatrix");
            const Matrix before = eye;
            ScriptObject* const film = m.Use(Field<ScriptObject*>(m, mode, u"CameraAnim"));
            ScriptObject* const group = film ? m.Use(Field<ScriptObject*>(m, *film, u"CameraInterpGroup")) : nullptr;
            if (const float lasts = film ? Field<float>(m, *film, u"AnimLength") : 0.0f; group && lasts > 0.0f)
            {
                ScriptObject* track = nullptr;
                const ScriptArray& tracks = Field<ScriptArray>(m, *group, u"InterpTracks");
                for (int32_t i = 0; i < tracks.count && !track; i++)
                    track = As(m, Steps::At(tracks, i), u"Engine.InterpTrackMove");
                if (track && Field<uint8_t>(m, *track, u"MoveFrame") == 1)
                {
                    float& time = Field<float>(m, mode, u"CameraAnimTime");
                    eye = eye * ToMatrix(TurnAlongCamera(m, *track, time), AlongCamera(m, *track, time));
                    if (!WorldInfo(state) || !WorldWaits(m, state))
                    {
                        time = MulAdd(Field<float>(m, mode, u"CameraAnimRate"), seconds, time);
                        while (!(time < lasts))
                            time = time - lasts;
                    }
                }
            }
            if (Field<bool>(m, mode, u"bCheckCollision"))
                ChooseSide(m, state, mode, seconds);
            Look look = Fixed(m, state, mode);
            eye = before;
            Roll(m, mode, look);
            return look;
        }

        // 82B4C088
        Look ShadeContest(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            const Matrix eye = Field<Matrix>(m, mode, u"CameraMatrix");
            Look look;
            look.at = look.target = Origin(eye);
            look.turned = eye.ToRotator();
            look.fov = WidthScale(m, mode) * Field<float>(m, mode, u"FOV");
            Clear(m, state, mode, look);
            Roll(m, mode, look);
            return look;
        }

        // 82B4D020: from an actor
        Look Linked(ScriptMachine& m, ScriptObject& mode)
        {
            Look look;
            look.fov = Field<float>(m, mode, u"FOV");
            ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, mode, u"Actor"));
            if (!actor)
            {
                ScriptObject& camera = CameraOf(m, mode);
                look.at = look.target = Field<Vector>(m, camera, u"Location");
                look.turned = Field<Rotator>(m, camera, u"Rotation");
                return look;
            }
            Vector& at = Field<Vector>(m, mode, u"ActorLocation");
            Rotator& turned = Field<Rotator>(m, mode, u"ActorRotation");
            if (Field<bool>(m, mode, u"bUpdateLocation"))
                at = Field<Vector>(m, *actor, u"Location");
            if (Field<bool>(m, mode, u"bUpdateRotation"))
                turned = Field<Rotator>(m, *actor, u"Rotation");
            const Matrix there = Matrix::FromRotationAndOrigin(Field<Rotator>(m, mode, u"RelativeRotation"), Field<Vector>(m, mode, u"RelativeTranslation")) * Matrix::FromRotationAndOrigin(turned, at);
            look.at = look.target = Origin(there);
            look.turned = there.ToRotator();
            return look;
        }

        // 82B4CB80
        Look AtDoor(ScriptMachine& m, ScriptObject& mode)
        {
            Look look;
            look.at = look.target = Field<Vector>(m, mode, u"CameraLocation");
            look.turned = Field<Rotator>(m, mode, u"Rotation");
            look.fov = Field<float>(m, mode, u"FOV");
            return look;
        }

        // 82B520C0
        Look Pushing(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            Rotator& rotation = Field<Rotator>(m, mode, u"Rotation");
            const Rotator before = rotation;
            rotation = Plus(before, Field<Rotator>(m, mode, u"LocalRotation"));
            const Look look = Plain(m, state, mode);
            rotation = before;
            return look;
        }

        // 82B52190: behind the player, however they turn
        Look Behind(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            const Matrix& player = PlayerFrame(m, CameraOf(m, mode));
            Matrix axes = player;
            axes.m[3][0] = axes.m[3][1] = axes.m[3][2] = 0.0f;
            const Matrix eye = Field<Matrix>(m, mode, u"CameraMatrix") * axes;
            Look look;
            look.at = Origin(eye) + PivotOf(m, mode);
            look.turned = eye.ToRotator();
            look.target = SafePoint(m, mode, player, look.at);
            look.fov = WidthScale(m, mode) * Field<float>(m, mode, u"FOV");
            Clear(m, state, mode, look);
            return look;
        }

        // 82B4C490: slowly around the body, and closer to it
        Look Dying(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            const Vector to = Origin(DyingBone(m, state, mode));
            Vector& bone = Field<Vector>(m, mode, u"BoneLocation");
            const float part = Part(seconds, Field<float>(m, mode, u"BoneLocationInterpTime"));
            const Vector way = Less(to, bone);
            bone = { way.x * part + bone.x, way.y * part + bone.y, way.z * part + bone.z };
            Vector& at = Field<Vector>(m, mode, u"CameraLocation");
            Rotator& turned = Field<Rotator>(m, mode, u"CameraRotation");
            const float dx = at.x - bone.x, dy = at.y - bone.y, distance = std::sqrt(MulAdd(dx, dx, dy * dy));
            if (distance > kNothing)
            {
                const float closer = LessMul(Field<float>(m, mode, u"ApproachSpeed"), seconds, distance), least = Field<float>(m, mode, u"MinDistanceToBone");
                const float scale = (least - closer >= 0.0f ? least : closer) / distance, x = dx * scale, y = dy * scale;
                const auto axes = Turn({ 0, WholeNumber((Field<float>(m, mode, u"RotationSpeed") * seconds) * kUnits), 0 }).m;
                const auto one = [&](size_t i) { return MulAdd(axes[0][i], x, MulAdd(axes[3][i] + axes[2][i], 0.0f, axes[1][i] * y)); };
                at = { one(0) + bone.x, one(1) + bone.y, one(2) + at.z };
                turned = ToRotator(Less(bone, at));
            }
            Look look;
            look.at = at;
            look.turned = turned;
            look.target = { bone.x, bone.y, bone.z + 100.0f };
            look.fov = Field<float>(m, mode, u"FOV");
            KeepClear(m, state, mode, look.target, look.at);
            return look;
        }

        // ---- Paths ----

        // 82B3E210, 82B4F6B0: how wide the film along a path is at a moment. False if it does not say.
        bool WidthOnPath(ScriptMachine& m, ScriptObject& mode, float time, float& fov)
        {
            ScriptObject* const path = m.Use(Field<ScriptObject*>(m, mode, u"CameraPath"));
            ScriptObject* const group = path ? m.Use(Field<ScriptObject*>(m, *path, u"CameraPathInterpGroup")) : nullptr;
            const ScriptArray* const tracks = group ? &Field<ScriptArray>(m, *group, u"InterpTracks") : nullptr;
            for (int32_t i = 0; tracks && i < tracks->count; i++)
            {
                ScriptObject* const track = As(m, Steps::At(*tracks, i), u"Engine.InterpTrackFloatProp");
                if (!track || Field<ScriptName>(m, *track, u"PropertyName") != m.NameFrom(u"FOVAngle"))
                    continue;
                const auto points = CurveOf<float>(m, *track, u"FloatTrack").points;
                fov = 0.0f;
                if (points.count <= 0)
                    return true;
                if (points.count == 1 || time <= points[0].time)
                    return fov = points[0].value, true;
                fov = points.Last().value;
                for (int32_t k = 1; k < points.count; k++)
                    if (const auto &a = points[k - 1], &b = points[k]; time < b.time)
                    {
                        const float gap = b.time - a.time; // straight from one to the next, whatever the curve
                        fov = a.mode == kConstant ? a.value : MulAdd(b.value - a.value, gap > 0.0f ? (time - a.time) / gap : 0.0f, a.value);
                        break;
                    }
                return true;
            }
            return false;
        }

        // Function 388, 82B4F2A0: wider or narrower with the distance to the player
        float WidthByDistance(ScriptMachine& m, ScriptObject& mode, const Vector& at, const Vector& target)
        {
            const float nearest = Field<float>(m, mode, u"TargetMinDistance"), farthest = Field<float>(m, mode, u"TargetMaxDistance");
            if (!(farthest > nearest))
                return 1.0f;
            const Vector way = Less(target, at);
            float part = (std::sqrt(MulAdd(way.x, way.x, way.y * way.y)) - nearest) / (farthest - nearest);
            part = part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f;
            const float from = Field<float>(m, mode, u"TargetMinDistanceFOVMultiplier");
            return MulAdd(Field<float>(m, mode, u"TargetMaxDistanceFOVMultiplier") - from, part, from);
        }

        // 82B507A0: how far a camera has to go along its path, less than 0 if back
        float WayTo(const Path& path, const Vector& from, int32_t i, const Best& to)
        {
            const auto length = [](const Vector& a, const Vector& b) { return std::sqrt(SquareXzy(Less(a, b))); };
            if (to.segment == i)
            {
                const Vector p = path.Point(i);
                const float way = length(to.at, from);
                return SquareXzy(Less(to.at, p)) > SquareXzy(Less(from, p)) ? way : -way;
            }
            const bool forwards = to.segment > i;
            float total = length(path.Point(forwards ? i + 1 : i), from);
            for (int32_t k = (forwards ? i : to.segment) + 1; k < (forwards ? to.segment : i); k++)
                total = length(path.Point(k + 1), path.Point(k)) + total;
            total = length(to.at, path.Point(forwards ? to.segment : to.segment + 1)) + total;
            return forwards ? total : -total;
        }

        // 82B50A50: that far along a path from a place on it
        Best GoAlong(const Path& path, const Vector& from, int32_t i, float way)
        {
            const int32_t last = path.Count() - 1;
            float left = std::fabs(way);
            Best r{ from };
            while (left > kNothing && i >= 0 && i < last)
            {
                const Vector p = path.Point(way > 0.0f ? i + 1 : i), d = Less(p, r.at);
                const float length = std::sqrt(SquareXzy(d)), rest = left - length;
                if (rest > kNothing)
                {
                    left = rest;
                    r.at = p;
                    i += way > 0.0f ? 1 : -1;
                    continue;
                }
                const float part = left / length;
                left = 0.0f;
                r.at = { r.at.x + d.x * part, r.at.y + d.y * part, r.at.z + d.z * part };
            }
            r.segment = last <= 0 || i < 0 ? 0 : std::min(i, last - 1);
            return r;
        }

        // 82B4FDF8, 82B50FA8, 82B51890
        Look OnPath(ScriptMachine& m, ScriptObject& mode, float seconds)
        {
            const Vector target = TargetOf(m, mode);
            ScriptObject* const track = TrackOf(m, mode, u"CameraPathInterpGroup");
            const bool there = track && CameraPoints(m, *track) > 0;
            Vector& line = Field<Vector>(m, mode, u"LineLocation");
            int32_t& segment = Field<int32_t>(m, mode, u"LinePointIdx");
            Look look;
            look.at = line;
            float time = 0.0f;
            if (Is(m, mode, u"SHGame.CameraModePathCurve"))
            {
                if (there)
                {
                    const Path path{ m, mode, *track };
                    const float wait = Field<float>(m, mode, u"TranslationInterpTime"), lasts = wait - 0x1.47ae14p-7f >= 0.0f ? wait : 0x1.47ae14p-7f;
                    const float most = Field<float>(m, mode, u"MaxVelocity") * seconds;
                    Best best = BeginCurve(path, line);
                    if (segment != -1)
                    {
                        const float move = Part(seconds, lasts) * WayTo(path, line, segment, best);
                        best = GoAlong(path, line, segment, move > 0.0f ? (move - most >= 0.0f ? most : move) : move + most >= 0.0f ? move : -most);
                    }
                    line = best.at;
                    segment = best.segment;
                    time = TimeAt(path, segment, line);
                    look.at = path.At(time);
                }
            }
            else
            {
                float& now = Field<float>(m, mode, u"CurrentTime");
                if (Is(m, mode, u"SHGame.CameraModePathPoints"))
                {
                    ScriptObject* const film = m.Use(Field<ScriptObject*>(m, mode, u"CameraPath"));
                    const std::vector<Moment> moments = there && film ? MomentsOf(m, *film) : std::vector<Moment>{};
                    if (!moments.empty())
                    {
                        const Path path{ m, mode, *track };
                        const Best best = BeginPoints(path, moments, line);
                        line = best.at;
                        segment = best.segment;
                        const float to = path.Time(segment);
                        if (to > now)
                        {
                            const float way = to - now;
                            now = now + (seconds - way >= 0.0f ? way : seconds);
                        }
                        else
                        {
                            const float way = now - to;
                            now = now - (seconds - way >= 0.0f ? way : seconds);
                        }
                        look.at = path.At(now);
                    }
                    else
                        look.at = line;
                }
                else if (ScriptObject* const targets = TrackOf(m, mode, u"CameraTargetInterpGroup"); there && targets && CameraPoints(m, *targets) > 0)
                {
                    const float to = TimeClosest({ m, mode, *targets }, target);
                    now = MulAdd(to - now, Part(seconds, Field<float>(m, mode, u"TranslationInterpTime")), now);
                    look.at = Path{ m, mode, *track }.At(now);
                }
                time = now;
            }

            const auto by_film = [&] { return track ? Path{ m, mode, *track }.TurnedAt(time) : Turn({}).ToRotator(); };
            const auto to_player = [&] { return ToRotator(Less(target, look.at)); };
            const Rotator turned = Field<bool>(m, mode, u"bUseRotationFromAnim") ? by_film()
                                   : Field<bool>(m, mode, u"bLimitCameraRotation") ? Limited(m, mode, by_film(), to_player()) : to_player();
            Rotator& rotation = Field<Rotator>(m, mode, u"Rotation");
            look.turned = rotation = BetweenTurns(rotation, turned, Part(seconds, Field<float>(m, mode, u"RotationInterpTime")));
            look.target = look.at;
            if (!WidthOnPath(m, mode, time, look.fov))
                look.fov = Field<float>(m, mode, u"CameraFOV");
            look.fov = WidthByDistance(m, mode, look.at, target) * look.fov;
            return look;
        }

        // 82B527F0: on a beam. The camera leans with the player's balance between three places, and stays where it is once they fall.
        Look Balancing(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            ScriptObject& camera = CameraOf(m, mode);
            ScriptObject* const person = PawnOf(m, camera);
            Rotator& last = Field<Rotator>(m, mode, u"LastRotation");
            const float quick = seconds < 0x1.99999ap-3f ? seconds * 5.0f : 1.0f;
            Look look;
            if (Field<bool>(m, mode, u"bOnDeath"))
            {
                look.at = look.target = SeenFrom(m, camera);
                look.turned = last;
                look.fov = WidthScale(m, mode) * Field<float>(m, mode, u"FOV");
                float& left = Field<float>(m, mode, u"TraceTime");
                if (!(left > 0.0f))
                    return look;
                left = left - seconds;
                ScriptObject* const mesh = person ? m.Use(Field<ScriptObject*>(m, *person, u"Mesh")) : nullptr;
                if (person && !mesh)
                    throw ScriptError("somebody without a body");
                ScriptObject* const shape = mesh ? Field<ScriptObject*>(m, *mesh, u"SkeletalMesh") : nullptr;
                if (const int32_t bone = shape ? BoneNamed(state, shape, m.NameFrom(u"Hips")) : -1; bone != -1)
                    look.turned = last = BetweenTurns(SeenNow(m, camera), ToRotator(Less(Origin(BoneInWorld(m, *mesh, bone)), look.at)), quick);
                return look;
            }

            const float balance = Field<float>(m, mode, u"Balance");
            const size_t a = balance < 0.0f ? 2 : 1, b = 3 - a;
            float t = std::fabs(balance);
            t = 1.0f - t >= 0.0f ? t : 1.0f;
            t = -t >= 0.0f ? 0.0f : t;
            const auto place = [&](const Vector* v) { // 82342EE0
                const Vector to = Less(v[a], v[0]), from = Less(v[0], v[b]);
                const Vector leave{ to.x * 0.5f + from.x * 0.5f, to.y * 0.5f + from.y * 0.5f, to.z * 0.5f + from.z * 0.5f };
                return Between<Vector>({ 0.0f, v[0], {}, leave, 1 }, { 1.0f, v[a], to, {}, 1 }, 1.0f, true, t);
            };
            const float t2 = t * t, t3 = t2 * t, three = t2 * 3.0f;
            const auto number = [&](const float* v) {
                const float way = v[a] - v[0], leave = ((v[0] - v[b]) + way) * 0.5f;
                return MulAdd(t3 - t2, way, MulAdd(MulAdd(t3, -2.0f, three), v[a], MulAdd(leave, LessMul(t2, 2.0f, t3) + t, (MulSub(t3, 2.0f, three) + 1.0f) * v[0])));
            };
            const Vector eye = place(&Field<Vector>(m, mode, u"CameraTranslation"));
            const Vector way = Less(place(&Field<Vector>(m, mode, u"CameraTargetLocation")), eye);
            const float roll = number(&Field<float>(m, mode, u"CameraRoll")), fov = number(&Field<float>(m, mode, u"CameraFOV"));
            Rotator turned = ToRotator(Unit(way, SquareXzy(way)));
            turned.roll = WholeNumber(roll * kUnits);
            Field<Matrix>(m, mode, u"CameraMatrix") = Turn(Field<Rotator>(m, mode, u"LocalRotation")) * Matrix::FromRotationAndOrigin(turned, eye);
            Field<float>(m, mode, u"FOV") = fov;
            if (!Field<bool>(m, mode, u"bFixRotation") && person)
            {
                Rotator &rotation = Field<Rotator>(m, mode, u"Rotation"), &known = Field<Rotator>(m, mode, u"BaseRotation");
                ScriptObject *&base = Field<ScriptObject*>(m, mode, u"Base"), *const now = Field<ScriptObject*>(m, *person, u"Base");
                if (base != now)
                    if ((base = now))
                        known = Field<Rotator>(m, *base, u"Rotation");
                if (base) // what they are on may turn
                {
                    const Rotator& is = Field<Rotator>(m, *base, u"Rotation");
                    const Rotator from = Near(known), to = Near(is);
                    rotation.yaw = Plus(rotation.yaw, Near({ 0, Plus(to.yaw, -from.yaw), 0 }).yaw);
                    known = is;
                }
                rotation = BetweenTurns(rotation, { 0, Field<Rotator>(m, *person, u"Rotation").yaw, 0 }, quick);
            }
            look = Plain(m, state, mode);
            last = look.turned;
            return look;
        }

        bool IsOneOf(ScriptMachine& m, ScriptObject& mode, std::initializer_list<const char16_t*> classes)
        {
            return std::any_of(classes.begin(), classes.end(), [&](const char16_t* cls) { return Is(m, mode, cls); });
        }
        bool IsContest(ScriptMachine& m, ScriptObject& mode) { return Is(m, mode, u"SHGame.CameraModeContest"); }
    }

    namespace CameraParts
    {
        bool ShowsDeath(ScriptMachine& m, ScriptObject& mode)
        {
            return Is(m, mode, u"SHGame.CameraModeDeath") || (Is(m, mode, u"SHGame.CameraModeTrajectory") && Field<bool>(m, mode, u"bOnDeath")); // 82B53008
        }
        bool KeepsClear(ScriptMachine& m, ScriptObject& mode)
        {
            return IsContest(m, mode) || !IsOneOf(m, mode, { u"SHGame.CameraModeDoorExt", u"SHGame.CameraModeFixedEye", u"SHGame.CameraModeLinked", u"SHGame.CameraModePath" });
        }
        bool ForItself(ScriptMachine& m, ScriptObject& mode)
        {
            return !IsContest(m, mode) && IsOneOf(m, mode, { u"SHGame.CameraModeFixedEye", u"SHGame.CameraModeLinked" });
        }
        bool ShiftsBody(ScriptMachine& m, ScriptObject& mode)
        {
            return !IsOneOf(m, mode, { u"SHGame.CameraModeDeath", u"SHGame.CameraModeDoorExt", u"SHGame.CameraModeFixed", u"SHGame.CameraModeFixedEye", u"SHGame.CameraModeLinked",
                                       u"SHGame.CameraModePushObject", u"SHGame.CameraModeStrafe", u"SHGame.CameraModeTrajectory" });
        }
        bool KeepsDistance(ScriptMachine& m, ScriptObject& mode) { return !Is(m, mode, u"SHGame.CameraModeFixedEye"); }

        // 82B49968, 82B49858
        bool KeepClear(ScriptMachine& m, EngineState& state, ScriptObject& mode, const Vector& target, Vector& at)
        {
            ScriptObject& camera = CameraOf(m, mode);
            const float radius = Field<float>(m, camera, u"CameraRadius");
            bool *const flags[] = { &Field<bool>(m, camera, u"bCollideActors"), &Field<bool>(m, camera, u"bCollideWorld"), &Field<bool>(m, camera, u"bBlockActors") };
            const bool before[] = { *flags[0], *flags[1], *flags[2] };
            for (bool* flag : flags)
                *flag = true;
            struct Stop
            {
                Vector at;
                ScriptObject* actor;
            };
            std::vector<Stop> stops;
            const std::vector<LineHit> hits = WorldHits(m, state, &camera, target, at, { radius, radius, radius }, kInTheWay);
            for (const LineHit& hit : hits)
            {
                if (ScriptObject* const volume = As(m, hit.actor, u"Engine.BlockingVolume"))
                {
                    if (!Field<bool>(m, *volume, u"bBlockCamera"))
                        continue;
                }
                else if (hit.component && !Field<bool>(m, *hit.component, u"CanBlockCamera"))
                    continue;
                if (!hit.actor)
                    throw NotWritten("a camera at something that is no actor");
                if (!Stops(m, state, camera, *hit.actor, hit.component))
                    continue;
                const Vector way = Less(at, target);
                stops.push_back({ { way.x * hit.time + target.x, way.y * hit.time + target.y, way.z * hit.time + target.z }, hit.actor });
            }
            bool closer = false;
            if (!hits.empty())
            {
                stops.push_back({ at, nullptr });
                const int32_t last = int32_t(stops.size()) - 1;
                // Behind people there is room enough, unless the camera would be in one of them.
                const auto room = [&](int32_t i) {
                    for (int32_t k = i - 1; k >= 0; k--)
                    {
                        ScriptObject* const person = As(m, stops[size_t(k)].actor, u"Engine.Pawn");
                        if (!person)
                            return false;
                        const Vector size = ActorExtent(m, *person), &where = Field<Vector>(m, *person, u"Location");
                        const float dx = stops[size_t(i)].at.x - where.x, dy = stops[size_t(i)].at.y - where.y;
                        const float least = std::sqrt(MulAdd(size.y, size.y, size.x * size.x)) + radius;
                        if (MulAdd(dy, dy, dx * dx) < least * least)
                            return false;
                    }
                    return true;
                };
                int32_t i = last;
                while (!room(i))
                    i--;
                at = stops[size_t(i)].at;
                closer = i != last;
            }
            for (size_t i = 0; i < 3; i++)
                *flags[i] = before[i];
            return closer;
        }

        float AnimatedWidth(ScriptMachine& m, ScriptObject& mode, float seconds, bool goes_on)
        {
            const float lasts = Field<float>(m, mode, u"AnimFOVDuration");
            if (!(lasts > kNothing))
                return WidthScale(m, mode) * Field<float>(m, mode, u"FOV");
            float& time = Field<float>(m, mode, u"AnimFOVTime");
            if (goes_on)
            {
                time = time + seconds;
                while (time > lasts)
                    time = time - lasts;
            }
            float part;
            if (Field<bool>(m, mode, u"bSinusAnimFOV"))
                part = (float(Sin(double(float(double(time) * 6.283185307179586 / double(lasts))))) + 1.0f) * 0.5f;
            else
            {
                part = (time / lasts) * 2.0f;
                if (part > 1.0f)
                    part = 2.0f - part;
            }
            const float least = Field<float>(m, mode, u"AnimFOVMin");
            return WidthScale(m, mode) * MulAdd(Field<float>(m, mode, u"AnimFOVMax") - least, part, least);
        }

        Look LookBy(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, mode, cls); };
            if (is(u"SHGame.CameraModeCombat"))
                return Fighting(m, state, mode, seconds);
            if (is(u"SHGame.CameraModeMove"))
                return Moving(m, state, mode, seconds);
            if (is(u"SHGame.CameraModeOrbit"))
                return Orbit(m, state, mode, seconds);
            if (is(u"SHGame.CameraModeContestShade"))
                return ShadeContest(m, state, mode);
            if (is(u"SHGame.CameraModeContest"))
                return Contest(m, state, mode, seconds);
            if (is(u"SHGame.CameraModeFixedEye"))
                return Fixed(m, state, mode);
            if (is(u"SHGame.CameraModeDeath"))
                return Dying(m, state, mode, seconds);
            if (is(u"SHGame.CameraModeDoorExt"))
                return AtDoor(m, mode);
            if (is(u"SHGame.CameraModeLinked"))
                return Linked(m, mode);
            if (IsOneOf(m, mode, { u"SHGame.CameraModePathCurve", u"SHGame.CameraModePathPoints", u"SHGame.CameraModePathTrajectory" }))
                return OnPath(m, mode, seconds);
            if (is(u"SHGame.CameraModePushObject"))
                return Pushing(m, state, mode);
            if (is(u"SHGame.CameraModeReverse"))
                return Behind(m, state, mode);
            if (is(u"SHGame.CameraModeTrajectory"))
                return Balancing(m, state, mode, seconds);
            return Plain(m, state, mode);
        }
    }
}
