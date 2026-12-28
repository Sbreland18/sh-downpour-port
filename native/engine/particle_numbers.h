#pragma once
// The numbers that particles are made from: fixed, random, along a curve, or set by a script for one effect.

#include "fields.h"

#include <initializer_list>

namespace Native
{
    // Engine.RawDistributionFloat and Engine.RawDistributionVector: what they give at `time`, for the effect `component`.
    float NumberAt(ScriptMachine& m, EngineState& state, const Members& raw, float time, ScriptObject* component);  // 823027D8
    Vector VectorAt(ScriptMachine& m, EngineState& state, const Members& raw, float time, ScriptObject* component); // 82302940

    // Which of `classes` an object is of, itself and not a parent; -1 for none. Classes are only compared once.
    int KindAmong(ScriptMachine& m, EngineState& state, ScriptObject& o, std::initializer_list<const char16_t*> classes);
}
