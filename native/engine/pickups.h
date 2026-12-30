#pragma once
// Things of the inventory that lie in the level: SHGame.SHPickup, an actor around one thing that somebody dropped, threw or put there, and
// SHGame.SHPickupFactory, a place where the level lays one out.

#include "fields.h"

#include <span>

namespace Native
{
    // 82AF0B18: where a thing that `person` lets go of can lie without being in something else: where it is, or beside them. False if it is not where
    // it was, at their own place if nothing else is free.
    bool FindFreePlace(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& item, Vector& at, Rotator& turned);

    // 82AF7B28 and 82C330A0: the pickup around a thing. Null if there is no room for it; `anywhere`: that does not matter.
    // `far_away`: how far it can be seen, if not as its definition says. `anywhere` or not, it lies still until LetFall or LetFly.
    ScriptObject* LayOut(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject& item, const Vector& at, const Rotator& turned, bool anywhere, float far_away = 0.0f);
    void LetFall(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const Vector& velocity, const Vector& spin, float fast_for = -1.0f); // 82C33578. So long it looks for others along its way
    void LetFly(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const Vector& velocity, const Vector& spin);  // 82C33628: thrown, so that it hits persons too

    enum class Lying : uint8_t
    {
        Still,   // asleep where it is, and led by the game
        Free,    // it falls and makes noises
        Waiting, // it falls when something touches it
    };
    void LieDown(ScriptMachine& m, EngineState& state, ScriptObject& pickup, Lying how); // 82C33458

    void MayGlow(ScriptMachine& m, EngineState& state, ScriptObject& touched, ScriptObject& what, std::span<ScriptObject* const> meshes); // 82B153B0, 82B15430, 82B15820: from now on it can glow
    // A small light around an actor's things, with an Engine.DynamicLightEnvironmentComponent
    ScriptObject& SmallLight(ScriptMachine& m, ScriptObject& actor, ScriptObject* outer, float glow);
    void FindAims(ScriptMachine& m, ScriptObject& what, ScriptObject* shape); // 82B362C8, 82B361E8: where a hand aims for

    // 82BA3088: what lay there is in the person's hand now, and the pickup or the place where it was is told.
    void TakeFromLevel(ScriptMachine& m, EngineState& state, ScriptObject& action);

    void KeepInSaves(ScriptMachine& m, EngineState& state, ScriptObject& what, const char16_t* data); // 82C5E660: saves have it from now on, once, as an object of the class `data`
    void RegisterInSaves(ScriptMachine& m, ScriptObject& saves, ScriptObject* what, ScriptObject* data_class);
    void RemoveFromSaves(ScriptMachine& m, ScriptObject& saves, ScriptObject* what, ScriptObject* data_class); // 82C5E708
    bool IsKeptInSaves(ScriptMachine& m, ScriptObject& item); // whether they have a thing at all
    void ForgetPickup(ScriptMachine& m, EngineState& state, ScriptObject& pickup); // 82C33778: it goes, and nobody knows of it any more

    void EnableBodies(ScriptMachine& m, EngineState& state, ScriptObject& item, bool fast, bool free); // 82AFFBB0: a thing's own solid bodies

    void RegisterPickups(ScriptMachine& machine, EngineState& state);
}
