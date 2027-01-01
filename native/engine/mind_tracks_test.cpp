// Tracks of films that only some levels have (films.h): switches, effects, materials, faces, speech, and jumps to other places. With made-up films
// and no game data. films_test.cpp has whole films; the comparison with the original is native/parity/script_test.cpp.

#include "films.h"
#include "mind_world.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        ScriptObject *film, *data, *definition, *group, *actor = nullptr;

        Test()
        {
            state.scene = 1, state.playing = true, Real(*info, u"DeltaSeconds") = 0.1f;
            film = &Make(u"Engine.SeqAct_Interp"), data = &Make(u"Engine.InterpData"), definition = &Make(u"Engine.InterpGroup"), group = &Make(u"Engine.InterpGroupInst");
            In(*film, u"InterpData") = data, Real(*data, u"InterpLength") = 10, In(*definition, u"Outer") = data, In(*group, u"Outer") = film, Put(*data, u"InterpGroups", { definition });
            Yes(*film, u"bIsPlaying") = true;
        }
        ScriptObject& Track(const char16_t* kind, const char16_t* instance)
        {
            ScriptObject& track = Make(kind);
            In(track, u"Outer") = definition, In(track, u"TrackInstClass") = Class(instance), Put(*definition, u"InterpTracks", { &track });
            for (const char16_t* one : { u"bFireEventsWhenForwards", u"bFireEventsWhenBackwards", u"bFireEventsWhenJumpingForwards" })
                if (IsKind(track, u"Engine.InterpTrackToggle"))
                    Yes(track, one) = true;
            return track;
        }
        bool IsKind(ScriptObject& o, const char16_t* kind) { return program.IsA(o.type->id, program.Find(kind)); }
        ScriptObject& Begin(ScriptObject* about) { return actor = about, Steps::PlayGroup(machine, state, *group, *definition, about), *At(*group, u"TrackInst"); }
        void To(float time, bool jump = false) { Steps::UpdateFilmGroup(machine, state, *group, time, jump); }
        void End() { Steps::HaltGroup(machine, state, *group); }
        bool Called(const char* what) { return std::exchange(machine.FindFunction(*actor, Name(std::u16string(what, what + std::strlen(what)).c_str()))->ready, false); }
        void Point(ScriptObject& track, const char16_t* curve, float time, const Vector& value)
        {
            const Members all = Inside(machine, track, curve);
            ScriptArray& points = all.Get<ScriptArray>(u"Points");
            InsertInArray(all.ElementOf(u"Points"), points, points.count, 1);
            const Members one = all.InList(u"Points", points.count - 1);
            one.Get<float>(u"InVal") = time;
            if (std::u16string(curve) == u"FloatTrack")
                one.Get<float>(u"OutVal") = value.x;
            else
                one.Get<Vector>(u"OutVal") = value;
        }

        ScriptObject& Emitter()
        {
            ScriptObject &one = Make(u"Engine.Emitter"), &effect = Make(u"Engine.ParticleSystemComponent");
            In(one, u"ParticleSystemComponent") = &effect, In(effect, u"Template") = &Make(u"Engine.ParticleSystem"), In(effect, u"Owner") = &one;
            return one;
        }

        void Switches()
        {
            enum : uint8_t { kOff, kOn, kToggle, kTrigger };
            ScriptObject& track = Track(u"Engine.InterpTrackToggle", u"Engine.InterpTrackInstToggle");
            const auto key = [&](float time, uint8_t what) {
                const Members one = More(track, u"ToggleTrack");
                one.Get<float>(u"Time") = time, one.Get<uint8_t>(u"ToggleAction") = what;
            };
            key(1, kOn), key(2, kOff), key(3, kTrigger);
            ScriptObject &fire = Emitter(), &effect = *In(fire, u"ParticleSystemComponent");
            Begin(&fire);
            const auto burns = [&] { return Yes(effect, u"bIsActive") && !Yes(effect, u"bWasDeactivated"); };
            To(0.5f);
            const bool before = !burns();
            To(1.5f);
            const bool on = burns() && Yes(fire, u"bCurrentlyActive") && Yes(fire, u"bNetDirty") && Called("ForceNetRelevant");
            To(2.5f);
            const bool off = !burns() && !Yes(fire, u"bCurrentlyActive");
            To(3.5f);
            Expect(before && on && off && burns(), "a fire");
            Yes(*film, u"bReversePlayback") = true, To(1.5f);
            const bool back = burns() && Yes(fire, u"bCurrentlyActive");
            To(0.5f);
            Expect(back && !burns(), "backwards");
            Yes(*film, u"bReversePlayback") = false, Yes(track, u"bActivateSystemEachUpdate") = true, To(1);
            const bool triggers = burns();
            InList(machine, track, u"ToggleTrack", List(track, u"ToggleTrack"), 2).Get<uint8_t>(u"ToggleAction") = kOff, To(1.2f);
            const bool stops = !burns();
            InList(machine, track, u"ToggleTrack", List(track, u"ToggleTrack"), 2).Get<uint8_t>(u"ToggleAction") = kOn, To(1.4f);
            Expect(triggers && stops && burns(), "each time anew");
            In(fire, u"ParticleSystemComponent") = nullptr;
            Expect(Refused([&] { To(1.5f); }, "without an effect"), "an emitter of nothing");
            Yes(track, u"bActivateSystemEachUpdate") = false, End();

            // Flares and lights
            ScriptObject &sun = Make(u"Engine.LensFlareSource"), &flare = Make(u"Engine.LensFlareComponent"), &lamp = Make(u"Engine.PointLightMovable"), &fixed = Make(u"Engine.PointLight"), &light = Make(u"Engine.PointLightComponent");
            In(sun, u"LensFlareComp") = &flare, Begin(&sun), To(1.5f);
            const bool shines = Yes(flare, u"bIsActive");
            End(), In(lamp, u"LightComponent") = In(fixed, u"LightComponent") = &light, Yes(*film, u"bClientSideOnly") = true, Begin(&fixed), To(1.5f);
            const bool stays = !Yes(light, u"bEnabled");
            End(), Begin(&lamp), To(1.5f);
            Expect(shines && stays && Yes(light, u"bEnabled"), "what shines");
            In(lamp, u"LightComponent") = nullptr;
            Expect(Refused([&] { To(2.5f); }, "without its component"), "a lamp without light");
            End(), Begin(nullptr), To(1.5f), Yes(lamp, u"bDeleteMe") = true, End(), Begin(&lamp), To(1.5f);
            Expect(true, "nobody to switch");
        }

        void Effects()
        {
            ScriptObject &track = Track(u"Engine.InterpTrackParticleReplay", u"Engine.InterpTrackInstParticleReplay"), &fire = Emitter(), &effect = *In(fire, u"ParticleSystemComponent"), &clip = Make(u"Engine.ParticleSystemReplay");
            const Members key = More(track, u"TrackKeys");
            key.Get<float>(u"Time") = 1, key.Get<float>(u"Duration") = 2, key.Get<int32_t>(u"ClipIDNumber") = 7;
            Real(track, u"FixedTimeStep") = 0.5f, Of<int32_t>(clip, u"ClipIDNumber") = 7, Put(effect, u"ReplayClips", { &clip });
            for (int32_t i = 0; i < 3; i++)
                More(clip, u"Frames");
            const auto shows = [&](int32_t which, int32_t frame) { return Of<int32_t>(effect, u"ReplayClipIDNumber") == which && Of<int32_t>(effect, u"ReplayFrameIndex") == frame; };
            Begin(&fire), To(0.5f), To(1.5f);
            const bool first = shows(7, 1);
            To(1.6f);
            const bool next = shows(7, 2);
            Yes(*film, u"bReversePlayback") = true, To(1.7f);
            const bool back = shows(7, 1);
            Yes(*film, u"bReversePlayback") = false, To(3.5f);
            Expect(first && next && back && shows(-1, 0), "an effect that was recorded");
            To(2, true);
            const bool jumped = shows(7, 2);
            To(2.9f, true);
            const bool after = shows(-1, -1);
            To(0.5f, true);
            Expect(jumped && after && shows(-1, -1), "a jump into it");
            Yes(track, u"bIsCapturingReplay") = true;
            Expect(Refused([&] { To(1); }, "records"), "one that is being recorded");
            Yes(track, u"bIsCapturingReplay") = false, End(), Begin(&Make(u"Engine.Actor")), To(1), End(), Begin(nullptr), To(1), End();

            // A number of an effect, and of somebody's shape
            ScriptObject& strength = Track(u"Engine.InterpTrackFloatParticleParam", u"Engine.InterpTrackInstFloatParticleParam");
            Of<ScriptName>(strength, u"ParamName") = Name(u"Strength"), Point(strength, u"FloatTrack", 0, { 4, 0, 0 }), Begin(&fire), To(1);
            const Members given = InList(machine, effect, u"InstanceParameters", List(effect, u"InstanceParameters"), 0);
            Expect(given.Get<ScriptName>(u"Name") == Name(u"Strength") && given.Get<float>(u"Scalar") == 4, "how strong it is");
            End(), Track(u"Engine.InterpTrackMorphWeight", u"Engine.InterpTrackInstMorphWeight"), Begin(murphy), To(1);
            const bool shape = Called("SetMorphWeight") && !Called("SetSkelControlScale");
            End(), Track(u"Engine.InterpTrackSkelControlScale", u"Engine.InterpTrackInstSkelControlScale"), Begin(murphy), To(1);
            Expect(shape && Called("SetSkelControlScale") && !Called("SetMorphWeight"), "a shape and a bone");
        }

        void Materials()
        {
            ScriptObject &track = Track(u"Engine.InterpTrackFloatMaterialParam", u"Engine.InterpTrackInstFloatMaterialParam"), &decal = Make(u"Engine.DecalComponent"), &mesh = Make(u"Engine.SkeletalMeshComponent"), &paint = Make(u"Engine.Material"),
                         &own = Make(u"Engine.MaterialInstanceConstant");
            In(decal, u"DecalMaterial") = &paint, Put(mesh, u"Materials", { nullptr, &own });
            const auto uses = [&](ScriptObject& t) {
                const Members wanted = More(t, u"Materials");
                ResizeArray(wanted.ElementOf(u"AffectedMaterialRefs"), wanted.Get<ScriptArray>(u"AffectedMaterialRefs"), 4);
                int32_t i = 0;
                for (const auto& [shape, part] : { std::pair(&decal, 0), std::pair(&mesh, 1), std::pair(&decal, 1), std::pair(static_cast<ScriptObject*>(nullptr), 0) })
                {
                    const Members one = wanted.InList(u"AffectedMaterialRefs", i++);
                    one.Get<ScriptObject*>(u"Primitive") = shape, one.Get<int32_t>(u"MaterialIndex") = part;
                }
            };
            uses(track), Of<ScriptName>(track, u"ParamName") = Name(u"Wet"), Point(track, u"FloatTrack", 0, { 0.5f, 0, 0 });
            ScriptObject& instance = Begin(murphy);
            To(1);
            const auto number = [&](ScriptObject& m) { return Count(m, u"ScalarParameterValues") == 1 ? InList(machine, m, u"ScalarParameterValues", List(m, u"ScalarParameterValues"), 0).Get<float>(u"ParameterValue") : -1; };
            ScriptObject& copy = *In(decal, u"DecalMaterial");
            Expect(&copy != &paint && In(copy, u"Parent") == &paint && number(copy) == 0.5f && number(own) == 0.5f, "a material becomes wet");
            End();
            Expect(Count(instance, u"MICInfos") == 0, "nothing is remembered");
            ScriptObject& colours = Track(u"Engine.InterpTrackVectorMaterialParam", u"Engine.InterpTrackInstVectorMaterialParam");
            uses(colours), Of<ScriptName>(colours, u"ParamName") = Name(u"Red"), Point(colours, u"VectorTrack", 0, { 1, 0.25f, 0 }), Begin(murphy), To(1);
            Expect(Count(own, u"VectorParameterValues") == 1 && In(decal, u"DecalMaterial") == &copy, "and red");
            End();

            // A track that says only the material finds out who has it
            ScriptObject &level = Make(u"Engine.Object", u"Hall"), &box = Make(u"Engine.Actor"), &cover = Make(u"Engine.DecalComponent"), &other = Make(u"Engine.DecalComponent");
            state.levels[0].object = &level, track.path = u"Hall.Track";
            In(cover, u"DecalMaterial") = &paint, In(other, u"DecalMaterial") = &own, Put(box, u"AllComponents", { &cover, nullptr, &other });
            InList(machine, track, u"Materials", List(track, u"Materials"), 0).Get<ScriptObject*>(u"TargetMaterial") = &paint, Yes(track, u"bNeedsMaterialRefsUpdate") = true;
            Put(*definition, u"InterpTracks", { &track }), Begin(murphy), To(1);
            ScriptObject& its = *In(cover, u"DecalMaterial");
            Expect(&its != &paint && In(its, u"Parent") == &paint && number(its) == 0.5f && In(other, u"DecalMaterial") == &own && !Yes(track, u"bNeedsMaterialRefsUpdate"), "one that says only the material finds out who has it");
            End(), state.levels[0].object = nullptr;
        }

        void Faces()
        {
            ScriptObject& track = Track(u"Engine.InterpTrackFaceFX", u"Engine.InterpTrackInstFaceFX");
            for (const auto& [time, name] : { std::pair(1.0f, u"Smile"), std::pair(3.0f, u"Cry") })
            {
                const Members one = More(track, u"FaceFXSeqs");
                one.Get<float>(u"StartTime") = time, one.Get<std::u16string>(u"FaceFXGroupName") = u"All", one.Get<std::u16string>(u"FaceFXSeqName") = name;
            }
            Real(*film, u"Position") = 0;
            ScriptObject& instance = Begin(murphy);
            const bool asked = Called("GetActorFaceFXAsset") && Yes(instance, u"bFirstUpdate");
            To(0.5f);
            const bool nothing = !Called("PlayActorFaceFXAnim");
            To(1.5f);
            const bool smiles = Called("PlayActorFaceFXAnim");
            To(2);
            const bool still = !Called("PlayActorFaceFXAnim");
            To(3.5f, true), To(3.6f);
            const bool jumped = !Called("PlayActorFaceFXAnim");
            To(0.2f), To(3.6f);
            Expect(asked && nothing && smiles && still && jumped && Called("PlayActorFaceFXAnim"), "a face for each moment");
            End();
            Expect(Called("StopActorFaceFXAnim"), "it ends with the film");
            Begin(nullptr), To(1), End(), In(*group, u"Outer") = murphy;
            Expect(Refused([&] { Begin(murphy); }, "in no film"), "a face of no film");
        }

        void Speech()
        {
            ScriptObject &track = Track(u"SHGame.InterpTrackSpeech", u"SHGame.InterpTrackInstSpeech"), &file = Make(u"SHGame.LocalizedPackageInfo"), &table = Make(u"SHGame.LocalizationTable"), &wave = Make(u"Engine.SoundNodeWave"), &cue = Make(u"Engine.SoundCue");
            state.texts = { { u"LOC_bus", &file } }, In(file, u"mLocalizationTable") = &table, Real(wave, u"Duration") = 3, Real(cue, u"Duration") = 3, Yes(*engine, u"bUseSound") = true;
            const Members line = More(table, u"Chunks"), said = More(track, u"Speeches");
            line.Get<ScriptName>(u"Token") = Name(u"Hello"), line.Get<std::u16string>(u"Text") = u"Hello there", line.Get<ScriptObject*>(u"Sound") = &wave, line.Get<ScriptObject*>(u"SoundCue") = &cue;
            said.Get<float>(u"Time") = 1, said.Get<std::u16string>(u"SpeechID") = u"bus.Hello";
            Point(track, u"VectorTrack", 0, { 0.5f, 2, 0 }), Yes(track, u"bSyncMatineeToThisTrack") = Yes(*film, u"bSyncToAudioTrack") = true;
            ScriptObject& instance = Begin(murphy);
            To(0.5f);
            const bool quiet = !In(instance, u"PlayAudioComp");
            To(1.5f);
            ScriptObject* const sound = In(instance, u"PlayAudioComp");
            Expect(quiet && sound && Real(*sound, u"VolumeMultiplier") == 0.5f && Real(*sound, u"PitchMultiplier") == 2 && In(*film, u"SyncAudioComp") == sound, "somebody speaks");
            Yes(track, u"bSuppressSubtitles") = true, To(0.2f), To(1.5f);
            Expect(In(instance, u"PlayAudioComp") == sound && Real(*sound, u"SubtitlePriority") == 0, "again, without a text");
            End(), line.Get<ScriptObject*>(u"SoundCue") = nullptr, Real(*film, u"Position") = 0, Begin(murphy);
            Expect(Refused([&] { To(1.5f); }, "keeps the texts"), "a line without a sound of its own");
            ScriptObject& texts = *(state.text_manager = &Make(u"SHGame.LocalizationManager"));
            To(0.5f), To(1.5f);
            const bool silent = !In(*At(*group, u"TrackInst"), u"PlayAudioComp");
            In(texts, u"DefaultSpeechCue") = &cue, To(0.5f), To(1.5f);
            Expect(silent && In(*At(*group, u"TrackInst"), u"PlayAudioComp"), "then it is the usual one");
        }

        void Places()
        {
            ScriptObject &track = Track(u"SHGame.InterpTrackTeleport", u"SHGame.InterpTrackInstTeleport"), &thing = Make(u"Engine.Actor");
            Way(thing, u"Location") = { 5, 0, 0 };
            Point(track, u"TeleportPosTrack", 1, { 100, 0, 0 }), Point(track, u"TeleportEulerTrack", 1, { 0, 0, 90 }), Point(track, u"TeleportPosTrack", 2, { 0, 50, 0 }), Point(track, u"TeleportEulerTrack", 2, {});
            Point(track, u"PosTrack", 0, { 1, 0, 0 }), Point(track, u"EulerTrack", 0, {});
            ScriptObject& instance = Begin(&thing);
            Expect(Way(instance, u"ActorLocation") == Vector{ 5, 0, 0 }, "where it was");
            const auto place = [&](float time) { return Steps::MoveAlong(machine, state, thing, track, instance, time, 0.1f), Way(thing, u"Location"); };
            place(0.5f);
            const Vector first = place(1.5f), second = place(2.5f), back = place(0.5f);
            Expect(first == Vector{ 5, 0, 0 } && second == Vector{ 5, 50, 0 } && back == first, "from its second key on to other places and back");
            End();
            ScriptObject& eye = Track(u"SHGame.InterpTrackCameraPath", u"SHGame.InterpTrackInstCameraPath");
            Point(eye, u"PosTrack", 1, { 1, 2, 3 }), Point(eye, u"PosTrack", 3, { 3, 2, 3 }), Point(eye, u"EulerTrack", 1, {}), Point(eye, u"EulerTrack", 3, {});
            Begin(nullptr), End(), Begin(&thing);
            Expect(Steps::CameraPoints(machine, eye) == 2 && Steps::CameraPointTime(machine, eye, 1) == 3 && Steps::CameraPointTime(machine, eye, 2) == 0 && Steps::CameraPoint(machine, eye, 0) == Vector{ 1, 2, 3 }
                       && std::fabs(Steps::AlongCamera(machine, eye, 2).x - 2) < 0.1f,
                   "a camera's path");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Switches, &Test::Effects, &Test::Materials, &Test::Faces, &Test::Speech, &Test::Places })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
