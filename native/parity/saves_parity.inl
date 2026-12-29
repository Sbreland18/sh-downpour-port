        // Part of the class in script_test.cpp: saved games, on both sides.

        static constexpr uint32_t kSaving = 0x837AC0A0; // 82C5A5E0: whether the whole game is being saved (-31877:-16224)

        // What the original keeps in SHMapVolumeInfo.Components (at 76 of 136 bytes): its pairs of 28 bytes, how many
        decltype(Native::EngineState::map_contents) MapContentsFrom(ScriptObject* maps)
        {
            decltype(Native::EngineState::map_contents) all;
            if (!maps || !m_to_guest.contains(maps))
                return all;
            const uint32_t areas = m_to_guest.at(maps) + Guest(*maps->type->by_name.at({ m_world.Names().Index(u"Volumes"), 0 })).offset;
            const auto number = [](uint32_t from) { return Native::EngineState::MapNumber{ int32_t(Read32(from)), int32_t(Read32(from + 4)), int32_t(Read32(from + 8)), int32_t(Read32(from + 12)) }; };
            for (uint32_t k = 0; k < Read32(areas + 4); k++)
            {
                const uint32_t area = Read32(areas) + 136 * k;
                for (uint32_t n = 0; n < Read32(area + 80); n++)
                    all[number(area)].push_back({ number(Read32(area + 76) + 28 * n), int32_t(Read32(Read32(area + 76) + 28 * n + 16)) });
            }
            return all;
        }

        // PutInOriginal, for what VarySaved chose: the lists that the map keeps of its areas' marks come along, which are no variables
        void PutSavedInOriginal(const std::vector<Put>& puts)
        {
            ScriptObject* const game = Native::GameOf(m_machine, m_engine);
            ScriptObject* const maps = game ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker")) : nullptr;
            const uint32_t areas = maps ? m_to_guest.at(maps) + Guest(*maps->type->by_name.at({ m_world.Names().Index(u"Volumes"), 0 })).offset : 0;
            const uint32_t before = areas ? Read32(areas) : 0;
            PutInOriginal(puts);
            if (areas && Read32(areas) != before)
                for (uint32_t i = 0; i < Read32(areas + 4); i++)
                    for (uint32_t k = 76; k < 136; k += 4)
                        Write32(Read32(areas) + 136 * i + k, Read32(before + 136 * i + k));
        }

        // The kind of data that a function called Save wants, if it is one
        ScriptObject* DataForSaving(const std::string& function)
        {
            if (!function.starts_with("SHGame.") || !function.ends_with(".Save"))
                return nullptr;
            std::string cls = function.substr(0, function.size() - 5);
            cls = cls == "SHGame.PuzzleManager" ? "SHGame.Puzzle" : cls == "SHGame.SeqAct_AIPawnFactory" ? "SHGame.AIPawnFactory" : cls == "SHGame.SHMapWorker" ? "SHGame.SHMap" : cls;
            cls += "SaveData";
            const Native::DefinitionId id = m_program.Find(std::u16string(cls.begin(), cls.end()));
            for (ScriptObject* o : m_defaults)
                if (id && o->type->id == id && m_world.IsClassDefault(*o))
                    return o;
            return nullptr;
        }

        // Other values in what a thing saves about itself
        void VarySaved(ScriptObject& self, std::vector<Put>& puts)
        {
            const auto find = [&](const ScriptObject& o, const char16_t* name) -> const ObjectVariable* {
                if (!o.type)
                    return nullptr;
                const auto it = o.type->by_name.find({ m_world.Names().Index(name), 0 });
                return it == o.type->by_name.end() ? nullptr : it->second;
            };
            const auto put = [&](ScriptObject& o, const char16_t* name, bool as_it_was) -> std::byte* {
                const ObjectVariable* const v = find(o, name);
                if (!v || !m_to_guest.contains(&o))
                    return nullptr;
                puts.push_back({ &o, v, std::make_unique<Block>(*v) });
                for (uint32_t i = 0; i < v->count; i++)
                    if (std::byte* const to = puts.back().value->data + size_t(i) * v->element_size; as_it_was)
                        Native::CopyValue(*v, to, o.data + v->offset + size_t(i) * v->element_size);
                    else
                        Fill(*v, to, 0);
                return puts.back().value->data;
            };
            const auto shake = [&](ScriptObject* o, std::initializer_list<const char16_t*> names) {
                for (const char16_t* name : names)
                    if (o && Pick(3))
                        put(*o, name, false);
            };
            const auto live = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(cls)];
                ScriptObject* const o = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            const auto is = [&](const char16_t* cls) { return m_program.IsA(self.type->id, m_program.Find(cls)); };
            const auto part = [&](const char16_t* name) -> ScriptObject* { return find(self, name) ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, self, name)) : nullptr; };

            if (is(u"SHGame.EntityBase"))
                shake(&self, { u"m_IsEnabled", u"m_ActiveCompIndex", u"m_Durability", u"InternalState", u"CurrentTrackIndex", u"TrackList", u"TrackList2" }), shake(part(u"m_MapComponent"), { u"Visibility", u"bIsExplored" });
            if (is(u"SHGame.Radio"))
                if (std::byte* const list = put(self, u"CurrentTrackListIndex", true))
                    As<int32_t>(list) = int32_t(Pick(2));
            if (is(u"SHGame.SmashableActor"))
                shake(&self, { u"AnimStartTime", u"CurrentSmashStep", u"State" });
            if (is(u"SHGame.BookContentBase"))
                shake(&self, { u"Records", u"VisiblePages" });
            if (is(u"SHGame.PsychoProfile"))
                shake(&self, { u"TheTable" });
            if (is(u"SHGame.PuzzleManager"))
                shake(&self, { u"Store" });
            if (is(u"SHGame.RichPresenceManager"))
                shake(&self, { u"m_LocationVal", u"m_ActivityVal", u"m_ActivityTime" });
            if (is(u"SHGame.SeqAct_AIPawnFactory"))
                shake(&self, { u"m_Spawned" });
            if (is(u"SHGame.SHDamageVolume") || is(u"SHGame.SHTriggerVolume"))
                shake(&self, { u"m_Enabled", u"m_DmgAccum" });
            if (is(u"SHGame.SHPawn"))
            {
                shake(&self, { u"Health", u"m_PrerequisityForLoad", u"m_MyNamedVariables", u"m_CountIntoStatistics", u"m_ReadyToDestroy" });
                if (std::byte* const state = Pick(2) ? put(self, u"m_PawnState", true) : nullptr)
                    reinterpret_cast<uint64_t*>(state)[0] ^= uint64_t(1) << (Pick(3) + 10) | uint64_t(1) << (Pick(3) + 42);
                ScriptObject* const controller = part(u"Controller");
                ScriptObject* const mind = controller && find(*controller, u"m_BrainWrapper") ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *controller, u"m_BrainWrapper")) : nullptr;
                ScriptObject* const services = mind ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *mind, u"m_Services")) : nullptr;
                if (ScriptObject* const memory = services ? Native::ServiceOf(m_machine, *services, u"Memory") : nullptr)
                    for (const char16_t* name : { u"m_Enemies", u"m_MyEnemies" })
                        if (find(*memory, name) && Pick(2))
                            Native::ResizeArray(*find(*memory, name)->element, As<ScriptArray>(put(*memory, name, true)), int32_t(Pick(2)));
            }
            if (is(u"SHGame.SHGameInfo"))
            {
                shake(&self, { u"TownTravel", u"AmbientSoundInfo", u"CurrentPawnClasses" }), shake(live(u"OurEngine.OurPostProcessManager"), { u"DesiredState", u"KismetPostProcessChain" });
                shake(Native::Steps::WorldInfo(m_engine), { u"CurrentMusicTrack" }), shake(part(u"WorldState"), { u"WorldType" });
            }
            if (is(u"SHGame.SHInventoryManager") && !m_world.IsClassDefault(self))
            {
                ScriptArray& slots = As<ScriptArray>(put(self, u"m_Slots", true));
                Native::ResizeArray(Native::ElementOf(m_machine, self, u"m_Slots"), slots, int32_t(Pick(7)));
                for (int32_t i = 0; i < slots.count; i++)
                {
                    const Native::Members one = Native::InList(m_machine, self, u"m_Slots", slots, i);
                    one.Get<ScriptObject*>(u"m_Item") = live(u"SHGame.SHInventory"), one.Get<int32_t>(u"m_Amount") = int32_t(Pick(9));
                }
                if (slots.count)
                    As<ScriptObject*>(put(self, u"m_Hidden", true)) = Pick(3) ? Native::InList(m_machine, self, u"m_Slots", slots, int32_t(Pick(uint32_t(slots.count)))).Get<ScriptObject*>(u"m_Item") : live(u"SHGame.SHInventory");
            }
            if (is(u"SHGame.SHInventoryController") && !m_world.IsClassDefault(self))
            {
                ScriptArray& hands = As<ScriptArray>(put(self, u"m_AttachPoints", true));
                for (int32_t i = 0; i < hands.count; i++)
                    if (Pick(2))
                        Native::InList(m_machine, self, u"m_AttachPoints", hands, i).Get<ScriptObject*>(u"m_Item") = live(u"SHGame.SHInventory");
            }
            if (is(u"SHGame.SHPickup") && !m_world.IsClassDefault(self))
                if (ScriptObject* const item = Pick(2) ? live(u"SHGame.SHInventory") : nullptr)
                    As<ScriptObject*>(put(self, u"m_Item", true)) = item;
            ScriptObject* const game = Native::GameOf(m_machine, m_engine);
            if ((is(u"SHGame.SHMap") || is(u"SHGame.SHMapWorker")) && game)
                if (ScriptObject* const maps = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker")))
                {
                    for (const char16_t* which : { u"Components", u"Volumes" })
                    {
                        const ObjectVariable& all = *find(*maps, which);
                        const ObjectVariable& infos = *all.structure->by_name.at({ m_world.Names().Index(u"Infos"), 0 });
                        const ScriptArray& list = As<ScriptArray>(put(*maps, which, true) + infos.offset);
                        for (int32_t i = 0; i < list.count; i++)
                            for (const char16_t* name : { u"bNeedsSave", u"bExplored", u"bHidden", u"bIsExplored", u"MapType", u"ExploreType", u"IconScale", u"DirectionOffset", u"Rotation", u"ZOrder", u"Color", u"DisplayIn" })
                                if (const auto v = infos.element->structure->by_name.find({ m_world.Names().Index(name), 0 }); v != infos.element->structure->by_name.end() && Pick(2))
                                    Fill(*v->second, list.data + size_t(i) * infos.element->element_size + v->second->offset, 1);
                    }
                    const ScriptArray& collected = As<ScriptArray>(put(*maps, u"CollectedMaps", false));
                    As<int32_t>(put(*maps, u"FisrtTransientMapIndex", true)) = int32_t(Pick(uint32_t(collected.count) + 1));
                }
        }

        // ---- The files ----

        static inline std::vector<uint8_t> s_file; // that the original writes
        static inline size_t s_place = 0;

        // Something that the original takes for a file: the table of functions of the one that it writes to, with these instead
        uint32_t FileForOriginal()
        {
            constexpr uint32_t kTable = 0x821D4EF0, kSlots = 48; // 82A66D70: lis r6,-32227 / addi r4,r6,20208
            constexpr uint32_t kOwn = 0x8302FF00;                // where no function begins
            static constexpr PPCFunc* kFunctions[] = {
                [](PPCContext& ctx, uint8_t* base) { // 4: writes
                    s_file.resize(std::max(s_file.size(), s_place + ctx.r5.u32));
                    std::memcpy(s_file.data() + s_place, base + ctx.r4.u32, ctx.r5.u32), s_place += ctx.r5.u32;
                },
                [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = s_place; },       // 40
                [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = s_file.size(); }, // 44
                [](PPCContext& ctx, uint8_t*) { s_place = ctx.r4.u32; },       // 52
                [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = 1; },             // 80
            };
            static constexpr uint32_t kPlaces[] = { 4, 40, 44, 52, 80 };
            const uint32_t file = Allocate(332), table = Allocate(4 * kSlots);
            PPCContext& ctx = NewContext();
            ctx.r3.u64 = file;
            if (RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8230EC70)))
                return 0;
            for (uint32_t i = 0; i < kSlots; i++)
                Write32(table + 4 * i, Read32(kTable + 4 * i));
            for (uint32_t i = 0; i < std::size(kFunctions); i++)
            {
                PPC_LOOKUP_FUNC(GuestMemory::Base(), kOwn + 4 * i) = kFunctions[i];
                Write32(table + kPlaces[i], kOwn + 4 * i);
            }
            Write32(file, table);
            Write32(file + 20, 1); // 82A66CB0 leaves its reading and writing flags to 823249B0's kind of file; numbers are written the same either way
            s_file.clear(), s_place = 0;
            return file;
        }

        // The areas in the file of the levels come in the order in which the original happens to have all objects of the game in its memory, which
        // the native game does not know. Nothing depends on it: each area is found by its name. So both are compared in the order of their names.
        static void SortAreas(std::vector<uint8_t>& file)
        {
            const auto number = [&](size_t at) { return size_t(file.at(at)) << 24 | size_t(file.at(at + 1)) << 16 | size_t(file.at(at + 2)) << 8 | file.at(at + 3); };
            size_t at = 24;
            for (size_t i = number(at), n = (at += 4, i); n > 0; n--)
                at += 4 + number(at) + 3;
            std::vector<std::vector<uint8_t>> areas(number(at));
            const size_t first = at += 4;
            for (auto& area : areas)
            {
                const size_t end = at + 4 + number(at) + 1;
                area.assign(file.begin() + std::ptrdiff_t(at), file.begin() + std::ptrdiff_t(end)), at = end;
            }
            std::ranges::sort(areas);
            at = first;
            for (const auto& area : areas)
                std::ranges::copy(area, file.begin() + std::ptrdiff_t(at)), at += area.size();
        }

        void RunSaves(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kGlobal, kLevels, kThings, kValues, kWays };
            const char* const names[] = { "a saved game: what belongs to no level", "a saved game: the levels", "a saved game: the things of a level", "a saved game: the values of a level's scripts" };
            uint32_t good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            uint64_t bytes = 0, waited = 0;
            std::map<std::string, uint32_t> reasons[kWays];
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            if (!info || !m_engine.saves)
                return;
            // Its levels, by the places of their names: those that come and go, and the one that is always there
            std::vector<std::pair<uint32_t, std::u16string>> packages;
            const auto package = [&](uint32_t at) { packages.push_back({ at, m_world.Names().Text(NameFrom(at)) }); };
            const uint32_t streaming = m_to_guest.at(info) + 796;
            for (uint32_t i = 0; i < Read32(streaming + 4); i++)
                if (const uint32_t level = Read32(Read32(streaming) + 4 * i))
                    package(level + 60);
            uint32_t around = m_to_guest.at(info);
            while (Read32(around + 40))
                around = Read32(around + 40);
            package(around + 44);

            for (uint32_t round = 0; round < m_rounds * kWays; round++)
            {
                if (round % g_parts != g_part)
                    continue;
                const size_t way = round % kWays;
                const uint32_t n = round / kWays;
                m_shown = bad[way] ? m_show : 0, g_running = names[way], g_arena = kArena;
                std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                m_random.seed(round), g_runs++;
                const auto& [name_at, name] = packages[n % packages.size()];
                const bool saving = Pick(3) != 0;
                std::vector<Put> puts;
                if (n >= packages.size())
                {
                    const ScriptArray& entries = Native::Field<ScriptArray>(m_machine, *m_engine.saves, u"RegistredEntries");
                    if (way == kThings || way == kGlobal)
                        for (int32_t i = 0; i < entries.count; i++)
                            if (ScriptObject* const thing = m_machine.Use(Native::InList(m_machine, *m_engine.saves, u"RegistredEntries", entries, i).Get<ScriptObject*>(u"Registrator")); thing && thing->type && !Pick(4))
                                VarySaved(*thing, puts);
                    const auto one = [&](ScriptObject& o, const char16_t* what, auto value) {
                        const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(what), 0 });
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) }), As<decltype(value)>(puts.back().value->data) = value;
                    };
                    // People who still wait to appear from an older saved game
                    ScriptObject* loading = nullptr;
                    for (ScriptObject* const o : m_engine.subsystems)
                        loading = o && o->type->id == m_program.Find(u"SHGame.LoadingSubsystem") ? m_machine.Use(o) : loading;
                    if (loading && (way == kThings || way == kGlobal) && Pick(2))
                    {
                        const ObjectVariable& v = *loading->type->by_name.at({ m_world.Names().Index(u"m_SaveDataForLoad"), 0 });
                        puts.push_back({ loading, &v, std::make_unique<Block>(v) });
                        ScriptArray& all = As<ScriptArray>(puts.back().value->data);
                        Native::ResizeArray(*v.element, all, int32_t(Pick(5)));
                        for (int32_t i = 0; i < all.count; i++)
                        {
                            const Native::Members waits = Native::InList(m_machine, *loading, u"m_SaveDataForLoad", all, i);
                            waits.Get<ScriptObject*>(u"m_Save") = DataForSaving(Pick(2) ? "SHGame.SHPawn.Save" : "SHGame.SHPickup.Save");
                            waits.Get<std::u16string>(u"m_Level") = Pick(3) ? way == kGlobal ? u"shsuper" : name : u"elsewhere", waits.Get<int32_t>(u"m_SpawningTries") = int32_t(Pick(3));
                        }
                        waited++;
                    }
                    if (way == kLevels)
                    {
                        for (ScriptObject* const level : m_live[m_program.Find(u"Engine.LevelStreaming")])
                            for (const char16_t* flag : { u"bShouldBeVisible", u"bShouldBeLoaded", u"bIsVisible" })
                                if (Pick(3) == 0)
                                    one(*level, flag, Pick(2) != 0);
                        for (ScriptObject* const area : m_live[m_program.Find(u"Engine.LevelStreamingVolume")])
                            one(*area, u"bDisabled", Pick(2) != 0);
                    }
                    if (way == kValues)
                        for (const auto& [cls, value] : { std::pair(u"Engine.SeqVar_Bool", u"bValue"), std::pair(u"Engine.SeqVar_Int", u"IntValue"), std::pair(u"Engine.SeqVar_Float", u"FloatValue"), std::pair(u"Engine.SeqVar_String", u"StrValue") })
                            for (ScriptObject* const o : m_live[m_program.Find(cls)])
                                if (o->type->id == m_program.Find(cls) && Pick(4) == 0)
                                {
                                    const ObjectVariable& v = *o->type->by_name.at({ m_world.Names().Index(value), 0 });
                                    puts.push_back({ o, &v, std::make_unique<Block>(v) }), Fill(v, puts.back().value->data, 0);
                                }
                }
                Native::SaveWriter mine;
                bool wrote = true, their_answer = true;
                ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                const auto native = [&] {
                    m_engine.saving = saving || way == kGlobal;
                    m_engine.map_contents = MapContentsFrom(game ? Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker") : nullptr);
                    PutNatively(puts);
                    switch (way)
                    {
                    case kGlobal: wrote = Native::WriteGame(m_machine, m_engine, mine); break;
                    case kLevels: wrote = Native::WriteLevels(m_machine, m_engine, mine); break;
                    case kThings:
                        wrote = Native::HasThings(m_machine, m_engine, name);
                        Native::WriteThings(m_machine, m_engine, name, mine);
                        break;
                    default: Native::WriteValues(m_machine, Native::KeptValues(m_machine, m_engine, name), mine); break;
                    }
                };
                const auto original = [&]() -> uint32_t {
                    PutSavedInOriginal(puts);
                    Write32(kSaving, saving || way == kGlobal);
                    Write32(0x837CE53C + 4, 0); // -31875:-6852: whose package it has looked up lately
                    const uint32_t file = FileForOriginal();
                    const auto call = [&](uint32_t function, uint32_t a, uint32_t b = 0, uint32_t c = 0) {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                    };
                    const uint32_t saves = m_to_guest.at(m_engine.saves);
                    uint32_t failed = 0;
                    if (way == kGlobal || way == kLevels)
                        failed = call(way == kGlobal ? 0x82C5A648 : 0x82C5AA70, file), their_answer = m_ctx->r3.u32 != 0;
                    else if (way == kThings)
                    {
                        failed = call(0x82C61160, saves, name_at), their_answer = m_ctx->r3.u32 != 0;
                        failed = failed ? failed : call(0x82C5F348, saves, file, name_at);
                    }
                    else
                    {
                        const uint32_t list = Allocate(12);
                        const uint32_t level = GuestLevel(name);
                        if (level && Read32(level + 164))
                            failed = call(0x82C62A70, list, Read32(Read32(level + 160)));
                        failed = failed ? failed : call(0x82C595B0, file, list);
                    }
                    return failed;
                };
                std::string why;
                const int outcome = Both(names[way], Plain(name) + (saving ? " saving" : ""), *m_engine.saves, round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (wrote != their_answer)
                        differ("whether there is anything", std::to_string(their_answer), std::to_string(wrote));
                    std::vector<uint8_t> own(mine.Bytes().size());
                    std::ranges::transform(mine.Bytes(), own.begin(), [](std::byte b) { return uint8_t(b); });
                    if (way == kLevels && own.size() == s_file.size() && wrote)
                        SortAreas(own), SortAreas(s_file);
                    size_t i = 0;
                    while (i < own.size() && i < s_file.size() && own[i] == s_file[i])
                        i++;
                    bytes += i;
                    if (i == own.size() && i == s_file.size())
                        return;
                    const auto text = [&](size_t size, auto at) {
                        std::string s = std::to_string(size) + " bytes, ";
                        for (size_t k = i > 60 ? i - 60 : 0; k < std::min(size, i + 60); k++)
                            s += at(k) >= 32 && at(k) < 127 ? std::string(1, char(at(k))) : std::format("<{:02x}>", at(k));
                        return s;
                    };
                    differ("the file at " + std::to_string(i), text(s_file.size(), [&](size_t k) { return s_file[k]; }), text(own.size(), [&](size_t k) { return own[k]; }));
                });
                m_engine.saving = false;
                good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                if (outcome < 0)
                    reasons[way][why]++;
            }
            for (size_t i = 0; i < kWays; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
            std::printf("%llu bytes of saved games the same, %llu times with people who wait\n", static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(waited));
        }

        uint32_t GuestLevel(const std::u16string& package) // the one of the world's levels that comes from a package
        {
            const uint32_t world = Read32(kWorld);
            for (uint32_t i = 0; i < Read32(world + 72); i++)
            {
                const uint32_t level = Read32(Read32(world + 68) + 4 * i);
                uint32_t around = level;
                while (Read32(around + 40))
                    around = Read32(around + 40);
                if (m_world.Names().Text(NameFrom(around + 44)) == package)
                    return level;
            }
            return 0;
        }

        // ---- Whole saved games ----

        // Whoever the original asks to read files again: each has functions that do nothing, and gives out another like it.
        uint32_t ReaderForOriginal()
        {
            constexpr uint32_t kOwn = 0x8302FE00;
            const uint32_t file = Allocate(332), table = Allocate(4 * 96);
            PPC_LOOKUP_FUNC(GuestMemory::Base(), kOwn) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = 1; };
            PPC_LOOKUP_FUNC(GuestMemory::Base(), kOwn + 4) = [](PPCContext& ctx, uint8_t* base) { // 60: opens a file
                const uint32_t one = Allocate(332);
                std::memcpy(base + one, base + ctx.r3.u32, 332), ctx.r3.u64 = one;
            };
            for (uint32_t i = 0; i < 96; i++)
                Write32(table + 4 * i, kOwn + (i == 15 ? 4 : 0));
            Write32(file, table);
            return file;
        }

        // The same for the part with the levels in a whole saved game, whose sum is then no longer right. Says whether it was.
        static bool SortAreasIn(std::vector<uint8_t>& file)
        {
            std::vector<std::byte> all(file.size());
            std::ranges::transform(file, all.begin(), [](uint8_t b) { return std::byte(b); });
            std::fill_n(all.begin() + 4, 20, std::byte{});
            const auto sum = Native::Sha1(all);
            const bool right = std::equal(sum.begin(), sum.end(), file.begin() + 4, [](std::byte a, uint8_t b) { return uint8_t(a) == b; });
            const auto number = [&](size_t at) { return size_t(file.at(at)) << 24 | size_t(file.at(at + 1)) << 16 | size_t(file.at(at + 2)) << 8 | file.at(at + 3); };
            size_t at = 28 + number(24);
            for (size_t n = number(at), i = (at += 4, 0); i < n; i++)
            {
                const size_t kind = number(at);
                at += 4, at += 4 + number(at), at += 4 + number(at);
                const size_t size = number(at);
                at += 4;
                if (kind == 3)
                {
                    std::vector<uint8_t> part(file.begin() + std::ptrdiff_t(at), file.begin() + std::ptrdiff_t(at + size));
                    SortAreas(part), std::ranges::copy(part, file.begin() + std::ptrdiff_t(at));
                }
                at += size;
            }
            return right;
        }

        void RunSavedGames(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kNamed = 0x83790144, kMade = 0x83790178; // -31879:324, 376
            constexpr uint32_t kBranch = 0x837CE514, kBranchBase = 0x837CE518;                  // -31875:-6892, -6888
            constexpr uint32_t kFiles = 0x83790190;                                             // -31879:400
            const char* const kName = "a whole saved game";
            ScriptObject* const manager = Native::SaveManager(m_machine, m_engine);
            if (!manager || !m_engine.saves || !m_engine.engine)
                return;
            uint32_t good = 0, bad = 0, left = 0, refused = 0;
            uint64_t bytes = 0;
            std::map<std::string, uint32_t> reasons;
            // The names of the saved games in the texts: a part of the story, and what is saved
            std::vector<std::pair<std::u16string, std::u16string>> known;
            for (const auto& [name, package] : m_engine.texts)
                if (Native::Folded(name) == u"loc_gamesave" && package)
                {
                    ScriptObject& table = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(package), u"mLocalizationTable"));
                    const ScriptArray& all = Native::Field<ScriptArray>(m_machine, table, u"Chunks");
                    for (int32_t i = 0; i < all.count; i++)
                        if (const std::u16string token = m_world.Names().Text(Native::InList(m_machine, table, u"Chunks", all, i).Get<ScriptName>(u"Token")); token.find(u'.') != std::u16string::npos)
                            known.push_back({ token.substr(0, token.find(u'.')), token.substr(token.find(u'.') + 1) });
                }
            ScriptObject* some = nullptr; // what is known of a saved game: the class's own object, which stands for each
            for (ScriptObject* const o : m_defaults)
                if (o->type->id == m_program.Find(u"SHGame.SHGameSaveDetails") && m_world.IsClassDefault(*o))
                    some = o;
            const uint32_t self = m_to_guest.at(manager);

            for (uint32_t round = 0; round < m_rounds; round++)
            {
                if (round % g_parts != g_part)
                    continue;
                m_shown = bad ? m_show : 0, g_running = kName, g_arena = kArena;
                std::memset(GuestMemory::Base() + kArena, 0, 0x1000000);
                m_random.seed(round), g_runs++;
                std::vector<Put> puts;
                const auto one = [&](ScriptObject& o, const char16_t* what) -> std::byte* {
                    const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(what), 0 });
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                std::u16string name = u"Something", chapter;
                if (!known.empty() && round)
                {
                    const auto& which = known[Pick(uint32_t(known.size()))];
                    name = which.second, chapter = Pick(5) ? which.first : u"";
                }
                if (!chapter.empty()) // the options of the address that the game was begun with
                {
                    const ObjectVariable& url = *m_engine.engine->type->by_name.at({ m_world.Names().Index(u"LastURL"), 0 });
                    std::byte* const to = one(*m_engine.engine, u"LastURL");
                    Native::CopyValue(url, to, m_engine.engine->data + url.offset);
                    const ObjectVariable& options = *url.structure->by_name.at({ m_world.Names().Index(u"Op"), 0 });
                    ScriptArray& all = As<ScriptArray>(to + options.offset);
                    Native::ResizeArray(*options.element, all, int32_t(Pick(3)));
                    for (int32_t i = 0; i < all.count; i++)
                        reinterpret_cast<std::u16string*>(all.data)[i] = i ? u"other=1" : (Pick(2) ? u"chapter=" : u"Chapter=") + chapter;
                }
                const Native::SaveKind kind = Native::SaveKind(Pick(3));
                if (round && Pick(4) == 0)
                {
                    const ScriptArray& entries = Native::Field<ScriptArray>(m_machine, *m_engine.saves, u"RegistredEntries");
                    for (int32_t i = 0; i < entries.count; i++)
                        if (ScriptObject* const thing = m_machine.Use(Native::InList(m_machine, *m_engine.saves, u"RegistredEntries", entries, i).Get<ScriptObject*>(u"Registrator")); thing && thing->type && !Pick(4))
                            VarySaved(*thing, puts);
                }
                if (some && round && Pick(2))
                {
                    ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Savelist"));
                    ScriptArray& all = As<ScriptArray>(one(list, u"List"));
                    Native::ResizeArray(Native::ElementOf(m_machine, list, u"List"), all, int32_t(Pick(7)));
                    for (int32_t i = 0; i < all.count; i++)
                        reinterpret_cast<ScriptObject**>(all.data)[i] = some;
                    As<std::u16string>(one(*some, u"save_name")) = Pick(3) ? u"Another" : Native::Folded(name), As<std::u16string>(one(*some, u"save_path_short")) = u"20120101010101_07";
                    As<uint8_t>(one(*some, u"save_type")) = uint8_t(Pick(3)), As<int32_t>(one(*some, u"save_seq_no")) = 3;
                    if (Pick(4) == 0)
                        As<ScriptObject*>(one(*manager, u"LastSaveDetails")) = some;
                }
                if (Pick(8) == 0)
                    As<bool>(one(*manager, Pick(2) ? u"SaveInProgress" : u"LoadInProgress")) = true;
                g_room = Pick(12) != 0;
                std::array<uint32_t, 8>& c = g_clock;
                c = { 1990 + Pick(60), 1 + Pick(12), Pick(7), 1 + Pick(28), Pick(24), Pick(60), Pick(60), Pick(1000) };
                const uint32_t named = Pick(300), made = Pick(50);
                const int32_t branch = int32_t(Pick(1200));
                const std::u16string base = Pick(2) ? u"an older one" : u"";
                const float waits = float(Pick(40)) * 0.1f, later = float(Pick(20)) * 0.1f;

                // Parts of levels that were left earlier: in the list already
                decltype(m_engine.saved.parts) stale;
                {
                    ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist"));
                    const ScriptArray& all = Native::Field<ScriptArray>(m_machine, list, u"List");
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members entry = Native::InList(m_machine, list, u"List", all, i);
                        stale.push_back({ entry.Get<int32_t>(u"save_type"), entry.Get<std::u16string>(u"Path"), std::vector<std::byte>(7 * size_t(i) + 1, std::byte(i)) });
                    }
                }
                std::u16string own_name, their_setting;
                std::vector<uint8_t> own, theirs;
                bool saved = false, their_answer = false;
                uint32_t their_name = 0;
                const auto native = [&] {
                    ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                    m_engine.map_contents = MapContentsFrom(game ? Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker") : nullptr);
                    PutNatively(puts);
                    Native::EngineState::SavedGames& s = m_engine.saved = {};
                    m_engine.setting_texts.clear();
                    s.parts = stale;
                    s.branch = branch, s.branch_base = base, s.named = named, s.made = int32_t(made);
                    s.now = [&] { return Native::EngineState::SavedGames::Time{ int32_t(c[0]), int32_t(c[1]), int32_t(c[2]), int32_t(c[3]), int32_t(c[4]), int32_t(c[5]), int32_t(c[6]), int32_t(c[7]) }; };
                    s.owner = [] { return std::u16string(u"00095EED00000001"); };
                    s.ready = [] { return g_room; };
                    bool written = false;
                    s.stored = [&] { return written; };
                    s.store = [&](const std::u16string& as, const std::vector<std::byte>& file) {
                        own_name = as, own.resize(file.size());
                        std::ranges::transform(file, own.begin(), [](std::byte b) { return uint8_t(b); });
                    };
                    saved = Native::SaveTheGame(m_machine, m_engine, *manager, name, kind);
                    if (saved)
                    {
                        Native::TickSaving(m_machine, m_engine, waits), written = true;
                        Native::TickSaving(m_machine, m_engine, later);
                    }
                };
                const auto text = [&](const std::u16string& t) {
                    const uint32_t at = Allocate(12);
                    if (!t.empty())
                    {
                        const uint32_t letters = Allocate(2 * uint32_t(t.size()) + 2);
                        for (uint32_t i = 0; i < t.size(); i++)
                            GuestMemory::Base()[letters + 2 * i] = uint8_t(t[i] >> 8), GuestMemory::Base()[letters + 2 * i + 1] = uint8_t(t[i]);
                        Write32(at, letters), Write32(at + 4, uint32_t(t.size()) + 1), Write32(at + 8, uint32_t(t.size()) + 1);
                    }
                    return at;
                };
                const auto original = [&]() -> uint32_t {
                    g_written.clear(); 
                    PutSavedInOriginal(puts);
                    Write32(0x837CE53C + 4, 0), Write32(kNamed, named), Write32(kMade, made), Write32(kBranch, uint32_t(branch));
                    const uint32_t from = text(base);
                    for (uint32_t i = 0; i < 12; i += 4)
                        Write32(kBranchBase + i, Read32(from + i));
                    const uint32_t files = ReaderForOriginal();
                    Write32(kFiles, files);
                    const auto call = [&](uint32_t function, uint32_t a, uint32_t b = 0, uint32_t d = 0, float seconds = 0) {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = d, ctx.f1.f64 = seconds;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                    };
                    // The text of setting 54 is somewhere else on each side: compared below, and then as before
                    ScriptObject* const settings = Native::SettingsOfPlayer(m_machine, m_engine);
                    uint32_t last_saved = 0, before = 0;
                    if (settings)
                    {
                        const uint32_t list = m_to_guest.at(settings) + 64;
                        for (uint32_t i = 0; i < Read32(list + 4) && !last_saved; i++)
                            if (Read32(Read32(list) + 24 * i + 4) == 54)
                                last_saved = Read32(list) + 24 * i + 16, before = Read32(last_saved);
                    }
                    if (const uint32_t failed = call(0x82C57770, self, text(name), uint32_t(kind)))
                        return failed;
                    their_answer = m_ctx->r3.u32 != 0; 
                    if (!their_answer)
                        return 0;
                    if (last_saved)
                    {
                        for (uint32_t at = Read32(last_saved); GuestMemory::Read16(at); at += 2)
                            their_setting += char16_t(GuestMemory::Read16(at));
                        Write32(last_saved, before);
                    }
                    if (const uint32_t failed = call(0x82C567B8, self, 0, 0, waits))
                        return failed;
                    const uint32_t messages = g_warnings, done = Allocate(64);
                    const std::vector<Written> parts = g_written;
                    for (const Written& part : parts)
                    {
                        if (const uint32_t failed = call(0x82C75100, part.callback, done))
                            return failed;
                    }
                    // Now it reads all of them: -31875:-6928, whom it tells
                    const uint32_t readers = 0x837CE4F0;
                    const uint32_t count = Read32(readers + 4);
                    const uint32_t entries = Read32(Read32(self + 152) + 60);
                    if (count != Read32(Read32(self + 152) + 64))
                        return 0xE0000004;
                    for (uint32_t i = 0; i < count; i++)
                    {
                        const uint32_t entry = entries + 32 * i;
                        const std::u16string short_name = GuestText(entry + 16);
                        const auto part = std::ranges::find_if(parts, [&](const Written& one) { return GuestText(one.callback + 28) == short_name; });
                        std::vector<uint8_t> bytes_of;
                        if (part != parts.end())
                            bytes_of = part->bytes;
                        else
                            for (const std::byte b : stale.at(i).bytes)
                                bytes_of.push_back(uint8_t(b));
                        const uint32_t data = Allocate(64), list = Allocate(12), content = Allocate(uint32_t(bytes_of.size()) + 1);
                        std::ranges::copy(bytes_of, GuestMemory::Base() + content);
                        Write32(list, content), Write32(list + 4, uint32_t(bytes_of.size()));
                        Write32(data, Read32(files)), Write32(data + 28, list);
                        for (uint32_t k = 0; k < 12; k += 4)
                            Write32(data + 12 + k, Read32(entry + 16 + k));
                        if (const uint32_t failed = call(0x82C5C6F8, self, Read32(Read32(readers) + 12 * i), data))
                            return failed;
                    }
                    if (g_written.size() != parts.size() + 1)
                        return 0xE0000005;
                    theirs = g_written.back().bytes, their_name = g_written.back().name;
                    if (const uint32_t failed = call(0x82C74FA0, g_written.back().callback, done))
                        return failed;
                    g_warnings = messages;
                    return call(0x82C567B8, self, 0, 0, later);
                };
                std::string why;
                const int outcome = Both(kName, Plain(chapter) + "." + Plain(name), *manager, round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (saved != their_answer)
                        differ("whether it is saved", std::to_string(their_answer), std::to_string(saved));
                    if (Read32(kNamed) != m_engine.saved.named || int32_t(Read32(kMade)) != m_engine.saved.made)
                        differ("how many there were", std::format("{} {}", Read32(kNamed), Read32(kMade)), std::format("{} {}", m_engine.saved.named, m_engine.saved.made));
                    if (GuestText(kBranchBase) != m_engine.saved.branch_base || int32_t(Read32(kBranch)) != m_engine.saved.branch)
                        differ("where the way through the game began", Plain(GuestText(kBranchBase)), Plain(m_engine.saved.branch_base));
                    if (!saved || !their_answer)
                        return;
                    if (GuestText(their_name) != own_name)
                        differ("the name of the file", Plain(GuestText(their_name)), Plain(own_name));
                    if (const std::u16string own_setting = m_engine.setting_texts.empty() ? u"" : m_engine.setting_texts.begin()->second; their_setting != own_setting)
                        differ("the setting with the name of the file", Plain(their_setting), Plain(own_setting));
                    if (const bool a = SortAreasIn(theirs), b = SortAreasIn(own); !a || !b)
                        differ("whether the sum is right", std::to_string(a), std::to_string(b));
                    size_t i = 24;
                    while (i < own.size() && i < theirs.size() && own[i] == theirs[i])
                        i++;
                    bytes += i;
                    const auto show = [&](const std::vector<uint8_t>& file) {
                        std::string t = std::to_string(file.size()) + " bytes, ";
                        for (size_t k = i > 60 ? i - 60 : 0; k < std::min(file.size(), i + 60); k++)
                            t += file[k] >= 32 && file[k] < 127 ? std::string(1, char(file[k])) : std::format("<{:02x}>", file[k]);
                        return t;
                    };
                    if (i != own.size() || i != theirs.size())
                        differ("the file at " + std::to_string(i), show(theirs), show(own));
                });
                m_engine.saved = {}, m_engine.saving = false;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0, refused += outcome == 1 && !saved;
                if (outcome < 0)
                    reasons[why]++;
            }
            Report(kName, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            std::printf("%llu bytes of whole saved games the same, %u times nothing was to be saved\n", static_cast<unsigned long long>(bytes), refused);
        }
