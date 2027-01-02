// Reads what the title's own Serialize functions read after an object's variables: Engine.StaticMesh (82743D70), SkeletalMesh (8271A7A0), Model (82617C38) with its
// Polys (825B3930), Terrain (8290DEB0), TerrainComponent (82911D18), AnimSequence (826FEDE8), PhysicsAssetInstance (8277C780), Material (824094F8), MaterialInstance
// (824175C8), StaticMeshComponent (82745B30), ModelComponent (8261C210) and FluidSurfaceComponent (828F0750).

#include "object_files.h"

#include "byte_reader.h"
#include "components.h"
#include "file_reader.h"
#include "text.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <string>

namespace Native
{
    namespace
    {
        constexpr uint64_t kClassDefault = 0x200;

        // The switches among the variables of a class that no script knows, by name
        std::map<std::u16string, bool> Switches(FileReader& in)
        {
            std::map<std::u16string, bool> all;
            in.Skip(4); // a number for playing with others
            for (std::u16string name = in.Word(); name != u"None"; name = in.Word())
            {
                const std::u16string type = in.Word();
                const uint32_t size = in.U32();
                in.Skip(4);
                if (type == u"StructProperty" || type == u"ByteProperty")
                    in.Skip(8);
                if (type == u"BoolProperty")
                    all[Folded(name)] = in.Take(1)[0] != 0;
                in.Skip(size);
            }
            return all;
        }

        void ReadMesh(FileReader& in, MeshShape& shape)
        {
            const std::map<std::u16string, bool> all = Switches(in);
            const auto is = [&](const char16_t* name, bool otherwise) {
                const auto it = all.find(name);
                return it == all.end() ? otherwise : it->second;
            };
            shape.simple_for_lines = is(u"usesimplelinecollision", true), shape.simple_for_boxes = is(u"usesimpleboxcollision", true);
            shape.simple_for_solids = is(u"usesimplerigidbodycollision", true), shape.can_come_loose = is(u"bcanbecomedynamic", false);
            const Vector middle = in.Place(), half = in.Place(); // 825CD458
            shape.bounds = { { middle, half }, in.Real() };
            shape.bodies = in.Object();
            shape.has_simple = shape.bodies != nullptr;
            uint32_t count = 0, corners = 0;
            ByteReader nodes = in.Values(32, count);
            const auto real = [](ByteReader& from) { return std::bit_cast<float>(from.U32()); };
            for (uint32_t i = 0; i < count; i++)
            {
                MeshNode& node = shape.nodes.emplace_back();
                for (float* const x : { &node.low.x, &node.low.y, &node.low.z, &node.high.x, &node.high.y, &node.high.z })
                    *x = real(nodes);
                node.leaf = nodes.U32() != 0, node.first = nodes.U16(), node.second = nodes.U16();
            }
            ByteReader triangles = in.Values(8, count);
            for (uint32_t i = 0; i < count; i++)
            {
                MeshTriangle& one = shape.triangles.emplace_back();
                for (uint16_t& corner : one.corners)
                    corner = triangles.U16(), corners = std::max(corners, corner + 1u);
                one.material = triangles.U16();
            }
            in.Skip(4); // the version
            if (in.Count(1) == 0)
                return;
            // 827418C0: the finest of its levels of detail; the others are only seen
            in.SkipBulk();
            for (uint32_t left = in.Count(41); left-- > 0;) // 827570C8
            {
                MeshPart& part = shape.parts.emplace_back();
                part.material = in.Object();
                in.Skip(28);
                part.number = in.I32();
                in.SkipList(8);
                if (in.Take(1)[0] != 0)
                    throw FormatError("a mesh for another console");
            }
            const uint32_t size = in.U32(), points = in.U32();
            uint32_t stored = 0;
            ByteReader places = in.Values(size, stored);
            if (size < 12 || stored != points || corners > points)
                throw FormatError("a mesh whose triangles have corners that it lacks");
            shape.can_be_drawn = points > 0;
            for (uint32_t i = 0; i < corners; i++)
            {
                places.MoveTo(size_t(i) * size);
                const float x = real(places), y = real(places), z = real(places);
                shape.points.push_back({ x, y, z });
            }
        }

