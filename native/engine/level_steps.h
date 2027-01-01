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

    // game_steps.cpp: more of them, about pictures over the screen, what people carry, and values that outlast a level
    bool ActivateGameStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);

    // scene_steps.cpp: those about people and what is around them
    bool ActivateSceneStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    std::optional<bool> UpdateSceneStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
    bool DeactivateSceneStep(ScriptMachine& m, ScriptObject& op, uint32_t function);

    // Whether something is close enough and in front of somebody: closer than one distance within one angle, or than another within another
    struct LookRange
    {
        float near_by, angle_near_by, further, angle_further, height;
    };
    bool IsInRange(const LookRange& range, const Vector& what, const Vector& eye, const Vector& ahead, bool flat); // 82B145A0; `flat`: 82B14398

    ScriptObject* Subsystem(ScriptMachine& m, const EngineState& state, const char16_t* kind); // 8293BA98: a part of the engine, or null
    bool IsInMainMenu(ScriptMachine& m, const EngineState& state); // 82ABD938: the map is that of the main menu
    ScriptObject* FirstPlayer(ScriptMachine& m, EngineState& state);                    // 82ADA550: the controller, if it is of this game's kind

    void PlayMusic(ScriptMachine& m, EngineState& state, const Members& track); // 8276AB38: an Engine.MusicTrackDataStructures.MusicTrackStruct, instead of what plays
    void TellFriends(ScriptMachine& m, EngineState& state, ScriptObject& presence);     // 82B9D930: what the player does, by a SHGame.RichPresenceManager

    // material_values.cpp: a value that a material instance has of its own, and the scripts' functions for them
    std::optional<float> MaterialNumber(ScriptMachine& m, ScriptObject& material, ScriptName name);                       // function 304: its own, or that of what it was made from
    void SetMaterialNumber(ScriptMachine& m, ScriptObject& material, ScriptName name, float value);                        // 824224B8
    void SetMaterialColour(ScriptMachine& m, ScriptObject& material, ScriptName name, const std::array<float, 4>& value);  // 82422398
    void SetMaterialTexture(ScriptMachine& m, ScriptObject& material, ScriptName name, ScriptObject* value);               // 82422580
    void RegisterMaterials(ScriptMachine& machine);

    // entities.cpp: the game's own things in a level, which can be on or off (SHGame.EntityBase), and the lists of those that a
    // person may use, hear or find.
    void EnableEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity);  // 82B82350
    void DisableEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity); // 82B2C5A0
    void LeaveEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity); // function 904 of an SHGame.EntityBase: it goes
    void EnterInteractions(ScriptMachine& m, EngineState& state, ScriptObject& entity); // into the list of what a person may use
    void SwitchTrigger(ScriptMachine& m, EngineState& state, ScriptObject& area, bool on); // 82C3D098, 82C3D130: an SHGame.SHTriggerVolume
    void RegisterEntities(ScriptMachine& machine, EngineState& state);
}
