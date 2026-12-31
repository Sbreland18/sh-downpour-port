// The rarer kinds of contests with an enemy (contests.cpp), and places where the player's keys do something else for a while (player_buttons.cpp).
// With a made-up mind and no game data. The comparison with the original is native/parity/mind_parity.inl.

#include "ai_commands.h"
#include "mind_world.h"
#include "minds.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    using namespace MindTest;

    bool Near(float a, float b) { return std::abs(a - b) < 1e-4f; }

    struct Test : BehavingWorld
    {
        using Objects = std::vector<ScriptObject*>;
        using MindWorld::Of;
        enum Command : uint8_t { kUnderWay = 1, kDone = 3 };
        enum Type : uint8_t { kBetweenTwo, kOnce, kAsFast, kAsFastAgainAndAgain }; // how a film goes with its progress

        ScriptObject* TheOne(const Objects& all, const char16_t* cls)
        {
            const auto it = std::ranges::find_if(all, [&](ScriptObject* one) { return IsA(one, cls); });
            return it == all.end() ? nullptr : *it;
        }
        ScriptObject* Starts(const Objects& all) { return TheOne(all, u"SHGameAI.SHAICommandBlendStart"); }
        bool Shows(const Objects& all, float how_far)
        {
            ScriptObject* const one = TheOne(all, u"SHGameAI.SHAICommandProgress");
            return one && Near(Real(*one, u"m_Progress"), how_far);
        }

        // ---- Contests ----

        struct Fight
        {
            ScriptObject &contest, &film;
        };
        Fight FightWith(const char16_t* kind) // how well it goes is the number at which it begins, and so is how far the film is
        {
            const Fight f{ Behaviour(u"PlayerContestTypeRepeatedPressing"), Behaviour((u"PlayerContestAnimate" + std::u16string(kind)).c_str()) };
            In(f.contest, u"m_Animation") = &f.film, In(f.film, u"m_Contest") = &f.contest, Real(f.contest, u"m_IntensityActual") = 0.25f;
            Put(f.film, u"m_OtherActors", { info }), In(f.film, u"m_Instigator") = info, Byte(f.film, u"m_AttachmentType") = 2, Of<ScriptName>(f.film, u"m_AttachmentBone") = Name(u"Hand");
            return f;
        }
        bool IsFilm(ScriptObject* one, Type type, const char16_t* first, const char16_t* second)
        {
            return one && Byte(*one, u"m_ProgressType") == type && Of<ScriptName>(*one, u"m_Pose0") == Name(first) && Of<ScriptName>(*one, u"m_Pose1") == (second ? Name(second) : ScriptName{}) && Count(*one, u"m_OtherActors") == 1 &&
                   Byte(*one, u"m_AttachmentType") == 2 && Of<ScriptName>(*one, u"m_AttachmentBone") == Name(u"Hand");
        }

        void Loops()
        {
            const Fight f = FightWith(u"SpeedLooped"), g = FightWith(u"Blend2Looped");
            Of<ScriptName>(f.film, u"m_AnimationName") = Name(u"Struggle"), Of<ScriptName>(g.film, u"m_AnimationName0") = Name(u"Low"), Of<ScriptName>(g.film, u"m_AnimationName1") = Name(u"High");
            Yes(f.film, u"m_Winner") = Yes(f.film, u"m_InInitialPosition") = true;
            Expect(Begin(f.film) == kGoesOn && !Yes(f.film, u"m_Winner") && !Yes(f.film, u"m_InInitialPosition") && IsFilm(Starts(Given()), kAsFastAgainAndAgain, u"Struggle", nullptr), "a film that goes as fast as the contest");
            Expect(Begin(g.film) == kGoesOn && IsFilm(Starts(Given()), kBetweenTwo, u"Low", u"High"), "a film between two poses");
            for (ScriptObject* film : { &f.film, &g.film })
            {
                const bool on = GoOn(*film) == kGoesOn && Shows(Given(), 0.25f) && Near(Real(*film, u"m_Progress"), 0.25f);
                Yes(*film, u"m_Looser") = true;
                Expect(on && GoOn(*film) == kEnds && Shows(Given(), 0.25f), "it shows how far it is, until it is decided");
            }
        }

        void OnceBetweenTwo()
        {
            const Fight f = FightWith(u"Blend2NonLooped");
            Of<ScriptName>(f.film, u"m_AnimationName0") = Name(u"Low"), Of<ScriptName>(f.film, u"m_AnimationName1") = Name(u"High");
            Of<ScriptName>(f.film, u"m_ContestStartNotification") = Name(u"Starts"), Of<ScriptName>(f.film, u"m_ContestEndNotification") = Name(u"Stops");
            for (const char16_t* note : { u"Starts", u"Stops" })
                KeepInMind(machine, state, *memory, Name(note), info);
            Begin(f.film);
            const auto known = [&](const char16_t* note) { return KeptInMind(machine, state, *memory, Name(note)) != nullptr; };
            ScriptObject* const film = Starts(Given());
            Expect(IsFilm(film, kOnce, u"Low", u"High") && !known(u"Starts") && !known(u"Stops"), "a film that runs once, and forgets old notes");

            const auto shows = [&](float how_far, uint8_t life) { return GoOn(f.film) == life && Shows(Given(), how_far) && Near(Real(f.film, u"m_Progress"), how_far); };
            const bool on = shows(0.25f, kGoesOn);
            Yes(f.film, u"m_Winner") = true;
            const bool won = shows(1, kGoesOn);
            Yes(f.film, u"m_Winner") = false, Yes(f.film, u"m_Looser") = true;
            const bool lost = shows(0, kGoesOn);
            Yes(f.film, u"m_FailFromMiddlePossible") = true;
            const bool leaves = shows(0, kEnds);
            Byte(f.film, u"m_Status") = kGoesOn, Yes(f.film, u"m_Looser") = false, Yes(f.film, u"m_Canceled") = true;
            const bool stays = shows(0, kGoesOn);
            Yes(f.film, u"m_CancelFromMiddlePossible") = true;
            Expect(on && won && lost && leaves && stays && shows(0, kEnds), "it goes to its end or its beginning, or is left in the middle");
            Byte(f.film, u"m_Status") = kGoesOn, Byte(*film, u"m_Status") = kDone;
            Expect(GoOn(f.film) == kEnds && Given().empty(), "over");
        }

        void OnceAsFast()
        {
            const Fight f = FightWith(u"Speed");
            Of<ScriptName>(f.film, u"m_AnimationName") = Name(u"Push"), Of<ScriptName>(f.film, u"m_IdleAnimationNameProgress0") = Name(u"Rest"), Of<ScriptName>(f.film, u"m_IdleAnimationNameProgress1") = Name(u"Open");
            Begin(f.film);
            ScriptObject* film = Starts(Given());
            Expect(IsFilm(film, kAsFast, u"Push", nullptr) && Of<ScriptName>(*film, u"m_IdleProgress0") == Name(u"Rest") && Of<ScriptName>(*film, u"m_IdleProgress1") == Name(u"Open"), "a film that goes on as long as somebody tries");
            const bool on = GoOn(f.film) == kGoesOn && Shows(Given(), 0.25f);
            Byte(*film, u"m_Status") = 4, GoOn(f.film); // it did not come to its end
            Objects all = Given();
            film = Starts(all);
            Expect(on && film && Shows(all, 0.25f) && !Yes(f.film, u"m_InInitialPosition"), "it begins again");
            Byte(*film, u"m_Status") = 4, Real(f.contest, u"m_IntensityActual") = 0;
            const bool rests = GoOn(f.film) == kGoesOn && Given().empty() && Yes(f.film, u"m_InInitialPosition");
            Yes(f.film, u"m_Looser") = true;
            Expect(rests && GoOn(f.film) == kEnds, "at its beginning it can be lost");
            const auto decided = [&](const char16_t* how, const char16_t* possible) {
                Real(f.contest, u"m_IntensityActual") = 0.5f, Begin(f.film), Given(), Yes(f.film, how) = true;
                const bool waits = GoOn(f.film) == kGoesOn;
                Yes(f.film, possible) = true;
                const bool ends = GoOn(f.film) == kEnds;
                return Yes(f.film, possible) = false, waits && ends;
            };
            Expect(decided(u"m_Looser", u"m_FailFromMiddlePossible") && decided(u"m_Canceled", u"m_CancelFromMiddlePossible"), "in the middle only if that is possible");
            Begin(f.film), film = Starts(Given()), Byte(*film, u"m_Status") = kDone;
            Expect(GoOn(f.film) == kEnds && Yes(f.film, u"m_Winner"), "at its end it is won");
        }

        void Turning()
        {
            const Fight f = FightWith(u"VirtualProgress");
            ScriptObject &turns = Behaviour(u"PlayerContestTypeTurning"), &x = Make(u"OurGameInput.InputRule_Axis"), &y = Make(u"OurGameInput.InputRule_Axis");
            In(turns, u"m_Animation") = &f.film, In(turns, u"m_RuleHorizontal") = &x, In(turns, u"m_RuleVertical") = &y;
            Real(turns, u"m_IntensityMinimal") = -1, Real(turns, u"m_IntensityMaximal") = 1, Real(turns, u"m_IntensityInitial") = 0.5f, Real(turns, u"m_MaximalIntensityDeltaPerSecond") = 100, Real(turns, u"m_MinimalDistanceFromCentreToRead") = 0.2f;
            Begin(turns);
            Expect(Real(turns, u"m_TurnsPerSecondToGainMaximalSpeed") == 1 && Real(turns, u"m_IntensityActual") == 0.5f && Real(turns, u"m_IntensityIdeal") == 0.5f, "turning a stick begins");
            Real(turns, u"m_TurnsPerSecondToGainMaximalSpeed") = 5;
            const auto stick = [&](float to_x, float to_y) { return Real(x, u"Value") = to_x, Real(y, u"Value") = to_y, GoOn(turns), Real(turns, u"m_IntensityIdeal"); };
            const bool first = stick(0.8f, 0) == 0 && Real(turns, u"m_IntensityActual") == 0; // nothing to compare it with
            // A quarter of a turn in a tenth of a second is 2.5 turns a second
            const bool one_way = Near(stick(0, 0.5f), 0.5f) && Near(Real(turns, u"m_IntensityActual"), 0.5f), back = Near(stick(1, 0), -0.5f);
            Yes(turns, u"m_FlipSides") = true;
            const bool flipped = Near(stick(0, 1), -0.5f);
            Expect(first && one_way && back && flipped && stick(0.1f, 0.1f) == 0 && stick(1, 0) == 0, "how fast somebody turns it, and which way");
            Yes(f.film, u"m_Winner") = true;
            const bool won = stick(0, 1) == 1;
            Yes(f.film, u"m_Winner") = false, Yes(f.film, u"m_Looser") = true;
            const bool lost = stick(0, 1) == -1;
            Yes(f.film, u"m_Looser") = false, In(turns, u"m_RuleHorizontal") = In(turns, u"m_RuleVertical") = nullptr, Real(turns, u"m_MaximalIntensityDeltaPerSecond") = 1;
            Expect(won && lost && stick(1, 0) == 0 && Near(Real(turns, u"m_IntensityActual"), -0.9f), "all or nothing when it is decided, and none without a stick");
        }

        void Deciding()
        {
            const Fight f = FightWith(u"VirtualProgress");
            ScriptObject &fight = Behaviour(u"PlayerContest"), &rule = Make(u"OurGameInput.InputRule"), &turns = Behaviour(u"PlayerContestTypeTurning");
            In(fight, u"m_Contest") = &f.contest, In(fight, u"m_Animation") = &f.film, In(f.contest, u"m_SequenceRule") = &Make(u"OurGameInput.InputRule");
            Real(f.contest, u"m_IntensityMaximal") = 1;
            const auto condition = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& one = Behaviour((u"PlayerContestCondition" + std::u16string(kind)).c_str());
                return In(one, u"m_Contest") = &f.contest, In(one, u"m_Animation") = &f.film, one;
            };
            ScriptObject &late = condition(u"TimeExpired"), &pressed = condition(u"ButtonPressed"), &rests = condition(u"ContestOrAnimationStarted"), &over = condition(u"ContestOrAnimationEnded"), &both = condition(u"Clause");
            Real(late, u"m_ExpirationTime") = 2, In(pressed, u"m_SequenceRule") = &rule;
            const auto wins = [&](ScriptObject& decides) {
                Byte(f.film, u"m_Status") = kBegins, Put(fight, u"m_ContestWinningCondition", { &decides });
                Begin(fight), Byte(f.contest, u"m_Status") = kGoesOn;
            };
            const auto won = [&] { return GoOn(fight), Yes(f.film, u"m_Winner"); };
            wins(late);
            const bool early = !won();
            Time(12);
            const bool just = !won();
            Time(12.5f);
            Expect(Real(late, u"m_Started") == 10 && early && just && won(), "a contest that is won after some time");

            Asked(), wins(pressed);
            const bool not_yet = !won();
            const Objects asked = Asked();
            const bool rules = asked.size() == 1 && Count(*asked[0], u"m_Rules") == 2 && At(*asked[0], u"m_Rules", 1) == &rule;
            Byte(rule, u"Result") = 3;
            Expect(not_yet && rules && won() && Yes(pressed, u"m_Fulfilled"), "or as soon as a button is pressed");
            Byte(rule, u"Result") = 0, Yes(pressed, u"m_Fulfilled") = false;

            wins(rests);
            const bool away = !won();
            Yes(f.film, u"m_InInitialPosition") = true;
            Expect(away && won(), "or when its film is where it began");
            wins(over);
            const bool goes_on = !won();
            Byte(f.contest, u"m_Status") = kEnds; // it is gone after its turn
            Expect(goes_on && won(), "or when it is over");

            // All of several conditions, or any of them
            Put(both, u"m_Conditions", { &late, &pressed }), Asked(), wins(both), GoOn(fight);
            const Objects all = Asked();
            const bool inner = all.size() == 1 && Count(*all[0], u"m_Rules") == 2;
            Time(20);
            const bool one = !won();
            Yes(pressed, u"m_Fulfilled") = true;
            const bool two = won();
            Yes(pressed, u"m_Fulfilled") = false, Byte(both, u"m_Operation") = 1, wins(both);
            const bool none = !won();
            Time(30);
            const bool any = won();
            Put(both, u"m_Conditions", {}), wins(both);
            Expect(inner && one && two && none && any && !won(), "or when several things are so");

            ScriptObject &x = Make(u"OurGameInput.InputRule_Axis"), &y = Make(u"OurGameInput.InputRule_Axis");
            In(fight, u"m_Contest") = &turns, In(turns, u"m_Animation") = &f.film, In(f.film, u"m_Contest") = &turns, In(turns, u"m_RuleHorizontal") = &x, In(turns, u"m_RuleVertical") = &y;
            Asked(), wins(late), Byte(turns, u"m_Status") = kGoesOn, GoOn(fight);
            const Objects sticks = Asked();
            Expect(sticks.size() == 1 && Count(*sticks[0], u"m_Rules") == 2 && At(*sticks[0], u"m_Rules", 0) == &y && At(*sticks[0], u"m_Rules", 1) == &x, "the two ways of a stick");

            // A film with notes: it runs between two of them
            const Fight g = FightWith(u"Blend2NonLooped");
            Of<ScriptName>(g.film, u"m_ContestStartNotification") = Name(u"Starts"), Of<ScriptName>(g.film, u"m_ContestEndNotification") = Name(u"Stops");
            In(fight, u"m_Contest") = &g.contest, In(fight, u"m_Animation") = &g.film, In(g.contest, u"m_SequenceRule") = &rule, Put(fight, u"m_ContestWinningCondition", {});
            Byte(g.film, u"m_Status") = kBegins, Begin(fight), GoOn(fight);
            const bool before = !Yes(fight, u"m_ContestTimeStarted");
            KeepInMind(machine, state, *memory, Name(u"Starts"), info), GoOn(fight);
            const bool during = Yes(fight, u"m_ContestTimeStarted") && !Yes(fight, u"m_ContestTimeEnded");
            KeepInMind(machine, state, *memory, Name(u"Stops"), info), GoOn(fight);
            Expect(before && during && Yes(fight, u"m_ContestTimeEnded") && Yes(g.film, u"m_Looser"), "the contest lasts from one note of its film to the other");
        }

        // ---- What the keys do ----

        ScriptObject& Simple(const char16_t* kind, const char16_t* id)
        {
            ScriptObject& one = Make(u"SHGameAI.PlayerAction" + std::u16string(kind));
            return Of<ScriptName>(one, u"m_RequestID") = Name(id), one;
        }
        void Press(const char16_t* id)
        {
            ScriptObject& one = Make(u"SHGame.SHAIServiceRequestInput");
            Of<ScriptName>(one, u"m_ID") = Name(id), Put(*input, u"m_InputRequests", { &one });
        }

        void Allowed()
        {
            ScriptObject &keys_do = Behaviour(u"PlayerCustomizable"), &acts = Simple(u"DirectControlAction", u"Act"), &strikes = Simple(u"DirectControlAttack", u"Strike"), &never = Simple(u"Attack", u"Act");
            Put(keys_do, u"m_AllowedSimpleActions", { nullptr, &acts, &strikes, &never, &Simple(u"Attack", u"Hit"), &Simple(u"AttackReleased", u"Release") });
            Of<ScriptName>(acts, u"m_ActionIdentifier") = Name(u"Turn wheel"), Of<ScriptName>(strikes, u"m_AttackIdentifier") = Name(u"Pipe"), Byte(strikes, u"m_AttackType") = 3;
            Way(*In(*body, u"m_Position"), u"m_Act") = { 10, 20, 30 };
            const auto press = [&](const char16_t* id) { return Press(id), GoOn(keys_do), OneGiven(); };
            const auto acts_as = [&](uint8_t type, const char16_t* cls) {
                Byte(acts, u"m_ActionType") = type;
                ScriptObject* const command = press(u"Act");
                return IsA(command, cls) && Of<ScriptName>(*command, u"m_AnimID") == Name(u"Turn wheel");
            };
            Expect(acts_as(1, u"SHGameAI.SHAICommandBodyAnim") && acts_as(3, u"SHGameAI.SHAICommandSpecialAnim") && acts_as(2, u"SHGameAI.SHAICommandHandAnim") && !In(acts, u"m_InputRequest"), "an action of a place");
            Yes(acts, u"m_OneAtTime") = true;
            Expect(!press(u"Act") && !press(u"Something else"), "one at a time, and only what is allowed");

            const bool unarmed = !press(u"Strike");
            Yes(*now, u"m_WeaponReady") = true;
            ScriptObject* const blow = press(u"Strike");
            const auto is_blow = [&](ScriptObject* one, uint8_t type, const char16_t* weapon) {
                return IsA(one, u"SHGameAI.SHAICommandAttack") && Byte(*one, u"m_Type") == type && Of<ScriptName>(*one, u"m_Weapon") == Name(weapon) && IsA(In(*one, u"m_Target"), u"SHGameAI.AIAgentPseudoActor");
            };
            const bool strikes_once = is_blow(blow, 3, u"Pipe");
            const Vector there = strikes_once ? Way(*In(*blow, u"m_Target"), u"m_PseudoPosition") : Vector{};
            Yes(strikes, u"m_OneAtTime") = true;
            Expect(unarmed && strikes_once && Near(there.x, 210) && Near(there.y, 20) && Near(there.z, 30) && !press(u"Strike"), "a blow of a place, two metres ahead");

            Expect(is_blow(press(u"Hit"), 0, u"ActualWeapon") && is_blow(press(u"Release"), 5, u"ActualWeapon"), "a blow, and letting go");
            Yes(*now, u"m_WeaponReady") = false;
            ScriptObject* const several = press(u"Hit");
            const Objects parts = several ? PartsOf(*several) : Objects{};
            const bool takes = parts.size() == 2 && IsA(parts[0], u"SHGameAI.SHAICommandEquip") && Of<std::u16string>(*parts[0], u"m_ItemName") == u"DefaultMeleeWeaponIdentifier";
            const Objects both = takes ? PartsOf(*parts[1]) : Objects{};
            const Objects later = both.size() == 2 ? PartsOf(*both[1]) : Objects{};
            Expect(takes && both.size() == 2 && is_blow(both[0], 0, u"ActualWeapon") && later.size() == 2 && Near(Real(*later[0], u"m_WaitTime"), 0.1f) && is_blow(later[1], 5, u"ActualWeapon"), "first the usual weapon is taken");
        }

        void Things()
        {
            ScriptObject &keys_do = Behaviour(u"PlayerCustomizable"), &uses = Make(u"SHGameAI.PlayerInteractionActionPointUse"), &leaves = Make(u"SHGameAI.PlayerInteractionHidespotLeave"), &agent = Make(u"SHGameAI.AIAgentInteract");
            ScriptObject &pressed = Make(u"SHGame.SHAIServiceRequestInputInteract"), &takes_me = Make(u"SHGameAI.SHAIGlobalRequest");
            Byte(uses, u"m_InteractionId") = 1, Byte(leaves, u"m_InteractionId") = 2, In(pressed, u"m_InteractionAgent") = &agent;
            Put(keys_do, u"m_AllowedInteractions", { &uses, &leaves }), Put(*input, u"m_InputRequests", { &pressed });
            const auto with = [&](uint8_t which) { return Byte(agent, u"m_InteractionId") = which, GoOn(keys_do), OneGiven(); };
            const auto is = [&](ScriptObject* one) { return IsA(one, u"SHGameAI.SHAICommandInteract") && In(*one, u"m_Interaction") == &agent; };
            ScriptObject* const use = with(1);
            Expect(IsA(use, u"OurGameAI.AICommandSerial") && PartsOf(*use).size() == 1 && is(PartsOf(*use)[0]) && !with(3), "using a place");

            const ScriptName out = Name(u"AI_MemTag_TakeMeOutOfHidespot");
            ScriptObject* const leave = with(2);
            const bool noted = is(leave) && KeptInMind(machine, state, *memory, out) == leave;
            const auto taken = [&](uint8_t status) { return KeepInMind(machine, state, *memory, out, &takes_me), Byte(takes_me, u"m_Status") = status, with(2); };
            const bool gives_up = is(taken(0)) && Byte(takes_me, u"m_Status") == 3;
            Expect(noted && gives_up && !taken(2) && Byte(takes_me, u"m_Status") == 2, "leaving a hiding place, unless somebody took the player out of it");
        }

        std::vector<std::pair<ScriptName, std::u16string>> KeysOf(ScriptObject& rules)
        {
            std::vector<std::pair<ScriptName, std::u16string>> all;
            for (int32_t i = 0; i < Count(rules, u"m_CustomBinding"); i++)
            {
                const Members key = InList(machine, rules, u"m_CustomBinding", List(rules, u"m_CustomBinding"), i);
                all.emplace_back(key.Get<ScriptName>(u"Name"), key.Get<std::u16string>(u"Command"));
            }
            return all;
        }
        void OtherKeys()
        {
            ScriptObject& keys_do = Behaviour(u"PlayerCustomizableWithInputMapping");
            Put(keys_do, u"m_AllowedSimpleActions", { &Simple(u"Attack", u"Hit"), nullptr, &Simple(u"AttackReleased", u"Hit"), &Simple(u"Attack", u"Jump") }), Begin(keys_do);
            Objects asked = Asked();
            const auto keys = asked.size() == 1 ? KeysOf(*asked[0]) : std::vector<std::pair<ScriptName, std::u16string>>{};
            Expect(keys.size() == 10 && keys[0] == std::pair(Name(u"input_MoveForward"), std::u16string(u"cmd_MoveForward")) && keys[7] == std::pair(Name(u"input_LookRight"), std::u16string(u"cmd_LookRight")) &&
                       keys[8] == std::pair(Name(u"Hit"), std::u16string(u"ScriptedKey Hit")) && keys[9] == std::pair(Name(u"Jump"), std::u16string(u"ScriptedKey Jump")) && Byte(*asked[0], u"m_Operation") == 1 &&
                       Count(*asked[0], u"m_Rules") == 1 && !At(*asked[0], u"m_Rules", 0),
                   "each key has its own meaning, once");
            Yes(*now, u"m_WeaponReady") = true, Press(u"Jump"), GoOn(keys_do);
            Expect(IsA(OneGiven(), u"SHGameAI.SHAICommandAttack"), "and does what is allowed");

            ScriptObject &holder = Behaviour(u"HolderCustomInputMapping"), &inner = Behaviour(u"PlayerLockOnEnemy");
            Byte(inner, u"m_Status") = kBegins, Put(holder, u"m_SubBehaviours", { &inner }), Byte(holder, u"m_Operation") = 1, Yes(holder, u"m_RequiredPS3TiltForwardBackward") = true;
            const auto fill = [&](const Members& key, const char16_t* name, const char16_t* does) { key.Get<ScriptName>(u"Name") = Name(name), key.Get<std::u16string>(u"Command") = does, key.Get<bool>(u"Alt") = true; };
            fill(Inside(machine, holder, u"m_ACMoveForward"), u"Ahead", u"walk"), fill(Inside(machine, holder, u"m_ACCameraRight"), u"Right", u"look");
            ResizeArray(ElementOf(machine, holder, u"m_OtherBinding"), List(holder, u"m_OtherBinding"), 1), fill(InList(machine, holder, u"m_OtherBinding", List(holder, u"m_OtherBinding"), 0), u"Knock", u"knock");
            const bool begins = Begin(holder) == kGoesOn;
            asked = Asked();
            const auto own = asked.size() == 1 ? KeysOf(*asked[0]) : std::vector<std::pair<ScriptName, std::u16string>>{};
            Expect(begins && own.size() == 9 && own[0] == std::pair(Name(u"Ahead"), std::u16string(u"walk")) && own[1].second.empty() && own[7].second == u"look" && own[8] == std::pair(Name(u"Knock"), std::u16string(u"knock")) &&
                       InList(machine, *asked[0], u"m_CustomBinding", List(*asked[0], u"m_CustomBinding"), 8).Get<bool>(u"Alt") && Yes(*asked[0], u"m_RequiredPS3TiltForwardBackward") && !Yes(*asked[0], u"m_RequiredPS3TiltLeftRight"),
                   "a holder of behaviours with its own keys");
            Expect(GoOn(holder) == kGoesOn && Byte(inner, u"m_Status") == kGoesOn, "those that it holds have their turn");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Loops, &Test::OnceBetweenTwo, &Test::OnceAsFast, &Test::Turning, &Test::Deciding, &Test::Allowed, &Test::Things, &Test::OtherKeys })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