        void SkipLevel(FileReader& in) // 827418C0
        {
            in.SkipBulk();
            for (uint32_t left = in.Count(41); left-- > 0;)
                in.Skip(32), in.Skip(4), in.SkipList(8), in.Skip(1);
            in.Skip(8), in.SkipValues();                                   // places
            in.Skip(4), in.Skip(8), in.Skip(4), in.SkipValues();           // corners
            in.Skip(4);
            if (in.U32() != 0) // colors
                in.SkipValues();
            in.Skip(4);
            in.SkipValues(), in.SkipValues(); // the order of the corners, and the edges
        }

        // 825B7EE8: what follows a mesh that can shatter
        void ReadPieces(FileReader& in, MeshShape& shape)
        {
            in.Skip(4);
            for (std::u16string name = Folded(in.Word()); name != u"none"; name = Folded(in.Word()))
            {
                const std::u16string type = in.Word();
                const uint32_t size = in.U32();
                in.Skip(type == u"StructProperty" || type == u"ByteProperty" ? 12 : 4);
                if (type == u"BoolProperty")
                {
                    const bool on = in.Take(1)[0] != 0;
                    bool* const flag = name == u"buniformfragmenthealth" ? &shape.health.all_alike : name == u"bcompositechunksexplodeonimpact" ? &shape.flying.groups_burst : name == u"bfixisolatedchunks" ? &shape.flying.drop_loose : name == u"bspawnphysicschunks" ? &shape.flying.fly : nullptr;
                    if (flag)
                        *flag = on;
                }
                float* const number = type != u"FloatProperty" ? nullptr : name == u"fragmenthealthscale" ? &shape.health.by_size : name == u"fragmentminhealth" ? &shape.health.least : name == u"fragmentmaxhealth" ? &shape.health.most : nullptr;
                FlyingPieces& flying = shape.flying;
                const std::pair<std::u16string_view, float*> numbers[] = {
                    { u"fragmentdestroyeffectscale", &flying.effect_scale }, { u"chunklinvel", &flying.speed }, { u"chunkangvel", &flying.spin }, { u"chunklinhorizontalscale", &flying.flat },
                    { u"explosionvelscale", &flying.blast_speed }, { u"chanceofphysicschunk", &flying.chance }, { u"explosionchanceofphysicschunk", &flying.blast_chance },
                    { u"normalphysicschunkscalemin", &flying.sizes[0] }, { u"normalphysicschunkscalemax", &flying.sizes[1] }, { u"explosionphysicschunkscalemin", &flying.blast_sizes[0] },
                    { u"explosionphysicschunkscalemax", &flying.blast_sizes[1] }, { u"minconnectionsupportarea", &flying.least_contact },
                };
                const auto other = type == u"FloatProperty" ? std::ranges::find(numbers, std::u16string_view(name), &std::pair<std::u16string_view, float*>::first) : std::end(numbers);
                if (number || other != std::end(numbers))
                    *(number ? number : other->second) = in.Real();
                else if (name == u"losechunkoutsidematerial" || name == u"dynamicoutsidematerial")
                    (name[0] == u'l' ? flying.broken_material : flying.own_material) = in.Object();
                else if (name == u"outsidematerialindex")
                    flying.outside = in.I32();
                else if (name == u"fragmentdestroyeffects")
                    for (uint32_t n = in.Count(4); n-- > 0;)
                        flying.effects.push_back(in.Object());
                else
                    in.Skip(size);
            }
            in.Skip(28 + 4);
            in.SkipValues(), in.SkipValues();
            in.Skip(4);
            for (uint32_t left = in.Count(1); left-- > 0;)
                SkipLevel(in);
            in.Skip(4 + 12 + 4);
            const int32_t letters = in.I32();
            in.Skip(letters < 0 ? size_t(-int64_t(letters)) * 2 : size_t(letters));
            in.Skip(4 + 16 + 4);
            for (uint32_t left = in.Count(188 / 2); left-- > 0;) // 825B3C68
            {
                MeshPiece& piece = shape.pieces.emplace_back();
                in.Skip(12);
                for (const size_t size : { 12, 16, 4, 12, 12, 16 }) // the body made for it, 82784CF8
                    in.SkipList(size);
                in.Skip(25);
                const Vector middle = in.Place(), half = in.Place();
                piece.bounds = { { middle, half }, in.Real() };
                piece.next = in.Bytes();
                piece.can_go = in.U32() != 0, piece.holds = in.U32() != 0, piece.never_flies = in.U32() != 0;
                piece.outward = in.Place();
                for (uint32_t n = in.Count(4); n-- > 0;)
                    piece.contact.push_back(in.Real());
                for (const uint8_t one : piece.next)
                    if (one != 255 && one >= left + shape.pieces.size())
                        throw FormatError("a piece of a mesh beside one that the mesh lacks");
            }
            shape.core = in.I32();
            for (const MeshTriangle& t : shape.triangles)
                if (shape.pieces.empty())
                    throw FormatError("a mesh that can shatter without pieces, but with triangle " + std::to_string(t.material));
        }

