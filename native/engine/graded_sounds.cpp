// A sound for each strength of something.

#include "graded_sounds.h"

#include "components.h"
#include "lightning.h"
#include "sequences.h"
#include "sounds.h"

#include <algorithm>

namespace Native
{
    namespace
    {
        // 82C69AA8: one falls silent, at once without the time for it
        void EndGrade(ScriptMachine& m, EngineState& state, const Members& grade, float seconds)
        {
            const bool fades = double(seconds) > 1e-4;
            if (fades)
                grade.Get<float>(u"FinalBlendVolume") = 0.0f;
            else if (ScriptObject* const sound = m.Use(grade.Get<ScriptObject*>(u"Sound")))
                HaltSound(m, state, *sound);
            grade.Get<float>(u"RemainingBlendTime") = fades ? seconds : 0.0f;
            grade.Get<bool>(u"bFadeOutAnhdStop") = fades;
        }

        // 82C69A30: one on its way to another loudness
        void BlendGrade(ScriptMachine& m, EngineState& state, const Members& grade, float seconds)
        {
            ScriptObject* const sound = m.Use(grade.Get<ScriptObject*>(u"Sound"));
            float& left = grade.Get<float>(u"RemainingBlendTime");
            if (!sound || !(left > 0.0f))
                return;
            const float to = grade.Get<float>(u"FinalBlendVolume");
            float& volume = Field<float>(m, *sound, u"VolumeMultiplier");
            if (left < seconds)
            {
                left = 0.0f;
                volume = to;
                if (grade.Get<bool>(u"bFadeOutAnhdStop"))
                    EndGrade(m, state, grade, 0.0f);
                return;
            }
            volume = MulAdd((to - volume) / left, seconds, volume);
            left -= seconds;
        }

        // The grade for a strength, or -1
        int32_t GradeFor(ScriptMachine& m, ScriptObject& sounds, float strength)
        {
            const ScriptArray& all = Field<ScriptArray>(m, sounds, u"Grades");
            for (int32_t i = 0; i < all.count; i++)
                if (!(strength > InList(m, sounds, u"Grades", all, i).Get<float>(u"GradeValue")))
                    return i;
            return -1;
        }

