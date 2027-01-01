#include "pushed_things.h"

#include "blow_hits.h"
#include "bone_meshes.h"
#include "components.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "teleport.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint8_t kNone = 0, kRigidBody = 10;
        constexpr uint8_t kPushed = 5; // the kind of body that a thing is while somebody pushes it
        constexpr uint32_t kFloor = kTraceMovers | kTraceLevel | kTracePawns | kTraceVolumes | kTraceOthers | kTraceLevelGeometry | 0x400 | kTraceMaterial | kTraceTerrain | kTraceComplex; // 0x22C9F
        constexpr double kNothing = 1e-8;

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing of what somebody pushes");
            return *one;
        }
        Matrix TurnOnly(const Rotator& r) { return Matrix::FromRotationAndOrigin(r, {}); }
        Vector Row(const Matrix& a, size_t i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }
        Members WaysOf(ScriptMachine& m, ScriptObject& object) { return Inside(m, object, u"m_Movenment"); }

        // Its first body, or 0. Function 476 of a mesh
        SolidWorld::Id FirstBody(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            ScriptObject* const all = Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance");
            if (!all)
                return 0;
            const ScriptArray& bodies = Field<ScriptArray>(m, *all, u"Bodies");
            const int32_t root = Field<int32_t>(m, *all, u"RootBodyIndex");
            ScriptObject* const first = root >= 0 && root < bodies.count ? At(bodies, root) : nullptr;
            return first ? BodyOf(m, state, first) : 0;
        }

        // Which bodies it meets: channels are bits from the left.
        void MeetOnly(ScriptMachine& m, ScriptObject& mesh, uint32_t channels)
        {
            const Members all = Inside(m, mesh, u"RBCollideWithChannels");
            for (size_t i = 0; i < all.Type().variables.size() && i < 32; i++)
                *reinterpret_cast<bool*>(all.Data() + all.Type().variables[i].offset) = (channels & (0x80000000u >> i)) != 0;
        }

        // ---- The joint to the world ----

        // It is made anew whenever the thing has moved, so that it always begins at 0.
        void HoldToWorld(ScriptMachine& m, EngineState& state, ScriptObject& object, SolidWorld::Id body)
        {
            SolidWorld& world = state.solid->world;
            SolidWorld::Id& joint = state.solid->pushes[&object];
            if (joint && world.AreJoined(joint))
                world.Part(joint);
            const Members ways = WaysOf(m, object);
            const Matrix turned = TurnOnly(Field<Rotator>(m, object, u"Rotation")), place = world.PlaceOf(body), back = place.Inverse();
            const auto as_body = [&](const Vector& v) {
                const auto& a = back.m;
                return Vector{ v.x * a[0][0] + v.y * a[1][0] + v.z * a[2][0], v.x * a[0][1] + v.y * a[1][1] + v.z * a[2][1], v.x * a[0][2] + v.y * a[1][2] + v.z * a[2][2] };
            };
            const Vector x = Row(turned, 0), y = Row(turned, 1);
            const auto free_if = [](bool is) { return is ? std::optional<float>() : std::optional(0.0f); };
            SolidJoint made;
            made.first = { {}, as_body(x), as_body(y) }, made.second = { Row(place, 3), x, y };
            made.way_along = free_if(ways.Get<bool>(u"m_TranslationX")), made.way_side = free_if(ways.Get<bool>(u"m_TranslationY"));
            made.twist = made.swing_side = 0.0f, made.swing_other = free_if(ways.Get<bool>(u"m_Rotation"));
            joint = world.Join(body, 0, made);
        }

        // 82B31C88
        void Drive(ScriptMachine& m, EngineState& state, ScriptObject& object, float seconds)
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, object, u"m_SkelMesh");
            const auto known = state.solid ? state.solid->pushes.find(&object) : decltype(state.solid->pushes.end()){};
            if (!state.solid || known == state.solid->pushes.end() || !mesh)
                return;
            const SolidWorld::Id body = FirstBody(m, state, *mesh);
            if (!body)
                return;
            SolidWorld& world = state.solid->world;
            const Members ways = WaysOf(m, object);
            const bool turns = ways.Get<bool>(u"m_Rotation"), along = ways.Get<bool>(u"m_TranslationX"), side = ways.Get<bool>(u"m_TranslationY");
            if (along != side && !turns) // back onto its line
            {
                Vector& at = Field<Vector>(m, object, u"Location");
                const Vector &from = Field<Vector>(m, object, u"DriftFixLocation"), &line = Field<Vector>(m, object, u"DriftFixAxis");
                const Vector way{ at.x - from.x, at.y - from.y, at.z - from.z };
                const float on = MulAdd(way.x, line.x, MulAdd(line.z, way.z, way.y * line.y)), off_x = way.x - on * line.x, off_y = way.y - on * line.y;
                at.x = at.x - off_x, at.y = at.y - off_y;
                Matrix place = world.PlaceOf(body);
                place.m[3][0] -= off_x, place.m[3][1] -= off_y;
                world.Put(body, place);
            }
            HoldToWorld(m, state, object, body);

            Vector &way = Field<Vector>(m, object, u"PhysDeltaTranslation"), &axis = Field<Vector>(m, object, u"PhysDeltaRotationAxis");
            float& angle = Field<float>(m, object, u"PhysDeltaRotationAngle");
            const float each = double(seconds) > kNothing ? 1.0f / seconds : 0.0f;
            const Matrix turned = TurnOnly(Field<Rotator>(m, object, u"Rotation"));
            const auto speed = [&](const Vector& v, size_t row) {
                const Vector by{ each * v.x, each * v.y, each * v.z }, to = Row(turned, row);
                return MulAdd(to.z, by.z, MulAdd(to.x, by.x, to.y * by.y));
            };
            SolidPace pace;
            if (along)
                pace.along = speed(way, 0);
            if (side)
                pace.side = speed(way, 1);
            if (turns)
            {
                const float rate = double(seconds) > kNothing ? angle / seconds : 0.0f;
                const Vector by{ rate * axis.x, rate * axis.y, rate * axis.z }, up = Row(turned, 2);
                pace.turn = MulAdd(up.y, by.y, MulAdd(up.z, by.z, up.x * by.x));
            }
            // The original asks PhysX for a drive to a speed with a limit of 100, which that counts as a push in each of its steps (60 in a second). That is
            // more than anything weighs, and so strong that it presses who pushes through a wall that only they touch. Ten times the weight is enough for any floor.
            pace.most = std::min(100.0f * 60.0f, world.MassOf(body) * 98.1f);
            world.SetPace(state.solid->pushes.at(&object), pace);
            way = {}, angle = 0.0f;
        }

        // ---- Its sound ----

        // 82B31018: what is heard on the floor below
        ScriptObject* SoundOfFloor(ScriptMachine& m, EngineState& state, ScriptObject& object)
        {
            const Vector at = Field<Vector>(m, object, u"Location");
            const LineHit hit = WorldLine(m, state, &object, { at.x, at.y, at.z + 50.0f }, { at.x, at.y, at.z - 50.0f }, {}, kFloor);
            ScriptObject* const known = KnownAt(m, state, hit);
            return Inside(m, Needed(known), u"m_PushPull").Get<ScriptObject*>(Field<bool>(m, object, u"m_IsRolling") ? u"m_RollingSound" : +u"m_HaulingSound");
        }
    }

    void HearPushing(ScriptMachine& m, EngineState& state, ScriptObject& object, bool turns)
    {
        if (ScriptObject* const cue = SoundOfFloor(m, state, object))
        {
            ScriptObject& sound = Needed(Field<ScriptObject*>(m, object, u"m_AudioComponent"));
            if (ScriptObject*& now = Field<ScriptObject*>(m, sound, u"SoundCue"); now != cue)
                HaltSound(m, state, sound), now = cue;
            FadeSoundIn(m, state, sound, 0.2f, 1.0f);
        }
        Field<float>(m, object, u"m_MaterialCheckTime") = 0.5f;
        Field<bool>(m, object, u"m_IsMoving") = !turns, Field<bool>(m, object, u"m_IsRotating") = turns;
    }

    void HushPushing(ScriptMachine& m, EngineState& state, ScriptObject& object)
    {
        ScriptObject& sound = Needed(Field<ScriptObject*>(m, object, u"m_AudioComponent"));
        if (Field<bool>(m, sound, u"bWasPlaying") && !Field<bool>(m, sound, u"bFinished"))
            FadeSoundOut(m, state, sound, 0.2f, 0.0f);
        Field<bool>(m, object, u"m_IsMoving") = Field<bool>(m, object, u"m_IsRotating") = false;
    }

    Vector SpeedOfPushed(ScriptMachine& m, EngineState& state, ScriptObject& object)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, object, u"m_SkelMesh");
        const SolidWorld::Id body = mesh ? FirstBody(m, state, *mesh) : 0;
        if (!body)
            return Field<Vector>(m, object, u"Velocity");
        return state.solid->world.IsStill(body) ? Vector{} : state.solid->world.VelocityOf(body);
    }

    void TakeHold(ScriptMachine& m, EngineState& state, ScriptObject& object, ScriptObject& person)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, object, u"m_SkelMesh");
        if (!mesh)
            return;
        GiveBoneBodies(m, state, *mesh, true);
        Field<float>(m, *mesh, u"PhysicsWeight") = 1.0f;
        const SolidWorld::Id body = FirstBody(m, state, *mesh);
        if (!body)
            return;
        SolidWorld& world = state.solid->world;
        const Matrix before = world.PlaceOf(body);

        const Members ways = WaysOf(m, object);
        const Matrix turned = TurnOnly(Field<Rotator>(m, object, u"Rotation"));
        if (const bool along = ways.Get<bool>(u"m_TranslationX"); along != ways.Get<bool>(u"m_TranslationY") && !ways.Get<bool>(u"m_Rotation"))
            Field<Vector>(m, object, u"DriftFixLocation") = Field<Vector>(m, object, u"Location"), Field<Vector>(m, object, u"DriftFixAxis") = Row(turned, along ? 0 : 1);
        HoldToWorld(m, state, object, body);

        // The person is a part of it for whatever is in the way
        const Matrix who = ActorToWorld(m, person) * before.Inverse();
        const Vector size = ActorExtent(m, person), ahead = Row(who, 0), up = Row(who, 2), at = Row(who, 3);
        const float along = std::fabs(MulAdd(at.x, ahead.x, MulAdd(ahead.y, at.y, ahead.z * at.z))), half = (size.x + 2.0f + along) * 0.5f, by = along - half;
        SolidShape::Block block{ who, { half, size.y + 2.0f, size.z - 5.0f } };
        const float centre[] = { up.x * 5.0f + (at.x + ahead.x * by), up.y * 5.0f + (at.y + ahead.y * by), up.z * 5.0f + (at.z + ahead.z * by) };
        std::copy(std::begin(centre), std::end(centre), block.place.m[3].begin());
        if (!world.HasBlock(body))
            world.AddBlock(body, block);

        Field<uint8_t>(m, *mesh, u"RBChannel") = kPushed;
        MeetOnly(m, *mesh, 0x80010000); // the usual kind, and what is there to stop such things
        RenewBodyKind(m, state, *mesh);
        SetPhysics(m, state, object, kRigidBody);
        HoldBones(m, state, *mesh, false);
        Field<Vector>(m, object, u"PhysDeltaTranslation") = {}, Field<Vector>(m, object, u"PhysDeltaRotationAxis") = { 0.0f, 0.0f, 1.0f }, Field<float>(m, object, u"PhysDeltaRotationAngle") = 0.0f;

        // 82B32ED0: what is where in relation to what from now on
        ScriptObject* const holder = Field<ScriptObject*>(m, object, u"m_Manipulator");
        const Matrix own = ActorToWorld(m, object);
        Field<Matrix>(m, *mesh, u"OwnerToRootBodyTM") = own * world.PlaceOf(body).Inverse();
        Field<Matrix>(m, *mesh, u"ManipulatorToOwnerTM") = ActorToWorld(m, Needed(holder)) * own.Inverse();
        Field<bool>(m, *mesh, u"bUpdatePhysActor") = true;
        Field<bool>(m, object, u"bPhysMoveEnabled") = true;
    }

    void LetGo(ScriptMachine& m, EngineState& state, ScriptObject& object, ScriptObject& person)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, object, u"m_SkelMesh");
        if (!mesh || !Field<ScriptObject*>(m, *mesh, u"PhysicsAssetInstance"))
            return;
        if (state.solid)
        {
            SolidWorld& world = state.solid->world;
            if (const auto joint = state.solid->pushes.find(&object); joint != state.solid->pushes.end())
            {
                if (world.AreJoined(joint->second))
                    world.Part(joint->second);
                state.solid->pushes.erase(joint);
            }
            if (const SolidWorld::Id body = FirstBody(m, state, *mesh))
                world.TakeBlock(body), world.Wake(body, false);
        }
        HoldBones(m, state, *mesh, true);
        Field<float>(m, *mesh, u"PhysicsWeight") = 0.0f;
        Field<uint8_t>(m, *mesh, u"RBChannel") = 0;
        ScriptObject* const body = Field<ScriptObject*>(m, person, u"Mesh");
        MeetOnly(m, *mesh, 0x80000000u | (1u << ((31u - (body ? Field<uint8_t>(m, *body, u"RBChannel") : 2u)) & 31u)));
        RenewBodyKind(m, state, *mesh);
        SetPhysics(m, state, object, kNone);
        Field<bool>(m, *mesh, u"bUpdatePhysActor") = false;
        Field<bool>(m, object, u"bPhysMoveEnabled") = false;
    }

    void TickPushed(ScriptMachine& m, EngineState& state, ScriptObject& object, float seconds)
    {
        if (bool& wanted = Field<bool>(m, object, u"m_InitEntryPoints"); wanted && !state.playing)
            FindHolds(m, state, object), wanted = false;
        if (Field<bool>(m, object, u"bPhysMoveEnabled"))
            Drive(m, state, object, seconds);
        if (bool& off = Field<bool>(m, object, u"m_WasDisabled"); off)
            off = false, LeaveInteractions(m, state, object);

        const float each = double(seconds) > kNothing ? 1.0f / seconds : 0.0f;
        const Vector at = Field<Vector>(m, object, u"Location");
        Vector& last = Field<Vector>(m, object, u"PrevLocation");
        Field<Vector>(m, object, u"Velocity") = { each * (at.x - last.x), each * (at.y - last.y), each * (at.z - last.z) };
        last = at;
        if (!Field<bool>(m, object, u"m_IsMoving") && !Field<bool>(m, object, u"m_IsRotating"))
            return;

        ScriptObject& sound = Needed(Field<ScriptObject*>(m, object, u"m_AudioComponent"));
        if (float& left = Field<float>(m, object, u"m_MaterialCheckTime"); !((left = left - seconds) > 0.0f)) // another floor
        {
            ScriptObject* const cue = SoundOfFloor(m, state, object);
            if (ScriptObject*& now = Field<ScriptObject*>(m, sound, u"SoundCue"); now != cue)
            {
                HaltSound(m, state, sound), now = cue;
                StartSound(m, state, sound);
            }
            left = 0.5f;
        }
        float& speed = Field<float>(m, object, u"m_SpeedCoef");
        if (speed < 0.1f)
            speed = 0.0f;
        const float loud = speed < 0.0f ? 0.0f : speed < 1.0f ? speed : 1.0f, twice = speed * 2.0f, high = twice < 0.8f ? 0.8f : twice < 1.0f ? twice : 1.0f;
        const float now = Field<float>(m, sound, u"PlaybackTime");
        Field<float>(m, sound, u"m_SrcPitchValue") = Field<float>(m, sound, u"PitchMultiplier"), Field<float>(m, sound, u"m_SrcPitchTime") = now;
        Field<float>(m, sound, u"m_DstPitchValue") = high, Field<float>(m, sound, u"m_DstPitchTime") = now;
        Field<float>(m, sound, u"AdjustVolumeTargetVolume") = loud, Field<float>(m, sound, u"AdjustVolumeStartTime") = Field<float>(m, sound, u"AdjustVolumeStopTime") = now;
    }

    void PlaceHolds(ScriptMachine& m, EngineState& state, ScriptObject& object)
    {
        const ScriptArray& places = Field<ScriptArray>(m, object, u"m_EntryPoints");
        for (int32_t i = 0; i < places.count; i++)
        {
            const Members place = InList(m, object, u"m_EntryPoints", places, i);
            Matrix at = Matrix::FromRotationAndOrigin({}, {});
            SocketOnMesh(m, state, Needed(m.Use(Field<ScriptObject*>(m, object, u"m_SkelMesh"))), m.World().Names().Text(place.Get<ScriptName>(u"m_Name")).c_str(), at);
            place.Get<Vector>(u"m_Pos") = { at.m[3][0], at.m[3][1], at.m[3][2] };
            const Matrix turned = Matrix::FromRotationAndOrigin(at.ToRotator(), {});
            place.Get<Vector>(u"m_Dir") = { turned.m[0][0], turned.m[0][1], turned.m[0][2] };
        }
    }

    void FindHolds(ScriptMachine& m, EngineState& state, ScriptObject& object)
    {
        ScriptArray& places = Field<ScriptArray>(m, object, u"m_EntryPoints");
        const ObjectVariable& all = ElementOf(m, object, u"m_EntryPoints");
        ResizeArray(all, places, 0);
        ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, object, u"m_SkelMesh"));
        if (!mesh)
            return;
        if (ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh"))) // 82B362C8
        {
            constexpr uint8_t kToEnter = 0;
            const ScriptArray& points = Field<ScriptArray>(m, *shape, u"Sockets");
            for (int32_t i = points.count; i-- > 0;)
                if (ScriptObject* const one = m.Use(At(points, i)); one && Is(m, *one, u"SHGame.SHSkeletalMeshSocket_Interaction") && Field<uint8_t>(m, *one, u"m_Type") == kToEnter)
                {
                    InsertInArray(all, places, places.count, 1);
                    InList(m, object, u"m_EntryPoints", places, places.count - 1).Get<ScriptName>(u"m_Name") = Field<ScriptName>(m, *one, u"SocketName");
                }
        }
        if (places.count == 0)
            return m.Warn("a heavy thing that nobody can take hold of");
        PlaceHolds(m, state, object);
    }

    void FollowPushedBody(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (!Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
            return;
        if (bool& blended = Field<bool>(m, mesh, u"bHasHadPhysicsBlendedIn"); !blended && state.ticking && state.ticked_late)
            BlendBones(m, state, mesh), blended = true;
        bool& within = Field<bool>(m, mesh, u"bInUpdatePhysActor");
        if (!Field<bool>(m, mesh, u"bUpdatePhysActor") || within)
            return;
        const SolidWorld::Id body = FirstBody(m, state, mesh);
        if (!body)
            return;
        within = true;
        ScriptObject& owner = Needed(Field<ScriptObject*>(m, mesh, u"Owner"));
        ScriptArray& bones = Field<ScriptArray>(m, mesh, u"SpaceBases");
        const auto bone = [&](int32_t i) { return InList(m, mesh, u"SpaceBases", bones, i); };
        std::vector<Matrix> were;
        for (int32_t i = 0; i < bones.count; i++)
            were.push_back(ToMatrix(bone(i).Get<Quaternion>(u"Rotation"), bone(i).Get<Vector>(u"Translation"), bone(i).Get<float>(u"Scale")) * Field<Matrix>(m, mesh, u"LocalToWorld"));

        // It stays upright
        SolidWorld& world = state.solid->world;
        const Matrix to_body = Field<Matrix>(m, mesh, u"OwnerToRootBodyTM"), goal = to_body * world.PlaceOf(body);
        const Rotator turn{ 0, goal.ToRotator().yaw, 0 };
        const Vector at = Row(goal, 3);
        world.Put(body, to_body.Inverse() * Matrix::FromRotationAndOrigin(turn, at));
        PutAt(m, state, owner, at);
        TurnAtOnce(m, state, owner, turn);
        PutInPlace(m, state, mesh);

        // Its bones stay where they were in the world
        const Matrix back = Field<Matrix>(m, mesh, u"LocalToWorld").Inverse();
        for (int32_t i = 0; i < bones.count && i < int32_t(were.size()); i++)
        {
            const Matrix now = were[size_t(i)] * back;
            bone(i).Get<Quaternion>(u"Rotation") = ToQuaternion(now), bone(i).Get<Vector>(u"Translation") = Row(now, 3), bone(i).Get<float>(u"Scale") = 1.0f;
        }
        if (ScriptObject* const holder = Is(m, owner, u"SHGame.PushableObject") ? Field<ScriptObject*>(m, owner, u"m_Manipulator") : nullptr)
        {
            const Matrix there = Field<Matrix>(m, mesh, u"ManipulatorToOwnerTM") * ActorToWorld(m, owner);
            PutAt(m, state, *holder, Row(there, 3));
            TurnAtOnce(m, state, *holder, there.ToRotator());
        }
        within = false;
    }
}
