#pragma once
// Cloth that is a part of a mesh with bones: its corners move by themselves, except for those that the bones hold.

#include "fields.h"

namespace Native
{
    void BeginCloth(ScriptMachine& m, EngineState& state, ScriptObject& component); // 827961F0: if its mesh has one
    void EndCloth(ScriptMachine& m, EngineState& state, ScriptObject& component);   // 82796C50
    bool HasCloth(ScriptMachine& m, ScriptObject& component);

    void HoldCloth(ScriptMachine& m, EngineState& state, ScriptObject& component);                // 82792BC8: the corners that its bones hold are where these are
    void TickCloth(ScriptMachine& m, EngineState& state, ScriptObject& component, float seconds); // a part of 82709100
    void FreezeCloth(ScriptMachine& m, EngineState& state, ScriptObject& component, bool freeze); // 82798170
    void BlendCloth(ScriptMachine& m, ScriptObject& component);                                   // the end of 82708E08: how much of it is seen from this far
    // A part of 82795640: a push on the corner that a line meets, `speed` for how much faster that one gets.
    void PushCloth(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& push, const Vector& place, bool speed);
    void MeasureCloth(ScriptMachine& m, const EngineState& state, ScriptObject& component, MeshBounds& bounds); // 82797600

    void ShowCloths(ScriptMachine& m, EngineState& state); // ClothMeshPosData and ClothMeshNormalData of all, after the solid bodies have moved

    void RegisterCloths(ScriptMachine& machine, EngineState& state);
}
