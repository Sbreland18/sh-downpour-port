#pragma once
// More kinds of steps in the levels' event graphs. Each function says whether it knows the step: by the original's function that
// its class has for being switched on, for going on, or for its end.

#include "fields.h"

#include <optional>

namespace Native
{
    // value_steps.cpp: those that work with the graph's own values. Numbers, vectors, switches, lists, and where things are.
    bool ActivateValueStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateValueStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds); // whether it is done
    bool DeactivateValueStep(ScriptMachine& m, ScriptObject& op, uint32_t function);

    // level_steps.cpp: those that change something in the game
    bool ActivateLevelStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateLevelStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
    bool DeactivateLevelStep(ScriptMachine& m, ScriptObject& op, uint32_t function);

    // scene_steps.cpp: those about people and what is around them
    bool ActivateSceneStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateSceneStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
    bool DeactivateSceneStep(ScriptMachine& m, ScriptObject& op, uint32_t function);

    // material_values.cpp: a value that a material instance has of its own, and the scripts' functions for them
    void SetMaterialNumber(ScriptMachine& m, ScriptObject& material, ScriptName name, float value);                        // 824224B8
    void SetMaterialColour(ScriptMachine& m, ScriptObject& material, ScriptName name, const std::array<float, 4>& value);  // 82422398
    void SetMaterialTexture(ScriptMachine& m, ScriptObject& material, ScriptName name, ScriptObject* value);               // 82422580
    void RegisterMaterials(ScriptMachine& machine);

    // entities.cpp: the game's own things in a level, which can be on or off (SHGame.EntityBase), and the lists of those that a
    // person may use, hear or find.
    void EnableEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity);  // 82B82350
    void DisableEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity); // 82B2C5A0
    void RegisterEntities(ScriptMachine& machine, EngineState& state);
}
