#include "aims.h"

#include "animation_stages.h"
#include "components.h"
#include "fields.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"

#include <cmath>

namespace Native
{
    namespace
    {
        constexpr float kSome = 0x1.4f8b58p-17f; // 0.00001: a weight below it does not count
        constexpr double kNothing = 0x1.5798ee2308c3ap-27, kRadians = 0x1.1df46a2529d39p-6;

        bool Is(ScriptMachine& m, ScriptObject* o, const KnownWord& cls) { return o && m.Program().IsA(m.Use(o)->type->id, m.Program().Find(cls)); }

        // The person whose mesh the node moves, if the game is running. 82ADA748
        ScriptObject* PersonOf(ScriptMachine& m, const EngineState& state, ScriptObject& node)
        {
            ScriptObject* c = Field<ScriptObject*>(m, node, u"SkelComponent");
            ScriptObject* owner = c ? Field<ScriptObject*>(m, *c, u"Owner") : nullptr;
            return state.playing && Is(m, owner, u"SHGame.SHPawn") ? owner : nullptr;
        }

        // 82BF3260 and 82BF4388: from the world to what the node measures from, a bone or the whole mesh.
        Matrix Frame(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Quaternion* turned, bool& bone)
        {
            ScriptObject& c = *Field<ScriptObject*>(m, node, u"SkelComponent");
            if (Is(m, &c, u"OurGameAnim.AnimSkelMeshComponent"))
                PutInPlace(m, state, c);
            Matrix frame = Field<Matrix>(m, c, u"LocalToWorld");
            if (Field<float>(m, node, u"NodeTotalWeight") > kSome && turned)
                frame = frame * ToMatrix(*turned);
            const ScriptName name = Field<ScriptName>(m, node, u"ReferenceBoneName");
            ScriptObject* mesh = Field<ScriptObject*>(m, c, u"SkeletalMesh");
            const int32_t index = (name.index || name.number) && mesh ? BoneNamed(state, mesh, name) : -1;
            bone = index != -1;
            if (bone)
            {
                const ScriptArray& bones = Field<ScriptArray>(m, c, u"SpaceBases");
                if (index >= bones.count)
                    throw ScriptError("a bone without a pose");
                frame = ToMatrix(reinterpret_cast<const BoneAtom*>(bones.data)[index].turn) * frame;
            }
            return frame;
        }

        const Vector& Wanted(ScriptMachine& m, ScriptObject& node, ScriptObject& person)
        {
            return Field<Vector>(m, person, Field<uint8_t>(m, node, u"LookType") == 1 ? u"AimDirection" : u"LookDirection");
        }

