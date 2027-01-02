// Part of ParityTest (script_test.cpp): the blows and habits of single monsters (character_monsters.cpp, character_enemies.cpp, character_miners.cpp). Hardly any monster is in
// the snapshots, so the values that the class of each state begins with are used, on the first stage of a person who is there. One of the branches of that stage and its
// children get the names that the state looks for.

        void RunMonsters(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            struct Kind
            {
                const char16_t* state;
                const char16_t* tree; // null: the state's own name
                std::initializer_list<const char16_t*> children;
                std::initializer_list<const char16_t*> actions; // the first one mostly
                const char16_t* who = nullptr; // what kind of person it has to be
            };
            static const Kind kKinds[] = {
                { u"SHGame.AnimStateSpecialShadow", u"Special", { u"ChangePose" }, { u"SHGame.ShadowActionSpecial" } },
                { u"SHGame.AnimStateSpecialFlirt", u"Special", { u"ChangePose" }, { u"SHGame.FlirtActionSpecial" } },
                { u"SHGame.AnimStateSpecialNapier", u"Special", { u"Scared" }, { u"SHGame.NapierActionSpecial" } },
                { u"SHGame.AnimStateSpecialScreamer", u"Special", { u"SpecialIdle", u"SpecialLookAround", u"SpecialLookAtPlayer", u"SpecialDodge", u"SpecialFear" }, { u"SHGame.ScreamerActionSpecial" } },
                { u"SHGame.AnimStateAttackFerryman", u"Combat", { u"Attack" }, { u"SHGame.PawnActionAttackStandard" } },
                { u"SHGame.AnimStateAttackBogeyman", nullptr, { u"Normal", u"NormalRight", u"NormalLeft", u"Swing", u"ShockWave", u"HealBegin", u"HealCall", u"HealLoop", u"HealEnd" }, { u"SHGame.BogeymanActionAttack" }, u"SHGame.SHPawnBogeymanBase" },
                { u"SHGame.AnimStateAttackMiner", nullptr, { u"AttackFast", u"AttackSlow", u"AttackRange", u"AttackLandOn" }, { u"SHGame.MinerActionAttack" } },
                { u"SHGame.AnimStateAttackName", nullptr, { u"AttackFast", u"AttackSlow", u"AttackRange", u"AttackLandOn" }, { u"SHGame.PawnActionAttackName", u"SHGame.PawnActionAttackName", u"SHGame.MinerActionAttack", u"SHGame.BogeymanActionAttack" } },
                { u"SHGame.AnimStateAttackFlirt", u"Combat", { u"AttackFlipLoop", u"AttackSprint", u"AttackFlipBackAttack", u"AttackFlipAttackFromFeet", u"AttackFlipAttackFromHands", u"AttackFlipJumpOver" }, { u"SHGame.FlirtActionAttack" } },
                { u"SHGame.AnimStateAttackNPC", u"Combat", { u"Attack", u"AttackSpecial", u"GrabJump", u"PullOut" }, { u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionAttackSpecial" } },
                { u"SHGame.AnimStateAttackScreamer", u"Combat", { u"Attack", u"AttackScreamer", u"AttackSpecial", u"GrabJump", u"PullOut", u"Grab", u"GrabBiteProgress", u"GrabBiteFail", u"GrabBiteSuccess" },
                  { u"SHGame.ScreamerActionAttack", u"SHGame.ScreamerActionAttack", u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionAttackSpecial", u"SHGame.PawnActionHidespotTakeOut", u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionStopCloseCombat" } },
                { u"SHGame.AnimStateMinerJump", nullptr, { u"Jump1", u"Jump2", u"Jump3", u"Jump4" }, { u"SHGame.MinerActionJumpUp", u"SHGame.MinerActionJumpDown" }, u"SHGame.SHPawnMinerBase" },
                { u"SHGame.AnimStateMinerCrawl", nullptr, { u"Idle", u"Turn", u"MoveForward" }, { u"SHGame.MinerActionAttack" }, u"SHGame.SHPawnMinerBase" },
                { u"SHGame.AnimStateMoveShadeMass", u"Move", { u"Move", u"Stand" }, { u"SHGame.PawnActionMove" } },
            };
            static constexpr const char16_t* kHeard[] = { u"SHGame.PawnActionDamage", u"SHGame.PawnActionDamage", u"SHGame.PawnActionHit", u"SHGame.PawnActionCrouch", u"SHGame.PawnActionBlindedStart",
                                                          u"SHGame.PawnActionBlocked", u"SHGame.PawnActionAttackStandard", u"SHGame.BogeymanActionAttack", u"SHGame.PawnActionStand", u"SHGame.MinerActionAttack", u"SHGame.MinerActionAttack", u"SHGame.PawnActionStartCloseCombat" };
            enum Deed : uint32_t { kEnter, kTick, kEnds, kTakes, kLeaves, kMoves, kHearsNote, kAsked, kDeeds };
            constexpr const char* kShown[] = { " begins", " goes on", " an animation ends", " hears", " is left", " moves", " a note", " is asked" };
            ScriptObject* const controller = Native::FirstPlayer(m_machine, m_engine);
            ScriptObject* const player = controller ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *controller, u"Pawn")) : nullptr;
            const auto pattern_of = [&](const char16_t* cls) -> ScriptObject* {
                const Native::DefinitionId id = m_program.Find(cls);
                ScriptObject* const o = id ? m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, id)) : nullptr;
                return o && m_to_guest.contains(o) ? m_machine.Use(o) : nullptr;
            };
            std::vector<ScriptObject*> people;
            for (ScriptObject* const o : m_live[m_program.Find(u"SHGame.SHPawn")])
                if (o && m_to_guest.contains(o))
                    if (ScriptObject* const mesh = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(o), u"Mesh"); mesh && m_program.IsA(m_machine.Use(mesh)->type->id, m_program.Find(u"OurGameAnim.AnimSkelMeshComponent")) && Native::FirstStage(m_machine, *mesh))
                        people.push_back(o);
            if (!player || people.empty())
                return;
            std::vector<std::u16string> words{ u"CloseCombat", u"Hide", u"Damage", u"Stand", u"TurnLeftOrRight", u"TurnL90Or180", u"TurnR90Or180", u"Turn90Weight", u"Turn180Weight", u"Turn", u"Blow" };
            for (const Kind& kind : kKinds)
            {
                words.insert(words.end(), kind.children.begin(), kind.children.end());
                if (kind.tree)
                    words.push_back(kind.tree);
            }
            GiveNames(words);
            if (m_list)
                std::printf("monsters: %zu persons for them\n", people.size());
            for (const Kind& kind : kKinds)
            {
                const std::string title = "monsters: " + Plain(kind.state).substr(7);
                if (m_only.starts_with("monsters:") && title.find(m_only.substr(9)) == std::string::npos)
                    continue;
                ScriptObject* const state = pattern_of(kind.state);
                const Native::Persons::Act* const act = state ? Native::Persons::ActOf(m_machine, *state) : nullptr;
                if (!act)
                {
                    if (m_list)
                        std::printf("%s: nobody knows it here\n", title.c_str());
                    continue;
                }
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds && bad <= 8; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const ObjectVariable& v) -> std::byte* {
                        for (const Put& one : puts)
                            if (one.object == &o && one.variable == &v)
                                return one.value->data;
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        for (uint32_t i = 0; i < v.count; i++)
                            Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                        return puts.back().value->data;
                    };
                    const auto put = [&](ScriptObject& o, const char16_t* name) { return set(o, Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name)); };
                    const auto has = [&](ScriptObject& o, const char16_t* name) { return o.type->by_name.contains({ m_world.Names().Index(name), 0 }); };
                    const auto is = [&](ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
                    const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };

                    ScriptObject& someone = *people[Pick(uint32_t(people.size()))];
                    ScriptObject& mesh = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, someone, u"Mesh"));
                    const auto with_body = [&](ScriptObject& monster) -> ScriptObject& { // in the place of the person who is there
                        for (const char16_t* const part : { u"Mesh", u"CylinderComponent", u"CollisionComponent", u"WorldInfo" })
                            As<ScriptObject*>(put(monster, part)) = Native::Field<ScriptObject*>(m_machine, someone, part);
                        As<Native::Vector>(put(monster, u"Location")) = Native::Field<Native::Vector>(m_machine, someone, u"Location");
                        As<ScriptObject*>(put(mesh, u"Owner")) = &monster;
                        return monster;
                    };
                    ScriptObject* const monster = kind.who && Pick(12) ? pattern_of(kind.who) : nullptr;
                    ScriptObject& person = monster ? with_body(*monster) : someone;
                    ScriptObject& stage = *Native::FirstStage(m_machine, mesh);
                    // A branch with animations, which gets the names
                    std::vector<ScriptObject*> branches;
                    const Native::Children below(m_machine, stage);
                    for (int32_t i = 0; i < below.Count(); i++)
                        if (ScriptObject* const one = below.Node(i); one && is(*m_machine.Use(one), u"OurGameAnim.AnimSubTreeNode") && Native::Children(m_machine, *one).Count())
                            branches.push_back(one);
                    if (branches.empty())
                    {
                        left++, reasons["no branches"]++;
                        continue;
                    }
                    ScriptObject& tree = *branches[Pick(uint32_t(branches.size()))];
                    const bool screams = std::u16string_view(kind.state).ends_with(u"AttackScreamer"), strikes = screams || std::u16string_view(kind.state).ends_with(u"AttackNPC");
                    const ScriptName own = m_machine.NameFrom(screams && Pick(2) ? Pick(3) ? u"CloseCombat" : +u"Hide" : std::u16string_view(kind.state).ends_with(u"ShadeMass") && Pick(2) ? u"Stand" : strikes && Pick(8) == 0 ? u"Damage" : kind.tree ? kind.tree : u"Blow");
                    for (ScriptObject* const one : branches) // only one has the name
                        if (one != &tree && Native::Field<ScriptName>(m_machine, *one, u"NodeName") == own)
                            As<ScriptName>(put(*one, u"NodeName")) = ScriptName{};
                    if (Pick(20))
                        As<ScriptName>(put(tree, u"NodeName")) = own;
                    if (!kind.tree)
                        As<ScriptName>(put(*state, u"m_Name")) = own;
                    const ScriptArray& children = As<ScriptArray>(put(tree, u"Children"));
                    std::vector<int32_t> named;
                    const uint32_t first = Pick(uint32_t(kind.children.size()));
                    for (int32_t i = 0; i < children.count; i++)
                    {
                        const Native::Members child = Native::InList(m_machine, tree, u"Children", children, i);
                        child.Get<ScriptName>(u"Name") = Pick(20) ? m_machine.NameFrom(kind.children.begin()[(first + uint32_t(i)) % kind.children.size()]) : ScriptName{};
                        named.push_back(i);
                    }
                    const int32_t child = named[Pick(uint32_t(std::min<size_t>(named.size(), kind.children.size())))];
                    As<int32_t>(put(tree, u"ActiveChildIndex")) = Pick(6) ? child : int32_t(Pick(uint32_t(children.count)));
                    ScriptObject* node = nullptr;
                    std::vector<ScriptObject*> blends, parts;
                    for (ScriptObject* one : Native::NodesBelow(m_machine, Native::Children(m_machine, tree).Node(child)))
                        if (one && m_to_guest.contains(one))
                        {
                            m_machine.Use(one);
                            if (is(*one, u"Engine.AnimNodeSequence") && (!node || Pick(2)))
                                node = one;
                            if (is(*one, u"Engine.AnimNodeBlendPerBone"))
                                parts.push_back(one);
                            else if (is(*one, u"Engine.AnimNodeBlend"))
                                blends.push_back(one);
                        }
                    if (std::u16string_view(kind.state) == u"SHGame.AnimStateAttackMiner" && !parts.empty() && Pick(5)) // nodes of others make a tree to turn with
                    {
                        std::vector<ScriptObject*> others;
                        for (ScriptObject* const one : m_live[m_program.Find(u"Engine.AnimNodeBlend")])
                            if (one && m_to_guest.contains(one) && m_program.Path(m_machine.Use(one)->type->id) == u"Engine.AnimNodeBlend" && Native::Children(m_machine, *one).Count() == 2 && others.size() < 4)
                                others.push_back(one);
                        if (others.size() == 4)
                        {
                            const auto under = [&](ScriptObject& above, int32_t which, ScriptObject& one) {
                                const ScriptArray& all = As<ScriptArray>(put(above, u"Children"));
                                if (which < all.count)
                                    Native::InList(m_machine, above, u"Children", all, which).Get<ScriptObject*>(u"Anim") = &one;
                            };
                            under(*parts[0], 1, *others[0]), under(*others[0], int32_t(Pick(2)), *others[1]), under(*others[1], 0, *others[2]), under(*others[1], 1, *others[3]);
                            blends = { others[0], others[1], nullptr, others[2], others[3] };
                            if (Pick(2))
                                std::swap(blends[1], blends[2]);
                        }
                    }
                    // The turning body of a miner's blow
                    if (!parts.empty() && Pick(4))
                        As<ScriptName>(put(*parts[0], u"NodeName")) = m_machine.NameFrom(u"Turn");
                    for (size_t i = 0; i < blends.size() && i < 5; i++)
                        if (blends[i] && Pick(6))
                            As<ScriptName>(put(*blends[i], u"NodeName")) = m_machine.NameFrom(std::array{ u"TurnLeftOrRight", u"TurnL90Or180", u"TurnR90Or180", u"Turn90Weight", u"Turn180Weight" }[i]);
                    if (node)
                    {
                        ScriptObject* const sequence = Native::Field<ScriptObject*>(m_machine, *node, u"AnimSeq");
                        const float length = sequence ? Native::Field<float>(m_machine, *m_machine.Use(sequence), u"SequenceLength") : 0.0f, now = length * some(0, 1);
                        As<float>(put(*node, u"CurrentTime")) = now, As<float>(put(*node, u"PreviousTime")) = std::max(0.0f, now - some(0, 0.05f)), As<bool>(put(*node, u"bPlaying")) = Pick(8) != 0;
                        std::vector<ScriptObject*> infos, blows;
                        for (ScriptObject* const one : m_live[m_program.Find(u"SHGame.AnimNotifySHInfo")])
                            if (one && m_to_guest.contains(one) && infos.size() < 4)
                                infos.push_back(m_machine.Use(one));
                        for (ScriptObject* const one : m_live[m_program.Find(u"SHGame.AnimNotifyAttackInfo")])
                            if (one && m_to_guest.contains(one) && blows.size() < 20)
                                blows.push_back(m_machine.Use(one));
                        if (sequence && Pick(3) && infos.size() == 4) // what it tells on its way
                        {
                            const ScriptArray& all = As<ScriptArray>(put(*sequence, u"Notifies"));
                            Native::ResizeArray(Native::ElementOf(m_machine, *sequence, u"Notifies"), const_cast<ScriptArray&>(all), 5);
                            for (int32_t i = 0; i < 5; i++)
                            {
                                const Native::Members event = Native::InList(m_machine, *sequence, u"Notifies", all, i);
                                ScriptObject* const what = i < 4 ? infos[size_t(i)] : blows.empty() || Pick(5) == 0 ? nullptr : blows[Pick(uint32_t(blows.size()))];
                                event.Get<float>(u"Time") = length * (float(i) + some(0, 1)) * 0.2f, event.Get<ScriptObject*>(u"Notify") = what;
                                if (i < 4)
                                    As<uint8_t>(put(*what, u"Info")) = std::array<uint8_t, 4>{ uint8_t(Pick(2) ? 4 : 10), 1, 2, uint8_t(Pick(2) ? 5 : 11) }[size_t(i)];
                            }
                        }
                    }

                    // Whom it goes against, and where they are
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
                    ScriptObject* const other = people.size() > 1 && Pick(2) ? people[Pick(uint32_t(people.size()))] : pattern_of(u"SHGame.SHPlayerPawn");
                    const float reach = std::array{ 300.0f, 300.0f, 60.0f, 15.0f }[Pick(4)];
                    if (other && Pick(2))
                        As<Native::Vector>(put(*other, u"Velocity")) = { some(-300, 300), some(-300, 300), some(-5, 5) };
                    if (other && other != &person)
                        As<Native::Vector>(put(*other, u"Location")) = { at.x + some(-reach, reach), at.y + some(-reach, reach), at.z + some(-20, 20) };
                    As<Native::Rotator>(put(person, u"Rotation")) = { 0, int32_t(Pick(65536)) - 32768, 0 };
                    As<Native::Vector>(put(person, u"MoveVelocity")) = std::array{ Native::Vector{}, Native::Vector{ some(-1, 1), some(-1, 1), 0 }, Native::Vector{ some(-200, 200), some(-200, 200), 0 } }[Pick(3)];
                    As<Native::Vector>(put(person, u"InputMove")) = Pick(2) ? Native::Vector{} : Native::Vector{ some(-1, 1), some(-1, 1), some(-0.1f, 0.1f) };
                    As<bool>(put(person, u"bAfterHitInAttack")) = Pick(2);
                    for (const char16_t* const time : { u"AfterHitAnimRate", u"AfterHitAnimRateHoldTime", u"AfterHitAnimRateRecoveryTime" })
                        As<float>(put(person, time)) = some(0, 0.3f);
                    As<uint8_t>(put(person, u"Physics")) = Pick(3) ? 1 : uint8_t(Pick(2) ? 8 : 2);
                    As<uint8_t>(put(mesh, u"RootMotionMode")) = uint8_t(Pick(3) ? 3 : Pick(4)), As<uint8_t>(put(mesh, u"RootMotionRotationMode")) = uint8_t(Pick(2));

                    // The values of a state or an action, as far as they say nothing about others
                    const auto vary = [&](ScriptObject& o, const char16_t* until) {
                        for (const Native::ObjectType* t = o.type; t && m_program.Path(t->id) != until; t = t->parent)
                            for (const ObjectVariable& v : t->variables)
                            {
                                const std::u16string called = m_program.Name(v.id);
                                switch (v.type)
                                {
                                case VariableType::Bool: As<bool>(set(o, v)) = Pick(2) != 0; break;
                                case VariableType::Byte: As<uint8_t>(set(o, v)) = uint8_t(Pick(6)); break;
                                case VariableType::Float: As<float>(set(o, v)) = called.find(u"Angle") != std::u16string::npos || called.find(u"Speed") != std::u16string::npos || called.find(u"RotationRate") != std::u16string::npos ? some(0, 180)
                                        : called.find(u"Distance") != std::u16string::npos ? some(0, 200) : Pick(4) ? some(0, 0.3f) : some(0, 2); break;
                                case VariableType::Int: As<int32_t>(set(o, v)) = called.find(u"Index") != std::u16string::npos || called.find(u"Idx") != std::u16string::npos ? (Pick(6) ? child : -1) : int32_t(Pick(5)); break;
                                default: break;
                                }
                            }
                    };
                    const auto known_action = [&](const char16_t* cls) -> ScriptObject* {
                        ScriptObject* const action = pattern_of(cls);
                        if (!action)
                            return nullptr;
                        vary(*action, u"OurGameFramework.ActorAction");
                        As<int32_t>(put(*action, u"m_Status")) = Pick(6) ? 2 : int32_t(Pick(5));
                        if (has(*action, u"m_Target") && !is(*action, u"SHGame.PawnActionUse"))
                            As<ScriptObject*>(put(*action, u"m_Target")) = Pick(5) ? other : nullptr;
                        if (has(*action, u"m_TargetPosition"))
                            As<Native::Vector>(put(*action, u"m_TargetPosition")) = at + Native::Vector{ some(-reach, reach), some(-reach, reach), some(-20, 20) };
                        if (has(*action, u"m_Destination"))
                            As<Native::Vector>(put(*action, u"m_Destination")) = at + Native::Vector{ some(-50, 50), some(-50, 50), some(-500, 500) };
                        if (has(*action, u"m_DodgeIndex"))
                            As<int32_t>(put(*action, u"m_DodgeIndex")) = int32_t(Pick(3));
                        if (has(*action, u"m_Actor"))
                            As<ScriptObject*>(put(*action, u"m_Actor")) = Pick(5) ? other : nullptr;
                        if (has(*action, u"m_AttackName"))
                            As<ScriptName>(put(*action, u"m_AttackName")) = Pick(8) ? Native::InList(m_machine, tree, u"Children", children, child).Get<ScriptName>(u"Name") : ScriptName{};
                        if (has(*action, u"m_PawnDamageInfo"))
                            Native::Members(m_machine, Native::Inside(m_machine, *action, u"m_PawnDamageInfo").Type(), put(*action, u"m_PawnDamageInfo")).Get<int32_t>(u"m_Reaction") = int32_t(Pick(6));
                        return action;
                    };
                    ScriptObject* const action = Pick(15) ? known_action(Pick(3) ? *kind.actions.begin() : kind.actions.begin()[Pick(uint32_t(kind.actions.size()))]) : nullptr;
                    ScriptObject* heard = known_action(kHeard[Pick(uint32_t(std::size(kHeard)))]);
                    if (!action && heard && std::u16string_view(kind.tree ? kind.tree : u"") == u"Combat" && is(*heard, u"SHGame.PawnActionDamage"))
                        heard = nullptr; // 82BC9B28: an enemy in the middle of a blow always has an action; the original does not look whether that is so
                    As<ScriptObject*>(put(stage, u"m_ActiveAction")) = action;
                    As<ScriptObject*>(put(stage, u"m_ActiveState")) = nullptr, As<ScriptObject*>(put(stage, u"m_TransitionState")) = state;
                    {
                        ScriptArray& all = As<ScriptArray>(put(person, u"m_ActiveActions"));
                        Native::ResizeArray(Native::ElementOf(m_machine, person, u"m_ActiveActions"), all, action ? 1 : 0);
                        if (action)
                            reinterpret_cast<ScriptObject**>(all.data)[0] = action;
                    }
                    vary(*state, u"OurGameAnim.AnimStateBase");
                    As<ScriptObject*>(put(*state, u"m_AnimStageNode")) = &stage;
                    for (const char16_t* const way : { u"AttackDirection" })
                        if (has(*state, way))
                            As<Native::Vector>(put(*state, way)) = Native::Persons::Ahead({ 0, int32_t(Pick(65536)), 0 });
                    for (const char16_t* const name : { u"SubTreeNode", u"CrawlTreeNode", u"JumpTreeNode" })
                        if (has(*state, name))
                            As<ScriptObject*>(put(*state, name)) = Pick(12) ? &tree : nullptr;
                    if (has(*state, u"ActiveSequenceNode"))
                        As<ScriptObject*>(put(*state, u"ActiveSequenceNode")) = Pick(6) ? node : nullptr;
                    if (has(*state, u"IgnoredTarget"))
                        As<ScriptObject*>(put(*state, u"IgnoredTarget")) = Pick(2) ? other : nullptr;
                    for (const char16_t* const name : { u"MyAction", u"AttackAction" })
                        if (has(*state, name))
                            As<ScriptObject*>(put(*state, name)) = action;
                    if (has(*state, u"TurnBlendNode"))
                        As<ScriptObject*>(put(*state, u"TurnBlendNode")) = parts.empty() || Pick(3) == 0 ? nullptr : parts[0];
                    if (has(*state, u"AttackTurnInfo"))
                    {
                        const Native::Members turn(m_machine, Native::Inside(m_machine, *state, u"AttackTurnInfo").Type(), put(*state, u"AttackTurnInfo"));
                        turn.Get<uint8_t>(u"TurnState") = uint8_t(Pick(6)), turn.Get<Native::Rotator>(u"TargetRotation") = { 0, int32_t(Pick(65536)), 0 }, turn.Get<float>(u"TurnTime2Go") = some(0, 0.2f);
                        turn.Get<ScriptName>(u"TurnTreeName") = m_machine.NameFrom(u"Stand"), turn.Get<ScriptName>(u"TurnLinkName") = m_machine.NameFrom(u"Turn");
                    }

                    // What an animation tells
                    ScriptObject* const note = pattern_of(Pick(3) ? u"SHGame.AnimNotifySHInfo" : u"SHGame.AnimNotifyAttackInfo");
                    if (note && has(*note, u"Info"))
                        As<uint8_t>(put(*note, u"Info")) = std::array<uint8_t, 8>{ 1, 2, 3, 10, 11, 18, 19, uint8_t(Pick(25)) }[Pick(8)];
                    if (note && has(*note, u"RelativeAttackTargetLocation"))
                        As<Native::Vector>(put(*note, u"RelativeAttackTargetLocation")) = { some(-200, 200), some(-50, 50), 0 };

                    std::vector<std::pair<Deed, float>> deeds(1 + Pick(4));
                    std::string shown;
                    for (auto& [deed, seconds] : deeds)
                    {
                        do
                            deed = Deed(Pick(kDeeds)), seconds = some(0.005f, 0.05f);
                        while ((deed == kEnds && (!act->hears_of_end || !node)) || (deed == kTakes && (!act->takes || !heard)) || (deed == kTick && !act->tick) || (deed == kMoves && !act->moves) || (deed == kHearsNote && (!note || !node)) || (deed == kAsked && (!heard || !std::u16string_view(kind.state).ends_with(u"MinerCrawl"))));
                        shown += kShown[deed];
                    }
                    std::vector<uint32_t> ours, theirs;
                    const auto native = [&] {
                        PutNatively(puts);
                        for (const auto& [deed, seconds] : deeds)
                            switch (deed)
                            {
                            case kEnter: act->enter(m_machine, m_engine, *state); break;
                            case kTick: act->tick(m_machine, m_engine, *state, seconds); break;
                            case kEnds: act->hears_of_end(m_machine, m_engine, *state, stage, tree, *node); break;
                            case kTakes: ours.push_back(act->takes(m_machine, m_engine, *state, heard)); break;
                            case kLeaves: act->leave(m_machine, m_engine, *state); break;
                            case kAsked: ours.push_back(Native::Persons::MinerCrawlAnswers(m_machine, m_engine, *state, heard) == Native::Persons::WalkerSays::Later); break;
                            case kHearsNote: Native::Persons::StateHearsNote(m_machine, m_engine, *state, *note, *node); break;
                            default: act->moves(m_machine, m_engine, *state, seconds); break;
                            }
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        constexpr uint32_t kSlots[] = { 328, 308, 336, 412, 332, 316, 400, 408 };
                        for (const auto& [deed, seconds] : deeds)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = m_to_guest.at(state);
                            if (deed == kTick || deed == kMoves)
                                ctx.f1.f64 = double(seconds);
                            else if (deed == kEnds)
                                ctx.r4.u64 = m_to_guest.at(&stage), ctx.r5.u64 = m_to_guest.at(&tree), ctx.r6.u64 = m_to_guest.at(node);
                            else if (deed == kHearsNote)
                                ctx.r4.u64 = m_to_guest.at(note), ctx.r5.u64 = m_to_guest.at(node);
                            else if (deed == kTakes || deed == kAsked)
                                ctx.r4.u64 = m_to_guest.at(heard), ctx.r5.u64 = Allocate(16), ctx.r6.u64 = ctx.r5.u64 + 8;
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(ctx.r3.u32) + kSlots[deed]))))
                                return code;
                            if (deed == kTakes || deed == kAsked)
                                theirs.push_back(deed == kAsked ? ctx.r3.u32 == 2 : ctx.r3.u32 & 0xFF); // 82BD8E68: 2 if it waits
                        }
                        return 0;
                    };
                    std::string why;
                    const int outcome = Both(title, "round " + std::to_string(round) + ":" + shown, *state, round, why, native, original, [&](const Check&, const Differ& differ) {
                        for (size_t i = 0; i < ours.size() && i < theirs.size(); i++)
                            if (ours[i] != theirs[i])
                                differ("whether it takes an action", std::to_string(theirs[i]), std::to_string(ours[i]));
                    });
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why + (why.find("m_Status") != std::string::npos ? shown : "")]++;
                }
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
