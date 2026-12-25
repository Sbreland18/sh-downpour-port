#include "material_overrides.h"
#include "log.h"

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace
{
    constexpr uint32_t kMagic = 0x20534444;              // "DDS "
    constexpr uint32_t kHeaderBytes = 128;               // magic + DDS_HEADER
    constexpr uint32_t kDx10Bytes = 20;                  // DDS_HEADER_DXT10
    constexpr uint32_t FourCc(const char (&s)[5]) { return uint32_t(s[0]) | uint32_t(s[1]) << 8 | uint32_t(s[2]) << 16 | uint32_t(s[3]) << 24; }
    // DDS_PIXELFORMAT flags
    constexpr uint32_t kFourCc = 0x4, kRgb = 0x40, kAlphaPixels = 0x1, kLuminance = 0x20000;

    uint32_t Get32(const std::vector<uint8_t>& f, size_t at)
    {
        uint32_t v;
        std::memcpy(&v, f.data() + at, 4);
        return v;
    }
    void Put32(std::vector<uint8_t>& f, size_t at, uint32_t v)
    {
        std::memcpy(f.data() + at, &v, 4);
    }

    // Bytes per row and rows of a format's top level.
    void Layout(Rhi::Format format, uint32_t width, uint32_t height, uint32_t& row_pitch, uint32_t& rows)
    {
        if (Rhi::IsBlockCompressed(format))
        {
            row_pitch = std::max(1u, (width + 3) / 4) * Rhi::FormatBytes(format);
            rows = std::max(1u, (height + 3) / 4);
        }
        else
        {
            row_pitch = width * Rhi::FormatBytes(format);
            rows = height;
        }
    }

    std::string Trim(const std::string& s)
    {
        size_t a = 0, b = s.size();
        while (a < b && std::isspace(uint8_t(s[a])))
            a++;
        while (b > a && std::isspace(uint8_t(s[b - 1])))
            b--;
        return s.substr(a, b - a);
    }

    double Now()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& out)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f)
            return false;
        out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        return true;
    }
}

void MaterialOverrides::Configure(const std::filesystem::path& mods_dir, const std::filesystem::path& dump_dir)
{
    std::error_code ec;
    m_dir = mods_dir.empty() ? std::filesystem::path() : mods_dir / "materials";
    m_have_dir = !m_dir.empty() && std::filesystem::is_directory(m_dir, ec);
    m_dump_dir = dump_dir;
    if (!m_dump_dir.empty())
        std::filesystem::create_directories(m_dump_dir, ec);
    size_t files = 0;
    if (m_have_dir)
        for (const auto& e : std::filesystem::directory_iterator(m_dir, ec))
            if (e.is_regular_file())
            {
                files++;
                m_neural_files += e.path().extension() == ".ntc" ? 1 : 0;
            }
    if (m_have_dir)
        LOG_GPU(INFO, "Material overrides: %zu files in %s", files, m_dir.string().c_str());
    else
        LOG_GPU(INFO, "Material overrides: no materials folder (%s)", m_dir.empty() ? "no mods folder" : m_dir.string().c_str());
    if (!m_dump_dir.empty())
        LOG_GPU(INFO, "Texture dump: writing the title's textures to %s", m_dump_dir.string().c_str());
}

uint64_t MaterialOverrides::Identity(Rhi::Format format, uint32_t width, uint32_t height, const uint8_t* texels, size_t bytes)
{
    const uint64_t seed = uint64_t(format) << 56 | uint64_t(width) << 28 | uint64_t(height);
    return XXH3_64bits_withSeed(texels, bytes, seed);
}

std::string MaterialOverrides::IdentityText(uint64_t identity)
{
    char s[17];
    snprintf(s, sizeof(s), "%016llX", static_cast<unsigned long long>(identity));
    return s;
}

