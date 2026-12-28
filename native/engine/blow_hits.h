#pragma once
// What blows and shots have in common: whom or what they hit, and what that does.

#include "fields.h"
#include "world_checks.h"

namespace Native
{
    struct Harm // what somebody or something goes through
    {
        ScriptObject *person = nullptr, *type = nullptr; // who does it, and what kind of harm it is
        uint8_t motion = 0, character = 0, material = 0;
        float charge = 0.0f;
        int32_t amount = 0, reaction = 0;
        bool wards = false;
        Vector speed;
    };
    void HurtSomething(ScriptMachine& m, EngineState& state, ScriptObject& whom, const Harm& harm, const LineHit& hit); // 82B07068

    // 826A34C0: tells an actor that something hurts it. Whether it can hear that
    bool TellHarm(ScriptMachine& m, ScriptObject& whom, int32_t amount, ScriptObject* by, const Vector& place, const Vector& push, ScriptObject* type);

    // 82C23920: the first of the bodies that stand for a person (`parts`) which is on a line
    bool PartsOnLine(ScriptMachine& m, ScriptObject& parts, const Vector& start, const Vector& end, const Vector& extent, LineHit& hit);

    ScriptObject* MatterOfSurface(ScriptMachine& m, ScriptObject* material); // function 340: what it is made of
    ScriptObject* AsInWorld(ScriptMachine& m, EngineState& state, ScriptObject& surface); // 82BF53B0: the kind of it that belongs to the world that is there now
    ScriptObject* KnownAt(ScriptMachine& m, EngineState& state, const LineHit& hit); // 82BF5088: what the title knows about what a line meets, water included
    ScriptObject* KnownHere(ScriptMachine& m, EngineState& state, ScriptObject* matter); // 82BF5328, 82BF53B0: what the title knows about it, in the world that is there now
}
