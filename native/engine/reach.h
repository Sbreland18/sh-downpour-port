#pragma once
// What the player can use from where they stand (SHGame.SHInteractionManager): the things around are looked through in each frame, the
// best one is chosen, and the hints on the screen and the glow of things follow from that.

#include "fields.h"

namespace Native
{
    // 825CC808: where the player's picture is seen from
    struct Viewpoint
    {
        Vector at;
        Rotator turn;
    };
    Viewpoint ViewpointOf(ScriptMachine& m, ScriptObject& controller);

    void UpdateReach(ScriptMachine& m, EngineState& state, ScriptObject& reach); // 82B12EC8

    // 82A5A508: a whole number among the settings of whoever plays first; -1 if there is none
    int32_t PlayerSetting(ScriptMachine& m, EngineState& state, int32_t which);
    // How hard the puzzles and the fights are, from 0 to 2: as the game has it or, if it leaves that open, as the settings have it.
    uint8_t AdventureDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& game); // function 972, 82B67528
    uint8_t GameDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& game);      // 82B67658
}
