#include "drawn_meshes.h"

#include "file_reader.h"
#include "text.h"

#include <cmath>

namespace Native::Scene
{
    namespace
    {
        // Values of the game's own console have the highest byte first, whole words of colors and directions too.
        std::array<uint8_t, 4> LowestFirst(ByteReader& in)
        {
            const auto b = in.Take(4);
            return { b[3], b[2], b[1], b[0] };
        }
        std::array<uint8_t, 4> Color(ByteReader& in) // a word of alpha, red, green and blue
        {
            const auto b = in.Take(4);
            return { b[1], b[2], b[3], b[0] };
        }

        // Past the variables of a class that no script knows; the whole number with that name
        int32_t PassVariables(FileReader& in, std::u16string_view wanted)
        {
            int32_t number = 0;
            in.Skip(4);
            for (std::u16string name = in.Word(); name != u"None"; name = in.Word())
            {
                const std::u16string type = in.Word();
                const uint32_t size = in.U32();
                in.Skip(4 + (type == u"StructProperty" || type == u"ByteProperty" ? 8 : type == u"BoolProperty" ? 1 : 0));
                if (type == u"IntProperty" && size == 4 && Folded(name) == wanted)
                    number = in.I32();
                else
                    in.Skip(size);
            }
            return number;
        }

        std::vector<std::array<uint8_t, 4>> Colors(FileReader& in) // 8273FF38
        {
            std::vector<std::array<uint8_t, 4>> colors;
            const uint32_t size = in.U32(), count = in.U32();
            if (count == 0)
                return colors;
            uint32_t stored = 0;
            ByteReader values = in.Values(size, stored);
            if (size != 4 || stored != count)
                throw FormatError("colors of corners of another size");
            for (uint32_t i = 0; i < count; i++)
                colors.push_back(Color(values));
            return colors;
        }

        void Corners(FileReader& in, DrawnLevel& level) // 82740F68
        {
            level.picture_sets = in.U32();
            const uint32_t size = in.U32(), count = in.U32();
            const bool exact = in.U32() != 0;
            uint32_t stored = 0;
            ByteReader values = in.Values(size, stored);
            if (level.picture_sets == 0 || level.picture_sets > 4 || size != 8 + level.picture_sets * (exact ? 8 : 4) || stored != count || count != level.corners)
                throw FormatError("corners of a mesh that do not fit together");
            for (uint32_t i = 0; i < count; i++)
            {
                level.along.push_back(LowestFirst(values));
                level.away.push_back(LowestFirst(values));
                for (uint32_t set = 0; set < level.picture_sets; set++)
                {
                    std::array<float, 2>& place = level.picture_places.emplace_back();
                    for (float& x : place)
                        x = exact ? std::bit_cast<float>(values.U32()) : SmallNumber(values.U16());
                }
            }
        }

        DrawnLevel Level(FileReader& in) // 827418C0
        {
            DrawnLevel level;
            in.SkipBulk(); // the triangles as they were made
            for (uint32_t left = in.Count(41); left-- > 0;) // 827570C8
            {
                DrawnPart& part = level.parts.emplace_back();
                part.material = in.Object();
                in.Skip(8); // whether one can run into it, now and before
                part.throws_shadow = in.U32() != 0;
                part.first = in.U32(), part.triangles = in.U32();
                part.lowest = in.U32(), part.highest = in.U32();
                part.number = in.I32();
                in.SkipList(8); // which pieces are together
                if (in.Take(1)[0] != 0)
                    throw FormatError("a mesh for another console");
            }
            const uint32_t size = in.U32();
            level.corners = in.U32();
            uint32_t stored = 0;
            ByteReader places = in.Values(size, stored);
            if (size != 12 || stored != level.corners)
                throw FormatError("places of corners of another size");
            for (uint32_t i = 0; i < level.corners; i++)
            {
                const auto real = [&] { return std::bit_cast<float>(places.U32()); };
                const float x = real(), y = real(), z = real();
                level.places.push_back({ x, y, z });
            }
            Corners(in, level);
            level.colors = Colors(in);
            if (in.U32() != level.corners || (!level.colors.empty() && level.colors.size() != level.corners))
                throw FormatError("a mesh whose number of corners is not one");
            uint32_t count = 0;
            ByteReader order = in.Values(2, count);
            for (uint32_t i = 0; i < count; i++)
            {
                level.order.push_back(order.U16());
                if (level.order.back() >= level.corners)
                    throw FormatError("a triangle with a corner that its mesh does not have");
            }
            for (const DrawnPart& part : level.parts)
            {
                if (part.first > count || part.triangles > (count - part.first) / 3)
                    throw FormatError("a part of a mesh with triangles that it does not have");
            }
            in.SkipValues(); // the edges
            return level;
        }

