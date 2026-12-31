#pragma once
// Whom the engine's own controllers see, apart from what minds make of it.

#include "fields.h"

namespace Native
{
    // Function 936, 82545B90: whether somebody sees another. `may_miss`: the farther away they are, the more often they are not noticed at once.
    bool SeesPawn(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptObject* other, bool may_miss);

    // Function 940, 825462B0: whether nothing is in between. `quick`: every other time only the middle of it is looked at. `from`: null for the
    // eyes of whom the controller watches.
    bool SeesActor(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptObject* other, bool quick, const Vector* from);

    void ShowPawn(ScriptMachine& m, EngineState& state, ScriptObject& controller); // 82546AB0: all others hear that they see this one's body

    // Function 944, 82548358: somebody hears a noise if it is loud enough for them, and wants to know of it
    void HearNoise(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptObject& maker, float loudness, ScriptName kind);

    void RegisterSight(ScriptMachine& machine, EngineState& state);
}
