#include "clearing.h"

#include "animation_trees.h"
#include "byte_reader.h"
#include "character_parts.h"
#include "components.h"
#include "diary.h"
#include "face_meshes.h"
#include "game_turn.h"
#include "graded_sounds.h"
#include "interface_films.h"
#include "level_streaming.h"
#include "map_marks.h"
#include "newcomers.h"
#include "notices.h"
#include "particles.h"
#include "pickups.h"
#include "player_animations.h"
#include "player_figure.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "heard_sounds.h"
#include "socket_effects.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "speech.h"
#include "static_cameras.h"
#include "world_loading.h"

#include <algorithm>
#include <memory>
#include <variant>
#include <unordered_map>
#include <unordered_set>

namespace Native
{
    namespace
    {
        constexpr uint32_t kNative = 1u << 26; // in the first half of an object's flags,
        constexpr uint32_t kStays = 0x4000;                      // and in the second

        // Which variables of a type lead to objects: 82377AE8 has the same as a list of numbers for each class (UClass + 340)
        struct Plan
        {
            enum class Kind { kObject, kKept, kObjects, kEach, kDelegate };
            struct Step
            {
                Kind kind = Kind::kObject;
                uint32_t offset = 0, size = 0; // `size` of an element
                std::unique_ptr<Plan> inside{};
            };
            std::vector<Step> steps;
        };

        class Search
        {
        public:
            Search(ScriptMachine& m, EngineState& state) : m_machine(m), m_state(state)
            {
                for (const auto* const levels : { &state.levels, &state.hidden_levels })
                    for (const Level& level : *levels)
                        m_levels.try_emplace(level.object, const_cast<Level*>(&level));
                for (const auto& [component, marks] : state.marks_on)
                    for (const ScriptObject* const mark : marks)
                        m_under.emplace(mark, component);
            }

            std::vector<ScriptObject*> Run()
            {
                ObjectWorld& world = m_machine.World();
                std::vector<ScriptObject*> all;
                for (const auto* const objects : { &world.Objects(), &world.Made() })
                    for (const ScriptObject& one : *objects)
                        if (one.loaded && one.type)
                            all.push_back(const_cast<ScriptObject*>(&one));
                for (ScriptObject* const one : all)
                {
                    const Members flags = Inside(m_machine, *one, u"ObjectFlags");
                    if (IsLeaving(m_machine, *one))
                        MarkGone(m_machine, *one);
                    if ((flags.Get<uint32_t>(u"B") & kStays) || (m_state.always && m_state.always(*one)) || ((flags.Get<uint32_t>(u"A") & kNative) && !one->pending_kill))
                        Reach(one);
                }
                Known();
                while (!m_next.empty())
                {
                    ScriptObject* const one = m_next.back();
                    m_next.pop_back();
                    if (one->loaded && one->type)
                        Follow(PlanOf(*one->type), one->data);
                    Extra(*one);
                }
                std::erase_if(all, [&](const ScriptObject* o) { return m_reached.contains(o); });
                return all;
            }

        private:
            void Reach(const ScriptObject* one)
            {
                if (one && m_reached.insert(one).second)
                    m_next.push_back(const_cast<ScriptObject*>(one));
            }
            void See(ScriptObject*& one) // and forget it if it has gone
            {
                if (one && one->pending_kill)
                    one = nullptr;
                Reach(one);
            }

            const Plan& PlanOf(const ObjectType& type)
            {
                std::unique_ptr<Plan>& plan = m_plans[&type];
                if (!plan)
                    plan = std::make_unique<Plan>(), Add(*plan, type, 0, true);
                return *plan;
            }
            void Add(Plan& plan, const ObjectType& type, uint32_t at, bool whole)
            {
                for (const ObjectType* t = &type; t; t = t->parent)
                    for (const ObjectVariable& v : t->variables)
                        for (uint32_t i = 0; i < v.count; i++)
                            Add(plan, v, at + v.offset + i * v.element_size, whole);
            }
            void Add(Plan& plan, const ObjectVariable& v, uint32_t at, bool whole)
            {
                using enum Plan::Kind;
                switch (v.type)
                {
                case VariableType::Object:
                case VariableType::Component:
                case VariableType::Class:
                case VariableType::Interface:
                {
                    const std::u16string& name = m_machine.World().Names().Text(v.name.index);
                    plan.steps.push_back({ whole && (name == u"Outer" || name == u"ObjectArchetype") ? kKept : kObject, at });
                    break;
                }
                case VariableType::Delegate: plan.steps.push_back({ kDelegate, at }); break;
                case VariableType::Structure: Add(plan, *v.structure, at, false); break;
                case VariableType::Array:
                {
                    auto inside = std::make_unique<Plan>();
                    Add(*inside, *v.element, 0, false);
                    if (!inside->steps.empty())
                        plan.steps.push_back({ kEach, at, v.element->element_size, std::move(inside) });
                    break;
                }
                default: break;
                }
            }

