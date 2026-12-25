#pragma once
// Host-side reader for the title's data files, for work the port does ahead of the title, such as
// building shaders at launch (gpu/shader_prebuild.h): loose files, and the compiled shaders inside its
// Unreal Engine 3 packages (SHGame\CookedXenon\*.xxx).
//
// Package (big-endian, version 756; read from the title's files, tools/upk.py lists one):
//   summary   tag 0x9E2A83C1, version, header size, folder name, flags, then count and offset of the
//             names, exports and imports, ..., the compression flags (2: LZX) and the chunk table
//             (unpacked offset, unpacked size, packed offset, packed size). All other offsets count
//             in the unpacked file; the chunks cover everything after the summary.
//   chunk     tag, block size (0x20000), packed and unpacked size, (packed, unpacked) per block, then
//             the blocks, each one XMemCompress call (lzx_decoder.h) of its own.
//   script    the few packages of code are one such chunk over the whole file.
//   ShaderCache object: an i32, a "None" name, a platform byte (2), u32 count and count x (name, u32);
//             then u32 groups, one a shader class: a name, u32 count and count x (16-byte id, u16
//             block, u16 0, u16 offset, u16 size), u32 blocks and blocks x (u32 unpacked, u32 packed, an
//             XMemCompress call). The offset counts in that unpacked block: a D3D shader container.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace GameArchive
{
    // The bytes of the title's file `path`: from the mods folder, else from the game folder.
    // False if there is no such file or it cannot be read.
    bool Read(const std::string& path, std::vector<uint8_t>& out);

    // The names of the title's level and code packages, for ReadPackageShaders.
    std::vector<std::string> Packages();
    // Every compiled shader in a package's ShaderCache objects, as D3D shader containers: `found` is
    // called with each one's bytes. False (with `error`) if the package cannot be read; a package
    // without shaders is not an error. Any thread.
    bool ReadPackageShaders(const std::string& path, const std::function<void(const uint8_t*, size_t)>& found, std::string& error);
}
