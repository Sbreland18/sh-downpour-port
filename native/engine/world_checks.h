#pragma once
// What is where in the world: lines that stop at the first thing in their way, places that are free or not, and the size of actors.

#include "fields.h"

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
        ScriptName bone;
        bool inside = false; // it starts in a mesh's simple shape
    };

    // 825FB318: the first thing in the way. `source` and what belongs to it do not count.
    LineHit WorldLine(ScriptMachine& m, EngineState& state, ScriptObject* source, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags);
    // One component alone. False if the line passes it.
    bool ComponentLine(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& start, const Vector& end, const Vector& extent, uint32_t flags, LineHit& hit);
    // Whether a box touches a component. `hit` gets the place where it would not, the direction to there and what it touches; not from a cylinder so far.
    bool ComponentOverlaps(ScriptMachine& m, const EngineState& state, ScriptObject& component, const Vector& centre, const Vector& extent, uint32_t flags, LineHit* hit = nullptr);
    // 824A6390, as far as nothing is there
    void RefuseTouching(ScriptMachine& m, EngineState& state, ScriptObject& actor);

    // 824A5F48 and its versions for pawns and the marks of the ways
    void BoundingCylinder(ScriptMachine& m, ScriptObject& actor, float& radius, float& height);
    Vector ActorExtent(ScriptMachine& m, ScriptObject& actor); // 824A5EB0
}
