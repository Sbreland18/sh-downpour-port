// ntc_pack: makes material overrides' Neural Texture Compression files (docs/phase5-rt.md
// "Neural Texture Compression"; runtime/gpu/material_overrides.h).
//
//   ntc_pack [--bpp B] [--steps N] [--verify] IN.dds [OUT.ntc]
//   ntc_pack [--bpp B] [--steps N] [--verify] DIR
//
// IN.dds is a replacement texture as material overrides read it (32-bit RGBA or BGRA; block-
// compressed files must be saved uncompressed first). OUT.ntc defaults to IN with .ntc; with a
// folder, every 32-bit .dds in it is packed next to itself. --bpp: the bits per texel to aim
// for (default 4; a 32-bit texture is 32, BC7 is 8). --steps: training steps (default 20000).
//
// Compression runs on CUDA (LibNTC, NVIDIA GPUs, built only with the CUDA redistributable in
// runtime/thirdparty/cuda). The texels are packed as stored, linear, so the game decodes the
// same bytes it would have uploaded. The file keeps Int8 weights for the game's decoder.
//
// --verify decodes each file back twice: with LibNTC on CUDA (its PSNR against the original)
// and with the game's own D3D12 decoder (gpu/d3d12/d3d12_ntc.cpp, the Int8 / DP4a shader),
// and reports how far the two decodes and the original are apart.

#include "material_overrides.h"

