#pragma once
// Denoisers for the ray-traced light (Phase 5, docs/phase5-rt.md "Denoising (RtNrd)" and
// "Denoising reflections and shadows"): NVIDIA NRD's ReBLUR (diffuse; diffuse and specular for
// path tracing) and SIGMA (soft shadows), their compute shaders run through the RHI's
// fixed-binding pipelines (Rhi::FixedComputeDesc), so nothing here is D3D12-specific. NRD
// (runtime/thirdparty/nrd, tools/fetch_sdks.py) is optional at build time: without it Create
// fails with a reason.
//
// One instance denoises one rectangle of the screen of a fixed size, keeping its own history
// (RtScene keeps one per tile of the frame: the game's predicated tiling traces and applies
// each tile in turn, so a whole-frame denoise would come too late for the first tiles). A
// shadow instance keeps no history (SIGMA's stabilisation is off: each light's rectangle is
// denoised on its own), so one serves every light, each in the top-left part of its textures
// (Frame::rect_width / rect_height).

#include "rhi.h"

#include <memory>
#include <string>

class NrdDenoiser
{
public:
    enum class Kind : uint8_t
    {
        Diffuse,         // REBLUR_DIFFUSE: radiance -> diffuse
        DiffuseSpecular, // REBLUR_DIFFUSE_SPECULAR: radiance, specular -> diffuse, specular
        Shadow,          // SIGMA_SHADOW: penumbra -> shadow
    };
    // NRD's inputs, made at the instance's size and written by the caller each frame (encoded
    // with NRD's front-end functions, NRD.hlsli, from the generated nrd_hlsl.h):
    struct Inputs
    {
        Rhi::Texture* motion = nullptr;           // RG16F: the previous frame's uv less this one's (uv: 0-1 over the size)
        Rhi::Texture* normal_roughness = nullptr; // R10G10B10A2: NRD_FrontEnd_PackNormalAndRoughness, world normal
        Rhi::Texture* view_z = nullptr;           // R32F: linear view depth (positive), kOutside where nothing to denoise
        Rhi::Texture* radiance = nullptr;         // RGBA16F: REBLUR_FrontEnd_PackRadianceAndNormHitDist (diffuse)
        Rhi::Texture* specular = nullptr;         // RGBA16F: the same, specular (DiffuseSpecular)
        Rhi::Texture* penumbra = nullptr;         // R16F: SIGMA_FrontEnd_PackPenumbra (Shadow)
    };
    // The denoised signals (null where the kind has none).
    struct Outputs
    {
        Rhi::Texture* diffuse = nullptr;  // REBLUR_BackEnd_UnpackRadianceAndNormHitDist
        Rhi::Texture* specular = nullptr; // likewise
        Rhi::Texture* shadow = nullptr;   // SIGMA_BackEnd_UnpackShadow: 1 lit, 0 shadowed
    };
    // Matrices as NRD takes them: column-major, column vectors, not jittered; the world space is
    // the caller's (the same for this frame's and the previous frame's).
    struct Frame
    {
        float view_to_clip[16] = {}, view_to_clip_prev[16] = {};
        float world_to_view[16] = {}, world_to_view_prev[16] = {};
        bool reset = false; // the previous frame's inputs do not continue into this one's
        // The part denoised, from the top-left (0: the whole size). Only for Shadow, whose
        // instance keeps no history.
        uint32_t rect_width = 0, rect_height = 0;
    };
    // REBLUR_FrontEnd_GetNormHitDist's parameters (hit distances are normalised by
    // A + B * viewZ, in world units; ReblurHitDistanceParameters), the view depth beyond which
    // nothing is denoised, and the depth that marks a pixel with nothing there.
    static constexpr float kHitDistanceA = 3.0f, kHitDistanceB = 0.1f, kHitDistanceC = 20.0f;
    static constexpr float kRange = 100000.0f, kOutside = 1.0e7f;

    // nullptr (error set) without NRD in the build or if its pipelines do not build.
    static std::unique_ptr<NrdDenoiser> Create(Rhi::Device& device, Kind kind, uint32_t width, uint32_t height, std::string& error);
    ~NrdDenoiser();
    NrdDenoiser(const NrdDenoiser&) = delete;
    NrdDenoiser& operator=(const NrdDenoiser&) = delete;

    Kind GetKind() const;
    uint32_t Width() const;
    uint32_t Height() const;
    const Inputs& GetInputs() const;
    // Records the denoiser's dispatches (PIX markers per pass); its outputs, or nullptr if it
    // could not run (logged once).
    const Outputs* Denoise(const Frame& frame);

    struct Impl;

private:
    explicit NrdDenoiser(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> m_impl;
};
