#pragma once
// Notices on the screen (SHGame.SHHudWorker): short texts, the small pictures that say that something is new, and subtitles. This is what the
// film of the interface is to show; drawing it is that film's work.

#include "fields.h"

namespace Native
{
    ScriptObject* GameOf(ScriptMachine& m, EngineState& state);  // the running game, if it is of this game's kind
    ScriptObject* Notices(ScriptMachine& m, EngineState& state); // 82AE2C48: of the game; null if it has none
    std::u16string AddressOf(ScriptMachine& m, ScriptObject* resource); // 82A35DB0: under what name the interface finds a picture or a film

    void ShowBriefText(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName line, float seconds);              // function 344, 82AE3960
    void ShowNewIcon(ScriptMachine& m, EngineState& state, ScriptObject& screen, const std::u16string& picture, bool with_sound); // function 356, 82AE38D8
    void ShowSubtitle(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName line, float seconds, float from);     // function 364, 82AE3BD8
    void HideSubtitle(ScriptMachine& m, ScriptObject& screen, ScriptName line); // function 368, 82AE3C20: those of a line, or all with no name
}
