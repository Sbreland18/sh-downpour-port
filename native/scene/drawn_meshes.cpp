#include "drawn_meshes.h"

#include "file_reader.h"
#include "poses.h"
#include "text.h"

#include <algorithm>
#include <bit>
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

        struct Group // 8272AA00
        {
            uint32_t first = 0, corners = 0;
            std::vector<uint16_t> bones;
        };
        std::vector<DrawnPart> Sections(FileReader& in) // 8272ACA8
        {
            std::vector<DrawnPart> parts;
            for (uint32_t left = in.Count(11); left-- > 0;)
            {
                DrawnPart& part = parts.emplace_back();
                part.number = in.U16(), part.group = in.U16();
                part.first = in.U32(), part.triangles = in.U16();
                in.Skip(1); // in which order its triangles are
            }
            return parts;
        }
        std::vector<Group> Groups(FileReader& in) // 8272AAC8
        {
            std::vector<Group> groups;
            for (uint32_t left = in.Count(28); left-- > 0;)
            {
                Group& group = groups.emplace_back();
                group.first = in.U32();
                in.SkipList(61), in.SkipList(68); // corners as they were made
                for (uint32_t n = in.Count(2); n-- > 0;)
                    group.bones.push_back(in.U16());
                const uint32_t by_one = in.U32(), by_more = in.U32();
                group.corners = by_one + by_more;
                in.Skip(4); // how many bones move a corner at most
            }
            return groups;
        }

        // Three parts of a direction in 11, 11 and 10 bits, each from -1 to 1
        Vector Packed(uint32_t bits)
        {
            const auto part = [&](int from, int size) {
                const int32_t value = int32_t(bits << (32 - from - size)) >> (32 - size);
                return std::max(float(value) / float((1 << (size - 1)) - 1), -1.0f);
            };
            return { part(0, 11), part(11, 11), part(22, 10) };
        }

        DrawnLevel SkinLevel(FileReader& in, bool with_colors) // 82719CD8
        {
            DrawnLevel level;
            level.parts = Sections(in);
            uint32_t count = 0;
            ByteReader order = in.Values(2, count);
            for (uint32_t i = 0; i < count; i++)
                level.order.push_back(order.U16());
            in.SkipList(2); // the bones of the parts that are left
            const std::vector<Group> groups = Groups(in);
            in.Skip(4);
            level.corners = in.U32();
            in.Bytes(); // the bones
            in.SkipBulk();
            level.picture_sets = in.U32();

            // 827184A0
            in.Skip(4);
            const bool exact = in.U32() != 0, packed = in.U32() != 0;
            const Vector size = in.Place(), start = in.Place();
            if (packed)
                level.size = size, level.start = start;
            if (level.picture_sets == 0 || level.picture_sets > 4)
                throw FormatError("a mesh with bones and too many pictures");
            uint32_t stored = 0;
            ByteReader values = in.Values(16 + (packed ? 4 : 12) + level.picture_sets * (exact ? 8 : 4), stored);
            if (stored != level.corners)
                throw FormatError("a mesh whose number of corners is not one");
            const auto real = [&] { return std::bit_cast<float>(values.U32()); };
            for (uint32_t i = 0; i < stored; i++)
            {
                for (auto* const list : { &level.along, &level.away, &level.bones, &level.weights })
                    list->push_back(LowestFirst(values));
                if (packed)
                    level.places.push_back(Packed(values.U32()));
                else
                {
                    const float x = real(), y = real(), z = real();
                    level.places.push_back({ x, y, z });
                }
                for (uint32_t set = 0; set < level.picture_sets; set++)
                {
                    std::array<float, 2>& place = level.picture_places.emplace_back();
                    for (float& x : place)
                        x = exact ? real() : SmallNumber(values.U16());
                }
            }
            if (with_colors)
            {
                ByteReader colors = in.Values(4, stored);
                for (uint32_t i = 0; i < stored; i++)
                    level.colors.push_back(Color(colors));
                if (stored != 0 && stored != level.corners)
                    throw FormatError("colors of corners that a mesh does not have");
            }
            for (uint32_t weights = in.Count(18); weights-- > 0;) // 8272A6F8: other weights, for meshes that come together
            {
                in.SkipList(8);
                for (uint32_t pairs = in.Count(12); pairs-- > 0;)
                    in.Skip(8), in.SkipList(2);
                Sections(in), Groups(in), in.Bytes(), in.Skip(1);
            }

            for (const Group& group : groups)
            {
                if (group.first > level.corners || group.corners > level.corners - group.first)
                    throw FormatError("a group of bones with corners that its mesh does not have");
                for (uint32_t i = group.first; i < group.first + group.corners; i++)
                {
                    for (size_t k = 0; k < 4; k++)
                    {
                        if (level.weights[i][k] != 0 && level.bones[i][k] >= group.bones.size())
                            throw FormatError("a corner that a bone of another group moves");
                    }
                }
                level.groups.push_back(group.bones);
            }
            for (DrawnPart& part : level.parts)
            {
                if (part.group >= groups.size() || part.first > count || part.triangles > (count - part.first) / 3)
                    throw FormatError("a part of a mesh with triangles that it does not have");
                const Group& group = groups[part.group];
                for (uint32_t i = part.first; i < part.first + part.triangles * 3; i++)
                {
                    if (level.order[i] < group.first || level.order[i] - group.first >= group.corners)
                        throw FormatError("a triangle with a corner that its part does not have");
                }
                part.lowest = group.first, part.highest = group.first + group.corners - 1;
            }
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

    DrawnMesh ReadDrawnSkin(ScriptMachine& m, ScriptObject& mesh)
    {
        DrawnMesh drawn;
        const PackageExport* const entry = EntryOf(m, mesh);
        if (!entry)
            throw FormatError("a mesh that is in no package");
        const std::span<const uint8_t> data = m.Program().PackageAt(mesh.stored.package).Data(*entry);
        if (mesh.engine_data > data.size())
            throw FormatError("a mesh whose file is shorter than what it has read");
        FileReader in(m, mesh.stored.package, data, data.size() - mesh.engine_data);
        drawn.middle = in.Place(), drawn.half = in.Place(), drawn.radius = in.Real();
        std::vector<ScriptObject*> materials(in.Count(4));
        for (ScriptObject*& one : materials)
            one = in.Object();
        in.Skip(12 + 12);  // where it stands in its component
        std::vector<BoneAtom> bones;
        for (uint32_t left = in.Count(52); left-- > 0;) // 8272A7F0
        {
            in.Skip(12);
            BoneAtom rest;
            rest.turn = OfLengthOne(in.Turn()), rest.place = in.Place();
            in.Skip(4);
            const uint32_t carrier = in.U32();
            in.Skip(4);
            if (!bones.empty() && carrier >= bones.size())
                throw FormatError("a bone before the one that carries it");
            bones.push_back(bones.empty() ? rest : Carried(bones[carrier], rest));
            const Quaternion back{ -bones.back().turn.x, -bones.back().turn.y, -bones.back().turn.z, bones.back().turn.w };
            const Vector& place = bones.back().place;
            drawn.to_bones.push_back({ back, Turned(back, Vector{ -place.x, -place.y, -place.z }), 1 });
        }
        in.Skip(4);
        for (uint32_t left = in.Count(4); left-- > 0;)
        {
            drawn.levels.push_back(SkinLevel(in, Field<bool>(m, mesh, u"bHasVertexColors")));
            for (DrawnPart& part : drawn.levels.back().parts)
                part.material = size_t(part.number) < materials.size() ? materials[size_t(part.number)] : nullptr;
        }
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

    namespace
    {
        // The light of a component that keeps it behind lists of things of these sizes
        std::vector<ComponentLevel> LightBehind(ScriptMachine& m, const ScriptObject& component, std::initializer_list<size_t> lists)
        {
            std::vector<ComponentLevel> levels;
            const PackageExport* const entry = EntryOf(m, component);
            if (!entry || component.engine_data == 0)
                return levels;
            const std::span<const uint8_t> data = m.Program().PackageAt(component.stored.package).Data(*entry);
            if (component.engine_data > data.size())
                throw FormatError("a component whose file is shorter than what it has read");
            FileReader in(m, component.stored.package, data, data.size() - component.engine_data);
            for (const size_t size : lists)
                in.SkipList(size);
            levels.emplace_back().light = Light(in);
            return levels;
        }
    }

    // Before it: its places in the world, its boxes, and how high and low its squares are
    std::vector<ComponentLevel> ReadGroundLight(ScriptMachine& m, const ScriptObject& component) { return LightBehind(m, component, { 12, 37, 12 }); }
    std::vector<ComponentLevel> ReadWaterLight(ScriptMachine& m, const ScriptObject& component) { return LightBehind(m, component, {}); }

    namespace
    {
        struct Walls // an Engine.Model
        {
            struct Side
            {
                uint32_t surface = 0, first = 0, corners = 0;
                std::array<uint8_t, 2> zones{};
            };
            std::vector<Side> sides;
            std::vector<uint32_t> flags; // of its surfaces
            DrawnLevel level;
        };

        Walls ReadWalls(FileReader& in) // 82618AB0
        {
            Walls walls;
            PassVariables(in, u"");
            in.Skip(28);                         // the box and the ball around it
            in.SkipValues(), in.SkipValues();    // directions and points
            uint32_t count = 0;
            ByteReader sides = in.Values(64, count);
            for (uint32_t i = 0; i < count; i++)
            {
                Walls::Side& side = walls.sides.emplace_back();
                sides.Skip(20);
                side.surface = sides.U32(), side.first = sides.U32();
                sides.Skip(24);
                const auto bytes = sides.Take(4);
                side.zones = { bytes[0], bytes[1] }, side.corners = bytes[2];
                sides.Skip(8);
            }
            in.Skip(4);
            for (uint32_t left = in.Count(60); left-- > 0;)
                in.Skip(4), walls.flags.push_back(in.U32()), in.Skip(52);
            in.SkipValues();                     // which points they have
            in.Skip(4);
            in.Skip(size_t(in.Count(24)) * 24);  // zones
            in.Skip(4);                          // polygons
            in.SkipValues(), in.SkipValues();    // its convex parts, and what is in which
            in.Skip(8);
            in.SkipValues();                     // openings
            in.Skip(4);
            DrawnLevel& level = walls.level;
            ByteReader corners = in.Values(36, level.corners);
            level.picture_sets = 2;
            for (uint32_t i = 0; i < level.corners; i++)
            {
                const auto real = [&] { return std::bit_cast<float>(corners.U32()); };
                const float x = real(), y = real(), z = real();
                level.places.push_back({ x, y, z });
                level.along.push_back(LowestFirst(corners)), level.away.push_back(LowestFirst(corners));
                for (int set = 0; set < 2; set++)
                {
                    const float across = real(), down = real();
                    level.picture_places.push_back({ across, down });
                }
            }
            return walls;
        }

        // 8261DAC0: the triangles of a part. Corners are in a fan, and a side that is seen from behind too has them twice.
        void AddPart(Walls& walls, DrawnPart part, const std::vector<uint16_t>& nodes, int32_t zone)
        {
            constexpr uint32_t kUnseen = 0x04000000, kBothSides = 0x100;
            DrawnLevel& level = walls.level;
            part.first = uint32_t(level.order.size()), part.lowest = UINT32_MAX;
            for (const uint16_t n : nodes)
            {
                const Walls::Side& side = n < walls.sides.size() ? walls.sides[n] : throw FormatError("a side that walls do not have");
                const uint32_t flags = side.surface < walls.flags.size() ? walls.flags[side.surface] : throw FormatError("a side of walls without a surface");
                if (flags & kUnseen)
                    continue;
                for (uint32_t behind = 0; behind < (flags & kBothSides ? 2u : 1u); behind++)
                {
                    if (zone != -1 && side.zones[1 - behind] != zone)
                        continue;
                    const uint32_t first = side.first + behind * side.corners;
                    if (side.corners == 0 || first + side.corners > std::min(level.corners, 0x10000u))
                        throw FormatError("a side with corners that its walls do not have");
                    for (uint32_t i = 2; i < side.corners; i++, part.triangles++)
                        for (const uint32_t corner : { first, first + i, first + i - 1 })
                            level.order.push_back(uint16_t(corner));
                    part.lowest = std::min(part.lowest, first), part.highest = std::max(part.highest, first + side.corners - 1);
                }
            }
            part.lowest = std::min(part.lowest, part.highest);
            level.parts.push_back(part);
        }
    }

    DrawnWalls ReadDrawnWalls(ScriptMachine& m, ScriptObject& component) // 8261C210
    {
        const PackageExport* const entry = EntryOf(m, component);
        if (!entry)
            throw FormatError("walls that are in no package");
        const std::span<const uint8_t> data = m.Program().PackageAt(component.stored.package).Data(*entry);
        if (component.engine_data == 0 || component.engine_data > data.size())
            throw FormatError("a component whose file is shorter than what it has read");
        FileReader in(m, component.stored.package, data, data.size() - component.engine_data);
        ScriptObject* const model = in.Object();
        const PackageExport* const of_model = model ? EntryOf(m, *model) : nullptr;
        if (!of_model)
            throw FormatError("a part of walls without the walls");
        FileReader file(m, model->stored.package, m.Program().PackageAt(model->stored.package).Data(*of_model), 0);
        Walls walls = ReadWalls(file);
        const int32_t zone = in.I32();
        DrawnWalls drawn;
        for (uint32_t left = in.Count(24); left-- > 0;) // 8261BFF8
        {
            drawn.light.emplace_back().light = Light(in);
            in.Skip(4); // the component
            DrawnPart part;
            part.material = in.Object(), part.number = -1;
            std::vector<uint16_t> nodes(in.Count(2));
            for (uint16_t& node : nodes)
                node = in.U16();
            for (uint32_t n = in.Count(4); n-- > 0;)
                drawn.light.back().shadow_pictures.push_back(in.Object());
            in.SkipList(16); // the lights that shine on it in no way
            AddPart(walls, part, nodes, zone);
        }
        drawn.mesh.light_set = 1;
        drawn.mesh.levels.push_back(std::move(walls.level));
        return drawn;
    }
}