            void Follow(const Plan& plan, std::byte* data)
            {
                for (const Plan::Step& step : plan.steps)
                    switch (std::byte* const at = data + step.offset; step.kind)
                    {
                    case Plan::Kind::kObject: See(*reinterpret_cast<ScriptObject**>(at)); break;
                    case Plan::Kind::kKept: Reach(*reinterpret_cast<ScriptObject**>(at)); break;
                    case Plan::Kind::kDelegate:
                        if (ScriptDelegate& to = *reinterpret_cast<ScriptDelegate*>(at); to.object)
                            if (See(to.object); !to.object)
                                to.function = {};
                        break;
                    default:
                        for (int32_t i = 0; i < reinterpret_cast<ScriptArray*>(at)->count; i++)
                            Follow(*step.inside, reinterpret_cast<ScriptArray*>(at)->data + size_t(i) * step.size);
                    }
            }

            // What an object knows besides its variables
            void Extra(ScriptObject& one)
            {
                if (one.stored && m_machine.Program().IsClass(one.stored)) // 8231F5A0
                    if (const ObjectReference like = std::get<ClassDefinition>(m_machine.Program().Get(one.stored).what).default_object)
                        Reach(m_machine.World().Refer(one.stored.package, like));
                if (const auto it = m_state.surroundings.find(&one); it != m_state.surroundings.end()) // 823E2628
                    for (const ScriptObject* const light : it->second.lights)
                        Reach(light);
                if (const auto it = m_state.uses.find(&one); it != m_state.uses.end()) // 824094E0, 82417390, 82745AC0, 8261C070, 828F07A0, 8290DDF0, 82911CF8
                    for (const ScriptObject* const used : it->second)
                        Reach(used);
                if (const auto it = m_state.meshes.find(&one); it != m_state.meshes.end()) // 827435F0
                {
                    Reach(it->second.bodies);
                    for (const MeshPart& part : it->second.parts)
                        Reach(part.material);
                    const FlyingPieces& flying = it->second.flying;
                    for (const ScriptObject* const one : flying.effects)
                        Reach(one);
                    Reach(flying.own_material), Reach(flying.broken_material);
                }
                if (const auto [from, to] = m_under.equal_range(&one); from != to) // 823AF5E0
                    for (auto it = from; it != to; ++it)
                        Reach(it->second);
                // 826A44B0, 826A3FE8: things that were placed together know of what each of them is a copy. Only the file says so.
                if (one.stored && one.type && one.engine_data && m_machine.Program().IsA(one.type->id, m_together))
                {
                    const Package& from = m_machine.Program().PackageAt(one.stored.package);
                    const auto bytes = from.Data(from.Exports()[size_t(one.stored.object) - 1]);
                    ByteReader in(bytes, bytes.size() - one.engine_data);
                    for (uint32_t left = in.Count(8) * 2; left > 0; left--)
                        Reach(m_machine.World().Refer(one.stored.package, in.I32()));
                }
                if (const auto it = m_levels.find(&one); it != m_levels.end())
                {
                    Level& level = *it->second;
                    for (auto* const list : { &level.actors, &level.graphs, &level.across })
                        for (ScriptObject*& actor : *list)
                            See(actor);
                    for (ScriptObject** const mark : { &level.marks.first_point, &level.marks.last_point, &level.marks.first_cover, &level.marks.last_cover, &level.marks.first_pylon, &level.marks.last_pylon })
                        See(*mark);
                }
            }

