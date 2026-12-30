// Part of ParityTest (script_test.cpp): what the files of the levels say, against the levels that the original has loaded from them and used since.

        void RunLevelFiles(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            std::vector<Native::Level> levels = m_levels;
            if (ScriptObject* const info = Native::Steps::WorldInfo(m_engine))
                std::ranges::move(HiddenLevels(*info), std::back_inserter(levels));
            uint32_t good = 0, bad = 0, left = 0, round = 0;
            std::map<std::string, uint32_t> reasons;
            constexpr const char* kTitle = "what a level's file says";
            for (const Native::Level& theirs : levels)
            {
                round++;
                if (!theirs.object->stored) // its package is not among those that were given
                {
                    left++, reasons["a level without its file"]++;
                    continue;
                }
                std::vector<std::string> differ;
                const auto same = [&](const char* of, const auto& a, const auto& b) {
                    if (!(a == b))
                        differ.push_back(of);
                };
                try
                {
                    const Native::Level ours = Native::ReadLevel(m_machine, *theirs.object);
                    // Actors that have gone since, or came later, are in one of them only; the others are in the same order within each of its three groups
                    const auto stored = [&](const std::vector<ScriptObject*>& all, const std::vector<ScriptObject*>& others) {
                        std::vector<ScriptObject*> found;
                        for (ScriptObject* const one : all)
                            if (one && one->stored && std::ranges::find(others, one) != others.end())
                                found.push_back(one);
                        return found;
                    };
                    const auto group = [&](std::vector<ScriptObject*> actors) {
                        const auto stands = [&](ScriptObject* a) { return !Native::Field<bool>(m_machine, *m_machine.Use(a), u"bStatic"); };
                        std::ranges::stable_sort(actors, {}, stands);
                        return actors;
                    };
                    const auto a = stored(theirs.actors, ours.actors), b = stored(ours.actors, theirs.actors);
                    same("actors", group(a), group(b)), same("those with a turn", stored(theirs.with_tick, ours.with_tick), stored(ours.with_tick, theirs.with_tick));
                    if (b.empty() || b.size() * 2 < size_t(std::ranges::count_if(ours.actors, [](ScriptObject* o) { return o != nullptr; })))
                        differ.push_back("which actors there are");
                    same("event graphs", theirs.graphs, ours.graphs), same("walls", theirs.has_walls, ours.has_walls), same("ways to elsewhere", theirs.across, ours.across);
                    const auto marks = [](const Native::Level& l) { return std::array{ l.marks.first_point, l.marks.last_point, l.marks.first_cover, l.marks.last_cover, l.marks.first_pylon, l.marks.last_pylon }; };
                    same("marks", marks(theirs), marks(ours));
                    same("light", bool(theirs.stored_light), bool(ours.stored_light));
                    if (theirs.stored_light && ours.stored_light)
                    {
                        const Native::StoredLight &x = *theirs.stored_light, &y = *ours.stored_light;
                        same("where the light is", std::array{ x.centre.x, x.centre.y, x.centre.z, x.extent }, std::array{ y.centre.x, y.centre.y, y.centre.z, y.extent });
                        const auto cubes = [&](const auto& again, uint32_t i, uint32_t k) -> bool {
                            const Native::LightCube &p = x.cubes[i], &q = y.cubes[k];
                            const auto one = [](const Native::LightSample& s, const Native::LightSample& t) {
                                return s.place == t.place && s.radius == t.radius && s.directions == t.directions && s.colours == t.colours && s.in_shadow == t.in_shadow;
                            };
                            if (!std::ranges::equal(p.samples, q.samples, one))
                                return false;
                            for (size_t n = 0; n < 8; n++)
                                if ((p.parts[n] == Native::LightCube::kNone) != (q.parts[n] == Native::LightCube::kNone) || (p.parts[n] != Native::LightCube::kNone && !again(again, p.parts[n], q.parts[n])))
                                    return false;
                            return true;
                        };
                        same("cubes of light", x.cubes.size(), y.cubes.size()), same("the light in them", cubes(cubes, 0, 0), true);
                    }
                    if (m_show && round <= 60)
                        std::printf("  %s: %zu actors, %zu in both, %zu graphs, %zu cubes of light, %zu ways, walls %d\n", Plain(theirs.object->path).c_str(), ours.actors.size(), b.size(), ours.graphs.size(),
                            ours.stored_light ? ours.stored_light->cubes.size() : 0, ours.across.size(), int(ours.has_walls));
                }
                catch (const std::exception& e)
                {
                    differ.push_back(e.what());
                }
                for (const std::string& of : differ)
                    std::printf("  DIFFERENT %s: %s\n", Plain(theirs.object->path).c_str(), of.c_str());
                differ.empty() ? good++ : bad++;
            }
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
