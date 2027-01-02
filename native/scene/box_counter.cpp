#include "box_counter.h"

namespace Native::Scene
{
    bool BoxCounter::Count(const ScriptObject& whose, const FlareBox& box, const Matrix& onto_screen, Rhi::Format color, Rhi::Format depth, std::string& error)
    {
        if (!m_pipeline)
        {
            constexpr const char* kCorners = "float4 main(float4 place : TEXCOORD0) : SV_Position { return place; }";
            constexpr const char* kPixels = "float4 main() : SV_Target0 { return 0; }";
            if (!m_device.CompileShader(kCorners, false, m_corners, error) || !m_device.CompileShader(kPixels, true, m_pixels, error))
                return false;
            Rhi::PipelineDesc desc;
            desc.vertex_shader = &m_corners, desc.pixel_shader = &m_pixels;
            desc.elements = { { 0, Rhi::Format::R32G32B32A32_FLOAT, 0, 0 } };
            desc.color_format = color, desc.depth_format = depth, desc.write_mask = 0;
            desc.cull = Rhi::CullMode::Back;
            desc.depth_test = true, desc.depth_func = Rhi::CompareFunc::GreaterEqual;
            m_pipeline = m_device.CreatePipeline(desc);
            if (!m_pipeline)
                return error = "a pipeline to count pixels could not be made", false;
        }
        std::array<Color, 8> places;
        const std::array<Vector, 8> corners = box.Corners();
        for (size_t i = 0; i < 8; i++)
            for (size_t k = 0; k < 4; k++)
                places[i][k] = corners[i].x * onto_screen.m[0][k] + corners[i].y * onto_screen.m[1][k] + corners[i].z * onto_screen.m[2][k] + onto_screen.m[3][k];
        // From outside each side goes round like the hands of a clock, where X is ahead, Y to the right and Z up
        constexpr uint16_t kOrder[] = { 0, 4, 6, 0, 6, 2, 3, 7, 5, 3, 5, 1, 1, 5, 4, 1, 4, 0, 2, 6, 7, 2, 7, 3, 4, 5, 7, 4, 7, 6, 2, 3, 1, 2, 1, 0 };
        m_device.SetPipeline(*m_pipeline);
        m_device.SetVertexBuffer(0, places.data(), sizeof(places), sizeof(Color));
        m_device.SetIndexBuffer(kOrder, sizeof(kOrder), false);
        m_device.CountPixels(reinterpret_cast<uintptr_t>(&whose));
        m_device.DrawIndexed(uint32_t(std::size(kOrder)));
        return true;
    }

    std::optional<float> BoxCounter::Counted(const ScriptObject& whose) const
    {
        uint64_t pixels = 0;
        return m_device.PixelsCounted(reinterpret_cast<uintptr_t>(&whose), pixels) ? std::optional(float(pixels)) : std::nullopt;
    }
}
