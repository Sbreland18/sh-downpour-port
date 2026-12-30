// What the game asks its settings for, and how it changes them: functions of SHGame.SHGameInfo.

#include "game_turn.h"
#include "player_settings.h"
#include "reach.h"
#include "sequences.h"

#include <string>
#include <utility>

namespace Native
{
    namespace
    {
        std::u16string Path(const char16_t* function) { return std::u16string(u"SHGame.SHGameInfo.") + function; }

        int32_t Whole(ScriptMachine& m, EngineState& state, Setting which) { return PlayerSetting(m, state, int32_t(which)); }

        // 82A5A608 and 82A5A670, and then whoever wants to know
        template <typename T> void Change(ScriptMachine& m, EngineState& state, ScriptObject& game, Setting which, T value)
        {
            if (ScriptObject* const settings = SettingsOfPlayer(m, state))
                ChangeSetting(m, *settings, int32_t(which), value);
            const bool now = which == Setting::Depth || which == Setting::EyeSeparation;
            SayThatSettingsChanged(m, state, game, now);
        }

        int32_t PlaceOf(const ScriptArray& all, const ScriptDelegate& one) // 82A4B270
        {
            for (int32_t i = 0; i < all.count; i++)
                if (const ScriptDelegate& there = reinterpret_cast<const ScriptDelegate*>(all.data)[i]; there.object == one.object && there.function == one.function)
                    return i;
            return -1;
        }
    }

    void SetGameSetting(ScriptMachine& m, EngineState& state, ScriptObject& game, Setting which, int32_t value)
    {
        if (which == Setting::Difficulty || which == Setting::PuzzleDifficulty)
            Field<uint8_t>(m, game, which == Setting::Difficulty ? u"SHGameDifficulty" : u"SHAdventureDifficulty") = uint8_t(value);
        Change(m, state, game, which, value);
    }
    void SetGameSetting(ScriptMachine& m, EngineState& state, ScriptObject& game, Setting which, float value)
    {
        if (which == Setting::Gamma)
            state.gamma = value;
        Change(m, state, game, which, value);
    }

    void RegisterGameSettings(ScriptMachine& machine, EngineState& state)
    {
        const auto add = [&](const char16_t* function, auto body) { machine.Register(Path(function), [&state, body](NativeCall& call) { body(call, call.machine, state, *call.self); }); };

        for (const auto& [name, which] : { std::pair{ u"InvertLookAxisX", Setting::InvertX }, std::pair{ u"InvertLookAxisY", Setting::InvertY }, std::pair{ u"SubtitlesEnabled", Setting::Subtitles },
                 std::pair{ u"TipsEnabled", Setting::Tips }, std::pair{ u"HighlightingEnabled", Setting::Highlights } })
            add((std::u16string(u"Get") + name).c_str(), [which](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject&) { call.Return(Whole(m, s, which) > 0); }); // functions 988, 996, 1012, 1020, 1036
        for (const auto& [name, which] : { std::pair{ u"InvertLookAxisX", Setting::InvertX }, std::pair{ u"InvertLookAxisY", Setting::InvertY }, std::pair{ u"SubtitlesEnabled", Setting::Subtitles },
                 std::pair{ u"TipsEnabled", Setting::Tips }, std::pair{ u"HintsEnabled", Setting::Hints }, std::pair{ u"HighlightingEnabled", Setting::Highlights } })
            add((std::u16string(u"Set") + name).c_str(), [which](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) { SetGameSetting(m, s, game, which, int32_t(call.Get<bool>(0))); });

        // Functions 972 and 976, 980 and 984
        add(u"GetAdventureDifficulty", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) { call.Return(AdventureDifficulty(m, s, game)); });
        add(u"SetAdventureDifficulty", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) {
            SetGameSetting(m, s, game, Setting::PuzzleDifficulty, int32_t(call.Get<uint8_t>(0)));
        });
        add(u"GetGameDifficulty", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) {
            call.Return(GameDifficulty(m, s, game));
        });
        add(u"SetGameDifficulty", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) {
            SetGameSetting(m, s, game, Setting::Difficulty, int32_t(call.Get<uint8_t>(0)));
        });
        add(u"GetHintsEnabled", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) { call.Return(HintsWanted(m, s, game, call.Get<bool>(0))); });
        // 82B86970: whether what can be used is shown with its keys or in the other way, without them
        machine.Register(u"SHGame.SHInteractionManager.HandleConfigChanges", [&state](NativeCall& call) {
            ScriptObject* const game = call.machine.Use(call.Get<ScriptObject*>(0));
            if (!game || !Steps::Is(call.machine, *game, u"SHGame.SHGameInfo"))
                throw ScriptError("settings without a game");
            HintSettingsChanged(call.machine, state, *call.self, *game);
        });

        // Functions 1004 and 1008
        add(u"GetDisplayGamma", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject&) { call.Return(PlayerFraction(m, SettingsOfPlayer(m, s), int32_t(Setting::Gamma))); });
        add(u"SetDisplayGamma", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) {
            SetGameSetting(m, s, game, Setting::Gamma, call.Get<float>(0));
        });

        // Functions 1044 to 1056
        add(u"GetThreeDeeMode", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject&) { call.Return(uint8_t(Whole(m, s, Setting::Depth))); });
        add(u"SetThreeDeeMode", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) { SetGameSetting(m, s, game, Setting::Depth, int32_t(call.Get<uint8_t>(0))); });
        add(u"GetEyeSeparation", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject&) { call.Return(PlayerFraction(m, SettingsOfPlayer(m, s), int32_t(Setting::EyeSeparation))); });
        add(u"SetEyeSeparation", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) { SetGameSetting(m, s, game, Setting::EyeSeparation, call.Get<float>(0)); });

        add(u"SHSaveConfig", [](NativeCall&, ScriptMachine& m, EngineState& s, ScriptObject&) { StoreSettings(m, s); }); // function 1060
        add(u"NotifyConfigChanged", [](NativeCall& call, ScriptMachine& m, EngineState& s, ScriptObject& game) { SayThatSettingsChanged(m, s, game, call.Get<bool>(0)); });
        add(u"AddConfigChangedDelegate", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& game) { // 82B90000, 82A3C8B0
            const ScriptDelegate one{ call.Get<ScriptObject*>(0), call.Get<ScriptName>(1) };
            ScriptArray& all = Field<ScriptArray>(m, game, u"ConfigChangedDelegates");
            const bool is_new = PlaceOf(all, one) < 0;
            if (is_new)
            {
                InsertInArray(ElementOf(m, game, u"ConfigChangedDelegates"), all, all.count, 1);
                reinterpret_cast<ScriptDelegate*>(all.data)[all.count - 1] = one;
            }
            call.Return(is_new);
        });
        add(u"RemoveConfigChangedDelegate", [](NativeCall& call, ScriptMachine& m, EngineState&, ScriptObject& game) { // 82B900B0
            ScriptArray& all = Field<ScriptArray>(m, game, u"ConfigChangedDelegates");
            if (const int32_t i = PlaceOf(all, { call.Get<ScriptObject*>(0), call.Get<ScriptName>(1) }); i >= 0)
                RemoveFromArray(ElementOf(m, game, u"ConfigChangedDelegates"), all, i, 1);
        });
    }

    bool HintsWanted(ScriptMachine& m, EngineState& state, ScriptObject& game, bool as_set)
    {
        constexpr uint8_t kHard = 2;
        return (as_set || AdventureDifficulty(m, state, game) != kHard) && Whole(m, state, Setting::Hints) > 0;
    }
}
