#pragma once
// The pictures that are laid over what the player sees: the list of chains of effects (Engine.PostProcessChain) that a view shows, which is
// kept by OurEngine.OurPostProcessManager, and the water that splashes on the lens of the camera (SHGame.WetLensCameraComponent).

#include "fields.h"

#include <string>

namespace Native
{
    // Functions 340 of a view and what comes before: the list of the first player's view, or null.
    ScriptObject* PicturesOnScreen(ScriptMachine& m, EngineState& state);
    ScriptObject* PicturesOf(ScriptMachine& m, ScriptObject& player); // the same for one of the players at this machine (Engine.LocalPlayer)
    // Function 320, 82A0F7C8: the chain that is shown and has a name, or null.
    ScriptObject* PictureNamed(ScriptMachine& m, ScriptObject& pictures, const std::u16string& name);
    // Function 288, 82A0FEB0: shows one more; its place in the list. -1 if the game ends, 0 if it is shown already.
    int32_t ShowPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject* chain, float seconds, bool own_effects, bool stays, int32_t priority);
    // Function 308, 82A10EA0: the one that level scripts show, in place of the one that they showed before.
    void SwapPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject& chain, float seconds);
    void TickScreenPictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures); // function 312, 82A126A8: in every frame
    void ResetPictures(ScriptMachine& m, ScriptObject& pictures); // function 316, 82A11350: none any more
    // Function 296, 82A0FAF0: no longer. Whether it was shown.
    bool EndPicture(ScriptMachine& m, EngineState& state, ScriptObject& pictures, ScriptObject* chain);

    // Of a SHGame.WetLensCameraComponent: all of them share one effect, which is there as long as one needs it.
    void WetLens(ScriptMachine& m, EngineState& state, ScriptObject& lens);              // 82C50A08
    void DryLens(ScriptMachine& m, EngineState& state, ScriptObject& lens);              // 82C50C60
    void Splash(ScriptMachine& m, ScriptObject& lens, float strength);                   // function 340, 82C50DA0: as strong as this, or as before
}
