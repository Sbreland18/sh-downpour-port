#pragma once
// Moving someone to another place at once, with what they carry and what sees or draws them.

#include "fields.h"

namespace Native
{
    void PutAt(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& place); // 82B360A0, whatever is there
    void TeleportActors(ScriptMachine& m, EngineState& state, ScriptObject& op); // the step SHGame.SeqAct_SHTeleport: 82C0F290
}
