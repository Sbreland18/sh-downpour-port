#include "player_settings.h"

#include "collectibles.h"
#include "level_steps.h"
#include "sequences.h"
#include "text.h"
#include "../package/settings_files.h"

#include <cstring>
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

        // 82A554A0, 82A64208: what the game's settings files say that a new player's settings are. 82A63CE8 looks for a file without the Xe- that
        // the Xbox's files begin with, so that the game itself never finds one and its defaults stay: the highlights are off, not on as in Xe-SHGame.ini.
        void DefaultsFromFile(ScriptMachine& m, ScriptObject& settings, const std::u16string& where)
        {
            const SettingsFiles* const files = m.World().Settings();
            const SettingsSection* const section = files ? files->Find(u"..\\..\\SHGame\\Config\\SHGame.ini", where) : nullptr;
            const ScriptArray &kinds = Field<ScriptArray>(m, settings, u"ProfileMappings"), &all = Field<ScriptArray>(m, settings, u"DefaultSettings");
            for (int32_t i = 0; section && i < kinds.count; i++)
            {
                const Members kind = InList(m, settings, u"ProfileMappings", kinds, i);
                const ScriptName name = kind.Get<ScriptName>(u"Name");
                if (name == ScriptName{})
                    continue;
                for (int32_t k = 0; k < all.count; k++)
                {
                    const Members one = InList(m, settings, u"DefaultSettings", all, k).Inside(u"ProfileSetting");
                    if (one.Get<int32_t>(u"PropertyId") != kind.Get<int32_t>(u"Id"))
                        continue;
                    if (const std::u16string* const text = section->Find(m.World().Names().Text(name))) // 828FFA50
                    {
                        const Members data = one.Inside(u"Data");
                        const ObjectVariable& rest = VariableOf(m, data.Type(), u"Value2");
                        const uint8_t type = data.Get<uint8_t>(u"Type");
                        if (type == kText || type == kDouble)
                            throw NotWritten("a setting of a new player that is no plain number");
                        if (type == kWhole)
                            data.Get<int32_t>(u"Value1") = ParseInt(*text);
                        else if (type == kFraction)
                            data.Get<int32_t>(u"Value1") = std::bit_cast<int32_t>(ParseFloat(*text));
                        else
                            break;
                        std::fill_n(data.Data() + rest.offset, rest.element_size, std::byte{});
                    }
                    break;
                }
            }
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

    bool IsKeyword(ScriptMachine& m, const std::u16string& word)
    {
        const SettingsFiles* const files = m.World().Settings();
        const SettingsSection* const section = files ? files->Find(SettingsFiles::FileFor(u"Game"), u"SHGame.SeqAct_AreKeywordsDefined") : nullptr;
        const std::vector<const std::u16string*> words = section ? section->List(u"Keywords") : std::vector<const std::u16string*>();
        const std::u16string wanted = Folded(word);
        return std::ranges::any_of(words, [&](const std::u16string* one) { return Folded(*one) == wanted; });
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

    float PlayerFraction(ScriptMachine& m, ScriptObject* settings, int32_t which)
    {
        const std::optional<Place> place = settings ? Find(m, *settings, which) : std::nullopt; // 828FDBF8
        if (!place || place->kind.Get<uint8_t>(u"MappingType") != kRaw)
            return -1.0f;
        const Members value = place->one.Inside(u"Data");
        return value.Get<uint8_t>(u"Type") == kFraction ? std::bit_cast<float>(value.Get<int32_t>(u"Value1")) : 0.0f;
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

    std::u16string PlayerText(ScriptMachine& m, EngineState& state, int32_t which)
    {
        ScriptObject* const settings = SettingsOfPlayer(m, state);
        const std::optional<Place> place = settings ? Find(m, *settings, which) : std::nullopt;
        if (!place)
            return {};
        const Members value = place->one.Inside(u"Data");
        if (place->kind.Get<uint8_t>(u"MappingType") != kRaw || value.Get<uint8_t>(u"Type") != kText)
            throw NotWritten("what a setting says that is no text");
        const auto text = state.setting_texts.find({ settings, which });
        return text != state.setting_texts.end() ? text->second : std::u16string();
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
        ScriptName NameOf(ScriptMachine& m, ScriptObject& settings, int32_t which) // function 288
        {
            const ScriptArray& kinds = Field<ScriptArray>(m, settings, u"ProfileMappings");
            for (int32_t i = 0; i < kinds.count; i++)
                if (const Members kind = InList(m, settings, u"ProfileMappings", kinds, i); kind.Get<int32_t>(u"Id") == which)
                    return kind.Get<ScriptName>(u"Name");
            return {};
        }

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
            Announce(m, settings, NameOf(m, settings, kVersion));
        }

        void SetToDefaults(ScriptMachine& m, EngineState& state, ScriptObject& settings) // function 384, 828FE7A8
        {
            ScriptArray& all = Field<ScriptArray>(m, settings, u"ProfileSettings");
            const ScriptArray& usual = Field<ScriptArray>(m, settings, u"DefaultSettings");
            const ObjectVariable& element = ElementOf(m, settings, u"ProfileSettings");
            ResizeArray(element, all, 0);
            for (int32_t i = 0; i < usual.count; i++)
            {
                const Members one = InList(m, settings, u"DefaultSettings", usual, i).Inside(u"ProfileSetting"), data = one.Inside(u"Data");
                if (data.Get<uint8_t>(u"Type") == kText)
                {
                    if (data.Get<int32_t>(u"Value1") != 0)
                        throw NotWritten("a text among the settings of a new player");
                    state.setting_texts.erase({ &settings, one.Get<int32_t>(u"PropertyId") });
                }
                InsertInArray(element, all, all.count, 1);
                CopyValues(*element.structure, InList(m, settings, u"ProfileSettings", all, i).Data(), InList(m, settings, u"DefaultSettings", usual, i).Data());
            }
            NoteVersion(m, settings);
            Announce(m, settings, NameOf(m, settings, 0));
        }
    }

    namespace
    {
        // What OnlineSubsystemLive.OnlineSubsystemLive.ProfileCache has for a player
        Members CacheOf(ScriptMachine& m, ScriptObject& online, uint8_t user)
        {
            if (user > 3)
                throw ScriptError("settings for a player that the console can't have");
            const ObjectVariable& caches = VariableOf(m, *online.type, u"ProfileCache");
            return Members(m, *caches.structure, online.data + caches.offset + size_t(user) * caches.element_size);
        }

        // 82958B60: whoever waits for it. The list may change meanwhile.
        void TellWaiting(ScriptMachine& m, ScriptObject& online, const Members& cache, const char16_t* list, uint8_t user, bool done)
        {
            const ScriptArray& waiting = cache.Get<ScriptArray>(list);
            const std::vector<ScriptDelegate> told(reinterpret_cast<const ScriptDelegate*>(waiting.data), reinterpret_cast<const ScriptDelegate*>(waiting.data) + waiting.count);
            for (const ScriptDelegate& one : told)
                if (ScriptObject& who = one.object ? *m.Use(one.object) : online; one.function != ScriptName{} && !who.pending_kill)
                    m.Tell(who, m.World().Names().Text(one.function.index), user, done);
        }

        constexpr int32_t kVersion = 26;
        constexpr uint8_t kNothingGoesOn = 0, kReading = 1; // of OnlineProfileSettings.EOnlineProfileAsyncState

        // 829EB950. Whether they are there or will be; 829E3CD8 goes on when the console has them.
        bool ReadSettings(ScriptMachine& m, EngineState& state, ScriptObject& online, uint8_t user, ScriptObject* settings)
        {
            const Members cache = CacheOf(m, online, user);
            ScriptObject*& kept = cache.Get<ScriptObject*>(u"Profile");
            if (ScriptObject* const before = m.Use(kept))
            {
                const bool can = Field<uint8_t>(m, *before, u"AsyncState") != kReading;
                if (can && before != settings)
                {
                    if (!settings)
                        throw ScriptError("no settings to be read");
                    CopyValue(VariableOf(m, *settings->type, u"ProfileSettings"), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, *settings, u"ProfileSettings")),
                              reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, *before, u"ProfileSettings")));
                    const ScriptArray& all = Field<ScriptArray>(m, *settings, u"ProfileSettings");
                    for (int32_t i = 0; i < all.count; i++) // the texts go along
                        if (const Members one = InList(m, *settings, u"ProfileSettings", all, i).Inside(u"ProfileSetting"); one.Inside(u"Data").Get<uint8_t>(u"Type") == kText)
                        {
                            const int32_t id = one.Get<int32_t>(u"PropertyId");
                            const auto text = state.setting_texts.find({ before, id });
                            if (text != state.setting_texts.end())
                                state.setting_texts[{ settings, id }] = text->second;
                            else if (one.Inside(u"Data").Get<int32_t>(u"Value1") != 0)
                                throw NotWritten("a text among the settings of a player that nobody has set");
                            else
                                state.setting_texts.erase({ settings, id });
                        }
                    kept = settings;
                }
                TellWaiting(m, online, cache, u"ReadDelegates", user, can);
                return can;
            }
            if (!settings)
                return false;
            kept = settings;
            Field<uint8_t>(m, *settings, u"AsyncState") = kReading;
            ResizeArray(ElementOf(m, *settings, u"ProfileSettings"), Field<ScriptArray>(m, *settings, u"ProfileSettings"), 0);
            ScriptArray& which = Field<ScriptArray>(m, *settings, u"ProfileSettingIds"); // function 388, 828FEBB0
            if (const int32_t* const first = reinterpret_cast<const int32_t*>(which.data); std::find(first, first + which.count, kVersion) == first + which.count)
            {
                InsertInArray(ElementOf(m, *settings, u"ProfileSettingIds"), which, which.count, 1);
                reinterpret_cast<int32_t*>(which.data)[which.count - 1] = kVersion;
            }
            if (user < state.signed_in.size() && state.signed_in[user] != EngineState::SignedIn::Nobody)
                return state.settings_to_read.push_back(user), true;
            SetToDefaults(m, state, *settings); // 829D94C8
            Field<uint8_t>(m, *settings, u"AsyncState") = kNothingGoesOn;
            TellWaiting(m, online, cache, u"ReadDelegates", user, true);
            return false;
        }

        // 828FEE90
        int32_t VersionAmong(ScriptMachine& m, ScriptObject& settings)
        {
            const ScriptArray& all = Field<ScriptArray>(m, settings, u"ProfileSettings");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, settings, u"ProfileSettings", all, i).Inside(u"ProfileSetting"); one.Get<int32_t>(u"PropertyId") == kVersion)
                    return one.Inside(u"Data").Get<uint8_t>(u"Type") == kWhole ? one.Inside(u"Data").Get<int32_t>(u"Value1") : 0;
            return -1;
        }
    }

    void FinishReadingSettings(ScriptMachine& m, EngineState& state, ScriptObject& online)
    {
        for (const uint8_t user : std::exchange(state.settings_to_read, {}))
        {
            const Members cache = CacheOf(m, online, user);
            if (ScriptObject* const settings = m.Use(cache.Get<ScriptObject*>(u"Profile"))) // else they are not wanted any more
            {
                if (state.load_settings)
                    state.load_settings(*settings);
                if (VersionAmong(m, *settings) != Field<int32_t>(m, *settings, u"VersionNumber"))
                    SetToDefaults(m, state, *settings);
                Field<uint8_t>(m, *settings, u"AsyncState") = kNothingGoesOn;
            }
            TellWaiting(m, online, cache, u"ReadDelegates", user, true); // 829E4168
        }
    }

    void RegisterPlayerSettings(ScriptMachine& machine, EngineState& state)
    {
        RegisterGameSettings(machine, state);
        machine.Register(u"Engine.OnlineProfileSettings.SetToDefaults", [&state](NativeCall& call) { SetToDefaults(call.machine, state, *call.self); }); // 82B58BF8
        machine.Register(u"OurGameFramework.OurProfileSettings.LoadDefaultsFromConfig", [](NativeCall& call) { DefaultsFromFile(call.machine, *call.self, call.Get<std::u16string>(0)); });
        // 829EB300. This game never begins a session, so nobody can join one; those who listen hear just that.
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.RegisterPlayer", [](NativeCall& call) {
            ScriptMachine& m = call.machine;
            if (Field<ScriptArray>(m, *call.self, u"Sessions").count > 0)
                throw NotWritten("a player who joins a session");
            const ScriptArray& hear = Field<ScriptArray>(m, *call.self, u"RegisterPlayerCompleteDelegates");
            const std::vector<ScriptDelegate> told(reinterpret_cast<const ScriptDelegate*>(hear.data), reinterpret_cast<const ScriptDelegate*>(hear.data) + hear.count);
            for (const ScriptDelegate& one : told) // 82958B60
            {
                ScriptObject& who = one.object ? *m.Use(one.object) : *call.self;
                const ScriptFunction* const f = one.function == ScriptName{} || who.pending_kill ? nullptr : m.FindFunction(who, one.function);
                if (f)
                    m.Event(who, *f, [&](std::byte* block) {
                        *reinterpret_cast<ScriptName*>(block + f->parameters.at(0)->offset) = call.Get<ScriptName>(0);
                        std::memcpy(block + f->parameters.at(1)->offset, &call.Get<std::byte>(1), f->parameters[1]->element_size);
                        *reinterpret_cast<bool*>(block + f->parameters.at(2)->offset) = false;
                    });
            }
            call.Return(false);
        });
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.ReadProfileSettings", [&state](NativeCall& call) { // 829DE7E0
            call.Return(ReadSettings(call.machine, state, *call.self, call.Get<uint8_t>(0), call.machine.Use(call.Get<ScriptObject*>(1))));
        });
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.WriteProfileSettings", [&state](NativeCall& call) {
            ScriptMachine& m = call.machine;
            const uint8_t user = call.Get<uint8_t>(0);
            const Members cache = CacheOf(m, *call.self, user);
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
            TellWaiting(m, *call.self, cache, u"WriteDelegates", user, can);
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
