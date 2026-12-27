#pragma once
// What the states of a character (character_states.h) have in common, for the files that they are written in.

#include "fields.h"

namespace Native::Persons
{
    constexpr double kLittle = 0.0001;
    constexpr float kPlainStep = 0.2f; // seconds from one pose to the next

    // ---- Actions ----

    bool IsOver(ScriptMachine& m, ScriptObject& action);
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
    Vector Ahead(const Rotator& r);                                             // 8234FF38
    void TurnTo(ScriptMachine& m, EngineState& state, ScriptObject& person, const Rotator& to); // 826BF0B8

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
    };
    void StartTurn(ScriptMachine& m, EngineState& state, ScriptObject& person, const TurnWish& wish);                       // 82BE9750
    bool GoOnTurning(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& turn, float seconds);       // 82BE9BA8: true if the turn is over
    bool IsEndOfTurn(ScriptMachine& m, const Members& turn, ScriptObject& branch, ScriptObject& node);                      // 82BE9CA0

    // ---- Animations ----

    ScriptName Named(ScriptMachine& m, const char16_t* text);
    int32_t ChildOf(ScriptMachine& m, ScriptObject& branch, ScriptObject& node); // function 480, 82A9E620: which child leads to a node, or -1
    ScriptName LinkTo(ScriptMachine& m, ScriptObject& branch, ScriptObject& node); // and its name
    // Whether a stage goes on with the first child of a branch.
    bool ShowsFirst(ScriptMachine& m, ScriptObject& stage, ScriptName branch);

    // ---- States (character_acts.cpp) ----

    void EnterFall(ScriptMachine& m, ScriptObject& fall); // SHGame.AnimStateFall
    void TickFall(ScriptMachine& m, EngineState& state, ScriptObject& fall);
    void LeaveFall(ScriptMachine& m, EngineState& state, ScriptObject& fall);
    void FallHearsOfEnd(ScriptMachine& m, ScriptObject& fall, ScriptObject& stage, ScriptObject& branch, ScriptObject& node);
    bool FallTakes(ScriptMachine& m, EngineState& state, ScriptObject& fall, ScriptObject* action); // function 412: whether it deals with an action itself

    void EnterBlock(ScriptMachine& m, EngineState& state, ScriptObject& block); // SHGame.AnimStateBlock
    void TickBlock(ScriptMachine& m, EngineState& state, ScriptObject& block, float seconds);
    void LeaveBlock(ScriptMachine& m, EngineState& state, ScriptObject& block);
    void BlockHearsOfEnd(ScriptMachine& m, ScriptObject& block, ScriptObject& branch, ScriptObject& node);
    bool BlockKeeps(ScriptMachine& m, ScriptObject& block, ScriptObject* action); // the beginning of function 408: whether it keeps an action until later
}
