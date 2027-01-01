#pragma once
// What each kind of actor does when play begins for it: when its part of the level comes into the world, or when it is made.

#include "fields.h"

#include <span>

namespace Native
{
    void EnterVolumes(ScriptMachine& m, EngineState& state, ScriptObject& actor, std::span<ScriptObject* const> volumes); // function 476: those that it is in to begin with
    void BeforePlay(ScriptMachine& m, EngineState& state, ScriptObject& actor); // function 484
    void BeginComponent(ScriptMachine& m, EngineState& state, ScriptObject& component); // function 304 of a component, between these two
    void BeginPlay(ScriptMachine& m, EngineState& state, ScriptObject& actor);  // function 488
    void InitEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity); // function 900 of an SHGame.EntityBase: what it needs before it can be used

    void ShowGlass(ScriptMachine& m, EngineState& state, ScriptObject& glass);                  // 82B2FA28: an SHGame.BreakableGlass whole or broken, as it is now
    void StrikeGlass(ScriptMachine& m, EngineState& state, ScriptObject& glass, int32_t damage); // 82B2FC38

    // The part of functions 484 and 488 that all actors share: 825FC958, 825FC840
    void BeforeAnyPlay(ScriptMachine& m, EngineState& state, ScriptObject& actor);
    void BeginAnyPlay(ScriptMachine& m, EngineState& state, ScriptObject& actor);
}
