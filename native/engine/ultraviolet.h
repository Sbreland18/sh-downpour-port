#pragma once
// Invisible light (SHGame.SHUVLightComponent) and what it brings out: marks (SHGame.SHUVLightActor) and materials in volumes.

#include "fields.h"

namespace Native
{
    void ShowMarks(ScriptMachine& m, ScriptObject& marks, float strength);       // function 888 of the marks, 82C32AD8: how strongly they can be seen
    void LightMaterials(ScriptMachine& m, ScriptObject& volume, float strength); // function 920 of an SHGame.SHUVMaterialModifyingVolume, 82C3E530
    void SwitchUltraviolet(ScriptMachine& m, EngineState& state, ScriptObject& light, bool on); // 82C4C550, 82C4C560
    void MoveUltraviolet(ScriptMachine& m, EngineState& state, ScriptObject& light); // the rest of its function 288, 82C4C3B8: it learns what the level has for it
}
