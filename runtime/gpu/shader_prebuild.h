#pragma once
// Launch-time shader build: the title's shaders are compiled in the background before they are first
// drawn, so a first run on a machine does not stall on the compiler (about 8 ms per shader) when a
// place shows them.
//
// The shaders come from the title's own files: SHGame\CookedXenon\GlobalShaderCache-Xbox360.bin and the
// ShaderCache object of each level package (kernel/game_archive.h).
//
// The command processor translates a pixel shader for the interpolator count of the draw
// (SQ_PROGRAM_CNTL: the vertex shader's exports and the pixel shader's registers); each is built here for
// the count its container declares. Vertex shaders are not built: the files have them without the vertex
// layout, which the D3D library writes into their code when they are drawn.
//
// The DXIL goes into the backend's disk cache (Rhi::Device::PrecompileShader), which the
// command processor's compiles then read. Shaders already cached are skipped, so later
// launches only translate (about three seconds, on worker threads).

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
