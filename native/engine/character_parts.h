#pragma once
// What the states of a character (character_states.h) have in common, for the files that they are written in.

#include "fields.h"

#include <functional>
#include <vector>

namespace Native
{
    struct Pose;
}

namespace Native::Persons
{
    constexpr double kLittle = 0.0001;
    constexpr float kPlainStep = 0.2f; // seconds from one pose to the next

    // ---- Actions ----

    bool IsOver(ScriptMachine& m, ScriptObject& action);
    bool MinerFlinches(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action);   // 82BDAD08: the same for a miner
    bool FlinchInPassing(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action); // 82BCB6B0: a blow shows while a person does something else. Whether the state has a use for the action
    void Finish(ScriptMachine& m, ScriptObject* action, bool well = true); // functions 324 and 328
    void Begin(ScriptMachine& m, ScriptObject& stage, ScriptObject& action); // 82A9C040
    ScriptObject*& ActionOf(ScriptMachine& m, ScriptObject& stage);

    // ---- Persons ----

    // The mesh, the person and the stage that a state belongs to; none of them if somebody is missing.
    struct Whose
    {
        ScriptObject *stage = nullptr, *mesh = nullptr, *person = nullptr;
        explicit operator bool() const { return person != nullptr; }
    };
    Whose WhoseIs(ScriptMachine& m, ScriptObject& state, const char16_t* person = u"SHGame.SHPawn");
    ScriptObject* TitleMesh(ScriptMachine& m, ScriptObject* mesh);

    bool WantsToMove(ScriptMachine& m, ScriptObject& person);                   // 82BE92A0
    bool Strafes(ScriptMachine& m, ScriptObject& person);                       // function 1484: the legs go to the side
    bool Falls(ScriptMachine& m, EngineState& state, ScriptObject& person);     // function 1480: somebody with nothing below them starts to fall
    ScriptObject* CameraOf(ScriptMachine& m, ScriptObject& person);             // an SHGame.SHPlayerCamera, or null
    float DegreesTo(const Rotator& from, const Rotator& to);                    // 82B91F78: how far to turn, to the right if positive
    Vector AimOf(ScriptMachine& m, const EngineState& state, ScriptObject& attack); // function 348 of an attack: where it goes to
    Vector FlatUnit(const Vector& v); // its direction on the ground
    void MakeRoom(ScriptMachine& m, EngineState& engine, ScriptObject& person, const Vector& safe); // 82BACFC8, character_doors.cpp
    float SwapRadius(ScriptMachine& m, EngineState& engine, ScriptObject& person, float radius); // 82BEA2D8, character_points.cpp: how wide they were before
    void PlaceMesh(ScriptMachine& m, EngineState& engine, ScriptObject& mesh, bool always = false); // 82BAE6C8, character_stays.cpp. `always`: whatever it is told
    Vector Ahead(const Rotator& r);                                             // 8234FF38
    void TurnTo(ScriptMachine& m, EngineState& state, ScriptObject& person, const Rotator& to); // 826BF0B8
    // A part of a turn to a direction, half of one in 0.3 seconds; true if it is over. `ahead_first`: in which order the original adds up.
    bool TurnTowards(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& to, float seconds, bool ahead_first);
    // Which of an animation for blows from the front, left and right, and from the back, left and right, fits one that comes from there.
    size_t SideOfBlow(float ahead, float right, bool from_left_hand);

    // ---- Turning on the spot ----

    enum Turn : uint8_t
    {
        kStill,
        kRight,     // with an animation
        kFarRight,  // by more than 90 degrees
        kLeft,
        kFarLeft,
        kSliding,   // without one
    };
    struct TurnWish
    {
        Members turn; // a TurnInfo
        ScriptObject* tree = nullptr;   // the branch with the animations
        ScriptObject* action = nullptr; // what asks for it, or null: to where the body points
        float time = 0.0f;              // for half a circle
        bool strafes = false, moves = false, may_slide = false, slides = false; // `slides`: never with an animation
        const Rotator* to = nullptr;    // where to, if neither the action nor the body says so
        ScriptName link = {};           // the child of the branch, or "Turn"
    };
    void StartTurn(ScriptMachine& m, EngineState& state, ScriptObject& person, const TurnWish& wish);                       // 82BE9750
    bool GoOnTurning(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& turn, float seconds);       // 82BE9BA8: true if the turn is over
    bool IsEndOfTurn(ScriptMachine& m, const Members& turn, ScriptObject& branch, ScriptObject& node);                      // 82BE9CA0

    // ---- Animations ----

