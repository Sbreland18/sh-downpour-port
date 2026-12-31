// Pictures of packages made here (no game data): every kind, sizes that end within a tile, small ones that are set aside, larger ones in another file, and damage
#include "pictures.h"

#include "byte_reader.h"
#include "test_shaders.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <random>
#include <set>

using namespace Native;

namespace
{
    int g_failures = 0;
    void Expect(bool good, const char* what)
    {
        if (!good)
            g_failures++, std::printf("not so: %s\n", what);
    }

    struct Wanted
    {
        const char* format;
        uint32_t block, side, width, height;
        uint32_t left = 0, top = 0; // where it is set aside, in blocks
        bool gamma = true, larger_elsewhere = false;
    };
    // A picture whose blocks count up; what is stored has the highest byte of each value first
    std::vector<uint8_t> Make(const Wanted& w, std::vector<uint8_t>& plain)
    {
        TestPackage::Maker m;
        const int32_t object = m.Add("Texture2D", "Lamp", 0);
        TestPackage::Bytes& b = m.Data(object);
        const auto start = [&](const char* name, const char* type, uint32_t size) { m.PutName(b, name), m.PutName(b, type), b.U32(size), b.U32(0); };
        b.U32(0);
        start("SizeX", "IntProperty", 4), b.U32(w.width);
        if (w.format)
            start("Format", "ByteProperty", 8), m.PutName(b, "EPixelFormat"), m.PutName(b, w.format);
        if (!w.gamma)
            start("SRGB", "BoolProperty", 0), b.U8(0);
        start("Place", "StructProperty", 8), m.PutName(b, "Vector2D"), b.U32(1), b.U32(2);
        m.PutName(b, "None");
        for (int i = 0; i < 4; i++)
            b.U32(0);
        b.U32(w.larger_elsewhere ? 2 : 1);
        if (w.larger_elsewhere)
            b.U32(1), b.U32(100), b.U32(100), b.U32(5), b.U32(w.width * 2), b.U32(w.height * 2);
        const uint32_t wide = (w.width + w.side - 1) / w.side, high = (w.height + w.side - 1) / w.side, pitch = (wide + 31) / 32 * 32;
        std::vector<uint8_t> tiled(size_t(pitch) * ((high + 31) / 32 * 32) * w.block, 0xEE);
        plain.clear();
        const uint32_t value = w.side == 4 ? 2 : w.block;
        for (uint32_t y = 0; y < high; y++)
            for (uint32_t x = 0; x < wide; x++)
                for (uint32_t i = 0; i < w.block; i++)
                {
                    const uint8_t v = uint8_t(x * 7 + y * 31 + i * 3);
                    plain.push_back(v);
                    tiled[TiledPlace(x + w.left, y + w.top, pitch, w.block) + (i ^ (value - 1))] = v;
                }
        b.U32(0), b.U32(uint32_t(tiled.size())), b.U32(uint32_t(tiled.size())), b.U32(0);
        b.data.insert(b.data.end(), tiled.begin(), tiled.end());
        b.U32(w.width), b.U32(w.height);
        if (w.block == 4) // blue, green, red, alpha there; red first here
            for (size_t i = 0; i < plain.size(); i += 4)
                std::swap(plain[i], plain[i + 2]);
        return m.Finish();
    }
    PictureData Read(std::vector<uint8_t> file)
    {
        std::string error;
        const std::optional<Package> package = Package::Parse(std::move(file), error);
        if (!package)
            throw FormatError(error);
        return ReadPicture(*package, package->Exports().at(0));
    }
    bool Refused(const std::function<void()>& what)
    {
        try
        {
            what();
        }
        catch (const FormatError&)
        {
            return true;
        }
        return false;
    }
    // A picture of 128 x 64 whose larger sizes are in another file: the first packed, the next as it is; the smallest ones are together
    void CheckSizes()
    {
        const auto block = [](uint32_t less, uint32_t x, uint32_t y) { return uint8_t(less * 50 + x + y * 5); };
        const auto tiles = [&](uint32_t less, uint32_t width, uint32_t height, uint32_t top, std::vector<uint8_t>& to) {
            to.resize(32 * 32 * 8);
            for (uint32_t y = 0; y < height / 4; y++)
                for (uint32_t x = 0; x < width / 4; x++)
                    for (uint32_t i = 0; i < 8; i++)
                        to[TiledPlace(x, y + top / 4, 32, 8) + i] = block(less, x, y);
        };
        std::vector<uint8_t> plain, next, small;
        tiles(0, 128, 64, 0, plain), tiles(1, 64, 32, 0, next), tiles(2, 32, 16, 16, small), tiles(3, 16, 8, 8, small), tiles(4, 8, 4, 4, small);
        const std::vector<uint8_t> packed = TestShaders::Packed(plain);
        TestPackage::Bytes outside;
        outside.data.assign(100, 0xEE);
        outside.U32(0x9E2A83C1), outside.U32(0x20000), outside.U32(uint32_t(packed.size())), outside.U32(uint32_t(plain.size())), outside.U32(uint32_t(packed.size())), outside.U32(uint32_t(plain.size()));
        TestShaders::Put(outside, packed);
        const uint32_t second = uint32_t(outside.data.size());
        TestShaders::Put(outside, next);

        TestPackage::Maker m;
        const int32_t object = m.Add("Texture2D", "Wall", 0);
        TestPackage::Bytes& b = m.Data(object);
        b.U32(0);
        m.PutName(b, "Format"), m.PutName(b, "ByteProperty"), b.U32(8), b.U32(0), m.PutName(b, "EPixelFormat"), m.PutName(b, "PF_DXT1");
        m.PutName(b, "TextureFileCacheName"), m.PutName(b, "NameProperty"), b.U32(8), b.U32(0), m.PutName(b, "Big");
        m.PutName(b, "None");
        for (int i = 0; i < 4; i++)
            b.U32(0);
        b.U32(5);
        b.U32(0x21), b.U32(0), b.U32(0xFFFFFFFF), b.U32(0xFFFFFFFF), b.U32(256), b.U32(128); // it was thrown away
        b.U32(0x81), b.U32(uint32_t(plain.size())), b.U32(second - 100), b.U32(100), b.U32(128), b.U32(64);
        b.U32(0x01), b.U32(uint32_t(next.size())), b.U32(uint32_t(next.size())), b.U32(second), b.U32(64), b.U32(32);
        b.U32(0), b.U32(uint32_t(small.size())), b.U32(uint32_t(small.size())), b.U32(0), TestShaders::Put(b, small), b.U32(32), b.U32(16);
        b.U32(0x21), b.U32(0), b.U32(0xFFFFFFFF), b.U32(0xFFFFFFFF), b.U32(16), b.U32(8);
        std::string error;
        const std::optional<Package> package = Package::Parse(m.Finish(), error);
        const PackageExport& wall = package->Exports().at(0);
        const PictureData alone = ReadPicture(*package, wall);
        Expect(alone.width == 32 && alone.height == 16 && alone.smaller.empty() && alone.bytes[0] == block(2, 0, 0), "without the other file: the largest that is here");
        int asked = 0;
        const PictureData all = ReadPicture(*package, wall, [&](const std::u16string& file, uint32_t where, uint32_t size) {
            Expect(file == u"Big" && size_t(where) + size <= outside.data.size(), "what is asked for");
            asked++;
            return std::vector<uint8_t>(outside.data.begin() + where, outside.data.begin() + where + size);
        });
        Expect(asked == 2 && all.width == 128 && all.smaller.size() == 4, "all sizes");
        for (uint32_t less = 0; less < 5 && less <= all.smaller.size(); less++)
        {
            const PictureData& one = less ? all.smaller[less - 1] : all;
            bool same = one.width == 128u >> less && one.height == 64u >> less && one.bytes.size() == size_t(one.width / 4) * (one.height / 4) * 8;
            for (uint32_t i = 0; same && i < one.bytes.size(); i++)
                same = one.bytes[i] == block(less, i / 8 % (one.width / 4), i / 8 / (one.width / 4));
            Expect(same, "each size as it was");
        }
        Expect(Refused([&] { ReadPicture(*package, wall, [](const std::u16string&, uint32_t, uint32_t size) { return std::vector<uint8_t>(size); }); }), "another file that has something else");
    }
}

