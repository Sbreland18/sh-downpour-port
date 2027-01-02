#include "platform.h"

#include "achievements.h"
#include "engine.h"
#include "player_settings.h"
#include "saving.h"

#include <array>
#include <vector>

namespace Native
{
    namespace
    {
        ScriptObject& Needed(ScriptObject* o, const char* what) { return o ? *o : throw ScriptError(what); }

        // 82958B60: whoever waits for something that a game with others does. The list may change meanwhile.
        void TellWaiting(ScriptMachine& m, ScriptObject& online, const char16_t* list, ScriptName game, bool done)
        {
            const ScriptArray& waiting = Field<ScriptArray>(m, online, list);
            const std::vector<ScriptDelegate> told(reinterpret_cast<const ScriptDelegate*>(waiting.data), reinterpret_cast<const ScriptDelegate*>(waiting.data) + waiting.count);
            for (const ScriptDelegate& one : told)
                if (ScriptObject& who = one.object ? *m.Use(one.object) : online; one.function != ScriptName{} && !who.pending_kill)
                    m.Tell(who, m.World().Names().Text(one.function.index), game, done);
        }
    }

    void GivePlatformItsTurn(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const online = state.engine ? m.Use(Field<ScriptObject*>(m, *state.engine, u"OnlineSubsystem")) : nullptr;
        if (!online || online->pending_kill) // 8295E530
            return;
        FinishReadingSettings(m, state, *online);
        FinishAchievements(m, state, *online);
    }

    // 825C76D8: what stands for the platform, and everything that scripts ask it for. Without a network it is the console with whoever is signed in there.
    void MakePlatform(ScriptMachine& m, EngineState& state)
    {
        ScriptObject*& platform = Field<ScriptObject*>(m, *state.engine, u"OnlineSubsystem");
        platform = &Needed(m.MakeObject(Needed(Field<ScriptObject*>(m, *state.engine, u"OnlineSubsystemClass"), "an engine without a platform").stored, state.transient, {}, nullptr), "a platform that can't be made");
        KeepObject(m, platform, true);
        ScriptObject& one = *platform;
        // Function 284, 829E5EB8. 828FEFE0: what the settings give a name
        const ScriptArray &wanted = Field<ScriptArray>(m, one, u"NamedInterfaceDefs"), &made = Field<ScriptArray>(m, one, u"NamedInterfaces");
        for (int32_t i = 0; i < wanted.count; i++)
        {
            const Members what = InList(m, one, u"NamedInterfaceDefs", wanted, i);
            const DefinitionId cls = m.Program().Find(what.Get<std::u16string>(u"InterfaceClassName"));
            if (!cls)
                continue;
            ResizeArray(ElementOf(m, one, u"NamedInterfaces"), Field<ScriptArray>(m, one, u"NamedInterfaces"), made.count + 1);
            const Members to = InList(m, one, u"NamedInterfaces", made, made.count - 1);
            to.Get<ScriptName>(u"InterfaceName") = what.Get<ScriptName>(u"InterfaceName");
            to.Get<ScriptObject*>(u"InterfaceObject") = &Needed(m.MakeObject(cls, state.transient, {}, nullptr), "a part of the platform can't be made");
        }
        if (Field<bool>(m, one, u"bShouldUseMcp"))
            throw NotWritten("news from the company's own servers"); // 829E2660
        for (const char16_t* const part : { u"SetPlayerInterface", u"SetPlayerInterfaceEx", u"SetSystemInterface", u"SetGameInterface", u"SetContentInterface", u"SetStatsInterface", u"SetVoiceInterface", u"SetTitleFileInterface" })
            m.AskWith(one, part, &one);
        const DefinitionId party = m.Program().Find(u"OnlineSubsystemLive.LivePartyChat");
        m.AskWith(one, u"SetPartyChatInterface", &Needed(party ? m.MakeObject(party, &one, {}, nullptr) : nullptr, "a platform without its parties"));
        const ObjectVariable& known = VariableOf(m, *one.type, u"LastLoginState"); // 829E6370
        for (size_t i = 0; i < state.signed_in.size() && i < size_t(known.count); i++)
        {
            const Members user(m, *known.structure, one.data + known.offset + i * known.element_size);
            user.Get<uint8_t>(u"LoginStatus") = uint8_t(state.signed_in[i]);
            const uint64_t number = state.signed_in[i] == EngineState::SignedIn::Nobody ? 0 : state.profiles[i].number;
            for (const char16_t* const which : { u"OnlineXuid", u"OfflineXuid" })
                user.Get<std::array<uint32_t, 2>>(which) = { uint32_t(number >> 32), uint32_t(number) };
        }
        Field<int32_t>(m, one, u"LastInputDeviceConnectedMask") = 15; // 830003B0, which finds something at every place here
        // Its own number among games on a network (829F2760), voices and what was bought (829EF198) are the console's.
        if (!m.AskWith(one, u"PostInit"))
            platform = nullptr;
    }

    void RegisterPlatform(ScriptMachine& machine)
    {
        const auto online = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"OnlineSubsystemLive.OnlineSubsystemLive.") + name, native); };
        // 829DF610, 829EDF60: nobody has made a game with others, so none begins
        online(u"StartOnlineGame", [](NativeCall& call) {
            if (Field<ScriptArray>(call.machine, *call.self, u"Sessions").count > 0)
                throw NotWritten("a game with others that begins");
            TellWaiting(call.machine, *call.self, u"StartOnlineGameCompleteDelegates", call.Get<ScriptName>(0), false);
            call.Return(false);
        });
    }
}
