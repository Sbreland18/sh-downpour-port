// Films over the whole screen while something is loaded, and the sounds of the game meanwhile, on small packages made here (no game data).
// The comparison with the original is RunLooseSteps in native/parity/script_test.cpp.

#include "engine.h"
#include "loading_screens.h"
#include "sequences.h"
#include "test_words.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using Texts = std::vector<std::u16string>;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("Moment", "whole: A B"), words.Structure("URL", "text: Map texts: Op");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name", root);
        cls("GameEngine", root, "URL: LastURL");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        const int32_t op = cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler name: HandlerName whole: PlayerIndex");
        cls("SeqAct_LoadingScreen", op, "real: DelayInSeconds flag: bWaitForMovie bForceStop");

        std::vector<Member> device = words("one: CurrentMode name: BaseSoundModeName flag: bIsOtherWorld bTimeDependentSoundModeAdjuster Moment: SoundModeStartTime SoundModeFadeInStartTime SoundModeFadeInEndTime SoundModeEndTime "
                                           "InteriorStartTime InteriorEndTime ExteriorEndTime InteriorLPFEndTime ExteriorLPFEndTime real: InteriorVolumeInterp InteriorLPFInterp ExteriorVolumeInterp ExteriorLPFInterp");
        device.push_back({ "SoundModeSlots", "ObjectProperty", 0, root, 0, 10 });
        t.Class("AudioDevice", root, device);
        words.Structure("AudioEQEffect", "real: HFFrequency HFGain MFCutoffFrequency MFBandwidth MFGain LFFrequency LFGain");
        words.Structure("SoundClassAdjuster", "name: SoundClass real: VolumeAdjuster PitchAdjuster flag: bApplyToChildren real: VoiceCenterChannelVolumeAdjuster things: SpecialEffects");
        cls("SoundMode", root, "flag: bApplyEQ AudioEQEffect: EQSettings list-SoundClassAdjuster: SoundClassEffects real: InitialDelay FadeInTime Duration FadeOutTime byte: SoundModeSlot");
        words.Structure("SoundClassProperties", "real: Volume Pitch StereoBleed LFEBleed VoiceCenterChannelVolume VoiceRadioVolume flag: bApplyEffects bAlwaysPlay bIsUISound bIsMusic bReverb bApplyAmbientZone");
        cls("SoundClass", root, "SoundClassProperties: Properties names: ChildClassNames flag: bIsChild");
        return m.Finish();
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        t.Class("OurEngine", m.Import("Engine", "GameEngine"), {});
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        SettingsFiles settings;
        ScriptObject *engine = nullptr, *op = nullptr, *device = nullptr, *usual = nullptr, *quiet = nullptr;
        Texts known, shown;
        bool plays = false;
        int made = 0, ended = 0;

        auto make(const std::u16string& cls) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"Town.thing" + std::u16string(number.begin(), number.end()));
        }
        auto name(const char16_t* n) { return machine.NameFrom(n); }
        auto real(const char16_t* n) -> float& { return Field<float>(machine, *device, n); }
        auto part(const char16_t* n) { return Inside(machine, *device, n); }
        void input(int32_t which)
        {
            for (int32_t i = 0; i < 2; i++)
                InList(machine, *op, u"InputLinks", Field<ScriptArray>(machine, *op, u"InputLinks"), i).Get<bool>(u"bHasImpulse") = i == which;
        }
        // What it tried to show
        Texts show(const std::u16string& map, const Texts& options, const Texts& films)
        {
            const Members address = Inside(machine, *engine, u"LastURL");
            ScriptArray& all = address.Get<ScriptArray>(u"Op");
            address.Get<std::u16string>(u"Map") = map;
            ResizeArray(address.ElementOf(u"Op"), all, int32_t(options.size()));
            for (size_t i = 0; i < options.size(); i++)
                reinterpret_cast<std::u16string*>(all.data)[i] = options[i];
            known = films, shown.clear(), plays = false, input(0);
            Expect(ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD58), "the step is one of these");
            return shown;
        }

        explicit Test(ScriptProgram& p) : program(p)
        {
            engine = &make(u"OurEngine.OurEngine"), op = &make(u"Engine.SeqAct_LoadingScreen"), device = &make(u"Engine.AudioDevice");
            ResizeArray(ElementOf(machine, *op, u"InputLinks"), Field<ScriptArray>(machine, *op, u"InputLinks"), 2), Field<int32_t>(machine, *op, u"PlayerIndex") = -1;
            const auto mode = [&](const char16_t* called, uint8_t slot) {
                ScriptObject& one = make(u"Engine.SoundMode");
                Field<ScriptName>(machine, one, u"Name") = name(called), Field<uint8_t>(machine, one, u"SoundModeSlot") = slot, Field<float>(machine, one, u"Duration") = -1;
                return state.mixer.modes[name(called)] = &one;
            };
            usual = mode(u"Default", 4), quiet = mode(u"Loading_screen", 0);
            ScriptObject& steps = make(u"Engine.SoundClass");
            Inside(machine, steps, u"Properties").Get<float>(u"Volume") = 0.5f, state.mixer.classes[name(u"Steps")] = &steps;
            state.engine = engine, state.mixer.clock = 7;
            state.loading_films.show = [this](const std::u16string& film) {
                shown.push_back(film);
                for (const std::u16string& one : known)
                    plays |= one == film;
                return plays;
            };
            state.loading_films.stop = [this](float after, bool to_the_end, bool at_once) { return ended += after == 1.5f && to_the_end && !at_once, plays; };
        }

        void Which()
        {
            Expect(!ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD5C), "other steps");
            Expect(show(u"Prison", { u"Name=x", u"Chapter=3" }, { u"Prison.3" }) == Texts{ u"Prison.3" }, "the film of the chapter");
            Expect(show(u"Prison", { u"chapter=3" }, { u"Prison" }) == Texts{ u"Prison.3", u"Prison" }, "or that of the map");
            Expect(show(u"Prison", { u"chapter=" }, { u"Prison" }) == Texts{ u"Prison" }, "without a chapter only that");
            Expect(show(u"Prison", { u"chapters=3" }, {}) == Texts{ u"Prison" }, "without settings there are no others");
            world.UseSettings(&settings);
            SettingsSection& about = settings.Make(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie");
            Expect(show(u"Prison", {}, {}) == Texts{ u"Prison" }, "nor when they name none");
            about.Add(u"LoadMapMovies", u"One"), about.Add(u"LoadMapMovies", u"Two");
            bool one = false, two = false;
            for (int i = 0; i < 40; i++)
            {
                show(u"Prison", {}, { u"One", u"Two" });
                one |= shown.back() == u"One", two |= shown.back() == u"Two";
            }
            Expect(one && two && shown.size() == 2, "otherwise any of those for all maps");
            state.engine = &make(u"Engine.GameEngine");
            Expect(show(u"Prison", {}, { u"Prison" }).empty(), "another engine has none");
            state.engine = engine;
        }

        void Sounds()
        {
            const auto current = [&] { return Field<ScriptObject*>(machine, *device, u"CurrentMode"); };
            state.audio = device, show(u"Prison", {}, {});
            Expect(!current(), "without a film the sounds stay as they are");
            show(u"Prison", {}, { u"Prison" });
            Expect(current() == quiet && state.mixer.eq_mode == quiet, "during a film the game is quiet");

            Field<float>(machine, *op, u"DelayInSeconds") = 1.5f, Field<bool>(machine, *op, u"bWaitForMovie") = true;
            const auto disturb = [&] {
                for (const char16_t* n : { u"InteriorVolumeInterp", u"InteriorLPFInterp", u"ExteriorVolumeInterp", u"ExteriorLPFInterp" })
                    real(n) = 0.5f;
                for (const char16_t* n : { u"InteriorStartTime", u"InteriorEndTime", u"ExteriorEndTime", u"InteriorLPFEndTime", u"ExteriorLPFEndTime" })
                    part(n).Get<int32_t>(u"A") = part(n).Get<int32_t>(u"B") = 9;
                state.mixer.now[name(u"Steps")].volume = 0.125f;
            };
            const auto rests = [&] {
                bool all = state.mixer.now[name(u"Steps")].volume == 0.5f && state.mixer.before[name(u"Steps")].volume == 0.5f;
                for (const char16_t* n : { u"InteriorVolumeInterp", u"InteriorLPFInterp", u"ExteriorVolumeInterp", u"ExteriorLPFInterp" })
                    all = all && real(n) == 0;
                for (const char16_t* n : { u"InteriorStartTime", u"InteriorEndTime", u"ExteriorEndTime", u"InteriorLPFEndTime", u"ExteriorLPFEndTime" })
                    all = all && !part(n).Get<int32_t>(u"A") && !part(n).Get<int32_t>(u"B");
                return all;
            };
            disturb(), plays = false, input(1), ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD58);
            Expect(ended == 1 && current() == quiet && !rests(), "a film that is over already changes nothing");
            plays = true, ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD58);
            Expect(ended == 2 && current() == usual && state.mixer.eq_mode == usual && Field<ScriptName>(machine, *device, u"BaseSoundModeName") == name(u"Default"), "at its end the sounds come back");
            Expect(rests(), "all at once");
            input(-1), ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD58);
            state.loading_films = {}, input(1), ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD58), input(0), shown.clear(), ActivateLoadingScreenStep(machine, state, *op, 0x82A0AD58);
            Expect(ended == 2 && shown.empty() && current() == usual, "without anything that shows films nothing happens");
        }

        void Run() { Which(), Sounds(); }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurEngine", Ours() } })
        {
            auto package = Package::Parse(bytes, error);
            if (!package || !program.Add(name, std::move(*package), error))
            {
                std::printf("FAIL: %s\n", error.c_str());
                return 1;
            }
        }
        Test(program).Run();
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
