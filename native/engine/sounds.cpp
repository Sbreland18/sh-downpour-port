#include "sounds.h"
#include "components.h"

#include <algorithm>

namespace Native
{
    namespace
    {
        void NoFades(ScriptMachine& m, ScriptObject& sound)
        {
            for (const char16_t* start : { u"FadeInStartTime", u"FadeOutStartTime" })
                Field<float>(m, sound, start) = 0.0f;
            for (const char16_t* stop : { u"FadeInStopTime", u"FadeOutStopTime" })
                Field<float>(m, sound, stop) = -1.0f;
            for (const char16_t* volume : { u"FadeInTargetVolume", u"FadeOutTargetVolume" })
                Field<float>(m, sound, volume) = 1.0f;
        }

        // The cue counts how often it plays. A sound has a place in it only while it does.
        void CountDown(ScriptMachine& m, ScriptObject& sound)
        {
            ScriptObject* cue = Field<ScriptObject*>(m, sound, u"SoundCue");
            if (!Field<ScriptObject*>(m, sound, u"CueFirstNode") || !cue)
                return;
            int32_t& playing = Field<int32_t>(m, *cue, u"CurrentPlayCount");
            playing = std::max(playing - 1, 0);
        }
    }

    // 8250C0F8: whoever wants to know that a sound has ended. 82344120, 82340550
    static void TellOfEnd(ScriptMachine& m, ScriptObject& sound)
    {
        const ScriptDelegate wanted = Field<ScriptDelegate>(m, sound, u"__OnAudioFinished__Delegate");
        ScriptObject* const who = wanted.object ? m.Use(wanted.object) : &sound;
        if (wanted.function == ScriptName{} || who->pending_kill)
            return;
        const ScriptFunction* f = m.FindFunction(*who, wanted.function);
        if (!f)
            throw ScriptError("nobody hears that a sound has ended");
        const auto fill = [&](std::byte* values) {
            if (!f->parameters.empty())
                *reinterpret_cast<ScriptObject**>(values + f->parameters[0]->offset) = &sound;
        };
        if (!f->IsNative())
            return m.Event(*who, *f, fill);
        std::vector<std::byte> values(f->type->size);
        fill(values.data());
        m.Call(*who, *f, values.data(), nullptr);
    }

    void StartSound(ScriptMachine& m, EngineState& state, ScriptObject& sound)
    {
        ScriptObject* cue = Field<ScriptObject*>(m, sound, u"SoundCue");
        if (cue)
        {
            const int32_t most = Field<int32_t>(m, *cue, u"MaxConcurrentPlayCount");
            if (most != 0 && Field<int32_t>(m, *cue, u"CurrentPlayCount") > most)
                return;
            Field<ScriptObject*>(m, sound, u"CueFirstNode") = Field<ScriptObject*>(m, *cue, u"FirstNode");
        }
        if (bool& played = Field<bool>(m, sound, u"bWasPlaying"); played)
        {
            if (Field<ScriptArray>(m, sound, u"WaveInstances").count > 0)
                throw NotWritten("a sound that is heard and starts again");
            NoFades(m, sound);
        }
        else
        {
            if (cue)
                Field<int32_t>(m, *cue, u"CurrentPlayCount")++;
            played = true;
        }
        Field<bool>(m, sound, u"bFinished") = false;
        Field<float>(m, sound, u"PlaybackTime") = 0.0f;
        Field<ScriptObject*>(m, sound, u"LastOwner") = Field<ScriptObject*>(m, sound, u"Owner");
        if (state.audible && std::ranges::find(state.sounds, &sound) == state.sounds.end()) // 82581108
            state.sounds.push_back(&sound);
    }

    void RewindSound(ScriptMachine& m, EngineState& state, ScriptObject& sound)
    {
        if (bool& played = Field<bool>(m, sound, u"bWasPlaying"); played)
        {
            if (Field<ScriptArray>(m, sound, u"WaveInstances").count > 0 || Field<ScriptArray>(m, sound, u"SoundNodeData").count > 0)
                throw NotWritten("halting a sound that is heard");
            CountDown(m, sound);
            if (state.audible) // 824ACC50
                std::erase(state.sounds, &sound);
            Field<ScriptObject*>(m, sound, u"CurrentNotifyBufferFinishedHook") = nullptr;
            ResizeArray(ElementOf(m, sound, u"InstanceParameters"), Field<ScriptArray>(m, sound, u"InstanceParameters"), 0);
            Field<bool>(m, sound, u"bWasOccluded") = Field<bool>(m, sound, u"bIsUISound") = played = false;
        }
        for (const char16_t* zero : { u"PlaybackTime", u"LastOcclusionCheckTime", u"OcclusionCheckInterval", u"AdjustVolumeStartTime" })
            Field<float>(m, sound, zero) = 0.0f;
        NoFades(m, sound);
        Field<float>(m, sound, u"AdjustVolumeStopTime") = -1.0f;
        for (const char16_t* full : { u"AdjustVolumeTargetVolume", u"CurrAdjustVolumeTargetVolume", u"SourceInteriorVolume", u"SourceInteriorLPF", u"CurrentInteriorVolume", u"CurrentInteriorLPF" })
            Field<float>(m, sound, full) = 1.0f;
        const Members updated = Inside(m, sound, u"LastUpdateTime");
        updated.Get<int32_t>(u"A") = updated.Get<int32_t>(u"B") = 0;
    }

    void HaltSound(ScriptMachine& m, EngineState& state, ScriptObject& sound)
    {
        CountDown(m, sound);
        const bool played = Field<bool>(m, sound, u"bWasPlaying");
        Field<bool>(m, sound, u"bFinished") = true;
        Field<ScriptObject*>(m, sound, u"CueFirstNode") = nullptr;
        RewindSound(m, state, sound);
        if (played)
            TellOfEnd(m, sound);
        if (!Field<bool>(m, sound, u"bAutoDestroy"))
            return;
        if (ScriptObject*& at = Field<ScriptObject*>(m, sound, u"LastOwner")) // 826C8AD8
        {
            DetachFrom(m, state, *at, sound);
            at = nullptr;
        }
        MarkGone(m, sound);
    }

    ScriptObject* MakeSound(ScriptMachine& m, EngineState& state, ScriptObject* cue, ScriptObject* actor, bool plays, bool stops_with_actor)
    {
        if (!cue || !state.engine || !Field<bool>(m, *state.engine, u"bUseSound") || (actor && IsLeaving(m, *actor)))
            return nullptr;
        ScriptObject* sound = m.MakeObject(m.Program().Find(u"Engine.AudioComponent"), actor ? actor : state.transient, {}, nullptr);
        if (!sound)
            throw ScriptError("a sound that cannot be made");
        Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
        Field<bool>(m, *sound, u"bUseOwnerLocation") = actor;
        Field<bool>(m, *sound, u"bAutoPlay") = Field<bool>(m, *sound, u"bIsUISound") = false;
        Field<bool>(m, *sound, u"bAutoDestroy") = plays;
        Field<bool>(m, *sound, u"bStopWhenOwnerDestroyed") = stops_with_actor;
        if (actor)
            AttachToActor(m, state, *actor, sound);
        else
            AttachComponent(m, state, *sound, nullptr, ToMatrix(Quaternion{ 0, 0, 0, 1 }, {}));
        if (plays)
            StartSound(m, state, *sound);
        return sound;
    }
}
