// Rain in each frame: splashes around the player, curtains that follow the view, and water on the lens.

#include "aims.h"
#include "components.h"
#include "level_steps.h"
#include "lightning.h"
#include "passing.h"
#include "player_turn.h"
#include "rain.h"
#include "scalar_math.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr float kNowhere = -99999.0f, kSplashLasts = 0.6f, kPart = 0x1.0002p-15f; // 1 / 32767

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing for rain that falls");
            return *one;
        }
        ScriptObject& PartOf(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        float Now(ScriptMachine& m, const EngineState& state) { return Field<float>(m, *WorldInfo(state), u"TimeSeconds"); }
        float Part(ScriptMachine& m) { return float(m.random.Next()) * kPart; }

        Vector ToOne(const Vector& v) // 82343A08
        {
            Vector r = v;
            r.Normalize();
            return r;
        }
        Vector Ahead(const Rotator& turn) // 8234FF38
        {
            const auto axis = Matrix::FromRotationAndOrigin(turn, {}).m[0];
            return { axis[0], axis[1], axis[2] };
        }

        // 82C48430, and the first half of 82C47F50: whose view counts
        struct Eyes
        {
            Vector at, around; // where the camera is, and what it turns around
            Rotator turn;
        };
        std::optional<Eyes> EyesOf(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            const auto of_actor = [&](ScriptObject& camera) {
                const Vector at = Field<Vector>(m, camera, u"Location"), shift = Field<Vector>(m, camera, u"PrePivot");
                return Eyes{ at, { at.x + shift.x, at.y + shift.y, at.z + shift.z }, Field<Rotator>(m, camera, u"Rotation") };
            };
            if (ScriptObject* const own = m.Use(Field<ScriptObject*>(m, rain, u"TargetCamera")))
                return of_actor(*own);
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); // 82C4B650
            ScriptObject* const seat = players.count > 0 ? m.Use(At(players, 0)) : nullptr;
            ScriptObject* const player = seat ? m.Use(Field<ScriptObject*>(m, *seat, u"Actor")) : nullptr;
            if (!player)
                return std::nullopt;
            ScriptObject* const camera = Field<ScriptObject*>(m, *player, u"PlayerCamera");
            if (ScriptObject* const still = As(m, camera ? m.Use(Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target")) : player, u"Engine.CameraActor"))
                return of_actor(*still);
            if (!As(m, camera, u"SHGame.SHPlayerCamera"))
                return std::nullopt;
            const Members view = Inside(m, *camera, u"CameraCache").Inside(u"POV");
            const Vector pivot = Field<Vector>(m, PartOf(m, *camera, u"ActiveCameraMode"), u"PivotLocation");
            const auto& of = Field<Matrix>(m, *camera, u"PawnMatrix").m;
            const auto axis = [&](int i) { return MulAdd(of[0][i], pivot.x, MulAdd(of[2][i], pivot.z, of[1][i] * pivot.y)) + of[3][i]; };
            return Eyes{ view.Get<Vector>(u"Location"), { axis(0), axis(1), axis(2) }, view.Get<Rotator>(u"Rotation") };
        }

        // ---- The splashes (SHGame.InstancedComponent) ----

        const char16_t* const kWhere[] = { u"Location", u"XAxis", u"YAxis", u"ZAxis", u"Scale" };

        // Functions 300 and 304, 82B16858 and 82B16758, which leave out whether it turns to the camera
        void ChangeInstance(ScriptMachine& m, ScriptObject& splashes, int32_t i, const Vector (&where)[5], const Vector& custom, float distance)
        {
            const ScriptArray& all = Field<ScriptArray>(m, splashes, u"geomInstances");
            if (i > all.count)
                return;
            if (i < 0 || i == all.count) // the original looks one too far
                throw ScriptError("a splash of rain that there is not");
            const Members one = InList(m, splashes, u"geomInstances", all, i), like = one.Inside(u"InstanceData");
            for (int k = 0; k < 5; k++)
                like.Get<Vector>(kWhere[k]) = where[k];
            like.Get<Vector>(u"CustomParameter") = custom;
            like.Get<float>(u"DistanceFactorSquared") = distance;
            one.Get<bool>(u"bChanged") = true;
        }

        // 82C48B70: how high the ground is there, and whether somebody stands on it
        float GroundAt(ScriptMachine& m, EngineState& state, ScriptObject& rain, float x, float y, bool& somebody)
        {
            constexpr uint32_t kSeen = 0x2097, kSkin = 0x20400;
            const float z = Field<Vector>(m, rain, u"Location").z;
            somebody = false;
            LineHit hit = WorldLine(m, state, nullptr, { x, y, z + 500.0f }, { x, y, z - 400.0f }, {}, kSeen);
            if (!hit.actor || hit.location.z > z + 200.0f)
                return kNowhere;
            if (Is(m, *hit.actor, u"SHGame.SHPawn"))
            {
                const Vector at = hit.location;
                if (!ComponentLine(m, state, PartOf(m, *hit.actor, u"Mesh"), { at.x, at.y, at.z + 50.0f }, { at.x, at.y, at.z - 100.0f }, {}, kSkin, hit))
                    return kNowhere;
                somebody = true;
            }
            return Field<float>(m, rain, u"TEMP_ZOffset") + hit.location.z;
        }

        // 82C48D38: an eighth of them at most begins anew in each frame
        void TickSplashes(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            const float now = Now(m, state);
            const int32_t active = SplashesOf(m, state, rain);
            Field<int32_t>(m, rain, u"LastFrameActiveSplashesNum") = active;
            const float lasts = MulAdd(float(m.random.Next()), 0x1.0002p-17f, 1.0f) * kSplashLasts;
            const ScriptArray& times = Field<ScriptArray>(m, rain, u"SplashData");
            const auto began = [&](int32_t i) -> float& {
                if (i >= times.count)
                    throw ScriptError("a splash of rain without its time");
                return reinterpret_cast<float*>(times.data)[i];
            };
            for (int32_t i = 0, made = 0; i < active && made <= active / 8; i++)
            {
                if (now - began(i) < lasts)
                    continue;
                made++;
                const float sees = Field<float>(m, rain, u"SplashFOV");
                const float from = LessMul(sees, 0.5f, 360.0f);
                const auto angle = float(std::fmod(double(MulAdd(sees, Part(m), from)), 360.0));
                const bool near_by = Part(m) < 0.8;
                const float away = near_by ? MulAdd(Field<float>(m, rain, u"SplashInnerDistance"), Part(m), 175.0f) : MulAdd(Field<float>(m, rain, u"SplashOuterDistance"), Part(m), 500.0f);
                const int32_t yaw = int32_t(uint32_t(Field<Rotator>(m, rain, u"Rotation").yaw) + uint32_t(WholeNumber(float(Floor(double(angle * 0x1.6c16c2p+7f)))))) % 65535;
                const Vector way = ToOne(Ahead({ 0, yaw, 0 })), middle = Field<Vector>(m, rain, u"Location");
                const float x = middle.x + way.x * away, y = middle.y + way.y * away;
                bool somebody = false;
                const float z = GroundAt(m, state, rain, x, y, somebody);
                const float part = Part(m);
                float large = (part + 0.75f) * 0.8f, picture = 0.75f; // on somebody: the last of four pictures
                if (somebody)
                    large = float(double(large) * 0.5);
                else
                    picture = float(WholeNumber(float(Floor(double(part * 3.0f))))) * 0.25f;
                const float by = Field<float>(m, rain, u"TEMP_SplashScale");
                const float wide = by * large, high = float(double(by) * double(large) * 1.75);
                const float ends = kSplashLasts - float(std::fmod(double(now), double(kSplashLasts)));
                ScriptObject& splashes = PartOf(m, rain, u"SplashComponent");
                ChangeInstance(m, splashes, i, { { x, y, z }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { wide, wide, high } }, { ends, kSplashLasts, picture }, 0.1f);
                began(i) = now;
            }
            if (!Field<bool>(m, rain, u"ArrayCleanup"))
                return;
            const int32_t before = Field<int32_t>(m, rain, u"ArrayCleanupSize"), wanted = Inside(m, rain, u"DesiredState").Get<int32_t>(u"MaxSplashCount");
            int32_t gone = 0;
            for (int32_t i = active; i < before; i++)
                if (!(now - began(i) < kSplashLasts))
                {
                    ScriptObject& splashes = PartOf(m, rain, u"SplashComponent");
                    const ScriptArray& all = Field<ScriptArray>(m, splashes, u"geomInstances");
                    if (i >= all.count)
                        throw ScriptError("a splash of rain that there is not");
                    const Members one = InList(m, splashes, u"geomInstances", all, i);
                    one.Inside(u"InstanceData").Get<Vector>(u"Location").z = kNowhere;
                    one.Get<bool>(u"bChanged") = true;
                    gone++;
                }
            if (before - wanted == gone)
                Field<bool>(m, rain, u"ArrayCleanup") = (wanted & 1) != 0; // as the original does it: over, if an even number is wanted
        }

        // Function 324, 82B16A68: all instances of one mesh are one component of the actor
        void DrawInstances(ScriptMachine& m, EngineState& state, ScriptObject& splashes, ScriptObject& actor)
        {
            const ScriptArray &all = Field<ScriptArray>(m, splashes, u"geomInstances"), &drawn = Field<ScriptArray>(m, splashes, u"foliageActors");
            ScriptObject* const light = m.Use(Field<ScriptObject*>(m, splashes, u"lightEnv"));
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, splashes, u"geomInstances", all, i);
                int32_t &which = one.Get<int32_t>(u"foliageActorIndex"), &number = one.Get<int32_t>(u"actorInstanceIndex");
                const auto takes_place = [&](ScriptObject& in) {
                    ScriptArray& instances = Field<ScriptArray>(m, in, u"LitInstances");
                    one.Get<bool>(u"bChanged") = true;
                    number = instances.count;
                    InsertInArray(ElementOf(m, in, u"LitInstances"), instances, number, 1);
                };
                if (which == -1)
                {
                    ScriptObject& mesh = Needed(m.Use(one.Get<ScriptObject*>(u"iMeshComponent")));
                    ScriptObject* const shape = Field<ScriptObject*>(m, mesh, u"StaticMesh");
                    for (int32_t k = 0; k < drawn.count && which == -1; k++)
                        if (Field<ScriptObject*>(m, Needed(m.Use(At(drawn, k))), u"InstanceStaticMesh") == shape)
                            which = k;
                    if (which == -1)
                    {
                        const bool first = drawn.count == 0;
                        ScriptObject& made = Needed(m.MakeObject(m.Program().Find(u"Engine.FoliageComponent"), &actor, {}, nullptr));
                        Append(m, splashes, u"foliageActors", &made);
                        which = drawn.count - 1;
                        for (const char16_t* flag : { u"bSelectable", u"bAcceptsDecals", u"bAcceptsDynamicDecals", u"bAcceptsDecalsDuringGameplay", u"bAcceptsFoliage", u"bForceDirectLightMap", u"CastShadow",
                                                      u"bCastDynamicShadow", u"bUsePrecomputedShadows", u"bAcceptsLights", u"bAcceptsDynamicLights", u"CanBlockCamera" })
                            Field<bool>(m, made, flag) = false;
                        Field<ScriptObject*>(m, made, u"InstanceStaticMesh") = shape;
                        Field<ScriptObject*>(m, made, u"Material") = PaintOf(m, state, mesh, 0);
                        Field<float>(m, made, u"MaxDrawRadius") = Field<float>(m, splashes, u"DrawRadius");
                        Field<Vector>(m, made, u"MaxScale") = Field<Vector>(m, splashes, u"MaxScale");
                        Field<Vector>(m, made, u"MinScale") = Field<Vector>(m, splashes, u"MinScale");
                        const float lit = Field<float>(m, splashes, u"StaticLightingScale");
                        const ObjectVariable &simple = VariableOf(m, *made.type, u"SimpleStaticLightingScale"), &directional = VariableOf(m, *made.type, u"DirectionalStaticLightingScale");
                        for (int k = 0; k < 3; k++)
                            for (const ObjectVariable* const scale : { &simple, &directional })
                                reinterpret_cast<float*>(made.data + scale->offset)[k] = lit;
                        if (light)
                        {
                            SetLightEnvironment(m, state, made, light);
                            if (!first)
                                throw NotWritten("splashes of several meshes with a light of their own"); // they get channels for light too
                            Field<bool>(m, made, u"bDontUseFoliageLCI") = true;
                            AppendNew(m, *light, u"AffectedComponents", &made);
                        }
                        for (const char16_t* const list : { u"Components", u"AllComponents" })
                            Append(m, actor, list, &made);
                    }
                    takes_place(*At(drawn, which));
                }
                if (one.Get<bool>(u"bChanged") && drawn.count)
                {
                    if (which < 0 || which >= drawn.count)
                        throw ScriptError("a splash that is not drawn");
                    ScriptObject& in = Needed(m.Use(At(drawn, which)));
                    const ScriptArray& instances = Field<ScriptArray>(m, in, u"LitInstances");
                    if (number < 0 || number >= instances.count)
                        throw ScriptError("a splash that is not among those that are drawn");
                    const Members to = InList(m, in, u"LitInstances", instances, number), from = one.Inside(u"InstanceData");
                    for (const char16_t* const name : kWhere)
                        to.Get<Vector>(name) = from.Get<Vector>(name);
                    to.Get<Vector>(u"CustomShaderParameter") = from.Get<Vector>(u"CustomParameter");
                    to.Get<float>(u"DistanceFactorSquared") = from.Get<float>(u"DistanceFactorSquared");
                    for (const char16_t* const flag : { u"bUseInstancedMeshAsBillboard", u"bUseZRotationOnly" })
                        to.Get<bool>(flag) = from.Get<bool>(flag);
                    one.Get<bool>(u"bChanged") = false;
                }
            }
            if (!drawn.count)
            {
                const ScriptArray& parts = Field<ScriptArray>(m, actor, u"Components");
                for (int32_t i = 0; i < parts.count; i++)
                    if (ScriptObject* const part = At(parts, i); part && Is(m, *part, u"Engine.FoliageComponent"))
                        Append(m, splashes, u"foliageActors", part);
            }
            Field<bool>(m, splashes, u"bNotInitialized") = false;
        }

        // ---- The rest of it ----

        // 82C492F0: the more it is looked up into, the more water is on the lens
        void WetLensNow(ScriptMachine& m, EngineState& state, ScriptObject& rain, float outside)
        {
            const std::optional<Eyes> eyes = EyesOf(m, state, rain);
            if (!eyes)
                throw ScriptError("rain that nobody sees"); // the original goes on with what is on its stack
            const Vector way = ToOne(Ahead(eyes->turn));
            const float up = MulAdd(way.x + way.y, 0.0f, way.z), wet = up >= 0.0f ? up : 0.0f;
            const float next = Field<float>(m, rain, u"LastWetLensUpdateTime") + float(m.random.Next()) * 0x1.33359ap-17f + 0.2f;
            if (next < Now(m, state) && wet > 0.3f)
                Splash(m, PartOf(m, rain, u"WetLensComponent"), Inside(m, rain, u"CurrentState").Get<float>(u"Intensity") * wet * outside);
        }

        // 82C497B8: how much is seen of the drops before the camera. Function 384 of particles, 828ADDD8: all materials that they can have
        void ShowDrops(ScriptMachine& m, ScriptObject& rain, float outside)
        {
            ScriptObject* const of = m.Use(Field<ScriptObject*>(m, PartOf(m, rain, u"NearCameraRainParticleSystemComponent"), u"Template"));
            if (!of)
                return;
            const float seen = Inside(m, rain, u"CurrentState").Get<float>(u"Opacity") * outside;
            const ScriptArray& emitters = Field<ScriptArray>(m, *of, u"Emitters");
            for (int32_t i = 0; i < emitters.count; i++)
            {
                const ScriptArray& levels = Field<ScriptArray>(m, Needed(m.Use(At(emitters, i))), u"LODLevels");
                for (int32_t k = 0; k < levels.count; k++)
                {
                    ScriptObject& level = Needed(m.Use(At(levels, k)));
                    if (!Field<bool>(m, level, u"bEnabled"))
                        continue;
                    const ScriptArray& modules = Field<ScriptArray>(m, level, u"Modules");
                    for (int32_t j = 0; j < modules.count; j++)
                        for (const char16_t* const other : { u"Engine.ParticleModuleMaterialByParameter", u"Engine.ParticleModuleMeshMaterial" })
                            if (Is(m, Needed(m.Use(At(modules, j))), other))
                                throw NotWritten("drops of rain with materials of their own");
                    if (ScriptObject* const paint = As(m, Field<ScriptObject*>(m, PartOf(m, level, u"RequiredModule"), u"Material"), u"Engine.MaterialInstanceConstant"))
                        SetMaterialNumber(m, *paint, m.NameFrom(u"Opacity"), seen);
                }
            }
        }

        // Function 908, 82C49A60: where the camera is that finds what is under a roof
        Vector PlaceOfDepth(ScriptMachine& m, ScriptObject& rain, ScriptObject& depth)
        {
            const auto world = ActorToWorld(m, rain).m;
            const Vector shift = Field<Vector>(m, depth, u"Translation");
            return { MulAdd(world[0][0], shift.x, MulAdd(world[1][0], shift.y, world[2][0] * shift.z)) + world[3][0],
                     MulAdd(world[2][1], shift.z, MulAdd(world[0][1], shift.x, world[1][1] * shift.y)) + world[3][1],
                     MulAdd(world[2][2], shift.z, MulAdd(world[0][2], shift.x, world[1][2] * shift.y)) + world[3][2] };
        }

        // 82C49668: it has become what it was to be, or is gone
        void EndChange(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            float &takes = Field<float>(m, rain, u"TransitionBlendDuration"), &began = Field<float>(m, rain, u"CurrentTransitionStartTime");
            if (!(takes > 0.0f))
                return;
            const float now = Now(m, state);
            if (bool& ends = Field<bool>(m, rain, u"bIsInDeferredDestroyState"); ends && Passing(now, began, float(double(takes + 1.0f) + 1e-8), 0.0f, 1.0f) == 1.0f)
            {
                if (bool& hidden = Field<bool>(m, rain, u"bHidden"); !hidden)
                {
                    hidden = Field<bool>(m, rain, u"bNetDirty") = true;
                    MarkActor(m, state, rain, Change::Everything);
                }
                DryLens(m, state, PartOf(m, rain, u"WetLensComponent"));
                ends = false;
                RemoveActor(m, state, rain);
            }
            if (now > takes + began + 1.0f)
            {
                const Members current = Inside(m, rain, u"CurrentState");
                CopyValues(current.Type(), current.Data(), Inside(m, rain, u"DesiredState").Data());
                began = takes = 0.0f;
            }
        }

        // Function 888, 82C47F50: the camera that finds what is under a roof stays above the view
        void FollowView(ScriptMachine& m, EngineState& state, ScriptObject& rain)
        {
            const std::optional<Eyes> eyes = EyesOf(m, state, rain);
            if (!eyes)
                return;
            ScriptObject& depth = PartOf(m, rain, u"DepthCaptureComponent");
            const auto world = ActorToWorld(m, rain).m;
            const float beside = 0.0f;
            const auto sideways = [&](int i) { return MulAdd(world[3][i] + world[2][i] + world[1][i], beside, world[0][i]); }; // function 912, 82C49B28
            const Vector way = ToOne({ sideways(0), sideways(1), sideways(2) }), at = PlaceOfDepth(m, rain, depth);
            Vector &last_way = Field<Vector>(m, rain, u"LastDepthCameraDirection"), &last = Field<Vector>(m, rain, u"LastDepthCameraPosition");
            float& when = Field<float>(m, rain, u"LastDepthCameraUpdateTime");
            last_way = ToOne(last_way);
            if (const float taken = Field<float>(m, depth, u"LastUpdateTime"); taken > when)
                when = taken, last_way = way, last = at;
            const Vector gone = { at.x - last.x, at.y - last.y, at.z - last.z };
            if (std::sqrt(MulAdd(gone.x, gone.x, MulAdd(gone.z, gone.z, gone.y * gone.y))) > 2000.0f ||
                MulAdd(last_way.x, way.x, MulAdd(last_way.y, way.y, last_way.z * way.z)) < 0.05f)
                Field<bool>(m, depth, u"bForceUpdate") = true; // function 352, 826B88E8
            Vector ahead = Ahead(eyes->turn);
            const Vector apart = { eyes->at.x - eyes->around.x, eyes->at.y - eyes->around.y, eyes->at.z - eyes->around.z };
            const float far_off = std::sqrt(MulAdd(apart.x, apart.x, MulAdd(apart.z, apart.z, apart.y * apart.y)));
            ahead.z = 0.0f, ahead = ToOne(ahead);
            PlaceActor(m, state, rain, { eyes->around.x - ahead.x * far_off, eyes->around.y - ahead.y * far_off, eyes->around.z - ahead.z * far_off });
            MoveActor(m, state, rain, {}, ToRotator(ahead)); // 826BF0B8
            FollowActor(m, state, rain);
        }
    }

    void TickRain(ScriptMachine& m, EngineState& state, ScriptObject& rain, float seconds)
    {
        TickAsActor(m, state, rain, seconds);
        ScriptArray& parts = Field<ScriptArray>(m, rain, u"Components");
        for (int32_t i = 0; i < parts.count; i++) // the last one takes the place of one that is gone, and is not looked at if it is gone too
            if (!At(parts, i))
            {
                std::swap(reinterpret_cast<ScriptObject**>(parts.data)[i], reinterpret_cast<ScriptObject**>(parts.data)[parts.count - 1]);
                RemoveFromArray(ElementOf(m, rain, u"Components"), parts, parts.count - 1, 1);
            }
        float& outside = Field<float>(m, rain, u"NearCameraEffectsOcclusionBlend");
        WetLensNow(m, state, rain, outside);
        ShowDrops(m, rain, outside);
        EndChange(m, state, rain);
        FollowView(m, state, rain);
        TickSplashes(m, state, rain);
        DrawInstances(m, state, PartOf(m, rain, u"SplashComponent"), rain);
        const Vector at = Field<Vector>(m, rain, u"Location");
        const bool roof = WorldLine(m, state, nullptr, { at.x, at.y, at.z - 50.0f }, { at.x, at.y, at.z + 600.0f }, { 10.0f, 10.0f, 10.0f }, 0x2097).actor != nullptr;
        const float less = LessMul(seconds, 2.0f, outside), more = MulAdd(seconds, 2.0f, outside);
        outside = roof ? (less >= 0.0f ? less : 0.0f) : (more - 1.0f >= 0.0f ? 1.0f : more);
    }

    namespace
    {
        ScriptObject* RainAround(ScriptMachine& m, ScriptObject& curtains) { return As(m, Field<ScriptObject*>(m, curtains, u"Outer"), u"SHGame.SHSceneRainActor"); } // 82C4D5B8
        Members Curtain(ScriptMachine& m, ScriptObject& curtains, int32_t i)
        {
            const ScriptArray& all = Field<ScriptArray>(m, curtains, u"RainSurfaces");
            if (i < 0 || i >= all.count)
                throw ScriptError("a curtain of rain that there is not");
            return InList(m, curtains, u"RainSurfaces", all, i);
        }

        // 82C449A8: where there is fog, the curtains for it can be seen better or worse from moment to moment
        void ThickenFog(ScriptMachine& m, ScriptObject& curtains, float seconds)
        {
            const ScriptArray &which = Field<ScriptArray>(m, curtains, u"FogSurfacesInfo"), &all = Field<ScriptArray>(m, curtains, u"FogVolumes");
            if (!which.count)
                return;
            const auto& world = Field<Matrix>(m, curtains, u"LocalToWorld").m;
            const float x = world[3][0], y = world[3][1], z = world[3][2];
            float most = 0.0f, fast = 1.0f;
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members fog = InList(m, curtains, u"FogVolumes", all, i);
                const auto& [middle, half] = fog.Get<Corner>(u"CenterAndExtents");
                if (!(std::fabs(middle.x - x) < half.x && std::fabs(middle.y - y) < half.y && std::fabs(middle.z - z) < half.z))
                    continue;
                most = fog.Get<float>(u"MaxIntensity"), fast = fog.Get<float>(u"BlendSpeed");
                if (fog.Get<bool>(u"bUseRadialIntensity"))
                {
                    const float dx = middle.x - x, dy = middle.y - y, away = std::sqrt(MulAdd(dy, dy, dx * dx)) / (half.x > half.y ? half.y : half.x);
                    most = (1.0f - (away - 1.0f >= 0.0f ? 1.0f : away)) * most;
                }
                break;
            }
            const int32_t* const those = reinterpret_cast<const int32_t*>(which.data);
            const float more = (most - Curtain(m, curtains, those[0]).Get<float>(u"Intensity")) * fast * seconds;
            for (int32_t i = 0; i < which.count; i++)
                Curtain(m, curtains, those[i]).Get<float>(u"Intensity") += more;
        }

        // Function 640: as large as the view is wide now, and on the way to what the rain is to be
        void StretchCurtains(ScriptMachine& m, EngineState& state, ScriptObject& curtains, float seconds)
        {
            const float angle = SeenAngle(m, state).value_or(90.0f);
            ScriptObject* const rain = RainAround(m, curtains);
            const auto each = [&](const auto& what) { // each curtain with its mesh
                const ScriptArray& all = Field<ScriptArray>(m, curtains, u"RainSurfaces");
                for (int32_t i = 0; i < all.count; i++)
                {
                    const Members curtain = InList(m, curtains, u"RainSurfaces", all, i);
                    for (int32_t k = 0; k < Field<ScriptArray>(m, *rain, u"Components").count; k++)
                        if (ScriptObject* const mesh = m.Use(At(Field<ScriptArray>(m, *rain, u"Components"), k)); mesh && Field<ScriptName>(m, *mesh, u"Name") == curtain.Get<ScriptName>(u"BuiltSurfaceName"))
                            what(curtain, *mesh);
                }
            };
            const auto is_mesh = [&](ScriptObject& one) { return Is(m, one, u"Engine.StaticMeshComponent"); };
            if (float& before = Field<float>(m, curtains, u"LastCameraFOV"); angle != before)
            {
                if (!rain)
                    return;
                each([&](const Members& curtain, ScriptObject& mesh) {
                    if (!is_mesh(mesh))
                        throw ScriptError("a curtain of rain without its mesh");
                    Field<Vector>(m, mesh, u"Scale3D") = SizeOfCurtain(m, curtains, curtain, angle);
                });
                before = angle;
            }
            const Members now = Inside(m, curtains, u"CurrentStateInfo"), wanted = Inside(m, curtains, u"DesiredStateInfo");
            const float gone = seconds / Field<float>(m, curtains, u"FullDesiredStateTime"), part = gone - 1.0f >= 0.0f ? 1.0f : gone;
            for (const char16_t* const name : { u"Intensity", u"Opacity", u"OcclusionIntensity", u"UShift", u"VShift", u"AnimationSpeed" })
                now.Get<float>(name) = float(std::fma(1.0 - double(part), double(now.Get<float>(name)), double(wanted.Get<float>(name) * part)));
            if (rain)
                each([&](const Members& curtain, ScriptObject& mesh) {
                    if (is_mesh(mesh))
                        Hide(m, state, mesh, curtain.Get<float>(u"Opacity") * now.Get<float>(u"Opacity") < 0.005f);
                });
        }

        // Function 644, 82C44BA0, with 82C447E0: what the materials of the curtains are told
        void PaintCurtains(ScriptMachine& m, ScriptObject& curtains)
        {
            const Members now = Inside(m, curtains, u"CurrentStateInfo");
            for (int32_t i = 0; i < Field<ScriptArray>(m, curtains, u"RainSurfaces").count; i++)
            {
                const Members one = Curtain(m, curtains, i);
                ScriptObject &rain = Needed(RainAround(m, curtains)), &paint = Needed(m.Use(one.Get<ScriptObject*>(u"MatInst")));
                const auto number = [&](const char16_t* name, float value) { SetMaterialNumber(m, paint, m.NameFrom(name), value); };
                number(u"codeIntensity", (one.Get<float>(u"Intensity") + one.Get<float>(u"DefinedFogIntensity")) * now.Get<float>(u"Intensity"));
                number(u"codeOpacity", one.Get<float>(u"Opacity") * now.Get<float>(u"Opacity"));

                // What the view has moved by since the last time shifts the drops
                const Vector ahead = Ahead(Field<Rotator>(m, rain, u"Rotation")), at = Field<Vector>(m, rain, u"Location");
                const float along = one.Get<float>(u"OrientedDepthFrustumPos") + 1.0f, wide = Field<float>(m, curtains, u"WORLDPLANEDISTCOEFF"), by = Field<float>(m, curtains, u"UVMovementShiftCoeff");
                Vector& last = one.Get<Vector>(u"LastPosition");
                const float before = along * 0.5f * wide, after = float(double(along) * 0.5 * double(wide));
                const Vector moved = { at.x + ahead.x * before - last.x, at.y + ahead.y * before - last.y, at.z + ahead.z * before - last.z };
                const auto back = ActorToWorld(m, rain).Inverse().m;
                const auto axis = [&](int k) { return MulAdd(back[3][k], 0.0f, MulAdd(back[0][k], moved.x, MulAdd(back[2][k], moved.z, back[1][k] * moved.y))); };
                one.Get<float>(u"UShift") += axis(1) / by;
                one.Get<float>(u"VShift") -= axis(2) / by;
                one.Get<float>(u"AnimationSpeed") += std::fabs(axis(0) / by);

                for (const auto& [to, from] : { std::pair(u"codeUShift", u"UShift"), std::pair(u"codeVShift", u"VShift"), std::pair(u"codeAnimSpeed", u"AnimationSpeed") })
                    number(to, one.Get<float>(from) * 0x1.89374cp-5f * now.Get<float>(from));
                number(u"codeOcclusionIntensity", one.Get<float>(u"OcclusionIntensity") * now.Get<float>(u"OcclusionIntensity") > 0.5f ? 0.0f : 1.0f);
                const int32_t yaw = Field<Rotator>(m, rain, u"Rotation").yaw;
                number(u"codeCameraRotator", (yaw < 0 ? float(int32_t(uint32_t(yaw) + 32768)) + 32768.0f : float(yaw)) * 0x1p-16f);
                last = { at.x + ahead.x * after, at.y + ahead.y * after, at.z + ahead.z * after };

                ScriptObject& depth = PartOf(m, rain, u"DepthCaptureComponent");
                float& known = Field<float>(m, curtains, u"DepthComponentLastUpdateTime");
                const float taken = Field<float>(m, depth, u"LastUpdateTime");
                if (!(taken > known))
                    continue;
                const Vector above = PlaceOfDepth(m, rain, depth);
                const auto place = [&](const char16_t* name, const Vector& v) { SetMaterialColour(m, paint, m.NameFrom(name), { v.x, v.y, v.z, 1.0f }); };
                place(u"codeCameraDirection", ahead), place(u"codeCameraLocation", above);
                if (i == Field<ScriptArray>(m, curtains, u"RainSurfaces").count - 1)
                    known = taken;
            }
        }
    }

    // SHGame.SHFxSceneRainSurfaceComponent, function 308 at 82C450E8, with 640 at 82C43FD0
    void TickCurtains(ScriptMachine& m, EngineState& state, ScriptObject& curtains, float seconds)
    {
        if (!Field<bool>(m, curtains, u"bIsInitialized"))
            return;
        ThickenFog(m, curtains, seconds);
        StretchCurtains(m, state, curtains, seconds);
        PaintCurtains(m, curtains);
    }
}
