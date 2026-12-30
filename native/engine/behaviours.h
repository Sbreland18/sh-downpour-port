#pragma once
// What a mind does while something lasts (SHGameAI.SHAIBehaviour): the player's moving, aiming and looking, commands that it keeps, and what hurts it.
// thinking.cpp has the ones that hold others.

#include "fields.h"

#include <optional>

namespace Native
{
    // Function 320 of one of these: how far it is then (an OurGameAI.AIThought's m_Status). Nothing if the behaviour is not one of these
    std::optional<uint8_t> BeginBehaving(ScriptMachine& m, EngineState& state, ScriptObject& behaviour);
    bool GoOnBehaving(ScriptMachine& m, EngineState& state, ScriptObject& behaviour); // function 328; false if it is not one of these
}
