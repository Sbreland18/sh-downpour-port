#include "pictures.h"

#include "byte_reader.h"

#include <algorithm>
#include <bit>
#include <map>
#include <string>

namespace Native
{
    namespace
    {
        struct Layout
        {
            PictureData::Kind kind;
            uint32_t block_size, side, value_size; // bytes; texels; bytes that are stored with the highest first
        };
        const std::map<std::u16string, Layout> kFormats{
            { u"PF_DXT1", { PictureData::Dxt1, 8, 4, 2 } },
            { u"PF_DXT3", { PictureData::Dxt3, 16, 4, 2 } },
            { u"PF_DXT5", { PictureData::Dxt5, 16, 4, 2 } },
            { u"PF_G8", { PictureData::Gray, 1, 1, 1 } },
            { u"PF_A8R8G8B8", { PictureData::Rgba, 4, 1, 4 } },
        };
        const Layout& LayoutOf(PictureData::Kind kind)
        {
            return std::find_if(kFormats.begin(), kFormats.end(), [&](const auto& one) { return one.second.kind == kind; })->second;
        }

        struct Kept
        {
            uint32_t flags = 0;
            std::span<const uint8_t> bytes;
        };
        Kept ReadKept(ByteReader& in)
        {
            constexpr uint32_t kElsewhere = 0x01, kNone = 0x20;
            Kept kept;
            kept.flags = in.U32();
            in.U32();
            const uint32_t size = in.U32();
            in.U32();
            if (!(kept.flags & (kElsewhere | kNone)))
                kept.bytes = in.Take(size);
            return kept;
        }
    }

    uint32_t PictureData::RowSize() const
    {
        const Layout& layout = LayoutOf(kind);
        return (width + layout.side - 1) / layout.side * layout.block_size;
    }

    uint32_t TiledPlace(uint32_t x, uint32_t y, uint32_t pitch, uint32_t block_size)
    {
        const uint32_t bits = uint32_t(std::countr_zero(block_size));
        const uint32_t tile = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (bits + 7);
        const uint32_t within = ((x & 7) + ((y & 0xE) << 2)) << bits;
        const uint32_t at = tile + ((within & ~0xFu) << 1) + (within & 0xF) + ((y & 1) << 4);
        return ((at & ~0x1FFu) << 3) + ((y & 16) << 7) + ((at & 0x1C0) << 2) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6) + (at & 0x3F);
    }

    PictureData ReadPicture(const Package& package, const PackageExport& object)
    {
        ByteReader in(package.Data(object));
        in.U32();
        PictureData picture;
        const Layout* layout = &kFormats.at(u"PF_A8R8G8B8"); // that of a texture that says nothing
        const auto name = [&](ByteReader& from) {
            PackageName n;
            n.index = from.U32(), n.number = from.U32();
            if (n.index >= package.Names().size())
                throw FormatError("a name that is not there");
            return package.Text(n);
        };
        for (std::u16string what = name(in); what != u"None"; what = name(in))
        {
            const std::u16string type = name(in);
            const uint32_t size = in.U32();
            in.U32(); // its place in a list
            if (type == u"BoolProperty")
            {
                const uint8_t value = in.Take(1)[0];
                if (what == u"SRGB")
                    picture.gamma = value != 0;
                continue;
            }
            if (type == u"ByteProperty" || type == u"StructProperty")
                name(in); // of what
            const std::span<const uint8_t> value = in.Take(size);
            if (what == u"Format" && size == 8)
            {
                ByteReader chosen(value);
                const std::u16string format = name(chosen);
                const auto found = kFormats.find(format);
                if (found == kFormats.end())
                    throw FormatError("a picture of a kind that is not read: " + std::string(format.begin(), format.end()));
                layout = &found->second;
            }
        }
        ReadKept(in);
        std::span<const uint8_t> from;
        for (uint32_t left = in.Count(24); left > 0 && from.empty(); left--)
        {
            from = ReadKept(in).bytes;
            picture.width = in.U32(), picture.height = in.U32();
        }
        if (from.empty())
            throw FormatError("a picture whose bytes are all in another file");
        if (picture.width == 0 || picture.height == 0 || picture.width > 8192 || picture.height > 8192)
            throw FormatError("a picture of an impossible size");
        picture.kind = layout->kind;

        const uint32_t side = layout->side, size = layout->block_size;
        const uint32_t wide = (picture.width + side - 1) / side, high = (picture.height + side - 1) / side, pitch = (wide + 31) & ~31u;
        const auto power = [](uint32_t v) { return uint32_t(std::bit_width(v - 1)); };
        uint32_t left = 0, top = 0;
        if (std::min(power(picture.width), power(picture.height)) <= 4)
            (power(picture.width) > power(picture.height) ? top : left) = 16 / side;
        picture.bytes.resize(size_t(wide) * high * size);
        uint8_t* to = picture.bytes.data();
        for (uint32_t y = 0; y < high; y++)
            for (uint32_t x = 0; x < wide; x++, to += size)
            {
                const size_t at = TiledPlace(left + x, top + y, pitch, size);
                if (at + size > from.size())
                    throw FormatError("a picture that ends early");
                for (uint32_t i = 0; i < size; i++)
                    to[i] = from[at + (i ^ (layout->value_size - 1))];
                if (layout->kind == PictureData::Rgba) // stored as blue, green, red, alpha
                    std::swap(to[0], to[2]);
            }
        return picture;
    }
}
