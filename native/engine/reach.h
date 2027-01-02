#pragma once
// What the player can use from where they stand (SHGame.SHInteractionManager): the things around are looked through in each frame, the
// best one is chosen, and the hints on the screen and the glow of things follow from that.

#include "fields.h"

namespace Native
{
    bool HasState(ScriptMachine& m, ScriptObject& body, uint32_t which); // one of the states of a person. Function 1296, 82C1A710

    Vector EyesOf(ScriptMachine& m, ScriptObject& body); // where a person sees from. Function 1476, 82C203A0; miners have their own, 82C27AA8

    // 825CC808: where the player's picture is seen from
    struct Viewpoint
    {
        Vector at;
        Rotator turn;
    };
    Viewpoint ViewpointOf(ScriptMachine& m, ScriptObject& controller);

    void BeginReach(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject* person); // 82B12AD0: whose reach it is
    void EndReach(ScriptMachine& m, EngineState& state, ScriptObject& reach);                         // 82B12C50: and nobody's any more
    void UpdateReach(ScriptMachine& m, EngineState& state, ScriptObject& reach); // 82B12EC8

    void SetReachState(ScriptMachine& m, EngineState& state, ScriptObject& reach, uint8_t to); // function 292, 82B12E10: 0 looks for things, 1 waits, 2 finds nothing

    std::vector<ScriptObject*> ThingsNear(ScriptMachine& m, ScriptObject& lists, const char16_t* which, const Vector& at, float distance); // 82B534D8: of an SHGame.ActorLists

    void UseChosen(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& rule); // function 300, 82B14070: the key for it was pressed

    void HintSettingsChanged(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& game); // 82B86970, function HandleConfigChanges

    // How hard the puzzles and the fights are, from 0 to 2: as the game has it or, if it leaves that open, as the settings have it.
    uint8_t AdventureDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& game); // function 972, 82B67528
    uint8_t GameDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& game);      // 82B67658
}
