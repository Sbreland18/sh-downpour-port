#pragma once
// Small steps of event graphs that few levels use: about the radio, the marks of the map, objectives, achievements, layers of input and people.

#include "fields.h"

#include <optional>

namespace Native
{
    bool ActivateSmallStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateSmallStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds); // whether it is done
}
