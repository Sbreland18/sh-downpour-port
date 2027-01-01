#pragma once
// What the three files about commands of a mind (mind_deeds.cpp, mind_deeds_others.cpp, mind_deeds_monsters.cpp) share: actions of a person (OurGameFramework.PawnAction) and how they are made.

#include "mind_parts.h"
#include "offers.h"

namespace Native::Deeds
{
    constexpr float kTiny = 0x1.5798eep-27f;

    ScriptObject& Make(ScriptMachine& m, EngineState& state, const char16_t* cls, ScriptObject* outer = nullptr); // a new one that asks for nothing yet
    ScriptObject& ChangeStyle(ScriptMachine& m, EngineState& state, const char16_t* style);                       // of walking

    ScriptObject* Person(ScriptMachine& m, ScriptObject* o);
    ScriptObject* WeaponInHand(ScriptMachine& m, ScriptObject& person);
    ScriptObject& KindOf(ScriptMachine& m, ScriptObject& weapon); // an SHGame.SHInventoryDef_Weapon

    Vector ToWhere(ScriptMachine& m, ScriptObject& service, ScriptObject& target); // from the body to an agent
    Vector UnitTo(const Vector& from, const Vector& to);

    ScriptObject* Strike(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& way, const Vector& place); // 82BA25C8; null without anything to strike with
    ScriptObject& Shoot(ScriptMachine& m, EngineState& state, const Vector& way, const Vector& place);                        // 82BA2538
    ScriptObject& Throw(ScriptMachine& m, EngineState& state, const Vector& way, const Vector& place, const Vector& velocity, float after); // 82BA26D8

    // An action that makes use of an offer (offers.h) and begins at the first of its places: 82D06D80 and its like
    ScriptObject& ToDo(ScriptMachine& m, EngineState& state, const char16_t* cls, ScriptObject& offer);
    ScriptObject* LeaveTrajectory(ScriptMachine& m, EngineState& state, ScriptObject& person, bool at_end); // 82BA38A0

    ScriptObject& UseOfPlace(ScriptMachine& m, EngineState& state, ScriptObject& offer); // 82B1F0B0

    // Function 356, 82CEA870 and 82CE51E8: to make use of an offer. `mind`: that of the service of the body
    ScriptObject* Offered(ScriptMachine& m, EngineState& state, const Minds::Mind& mind, ScriptObject& command, ScriptObject& offer);

    ScriptObject* DeedForAnybody(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& command); // 82CE2950
    // Whether the service is that of a monster with attacks of its own; then `action` is what it does, which may be nothing.
    bool MonstersOwn(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& command, ScriptObject*& action);
}
