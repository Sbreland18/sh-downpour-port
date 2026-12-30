#pragma once
// Windows that ask the player something (SHGame.SHModalDialog), above everything else of the interface: a title, a text and some buttons, of which one
// is chosen. Whoever opened one hears which. The gallery's pictures are shown in one, too.

#include "fields.h"

#include <optional>
#include <vector>

namespace Native
{
    struct Question
    {
        ScriptObject* kind = nullptr; // SHGame.SHModalDialog, or a class made from it
        ScriptName title, text;       // lines of the game's texts
        ScriptDelegate answer;        // is told the number of the button; may be nobody
        std::optional<std::vector<int32_t>> buttons; // by their numbers among those that the class describes; without it, those that the class has
    };
    ScriptObject* AskPlayer(ScriptMachine& m, EngineState& state, const Question& question); // 82AEBC18: the window, or null if its film does not run
    ScriptObject* UsualDialog(ScriptMachine& m);                                             // 82AB89A8: the class of an ordinary one

    void RegisterDialogs(ScriptMachine& machine, EngineState& state);
}
