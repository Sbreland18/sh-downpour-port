#pragma once
// The DLSS 5 slot (CLAUDE.md §5.4 "NVIDIA DLSS 5", docs/phase5-notes.md "DLSS 5 slot").
//
// DLSS 5 is not in the Streamline SDK this port pins (2.14.16): it has no DLSS 5 header, no
// plugin and no model files, and nothing about it is guessed here. What the slot does:
//   - the player may put files from their own authorised NVIDIA SDK in the "dlss5" folder next
//     to the game (never shipped, never downloaded);
//   - with graphics.ini Dlss5 = on, on a GeForce RTX 50 with DLSS available, that folder is
//     added to Streamline's plugin paths. Streamline checks each plugin's NVIDIA signature
//     itself, as it does for the pinned ones;
//   - Streamline is then asked, through its public slIsFeatureSupported, about the one feature
//     ID the pinned SDK declares without an interface (kFeatureDLSS_NR, 1004). The answer is
//     logged. Nothing is evaluated: there is no public interface to call.
// The inputs a neural renderer takes are ready beside it: colour, depth, motion vectors and
// the element masks (element_masks.h).
//
// API-neutral (the folder scan and the gates); runtime/gpu/d3d12/d3d12_streamline.cpp uses it.

#include "render_caps.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Dlss5Slot
{
    struct File
    {
        std::string name;
        uint64_t size = 0;
    };
    struct Contents
    {
        std::filesystem::path folder; // <game folder>/dlss5
        std::vector<File> files;      // regular files in it (not recursive), sorted by name
    };

    Contents Scan(const std::filesystem::path& game_folder);

    // Why the slot stays closed ("" when it opens): the setting, the files, the GPU (NVIDIA
    // GeForce RTX 50), DLSS through Streamline. dlss_known: false while Streamline is not yet
    // up (the D3D12 backend checks the rest first).
    std::string Gate(bool enabled, const Contents& contents, const Rhi::RenderCaps& caps, bool dlss_known = true);

    // The slot's state for the log and PC Settings: "not supplied", "3 files, off", ...
    std::string Describe(const Contents& contents, bool enabled);
} // namespace Dlss5Slot
