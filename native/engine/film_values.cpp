// What scripts read, set and call in the films of the interface (GFxUI.GFxMoviePlayer and GFxObject). By the original's functions:
//   82990F48, 82991118, 82991210, 82991318, 82990B38  a variable by its way: any, yes or no, a number, a text, a thing
//   829914A8, 82991640, 82991720, 829917F8, 82990E00  and the same set. A value of another kind is made into the one that is asked for
//   82990C68            a new thing of one of the film's classes
//   829AC860, 829AC530  a script function whose parameters go to a function of the film: that of a thing, or by its way
//   82996188            the function of a film that stands for one of the scripts
//   82992E00            a clip goes to a frame and plays on

#include "interface_films.h"

#include "engine.h"
#include "sequences.h"

#include "../flash/playback.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Native
{
    using Steps::Is;

    namespace
    {
        using Film = std::shared_ptr<InterfaceFilm>;
        using Flash::Value;

        Film FilmOf(EngineState& state, const ScriptObject* player) { return state.films ? state.films->Of(player) : nullptr; }

        // The film that a GFxObject is from, and what it means there
        Value Meant(ScriptMachine& m, EngineState& state, ScriptObject& thing, Film& film)
        {
            m.Use(&thing);
            ScriptObject* const player = m.Use(Field<ScriptObject*>(m, thing, u"Outer"));
            film = player && player->type && Is(m, *player, u"GFxUI.GFxMoviePlayer") ? FilmOf(state, player) : nullptr; // 829AC4B8
            if (!film)
                return {};
            const auto it = film->things.find(&thing);
            const Value v = it != film->things.end() ? it->second : Value();
            return v.AsObject() && v.AsObject()->IsGone() ? Value() : v;
        }

        Flash::Machine& ScriptsOf(NativeCall& call, EngineState& state) { return PlaybackOf(call.machine, state, FilmOf(state, call.self)).Scripts(); }

        // The caller's parameters for the film, and what the film answers as the caller's own result
        std::vector<Value> Given(NativeCall& call, InterfaceFilm& film)
        {
            std::vector<Value> values;
            for (size_t i = 0; i < call.caller->parameters.size(); i++)
                values.push_back(FromScript(call.machine, film, *call.caller->parameters[i], call.CallerPlace(i)));
            return values;
        }
        void Answer(NativeCall& call, EngineState& state, const Film& of, std::optional<Value> v) // none if there is no such function
        {
            InterfaceFilm& film = *of;
            const ObjectVariable* const result = call.function.result;
            if (!result || !call.caller->result || !call.Result())
                return;
            if (call.caller->result->type != result->type)
                throw NotWritten("a film's answer to a function that gives something else");
            Flash::Machine& scripts = PlaybackOf(call.machine, state, of).Scripts();
            if (v && result->type == VariableType::Float) // 82996020: li r10,131, a number is wanted
                v = Value(scripts.ToNumber(*v));
            else if (v && result->type == VariableType::String) // 82996098: li r10,133
                v = Value(scripts.ToText(*v));
            ToScript(call.machine, film, *call.caller->result, call.Result(), v.value_or(Value()));
        }

        void CallInThing(NativeCall& call, EngineState& state)
        {
            Film film;
            const Value thing = Meant(call.machine, state, *call.self, film);
            if (!film || !call.caller) // the code of a state has nothing to give
                return;
            if (!thing.AsObject())
                throw ScriptError("a function of something in a film that is no object"); // the original crashes: 82E7A1E8
            Flash::Playback& play = PlaybackOf(call.machine, state, film);
            const std::vector<Value> values = Given(call, *film);
            const std::u16string& name = call.Get<std::u16string>(0);
            std::optional<Value> out;
            if (play.Scripts().Has(thing.AsObject(), name))
                out = play.Scripts().RunMethod(thing, name, values), play.RunQueue();
            Answer(call, state, film, std::move(out));
        }
        void CallInFilm(NativeCall& call, EngineState& state)
        {
            const Film film = FilmOf(state, call.self);
            if (!film || !call.caller)
                return;
            Flash::Playback& play = PlaybackOf(call.machine, state, film);
            const std::vector<Value> values = Given(call, *film);
            const std::u16string& name = call.Get<std::u16string>(0);
            Answer(call, state, film, play.FindVariable(name) ? std::optional<Value>(play.Invoke(name, values)) : std::nullopt);
        }

        // 82996858, 829965F8: a member of a thing in the film becomes a function that calls the first delegate that the caller was given
        void SetFunction(NativeCall& call, EngineState& state, ScriptObject* of, const std::u16string& member)
        {
            ScriptMachine& m = call.machine;
            Film own, film;
            Meant(m, state, *call.self, own);
            const Value thing = of ? Meant(m, state, *of, film) : Value();
            if (!own || !call.caller || !thing.AsObject())
                return;
            size_t i = 0;
            while (i < call.caller->parameters.size() && call.caller->parameters[i]->type != VariableType::Delegate)
                i++;
            if (i == call.caller->parameters.size())
                return;
            const ScriptDelegate what = *reinterpret_cast<const ScriptDelegate*>(call.CallerPlace(i));
            if (what.function == ScriptName{})
                return;
            const std::weak_ptr<InterfaceFilm> weak = own;
            Flash::Machine& scripts = PlaybackOf(m, state, own).Scripts();
            scripts.Set(thing, member, scripts.MakeFunction([&m, weak, what](Flash::Call& flash) -> Value { // 82996188
                const Film from = weak.lock();
                if (!from || !from->owner || from->owner->pending_kill || (what.object && what.object->pending_kill))
                    return {};
                ScriptObject& who = what.object ? *what.object : *from->owner;
                const ScriptFunction* const f = m.FindFunction(who, what.function);
                return f ? CallScript(m, *from, who, *f, flash.values) : Value();
            }));
        }
    }

    void RegisterFilmValues(ScriptMachine& machine, EngineState& state)
    {
        const auto player = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"GFxUI.GFxMoviePlayer.") + name, native); };
        const auto thing = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"GFxUI.GFxObject.") + name, native); };

        const auto read = [&state](NativeCall& call) -> std::optional<Value> { // slot 68 of a film
            const Film film = FilmOf(state, call.self);
            return film ? PlaybackOf(call.machine, state, film).FindVariable(call.Get<std::u16string>(0)) : std::nullopt;
        };
        const auto write = [&state](NativeCall& call, const auto& value) { // slot 64
            if (const Film film = FilmOf(state, call.self))
                PlaybackOf(call.machine, state, film).SetVariable(call.Get<std::u16string>(0), value());
        };
        const auto kind = [](NativeCall& call) { // of the thing that is made
            const ScriptObject* const cls = call.Get<ScriptObject*>(1, nullptr);
            return cls ? cls->stored : DefinitionId{};
        };
        player(u"GetVariableBool", [read, &state](NativeCall& call) { // 82975B78
            const std::optional<Value> v = read(call);
            call.Return(v && ScriptsOf(call, state).ToBool(*v));
        });
        player(u"GetVariableNumber", [read, &state](NativeCall& call) { // 82975C20
            const std::optional<Value> v = read(call);
            call.Return(v ? float(ScriptsOf(call, state).ToNumber(*v)) : 0.0f);
        });
        player(u"GetVariableString", [read, &state](NativeCall& call) { // 82975CC0
            const std::optional<Value> v = read(call);
            call.Return(v ? ScriptsOf(call, state).ToText(*v) : std::u16string());
        });
        player(u"GetVariableObject", [read, kind, &state](NativeCall& call) { // 82975D88
            const std::optional<Value> v = read(call);
            call.Return(v ? ThingInFilm(call.machine, *FilmOf(state, call.self), *v, kind(call)) : nullptr);
        });
        player(u"SetVariableBool", [write](NativeCall& call) { write(call, [&] { return Value(call.Get<bool>(1)); }); });                    // 82975F80
        player(u"SetVariableNumber", [write](NativeCall& call) { write(call, [&] { return Value(call.Get<float>(1)); }); });                 // 82976058
        player(u"SetVariableString", [write](NativeCall& call) { write(call, [&] { return Value(call.Get<std::u16string>(1)); }); });        // 82976130
        player(u"SetVariableObject", [write, &state](NativeCall& call) { // 82976220
            write(call, [&] {
                Film film;
                ScriptObject* const what = call.Get<ScriptObject*>(1);
                return what ? Meant(call.machine, state, *what, film) : Value();
            });
        });
        player(u"CreateObject", [kind, &state](NativeCall& call) { // 82976D10
            const Film film = FilmOf(state, call.self);
            if (!film)
                return call.Return(static_cast<ScriptObject*>(nullptr));
            Flash::Machine& scripts = PlaybackOf(call.machine, state, film).Scripts();
            const std::u16string& name = call.Get<std::u16string>(0);
            const Value cls = name == u"Object" ? Value() : PlaybackOf(call.machine, state, film).GetVariable(u"_global." + name);
            call.Return(ThingInFilm(call.machine, *film, cls.AsObject() ? scripts.New(cls, {}) : name == u"Object" ? Value(scripts.MakeObject()) : Value(), kind(call)));
        });
        for (const char16_t* const name : { u"ActionScriptVoid", u"ActionScriptFloat", u"ActionScriptString", u"ActionScriptObject" })
        {
            player(name, [&state](NativeCall& call) { CallInFilm(call, state); });  // 82992770, 829927F8, 82992888, 82992918
            thing(name, [&state](NativeCall& call) { CallInThing(call, state); });  // 82995FB0, 82996020, 82996098, 82996110
        }
        thing(u"ActionScriptSetFunction", [&state](NativeCall& call) { SetFunction(call, state, call.self, call.Get<std::u16string>(0)); });
        thing(u"ActionScriptSetFunctionOn", [&state](NativeCall& call) { SetFunction(call, state, call.Get<ScriptObject*>(0), call.Get<std::u16string>(1)); });
        thing(u"GotoAndPlay", [&state](NativeCall& call) { // 8297A3A8
            Film film;
            const Value v = Meant(call.machine, state, *call.self, film);
            if (Flash::Clip* const clip = dynamic_cast<Flash::Clip*>(v.AsObject()))
                clip->play.Go(clip, call.Get<std::u16string>(0), true);
        });
    }
}
