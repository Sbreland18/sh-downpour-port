// material_overrides.h: DDS files written and read back, material .ini text, texture
// identities, streamed reads, .ntc files handed to the neural decoder. Portable, no game data
// or GPU needed. Exit code 0 on success.

#include "material_overrides.h"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Near(float a, float b) { return a > b - 1e-5f && a < b + 1e-5f; }

    // A streamer whose reads complete on the second Poll (the file is copied then).
    class FakeStreamer final : public Rhi::FileStreamer
    {
    public:
        uint64_t Read(const std::filesystem::path& path, uint64_t offset, uint32_t bytes, void* dest) override
        {
            m_path = path, m_offset = offset, m_bytes = bytes, m_dest = dest;
            return 7;
        }
        void Submit() override { submitted++; }
        State Poll(uint64_t ticket) override
        {
            if (ticket != 7)
                return State::Failed;
            if (++polls < 2)
                return State::Pending;
            std::ifstream f(m_path, std::ios::binary);
            f.seekg(std::streamoff(m_offset));
            f.read(static_cast<char*>(m_dest), m_bytes);
            return f ? State::Done : State::Failed;
        }
        const char* Name() const override { return "fake"; }
        int submitted = 0, polls = 0;

    private:
        std::filesystem::path m_path;
        uint64_t m_offset = 0;
        uint32_t m_bytes = 0;
        void* m_dest = nullptr;
    };
}

