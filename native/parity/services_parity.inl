// Part of ParityTest (script_test.cpp): the engine's services: achievements, the gallery, and the turn that all of them have in a frame.

        static inline const std::vector<std::u16string> kCounted = { u"enemy.killed.firearm.SHPawnMinerBig", u"enemy.killed.hands.SHPawnScreamerA", u"enemy.killed.hands.SHPawnShadowDollB", u"enemy.killed.melee.SHPawnPrisonerJuggernaut",
            u"enemy.killed.melee.SHPawnPrisonerBrawlerA", u"enemy.incapacitatednotkilled.hands.SHPawnMinerBig", u"enemy.incapacitatednotkilled.hands.SHPawnPrisonerJuggernautB", u"enemy.incapacitatednotkilled.SHPawnScreamerA",
            u"enemy.instantlykilled.firearm.SHPawnPrisonerStabberA", u"enemy.instantlykilled.melee.SHPawnScreamerA", u"enemy.instantlykilled.melee.SHPawnPrisonerJuggernautB", u"enemy.escaped.hands.SHPawnMinerBig", u"items.used.medikit",
            u"items.pickedup.mystery", u"sidequest.cinemaverite.finished", u"vatragames", u"sidequest.gramophone.finished", u"sidequest.mirrormirror.finished", u"sidequest.shadowplay.finished", u"sidequest.allpointbulletin.finished",
            u"sidequest.ashestoashes.finished", u"sidequest.cagedbirds.finished", u"sidequest.stolengoods.finished", u"sidequest.ribbons.finished", u"sidequest.deadmanshand.finished", u"sidequest.other.finished", u"Tips" };

        // Something was counted, so that some achievements and pictures may be due
        void CountThings(ScriptObject& all, std::vector<Put>& puts)
        {
            const ObjectVariable &keys = Native::VariableOf(m_machine, *all.type, u"Keys"), &values = Native::VariableOf(m_machine, *all.type, u"Values");
            const auto fresh = [&](const ObjectVariable& v) -> ScriptArray& {
                puts.push_back({ &all, &v, std::make_unique<Block>(v) });
                return As<ScriptArray>(puts.back().value->data);
            };
            ScriptArray &names = fresh(keys), &numbers = fresh(values);
            for (const std::u16string& name : kCounted)
                if (Pick(3) == 0)
                {
                    const int32_t i = names.count;
                    Native::ResizeArray(*keys.element, names, i + 1), Native::ResizeArray(*values.element, numbers, i + 1);
                    reinterpret_cast<ScriptName*>(names.data)[i] = m_machine.NameFrom(name);
                    const Native::Members one(m_machine, *values.element->structure, numbers.data + size_t(i) * values.element->element_size);
                    const uint32_t type = Pick(8);
                    one.Get<uint8_t>(u"Type") = uint8_t(type < 5 ? 0 : type - 5);
                    one.Get<int32_t>(u"Int") = int32_t(Pick(40)), one.Get<float>(u"Float") = float(Pick(200)) / 8, one.Get<std::u16string>(u"String") = Pick(2) ? u"7" : u"";
                }
        }

        void RunServices(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kGive = 0x829EDCE8, kRead = 0x829F1DF0, kForget = 0x829E23D8, kEntry = 0x829E21D0, kCheck = 0x837AB7D8, kGroupTurn = 0x8293B298;
            constexpr const char* kTitles[] = { "achievements are earned and told", "pictures of the gallery", "services begin", "the turn of a group of services" };
            enum Part { kEarn, kGallery, kBegins, kGroup };
            enum What : uint8_t { kTick, kBegin, kEnd, kTell, kTellNow, kLogin, kUnlocked, kChanged, kWin, kWinId, kCan };
            struct Step { What what; int32_t value; };
            const auto service = [&](const char16_t* kind) {
                ScriptObject* const one = Native::Subsystem(m_machine, m_engine, kind);
                return one && m_to_guest.contains(one) ? one : nullptr;
            };
            ScriptObject *const earned = service(u"SHGame.SHAchievements"), *const gallery = service(u"SHGame.Gallery"), *const things = service(u"SHGame.Collectibles"), *const puzzles = service(u"SHGame.PuzzleManager"), *const discs = service(u"SHGame.SHDiscCacheMgr");
            ScriptObject *const online = m_world.Find(u"Transient.OnlineSubsystemLive_0"), *const player = Native::FirstPlayer(m_machine, m_engine);
            ScriptObject* const manager = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_engine.engine, u"SubsystemManager"));
            for (ScriptObject* const one : { earned, gallery, things, puzzles, discs, online, player, manager })
                if (!one || !m_to_guest.contains(one))
                    return;
            const auto function = [](uint32_t at) -> PPCFunc*& { return PPC_LOOKUP_FUNC(GuestMemory::Base(), at); };
            static PPCFunc *usual_give, *usual_read;
            usual_give = function(kGive), usual_read = function(kRead);
            static std::vector<std::string> theirs;
            static int32_t refused;
            std::vector<std::string> ours;
            const auto rest = m_engine.subsystems;
            GiveNames(kCounted), m_engine.memories = Memories(); // `Replant` does so only after a run
            ScriptObject* const counted = Native::Statistics(m_machine, m_engine);
            ScriptObject* const screen = Native::Notices(m_machine, m_engine);
            ScriptObject* const diary = Native::Diary(m_machine, m_engine);
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            for (uint32_t kind = 0; kind < std::size(kTitles); kind++)
            {
                const char* const title = kTitles[kind];
                uint32_t good = 0, bad = 0, left = 0;
                uint64_t told = 0, stored = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    m_random.seed(round);
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name);
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        for (uint32_t i = 0; i < v.count; i++)
                            Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                        return puts.back().value->data;
                    };
                    const auto inside = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, *Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name).structure, put(o, name)); };
                    const auto in_list = [&](ScriptObject& o, const char16_t* name, const ScriptArray& all, int32_t i) {
                        const ObjectVariable& e = *Native::VariableOf(m_machine, *o.type, name).element;
                        return Native::Members(m_machine, *e.structure, all.data + size_t(i) * e.element_size);
                    };
                    if (counted)
                        CountThings(*counted, puts);
                    ScriptArray& list = As<ScriptArray>(put(*earned, u"Achievements"));
                    for (int32_t i = 0; i < list.count; i++)
                    {
                        const Native::Members one = in_list(*earned, u"Achievements", list, i);
                        one.Get<uint8_t>(u"State") = uint8_t(Pick(3) ? 0 : Pick(4));
                        ScriptObject* const type = one.Get<ScriptObject*>(u"Type");
                        ScriptObject* const usual = type ? m_machine.Use(m_machine.DefaultObject(type)) : nullptr;
                        if (usual && m_to_guest.contains(usual) && m_program.IsA(usual->type->id, m_program.Find(u"SHGame.SHAchievementAtLeast")))
                            As<int32_t>(put(*usual, u"ValueToCheck")) = int32_t(Pick(3) * Pick(12)), As<int32_t>(put(*usual, u"Value")) = int32_t(Pick(2) ? Pick(30) : Pick(3));
                    }
                    As<uint8_t>(put(*earned, u"OnlineAchievementsState")) = uint8_t(Pick(5) ? 2 : Pick(3));
                    ScriptArray& kept = As<ScriptArray>(put(*online, u"AchievementList"));
                    const ObjectVariable& kept_one = *Native::VariableOf(m_machine, *online->type, u"AchievementList").element;
                    Native::ResizeArray(kept_one, kept, 0);
                    if (Pick(4))
                    {
                        Native::ResizeArray(kept_one, kept, 1);
                        const Native::Members one = in_list(*online, u"AchievementList", kept, 0);
                        one.Get<int32_t>(u"PlayerNum") = Pick(8) ? Native::Field<int32_t>(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *player, u"Player")), u"ControllerId") : 2, one.Get<uint8_t>(u"ReadState") = uint8_t(Pick(3) ? 2 : Pick(3));
                        const int32_t known = Pick(5) ? list.count : int32_t(Pick(4));
                        Native::ResizeArray(one.ElementOf(u"Achievements"), one.Get<ScriptArray>(u"Achievements"), known);
                        for (int32_t i = 0; i < known; i++)
                        {
                            const Native::Members about = one.InList(u"Achievements", i);
                            about.Get<int32_t>(u"Id") = int32_t(Pick(50)), about.Get<bool>(u"bWasAchievedOnline") = Pick(4) == 0, about.Get<bool>(u"bWasAchievedOffline") = Pick(4) == 0, about.Get<std::u16string>(u"AchievementName") = u"name";
                        }
                    }
                    As<bool>(put(*player, u"bCinematicMode")) = Pick(6) == 0;
                    if (Pick(8) == 0)
                        As<ScriptObject*>(put(*player, u"OnlineSub")) = nullptr;
                    if (diary)
                        As<bool>(put(*diary, u"bVisible")) = Pick(6) == 0;
                    if (screen)
                    {
                        inside(*screen, u"LayoutType").Get<int32_t>(u"CurrentType") = int32_t(Pick(2) ? 2 : Pick(4));
                        inside(*screen, u"PendingItems").Get<float>(u"DisplayedFor") = Pick(5) ? 0.0f : 0.5f;
                        if (ScriptObject* const subtitles = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *screen, u"Subtitles")))
                        {
                            const ObjectVariable& tracks = Native::VariableOf(m_machine, *subtitles->type, u"Tracks");
                            std::byte* const all = put(*subtitles, u"Tracks");
                            for (uint32_t i = 0; i < tracks.count; i++)
                            {
                                const Native::Members track(m_machine, *tracks.structure, all + size_t(i) * tracks.element_size);
                                const int32_t count = Pick(4) ? 0 : int32_t(1 + Pick(2));
                                Native::ResizeArray(track.ElementOf(u"Subtitles"), track.Get<ScriptArray>(u"Subtitles"), 0);
                                Native::ResizeArray(track.ElementOf(u"Subtitles"), track.Get<ScriptArray>(u"Subtitles"), count);
                                track.Get<float>(u"Elapsed") = float(Pick(5));
                                for (int32_t k = 0; k < count; k++)
                                {
                                    const Native::Members line = track.InList(u"Subtitles", k);
                                    line.Get<float>(u"StartTime") = float(Pick(3)), line.Get<float>(u"Duration") = float(Pick(4)), line.Get<bool>(u"bIsSpeech") = Pick(2) != 0;
                                }
                            }
                        }
                    }
                    const uint8_t group = uint8_t(Pick(5) < 4 ? Pick(2) : 2 + Pick(3));
                    const float seconds = std::array{ 1.0f / 60, 1.0f / 30, 0.3f, 1.0f, 0.0001f }[Pick(5)];
                    if (kind == kGroup)
                    {
                        if (info)
                        {
                            As<float>(put(*info, u"TimeDilation")) = std::array{ 1.0f, 0.5f, 2.0f }[Pick(3)];
                            if (Pick(6))
                                As<ScriptObject*>(put(*info, u"Pauser")) = nullptr;
                        }
                        As<bool>(put(*discs, u"bTickMe")) = false;
                        const ObjectVariable& groups = Native::VariableOf(m_machine, *manager->type, u"TickGroups");
                        std::byte* const all = put(*manager, u"TickGroups");
                        for (uint32_t g = 0; g < groups.count; g++)
                        {
                            const Native::Members some(m_machine, *groups.structure, all + size_t(g) * groups.element_size);
                            some.Get<bool>(u"bDirty") = Pick(3) == 0;
                            for (int32_t i = 0; i < some.Get<ScriptArray>(u"Subsystems").count; i++)
                            {
                                const Native::Members one = some.InList(u"Subsystems", i);
                                one.Get<float>(u"Delta") = std::array{ 0.0f, 0.3f, 0.49f, 0.6f }[Pick(4)], one.Get<int32_t>(u"Priority") = int32_t(Pick(4)) - 1;
                                if (one.Get<ScriptObject*>(u"Instance") != discs)
                                    one.Get<bool>(u"bIsActive") = Pick(6) != 0;
                                if (g == 1 && Pick(12) == 0)
                                    one.Get<ScriptObject*>(u"Class") = nullptr;
                            }
                        }
                    }
                    std::vector<Step> steps;
                    if (kind == kEarn)
                        for (uint32_t i = 1 + Pick(5); i--;)
                        {
                            const What what = Pick(2) ? kTick : What(Pick(kCan + 1));
                            steps.push_back({ what, what == kLogin ? int32_t(Pick(2)) : what == kUnlocked ? int32_t(Pick(2)) : what == kWinId ? int32_t(Pick(48)) : what == kWin && list.count ? int32_t(Pick(uint32_t(list.count))) : 0 });
                        }
                    const bool check = Pick(4) == 0;
                    refused = int32_t(2 + Pick(4));
                    ours.clear(), theirs.clear(), g_dialog = 0;
                    const auto usual_of = [&](int32_t i) {
                        const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *earned, u"Achievements");
                        return m_machine.Use(m_machine.DefaultObject(m_machine.Use(Native::InList(m_machine, *earned, u"Achievements", all, i).Get<ScriptObject*>(u"Type"))));
                    };
                    const auto native = [&] {
                        PutNatively(puts);
                        m_engine.saved.check_achievements = check;
                        m_engine.achievements.give = [&](uint8_t user, int32_t id) { return ours.push_back(std::format("gives {} to {}", id, user)), id % refused != 0; };
                        m_engine.store_settings = [&](ScriptObject&) { stored++; };
                        for (const Step& s : steps)
                            switch (s.what)
                            {
                            case kTick: Native::TickAchievements(m_machine, m_engine, *earned); break;
                            case kBegin: Native::BeginAchievements(m_machine, m_engine, *earned); break;
                            case kEnd: Native::EndAchievements(m_machine, m_engine, *earned); break;
                            case kTell: Native::GiveEarned(m_machine, m_engine, *earned, false); break;
                            case kTellNow: Native::GiveEarned(m_machine, m_engine, *earned, true); break;
                            case kLogin: m_machine.Tell(*earned, u"OnLoginChange", uint8_t(s.value)); break;
                            case kUnlocked: m_machine.Tell(*earned, u"OnAchievementUnlocked", s.value != 0); break;
                            case kChanged: m_machine.Tell(*earned, u"OnAchievementsChanged", int32_t(0)); break;
                            case kWin: Native::WinAchievement(m_machine, m_engine, *usual_of(s.value)); break;
                            case kWinId: m_machine.Tell(*earned, u"Unlock", s.value); break;
                            case kCan: ours.push_back(std::format("can {}", Native::CanGiveAchievements(m_machine, m_engine))); break;
                            }
                        if (kind == kGallery)
                            Native::TickGallery(m_machine, m_engine, *gallery);
                        if (kind == kBegins)
                        {
                            Native::BeginGallery(m_machine, *gallery);
                            Native::SetCollectibles(m_machine, *things, Native::PlayerSetting(m_machine, m_engine, int32_t(Native::Setting::Collectibles)));
                            Native::KeepInSaves(m_machine, m_engine, *puzzles, u"SHGame.PuzzleSaveData");
                        }
                        if (kind == kGroup)
                            Native::TickServices(m_machine, m_engine, seconds, group);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        Write32(kCheck, check);
                        function(kGive) = [](PPCContext& ctx, uint8_t* base) {
                            const auto id = int32_t(ctx.r5.u32);
                            theirs.push_back(std::format("gives {} to {}", id, ctx.r4.u32 & 0xFF));
                            if (id % refused == 0)
                                return void(ctx.r3.u64 = 0);
                            PPCFunc* const forget = PPC_LOOKUP_FUNC(base, kForget);
                            forget(ctx, base), ctx.r3.u64 = 1;
                        };
                        function(kRead) = [](PPCContext& ctx, uint8_t* base) {
                            const uint64_t self = ctx.r3.u64, user = ctx.r4.u64 & 0xFF, title = ctx.r5.u64, text = ctx.r6.u64, images = ctx.r7.u64;
                            PPCFunc* const entry = PPC_LOOKUP_FUNC(base, kEntry);
                            ctx.r4.u64 = user, entry(ctx, base);
                            const uint32_t at = ctx.r3.u32 + 20;
                            if (base[at] == 0)
                                return base[at] = 1, void(ctx.r3.u64 = 1);
                            ctx.r3.u64 = self, ctx.r4.u64 = user, ctx.r5.u64 = title, ctx.r6.u64 = text, ctx.r7.u64 = images;
                            usual_read(ctx, base);
                        };
                        const struct Ended { decltype(function)& at; ~Ended() { at(kGive) = usual_give, at(kRead) = usual_read; } } ended{ function };
                        const auto call = [&](ScriptObject& who, uint32_t slot, uint32_t a, bool say = false) -> uint32_t {
                            PPCContext& ctx = NewContext();
                            const uint32_t self = m_to_guest.at(&who);
                            ctx.r3.u64 = self, ctx.r4.u64 = a, ctx.f1.f64 = seconds;
                            PPCFunc* const f = function(slot > 4096 ? slot : Read32(Read32(self) + slot));
                            const uint32_t code = RunOriginal(ctx, f);
                            if (!code && say)
                                theirs.push_back(std::format("can {}", ctx.r3.u32 != 0));
                            return code;
                        };
                        for (const Step& s : steps)
                        {
                            uint32_t code = 0;
                            switch (s.what)
                            {
                            case kTick: code = call(*earned, 288, 0); break;
                            case kBegin: code = call(*earned, 292, 0); break;
                            case kEnd: code = call(*earned, 296, 0); break;
                            case kTell: code = call(*earned, 0x82A514B0, 0); break;
                            case kTellNow: code = call(*earned, 0x82A514B0, 1); break;
                            case kLogin: code = call(*earned, 312, uint32_t(s.value)); break;
                            case kUnlocked: code = call(*earned, 316, uint32_t(s.value)); break;
                            case kChanged: code = call(*earned, 320, 0); break;
                            case kWin: code = call(*usual_of(s.value), 0x82A510C8, 0); break;
                            case kWinId:
                            {
                                const uint32_t at = m_to_guest.at(earned), all = Read32(at + 88);
                                for (uint32_t i = 0; i < Read32(at + 92); i++) // 82A518A8 without reading its number from a script
                                    if (int32_t(Read32(all + 12 * i)) == s.value)
                                    {
                                        if (uint8_t& now = GuestMemory::Base()[all + 12 * i + 4]; now == 0)
                                            now = 1;
                                        break;
                                    }
                                break;
                            }
                            case kCan: code = call(*earned, 308, 0, true); break;
                            }
                            if (code)
                                return code;
                        }
                        if (kind == kGallery)
                            return call(*gallery, 288, 0);
                        if (kind == kBegins)
                            for (ScriptObject* const one : { gallery, things, puzzles })
                                if (const uint32_t code = call(*one, 292, 0))
                                    return code;
                        if (kind == kGroup)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = m_to_guest.at(manager), ctx.r5.u64 = group, ctx.f1.f64 = seconds;
                            return RunOriginal(ctx, function(kGroupTurn));
                        }
                        return 0;
                    };
                    std::string shown = std::format("round {}, group {}:", round, group), why;
                    for (const Step& s : steps)
                        shown += std::format(" {}({})", int(s.what), s.value);
                    const int outcome = Both(title, shown, kind == kGallery ? *gallery : kind == kGroup ? *manager : *earned, round, why, native, original, [&](const Check&, const Differ& differ) {
                        for (size_t i = 0; i < std::max(ours.size(), theirs.size()); i++)
                            if (const std::string a = i < theirs.size() ? theirs[i] : "nothing", b = i < ours.size() ? ours[i] : "nothing"; a != b)
                            {
                                differ("what happens", a, b);
                                break;
                            }
                        if ((Read32(kCheck) != 0) != m_engine.saved.check_achievements)
                            differ("whether achievements are due", std::to_string(Read32(kCheck)), std::to_string(m_engine.saved.check_achievements));
                        told += ours.size();
                    });
                    m_engine.subsystems = rest, m_engine.achievements = {}, m_engine.store_settings = nullptr, m_engine.saved = {};
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                if (m_list)
                    std::printf("%s: %llu told, %llu times stored\n", title, static_cast<unsigned long long>(told), static_cast<unsigned long long>(stored));
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
