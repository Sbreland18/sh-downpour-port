#pragma once
// What characters say: the text and sound of a line in the game's language, and the step of an event graph that lets someone say it.

#include "fields.h"

#include <optional>

namespace Native
{
    // A line of a table in the game's language (SHGame.LocalizationTable.LocalizedChunk): "Package.Line", or a line of any package.
    // None if there is no such line. 82C53288
    std::optional<Members> LineNamed(ScriptMachine& m, EngineState& state, ScriptName name);

    // 82C52DC8: who had these files with lines (SHGame.LocalizationResourceReferencer) goes. Those that nobody else has go too.
    void GiveUpTexts(ScriptMachine& m, EngineState& state, ScriptObject& holder);

    // How long a person needs for a line: as long as its sound, or as they need to read it if that counts too. 82C142E0
    float LengthOfSpeech(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& line, bool reads);

    // SHGame.SeqAct_PlaySpeech: 82C0D638, 82C0D8F0 (returns whether it is over)
    void StartSpeech(ScriptMachine& m, EngineState& state, ScriptObject& op);
    bool GoOnSpeaking(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds);
}
