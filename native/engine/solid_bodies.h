#pragma once
// The solid bodies of the game's things: what each is made of, when it is made and removed, and how it follows its component.

#include "fields.h"
#include "solid_world.h"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>

namespace Native
{
    struct SolidBodies
    {
        SolidWorld world;
        std::unordered_map<const ScriptObject*, SolidWorld::Id> of; // by the Engine.RB_BodyInstance
        std::unordered_map<const ScriptObject*, uint32_t> families; // by the Engine.PhysicsAssetInstance
        uint32_t last_family = 0;
        std::unordered_map<const ScriptObject*, SolidWorld::Id> joints, springs; // by the Engine.RB_ConstraintInstance, and by the RB_BodyInstance (solid_joints.h)
        std::unordered_map<const ScriptObject*, SolidWorld::Id> pushes; // the joints of things that somebody pushes, by the SHGame.PushableObject (pushed_things.h)
        std::unordered_map<const ScriptObject*, std::array<SolidWorld::Id, 3>> slides; // those that hold somebody who slides upright, by the SHGame.AnimStateSlide (slides.h)
        std::unordered_map<const ScriptObject*, SolidWorld::Id> walls; // by the Engine.Model of a level
        std::map<SolidWorld::Id, ScriptObject*> cloths; // the Engine.SkeletalMeshComponent of each cloth (cloths.h)
        // For a body that something else made: it is made again from its component, and this says what is different about it. Without this it is refused.
        std::function<void(const ScriptObject& instance, SolidBody& body)> adopt;
    };

    SolidBodies& BodiesOf(EngineState& state);              // which begin with the first
    uint32_t KindOfChannel(uint8_t channel);                // 827706D0: what something in an Engine.PrimitiveComponent.ERBCollisionChannel is
    uint32_t KindsOfChannels(const Members& channels);      // and what it meets, from an RBCollisionChannelContainer

    // The body that an Engine.RB_BodyInstance stands for; 0 if it has none.
    SolidWorld::Id BodyOf(ScriptMachine& m, EngineState& state, ScriptObject* instance);

    ScriptObject* FirstBody(ScriptMachine& m, ScriptObject& component); // function 476, 8278E350, 82790B78: the instance of its root, if there is a body for it

    ScriptObject* MatterOf(ScriptMachine& m, const EngineState& state, ScriptObject& instance); // 8277C378: its Engine.PhysicalMaterial

    void MakeWalls(ScriptMachine& m, EngineState& state, const Level& level); // 827A5020: the body of a level's own walls, if it has any
    void EndWalls(EngineState& state, const Level& level);

    void MakeBodies(ScriptMachine& m, EngineState& state, ScriptObject& actor);            // function 592 of an actor: 82771CB8, 82773A78, 82C16608
    void EndBodies(ScriptMachine& m, EngineState& state, ScriptObject& actor);             // function 600: 82771D78, 82773AC0
    void MakePushBody(ScriptMachine& m, EngineState& state, ScriptObject& pawn, bool one); // function 968: with which a person pushes others. 827734A0, 82C16768
    void LeadPushBody(ScriptMachine& m, EngineState& state, ScriptObject& pawn);           // 827737E8, 82C16DF8

    void MakeBody(ScriptMachine& m, EngineState& state, ScriptObject& component, bool led);            // function 324 of a component
    void EndBody(ScriptMachine& m, EngineState& state, ScriptObject& component);                       // function 332
    void HoldBody(ScriptMachine& m, EngineState& state, ScriptObject& component, bool led);            // function 328: led by the game, or free
    void HoldBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool led);               // 8277D8B0: all of a mesh's, whatever is written about each
    void HoldBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh); // the loop of 82B2FE1C: only the animation moves each body that may be held
    void GiveBoneBodies(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool has);          // 827960B8
    void HurryBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool fast);             // 82AFC0D0: they look for others along their way, or not
    void EaseBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName bone); // 8277D2E8: that bone and all that it carries push nobody any more
    void DampBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float linear, float angular); // 82AFC160: how soon they come to rest
    void PushBody(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& push);   // function 412, on the centre of the first body: 82795640, 8278EC50
    // The same at a place in the world (the centre if that is 0) and on the body of a bone. `speed`: how much faster it gets, however heavy it is.
    void PushBodyAt(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& push, const Vector& place, ScriptName bone, bool speed);
    struct BodyForce
    {
        Vector push, turn; // in newtons and newton metres
    };
    // Function 424, 8278F6E0 and 82795B80: forces for the next step on all bodies that are free, by where they are and how fast (in metres).
    void PushBodies(ScriptMachine& m, EngineState& state, ScriptObject& component, const std::function<std::optional<BodyForce>(const Vector& place, const Vector& speed)>& force);
    bool HasFreeBody(ScriptMachine& m, EngineState& state, ScriptObject& component); // one that is not its bones'
    // 8278D430: a sudden push from a place on all bodies that are free and that near
    void PushBodiesFrom(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& from, float radius, float strength, bool weaker, bool speed);
    void WakeBodies(ScriptMachine& m, EngineState& state, ScriptObject& component, bool awake = true); // functions 448 and 452, without the name of a bone
    bool IsAwake(ScriptMachine& m, EngineState& state, ScriptObject& component);                       // function 456, without the name of a bone. 827907C8, 8278EB60
    void SetBlockBodies(ScriptMachine& m, EngineState& state, ScriptObject& component, bool block);    // function 460
    void RenewBodyKind(ScriptMachine& m, EngineState& state, ScriptObject& component);                 // 82790578, 82790410: whom it meets has changed
    void LeadBody(ScriptMachine& m, EngineState& state, ScriptObject& component);                      // function 480: where its component is now
    // 82777F98: the bodies of a mesh's bones to where these are. `all`: also those that are free. `at_once`: without pushing others.
    void LeadBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh, bool all, bool at_once);
    void BlendBones(ScriptMachine& m, EngineState& state, ScriptObject& mesh);                                       // 82777EB0: bones that follow their bodies
    void CarryBodies(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const Vector& by, const Rotator& turn); // 82BB4240: those that are free, with their actor

    void SetSpeed(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& velocity, bool further); // function 428: of those that are free. 82790C10, 8278E370
    void SetSpin(ScriptMachine& m, EngineState& state, ScriptObject& component, const Vector& spin, bool further);      // function 432. 82790D20, 8278E510

    // body_moves.cpp
    void FollowBody(ScriptMachine& m, EngineState& state, ScriptObject& actor);                  // function 628, 82771DE0: an actor goes where its body is
    void PullBody(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds);     // 82772470: a gravity of its own, and water that slows it
    void MoveWithBody(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds); // function 584, 82772A28

    void RegisterSolidBodies(ScriptMachine& machine, EngineState& state);

    // 8244A048: where a component is without its scale, which goes to the shapes instead.
    Matrix WithoutScale(ScriptMachine& m, ScriptObject& component, Vector& scale);
}
