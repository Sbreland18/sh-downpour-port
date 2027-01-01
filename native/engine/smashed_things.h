// Things that the player breaks in steps (SHGame.SmashableActor): each step plays a part of an animation.

#pragma once

#include "fields.h"

namespace Native
{
    void Smash(ScriptMachine& m, EngineState& state, ScriptObject& actor, int32_t damage, ScriptObject* attacker); // function 944, 82B18280: a blow of somebody, or of nobody
    void HearNoteOfSmashed(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& node);         // function 920, 82B187B8: a part of the animation is over
    void ShowSmashed(ScriptMachine& m, EngineState& state, ScriptObject& actor);                                   // function 948, 82B184B8: only its pieces are left
    void SmashAsSaved(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& data);              // function 952, 82B18610
    void TickSmashable(ScriptMachine& m, EngineState& state, ScriptObject& actor);                                 // 82B181F0
}
