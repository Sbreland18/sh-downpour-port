#include "achievements.h"

#include "diary.h"
#include "input_rules.h"
#include "interface_films.h"
#include "level_steps.h"
#include "notices.h"
#include "player_settings.h"
#include "reach.h"
#include "sequences.h"
#include "statistics.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum : uint8_t { kLocked = 0, kWon = 1, kTold = 2, kUnlocked = 3 };     // OurAchievements.EOurAchievementState
        enum : uint8_t { kUnknown = 0, kAsked = 1, kKnown = 2 };                // of the platform's list, EOurOnlineAchievementState
        enum : uint8_t { kNotRead = 0, kReading = 1, kRead = 2, kFailed = 3 };  // Engine.OnlineSubsystem.EOnlineEnumerationReadState
        constexpr const char16_t* kCounts = u"SHGame.SHAchievementAtLeast";

        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("something that has to be there is missing"); }

        // Function 284 of an achievement: the console's number for it
        int32_t NumberOf(ScriptMachine& m, ScriptObject& achievement)
        {
            static constexpr std::pair<const char16_t*, int32_t> kNumbers[] = { { u"NowYouAreCooking", 1 }, { u"OutOfTheFryingPan", 2 }, { u"GoingOffTheRails", 3 }, { u"FoundAFriend", 4 }, { u"WhateverDoesNotKillYou", 5 },
                { u"AshesAshes", 6 }, { u"BrokenCycle", 7 }, { u"NoTurningBack", 8 }, { u"EndingA", 9 }, { u"EndingC", 10 }, { u"EndingB", 11 }, { u"EndingD", 12 }, { u"EndingE", 13 }, { u"CapitalPunishment", 14 },
                { u"GoodBehavior", 15 }, { u"SilentHillTourGuide", 16 }, { u"UselessTrinkets", 17 }, { u"Birdman", 18 }, { u"CallingAllCars", 20 }, { u"NeighborhoodWatch", 22 }, { u"ArtAppreciation", 23 }, { u"SilentAlarm", 24 },
                { u"WillWorkForFood", 25 }, { u"CuttingRoomFloor", 26 }, { u"TurnBackTime", 27 }, { u"WhatIsYourSign", 29 }, { u"TelltaleHeart", 30 }, { u"DustToDust", 31 }, { u"LongWalkShortPier", 32 }, { u"SpotTheDifference", 33 },
                { u"SilenceIsGolden", 34 }, { u"ShadowBoxer", 35 }, { u"PinataParty", 36 }, { u"Lockdown", 37 }, { u"TheBiggerTheyAre", 38 }, { u"FightOrFlight", 39 }, { u"SilentHillHistoricSociety", 42 }, { u"StayOfExecution", 43 },
                { u"GunControl", 44 }, { u"Hypochondriac", 45 }, { u"PuzzleMaster", 46 } };
            for (const auto& [name, number] : kNumbers)
                if (As(m, &achievement, (std::u16string(u"SHGame.SHAchievement_") + name).c_str()))
                    return number;
            return -1;
        }

        // Function 304 of an achievement for which something is counted
        int32_t CountFor(ScriptMachine& m, EngineState& state, ScriptObject& achievement)
        {
            ScriptObject* const all = Statistics(m, state);
            if (!all)
                return 0;
            const auto sum = [&](std::initializer_list<std::u16string> names) {
                int32_t count = 0;
                for (const std::u16string& name : names)
                    count += WholeStatistic(m, *all, m.NameFrom(name));
                return count;
            };
            const auto is = [&](const char16_t* name) { return As(m, &achievement, (std::u16string(u"SHGame.SHAchievement_") + name).c_str()) != nullptr; };
            // 82B9C9F0, 82B9CB70, 82B9CAB0 with 82B9CC30: enemies of a kind, however it ended
            const auto enemies = [&](const std::u16string& killed, const std::u16string& others) {
                return sum({ u"enemy.killed.*.SHPawn" + killed, u"enemy.incapacitatednotkilled.*SHPawn" + others, u"enemy.instantlykilled.*.SHPawn" + others });
            };
            if (is(u"FightOrFlight")) // 82B9D4F0
                return sum({ u"enemy.escaped.*" });
            if (is(u"GunControl")) // 82B9D5F8
                return sum({ u"enemy.killed.firearm.*", u"enemy.instantlykilled.firearm.*" });
            if (is(u"Hypochondriac")) // 82B9D680
                return sum({ u"items.used.medikit" });
            if (is(u"SilentHillHistoricSociety")) // 82B9D548
                return sum({ u"items.pickedup.mystery" });
            if (is(u"SilentHillTourGuide")) // 82B9C5B0
                return sum({ u"sidequest.*.finished" });
            if (is(u"StayOfExecution")) // 82B9D5A0
                return sum({ u"enemy.incapacitatednotkilled.*" });
            if (is(u"SilenceIsGolden")) // 82B9CCD0
                return enemies(u"Screamer*", u"Screamer*");
            if (is(u"ShadowBoxer")) // 82B9CD88
                return enemies(u"ShadowDoll*", u"ShadowDoll*");
            if (is(u"PinataParty")) // 82B9CE40
                return enemies(u"Miner*", u"Miner*");
            if (is(u"Lockdown")) // 82B9CEF8
                return enemies(u"PrisonerBrawler*", u"PrisonerBrawler*") + enemies(u"PrisonerStabber*", u"PrisonerStabber*");
            if (is(u"TheBiggerTheyAre")) // 82B9D050
                return enemies(u"PrisonerJuggernaut", u"PrisonerJuggernaut*");
            return 0;
        }

        // Function 292, 82B9AAA8: the others are earned only when a step of a level says so
        bool IsEarned(ScriptMachine& m, EngineState& state, ScriptObject& achievement)
        {
            return As(m, &achievement, kCounts)
                && CountFor(m, state, achievement) >= std::max(Field<int32_t>(m, achievement, u"Value"), Field<int32_t>(m, achievement, u"ValueToCheck"));
        }

        // Each of the service's list, with the usual object of its class, which stands for it
        void Each(ScriptMachine& m, ScriptObject& service, const auto& what)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"Achievements");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, service, u"Achievements", all, i);
                what(one, [&]() -> ScriptObject& {
                    ScriptObject* const kind = m.Use(one.Get<ScriptObject*>(u"Type"));
                    return kind ? Needed(m.Use(m.DefaultObject(kind))) : throw ScriptError("an achievement of no kind");
                });
            }
        }
        uint8_t* StateOf(ScriptMachine& m, ScriptObject& service, int32_t number)
        {
            const ScriptArray& all = Field<ScriptArray>(m, service, u"Achievements");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, service, u"Achievements", all, i); one.Get<int32_t>(u"Id") == number)
                    return &one.Get<uint8_t>(u"State");
            return nullptr;
        }
        void Win(ScriptMachine& m, ScriptObject& service, int32_t number)
        {
            if (uint8_t* const now = StateOf(m, service, number); now && *now == kLocked)
                *now = kWon;
        }

        // 82A51428
        void Restart(ScriptMachine& m, ScriptObject& service)
        {
            Each(m, service, [&](const Members& one, const auto& kind) {
                ScriptObject& achievement = kind();
                one.Get<int32_t>(u"Id") = NumberOf(m, achievement), one.Get<uint8_t>(u"State") = kLocked;
                if (As(m, &achievement, kCounts)) // function 296, 82B9A2A8
                    Field<int32_t>(m, achievement, u"ValueToCheck") = 0;
            });
        }

        ScriptObject* Controller(ScriptMachine& m, EngineState& state) // 82A12CF0
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            ScriptObject* const first = players.count > 0 ? m.Use(At(players, 0)) : nullptr;
            return first ? As(m, Field<ScriptObject*>(m, *first, u"Actor"), u"Engine.PlayerController") : nullptr;
        }
        ScriptObject* Local(ScriptMachine& m, EngineState& state) // 82A51078
        {
            ScriptObject* const controller = Controller(m, state);
            return controller ? As(m, Field<ScriptObject*>(m, *controller, u"Player"), u"Engine.LocalPlayer") : nullptr;
        }

        // 82AE2B48: for how long a subtitle still stays; 0 if there is none that the player sees
        float SubtitleStays(ScriptMachine& m, EngineState& state, ScriptObject& subtitles)
        {
            const bool wanted = GameOf(m, state) && PlayerSetting(m, state, int32_t(Setting::Subtitles)) > 0; // function 1012 of the game, 82B67AB0
            const ObjectVariable& tracks = VariableOf(m, *subtitles.type, u"Tracks");
            for (uint32_t i = 0; i < tracks.count; i++)
            {
                const Members track(m, *tracks.structure, subtitles.data + tracks.offset + size_t(i) * tracks.element_size);
                const ScriptArray& all = track.Get<ScriptArray>(u"Subtitles");
                if (all.count == 0)
                    continue;
                const Members last = track.InList(u"Subtitles", all.count - 1);
                if (last.Get<bool>(u"bIsSpeech") && !wanted)
                    continue;
                if (const float end = last.Get<float>(u"Duration") + last.Get<float>(u"StartTime"); end > 0.0f)
                    return end - track.Get<float>(u"Elapsed");
            }
            return 0.0f;
        }

        // Function 324, 82B9AC50: no text on the screen, no scene that only plays, nobody dies, and the diary is closed
        bool IsGoodMoment(ScriptMachine& m, EngineState& state)
        {
            constexpr uint8_t kWithItems = 2;
            constexpr uint32_t kDeath = 28;
            if (ScriptObject* const screen = m.Use(Notices(m, state)))
                if (ScriptObject* const film = m.Use(Field<ScriptObject*>(m, *screen, u"Movie")); film && FilmShows(state, *film)) // function 300, 82AE3008
                {
                    if (uint8_t(Inside(m, *screen, u"LayoutType").Get<int32_t>(u"CurrentType")) == kWithItems && Inside(m, *screen, u"PendingItems").Get<float>(u"DisplayedFor") > 0.0f)
                        return false;
                    if (ScriptObject* const subtitles = m.Use(Field<ScriptObject*>(m, *screen, u"Subtitles")); subtitles && SubtitleStays(m, state, *subtitles) > 0.0f)
                        return false;
                }
            if (ScriptObject* const controller = Controller(m, state))
            {
                if (Field<bool>(m, *controller, u"bCinematicMode"))
                    return false;
                if (ScriptObject* const person = As(m, Field<ScriptObject*>(m, *controller, u"Pawn"), u"SHGame.SHPawn"); person && HasState(m, *person, kDeath))
                    return false;
            }
            ScriptObject* const diary = Diary(m, state);
            return !diary || !Field<bool>(m, *diary, u"bVisible");
        }

        // ---- The platform's side: OnlineSubsystemLive ----
        constexpr uint8_t kPlayers = 4;

        // 82958B60: whoever of a player's list waits
        void TellWaiting(ScriptMachine& m, ScriptObject& online, uint8_t user, const char16_t* list, const auto& value)
        {
            const ObjectVariable& lists = VariableOf(m, *online.type, u"PerUserDelegates");
            const Members own(m, *lists.structure, online.data + lists.offset + size_t(user) * lists.element_size);
            const ScriptArray& waiting = own.Get<ScriptArray>(list);
            const std::vector<ScriptDelegate> told(reinterpret_cast<const ScriptDelegate*>(waiting.data), reinterpret_cast<const ScriptDelegate*>(waiting.data) + waiting.count);
            for (const ScriptDelegate& one : told)
                CallNamed(m, online, one, [&](const ScriptFunction& f, std::byte* values) {
                    if (!f.parameters.empty() && f.parameters[0]->element_size == sizeof(value))
                        std::memcpy(values + f.parameters[0]->offset, &value, sizeof(value));
                });
        }

        // What the console keeps of a list that it has read. This game asks only for its own, which has the number 0.
        int32_t KeptAt(ScriptMachine& m, ScriptObject& online, uint8_t user, int32_t title)
        {
            const ScriptArray& all = Field<ScriptArray>(m, online, u"AchievementList");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, online, u"AchievementList", all, i); one.Get<int32_t>(u"PlayerNum") == user && one.Get<int32_t>(u"TitleId") == title)
                    return i;
            return -1;
        }
        Members KeptOrNew(ScriptMachine& m, ScriptObject& online, uint8_t user, int32_t title) // 829E21D0
        {
            ScriptArray& all = Field<ScriptArray>(m, online, u"AchievementList");
            int32_t i = KeptAt(m, online, user, title);
            if (i < 0)
            {
                InsertInArray(ElementOf(m, online, u"AchievementList"), all, i = all.count, 1);
                const Members one = InList(m, online, u"AchievementList", all, i);
                one.Get<int32_t>(u"PlayerNum") = user, one.Get<int32_t>(u"TitleId") = title;
            }
            return InList(m, online, u"AchievementList", all, i);
        }

        bool Unlock(ScriptMachine& m, EngineState& state, ScriptObject& online, uint8_t user, int32_t id) // 829EDCE8
        {
            if (user >= kPlayers)
                return false;
            if (!state.achievements.give || !state.achievements.give(user, id))
                return TellWaiting(m, online, user, u"AchievementDelegates", false), false;
            if (const int32_t old = KeptAt(m, online, user, 0); old >= 0) // 829E23D8
                RemoveFromArray(ElementOf(m, online, u"AchievementList"), Field<ScriptArray>(m, online, u"AchievementList"), old, 1);
            return state.achievements.waits.push_back({ user, false }), true;
        }

        bool Read(ScriptMachine& m, EngineState& state, ScriptObject& online, uint8_t user, int32_t title) // 829F1DF0
        {
            if (user >= kPlayers)
                throw ScriptError("achievements of a player that the console can't have");
            if (title != 0)
                throw NotWritten("achievements of another game");
            uint8_t& now = KeptOrNew(m, online, user, title).Get<uint8_t>(u"ReadState");
            if (now == kNotRead)
                return now = kReading, state.achievements.waits.push_back({ user, true }), true;
            if (now == kReading)
                return true;
            const bool there = now == kRead;
            TellWaiting(m, online, user, u"AchievementReadDelegates", title);
            return there;
        }

        void Fill(EngineState& state, const Members& kept, uint8_t user)
        {
            const std::vector<EngineState::KnownAchievement> known = state.achievements.known ? state.achievements.known(user) : std::vector<EngineState::KnownAchievement>{};
            ScriptArray& all = kept.Get<ScriptArray>(u"Achievements");
            ResizeArray(kept.ElementOf(u"Achievements"), all, 0);
            ResizeArray(kept.ElementOf(u"Achievements"), all, int32_t(known.size()));
            for (size_t i = 0; i < known.size(); i++)
            {
                const Members to = kept.InList(u"Achievements", int32_t(i));
                to.Get<int32_t>(u"Id") = known[i].id, to.Get<int32_t>(u"GamerPoints") = known[i].points;
                to.Get<std::u16string>(u"AchievementName") = known[i].name, to.Get<std::u16string>(u"Description") = known[i].description, to.Get<std::u16string>(u"HowTo") = known[i].how;
                to.Get<bool>(u"bIsSecret") = known[i].secret, to.Get<bool>(u"bWasAchievedOnline") = known[i].won_online, to.Get<bool>(u"bWasAchievedOffline") = known[i].won;
            }
        }

        // 82A516E0: those that the platform says the player has are not told again
        void TakeKnown(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptFunction* const f = m.FindFunction(service, m.NameFrom(u"GetOnlineAchievements"));
            if (!f || f->parameters.size() != 2)
                throw ScriptError("achievements that nobody can ask for");
            ScriptObject* const local = Local(m, state);
            std::vector<int32_t> won;
            int32_t known = 0;
            bool answer = false;
            m.Event(service, *f, [&](std::byte* values) { *reinterpret_cast<ScriptObject**>(values + f->parameters[0]->offset) = local; }, [&](const std::byte* values) {
                const ObjectVariable& list = *f->parameters[1];
                const ScriptArray& all = *reinterpret_cast<const ScriptArray*>(values + list.offset);
                known = all.count;
                for (int32_t i = 0; i < all.count; i++)
                    if (const Members one(m, *list.element->structure, all.data + size_t(i) * list.element->element_size); one.Get<bool>(u"bWasAchievedOnline") || one.Get<bool>(u"bWasAchievedOffline"))
                        won.push_back(one.Get<int32_t>(u"Id"));
            }, reinterpret_cast<std::byte*>(&answer));
            if (!answer)
                return;
            if (known != Field<ScriptArray>(m, service, u"Achievements").count)
                return m.Warn("the platform has other achievements than the game");
            for (const int32_t id : won)
                if (uint8_t* const now = StateOf(m, service, id))
                    *now = kUnlocked;
                else
                    m.Warn("an achievement that the game does not have");
        }
    }

    ScriptObject* Achievements(ScriptMachine& m, EngineState& state) { return Subsystem(m, state, u"OurGameOnlineSubsystem.OurAchievements"); }

    void WinAchievement(ScriptMachine& m, EngineState& state, ScriptObject& achievement)
    {
        if (ScriptObject* const service = Achievements(m, state))
            Win(m, *service, NumberOf(m, achievement));
    }

    bool CanGiveAchievements(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const controller = Local(m, state) ? Controller(m, state) : nullptr;
        ScriptObject* const online = controller ? m.Use(Field<ScriptObject*>(m, *controller, u"OnlineSub")) : nullptr;
        return online && Field<ScriptObject*>(m, *online, u"PlayerInterface");
    }

    void GiveEarned(ScriptMachine& m, EngineState& state, ScriptObject& service, bool at_once)
    {
        if (!at_once && !IsGoodMoment(m, state))
            return;
        const ScriptArray& all = Field<ScriptArray>(m, service, u"Achievements");
        for (int32_t i = 0; i < all.count; i++)
            if (const Members one = InList(m, service, u"Achievements", all, i); one.Get<uint8_t>(u"State") == kWon && CanGiveAchievements(m, state))
                if (m.AskWith(service, u"UnlockUsingOnlineSubSystem", Local(m, state), one.Get<int32_t>(u"Id")))
                    InList(m, service, u"Achievements", all, i).Get<uint8_t>(u"State") = kTold;
    }

    void BeginAchievements(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        Restart(m, service);
        m.Tell(service, u"RegisterCallbacks", Local(m, state));
        Field<uint8_t>(m, service, u"OnlineAchievementsState") = kUnknown;
    }

    void TickAchievements(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        if (std::exchange(state.saved.check_achievements, false)) // what an old game had counted already is no reason for one
            Each(m, service, [&](const Members& one, const auto& kind) {
                if (one.Get<uint8_t>(u"State") != kLocked || !one.Get<ScriptObject*>(u"Type"))
                    return;
                if (ScriptObject& achievement = kind(); As(m, &achievement, kCounts)) // function 300, 82B9AB08
                    Field<int32_t>(m, achievement, u"ValueToCheck") = std::max(Field<int32_t>(m, achievement, u"Value"), int32_t(uint32_t(CountFor(m, state, achievement)) + 1));
            });
        switch (Field<uint8_t>(m, service, u"OnlineAchievementsState")) // 82A511C0
        {
        case kUnknown: m.AskWith(service, u"ReadOnlineAchievements", Local(m, state)); break;
        case kKnown:
            Each(m, service, [&](const Members& one, const auto& kind) {
                if (uint8_t& now = one.Get<uint8_t>(u"State"); now == kLocked && IsEarned(m, state, kind()))
                    now = kWon;
            });
            GiveEarned(m, state, service, false);
            break;
        default: break;
        }
    }

    void EndAchievements(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        if (ScriptObject* const local = Local(m, state); local && m.AskWith(service, u"IsPlayerSignedIn", Field<int32_t>(m, *local, u"ControllerId")))
            GiveEarned(m, state, service, true);
        m.Tell(service, u"UnregisterCallbacks", Local(m, state));
    }

    void FinishAchievements(ScriptMachine& m, EngineState& state, ScriptObject& online)
    {
        for (const auto& wait : std::exchange(state.achievements.waits, {}))
            if (!wait.reads)
                TellWaiting(m, online, wait.user, u"AchievementDelegates", true);
            else if (const int32_t at = KeptAt(m, online, wait.user, 0); at >= 0) // else one was given meanwhile, and the list is read again
            {
                const Members kept = InList(m, online, u"AchievementList", Field<ScriptArray>(m, online, u"AchievementList"), at);
                Fill(state, kept, wait.user);
                kept.Get<uint8_t>(u"ReadState") = kRead;
                TellWaiting(m, online, wait.user, u"AchievementReadDelegates", int32_t(0));
            }
    }

    void RegisterAchievements(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"OurGameOnlineSubsystem.OurAchievement.GetId", [](NativeCall& call) { call.Return(NumberOf(call.machine, *call.self)); });
        machine.Register(u"OurGameOnlineSubsystem.OurAchievement.Unlock", [&state](NativeCall& call) { WinAchievement(call.machine, state, *call.self); }); // 82A4F198
        machine.Register(u"OurGameOnlineSubsystem.OurAchievement.IsUnlocked", [&state](NativeCall& call) { // 82A4F0E8
            ScriptObject* const service = Achievements(call.machine, state);
            const uint8_t* const now = service ? StateOf(call.machine, *service, NumberOf(call.machine, *call.self)) : nullptr;
            call.Return(now && *now >= kWon);
        });
        machine.Register(u"OurGameOnlineSubsystem.OurAchievements.Unlock", [](NativeCall& call) { Win(call.machine, *call.self, call.Get<int32_t>(0)); }); // 82A518A8
        machine.Register(u"OurGameOnlineSubsystem.OurAchievements.DoesOnlineSubSystemExist", [&state](NativeCall& call) { call.Return(CanGiveAchievements(call.machine, state)); });
        machine.Register(u"OurGameOnlineSubsystem.OurAchievements.OnLoginChange", [&state](NativeCall& call) { // 82A51650
            ScriptObject* const local = Local(call.machine, state);
            if (!local || Field<int32_t>(call.machine, *local, u"ControllerId") != call.Get<uint8_t>(0))
                return;
            Restart(call.machine, *call.self);
            Field<uint8_t>(call.machine, *call.self, u"OnlineAchievementsState") = kUnknown;
        });
        machine.Register(u"OurGameOnlineSubsystem.OurAchievements.OnAchievementUnlocked", [](NativeCall& call) { // 82A516C8: the list is read again
            if (call.Get<bool>(0))
                Field<uint8_t>(call.machine, *call.self, u"OnlineAchievementsState") = kUnknown;
        });
        machine.Register(u"OurGameOnlineSubsystem.OurAchievements.OnAchievementsChanged", [&state](NativeCall& call) { TakeKnown(call.machine, state, *call.self); });
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.UnlockAchievement", [&state](NativeCall& call) { // 829DF4A0
            call.Return(Unlock(call.machine, state, *call.self, call.Get<uint8_t>(0), call.Get<int32_t>(1)));
        });
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.ReadAchievements", [&state](NativeCall& call) { // 829E1308
            call.Return(Read(call.machine, state, *call.self, call.Get<uint8_t>(0), call.Get(1, int32_t(0))));
        });
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.GetAchievements", [](NativeCall& call) { // 829E1470, 829F2068
            ScriptMachine& m = call.machine;
            const Members kept = KeptOrNew(m, *call.self, call.Get<uint8_t>(0), call.Get(2, int32_t(0)));
            CopyValue(VariableOf(m, kept.Type(), u"Achievements"), reinterpret_cast<std::byte*>(&call.Get<ScriptArray>(1)), reinterpret_cast<const std::byte*>(&kept.Get<ScriptArray>(u"Achievements")));
            call.Return(kept.Get<uint8_t>(u"ReadState"));
        });
    }
}
