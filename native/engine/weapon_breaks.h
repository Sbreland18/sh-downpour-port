#pragma once
// How a weapon wears off and breaks: its parts fly off, things drop out of it, and a broken one takes its place.

#include "fields.h"

#include <initializer_list>
#include <vector>

namespace Native
{
    struct Wear // what a weapon goes through
    {
        float amount = 0.0f;
        Vector way;  // away from what it met
        Vector push; // for what flies off
    };
    struct Broken // what is left of it
    {
        ScriptObject* weapon = nullptr;    // the thing that it is now, if there is something left to fight with
        std::vector<ScriptObject*> pickups; // what dropped out of it
        Vector at;
        Rotator turned;
        ScriptObject* model = nullptr;     // what the hand holds until the person has another grip
    };
    // 82B00890: true if it breaks.
    bool WearWeapon(ScriptMachine& m, EngineState& state, ScriptObject& weapon, const Wear& wear, Broken& left);

    void BreakThrown(ScriptMachine& m, EngineState& state, ScriptObject& pickup, float amount, const Vector& way, std::vector<ScriptObject*>* out = nullptr); // 82C34430: a pickup that was thrown has met something. `out` gets what came out of it

    bool IsWhole(ScriptMachine& m, ScriptObject& definition); // 82AFD088: all is known that a thing for the bag needs
    bool FitsTogether(ScriptMachine& m, ScriptObject& spec);  // 82AFD490: what is known about a weapon makes sense

    // Things for the bag and the level. Null if what is known about one is not enough.
    ScriptObject* MakeThing(ScriptMachine& m, EngineState& state, DefinitionId cls, ScriptObject* creater, ScriptObject* definition); // 82AFFAC0, with its shape
    ScriptObject* MakeWeapon(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject* definition, ScriptObject* spec, const ScriptObject* cls = nullptr); // 82AFB810. `cls`: an SHInventory_Weapon if null
    ScriptObject* MakeCartridges(ScriptMachine& m, EngineState& state, ScriptObject* definition, ScriptObject* kind, ScriptObject* creater = nullptr); // 82AFAF70: as many as there are in a box
    ScriptObject* MakeGadget(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject* definition, const ScriptObject* cls); // 82AFB0C0
    ScriptObject* MakeMedicine(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject* definition, ScriptObject* kit);      // 82AFB3E8: null if it does nothing
    void LitBy(ScriptMachine& m, ScriptObject& mesh, std::initializer_list<const char16_t*> channels); // which lamps shine on it, by their names in LightingChannels
    ScriptObject& ShowThing(ScriptMachine& m, EngineState& state, ScriptObject& shape, ScriptObject* outer);                                   // 82AFF950: a mesh for it, with materials of its own

    // Small things that only fall. SHGame.SHSimplePhysObject.SimplePhysObjectInitData:
    struct PieceStart
    {
        Vector at;
        Rotator turned;
        uint8_t channel = 0;
        Vector velocity, spin;
        float life = 30.0f, moves = 30.0f, fast = 1.0f;
        bool effects = true;
    };
    ScriptObject* MakePiece(ScriptMachine& m, EngineState& state); // 82B0C270
    void SetUpPiece(ScriptMachine& m, EngineState& state, ScriptObject& piece, const PieceStart& start, ScriptObject* shape, ScriptObject* bodies); // 82C3DCB8

    void CountForPlayer(ScriptMachine& m, EngineState& state, ScriptObject* person, const char16_t* what); // 82AFB930
}
