#pragma once
// What the files with behaviours of a mind share: behaviours.cpp, contests.cpp.

#include "ai_commands.h"
#include "ai_orders.h"
#include "mind_ends.h"
#include "mind_parts.h"
#include "minds.h"
#include "text.h"
#include "thinking.h"

#include <map>
#include <string>

namespace Native::Behaviours
{
    using namespace Steps;
    using namespace Minds;

    enum Life : uint8_t { kBegins = 0, kGoesOn = 2, kEnds = 3, kGone = 4 }; // m_Status of a thought

    inline std::string NameOf(ScriptMachine& m, const ScriptObject& o) // of its class, to say what is missing
    {
        const std::u16string name = m.Program().Name(o.type->id);
        return std::string(name.begin(), name.end());
    }

    inline Vector From(const Vector& a, const Vector& b) { return { b.x - a.x, b.y - a.y, b.z - a.z }; } // from one place to another

    struct Behaviour
    {
        ScriptMachine& m;
        EngineState& state;
        ScriptObject& self;
        Mind mind{ m, self };

        template <typename T> T& Of(const char16_t* name) const { return Field<T>(m, self, name); }
        Members Part(const char16_t* name) const { return Inside(m, self, name); }
        CommandPlace Place(const char16_t* name) const { return CommandPlace(Inside(m, self, name)); }
        ScriptObject& Input() const { return The(m, mind.Find(u"Input", u"SHGameAI.SHAIServiceInput")); } // 82D03878
        ScriptObject& State() const { return The(m, mind.Find(u"State", u"OurGameAI.AIServiceState")); }  // 82D03908
        float Now() const { return Field<float>(m, State(), u"m_Time"); }
        void Ends() const { Status(m, self) = kEnds; }
        void Give(ScriptObject& command, CommandStatus status = CommandStatus::New) const { GiveCommand(m, self, &command, status); } // 82C75840
        void HoldAndGive(const char16_t* place, ScriptObject& command) const { Hold(m, Place(place), &command), Give(command); }
        ScriptObject* Kept(const char16_t* name, const char16_t* cls) const { return As(m, KeptInMind(m, state, mind.Memory(), Of<ScriptName>(name)), cls); }
        void Ask(ScriptObject& request) const { PassToService(m, Needed(m, self, u"m_BrainWrapper"), request); } // function 304, 82A75840

        // What the buttons do: SHAIServiceRequestSetInputRules
        enum Rules : uint8_t { kAsBefore, kThese, kPressed, kOnce }; // m_Operation
        ScriptObject& NewRules(Rules what) const
        {
            ScriptObject& rules = MakeThought(m, state, u"SHGameAI.SHAIServiceRequestSetInputRules");
            Field<uint8_t>(m, rules, u"m_Operation") = what;
            return rules;
        }
        void Tell(ScriptObject* whom, const char16_t* what, const char16_t* how) const // 82CB1178
        {
            ScriptObject& tell = MakeThought(m, state, u"SHGameAI.SHAICommandInformAboutActionStatus");
            Field<ScriptObject*>(m, tell, u"m_Target") = whom;
            Field<ScriptName>(m, tell, u"m_ActionName") = m.NameFrom(what), Field<ScriptName>(m, tell, u"m_ActionStatus") = m.NameFrom(how);
            Give(tell);
        }
        ScriptObject& Progress(float how_far, const ScriptArray& others, ScriptObject* instigator) const // 82CB0810
        {
            ScriptObject& command = MakeThought(m, state, u"SHGameAI.SHAICommandProgress");
            Field<float>(m, command, u"m_Progress") = how_far;
            for (int32_t i = 0; i < others.count; i++)
                Append(m, command, u"m_OtherActors", At(others, i));
            Field<ScriptObject*>(m, command, u"m_Instigator") = instigator;
            return command;
        }

        void Begin(ScriptObject& part) const { ReplaceSettings(m, part), BeginThought(m, state, part); } // 82A759E8 and function 320
        template <typename Do> void Each(const char16_t* list, const Do& what) const
        {
            const ScriptArray& all = Of<ScriptArray>(list);
            for (int32_t i = 0; i < all.count; i++)
                what(The(m, At(all, i)));
        }
        void BeginAll(const char16_t* list) const { Each(list, [&](ScriptObject& one) { Begin(one); }); } // 82D048E8
    };

    struct Kind
    {
        uint8_t (*begin)(const Behaviour&); // null: nothing but going on (82A776D8)
        void (*go_on)(const Behaviour&);    // null: nothing (82A0BD40)
    };
    using KindsOfThese = std::map<std::u16string, Kind>; // by the name of the class
    const KindsOfThese& Contests();
    const KindsOfThese& Buttons();       // player_buttons.cpp
    const KindsOfThese& ScriptedInput(); // scripted_input.cpp
    const KindsOfThese& Troubles();      // mind_troubles.cpp

    // What is left of a damage (OurGame's PawnDamageInfo) after the difficulty: nothing for the invulnerable, but else at least 1. 82CB7970
    int32_t DamageToMind(const Behaviour& b, ScriptObject& now, const Members& how, float damage);
    float ConvertedBy(const Behaviour& b, const char16_t* list, float value); // by the functions in a list, one after the other. 82CB7068

    uint8_t BeginCustomizable(const Behaviour& b); // the player's behaviours that react to buttons: what all of them do. 82CBDA38
    void GoOnCustomizable(const Behaviour& b);     // 82CBCBC8

    // The body goes where the stick wants, turns there, and aims where the camera looks; `giver` gives the command. `reacts`: as the reaction does it
    void MoveFreely(const Behaviour& b, const Behaviour& giver, bool reacts); // 82CC9DA0, 82CBE8A0
}