            // What the engine itself knows
            void Known()
            {
                EngineState& s = m_state;
                for (ScriptObject* const one : { s.engine, s.world, s.transient, s.audio, s.entities, s.presence, s.saves, s.lines, s.brief_lines })
                    Reach(one);
                for (const Level& level : s.levels)
                    Reach(level.object);
                for (ScriptObject*& sound : s.sounds)
                    See(sound);
            }

            ScriptMachine& m_machine;
            EngineState& m_state;
            const DefinitionId m_together = m_machine.Program().Find(u"Engine.PrefabInstance");
            std::unordered_map<const ScriptObject*, Level*> m_levels;
            std::unordered_multimap<const ScriptObject*, const ScriptObject*> m_under; // a mark: what it lies on
            std::unordered_map<const ObjectType*, std::unique_ptr<Plan>> m_plans;
            std::unordered_set<const ScriptObject*> m_reached;
            std::vector<ScriptObject*> m_next;
        };

        bool IsInTemplate(ScriptMachine& m, const ScriptObject& one)
        {
            for (const ScriptObject* o = &one; o && o->type; o = Field<ScriptObject*>(m, const_cast<ScriptObject&>(*o), u"Outer"))
                if (o->is_template)
                    return true;
            return false;
        }

        void LeaveList(ScriptMachine& m, EngineState& state, const char16_t* list, ScriptObject& one)
        {
            if (state.entities && RemoveQuickly(m, *m.Use(state.entities), list, one))
                Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
        }
        void LeaveInteractions(ScriptMachine& m, EngineState& state, ScriptObject& one) { LeaveList(m, state, u"m_Interactions", one); }
        template <const char16_t* kData> void LeaveSaves(ScriptMachine& m, EngineState& state, ScriptObject& one)
        {
            if (state.saves)
                RemoveFromSaves(m, *m.Use(state.saves), &one, Persons::ClassObject(m, m.Program().Find(kData)));
        }
        void LeaveGlow(ScriptMachine& m, EngineState& state, ScriptObject& one)
        {
            if (state.touched)
                NeverGlow(m, state, *m.Use(state.touched), one);
        }
        void RemoveIfThere(ScriptMachine& m, EngineState& state, ScriptObject* one) // 82B36D58
        {
            if (one && !IsLeaving(m, *one) && Steps::WorldInfo(state)) // once the world has ended, nothing is taken out of it
                RemoveActor(m, state, *one);
        }

        const std::u16string& NameOfThing(ScriptMachine& m, ScriptObject& definition) { return Inside(m, definition, u"m_Data").Get<std::u16string>(u"m_ID"); } // + 60
        void ForgetSpecial(ScriptMachine& m, EngineState& state, ScriptObject& one) // 82C47DE8 and 82C4A890, function 448 of the special effects
        {
            ScriptObject* const game = state.playing && Field<ScriptObject*>(m, one, u"Outer") && !IsInTemplate(m, one) ? GameOf(m, state) : nullptr;
            ScriptObject* const effects = game ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
            if (!effects)
                return;
            const bool lamp = Steps::Is(m, one, u"SHGame.SHUVLightActor"), shelter = Steps::Is(m, one, u"SHGame.SHRainOcclusionActor");
            const char16_t* const list = lamp ? u"UVLightActors" : shelter ? u"SHRainOcclusionActors" : u"SHMaterialModifyingVolumes";
            ScriptArray& all = Field<ScriptArray>(m, *effects, list);
            for (int32_t i = all.count; i-- > 0;)
                if (Steps::At(all, i) == &one)
                    RemoveFromArray(ElementOf(m, *effects, list), all, i, 1);
            for (int32_t i = 0; i < all.count;) // for one that went before, the last takes its place
                if (!Steps::At(all, i))
                {
                    reinterpret_cast<ScriptObject**>(all.data)[i] = Steps::At(all, all.count - 1);
                    ResizeArray(ElementOf(m, *effects, list), all, all.count - 1);
                }
                else
                    i++;
        }

        template <typename Use> void EachOf(ScriptMachine& m, ScriptObject& one, const char16_t* list, Use use) // and then the list is empty
        {
            ScriptArray& all = Field<ScriptArray>(m, one, list);
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const o = m.Use(Steps::At(all, i)))
                    use(*o);
            ResizeArray(ElementOf(m, one, list), all, 0);
        }

