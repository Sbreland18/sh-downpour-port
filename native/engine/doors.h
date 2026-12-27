#pragma once
// Doors (SHGame.Door): how they are opened, closed, locked and looked through, and what the player's map shows of them.

#include "fields.h"

namespace Native
{
    void SwitchDoors(ScriptMachine& m, EngineState& state, ScriptObject& op); // 82BFDFA0: the step SeqAct_Door

    // 82B28BD0: one that nobody is at closes after a while, and one that somebody looks through squeaks
    void TickDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, float seconds);
    bool IsDoorOpen(ScriptMachine& m, ScriptObject& door); // 82B28F50

    // 82B2BEB0: which picture the map has for a door: 0 nothing known, 1 not open, 2 open, 3 locked, 4 no way through
    int32_t PictureOfDoor(ScriptMachine& m, EngineState& state, ScriptObject& door, bool even_not_used);
    Vector IconOfDoor(ScriptMachine& m, const EngineState& state, ScriptObject& door); // 82B29CE8

    // 82B2A7B8: where its middle is, for whoever wants to use it
    Vector MiddleOfDoor(ScriptMachine& m, const EngineState& state, ScriptObject& door);
    bool DoorOpensToMin(ScriptMachine& m, ScriptObject& door, ScriptObject* person);                           // 82B27AA8: whether to the side away from somebody
    bool IsAtDoorHandle(ScriptMachine& m, const EngineState& state, ScriptObject& door, const Vector& who);    // 82B29F00: near enough to it to close the door
    uint8_t SideToCloseDoor(ScriptMachine& m, ScriptObject& door, ScriptObject* person);                       // 82B2A6A8, of ECloseDefinition

    void RegisterDoors(ScriptMachine& machine, EngineState& state);
}
