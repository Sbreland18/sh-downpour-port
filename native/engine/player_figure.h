#pragma once
// The figure of a film that takes the player's place (SHGame.PlayerSkeletalMeshActor): while the film runs, the player's own mesh hangs on the
// figure and moves with its animations, and the player has a copy that nobody sees.

#include "fields.h"

namespace Native
{
    void EndFigure(ScriptMachine& m, EngineState& state, ScriptObject& figure, bool goes = false); // 82C73C50; the figure `goes` away itself
    void RegisterFigures(ScriptMachine& machine, EngineState& state);
}
