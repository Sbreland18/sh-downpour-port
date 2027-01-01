#include "root_motion.h"

#include "curves.h"
#include "scalar_math.h"
#include "world_checks.h"

#include <cmath>
#include <cstring>

namespace Native
{
    namespace
    {
        enum Mode : uint8_t // what is done with the way of the root bone (RootMotionMode)
        {
            kMovesActor = 0,
            kIgnored = 2,
            kMovesOnBase = 4, // away from its base and onto it again; the others are for the pawn's own movement
        };
        constexpr uint8_t kTurnsActor = 1; // of RootMotionRotationMode
        constexpr double kLittle = 1e-8;

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        bool Goes(const Vector& v) { return double(MulAdd(v.x, v.x, MulAdd(v.y, v.y, v.z * v.z))) > kLittle; }

        // The way that a curve of the person says is the place of the root bone.
        void FollowCurve(ScriptMachine& m, ScriptObject& pawn, float seconds, BoneAtom& root, bool& moves)
        {
            float& time = Field<float>(m, pawn, u"RootMotionInterpCurrentTime");
            time = MulAdd(Field<float>(m, pawn, u"RootMotionInterpRate"), seconds, time);
            const Members curve = Inside(m, pawn, u"RootMotionInterpCurve").Inside(u"Curve");
            const ObjectVariable& points = *curve.Type().by_name.at({ m.World().Names().Index(u"Points"), 0 });
            const Vector to = At(Curve<Vector>{ EntriesOf<CurvePoint<Vector>>(points, curve.Data() + points.offset), curve.Get<uint8_t>(u"InterpMethod") == kTangentsAreWhole }, time, Vector{});
            Vector& before = Field<Vector>(m, pawn, u"RootMotionInterpCurveLastValue");
            root.place = { to.x - before.x, to.y - before.y, to.z - before.z };
            before = root.place; // not `to`, as in the original
            constexpr float kNear = 0x1.a36e2ep-14f;
            moves = !(std::fabs(root.place.x) < kNear && std::fabs(root.place.y) < kNear && std::fabs(root.place.z) < kNear);
        }

        // From one way of moving to the one that somebody has asked for
        void ChangeMode(ScriptMachine& m, ScriptObject& mesh, bool moves)
        {
            uint8_t &mode = Field<uint8_t>(m, mesh, u"RootMotionMode"), &old = Field<uint8_t>(m, mesh, u"OldPendingRMM");
            const uint8_t next = Field<uint8_t>(m, mesh, u"PendingRMM");
            int32_t& waits = Field<int32_t>(m, mesh, u"bRMMOneFrameDelay");
            if (next == old)
                return;
            if (mode == next)
                old = next;
            else if (next == kIgnored && moves && waits != 1)
                waits = 1;
            else
                mode = old = next, waits = 0;
        }

        // The actor may change how far it goes.
        void TellWay(ScriptMachine& m, ScriptObject& mesh, ScriptObject& owner, BoneAtom& root)
        {
            const ScriptFunction* const hears = m.FindFunction(owner, m.NameFrom(u"RootMotionExtracted"));
            if (!hears)
                return;
            if (hears->parameters.size() < 2 || hears->parameters[0]->element_size != sizeof(ScriptObject*) || hears->parameters[1]->element_size != sizeof(BoneAtom))
                throw ScriptError("RootMotionExtracted with other parameters");
            const BoneAtom told = root;
            ScriptObject* const from = &mesh;
            m.Event(
                owner, *hears,
                [&](std::byte* block) {
                    std::memcpy(block + hears->parameters[0]->offset, &from, sizeof(from));
                    std::memcpy(block + hears->parameters[1]->offset, &told, sizeof(told));
                },
                [&](const std::byte* block) { std::memcpy(&root, block + hears->parameters[1]->offset, sizeof(root)); });
        }
    }