const MaterialOverrides::Entry& MaterialOverrides::Find(uint64_t identity)
{
    auto [it, added] = m_entries.try_emplace(identity);
    if (!added || !m_have_dir)
        return it->second;
    Entry& e = it->second;
    const std::string name = IdentityText(identity);
    std::error_code ec;
    const std::filesystem::path dds = m_dir / (name + ".dds"), ini = m_dir / (name + ".ini");
    const uintmax_t dds_bytes = std::filesystem::is_regular_file(dds, ec) ? std::filesystem::file_size(dds, ec) : 0;
    if (m_streamer != nullptr && dds_bytes > 0 && dds_bytes < (1ull << 31))
    {
        // Asynchronous: the texture stays the title's until Poll sees the read done.
        Read& r = m_reads[identity];
        r.file.resize(size_t(dds_bytes));
        r.path = dds;
        r.started = Now();
        r.ticket = m_streamer->Read(dds, 0, uint32_t(dds_bytes), r.file.data());
        if (r.ticket != 0)
        {
            m_streamer->Submit();
            e.pending = true;
        }
        else
            m_reads.erase(identity); // read directly below
    }
    if (!e.pending && std::filesystem::is_regular_file(dds, ec))
    {
        std::vector<uint8_t> file;
        auto image = std::make_shared<Image>();
        std::string error;
        if (!ReadFile(dds, file))
            LOG_GPU(WARN, "Material overrides: %s could not be read", dds.string().c_str());
        else if (!ReadDds(file, *image, error))
            LOG_GPU(WARN, "Material overrides: %s: %s", dds.string().c_str(), error.c_str());
        else
        {
            LOG_GPU(INFO, "Material overrides: texture %s replaced by %s (%ux%u)", name.c_str(), dds.filename().string().c_str(),
                    image->width, image->height);
            e.replacement = std::move(image);
        }
    }
    // Neural Texture Compression: decoded once, on the GPU, when no .dds replaces the texture.
    const std::filesystem::path ntc = m_dir / (name + ".ntc");
    if (!e.pending && e.replacement == nullptr && m_neural && std::filesystem::is_regular_file(ntc, ec))
    {
        std::vector<uint8_t> file;
        auto image = std::make_shared<Image>();
        std::string error;
        const double start = Now();
        if (!ReadFile(ntc, file))
            LOG_GPU(WARN, "Material overrides: %s could not be read", ntc.string().c_str());
        else if (!m_neural(file, *image, error))
            LOG_GPU(WARN, "Material overrides: %s: %s", ntc.string().c_str(), error.c_str());
        else
        {
            LOG_GPU(INFO, "Material overrides: texture %s replaced by %s (neural, %ux%u, %zu KB file for %zu KB of texels, decoded in %.1f ms)",
                    name.c_str(), ntc.filename().string().c_str(), image->width, image->height, file.size() / 1024,
                    image->data.size() / 1024, (Now() - start) * 1000.0);
            e.replacement = std::move(image);
        }
    }
    if (std::filesystem::is_regular_file(ini, ec))
    {
        std::vector<uint8_t> file;
        std::string error;
        Material m;
        if (!ReadFile(ini, file))
            LOG_GPU(WARN, "Material overrides: %s could not be read", ini.string().c_str());
        else if (!ParseMaterial(std::string(file.begin(), file.end()), m, error))
            LOG_GPU(WARN, "Material overrides: %s: %s (ignored)", ini.string().c_str(), error.c_str());
        else
        {
            e.material = m;
            LOG_GPU(INFO, "Material overrides: texture %s: roughness %.2f, metallic %.2f, emissive (%.2f, %.2f, %.2f)", name.c_str(),
                    double(m.roughness), double(m.metallic), double(m.emissive[0]), double(m.emissive[1]), double(m.emissive[2]));
        }
    }
    return e;
}

void MaterialOverrides::SetStreamer(std::unique_ptr<Rhi::FileStreamer> streamer)
{
    m_streamer = std::move(streamer);
}

