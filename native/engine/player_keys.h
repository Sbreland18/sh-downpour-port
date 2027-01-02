#pragma once
// The player's keys and sticks: from the controller through the input layers (System, Gui, Rules, Interactions, Game) to the commands of the settings, and
// what these commands do (OurGameInput.OurPlayerInput, SHGame.SHPlayerInput).

#include "fields.h"
#include "interface_films.h"

#include <map>
#include <string>
#include <vector>

namespace Native
{
    struct PlayerKeys
    {
        struct Down { float since = 0.0f; uint8_t state = 0; bool operator==(const Down&) const = default; }; // 1: for longer, 2: let go while it was ignored
        struct Stick { std::array<ScriptName, 2> as; bool operator==(const Stick&) const = default; };         // the keys that its two directions stand for
        struct Heard { uint8_t event = 0; float time = 0.0f; };
        std::map<ScriptName, Down> down;              // PressedKeysEx
        std::map<ScriptName, float> sticks;           // UnmodifiedAxisValues: how far each is moved
        std::map<ScriptName, Stick> directions;       // AxisEmulationDefinitions
        std::map<ScriptName, std::u16string> commands; // CommandAliases
        std::vector<std::map<ScriptName, ScriptName>> names; // by InputAliases.AliasSets: what a key is called in each. `named_keys` is the way back
        std::map<std::pair<int32_t, ScriptName>, Heard> heard; // the last of each name, by its set
        int32_t cross = -1;                           // the direction of the cross that counts, of up, down, right and left; the others wait for it
        float cross_since = 0.0f, cross_wait = 0.1f;
    };
    PlayerKeys& KeysOfPlayer(EngineState& state, const ScriptObject& input);

    // 82C672D0: `event` of a key; whether nobody else gets it
    bool KeyForPlayer(ScriptMachine& m, EngineState& state, ScriptObject& input, int32_t controller, ScriptName key, KeyEvent event, float amount, bool gamepad);
    // 82C67358: the same for a stick or the mouse
    bool StickForPlayer(ScriptMachine& m, EngineState& state, ScriptObject& input, int32_t controller, ScriptName axis, float amount, float seconds, bool gamepad);
    void LetGoOfKeys(ScriptMachine& m, EngineState& state, ScriptObject& input);                                  // 82A448B8
    // 82A45770: a command as the settings have it, or one of the names that they give to commands
    void RunCommand(ScriptMachine& m, EngineState& state, ScriptObject& input, const std::u16string& command);
    // 825421D8: commands that do not come from a key, one in each line; whether somebody knew all of them
    void CloseGame(ScriptMachine& m, EngineState& state); // what EXIT and QUIT do in 825C0078
    std::u16string CommandForPlayer(ScriptMachine& m, EngineState& state, ScriptObject& controller, const std::u16string& text);
    // 8236C4B8: a function by a line of text, with its parameters; whether there is one that may be called so
    bool CallByText(ScriptMachine& m, ScriptObject& object, const std::u16string& line);
}
