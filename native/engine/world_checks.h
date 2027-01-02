#pragma once
// What is where in the world: lines that stop at the first thing in their way, places that are free or not, and the size of actors.

#include "fields.h"

#include <optional>
#include <vector>

namespace Native
{
    // What a line looks for and how, as the scripts' and the engine's numbers have it.
    enum TraceFlags : uint32_t
    {
        kTracePawns = 0x1,
        kTraceMovers = 0x2,
        kTraceLevel = 0x4,
        kTraceVolumes = 0x8,
        kTraceOthers = 0x10,
        kTraceOnlyProjActor = 0x20,    // only what stops a projectile
        kTraceBlocking = 0x40,         // only what stops the source
        kTraceLevelGeometry = 0x80,
        kTraceShadowCast = 0x100,
        kTraceStopAtAnyHit = 0x200,
        kTraceMaterial = 0x800,
        kTraceTerrain = 0x2000,
        kTracePhysicsVolumes = 0x8000,
        kTraceComplex = 0x20000,       // triangles instead of a mesh's simple shape
        kTraceExactTime = 0x80000,     // not a little before the surface
        kTraceIgnoreDestruction = 0x100000,
        kTraceMapCylinders = 0x200000, // the title's own
    };

    struct LineHit
    {
        ScriptObject* actor = nullptr;
        Vector location, normal;
        float time = 1.0f; // 0 start, 1 end
        int32_t item = -1, level = -1;
        ScriptObject *material = nullptr, *phys_material = nullptr, *component = nullptr;
        ScriptObject* own = nullptr; // the component of the actor that asks, if that was asked for
        ScriptName bone;
        bool inside = false; // it starts in a mesh's simple shape
    };

    // 825FB318: the first thing in the way. `source` and what belongs to it do not count. With kTraceShadowCast only what casts a shadow in
    // that light counts, and only `actor` is certain to be right.
    LineHit WorldLine(ScriptMachine& m, EngineState& state, ScriptObject* source, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, ScriptObject* light = nullptr);
    // 825FB420: all that is along the way, the nearest first, 64 at most.
    std::vector<LineHit> WorldHits(ScriptMachine& m, EngineState& state, ScriptObject* source, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags);
    // 82C217D0: the first of these that stops somebody, or whatever else there is; none if nobody does
    std::optional<LineHit> FirstInWay(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags);
    // 82B0D848: whether nothing of the building is between the eyes and a place at `what`
    bool Sees(ScriptMachine& m, EngineState& state, ScriptObject& who, const Vector& from, ScriptObject* what, const Vector& place, uint32_t flags);
    std::vector<ScriptObject*> ComponentsIn(EngineState& state, const Box& box); // whose box shares a point with this one
    std::vector<ScriptObject*> ComponentsAround(ScriptMachine& m, EngineState& state, const Vector& centre, float radius); // 8267B190: whose box is that near
    // 8267AC00: the actors with a component whose box is that near, the last found first
    std::vector<ScriptObject*> ActorsAround(ScriptMachine& m, EngineState& state, const Vector& centre, float radius);
    // The same when it is not asked for boxes, 82679148: the actors with a component whose middle is that near. An Engine.StaticMeshCollectionActor is in the
    // original's list once for each of its meshes (82747140), which makes no difference to who looks through it.
    std::vector<ScriptObject*> ActorsNear(ScriptMachine& m, EngineState& state, const Vector& centre, float radius);
    // 825FB018: something at a place. A `hit` without an actor if it is free.
    LineHit WorldPlace(ScriptMachine& m, EngineState& state, const Vector& centre, const Vector& extent, uint32_t flags);
    std::vector<LineHit> WorldPlaces(ScriptMachine& m, EngineState& state, const Vector& centre, const Vector& extent, uint32_t flags); // all of them
    // Function 28 of the original's tree, 8267AD68: what an actor would share a place with if it were at `at`.
    std::vector<LineHit> WorldOverlaps(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at, uint32_t flags);
    // Function 424 of an actor, 824A6E80: whether it shares a place with another. `theirs` and `own` are the components to look at, or null for all.
    // `shift`: how far the actor would be from where it is.
    bool ActorsOverlap(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other, LineHit& hit, ScriptObject* theirs, ScriptObject* own, const Vector& shift);

