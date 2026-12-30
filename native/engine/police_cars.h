#pragma once
// Police cars that look for the player with a lamp (SHGame.SHPoliceCarBase). A film drives them; one that sees the player stops and tells the level's scripts,
// and one that hits the player runs them over.

#include "slides.h"

namespace Native
{
    void TickPoliceCar(ScriptMachine& m, EngineState& state, ScriptObject& car, float seconds);                              // function 456, 82C3E990
    void PoliceCarMeets(ScriptMachine& m, EngineState& state, ScriptObject& car, const SolidSide& other);                    // function 608, 82C3F790
    void PreparePoliceCar(ScriptMachine& m, EngineState& state, ScriptObject& car);                                          // function 908, 82C3F5C8: its noises, its lamp and its paint
    void PoliceCarInFilm(ScriptMachine& m, ScriptObject& car, ScriptObject& film);                                           // function 900, 82C3F6F0: a film takes it
    void PoliceCarLeftFilm(ScriptMachine& m, ScriptObject& car, const ScriptObject* film);                                   // function 904, 82C3F778
    void RegisterPoliceCars(ScriptMachine& machine, EngineState& state);
}
