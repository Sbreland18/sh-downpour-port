#pragma once
// What is drawn of a mesh: its corners and triangles as they stand in the game's files, turned into values that a PC's graphics card takes.

#include "engine.h"
#include "fields.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Native::Scene
{
    struct DrawnPart // with one material
    {
        ScriptObject* material = nullptr; // an Engine.MaterialInterface
        int32_t number = 0;               // among the materials that a component can put in its place
        bool throws_shadow = true;
        uint32_t first = 0, triangles = 0;  // in DrawnLevel::order
        uint32_t lowest = 0, highest = 0;   // corners
        uint32_t group = 0;                 // of bones
    };

    struct DrawnLevel // of detail
    {
        uint32_t corners = 0;
        std::vector<Vector> places;
        std::vector<std::array<uint8_t, 4>> along, away; // directions, 0 to 255 for -1 to 1: along the picture's width, and away from the surface; the fourth of `away`
                                                         // says whether the third direction is turned round
        uint32_t picture_sets = 0;
        std::vector<std::array<float, 2>> picture_places; // the sets of a corner, one after the other
        std::vector<std::array<uint8_t, 4>> colors;       // red, green, blue, alpha; empty when the mesh has none
        std::vector<uint16_t> order;                      // three corners for each triangle
        std::vector<DrawnPart> parts;

        // Only of a mesh with bones
        std::vector<std::array<uint8_t, 4>> bones, weights; // up to four of a group move a corner, 0 to 255 for how much
        std::vector<std::vector<uint16_t>> groups;          // which of the mesh's bones the shader has at the same time
        Vector start, size{ 1, 1, 1 };                      // what `places` count from, and in
    };

    struct DrawnMesh
    {
        Vector middle, half;
        float radius = 0;
        int32_t light_set = 0; // LightMapCoordinateIndex: which of a corner's places on pictures are for stored light
        std::vector<DrawnLevel> levels; // the finest first
        std::vector<BoneAtom> to_bones; // the mesh as it was made, as each of its bones sees it (RefBasesInvMatrix)
    };

    // An Engine.StaticMesh from its package. 82743D70. Throws FormatError.
    DrawnMesh ReadDrawnMesh(ScriptMachine& m, const ScriptObject& mesh);

    // An Engine.SkeletalMesh from its package, each part with the mesh's own material. 8271A7A0. Throws FormatError.
    DrawnMesh ReadDrawnSkin(ScriptMachine& m, ScriptObject& mesh);

    float SmallNumber(uint16_t bits); // a number of 16 bits, of which 10 say how much: the largest have no infinity here

    // The light that is stored for a component
    struct StoredLight
    {
        enum Kind : uint8_t { None, OnCorners, Pictures } kind = None;
        std::array<Vector, 3> strength{};                  // of the average color, the direction, and the light without a direction
        std::array<ScriptObject*, 3> pictures{};           // Engine.LightMapTexture2D
        std::array<float, 2> scale{ 1, 1 }, start{};       // from the mesh's second places on a picture to those on these
        std::vector<std::array<uint8_t, 8>> with_direction; // for each corner two colors
        std::vector<std::array<uint8_t, 4>> plain;
    };

    struct ComponentLevel // of an Engine.StaticMeshComponent
    {
        std::vector<ScriptObject*> shadow_pictures, shadow_corners;
        StoredLight light;
        std::vector<std::array<uint8_t, 4>> colors; // instead of the mesh's
    };

    // 82745B30. Empty when the component is not from a package. Throws FormatError.
    std::vector<ComponentLevel> ReadComponentLevels(ScriptMachine& m, const ScriptObject& component);

    // 82911D18: an Engine.TerrainComponent's, as a single level. Throws FormatError.
    std::vector<ComponentLevel> ReadGroundLight(ScriptMachine& m, const ScriptObject& component);
    std::vector<ComponentLevel> ReadWaterLight(ScriptMachine& m, const ScriptObject& component);

    // A part of a level's own walls: an Engine.ModelComponent and its model, both from their packages. Their places are those in the level
    struct DrawnWalls
    {
        DrawnMesh mesh;
        std::vector<ComponentLevel> light; // for each of its parts
    };
    DrawnWalls ReadDrawnWalls(ScriptMachine& m, ScriptObject& component); // Throws FormatError
}