    std::optional<LineHit> FirstBlocker(ScriptMachine& m, EngineState& state, const Vector& from, const Vector& to, const Vector& extent); // 82A02428: what stops everybody, other than a thing to pick up
    bool Pushes(ScriptMachine& m, ScriptObject& actor);                                               // 824D5650: whether it pushes others out of its way
    bool Stops(ScriptMachine& m, EngineState& state, ScriptObject& a, ScriptObject& b, ScriptObject* component); // 824A88A8: whether `b`, met at `component`, stops `a`
    bool Ignores(ScriptMachine& m, EngineState& state, ScriptObject& a, ScriptObject& other);                          // function 368: whether `other` is never in the way of `a`
    bool StandsOn(ScriptMachine& m, ScriptObject* actor, const ScriptObject* base);                    // itself, or through others

    // One component alone. False if the line passes it.
    bool ComponentLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit);
    bool ActorLine(ScriptMachine& m, const EngineState& state, ScriptObject& actor, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit); // 824AB6D0: the first of its components that it meets
    ScriptObject* MaterialOfMesh(ScriptMachine& m, const EngineState& state, ScriptObject& component, int32_t part); // function 632 of an Engine.StaticMeshComponent: 82745858
    // Whether a box touches a component. `hit` gets the place where it would not, the direction to there and what it touches.
    bool ComponentOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, uint32_t flags, LineHit* hit = nullptr);

    // 824A5F48 and its versions for pawns and the marks of the ways
    void BoundingCylinder(ScriptMachine& m, ScriptObject& actor, float& radius, float& height);
    Box BoundsOf(ScriptMachine& m, ScriptObject& component); // where a component is, as it keeps it
    void ActorBox(ScriptMachine& m, ScriptObject& actor, Vector& low, Vector& high); // 824A6B10: around all its components that collide; a point at 0 if there are none
    Vector ActorExtent(ScriptMachine& m, ScriptObject& actor); // 824A5EB0

    // The rest of the title's movement: numbers for MoveActor.
    enum MoveFlags : uint32_t
    {
        kMoveWithoutBase = 0x1,   // what it stands on is not in its way
        kMoveRegardless = 0x2,    // what it carries may stay behind
        kMoveForMaterial = 0x4,
        kMoveCarried = 0x8,       // along with others on the same base
        kMoveTrial = 0x10,        // only to see how far it comes: nobody hears of it. 82C1C3E8 with r8
    };
    // 825F8CD8: goes as far as nothing is in the way. `hit` gets what was. False if it does not go at all.
    bool MoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way, const Rotator& to, uint32_t flags, LineHit& hit);
    bool PutActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& to, bool anywhere, bool carried); // 825F88E8
    bool SlideActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way);                            // 82689D00, MoveSmooth

    void CheckInWorld(ScriptMachine& m, EngineState& state, ScriptObject& actor); // 824A6C70: what falls below the level or leaves the world hears of it
    void AlongTwoWalls(const Vector& direction, Vector& way, const Vector& normal, const Vector& first, float time);           // 826722B0

    // placing.cpp
    bool TryPlace(ScriptMachine& m, EngineState& state, ScriptObject& actor, Vector to, bool anywhere); // the same as a trial: only its place and its volume are others then
    // 825FDF98: the volume whose gravity and fluid count at a place, and for an actor there
    ScriptObject& VolumeAt(ScriptMachine& m, EngineState& state, const Vector& at);
    ScriptObject& VolumeOfActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at);
    bool FindSpot(ScriptMachine& m, EngineState& state, const Vector& extent, Vector& place, bool complex); // 825F8528: a free place close by
    // 825FA338: pushes others away. True if something does not let the actor be there, and then it is back. `touch`: touches what it can share a place with.
    bool Encroaches(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& at, const Rotator& turned, bool touch);
    bool BeginTouch(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other, ScriptObject* component, const Vector& at, const Vector& normal); // 824A7B58
    void EndTouches(ScriptMachine& m, EngineState& state, ScriptObject& actor); // 824A62F8: with those that it no longer shares a place with
}
