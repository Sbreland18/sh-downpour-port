#pragma once
// Marks on surfaces: what bullets and blows leave (Engine.DecalComponent), and who keeps them (Engine.DecalManager, SHGame.SHDecalManager).
// The world knows where a mark is and on which components it may lie; which of their triangles it covers is for the renderer to find.

#include "fields.h"
#include "world_checks.h"

namespace Native
{
    enum class MarkKind
    {
        Bullet,
        Blow,
    };
    // 82B082D0, 82B068B0: one of the title's marks where something was hit; `sizes` are the least and the greatest. Nothing if there is no such mark.
    void LeaveMark(ScriptMachine& m, EngineState& state, MarkKind kind, int32_t which, float least, float greatest, const LineHit& hit);
    void PrepareMarks(ScriptMachine& m, ScriptObject& manager); // function 484 of SHGame.SHDecalManager, instead of what all others do before play begins
    ScriptObject* MakeMark(ScriptMachine& m, EngineState& state, ScriptObject& manager, const Members& wanted); // 82BA04E8, `wanted`: an SHDecalManager.DecalDesc
    void ResetMark(ScriptMachine& m, EngineState& state, ScriptObject& mark);                                    // 823ADC38: as its template is, and off everything
    void TickMarks(ScriptMachine& m, EngineState& state, ScriptObject& manager, float seconds);                  // 823AF810: old ones go

    // What components.cpp asks for a mark as a component.
    void SetMarkParent(ScriptMachine& m, ScriptObject& mark, const Matrix& parent);          // function 288: 823AC1F0, 82BA0410
    void BeforeMarkEnters(ScriptMachine& m, ScriptObject& mark);                             // 823ABB30: its sides
    void BeginMark(ScriptMachine& m, EngineState& state, ScriptObject& mark); // function 304, 823AD8A8: one that is part of a level finds what it lies on when play begins
    void AfterMarkEntered(ScriptMachine& m, EngineState& state, ScriptObject& mark);         // 823AC120
    void AfterMarkMoved(ScriptMachine& m, EngineState& state, ScriptObject& mark);           // 823AC5B0
    void TakeOffSurfaces(ScriptMachine& m, EngineState& state, ScriptObject& mark);          // 823AD5D8
    std::array<float, 7> MeasureMark(ScriptMachine& m, ScriptObject& mark);                  // 823ADF50: the middle of a box around it, how far that goes, and the radius
    // And for what marks lie on: it leaves the world (8244A910), for a moment only if it `returns`, or is there again (8244A420).
    void SurfaceLeaves(ScriptMachine& m, EngineState& state, ScriptObject& component, bool returns);
    void SurfaceReturns(ScriptMachine& m, EngineState& state, ScriptObject& component);

    void RegisterMarks(ScriptMachine& machine, EngineState& state);
}
