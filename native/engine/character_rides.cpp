// SHGame.AnimStateRide: a person who stands on something that a film moves, such as the train in the mine. The body gives way to how that gets faster and slower.
#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "character_states.h"
#include "components.h"
#include "films.h"
#include "player_turn.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "teleport.h"
#include "weapon_animations.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr double kTiny = 0x1.5798ee2308c3ap-27;
        constexpr float kSoon = 0.1f;
        constexpr float kThird = 0x1.555556p-2f;
        constexpr uint32_t kRides = 25; // what a person is doing (SetPawnState)
        constexpr uint8_t kNowhere = 0, kFalling = 2; // Physics

        float& Real(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<float>(m, o, name); }
        bool& Flag(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<bool>(m, o, name); }
        ScriptObject*& Thing(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<ScriptObject*>(m, o, name); }
        ScriptObject& StageOf(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const stage = Thing(m, state, u"m_AnimStageNode");
            if (!stage)
                throw ScriptError("somebody rides without a stage for it");
            return *stage;
        }
        ScriptObject* Rides(ScriptMachine& m, ScriptObject& stage) { return BranchNamed(m, stage, Named(m, u"Ride")); }

        // ---- Being hit on the way ----

        // The branch for that is on a stage of its own.
        void FadeAbove(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject* const above = FirstAbove(m, node);
            if (above && Is(m, *above, u"OurGameAnim.AnimStageNode"))
                FadeStage(m, node, kSoon);
        }
        ScriptObject* HarmBelow(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject& stage = StageOf(m, state);
            ScriptObject* branch = nullptr;
            for (ScriptObject* next = StageBelow(m, stage); next && !branch; next = StageBelow(m, *next))
                branch = BranchNamed(m, *next, Named(m, u"Damage"));
            return branch;
        }
        void ForgetHarm(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject*& harm = Thing(m, state, u"DamageAction");
            if (harm)
                Finish(m, harm);
            harm = nullptr;
        }

        // 82BE22B0: something that hangs from the roof
        void HitsSomething(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, const Vector& velocity, float seconds)
        {
            ScriptObject *const mesh = Thing(m, person, u"Mesh"), *const shape = mesh ? Thing(m, *mesh, u"SkeletalMesh") : nullptr;
            if (!mesh)
                throw ScriptError("somebody without a body rides");
            const int32_t head = shape ? BoneNamed(engine, shape, Named(m, u"Head")) : -1;
            if (head == -1)
                return;
            if (Is(m, *mesh, u"OurGameAnim.AnimSkelMeshComponent"))
                PutInPlace(m, engine, *mesh);
            const Matrix at = BoneInWorld(m, *mesh, head);
            const Vector place{ at.m[3][0], at.m[3][1], at.m[3][2] }, way{ velocity.x * seconds, velocity.y * seconds, velocity.z * seconds };
            const Vector start{ place.x - way.x, place.y - way.y, place.z - way.z }, end{ way.x + place.x, way.y + place.y, way.z + place.z };
            constexpr uint32_t kAll = 8351;
            bool& collides = Flag(m, person, u"bCollideActors");
            const bool before = collides;
            collides = true;
            const std::vector<LineHit> hits = WorldHits(m, engine, &person, start, end, { 10.0f, 10.0f, 16.0f }, kAll);
            collides = before;
            for (const LineHit& hit : hits)
            {
                ScriptObject* const volume = As(m, hit.actor, u"Engine.PhysicsVolume");
                if (!volume || volume == Thing(m, state, u"LastHitVolume"))
                    continue;
                ScriptObject* const kind = Thing(m, *volume, u"DamageType");
                if (kind && kind == ClassObject(m, m.Program().Find(u"SHGame.SHDamageType_Stalactite")))
                {
                    HurtPerson(m, engine, person, [&](const Members& harm) {
                        harm.Get<ScriptObject*>(u"m_Instigator") = volume, harm.Get<ScriptObject*>(u"m_DamageType") = kind;
                        harm.Get<int32_t>(u"m_Damage") = Field<int32_t>(m, *m.DefaultObject(kind), u"Damage"), harm.Get<Vector>(u"m_Location") = place;
                    });
                    Thing(m, state, u"LastHitVolume") = volume;
                    return;
                }
            }
        }

        // ---- The film that moves it ----

        void FilmsOf(ScriptMachine& m, ScriptObject* graph, std::vector<ScriptObject*>& films) // 82BE2588
        {
            if (!graph)
                return;
            const ScriptArray &steps = Field<ScriptArray>(m, *graph, u"SequenceObjects"), &below = Field<ScriptArray>(m, *graph, u"NestedSequences");
            for (int32_t i = 0; i < steps.count; i++)
                if (ScriptObject* step = At(steps, i); step && Is(m, *step, u"Engine.SeqAct_Interp"))
                    films.push_back(step);
            for (int32_t i = 0; i < below.count; i++)
                FilmsOf(m, At(below, i), films);
        }

        // 82BE2C78: the first film that moves the person or what carries them
        void FindFilm(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person)
        {
            Thing(m, state, u"SeqInterp") = Thing(m, state, u"InterpGroupInst") = nullptr;
            if (engine.levels.empty())
                return;
            std::vector<ScriptObject*> films;
            for (ScriptObject* graph : engine.levels[0].graphs)
                FilmsOf(m, graph, films);
            for (ScriptObject* film : films)
                for (ScriptObject* actor = &person; actor; actor = Thing(m, *actor, u"Base"))
                    if (ScriptObject* instance = InstanceFor(m, *film, *actor))
                    {
                        Thing(m, state, u"InterpGroupInst") = instance, Thing(m, state, u"InterpActor") = actor, Thing(m, state, u"SeqInterp") = film;
                        ScriptObject* const body = Thing(m, *actor, u"CollisionComponent");
                        Field<Matrix>(m, state, u"InterpGroupActorTM") = body ? Field<Matrix>(m, *body, u"LocalToWorld") : ActorToWorld(m, *actor);
                        return;
                    }
        }

        // 82BE2850: where a bone of a mesh is at a moment of the film, as the mesh sees it
        bool PlaceInFilm(ScriptMachine& m, EngineState& engine, const std::vector<ScriptObject*>& tracks, float time, ScriptObject& mesh, ScriptName name, Vector& place)
        {
            ScriptObject* const shape = Thing(m, mesh, u"SkeletalMesh");
            int32_t bone = shape && !(name == ScriptName{}) ? BoneNamed(engine, shape, name) : -1;
            if (bone == -1)
                return false;
            const Skeleton& skeleton = SkeletonOf(engine, shape);
            Matrix at = ToMatrix({ 0, 0, 0, 1 });
            for (;;)
            {
                BoneAtom atom;
                if (!BoneInFilm(m, tracks, time, skeleton.bones.at(size_t(bone)), Flag(m, mesh, u"bUseRawData"), atom))
                    return false;
                at = at * ToMatrix(atom.turn, atom.place, atom.scale);
                if (bone <= 0 || (bone = skeleton.parents.at(size_t(bone))) == -1)
                    break;
            }
            place = { at.m[3][0], at.m[3][1], at.m[3][2] };
            return true;
        }

        // 82BE2E18: how much faster or slower it gets says how the body leans. The film is only looked at three times a second, and between that the way goes along an arc.
        void Lean(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds)
        {
            ScriptObject *const film = Thing(m, state, u"SeqInterp"), *const instance = Thing(m, state, u"InterpGroupInst");
            if (!film || !instance || double(seconds) < kTiny)
                return;
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            ScriptObject* const group = Thing(m, *instance, u"Group");
            if (!group)
                throw ScriptError("a part of a film without its tracks");
            std::vector<ScriptObject*> tracks;
            const ScriptArray& all = Field<ScriptArray>(m, *group, u"InterpTracks");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* track = At(all, i); track && Is(m, *track, u"Engine.InterpTrackAnimControl"))
                    tracks.push_back(track);
            ScriptObject* const actor = Thing(m, state, u"InterpActor");
            if (tracks.empty() || !actor)
                return;
            ScriptObject* const mesh = As(m, Thing(m, *actor, u"CollisionComponent"), u"Engine.SkeletalMeshComponent");
            if (!mesh)
                return;
            const ScriptName bone = Field<ScriptName>(m, state, u"TrainBoneName");
            const float position = Real(m, *film, u"Position"), step = float(WholeNumber(position * 3.0f)) * kThird;
            const auto& to = Field<Matrix>(m, state, u"InterpGroupActorTM").m;
            Vector places[4];
            for (int i = 0; i < 4; i++)
            {
                Vector p;
                if (!PlaceInFilm(m, engine, tracks, i == 0 ? step - kThird : i == 1 ? step : step + (i == 2 ? kThird : 0x1.555556p-1f), *mesh, bone, p))
                    return;
                const auto along = [&](int k) { return (p.x * to[0][k] + p.y * to[1][k]) + (p.z * to[2][k] + to[3][k]); };
                places[i] = { along(0), along(1), along(2) };
            }
            // How fast it goes around the second and the third of them
            const auto by = [&](int i) { return Vector{ places[i + 1].x - places[i].x, places[i + 1].y - places[i].y, places[i + 1].z - places[i].z }; };
            const Vector a = by(0), b = by(1), c = by(2);
            const Vector first{ (a.x + b.x) * 1.5f, (a.y + b.y) * 1.5f, (a.z + b.z) * 1.5f }, second{ (b.x + c.x) * 1.5f, (b.y + c.y) * 1.5f, (b.z + c.z) * 1.5f };
            const auto length = [](const Vector& v) { return std::sqrt(MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y))); };
            const float fast = length(first), then = length(second), part = (position - step) * 3.0f;
            Vector velocity;
            if (double(fast) > kLittle && double(then) > kLittle)
            {
                const float one = 1.0f / fast, other = 1.0f / then, much = MulAdd(then - fast, part, fast);
                const Vector way = AlongArc({ one * first.x, first.y * one, first.z * one }, { second.x * other, second.y * other, second.z * other }, part);
                velocity = { way.x * much, way.y * much, way.z * much };
            }
            else
                velocity = { (second.x - first.x) * part + first.x, (second.y - first.y) * part + first.y, (second.z - first.z) * part + first.z };

            Vector &before = Field<Vector>(m, state, u"PreviousVelocity"), &leans = Field<Vector>(m, state, u"DeltaVelocity");
            const float lasts = Real(m, state, u"DeltaVelocityInterpTime"), much = seconds < lasts ? seconds / lasts : 1.0f;
            const Vector change{ before.x - velocity.x, before.y - velocity.y, before.z - velocity.z };
            leans = { (change.x - leans.x) * much + leans.x, (change.y - leans.y) * much + leans.y, (change.z - leans.z) * much + leans.z };
            before = velocity;
            const float one = 1.0f / Real(m, state, u"MaxDeltaVelocity");
            const auto within = [&](float value) { return value * one < -1.0f ? -1.0f : value * one < 1.0f ? value * one : 1.0f; };
            const Vector way{ within(leans.x), within(leans.y), within(leans.z) };
            if (!who)
                throw ScriptError("nobody rides");
            const Matrix body = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *who.person, u"Rotation"), {});
            const auto seen = [&](int i) { return body.m[i]; };
            const Vector input{ MulAdd(way.x, seen(0)[0], MulAdd(seen(0)[1], way.y, seen(0)[2] * way.z)), MulAdd(seen(1)[2], way.z, MulAdd(seen(1)[0], way.x, seen(1)[1] * way.y)),
                                MulAdd(seen(2)[2], way.z, MulAdd(seen(2)[0], way.x, seen(2)[1] * way.y)) };
            ScriptObject* const branch = Rides(m, *who.stage);
            if (!branch)
                return;
            for (int32_t i = 0; i < Children(m, *branch).Count(); i++)
                for (ScriptObject* node : NodesBelowChild(m, *branch, i, u"OurGameAnim.AnimNodeBlendByDirection"))
                    if (Flag(m, *node, u"bForceDirectControl"))
                        Field<Vector>(m, *node, u"InputDirection") = input;
        }

        // ---- Getting on ----

        // Where the person stands: at a bone of what carries them, or at a named point there. False if it has neither.
        bool PlaceOnRide(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& ride, ScriptName name)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, ride, u"Components");
            for (int32_t i = 0; i < parts.count; i++)
            {
                ScriptObject* const mesh = As(m, At(parts, i), u"Engine.SkeletalMeshComponent");
                ScriptObject* const shape = mesh ? Thing(m, *mesh, u"SkeletalMesh") : nullptr;
                if (!shape)
                    continue;
                Matrix at;
                if (ScriptObject* socket = SocketNamed(m, shape, m.World().Names().Text(name).c_str()))
                {
                    const int32_t bone = BoneNamed(engine, shape, Field<ScriptName>(m, *socket, u"BoneName"));
                    if (bone == -1)
                        continue;
                    at = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *socket, u"RelativeRotation"), Field<Vector>(m, *socket, u"RelativeLocation")) * BoneInWorld(m, *mesh, bone);
                }
                else if (const int32_t bone = BoneNamed(engine, shape, name); bone != -1)
                    at = BoneInWorld(m, *mesh, bone);
                else
                    continue;
                PutAt(m, engine, person, { at.m[3][0], at.m[3][1], at.m[3][2] });
                TurnTo(m, engine, person, at.ToRotator());
                SetBase(m, engine, person, &ride, { 0.0f, 0.0f, 1.0f }, mesh, name, true);
                ScriptObject* const model = As(m, m.DefaultObject(m.World().Refer(person.type->id.package, person.type->id.object)), u"Engine.Pawn");
                if (ScriptObject* usual = model ? Thing(m, *model, u"Mesh") : nullptr) // the feet are there, not the middle
                {
                    const Vector& down = Field<Vector>(m, *usual, u"Translation");
                    Vector& relative = Field<Vector>(m, person, u"RelativeLocation");
                    relative = { relative.x - down.x, relative.y - down.y, relative.z - down.z };
                }
                return true;
            }
            return false;
        }
    }

    void EnterRide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE18A0
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody gets on a ride");
        ScriptObject& person = *who.person;
        Flag(m, state, u"bLeaveTrain") = false;
        for (const char16_t* name : { u"LastHitVolume", u"DamageAction", u"SeqInterp", u"InterpGroupInst" })
            Thing(m, state, name) = nullptr;
        Field<Vector>(m, state, u"PreviousVelocity") = {};
        Flag(m, person, u"bCollideWorld") = Flag(m, person, u"bBlockActors") = false;
        SetPhysics(m, engine, person, kNowhere);
        Thing(m, person, u"CollisionComponent") = Thing(m, person, u"Mesh");

        ScriptObject* const branch = Rides(m, *who.stage);
        if (ScriptObject* action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionRideEnter"))
        {
            ScriptObject* const ride = Thing(m, *action, u"m_RideActor");
            const ScriptName name = Field<ScriptName>(m, *action, u"m_RideActorSocketName");
            if (name == ScriptName{} || !ride || !PlaceOnRide(m, engine, person, *ride, name))
                SetBase(m, engine, person, ride, { 0.0f, 0.0f, 1.0f }, nullptr, {}, true);
            if (const ScriptArray& sets = Field<ScriptArray>(m, *action, u"m_AnimSets"); sets.count > 0)
            {
                if (!branch)
                    throw ScriptError("animations for a ride that nobody can show");
                ScriptArray& settings = Field<ScriptArray>(m, *branch, u"SubTreeInfos");
                for (int32_t i = 0; i < Children(m, *branch).Count(); i++)
                {
                    for (ScriptObject* node : SequencesBelow(m, *branch, i))
                        SetSequenceFrom(m, engine, *node, Field<ScriptName>(m, *node, u"AnimSeqName"), &sets);
                    InList(m, *branch, u"SubTreeInfos", settings, i).Get<bool>(u"bClearSeqWhenNotUsed") = false;
                }
            }
            Finish(m, action);
        }
        if (!branch)
            throw ScriptError("a ride without animations");
        PlayChild(m, engine, *branch, u"RideCenter", kPlainStep, true);
        SetPawnState(m, person, kRides, true, nullptr);
        Field<Vector>(m, state, u"PawnLocation") = Field<Vector>(m, person, u"Location");
        Field<Vector>(m, state, u"PawnVelocity") = {};
    }

    void TickRide(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BE1650
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        ScriptObject& person = *who.person;
        const char16_t* to = u"RideCenter";
        if (Flag(m, state, u"bEnableDodging")) // the player leans to a side
            if (ScriptObject* player = As(m, Thing(m, person, u"Controller"), u"Engine.PlayerController"))
                if (ScriptObject* input = Thing(m, *player, u"PlayerInput"))
                {
                    const float side = Real(m, *input, u"RawJoyRight");
                    to = side > 0.5f ? u"RideRight" : side < -0.5f ? u"RideLeft" : to;
                }
        if (ScriptObject* branch = Rides(m, *who.stage))
        {
            if (const int32_t child = ChildNamed(m, *branch, Named(m, to), false); child != -1 && ShownChild(m, *branch) != child)
                PlayOnBranch(m, engine, *branch, child, kPlainStep, true, false, false);
            if (!Thing(m, state, u"SeqInterp"))
                FindFilm(m, engine, state, person);
            Lean(m, engine, state, seconds);
        }
        const float one = double(seconds) > kTiny ? 1.0f / seconds : 0.0f;
        const Vector& now = Field<Vector>(m, person, u"Location");
        Vector &before = Field<Vector>(m, state, u"PawnLocation"), &velocity = Field<Vector>(m, state, u"PawnVelocity");
        velocity = { one * (now.x - before.x), one * (now.y - before.y), one * (now.z - before.z) };
        before = now;
        if (Flag(m, state, u"bEnableDamage"))
            HitsSomething(m, engine, state, person, velocity, seconds);
    }

    void LeaveRide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE1EA8
    {
        ScriptObject& stage = StageOf(m, state);
        if (ScriptObject* action = ActionOf(m, stage))
            Finish(m, action);
        if (Flag(m, state, u"bLeaveTrain"))
        {
            const Whose who = WhoseIs(m, state);
            if (!who)
                throw ScriptError("nobody gets off a ride");
            ScriptObject& person = *who.person;
            if (ScriptObject* branch = Rides(m, stage))
                for (int32_t i = 0; i < Children(m, *branch).Count(); i++)
                    TakeSequences(m, engine, *branch, i);
            Flag(m, person, u"bCollideWorld") = Flag(m, person, u"bBlockActors") = true;
            Thing(m, person, u"CollisionComponent") = Thing(m, person, u"CylinderComponent");
            SetPhysics(m, engine, person, kFalling);
            SetPawnState(m, person, kRides, false, nullptr);
        }
        for (const char16_t* name : { u"LastHitVolume", u"SeqInterp", u"InterpGroupInst", u"InterpActor" })
            Thing(m, state, name) = nullptr;
        if (!Thing(m, state, u"DamageAction"))
            return;
        ForgetHarm(m, state);
        ScriptObject* const branch = HarmBelow(m, state); // 82BE1490
        if (branch && IsCalled(m, *branch, ShownChild(m, *branch), u"OnRide"))
            if (ScriptObject* below = StageOn(m, *branch))
                FadeAbove(m, *below);
    }

    void RideHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BE21D0
    {
        if (!(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Damage")) || !IsCalled(m, branch, ChildOf(m, branch, node), u"OnRide"))
            return;
        ForgetHarm(m, state);
        FadeAbove(m, stage);
    }

    bool RideTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // the beginning of 82BE2030
    {
        if (!action)
            throw ScriptError("somebody on a ride is asked to do nothing");
        if (Is(m, *action, u"SHGame.PawnActionRideLeave"))
        {
            Flag(m, state, u"bLeaveTrain") = true;
            Finish(m, action);
            return false;
        }
        if (!Is(m, *action, u"SHGame.PawnActionDamage"))
            return false;
        // Only what hangs from the roof hurts, and that is shown on another stage.
        ScriptObject* const kind = Inside(m, *action, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_DamageType");
        ScriptObject* const branch = kind && As(m, m.DefaultObject(kind), u"SHGame.SHDamageType_Stalactite") ? HarmBelow(m, state) : nullptr;
        const int32_t child = branch ? ChildNamed(m, *branch, Named(m, u"OnRide"), false) : -1;
        if (child == -1)
        {
            Finish(m, action);
            return true;
        }
        PlayOnBranch(m, engine, *branch, child, kSoon, true, false, false);
        ForgetHarm(m, state);
        Thing(m, state, u"DamageAction") = action;
        return true;
    }
}