        // 82C69808: the sound of a grade begins, at a part of its loudness
        void BeginGrade(ScriptMachine& m, EngineState& state, ScriptObject& sounds, int32_t which, float from, float seconds)
        {
            const Members grade = Inside(m, sounds, u"ActualGrade"), wanted = InList(m, sounds, u"Grades", Field<ScriptArray>(m, sounds, u"Grades"), which);
            ScriptObject*& sound = grade.Get<ScriptObject*>(u"Sound");
            if (ScriptObject* const cue = m.Use(wanted.Get<ScriptObject*>(u"SoundCue")); !sound && cue)
            {
                ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, sounds, u"Owner"));
                if (!owner)
                    throw NotWritten("sounds for each strength without an actor");
                sound = MakeSound(m, state, cue, owner, false, true);
                if (!sound)
                    return;
                AttachToActor(m, state, *owner, sound);
                for (const char16_t* flag : { u"bUseOwnerLocation", u"bAllowSpatialization", u"bAutoDestroy" })
                    Field<bool>(m, *sound, flag) = true;
                Field<bool>(m, *sound, u"bStopWhenOwnerDestroyed") = false;
            }
            const float volume = wanted.Get<float>(u"Volume");
            grade.Get<int32_t>(u"GradeIndex") = which;
            grade.Get<float>(u"FinalBlendVolume") = volume;
            grade.Get<float>(u"RemainingBlendTime") = seconds;
            grade.Get<bool>(u"bFadeOutAnhdStop") = false;
            if (!m.Use(sound))
                return;
            Field<float>(m, *sound, u"VolumeMultiplier") = volume * (double(seconds) < 1e-4 ? 1.0f : from);
            Field<float>(m, *sound, u"PitchMultiplier") = wanted.Get<float>(u"Pitch");
            if (!Field<bool>(m, *sound, u"bWasPlaying") || Field<bool>(m, *sound, u"bFinished"))
                StartSound(m, state, *sound);
        }
    }

    void TickGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float seconds)
    {
        BlendGrade(m, state, Inside(m, sounds, u"ActualGrade"), seconds);
        BlendGrade(m, state, Inside(m, sounds, u"LastGrade"), seconds);
    }

    void ChangeGrade(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float strength, float seconds)
    {
        strength = strength < 0.0f ? 0.0f : strength < 1.0f ? strength : 1.0f;
        Field<float>(m, sounds, u"CurrentGradeValue") = strength;
        const int32_t which = GradeFor(m, sounds, strength);
        const Members now = Inside(m, sounds, u"ActualGrade"), last = Inside(m, sounds, u"LastGrade");
        if (which < 0 || now.Get<int32_t>(u"GradeIndex") == which || !Field<bool>(m, sounds, u"bIsPlaying"))
            return;
        EndGrade(m, state, last, 0.0f);
        if (ScriptObject*& sound = last.Get<ScriptObject*>(u"Sound"); m.Use(sound))
        {
            DetachFromAny(m, state, *sound);
            sound = nullptr;
        }
        CopyValues(last.Type(), last.Data(), now.Data());
        EndGrade(m, state, last, seconds);
        now.Get<ScriptObject*>(u"Sound") = nullptr;
        BeginGrade(m, state, sounds, which, 0.0f, seconds);
    }

    void PlayGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds, float seconds)
    {
        if (Field<bool>(m, sounds, u"bIsPlaying"))
            return;
        const int32_t which = GradeFor(m, sounds, Field<float>(m, sounds, u"CurrentGradeValue"));
        if (which < 0)
            return;
        const bool rises = seconds > 0.0f;
        BeginGrade(m, state, sounds, which, rises ? 0.0f : 1.0f, rises ? seconds : 0.0f);
        Field<bool>(m, sounds, u"bIsPlaying") = true;
    }

    namespace
    {
        ScriptObject& SoundsOf(ScriptMachine& m, ScriptObject& actor)
        {
            ScriptObject* const sounds = m.Use(Field<ScriptObject*>(m, actor, u"GradeAudioComponent"));
            return sounds ? *sounds : throw ScriptError("a sound of the weather without its sounds");
        }
        bool Plays(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, SoundsOf(m, actor), u"bIsPlaying"); } // function 900, 82C69778
        void Play(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)                             // function 892, 82C69680
        {
            PlayGrades(m, state, SoundsOf(m, actor), Field<bool>(m, actor, u"bImmediateMode") ? 0.0f : seconds);
        }
        // Function 896, 82C69700. It does nothing while the sound plays, so that no script can end one; that is how the original is.
        void Halt(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            if (Plays(m, actor))
                return;
            ScriptObject& sounds = SoundsOf(m, actor);
            EndGrade(m, state, Inside(m, sounds, u"ActualGrade"), seconds);
            EndGrade(m, state, Inside(m, sounds, u"LastGrade"), seconds);
        }

        // 82C49C88, 82C454E0: it takes as long as the weather has been passing to what it is now, at least half a second
        void Join(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& weather, float strength)
        {
            if (Plays(m, actor))
                return;
            float seconds = 0.5f;
            if (Field<float>(m, weather, u"TransitionBlendDuration") > 0.0f)
                seconds = std::max(Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds") - Field<float>(m, weather, u"CurrentTransitionStartTime"), 0.5f);
            ChangeDynamicSound(m, state, actor, strength, seconds);
        }
    }

    void HaltGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds)
    {
        for (const char16_t* grade : { u"ActualGrade", u"LastGrade" })
            EndGrade(m, state, Inside(m, sounds, grade), 0.0f);
        Field<bool>(m, sounds, u"bIsPlaying") = false;
    }

    void LeaveWithGrades(ScriptMachine& m, EngineState& state, ScriptObject& sounds)
    {
        Field<bool>(m, sounds, u"bIsPlaying") = false;
        for (const char16_t* grade : { u"ActualGrade", u"LastGrade" })
            if (ScriptObject* const sound = m.Use(Inside(m, sounds, grade).Get<ScriptObject*>(u"Sound")))
            {
                Field<bool>(m, *sound, u"bAutoDestroy") = true;
                FadeSoundOut(m, state, *sound, 0.5f, 0.0f);
            }
    }

    void ChangeDynamicSound(ScriptMachine& m, EngineState& state, ScriptObject& actor, float strength, float seconds)
    {
        const float time = Field<bool>(m, actor, u"bImmediateMode") ? 0.0f : seconds;
        ChangeGrade(m, state, SoundsOf(m, actor), strength, time);
        PlayGrades(m, state, SoundsOf(m, actor), time);
    }

    void BeginDynamicSound(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (!Field<bool>(m, actor, u"bAutoPlay"))
            return;
        // Function 904: 82C69410 for rain and thunder, 82C69788 for the wind
        ScriptObject* const game = m.Use(Field<ScriptObject*>(m, *Steps::WorldInfo(state), u"Game"));
        ScriptObject* const effects = game ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
        if (!effects)
            return Play(m, state, actor, 0.0f);
        if (Steps::Is(m, actor, u"SHGame.SHDynamicWindSound"))
        {
            ScriptObject* const wind = m.Use(Field<ScriptObject*>(m, *effects, u"SceneWindEffect"));
            if (!wind)
                throw ScriptError("the effects of a picture have no wind");
            return Join(m, state, actor, *wind, Field<bool>(m, *wind, u"bEffectEnabled") ? Inside(m, *wind, u"DesiredState").Get<float>(u"WindStrength") : Field<float>(m, *effects, u"DefaultWindStrength"));
        }
        if (ScriptObject* const rain = m.Use(RainOf(m, *effects)))
            return Join(m, state, actor, *rain, Inside(m, *rain, u"DesiredState").Get<float>(u"RainStrength"));
        ChangeDynamicSound(m, state, actor, 0.0f, 0.5f);
    }

    void ToggleDynamicSound(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& action)
    {
        if (Steps::HasImpulse(m, action, 0) || (!Steps::HasImpulse(m, action, 1) && Steps::HasImpulse(m, action, 2) && !Plays(m, actor)))
            Play(m, state, actor, 0.0f);
        else if (Steps::HasImpulse(m, action, 1) || Steps::HasImpulse(m, action, 2))
            Halt(m, state, actor, 0.0f);
    }

    void RegisterDynamicSounds(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHDynamicSoundBase.OnToggle", [&state](NativeCall& call) {
            ScriptObject* const action = call.machine.Use(call.Get<ScriptObject*>(0));
            if (!action)
                throw ScriptError("a sound of the weather that nothing switches");
            ToggleDynamicSound(call.machine, state, *call.self, *action);
        });
    }
}
