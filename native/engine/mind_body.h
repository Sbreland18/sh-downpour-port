#pragma once
// What a character's mind wants of the body (SHGameAI.SHAIServiceResources): its parts belong to one request at a time, and what is asked for becomes
// something that the person does (OurGameFramework.PawnAction), a place to look at and a way to go.

#include "fields.h"
#include "world_checks.h"

#include <optional>
#include <vector>

namespace Native::Minds
{
    // 82CB75E8: whether nothing is in the way. `others`: agents of people who count even where the level's boxes do not find them.
    bool IsFree(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& from, const Vector& to, const Vector& extent, uint32_t flags, LineHit& hit, const ScriptArray* others = nullptr);
}

namespace Native
{
    void TickResources(ScriptMachine& m, EngineState& state, ScriptObject& service, bool late); // 82CE2310, 82CE26F8; 82CEA940, 82CEACA8: the turn of a player's
    // 82CE6440: something that a person is to do, and the request that is over when it is done
    void Undertake(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request, ScriptObject& action);
    // Function 352, 82CE7CB8, in mind_deeds.cpp: what somebody does to carry out a command, or null
    ScriptObject* DeedFor(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject* command);

    float AlongCurve(const Members& curve, float at); // 82C77170: of an SHGameAI.SHAIUtilities.Curve2D

    void AimBody(ScriptMachine& m, EngineState& state, ScriptObject& service);        // 82CEBF48: a player who aims with the mark in the middle of the picture
    void TurnBlow(ScriptMachine& m, EngineState& state, ScriptObject& service);   // 82CEB660: a blow that begins follows the stick

    // Who or what is hit from a place in a direction
    struct Target
    {
        ScriptObject* who = nullptr;
        Vector direction, place;
    };
    std::vector<ScriptObject*> NearPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, float radius); // function 1420, 82C18AE0: the actors around somebody, without them
    struct TargetRules
    {
        const char16_t *kind, *angle, *distance, *ratio; // variables of the service
        std::optional<float> reach = {};                 // instead of the variable for the distance
    };
    Target FindTarget(ScriptMachine& m, EngineState& state, ScriptObject& service, const Vector& from, const Vector& toward, const TargetRules& rules); // 82CEB178
    Vector WeakSpotOf(ScriptMachine& m, const EngineState& state, ScriptObject& agent); // function 320 of an agent, 82CBC3F0 and 82C79980: what one aims at. Some have a weak spot.
    Vector WayOfBlow(ScriptMachine& m, ScriptObject& service, uint8_t usual, uint8_t control); // 82CB68C0
}
