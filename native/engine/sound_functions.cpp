#include "sounds.h"
#include "components.h"
#include "scalar_math.h"
#include "sequences.h"

namespace Native
{
    using namespace Steps;

    namespace
    {
        // How far a fade is, from 0 to 1 and never outside, and all the way if it takes no time
        float Part(float at, float from, float to, float times)
        {
            const float part = (at - from) / (to - from) * times;
            return part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f;
        }
        // How loud the fades make a sound now. 8250D1C0, 8250D230
        float FadedIn(ScriptMachine& m, ScriptObject& sound)
        {
            const float now = Field<float>(m, sound, u"PlaybackTime"), end = Field<float>(m, sound, u"FadeInStopTime"), target = Field<float>(m, sound, u"FadeInTargetVolume");
            return now > end ? target : Part(now, Field<float>(m, sound, u"FadeInStartTime"), end, target);
        }
        float FadedOut(ScriptMachine& m, ScriptObject& sound)
        {
            const float now = Field<float>(m, sound, u"PlaybackTime"), end = Field<float>(m, sound, u"FadeOutStopTime"), target = Field<float>(m, sound, u"FadeOutTargetVolume");
            const float start = Field<float>(m, sound, u"FadeOutStartTime");
            return now > end ? target : target < 1.0f ? 1.0f - Part(now, start, end, 1.0f - target) : target > 1.0f ? 1.0f + Part(now, start, end, target - 1.0f) : 1.0f;
        }

        constexpr float kEverywhere = 524288.0f;

        struct Fade
        {
            const char16_t *start, *stop, *volume;
        };
        constexpr Fade kIn{ u"FadeInStartTime", u"FadeInStopTime", u"FadeInTargetVolume" }, kOut{ u"FadeOutStartTime", u"FadeOutStopTime", u"FadeOutTargetVolume" };
        void SetFade(ScriptMachine& m, ScriptObject& sound, const Fade& fade, float start, float stop, float volume)
        {
            Field<float>(m, sound, fade.start) = start, Field<float>(m, sound, fade.stop) = stop, Field<float>(m, sound, fade.volume) = volume;
        }

