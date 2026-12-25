#pragma once
// Launch-time shader build: the title's pixel shaders are compiled in the background before they are
// first drawn, so a first run on a machine does not stall on the compiler (about 8 ms per shader)
// when a race shows them.
//
// The shaders come from the title's 18 compiled effects (fx\compiled\*.fx.o in its archives, or loose
// files of those paths in the mods folder), in the older container layout: flags 0x102A0E00 (pixel) or
// 0x102A0E01 (vertex); see FindShaders. The few shaders of the D3D library and the movie player are not
// among them.
//
// The command processor translates a pixel shader for the interpolator count of the draw
// (SQ_PROGRAM_CNTL: the vertex shader's exports and the pixel shader's registers), so each is built
// for every count from 1 to the count its container declares. The D3D library patches a vertex
// shader's fetch instructions for the vertex declaration it is drawn with, so the ones built from the
// effects only help where it had nothing to change.
//
// The DXIL goes into the backend's disk cache (Rhi::Device::PrecompileShader), which the
// command processor's compiles then read. Shaders already cached are skipped, so later
// launches only translate (tens of milliseconds, on worker threads).

#include <atomic>
#include <thread>
#include <vector>

namespace Rhi
{
    class Device;
}

class ShaderPrebuild
{
public:
    ShaderPrebuild() = default;
    ~ShaderPrebuild();
    ShaderPrebuild(const ShaderPrebuild&) = delete;
    ShaderPrebuild& operator=(const ShaderPrebuild&) = delete;

    // Starts the build on background threads (the game directory must be set: Runner::Load).
    // `device` must outlive this object.
    void Start(Rhi::Device& device);

    // Runs the build on this thread with every core but one, at normal priority, and logs
    // "Shader prebuild progress: N of M" every 5% (the launcher's shader step, through
    // --prebuild-shaders, follows these lines). Returns when it is done.
    void RunNow(Rhi::Device& device);

private:
    void Run(Rhi::Device& device);

    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    bool m_now = false;
};
