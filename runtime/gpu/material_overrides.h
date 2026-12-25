#pragma once
// PBR material overrides (CLAUDE.md §5.4; graphics.ini MaterialOverrides; docs/phase5-rt.md
// "Material overrides").
//
// Every 2D texture the title samples has an identity: a 64-bit hash of its texels as the
// renderer uploads them (de-tiled and byte-swapped, the top level), its host format and its
// size (Identity). The identity is the same on every run and every PC, so a mod can name it:
//
//   <mods>\materials\<identity>.dds   a replacement for the texture (any size; DDS with BC1,
//                                     BC2, BC3, BC5, BC7 or 32-bit RGBA / BGRA texels; the top
//                                     level is used). It keeps the original's channel layout:
//                                     start from the dumped file.
//   <mods>\materials\<identity>.ntc   the same replacement as an NVIDIA Neural Texture
//                                     Compression file (tools: ntc_pack), decoded on the GPU
//                                     when the texture is first used (graphics.ini
//                                     NeuralTextures). A .dds of the same identity wins.
//   <mods>\materials\<identity>.ini   the surface's material:
//                                         Roughness = 0.6         0 (mirror) .. 1 (matte); default 1
//                                         Metallic = 0            0 .. 1; default 0
//                                         Emissive = 1.0 0.8 0.5  light it gives off (linear RGB); default 0
//                                         EmissiveStrength = 4    a multiplier for Emissive; default 1
//
// <identity> is 16 hexadecimal digits (upper case). --dump-textures DIR writes every texture
// the title uploads, once, as DIR\<identity>.dds, so modders can find the one to replace.
// Textures without an .ini keep the defaults: rough (1), not metallic, not emissive.
//
// The renderer applies replacements when it uploads a texture; the materials reach the ray
// tracer with each captured draw (CapturedDraw): a ray of the global illumination that hits an
// emissive surface brings its light (Emissive times the surface's texture), and DLSS Ray
// Reconstruction's guides take each pixel's roughness and metallic.

#include "rhi.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

class MaterialOverrides
{
public:
    struct Material
    {
        float roughness = 1.0f, metallic = 0.0f;
        float emissive[3] = {}; // already times EmissiveStrength
        bool custom = false;    // an .ini set it
    };
    // A texture's top level as a DDS file holds it.
    struct Image
    {
        Rhi::Format format = Rhi::Format::Unknown;
        uint32_t width = 0, height = 0;
        uint32_t row_pitch = 0;     // bytes per row of texels (or of 4x4 blocks)
        std::vector<uint8_t> data;  // rows (or block rows) one after another
    };
    struct Entry
    {
        Material material;
        std::shared_ptr<const Image> replacement; // null: the title's texture
        bool pending = false; // its replacement is still being read (Poll)
    };

    // Overrides come from <mods_dir>\materials (mods_dir empty: none); dump_dir: write the
    // textures there (empty: no dump). Before the first frame. Whether the overrides are used is
    // the renderer's choice (graphics.ini MaterialOverrides, read each frame).
    void Configure(const std::filesystem::path& mods_dir, const std::filesystem::path& dump_dir);
    // A materials folder or a dump: the renderer computes identities.
    bool Active() const { return m_have_dir || !m_dump_dir.empty(); }
    bool HasOverrides() const { return m_have_dir; }
    // The .ntc files (Neural Texture Compression) in the materials folder.
    size_t NeuralFiles() const { return m_neural_files; }

    static uint64_t Identity(Rhi::Format format, uint32_t width, uint32_t height, const uint8_t* texels, size_t bytes);
    static std::string IdentityText(uint64_t identity);

    // Reads replacement files through this streamer (DirectStorage; null: read directly, the
    // default). Before the first frame.
    void SetStreamer(std::unique_ptr<Rhi::FileStreamer> streamer);
    // Decodes an .ntc file into an image (the renderer's DecodeNeuralTexture); unset: .ntc
    // files are not looked for. Before the first frame.
    using NeuralDecoder = std::function<bool(const std::vector<uint8_t>& file, Image& out, std::string& error)>;
    void SetNeuralDecoder(NeuralDecoder decoder) { m_neural = std::move(decoder); }
    const char* StreamerName() const { return m_streamer != nullptr ? m_streamer->Name() : "direct reads"; }

    // The texture's override, read on first use and kept (also when there is none). With a
    // streamer the replacement is read asynchronously: the entry is pending, without one,
    // until Poll finds the read complete.
    const Entry& Find(uint64_t identity);
    // False while the identity's replacement is still being read; true once it is ready, or
    // failed, or was never pending.
    bool Poll(uint64_t identity);
    // Writes the texture to the dump directory once per identity (formats DDS can hold).
    void Dump(uint64_t identity, Rhi::Format format, uint32_t width, uint32_t height, const uint8_t* texels, size_t bytes);

    // DDS files (tested by material_overrides_test.cpp). Read: false (error set) for a format
    // the renderer cannot sample. Write: empty for a format DDS cannot hold.
    static bool ReadDds(const std::vector<uint8_t>& file, Image& out, std::string& error);
    static std::vector<uint8_t> WriteDds(Rhi::Format format, uint32_t width, uint32_t height, const uint8_t* texels, size_t bytes);
    // Material .ini text; false (error set) on a line it does not understand.
    static bool ParseMaterial(const std::string& text, Material& out, std::string& error);

private:
    bool m_have_dir = false;
    size_t m_neural_files = 0;
    std::filesystem::path m_dir, m_dump_dir;
    std::unordered_map<uint64_t, Entry> m_entries;
    std::unordered_map<uint64_t, bool> m_dumped;
    uint32_t m_dumps = 0;
    std::unique_ptr<Rhi::FileStreamer> m_streamer;
    NeuralDecoder m_neural;
    struct Read
    {
        uint64_t ticket = 0;
        std::vector<uint8_t> file; // the read's destination
        std::filesystem::path path;
        double started = 0;        // seconds (steady clock)
    };
    std::unordered_map<uint64_t, Read> m_reads; // by identity
    uint32_t m_streamed = 0;
    uint64_t m_streamed_bytes = 0;
    double m_streamed_seconds = 0;
};
