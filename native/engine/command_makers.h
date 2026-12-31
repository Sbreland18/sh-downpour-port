#pragma once
// What a mind can tell its body to do (ai_commands.h), made one by one: for behaviours, and for the steps of level scripts that give orders.

#include "behaviour_parts.h"
#include "conditions.h"

namespace Native::Behaviours
{
    inline ScriptObject& New(const Behaviour& b, const char16_t* cls) { return MakeThought(b.m, b.state, cls); }

    inline ScriptObject& ForAWhile(const Behaviour& b, const char16_t* cls, ScriptObject* target, float seconds)
    {
        ScriptObject& command = New(b, cls);
        Field<ScriptObject*>(b.m, command, u"m_Target") = target;
        Field<float>(b.m, command, u"m_MinimalDuration") = Field<float>(b.m, command, u"m_MaximalDuration") = seconds;
        return command;
    }
    inline ScriptObject& LookAt(const Behaviour& b, ScriptObject* target, float seconds) { return ForAWhile(b, u"SHGameAI.SHAICommandLookAt", target, seconds); } // 82CB01A8
    inline ScriptObject& TurnAt(const Behaviour& b, ScriptObject* target, float seconds) { return ForAWhile(b, u"SHGameAI.SHAICommandTurnAt", target, seconds); } // 82CB0138
    inline ScriptObject& TurnWithSteps(const Behaviour& b, ScriptObject* target) // 82CB1298
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandTurnAnimated");
        Field<ScriptObject*>(b.m, command, u"m_Target") = target, Field<float>(b.m, command, u"m_MinimalDuration") = 0.0f;
        return command;
    }
    inline ScriptObject& Wait(const Behaviour& b, float seconds) // 82CB0218
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandWait");
        Field<float>(b.m, command, u"m_WaitTime") = seconds;
        return command;
    }
    inline ScriptObject& Attack(const Behaviour& b, ScriptObject* target, ScriptName weapon, uint8_t type, const char16_t* cls = u"SHGameAI.SHAICommandAttack") // 82CB0C28
    {
        ScriptObject& command = New(b, cls);
        Field<ScriptObject*>(b.m, command, u"m_Target") = target, Field<ScriptName>(b.m, command, u"m_Weapon") = weapon;
        Field<uint8_t>(b.m, command, u"m_Type") = type, Field<float>(b.m, command, u"m_MinimalDelayAfterAttack") = 0.0f;
        return command;
    }
    inline ScriptObject& Gesture(const Behaviour& b, ScriptName name, ScriptObject* target) // 82B12528
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandGesture");
        Field<ScriptName>(b.m, command, u"m_ID") = {}, Field<int32_t>(b.m, command, u"m_Priority") = 1, Field<bool>(b.m, command, u"m_Generic") = true;
        Field<ScriptName>(b.m, command, u"m_AnimName") = name, Field<ScriptObject*>(b.m, command, u"m_Target") = target;
        Field<bool>(b.m, command, u"m_FullBodyAnimation") = true;
        return command;
    }
    inline ScriptObject& Interact(const Behaviour& b, ScriptObject* agent) // 82CB0560
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandInteract");
        Field<ScriptObject*>(b.m, command, u"m_Interaction") = agent;
        return command;
    }

    // A command that is a request to a service; `to_all`: to those that all minds share. 82CB1408, 82CB1468
    inline ScriptObject& Request(const Behaviour& b, ScriptObject& request, bool to_all)
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandRequest");
        Field<ScriptObject*>(b.m, command, u"m_ServiceRequest") = &request, Field<uint8_t>(b.m, command, u"m_TargetType") = to_all;
        return command;
    }
    inline ScriptObject& ToRemember(const Behaviour& b, ScriptName name, ScriptObject* what)
    {
        ScriptObject& request = New(b, u"SHGameAI.SHAIServiceRequestMemoryInsert"); // 82C1EC18
        Field<ScriptName>(b.m, request, u"m_ServiceID") = b.m.NameFrom(u"Memory");
        Field<ScriptName>(b.m, request, u"m_IndexToInsert") = name, Field<ScriptObject*>(b.m, request, u"m_ObjectToInsert") = what;
        return Request(b, request, false);
    }

    inline ScriptObject& PathTo(const Behaviour& b, const Vector& place, float longest = 0.0f, float stop = 0.0f, const char16_t* cls = u"SHGameAI.AIReqSpecificPosition") // 82CB1C78
    {
        ScriptObject& request = New(b, cls);
        Field<float>(b.m, request, u"m_MaxPathLength") = longest, Field<float>(b.m, request, u"m_StopInRadius") = stop;
        Field<Vector>(b.m, request, u"m_TargetPosition") = place;
        return request;
    }
    inline ScriptObject& PathToAgent(const Behaviour& b, ScriptObject& agent, float stop) // 82CB1CE0
    {
        ScriptObject& request = PathTo(b, PlaceOf(b.m, agent), 0.0f, stop);
        Field<ScriptObject*>(b.m, request, u"m_Target") = &agent;
        return request;
    }
    inline ScriptObject& Follow(const Behaviour& b, ScriptObject* path, uint8_t speed) // 82CB0AC0
    {
        ScriptObject& command = New(b, u"SHGameAI.AICommandFollowPath");
        Field<ScriptObject*>(b.m, command, u"m_Path") = path, Field<uint8_t>(b.m, command, u"m_Speed") = speed;
        return command;
    }
    inline ScriptObject* WayOf(const Behaviour& b, ScriptObject& request) { return Field<ScriptObject*>(b.m, request, u"m_Path"); }

    // Several commands, one after the other or at the same time
    struct Several
    {
        const Behaviour& b;
        ScriptObject& command;
        HeldCommand held;

        Several(const Behaviour& behaviour, bool together)
            : b(behaviour), command(New(behaviour, together ? u"OurGameAI.AICommandParallel" : u"OurGameAI.AICommandSerial")), held(behaviour.m, &command)
        {
            if (together)
                Field<uint8_t>(b.m, command, u"m_ParallelType") = 0;
        }
        const Several& Must(ScriptObject& part) const { return AddCommand(b.m, command, part, true), *this; } // the whole depends on it
        const Several& And(ScriptObject& part) const { return AddCommand(b.m, command, part, false), *this; }
    };
    inline ScriptObject& Go(const Behaviour& b, ScriptObject& request, uint8_t speed) // 82CB0EF8: finds the way, and goes it
    {
        const Several all(b, false);
        ScriptObject& find = New(b, u"SHGameAI.AICommandFindPath"); // 82CB0E48
        Field<ScriptObject*>(b.m, find, u"m_PathRequest") = &request;
        return all.Must(find).Must(Follow(b, WayOf(b, request), speed)).command;
    }
    inline ScriptObject& Not(const Behaviour& b, ScriptObject& part) // 82A76020: goes well when that does not
    {
        ScriptObject& command = New(b, u"OurGameAI.AICommandNot");
        Hold(b.m, CommandPlace(Inside(b.m, command, u"m_SubCommand")), &part);
        return command;
    }
    inline ScriptObject& AimAt(const Behaviour& b, ScriptObject* target, float seconds) { return ForAWhile(b, u"SHGameAI.SHAICommandAimAt", target, seconds); } // 82CB00C8
    inline ScriptObject& Animate(const Behaviour& b, ScriptName name) // 82CB1120
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandSpecialAnim");
        Field<ScriptName>(b.m, command, u"m_AnimID") = name;
        return command;
    }
    inline ScriptObject& Act(const Behaviour& b, ScriptObject& action) // 82CB0018
    {
        ScriptObject& command = New(b, u"SHGameAI.SHAICommandPawnAction");
        Field<ScriptObject*>(b.m, command, u"m_PawnAction") = &action;
        return command;
    }
}
