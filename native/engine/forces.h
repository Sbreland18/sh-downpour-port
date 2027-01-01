#pragma once
// What pushes the solid bodies around a place: actors that do so all the time (Engine.RB_RadialForceActor, RB_CylindricalForceActor), and
// a sudden push (PrimitiveComponent.AddRadialImpulse, Engine.RB_RadialImpulseComponent).

#include "fields.h"

namespace Native
{
    void PushAround(ScriptMachine& m, EngineState& state, ScriptObject& actor);                        // the end of 82775EE8 and of 82776920: in every turn
    void FireImpulse(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& at); // function 632: 8279A068
    // Function 416, 8278F178, 8278F050, 82795958. `weaker`: the farther away, the weaker. `speed`: how much faster it gets, however heavy it is.
    void PushFrom(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& from, float radius, float strength, bool weaker, bool speed);
    void RegisterForces(ScriptMachine& machine, EngineState& state);
}
