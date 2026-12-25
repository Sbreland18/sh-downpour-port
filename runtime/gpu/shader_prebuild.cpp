#include "shader_prebuild.h"

#include "game_archive.h"
#include "log.h"
#include "rhi.h"
#include "xenos_shader.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "host_os.h"

namespace
{
    constexpr uint32_t kPixelFlags = 0x102A1100, kVertexFlags = 0x102A1101;
    constexpr uint32_t kMaxInterpolators = 16;
    constexpr char kGlobalCache[] = "SHGame\\CookedXenon\\GlobalShaderCache-Xbox360.bin";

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

    struct Found
    {
        std::map<std::vector<uint32_t>, PixelUse> pixel;
        std::set<std::vector<uint32_t>> vertex;
    };

    // The shader of one container, by microcode (duplicates are kept once). XenosRecomp shader.h has the
    // layout: flags, +4 the size of the header part, +8 of the part after it, +0x18 the offset of the shader
    // description: its +0 is where the microcode starts in the second part (the shader's own constants come
    // first), +4 its size, +8 SQ_PROGRAM_CNTL (bit 18: the pixel position is an input), +0xC SQ_CONTEXT_MISC
    // (bits 8-15: its register), +0x14 the interpolator info ((value >> 5) & 0x1F interpolators).
    void AddShader(const uint8_t* p, size_t bytes, Found& found)
    {
        if (bytes < 0x24)
            return;
        const uint32_t flags = Be32(p);
        if (flags != kPixelFlags && flags != kVertexFlags)
            return;
        const uint32_t header = Be32(p + 4), rest = Be32(p + 8), desc = Be32(p + 0x18);
        if (header > bytes || rest > bytes - header || desc < 0x24 || desc > header || header - desc < 0x18)
            return;
        const uint32_t start = Be32(p + desc), size = Be32(p + desc + 4);
        if (start > rest || size > rest - start || size == 0 || (size % 12) != 0)
            return;
        std::vector<uint32_t> microcode(size / 4);
        for (size_t i = 0; i < microcode.size(); i++)
            microcode[i] = Be32(p + header + start + i * 4);
        if (flags == kVertexFlags)
        {
            found.vertex.insert(std::move(microcode));
            return;
        }
        PixelUse& use = found.pixel[std::move(microcode)];
        use.interpolators = std::max(use.interpolators, (Be32(p + desc + 0x14) >> 5) & 0x1F);
        if ((Be32(p + desc + 8) & (1u << 18)) != 0)
            use.position = (Be32(p + desc + 0xC) >> 8) & 0xFF;
    }

    // The global shaders' file holds its containers as they are.
    void ScanShaders(const std::vector<uint8_t>& file, Found& found)
    {
        for (size_t a = 0; a + 0x24 <= file.size(); a++)
            if (file[a] == 0x10 && file[a + 1] == 0x2A)
                AddShader(file.data() + a, file.size() - a, found);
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

    // Leave cores for the title's threads and the render thread.
    const uint32_t cores = std::max(1u, std::thread::hardware_concurrency());
    const uint32_t workers = m_now ? std::clamp(cores - 1, 1u, 16u) : std::clamp(cores / 2, 1u, 6u);
    const auto on_workers = [&](const std::function<void()>& work) {
        std::vector<std::thread> threads;
        for (uint32_t i = 1; i < workers; i++)
            threads.emplace_back([&] {
                if (!m_now)
                    HostOs::LowerCurrentThreadPriority();
                work();
            });
        work();
        for (std::thread& t : threads)
            t.join();
    };

    Found all;
    if (std::vector<uint8_t> bytes; GameArchive::Read(kGlobalCache, bytes))
        ScanShaders(bytes, all);
    const std::vector<std::string> packages = GameArchive::Packages();
    std::atomic<size_t> next_package{0};
    std::atomic<uint32_t> unread{0};
    std::mutex merge;
    on_workers([&] {
        Found mine;
        for (size_t i; !m_stop && (i = next_package.fetch_add(1)) < packages.size();)
        {
            std::string error;
            if (!GameArchive::ReadPackageShaders(packages[i], [&](const uint8_t* p, size_t n) { AddShader(p, n, mine); }, error) && unread++ < 3)
                LOG_GPU(WARN, "Shader prebuild: %s: %s", packages[i].c_str(), error.c_str());
        }
        std::lock_guard lock(merge);
        all.vertex.merge(mine.vertex);
        for (const auto& [microcode, use] : mine.pixel)
        {
            PixelUse& u = all.pixel[microcode];
            u.interpolators = std::max(u.interpolators, use.interpolators);
            if (use.position != 0xFF)
                u.position = use.position;
        }
    });
    if (m_stop)
        return;
    const auto& shaders = all.pixel;
    const auto& vertex_shaders = all.vertex;
    LOG_GPU(INFO, "Shader prebuild: read %zu pixel and %zu vertex shaders from %zu packages (%u could not be read) in %.0f ms", shaders.size(),
            vertex_shaders.size(), packages.size(), unread.load(),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    if (shaders.empty())
    {
        LOG_GPU(WARN, "Shader prebuild: no shaders in the game folder; they are compiled when first drawn");
        return;
    }

    // One job per shader, shared by the workers. A pixel shader is built for the interpolator count its
    // container declares: 536 of the 609 this title was seen to use are drawn with that count, and none with
    // more. The rest (drawn with a vertex shader that exports fewer) are compiled when first drawn, as every
    // lower count would make five times as many shaders and a cache of 1.7 GB.
    struct Job
    {
        const std::vector<uint32_t>* microcode;
        uint32_t interpolators; // 0: a vertex shader
        uint32_t position;
    };
    std::vector<Job> jobs;
    for (const auto& [microcode, use] : shaders)
        jobs.push_back({&microcode, std::min(use.interpolators, kMaxInterpolators), use.position});
    // Vertex shaders are only translated, as a check (--prebuild-shaders): their fetch instructions are blank
    // in the files (constant 95, no format, no stride), and the D3D library fills them in for the vertex
    // declaration of the draw, so what is drawn is other microcode, compiled when it is first loaded.
    if (m_now)
        for (const auto& microcode : vertex_shaders)
            jobs.push_back({&microcode, 0, 0xFF});
    std::atomic<size_t> next{0};
    std::atomic<uint32_t> compiled{0}, failed{0}, checked{0};
    std::atomic<size_t> done{0};
    const size_t step = std::max<size_t>(1, jobs.size() / 20);
    if (m_now)
        LOG_GPU(INFO, "Shader prebuild progress: 0 of %zu", jobs.size());
    auto work = [&] {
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
            if (translated && job.interpolators == 0)
                checked++;
            else if (translated && device.PrecompileShader(translation.hlsl, job.interpolators != 0, error))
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
    on_workers(work);
    if (m_stop)
        return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    LOG_GPU(INFO, "Shader prebuild: %zu pixel shaders: %u compiled now, %zu already cached; %u vertex shaders translated; %u failed; %.0f ms on %u threads",
            shaders.size(), compiled.load(), jobs.size() - compiled.load() - failed.load() - checked.load(), checked.load(), failed.load(), ms, workers);
}
