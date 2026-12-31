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

    // Functions 1344 and 1360 of a person: they say a line, or one of a group's that suits them, or are quiet. What asked for it (an action, if any) hears
    // whether they do. 82C14240, 82C14710
    bool Speak(ScriptMachine& m, EngineState& state, ScriptObject& person, const std::u16string& line, bool of_group, ScriptObject* action);
    bool StopSpeaking(ScriptMachine& m, EngineState& state, ScriptObject& person);
    void SpeechEnds(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* sound); // function 1340, 82C13AD8: its sound is over
    void RegisterSpeech(ScriptMachine& machine, EngineState& state);
    // SHGame.SeqAct_PlaySpeech: 82C0D638, 82C0D8F0 (returns whether it is over)
    void StartSpeech(ScriptMachine& m, EngineState& state, ScriptObject& op);
    bool GoOnSpeaking(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds);
}
