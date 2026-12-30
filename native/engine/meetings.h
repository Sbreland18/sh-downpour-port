#pragma once
// Solid things that run into each other: who hears of it, and what comes of it. The solid bodies' own part is in solid_world.h.

#include "slides.h"

#include <array>
#include <vector>

namespace Native
{
    struct Meeting
    {
        std::array<SolidSide, 2> sides;
        std::array<bool, 2> hears{}; // which of the two wants to know (Engine.PrimitiveComponent.bNotifyRigidBodyCollision)
        std::vector<SolidTouch> touches; // the normals point from the second to the first
    };
    // Something that the body with which a person pushes others (Engine.Pawn.PhysicsPushBody) is in
    struct Shove
    {
        ScriptObject* person = nullptr;
        SolidSide what;
        std::vector<SolidTouch> touches;
    };

    // 8276F7C0: what has met in the last step of the solid bodies
    void FindMeetings(ScriptMachine& m, EngineState& state, std::vector<Meeting>& meetings, std::vector<Shove>& shoves);
    // 827A7E38: everybody hears of it
    void TellOfMeetings(ScriptMachine& m, EngineState& state, const std::vector<Meeting>& meetings, const std::vector<Shove>& shoves);

    // Function 608 of an actor: what it does about it
    void HearMeeting(ScriptMachine& m, EngineState& state, ScriptObject& actor, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches);

    // ---- SHGame.SHPhysEffectsManager: what is heard and seen of small things that fall ----

    struct Rests // for so many seconds after a blow, or after it has slid, nothing new is heard of a thing
    {
        float blow = 0.05f, slide = 1.0f;
    };
    void ShowFall(ScriptMachine& m, EngineState& state, ScriptObject& effects, ScriptObject& actor, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches, const Rests& rests = {}); // 82B94778
    void StopFallsIn(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptObject& level);           // 82B95610: those of a level that goes
    void StopAllFalls(ScriptMachine& m, EngineState& state, ScriptObject& effects);                                    // 82B95040
    void TickFalls(ScriptMachine& m, EngineState& state, ScriptObject& effects, float seconds); // 82B94DD8
}
