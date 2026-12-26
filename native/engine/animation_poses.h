#pragma once
// What the nodes of a mesh's animation tree make of its bones. Each kind of node has its own way (function 356).

#include "fields.h"

namespace Native
{
    struct Pose
    {
        Pose() = default;
        explicit Pose(size_t count) : bones(count, BoneAtom{ {}, {}, 0.0f }) {}

        std::vector<BoneAtom> bones; // of all of the mesh; only those that are needed mean something
        BoneAtom root;               // how far the root has moved since the last pose, for nodes that move their actor by it
        bool moves_root = false;
    };

    void PoseOf(ScriptMachine& m, const EngineState& state, ScriptObject& node, const std::vector<uint8_t>& needed, Pose& pose);
}
