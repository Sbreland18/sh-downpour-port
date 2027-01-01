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

        // The kind of data that a function called Save or Load wants, if it is one
        ScriptObject* DataForSaving(const std::string& function)
        {
            if (!function.starts_with("SHGame.") || (!function.ends_with(".Save") && !function.ends_with(".Load")))
                return nullptr;
            std::string cls = function.substr(0, function.size() - 5);
            cls = cls == "SHGame.PuzzleManager" ? "SHGame.Puzzle" : cls == "SHGame.SeqAct_AIPawnFactory" ? "SHGame.AIPawnFactory" : cls == "SHGame.SHMapWorker" ? "SHGame.SHMap" : cls == "SHGame.SHPawnCharlesBase" ? "SHGame.SHPawn" : cls;
            cls += "SaveData";
            const Native::DefinitionId id = m_program.Find(std::u16string(cls.begin(), cls.end()));
            for (ScriptObject* o : m_defaults)
                if (id && o->type->id == id && m_world.IsClassDefault(*o))
                    return o;
            return nullptr;
        }

        // Other values in what a thing is to load
        void VaryLoaded(ScriptObject& self, ScriptObject& data, std::vector<Put>& puts)
        {
            const auto put = [&](ScriptObject& o, const ObjectVariable& v) -> std::byte* {
                puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                for (uint32_t i = 0; i < v.count; i++)
                    Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                return puts.back().value->data;
            };
            const auto called = [&](const ObjectVariable& v, const char16_t* name) { return m_world.Names().Text(v.name) == name; };
            const auto lively = [&](const char16_t* cls) { return m_program.IsA(self.type->id, m_program.Find(cls)) && !m_world.IsClassDefault(self); };
            const int32_t count = int32_t(Pick(5));
            if (lively(u"SHGame.SHPawn"))
                As<int32_t>(put(self, *self.type->by_name.at({ m_world.Names().Index(u"Health"), 0 }))) = int32_t(Pick(120));
            if (lively(u"SHGame.SHPawn") && Pick(3) == 0) // as if it were somebody else
                if (ScriptObject* const mind = m_machine.Use(Native::Field<ScriptObject*>(m_machine, self, u"Controller")))
                {
                    As<bool>(put(*mind, *mind->type->by_name.at({ m_world.Names().Index(u"bIsPlayer"), 0 }))) = false;
                    As<uint8_t>(put(self, *self.type->by_name.at({ m_world.Names().Index(u"m_SuperType"), 0 }))) = uint8_t(Pick(3));
                }
            if (lively(u"SHGame.SHMapWorker") && Pick(4)) // most have a list of maps that every player has
            {
                const ObjectVariable& first = *self.type->by_name.at({ m_world.Names().Index(u"FisrtTransientMapIndex"), 0 });
                As<int32_t>(put(self, first)) = int32_t(Pick(uint32_t(Native::Field<ScriptArray>(m_machine, self, u"CollectedMaps").count) + 1));
            }
            for (const Native::ObjectType* type = data.type; type && m_program.Path(type->id) != u"SHGame.SHGameSaveDataContainer"; type = type->parent)
                for (const ObjectVariable& v : type->variables)
                {
                    std::byte* const to = put(data, v);
                    if (v.type == VariableType::Array)
                    {
                        ScriptArray& list = As<ScriptArray>(to);
                        const bool may_be_short = called(v, u"Count") || called(v, u"MaxCount") || called(v, u"Easy") || called(v, u"Normal") || called(v, u"Hard");
                        Native::ResizeArray(*v.element, list, 0), Native::ResizeArray(*v.element, list, may_be_short && Pick(4) == 0 ? int32_t(Pick(uint32_t(count) + 1)) : count);
                        for (int32_t i = 0; i < list.count; i++)
                        {
                            std::byte* const one = list.data + size_t(i) * v.element->element_size;
                            Fill(*v.element, one, 1);
                            if (called(v, u"Records") && Pick(4) && lively(u"SHGame.Mysteries"))
                            {
                                const auto& films = m_live[m_program.Find(Pick(2) ? u"GFxUI.GFxMovieInfo" : u"GFxUI.SwfMovie")];
                                if (!films.empty())
                                    As<std::u16string>(one) = SavedPath(films[Pick(uint32_t(films.size()))]);
                            }
                            if (called(v, u"Tags") && Pick(3))
                                As<std::u16string>(one) = Pick(4) ? u"town,,mine_3,devil's pit," : u",";
                            if (called(v, u"Titles") && Pick(2))
                                if (const auto& all = m_live[m_program.Find(u"SHGame.SHObjective")]; !all.empty())
                                    As<std::u16string>(one) = m_world.Names().Text(Native::Inside(m_machine, *m_machine.Use(all[Pick(uint32_t(all.size()))]), u"Record").Get<ScriptName>(u"TitleId"));
                            if (called(v, u"States"))
                                As<int32_t>(one) = int32_t(Pick(5));
                        }
                    }
                    else if (called(v, u"FirstPage"))
                        As<int32_t>(to) = int32_t(Pick(12)) - 3;
                    else if (called(v, u"m_ActiveCompIndex"))
                        As<int32_t>(to) = lively(u"SHGame.ActionPoint2") ? int32_t(Pick(uint32_t(Native::Field<ScriptArray>(m_machine, self, u"m_CompList").count) + 1)) - 1 : -1;
                    else if (called(v, u"m_Location") && v.type == VariableType::Structure && m_program.IsA(self.type->id, m_program.Find(u"Engine.Actor")))
                    {
                        Native::Vector at = Native::Field<Native::Vector>(m_machine, self, u"Location");
                        at.x += float(Pick(100)) - 50.0f, at.y += float(Pick(100)) - 50.0f;
                        As<Native::Vector>(to) = at;
                    }
                    else if (v.type != VariableType::Object)
                        Fill(v, to, 1);
                    MakeSensible(v, to);
                }
        }

        // What somebody's wounds are like: some spots, in parts of the skin that there are
        void VaryWounds(ScriptObject& wounds, std::vector<Put>& puts)
        {
            const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(name), 0 });
                puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                for (uint32_t i = 0; i < v.count; i++)
                    Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                return puts.back().value->data;
            };
            ScriptObject* const game = Native::GameOf(m_machine, m_engine);
            const ScriptArray& known = Native::Field<ScriptArray>(m_machine, *game, u"m_PawnHitZonesData");
            if (!known.count)
                return;
            const auto parts = [&](int32_t mesh) { return Native::InList(m_machine, *game, u"m_PawnHitZonesData", known, mesh).Get<ScriptArray>(u"Coordinates").count; };
            const int32_t active = Pick(3) ? Native::Field<uint8_t>(m_machine, wounds, u"ActiveMeshIndex") % known.count : int32_t(Pick(uint32_t(known.count)));
            const int32_t here = parts(active);
            As<uint8_t>(put(wounds, u"ActiveMeshIndex")) = uint8_t(active);
            As<bool>(put(wounds, u"DataInitialized")) = Pick(6) != 0;
            As<bool>(put(wounds, u"bRenderHalfFrameRateSwitch")) = Pick(3) != 0;
            As<float>(put(wounds, u"LastPlayersHealth")) = float(Pick(100));
            As<float>(put(wounds, u"HitDecayTime")) = float(Pick(20)) / 100.0f + 0.01f;
            ScriptArray& used = As<ScriptArray>(put(wounds, u"UsedHits"));
            const ObjectVariable& number = *wounds.type->by_name.at({ m_world.Names().Index(u"UsedHits"), 0 })->element;
            Native::ResizeArray(number, used, 0), Native::ResizeArray(number, used, here);
            for (const char16_t* name : { u"InitializedHits", u"InitializedScars" })
            {
                ScriptArray& list = As<ScriptArray>(put(wounds, name));
                const ObjectVariable& element = *wounds.type->by_name.at({ m_world.Names().Index(name), 0 })->element;
                Native::ResizeArray(element, list, 0), Native::ResizeArray(element, list, here ? int32_t(Pick(6)) : 0);
                for (int32_t i = 0; i < list.count; i++)
                {
                    const Native::Members one(m_machine, *element.structure, list.data + size_t(i) * element.element_size);
                    const int32_t which = one.Get<int32_t>(u"Index") = int32_t(Pick(uint32_t(here)));
                    one.Get<float>(u"hitStrength") = float(Pick(100)) / 100.0f;
                    const bool fades = one.Get<bool>(u"fadeoutState") = Pick(2) != 0;
                    one.Get<float>(u"fadeoutStrength") = fades ? float(Pick(100)) / 100.0f : 1.0f;
                    if (name[11] == u'H' && !fades)
                        reinterpret_cast<bool*>(used.data)[which] = true;
                }
            }
            if (ScriptObject* const person = m_machine.Use(Native::Field<ScriptObject*>(m_machine, wounds, u"Outer")); person && m_program.IsA(person->type->id, m_program.Find(u"SHGame.SHPawn")) && !m_world.IsClassDefault(*person))
                As<int32_t>(put(*person, u"Health")) = int32_t(Pick(110));
        }

        // Names of things that there are, in most of what was saved
        void MakeSensible(const ObjectVariable& v, std::byte* to)
        {
            const std::u16string& name = m_world.Names().Text(v.name);
            const auto any = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(cls)];
                return all.empty() ? nullptr : m_machine.Use(all[Pick(uint32_t(all.size()))]);
            };
            const auto path = [&](ScriptObject* o) { return o ? SavedPath(o) : std::u16string(); };
            const auto one = [&](int32_t i) { return Native::Members(m_machine, *v.element->structure, As<ScriptArray>(to).data + size_t(i) * v.element->element_size); };
            if (name == u"PostprocessReferences")
                for (int32_t i = 0; i < As<ScriptArray>(to).count; i++)
                    reinterpret_cast<std::u16string*>(As<ScriptArray>(to).data)[i] = Pick(6) ? path(any(u"Engine.PostProcessChain")) : u"";
            else if (name == u"MusicTrackInfo" && Pick(5))
                Native::Members(m_machine, *v.structure, to).Get<std::u16string>(u"TheSoundCue") = path(any(u"Engine.SoundCue"));
            else if (name == u"AmbientSoundInfo")
                for (int32_t i = 0; i < As<ScriptArray>(to).count; i++)
                {
                    one(i).Get<uint8_t>(u"PlaySoundType") = uint8_t(Pick(6) ? 1 : Pick(4));
                    one(i).Get<std::u16string>(u"TheSoundCue") = Pick(6) ? path(any(u"Engine.SoundCue")) : u"";
                    one(i).Get<std::u16string>(u"TheActor") = Pick(2) ? path(any(u"SHGame.Door")) : u"";
                }
            else if (name == u"m_ItemID")
                for (int32_t i = 0; i < As<ScriptArray>(to).count; i++)
                {
                    std::vector<ScriptObject*> bags = m_live[m_program.Find(u"SHGame.SHInventoryManager")];
                    std::u16string id;
                    if (ScriptObject* const bag = bags.empty() ? nullptr : m_machine.Use(bags[Pick(uint32_t(bags.size()))]); bag && Pick(4))
                        if (const ScriptArray& slots = Native::Field<ScriptArray>(m_machine, *bag, u"m_Slots"); slots.count > 0)
                            if (ScriptObject* const item = m_machine.Use(Native::InList(m_machine, *bag, u"m_Slots", slots, int32_t(Pick(uint32_t(slots.count)))).Get<ScriptObject*>(u"m_Item")))
                                id = Native::Inside(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *item, u"m_Definition")), u"m_Data").Get<std::u16string>(u"m_ID");
                    reinterpret_cast<std::u16string*>(As<ScriptArray>(to).data)[i] = id;
                }
            else if (name == u"m_State")
                As<int32_t>(to) = int32_t(Pick(6));
            else if (name == u"m_Hidden")
                As<int32_t>(to) = int32_t(Pick(6)) - 2;
            else if (name == u"ModelName")
                As<std::u16string>(to) = Pick(4) ? path(any(u"SHGame.SHPlayerPawn") ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *any(u"SHGame.SHPlayerPawn"), u"Mesh")), u"SkeletalMesh")) : nullptr) : Pick(3) ? path(any(u"Engine.SkeletalMesh")) : u"nobody.looks_so";
            else if (name == u"m_MyNamedVariables")
            {
                for (int32_t i = 0; i < As<ScriptArray>(to).count; i++)
                    if (ScriptObject* const variable = any(Pick(3) ? u"Engine.SeqVar_Object" : u"Engine.SequenceVariable"))
                        reinterpret_cast<ScriptName*>(As<ScriptArray>(to).data)[i] = Native::Field<ScriptName>(m_machine, *variable, u"VarName");
            }
            else if (name == u"Health")
                As<float>(to) = float(Pick(1200)) / 10.0f; // with much more than there can be the original never gets done with the wounds
            else if (name == u"EnemySetting" || name == u"InitialState")
                As<uint8_t>(to) = uint8_t(Pick(4));
            else if (name == u"Maps" || name == u"Volumes" || name == u"Components")
            {
                ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                ScriptObject* const maps = game ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker")) : nullptr;
                using Number = Native::EngineState::MapNumber;
                const auto known = [&](const char16_t* list, const char16_t* number) -> Number {
                    const Native::Members all = Native::Inside(m_machine, *maps, list);
                    const ScriptArray &infos = all.Get<ScriptArray>(u"Infos"), &there = all.Get<ScriptArray>(u"Registered");
                    if (there.count && Pick(2))
                        if (ScriptObject* const o = m_machine.Use(Native::Steps::At(there, int32_t(Pick(uint32_t(there.count))))))
                            return Native::Field<Number>(m_machine, *o, number);
                    return infos.count ? all.InList(u"Infos", int32_t(Pick(uint32_t(infos.count)))).Get<Number>(number) : Number{ 1, 2, 3, int32_t(Pick(9)) };
                };
                const auto some_map = [&]() -> ScriptObject* {
                    const auto& all = m_live[m_program.Find(u"SHGame.SHMapVolume")];
                    if (ScriptObject* const area = all.empty() || !Pick(4) ? nullptr : m_machine.Use(all[Pick(uint32_t(all.size()))]))
                        return m_machine.Use(Native::Field<ScriptObject*>(m_machine, *area, u"Map"));
                    return any(Pick(2) ? u"GFxUI.GFxMovieInfo" : u"GFxUI.SwfMovie");
                };
                for (int32_t i = 0; maps && i < As<ScriptArray>(to).count; i++)
                {
                    const Native::Members entry = one(i);
                    if (name == u"Maps")
                    {
                        entry.Get<std::u16string>(u"PathName") = path(some_map());
                        const ScriptArray& texts = entry.Get<ScriptArray>(u"Boundaries");
                        for (int32_t k = 0; k < texts.count; k++)
                            if (const auto& all = m_live[m_program.Find(u"SHGame.SHMapVolume")]; !all.empty() && Pick(2))
                                reinterpret_cast<std::u16string*>(texts.data)[k] = m_world.Names().Text(Native::Field<ScriptName>(m_machine, *m_machine.Use(all[Pick(uint32_t(all.size()))]), u"MapBoundaries"));
                    }
                    else if (name == u"Volumes")
                    {
                        if (Pick(4))
                            entry.Get<Number>(u"VolumeID") = known(u"Volumes", u"VolumeID");
                        entry.Get<std::u16string>(u"MapResource") = Pick(5) ? path(some_map()) : u"";
                    }
                    else
                    {
                        if (Pick(4))
                            entry.Get<Number>(u"ComponentID") = known(u"Components", u"ComponentID");
                        entry.Get<std::u16string>(u"Resource") = Pick(5) ? path(any(Pick(2) ? u"GFxUI.GFxMovieInfo" : u"Engine.Texture2D")) : u"";
                    }
                }
            }
            else if (name == u"Version")
                As<int32_t>(to) = Pick(10) ? 4 : int32_t(Pick(5));
            else if (name == u"PlayerPawn")
                As<bool>(to) = Pick(4) == 0;
            else if (name == u"PawnClassName" || name == u"PawnArchetype")
            {
                const auto& steps = m_live[m_program.Find(u"SHGame.SeqAct_AIPawnFactory")];
                ScriptObject* const step = steps.empty() ? nullptr : m_machine.Use(steps[Pick(uint32_t(steps.size()))]);
                const bool from_step = step && Pick(2);
                ScriptObject* one_of = from_step ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *step, u"m_PawnArchetype")) : any(u"SHGame.SHPawn");
                // What is saved is what somebody was made from, never somebody who is there: the original would share their effects with the new one.
                if (one_of && name == u"PawnArchetype" && !from_step)
                    one_of = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *one_of, u"ObjectArchetype"));
                As<std::u16string>(to) = !Pick(8) ? u"" : !Pick(8) ? u"there.is.none" : one_of ? name == u"PawnArchetype" ? path(one_of) : m_program.Path(one_of->type->id) : u"";
            }
            else if (name == u"Location" || name == u"m_Location")
            {
                if (ScriptObject* const near_by = any(Pick(2) ? u"SHGame.SHPawn" : u"SHGame.SHPickupFactory"); near_by && Pick(6))
                {
                    Native::Vector at = Native::Field<Native::Vector>(m_machine, *near_by, u"Location");
                    at.x += float(Pick(200)) - 100.0f, at.y += float(Pick(200)) - 100.0f, at.z += float(Pick(50));
                    As<Native::Vector>(to) = at;
                }
            }
            else if (name == u"RequiredPackages")
                for (int32_t i = 0; i < As<ScriptArray>(to).count; i++)
                    reinterpret_cast<std::u16string*>(As<ScriptArray>(to).data)[i] = path(any(Pick(2) ? u"Engine.SkeletalMesh" : u"Engine.AnimSet"));
            else if (name == u"m_Slots" || (name == u"m_ItemData" && v.type == VariableType::Structure))
                for (int32_t i = 0; i < (name == u"m_Slots" ? As<ScriptArray>(to).count : 1); i++) // things that lie somewhere in the level
                {
                    const Native::Members item = name == u"m_Slots" ? one(i) : Native::Members(m_machine, *v.structure, to);
                    struct Sort
                    {
                        const char16_t *place, *cls, *kind;
                    };
                    static constexpr Sort kSorts[] = { { u"SHGame.SHPickupFactory_Weapon", nullptr, u"m_XWeaponSpec" }, { u"SHGame.SHPickupFactory_Ammo", u"SHGame.SHInventory_Ammo", u"m_XAmmoDef" },
                                                       { u"SHGame.SHPickupFactory_Medikit", u"SHGame.SHInventory_Medikit", u"m_XMedikitDef" }, { u"SHGame.SHPickupFactory_Gadget", nullptr, nullptr },
                                                       { u"SHGame.SHPickupFactory_Puzzle", u"SHGame.SHInventory_Puzzle", nullptr }, { u"SHGame.SHPickupFactory_Map", u"SHGame.SHInventory_Map", nullptr } };
                    const Sort& sort = kSorts[Pick(6)];
                    ScriptObject* const place = any(sort.place);
                    const auto of = [&](const char16_t* what) { return place ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *place, what)) : nullptr; };
                    item.Get<ScriptObject*>(u"m_Class") = sort.cls ? Native::Persons::ClassObject(m_machine, m_program.Find(sort.cls)) : of(sort.kind ? u"m_ZWeaponClass" : +u"m_ZGadgetClass");
                    item.Get<std::u16string>(u"m_ResCommon") = Pick(12) ? path(of(u"m_ItemDef")) : u"there.is.none";
                    item.Get<std::u16string>(u"m_ResSpecific") = !Pick(12) ? u"there.is.none" : sort.kind ? path(of(sort.kind)) : u"";
                    item.Get<int32_t>(u"m_ItemData") = int32_t(Pick(6));
                }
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

        // A file that the original reads: `bytes`
        uint32_t FileToRead(const std::vector<uint8_t>& bytes)
        {
            constexpr uint32_t kReads = 0x8302FF40;
            const uint32_t file = FileForOriginal();
            PPC_LOOKUP_FUNC(GuestMemory::Base(), kReads) = [](PPCContext& ctx, uint8_t* base) { // 4
                const size_t here = s_place < s_file.size() ? std::min<size_t>(ctx.r5.u32, s_file.size() - s_place) : 0;
                std::memset(base + ctx.r4.u32, 0, ctx.r5.u32), std::memcpy(base + ctx.r4.u32, s_file.data() + s_place, here), s_place += ctx.r5.u32;
            };
            Write32(Read32(file) + 4, kReads);
            Write32(file + 16, 1), Write32(file + 20, 0);
            s_file = bytes, s_place = 0;
            return file;
        }

        // The place of a slot in an order is set only when they are sorted. New ones have what was on the original's stack: here 0.
        void ForgetStack()
        {
            for (ScriptObject* const bag : m_live[m_program.Find(u"SHGame.SHInventoryManager")])
                if (const auto v = bag->type->by_name.find({ m_world.Names().Index(u"m_Slots"), 0 }); v != bag->type->by_name.end() && v->second->type == VariableType::Array)
                    for (uint32_t i = 0, list = m_to_guest.at(bag) + Guest(*v->second).offset; i < Read32(list + 4); i++)
                        if (const uint32_t place = Read32(list) + 12 * i + 8; Read32(place) - (kStackTop - 0x40000) < 0x40000)
                            Write32(place, 0);
        }

        void RunLoads(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kThings, kValues, kWaiting, kWays };
            const char* const names[] = { "a loaded game: things", "a loaded game: the values of a level's scripts", "a loaded game: those who wait to appear" };
            constexpr uint32_t kFiles = 0x83790190; // -31879:400
            uint32_t good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            uint64_t told = 0;
            std::map<std::string, uint32_t> reasons[kWays];
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const manager = Native::SaveManager(m_machine, m_engine);
            if (!info || !m_engine.saves || !manager)
                return;
            ScriptObject* loading = nullptr;
            for (ScriptObject* const o : m_engine.subsystems)
                loading = o && o->type->id == m_program.Find(u"SHGame.LoadingSubsystem") ? m_machine.Use(o) : loading;
            std::vector<std::pair<uint32_t, std::u16string>> packages; // the places of their names, as in RunSaves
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
                std::memset(GuestMemory::Base() + kArena, 0, 0x400000);
                m_random.seed(round), g_runs++;
                const auto& [name_at, name] = packages[n % packages.size()];
                std::vector<Put> puts;
                std::string shown = Plain(name);
                const uint8_t which = uint8_t(Pick(3));
                std::vector<uint8_t> file;
                const auto keep = [&](const Native::SaveWriter& out) {
                    file.resize(out.Bytes().size());
                    std::ranges::transform(out.Bytes(), file.begin(), [](std::byte b) { return uint8_t(b); });
                };
                const auto one = [&](ScriptObject& o, const char16_t* what) -> std::byte* {
                    const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(what), 0 });
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                if (way == kThings)
                {
                    Native::SaveWriter out;
                    const ScriptArray& entries = Native::Field<ScriptArray>(m_machine, *m_engine.saves, u"RegistredEntries");
                    const int32_t count = entries.count ? int32_t(Pick(4)) : 0;
                    out.Int(count), out.Int(0);
                    for (int32_t i = 0; i < count; i++)
                    {
                        const Native::Members entry = Native::InList(m_machine, *m_engine.saves, u"RegistredEntries", entries, int32_t(Pick(uint32_t(entries.count))));
                        ScriptObject *const thing = m_machine.Use(entry.Get<ScriptObject*>(u"Registrator")), *const kind = m_machine.Use(entry.Get<ScriptObject*>(u"Container"));
                        ScriptObject* data = nullptr;
                        for (ScriptObject* const o : m_defaults)
                            if (kind && o->type->id == kind->stored && m_world.IsClassDefault(*o))
                                data = o;
                        if (!thing || !thing->type || !data)
                        {
                            out.Text(u"Class SHGame.NothingSaveData"), out.Text(u"nothing"), out.Int(0);
                            continue;
                        }
                        // What it says is written now, from the data that every such thing has, which is then as before
                        std::vector<Put> all, before, now;
                        VaryLoaded(*thing, *data, all);
                        for (Put& p : all)
                            if (p.object != data)
                                puts.push_back(std::move(p));
                            else
                            {
                                before.push_back({ data, p.variable, std::make_unique<Block>(*p.variable) });
                                for (uint32_t k = 0; k < p.variable->count; k++)
                                    Native::CopyValue(*p.variable, before.back().value->data + size_t(k) * p.variable->element_size, data->data + p.variable->offset + size_t(k) * p.variable->element_size);
                                now.push_back(std::move(p));
                            }
                        PutNatively(now);
                        try
                        {
                            Native::SaveWriter tried;
                            Native::WriteVariables(m_machine, *data, tried);
                        }
                        catch (const Native::NotWritten&) // it speaks of something whose path the native side cannot tell
                        {
                            PutNatively(before);
                            out.Text(u"Class SHGame.NothingSaveData"), out.Text(u"nothing"), out.Int(0);
                            continue;
                        }
                        out.Text(u"Class " + SavedPath(kind)), out.Text(Pick(5) ? SavedPath(thing) : u"there.is.none");
                        Native::WriteVariables(m_machine, *data, out);
                        PutNatively(before);
                        shown += " " + Plain(m_program.Name(data->type->id));
                        told++;
                    }
                    out.Change(4, int32_t(out.Place()));
                    const int32_t needs = int32_t(Pick(3));
                    out.Int(needs);
                    for (int32_t i = 0; i < needs; i++)
                        out.Text(Native::PackageOf(m_machine, m_engine.levels[Pick(uint32_t(m_engine.levels.size()))].object));
                    keep(out);
                    if (Pick(20) == 0)
                        file.resize(Pick(4));
                }
                else if (way == kValues)
                {
                    std::vector<Put> before, now;
                    for (const auto& [cls, value] : { std::pair(u"Engine.SeqVar_Bool", u"bValue"), std::pair(u"Engine.SeqVar_Int", u"IntValue"), std::pair(u"Engine.SeqVar_Float", u"FloatValue"), std::pair(u"Engine.SeqVar_String", u"StrValue") })
                        for (ScriptObject* const o : m_live[m_program.Find(cls)])
                            if (o->type->id == m_program.Find(cls) && Pick(4) == 0)
                            {
                                const ObjectVariable& v = *o->type->by_name.at({ m_world.Names().Index(value), 0 });
                                before.push_back({ o, &v, std::make_unique<Block>(v) }), Native::CopyValue(v, before.back().value->data, o->data + v.offset);
                                now.push_back({ o, &v, std::make_unique<Block>(v) }), Fill(v, now.back().value->data, 0);
                            }
                    Native::SaveWriter out;
                    PutNatively(now);
                    const std::vector<ScriptObject*> events = Native::KeptValues(m_machine, m_engine, name);
                    Native::WriteValues(m_machine, events, out);
                    PutNatively(before);
                    keep(out);
                    for (ScriptObject* const event : events)
                        if (Pick(2))
                            As<int32_t>(one(*event, u"MaxTriggerCount")) = int32_t(Pick(4)), As<int32_t>(one(*event, u"TriggerCount")) = int32_t(Pick(4));
                    // Under which name the original finds it
                    ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist"));
                    ScriptArray& all = As<ScriptArray>(one(list, u"List"));
                    Native::ResizeArray(Native::ElementOf(m_machine, list, u"List"), all, 1);
                    const Native::Members entry = Native::InList(m_machine, list, u"List", all, 0);
                    entry.Get<int32_t>(u"save_type") = 2, entry.Get<std::u16string>(u"ShortPath") = u"20120101010101_07";
                    std::u16string letters = name;
                    for (char16_t& c : letters)
                        c = c >= u'a' && c <= u'z' ? char16_t(c - 32) : c;
                    entry.Get<std::u16string>(u"Path") = u"T_V_" + letters;
                }
                else if (loading)
                {
                    const ObjectVariable& v = *loading->type->by_name.at({ m_world.Names().Index(u"m_SaveDataForLoad"), 0 });
                    puts.push_back({ loading, &v, std::make_unique<Block>(v) });
                    ScriptArray& all = As<ScriptArray>(puts.back().value->data);
                    Native::ResizeArray(*v.element, all, int32_t(Pick(4)));
                    ScriptObject* const data = DataForSaving(Pick(4) ? "SHGame.SHPawn.Load" : "SHGame.SHPickup.Load");
                    VaryLoaded(*data, *data, puts);
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members waits = Native::InList(m_machine, *loading, u"m_SaveDataForLoad", all, i);
                        waits.Get<ScriptObject*>(u"m_Save") = data;
                        waits.Get<std::u16string>(u"m_Level") = Pick(4) ? packages[Pick(uint32_t(packages.size()))].second : u"elsewhere", waits.Get<int32_t>(u"m_SpawningTries") = int32_t(Pick(6));
                    }
                    As<int32_t>(one(*loading, u"m_FrameSpawnedPawnsLimit")) = Pick(8) ? 1 : 0;
                    As<int32_t>(one(*loading, u"m_MaximalSpawningTries")) = int32_t(Pick(6));
                    std::vector<std::u16string> needs;
                    for (const Put& p : puts)
                        if (p.object == data && m_world.Names().Text(p.variable->name) == u"RequiredPackages")
                            for (int32_t i = 0; i < As<ScriptArray>(p.value->data).count; i++)
                                needs.push_back(reinterpret_cast<const std::u16string*>(As<ScriptArray>(p.value->data).data)[i]);
                    const ObjectVariable& list = *loading->type->by_name.at({ m_world.Names().Index(u"m_Prerequisities"), 0 });
                    puts.push_back({ loading, &list, std::make_unique<Block>(list) });
                    ScriptArray& there = As<ScriptArray>(puts.back().value->data);
                    Native::ResizeArray(*list.element, there, int32_t(needs.size()));
                    for (int32_t i = 0; i < there.count; i++)
                    {
                        const Native::Members need = Native::InList(m_machine, *loading, u"m_Prerequisities", there, i);
                        need.Get<std::u16string>(u"m_Name") = needs[size_t(i)], need.Get<ScriptObject*>(u"m_object") = Pick(12) ? data : nullptr;
                    }
                    shown += " " + Plain(m_program.Name(data->type->id));
                }
                else
                    continue;

                bool read = true, their_answer = true;
                ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                const auto native = [&] {
                    m_engine.map_contents = MapContentsFrom(game ? Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker") : nullptr);
                    PutNatively(puts);
                    std::vector<std::byte> bytes(file.size());
                    std::ranges::transform(file, bytes.begin(), [](uint8_t b) { return std::byte(b); });
                    Native::SaveReader in(bytes);
                    if (way == kThings)
                        read = Native::LoadThings(m_machine, m_engine, in, name, Native::LoadFor(which));
                    else if (way == kValues)
                        Native::ReadValues(m_machine, in, Native::KeptValues(m_machine, m_engine, name));
                    else
                        Native::BringWaiting(m_machine, m_engine, *loading);
                };
                const auto original = [&]() -> uint32_t {
                    PutSavedInOriginal(puts);
                    Write32(0x837CE53C + 4, 0); // -31875:-6852
                    const uint32_t reads = way == kWaiting ? 0 : FileToRead(file);
                    const uint32_t files = ReaderForOriginal();
                    static uint32_t s_opened;
                    s_opened = reads;
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FF44) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = s_opened; }; // 24: opens a file
                    Write32(Read32(files) + 24, 0x8302FF44), Write32(kFiles, files);
                    PPCContext& ctx = NewContext();
                    if (way == kThings)
                    {
                        ctx.r3.u64 = m_to_guest.at(m_engine.saves), ctx.r4.u64 = reads, ctx.r5.u64 = name_at, ctx.r6.u64 = which;
                        const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82C601F0));
                        their_answer = m_ctx->r3.u32 != 0;
                        ForgetStack();
                        return failed;
                    }
                    if (way == kValues)
                    {
                        ctx.r3.u64 = m_to_guest.at(manager), ctx.r4.u64 = GuestLevel(name);
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82C599E8));
                    }
                    ctx.r3.u64 = m_to_guest.at(loading);
                    return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82B9F940));
                };
                std::string why;
                const int outcome = Both(names[way], shown, way == kValues ? *manager : way == kWaiting ? *loading : *m_engine.saves, round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (read != their_answer)
                        differ("whether there was anything", std::to_string(their_answer), std::to_string(read));
                });
                good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                if (outcome < 0)
                    reasons[way][why]++;
            }
            for (size_t i = 0; i < kWays; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
            std::printf("%llu things loaded\n", static_cast<unsigned long long>(told));
        }

        // The steps of loading a game that are not about single things (loading_game.h). The map itself is not loaded: only what is asked for is compared.
        void RunLevels(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kRead, kAsk, kThere, kGame, kGoOn, kGoes, kComes, kAllGo, kBegin, kTake, kTick, kWays };
            const char* const names[] = { "a loaded game: which levels", "a loaded game: asks for levels", "a loaded game: whether they are there", "a loaded game: what belongs to no level", "a loaded game: how difficult it is",
                                          "a level goes", "a level comes", "all levels go", "a game begins to load", "a file with a saved game", "a turn of loading" };
            constexpr uint32_t kFiles = 0x83790190, kNamed = 0x83790144;                                       // -31879:400, 324
            constexpr uint32_t kPresent = 0x837CE530, kReturned = 0x837CE508, kAreas = 0x837CE4D8;           // -31875:-6864, -6904, -6952
            constexpr uint32_t kCome = 0x8379018C, kMap = 0x83790188, kSign = 0x83790150, kNextMap = 0x837CDDE4; // -31879:396, 392, 336, -31875:-8732
            constexpr uint32_t kAchievements = 0x837AB7D8;                                                      // -31877:-18472
            constexpr uint32_t kLevelBytes = 0x837CE4C0, kGameBytes = 0x837CE4CC;                              // -31875:-6976, -6964
            constexpr uint32_t kAsks = 0x8379016C, kGoesOn = 0x83790168, kGivesUp = 0x83790180, kBroken = 0x83790184; // -31879:364, 360, 384, 388
            constexpr uint32_t kCancelled = 0x837AC04C;                                                         // -31877:-16308
            uint32_t good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const manager = Native::SaveManager(m_machine, m_engine);
            ScriptObject* const game = Native::GameOf(m_machine, m_engine);
            if (!info || !m_engine.saves || !manager || !game || !m_engine.engine)
                return;
            ScriptObject* some = nullptr; // what is known of a saved game: the class's own object, which stands for each
            for (ScriptObject* const o : m_defaults)
                if (o->type->id == m_program.Find(u"SHGame.SHGameSaveDetails") && m_world.IsClassDefault(*o))
                    some = o;
            const uint32_t self = m_to_guest.at(manager), world = Read32(kWorld);
            std::vector<ScriptObject*> streamed;
            const ScriptArray& all_levels = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
            for (int32_t i = 0; i < all_levels.count; i++)
                if (ScriptObject* const o = m_machine.Use(Native::Steps::At(all_levels, i)))
                    streamed.push_back(o);
            if (streamed.empty() || !some)
                return;
            const auto package = [&](ScriptObject& o) { return Native::Field<ScriptName>(m_machine, o, u"PackageName"); };
            const auto name_of = [&](ScriptName n) { return m_world.Names().Text(n); };

            const auto guest_name = [&](ScriptName n) { // where the original has it
                for (ScriptObject* const o : streamed)
                    if (package(*o) == n)
                        return m_to_guest.at(o) + 60;
                for (uint32_t i = 0; i < Read32(world + 72); i++)
                {
                    uint32_t around = Read32(Read32(world + 68) + 4 * i);
                    while (Read32(around + 40))
                        around = Read32(around + 40);
                    if (NameFrom(around + 44) == n)
                        return around + 44;
                }
                throw std::runtime_error("a level without a name");
            };

            for (uint32_t round = 0; round < m_rounds * kWays; round++)
            {
                if (round % g_parts != g_part)
                    continue;
                const size_t way = round % kWays;
                m_shown = bad[way] ? m_show : 0, g_running = names[way], g_arena = kArena;
                std::memset(GuestMemory::Base() + kArena, 0, 0x400000);
                m_random.seed(round), g_runs++;
                std::vector<Put> puts;
                const auto one = [&](ScriptObject& o, const char16_t* what) -> std::byte* {
                    const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(what), 0 });
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                const uint32_t kFlagsVary = 1 + Pick(3);
                if (way <= kGame)
                    for (ScriptObject* const o : streamed)
                        for (const char16_t* const flag : { u"bShouldBeLoaded", u"bShouldBeVisible", u"bIsVisible" })
                            if (Pick(kFlagsVary) == 0)
                                As<bool>(one(*o, flag)) = Pick(5) != 0;
                const auto want = [&](uint32_t most) {
                    ScriptArray& list = As<ScriptArray>(one(*manager, u"StreamingLevels"));
                    Native::ResizeArray(Native::ElementOf(m_machine, *manager, u"StreamingLevels"), list, int32_t(Pick(most)));
                    for (int32_t i = 0; i < list.count; i++)
                    {
                        const Native::Members entry = Native::InList(m_machine, *manager, u"StreamingLevels", list, i);
                        entry.Get<ScriptName>(u"LevelName") = package(*streamed[Pick(uint32_t(streamed.size()))]);
                        entry.Get<bool>(u"bShouldBeVisible") = Pick(4) != 0, entry.Get<bool>(u"bShouldBeLoaded") = Pick(6) != 0;
                    }
                };
                std::vector<uint8_t> file;
                const auto keep = [&](const Native::SaveWriter& out) {
                    file.resize(out.Bytes().size());
                    std::ranges::transform(out.Bytes(), file.begin(), [](std::byte b) { return uint8_t(b); });
                };
                ScriptObject* level = nullptr; // Engine.Level
                std::u16string name;
                const std::u16string base = u"20120101010101_07";
                std::map<std::u16string, std::vector<uint8_t>> parts; // by their short names
                std::vector<ScriptName> present;
                bool sign = Pick(3) == 0, changes_map = Pick(8) == 0;
                const std::u16string next_map = Pick(3) ? u"SHSuper" : u"SHMenu";
                const uint32_t named = Pick(300);
                const auto part = [&](int32_t kind, const std::u16string& path, const std::u16string& short_path) {
                    ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist"));
                    ScriptArray* all = nullptr;
                    for (const Put& p : puts)
                        if (p.object == &list)
                            all = &As<ScriptArray>(p.value->data);
                    if (!all)
                        all = &As<ScriptArray>(one(list, u"List"));
                    Native::ResizeArray(Native::ElementOf(m_machine, list, u"List"), *all, all->count + 1);
                    const Native::Members entry = Native::InList(m_machine, list, u"List", *all, all->count - 1);
                    entry.Get<int32_t>(u"save_type") = kind, entry.Get<std::u16string>(u"Path") = path, entry.Get<std::u16string>(u"ShortPath") = short_path;
                    entry.Get<int32_t>(u"Size") = 7;
                };
                if (way == kGoes || way == kComes)
                {
                    std::vector<ScriptObject*> loaded;
                    for (const auto& l : m_engine.levels)
                        if (l.object && m_to_guest.contains(l.object))
                            loaded.push_back(l.object);
                    if (loaded.empty())
                        continue;
                    level = loaded[Pick(uint32_t(loaded.size()))], name = Native::PackageOf(m_machine, level);
                    if ((Pick(5) != 0) == (way == kGoes))
                        present.push_back(m_machine.NameFrom(name));
                    for (uint32_t i = Pick(3); i > 0; i--)
                        if (const ScriptName other = package(*streamed[Pick(uint32_t(streamed.size()))]); name_of(other) != name)
                            present.insert(present.begin(), other);
                }
                // What a turn has before it: the levels, the game itself, or things of levels that have come back
                const uint32_t turn = way == kTick ? Pick(4) : 0;
                std::vector<std::pair<ScriptName, int32_t>> returned;
                std::vector<uint8_t> rest;
                int32_t asks = 0, goes_on = 0, gives_up = 0;
                bool is_loading = false;
                std::vector<std::u16string> areas;
                if (way == kTick)
                {
                    is_loading = As<bool>(one(*manager, u"LoadInProgress")) = turn != 3 || Pick(2);
                    asks = turn == 0 ? int32_t(Pick(3)) : 0, goes_on = turn == 1 ? 1 + int32_t(Pick(6) == 0) : 0, gives_up = int32_t(Pick(3));
                    if (turn != 2)
                        want(turn == 1 ? 3 : 5);
                    if (turn == 3)
                        for (uint32_t i = 1 + Pick(3); i > 0; i--)
                            returned.push_back({ package(*streamed[Pick(uint32_t(streamed.size()))]), int32_t(Pick(3)) });
                    if (turn == 1)
                    {
                        for (ScriptObject* const o : streamed) // so that they are there
                        {
                            const bool there = Native::Field<ScriptObject*>(m_machine, *o, u"LoadedLevel");
                            As<bool>(one(*o, u"bIsVisible")) = As<bool>(one(*o, u"bHasBeenAddedToWorld")) = there;
                            As<bool>(one(*o, u"bShouldBeLoaded")) = As<bool>(one(*o, u"bShouldBeVisible")) = there;
                            As<bool>(one(*o, u"bHasLoadRequestPending")) = As<bool>(one(*o, u"bHasUnloadRequestPending")) = false;
                        }
                        ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Savelist"));
                        ScriptArray& all = As<ScriptArray>(one(list, u"List"));
                        Native::ResizeArray(Native::ElementOf(m_machine, list, u"List"), all, 1);
                        reinterpret_cast<ScriptObject**>(all.data)[0] = some;
                        As<std::u16string>(one(*some, u"save_path_short")) = Pick(4) ? base : u"another";
                        As<std::u16string>(one(*manager, u"CurrentFilenameShort")) = base;
                        As<int32_t>(one(*some, u"difficulty_game")) = int32_t(Pick(3));
                        for (ScriptObject* const area : Native::Steps::ActorsOf(m_machine, m_engine, u"Engine.LevelStreamingVolume"))
                        {
                            As<bool>(one(*area, u"bDisabled")) = true;
                            if (Pick(3) == 0)
                                areas.push_back(SavedPath(area));
                        }
                    }
                }
                if (way == kTake)
                    for (uint32_t i = Pick(5); i > 0; i--)
                        part(1, u"T_R_OLD" + std::u16string(1, char16_t(u'0' + i)), u"20120101010101_0" + std::u16string(1, char16_t(u'0' + i)));
                if (way == kTake)
                {
                    // As the original writes it, with a sum over the whole
                    Native::SaveWriter out, about;
                    for (const char16_t* const what : { u"save_name", u"save_map", u"save_path" })
                        As<std::u16string>(one(*some, what)) = Pick(2) ? u"Something" : u"Else";
                    As<int32_t>(one(*some, u"branch_id")) = int32_t(Pick(100));
                    PutNatively(puts);
                    Native::WriteVariables(m_machine, *some, about);
                    Restore(ChangedNatively());
                    out.Int(2);
                    for (int32_t i = 0; i < 5; i++)
                        out.Int(0);
                    out.Int(int32_t(about.Bytes().size()));
                    for (const std::byte b : about.Bytes())
                        out.Byte(uint8_t(b));
                    const int32_t count = int32_t(Pick(6));
                    out.Int(count + 1);
                    for (int32_t i = 0; i <= count; i++)
                    {
                        const std::u16string number(1, char16_t(u'0' + i));
                        out.Int(i == count ? 3 : 1 + int32_t(Pick(2))), out.Text(i == count ? u"T_PART_VISIBILITY" : (Pick(2) ? u"T_R_OLD" : u"T_R_NEW") + number), out.Text(u"20130101010101_1" + number);
                        const uint32_t size = Pick(9000) * Pick(2);
                        out.Int(int32_t(size));
                        for (uint32_t k = 0; k < size; k++)
                            out.Byte(uint8_t(Pick(256)));
                    }
                    keep(out);
                    std::vector<std::byte> bytes(file.size());
                    std::ranges::transform(file, bytes.begin(), [](uint8_t b) { return std::byte(b); });
                    const auto sum = Native::Sha1(bytes);
                    std::ranges::transform(sum, file.begin() + 4, [](auto b) { return uint8_t(b); });
                    if (Pick(8) == 0)
                        file[Pick(uint32_t(file.size()))] ^= 1;
                    if (Pick(12) == 0)
                        file.clear();
                }
                if (way == kRead || (way == kTick && turn == 2))
                {
                    PutNatively(puts);
                    Native::SaveWriter out;
                    if (Native::WriteLevels(m_machine, m_engine, out))
                        keep(out);
                    Restore(ChangedNatively());
                    if (file.empty())
                        continue;
                    if (way == kRead)
                        want(3);
                }
                else if (way == kAsk || way == kThere)
                    want(6);
                else if (way == kGame || (way == kTick && turn == 1))
                {
                    m_engine.map_contents = MapContentsFrom(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker"));
                    Native::SaveWriter out;
                    try
                    {
                        if (Native::WriteGame(m_machine, m_engine, out))
                            keep(out);
                    }
                    catch (const std::exception& e)
                    {
                        left[way]++, reasons[way][e.what()]++;
                    }
                    Restore(ChangedNatively()), ForgetNewObjects();
                    if (file.empty())
                        continue;
                    for (uint32_t i = 0; i < 12; i += 4) // somewhere else
                    {
                        const float at = float(Pick(20000)) - 10000.0f;
                        const uint32_t bits = std::bit_cast<uint32_t>(at);
                        for (uint32_t k = 0; k < 4; k++)
                            file[i + k] = uint8_t(bits >> (24 - 8 * k)), file[12 + i + k] = uint8_t(Pick(256));
                    }
                }
                else if (way == kGoOn)
                {
                    for (const char16_t* const what : { u"difficulty_game", u"difficulty_puzzle", u"world_type" })
                        As<int32_t>(one(*some, what)) = int32_t(Pick(3));
                    As<float>(one(*some, u"save_elapsed")) = float(Pick(100000)) * 0.1f;
                    const int32_t count = int32_t(Pick(6));
                    const auto list = [&](const char16_t* what) -> std::byte* {
                        ScriptArray& a = As<ScriptArray>(one(*some, what));
                        Native::ResizeArray(Native::ElementOf(m_machine, *some, what), a, count);
                        return a.data;
                    };
                    std::byte *const keys = list(u"gamestats_keys"), *const types = list(u"gamestats_types"), *const words = list(u"gamestats_values");
                    const char16_t* const texts[] = { u"12", u"-7", u"3.25", u"some words", u"", u"  8x", u"1e3", u"99999999999" };
                    const char16_t* const about[] = { u"player.spendtime.walk", u"gamesave.x", u"player.progress", u"enemy.killed.Doll", u"Some_12" };
                    for (int32_t i = 0; i < count; i++)
                        reinterpret_cast<std::u16string*>(keys)[i] = about[Pick(5)], reinterpret_cast<int32_t*>(types)[i] = int32_t(Pick(5)), reinterpret_cast<std::u16string*>(words)[i] = texts[Pick(8)];
                    if (Pick(4) == 0)
                        As<bool>(one(*m_engine.engine, u"bShouldCommitPendingMapChange")) = true;
                }
                else if (way == kComes)
                {
                    if (Pick(3))
                    {
                        Native::SaveWriter out;
                        const std::vector<ScriptObject*> events = Native::KeptValues(m_machine, m_engine, name);
                        Native::WriteValues(m_machine, events, out), keep(out);
                        part(2, Native::LevelPart(true, name), base), parts[base] = file;
                    }
                    if (Pick(3))
                    {
                        Native::SaveWriter out;
                        out.Int(0), out.Int(8), out.Int(0), keep(out);
                        part(1, Pick(2) ? Native::LevelPart(false, name) : u"t_r_" + Native::Folded(name), u"20120101010101_08"), parts[u"20120101010101_08"] = file;
                    }
                }
                else if (way == kAllGo || way == kBegin)
                {
                    As<int32_t>(one(*game, u"TownTravel")) = int32_t(Pick(3));
                    for (const char16_t* const path : { u"T_R_TOWN", u"T_V_SEWER", u"T_V_town_2", u"T_PART_VISIBILITY" })
                        if (Pick(2))
                            part(1, path, u"20120101010101_0" + std::u16string(1, char16_t(u'0' + parts.size()))), parts[path] = { 1 };
                    if (Pick(2))
                        As<bool>(one(*manager, u"SaveIconIsShown")) = true;
                    for (uint32_t i = Pick(3); i > 0; i--)
                        present.push_back(package(*streamed[Pick(uint32_t(streamed.size()))]));
                }
                if (way == kBegin)
                {
                    ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Savelist"));
                    ScriptArray& all = As<ScriptArray>(one(list, u"List"));
                    Native::ResizeArray(Native::ElementOf(m_machine, list, u"List"), all, 1 + int32_t(Pick(2)));
                    for (int32_t i = 0; i < all.count; i++)
                        reinterpret_cast<ScriptObject**>(all.data)[i] = i || all.count == 1 ? some : nullptr;
                    As<std::u16string>(one(*some, u"save_name")) = u"Another", As<std::u16string>(one(*some, u"save_path_short")) = base;
                    if (Pick(6) == 0)
                        As<bool>(one(*manager, Pick(2) ? u"SaveInProgress" : +u"LoadInProgress")) = true;
                }

                std::u16string address;
                bool own_answer = true, their_answer = true, silent = false;
                decltype(m_engine.saved.parts) stale;
                for (const Put& p : puts)
                    if (p.object == m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist")))
                        for (int32_t i = 0; i < As<ScriptArray>(p.value->data).count; i++)
                        {
                            const Native::Members entry = Native::InList(m_machine, *p.object, u"List", As<ScriptArray>(p.value->data), i);
                            std::vector<std::byte> bytes;
                            if (const auto it = parts.find(entry.Get<std::u16string>(u"ShortPath")); it != parts.end())
                                for (const uint8_t b : it->second)
                                    bytes.push_back(std::byte(b));
                            stale.push_back({ entry.Get<int32_t>(u"save_type"), entry.Get<std::u16string>(u"Path"), std::move(bytes) });
                        }
                // Those that the console was left with, which nobody here has
                if (ScriptObject* const list = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist")); std::ranges::none_of(puts, [&](const Put& p) { return p.object == list; }))
                {
                    const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *list, u"List");
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members entry = Native::InList(m_machine, *list, u"List", all, i);
                        std::vector<std::byte> bytes(16);
                        if (entry.Get<int32_t>(u"save_type") == 1)
                            bytes[7] = std::byte(8); // no things, and where their list is
                        parts[entry.Get<std::u16string>(u"ShortPath")].assign(16, 0), parts[entry.Get<std::u16string>(u"ShortPath")][7] = uint8_t(bytes[7]);
                        stale.push_back({ entry.Get<int32_t>(u"save_type"), entry.Get<std::u16string>(u"Path"), std::move(bytes) });
                    }
                }
                std::u16string fetched, their_setting;
                const bool was_loaded = m_engine.game_was_loaded;
                const auto native = [&] {
                    m_engine.map_contents = MapContentsFrom(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker"));
                    PutNatively(puts);
                    Native::EngineState::SavedGames& s = m_engine.saved = {};
                    m_engine.setting_texts.clear();
                    m_engine.clear_up = false, m_engine.areas_wait = 0, m_engine.levels_to_show.clear();
                    m_engine.unclean = std::bit_cast<float>(Read32(world + 400));
                    s.parts = stale, s.present = present, s.sign_is_there = sign, s.changes_map = changes_map, s.next_map = next_map, s.named = named;
                    s.returned = returned, s.areas = areas, s.asks_for_levels_in = asks, s.goes_on_in = goes_on, s.gives_up_in = gives_up;
                    s.now = [] { return Native::EngineState::SavedGames::Time{ int32_t(g_clock[0]), int32_t(g_clock[1]), int32_t(g_clock[2]), int32_t(g_clock[3]), int32_t(g_clock[4]), int32_t(g_clock[5]), int32_t(g_clock[6]), int32_t(g_clock[7]) }; };
                    s.go_to = [&](const std::u16string& to) { address = to; };
                    s.fetch = [&](const std::u16string& which) { fetched = which; };
                    s.silence = [&](bool) { silent = true; };
                    std::vector<std::byte> bytes(file.size());
                    std::ranges::transform(file, bytes.begin(), [](uint8_t b) { return std::byte(b); });
                    Native::SaveReader in(bytes);
                    switch (way)
                    {
                    case kRead: Native::ReadLevels(m_machine, m_engine, *manager, in); break;
                    case kAsk: Native::AskForLevels(m_machine, m_engine, *manager); break;
                    case kThere: own_answer = Native::LevelsAreThere(m_machine, m_engine, *manager); break;
                    case kGame: Native::ReadGame(m_machine, m_engine, in); break;
                    case kGoOn: Native::GoOnAs(m_machine, m_engine, *game, *some); break;
                    case kGoes: Native::LevelGoes(m_machine, m_engine, *level); break;
                    case kComes: Native::LevelComes(m_machine, m_engine, *level); break;
                    case kAllGo: Native::AllLevelsGo(m_machine, m_engine); break;
                    case kBegin: own_answer = Native::LoadTheGame(m_machine, m_engine, *manager, base); break;
                    case kTake: Native::TakeSavedGame(m_machine, m_engine, *manager, bytes); break;
                    default:
                        if (turn == 2)
                            s.levels = bytes;
                        else if (turn == 1)
                            s.game = bytes;
                        Native::TickLoading(m_machine, m_engine);
                        break;
                    }
                };
                const auto text = [&](uint32_t at, const std::u16string& t) {
                    const uint32_t letters = Allocate(2 * uint32_t(t.size()) + 2);
                    for (uint32_t i = 0; i < t.size(); i++)
                        GuestMemory::Base()[letters + 2 * i] = uint8_t(t[i] >> 8), GuestMemory::Base()[letters + 2 * i + 1] = uint8_t(t[i]);
                    Write32(at, letters), Write32(at + 4, uint32_t(t.size()) + 1), Write32(at + 8, uint32_t(t.size()) + 1);
                };
                std::vector<Written> theirs;
                const auto original = [&]() -> uint32_t {
                    PutSavedInOriginal(puts);
                    g_written.clear(), g_asked = {};
                    Write32(0x837CE53C + 4, 0); // -31875:-6852
                    Write32(kNamed, named), Write32(kSign, sign), Write32(kMap, changes_map), Write32(kCome, 1);
                    text(kNextMap, next_map);
                    Write32(world + 404, 0), Write32(world + 668, 0), Write32(kAchievements, 0);
                    Write32(0x837ABDF8, was_loaded);
                    for (ScriptObject* const o : streamed)
                        if (ScriptObject* const l = Native::Field<ScriptObject*>(m_machine, *o, u"LoadedLevel"); l && m_to_guest.contains(l))
                            Write32(m_to_guest.at(l) + 676, 0);
                    Write32(kReturned + 4, 0), Write32(kAreas + 4, 0);
                    const uint32_t list = Allocate(8 * uint32_t(present.size()) + 8);
                    for (uint32_t i = 0; i < present.size(); i++)
                    {
                        const uint32_t at = guest_name(present[i]);
                        Write32(list + 8 * i, Read32(at)), Write32(list + 8 * i + 4, Read32(at + 4));
                    }
                    Write32(kPresent, list), Write32(kPresent + 4, uint32_t(present.size())), Write32(kPresent + 8, uint32_t(present.size()) + 1);
                    const uint32_t reads = way == kGoes ? 0 : FileToRead(file);
                    const uint32_t own_files = Read32(kFiles), files = ReaderForOriginal();
                    static uint32_t s_opened;
                    static std::map<std::u16string, std::vector<uint8_t>>* s_parts;
                    s_opened = reads, s_parts = &parts;
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FF44) = [](PPCContext& ctx, uint8_t*) { // 24: opens a file
                        s_file = (*s_parts)[TextAt(ctx.r4.u32)], s_place = 0;
                        ctx.r3.u64 = s_opened;
                    };
                    Write32(Read32(files) + 24, 0x8302FF44), Write32(kFiles, way == kTake ? own_files : files);
                    // Bytes of a file in the original's memory
                    const auto put_bytes = [&](uint32_t at) {
                        const uint32_t to = Allocate(uint32_t(file.size()) + 4);
                        std::ranges::copy(file, GuestMemory::Base() + to);
                        Write32(at, to), Write32(at + 4, uint32_t(file.size())), Write32(at + 8, uint32_t(file.size()));
                    };
                    for (const uint32_t at : { kLevelBytes, kGameBytes, kReturned })
                        Write32(at, 0), Write32(at + 4, 0), Write32(at + 8, 0);
                    for (const uint32_t at : { kGivesUp, kBroken, kAsks, kGoesOn, kCancelled, 0x83790160u })
                        Write32(at, 0);
                    if (way == kTick)
                    {
                        if (turn == 1 || turn == 2)
                            put_bytes(turn == 1 ? kGameBytes : kLevelBytes);
                        const uint32_t back = Allocate(12 * uint32_t(returned.size()) + 12);
                        for (uint32_t i = 0; i < returned.size(); i++)
                        {
                            const uint32_t from = guest_name(returned[i].first);
                            Write32(back + 12 * i, Read32(from)), Write32(back + 12 * i + 4, Read32(from + 4)), Write32(back + 12 * i + 8, uint32_t(returned[i].second));
                        }
                        Write32(kReturned, back), Write32(kReturned + 4, uint32_t(returned.size())), Write32(kReturned + 8, uint32_t(returned.size()) + 1);
                        const uint32_t names_of = Allocate(12 * uint32_t(areas.size()) + 12);
                        for (uint32_t i = 0; i < areas.size(); i++)
                            text(names_of + 12 * i, areas[i]);
                        Write32(kAreas, names_of), Write32(kAreas + 4, uint32_t(areas.size())), Write32(kAreas + 8, uint32_t(areas.size()) + 1);
                        Write32(kAsks, uint32_t(asks)), Write32(kGoesOn, uint32_t(goes_on)), Write32(kGivesUp, uint32_t(gives_up)), Write32(kBroken, gives_up > 0);
                    }
                    const auto call = [&](uint32_t function, uint32_t a, uint32_t b = 0, uint32_t c = 0) {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                    };
                    // The text of setting 54 is somewhere else on each side: as in RunSavedGames
                    ScriptObject* const settings = Native::SettingsOfPlayer(m_machine, m_engine);
                    uint32_t last_saved = 0, before = 0;
                    if (settings)
                    {
                        const uint32_t of = m_to_guest.at(settings) + 64;
                        for (uint32_t i = 0; i < Read32(of + 4) && !last_saved; i++)
                            if (Read32(Read32(of) + 24 * i + 4) == 54)
                                last_saved = Read32(of) + 24 * i + 16, before = Read32(last_saved);
                    }
                    uint32_t failed = 0;
                    g_no_maps = true;
                    switch (way)
                    {
                    case kRead: failed = call(0x82C5B070, self, reads); break;
                    case kAsk: failed = call(0x82C5B900, self); break;
                    case kThere: failed = call(0x82C5B790, self), their_answer = m_ctx->r3.u32 != 0; break;
                    case kGame: failed = call(0x82C5A770, reads), ForgetStack(); break;
                    case kGoOn: failed = call(0x82B68650, m_to_guest.at(game), m_to_guest.at(some)); break;
                    case kGoes: failed = call(0x82C590C0, self + 88, 49, m_to_guest.at(level)); break;
                    case kComes: failed = call(0x82C590C0, self + 88, 48, m_to_guest.at(level)); break;
                    case kAllGo: failed = call(0x82C590C0, self + 88, 49, 0); break;
                    case kTake:
                    {
                        const uint32_t reader = Allocate(64), bytes = Allocate(12);
                        put_bytes(bytes), Write32(reader + 28, bytes);
                        failed = call(0x82C5CFC0, self, reader);
                        break;
                    }
                    case kTick: failed = call(0x82C567B8, self), ForgetStack(); break;
                    default:
                        failed = call(0x82C57EF8, self, [&] { const uint32_t at = Allocate(12); text(at, base); return at; }()), their_answer = m_ctx->r3.u32 != 0;
                        break;
                    }
                    const uint32_t messages = g_warnings;
                    theirs = g_written;
                    for (const Written& w : theirs)
                        if (way == kTake) // told in another way (82C5CDD0), which is only to know when all are there
                            break;
                        else if (const uint32_t broken = failed ? failed : call(0x82C75100, w.callback, Allocate(64)))
                            failed = broken;
                    g_warnings = messages, g_no_maps = false;
                    if (last_saved && Read32(last_saved) != before)
                    {
                        for (uint32_t at = Read32(last_saved); GuestMemory::Read16(at); at += 2)
                            their_setting += char16_t(GuestMemory::Read16(at));
                        Write32(last_saved, before);
                    }
                    return failed;
                };
                std::string why;
                const int outcome = Both(names[way], Plain(name), *manager, round, why, native, original, [&](const Check&, const Differ& differ) {
                    const auto number = [&](const char* what, uint32_t a, uint32_t b) {
                        if (a != b)
                            differ(what, std::to_string(a), std::to_string(b));
                    };
                    const Native::EngineState::SavedGames& s = m_engine.saved;
                    number("the answer", their_answer, own_answer);
                    number("whether what is not needed goes", Read32(world + 404) != 0, m_engine.clear_up);
                    number("how long it was not done", Read32(world + 400), std::bit_cast<uint32_t>(m_engine.unclean));
                    number("whether other levels are wanted", Read32(world + 668), m_engine.areas_wait);
                    number("whether the game was loaded", Read32(0x837ABDF8) != 0, m_engine.game_was_loaded);
                    number("whether achievements are due", Read32(kAchievements) != 0, s.check_achievements);
                    number("whether the sign is there", Read32(kSign) != 0, s.sign_is_there);
                    number("how many names were made", Read32(kNamed), s.named);
                    number("whether all is silent", g_asked.silent, silent);
                    if (const std::u16string own_setting = m_engine.setting_texts.empty() ? u"" : m_engine.setting_texts.begin()->second; their_setting != own_setting)
                        differ("the setting with the name of the file", Plain(their_setting), Plain(own_setting));
                    number("whether a file is asked for", way == kBegin && their_answer, fetched == base);
                    for (ScriptObject* const o : streamed)
                        if (ScriptObject* const l = Native::Field<ScriptObject*>(m_machine, *o, u"LoadedLevel"); l && m_to_guest.contains(l))
                            number("whether a level is to show", Read32(m_to_guest.at(l) + 676) != 0, m_engine.levels_to_show.contains(l));
                    const auto texts = [&](const char* what, const std::vector<std::u16string>& a, const std::vector<std::u16string>& b) {
                        const auto joined = [&](const std::vector<std::u16string>& all) {
                            std::string t;
                            for (const std::u16string& x : all)
                                t += Plain(x) + " | ";
                            return t;
                        };
                        if (a != b)
                            differ(what, joined(a), joined(b));
                    };
                    std::vector<std::u16string> a, b;
                    for (uint32_t i = 0; i < Read32(kPresent + 4); i++)
                        a.push_back(name_of(NameFrom(Read32(kPresent) + 8 * i)));
                    for (const ScriptName n : s.present)
                        b.push_back(name_of(n));
                    texts("the levels that are there", a, b), a.clear(), b.clear();
                    for (uint32_t i = 0; i < Read32(kReturned + 4); i++)
                        a.push_back(name_of(NameFrom(Read32(kReturned) + 12 * i)) + char16_t(u'0' + Read32(Read32(kReturned) + 12 * i + 8)));
                    for (const auto& [n, frames] : s.returned)
                        b.push_back(name_of(n) + char16_t(u'0' + frames));
                    texts("those that have come back", a, b), a.clear(), b.clear();
                    for (uint32_t i = 0; i < Read32(kAreas + 4); i++)
                        a.push_back(GuestText(Read32(kAreas) + 12 * i));
                    b = s.areas, std::ranges::sort(a), std::ranges::sort(b);
                    texts("the areas", a, b);
                    const size_t cut = address.find(u'?');
                    // What else is in the address of the present map stays in that of the next one: here that is whoever loads it
                    std::erase_if(g_asked.map, [&](const std::u16string& option) { return option.starts_with(u"Name=") || option.starts_with(u"Team="); });
                    texts("the map", g_asked.map, address.empty() ? std::vector<std::u16string>{} : std::vector<std::u16string>{ address.substr(0, cut), address.substr(cut + 1) });
                    number("in how many turns levels are asked for", Read32(kAsks), uint32_t(s.asks_for_levels_in));
                    number("in how many turns it goes on", Read32(kGoesOn), uint32_t(s.goes_on_in));
                    if (way == kTick || way == kTake)
                        number("in how many turns it is given up", Read32(kGivesUp), uint32_t(s.gives_up_in));
                    number("the levels that are read", Read32(kLevelBytes + 4), way == kTake || !s.levels ? 0 : uint32_t(s.levels->size()));
                    if (way != kTick || turn != 2) // the original asks for its file
                        number("the game that is read", Read32(kGameBytes + 4), !s.game ? 0 : uint32_t(s.game->size()));
                    if (way == kGoes || way == kTake)
                    {
                        std::vector<std::vector<uint8_t>> own;
                        for (const auto& p : s.parts)
                            if (way == kTake || std::ranges::none_of(stale, [&](const auto& before) { return before.kind == p.kind && before.name == p.name && before.bytes == p.bytes; }))
                                own.push_back({}), std::ranges::transform(p.bytes, std::back_inserter(own.back()), [](std::byte x) { return uint8_t(x); });
                        if (way == kTake) // each that the original writes, wherever it is in the list, which is compared as well
                        {
                            for (const Written& w : theirs)
                                number("whether a part of the file is there", 1, std::ranges::count(own, w.bytes) > 0);
                            return;
                        }
                        number("how many parts", uint32_t(theirs.size()), uint32_t(own.size()));
                        for (size_t i = 0; i < std::min(own.size(), theirs.size()); i++)
                            if (own[i] != theirs[i].bytes)
                                differ("a part", std::to_string(theirs[i].bytes.size()) + " bytes", std::to_string(own[i].size()) + " bytes");
                    }
                });
                m_engine.saved = {}, m_engine.game_was_loaded = was_loaded, m_engine.clear_up = false, m_engine.areas_wait = 0, m_engine.levels_to_show.clear();
                good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                if (outcome < 0)
                    reasons[way][why]++;
            }
            for (size_t i = 0; i < kWays; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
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
            m_engine.memories = Memories(); // `Replant` does so only after a run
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
                    As<bool>(one(*manager, Pick(2) ? u"SaveInProgress" : +u"LoadInProgress")) = true;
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
                m_engine.saved = {}, m_engine.saving = false, g_room = false;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0, refused += outcome == 1 && !saved;
                if (outcome < 0)
                    reasons[why]++;
            }
            Report(kName, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            std::printf("%llu bytes of whole saved games the same, %u times nothing was to be saved\n", static_cast<unsigned long long>(bytes), refused);
        }