        // 8250CE58, 8250CF20: a named setting of a sound; a new one if it is not there yet
        void SetParameter(ScriptMachine& m, ScriptObject& sound, ScriptName name, const std::function<void(const Members&)>& set)
        {
            if (name == ScriptName{})
                return;
            ScriptArray& all = Field<ScriptArray>(m, sound, u"InstanceParameters");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, sound, u"InstanceParameters", all, i); one.Get<ScriptName>(u"ParamName") == name)
                    return set(one);
            InsertInArray(ElementOf(m, sound, u"InstanceParameters"), all, all.count, 1);
            const Members one = InList(m, sound, u"InstanceParameters", all, all.count - 1);
            one.Get<ScriptName>(u"ParamName") = name;
            set(one);
        }

        // 82514760: how far a cue is heard, which it notes: as far as the nodes that it is made of say, one after another
        float ReachOf(ScriptMachine& m, ScriptObject& cue)
        {
            constexpr double kUnknown = 0x1.5798ee2308c3ap-27;
            float& reach = Field<float>(m, cue, u"MaxAudibleDistance");
            ScriptObject* first = Field<ScriptObject*>(m, cue, u"FirstNode");
            if (!(reach < kUnknown) || !first)
                return reach;
            std::vector<ScriptObject*> nodes;
            const std::function<void(ScriptObject&)> gather = [&](ScriptObject& node) { // function 312: 8250F170, 82512C08
                if (std::ranges::find(nodes, &node) == nodes.end())
                    nodes.push_back(&node);
                const bool ambient = Is(m, node, u"Engine.SoundNodeAmbient");
                const ScriptArray& below = Field<ScriptArray>(m, node, ambient ? u"SoundSlots" : +u"ChildNodes");
                int32_t most = Is(m, node, u"Engine.SoundNodeWave") ? 0 : 1; // function 316
                for (const char16_t* many : { u"Engine.SoundNodeAmbient", u"Engine.SoundNodeConcatenator", u"Engine.SoundNodeDistanceCrossFade", u"Engine.SoundNodeMature", u"Engine.SoundNodeMixer", u"Engine.SoundNodeRandom" })
                    if (Is(m, node, many))
                        most = below.count;
                for (int32_t i = 0; i < std::min(below.count, most); i++)
                    if (ScriptObject* one = ambient ? InList(m, node, u"SoundSlots", below, i).Get<ScriptObject*>(u"Wave") : At(below, i))
                        gather(*m.Use(one));
            };
            gather(*m.Use(first));
            for (ScriptObject* node : nodes) // function 292
                if (Is(m, *node, u"Engine.SoundNodeAttenuation") || Is(m, *node, u"Engine.SoundNodeAmbient")) // 82504780
                {
                    const float radius = Field<float>(m, *node, u"RadiusMax");
                    reach = reach - radius >= 0.0f ? reach : radius;
                }
                else if (Is(m, *node, u"Engine.SoundNodeLooping")) // 82504E98
                    reach = kEverywhere;
                else if (Is(m, *node, u"Engine.SoundNodeDistanceCrossFade")) // 8250FB68, which forgets what the others said
                {
                    reach = 0.0f;
                    const ScriptArray& all = Field<ScriptArray>(m, *node, u"CrossFadeInput");
                    for (int32_t i = 0; i < all.count; i++)
                        for (const char16_t* end : { u"FadeInDistanceEnd", u"FadeOutDistanceEnd" })
                            if (const float at = InList(m, *node, u"CrossFadeInput", all, i).Get<float>(end); at > reach)
                                reach = at;
                }
            if (reach == 0.0f)
                reach = kEverywhere;
            return reach;
        }

        // 82514838: whether a player at `ear` hears a cue at a place, and whether something is in between
        bool Hears(ScriptMachine& m, EngineState& state, ScriptObject& cue, const Vector& ear, const Vector& place, bool checks_walls)
        {
            const float far = ReachOf(m, cue);
            if (ScriptObject* info = WorldInfo(state); info && Field<ScriptArray>(m, *info, u"PortalVolumes").count > 0)
                throw NotWritten("sound through portals");
            const float x = place.x - ear.x, y = place.y - ear.y, z = place.z - ear.z;
            if (far * far < MulAdd(z, z, MulAdd(y, y, x * x)))
                return false;
            if (checks_walls && far != kEverywhere)
                throw NotWritten("sound behind walls");
            return true;
        }

        // 826C43D8 (function 1188): whether this player hears it
        bool Hear(ScriptMachine& m, EngineState& state, ScriptObject& player, ScriptObject& cue, ScriptObject& source, Vector place, bool stops)
        {
            if (&source != &player)
            {
                ScriptObject* view = Field<ScriptObject*>(m, player, u"ViewTarget");
                if (!Hears(m, state, cue, Field<Vector>(m, view ? *view : player, u"Location"), place, Field<bool>(m, player, u"bCheckSoundOcclusion")))
                    return false;
            }
            const Vector& at = Field<Vector>(m, source, u"Location");
            if (at.x == place.x && at.y == place.y && at.z == place.z)
                place = {};
            m.Tell(player, u"ClientHearSound", &cue, &source, place, stops, false);
            return true;
        }

        // 826C4560 (function 1140): a sound for a player to hear: one that has ended, or a new one, or the oldest
        ScriptObject* TakeSound(ScriptMachine& m, EngineState& state, ScriptObject& player, ScriptObject* cue, ScriptObject* source, bool stops, bool elsewhere, const Vector& place)
        {
            if (cue)
                if (const int32_t most = Field<int32_t>(m, *cue, u"MaxConcurrentPlayCount"); most != 0 && Field<int32_t>(m, *cue, u"CurrentPlayCount") > most)
                    return nullptr;
            ScriptObject* sound = nullptr;
            ScriptArray& resting = Field<ScriptArray>(m, player, u"HearSoundPoolComponents");
            const ObjectVariable& in_pool = ElementOf(m, player, u"HearSoundPoolComponents");
            while (!sound && resting.count > 0)
            {
                ScriptObject* last = At(resting, resting.count - 1);
                RemoveFromArray(in_pool, resting, resting.count - 1, 1);
                sound = last && !last->pending_kill ? last : nullptr;
            }
            if (!sound)
            {
                ScriptArray& busy = Field<ScriptArray>(m, player, u"HearSoundActiveComponents");
                for (int32_t i = 0; i < busy.count;)
                    if (At(busy, i) && !At(busy, i)->pending_kill)
                        i++;
                    else
                        RemoveFromArray(ElementOf(m, player, u"HearSoundActiveComponents"), busy, i, 1);
                if (const int32_t most = Field<int32_t>(m, player, u"MaxConcurrentHearSounds"); most > 0 && busy.count >= most)
                    throw NotWritten("more sounds than a player can hear");
                if (!(sound = MakeSound(m, state, cue, nullptr, false, false)))
                    return nullptr;
            }
            Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
            Field<bool>(m, *sound, u"bStopWhenOwnerDestroyed") = stops;
            ScriptObject* owner = &player;
            if (source && !IsLeaving(m, *source))
            {
                Field<bool>(m, *sound, u"bUseOwnerLocation") = !elsewhere;
                Field<Vector>(m, *sound, u"Location") = place;
                m.Event(*source, u"ModifyHearSoundComponent", sound);
                owner = source;
            }
            else
            {
                Field<bool>(m, *sound, u"bUseOwnerLocation") = false;
                if (elsewhere || source)
                    Field<Vector>(m, *sound, u"Location") = elsewhere ? place : Field<Vector>(m, *source, u"Location");
            }
            AttachToActor(m, state, *owner, sound);
            ScriptArray& busy = Field<ScriptArray>(m, player, u"HearSoundActiveComponents"); // 823BC520
            bool there = false;
            for (int32_t i = 0; i < busy.count; i++)
                there |= At(busy, i) == sound;
            if (!there)
                Append(m, player, u"HearSoundActiveComponents", sound);
            Field<ScriptDelegate>(m, *sound, u"__OnAudioFinished__Delegate") = { &player, m.NameFrom(u"HearSoundFinished") };
            return sound;
        }

        // 8250CB90: out of the world, and with all settings as they were in the beginning
        void ResetSound(ScriptMachine& m, EngineState& state, ScriptObject& sound)
        {
            constexpr uint64_t kNative = 0x1000, kPart = 0x80000, kNotInCopies = 0x200000;
            for (const ScriptObject* o = &sound; o && o->type; o = Field<ScriptObject*>(m, *m.Use(const_cast<ScriptObject*>(o)), u"Outer"))
                if (o->is_template)
                    return;
            HaltSound(m, state, sound);
            DetachFromAny(m, state, sound);
            const ScriptObject* like = Field<ScriptObject*>(m, sound, u"ObjectArchetype");
            if (!like || !Is(m, *const_cast<ScriptObject*>(like), u"Engine.AudioComponent"))
                throw NotWritten("a sound without a template");
            for (const ObjectType* t = sound.type; t && m.Program().IsA(t->id, m.Program().Find(u"Engine.ActorComponent")); t = t->parent)
                for (const ObjectVariable& v : t->variables)
                    if (!(v.flags & (kNative | kPart | kNotInCopies)))
                        CopyValue(v, sound.data + v.offset, m.Use(const_cast<ScriptObject*>(like))->data + v.offset);
        }
    }

    // 826C4180
    void PlayFor(ScriptMachine& m, EngineState& state, ScriptObject& source, ScriptObject* cue, const Vector& place, bool here_only, bool stops)
    {
        constexpr uint8_t kAlone = 0;
        if (!cue)
            return;
        if (!here_only && Field<uint8_t>(m, *m.Use(WorldInfo(state)), u"NetMode") != kAlone)
            throw NotWritten("a sound for players elsewhere");
        const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
        for (int32_t i = 0; i < players.count; i++)
            if (ScriptObject* player = At(players, i) ? Field<ScriptObject*>(m, *m.Use(At(players, i)), u"Actor") : nullptr; player && Hear(m, state, *player, *cue, source, place, stops))
                return;
    }

    bool IsHeard(ScriptMachine& m, EngineState& state, ScriptObject& cue, const Vector& place)
    {
        if (!state.engine)
            return true;
        const float lasts = Field<float>(m, cue, u"Duration"); // 82514B28
        if (lasts == 0.0f && Field<ScriptObject*>(m, cue, u"FirstNode"))
            throw NotWritten("how long a sound is that has not been measured");
        if (lasts > 1.0f)
            return true;
        const float reach = ReachOf(m, cue);
        if (!(reach < kEverywhere))
            return true;
        // The original asks its audio device where the ears are: where each player's camera is.
        const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
        for (int32_t i = 0; i < players.count; i++)
            if (ScriptObject* const player = At(players, i) ? Field<ScriptObject*>(m, *m.Use(At(players, i)), u"Actor") : nullptr)
            {
                ScriptObject* const camera = Field<ScriptObject*>(m, *player, u"PlayerCamera");
                const Vector ear = camera ? Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location") : Field<Vector>(m, *player, u"Location");
                const float x = ear.x - place.x, y = ear.y - place.y, z = ear.z - place.z;
                if (MulAdd(y, y, MulAdd(z, z, x * x)) < reach * reach)
                    return true;
            }
        return false;
    }

    // 8250D048
    void FadeSoundIn(ScriptMachine& m, EngineState& state, ScriptObject& sound, float seconds, float volume)
    {
        const float now = Field<float>(m, sound, u"PlaybackTime");
        if (!(now < Field<float>(m, sound, u"FadeOutStopTime")))
        {
            if (!(seconds < 0.0f))
                SetFade(m, sound, kIn, now, now + seconds, volume);
            return StartSound(m, state, sound);
        }
        if (!(seconds < 0.0f)) // it was fading out: on from there
        {
            const float start = LessMul(FadedOut(m, sound), seconds, now);
            SetFade(m, sound, kIn, start, start + seconds, volume);
        }
        SetFade(m, sound, kOut, 0.0f, -1.0f, 1.0f);
    }

    // 8250D0E8
    void FadeSoundOut(ScriptMachine& m, EngineState& state, ScriptObject& sound, float seconds, float volume)
    {
        const float now = Field<float>(m, sound, u"PlaybackTime");
        const bool fades_in = now < Field<float>(m, sound, u"FadeInStopTime");
        if (seconds < 0.0f)
            HaltSound(m, state, sound);
        else
        {
            const float start = fades_in ? LessMul(1.0f - FadedIn(m, sound), seconds, now) : now;
            SetFade(m, sound, kOut, start, start + seconds, volume);
        }
        if (fades_in)
            SetFade(m, sound, kIn, 0.0f, -1.0f, 1.0f);
    }

    void SetSoundNumber(ScriptMachine& m, ScriptObject& sound, ScriptName name, float value)
    {
        SetParameter(m, sound, name, [&](const Members& one) { one.Get<float>(u"FloatParam") = value; });
    }

    void SetSoundWave(ScriptMachine& m, ScriptObject& sound, ScriptName name, ScriptObject* wave)
    {
        SetParameter(m, sound, name, [&](const Members& one) { one.Get<ScriptObject*>(u"WaveParam") = wave; });
    }

    void RegisterSounds(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"OurGameFramework.EmitterSound.PlayTheSound", [&state](NativeCall& call) { // 82A609B8
            if (ScriptObject* const sound = call.machine.Use(Field<ScriptObject*>(call.machine, *call.self, u"Sound")))
                StartSound(call.machine, state, *sound), Field<bool>(call.machine, *call.self, u"bSoundPlaying") = true;
        });
        machine.Register(u"OurGameFramework.EmitterSound.StopTheSound", [&state](NativeCall& call) { // 82A60A00
            if (ScriptObject* const sound = call.machine.Use(Field<ScriptObject*>(call.machine, *call.self, u"Sound")))
                HaltSound(call.machine, state, *sound);
            Field<bool>(call.machine, *call.self, u"bSoundPlaying") = false;
        });
        machine.Register(u"OurGameFramework.EmitterSound.SoundShouldBePlaying", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bSoundPlaying")); }); // 82A53B78
        machine.Register(u"Engine.AudioComponent.Play", [&state](NativeCall& call) { StartSound(call.machine, state, *call.self); }); // 8250D3D0
        machine.Register(u"Engine.AudioComponent.Stop", [&state](NativeCall& call) { HaltSound(call.machine, state, *call.self); });  // 8250D3E0
        machine.Register(u"Engine.AudioComponent.IsPlaying", [](NativeCall& call) { // 8250D3F0
            call.Return(Field<bool>(call.machine, *call.self, u"bWasPlaying") && !Field<bool>(call.machine, *call.self, u"bFinished"));
        });
        machine.Register(u"Engine.AudioComponent.FadeIn", [&state](NativeCall& call) { FadeSoundIn(call.machine, state, *call.self, call.Get<float>(0), call.Get<float>(1)); });   // 8250D580
        machine.Register(u"Engine.AudioComponent.FadeOut", [&state](NativeCall& call) { FadeSoundOut(call.machine, state, *call.self, call.Get<float>(0), call.Get<float>(1)); }); // 8250D630
        machine.Register(u"Engine.AudioComponent.AdjustVolume", [](NativeCall& call) { // 8250D6E0
            const float seconds = call.Get<float>(0), now = Field<float>(call.machine, *call.self, u"PlaybackTime");
            if (!(seconds < 0.0f))
                SetFade(call.machine, *call.self, { u"AdjustVolumeStartTime", u"AdjustVolumeStopTime", u"AdjustVolumeTargetVolume" }, now, now + seconds, call.Get<float>(1));
        });
        machine.Register(u"Engine.AudioComponent.SetFloatParameter", [](NativeCall& call) { // 8250D428
            SetSoundNumber(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<float>(1));
        });
        machine.Register(u"Engine.AudioComponent.SetWaveParameter", [](NativeCall& call) { // 8250D4D8
            SetParameter(call.machine, *call.self, call.Get<ScriptName>(0), [&](const Members& one) { one.Get<ScriptObject*>(u"WaveParam") = call.Get<ScriptObject*>(1); });
        });
        machine.Register(u"Engine.AudioComponent.ResetToDefaults", [&state](NativeCall& call) { ResetSound(call.machine, state, *call.self); }); // 82594F58
        machine.Register(u"Engine.Actor.CreateAudioComponent", [&state](NativeCall& call) { // 825AE818
            const bool attaches = call.Get(5, true);
            if (call.Get(3, false))
                throw NotWritten("a sound at a place");
            call.Return(MakeSound(call.machine, state, call.Get<ScriptObject*>(0), attaches ? call.self : nullptr, call.Get(1, false), call.Get(2, false)));
        });
        machine.Register(u"Engine.Actor.PlaySound", [&state](NativeCall& call) { // 826C3F68
            PlayFor(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get(4, Field<Vector>(call.machine, *call.self, u"Location")), call.Get(1, false), call.Get(3, false));
        });
        machine.Register(u"Engine.PlayerController.GetPooledAudioComponent", [&state](NativeCall& call) { // 825997D8
            call.Return(TakeSound(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1), call.Get<bool>(2), call.Get(3, false), call.Get(4, Vector{})));
        });
        machine.Register(u"Engine.Engine.GetAudioDevice", [&state](NativeCall& call) { call.Return(state.audio); }); // 825AFF68
    }
}
