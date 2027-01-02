#pragma once
// Moving someone to another place at once, with what they carry and what sees or draws them.

#include "fields.h"

namespace Native
{
    void PutAt(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& place); // 82B360A0, whatever is there
    void TurnAtOnce(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Rotator& to); // 82B35FC8
    // 82BC3780: where the ground is under a person who comes to a place, from 50 above it to `down` below; the place itself if there is none.
    Vector OnGround(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& place, float down);
    void MeshTeleported(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const Vector& by, bool stops); // function 732 of a character's mesh: 82BAE7C8
    // 82C0F928: `halt`: it no longer moves; `volume`: what lies in it comes along
    void Teleport(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& place, const Rotator& turned, bool halt, bool stops, ScriptObject* volume);
    void TeleportActors(ScriptMachine& m, EngineState& state, ScriptObject& op); // the step SHGame.SeqAct_SHTeleport: 82C0F290
}