        const PackageExport* EntryOf(ScriptMachine& m, const ScriptObject& object)
        {
            return object.stored ? &m.Program().PackageAt(object.stored.package).Exports()[size_t(object.stored.object) - 1] : nullptr;
        }

        // 82319BF8. What is in another file or packed is not among what is asked for here.
        std::span<const uint8_t> Kept(FileReader& in)
        {
            const uint32_t kind = in.U32(), count = in.U32(), size = in.U32();
            in.Skip(4);
            if (kind & ~0x20u || (kind & 0x20u && size != 0 && size != 0xFFFFFFFF))
                throw FormatError("stored light that is somewhere else");
            (void)count;
            return kind & 0x20u ? std::span<const uint8_t>{} : in.Take(size);
        }

        StoredLight Light(FileReader& in) // 8260F1D8
        {
            StoredLight light;
            const uint32_t kind = in.U32();
            if (kind > StoredLight::Pictures)
                throw FormatError("stored light of a kind that is not known");
            light.kind = StoredLight::Kind(kind);
            if (light.kind == StoredLight::None)
                return light;
            in.SkipList(16); // the numbers of the lights that are in it
            if (light.kind == StoredLight::OnCorners) // 8260EC20
            {
                in.Skip(4); // whose it is
                ByteReader both(Kept(in));
                while (both.Left() >= 8)
                {
                    const auto first = Color(both), second = Color(both);
                    light.with_direction.push_back({ first[0], first[1], first[2], first[3], second[0], second[1], second[2], second[3] });
                }
                for (Vector& strength : light.strength)
                    strength = in.Place();
                ByteReader plain(Kept(in));
                while (plain.Left() >= 4)
                    light.plain.push_back(Color(plain));
                return light;
            }
            for (size_t i = 0; i < light.pictures.size(); i++) // 8260E230
                light.pictures[i] = in.Object(), light.strength[i] = in.Place();
            for (float* const x : { &light.scale[0], &light.scale[1], &light.start[0], &light.start[1] })
                *x = in.Real();
            return light;
        }
    }

    float SmallNumber(uint16_t bits)
    {
        const uint32_t power = bits >> 10 & 31, rest = bits & 1023;
        const float value = power == 0 ? std::ldexp(float(rest), -24) : std::ldexp(float(rest | 1024), int(power) - 25);
        return bits & 0x8000 ? -value : value;
    }

    DrawnMesh ReadDrawnMesh(ScriptMachine& m, const ScriptObject& mesh)
    {
        DrawnMesh drawn;
        const PackageExport* const entry = EntryOf(m, mesh);
        if (!entry)
            throw FormatError("a mesh that is in no package");
        FileReader in(m, mesh.stored.package, m.Program().PackageAt(mesh.stored.package).Data(*entry), 0);
        drawn.light_set = PassVariables(in, u"lightmapcoordinateindex");
        drawn.middle = in.Place(), drawn.half = in.Place(), drawn.radius = in.Real();
        in.Skip(4);                          // bodies
        in.SkipValues(), in.SkipValues();    // for running into it
        in.Skip(4);                          // the version
        for (uint32_t left = in.Count(1); left-- > 0;)
            drawn.levels.push_back(Level(in));
        return drawn;
    }

    std::vector<ComponentLevel> ReadComponentLevels(ScriptMachine& m, const ScriptObject& component)
    {
        std::vector<ComponentLevel> levels;
        const PackageExport* const entry = EntryOf(m, component);
        if (!entry || component.engine_data == 0)
            return levels;
        const std::span<const uint8_t> data = m.Program().PackageAt(component.stored.package).Data(*entry);
        if (component.engine_data > data.size())
            throw FormatError("a component whose file is shorter than what it has read");
        FileReader in(m, component.stored.package, data, data.size() - component.engine_data);
        for (uint32_t left = in.Count(13); left-- > 0;) // 82756888
        {
            ComponentLevel& level = levels.emplace_back();
            for (auto* const list : { &level.shadow_pictures, &level.shadow_corners })
            {
                for (uint32_t n = in.Count(4); n-- > 0;)
                    list->push_back(in.Object());
            }
            level.light = Light(in);
            if (in.Take(1)[0] != 0)
                level.colors = Colors(in);
        }
        return levels;
    }
}
