#include "socket_effects.h"

#include "bone_meshes.h"
#include "components.h"
#include "particles.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"

namespace Native
{
    using namespace Steps;

    namespace
    {
        using Effect = EngineState::SocketEffect;

        ScriptObject& The(ScriptMachine& m, ScriptObject* o) { return o ? *m.Use(o) : throw ScriptError("something at a point of a mesh without what it needs"); }

        void Play(ScriptMachine& m, EngineState& state, ScriptObject& sound, const Members& data) { FadeSoundIn(m, state, sound, data.Get<float>(u"FadeInTime"), 1.0f); }

        // Function 0, 82BAB230
        void Start(ScriptMachine& m, EngineState& state, Effect& e)
        {
            ScriptObject& what = The(m, e.what);
            const auto in_mesh_space = [&] {
                for (const char16_t* flag : { u"AbsoluteRotation", u"AbsoluteTranslation" })
                    Field<bool>(m, *e.sparks, flag) = false;
            };
            if (e.sparks)
            {
                in_mesh_space();
                ActivateEffect(m, state, *e.sparks, true);
            }
            else if (ScriptObject* const system = Field<ScriptObject*>(m, what, u"PSystem"))
            {
                e.sparks = m.MakeObject(m.Program().Find(u"Engine.ParticleSystemComponent"), Field<ScriptObject*>(m, The(m, e.mesh), u"Outer"), {}, nullptr);
                SetEffectTemplate(m, state, The(m, e.sparks), system);
                HangOnSocket(m, state, The(m, e.mesh), *e.sparks, e.socket);
                in_mesh_space();
                Field<int32_t>(m, *e.sparks, u"TranslucencySortPriority") = Field<int32_t>(m, what, u"ParticleSortPriority");
            }
            const Members data = Inside(m, what, u"SData");
            if (e.sound)
            {
                Field<bool>(m, *m.Use(e.sound), u"bUseOwnerLocation") = true;
                if (!Field<bool>(m, *e.sound, u"bWasPlaying") || Field<bool>(m, *e.sound, u"bFinished"))
                {
                    HaltSound(m, state, *e.sound);
                    Play(m, state, *e.sound, data);
                }
                e.keeps_sounding = data.Get<bool>(u"LoopingSound");
            }
            else if (ScriptObject* const cue = data.Get<ScriptObject*>(u"SoundCue"))
            {
                e.sound = m.MakeObject(m.Program().Find(u"Engine.AudioComponent"), state.transient, {}, nullptr);
                ScriptObject& sound = The(m, e.sound);
                Field<ScriptObject*>(m, sound, u"SoundCue") = cue;
                for (const char16_t* name : { u"VolumeMultiplier", u"PitchMultiplier", u"HighFrequencyGainMultiplier" })
                    Field<float>(m, sound, name) = data.Get<float>(name);
                CopyValue(VariableOf(m, *sound.type, u"InstanceParameters"), sound.data + VariableOf(m, *sound.type, u"InstanceParameters").offset, reinterpret_cast<const std::byte*>(&data.Get<ScriptArray>(u"InstanceParameters")));
                for (const char16_t* flag : { u"bAllowSpatialization", u"bUseOwnerLocation", u"bStopWhenOwnerDestroyed" })
                    Field<bool>(m, sound, flag) = true;
                for (const char16_t* flag : { u"bIsUISound", u"bAutoDestroy" })
                    Field<bool>(m, sound, flag) = false;
                Field<bool>(m, sound, u"bShouldRemainActiveIfDropped") = data.Get<bool>(u"LoopingSound");
                HangOnSocket(m, state, The(m, e.mesh), sound, e.socket);
                Play(m, state, sound, data);
                e.keeps_sounding = data.Get<bool>(u"LoopingSound");
            }
            ScriptObject& owner = The(m, Field<ScriptObject*>(m, The(m, e.mesh), u"Owner")); // its function 284, 824AB558
            MarkActor(m, state, owner, Change::Place);
            if (!Field<bool>(m, owner, u"bDeleteMe") && !owner.pending_kill && !owner.is_template)
                UpdateActorComponents(m, state, owner);
            const float least = Field<float>(m, what, u"DelayMin"), most = Field<float>(m, what, u"DelayMax");
            e.delay = MulAdd(float(m.random.Next()) * (most - least), 0x1.0002p-15f, least); // 82463C90
            e.ticks = true;
        }