        // What it holds is told when the aim goes to the other side by the long way, and when it has arrived.
        void TellWeapon(ScriptMachine& m, ScriptObject& node, ScriptObject& person)
        {
            if (!(Field<float>(m, node, u"NodeTotalWeight") > kSome))
                return;
            if (ScriptObject* inventory = Field<ScriptObject*>(m, person, u"m_InventoryController"))
            {
                const ScriptArray& points = Field<ScriptArray>(m, *inventory, u"m_AttachPoints");
                if (points.count > 0 && InList(m, *inventory, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item"))
                    throw NotWritten("a weapon whose aim changes sides");
            }
            ScriptObject& c = *Field<ScriptObject*>(m, node, u"SkelComponent");
            if (Is(m, &c, u"SHGame.SHAnimSkelMeshComponent") && Field<bool>(m, c, u"bIsAiming") && Field<uint8_t>(m, c, u"AimingItemType") == 3 && Is(m, Field<ScriptObject*>(m, c, u"Animations"), u"Engine.AnimTree")) // 82BB3118, 82BB3238
                throw NotWritten("the hand at a weapon whose aim changes sides");
        }

        // An angle that jumps by more than it may stays as it was.
        void HoldBack(float& angle, float& before, float most)
        {
            if (double(most) > kNothing && std::fabs(angle - before) > most)
                angle = before;
        }
        bool OtherSide(float a, float b, float most) { return std::signbit(a) != std::signbit(b) && std::fabs(a - b) > most; }

        // Whether the aim takes the long way around: from one step to the next, with what it holds told about changes.
        void Flip(ScriptMachine& m, ScriptObject& node, ScriptObject& person, bool arrived, bool starts)
        {
            bool& flips = Field<bool>(m, node, u"bAimFlipInProgress");
            if (flips ? !arrived : !starts)
                return;
            flips = !flips;
            TellWeapon(m, node, person);
        }

    }

    namespace
    {
        // Function 532 of a branch, 82A9F480: the SHGame.AnimNodeLook that counts most in it now
        ScriptObject* LookIn(ScriptMachine& m, const EngineState& state, ScriptObject& branch)
        {
            const auto child = [&](ScriptObject& node, int32_t i) -> ScriptObject* {
                const ScriptArray& all = Field<ScriptArray>(m, node, u"Children");
                return i >= 0 && i < all.count ? m.Use(InList(m, node, u"Children", all, i).Get<ScriptObject*>(u"Anim")) : nullptr;
            };
            ScriptObject* node = child(branch, 0);
            while (node && !Is(m, node, u"SHGame.AnimNodeLook"))
            {
                if (!Is(m, node, u"Engine.AnimNodeBlendBase"))
                    return nullptr;
                int32_t now = -1;
                if (Is(m, node, u"Engine.AnimNodeAdditiveBlending"))
                    now = 0;
                else if (Is(m, node, u"Engine.AnimNodeBlendList"))
                    now = Field<int32_t>(m, *node, u"ActiveChildIndex");
                else // the heaviest, also for function 464 of an AnimNodeBlendBy, 82A8B2A8
                {
                    const ScriptArray& all = Field<ScriptArray>(m, *node, u"Children");
                    if (state.playing && Is(m, node, u"SHGame.AnimNodeBlendByLocomotionStyle")) // 82BF0828: the one for the way of walking, if there is one
                        if (ScriptObject* const mesh = Field<ScriptObject*>(m, *node, u"SkelComponent"); Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent"))
                            if (ScriptObject* const style = StyleOf(m, *mesh); Is(m, style, u"SHGame.LocomotionStyle"))
                                for (int32_t i = 0; now == -1 && i < all.count; i++)
                                    if (InList(m, *node, u"Children", all, i).Get<ScriptName>(u"Name") == Field<ScriptName>(m, *style, u"StyleName"))
                                        now = i;
                    const auto weight = [&](int32_t i) { return InList(m, *node, u"Children", all, i).Get<float>(u"Weight"); };
                    if (now == -1)
                        for (int32_t i = 0; i < all.count; i++)
                            if (now == -1 || weight(now) < weight(i))
                                now = i;
                }
                node = child(*node, now);
            }
            return node;
        }

        // Function 444 of an AnimNodeLook, 82BF3898: where it turns what it moves
        Vector Shown(ScriptMachine& m, const EngineState& state, ScriptObject& node)
        {
            const auto value = [&](const char16_t* name) { return double(Field<float>(m, node, name)); };
            const auto angle = [&](const char16_t* most, const char16_t* part) { return double(float(value(most) * kRadians * value(part) * value(u"NodeTotalWeight"))); };
            const double yaw = angle(u"LeftRightLookAngle", u"U"), pitch = angle(u"UpDownLookAngle", u"V");
            const auto flat = float(std::cos(pitch));
            const Vector v{ float(std::cos(yaw)) * flat, float(std::sin(yaw)) * flat, float(std::sin(pitch)) }; // 82BC39B8
            ScriptObject& mesh = *m.Use(Field<ScriptObject*>(m, node, u"SkelComponent"));
            const ScriptName name = Field<ScriptName>(m, node, u"ReferenceBoneName");
            ScriptObject* const bones = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
            const int32_t bone = (name.index || name.number) && bones ? BoneNamed(state, bones, name) : -1;
            const auto a = (bone == -1 ? Field<Matrix>(m, mesh, u"LocalToWorld") : BoneInWorld(m, mesh, bone)).m;
            const auto one = [&](size_t i) { return MulAdd(a[3][i], 0.0f, MulAdd(a[1][i], v.y, MulAdd(a[0][i], v.x, a[2][i] * v.z))); };
            return { one(0), one(1), one(2) };
        }
    }

    Vector HandsAhead(ScriptMachine& m, const EngineState& state, ScriptObject& mesh)
    {
        const ScriptName aim = m.NameFrom(u"Aim");
        ScriptObject* const first = FirstStage(m, mesh); // whose own branches do not count
        for (ScriptObject* stage = first ? StageBelow(m, *first) : nullptr; stage; stage = StageBelow(m, *stage))
            if (ScriptObject* const branch = BranchNamed(m, *stage, aim))
                if (ScriptObject* const looks = LookIn(m, state, *branch))
                    return Shown(m, state, *looks);
        const Matrix& place = Field<Matrix>(m, mesh, u"LocalToWorld");
        return { place.m[0][0], place.m[0][1], place.m[0][2] };
    }

    Rotator ToRotator(const Vector& v)
    {
        const auto angle = [](float radians) { return int32_t(Floor(double(float(double(radians * 65535.0f) * 0x1.45f306dc9c883p-3) + 0.5f))); };
        const int32_t yaw = angle(float(Atan2(v.y, v.x)));
        return { angle(float(Atan2(v.z, std::sqrt(MulAdd(v.y, v.y, v.x * v.x))))), yaw, 0 };
    }

    Aim LookedAt(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Quaternion* turned) // 82BF3260, 82BC3A40
    {
        ScriptObject* const person = PersonOf(m, state, node);
        if (!person)
            return {};
        bool bone = false;
        const auto a = Frame(m, state, node, turned, bone).m;
        const Vector& d = Wanted(m, node, *person);
        const auto one = [&](size_t i) { return MulAdd(d.z, a[i][2], MulAdd(d.x, a[i][0], d.y * a[i][1])); };
        Vector seen{ one(0), one(1), one(2) };
        if (bone) // in another order
            seen = { MulAdd(d.x, a[0][0], MulAdd(d.y, a[0][1], d.z * a[0][2])), MulAdd(d.x, a[1][0], MulAdd(d.y, a[1][1], d.z * a[1][2])), seen.z };
        constexpr float kSmall = 0x1.a36e2ep-14f;
        if (std::fabs(seen.x) < kSmall && std::fabs(seen.y) < kSmall && std::fabs(seen.z) < kSmall)
            seen = { 1, 0, 0 };
        return { float(Atan2(seen.y, seen.x)), float(Atan2(seen.z, std::sqrt(MulAdd(seen.y, seen.y, seen.x * seen.x)))) };
    }
    Aim AimedAt(ScriptMachine& m, const EngineState& state, ScriptObject& node, const Quaternion* turned) // 82BF4388
    {
        ScriptObject* const person = PersonOf(m, state, node);
        if (!person)
            return {};
        bool bone = false;
        const auto a = Frame(m, state, node, turned, bone).m;
        const Vector& d = Wanted(m, node, *person);
        const auto one = [&](size_t i) { return MulAdd(d.z, a[i][2], MulAdd(d.x, a[i][0], d.y * a[i][1])); };
        const Rotator angles = ToRotator({ one(0), one(1), one(2) });
        return { float(angles.yaw) * 0x1.68p-8f, -(float(angles.pitch) * 0x1.68p-8f) };
    }

    void FollowLook(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds, const Quaternion* turned) // 82BF3A00
    {
        float &u = Field<float>(m, node, u"U"), &v = Field<float>(m, node, u"V"), &to_u = Field<float>(m, node, u"TargetU"), &to_v = Field<float>(m, node, u"TargetV");
        if (state.playing)
        {
            ScriptObject* const person = PersonOf(m, state, node);
            auto [side, up] = LookedAt(m, state, node, turned);
            const auto radians = [&](const char16_t* degrees) { return float(std::fabs(double(Field<float>(m, node, degrees)) * kRadians)); };
            float &side_before = Field<float>(m, node, u"PreviousLongitude"), &up_before = Field<float>(m, node, u"PreviousAltitude");
            HoldBack(side, side_before, radians(u"MaxAllowedHorizontalAngleChange")), HoldBack(up, up_before, radians(u"MaxAllowedVerticalAngleChange"));
            side_before = side, up_before = up;
            const float most_side = radians(u"LeftRightLookAngle"), most_up = radians(u"UpDownLookAngle");
            const bool gives_up = Field<bool>(m, node, u"bSetToZeroIfLimitExceeded");
            const auto limit = [&](float& angle, float most) {
                if (gives_up)
                    angle = angle > most || angle < -most ? 0.0f : angle;
                else if (angle > 0.0f)
                    angle = angle - most >= 0.0f ? most : angle;
                else
                    angle = angle - -most >= 0.0f ? angle : -most;
            };
            limit(side, most_side), limit(up, most_up);
            to_u = side / most_side, to_v = up / most_up;
            const bool near = std::fabs(to_u - u) < 0x1.99999ap-3f && std::fabs(to_v - v) < 0x1.99999ap-3f, far = OtherSide(to_u, u, 1.0f) || OtherSide(to_v, v, 1.0f);
            if (person)
                Flip(m, node, *person, near, far);
            else if (Field<bool>(m, node, u"bAimFlipInProgress") ? near : far)
                throw NotWritten("an aim that belongs to no person");
        }
        const float time = Field<float>(m, node, u"InterpolationSpeed") * 0.5f;
        if (Field<float>(m, node, u"NodeTotalWeight") > kSome && seconds < time)
        {
            const float part = seconds / time;
            u = MulAdd(to_u - u, part, u), v = MulAdd(to_v - v, part, v);
        }
        else
            u = to_u, v = to_v;
    }

    Aim FollowAim(ScriptMachine& m, const EngineState& state, ScriptObject& node, float seconds, const Quaternion* turned)
    {
        const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, node, name); };
        const float least_yaw = number(u"YawMin"), most_yaw = number(u"YawMax"), least_pitch = number(u"PitchMin"), most_pitch = number(u"PitchMax");
        Aim shown; // 82A96CC0
        if (Field<bool>(m, node, u"bValid"))
            shown = { MulAdd(most_yaw - least_yaw, (number(u"ValueU") + 1.0f) * 0.5f, least_yaw), MulAdd(most_pitch - least_pitch, (number(u"ValueV") + 1.0f) * 0.5f, least_pitch) };
        if (!Is(m, &node, u"SHGame.AnimNodeLookMulti"))
            return shown;

        // 82BF3F40
        float &yaw = number(u"TargetYaw"), &pitch = number(u"TargetPitch"), &is_yaw = number(u"ActualYaw"), &is_pitch = number(u"ActualPitch");
        if (ScriptObject* person = PersonOf(m, state, node))
        {
            const Aim aimed = AimedAt(m, state, node, turned);
            yaw = aimed.yaw, pitch = aimed.pitch;
            float &yaw_before = number(u"PreviousYaw"), &pitch_before = number(u"PreviousPitch");
            HoldBack(yaw, yaw_before, number(u"MaxAllowedYawChange")), HoldBack(pitch, pitch_before, number(u"MaxAllowedPitchChange"));
            yaw_before = yaw, pitch_before = pitch;
            const bool gives_up = Field<bool>(m, node, u"bSetToZeroIfLimitExceeded");
            const auto limit = [&](float& angle, float least, float most) {
                const bool below = angle < least, above = gives_up ? angle > most : !(angle < most);
                if (below || above)
                    angle = gives_up ? 0.0f : below ? least : most;
            };
            limit(yaw, least_yaw, most_yaw), limit(pitch, least_pitch, most_pitch);
            Flip(m, node, *person, std::fabs(yaw - is_yaw) < 36.0f && std::fabs(pitch - is_pitch) < 18.0f, OtherSide(yaw, is_yaw, 180.0f) || OtherSide(pitch, is_pitch, 90.0f));
        }
        else
            yaw = shown.yaw, pitch = shown.pitch;
        const float time = number(u"InterpolationTime"), part = seconds < time ? seconds / time : 1.0f;
        const Aim before{ is_yaw, is_pitch };
        is_yaw = MulAdd(yaw - is_yaw, part, is_yaw), is_pitch = MulAdd(pitch - is_pitch, part, is_pitch);
        bool& cached = Field<bool>(m, node, u"bCached");
        constexpr double kStill = 0x1.a36e2eb1c432dp-14;
        cached = Field<bool>(m, node, u"bEnableCaching") && cached && std::fabs(is_yaw - before.yaw) < kStill && std::fabs(is_pitch - before.pitch) < kStill;
        return { is_yaw, is_pitch };
    }
}
