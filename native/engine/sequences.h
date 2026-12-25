#pragma once
// What the files about the levels' event graphs share: a step's links and the variables behind them.

#include "fields.h"

#include <algorithm>

namespace Native::Steps
{
    bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls);
    inline ScriptObject* At(const ScriptArray& list, int32_t i) { return reinterpret_cast<ScriptObject**>(list.data)[i]; }
    // `o` if it is there and of the class
    inline ScriptObject* As(ScriptMachine& m, ScriptObject* o, const char16_t* cls) { return o && m.Use(o)->type && Is(m, *o, cls) ? o : nullptr; }

    // A step's links. They throw where the original would read past the end.
    const ScriptArray& Links(ScriptMachine& m, ScriptObject& op, const char16_t* list); // InputLinks, OutputLinks, VariableLinks
    Members Input(ScriptMachine& m, ScriptObject& op, int32_t i);
    Members Output(ScriptMachine& m, ScriptObject& op, int32_t i);
    int32_t Outputs(ScriptMachine& m, ScriptObject& op);
    inline bool HasImpulse(ScriptMachine& m, ScriptObject& op, int32_t input) { return Input(m, op, input).Get<bool>(u"bHasImpulse"); }
    // An impulse at an output that is not closed
    inline void Fire(const Members& output)
    {
        if (!output.Get<bool>(u"bDisabled"))
            output.Get<bool>(u"bHasImpulse") = true;
    }
    // The same, if there is such an output
    inline void FireIf(ScriptMachine& m, ScriptObject& op, int32_t i)
    {
        if (i >= 0 && i < Outputs(m, op))
            Fire(Output(m, op, i));
    }

    // The variables of the links with a name, or of all links. The places are the variables' own: writing there changes them.
    std::vector<int32_t*> Bools(ScriptMachine& m, ScriptObject& op, const std::u16string* name);
    std::vector<int32_t*> Ints(ScriptMachine& m, ScriptObject& op, const std::u16string* name);
    std::vector<float*> Floats(ScriptMachine& m, ScriptObject& op, const std::u16string* name);
    std::vector<ScriptObject**> Objects(ScriptMachine& m, const EngineState& state, ScriptObject& op, const std::u16string* name);
    template <typename T> std::vector<T> Named(std::vector<T> (*list)(ScriptMachine&, ScriptObject&, const std::u16string*), ScriptMachine& m, ScriptObject& op, const std::u16string& name) { return list(m, op, &name); }

    ScriptObject* WorldInfo(const EngineState& state);
    std::vector<ScriptObject*> Players(ScriptMachine& m, const EngineState& state); // their controllers

    // What an action does that has nothing of its own: it calls a function in its targets.
    void CallTargets(ScriptMachine& m, const EngineState& state, ScriptObject& op);

    [[noreturn]] void Missing(ScriptMachine& m, ScriptObject& op);

    // sequence_steps.cpp: the kinds of steps by the original's functions, or Missing
    void ActivateStep(ScriptMachine& m, const EngineState& state, ScriptObject& op, uint32_t function);
    bool UpdateStep(ScriptMachine& m, const EngineState& state, ScriptObject& op, uint32_t function, float seconds);
    void DeactivateStep(ScriptMachine& m, ScriptObject& op, uint32_t function);
}
