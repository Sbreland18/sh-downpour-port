#include "bone_controls.h"

#include "aims.h"
#include "animation_poses.h"
#include "animation_stages.h"
#include "components.h"
#include "player_camera.h"
#include "poses.h"
#include "scalar_math.h"
#include "world_checks.h"

#include <cmath>
#include <optional>
#include <utility>

namespace Native
{
    namespace
    {
        constexpr float kLeast = 0x1.4f8b58p-17f;            // 1e-5: less than this counts as nothing
        constexpr float kSmall = 0x1.a36e2ep-14f;            // 1e-4
        constexpr float kTiny = 0x1.5798eep-27f;             // 1e-8
        constexpr double kNothing = 0x1.5798ee2308c3ap-27;   // 1e-8
        constexpr double kRadians = 0x1.1df46a2529d39p-6;    // of a degree
        constexpr float kDegrees = 0x1.68p-8f;               // 360 / 65,536
        constexpr float kUnits = 0x1.6c16c2p+7f;             // 65,536 / 360

        // What the kinds of controls need of the mesh that they work on
        struct Work
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& control;
            ScriptObject& mesh;
            const Skeleton& skeleton;
            BoneAtom *local, *space;
            int32_t bone;

            template <typename T> T& Of(const char16_t* name) const { return Field<T>(m, control, name); }
            int32_t Parent(int32_t i) const { return int32_t(skeleton.parents.at(size_t(i))); }
            Matrix Placed(int32_t i) const { return ToMatrix(At(i).turn, At(i).place, At(i).scale); }
            BoneAtom& At(int32_t i) const
            {
                if (i < 0 || size_t(i) >= skeleton.bones.size())
                    throw ScriptError("a control of a bone that the mesh does not have");
                return space[i];
            }
        };