    ScriptName Named(ScriptMachine& m, const char16_t* text);
    ScriptObject* ClassObject(ScriptMachine& m, DefinitionId id); // a class as objects refer to it
    int32_t ChildOf(ScriptMachine& m, ScriptObject& branch, ScriptObject& node); // function 480, 82A9E620: which child leads to a node, or -1
    ScriptName LinkTo(ScriptMachine& m, ScriptObject& branch, ScriptObject& node); // and its name
    // Whether a stage goes on with the first child of a branch.
    bool ShowsFirst(ScriptMachine& m, ScriptObject& stage, ScriptName branch);

    // ---- Things in the hands ----

    ScriptObject* Held(ScriptMachine& m, ScriptObject& person); // in the first hand, or null
    ScriptName ShownName(ScriptMachine& m, ScriptObject* item); // 82BDC490: what a thing is called for the animations; some have another name while they are switched off

    // The stage that a node is on, or null; its first child of a kind that plays a sequence, or all of them. Functions 524 and 496 of a branch: 82A9F338, 82A9EF20
    ScriptObject* StageAbove(ScriptMachine& m, ScriptObject& node);
    ScriptObject* StageOn(ScriptMachine& m, ScriptObject& node); // 82A9A420: the node itself, if it is a stage, or the one it is on
    ScriptObject* FirstSequence(ScriptMachine& m, ScriptObject& branch, int32_t child);
    ScriptObject* FirstBelow(ScriptMachine& m, ScriptObject& branch, int32_t child, const char16_t* cls); // of another kind of node
    std::vector<ScriptObject*> NodesBelowChild(ScriptMachine& m, ScriptObject& branch, int32_t child, const char16_t* cls); // of another kind
    ScriptObject* ShownSequence(ScriptMachine& m, ScriptObject& tree, int32_t child); // function 532, 82A9F480: like FirstSequence, but only where the pose comes from
    std::vector<ScriptObject*> SequencesBelow(ScriptMachine& m, ScriptObject& branch, int32_t child);
    float LongestBelow(ScriptMachine& m, const EngineState& state, ScriptObject& branch, int32_t child); // function 504, 82A9E8D0: how long the longest of them plays
    void SetRate(ScriptMachine& m, ScriptObject& branch, int32_t child, float rate); // function 508, 82A9EA70: of all those
    Matrix BoneAt(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node, ScriptName name, float seconds); // 82BB3438: where an animation has a bone at a moment, as the mesh sees it
    Matrix BoneAt(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node, int32_t bone, float seconds, bool with_root = true); // without the root: what other bones do in relation to it
    float SwapHeight(ScriptMachine& m, EngineState& engine, ScriptObject& person, float height); // 82BEA1D0: how high they were before; their feet stay where they are. character_paths.cpp
    int32_t ShownChild(ScriptMachine& m, ScriptObject& branch); // the child that a branch shows if its stage went over to it last, or -1
    bool IsCalled(ScriptMachine& m, ScriptObject& branch, int32_t child, const char16_t* name); // 82A85D68
    // Function 1448 of a person, 82C19040: something hurts them. Who decides for them hears of it. `tell` fills in what it is (SHGame.SHTypes.PawnDamageInfo).
    void HurtPerson(ScriptMachine& m, EngineState& engine, ScriptObject& person, const std::function<void(const Members&)>& tell);
    // Function 472: goes to the child with a name.
    void PlayChild(ScriptMachine& m, EngineState& engine, ScriptObject& branch, const char16_t* child, float seconds, bool anew);
    void TakeSequences(ScriptMachine& m, const EngineState& state, ScriptObject& tree, int32_t child); // function 540, character_stays.cpp
    void StopIgnoring(ScriptMachine& m, ScriptObject& mesh, const ScriptObject& actor); // function 696, 82A98850: it is in the way of a mesh again
    // One of the animations below a child, but not the last one again if there are others; the lists above it go there. Null if there is none.
    enum class Choice
    {
        Harm,   // 82BCFA10: at random
        Strike, // 82BC2AE0: by EngineState::strikes
        AnyStrike, // the same for a state that does not remember the child
    };
    ScriptObject* ChooseOne(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, int32_t child, Choice how);
    // 82BACBC8: when the animation of a node tells the title about something (SHGame.AnimNotifySHInfo), or `otherwise`.
    float ToldAt(ScriptMachine& m, ScriptObject& node, uint8_t info, float otherwise);

    // ---- Blows, character_attack.cpp ----

    ScriptObject* BlowIn(ScriptMachine& m, ScriptObject& node); // 82BACC80: what an animation says about the blow in it (SHGame.AnimNotifyAttackInfo), or null
    float ByDifficulty(ScriptMachine& m, EngineState& engine, ScriptObject& person, const char16_t* list, float otherwise); // an entry of one of a person's lists for each difficulty. 82BACD98, 82BACCF8
    float RateOfBlow(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& node, bool tires); // 82BACE38: how fast somebody strikes, by how tired they are and how hard the game is
    BoneAtom RootAt(ScriptMachine& m, ScriptObject& mesh, ScriptObject& sequence, float seconds); // 826FFC70: where an animation has the root bone at a moment
    void SetBlendTarget(ScriptMachine& m, ScriptObject& blend, float to, float seconds); // function 464 of a node that blends two, 824ED890. character_points.cpp

