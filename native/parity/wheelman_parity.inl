// Part of ParityTest (script_test.cpp): the big Wheelman (wheelman.cpp) and the deadly lightning (lethal_lightning.cpp). No snapshot has either, so the values that their
// classes begin with are used, with the body of a person who is there, and with things to pick up, sounds and effects of the level.

        void RunWheelman(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto living = [&](const char16_t* cls, const std::function<bool(ScriptObject&)>& fits = {}) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* const o : m_live[m_program.Find(cls)])
                    if (o && m_to_guest.contains(o) && (!fits || fits(*m_machine.Use(o))))
                        all.push_back(m_machine.Use(o));
                return all;
            };
            const auto pattern_of = [&](const char16_t* cls) -> ScriptObject* {
                const Native::DefinitionId id = m_program.Find(cls);
                ScriptObject* const o = id ? m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, id)) : nullptr;
                return o && m_to_guest.contains(o) ? m_machine.Use(o) : nullptr;
            };
            const auto part_of = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const std::vector<ScriptObject*> people = living(u"SHGame.SHPawn", [&](ScriptObject& o) { ScriptObject* const mesh = part_of(o, u"Mesh"); return mesh && m_program.IsA(mesh->type->id, m_program.Find(u"OurGameAnim.AnimSkelMeshComponent")) && Native::FirstStage(m_machine, *mesh); });
            const std::vector<ScriptObject*> things = living(u"SHGame.SHPickup", [&](ScriptObject& o) { ScriptObject* const item = part_of(o, u"m_Item"); return item && part_of(*item, u"m_Definition"); });
            const std::vector<ScriptObject*> cues = living(u"Engine.SoundCue"), systems = living(u"Engine.ParticleSystem"), waves = living(u"Engine.ForceFeedbackWaveform"), meshes = living(u"Engine.SkeletalMesh"), sets = living(u"Engine.AnimSet");
            const std::vector<ScriptObject*> bolts = living(u"Engine.SkeletalMeshActor", [&](ScriptObject& o) { return part_of(o, u"SkeletalMeshComponent") != nullptr; });
            std::vector<ScriptObject*> holders;
            for (const ScriptObject* o : SocketHolders())
                if (!SocketEffectsOf(m_to_guest.at(o)).empty())
                    holders.push_back(m_by_address.at(m_to_guest.at(o)));
            ScriptObject *const boss = pattern_of(u"SHGame.SHPawnBoss_WheelmanBigBase"), *const sky = pattern_of(u"SHGame.SHFxLethalLightning");
            ScriptObject* const controller = Native::FirstPlayer(m_machine, m_engine);
            ScriptObject* const player = controller ? part_of(*controller, u"Pawn") : nullptr;
            if (m_list)
                std::printf("the big Wheelman: %zu persons, %zu things, %zu sounds, %zu effects, %zu shakes, %zu bodies for lightning, %zu holders\n", people.size(), things.size(), cues.size(), systems.size(), waves.size(), bolts.size(), holders.size());
            if (!boss || !sky || !player || people.empty() || holders.empty() || cues.empty() || systems.empty())
                return;
            GiveNames({ u"Tele1", u"Bash1", u"Bash2", u"BashAttackBlend", u"BlindedReactionBlend", u"TAParticles", u"TABlast", u"LightningEff", u"LoopingElectric", u"Attack", u"BashAttackDamage1", u"BashAttackDamage2", u"BashAttackDamage3", u"TeleCharge",
                        u"TeleDischarge", u"TeleInterrupt", u"ElectricCharge", u"ElectricDischarge", u"ElectricInterrupt", u"Bash", u"BashInterrupt" });
            enum What { kThrows, kCalls, kBashes, kTurns, kHears, kIsTold, kSky, kSkyCalled, kWhats };
            constexpr const char* kTitles[] = { "boss: begins to throw", "boss: begins with lightning", "boss: begins to bash", "boss: turns", "boss: is hurt", "boss: an animation tells", "boss: deadly lightning", "boss: lightning at a place" };
            constexpr const char16_t* kAttacks[] = { u"SHGame.WheelmanActionAttackTelekinetic", u"SHGame.WheelmanActionAttackElectrical", u"SHGame.WheelmanActionAttackBash" };
            for (int what = 0; what < kWhats; what++)
            {
                const char* const title = kTitles[what];
                if (m_only.starts_with("boss:") && std::string(title).find(m_only.substr(5)) == std::string::npos)
                    continue;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds && bad <= 8; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name);
                        for (const Put& one : puts)
                            if (one.object == &o && one.variable == &v)
                                return one.value->data;
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        for (uint32_t i = 0; i < v.count; i++)
                            Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                        return puts.back().value->data;
                    };
                    const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };
                    const auto any = [&](const std::vector<ScriptObject*>& all) -> ScriptObject* { return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))]; };
                    const auto list = [&](ScriptObject& o, const char16_t* name, int32_t count, const std::function<void(int32_t, std::byte*)>& fill) {
                        ScriptArray& all = As<ScriptArray>(set(o, name));
                        const ObjectVariable& element = Native::ElementOf(m_machine, o, name);
                        Native::ResizeArray(element, all, 0), Native::ResizeArray(element, all, count);
                        for (int32_t i = 0; i < count; i++)
                            fill(i, all.data + size_t(i) * element.element_size);
                    };
                    const auto inside = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, Native::Inside(m_machine, o, name).Type(), set(o, name)); };
                    const auto chance = [&](ScriptObject& o, const char16_t* name, float low, float high) {
                        const Native::Members one = inside(o, name);
                        one.Get<float>(u"m_Value") = some(low, high), one.Get<float>(u"m_PM") = some(0, high * 0.3f), one.Get<float>(u"m_TossedValue") = some(low, high);
                        one.Get<bool>(u"m_TossOnce") = Pick(2), one.Get<bool>(u"m_Tossed") = Pick(2);
                    };
                    std::vector<float> times(1 + Pick(4));
                    for (float& seconds : times)
                        seconds = Pick(5) ? some(0.005f, 0.05f) : some(0, 0.5f);

                    // Deadly lightning
                    const auto types_of = [&](int32_t count) {
                        list(*sky, u"AvailableLightningTypes", count, [&](int32_t, std::byte* to) {
                            const Native::Members one(m_machine, *Native::ElementOf(m_machine, *sky, u"AvailableLightningTypes").structure, to);
                            one.Get<ScriptObject*>(u"SkelMesh") = any(meshes), one.Get<ScriptObject*>(u"AnimSet") = any(sets), one.Get<std::u16string>(u"AnimName") = u"Attack";
                            one.Get<ScriptObject*>(u"ParSystem") = Pick(6) ? any(systems) : nullptr, one.Get<float>(u"Time_DurationVisible") = some(0, 1);
                        });
                        list(*sky, u"AvailableSoundCues", 1 + int32_t(Pick(4)), [&](int32_t, std::byte* to) { As<ScriptObject*>(to) = Pick(12) ? any(cues) : nullptr; });
                        As<ScriptObject*>(set(*sky, u"PreParticleSystem")) = Pick(6) ? any(systems) : nullptr;
                        for (const char16_t* const wave : { u"RumbleWaveTemplate", u"StrikeWaveTemplate" })
                            As<ScriptObject*>(set(*sky, wave)) = Pick(4) ? any(waves) : nullptr;
                    };
                    ScriptObject& info = *Native::Steps::WorldInfo(m_engine);
                    const float now = Native::Field<float>(m_machine, info, u"TimeSeconds");
                    if (what == kSky || what == kSkyCalled || what == kTurns)
                        types_of(Pick(12) ? 1 + int32_t(Pick(4)) : 0);
                    if (what == kSky)
                    {
                        const int32_t types = As<ScriptArray>(set(*sky, u"AvailableLightningTypes")).count;
                        const Native::Vector at = Native::Field<Native::Vector>(m_machine, *player, u"Location");
                        std::vector<ScriptObject*> free = bolts;
                        list(*sky, u"ActiveLightnings", types ? int32_t(Pick(4)) : 0, [&](int32_t, std::byte* to) {
                            const Native::Members one(m_machine, *Native::ElementOf(m_machine, *sky, u"ActiveLightnings").structure, to);
                            const float reach = Pick(2) ? 100.0f : 1000.0f;
                            one.Get<Native::Vector>(u"Position") = { at.x + some(-reach, reach), at.y + some(-reach, reach), at.z + some(-100, 100) };
                            one.Get<float>(u"Time_Spawned") = now - some(0, 2);
                            one.Get<uint8_t>(u"State") = free.empty() ? 0 : uint8_t(Pick(3));
                            if (one.Get<uint8_t>(u"State"))
                            {
                                const uint32_t which = Pick(uint32_t(free.size()));
                                one.Get<ScriptObject*>(u"SpawnedLightning") = free[which], free.erase(free.begin() + which);
                                As<Native::Vector>(set(*one.Get<ScriptObject*>(u"SpawnedLightning"), u"Location")) = one.Get<Native::Vector>(u"Position");
                            }
                            one.Get<int32_t>(u"LightningTypeIdx") = int32_t(Pick(uint32_t(types))), one.Get<ScriptObject*>(u"RumbleWave") = Pick(4) ? any(waves) : nullptr, one.Get<ScriptObject*>(u"ImpactSound") = Pick(8) ? any(cues) : nullptr;
                            one.Get<float>(u"MinimumDamage") = some(0, 10), one.Get<float>(u"MaximumDamage") = some(0, 60), one.Get<float>(u"DamageRadius") = some(0, 400), one.Get<bool>(u"DamageDelt") = Pick(4) == 0;
                        });
                        As<float>(set(*sky, u"LightningPrePhaseDuration")) = some(0, 1);
                        As<bool>(set(*sky, u"bGenerateRandomLightning")) = Pick(3) != 0, As<bool>(set(*sky, u"bAlwaysVisible")) = Pick(30) == 0;
                        As<float>(set(*sky, u"Time_LastLightningGenerated")) = now - some(0, 3), As<float>(set(*sky, u"Time_AverageLightningDelay")) = some(0, 2);
                        As<float>(set(*sky, u"RangeAroundPlayer")) = some(0, 1000);
                        for (const char16_t* const amount : { u"MinimumPlayerDamage", u"MaximumPlayerDamage", u"MaximumPlayerDamageDistance" })
                            As<float>(set(*sky, amount)) = some(0, 100);
                    }
                    const Native::Vector place = Native::Field<Native::Vector>(m_machine, *player, u"Location") + Native::Vector{ some(-500, 500), some(-500, 500), some(-50, 50) };
                    const float radius = some(0, 300), most = some(0, 100), least = some(0, 20);

                    // The boss, in the body of somebody else
                    ScriptObject &someone = *any(people), &mesh = *part_of(someone, u"Mesh"), &holder = *any(holders);
                    ScriptObject* const target = Pick(3) && &someone != player ? player : any(people);
                    const int which = what < kTurns ? what : int(Pick(3));
                    ScriptObject* const attack = pattern_of(kAttacks[which]);
                    ScriptObject* hurt = nullptr;
                    size_t told = 0;
                    if (what != kSky && what != kSkyCalled)
                    {
                        if (!attack)
                        {
                            left++, reasons["no attack"]++;
                            continue;
                        }
                        for (const char16_t* const part : { u"Mesh", u"CylinderComponent", u"CollisionComponent", u"WorldInfo", u"m_HitEffect" })
                            As<ScriptObject*>(set(*boss, part)) = Native::Field<ScriptObject*>(m_machine, someone, part);
                        const Native::Vector at = Native::Field<Native::Vector>(m_machine, someone, u"Location");
                        As<Native::Vector>(set(*boss, u"Location")) = at, As<Native::Rotator>(set(*boss, u"Rotation")) = { 0, int32_t(Pick(65536)) - 32768, 0 };
                        As<ScriptObject*>(set(mesh, u"Owner")) = boss;
                        As<ScriptObject*>(set(*boss, u"SocketDataInstances")) = &holder;
                        // Nodes with the names that he looks for
                        std::vector<const char16_t*> moves{ u"Tele1", u"Bash1", u"Bash2" }, mixes{ u"BashAttackBlend", u"BlindedReactionBlend" };
                        for (ScriptObject* const one : Native::NodesBelow(m_machine, part_of(mesh, u"Animations")))
                        {
                            if (!one || !m_to_guest.contains(one))
                                continue;
                            const bool plays = m_program.IsA(m_machine.Use(one)->type->id, m_program.Find(u"OurGameAnim.AnimNodeCustomSequence")), mixes_two = m_program.Path(one->type->id) == u"Engine.AnimNodeBlend";
                            if (auto& names = plays ? moves : mixes; (plays || mixes_two) && !names.empty() && Pick(what == kHears ? 2 : 6) == 0)
                                As<ScriptName>(set(*one, u"NodeName")) = m_machine.NameFrom(names.back()), names.pop_back();
                        }
                        if (ScriptObject* const shape = part_of(mesh, u"SkeletalMesh"))
                        {
                            const ScriptArray& sockets = Native::Field<ScriptArray>(m_machine, *shape, u"Sockets");
                            for (int32_t i = 0; i < 3 && i < sockets.count; i++)
                                if (ScriptObject* const socket = Native::Steps::At(sockets, i); socket && Pick(8))
                                    As<ScriptName>(set(*m_machine.Use(socket), u"SocketName")) = m_machine.NameFrom(std::array{ u"BashAttackDamage1", u"BashAttackDamage2", u"BashAttackDamage3" }[size_t(i)]);
                        }
                        const auto effects = SocketEffectsOf(m_to_guest.at(&holder));
                        for (size_t i = 0; i < effects.size(); i++)
                            if (Pick(4))
                                As<ScriptName>(set(*m_machine.Use(effects[i].what), u"DataName")) = m_machine.NameFrom(std::array{ u"TAParticles", u"TABlast", u"LightningEff", u"LoopingElectric", u"Attack" }[Pick(5)]);
                        told = Pick(uint32_t(effects.size()));
                        if (what == kIsTold && Pick(8))
                            As<ScriptName>(set(*m_machine.Use(effects[told].what), u"DataName")) = m_machine.NameFrom(std::array{ u"TAParticles", u"LightningEff", u"Attack" }[size_t(which)]);

                        // The attack
                        const auto number = [&](const char16_t* name, float low, float high) { As<float>(set(*attack, name)) = some(low, high); };
                        As<ScriptObject*>(set(*attack, u"m_Target")) = Pick(12) ? target : nullptr;
                        As<int32_t>(set(*attack, u"m_Status")) = Pick(10) ? 2 : int32_t(Pick(5));
                        number(u"m_PredictionTime", 0, 0.5f);
                        if (which == 0)
                        {
                            list(*attack, u"m_ItemIDs", 1 + int32_t(Pick(4)), [&](int32_t, std::byte* to) {
                                ScriptObject* const thing = any(things);
                                As<std::u16string>(to) = thing ? Native::Inside(m_machine, *part_of(*part_of(*thing, u"m_Item"), u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID") : std::u16string(u"Attack");
                            });
                            chance(*attack, u"m_RotationSpeedAxis", 0, 5), chance(*attack, u"m_RotationSpeedCentre", 0, 3), chance(*attack, u"m_TimeForItemReadying", 0, 2), chance(*attack, u"m_ThrowingSpeed", 0, 3000), chance(*attack, u"m_DistanceFromCentre", 50, 600);
                            const Native::Members count = inside(*attack, u"m_NumberOfItems");
                            count.Get<int32_t>(u"m_MinValue") = int32_t(Pick(3)), count.Get<int32_t>(u"m_MaxValue") = 3 + int32_t(Pick(5)), count.Get<bool>(u"m_TossOnce") = Pick(2), count.Get<bool>(u"m_Tossed") = Pick(2), count.Get<int32_t>(u"m_TossedValue") = int32_t(Pick(6));
                            number(u"m_ItemCollectionSpeed", 0, 1500), As<Native::Vector>(set(*attack, u"m_CentreOffset")) = { some(-100, 100), some(-100, 100), some(0, 300) };
                        }
                        else if (which == 1)
                        {
                            chance(*attack, u"m_TotalAttackTime", 0, 3);
                            number(u"m_AttackBoltsPerSecond", 0, 40), number(u"m_DamageRadius", 0, 300), number(u"m_MaximumDamage", 0, 60), number(u"m_MinimumDamage", 0, 20), number(u"m_Distance", 0, 800), number(u"m_PositionFeather", 0, 200),
                                number(u"m_HeightFeather", 0, 300), number(u"m_NoisePlaybackSpeed", 0, 300);
                            As<int32_t>(set(*attack, u"m_Angle")) = 1 + int32_t(Pick(180));
                            list(*attack, u"m_NoiseLayers", int32_t(Pick(4)), [&](int32_t, std::byte* to) {
                                const Native::Members layer(m_machine, *Native::ElementOf(m_machine, *attack, u"m_NoiseLayers").structure, to);
                                layer.Get<float>(u"mAplitude") = some(0, 1), layer.Get<int32_t>(u"mMinTime") = 1 + int32_t(Pick(50)), layer.Get<int32_t>(u"mMaxTime") = 52 + int32_t(Pick(200));
                            });
                        }
                        else
                            number(u"m_Damage", 0, 60), number(u"m_KnockDownRadius", 0, 300), number(u"m_SmallDamageRadius", 0, 600);

                        // In the middle of something
                        if (what >= kTurns)
                        {
                            As<uint8_t>(set(*boss, u"m_AttackState")) = Pick(12) ? uint8_t(which + 1) : uint8_t(Pick(4));
                            As<ScriptObject*>(set(*boss, u"m_MainAttackAction")) = attack;
                            ScriptObject* const sub = Pick(3) ? pattern_of(u"SHGame.PawnActionAttackName") : nullptr;
                            if (sub)
                                As<int32_t>(set(*sub, u"m_Status")) = Pick(12) ? 1 + int32_t(Pick(2)) : 4;
                            As<ScriptObject*>(set(*boss, u"m_SubAttackAction")) = sub;
                            As<bool>(set(*boss, u"m_AttackTrigger")) = what == kIsTold ? Pick(6) == 0 : Pick(6) != 0;
                            list(*boss, u"m_ActiveActions", int32_t(Pick(2)), [&](int32_t, std::byte* to) { As<ScriptObject*>(to) = attack; });
                        }
                        As<ScriptObject*>(set(*boss, u"m_TargetActor")) = target;
                        for (const char16_t* const flag : { u"m_BashAttackCanShift", u"m_CanBreakAttack" })
                            As<bool>(set(*boss, flag)) = Pick(4) != 0;
                        As<bool>(set(*boss, u"m_IsBreakingAttack")) = Pick(5) == 0;
                        if (target != &someone)
                        {
                            const float reach = Pick(2) ? 200.0f : 800.0f;
                            As<Native::Vector>(set(*target, u"Location")) = { at.x + some(-reach, reach), at.y + some(-reach, reach), at.z + some(-20, 20) };
                            if (Pick(2))
                                As<Native::Vector>(set(*target, u"Velocity")) = { some(-300, 300), some(-300, 300), 0 };
                        }
                        std::vector<ScriptObject*> blends = living(u"Engine.AnimNodeBlend", [&](ScriptObject& o) { return part_of(o, u"SkelComponent") == &mesh; });
                        if (Pick(4))
                            As<ScriptObject*>(set(*boss, u"m_BashAttackBlendNode")) = any(blends);
                        if (Pick(2))
                            As<ScriptObject*>(set(*boss, u"m_BlindedReactionBlend")) = any(blends);
                        As<float>(set(*boss, u"m_BashAttackMin")) = some(0, 200), As<float>(set(*boss, u"m_BashAttackMax")) = some(201, 800);
                        As<float>(set(*boss, u"m_NextObjectDelay")) = some(-1, 0.1f), As<float>(set(*boss, u"m_TelekeneticTimeout")) = some(0, 1.5f), As<float>(set(*boss, u"m_ElectricAttackTimer")) = some(0, 2);
                        As<float>(set(*boss, u"m_RotationSpeed")) = some(-3, 3), As<float>(set(*boss, u"m_RotationRadius")) = some(0, 600), As<Native::Vector>(set(*boss, u"m_RotationOffset")) = { some(-100, 100), some(-100, 100), some(0, 300) };
                        As<float>(set(*boss, u"m_RotationNoiseTimer")) = some(0, 2000), As<float>(set(*boss, u"m_RotationNoiseSpeed")) = some(0, 200);
                        if (which == 1 && what == kTurns)
                            for (uint32_t i = 0; i < 2048; i++)
                                reinterpret_cast<float*>(set(*boss, u"m_RotationNoise"))[i] = some(-1, 1);
                        // His things
                        std::vector<ScriptObject*> free = things;
                        int32_t up = 0;
                        const auto fill = [&](const char16_t* name, int32_t count, bool flies) {
                            list(*boss, name, std::min(count, int32_t(free.size())), [&](int32_t, std::byte* to) {
                                const Native::Members one(m_machine, *Native::ElementOf(m_machine, *boss, name).structure, to);
                                const uint32_t k = Pick(uint32_t(free.size()));
                                one.Get<ScriptObject*>(u"Object") = Pick(15) ? free[k] : nullptr;
                                ScriptObject& thing = *free[k];
                                free.erase(free.begin() + k);
                                one.Get<Native::Vector>(u"RotationAxis") = { some(-1, 1), some(-1, 1), some(-1, 1) }, one.Get<float>(u"RotationSpeed") = some(0, 5), one.Get<float>(u"TimeOffset") = some(0, 6.28f);
                                if (!flies)
                                    return;
                                one.Get<bool>(u"Activated") = Pick(3) != 0, one.Get<bool>(u"Thrown") = one.Get<bool>(u"Activated") && Pick(2);
                                one.Get<Native::Vector>(u"Velocity") = { some(-2000, 2000), some(-2000, 2000), some(-500, 500) };
                                up += one.Get<bool>(u"Activated");
                                const float reach = Pick(2) ? 150.0f : 600.0f;
                                As<Native::Vector>(set(thing, u"Location")) = { at.x + some(-reach, reach), at.y + some(-reach, reach), at.z + some(0, 200) };
                            });
                        };
                        fill(u"m_ActiveObjects", what == kIsTold ? 0 : int32_t(Pick(5)), true);
                        fill(u"m_UsableObjects", Pick(3) ? 16 + int32_t(Pick(4)) : int32_t(Pick(6)), false);
                        As<int32_t>(set(*boss, u"m_NumActiveObjects")) = Pick(4) ? up : int32_t(Pick(5));
                        if (what == kHears)
                        {
                            hurt = pattern_of(Pick(3) ? u"SHGame.PawnActionDamage" : u"SHGame.PawnActionBlindedStart");
                            if (hurt)
                                As<int32_t>(set(*hurt, u"m_Status")) = int32_t(Pick(3));
                        }
                    }
                    const bool around_effect = what == kTurns && which == 0 && Pick(2), started = Pick(8) != 0;
                    const auto native = [&] {
                        PutNatively(puts);
                        if (around_effect)
                            Native::Inside(m_machine, *boss, u"m_TAEffect").Get<int32_t>(u"Dummy") = int32_t(told) + 1;
                        if (what <= kBashes || what == kHears)
                            Native::WheelmanDoes(m_machine, m_engine, *boss, what == kHears ? *hurt : *attack);
                        else if (what == kIsTold)
                            Native::TellWheelman(m_machine, m_engine, *boss, holder, told, started);
                        else if (what == kSkyCalled)
                            Native::StrikeDeadly(m_machine, m_engine, *sky, place, radius, most, least);
                        else
                            for (const float seconds : times)
                                if (what == kSky)
                                    Native::TickLethalLightning(m_machine, m_engine, *sky);
                                else
                                    Native::TickWheelman(m_machine, m_engine, *boss, seconds);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        constexpr uint32_t kEffect = 2200; // of his m_TAEffect
                        const uint32_t self = m_to_guest.at(what == kSky || what == kSkyCalled ? sky : boss), effect = Read32(Read32(m_to_guest.at(&holder) + 88) + 4 * uint32_t(told));
                        if (around_effect)
                            Write32(self + kEffect, effect);
                        const size_t again = what == kTurns || what == kSky ? times.size() : 1;
                        for (size_t i = 0; i < again; i++)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = self, ctx.f1.f64 = double(times[i]);
                            if (what <= kBashes || what == kHears)
                                ctx.r4.u64 = m_to_guest.at(what == kHears ? hurt : attack);
                            else if (what == kIsTold)
                                ctx.r4.u64 = effect, ctx.r5.u64 = started;
                            else if (what == kSkyCalled) // 82C415A8: std r4,256(r1); std r5,264(r1)
                            {
                                const auto word = [](float v) { return uint64_t(std::bit_cast<uint32_t>(v)); };
                                ctx.r4.u64 = word(place.x) << 32 | word(place.y), ctx.r5.u64 = word(place.z) << 32;
                                ctx.f1.f64 = double(radius), ctx.f2.f64 = double(most), ctx.f3.f64 = double(least);
                            }
                            constexpr uint32_t kFunctions[] = { 0x82C2B968, 0x82C2B968, 0x82C2B968, 0x82C2A3F8, 0x82C2B968, 0x82C29D00, 0x82C417A0, 0x82C415A8 };
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kFunctions[what])))
                                return code;
                        }
                        return 0;
                    };
                    if (what == kHears && !hurt)
                    {
                        left++, reasons["nothing to hear"]++;
                        continue;
                    }
                    std::string why;
                    const int outcome = Both(title, "round " + std::to_string(round) + ", attack " + std::to_string(which) + (around_effect ? " around an effect" : ""), what == kSky || what == kSkyCalled ? *sky : *boss, round, why, native, original, nullptr); // the original answers nothing
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
