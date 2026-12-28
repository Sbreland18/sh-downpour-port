// Rain in a level: how it begins, changes and ends.

#include "rain.h"

#include "aims.h"
#include "components.h"
#include "graded_sounds.h"
#include "level_steps.h"
#include "lightning.h"
#include "particles.h"
#include "passing.h"
#include "scalar_math.h"
#include "screen_pictures.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kStaticMesh = u"Engine.StaticMeshComponent";

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing for rain");
            return *one;
        }
        ScriptObject& PartOf(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }

        // ---- The curtains (SHGame.SHFxSceneRainSurfaceComponent) ----

        // 82C446A0: where fog is that a camera can be in
        void FindFog(ScriptMachine& m, EngineState& state, ScriptObject& curtains)
        {
            for (ScriptObject* const fog : ActorsOf(m, state, u"SHGame.SHCameraFogVolume"))
            {
                const Members bounds = Inside(m, PartOf(m, *fog, u"BrushComponent"), u"Bounds"); // function 912, 82C3E008
                const Vector center = bounds.Get<Vector>(u"Origin"), reach = bounds.Get<Vector>(u"BoxExtent");
                ScriptArray& all = Field<ScriptArray>(m, curtains, u"FogVolumes");
                InsertInArray(ElementOf(m, curtains, u"FogVolumes"), all, all.count, 1);
                const Members one = InList(m, curtains, u"FogVolumes", all, all.count - 1);
                const auto middle = [](float high, float low) { return (low + high) * 0.5f; };
                const auto half = [](float high, float low) { return (high - low) * 0.5f; };
                const Vector high = { reach.x + center.x, reach.y + center.y, reach.z + center.z }, low = { center.x - reach.x, center.y - reach.y, center.z - reach.z };
                one.Get<Corner>(u"CenterAndExtents") = { { middle(high.x, low.x), middle(high.y, low.y), middle(high.z, low.z) }, { half(high.x, low.x), half(high.y, low.y), half(high.z, low.z) } };
                one.Get<bool>(u"bUseRadialIntensity") = Field<bool>(m, *fog, u"UseRadialFogIntensity");
                one.Get<float>(u"BlendSpeed") = Field<float>(m, *fog, u"BlendSpeed");
                one.Get<float>(u"MaxIntensity") = Field<float>(m, *fog, u"MaximumRadialFogIntensity");
            }
        }

        // Function 632, 82C437E0: a mesh for each curtain
        void HangCurtains(ScriptMachine& m, EngineState& state, ScriptObject& curtains)
        {
            ScriptObject* const rain = As(m, Field<ScriptObject*>(m, curtains, u"Outer"), u"SHGame.SHSceneRainActor");
            if (!rain)
                return;
            ScriptObject* shelter = nullptr;
            const ScriptArray& parts = Field<ScriptArray>(m, *rain, u"Components");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* const one = As(m, At(parts, i), u"Engine.SceneCaptureDepthComponent"))
                    shelter = one;
            if (!shelter)
                return;
            const Vector where = Field<Vector>(m, *rain, u"Location");
            const Members seen = Inside(m, curtains, u"DepthCameraInfo");
            seen.Get<Vector>(u"Position") = Field<Vector>(m, *shelter, u"Translation");
            seen.Get<Rotator>(u"Rotation") = Field<Rotator>(m, *shelter, u"Rotation");
            seen.Get<float>(u"FarPlane") = Field<float>(m, *shelter, u"FarPlane");
            seen.Get<float>(u"NearPlane") = Field<float>(m, *shelter, u"NearPlane");
            seen.Get<float>(u"FrustumSizeX") = seen.Get<float>(u"FrustumSizeY") = float(Field<int32_t>(m, *shelter, u"FrustumSize")) * Field<float>(m, curtains, u"sizecoeff");
            FindFog(m, state, curtains);
            ScriptArray& in_fog = Field<ScriptArray>(m, curtains, u"FogSurfacesInfo");
            const ObjectVariable& kind = ElementOf(m, curtains, u"FogSurfacesInfo");
            ResizeArray(kind, in_fog, 0);
            const ScriptArray& all = Field<ScriptArray>(m, curtains, u"RainSurfaces");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members curtain = InList(m, curtains, u"RainSurfaces", all, i);
                ScriptObject& mesh = Needed(m.MakeObject(m.Program().Find(kStaticMesh), Field<ScriptObject*>(m, curtains, u"Outer"), {}, nullptr));
                ChangeStaticMesh(m, state, mesh, Field<ScriptObject*>(m, curtains, u"RainPlane"));
                Field<float>(m, mesh, u"Scale") = 1.25f;
                const float angle = SeenAngle(m, state).value_or(90.0f);
                const uint8_t way = curtain.Get<uint8_t>(u"Orientation"); // 0 across, 1 along
                const float along = curtain.Get<float>(u"OrientedDepthFrustumPos");
                Vector at = seen.Get<Vector>(u"Position");
                at.z = LessMul(seen.Get<float>(u"FarPlane") - seen.Get<float>(u"NearPlane"), 0.5f, at.z);
                if (way == 0)
                    at.x = MulAdd(seen.Get<float>(u"FrustumSizeX") * 0.5f, along, at.x);
                else if (way == 1)
                    at.y = LessMul(seen.Get<float>(u"FrustumSizeY") * 0.5f, along, at.y);
                Field<Vector>(m, mesh, u"Translation") = at;
                Field<Rotator>(m, mesh, u"Rotation") = ToRotator(way == 1 ? Vector{ 0.0f, 1.0f, 0.0f } : Vector{ 1.0f, 0.0f, 0.0f });
                Field<Vector>(m, mesh, u"Scale3D") = SizeOfCurtain(m, curtains, curtain, angle);
                Field<bool>(m, mesh, u"AbsoluteRotation") = false;
                ScriptObject* paint = m.Use(curtain.Get<ScriptObject*>(u"MatInst"));
                if (!paint)
                {
                    paint = &Needed(m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr));
                    Field<ScriptObject*>(m, *paint, u"Parent") = Field<ScriptObject*>(m, curtains, way == 0 ? u"SceneRainMat" : u"SceneRainVMat"); // function 436, 82424E80
                }
                const auto number = [&](const char16_t* name, float value) { SetMaterialNumber(m, *paint, m.NameFrom(name), value); };
                number(u"codeDepthMapV", LessMul(along + 1.0f, 0.5f, 1.0f));
                number(u"codeRainfallSpeedCoeff", MulSub(float(m.random.Next()), 0x1.0002p-15f, 0.5f) + 1.0f);
                number(u"codeRainSpeedX", float(m.random.Next()) * 0x1.0002p-17f);
                SetMaterialTexture(m, *paint, m.NameFrom(u"codeTexture"), curtain.Get<ScriptObject*>(u"TexParam"));
                number(u"codeIntensity", curtain.Get<float>(u"Intensity"));
                number(u"codeOpacity", curtain.Get<float>(u"Opacity"));
                number(u"codeOcclusionIntensity", curtain.Get<float>(u"OcclusionIntensity"));
                if (curtain.Get<bool>(u"bCameraFogSurface"))
                {
                    ResizeArray(kind, in_fog, in_fog.count + 1);
                    reinterpret_cast<int32_t*>(in_fog.data)[in_fog.count - 1] = i;
                }
                if (ScriptArray& paints = Field<ScriptArray>(m, mesh, u"Materials"); paints.count <= 0 || At(paints, 0) != paint)
                {
                    if (paints.count < 1)
                        ResizeArray(ElementOf(m, mesh, u"Materials"), paints, 1);
                    reinterpret_cast<ScriptObject**>(paints.data)[0] = paint;
                    MarkComponent(m, state, mesh, Change::Everything);
                }
                for (const char16_t* flag : { u"bAcceptsDecals", u"CastShadow", u"bAcceptsLights", u"bAcceptsDynamicDecals" })
                    Field<bool>(m, mesh, flag) = false;
                Field<int32_t>(m, mesh, u"TranslucencySortPriority") = WholeNumber(float(Floor(double((along + 1.0f) * 0.5f * 100.0f))));
                curtain.Get<ScriptObject*>(u"MatInst") = paint;
                curtain.Get<ScriptName>(u"BuiltSurfaceName") = Field<ScriptName>(m, mesh, u"Name");
                curtain.Get<Vector>(u"LastPosition") = where;
                AttachToActor(m, state, *rain, &mesh);
            }
        }

        // Function 636, 82C443A8: from now on it is these, and the rain is as `info` says
        void ChooseCurtains(ScriptMachine& m, EngineState& state, ScriptObject& curtains, const ScriptArray& planes, const Members& plane_like, const std::function<void(const Members&)>& info)
        {
            if (planes.count)
            {
                ScriptArray& all = Field<ScriptArray>(m, curtains, u"RainSurfaces");
                ResizeArray(ElementOf(m, curtains, u"RainSurfaces"), all, 0);
                ResizeArray(ElementOf(m, curtains, u"RainSurfaces"), all, std::max(planes.count, 0));
                for (int32_t i = 0; i < planes.count; i++)
                {
                    const Members plane(m, plane_like.Type(), planes.data + size_t(i) * plane_like.Type().size), one = InList(m, curtains, u"RainSurfaces", all, i);
                    const float intensity = plane.Get<float>(u"Intensity");
                    const bool in_fog = plane.Get<bool>(u"AffectedByCameraFogVolumes");
                    one.Get<uint8_t>(u"Orientation") = plane.Get<uint8_t>(u"Orientation");
                    one.Get<float>(u"OrientedDepthFrustumPos") = plane.Get<float>(u"RelativeFrustumPosition");
                    one.Get<bool>(u"bCameraFogSurface") = in_fog;
                    one.Get<float>(u"DefinedFogIntensity") = in_fog ? intensity : 0.0f;
                    one.Get<ScriptObject*>(u"MatInst") = plane.Get<ScriptObject*>(u"RainMaterialInstance");
                    one.Get<ScriptObject*>(u"TexParam") = plane.Get<ScriptObject*>(u"TextureParameter");
                    one.Get<float>(u"Intensity") = intensity;
                    one.Get<float>(u"Opacity") = plane.Get<float>(u"Opacity");
                    one.Get<float>(u"OcclusionIntensity") = plane.Get<float>(u"OcclusionIntensity");
                }
                const Members wanted = Inside(m, curtains, u"DesiredStateInfo");
                info(wanted);
                float& takes = Field<float>(m, curtains, u"FullDesiredStateTime");
                const float more = wanted.Inside(u"Blends").Get<float>(u"BlendInDuration");
                takes = takes > 0.0f ? takes + more : more;
            }
            HangCurtains(m, state, curtains);
            if (planes.count)
                Field<bool>(m, curtains, u"bIsInitialized") = true;
        }

        // ---- The rain itself ----

        // 82C486D0: as many splashes as there can be, none of them seen yet
        void MakeSplashes(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            if (const std::optional<float> angle = SeenAngle(m, state))
                Field<float>(m, rain, u"SplashFOV") = *angle * 0.9f;
            const int32_t many = Field<int32_t>(m, rain, u"NumSplashes");
            ScriptArray& times = Field<ScriptArray>(m, rain, u"SplashData");
            ResizeArray(ElementOf(m, rain, u"SplashData"), times, 0);
            if (many > 0)
                ResizeArray(ElementOf(m, rain, u"SplashData"), times, many);
            ScriptObject& splashes = PartOf(m, rain, u"SplashComponent");
            ScriptObject* const mesh = Field<ScriptObject*>(m, rain, u"SplashMeshComponent");
            for (int32_t i = 0; i < many; i++)
            {
                if (!mesh)
                    continue;
                ScriptArray& all = Field<ScriptArray>(m, splashes, u"geomInstances"); // function 284 of SHGame.InstancedComponent, 82B16370
                InsertInArray(ElementOf(m, splashes, u"geomInstances"), all, all.count, 1);
                const Members one = InList(m, splashes, u"geomInstances", all, all.count - 1), like = one.Inside(u"InstanceData");
                one.Get<ScriptObject*>(u"iMeshComponent") = mesh;
                one.Get<int32_t>(u"foliageActorIndex") = -1;
                one.Get<bool>(u"bChanged") = true;
                const float size = Field<float>(m, rain, u"TEMP_SplashScale");
                like.Get<Vector>(u"XAxis") = { 1.0f, 0.0f, 0.0f }, like.Get<Vector>(u"YAxis") = { 0.0f, 1.0f, 0.0f }, like.Get<Vector>(u"ZAxis") = { 0.0f, 0.0f, 1.0f };
                like.Get<float>(u"DistanceFactorSquared") = 0.1f;
                like.Get<Vector>(u"Scale") = { size, size, size * 2.0f };
                like.Get<bool>(u"bUseInstancedMeshAsBillboard") = like.Get<bool>(u"bUseZRotationOnly") = true;
            }
            // Function 316 of it, 82B16980: how far they are drawn
            const ScriptArray& all = Field<ScriptArray>(m, splashes, u"geomInstances");
            for (int32_t i = 0; i < all.count; i++)
                InList(m, splashes, u"geomInstances", all, i).Inside(u"InstanceData").Get<float>(u"DistanceFactorSquared") = 0.1f;
            if (Field<ScriptArray>(m, splashes, u"foliageActors").count)
                throw NotWritten("splashes of rain that are drawn already");
        }

        // Function 892, 82C498D8
        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& rain, const ScriptArray& planes, const Members& plane_like)
        {
            Field<float>(m, rain, u"CurrentTransitionStartTime") = Field<float>(m, rain, u"TransitionBlendDuration") = 0.0f;
            bool shelters = false;
            for (int32_t i = 0; i < planes.count && !shelters; i++)
                shelters = Members(m, plane_like.Type(), planes.data + size_t(i) * plane_like.Type().size).Get<float>(u"OcclusionIntensity") > 0.0f;
            if (!shelters)
                if (ScriptObject& depth = PartOf(m, rain, u"DepthCaptureComponent"); Field<float>(m, depth, u"FrameRate") != 0.01f)
                {
                    Field<float>(m, depth, u"FrameRate") = 0.01f; // hardly ever
                    MarkComponent(m, state, depth, Change::Everything);
                }
            ChooseCurtains(m, state, PartOf(m, rain, u"RainSurfacesComponent"), planes, plane_like, [](const Members& info) {
                info.Inside(u"Blends").Get<float>(u"BlendInDuration") = 0.0f;
                info.Inside(u"Blends").Get<float>(u"Duration") = 2147483648.0f;
                info.Inside(u"Blends").Get<float>(u"BlendOutDuration") = 0.0f;
                info.Get<float>(u"RainStrength") = 0.0f; // the original leaves this one as it was on its stack
                info.Get<float>(u"Opacity") = info.Get<float>(u"OcclusionIntensity") = 0.0f;
                info.Get<float>(u"Intensity") = info.Get<float>(u"UShift") = info.Get<float>(u"VShift") = info.Get<float>(u"AnimationSpeed") = 1.0f;
                info.Get<int32_t>(u"MaxSplashCount") = 0;
            });
            WetLens(m, state, PartOf(m, rain, u"WetLensComponent"));
            ScriptObject* const pool = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"MyEmitterPool"));
            if (!pool || !Is(m, *pool, u"SHGame.SHEmitterPool"))
                throw ScriptError("rain without the level's particles");
            Field<ScriptObject*>(m, rain, u"NearCameraRainParticleSystemComponent") =
                SpawnEffectOn(m, state, *pool, Field<ScriptObject*>(m, rain, u"NearCameraRainParticleSystemTemplate"), { 150.0f, 0.0f, 100.0f }, {}, &rain, true);
        }

        // Function 900, 82C49BF0: it stops little by little, then the rain is gone
        void End(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            Field<bool>(m, rain, u"bIsInDeferredDestroyState") = true;
            const Members last = Inside(m, rain, u"DesiredState");
            std::vector<std::byte> values(last.Type().size); // nothing in it needs more than its bytes
            const Members none(m, last.Type(), values.data());
            CopyValues(none.Type(), none.Data(), last.Data());
            const Members times = none.Inside(u"Blends");
            times.Get<float>(u"BlendInDuration") = times.Get<float>(u"BlendOutDuration");
            times.Get<float>(u"Duration") = 1.0f, times.Get<float>(u"BlendOutDuration") = 0.0f;
            none.Get<float>(u"RainStrength") = none.Get<float>(u"Opacity") = none.Get<float>(u"Intensity") = 0.0f;
            none.Get<int32_t>(u"MaxSplashCount") = 0;
            ChangeRain(m, state, rain, none);
        }

        // Function 888 of SHGame.SHRainOcclusionActor, 82C47E90: what keeps the rain off is only there for the rain
        void Shelter(ScriptMachine& m, EngineState& state, ScriptObject& shelter, ScriptObject* rain)
        {
            const auto show = [&](bool shown) {
                if (Field<bool>(m, shelter, u"bHidden") != shown)
                    return false;
                Field<bool>(m, shelter, u"bHidden") = !shown;
                Field<bool>(m, shelter, u"bNetDirty") = true;
                return true;
            };
            if (!rain && show(false))
                MarkActor(m, state, shelter, Change::Everything);
            SetOwner(m, state, shelter, rain);
            Field<bool>(m, shelter, u"bOnlyOwnerSee") = rain != nullptr;
            MarkActor(m, state, shelter, Change::Everything);
            if (rain && show(true))
                MarkActor(m, state, shelter, Change::Everything);
        }
        void TellShelters(ScriptMachine& m, EngineState& state, ScriptObject& effects)
        {
            ScriptObject* const rain = Field<ScriptObject*>(m, effects, u"SceneRainEffect");
            for (int32_t i = 0; i < Field<ScriptArray>(m, effects, u"SHRainOcclusionActors").count; i++)
                if (ScriptObject* const one = m.Use(At(Field<ScriptArray>(m, effects, u"SHRainOcclusionActors"), i)); one || !rain) // the original only looks whether there is one when rain begins
                    Shelter(m, state, Needed(one), rain);
        }

        const ObjectType& PlaneType(ScriptMachine& m) // of a curtain as level scripts describe it
        {
            const DefinitionId step = m.Program().Find(u"SHGame.SeqAct_ToggleWeatherSystem");
            return *Needed(m.DefaultObject(m.World().Refer(step.package, step.object))).type->by_name.at({ m.World().Names().Index(u"SceneRainPlanes"), 0 })->element->structure;
        }
    }

    // 826C3D38 and function 1400 of a player, 82BF7CE8: how much of the way around the first player sees, in whole degrees
    std::optional<float> SeenAngle(ScriptMachine& m, EngineState& state)
    {
        const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
        for (int32_t i = 0; i < players.count; i++)
            if (ScriptObject* const player = At(players, i))
                if (ScriptObject* const who = Field<ScriptObject*>(m, *player, u"Actor"))
                {
                    if (!Is(m, *who, u"SHGame.SHPlayerController"))
                        break;
                    ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, *who, u"PlayerCamera"));
                    return float(WholeNumber(!camera ? Field<float>(m, *who, u"FOVAngle")
                                             : Field<bool>(m, *camera, u"bLockedFOV") ? Field<float>(m, *camera, u"LockedFOV") : Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<float>(u"FOV")));
                }
        return std::nullopt;
    }

    // 82C44588: how large a curtain is where it hangs before the camera
    Vector SizeOfCurtain(ScriptMachine& m, ScriptObject& curtains, const Members& curtain, float angle)
    {
        const Members seen = Inside(m, curtains, u"DepthCameraInfo");
        const float wide = seen.Get<float>(u"FrustumSizeX"), deep = seen.Get<float>(u"FarPlane") - seen.Get<float>(u"NearPlane");
        const float half = angle * 0.5f, place = (curtain.Get<float>(u"OrientedDepthFrustumPos") + 1.0f) * 0.5f * wide;
        const float grown = float(Tan(double(float(double(half) * 0.017453292519943295)))) * place * 0x1.47ae14p-10f;
        const float times = grown - 1.0f >= 0.0f ? grown : 1.0f;
        if (ScriptObject* const paint = m.Use(curtain.Get<ScriptObject*>(u"MatInst")))
            SetMaterialNumber(m, *paint, m.NameFrom(u"codeFOV_TilingCorrection"), times);
        return { times * (wide * 0.01f), times * (seen.Get<float>(u"FrustumSizeY") * 0.01f), times * (deep * 0.01f) };
    }

    void SoundOfRain(ScriptMachine& m, EngineState& state, float strength, float seconds)
    {
        for (ScriptObject* const one : ActorsOf(m, state, u"SHGame.SHDynamicSoundBase"))
            if (Is(m, *one, u"SHGame.SHDynamicRainSound") || Is(m, *one, u"SHGame.SHDynamicThunderSound"))
                ChangeDynamicSound(m, state, *one, strength, seconds);
    }

    int32_t SplashesOf(ScriptMachine& m, EngineState& state, ScriptObject& rain)
    {
        const auto most = [&](const char16_t* which) { return float(Inside(m, rain, which).Get<int32_t>(u"MaxSplashCount")); };
        const float all = float(Field<int32_t>(m, rain, u"NumSplashes")), now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
        const float many = Passing(now, Field<float>(m, rain, u"CurrentTransitionStartTime"), float(double(Field<float>(m, rain, u"TransitionBlendDuration")) + 1e-8), most(u"CurrentState"), most(u"DesiredState"));
        return WholeNumber(float(Floor(double(many - all >= 0.0f ? all : many))));
    }

    void ChangeRain(ScriptMachine& m, EngineState& state, ScriptObject& rain, const Members& wanted)
    {
        const Members now = Inside(m, rain, u"CurrentState"), next = Inside(m, rain, u"DesiredState");
        const int32_t splashes = SplashesOf(m, state, rain);
        const bool fewer = wanted.Get<int32_t>(u"MaxSplashCount") < splashes;
        Field<bool>(m, rain, u"ArrayCleanup") = fewer;
        int32_t& before = Field<int32_t>(m, rain, u"ArrayCleanupSize");
        before = fewer ? std::max(before, splashes) : splashes;
        CopyValues(now.Type(), now.Data(), next.Data());
        CopyValues(next.Type(), next.Data(), wanted.Data());
        const float takes = next.Inside(u"Blends").Get<float>(u"BlendInDuration");
        Field<float>(m, rain, u"TransitionBlendDuration") = takes;
        Field<float>(m, rain, u"CurrentTransitionStartTime") = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
        SoundOfRain(m, state, next.Get<float>(u"RainStrength"), takes);
        ScriptObject& curtains = PartOf(m, rain, u"RainSurfacesComponent");
        const Members info = Inside(m, curtains, u"DesiredStateInfo");
        CopyValues(info.Type(), info.Data(), wanted.Data());
        Field<float>(m, curtains, u"FullDesiredStateTime") = takes;
    }

    void StartRain(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptArray& planes, const Members& info, ScriptObject* camera)
    {
        ScriptObject*& rain = Field<ScriptObject*>(m, effects, u"SceneRainEffect");
        if (!rain)
        {
            const DefinitionId kind = m.Program().Find(u"SHGame.SHSceneRainActor");
            rain = MakeActor(m, state, m.World().Refer(kind.package, kind.object), nullptr, {}, {}, {}, nullptr, false, nullptr);
            if (camera)
                Field<ScriptObject*>(m, Needed(rain), u"TargetCamera") = camera; // function 896, 82C498D0
            Begin(m, state, Needed(rain), planes, Members(m, PlaneType(m), nullptr));
        }
        ChangeRain(m, state, *m.Use(rain), info);
        if (!Field<ScriptObject*>(m, effects, u"Outer")) // 82369790
            throw ScriptError("the effects of a picture without a game");
        TellShelters(m, state, effects);
        Field<float>(m, effects, u"MaximumCharacterWatering") = info.Get<bool>(u"bUseWaterEffect") ? info.Get<float>(u"CharactersMaximumWetState") : 0.0f;
        Field<int32_t>(m, effects, u"EnabledEffectsMask") |= 1;
    }
    void StopRain(ScriptMachine& m, EngineState& state, ScriptObject& effects)
    {
        ScriptObject*& rain = Field<ScriptObject*>(m, effects, u"SceneRainEffect");
        if (!rain)
            return;
        End(m, state, *m.Use(rain));
        rain = nullptr;
        TellShelters(m, state, effects);
        Field<int32_t>(m, effects, u"EnabledEffectsMask") &= 0x7FFFFFFE;
    }

    void RegisterRain(ScriptMachine& machine, EngineState& state)
    {
        const auto rain = [&machine](const std::u16string& name, std::function<void(NativeCall&)> what) { machine.Register(u"SHGame.SHSceneRainActor." + name, std::move(what)); };
        rain(u"InitSplashes", [&state](NativeCall& call) { // 82B8D818
            MakeSplashes(call.machine, state, *call.self);
            call.Return(int32_t(0));
        });
        rain(u"InitiateDeferredDestroy", [&state](NativeCall& call) {
            End(call.machine, state, *call.self);
            call.Return(true);
        });
        rain(u"DefineViewCamera", [](NativeCall& call) { Field<ScriptObject*>(call.machine, *call.self, u"TargetCamera") = call.Get<ScriptObject*>(0); });
    }
}
