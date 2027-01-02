#pragma once
// Notices on the screen (SHGame.SHHudWorker): short texts, the small pictures that say that something is new, and subtitles. This is what the
// film of the interface is to show; drawing it is that film's work.

#include "fields.h"

#include <vector>

namespace Native
{
    ScriptObject* GameOf(ScriptMachine& m, EngineState& state);  // the running game, if it is of this game's kind
    ScriptObject* Notices(ScriptMachine& m, EngineState& state); // 82AE2C48: of the game; null if it has none
    void PlayInterfaceSound(ScriptMachine& m, EngineState& state, ScriptObject* cue); // 82C75400: it comes from nowhere
    std::u16string AddressOf(ScriptMachine& m, ScriptObject* resource); // 82A35DB0: under what name the interface finds a picture or a film

    std::u16string LineOf(ScriptMachine& m, EngineState& state, ScriptName line); // 82C53788: as it is in the files of the player's language
    std::u16string TextOf(ScriptMachine& m, EngineState& state, ScriptName line); // 82ABC1D8, in the player's language. One of the tips comes in another form for each difficulty.

    // Function 308, 82AE30B8; 304, 82AE3068: it goes when it has its next turn, or at once
    void HideHud(ScriptMachine& m, EngineState& state, ScriptObject& screen, bool at_once);
    void ShowHud(ScriptMachine& m, EngineState& state, ScriptObject& screen);
    void PutHudIntoEffect(ScriptMachine& m, EngineState& state, ScriptObject& screen); // 82AE3138: its film is there or not
    void TellNotices(ScriptMachine& m, EngineState& state, ScriptObject& screen, float seconds); // 292, 82AE2D00: its film hears what is new, some time later
    void SetHudLayout(ScriptMachine& m, ScriptObject& screen, uint8_t layout);                          // 316, 82AE3408
    uint8_t HudLayout(ScriptMachine& m, ScriptObject& screen);                                          // 312, 82AE33F8
    void ClearHudHints(ScriptMachine& m, ScriptObject& screen);                                         // 328, 82AE34E8
    void GiveHudActions(ScriptMachine& m, ScriptObject& screen, const std::vector<Members>& actions);   // 336, 82AE37A8: SHGame.GuiScreenSH.GuiAction, of which it shows those with a hint
    void ClearHudActions(ScriptMachine& m, ScriptObject& screen);                                       // 340, 82AE3880

    void ShowFoundThing(ScriptMachine& m, ScriptObject& screen, const std::u16string& text, ScriptObject* picture, float seconds); // function 376, 82AE3D38
    void ShowBriefText(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName line, float seconds);              // function 344, 82AE3960
    void ShowNewIcon(ScriptMachine& m, EngineState& state, ScriptObject& screen, const std::u16string& picture, bool with_sound); // function 356, 82AE38D8
    void ShowTask(ScriptMachine& m, ScriptObject& screen, ScriptName title, std::u16string picture, float seconds);              // function 360, 82AE3B20
    void ShowSubtitle(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName line, float seconds, float from);     // function 364, 82AE3BD8
    void HideSubtitle(ScriptMachine& m, ScriptObject& screen, ScriptName line); // function 368, 82AE3C20: those of a line, or all with no name
}
