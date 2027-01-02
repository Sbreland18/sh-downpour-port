#pragma once
// Particles that are lines (Engine.ParticleModuleTypeDataBeam2) or points of a trail (Engine.ParticleModuleTypeDataRibbon) as they are drawn: strips of triangles.

#include "drawn_particles.h"

namespace Native::Scene
{
    // Each strip has two corners at every place: one on each side. Every further corner makes a triangle with the two before it.
    struct Strips
    {
        std::vector<ParticleCorner> corners;
        std::vector<size_t> ends; // of each strip, in `corners`
        void End() { ends.push_back(corners.size()); }
    };

    struct Onlooker // who looks: where from, and what stands in for a strip's width where that cannot be found
    {
        Vector place, beside;
    };

    struct BeamLook
    {
        float width = 1;             // the effect's size along X
        Matrix place;                // the effect's
        int32_t sheets = 1;          // each turned a little further around the beam
        int32_t up_step = 0;         // 0: finds its side at every place, 1: once for all beams
        int32_t points = 0;          // how many places between the ends its bend has
        float tile_distance = 0;     // after how much its picture is repeated, or 0
        bool tapers = false;
        // Only of those that tremble
        bool trembles = false;
        bool source_known = false, target_known = false; // the ways it leaves and arrives
        bool glides = false, end_trembles = false, scales = false;
        int32_t frequency = 1, sections = 1;
        float range = 1, strength = 1, tension = 0;
        Vector speed;
        float lock_time = 0, lock_radius = 0;
    };
    // 828CE680, 828CF480, 828D2A88. What trembles moves on towards its next place
    Strips CornersOfBeams(std::vector<Particle>& particles, const BeamLook& look, const Onlooker& eye);

    struct TrailLook
    {
        float width = 1;
        float step = 0, bend = 0; // how far apart places are, and how many there are more where it bends
        bool tiles = false;       // its picture is repeated
        bool faces = true;        // the eye. Otherwise it stands as the points do
        bool has_parameters = false;
    };
    // 82893C80: how many places there are from each point to the next. True if there is enough to see
    bool CountTrail(std::vector<Particle>& particles, const TrailLook& look);
    Strips CornersOfTrail(const std::vector<Particle>& particles, const TrailLook& look, const Onlooker& eye); // 828D71D0

    struct OlderTrailLook // Engine.ParticleModuleTypeDataTrail2
    {
        float width = 1;
        int32_t steps = 1;     // from each point to the next
        int32_t strength = 25; // how far its bends swing out
        bool begins_at_start = false; // not where the effect is
        Vector from, ahead;    // where the effect is, and its X axis
    };
    Strips CornersOfOlderTrail(const std::vector<Particle>& particles, const OlderTrailLook& look, const Onlooker& eye); // 828D5290

    std::vector<uint16_t> TrianglesOf(const Strips& strips); // three corners for each, all with the same side to the front

    bool IsBeamOrTrail(const Emitter& emitter);
    DrawnParticles ReadDrawnBeams(ScriptMachine& m, EngineState& state, Emitter& emitter, const Onlooker& eye); // 828684D0, 828942E8
}