int main()
{
    // BC1 8x8: four blocks of 8 bytes.
    std::vector<uint8_t> bc1(32);
    for (size_t i = 0; i < bc1.size(); i++)
        bc1[i] = uint8_t(i * 7 + 1);
    MaterialOverrides::Image image;
    std::string error;
    const std::vector<uint8_t> file = MaterialOverrides::WriteDds(Rhi::Format::BC1_UNORM, 8, 8, bc1.data(), bc1.size());
    Expect(file.size() == 128 + 32, "BC1 DDS has the header and the texels");
    Expect(MaterialOverrides::ReadDds(file, image, error), "BC1 DDS reads back");
    Expect(image.format == Rhi::Format::BC1_UNORM && image.width == 8 && image.height == 8 && image.row_pitch == 16 &&
               image.data == bc1,
           "BC1 DDS keeps format, size, pitch and texels");

    // RGBA 4x2, and the same as BGRA (red and blue masks exchanged) reads back as RGBA.
    std::vector<uint8_t> rgba(4 * 2 * 4);
    for (size_t i = 0; i < rgba.size(); i++)
        rgba[i] = uint8_t(i);
    std::vector<uint8_t> f = MaterialOverrides::WriteDds(Rhi::Format::R8G8B8A8_UNORM, 4, 2, rgba.data(), rgba.size());
    Expect(MaterialOverrides::ReadDds(f, image, error) && image.format == Rhi::Format::R8G8B8A8_UNORM && image.data == rgba &&
               image.row_pitch == 16,
           "RGBA DDS reads back");
    const uint32_t r_mask = 0x00FF0000u, b_mask = 0x000000FFu;
    std::memcpy(f.data() + 92, &r_mask, 4);
    std::memcpy(f.data() + 100, &b_mask, 4);
    Expect(MaterialOverrides::ReadDds(f, image, error) && image.data[0] == 2 && image.data[2] == 0 && image.data[1] == 1,
           "BGRA DDS is swapped to RGBA");

    // DX10 header with BC7 (DXGI 98), 4x4: one block.
    std::vector<uint8_t> dx10(128 + 20 + 16, 0);
    std::memcpy(dx10.data(), file.data(), 128);
    const uint32_t h = 4, fourcc = 0x30315844 /* DX10 */, dxgi = 98, dim = 3;
    std::memcpy(dx10.data() + 12, &h, 4);
    std::memcpy(dx10.data() + 16, &h, 4);
    std::memcpy(dx10.data() + 84, &fourcc, 4);
    std::memcpy(dx10.data() + 128, &dxgi, 4);
    std::memcpy(dx10.data() + 132, &dim, 4);
    Expect(MaterialOverrides::ReadDds(dx10, image, error) && image.format == Rhi::Format::BC7_UNORM && image.data.size() == 16,
           "DX10 BC7 DDS reads");
    const uint32_t bad = 2; // R32G32B32A32_FLOAT
    std::memcpy(dx10.data() + 128, &bad, 4);
    Expect(!MaterialOverrides::ReadDds(dx10, image, error) && !error.empty(), "an unsupported DXGI format is refused");
    std::vector<uint8_t> cut(file.begin(), file.end() - 1);
    Expect(!MaterialOverrides::ReadDds(cut, image, error), "truncated texels are refused");
    Expect(!MaterialOverrides::ReadDds(std::vector<uint8_t>(64, 0), image, error), "a non-DDS file is refused");

    // Materials.
    MaterialOverrides::Material m;
    Expect(MaterialOverrides::ParseMaterial("# lamp\n[material]\nRoughness = 0.25\nmetallic=1 ; comment\nEmissive = 1 0.5 0.25\n"
                                            "EmissiveStrength = 4\n",
                                            m, error) &&
               m.custom && Near(m.roughness, 0.25f) && Near(m.metallic, 1.0f) && Near(m.emissive[0], 4.0f) &&
               Near(m.emissive[1], 2.0f) && Near(m.emissive[2], 1.0f),
           "material keys, comments, a section line and the strength");
    Expect(MaterialOverrides::ParseMaterial("Roughness = 3\nEmissive = 2\n", m, error) && Near(m.roughness, 1.0f) &&
               Near(m.emissive[1], 2.0f),
           "roughness clamped, one emissive value for all three");
    Expect(!MaterialOverrides::ParseMaterial("Shininess = 1\n", m, error), "an unknown key is refused");
    Expect(!MaterialOverrides::ParseMaterial("Roughness 1\n", m, error), "a line without = is refused");
    Expect(!MaterialOverrides::ParseMaterial("Roughness = soft\n", m, error), "a value that is not a number is refused");

    // Identities: the texels, the format and the size all count.
    const uint64_t a = MaterialOverrides::Identity(Rhi::Format::BC1_UNORM, 8, 8, bc1.data(), bc1.size());
    Expect(a == MaterialOverrides::Identity(Rhi::Format::BC1_UNORM, 8, 8, bc1.data(), bc1.size()), "identity is repeatable");
    Expect(a != MaterialOverrides::Identity(Rhi::Format::BC3_UNORM, 8, 8, bc1.data(), bc1.size()) &&
               a != MaterialOverrides::Identity(Rhi::Format::BC1_UNORM, 16, 4, bc1.data(), bc1.size()),
           "identity depends on format and size");
    Expect(MaterialOverrides::IdentityText(0xABCull) == "0000000000000ABC", "identity text is 16 upper-case digits");

    // Replacements read through a streamer: pending until its read completes.
    {
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "downpour_material_overrides_test";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir / "materials", ec);
        const uint64_t id = MaterialOverrides::Identity(Rhi::Format::BC1_UNORM, 8, 8, bc1.data(), bc1.size());
        {
            std::ofstream out(dir / "materials" / (MaterialOverrides::IdentityText(id) + ".dds"), std::ios::binary);
            out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
        }
        MaterialOverrides overrides;
        overrides.Configure(dir, {});
        auto streamer = std::make_unique<FakeStreamer>();
        FakeStreamer* fake = streamer.get();
        overrides.SetStreamer(std::move(streamer));
        const MaterialOverrides::Entry& e = overrides.Find(id);
        Expect(e.pending && e.replacement == nullptr && fake->submitted == 1, "a streamed replacement starts pending and is submitted");
        Expect(!overrides.Poll(id) && e.pending, "pending while the read is in flight");
        Expect(overrides.Poll(id) && !e.pending && e.replacement != nullptr && e.replacement->data == bc1,
               "ready with the file's texels once the read is done");
        Expect(overrides.Poll(id), "an identity with nothing in flight polls ready");
        std::filesystem::remove_all(dir, ec);
    }

    // Neural Texture Compression files: given to the decoder when no .dds replaces the texture.
    {
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "downpour_material_overrides_ntc_test";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir / "materials", ec);
        const std::vector<uint8_t> ntc = {'N', 'T', 'C', 1, 2, 3};
        auto write = [&](uint64_t id, const char* ext, const std::vector<uint8_t>& bytes) {
            std::ofstream out(dir / "materials" / (MaterialOverrides::IdentityText(id) + ext), std::ios::binary);
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
        };
        write(1, ".ntc", ntc);  // only an .ntc
        write(2, ".ntc", ntc);  // both: the .dds wins
        write(2, ".dds", file);
        write(3, ".ntc", {0});  // the decoder refuses it
        int calls = 0;
        MaterialOverrides overrides;
        overrides.Configure(dir, {});
        overrides.SetNeuralDecoder([&](const std::vector<uint8_t>& bytes, MaterialOverrides::Image& out, std::string& why) {
            calls++;
            if (bytes != ntc)
            {
                why = "not an NTC file";
                return false;
            }
            out.format = Rhi::Format::R8G8B8A8_UNORM;
            out.width = out.height = 2;
            out.row_pitch = 8;
            out.data.assign(16, 0x7F);
            return true;
        });
        const MaterialOverrides::Entry& one = overrides.Find(1);
        Expect(one.replacement != nullptr && one.replacement->format == Rhi::Format::R8G8B8A8_UNORM && one.replacement->width == 2 &&
                   one.replacement->data.size() == 16 && calls == 1,
               "an .ntc file is decoded into the replacement");
        const MaterialOverrides::Entry& two = overrides.Find(2);
        Expect(two.replacement != nullptr && two.replacement->format == Rhi::Format::BC1_UNORM && calls == 1, "a .dds wins over an .ntc");
        const MaterialOverrides::Entry& three = overrides.Find(3);
        Expect(three.replacement == nullptr && calls == 2, "an .ntc the decoder refuses leaves the title's texture");
        MaterialOverrides plain;
        plain.Configure(dir, {});
        Expect(plain.Find(1).replacement == nullptr, "without a decoder .ntc files are not used");
        std::filesystem::remove_all(dir, ec);
    }

    std::printf(g_failures == 0 ? "all passed\n" : "%d failed\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
