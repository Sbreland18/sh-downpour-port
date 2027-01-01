#pragma once
// Sound components: how one starts, ends, and is made. What is heard of them is the audio device's work.

#include "fields.h"

namespace Native
{
    void StartSound(ScriptMachine& m, EngineState& state, ScriptObject& sound);  // 8250BF20
    void HaltSound(ScriptMachine& m, EngineState& state, ScriptObject& sound);   // 8250C080
    void RewindSound(ScriptMachine& m, EngineState& state, ScriptObject& sound); // 8250BB88: it is as if it had never been played

    void EndSounds(ScriptMachine& m, EngineState& state);                        // 8250B018: when a world ends. Those that are to outlive it go on.

    // Plays louder or softer until it has a volume; one that fades in starts. At once if that takes less than no time.
    void FadeSoundIn(ScriptMachine& m, EngineState& state, ScriptObject& sound, float seconds, float volume);  // 8250D048
    void FadeSoundOut(ScriptMachine& m, EngineState& state, ScriptObject& sound, float seconds, float volume); // 8250D0E8

    void SetSoundNumber(ScriptMachine& m, ScriptObject& sound, ScriptName name, float value); // 8250CE58

    void SetSoundWave(ScriptMachine& m, ScriptObject& sound, ScriptName name, ScriptObject* wave); // 8250CF20
    // 8250AE70: a new one at an actor, which plays a cue; none if there is no sound, or the actor is leaving.
    ScriptObject* MakeSound(ScriptMachine& m, EngineState& state, ScriptObject* cue, ScriptObject* actor, bool plays, bool stops_with_actor);

    // 825149E0: whether a cue is worth playing at a place: a long one is always, others if a player is near enough
    bool IsHeard(ScriptMachine& m, EngineState& state, ScriptObject& cue, const Vector& place);

    // 826C4180: one that comes from an actor, for each player who can hear it
    void PlayFor(ScriptMachine& m, EngineState& state, ScriptObject& source, ScriptObject* cue, const Vector& place, bool here_only, bool stops);

    // How loud the fades make a sound now. 8250D1C0, 8250D230
    float FadedIn(ScriptMachine& m, ScriptObject& sound);
    float FadedOut(ScriptMachine& m, ScriptObject& sound);

    std::vector<ScriptObject*> SoundNodesOf(ScriptMachine& m, ScriptObject& first); // function 312 of the nodes: itself and all that it is made of, each once

    void RegisterSounds(ScriptMachine& machine, EngineState& state); // sound_functions.cpp
}
