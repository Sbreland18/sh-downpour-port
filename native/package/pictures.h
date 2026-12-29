#pragma once
// The pictures (Texture2D objects) of the game's packages, as a PC's graphics card takes them.
//
// Object: u32, the stored values with their names up to "None", the source picture (kept bytes, none in cooked packages), u32 count of sizes,
// each kept bytes, u32 width, u32 height; then the identity of the file with the larger ones.
//   kept bytes  u32 flags (1: in another file; 0x20: none), u32 size, u32 size there, u32 where; the bytes
// The bytes are as the console's graphics chip reads them: blocks in tiles of 32 x 32, values of 2 or 4 bytes with the highest byte first,
// and a picture with a side of 16 or less set aside in its tile, as the chip has all small sizes in one.

#include "package.h"

#include <cstdint>
#include <span>
#include <vector>

namespace Native
{
    struct PictureData
    {
        enum Kind : uint8_t { Dxt1, Dxt3, Dxt5, Gray, Rgba }; // blocks of 4 x 4 in 8, 16 and 16 bytes; a byte; red, green, blue, alpha
        Kind kind = Rgba;
        bool gamma = true;               // its colors are to be made linear when it is read ("SRGB")
        uint32_t width = 0, height = 0;
        std::vector<uint8_t> bytes;      // row by row
        uint32_t RowSize() const;        // of a row, or of a row of blocks
    };

    // Where a block of `block_size` bytes (a power of 2) is in a picture that is `pitch` blocks wide, a multiple of 32
    uint32_t TiledPlace(uint32_t x, uint32_t y, uint32_t pitch, uint32_t block_size);

    // The largest size that is in the package itself. Throws FormatError.
    PictureData ReadPicture(const Package& package, const PackageExport& object);
}