bool MaterialOverrides::Poll(uint64_t identity)
{
    const auto it = m_reads.find(identity);
    if (it == m_reads.end())
        return true;
    Read& r = it->second;
    const Rhi::FileStreamer::State state = m_streamer->Poll(r.ticket);
    if (state == Rhi::FileStreamer::State::Pending)
        return false;
    Entry& e = m_entries[identity];
    e.pending = false;
    const std::string name = r.path.filename().string();
    if (state == Rhi::FileStreamer::State::Failed)
        LOG_GPU(WARN, "Material overrides: %s could not be read (%s)", name.c_str(), m_streamer->Name());
    else
    {
        auto image = std::make_shared<Image>();
        std::string error;
        if (!ReadDds(r.file, *image, error))
            LOG_GPU(WARN, "Material overrides: %s: %s", name.c_str(), error.c_str());
        else
        {
            const double seconds = Now() - r.started;
            m_streamed++;
            m_streamed_bytes += r.file.size();
            m_streamed_seconds += seconds;
            LOG_GPU(INFO, "Material overrides: texture %s replaced by %s (%ux%u), read by %s in %.2f ms", IdentityText(identity).c_str(),
                    name.c_str(), image->width, image->height, m_streamer->Name(), seconds * 1000.0);
            if (m_streamed % 50 == 0)
                LOG_GPU(INFO, "Material overrides: %u replacements read by %s so far, %.1f MB, %.1f ms on average from request to ready",
                        m_streamed, m_streamer->Name(), double(m_streamed_bytes) / 1048576.0, m_streamed_seconds * 1000.0 / m_streamed);
            e.replacement = std::move(image);
        }
    }
    m_reads.erase(it);
    return true;
}

void MaterialOverrides::Dump(uint64_t identity, Rhi::Format format, uint32_t width, uint32_t height, const uint8_t* texels, size_t bytes)
{
    if (m_dump_dir.empty() || !m_dumped.try_emplace(identity, true).second)
        return;
    const std::vector<uint8_t> file = WriteDds(format, width, height, texels, bytes);
    if (file.empty())
        return;
    const std::filesystem::path path = m_dump_dir / (IdentityText(identity) + ".dds");
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
    if (!f)
        LOG_GPU(WARN, "Texture dump: %s could not be written", path.string().c_str());
    else if (m_dumps++ % 100 == 0)
        LOG_GPU(INFO, "Texture dump: %u written so far (latest %s, %ux%u)", m_dumps, path.filename().string().c_str(), width, height);
}

