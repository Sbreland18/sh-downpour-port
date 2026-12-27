#pragma once
// The solid bodies of the game's things: what each is made of, when it is made and removed, and how it follows its component.

#include "fields.h"
#include "solid_world.h"

#include <functional>
#include <unordered_map>

namespace Native
{
    struct SolidBodies
    {
        SolidWorld world;
        std::unordered_map<const ScriptObject*, SolidWorld::Id> of; // by the Engine.RB_BodyInstance
        std::unordered_map<const ScriptObject*, uint32_t> families; // by the Engine.PhysicsAssetInstance
        uint32_t last_family = 0;
        // For a body that something else made: it is made again from its component, and this says what is different about it. Without this it is refused.
        std::function<void(const ScriptObject& instance, SolidBody& body)> adopt;
    };

    // The body that an Engine.RB_BodyInstance stands for; 0 if it has none.
    SolidWorld::Id BodyOf(ScriptMachine& m, EngineState& state, ScriptObject* instance);

    ScriptObject* MatterOf(ScriptMachine& m, const EngineState& state, ScriptObject& instance); // 8277C378: its Engine.PhysicalMaterial

    void MakeBodies(ScriptMachine& m, EngineState& state, ScriptObject& actor);            // function 592 of an actor: 82771CB8, 82773A78, 82C16608
    void EndBodies(ScriptMachine& m, EngineState& state, ScriptObject& actor);             // function 600: 82771D78, 82773AC0
    void MakePushBody(ScriptMachine& m, EngineState& state, ScriptObject& pawn, bool one); // function 968: with which a person pushes others. 827734A0, 82C16768
    void LeadPushBody(ScriptMachine& m, EngineState& state, ScriptObject& pawn);           // 827737E8, 82C16DF8

    void MakeBody(ScriptMachine& m, EngineState& state, ScriptObject& component, bool led);            // function 324 of a component
    void EndBody(ScriptMachine& m, EngineState& state, ScriptObject& component);                       // function 332
    void HoldBody(ScriptMachine& m, EngineState& state, ScriptObject& component, bool led);            // function 328: led by the game, or free
    void HoldBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool led);               // 8277D8B0: all of a mesh's, whatever is written about each
    void GiveBoneBodies(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool has);          // 827960B8
    void HurryBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool fast);             // 82AFC0D0: they look for others along their way, or not
    void DampBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float linear, float angular); // 82AFC160: how soon they come to rest
    void PushBody(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& push);   // function 412, on the centre of the first body: 82795640, 8278EC50
    void WakeBodies(ScriptMachine& m, EngineState& state, ScriptObject& component);                    // function 448, without the name of a bone
    bool IsAwake(ScriptMachine& m, EngineState& state, ScriptObject& component);                       // function 456, without the name of a bone. 827907C8, 8278EB60
    void SetBlockBodies(ScriptMachine& m, EngineState& state, ScriptObject& component, bool block);    // function 460
    void RenewBodyKind(ScriptMachine& m, EngineState& state, ScriptObject& component);                 // 82790578, 82790410: whom it meets has changed
    void LeadBody(ScriptMachine& m, EngineState& state, ScriptObject& component);                      // function 480: where its component is now
    // 82777F98: the bodies of a mesh's bones to where these are. `all`: also those that are free. `at_once`: without pushing others.
    void LeadBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool all, bool at_once);
    void BlendBones(ScriptMachine& m, ScriptObject& mesh);                                             // 82777EB0: bones that follow their bodies
    void CarryBodies(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const Vector& by, const Rotator& turn); // 82BB4240: those that are free, with their actor

    void RegisterSolidBodies(ScriptMachine& machine, EngineState& state);

    // 8244A048: where a component is without its scale, which goes to the shapes instead.
    Matrix WithoutScale(ScriptMachine& m, ScriptObject& component, Vector& scale);
}
