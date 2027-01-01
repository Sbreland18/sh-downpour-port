#pragma once
// What a character wants to do depends on conditions: an enemy is close, they are hurt, the player runs. A condition (OurGameAI.AIState)
// and a wish (OurGameAI.AIDesire) are things of a brain: they belong to a mind, which knows the services that they ask.

#include "fields.h"

#include <vector>

namespace Native
{
    // Functions 320 and 328 of a wish or condition; false for other things
    bool BeginJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought);
    bool GoOnJudging(ScriptMachine& m, EngineState& state, ScriptObject& thought);

    // Whether a condition is as it is asked for: true, or false if it is negated. Function 336, 82A7B7A0
    bool HoldsAsWanted(ScriptMachine& m, EngineState& state, ScriptObject& condition);

    bool IsOfKind(ScriptMachine& m, EngineState& state, ScriptObject& kind, ScriptObject* who); // whether an actor is of a kind (SHGameAI.AIActorTypeBase). 82CAEAD0
    float TurnToAgent(ScriptMachine& m, const Vector& from, const Vector& ahead, ScriptObject& agent); // 82CB21E0: how far one has to turn to somebody, from 0 to a whole circle
    Vector PlaceOf(ScriptMachine& m, ScriptObject& agent);                                        // where an agent is. Its function 316

    bool CoversPlace(ScriptMachine& m, EngineState& state, ScriptObject& shape, const Vector& middle, const Vector& place); // function 308 of what a sphere of influence covers

    Vector WhereLooks(ScriptMachine& m, ScriptObject& agent);                                     // its function 328
    Vector HowMoves(ScriptMachine& m, ScriptObject& agent);                                       // its function 332: how fast, and where to

    bool Compares(float a, uint8_t how, float b); // by an operation of the plans (m_Operation). 82D03BC0
    bool Toss(ScriptMachine& m, const Members& chance); // an SHGameAI.SHAIUtilities.SRandomBoolValue. 82C75798
    // The spheres of influence of a kind in one of an agent's lists. 82CBBDF8, 82CBBEB0, 82CBBF68
    std::vector<ScriptObject*> SpheresIn(ScriptMachine& m, ScriptObject& agent, const char16_t* list, ScriptObject* cls);
    // The place that somebody of a group is to have around their enemy: outside of them along the way, or where that way ends. 82CB7308
    Vector PlaceInGroup(ScriptMachine& m, EngineState& state, const Vector& here, const Vector& enemy, const Vector& way, float near, float most);

    // Function 296 of an SHGameAI.SHAIPlayerInputID: the last of the player's inputs that it means, or -1. `part` belongs to the mind
    int32_t InputMeant(ScriptMachine& m, EngineState& state, ScriptObject& id, const ScriptArray& inputs, ScriptObject& part);
    // What somebody has of a kind (or of all kinds): on the first point of their body, in a holster, hidden, or anywhere; the last one first. 82CBC230
    std::vector<ScriptObject*> ThingsHeld(ScriptMachine& m, EngineState& state, ScriptObject& agent, uint8_t where, ScriptObject* kind);

    bool IsWanted(ScriptMachine& m, ScriptObject& wish);                   // whether function 348 is more than nothing
    void DoWanted(ScriptMachine& m, EngineState& state, ScriptObject& wish); // its behaviour has its turn. Function 340
    bool IsDone(ScriptMachine& m, ScriptObject& wish);                       // whether that behaviour goes on. Function 336
    void GiveUpWish(ScriptMachine& m, EngineState& state, ScriptObject& wish); // it ends. Function 344

    // SHGameAI.SeqAct_AllMonstersCommand and SHGame.SeqEvent_PawnAIState. 82CDF4C0, 82C02208 (whether it is over)
    void CommandAll(ScriptMachine& m, EngineState& state, ScriptObject& op);
    bool WatchMind(ScriptMachine& m, EngineState& state, ScriptObject& op);
}
