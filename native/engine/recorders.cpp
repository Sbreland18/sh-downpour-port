#include "gadgets.h"

#include "ai_orders.h"
#include "animation_stages.h"
#include "bone_meshes.h"
#include "components.h"
#include "level_steps.h"
#include "player_turn.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "thinking.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr const char16_t *kOn = u"m_Enabled", *kNoise = u"m_SndCompNoise", *kSecret = u"m_SndCompSecret", *kMessage = u"m_SndCompMessage", *kLamp = u"Light Intensity";
        constexpr float kNever = 1000000.0f, kDim = 0.1f, kBright = 9.0f;

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a recorder or radio without something that it needs");
            return *one;
        }
        ScriptObject* PartOf(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        bool IsRadio(ScriptMachine& m, ScriptObject& item) { return Is(m, item, u"SHGame.SHInventory_GadgetWalkieTalkie"); }

        float SquareTo(const Vector& a, const Vector& b)
        {
            const Vector way{ a.x - b.x, a.y - b.y, a.z - b.z };
            return MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y));
        }
        float Share(float x) { return x < 0.0f ? 0.0f : x < 1.0f ? x : 1.0f; }

        // What the game knows of in the level: the last one first
        std::vector<ScriptObject*> Known(ScriptMachine& m, const EngineState& state, const char16_t* list)
        {
            std::vector<ScriptObject*> all;
            if (ScriptObject* const lists = m.Use(state.entities))
            {
                const ScriptArray& there = Field<ScriptArray>(m, *lists, list);
                for (int32_t i = there.count; i-- > 0;)
                    if (At(there, i))
                        all.push_back(m.Use(At(there, i)));
            }
            return all;
        }

        // Its small lamp: bright for a moment, and again after `interval`
        void Blink(ScriptMachine& m, ScriptObject& item, float interval, bool may, float seconds)
        {
            ScriptObject* const paint = PartOf(m, item, u"m_BlinkMaterial");
            if (!paint)
                return;
            const auto set = [&](float value) { SetMaterialNumber(m, *paint, m.NameFrom(kLamp), value); };
            float &left = Field<float>(m, item, u"m_TimeToBlackout"), &dark = Field<float>(m, item, u"m_TimeFromLastBlink");
            if (!(interval > dark) && may)
                left = 0.1f, dark = 0.0f, set(kBright);
            else if (!(left > 0.0f))
                dark += seconds;
            else if (left -= seconds; !(left > 0.0f))
                set(kDim);
        }

        bool Plays(ScriptMachine& m, ScriptObject& sound) { return Field<bool>(m, sound, u"bWasPlaying") && !Field<bool>(m, sound, u"bFinished"); }
        void SetVolume(ScriptMachine& m, ScriptObject& sound, float volume, float seconds = 0.0f)
        {
            const float now = Field<float>(m, sound, u"PlaybackTime");
            Field<float>(m, sound, u"AdjustVolumeStartTime") = now, Field<float>(m, sound, u"AdjustVolumeStopTime") = now + seconds;
            Field<float>(m, sound, u"AdjustVolumeTargetVolume") = volume;
        }
        void SetPitch(ScriptMachine& m, ScriptObject& sound, float pitch, float volume)
        {
            const float now = Field<float>(m, sound, u"PlaybackTime");
            Field<float>(m, sound, u"m_SrcPitchValue") = Field<float>(m, sound, u"PitchMultiplier"), Field<float>(m, sound, u"m_SrcPitchTime") = now;
            Field<float>(m, sound, u"m_DstPitchValue") = Share(pitch), Field<float>(m, sound, u"m_DstPitchTime") = now;
            SetVolume(m, sound, volume);
        }
        void SetCue(ScriptMachine& m, EngineState& state, ScriptObject& sound, ScriptObject* cue)
        {
            HaltSound(m, state, sound);
            Field<ScriptObject*>(m, sound, u"SoundCue") = cue;
        }
        // 82B058E0
        ScriptObject& SoundOn(ScriptMachine& m, EngineState& state, ScriptObject& item, ScriptObject& person)
        {
            ScriptObject& sound = *m.MakeObject(m.Program().Find(u"SHGame.SHAudioComponent"), &item, {}, nullptr);
            Field<bool>(m, sound, u"bAutoPlay") = Field<bool>(m, sound, u"bAutoDestroy") = false;
            AttachToActor(m, state, person, &sound);
            return sound;
        }

        // ---- What the recorder hears: things that hide a sound (SHGame.HiddenSoundInterface, which only SHGame.HiddenSoundObject has among those that are known) ----

        struct Heard
        {
            float pitch = 1.0f, noise_pitch = 1.0f, secret_pitch = 1.0f, secret_volume = 0.0f;
        };
        // 82B2CD00: between two of its samples, which begin with the ones farthest away
        Heard SampleAt(ScriptMachine& m, ScriptObject& source, float near_by)
        {
            const ScriptArray& all = Field<ScriptArray>(m, source, u"m_HSSDef");
            int32_t i = all.count - 1;
            const auto at = [&](int32_t k) { return InList(m, source, u"m_HSSDef", all, k).Get<float>(u"m_DistCoef"); };
            while (i > 0 && at(i) > near_by)
                i--;
            if (i < 0 || i + 1 >= all.count)
                throw ScriptError("a hidden sound without samples on both sides"); // the original reads on behind its list
            const Members a = InList(m, source, u"m_HSSDef", all, i), b = InList(m, source, u"m_HSSDef", all, i + 1);
            const float part = (near_by - at(i)) / (at(i + 1) - at(i));
            const auto mixed = [&](const char16_t* name) { return MulAdd(b.Get<float>(name) - a.Get<float>(name), part, a.Get<float>(name)); };
            return { mixed(u"m_DefaultPitch"), mixed(u"m_NoisePitch"), mixed(u"m_SecretPitch"), mixed(u"m_SecretVolume") };
        }
        void ChangeSource(ScriptMachine& m, ScriptObject& source, float pitch, float volume) // 82B2CDB0
        {
            if (ScriptObject* const sound = PartOf(m, source, u"m_SndComp"))
                SetPitch(m, *sound, pitch, volume);
        }
        // 82B2C790: 1 if it lies ahead, less to the sides
        float Towards(const Vector& eye, const Vector& ahead, const Vector& what)
        {
            Vector way{ what.x - eye.x, what.y - eye.y, what.z - eye.z };
            const float square = MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x));
            if (square < 1.0e-8f)
                way = {};
            else if (square != 1.0f)
            {
                const auto by = float(1.0 / std::sqrt(double(square)));
                way = { by * way.x, by * way.y, way.z * by };
            }
            const float along = MulAdd(ahead.x, way.x, MulAdd(ahead.z, way.z, ahead.y * way.y));
            constexpr float kRight = 1.5707963705062866f;
            const auto apart = float(std::acos(double(along >= -1.0f ? along < 1.0f ? along : 1.0f : -1.0f)));
            return MulAdd(LessMul(apart < 0.0f ? 0.0f : apart < kRight ? apart : kRight, 0.6366197466850281f, 1.0f), 0.9f, 0.1f);
        }
        Vector AheadOf(ScriptMachine& m, ScriptObject& mesh) // 82BB2BB8, function 760 of a person's mesh
        {
            if (ScriptObject* stage = FirstStage(m, mesh))
                while ((stage = StageBelow(m, *stage)))
                    if (BranchNamed(m, *stage, m.NameFrom(u"Aim")))
                        throw NotWritten("where somebody aims a recorder");
            const Matrix& place = Field<Matrix>(m, mesh, u"LocalToWorld");
            return { place.m[0][0], place.m[0][1], place.m[0][2] };
        }

        // 82B056D8, 82B057C0
        void Play(ScriptMachine& m, EngineState& state, ScriptObject& item, ScriptObject& sound, bool there, float pitch, float volume)
        {
            if (there)
            {
                if (!Plays(m, sound))
                    StartSound(m, state, sound);
                SetPitch(m, sound, pitch, volume);
            }
            else if (Field<ScriptObject*>(m, item, u"m_Source"))
                FadeSoundOut(m, state, sound, 0.1f, 0.0f);
        }

        // 82B05D90: it crackles for a while and is silent for a while, the longer or shorter the nearer something is
        void Crackle(ScriptMachine& m, EngineState& state, ScriptObject& radio, float seconds, float near_by)
        {
            ScriptObject& sound = Needed(PartOf(m, radio, u"m_SndCompNoise"));
            const auto value = [&](const char16_t* name) -> float& { return Field<float>(m, radio, name); };
            const bool plays = Plays(m, sound) && Field<float>(m, sound, u"FadeOutTargetVolume") != 0.0f;
            bool now = plays;
            float fades = 0.1f;
            float &pause = value(u"m_NoiseCutOffTime"), &noise = value(u"m_NoiseReplayTime");
            if (pause > 0.0f)
                pause -= seconds, now = !(pause > 0.0f);
            else if (noise -= seconds; !(noise > 0.0f))
            {
                now = false, fades = 0.0f;
                const auto some = [&](const char16_t* least, const char16_t* most, const char16_t* by) {
                    const float from = value(least), time = MulAdd(float(m.random.Next()) * (value(most) - from), 0x1.0002p-15f, from), factor = value(by);
                    return (factor < 0.0f ? (near_by - 1.0f) * factor : factor > 0.0f ? factor * near_by : 1.0f) * time;
                };
                pause = some(u"m_NoiseCutOffTimeMin", u"m_NoiseCutOffTimeMax", u"m_NoiseCutOffDistCoef");
                noise = some(u"m_NoiseReplayTimeMin", u"m_NoiseReplayTimeMax", u"m_NoiseReplayDistCoef");
            }
            const bool somebody = near_by > 0.0f;
            if (!somebody)
                pause = noise = 0.0f;
            if (somebody && now)
            {
                const float least = value(u"m_NoiseVolumeMin"), volume = MulAdd(value(u"m_NoiseVolumeMax") - least, near_by, least);
                if (!plays)
                    StartSound(m, state, sound);
                SetVolume(m, sound, volume);
            }
            else if (plays && somebody)
                SetVolume(m, sound, 0.0f, fades);
            else if (plays)
                FadeSoundOut(m, state, sound, fades, 0.0f);
        }
    }

    void ReadyBlinking(ScriptMachine& m, ScriptObject& item) // 82B04EF0, 82B05980
    {
        ScriptObject& mesh = Needed(PartOf(m, item, u"m_Mesh"));
        ScriptObject*& paint = Field<ScriptObject*>(m, item, u"m_BlinkMaterial");
        paint = nullptr;
        const ScriptName lamp = m.NameFrom(kLamp);
        for (int32_t i = MaterialCount(m, mesh); i-- > 0 && !paint;)
            if (ScriptObject* one = As(m, MaterialOf(m, mesh, i), u"Engine.MaterialInstanceConstant"); one && MaterialNumber(m, *one, lamp))
                paint = one, SetMaterialNumber(m, *one, lamp, kDim);
        if (IsRadio(m, item)) // the original also notes it in its log if there is none
            Field<float>(m, item, u"m_NoiseReplayTime") = 0.0f, Field<float>(m, item, u"m_NoiseCutOffTime") = 0.001f;
    }

    void TickRecorder(ScriptMachine& m, EngineState& state, ScriptObject& item, float seconds) // 82B05328
    {
        const Vector& at = Field<Vector>(m, Needed(PartOf(m, item, u"m_Owner")), u"Location");
        float best = 0.0f;
        ScriptObject* source = nullptr;
        for (ScriptObject* one : Known(m, state, u"m_HiddenSounds"))
        {
            if (!m.Program().Implements(one->type->id, m.Program().Find(u"SHGame.HiddenSoundInterface")))
                continue;
            if (!Is(m, *one, u"SHGame.HiddenSoundObject"))
                throw NotWritten("a person who hides a sound");
            const float reach = Field<float>(m, *one, u"m_40xRadius");
            if (const float near_by = 1.0f - SquareTo(Field<Vector>(m, *one, u"Location"), at) / (reach * reach); near_by > best)
                best = near_by, source = one;
        }
        Heard heard;
        float loudness = 1.0f, noise = 0.0f, interval = kNever;
        if (source)
        {
            noise = best * 3.0f - 1.0f >= 0.0f ? 1.0f : best * 3.0f;
            interval = best >= 0.98f ? 0.0f : LessMul(best, 1.0204081535339355f, 1.0f) * 1.5f;
        }
        if (source && Field<bool>(m, item, kOn))
        {
            ScriptObject& person = Needed(PartOf(m, item, u"m_Owner"));
            float& ahead = Field<float>(m, item, u"m_VolumeDirCoef");
            if (!Field<bool>(m, item, u"m_AimFlipping"))
                ahead = Towards(at, AheadOf(m, Needed(PartOf(m, person, u"Mesh"))), Field<Vector>(m, *source, u"Location"));
            heard = SampleAt(m, *source, best);
            heard.secret_volume *= ahead;
            const float rest = 1.0f - heard.secret_volume;
            noise = loudness = rest < 0.1f ? 0.1f : rest < 1.0f ? rest : 1.0f;
        }
        Blink(m, item, interval, source != nullptr, seconds);
        if (ScriptObject* const sound = PartOf(m, item, kNoise))
            Play(m, state, item, *sound, source, heard.noise_pitch, noise);
        ScriptObject*& before = Field<ScriptObject*>(m, item, u"m_Source");
        if (before && before != source)
            ChangeSource(m, *m.Use(before), 1.0f, 1.0f);
        if (source)
            ChangeSource(m, *source, heard.pitch, loudness);
        if (ScriptObject* const sound = PartOf(m, item, kSecret))
        {
            if (source)
                if (ScriptObject* const cue = Field<ScriptObject*>(m, *source, u"m_20xSndSecret"); Field<ScriptObject*>(m, *sound, u"SoundCue") != cue)
                    HaltSound(m, state, *sound), SetCue(m, state, *sound, cue);
            Play(m, state, item, *sound, source, heard.secret_pitch, heard.secret_volume);
        }
        before = source;
    }

    void TickRadio(ScriptMachine& m, EngineState& state, ScriptObject& item, float seconds) // 82B05AA8
    {
        ScriptObject* const person = As(m, PartOf(m, item, u"m_Owner"), u"SHGame.SHPawn");
        if (!Field<bool>(m, item, kOn) || !person || !m.Use(state.entities))
            return;
        const Vector& at = Field<Vector>(m, *person, u"Location");
        float nearest = 10000000000.0f;
        const auto measure = [&](ScriptObject& one) {
            if (const float square = SquareTo(at, Field<Vector>(m, one, u"Location")); !(square - nearest >= 0.0f))
                nearest = square;
        };
        constexpr uint32_t kUnseen = 11; // of m_PawnState
        for (ScriptObject* one : Known(m, state, u"m_Pawns"))
            if (Is(m, *one, u"SHGame.SHPawn") && Field<bool>(m, *one, u"m_Detectable") && Field<int32_t>(m, *one, u"Health") > 0 && !HasPawnState(m, *one, kUnseen) && IsEnemyOf(m, state, *person, *one)) // 82B0DD40
                measure(*one);
        for (ScriptObject* one : Known(m, state, u"m_WTTargets"))
            if (Is(m, *one, u"SHGame.WalkieTalkieTarget") && Field<bool>(m, *one, u"m_IsEnabled"))
                measure(*one);
        nearest = std::sqrt(nearest);

        const float near_by = 1.0f - Share(nearest / Field<float>(m, item, u"m_BlinkRadius"));
        Blink(m, item, near_by >= 0.8f ? 0.0f : LessMul(near_by, 1.25f, 1.0f) * 1.5f, near_by > 0.0f, seconds);
        if (Field<ScriptObject*>(m, item, kNoise))
            Crackle(m, state, item, seconds, 1.0f - Share(nearest / Field<float>(m, item, u"m_NoiseRadius")));
    }

    void SwitchRecorder(ScriptMachine& m, EngineState& state, ScriptObject& item, bool on) // 82B051F0, 82B05260
    {
        bool& now = Field<bool>(m, item, kOn);
        if (now == on)
            return;
        if (Field<int32_t>(m, item, u"m_AttachPointIndex") != -1) // it has a sound for the other way too, but does not use it
        {
            ScriptObject& person = Needed(PartOf(m, item, u"m_Owner"));
            PlayFor(m, state, person, PartOf(m, item, u"m_TurnOn"), Field<Vector>(m, person, u"Location"), false, false);
        }
        now = on;
    }

    void SwitchRadio(ScriptMachine& m, EngineState& state, ScriptObject& item, bool on) // 82B060F0, 82B06138
    {
        Field<bool>(m, item, kOn) = on;
        if (ScriptObject* const person = PartOf(m, item, u"m_Owner"))
            if (ScriptObject* const cue = PartOf(m, item, on ? u"m_SfxOn" : u"m_SfxOff"))
                PlayFor(m, state, *person, cue, Field<Vector>(m, *person, u"Location"), true, false);
        if (on)
            return;
        Field<float>(m, item, u"m_NoiseCutOffTime") = Field<float>(m, item, u"m_NoiseReplayTime") = 0.0f;
        for (const char16_t* name : { kNoise, kMessage })
            if (ScriptObject* const sound = PartOf(m, item, name))
                HaltSound(m, state, *sound);
        Field<float>(m, item, u"m_TimeToBlackout") = 0x1.0c6f7ap-20f, Field<float>(m, item, u"m_TimeFromLastBlink") = kNever;
        if (ScriptObject* const paint = PartOf(m, item, u"m_BlinkMaterial"))
            SetMaterialNumber(m, *paint, m.NameFrom(kLamp), kDim);
    }

    void SoundsOfPerson(ScriptMachine& m, EngineState& state, ScriptObject& item, ScriptObject& person) // 82B05000, 82B05FC8
    {
        const bool radio = IsRadio(m, item);
        for (const char16_t* name : { kNoise, radio ? kMessage : kSecret })
            if (ScriptObject*& sound = Field<ScriptObject*>(m, item, name); !radio || !sound)
                sound = &SoundOn(m, state, item, person);
        SetCue(m, state, *m.Use(Field<ScriptObject*>(m, item, kNoise)), Field<ScriptObject*>(m, item, u"m_Noise"));
    }

    void SoundsGo(ScriptMachine& m, EngineState& state, ScriptObject& item)
    {
        const bool radio = IsRadio(m, item);
        for (const char16_t* name : { kNoise, radio ? kMessage : kSecret })
            if (ScriptObject* const sound = PartOf(m, item, name))
            {
                HaltSound(m, state, *sound);
                DetachFrom(m, state, Needed(PartOf(m, item, u"m_Owner")), *sound);
                if (radio)
                    Field<ScriptObject*>(m, item, name) = nullptr;
            }
        if (!radio)
            SwitchRecorder(m, state, item, false);
    }
}
