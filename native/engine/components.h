#pragma once
// Components in the world: where they are, how large they are, and how they enter, move and leave.

#include "fields.h"

#include <functional>

namespace Native
{
    // From an actor's space to the world's (823A61C0).
    Box BoxMoved(const Box& box, const Matrix& at); // 823EF390: a box around one that a matrix moves
    Matrix ActorToWorld(ScriptMachine& m, ScriptObject& actor);
    float Determinant(const Matrix& a); // 823D4798
    Matrix TurnBack(const Rotator& turn); // 823A63B0: what undoes a turn
    Matrix WorldToActor(ScriptMachine& m, ScriptObject& actor); // function 412: 823A66A0

    // Puts a component into the world for an actor, out of it, or where it belongs now. Each does nothing more than its kind needs.
    void AttachComponent(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject* owner, const Matrix& parent); // 824ABBD0
    void DetachComponent(ScriptMachine& m, EngineState& state, ScriptObject& component, bool returns = false);                                           // 824ABCD0
    void DetachFrom(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& component, bool returns = false); // 826C8AD8: if it is one of the actor's; it `returns` in 826C8B30
    void DetachFromAny(ScriptMachine& m, EngineState& state, ScriptObject& component); // 824ABFF0
    // 82492830, 823EEB10: takes all components of a kind out of the world, then puts them back. For what has to look anew at what is around it
    void RenewAllOf(ScriptMachine& m, EngineState& state, const char16_t* kind);
    void MoveComponent(ScriptMachine& m, EngineState& state, ScriptObject& component); // function 296: its parent is somewhere else now
    void PlaceComponent(ScriptMachine& m, EngineState& state, ScriptObject& component, const Matrix& parent); // 824ABC68: there from now on
    void RenewComponent(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject* owner, const Matrix& parent); // 824AC0A8: enters, or what was marked
    Matrix ScaledPlace(const Vector& scale, const Rotator& rotation, const Vector& place); // 82464488
    ScriptObject* SocketNamed(ScriptMachine& m, ScriptObject* mesh, const char16_t* name);  // 8271B7A0: a named point of a mesh with bones
    // 82712090: where that point of a component's mesh is in the world. False if there is no such point or bone.
    bool SocketOnMesh(ScriptMachine& m, const EngineState& state, ScriptObject& component, const char16_t* name, Matrix& at);
    // 8277E7F8: the corners around a few bodies (an Object.KAggregateGeom) at `world`. False if there are none.
    bool AroundBodies(ScriptMachine& m, const Members& bodies, const Matrix& world, const Vector& scale, Vector& low, Vector& high);
    Matrix BoneInWorld(ScriptMachine& m, ScriptObject& mesh, int32_t bone);                // 8270F928
    bool CanEnter(ScriptMachine& m, const EngineState& state, ScriptObject& component); // function 316: whether there is anything of it to put into the world
    void PutInPlace(ScriptMachine& m, const EngineState& state, ScriptObject& mesh); // 82A98670: a mesh that moves its bones, where its actor is now, without telling anyone
    void UpdateActorComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool only_colliding = false); // function 792

    void RemoveComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor); // function 780: all of them leave the world

    // Something about it changed: it is renewed with its actor's next tick, or now if the actor has none. 824AC150, 824AC210
    enum class Change
    {
        Place,
        Everything,
    };
    void MarkComponent(ScriptMachine& m, EngineState& state, ScriptObject& component, Change change);
    void MeasureComponent(ScriptMachine& m, const EngineState& state, ScriptObject& component); // function 360: how large it is
    bool IsDrawn(ScriptMachine& m, const EngineState& state, ScriptObject& component); // 8244B808: whether the renderer has its own copy of it
    void WhileOutOfWorld(ScriptMachine& m, EngineState& state, ScriptObject& component, const std::function<void()>& change); // 823D3330, 823D3278
    void MarkActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, Change change); // 824AB1B0
    bool ChangeStaticMesh(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject* mesh, bool even_the_same = false); // function 636: 82744F10

    // A component of an actor from now on. 826C8A30
    bool RemoveQuickly(ScriptMachine& m, ScriptObject& from, const char16_t* list, const ScriptObject& what); // 823FD870: all that are it, the last one takes its place
    void RefuseThingsOnGround(ScriptMachine& m, ScriptObject& ground); // grass and stones placed on terrain by themselves: none of the game's levels has any
    void SetLightEnvironment(ScriptMachine& m, EngineState& state, ScriptObject& component, ScriptObject* light); // function 592: 828DB5B8
    void Hide(ScriptMachine& m, EngineState& state, ScriptObject& component, bool hidden);                        // function 580: 8244B990
    void FillFlare(ScriptMachine& m, ScriptObject& flare, bool again); // 828E67E8: the materials of each part of a lens flare
    void AttachToActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* c);
    // Function 284, 824AB558: its components are where it is now. With `later`, as long as the actors have their turns, only what something can
    // run into is there at once, and the rest when all have had them.
    void FollowActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool later = false);
    void LeaveQueue(ScriptMachine& m, EngineState& state, ScriptObject& volume, const char16_t* first); // out of the world's list of such volumes
    void RegisterAttaching(ScriptMachine& machine, EngineState& state);
}