        // Function 4, 82BAB570
        void Stop(ScriptMachine& m, EngineState& state, Effect& e, bool only_sound)
        {
            e.ticks = false;
            ScriptObject& what = The(m, e.what);
            if (!only_sound && e.sparks && Field<bool>(m, *m.Use(e.sparks), u"bIsActive") && !Field<bool>(m, *e.sparks, u"bWasDeactivated") && !Field<bool>(m, *e.sparks, u"bWasCompleted"))
                DeactivateEffect(m, state, *e.sparks);
            if (!e.sound)
                return;
            FadeSoundOut(m, state, *m.Use(e.sound), Inside(m, what, u"SData").Get<float>(u"FadeOutTime"), 0.0f);
            e.keeps_sounding = false;
        }

        // Function 8, 82BAB750
        void Tick(ScriptMachine& m, EngineState& state, Effect& e, float seconds)
        {
            if (e.delay > 0.0f)
            {
                e.delay -= seconds;
                if (!(e.delay > 0.0f))
                    Start(m, state, e);
            }
            else if (e.sound && !Field<bool>(m, *m.Use(e.sound), u"bWasPlaying") && e.keeps_sounding)
                StartSound(m, state, *e.sound);
        }

        // Function 1508 of the person, which some of the monsters have
        void TellPerson(ScriptMachine& m, ScriptObject& holder, const Effect& e, bool started)
        {
            ScriptObject* const person = m.Use(Field<ScriptObject*>(m, holder, u"Owner"));
            if (!person)
                return;
            const ScriptName name = Field<ScriptName>(m, *e.what, u"DataName");
            const auto called = [&](const char16_t* text) { return name == m.NameFrom(text); };
            if (Is(m, *person, u"SHGame.SHPawnShadeMassBase")) // 82C28480
            {
                if (called(u"NormalEffect"))
                    Field<bool>(m, *person, u"FadeOut") = !started;
            }
            else if (Is(m, *person, u"SHGame.SHPawnBogeymanBase") && called(u"AttackSlam")) // 82C25E90
                throw NotWritten("the wave of a hammer");
            else if (Is(m, *person, u"SHGame.SHPawnBoss_WheelmanBigBase") && called(u"TAParticles") && started) // 82C29D00
                throw NotWritten("things that fly around a wheelman");
        }

        template <typename Does> void Each(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which, const Does& does)
        {
            const auto all = state.socket_effects.find(&holder);
            if (all == state.socket_effects.end())
                return;
            for (size_t i = 0; i < all->second.size(); i++)
                if (Effect& e = all->second[i]; which == ScriptName{} || Field<ScriptName>(m, The(m, e.what), u"DataName") == which)
                    does(e);
        }
    }

    void AttachSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptObject& socket)
    {
        const ScriptArray& kinds = Field<ScriptArray>(m, socket, u"SocketData");
        for (int32_t i = 0; i < kinds.count; i++)
        {
            ScriptObject* const what = m.Use(At(kinds, i));
            if (!what)
                continue;
            if (Is(m, *what, u"SHGame.SocketData_Light")) // 82BA5B90
                throw NotWritten("a light at a point of a mesh");
            if (!Is(m, *what, u"SHGame.SocketData_ParticleSoundEffect"))
                continue; // 82882AD0
            std::vector<Effect>& all = state.socket_effects[&holder];
            all.push_back({ what, Field<ScriptObject*>(m, holder, u"SkeletalMesh"), Field<ScriptName>(m, socket, u"SocketName") }); // 82BAB800
            if (Field<bool>(m, *what, u"AutoStartInstance"))
                Start(m, state, all.back());
        }
    }

    void StartSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which)
    {
        Each(m, state, holder, which, [&](Effect& e) { Start(m, state, e), TellPerson(m, holder, e, true); });
    }

    void StopSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, ScriptName which, bool only_sounds)
    {
        Each(m, state, holder, which, [&](Effect& e) { Stop(m, state, e, only_sounds), TellPerson(m, holder, e, false); });
    }

    void RemoveSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder)
    {
        StopSocketEffects(m, state, holder, {}, true);
        state.socket_effects.erase(&holder);
    }

    void TickSocketEffects(ScriptMachine& m, EngineState& state, ScriptObject& holder, float seconds)
    {
        Each(m, state, holder, {}, [&](Effect& e) {
            if (e.ticks)
                Tick(m, state, e, seconds);
        });
    }
}
