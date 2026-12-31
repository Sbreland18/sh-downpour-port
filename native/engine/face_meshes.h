#pragma once
// Meshes with a face that moves (faces.h): it turns the bones of the head and shows wrinkles, and speaks with the sound of its owner.

#include "engine.h"
#include "faces.h"

namespace Native
{
    struct Faces
    {
        std::unordered_map<const ScriptObject*, std::shared_ptr<FaceActor>> faces;  // of an Engine.FaceFXAsset
        std::unordered_map<const ScriptObject*, std::shared_ptr<FaceSet>> sets;     // of an Engine.FaceFXAnimSet
        std::unordered_map<const ScriptObject*, WornFace> worn;                     // of an Engine.SkeletalMeshComponent
        std::vector<std::pair<ScriptName, std::string>> registers;                  // the nodes that programs may lead
    };
    Faces& FacesOf(EngineState& state);

    // When the mesh enters the world, and for good when it leaves. 82707130, 82708540
    void WearFace(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    void TakeFaceOff(ScriptMachine& m, EngineState& state, ScriptObject& mesh);
    WornFace* FaceOn(EngineState& state, const ScriptObject& mesh);
    // 8270C360, after the mesh's animations and before its bones are put together. The time goes on for it if `goes_on`.
    void MoveFace(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool goes_on);

    // 8270D398: the sound is the animation's own if none is given. False if there is no such animation; then it stops.
    bool PlayFace(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* set, const std::u16string& animation, const std::u16string& group, ScriptObject* sound);
    std::optional<std::u16string> GroupOfFaceSet(ScriptMachine& m, EngineState& state, ScriptObject& set); // what the group of animations in a set is called
    // 825E43F8: the face as it is at a moment of an animation. From then on it moves only so, until it is stopped.
    void ShowFaceAt(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const std::u16string& animation, const std::u16string& group, float time);
    void StopFace(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // 8270D568

    void MountFaceSet(ScriptMachine& m, EngineState& state, ScriptObject& asset, ScriptObject* set);     // 82936F70
    void TakeFaceSetAway(ScriptMachine& m, EngineState& state, ScriptObject& asset, ScriptObject* set);  // 829370B8

    void RegisterFaces(ScriptMachine& machine, EngineState& state);
}