    void MoveByRoot(ScriptMachine& m, EngineState& state, ScriptObject& mesh, BoneAtom& root, bool& moves, float seconds)
    {
        ScriptObject* const owner = Field<ScriptObject*>(m, mesh, u"Owner");
        if (owner && Is(m, *owner, u"Engine.Pawn") && Field<bool>(m, *owner, u"bRootMotionFromInterpCurve") && Field<ScriptObject*>(m, *owner, u"Mesh") == &mesh)
            FollowCurve(m, *owner, seconds, root, moves);
        if (!(seconds > 0.0f))
            return;
        ChangeMode(m, mesh, moves);
        const uint8_t mode = Field<uint8_t>(m, mesh, u"RootMotionMode");
        uint8_t &before = Field<uint8_t>(m, mesh, u"PreviousRMM"), turning = Field<uint8_t>(m, mesh, u"RootMotionRotationMode");
        const Matrix& in_world = Field<Matrix>(m, mesh, u"LocalToWorld");
        BoneAtom& delta = Field<BoneAtom>(m, mesh, u"RootMotionDelta"); // what is still to be gone
        Vector& speed = Field<Vector>(m, mesh, u"RootMotionVelocity");

        if (moves && mode != kIgnored)
        {
            const Vector way = root.place;
            const auto along = [&](size_t i) { return MulAdd(in_world.m[3][i], 0.0f, MulAdd(in_world.m[0][i], way.x, MulAdd(in_world.m[1][i], way.y, in_world.m[2][i] * way.z))); };
            root.place = { along(0), along(1), along(2) };
            if (const Vector& by = Field<Vector>(m, mesh, u"RootMotionAccelScale"); by.x != 1.0f || by.y != 1.0f || by.z != 1.0f)
                root.place = { root.place.x * by.x, root.place.y * by.y, root.place.z * by.z };
            if (owner && Field<bool>(m, mesh, u"bRootMotionExtractedNotify"))
                TellWay(m, mesh, *owner, root);
            delta.place = { delta.place.x + root.place.x, delta.place.y + root.place.y, delta.place.z + root.place.z };
            const float times = 1.0f / seconds;
            speed = { root.place.x * times, root.place.y * times, root.place.z * times };
        }
        else
            delta.place = {}, speed = {};

        if (moves && turning != 0)
        {
            Matrix axes = in_world;
            axes.NormalizeAxes();
            const Quaternion q = ToQuaternion(axes), back{ -q.x, -q.y, -q.z, q.w };
            delta.turn = OfLengthOne(Turned(Turned(q, root.turn), back));
        }
        else
            delta.turn = { 0, 0, 0, 1 };

        if (moves && (mode == kMovesActor || turning == kTurnsActor))
        {
            const bool goes = mode == kMovesActor && before == kMovesActor, turns = turning == kTurnsActor;
            const Vector way = goes ? delta.place : Vector{};
            const Rotator turn = turns ? ToMatrix(delta.turn).ToRotator() : Rotator{};
            const bool turned = ((turn.pitch | turn.yaw | turn.roll) & 0xFFFF) != 0;
            if (owner && (turned || Goes(way)))
            {
                Rotator to = Field<Rotator>(m, *owner, u"Rotation");
                if (turned)
                {
                    const auto sum = [](int32_t a, int32_t b) { return int32_t(int16_t(uint16_t(uint32_t(a) + uint32_t(b)))); };
                    to = { sum(turn.pitch, to.pitch), sum(turn.yaw, to.yaw), sum(turn.roll, to.roll) };
                }
                LineHit hit;
                MoveActor(m, state, *owner, way, to, 0, hit);
                if (goes)
                    delta.place = {};
                if (turns && Is(m, *owner, u"Engine.Pawn"))
                    WishRotation(m, *owner, Field<Rotator>(m, *owner, u"Rotation"), false, false, -1.0f, true);
            }
        }
        if (moves && mode == kMovesOnBase && before == kMovesOnBase && owner)
        {
            ScriptObject* const base = Field<ScriptObject*>(m, *owner, u"Base");
            if (const Vector way = delta.place; base && Goes(way) && Field<bool>(m, *owner, u"bHardAttach"))
            {
                ScriptObject* const bones = Field<ScriptObject*>(m, *owner, u"BaseSkelComponent");
                const ScriptName bone = Field<ScriptName>(m, *owner, u"BaseBoneName");
                SetBase(m, state, *owner, nullptr, { 0, 0, 1 }, nullptr, {}, false);
                LineHit hit;
                MoveActor(m, state, *owner, way, Field<Rotator>(m, *owner, u"Rotation"), 0, hit);
                SetBase(m, state, *owner, base, { 0, 0, 1 }, bones, bone, false);
                delta.place = {};
            }
        }
        if (Field<uint8_t>(m, mesh, u"RootMotionMode") != before)
        {
            if (Field<bool>(m, mesh, u"bRootMotionModeChangeNotify") && owner)
                m.Event(*owner, u"RootMotionModeChanged", &mesh);
            before = Field<uint8_t>(m, mesh, u"RootMotionMode");
        }
    }

    bool WishRotation(ScriptMachine& m, ScriptObject& pawn, const Rotator& to, bool lock, bool unlock_when_reached, float time, bool as_usual)
    {
        if (Field<bool>(m, pawn, u"bLockDesiredRotation"))
            return false;
        Field<bool>(m, pawn, u"bLockDesiredRotation") = lock;
        Field<Rotator>(m, pawn, u"DesiredRotation") = { to.pitch & 0xFFFF, to.yaw & 0xFFFF, to.roll & 0xFFFF };
        const Rotator from = Field<Rotator>(m, pawn, u"Rotation");
        const bool turns = lock || to != from;
        Field<bool>(m, pawn, u"bDesiredRotationSet") = turns;
        if (!turns)
            return true;
        Field<bool>(m, pawn, u"bUnlockWhenReached") = unlock_when_reached;
        Rotator& rate = Field<Rotator>(m, pawn, u"RotationRate");
        if (!(time < 0.0f))
        {
            const float times = time > 0.0f ? 1.0f / time : 1000.0f;
            const auto part = [times](int32_t a, int32_t b) {
                const int32_t way = ((b & 0xFFFF) - (a & 0xFFFF)) & 0xFFFF;
                return WholeNumber(float(way > 0x7FFF ? way - 0x10000 : way) * times);
            };
            rate = { part(from.pitch, to.pitch), part(from.yaw, to.yaw), part(from.roll, to.roll) };
        }
        else if (as_usual)
        {
            if (!pawn.object_template)
                throw NotWritten("the turning rate of an object without a template");
            rate = Field<Rotator>(m, const_cast<ScriptObject&>(*pawn.object_template), u"RotationRate");
        }
        return true;
    }
}
