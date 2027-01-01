#pragma once
// Small pictures that effects throw out (Engine.ParticleSpriteEmitter) as they are drawn: four corners for each, in one place, which a shader draws apart.

#include "fields.h"
#include "particles.h"
#include "shader_values.h"
#include "vector_math.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Native::Scene
{
    struct ParticleCorner
    {
        Vector place, old_place, size;
        float turned = 0;
        Color color{};
        // Where it is on its picture, or on two of its parts: in the first part, in the second; how much there is of the second, nothing, and which corner it is
        std::array<float, 8> on_picture{};
        Color parameters{ 1, 1, 1, 1 }; // for its material
    };
    static_assert(sizeof(ParticleCorner) == 104);

    // How they stand: towards the eye, or along axes of the world or of their effect
    struct ParticleStand
    {
        enum Shape : uint8_t { Square, Rectangle, AlongTheWay, FacingAxis }; // EParticleScreenAlignment
        uint8_t shape = Square;
        uint8_t lock = 0; // EParticleAxisLock: 1 to 6 X, Y, Z, -X, -Y, -Z that they face; 7 to 9 X, Y, Z that they turn around
        Vector up, right; // of a lock
        uint8_t normals = 0; // EEmitterNormalsMode: towards the eye, away from a point, away from an axis through it
        Vector centre, axis;
    };

    struct DrawnParticles
    {
        std::vector<ParticleCorner> corners;
        std::vector<uint16_t> order; // three corners for each triangle
        bool parts_of_picture = false, strips = false; // strips: of beams or trails
        ParticleStand stand;
        Matrix world; // from their own space
    };

    struct ParticleEye // who looks
    {
        Vector place, ahead;
    };

    Vector SizeOfEffect(ScriptMachine& m, ScriptObject& effect); // 8286DC18: its own, and its actor's

    // 8286DC18, 828C62E8, 828C7308. None of them: there is nothing to see. It remembers where a circling particle was drawn. `mixes`: what is behind them
    // matters for the color, so that the far ones come first if the effect asks for it
    DrawnParticles ReadDrawnParticles(ScriptMachine& m, Emitter& emitter, const ParticleEye& eye, bool mixes);

    struct ParticleLook
    {
        Vector scale;
        uint8_t shape = ParticleStand::Square;
        bool own = false; // in the space of their effect
        Matrix place;     // the effect's
        int32_t circles = -1; // which of a particle's circles counts, or none
        bool parts_of_picture = false;
        int32_t across = 1, down = 1; // how many parts a picture has
        bool has_parameters = false;
    };
    // 828C62E8, 828C7308: four corners for each, in this order
    std::vector<ParticleCorner> CornersOfParticles(std::vector<Particle>& particles, std::span<const uint16_t> order, const ParticleLook& look);

    // 828C5C40: the order to draw them in, as numbers in `particles`. `space`: theirs, or null when it is the world's
    std::vector<uint16_t> OrderOfParticles(const std::vector<Particle>& particles, int32_t mode, const Matrix* space, const ParticleEye& eye);

    // 828DA628: the directions up and to the right of pictures that are locked to an axis of `space`. `own`: that is their effect's
    void LockParticles(ParticleStand& stand, const Matrix& space, bool own);

    // One that is a whole mesh: where it stands, and what its material hears of it
    struct MeshParticle
    {
        Matrix place; // in the world
        Color color{}, part{}, next_part{}; // `part`, `next_part`: where the parts of the picture begin, as parts of the whole
        Color part_size{}; // nothing if the picture has no parts. 828CB530
        Color parameters{ 1, 1, 1, 1 };
    };
    struct MeshParticleLook : ParticleLook
    {
        bool turns = false;          // they have angles of their own, in place of the one that a small picture has
        bool scaled_picture = false; // the picture's size is that of one part
    };
    // 828C8C90, in the order in which it draws them. `shape` counts only when it is FacingAxis: then their front looks to the eye
    std::vector<MeshParticle> PlacesOfMeshes(const std::vector<Particle>& particles, size_t count, const MeshParticleLook& look, const Vector& eye);
    std::vector<MeshParticle> ReadMeshParticles(ScriptMachine& m, Emitter& emitter, const Vector& eye);

    // 82899D68. `world` counts from the eye, a stand's middle does not. `right` and `up`: the eye's
    void FillParticles(const CompiledShader& corners, Constants& values, const ParticleStand& stand, const Matrix& world, const Vector& eye, const Vector& right, const Vector& up);
}
