#pragma once
// Which animations for things the player has ready: SHGame.PlayerAnimCache. A thing in the bag or in the hand holds the sets that it needs, and
// some time after the last one that needs a set is gone, so is the set.

#include "fields.h"

#include <string>

namespace Native
{
    // 82BF5AD0: something that needs a thing's animations; `priority` says how soon they are wanted.
    void HoldAnimations(ScriptMachine& m, EngineState& state, const std::u16string& item, uint8_t priority);
    void LetGoOfAnimations(ScriptMachine& m, EngineState& state, const std::u16string& item); // 82BF5C38
    void RenewAnimations(ScriptMachine& m, EngineState& state); // 82BF55A8: a new map. All is forgotten; what things need that name their set is held from now on
    void TickAnimations(ScriptMachine& m, EngineState& state, float seconds); // 82BF5780: what nobody needs any more goes, and the next set is loaded
    void FindAnimations(ScriptMachine& m, EngineState& state); // 82BF5FA0: all that things wait for, now. Those that are not loaded still come later.
}
