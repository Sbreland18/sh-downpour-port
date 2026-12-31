// Part of ParityTest (script_test.cpp): what of a mesh lies within a mark on it, cut to the mark's sides.

        void RunCuts(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kLook = 0x823AE5F0, kCut = 0x8274A4D0; // the mark's own values, then the pieces of the mesh with them
            constexpr uint32_t kInverse = 0x82343820, kSeen = 0x823AFAE0; // what the shaders get, once these have made the length of three of them one:
            constexpr std::array<std::pair<uint32_t, uint32_t>, 3> kOnes{ { { 0x823D22C8, 92 }, { 0x823D2210, 104 }, { 0x823D2380, 116 } } };
            const auto there = MarksThere();
            std::vector<std::pair<ScriptObject*, ScriptObject*>> pairs; // a mark and what it is on
            for (const auto& [on, marks] : there)
                for (ScriptObject* const mark : marks)
                    if (m_program.IsA(on->type->id, m_program.Find(u"Engine.StaticMeshComponent")))
                        pairs.push_back({ mark, const_cast<ScriptObject*>(on) });
            std::sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b) { return std::tie(a.first->path, a.second->path) < std::tie(b.first->path, b.second->path); });
            const char* const kTitle = "pieces of meshes under marks";
            uint32_t good = 0, bad = 0, left = 0, corners = 0;
            std::map<std::string, uint32_t> reasons;
            g_running = kTitle;
            for (const auto& [mark, on] : pairs)
            {
                PutBack();
                g_arena = kArena, g_watching = true;
                PPCContext& ctx = NewContext();
                const uint32_t look = Allocate(512), list = Allocate(16), world = Allocate(64), back = Allocate(64), seen = Allocate(512), shown = Allocate(160);
                ctx.r3.u64 = m_to_guest.at(mark), ctx.r4.u64 = look;
                uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kLook));
                if (!code)
                {
                    PPCContext& again = NewContext();
                    again.r3.u64 = m_to_guest.at(on), again.r4.u64 = look, again.r5.u64 = list;
                    code = RunOriginal(again, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCut));
                }
                if (!code)
                {
                    const auto& matrix = Native::Field<Native::Matrix>(m_machine, *on, u"LocalToWorld");
                    for (uint32_t i = 0; i < 16; i++)
                        Write32(world + 4 * i, std::bit_cast<uint32_t>(matrix.m[i / 4][i % 4]));
                    PPCContext& turned = NewContext();
                    turned.r3.u64 = back, turned.r4.u64 = world;
                    code = RunOriginal(turned, PPC_LOOKUP_FUNC(GuestMemory::Base(), kInverse));
                    PPCContext& last = NewContext();
                    last.r3.u64 = seen, last.r4.u64 = look, last.r5.u64 = world, last.r6.u64 = back;
                    code = code ? code : RunOriginal(last, PPC_LOOKUP_FUNC(GuestMemory::Base(), kSeen));
                    constexpr std::array<uint32_t, 3> kPlaces{ 112, 100, 124 };
                    for (size_t i = 0; !code && i < kOnes.size(); i++)
                    {
                        PPCContext& one = NewContext();
                        one.r3.u64 = shown, one.r4.u64 = seen + kOnes[i].second;
                        code = RunOriginal(one, PPC_LOOKUP_FUNC(GuestMemory::Base(), kOnes[i].first));
                        for (uint32_t k = 0; k < 3; k++)
                            Write32(seen + kOnes[i].second + 4 * k, Read32(shown + kPlaces[i] + 4 * k));
                    }
                }
                g_watching = false;
                std::string why;
                Native::Scene::DrawnMark cut;
                try
                {
                    ScriptObject* const worn = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *on, u"StaticMesh"));
                    if (!worn)
                        continue;
                    const Native::Scene::DrawnMesh mesh = Native::Scene::ReadDrawnMesh(m_machine, *worn);
                    const auto levels = Native::Scene::ReadComponentLevels(m_machine, *on);
                    cut = Native::Scene::CutMark(m_machine, m_engine, *mark, *on, mesh.levels.at(0), mesh.light_set, levels.empty() ? Native::Scene::StoredLight::None : levels[0].light.kind);
                }
                catch (const std::exception& e)
                {
                    why = e.what();
                }
                if (code || !why.empty())
                {
                    left++, reasons[code ? "the original did not end" : why]++;
                    continue;
                }
                const uint32_t found = Read32(list + 4) > 0 ? Read32(Read32(list)) : 0;
                const uint32_t vertices = found ? Read32(found + 4) : 0, order = found ? Read32(found + 80) : 0;
                bool same = vertices == cut.corners.size() && order == cut.order.size();
                if (found && !vertices) // it can move: the mesh's own corners are used
                {
                    same = order == cut.order.size();
                    for (uint32_t i = 0; same && i < order; i++)
                        same = (Read32(Read32(found + 76) + 2 * (i & ~1u)) >> (i & 1 ? 0 : 16) & 0xFFFF) == cut.corners[cut.order[i]].of;
                }
                uint32_t first = 0;
                for (uint32_t i = 0; same && i < 28; i++) // the matrix, the place and its sides
                {
                    const float theirs = std::bit_cast<float>(Read32(seen + 16 + 4 * i));
                    const Native::Vector sides[4] = { cut.place, cut.across, cut.up, cut.away };
                    const float ours = i < 16 ? cut.onto.m[i / 4][i % 4] : std::array{ sides[(i - 16) / 3].x, sides[(i - 16) / 3].y, sides[(i - 16) / 3].z }[(i - 16) % 3];
                    same = theirs == ours;
                    if (!same && bad < m_show)
                        std::printf("value %u: %.9g, natively %.9g\n", i, theirs, ours);
                }
                for (uint32_t i = 0; same && i < vertices; i++)
                {
                    const uint32_t at = Read32(found) + 28 * i;
                    const Native::Scene::MarkCorner& c = cut.corners[i];
                    const float ours[5] = { c.place.x, c.place.y, c.place.z, c.place_of_light[0], c.place_of_light[1] };
                    for (uint32_t k = 0; same && k < 5; k++)
                        same = std::bit_cast<float>(Read32(at + 4 * (k < 3 ? k : k + 2))) == ours[k], first = i;
                    corners++;
                }
                for (uint32_t i = 0; same && vertices && i < order; i++)
                    same = (Read32(Read32(found + 76) + 2 * (i & ~1u)) >> (i & 1 ? 0 : 16) & 0xFFFF) == cut.order[i];
                good += same, bad += !same;
                if (!same && bad <= m_show)
                {
                    std::printf("%s on %s: %u corners and %u numbers, natively %zu and %zu, first other corner %u\n", Plain(mark->path).c_str(), Plain(on->path).c_str(), vertices, order, cut.corners.size(), cut.order.size(), first);
                    for (uint32_t i = first; i < first + 2 && i < vertices && i < cut.corners.size(); i++)
                    {
                        for (uint32_t k = 0; k < 7; k++)
                            std::printf(" %.9g", std::bit_cast<float>(Read32(Read32(found) + 28 * i + 4 * k)));
                        std::printf(" natively %.9g %.9g %.9g %.9g %.9g\n", cut.corners[i].place.x, cut.corners[i].place.y, cut.corners[i].place.z, cut.corners[i].place_of_light[0], cut.corners[i].place_of_light[1]);
                    }
                }
            }
            PutBack();
            if (m_list)
                std::printf("%u corners\n", corners);
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
