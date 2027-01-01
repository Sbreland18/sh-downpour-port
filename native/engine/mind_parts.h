#pragma once
// What the files about the services of a character's mind (mind_services.h) have in common.

#include "sequences.h"
#include "thinking.h"

namespace Native::Minds
{
    enum Answer : uint8_t { kWaiting = 0, kDone = 1, kFailed = 2 }; // m_Status of a request (OurGameAI.AIServiceRequest)

    inline ScriptObject& The(ScriptMachine& m, ScriptObject* o)
    {
        if (!o)
            throw ScriptError("something that a service of a mind needs is not there");
        return *m.Use(o);
    }
    inline ScriptObject& Needed(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return The(m, Field<ScriptObject*>(m, o, name)); }
    inline bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }
    inline uint8_t& Status(ScriptMachine& m, ScriptObject& request) { return Field<uint8_t>(m, request, u"m_Status"); }
    inline void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

    // The mind that a service or another thing belongs to
    struct Mind
    {
        ScriptMachine& m;
        ScriptObject& part;

        ScriptObject* Find(const char16_t* name, const char16_t* cls) const
        {
            return Steps::As(m, ServiceOf(m, Needed(m, Needed(m, part, u"m_BrainWrapper"), u"m_Services"), name), cls);
        }
        ScriptObject& Memory() const { return The(m, Find(u"Memory", u"SHGameAI.SHAIServiceMemory")); }             // 82C03C70
        ScriptObject& State() const { return The(m, Find(u"State", u"SHGameAI.SHAIServiceState")); }                // 82D03908
        ScriptObject& Resources() const { return The(m, Find(u"Resources", u"SHGameAI.SHAIServiceResources")); }    // 82D037E8
        ScriptObject& Navigation() const { return The(m, Find(u"Navigation", u"SHGameAI.SHAIServiceNavigation")); } // 82D04D88
        ScriptObject& Bridge() const { return The(m, Steps::As(m, Field<ScriptObject*>(m, Needed(m, part, u"m_BrainWrapper"), u"m_Bridge"), u"SHGame.SHAIGameSpecificBridge")); } // 82D060D8
    };

    // What the body is asked to do (SHGameAI.SHAIServiceResources): something has the request in hand (m_Req), or it is as in the last frame (m_Act).
    inline ScriptObject* Wanted(ScriptMachine& m, ScriptObject& resources, const char16_t* which)
    {
        ScriptObject& holder = Needed(m, resources, which);
        return Field<ScriptObject*>(m, holder, Field<ScriptObject*>(m, holder, u"m_KeyOwner") ? u"m_Req" : +u"m_Act");
    }
    // Function 348, 82CE6D48: the last of its speeds is the one that counts
    inline float SpeedOf(ScriptMachine& m, ScriptObject& resources)
    {
        const ScriptArray& all = Field<ScriptArray>(m, resources, u"m_Speeds");
        return all.count > 0 ? reinterpret_cast<const float*>(all.data)[all.count - 1] : throw ScriptError("a body without speeds");
    }
}
