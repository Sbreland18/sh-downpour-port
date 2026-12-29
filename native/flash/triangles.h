#pragma once
// Outlines of straight lines and curves become triangles.

#include "movie.h"

#include <cstdint>
#include <vector>

namespace Native::Flash
{
    struct Mesh
    {
        std::vector<Point> points;
        std::vector<uint32_t> triangles; // three points each
    };
    // What a style of an outline fills, in the outline's own units. `fine`: how far a straight line may be from the curve that it stands for.
    // `first` and `last`: only these edges, for one layer of a shape
    Mesh FillOf(const Outline& outline, int32_t style, float fine, size_t first = 0, size_t last = size_t(-1));
    // The lines of a style, each as wide as it is but never less than `least`
    Mesh LineOf(const Outline& outline, int32_t style, float fine, float least, size_t first = 0, size_t last = size_t(-1));
    // Cuts a mesh along lines from top to bottom (`across`) or from left to right, so that no triangle is on both sides
    void Cut(Mesh& mesh, float at, bool across);
    // Leaves what is in the box
    void Keep(Mesh& mesh, const Box& box);
    double AreaOf(const Mesh& mesh);
}
