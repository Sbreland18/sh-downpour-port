#pragma once
// People who appear while a level is played: what a new body, its things and the controller that thinks for it do when they begin
// (SHGame.SHPawn, SHGame.SHAIController), and the step of event graphs that makes them (SHGame.SeqAct_AIPawnFactory).

#include "fields.h"

#include <optional>

namespace Native
{
    bool MayAppear(ScriptMachine& m, ScriptObject& like);                       // of the people and controllers, those that MakeActor can make
    void CountNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& actor); // the end of function 388: 825413B8
    void PrepareNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& actor); // of 484: 82C19A38
    void WelcomeNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& actor); // of 488: 82C19AF8, 825477A0
    void LeaveWorld(ScriptMachine& m, EngineState& state, ScriptObject& actor);      // 416: 8267D3D8, 82547810: the world's lists of all people and controllers are without them
    // A mesh with bones begins when its actor does: function 304. Its tree and first pose, 827074A0; and once what hangs on it has begun too,
    // the stages of the tree, 82A97588, and what a person's mesh does, 82BAD950.
    void BeginBoneMesh(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    void BeginStages(ScriptMachine& m, EngineState& state, ScriptObject& mesh);

    void AskForNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& op); // the step is switched on: 82C72AC8
    ScriptObject* LoaderOf(ScriptMachine& m, EngineState& state);               // what loads people, if there is such a thing. 82B9ECC8
    bool BringNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& op);  // and goes on: 82C724C8; whether it is done
    std::u16string ModelOfKind(ScriptMachine& m, uint8_t kind);                  // 82B935C0: SHTypes.EPawnType as the path of what it looks like

    ScriptObject& EnemyRequest(ScriptMachine& m, EngineState& state, ScriptObject* enemy); // 82C076B8: for a mind, whom (an agent) its body fights
    void CountInFrame(ScriptMachine& m, EngineState& state, ScriptObject& person);         // 82CB7A98: not too many may appear in one frame

    ScriptObject* BringSaved(ScriptMachine& m, EngineState& state, ScriptObject& data); // 82C240B0: somebody whom a saved game tells of appears
    void LoadPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& data);           // SHPawn.Load, 82C13E00
    void SayThatThere(ScriptMachine& m, EngineState& state, ScriptObject& person, int32_t output); // 82C1F520: to everybody who waits for people to be there

    // Somebody is to go: monsters that live count as escaped, and the mind has one last turn. Of 82C13430 and 82C1AAC0.
    void DropMind(ScriptMachine& m, EngineState& state, ScriptObject& person);
    void SayThatLost(ScriptMachine& m, EngineState& state, ScriptObject& person); // 82C1F3B0: to everybody who waits for people whose level went away
    void SetAnchor(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* mark); // 8267DB80: the point of the level's paths where somebody is, or null
    // Function 308 of what loads people, 82B9ED80: asks for an object by its path, or for a whole package. `tell` hears of it with `about` and the
    // request's number, which this returns.
    int32_t AskForObject(ScriptMachine& m, EngineState& state, ScriptObject& loader, const std::u16string& path, const ScriptDelegate& tell, ScriptObject* about);
    void ForgetRequest(ScriptMachine& m, EngineState& state, int32_t number);                       // 82B9EF70: nobody wants to hear any more that something is loaded

    void RegisterNewcomers(ScriptMachine& machine, EngineState& state);
}
