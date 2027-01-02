#pragma once
// Many copies of one mesh that are one component (Engine.FoliageComponent): the splashes of rain on the ground.

#include "drawn_meshes.h"
#include "shader_values.h"

#include <functional>
#include <optional>

namespace Native::Scene
{
    struct CopyCorner // what the mesh says of it, and what its copy does
    {
        Vector place;
        Color along{}, away{}; // 0 to 255 for -1 to 1
        std::array<std::array<float, 2>, 4> on_picture{};
        Vector at, x, y, z; // the copy's place from the eye, and its axes, as long as it is large
        Vector own;         // for its material
    };
    static_assert(sizeof(CopyCorner) == 136);

    struct Copy
    {
        Vector at, x, y, z, own;
    };

    // 828DFB10, 828F3AA8: those that are near enough, and in view as `sees` says of a ball. Nothing when there is only one: the original never draws one alone
    std::vector<Copy> ReadCopies(ScriptMachine& m, ScriptObject& component, const Vector& middle_of_mesh, float radius_of_mesh, const Vector& eye, const std::function<bool(const Vector&, float)>& sees);

    // One after the other, as far as their corners have numbers of 16 bits: `from` is where the next ones begin
    struct DrawnCopies
    {
        std::vector<CopyCorner> corners;
        std::vector<uint16_t> order;
        size_t next = 0;
    };
    DrawnCopies CornersOfCopies(const DrawnLevel& mesh, const std::vector<Copy>& copies, size_t from);
}
