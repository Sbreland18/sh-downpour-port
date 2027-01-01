#pragma once
// Counts how much of a box can be seen behind what is already in the picture (the occlusion queries of 82839EB0). The graphics card answers a picture or two later.

#include "drawn_flares.h"
#include "rhi.h"

#include <memory>
#include <optional>
#include <string>

namespace Native::Scene
{
    class BoxCounter
    {
    public:
        explicit BoxCounter(Rhi::Device& device) : m_device(device) {}
        // Into pictures of these formats, which stay as they are
        bool Count(const ScriptObject& whose, const FlareBox& box, const Matrix& onto_screen, Rhi::Format color, Rhi::Format depth, std::string& error);
        std::optional<float> Counted(const ScriptObject& whose) const; // pixels

    private:
        Rhi::Device& m_device;
        std::vector<uint8_t> m_corners, m_pixels;
        std::unique_ptr<Rhi::Pipeline> m_pipeline;
    };
}