        void SkipSections(FileReader& in) { in.SkipList(11); } // 8272AD88
        void SkipChunks(FileReader& in)                        // 8272AAC8
        {
            for (uint32_t left = in.Count(28); left-- > 0;)
            {
                in.Skip(4);
                in.SkipList(61), in.SkipList(68), in.SkipList(2); // corners that one bone moves, or several, and the bones
                in.Skip(12);
            }
        }

        // Which corners have which bones
        struct BoneGroup
        {
            uint32_t first = 0, count = 0;
            std::vector<uint16_t> bones;
        };
        std::vector<BoneGroup> BoneGroups(FileReader& in) // 8272AAC8
        {
            std::vector<BoneGroup> groups(in.Count(28));
            for (BoneGroup& group : groups)
            {
                group.first = in.U32();
                in.SkipList(61), in.SkipList(68);
                for (uint32_t left = in.Count(2); left-- > 0;)
                    group.bones.push_back(in.U16());
                group.count = in.U32(), group.count += in.U32();
                in.Skip(4);
            }
            return groups;
        }

        // 827184A0, 8273A7D0: the corners of a mesh
        std::vector<MeshCorner> BoneCorners(FileReader& in, uint32_t pictures, const std::vector<BoneGroup>& groups)
        {
            in.Skip(4);
            const bool exact = in.U32() != 0, packed = in.U32() != 0;
            const Vector size = in.Place(), start = in.Place();
            uint32_t count = 0;
            const uint32_t others = pictures * (exact ? 8 : 4);
            ByteReader values = in.Values(16 + (packed ? 4 : 12) + others, count);
            std::vector<MeshCorner> corners(count);
            const auto real = [&] { return std::bit_cast<float>(values.U32()); };
            for (MeshCorner& corner : corners)
            {
                values.Take(8);
                const auto bones = values.Take(4), weights = values.Take(4); // the lowest first
                for (size_t k = 0; k < 4; k++)
                    corner.bones[k] = bones[3 - k], corner.weights[k] = weights[3 - k];
                if (packed)
                {
                    const uint32_t bits = values.U32();
                    const auto part = [&](int from, int wide, float by) { return float(int32_t(bits << (32 - from - wide)) >> (32 - wide)) * by; };
                    corner.place = { part(0, 11, 1.0f / 1023.0f) * size.x + start.x, part(11, 11, 1.0f / 1023.0f) * size.y + start.y, part(22, 10, 1.0f / 511.0f) * size.z + start.z };
                }
                else
                    corner.place.x = real(), corner.place.y = real(), corner.place.z = real();
                values.Take(others);
            }
            for (const BoneGroup& group : groups)
            {
                if (group.first > count || group.count > count - group.first)
                    throw FormatError("a group of bones with corners that its mesh does not have");
                for (uint32_t i = group.first; i < group.first + group.count; i++)
                    for (size_t k = 0; k < 4; k++)
                        if (corners[i].weights[k] != 0)
                            corners[i].bones[k] = corners[i].bones[k] < group.bones.size() ? group.bones[corners[i].bones[k]] : throw FormatError("a corner that a bone of another group moves");
            }
            return corners;
        }