        ScriptObject* As(ScriptMachine& m, ScriptObject* o, const char16_t* cls) { return o && m.Program().IsA(m.Use(o)->type->id, m.Program().Find(cls)) ? o : nullptr; }
        ScriptObject& World(const EngineState& state) { return *state.levels[0].actors[0]; }
        bool Named(ScriptName name) { return name.index || name.number; }

        Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }
        Vector Cross(const Vector& a, const Vector& b) { return { MulSub(a.y, b.z, a.z * b.y), MulSub(a.z, b.x, a.x * b.z), MulSub(a.x, b.y, a.y * b.x) }; }
        Vector PlaceOf(const Matrix& a) { return { a.m[3][0], a.m[3][1], a.m[3][2] }; }
        void Put(Matrix& a, const Vector& place) { a.m[3][0] = place.x, a.m[3][1] = place.y, a.m[3][2] = place.z; }

        // The square of a length, by the order in which the original adds up; each of these is somewhere in it.
        float SquareZYX(const Vector& v) { return MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y)); }
        float SquareXYZ(const Vector& v) { return MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y)); }
        float SquareXZY(const Vector& v) { return MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z)); }
        float SquareZXY(const Vector& v) { return MulAdd(v.y, v.y, MulAdd(v.z, v.z, v.x * v.x)); }

        // As a direction; nothing if it is hardly any
        Vector Direction(const Vector& v, float square) { return square == 1.0f ? v : square < kTiny ? Vector{} : Times(v, float(1.0 / std::sqrt(double(square)))); }
        // 82BC3910: forwards if it is hardly any
        Vector DirectionOrAhead(const Vector& v)
        {
            const float square = SquareXYZ(v);
            if (double(square) < kNothing)
                return { 1, 0, 0 };
            return double(std::fabs(1.0f - square)) < kNothing ? v : Times(v, float(1.0 / std::sqrt(double(square))));
        }
        bool IsSmall(const Vector& v) { return std::fabs(v.x) < kSmall && std::fabs(v.y) < kSmall && std::fabs(v.z) < kSmall; }

        // Where a place is, from where a frame is
        Vector Through(const Vector& v, const Matrix& by)
        {
            const auto one = [&](size_t i) { return MulAdd(by.m[0][i], v.x, MulAdd(by.m[1][i], v.y, by.m[2][i] * v.z)) + by.m[3][i]; };
            return { one(0), one(1), one(2) };
        }

        // 82355BB8
        Quaternion TurnAbout(const Vector& axis, float angle)
        {
            const float half = angle * 0.5f, sine = float(Sin(double(half)));
            return { axis.x * sine, axis.y * sine, axis.z * sine, float(Cos(double(half))) };
        }
        // 82A89B50
        float AngleBetween(const Vector& from, const Vector& to, Vector& axis)
        {
            const Vector a = Direction(from, SquareXYZ(from)), b = Direction(to, SquareXYZ(to));
            const Vector across = Cross(a, b);
            axis = Direction(across, SquareZYX(across));
            const float likeness = MulAdd(b.x, a.x, MulAdd(b.z, a.z, b.y * a.y));
            return float(Acos(double(likeness < -1.0f ? -1.0f : likeness < 1.0f ? likeness : 1.0f)));
        }
        Matrix TurnTo(const Vector& from, const Vector& to)
        {
            Vector axis;
            const float angle = AngleBetween(from, to, axis);
            return ToMatrix(TurnAbout(axis, angle));
        }
        // 82A89A60: turned where it is
        Matrix TurnedInPlace(const Matrix& a, const Matrix& by)
        {
            Matrix r = a * by;
            Put(r, PlaceOf(a));
            return r;
        }

        BoneAtom AtomOf(Matrix a, bool other_order = false)
        {
            a.NormalizeAxes(); // which leaves the place alone
            return { ToQuaternion(a, other_order), PlaceOf(a), 1.0f };
        }
        // What undoes a bone's place
        BoneAtom Undone(const BoneAtom& a, bool even_without_size = false)
        {
            if (!even_without_size && !(std::fabs(a.scale) > 0.0f))
                return { { 0, 0, 0, 1 }, {}, 1.0f };
            const float by = 1.0f / a.scale;
            const Quaternion back{ -a.turn.x, -a.turn.y, -a.turn.z, a.turn.w };
            const Quaternion at = Turned(Turned(back, { by * a.place.x, by * a.place.y, by * a.place.z, 0.0f }), a.turn);
            return { back, { -at.x, -at.y, -at.z }, by };
        }

        // Function 344: how much a control counts. 826F1F88, and 82BB9FF0 for one that looks
        float WeightOf(const Work& w)
        {
            const float strength = w.Of<float>(u"ControlStrength");
            const bool by_animation = w.Of<bool>(u"bControlledByAnimMetada");
            if (!As(w.m, &w.control, u"SHGame.SHSkelControlLookAt"))
                return by_animation ? w.Of<float>(u"AnimMetadataWeight") * strength : strength;
            const float looks = w.Of<float>(u"LookAtAlpha");
            return w.Of<float>(u"ControlWeight") * (by_animation ? looks * w.Of<float>(u"AnimMetadataWeight") * strength : looks * strength);
        }

        // ---- Heads that look (SHGame.SHSkelControlLookAt) ----

        // 826F1750
        Vector AxisOf(uint8_t axis, bool opposite)
        {
            const Vector v{ axis == 1 ? 1.0f : 0.0f, axis == 2 ? 1.0f : 0.0f, axis == 1 || axis == 2 ? 0.0f : 1.0f };
            return opposite ? Times(v, -1.0f) : v;
        }

        // 82715570: from the mesh to the frame that something is given in, which may be that of a bone by name
        BoneAtom IntoFrame(const Work& w, uint8_t frame, ScriptName name)
        {
            enum : uint8_t { kWorld, kActor, kMesh, kParent, kBone, kOther };
            const BoneAtom same{ { 0, 0, 0, 1 }, {}, 1.0f };
            ScriptObject* const owner = Field<ScriptObject*>(w.m, w.mesh, u"Owner");
            if (frame == kWorld || (frame == kActor && !owner))
                return Field<BoneAtom>(w.m, w.mesh, u"LocalToWorldBoneAtom");
            if (frame == kActor)
                return AtomOf(Field<Matrix>(w.m, w.mesh, u"LocalToWorld") * ActorToWorld(w.m, *w.m.Use(owner)).Inverse());
            if (frame == kParent && w.bone)
                return Undone(w.At(w.Parent(w.bone)));
            if (frame == kBone)
                return Undone(w.At(w.bone));
            if (frame == kOther)
                if (const int32_t other = BoneNamed(w.state, Field<ScriptObject*>(w.m, w.mesh, u"SkeletalMesh"), name); other >= 0)
                    return Undone(w.At(other));
            return same;
        }

        Vector TurnedBy(const BoneAtom& by, const Vector& v)
        {
            const Quaternion &q = by.turn, at = Turned(Turned(q, { v.x * by.scale, v.y * by.scale, v.z * by.scale, 0.0f }), { -q.x, -q.y, -q.z, q.w });
            return { at.x, at.y, at.z };
        }

        // 82BB9810, function 356: how far the head goes with it
        void Limit(const Work& w, Vector& way)
        {
            if (w.Of<bool>(u"bEnableLimit"))
            {
                const Rotator ahead = ToRotator(w.Of<Vector>(u"BaseLookDir")), wanted = ToRotator(way);
                Rotator middle = ahead;
                if (w.Of<bool>(u"bLimitBasedOnRefPose"))
                {
                    BoneAtom rest = w.skeleton.rest.at(size_t(w.bone));
                    rest.scale = 1.0f;
                    middle = ToRotator(TurnedBy(Carried(w.At(w.Parent(w.bone)), rest), AxisOf(w.Of<uint8_t>(u"LookAtAxis"), w.Of<bool>(u"bInvertLookAtAxis"))));
                }
                const auto near = [](uint32_t angle) { return int32_t(int16_t(uint16_t(angle))); };
                const auto degrees = [&](int32_t from, int32_t to) { return float(near(uint32_t(near(uint32_t(to))) - uint32_t(near(uint32_t(from))))) * kDegrees; };
                const float yaw = degrees(middle.yaw, wanted.yaw), pitch = degrees(middle.pitch, wanted.pitch);

                // Looks at what is too far away less and less
                float part = 1.0f;
                const float seconds = w.Of<float>(u"DeltaTime");
                ScriptObject* const mesh = As(w.m, &w.mesh, u"SHGame.SHAnimSkelMeshComponent");
                if (!mesh || !Field<bool>(w.m, *mesh, u"bDisableLookAtLimits"))
                {
                    bool &yaw_out = w.Of<bool>(u"bOuterYawInvaded"), &pitch_out = w.Of<bool>(u"bOuterPitchInvaded");
                    const bool yaw_was = yaw_out, pitch_was = pitch_out;
                    const auto beyond = [&](float angle, const char16_t* most) { return angle > w.Of<float>(most) || angle < -w.Of<float>(most); };
                    if (beyond(yaw, u"MaxOuterLeftRightAngle"))
                        yaw_out = true;
                    else if (!beyond(yaw, u"MaxLeftRightAngle"))
                        yaw_out = false;
                    if (beyond(pitch, u"MaxOuterUpDownAngle"))
                        pitch_out = true;
                    else if (!beyond(pitch, u"MaxUpDownAngle"))
                        pitch_out = false;
                    float &to = w.Of<float>(u"InvadedAngleTargetWeight"), &now = w.Of<float>(u"InvadedAngleWeight"), &left = w.Of<float>(u"InvadedAngleWeightTime2Go");
                    if (bool(yaw_out) != yaw_was || bool(pitch_out) != pitch_was)
                    {
                        to = yaw_out || pitch_out ? 0.0f : 1.0f;
                        left = std::fabs(now - to) * w.Of<float>(u"InvadedAngleInterpolationTime");
                    }
                    if (left > seconds)
                    {
                        const float eased = float(Sin(double(float(double(seconds) * 1.5707963267948966 / double(left)))));
                        left = left - seconds, now = MulAdd(to - now, eased, now);
                    }
                    else
                        now = to;
                    part = now;
                }

                float &yaw_now = w.Of<float>(u"ActualYaw"), &pitch_now = w.Of<float>(u"ActualPitch");
                const float time = w.Of<float>(u"AngleInterpolationSpeed"), step = seconds < time ? Eased(seconds / time, w.Of<uint8_t>(u"BlendType")) : 1.0f;
                yaw_now = MulAdd(yaw - yaw_now, step, yaw_now), pitch_now = MulAdd(pitch - pitch_now, step, pitch_now);
                const auto within = [](float angle, float most) { return angle < -most ? -most : angle < most ? angle : most; };
                const auto more = [](int32_t a, float angle) { return int32_t(uint32_t(a) + uint32_t(WholeNumber(angle * kUnits))); };
                const Rotator now{ more(middle.pitch, within(pitch_now, w.Of<float>(u"MaxUpDownAngle"))), more(middle.yaw, within(yaw_now, w.Of<float>(u"MaxLeftRightAngle"))), middle.roll };
                const auto row = Matrix::FromRotationAndOrigin(BetweenTurns(ahead, now, part), {}).m[0];
                way = { row[0], row[1], row[2] };
            }
            w.Of<Vector>(u"ActualLookDir") = way;
        }

        // 826F1808: a frame with one of its axes along `a` and another along `b`
        Matrix FrameAlong(uint8_t first, const Vector& a, uint8_t second, const Vector& b)
        {
            Matrix r;
            r.m[3][3] = 1.0f;
            const auto row = [&](size_t i, const Vector& v) { r.m[i] = { v.x, v.y, v.z, 0.0f }; };
            const size_t one = first == 1 ? 0 : first == 2 ? 1 : 2;
            // Where the same axis is asked for twice, the original takes the last of the others.
            const size_t two = one == 0 ? (second == 2 ? 1 : 2) : one == 1 ? (second == 1 ? 0 : 2) : (second == 1 ? 0 : 1);
            row(one, a), row(two, b);
            row(3 - one - two, (one + 1) % 3 == two ? Cross(a, b) : Cross(b, a));
            return r;
        }

        // 826F4FA0
        std::optional<BoneAtom> LookThere(const Work& w)
        {
            const BoneAtom was = w.At(w.bone);
            BoneAtom now = was;
            const uint8_t axis = w.Of<uint8_t>(u"LookAtAxis");
            const Vector looks = TurnedBy(was, AxisOf(axis, w.Of<bool>(u"bInvertLookAtAxis")));
            const Vector ahead = w.Of<Vector>(u"BaseLookDir") = Direction(looks, SquareZXY(looks));
            const Vector at = w.Of<Vector>(u"BaseBonePos") = was.place;
            w.Of<float>(u"LastCalcTime") = Field<float>(w.m, World(w.state), u"TimeSeconds");

            const BoneAtom frame = Undone(IntoFrame(w, w.Of<uint8_t>(u"TargetLocationSpace"), w.Of<ScriptName>(u"TargetSpaceBoneName")));
            const Vector target = TurnedBy(frame, w.Of<Vector>(u"TargetLocation"));
            const Vector there = Less(target + frame.place, at);
            Vector way = Direction(there, SquareZYX(there));
            Limit(w, way);
            if (WeightOf(w) < kLeast)
                return std::nullopt;

            if (!w.Of<bool>(u"bDefineUpAxis"))
                now.turn = Turned(TurnBetween(ahead, way), was.turn);
            else
            {
                if (w.Of<bool>(u"bInvertLookAtAxis"))
                    way = Times(way, -1.0f);
                const Matrix back = Field<Matrix>(w.m, w.mesh, u"LocalToWorld").Inverse();
                const auto up_of = [&](size_t i) { return MulAdd((back.m[3][i] + back.m[1][i]) + back.m[0][i], 0.0f, back.m[2][i]); };
                const Vector up{ MulAdd((back.m[0][0] + back.m[3][0]) + back.m[1][0], 0.0f, back.m[2][0]), up_of(1), up_of(2) };
                Vector side = Cross(way, up);
                if (IsSmall(side))
                    side = { 0, 1, 0 };
                else
                    side.Normalize(kTiny);
                Vector above = Cross(side, way);
                if (w.Of<bool>(u"bInvertUpAxis"))
                    above = Times(above, -1.0f);
                if (!(way == above) && MulAdd(above.y, way.y, MulAdd(above.x, way.x, above.z * way.z)) < 0.1f)
                    now = { ToQuaternion(FrameAlong(axis, way, w.Of<uint8_t>(u"UpAxis"), above)), at, 1.0f };
            }

            const bool x = w.Of<bool>(u"bAllowRotationX"), y = w.Of<bool>(u"bAllowRotationY"), z = w.Of<bool>(u"bAllowRotationZ");
            if (!x || !y || !z)
            {
                // Only the turns that are allowed, as another frame sees them
                const Quaternion of = OfLengthOne(IntoFrame(w, w.Of<uint8_t>(u"AllowRotationSpace"), w.Of<ScriptName>(u"AllowRotationOtherBoneName")).turn);
                const Quaternion from = Turned(of, OfLengthOne(was.turn));
                Rotator turn = ToMatrix(Turned(Turned(of, now.turn), { -from.x, -from.y, -from.z, from.w })).ToRotator();
                turn = { y ? turn.pitch : 0, z ? turn.yaw : 0, x ? turn.roll : 0 };
                const Quaternion q = Turned({ -of.x, -of.y, -of.z, of.w }, Turned(ToQuaternion(Matrix::FromRotationAndOrigin(turn, {})), from));
                const float square = MulAdd(q.x, q.x, MulAdd(q.y, q.y, MulAdd(q.w, q.w, q.z * q.z)));
                const float by = square > kTiny ? float(1.0 / std::sqrt(double(square))) : 0.0f;
                now = { square > kTiny ? Quaternion{ q.x * by, q.y * by, q.z * by, q.w * by } : Quaternion{ 0, 0, 0, 1 }, at, 1.0f };
            }
            return now;
        }

        // 82BBA038
        std::optional<BoneAtom> Look(const Work& w)
        {
            const std::optional<BoneAtom> now = LookThere(w);
            Rotator& change = w.Of<Rotator>(u"DeltaRotation");
            change = {};
            if (now)
            {
                const float part = Eased(WeightOf(w), w.Of<uint8_t>(u"BlendType"));
                const Quaternion turn = ToQuaternion(ToMatrix(now->turn, now->place, now->scale) * w.Placed(w.bone).Inverse());
                change = ToMatrix(PartOfTurn({ 0, 0, 0, 1 }, turn, part)).ToRotator();
            }
            return now;
        }

        // ---- Arms that point somewhere, bone by bone (SHGame.SHSkelControlCCDChain) ----

        // Function 352, 82BB7060: where the last bone points as `from` sees it
        Vector PointsTo(const Work& w, int32_t from)
        {
            const Matrix own = BoneInWorld(w.m, w.mesh, w.bone);
            if (w.Of<uint8_t>(u"Mode") == 0)
            {
                const auto v = Matrix::FromRotationAndOrigin(w.Of<Rotator>(u"BoneRelativeRotation"), {}).m[0];
                const auto& b = own.m;
                return { MulAdd(b[3][0], 0.0f, MulAdd(v[0], b[0][0], MulAdd(b[2][0], v[2], b[1][0] * v[1]))), MulAdd(b[3][1], 0.0f, MulAdd(b[1][1], v[1], MulAdd(b[2][1], v[2], b[0][1] * v[0]))),
                         MulAdd(b[3][2], 0.0f, MulAdd(b[1][2], v[1], MulAdd(b[2][2], v[2], b[0][2] * v[0]))) };
            }
            const Vector t = w.Of<Vector>(u"BoneRelativeTranslation"), base = PlaceOf(BoneInWorld(w.m, w.mesh, from));
            const auto one = [&](size_t i) { return MulAdd(own.m[0][i], t.x, MulAdd(own.m[2][i], t.z, own.m[1][i] * t.y)) + own.m[3][i]; };
            return DirectionOrAhead(Less({ one(0), one(1), one(2) }, base));
        }
        // Function 356, 82BB7220: and where it should
        Vector ShouldPointTo(const Work& w, int32_t from, const Vector& target)
        {
            if (w.Of<uint8_t>(u"Mode") != 0)
                return DirectionOrAhead(Less(target, PlaceOf(BoneInWorld(w.m, w.mesh, from))));
            const Matrix own = BoneInWorld(w.m, w.mesh, w.bone);
            const Vector t = w.Of<Vector>(u"BoneRelativeTranslation");
            const auto& b = own.m;
            const Vector at{ MulAdd(b[0][0], t.x, MulAdd(b[1][0], t.y, b[2][0] * t.z)) + b[3][0], MulAdd(b[2][1], t.z, MulAdd(b[1][1], t.y, b[0][1] * t.x)) + b[3][1],
                             MulAdd(b[2][2], t.z, MulAdd(b[1][2], t.y, b[0][2] * t.x)) + b[3][2] };
            return DirectionOrAhead(Less(target, at));
        }

        // 82BB86C0
        Vector TargetOf(const Work& w)
        {
            const Vector given = w.Of<Vector>(u"TargetLocation");
            const ScriptName bone = w.Of<ScriptName>(u"StoredBoneName"), named = w.Of<ScriptName>(u"StoredBoneStageName");
            if (!w.Of<bool>(u"bUseStageStoredBone") || !Named(bone) || !Named(named) || w.Of<uint8_t>(u"Mode") == 0)
                return given;
            ScriptObject* const mesh = As(w.m, w.Of<ScriptObject*>(u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent");
            ScriptObject* const stage = mesh ? StageNamed(w.m, *mesh, named) : nullptr;
            const std::optional<BoneAtom> kept = stage ? StoredBone(w.m, *stage, bone) : std::nullopt;
            return kept ? Through(kept->place, Field<Matrix>(w.m, *mesh, u"LocalToWorld")) : given;
        }

        // 82BB69B8: a direction no farther to the side and up than that
        void Within(Vector& way, const Matrix& frame, float side, float up)
        {
            const auto& f = frame.m;
            const float ahead = MulAdd(f[0][0], way.x, MulAdd(way.z, f[0][2], way.y * f[0][1])), right = MulAdd(f[1][0], way.x, MulAdd(way.y, f[1][1], way.z * f[1][2]));
            const float above = MulAdd(way.x, f[2][0], MulAdd(f[2][1], way.y, f[2][2] * way.z));
            const auto within = [](float angle, float degrees) {
                const float most = float(double(degrees) * kRadians);
                return angle < -most ? -most : angle < most ? angle : most;
            };
            const float yaw = within(float(Atan2(double(right), double(ahead))), side);
            const float pitch = within(float(Atan2(double(above), double(std::sqrt(MulAdd(ahead, ahead, right * right))))), up);
            const float flat = float(Cos(double(pitch))), z = float(Sin(double(pitch))), y = float(Sin(double(yaw))) * flat, x = float(Cos(double(yaw))) * flat; // 82BC39B8
            way = { MulAdd(f[3][0], 0.0f, MulAdd(z, f[2][0], MulAdd(f[0][0], x, f[1][0] * y))), MulAdd(f[3][1], 0.0f, MulAdd(x, f[0][1], MulAdd(f[2][1], z, f[1][1] * y))),
                    MulAdd(f[3][2], 0.0f, MulAdd(f[1][2], y, MulAdd(f[2][2], z, f[0][2] * x))) };
        }

        // 82BB7360: turns a bone, and all that it carries with it. False if there is hardly anything to turn
        bool TurnBone(const Work& w, int32_t bone, const Vector& from, const Vector& to, float weight)
        {
            if (double(SquareXYZ(from)) < kNothing || double(SquareXYZ(to)) < kNothing)
                return false;
            Vector axis;
            const float angle = AngleBetween(from, to, axis) * weight;
            if (angle < 0x1.1df46ap-6f) // a degree
                return false;
            const Matrix at = TurnedInPlace(BoneInWorld(w.m, w.mesh, bone), ToMatrix(TurnAbout(axis, angle))) * Field<Matrix>(w.m, w.mesh, u"LocalToWorld").Inverse();
            w.At(bone) = AtomOf(at, true);
            const Matrix own = at * w.Placed(w.Parent(bone)).Inverse();
            w.local[bone] = { ToQuaternion(own, true), PlaceOf(own), 1.0f };
            const auto count = int32_t(w.skeleton.bones.size());
            for (int32_t i = bone + 1; i < count; i++)
            {
                int32_t k = i;
                while (k && k != bone)
                    k = w.Parent(k);
                if (k == bone)
                    w.space[i] = AtomOf(ToMatrix(w.local[i].turn, w.local[i].place, w.local[i].scale) * w.Placed(w.Parent(i)));
            }
            return true;
        }

        // 82BB6B68
        void Point(const Work& w)
        {
            if (ScriptObject* const mesh = As(w.m, &w.mesh, u"OurGameAnim.AnimSkelMeshComponent"))
                PutInPlace(w.m, w.state, *mesh); // function 684
            const ScriptArray& chain = w.Of<ScriptArray>(u"Bones");
            const auto link = [&](int32_t i) { return InList(w.m, w.control, u"Bones", chain, i); };
            if (bool& ready = w.Of<bool>(u"bInitialized"); !ready)
            {
                for (int32_t i = 0; i < chain.count; i++)
                    link(i).Get<int32_t>(u"BoneIdx") = BoneNamed(w.state, Field<ScriptObject*>(w.m, w.mesh, u"SkeletalMesh"), link(i).Get<ScriptName>(u"BoneName"));
                ready = true;
            }
            const bool limited = w.Of<uint8_t>(u"Mode") == 0 && w.Of<bool>(u"bEnableLimits");
            Matrix frame;
            if (limited && !LookAlong(frame, PointsTo(w, w.bone), {}))
                frame = Field<Matrix>(w.m, w.mesh, u"LocalToWorld");
            const float weight = WeightOf(w);
            if (w.Of<bool>(u"bUseAimDirection") && w.state.playing)
                if (ScriptObject* const person = As(w.m, Field<ScriptObject*>(w.m, w.mesh, u"Owner"), u"SHGame.SHPawn"))
                {
                    const Vector aims = Field<Vector>(w.m, *person, u"AimDirection");
                    w.Of<Vector>(u"TargetLocation") = Times(IsSmall(aims) ? Vector{ 1, 0, 0 } : aims, 1000.0f) + PlaceOf(BoneInWorld(w.m, w.mesh, w.bone));
                }
            const Vector target = TargetOf(w);
            const auto turn = [&](int32_t bone, Vector& before, float share) {
                const Vector from = PointsTo(w, bone);
                Vector to = ShouldPointTo(w, bone, target);
                if (const float time = w.Of<float>(u"InterpolationTime"); time > 0.0f)
                {
                    if (before.x != 0.0f || before.y != 0.0f || before.z != 0.0f)
                    {
                        const float seconds = w.Of<float>(u"DeltaTime");
                        to = AlongArc(before, to, seconds < time ? seconds / time : 1.0f);
                    }
                    before = to;
                }
                if (limited)
                    Within(to, frame, w.Of<float>(u"MaxHorizontalAngle"), w.Of<float>(u"MaxVerticalAngle"));
                return TurnBone(w, bone, from, to, share * weight);
            };
            for (int32_t times = w.Of<int32_t>(u"NumberOfIterations"); times > 0; times--)
            {
                bool any = false;
                for (int32_t i = 0; i < chain.count; i++)
                    if (const int32_t bone = link(i).Get<int32_t>(u"BoneIdx"); bone != -1)
                        any |= turn(bone, link(i).Get<Vector>(u"PrevToDir"), link(i).Get<float>(u"BoneWeight"));
                any |= turn(w.bone, w.Of<Vector>(u"PrevToDir"), w.Of<float>(u"BoneWeight"));
                if (!any)
                    break;
            }
        }

        // ---- Hands that reach for something (OurGameAnim.SkelControlTwoBoneIK) ----

        // 82AAE000: which bones the arm has; false if one is missing or the first of all
        bool FindArm(const Work& w)
        {
            bool all = true;
            for (const auto& [name, bone] : { std::pair{ u"GrandParentBoneName", u"GrandParentBoneIdx" }, { u"ParentBoneName", u"ParentBoneIdx" }, { u"TargetBoneName", u"TargetBoneIdx" } })
                all &= (w.Of<int32_t>(bone) = BoneNamed(w.state, Field<ScriptObject*>(w.m, w.mesh, u"SkeletalMesh"), w.Of<ScriptName>(name))) > 0;
            return all;
        }

        // Nearer to its person if something is in the way of the hand
        void KeepFromWalls(const Work& w, Matrix& target)
        {
            ScriptObject* const person = As(w.m, Field<ScriptObject*>(w.m, w.mesh, u"Owner"), u"Engine.Pawn");
            if (!person)
                return;
            const Matrix& to_world = Field<Matrix>(w.m, w.mesh, u"LocalToWorld");
            const auto world = [&](size_t i) { return MulAdd(target.m[3][0], to_world.m[0][i], MulAdd(to_world.m[2][i], target.m[3][2], to_world.m[1][i] * target.m[3][1])) + to_world.m[3][i]; };
            const Vector there{ world(0), world(1), world(2) }, own = Field<Vector>(w.m, *person, u"Location"), from{ own.x, own.y, there.z };
            const float radius = w.Of<float>(u"CollisionRadius");
            const std::optional<LineHit> hit = FirstInWay(w.m, w.state, *person, from, there, { radius, radius, radius }, 8351);
            float part = hit ? hit->time : 1.0f;
            float& before = w.Of<float>(u"CollisionTime");
            if (part > before)
            {
                const float seconds = Field<float>(w.m, World(w.state), u"DeltaSeconds"), time = w.Of<float>(u"CollisionInterpTime");
                part = MulAdd(part - before, seconds < time ? seconds / time : 1.0f, before);
            }
            before = part;
            const Vector way = Less(there, from), at{ way.x * part + from.x, way.y * part + from.y, way.z * part + from.z };
            const Matrix back = to_world.Inverse();
            const auto mine = [&](size_t i) { return MulAdd(back.m[1][i], at.y, MulAdd(back.m[0][i], at.x, back.m[2][i] * at.z)) + back.m[3][i]; };
            Put(target, { mine(0), mine(1), mine(2) });
        }

        // Where the elbow goes for the hand to be at `target`, given where all three are
        Vector ElbowFor(const Vector& shoulder, const Vector& elbow, const Vector& hand, float upper, float lower, const Vector& way, float reach)
        {
            if (reach > lower + upper || reach + upper < lower || reach + lower < upper)
                return Times(way, upper) + shoulder; // straight
            const float squared = upper * upper;
            const float along = MulAdd(reach, 0.5f, LessMul(lower, lower, squared) / (reach * 2.0f)), left = LessMul(along, along, squared);
            if (!(left > 0.0f))
                return elbow;
            const float aside = std::sqrt(left);
            const Vector to_hand = Less(hand, shoulder), was = Direction(to_hand, SquareXZY(to_hand)), arm = Less(elbow, shoulder);
            const Matrix before = Matrix::FromRotationAndOrigin(ToRotator(was), {}), now = before * TurnTo(was, way);
            const auto &b = before.m, &n = now.m;
            // How the elbow stands off the line to the hand, which stays as it is
            float y = MulAdd(arm.y, b[1][1], MulAdd(arm.x, b[1][0], arm.z * b[1][2])), z = MulAdd(arm.y, b[2][1], MulAdd(arm.x, b[2][0], arm.z * b[2][2]));
            float length = std::sqrt(MulAdd(z, z, y * y));
            if (double(length) < kNothing)
            {
                y = MulAdd(n[1][1], arm.y, MulAdd(arm.x, n[1][0], n[1][2] * arm.z)), z = MulAdd(n[2][1], arm.y, MulAdd(arm.x, n[2][0], n[2][2] * arm.z));
                length = std::sqrt(MulAdd(z, z, y * y));
                if (double(length) < kNothing)
                    y = 1.0f, z = 0.0f;
            }
            const float by = aside / length;
            z = by * z, y = by * y;
            const Vector at{ MulAdd(n[0][0], along, MulAdd(n[2][0], z, n[1][0] * y)), MulAdd(n[1][1], y, MulAdd(n[0][1], along, n[2][1] * z)), MulAdd(n[1][2], y, MulAdd(n[0][2], along, n[2][2] * z)) };
            const auto still = [&](float v, size_t i) { return MulAdd(n[3][i], 0.0f, v); };
            return Vector{ still(at.x, 0), still(at.y, 1), still(at.z, 2) } + shoulder;
        }

        // 82AAE130
        BoneAtom Reach(const Work& w)
        {
            const BoneAtom was = w.At(w.bone);
            const float weight = WeightOf(w);
            if (weight < kLeast)
                return was;
            const int32_t first = w.Of<int32_t>(u"GrandParentBoneIdx"), second = w.Of<int32_t>(u"ParentBoneIdx");
            Matrix shoulder = w.Placed(first), elbow = w.Placed(second), hand = w.Placed(w.bone);
            const Matrix on_elbow = hand * elbow.Inverse();
            const auto moved = [](const Matrix& a, const Vector& by) {
                const auto one = [&](size_t i) { return MulAdd(by.y, a.m[1][i], MulAdd(by.x, a.m[0][i], a.m[2][i] * by.z)) + a.m[3][i]; };
                return Vector{ one(0), one(1), one(2) };
            };
            const Vector palm = moved(hand, w.Of<Vector>(u"BoneOffset"));
            Matrix target = hand;
            Put(target, palm);
            if (!w.Of<bool>(u"bUseStageStoredBone"))
            {
                target = BoneInAnimation(w.m, w.state, w.mesh, w.Of<int32_t>(u"TargetBoneIdx"));
                Put(target, moved(target, w.Of<Vector>(u"TargetOffset")));
            }
            else if (ScriptObject* const mesh = As(w.m, &w.mesh, u"OurGameAnim.AnimSkelMeshComponent"))
                if (ScriptObject* const stage = StageNamed(w.m, *mesh, w.Of<ScriptName>(u"StoredBoneStageName")))
                    if (const std::optional<BoneAtom> kept = StoredBone(w.m, *stage, w.Of<ScriptName>(u"TargetBoneName")))
                        target = ToMatrix(kept->turn, kept->place, kept->scale);
            if (w.Of<bool>(u"bCheckCollision"))
                KeepFromWalls(w, target);
            if (weight < 1.0f)
                target = ToMatrix(PartOfTurn(ToQuaternion(hand), ToQuaternion(target), weight), palm + Times(Less(PlaceOf(target), palm), weight));

            const bool turns = w.Of<bool>(u"bUseTargetRotation");
            const auto turned_as = [&](Matrix a) {
                for (size_t i = 0; i < 3; i++)
                    for (size_t k = 0; k < 3; k++)
                        a.m[i][k] = target.m[i][k];
                return a;
            };
            const Vector there = PlaceOf(target);
            if (IsSmall(Less(there, palm)))
                return turns ? AtomOf(turned_as(hand)) : was;

            const Vector a = PlaceOf(shoulder), b = PlaceOf(elbow), upper = Less(b, a), lower = Less(palm, b), way = Less(there, a);
            const float upper_length = std::sqrt(SquareZYX(upper));
            if (double(upper_length) < kNothing)
                return was;
            const float lower_length = std::sqrt(SquareXZY(lower));
            if (double(lower_length) < kNothing)
                return was;
            const float reach = std::sqrt(SquareXZY(way));
            if (double(reach) < kNothing)
                return was;
            const Vector bend = ElbowFor(a, b, palm, upper_length, lower_length, Times(way, 1.0f / reach), reach);
            const Vector new_upper = Less(bend, a), new_lower = Less(there, bend);
            shoulder = TurnedInPlace(shoulder, TurnTo(Times(upper, 1.0f / upper_length), Direction(new_upper, SquareXZY(new_upper))));
            elbow = TurnedInPlace(elbow, TurnTo(Times(lower, 1.0f / lower_length), Direction(new_lower, SquareXZY(new_lower))));
            Put(elbow, bend);
            hand = on_elbow * elbow;
            if (turns)
                hand = turned_as(hand);
            for (int32_t i = first; i <= w.bone; i++)
            {
                BoneAtom &space = w.At(i), &by = w.At(w.Parent(i));
                if (i != first && i != second && i != w.bone)
                {
                    space = Carried(by, w.local[i]);
                    continue;
                }
                space = AtomOf(i == first ? shoulder : i == second ? elbow : hand);
                w.local[i] = Carried(Undone(by, true), space);
            }
            return AtomOf(hand);
        }

        BoneAtom* Atoms(ScriptMachine& m, ScriptObject& mesh, const char16_t* name, size_t count)
        {
            const ScriptArray& a = Field<ScriptArray>(m, mesh, name);
            if (size_t(a.count) < count)
                throw ScriptError("a mesh without places for all of its bones");
            return reinterpret_cast<BoneAtom*>(a.data);
        }
    }

    void MoveBoneByControls(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& tree, uint8_t bone, bool seen, bool after)
    {
        const ScriptArray& places = Field<ScriptArray>(m, c, after ? u"PostPhysSkelControlIndex" : u"SkelControlIndex");
        if (places.count <= 0)
            return;
        if (bone >= places.count)
            throw ScriptError("a bone without a place in the list of controls");
        const uint8_t place = reinterpret_cast<const uint8_t*>(places.data)[bone];
        if (place == 255)
            return;
        const ScriptArray& lists = Field<ScriptArray>(m, tree, u"SkelControlLists");
        if (place >= lists.count)
            throw ScriptError("a bone with controls that its tree does not have");
        const bool has_bodies = Field<ScriptObject*>(m, c, u"PhysicsAssetInstance");
        const Skeleton& skeleton = SkeletonOf(state, Field<ScriptObject*>(m, c, u"SkeletalMesh"));
        for (ScriptObject* one = InList(m, tree, u"SkelControlLists", lists, place).Get<ScriptObject*>(u"ControlHead"); one; one = Field<ScriptObject*>(m, *one, u"NextControl"))
        {
            const Work w{ m, state, *m.Use(one), c, skeleton, Atoms(m, c, u"LocalAtoms", skeleton.bones.size()), Atoms(m, c, u"SpaceBases", skeleton.bones.size()), bone };
            float strength = w.Of<float>(u"ControlStrength");
            if (w.Of<bool>(u"bControlledByAnimMetada"))
                strength = w.Of<float>(u"AnimMetadataWeight") * strength;
            const bool waits = w.Of<bool>(u"bPostPhysicsController");
            if (!(after ? waits : !has_bodies || !waits) || (!seen && w.Of<bool>(u"bIgnoreWhenNotRendered")) || Field<int32_t>(m, c, u"PredictedLODLevel") >= w.Of<int32_t>(u"IgnoreAtOrAboveLOD") || !(strength > kLeast))
                continue;

            // Functions 308 and 312: which bones it moves, which is one at most for the kinds that the game has, and where to
            std::optional<BoneAtom> to;
            const bool looks = As(m, one, u"SHGame.SHSkelControlLookAt"), points = As(m, one, u"SHGame.SHSkelControlCCDChain");
            if (looks)
            {
                if (w.Of<bool>(u"bAllowRotationX") || w.Of<bool>(u"bAllowRotationY") || w.Of<bool>(u"bAllowRotationZ"))
                    to = Look(w);
            }
            else if (points)
                Point(w); // itself, and there is nothing left to do
            else if (!As(m, one, u"OurGameAnim.SkelControlTwoBoneIK"))
                throw NotWritten("a control of another kind that moves a bone");
            else if (FindArm(w))
                to = Reach(w);
            const float part = Eased(WeightOf(w), w.Of<uint8_t>(u"BlendType"));
            if (!to || !(part > kLeast))
                continue;

            BoneAtom &local = w.local[bone], &space = w.space[bone];
            const BoneAtom own = Carried(bone ? Undone(w.At(w.Parent(bone))) : BoneAtom{ { 0, 0, 0, 1 }, {}, 1.0f }, *to);
            if (part >= 0x1.fffebp-1f)
                local = own;
            else
            {
                const auto mixed = [&](float a, float b) { return part * (b - a) + a; };
                local.place = { mixed(local.place.x, own.place.x), mixed(local.place.y, own.place.y), mixed(local.place.z, own.place.z) };
                local.scale = mixed(local.scale, own.scale);
                const Quaternion &a = local.turn, &b = own.turn;
                const bool same = (a.x * b.x + a.y * b.y) + (a.z * b.z + a.w * b.w) >= 0.0f;
                const float rest = 1.0f - part;
                const auto turn = [&](float from, float with) { return (same ? from : 0.0f - from) * rest + with * part; };
                local.turn = OfLengthOne({ turn(a.x, b.x), turn(a.y, b.y), turn(a.z, b.z), turn(a.w, b.w) });
            }
            space = bone ? Carried(w.At(w.Parent(bone)), local) : local;

            // Function 320: its size
            const ScriptArray& visible = Field<ScriptArray>(m, c, u"BoneVisibility");
            if (bone >= visible.count)
                throw ScriptError("a mesh that does not know which of its bones are seen");
            const bool shown = reinterpret_cast<const uint8_t*>(visible.data)[bone];
            if (const float size = shown ? MulAdd(w.Of<float>(u"BoneScale") - 1.0f, part, 1.0f) : 0.0f; size != 1.0f)
                local.scale = local.scale * size, space.scale = space.scale * size;
            if (!shown)
                local.scale = space.scale = 0.0f;
        }
    }
}