        void PersonGoes(ScriptMachine& m, EngineState& state, ScriptObject& person) // 82C19828
        {
            constexpr int32_t kOver = 4; // of an action
            if (!IsInTemplate(m, person))
            {
                EachOf(m, person, u"m_ActiveActions", [&](ScriptObject& action) { Field<int32_t>(m, action, u"m_Status") = kOver; });
                EachOf(m, person, u"m_SpawnedBats", [&](ScriptObject& bat) { RemoveActor(m, state, bat); });
                if (ScriptObject* const sockets = Field<ScriptObject*>(m, person, u"SocketDataInstances"))
                    RemoveSocketEffects(m, state, *m.Use(sockets));
                static constexpr char16_t kData[] = u"SHGame.SHPawnSaveData";
                LeaveSaves<kData>(m, state, person);
                state.death_is_shown = false;
            }
        }

        void PlaceGoes(ScriptMachine& m, EngineState& state, ScriptObject& place) // 82C34DD0
        {
            if (!state.playing || !Field<bool>(m, place, u"m_Valid"))
                return;
            if (Field<uint8_t>(m, place, u"m_SpawnType") == 0)
                LeaveInteractions(m, state, place);
            else if (ScriptObject*& lies = Field<ScriptObject*>(m, place, u"m_Pickup"); lies && !IsInTemplate(m, *lies))
                RemoveIfThere(m, state, lies), lies = nullptr;
            if (const uint8_t now = Field<uint8_t>(m, place, u"m_State"); now == 2 || now == 4)
                LeaveGlow(m, state, place);
            static constexpr char16_t kData[] = u"SHGame.SHPickupFactorySaveData";
            LeaveSaves<kData>(m, state, place);
            if (ScriptObject* const item = m.Use(Field<ScriptObject*>(m, place, u"m_ItemDef")))
                LetGoOfAnimations(m, state, NameOfThing(m, *item));
        }

