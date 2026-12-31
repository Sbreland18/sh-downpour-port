#pragma once
// What the feet of characters do to the ground: a mark, dust or water, and a sound that fits what they step on, or have stepped on just before
// (SHGame.SHPawnFootStepsManager with an SHGame.SHPawnFootStepsData for each kind of character).

#include "fields.h"

namespace Native
{
    void HearNoteOfFeet(ScriptMachine& m, EngineState& state, ScriptObject& note, ScriptObject& node); // SHPawnMovementAnimNotify, 82C29238: a foot comes down in an animation
    void BeginWetSteps(ScriptMachine& m, ScriptObject& manager, ScriptObject& person, ScriptObject& kit); // 82C36C68 in 82C2E028: the feet of somebody who gets wet
}
