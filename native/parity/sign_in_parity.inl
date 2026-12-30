        // Part of the class in script_test.cpp: who plays, and the step that waits for somebody.

        // Somebody comes and goes: keys, what the platform says, those who listen and may keep one waiting, the window that tells the player, and the way back to the menu
        void RunSignIn(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject *const signs = Native::Subsystem(m_machine, m_engine, u"OurGameOnlineSubsystem.OurSignInManager"), *const saver = Native::SaveManager(m_machine, m_engine);
            ScriptObject *const op = m_world.Find(u"OurGameOnlineSubsystem.Default__SeqAct_SignIn"), *const platform = m_world.Find(u"Transient.OnlineSubsystemLive_0");
            ScriptObject *const player = Native::FirstPlayer(m_machine, m_engine);
            for (ScriptObject* const one : { signs, saver, op, platform, player })
                if (!one || !m_to_guest.contains(one))
                    return;
            ScriptObject* const local = Native::Field<ScriptObject*>(m_machine, *player, u"Player");
            ScriptObject* const window = Native::Field<ScriptObject*>(m_machine, *m_engine.engine, u"GameViewport");
            if (!local || !window)
                return;
            enum What : uint8_t { kTick, kWait, kKey, kWants, kLogIn, kFinish, kOut, kBegin, kEnd, kForget, kClosed, kThere, kElsewhere, kMay, kFilm, kStep, kUpdate, kEndStep, kState, kSaves };
            static constexpr const char* kNames[] = { "tick", "wait", "key", "wants", "login", "finish", "out", "begin", "end", "forget", "closed", "there", "elsewhere", "may", "film", "step", "update", "endstep", "state", "saves" };
            struct Step { What what; uint32_t value; bool on; };
            constexpr uint32_t kStorage = 0x8379018C, kGivenUp = 0x837AC04C, kMade = 0x83745C44; // -31879:396, -31878:-16308, -31884:23620
            const uint32_t signs_at = m_to_guest.at(signs), saver_at = m_to_guest.at(saver), op_at = m_to_guest.at(op), local_at = m_to_guest.at(local);
            const uint32_t person = m_to_guest.at(player), command = Read32(Read32(person) + 288), ask_may = Read32(Read32(saver_at) + 324), came = Read32(Read32(saver_at) + 336), show = Read32(Read32(m_to_guest.at(platform)) + 312);
            const auto function = [](uint32_t at) -> PPCFunc*& { return PPC_LOOKUP_FUNC(GuestMemory::Base(), at); };
            PPCFunc *const usual_command = function(command), *const usual_may = function(ask_may), *const usual_came = function(came), *const usual_show = function(show), *const usual_status = function(0x829E7C48);
            const uint32_t view = Read32(Read32(person + 880) + 100);
            ScriptObject* const keys_of_films = view ? NativeAt(Read32(view + 248)) : nullptr;
            static std::vector<std::string> theirs;
            static uint32_t may = 2;
            static bool there = true;
            std::vector<std::string> ours;
            const auto variable = [&](ScriptObject& o, const char16_t* name) -> const ObjectVariable& { return Native::VariableOf(m_machine, *o.type, name); };
            std::vector<ScriptObject*> films;
            if (const auto known = InterfaceFilmsThere())
                for (const auto* const some : { &known->loaded, &known->on_textures })
                    for (const auto& one : *some)
                        if (one && one->owner)
                            if (ScriptObject* const film = Native::Field<ScriptObject*>(m_machine, *one->owner, u"MovieInfo"); film && m_to_guest.contains(film))
                                films.push_back(film);
            m_machine.Register(u"SHGame.SHGameSaveMgr.CanSignIn", [](Native::NativeCall& call) { call.Return(uint8_t(may)); });
            ScriptObject* const graph = m_engine.levels[0].graphs.empty() ? nullptr : m_engine.levels[0].graphs[0];
            ScriptObject* const events[] = { m_world.Find(u"SHGame.Default__SeqEvent_SignInStarted"), m_world.Find(u"OurGameOnlineSubsystem.Default__SeqEvent_SignedOut") };
            std::vector<ScriptObject*> parts; // of the world, that are there and seen
            const ScriptArray& all_parts = Native::Field<ScriptArray>(m_machine, *m_engine.levels[0].actors[0], u"StreamingLevels");
            for (int32_t i = 0; i < all_parts.count; i++)
                if (ScriptObject* const part = Native::Steps::At(all_parts, i); part && Native::Field<ScriptObject*>(m_machine, *part, u"LoadedLevel") && !Native::Field<bool>(m_machine, *part, u"bHasUnloadRequestPending"))
                    parts.push_back(part);
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            std::map<int, uint32_t> states;
            uint64_t did = 0, windows = 0;
            const auto shown_later = m_engine.levels_to_show;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "sign-in", g_arena = kArena;
                m_random.seed(round);
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name, bool as_it_is = false) {
                    const ObjectVariable& v = variable(o, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    if (as_it_is)
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                    return puts.back().value->data;
                };
                As<ScriptObject*>(set(*op, u"MovieInfo")) = films.empty() || Pick(8) == 0 ? nullptr : films[Pick(uint32_t(films.size()))];
                As<uint8_t>(set(*op, u"RenderTextureMode")) = uint8_t(Pick(3)), As<uint8_t>(set(*op, u"ScaleMode")) = uint8_t(Pick(4));
                As<bool>(set(*player, u"bIsExternalUIOpen")) = Pick(10) == 0;
                As<bool>(set(*saver, u"LoadInProgress")) = Pick(4) == 0, As<bool>(set(*saver, u"SaveInProgress")) = Pick(4) == 0, As<bool>(set(*saver, u"ShouldCancelLoading")) = Pick(3) == 0;
                if (Pick(3) == 0) // as if this were the menu
                    Native::Members(m_machine, *variable(*m_engine.engine, u"LastURL").structure, set(*m_engine.engine, u"LastURL", true)).Get<std::u16string>(u"Map") = u"SHMenu";
                if (Pick(2))
                    As<ScriptName>(set(*signs, u"MsgBoxTextID")) = m_machine.NameFrom(u"Tips"), As<int32_t>(set(*signs, u"TicksToOpenMessageBox")) = int32_t(Pick(4));
                if (graph && Pick(3)) // the level's script wants to know who comes and goes
                {
                    const ObjectVariable& all = variable(*graph, u"SequenceObjects");
                    ScriptArray& things = As<ScriptArray>(set(*graph, u"SequenceObjects", true));
                    const int32_t had = things.count;
                    Native::ResizeArray(*all.element, things, had + 2);
                    for (int32_t i = 0; i < 2; i++)
                    {
                        reinterpret_cast<ScriptObject**>(things.data)[had + i] = events[i];
                        As<bool>(set(*events[i], u"bEnabled")) = Pick(4) != 0, As<int32_t>(set(*events[i], u"MaxTriggerCount")) = int32_t(Pick(3));
                        As<ScriptObject*>(set(*events[i], u"ParentSequence")) = graph;
                    }
                }
                ScriptObject* const coming = parts.empty() || Pick(3) ? nullptr : parts[Pick(uint32_t(parts.size()))];
                const bool only_shown_later = Pick(2) != 0;
                if (coming && !only_shown_later)
                    As<ScriptObject*>(set(*coming, u"LoadedLevel")) = m_world.Find(u"Engine.Default__Level");
                std::vector<Step> steps;
                const auto add = [&](What what, uint32_t most, bool on) { steps.push_back({ what, most ? Pick(most) : 0, on }); };
                if (Pick(3))
                    add(kStep, 0, true);
                for (uint32_t i = 3 + Pick(14); i--;)
                    switch (Pick(24))
                    {
                    case 0: case 1: case 2: case 3: case 4: case 5: add(kTick, 0, true); break;
                    case 6: add(kWait, 0, true); break;
                    case 7: case 8: case 9: add(kKey, 5, Pick(6) != 0); break; // one of the keys, or another
                    case 10: add(kWants, 0, true); break;
                    case 11: case 12: add(kLogIn, 0, Pick(8) != 0); break;
                    case 13: add(kFinish, 0, Pick(3) != 0); break;
                    case 14: add(kOut, 0, true); break;
                    case 15: add(Pick(3) ? kBegin : Pick(2) ? kEnd : kForget, 0, true); break;
                    case 16: add(kClosed, 0, true); break;
                    case 17: case 18: add(kThere, 0, Pick(2) != 0); add(kLogIn, 0, true); break;
                    case 19: add(Pick(2) ? kMay : kElsewhere, 3, Pick(2) != 0); break;
                    case 20: add(Pick(3) ? kUpdate : kEndStep, 0, true); break;
                    case 21: add(kState, 6, true); break;
                    case 22: add(Pick(3) ? kSaves : kFilm, 0, Pick(2) != 0); break;
                    case 23: add(kStep, 0, true); break;
                    }
                const bool was_there = Pick(5) != 0;
                ours.clear(), theirs.clear(), g_dialog = 0;
                const auto native = [&] {
                    PutNatively(puts);
                    m_engine.levels_to_show.clear();
                    if (coming && only_shown_later)
                        m_engine.levels_to_show.insert(Native::Field<ScriptObject*>(m_machine, *coming, u"LoadedLevel"));
                    there = was_there, may = 2;
                    m_engine.dialogs_made = int32_t(Read32(kMade)), m_engine.saved.given_up = false;
                    Native::FilmsOf(m_engine).interaction = keys_of_films;
                    bool plays = false;
                    m_engine.loading_films.plays = [&] { return plays; };
                    m_engine.show_sign_in = [&](bool online) { return ours.push_back(std::format("asks {}", online)), true; };
                    m_engine.saved.go_to = [&](const std::u16string& to) { ours.push_back("LocalTravel " + Plain(to)); };
                    const auto status = [&] { m_engine.signed_in[0] = there ? Native::EngineState::SignedIn::Here : Native::EngineState::SignedIn::Nobody; };
                    status();
                    for (const Step& s : steps)
                    {
                        const auto user = uint8_t(Native::Field<int32_t>(m_machine, *local, u"ControllerId") + !s.on);
                        ScriptObject* const keys = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *signs, u"SignInInteraction"));
                        const auto before = Native::Field<uint8_t>(m_machine, *signs, u"SignInState");
                        switch (s.what)
                        {
                        case kTick: Native::TickSignIns(m_machine, m_engine, *signs); break;
                        case kWait: Native::WaitForSignIn(m_machine, m_engine, *signs); break;
                        case kKey:
                            if (keys)
                            {
                                const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *keys, u"SignInKeys");
                                const ScriptName key = int32_t(s.value) < all.count ? reinterpret_cast<const ScriptName*>(all.data)[s.value] : m_machine.NameFrom(u"None");
                                ours.push_back(std::format("key {}", Native::KeyForSignIn(m_machine, m_engine, *keys, 0, key, s.on)));
                            }
                            break;
                        case kWants:
                            if (keys)
                                ours.push_back(std::format("wants {}", Native::SignInWantsInput(m_machine, *keys)));
                            break;
                        case kLogIn: Native::LogInChanged(m_machine, m_engine, *signs, user); break;
                        case kFinish:
                            if (keys)
                                Native::FinishSignIn(m_machine, m_engine, *signs, user, s.on);
                            break;
                        case kOut: Native::SignOut(m_machine, m_engine, *signs, user); break;
                        case kBegin: Native::BeginSignIns(m_machine, m_engine, *signs); break;
                        case kEnd: Native::EndSignIns(m_machine, m_engine, *signs); break;
                        case kForget: Native::ForgetSignInKeys(m_machine, m_engine, *signs); break;
                        case kClosed: m_machine.Tell(*signs, u"OnModalDialogResult", int32_t(0)); break;
                        case kThere: there = s.on, status(); break;
                        case kMay: may = s.value; break;
                        case kElsewhere: Native::Field<bool>(m_machine, *player, u"bIsExternalUIOpen") = s.on; break;
                        case kFilm: plays = s.on; break;
                        case kState: Native::Field<uint8_t>(m_machine, *signs, u"SignInState") = uint8_t(s.value); break;
                        case kSaves: Native::Field<bool>(m_machine, *saver, u"LoadInProgress") = s.on; break;
                        case kStep: Native::ActivateSignInStep(m_machine, m_engine, *op, 0x82A528D8); break;
                        case kUpdate: ours.push_back(std::format("goes on {}", !Native::Steps::UpdateStep(m_machine, m_engine, *op, 0x82A505B0, 0.1f))); break;
                        case kEndStep: Native::DeactivateSignInStep(m_machine, *op); break;
                        default: break;
                        }
                        if (const auto now = Native::Field<uint8_t>(m_machine, *signs, u"SignInState"); now != before)
                            states[before * 10 + now]++;
                    }
                    windows += uint64_t(m_engine.dialogs_made - int32_t(Read32(kMade)));
                };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    if (coming && only_shown_later)
                        Write32(m_to_guest.at(Native::Field<ScriptObject*>(m_machine, *coming, u"LoadedLevel")) + 676, 1);
                    there = was_there, may = 2;
                    Write32(kStorage, 1), Write32(kStorage + 4, 0), Write32(kGivenUp, 0); // a place for saved games was chosen, and nobody looks through it
                    function(0x829E7C48) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = there ? 2 : 0; };
                    function(ask_may) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = may; };
                    function(came) = [](PPCContext&, uint8_t*) {};
                    function(show) = [](PPCContext& ctx, uint8_t*) { 
                        theirs.push_back(std::format("asks {}", ctx.r4.u32 != 0));
                        if (const uint32_t players = Read32(ctx.r3.u32 + 800); players != 1 && players != 2 && players != 4) // the rest of 829E7AE0
                            Write32(ctx.r3.u32 + 800, 1);
                        Write32(ctx.r3.u32 + 2012, Read32(ctx.r3.u32 + 2012) | 0x80000000);
                        ctx.r3.u64 = 1;
                    };
                    function(command) = [](PPCContext& ctx, uint8_t* base) { // a text comes back
                        theirs.push_back(Plain(TextAt(ctx.r5.u32)));
                        std::memset(base + ctx.r3.u32, 0, 12);
                    };
                    g_films = {}, g_no_films = true;
                    const struct Ended { ~Ended() { g_no_films = false; } } ended;
                    const uint32_t state_at = signs_at + 92, keys_at = signs_at + 88;
                    for (const Step& s : steps)
                    {
                        const uint32_t keys = Read32(keys_at), user = (Read32(local_at + Guest(variable(*local, u"ControllerId")).offset) + !s.on) & 0xFF;
                        uint32_t self = signs_at, slot = 0;
                        PPCContext& ctx = NewContext();
                        ctx.r4.u64 = user;
                        switch (s.what)
                        {
                        case kTick: slot = 288; break;
                        case kWait: slot = 348; break;
                        case kKey:
                            if ((self = keys))
                            {
                                slot = 292, ctx.r4.u64 = 0;
                                ctx.r5.u64 = s.value < Read32(keys + 112) ? uint64_t(Read32(Read32(keys + 108) + 8 * s.value)) << 32 | Read32(Read32(keys + 108) + 8 * s.value + 4) : uint64_t(GuestIndex(u"None")) << 32;
                                ctx.r6.u64 = s.on ? 0 : 1;
                            }
                            break;
                        case kWants: self = keys, slot = keys ? 296 : 0; break;
                        case kLogIn: slot = 340; break;
                        case kFinish: slot = keys ? 352 : 0, ctx.r5.u64 = s.on; break;
                        case kOut: slot = 356; break;
                        case kBegin: slot = 292; break;
                        case kEnd: slot = 296; break;
                        case kForget: slot = 300; break;
                        case kClosed: slot = 360, ctx.r4.u64 = 0; break;
                        case kThere: there = s.on; break;
                        case kMay: may = s.value; break;
                        case kElsewhere:
                        {
                            const auto& v = Guest(variable(*player, u"bIsExternalUIOpen"));
                            Write32(person + v.offset, (Read32(person + v.offset) & ~v.mask) | (s.on ? v.mask : 0));
                            break;
                        }
                        case kFilm: g_films.plays = s.on; break;
                        case kSaves: Write32(saver_at + 104, (Read32(saver_at + 104) & ~0x20000000u) | (s.on ? 0x20000000u : 0)); break;
                        default: break;
                        }
                        uint32_t at = slot ? Read32(Read32(self) + slot) : s.what == kStep ? 0x82A528D8 : s.what == kUpdate ? 0x82A505B0 : s.what == kEndStep ? 0x82A529F0 : 0;
                        if (!slot && at)
                            self = op_at;
                        if (s.what == kState)
                            GuestMemory::Base()[state_at] = uint8_t(s.value);
                        if (!at)
                            continue;
                        ctx.r3.u64 = self, ctx.f1.f64 = 0.1f;
                        if (const uint32_t code = RunOriginal(ctx, function(at)))
                            return code;
                        if (s.what == kKey || s.what == kWants || s.what == kUpdate)
                            theirs.push_back(std::format("{} {}", s.what == kKey ? "key" : s.what == kWants ? "wants" : "goes on", s.what == kUpdate ? ctx.r3.u32 == 0 : ctx.r3.u32 != 0));
                    }
                    return 0;
                };
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" {}({},{})", kNames[s.what], s.value, s.on);
                const int outcome = Both("sign-in", shown, *signs, round, why, native, original, [&](const Check&, const Differ& differ) {
                    did += ours.size();
                    for (size_t i = 0; i < std::max(ours.size(), theirs.size()); i++)
                        if (const std::string a = i < theirs.size() ? theirs[i] : "nothing", b = i < ours.size() ? ours[i] : "nothing"; a != b)
                        {
                            differ("what happens", a, b);
                            break;
                        }
                    if ((Read32(kGivenUp) != 0) != m_engine.saved.given_up)
                        differ("loading is given up", std::to_string(Read32(kGivenUp)), std::to_string(m_engine.saved.given_up));
                    if (int32_t(Read32(kMade)) != m_engine.dialogs_made)
                        differ("how many windows there were", std::to_string(int32_t(Read32(kMade))), std::to_string(m_engine.dialogs_made));
                });
                function(0x829E7C48) = usual_status, function(command) = usual_command, function(ask_may) = usual_may, function(came) = usual_came, function(show) = usual_show;
                m_engine.signed_in[0] = Native::EngineState::SignedIn::Here, m_engine.loading_films = {}, m_engine.saved = {}, m_engine.show_sign_in = nullptr, m_engine.levels_to_show = shown_later;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            m_machine.Register(u"SHGame.SHGameSaveMgr.CanSignIn", [](Native::NativeCall& call) { call.Return(uint8_t(Native::MaySignIn::Succeed)); });
            if (m_list)
            {
                std::printf("sign-in: %zu films, %llu deeds, %llu windows;", films.size(), static_cast<unsigned long long>(did), static_cast<unsigned long long>(windows));
                for (const auto& [change, count] : states)
                    std::printf(" %d>%d:%u", change / 10, change % 10, count);
                std::puts("");
            }
            Report("sign-in", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Things that somebody carries begin to glow, or no longer, several times in a row
        void RunHighlights(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject *const op = m_world.Find(u"SHGame.Default__SeqAct_HighlightInventory"), *const player = Native::FirstPlayer(m_machine, m_engine), *const touched = m_engine.touched;
            ScriptObject* const pawn = player ? Native::Field<ScriptObject*>(m_machine, *player, u"Pawn") : nullptr;
            if (!op || !pawn || !touched || !m_to_guest.contains(op) || !m_to_guest.contains(touched))
                return;
            const std::vector<ScriptObject*> people = [&] {
                std::vector<ScriptObject*> all;
                for (const auto& [at, o] : m_by_address)
                    if (o->type && !m_world.IsClassDefault(*o) && m_to_guest.contains(o) && m_to_guest.at(o) == at && m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHPawn")))
                        all.push_back(o);
                return all;
            }();
            ScriptObject* const bag = Native::Field<ScriptObject*>(m_machine, *pawn, u"m_InventoryManager");
            std::vector<ScriptObject*> items;
            if (bag)
            {
                const ScriptArray& slots = Native::Field<ScriptArray>(m_machine, *bag, u"m_Slots");
                for (int32_t i = 0; i < slots.count; i++)
                    items.push_back(m_machine.Use(Native::InList(m_machine, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item")));
            }
            struct Step { bool on; uint8_t how; };
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t glowing = 0;
            std::map<std::string, uint32_t> reasons;
            const uint32_t op_at = m_to_guest.at(op);
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "highlights", g_arena = kArena;
                m_random.seed(round);
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name, bool as_it_is = false) {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    if (as_it_is)
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                    return puts.back().value->data;
                };
                const auto list = [&]<typename T>(const char16_t* name, const std::vector<T>& values) {
                    ScriptArray& all = As<ScriptArray>(set(*op, name));
                    Native::ResizeArray(Native::ElementOf(m_machine, *op, name), all, int32_t(values.size()));
                    std::copy(values.begin(), values.end(), reinterpret_cast<T*>(all.data));
                };
                As<ScriptObject*>(set(*op, u"m_Pawn")) = Pick(10) == 0 ? nullptr : Pick(8) == 0 ? people[Pick(uint32_t(people.size()))] : Pick(2) ? player : pawn;
                std::vector<int32_t> hands;
                std::vector<ScriptName> places;
                std::vector<std::u16string> names;
                for (uint32_t i = Pick(3); i--;)
                    hands.push_back(int32_t(Pick(4)) + (Pick(4) ? 1 : -1));
                for (uint32_t i = Pick(3); i--;)
                    places.push_back(Pick(2) ? ScriptName{} : m_machine.NameFrom(u"Tips"));
                static constexpr const char16_t* kIds[] = { u"player_right_fist", u"Player_Left_Fist", u"torch", u"" };
                for (uint32_t i = Pick(3); i--;)
                    names.push_back(kIds[Pick(uint32_t(std::size(kIds)))]);
                list(u"m_Equipped", hands), list(u"m_Holstered", places), list(u"m_ItemID", names);
                {
                    ScriptArray& inputs = As<ScriptArray>(set(*op, u"InputLinks", true));
                    Native::ResizeArray(Native::ElementOf(m_machine, *op, u"InputLinks"), inputs, 2);
                }
                for (ScriptObject* const item : items)
                    if (item && Pick(2))
                    {
                        if (Pick(2))
                            As<int32_t>(set(*item, u"m_AttachPointIndex")) = -1, As<bool>(set(*item, u"m_InHolster")) = Pick(3) != 0;
                        if (Pick(8) == 0)
                            As<ScriptObject*>(set(*item, u"m_Mesh")) = nullptr;
                    }
                if (Pick(5))
                {
                    ScriptArray& who = As<ScriptArray>(set(*touched, u"m_Instigators", true));
                    Native::ResizeArray(Native::ElementOf(m_machine, *touched, u"m_Instigators"), who, who.count + 1);
                    reinterpret_cast<ScriptObject**>(who.data)[who.count - 1] = pawn;
                }
                std::vector<Step> steps;
                for (uint32_t i = 1 + Pick(5); i--;)
                    steps.push_back({ Pick(3) != 0, uint8_t(Pick(9) ? Pick(3) : 3) });
                const auto native = [&] {
                    PutNatively(puts);
                    for (const Step& s : steps)
                    {
                        const ScriptArray& inputs = Native::Field<ScriptArray>(m_machine, *op, u"InputLinks");
                        Native::InList(m_machine, *op, u"InputLinks", inputs, 0).Get<bool>(u"bHasImpulse") = s.on, Native::InList(m_machine, *op, u"InputLinks", inputs, 1).Get<bool>(u"bHasImpulse") = !s.on;
                        Native::Field<uint8_t>(m_machine, *op, u"m_EffectType") = s.how;
                        Native::ActivateSmallStep(m_machine, m_engine, *op, 0x82BFCE30);
                        glowing += uint64_t(Native::Field<ScriptArray>(m_machine, *touched, u"m_Actors").count);
                    }
                };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    for (const Step& s : steps)
                    {
                        const uint32_t inputs = Read32(op_at + 144);
                        for (uint32_t i = 0; i < 2; i++)
                            Write32(inputs + 40 * i + 12, (Read32(inputs + 40 * i + 12) & 0x7FFFFFFF) | uint32_t(s.on == (i == 0)) << 31);
                        GuestMemory::Base()[op_at + 272] = s.how;
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = op_at;
                        if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82BFCE30)))
                            return code;
                    }
                    return 0;
                };
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" ({},{})", s.on, s.how);
                const int outcome = Both("highlights", shown, *op, round, why, native, original, [](const Check&, const Differ&) {});
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("highlights: %zu people, %zu things, %llu glowing\n", people.size(), items.size(), static_cast<unsigned long long>(glowing));
            Report("highlights", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
