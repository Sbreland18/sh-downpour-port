        // Part of the class in script_test.cpp: whole puzzles, from opening to solving.

        // Two steps with puzzles are made on both sides. Then the level's script, the player, the film and the camera do one thing after another.
        void RunPuzzles(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            const Native::DefinitionId managers = kind(u"OurGameGFx.OurGFxGuiManager"), puzzles = kind(u"SHGame.GuiScreen_Puzzle"), movies = kind(u"GFxUI.GFxMoviePlayer"), sequences = kind(u"Engine.Sequence");
            ScriptObject *manager = nullptr, *puzzle = nullptr, *graph = nullptr, *keeper = nullptr;
            std::set<uint32_t> calls; // the original's functions that call a film's
            for (const auto& [at, o] : m_by_address)
                if (o->type && m_to_guest.contains(o) && m_to_guest.at(o) == at)
                {
                    if (m_program.IsA(o->type->id, movies))
                        calls.insert(Read32(Read32(at) + 400));
                    if (m_world.IsClassDefault(*o))
                        continue;
                    if (m_program.IsA(o->type->id, managers))
                        manager = o;
                    else if (m_program.IsA(o->type->id, puzzles) && o->path.find(u"GuiManager") == std::u16string::npos)
                        puzzle = o;
                    else if (o->type->id == kind(u"SHGame.PuzzleManager"))
                        keeper = o;
                }
            for (ScriptObject* const o : m_live[sequences])
                if (!graph && o->type->id == sequences)
                    graph = o;
            if (!manager || !puzzle || !graph || !keeper || calls.size() != 1)
                return;
            const auto live = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[kind(cls)];
                ScriptObject* const o = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            const auto usual_one = [&](const char16_t* path) -> ScriptObject* {
                ScriptObject* const o = m_world.Find(path);
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            const auto variable = [&](const Native::ObjectType& type, const char16_t* name) -> const ObjectVariable& { return *type.by_name.at({ m_world.Names().Index(name), 0 }); };

            enum What : uint8_t { kTick, kScreens, kImpulse, kCommand, kClient, kFilmEnds, kBlended, kNoticed, kGoes, kRecall };
            struct Step { What what; uint32_t which, value, bits; float seconds; };
            // What the film asks its client for: the function, its place in the original and what it is given
            enum Given : uint8_t { kNumber, kText, kSomeTexts, kAnswer };
            struct Question { const char16_t* name; uint32_t function; Given given; };
            constexpr Question kQuestions[] = { { u"GetData", 0x82AD5000, kNumber }, { u"GetDifficulty", 0x82AD4F60, kNumber }, { u"Accomplished", 0x82AD5180, kText }, { u"FireEvent", 0x82AD5200, kText },
                { u"UpdateHints", 0x82AD52A0, kSomeTexts }, { u"ReadSettings", 0x82AD5358, kAnswer }, { u"WriteSettings", 0x82AD5448, kText }, { u"PlaySound", 0x82AD54E8, kText } };
            constexpr const char16_t *kCommands[] = { u"Cancel", u"Accomplished", u"accomplished", u"debug_reset", u"nothing" };
            constexpr const char16_t *kTexts[] = { u"353479", u"171678", u"911977", u"12.5", u"", u"__done=1|abc", u"__DONE=0|x", u"open", u"Close", u"a|b=2" };
            constexpr const char16_t *kLinks[] = { u"code", u"Clock1", u"level", u"disableInput" }, *kDeeds[] = { u"Reset", u"Open", u"Next" }, *kEvents[] = { u"open", u"close" };
            constexpr const char16_t *kVariables[] = { u"Engine.Default__SeqVar_Int", u"Engine.Default__SeqVar_Float", u"Engine.Default__SeqVar_String", u"Engine.Default__SeqVar_Bool", u"Engine.Default__SeqVar_RandomInt",
                u"Engine.Default__SeqVar_RandomFloat", u"Engine.Default__SeqVar_Object" };
            constexpr float kSeconds[] = { 0.0f, 0.03f, 0.1f, 0.25f, 0.6f, 5.0f };
            constexpr uint32_t kMake = 0x82375448, kErrors = 0x837906FC, kForgets = 0x837AAEDC, kLamp = 0x837CFBD8, kRecallAt = 0x82AD63E0, sounds_turn = 0x829F8E20;
            const uint32_t manager_at = m_to_guest.at(manager), graph_at = m_to_guest.at(graph), invoke = *calls.begin();
            static PPCFunc* usual = nullptr;
            static std::vector<uint32_t> their_turns;
            static std::vector<std::string> theirs;
            usual = PPC_LOOKUP_FUNC(GuestMemory::Base(), invoke);
            PPCFunc* const usual_turn = PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn);
            m_engine.memories = Memories();
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t told = 0, solved = 0, seen_films = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "puzzles", g_arena = kArena;
                m_random.seed(round);
                const bool redeem = Pick(3) == 0, two = Pick(3) == 0;
                std::vector<Step> steps;
                for (uint32_t i = 3 + Pick(16); i--;)
                {
                    constexpr What kWhat[] = { kTick, kTick, kTick, kTick, kTick, kScreens, kScreens, kScreens, kImpulse, kImpulse, kImpulse, kImpulse, kCommand, kCommand, kClient, kClient, kClient, kClient, kFilmEnds, kFilmEnds, kFilmEnds,
                        kBlended, kBlended, kBlended, kNoticed, kGoes, kRecall };
                    const What what = steps.empty() ? kImpulse : kWhat[Pick(uint32_t(std::size(kWhat)))];
                    const uint32_t most = what == kCommand ? uint32_t(std::size(kCommands)) : what == kClient ? uint32_t(std::size(kQuestions)) : 1;
                    steps.push_back({ what, Pick(most), Pick(uint32_t(std::size(kTexts))), steps.empty() ? 5 : Pick(3) ? 1u << Pick(7) : Pick(128), kSeconds[Pick(uint32_t(std::size(kSeconds)))] });
                    if (what == kCommand || what == kClient)
                        steps.back().bits = two ? Pick(2) : 0;
                    else if (what == kImpulse)
                        steps.back().which = two ? Pick(2) : 0;
                    if (what == kImpulse && Pick(4)) // which nobody notices otherwise
                        steps.push_back({ kTick, 0, 0, 0, 0.03f });
                }

                std::vector<Put> puts;      // in what is there
                std::vector<Put> puts_made; // in what is made
                const auto put = [&](ScriptObject& o, const char16_t* name, bool from_object = false) -> std::byte* {
                    const ObjectVariable& v = variable(*o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    if (from_object)
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                    return puts.back().value->data;
                };
                const auto texts = [&](ScriptObject& o, const char16_t* name, std::span<const char16_t* const> all, uint32_t count) {
                    ScriptArray& list = As<ScriptArray>(put(o, name));
                    Native::ResizeArray(*variable(*o.type, name).element, list, int32_t(count));
                    for (uint32_t i = 0; i < count; i++)
                        reinterpret_cast<std::u16string*>(list.data)[i] = all[i];
                };
                const uint32_t links = Pick(4) ? 1 + Pick(4) : 0, deeds = Pick(4), events = Pick(3);
                if (Pick(6))
                    texts(*puzzle, u"DataLinks", kLinks, links);
                texts(*puzzle, u"ActionLinks", kDeeds, deeds), texts(*puzzle, u"EventLinks", kEvents, events);
                As<bool>(put(*puzzle, u"bAutoReset")) = Pick(3) == 0, As<bool>(put(*puzzle, u"bCountIntoStats")) = Pick(3) != 0;
                As<bool>(put(*puzzle, u"bCaptureInput")) = Pick(4) != 0, As<bool>(put(*puzzle, u"bPauseGame")) = Pick(6) == 0;
                // Who looks at it, and through what
                ScriptObject *const camera = live(u"SHGame.SHPlayerCamera"), *through = Pick(2) ? live(u"SHGame.SHCameraActor") : nullptr;
                if (!through && Pick(2))
                    through = usual_one(u"SHGame.Default__SHCameraActor");
                ScriptObject* const target = !Pick(6) ? nullptr : through ? through : live(u"Engine.Actor");
                if (camera)
                    As<bool>(put(*camera, u"bCameraStateFrozen")) = Pick(6) == 0;
                if (m_engine.pickups)
                {
                    As<bool>(put(*m_engine.pickups, u"m_Unlocked")) = Pick(3) == 0;
                    // Things that a code unlocks: some that places in the level have
                    const ObjectVariable& v = variable(*m_engine.pickups->type, u"m_UnlockableRecords");
                    ScriptArray& records = As<ScriptArray>(put(*m_engine.pickups, u"m_UnlockableRecords"));
                    Native::ResizeArray(*v.element, records, int32_t(Pick(4)));
                    for (int32_t i = 0; i < records.count; i++)
                    {
                        const Native::Members one(m_machine, *v.element->structure, records.data + size_t(i) * v.element->element_size);
                        ScriptObject* const place = live(u"SHGame.SHPickupFactory");
                        ScriptObject* const what = place ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *place, u"m_ItemDef")) : nullptr;
                        one.Get<std::u16string>(u"m_ID") = what && Pick(5) ? Native::Inside(m_machine, *what, u"m_Data").Get<std::u16string>(u"m_ID") : std::u16string(u"nothing");
                        one.Get<int32_t>(u"m_Code") = int32_t(Pick(3)), one.Get<bool>(u"m_Unlocked") = Pick(4) == 0;
                    }
                }
                // A lamp that the player has, in hand or in the bag
                ScriptObject *const person = live(u"SHGame.SHPlayerPawn"), *const lamp = Pick(3) ? usual_one(u"SHGame.Default__SHInventory_GadgetFlashUV") : nullptr;
                if (person && lamp)
                {
                    As<bool>(put(*lamp, u"m_Enabled")) = Pick(4) != 0;
                    *put(*lamp, u"LightState") = std::byte(Pick(3));
                    if (!Native::Field<ScriptObject*>(m_machine, *lamp, u"m_Mesh"))
                        As<ScriptObject*>(put(*lamp, u"m_Mesh")) = live(u"Engine.SkeletalMeshComponent");
                    if (ScriptObject* const hands = Native::Field<ScriptObject*>(m_machine, *person, u"m_InventoryController"); hands && Pick(4))
                    {
                        const ObjectVariable& points = variable(*hands->type, u"m_AttachPoints");
                        if (ScriptArray& list = As<ScriptArray>(put(*hands, u"m_AttachPoints", true)); list.count)
                            Native::Members(m_machine, *points.element->structure, list.data).Get<ScriptObject*>(u"m_Item") = lamp;
                    }
                }
                if (Pick(2))
                {
                    const ObjectVariable& v = variable(*keeper->type, u"Store");
                    ScriptArray& store = As<ScriptArray>(put(*keeper, u"Store"));
                    Native::ResizeArray(*v.element, store, 2);
                    for (int32_t i = 0; i < 2; i++)
                    {
                        const auto part = [&](const char16_t* name) -> std::u16string& { return As<std::u16string>(store.data + size_t(i) * v.element->element_size + variable(*v.element->structure, name).offset); };
                        part(u"Identifier") = i ? u"__RedeemCode__" : u"something", part(u"Data") = kTexts[4 + Pick(3)];
                    }
                }
                if (Pick(6) == 0)
                    As<std::u16string>(put(*keeper, u"ActivePuzzle")) = u"something";
                // The variables that its links have
                std::vector<ScriptObject*> variables;
                for (const char16_t* const path : kVariables)
                    if (ScriptObject* const one = usual_one(path))
                    {
                        variables.push_back(one);
                        if (one->type->by_name.contains({ m_world.Names().Index(u"IntValue"), 0 }))
                            As<int32_t>(put(*one, u"IntValue")) = int32_t(Pick(1000)) - 500;
                        if (one->type->by_name.contains({ m_world.Names().Index(u"FloatValue"), 0 }))
                            As<float>(put(*one, u"FloatValue")) = float(Pick(1000)) * 0.37f - 90.0f;
                        if (one->type->by_name.contains({ m_world.Names().Index(u"StrValue"), 0 }))
                            As<std::u16string>(put(*one, u"StrValue")) = kTexts[Pick(uint32_t(std::size(kTexts)))];
                        if (one->type->by_name.contains({ m_world.Names().Index(u"bValue"), 0 }))
                            As<int32_t>(put(*one, u"bValue")) = int32_t(Pick(2));
                        if (one->type->by_name.contains({ m_world.Names().Index(u"ObjValue"), 0 }))
                            As<ScriptObject*>(put(*one, u"ObjValue")) = Pick(3) ? live(u"Engine.Actor") : nullptr;
                    }
                if (variables.empty())
                    return;
                std::vector<std::u16string> hints;
                {
                    const auto& all = Native::Field<ScriptArray>(m_machine, *puzzle, u"Actions");
                    for (int32_t i = 0; i < all.count; i++)
                        hints.push_back(m_world.Names().Text(Native::InList(m_machine, *puzzle, u"Actions", all, i).Get<ScriptName>(u"Ident")));
                }
                std::vector<std::vector<std::u16string>> hinted;
                for (const Step& s : steps)
                {
                    std::vector<std::u16string>& some = hinted.emplace_back();
                    if (s.what == kClient && kQuestions[s.which].given == kSomeTexts && !hints.empty())
                        for (uint32_t i = Pick(4); i--;)
                            some.push_back(hints[Pick(uint32_t(hints.size()))]);
                }

                // Fills a new step. Everything that it gets is remembered for the original.
                const auto fill = [&](ScriptObject& op) {
                    const size_t before = puts.size();
                    As<ScriptObject*>(put(op, u"ParentSequence")) = graph, As<ScriptObject*>(put(op, u"Puzzle")) = Pick(20) ? puzzle : nullptr;
                    As<float>(put(op, u"PuzzleSuccessDelay")) = Pick(2) ? float(Pick(10)) * 0.1f : 0.0f;
                    ScriptArray& targets = As<ScriptArray>(put(op, u"Targets"));
                    if (target)
                        Native::ResizeArray(*variable(*op.type, u"Targets").element, targets, 1), *reinterpret_cast<ScriptObject**>(targets.data) = target;
                    {
                        const ObjectVariable& v = variable(*op.type, u"PuzzleObserver");
                        const Native::Members observer(m_machine, *v.structure, put(op, u"PuzzleObserver", true));
                        observer.Get<float>(u"BlendInTime") = float(Pick(3)) * 0.4f, observer.Get<float>(u"BlendOutTime") = float(Pick(3)) * 0.4f;
                        observer.Get<Native::Vector>(u"LocationOffset") = { float(Pick(100)), float(Pick(100)) - 50.0f, 40.0f };
                        observer.Get<Native::Rotator>(u"RotationOffset") = { int32_t(Pick(9000)), int32_t(Pick(65536)), 0 };
                    }
                    if (ScriptObject* const chain = Pick(2) ? live(u"Engine.PostProcessChain") : nullptr)
                    {
                        const Native::Members effects(m_machine, *variable(*op.type, u"PuzzlePostProcess").structure, put(op, u"PuzzlePostProcess", true));
                        effects.Get<ScriptObject*>(u"PostProcess") = chain, effects.Get<float>(u"GlobalBlendTime") = float(Pick(3)) * 0.5f;
                    }
                    if (Pick(2))
                    {
                        const ObjectVariable& v = variable(*op.type, u"PuzzleData");
                        ScriptArray& data = As<ScriptArray>(put(op, u"PuzzleData"));
                        Native::ResizeArray(*v.element, data, int32_t(1 + Pick(2)));
                        for (int32_t i = 0; i < data.count; i++)
                        {
                            const Native::Members one(m_machine, *v.element->structure, data.data + size_t(i) * v.element->element_size);
                            one.Get<std::u16string>(u"Name") = kLinks[Pick(4)], one.Get<std::u16string>(u"Value") = kTexts[Pick(uint32_t(std::size(kTexts)))];
                        }
                    }
                    std::vector<std::u16string> films;
                    for (const char16_t* const name : { u"PuzzleEntryCameraAnims", u"PuzzleLeaveCameraAnims", u"PuzzleSuccessCameraAnims" })
                    {
                        const ObjectVariable& v = variable(*op.type, name);
                        ScriptArray& all = As<ScriptArray>(put(op, name));
                        Native::ResizeArray(*v.element, all, Pick(2) ? int32_t(Pick(4)) : 0);
                        for (int32_t i = 0; i < all.count; i++)
                        {
                            const Native::Members one(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size);
                            ScriptObject* const film = Pick(6) ? live(u"Engine.CameraAnim") : nullptr;
                            one.Get<ScriptObject*>(u"CameraAnim") = film;
                            if (film)
                                films.push_back(m_machine.NameOf(film));
                            for (const char16_t* const number : { u"Duration", u"BlendInTime", u"BlendOutTime" })
                                one.Get<float>(number) = Pick(3) ? float(Pick(10)) * 0.1f : 0.0f;
                        }
                    }
                    // Its inputs and exits, in groups
                    std::vector<std::u16string> entries{ u"Show", u"Hide", u"Gain Focus", u"Lose Focus" }, exits{ u"Visible", u"Closed", u"Failed", u"Succeed" };
                    const ObjectVariable& groups = variable(*op.type, u"Groups");
                    ScriptArray& all = As<ScriptArray>(put(op, u"Groups"));
                    Native::ResizeArray(*groups.element, all, Pick(10) ? 5 : 1);
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members one(m_machine, *groups.element->structure, all.data + size_t(i) * groups.element->element_size);
                        constexpr const char16_t* kNamesOf[] = { u"", u"actions", u"Entry Anims", u"leave anims", u"Success Anims" };
                        one.Get<std::u16string>(u"m_Name") = kNamesOf[i];
                        const int32_t in = i ? int32_t(entries.size()) : 0, out = i ? int32_t(exits.size()) : 0;
                        if (i == 1)
                            entries.insert(entries.end(), kDeeds, kDeeds + deeds), exits.insert(exits.end(), kEvents, kEvents + events);
                        else if (i)
                            for (const std::u16string& film : films)
                                exits.push_back(film + u" Start"), exits.push_back(film + u" Stop");
                        one.Get<int32_t>(u"m_ILinkFirst") = in, one.Get<int32_t>(u"m_ILinksNum") = int32_t(entries.size()) - in;
                        one.Get<int32_t>(u"m_OLinkFirst") = out, one.Get<int32_t>(u"m_OLinksNum") = int32_t(exits.size()) - out;
                    }
                    for (const auto& [name, own] : { std::pair{ u"InputLinks", &entries }, std::pair{ u"OutputLinks", &exits } })
                    {
                        const ObjectVariable& v = variable(*op.type, name);
                        ScriptArray& list = As<ScriptArray>(put(op, name));
                        Native::ResizeArray(*v.element, list, int32_t(own->size()));
                        for (size_t i = 0; i < own->size(); i++)
                            Native::Members(m_machine, *v.element->structure, list.data + i * v.element->element_size).Get<std::u16string>(u"LinkDesc") = (*own)[i];
                    }
                    const ObjectVariable& v = variable(*op.type, u"VariableLinks");
                    ScriptArray& list = As<ScriptArray>(put(op, u"VariableLinks"));
                    Native::ResizeArray(*v.element, list, int32_t(links) + 1);
                    for (int32_t i = 0; i < list.count; i++)
                    {
                        const Native::Members one(m_machine, *v.element->structure, list.data + size_t(i) * v.element->element_size);
                        one.Get<std::u16string>(u"LinkDesc") = i ? kLinks[i - 1] : u"Result";
                        if (!Pick(5))
                            continue;
                        ScriptArray& linked = one.Get<ScriptArray>(u"LinkedVariables");
                        Native::ResizeArray(one.ElementOf(u"LinkedVariables"), linked, 1);
                        *reinterpret_cast<ScriptObject**>(linked.data) = variables[Pick(uint32_t(variables.size()))];
                    }
                    std::vector<Put> own(std::make_move_iterator(puts.begin() + std::ptrdiff_t(before)), std::make_move_iterator(puts.end()));
                    puts.erase(puts.begin() + std::ptrdiff_t(before), puts.end());
                    PutNatively(own);
                    std::ranges::move(own, std::back_inserter(puts_made));
                };

                std::vector<std::string> ours;
                std::vector<uint32_t> turns;
                std::vector<ScriptObject*> ops;
                theirs.clear(), their_turns.clear();
                HearAsOriginal();
                m_engine.forgets_pressed_keys = Read32(kForgets) != 0, m_engine.lamp_before_puzzle = Read32(kLamp) != 0;
                m_engine.quiet_for_screens = int32_t(Read32(0x8373F870));
                const auto native = [&] {
                    m_engine.sounds_now = [&](bool on) { turns.push_back(on); };
                    Native::FilmsOf(m_engine).overhear = [&](const std::u16string& function, std::span<const Native::Flash::Value> values) {
                        std::string all = Plain(function) + ":";
                        for (const auto& v : values)
                            all += v.IsText() ? " '" + Plain(*v.text) + "'" : v.kind == Native::Flash::Value::Bool ? std::string(v.number != 0 ? " true" : " false") : std::format(" {}", v.number);
                        ours.push_back(all);
                    };
                    PutNatively(puts);
                    const auto list = [&](const char16_t* name) -> ScriptArray& { return Native::Field<ScriptArray>(m_machine, *graph, name); };
                    for (const char16_t* const name : { u"ActiveSequenceOps", u"DelayedActivatedOps", u"NestedSequences" })
                        Native::ResizeArray(Native::ElementOf(m_machine, *graph, name), list(name), 0);
                    Native::Field<bool>(m_machine, *graph, u"bEnabled") = true;
                    for (uint32_t i = 0; i < (two ? 2u : 1u); i++)
                    {
                        ScriptObject* const op = m_machine.MakeObject(kind(i == 0 && redeem ? u"SHGame.SeqAct_RedeemCode" : u"SHGame.SeqAct_Puzzle"), graph, {}, nullptr);
                        fill(*op), ops.push_back(op);
                        Native::Steps::Append(m_machine, *graph, u"SequenceObjects", op);
                    }
                    for (size_t number = 0; number < steps.size(); number++)
                    {
                        const Step& s = steps[number];
                        ScriptObject& op = *ops[s.what == kImpulse ? s.which : s.what == kCommand || s.what == kClient ? s.bits : 0];
                        ScriptObject* const screen = m_machine.Use(Native::Field<ScriptObject*>(m_machine, op, u"Screen"));
                        ScriptObject* const client = screen ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *screen, u"Client")) : nullptr;
                        const std::u16string text = kTexts[s.value];
                        switch (s.what)
                        {
                        case kTick: Native::UpdateSequence(m_machine, m_engine, *graph, s.seconds); break;
                        case kScreens: Native::TickScreens(m_machine, m_engine, *manager, s.seconds); break;
                        case kImpulse:
                        {
                            const ScriptArray& inputs = Native::Field<ScriptArray>(m_machine, op, u"InputLinks");
                            for (int32_t i = 0; i < inputs.count; i++)
                                if (s.bits >> i & 1)
                                    Native::InList(m_machine, op, u"InputLinks", inputs, i).Get<bool>(u"bHasImpulse") = true;
                            ScriptArray& next = list(u"ActiveSequenceOps");
                            bool waits = false;
                            for (int32_t i = 0; i < next.count; i++)
                                waits = waits || Native::Steps::At(next, i) == &op;
                            if (!waits)
                                Native::InsertInArray(Native::ElementOf(m_machine, *graph, u"ActiveSequenceOps"), next, 0, 1), *reinterpret_cast<ScriptObject**>(next.data) = &op;
                            break;
                        }
                        case kCommand:
                            if (screen)
                                Native::ScreenCommand(m_machine, m_engine, *screen, Native::Field<ScriptObject*>(m_machine, *screen, u"Movie"), kCommands[s.which], text);
                            break;
                        case kClient:
                            if (!client)
                                break;
                            switch (const Question& one = kQuestions[s.which]; one.given)
                            {
                            case kNumber: m_machine.Tell(*client, one.name, int32_t(s.value)); break;
                            case kText: m_machine.Tell(*client, one.name, text); break;
                            case kAnswer:
                            {
                                std::u16string answer;
                                const Native::ScriptFunction& f = *m_machine.FindFunction(*client, m_machine.NameFrom(one.name));
                                std::vector<std::byte> block(f.type->size + 16);
                                m_machine.Call(*client, f, block.data(), reinterpret_cast<std::byte*>(&answer));
                                ours.push_back("settings " + Plain(answer));
                                break;
                            }
                            case kSomeTexts:
                            {
                                const Native::ScriptFunction& f = *m_machine.FindFunction(*client, m_machine.NameFrom(one.name));
                                Block block(*f.type);
                                ScriptArray& names = As<ScriptArray>(block.data + f.parameters.at(0)->offset);
                                Native::ResizeArray(*f.parameters[0]->element, names, int32_t(hinted[number].size()));
                                for (size_t i = 0; i < hinted[number].size(); i++)
                                    reinterpret_cast<std::u16string*>(names.data)[i] = hinted[number][i];
                                m_machine.Call(*client, f, block.data, nullptr);
                                break;
                            }
                            }
                            break;
                        case kFilmEnds:
                            for (ScriptObject* const one : ops)
                                if (ScriptObject* const film = Native::Inside(m_machine, *one, u"AnimData").Get<ScriptObject*>(u"Inst"))
                                    Native::Field<bool>(m_machine, *m_machine.Use(film), u"bFinished") = true, seen_films++;
                            break;
                        case kBlended:
                            if (camera)
                            {
                                const auto& weights = Native::Field<ScriptArray>(m_machine, *camera, u"CameraActors");
                                for (int32_t i = 0; i < weights.count; i++)
                                    Native::InList(m_machine, *camera, u"CameraActors", weights, i).Get<float>(u"Weight") = s.seconds > 0.2f ? 0.0f : 0.5f;
                                if (ScriptObject* const mode = Native::Field<ScriptObject*>(m_machine, *camera, u"ActiveCameraMode"))
                                    Native::Field<float>(m_machine, *m_machine.Use(mode), u"Weight") = s.seconds > 0.2f ? 1.0f : 0.5f;
                            }
                            break;
                        case kNoticed:
                            for (ScriptObject* const one : ops)
                            {
                                const ScriptArray& outputs = Native::Field<ScriptArray>(m_machine, *one, u"OutputLinks");
                                for (int32_t i = 0; i < outputs.count; i++)
                                    Native::InList(m_machine, *one, u"OutputLinks", outputs, i).Get<bool>(u"bHasImpulse") = false;
                            }
                            break;
                        case kGoes: Native::PuzzleGoes(m_machine, m_engine, op); break;
                        case kRecall: Native::PuzzleLoaded(m_machine, m_engine, op); break;
                        }
                    }
                    for (ScriptObject* const op : ops)
                        solved += Native::Field<bool>(m_machine, *op, u"bSuccessful");
                };
                const auto original = [&]() -> uint32_t {
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = [](PPCContext& ctx, uint8_t*) { their_turns.push_back(ctx.r4.u32 & 0xFF); };
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), invoke) = [](PPCContext& ctx, uint8_t* base) {
                        if (Read32(ctx.r4.u32 + 60)) // the film is there
                        {
                            const uint32_t list = Read32(ctx.r6.u32), count = Read32(ctx.r6.u32 + 4);
                            std::string all = Plain(TextAt(ctx.r5.u32)) + ":";
                            for (uint32_t i = 0; i < count; i++)
                                switch (const uint32_t one = list + 24 * i; GuestMemory::Base()[one])
                                {
                                case 2: all += std::format(" {}", double(std::bit_cast<float>(Read32(one + 8)))); break;
                                case 3: all += " '" + Plain(TextAt(one + 12)) + "'"; break;
                                case 4: all += Read32(one + 4) ? " true" : " false"; break;
                                default: all += std::format(" kind {}", GuestMemory::Base()[one]);
                                }
                            theirs.push_back(all);
                        }
                        usual(ctx, base);
                    };
                    const auto give = [&](const std::u16string& text) {
                        const uint32_t at = Allocate(12), size = text.empty() ? 0 : uint32_t(text.size() + 1), letters = Allocate(size * 2 + 2);
                        for (uint32_t i = 0; i < size; i++)
                            GuestMemory::Base()[letters + 2 * i] = uint8_t(text.c_str()[i] >> 8), GuestMemory::Base()[letters + 2 * i + 1] = uint8_t(text.c_str()[i]);
                        Write32(at, size ? letters : 0), Write32(at + 4, size), Write32(at + 8, size);
                        return at;
                    };
                    const auto offset = [&](const Native::ObjectType& type, const char16_t* name) { return Guest(variable(type, name)).offset; };
                    const auto bit = [](uint32_t at, uint32_t which, bool on) { Write32(at, on ? Read32(at) | which : Read32(at) & ~which); };
                    PutInOriginal(puts);
                    Write32(graph_at + 260 + 4, 0), Write32(graph_at + 236 + 4, 0);
                    Write32(graph_at + 224, Allocate(64)), Write32(graph_at + 224 + 4, 0), Write32(graph_at + 224 + 8, 16);
                    bit(graph_at + 272, 0x80000000, true);
                    std::vector<uint32_t> made;
                    for (ScriptObject* const op : ops)
                    {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = m_to_guest.at(m_world.Refer(op->type->id.package, op->type->id.object)), ctx.r4.u64 = graph_at, ctx.r5.u64 = ctx.r6.u64 = ctx.r7.u64 = 0, ctx.r8.u64 = Read32(kErrors), ctx.r9.s64 = -1, ctx.r10.u64 = 0;
                        if (const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kMake)))
                            return failed;
                        made.push_back(ctx.r3.u32), m_to_guest[op] = made.back();
                    }
                    PutInOriginal(puts_made);
                    {
                        const uint32_t list = graph_at + 212, count = Read32(list + 4), all = Allocate(4 * (count + 2));
                        for (uint32_t i = 0; i < count; i++)
                            Write32(all + 4 * i, Read32(Read32(list) + 4 * i));
                        for (size_t i = 0; i < made.size(); i++)
                            Write32(all + 4 * (count + uint32_t(i)), made[i]);
                        Write32(list, all), Write32(list + 4, count + uint32_t(made.size())), Write32(list + 8, count + uint32_t(made.size()));
                    }
                    for (size_t number = 0; number < steps.size(); number++)
                    {
                        const Step& s = steps[number];
                        const uint32_t op = made[s.what == kImpulse ? s.which : s.what == kCommand || s.what == kClient ? s.bits : 0], screen = Read32(op + 444), client = screen ? Read32(screen + 104) : 0;
                        PPCContext& ctx = NewContext();
                        uint32_t function = 0, answer = 0;
                        const auto slot = [&](uint32_t object, uint32_t n) { ctx.r3.u64 = object, function = Read32(Read32(object) + n); };
                        switch (s.what)
                        {
                        case kTick: slot(graph_at, 380), ctx.f1.f64 = s.seconds; break;
                        case kScreens: slot(manager_at, 284), ctx.f1.f64 = s.seconds; break;
                        case kImpulse:
                        {
                            for (uint32_t i = 0; i < Read32(op + 148); i++)
                                if (s.bits >> i & 1)
                                    bit(Read32(op + 144) + 40 * i + 12, 0x80000000, true);
                            const uint32_t next = graph_at + 224, count = Read32(next + 4);
                            bool waits = false;
                            for (uint32_t i = 0; i < count; i++)
                                waits = waits || Read32(Read32(next) + 4 * i) == op;
                            if (waits)
                                break;
                            const uint32_t all = Allocate(64);
                            Write32(all, op);
                            for (uint32_t i = 0; i < count; i++)
                                Write32(all + 4 + 4 * i, Read32(Read32(next) + 4 * i));
                            Write32(next, all), Write32(next + 4, count + 1), Write32(next + 8, 16);
                            break;
                        }
                        case kCommand:
                            if (screen)
                                slot(screen, 304), ctx.r4.u64 = Read32(screen + 108), ctx.r5.u64 = 0, ctx.r6.u64 = give(kCommands[s.which]), ctx.r7.u64 = give(kTexts[s.value]);
                            break;
                        case kClient:
                        {
                            const Question& one = kQuestions[s.which];
                            if (!client)
                                break;
                            function = one.function, ctx.r3.u64 = client;
                            if (one.given == kNumber)
                                ctx.r4.u64 = s.value;
                            else if (one.given == kText)
                                ctx.r4.u64 = give(kTexts[s.value]);
                            else if (one.given == kAnswer)
                                answer = Allocate(12), ctx.r3.u64 = answer, ctx.r4.u64 = client;
                            else
                            {
                                const uint32_t names = Allocate(12), count = uint32_t(hinted[number].size()), all = Allocate(12 * count + 4);
                                for (uint32_t i = 0; i < count; i++)
                                    std::memcpy(GuestMemory::Base() + all + 12 * i, GuestMemory::Base() + give(hinted[number][i]), 12);
                                Write32(names, count ? all : 0), Write32(names + 4, count), Write32(names + 8, count);
                                ctx.r4.u64 = names;
                            }
                            break;
                        }
                        case kFilmEnds:
                            for (const uint32_t one : made)
                                if (const uint32_t film = Read32(one + 404 + 36))
                                    bit(film + offset(m_world.Type(kind(u"Engine.CameraAnimInst")), u"bFinished"), Guest(variable(m_world.Type(kind(u"Engine.CameraAnimInst")), u"bFinished")).mask, true);
                            break;
                        case kBlended:
                            if (camera)
                            {
                                const uint32_t at = m_to_guest.at(camera), weights = at + offset(*camera->type, u"CameraActors");
                                const ObjectVariable& element = *variable(*camera->type, u"CameraActors").element;
                                for (uint32_t i = 0; i < Read32(weights + 4); i++)
                                    Write32(Read32(weights) + i * Guest(element).element_size + offset(*element.structure, u"Weight"), std::bit_cast<uint32_t>(s.seconds > 0.2f ? 0.0f : 0.5f));
                                if (const uint32_t mode = Read32(at + offset(*camera->type, u"ActiveCameraMode")))
                                    Write32(mode + offset(m_world.Type(kind(u"SHGame.CameraMode")), u"Weight"), std::bit_cast<uint32_t>(s.seconds > 0.2f ? 1.0f : 0.5f));
                            }
                            break;
                        case kNoticed:
                            for (const uint32_t one : made)
                                for (uint32_t i = 0; i < Read32(one + 160); i++)
                                    bit(Read32(one + 156) + 48 * i + 24, 0x80000000, false);
                            break;
                        case kGoes: slot(op, 356); break;
                        case kRecall: // 82AD69E0: lwz r10,480(r11) / bctrl / mr r4,r30 / bl 82ad63e0
                        {
                            const uint32_t text = Allocate(12);
                            ctx.r3.u64 = text, ctx.r4.u64 = op;
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(op) + 480))))
                                return code;
                            NewContext();
                            ctx.r3.u64 = text, ctx.r4.u64 = op + 448, function = kRecallAt;
                            break;
                        }
                        }
                        if (function)
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function)))
                                return code;
                        if (answer)
                            theirs.push_back("settings " + Plain(GuestText(answer)));
                    }
                    return 0;
                };
                const auto results = [&](const Check&, const Differ& differ) {
                    told += ours.size();
                    if (turns != their_turns)
                        differ("turns of the sounds", std::to_string(their_turns.size()), std::to_string(turns.size()));
                    if (Read32(0x8373F870) != uint32_t(m_engine.quiet_for_screens))
                        differ("screens that want silence", std::to_string(Read32(0x8373F870)), std::to_string(m_engine.quiet_for_screens));
                    if ((Read32(kForgets) != 0) != m_engine.forgets_pressed_keys)
                        differ("whether pressed keys are forgotten", std::to_string(Read32(kForgets)), std::to_string(m_engine.forgets_pressed_keys));
                    if ((Read32(kLamp) != 0) != m_engine.lamp_before_puzzle)
                        differ("whether the lamp was on before", std::to_string(Read32(kLamp)), std::to_string(m_engine.lamp_before_puzzle));
                    for (size_t i = 0; i < std::max(ours.size(), theirs.size()); i++)
                        if (const std::string a = i < theirs.size() ? theirs[i] : "nothing", b = i < ours.size() ? ours[i] : "nothing"; a != b)
                        {
                            differ("what is told", a, b);
                            break;
                        }
                };
                std::string why, shown = "round " + std::to_string(round) + (redeem ? " code" : "") + (two ? " two" : "") + ":";
                constexpr const char* kShown[] = { "tick", "screens", "impulse", "command", "client", "film_ends", "blended", "noticed", "goes", "recall" };
                for (const Step& s : steps)
                    shown += std::format(" {}({},{},{},{})", s.what == kClient ? Plain(kQuestions[s.which].name) : s.what == kCommand ? Plain(kCommands[s.which]) : kShown[s.what], s.which, s.value, s.bits, s.seconds);
                const int outcome = Both("puzzles", shown, *graph, round, why, native, original, results);
                PPC_LOOKUP_FUNC(GuestMemory::Base(), invoke) = usual, PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = usual_turn;
                m_engine.sounds_now = nullptr, m_engine.heard.clear(), m_engine.forgets_pressed_keys = m_engine.lamp_before_puzzle = false;
                if (m_engine.films)
                    m_engine.films->overhear = nullptr;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("puzzles: %llu solved, %llu films ended, %llu times films were told something\n", static_cast<unsigned long long>(solved), static_cast<unsigned long long>(seen_films), static_cast<unsigned long long>(told));
            Report("puzzles", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