bool MaterialOverrides::ReadDds(const std::vector<uint8_t>& file, Image& out, std::string& error)
{
    if (file.size() < kHeaderBytes || Get32(file, 0) != kMagic || Get32(file, 4) != 124)
        return error = "not a DDS file", false;
    out.height = Get32(file, 12);
    out.width = Get32(file, 16);
    const uint32_t pf_flags = Get32(file, 80), fourcc = Get32(file, 84), bits = Get32(file, 88);
    const uint32_t r_mask = Get32(file, 92), g_mask = Get32(file, 96), b_mask = Get32(file, 100), a_mask = Get32(file, 104);
    size_t data_at = kHeaderBytes;
    bool swap_rb = false;
    out.format = Rhi::Format::Unknown;
    if ((pf_flags & kFourCc) != 0 && fourcc == FourCc("DX10"))
    {
        if (file.size() < kHeaderBytes + kDx10Bytes)
            return error = "truncated DX10 header", false;
        data_at += kDx10Bytes;
        switch (Get32(file, kHeaderBytes))
        {
        case 71: case 72: out.format = Rhi::Format::BC1_UNORM; break;
        case 74: case 75: out.format = Rhi::Format::BC2_UNORM; break;
        case 77: case 78: out.format = Rhi::Format::BC3_UNORM; break;
        case 83: out.format = Rhi::Format::BC5_UNORM; break;
        case 98: case 99: out.format = Rhi::Format::BC7_UNORM; break;
        case 28: case 29: out.format = Rhi::Format::R8G8B8A8_UNORM; break;
        case 87: case 91: out.format = Rhi::Format::R8G8B8A8_UNORM, swap_rb = true; break;
        default: return error = "DXGI format " + std::to_string(Get32(file, kHeaderBytes)) + " is not supported", false;
        }
        if (Get32(file, kHeaderBytes + 4) != 3) // D3D10_RESOURCE_DIMENSION_TEXTURE2D
            return error = "not a 2D texture", false;
    }
    else if ((pf_flags & kFourCc) != 0)
    {
        if (fourcc == FourCc("DXT1"))
            out.format = Rhi::Format::BC1_UNORM;
        else if (fourcc == FourCc("DXT2") || fourcc == FourCc("DXT3"))
            out.format = Rhi::Format::BC2_UNORM;
        else if (fourcc == FourCc("DXT4") || fourcc == FourCc("DXT5"))
            out.format = Rhi::Format::BC3_UNORM;
        else if (fourcc == FourCc("ATI2") || fourcc == FourCc("BC5U"))
            out.format = Rhi::Format::BC5_UNORM;
        else
            return error = "compression " + std::string(reinterpret_cast<const char*>(&fourcc), 4) + " is not supported", false;
    }
    else if ((pf_flags & kRgb) != 0 && bits == 32 && g_mask == 0x0000FF00u)
    {
        out.format = Rhi::Format::R8G8B8A8_UNORM;
        if (r_mask == 0x00FF0000u && b_mask == 0x000000FFu)
            swap_rb = true;
        else if (r_mask != 0x000000FFu || b_mask != 0x00FF0000u)
            return error = "32-bit layout is not RGBA or BGRA", false;
        (void)a_mask;
    }
    else if ((pf_flags & kLuminance) != 0 && bits == 8)
        out.format = Rhi::Format::R8_UNORM;
    else if ((pf_flags & kLuminance) != 0 && (pf_flags & kAlphaPixels) != 0 && bits == 16)
        out.format = Rhi::Format::R8G8_UNORM;
    else
        return error = "pixel format is not supported (use BC1-BC5, BC7 or 32-bit RGBA)", false;
    if (out.width == 0 || out.height == 0 || out.width > 16384 || out.height > 16384)
        return error = "size " + std::to_string(out.width) + "x" + std::to_string(out.height) + " is not supported", false;
    uint32_t rows = 0;
    Layout(out.format, out.width, out.height, out.row_pitch, rows);
    const size_t bytes = size_t(out.row_pitch) * rows;
    if (file.size() < data_at + bytes)
        return error = "truncated texel data", false;
    out.data.assign(file.begin() + std::ptrdiff_t(data_at), file.begin() + std::ptrdiff_t(data_at + bytes));
    if (swap_rb)
        for (size_t i = 0; i + 3 < out.data.size(); i += 4)
            std::swap(out.data[i], out.data[i + 2]);
    // Block-compressed textures are sampled as whole blocks.
    if (Rhi::IsBlockCompressed(out.format))
        out.width = (out.width + 3) & ~3u, out.height = (out.height + 3) & ~3u;
    return true;
}