    // ---- States that a person leaves again ----

    // Their functions; each may be null: 328 it begins, 308 a frame of it, 332 it ends, 336 an animation came to its end, 412 whether it deals with an action itself,
    // 404 what the person may not do meanwhile.
    struct Act
    {
        const char16_t* cls;
        void (*enter)(ScriptMachine&, EngineState&, ScriptObject& state);
        void (*tick)(ScriptMachine&, EngineState&, ScriptObject& state, float seconds);
        void (*leave)(ScriptMachine&, EngineState&, ScriptObject& state);
        void (*hears_of_end)(ScriptMachine&, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node); // or null
        bool (*takes)(ScriptMachine&, EngineState&, ScriptObject& state, ScriptObject* action); // or null: nothing
        uint32_t (*forbids)(ScriptMachine&, ScriptObject& state);
        const char16_t* over = u"bTransitionFinished"; // what says that it has come to its end (function 408), or null: its InternalState is 0
        void (*moves)(ScriptMachine&, EngineState&, ScriptObject& state, float seconds) = nullptr; // 316: after the pose of its mesh is made, where that takes the person
    };
    const Act* ActOf(ScriptMachine& m, ScriptObject& state); // or null: another kind of state

#define NATIVE_ACT(Name)                                                                                                                              \
    void Enter##Name(ScriptMachine& m, EngineState& engine, ScriptObject& state);                                                                     \
    void Leave##Name(ScriptMachine& m, EngineState& engine, ScriptObject& state);                                                                     \
    void Name##HearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node); \
    bool Name##Takes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action);
    NATIVE_ACT(Fall) // character_acts.cpp
    NATIVE_ACT(WeaponChange) // character_hands.cpp
    NATIVE_ACT(Reload)
    NATIVE_ACT(Drop)
    NATIVE_ACT(Stun) // character_stays.cpp
    NATIVE_ACT(Gesture)
    NATIVE_ACT(Hide)
    NATIVE_ACT(PickUp) // character_items.cpp
    NATIVE_ACT(Damage) // character_harm.cpp
    NATIVE_ACT(Death) // character_deaths.cpp
    NATIVE_ACT(Attack) // character_attack.cpp
    NATIVE_ACT(Door) // character_doors.cpp
    NATIVE_ACT(CloseCombat) // character_contests.cpp
    NATIVE_ACT(LocomotionStyle) // character_acts.cpp
    NATIVE_ACT(ActionPoint) // character_points.cpp
    NATIVE_ACT(Fire) // character_fire.cpp
    NATIVE_ACT(Push) // character_pushes.cpp
    NATIVE_ACT(Slide) // character_slides.cpp
    NATIVE_ACT(Trajectory) // character_paths.cpp
    NATIVE_ACT(Dodge) // character_dodges.cpp
    // character_monsters.cpp; the habits of a flirt and of Napier, and a ferryman's blow, hear or take less than the others
    NATIVE_ACT(AttackBogeyman)
    NATIVE_ACT(AttackFerryman)
    NATIVE_ACT(AttackFlirt)
    NATIVE_ACT(AttackMiner)
    NATIVE_ACT(MinerJump) // character_miners.cpp; without -Takes
    NATIVE_ACT(MinerCrawl) // without -Takes
    NATIVE_ACT(AttackName)
    NATIVE_ACT(SpecialFlirt)
    NATIVE_ACT(SpecialNapier)
    NATIVE_ACT(SpecialScreamer)
    NATIVE_ACT(SpecialShadow)
    NATIVE_ACT(AttackNPC) // character_enemies.cpp
    NATIVE_ACT(AttackScreamer)
    NATIVE_ACT(Locomotion) // character_walks.cpp; no `LocomotionTakes`, but `LocomotionAnswers` in walks.h
    NATIVE_ACT(Ride) // character_rides.cpp; `RideTakes`: whether an action is dealt with already and leads nowhere
#undef NATIVE_ACT
    void TickFall(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickWeaponChange(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickReload(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickDrop(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickPickUp(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickDamage(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickDeath(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    // 82BD0170: somebody who is on the ground does not get up any more. `action`: what struck them down, or null.
    void DieLying(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject* action);
    void TickAttack(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickDoorState(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickCloseCombat(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void PlaceByCloseCombat(ScriptMachine& m, EngineState& engine, ScriptObject& state); // function 320: once the pose of the mesh is made
    void TickLocomotionStyle(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void PoseOfActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state, Pose& pose); // function 312: once the pose of its stage is made
    void PlaceByActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state);            // function 320: once the pose of the mesh is made
    void TeleportActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state, bool stops);                    // the person is somewhere else at once. `stops`: and does nothing more there
    uint32_t ActionPointForbids(ScriptMachine& m, ScriptObject& state);
    uint32_t DoorForbids(ScriptMachine& m, ScriptObject& state);
    void MoveByAttack(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    bool AttackMayBegin(ScriptMachine& m, ScriptObject& action);
    void TickAttackBogeyman(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickAttackFlirt(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickAttackMiner(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickMinerCrawl(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void EnterMoveShadeMass(ScriptMachine& m, EngineState& engine, ScriptObject& state);
    void TickMoveShadeMass(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickAttackName(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickSpecialScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickAttackNPC(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickAttackScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void MoveByAttackFlirt(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void MoveByAttackNPC(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void MoveByAttackScreamer(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void AttackBogeymanHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& note);
    void AttackNameHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& note);
    void TickTrajectory(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void PoseOfTrajectory(ScriptMachine& m, EngineState& engine, ScriptObject& state, Pose& pose); // function 312: once the pose of its stage is made
    void DieOnPath(ScriptMachine& m, EngineState& engine, ScriptObject& state); // function 396
    uint32_t TrajectoryForbids(ScriptMachine& m, ScriptObject& state);
    void TickSlide(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    uint32_t SlideForbids(ScriptMachine& m, ScriptObject& state);
    void DieSliding(ScriptMachine& m, EngineState& engine, ScriptObject& state);   // function 396
    void PlaceBySlide(ScriptMachine& m, EngineState& engine, ScriptObject& state); // function 320: once the pose of the mesh is made
    void TickPush(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TellBoth(ScriptMachine& m, EngineState& engine, ScriptObject& action); // 82BA2E60, character_points.cpp: who uses something, and what is used, hear that it begins
    void TickRide(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickFire(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    void TickLocomotion(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds);
    uint32_t FireForbids(ScriptMachine& m, ScriptObject& state);
    bool FireMayBegin(ScriptMachine& m, ScriptObject& action);
    uint32_t DamageForbids(ScriptMachine& m, ScriptObject& state);
    uint32_t PickUpForbids(ScriptMachine& m, ScriptObject& state);
    // Whether a state may begin for an action (function 416). `above`: the stage above its own.
    bool PickUpMayBegin(ScriptMachine& m, ScriptObject& state, ScriptObject& action);
    bool DamageMayBegin(ScriptMachine& m, ScriptObject& state);
    bool AboveDoes(ScriptMachine& m, ScriptObject& above, ScriptObject& action); // 82A9C788: that one or one further up already does it, or it is over
    uint32_t DropForbids(ScriptMachine& m, ScriptObject& state);
    uint32_t GestureForbids(ScriptMachine& m, ScriptObject& state);
    void EnterNamedGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state);
    void LeaveNamedGesture(ScriptMachine& m, EngineState& engine, ScriptObject& state);
    void NamedGestureHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node);
    bool NamedGestureTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action);

    // Function 400 of a state, for a note (animation_notes.h) that an animation on its stage has come to. character_notes.cpp
    void StateHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& note, ScriptObject& node);
    void StandHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state);                 // 82BE8E10, character_states.cpp: of the end of a turn
    void DamageHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state);                // 82BCE778, character_harm.cpp: that somebody lies on the ground soon
    void SwapHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& node); // 82BDDF00, character_items.cpp: of the moment between two things
    void HearsWhenUsed(ScriptMachine& m, EngineState& engine, ScriptObject* what, ScriptName note);  // interface function 28 of what can be used, character_points.cpp
    // Function 512 of a branch, 82A9EB48: everything below a child goes to a part of its length.
    void GoToPart(ScriptMachine& m, EngineState& engine, ScriptObject& branch, int32_t child, float part, bool notifies);

    void EnterBlock(ScriptMachine& m, EngineState& state, ScriptObject& block); // SHGame.AnimStateBlock, in character_acts.cpp
    void TickBlock(ScriptMachine& m, EngineState& state, ScriptObject& block, float seconds);
    void LeaveBlock(ScriptMachine& m, EngineState& state, ScriptObject& block);
    void BlockHearsOfEnd(ScriptMachine& m, ScriptObject& block, ScriptObject& branch, ScriptObject& node);
    bool BlockKeeps(ScriptMachine& m, ScriptObject& block, ScriptObject* action); // the beginning of function 408: whether it keeps an action until later
}
