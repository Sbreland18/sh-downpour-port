#pragma once
// SHGame.CloudManager: the pictures that lie over the screen like clouds. Each is a CloudComponent, which goes from one place and strength to the next.

#include "fields.h"

namespace Native
{
    void MoveCloud(ScriptMachine& m, const EngineState& state, ScriptObject& cloud, float strength, const std::array<float, 2>& from, const std::array<float, 2>& to, bool at_once); // 82C40308, 82C402E8

    // The clouds of one manager, by their names; places are parts of the screen. A number below 0 stands for the usual one.
    using CloudPlace = std::array<float, 2>;
    // 82AF7510: one that is drawn under the interface's films, or of another kind; null without a name
    ScriptObject* AddCloud(ScriptMachine& m, EngineState& state, ScriptObject& clouds, ScriptName name, const CloudPlace& from, const CloudPlace& to, const char16_t* kind = u"SHGame.PreUICloudComponent");
    bool ChangeCloud(ScriptMachine& m, ScriptObject& clouds, ScriptName name, const CloudPlace& from, const CloudPlace& to, float strength, float time); // 82AED298: whether it is there and does not leave
    void ReleaseCloud(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, ScriptName name);                                                // 82AED220
    void ShowCloud(ScriptMachine& m, ScriptObject& clouds, ScriptName name, bool shown);                                                                 // 82AED358

    void TickClouds(ScriptMachine& m, EngineState& state, ScriptObject& clouds, float seconds); // 82AED7A8

    // Once in every picture: each of them goes on its way, and remembers how fast it was. 82C3FF10, 82C404B8, 82C6B7B0
    // Whether the original paints it then: not twice at the same time. Here a picture may be drawn again without a turn of the game between
    bool PassCloud(ScriptMachine& m, const EngineState& state, ScriptObject& cloud);
    void PassClouds(ScriptMachine& m, const EngineState& state);
    struct PaintedCloud
    {
        ScriptObject* paint;
        float left, top, width, height; // in dots of what it is painted on
    };
    // Where it is then, if it is seen, on a picture of this size that lies square over the window, or on the window itself
    std::optional<PaintedCloud> PaintOf(ScriptMachine& m, ScriptObject& cloud, const std::array<float, 2>& picture, const std::array<float, 2>& window);

    // Whether they are seen while something else is on the screen. Those that are about to go are gone at once. 82AED998
    void ShowClouds(ScriptMachine& m, EngineState& state, ScriptObject& clouds, bool shown);

    // Whether there is a game that calls the event Clean of `who` when it ends. 82A077F0
    void BeCleaned(ScriptMachine& m, ScriptObject& game, ScriptObject* who); // 82A077F0: the same of a certain game
    bool AskToBeCleaned(ScriptMachine& m, const EngineState& state, ScriptObject& who);
    void ForgetToClean(ScriptMachine& m, const EngineState& state, const ScriptObject& who); // and that it no longer does

    // ---- Texts, each with an effect (SHGame.OnScreenTextEffect) that lets it come and go: screen_texts.cpp ----
    void AddText(ScriptMachine& m, EngineState& state, ScriptObject& clouds, ScriptName name, ScriptObject& effect, bool goes_by_itself); // 82AEDBB8
    void RemoveText(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, ScriptName name);                                  // 82AEDCC0
    void RemoveText(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, const ScriptObject& effect);                       // 82AEDD50
    void TickTexts(ScriptMachine& m, EngineState& state, ScriptObject& clouds, float seconds);                                           // 82AEDAF0
    bool ActivateTextStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);                                    // OnScreenText
    void RegisterScreenTexts(ScriptMachine& machine, EngineState& state);

    void RegisterScreenClouds(ScriptMachine& machine, EngineState& state);
}
