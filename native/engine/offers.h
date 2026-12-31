#pragma once
// What the things of a level let somebody do with them (SHGame.SHInteractionInterface): each says in which ways it can be used by whoever
// stands there now. The numbers are those of the interface's functions in the original.

#include "fields.h"

#include <optional>
#include <vector>

namespace Native
{
    bool CanBeUsed(ScriptMachine& m, ScriptObject& what); // whether it has the interface at all

    // 20: adds the ways in which somebody can use something now
    void OffersOf(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found);

    // 8: whether somebody could ever use something in one of these ways, wherever they are
    bool MayOffer(ScriptMachine& m, ScriptObject& what, uint8_t way, ScriptObject* who);

    // 82B11378: one of these ways, by its number. `places`: an SHGame.SHInteractionExecDesc, where to begin; `data`: more about it
    ScriptObject& MakeOffer(ScriptMachine& m, EngineState& state, uint8_t what, ScriptObject& who, ScriptObject& target, uint8_t execution = 2, uint8_t type = 0, ScriptObject* places = nullptr, ScriptObject* data = nullptr);

    // What somebody does with an action of its own kind at an SHGame.ActionPoint2. The original keeps a pointer into the list of such a part
    // (82B255D8); here the variable m_Data of an SHGame.SHInteractionData_CustomAction holds which part of the place and which of its users.
    Members UserOfPlace(ScriptMachine& m, ScriptObject& place, int32_t number);
    int32_t NumberOfUser(int32_t part, int32_t user);

    // How somebody walks along an SHGame.ActionPoint2_Trajectory, if they can. The original's loop goes through the list of m_UserData without
    // ever leaving its first element (82BA3450, 82BA39B8, 82B25E8C), so only that one counts.
    std::optional<Members> WalkerOf(ScriptMachine& m, ScriptObject& way, ScriptObject& who);

    void BeginChoice(ScriptMachine& m, ScriptObject& what); // 36: the player would use it now
    void EndChoice(ScriptMachine& m, ScriptObject& what);   // 40
    bool GlowsWhenChosen(ScriptMachine& m, ScriptObject& what); // 44
    bool CanBegin(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject* who); // 12, of an SHGame.ActionPoint2: 82B1C9A0, whether there is somewhere for somebody to begin
    ScriptObject* PlacesToBegin(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject* who); // the same function: where that is (an SHGame.SHInteractionExecDesc), or null
    ScriptObject* DataOfItem(ScriptMachine& m, EngineState& state, ScriptObject& part, ScriptObject& who);     // 82B268D0: what somebody does at a place after they have used something out of the bag
    ScriptObject* UseOf(ScriptMachine& m, ScriptObject& what); // 16: how it is used now, or null
    bool GlowsNearby(ScriptMachine& m, ScriptObject& what);     // 48
}
