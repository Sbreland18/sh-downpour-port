#pragma once
// A mind of one's own. What a character thinks with is a tree of objects: services, layers, behaviours, wishes, conditions and actions. Its plan
// was drawn in the game's editor, and each box of it (OurGameAI.AIEditorEnvelope) holds the pattern of one object. When a character appears, the
// plan is copied into a mind (OurGameAI.AIBrainWrapper), all parts learn whose they are, and the mind begins.

#include "fields.h"

namespace Native
{
    // The mind of a person after their plan, or null if they have none or it does not fit together. 82C19E80
    ScriptObject* BuildMind(ScriptMachine& m, EngineState& state, ScriptObject& person);
    ScriptObject* BuildPlan(ScriptMachine& m, EngineState& state, ScriptObject& plan);            // the same after any plan (OurGameAI.AIBrainWrapper)
    ScriptObject* BuildPart(ScriptMachine& m, EngineState& state, ScriptObject& resource);        // or only a part, which something else keeps (OurGameAI.AISingleMonsterResource)
    void InitMind(ScriptMachine& m, ScriptObject& mind, ScriptObject* bridge);                    // function 296, 82A75B48: its parts learn whose they are
    void StartMind(ScriptMachine& m, EngineState& state, ScriptObject& mind);                     // function 300, 82A75C48

    // A part and all below it belong to a mind from now on, and wait to begin. Functions 308 and 344; `holder`: the wish that asks a condition
    void JoinMind(ScriptMachine& m, ScriptObject& part, ScriptObject* mind, ScriptObject* holder = nullptr);

    // Function 320 of layers, services and behaviours with wishes; false for other things
    bool BeginPart(ScriptMachine& m, EngineState& state, ScriptObject& part);

    // Whether a condition, or a kind of person or thing that it asks for, has all that it needs. Functions 340 and 324
    bool IsComplete(ScriptMachine& m, ScriptObject& part);

    // What a memory (SHGameAI.SHAIServiceMemoryBase) keeps under a name, and changing it: null forgets it. 823408E8, 82CA1AD8; and forgetting everything, 82CF5D58
    ScriptObject* KeptInMind(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptName name);
    void KeepInMind(ScriptMachine& m, EngineState& state, ScriptObject& memory, ScriptName name, ScriptObject* what);
    void ForgetAll(ScriptMachine& m, EngineState& state, ScriptObject& memory);

    void RegisterMinds(ScriptMachine& machine, EngineState& state);
}
