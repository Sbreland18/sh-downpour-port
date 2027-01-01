#include "drawn_ground.h"

#include "fields.h"

#include <algorithm>

namespace Native::Scene
{
    DrawnGround GroundToDraw(ScriptMachine& m, ScriptObject& component, const GroundPart& part)
    {
        if (!part.ground)
            throw FormatError("a part of ground that is not there");
        const Ground& all = *part.ground;
        ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, component, u"Outer"));
        if (!actor)
            throw FormatError("a part of no ground");
        const int32_t width = Field<int32_t>(m, component, u"TrueSectionSizeX"), height = Field<int32_t>(m, component, u"TrueSectionSizeY"), together = all.detail;
        if (width <= 0 || height <= 0 || width > 255 || height > 255 || together <= 0 || all.width <= 0 || all.height <= 0
            || all.heights.size() < size_t(all.width) * size_t(all.height) || all.places.size() < size_t(all.width) * size_t(all.height))
            throw FormatError("a part of ground of a size that cannot be");
        const auto at = [&](int32_t x, int32_t y) { return size_t(std::clamp(y, 0, all.height - 1)) * size_t(all.width) + size_t(std::clamp(x, 0, all.width - 1)); };
        DrawnGround drawn;
        const Vector& scale = Field<Vector>(m, *actor, u"DrawScale3D");
        drawn.steep[0] = scale.z / scale.x, drawn.steep[1] = scale.z / scale.y;
        const bool melts = Field<bool>(m, *actor, u"bMorphingEnabled");
        for (int32_t y = 0; y <= height; y++) // 8291C880
        {
            for (int32_t x = 0; x <= width; x++)
            {
                const int32_t ax = part.x + x, ay = part.y + y;
                const auto slope = [&](size_t more, size_t less, float by) { return float(int16_t((float(all.heights[more]) - float(all.heights[less])) * by * 0.5f)); };
                const uint16_t here = all.heights[at(ax, ay)];
                drawn.places.push_back({ float(x), float(y), float(here & 255), float(here >> 8) });
                drawn.slopes.push_back({ slope(at(ax + 1, ay), at(ax - 1, ay), drawn.steep[0]), slope(at(ax, ay + 1), at(ax, ay - 1), drawn.steep[1]) });
                if (!melts)
                    continue;
                int32_t steps = 0, across = 0, down = 0;
                for (int32_t far_apart = together; far_apart > 0; far_apart /= 2)
                    across += ax % far_apart != 0, down += ay % far_apart != 0;
                steps = std::max(across, down);
                int32_t melted = here;
                if (steps > 0)
                {
                    const int32_t grid = together / steps, half = together / (steps * 2); // not powers of two, as in the original
                    const int32_t dx = ax % grid ? half : 0, dy = ay % grid ? half : 0;
                    melted = (int32_t(all.heights[at(ax - dx, ay - dy)]) + int32_t(all.heights[at(ax + dx, ay + dy)])) / 2;
                }
                drawn.coarser.push_back({ float(steps), 0, float(melted & 255), float(melted >> 8) });
            }
        }
        for (int32_t y = 0; y < height; y++) // 82922C38
        {
            for (int32_t x = 0; x < width; x++)
            {
                if (all.places[at(part.x + x / together * together, part.y + y / together * together)] & 1)
                    continue; // a hole, of all that have it together
                const uint16_t first = uint16_t(y * (width + 1) + x), aside = uint16_t(first + 1), below = uint16_t(first + width + 1), across = uint16_t(below + 1);
                if (all.places[at(part.x + x, part.y + y)] & 2)
                    drawn.order.insert(drawn.order.end(), { first, below, aside, aside, below, across });
                else
                    drawn.order.insert(drawn.order.end(), { first, below, across, first, across, aside });
            }
        }
        for (size_t i = 0; i < all.layers.size() && i < 64; i++) // 8291DDF8
        {
            const Ground::Layer& layer = all.layers[i];
            bool there = false;
            for (int32_t y = 0; y <= height && !there; y++)
                for (int32_t x = 0; x <= width && !there; x++)
                    there = layer.weights.at(size_t(std::min(part.y + y, all.height - 1)) * size_t(layer.width) + size_t(std::min(part.x + x, all.width - 1))) != 0;
            drawn.covered |= uint64_t(there) << i;
        }
        drawn.whole[0] = float(all.width), drawn.whole[1] = float(all.height);
        drawn.start[0] = float(part.x), drawn.start[1] = float(part.y);
        drawn.far_scale = Field<float>(m, *actor, u"TesselationDistanceScale");
        if (const int32_t fine = Field<int32_t>(m, *actor, u"StaticLightingResolution"); fine > 0)
        {
            const int32_t more = std::max(4 / fine, 1); // around it on the picture
            const float across = float(width + more * 2) * float(fine) + 1, down = float(height + more * 2) * float(fine) + 1;
            drawn.on_light = { float(fine) / across, float(fine) / down, float(more) * (float(fine) / down), float(more) * (float(fine) / across) };
        }
        if (Field<bool>(m, *actor, u"bUseWorldOriginTextureUVs"))
        {
            const Vector& place = Field<Vector>(m, *actor, u"Location");
            drawn.shift = { place.x / scale.x, place.y / scale.y, 0 };
        }
        return drawn;
    }

    void FillGround(const CompiledShader& shader, Constants& values, const DrawnGround& ground, const Matrix& to_eye)
    {
        static constexpr float kFar[20] = { 0, -1, 0, 0, 16384, 16384, 0, 0, 8192, 8192, 0, 0, 4096, 4096, 0, 0, 0, 4096, 0, 0 }; // 821A0518
        const auto put = [&](const char* name, const auto& value) { values.Put(shader.FindForShape(name), &value, sizeof(value)); };
        put("LocalToView", to_eye);
        put("TerrainLightmapCoordinateScaleBias", ground.on_light);
        put("TessellationInterpolation", 1.0f);
        put("InvMaxTesselationLevel_ZScale", Color{ 1, 1.0f / 128, ground.steep[0], ground.steep[1] });
        put("InvTerrainSize_SectionBase", Color{ 1 / ground.whole[0], 1 / ground.whole[1], ground.start[0], ground.start[1] });
        put("TessellationDistanceScale", Color{ ground.far_scale, 0, 0, 0 });
        put("TessInterpDistanceValues", kFar);
        put("TerrainLayerCoordinateOffset", ground.shift);
    }
}