int main()
{
    for (const uint32_t size : { 1u, 4u, 8u, 16u })
    {
        std::set<uint32_t> places;
        for (uint32_t y = 0; y < 64; y++)
            for (uint32_t x = 0; x < 128; x++)
                places.insert(TiledPlace(x, y, 128, size));
        Expect(places.size() == 128 * 64 && *places.rbegin() == (128 * 64 - 1) * size, "every block has a place of its own");
    }
    Expect(TiledPlace(1, 0, 32, 16) == 32 && TiledPlace(2, 0, 32, 16) == 256 && TiledPlace(0, 1, 32, 16) == 16 && TiledPlace(1, 0, 32, 4) == 4 && TiledPlace(0, 1, 32, 4) == 16, "the first places");

    CheckSizes();
    using enum PictureData::Kind;
    std::vector<uint8_t> plain;
    const std::pair<Wanted, PictureData::Kind> all[] = {
        { { "PF_DXT5", 16, 4, 256, 128 }, Dxt5 }, { { "PF_DXT1", 8, 4, 128, 32, 0, 0, false }, Dxt1 }, { { "PF_DXT3", 16, 4, 160, 40 }, Dxt3 }, { { "PF_G8", 1, 1, 100, 60 }, Gray }, { { nullptr, 4, 1, 64, 64 }, Rgba },
        { { "PF_DXT5", 16, 4, 512, 16, 0, 4 }, Dxt5 }, { { "PF_A8R8G8B8", 4, 1, 256, 1, 0, 16 }, Rgba }, { { "PF_DXT1", 8, 4, 16, 16, 4, 0 }, Dxt1 }, { { "PF_DXT1", 8, 4, 64, 64, 0, 0, true, true }, Dxt1 },
    };
    for (const auto& [wanted, kind] : all)
    {
        const PictureData p = Read(Make(wanted, plain));
        Expect(p.kind == kind && p.width == wanted.width && p.height == wanted.height && p.gamma == wanted.gamma && p.bytes == plain && p.bytes.size() == size_t(p.RowSize()) * ((p.height + wanted.side - 1) / wanted.side), wanted.format ? wanted.format : "no format");
    }
    Expect(Refused([&] { Read(Make({ "PF_V8U8", 2, 1, 64, 64 }, plain)); }), "a kind that is not read");

    // Damage is refused, and nothing else happens
    std::mt19937 random(5);
    const std::vector<uint8_t> good = Make({ "PF_DXT5", 16, 4, 64, 64 }, plain);
    const size_t object = std::search(good.begin(), good.end(), std::begin("Lamp"), std::end("Lamp")) - good.begin();
    for (int i = 0; i < 3000; i++)
    {
        std::vector<uint8_t> bad = good;
        bad[object + random() % (std::min<size_t>(700, bad.size() - object))] = uint8_t(random());
        try
        {
            Read(std::move(bad));
        }
        catch (const FormatError&)
        {
        }
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