#include "d3d12/d3d12_upscalers.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <libntc/ntc.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    using Microsoft::WRL::ComPtr;
    namespace fs = std::filesystem;

    struct Options
    {
        float bpp = 4.0f;
        int steps = 20000;
        bool verify = false;
    };

    bool ReadAll(const fs::path& path, std::vector<uint8_t>& out)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f)
            return false;
        out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        return true;
    }

    std::string Why(const char* what, ntc::Status s)
    {
        const char* detail = ntc::GetLastErrorMessage();
        return std::string(what) + ": " + ntc::StatusToString(s) + (detail != nullptr && *detail ? std::string(" (") + detail + ")" : "");
    }

    double Psnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int& max_diff)
    {
        double sum = 0;
        max_diff = 0;
        for (size_t i = 0; i < a.size(); i++)
        {
            const int d = int(a[i]) - int(b[i]);
            sum += double(d) * d;
            max_diff = std::max(max_diff, std::abs(d));
        }
        const double mse = sum / double(a.size()) / (255.0 * 255.0);
        return mse > 0 ? 10.0 * std::log10(1.0 / mse) : 99.0;
    }

    // The game's decoder, on the first D3D12 adapter that takes it.
    struct D3D12Decode
    {
        ComPtr<ID3D12Device> device;
        ComPtr<ID3D12CommandQueue> queue;
        std::unique_ptr<Rhi::D3D12::NeuralTextureDecoder> decoder;

        bool Init(std::string& error)
        {
            if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device))))
            {
                error = "no D3D12 device";
                return false;
            }
            D3D12_COMMAND_QUEUE_DESC qd = {};
            qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue))))
            {
                error = "no D3D12 queue";
                return false;
            }
            decoder = Rhi::D3D12::CreateNtcDecoder(device.Get(), queue.Get(), error);
            return decoder != nullptr;
        }
    };

    bool Pack(ntc::IContext& context, const fs::path& in, const fs::path& out, const Options& o, D3D12Decode* d3d12)
    {
        std::vector<uint8_t> file;
        MaterialOverrides::Image image;
        std::string error;
        if (!ReadAll(in, file))
        {
            std::fprintf(stderr, "%s: cannot be read\n", in.string().c_str());
            return false;
        }
        if (!MaterialOverrides::ReadDds(file, image, error))
        {
            std::fprintf(stderr, "%s: %s\n", in.string().c_str(), error.c_str());
            return false;
        }
        if (image.format != Rhi::Format::R8G8B8A8_UNORM)
        {
            std::fprintf(stderr, "%s: block-compressed; save it as 32-bit RGBA first\n", in.string().c_str());
            return false;
        }
        const auto started = std::chrono::steady_clock::now();
        ntc::TextureSetDesc desc;
        desc.width = int(image.width);
        desc.height = int(image.height);
        desc.channels = 4;
        desc.mips = 1;
        ntc::TextureSetFeatures features;
        features.separateRefOutData = true; // keep the original to measure the decode against
        ntc::TextureSetWrapper set(&context);
        ntc::Status s = context.CreateTextureSet(desc, features, set.ptr());
        float actual_bpp = 0;
        ntc::LatentShape shape;
        if (s == ntc::Status::Ok)
            s = ntc::PickLatentShape(o.bpp, actual_bpp, shape);
        if (s == ntc::Status::Ok)
            s = set->SetLatentShape(shape);
        if (s != ntc::Status::Ok)
        {
            std::fprintf(stderr, "%s: %s\n", in.string().c_str(), Why("the texture set", s).c_str());
            return false;
        }
        ntc::ITextureMetadata* texture = set->AddTexture();
        texture->SetName(in.stem().string().c_str());
        texture->SetChannels(0, 4);
        texture->SetChannelFormat(ntc::ChannelFormat::UNORM8);
        texture->SetRgbColorSpace(ntc::ColorSpace::Linear);
        texture->SetAlphaColorSpace(ntc::ColorSpace::Linear);
        ntc::WriteChannelsParameters wp;
        wp.firstChannel = 0;
        wp.numChannels = 4;
        wp.pData = image.data.data();
        wp.addressSpace = ntc::AddressSpace::Host;
        wp.width = desc.width;
        wp.height = desc.height;
        wp.pixelStride = 4;
        wp.rowPitch = image.row_pitch;
        wp.channelFormat = ntc::ChannelFormat::UNORM8;
        s = set->WriteChannels(wp);
        ntc::CompressionSettings settings;
        settings.trainingSteps = o.steps;
        settings.randomSeed = 1; // the same file from the same texture
        if (s == ntc::Status::Ok)
            s = set->BeginCompression(settings);
        ntc::CompressionStats stats;
        while (s == ntc::Status::Ok || s == ntc::Status::Incomplete)
        {
            s = set->RunCompressionSteps(&stats);
            if (s == ntc::Status::Incomplete)
                std::printf("\r  %s: step %d of %d, %.1f dB  ", in.filename().string().c_str(), stats.currentStep, o.steps,
                            double(ntc::LossToPSNR(stats.loss)));
            if (s == ntc::Status::Ok)
                break;
        }
        std::printf("\n");
        if (s == ntc::Status::Ok)
            s = set->FinalizeCompression();
        if (s == ntc::Status::Ok)
            s = set->SaveToFile(out.string().c_str());
        if (s != ntc::Status::Ok)
        {
            std::fprintf(stderr, "%s: %s\n", in.string().c_str(), Why("compression", s).c_str());
            return false;
        }
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        std::error_code ec;
        const uintmax_t out_bytes = fs::file_size(out, ec);
        std::printf("  %s -> %s: %ux%u, %.2f bits per texel, %ju bytes (%zu as 32-bit texels), %.1f s\n", in.filename().string().c_str(),
                    out.filename().string().c_str(), image.width, image.height, double(actual_bpp), out_bytes, image.data.size(), seconds);
        if (!o.verify)
            return true;

        // CUDA decode, Int8 weights (what the game's shader uses), against the original.
        ntc::DecompressionStats ds;
        s = set->Decompress(&ds, /* useInt8Weights = */ true);
        std::vector<uint8_t> cuda(image.data.size());
        ntc::ReadChannelsParameters rp;
        rp.page = ntc::TextureDataPage::Output;
        rp.firstChannel = 0;
        rp.numChannels = 4;
        rp.pOutData = cuda.data();
        rp.addressSpace = ntc::AddressSpace::Host;
        rp.width = desc.width;
        rp.height = desc.height;
        rp.pixelStride = 4;
        rp.rowPitch = size_t(desc.width) * 4;
        rp.channelFormat = ntc::ChannelFormat::UNORM8;
        rp.useDithering = false;
        if (s == ntc::Status::Ok)
            s = set->ReadChannels(rp);
        if (s != ntc::Status::Ok)
        {
            std::fprintf(stderr, "%s: %s\n", out.string().c_str(), Why("CUDA decode", s).c_str());
            return false;
        }
        int max_diff = 0;
        std::vector<uint8_t> original(image.data.size());
        for (uint32_t y = 0; y < image.height; y++)
            std::memcpy(original.data() + size_t(y) * image.width * 4, image.data.data() + size_t(y) * image.row_pitch, size_t(image.width) * 4);
        const double cuda_psnr = Psnr(original, cuda, max_diff);
        std::printf("  verify: LibNTC on CUDA (Int8): %.2f dB against the original (largest difference %d of 255)\n", cuda_psnr, max_diff);
        if (d3d12 == nullptr)
            return true;
        std::vector<uint8_t> ntc_file;
        Rhi::NeuralTextureImage decoded;
        if (!ReadAll(out, ntc_file) || !d3d12->decoder->Decode(ntc_file.data(), ntc_file.size(), false, decoded, error))
        {
            std::fprintf(stderr, "%s: the game's D3D12 decoder: %s\n", out.string().c_str(), error.c_str());
            return false;
        }
        const std::vector<uint8_t>& game = decoded.texels;
        if (decoded.width != image.width || decoded.height != image.height)
        {
            std::fprintf(stderr, "%s: the game's decoder made %ux%u\n", out.string().c_str(), decoded.width, decoded.height);
            return false;
        }
        int game_diff = 0, between = 0;
        const double game_psnr = Psnr(original, game, game_diff);
        Psnr(cuda, game, between);
        std::printf("  verify: game's D3D12 decoder: %.2f dB against the original (largest difference %d); "
                    "largest difference from the CUDA decode %d of 255\n",
                    game_psnr, game_diff, between);
        // The game's BC7 encoding of the decode (graphics.ini NeuralTexturesBc7).
        Rhi::NeuralTextureImage blocks;
        if (!d3d12->decoder->Decode(ntc_file.data(), ntc_file.size(), true, blocks, error))
        {
            std::fprintf(stderr, "%s: the game's BC7 encoding: %s\n", out.string().c_str(), error.c_str());
            return false;
        }
        if (blocks.bc7)
            std::printf("  verify: game's BC7 encoding: %.2f dB against its decode (colour), %zu KB in video memory against %zu KB\n",
                        blocks.bc7_psnr, blocks.texels.size() / 1024, game.size() / 1024);
        else
            std::printf("  verify: game's BC7 encoding: not used (%ux%u is not a multiple of 4)\n", blocks.width, blocks.height);
        return true;
    }
}