        void ReadSkeleton(ScriptMachine& m, FileReader& in, ScriptObject& mesh, Skeleton& skeleton)
        {
            const Vector middle = in.Place(), half = in.Place();
            const float radius = in.Real();
            const Members bounds = Inside(m, mesh, u"Bounds");
            bounds.Get<Vector>(u"Origin") = middle, bounds.Get<Vector>(u"BoxExtent") = half, bounds.Get<float>(u"SphereRadius") = radius;
            const uint32_t count = in.Count(4);
            ScriptArray& materials = Field<ScriptArray>(m, mesh, u"Materials");
            ResizeArray(ElementOf(m, mesh, u"Materials"), materials, int32_t(count));
            for (uint32_t i = 0; i < count; i++)
                reinterpret_cast<ScriptObject**>(materials.data)[i] = in.Object();
            Field<Vector>(m, mesh, u"Origin") = in.Place();
            const Members turn = Inside(m, mesh, u"RotOrigin");
            for (const char16_t* const axis : { u"Pitch", u"Yaw", u"Roll" })
                turn.Get<int32_t>(axis) = in.I32();
            for (uint32_t left = in.Count(52); left-- > 0;) // 8272A7F0
            {
                skeleton.bones.push_back(in.Name());
                in.Skip(4);
                BoneAtom rest;
                rest.turn = in.Turn(), rest.place = in.Place();
                Quaternion& q = rest.turn; // 82739FE0
                if (const float square = MulAdd(q.w, q.w, MulAdd(q.z, q.z, MulAdd(q.x, q.x, q.y * q.y))); square > 0x1.5798eep-27f)
                {
                    const float scale = float(1.0 / std::sqrt(double(square)));
                    q = { q.x * scale, q.y * scale, q.z * scale, q.w * scale };
                }
                else
                    q = { 0, 0, 0, 1 };
                skeleton.rest.push_back(rest);
                in.Skip(4); // how many it carries
                skeleton.parents.push_back(in.I32());
                in.Skip(4); // the colour in which it is drawn
            }
            Field<int32_t>(m, mesh, u"SkeletalDepth") = in.I32();
            const bool cloth = Field<ScriptArray>(m, mesh, u"ClothToGraphicsVertMap").count > 0;
            for (uint32_t left = in.Count(4); left-- > 0;) // 82719CD8
            {
                SkeletonDetail& detail = skeleton.details.emplace_back();
                SkipSections(in);
                in.SkipValues(); // the triangles
                in.SkipList(2);
                const std::vector<BoneGroup> groups = BoneGroups(in);
                in.Skip(8);
                detail.bones = in.Bytes();
                in.SkipBulk();
                const uint32_t pictures = in.U32();
                if (cloth && skeleton.details.size() == 1)
                    skeleton.corners = BoneCorners(in, pictures, groups);
                else
                {
                    in.Skip(4 + 4 + 4 + 24); // 827184A0: how its corners are stored, and these
                    in.SkipValues();
                }
                if (Field<bool>(m, mesh, u"bHasVertexColors"))
                    in.SkipValues();
                for (uint32_t weights = in.Count(18); weights-- > 0;) // 8272A6F8
                {
                    in.SkipList(8);
                    for (uint32_t pairs = in.Count(12); pairs-- > 0;)
                        in.Skip(8), in.SkipList(2);
                    SkipSections(in), SkipChunks(in);
                    detail.of_weights.push_back(in.Bytes());
                    const bool whole = in.Take(1)[0] == 1; // the first set speaks for all, 827090CC
                    if (detail.of_weights.size() == 1)
                        detail.whole_weights = whole;
                }
            }
            in.SkipList(12); // the bones by name
            skeleton.each_with_triangles = in.U32() != 0;
        }

