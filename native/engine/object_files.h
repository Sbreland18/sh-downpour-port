#pragma once
// What a package's file says about an object besides its variables, for the classes whose own code (function 40 in their tables) reads it: meshes and what
// one can run into there, bones, the planes of brushes, ground, and the keys of animations.

#include "fields.h"

namespace Native
{
    // The rest of the object's file goes into `state` and into those of its variables that are stored there. Nothing happens to an object of another class,
    // to one that no package has, and to the default object of a class.
    void ReadObjectFile(ScriptMachine& m, EngineState& state, ScriptObject& object);
    // The same with the file of that one, which has the same path
    void ReadObjectFile(ScriptMachine& m, EngineState& state, ScriptObject& object, DefinitionId file);

    // 8290FF60: what covers a piece of ground, layer by layer, and how much of it there is at each place
    void CoverGround(ScriptMachine& m, ScriptObject& actor, Ground& ground);
}
