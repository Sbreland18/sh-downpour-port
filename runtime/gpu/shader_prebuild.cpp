#include "shader_prebuild.h"

#include "game_archive.h"
#include "log.h"
#include "rhi.h"
#include "xenos_shader.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <string>

#include "host_os.h"

namespace
{
    constexpr uint32_t kPixelFlags = 0x102A0E00, kVertexFlags = 0x102A0E01;
    constexpr uint32_t kMaxInterpolators = 16;

    // The title's compiled effects, by path. Empty until this title's shader library is found in its own
    // data (CLAUDE.md 7.2); until then every shader is compiled when it is first drawn.
    const std::vector<std::string> kEffects;

    // A pixel shader as the command processor asks for it (GetCompiledShader).
    struct PixelUse
    {
        uint32_t interpolators = 1;  // the most any of its containers declares
        uint32_t position = 0xFF;    // register of the pixel position, 0xFF: not used
    };

    uint32_t Be32(const uint8_t* p)
    {
        return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
    }

    // The shaders of one compiled effect, by microcode (duplicates are kept once). Its containers are
    // the older layout (XenosRecomp legacy_container.cpp): the flags, the size of the header part (+4),
    // of the microcode that follows it (+8), and at +0x14 the offset of the shader description: its +0
    // is SQ_PROGRAM_CNTL (bit 18: the pixel position is an input), +4 SQ_CONTEXT_MISC (bits 8-15: its
    // register), +0x10 the interpolator info ((value >> 5) & 0x1F interpolators).
    void FindShaders(const std::vector<uint8_t>& effect, std::map<std::vector<uint32_t>, PixelUse>& pixel,
                     std::set<std::vector<uint32_t>>& vertex)
    {
        for (size_t a = 0; a + 0x18 <= effect.size(); a += 4)
        {
            const uint8_t* p = effect.data() + a;
            const uint32_t flags = Be32(p);
            if (flags != kPixelFlags && flags != kVertexFlags)
                continue;
            const uint32_t header = Be32(p + 4), size = Be32(p + 8), desc = Be32(p + 0x14);
            if (header > 0x100000 || size > 0x100000 || desc < 0x18 || desc + 0x18 > header || size == 0 || (size % 12) != 0 ||
                a + header + size > effect.size())
                continue;
            std::vector<uint32_t> microcode(size / 4);
            for (size_t i = 0; i < microcode.size(); i++)
                microcode[i] = Be32(p + header + i * 4);
            if (flags == kVertexFlags)
            {
                vertex.insert(std::move(microcode));
                continue;
            }
            PixelUse& use = pixel[std::move(microcode)];
            use.interpolators = std::max(use.interpolators, (Be32(p + desc + 0x10) >> 5) & 0x1F);
            if ((Be32(p + desc) & (1u << 18)) != 0)
                use.position = (Be32(p + desc + 4) >> 8) & 0xFF;
        }
    }
}

ShaderPrebuild::~ShaderPrebuild()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
}

void ShaderPrebuild::Start(Rhi::Device& device)
{
    m_thread = std::thread([this, &device] {
        HostOs::LowerCurrentThreadPriority();
        Run(device);
    });
}

void ShaderPrebuild::RunNow(Rhi::Device& device)
{
    m_now = true;
    Run(device);
}

void ShaderPrebuild::Run(Rhi::Device& device)
{
    const auto start = std::chrono::steady_clock::now();

    std::map<std::vector<uint32_t>, PixelUse> shaders;
    std::set<std::vector<uint32_t>> vertex_shaders;
    uint32_t effects = 0;
    for (const std::string& name : kEffects)
        if (std::vector<uint8_t> bytes; GameArchive::Read(name, bytes))
        {
            FindShaders(bytes, shaders, vertex_shaders);
            effects++;
        }
    if (shaders.empty())
    {
        LOG_GPU(WARN, "Shader prebuild: this title's shader library is not known yet; shaders are compiled when first drawn");
        return;
    }

    // One job per pixel shader and interpolator count, shared by the workers.
    struct Job
    {
        const std::vector<uint32_t>* microcode;
        uint32_t interpolators; // 0: a vertex shader
        uint32_t position;
    };
    std::vector<Job> jobs;
    for (const auto& [microcode, use] : shaders)
        for (uint32_t n = 1; n <= std::min(use.interpolators, kMaxInterpolators); n++)
            jobs.push_back({&microcode, n, use.position});
    // Vertex shaders: one variant each, as the command processor builds them (no interpolator
    // count, no position register).
    for (const auto& microcode : vertex_shaders)
        jobs.push_back({&microcode, 0, 0xFF});
    std::atomic<size_t> next{0};
    std::atomic<uint32_t> compiled{0}, failed{0};
    std::atomic<size_t> done{0};
    const size_t step = std::max<size_t>(1, jobs.size() / 20);
    if (m_now)
        LOG_GPU(INFO, "Shader prebuild progress: 0 of %zu", jobs.size());
    auto work = [&] {
        if (!m_now)
            HostOs::LowerCurrentThreadPriority();
        for (size_t i; !m_stop && (i = next.fetch_add(1)) < jobs.size();)
        {
            struct Progress
            {
                const ShaderPrebuild& self;
                std::atomic<size_t>& done;
                size_t step, total;
                ~Progress()
                {
                    const size_t n = ++done;
                    if (self.m_now && (n % step == 0 || n == total))
                        LOG_GPU(INFO, "Shader prebuild progress: %zu of %zu", n, total);
                }
            } progress{*this, done, step, jobs.size()};
            const Job& job = jobs[i];
            XenosShader::Translation translation;
            std::string error;
            const bool translated = XenosShader::Translate(job.microcode->data(), uint32_t(job.microcode->size()), job.interpolators != 0,
                                                           job.interpolators, job.position, translation, error);
            if (translated && device.PrecompileShader(translation.hlsl, job.interpolators != 0, error))
                compiled++;
            else if (!translated || !error.empty())
            {
                // Logged for the first few: the draw that uses one compiles it (and logs) itself.
                if (failed++ < 3)
                    LOG_GPU(INFO, "Shader prebuild: %s shader (%zu dwords, %u interpolators) %s failed: %.300s",
                            job.interpolators != 0 ? "pixel" : "vertex", job.microcode->size(), job.interpolators, translated ? "HLSL compilation" : "translation", error.c_str());
            }
        }
    };
    // Leave cores for the title's threads and the render thread.
    const uint32_t cores = std::max(1u, std::thread::hardware_concurrency());
    const uint32_t workers = m_now ? std::clamp(cores - 1, 1u, 16u) : std::clamp(cores / 2, 1u, 6u);
    std::vector<std::thread> threads;
    for (uint32_t i = 1; i < workers; i++)
        threads.emplace_back(work);
    work();
    for (std::thread& t : threads)
        t.join();
    if (m_stop)
        return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    LOG_GPU(INFO, "Shader prebuild: %zu pixel and %zu vertex shaders from %u effects, %zu variants: %u compiled now, %zu already cached, "
                  "%u failed; %.0f ms on %u threads",
            shaders.size(), vertex_shaders.size(), effects, jobs.size(), compiled.load(),
            jobs.size() - compiled.load() - failed.load(), failed.load(), ms, workers);
}
