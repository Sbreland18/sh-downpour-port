#pragma once
// Moving someone to another place at once, with what they carry and what sees or draws them.

#include "fields.h"

namespace Native
{
    void TeleportActors(ScriptMachine& m, EngineState& state, ScriptObject& op); // the step SHGame.SeqAct_SHTeleport: 82C0F290
}
