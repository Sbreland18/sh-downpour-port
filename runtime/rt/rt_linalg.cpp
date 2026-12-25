// Shader Model 6.10 LinAlg check (see rt_linalg.h).

#include "rt_linalg.h"

#include "log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    // The check's layer: weights W (row-major, 16 halves a row: 32-byte stride) at 0, the bias
    // b at 512, in buffers[0]; its 16 outputs as four float4 texels of u0.
    constexpr char kLayerShader[] = R"HLSL(
#include <dx/linalg.h>
ByteAddressBuffer g_Weights : register(t1);
RWTexture2D<float4> g_Output : register(u0);
[numthreads(1, 1, 1)]
void main()
{
    using namespace dx::linalg;
    using Layer = Matrix<ComponentType::F16, 16, 16, MatrixUse::A, MatrixScope::Thread>;
    vector<half, 16> x;
    for (uint i = 0; i < 16; i++)
        x[i] = half(i + 1) / half(16);
    const Layer w = Layer::Load<MatrixLayout::RowMajor>(g_Weights, 0, 16 * 2);
    const VectorRef<ComponentType::F16, 16> b = {g_Weights, 512};
    const vector<half, 16> y = max(MultiplyAdd<half>(w, x, b), half(0));
    for (uint k = 0; k < 4; k++)
        g_Output[uint2(k, 0)] = float4(y[4 * k], y[4 * k + 1], y[4 * k + 2], y[4 * k + 3]);
}
)HLSL";

    float W(int r, int c) { return float((r * 7 + c * 3) % 11 - 5) / 16.0f; }
    float B(int r) { return float(r % 5 - 2) / 8.0f; }
    float X(int c) { return float(c + 1) / 16.0f; }

    // float to IEEE half, for the check's values (normal numbers and zero; round to nearest).
    uint16_t Half(float f)
    {
        uint32_t u;
        std::memcpy(&u, &f, 4);
        const uint32_t sign = (u >> 16) & 0x8000u;
        const int32_t exponent = int32_t((u >> 23) & 0xFF) - 127 + 15;
        uint32_t mantissa = u & 0x7FFFFFu;
        if ((u & 0x7FFFFFFFu) == 0 || exponent <= 0)
            return uint16_t(sign);
        mantissa += 0x1000u; // round
        if (mantissa & 0x800000u)
            return uint16_t(sign | uint32_t(exponent + 1) << 10);
        return uint16_t(sign | uint32_t(exponent) << 10 | mantissa >> 13);
    }
}

void LinAlgCheck::Weights(uint16_t (&halves)[16 * 16 + 16])
{
    for (int r = 0; r < 16; r++)
    {
        for (int c = 0; c < 16; c++)
            halves[r * 16 + c] = Half(W(r, c));
        halves[256 + r] = Half(B(r));
    }
}

void LinAlgCheck::Reference(float (&y)[16])
{
    for (int r = 0; r < 16; r++)
    {
        float sum = B(r);
        for (int c = 0; c < 16; c++)
            sum += W(r, c) * X(c);
        y[r] = std::max(sum, 0.0f);
    }
}

void LinAlgCheck::Update(Rhi::Device& device)
{
    if (m_state == State::NotStarted)
    {
        m_state = State::Unavailable;
        const Rhi::RenderCaps caps = device.Capabilities();
        std::string error;
        size_t dxil = 0;
        m_pipeline = device.CreateLinAlgComputePipeline(kLayerShader, "SM 6.10 LinAlg: self-test", error, &dxil);
        if (dxil == 0)
        {
            LOG_RT(WARN, "SM 6.10 LinAlg: the test layer was not compiled (on D3D12 it needs the pinned DXC 1.10: tools/fetch_sdks.py); "
                         "neural features off:\n%s",
                   error.c_str());
            return;
        }
        if (m_pipeline == nullptr)
        {
            LOG_RT(INFO, "SM 6.10 LinAlg: the test layer compiled for cs_6_10 (%zu bytes of DXIL), but %s (shader model %u.%u, LinAlg tier 0x%X); "
                         "LinAlg-based neural features off (the NRC SDK runs on CUDA and does not need it)",
                   dxil, error.c_str(), caps.shader_model >> 4, caps.shader_model & 15, caps.linalg_tier);
            return;
        }
        uint16_t halves[16 * 16 + 16];
        Weights(halves);
        m_weights = device.CreateBuffer(1024, "SM 6.10 LinAlg: test weights");
        Rhi::TextureDesc td;
        td.width = 4;
        td.format = Rhi::Format::R32G32B32A32_FLOAT;
        td.unordered_access = true;
        td.name = "SM 6.10 LinAlg: test output";
        m_output = device.CreateTexture(td);
        if (m_weights == nullptr || m_output == nullptr)
        {
            LOG_RT(ERROR, "SM 6.10 LinAlg: the test's buffers could not be made; neural features off");
            return;
        }
        uint8_t data[1024] = {};
        std::memcpy(data, halves, 512);         // W at 0
        std::memcpy(data + 512, halves + 256, 32); // b at 512
        device.UploadBuffer(*m_weights, 0, data, sizeof(data));
        Rhi::ComputeBindings bind;
        bind.buffers[0] = m_weights.get();
        bind.output = m_output.get();
        {
            Rhi::ScopedMarker marker(device, "SM 6.10 LinAlg: self-test");
            device.Dispatch(*m_pipeline, bind, 1, 1, 1);
        }
        m_ticket = device.RequestRead(*m_output);
        m_state = m_ticket != 0 ? State::Waiting : State::Failed;
        LOG_RT(INFO, "SM 6.10 LinAlg: the test layer compiled (%zu bytes of DXIL) and was run (LinAlg tier 0x%X); checking its result", dxil,
               caps.linalg_tier);
        return;
    }
    if (m_state != State::Waiting)
        return;
    std::vector<uint8_t> data;
    if (!device.FetchRead(m_ticket, data))
        return;
    float got[16] = {}, want[16];
    if (data.size() >= sizeof(got))
        std::memcpy(got, data.data(), sizeof(got));
    Reference(want);
    int wrong = 0;
    for (int i = 0; i < 16; i++)
        if (!(std::fabs(got[i] - want[i]) <= 0.02f * std::fabs(want[i]) + 1e-3f))
            wrong++;
    m_state = wrong == 0 ? State::Passed : State::Failed;
    if (wrong == 0)
        LOG_RT(INFO, "SM 6.10 LinAlg: self-test passed (16 outputs of a 16x16 half-precision layer match); neural features may run");
    else
        LOG_RT(ERROR, "SM 6.10 LinAlg: self-test failed (%d of 16 outputs wrong, first %.4f against %.4f); neural features off", wrong,
               got[0], want[0]);
}
