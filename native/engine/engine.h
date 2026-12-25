#pragma once
// The engine's own functions that scripts call, beyond Core.Object's (native/script/object_functions.cpp): loops over the
// world's objects, timers, and the way to the engine's few single objects.

#include "collision_tree.h"
#include "machine.h"

#include <unordered_map>
#include <vector>

namespace Native
{
    // A level's list of actors, in the engine's order.
    struct Level
    {
        std::vector<ScriptObject*> actors; // with empty places where one is gone
        size_t first_dynamic = 0;          // those before it never move
        bool leaving = false;              // about to be unloaded: nobody sees its actors any more
        bool has_walls = false;            // made of brushes, not of meshes
    };

    // What there is of a mesh to run into.
    struct MeshShape
    {
        bool has_simple = false;                                 // a few bodies made for it
        bool simple_for_lines = false, simple_for_boxes = false; // and they stand for its triangles
        int32_t triangles = 0;
    };

    // What the original keeps in GEngine and GWorld.
    struct EngineState
    {
        ScriptObject* engine = nullptr;
        std::vector<Level> levels; // the first is the persistent one
        bool playing = false;      // the world's actors have begun to play
        CollisionTree tree;        // the components that others can run into
        std::unordered_map<const ScriptObject*, MeshShape> meshes;
    };

    // `state` must outlive the machine.
    void RegisterEngineFunctions(ScriptMachine& machine, EngineState& state);
}
