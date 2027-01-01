// Part of the comparison in script_test.cpp: the turns of the services of the player's own mind.

        // Commands that wait for a brain's actions, and actions that go on
        void VaryBrain(const auto& set, const auto& put, ScriptObject& brain, ScriptObject& layer, const std::vector<ScriptObject*>& requests, const std::vector<ScriptObject*>& agents, bool whole)
        {
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto is = [&](ScriptObject& o, const char16_t* cls) { return Native::Steps::Is(m_machine, o, cls); };
            const auto list = [&](ScriptObject& o, const char16_t* name) -> const ScriptArray& { return Native::Field<ScriptArray>(m_machine, o, name); };
            ScriptObject &actions = *in(brain, u"m_ActionLayer"), &tactics = *in(brain, u"m_TacticalLayer"), &resources = *Native::ServiceOf(m_machine, layer, u"Resources");
            ScriptObject& now = *Native::ServiceOf(m_machine, layer, u"State");
            const float time = 100.0f + float(Pick(100)) * 0.1f;
            As<float>(set(now, u"m_Time")) = time;
            const auto about = [&] { return time + float(int32_t(Pick(9)) - 3) * 0.5f; };
            const auto agent = [&]() -> ScriptObject* { return agents.empty() ? nullptr : agents[Pick(uint32_t(agents.size()))]; };
            struct Way // a command and what the layer has for it
            {
                ScriptName name;
                ScriptObject* action;
            };
            std::vector<Way> ways;
            for (int32_t i = 0; i < list(actions, u"m_StateBackUp").count; i++)
            {
                const ScriptArray& choices = list(*m_machine.Use(Native::Steps::At(list(actions, u"m_StateBackUp"), i)), u"m_Array");
                if (choices.count > 0)
                    if (ScriptObject* const action = in(*m_machine.Use(Native::Steps::At(choices, 0)), u"m_MyAction"))
                        ways.push_back({ reinterpret_cast<const ScriptName*>(list(actions, u"m_CommandBackUp").data)[i], action });
            }
            std::vector<ScriptObject*> chosen; // go on already. The game never makes new ones after one that goes on
            for (uint32_t n = Pick(4); n-- > 0;)
            {
                const uint32_t which = Pick(uint32_t(ways.size()));
                chosen.push_back(ways[which].action);
                std::erase_if(ways, [&](const Way& way) { return way.action == chosen.back(); });
            }
            std::vector<ScriptObject*> free, asked = requests;
            for (ScriptObject* o : m_defaults)
                if (m_to_guest.contains(o) && is(*o, u"OurGameAI.AICommand"))
                    free.push_back(o);
            static constexpr std::pair<const char16_t*, const char16_t*> kSuits[] = {
                { u"OurGameAI.AIActionParallel", u"OurGameAI.AICommandParallel" }, { u"OurGameAI.AIActionSerial", u"OurGameAI.AICommandSerial" }, { u"OurGameAI.AIActionNot", u"OurGameAI.AICommandNot" },
                { u"SHGameAI.AIActionFindPath", u"SHGameAI.AICommandFindPath" }, { u"SHGameAI.AIActionFollowPath", u"SHGameAI.AICommandFollowPath" },
                { u"SHGameAI.SHAIActionDoSomethingAt", u"SHGameAI.SHAICommandDoSomethingAt" }, { u"SHGameAI.SHAIActionMoveStop", u"SHGameAI.SHAICommandMoveStop" },
                { u"SHGameAI.SHAIActionPlayerMove", u"SHGameAI.SHAICommandPlayerMove" }, { u"SHGameAI.SHAIActionRequest", u"SHGameAI.SHAICommandRequest" },
                { u"SHGameAI.SHAIActionSpeech", u"SHGameAI.SHAICommandSpeech" }, { u"SHGameAI.SHAIActionWait", u"SHGameAI.SHAICommandWait" } };
            const auto request = [&](const char16_t* cls) -> ScriptObject* {
                std::vector<ScriptObject*> fit;
                for (ScriptObject* o : asked)
                    if (is(*o, cls))
                        fit.push_back(o);
                if (fit.empty())
                    return nullptr;
                ScriptObject* const o = fit[Pick(uint32_t(fit.size()))];
                asked.erase(std::ranges::find(asked, o));
                As<uint8_t>(set(*o, u"m_Status")) = uint8_t(Pick(2) ? 0 : Pick(3));
                return o;
            };
            // `for_action`: what it is to be good for; if there is no such command left, any
            const auto place_at = [&](const Native::Members& place, ScriptObject* c) {
                place.Get<ScriptObject*>(u"m_AICommand") = c, place.Get<uint8_t>(u"m_Status") = uint8_t(c ? 1 + Pick(2) : Pick(5));
                place.Get<bool>(u"m_ReferenceCountingEnabled") = c && As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
            };
            const auto inside = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, *Native::VariableOf(m_machine, *o.type, name).structure, set(o, name)); };
            const auto command = [&](const auto& self, ScriptObject* for_action, uint32_t depth) -> ScriptObject* {
                std::vector<ScriptObject*> fit;
                const char16_t* cls = nullptr;
                for (const auto& [action, suits] : kSuits)
                    if (for_action && is(*for_action, action) && Pick(20))
                        cls = suits;
                for (ScriptObject* o : free)
                    if (cls ? is(*o, cls) || (is(*o, u"SHGameAI.SHAICommandWaitRandom") && !std::u16string_view(cls).compare(u"SHGameAI.SHAICommandWait")) : is(*o, u"OurGameAI.AICommandSimple"))
                        fit.push_back(o);
                if (fit.empty())
                    return nullptr;
                ScriptObject* const o = m_machine.Use(fit[Pick(uint32_t(fit.size()))]);
                free.erase(std::ranges::find(free, o));
                if (!is(*o, u"OurGameAI.AICommandNot"))
                    As<uint8_t>(set(*o, u"m_Status")) = uint8_t(Pick(8) ? 1 : Pick(5));
                As<int32_t>(set(*o, u"m_ReferencersNumber")) = 3 + int32_t(Pick(3));
                As<bool>(set(*o, u"m_ReferenceCountingEnabled")) = Pick(4) != 0, As<bool>(set(*o, u"m_Interruptible")) = Pick(2) != 0;
                As<float>(set(*o, u"m_MaxTime")) = float(int32_t(Pick(6)) - 1);
                As<ScriptName>(set(*o, u"m_CommandName")) = ways[Pick(uint32_t(ways.size()))].name;
                for (const Way& way : ways)
                    if (way.action == for_action)
                        As<ScriptName>(set(*o, u"m_CommandName")) = way.name;
                const auto part = [&]() -> ScriptObject* { return depth > 1 ? nullptr : self(self, ways[Pick(uint32_t(ways.size()))].action, depth + 1); };
                if (is(*o, u"OurGameAI.AICommandNot"))
                    place_at(inside(*o, u"m_SubCommand"), part());
                if (is(*o, u"OurGameAI.AICommandMulti"))
                    for (const char16_t* name : { u"m_InputCommands", u"m_BeingProcessedCommands" })
                    {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o->type, name);
                        ScriptArray& all = As<ScriptArray>(set(*o, name));
                        Native::ResizeArray(*v.element, all, 0);
                        for (uint32_t n = Pick(3); n-- > 0;)
                            if (ScriptObject* const one = part())
                            {
                                Native::InsertInArray(*v.element, all, all.count, 1);
                                const Native::Members last(m_machine, *v.element->structure, all.data + size_t(all.count - 1) * v.element->element_size);
                                place_at(last.Inside(u"m_Command"), one), last.Get<bool>(u"m_Master") = Pick(2) != 0;
                            }
                    }
                if (is(*o, u"SHGameAI.AICommandFindPath"))
                    As<ScriptObject*>(set(*o, u"m_PathRequest")) = request(u"SHGameAI.AIRequestPath");
                if (is(*o, u"SHGameAI.AICommandFollowPath"))
                    for (ScriptObject* path : m_live[m_program.Find(u"SHGameAI.AIPath")])
                        if (m_to_guest.contains(path))
                            As<ScriptObject*>(set(*o, u"m_Path")) = path, As<uint8_t>(set(*o, u"m_Speed")) = uint8_t(Pick(4));
                if (is(*o, u"SHGameAI.SHAICommandDoSomethingAt"))
                    As<ScriptObject*>(set(*o, u"m_Target")) = agent(), As<float>(set(*o, u"m_MinimalDuration")) = float(Pick(3)) - 1.0f, As<float>(set(*o, u"m_MaximalDuration")) = float(Pick(4)) - 0.5f;
                if (is(*o, u"SHGameAI.SHAICommandPlayerMove"))
                    As<Native::Vector>(set(*o, u"m_Acceleration")) = { float(Pick(200)) - 100.0f, float(Pick(200)) - 100.0f, float(Pick(20)) }, As<float>(set(*o, u"m_MaximalRelativeSpeed")) = float(Pick(100)) * 0.013f;
                if (is(*o, u"SHGameAI.SHAICommandRequest"))
                    As<ScriptObject*>(set(*o, u"m_ServiceRequest")) = request(u"OurGameAI.AIServiceRequest"), As<uint8_t>(set(*o, u"m_TargetType")) = uint8_t(Pick(3)), As<ScriptObject*>(set(*o, u"m_TargetAgent")) = agent();
                if (is(*o, u"SHGameAI.SHAICommandSpeech"))
                    As<int32_t>(set(*o, u"m_Priority")) = int32_t(Pick(4));
                if (is(*o, u"SHGameAI.SHAICommandExamine"))
                    As<int32_t>(set(*o, u"m_SpeechPriority")) = int32_t(Pick(4));
                if (is(*o, u"SHGameAI.SHAICommandWait"))
                    As<float>(set(*o, u"m_WaitTime")) = float(int32_t(Pick(5)) - 1) * 0.5f;
                return o;
            };
            const auto any = [&] { return ways[Pick(uint32_t(ways.size()))].action; };
            {
                ScriptObject& takes = whole ? tactics : actions;
                const char16_t* const name = whole ? u"m_TAICommandContainer" : u"m_InputCommands";
                const ObjectVariable& v = Native::VariableOf(m_machine, *takes.type, name);
                ScriptArray& all = As<ScriptArray>(set(takes, name));
                Native::ResizeArray(*v.element, all, 0);
                for (uint32_t n = Pick(4); n-- > 0;)
                    if (ScriptObject* const one = command(command, any(), 0))
                        Native::InsertInArray(*v.element, all, all.count, 1), place_at(Native::Members(m_machine, *v.element->structure, all.data + size_t(all.count - 1) * v.element->element_size), one);
            }
            std::vector<ScriptObject*> going;
            ScriptObject* command_request = nullptr; // there is only one
            for (ScriptObject* o : m_defaults)
                if (m_to_guest.contains(o) && is(*o, u"OurGameAI.AIRequestCommand"))
                    command_request = o;
            for (ScriptObject* o : m_live[m_program.Find(u"OurGameAI.AIRequestCommand")]) // better one that new ones are not made after
                if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                    command_request = o;
            for (ScriptObject* const action : chosen)
            {
                if (std::ranges::find(going, action) != going.end())
                    continue;
                ScriptObject* const own = command(command, action, 0);
                if (!own)
                    continue;
                going.push_back(action);
                const uint8_t life = uint8_t(Pick(6) ? 2 : 1 + Pick(4));
                As<uint8_t>(set(*action, u"m_Status")) = life, As<ScriptObject*>(set(*action, u"m_BrainWrapper")) = in(brain, u"m_BrainWrapper"), As<float>(set(*action, u"m_EndTime")) = about();
                place_at(inside(*action, u"m_MainCommand"), own);
                if (is(*action, u"SHGameAI.AIActionFindPath"))
                    As<ScriptObject*>(set(*action, u"m_PathRequest")) = request(u"SHGameAI.AIRequestPath");
                if (is(*action, u"SHGameAI.SHAIActionRequest"))
                    As<ScriptObject*>(set(*action, u"m_ServiceRequest")) = request(u"OurGameAI.AIServiceRequest");
                if (is(*action, u"SHGameAI.SHAIActionDoSomethingAt"))
                    As<float>(set(*action, u"m_MinimalTime")) = about(), As<float>(set(*action, u"m_MaximalTime")) = about(), As<bool>(set(*action, u"m_ZAxisIgnored")) = Pick(2) != 0, As<float>(set(*action, u"m_DotThresholdForSuccess")) = float(Pick(20)) * 0.1f - 1.0f;
                if (is(*action, u"SHGameAI.SHAIActionPlayerMove"))
                    As<int32_t>(set(*action, u"m_Timer")) = int32_t(Pick(2));
                if (is(*action, u"SHGameAI.SHAIActionWait"))
                    As<float>(set(*action, u"m_RealFinishWaitingTime")) = about();
                if (is(*action, u"OurGameAICommon.AIActionRequest"))
                {
                    ScriptObject* asks = command_request;
                    if (is(*action, u"SHGameAI.AIActionFollowPath"))
                        for (ScriptObject* o : m_defaults)
                            if (m_to_guest.contains(o) && is(*o, u"SHGameAI.AIRequestFollowPath"))
                                asks = o;
                    As<ScriptObject*>(set(*action, u"m_MainRequest")) = asks, As<uint8_t>(set(*asks, u"m_Status")) = uint8_t(1 + Pick(3)), As<bool>(set(*asks, u"m_Interruptible")) = Pick(2) != 0;
                }
                if (is(*action, u"OurGameAI.AIActionNot"))
                {
                    ScriptObject* other = any();
                    while (is(*other, u"OurGameAI.AIActionNot") || std::ranges::find(going, other) != going.end())
                        other = any();
                    As<ScriptObject*>(set(*action, u"m_SubAction")) = other, As<uint8_t>(set(*other, u"m_Status")) = uint8_t(3 + Pick(2)), As<ScriptObject*>(set(*other, u"m_BrainWrapper")) = in(brain, u"m_BrainWrapper");
                    place_at(inside(*other, u"m_MainCommand"), command(command, other, 1)), As<float>(set(*other, u"m_EndTime")) = about();
                    going.push_back(other);
                }
                if (is(*action, u"OurGameAI.AIActionMulti"))
                    put(*action, u"m_ActionsBeingProcessed", {});
            }
            std::erase_if(going, [&](ScriptObject* one) { return std::ranges::any_of(going, [&](ScriptObject* o) { return is(*o, u"OurGameAI.AIActionNot") && As<ScriptObject*>(set(*o, u"m_SubAction")) == one; }); });
            put(actions, u"m_ActionsBeingProcessed", going);
            for (const char16_t* name : { u"m_DirHands", u"m_DirHead", u"m_DirBody", u"m_AnimHands", u"m_AnimBody", u"m_Speech", u"m_Move", u"m_Velocity", u"m_AnimInjury" })
                if (ScriptObject* const holder = in(resources, name))
                {
                    As<ScriptObject*>(set(*holder, u"m_KeyOwner")) = Pick(3) || going.empty() ? nullptr : Pick(6) ? going[Pick(uint32_t(going.size()))] : any();
                    if (is(*holder, u"OurGameAI.AIResourceRequestHolder"))
                        for (const char16_t* which : { u"m_Act", u"m_Req" })
                            As<ScriptObject*>(set(*holder, which)) = Pick(2) ? command_request : nullptr;
                }
            if (command_request && !m_world.IsClassDefault(*command_request) && Pick(2))
            {
                As<uint8_t>(set(*command_request, u"m_Status")) = uint8_t(1 + Pick(3));
                place_at(inside(*command_request, u"m_Command"), command(command, nullptr, 0));
            }
        }

        // What a person has in their bag
        void FillBag(const auto& set, ScriptObject& body, ScriptObject* first)
        {
            std::vector<ScriptObject*> items;
            for (const char16_t* c : { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Ammo", u"SHGame.SHInventory_Medikit", u"SHGame.SHInventory_Gadget", u"SHGame.SHInventory_Puzzle", u"SHGame.SHInventory_Map" })
                for (ScriptObject* o : m_live[m_program.Find(c)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        items.push_back(m_machine.Use(o));
            ScriptObject* const bag = m_machine.Use(Native::Field<ScriptObject*>(m_machine, body, u"m_InventoryManager"));
            if (!bag || items.empty())
                return;
            const ObjectVariable& v = Native::VariableOf(m_machine, *bag->type, u"m_Slots");
            ScriptArray& slots = As<ScriptArray>(set(*bag, u"m_Slots"));
            Native::ResizeArray(*v.element, slots, int32_t(Pick(5)));
            for (int32_t i = 0; i < slots.count; i++)
            {
                ScriptObject* const item = i == 0 && first && Pick(2) ? first : items[Pick(uint32_t(items.size()))];
                Native::Members(m_machine, *v.element->structure, slots.data + size_t(i) * v.element->element_size).Get<ScriptObject*>(u"m_Item") = item;
                As<bool>(set(*item, u"m_InHolster")) = Pick(2) != 0, As<int32_t>(set(*item, u"m_AttachPointIndex")) = int32_t(Pick(3)) - 1;
                if (Pick(3) == 0)
                    As<ScriptObject*>(set(*bag, u"m_Hidden")) = item;
            }
        }

        // A behaviour of a mind, and what it goes by. `command`: another one each time, or none
        ScriptObject* VaryBehaviour(const auto& set, const auto& put, ScriptObject& mind, ScriptObject& layer, ScriptObject& body, const std::vector<ScriptObject*>& agents, std::vector<std::pair<const char16_t*, ScriptObject*>>& known, const auto& command)
        {
            static constexpr const char16_t* kBehaviours[] = { u"PlayerMove", u"PlayerFreeMove", u"PlayerAim", u"PlayerAimExtended", u"PlayerLookAtInterestingPoints", u"ExecuteSimpleCommand", u"ExecuteCommandFromMemory", u"ScriptDriven",
                u"CreateAndTickBehaviourFromMemory", u"EntitiesAroundMe", u"StopStaticCamera", u"PlayerContest", u"PlayerContest", u"PlayerContestTypeRepeatedPressing", u"PlayerContestAnimateVirtualProgress",
                u"PlayerContestConditionActualIntensity", u"PlayerContestConditionAIState", u"PlayerCustomizable", u"PlayerCustomizable", u"PlayerCustomizable2", u"PlayerCustomizable2", u"PlayerCustomizable2", u"PlayerCustomizable2", u"PlayerCustomizable2", u"PlayerLockOnEnemy",
                u"PlayerScriptedInputFinish", u"PlayerScriptedInputForce", u"PlayerScriptedInputForce", u"PlayerScriptedInputSearchingInRadius", u"PlayerScriptedInputSequence", u"PlayerCombatScreamer2", u"Damage", u"Damage", u"Door", u"ShadeClose",
                u"PlayerContest", u"PlayerContest", u"PlayerContestTypeTurning", u"PlayerContestAnimateSpeedLooped", u"PlayerContestAnimateBlend2Looped", u"PlayerContestAnimateBlend2NonLooped", u"PlayerContestAnimateSpeed",
                u"PlayerContestConditionTimeExpired", u"PlayerContestConditionClause", u"PlayerContestConditionButtonPressed", u"PlayerContestConditionContestOrAnimationStarted", u"PlayerContestConditionContestOrAnimationEnded",
                u"PlayerCustomizable", u"PlayerCustomizableWithInputMapping", u"PlayerCustomizableWithInputMapping", u"HolderCustomInputMapping" };
            const auto is = [&](ScriptObject& o, const char16_t* cls) { return Native::Steps::Is(m_machine, o, cls); };
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto usual = [&](const std::u16string& name) -> ScriptObject* {
                for (ScriptObject* o : m_defaults)
                    if (m_world.IsClassDefault(*o) && o->type->id == m_program.Find(name) && m_to_guest.contains(o))
                        return m_machine.Use(o);
                throw std::runtime_error("no usual object of " + Plain(name));
            };
            const auto live = [&](const std::u16string& cls) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : m_live[m_program.Find(cls)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        all.push_back(m_machine.Use(o));
                return all;
            };
            const auto pick = [&](const std::vector<ScriptObject*>& all) -> ScriptObject* { return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))]; };
            const std::u16string kind = kBehaviours[Pick(uint32_t(std::size(kBehaviours)))], cls = u"SHGameAI.SHAIBehaviour" + kind;
            std::vector<ScriptObject*> all_found = live(cls);
            std::erase_if(all_found, [&](ScriptObject* o) {
                return o->type->id != m_program.Find(cls) || (kind == u"PlayerContest" && (!in(*o, u"m_Contest") || !in(*o, u"m_Animation")));
            });
            ScriptObject* const found = pick(all_found);
            ScriptObject& one = found ? *found : *usual(cls);
            As<ScriptObject*>(set(one, u"m_BrainWrapper")) = &mind;
            ScriptObject &now = *Native::ServiceOf(m_machine, layer, u"State"), &resources = *Native::ServiceOf(m_machine, layer, u"Resources"), &input = *Native::ServiceOf(m_machine, layer, u"Input");
            const auto part = [&] { return float(Pick(2001)) * 0.001f - 1.0f; };
            const auto way = [&]() -> Native::Vector { // as a stick or a direction gives it
                if (const uint32_t how = Pick(8); how < 2)
                    return how == 0 ? Native::Vector{} : Native::Vector{ 0.0f, Pick(2) ? 1.0f : -1.0f, 0.0f };
                Native::Vector v{ part(), part(), Pick(3) ? part() * 0.4f : 0.0f };
                if (Pick(2))
                    v.Normalize(1.0e-8f);
                return v;
            };
            const float time = 100.0f + float(Pick(30));
            As<float>(set(now, u"m_Time")) = time, As<float>(set(now, u"m_DeltaTime")) = float(Pick(8)) * 0.02f;
            for (const char16_t* name : { u"m_InputMoveLocal", u"m_InputMoveGlobal", u"m_InputRotation", u"m_InputRotationLocal", u"m_CameraRotation", u"m_LastMoveGlobal" })
                As<Native::Vector>(set(input, name)) = way();
            As<bool>(set(input, u"m_CameraStatic")) = Pick(3) == 0;
            for (const char16_t* name : { u"m_DirBody", u"m_DirHands", u"m_DirHead" })
                As<Native::Vector>(set(*in(resources, name), u"m_Act")) = way();
            As<Native::Vector>(set(*in(resources, u"m_Position"), u"m_Act")) = { part() * 9000.0f, part() * 9000.0f, part() * 500.0f };
            if (is(resources, u"SHGameAI.SHAIServiceResourcesPlayer"))
                As<bool>(set(*in(resources, u"m_CameraReverting"), u"m_Act")) = Pick(3) == 0;
            {
                const ObjectVariable& v = Native::VariableOf(m_machine, *resources.type, u"m_Speeds");
                ScriptArray& speeds = As<ScriptArray>(set(resources, u"m_Speeds"));
                Native::ResizeArray(*v.element, speeds, 2);
                reinterpret_cast<float*>(speeds.data)[1] = float(Pick(5)) * 0.25f;
            }
            const auto of = [&](const char16_t* name) -> std::byte* { return set(one, name); };
            const auto keeps = [&](const char16_t* tag, ScriptObject* what) {
                static std::deque<std::u16string> s_names;
                if (const ScriptName name = Native::Field<ScriptName>(m_machine, one, tag); what && !(name == ScriptName{}))
                    known.emplace_back(s_names.emplace_back(m_world.Names().Text(name)).c_str(), what);
            };
            const auto given_in = [&](ScriptObject& o, const char16_t* place) {
                const Native::Members p(m_machine, *Native::VariableOf(m_machine, *o.type, place).structure, set(o, place));
                ScriptObject* const c = Pick(4) ? command() : nullptr;
                p.Get<ScriptObject*>(u"m_AICommand") = c, p.Get<uint8_t>(u"m_Status") = uint8_t(c ? 1 + Pick(2) : Pick(5));
                p.Get<bool>(u"m_ReferenceCountingEnabled") = c && As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
            };
            const auto given = [&](const char16_t* place) { given_in(one, place); };
            const auto number = [&](ScriptObject& o, const char16_t* name, float least, float most) { As<float>(set(o, name)) = Pick(4) ? least + (most - least) * float(Pick(1001)) * 0.001f : Pick(2) ? least : most; };
            const auto listed = [&](ScriptObject& o, const char16_t* name) {
                std::vector<ScriptObject*> all;
                const ScriptArray& a = Native::Field<ScriptArray>(m_machine, o, name);
                for (int32_t i = 0; i < a.count; i++)
                    all.push_back(m_machine.Use(Native::Steps::At(a, i)));
                return all;
            };
            const auto vary = [&](ScriptObject& o) {
                As<ScriptObject*>(set(o, u"m_BrainWrapper")) = &mind;
                if (&o != &one)
                    As<uint8_t>(set(o, u"m_Status")) = uint8_t(Pick(4) ? 2 : Pick(5));
            };
            const auto functions = [&](ScriptObject& o, const char16_t* name) {
                for (ScriptObject* f : listed(o, name))
                {
                    vary(*f);
                    if (is(*f, u"SHGameAI.AIUtilFunctionAccumulate"))
                        number(*f, u"m_AccumulatedSum", -2.0f, 14.0f), number(*f, u"m_AccumulatedSumInit", -1.0f, 1.0f), number(*f, u"m_AccumulatedSumMinimum", -1.0f, 0.0f);
                }
            };
            const auto flags = [&](ScriptObject& o, std::initializer_list<const char16_t*> names, uint32_t rarely = 2) {
                for (const char16_t* name : names)
                    As<bool>(set(o, name)) = Pick(rarely) == 0;
            };
            const auto bytes = [&](ScriptObject& o, const char16_t* name, uint32_t most) {
                ScriptArray& all = As<ScriptArray>(set(o, name));
                Native::ResizeArray(*Native::VariableOf(m_machine, *o.type, name).element, all, int32_t(Pick(most)));
                for (int32_t i = 0; i < all.count; i++)
                    all.data[i] = std::byte(Pick(27));
            };
            const auto things_of = [&](std::initializer_list<const char16_t*> classes) {
                std::vector<ScriptObject*> all;
                for (const char16_t* c : classes)
                    for (ScriptObject* o : live(c))
                        all.push_back(o);
                return all;
            };
            const auto rule = [&](const char16_t* cls_of) {
                ScriptObject* const o = usual(cls_of);
                As<uint8_t>(set(*o, u"Result")) = uint8_t(Pick(2) ? 3 : Pick(5));
                return o;
            };
            const auto hurts = [&](bool ignored) { // others hurt this one
                std::vector<ScriptObject*> asked;
                constexpr const char16_t* kDamages[] = { u"SHGame.SHDamageType_NoAnimReaction", u"Engine.DamageType", u"Engine.DmgType_Crushed" };
                std::vector<ScriptObject*> requests = live(u"SHGameAI.SHAIServiceRequestDamage"), infos = live(u"SHGameAI.SHAIDamageInfo");
                requests.push_back(usual(u"SHGameAI.SHAIServiceRequestDamage")), infos.push_back(usual(u"SHGameAI.SHAIDamageInfo"));
                for (size_t i = 0; i < std::min({ requests.size(), infos.size(), size_t(Pick(4)) }); i++)
                {
                    As<ScriptObject*>(set(*requests[i], u"m_DamageInfo")) = infos[i];
                    const Native::Members how(m_machine, *Native::VariableOf(m_machine, *infos[i]->type, u"m_PawnDamageInfo").structure, set(*infos[i], u"m_PawnDamageInfo"));
                    how.Get<int32_t>(u"m_Damage") = int32_t(Pick(6) ? Pick(40) : Pick(400)) - 2, how.Get<uint8_t>(u"m_OriginalAttackType") = uint8_t(Pick(4));
                    how.Get<float>(u"m_PowerAttackCharge") = float(Pick(5)) * 0.25f, how.Get<bool>(u"m_DoNotApplyDifficultyModifiers") = Pick(3) == 0;
                    how.Get<ScriptObject*>(u"m_Instigator") = Pick(3) ? &body : nullptr;
                    how.Get<ScriptObject*>(u"m_DamageType") = Pick(4) ? Native::Persons::ClassObject(m_machine, m_program.Find(kDamages[Pick(3)])) : nullptr;
                    asked.push_back(requests[i]);
                }
                if (ignored)
                    put(one, u"m_IgnoredDamageTypes", Pick(3) ? std::vector<ScriptObject*>{ Native::Persons::ClassObject(m_machine, m_program.Find(kDamages[Pick(3)])) } : std::vector<ScriptObject*>{});
                if (Pick(3))
                    asked.insert(asked.begin() + Pick(uint32_t(asked.size() + 1)), usual(u"SHGame.SHAIServiceRequestInput"));
                put(input, u"m_OtherRequests", asked);
                As<float>(set(now, u"m_HealthMax")) = 100.0f + float(Pick(3)) * 60.0f, As<float>(set(now, u"m_HealthPercentage")) = float(Pick(101));
            };
            const auto pressed = [&](const std::vector<ScriptName>& names) { // what waits in the input's lists
                ScriptObject *const plain = usual(u"SHGame.SHAIServiceRequestInput"), *const interact = usual(u"SHGame.SHAIServiceRequestInputInteract"), *const place = usual(u"SHGameAI.AIAgentInteract");
                std::vector<ScriptObject*> all = things_of({ u"SHGame.SHAIServiceRequestInput", u"SHGame.SHAIServiceRequestInputInteract" });
                all.push_back(plain), all.push_back(interact);
                std::vector<ScriptObject*> asked;
                for (ScriptObject* o : all)
                {
                    if (asked.size() > 6 || Pick(5) == 0)
                        continue;
                    if (!names.empty() && Pick(6))
                        As<ScriptName>(set(*o, u"m_ID")) = names[Pick(uint32_t(names.size()))];
                    if (is(*o, u"SHGame.SHAIServiceRequestInputInteract"))
                        As<ScriptObject*>(set(*o, u"m_InteractionAgent")) = Pick(12) ? place : nullptr;
                    asked.push_back(o);
                }
                As<uint8_t>(set(*place, u"m_InteractionId")) = uint8_t(Pick(27)), As<ScriptObject*>(set(*place, u"m_WrappedObject")) = &body;
                if (Pick(2))
                    As<std::u16string>(set(*plain, u"m_Detail")) = u"Axe";
                return asked;
            };
            const auto buttons = [&] { // what all of those behaviours have that react to buttons
                flags(one, { u"m_InteractionsRequired", u"m_ForcedInteractionsExcludeRequired" }), bytes(one, u"m_ForcedInteractionArray", 6);
                ScriptObject *const free = usual(u"SHGameAI.PlayerComplexReactionFreeMove"), *const leaves = usual(u"SHGameAI.PlayerComplexReactionLeaveTrajectory");
                std::vector<ScriptObject*> simple, things;
                std::vector<ScriptName> names;
                for (const char16_t* c : { u"DirectControlAction", u"DirectControlAction", u"DirectControlAttack", u"DirectControlAttack", u"Attack", u"AttackReleased" })
                    if (const std::u16string name = u"SHGameAI.PlayerAction" + std::u16string(c); Pick(2))
                    {
                        ScriptObject* const o = Pick(2) || live(name).empty() ? usual(name) : pick(live(name));
                        if (!Native::Minds::IsJust(m_machine, *o, name.c_str()))
                            continue;
                        names.push_back(m_machine.NameFrom(std::array{ u"Combat", u"Locked", u"ShadeClose" }[Pick(3)]));
                        As<ScriptName>(set(*o, u"m_RequestID")) = names.back(), simple.push_back(o);
                        if (std::u16string_view(c).starts_with(u"Direct"))
                            given_in(*o, u"m_Command"), flags(*o, { u"m_OneAtTime" });
                        if (std::u16string_view(c) == u"DirectControlAction")
                            As<uint8_t>(set(*o, u"m_ActionType")) = uint8_t(Pick(5)), As<ScriptName>(set(*o, u"m_ActionIdentifier")) = m_machine.NameFrom(u"RightHand");
                        if (std::u16string_view(c) == u"DirectControlAttack")
                            As<uint8_t>(set(*o, u"m_AttackType")) = uint8_t(Pick(7)), As<ScriptName>(set(*o, u"m_AttackIdentifier")) = m_machine.NameFrom(u"RightHand");
                    }
                if (is(resources, u"SHGameAI.SHAIServiceResourcesPlayer"))
                    for (const char16_t* name : { u"m_AttackControl", u"m_DefaultAttackDirection" })
                        As<uint8_t>(set(resources, name)) = uint8_t(Pick(6));
                put(one, u"m_AllowedSimpleActions", simple);
                As<bool>(set(now, u"m_WeaponReady")) = Pick(3) != 0;
                for (const char16_t* c : { u"PushStop", u"ActionPointUse", u"HidespotLeave" })
                    if (Pick(2))
                        things.push_back(usual(u"SHGameAI.PlayerInteraction" + std::u16string(c)));
                if (!things.empty())
                    things.push_back(things[0]);
                if (ScriptObject* const asks = usual(u"SHGameAI.SHAIGlobalRequest"); Pick(2))
                    known.emplace_back(u"AI_MemTag_TakeMeOutOfHidespot", asks), As<uint8_t>(set(*asks, u"m_Status")) = uint8_t(Pick(4));
                put(one, u"m_AllowedInteractions", things);
                std::vector<ScriptObject*> reactions;
                if (Pick(2))
                {
                    reactions.push_back(free);
                    As<float>(set(*free, u"m_DelayToMaximalSpeed")) = float(Pick(3)) * 0.5f, As<float>(set(*free, u"m_MaximalSpeedCoefficient")) = float(Pick(5)) * 0.25f, As<float>(set(*free, u"m_ZAngleOffset")) = part() * 60.0f;
                    As<float>(set(*free, u"m_MaximalInputSpeedUsedSinceThisTime")) = time - float(Pick(4)) * 0.4f;
                    for (const char16_t* target : { u"m_TargetAim", u"m_TargetTurn" })
                        As<ScriptObject*>(set(*free, target)) = usual(u"SHGameAI.AIAgentPseudoActor");
                }
                if (Pick(2))
                {
                    reactions.push_back(leaves);
                    const bool old = Pick(2) != 0;
                    ScriptObject *const point = usual(old ? u"SHGame.ActionPointMoveOnTrajectory" : u"SHGame.ActionPoint2_Trajectory"), *const agent = usual(u"SHGameAI.AIAgentActor");
                    const std::vector<ScriptObject*> ways = live(u"Engine.NavigationPoint");
                    std::vector<ScriptObject*> path;
                    for (uint32_t i = 0; i < 2 + Pick(3) && !ways.empty(); i++)
                        path.push_back(pick(ways));
                    put(*point, old ? u"m_AssociatedPathPoints" : u"m_Path", path);
                    As<ScriptObject*>(set(*agent, u"m_WrappedObject")) = point, As<ScriptObject*>(set(now, u"m_ActionPoint")) = agent;
                    if (!path.empty() && Pick(5))
                    {
                        const Native::Vector& at = Native::Field<Native::Vector>(m_machine, *(Pick(2) ? path.front() : path.back()), u"Location");
                        As<Native::Vector>(set(*in(resources, u"m_PosBody"), u"m_Act")) = { at.x + part() * 28.0f, at.y + part() * 28.0f, at.z };
                    }
                    const Native::Members place(m_machine, *Native::VariableOf(m_machine, *leaves->type, u"m_FinishingCommand").structure, set(*leaves, u"m_FinishingCommand"));
                    if (Pick(4) == 0)
                        if (ScriptObject* const c = command())
                            place.Get<ScriptObject*>(u"m_AICommand") = c, place.Get<uint8_t>(u"m_Status") = uint8_t(1 + Pick(2)), place.Get<bool>(u"m_ReferenceCountingEnabled") = As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
                }
                put(one, u"m_AllowedComplexReaction", reactions);
                put(input, u"m_InputRequests", pressed(names));
                for (ScriptObject* thing : things) // often the same number
                    As<uint8_t>(set(*thing, u"m_InteractionId")) = Pick(2) ? As<uint8_t>(set(*usual(u"SHGameAI.AIAgentInteract"), u"m_InteractionId")) : uint8_t(Pick(27));
            };
            if (kind == u"PlayerMove" || kind == u"PlayerFreeMove")
            {
                As<float>(of(u"m_DelayToMaximalSpeed")) = float(Pick(3)) * 0.5f, As<float>(of(u"m_MaximalSpeedCoefficient")) = float(Pick(5)) * 0.25f;
                As<float>(of(u"m_MaximalInputSpeedUsedSinceThisTime")) = time - float(Pick(4)) * 0.4f;
            }
            if (kind == u"PlayerFreeMove")
                As<float>(of(u"m_ZAngleOffset")) = part() * 60.0f;
            if (kind == u"PlayerFreeMove" || kind == u"PlayerAim" || kind == u"PlayerAimExtended")
                for (const char16_t* target : { u"m_TargetAim", u"m_TargetTurn" })
                    if (std::u16string_view(target) == u"m_TargetAim" || kind == u"PlayerFreeMove")
                        if (!in(one, target))
                            As<ScriptObject*>(of(target)) = usual(u"SHGameAI.AIAgentPseudoActor");
            if (kind == u"PlayerAim")
            {
                As<uint8_t>(of(u"m_AimType")) = uint8_t(Pick(6)), As<uint8_t>(of(u"m_ApplyTo")) = uint8_t(Pick(4)), As<float>(of(u"m_ZAngleOffsetAim")) = Pick(3) ? part() * 90.0f : 0.0f;
                As<bool>(of(u"m_HoldLastDirectionRequested")) = Pick(2) != 0, As<float>(of(u"m_DeadZone")) = float(Pick(4)) * 0.3f;
            }
            else if (kind == u"PlayerAimExtended")
            {
                As<Native::Vector>(of(u"m_ReferenceDirection")) = way(), As<Native::Vector>(of(u"m_LastInputDirection")) = way();
                As<uint8_t>(of(u"m_InputType")) = uint8_t(Pick(2)), As<uint8_t>(of(u"m_ReferenceType")) = uint8_t(Pick(3)), As<uint8_t>(of(u"m_ApplyTo")) = uint8_t(Pick(4));
                As<float>(of(u"m_DeadZone")) = float(Pick(3)) * 0.3f, As<float>(of(u"m_InputCloseValue")) = float(Pick(3)) * 0.5f;
                for (const char16_t* flag : { u"m_ResetZ", u"m_ResetReferenceOnInputIdle", u"m_ResetReferenceOnInputCloseToInitialPosition" })
                    As<bool>(of(flag)) = Pick(2) != 0;
                As<float>(of(u"m_InputCloseToInitialPositionMinimalTime")) = As<float>(of(u"m_InputCloseToInitialPositionTimer")) = float(Pick(3)) * 0.05f;
            }
            else if (kind == u"PlayerLookAtInterestingPoints" && Pick(6))
            {
                ScriptObject* const all = usual(u"SHGameAI.UtilArrayOfAgents");
                std::vector<ScriptObject*> points;
                if (Pick(8))
                {
                    ScriptObject* const agent = usual(u"SHGameAI.AIAgentActor");
                    std::vector<ScriptObject*> things;
                    for (const char16_t* c : { u"SHGame.InterestingPoint", u"SHGame.SHPickup", u"SHGame.SHPickupFactory_Puzzle", u"SHGame.EntityBase" })
                        if (ScriptObject* const thing = pick(live(c)))
                            things.push_back(thing);
                    ScriptObject* const thing = pick(things);
                    As<ScriptObject*>(set(*agent, u"m_WrappedObject")) = thing;
                    if (thing && is(*thing, u"SHGame.InterestingPoint"))
                        As<bool>(set(*thing, u"m_LookAt")) = Pick(2) != 0, As<bool>(set(*thing, u"m_AimAt")) = Pick(2) != 0;
                    points.push_back(agent);
                }
                put(*all, u"m_Array", points);
                known.emplace_back(u"AI_InterestingEntities", all);
            }
            else if (kind == u"ExecuteSimpleCommand")
                given(u"m_Command"), As<uint8_t>(of(u"m_ActionType")) = uint8_t(Pick(5));
            else if (kind == u"ExecuteCommandFromMemory" || kind == u"ScriptDriven")
            {
                const char16_t* const tag = kind == u"ScriptDriven" ? u"m_MemoryDataIndex" : u"m_MemoryTag";
                if (Native::Field<ScriptName>(m_machine, one, tag) == ScriptName{})
                    As<ScriptName>(of(tag)) = m_machine.NameFrom(u"AI_InterestingEntities"), known.emplace_back(u"AI_InterestingEntities", Pick(5) ? command() : nullptr);
                else
                    keeps(tag, Pick(5) ? command() : nullptr);
                if (!known.empty() && !known.back().second)
                    known.pop_back();
                if (kind == u"ScriptDriven")
                {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *one.type, u"m_ScriptCommands");
                    ScriptArray& all = As<ScriptArray>(of(u"m_ScriptCommands"));
                    Native::ResizeArray(*v.element, all, 0), Native::ResizeArray(*v.element, all, int32_t(Pick(4)));
                    for (int32_t i = 0; i < all.count; i++)
                        if (ScriptObject* const c = command())
                        {
                            const Native::Members p(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size);
                            p.Get<ScriptObject*>(u"m_AICommand") = c, p.Get<uint8_t>(u"m_Status") = uint8_t(1 + Pick(2)), p.Get<bool>(u"m_ReferenceCountingEnabled") = As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
                        }
                }
                else
                    given(u"m_Command");
            }
            else if (kind == u"CreateAndTickBehaviourFromMemory")
            {
                std::vector<ScriptObject*> some = live(u"OurGameAI.AIBehaviourEmpty");
                ScriptObject *const kept = pick(some), *const old = pick(some);
                for (ScriptObject* o : { kept, old })
                    if (o)
                        As<uint8_t>(set(*o, u"m_Status")) = uint8_t(Pick(5));
                if (Native::Field<ScriptName>(m_machine, one, u"m_MemoryTag") == ScriptName{})
                    As<ScriptName>(of(u"m_MemoryTag")) = m_machine.NameFrom(u"AI_InterestingEntities"), known.emplace_back(u"AI_InterestingEntities", kept);
                else
                    keeps(u"m_MemoryTag", kept);
                if (known.empty() || !known.back().second || Pick(6) == 0)
                    known.clear();
                As<ScriptObject*>(of(u"m_SubBehaviour")) = Pick(3) ? old : nullptr, As<bool>(of(u"m_WhenMemoryChangesChangeBehaviour")) = Pick(3) != 0;
            }
            else if (kind == u"EntitiesAroundMe")
            {
                ScriptObject* const asks = usual(u"SHGameAI.SHAIServiceRequestInformation");
                As<ScriptObject*>(of(u"m_EntitiesRequest")) = asks, As<uint8_t>(set(*asks, u"m_Status")) = uint8_t(Pick(3));
            }
            else if (kind.starts_with(u"PlayerContest"))
            {
                const auto film_of = [&](ScriptObject& film) {
                    vary(film), functions(film, u"m_IntensityToProgressConversion");
                    const uint32_t result = Pick(9);
                    for (uint32_t i = 0; i < 3; i++)
                        As<bool>(set(film, std::array{ u"m_Winner", u"m_Looser", u"m_Canceled" }[i])) = result == i;
                    flags(film, { u"m_InInitialPosition", u"m_FailFromMiddlePossible", u"m_CancelFromMiddlePossible" });
                    const auto just = [&](const char16_t* c) { return Native::Minds::IsJust(m_machine, film, (u"SHGameAI.SHAIBehaviourPlayerContestAnimate" + std::u16string(c)).c_str()); };
                    if (just(u"VirtualProgress"))
                        As<bool>(set(film, u"m_SendProgressCommandRequired")) = Pick(5) != 0;
                    else
                        for (const char16_t* name : just(u"SpeedLooped") ? std::vector{ u"m_AnimationName" } : just(u"Speed") ? std::vector{ u"m_AnimationName", u"m_IdleAnimationNameProgress0", u"m_IdleAnimationNameProgress1" } : std::vector{ u"m_AnimationName0", u"m_AnimationName1" })
                            if (Pick(4))
                                As<ScriptName>(set(film, name)) = m_machine.NameFrom(Pick(2) ? u"Combat" : u"RightHand");
                    if (just(u"Speed") || just(u"Blend2NonLooped"))
                        given_in(film, u"m_ControlCommand");
                    if (just(u"Blend2NonLooped"))
                    {
                        const uint32_t which = Pick(4);
                        As<ScriptName>(set(film, u"m_ContestStartNotification")) = which & 1 ? m_machine.NameFrom(u"Locked") : ScriptName{};
                        As<ScriptName>(set(film, u"m_ContestEndNotification")) = which & 2 ? m_machine.NameFrom(u"AttackThrow") : ScriptName{};
                        if (Pick(3))
                            known.emplace_back(u"Locked", usual(u"SHGameAI.AIAgentPseudoActor"));
                        if (Pick(3) == 0)
                            known.emplace_back(u"AttackThrow", usual(u"SHGameAI.AIAgentPseudoActor"));
                    }
                    As<ScriptObject*>(set(film, u"m_Instigator")) = Pick(3) ? pick(agents) : nullptr;
                    put(film, u"m_OtherActors", Pick(2) && !agents.empty() ? std::vector<ScriptObject*>{ pick(agents), pick(agents) } : std::vector<ScriptObject*>{});
                };
                const auto contest_of = [&](ScriptObject& contest) {
                    vary(contest);
                    number(contest, u"m_IntensityMinimal", -1.0f, 0.2f), number(contest, u"m_IntensityMaximal", 0.5f, 1.5f), number(contest, u"m_IntensityInitial", 0.0f, 1.0f);
                    for (const char16_t* name : { u"m_IntensityActual", u"m_IntensityIdeal" })
                        number(contest, name, -0.5f, 1.5f);
                    if (is(contest, u"SHGameAI.SHAIBehaviourPlayerContestTypeTurning"))
                    {
                        std::vector<ScriptObject*> sticks = live(u"OurGameInput.InputRule_Axis");
                        std::erase_if(sticks, [&](ScriptObject* o) { return o->type->id != m_program.Find(u"OurGameInput.InputRule_Axis"); });
                        const auto stick = [&](const char16_t* name, ScriptObject* o) {
                            if (o)
                                As<float>(set(*o, u"Value")) = Pick(6) ? part() : float(Pick(3)) - 1.0f;
                            As<ScriptObject*>(set(contest, name)) = o;
                        };
                        stick(u"m_RuleHorizontal", Pick(8) ? usual(u"OurGameInput.InputRule_Axis") : nullptr), stick(u"m_RuleVertical", pick(sticks));
                        flags(contest, { u"m_FlipSides" }), number(contest, u"m_MinimalDistanceFromCentreToRead", 0.0f, 0.6f);
                        number(contest, u"m_TurnsPerSecondToGainMaximalSpeed", 0.0f, 3.0f), number(contest, u"m_MaximalIntensityDeltaPerSecond", 0.1f, 6.0f);
                        Native::Vector last = way();
                        last.z = 0.0f;
                        As<Native::Vector>(set(contest, u"m_LastDirection")) = last;
                    }
                    else if (ScriptObject* const rule = in(contest, u"m_SequenceRule"))
                        As<uint8_t>(set(*rule, u"Result")) = uint8_t(Pick(2) ? 3 : Pick(5));
                };
                const auto decision_of = [&](const auto& again, ScriptObject& decision, ScriptObject* of_contest, ScriptObject* of_film) -> void {
                    vary(decision);
                    if (of_contest)
                        As<ScriptObject*>(set(decision, u"m_Contest")) = of_contest;
                    if (of_film)
                        As<ScriptObject*>(set(decision, u"m_Animation")) = of_film;
                    const auto just = [&](const char16_t* c) { return Native::Minds::IsJust(m_machine, decision, (u"SHGameAI.SHAIBehaviourPlayerContestCondition" + std::u16string(c)).c_str()); };
                    As<bool>(set(decision, u"m_Negated")) = Pick(4) == 0;
                    if (is(decision, u"SHGameAI.SHAIBehaviourPlayerContestConditionActualIntensity"))
                    {
                        functions(decision, u"m_IntensityConversion");
                        As<uint8_t>(set(decision, u"m_Operation")) = uint8_t(Pick(5)), number(decision, u"m_DesiredValue", 0.0f, 3.0f), number(decision, u"m_ActualValue", 0.0f, 3.0f);
                    }
                    else if (just(u"TimeExpired"))
                        As<float>(set(decision, u"m_Started")) = time - float(Pick(5)), As<float>(set(decision, u"m_ExpirationTime")) = float(Pick(5));
                    else if (just(u"ButtonPressed"))
                        As<ScriptObject*>(set(decision, u"m_SequenceRule")) = rule(u"OurGameInput.InputRule_SimpleInput"), flags(decision, { u"m_Fulfilled" });
                    else if (just(u"Clause"))
                    {
                        std::vector<ScriptObject*> parts;
                        for (const char16_t* c : { u"ActualIntensity", u"TimeExpired", u"ButtonPressed", u"ContestOrAnimationStarted", u"ContestOrAnimationEnded" })
                            if (ScriptObject* const o = usual(u"SHGameAI.SHAIBehaviourPlayerContestCondition" + std::u16string(c)); Pick(3) == 0)
                                parts.push_back(o), again(again, *o, in(decision, u"m_Contest"), in(decision, u"m_Animation"));
                        put(decision, u"m_Conditions", parts), As<uint8_t>(set(decision, u"m_Operation")) = uint8_t(Pick(3));
                    }
                    else if (just(u"AIState"))
                        if (ScriptObject* const state = in(decision, u"m_State"))
                            As<ScriptObject*>(set(*state, u"m_BrainWrapper")) = &mind;
                };
                const auto joined = [&](ScriptObject& o) { // one that hangs together with its contest and its film
                    if (!in(o, u"m_Contest"))
                        As<ScriptObject*>(set(o, u"m_Contest")) = usual(u"SHGameAI.SHAIBehaviourPlayerContestTypeRepeatedPressing");
                    contest_of(*m_machine.Use(As<ScriptObject*>(set(o, u"m_Contest"))));
                };
                if (kind == u"PlayerContest")
                {
                    if (!found)
                        throw std::runtime_error("no contest in this mind");
                    if (Pick(2))
                        As<ScriptObject*>(of(u"m_Contest")) = usual(u"SHGameAI.SHAIBehaviourPlayerContestTypeTurning");
                    if (Pick(2))
                        As<ScriptObject*>(of(u"m_Animation")) = usual(u"SHGameAI.SHAIBehaviourPlayerContestAnimate" + std::u16string(std::array{ u"SpeedLooped", u"Blend2Looped", u"Blend2NonLooped", u"Speed" }[Pick(4)]));
                    ScriptObject &contest = *in(one, u"m_Contest"), &film = *in(one, u"m_Animation");
                    contest_of(contest), film_of(film);
                    As<ScriptObject*>(set(contest, u"m_Animation")) = &film, As<ScriptObject*>(set(film, u"m_Contest")) = &contest;
                    constexpr std::array kLists = { u"m_ContestWinningCondition", u"m_ContestLoosingCondition", u"m_ContestCancelCondition" };
                    const char16_t* const own_list = kLists[Pick(3)];
                    for (const char16_t* list : kLists)
                    {
                        if (Pick(4) == 0 && list == own_list)
                            put(one, list, { usual(u"SHGameAI.SHAIBehaviourPlayerContestCondition" + std::u16string(std::array{ u"Clause", u"TimeExpired", u"ButtonPressed", u"ContestOrAnimationStarted", u"ContestOrAnimationEnded" }[Pick(5)])) });
                        for (ScriptObject* decision : listed(one, list))
                            decision_of(decision_of, *decision, &contest, &film);
                    }
                    As<bool>(of(u"m_ContestTimeStarted")) = Pick(4) != 0, As<bool>(of(u"m_ContestTimeEnded")) = Pick(5) == 0, As<bool>(of(u"m_InteractionsRequired")) = Pick(2) != 0;
                    As<ScriptObject*>(of(u"m_Instigator")) = Pick(3) ? pick(agents) : nullptr;
                    ScriptObject* const hint = rule(u"OurGameInput.InputRule_SimpleInput");
                    put(one, u"m_OnlyHintRules", Pick(2) ? std::vector<ScriptObject*>{ hint, nullptr } : std::vector<ScriptObject*>{});
                }
                else if (kind.starts_with(u"PlayerContestType"))
                {
                    contest_of(one);
                    if (!in(one, u"m_Animation"))
                        As<ScriptObject*>(of(u"m_Animation")) = usual(u"SHGameAI.SHAIBehaviourPlayerContestAnimateVirtualProgress");
                    film_of(*m_machine.Use(As<ScriptObject*>(of(u"m_Animation"))));
                }
                else if (kind.starts_with(u"PlayerContestAnimate"))
                    joined(one), film_of(one), given(u"m_ActualCommand");
                else
                {
                    if (!in(one, u"m_Animation"))
                        As<ScriptObject*>(of(u"m_Animation")) = usual(u"SHGameAI.SHAIBehaviourPlayerContestAnimateVirtualProgress");
                    joined(one), decision_of(decision_of, one, nullptr, nullptr);
                }
            }
            else if (kind == u"StopStaticCamera")
                As<bool>(of(u"m_WithInputOnly")) = Pick(2) != 0;
            else if (kind == u"PlayerCustomizable" || kind == u"PlayerCustomizableWithInputMapping")
                buttons();
            else if (kind == u"HolderCustomInputMapping")
            {
                put(one, u"m_SubBehaviours", {}), put(one, u"m_SubBehavioursForTicking", {});
                As<uint8_t>(of(u"m_Operation")) = uint8_t(2 + Pick(4)), flags(one, { u"m_RequiredPS3TiltLeftRight", u"m_RequiredPS3TiltForwardBackward" });
                for (const char16_t* name : { u"m_ACMoveForward", u"m_ACCameraRight" })
                {
                    const Native::Members key(m_machine, *Native::VariableOf(m_machine, *one.type, name).structure, of(name));
                    key.Get<ScriptName>(u"Name") = m_machine.NameFrom(u"Combat"), key.Get<bool>(u"Alt") = Pick(2) != 0;
                    if (Pick(2))
                        key.Get<std::u16string>(u"Command") = u"cmd_Something";
                }
            }
            else if (kind == u"PlayerCustomizable2")
            {
                flags(one, { u"m_InteractionSettingRequired", u"m_InteractionsExcludeRequired", u"m_ForcedInteractionsExcludeRequired" });
                bytes(one, u"m_InteractionArray", 6), bytes(one, u"m_ForcedInteractionArray", 6);
                std::vector<ScriptObject*> actions;
                for (const char16_t* c : { u"Attack", u"AttackCustom", u"Equip", u"Interact", u"InteractPickUp", u"Simple" })
                {
                    const std::u16string name = u"SHGameAI.SHAIPlayerActionCommand" + std::u16string(c);
                    std::vector<ScriptObject*> all = live(name);
                    std::erase_if(all, [&](ScriptObject* o) { return o->type->id != m_program.Find(name); });
                    actions.push_back(all.empty() ? usual(name) : pick(all));
                }
                for (const char16_t* c : { u"SHGameAI.SHAIPlayerActionEquipItem", u"SHGameAI.SHAIPlayerActionLooseItem", u"SHGameAI.SHAIPlayerActionSwapItems" })
                {
                    ScriptObject* const o = usual(c);
                    std::vector<ScriptObject*> types;
                    for (ScriptObject* asks : live(u"SHGameAI.SHAIPlayerInputEquip"))
                        if (ScriptObject* const type = in(*asks, u"m_ItemType"))
                            types.push_back(type);
                    As<ScriptObject*>(set(*o, u"m_ItemType")) = Pick(5) || types.empty() ? pick(types) : pick(live(u"SHGameAI.AIActorType"));
                    if (!in(*o, u"m_ItemType"))
                        As<ScriptObject*>(set(*o, u"m_ItemType")) = pick(live(u"SHGameAI.AIActorType"));
                    As<uint8_t>(set(*o, u"m_ItemPlacement")) = uint8_t(Pick(5)), As<int32_t>(set(*o, u"m_NewAttachmentIndex")) = int32_t(Pick(3));
                    if (std::u16string_view(c) != u"SHGameAI.SHAIPlayerActionEquipItem")
                        flags(*o, { u"m_HideItem" });
                    actions.push_back(o);
                }
                FillBag(set, body, nullptr);
                std::vector<ScriptObject*> blows = live(u"SHGameAI.SHAICommandAttack");
                blows.push_back(usual(u"SHGameAI.SHAICommandAttack"));
                for (ScriptObject* o : actions)
                    if (is(*o, u"SHGameAI.SHAIPlayerActionCommandAttack") || is(*o, u"SHGameAI.SHAIPlayerActionCommandAttackCustom"))
                    {
                        ScriptObject* const blow = pick(blows);
                        As<uint8_t>(set(*blow, u"m_Type")) = uint8_t(Pick(7)), As<ScriptObject*>(set(*o, u"m_Command")) = Pick(8) ? blow : nullptr;
                        if (is(*o, u"SHGameAI.SHAIPlayerActionCommandAttackCustom"))
                            As<uint8_t>(set(*o, u"m_AttackControl")) = uint8_t(Pick(6)), As<uint8_t>(set(*o, u"m_DefaultAttackDirection")) = uint8_t(Pick(5));
                    }
                    else if (is(*o, u"SHGameAI.SHAIPlayerActionCommandSimple"))
                        As<ScriptObject*>(set(*o, u"m_Command")) = Pick(4) ? pick(live(u"SHGameAI.SHAICommandSpecialAnim")) : nullptr;
                if (is(resources, u"SHGameAI.SHAIServiceResourcesPlayer"))
                    for (const char16_t* name : { u"m_AttackControl", u"m_DefaultAttackDirection", u"m_AttackControlFire", u"m_DefaultAttackDirectionFire" })
                        As<uint8_t>(set(resources, name)) = uint8_t(Pick(6));
                // Its own tables, or one that is made of the usual objects
                std::vector<ScriptObject*> lines;
                std::vector<ScriptName> names;
                const ObjectVariable& v = Native::VariableOf(m_machine, *one.type, u"m_Setting");
                if (!found || Pick(3))
                {
                    ScriptObject *const custom = usual(u"SHGameAI.SHAIPlayerInputAndActionCustom"), *const simple = usual(u"SHGameAI.SHAIPlayerInputAndActionSimple"), *const interact = usual(u"SHGameAI.SHAIPlayerInputAndActionInteract");
                    lines = { custom, simple, interact };
                    ScriptObject* const id = Pick(3) ? usual(u"SHGameAI.SHAIPlayerInputID") : pick(live(u"SHGameAI.SHAIPlayerInputID"));
                    if (id && m_world.IsClassDefault(*id))
                        As<ScriptName>(set(*id, u"m_InputID")) = m_machine.NameFrom(u"ShadeCloseToMe");
                    As<ScriptObject*>(set(*custom, u"m_InputID")) = id, As<ScriptObject*>(set(*custom, u"m_Action")) = pick(actions);
                    if (!id)
                        lines.erase(lines.begin());
                    else
                        names.push_back(Native::Field<ScriptName>(m_machine, *id, u"m_InputID"));
                    As<ScriptName>(set(*simple, u"m_InputID")) = m_machine.NameFrom(u"AI_InterestingEntities"), names.push_back(m_machine.NameFrom(u"AI_InterestingEntities"));
                    As<ScriptObject*>(set(*simple, u"m_Command")) = Pick(4) ? pick(live(u"SHGameAI.SHAICommandSpecialAnim")) : nullptr;
                    As<ScriptName>(set(*interact, u"m_InputID")) = names[0];
                    bytes(*interact, u"m_InteractionIds", 20), flags(*interact, { u"m_InteractionsExcludeRequired" });
                    if (id && Pick(3))
                        lines = { custom }, names.resize(1);
                    ScriptArray& all = As<ScriptArray>(of(u"m_Setting"));
                    Native::ResizeArray(*v.element, all, 0), Native::ResizeArray(*v.element, all, 1);
                    const Native::Members table(m_machine, *v.element->structure, all.data);
                    ScriptArray& mapping = table.Get<ScriptArray>(u"m_Mapping");
                    Native::ResizeArray(table.ElementOf(u"m_Mapping"), mapping, int32_t(lines.size()));
                    std::ranges::copy(lines, reinterpret_cast<ScriptObject**>(mapping.data));
                }
                else
                {
                    const ScriptArray& all = Native::Field<ScriptArray>(m_machine, one, u"m_Setting");
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members table(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size);
                        if (ScriptObject* const state = m_machine.Use(table.Get<ScriptObject*>(u"m_State")))
                            As<ScriptObject*>(set(*state, u"m_BrainWrapper")) = &mind;
                        const ScriptArray& mapping = table.Get<ScriptArray>(u"m_Mapping");
                        for (int32_t k = 0; k < mapping.count; k++)
                            if (ScriptObject* const line = m_machine.Use(Native::Steps::At(mapping, k)))
                            {
                                lines.push_back(line);
                                if (is(*line, u"SHGameAI.SHAIPlayerInputAndActionCustom"))
                                {
                                    if (ScriptObject* const id = in(*line, u"m_InputID"))
                                        names.push_back(Native::Field<ScriptName>(m_machine, *id, u"m_InputID"));
                                }
                                else
                                    names.push_back(Native::Field<ScriptName>(m_machine, *line, u"m_InputID"));
                            }
                    }
                }
                for (ScriptObject* line : lines)
                {
                    As<uint8_t>(set(*line, u"m_OperationBeforeExecution")) = uint8_t(Pick(6)), As<uint8_t>(set(*line, u"m_OperationAfterFinish")) = uint8_t(Pick(6)), As<uint8_t>(set(*line, u"m_SolveRule")) = uint8_t(Pick(3));
                }
                put(input, u"m_InputRequestsBuffered", pressed(names));
            }
            else if (kind == u"PlayerLockOnEnemy")
            {
                As<float>(of(u"m_LastStickValue")) = part(), As<float>(of(u"m_DeadStickValue")) = float(Pick(4)) * 0.2f;
                As<Native::Vector>(set(input, u"m_CameraInputVector")) = way();
            }
            else if (kind.starts_with(u"PlayerScriptedInput"))
            {
                buttons();
                const std::u16string which = u"SHGameAI.SHAIScriptedInput" + kind.substr(19) + u"Data";
                ScriptObject* const some = pick(live(which));
                ScriptObject& data = some ? *some : *usual(which);
                known.emplace_back(u"AI_ScriptedInput", &data);
                As<ScriptObject*>(of(u"m_CurrentData")) = Pick(4) ? &data : nullptr;
                As<ScriptObject*>(set(data, u"m_Instigator")) = pick(agents);
                put(data, u"m_OtherActors", Pick(2) && !agents.empty() ? std::vector<ScriptObject*>{ pick(agents) } : std::vector<ScriptObject*>{});
                ScriptObject *const first = rule(u"OurGameInput.InputRule_SimpleInput"), *const second = rule(u"OurGameInput.InputRule_Axis"), *const third = rule(u"OurGameInput.InputRule_Roll");
                put(data, u"m_OnlyHintRules", Pick(2) ? std::vector<ScriptObject*>{ third, nullptr } : std::vector<ScriptObject*>{});
                flags(one, { u"m_ProcessingFinished" }, 6);
                given(u"m_ActualCommand");
                if (kind == u"PlayerScriptedInputFinish")
                {
                    flags(data, { u"m_DoNotFinish", u"m_DoNotStartRagdoll", u"m_DoNotUseDefaultDeathCamera" }), flags(data, { u"m_Kill" }, 3);
                    ScriptObject* const set_of = pick(live(u"Engine.AnimSet"));
                    put(data, u"m_AnimSets", Pick(2) && set_of ? std::vector<ScriptObject*>{ set_of } : std::vector<ScriptObject*>{});
                }
                else if (kind == u"PlayerScriptedInputForce")
                {
                    number(data, u"m_MinimalSpeed", -1.0f, 0.0f), number(data, u"m_MaximalSpeed", 0.5f, 1.0f), number(data, u"m_InitialSpeed", -0.5f, 0.5f), number(data, u"m_MaximalTimeToTriggerFail", 0.0f, 3.0f);
                    number(data, u"m_MinimalPressPerSecondToGainMaximalSpeed", 0.5f, 8.0f), number(data, u"m_TimeToDecreaseToMinimalSpeed", 0.5f, 3.0f), flags(data, { u"m_AllowFailOrCancelFromMiddle" });
                    As<ScriptObject*>(set(data, u"m_SequenceRule")) = first, As<ScriptObject*>(set(data, u"m_CancelRule")) = Pick(2) ? second : nullptr;
                    number(one, u"m_ButtonPressIncreasesProgressSpeed", 0.0f, 0.5f), number(one, u"m_ProgressDecreasePerSecond", 0.0f, 2.0f), number(one, u"m_Progress", -1.0f, 1.0f);
                    As<float>(of(u"m_FinishAtThisTime")) = Pick(2) ? -1.0f : time + part() * 3.0f, flags(one, { u"m_ContestFailed" }, 4), given(u"m_ControlCommand");
                }
                else if (kind == u"PlayerScriptedInputSearchingInRadius")
                {
                    number(data, u"m_RandomPointMinimalRange", 0.0f, 0.5f), number(data, u"m_RandomPointMaximalRange", 0.5f, 1.0f), number(data, u"m_MaximalProgressDeltaPerSecond", 0.0f, 3.0f), number(data, u"m_MaximaToleranceForSuccessfullUsage", 0.0f, 0.8f);
                    As<ScriptObject*>(set(data, u"m_SequenceRule")) = first;
                    As<Native::Vector>(of(u"m_ChosenPoint")) = way(), number(one, u"m_Progress", 0.0f, 1.0f), flags(one, { u"m_UsePressed" }), given(u"m_VibrationCommand");
                    if (!in(one, u"m_VibrationWaveform"))
                        As<ScriptObject*>(of(u"m_VibrationWaveform")) = usual(u"Engine.ForceFeedbackWaveform");
                    const ObjectVariable& v = Native::VariableOf(m_machine, *data.type, u"m_ForceFeedback");
                    ScriptArray& all = As<ScriptArray>(set(data, u"m_ForceFeedback"));
                    Native::ResizeArray(*v.element, all, 0), Native::ResizeArray(*v.element, all, int32_t(Pick(5)));
                    float at = float(Pick(3)) * 0.2f;
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members sample(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size), setting = sample.Inside(u"m_Setting");
                        sample.Get<float>(u"m_Progress") = at, at += 0.05f + float(Pick(4)) * 0.1f;
                        for (const char16_t* name : { u"LeftAmplitude", u"RightAmplitude" })
                            setting.Get<uint8_t>(name) = uint8_t(Pick(256));
                        for (const char16_t* name : { u"LeftFunction", u"RightFunction" })
                            setting.Get<uint8_t>(name) = uint8_t(Pick(6));
                        setting.Get<float>(u"Duration") = float(Pick(10)) * 0.13f;
                    }
                }
                else
                {
                    number(data, u"m_MaximalTimeToTriggerFail", 0.0f, 3.0f), As<float>(of(u"m_FinishAtThisTime")) = Pick(2) ? -1.0f : time + part() * 3.0f;
                    if (Pick(2))
                        As<uint8_t>(set(*first, u"Result")) = 0;
                    if (Pick(3))
                        As<uint8_t>(set(*second, u"Result")) = 0;
                    put(data, u"m_SequenceRules", Pick(5) ? std::vector<ScriptObject*>{ first, second } : std::vector<ScriptObject*>{});
                    As<ScriptName>(set(data, u"m_AnimationName")) = Pick(2) ? m_machine.NameFrom(u"ShadeCloseToMe") : ScriptName{};
                }
            }
            else if (kind == u"PlayerCombatScreamer2")
            {
                buttons(), hurts(false), given(u"m_ActualCommand"), flags(one, { u"m_CombatEnded" }, 6);
                As<ScriptObject*>(of(u"m_SequenceRule")) = rule(u"OurGameInput.InputRule_SimpleInput"), As<ScriptObject*>(set(now, u"m_CloseCombatEnemy")) = Pick(5) ? pick(agents) : nullptr;
                number(one, u"m_MinimalSpeed", 0.0f, 0.2f), number(one, u"m_MaximalSpeed", 0.6f, 1.0f), number(one, u"m_InitialSpeed", 0.1f, 0.5f), number(one, u"m_Progress", 0.0f, 1.0f), number(one, u"m_ActualFlipSpeed", 0.0f, 1.0f);
                number(one, u"m_ButtonPressIncreasesProgressSpeed", 0.0f, 0.5f), number(one, u"m_ProgressDecreasePerSecond", 0.0f, 2.0f), number(one, u"m_MinimalSpeedToWin", 0.3f, 0.9f), number(one, u"m_WinSpeedInterval", 0.0f, 3.0f);
                number(one, u"m_MinimalPressPerSecondToGainMaximalSpeed", 0.5f, 8.0f), number(one, u"m_TimeToDecreaseToMinimalSpeed", 0.5f, 3.0f), number(one, u"m_FlipSpeedWillBeIncreasedToMaximalIn", 0.5f, 9.0f);
                As<float>(of(u"m_WiningSpeedSince")) = time - float(Pick(30)) * 0.1f;
            }
            else if (kind == u"Damage")
            {
                hurts(true), given(u"m_Command");
                flags(one, { u"m_FallEnabledTemporary", u"m_AllowFallFromReaction", u"m_FallEnabledPermanent", u"m_DisabledAsAnAttacker" });
                flags(now, { u"m_KnockedDown" }, 3), flags(now, { u"m_CanBeAnAttacker" });
                for (const char16_t* name : { u"m_CurveTemporary", u"m_CurvePermanent" })
                {
                    const Native::Members curve(m_machine, *Native::VariableOf(m_machine, *one.type, name).structure, set(one, name));
                    ScriptArray& all = curve.Get<ScriptArray>(u"m_Points");
                    Native::ResizeArray(curve.ElementOf(u"m_Points"), all, 0), Native::ResizeArray(curve.ElementOf(u"m_Points"), all, int32_t(Pick(6)));
                    float x = float(Pick(3)) * 10.0f;
                    bool counts = Pick(2) != 0;
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members point = curve.InList(u"m_Points", i);
                        point.Get<float>(u"X") = x, point.Get<float>(u"Y") = float(Pick(101)), point.Get<bool>(u"XIncluded") = counts;
                        const bool same = Pick(3) == 0;
                        x += same ? 0.0f : Pick(25) ? float(1 + Pick(4)) * 12.0f : -5.0f, counts = same && Pick(8) ? !counts : Pick(2) != 0;
                    }
                }
                const Native::Members chance(m_machine, *Native::VariableOf(m_machine, *one.type, u"m_NumberOfFinishAttacksForKill").structure, set(one, u"m_NumberOfFinishAttacksForKill"));
                chance.Get<int32_t>(u"m_MinValue") = int32_t(Pick(3)), chance.Get<int32_t>(u"m_MaxValue") = int32_t(Pick(6)), chance.Get<int32_t>(u"m_TossedValue") = int32_t(Pick(5));
                chance.Get<bool>(u"m_TossOnce") = Pick(2) != 0, chance.Get<bool>(u"m_Tossed") = Pick(2) != 0;
                number(one, u"m_PowerAttackFinishingWeight", 0.0f, 3.0f), number(one, u"m_PowerAttackThreshold", 0.0f, 1.0f), number(one, u"m_MaxBackstabAngle", 0.0f, 180.0f), number(one, u"m_BackstabDamageMultiplier", 0.0f, 4.0f);
                number(one, u"m_GeneralDamageMultiplier", 0.0f, 2.0f), number(one, u"m_MinimalHealthPercentage", 0.0f, 60.0f), As<float>(of(u"m_ActualNumberOfAttacks")) = float(Pick(5));
                if (Pick(2)) // not in the same place as whoever hurts them
                    As<Native::Vector>(set(*in(resources, u"m_PosBody"), u"m_Act")) = { part() * 100.0f, part() * 100.0f, part() * 20.0f };
            }
            else if (kind == u"Door")
            {
                for (const char16_t* name : { u"m_StopPeekingState", u"m_FastOpenState" })
                {
                    if (Pick(3) == 0)
                        As<ScriptObject*>(of(name)) = nullptr;
                    if (ScriptObject* const state = in(one, name))
                        As<ScriptObject*>(set(*state, u"m_BrainWrapper")) = &mind;
                }
                number(one, u"m_SpeedModifier", 0.2f, 3.0f), number(one, u"m_StopPeekingCloseLimit", 0.0f, 1.0f), number(one, u"m_Progress", -0.5f, 1.2f);
                given(u"m_FinishingCommand"), given(u"m_ProgressCommand");
                ScriptObject *const agent = usual(u"SHGameAI.AIAgentActor"), *const door = pick(live(u"SHGame.Door"));
                As<ScriptObject*>(set(*agent, u"m_WrappedObject")) = door;
                As<ScriptObject*>(set(now, u"m_DoorPeeked")) = door && Pick(10) ? agent : nullptr;
                if (door && Pick(3)) // with nothing behind it that is not there yet
                {
                    ScriptArray& behind = As<ScriptArray>(set(*door, u"StreamingLevels"));
                    Native::ResizeArray(*Native::VariableOf(m_machine, *door->type, u"StreamingLevels").element, behind, 0);
                }
            }
            else if (kind == u"ShadeClose")
            {
                for (const char16_t* list_of : { u"m_FunctionAppliedOnDistance", u"m_FunctionAppliedOnDistanceForGameSpeed", u"m_FunctionAppliedOnHealthPercentage", u"m_FunctionAppliedOnDistanceForDrainingPerSecond" })
                    functions(one, list_of);
                As<float>(set(now, u"m_DeltaTime")) = float(Pick(8)) * 0.4f;
                flags(one, { u"m_Killed" }, 5), flags(one, { u"m_UseElipseRequired" }), As<uint8_t>(of(u"m_OperationOnShaderModificators")) = uint8_t(Pick(7));
                number(one, u"m_ActualHitpointsToLoose", 0.0f, 5.0f), number(one, u"m_ElipseShortestRatio", 0.1f, 1.0f), given(u"m_DamageCommand");
                As<float>(set(now, u"m_HealthMax")) = 100.0f, As<float>(set(now, u"m_HealthPercentage")) = float(Pick(3) ? Pick(101) : Pick(6));
                ScriptObject* const shade = usual(u"SHGameAI.AIAgentPawn");
                As<ScriptObject*>(set(*shade, u"m_WrappedObject")) = &body;
                As<ScriptObject*>(of(u"m_Shade")) = Pick(3) == 0 ? shade : nullptr;
                put(*Native::ServiceOf(m_machine, layer, u"Memory"), u"m_MyEnemies", Pick(8) ? std::vector<ScriptObject*>{ nullptr, shade } : std::vector<ScriptObject*>{});
                if (Pick(2))
                    As<ScriptObject*>(of(u"m_EnemyType")) = nullptr;
                const Native::Vector& at = Native::Field<Native::Vector>(m_machine, body, u"Location");
                As<Native::Vector>(set(*in(resources, u"m_Position"), u"m_Act")) = { at.x + part() * 600.0f, at.y + part() * 600.0f, at.z + part() * 80.0f };
            }
            return &one;
        }

        // A condition of a mind, and what it looks at
        ScriptObject* VaryCondition(const auto& set, const auto& put, ScriptObject& mind, ScriptObject& layer, ScriptObject& body, const std::vector<ScriptObject*>& agents, std::vector<std::pair<const char16_t*, ScriptObject*>>& known)
        {
            static constexpr const char16_t* kConditions[] = { u"SHGameAI.SHAIStateMemDataPresent", u"SHGameAI.SHAIStateMemTypedDataPresent", u"SHGameAI.SHAIStateMemTypedDataCompare_Float", u"SHGameAI.SHAIStateTimeStampExpired",
                u"SHGameAI.SHAIStateEnemyVisibleByPlayer", u"SHGameAI.SHAIStateCamera", u"SHGameAI.SHAIStateIsAtacking", u"SHGameAI.SHAIStateDamageRequest", u"SHGameAI.SHAIStateInventory", u"SHGameAI.SHAIStateInputRequest",
                u"SHGameAI.SHAIStatePlayerCommandInProgress", u"SHGameAI.SHAIStateIsInSphereOfInfluence", u"SHGameAI.SHAIStateIsOnActionPoint", u"OurGameAICommon.AIStateIsBehaviourActive", u"SHGameAI.SHAIStateStunImunity",
                u"OurGameAICommon.AIStateIsInStateForTimePeriod" };
            const auto is = [&](ScriptObject& o, const char16_t* cls) { return Native::Steps::Is(m_machine, o, cls); };
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto usual = [&](const std::u16string& name) -> ScriptObject* {
                for (ScriptObject* o : m_defaults)
                    if (m_world.IsClassDefault(*o) && o->type->id == m_program.Find(name) && m_to_guest.contains(o))
                        return m_machine.Use(o);
                throw std::runtime_error("no usual object of " + Plain(name));
            };
            const auto live = [&](const char16_t* cls) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : m_live[m_program.Find(cls)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        all.push_back(m_machine.Use(o));
                return all;
            };
            const auto pick = [&](const std::vector<ScriptObject*>& all) -> ScriptObject* { return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))]; };
            const char16_t* const cls = kConditions[Pick(uint32_t(std::size(kConditions)))];
            ScriptObject* const one = pick(live(cls));
            if (!one)
                return nullptr;
            const auto just = [&](const char16_t* name) { return cls == std::u16string_view(name); };
            As<ScriptObject*>(set(*one, u"m_BrainWrapper")) = &mind;
            ScriptObject &now = *Native::ServiceOf(m_machine, layer, u"State"), &resources = *Native::ServiceOf(m_machine, layer, u"Resources"), &input = *Native::ServiceOf(m_machine, layer, u"Input"), &memory = *Native::ServiceOf(m_machine, layer, u"Memory");
            const float time = 100.0f + float(Pick(30));
            As<float>(set(now, u"m_Time")) = time;
            ScriptObject* const world = m_engine.world ? Native::Steps::WorldInfo(m_engine) : nullptr;
            const auto agent_of = [&](ScriptObject* what) { // an agent for something
                ScriptObject* const agent = usual(u"SHGameAI.AIAgentActor");
                As<ScriptObject*>(set(*agent, u"m_WrappedObject")) = what;
                return agent;
            };
            static std::deque<std::u16string> s_names;
            const auto keeps = [&](const char16_t* tag, ScriptObject* what) {
                if (const ScriptName name = Native::Field<ScriptName>(m_machine, *one, tag); what && !(name == ScriptName{}))
                    known.emplace_back(s_names.emplace_back(m_world.Names().Text(name)).c_str(), what);
            };
            const auto number = [&](float value) {
                ScriptObject* const o = usual(u"SHGameAI.SHAIHolderFloat");
                As<float>(set(*o, u"m_Value")) = value;
                return o;
            };
            const auto things = [&](ScriptObject* first) { FillBag(set, body, first); };
            if (is(*one, u"SHGameAI.SHAIStateMemoryBase"))
                As<uint8_t>(set(*one, u"m_MemoryType")) = uint8_t(Pick(6) ? 0 : 1 + Pick(2));
            if (just(u"SHGameAI.SHAIStateMemDataPresent") && Pick(3))
                keeps(u"m_MemoryTag", number(1.0f));
            else if (just(u"SHGameAI.SHAIStateMemTypedDataPresent") && Pick(5))
            {
                ScriptObject* const wanted = in(*one, u"m_DataType");
                ScriptObject* what = number(1.0f);
                if (wanted && Pick(2))
                    for (ScriptObject* o : m_defaults)
                        if (m_to_guest.contains(o) && m_world.IsClassDefault(*o) && m_program.IsA(o->type->id, wanted->stored))
                            what = o;
                keeps(u"m_MemoryTag", what);
            }
            else if (just(u"SHGameAI.SHAIStateMemTypedDataCompare_Float"))
            {
                As<uint8_t>(set(*one, u"m_CmpOp")) = uint8_t(Pick(6)), As<float>(set(*one, u"m_CmpVal")) = float(Pick(3)), As<float>(set(*one, u"m_LastValue")) = float(Pick(3)), As<bool>(set(*one, u"m_DirectCompare")) = Pick(2) != 0;
                if (Pick(5))
                    keeps(u"m_MemRec", Pick(5) ? number(float(Pick(4))) : usual(u"SHGameAI.SHAIMemStunImunityInfo"));
            }
            else if (just(u"SHGameAI.SHAIStateTimeStampExpired") && Pick(5) && world)
                keeps(u"m_TimeStampName", number(Native::Field<float>(m_machine, *world, u"TimeSeconds") + float(int32_t(Pick(5)) - 2)));
            else if (just(u"SHGameAI.SHAIStateStunImunity") && Pick(5))
            {
                ScriptObject* const spared = usual(u"SHGameAI.SHAIMemStunImunityInfo");
                As<float>(set(*spared, u"m_EndImunity")) = time + float(int32_t(Pick(5)) - 2);
                known.emplace_back(u"AI_StunImunity", spared);
            }
            else if (just(u"SHGameAI.SHAIStateCamera"))
            {
                const std::vector<ScriptObject*> others = live(cls);
                ScriptObject* mode = in(*pick(others), u"m_CameraMode");
                for (ScriptObject* o = mode; o && Pick(3) == 0;) // one that stands for another
                {
                    static constexpr const char16_t* kModes[] = { u"ZoomedMode", u"NormalMode", u"OtherWorldMode", u"NormalWorldMode" };
                    o = in(*m_machine.DefaultObject(o), kModes[Pick(4)]);
                    mode = o ? o : mode;
                }
                As<ScriptObject*>(set(input, u"m_CameraMode")) = mode;
                if (Pick(8) == 0)
                    As<ScriptObject*>(set(*one, u"m_CameraMode")) = nullptr;
            }
            else if (just(u"SHGameAI.SHAIStateIsAtacking"))
            {
                for (const char16_t* flag : { u"m_Melee", u"m_Throw", u"m_Fire", u"m_Special", u"m_PowerChargeGreaterThenOrEqual" })
                    As<bool>(set(*one, flag)) = Pick(2) != 0;
                As<float>(set(*one, u"m_PowerChargeValue")) = float(Pick(3));
                ScriptObject *const attack = usual(u"SHGame.PawnActionAttackStandard"), *const special = usual(u"SHGame.PawnActionAttackSpecial");
                As<uint8_t>(set(*attack, u"m_Type")) = uint8_t(Pick(4)), As<float>(set(*attack, u"m_PowerAttackCharge")) = float(Pick(3));
                As<ScriptObject*>(set(resources, u"m_AttackInProgress")) = Pick(8) == 0 ? nullptr : agent_of(Pick(8) == 0 ? nullptr : Pick(4) ? attack : special);
            }
            else if (just(u"SHGameAI.SHAIStateDamageRequest"))
            {
                ScriptObject *const asks = usual(u"SHGameAI.SHAIServiceRequestDamage"), *const other = usual(u"SHGame.SHAIServiceRequestInput"), *const info = usual(u"SHGameAI.SHAIDamageInfo");
                const Native::Members hurt(m_machine, *Native::VariableOf(m_machine, *info->type, u"m_PawnDamageInfo").structure, set(*info, u"m_PawnDamageInfo"));
                As<ScriptObject*>(set(*asks, u"m_DamageInfo")) = info;
                As<bool>(set(*one, u"m_CheckDamageTypeRequired")) = Pick(2) != 0, As<bool>(set(*one, u"m_CheckAttackTypeRequired")) = Pick(2) != 0;
                hurt.Get<uint8_t>(u"m_OriginalAttackType") = uint8_t(Pick(3)), As<uint8_t>(set(*one, u"m_AttackType")) = uint8_t(Pick(3));
                std::vector<ScriptObject*> types;
                for (const char16_t* name : { u"Engine.DamageType", u"SHGame.SHDamageType", u"SHGame.SHDamageType_Level1", u"SHGame.SHDamageType_WheelmanBash" })
                    if (m_program.Find(name))
                        types.push_back(Native::Persons::ClassObject(m_machine, m_program.Find(name)));
                types.push_back(nullptr);
                hurt.Get<ScriptObject*>(u"m_DamageType") = pick(types);
                if (Pick(2))
                    As<ScriptObject*>(set(*one, u"m_DamageType")) = pick(types);
                put(input, u"m_OtherRequests", Pick(6) == 0 ? std::vector<ScriptObject*>{} : Pick(2) ? std::vector<ScriptObject*>{ other, asks } : std::vector<ScriptObject*>{ asks });
            }
            else if (just(u"SHGameAI.SHAIStateInventory"))
                things(nullptr), As<uint8_t>(set(*one, u"m_ItemPlacement")) = uint8_t(Pick(5));
            else if (just(u"SHGameAI.SHAIStateInputRequest"))
            {
                std::vector<ScriptObject*> ids;
                for (const char16_t* c : { u"SHGameAI.SHAIPlayerInputID", u"SHGameAI.SHAIPlayerInputIDAttackReleased", u"SHGameAI.SHAIPlayerInputEquip", u"SHGameAI.SHAIPlayerInputInteraction", u"SHGameAI.SHAIPlayerInputInteractionPickUp" })
                    if (Pick(4) == 0 || std::u16string_view(c).ends_with(u"PickUp"))
                        ids = live(c);
                if (ScriptObject* const other = usual(u"SHGameAI.SHAIPlayerInputInteractionAnyBut"); Pick(8) == 0)
                {
                    ids = { other };
                    ScriptObject* const named = pick(live(u"SHGameAI.SHAIPlayerInputID"));
                    As<ScriptName>(set(*other, u"m_InputID")) = Native::Field<ScriptName>(m_machine, *named, u"m_InputID");
                    ScriptArray& ways = As<ScriptArray>(set(*other, u"m_InteractionIds"));
                    Native::ResizeArray(*Native::VariableOf(m_machine, *other->type, u"m_InteractionIds").element, ways, 2);
                    ways.data[0] = std::byte(Pick(9)), ways.data[1] = std::byte(7);
                }
                ScriptObject* const id = pick(ids);
                if (!id)
                    return nullptr;
                As<ScriptObject*>(set(*one, u"m_InputID")) = Pick(20) ? id : nullptr;
                ScriptObject *const plain = usual(u"SHGame.SHAIServiceRequestInput"), *const interact = usual(u"SHGame.SHAIServiceRequestInputInteract"), *const place = usual(u"SHGameAI.AIAgentInteract");
                const ScriptName wanted = Native::Field<ScriptName>(m_machine, *id, u"m_InputID");
                As<ScriptName>(set(*plain, u"m_ID")) = is(*id, u"SHGameAI.SHAIPlayerInputIDAttackReleased") && Pick(3) ? Native::Field<ScriptName>(m_machine, *id, u"m_AttackID") : Pick(4) ? wanted : ScriptName{};
                As<ScriptName>(set(*interact, u"m_ID")) = Pick(6) ? wanted : ScriptName{};
                std::vector<ScriptObject*> found;
                for (const char16_t* c : { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Medikit", u"SHGame.SHInventory_Gadget" })
                    for (ScriptObject* o : live(c))
                        found.push_back(o);
                for (ScriptObject* o : { plain, interact })
                    As<ScriptObject*>(set(*o, u"m_ContextDependentVariable")) = Pick(4) ? pick(found) : nullptr;
                As<ScriptObject*>(set(*interact, u"m_InteractionAgent")) = Pick(8) ? place : nullptr;
                As<uint8_t>(set(*place, u"m_InteractionId")) = uint8_t(Pick(4) ? 7 : Pick(9));
                std::vector<ScriptObject*> lying;
                for (const char16_t* c : { u"SHGame.SHPickup", u"SHGame.SHPickupFactory_Weapon", u"SHGame.SHPickupFactory_Ammo", u"SHGame.SHPickupFactory_Medikit", u"SHGame.SHPickupStack_Weapon" })
                    for (ScriptObject* o : live(c))
                        lying.push_back(o);
                ScriptObject* const there = pick(lying);
                As<ScriptObject*>(set(*place, u"m_WrappedObject")) = there ? there : &body;
                if (there && is(*there, u"SHGame.SHPickup"))
                    As<ScriptObject*>(set(*there, u"m_Item")) = pick(found);
                things(pick(found));
                std::vector<ScriptObject*> asked{ plain, interact };
                if (Pick(2))
                    std::swap(asked[0], asked[1]);
                if (Pick(4) == 0)
                    asked.pop_back();
                put(input, u"m_InputRequestsBuffered", asked);
            }
            else if (just(u"SHGameAI.SHAIStatePlayerCommandInProgress"))
            {
                const ObjectVariable& v = Native::VariableOf(m_machine, *input.type, u"m_ActualPlayerCommands");
                ScriptArray& all = As<ScriptArray>(set(input, u"m_ActualPlayerCommands"));
                Native::ResizeArray(*v.element, all, 0), Native::ResizeArray(*v.element, all, int32_t(Pick(4)));
                for (int32_t i = 0; i < all.count; i++)
                    if (Pick(4) == 0)
                        Native::Members(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size).Get<ScriptName>(u"m_SemanticTag") = Native::Field<ScriptName>(m_machine, *one, u"m_SemanticTag");
            }
            else if (just(u"SHGameAI.SHAIStateIsInSphereOfInfluence"))
            {
                const std::vector<ScriptObject*> zones = live(u"SHGameAI.AIAgentZone");
                std::vector<ScriptObject*> mine;
                for (uint32_t n = Pick(4); n-- > 0;)
                    if (ScriptObject* const zone = pick(zones))
                        mine.push_back(zone);
                if (ScriptObject* const me = in(now, u"m_Me"))
                    put(*me, u"m_SpheresOfInfluence", mine);
                if (ScriptObject* const zone = pick(zones); zone && Pick(3) == 0)
                    if (ScriptObject* const area = in(*zone, u"m_WrappedObject"))
                        As<ScriptObject*>(set(*one, u"m_SphereOfInfluence")) = Native::Persons::ClassObject(m_machine, area->type->id);
            }
            else if (just(u"SHGameAI.SHAIStateIsOnActionPoint"))
            {
                std::vector<ScriptObject*> points = live(u"SHGame.ActionPoint");
                if (points.empty())
                    points = live(u"SHGame.EntityBase");
                ScriptObject* const point = pick(points);
                As<ScriptObject*>(set(now, u"m_ActionPoint")) = Pick(6) == 0 ? nullptr : agent_of(point && Pick(6) ? point : nullptr);
                if (point && Pick(3) == 0)
                    As<ScriptObject*>(set(*one, u"m_Entity")) = Pick(3) == 0 ? nullptr : Native::Persons::ClassObject(m_machine, point->type->id);
            }
            else if (just(u"SHGameAI.SHAIStateEnemyVisibleByPlayer"))
            {
                std::vector<ScriptObject*> actors = live(u"SHGame.EntityBase"), enemies;
                actors.push_back(&body);
                for (const char16_t* c : { u"SHGameAI.AIAgentPawn", u"SHGameAI.AIAgentAttacker" })
                    if (ScriptObject* const enemy = usual(c); enemy && Pick(4))
                    {
                        ScriptObject* const actor = pick(actors);
                        As<ScriptObject*>(set(*enemy, u"m_WrappedObject")) = actor, enemies.push_back(enemy);
                        As<float>(set(*actor, u"LastRenderTime")) = time + float(Pick(4)) * 0.5f - 1.0f;
                    }
                put(memory, u"m_MyEnemies", enemies);
                As<uint8_t>(set(*one, u"m_VisibilityType")) = uint8_t(Pick(3) ? 1 : 0), As<float>(set(*one, u"m_Distance")) = Pick(4) ? 100000.0f : 300.0f;
                if (Pick(3))
                    As<ScriptObject*>(set(*one, u"m_EnemyType")) = nullptr;
                ScriptObject* const seen = enemies.empty() ? &body : enemies[0];
                const Native::Vector at = seen == &body ? Native::Vector{} : Native::Field<Native::Vector>(m_machine, *As<ScriptObject*>(set(*seen, u"m_WrappedObject")), u"Location");
                const Native::Vector way{ float(Pick(100)) - 50.0f, float(Pick(100)) - 50.0f, float(Pick(20)) };
                As<Native::Vector>(set(input, u"m_CameraPosition")) = { at.x - way.x * 4, at.y - way.y * 4, at.z - way.z * 4 };
                const float by = 1.0f / std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z + 0.01f) * (Pick(5) ? 1.0f : -1.0f);
                As<Native::Vector>(set(input, u"m_CameraRotation")) = { way.x * by, way.y * by, way.z * by }, As<float>(set(input, u"m_CameraFOV")) = 40.0f + float(Pick(80));
            }
            else if (just(u"OurGameAICommon.AIStateIsBehaviourActive"))
            {
                ScriptObject* const wish = pick(live(Pick(3) ? u"OurGameAI.AIDesireSimple" : Pick(2) ? u"OurGameAI.AIDesireComposite" : u"OurGameAI.AIDesireEnvelopeIsInState"));
                As<ScriptObject*>(set(*one, u"m_ParentDesire")) = wish;
                if (is(*wish, u"OurGameAI.AIDesireSimple"))
                    if (ScriptObject* const does = in(*wish, u"m_AssociatedBehaviour"))
                        As<uint8_t>(set(*does, u"m_Status")) = uint8_t(Pick(5));
            }
            else if (just(u"OurGameAICommon.AIStateIsInStateForTimePeriod"))
            {
                std::vector<ScriptObject*> parts;
                std::vector<ScriptObject*> all = live(u"SHGameAI.SHAIStateIsInCombat"), more = live(u"SHGameAI.SHAIStateIsBlocking");
                all.insert(all.end(), more.begin(), more.end());
                for (uint32_t n = Pick(3); n-- > 0 && !all.empty();)
                {
                    ScriptObject* const part = pick(all);
                    parts.push_back(part), As<ScriptObject*>(set(*part, u"m_BrainWrapper")) = &mind;
                }
                put(*one, u"m_MyStates", parts);
                for (const char16_t* flag : { u"m_InCombat", u"m_Blocking" })
                    As<bool>(set(now, flag)) = Pick(4) != 0;
                As<bool>(set(*one, u"m_StateValidInLastTick")) = Pick(3) != 0, As<float>(set(*one, u"m_ValidSince")) = time - float(Pick(4)), As<float>(set(*one, u"m_LastDesiredPeriod")) = float(Pick(4));
            }
            return one;
        }

        // A condition or a behaviour of somebody who has enemies, friends, a leader and places around them, and what they look at
        ScriptObject* VaryOther(bool behaves, const auto& set, const auto& put, ScriptObject& mind, ScriptObject& layer, ScriptObject& body, const std::vector<ScriptObject*>& agents, std::vector<std::pair<const char16_t*, ScriptObject*>>& known, const auto& command)
        {
            static constexpr const char16_t* kConditions[] = {
                u"SHAIStateActorClose", u"SHAIStateAreInAssociatedSpheresOfInfluence", u"SHAIStateAreInTheSameSphereOfInfluence", u"SHAIStateBasedOn", u"SHAIStateCorrectGroupPosition", u"SHAIStateEnemyBelow",
                u"SHAIStateEnemyClose", u"SHAIStateEnemyFirstMet", u"SHAIStateEnemyInCloseCombat", u"SHAIStateEnemyIsInBossWheelmanZone", u"SHAIStateEnemyIsInMyRepulsor", u"SHAIStateEnemyIsInMySphereOfInfluence",
                u"SHAIStateEnemyIsInSphereOfInfluence", u"SHAIStateEnemySpecificPosition", u"SHAIStateEnemyState", u"SHAIStateHasEnemy", u"SHAIStateHasLeader", u"SHAIStateHealthPercentage", u"SHAIStateIAmAttacker",
                u"SHAIStateInFlashlightCone", u"SHAIStateIsBeingInjured", u"SHAIStateIsInCloseCombat", u"SHAIStateIsInVolume", u"SHAIStateIsMoving", u"SHAIStateIsOnActionComponent", u"SHAIStateIsPatrollingPossible",
                u"SHAIStateIsStunned", u"SHAIStateMemObjectNumber", u"SHAIStateMemTypedAgentPresent", u"SHAIStateNapierRunToAP", u"SHAIStateNoCollisionTowardEnemy", u"SHAIStatePlayingBodyAnimation",
                u"SHAIStatePlayingHandAnimation", u"SHAIStatePlayerIdle", u"SHAIStatePotentialCloseCombatInitiation", u"SHAIStateRandom", u"SHAIStateReceivedDamage", u"SHAIStateReserveEnemy",
                u"SHAIStateStepAsideFriend", u"SHAIStateUnderAttack", u"SHAIStateCanSpawnPawn" };
            static constexpr const char16_t* kBehaviours[] = {
                u"SHAIBehaviourPatrol", u"SHAIBehaviourPatrolAction", u"SHAIBehaviourUseAP", u"SHAIBehaviourLeaveAP", u"SHAIBehaviourSelectLeavePoint", u"SHAIBehaviourMoveToSpecificNP", u"SHAIBehaviourFollow",
                u"SHAIBehaviourFollowActor", u"SHAIBehaviourFollowEnemy", u"SHAIBehaviourFollowLeader", u"SHAIBehaviourFollowSphereOfInfluence", u"SHAIBehaviourNapierMoveTo", u"SHAIBehaviourStepAsideFriend",
                u"SHAIBahaviourIdle", u"SHAIBehaviourGeneralNonCombatWait", u"SHAIBehaviourGeneralNonCombatWaitAndTurn", u"SHAIBehaviourGeneralNonCombatEnemyMet", u"SHAIBehaviourScreamerNonCombatEnemyMet",
                u"SHAIBehaviourGeneralNonCombatScared", u"SHAIBehaviourScreamerNonCombatScared", u"SHAIBehaviourGeneralNonCombatEnemyClose", u"SHAIBehaviourGeneralNonCombatReposition", u"SHAIBehaviourApplyForGroup",
                u"SHAIBehaviourApplyForGroupPosition", u"SHAIBehaviourGeneralCircleAroundEnemy", u"SHAIBehaviourExecuteAttackCommand", u"SHAIBehaviourGeneralCombatFar", u"SHAIBehaviourFlirtCombatFar",
                u"SHAIBehaviourGeneralCombatMedium", u"SHAIBehaviourGeneralCombatClose", u"SHAIBehaviourGeneralDefend", u"SHAIBehaviourGeneralCombatCloseContest", u"SHAIBehaviourGeneralCombatCloseContestStart",
                u"SHAIBehaviourGeneralCombatCloseContestStop", u"SHAIBehaviourSetMemoryData", u"SHAIBehaviourSetMemoryFloatData", u"SHAIBehaviourTimeStamp", u"SHAIBehaviourExecuteCommand",
                u"SHAIBehaviourSelectPriorityEnemy",
                u"SHAIBehaviourScreamer_Idle", u"SHAIBehaviourScreamerCombatClose", u"SHAIBehaviourScreamerCombatMedium", u"SHAIBehaviourScreamerCombatFar",
                u"SHAIBehaviourScreamerNonCombatEnemyClose", u"SHAIBehaviourScreamerNonCombatReposition", u"SHAIBehaviourScreamerNonCombatWait", u"SHAIBehaviourScreamerDefend",
                u"SHAIBehaviourScreamerJumpAndBite", u"SHAIBehaviourAvoidEnemy", u"SHAIBehaviourBlind", u"SHAIBehaviourFightMelee",
                u"SHAIBehaviourFindWeapon", u"SHAIBehaviourFlirtCombatFlee", u"SHAIBehaviourSetState", u"SHAIBehaviourTakeOut",
                u"SHAIBehaviourRoofMovement", u"SHAIBehaviourSpawnBats",
            };
            const auto is = [&](ScriptObject& o, const char16_t* cls) { return Native::Steps::Is(m_machine, o, cls); };
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto usual = [&](const std::u16string& name) -> ScriptObject* {
                for (ScriptObject* o : m_defaults)
                    if (m_world.IsClassDefault(*o) && o->type->id == m_program.Find(name) && m_to_guest.contains(o))
                        return m_machine.Use(o);
                throw std::runtime_error("no usual object of " + Plain(name));
            };
            const auto live = [&](const std::u16string& cls) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : m_live[m_program.Find(cls)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        all.push_back(m_machine.Use(o));
                return all;
            };
            const auto pick = [&](const std::vector<ScriptObject*>& all) -> ScriptObject* { return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))]; };
            const std::u16string cls = std::u16string(u"SHGameAI.") + (behaves ? kBehaviours[Pick(uint32_t(std::size(kBehaviours)))] : kConditions[Pick(uint32_t(std::size(kConditions)))]);
            m_other_kind = Plain(cls.substr(9));
            std::vector<ScriptObject*> all_found = live(cls);
            std::erase_if(all_found, [&](ScriptObject* o) { return o->type->id != m_program.Find(cls); });
            ScriptObject* const found = pick(all_found);
            ScriptObject& one = found ? *found : *usual(cls);
            As<ScriptObject*>(set(one, u"m_BrainWrapper")) = &mind;

            ScriptObject &now = *Native::ServiceOf(m_machine, layer, u"State"), &resources = *Native::ServiceOf(m_machine, layer, u"Resources"), &memory = *Native::ServiceOf(m_machine, layer, u"Memory");
            const auto part = [&] { return float(Pick(2001)) * 0.001f - 1.0f; };
            const auto way = [&] {
                Native::Vector v{ part(), part(), Pick(3) ? 0.0f : part() * 0.4f };
                v.Normalize(1.0e-8f);
                return v;
            };
            const float time = 100.0f + float(Pick(30));
            As<float>(set(now, u"m_Time")) = time, As<float>(set(now, u"m_DeltaTime")) = float(Pick(8)) * 0.02f;
            for (const char16_t* flag : { u"m_InCombat", u"m_InStrafeMode", u"m_WeaponReady", u"m_ThrowWeaponReady", u"m_FireWeaponReady", u"m_Stunned", u"m_CanBeStunned", u"m_KnockedDown", u"m_CanJump", u"m_CanBeAnAttacker", u"m_Blocking", u"m_Attacker" })
                As<bool>(set(now, flag)) = Pick(2) != 0;
            As<Native::Vector>(set(now, u"m_DirectionFromEnemy")) = way();
            As<float>(set(now, u"m_HealthMax")) = 100.0f;
            for (const char16_t* name : { u"m_DirBody", u"m_DirHands", u"m_DirHead" })
                As<Native::Vector>(set(*in(resources, name), u"m_Act")) = way();

            // Who and what is there: near or far, in front or behind, and some of them are gone
            const Native::Vector at = Native::Field<Native::Vector>(m_machine, body, u"Location");
            const float reach = std::array{ 60.0f, 250.0f, 800.0f, 3000.0f }[Pick(4)];
            const Native::Vector here{ at.x + part() * reach, at.y + part() * reach, at.z + (Pick(3) ? 0.0f : part() * 300.0f) };
            As<Native::Vector>(set(*in(resources, u"m_Position"), u"m_Act")) = here;
            if (Pick(2))
                As<Native::Vector>(set(*in(resources, u"m_PosBody"), u"m_Act")) = { here.x + part() * 30.0f, here.y + part() * 30.0f, here.z };
            As<Native::Vector>(set(body, u"Velocity")) = Pick(3) ? Native::Vector{ part() * 400.0f, part() * 400.0f, 0.0f } : Native::Vector{};
            const std::vector<ScriptObject*> things = live(u"SHGame.EntityBase"), points = live(u"SHGame.ActionPoint");
            ScriptObject *const enemy = usual(u"SHGameAI.AIAgentPawn"), *const attacker = usual(u"SHGameAI.AIAgentAttacker"), *const thing = usual(u"SHGameAI.AIAgentActor");
            As<ScriptObject*>(set(*enemy, u"m_WrappedObject")) = Pick(8) ? &body : pick(things);
            As<ScriptObject*>(set(*attacker, u"m_WrappedObject")) = Pick(8) ? &body : nullptr;
            As<ScriptObject*>(set(*thing, u"m_WrappedObject")) = Pick(8) == 0 ? nullptr : Pick(3) && !points.empty() ? pick(points) : Pick(3) ? pick(things) : &body;
            As<float>(set(*attacker, u"m_EffectiveAttackRange")) = float(Pick(5)) * 150.0f;
            ScriptObject *const blow = usual(u"SHGame.PawnActionAttackStandard"), *const special = usual(u"SHGame.PawnActionAttackSpecial");
            As<bool>(set(*blow, u"m_SwingPhase")) = Pick(3) != 0, As<uint8_t>(set(*blow, u"m_Status")) = uint8_t(Pick(5));
            As<ScriptObject*>(set(*attacker, u"m_AttackAction")) = Pick(4) ? blow : Pick(2) ? special : nullptr;
            const std::vector<ScriptObject*> somebody{ enemy, attacker, thing };
            for (const char16_t* list : { u"m_Neutrals", u"m_Friends", u"m_Enemies", u"m_MyFriends", u"m_MyEnemies" })
            {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : { enemy, attacker, pick(agents) })
                    if (o && Pick(3) == 0)
                        all.push_back(o);
                put(memory, list, all);
            }
            As<ScriptObject*>(set(memory, u"m_PriorityEnemy")) = Pick(8) ? Pick(4) ? enemy : attacker : nullptr;
            As<ScriptObject*>(set(memory, u"m_Leader")) = Pick(3) ? enemy : nullptr;
            As<ScriptObject*>(set(now, u"m_CloseCombatEnemy")) = Pick(2) ? enemy : nullptr;
            const std::vector<ScriptObject*> zones = live(u"SHGameAI.AIAgentZone");
            for (ScriptObject* who : { enemy, attacker, in(now, u"m_Me") })
                if (who && is(*who, u"SHGameAI.AIAgentPawn"))
                    for (const char16_t* list : { u"m_SpheresOfInfluence", u"m_PotencialSpheresOfInfluence", u"m_AllSpheresThatCoverMe" })
                    {
                        std::vector<ScriptObject*> all;
                        for (uint32_t n = Pick(4); n-- > 0;)
                            if (ScriptObject* const zone = pick(zones))
                                all.push_back(zone);
                        put(*who, list, all);
                    }

            // What the mind remembers under the names that this one asks for
            static std::deque<std::u16string> s_names;
            ScriptObject *const several = usual(u"SHGameAI.UtilArrayOfAgents"), *const number = usual(u"SHGameAI.SHAIHolderFloat");
            {
                std::vector<ScriptObject*> all;
                for (uint32_t n = Pick(4); n-- > 0;)
                    all.push_back(somebody[Pick(3)]);
                put(*several, u"m_Array", all);
            }
            As<float>(set(*number, u"m_Value")) = Pick(3) ? float(Pick(5)) : time + part() * 3.0f;
            if (Pick(3))
                known.emplace_back(u"AI_ActualAttacker", Pick(8) ? attacker : enemy);
            const auto remember = [&](ScriptName name) {
                if (ScriptObject* const what = Pick(6) == 0 ? nullptr : Pick(2) ? somebody[Pick(3)] : Pick(2) ? several : number; what && !(name == ScriptName{}))
                    known.emplace_back(s_names.emplace_back(m_world.Names().Text(name)).c_str(), what);
            };

            // Its own settings
            for (const Native::ObjectType* type = one.type; type && type->id != m_program.Find(u"OurGameAI.AIState") && type->id != m_program.Find(u"OurGameAI.AIBehaviour"); type = type->parent)
                for (const ObjectVariable& v : type->variables)
                {
                    const std::u16string& name = s_names.emplace_back(m_world.Names().Text(v.name));
                    if (v.count != 1 || name == u"m_Negated" || name == u"m_Status" || name == u"m_ReferenceCountingEnabled")
                        continue;
                    switch (v.type)
                    {
                    case VariableType::Bool:
                        if (Pick(2))
                            As<bool>(set(one, name.c_str())) = Pick(2) != 0;
                        break;
                    case VariableType::Byte:
                        if (v.names && v.names->names.size() > 1 && Pick(2))
                            As<uint8_t>(set(one, name.c_str())) = uint8_t(Pick(uint32_t(v.names->names.size()) - 1));
                        break;
                    case VariableType::Float:
                        if (Pick(2))
                            As<float>(set(one, name.c_str())) = std::array{ 0.0f, 0.3f, 0.5f, 1.0f, 100.0f, 400.0f, 1500.0f, time - 1.0f, time + 1.0f }[Pick(9)];
                        break;
                    case VariableType::Int:
                        if (Pick(3) == 0)
                            As<int32_t>(set(one, name.c_str())) = int32_t(Pick(4));
                        break;
                    case VariableType::Name:
                        if (Native::Field<ScriptName>(m_machine, one, name.c_str()) == ScriptName{} && Pick(3))
                            As<ScriptName>(set(one, name.c_str())) = m_machine.NameFrom(u"AI_StunImunity");
                        remember(Native::Field<ScriptName>(m_machine, one, name.c_str()));
                        break;
                    case VariableType::Structure:
                        if (behaves && Native::VariableOf(m_machine, *one.type, name.c_str()).structure->by_name.contains(m_machine.NameFrom(u"m_AICommand")))
                        {
                            const Native::Members p(m_machine, *v.structure, set(one, name.c_str()));
                            ScriptObject* const c = Pick(3) ? command() : nullptr;
                            p.Get<ScriptObject*>(u"m_AICommand") = c, p.Get<uint8_t>(u"m_Status") = uint8_t(c ? 1 + Pick(2) : Pick(5));
                            p.Get<bool>(u"m_ReferenceCountingEnabled") = c && As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
                        }
                        else if (v.structure->id == m_program.Find(u"Core.Object.Vector") && Pick(2))
                            As<Native::Vector>(set(one, name.c_str())) = Pick(3) ? here : at;
                        break;
                    case VariableType::Object: // what it asked for
                        if (behaves && Pick(3) && (name == u"m_PosRequest" || name == u"m_PositionRequest" || name == u"m_RequestPathFinding" || name == u"m_RequestToEnemy"))
                        {
                            const bool weapon = cls == u"SHGameAI.SHAIBehaviourFindWeapon" && Pick(2);
                            ScriptObject& asked = *usual(name == u"m_RequestToEnemy" ? u"SHGameAI.SHAIServiceRequestCloseCombatStart" : weapon ? u"SHGameAI.SHAIReqWeaponPosition" : u"SHGameAI.AIReqSpecificPosition");
                            As<uint8_t>(set(asked, u"m_Status")) = uint8_t(Pick(3));
                            if (name != u"m_RequestToEnemy")
                            {
                                ScriptObject& path = *usual(u"SHGameAI.AIPath");
                                As<Native::Vector>(set(path, u"m_Destination")) = Pick(2) ? here : at;
                                As<ScriptObject*>(set(asked, u"m_Path")) = &path;
                            }
                            if (weapon)
                                As<ScriptObject*>(set(asked, u"m_ChosenTarget")) = pick(things), As<uint8_t>(set(asked, u"m_DesiredInteraction")) = uint8_t(Pick(6));
                            As<ScriptObject*>(set(one, name.c_str())) = &asked;
                        }
                        break;
                    default: break;
                    }
                }
            if ((cls == u"SHGameAI.SHAIBehaviourScreamerDefend" || cls == u"SHGameAI.SHAIBehaviourGeneralDefend") && Pick(8))
            {
                ScriptObject& ways = *usual(u"SHGameAI.UtilArrayOfVectors");
                ScriptArray& all = As<ScriptArray>(set(ways, u"m_Array"));
                Native::ResizeArray(*Native::VariableOf(m_machine, *ways.type, u"m_Array").element, all, int32_t(Pick(5)));
                for (int32_t i = 0; i < all.count; i++)
                    reinterpret_cast<Native::Vector*>(all.data)[i] = way();
                known.emplace_back(u"AI_GeneralDodges", &ways);
            }
            if (cls == u"SHGameAI.SHAIBehaviourTakeOut" && Pick(4))
            {
                ScriptObject& asks = *usual(u"SHGameAI.SHAIGlobalRequest");
                As<ScriptObject*>(set(asks, u"m_Requester")) = enemy;
                (&As<ScriptObject*>(set(body, u"m_PawnStateData")))[10] = pick(things);
                known.emplace_back(u"AI_MemTag_TakeHimOutOfHidespot", &asks);
            }
            return &one;
        }
        std::string m_other_kind;

        // What a mind wants of the player's body, and what goes on there
        void VaryBody(const auto& set, const auto& put, ScriptObject& service, ScriptObject& layer, ScriptObject& bridge, ScriptObject& body, const std::vector<ScriptObject*>& agents, std::vector<std::pair<const char16_t*, ScriptObject*>>& known)
        {
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto usual = [&](const char16_t* name) -> ScriptObject* {
                for (ScriptObject* o : m_defaults)
                    if (m_world.IsClassDefault(*o) && o->type->id == kind(name) && m_to_guest.contains(o))
                        return m_machine.Use(o);
                throw std::runtime_error("a class without its usual object");
            };
            const auto one_of = [&](const char16_t* name) -> ScriptObject* {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : m_live[kind(name)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        all.push_back(m_machine.Use(o));
                return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
            };
            const auto agent = [&]() -> ScriptObject* { return agents.empty() ? nullptr : agents[Pick(uint32_t(agents.size()))]; };
            const auto part = [&] { return float(Pick(2001)) * 0.001f - 1.0f; };
            const auto unit = [&] {
                Native::Vector v{ part(), part(), part() * 0.3f };
                v.Normalize(1.0e-8f);
                return v;
            };
            ScriptObject &memory = *Native::ServiceOf(m_machine, layer, u"Memory"), &now = *Native::ServiceOf(m_machine, layer, u"State"), &input = *Native::ServiceOf(m_machine, layer, u"Input");
            ScriptObject *const command = usual(u"OurGameAI.AIRequestCommand"), *const anim = usual(u"OurGameAI.AIRequestAnim"), *const both = usual(u"SHGameAI.SHAIUtilRequestActionProxy"), *const orders = usual(u"SHGameAI.SHAICommandAttack");
            ScriptObject *const blow = usual(u"SHGame.PawnActionAttackStandard"), *const dodge = usual(u"SHGame.PawnActionDodge"), *const damage = usual(u"SHGame.PawnActionDamage"), *const other = usual(u"SHGame.PawnActionMove");

            const auto own = [&](const char16_t* name) -> ScriptObject& {
                ScriptObject& o = *in(service, name);
                As<ScriptObject*>(set(o, u"m_KeyOwner")) = Pick(2) ? &service : nullptr;
                return o;
            };
            for (const char16_t* name : { u"m_DirHands", u"m_DirHead", u"m_DirBody", u"m_Position", u"m_PosHead", u"m_PosHands", u"m_PosBody" })
            {
                ScriptObject& o = own(name);
                const bool place = std::u16string_view(name).starts_with(u"m_Pos");
                for (const char16_t* what : { u"m_Act", u"m_Req" })
                    if (place)
                    {
                        const Native::Vector here = Native::Field<Native::Vector>(m_machine, body, u"Location");
                        As<Native::Vector>(set(o, what)) = { here.x + part() * 100.0f, here.y + part() * 100.0f, here.z + 60.0f };
                    }
                    else
                        As<Native::Vector>(set(o, what)) = unit();
            }
            {
                ScriptObject& o = own(u"m_Velocity");
                for (const char16_t* what : { u"m_Act", u"m_Req" })
                    As<Native::Vector>(set(o, what)) = Pick(5) == 0 ? Native::Vector{} : Native::Vector{ part() * 400.0f, part() * 400.0f, part() * 60.0f };
            }
            for (const char16_t* name : { u"m_Strafing", u"m_Running", u"m_InCombat", u"m_Blocking", u"m_CameraZooming", u"m_CameraReverting", u"m_Aiming" })
            {
                ScriptObject& o = own(name);
                As<bool>(set(o, u"m_Act")) = Pick(2), As<bool>(set(o, u"m_Req")) = Pick(2);
            }
            // Requests: most have a command that is over or none, as for others something new begins
            for (const char16_t* name : { u"m_AnimHands", u"m_AnimHead", u"m_AnimBody", u"m_Speech", u"m_AnimInjury" })
            {
                ScriptObject& o = own(name);
                const auto one = [&]() -> ScriptObject* { return Pick(3) ? nullptr : Pick(2) ? anim : command; };
                As<ScriptObject*>(set(o, u"m_Act")) = one(), As<ScriptObject*>(set(o, u"m_Req")) = one();
            }
            put(service, u"m_SpecialRequests", Pick(4) ? std::vector<ScriptObject*>{} : std::vector<ScriptObject*>{ Pick(2) ? anim : command });
            for (ScriptObject* o : { command, anim })
                As<uint8_t>(set(*o, u"m_Status")) = uint8_t(Pick(4)), As<bool>(set(*o, u"m_Interruptible")) = Pick(2);
            {
                const Native::Members place(m_machine, *Native::VariableOf(m_machine, *command->type, u"m_Command").structure, set(*command, u"m_Command"));
                ScriptObject* const what = Pick(3) ? orders : nullptr;
                place.Get<ScriptObject*>(u"m_AICommand") = what, place.Get<uint8_t>(u"m_Status") = uint8_t(Pick(5));
                As<uint8_t>(set(*orders, u"m_Status")) = uint8_t(Pick(6) ? 3 + Pick(2) : Pick(3)), As<int32_t>(set(*orders, u"m_ReferencersNumber")) = 3;
                place.Get<bool>(u"m_ReferenceCountingEnabled") = As<bool>(set(*orders, u"m_ReferenceCountingEnabled")) = Pick(2);
            }

            // What the person does
            for (ScriptObject* o : { blow, dodge, damage, other })
                As<int32_t>(set(*o, u"m_Status")) = int32_t(Pick(3) ? 2 : Pick(5));
            As<uint8_t>(set(*blow, u"m_Type")) = uint8_t(Pick(4) ? 1 : Pick(3)), As<bool>(set(*blow, u"m_SwingPhase")) = Pick(2), As<bool>(set(*blow, u"m_IsBeingProcessed")) = Pick(2);
            As<int32_t>(set(*blow, u"m_ChainCounter")) = int32_t(Pick(6)), As<bool>(set(*dodge, u"bDodgeRequest")) = Pick(4) != 0;
            {
                ScriptArray& ways = As<ScriptArray>(set(*dodge, u"DodgeRequestOffsets"));
                Native::ResizeArray(*Native::VariableOf(m_machine, *dodge->type, u"DodgeRequestOffsets").element, ways, int32_t(Pick(4)));
                for (int32_t i = 0; i < ways.count; i++)
                    reinterpret_cast<Native::Vector*>(ways.data)[i] = unit();
            }
            As<ScriptObject*>(set(*both, u"m_AIRequest")) = Pick(3) ? command : anim, As<ScriptObject*>(set(*both, u"m_PawnAction")) = std::array{ blow, blow, dodge, damage, other }[Pick(5)];
            As<uint8_t>(set(*both, u"m_ActionStatusInLastTick")) = uint8_t(Pick(3)), As<float>(set(*both, u"m_ExecutionTime")) = Pick(2) ? 1.0e9f : 0.0f;
            put(service, u"m_Proxies", Pick(4) ? std::vector<ScriptObject*>{ both } : std::vector<ScriptObject*>{});
            As<ScriptObject*>(set(service, u"m_LastAttackAction")) = Pick(4) ? blow : nullptr;
            for (const char16_t* name : { u"m_AttackInProgress", u"m_DamageInProgress" })
                As<ScriptObject*>(set(service, name)) = Pick(4) ? nullptr : agent();
            for (const char16_t* name : { u"m_ResetMovementZAxisRequired", u"m_MeleeTargetRecalculationDesired", u"m_AimDispersionEnabled" })
                As<bool>(set(service, name)) = Pick(3) != 0;
            for (const char16_t* name : { u"m_AttackControl", u"m_DefaultAttackDirection" })
                As<uint8_t>(set(service, name)) = uint8_t(Pick(3));
            for (const char16_t* name : { u"m_MaxTargetAngleMelee", u"m_MaxTargetAngleMeleeFinishing" })
                As<float>(set(service, name)) = Pick(2) ? 180.0f : 20.0f + float(Pick(100));
            for (const char16_t* name : { u"m_TargetDistanceMelee", u"m_TargetDistanceMeleeFinishing" })
                As<float>(set(service, name)) = Pick(2) ? 5000.0f : 150.0f;

            // Where the player looks and goes
            const Native::Vector ahead = unit();
            Native::Vector at = Native::Field<Native::Vector>(m_machine, body, u"Location");
            if (ScriptObject* const seen = agent(); seen && Pick(4))
                if (ScriptObject* const who = in(*seen, u"m_WrappedObject"); who && who != &body)
                    at = Native::Field<Native::Vector>(m_machine, *who, u"Location");
            const float away = 100.0f + float(Pick(400));
            As<Native::Vector>(set(input, u"m_CameraRotation")) = ahead, As<Native::Vector>(set(input, u"m_CameraPosition")) = { at.x - ahead.x * away + part() * 40.0f, at.y - ahead.y * away + part() * 40.0f, at.z - ahead.z * away };
            As<Native::Vector>(set(input, u"m_InputMoveLocal")) = Pick(3) ? unit() : Native::Vector{}, As<Native::Vector>(set(input, u"m_InputMoveGlobal")) = Pick(5) ? unit() : Native::Vector{};
            As<Native::Vector>(set(body, u"AimDirection")) = unit(), As<float>(set(bridge, u"m_DeltaTime")) = 0.005f * float(Pick(12));
            const Native::Vector on_screen = unit();
            As<Native::Vector>(set(service, u"m_OnScreenAimingPoint")) = { 100.0f * on_screen.x, 100.0f * on_screen.y, 100.0f * on_screen.z };
            As<float>(set(service, u"m_SnapSpeed")) = Pick(3) ? float(Pick(2000)) : 0.0f, As<ScriptObject*>(set(service, u"m_CurrentlySnapped")) = Pick(2) ? nullptr : agent();
            As<std::array<uint32_t, 2>>(set(body, u"m_PawnState"))[1] = Pick(8);
            for (const char16_t* name : { u"m_KnockedDown", u"m_InStrafeMode", u"m_FireWeaponReady" })
                As<bool>(set(now, name)) = Pick(3) == 0;
            As<ScriptObject*>(set(now, u"m_Me")) = agent();
            {
                std::vector<ScriptObject*> enemies;
                for (ScriptObject* o : agents)
                    if (ScriptObject* const who = in(*o, u"m_WrappedObject"); who && who != &body && Pick(4))
                        enemies.push_back(o);
                put(memory, u"m_MyEnemies", enemies);
            }
            if (ScriptObject* const player = in(bridge, u"m_Controller"))
            {
                As<uint8_t>(set(*player, u"bRun")) = uint8_t(Pick(2)), As<uint8_t>(set(*player, u"bIgnoreMoveInput")) = uint8_t(Pick(4) == 0), As<bool>(set(*player, u"bPressedJump")) = Pick(2);
                if (Pick(8)) // it asks the drawing where a place is on the screen
                    As<ScriptObject*>(set(*player, u"m_Crosshair")) = nullptr;
                if (ScriptObject* const camera = in(*player, u"PlayerCamera"))
                    if (ScriptObject* const mode = Pick(4) ? one_of(u"SHGame.CameraModeReverse") : nullptr)
                        As<ScriptObject*>(set(*camera, u"ActiveCameraMode")) = mode;
            }
            As<ScriptObject*>(set(body, u"WaterVolume")) = Pick(3) ? nullptr : one_of(u"SHGame.SHWaterVolume"), As<float>(set(body, u"WaterVolumeSinkRatio")) = float(Pick(101)) * 0.01f;
            ScriptObject* const number = one_of(u"SHGameAI.SHAIHolderFloat");
            if (number)
                As<float>(set(*number, u"m_Value")) = 0.25f * float(Pick(5));
            if (Pick(2) && number)
                known.push_back({ u"TargetingOn", number });
            if (Pick(3) == 0 && number)
                known.push_back({ Pick(2) ? u"AI_MaximalRelativeSpeed" : u"LimitMaximalRelativeSpeed", number });
            if (Pick(3) == 0 && number)
                known.push_back({ u"AI_StaminaUnlimitedDisabled", number });
            if (ScriptObject* const held = Pick(3) ? nullptr : agent())
                known.push_back({ u"Locked", held });
        }

        // A command for the player's body, with something for it to use. `which`: its class in SHGameAI, or an offer of a thing in the level
        static constexpr const char16_t* kDeeds[] = { u"Attack", u"Equip", u"Block", u"PeekDoor", u"BodyAnim", u"Interact", u"SetCamera", u"Dodge", u"PawnAction", u"TurnAnimated", u"Damage", u"BlendStart", u"ScriptedInput",
            u"InformAboutActionStatus", u"Vibrate", u"ShaderValue", u"Gesture", u"Speech", u"Progress", u"CloseCombatStart", u"TriggerKismetEvent", u"PickUp", u"Wait", u"SpawnActor" };

        // What the ways to do something with a thing need: an SHGame.SHInteraction
        struct OwnUser // the original has a pointer to an element of a list there
        {
            ScriptObject *data = nullptr, *part = nullptr;
            int32_t which = 0;
        } m_own;
        bool m_anybody = false; // whether the code for minds other than the player's is asked
        // Or the code of a kind of monster. Their services have nothing that the player's has not, so that his stands for them.
        struct MonsterKind
        {
            const char16_t* service;
            uint32_t does;
        };
        static constexpr MonsterKind kMonsters[] = { { u"SHGameAI.SHAIServiceResourcesBogeyman", 0x82CE6DF0 }, { u"SHGameAI.SHAIServiceResourcesFlirt", 0x82CE7138 }, { u"SHGameAI.SHAIServiceResourcesMiner", 0x82CE7378 },
            { u"SHGameAI.SHAIServiceResourcesNapier", 0x82CE7BD0 }, { u"SHGameAI.SHAIServiceResourcesPrisoner", 0x82CED578 }, { u"SHGameAI.SHAIServiceResourcesScreamer", 0x82CED800 }, { u"SHGameAI.SHAIServiceResourcesShadowDoll", 0x82CEDEE8 } };
        const MonsterKind* m_monster = nullptr;
        ScriptObject* VaryDeed(const std::u16string& which, const auto& set, const auto& put, ScriptObject& service, ScriptObject& layer, ScriptObject& body, const std::vector<ScriptObject*>& agents, std::vector<std::pair<const char16_t*, ScriptObject*>>& known, ScriptObject*& offer)
        {
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, kind(cls)); };
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto usual = [&](const std::u16string& name) -> ScriptObject* {
                for (ScriptObject* o : m_defaults)
                    if (m_world.IsClassDefault(*o) && o->type->id == kind(name.c_str()) && m_to_guest.contains(o))
                        return m_machine.Use(o);
                throw std::runtime_error("a class without its usual object: " + Plain(name));
            };
            const auto one_of = [&](const char16_t* name) -> ScriptObject* {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : m_live[kind(name)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        all.push_back(m_machine.Use(o));
                return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
            };
            const auto any = [&](const char16_t* name) { ScriptObject* const o = Pick(8) ? one_of(name) : nullptr; return o ? o : usual(name); }; // of a class whose usual object can stand for one
            const auto number = [&] { return float(Pick(2001)) * 0.01f - 5.0f; };
            const auto names = [&](ScriptObject& o) { // every variable of a kind that needs no care
                for (const Native::ObjectType* type = o.type; type && type->id != kind(u"Core.Object") && !m_program.IsA(kind(u"OurGameAI.AICommandSimple"), type->id); type = type->parent)
                    for (const ObjectVariable& v : type->variables)
                    {
                        if (v.count != 1)
                            continue;
                        const std::u16string name = m_world.Names().Text(v.name.index);
                        switch (v.type)
                        {
                        case Native::VariableType::Name: As<Native::ScriptName>(set(o, name.c_str())) = Pick(4) ? m_machine.NameFrom(std::array{ u"Start", u"FinishContest", u"Drop", u"Reload" }[Pick(4)]) : Native::ScriptName(); break;
                        case Native::VariableType::Bool: Native::Members(m_machine, *o.type, set(o, name.c_str()) - v.offset).Get<bool>(name.c_str()) = Pick(2); break;
                        case Native::VariableType::Float: As<float>(set(o, name.c_str())) = number(); break;
                        case Native::VariableType::Int: As<int32_t>(set(o, name.c_str())) = int32_t(Pick(4)); break;
                        case Native::VariableType::Byte: As<uint8_t>(set(o, name.c_str())) = uint8_t(Pick(6)); break;
                        default: break;
                        }
                    }
            };
            ScriptObject &now = *Native::ServiceOf(m_machine, layer, u"State"), &memory = *Native::ServiceOf(m_machine, layer, u"Memory");
            // People besides the player: the usual objects of agents stand for whoever there is
            std::vector<ScriptObject*> people;
            for (ScriptObject* o : m_live[kind(u"SHGame.SHPawn")])
                if (m_to_guest.contains(o) && !o->is_template)
                    people.push_back(m_machine.Use(o));
            ScriptObject *const somebody = usual(u"SHGameAI.AIAgentPawn"), *const something = usual(u"SHGameAI.AIAgentActor");
            As<ScriptObject*>(set(*somebody, u"m_WrappedObject")) = Pick(3) || people.empty() ? one_of(u"Engine.Pawn") : people[Pick(uint32_t(people.size()))];
            As<ScriptObject*>(set(*something, u"m_WrappedObject")) = one_of(std::array{ u"SHGame.Door", u"SHGame.ActionPoint2", u"SHGame.SHPickup", u"Engine.SkeletalMeshActor", u"Engine.StaticMeshActor" }[Pick(5)]);
            const auto agent = [&]() -> ScriptObject* { return !agents.empty() && Pick(3) == 0 ? agents[Pick(uint32_t(agents.size()))] : Pick(2) ? somebody : something; };

            // What they have
            std::vector<ScriptObject*> items;
            for (const char16_t* name : { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Ammo", u"SHGame.SHInventory_Gadget", u"SHGame.SHInventory_Weapon" })
                for (ScriptObject* o : { usual(name), one_of(name) })
                    if (o && std::ranges::find(items, o) == items.end())
                        items.push_back(o);
            std::vector<ScriptObject*> weapons;
            for (ScriptObject* o : items)
            {
                As<ScriptObject*>(set(*o, u"m_Definition")) = one_of(u"SHGame.SHInventoryDef"), As<bool>(set(*o, u"m_InHolster")) = Pick(2);
                if (is(*o, u"SHGame.SHInventory_Weapon"))
                {
                    weapons.push_back(o);
                    ScriptObject* const spec = one_of(u"SHGame.SHInventoryDef_WeaponSpec");
                    As<ScriptObject*>(set(*o, u"m_WeaponSpec")) = spec, As<int32_t>(set(*o, u"m_Ammo")) = int32_t(Pick(5)) - 1;
                    if (spec)
                    {
                        ScriptObject* const definition = Native::Inside(m_machine, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition");
                        if (definition)
                        {
                            const Native::Members fire(m_machine, *Native::VariableOf(m_machine, *definition->type, u"m_XFire").structure, set(*m_machine.Use(definition), u"m_XFire"));
                            fire.Get<bool>(u"m_Allowed") = Pick(2), fire.Get<int32_t>(u"m_Range") = Pick(3) ? 5000 : 100;
                        }
                    }
                }
                else if (is(*o, u"SHGame.SHInventory_Ammo"))
                    As<ScriptObject*>(set(*o, u"m_AmmoDef")) = one_of(u"SHGame.SHInventoryDef_Ammo");
            }
            if (ScriptObject* const bag = in(body, u"m_InventoryManager"))
            {
                const ObjectVariable& v = Native::VariableOf(m_machine, *bag->type, u"m_Slots");
                ScriptArray& slots = As<ScriptArray>(set(*bag, u"m_Slots"));
                Native::ResizeArray(*v.element, slots, int32_t(Pick(6)));
                for (int32_t i = 0; i < slots.count; i++)
                {
                    const Native::Members slot(m_machine, *v.element->structure, slots.data + size_t(i) * v.element->element_size);
                    slot.Get<ScriptObject*>(u"m_Item") = items[Pick(uint32_t(items.size()))], slot.Get<int32_t>(u"m_Amount") = int32_t(Pick(9));
                }
            }
            const auto thing = [&]() -> ScriptObject* { return Pick(5) == 0 ? nullptr : weapons[Pick(uint32_t(weapons.size()))]; };
            if (ScriptObject* const hands = in(body, u"m_InventoryController"))
            {
                const ObjectVariable& v = Native::VariableOf(m_machine, *hands->type, u"m_AttachPoints");
                ScriptArray& points = As<ScriptArray>(set(*hands, u"m_AttachPoints"));
                if (points.count > 0)
                    Native::Members(m_machine, *v.element->structure, points.data).Get<ScriptObject*>(u"m_Weapon") = thing();
            }
            As<std::array<uint32_t, 2>>(set(body, u"m_PawnState")) = { 0, Pick(2) ? Pick(1u << 30) & Pick(1u << 30) : Pick(2) ? 1u : 0u };
            ScriptObject** const data = reinterpret_cast<ScriptObject**>(set(body, u"m_PawnStateData"));
            data[5] = thing(), data[10] = Pick(2) ? any(u"SHGame.ActionPoint2_Trajectory") : any(u"SHGame.ActionPointMoveOnTrajectory");

            // Whom the player aims at
            for (const char16_t* name : { u"m_AutoTargetedEntities", u"m_AutoTargetedEntitiesFinishing", u"m_AutoTargetedEntitiesBlock", u"m_AutoTargetedEntitiesFireAndThrow", u"m_AutoTargetedEntitiesBlindFireAndThrow" })
                if (Pick(4))
                    As<ScriptObject*>(set(service, name)) = nullptr;
            for (const char16_t* name : { u"m_MaxTargetAngleMelee", u"m_MaxTargetAngleMeleeFinishing", u"m_MaxTargetAngleBlock", u"m_MaxTargetAngleThrow", u"m_MaxTargetAngleFire", u"m_MaxTargetAngleBlindFire" })
                As<float>(set(service, name)) = Pick(3) ? 180.0f : 20.0f + float(Pick(100));
            for (const char16_t* name : { u"m_TargetDistanceMelee", u"m_TargetDistanceMeleeFinishing", u"m_TargetDistanceBlock", u"m_TargetDistanceThrow" })
                As<float>(set(service, name)) = Pick(4) ? 1000.0f : 200.0f;
            for (const char16_t* name : { u"m_AttackControl", u"m_DefaultAttackDirection", u"m_BlockControl", u"m_DefaultBlockDirection", u"m_AttackControlFire", u"m_DefaultAttackDirectionFire" })
                As<uint8_t>(set(service, name)) = uint8_t(Pick(3));
            const Native::Vector here = Native::Field<Native::Vector>(m_machine, body, u"Location");
            const float away = Pick(4) ? 1000.0f : 100.0f;
            const auto near_here = [&] { return Native::Vector{ here.x + number() * 0.06f * away, here.y + number() * 0.06f * away, here.z + number() * 4.0f }; };
            As<Native::Vector>(set(service, u"m_AimingTarget")) = near_here();
            if (Pick(3) == 0)
                known.push_back({ u"Locked", agent() });
            for (const char16_t* name : { u"m_DropOfCurrentItemRequired", u"m_InCombat" })
                As<bool>(set(now, name)) = Pick(2);
            As<ScriptObject*>(set(now, u"m_CurrentItem")) = thing(), As<ScriptObject*>(set(memory, u"m_PriorityEnemy")) = Pick(4) ? agent() : nullptr;
            As<ScriptObject*>(set(now, u"m_DoorPeeked")) = something, As<ScriptObject*>(set(now, u"m_ActionPoint")) = Pick(5) ? something : nullptr;
            As<bool>(set(body, u"m_DebugDrawDirs")) = false;

            const auto own_place = [&]() -> std::tuple<ScriptObject*, ScriptObject*, int32_t> { // where an action of its own kind is done
                ScriptObject *const part = usual(u"SHGame.ActionPoint2Component_CustomAction"), *const place = usual(u"SHGame.ActionPoint2"); // the saves have none in their levels
                As<ScriptObject*>(set(*part, u"m_Owner")) = place, As<int32_t>(set(*place, u"m_ActiveCompIndex")) = 1;
                put(*place, u"m_CompList", std::vector<ScriptObject*>{ nullptr, part });
                const ObjectVariable& v = Native::VariableOf(m_machine, *part->type, u"m_AllowedUsers");
                ScriptArray& all = As<ScriptArray>(set(*part, u"m_AllowedUsers"));
                if (all.count == 0)
                    Native::ResizeArray(*v.element, all, 1);
                const int32_t which = int32_t(Pick(uint32_t(all.count)));
                const Native::Members user(m_machine, *v.element->structure, all.data + size_t(which) * v.element->element_size);
                for (const char16_t* name : { u"m_AnimEntry", u"m_AnimAction", u"m_AnimLeave" })
                    user.Get<Native::ScriptName>(name) = m_machine.NameFrom(std::array{ u"Start", u"Drop", u"Reload" }[Pick(3)]);
                user.Get<bool>(u"m_CollideWithActors") = Pick(2), user.Get<bool>(u"m_CollideWithWorld") = Pick(2), user.Get<float>(u"m_CollCylinderRadius") = number(), user.Get<float>(u"m_CollCylinderHeight") = number();
                user.Get<uint8_t>(u"m_PawnType") = Pick(8) ? Native::Field<uint8_t>(m_machine, body, u"m_PawnType") : uint8_t(9);
                return { place, part, which };
            };
            ScriptObject& command = *usual(u"SHGameAI.SHAICommand" + (which == u"an offer" ? std::u16string(Pick(2) ? u"PickUp" : u"Interact") : which));
            names(command);
            const auto others = [&] { put(command, u"m_OtherActors", std::vector<ScriptObject*>{ somebody, something, nullptr }); };
            const auto choose = [&](const char16_t* name, std::initializer_list<const char16_t*> all) { As<Native::ScriptName>(set(command, name)) = m_machine.NameFrom(all.begin()[Pick(uint32_t(all.size()))]); };
            if (which == u"Attack" || which == u"Block" || which == u"TurnAnimated" || which == u"InformAboutActionStatus")
                As<ScriptObject*>(set(command, u"m_Target")) = agent();
            if (which == u"Equip")
                As<std::u16string>(set(command, u"m_ItemName")) = std::array{ u"DefaultFireWeaponIdentifier", u"DefaultMeleeWeaponIdentifier", u"DefaultWeaponIdentifier", u"DefaultGadgetIdentifier", u"", u"Axe" }[Pick(6)];
            else if (which == u"BodyAnim")
                choose(u"m_AnimID", { u"CombatStart", u"LocomotionStyleCombat", u"ClosePeekedDoor", u"OpenPeekedDoor", u"LeaveTrajectoryEnd", u"LeaveTrajectoryStart", u"GadgetUse", u"RideStop", u"Unequip", u"CameraZoomIn", u"CameraZoomOut", u"TargetAtEnemy", u"EndRetargeting", u"TargetAtEnemyBlock", u"LeftRetarget", u"RightRetarget",
                    u"BlockEnemy", u"ClearTargetedEnemy", u"SlideStart", u"RunStart", u"RunStop", u"ShowHolsteredItems", u"HideHolsteredItems", u"RunInputStop", u"LocomotionStyleNormal", u"LocomotionStyleStrafe", u"LocomotionStyleScaredNormal", u"LocomotionStyleScaredDown", u"LocomotionStyleBlock", u"Drop", u"StunStart",
                    u"BlockStop", u"StunStop", u"ScriptedInputStop", u"ExternalControlStart", u"ExternalControlStop", u"CombatStop", u"StrafeStart", u"StrafeStop", u"CloseCombatEndWinner", u"CloseCombatEndLooser", u"FlashlightXOn", u"FlashlightXOff", u"ToggleFlashLight", u"Reload", u"LeaveCurrentAP", u"BeingTakenOut",
                    u"CombatStarted", u"CombatEnded", u"SomethingElse" });
            else if (which == u"SetCamera")
                As<ScriptObject*>(set(command, u"m_Mode")) = Native::Persons::ClassObject(m_machine, kind(u"SHGame.CameraModeReverse"));
            else if (which == u"PawnAction")
            {
                ScriptObject* const action = usual(std::array{ u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionSocketData", u"SHGame.PawnActionTurn", u"SHGame.PawnActionDrop" }[Pick(4)]);
                As<ScriptObject*>(set(command, u"m_PawnAction")) = action;
                if (is(*action, u"SHGame.PawnActionAttack"))
                    As<Native::Vector>(set(*action, u"m_TargetPosition")) = Pick(2) ? near_here() : Native::Vector{};
            }
            else if (which == u"Damage")
            {
                ScriptObject* const info = usual(u"SHGameAI.SHAIDamageInfo");
                As<ScriptObject*>(set(command, u"m_DamageInfo")) = info;
                const Native::Members hurt(m_machine, *Native::VariableOf(m_machine, *info->type, u"m_PawnDamageInfo").structure, set(*info, u"m_PawnDamageInfo"));
                hurt.Get<int32_t>(u"m_Reaction") = int32_t(Pick(5)), hurt.Get<ScriptObject*>(u"m_DamageType") = Native::Persons::ClassObject(m_machine, kind(u"Engine.DamageType"));
            }
            else if (which == u"BlendStart")
                others();
            else if (which == u"ScriptedInput")
            {
                others();
                ScriptObject* const set_of_animations = one_of(u"Engine.AnimSet");
                put(command, u"m_AnimSets", std::vector<ScriptObject*>{ set_of_animations, nullptr, set_of_animations });
                const Native::Members how(m_machine, *Native::VariableOf(m_machine, *command.type, u"m_AnimationInfo").structure, set(command, u"m_AnimationInfo"));
                how.Get<Native::ScriptName>(u"m_Animation") = m_machine.NameFrom(u"Drop"), how.Get<Native::ScriptName>(u"m_AnimationIdle") = m_machine.NameFrom(u"Reload");
                how.Get<float>(u"m_AnimationBlendTime") = number(), how.Get<float>(u"m_AnimationEndDelta") = number(), how.Get<float>(u"m_AnimationIdleBlendTime") = number();
            }
            else if (which == u"SpawnActor")
            {
                ScriptObject* const like = m_world.Find(u"MonsterArchetype_ShadowDoll.DollA.Default");
                As<ScriptObject*>(set(command, u"m_ActorClass")) = Native::Persons::ClassObject(m_machine, Pick(4) && like ? like->type->id : kind(Pick(3) ? u"Engine.CameraActor" : u"Engine.Keypoint"));
                ScriptObject& order = *usual(u"OurGameAI.AIRequestCommand"); // the original makes the command of a new one empty again after it has copied this
                const Native::Members place(m_machine, *Native::VariableOf(m_machine, *order.type, u"m_Command").structure, set(order, u"m_Command"));
                place.Get<ScriptObject*>(u"m_AICommand") = nullptr, place.Get<uint8_t>(u"m_Status") = 0, place.Get<bool>(u"m_ReferenceCountingEnabled") = false;
                for (const char16_t* name : { u"m_SetEnemyRequired", u"m_LinkHealthRequired" })
                    As<bool>(set(command, name)) = Pick(2);
                As<bool>(set(command, u"m_OnlyTeleportRequired")) = Pick(4) == 0;
                choose(u"m_MemoryTag", { u"Drop", u"Drop", u"None" }), choose(u"m_SpawnPointsMemoryTag", { u"SpawnPoints", u"Drop" });
                put(memory, u"m_MyEnemies", Pick(2) ? std::vector<ScriptObject*>{ agent() } : std::vector<ScriptObject*>{ somebody, agent() });
                if (Pick(3))
                {
                    ScriptObject* const places = usual(u"SHGameAI.UtilArrayOfAgents");
                    std::vector<ScriptObject*> all(Pick(6));
                    for (ScriptObject*& one : all)
                        one = agent();
                    put(*places, u"m_Array", all), known.push_back({ u"SpawnPoints", places });
                }
                if (Pick(4))
                    known.push_back({ u"Drop", agent() });
            }
            else if (which == u"ShaderValue")
                choose(u"m_ID", { u"ShadeCloseToMe", u"Drop" });
            else if (which == u"Gesture")
                As<ScriptObject*>(set(command, u"m_AnimSet")) = Pick(2) ? one_of(u"Engine.AnimSet") : nullptr;
            else if (which == u"Progress")
                others(), As<ScriptObject*>(set(command, u"m_Instigator")) = Pick(3) ? something : nullptr;
            else if (which == u"CloseCombatStart")
                As<ScriptObject*>(set(command, u"m_Enemy")) = agent();
            else if (which == u"Vibrate")
                As<ScriptObject*>(set(command, u"m_WaveForm")) = Pick(2) ? one_of(u"Engine.ForceFeedbackWaveform") : nullptr;
            if (which == u"InformAboutActionStatus" || which == u"Progress")
                if (ScriptObject* const step = Pick(4) ? one_of(which == u"Progress" ? u"SHGameAI.ScriptControl_ScriptedInputContest" : u"SHGameAI.ScriptControl_ScriptedInputBase") : nullptr)
                {
                    As<ScriptObject*>(set(*something, u"m_WrappedObject")) = step;
                    if (const ScriptArray& links = Native::Field<ScriptArray>(m_machine, *step, u"OutputLinks"); which != u"Progress" && links.count && Pick(4))
                        As<Native::ScriptName>(set(command, u"m_ActionName")) = m_machine.NameFrom(Native::InList(m_machine, *step, u"OutputLinks", links, int32_t(Pick(uint32_t(links.count)))).template Get<std::u16string>(u"LinkDesc"));
                }
            m_monster = (which == u"Attack" || which == u"BodyAnim" || which == u"Gesture") && Pick(3) == 0 ? &kMonsters[Pick(uint32_t(std::size(kMonsters)))] : nullptr;
            if (m_monster)
            {
                const auto known_to = [&](const char16_t* name, std::initializer_list<const char16_t*> bogeyman, std::initializer_list<const char16_t*> flirt, std::initializer_list<const char16_t*> miner, std::initializer_list<const char16_t*> screamer,
                                          std::initializer_list<const char16_t*> others_know) {
                    const ptrdiff_t at = m_monster - kMonsters;
                    choose(name, at == 0 ? bogeyman : at == 1 ? flirt : at == 2 ? miner : at == 5 ? screamer : others_know);
                };
                if (which == u"Attack")
                    known_to(u"m_Weapon", { u"BogeymanAttackNormal", u"BogeymanAttackSwing", u"BogeymanAttackShockWave", u"BogeymanAttackHeal", u"SomethingElse" },
                        { u"GeneralCloseAttack", u"GeneralMediumAttack", u"FlirtFarAttackRunAndKick", u"FlirtFarAttackFlipAndKick", u"FlirtFarAttackRunAndJumpOver", u"FlirtFarAttackFlipAndJumpOver", u"SomethingElse" },
                        { u"MinerCloseAttackFast", u"MinerCloseAttackSlow", u"GeneralFarAttack", u"MinerAttackFromTheRoof", u"SomethingElse" },
                        { u"ScreamerScream", u"ScreamerMediumAttackWithBite", u"ScreamerMediumAttack", u"ScreamerBite", u"ScreamerJump", u"SomethingElse" }, { u"GeneralCloseAttack", u"SomethingElse" });
                else if (which == u"Gesture")
                {
                    choose(u"m_AnimName", { u"GenericScaredAnimation", u"GenericLookAtEnemyAnimation", u"PrisonerGestureAfterAttack", u"SomethingElse" });
                    As<ScriptObject*>(set(command, u"m_Target")) = Pick(5) ? agent() : nullptr;
                }
                else
                    known_to(u"m_AnimID", { u"Stand" }, { u"Stand" }, { u"Stand", u"StandLow", u"Crouch", u"JumpUp", u"JumpDown", u"GetOffThePawnIAmStandingOn", u"SomethingElse" }, { u"GenericIdleAnimation", u"GenericLookAroundAnimation", u"SomethingElse" },
                        { u"CombatPose", u"NormalPose", u"ChargePose", u"Crouch", u"PrisonerGestureAfterAttack", u"ChangePose", u"SomethingElse" });
                if (Pick(2) && !people.empty())
                    As<ScriptObject*>(set(body, u"Base")) = people[Pick(uint32_t(people.size()))];
            }
            else if (which == u"BodyAnim" && Pick(12) == 0) // what is seldom drawn by chance
            {
                if (Pick(2))
                {
                    choose(u"m_AnimID", { u"LeaveCurrentAP" });
                    As<ScriptObject*>(set(*something, u"m_WrappedObject")) = std::get<0>(own_place()), As<ScriptObject*>(set(now, u"m_ActionPoint")) = something;
                }
                else
                {
                    ScriptObject* const asked = usual(u"SHGameAI.SHAIGlobalRequest");
                    choose(u"m_AnimID", { u"BeingTakenOut" }), known.push_back({ u"AI_MemTag_TakeMeOutOfHidespot", asked });
                    names(*asked), As<ScriptObject*>(set(*asked, u"m_TheChosenOne")) = agent();
                }
            }
            if (which == u"BodyAnim" && Pick(2))
                put(memory, u"m_MyEnemies", Pick(2) ? std::vector<ScriptObject*>{ somebody } : std::vector<ScriptObject*>{ somebody, something, somebody });
            if (which == u"Interact" || which == u"PickUp" || which == u"an offer")
            {
                ScriptObject* const interacts = usual(u"SHGameAI.AIAgentInteract");
                As<ScriptObject*>(set(command, u"m_Interaction")) = interacts, As<uint8_t>(set(*interacts, u"m_InteractionId")) = uint8_t(Pick(27));
                As<ScriptObject*>(set(*interacts, u"m_WrappedObject")) = one_of(std::array{ u"SHGame.Door", u"SHGame.ActionPoint2", u"SHGame.SHPickup", u"SHGame.SHPickupFactory", u"SHGame.EntityBase" }[Pick(5)]);
            }
            if (which == u"Interact" && m_engine.entities && Pick(5)) // near something that can be used
            {
                std::vector<ScriptObject*> things;
                const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *m_engine.entities, u"m_Interactions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* const one = m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[i]); one && m_to_guest.contains(one))
                        things.push_back(one);
                if (!things.empty())
                {
                    ScriptObject &one = *things[Pick(uint32_t(things.size()))], &interacts = *usual(u"SHGameAI.AIAgentInteract");
                    const Native::Vector there = Native::Field<Native::Vector>(m_machine, one, u"Location");
                    const Native::Vector stands{ there.x + number() * 10.0f, there.y + number() * 10.0f, there.z + 40.0f + number() * 5.0f };
                    As<Native::Vector>(set(body, u"Location")) = stands;
                    As<Native::Rotator>(set(body, u"Rotation")) = { 0, int32_t(std::atan2(there.y - stands.y, there.x - stands.x) * 10430.378f) + int32_t(Pick(8000)) - 4000, 0 };
                    As<ScriptObject*>(set(interacts, u"m_WrappedObject")) = &one;
                    const bool place = is(one, u"SHGame.ActionPoint2"), door = is(one, u"SHGame.Door");
                    As<uint8_t>(set(interacts, u"m_InteractionId")) = place ? std::array<uint8_t, 6>{ 1, 2, 5, 13, 14, 15 }[Pick(6)] : door ? uint8_t(8 + Pick(5)) : uint8_t(7);
                    if (is(one, u"SHGame.EntityBaseInteractions"))
                        As<bool>(set(one, u"m_IsEnabled")) = true, As<ScriptObject*>(set(one, u"m_CurrInteraction")) = nullptr;
                }
            }
            if (which != u"an offer")
                return &command;

            offer = usual(u"SHGame.SHInteraction"), m_own = {};
            const uint8_t id = std::array<uint8_t, 25>{ 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 7, 7, 8, 10, 11, 12, 13, 14, 15, 16, 17, 19, 21, 22, 26 }[Pick(25)];
            As<uint8_t>(set(*offer, u"m_ID")) = id, As<ScriptObject*>(set(*offer, u"m_Instigator")) = &body;
            const auto target_and_data = [&]() -> std::pair<ScriptObject*, ScriptObject*> {
                const auto about = [&](const char16_t* cls) {
                    ScriptObject* const o = usual(cls);
                    names(*o);
                    return o;
                };
                switch (id)
                {
                case 2: case 3: case 4: return { any(Pick(2) ? u"SHGame.ActionPoint2_HideSpot" : u"SHGame.Hidespot"), Pick(6) ? about(id == 2 ? u"SHGame.SHInteractionData_HidespotEnter" : id == 3 ? u"SHGame.SHInteractionData_HidespotLeave" : u"SHGame.SHInteractionData_HidespotTakeOut") : nullptr };
                case 5: return { any(Pick(2) ? u"SHGame.ActionPoint2_Trajectory" : u"SHGame.ActionPointMoveOnTrajectory"), Pick(6) ? about(u"SHGame.SHInteractionData_ActionPointUse") : nullptr };
                case 7: return { any(std::array{ u"SHGame.SHPickup", u"SHGame.SHPickupFactory", u"SHGame.SHPickupStack_Weapon" }[Pick(3)]), nullptr };
                case 1: return { any(Pick(3) ? u"SHGame.ActionPoint2" : u"SHGame.ActionPoint"), Pick(6) ? about(u"SHGame.SHInteractionData_ActionPointUse") : nullptr };
                case 14: return { any(u"SHGame.ActionPoint2"), Pick(6) ? about(u"SHGame.SHInteractionData_Examine") : nullptr };
                case 21: case 22:
                {
                    ScriptObject* const o = about(u"SHGame.SHInteractionData_CustomAction");
                    const auto [place, part, which] = own_place();
                    As<int32_t>(set(*o, u"m_Data")) = Native::NumberOfUser(1, which);
                    m_own = { o, part, which };
                    return { place, o };
                }
                default: return { any(u"SHGame.Door"), Pick(4) ? about(u"SHGame.SHInteractionData_DoorOpen") : nullptr };
                }
            };
            const auto [target, about] = target_and_data();
            As<ScriptObject*>(set(*offer, u"m_Target")) = target, As<ScriptObject*>(set(*offer, u"m_Data")) = about;
            // Lists for kinds of people have the player's, more often than not
            const uint8_t mine = Native::Field<uint8_t>(m_machine, body, u"m_PawnType");
            for (const char16_t* list : { u"m_DataHide", u"m_DataPull", u"m_UserData" })
                if (const auto v = target->type->by_name.find({ m_world.Names().Index(list), 0 }); v != target->type->by_name.end())
                {
                    ScriptArray& all = As<ScriptArray>(set(*target, list));
                    const ObjectVariable& element = *v->second->element;
                    Native::ResizeArray(element, all, 2);
                    for (int32_t i = 0; i < 2; i++)
                    {
                        const Native::Members user(m_machine, *element.structure, all.data + size_t(i) * element.element_size);
                        user.Get<uint8_t>(u"m_PawnType") = Pick(6) ? mine : uint8_t(mine + 1);
                        for (const ObjectVariable& v : element.structure->variables)
                            if (v.type == Native::VariableType::Name)
                                As<Native::ScriptName>(user.Data() + v.offset) = m_machine.NameFrom(std::array{ u"Start", u"Drop", u"Reload", u"BlockStop" }[Pick(4)]);
                    }
                }
            if (is(*target, u"SHGame.ActionPoint2"))
            {
                const Native::Members tweaks(m_machine, *Native::VariableOf(m_machine, *target->type, u"m_Tweaks").structure, set(*target, u"m_Tweaks"));
                tweaks.Get<bool>(u"m_Snap") = Pick(2), tweaks.Get<bool>(u"m_Teleport") = Pick(2), tweaks.Get<float>(u"m_ApproachSpeed") = number();
                put(*target, u"m_AnimAnimActors", std::vector<ScriptObject*>{ one_of(u"Engine.SkeletalMeshActor"), nullptr, &body });
            }
            if (is(*target, u"SHGame.ActionPoint2_HideSpot"))
                As<ScriptObject*>(set(*target, u"m_HiddenPawn")) = &body;
            ScriptObject* const places = usual(u"SHGame.SHInteractionExecDesc");
            const ObjectVariable& points = Native::VariableOf(m_machine, *places->type, u"m_Points");
            ScriptArray& starts = As<ScriptArray>(set(*places, u"m_Points"));
            Native::ResizeArray(*points.element, starts, int32_t(Pick(4)));
            for (int32_t i = 0; i < starts.count; i++)
            {
                const Native::Members start(m_machine, *points.element->structure, starts.data + size_t(i) * points.element->element_size);
                start.Get<Native::Vector>(u"m_Pos") = near_here(), start.Get<Native::Vector>(u"m_Dir") = near_here();
            }
            As<ScriptObject*>(set(*offer, u"m_ExecDesc")) = Pick(5) ? places : nullptr;
            ScriptObject* const asked = usual(u"SHGameAI.SHAIGlobalRequest");
            if (Pick(4))
                known.push_back({ u"AI_MemTag_TakeHimOutOfHidespot", asked });
            return &command;
        }

        // The marks in the levels between which characters walk
        std::vector<ScriptObject*> MarksToGoTo()
        {
            std::vector<ScriptObject*> marks;
            for (const char16_t* cls : { u"Engine.PathNode", u"SHGame.SHNavigationPoint" })
                for (ScriptObject* o : m_live[m_program.Find(cls)])
                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                        marks.push_back(o);
            return marks;
        }

        // One of a kind, of the engine's defaults or of the levels'
        ScriptObject* AnyOf(const char16_t* base)
        {
            const Native::DefinitionId wanted = m_program.Find(base);
            std::vector<ScriptObject*> all;
            for (const auto& [cls, objects] : m_live)
                if (m_program.IsA(cls, wanted) && (cls != wanted || objects.size() > 1))
                    for (ScriptObject* o : objects)
                        if (m_to_guest.contains(o))
                            all.push_back(o);
            if (all.empty())
                return nullptr;
            const Native::DefinitionId kind = all[Pick(uint32_t(all.size()))]->type->id; // each kind as often as it is there, and half of the time all the same
            std::vector<Native::DefinitionId> kinds;
            for (ScriptObject* o : all)
                if (std::ranges::find(kinds, o->type->id) == kinds.end())
                    kinds.push_back(o->type->id);
            const Native::DefinitionId chosen = Pick(2) ? kind : kinds[Pick(uint32_t(kinds.size()))];
            std::erase_if(all, [&](ScriptObject* o) { return o->type->id != chosen; });
            return m_machine.Use(all[Pick(uint32_t(all.size()))]);
        }

        void RunMindServices(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, kind(cls)); };
            const auto in = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            ScriptObject* mind = nullptr;
            for (ScriptObject* o : m_live[kind(u"OurGameAI.AIBrainWrapper")])
                if (o->type->id == kind(u"OurGameAI.AIBrainWrapper") && m_to_guest.contains(o) && !o->is_template && in(*m_machine.Use(o), u"m_Brain") && Folded(o->path).starts_with(u"transient."))
                    mind = o;
            if (!mind)
                return;
            GiveNames({ u"BogeymanAttackNormal", u"BogeymanAttackSwing", u"BogeymanAttackShockWave", u"BogeymanAttackHeal", u"GeneralCloseAttack", u"GeneralMediumAttack", u"GeneralFarAttack", u"FlirtFarAttackRunAndKick", u"FlirtFarAttackFlipAndKick", u"FlirtFarAttackRunAndJumpOver", u"FlirtFarAttackFlipAndJumpOver", u"MinerCloseAttackFast", u"MinerCloseAttackSlow", u"MinerAttackFromTheRoof", u"ScreamerScream", u"ScreamerMediumAttackWithBite", u"ScreamerMediumAttack", u"ScreamerBite", u"ScreamerJump", u"GenericScaredAnimation", u"GenericLookAtEnemyAnimation", u"PrisonerGestureAfterAttack", u"GenericIdleAnimation", u"GenericLookAroundAnimation", u"Stand", u"StandLow", u"Crouch", u"JumpUp", u"JumpDown", u"GetOffThePawnIAmStandingOn", u"CombatPose", u"NormalPose", u"ChargePose", u"ChangePose" });
            GiveNames({ u"LimitMaximalRelativeSpeed", u"Locked", u"AttackThrow", u"Combat", u"RightHand", u"ShadeClose", u"ShadeCloseToMe", u"SomethingElse", u"AI_ActualAttacker", u"ActualWeapon",
                u"input_MoveForward", u"input_MoveBackward", u"input_MoveLeft", u"input_MoveRight", u"input_LookUp", u"input_LookDown", u"input_LookLeft", u"input_LookRight" }); // which it makes the first time it asks
            {
                std::vector<std::u16string> names; // of the ways out of steps that wait for the player, which commands may have too
                for (ScriptObject* o : m_live[kind(u"SHGameAI.ScriptControl_ScriptedInputBase")])
                    if (m_to_guest.contains(o) && !o->is_template)
                        for (int32_t i = 0; i < Native::Field<ScriptArray>(m_machine, *m_machine.Use(o), u"OutputLinks").count; i++)
                            names.push_back(Native::InList(m_machine, *o, u"OutputLinks", Native::Field<ScriptArray>(m_machine, *o, u"OutputLinks"), i).template Get<std::u16string>(u"LinkDesc"));
                GiveNames(names);
            }
            ScriptObject& layer = *in(*mind, u"m_Services");
            ScriptObject *const memory = Native::ServiceOf(m_machine, layer, u"Memory"), *const now = Native::ServiceOf(m_machine, layer, u"State"), *const around = Native::ServiceOf(m_machine, layer, u"CollectInfo");
            ScriptObject* const bridge = in(*mind, u"m_Bridge");
            ScriptObject* const body = bridge ? in(*bridge, u"m_Pawn") : nullptr;
            if (!memory || !now || !around || !body)
                return;
            std::vector<ScriptObject*> requests, commands, agents;
            for (ScriptObject* o : m_defaults)
                if (m_world.IsClassDefault(*o) && m_to_guest.contains(o))
                {
                    if (is(*o, u"OurGameAI.AIServiceRequest"))
                        requests.push_back(o);
                    if (is(*o, u"OurGameAI.AICommandSimple"))
                        commands.push_back(o);
                }
            for (ScriptObject* o : m_live[kind(u"SHGameAI.AIAgentPawn")])
                if (m_to_guest.contains(o) && !o->is_template)
                    agents.push_back(o);
            const ScriptArray& services = Native::Field<ScriptArray>(m_machine, layer, u"m_ServiceBackup");
            m_engine.memories = Memories(), m_engine.controllers_made = m_engine.world ? int32_t(Read32(Read32(kWorld) + 344)) : 0; // `Replant` does so only after a run
            const int32_t turns = 2 * services.count, deeds = int32_t(std::size(kDeeds)) + 1;
            for (int32_t which = 0; which < turns + deeds + 8; which++)
            {
                // What is done for a command, by itself: 82CE7CB8, 82CEA870
                const std::u16string deed = which < turns ? u"" : which - turns < int32_t(std::size(kDeeds)) ? kDeeds[which - turns] : which < turns + deeds ? u"an offer" : u"";
                const bool whole_mind = which == turns + deeds + 4; // 82A75CC0: its services, its brain and its services again
                const bool steers = which == turns + deeds + 7; // the older service that follows paths: only a template has one here
                ScriptObject* follower = nullptr;
                for (ScriptObject* o : m_live[kind(u"SHGameAI.SHAIServicePathFollowingSteering")])
                    if (m_to_guest.contains(o) && Folded(o->path).starts_with(u"aibase.templates."))
                        follower = m_machine.Use(o);
                if (steers && !follower)
                    continue;
                const bool others = !steers && which > turns + deeds + 4, behaves = which == turns + deeds + 3 || which == turns + deeds + 6, judges = behaves || others || which == turns + deeds + 2, brain = which >= turns + deeds && !judges && !steers, whole = whole_mind || which == turns + deeds; // or only its actions
                ScriptObject& service = steers ? *follower : whole_mind ? *mind : judges ? *in(*mind, u"m_Brain") : brain ? whole ? *in(*mind, u"m_Brain") : *in(*in(*mind, u"m_Brain"), u"m_ActionLayer") : deed.empty() ? *m_machine.Use(reinterpret_cast<ScriptObject**>(services.data)[which / 2]) : *Native::ServiceOf(m_machine, layer, u"Resources");
                const bool late = steers || which % 2;
                const std::string cls = Plain(m_program.Name(service.type->id)), title = steers ? cls + " after the brain's turn" : behaves ? others ? "a behaviour of others" : "a behaviour" : judges ? others ? "a condition of others" : "a condition" : whole_mind ? "the turn of the mind" : brain ? whole ? "the turn of the brain" : "the turn of the actions" : deed.empty() ? cls + (late ? " after the brain" : " before the brain") : "the deed for " + Plain(deed);
                if (m_only.starts_with("mind-services:") && title.find(m_only.substr(14)) == std::string::npos)
                    continue;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                std::map<std::string, std::array<uint32_t, 3>> kinds; // of others: the same, different, left out
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    m_engine.way_searches = int32_t(Read32(0x83745CC8)), m_engine.reach_searches = int32_t(Read32(0x837CFC58)); // the original goes on counting
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const char16_t* name) {
                        m_machine.Use(&o);
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                        for (const Put& p : puts)
                            if (p.object == &o && p.variable == &v)
                                return p.value->data;
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        for (uint32_t i = 0; i < v.count; i++)
                            Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                        return puts.back().value->data;
                    };
                    const auto put = [&](ScriptObject& o, const char16_t* name, const std::vector<ScriptObject*>& all) {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                        ScriptArray& a = As<ScriptArray>(set(o, name));
                        Native::ResizeArray(*v.element, a, 0);
                        if (!all.empty())
                            Native::InsertInArray(*v.element, a, 0, int32_t(all.size()));
                        std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(a.data));
                    };
                    // Some of `from`, each once at most
                    const auto some = [&](const std::vector<ScriptObject*>& from, uint32_t most, const auto& fits) {
                        std::vector<ScriptObject*> all, chosen;
                        for (ScriptObject* o : from)
                            if (fits(*o))
                                all.push_back(o);
                        for (uint32_t n = Pick(most + 1); n > 0 && !all.empty(); n--)
                        {
                            const uint32_t i = Pick(uint32_t(all.size()));
                            chosen.push_back(all[i]), all.erase(all.begin() + i);
                        }
                        return chosen;
                    };
                    const auto answers = [&](const std::vector<ScriptObject*>& all) {
                        for (ScriptObject* o : all)
                            As<uint8_t>(set(*o, u"m_Status")) = uint8_t(Pick(2) ? 0 : Pick(3));
                    };
                    std::vector<ScriptObject*> free = some(commands, 12, [](ScriptObject&) { return true; });
                    const auto command = [&]() -> ScriptObject* { // one that nobody else has yet, somewhere between its beginning and its end
                        if (free.empty() || Pick(8) == 0)
                            return nullptr;
                        ScriptObject* const o = free.back();
                        free.pop_back();
                        As<uint8_t>(set(*o, u"m_Status")) = uint8_t(Pick(5)), As<int32_t>(set(*o, u"m_ReferencersNumber")) = 3 + int32_t(Pick(3));
                        As<bool>(set(*o, u"m_ReferenceCountingEnabled")) = Pick(4) != 0;
                        return o;
                    };
                    std::vector<std::pair<const char16_t*, ScriptObject*>> known; // what the mind remembers besides
                    std::vector<ScriptObject*> varied{ &service };
                    if (const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *m_machine.Use(&layer), u"m_ServiceBackup"); whole_mind)
                        varied.assign(reinterpret_cast<ScriptObject**>(all.data), reinterpret_cast<ScriptObject**>(all.data) + all.count);
                    const bool only_late = late;
                    for (ScriptObject* const one : varied)
                    {
                        ScriptObject& service = *m_machine.Use(one);
                        const std::string cls = Plain(m_program.Name(service.type->id));
                        const bool late = whole_mind ? Pick(2) != 0 : only_late;
                        if (cls == "AIServiceScriptControl")
                        {
                            const std::vector<ScriptObject*> all = some(requests, 5, [&](ScriptObject& o) { return is(o, u"SHGameAI.AIServiceRequestScriptControlCommand") || Pick(6) == 0; });
                            answers(all), put(service, late ? u"m_LongTimeRequests" : u"m_NewRequests", all);
                            if (late)
                            {
                                const std::vector<ScriptObject*> others = some(requests, 3, [&](ScriptObject& o) { return std::ranges::find(all, &o) == all.end(); });
                                answers(others), put(service, u"m_NewRequests", others);
                            }
                            for (ScriptObject* o : all)
                                if (is(*o, u"SHGameAI.AIServiceRequestScriptControlCommand"))
                                {
                                    const Native::Members place(m_machine, *Native::VariableOf(m_machine, *o->type, u"m_ScriptCommand").structure, set(*o, u"m_ScriptCommand"));
                                    ScriptObject* c = command();
                                    while (!late && !c)
                                        if (free.empty())
                                            free = { commands[Pick(uint32_t(commands.size()))] };
                                        else
                                            c = command();
                                    place.Get<ScriptObject*>(u"m_AICommand") = c, place.Get<uint8_t>(u"m_Status") = uint8_t(Pick(5));
                                    place.Get<bool>(u"m_ReferenceCountingEnabled") = c && As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
                                    As<uint8_t>(set(*o, u"m_CommandPriority")) = uint8_t(Pick(5));
                                }
                        }
                        else if (cls == "SHAIServiceExternalCommunication")
                        {
                            const std::vector<ScriptObject*> all = some(requests, 1, [&](ScriptObject& o) { return is(o, u"SHGameAI.SHAIServiceRequestExternal"); });
                            answers(all), put(service, u"m_NewRequests", all);
                            for (ScriptObject* o : all)
                            {
                                const std::vector<ScriptObject*> passed{ [&] {
                                    ScriptObject* one = o;
                                    while (one == o)
                                        one = requests[Pick(uint32_t(requests.size()))];
                                    return one;
                                }() };
                                answers(passed), As<ScriptObject*>(set(*o, u"m_RequestToPass")) = passed[0];
                                As<ScriptObject*>(set(*o, u"m_Target")) = agents.empty() || Pick(3) == 0 ? nullptr : agents[Pick(uint32_t(agents.size()))];
                            }
                        }
                        else if (cls == "SHAIServiceMemory" && !late)
                        {
                            const auto any = [&]() -> ScriptObject* { return agents.empty() ? nullptr : agents[Pick(uint32_t(agents.size()))]; };
                            static constexpr std::pair<const char16_t*, const char16_t*> kAbout[] = { { u"SHGameAI.AIServiceRequestScriptControlSetLeader", u"m_Leader" }, { u"SHGameAI.AIServiceRequestScriptControlSetEnemy", u"m_Enemy" }, { u"SHGameAI.AIServiceRequestScriptControlSetFriend", u"m_Friend" }, { u"SHGameAI.SHAIServiceRequestMemoryInsert", nullptr } };
                            const std::vector<ScriptObject*> all = Pick(3) == 0 ? std::vector<ScriptObject*>{} : some(requests, 4, [&](ScriptObject& o) { return std::ranges::any_of(kAbout, [&](const auto& k) { return is(o, k.first); }) || Pick(20) == 0; });
                            answers(all), put(service, u"m_NewRequests", all);
                            const ScriptName tags[] = { {}, m_machine.NameFrom(u"ResetPawnKnowledge"), m_machine.NameFrom(u"AI_ItemCurrent"), m_machine.NameFrom(u"AI_MemTag_TakeHimOutOfHidespot") };
                            for (ScriptObject* o : all)
                                for (const auto& [name, who] : kAbout)
                                    if (is(*o, name) && who)
                                        As<ScriptObject*>(set(*o, who)) = any();
                                    else if (is(*o, name))
                                        As<ScriptName>(set(*o, u"m_IndexToInsert")) = tags[Pick(4)], As<ScriptObject*>(set(*o, u"m_ObjectToInsert")) = Pick(4) ? commands[Pick(uint32_t(commands.size()))] : nullptr;
                            const auto few = [&](uint32_t most) { return some(agents, std::min(most, uint32_t(agents.size())), [](ScriptObject&) { return true; }); };
                            for (const char16_t* list : { u"m_AllAgents", u"m_MyFriends", u"m_MyEnemies", u"m_Friends", u"m_Enemies", u"m_Neutrals" })
                                if (Pick(3))
                                    put(service, list, few(4));
                            As<ScriptObject*>(set(service, u"m_Leader")) = Pick(2) ? any() : nullptr, As<ScriptObject*>(set(service, u"m_PriorityEnemy")) = Pick(2) ? any() : nullptr;
                            std::vector<ScriptObject*> events;
                            for (ScriptObject* o : m_defaults)
                                if (m_world.IsClassDefault(*o) && m_to_guest.contains(o) && is(*o, u"OurGameAI.AIEvent") && Pick(3))
                                {
                                    ScriptObject* const agent = any();
                                    events.push_back(o), As<ScriptObject*>(set(*o, u"m_EventMaker")) = Pick(8) == 0 ? &service : agent ? in(*agent, u"m_WrappedObject") : body;
                                }
                            put(*in(*bridge, u"m_Controller"), u"m_IncomingEvents", events);
                            if (ScriptObject* const place = in(*Native::ServiceOf(m_machine, layer, u"Resources"), u"m_Position"))
                                As<Native::Vector>(set(*place, u"m_Act")).x += float(Pick(4000)) - 2000.0f;
                        }
                        else if (cls == "SHAIServiceInput")
                        {
                            const std::vector<ScriptObject*> asked = some(requests, 6, [&](ScriptObject& o) { return is(o, u"SHGameAI.SHAIServiceRequestInput"); });
                            answers(asked);
                            const size_t old = asked.empty() ? 0 : Pick(uint32_t(asked.size()) + 1);
                            const std::vector<ScriptObject*> waiting(asked.begin(), asked.begin() + old);
                            put(service, u"m_InputRequestsBuffered", waiting), put(service, u"m_InputRequests", { asked.begin() + old, asked.end() });
                            const ObjectVariable& list = Native::VariableOf(m_machine, *service.type, u"m_ActualPlayerCommands");
                            ScriptArray& doing = As<ScriptArray>(set(service, u"m_ActualPlayerCommands"));
                            Native::ResizeArray(*list.element, doing, 0), Native::ResizeArray(*list.element, doing, int32_t(Pick(late ? 2 : 4)));
                            for (int32_t i = 0; i < doing.count; i++)
                            {
                                const Native::Members one(m_machine, *list.element->structure, doing.data + size_t(i) * list.element->element_size), place = one.Inside(u"m_Command");
                                ScriptObject* const c = command();
                                place.Get<ScriptObject*>(u"m_AICommand") = c, place.Get<uint8_t>(u"m_Status") = uint8_t(Pick(5)), place.Get<bool>(u"m_ReferenceCountingEnabled") = c && As<bool>(set(*c, u"m_ReferenceCountingEnabled"));
                                one.Get<ScriptObject*>(u"m_Input") = asked.empty() ? nullptr : asked[Pick(uint32_t(asked.size()))];
                                one.Get<uint8_t>(u"m_OperationAfterFinish") = uint8_t(Pick(4)), one.Get<uint8_t>(u"m_SolveRule") = uint8_t(Pick(2));
                            }
                            const auto turn = [&] { return Native::Rotator{ int32_t(Pick(65536)) - 32768, int32_t(Pick(131072)) - 65536, int32_t(Pick(3)) * 1000 }; };
                            As<Native::Vector>(set(*body, u"InputMove")) = { float(Pick(200)) * 0.01f - 1.0f, float(Pick(200)) * 0.01f - 1.0f, float(Pick(3)) * 0.3f };
                            As<Native::Rotator>(set(*body, u"ViewRotation")) = turn();
                            if (ScriptObject* const player = in(*bridge, u"m_Controller"); player && (Pick(12) || whole_mind))
                            {
                                for (const char16_t* name : { u"PressedZoom", u"PressedCameraRevert", u"PressedStrafe", u"PressedRun", u"PressedBlock" })
                                    As<bool>(set(*player, name)) = Pick(2);
                                if (ScriptObject* const input = in(*player, u"PlayerInput"))
                                {
                                    for (const char16_t* name : { u"aLookUp", u"aTurn" })
                                        As<float>(set(*input, name)) = (float(Pick(20000)) - 10000.0f) * 3.7f;
                                    for (const char16_t* name : { u"KeyAliasesToReactivate" })
                                        Native::ResizeArray(*Native::VariableOf(m_machine, *input->type, name).element, As<ScriptArray>(set(*input, name)), int32_t(Pick(3)));
                                    ScriptObject* const keys = Native::LayerOfInput(m_machine, input, m_machine.NameFrom(u"Rules"));
                                    if (keys && late)
                                    {
                                        As<bool>(set(*keys, u"bEnabled")) = Pick(3) != 0;
                                        std::vector<ScriptObject*> rules;
                                        for (ScriptObject* o : m_defaults)
                                            if (m_world.IsClassDefault(*o) && m_to_guest.contains(o) && is(*o, u"OurGameInput.InputRule"))
                                                rules.push_back(o);
                                        const std::vector<ScriptObject*> mine = some(rules, 2, [](ScriptObject&) { return true; });
                                        put(*keys, u"Rules", mine);
                                        ScriptArray& names = As<ScriptArray>(set(*keys, u"ActiveAliases"));
                                        Native::ResizeArray(*Native::VariableOf(m_machine, *keys->type, u"ActiveAliases").element, names, int32_t(Pick(3)));
                                        for (int32_t i = 0; i < names.count; i++)
                                            reinterpret_cast<ScriptName*>(names.data)[i] = m_machine.NameFrom(Pick(2) ? u"Rules" : u"Default");
                                        if (Pick(2)) // the set for a while is there already
                                        {
                                            const ObjectVariable& v = Native::VariableOf(m_machine, *keys->type, u"CommandSets");
                                            ScriptArray& sets = As<ScriptArray>(set(*keys, u"CommandSets"));
                                            Native::InsertInArray(*v.element, sets, sets.count, 1);
                                            Native::Members(m_machine, *v.element->structure, sets.data + size_t(sets.count - 1) * v.element->element_size).Get<ScriptName>(u"Name") = m_machine.NameFrom(u"CommandSetForScriptedKismetInput");
                                            if (Pick(2))
                                                Native::Members(m_machine, *Native::VariableOf(m_machine, *keys->type, u"ActiveCommandSet").structure, set(*keys, u"ActiveCommandSet")).Get<ScriptName>(u"Name") = m_machine.NameFrom(u"CommandSetForScriptedKismetInput");
                                            if (Pick(2))
                                                As<ScriptName>(set(*keys, u"PendingActiveCommandSet")) = m_machine.NameFrom(u"CommandSetForScriptedKismetInput");
                                        }
                                        const std::vector<ScriptObject*> others = some(requests, 4, [&](ScriptObject& o) { return (is(o, u"SHGameAI.SHAIServiceRequestSetInputRules") || Pick(12) == 0) && std::ranges::find(asked, &o) == asked.end(); });
                                        answers(others), put(service, u"m_OtherRequests", others);
                                        for (ScriptObject* o : others)
                                            if (is(*o, u"SHGameAI.SHAIServiceRequestSetInputRules"))
                                            {
                                                As<uint8_t>(set(*o, u"m_Operation")) = uint8_t(Pick(5));
                                                put(*o, u"m_Rules", some(rules, 2, [&](ScriptObject& r) { return std::ranges::find(mine, &r) == mine.end(); }));
                                                const ObjectVariable& v = Native::VariableOf(m_machine, *o->type, u"m_CustomBinding");
                                                ScriptArray& bindings = As<ScriptArray>(set(*o, u"m_CustomBinding"));
                                                Native::ResizeArray(*v.element, bindings, int32_t(Pick(3)));
                                                for (int32_t i = 0; i < bindings.count; i++)
                                                {
                                                    const Native::Members key(m_machine, *v.element->structure, bindings.data + size_t(i) * v.element->element_size);
                                                    key.Get<ScriptName>(u"Name") = m_machine.NameFrom(u"XboxTypeS_A"), key.Get<std::u16string>(u"Command") = u"Use", key.Get<bool>(u"Shift") = Pick(2);
                                                }
                                            }
                                        ScriptArray& back = As<ScriptArray>(set(service, u"m_AliasesToReactivate"));
                                        Native::ResizeArray(*Native::VariableOf(m_machine, *service.type, u"m_AliasesToReactivate").element, back, int32_t(Pick(3)));
                                        for (int32_t i = 0; i < back.count; i++)
                                            reinterpret_cast<ScriptName*>(back.data)[i] = m_machine.NameFrom(u"Rules");
                                    }
                                }
                                if (ScriptObject* const camera = in(*player, u"PlayerCamera"))
                                {
                                    const Native::Members seen = Native::Members(m_machine, *Native::VariableOf(m_machine, *camera->type, u"CameraCache").structure, set(*camera, u"CameraCache")).Inside(u"POV");
                                    seen.Get<Native::Rotator>(u"Rotation") = turn(), seen.Get<Native::Vector>(u"Location") = { float(Pick(999)), 5.5f, -float(Pick(99)) }, seen.Get<float>(u"FOV") = 50.0f + float(Pick(40));
                                    As<bool>(set(*camera, u"bCameraStateFrozen")) = Pick(2);
                                    if (Pick(whole_mind ? 60 : 4) == 0)
                                        As<ScriptObject*>(set(*camera, u"ActiveCameraMode")) = nullptr;
                                    const ObjectVariable& v = Native::VariableOf(m_machine, *camera->type, u"CameraActors");
                                    ScriptArray& views = As<ScriptArray>(set(*camera, u"CameraActors"));
                                    Native::ResizeArray(*v.element, views, 0), Native::ResizeArray(*v.element, views, int32_t(Pick(3)));
                                    for (int32_t i = 0; i < views.count; i++)
                                        Native::Members(m_machine, *v.element->structure, views.data + size_t(i) * v.element->element_size).Get<ScriptObject*>(u"CameraActor") = Pick(2) ? body : nullptr;
                                    if (Pick(whole_mind ? 60 : 4) == 0) // or there is no camera
                                        As<ScriptObject*>(set(*player, u"PlayerCamera")) = nullptr;
                                }
                            }
                            else
                                As<ScriptObject*>(set(*bridge, u"m_Controller")) = nullptr;
                        }
                        else if (cls == "SHAIServicePathFollowingSteering2" || cls == "SHAIServicePathFollowingSteering")
                        {
                            const bool old = cls == "SHAIServicePathFollowingSteering";
                            const auto usual = [&](const char16_t* name) -> ScriptObject* {
                                for (ScriptObject* o : m_defaults)
                                    if (m_world.IsClassDefault(*o) && o->type->id == kind(name) && m_to_guest.contains(o))
                                        return m_machine.Use(o);
                                return nullptr;
                            };
                            ScriptObject& resources = *Native::ServiceOf(m_machine, layer, u"Resources");
                            ScriptObject *const follow = usual(u"SHGameAI.AIRequestFollowPath"), *const path = usual(u"SHGameAI.AIPath"), *const anim = usual(u"OurGameAI.AIRequestAnim"), *const other = usual(u"SHGameAI.AIRequestPath");
                            const Native::Vector here = Native::Field<Native::Vector>(m_machine, *body, u"Location");
                            const float wide = Pick(3) ? 400.0f : 30.0f;
                            const auto near_here = [&] { return Native::Vector{ here.x + (float(Pick(1000)) * 0.002f - 1.0f) * wide, here.y + (float(Pick(1000)) * 0.002f - 1.0f) * wide, here.z + float(Pick(40)) - 20.0f }; };
                            // Points: places, and people that are there
                            std::vector<ScriptObject*> places;
                            for (ScriptObject* o : m_live[kind(u"SHGameAI.AIAgentPseudoActor")])
                                if (m_to_guest.contains(o) && places.size() < 7)
                                    places.push_back(o), As<Native::Vector>(set(*o, u"m_PseudoPosition")) = near_here();
                            if (!agents.empty() && Pick(4) == 0)
                                places.push_back(agents[Pick(uint32_t(agents.size()))]);
                            if (!follow || !path || !anim || !other)
                                throw std::runtime_error("requests that are not there");
                            {
                                const auto holder = [&](const char16_t* name, ScriptObject* what, ScriptObject* instead) {
                                    ScriptObject& o = *in(resources, name);
                                    const bool taken = Pick(2);
                                    As<ScriptObject*>(set(o, u"m_KeyOwner")) = taken ? &resources : nullptr;
                                    As<ScriptObject*>(set(o, taken ? u"m_Req" : +u"m_Act")) = what, As<ScriptObject*>(set(o, taken ? u"m_Act" : +u"m_Req")) = instead;
                                };
                                holder(u"m_Move", Pick(12) == 0 ? nullptr : Pick(15) == 0 ? anim : follow, nullptr);
                                holder(u"m_AnimBody", Pick(5) == 0 ? anim : nullptr, follow);
                                As<uint8_t>(set(*anim, u"m_Status")) = uint8_t(Pick(3)), As<uint8_t>(set(*follow, u"m_Status")) = uint8_t(Pick(6) ? Pick(2) : Pick(4)), As<uint8_t>(set(*follow, u"m_Speed")) = uint8_t(Pick(3));
                                As<bool>(set(*follow, u"m_Suspended")) = Pick(6) == 0, As<ScriptObject*>(set(*follow, u"m_Path")) = Pick(20) ? path : nullptr;
                                std::vector<ScriptObject*> ahead = some(places, 5, [](ScriptObject&) { return true; });
                                std::vector<ScriptObject*> behind = some(places, 3, [&](ScriptObject& o) { return std::ranges::find(ahead, &o) == ahead.end(); });
                                put(*path, u"m_Points", ahead), put(*path, u"m_VisitedPoints", behind);
                                As<Native::Vector>(set(*path, u"m_Destination")) = Pick(3) && !ahead.empty() && is(*ahead.back(), u"SHGameAI.AIAgentPseudoActor") ? As<Native::Vector>(set(*ahead.back(), u"m_PseudoPosition")) : near_here();
                                As<float>(set(*path, u"m_GuideRelativePosition")) = behind.empty() ? 0.0f : float(Pick(101)) * 0.01f, As<float>(set(*path, u"m_StopInRadius")) = Pick(3) ? 10.0f : 50000.0f;
                            }
                            ScriptObject& at = *in(resources, u"m_PosBody");
                            As<Native::Vector>(set(at, u"m_Act")) = here;
                            ScriptObject& velocity = *in(resources, u"m_Velocity");
                            As<ScriptObject*>(set(velocity, u"m_KeyOwner")) = Pick(3) ? nullptr : Pick(2) ? &service : &resources;
                            As<float>(set(*bridge, u"m_DeltaTime")) = 0.005f * float(Pick(20));
                            if (old)
                            {
                                As<bool>(set(service, u"m_DynamicPathReduction")) = Pick(3) != 0, As<bool>(set(service, u"m_DynamicPathReductionUseOnlyLineCheck")) = Pick(12) != 0, As<bool>(set(*path, u"m_DynamicReductionEnabled")) = Pick(4) != 0;
                                As<float>(set(service, u"m_NextPathReductionTime")) = Native::Field<float>(m_machine, *now, u"m_Time") + float(Pick(3)) - 1.5f;
                                As<float>(set(service, u"m_MinimalReachabilityTestRadius")) = float(Pick(4)) * 25.0f;
                            }
                            else
                                As<uint8_t>(set(service, u"m_DynamicPathReduction")) = uint8_t(Pick(3));
                            As<float>(set(service, u"m_InitialPathReduction")) = Pick(3) ? 90.0f : float(Pick(60));
                            As<int32_t>(set(service, u"m_FailedTries")) = int32_t(Pick(18)), As<float>(set(service, u"m_LastMinimalDistance2ToNextNP")) = Pick(2) ? 0.0f : 1.0e9f;
                            // Its own way to steer, and those of the template, in any order
                            const ScriptArray &own = Native::Field<ScriptArray>(m_machine, service, u"m_SteeringBehaviours"), *const older = follower ? &Native::Field<ScriptArray>(m_machine, *follower, u"m_SteeringBehaviours") : nullptr;
                            ScriptObject* const first = own.count > 0 ? m_machine.Use(Native::Steps::At(own, 0)) : nullptr;
                            std::vector<ScriptObject*> ways;
                            if (first && !old && Pick(5))
                                ways.push_back(first);
                            for (int32_t i = 0; older && i < older->count; i++)
                                if (ScriptObject* const way = m_machine.Use(Native::Steps::At(*older, i)); Pick(old ? 4 : 3) != 0 && (old || !whole_mind))
                                {
                                    ways.push_back(way), std::swap(ways[Pick(uint32_t(ways.size()))], ways.back());
                                    As<ScriptObject*>(set(*way, u"m_BrainWrapper")) = mind, As<uint8_t>(set(*way, u"m_Status")) = uint8_t(Pick(5));
                                    if (is(*way, u"SHGameAI.SHAISteeringBehaviourPathFollowing"))
                                    {
                                        for (const char16_t* name : { u"m_ResetZAxisRequired", u"m_SmoothPathRequired", u"m_CollisionCheckForSmoothingRequired" })
                                            As<bool>(set(*way, name)) = Pick(3) != 0;
                                        As<float>(set(*way, u"m_SmoothDistance")) = float(Pick(5)) * 100.0f;
                                    }
                                    else
                                        As<float>(set(*way, u"m_MaximalDistance")) = float(Pick(6)) * 100.0f, As<float>(set(*way, u"m_AvoidingCoeficient")) = 0.5f * float(Pick(6));
                                    if (is(*way, u"SHGameAI.SHAISteeringBehaviourFriendAvoidance"))
                                        As<float>(set(*way, u"m_AvoidingCoeficientAttacker")) = 0.3f * float(Pick(6));
                                }
                            if (old || !whole_mind)
                            {
                                put(service, u"m_SteeringBehaviours", ways);
                                As<bool>(set(*now, u"m_Attacker")) = Pick(3) == 0;
                                As<Native::Vector>(set(*body, u"Velocity")) = Pick(3) ? Native::Vector{ float(Pick(400)) - 200.0f, float(Pick(400)) - 200.0f, 0.0f } : Native::Vector{};
                                std::vector<ScriptObject*> everybody = agents;
                                everybody.insert(everybody.end(), places.begin(), places.end());
                                const auto any = [](ScriptObject&) { return true; };
                                put(*memory, u"m_AllAgents", some(everybody, 8, any)), put(*memory, u"m_MyEnemies", some(everybody, 5, any));
                                As<ScriptObject*>(set(service, u"m_BrainWrapper")) = mind;
                            }
                            if (first && !old)
                            {
                                ScriptObject& one = *first;
                                As<uint8_t>(set(one, u"m_Status")) = uint8_t(Pick(5)), As<bool>(set(one, u"m_CollisionCheckForSmoothingRequired")) = Pick(3) != 0, As<bool>(set(one, u"m_ResetZAxisRequired")) = Pick(2);
                                As<float>(set(one, u"m_MaximalPointOnPathDistance")) = float(Pick(5)) * 60.0f, As<float>(set(one, u"m_WalkMaximalSpeedModifier")) = 0.5f + 0.25f * float(Pick(4));
                            }
                            std::array<uint32_t, 2>& states = As<std::array<uint32_t, 2>>(set(*body, u"m_PawnState"));
                            states[1] = Pick(4) ? states[1] & ~(1u << 30) : states[1] | 1u << 30;
                            for (const char16_t* name : { u"bIsWalking", u"bJumpCapable" })
                                As<bool>(set(*body, name)) = Pick(2);
                            if (Pick(8) == 0 && !whole_mind)
                                As<ScriptObject*>(set(*bridge, u"m_Controller")) = nullptr;
                        }
                        else if (cls == "SHAIServiceState")
                        {
                            const auto one_of = [&](const char16_t* name) -> ScriptObject* {
                                std::vector<ScriptObject*> all;
                                for (ScriptObject* o : m_live[kind(name)])
                                    if (m_to_guest.contains(o) && !m_world.IsClassDefault(*o))
                                        all.push_back(m_machine.Use(o));
                                return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                            };
                            const auto usual = [&](const char16_t* name) -> ScriptObject* {
                                for (ScriptObject* o : m_defaults)
                                    if (m_world.IsClassDefault(*o) && o->type->id == kind(name) && m_to_guest.contains(o))
                                        return m_machine.Use(o);
                                return nullptr;
                            };
                            std::vector<ScriptObject*> items;
                            for (const char16_t* name : { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Ammo", u"SHGame.SHInventory_Gadget", u"SHGame.SHInventory_Weapon" })
                                for (ScriptObject* o : { usual(name), one_of(name) })
                                    if (o && std::ranges::find(items, o) == items.end())
                                        items.push_back(o);
                            for (ScriptObject* o : items)
                            {
                                As<ScriptObject*>(set(*o, u"m_Definition")) = one_of(u"SHGame.SHInventoryDef");
                                if (is(*o, u"SHGame.SHInventory_Weapon"))
                                    As<ScriptObject*>(set(*o, u"m_WeaponSpec")) = one_of(u"SHGame.SHInventoryDef_WeaponSpec"), As<int32_t>(set(*o, u"m_Ammo")) = int32_t(Pick(3)) - 1;
                                else if (is(*o, u"SHGame.SHInventory_Ammo"))
                                    As<ScriptObject*>(set(*o, u"m_AmmoDef")) = one_of(u"SHGame.SHInventoryDef_Ammo");
                            }
                            const auto any_item = [&]() -> ScriptObject* { return items.empty() || Pick(5) == 0 ? nullptr : items[Pick(uint32_t(items.size()))]; };
                            if (ScriptObject* const bag = in(*body, u"m_InventoryManager"))
                            {
                                const ObjectVariable& v = Native::VariableOf(m_machine, *bag->type, u"m_Slots");
                                ScriptArray& slots = As<ScriptArray>(set(*bag, u"m_Slots"));
                                Native::ResizeArray(*v.element, slots, int32_t(Pick(5)));
                                for (int32_t i = 0; i < slots.count; i++)
                                {
                                    const Native::Members slot(m_machine, *v.element->structure, slots.data + size_t(i) * v.element->element_size);
                                    slot.Get<ScriptObject*>(u"m_Item") = any_item(), slot.Get<int32_t>(u"m_Amount") = int32_t(Pick(3));
                                }
                            }
                            const int32_t most = 50 + int32_t(Pick(100));
                            As<int32_t>(set(*body, u"HealthMax")) = most, As<int32_t>(set(*body, u"Health")) = int32_t(Pick(uint32_t(most) + 1));
                            for (const char16_t* name : { u"m_Stamina", u"m_CombatStamina", u"m_MaximalStamina", u"m_MaximalCombatStamina" })
                                As<float>(set(*body, name)) = 1.0f + float(Pick(1000)) * 0.1f;
                            for (const char16_t* name : { u"AI_StaminaRunPercentage", u"AI_StaminaCombatPercentage" })
                                if (ScriptObject* const holder = Native::KeptInMind(m_machine, m_engine, *memory, m_machine.NameFrom(name)))
                                    As<float>(set(*holder, u"m_Value")) = -1.0f;
                            As<std::array<uint32_t, 2>>(set(*body, u"m_PawnState")) = { 0, Pick(1u << 30) & Pick(1u << 30) };
                            ScriptObject** const things = reinterpret_cast<ScriptObject**>(set(*body, u"m_PawnStateData"));
                            things[3] = Pick(4) && !agents.empty() ? in(*agents[Pick(uint32_t(agents.size()))], u"m_WrappedObject") : nullptr;
                            things[4] = one_of(u"SHGame.EntityBase"), things[5] = any_item(), things[8] = Pick(3) ? one_of(u"SHGame.Door") : things[4], things[10] = one_of(u"SHGame.ActionPoint2"), things[17] = any_item();
                            As<bool>(set(*body, u"bJumpCapable")) = Pick(2), As<ScriptObject*>(set(*body, u"Base")) = Pick(3) ? one_of(Pick(2) ? u"SHGame.EntityBase" : u"Engine.StaticMeshActor") : nullptr;
                            for (const char16_t* name : { u"m_CanJump", u"m_CanBeAnAttacker", u"m_ScriptDriven", u"m_CinematicMode", u"m_DropOfCurrentItemRequired", u"m_InteractWeapon", u"m_FireWeaponReady", u"m_Attacker" })
                                As<bool>(set(service, name)) = Pick(2);
                            ScriptObject* const place = Pick(2) ? things[10] : Pick(2) ? things[4] : nullptr;
                            for (const char16_t* name : { u"m_CloseCombatEnemy", u"m_BasedOn", u"m_Me" })
                                As<ScriptObject*>(set(service, name)) = agents.empty() || Pick(3) == 0 ? nullptr : agents[Pick(uint32_t(agents.size()))];
                            if (Pick(3) == 0 && place) // as before
                                As<ScriptObject*>(set(*body, u"Base")) = place;
                            if (ScriptObject* const mesh = in(*body, u"Mesh"))
                                As<bool>(set(*mesh, u"bIsLooking")) = Pick(2);
                            if (ScriptObject* const controller = in(*bridge, u"m_Controller"))
                                As<bool>(set(*controller, u"bCinematicMode")) = Pick(3) == 0;
                            As<float>(set(*bridge, u"m_DeltaTime")) = 0.01f * float(Pick(10));
                            static constexpr const char16_t* kChanges[] = { u"SHGameAI.AIServiceRequestScriptControlSetAI", u"SHGameAI.AIServiceRequestScriptControlSetSightRange", u"SHGameAI.AIServiceRequestScriptControlSetHearRange",
                                u"SHGameAI.SHAIServiceRequestAllowedInteractions", u"SHGameAI.SHAIServiceRequestCloseCombatStart", u"SHGameAI.SHAIServiceRequestCloseCombatStop", u"SHGameAI.SHAIServiceRequestSequenceStatus" };
                            const std::vector<ScriptObject*> all = some(requests, 5, [&](ScriptObject& o) { return std::ranges::any_of(kChanges, [&](const char16_t* k) { return is(o, k); }) || Pick(12) == 0; });
                            answers(all), put(service, u"m_NewRequests", all);
                            for (ScriptObject* o : all)
                                if (is(*o, kChanges[0]))
                                    As<bool>(set(*o, u"m_Value")) = Pick(2);
                                else if (is(*o, kChanges[1]) || is(*o, kChanges[2]))
                                    As<float>(set(*o, u"m_Range")) = float(Pick(3000));
                                else if (is(*o, kChanges[3]))
                                    for (const char16_t* name : { u"m_AllowedInteractions", u"m_AllowedForcedInteractions" })
                                    {
                                        ScriptArray& bytes = As<ScriptArray>(set(*o, name));
                                        Native::ResizeArray(*Native::VariableOf(m_machine, *o->type, name).element, bytes, int32_t(Pick(4)));
                                        for (int32_t i = 0; i < bytes.count; i++)
                                            bytes.data[i] = std::byte(Pick(9));
                                    }
                            const std::vector<ScriptObject*> films = some(requests, 2, [&](ScriptObject& o) { return (is(o, u"SHGameAI.SHAIServiceRequestScriptedInput") || is(o, u"SHGameAI.SHAIServiceRequestScriptedInputBlend")) && std::ranges::find(all, &o) == all.end(); });
                            answers(films);
                            As<ScriptObject*>(set(service, u"m_ScriptedInputNew")) = films.empty() ? nullptr : films[0], As<ScriptObject*>(set(service, u"m_ScriptedInput")) = films.size() < 2 ? nullptr : films[1];
                            if (ScriptObject* const manager = m_machine.Use(m_engine.thoughts))
                                if (ScriptObject* const services_of_all = in(*manager, u"m_Services"))
                                {
                                    if (ScriptObject* const chooses = Native::ServiceOf(m_machine, *services_of_all, u"AttackerSelection"))
                                        As<ScriptObject*>(set(*chooses, u"m_ActiveAttacker")) = agents.empty() || Pick(3) == 0 ? nullptr : agents[Pick(uint32_t(agents.size()))];
                                    ScriptObject *const divides = Native::ServiceOf(m_machine, *services_of_all, u"SpaceDivision"), *const asked = usual(u"SHGameAI.SHAIServiceRequestGroupPosition");
                                    if (divides && asked && Pick(3))
                                    {
                                        const ObjectVariable& v = Native::VariableOf(m_machine, *divides->type, u"m_PositionRequests");
                                        ScriptArray& groups = As<ScriptArray>(set(*divides, u"m_PositionRequests"));
                                        Native::ResizeArray(*v.element, groups, 1);
                                        const Native::Members group(m_machine, *v.element->structure, groups.data);
                                        ScriptArray& asks = group.Get<ScriptArray>(u"m_GroupPositionRequests");
                                        Native::ResizeArray(group.ElementOf(u"m_GroupPositionRequests"), asks, 1);
                                        As<ScriptObject*>(asks.data) = asked, group.Get<Native::Vector>(u"m_DesiredDirection") = { 0.5f, float(Pick(10)), -1.0f };
                                        As<ScriptObject*>(set(*asked, u"m_Me")) = agents.empty() ? nullptr : agents[Pick(uint32_t(agents.size()))];
                                    }
                                }
                        }
                        else if (cls == "SHAIServiceNavigation")
                        {
                            const auto path = [&](ScriptObject& o) { return is(o, u"SHGameAI.AIRequestPath") || Pick(12) == 0; };
                            const std::vector<ScriptObject*> old = some(requests, 5, path), fresh = some(requests, 4, [&](ScriptObject& o) { return path(o) && std::ranges::find(old, &o) == old.end(); });
                            answers(old), answers(fresh), put(service, u"m_Requests", old), put(service, u"m_NewRequests", fresh);
                            for (const auto* all : { &old, &fresh })
                                for (ScriptObject* o : *all)
                                    if (is(*o, u"SHGameAI.AIRequestPath"))
                                        {
                                        As<bool>(set(*o, u"m_Suspended")) = Pick(4) == 0, As<uint8_t>(set(*o, u"m_PathRequestType")) = uint8_t(Pick(3) / 2);
                                        const auto& marks = MarksToGoTo(); // to one of the marks, or beside it
                                        if (is(*o, u"SHGameAI.AIReqSpecificPosition") && !marks.empty() && Pick(5))
                                        {
                                            const Native::Vector at = Native::Field<Native::Vector>(m_machine, *m_machine.Use(marks[Pick(uint32_t(marks.size()))]), u"Location");
                                            As<Native::Vector>(set(*o, u"m_TargetPosition")) = { at.x + float(Pick(3)) * 40.0f, at.y - float(Pick(3)) * 40.0f, at.z };
                                        }
                                    }
                            // Mostly by other rules than its usual ones, which every search follows that is only to note how far somebody comes
                            if (ScriptObject* const setting = AnyOf(u"SHGameAI.AIPathFindingAlgorithmAStarSetting"); setting && Pick(6))
                            {
                                const auto rules = [&](const char16_t* list, const char16_t* flag, const char16_t* base, uint32_t most) {
                                    std::vector<ScriptObject*> all;
                                    for (uint32_t n = Pick(most + 1); n > 0; n--)
                                        if (ScriptObject* const one = AnyOf(base))
                                            all.push_back(one);
                                    put(*setting, list, all), As<bool>(set(*setting, flag)) = Pick(6) != 0;
                                };
                                if (Pick(3) == 0)
                                    rules(u"m_RuleValidNP", u"m_RuleValidNPOverride", u"SHGameAI.AIPathFindingRule", 2);
                                if (Pick(3) == 0)
                                    rules(u"m_RuleValidStartNP", u"m_RuleValidStartNPOverride", u"SHGameAI.AIPathFindingRule", 2);
                                if (Pick(3) == 0)
                                    rules(u"m_RuleFail", u"m_RuleFailOverride", u"SHGameAI.AIPathFindingRule", 1);
                                if (Pick(2))
                                    rules(u"m_RuleSuccess", u"m_RuleSuccessOverride", Pick(2) ? u"SHGameAI.AIPathFindingRuleDestinationReached" : u"SHGameAI.AIPathFindingRule", 2);
                                if (Pick(2))
                                    rules(u"m_CostFunction", u"m_CostFunctionOverride", u"SHGameAI.AIPathFindingCostFunction", 2);
                                if (ScriptObject* const guess = AnyOf(u"SHGameAI.AIPathFindingHeuristics"); guess && Pick(2))
                                    As<ScriptObject*>(set(*setting, u"m_Heuristics")) = guess, As<bool>(set(*setting, u"m_HeuristicsOverride")) = true;
                                known.emplace_back(u"PathFindingCustomSetting", setting);
                            }
                            if (const auto& marks = MarksToGoTo(); !marks.empty() && Pick(4))
                                As<Native::Vector>(set(*body, u"Location")) = Native::Field<Native::Vector>(m_machine, *m_machine.Use(marks[Pick(uint32_t(marks.size()))]), u"Location");
                            if (!agents.empty() && Pick(2) && !whole_mind) // some ways cost more near somebody
                                for (const char16_t* list : { u"m_Enemies", u"m_Friends", u"m_Neutrals", u"m_AllAgents" })
                                    put(*memory, list, some(agents, 2, [](ScriptObject&) { return true; }));
                            if (!agents.empty() && Pick(2) && !whole_mind)
                                As<ScriptObject*>(set(*memory, u"m_PriorityEnemy")) = agents[Pick(uint32_t(agents.size()))];
                            As<float>(set(*in(service, u"m_CustomAlgorithm"), u"m_MaximalTickTime")) = Pick(3) ? 1.0e6f : -1.0f; // or else it depends on how fast the PC is
                        }
                        else if (cls == "SHAIServiceCollectLocalInformation")
                        {
                            const float time = 10.0f + float(Pick(100)) * 0.1f;
                            As<float>(set(*now, u"m_Time")) = time;
                            std::vector<ScriptObject*> all = some(requests, 1, [&](ScriptObject& o) { return is(o, u"SHGameAI.SHAIServiceRequestInformation") && !is(o, u"SHGameAI.SHAIServiceRequestInformationEntities"); });
                            for (int32_t i = 0; i < Native::Field<ScriptArray>(m_machine, *around, u"m_Requests").count; i++)
                                all.push_back(Native::Steps::At(Native::Field<ScriptArray>(m_machine, *around, u"m_Requests"), i));
                            for (ScriptObject* o : all)
                            {
                                m_machine.Use(o);
                                As<float>(set(*o, u"m_NextUpdateTime")) = time + float(int32_t(Pick(9)) - 6) * 0.1f, As<bool>(set(*o, u"m_Persistent")) = Pick(3) != 0;
                                if (!is(*o, u"SHGameAI.SHAIServiceRequestInformation"))
                                    continue;
                                const Native::Vector& at = Native::Field<Native::Vector>(m_machine, *body, u"Location");
                                As<Native::Vector>(set(*o, u"m_Position")) = { at.x + float(Pick(600)) - 300.0f, at.y + float(Pick(600)) - 300.0f, at.z + float(Pick(100)) };
                                As<float>(set(*o, u"m_Radius")) = float(100 + Pick(4) * Pick(1000));
                                if (is(*o, u"SHGameAI.SHAIServiceRequestInformationEntities"))
                                    As<bool>(set(*o, u"m_LineCheckTestRequired")) = Pick(2) != 0;
                            }
                            put(service, u"m_Requests", all);
                        }
                    }
                    ScriptObject* const condition = others ? VaryOther(behaves, set, put, *mind, layer, *body, agents, known, command) : behaves ? VaryBehaviour(set, put, *mind, layer, *body, agents, known, command) : judges ? VaryCondition(set, put, *mind, layer, *body, agents, known) : nullptr;
                    const uint32_t first = Pick(4); // 0: only asked; 1: goes on; otherwise it begins
                    if (brain)
                        VaryBrain(set, put, *in(*mind, u"m_Brain"), layer, requests, agents, whole);
                    if (cls == "SHAIServiceResourcesPlayer" || whole_mind)
                        VaryBody(set, put, whole_mind ? *Native::ServiceOf(m_machine, layer, u"Resources") : service, layer, *bridge, *body, agents, known);
                    ScriptObject *offer = nullptr, *const orders = deed.empty() ? nullptr : VaryDeed(deed, set, put, service, layer, *body, agents, known, offer);
                    m_anybody = orders && !offer && !m_monster && Pick(3) == 0;
                    std::string why;
                    const auto native = [&] {
                        PutNatively(puts);
                        for (const auto& [name, what] : known)
                            Native::KeepInMind(m_machine, m_engine, *memory, m_machine.NameFrom(name), what);
                        if (orders)
                        {
                            const Native::Minds::Mind mind{ m_machine, service };
                            struct Disguise
                            {
                                ScriptObject& service;
                                const Native::ObjectType* was;
                                ~Disguise() { service.type = was; }
                            };
                            ScriptObject* action = nullptr;
                            {
                                const Disguise disguise{ service, service.type };
                                if (m_monster)
                                    service.type = &m_world.Type(m_program.Find(m_monster->service));
                                action = offer ? Native::Deeds::Offered(m_machine, m_engine, mind, *orders, *offer) : m_anybody ? Native::Deeds::DeedForAnybody(m_machine, m_engine, service, *orders) : Native::DeedFor(m_machine, m_engine, service, orders);
                            }
                            Native::Field<ScriptObject*>(m_machine, service, u"m_LastAttackAction") = action; // where it can be seen
                            return;
                        }
                        if (judges)
                        {
                            if (!condition)
                                throw Native::NotWritten("a condition that the level does not have");
                            if (behaves)
                            {
                                if (first)
                                    Native::ReplaceSettings(m_machine, *condition), Native::BeginThought(m_machine, m_engine, *condition);
                                if (first < 3)
                                    Native::GoOnThinking(m_machine, m_engine, *condition);
                                return;
                            }
                            if (first)
                                Native::ReplaceSettings(m_machine, *condition), first == 1 ? Native::GoOnJudging(m_machine, m_engine, *condition) : Native::BeginJudging(m_machine, m_engine, *condition);
                            Native::Field<bool>(m_machine, *condition, u"m_Negated") = Native::HoldsAsWanted(m_machine, m_engine, *condition) != Native::Field<bool>(m_machine, *condition, u"m_Negated"); // where it can be seen
                            return;
                        }
                        if (whole_mind)
                            return Native::TickMind(m_machine, m_engine, *mind);
                        if (brain)
                            return whole ? Native::TickBrain(m_machine, m_engine, service) : Native::TickActions(m_machine, m_engine, service);
                        if (!Native::TickServiceOfMind(m_machine, m_engine, service, late))
                            throw Native::NotWritten("the turn of this service");
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        for (const auto& [name, what] : known)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = m_to_guest.at(memory), ctx.r4.u64 = uint64_t(GuestIndex(name)) << 32, ctx.r5.u64 = what ? m_to_guest.at(what) : 0;
                            if (const uint32_t crash = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82CA1AD8)))
                                return crash;
                        }
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = m_to_guest.at(&service);
                        if (orders)
                        {
                            const uint32_t self = ctx.r3.u32;
                            const uint32_t pointer = offer && m_own.data ? m_to_guest.at(m_own.data) + Guest(Native::VariableOf(m_machine, *m_own.data->type, u"m_Data")).offset : 0;
                            if (pointer)
                                Write32(pointer,
                                    Read32(m_to_guest.at(m_own.part) + Guest(Native::VariableOf(m_machine, *m_own.part->type, u"m_AllowedUsers")).offset) + uint32_t(m_own.which) * Guest(*Native::VariableOf(m_machine, *m_own.part->type, u"m_AllowedUsers").element).element_size);
                            ctx.r4.u64 = m_to_guest.at(orders), ctx.r5.u64 = offer ? m_to_guest.at(offer) : 0, ctx.r6.u64 = kArena + 0x100000; // the thing's interface, which is not there
                            const uint32_t crash = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), m_monster ? m_monster->does : m_anybody ? 0x82CE2950 : Read32(Read32(self) + (offer ? 356 : 352))));
                            if (pointer) // the C++ code has a number instead
                                Write32(pointer, uint32_t(Native::NumberOfUser(1, m_own.which)));
                            Write32(self + Guest(Native::VariableOf(m_machine, *service.type, u"m_LastAttackAction")).offset, crash ? 0 : ctx.r3.u32);
                            return crash;
                        }
                        if (judges)
                        {
                            const uint32_t self = m_to_guest.at(condition);
                            uint32_t answer = 0;
                            std::array<uint32_t, 30> maps_before{}; // m_AllowedSimpleActionsMap, and m_AllowedInteractionsMap after it
                            const bool looks_up = behaves && Native::Steps::Is(m_machine, *condition, u"SHGameAI.SHAIBehaviourPlayerCustomizable");
                            const uint32_t map = looks_up ? self + Guest(Native::VariableOf(m_machine, *condition->type, u"m_AllowedSimpleActionsMap")).offset : 0;
                            if (looks_up)
                            {
                                // It looks things up in maps that it made of its lists when it joined its mind, and the lists are others now
                                for (uint32_t i = 0; i < maps_before.size(); i++)
                                    maps_before[i] = Read32(map + 4 * i), Write32(map + 4 * i, 0);
                                for (const uint32_t slot : { 348, 352 })
                                {
                                    PPCContext& joins = NewContext();
                                    joins.r3.u64 = self;
                                    if (const uint32_t crash = RunOriginal(joins, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(self) + slot))))
                                        return crash;
                                }
                            }
                            for (const uint32_t function : { first ? 0x82A759E8 : 0u, first == 1 && !behaves ? Read32(Read32(self) + 328) : first ? Read32(Read32(self) + 320) : 0u, behaves ? first < 3 ? Read32(Read32(self) + 328) : 0u : Read32(Read32(self) + 336) })
                                if (function)
                                {
                                    PPCContext& next = NewContext();
                                    next.r3.u64 = self;
                                    if (const uint32_t crash = RunOriginal(next, PPC_LOOKUP_FUNC(GuestMemory::Base(), function)))
                                        return crash;
                                    answer = next.r3.u32 & 0xFF;
                                }
                            for (uint32_t i = 0; looks_up && i < maps_before.size(); i++) // the C++ code has no such map
                                Write32(map + 4 * i, maps_before[i]);
                            if (behaves)
                                return 0;
                            const auto& negated = Guest(Native::VariableOf(m_machine, *condition->type, u"m_Negated"));
                            Write32(self + negated.offset, (Read32(self + negated.offset) & 0x7FFFFFFF) | (answer ? 0x80000000 : 0));
                            return 0;
                        }
                        if (whole_mind)
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82A75CC0));
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(ctx.r3.u32) + (late && !brain ? 332 : 328))));
                    };
                    // For the place of the aiming mark the original makes a whole view, 8269E2E0, which also takes the picture's effects on to now. Natively that waits for the next picture.
                    m_unset = u"Engine.LocalPlayer.CurrentPPInfo", m_unset_too = u"Engine.LocalPlayer.LevelPPInfo", m_unset_three = u"Engine.PlayerController.LODDistanceFactor";
                    const int outcome = Both(title, std::format("round {}{}", round, deed.empty() || !m_monster ? "" : " of " + Plain(m_monster->service)), service, round, why, native, original, nullptr);
                    m_unset = m_unset_too = m_unset_three = nullptr;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                    if (others)
                        kinds[m_other_kind][outcome < 0 ? 2 : outcome == 0 ? 1 : 0]++;
                    if (bad > 5 && !others)
                        break;
                }
                if (others && !m_only.empty())
                    for (const auto& [name, counts] : kinds)
                        std::printf("KIND %s: %u the same, %u different, %u left out\n", name.c_str(), counts[0], counts[1], counts[2]);
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
