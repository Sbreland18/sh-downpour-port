// Part of ParityTest (script_test.cpp): what the packages say of meshes, bones, brushes, ground and animations, against what the original has made of them.

        void RunObjectFiles(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto bits = [](float x) { return std::bit_cast<uint32_t>(x); };
            const auto reals = [&](const Native::Vector& a, const Native::Vector& b) { return bits(a.x) == bits(b.x) && bits(a.y) == bits(b.y) && bits(a.z) == bits(b.z); };
            const auto turns = [&](const Native::Quaternion& a, const Native::Quaternion& b) { return bits(a.x) == bits(b.x) && bits(a.y) == bits(b.y) && bits(a.z) == bits(b.z) && bits(a.w) == bits(b.w); };
            Native::EngineState read; // only what the files say
            using Differences = std::vector<std::string>;
            const auto group = [&](const char* title, const std::vector<ScriptObject*>& all, const std::function<void(ScriptObject&, Differences&)>& compare) {
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (ScriptObject* const object : all)
                {
                    if (!object->stored)
                    {
                        left++, reasons["what no package among the given ones has"]++;
                        continue;
                    }
                    if (m_world.IsClassDefault(*object))
                        continue;
                    Differences differ;
                    try
                    {
                        compare(*object, differ);
                    }
                    catch (const std::exception& e)
                    {
                        differ.push_back(e.what());
                    }
                    if (!differ.empty() && ++bad <= m_show)
                        for (const std::string& of : differ)
                            std::printf("  DIFFERENT %s: %s\n", Plain(object->path).c_str(), of.c_str());
                    good += differ.empty();
                }
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            };
            const auto of_kind = [&](const char16_t* kind) {
                std::vector<ScriptObject*> all;
                for (const auto& [guest, native] : m_to_native)
                    if (GuestPath(Read32(guest + 52)) == kind)
                        all.push_back(native);
                return all;
            };
            const auto same = [](Differences& to, const char* what, bool equal) {
                if (!equal)
                    to.push_back(what);
            };
            // What the file says about its variables, which the game may have changed since
            const auto variable = [&](Differences& to, ScriptObject& object, const char16_t* name, const auto& before) {
                using T = std::decay_t<decltype(before)>;
                if (std::memcmp(&Native::Field<T>(m_machine, object, name), &before, sizeof(T)) != 0)
                    to.push_back(Plain(name));
            };

            group("what a mesh's file says", of_kind(u"Engine.StaticMesh"), [&](ScriptObject& object, Differences& to) {
                Native::ReadObjectFile(m_machine, read, object);
                const Native::MeshShape &a = m_engine.meshes.at(&object), &b = read.meshes.at(&object);
                same(to, "switches", a.has_simple == b.has_simple && a.simple_for_lines == b.simple_for_lines && a.simple_for_boxes == b.simple_for_boxes && a.simple_for_solids == b.simple_for_solids);
                same(to, "whether it can be drawn", a.can_be_drawn == b.can_be_drawn);
                same(to, "whether it can come loose", a.can_come_loose == b.can_come_loose);
                same(to, "bounds", reals(a.bounds.box.centre, b.bounds.box.centre) && reals(a.bounds.box.extent, b.bounds.box.extent) && bits(a.bounds.radius) == bits(b.bounds.radius));
                same(to, "its few bodies", a.bodies == b.bodies);
                same(to, "nodes", std::ranges::equal(a.nodes, b.nodes, [&](const Native::MeshNode& x, const Native::MeshNode& y) { return reals(x.low, y.low) && reals(x.high, y.high) && x.leaf == y.leaf && x.first == y.first && x.second == y.second; }));
                same(to, "triangles", std::ranges::equal(a.triangles, b.triangles, [](const Native::MeshTriangle& x, const Native::MeshTriangle& y) { return x.corners == y.corners && x.material == y.material; }));
                same(to, "points", std::ranges::equal(a.points, b.points, reals));
                same(to, "parts", std::ranges::equal(a.parts, b.parts, [](const Native::MeshPart& x, const Native::MeshPart& y) { return x.number == y.number && x.material == y.material; }));
            });
            group("what the file of a mesh with bones says", of_kind(u"Engine.SkeletalMesh"), [&](ScriptObject& object, Differences& to) {
                const auto origin = Native::Field<Native::Vector>(m_machine, object, u"Origin");
                const auto turn = Native::Field<Native::Rotator>(m_machine, object, u"RotOrigin");
                const auto bounds = Native::Field<Native::MeshBounds>(m_machine, object, u"Bounds");
                const auto depth = Native::Field<int32_t>(m_machine, object, u"SkeletalDepth");
                Native::ReadObjectFile(m_machine, read, object);
                const Native::Skeleton &a = m_engine.skeletons.at(&object), &b = read.skeletons.at(&object);
                same(to, "bones", a.bones == b.bones), same(to, "parents", a.parents == b.parents);
                same(to, "places of the bones", std::ranges::equal(a.rest, b.rest, [&](const Native::BoneAtom& x, const Native::BoneAtom& y) { return turns(x.turn, y.turn) && reals(x.place, y.place) && x.scale == y.scale; }));
                same(to, "levels of detail", std::ranges::equal(a.details, b.details, [](const Native::SkeletonDetail& x, const Native::SkeletonDetail& y) { return x.bones == y.bones && x.of_weights == y.of_weights && x.whole_weights == y.whole_weights; }));
                same(to, "bones with triangles", a.each_with_triangles == b.each_with_triangles);
                variable(to, object, u"Origin", origin), variable(to, object, u"RotOrigin", turn), variable(to, object, u"Bounds", bounds), variable(to, object, u"SkeletalDepth", depth);
                same(to, "materials", Native::Field<Native::ScriptArray>(m_machine, object, u"Materials").count == int32_t(Read32(m_to_guest.at(&object) + Guest(*object.type->by_name.at({ m_world.Names().Index(u"Materials"), 0 })).offset + 4)));
            });
            group("what a brush's file says", of_kind(u"Engine.Model"), [&](ScriptObject& object, Differences& to) {
                Native::ReadObjectFile(m_machine, read, object);
                const auto x = m_engine.brushes.find(&object), y = read.brushes.find(&object);
                same(to, "corners", (x != m_engine.brushes.end()) == (y != read.brushes.end()) && (y == read.brushes.end() || std::ranges::equal(x->second, y->second, reals)));
                const auto p = m_engine.walls.find(&object), q = read.walls.find(&object);
                same(to, "whether it has walls", (p != m_engine.walls.end() && !p->second.nodes.empty()) == (q != read.walls.end() && !q->second.nodes.empty()));
                if (p != m_engine.walls.end() && q != read.walls.end())
                    same(to, "walls", p->second.outside_is_free == q->second.outside_is_free && std::ranges::equal(p->second.nodes, q->second.nodes, [&](const Native::BrushTree::Node& a, const Native::BrushTree::Node& b) {
                             return reals(a.normal, b.normal) && bits(a.distance) == bits(b.distance) && a.front == b.front && a.back == b.back && a.is_wall == b.is_wall;
                         }));
            });
            // A brush has the same kind of planes as a level's built walls, of which these levels have none.
            std::map<std::string, uint32_t> met;
            group("lines and boxes through the planes of brushes", of_kind(u"Engine.Model"), [&](ScriptObject& object, Differences& to) {
                const auto walls = read.walls.find(&object);
                if (walls == read.walls.end() || walls->second.nodes.empty())
                    return;
                const Native::BrushTree& tree = walls->second;
                constexpr uint32_t kLine = 0x8261B528, kBox = 0x82619EC0;
                constexpr uint32_t kHit = 76, kActor = 4, kPlace = 8, kNormal = 20, kTime = 32, kItem = 36, kMaterial = 40;
                std::mt19937 numbers(uint32_t(m_to_guest.at(&object)) + g_from);
                const auto between = [&](float low, float high) { return low + (high - low) * float(numbers() % 65536) / 65536.0f; };
                const auto somewhere = [&](float wider) {
                    const Native::Vector &c = tree.middle, &e = tree.extent;
                    return Native::Vector{ c.x + between(-wider, wider) * e.x, c.y + between(-wider, wider) * e.y, c.z + between(-wider, wider) * e.z };
                };
                const auto words = [&](const Native::Vector& v) { return std::pair{ uint64_t(bits(v.x)) << 32 | bits(v.y), uint64_t(bits(v.z)) << 32 }; };
                for (uint32_t round = 0; round < 60 && to.empty(); round++)
                {
                    const bool line = round % 3 != 0, thin = numbers() % 2 == 0;
                    const Native::Vector from = somewhere(1.5f), end = round % 7 == 0 ? Native::Vector{ from.x, from.y, from.z - tree.extent.z } : somewhere(1.5f);
                    const Native::Vector extent = thin ? Native::Vector{} : Native::Vector{ between(1, 60), between(1, 60), between(1, 90) };
                    const uint32_t flags = (numbers() % 2 ? 0x800u : 0u) | (numbers() % 2 ? 0x1000u : 0u) | (numbers() % 4 ? 0u : 0x80000u);
                    g_arena = kArena, g_watching = true;
                    const uint32_t hit = Allocate(kHit);
                    Write32(hit + kTime, bits(1.0f)), Write32(hit + kItem, 0xFFFFFFFF);
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = m_to_guest.at(&object), ctx.r4.u64 = hit;
                    if (line)
                        std::tie(ctx.r5.u64, ctx.r6.u64) = words(end), std::tie(ctx.r7.u64, ctx.r8.u64) = words(from), std::tie(ctx.r9.u64, ctx.r10.u64) = words(extent), Write32(ctx.r1.u32 + 84, flags);
                    else
                        ctx.r5.u64 = 0, std::tie(ctx.r6.u64, ctx.r7.u64) = words(from), std::tie(ctx.r8.u64, ctx.r9.u64) = words(extent);
                    const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), line ? kLine : kBox));
                    const std::optional<Native::LineHit> ours = line ? Native::LineThroughWalls(tree, from, end, extent, flags) : Native::BoxInWalls(tree, from, extent);
                    const std::string what = std::string(line ? "line" : "place") + (thin ? "" : " of a box") + (code || ctx.r3.u32 ? ", free" : ", met");
                    met[what]++;
                    if (code)
                        to.push_back("the original ends with " + std::to_string(code));
                    else if ((ctx.r3.u32 == 0) != ours.has_value())
                        to.push_back(what + " in the original only");
                    else if (ours)
                    {
                        const auto vector = [&](uint32_t at) { return std::array{ Read32(hit + at), Read32(hit + at + 4), Read32(hit + at + 8) }; };
                        const auto own = [&](const Native::Vector& v) { return std::array{ bits(v.x), bits(v.y), bits(v.z) }; };
                        same(to, (what + ": where").c_str(), vector(kPlace) == own(ours->location));
                        same(to, (what + ": its side").c_str(), vector(kNormal) == own(ours->normal));
                        same(to, (what + ": when").c_str(), Read32(hit + kTime) == bits(ours->time));
                        same(to, (what + ": which").c_str(), Read32(hit + kItem) == uint32_t(ours->item));
                        same(to, (what + ": of what").c_str(), Read32(hit + kMaterial) == (ours->material && m_to_guest.contains(ours->material) ? m_to_guest.at(ours->material) : 0) && Read32(hit + kActor) == 0);
                    }
                    g_watching = false;
                    PutBack();
                }
            });
            for (const auto& [what, count] : met)
                std::printf("  %s: %u\n", what.c_str(), count);
            group("what the file of a piece of ground says", of_kind(u"Engine.Terrain"), [&](ScriptObject& object, Differences& to) {
                Native::ReadObjectFile(m_machine, read, object);
                const Native::Ground &a = m_engine.grounds.at(&object), &b = read.grounds.at(&object);
                same(to, "size", a.width == b.width && a.height == b.height && a.detail == b.detail);
                same(to, "heights", a.heights == b.heights), same(to, "places", a.places == b.places), same(to, "how much of its layers there is", a.alphas == b.alphas);
                same(to, "what covers it", std::ranges::equal(a.layers, b.layers, [](const Native::Ground::Layer& x, const Native::Ground::Layer& y) { return x.material == y.material && x.width == y.width && x.weights == y.weights; }));
            });
            group("what the file of a part of the ground says", of_kind(u"Engine.TerrainComponent"), [&](ScriptObject& object, Differences& to) {
                Native::ReadObjectFile(m_machine, read, object);
                const Native::GroundPart &a = m_engine.ground_parts.at(&object), &b = read.ground_parts.at(&object);
                same(to, "where it is", a.x == b.x && a.y == b.y && a.width == b.width && (a.ground != nullptr) == (b.ground != nullptr));
                same(to, "points", std::ranges::equal(a.points, b.points, reals));
                same(to, "nodes", std::ranges::equal(a.nodes, b.nodes, [&](const Native::GroundNode& x, const Native::GroundNode& y) { return reals(x.low, y.low) && reals(x.high, y.high) && x.leaf == y.leaf && x.parts == y.parts; }));
            });
            group("what an animation's file says", of_kind(u"Engine.AnimSequence"), [&](ScriptObject& object, Differences& to) {
                const auto keys = [&] {
                    const Native::ScriptArray& all = Native::Field<Native::ScriptArray>(m_machine, object, u"CompressedByteStream");
                    return std::vector<std::byte>(all.data, all.data + all.count);
                };
                const std::vector<std::byte> before = keys();
                Native::ReadObjectFile(m_machine, read, object);
                same(to, "keys", keys() == before);
            });
            const auto pairs = [](std::vector<std::pair<int32_t, int32_t>> all) {
                std::ranges::sort(all);
                return all;
            };
            group("which bodies of a person pass through each other", of_kind(u"Engine.PhysicsAssetInstance"), [&](ScriptObject& object, Differences& to) {
                ScriptObject* const asset = Native::Field<ScriptObject*>(m_machine, object, u"Outer");
                Native::ReadObjectFile(m_machine, read, object);
                if (const auto x = m_engine.apart.find(asset); x != m_engine.apart.end())
                    same(to, "pairs", pairs(x->second) == pairs(read.apart.at(asset)));
            });
        }
