#pragma once
// Somebody who slides down a slope (SHGame.AnimStateSlide): a doll that joints to the world keep upright, what they run into, and what is heard of it.
// The state itself is in character_slides.cpp.

#include "solid_bodies.h"

#include <array>
#include <span>

namespace Native
{
    // 82BE36F0: the slope itself. Its rows are downhill, across, away from it, and a place on it; that of the world where it is level.
    Matrix SlopeAt(const Vector& normal, const Vector& place);

    bool BeginSliding(ScriptMachine& m, EngineState& state, ScriptObject& slide);                // 82BE4E70
    void EndSliding(ScriptMachine& m, EngineState& state, ScriptObject& slide, bool falls);      // 82BE5770: `falls`: and lies there like any other doll
    // The body of the hips; 0 if there is none
    SolidWorld::Id HipsOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    Matrix UprightOf(const Matrix& hips); // 82BE3520: where somebody with such hips looks, what is to their right, and what is up
    // The joints that keep them upright on the slope as it is now; `close`: and no further from it than they may be.
    void KeepUpright(ScriptMachine& m, EngineState& state, ScriptObject& slide, const Matrix& hips, bool begins, bool close);

    void StretchBack(ScriptMachine& m, EngineState& state, ScriptObject& slide); // 82BE6C10, 82BE71C8: bones that the pull has torn apart are put together again

    // ---- What is heard ----

    bool IsPlaying(ScriptMachine& m, ScriptObject* sound);
    void HearInstead(ScriptMachine& m, EngineState& state, ScriptObject* plays, ScriptObject* stops); // 82BE3948; either may be null
    void HearImpact(ScriptMachine& m, EngineState& state, ScriptObject& slide, ScriptObject* cue, const Vector& place); // 82BE6950
    void ClearImpacts(ScriptMachine& m, EngineState& state, ScriptObject& slide);  // those that are over may be used again
    void HushImpacts(ScriptMachine& m, EngineState& state, ScriptObject& slide);   // 82BE6AD0
    void LeaveSounds(ScriptMachine& m, EngineState& state, ScriptObject& slide);   // 82BE6890
    void SetSlideParameters(ScriptMachine& m, EngineState& state, ScriptObject& op); // the step SHGame.SeqAct_SetSlideParams: 82C0E950

    // ---- What they run into ----

    // Function 420 of the state, 82BE5D28: a part of the person has met something. Nobody reports that yet (solid_world.h).
    struct SolidSide
    {
        ScriptObject *actor = nullptr, *component = nullptr;
        int32_t body = 0; // among the bodies of a mesh
    };
    struct SolidTouch
    {
        Vector place, normal;
        float depth = 0.0f;
        std::array<Vector, 2> speed;            // of both sides, there
        std::array<ScriptObject*, 2> matter{};  // Engine.PhysicalMaterial, or null
    };
    void SlideMeets(ScriptMachine& m, EngineState& state, ScriptObject& slide, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches);
}
