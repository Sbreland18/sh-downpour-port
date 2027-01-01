#include "sound_modes.h"
#include "fields.h"
#include "scalar_math.h"
#include "sequences.h"

#include <bit>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t *kOrdinary = u"Default", *kOrdinaryThere = u"Default_OW", *kThere = u"_OW"; // the other world has modes of its own
        constexpr size_t kSlots = 5;

        ScriptObject& Device(ScriptMachine& m, EngineState& state) { return *m.Use(state.audio); }

        ScriptObject*& Slot(ScriptMachine& m, ScriptObject& device, size_t i)
        {
            const auto it = device.type->by_name.find({ m.World().Names().Index(u"SoundModeSlots"), 0 });
            if (it == device.type->by_name.end() || i >= it->second->count)
                throw ScriptError("a sound mode without a slot");
            return *reinterpret_cast<ScriptObject**>(device.data + it->second->offset + i * it->second->element_size);
        }

        ScriptObject* ModeNamed(ScriptMachine& m, const SoundMixer& mixer, ScriptName name)
        {
            const auto it = mixer.modes.find(name);
            return it == mixer.modes.end() ? nullptr : m.Use(it->second);
        }
        ScriptObject* ClassNamed(ScriptMachine& m, const SoundMixer& mixer, ScriptName name)
        {
            const auto it = mixer.classes.find(name);
            return it == mixer.classes.end() ? nullptr : m.Use(it->second);
        }

        ClassSound PropertiesOf(ScriptMachine& m, ScriptObject& cls)
        {
            const Members p = Inside(m, cls, u"Properties");
            const auto real = [&](const char16_t* name) { return p.Get<float>(name); };
            const auto flag = [&](const char16_t* name) { return p.Get<bool>(name); };
            return { real(u"Volume"), real(u"Pitch"), real(u"StereoBleed"), real(u"LFEBleed"), real(u"VoiceCenterChannelVolume"), real(u"VoiceRadioVolume"),
                flag(u"bApplyEffects"), flag(u"bAlwaysPlay"), flag(u"bIsUISound"), flag(u"bIsMusic"), flag(u"bReverb"), flag(u"bApplyAmbientZone") };
        }

        // 82508FB8: a class is as loud as those above it let it be
        void PassDown(ScriptMachine& m, SoundMixer& mixer, ScriptObject& cls, const ClassSound& above)
        {
            const ScriptArray& below = Field<ScriptArray>(m, cls, u"ChildClassNames");
            for (int32_t i = 0; i < below.count; i++)
            {
                const ScriptName name = reinterpret_cast<const ScriptName*>(below.data)[i];
                ScriptObject* child = ClassNamed(m, mixer, name);
                const auto it = mixer.aimed.find(name);
                if (!child || it == mixer.aimed.end())
                    continue;
                Field<bool>(m, *child, u"bIsChild") = true;
                ClassSound& sound = it->second;
                sound.volume *= above.volume, sound.pitch *= above.pitch;
                sound.interface |= above.interface, sound.music |= above.music;
                PassDown(m, mixer, *child, sound);
            }
        }

        // 82C6AB48 (function 284 of the title's effect): in the other world the pitch goes up and down all the time
        void Sway(ScriptMachine& m, double clock, ScriptObject& effect, ClassSound& sound)
        {
            constexpr double kShortest = 0x1.a36e2eb1c432dp-14, kPi = 0x1.921fb54442d18p+1;
            const float period = Field<float>(m, effect, u"LoopTime");
            if (!(period > kShortest))
                return;
            const double loops = clock / period;
            const float part = float(loops - double(float(double(int64_t(float(loops))))));
            const float way = float(Sin(double(float(double(part * 2.0f) * kPi))));
            const float most = Field<float>(m, effect, u"PitchAdd");
            if (std::signbit(way))
                sound.pitch *= 1.0f / LessMul(most, way, 1.0f);
            else
                sound.pitch *= MulAdd(most, way, 1.0f);
        }

        // 825092E0
        void AddEffects(ScriptMachine& m, const SoundMixer& mixer, const Members& change, ClassSound& sound)
        {
            const ScriptArray& effects = change.Get<ScriptArray>(u"SpecialEffects");
            for (int32_t i = 0; i < effects.count; i++)
                if (ScriptObject* effect = At(effects, i))
                {
                    if (!Is(m, *effect, u"SHGame.SoundModeSpecialEffect_OtherWorld"))
                        throw NotWritten("another effect of a sound mode");
                    Sway(m, mixer.clock, *effect, sound);
                }
        }

        void Change(ScriptMachine& m, const SoundMixer& mixer, const Members& change, ClassSound& sound)
        {
            sound.volume *= change.Get<float>(u"VolumeAdjuster");
            sound.pitch *= change.Get<float>(u"PitchAdjuster");
            sound.voice_centre *= change.Get<float>(u"VoiceCenterChannelVolumeAdjuster");
            AddEffects(m, mixer, change, sound);
        }

        // 82509218: a class and all below it
        void ChangeAll(ScriptMachine& m, SoundMixer& mixer, const Members& change, ScriptName name)
        {
            const auto it = mixer.aimed.find(name);
            ScriptObject* cls = ClassNamed(m, mixer, name);
            if (!cls || it == mixer.aimed.end())
                return;
            Change(m, mixer, change, it->second);
            const ScriptArray& below = Field<ScriptArray>(m, *cls, u"ChildClassNames");
            for (int32_t i = 0; i < below.count; i++)
                ChangeAll(m, mixer, change, reinterpret_cast<const ScriptName*>(below.data)[i]);
        }

        // 8250E860, 8250E208: the equaliser goes to the mode's settings, or to ones that change nothing
        void SetEqualiser(ScriptMachine& m, SoundMixer& mixer, ScriptObject& mode)
        {
            if (&mode == mixer.eq_mode)
                return;
            mixer.eq_before = mixer.eq_now;
            mixer.eq_before.time = mixer.clock;
            mixer.eq_aimed.settings = { 2000.0f, 1.0f, 1000.0f, 1.0f, 1.0f, 600.0f, 1.0f };
            if (Field<bool>(m, mode, u"bApplyEQ"))
            {
                const Members eq = Inside(m, mode, u"EQSettings");
                size_t i = 0;
                for (const char16_t* name : { u"HFFrequency", u"HFGain", u"MFCutoffFrequency", u"MFBandwidth", u"MFGain", u"LFFrequency", u"LFGain" })
                    mixer.eq_aimed.settings[i++] = eq.Get<float>(name);
            }
            constexpr std::pair<float, float> kTone{ 20.0f, 20000.0f }, kGain{ 0x1.020c4ap-3f, 0x1.fc28f6p+2f }, kWidth{ 0.1f, 2.0f };
            constexpr std::array kLimits{ kTone, kGain, kTone, kWidth, kGain, kTone, kGain };
            for (size_t i = 0; i < kLimits.size(); i++)
            {
                float& it = mixer.eq_aimed.settings[i];
                it = it < kLimits[i].first ? kLimits[i].first : it < kLimits[i].second ? it : kLimits[i].second;
            }
            mixer.eq_aimed.time = double(Field<float>(m, mode, u"FadeInTime")) + mixer.clock;
            mixer.eq_mode = &mode;
        }

        // 82509450
        bool EnterMode(ScriptMachine& m, EngineState& state, ScriptObject& mode)
        {
            ScriptObject& device = Device(m, state);
            SoundMixer& mixer = state.mixer;
            ScriptObject*& current = Field<ScriptObject*>(m, device, u"CurrentMode");
            if (&mode == current)
                return false;
            const auto time = [&](ScriptObject& of, const char16_t* name) { return double(Field<float>(m, of, name)); };
            const auto set = [&](const char16_t* name, double at) { SetMoment(m, device, name, at); };
            const double now = mixer.clock;
            const float lasts = Field<float>(m, mode, u"Duration");
            mixer.before = mixer.now;
            set(u"SoundModeStartTime", now);
            if (Field<ScriptName>(m, mode, u"Name") == Field<ScriptName>(m, device, u"BaseSoundModeName")) // back to what it was
            {
                const double end = current ? time(*m.Use(current), u"FadeOutTime") + now : now;
                set(u"SoundModeFadeInStartTime", now), set(u"SoundModeFadeInEndTime", end), set(u"SoundModeEndTime", end);
            }
            else
            {
                const double from = time(mode, u"InitialDelay") + now, to = time(mode, u"FadeInTime") + from;
                set(u"SoundModeFadeInStartTime", from), set(u"SoundModeFadeInEndTime", to), set(u"SoundModeEndTime", lasts < 0.0f ? -1.0 : double(lasts) + to);
            }
            current = &mode;
            if (lasts < 0.0f)
                Field<ScriptName>(m, device, u"BaseSoundModeName") = Field<ScriptName>(m, mode, u"Name");
            MixClasses(m, state);
            mixer.plain = mixer.aimed;
            // Functions 288 and 292 of the effects, for the beginning and the end of a mode, do nothing in the title's only kind.
            bool goes_on = false;
            const ScriptArray& changes = Field<ScriptArray>(m, mode, u"SoundClassEffects");
            for (int32_t i = 0; i < changes.count; i++)
            {
                const ScriptArray& effects = InList(m, mode, u"SoundClassEffects", changes, i).Get<ScriptArray>(u"SpecialEffects");
                for (int32_t k = 0; k < effects.count; k++)
                    if (ScriptObject* effect = At(effects, k))
                        goes_on |= Field<bool>(m, *m.Use(effect), u"bIsTimeDependant");
            }
            Field<bool>(m, device, u"bTimeDependentSoundModeAdjuster") = goes_on;
            ApplyMode(m, state);
            return true;
        }

        // 8250A3D8
        bool ChooseMode(ScriptMachine& m, EngineState& state)
        {
            ScriptObject& device = Device(m, state);
            ScriptObject* mode = nullptr;
            for (size_t i = 0; i < kSlots && !mode; i++)
                mode = m.Use(Slot(m, device, i));
            if (!mode)
                mode = ModeNamed(m, state.mixer, m.NameFrom(Field<bool>(m, device, u"bIsOtherWorld") ? kOrdinaryThere : kOrdinary));
            if (!mode)
                throw NotWritten("sounds without an ordinary mode");
            SetEqualiser(m, state.mixer, *mode);
            return EnterMode(m, state, *mode);
        }

        size_t SlotOf(ScriptMachine& m, ScriptObject& mode) { return Field<uint8_t>(m, mode, u"SoundModeSlot"); }
    }

    double MomentOf(ScriptMachine& m, ScriptObject& object, const char16_t* name)
    {
        const Members moment = Inside(m, object, name);
        return std::bit_cast<double>(uint64_t(moment.Get<uint32_t>(u"A")) << 32 | moment.Get<uint32_t>(u"B"));
    }
    void SetMoment(ScriptMachine& m, ScriptObject& object, const char16_t* name, double seconds)
    {
        const Members moment = Inside(m, object, name);
        const uint64_t bits = std::bit_cast<uint64_t>(seconds);
        moment.Get<uint32_t>(u"A") = uint32_t(bits >> 32), moment.Get<uint32_t>(u"B") = uint32_t(bits);
    }

    void PassMixing(ScriptMachine& m, EngineState& state)
    {
        ScriptObject& device = Device(m, state);
        SoundMixer& mixer = state.mixer;
        const double now = mixer.clock, from = MomentOf(m, device, u"SoundModeFadeInStartTime"), to = MomentOf(m, device, u"SoundModeFadeInEndTime");
        float by = 1.0f;
        if (!(now < MomentOf(m, device, u"SoundModeStartTime")) && now < from)
            by = 0.0f;
        else if (!(now < from) && now < to && to - from > 0.0)
            by = float((now - from) / (to - from));
        if (Field<bool>(m, device, u"bTimeDependentSoundModeAdjuster"))
            mixer.aimed = mixer.plain, ApplyMode(m, state);
        for (auto& [name, sound] : mixer.now)
        {
            const auto before = mixer.before.find(name), aimed = mixer.aimed.find(name);
            if (!mixer.classes.contains(name) || before == mixer.before.end() || aimed == mixer.aimed.end())
                continue;
            if (!(by < 1.0f))
                sound = aimed->second;
            else if (!(by > 0.0f))
                sound = before->second;
            else
                for (float ClassSound::* const one : { &ClassSound::volume, &ClassSound::pitch, &ClassSound::voice_centre, &ClassSound::voice_radio })
                    sound.*one = MulAdd(before->second.*one, 1.0f - by, aimed->second.*one * by);
        }
    }

    void PassEqualiser(SoundMixer& mixer)
    {
        const double start = mixer.eq_before.time, lasts = mixer.eq_aimed.time - start;
        const float by = lasts > 0.0 ? float((mixer.clock - start) / lasts) : 1.0f;
        if (!(by < 1.0f))
            mixer.eq_now = mixer.eq_aimed;
        else if (!(by > 0.0f))
            mixer.eq_now = mixer.eq_before;
        else // 8250E3A0
        {
            mixer.eq_now.time = mixer.clock;
            for (size_t i = 0; i < mixer.eq_now.settings.size(); i++)
                mixer.eq_now.settings[i] = MulAdd(mixer.eq_before.settings[i], 1.0f - by, mixer.eq_aimed.settings[i] * by);
        }
    }

    void MixClasses(ScriptMachine& m, EngineState& state)
    {
        SoundMixer& mixer = state.mixer;
        for (const auto& [name, cls] : mixer.classes)
            mixer.aimed[name] = PropertiesOf(m, *m.Use(cls));
        const ScriptName all = m.NameFrom(u"Master");
        ScriptObject* top = ClassNamed(m, mixer, all);
        if (const auto it = mixer.aimed.find(all); top && it != mixer.aimed.end())
            PassDown(m, mixer, *top, it->second);
    }

    void ApplyMode(ScriptMachine& m, EngineState& state)
    {
        SoundMixer& mixer = state.mixer;
        ScriptObject& mode = *m.Use(Field<ScriptObject*>(m, Device(m, state), u"CurrentMode"));
        const ScriptArray& changes = Field<ScriptArray>(m, mode, u"SoundClassEffects");
        for (int32_t i = 0; i < changes.count; i++)
        {
            const Members change = InList(m, mode, u"SoundClassEffects", changes, i);
            const ScriptName name = change.Get<ScriptName>(u"SoundClass");
            if (change.Get<bool>(u"bApplyToChildren"))
                ChangeAll(m, mixer, change, name);
            else if (const auto it = mixer.aimed.find(name); it != mixer.aimed.end())
                Change(m, mixer, change, it->second);
        }
    }

    bool SetSoundMode(ScriptMachine& m, EngineState& state, ScriptName name)
    {
        ScriptObject& device = Device(m, state);
        bool& there = Field<bool>(m, device, u"bIsOtherWorld");
        const bool ordinary = name == m.NameFrom(kOrdinary);
        if (ordinary || name == m.NameFrom(kOrdinaryThere))
        {
            for (size_t i = 0; i < kSlots; i++)
                Slot(m, device, i) = nullptr;
            there = !ordinary;
            return ChooseMode(m, state);
        }
        ScriptObject* mode = there ? ModeNamed(m, state.mixer, m.NameFrom(m.World().Names().Text(name) + kThere)) : nullptr;
        if (!mode)
            mode = ModeNamed(m, state.mixer, name);
        if (!mode)
            return false;
        Slot(m, device, SlotOf(m, *mode)) = mode;
        return ChooseMode(m, state);
    }

    bool ClearSoundMode(ScriptMachine& m, EngineState& state, ScriptName name)
    {
        if (name != m.NameFrom(kOrdinary) && name != m.NameFrom(kOrdinaryThere))
        {
            ScriptObject* mode = ModeNamed(m, state.mixer, name);
            if (!mode)
                return false;
            Slot(m, Device(m, state), SlotOf(m, *mode)) = nullptr;
        }
        return ChooseMode(m, state);
    }

    void FindSoundModes(ScriptMachine& m, EngineState& state)
    {
        SoundMixer& mixer = state.mixer;
        mixer.classes.clear(), mixer.modes.clear();
        const DefinitionId cls = m.Program().Find(u"Engine.SoundClass"), mode = m.Program().Find(u"Engine.SoundMode");
        std::vector<ScriptObject*> all;
        for (const auto* const some : { &m.World().Objects(), &m.World().Made() })
            for (const ScriptObject& o : *some)
                if (o.type && !o.is_template && !m.World().IsClassDefault(o) && (m.Program().IsA(o.type->id, cls) || m.Program().IsA(o.type->id, mode)))
                    all.push_back(const_cast<ScriptObject*>(&o));
        for (ScriptObject* const o : all)
            (m.Program().IsA(o->type->id, cls) ? mixer.classes : mixer.modes)[Field<ScriptName>(m, *m.Use(o), u"Name")] = o;
        for (const auto& [name, one] : mixer.classes)
            mixer.now[name] = mixer.before[name] = mixer.aimed[name] = PropertiesOf(m, *one);
        MixClasses(m, state);
        Field<ScriptName>(m, Device(m, state), u"BaseSoundModeName") = m.NameFrom(kOrdinary);
    }

    void RestartMixing(ScriptMachine& m, EngineState& state)
    {
        ScriptObject& device = Device(m, state);
        SoundMixer& mixer = state.mixer;
        for (const char16_t* name : { u"InteriorStartTime", u"InteriorEndTime", u"ExteriorEndTime", u"InteriorLPFEndTime", u"ExteriorLPFEndTime" })
            SetMoment(m, device, name, 0.0);
        for (const char16_t* name : { u"InteriorVolumeInterp", u"InteriorLPFInterp", u"ExteriorVolumeInterp", u"ExteriorLPFInterp" })
            Field<float>(m, device, name) = 0.0f;
        for (const auto& [name, cls] : mixer.classes)
            mixer.now[name] = mixer.before[name] = mixer.aimed[name] = PropertiesOf(m, *m.Use(cls));
        const ScriptName ordinary = Field<ScriptName>(m, device, u"BaseSoundModeName") = m.NameFrom(kOrdinary);
        ChooseMode(m, state);
        // 8250E6F0. It means to begin without an echo, too, but whether that counts depends on what the original's stack held before.
        mixer.eq_mode = nullptr;
        if (ScriptObject* const mode = ModeNamed(m, mixer, ordinary))
            SetEqualiser(m, mixer, *mode);
    }

    void RegisterSoundModes(ScriptMachine& machine, EngineState& state)
    {
        // Only the one device that plays: the others are templates.
        const auto playing = [&state](NativeCall& call) {
            if (call.self != state.audio)
                throw NotWritten("a sound mode of something that plays nothing");
        };
        machine.Register(u"Engine.AudioDevice.SetSoundMode", [&state, playing](NativeCall& call) { // 8253DE10
            playing(call);
            call.Return(SetSoundMode(call.machine, state, call.Get<ScriptName>(0)));
        });
        machine.Register(u"Engine.AudioDevice.ClearSoundMode", [&state, playing](NativeCall& call) { // 8253DE88
            playing(call);
            call.Return(ClearSoundMode(call.machine, state, call.Get<ScriptName>(0)));
        });
        machine.Register(u"Engine.AudioDevice.SetIsOtherWorld", [&state, playing](NativeCall& call) { // 8253DD68
            playing(call);
            bool& there = Field<bool>(call.machine, *call.self, u"bIsOtherWorld");
            const bool changes = there != call.Get<bool>(0);
            there = call.Get<bool>(0);
            call.Return(changes && ChooseMode(call.machine, state));
        });
        machine.Register(u"Engine.AudioDevice.UpdateSoundModeSlots", [&state, playing](NativeCall& call) { // 8253DF00
            playing(call);
            call.Return(ChooseMode(call.machine, state));
        });
        machine.Register(u"Engine.AudioDevice.FindSoundClass", [&state, playing](NativeCall& call) { // 8253DF40
            playing(call);
            call.Return(ClassNamed(call.machine, state.mixer, call.Get<ScriptName>(0)));
        });
    }
}
