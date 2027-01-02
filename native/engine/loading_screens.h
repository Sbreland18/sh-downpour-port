#pragma once
// Films over the whole screen, while something is loaded and otherwise, and the steps of level scripts that show and end them.

#include "fields.h"

namespace Native
{
    bool ShowLoadingScreen(ScriptMachine& m, EngineState& state); // 82A073C0: the one of the chapter, of the map, or any
    bool ShowLoadingScreen(ScriptMachine& m, EngineState& state, const std::u16string& map, const std::u16string& chapter);
    void EndLoadingScreen(ScriptMachine& m, EngineState& state); // a map or a chapter is loaded: the film goes on until the game is ready, if the settings want that
    void EndFilm(ScriptMachine& m, EngineState& state, float after, bool to_the_end, bool at_once); // 82AE5538: the game's own sounds come back while it still plays
    bool ActivateLoadingScreenStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function); // also SeqAct_PlayFullscreenMovie
    bool UpdateFilmStep(ScriptMachine& m, EngineState& state, ScriptObject& op); // 82A0AF88 of the latter; whether the film is over
}
