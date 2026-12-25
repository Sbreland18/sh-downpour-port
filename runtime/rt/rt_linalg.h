#pragma once
// Shader Model 6.10 LinAlg (CLAUDE.md §5.4 "Cross-Vendor Neural Rendering"; docs/phase5-rt.md
// "SM 6.10 LinAlg"): the check the LinAlg-based neural features (Neural Texture
// Compression) stand on. Once, at the first ray-traced frame:
//   1. a small network layer (16x16 half-precision matrix times a vector, plus a bias, then
//      ReLU: the building block of such networks) is compiled for cs_6_10 with the pinned DXC 1.10,
//      whatever the GPU, so the compiler path is proven and its size logged;
//   2. where the GPU reports SM 6.10 and a LinAlg tier (Rhi::RenderCaps::Neural) it is run on
//      known weights and its 16 outputs read back and compared with the same layer computed
//      here (half precision: within 2%); else the log says why it cannot run.
// Ready() is true only after the comparison passes: the neural features gate on it.
//
// Debug marker: "SM 6.10 LinAlg: self-test".

#include "rhi.h"

#include <cstdint>
#include <memory>

class LinAlgCheck
{
public:
    // Starts the check (once), then picks up its read-back on later calls.
    void Update(Rhi::Device& device);
    bool Ready() const { return m_state == State::Passed; }
    // The reference layer (also run by the unit test): y = max(W x + b, 0) for the check's
    // weights, in float.
    static void Reference(float (&y)[16]);
    static void Weights(uint16_t (&halves)[16 * 16 + 16]); // W row-major, then b; IEEE half

private:
    enum class State : uint8_t { NotStarted, Waiting, Passed, Failed, Unavailable } m_state = State::NotStarted;
    std::unique_ptr<Rhi::ComputePipeline> m_pipeline;
    std::unique_ptr<Rhi::Buffer> m_weights;
    std::unique_ptr<Rhi::Texture> m_output;
    uint64_t m_ticket = 0;
};
