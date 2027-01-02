// The light around actors that move, on a small package made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "light_environments.h"
#include "components.h"
#include "falling_light.h"
#include "test_types.h"

#include <cmath>
#include <cstdio>
#include <memory>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Near(float a, float b, float by = 0.001f) { return std::fabs(a - b) < by; }
    bool Near(const Vector& a, const Vector& b, float by = 0.001f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }
    template <typename F> bool Refused(const F& what)
    {
        try
        {
            what();
        }
        catch (const NotWritten&)
        {
            return true;
        }
        return false;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t vector = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), four = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t matrix = t.Structure("Matrix", { Of("XPlane", four), Of("YPlane", four), Of("ZPlane", four), Of("WPlane", four) }), rotator = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t bounds = t.Structure("BoxSphereBounds", { Of("Origin", vector), Of("BoxExtent", vector), Real("SphereRadius") });
        const int32_t channels = t.Structure("LightingChannelContainer", { Flag("bInitialized"), Flag("BSP"), Flag("Static"), Flag("Dynamic"), Flag("CompositeDynamic"), Flag("Skybox") });
        const int32_t colour = t.Structure("Color", { Byte("B"), Byte("G"), Byte("R"), Byte("A") }), light = t.Structure("LinearColor", { Real("R"), Real("G"), Real("B"), Real("A") });
        const int32_t guid = t.Structure("Guid", { Whole("A"), Whole("B"), Whole("C"), Whole("D") });
        const int32_t rows = t.Structure("SHVector", { Of("V0", four), Of("V1", four), Of("V2", four) }), waves = t.Structure("SHVectorRGB", { Of("R", rows), Of("G", rows), Of("B", rows) });
        const auto flags = [](std::vector<Member> to, std::initializer_list<const char*> names) {
            for (const char* name : names)
                to.push_back(Flag(name));
            return to;
        };
        t.Class("Object", 0, { One("Outer", root), Named("Name") }, root);
        t.Class("Engine", root, {}), t.Class("GameEngine", root, { Flag("bShouldCommitPendingMapChange"), t.Things("GamePlayers") });
        t.Class("Level", root, {}), t.Class("LocalPlayer", root, { Of("LastViewLocation", vector) }), t.Class("LightFunction", root, {});
        t.Class("PhysicalMaterial", root, {}), t.Class("StaticMesh", root, {});
        const int32_t streaming = t.Class("LevelStreaming", root, { One("LoadedLevel", root) });
        t.Class("LevelStreamingPersistent", streaming, {});
        const int32_t actor = t.Class("Actor", root, flags({ One("Owner", root), One("Base", root), Of("Location", vector), Of("Rotation", rotator), Of("PrePivot", vector), Real("DrawScale"), Of("DrawScale3D", vector), t.Things("Components"), t.Things("AllComponents") },
                                                            { "bStatic", "bNoDelete", "bMovable", "bCollideActors", "bBlockActors", "bWorldGeometry", "bTickIsDisabled", "bDeleteMe", "bPendingDelete", "bCollideWorld", "bProjTarget" }));
        t.Class("WorldInfo", actor, flags({ One("Pauser", root), Real("TimeSeconds"), Real("PauseDelay"), Byte("NetMode"), t.Things("StreamingLevels"), Real("CharacterLitIndirectBrightness"), Real("CharacterLitIndirectContrastFactor"),
                                             Real("CharacterShadowedIndirectBrightness"), Real("CharacterShadowedIndirectContrastFactor"), Real("CharacterLightingContrastFactor") },
                                           { "bRequestedBlockOnAsyncLoading", "bAllowLightEnvSphericalHarmonicLights" }));
        const int32_t component = t.Class("ActorComponent", root, flags({ Whole("Scene"), One("Owner", root), Byte("TickGroup") }, { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform" }));
        const int32_t thing = t.Class("PrimitiveComponent", component, flags({ Of("Bounds", bounds), One("LightEnvironment", root), Of("LightingChannels", channels), Real("LastRenderTime"), One("PhysMaterialOverride", root), Of("LocalToWorld", matrix),
                                                                                Real("LocalToWorldDeterminant") },
                                                                              { "CastShadow", "bUsePrecomputedShadows", "bAcceptsLights", "bAcceptsDynamicLights", "CollideActors", "BlockActors", "BlockZeroExtent", "BlockNonZeroExtent" }));
        t.Class("StaticMeshComponent", thing, { One("StaticMesh", root), t.Things("Materials") });
        const int32_t lights = t.Class("LightComponent", component, flags({ One("LightEnvironment", root), One("Function", root), Of("LightingChannels", channels), Of("WorldToLight", matrix), Of("LightToWorld", matrix), Of("LightGuid", guid), Of("LightmapGuid", guid),
                                                                              Real("Brightness"), Of("LightColor", colour), Of("ModShadowColor", light), Whole("LightListIndex"), Of("LightEnv_BouncedModulationColor", colour), Real("LightEnv_BouncedLightBrightness"),
                                                                              t.Things("InclusionConvexVolumes"), t.Things("ExclusionConvexVolumes"), t.List("OtherLevelsToAffect", "NameProperty"), Byte("LightShadowMode"), Byte("ShadowFilterQuality"),
                                                                              Real("ModShadowFadeoutTime"), Real("ModShadowFadeoutExponent"), Whole("MinShadowResolution"), Whole("MaxShadowResolution"), Whole("ShadowFadeResolution") },
                                                                            { "bEnabled", "CastShadows", "CastStaticShadows", "bForceDynamicLight", "bUseVolumes", "bCastCompositeShadow", "bAffectCompositeShadowDirection", "bOnlyAffectSameAndSpecifiedLevels", "UseDirectLightMap", "bCanAffectDynamicPrimitivesOutsideDynamicChannel",
                                                                              "bRenderBeforeModShadows" }));
        const int32_t point = t.Class("PointLightComponent", lights, { Real("Radius"), Real("FalloffExponent"), Real("MinShadowFalloffRadius"), Of("CachedParentToWorld", matrix), Of("Translation", vector) });
        const int32_t spot = t.Class("SpotLightComponent", point, { Real("InnerConeAngle"), Real("OuterConeAngle"), Of("Rotation", rotator) }), sun = t.Class("DirectionalLightComponent", lights, { Real("TraceDistance") });
        const int32_t box = t.Structure("Box", { Of("Min", vector), Of("Max", vector), Byte("IsValid") });
        const int32_t stored = t.Structure("DominantShadowInfo", { Of("WorldToLight", matrix), Of("LightToWorld", matrix), Of("LightSpaceImportanceBounds", box), Whole("ShadowMapSizeX"), Whole("ShadowMapSizeY") });
        t.Class("DominantPointLightComponent", point, {}), t.Class("DominantSpotLightComponent", spot, { Of("DominantLightShadowInfo", stored) }), t.Class("DominantDirectionalLightComponent", sun, { Of("DominantLightShadowInfo", stored) });
        t.Class("SkyLightComponent", lights, { Real("LowerBrightness"), Of("LowerColor", colour) }), t.Class("SphericalHarmonicLightComponent", lights, { Of("WorldSpaceIncidentLighting", waves) });
        std::vector<Member> own{ Of("AmbientShadowColor", light), Of("AmbientShadowSourceDirection", vector), Of("AmbientGlow", light), Of("MaxModulatedShadowColor", light), Byte("LightShadowMode"), Byte("ShadowFilterQuality"), Byte("BoundsMethod"),
                                 Of("OverriddenBounds", bounds), Of("OverriddenLightingChannels", channels), t.Things("OverriddenLightComponents"), t.Things("AffectedComponents"), One("AffectingDominantLight", root), Whole("NumVolumeVisibilitySamples"),
                                 Whole("MinShadowResolution"), Whole("MaxShadowResolution"), Whole("ShadowFadeResolution") };
        for (const char* name : { "DominantShadowFactor", "InvisibleUpdateTime", "MinTimeBetweenFullUpdates", "ShadowInterpolationSpeed", "LightingBoundsScale", "LightDesaturation", "LightDistance", "ShadowDistance", "ModShadowFadeoutTime",
                                  "ModShadowFadeoutExponent", "DominantShadowTransitionStartDistance", "DominantShadowTransitionEndDistance", "BouncedLightingFactor", "MinShadowAngle" })
            own.push_back(Real(name));
        t.Class("DynamicLightEnvironmentComponent", component,
                flags(own, { "bEnabled", "bForceNonCompositeDynamicLights", "bAllowDynamicShadowsOnTranslucency", "bAllowPreShadow", "bTranslucencyShadowed", "bCastShadows", "bCompositeShadowsFromDynamicLights", "bForceCompositeAllLights", "bUseBooleanEnvironmentShadowing",
                             "bDynamic", "bSynthesizeDirectionalLight", "bSynthesizeSHLight", "bForceAllowLightEnvSphericalHarmonicLights", "bRequiresNonLatentUpdates", "bTraceFromClosestBoundsPoint", "bIsCharacterLightEnvironment",
                             "bOverrideOwnerLightingChannels" }));
        return m.Finish();
    }

    void OfWaves()
    {
        const Waves up = WavesTowards({ 0, 0, 1 }), side = WavesTowards({ 0.6f, 0.8f, 0 });
        Expect(Near(up.of[0], 0.28209f) && Near(up.of[2], 0.48860f) && Near(up.of[6], 0.63078f) && Near(up.of[1], 0) && Near(up.of[3], 0) && Near(up.of[8], 0), "light from above");
        Expect(Near(side.of[1], -0.8f * 0.48860f) && Near(side.of[3], -0.6f * 0.48860f) && Near(side.of[2], 0) && Near(side.of[6], -0.31539f), "light from the side");
        ColourWaves all;
        all.Add(side, { 3, 2, 1, 0 });
        Vector from;
        Colour strongest;
        const ColourWaves before = all;
        Expect(TakeStrongest(all, from, strongest, 1.0f) && Near(from, { 0.6f, 0.8f, 0 }) && strongest.r > strongest.g && strongest.g > strongest.b && strongest.b > 0 && Distance(all, before) > 0.1f, "one light among them is found, and taken out");
        ColourWaves even;
        even.Add(WavesAllAround(), { 1, 1, 1, 0 });
        Expect(!TakeStrongest(even, from, strongest, 1.0f) && Distance(even, even) == 0.0f, "light that is the same all around has no strongest one");
        Expect(WavesFromAbove().Dot(up) > 0.1f && std::fabs(WavesFromBelow().Dot(up)) < WavesFromAbove().Dot(up), "the upper half");
        Colour high{}, low{};
        ColourWaves above;
        above.Add(up, { 1, 1, 1, 0 });
        ColourWaves again = above;
        TakeHalves(above, high, false, true), TakeHalves(again, low, true, false);
        Expect(high.r > 0.1f && low.r < high.r, "halves of it");
    }

    void Together()
    {
        Box box{ { 0, 0, 0 }, { 1, 2, 2 } };
        float radius = 3;
        Widen(box, radius, { { 10, 0, 0 }, { 1, 1, 1 } }, 1.5f);
        const bool apart = box.centre == Vector{ 5, 0, 0 } && box.extent == Vector{ 6, 2, 2 } && Near(radius, std::sqrt(44.0f));
        Widen(box, radius, { { 5, 0, 0 }, { 1, 1, 1 } }, 1);
        Expect(apart && box.extent == Vector{ 6, 2, 2 } && Near(radius, std::sqrt(44.0f)), "a box around two");
        Box small{ { 0, 0, 0 }, { 2, 2, 2 } };
        float its = 2;
        Widen(small, its, { { 0, 0, 0 }, { 1, 1, 1 } }, 1);
        Expect(its == 2, "a ball that is smaller than the corners of its box");
    }

    void InTheWorld(ScriptProgram& program)
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        int made = 0;
        const auto make = [&](const char16_t* cls, std::u16string package = u"House") -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), package + u".thing" + std::u16string(number.begin(), number.end()));
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto at = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto put = [&](ScriptObject& o, const char16_t* list, std::vector<ScriptObject*> things) {
            const ObjectVariable& v = *o.type->by_name.at({ world.Names().Index(list), 0 });
            ScriptArray& a = Field<ScriptArray>(machine, o, list);
            ResizeArray(*v.element, a, int32_t(things.size()));
            std::copy(things.begin(), things.end(), reinterpret_cast<ScriptObject**>(a.data));
        };
        const auto matrix = [&](ScriptObject& o, const char16_t* n) -> Matrix& { return Field<Matrix>(machine, o, n); };
        const auto paint = [&](ScriptObject& o, const char16_t* n, uint8_t r, uint8_t g, uint8_t b) {
            const Members c = Inside(machine, o, n);
            c.Get<uint8_t>(u"R") = r, c.Get<uint8_t>(u"G") = g, c.Get<uint8_t>(u"B") = b;
        };
        const auto shade = [&](ScriptObject& o, const char16_t* n, float v) { Field<Colour>(machine, o, n) = { v, v, v, 1 }; };
        const Matrix here = Matrix::FromRotationAndOrigin({}, {});
        ScriptObject &info = make(u"Engine.WorldInfo"), &level = make(u"Engine.Level"), &game = make(u"Engine.GameEngine");
        state.engine = &game;
        state.levels.resize(1), state.levels[0].object = &level, state.levels[0].actors = { &info };

        // Lights
        const auto light = [&](const char16_t* cls, float brightness, std::u16string package = u"House") -> ScriptObject& {
            ScriptObject& l = make(cls, package);
            yes(l, u"bEnabled") = yes(l, u"bCastCompositeShadow") = yes(l, u"bAffectCompositeShadowDirection") = true;
            real(l, u"Brightness") = brightness, paint(l, u"LightColor", 255, 255, 255), paint(l, u"LightEnv_BouncedModulationColor", 255, 255, 255);
            Inside(machine, l, u"LightingChannels").Get<bool>(u"Static") = true;
            return l;
        };
        const auto lamp = [&](const Vector& place, float radius, std::u16string package = u"House") -> ScriptObject& {
            ScriptObject& l = light(u"Engine.PointLightComponent", 2.0f, package);
            at(l, u"Translation") = place, real(l, u"Radius") = radius, real(l, u"FalloffExponent") = 1.0f;
            return l;
        };
        const auto enter = [&](ScriptObject& l) { AttachComponent(machine, state, l, nullptr, here); };
        const auto leave = [&](ScriptObject& l) { DetachComponent(machine, state, l); };
        ScriptObject &first = lamp({ 0, 0, 300 }, 1000), &second = lamp({ 5000, 0, 0 }, 100), &third = lamp({ 9000, 0, 0 }, 100);
        enter(first), enter(second), enter(third);
        const auto place = [&](ScriptObject& l) { return Field<int32_t>(machine, l, u"LightListIndex"); };
        Expect(place(first) == 1 && place(second) == 2 && place(third) == 3 && state.moving_lights.All().empty() && Field<std::array<int32_t, 4>>(machine, first, u"LightGuid") != std::array<int32_t, 4>{}, "lights that don't move get places");
        Expect(Near(matrix(first, u"LightToWorld").m[3][2], 300) && matrix(first, u"LightToWorld").m[0][2] == 1.0f && Near(matrix(first, u"WorldToLight").m[3][0], -300), "where a lamp is, along the x axis");
        leave(second), leave(third);
        const bool gone = place(second) == 0 && !state.still_lights.All()[1] && !state.still_lights.All()[2];
        enter(second);
        Expect(gone && place(second) == 3 && state.still_lights.Free() == std::vector<size_t>{ 1 }, "the last free place is taken first");
        ScriptObject& cart = make(u"Engine.Actor");
        real(cart, u"DrawScale") = 1.0f, at(cart, u"DrawScale3D") = { 1, 1, 1 };
        AttachComponent(machine, state, third, &cart, here);
        Expect(place(third) == -1 && state.moving_lights.All()[0] == &third, "a lamp on something that moves");
        matrix(third, u"CachedParentToWorld").m[3][1] = 70.0f, MoveComponent(machine, state, third);
        Expect(Near(matrix(third, u"LightToWorld").m[3][1], 70.0f) && place(third) == -1, "it moves");
        leave(third), leave(second);
        ScriptObject& off = lamp({}, 100);
        yes(off, u"bEnabled") = false, enter(off);
        const bool dark = place(off) == 0;
        yes(off, u"bEnabled") = true, MoveComponent(machine, state, off);
        Expect(dark && place(off) != 0, "one that is switched on comes when it moves");
        leave(off);

        // Which lights the picture knows
        const auto takes = [&](const char16_t* name) -> bool& { return Inside(machine, first, u"LightingChannels").Get<bool>(name); };
        const bool static_before = takes(u"Static"), dynamic_before = takes(u"Dynamic"), composite_before = takes(u"CompositeDynamic");
        takes(u"Static") = takes(u"CompositeDynamic") = true, takes(u"Dynamic") = false;
        const bool its_own = IsInPicture(machine, first);
        yes(first, u"UseDirectLightMap") = true;
        const bool all_stored = !IsInPicture(machine, first);
        takes(u"Dynamic") = true;
        const bool on_moving = IsInPicture(machine, first);
        takes(u"Dynamic") = false, yes(first, u"bCanAffectDynamicPrimitivesOutsideDynamicChannel") = true;
        const bool on_nothing = !IsInPicture(machine, first);
        takes(u"Dynamic") = true;
        const bool on_others = IsInPicture(machine, first);
        takes(u"Dynamic") = false, yes(first, u"bForceDynamicLight") = true;
        Expect(its_own && all_stored && on_moving && on_nothing && on_others && IsInPicture(machine, first), "lights of which all is stored are not in the picture");
        yes(first, u"bForceDynamicLight") = yes(first, u"UseDirectLightMap") = yes(first, u"bCanAffectDynamicPrimitivesOutsideDynamicChannel") = false;
        takes(u"Static") = static_before, takes(u"Dynamic") = dynamic_before, takes(u"CompositeDynamic") = composite_before;

        // What lights reach
        ScriptObject &wall = make(u"Engine.StaticMeshComponent"), &street = make(u"Engine.StaticMeshComponent", u"Street");
        for (ScriptObject* o : { &wall, &street })
        {
            yes(*o, u"bAcceptsLights") = true;
            const Members b = Inside(machine, *o, u"Bounds");
            b.Get<Vector>(u"Origin") = { 0, 0, -600 }, b.Get<Vector>(u"BoxExtent") = { 50, 50, 50 }, b.Get<float>(u"SphereRadius") = 80;
        }
        const auto reaches = [&](ScriptObject& l, ScriptObject& o) { return LightReaches(machine, state, l, o); };
        Expect(reaches(first, wall) && (Inside(machine, wall, u"Bounds").Get<Vector>(u"Origin").z = -790, !reaches(first, wall)) && (Inside(machine, wall, u"Bounds").Get<Vector>(u"Origin").z = -770, reaches(first, wall)), "as far as its radius");
        yes(first, u"bForceDynamicLight") = true;
        const bool not_dynamic = !reaches(first, wall);
        yes(wall, u"bAcceptsDynamicLights") = true;
        Expect(not_dynamic && reaches(first, wall), "a light that may change, on something that doesn't take these");
        yes(first, u"bForceDynamicLight") = false;
        state.own_light = { u"street" };
        const bool stored_elsewhere = !reaches(first, street) && reaches(first, wall);
        state.own_light.clear(), yes(first, u"bOnlyAffectSameAndSpecifiedLevels") = true;
        const bool only_here = !reaches(first, street) && reaches(first, wall);
        const ObjectVariable& names = *first.type->by_name.at({ world.Names().Index(u"OtherLevelsToAffect"), 0 });
        InsertInArray(*names.element, Field<ScriptArray>(machine, first, u"OtherLevelsToAffect"), 0, 1);
        *reinterpret_cast<ScriptName*>(Field<ScriptArray>(machine, first, u"OtherLevelsToAffect").data) = { world.Names().Index(u"Street"), 0 };
        Expect(stored_elsewhere && only_here && reaches(first, street), "which packages it shines on");
        yes(first, u"bUseVolumes") = true, put(first, u"InclusionConvexVolumes", { &wall });
        Expect(Refused([&] { reaches(first, wall); }), "lights that only shine in some places say that they are not written");
        yes(first, u"bUseVolumes") = false;
        ScriptObject& torch = light(u"Engine.SpotLightComponent", 1.0f);
        real(torch, u"Radius") = 1000, real(torch, u"FalloffExponent") = 1, real(torch, u"InnerConeAngle") = 10, real(torch, u"OuterConeAngle") = 30;
        yes(wall, u"bAcceptsDynamicLights") = true;
        enter(torch); // along x
        Vector& there = Inside(machine, wall, u"Bounds").Get<Vector>(u"Origin");
        const auto lit = [&](const Vector& p) { return there = p, reaches(torch, wall); };
        Expect(lit({ 500, 0, 0 }) && lit({ 500, 300, 0 }) && !lit({ 500, 500, 0 }) && lit({ -50, 0, 0 }) && !lit({ -100, 0, 0 }) && !lit({ 0, 500, 0 }) && lit({ 500, 358, 0 }) && !lit({ 500, 404, 0 }), "a torch");
        leave(torch);

        // A light environment around a place, without an actor
        ScriptObject& around = make(u"Engine.DynamicLightEnvironmentComponent");
        for (const char16_t* name : { u"bEnabled", u"bCastShadows", u"bDynamic", u"bSynthesizeDirectionalLight", u"bAllowPreShadow", u"bOverrideOwnerLightingChannels" })
            yes(around, name) = true;
        for (const auto& [name, value] : { std::pair(u"InvisibleUpdateTime", 5.0f), std::pair(u"MinTimeBetweenFullUpdates", 0.3f), std::pair(u"LightingBoundsScale", 1.0f), std::pair(u"LightDistance", 2.0f), std::pair(u"ShadowDistance", 3.0f),
                                           std::pair(u"DominantShadowTransitionStartDistance", 100.0f), std::pair(u"DominantShadowTransitionEndDistance", 10.0f), std::pair(u"MinShadowAngle", 20.0f), std::pair(u"DominantShadowFactor", 1.0f),
                                           std::pair(u"ShadowInterpolationSpeed", 0.01f) })
            real(around, name) = value;
        Field<uint8_t>(machine, around, u"BoundsMethod") = 1, Field<int32_t>(machine, around, u"NumVolumeVisibilitySamples") = 4;
        const Members box = Inside(machine, around, u"OverriddenBounds");
        box.Get<Vector>(u"Origin") = {}, box.Get<Vector>(u"BoxExtent") = { 20, 20, 40 }, box.Get<float>(u"SphereRadius") = 50;
        Inside(machine, around, u"OverriddenLightingChannels").Get<bool>(u"Static") = Inside(machine, around, u"OverriddenLightingChannels").Get<bool>(u"Dynamic") = true;
        shade(around, u"MaxModulatedShadowColor", 0.5f), in(first, u"Function") = nullptr;
        put(around, u"AffectedComponents", { &wall });
        in(info, u"Pauser") = &cart; // the world waits, so all is worked out at once
        enter(around);
        const Surroundings& s = state.surroundings.at(&around);
        const auto of = [&](const char16_t* cls) -> ScriptObject* {
            for (ScriptObject* l : s.lights)
                if (l->type->id == program.Find(cls) && yes(*l, u"bAttached"))
                    return l;
            return nullptr;
        };
        ScriptObject *sun = of(u"Engine.DirectionalLightComponent"), *sky = of(u"Engine.SkyLightComponent"), *shadow = of(u"Engine.PointLightComponent");
        Expect(s.lights.size() == 3 && sun && sky && shadow && s.shadow == shadow && s.points.size() == 4 && s.points.back() == Vector{} && Near(s.strongest.direction, { 0, 0, 1 }), "a lamp above makes a light from above, one from all around and one for the shadow");
        Expect(sun && in(*sun, u"LightEnvironment") == &around && place(*sun) == 0 && matrix(*sun, u"WorldToLight").m[2][2] < -0.999f && real(*sun, u"Brightness") > 0.5f && !yes(*sun, u"CastShadows"), "which shines down, belongs to it and not to the world");
        Expect(shadow && Near(matrix(*shadow, u"LightToWorld").m[3][2], 100) && Near(real(*shadow, u"Radius"), 350) && Near(real(*shadow, u"MinShadowFalloffRadius"), 150) && Field<Colour>(machine, *shadow, u"ModShadowColor").r <= 0.5f &&
                   yes(*shadow, u"CastShadows") && real(*shadow, u"Brightness") == 0.0f,
               "the shadow's light above it, as far as asked for");
        RenewSurroundings(machine, state, around, state.surroundings.at(&around));
        Expect(s.lights.size() == 3 && of(u"Engine.SkyLightComponent") == sky, "again the same: nothing new");
        real(first, u"Brightness") = 4.0f, MoveComponent(machine, state, around);
        Expect(s.lights.size() == 3 && of(u"Engine.DirectionalLightComponent") == sun && real(*sun, u"Brightness") > 1.0f, "a stronger lamp: the same lights are used again");

        // The strongest lights of a level
        {
            const auto strongest = [&] {
                RenewSurroundings(machine, state, around, state.surroundings.at(&around));
                return in(around, u"AffectingDominantLight");
            };
            const auto stops = [&] {
                try
                {
                    strongest();
                }
                catch (const ScriptError&)
                {
                    return true;
                }
                return false;
            };
            const auto entered = [&](const char16_t* cls, float radius) -> ScriptObject& {
                ScriptObject& l = light(cls, 1.0f);
                if (radius > 0.0f)
                    at(l, u"Translation") = { 0, 0, 300 }, real(l, u"Radius") = radius, real(l, u"FalloffExponent") = 1.0f;
                enter(l);
                return l;
            };
            const auto shadow_of = [&](ScriptObject& l, const Vector& least, const Vector& most, std::vector<uint16_t> depths) { // in two steps across and up
                const Members stored = Inside(machine, l, u"DominantLightShadowInfo"), within = stored.Inside(u"LightSpaceImportanceBounds");
                stored.Get<Matrix>(u"WorldToLight") = matrix(l, u"WorldToLight");
                within.Get<Vector>(u"Min") = least, within.Get<Vector>(u"Max") = most;
                stored.Get<int32_t>(u"ShadowMapSizeX") = stored.Get<int32_t>(u"ShadowMapSizeY") = 2;
                state.shadow_maps[&l] = std::move(depths);
            };
            const size_t still = state.still_lights.All().size() - state.still_lights.Free().size();
            ScriptObject& lantern = entered(u"Engine.DominantPointLightComponent", 1000);
            Expect(place(lantern) == 1 && state.strongest_points.All()[0] == &lantern && state.still_lights.All().size() - state.still_lights.Free().size() == still, "a strongest lamp has a list of its own");
            Expect(strongest() == &lantern && real(around, u"DominantShadowTransitionStartDistance") == 100.0f && s.factor == 0.0f, "and is known to who stands in its light");
            leave(lantern);
            Expect(place(lantern) == 0 && !state.strongest_points.All()[0] && !strongest(), "until it leaves");

            ScriptObject& beam = entered(u"Engine.DominantSpotLightComponent", 1000); // along x, from above
            real(beam, u"InnerConeAngle") = 10, real(beam, u"OuterConeAngle") = 30;
            Expect(place(beam) == 1 && state.strongest_spots.All()[0] == &beam && !strongest(), "somebody beside a strongest spot light");
            at(beam, u"Translation") = { -500, 0, 0 }, MoveComponent(machine, state, beam);
            Expect(strongest() == &beam && s.factor == 0.0f, "in it");
            shadow_of(beam, { -600, -600, 1 }, { 600, 600, 1000 }, { 65535, 65535, 65535, 65535 });
            const bool open = !strongest();
            shadow_of(beam, { -30, -30, 1 }, { 30, 30, 1000 }, { 0, 0, 0, 0 });
            Expect(open && !strongest() && (shadow_of(beam, { -30, -30, 1 }, { 30, 30, 1000 }, { 29500, 29500, 29500, 29500 }), strongest() == &beam), "how far its shadow is says whether it counts");
            leave(beam);

            ScriptObject& daylight = entered(u"Engine.DominantDirectionalLightComponent", 0);
            Expect(state.strongest_sun == &daylight && place(daylight) == 0 && stops(), "a sun that belongs to nothing and has no shadow stops");
            shadow_of(daylight, { -100, -100, -1000 }, { 100, 100, 1000 }, { 32767, 32767, 32767, 32767 });
            const bool near_shadow = strongest() == &daylight;
            shadow_of(daylight, { 1000, -100, -1000 }, { 1200, 100, 1000 }, { 32767, 32767, 32767, 32767 });
            Expect(near_shadow && !strongest(), "a shadow of the sun near by, and one far away");
            state.shadow_maps[&daylight] = { 1 }, Inside(machine, daylight, u"DominantLightShadowInfo").Inside(u"LightSpaceImportanceBounds").Get<Vector>(u"Min").x = -100;
            Expect(stops(), "a shadow that is not all there");
            yes(around, u"bForceCompositeAllLights") = true;
            const float before = s.still_new.g.of[0];
            const bool none = !strongest() && s.still_new.g.of[0] > 0.0f;
            leave(daylight);
            Expect(none && !strongest() && s.still_new.g.of[0] < before + 1.0f && !state.strongest_sun, "whoever takes all lights together takes the sun as one of them");
            yes(around, u"bForceCompositeAllLights") = false, yes(around, u"bUseBooleanEnvironmentShadowing") = true;
            strongest();
            const float without = s.strongest_new.reach;
            enter(lantern), strongest();
            Expect(without == 0.0f && s.strongest_new.reach == 1.0f, "in its light or not at all");
            leave(lantern), yes(around, u"bUseBooleanEnvironmentShadowing") = false, strongest();
        }

        // What the renderer takes from it
        Scene::FallingLights falling(machine, state);
        falling.Begin();
        in(wall, u"LightEnvironment") = &around, yes(wall, u"bAcceptsLights") = true;
        const Scene::FallingLight on_wall = falling.On(wall, true);
        Expect(on_wall.directional && Near(on_wall.directional->axis.z, matrix(*sun, u"WorldToLight").m[2][2]) && on_wall.directional->Where().second[2] > 0.999f && Near(on_wall.directional->color[0], real(*sun, u"Brightness") * LightOf(Inside(machine, *sun, u"LightColor").Get<uint8_t>(u"R"))) &&
                   std::string(on_wall.directional->Policy()) == "FDirectionalLightPolicy" && std::string(on_wall.directional->Where().first) == "LightDirection",
               "its light from one side, with the direction to it");
        Expect(on_wall.sky && Near((*on_wall.sky)[0][3], 1 + real(*sky, u"Brightness")) && Near((*on_wall.sky)[1][3], 1 + real(*sky, u"LowerBrightness")) && !on_wall.waves && on_wall.more.empty() && on_wall.Any(), "its sky, and not what only casts a shadow");
        in(wall, u"LightEnvironment") = nullptr, Inside(machine, wall, u"LightingChannels").Get<bool>(u"Static") = true, there = { 0, 0, 0 };
        const Scene::FallingLight alone = falling.On(wall, false);
        Expect(!alone.directional && !alone.sky && alone.more.size() == 1 && Near(alone.more[0].place, { 0, 0, 300 }) && Near(alone.more[0].Where().second[3], 0.001f, 1.0e-6f) && Near(alone.more[0].color[0], 4) && alone.more[0].color[3] == 1 && std::string(alone.more[0].Policy()) == "FPointLightPolicy",
               "a lamp nearby on something without a light environment");
        Expect(!falling.On(wall, true).Any() && (there = { 0, 0, 2000 }, !falling.On(wall, false).Any()), "not if it is stored with it, or too far away");
        there = {}, Inside(machine, wall, u"LightingChannels").Get<bool>(u"Static") = false;
        const bool apart = !falling.On(wall, false).Any();
        yes(wall, u"bAcceptsLights") = false;
        Expect(apart && !falling.On(wall, false).Any(), "not if they have no channel together, or it takes no light");
        yes(wall, u"bAcceptsLights") = true;
        const Scene::ShiningLight beam = Scene::ReadShiningLight(machine, torch);
        Expect(std::string(beam.Policy()) == "FSpotLightPolicy" && Near(beam.edge, 0.866025f, 1.0e-5f) && Near(beam.inside, 8.41167f, 0.01f) && Near(beam.axis, { 1, 0, 0 }), "a torch's edge and middle");
        const bool was_whole = yes(torch, u"bCastCompositeShadow");
        yes(torch, u"bCastCompositeShadow") = true;
        const bool first_of_all = Scene::ReadShiningLight(machine, torch).before;
        yes(torch, u"bCastCompositeShadow") = false, yes(torch, u"bForceDynamicLight") = true;
        Expect(first_of_all && !Scene::ReadShiningLight(machine, torch).before, "shadows darken the light of what takes part in them, and not that of a lamp which only moves");
        yes(torch, u"bCastCompositeShadow") = was_whole, yes(torch, u"bForceDynamicLight") = false;

        shade(around, u"AmbientGlow", 0.1f);
        yes(around, u"bSynthesizeSHLight") = yes(info, u"bAllowLightEnvSphericalHarmonicLights") = true, at(first, u"Translation") = { 200, 0, 0 }, MoveComponent(machine, state, first), MoveComponent(machine, state, around);
        ScriptObject* waves = of(u"Engine.SphericalHarmonicLightComponent");
        Expect(waves && !of(u"Engine.SkyLightComponent") && Field<std::array<float, 36>>(machine, *waves, u"WorldSpaceIncidentLighting")[0] != 0.0f && !yes(*waves, u"bRenderBeforeModShadows") && s.used_strongest.direction.z > 0.3f, "nine numbers instead, and a shadow that is not too long");
        in(wall, u"LightEnvironment") = &around;
        const auto& numbers = Field<std::array<float, 36>>(machine, *waves, u"WorldSpaceIncidentLighting");
        const Scene::FallingLight waving = falling.On(wall, true);
        Expect(waving.waves && !waving.sky && (*waving.waves)[0] == Scene::Color{ numbers[0], numbers[12], numbers[24], 0 } && (*waving.waves)[1] == Scene::Color{ numbers[1], numbers[2], numbers[3], numbers[4] } &&
                   (*waving.waves)[4] == Scene::Color{ numbers[17], numbers[18], numbers[19], numbers[20] } && (*waving.waves)[6][3] == numbers[32],
               "light from all around, for the shader");
        yes(*waves, u"bRenderBeforeModShadows") = true;
        Expect(!waving.waves_before && falling.On(wall, true).waves_before, "whether shadows darken it");
        in(wall, u"LightEnvironment") = nullptr;
        yes(around, u"bSynthesizeSHLight") = false, shade(around, u"AmbientGlow", 0), MoveComponent(machine, state, around);

        // Different kinds of light, each worked out from what it is made of
        const auto same = [](const ColourWaves& a, const ColourWaves& b) { return Distance(a, b) < 1.0e-6f; };
        const auto again = [&]() -> Surroundings& {
            RenewSurroundings(machine, state, around, state.surroundings.at(&around));
            return state.surroundings.at(&around);
        };
        yes(first, u"bEnabled") = false, real(around, u"BouncedLightingFactor") = 0.5f;
        ScriptObject& heaven = light(u"Engine.SkyLightComponent", 2.0f);
        paint(heaven, u"LowerColor", 255, 255, 255), real(heaven, u"LowerBrightness") = 1.0f, real(heaven, u"LightEnv_BouncedLightBrightness") = 1.0f;
        enter(heaven);
        ColourWaves expected;
        expected.Add(WavesFromAbove(), { 2.5f, 2.5f, 2.5f, 0 }), expected.Add(WavesFromBelow(), { 2, 2, 2, 0 });
        Expect(same(again().still, expected) && Near(s.strongest.direction, { 0, 0, 1 }), "a sky, above and below, with half of what is thrown back");
        yes(heaven, u"bAffectCompositeShadowDirection") = false;
        Expect(same(again().still, expected) && s.strongest.direction == Vector{}, "one that doesn't count for the direction of shadows");
        yes(heaven, u"bAffectCompositeShadowDirection") = true;
        const float sky_only = again().strongest.all.r;
        yes(first, u"bEnabled") = true, yes(first, u"bAffectCompositeShadowDirection") = false, at(first, u"Translation") = { 500, 0, 0 }, MoveComponent(machine, state, first);
        const float half = again().strongest.all.r - sky_only; // half of its radius away: 4 * 0.75 is left
        Expect(Near(half, 3.0f / 3.5449078f, 0.01f) && s.strongest.direction.z > 0.99f, "a lamp that doesn't count for the direction, only for how much there is");
        yes(first, u"bAffectCompositeShadowDirection") = true, at(first, u"Translation") = { 200, 0, 0 }, MoveComponent(machine, state, first), leave(heaven);

        // Shadows that come and go with the level's strongest light
        shade(around, u"MaxModulatedShadowColor", 1.0f);
        Surroundings& fading = again();
        MakeLights(machine, state, around, fading, nullptr, 100.0f, true);
        const float whole = Field<Colour>(machine, *s.shadow, u"ModShadowColor").r;
        MakeLights(machine, state, around, fading, nullptr, 55.0f, true);
        Expect(whole < 0.9f && Near(Field<Colour>(machine, *s.shadow, u"ModShadowColor").r, 0.5f + 0.5f * whole), "half way there, half as dark");
        shade(around, u"MaxModulatedShadowColor", 0.5f);
        in(around, u"AffectingDominantLight") = &first, yes(around, u"bForceCompositeAllLights") = true, yes(wall, u"bAttached") = true, yes(wall, u"bNeedsReattach") = false;
        MakeLights(machine, state, around, fading, nullptr, 100.0f, true);
        Expect(!in(around, u"AffectingDominantLight") && yes(wall, u"bNeedsReattach"), "what it lights is told when the strongest light no longer counts");
        yes(around, u"bForceCompositeAllLights") = yes(wall, u"bAttached") = yes(wall, u"bNeedsReattach") = false, real(around, u"BouncedLightingFactor") = 0.0f;
        MoveComponent(machine, state, around);

        // Something in between
        MeshShape plate;
        plate.points = { { 100, -500, -500 }, { 100, 500, -500 }, { 100, 500, 500 }, { 100, -500, 500 } };
        plate.triangles = { { { 0, 1, 2 }, 0 }, { { 0, 2, 3 }, 0 }, { { 2, 1, 0 }, 0 }, { { 3, 2, 0 }, 0 } };
        plate.nodes = { { { 99, -501, -501 }, { 101, 501, 501 }, true, 4, 0 } };
        ScriptObject &mesh = make(u"Engine.StaticMesh"), &screen = make(u"Engine.StaticMeshComponent"), &house = make(u"Engine.Actor");
        state.meshes[&mesh] = plate, in(screen, u"StaticMesh") = &mesh, in(screen, u"Owner") = &house;
        matrix(screen, u"LocalToWorld") = here, real(screen, u"LocalToWorldDeterminant") = 1.0f;
        for (const char16_t* name : { u"CastShadow", u"bUsePrecomputedShadows", u"bAcceptsLights" })
            yes(screen, name) = true;
        const Members screens = Inside(machine, screen, u"Bounds");
        screens.Get<Vector>(u"Origin") = { 100, 0, 0 }, screens.Get<Vector>(u"BoxExtent") = { 1, 500, 500 }, screens.Get<float>(u"SphereRadius") = 700;
        yes(house, u"bWorldGeometry") = true;
        state.tree.Add(screen, { { 100, 0, 0 }, { 1, 500, 500 } }, false);
        const float bright = s.still.r.of[0];
        MoveComponent(machine, state, around);
        const bool shines_through = s.still.r.of[0] == bright;
        yes(first, u"CastShadows") = yes(first, u"CastStaticShadows") = true, MoveComponent(machine, state, around);
        Expect(shines_through && bright > 0 && s.still.r.of[0] == 0.0f && !s.shadow, "a wall in between, if the lamp makes shadows");
        Field<int32_t>(machine, around, u"NumVolumeVisibilitySamples") = 64, box.Get<Vector>(u"Origin") = { 0, 500, 0 };
        at(first, u"Translation") = { 200, 500, 0 }, MoveComponent(machine, state, first);
        const ColourWaves partly = again().still;
        yes(screen, u"CastShadow") = false;
        const float seen = partly.r.of[0] / again().still.r.of[0];
        Expect(s.points.size() == 64 && seen > 0.1f && seen < 0.9f && Near(seen * 64, std::round(seen * 64), 0.01f), "a wall that hides half of it");
        Field<int32_t>(machine, around, u"NumVolumeVisibilitySamples") = 4, box.Get<Vector>(u"Origin") = {}, at(first, u"Translation") = { 200, 0, 0 }, MoveComponent(machine, state, first), MoveComponent(machine, state, around);
        Expect(s.still.r.of[0] == bright && s.shadow, "one that casts none");
        yes(first, u"CastShadows") = false;

        // Light that is stored in the level
        auto stored = std::make_shared<StoredLight>();
        stored->extent = 1000, stored->cubes.resize(2);
        LightSample sample;
        sample.place = { 0, 0, -10 }, sample.radius = 100, sample.directions = { 0, 128, 0, 128 }, sample.colours = { { { 129, 200, 200, 200 }, {}, { 129, 50, 50, 50 } } };
        stored->cubes[0].samples = { sample }, stored->cubes[0].parts[7] = 1, sample.place = { 500, 500, 500 }, stored->cubes[1].samples = { sample };
        float weight = 0;
        const ColourWaves found = StoredLightAt(machine, state, *stored, {}, false, weight);
        Expect(Near(weight, 0.009f, 0.0001f) && found.r.of[2] > 0 && found.r.of[2] == found.g.of[2], "a point of stored light nearby");
        StoredLightAt(machine, state, *stored, { 505, 500, 500 }, false, weight);
        const bool deeper = Near(weight, 0.0095f, 0.0001f);
        StoredLightAt(machine, state, *stored, { -500, 500, 500 }, false, weight);
        Expect(deeper && weight == 0.0f, "in a part of the cube, and none elsewhere");
        real(info, u"CharacterLitIndirectBrightness") = 2, real(info, u"CharacterLitIndirectContrastFactor") = 1;
        Expect(Near(StoredLightAt(machine, state, *stored, {}, true, weight).r.of[2], 2 * found.r.of[2], 0.0001f), "brighter for people");
        stored->cubes[0].samples[0].in_shadow = true, real(info, u"CharacterShadowedIndirectBrightness") = 3, real(info, u"CharacterShadowedIndirectContrastFactor") = 2;
        const LightSample& there_is = stored->cubes[0].samples[0];
        const ColourWaves contrasted = StoredLightAt(machine, state, *stored, {}, true, weight);
        ColourWaves plain = found;
        const float even = float(there_is.colours[2][1]) * 2 / 255.0f * 0.009f * WavesAllAround().of[0]; // what comes from all around
        Expect(Near(contrasted.r.of[2], 6 * plain.r.of[2], 0.0001f) && Near(contrasted.r.of[0], 6 * (plain.r.of[0] - even) + 1.5f * even, 0.0001f), "darker places have numbers of their own: more contrast, less from all around");
        stored->cubes[0].samples[0].in_shadow = false;
        ScriptObject &more = make(u"Engine.LevelStreamingPersistent"), &other_level = make(u"Engine.Level"), &other = make(u"Engine.WorldInfo");
        in(more, u"LoadedLevel") = &other_level, put(info, u"StreamingLevels", { &more });
        state.levels.resize(2), state.levels[1].object = &other_level, state.levels[1].actors = { &other };
        real(other, u"CharacterLitIndirectBrightness") = 3, real(other, u"CharacterLitIndirectContrastFactor") = 1;
        Expect(Near(StoredLightAt(machine, state, *stored, {}, true, weight).r.of[2], 3 * found.r.of[2], 0.0001f), "as the level says that another brings along");
        leave(first), state.levels[0].stored_light = stored, MoveComponent(machine, state, around);
        Expect(Near(s.still.r.of[2], found.r.of[2] / 0.009f, 0.001f), "the environment takes it from the first level");

        // As time passes
        in(info, u"Pauser") = nullptr;
        ScriptObject& later = make(u"Engine.DynamicLightEnvironmentComponent");
        yes(later, u"bEnabled") = true, enter(later);
        const Surroundings& waiting = state.surroundings.at(&later);
        Expect(waiting.first && waiting.strongest_new.direction == Vector{ 0, 0, -1 } && waiting.strongest_moving.direction == Vector{ 0, 0, -1 } && waiting.points.empty(), "one that enters while time passes waits for its first turn");
        leave(later);
        Surroundings& changing = state.surroundings.at(&around);
        const auto passes = [&](float now) { real(info, u"TimeSeconds") = now, TickSurroundings(machine, state, around, 0.1f); };
        changing.still = {}, passes(10);
        Expect(s.still.r.of[2] != 0.0f && !s.first && s.looked == 0.0f, "the first time all is worked out");
        real(wall, u"LastRenderTime") = 10, box.Get<Vector>(u"Origin") = { 0, 0, 5 };
        const float before = s.still_new.r.of[0];
        shade(around, u"AmbientGlow", 0.2f), passes(10.05f);
        const bool looked = s.looked == 10.05f && s.between_unseen >= 4 && s.between_unseen <= 6 && s.between >= 0.24f && s.between <= 0.36f && s.still_new.r.of[0] != before;
        const float near_old = s.still.r.of[0];
        box.Get<Vector>(u"Origin") = {}, passes(10.1f);
        Expect(looked && s.looked == 10.05f && s.still.r.of[0] != near_old && s.still.r.of[0] != s.still_new.r.of[0], "after a while it looks again, and turns slowly to what it found");
        yes(around, u"bRequiresNonLatentUpdates") = true, passes(10.11f);
        Expect(s.still.r.of[0] == s.still_new.r.of[0] && Field<uint8_t>(machine, around, u"TickGroup") == 3, "one that may not lag");
        yes(around, u"bEnabled") = false, passes(20);
        yes(around, u"bEnabled") = true;
        leave(around);
        Expect(!s.shadow && !of(u"Engine.SkyLightComponent") && !of(u"Engine.PointLightComponent"), "its lights go with it");
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    auto package = Package::Parse(Engine(), error);
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    try
    {
        OfWaves(), Together();
        InTheWorld(program);
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
