#pragma once
// The services of a character's own mind (OurGameAI.AIService): each has a turn before the brain and one after it. They carry out what scripts want
// of the character, look around, pass on requests and find ways.

#include "fields.h"

namespace Native
{
    // Functions 328 and 332 of a service of a character's mind; false for services of other minds.
    bool TickServiceOfMind(ScriptMachine& m, EngineState& state, ScriptObject& service, bool late);

    // What becomes of the player's inputs that wait (m_InputRequestsBuffered), when the command of the one at `at` begins or is over. 82CB70C0
    void ClearUpBehind(ScriptMachine& m, ScriptObject& service, int32_t at, uint8_t how, bool with_it);

    // Functions 344 and 348 of an agent, 82CBB180 and 82CBB220: whether somebody may look at it, or aim at it
    bool IsInteresting(ScriptMachine& m, ScriptObject& agent, bool to_aim_at);
}
