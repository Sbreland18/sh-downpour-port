#pragma once

// Meshes with bones in the world: what happens when one enters and leaves, its whole pose at a moment, and what hangs on its bones.

#include "engine.h"
#include "fields.h"

namespace Native
{
    // LODInfo: one for each of the mesh's levels of detail. 82708F68
    void PrepareDetails(ScriptMachine& m, const EngineState& state, ScriptObject& component);
    // After it entered as any component does: its tree, level of detail and first pose. 82707130
    void WakeMesh(ScriptMachine& m, EngineState& state, ScriptObject& component);
    // When it leaves, what hangs on it leaves too. 82708540
    void PutMeshAway(ScriptMachine& m, EngineState& state, ScriptObject& component, bool returns);
    // After it moved: what hangs on it, and the actors that stand on its bones. 82707AC0
    void CarryWithBones(ScriptMachine& m, EngineState& state, ScriptObject& component);

    // It shows another mesh, and stays where it is. With `keeps`, bones of the same name stay as they are until the next pose. 82710998
    void ChangeBoneMesh(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject* mesh, bool keeps);
    void PlaceSockets(ScriptMachine& m, const EngineState& state, ScriptObject& component); // 82BAEE38, for a title's mesh: a place for what follows each socket

    // What the title's own kinds of meshes do around that. 82BAE070, 82A97CE8
    void BeforeMeshMoves(ScriptMachine& m, EngineState& state, ScriptObject& component);
    void AfterMeshMoved(ScriptMachine& m, const EngineState& state, ScriptObject& component);

    // Which bone of ParentAnimComponent moves each of its own. 82711968
    void MatchParentBones(ScriptMachine& m, const EngineState& state, ScriptObject& component);
    // Its pose now, `seconds` after the last one. 8270EBF8
    void PoseMesh(ScriptMachine& m, EngineState& state, ScriptObject& component, float seconds, bool face_goes_on = true);

    void PoseAtOnce(ScriptMachine& m, EngineState& state, ScriptObject& component); // 82716018: as if it were seen now, and what hangs on it goes along

    // Where the bone is on which `part` hangs, with the part's own place and turn; if it hangs on none, where the part is. 82707568
    Matrix PlaceOnMesh(ScriptMachine& m, const EngineState& state, ScriptObject& component, ScriptObject& part);
    // What hangs on its bones enters, or follows it. 82708038 (function 312)
    void RenewParts(ScriptMachine& m, EngineState& state, ScriptObject& component);
    void HangOnBone(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject& part, ScriptName bone, const Vector& place, const Rotator& turn, const Vector& scale); // 82709680
    void HideBone(ScriptMachine& m, EngineState& state, ScriptObject& component, int32_t bone); // 827984D8 with 2: nothing is seen of it and what it carries, and it pushes nobody
    // 827172F8: of some bones, each with the one that carries it, the corners have other weights than usual
    void GiveOwnWeights(ScriptMachine& m, ScriptObject& component, const std::vector<std::array<ScriptName, 2>>& bones);
    void UseOwnWeights(ScriptMachine& m, ScriptObject& component); // ToggleInstanceVertexWeights, as a part of 82C1B5D8 has it
    void HangOnSocket(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject& part, ScriptName socket); // 82709BA0; not at all if it has no such socket
    bool TakeOffMesh(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject& part); // 82709C10; whether it hung there

    // Function 324 of a node of its tree: it and those below that count for something begin now, if they have not yet. 824EA070
    void BeginNode(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject& node);
    // Function 324 of any node, 824EA070: it counts now, and begins if it has not yet since its tree did.
    void BeginNode(ScriptMachine& m, const EngineState& state, ScriptObject& node);
    void BeginAnyNode(ScriptMachine& m, const EngineState& state, ScriptObject& node); // its function 320

    // Function 308, 82709100, 82A97980, 82BADBA8: everything that a mesh does in a frame.
    void TickMesh(ScriptMachine& m, EngineState& state, ScriptObject& component, float seconds);

    int32_t MaterialCount(ScriptMachine& m, ScriptObject& mesh);              // function 512: 82709600
    ScriptObject* MaterialOf(ScriptMachine& m, ScriptObject& mesh, int32_t i); // function 632: 82709620
    void PaintMesh(ScriptMachine& m, EngineState& state, ScriptObject& mesh, int32_t i, ScriptObject* material); // 8244C810

    void RegisterBoneMeshes(ScriptMachine& machine, EngineState& state);
}
