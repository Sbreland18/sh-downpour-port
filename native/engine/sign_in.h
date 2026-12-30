#pragma once
#include "engine.h"

namespace Native
{
    // Who plays: SHGame.SHSignInManager, a part of the engine. It waits at the first screen for a key, asks the platform who that player is, asks those who
    // listen whether they are ready, and tells them; and it does the same when somebody leaves.
    enum class SignInManagerState : uint8_t { SignedOut, SigningIn, WaitingForLogIn, CheckingSignIn, SignedIn, SigningOut };
    enum class SignInStep : uint8_t { Started, Finished, Reset }; // what listeners are told; those of somebody who leaves have no Reset
    enum class MaySignIn : uint8_t { Pending, Failed, Succeed };

    // Those who listen: SignedInDelegates, CanSignInDelegates, SignedOutDelegates, CanSignOutDelegates. Whether that changed anything
    bool AddListener(ScriptMachine& m, ScriptObject& signs, const char16_t* list, ScriptObject& who, const char16_t* function);
    bool RemoveListener(ScriptMachine& m, ScriptObject& signs, const char16_t* list, const ScriptObject& who, const char16_t* function);

    void BeginSignIns(ScriptMachine& m, EngineState& state, ScriptObject& signs);               // function 292, 82A51E48
    void EndSignIns(ScriptMachine& m, EngineState& state, ScriptObject& signs);                 // 296, 82A51ED8
    void ForgetSignInKeys(ScriptMachine& m, EngineState& state, ScriptObject& signs);           // 300, 82A51FF8
    void TickSignIns(ScriptMachine& m, EngineState& state, ScriptObject& signs);                // 288, 82B9FEC8
    void WaitForSignIn(ScriptMachine& m, EngineState& state, ScriptObject& signs);              // 348, 82A52080
    void FinishSignIn(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user, bool succeeded); // 352, 82A522A0
    void SignOut(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user);      // 356, 82BA0118
    void SignInKeyPressed(ScriptMachine& m, EngineState& state, ScriptObject& signs, int32_t controller); // 344, 82B9FF38
    void LogInChanged(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user); // 340, 82BA0028

    // A key for OurGameOnlineSubsystem.OurSignInInteraction, 82A51AB8: whether nobody else gets it. And whether it wants what else there is, 82A51B98
    bool KeyForSignIn(ScriptMachine& m, EngineState& state, ScriptObject& interaction, int32_t controller, ScriptName key, bool pressed);
    bool SignInWantsInput(ScriptMachine& m, const ScriptObject& interaction);

    // The step of a level script that shows a film until somebody is there, and the one that asks whether somebody is
    bool ActivateSignInStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    void SignInGoes(ScriptMachine& m, EngineState& state, ScriptObject& op); // 82A52A88: it does not listen any more
    void DeactivateSignInStep(ScriptMachine& m, ScriptObject& op); // 82A529F0
    void RegisterSignIn(ScriptMachine& machine, EngineState& state);
}