int main(int argc, char** argv)
{
    Options o;
    std::vector<fs::path> paths;
    for (int i = 1; i < argc; i++)
    {
        if (std::strcmp(argv[i], "--bpp") == 0 && i + 1 < argc)
            o.bpp = float(std::atof(argv[++i]));
        else if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc)
            o.steps = std::max(1000, std::atoi(argv[++i]));
        else if (std::strcmp(argv[i], "--verify") == 0)
            o.verify = true;
        else
            paths.emplace_back(argv[i]);
    }
    if (paths.empty() || paths.size() > 2)
    {
        std::fprintf(stderr, "usage: ntc_pack [--bpp B] [--steps N] [--verify] IN.dds [OUT.ntc] | DIR\n");
        return 2;
    }
    ntc::ContextParameters cp;
    ntc::ContextWrapper context;
    const ntc::Status s = ntc::CreateContext(context.ptr(), cp);
    if (s != ntc::Status::Ok)
    {
        std::fprintf(stderr, "%s (compression needs an NVIDIA GPU with CUDA)\n", Why("LibNTC", s).c_str());
        return 1;
    }
    D3D12Decode d3d12;
    std::string error;
    D3D12Decode* game = nullptr;
    if (o.verify)
    {
        if (d3d12.Init(error))
            game = &d3d12;
        else
            std::fprintf(stderr, "verify: the game's decoder is not available (%s); CUDA only\n", error.c_str());
    }
    std::vector<std::pair<fs::path, fs::path>> jobs;
    std::error_code ec;
    if (fs::is_directory(paths[0], ec))
    {
        for (const auto& e : fs::directory_iterator(paths[0], ec))
            if (e.is_regular_file() && (e.path().extension() == ".dds" || e.path().extension() == ".DDS"))
                jobs.emplace_back(e.path(), fs::path(e.path()).replace_extension(".ntc"));
    }
    else
        jobs.emplace_back(paths[0], paths.size() > 1 ? paths[1] : fs::path(paths[0]).replace_extension(".ntc"));
    int failed = 0;
    for (const auto& [in, out] : jobs)
        failed += Pack(*context.Get(), in, out, o, game) ? 0 : 1;
    std::printf("%zu packed, %d failed\n", jobs.size() - size_t(failed), failed);
    return failed == 0 ? 0 : 1;
}
