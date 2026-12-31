#include "pictures.h"

#include "byte_reader.h"

#include <algorithm>
#include <bit>
#include <iterator>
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
            static constexpr uint32_t kElsewhere = 0x01, kNone = 0x20, kPacked = 0x80;
            uint32_t flags = 0, size = 0, where = 0;
            std::span<const uint8_t> bytes;
        };
        Kept ReadKept(ByteReader& in)
        {
            Kept kept;
            kept.flags = in.U32();
            in.U32();
            kept.size = in.U32(), kept.where = in.U32();
            if (!(kept.flags & (Kept::kElsewhere | Kept::kNone)))
                kept.bytes = in.Take(kept.size);
            return kept;
        }

        uint32_t Power(uint32_t v) { return uint32_t(std::bit_width(v - 1)); }

        // One size of a picture from the console's tiles. `whole_width`: of the size whose tiles they are
        void Untile(PictureData& picture, const Layout& layout, std::span<const uint8_t> from, uint32_t whole_width, uint32_t left, uint32_t top)
        {
            const uint32_t side = layout.side, size = layout.block_size;
            const uint32_t wide = (picture.width + side - 1) / side, high = (picture.height + side - 1) / side, pitch = ((whole_width + side - 1) / side + 31) & ~31u;
            left /= side, top /= side;
            picture.bytes.resize(size_t(wide) * high * size);
            uint8_t* to = picture.bytes.data();
            for (uint32_t y = 0; y < high; y++)
                for (uint32_t x = 0; x < wide; x++, to += size)
                {
                    const size_t at = TiledPlace(left + x, top + y, pitch, size);
                    if (at + size > from.size())
                        throw FormatError("a picture that ends early");
                    for (uint32_t i = 0; i < size; i++)
                        to[i] = from[at + (i ^ (layout.value_size - 1))];
                    if (layout.kind == PictureData::Rgba) // stored as blue, green, red, alpha
                        std::swap(to[0], to[2]);
                }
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

    PictureData ReadPicture(const Package& package, const PackageExport& object, const ReadOutside& outside)
    {
        ByteReader in(package.Data(object));
        in.U32();
        PictureData picture;
        std::u16string file;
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
            if (what == u"TextureFileCacheName" && size == 8)
            {
                ByteReader chosen(value);
                file = name(chosen);
            }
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
        picture.kind = layout->kind;
        std::vector<PictureData> sizes;
        for (uint32_t left = in.Count(24); left > 0; left--)
        {
            const Kept kept = ReadKept(in);
            PictureData one;
            one.kind = picture.kind, one.gamma = picture.gamma;
            one.width = in.U32(), one.height = in.U32();
            std::vector<uint8_t> read;
            std::span<const uint8_t> from = kept.bytes;
            if ((kept.flags & Kept::kElsewhere) && !(kept.flags & Kept::kNone) && outside)
            {
                read = outside(file, kept.where, kept.size);
                if (kept.flags & Kept::kPacked)
                {
                    std::vector<uint8_t> unpacked;
                    ByteReader chunk(read);
                    UnpackChunk(chunk, unpacked);
                    read = std::move(unpacked);
                }
                from = read;
            }
            if (from.empty())
                continue;
            if (one.width == 0 || one.height == 0 || one.width > 8192 || one.height > 8192)
                throw FormatError("a picture of an impossible size");
            if (!sizes.empty() && (one.width != std::max(sizes.back().width / 2, layout->side) || one.height != std::max(sizes.back().height / 2, layout->side)))
                break; // not half as large as the one before
            const uint32_t width = one.width, height = one.height;
            const bool last = std::min(Power(width), Power(height)) <= 4, flat = Power(width) > Power(height);
            Untile(one, *layout, from, width, last && !flat ? 16 : 0, last && flat ? 16 : 0);
            sizes.push_back(std::move(one));
            if (!outside)
                break;
            if (last) // the ones after it are in the same tiles
            {
                for (uint32_t less = 1; less < 3 && std::min(width, height) >> less >= layout->side; less++)
                {
                    PictureData& next = sizes.emplace_back();
                    next.kind = picture.kind, next.gamma = picture.gamma;
                    next.width = width >> less, next.height = height >> less;
                    Untile(next, *layout, from, width, flat ? 0 : 16 >> less, flat ? 16 >> less : 0);
                }
                break;
            }
        }
        if (sizes.empty())
            throw FormatError("a picture whose bytes are all in another file");
        picture = std::move(sizes.front());
        picture.smaller.assign(std::make_move_iterator(sizes.begin() + 1), std::make_move_iterator(sizes.end()));
        return picture;
    }
}