std::vector<uint8_t> MaterialOverrides::WriteDds(Rhi::Format format, uint32_t width, uint32_t height, const uint8_t* texels, size_t bytes)
{
    uint32_t pf_flags = 0, fourcc = 0, bits = 0, masks[4] = {};
    switch (format)
    {
    case Rhi::Format::BC1_UNORM: pf_flags = kFourCc, fourcc = FourCc("DXT1"); break;
    case Rhi::Format::BC2_UNORM: pf_flags = kFourCc, fourcc = FourCc("DXT3"); break;
    case Rhi::Format::BC3_UNORM: pf_flags = kFourCc, fourcc = FourCc("DXT5"); break;
    case Rhi::Format::BC5_UNORM: pf_flags = kFourCc, fourcc = FourCc("ATI2"); break;
    case Rhi::Format::R8G8B8A8_UNORM:
        pf_flags = kRgb | kAlphaPixels, bits = 32, masks[0] = 0xFF, masks[1] = 0xFF00, masks[2] = 0xFF0000, masks[3] = 0xFF000000u;
        break;
    case Rhi::Format::R8_UNORM: pf_flags = kLuminance, bits = 8, masks[0] = 0xFF; break;
    case Rhi::Format::R8G8_UNORM: pf_flags = kLuminance | kAlphaPixels, bits = 16, masks[0] = 0xFF, masks[3] = 0xFF00; break;
    default: return {};
    }
    uint32_t row_pitch = 0, rows = 0;
    Layout(format, width, height, row_pitch, rows);
    if (bytes < size_t(row_pitch) * rows)
        return {};
    std::vector<uint8_t> f(kHeaderBytes + size_t(row_pitch) * rows, 0);
    Put32(f, 0, kMagic);
    Put32(f, 4, 124);
    // DDSD_CAPS | HEIGHT | WIDTH | PIXELFORMAT, plus LINEARSIZE or PITCH
    Put32(f, 8, 0x1007 | (Rhi::IsBlockCompressed(format) ? 0x80000u : 0x8u));
    Put32(f, 12, height);
    Put32(f, 16, width);
    Put32(f, 20, Rhi::IsBlockCompressed(format) ? row_pitch * rows : row_pitch);
    Put32(f, 28, 1);  // one level
    Put32(f, 76, 32); // DDS_PIXELFORMAT size
    Put32(f, 80, pf_flags);
    Put32(f, 84, fourcc);
    Put32(f, 88, bits);
    for (int i = 0; i < 4; i++)
        Put32(f, 92 + 4 * i, masks[i]);
    Put32(f, 108, 0x1000); // DDSCAPS_TEXTURE
    std::memcpy(f.data() + kHeaderBytes, texels, size_t(row_pitch) * rows);
    return f;
}

bool MaterialOverrides::ParseMaterial(const std::string& text, Material& out, std::string& error)
{
    Material m;
    float strength = 1.0f;
    std::istringstream lines(text);
    std::string line;
    int number = 0;
    while (std::getline(lines, line))
    {
        number++;
        if (const size_t hash = line.find_first_of("#;"); hash != std::string::npos)
            line.resize(hash);
        line = Trim(line);
        if (line.empty() || line[0] == '[')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            return error = "line " + std::to_string(number) + ": no '='", false;
        std::string key = Trim(line.substr(0, eq));
        std::transform(key.begin(), key.end(), key.begin(), [](char c) { return char(std::tolower(uint8_t(c))); });
        std::istringstream value(line.substr(eq + 1));
        float v[3] = {};
        int count = 0;
        while (count < 3 && (value >> v[count]))
            count++;
        std::string rest;
        if (count == 0 || (value >> rest))
            return error = "line " + std::to_string(number) + ": not a number list", false;
        if (key == "roughness" && count == 1)
            m.roughness = std::clamp(v[0], 0.0f, 1.0f);
        else if (key == "metallic" && count == 1)
            m.metallic = std::clamp(v[0], 0.0f, 1.0f);
        else if (key == "emissive" && (count == 3 || count == 1))
            for (int i = 0; i < 3; i++)
                m.emissive[i] = std::max(0.0f, count == 3 ? v[i] : v[0]);
        else if (key == "emissivestrength" && count == 1)
            strength = std::max(0.0f, v[0]);
        else
            return error = "line " + std::to_string(number) + ": unknown key or wrong number of values", false;
    }
    for (float& e : m.emissive)
        e *= strength;
    m.custom = true;
    out = m;
    return true;
}
