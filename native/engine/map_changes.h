#pragma once
// The way from one map to the next. Either the whole world ends and another one is read (LoadMap), or only the lasting level of the world is exchanged, with
// the parts that belong to it (PrepareMapChange, CommitMapChange): so the game goes from chapter to chapter (chapters.h).

#include "fields.h"
#include "map_address.h"

#include <string>
#include <vector>

namespace Native
{
    // Function 420 of the engine: 82B647A0, 82A62310 and 825C2EB8. False if the map, or the chapter that its address names, is not there: `error` says so.
    bool LoadMap(ScriptMachine& m, EngineState& state, const MapAddress& address, std::u16string& error);

    std::u16string PresentMap(ScriptMachine& m, const EngineState& state); // 82A624A8: the package of the lasting level that is played

    void KeepAddress(const Members& place, const MapAddress& address); // 823B4878: in an Engine.Object.URL
    MapAddress AddressIn(const Members& place);                        // and out of one

    // 825C4F50: these levels are to take the place of the present ones, and are read meanwhile. The first is the lasting one. What goes wrong is in the engine's
    // PendingMapChangeFailureDescription.
    bool PrepareMapChange(ScriptMachine& m, EngineState& state, const std::vector<ScriptName>& levels);
    bool CommitMapChange(ScriptMachine& m, EngineState& state); // 825C5258: once they are there

    void WaitForLoading(EngineState& state); // 82317090: all that has been asked for

    // 826D5648 of an event graph and those inside it: the events for a level that begins
    struct Beginning
    {
        bool startup = false, beginning = false, loaded = false;
    };
    void TellGraph(ScriptMachine& m, EngineState& state, ScriptObject& graph, const Beginning& what);

    void RegisterMapChanges(ScriptMachine& machine, EngineState& state);
}