        // 825B3930: of each polygon a place and three directions, its corners, and how it looks
        std::vector<Vector> ReadCorners(FileReader& in)
        {
            std::vector<Vector> all;
            const uint32_t count = in.U32();
            in.Skip(4), in.Object();
            for (uint32_t i = 0; i < count; i++) // 826177C8
            {
                in.Skip(48);
                for (uint32_t left = in.Count(12); left-- > 0;)
                    all.push_back(in.Place());
                in.Skip(4 + 4 + 8 + 4 + 4 + 4 + 4 + 4);
                in.Skip(36); // 825B2CB0: how it is lit
                in.Skip(8);
            }
            return all;
        }

        void ReadModel(ScriptMachine& m, EngineState& state, FileReader& in, ScriptObject& model)
        {
            BrushTree tree;
            for (float* const x : { &tree.middle.x, &tree.middle.y, &tree.middle.z, &tree.extent.x, &tree.extent.y, &tree.extent.z })
                *x = std::bit_cast<float>(in.U32());
            in.Skip(4);                         // how large the ball around it is
            in.SkipValues();                    // directions
            uint32_t count = 0;
            ByteReader points = in.Values(12, count);
            std::vector<Vector> places(count);
            for (Vector& place : places)
                for (float* const x : { &place.x, &place.y, &place.z })
                    *x = std::bit_cast<float>(points.U32());
            std::vector<std::pair<uint32_t, uint32_t>> polygons_at; // their corners: from which, and how many
            ByteReader nodes = in.Values(64, count);
            for (uint32_t i = 0; i < count; i++)
            {
                BrushTree::Node& node = tree.nodes.emplace_back();
                nodes.MoveTo(size_t(i) * 64);
                for (float* const x : { &node.normal.x, &node.normal.y, &node.normal.z, &node.distance })
                    *x = std::bit_cast<float>(nodes.U32());
                const uint32_t first = nodes.U32();
                node.surface = nodes.I32();
                nodes.Skip(12);
                node.back = nodes.I32(), node.front = nodes.I32(), node.next = nodes.I32(), node.hull = nodes.I32();
                nodes.Skip(2);
                const auto flags = nodes.Take(2);
                node.is_wall = flags[0] != 0 && (flags[1] & 0x21) == 0, node.lets_shots_through = (flags[1] & 4) != 0;
                polygons_at.emplace_back(first, flags[0]);
            }
            in.Skip(4);
            for (uint32_t left = in.Count(60); left-- > 0;) // 82617630
            {
                BrushTree::Surface& surface = tree.surfaces.emplace_back();
                surface.material = in.Object(), surface.not_solid = (in.U32() & 8) != 0;
                in.Skip(24);
                surface.normal = in.Place();
                in.Skip(16);
            }
            ByteReader corners = in.Values(16, count);
            uint32_t all = 0;
            for (size_t node = 0; const auto& [first, many] : polygons_at)
            {
                tree.nodes[node].first = uint32_t(tree.corners.size()), tree.nodes[node++].count = many;
                for (uint32_t i = 0; i < many; i++, all++)
                {
                    corners.MoveTo(size_t(first + i) * 16);
                    tree.centre = tree.centre + tree.corners.emplace_back(places.at(corners.U32()));
                }
            }
            if (const float each = all ? 1.0f / float(all) : 0.0f; all)
                tree.centre = { tree.centre.x * each, tree.centre.y * each, tree.centre.z * each };
            in.Skip(4);
            for (uint32_t zones = in.U32(); zones-- > 0;)
                in.Skip(24);
            ScriptObject* const polygons = in.Object();
            ByteReader hulls = in.Values(4, count);
            for (uint32_t i = 0; i < count; i++)
                tree.hulls.push_back(hulls.U32());
            in.SkipValues();
            tree.outside_is_free = in.U32() != 0;
            state.walls.insert_or_assign(&model, std::move(tree));
            if (!polygons || !polygons->stored)
                return;
            const Package& from = m.Program().PackageAt(polygons->stored.package);
            FileReader file(m, polygons->stored.package, from.Data(from.Exports()[size_t(polygons->stored.object) - 1]), 0);
            Switches(file);
            if (std::vector<Vector> corners = ReadCorners(file); !corners.empty())
                state.brushes.insert_or_assign(&model, std::move(corners));
        }

