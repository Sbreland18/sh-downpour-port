#pragma once
// Meshes with bones: which of their bones are needed, and where each is once those that carry it are known.

#include "fields.h"

namespace Native
{
    // The place of a bone's name in the mesh, or -1. 8271B728
    int32_t BoneNamed(const EngineState& state, const ScriptObject* mesh, ScriptName name);
    const Skeleton& SkeletonOf(const EngineState& state, const ScriptObject* mesh);

    Quaternion Turned(const Quaternion& by, const Quaternion& q); // their product
    Vector Turned(const Quaternion& by, const Vector& v); // 82343550
    Quaternion PartOfTurn(const Quaternion& from, const Quaternion& to, float part); // the shorter way from one to the other, at an even speed. 82351088
    // A bone as the one that carries it sees it, from where that one is. Part of 8270BE00
    BoneAtom Carried(const BoneAtom& by, const BoneAtom& bone);

    // Puts in front of each bone the one that carries it, if it isn't there. 824E96E8
    void WithCarriers(std::vector<uint8_t>& all, const Skeleton& skeleton);
    // RequiredBones, for one of the mesh's levels of detail. 8270D8D8
    void ChooseBones(ScriptMachine& m, const EngineState& state, ScriptObject& component, int32_t detail);
    // LocalAtoms of the needed bones as the mesh was built. 824E9640
    void RestPose(ScriptMachine& m, const EngineState& state, ScriptObject& component);
    // SpaceBases from LocalAtoms, from the root outwards. 8270BE00
    void ComposePose(ScriptMachine& m, const EngineState& state, ScriptObject& component);
}
