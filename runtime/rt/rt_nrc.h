#pragma once
// NVIDIA Neural Radiance Cache in the path tracer (graphics.ini RtNrc, with RtPathTracing;
// docs/phase5-rt.md "Neural Radiance Cache"). The cache itself is the SDK's
// (Rhi::RadianceCache, D3D12, NVIDIA GPUs); this file holds the shaders' side: the SDK's HLSL
// with the bindings and the passes RtScene runs (rt_scene.cpp, TraceRestir and
// OnSceneCaptured).
//
// A frame, with the GI traced tile by tile:
//   first tile       "NRC: begin frame" (the SDK), then "NRC: clear paths": every pixel's
//                    query path and every training path start empty
//   each tile        "NRC: training paths": the training grid's paths that start in the
//                    tile, traced from the pixel's surface for up to kNrcPathVertices
//                    vertices, each lit as the GI lights its hits (one engine light, the
//                    material's emission), written as training records;
//                    the ReSTIR sample pass (NRC_QUERY): its sample's hit becomes a query
//                    (the light leaving it toward the pixel, without that hit's direct light,
//                    which ReSTIR has), in place of the further bounces
//   frame end        "NRC: query and train" (the SDK), then "NRC: resolve": each pixel's
//                    query answer times its path's throughput, into the cache light texture
//   next frame       the ReSTIR resolve adds the cache light, taken from where the pixel's
//                    surface was (one frame late, as the reservoir history)
//
// Without the SDK in the build (tools/fetch_sdks.py) NrcHlsl() is empty and RtNrc reports
// itself unavailable.

#include <cstdint>
#include <string>

namespace RtNrc
{
    constexpr uint32_t kPathVertices = 4;
    // The SDK's HLSL with this port's bindings, for a pass in the given mode ("NRC_QUERY" or
    // "NRC_UPDATE"); to go after the GI shader's declarations. Empty without the SDK.
    std::string Hlsl(const char* mode);
    extern const char kClearMain[];    // NRC: clear paths (both modes)
    extern const char kTrainingMain[]; // NRC: training paths (NRC_UPDATE)
    extern const char kResolveMain[];  // NRC: resolve (NRC_QUERY)
}
