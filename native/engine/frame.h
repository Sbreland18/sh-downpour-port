#pragma once
// A frame of the world (8260B890): the actors have their turns in five groups, each followed by its components, and
// what moved is renewed.

#include "components.h"

namespace Native
{
    // Engine.Object.ETickingGroup
    enum class TickTurn : uint8_t
    {
        Before,      // the solid bodies move
        During,
        AfterBodies,
        AfterUpdate, // of the components
        Effects,
    };

    // The turn of an actor's components (8260A908). Those of a later group than the world's are put down in `later`, if it is given.
    void TickComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds, std::array<EngineState::Later, 4>* later);
    void TickComponent(ScriptMachine& m, EngineState& state, ScriptObject& component, float seconds); // function 308

    // A frame begins: nobody waits for a later group. 82605FC0
    void BeginFrame(EngineState& state);
    // All actors and components of a group; then TickNewActors. 826152E0, 826154D0, 826156C8, 826158C0, 82615AB8
    void TickGroup(ScriptMachine& m, EngineState& state, TickTurn turn, float seconds);
    void TickNewActors(ScriptMachine& m, EngineState& state, float seconds); // 8260AAE0, 8260AC18: those that they made
    // Every actor's components are where it is now, after the bodies have moved. 8260C330
    void RenewComponents(ScriptMachine& m, EngineState& state);
    // It ends: those without time leave the lists. 8260C7F4
    void EndFrame(EngineState& state);
}
