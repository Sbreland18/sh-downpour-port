#include "things_loaded.h"

#include "curves.h"
#include "level_steps.h"
#include "player_animations.h"
#include "rain.h"
#include "sequences.h"
#include "weapon_breaks.h"

#include <algorithm>
#include <span>
#include <string>

namespace Native
{
    using Steps::As;
    using Steps::Is;

    namespace
    {
        ScriptObject* Of(ScriptMachine& m, ScriptObject& thing, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, thing, name)); }

        ScriptObject& Needed(ScriptObject* o, const char* what)
        {
            if (!o)
                throw ScriptError(what);
            return *o;
        }

        bool IsExample(ScriptMachine& m, const ScriptObject& thing) // the default of a class, or a part of one
        {
            for (const ScriptObject* o = &thing; o; o = o->type ? m.Use(Field<ScriptObject*>(m, *const_cast<ScriptObject*>(o), u"Outer")) : nullptr)
                if (m.World().IsClassDefault(*o))
                    return true;
            return false;
        }

        // Only one of the two signs in the editor is shown
        void ShowSign(ScriptMachine& m, ScriptObject& thing, bool valid)
        {
            if (ScriptObject* const good = Of(m, thing, u"m_GSprite"))
                Field<bool>(m, *good, u"HiddenEditor") = !valid;
            if (ScriptObject* const bad = Of(m, thing, u"m_BSprite"))
                Field<bool>(m, *bad, u"HiddenEditor") = valid;
        }

        bool WeaponWorks(ScriptMachine& m, ScriptObject& weapon) // 82AFD390
        {
            const int32_t lasts = Field<int32_t>(m, weapon, u"m_Durability");
            if (lasts < 0)
                return false;
            const auto hits = [&](const Members& attack, int32_t wears_at_least) {
                return attack.Get<int32_t>(u"m_HitDamage") >= 1 && (lasts == 0 || attack.Get<int32_t>(u"m_WearOut") >= wears_at_least);
            };
            const Members fire = Inside(m, weapon, u"m_XFire"), melee = Inside(m, weapon, u"m_XMelee"), thrown = Inside(m, weapon, u"m_XThrow");
            return (!fire.Get<bool>(u"m_Allowed") || hits(fire, 0)) && (!melee.Get<bool>(u"m_Allowed") || (hits(melee.Inside(u"m_Attack"), 1) && hits(melee.Inside(u"m_PowerAttack"), 1))) &&
                   (!thrown.Get<bool>(u"m_Allowed") || hits(thrown, 1));
        }

        bool PlaceIsRight(ScriptMachine& m, ScriptObject& place) // function 232
        {
            ScriptObject* const thing = Of(m, place, u"m_ItemDef"); // 82C35960
            if (!thing || !IsWhole(m, *thing))
                return false;
            if (Is(m, place, u"SHGame.SHPickupFactory_Weapon")) // 82C3A9B8
            {
                ScriptObject* const spec = Of(m, place, u"m_XWeaponSpec");
                return Field<ScriptObject*>(m, place, u"m_ZWeaponClass") && spec && FitsTogether(m, *spec) && WeaponWorks(m, *m.Use(Inside(m, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")));
            }
            if (Is(m, place, u"SHGame.SHPickupFactory_Ammo")) // 82C3A440
            {
                ScriptObject* const box = Of(m, place, u"m_XAmmoDef");
                return box && Field<int32_t>(m, *box, u"m_ShellsNum") > 0;
            }
            if (Is(m, place, u"SHGame.SHPickupFactory_Medikit")) // 82C3A5E8
            {
                ScriptObject* const kit = Of(m, place, u"m_XMedikitDef");
                if (!kit)
                    return false;
                const int32_t harm = Field<int32_t>(m, *kit, u"m_ModDamage");
                return ((harm >= 1 && harm <= 100) || Field<int32_t>(m, *kit, u"m_ModHealth") >= 1) && (!Field<ScriptObject*>(m, *kit, u"m_Effect") || Field<float>(m, *kit, u"m_Duration") > 0.0f);
            }
            if (Is(m, place, u"SHGame.SHPickupFactory_Gadget")) // 82C3A478
                return Field<ScriptObject*>(m, place, u"m_ZGadgetClass") != nullptr;
            if (Is(m, place, u"SHGame.SHPickupFactory_Map")) // 82C3A548
            {
                const ScriptArray& maps = Inside(m, place, u"m_MapDef").Get<ScriptArray>(u"m_Maps");
                ScriptObject* const* const first = reinterpret_cast<ScriptObject* const*>(maps.data);
                return std::any_of(first, first + maps.count, [](const ScriptObject* map) { return map != nullptr; });
            }
            if (Is(m, place, u"SHGame.SHPickupFactory_Mystery")) // 82C3A8E0
            {
                const Members shown = Inside(m, place, u"m_GfxSettings");
                return Inside(m, place, u"m_MysteryDef").Get<ScriptObject*>(u"m_GfxMovie") && shown.Get<ScriptObject*>(u"m_MoviePlayerClass") && shown.Get<ScriptObject*>(u"m_RenderTexture");
            }
            return true;
        }

        void NeedsAnimations(ScriptMachine& m, EngineState* state, ScriptObject& thing) // 82BF5AD0
        {
            if (state)
                HoldAnimations(m, *state, Inside(m, thing, u"m_Data").Get<std::u16string>(u"m_ID"), 0);
        }

        void PlaceLoaded(ScriptMachine& m, ScriptObject& place, EngineState* state) // 82C34C50
        {
            const bool valid = PlaceIsRight(m, place);
            Field<bool>(m, place, u"m_Valid") = valid; // 82C35198
            ShowSign(m, place, valid);
            Field<uint8_t>(m, place, u"m_State") = 0;
            Field<ScriptObject*>(m, place, u"m_Model") = Field<ScriptObject*>(m, place, u"m_DynLightEnv") = nullptr; // 82C35A10
            const ScriptArray& parts = Field<ScriptArray>(m, place, u"Components");
            for (int32_t i = parts.count; i-- > 0;)
            {
                ScriptObject* const part = m.Use(reinterpret_cast<ScriptObject**>(parts.data)[i]);
                if (part && Is(m, *part, u"Engine.SkeletalMeshComponent"))
                    Field<ScriptObject*>(m, place, u"m_Model") = part;
                else if (part && Is(m, *part, u"Engine.DynamicLightEnvironmentComponent"))
                    Field<ScriptObject*>(m, place, u"m_DynLightEnv") = part;
            }
            if (valid)
                NeedsAnimations(m, state, *Of(m, place, u"m_ItemDef"));
        }

        void StackLoaded(ScriptMachine& m, ScriptObject& stack, EngineState* state) // 82C3B418, 82C3C070
        {
            bool valid = false;
            const bool weapons = Is(m, stack, u"SHGame.SHPickupStack_Weapon");
            const auto one = [&](int32_t i, const char16_t* name) { return m.Use(InList(m, stack, u"m_SpawnItem", Field<ScriptArray>(m, stack, u"m_SpawnItem"), i).Get<ScriptObject*>(name)); };
            const int32_t count = weapons ? Field<ScriptArray>(m, stack, u"m_SpawnItem").count : 0;
            if (weapons) // 82C3C3B0
            {
                valid = count > 0;
                for (int32_t i = 0; valid && i < count; i++)
                {
                    ScriptObject *const thing = one(i, u"m_Def"), *const spec = one(i, u"m_Spec");
                    valid = thing && IsWhole(m, *thing) && spec && FitsTogether(m, *spec);
                }
            }
            Field<bool>(m, stack, u"m_Valid") = valid; // 82C3BC58
            ShowSign(m, stack, valid);
            for (int32_t i = count; valid && i-- > 0;)
                NeedsAnimations(m, state, *one(i, u"m_Def"));
        }

        void GlassLoaded(ScriptMachine& m, ScriptObject& glass) // 82B2F530, 82B2F988
        {
            const Members made_of = Inside(m, glass, u"m_Assets");
            const bool valid = made_of.Get<ScriptObject*>(u"m_MeshNormal") && made_of.Get<ScriptObject*>(u"m_EffectGfx") && made_of.Get<ScriptObject*>(u"m_EffectSfx");
            Field<bool>(m, glass, u"m_Valid") = valid;
            ShowSign(m, glass, valid);
            Field<int32_t>(m, glass, u"m_Durability") = Inside(m, glass, u"m_Settings").Get<int32_t>(u"m_Durability");
        }

        void RangeLoaded(ScriptMachine& m, ScriptObject& step) // 82C0C168
        {
            int32_t& version = Field<int32_t>(m, step, u"VersionNum");
            if (version == 0)
            {
                const Members before = Inside(m, step, u"Range"), now = Inside(m, step, u"RangeNew");
                if (before.Type().size != 4 * sizeof(float) || now.Type().size != 5 * sizeof(float))
                    throw ScriptError("a range that is not made of numbers");
                const float* const old = reinterpret_cast<const float*>(before.Data());
                float* const to = reinterpret_cast<float*>(now.Data());
                to[0] = old[0], to[1] = 360.0f, to[2] = old[1], to[3] = old[3], to[4] = old[2];
                version = 1;
            }
            if (version == 1)
                Field<uint8_t>(m, step, u"DirectionSpecifier") = Field<bool>(m, step, u"IgnoreFlashlight") ? 1 : 0, version = 2;
        }

        // 82C32CF8, and function 444 of the special effects, 82C4A7C8
        void SpecialLoaded(ScriptMachine& m, ScriptObject& thing, EngineState* state)
        {
            if (!state || !state->playing || !Field<ScriptObject*>(m, thing, u"Outer") || IsExample(m, thing))
                return;
            ScriptObject* const info = Steps::WorldInfo(*state);
            ScriptObject* const game = info ? As(m, Of(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
            ScriptObject* const effects = game ? Of(m, *game, u"SHSpecialEffects") : nullptr;
            if (!effects)
                return;
            const bool shelter = Is(m, thing, u"SHGame.SHRainOcclusionActor");
            const char16_t* const list = Is(m, thing, u"SHGame.SHUVLightActor") ? u"UVLightActors" : shelter ? u"SHRainOcclusionActors" : u"SHMaterialModifyingVolumes";
            ScriptArray& all = Field<ScriptArray>(m, *effects, list);
            InsertInArray(ElementOf(m, *effects, list), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = &thing;
            if (shelter)
                Shelter(m, *state, thing, Field<ScriptObject*>(m, *effects, u"SceneRainEffect"));
        }

        void WorldLoaded(ScriptMachine& m, ScriptObject& info) // 825FD568
        {
            Field<bool>(m, info, u"bBlockActors") = true;
            float& less = Inside(m, info, u"DefaultPostProcessSettings").Get<float>(u"Scene_Desaturation");
            less = less < 0.0f ? 0.0f : std::min(less, 1.0f);
            ScriptArray& levels = Field<ScriptArray>(m, info, u"StreamingLevels");
            ScriptObject** const first = reinterpret_cast<ScriptObject**>(levels.data);
            std::stable_partition(first, first + levels.count, [&](ScriptObject* level) { return level && Is(m, *m.Use(level), u"Engine.LevelStreamingAlwaysLoaded"); });
        }

        void TerrainLoaded(ScriptMachine& m, const EngineState& state, ScriptObject& ground) // 8290D270. What it prepares for drawing stands in its file
        {
            ScriptArray& parts = Field<ScriptArray>(m, ground, u"Components");
            for (int32_t i = parts.count; i-- > 0;)
                if (ScriptObject* const part = m.Use(reinterpret_cast<ScriptObject**>(parts.data)[i]); part && Is(m, *part, u"Engine.TerrainComponent"))
                    RemoveFromArray(ElementOf(m, ground, u"Components"), parts, i, 1);
            const ScriptArray& pieces = Field<ScriptArray>(m, ground, u"TerrainComponents");
            for (int32_t i = 0; i < pieces.count; i++)
                if (ScriptObject* const piece = m.Use(reinterpret_cast<ScriptObject**>(pieces.data)[i]))
                {
                    constexpr std::pair<const char16_t*, const char16_t*> kSame[] = { { u"CastShadow", u"bCastShadow" }, { u"bCastDynamicShadow", u"bCastDynamicShadow" }, { u"bForceDirectLightMap", u"bForceDirectLightMap" },
                        { u"BlockRigidBody", u"bBlockRigidBody" }, { u"bAcceptsDynamicLights", u"bAcceptsDynamicLights" } };
                    for (const auto& [to, from] : kSame)
                        Field<bool>(m, *piece, to) = Field<bool>(m, ground, from);
                    const Members channels = Inside(m, *piece, u"LightingChannels");
                    CopyValues(channels.Type(), channels.Data(), Inside(m, ground, u"LightingChannels").Data());
                    Field<ScriptObject*>(m, *piece, u"PhysMaterialOverride") = Field<ScriptObject*>(m, ground, u"TerrainPhysMaterialOverride");
                }
            const int32_t steps = Field<int32_t>(m, ground, u"CollisionTesselationLevel") = Field<int32_t>(m, ground, u"MaxTesselationLevel");
            // 82911068: a piece that is nothing but a hole goes
            const auto its = state.grounds.find(&ground);
            const std::span<const uint8_t> about = its == state.grounds.end() ? std::span<const uint8_t>{} : its->second.places;
            const int32_t wide = Field<int32_t>(m, ground, u"NumVerticesX"), deep = Field<int32_t>(m, ground, u"NumVerticesY");
            for (int32_t i = 0; i < pieces.count; i++)
                if (ScriptObject*& piece = reinterpret_cast<ScriptObject**>(pieces.data)[i]; m.Use(piece))
                {
                    const auto part = [&](const char16_t* name) { return Field<int32_t>(m, *piece, name); };
                    const int32_t left = part(u"SectionBaseX"), top = part(u"SectionBaseY"), right = left + part(u"SectionSizeX") * steps, bottom = top + part(u"SectionSizeY") * steps;
                    bool whole = false;
                    for (int32_t y = top; y < bottom && !whole; y++)
                        for (int32_t x = left; x < right && !whole; x++)
                        {
                            const int32_t at = wide * (y < 0 ? 0 : std::min(y, deep - 1)) + (x < 0 ? 0 : std::min(x, wide - 1));
                            if (at < 0 || size_t(at) >= about.size())
                                throw ScriptError("a piece of ground outside of the ground");
                            whole = !(about[size_t(at)] & 1);
                        }
                    if (!whole)
                        piece = nullptr;
                }
        }

        void MirrorLoaded(ScriptMachine& m, ScriptObject& mirror, EngineState& state) // 826B7458
        {
            ScriptObject*& made = Field<ScriptObject*>(m, mirror, u"ReflectMaterialInst");
            const auto shows = [&] { // 826B7710
                if (ScriptObject* const capture = Of(m, mirror, u"SceneCapture"); capture && made && Is(m, *capture, u"Engine.SceneCaptureReflectComponent"))
                    SetMaterialTexture(m, *made, m.NameFrom(u"ScreenTex"), Field<ScriptObject*>(m, *capture, u"TextureTarget"));
            };
            shows();
            if (ScriptObject* const usual = state.engine ? Of(m, *state.engine, u"SceneCaptureReflectActorMaterial") : nullptr; usual && !made) // 826B7570
                if ((made = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr)))
                    Inside(m, *made, u"ObjectFlags").Get<int32_t>(u"A") |= 0x4000, Field<ScriptObject*>(m, *made, u"Parent") = usual;
            if (ScriptObject* const glass = Of(m, mirror, u"StaticMesh"); glass && made)
            {
                ScriptArray& own = Field<ScriptArray>(m, *glass, u"Materials");
                if (own.count == 0)
                    InsertInArray(ElementOf(m, *glass, u"Materials"), own, 0, 1);
                reinterpret_cast<ScriptObject**>(own.data)[0] = made;
            }
            shows();
        }

        void TrackLoaded(ScriptMachine& m, ScriptObject& track) // of a film
        {
            if (Is(m, track, u"Engine.InterpTrackSound") || Is(m, track, u"SHGame.InterpTrackSpeech")) // 82C54818, 825E0DF0: as loud and as high as it is
            {
                const Members curve = Inside(m, track, u"VectorTrack");
                if (ScriptArray& points = curve.Get<ScriptArray>(u"Points"); points.count == 0)
                {
                    InsertInArray(curve.ElementOf(u"Points"), points, 0, 1);
                    curve.InList(u"Points", 0).Get<Vector>(u"OutVal") = { 1, 1, 1 };
                }
            }
            else if (Is(m, track, u"Engine.InterpTrackAnimControl")) // 825DF4F8
            {
                const ScriptArray& all = Field<ScriptArray>(m, track, u"AnimSeqs");
                for (int32_t i = 0; i < all.count; i++)
                    if (float& speed = InList(m, track, u"AnimSeqs", all, i).Get<float>(u"AnimPlayRate"); speed < 0.001f)
                        speed = 1.0f;
            }
            else if (Is(m, track, u"Engine.InterpTrackFloatMaterialParam") || Is(m, track, u"Engine.InterpTrackVectorMaterialParam")) // 825E2150
                if (ScriptObject* const only = Field<ScriptObject*>(m, track, u"Material"))
                {
                    ScriptArray& all = Field<ScriptArray>(m, track, u"Materials");
                    InsertInArray(ElementOf(m, track, u"Materials"), all, all.count, 1);
                    InList(m, track, u"Materials", all, all.count - 1).Get<ScriptObject*>(u"TargetMaterial") = only;
                }
        }

        void GroupLoaded(ScriptMachine& m, ScriptObject& group) // 825D6C78: the animations belong to the whole group
        {
            ScriptArray &tracks = Field<ScriptArray>(m, group, u"InterpTracks"), &sets = Field<ScriptArray>(m, group, u"GroupAnimSets");
            const auto track = [&](int32_t i) { return m.Use(reinterpret_cast<ScriptObject**>(tracks.data)[i]); };
            for (int32_t i = tracks.count; i-- > 0;)
                if (!track(i))
                    RemoveFromArray(ElementOf(m, group, u"InterpTracks"), tracks, i, 1);
            for (int32_t i = 0; i < tracks.count; i++)
                if (Is(m, *track(i), u"Engine.InterpTrackAnimControl"))
                {
                    ScriptArray& own = Field<ScriptArray>(m, *track(i), u"AnimSets");
                    for (int32_t k = 0; k < own.count; k++)
                    {
                        ScriptObject* const one = reinterpret_cast<ScriptObject**>(own.data)[k];
                        ScriptObject** const first = reinterpret_cast<ScriptObject**>(sets.data);
                        if (std::find(first, first + sets.count, one) != first + sets.count)
                            continue;
                        InsertInArray(ElementOf(m, group, u"GroupAnimSets"), sets, sets.count, 1);
                        reinterpret_cast<ScriptObject**>(sets.data)[sets.count - 1] = one;
                    }
                    ResizeArray(ElementOf(m, *track(i), u"AnimSets"), own, 0);
                }
        }

        // 823FA3F8. A function that belongs to another lamp is used together with it here; the original makes a copy, with the same values.
        void LampLoaded(ScriptMachine& m, ScriptObject& lamp)
        {
            const auto flag = [&](const char16_t* name) { return Field<bool>(m, lamp, name); };
            for (const char16_t* one : { u"Engine.DominantDirectionalLightComponent", u"Engine.DominantPointLightComponent", u"Engine.DominantSpotLightComponent" })
                if (Is(m, lamp, one))
                    Field<bool>(m, lamp, u"bForceDynamicLight") = false;
            ScriptObject* const actor = Of(m, lamp, u"Outer"); // 823FB1F0: what an editor calls it
            if (!actor || !actor->type || !Is(m, *actor, u"Engine.Light") || Field<ScriptObject*>(m, *actor, u"LightComponent") != &lamp)
                return;
            const Members channels = Inside(m, lamp, u"LightingChannels");
            const bool stored = flag(u"CastStaticShadows"), moving = flag(u"CastDynamicShadows"), both = flag(u"UseDirectLightMap");
            const bool level = channels.Get<bool>(u"BSP") && channels.Get<bool>(u"Static"), none = !channels.Get<bool>(u"BSP") && !channels.Get<bool>(u"Static"), people = channels.Get<bool>(u"Dynamic");
            uint8_t kind = 0;
            if (flag(u"CastShadows") && !flag(u"bForceDynamicLight"))
            {
                const bool held = !Field<bool>(m, *actor, u"bMovable") && !Field<bool>(m, *actor, u"bStatic") && Field<bool>(m, *actor, u"bHardAttach");
                if (!stored && moving && !both && none && people)
                    kind = 1;
                else if (stored && !moving && both != held && level && !people)
                    kind = 2;
                else if (stored && moving && !both && level && people)
                    kind = 3;
            }
            Field<uint8_t>(m, lamp, u"LightAffectsClassification") = kind;
        }

        // The name of a value as its enum writes it
        std::u16string NameOfValue(ScriptMachine& m, const ScriptObject& o, const char16_t* variable, uint8_t value) // 82A031F0
        {
            const ObjectVariable& v = VariableOf(m, *o.type, variable);
            return v.names && value < v.names->names.size() ? m.World().Names().Text(m.World().Name(v.names_package, v.names->names[value])) : std::u16string();
        }

        void Append(ScriptMachine& m, ScriptObject& thing, const char16_t* name, ScriptObject* more)
        {
            ScriptArray& list = Field<ScriptArray>(m, thing, name);
            ResizeArray(ElementOf(m, thing, name), list, list.count + 1);
            reinterpret_cast<ScriptObject**>(list.data)[list.count - 1] = more;
        }

        // 828A69F0: what the rules of an emitter are for at one level of detail
        void SortRules(ScriptMachine& m, ScriptObject& level, const EngineState* state)
        {
            for (const char16_t* name : { u"SpawningModules", u"SpawnModules", u"UpdateModules", u"OrbitModules", u"EventReceiverModules" })
                ResizeArray(ElementOf(m, level, name), Field<ScriptArray>(m, level, name), 0);
            ScriptObject*& teller = Field<ScriptObject*>(m, level, u"EventGenerator");
            teller = nullptr;
            ScriptArray& rules = Field<ScriptArray>(m, level, u"Modules");
            const ObjectVariable& element = ElementOf(m, level, u"Modules");
            const auto at = [&](int32_t i) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(rules.data)[i]; };
            int32_t kind = -1;
            for (int32_t i = 0; i < rules.count; i++)
            {
                ScriptObject* const rule = m.Use(at(i));
                if (!rule)
                    continue;
                const bool at_start = Field<bool>(m, *rule, u"bSpawnModule"), in_time = Field<bool>(m, *rule, u"bUpdateModule");
                if (at_start)
                    Append(m, level, u"SpawnModules", rule);
                if (in_time || Field<bool>(m, *rule, u"bFinalUpdateModule"))
                    Append(m, level, u"UpdateModules", rule);
                if (Is(m, *rule, u"Engine.ParticleModuleTypeDataBase"))
                {
                    Field<ScriptObject*>(m, level, u"TypeDataModule") = rule;
                    if (!at_start && !in_time)
                        kind = i;
                }
                else if (Is(m, *rule, u"Engine.ParticleModuleSpawnBase"))
                    Append(m, level, u"SpawningModules", rule);
                else if (Is(m, *rule, u"Engine.ParticleModuleOrbit"))
                    Append(m, level, u"OrbitModules", rule);
                else if (Is(m, *rule, u"Engine.ParticleModuleEventGenerator"))
                    teller = rule;
                else if (Is(m, *rule, u"Engine.ParticleModuleEventReceiverBase"))
                    Append(m, level, u"EventReceiverModules", rule);
            }
            if (teller) // it comes first
            {
                for (int32_t i = rules.count; i-- > 0;)
                    if (at(i) == teller)
                        RemoveFromArray(element, rules, i, 1);
                InsertInArray(element, rules, 0, 1);
                at(0) = teller;
            }
            if (kind != -1)
                RemoveFromArray(element, rules, kind, 1);
            // Particles that are meshes look as the first part of their mesh
            ScriptObject *const type = Of(m, level, u"TypeDataModule"), *const around = Of(m, level, u"Outer");
            if (!state || !type || !Is(m, *type, u"Engine.ParticleModuleTypeDataMesh") || !around || !Is(m, *around, u"Engine.ParticleSpriteEmitter") || Field<bool>(m, *type, u"bOverrideMaterial"))
                return;
            const ScriptObject* const mesh = Field<ScriptObject*>(m, *type, u"Mesh");
            if (!mesh)
                return;
            const auto shape = state->meshes.find(mesh);
            if (shape == state->meshes.end())
                throw NotWritten("the materials of a mesh that is not there");
            if (!shape->second.parts.empty() && shape->second.parts[0].material)
                Field<ScriptObject*>(m, Needed(Of(m, level, u"RequiredModule"), "a level of detail without its first rule"), u"Material") = shape->second.parts[0].material;
        }

        void EmitterLoaded(ScriptMachine& m, ScriptObject& emitter, const EngineState* state) // 828A7818, 828A82C0
        {
            Field<bool>(m, emitter, u"ConvertedModules") = true;
            const ScriptArray& levels = Field<ScriptArray>(m, emitter, u"LODLevels");
            for (int32_t i = 0; i < levels.count; i++)
                if (ScriptObject* const level = m.Use(reinterpret_cast<ScriptObject**>(levels.data)[i]))
                {
                    if (!Field<ScriptObject*>(m, *level, u"SpawnModule")) // 828A7288
                        throw NotWritten("particles of an old editor, without the rule of how many come");
                    ScriptArray& rules = Field<ScriptArray>(m, *level, u"Modules");
                    for (int32_t k = rules.count; k-- > 0;)
                        if (!reinterpret_cast<ScriptObject**>(rules.data)[k])
                            RemoveFromArray(ElementOf(m, *level, u"Modules"), rules, k, 1);
                }
            for (int32_t i = 0; i < levels.count; i++) // function 292, 828A77B8
                if (ScriptObject* const level = m.Use(reinterpret_cast<ScriptObject**>(levels.data)[i]))
                    SortRules(m, *level, state);
        }

        void EffectLoaded(ScriptMachine& m, ScriptObject& system) // 828A8B50
        {
            const ScriptArray& emitters = Field<ScriptArray>(m, system, u"Emitters");
            const auto one = [&](const ScriptArray& list, int32_t i) { return m.Use(reinterpret_cast<ScriptObject**>(list.data)[i]); };
            bool& solid = Field<bool>(m, system, u"bHasPhysics");
            solid = false;
            for (int32_t i = 0; i < emitters.count; i++)
            {
                ScriptObject* const emitter = one(emitters, i);
                if (!emitter || !Is(m, *emitter, u"Engine.ParticleSpriteEmitter") || Field<bool>(m, *emitter, u"bCookedOut"))
                    continue;
                const ScriptArray& levels = Field<ScriptArray>(m, *emitter, u"LODLevels");
                for (int32_t k = 0; k < levels.count; k++)
                    if (ScriptObject* const level = one(levels, k))
                    {
                        const ScriptArray& rules = Field<ScriptArray>(m, *level, u"Modules");
                        for (int32_t n = 0; n < rules.count && !solid; n++)
                            if (ScriptObject* const rule = one(rules, n); rule && Is(m, *rule, u"Engine.ParticleModuleCollision"))
                                solid = Field<bool>(m, *rule, u"bApplyPhysics");
                    }
            }
            const auto levels = [&] { return Field<ScriptArray>(m, *one(emitters, 0), u"LODLevels").count; };
            const bool has_first = emitters.count > 0 && one(emitters, 0);
            if (ScriptArray& settings = Field<ScriptArray>(m, system, u"LODSettings"); settings.count == 0 && (has_first || emitters.count <= 0)) // without light
                ResizeArray(ElementOf(m, system, u"LODSettings"), settings, has_first ? levels() : 1);
            if (ScriptArray& distances = Field<ScriptArray>(m, system, u"LODDistances"); distances.count == 0 && has_first)
            {
                ResizeArray(ElementOf(m, system, u"LODDistances"), distances, levels());
                for (int32_t i = 0; i < distances.count; i++)
                    reinterpret_cast<float*>(distances.data)[i] = float(i) * 2500.0f;
            }
            Inside(m, system, u"FixedRelativeBoundingBox").Get<uint8_t>(u"IsValid") = 1;
        }
    }

    void ThingLoaded(ScriptMachine& m, ScriptObject& thing, EngineState* state)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, thing, cls); };
        if (is(u"Engine.Actor"))
        {
            if (is(u"SHGame.SHPickupFactory"))
                PlaceLoaded(m, thing, state);
            else if (is(u"SHGame.SHPickupStack"))
                StackLoaded(m, thing, state);
            else if (is(u"SHGame.SmashableActor")) // 82B18AA0
            {
                if (uint8_t& version = Field<uint8_t>(m, thing, u"Version"); version == 0)
                    version = 1;
            }
            else if (is(u"SHGame.ActionPoint2")) // 82B1C388
                Field<int32_t>(m, thing, u"m_Version") = std::max(Field<int32_t>(m, thing, u"m_Version"), 2);
            else if (is(u"SHGame.BreakableGlass"))
                GlassLoaded(m, thing);
            else if (is(u"SHGame.SHUVLightActor") || is(u"SHGame.SHRainOcclusionActor") || is(u"SHGame.SHMaterialModifyingVolume"))
                SpecialLoaded(m, thing, state);
            else if (is(u"Engine.FogVolumeDensityInfo")) // 823E3A88
            {
                if (!Field<ScriptObject*>(m, thing, u"AutomaticMeshComponent"))
                {
                    ScriptArray& parts = Field<ScriptArray>(m, thing, u"Components");
                    for (int32_t i = 0; i < parts.count; i++)
                        if (ScriptObject* const part = m.Use(static_cast<ScriptObject**>(static_cast<void*>(parts.data))[i]); part && Is(m, *part, u"Engine.StaticMeshComponent"))
                        {
                            RemoveFromArray(ElementOf(m, thing, u"Components"), parts, i, 1);
                            break;
                        }
                }
            }
            else if (is(u"Engine.CameraActor")) // 8251D2C8
            {
                if (bool& before = Field<bool>(m, thing, u"bCamOverridePostProcess"); before)
                    before = false, Field<float>(m, thing, u"CamOverridePostProcessAlpha") = 1.0f;
            }
            else if (is(u"Engine.WorldInfo"))
                WorldLoaded(m, thing);
            else if (is(u"Engine.Terrain"))
                TerrainLoaded(m, *state, thing);
            else if (state && is(u"Engine.SceneCaptureReflectActor"))
                MirrorLoaded(m, thing, *state);
            else if (is(u"Engine.PostProcessVolume")) // 826A05E8
            {
                float& less = Inside(m, thing, u"Settings").Get<float>(u"Scene_Desaturation");
                less = less < 0.0f ? 0.0f : std::min(less, 1.0f);
            }
            else if (is(u"Engine.SplineActor")) // 82474770
            {
                const ScriptArray& ways = Field<ScriptArray>(m, thing, u"Connections");
                ScriptArray& parts = Field<ScriptArray>(m, thing, u"Components");
                for (int32_t i = 0; i < ways.count; i++)
                    if (ScriptObject* const line = InList(m, thing, u"Connections", ways, i).Get<ScriptObject*>(u"SplineComponent"))
                    {
                        InsertInArray(ElementOf(m, thing, u"Components"), parts, parts.count, 1);
                        reinterpret_cast<ScriptObject**>(parts.data)[parts.count - 1] = line;
                    }
            }
        }
        else if (is(u"Engine.SequenceObject"))
        {
            if (is(u"SHGame.SeqAct_AddInventory")) // 82BFBC50
            {
                if (is(u"SHGame.SeqAct_AddInventory_Weapon") || is(u"SHGame.SeqAct_AddInventory_Ammo") || is(u"SHGame.SeqAct_AddInventory_Gadget") || is(u"SHGame.SeqAct_AddInventory_Medikit") ||
                    is(u"SHGame.SeqAct_AddInventory_Puzzle"))
                    if (ScriptObject* const given = m.Use(Inside(m, thing, u"m_Data").Get<ScriptObject*>(u"m_ItemDef")))
                        NeedsAnimations(m, state, *given);
            }
            else if (is(u"SHGame.SeqEvent_PawnDead")) // 82C02908
            {
                if (bool& updated = Field<bool>(m, thing, u"m_AlreadyUpdated"); !updated && !IsExample(m, thing))
                {
                    const uint8_t which = Field<uint8_t>(m, thing, u"m_DesiredPawnStatus") = Field<bool>(m, thing, u"m_PermanentKnockDown") ? 2 : 0;
                    Field<std::u16string>(m, thing, u"ObjName") = u"Pawn " + NameOfValue(m, thing, u"m_DesiredPawnStatus", which), updated = true;
                }
            }
            else if (is(u"SHGame.SeqAct_StaticCamera")) // 82C096E0, 82C08710
            {
                Field<uint8_t>(m, thing, u"State") = Field<uint8_t>(m, thing, u"PendingState") = 0;
                if (is(u"SHGame.SeqAct_RemoteCamera"))
                {
                    const ScriptArray& cameras = Field<ScriptArray>(m, thing, u"RemoteCameras");
                    for (int32_t i = 0; i < cameras.count; i++)
                        if (ScriptObject* const camera = m.Use(reinterpret_cast<ScriptObject**>(cameras.data)[i]))
                            Field<bool>(m, *camera, u"bIsActive") = false;
                    Field<float>(m, thing, u"AutoCycleDelayElapsed") = 0.0f;
                }
            }
            else if (is(u"SHGame.SeqCond_PlayerInRange"))
                RangeLoaded(m, thing);
            else if (is(u"Engine.SeqAct_Gate")) // 826DA258
                Field<int32_t>(m, thing, u"CurrentCloseCount") = Field<int32_t>(m, thing, u"AutoCloseCount");
            else if (is(u"SHGame.SeqEvent_LineOfSight")) // 82C115A0
            {
                const float far_away = Inside(m, thing, u"m_Data").Get<float>(u"m_DistToActor");
                Field<float>(m, thing, u"m_SqrDistToActor") = far_away * far_away;
            }
            else if (is(u"SHGame.SeqAct_AIPawnFactory")) // 82C72C00
            {
                if (bool& updated = Field<bool>(m, thing, u"m_AlreadyUpdated"); !updated && !IsExample(m, thing))
                {
                    if (Field<ScriptObject*>(m, thing, u"m_PawnClass")) // 82B939C8
                        throw NotWritten("which kind of enemy an old level means");
                    Field<uint8_t>(m, thing, u"m_PawnType") = 0, updated = true;
                }
            }
        }
        else if (is(u"Engine.InterpTrack"))
            TrackLoaded(m, thing);
        else if (is(u"Engine.InterpGroup"))
            GroupLoaded(m, thing);
        else if (is(u"Engine.DynamicLightEnvironmentComponent")) // 823E2710
            Field<int32_t>(m, thing, u"NumVolumeVisibilitySamples") = std::min(Field<int32_t>(m, thing, u"NumVolumeVisibilitySamples"), 4);
        else if (is(u"Engine.SkelControlBase")) // 826F1FB0
        {
            if (bool& before = Field<bool>(m, thing, u"bEnableEaseInOut"); before)
                Field<uint8_t>(m, thing, u"BlendType") = 1, before = false;
        }
        else if (is(u"SHGame.InstancedComponent")) // 82B16338
            Field<bool>(m, thing, u"bNotInitialized") = true;
        else if (is(u"SHGame.SocketData_WeaponDamageModel")) // 82BA5060
        {
            if (int32_t& version = Field<int32_t>(m, thing, u"m_Version"); version == 0)
            {
                const ScriptArray& all = Field<ScriptArray>(m, thing, u"m_Segments");
                for (int32_t i = 0; i < all.count; i++)
                {
                    float& extent = InList(m, thing, u"m_Segments", all, i).Get<float>(u"m_Extent");
                    extent = !(extent >= 1.0f) ? 1.0f : !(extent < 1000.0f) ? 1000.0f : extent;
                }
                version = 1;
            }
        }
        else if (is(u"Engine.LightComponent"))
            LampLoaded(m, thing);
        else if (is(u"Engine.ParticleSystemComponent")) // 828A9040
            Field<bool>(m, thing, u"bIsViewRelevanceDirty") = true;
        else if (is(u"Engine.ParticleEmitter"))
            EmitterLoaded(m, thing, state);
        else if (is(u"Engine.ParticleLODLevel")) // 828A6790
        {
            if (ScriptObject* const required = Of(m, thing, u"RequiredModule"))
                Field<bool>(m, *required, u"bEnabled") = Field<bool>(m, thing, u"bEnabled");
        }
        else if (is(u"Engine.ParticleSystem"))
            EffectLoaded(m, thing);
        else if (is(u"Engine.ParticleModuleRequired")) // 828B8828
            for (const char16_t* name : { u"SubImages_Horizontal", u"SubImages_Vertical" })
                Field<int32_t>(m, thing, name) = std::max(Field<int32_t>(m, thing, name), 1);
        else if (is(u"Engine.ParticleModuleTrailSpawn")) // 828DDB70
        {
            if (ScriptObject*& map = Field<ScriptObject*>(m, thing, u"SpawnDistanceMap"); !map && !IsExample(m, thing))
                map = Field<ScriptObject*>(m, *m.DefaultObject(Field<ScriptObject*>(m, thing, u"Class")), u"SpawnDistanceMap");
        }
        else if (is(u"Engine.LensFlare")) // 828E5D80
            Field<uint8_t>(m, thing, u"SourceDPG") = 1; // with the world
        else if (is(u"OurEngine.OurUberPostProcessEffect") || is(u"Engine.UberPostProcessEffect")) // 82A14088, 8249C438
        {
            Field<uint8_t>(m, thing, u"SceneDPG") = 4;
            float& less = Field<float>(m, thing, u"SceneDesaturation");
            less = less < 0.0f ? 0.0f : std::min(less, 1.0f);
        }
    }
}
