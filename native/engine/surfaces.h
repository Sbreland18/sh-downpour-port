#pragma once
// What the title knows about the matter that things are made of (SHGame.SHSemanticMaterial2Manager).

#include "fields.h"

namespace Native
{
    void FindContact(ScriptMachine& m, ScriptObject* matter, bool slides, const Members& found); // 8277E3C0: from when on a blow or a slide shows and sounds, and how; an Actor.PhysEffectInfo
    void RegisterSurfaces(ScriptMachine& machine);
    ScriptObject* SurfaceOf(ScriptMachine& m, const EngineState& state, ScriptObject* matter); // 82BF5328: of an Engine.PhysicalMaterial, or the usual one
    // 82BF5420: what is known about a surface in one of the two worlds (SHSemanticMaterial2_Def_Standard), or about the usual one there. Null if nothing is.
    ScriptObject* KnownAbout(ScriptMachine& m, const EngineState& state, ScriptObject* surface, uint8_t world);
}
