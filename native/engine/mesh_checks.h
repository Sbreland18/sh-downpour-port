#pragma once
// Lines, moving boxes and boxes at rest against the triangles of a mesh and against the few simple bodies made for it.

#include "fields.h"

#include <span>

namespace Native
{
    // What a line or a moving box from a start to an end meets first.
    struct ShapeHit
    {
        float time = 1.0f; // 0 start, 1 end; more than 1 for what is just behind the end
        Vector normal;
        int32_t material = -1; // of the triangle
        bool inside = false;   // a box that starts in one of the bodies
        Vector place;          // where a line through bodies is then
    };

    // The part of a matrix that turns normals: 823D2450
    Matrix NormalMatrix(const Matrix& m);
    // 8272A8E8: takes the lengths of the axes out of a matrix. Axes with next to no length stay, and count as 0.
    Vector TakeScale(Matrix& m);

    // The triangles, which `world` puts in their place. `determinant` tells whether it mirrors them. `any`: the first that is found will do.
    // `seen`: which pieces of a mesh that can shatter are still there, 825C9CD0, 825C9F10 and 825CA398.
    // An empty `extent` is a line without a width. The normal is the world's.
    bool TrianglesOnLine(const MeshShape& mesh, const Matrix& world, float determinant, const Vector& start, const Vector& end, const Vector& extent, bool any, ShapeHit& hit, std::span<const uint8_t> seen = {});
    // Whether a box touches a triangle, and the shortest way out.
    bool TrianglesInBox(const MeshShape& mesh, const Matrix& world, float determinant, const Vector& centre, const Vector& extent, Vector& place, Vector& normal, int32_t& material, std::span<const uint8_t> seen = {});

    // The same for a part of the ground, which is in its place already.
    bool GroundOnLine(const GroundPart& part, const Vector& start, const Vector& end, const Vector& extent, bool any, ShapeHit& hit);
    bool GroundInBox(const GroundPart& part, const Vector& centre, const Vector& extent, Vector& place, Vector& normal);
    // 82912908: which of its layers counts most at a place, seen from the part's corner. Null: none.
    const Ground::Layer* LayerAt(const GroundPart& part, const Vector& place);

    bool LineToBall(const Vector& centre, float radius, const Vector& start, const Vector& end, ShapeHit& hit); // 827829E8, for a line without a width

    // 82350D58: a line through a box around the middle, given by half its sizes
    bool LineThroughBox(const Vector& half, const Vector& start, const Vector& end, ShapeHit& hit);

    // 8277E9D0, 8277F760: a few bodies (an Object.KAggregateGeom).
    bool BodiesOnLine(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale, const Vector& start, const Vector& end, const Vector& extent, bool any, ShapeHit& hit);
    bool BodiesInBox(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale, const Vector& centre, const Vector& extent, Vector& place, Vector& normal);
}
