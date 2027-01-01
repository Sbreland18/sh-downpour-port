#pragma once
// The light that falls on actors that move: a light environment gathers it around one, and makes a few simple lights of it.

#include "fields.h"

namespace Native
{
    // Lights in the world (functions 292 and 300 of a light: 823FB518, 823FBBD0).
    void EnterLight(ScriptMachine& m, EngineState& state, ScriptObject& light);
    void RenewCopiedLight(ScriptMachine& m, const EngineState& state, ScriptObject& light); // 823FB1A8: after it was copied from another
    void LeaveLight(ScriptMachine& m, EngineState& state, ScriptObject& light);
    void PlaceLight(ScriptMachine& m, ScriptObject& light, const Matrix& parent); // function 288
    void TurnLight(ScriptMachine& m, ScriptObject& light);                        // function 392: a light with a place of its own, before it enters or moves
    void MoveLight(ScriptMachine& m, EngineState& state, ScriptObject& light);    // function 296
    // Whether a component stops this light. 823F9948
    bool LightReaches(ScriptMachine& m, const EngineState& state, ScriptObject& light, ScriptObject& component);

    ScriptObject& SurroundingsOf(ScriptMachine& m, const EngineState& state); // 82766A70: the Engine.WorldInfo of the level whose surroundings count, which another may bring along

    bool IsStill(ScriptMachine& m, ScriptObject& light);  // 823F9D48: it never changes at all
    bool IsStored(ScriptMachine& m, ScriptObject& light); // 823F9C80: what it does to things that don't move is stored with these
    // Whether the picture knows it at all. All that some lights do is stored with the walls. 82824E48
    bool IsInPicture(ScriptMachine& m, ScriptObject& light);

    void Widen(Box& box, float& radius, const Box& more, float its); // 823D44C8: so that both hold something else, too
    bool SharesChannels(ScriptMachine& m, ScriptObject& light, ScriptObject& component); // whether they take part in the same light. A part of 823F9948

    float LightOf(uint8_t stored); // of a stored colour's red, green or blue: 256 numbers at 83736DD8, the power 2.2

    // Light environments in the world (823E27B8, 823E2958, 823E29E8), and as time passes (function 308, 823E2768).
    void EnterSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment);
    void MoveSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment);
    void LeaveSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment);
    void RelightNew(ScriptMachine& m, EngineState& state); // 823E2D90: a few of those that came work everything out once more
    void TickSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment, float seconds);

    void SwitchLight(ScriptMachine& m, EngineState& state, ScriptObject& environment, bool on); // 823FC1C0

    // All of it worked out anew. 823DEB58
    void RenewSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment, Surroundings& s);
    // The lights made from it, if they are not as good as the last ones. 823DF2D8
    void MakeLights(ScriptMachine& m, EngineState& state, ScriptObject& environment, Surroundings& s, ScriptObject* strongest, float factor, bool anyway);
    // Of the light that is stored for the air around a point, and how much of that there is. 82448920
    ColourWaves StoredLightAt(ScriptMachine& m, const EngineState& state, const StoredLight& stored, const Vector& at, bool for_people, float& weight);
}