        using Uses = std::vector<ScriptObject*>;
        void Use(Uses& uses, ScriptObject* one)
        {
            if (one)
                uses.push_back(one);
        }
        void UseAll(FileReader& in, Uses& uses) // 82919A38
        {
            for (uint32_t left = in.Count(4); left-- > 0;)
                Use(uses, in.Object());
        }

        // 82427BA0: what a material became for the graphics card. Its translated programs are elsewhere.
        void UseMaterial(FileReader& in, Uses& uses)
        {
            for (uint32_t left = in.Count(4); left-- > 0;) // what went wrong
            {
                const int32_t length = in.I32();
                in.Skip(length < 0 ? size_t(-int64_t(length)) * 2 : size_t(length));
            }
            for (uint32_t left = in.Count(8); left-- > 0;) // 82439100: the steps of its calculation, each with how deep it is
                Use(uses, in.Object()), in.Skip(4);
            in.Skip(4 + 16 + 4); // how deep pictures depend on others, its own number, and how many coordinates it needs
            UseAll(in, uses);
        }

        // 823D1E58, 8260EFD8
        void UseLightMap(FileReader& in, Uses& uses)
        {
            enum Kind : uint32_t { kNone, kOnCorners, kPictures };
            const uint32_t kind = in.U32();
            if (kind != kOnCorners && kind != kPictures)
                return;
            in.SkipList(16); // the numbers of the lights that are in it
            if (kind == kOnCorners) // 8260EC20
            {
                in.Skip(4), in.SkipBulk(); // whose it is, which is no use of that
                in.Skip(3 * 12), in.SkipBulk();
                return;
            }
            for (int32_t i = 0; i < 3; i++) // 8260E230
                Use(uses, in.Object()), in.Skip(12);
            in.Skip(16);
        }

        void UseMeshPart(FileReader& in, Uses& uses) // 8274F7A0, 82756888: of a StaticMeshComponent, by its levels of detail
        {
            for (uint32_t left = in.Count(13); left-- > 0;)
            {
                UseAll(in, uses), UseAll(in, uses); // shadows as pictures, and on its corners
                UseLightMap(in, uses);
                if (in.Take(1)[0] != 0) // colours of its corners. 8273FF38
                {
                    in.Skip(4);
                    if (in.U32() > 0)
                        in.SkipValues();
                }
            }
        }

        void ReadWallPart(FileReader& in, WallPart& part, Uses& uses) // 8261C210
        {
            part.model = in.Object();
            Use(uses, part.model);
            in.Skip(4);
            for (uint32_t left = in.Count(24); left-- > 0;) // 8261BFF8
            {
                UseLightMap(in, uses);
                Use(uses, in.Object()), Use(uses, in.Object()); // the component, and a material
                in.SkipList(2);
                UseAll(in, uses);
                in.SkipList(16);
            }
            in.Skip(2); // which of its model's components it is
            for (uint32_t left = in.Count(2); left-- > 0;)
                part.nodes.push_back(in.U16());
        }

        void ReadGround(ScriptMachine& m, FileReader& in, ScriptObject& actor, Ground& ground)
        {
            ground.width = Field<int32_t>(m, actor, u"NumVerticesX"), ground.height = Field<int32_t>(m, actor, u"NumVerticesY");
            ground.detail = Field<int32_t>(m, actor, u"MaxTesselationLevel");
            for (uint32_t left = in.Count(2); left-- > 0;)
                ground.heights.push_back(in.U16());
            ground.places = in.Bytes();
            for (uint32_t left = in.Count(4); left-- > 0;) // 829196E8
                ground.alphas.push_back(in.Bytes());
            CoverGround(m, actor, ground);
        }