        struct Farewell
        {
            const char16_t* cls;
            void (*says)(ScriptMachine& m, EngineState& state, ScriptObject& one);
        };
        constexpr char16_t kDoor[] = u"SHGame.DoorSaveData", kAction[] = u"SHGame.ActionPoint2SaveData", kSmash[] = u"SHGame.SmashableActorSaveData", kEntity[] = u"SHGame.EntityBaseSaveData",
                           kArea[] = u"SHGame.SHDamageVolumeSaveData", kFactory[] = u"SHGame.AIPawnFactorySaveData",
                           kPlace[] = u"SHGame.ActionPointSaveData", kPushed[] = u"SHGame.PushableObjectSaveData", kGlass[] = u"SHGame.BreakableGlassSaveData", kRadio[] = u"SHGame.RadioSaveData";
        // In this order; what a class of the engine does comes after its kinds of the game.
        constexpr Farewell kFarewells[] = {
            { u"SHGame.SHGameInfo", GameGoes },
            { u"SHGame.SHPostAsyncTicker", // 82B95750, 82B15180
              [](ScriptMachine& m, EngineState& state, ScriptObject&) {
                  ScriptObject* const glows = m.Use(std::exchange(state.touched, nullptr));
                  if (!glows)
                      return;
                  if (bool& ready = Field<bool>(m, *glows, u"m_Initialized"); ready)
                  {
                      ready = false;
                      for (const char16_t* const list : { u"m_Instigators", u"m_Actors", u"m_Meshes" })
                          ResizeArray(ElementOf(m, *glows, list), Field<ScriptArray>(m, *glows, list), 0);
                  }
                  Inside(m, *glows, u"ObjectFlags").Get<uint32_t>(u"B") &= ~kStays;
              } },
            { u"SHGame.SHPawn", PersonGoes },
            { u"SHGame.SHPawnMinerBase", [](ScriptMachine& m, EngineState& state, ScriptObject& one) { RemoveIfThere(m, state, Field<ScriptObject*>(m, one, u"m_DebrisCaster")); } }, // 82C273A0
            { u"SHGame.SHPickupFactory", PlaceGoes },
            { u"SHGame.SHPickupStack_Weapon", // 82C3C278
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  const ScriptArray& all = Field<ScriptArray>(m, one, u"m_SpawnItem");
                  for (int32_t i = Field<bool>(m, one, u"m_Valid") ? all.count : 0; i-- > 0;)
                      if (ScriptObject* const item = m.Use(InList(m, one, u"m_SpawnItem", all, i).Get<ScriptObject*>(u"m_Def")))
                          LetGoOfAnimations(m, state, NameOfThing(m, *item));
              } },
            { u"SHGame.SHPickupStack", // 82C3B680
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  if (state.playing && Field<bool>(m, one, u"m_Valid"))
                      LeaveInteractions(m, state, one), LeaveGlow(m, state, one);
              } },
            { u"SHGame.Door", LeaveSaves<kDoor> }, // 82B28B28
            { u"SHGame.Door", LeaveInteractions },
            { u"SHGame.ActionPoint2", LeaveSaves<kAction> }, // 82B1C680
            { u"SHGame.ActionPoint2", LeaveInteractions },
            { u"SHGame.SmashableActor", LeaveSaves<kSmash> }, // 82B18178, 82B18558
            { u"SHGame.SmashableActor", LeaveInteractions },
            { u"SHGame.WalkieTalkieTarget", LeaveSaves<kEntity> }, // 82B390E8
            { u"SHGame.ActionPoint", LeaveSaves<kPlace> },         // 82B19808
            { u"SHGame.PushableObject", LeaveSaves<kPushed> },     // 82B30018
            { u"SHGame.BreakableGlass", LeaveSaves<kGlass> },      // 82B2F5E8
            { u"SHGame.Radio", LeaveSaves<kRadio> },               // 82B2F1F8
            { u"SHGame.SHObjective",                               // 82ACBCC0
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  ScriptObject* const page = Field<ScriptObject*>(m, one, u"m_MapComponent") && !IsInTemplate(m, one) ? DiaryPart(m, state, u"Objectives", u"SHGame.Objectives") : nullptr;
                  if (!page)
                      return;
                  ScriptArray& all = Field<ScriptArray>(m, *page, u"Objectives");
                  for (int32_t i = all.count; i-- > 0;)
                      if (Steps::At(all, i) == &one)
                          RemoveFromArray(ElementOf(m, *page, u"Objectives"), all, i, 1);
              } },
            { u"SHGame.SHMapEntity", LeaveInteractions },     // 82ACE288
            { u"SHGame.SHFlamableActor", LeaveInteractions }, // 82B39010
            { u"SHGame.SHTrigger", [](ScriptMachine& m, EngineState& state, ScriptObject& one) { if (state.playing && Field<bool>(m, one, u"m_OfferUse")) LeaveInteractions(m, state, one); } },       // 82C3C598
            { u"SHGame.SHTriggerVolume", [](ScriptMachine& m, EngineState& state, ScriptObject& one) { if (state.playing && Field<bool>(m, one, u"m_OfferUse")) LeaveInteractions(m, state, one); } }, // 82C3CB08
            { u"SHGame.HiddenSoundObject", [](ScriptMachine& m, EngineState& state, ScriptObject& one) { if (Field<bool>(m, one, u"m_Valid")) LeaveList(m, state, u"m_HiddenSounds", one); } },          // 82B2CA48
            { u"SHGame.LocalizationResourceReferencer", // 82C539E8
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  if (!m.World().IsClassDefault(one))
                      GiveUpTexts(m, state, one);
              } },
            { u"SHGame.SHDamageVolume", LeaveSaves<kArea> },                                                                                                                                          // 82C3F990
            { u"SHGame.SHMapVolume", LeaveMapArea },                                                                                                                                                 // 82ACE668
            { u"SHGame.SHDynamicSoundBase",                                                                                                                                                          // 82C695D0
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  if (ScriptObject* const sounds = m.Use(Field<ScriptObject*>(m, one, u"GradeAudioComponent")))
                      HaltGrades(m, state, *sounds);
              } },
            { u"SHGame.PlayerSkeletalMeshActor", // 82C735C8
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) { EndFigure(m, state, one, true); } },
            { u"SHGame.SHUVLightActor", ForgetSpecial }, // 82C47DE8 for all three
            { u"SHGame.SHRainOcclusionActor", ForgetSpecial },
            { u"SHGame.SHMaterialModifyingVolume", ForgetSpecial },
            { u"Engine.LevelStreamingVolume", [](ScriptMachine&, EngineState& state, ScriptObject& one) { std::erase(state.streaming_areas, &one); } }, // 82C566D0
            { u"SHGame.SeqAct_AddInventory",                                                                                                          // 82BFBCB8
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  if (!one.type->by_name.contains({ m.World().Names().Index(u"m_Data"), 0 }))
                      return;
                  if (ScriptObject* const item = m.Use(Inside(m, one, u"m_Data").Get<ScriptObject*>(u"m_ItemDef")))
                      LetGoOfAnimations(m, state, NameOfThing(m, *item));
              } },
            { u"SHGame.SeqAct_AIPawnFactory", LeaveSaves<kFactory> }, // 82C72940
            { u"SHGame.SeqAct_AIPawnFactory",
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  if (int32_t& asked = Field<int32_t>(m, one, u"m_UniqueLoadingID"); asked > 0)
                      ForgetRequest(m, state, asked), asked = 0;
              } },
            { u"SHGame.SeqAct_StaticCamera", EndCamera }, // 82C09470
            { u"SHGame.WetLensCameraComponent", [](ScriptMachine& m, EngineState& state, ScriptObject& one) { if (!IsInTemplate(m, one)) DryLens(m, state, one); } }, // 82C50DB8
            { u"GFxUI.GFxMoviePlayer", ForgetMovie },                                                                                                               // 8298F0F8
            { u"Engine.AnimNodeSequence",                                                                                                                           // 824E4498
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) { EndCameraFilm(m, state, one); } },
            { u"Engine.Actor", RemoveComponents }, // 82B95840
            { u"SHGame.SHMapComponent", LeaveMap }, // 82ACDB18
            { u"Engine.ActorComponent",            // 824AB7F0
              [](ScriptMachine& m, EngineState& state, ScriptObject& one) {
                  if (Field<bool>(m, one, u"bAttached"))
                      DetachComponent(m, state, one);
              } },
            { u"Engine.ParticleSystemComponent", [](ScriptMachine& m, EngineState& state, ScriptObject& one) { StopEffect(m, state, one, true); } }, // 828A9120
            { u"Engine.AudioComponent", RewindSound }, // 8250B9D0
        };

        // Lists and maps of the engine's own that have objects for keys
        template <typename Map> void DropKeys(Map& map, const std::unordered_set<const ScriptObject*>& gone)
        {
            std::erase_if(map, [&](const auto& one) { return gone.contains(one.first); });
        }
        template <typename List> void DropEach(List& list, const std::unordered_set<const ScriptObject*>& gone)
        {
            std::erase_if(list, [&](const auto* one) { return gone.contains(one); });
        }

        void Forget(EngineState& s, const std::unordered_set<const ScriptObject*>& gone)
        {
            const auto lost = [&](const ScriptObject* one) { return gone.contains(one); };
            for (ScriptObject** const one : { &s.current, &s.entities, &s.presence, &s.pickups, &s.saves, &s.touched, &s.impacts, &s.animations, &s.surfaces, &s.blows, &s.noises, &s.foot_steps, &s.lines,
                                              &s.brief_lines, &s.thoughts, &s.followed, &s.arriving.level })
                if (lost(*one))
                    *one = nullptr;
            for (auto* const list : { &s.levels_to_unload, &s.subsystems, &s.spare_bodies, &s.spare_joints, &s.made_meanwhile, &s.sounds, &s.streaming_areas, &s.light_environments, &s.effects_to_show,
                                      &s.drawn_before_interface, &s.drawn_in_view, &s.heard })
                DropEach(*list, gone);
            for (EngineState::Later& group : s.later)
                DropEach(group.actors, gone), DropEach(group.components, gone);
            for (Level& level : s.levels)
                for (auto* const list : { &level.graphs, &level.without_tick, &level.across, &level.shown_walls })
                    DropEach(*list, gone);
            std::erase_if(s.hidden_levels, [&](const Level& level) { return lost(level.object); });
            std::erase_if(s.texts, [&](const auto& one) { return lost(one.second); });
            std::erase_if(s.cameras, [&](const auto& one) { return lost(one.step); });
            std::erase_if(s.smeared, [&](const auto& one) { return lost(one.from) || lost(one.to); });
            std::erase_if(s.wounded, [&](const auto& one) { return lost(one.picture) || lost(one.spot); });
            std::erase_if(s.books.related, [&](const auto& one) { return lost(one.first); });
            std::erase_if(s.setting_texts, [&](const auto& one) { return lost(one.first.first); });
            DropEach(s.levels_to_show, gone);
            DropKeys(s.apart, gone), DropKeys(s.meshes, gone), DropKeys(s.brushes, gone), DropKeys(s.walls, gone), DropKeys(s.wall_parts, gone), DropKeys(s.grounds, gone), DropKeys(s.ground_parts, gone), DropKeys(s.skeletons, gone), DropKeys(s.uses, gone);
            DropKeys(s.brought, gone), DropKeys(s.named_keys, gone), DropKeys(s.action_pictures, gone), DropKeys(s.key_pictures, gone), DropKeys(s.player_keys, gone);
            DropKeys(s.surroundings, gone), DropKeys(s.waters, gone), DropKeys(s.marks_on, gone), DropKeys(s.memories, gone), DropKeys(s.points_wanted, gone), DropKeys(s.counted, gone), DropKeys(s.socket_effects, gone);
            for (auto& [component, marks] : s.marks_on)
                DropEach(marks, gone);
            if (s.faces)
                DropKeys(s.faces->faces, gone), DropKeys(s.faces->sets, gone), DropKeys(s.faces->worn, gone);
            if (s.particles)
                DropKeys(s.particles->emitters, gone), DropKeys(s.particles->seen_from, gone);
            if (s.sound_player)
                DropKeys(s.sound_player->sounds, gone), DropKeys(s.sound_player->rooms, gone), s.sound_player->out.Forget(gone);
            if (s.films)
                DropKeys(s.films->movies, gone), DropKeys(s.films->pictures, gone);
        }
    }

    std::vector<ScriptObject*> FindUnneeded(ScriptMachine& m, EngineState& state) { return Search(m, state).Run(); }

    std::vector<const char16_t*> WhoSaysGoodbye()
    {
        std::vector<const char16_t*> all;
        for (const Farewell& one : kFarewells)
            if (all.empty() || std::u16string_view(all.back()) != one.cls)
                all.push_back(one.cls);
        return all;
    }

    void SayGoodbye(ScriptMachine& m, EngineState& state, const std::vector<ScriptObject*>& unneeded)
    {
        std::vector<std::pair<DefinitionId, decltype(Farewell::says)>> all;
        for (const Farewell& one : kFarewells)
            if (const DefinitionId cls = m.Program().Find(one.cls))
                all.emplace_back(cls, one.says);
        std::unordered_map<const ObjectType*, std::vector<decltype(Farewell::says)>> by_type;
        for (ScriptObject* const one : unneeded)
        {
            const auto [says, is_new] = by_type.try_emplace(one->type);
            if (is_new)
                for (const auto& [cls, what] : all)
                    if (m.Program().IsA(one->type->id, cls))
                        says->second.push_back(what);
            for (const auto what : says->second)
                what(m, state, *one);
        }
    }

    namespace
    {
        void TakeAway(ScriptMachine& m, EngineState& state, const std::vector<ScriptObject*>& all)
        {
            SayGoodbye(m, state, all);
            Forget(state, { all.begin(), all.end() });
            m.World().Unload(all);
        }
    }

    void Clear(ScriptMachine& m, EngineState& state)
    {
        GiveBackLevels(m, state);
        TakeAway(m, state, FindUnneeded(m, state));
    }

    void TakeLeftOvers(ScriptMachine& m, EngineState& state, const std::vector<ScriptObject*>& all)
    {
        std::vector<ScriptObject*> left;
        for (ScriptObject* const one : all)
            for (const ScriptObject* o = one; o && o->loaded && o->type; o = Field<ScriptObject*>(m, const_cast<ScriptObject&>(*o), u"Outer"))
                if (o->pending_kill)
                {
                    left.push_back(one);
                    break;
                }
        if (!left.empty())
            TakeAway(m, state, left);
    }
}
