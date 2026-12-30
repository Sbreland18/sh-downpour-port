#include "camera_parts.h"
#include "components.h"
#include "loading_game.h"
#include "poses.h"
#include "ragdolls.h"
#include "saving.h"
#include "sounds.h"
#include "thinking.h"
#include "world_checks.h"

#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace CameraParts
    {
        Matrix Identity()
        {
            Matrix r;
            for (size_t i = 0; i < 4; i++)
                r.m[i][i] = 1.0f;
            return r;
        }

        // From the player's space to the world's
        Vector FromPlayer(const Matrix& a, const Vector& v)
        {
            const auto one = [&](size_t i) { return MulAdd(a.m[0][i], v.x, MulAdd(a.m[2][i], v.z, a.m[1][i] * v.y)) + a.m[3][i]; };
            return { one(0), one(1), one(2) };
        }

        ScriptObject* PawnOf(ScriptMachine& m, ScriptObject& camera)
        {
            ScriptObject* player = Field<ScriptObject*>(m, camera, u"PCOwner");
            return player ? Field<ScriptObject*>(m, *player, u"Pawn") : nullptr;
        }
        ScriptObject& CameraOf(ScriptMachine& m, ScriptObject& mode)
        {
            ScriptObject* camera = Field<ScriptObject*>(m, mode, u"Camera");
            if (!camera)
                throw ScriptError("a way to look without its camera");
            return *camera;
        }
        const ScriptObject* ClassOf(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Class"); }

        ScriptObject* ClassNamed(ScriptMachine& m, const char16_t* path)
        {
            const DefinitionId id = m.Program().Find(path);
            return m.World().Refer(id.package, id.object);
        }

        bool Counts(ScriptMachine& m, ScriptObject& mode, const ScriptObject* cls)
        {
            if (!cls)
                return false;
            if (ClassOf(m, mode) == cls)
                return true;
            for (const char16_t* variant : { u"ZoomedMode", u"NormalMode", u"OtherWorldMode", u"NormalWorldMode" })
                if (Field<ScriptObject*>(m, mode, variant) == cls)
                    return true;
            return false;
        }

        // 82B46B70: how much farther away a mode's eye is now
        float OffsetScale(ScriptMachine& m, ScriptObject& camera, ScriptObject& mode)
        {
            const float scale = Field<float>(m, camera, u"CameraOffsetModifier");
            if (scale == 1.0f)
                return scale;
            const ScriptArray& classes = Field<ScriptArray>(m, camera, u"CameraOffsetModifierClasses");
            for (int32_t i = 0; i < classes.count; i++)
                if (Counts(m, mode, At(classes, i)))
                    return scale;
            return classes.count > 0 ? 1.0f : scale; // no modes named: all of them
        }

        // 82B91E78: axes with X along `way`; false, and nothing changed, if it is nowhere
        bool LookAlong(Matrix& to, const Vector& way, const Vector& origin)
        {
            const float square = MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y));
            if (!(square > kNothing))
                return false;
            const float by = 1.0f / std::sqrt(square);
            const float x = way.x * by, y = by * way.y, z = by * way.z;
            float side = -y, up = x;
            if (const float flat = MulAdd(side, side, x * x); flat > kNothing)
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

        // Function 368: from where to where a mode looks, as the player's place sees it. 82B49C70, 82B4CD80
        void PlaceEye(ScriptMachine& m, ScriptObject& mode)
        {
            Matrix& eye = Field<Matrix>(m, mode, u"CameraMatrix");
            const Vector to = Field<Vector>(m, mode, u"CameraTarget"), pivot = Field<Vector>(m, mode, u"PivotLocation"), offset = Field<Vector>(m, mode, u"CameraOffset");
            eye = Identity();
            if (Is(m, mode, u"SHGame.CameraModeFixedEye"))
            {
                LookAlong(eye, Less(Less(to, pivot), offset), offset);
                return;
            }
            const float scale = OffsetScale(m, CameraOf(m, mode), mode);
            const Vector at{ offset.x * scale, offset.y * scale, offset.z * scale };
            eye = Matrix::FromRotationAndOrigin(ToRotator(Less(Less(to, pivot), at)), at);
        }

        // Function 292: a mode gets its camera. 82B49398, 82B4DD08, 82B4C1D8
        void GiveCamera(ScriptMachine& m, ScriptObject& mode, ScriptObject& camera)
        {
            Field<ScriptObject*>(m, mode, u"Camera") = &camera;
            PlaceEye(m, mode);
            for (const char16_t* rate : { u"VerticalSpeedRate", u"HorizontalSpeedRate" })
                if (float& value = Field<float>(m, mode, rate); value < kNothing)
                    value = 1.0f;
            if (Is(m, mode, u"SHGame.CameraModeOrbit"))
            {
                if (ScriptObject* pawn = PawnOf(m, camera))
                    TurnMode(m, mode, { 0, Field<Rotator>(m, *pawn, u"Rotation").yaw, 0 });
            }
            else if (Is(m, mode, u"SHGame.CameraModeDeath"))
                Field<ScriptObject*>(m, mode, u"Pawn") = nullptr;
        }

        // Function 312: 82B495A0, 82B527A0
        Rotator LookOf(ScriptMachine& m, ScriptObject& mode)
        {
            if (Is(m, mode, u"SHGame.CameraModeTrajectory"))
                if (ScriptObject* pawn = PawnOf(m, CameraOf(m, mode)))
                    return { 0, Field<Rotator>(m, *pawn, u"Rotation").yaw, 0 };
            return { 0, Field<Rotator>(m, mode, u"Rotation").yaw, 0 };
        }
        void CutTo(ScriptMachine& m, ScriptObject& camera, ScriptObject& mode)
        {
            Field<bool>(m, camera, u"bViewRotationCut") = true;
            Field<Rotator>(m, camera, u"ViewRotationCut") = LookOf(m, mode);
        }

        void Lock(ScriptMachine& m, ScriptObject& camera, bool locked) { Field<bool>(m, camera, u"bLockCamera") = locked; }

        Rotator Path::TurnedAt(float time) const { return ToMatrix(Turned(Field<Quaternion>(m, mode, u"RefQuat"), TurnAlongCamera(m, track, time)), {}).ToRotator(); }
        Vector Path::InWorld(const Vector& v) const
        {
            const auto& r = Field<Matrix>(m, mode, u"RefMatrix").m;
            return { MulAdd(r[0][0], v.x, MulAdd(r[1][0], v.y, r[2][0] * v.z)) + r[3][0],
                     MulAdd(r[2][1], v.z, MulAdd(r[0][1], v.x, r[1][1] * v.y)) + r[3][1],
                     MulAdd(r[2][2], v.z, MulAdd(r[0][2], v.x, r[1][2] * v.y)) + r[3][2] };
        }

        // Function 384: the point of the player that a path's camera looks at. 82B4F168
        Vector TargetOf(ScriptMachine& m, ScriptObject& mode)
        {
            Matrix frame = Identity();
            if (ScriptObject* player = Field<ScriptObject*>(m, CameraOf(m, mode), u"PCOwner"))
            {
                ScriptObject* pawn = Field<ScriptObject*>(m, *player, u"Pawn");
                frame = ActorToWorld(m, pawn ? *pawn : *player);
            }
            const Vector v = Field<Vector>(m, mode, u"TargetPointOffset");
            const auto& r = frame.m;
            return { MulAdd(r[0][0], v.x, MulAdd(r[1][0], v.y, r[2][0] * v.z)) + r[3][0],
                     MulAdd(r[0][1], v.x, MulAdd(r[1][1], v.y, r[2][1] * v.z)) + r[3][1],
                     MulAdd(r[2][2], v.z, MulAdd(r[0][2], v.x, r[1][2] * v.y)) + r[3][2] };
        }

        // 82B50240: where a line comes to a distance from a place, as parts of the line. False if it only comes closest there.
        bool Reaches(const Vector& from, const Vector& to, const Vector& place, float distance, float& first, float& second)
        {
            const Vector d = Less(to, from);
            const float length = MulAdd(d.z, d.z, MulAdd(d.x, d.x, d.y * d.y));
            first = second = 0.0f;
            if (!(length > kNothing))
                return false;
            const Vector e = Less(from, place);
            const float along = MulAdd(e.z, d.z, MulAdd(e.x, d.x, e.y * d.y));
            const float beyond = LessMul(distance, distance, MulAdd(e.y, e.y, MulAdd(e.x, e.x, e.z * e.z)));
            const float b = along * 2.0f, inside = MulSub(b, b, (beyond * length) * 4.0f);
            if (inside < 0.0f)
            {
                first = second = (b / length) * -0.5f;
                return false;
            }
            const float root = std::sqrt(inside), by = 1.0f / (length * 2.0f);
            first = (root - b) * by;
            second = (-b - root) * by;
            return true;
        }

        void Best::Try(const Vector& place, const Vector& centre, int32_t i, float distance)
        {
            const Vector a = Less(place, centre), b = Less(at, centre);
            const float wanted = distance * distance;
            const float now = MulAdd(a.y, a.y, MulAdd(a.x, a.x, a.z * a.z)), before = MulAdd(b.y, b.y, MulAdd(b.z, b.z, b.x * b.x));
            if (segment != -1 && !(std::fabs(now - wanted) < std::fabs(before - wanted)))
                return;
            segment = i;
            at = place;
        }

        // 82B503E0: the place on a path at the wanted distance from the player
        Best BeginCurve(const Path& path, const Vector& start)
        {
            ScriptMachine& m = path.m;
            Best best{ start };
            const int32_t count = path.Count();
            if (count == 1)
                return { path.Point(0), 0 };
            const float distance = Field<float>(m, path.mode, u"HoldDistance");
            const Vector target = count > 0 ? TargetOf(m, path.mode) : Vector{};
            for (int32_t i = 0; i < count - 1; i++)
            {
                const Vector p = path.Point(i), q = path.Point(i + 1);
                float first, second;
                const bool reaches = Reaches(p, q, target, distance, first, second);
                if (first < 0.0f || second < 0.0f)
                    best.Try(p, target, i, distance);
                if (first > 1.0f || second > 1.0f)
                    best.Try(q, target, i, distance);
                for (const float part : { first, second })
                {
                    if (part < 0.0f || part > 1.0f)
                        continue;
                    const Vector d = Less(q, p), at{ d.x * part + p.x, d.y * part + p.y, d.z * part + p.z };
                    if (!reaches)
                        best.Try(at, target, i, distance);
                    else if (std::fabs(LessMul(distance, distance, SquareXzy(Less(best.at, target)))) < kNothing)
                        best.Try(at, start, i, 0.0f); // both are right: the one closer to where the camera was
                    else
                        best = { at, i };
                }
            }
            return best;
        }

        // 82B4F920: when a film along the path is at a place between two points
        float TimeAt(const Path& path, int32_t i, const Vector& at)
        {
            if (i < 0 || i >= path.Count() - 1)
                return 0.0f;
            const Vector p = path.Point(i), d = Less(path.Point(i + 1), p), a = Less(at, p);
            const float length = std::sqrt(SquareXzy(d));
            float part = 0.0f;
            if (length > kNothing)
            {
                part = std::sqrt(SquareXzy(a)) / length;
                part = part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f;
            }
            const float from = path.Time(i);
            return MulAdd(path.Time(i + 1) - from, part, from);
        }

        // 82B3E170: the moments of a path's first track of events
        std::vector<Moment> MomentsOf(ScriptMachine& m, ScriptObject& path)
        {
            std::vector<Moment> r;
            ScriptObject* group = Field<ScriptObject*>(m, path, u"CameraPathInterpGroup");
            const ScriptArray* tracks = group ? &Field<ScriptArray>(m, *group, u"InterpTracks") : nullptr;
            for (int32_t i = 0; tracks && i < tracks->count; i++)
                if (ScriptObject* track = As(m, At(*tracks, i), u"Engine.InterpTrackEvent"))
                {
                    const ScriptArray& all = Field<ScriptArray>(m, *track, u"EventTrack");
                    for (int32_t k = 0; k < all.count; k++)
                    {
                        const Members event = InList(m, *track, u"EventTrack", all, k);
                        r.push_back({ event.Get<float>(u"Time"), event.Get<ScriptName>(u"EventName") });
                    }
                    break;
                }
            return r;
        }

        // 82B513B0: of the points with a moment, the nearest that is at least the wanted distance away; the farthest if none is
        Best BeginPoints(const Path& path, const std::vector<Moment>& moments, const Vector& start)
        {
            ScriptMachine& m = path.m;
            Best best{ start };
            const int32_t count = path.Count();
            const Vector target = TargetOf(m, path.mode);
            const float distance = Field<float>(m, path.mode, u"HoldDistance");
            float off = kFar;
            int32_t i = 0;
            for (const Moment& moment : moments)
            {
                while (i < count && !(std::fabs(path.Time(i) - moment.time) < 0x1.0624dep-10f))
                    i++;
                if (i >= count)
                    continue;
                const Vector p = path.Point(i), d = Less(target, p);
                const float now = LessMul(distance, distance, MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y)));
                if (best.segment != -1 && !(off > 0.0f ? now > 0.0f && now < off : now > off))
                    continue;
                off = now;
                best = { p, i };
            }
            return best;
        }

        // 82B51C60: when a path is closest to a place
        float TimeClosest(const Path& path, const Vector& at)
        {
            float best = kFar, r = 0.0f;
            for (int32_t i = 0; i < path.Count() - 1; i++)
            {
                const Vector p = path.Point(i), q = path.Point(i + 1), d = Less(q, p);
                const float length = SquareXzy(d);
                if (!(length > kNothing))
                    continue;
                const float from = path.Time(i), to = path.Time(i + 1);
                const Vector a = Less(at, p);
                const float part = MulAdd(a.x, d.x, MulAdd(a.z, d.z, a.y * d.y)) / length;
                float off, time;
                if (part < 0.0f)
                    off = SquareXzy(a), time = from;
                else if (part > 1.0f)
                    off = SquareXzy(Less(at, q)), time = to;
                else
                {
                    off = SquareXzy(Less(a, { d.x * part, d.y * part, d.z * part }));
                    time = MulAdd(to - from, part, from);
                }
                if (off < best)
                    best = off, r = time;
            }
            return r;
        }

        // 82B4F328: as `to` as a path's limits allow, seen from `from`
        Rotator Limited(ScriptMachine& m, ScriptObject& mode, const Rotator& from, const Rotator& to)
        {
            const Rotator a = Near(from), b = Near(to), d = Near({ b.pitch - a.pitch, b.yaw - a.yaw, b.roll - a.roll });
            const auto within = [&](int32_t angle, const char16_t* low, const char16_t* high) {
                const float degrees = float(angle) * kDegrees, least = Field<float>(m, mode, low), most = Field<float>(m, mode, high);
                return WholeNumber((degrees < least ? least : degrees < most ? degrees : most) * kUnits);
            };
            return Near({ Plus(from.pitch, within(d.pitch, u"RotationDownLimit", u"RotationUpLimit")),
                          Plus(from.yaw, within(d.yaw, u"RotationLeftLimit", u"RotationRightLimit")), Plus(from.roll, d.roll) });
        }

        // How a camera on a path is turned
        void TurnOnPath(const Path& path, float time)
        {
            ScriptMachine& m = path.m;
            Rotator& rotation = Field<Rotator>(m, path.mode, u"Rotation");
            if (Field<bool>(m, path.mode, u"bUseRotationFromAnim"))
            {
                rotation = path.TurnedAt(time);
                return;
            }
            const Rotator to = ToRotator(Less(TargetOf(m, path.mode), path.At(time)));
            rotation = Field<bool>(m, path.mode, u"bLimitCameraRotation") ? Limited(m, path.mode, path.TurnedAt(time), to) : to;
        }

        // 82B3E050, 82B3E0E0: the track of a path's group
        ScriptObject* TrackOf(ScriptMachine& m, ScriptObject& mode, const char16_t* which)
        {
            ScriptObject* path = Field<ScriptObject*>(m, mode, u"CameraPath");
            ScriptObject* group = path ? Field<ScriptObject*>(m, *path, which) : nullptr;
            const ScriptArray* tracks = group ? &Field<ScriptArray>(m, *group, u"InterpTracks") : nullptr;
            for (int32_t i = 0; tracks && i < tracks->count; i++)
                if (ScriptObject* track = As(m, At(*tracks, i), u"SHGame.InterpTrackCameraPath"))
                    return track;
            return nullptr;
        }

        // The mode before the last one that follows the same path in the same way
        ScriptObject* Before(ScriptMachine& m, ScriptObject& mode, const char16_t* kind)
        {
            ScriptObject& camera = CameraOf(m, mode);
            const ScriptArray& paths = Field<ScriptArray>(m, camera, u"CameraPaths");
            if (paths.count < 2)
                return nullptr;
            ScriptObject* before = As(m, InList(m, camera, u"CameraPaths", paths, paths.count - 2).Get<ScriptObject*>(u"CameraMode"), kind);
            return before && Field<ScriptObject*>(m, *before, u"CameraPath") == Field<ScriptObject*>(m, mode, u"CameraPath") ? before : nullptr;
        }

        // 82B4EDA8, 82B4FAA8, 82B50C18, 82B51578
        void BeginPath(ScriptMachine& m, ScriptObject& mode)
        {
            ScriptObject& camera = CameraOf(m, mode);
            Vector& place = Field<Vector>(m, mode, u"LineLocation");
            int32_t& segment = Field<int32_t>(m, mode, u"LinePointIdx");
            place = Inside(m, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location");
            segment = -1;
            Lock(m, camera, true);
            Freeze(m, camera, true);

            ScriptObject* const track = TrackOf(m, mode, u"CameraPathInterpGroup");
            Matrix& frame = Field<Matrix>(m, mode, u"RefMatrix");
            frame = Identity();
            if (ScriptObject* actor = Field<ScriptObject*>(m, mode, u"ReferenceActor"); actor && track && Field<uint8_t>(m, *track, u"MoveFrame") == 1)
                frame = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *actor, u"Rotation"), Field<Vector>(m, *actor, u"Location"));
            Field<Quaternion>(m, mode, u"RefQuat") = ToQuaternion(frame);

            if (!track || CameraPoints(m, *track) == 0)
                return;
            const Path path{ m, mode, *track };
            const auto go_on = [&](const char16_t* kind) {
                ScriptObject* before = Before(m, mode, kind);
                if (before)
                {
                    place = Field<Vector>(m, *before, u"LineLocation");
                    segment = Field<int32_t>(m, *before, u"LinePointIdx");
                }
                return before;
            };
            if (Is(m, mode, u"SHGame.CameraModePathCurve"))
            {
                go_on(u"SHGame.CameraModePathCurve");
                if (segment == -1)
                {
                    const Best best = BeginCurve(path, place);
                    place = best.at;
                    segment = best.segment;
                }
                TurnOnPath(path, TimeAt(path, segment, place));
            }
            else if (Is(m, mode, u"SHGame.CameraModePathPoints"))
            {
                const std::vector<Moment> moments = MomentsOf(m, *Field<ScriptObject*>(m, mode, u"CameraPath"));
                if (moments.empty())
                    return;
                float& time = Field<float>(m, mode, u"CurrentTime");
                if (ScriptObject* before = go_on(u"SHGame.CameraModePathPoints"))
                    time = Field<float>(m, *before, u"CurrentTime");
                if (segment == -1)
                {
                    const Best best = BeginPoints(path, moments, place);
                    place = best.at;
                    segment = best.segment;
                    time = path.Time(segment);
                }
                TurnOnPath(path, time);
            }
            else if (Is(m, mode, u"SHGame.CameraModePathTrajectory"))
            {
                ScriptObject* const targets = TrackOf(m, mode, u"CameraTargetInterpGroup"); // where the player is at each moment
                if (!targets || CameraPoints(m, *targets) == 0)
                    return;
                float& time = Field<float>(m, mode, u"CurrentTime");
                time = -1.0f;
                if (ScriptObject* before = Before(m, mode, u"SHGame.CameraModePathTrajectory"))
                    time = Field<float>(m, *before, u"CurrentTime");
                if (time < 0.0f)
                    time = TimeClosest({ m, mode, *targets }, TargetOf(m, mode));
                TurnOnPath(path, time);
            }
        }

        // 82B4DD88, 82B4A2D8, 82B4D278
        void BeginOrbit(ScriptMachine& m, ScriptObject& mode, const Rotator& before)
        {
            ScriptObject* const active = ActiveMode(m, CameraOf(m, mode));
            ScriptObject* const same = As(m, active, u"SHGame.CameraModeOrbit");
            Rotator& rotation = Field<Rotator>(m, mode, u"Rotation");
            if (active && !same)
                TurnMode(m, mode, { before.pitch, rotation.yaw, before.roll });
            rotation.pitch = std::min(rotation.pitch, WholeNumber(Field<float>(m, mode, u"AngleUpLimit") * kUnits));
            rotation.pitch = std::max(rotation.pitch, WholeNumber(Field<float>(m, mode, u"AngleDownLimit") * kUnits));

            const auto copy = [&]<typename T>(const char16_t* name, const T& otherwise, ScriptObject* from) { Field<T>(m, mode, name) = from ? Field<T>(m, *from, name) : otherwise; };
            const auto forwards = Matrix::FromRotationAndOrigin({ 0, rotation.yaw, 0 }, {}).m[0];
            copy(u"InputRotationSpeed", 0.0f, same);
            copy(u"DstDirection", Vector{ forwards[0], forwards[1], forwards[2] }, same);
            copy(u"CollisionTime", 1.0f, same);
            copy(u"PrevRotation", rotation, same);
            Field<float>(m, mode, u"AllowInputRotationDelay") = Field<float>(m, *m.DefaultObject(ClassNamed(m, u"SHGame.CameraModeOrbit")), u"AllowInputRotationDelay");

            if (Is(m, mode, u"SHGame.CameraModeCombat"))
            {
                for (const char16_t* flag : { u"bPrevTickAttackFound", u"bPrevTickBlockFound", u"bDisableTargetRotation", u"bEnableFinishAttackFOV" })
                    Field<bool>(m, mode, flag) = false;
                ScriptObject* const from = As(m, active, u"SHGame.CameraModeCombat");
                const Rotator ahead{ 0, rotation.yaw, 0 };
                copy(u"AttackRotation", ahead, from);
                copy(u"TargetRotation", ahead, from);
                copy(u"CurrentCollDistRatio", 1.0f, from);
                copy(u"FocusPointSwitchTime", 0.0f, from);
                copy(u"TargetFocusPoint", Vector{}, from);
                copy(u"CurrentFocusPoint", Vector{}, from);
            }
            else if (Is(m, mode, u"SHGame.CameraModeMove"))
            {
                ScriptObject* const from = As(m, active, u"SHGame.CameraModeMove");
                for (const char16_t* name : { u"SpeedRatio", u"TargetSpeedRatio", u"SpeedRatioInterpTime" })
                    copy(name, 0.0f, from);
                Field<float>(m, mode, u"InputViewAngularSpeed") = 0.0f;
                Field<float>(m, mode, u"MoveYawRatio") = 0.0f;
            }
        }

        // 82B4C7A0: the bone of someone who dies, or where they are
        Matrix DyingBone(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            ScriptObject* const pawn = Field<ScriptObject*>(m, mode, u"Pawn");
            if (!pawn)
                return Identity();
            ScriptObject* mesh = Field<ScriptObject*>(m, *pawn, u"Mesh");
            const ScriptName name = Field<ScriptName>(m, mode, u"BoneName");
            ScriptObject* const bone = mesh && name != ScriptName{} ? BodyOfBone(m, *mesh, name) : nullptr;
            const SolidWorld::Id solid = bone ? BodyOf(m, state, bone) : 0;
            if (bone && !solid)
                throw ScriptError("a bone without its solid body");
            return bone ? state.solid->world.PlaceOf(solid) : ActorToWorld(m, *pawn);
        }

        // 82B4C210: looks at the bone of someone who dies, from where the player's camera was
        void BeginDeath(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            ScriptObject& camera = CameraOf(m, mode);
            Field<ScriptObject*>(m, mode, u"Pawn") = PawnOf(m, camera);
            const Vector bone = Field<Vector>(m, mode, u"BoneLocation") = Origin(DyingBone(m, state, mode));
            const Vector pivot = FromPlayer(Field<Matrix>(m, camera, u"PawnMatrix"), Field<Vector>(m, mode, u"PivotLocation"));
            const Vector eye = Origin(Field<Matrix>(m, mode, u"CameraMatrix") * Matrix::FromRotationAndOrigin(Field<Rotator>(m, mode, u"Rotation"), {})) + pivot;
            Field<Vector>(m, mode, u"CameraLocation") = eye;
            Field<Rotator>(m, mode, u"CameraRotation") = ToRotator(Less(bone, eye));
            Lock(m, camera, true);
            Freeze(m, camera, true);
        }

        // 82B4C848
        void BeginAtDoor(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            const Matrix& player = Field<Matrix>(m, CameraOf(m, mode), u"PawnMatrix");
            Field<Vector>(m, mode, u"CameraLocation") = FromPlayer(player, Field<Vector>(m, mode, u"CameraOffset") + Field<Vector>(m, mode, u"PivotLocation"));
            const Rotator turned = Field<Rotator>(m, mode, u"CameraRotation") = player.ToRotator();
            Field<Rotator>(m, mode, u"LocalRotation") = {};
            Field<Rotator>(m, mode, u"Rotation") = Near(turned);
            Field<float>(m, mode, u"OldNearClippingPlane") = state.near_plane;
            const float near_plane = Field<float>(m, mode, u"NearClippingPlane");
            state.near_plane = near_plane - 1.0f >= 0.0f ? near_plane : 1.0f;
        }

        // 82B4CCA0, 82B4B550
        void BeginFixedEye(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            ScriptObject& camera = CameraOf(m, mode);
            Rotator& rotation = Field<Rotator>(m, mode, u"Rotation");
            Field<Rotator>(m, mode, u"PreviousModeRotation") = rotation;
            ScriptObject *player = Field<ScriptObject*>(m, camera, u"PCOwner"), *pawn = PawnOf(m, camera);
            rotation = player ? Field<Rotator>(m, pawn ? *pawn : *player, u"Rotation") : Rotator{};
            Field<float>(m, mode, u"OldNearClippingPlane") = state.near_plane;
            state.near_plane = 1.0f;
            if (!Is(m, mode, u"SHGame.CameraModeContest"))
                return;
            Lock(m, camera, true);
            Freeze(m, camera, true);
            Field<float>(m, mode, u"CameraAnimRate") = Field<float>(m, *m.DefaultObject(Field<ScriptObject*>(m, mode, u"Class")), u"CameraAnimRate");
            Field<Rotator>(m, mode, u"ActualRotation") = Field<Rotator>(m, mode, u"TargetRotation") = rotation;
        }

        // 82B4BC60: the first of several places from which nothing is in the way
        void ChooseShadeView(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            PlaceEye(m, mode);
            ScriptObject& camera = CameraOf(m, mode);
            ScriptObject* const pawn = As(m, PawnOf(m, camera), u"SHGame.SHPlayerPawn");
            ScriptObject* const enemy = pawn ? Field<ScriptObject*>(m, *pawn, u"Contest_Enemy") : nullptr;
            if (!enemy)
                throw ScriptError("a contest with nobody");
            const Matrix frame = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *enemy, u"Rotation"), Field<Vector>(m, *pawn, u"Location"));
            const auto& r = frame.m;
            const ScriptArray& setups = Field<ScriptArray>(m, mode, u"CameraSetups");
            for (int32_t i = 0; i < setups.count; i++)
            {
                const Members setup = InList(m, mode, u"CameraSetups", setups, i);
                const Vector offset = setup.Get<Vector>(u"CameraOffset"), target = setup.Get<Vector>(u"CameraTarget");
                const float scale = OffsetScale(m, camera, mode);
                const Vector a{ offset.x * scale, offset.y * scale, offset.z * scale }, b = target + Field<Vector>(m, mode, u"PivotLocation");
                const Vector eye{ MulAdd(r[2][0], a.z, MulAdd(r[0][0], a.x, r[1][0] * a.y)) + r[3][0],
                                  MulAdd(r[1][1], a.y, MulAdd(r[0][1], a.x, r[2][1] * a.z)) + r[3][1],
                                  MulAdd(r[2][2], a.z, MulAdd(r[0][2], a.x, r[1][2] * a.y)) + r[3][2] };
                const Vector to{ MulAdd(r[0][0], b.x, MulAdd(r[2][0], b.z, r[1][0] * b.y)) + r[3][0],
                                 MulAdd(r[0][1], b.x, MulAdd(r[2][1], b.z, r[1][1] * b.y)) + r[3][1],
                                 MulAdd(r[0][2], b.x, MulAdd(r[2][2], b.z, r[1][2] * b.y)) + r[3][2] };
                Vector way = Less(to, eye);
                if (const float square = MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)); square > 0x1.5798eep-27f)
                {
                    const float by = float(1.0 / std::sqrt(double(square)));
                    way = { way.x * by, way.y * by, way.z * by };
                }
                const Vector before{ to.x - way.x * 50.0f, to.y - way.y * 50.0f, to.z - way.z * 50.0f };
                constexpr uint32_t kInTheWay = kTracePawns | kTraceMovers | kTraceLevel | kTraceOthers | kTraceBlocking | kTraceLevelGeometry | kTraceTerrain;
                if (WorldLine(m, state, Field<ScriptObject*>(m, camera, u"Owner"), before, eye, { 15.0f, 15.0f, 15.0f }, kInTheWay).actor)
                    continue;
                Matrix& view = Field<Matrix>(m, mode, u"CameraMatrix");
                view = Identity();
                LookAlong(view, way, eye);
                Field<Vector>(m, mode, u"CameraOffset") = offset;
                Field<Vector>(m, mode, u"CameraTarget") = target;
                Field<float>(m, mode, u"FOV") = setup.Get<float>(u"FOV");
                Field<float>(m, mode, u"RollAngle") = setup.Get<float>(u"RollAngle");
                return;
            }
        }

        // Function 296: a mode begins to show what it shows
        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            if (Is(m, mode, u"SHGame.CameraModeContestShade"))
                ChooseShadeView(m, state, mode);
            ScriptObject& camera = CameraOf(m, mode);
            const Rotator before = Field<Rotator>(m, mode, u"Rotation");
            if (ScriptObject* active = ActiveMode(m, camera)) // 82B49408
            {
                TurnMode(m, mode, Field<Rotator>(m, *active, u"Rotation"));
                if (Field<float>(m, mode, u"Weight") < kNothing && Field<bool>(m, mode, u"bAnimFOV") && Field<bool>(m, *active, u"bAnimFOV"))
                    if (const float lasts = Field<float>(m, *active, u"AnimFOVDuration"); lasts > kNothing)
                        Field<float>(m, mode, u"AnimFOVTime") = (Field<float>(m, *active, u"AnimFOVTime") / lasts) * Field<float>(m, mode, u"AnimFOVDuration");
            }

            const auto like_player = [&](ScriptObject& pawn) { Field<Rotator>(m, mode, u"Rotation") = { 0, Field<Rotator>(m, pawn, u"Rotation").yaw, 0 }; };
            if (Is(m, mode, u"SHGame.CameraModeOrbit"))
                BeginOrbit(m, mode, before);
            else if (Is(m, mode, u"SHGame.CameraModePath"))
                BeginPath(m, mode);
            else if (Is(m, mode, u"SHGame.CameraModeFixedEye"))
                BeginFixedEye(m, state, mode);
            else if (Is(m, mode, u"SHGame.CameraModePushObject")) // 82B51E30
            {
                Field<Rotator>(m, mode, u"LocalRotation") = {};
                Field<float>(m, mode, u"LocalRotationZeroTimer") = 0.0f;
                if (ScriptObject* pawn = PawnOf(m, camera))
                    like_player(*pawn);
            }
            else if (Is(m, mode, u"SHGame.CameraModeTrajectory")) // 82B525D0
            {
                Field<Rotator>(m, mode, u"LocalRotation") = {};
                Field<ScriptObject*>(m, mode, u"Base") = nullptr;
                Field<bool>(m, mode, u"bFixRotation") = false;
                Field<bool>(m, mode, u"bOnDeath") = false;
                if (ScriptObject* pawn = PawnOf(m, camera))
                {
                    like_player(*pawn);
                    ScriptObject* base = Field<ScriptObject*>(m, *pawn, u"Base");
                    if ((Field<ScriptObject*>(m, mode, u"Base") = base))
                        Field<Rotator>(m, mode, u"BaseRotation") = Field<Rotator>(m, *base, u"Rotation");
                }
            }
            else if (Is(m, mode, u"SHGame.CameraModeDeath"))
                BeginDeath(m, state, mode);
            else if (Is(m, mode, u"SHGame.CameraModeDoorExt"))
                BeginAtDoor(m, state, mode);
            else if (Is(m, mode, u"SHGame.CameraModeLinked")) // 82B4CFD8
                Field<ScriptObject*>(m, mode, u"Actor") = nullptr;
            else if (Is(m, mode, u"SHGame.CameraModeReverse")) // 82B52128
                Lock(m, camera, true);
        }

        // Function 300: the last that is seen of a mode is gone
        void End(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            const auto release = [&](bool frozen_too) {
                ScriptObject& camera = CameraOf(m, mode);
                Lock(m, camera, false);
                if (frozen_too)
                    Freeze(m, camera, false);
            };
            if (Is(m, mode, u"SHGame.CameraModeDeath"))
                Field<ScriptObject*>(m, mode, u"Pawn") = nullptr;
            else if (Is(m, mode, u"SHGame.CameraModeDoorExt"))
                state.near_plane = Field<float>(m, mode, u"OldNearClippingPlane");
            else if (Is(m, mode, u"SHGame.CameraModeTrajectory"))
                Field<ScriptObject*>(m, mode, u"Base") = nullptr;
            else if (Is(m, mode, u"SHGame.CameraModeLinked"))
                Field<ScriptObject*>(m, mode, u"Actor") = nullptr;
            else if (Is(m, mode, u"SHGame.CameraModeFixedEye"))
            {
                Field<Rotator>(m, mode, u"Rotation") = Field<Rotator>(m, mode, u"PreviousModeRotation");
                state.near_plane = Field<float>(m, mode, u"OldNearClippingPlane");
                if (Is(m, mode, u"SHGame.CameraModeContest"))
                    release(true);
            }
            else if (Is(m, mode, u"SHGame.CameraModePath"))
                release(true);
            else if (Is(m, mode, u"SHGame.CameraModeReverse"))
                release(false);
        }

        // No class of modes has copies to give back (function 320).
        void Drop(ScriptMachine& m, EngineState& state, ScriptObject& camera, const char16_t* list, int32_t first, int32_t count)
        {
            ScriptArray& all = Field<ScriptArray>(m, camera, list);
            for (int32_t i = first; i < first + count; i++)
                if (ScriptObject* mode = InList(m, camera, list, all, i).Get<ScriptObject*>(u"CameraMode"))
                {
                    End(m, state, *mode);
                    Field<float>(m, *mode, u"Weight") = 0.0f;
                }
            RemoveFromArray(ElementOf(m, camera, list), all, first, count);
        }

        constexpr int32_t kMostBlends = 5;

        Members AddBlend(ScriptMachine& m, EngineState& state, ScriptObject& camera, const char16_t* list, ScriptObject& mode, float time, float exponent)
        {
            ScriptArray& all = Field<ScriptArray>(m, camera, list);
            if (all.count > kMostBlends)
                Drop(m, state, camera, list, 0, 1);
            InsertInArray(ElementOf(m, camera, list), all, all.count, 1); // 82B697F0
            const Members blend = InList(m, camera, list, all, all.count - 1);
            blend.Get<float>(u"TargetWeight") = 1.0f;
            blend.Get<float>(u"BlendTime2Go") = time;
            blend.Get<float>(u"BlendExponent") = exponent;
            blend.Get<ScriptObject*>(u"CameraMode") = &mode;
            return blend;
        }

        // Function 920: 82B45A70
        ScriptObject* Activate(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject& mode, float blend_time)
        {
            ScriptObject*& active = Field<ScriptObject*>(m, camera, u"ActiveCameraMode");
            if (active == &mode)
                return active;
            const Members blend = AddBlend(m, state, camera, u"CameraBlendList", mode, blend_time > 0.0f ? blend_time : Field<float>(m, mode, u"BlendTime"), Field<float>(m, mode, u"BlendExp"));
            blend.Get<uint8_t>(u"BlendType") = Field<uint8_t>(m, mode, u"BlendFunction");
            Begin(m, state, mode);
            Field<ScriptObject*>(m, camera, u"PreviousCameraMode") = active;
            active = &mode;
            CutTo(m, camera, mode);
            return &mode;
        }

        void CopyList(ScriptMachine& m, ScriptObject& to, const char16_t* name, ScriptObject* from, const char16_t* source)
        {
            if (from)
                CopyValue(*to.type->by_name.at({ m.World().Names().Index(name), 0 }), to.data + to.type->by_name.at({ m.World().Names().Index(name), 0 })->offset,
                          reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, *from, source)));
            else
                ResizeArray(ElementOf(m, to, name), Field<ScriptArray>(m, to, name), 0);
        }

        // 82B46AD0: how much farther away than usual the eye is in some modes. `op` gives their list, or null for none.
        void ScaleOffset(ScriptMachine& m, ScriptObject& camera, float scale, float time, ScriptObject* op)
        {
            Field<float>(m, camera, u"TargetCameraOffsetModifier") = scale;
            CopyList(m, camera, u"CameraOffsetModifierClasses", op, u"CameraOffsetModifierModes");
            Field<float>(m, camera, u"CameraOffsetModifierInterpTime2Go") = time;
            if (!(time < kNothing))
                return;
            Field<float>(m, camera, u"CameraOffsetModifier") = scale;
            const ScriptArray& modes = Field<ScriptArray>(m, camera, u"CameraModes");
            for (int32_t i = 0; i < modes.count; i++)
                PlaceEye(m, *At(modes, i));
        }

        // 82B46C10: the same for how wide it looks
        void ScaleWidth(ScriptMachine& m, ScriptObject& camera, float scale, float time, ScriptObject* op)
        {
            Field<float>(m, camera, u"TargetCameraFOVModifier") = scale;
            CopyList(m, camera, u"CameraFOVModifierClasses", op, u"CameraFOVModifierModes");
            Field<float>(m, camera, u"CameraFOVModifierInterpTime2Go") = time;
            if (time < kNothing)
                Field<float>(m, camera, u"CameraFOVModifier") = scale;
        }

        // Function 980: 82B462C0
        void Roll(ScriptMachine& m, ScriptObject& camera, float angle, float time)
        {
            Field<float>(m, camera, u"TargetRollAngle") = angle;
            Field<float>(m, camera, u"Time2TargetRollAngle") = time;
            if (!(time > kNothing))
                Field<float>(m, camera, u"RollAngle") = angle;
        }

        // Films for a camera.
        struct Playing
        {
            float rate = 1.0f, scale = 1.0f, blend_in = 0.0f, blend_out = 0.0f;
            bool loops = false, anywhere = false; // begins at some time of it
            float lasts = 0.0f;
        };

        // 8251D800
        void Stop(ScriptMachine& m, EngineState& state, ScriptObject& film, bool at_once)
        {
            if (!at_once && Field<float>(m, film, u"BlendOutTime") > 0.0f)
            {
                Field<float>(m, film, u"CurBlendOutTime") = 0.0f;
                Field<bool>(m, film, u"bBlendingOut") = true;
                return;
            }
            ScriptObject* group = Field<ScriptObject*>(m, film, u"InterpGroupInst");
            if (!group)
                throw ScriptError("a camera's film without its group");
            if (Field<ScriptObject*>(m, *group, u"Group"))
                HaltGroup(m, state, *group);
            Field<bool>(m, film, u"bFinished") = true;
            for (const char16_t* name : { u"MoveTrack", u"MoveInst", u"SourceAnimNode" })
                Field<ScriptObject*>(m, film, name) = nullptr;
        }

        // 8251D698
        void Play(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject* anim, ScriptObject* actor, const Playing& how)
        {
            ScriptObject* const definition = anim ? Field<ScriptObject*>(m, *anim, u"CameraInterpGroup") : nullptr;
            if (!definition)
                return;
            Stop(m, state, film, true);
            const auto set = [&](const char16_t* name, float value) { Field<float>(m, film, name) = value; };
            set(u"CurTime", how.anywhere ? (float(m.random.Next()) * 0x1.0002p-15f) * Field<float>(m, *anim, u"AnimLength") : 0.0f);
            Field<bool>(m, film, u"bLooping") = how.loops;
            Field<bool>(m, film, u"bBlendingIn") = true;
            Field<bool>(m, film, u"bBlendingOut") = false;
            Field<bool>(m, film, u"bFinished") = false;
            set(u"CurBlendInTime", 0.0f);
            set(u"CurBlendOutTime", 0.0f);
            Field<ScriptObject*>(m, film, u"CamAnim") = anim;
            set(u"PlayRate", how.rate);
            set(u"BasePlayScale", how.scale);
            set(u"BlendInTime", how.blend_in);
            set(u"BlendOutTime", how.blend_out);
            set(u"RemainingTime", how.lasts > 0.0f ? how.lasts - how.blend_out : 0.0f);
            ScriptObject& group = *Field<ScriptObject*>(m, film, u"InterpGroupInst");
            PlayGroup(m, state, group, *definition, actor);
            const ScriptArray &tracks = Field<ScriptArray>(m, *definition, u"InterpTracks"), &instances = Field<ScriptArray>(m, group, u"TrackInst");
            for (int32_t i = 0; i < instances.count; i++)
                if ((Field<ScriptObject*>(m, film, u"MoveTrack") = As(m, At(tracks, i), u"Engine.InterpTrackMove")))
                {
                    Field<ScriptObject*>(m, film, u"MoveInst") = At(instances, i);
                    break;
                }
        }

        // 8251D620: goes on in another way
        void GoOnWith(ScriptMachine& m, ScriptObject& film, const Playing& how)
        {
            const auto set = [&](const char16_t* name, float value) { Field<float>(m, film, name) = value; };
            if (Field<bool>(m, film, u"bBlendingOut"))
            {
                Field<bool>(m, film, u"bBlendingIn") = true;
                Field<bool>(m, film, u"bBlendingOut") = false;
                set(u"CurBlendOutTime", 0.0f);
                set(u"CurBlendInTime", (1.0f - 0.0f / Field<float>(m, film, u"BlendOutTime")) * how.blend_in); // it has just lost how far it was
            }
            set(u"PlayRate", how.rate);
            set(u"BasePlayScale", how.scale);
            set(u"BlendInTime", how.blend_in);
            set(u"BlendOutTime", how.blend_out);
            set(u"RemainingTime", how.lasts > 0.0f ? how.lasts - how.blend_out : 0.0f);
            Field<bool>(m, film, u"bFinished") = false;
        }

        // The last of the films that are not in use, or null: 826E80C0
        ScriptObject* TakeFilm(ScriptMachine& m, ScriptObject& camera)
        {
            ScriptArray& unused = Field<ScriptArray>(m, camera, u"FreeAnims");
            if (unused.count <= 0)
                return nullptr;
            ScriptObject* film = At(unused, unused.count - 1);
            RemoveFromArray(ElementOf(m, camera, u"FreeAnims"), unused, unused.count - 1, 1);
            return film;
        }

        // Function 896 of a camera: 8251BD00
        ScriptObject* PlayFilm(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* anim, const Playing& how, bool only_once)
        {
            const ScriptArray& active = Field<ScriptArray>(m, camera, u"ActiveAnims");
            for (int32_t i = 0; only_once && i < active.count; i++)
                if (ScriptObject* film = At(active, i); Field<ScriptObject*>(m, *film, u"CamAnim") == anim)
                {
                    GoOnWith(m, *film, how);
                    return film;
                }
            ScriptObject* film = TakeFilm(m, camera);
            if (!film)
                return nullptr;
            Append(m, camera, u"ActiveAnims", film);
            ScriptObject& fresh = *m.DefaultObject(ClassNamed(m, u"Engine.CameraAnimInst"));
            Field<float>(m, *film, u"TransientScaleModifier") = Field<float>(m, fresh, u"TransientScaleModifier");
            Field<uint8_t>(m, *film, u"PlaySpace") = Field<uint8_t>(m, fresh, u"PlaySpace");
            Field<ScriptObject*>(m, *film, u"SourceAnimNode") = nullptr;
            Play(m, state, *film, anim, Field<ScriptObject*>(m, camera, u"AnimCameraActor"), how);
            return film;
        }

        void StopShaking(ScriptMachine& m, EngineState& state, ScriptObject& camera)
        {
            ScriptObject*& film = Field<ScriptObject*>(m, camera, u"ShakeCameraAnimInst");
            if (!film)
                return;
            Stop(m, state, *film, true);
            Append(m, camera, u"FreeAnims", film);
            film = nullptr;
            Field<ScriptObject*>(m, camera, u"ShakeCameraTarget") = nullptr;
            m.Event(camera, u"StopShakeForceFeedbackWaveform"); // 82B3DBE0
        }

        Strength StrengthOf(ScriptMachine& m, ScriptObject& camera)
        {
            const auto number = [&](const char16_t* name) { return Field<float>(m, camera, name); };
            const auto byte = [&](const char16_t* name) { return Field<uint8_t>(m, camera, name); };
            Strength r{ .left = byte(u"ShakeMinLeftAmplitude"), .right = byte(u"ShakeMinRightAmplitude") };
            ScriptObject* target = Field<ScriptObject*>(m, camera, u"ShakeCameraTarget");
            if (!target)
                return r;
            ScriptObject* pawn = PawnOf(m, camera);
            const Vector way = Less(Field<Vector>(m, *target, u"Location"), Field<Vector>(m, pawn ? *pawn : camera, u"Location"));
            const float nearest = number(u"ShakeMinDistance"), farthest = number(u"ShakeMaxDistance");
            float part = 0.0f;
            if (farthest > nearest)
            {
                part = (std::sqrt(MulAdd(way.y, way.y, way.x * way.x)) - nearest) / (farthest - nearest);
                part = part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f;
            }
            const auto between = [&](float from, float to) { return MulAdd(to - from, part, from); };
            const auto whole = [&](uint8_t from, uint8_t to) { return uint8_t(int64_t(MulAdd(float(to - from), part, float(from)))); };
            r.scale = between(number(u"ShakeMinDistanceScale"), number(u"ShakeMaxDistanceScale"));
            r.rate = between(number(u"ShakeMinDistanceRate"), number(u"ShakeMaxDistanceRate"));
            r.left = whole(r.left, byte(u"ShakeMaxLeftAmplitude"));
            r.right = whole(r.right, byte(u"ShakeMaxRightAmplitude"));
            return r;
        }

        // 82B48648
        void Shake(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject& op)
        {
            ScriptObject* const anim = Field<ScriptObject*>(m, op, u"ShakeCameraAnim");
            if (!anim)
                return;
            StopShaking(m, state, camera);
            ScriptObject* const film = Field<ScriptObject*>(m, camera, u"ShakeCameraAnimInst") = TakeFilm(m, camera);
            if (!film)
                return;
            float lasts = Field<bool>(m, op, u"bUseShakeCameraAnimLength") ? Field<float>(m, *anim, u"AnimLength") : Field<float>(m, op, u"ShakeDuration");
            Field<ScriptObject*>(m, camera, u"ShakeCameraTarget") = Field<bool>(m, op, u"bScaleByDistance") ? Field<ScriptObject*>(m, op, u"ShakeCameraTarget") : nullptr;
            for (const char16_t* name : { u"ShakeMinDistance", u"ShakeMaxDistance", u"ShakeMinDistanceScale", u"ShakeMaxDistanceScale", u"ShakeMinDistanceRate", u"ShakeMaxDistanceRate", u"ShakeBlendOut" })
                Field<float>(m, camera, name) = Field<float>(m, op, name);
            for (const char16_t* name : { u"ShakeMinLeftAmplitude", u"ShakeMaxLeftAmplitude", u"ShakeMinRightAmplitude", u"ShakeMaxRightAmplitude" })
                Field<uint8_t>(m, camera, name) = Field<uint8_t>(m, op, name);
            const float in = Field<float>(m, op, u"ShakeBlendIn"), out = Field<float>(m, op, u"ShakeBlendOut"), weight = in > 0.0f ? 0.0f : 1.0f;
            Field<float>(m, camera, u"ShakeBlendTime2Go") = in;
            Field<float>(m, camera, u"ShakeBlendWeight") = weight;
            Field<float>(m, camera, u"ShakeBlendTargetWeight") = 1.0f;
            if (lasts > out)
                lasts = lasts - out;
            Field<float>(m, camera, u"ShakeDuration") = lasts;

            const Strength strength = StrengthOf(m, camera);
            Play(m, state, *film, anim, Field<ScriptObject*>(m, camera, u"AnimCameraActor"), { .rate = weight * strength.rate, .scale = weight * strength.scale, .loops = true });
            ScriptObject* const pad = Field<ScriptObject*>(m, camera, u"ShakeForceFeedbackWaveform");
            const ScriptArray* const samples = pad ? &Field<ScriptArray>(m, *pad, u"Samples") : nullptr;
            if (!samples || samples->count == 0)
                return;
            const Members sample = InList(m, *pad, u"Samples", *samples, 0);
            sample.Get<uint8_t>(u"LeftAmplitude") = uint8_t(int64_t(float(strength.left) * weight));
            sample.Get<uint8_t>(u"RightAmplitude") = uint8_t(int64_t(float(strength.right) * weight));
            sample.Get<uint8_t>(u"LeftFunction") = Field<uint8_t>(m, op, u"ShakeLeftFunction");
            sample.Get<uint8_t>(u"RightFunction") = Field<uint8_t>(m, op, u"ShakeRightFunction");
            Field<bool>(m, *pad, u"bIsLooping") = true;
            if (Field<bool>(m, op, u"bForceFeedback"))
            {
                sample.Get<float>(u"Duration") = 0.5f;
                m.Event(camera, u"PlayShakeForceFeedbackWaveform");
            }
        }

        // Function 984: 82B45708
        void Reset(ScriptMachine& m, EngineState& state, ScriptObject& camera)
        {
            for (const char16_t* list : { u"CameraActors", u"CameraBlendList", u"CameraPaths" })
                while (Field<ScriptArray>(m, camera, list).count != 0)
                    Drop(m, state, camera, list, 0, 1);
            ScriptObject& fresh = *m.DefaultObject(Field<ScriptObject*>(m, camera, u"Class"));
            for (const char16_t* name : { u"CameraOffsetModifier", u"CameraFOVModifier" })
                Field<float>(m, camera, name) = Field<float>(m, fresh, name);
            Field<float>(m, camera, u"CameraOffsetModifierInterpTime2Go") = 0.0f;
            Field<float>(m, camera, u"CameraFOVModifierInterpTime2Go") = 0.0f;
            Field<ScriptObject*>(m, camera, u"ActiveCameraMode") = nullptr;
            Field<ScriptObject*>(m, camera, u"PreviousCameraMode") = nullptr;
            Freeze(m, camera, false);
            Lock(m, camera, false);
            const ScriptArray& modes = Field<ScriptArray>(m, camera, u"CameraModes");
            for (int32_t i = 0; i < modes.count; i++)
                GiveCamera(m, *At(modes, i), camera);
            SetMode(m, state, camera, ClassNamed(m, u"SHGame.CameraModeOrbit"), 0.0f);
            if (ScriptObject* pawn = PawnOf(m, camera))
                Field<Matrix>(m, camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *pawn, u"Rotation"), Field<Vector>(m, *pawn, u"Location"));
        }

        // Function 916: 82B455B0. One way to look of each class there is, in the original's order: that of its classes, each followed by those
        // that come from it, then those of other packages
        void MakeModes(ScriptMachine& m, EngineState& state, ScriptObject& camera)
        {
            constexpr uint32_t kAbstract = 0x1;
            const ScriptProgram& program = m.Program();
            const DefinitionId top = program.Find(u"SHGame.CameraMode");
            ResizeArray(ElementOf(m, camera, u"CameraModes"), Field<ScriptArray>(m, camera, u"CameraModes"), 0);
            std::map<std::pair<bool, std::vector<std::u16string>>, DefinitionId> all; // a class that several levels bring counts once
            for (const auto& [id, definition] : program.All())
                if (const auto* cls = std::get_if<ClassDefinition>(&definition.what); cls && !(cls->flags & kAbstract) && program.IsA(id, top))
                {
                    std::vector<std::u16string> line;
                    for (DefinitionId one = id; one != top; one = program.Resolve(one.package, program.Get(one).parent))
                        line.insert(line.begin(), program.Name(one));
                    all.insert({ { id.package != top.package, line }, id });
                }
            for (const auto& [line, id] : all)
                Append(m, camera, u"CameraModes", m.MakeObject(id, &camera, {}, nullptr));
            ResizeArray(ElementOf(m, camera, u"CameraModeInstancePool"), Field<ScriptArray>(m, camera, u"CameraModeInstancePool"), 0);
            Reset(m, state, camera);
        }

        // Function 956: 82B46A48
        void Zoom(ScriptMachine& m, EngineState& state, ScriptObject& camera, bool on, float time)
        {
            bool& zoomed = Field<bool>(m, camera, u"bZoomEnabled");
            if (zoomed == on)
                return;
            zoomed = on;
            if (ScriptObject* active = ActiveMode(m, camera))
                SetMode(m, state, camera, ClassOf(m, *active), time);
        }
    }
    using namespace CameraParts;

    ScriptObject* PlayerCameraOf(ScriptMachine& m, EngineState& state)
    {
        for (ScriptObject* player : Players(m, state))
            if (ScriptObject* camera = As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera"))
                return camera;
        return nullptr;
    }

    ScriptObject* ActiveMode(ScriptMachine& m, ScriptObject& camera) { return Field<ScriptObject*>(m, camera, u"ActiveCameraMode"); }

    ScriptObject* ModeOf(ScriptMachine& m, ScriptObject& camera, const ScriptObject* cls)
    {
        const ScriptArray& modes = Field<ScriptArray>(m, camera, u"CameraModes");
        for (int32_t i = 0; i < modes.count; i++)
            if (ScriptObject* mode = At(modes, i); ClassOf(m, *mode) == cls)
                return mode;
        return nullptr;
    }

    void Freeze(ScriptMachine& m, ScriptObject& camera, bool frozen) { Field<bool>(m, camera, u"bCameraStateFrozen") = frozen; }

    void TurnMode(ScriptMachine& m, ScriptObject& mode, const Rotator& to)
    {
        Rotator& rotation = Field<Rotator>(m, mode, u"Rotation");
        rotation.pitch = to.pitch;
        rotation.yaw = to.yaw;
        if (!Is(m, mode, u"SHGame.CameraModeOrbit")) // 82B495B8; 82B4DF78 has limits
            return;
        rotation.pitch = std::min(rotation.pitch, WholeNumber(Field<float>(m, mode, u"AngleUpLimit") * kUnits));
        rotation.pitch = std::max(rotation.pitch, WholeNumber(Field<float>(m, mode, u"AngleDownLimit") * kUnits));
    }

    // 82B458C0
    ScriptObject* SetMode(ScriptMachine& m, EngineState& state, ScriptObject& camera, const ScriptObject* cls, float blend_time)
    {
        ScriptObject* const mode = cls ? ModeOf(m, camera, cls) : nullptr;
        if (!mode || Is(m, *mode, u"SHGame.CameraModePath"))
            return nullptr;
        const auto backwards = [&](ScriptObject& o) { return Is(m, o, u"SHGame.CameraModeReverse"); }; // function 344
        if (ScriptObject* active = ActiveMode(m, camera); active && backwards(*mode) != backwards(*active))
            blend_time = 0x1.a36e2ep-14f;
        const auto variant = [&](const char16_t* name) { return Field<ScriptObject*>(m, *mode, name); };
        if (Field<bool>(m, camera, u"bOtherWorld"))
        {
            if (ScriptObject* other = variant(u"OtherWorldMode"); other && !variant(u"NormalWorldMode"))
                return SetMode(m, state, camera, other, blend_time);
        }
        else if (ScriptObject* normal = variant(u"NormalWorldMode"))
            return SetMode(m, state, camera, normal, blend_time);
        if (Field<bool>(m, camera, u"bZoomEnabled"))
        {
            if (ScriptObject* zoomed = variant(u"ZoomedMode"); zoomed && !variant(u"NormalMode"))
                return SetMode(m, state, camera, zoomed, blend_time);
        }
        else if (ScriptObject* normal = variant(u"NormalMode"))
            return SetMode(m, state, camera, normal, blend_time);
        return Activate(m, state, camera, *mode, blend_time);
    }

    ScriptObject* FollowPath(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* path)
    {
        if (!path)
            return nullptr;
        const ScriptArray& paths = Field<ScriptArray>(m, camera, u"CameraPaths");
        for (int32_t i = 0; i < paths.count; i++)
            if (const Members blend = InList(m, camera, u"CameraPaths", paths, i); blend.Get<ScriptObject*>(u"CameraMode") == path && blend.Get<float>(u"TargetWeight") > 0.0f)
                return path;
        GiveCamera(m, *path, camera);
        AddBlend(m, state, camera, u"CameraPaths", *path, Field<float>(m, *path, u"BlendInTime"), Field<float>(m, *path, u"BlendExponent"));
        Begin(m, state, *path);
        CutTo(m, camera, *path);
        return path;
    }

    void LeavePath(ScriptMachine& m, ScriptObject& camera, ScriptObject& path)
    {
        const ScriptArray& paths = Field<ScriptArray>(m, camera, u"CameraPaths");
        for (int32_t i = 0; i < paths.count; i++)
        {
            const Members blend = InList(m, camera, u"CameraPaths", paths, i);
            if (blend.Get<ScriptObject*>(u"CameraMode") != &path)
                continue;
            blend.Get<float>(u"TargetWeight") = 0.0f;
            blend.Get<float>(u"BlendTime2Go") = Field<float>(m, path, u"BlendOutTime");
            blend.Get<float>(u"BlendExponent") = Field<float>(m, path, u"BlendExponent");
            ScriptObject* const active = ActiveMode(m, camera);
            if (paths.count == 1 && Field<bool>(m, path, u"bSetPlayerCameraRotation") && active)
            {
                const Rotator now = Inside(m, camera, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation"); // function 972
                TurnMode(m, *active, { now.pitch, now.yaw, 0 });
            }
            if (i != paths.count - 1)
                continue;
            if (ScriptObject* next = paths.count > 1 ? InList(m, camera, u"CameraPaths", paths, i - 1).Get<ScriptObject*>(u"CameraMode") : active)
                CutTo(m, camera, *next);
        }
    }

    // Function 952: the player is moved and turned at once, and the camera with them. 82B468C8, 82B49D50
    void CameraTeleported(ScriptMachine& m, ScriptObject& camera, const Vector& by, const Rotator& turn)
    {
        if (PawnOf(m, camera))
            Field<Matrix>(m, camera, u"PawnMatrix") = Field<Matrix>(m, camera, u"PawnMatrix") * Matrix::FromRotationAndOrigin(turn, by);
        const ScriptArray& blends = Field<ScriptArray>(m, camera, u"CameraBlendList");
        for (int32_t i = 0; i < blends.count; i++)
            if (ScriptObject* mode = InList(m, camera, u"CameraBlendList", blends, i).Get<ScriptObject*>(u"CameraMode"))
            {
                Rotator& rotation = Field<Rotator>(m, *mode, u"Rotation");
                rotation = Near(Plus(rotation, { 0, turn.yaw, 0 }));
            }
    }

    void ChangePlayerCamera(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        ScriptObject* const camera = PlayerCameraOf(m, state);
        if (!camera)
            return;
        const auto number = [&](const char16_t* name) { return Field<float>(m, op, name); };
        const int32_t inputs = Links(m, op, u"InputLinks").count;
        for (int32_t i = 0; i < inputs; i++)
        {
            if (!HasImpulse(m, op, i))
                continue;
            switch (i)
            {
            case 0: ScaleOffset(m, *camera, number(u"CameraOffsetModifier"), number(u"CameraOffsetModifierInterpTime"), &op); break;
            case 1: ScaleWidth(m, *camera, number(u"CameraFOVModifier"), number(u"CameraFOVModifierInterpTime"), &op); break;
            case 2:
                ScaleOffset(m, *camera, 1.0f, number(u"CameraOffsetModifierInterpTime"), nullptr);
                ScaleWidth(m, *camera, 1.0f, number(u"CameraFOVModifierInterpTime"), nullptr);
                break;
            case 3:
                if (ScriptObject* path = Field<ScriptObject*>(m, op, u"CameraModePath"))
                    Field<ScriptObject*>(m, op, u"ActivatedCameraModePath") = FollowPath(m, state, *camera, path);
                break;
            case 4:
                if (ScriptObject*& path = Field<ScriptObject*>(m, op, u"ActivatedCameraModePath"))
                {
                    LeavePath(m, *camera, *path);
                    path = nullptr;
                }
                break;
            case 5: Roll(m, *camera, number(u"CameraRoll"), number(u"CameraRollSetInterpTime")); break;
            case 6: Roll(m, *camera, 0.0f, number(u"CameraRollResetInterpTime")); break;
            case 7:
            {
                ScriptObject *const cls = Field<ScriptObject*>(m, op, u"CameraMode"), *const active = ActiveMode(m, *camera);
                ScriptObject*& before = Field<ScriptObject*>(m, op, u"PreviousCameraMode");
                if (Field<bool>(m, *camera, u"bCameraStateFrozen") || !active || before || !cls || m.Program().IsA(cls->stored, m.Program().Find(u"SHGame.CameraModePath")))
                    break;
                before = Field<ScriptObject*>(m, *active, u"Class");
                SetMode(m, state, *camera, cls, number(u"CameraModeBlendInTime"));
                Freeze(m, *camera, true);
                break;
            }
            case 8:
                if (ScriptObject*& before = Field<ScriptObject*>(m, op, u"PreviousCameraMode"))
                {
                    SetMode(m, state, *camera, before, number(u"CameraModeBlendOutTime"));
                    Freeze(m, *camera, false);
                    before = nullptr;
                }
                break;
            case 9: Shake(m, state, *camera, op); break;
            case 10:
                if (!Field<ScriptObject*>(m, *camera, u"ShakeCameraAnimInst"))
                    break;
                if (const float out = number(u"ShakeBlendOut"); out > 0.0f)
                {
                    Field<float>(m, *camera, u"ShakeDuration") = 0.0f;
                    Field<float>(m, *camera, u"ShakeBlendTargetWeight") = 0.0f;
                    Field<float>(m, *camera, u"ShakeBlendTime2Go") = out;
                }
                else
                    StopShaking(m, state, *camera);
                break;
            default: break;
            }
            Fire(Output(m, op, 0));
        }
    }

    namespace
    {
        // Its script says so (GetActorEyesViewPoint), which may leave both as they are.
        View FromEyes(ScriptMachine& m, ScriptObject& actor, const Vector& at, const Rotator& now)
        {
            const ScriptFunction* f = m.FindFunction(actor, m.NameFrom(u"GetActorEyesViewPoint"));
            if (!f || f->parameters.size() < 2)
                throw ScriptError("a camera that does not know where it looks");
            const uint32_t place = f->parameters[0]->offset, turn = f->parameters[1]->offset;
            View view{ at, now };
            const auto give = [&](std::byte* values) { *reinterpret_cast<Vector*>(values + place) = view.at, *reinterpret_cast<Rotator*>(values + turn) = view.turned; };
            m.Event(actor, *f, give, [&](const std::byte* values) {
                view.at = *reinterpret_cast<const Vector*>(values + place);
                view.turned = *reinterpret_cast<const Rotator*>(values + turn);
            });
            return view;
        }
    }

    // 82B48FA8
    Rotator LookFromEyes(ScriptMachine& m, ScriptObject& actor, const Rotator& now) { return FromEyes(m, actor, {}, now).turned; }
    CameraParts::View CameraParts::EyesOf(ScriptMachine& m, ScriptObject& actor) { return FromEyes(m, actor, {}, {}); }

    namespace
    {
        ScriptObject& PlayerOf(ScriptMachine& m, ScriptObject& camera)
        {
            ScriptObject* const player = m.Use(Field<ScriptObject*>(m, camera, u"PCOwner"));
            return player ? *player : throw ScriptError("a camera of nobody");
        }

        void TellAboutView(ScriptMachine& m, EngineState& state, ScriptObject& player) // 82527AF0
        {
            constexpr uint8_t kClient = 3; // of WorldInfo.ENetMode
            if (!As(m, m.Use(Field<ScriptObject*>(m, player, u"Player")), u"Engine.LocalPlayer") && Field<uint8_t>(m, *WorldInfo(state), u"NetMode") != kClient)
                throw NotWritten("what a player at another machine sees");
        }

        // 8251AAA8: what a camera looks at; `now` is its ViewTarget or its PendingViewTarget
        void LookAt(ScriptMachine& m, EngineState& state, ScriptObject& camera, const Members& now, ScriptObject* what)
        {
            ScriptObject*& target = now.Get<ScriptObject*>(u"Target");
            ScriptObject* const before = m.Use(target);
            if (!what || what == before)
                return;
            target = what;
            now.Get<float>(u"AspectRatio") = Field<float>(m, camera, u"DefaultAspectRatio");
            now.Inside(u"POV").Get<float>(u"FOV") = Field<float>(m, camera, u"DefaultFOV");
            ScriptObject& player = PlayerOf(m, camera);
            m.Tell(*what, u"BecomeViewTarget", &player);
            if (before)
                m.Tell(*before, u"EndViewTarget", &player);
            TellAboutView(m, state, player);
        }

        // 8251AB58, function 892: whether what it looks at is still there; if not, the player's person or the player
        void CheckView(ScriptMachine& m, EngineState& state, ScriptObject& camera, const Members& now)
        {
            ScriptObject &player = PlayerOf(m, camera), *&target = now.Get<ScriptObject*>(u"Target"), *&of = now.Get<ScriptObject*>(u"PRI");
            const auto gone = [&](ScriptObject& one) { return Field<bool>(m, one, u"bDeleteMe"); };
            const auto person = [&](ScriptObject* one) { return As(m, m.Use(one), u"Engine.Pawn"); };
            if (!m.Use(target))
                target = &player;
            if (target == &player || (person(target) && target == Field<ScriptObject*>(m, player, u"Pawn")))
                of = nullptr;
            else if (Is(m, *target, u"Engine.Controller") || Is(m, *target, u"Engine.Pawn"))
                of = Field<ScriptObject*>(m, *target, u"PlayerReplicationInfo");
            else
                of = As(m, target, u"Engine.PlayerReplicationInfo");
            if (m.Use(of) && !gone(*of))
                if (gone(*target) || !person(target) || Field<ScriptObject*>(m, *target, u"PlayerReplicationInfo") != of)
                {
                    target = nullptr;
                    ScriptObject* const owner = As(m, m.Use(Field<ScriptObject*>(m, *of, u"Owner")), u"Engine.Controller");
                    if (ScriptObject* const body = owner ? m.Use(Field<ScriptObject*>(m, *owner, u"Pawn")) : nullptr; body && !gone(*body))
                        LookAt(m, state, camera, now, body);
                    else
                        of = nullptr;
                }
            if (!m.Use(target) || gone(*target))
            {
                ScriptObject* const body = m.Use(Field<ScriptObject*>(m, player, u"Pawn"));
                LookAt(m, state, camera, now, body && !gone(*body) && !Field<bool>(m, *body, u"bPendingDelete") ? body : &player);
            }
            Field<ScriptObject*>(m, player, u"ViewTarget") = target;
            Field<ScriptObject*>(m, player, u"RealViewTarget") = of;
        }
    }

    ScriptObject* ViewOf(ScriptMachine& m, EngineState& state, ScriptObject& camera)
    {
        for (const char16_t* const which : { u"PendingViewTarget", u"ViewTarget" })
            if (const Members view = Inside(m, camera, which); view.Get<ScriptObject*>(u"Target") || which == std::u16string_view(u"ViewTarget"))
            {
                CheckView(m, state, camera, view);
                if (ScriptObject* const what = view.Get<ScriptObject*>(u"Target"))
                    return what;
            }
        return nullptr;
    }

    void SetView(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* what, const Passage& how, bool locks)
    {
        const Members present = Inside(m, camera, u"ViewTarget"), later = Inside(m, camera, u"PendingViewTarget");
        if (!what)
            what = &PlayerOf(m, camera);
        CheckView(m, state, camera, present);
        ScriptObject *&now = present.Get<ScriptObject*>(u"Target"), *&next = later.Get<ScriptObject*>(u"Target");
        if (next)
            CheckView(m, state, camera, later);
        if (next && what == next)
            return;
        if (what == now)
        {
            if (next)
                TellAboutView(m, state, PlayerOf(m, camera));
            next = nullptr;
            return;
        }
        if (!(how.seconds > 0.0f))
        {
            LookAt(m, state, camera, present, what);
            CheckView(m, state, camera, present);
            next = nullptr;
            return;
        }
        if (!next)
            next = now;
        CopyValues(present.Inside(u"POV").Type(), present.Inside(u"POV").Data(), Inside(m, camera, u"LastFrameCameraCache").Inside(u"POV").Data());
        Field<float>(m, camera, u"BlendTimeToGo") = how.seconds;
        const Members passes = Inside(m, camera, u"BlendParams");
        passes.Get<float>(u"BlendTime") = how.seconds, passes.Get<uint8_t>(u"BlendFunction") = how.kind, passes.Get<float>(u"BlendExp") = how.exponent, passes.Get<bool>(u"bLockOutgoing") = locks;
        LookAt(m, state, camera, later, what);
        CheckView(m, state, camera, later);
    }

    void LookThrough(ScriptMachine& m, ScriptObject& camera, ScriptObject* actor, const Passage& how)
    {
        actor = As(m, actor, u"Engine.CameraActor");
        if (!actor)
            return;
        ScriptArray& through = Field<ScriptArray>(m, camera, u"CameraActors");
        if (through.count > 0)
            if (const Members last = InList(m, camera, u"CameraActors", through, through.count - 1); last.Get<ScriptObject*>(u"CameraActor") == actor && last.Get<float>(u"TargetWeight") > 0.0f)
                return;
        InsertInArray(ElementOf(m, camera, u"CameraActors"), through, through.count, 1);
        const Members now = InList(m, camera, u"CameraActors", through, through.count - 1);
        now.Get<float>(u"TargetWeight") = 1.0f;
        now.Get<ScriptObject*>(u"CameraActor") = actor;
        if (Is(m, *actor, u"SHGame.SHCameraActor"))
        {
            now.Get<float>(u"BlendTime2Go") = Field<float>(m, *actor, u"BlendOutTimeFromPlayerCamera");
            now.Get<float>(u"BlendExponent") = Field<float>(m, *actor, u"BlendOutExponent");
            now.Get<uint8_t>(u"BlendType") = Field<bool>(m, *actor, u"bUseBlendOutType") ? Field<uint8_t>(m, *actor, u"BlendOutType") : 7;
            now.Get<float>(u"HoldTime") = Field<float>(m, *actor, u"HoldTime");
        }
        else
            now.Get<float>(u"BlendTime2Go") = how.seconds, now.Get<float>(u"BlendExponent") = how.exponent, now.Get<uint8_t>(u"BlendType") = how.kind;
        ScriptObject* player = Field<ScriptObject*>(m, camera, u"PCOwner");
        now.Get<bool>(u"bCinematicMode") = player && Field<bool>(m, *player, u"bCinematicMode");
        Field<bool>(m, camera, u"bViewRotationCut") = true;
        Rotator& cut = Field<Rotator>(m, camera, u"ViewRotationCut");
        cut = LookFromEyes(m, *actor, cut);
        Inside(m, camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = actor;
    }

    // 82B490F8
    void LookAway(ScriptMachine& m, EngineState& state, ScriptObject& camera, ScriptObject* actor, const Passage& how)
    {
        actor = As(m, actor, u"Engine.CameraActor");
        if (!actor)
            return;
        const ScriptArray& through = Field<ScriptArray>(m, camera, u"CameraActors");
        const bool own = Is(m, *actor, u"SHGame.SHCameraActor");
        for (int32_t i = 0; i < through.count; i++)
        {
            const Members one = InList(m, camera, u"CameraActors", through, i);
            if (one.Get<ScriptObject*>(u"CameraActor") != actor || !(one.Get<float>(u"TargetWeight") > 0.0f))
                continue;
            one.Get<float>(u"TargetWeight") = 0.0f;
            if (!own)
            {
                one.Get<float>(u"BlendTime2Go") = how.seconds, one.Get<uint8_t>(u"BlendType") = how.kind, one.Get<float>(u"BlendExponent") = how.exponent;
                continue;
            }
            one.Get<float>(u"BlendTime2Go") = Field<float>(m, *actor, u"BlendInTimeToPlayerCamera");
            one.Get<float>(u"BlendExponent") = Field<float>(m, *actor, u"BlendInExponent");
            one.Get<uint8_t>(u"BlendType") = Field<bool>(m, *actor, u"bUseBlendInType") ? Field<uint8_t>(m, *actor, u"BlendInType") : 7;
            if (Field<bool>(m, *actor, u"bResetPlayerCamera"))
                if (ScriptObject* mode = ActiveMode(m, camera))
                {
                    const Rotator& as = Field<Rotator>(m, *actor, u"Rotation");
                    constexpr float kDegree = 0x1.6c16c2p+7f;
                    TurnMode(m, *mode, Field<bool>(m, *actor, u"bSetCameraActorAnglesToPlayerCamera")
                        ? Rotator{ as.pitch, as.yaw, 0 }
                        : Rotator{ WholeNumber(Field<float>(m, *actor, u"ResetPlayerCameraVerAngle") * kDegree), WholeNumber(Field<float>(m, *actor, u"ResetPlayerCameraHorAngle") * kDegree), 0 });
                }
            // 82B45050: what is heard while it turns
            for (const char16_t* name : { u"TurnRight", u"TurnLeft", u"TurnUp", u"TurnDown", u"ZoomIn", u"ZoomOut" })
                if (ScriptObject* sound = Field<ScriptObject*>(m, *actor, (std::u16string(u"AudioComponent_") + name).c_str()); sound && Field<ScriptObject*>(m, *sound, u"SoundCue") && Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished"))
                    HaltSound(m, state, *sound);
        }
    }

    bool ShakeCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, int32_t strength)
    {
        constexpr float kFade = 0x1.99999ap-4f;
        const char16_t* name = strength > 30 ? u"Shake_Extra" : strength > 20 ? u"Shake_Big" : strength > 10 ? u"Shake_Medium" : u"Shake_Light";
        return PlayFilm(m, state, camera, Field<ScriptObject*>(m, camera, name), { .blend_in = kFade, .blend_out = kFade }, false) != nullptr;
    }
    ScriptObject* PlayCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& camera, const CameraFilm& how)
    {
        return PlayFilm(m, state, camera, how.film, { .blend_in = how.blend_in, .blend_out = how.blend_out, .loops = how.loops, .lasts = how.lasts }, true);
    }
    void StopCameraFilm(ScriptMachine& m, EngineState& state, ScriptObject& film) { Stop(m, state, film, true); }

    void RegisterPlayerCamera(ScriptMachine& machine, EngineState& state)
    {
        const auto playing = [](NativeCall& call, uint32_t first) { return Playing{ call.Get(first, 1.0f), call.Get(first + 1, 1.0f), call.Get(first + 2, 0.0f), call.Get(first + 3, 0.0f) }; };
        machine.Register(u"Engine.CameraAnimInst.Play", [&state, playing](NativeCall& call) { // 82595428
            Playing how = playing(call, 2);
            how.loops = call.Get(6, false);
            how.anywhere = call.Get(7, false);
            how.lasts = call.Get(8, 0.0f);
            Play(call.machine, state, *call.self, call.Get<ScriptObject*>(0, nullptr), call.Get<ScriptObject*>(1, nullptr), how);
        });
        machine.Register(u"SHGame.SHPlayerCamera.InternalProcessViewRotation", [&state](NativeCall& call) { // 82B3D8D0
            TurnCamera(call.machine, state, *call.self, call.Get<float>(0, 0.0f), call.Get<Rotator>(1), call.Get<Rotator>(2));
        });
        RegisterCameraFrame(machine, state);
        machine.Register(u"Engine.CameraAnimInst.Update", [playing](NativeCall& call) { // 82595680
            Playing how = playing(call, 0);
            how.lasts = call.Get(4, 0.0f);
            GoOnWith(call.machine, *call.self, how);
        });
        machine.Register(u"Engine.CameraAnimInst.Stop", [&state](NativeCall& call) { Stop(call.machine, state, *call.self, call.Get(0, false)); }); // 82595898
        machine.Register(u"Engine.Camera.PlayCameraAnim", [&state, playing](NativeCall& call) { // 82595DC8
            Playing how = playing(call, 1);
            how.loops = call.Get(5, false);
            how.anywhere = call.Get(6, false);
            how.lasts = call.Get(7, 0.0f);
            call.Return(PlayFilm(call.machine, state, *call.self, call.Get<ScriptObject*>(0, nullptr), how, call.Get(8, false)));
        });
        machine.Register(u"Engine.Camera.StopAllCameraAnims", [&state](NativeCall& call) { // 82596098, 8251BF40
            const ScriptArray& active = Field<ScriptArray>(call.machine, *call.self, u"ActiveAnims");
            for (int32_t i = 0; i < active.count; i++)
                Stop(call.machine, state, *At(active, i), call.Get(0, false));
        });
        machine.Register(u"Engine.Camera.StopCameraAnim", [&state](NativeCall& call) { // 82596210, 8251C008
            if (ScriptObject* film = call.Get<ScriptObject*>(0, nullptr))
                Stop(call.machine, state, *film, call.Get(1, false));
        });

        machine.Register(u"Engine.Camera.CheckViewTarget", [&state](NativeCall& call) { // 82595C00
            CheckView(call.machine, state, *call.self, Members(call.machine, *call.function.parameters[0]->structure, call.Place(0)));
        });
        // VERIFIED_NOOP: 82599C28 calls function 1148, for this class 82A0BD40, which only returns. Its camera follows whoever is played by itself.
        machine.Register(u"SHGame.SHPlayerController.SetViewTarget", [](NativeCall&) {});
        machine.Register(u"SHGame.SHPlayerController.PostInitAI", [&state](NativeCall& call) { MeetEnemies(call.machine, state, *call.self); }); // function 1380
        machine.Register(u"SHGame.SHPlayerController.RestoreStateAfterRespawn", [&state](NativeCall& call) { // function 1260, 82BF7A40
            ScriptObject* const manager = SaveManager(call.machine, state);
            bool& wanted = Field<bool>(call.machine, *call.self, u"bRestoreStateAfterRespawn");
            if (!manager || !wanted)
                return call.machine.Warn("a player who comes back without anything that is to come back");
            ReadGameAgain(call.machine, state, *manager);
            wanted = false;
        });
        machine.Register(u"Engine.Camera.SetViewTarget", [&state](NativeCall& call) { // 82595CB0
            ScriptMachine& m = call.machine;
            Passage how;
            bool locks = false;
            if (call.Given(1))
            {
                const Members given(m, *call.function.parameters[1]->structure, call.Place(1));
                how = { given.Get<float>(u"BlendTime"), given.Get<uint8_t>(u"BlendFunction"), given.Get<float>(u"BlendExp") }, locks = given.Get<bool>(u"bLockOutgoing");
            }
            SetView(m, state, *call.self, m.Use(call.Get<ScriptObject*>(0)), how, locks);
        });
        machine.Register(u"SHGame.SHPlayerCamera.SetActiveCameraMode", [&state](NativeCall& call) { // 82B3D3A8
            call.Return(SetMode(call.machine, state, *call.self, call.Get<ScriptObject*>(0, nullptr), call.Get(1, 0.0f)));
        });
        machine.Register(u"SHGame.SHPlayerCamera.GetCameraMode", [](NativeCall& call) { call.Return(ModeOf(call.machine, *call.self, call.Get<ScriptObject*>(0, nullptr))); }); // 82B3D478
        machine.Register(u"SHGame.SHPlayerCamera.GetActiveCameraMode", [](NativeCall& call) { call.Return(ActiveMode(call.machine, *call.self)); });                                // 8295ABB8
        machine.Register(u"SHGame.SHPlayerCamera.GetPreviousCameraMode", [](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, u"PreviousCameraMode")); }); // 8295AC00
        machine.Register(u"SHGame.SHPlayerCamera.FreezeCameraState", [](NativeCall& call) { Freeze(call.machine, *call.self, call.Get(0, false)); }); // 82B3D4F8
        machine.Register(u"SHGame.SHPlayerCamera.IsCameraStateFrozen", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bCameraStateFrozen")); }); // 82B3D598
        machine.Register(u"SHGame.SHPlayerCamera.PlayShakeAnim", [&state](NativeCall& call) { // 82B3D5E0, 82B46778
            call.Return(ShakeCamera(call.machine, state, *call.self, call.Get(0, 0)));
        });
        machine.Register(u"SHGame.SHPlayerCamera.OnPlayerTeleport", [](NativeCall& call) { CameraTeleported(call.machine, *call.self, call.Get<Vector>(0), call.Get<Rotator>(1)); }); // 82B3D660
        machine.Register(u"SHGame.SHPlayerCamera.SetZoom", [&state](NativeCall& call) { Zoom(call.machine, state, *call.self, call.Get(0, false), call.Get(1, 0.0f)); });     // 82B3D710
        machine.Register(u"SHGame.SHPlayerCamera.SetRollAngle", [](NativeCall& call) { Roll(call.machine, *call.self, call.Get(0, 0.0f), call.Get(1, 0.0f)); });              // 82B3DB00
        machine.Register(u"SHGame.SHPlayerCamera.GetCameraLocation", [](NativeCall& call) { // 82B3DA30
            call.Return(Inside(call.machine, *call.self, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"));
        });
        machine.Register(u"SHGame.SHPlayerCamera.GetCameraRotation", [](NativeCall& call) { // 82B3DA98
            call.Return(Inside(call.machine, *call.self, u"CameraCache").Inside(u"POV").Get<Rotator>(u"Rotation"));
        });
        machine.Register(u"SHGame.SHPlayerCamera.InitCameraModes", [&state](NativeCall& call) { MakeModes(call.machine, state, *call.self); }); // 82B3D388
        machine.Register(u"SHGame.SHPlayerCamera.Reset", [&state](NativeCall& call) { Reset(call.machine, state, *call.self); }); // 82B3DBC0
    }
}