        void ReadGroundPart(ScriptMachine& m, EngineState& state, FileReader& in, ScriptObject& component, GroundPart& part)
        {
            if (ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, component, u"Outer")))
            {
                if (!state.grounds.contains(actor))
                    ReadObjectFile(m, state, *actor);
                if (const auto it = state.grounds.find(actor); it != state.grounds.end())
                    part.ground = &it->second;
            }
            part.x = Field<int32_t>(m, component, u"SectionBaseX"), part.y = Field<int32_t>(m, component, u"SectionBaseY");
            part.width = Field<int32_t>(m, component, u"TrueSectionSizeX");
            for (uint32_t left = in.Count(12); left-- > 0;)
                part.points.push_back(in.Place());
            for (uint32_t left = in.Count(37); left-- > 0;) // 829061F8
            {
                GroundNode& node = part.nodes.emplace_back();
                node.low = in.Place(), node.high = in.Place();
                in.Skip(1); // whether that is a box
                node.leaf = in.U32() != 0;
                for (uint16_t& one : node.parts)
                    one = in.U16();
            }
            in.SkipList(12); // 82919B70
            Uses uses;
            UseLightMap(in, uses); // 8260F1D8
            state.uses.insert_or_assign(&component, std::move(uses));
        }

        void ReadKeys(ScriptMachine& m, FileReader& in, ScriptObject& sequence)
        {
            if (in.U32() != 0) // 827053F0
                throw FormatError("an animation with keys that were not made for the console");
            const auto keys = in.Take(in.Count(1)); // 8238D4D0 only turns the bytes around where a computer needs that
            ScriptArray& stream = Field<ScriptArray>(m, sequence, u"CompressedByteStream");
            ResizeArray(ElementOf(m, sequence, u"CompressedByteStream"), stream, int32_t(keys.size()));
            if (!keys.empty())
                std::memcpy(stream.data, keys.data(), keys.size());
        }
    }

    void CoverGround(ScriptMachine& m, ScriptObject& actor, Ground& ground)
    {
        ground.layers.clear();
        const size_t places = size_t(ground.width) * size_t(ground.height);
        const ScriptArray& layers = Field<ScriptArray>(m, actor, u"Layers");
        std::vector<uint8_t> left(places, 255), here(places);
        for (int32_t i = layers.count - 1; i >= 0; i--)
        {
            const Members layer = InList(m, actor, u"Layers", layers, i);
            const int32_t alpha = layer.Get<int32_t>(u"AlphaMapIndex"); // -1: there is none, 82911550
            for (size_t k = 0; k < places; k++)
            {
                const float part = i == 0 ? 1.0f : float(alpha >= 0 && size_t(alpha) < ground.alphas.size() ? ground.alphas[size_t(alpha)].at(k) : 0) * (1.0f / 255.0f);
                here[k] = uint8_t(std::clamp(int32_t(float(left[k]) * part), 0, 255));
                left[k] = uint8_t(left[k] - here[k]);
            }
            ScriptObject* const setup = m.Use(layer.Get<ScriptObject*>(u"Setup"));
            if (setup && !layer.Get<bool>(u"Hidden"))
            {
                const ScriptArray& materials = Field<ScriptArray>(m, *setup, u"Materials");
                for (int32_t k = 0; k < materials.count; k++) // 8290F7C8
                {
                    const Members one = InList(m, *setup, u"Materials", materials, k);
                    ScriptObject* const material = one.Get<ScriptObject*>(u"Material");
                    if (!material)
                        continue;
                    const auto limited = [&](const char16_t* what) { return one.Inside(what).Get<bool>(u"Enabled"); };
                    if (one.Get<bool>(u"UseNoise") || limited(u"MinHeight") || limited(u"MaxHeight") || limited(u"MinSlope") || limited(u"MaxSlope"))
                        throw NotWritten("ground that is only at some heights or slopes covered with something");
                    std::vector<uint8_t> weights(places);
                    for (size_t p = 0; p < places; p++)
                        if (here[p])
                        {
                            weights[p] = uint8_t(std::clamp(int32_t(one.Get<float>(u"Alpha") * float(here[p])), 0, 255)); // 82906BC8
                            here[p] = uint8_t(here[p] - weights[p]);
                        }
                    // The console's pictures of these are as wide as a power of two, 829144E8; here they are as the ground
                    const auto same = std::ranges::find(ground.layers, material, &Ground::Layer::material);
                    if (same == ground.layers.end())
                        ground.layers.push_back({ material, ground.width, std::move(weights) });
                    else
                        for (size_t p = 0; p < places; p++)
                            same->weights[p] = uint8_t(same->weights[p] + weights[p]);
                }
            }
            for (size_t k = 0; k < places; k++)
                left[k] = uint8_t(left[k] + here[k]);
        }
    }

    void ReadObjectFile(ScriptMachine& m, EngineState& state, ScriptObject& object, DefinitionId file)
    {
        const Package& from = m.Program().PackageAt(file.package);
        const PackageExport& entry = from.Exports()[size_t(file.object) - 1];
        if (entry.object_flags & kClassDefault)
            return;
        const std::u16string kind = from.ClassName(entry);
        const std::span<const uint8_t> data = from.Data(entry);
        const auto rest = [&] {
            if (object.engine_data > data.size())
                throw FormatError("an object whose file is shorter than what it has read");
            return FileReader(m, file.package, data, data.size() - object.engine_data);
        };
        FileReader whole(m, file.package, data, 0);
        if (kind == u"StaticMesh" || kind == u"FracturedStaticMesh")
        {
            MeshShape shape;
            ReadMesh(whole, shape);
            if (kind == u"FracturedStaticMesh")
            {
                FileReader again(m, file.package, data, 0);
                ReadPieces(again, shape);
            }
            state.meshes.insert_or_assign(&object, std::move(shape));
        }
        else if (kind == u"Model")
        {
            Switches(whole);
            ReadModel(m, state, whole, object);
        }
        else if (!object.type || object.engine_data == 0)
            return;
        else if (kind == u"SkeletalMesh")
        {
            Skeleton skeleton;
            FileReader in = rest();
            ReadSkeleton(m, in, object, skeleton);
            state.skeletons.insert_or_assign(&object, std::move(skeleton));
        }
        else if (kind == u"Terrain")
        {
            Ground ground;
            FileReader in = rest();
            ReadGround(m, in, object, ground);
            Uses uses;
            UseAll(in, uses);
            state.uses.insert_or_assign(&object, std::move(uses));
            state.grounds.insert_or_assign(&object, std::move(ground));
        }
        else if (kind == u"TerrainComponent")
        {
            GroundPart part;
            FileReader in = rest();
            ReadGroundPart(m, state, in, object, part);
            state.ground_parts.insert_or_assign(&object, std::move(part));
        }
        else if (kind == u"ModelComponent")
        {
            WallPart part;
            Uses uses;
            FileReader in = rest();
            ReadWallPart(in, part, uses);
            state.uses.insert_or_assign(&object, std::move(uses));
            state.wall_parts.insert_or_assign(&object, std::move(part));
        }
        else if (const auto how = [&]() -> void (*)(FileReader&, Uses&) {
                     const auto is = [&](const char16_t* cls) { return m.Program().IsA(object.type->id, m.Program().Find(cls)); };
                     if (is(u"Engine.Material") || (is(u"Engine.MaterialInstance") && Field<bool>(m, object, u"bHasStaticPermutationResource")))
                         return UseMaterial;
                     return is(u"Engine.StaticMeshComponent") ? UseMeshPart : is(u"Engine.FluidSurfaceComponent") ? UseLightMap : nullptr;
                 }())
        {
            Uses uses;
            FileReader in = rest();
            how(in, uses);
            if (!uses.empty())
                state.uses.insert_or_assign(&object, std::move(uses));
        }
        else if (kind == u"AnimSequence")
        {
            FileReader in = rest();
            ReadKeys(m, in, object);
        }
        else if (kind == u"PhysicsAssetInstance")
        {
            FileReader in = rest();
            std::vector<std::pair<int32_t, int32_t>> apart;
            for (uint32_t left = in.Count(12); left-- > 0;) // 8278AE90
            {
                const int32_t first = in.I32(), second = in.I32();
                apart.push_back({ first, second });
                in.Skip(4);
            }
            if (const ScriptObject* const asset = Field<ScriptObject*>(m, object, u"Outer"))
                state.apart.insert_or_assign(asset, std::move(apart));
        }
    }

    void ReadObjectFile(ScriptMachine& m, EngineState& state, ScriptObject& object)
    {
        if (object.stored)
            ReadObjectFile(m, state, object, object.stored);
    }
}
