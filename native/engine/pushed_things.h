#pragma once
// Heavy things that a person pushes and pulls about (SHGame.PushableObject): a joint to the world drives their solid body, and who holds them goes along.

#include "fields.h"

namespace Native
{
    void TakeHold(ScriptMachine& m, EngineState& state, ScriptObject& object, ScriptObject& person); // 82B31260
    void LetGo(ScriptMachine& m, EngineState& state, ScriptObject& object, ScriptObject& person);    // 82B31A00

    void FindHolds(ScriptMachine& m, EngineState& state, ScriptObject& object);  // 82B30378: the places at which it can be taken hold of
    void PlaceHolds(ScriptMachine& m, EngineState& state, ScriptObject& object); // 82B30560: where they are on its mesh now

    void HearPushing(ScriptMachine& m, EngineState& state, ScriptObject& object, bool turns); // 82B30F30: it begins to scrape or roll over the floor
    void HushPushing(ScriptMachine& m, EngineState& state, ScriptObject& object);             // 82B30FB0
    Vector SpeedOfPushed(ScriptMachine& m, EngineState& state, ScriptObject& object);         // of its body, or its own if it has none

    void TickPushed(ScriptMachine& m, EngineState& state, ScriptObject& object, float seconds); // function 908, 82B30618
    // The beginning of function 296 of a SHGame.PushableObjectSkelComp, 82B32208: before it moves as any other mesh, its owner and who holds that go where the body is.
    void FollowPushedBody(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    // 82B18558: out of the list of what can be used (entities.cpp)
    void LeaveInteractions(ScriptMachine& m, EngineState& state, ScriptObject& entity);
}
