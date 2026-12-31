#pragma once
// How a character finds a way through a level: along the points that its maker has put there (Engine.NavigationPoint) and the ways between them
// (Engine.ReachSpec). The title has a search of its own (SHGameAI.AIPathFindingAlgorithmAStar). A plan can set its rules: which points somebody
// may use, when a search is over, and what makes a way long.

#include "fields.h"

namespace Native
{
    // Goes on with a request for a way, for the service that has it. It may take several frames: then the request still waits. 82CFA7A0
    void FindWay(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request);
}
