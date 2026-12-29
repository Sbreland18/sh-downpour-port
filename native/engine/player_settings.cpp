#include "player_settings.h"

#include "collectibles.h"
#include "level_steps.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <bit>
#include <optional>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kRaw = 0, kNamed = 3;                 // of Settings.EPropertyValueMappingType
        constexpr uint8_t kWhole = 1, kDouble = 3, kText = 4, kFraction = 5; // of Settings.ESettingsDataType

        struct Place
        {
            Members kind; // what is known of the setting
            Members one;  // and its value: Settings.SettingsProperty
        };

        // The first setting with the number that has a value
        std::optional<Place> Find(ScriptMachine& m, ScriptObject& settings, int32_t which)
        {
            const ScriptArray &kinds = Field<ScriptArray>(m, settings, u"ProfileMappings"), &all = Field<ScriptArray>(m, settings, u"ProfileSettings");
            for (int32_t i = 0; i < kinds.count; i++)
            {
                const Members kind = InList(m, settings, u"ProfileMappings", kinds, i);
                if (kind.Get<int32_t>(u"Id") != which)
                    continue;
                for (int32_t k = 0; k < all.count; k++)
                    if (const Members one = InList(m, settings, u"ProfileSettings", all, k).Inside(u"ProfileSetting"); one.Get<int32_t>(u"PropertyId") == which)
                        return Place{ kind, one };
            }
            return std::nullopt;
        }

        // Whoever wants to know that a setting has changed
        void Announce(ScriptMachine& m, ScriptObject& settings, ScriptName name)
        {
            const ScriptDelegate heard = Field<ScriptDelegate>(m, settings, u"__NotifySettingValueUpdated__Delegate");
            ScriptObject& who = heard.object ? *m.Use(heard.object) : settings;
            if (heard.function != ScriptName{} && !who.pending_kill) // 82344120
                m.Event(who, m.World().Names().Text(heard.function.index), name);
        }

        template <typename T> bool Change(ScriptMachine& m, ScriptObject& settings, int32_t which, uint8_t type, T value)
        {
            const std::optional<Place> place = Find(m, settings, which);
            if (!place || place->kind.Get<uint8_t>(u"MappingType") != kRaw)
                return false;
            const Members data = place->one.Inside(u"Data");
            const ObjectVariable& rest = VariableOf(m, data.Type(), u"Value2");
            if (data.Get<uint8_t>(u"Type") == kText)
                throw NotWritten("a setting that was a text");
            data.Get<uint8_t>(u"Type") = type;
            data.Get<int32_t>(u"Value1") = std::bit_cast<int32_t>(value);
            std::fill_n(data.Data() + rest.offset, rest.element_size, std::byte{});

            Announce(m, settings, place->kind.Get<ScriptName>(u"Name"));
            return true;
        }

        // 82A5A578: a fraction among them; -1 if there is none
        float PlayerFraction(ScriptMachine& m, ScriptObject* settings, int32_t which)
        {
            const std::optional<Place> place = settings ? Find(m, *settings, which) : std::nullopt; // 828FDBF8
            if (!place || place->kind.Get<uint8_t>(u"MappingType") != kRaw)
                return -1.0f;
            const Members value = place->one.Inside(u"Data");
            return value.Get<uint8_t>(u"Type") == kFraction ? std::bit_cast<float>(value.Get<int32_t>(u"Value1")) : 0.0f;
        }

        // 82A64540, 82A64450: between a setting and the variable at a step's link
        void ExchangeByName(ScriptMachine& m, EngineState& state, ScriptObject& op, bool change)
        {
            ScriptObject* const settings = SettingsOfPlayer(m, state);
            int32_t which = -1;
            if (settings)
            {
                const ScriptArray& kinds = Field<ScriptArray>(m, *settings, u"ProfileMappings"); // 828FD1F0
                for (int32_t i = 0; i < kinds.count; i++)
                    if (const Members kind = InList(m, *settings, u"ProfileMappings", kinds, i); kind.Get<ScriptName>(u"Name") == Field<ScriptName>(m, op, u"ValueName"))
                    {
                        which = kind.Get<int32_t>(u"Id");
                        break;
                    }
            }
            ScriptObject* value = nullptr; // 82A0E938: the first variable at the first link with this text
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
                if (const Members link = InList(m, op, u"VariableLinks", links, i); Folded(link.Get<std::u16string>(u"LinkDesc")) == u"value")
                {
                    if (const ScriptArray& there = link.Get<ScriptArray>(u"LinkedVariables"); there.count > 0)
                        value = At(there, 0);
                    break;
                }
            if (value && which != -1)
            {
                if (As(m, value, u"Engine.SeqVar_Float"))
                {
                    float& number = Field<float>(m, *value, u"FloatValue");
                    if (change)
                        ChangeSetting(m, *settings, which, number);
                    else
                        number = PlayerFraction(m, settings, which);
                }
                else if (As(m, value, u"Engine.SeqVar_Int"))
                {
                    int32_t& number = Field<int32_t>(m, *value, u"IntValue");
                    if (change)
                        ChangeSetting(m, *settings, which, number);
                    else
                        number = PlayerSetting(m, state, which);
                }
            }
            CallTargets(m, state, op);
        }
    }

    ScriptObject* SettingsOfPlayer(ScriptMachine& m, EngineState& state)
    {
        if (!state.engine)
            throw ScriptError("settings of the player without a game engine");
        ScriptObject* player = nullptr;
        const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
        for (int32_t i = 0; i < players.count && !player; i++)
            if (ScriptObject* one = m.Use(At(players, i)))
                player = Field<ScriptObject*>(m, *one, u"Actor");
        ScriptObject* const controller = As(m, player, u"OurGameFramework.OurPlayerController");
        return controller ? m.Use(Field<ScriptObject*>(m, *controller, u"ProfileSettings")) : nullptr;
    }

    int32_t PlayerSetting(ScriptMachine& m, EngineState& state, int32_t which)
    {
        ScriptObject* const settings = SettingsOfPlayer(m, state);
        const std::optional<Place> place = settings ? Find(m, *settings, which) : std::nullopt; // 828FDB48
        if (!place || place->kind.Get<uint8_t>(u"MappingType") != kRaw)
            return -1;
        const Members value = place->one.Inside(u"Data");
        return value.Get<uint8_t>(u"Type") == kWhole ? value.Get<int32_t>(u"Value1") : 0;
    }

    bool ChangeSetting(ScriptMachine& m, ScriptObject& settings, int32_t which, int32_t value) { return Change(m, settings, which, kWhole, value); }
    bool ChangeSetting(ScriptMachine& m, ScriptObject& settings, int32_t which, float value) { return Change(m, settings, which, kFraction, value); }

    bool ChangeSetting(ScriptMachine& m, EngineState& state, ScriptObject& settings, int32_t which, const std::u16string& text)
    {
        const std::optional<Place> place = Find(m, settings, which);
        if (!place)
            return false;
        if (place->kind.Get<uint8_t>(u"MappingType") == kNamed)
            throw NotWritten("a setting that gets one of its named values");
        const Members data = place->one.Inside(u"Data");
        switch (data.Get<uint8_t>(u"Type")) // 828FFA50
        {
        case kWhole: data.Get<int32_t>(u"Value1") = ParseInt(text); break;
        case kDouble: throw NotWritten("a text for a setting with a long number");
        case kText:
        {
            const auto [before, is_new] = state.setting_texts.try_emplace({ &settings, which }, text);
            if (!is_new && before->second == text)
                return true;
            before->second = text;
            data.Get<int32_t>(u"Value1") = int32_t(text.size());
            break;
        }
        case kFraction: data.Get<int32_t>(u"Value1") = std::bit_cast<int32_t>(ParseFloat(text)); break;
        default: break;
        }
        Announce(m, settings, place->kind.Get<ScriptName>(u"Name"));
        return true;
    }

    void StoreSettings(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const player = As(m, FirstPlayer(m, state), u"SHGame.SHPlayerController"); // 826C3D38, 82ADA658
        ScriptObject* const settings = player ? SettingsOfPlayer(m, state) : nullptr;
        if (!settings)
            return;
        const auto put = [&](Setting which, int32_t value) { ChangeSetting(m, *settings, int32_t(which), value); };
        put(Setting::TimesStored, std::min(PlayerSetting(m, state, int32_t(Setting::TimesStored)) + 1, 1)); // the original counts no further than that
        if (ScriptObject* const things = Collectibles(m, state))
            put(Setting::Collectibles, UnlockedCollectibles(m, *things));
        if (state.pickups)
        {
            const ScriptArray& weapons = Field<ScriptArray>(m, *state.pickups, u"m_UnlockableRecords");
            uint32_t won = 0;
            for (int32_t i = 0; i < weapons.count; i++)
                if (InList(m, *state.pickups, u"m_UnlockableRecords", weapons, i).Get<bool>(u"m_Unlocked"))
                    won |= 1u << (i % 32);
            put(Setting::Weapons, int32_t(won));
        }
        m.AskWith(*settings, u"SaveProfile", player, ScriptDelegate{}); // 82B6A560
    }

    namespace
    {
        // Function 392, 828FEC60: which version of the settings this is, among the settings themselves
        void NoteVersion(ScriptMachine& m, ScriptObject& settings)
        {
            constexpr int32_t kVersion = 26;
            constexpr uint8_t kOfTheGame = 2; // of OnlineProfileSettings.EOnlineProfilePropertyOwner
            const int32_t version = Field<int32_t>(m, settings, u"VersionNumber");
            ScriptArray& all = Field<ScriptArray>(m, settings, u"ProfileSettings");
            const auto number = [&](int32_t i) { return InList(m, settings, u"ProfileSettings", all, i).Inside(u"ProfileSetting"); };
            int32_t i = 0;
            while (i < all.count && number(i).Get<int32_t>(u"PropertyId") != kVersion)
                i++;
            const bool is_new = i == all.count;
            if (is_new)
            {
                InsertInArray(ElementOf(m, settings, u"ProfileSettings"), all, all.count, 1);
                InList(m, settings, u"ProfileSettings", all, i).Get<uint8_t>(u"Owner") = kOfTheGame, number(i).Get<int32_t>(u"PropertyId") = kVersion;
            }
            const Members data = number(i).Inside(u"Data");
            const bool same = !is_new && data.Get<uint8_t>(u"Type") == kWhole && data.Get<int32_t>(u"Value1") == version;
            data.Get<uint8_t>(u"Type") = kWhole, data.Get<int32_t>(u"Value1") = version;
            const ObjectVariable& rest = VariableOf(m, data.Type(), u"Value2");
            std::fill_n(data.Data() + rest.offset, rest.element_size, std::byte{});
            if (same)
                return;
            const ScriptArray& kinds = Field<ScriptArray>(m, settings, u"ProfileMappings"); // function 288
            ScriptName name;
            for (int32_t k = 0; k < kinds.count; k++)
                if (const Members kind = InList(m, settings, u"ProfileMappings", kinds, k); kind.Get<int32_t>(u"Id") == kVersion)
                {
                    name = kind.Get<ScriptName>(u"Name");
                    break;
                }
            Announce(m, settings, name);
        }
    }

    void RegisterPlayerSettings(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.WriteProfileSettings", [&state](NativeCall& call) {
            ScriptMachine& m = call.machine;
            const uint8_t user = call.Get<uint8_t>(0);
            if (user > 3)
                throw ScriptError("settings for a player that the console can't have");
            const ObjectVariable& caches = VariableOf(m, *call.self->type, u"ProfileCache"); // one for each player
            const Members cache(m, *caches.structure, call.self->data + caches.offset + size_t(user) * caches.element_size);
            ScriptObject*& kept = cache.Get<ScriptObject*>(u"Profile");
            ScriptObject* const before = m.Use(kept);
            ScriptObject* const settings = m.Use(call.Get<ScriptObject*>(1));
            const bool can = settings && !(before && Field<uint8_t>(m, *before, u"AsyncState") != 0);
            if (can)
            {
                constexpr uint8_t kWriting = 2; // of OnlineProfileSettings.EOnlineProfileAsyncState
                Field<uint8_t>(m, *settings, u"AsyncState") = kWriting;
                NoteVersion(m, *settings);
                kept = settings;
                if (state.store_settings)
                    state.store_settings(*settings);
            }
            else if (!before)
                throw ScriptError("no settings to be stored");
            Field<uint8_t>(m, *m.Use(kept), u"AsyncState") = 0;
            // 82958B60: whoever waited for it. The list may change meanwhile.
            const ScriptArray& waiting = cache.Get<ScriptArray>(u"WriteDelegates");
            const std::vector<ScriptDelegate> told(reinterpret_cast<const ScriptDelegate*>(waiting.data), reinterpret_cast<const ScriptDelegate*>(waiting.data) + waiting.count);
            for (const ScriptDelegate& one : told)
                if (ScriptObject& who = one.object ? *m.Use(one.object) : *call.self; one.function != ScriptName{} && !who.pending_kill)
                    m.Tell(who, m.World().Names().Text(one.function.index), user, can);
            call.Return(can);
        });
    }

    bool ActivateSettingStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        if (function != 0x82A64540 && function != 0x82A64450)
            return false;
        ExchangeByName(m, state, op, function == 0x82A64540);
        return true;
    }
}
