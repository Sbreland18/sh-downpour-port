#pragma once
// The stock of pieces that fly off things which shatter (Engine.FractureManager). A level gets all of them when it begins; only a few
// wooden planks of the game can shatter.

#include "fields.h"

#include <optional>
#include <span>

namespace Native
{
    bool CanShatter(const EngineState& state, const ScriptObject& mesh); // 824619C0: whether it is an Engine.FracturedStaticMesh
    // Which pieces a component's mesh still has (VisibleFragments); none for other meshes.
    std::span<const uint8_t> PiecesThere(ScriptMachine& m, ScriptObject& component);
    // What a component with a mesh that can shatter does before it enters the world, as it is measured and as it moves:
    void PreparePieces(ScriptMachine& m, EngineState& state, ScriptObject& component);                       // 825B8F40, 825BB718
    void MeasureHeights(ScriptMachine& m, const EngineState& state, ScriptObject& component);               // 825BA3F0: after it has entered
    std::optional<MeshBounds> AroundPieces(ScriptMachine& m, const EngineState& state, ScriptObject& component); // 825B8DC0, 825BB3B8; empty: like other meshes
    void MovePieces(ScriptMachine& m, EngineState& state, ScriptObject& component);                          // 825B92F8, 825B6D68
    void ShowFirstPieces(ScriptMachine& m, const EngineState& state, ScriptObject& component);               // 825B89A0
    void MakeFragments(ScriptMachine& m, EngineState& state, ScriptObject& stock);                 // 825BEB00
    void PutFragmentBack(ScriptMachine& m, EngineState& state, ScriptObject& piece, bool to_stock); // 825BDF60: it rests, and nobody sees it
    // 825BE658: the one block that a piece (or a few that fly together) is for solid bodies, as large as all that is there of its mesh
    Box BlockOfPieces(ScriptMachine& m, const EngineState& state, ScriptObject& part);
    void TickFlyingPiece(ScriptMachine& m, EngineState& state, ScriptObject& part);                   // 825BE280: besides what any actor does
    void PieceLands(ScriptMachine& m, EngineState& state, ScriptObject& part, const Vector& place, float speed); // 825BE4D0: it met something, that fast
    void RegisterFragments(ScriptMachine& machine, EngineState& state);
}
