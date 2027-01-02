// Characters who are hit, attack, open doors, and hold each other, with people made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "solid_people.h"

#include "statistics.h"

namespace
{
    struct Fights : Solids
    {
        using Solids::Solids;

        // Hit, knocked down and standing up
        static constexpr const char16_t* kBlows[] = { u"Hit Front From Left Soft", u"Hit Front From Right Soft", u"Hit Back From Left Soft", u"Hit Back From Right Soft", u"Hit Front From Left Medium", u"Hit Front From Right Medium", u"Hit Back From Left Medium", u"Hit Back From Right Medium",
                                                      u"Hit Front From Left Strong", u"Hit Front From Right Strong", u"Hit Back From Left Strong", u"Hit Back From Right Strong", u"Hit Front From Left Superstrong", u"Hit Front From Right Superstrong", u"Hit Back From Left Superstrong", u"Hit Back From Right Superstrong",
                                                      u"Hit Front From Left Boss1", u"Hit Front From Right Boss1", u"Hit Back From Left Boss1", u"Hit Back From Right Boss1", u"Hit Front From Left Boss2", u"Hit Front From Right Boss2", u"Hit Back From Left Boss2", u"Hit Back From Right Boss2",
                                                      u"BlockedFull", u"BlockedPartial", u"FinishedFront", u"FinishedBack", u"StandUpFront", u"StandUpBack", u"HitOnGroundFront", u"HitOnGroundBack", u"Custom", u"Death" };

        auto child_of(const char16_t* called) { return int32_t(std::find_if(std::begin(kBlows), std::end(kBlows), [&](const char16_t* one) { return std::u16string_view(one) == called; }) - std::begin(kBlows)); }

        struct Victim
        {
            Actor a;
            Branch hits;
            ScriptObject* state = nullptr;
        };

        auto victim(bool player = false, bool arms = false)
        {
            Victim v{ able(u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage", !arms, arms), {} };
            Person& p = *v.a.p;
            v.state = arms ? v.a.arms : v.a.body, v.hits = grow(p, arms ? *p.arms : *p.body, u"Damage", {});
            for (const char16_t* one : kBlows)
                v.hits.plays.push_back(&animation(p, 1)), below(*v.hits.node, *v.hits.plays.back(), one), real(*v.hits.plays.back(), u"AnimEndPct") = 1, more(*v.hits.node, u"SubTreeInfos");
            for (ScriptObject* one : { v.a.arms, v.a.body })
                named(*one, u"m_Name") = name(u"Damage"), count(*one, u"PrevLinkIndex") = count(*one, u"PrevSeqNodeIndex") = -1;
            named(*p.mesh, u"ActualWeaponName") = name(u"Axe"), yes(*p.mesh, u"bIsLooking") = true;
            if (!player)
                in(*p.person, u"Controller") = nullptr;
            return v;
        }

        auto blow(int32_t strength, const Vector& from, uint8_t type = 0) -> ScriptObject&
        {
            ScriptObject& action = make(u"SHGame.PawnActionDamage");
            const Members what = Inside(machine, action, u"m_PawnDamageInfo");
            what.Get<int32_t>(u"m_Reaction") = strength, what.Get<Vector>(u"m_Location") = from, what.Get<uint8_t>(u"m_AttackType") = type;
            return action;
        }

        auto about(ScriptObject& action) { return Inside(machine, action, u"m_PawnDamageInfo"); }

        auto tells(ScriptObject& plays_it, uint8_t info, float time = 0.5f)
        {
            const Members one = more(*in(plays_it, u"AnimSeq"), u"Notifies");
            byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.AnimNotifySHInfo")), u"Info") = info, one.Get<float>(u"Time") = time;
        }

        auto shows(Victim& v, const char16_t* what, float seconds = 0.1f) { return plays(*v.a.p->body, v.hits, child_of(what), seconds); }
        auto stops(Victim& v) -> bool& { return yes(*v.state, u"bDamageFinished"); }
        auto hit(Victim& v, ScriptObject& action) -> ScriptObject& { return ask(*v.a.p, action), action; }
        const Vector kHere{ 0, 0, 42.19f }, kAhead{ 50, 10, 42.19f }, kBehind{ -50, 10, 42.19f }, kRight{ 10, 50, 42.19f }, kLeft{ 10, -50, 42.19f };

        // Knocked down
        auto knocked(const Vector& from = Vector{ 50, 10, 42.19f })
        {
            Victim v = victim();
            for (const char16_t* one : { u"Hit Front From Left Superstrong", u"Hit Back From Left Superstrong" })
                tells(*v.hits.plays[size_t(child_of(one))], 8);
            hit(v, blow(3, from));
            return v;
        }

        void Blows()
        {
            {
                constexpr const char16_t* kStrengths[] = { u" Soft", u" Medium", u" Strong", u" Superstrong", u" Boss1", u" Boss2" };
                for (int32_t strength = -1; strength < 7; strength++)
                    for (const auto& [from, type, way] : { std::tuple{ kAhead, 0, u"Hit Front From Left" }, std::tuple{ kAhead, 3, u"Hit Front From Right" }, std::tuple{ kBehind, 2, u"Hit Back From Left" }, std::tuple{ kBehind, 3, u"Hit Back From Right" },
                                                           std::tuple{ kRight, 0, u"Hit Back From Right" }, std::tuple{ kRight, 3, u"Hit Front From Right" }, std::tuple{ kLeft, 4, u"Hit Front From Left" }, std::tuple{ kLeft, 3, u"Hit Back From Left" } })
                    {
                        Victim v = victim();
                        ScriptObject& action = hit(v, blow(strength, from, uint8_t(type)));
                        Expect(on_way(*v.a.p->body) == v.state && shows(v, (std::u16string(way) + kStrengths[std::clamp(strength, 0, 5)]).c_str()) && yes(action, u"bHasBeenHandled") && !stops(v), "a blow has its animation, by its strength and where it comes from");
                    }
                for (const auto& [reaction, expected] : { std::pair{ 1, u"Hit Front From Left Medium" }, std::pair{ -1, u"Hit Front From Left Strong" }, std::pair{ 0, u"Hit Front From Left Soft" } })
                {
                    Victim v = victim();
                    ScriptObject& action = blow(2, kAhead);
                    about(action).Get<ScriptObject*>(u"m_DamageType") = kind(u"SHGame.SHDamageType"), count(*machine.DefaultObject(kind(u"SHGame.SHDamageType")), u"HitReaction") = reaction;
                    hit(v, action);
                    if (reaction < 0) // that shows nothing if it is asked for; otherwise the blow decides
                    {
                        const bool nothing = !on_way(*v.a.p->body) && status(action) == ActionStatus::Done;
                        in(*v.a.p->body, u"m_ActiveAction") = &action, Persons::EnterDamage(machine, v.a.p->state, *v.state);
                        Expect(nothing, "a kind of damage may show nothing");
                    }
                    Expect(shows(v, expected), "what a kind of damage says about it goes first");
                }
                Victim turned = victim(), one = victim(), over = victim();
                yaw(*turned.a.p) = 16384, hit(turned, blow(0, kRight));
                hit(one, blow(0, kHere)), hit(over, blow(0, { 0.6f, 0.0f, 43.0f }));
                Expect(shows(turned, u"Hit Front From Left Soft") && shows(one, u"Hit Back From Left Soft") && shows(over, u"Hit Front From Left Soft"), "as they see it; nowhere counts as behind");
            }
            {
                Victim v = victim();
                Person& p = *v.a.p;
                for (const char16_t* flag : { u"bCollideWorld", u"bCollideActors", u"bBlockActors" })
                    yes(*p.person, flag) = false;
                for (const char16_t* flag : { u"bRotatePawn", u"bAfterHit", u"bInKnockdown", u"bPawnKilled" })
                    yes(*v.state, flag) = true;
                byte(*p.person, u"Physics") = 2, in(*v.state, u"Attacker") = p.info, byte(*p.mesh, u"RootMotionMode") = 0;
                ScriptObject& action = hit(v, blow(1, kAhead));
                Expect(byte(*p.person, u"Physics") == 1 && yes(*p.person, u"bCollideWorld") && yes(*p.person, u"bCollideActors") && yes(*p.person, u"bBlockActors") && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && !yes(*p.mesh, u"bIsLooking") &&
                           !in(*v.state, u"Attacker") && !yes(*v.state, u"bRotatePawn") && !yes(*v.state, u"bAfterHit") && !yes(*v.state, u"bInKnockdown") && !yes(*v.state, u"bPawnKilled") && !yes(*v.state, u"bKnockdownSequence") && in(*v.state, u"DamageTreeNode") == v.hits.node,
                       "they stand on the ground, are in the way, and go where the animation goes");
                Expect(AllForbid(machine, *p.mesh) == 513, "meanwhile they cannot do some things");
                const float rate = real(*v.hits.plays[4], u"Rate");
                StatesHearOfEnd(machine, p.state, *p.mesh, *p.arms, *v.hits.node, *v.hits.plays[4]);
                const bool elsewhere = stops(v);
                StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, *v.hits.plays[4]);
                const bool another = stops(v);
                ends(p, *p.body, v.hits, 5);
                const bool not_seen = stops(v);
                in(*v.state, u"Attacker") = p.info, put(*p.mesh, u"IgnoreBlockingActors", p.info), put(*p.mesh, u"IgnoreBlockingActors", p.person), put(*p.mesh, u"IgnoreBlockingActors", p.info);
                ends(p, *p.body, v.hits, 4);
                const bool done = stops(v) && Persons::DamageForbids(machine, *v.state) == 1;
                SetPawnState(machine, *p.person, 11, true, nullptr), tick(p);
                Expect(rate == 1 && !elsewhere && !another && !not_seen && done && now(p) == p.rest && status(action) == ActionStatus::Done && byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && !held(p, 11) &&
                           list(*p.mesh, u"IgnoreBlockingActors").count == 1,
                       "until the animation that shows is over");
            }

            // Blocked, with an animation of its own, or none
            {
                for (const auto& [reaction, expected] : { std::pair{ 0, u"BlockedFull" }, std::pair{ 2, u"BlockedPartial" } })
                {
                    Victim v = victim();
                    ScriptObject& action = blow(reaction, kBehind);
                    about(action).Get<bool>(u"m_Blocked") = true, hit(v, action);
                    Expect(shows(v, expected) && !yes(*v.state, u"bKnockdownSequence"), "a blow that is held off, or partly");
                }
                const auto own = [&](const char16_t* called, ScriptObject* set) {
                    Victim v = victim();
                    ScriptObject& action = blow(1, kAhead);
                    about(action).Get<ScriptName>(u"m_Animation") = name(called), about(action).Get<ScriptObject*>(u"m_AnimSet") = set;
                    hit(v, action);
                    return v;
                };
                Victim usual = own(u"other", nullptr), brought = own(u"plain", &plain_set), missing = own(u"plain", nullptr);
                const auto sequence = [&](Victim& v) { return in(*v.hits.plays[size_t(child_of(u"Custom"))], u"AnimSeq"); };
                Expect(shows(usual, u"Custom", 0.2f) && named(*sequence(usual), u"SequenceName") == name(u"other") && shows(brought, u"Custom", 0.2f) && named(*sequence(brought), u"SequenceName") == name(u"plain") && in(*sequence(brought), u"Outer") == &plain_set && shows(missing, u"Hit Front From Left Medium"),
                       "a blow can bring its own animation");
                Actor bare = able(u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage"), no_child = able(u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage");
                named(*bare.body, u"m_Name") = named(*no_child.body, u"m_Name") = name(u"Damage"), grow(*no_child.p, *no_child.p->body, u"Damage", { u"Soft" });
                bool all = true;
                for (Actor* one : { &bare, &no_child })
                {
                    ScriptObject& action = blow(1, kAhead);
                    ask(*one->p, action);
                    all = all && !yes(action, u"bHasBeenHandled") && yes(*one->body, u"bDamageFinished"), tick(*one->p), all = all && now(*one->p) == one->p->rest;
                }
                Victim dies = victim();
                ScriptObject& kills = blow(1, kAhead);
                yes(kills, u"bKill") = true, in(*dies.a.p->body, u"m_ActiveAction") = &kills, Persons::EnterDamage(machine, dies.a.p->state, *dies.state);
                Expect(all && stops(dies) && !in(*dies.state, u"DamageTreeNode"), "without one it is over at once");
            }

            // One of several animations, not the same twice
            {
                Victim v = victim();
                Person& p = *v.a.p;
                ScriptObject &any = node(p, u"Engine.AnimNodeBlendList"), &others = node(p, u"Engine.AnimNodeBlendList"), &empty = animation(p, 1);
                ScriptObject* some[3]{ &animation(p, 1), &animation(p, 1), &animation(p, 1) };
                in(empty, u"AnimSeq") = nullptr, below(any, empty), below(any, *some[0]), below(any, others), below(others, *some[1]), below(others, *some[2]);
                for (ScriptObject* one : { &any, &others })
                    for (int i = 0; i < list(*one, u"Children").count; i++)
                        InsertInArray(ElementOf(machine, *one, u"TargetWeight"), list(*one, u"TargetWeight"), i, 1);
                at(*v.hits.node, u"Children", 0).Get<ScriptObject*>(u"Anim") = &any, put(any, u"ParentNodes", v.hits.node);
                at(*v.hits.node, u"SubTreeInfos", 0).Get<float>(u"BlendTime") = 0.35f;
                std::set<int32_t> seen;
                bool differs = true, leads_there = true;
                for (int32_t i = 0, last = -1; i < 40; i++)
                {
                    hit(v, blow(0, kAhead));
                    const int32_t which = count(*v.state, u"PrevSeqNodeIndex");
                    differs = differs && which != last && count(*v.state, u"PrevLinkIndex") == 0, last = which, seen.insert(which);
                    const std::vector<ScriptObject*> nodes = Persons::SequencesBelow(machine, *v.hits.node, 0);
                    ScriptObject& one = *nodes.at(size_t(which));
                    const int32_t to = &one == some[0] ? 1 : 2;
                    leads_there = leads_there && &one != &empty && yes(one, u"bPlaying") && count(any, u"ActiveChildIndex") == to && (to == 1 || count(others, u"ActiveChildIndex") == (&one == some[2]));
                }
                Expect(differs && leads_there && seen.size() == 3, "one of several animations, never the same twice in a row");
                for (ScriptObject* one : { some[1], some[2] })
                    in(*one, u"AnimSeq") = nullptr;
                hit(v, blow(0, kAhead)), hit(v, blow(0, kAhead));
                const bool only = yes(*some[0], u"bPlaying") && !stops(v);
                in(*some[0], u"AnimSeq") = nullptr, hit(v, blow(0, kAhead));
                const bool none = stops(v);
                named(*some[0], u"AnimSeqName") = name(u"usual"), in(*p.body, u"m_ActiveAction") = &blow(0, kAhead), Persons::EnterDamage(machine, p.state, *v.state);
                Expect(only && none && in(*some[0], u"AnimSeq") && !stops(v), "unless there is no other; one that has only a name gets its animation");
            }

            // A blow slows them down for a moment, and they turn
            {
                for (const int way : { 14, 15, 0 })
                {
                    Victim v = victim();
                    Person& p = *v.a.p;
                    ScriptObject &other = make(u"SHGame.SHPlayerPawn"), &action = blow(0, kLeft);
                    vector(other, u"Location") = { 40, 30, 90 }, about(action).Get<ScriptObject*>(u"m_Instigator") = &other, yes(*p.person, u"bAfterHitInDamage") = way != 0;
                    real(other, u"AfterHitAnimRate") = 0.2f, real(other, u"AfterHitAnimRateHoldTime") = 0.15f, real(other, u"AfterHitAnimRateRecoveryTime") = 0.25f;
                    ScriptObject& shown_one = *v.hits.plays[0];
                    if (way)
                        tells(shown_one, uint8_t(way), way == 14 ? 0.0f : 0.5f);
                    hit(v, action);
                    const Vector to = vector(*v.state, u"RotateDirection");
                    Expect(shows(v, u"Hit Front From Left Soft") && real(shown_one, u"Rate") == (way ? 0.2f : 1.0f) && yes(*v.state, u"bRotatePawn") == (way != 0) && yes(*v.state, u"bAfterHit") == (way != 0) && Near(to, way == 14 ? Vector{ 0.8f, 0.6f, 0 } : way == 15 ? Vector{ -0.8f, -0.6f, 0 } : Vector{}),
                           "where the other one is decides, who also says how it slows them down");
                    if (!way)
                        continue;
                    const float angle = way == 14 ? std::atan2(0.6f, 0.8f) : std::atan2(-0.6f, -0.8f), units = 32768 / 3.14159265f;
                    tick(p, 0.05f);
                    const float all = std::fabs(angle) * 0.3f / 3.14159265f;
                    const bool first = std::fabs(float(int16_t(yaw(p))) - angle * 0.05f / all * units) < 3;
                    const float then = real(shown_one, u"Rate");
                    tick(p, 0.15f); // 0.05 of it after it has held on
                    const float third = real(shown_one, u"Rate");
                    const bool turned = !yes(*v.state, u"bRotatePawn") || way == 15;
                    tick(p, 0.1f);
                    const float fourth = real(shown_one, u"Rate");
                    tick(p, 0.15f);
                    Expect(first && turned && std::fabs(float(int16_t(yaw(p))) - angle * units) < 3 && !yes(*v.state, u"bRotatePawn"), "half a turn takes them 0.3 seconds");
                    Expect(then == 0.2f && Near(third, 0.2f + 0.8f * (0.15f / 0.2f)) && Near(fourth, 1.0f) && real(shown_one, u"Rate") == 1 && !yes(*v.state, u"bAfterHit") && real(*v.state, u"AfterHitAnimRateRecoveryTime") == 0, "the animation gets back to its speed little by little");
                }
            }
            for (const bool front : { true, false })
            {
                Victim v = knocked(front ? kAhead : kBehind);
                Person& p = *v.a.p;
                const int32_t child = child_of(front ? u"Hit Front From Left Superstrong" : u"Hit Back From Left Superstrong");
                Expect(plays(*p.body, v.hits, child, 0.1f) && yes(*v.state, u"bKnockdownSequence") && !yes(*v.state, u"bInKnockdown"), "a strong blow throws them down");
                ScriptObject &meanwhile = make(u"SHGame.PawnActionDamage"), &too_early = make(u"SHGame.PawnActionStandUp");
                const bool ignored = ask(p, meanwhile) == ActionStatus::Done && ask(p, too_early) == ActionStatus::Failed && plays(*p.body, v.hits, child, 0.1f);
                yes(*v.state, u"bPawnKilled") = true;
                const bool forbids = AllForbid(machine, *p.mesh) & 16;
                yes(*v.state, u"bPawnKilled") = false, ends(p, *p.body, v.hits, child);
                Expect(ignored && forbids && !(AllForbid(machine, *p.mesh) & 16) && shows(v, front ? u"FinishedFront" : u"FinishedBack", 0.3f) && !stops(v) && held(p, 11) && !yes(*p.person, u"bBlockActors") && yes(*v.state, u"bInKnockdown"), "they lie, and nobody stumbles over them");
                for (int again = 0; again < 2; again++)
                {
                    ScriptObject& next = blow(1, kAhead);
                    hit(v, next);
                    const bool shakes = shows(v, front ? u"HitOnGroundFront" : u"HitOnGroundBack") && yes(next, u"bHasBeenHandled") && in(*p.body, u"m_ActiveAction") == &next;
                    ends(p, *p.body, v.hits, child_of(front ? u"HitOnGroundFront" : u"HitOnGroundBack"));
                    Expect(shakes && shows(v, front ? u"FinishedFront" : u"FinishedBack", 0.5f) && status(next) == ActionStatus::Done && !stops(v), "who lies can be hit again");
                }
                ScriptObject& up = make(u"SHGame.PawnActionStandUp");
                ask(p, up);
                Expect(shows(v, front ? u"StandUpFront" : u"StandUpBack") && !held(p, 11) && yes(*p.person, u"bBlockActors") && !yes(*v.state, u"bInKnockdown") && status(up) == ActionStatus::Busy, "they stand up when they are told to");
                ends(p, *p.body, v.hits, child_of(front ? u"StandUpFront" : u"StandUpBack")), tick(p);
                Expect(now(p) == p.rest && status(up) == ActionStatus::Done, "and are themselves again");
            }
            {
                Victim player = victim(true), told = victim(), quiet = victim();
                hit(player, blow(3, kAhead));
                Expect(shows(player, u"Hit Front From Left Superstrong") && !yes(*player.state, u"bKnockdownSequence"), "the player is never knocked down");
                hit(quiet, blow(3, kAhead)), ends(*quiet.a.p, *quiet.a.p->body, quiet.hits, child_of(u"Hit Front From Left Superstrong"));
                Expect(stops(quiet) && !held(*quiet.a.p, 11), "an animation that does not say that they lie is only an animation");
                const auto count_them = [&](bool counts, int32_t how, bool by_player) {
                    Victim v = knocked();
                    ScriptObject &harm = blow(3, kAhead), &by = make(u"SHGame.SHPlayerPawn");
                    in(by, u"Controller") = &make(by_player ? u"SHGame.SHPlayerController" : u"Engine.PlayerController"), about(harm).Get<ScriptObject*>(u"m_Instigator") = &by, count(harm, u"m_Status") = how;
                    put(*v.a.p->person, u"m_ActiveActions", &make(u"SHGame.PawnActionStand")), put(*v.a.p->person, u"m_ActiveActions", &harm), yes(*v.a.p->person, u"m_CountIntoStatistics") = counts;
                    ScriptObject &game = *(in(*v.a.p->info, u"Game") = &make(u"SHGame.SHGameInfo")), &stats = *(in(game, u"GameStats") = &make(u"SHGame.GameStats"));
                    ends(*v.a.p, *v.a.p->body, v.hits, child_of(u"Hit Front From Left Superstrong"));
                    return NumberOf(machine, stats, name(u"enemy.incapacitatednotkilled.SHPlayerPawn")) == 1;
                };
                Expect(count_them(true, 2, true) && !count_them(false, 2, true) && !count_them(true, 1, true) && !count_them(true, 2, false), "the game counts them");
            }

            // Where there is no room to lie
            {
                const auto beside = [&](const Vector& where, bool permanent, bool unchecked = false, bool ghost = false) {
                    Victim v = victim();
                    ScriptObject& block = thing(*v.a.p, u"Engine.Actor", where, 8, 10);
                    if (ghost)
                        yes(block, u"bBlockActors") = false;
                    yes(*v.state, u"bDoNotCheckKnockdown") = unchecked;
                    ScriptObject& action = blow(3, kAhead);
                    yes(action, u"bPermanentKnockDown") = permanent, hit(v, action);
                    return v;
                };
                for (const Vector& where : { Vector{ 25, 0, 10 }, Vector{ -25, 0, 10 }, Vector{ 0, 25, 10 }, Vector{ 0, -25, 10 } })
                {
                    Victim v = beside(where, false);
                    Expect(shows(v, u"Hit Front From Left Strong") && !yes(*v.state, u"bKnockdownSequence"), "on uneven ground they stay on their feet");
                }
                Victim unchecked = beside({ 25, 0, 10 }, false, true), away = beside({ 40, 0, 10 }, false);
                Expect(yes(*unchecked.state, u"bKnockdownSequence") && yes(*away.state, u"bKnockdownSequence") && !yes(*away.state, u"bPawnKilled"), "unless nobody looks, or it is further away");
                Victim last = beside({ 25, 0, 10 }, true);
                const ScriptArray& asked = list(*last.a.p->person, u"m_NewActions");
                Expect(yes(*last.state, u"bPawnKilled") && asked.count == 1 && yes(*first_of(asked), u"bKill"), "a last blow kills them where they would have to lie");
            }

            // What else is asked of them
            {
                const auto meanwhile = [&](const char16_t* cls, const std::function<void(ScriptObject&)>& with = {}) {
                    Victim v = victim();
                    hit(v, blow(0, kAhead));
                    ScriptObject& action = make(cls);
                    if (with)
                        with(action);
                    const bool takes = Persons::DamageTakes(machine, v.a.p->state, *v.state, &action);
                    return std::tuple{ takes, status(action), stops(v), in(*v.a.p->mesh, u"LocomotionStyle") };
                };
                const auto breakable = [&](ScriptObject& o) { yes(o, u"m_BreakableByDamage") = true; };
                const auto is = [&](const auto& got, bool takes, ActionStatus how, bool over) { return std::get<0>(got) == takes && std::get<1>(got) == how && std::get<2>(got) == over; };
                const auto style = meanwhile(u"SHGame.PawnActionSetLocomotionStyle", [&](ScriptObject& o) { in(o, u"Style") = kind(u"SHGame.LocomotionStyleStrafe"); });
                Expect(is(meanwhile(u"SHGame.PawnActionStartCloseCombat"), false, ActionStatus::New, true) && is(meanwhile(u"SHGame.PawnActionActionPointUse"), false, ActionStatus::New, true) && is(style, true, ActionStatus::Done, false) && std::get<3>(style) == kind(u"SHGame.LocomotionStyleStrafe") &&
                           is(meanwhile(u"SHGame.PawnActionPushStart"), true, ActionStatus::Failed, false) && is(meanwhile(u"SHGame.PawnActionAttackStandard"), true, ActionStatus::Failed, false) && is(meanwhile(u"SHGame.PawnActionAttackName", breakable), true, ActionStatus::Failed, false) &&
                           is(meanwhile(u"SHGame.PawnActionAttackName"), false, ActionStatus::New, false) && is(meanwhile(u"SHGame.PawnActionStand"), false, ActionStatus::New, false),
                       "a fight ends it, another way of walking is taken over, and nobody strikes meanwhile");
                Victim v = victim();
                ScriptObject &first = hit(v, blow(0, kAhead)), &attack = make(u"SHGame.PawnActionAttackName"), &next = blow(1, kAhead);
                put(*v.a.p->body, u"m_ActionQueue", &make(u"SHGame.PawnActionStand")), put(*v.a.p->body, u"m_ActionQueue", &attack);
                const bool waits = !Persons::DamageTakes(machine, v.a.p->state, *v.state, &next) && in(*v.a.p->body, u"m_ActiveAction") == &first && shows(v, u"Hit Front From Left Soft");
                yes(attack, u"m_BreakableByDamage") = true;
                const bool goes_on = Persons::DamageTakes(machine, v.a.p->state, *v.state, &next) && in(*v.a.p->body, u"m_ActiveAction") == &next && status(first) == ActionStatus::Done && status(next) == ActionStatus::Busy && shows(v, u"Hit Front From Left Medium");
                Expect(waits && goes_on, "the next blow counts at once, unless an attack comes that nothing stops");
            }

            // The arms alone, while the body attacks
            {
                Victim v = victim(false, true);
                Person& p = *v.a.p;
                ScriptObject& action = blow(1, kBehind);
                ScriptObject *const stood = now(p), &attack = make(u"SHGame.AnimStateAttack"), &other = make(u"SHGame.AnimStateDrop");
                const auto tries = [&](ScriptObject* on_the_body) {
                    in(*p.body, u"m_ActiveState") = on_the_body ? nullptr : stood, in(*p.body, u"m_TransitionState") = on_the_body;
                    return Persons::DamageMayBegin(machine, *v.a.arms);
                };
                const bool idle = tries(nullptr), drops = tries(&other), strikes = tries(&attack);
                yes(attack, u"bAttackFinished") = true;
                Expect(!idle && !drops && strikes && !tries(&attack) && Persons::DamageMayBegin(machine, *v.a.body), "a part of the body shows a blow only in the middle of an attack");
                in(*p.arms, u"m_TransitionState") = v.a.arms, in(*p.arms, u"m_ActiveAction") = &action, byte(*p.mesh, u"RootMotionMode") = 9;
                Persons::EnterDamage(machine, p.state, *v.a.arms);
                Expect(plays(*p.arms, v.hits, child_of(u"Hit Back From Left Medium"), 0.2f) && yes(action, u"bHasBeenHandled") && !stops(v) && byte(*p.mesh, u"RootMotionMode") == 9 && yes(*p.mesh, u"bIsLooking"), "that moves nobody");
                Persons::LeaveDamage(machine, p.state, *v.a.arms);
                Expect(status(action) == ActionStatus::Done && !in(*p.arms, u"m_ActiveAction") && byte(*p.mesh, u"RootMotionMode") == 9 && top(*p.arms).Get<float>(u"TargetWeight") == 0 && Near(top(*p.arms).Get<float>(u"BlendTime"), 0.1f), "and the arms are free afterwards");
            }
            {
                Victim v = victim();
                Person& p = *v.a.p;
                hit(v, blow(0, kAhead));
                ends(p, *p.body, v.hits, child_of(u"Death"));
                Expect(!stops(v) && fails([&] { Persons::DamageTakes(machine, p.state, *v.state, nullptr); }, "is asked to do nothing"), "the end of a death is not the end of a blow");
            }
        }

        static constexpr const char16_t* kStrikes[] = { u"AttackForwardLeftToLeft", u"AttackForwardLeftToRight", u"AttackForwardRightToLeft", u"AttackForwardRightToRight", u"AttackPlus90LeftToLeft", u"AttackPlus90LeftToRight", u"AttackPlus90RightToLeft", u"AttackPlus90RightToRight",
                                                        u"AttackMinus90LeftToLeft", u"AttackMinus90LeftToRight", u"AttackMinus90RightToLeft", u"AttackMinus90RightToRight", u"AttackPlus180LeftToLeft", u"AttackPlus180LeftToRight", u"AttackPlus180RightToLeft", u"AttackPlus180RightToRight",
                                                        u"AttackMinus180LeftToLeft", u"AttackMinus180LeftToRight", u"AttackMinus180RightToLeft", u"AttackMinus180RightToRight", u"AttackFinish", u"AttackThrow", u"AttackSmash" };

        static constexpr int32_t kFinish = 20, kThrow = 21, kSmash = 22;

        struct Fighter
        {
            Actor a;
            Branch blows;
            ScriptObject *state = nullptr, *game = nullptr;
        };

        // Their animations last a second, in which the first bone goes 40 ahead, 8 aside and 2 up, and turns by a quarter
        auto fighter(bool goes = true)
        {
            Fighter f{ able(u"SHGame.AnimStateAttack", u"SHGame.PawnActionAttackStandard"), {} };
            Person& p = *f.a.p;
            f.state = f.a.body, f.blows = grow(p, *p.body, u"Combat", {});
            std::vector<uint8_t> keys;
            for (const float v : { 0.0f, 0.0f, 0.0f, 40.0f, 8.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, std::sqrt(0.5f) }) // after six numbers that nobody needs, the turns
                for (int shift = 24; shift >= 0; shift -= 8)
                    keys.push_back(uint8_t(std::bit_cast<uint32_t>(v) >> shift));
            for (const char16_t* one : kStrikes)
            {
                ScriptObject &plays_it = animation(p, 1), &sequence = *in(plays_it, u"AnimSeq");
                f.blows.plays.push_back(&plays_it), below(*f.blows.node, plays_it, one), real(plays_it, u"AnimEndPct") = 1, more(*f.blows.node, u"SubTreeInfos");
                count(sequence, u"NumFrames") = 2, byte(sequence, u"RotationCompressionFormat") = 1;
                ResizeArray(ElementOf(machine, sequence, u"CompressedTrackOffsets"), list(sequence, u"CompressedTrackOffsets"), 4), ResizeArray(ElementOf(machine, sequence, u"CompressedByteStream"), list(sequence, u"CompressedByteStream"), int32_t(keys.size()));
                const int32_t tracks[]{ 0, 2, 24, 2 };
                std::copy(tracks, tracks + 4, reinterpret_cast<int32_t*>(list(sequence, u"CompressedTrackOffsets").data)), std::copy(keys.begin(), keys.end(), reinterpret_cast<uint8_t*>(list(sequence, u"CompressedByteStream").data));
            }
            named(*f.state, u"m_Name") = name(u"Attack"), count(*f.state, u"PrevAttackLinkIndex") = count(*f.state, u"PrevSeqNodeIndex") = -1, real(*f.state, u"BlendTime") = 0.15f;
            f.game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"), byte(*f.game, u"SHGameDifficulty") = 1;
            for (const auto& [what, value] : { std::pair{ u"MaxAllowedAttackShift", 20.0f }, std::pair{ u"MaxAllowedFinishingAttackShift", 60.0f }, std::pair{ u"AttackAnimRate", 0.8f } })
            {
                ScriptArray& all = list(*p.person, what);
                ResizeArray(ElementOf(machine, *p.person, what), all, 2);
                reinterpret_cast<float*>(all.data)[0] = 1000, reinterpret_cast<float*>(all.data)[1] = value;
            }
            real(*p.person, u"MaxCombatStaminaAnimRate") = 1, real(*p.person, u"MinCombatStaminaAnimRate") = 0.5f, real(*p.person, u"m_CombatStamina") = real(*p.person, u"m_MaximalCombatStamina") = 100, real(*p.person, u"AcceptAttackTimeShift") = 0.1f;
            p.state.strikes.order = { 0, 1, 2 }, yes(*p.mesh, u"bIsLooking") = goes;
            return f;
        }

        auto strike(const Vector& to, uint8_t type = 1, ScriptObject* target = nullptr) -> ScriptObject&
        {
            ScriptObject& action = make(u"SHGame.PawnActionAttackStandard");
            byte(action, u"m_Type") = type, vector(action, u"m_TargetPosition") = to, vector(action, u"m_Direction") = to, in(action, u"m_Target") = target, real(action, u"m_AnimSpeedCoef") = real(action, u"m_AnimShiftCoef") = 1;
            return action;
        }

        auto towards(float degrees, float far_away = 100) { return Vector{ far_away * std::cos(degrees * 3.14159265f / 180), far_away * std::sin(degrees * 3.14159265f / 180), 42.19f }; }
        auto units(float degrees) { return degrees * 65536 / 360; }
        auto turn_of(ScriptObject& o, const char16_t* n) { return float(int16_t(Field<Rotator>(machine, o, n).yaw)); }
        auto active(Fighter& f) -> ScriptObject*& { return in(*f.a.p->body, u"m_ActiveAction"); }
        auto child_now(Fighter& f) { return count(*f.blows.node, u"ActiveChildIndex"); }
        auto node_now(Fighter& f) -> ScriptObject& { return *in(*f.state, u"ActiveSequenceNode"); }
        auto over(Fighter& f) -> bool& { return yes(*f.state, u"bAttackFinished"); }

        auto tell_all(Fighter& f, uint8_t info, float time)
        {
            for (ScriptObject* one : f.blows.plays)
                tells(*one, info, time);
        }

        auto inform(Fighter& f, bool rate = false) // what all animations say about their blow
        {
            ScriptObject& info = make(u"SHGame.AnimNotifyAttackInfo");
            vector(info, u"RelativeAttackTargetLocation") = { 30, 0, 0 }, real(info, u"MaximumChargeSpeedRate") = 0.4f, real(info, u"MaximumAfterChargeSpeedRate") = 0.6f, real(info, u"MinAllowedThrowDistance") = 100, yes(info, u"bAllowAttackAnimRateChange") = rate;
            for (ScriptObject* one : f.blows.plays)
                more(*in(*one, u"AnimSeq"), u"Notifies").Get<ScriptObject*>(u"Notify") = &info;
            return &info;
        }

        auto takes(Fighter& f, ScriptObject& action) { return Persons::AttackTakes(machine, f.a.p->state, *f.state, &action); }
        auto passes(Fighter& f, float seconds) { Persons::TickAttack(machine, f.a.p->state, *f.state, seconds); }
        auto leads_on(Fighter& f, float seconds) { Persons::MoveByAttack(machine, f.a.p->state, *f.state, seconds); }
        auto goes_by(Fighter& f) { return Inside(machine, *f.a.p->mesh, u"RootMotionDelta").Get<Vector>(u"Translation"); }
        auto comes_to(Fighter& f, float now_at, float before) { real(node_now(f), u"CurrentTime") = now_at, real(node_now(f), u"PreviousTime") = before; }

        void Attacks()
        {
            // Where the blow goes to decides, and which leg they stand on
            for (const auto& [degrees, first, side, way] : { std::tuple{ 10.0f, 0, 1, Vector{ 1, 0, 0 } }, std::tuple{ -10.0f, 0, 2, Vector{ 1, 0, 0 } }, std::tuple{ 0.0f, 0, 2, Vector{ 1, 0, 0 } }, std::tuple{ 60.0f, 4, 3, Vector{ 0, 1, 0 } }, std::tuple{ -60.0f, 8, 4, Vector{ 0, -1, 0 } }, std::tuple{ 115.0f, 4, 3, Vector{ 0, 1, 0 } },
                                                             std::tuple{ -115.0f, 8, 4, Vector{ 0, -1, 0 } }, std::tuple{ 130.0f, 12, 5, Vector{ -1, 0, 0 } }, std::tuple{ -130.0f, 16, 6, Vector{ -1, 0, 0 } }, std::tuple{ 179.0f, 12, 5, Vector{ -1, 0, 0 } }, std::tuple{ -179.0f, 16, 6, Vector{ -1, 0, 0 } } })
            {
                std::set<int32_t> seen;
                bool right = true;
                for (int again = 0; again < 12; again++)
                {
                    Fighter f = fighter();
                    Person& p = *f.a.p;
                    ScriptObject& action = strike(towards(degrees));
                    byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"RootMotionRotationMode") = 9;
                    ask(p, action);
                    const int32_t child = child_now(f);
                    const float expected = units(degrees > 178 ? 178.0f : degrees < -178 ? -178.0f : degrees);
                    right = right && on_way(*p.body) == f.state && !over(f) && plays(*p.body, f.blows, child, 0.15f) && &node_now(f) == f.blows.plays[size_t(child)] && yes(*f.state, u"bToLeftLeg") == !(child & 1) && yes(*f.state, u"bFromLeftLeg") &&
                            byte(*f.state, u"AttackAnimDirection") == side && Near(vector(*f.state, u"AttackLocalDirection"), way) && std::fabs(turn_of(*f.state, u"AttackRotation") - expected) < 3 && std::fabs(turn_of(*f.state, u"TargetAttackRotation") - expected) < 3 && turn_of(*f.state, u"PawnStartRotation") == 0 &&
                            status(action) == ActionStatus::Busy && yes(action, u"m_IsBeingProcessed") && count(action, u"m_ChainCounter") == 0 && count(*f.state, u"AttackActionCounter") == 1 && real(node_now(f), u"Rate") == 1 && byte(*p.mesh, u"RootMotionMode") == 2 &&
                            byte(*p.mesh, u"RootMotionRotationMode") == 0 && !yes(*p.mesh, u"bIsLooking") && AllForbid(machine, *p.mesh) == 9 && yaw(p) == 0;
                    seen.insert(child);
                }
                Expect(right && seen == std::set<int32_t>{ first, first + 1 }, "a blow has its animation by where it goes to, onto either leg");
            }
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                for (const char16_t* flag : { u"bNextAttackActionRefused", u"bWeaponLost", u"bAttackReleased", u"bAttackAnimFinished", u"bIsFinishingAttack", u"bIsSmashAttack", u"bAfterHit", u"bAttackUpdatePerformed", u"bAttackBlocked" })
                    yes(*f.state, flag) = true;
                in(*f.state, u"NextAttackAction") = &strike({}), count(*f.state, u"AttackActionCounter") = 7, real(*f.state, u"AfterHitAnimRate") = 0.1f, real(*f.state, u"AfterThrowWaitTime") = 3, real(*f.state, u"AccumulatedAttackShift") = 5;
                ask(p, strike(towards(0)));
                bool none = !over(f) && !in(*f.state, u"NextAttackAction") && count(*f.state, u"AttackActionCounter") == 1 && real(*f.state, u"AfterHitAnimRate") == 1 && real(*f.state, u"AfterThrowWaitTime") == 0 && real(*f.state, u"AccumulatedAttackShift") == 0;
                for (const char16_t* flag : { u"bNextAttackActionRefused", u"bWeaponLost", u"bAttackReleased", u"bAttackAnimFinished", u"bIsFinishingAttack", u"bIsSmashAttack", u"bAfterHit", u"bAttackUpdatePerformed", u"bAttackBlocked" })
                    none = none && !yes(*f.state, flag);
                Expect(none, "nothing is left of the last attack");
                Fighter shot = fighter(), without = fighter(), failed = fighter(), no_branch = fighter();
                const bool refused = !Persons::AttackMayBegin(machine, strike(towards(0), 0)) && Persons::AttackMayBegin(machine, strike(towards(0), 1)) && Persons::AttackMayBegin(machine, strike(towards(0), 2)) && Persons::AttackMayBegin(machine, make(u"SHGame.PawnActionStand"));
                const auto enters = [&](Fighter& one, ScriptObject* action) { active(one) = action, Persons::EnterAttack(machine, one.a.p->state, *one.state); return over(one) && !in(*one.state, u"ActiveSequenceNode"); };
                ScriptObject &gone = strike(towards(0)), &other = make(u"SHGame.PawnActionStand");
                count(gone, u"m_Status") = 3, named(*no_branch.blows.node, u"NodeName") = name(u"else");
                Expect(refused && enters(shot, &strike(towards(0), 0)) && enters(without, nullptr) && enters(without, &other) && enters(failed, &gone) && enters(no_branch, &strike(towards(0))) && enters(no_branch, &strike(towards(0), 2)), "a shot is no such attack, and without an animation it is over at once");
            }

            // One blow after another
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                tell_all(f, 4, 0.5f), tell_all(f, 5, 0.7f), tell_all(f, 3, 0.9f);
                ScriptObject &first = strike(towards(0)), &early = strike(towards(0)), &next = strike(towards(0)), &better = strike(towards(60)), &late = strike(towards(0)), &meanwhile = strike(towards(-60));
                ask(p, first);
                real(node_now(f), u"CurrentTime") = 0.45f;
                ScriptObject* const node_before = &node_now(f);
                const bool kept = takes(f, next) && in(*f.state, u"NextAttackAction") == &next && status(next) == ActionStatus::New && takes(f, better) && in(*f.state, u"NextAttackAction") == &better && status(next) == ActionStatus::Failed && &node_now(f) == node_before;
                const bool to_left = yes(*f.state, u"bToLeftLeg");
                yes(*f.state, u"bAttackReleased") = true;
                passes(f, 0.01f);
                const bool waits = active(f) == &first;
                real(node_now(f), u"CurrentTime") = 0.5f, passes(f, 0.01f);
                const bool goes_on = waits && active(f) == &better && status(first) == ActionStatus::Done && status(better) == ActionStatus::Busy && !in(*f.state, u"NextAttackAction") && child_now(f) / 2 == (to_left ? 2 : 3) && count(better, u"m_ChainCounter") == 1 && yes(*f.state, u"bFromLeftLeg") == to_left;
                Expect(kept && goes_on, "the next blow of a chain waits for its moment and begins on the leg where the last one ended");
                real(node_now(f), u"CurrentTime") = 0.6f, count(next, u"m_Status") = 0, in(*f.state, u"NextAttackAction") = &next;
                const bool at_once = takes(f, meanwhile) && active(f) == &meanwhile && status(better) == ActionStatus::Done && child_now(f) / 4 == 2 && !in(*f.state, u"NextAttackAction") && !yes(*f.state, u"bAttackReleased") && count(meanwhile, u"m_ChainCounter") == 2 && status(next) == ActionStatus::Failed;
                real(node_now(f), u"CurrentTime") = 0.7f;
                const bool too_late = takes(f, late) && status(late) == ActionStatus::Failed && active(f) == &meanwhile;
                real(node_now(f), u"CurrentTime") = 0.9f, count(late, u"m_Status") = 0, in(*f.state, u"NextAttackAction") = &next;
                const bool anew = takes(f, late) && active(f) == &late && count(late, u"m_ChainCounter") == 0 && child_now(f) / 2 == 0 && status(next) == ActionStatus::Failed;
                Expect(at_once && too_late && anew, "in that time it begins at once, a little later not at all, and after the end as if nothing had been");
                real(node_now(f), u"CurrentTime") = 0.39f;
                const bool too_early = takes(f, early) && status(early) == ActionStatus::Failed && yes(*f.state, u"bNextAttackActionRefused");
                real(node_now(f), u"CurrentTime") = 0.45f, count(early, u"m_Status") = 0;
                Expect(too_early && takes(f, early) && status(early) == ActionStatus::Failed && !in(*f.state, u"NextAttackAction"), "who asks too early has to wait for the end");
            }
            {
                Fighter f = fighter();
                ask(*f.a.p, strike(towards(0)));
                const auto fails_now = [&](ScriptObject& action) { return takes(f, action) && status(action) == ActionStatus::Failed && !in(*f.state, u"NextAttackAction"); };
                tell_all(f, 4, 0.05f), tell_all(f, 5, 0.7f);
                const bool shot = fails_now(strike(towards(0), 0)), thrown = fails_now(strike(towards(0), 2)), odd = fails_now(make(u"SHGame.PawnActionAttack"));
                yes(*f.state, u"bWeaponLost") = true;
                const bool lost = fails_now(strike(towards(0)));
                yes(*f.state, u"bWeaponLost") = false, yes(*f.state, u"bAttackBlocked") = true;
                const bool blocked = fails_now(strike(towards(0)));
                yes(*f.state, u"bAttackBlocked") = false;
                ScriptObject& fine = strike(towards(0)); // earlier than 0 is 0
                Expect(shot && thrown && odd && lost && blocked && takes(f, fine) && in(*f.state, u"NextAttackAction") == &fine && status(fine) == ActionStatus::New, "a chain is made of blows");
            }

            // How fast
            {
                const auto rate = [&](float stamina, bool allowed, float now_at, float other = 1, int difficulty = 1) {
                    Fighter f = fighter();
                    inform(f, allowed), tell_all(f, 7, 0.3f), tell_all(f, 4, 0.6f), byte(*f.game, u"SHGameDifficulty") = uint8_t(difficulty), real(*f.a.p->person, u"m_CombatStamina") = stamina;
                    ScriptObject& action = strike(towards(0));
                    real(action, u"m_AnimSpeedCoef") = other, ask(*f.a.p, action), yes(*f.state, u"bAttackReleased") = true, real(node_now(f), u"CurrentTime") = now_at, passes(f, 0.01f);
                    return real(node_now(f), u"Rate");
                };
                Expect(Near(rate(100, false, 0.1f), 1) && Near(rate(50, false, 0.1f), 0.75f) && Near(rate(50, true, 0.1f), 0.6f) && Near(rate(0, false, 0.1f, 2), 1) && Near(rate(50, true, 0.4f), 1) && Near(rate(50, true, 0.4f, 0.5f), 0.5f) && Near(rate(50, true, 0.7f), 0.6f) && Near(rate(50, true, 0.1f, 1, 2), 0.75f),
                       "who is tired is slower, and an easier game has its say, but not while the blow falls");
                Fighter f = fighter();
                real(*f.a.p->person, u"m_MaximalCombatStamina") = 0, ask(*f.a.p, strike(towards(0)));
                const bool never_tired = Near(real(node_now(f), u"Rate"), 1);
                const auto charged = [&](bool informed, float now_at, float after = 0.6f, float most = 0.4f) {
                    Fighter one = fighter();
                    if (informed)
                        if (ScriptObject* info = inform(one))
                            real(*info, u"MaximumAfterChargeSpeedRate") = after, real(*info, u"MaximumChargeSpeedRate") = most;
                    tell_all(one, 6, 0.1f), tell_all(one, 7, 0.4f);
                    ScriptObject& action = strike(towards(0));
                    ask(*one.a.p, action), real(node_now(one), u"CurrentTime") = now_at, real(action, u"m_PowerAttackCharge") = 9, passes(one, 0.01f);
                    return std::pair{ real(action, u"m_PowerAttackCharge"), real(node_now(one), u"Rate") };
                };
                const auto is = [](const std::pair<float, float>& got, float charge, float speed) { return Near(got.first, charge) && Near(got.second, speed); };
                Expect(never_tired && is(charged(true, 0.05f), 0, 1) && is(charged(true, 0.2f), 0.5f, 0.7f) && is(charged(false, 0.2f), 0.5f, 0.55f) && is(charged(true, 0.2f, 1, 3), 0.5f, 1) && is(charged(true, 0.5f, 3), 1, 3) && is(charged(true, 0.5f), 1, 1) && is(charged(false, 0.5f), 1, 1.1f),
                       "while the button is held the blow gathers strength");
                const auto released = [&](bool informed, float now_at, float after) {
                    Fighter one = fighter();
                    if (informed)
                        real(*inform(one), u"MaximumAfterChargeSpeedRate") = after;
                    tell_all(one, 7, 0.4f);
                    ScriptObject& let_go = make(u"SHGame.PawnActionAttackReleased");
                    ask(*one.a.p, strike(towards(0))), real(node_now(one), u"CurrentTime") = now_at, real(*one.state, u"AfterHitAnimRate") = 0.5f;
                    const bool done = takes(one, let_go) && status(let_go) == ActionStatus::Done && yes(*one.state, u"bAttackReleased");
                    return done ? real(node_now(one), u"Rate") : -1;
                };
                Expect(Near(released(true, 0.2f, 3), 1) && Near(released(true, 0.2f, 0.5f), 0.5f) && Near(released(true, 0.8f, 3), 1.5f) && Near(released(false, 0.2f, 0), 0.525f), "let go, it falls the faster");
            }

            // Another direction, as long as it has only begun
            {
                const auto changes = [&](float from, float to, const std::function<void(Fighter&)>& with = {}) {
                    Fighter f = fighter();
                    ScriptObject& action = strike(towards(from));
                    ask(*f.a.p, action);
                    const int32_t child = child_now(f);
                    real(*f.a.p->person, u"MaxTimeToChangeAttack") = 0.2f, real(node_now(f), u"CurrentTime") = 0.1f, yes(*f.state, u"bAttackReleased") = yes(*f.state, u"bAttackAnimFinished") = true, vector(action, u"m_TargetPosition") = towards(to);
                    if (with)
                        with(f);
                    passes(f, 0.01f);
                    const bool changed = child_now(f) != child;
                    Expect(!changed || (yes(*f.state, u"bAttackUpdatePerformed") && !yes(*f.state, u"bAttackAnimFinished") && yes(*f.state, u"bToLeftLeg") == !(child_now(f) & 1) && ((child ^ child_now(f)) & 2) == 0 && &node_now(f) == f.blows.plays[size_t(child_now(f))] && std::fabs(turn_of(*f.state, u"AttackRotation") - units(to)) < 3 &&
                                        std::fabs(turn_of(*f.state, u"TargetAttackRotation") - units(to)) < 3 && plays(*f.a.p->body, f.blows, child_now(f), 0.15f)),
                           "the other animation goes on from the same leg");
                    return changed ? child_now(f) / 4 : -1;
                };
                Expect(changes(0, 60) == 1 && changes(0, -60) == 2 && changes(0, 130) == 3 && changes(60, -130) == 4 && changes(60, 0) == 0 && changes(10, -10) == -1 && changes(0, 0) == -1 && changes(60, 70) == -1, "whoever they strike at has moved on");
                Expect(changes(0, 60, [&](Fighter& f) { real(node_now(f), u"CurrentTime") = 0.2f; }) == -1 && changes(0, 60, [&](Fighter& f) { yes(*f.state, u"bAttackUpdatePerformed") = true; }) == -1 && changes(0, 60, [&](Fighter& f) { yes(*f.state, u"bIsFinishingAttack") = true; }) == -1 &&
                           changes(0, 60, [&](Fighter& f) { yes(*f.state, u"bIsSmashAttack") = true; }) == -1 && changes(0, 60, [&](Fighter& f) { yaw(*f.a.p) = 60 * 65536 / 360; }) == -1 && changes(0, 60, [&](Fighter& f) { Field<Rotator>(machine, *f.state, u"PawnStartRotation").yaw = 60 * 65536 / 360; }) == -1,
                       "but not later, not twice, and not for every kind");
            }

            // The last blow, and things that break
            {
                const auto last = [&](float far_away, bool wanted, bool lies, const std::function<void(Fighter&, ScriptObject& mode, ScriptObject& action)>& with = {}) {
                    Fighter f = fighter();
                    Person& p = *f.a.p;
                    ScriptObject &enemy = thing(p, u"SHGame.SHPawn", towards(0, far_away), 10, 30), &camera = in(*p.mind, u"PlayerCamera") ? *in(*p.mind, u"PlayerCamera") : *(in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera")), &mode = *(in(camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeCombat"));
                    ScriptObject &usual = *machine.DefaultObject(kind(u"SHGame.CameraModeCombat")), &action = strike({}, 1, &enemy);
                    yes(usual, u"bEnableFinishAttackFOV") = true, real(usual, u"FinishAttackFOVTimeIn") = 2, real(usual, u"FinishAttackFOVTimeOut") = 4;
                    yes(mode, u"bEnableFinishAttackFOV") = false, real(mode, u"FinishAttackFOVTimeIn") = 0.5f, real(mode, u"FinishAttackFOVTimeOut") = 1, real(mode, u"bFinishAttackOn") = 0, vector(mode, u"FinishAttackLocation") = {};
                    inform(f), yes(action, u"m_Finishing") = wanted, SetPawnState(machine, enemy, 11, lies, nullptr);
                    if (with)
                        with(f, mode, action);
                    ask(p, action);
                    return std::tuple{ std::move(f), &mode, &action, &enemy };
                };
                const auto finishes = [&](const auto& got) {
                    Fighter& f = const_cast<Fighter&>(std::get<0>(got));
                    return child_now(f) == kFinish && yes(*f.state, u"bIsFinishingAttack") && yes(*std::get<2>(got), u"m_Finishing") && Near(vector(*f.state, u"AttackLocalDirection"), { 1, 0, 0 }) && !yes(*f.state, u"bToLeftLeg");
                };
                const auto plain = [&](const auto& got) {
                    Fighter& f = const_cast<Fighter&>(std::get<0>(got));
                    return child_now(f) < 2 && !yes(*f.state, u"bIsFinishingAttack") && !yes(*std::get<2>(got), u"m_Finishing");
                };
                const auto coef = [&](float by) { return [&, by](Fighter&, ScriptObject&, ScriptObject& action) { real(action, u"m_AnimShiftCoef") = by; }; };
                Expect(finishes(last(85, true, false)) && finishes(last(85, false, true)) && plain(last(85, false, false)) && plain(last(95, true, false)) && finishes(last(20, true, false)) && plain(last(65, true, false, coef(0.5f))) && finishes(last(140, true, false, coef(2))) && finishes(last(85, true, false, coef(0))),
                       "somebody who lies, or is to be finished, gets another blow, if they are near enough");
                const auto aside = [&](float far_away) { return last(85, true, false, [&, far_away](Fighter&, ScriptObject&, ScriptObject& action) { vector(*in(action, u"m_Target"), u"Location") = towards(60, far_away); }); };
                auto too_far = aside(95);
                Expect(finishes(aside(85)) && child_now(std::get<0>(too_far)) / 4 == 1, "wherever they lie");
                const auto shown_first = last(85, true, false);
                ScriptObject& mode = *std::get<1>(shown_first);
                const Vector where = vector(*std::get<3>(shown_first), u"Location");
                const bool shows_it = real(mode, u"bFinishAttackOn") == 1 && yes(mode, u"bEnableFinishAttackFOV") && real(mode, u"FinishAttackFOVTimeIn") == 2 && real(mode, u"FinishAttackFOVTimeOut") == 4 && Near(vector(mode, u"FinishAttackLocation"), { where.x, where.y, where.z - 30 });
                Fighter& shows_f = const_cast<Fighter&>(std::get<0>(shown_first));
                real(mode, u"FinishAttackFOVTimeIn") = 0.5f, ends(*shows_f.a.p, *shows_f.a.p->body, shows_f.blows, kFinish);
                const bool goes_back = real(mode, u"bFinishAttackOn") == 0 && Near(real(mode, u"FinishAttackFOVTimeOut"), 3) && over(shows_f);
                Expect(shows_it && goes_back, "the camera looks at it, and goes back as far as it had come");
                Fighter again = fighter();
                const auto running = [&](float on) {
                    return last(85, true, false, [&, on](Fighter&, ScriptObject& o, ScriptObject&) { yes(o, u"bEnableFinishAttackFOV") = true, real(o, u"bFinishAttackOn") = on, real(o, u"FinishAttackFOVTimeOut") = 1, real(o, u"FinishAttackFOVTimeIn") = 0.5f; });
                };
                // The blow before is over first, so that the way back is what is known
                const auto on = running(1);
                Expect(real(*std::get<1>(on), u"bFinishAttackOn") == 1 && Near(real(*std::get<1>(on), u"FinishAttackFOVTimeOut"), 3) && Near(real(*std::get<1>(on), u"FinishAttackFOVTimeIn"), 0.5f) && vector(*std::get<1>(on), u"FinishAttackLocation").x == 0, "from there it looks there once more");
                const auto hidden = last(85, true, false, [&](Fighter& f, ScriptObject&, ScriptObject&) { in(*in(*f.a.p->mind, u"PlayerCamera"), u"ActiveCameraMode") = &make(u"SHGame.CameraModeStrafe"); });
                yes(*machine.DefaultObject(kind(u"SHGame.CameraModeCombat")), u"bEnableFinishAttackFOV") = false;
                Expect(finishes(hidden), "with another camera it does not");
                const auto [smasher, unused, on_it, target] = [&] {
                    Fighter f = fighter();
                    ScriptObject &box = thing(*f.a.p, u"SHGame.SmashableActor", towards(60, 50), 10, 30), &action = strike({}, 1, &box);
                    yes(*f.state, u"bIsSmashAttack") = false, ask(*f.a.p, action);
                    return std::tuple{ std::move(f), 0, &action, &box };
                }();
                Expect(child_now(const_cast<Fighter&>(smasher)) == kSmash && yes(*smasher.state, u"bIsSmashAttack") && std::fabs(turn_of(*smasher.state, u"AttackRotation") - units(60)) < 3 && Near(vector(*smasher.state, u"AttackLocalDirection"), { 1, 0, 0 }) && status(*on_it) == ActionStatus::Busy, "a thing that breaks has a blow of its own");
            }

            // Throwing
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ScriptObject& action = strike({ 0, 100, 0 }, 2);
                yes(*f.blows.plays[size_t(kThrow)], u"bLooping") = true, real(action, u"m_AnimSpeedCoef") = 0.7f, real(*p.person, u"m_CombatStamina") = 0;
                named(*in(*f.blows.plays[size_t(kThrow)], u"AnimSeq"), u"SequenceName") = name(u"plain"), named(*f.blows.plays[size_t(kThrow)], u"AnimSeqName") = name(u"usual"), named(*p.mesh, u"ActualWeaponName") = name(u"Axe");
                vector(*p.person, u"Velocity") = vector(*p.person, u"Acceleration") = { 1, 2, 3 }, ask(p, action);
                const ScriptObject* const before = in(node_now(f), u"AnimSeq");
                Expect(child_now(f) == kThrow && std::fabs(turn_of(*f.state, u"AttackRotation") - 16384) < 3 && std::fabs(turn_of(*f.state, u"TargetAttackRotation") - 16384) < 3 && yes(node_now(f), u"bIgnoreAnimSetsUpdate") && yes(node_now(f), u"bLooping") && Near(real(node_now(f), u"Rate"), 0.35f) && yes(action, u"m_IsBeingProcessed") && !over(f),
                       "what they throw goes to where they are told");
                ScriptObject &bag = *(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), &lost = make(u"SHGame.PawnActionWeaponChanged");
                more(bag, u"m_AttachPoints").Get<ScriptObject*>(u"m_Item") = &make(u"SHGame.SHInventory");
                const bool taken = takes(f, lost) && status(lost) == ActionStatus::Done && yes(*f.state, u"bWeaponLost") && !over(f);
                passes(f, 0.1f);
                const bool same_speed = Near(real(node_now(f), u"Rate"), 0.35f); // only a blow changes that
                ends(p, *p.body, f.blows, kThrow);
                const bool holds = over(f) && named(*p.mesh, u"ActualWeaponName") == name(u"Axe");
                over(f) = false, at(bag, u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Item") = nullptr, ends(p, *p.body, f.blows, kThrow);
                const bool empty = !over(f) && Near(real(*f.state, u"AfterThrowWaitTime"), 0.4f) && !(named(*p.mesh, u"ActualWeaponName") == name(u"Axe"));
                passes(f, 0.3f);
                const bool waits = !over(f) && Near(real(*f.state, u"AfterThrowWaitTime"), 0.1f);
                passes(f, 0.11f);
                Expect(taken && same_speed && holds && empty && waits && over(f) && in(node_now(f), u"AnimSeq") == before, "then their hand is empty, and they need a moment");
                tick(p);
                Expect(now(p) == p.rest && status(action) == ActionStatus::Done && !yes(*f.blows.plays[size_t(kThrow)], u"bIgnoreAnimSetsUpdate") && in(*f.blows.plays[size_t(kThrow)], u"AnimSeq") != before && Near(vector(*p.person, u"Velocity"), {}) && Near(vector(*p.person, u"Acceleration"), {}), "before they are themselves again");
                const auto leaves = [&](uint8_t type, bool gone) {
                    Fighter one = fighter();
                    named(*one.a.p->mesh, u"ActualWeaponName") = name(u"Axe"), ask(*one.a.p, strike(towards(0), type)), yes(*one.state, u"bWeaponLost") = gone, active(one) = &strike(towards(0), type);
                    in(*one.state, u"NextAttackAction") = &strike(towards(0));
                    Persons::LeaveAttack(machine, one.a.p->state, *one.state);
                    return status(*in(*one.state, u"NextAttackAction")) == ActionStatus::Failed && !(named(*one.a.p->mesh, u"ActualWeaponName") == name(u"Axe"));
                };
                Expect(leaves(2, true) && !leaves(2, false) && !leaves(1, true), "the animations of an empty hand also when it ends otherwise");
            }

            // The end of an animation, and before it
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ScriptObject &first = strike(towards(0)), &next = strike(towards(0));
                ask(p, first);
                const int32_t child = child_now(f);
                StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, node_now(f)), ends(p, *p.body, f.blows, child ^ 1);
                const bool another = !over(f);
                in(*f.state, u"NextAttackAction") = &next, yes(*f.state, u"bAttackReleased") = true, ends(p, *p.body, f.blows, child);
                const bool goes_on = !over(f) && active(f) == &next && status(first) == ActionStatus::Done && yes(*f.state, u"bAttackReleased") && count(next, u"m_ChainCounter") == 0;
                ends(p, *p.body, f.blows, child_now(f));
                Expect(another && goes_on && over(f), "the end of its animation ends a blow, unless another one waits");
                const auto wants = [&](const Vector& where, bool finished, bool more_to_come) {
                    Fighter one = fighter();
                    ask(*one.a.p, strike(towards(0))), vector(*one.a.p->person, u"InputMove") = where, yes(*one.state, u"bAttackAnimFinished") = finished, in(*one.state, u"NextAttackAction") = more_to_come ? &strike(towards(0)) : nullptr, tell_all(one, 4, 0.9f);
                    byte(*one.a.p->mesh, u"RootMotionMode") = byte(*one.a.p->mesh, u"PreviousRMM") = byte(*one.a.p->mesh, u"RootMotionRotationMode") = 7, passes(one, 0.01f);
                    Expect(byte(*one.a.p->mesh, u"RootMotionMode") == 2 && byte(*one.a.p->mesh, u"PreviousRMM") == 2 && byte(*one.a.p->mesh, u"RootMotionRotationMode") == 0, "the animation itself moves nobody");
                    return over(one) && !yes(*one.state, u"bAttackAnimFinished");
                };
                Expect(wants({ 0.3f, 0, 0 }, true, false) && wants({ 0, -0.3f, 0 }, true, false) && wants({ 0, 0, 0.3f }, true, false) && !wants({ 0.1f, 0.1f, 0.1f }, true, false) && !wants({ 1, 0, 0 }, false, false) && !wants({ 1, 0, 0 }, true, true), "who wants to go does not wait for the last of it");
                Fighter hits_wall = fighter();
                ScriptObject& action = strike(towards(0));
                ask(*hits_wall.a.p, action), yes(action, u"m_StoppedDueToCollision") = true, passes(hits_wall, 0.01f);
                Expect(over(hits_wall), "a blow against a wall is over");
            }

            // Slower after a hit; thrown back when it is blocked
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ask(p, strike(towards(0))), yes(*f.state, u"bAttackReleased") = true;
                real(*p.person, u"AfterHitAnimRate") = 0.2f, real(*p.person, u"AfterHitAnimRateHoldTime") = 0.15f, real(*p.person, u"AfterHitAnimRateRecoveryTime") = 0.25f;
                const auto hits = [&] { ScriptObject& action = make(u"SHGame.PawnActionHit"); return takes(f, action) && status(action) == ActionStatus::Done && yes(*f.state, u"bAfterHit"); };
                const bool not_them = hits();
                yes(*p.person, u"bAfterHitInAttack") = yes(*f.state, u"bIsSmashAttack") = true;
                const bool not_breaking = hits();
                yes(*f.state, u"bIsSmashAttack") = false, yes(*f.state, u"bIsFinishingAttack") = true;
                const bool not_last = hits();
                yes(*f.state, u"bIsFinishingAttack") = false;
                const bool slows = hits();
                std::vector<float> rates;
                for (const float seconds : { 0.05f, 0.15f, 0.1f, 0.15f })
                    passes(f, seconds), rates.push_back(real(node_now(f), u"Rate"));
                Expect(!not_them && !not_breaking && !not_last && slows && Near(rates[0], 0.2f) && Near(rates[1], 0.2f + 0.8f * (0.15f / 0.2f)) && Near(rates[2], 1) && rates[3] == 1 && !yes(*f.state, u"bAfterHit") && real(*f.state, u"AfterHitAnimRateRecoveryTime") == 0, "a blow that hits stops for a moment");

                ScriptObject &usual = *machine.DefaultObject(kind(u"SHGame.AnimStateAttack")), &blocked = make(u"SHGame.PawnActionBlocked");
                real(usual, u"BlockPlayForwardTime") = 0.1f, real(usual, u"BlockPlayBackwardTime") = 0.2f, real(*f.state, u"BlockPlayForwardRate") = -0.5f, real(*f.state, u"BlockPlayBackwardRate") = 0.8f;
                const bool taken = takes(f, blocked) && status(blocked) == ActionStatus::Done && yes(*f.state, u"bAttackBlocked");
                rates.clear();
                for (int i = 0; i < 4; i++)
                {
                    const bool still = !over(f);
                    passes(f, 0.09f), rates.push_back(still ? real(node_now(f), u"Rate") : -9);
                }
                Expect(taken && Near(rates[0], 0.5f) && Near(rates[1], -0.8f) && Near(rates[2], -0.8f) && rates[3] == 1 && over(f) && !yes(node_now(f), u"bPlaying"), "a blow that is blocked bounces off");
            }

            // What else is asked of them
            {
                const auto meanwhile = [&](const char16_t* cls, const std::function<void(Fighter&, ScriptObject&)>& with = {}, uint8_t type = 1) {
                    Fighter f = fighter();
                    ScriptObject &attack = strike(towards(0), type), &action = make(cls);
                    if (type)
                        ask(*f.a.p, attack);
                    else
                        active(f) = &attack, over(f) = false;
                    if (with)
                        with(f, action);
                    const bool taken = takes(f, action);
                    return std::tuple{ taken, status(action), over(f), status(attack), in(*f.a.p->mesh, u"WantedLocomotionStyle"), in(*f.state, u"ActiveSequenceNode") ? real(node_now(f), u"Rate") : 0.0f, yes(*f.state, u"bWeaponLost") };
                };
                const auto is = [&](const auto& got, bool taken, ActionStatus how, bool done, ActionStatus attack = ActionStatus::Busy) { return std::get<0>(got) == taken && std::get<1>(got) == how && std::get<2>(got) == done && std::get<3>(got) == attack; };
                bool end = true, refused = true;
                for (const char16_t* one : { u"SHGame.PawnActionStartStun", u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionBlockStart", u"SHGame.PawnActionFall", u"SHGame.PawnActionActionPointUse" })
                    end = end && is(meanwhile(one), false, ActionStatus::New, true);
                for (const char16_t* one : { u"SHGame.PawnActionEquip", u"SHGame.PawnActionEquipInstant", u"SHGame.PawnActionUnequip", u"SHGame.PawnActionUnequipInstant", u"SHGame.PawnActionSwapItem", u"SHGame.PawnActionDrop", u"SHGame.PawnActionGadgetUse", u"SHGame.PawnActionSwitchFlashLight" })
                    refused = refused && is(meanwhile(one), true, ActionStatus::Failed, false);
                Expect(end && refused && is(meanwhile(u"SHGame.PawnActionStand"), false, ActionStatus::New, false), "some things end it, the hands have no time, and all else waits");
                const auto walks = [&](const char16_t* how) { return [&, how](Fighter&, ScriptObject& o) { in(o, u"Style") = kind(how); }; };
                const auto strafes = meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleStrafe")), blocks = meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleBlock"));
                Expect(is(strafes, true, ActionStatus::Done, false) && std::get<4>(strafes) == kind(u"SHGame.LocomotionStyleStrafe") && is(blocks, true, ActionStatus::Done, true, ActionStatus::Failed) && std::get<4>(blocks) == kind(u"SHGame.LocomotionStyleBlock") &&
                           is(meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleBlock"), 2), true, ActionStatus::Done, false) && is(meanwhile(u"SHGame.PawnActionSetLocomotionStyle", walks(u"SHGame.LocomotionStyleBlock"), 0), true, ActionStatus::Done, false, ActionStatus::New),
                       "to block they stop striking, but not throwing");
                ScriptObject& chain = strike(towards(0));
                const auto changed = meanwhile(u"SHGame.PawnActionWeaponChanged", [&](Fighter& f, ScriptObject&) { in(*f.state, u"NextAttackAction") = &chain; }), other = meanwhile(u"SHGame.PawnActionWeaponChanged", [&](Fighter&, ScriptObject& o) { in(o, u"m_Weapon") = &make(u"SHGame.SHInventory"); }),
                           twice = meanwhile(u"SHGame.PawnActionWeaponChanged", [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bWeaponLost") = true; });
                Expect(is(changed, false, ActionStatus::New, false) && status(chain) == ActionStatus::Failed && Near(std::get<5>(changed), 1.3f) && std::get<6>(changed) && is(other, false, ActionStatus::New, false) && std::get<5>(other) == 1 && std::get<6>(other) && std::get<5>(twice) == 1, "when the weapon breaks, the rest goes faster");
            }

            // Hit while they strike
            {
                const auto swings = [&](Fighter& f, std::initializer_list<std::pair<uint8_t, float>> all) {
                    for (const auto& [id, time] : all)
                    {
                        const Members one = more(*in(node_now(f), u"AnimSeq"), u"Notifies");
                        byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = id, one.Get<float>(u"Time") = time;
                    }
                };
                const auto goes_on = [&](std::initializer_list<std::pair<uint8_t, float>> all, float now_at) {
                    Fighter f = fighter();
                    ScriptObject &attack = strike(towards(0)), &harm = make(u"SHGame.PawnActionDamage");
                    ask(*f.a.p, attack), swings(f, all), real(node_now(f), u"CurrentTime") = now_at;
                    const bool taken = takes(f, harm);
                    Expect(taken ? status(harm) == ActionStatus::Done && !over(f) && status(attack) == ActionStatus::Busy : status(harm) == ActionStatus::New && over(f) && status(attack) == ActionStatus::Failed, "either the blow counts or it does not");
                    return taken;
                };
                bool all = !goes_on({}, 0.5f);
                for (const uint8_t begins : { uint8_t(15), uint8_t(16), uint8_t(19), uint8_t(20) })
                    for (const uint8_t done : { uint8_t(17), uint8_t(21) })
                        all = all && !goes_on({ { begins, 0.3f }, { done, 0.6f } }, 0.29f) && goes_on({ { 6, 0.0f }, { begins, 0.3f }, { done, 0.6f } }, 0.3f) && goes_on({ { begins, 0.3f }, { done, 0.6f } }, 0.6f) && !goes_on({ { begins, 0.3f }, { done, 0.6f } }, 0.61f) && goes_on({ { begins, 0.3f }, { done, 0.4f }, { done, 0.7f } }, 0.61f);
                Expect(all && goes_on({ { 15, 0.3f } }, 0.9f) && !goes_on({ { 17, 0.6f } }, 0.5f) && goes_on({ { 17, 0.1f }, { 15, 0.3f } }, 0.9f), "who is hit while their weapon falls strikes on");
                // Both at once
                const auto both = [&](const std::function<void(Fighter& other, ScriptObject& theirs)>& with) {
                    Fighter f = fighter(), other = fighter();
                    ScriptObject &harm = make(u"SHGame.PawnActionDamage"), &theirs = make(u"SHGame.PawnActionDamage");
                    about(harm).Get<ScriptObject*>(u"m_Instigator") = other.a.p->person, about(theirs).Get<ScriptObject*>(u"m_Instigator") = f.a.p->person, ask(*f.a.p, strike(towards(0)));
                    with(other, theirs);
                    return takes(f, harm);
                };
                Expect(both([&](Fighter& o, ScriptObject& theirs) { active(o) = &theirs; }) && both([&](Fighter& o, ScriptObject& theirs) { put(*o.a.p->arms, u"m_ActionQueue", &make(u"SHGame.PawnActionStand")), put(*o.a.p->arms, u"m_ActionQueue", &theirs); }) && !both([&](Fighter&, ScriptObject&) {}) &&
                           !both([&](Fighter& o, ScriptObject& theirs) { active(o) = &theirs, count(theirs, u"m_Status") = 3; }) && !both([&](Fighter& o, ScriptObject& theirs) { active(o) = &theirs, about(theirs).Get<ScriptObject*>(u"m_Instigator") = o.a.p->person; }),
                       "two who hit each other both strike on");
            }

            // Where an attack takes the person
            {
                const auto turned = [](const Vector& v, float degrees) { const float a = degrees * 3.14159265f / 180; return Vector{ v.x * std::cos(a) - v.y * std::sin(a), v.x * std::sin(a) + v.y * std::cos(a), v.z }; };
                for (const auto& [degrees, own] : { std::pair{ 0.0f, 0.0f }, std::pair{ 20.0f, 0.0f }, std::pair{ 90.0f, 90.0f }, std::pair{ 60.0f, 90.0f }, std::pair{ -60.0f, -90.0f }, std::pair{ 130.0f, 180.0f }, std::pair{ -130.0f, 180.0f } })
                {
                    Fighter f = fighter();
                    Person& p = *f.a.p;
                    ask(p, strike(towards(degrees))), comes_to(f, 0.5f, 0.4f), tell_all(f, 1, 0.25f), tell_all(f, 2, 0.75f);
                    byte(*p.mesh, u"RootMotionRotationMode") = 9, Inside(machine, *p.mesh, u"RootMotionDelta").Get<Quaternion>(u"Rotation") = { 1, 1, 1, 1 };
                    leads_on(f, 0.05f);
                    const Quaternion q = Inside(machine, *p.mesh, u"RootMotionDelta").Get<Quaternion>(u"Rotation");
                    Expect(Near(goes_by(f), turned({ 4, 0.8f, 0.2f }, degrees - own), 0.01f) && std::fabs(float(int16_t(yaw(p))) - units(degrees) / 2) < 30 && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"PreviousRMM") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && q.x == 0 && q.y == 0 && q.z == 0 && q.w == 1,
                           "the animation takes them along the blow, and turns them as it turns itself");
                }
                // How they follow the other one
                const auto follows = [&](float from, float to, float seconds, float now_at = 0.9f, float before = 0.85f, uint8_t type = 1, const std::function<void(Fighter&)>& with = {}) {
                    Fighter f = fighter();
                    ScriptObject& action = strike(towards(from), type);
                    ask(*f.a.p, action), comes_to(f, now_at, before), tell_all(f, 1, 0.25f), tell_all(f, 2, 0.75f), real(*f.state, u"TargetFollowRotationRate") = 100, vector(action, u"m_TargetPosition") = vector(action, u"m_Direction") = towards(to);
                    if (with)
                        with(f);
                    leads_on(f, seconds);
                    return std::tuple{ turn_of(*f.state, u"AttackRotation") / units(1), turn_of(*f.state, u"TargetAttackRotation") / units(1), int(byte(*f.state, u"AttackAnimDirection")), float(int16_t(yaw(*f.a.p))) / units(1) };
                };
                const auto are = [](const auto& got, float turn, float target, int side, float body) { return Near(std::get<0>(got), turn, 0.1f) && Near(std::get<1>(got), target, 0.1f) && std::get<2>(got) == side && Near(std::get<3>(got), body, 0.1f); };
                Expect(are(follows(10, 30, 0.1f), 20, 30, 1, 10) && are(follows(10, 30, 0.2f), 30, 30, 1, 20) && are(follows(10, 30, 0.5f), 30, 30, 1, 30) && are(follows(10, -30, 0.1f), -10, -30, 2, -10) && are(follows(30, 60, 0.2f), 60, 60, 3, 20) && are(follows(-30, -60, 0.2f), -30, -30, 2, -20) &&
                           are(follows(30, 130, 0.2f), 130, 130, 5, 20) && are(follows(60, -60, 0.2f), 60, 60, 3, -20) && are(follows(-60, -70, 0.2f), -60, -60, 4, -20),
                       "a blow can turn a little further, on the same side");
                Expect(are(follows(30, -60, 0.1f, 0.9f, 0.85f, 2), -15, -60, 2, 0) && are(follows(10, 30, 0.1f, 0.2f, 0.1f), 20, 30, 1, 0) && are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { yes(*f.state, u"bIsFinishingAttack") = true; }), 20, 30, 1, 0) &&
                           are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { yes(*f.state, u"bIsSmashAttack") = true; }), 20, 30, 1, 0) && are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { real(*f.state, u"TargetFollowRotationRate") = 0; }), 20, 30, 1, 0) &&
                           are(follows(10, 30, 0.1f, 0.9f, 0.85f, 1, [&](Fighter& f) { vector(*active(f), u"m_TargetPosition") = { 0, 0, 90 }; }), 10, 10, 1, 1.0f * 10),
                       "what is thrown goes anywhere; the body follows only a usual blow, after its own turn");
                Fighter blocked = fighter(), still = fighter(), raw = fighter(), other = fighter();
                for (Fighter* f : { &blocked, &still, &raw, &other })
                    ask(*f->a.p, strike(towards(0))), comes_to(*f, 0.5f, 0.4f), Inside(machine, *f->a.p->mesh, u"RootMotionDelta").Get<Vector>(u"Translation") = { 7, 7, 7 }, byte(*f->a.p->mesh, u"RootMotionMode") = 0;
                yes(*blocked.state, u"bAttackBlocked") = true, in(node_now(still), u"AnimSeq") = nullptr, yes(*raw.a.p->mesh, u"bUseRawData") = true, active(other) = &make(u"SHGame.PawnActionStand");
                StatesMove(machine, blocked.a.p->state, *blocked.a.p->mesh, 0.1f), leads_on(still, 0.1f), leads_on(other, 0.1f);
                Expect(goes_by(blocked).x == 7 && byte(*blocked.a.p->mesh, u"RootMotionMode") == 3 && goes_by(still).x == 7 && byte(*still.a.p->mesh, u"RootMotionMode") == 0 && goes_by(other).x == 7 && byte(*other.a.p->mesh, u"RootMotionMode") == 3 && fails([&] { leads_on(raw, 0.1f); }, "is not compressed"), "nowhere, if it is blocked");
                // Nearer to the other one
                const auto nears = [&](float far_away, float seconds, const std::function<void(Fighter&, ScriptObject&)>& with = {}, float now_at = 0.5f, float before = 0.4f) {
                    Fighter f = fighter();
                    ScriptObject &enemy = thing(*f.a.p, u"SHGame.SHPawn", towards(0, far_away), 10, 30), &action = strike({}, 1, &enemy);
                    inform(f), tell_all(f, 10, 0.4f), tell_all(f, 11, 0.7f), ask(*f.a.p, action), comes_to(f, now_at, before), real(action, u"m_WpnReachDiff") = 5;
                    if (with)
                        with(f, action);
                    leads_on(f, seconds);
                    return std::pair{ goes_by(f).x - (now_at - before) * 40, real(*f.state, u"AccumulatedAttackShift") };
                };
                const auto by = [](const std::pair<float, float>& got, float shift, float sum) { return Near(got.first, shift, 0.02f) && Near(got.second, sum, 0.02f); };
                const auto sum = [&](float so_far) { return [&, so_far](Fighter& f, ScriptObject&) { real(*f.state, u"AccumulatedAttackShift") = so_far; }; };
                Expect(by(nears(25, 0.05f), 2.5f, 2.5f) && by(nears(100, 0.05f), 5, 5) && by(nears(100, 0.5f), 20, 20) && by(nears(100, 0.05f, sum(18)), 2, 20) && by(nears(11, 0.05f), -1, -1) && by(nears(5, 0.4f), -4, -10) && by(nears(100, 0.05f, [&](Fighter&, ScriptObject& o) { real(o, u"m_AnimShiftCoef") = 0.5f; }), 2.5f, 2.5f) &&
                           by(nears(100, 0.05f, [&](Fighter&, ScriptObject& o) { real(o, u"m_AnimShiftCoef") = 0; }), 5, 5),
                       "they come as near as the blow needs, but not further than allowed and never backwards");
                Expect(by(nears(100, 0.05f, [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bIsFinishingAttack") = true; }), 15, 15) && by(nears(5, 0.4f, [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bIsFinishingAttack") = true; }), -10, -10) &&
                           by(nears(100, 0.05f, [&](Fighter& f, ScriptObject&) { yes(*f.state, u"bIsSmashAttack") = true; }), 21.25f, 0) && by(nears(100, 0.05f, {}, 0.39f, 0.35f), 0, 0) && by(nears(100, 0.05f, {}, 0.8f, 0.71f), 0, 0) && by(nears(100, 0.05f, {}, 0.8f, 0.7f), 20, 20) &&
                           by(nears(100, 0.05f, [&](Fighter& f, ScriptObject&) { byte(*f.game, u"SHGameDifficulty") = 2; }), 0, 0),
                       "nearer for the last blow, all the way to a thing that breaks, and only at its time");
                {
                    Fighter f = fighter();
                    ScriptObject &enemy = thing(*f.a.p, u"SHGame.SHPawn", towards(90, 41), 10, 30), &action = strike({}, 1, &enemy);
                    vector(*inform(f), u"RelativeAttackTargetLocation") = { 12, 30, 0 }, tell_all(f, 10, 0.4f), tell_all(f, 11, 0.7f), ask(*f.a.p, action), comes_to(f, 0.5f, 0.4f), real(action, u"m_WpnReachDiff") = 5;
                    leads_on(f, 0.05f);
                    Expect(Near(goes_by(f), { 4, 3.3f, 0.2f }, 0.03f) && Near(real(*f.state, u"AccumulatedAttackShift"), 2.5f, 0.02f), "also to their right");
                }
                // Away from a wall
                const auto wall = [&](bool stands, float now_at, float before, const std::function<void(Fighter&)>& with = {}) {
                    Fighter f = fighter();
                    if (stands)
                        thing(*f.a.p, u"Engine.Actor", { 120, 0, 42 }, 50, 60);
                    ask(*f.a.p, strike({ 100, 0, 0 }, 2)), comes_to(f, now_at, before);
                    const Members one = more(*in(node_now(f), u"AnimSeq"), u"Notifies"), leaves = more(*in(node_now(f), u"AnimSeq"), u"Notifies");
                    byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = 5, byte(*(leaves.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = 6, leaves.Get<float>(u"Time") = 0.8f;
                    if (with)
                        with(f);
                    leads_on(f, 0.05f);
                    return goes_by(f).x - (now_at - before) * 40;
                };
                Expect(Near(wall(true, 0.5f, 0.4f), -80 * 0.625f, 1.5f) && Near(wall(false, 0.5f, 0.4f), 0) && Near(wall(true, 0.9f, 0.8f), 0) && Near(wall(true, 0.9f, 0.7f), -80, 1.5f) && Near(wall(true, 0.5f, 0.3f, [&](Fighter& f) { real(node_now(f), u"Rate") = 2; }), -80, 1.5f) && Near(wall(true, 0.2f, 0.1f, [&](Fighter& f) { real(*in(node_now(f), u"AnimSeq"), u"RateScale") = 2; }), -40, 1.5f) &&
                           Near(wall(true, 0.5f, 0.4f, [&](Fighter& f) { inform(f); }), -30 * 0.625f, 1.5f) && Near(wall(true, 0.5f, 0.4f, [&](Fighter& f) { real(*inform(f), u"MinAllowedThrowDistance") = 40; }), 0) && Near(wall(true, 0.5f, 0.4f, [&](Fighter& f) { yaw(*f.a.p) = 32768; }), 0),
                       "to throw something they step back from a wall");
                {
                    Fighter f = fighter();
                    thing(*f.a.p, u"Engine.Actor", { 0, 120, 42 }, 50, 60), yaw(*f.a.p) = 16384;
                    ask(*f.a.p, strike({ 0, 100, 0 }, 2)), comes_to(f, 0.5f, 0.4f);
                    const Members one = more(*in(node_now(f), u"AnimSeq"), u"Notifies");
                    byte(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify")), u"m_ID") = 6, one.Get<float>(u"Time") = 0.8f;
                    leads_on(f, 0.05f);
                    Expect(Near(goes_by(f).y, 4 - 80 * 0.625f, 1.5f) && Near(goes_by(f).x, -0.8f, 0.1f), "on whatever side it is");
                }
            }

            // The order in which blows are chosen
            {
                Fighter f = fighter();
                Person& p = *f.a.p;
                ScriptObject &any = node(p, u"Engine.AnimNodeBlendList"), *some[3]{ &animation(p, 1), &animation(p, 1), &animation(p, 1) };
                for (ScriptObject* one : some)
                    below(any, *one), InsertInArray(ElementOf(machine, any, u"TargetWeight"), list(any, u"TargetWeight"), 0, 1);
                at(*f.blows.node, u"Children", kThrow).Get<ScriptObject*>(u"Anim") = &any, put(any, u"ParentNodes", f.blows.node);
                const auto begins = [&](int32_t avoid) { active(f) = &strike(towards(0), 2), count(*f.state, u"PrevSeqNodeIndex") = avoid, Persons::EnterAttack(machine, p.state, *f.state); return count(*f.state, u"PrevSeqNodeIndex"); };
                p.state.strikes.order = { 5, 1, 3, 2 }, p.state.strikes.now = 0, count(*f.state, u"PrevAttackLinkIndex") = kThrow;
                const std::vector<int32_t> got{ begins(-1), begins(-1), begins(-1), begins(-1), begins(2) };
                Expect(got == std::vector<int32_t>{ 2, 1, 0, 2, 0 } && p.state.strikes.now == 1, "one number after the other, but not the same animation twice");
                p.state.strikes = {}, begins(-1);
                const std::vector<int32_t>& order = p.state.strikes.order;
                bool good = order.size() == 30 && p.state.strikes.now == 1;
                for (size_t i = 0; i < order.size(); i++)
                    good = good && order[i] >= 0 && order[i] < 10 && (!i || order[i] != order[i - 1]);
                Expect(good && std::set<int32_t>(order.begin(), order.end()).size() > 5, "30 numbers are thought up for that, no two alike in a row");
            }
            Expect(fails([&] { Fighter f = fighter(); Persons::AttackTakes(machine, f.a.p->state, *f.state, nullptr); }, "asked to do nothing"), "nothing is no action");
        }

        static constexpr const char16_t* kDoorWays[] = { u"DoorFrontBegin", u"DoorFrontPeek", u"DoorFrontFinish", u"DoorBackBegin", u"DoorBackPeek", u"DoorBackFinish", u"CloseLeftFront", u"CloseLeftBack", u"CloseRightFront", u"CloseRightBack", u"JogDoorLeft", u"JogDoorRight" };
        enum : int32_t { kFrontBegin, kFrontPeek, kFrontFinish, kBackBegin, kBackPeek, kBackFinish, kLeftFront, kLeftBack, kRightFront, kRightBack, kJogLeft, kJogRight };

        struct Visitor
        {
            Actor a;
            Branch ways, hands;
            ScriptObject *state = nullptr, *door = nullptr, *door_mesh = nullptr, *moves = nullptr, *squeak = nullptr, *camera = nullptr, *usual = nullptr, *through = nullptr, *level = nullptr;
            std::vector<ScriptObject*> swings = {}; // the door's own animations
        };

        // A door 100 ahead whose bones for the camera are 7 up at its front and 9 at its back. All animations of the person last a second, those of the door two.
        auto visitor(std::initializer_list<const char16_t*> known = {})
        {
            Visitor v{ able(u"SHGame.AnimStateDoor", u"SHGame.PawnActionOpen"), {}, {} };
            Person& p = *v.a.p;
            v.state = v.a.body, leads(*p.stand, u"SHGame.PawnActionClose", *v.state), leads(*p.stand, u"SHGame.PawnActionCheck", *v.state);
            v.ways = grow(p, *p.body, u"Door", {}), v.hands = grow(p, *p.arms, u"Items_ADD", { u"usual", u"other" });
            for (const char16_t* one : std::vector<const char16_t*>(known.size() ? known.begin() : std::begin(kDoorWays), known.size() ? known.end() : std::end(kDoorWays)))
                v.ways.plays.push_back(&animation(p, 1)), below(*v.ways.node, *v.ways.plays.back(), one), real(*v.ways.plays.back(), u"AnimEndPct") = 1, more(*v.ways.node, u"SubTreeInfos");
            ScriptObject &door = *(v.door = &thing(p, u"SHGame.Door", { 100, 0, 40 }, 5, 40)), &mesh = *(v.door_mesh = in(door, u"SkeletalMeshComponent") = &make(u"Engine.SkeletalMeshComponent")), &skin = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            v.level = in(door, u"Outer") = in(*p.person, u"Outer") = &make(u"Engine.Object"), p.state.levels[0].object = v.level, p.state.levels[0].with_tick = { v.door, p.person, nullptr, p.info };
            byte(door, u"LockState") = 1, yes(door, u"AllowPeek") = true, vector(door, u"DirNormal") = { 1, 0, 0 }, vector(door, u"DirCenter") = { 0, 0, 1 };
            p.state.skeletons[&skin].bones = { name(u"root"), name(u"camera_front"), name(u"camera_back") }, p.state.skeletons[&skin].parents = { 0, 0, 0 }, p.state.skeletons[&skin].rest = { {}, {}, {} };
            in(mesh, u"Owner") = v.door, Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 100, 0, 0 });
            for (const float up : { 0.0f, 7.0f, 9.0f })
                reinterpret_cast<BoneAtom&>(more(mesh, u"SpaceBases").Get<Quaternion>(u"Rotation")) = { {}, { 0, 0, up }, 1 };
            ScriptObject& tree = *(in(mesh, u"Animations") = &make(u"Engine.AnimNodeBlendBase"));
            v.moves = &make(u"Engine.AnimNodeBlendList"), named(*v.moves, u"NodeName") = named(door, u"NodeName") = name(u"DoorAnimNode"), put(mesh, u"AnimTickArray", &tree), put(mesh, u"AnimTickArray", v.moves);
            ResizeArray(ElementOf(machine, *v.moves, u"TargetWeight"), list(*v.moves, u"TargetWeight"), 2);
            for (int i = 0; i < 2; i++)
            {
                ScriptObject &swing = make(u"Engine.AnimNodeSequence"), &film = *(in(swing, u"AnimSeq") = &make(u"Engine.AnimSequence"));
                real(film, u"SequenceLength") = 2, count(film, u"NumFrames") = 20, in(swing, u"SkelComponent") = v.door_mesh, more(*v.moves, u"Children").Get<ScriptObject*>(u"Anim") = &swing, v.swings.push_back(&swing);
            }
            in(door, u"AudioComponentClose") = &make(u"Engine.Object");
            v.squeak = in(door, u"SoundEffectDoorPeek") = &make(u"SHGame.SfxDoorSqueakEffect"), byte(*v.squeak, u"CurrentState") = 3;
            v.camera = in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"), v.usual = &make(u"SHGame.CameraModeMove"), v.through = &make(u"SHGame.CameraModeDoorExt");
            for (ScriptObject* mode : { v.usual, v.through })
                in(*mode, u"Class") = kind(mode == v.usual ? u"SHGame.CameraModeMove" : u"SHGame.CameraModeDoorExt"), in(*mode, u"Camera") = v.camera, put(*v.camera, u"CameraModes", mode);
            in(*v.camera, u"ActiveCameraMode") = v.usual, real(*v.camera, u"DistanceInterpTime") = 5;
            Field<Matrix>(machine, *v.camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, {});
            return v;
        }

        auto visits(Visitor& v, const char16_t* cls, uint8_t type = 2) -> ScriptObject&
        {
            ScriptObject &action = make(cls), &use = *(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction"));
            in(use, u"m_Target") = v.door, vector(action, u"m_StartPos") = { 60, 20, 5 }, vector(action, u"m_StartDir") = { 0, 1, 0 };
            for (const char16_t* which : { u"m_OpenType", u"m_CloseType" })
                if (action.type->by_name.contains(name(which)))
                    byte(action, which) = type;
            return action;
        }

        auto peeks(float how_far) -> ScriptObject&
        {
            ScriptObject& action = make(u"SHGame.PawnActionPeek");
            real(action, u"m_Progress") = how_far;
            return action;
        }

        auto phase(Visitor& v) -> uint8_t& { return byte(*v.state, u"InternalState"); }
        auto doing(Visitor& v) -> ScriptObject*& { return in(*v.a.p->body, u"m_ActiveAction"); }
        auto goes(Visitor& v, ScriptObject& action) { return Persons::DoorTakes(machine, v.a.p->state, *v.state, &action); }
        auto waits_for(Visitor& v, float seconds) { Persons::TickDoorState(machine, v.a.p->state, *v.state, seconds); }
        auto ends_at(Visitor& v, int32_t which) { Persons::DoorHearsOfEnd(machine, v.a.p->state, *v.state, *v.a.p->body, *v.ways.node, *v.ways.plays[size_t(which)]); }
        auto ignores(Visitor& v) { return list(*v.a.p->mesh, u"IgnoreBlockingActors").count; }
        auto place_of(Visitor& v) { return vector(*v.a.p->person, u"Location"); }
        auto camera_at(Visitor& v) { return vector(*v.through, u"CameraLocation"); }

        // Looking through, as far as the player says
        auto looks(bool front = true)
        {
            Visitor v = visitor();
            Person& p = *v.a.p;
            ask(p, visits(v, u"SHGame.PawnActionOpen", front ? 2 : 1)), waits_for(v, 1), ends_at(v, front ? kFrontBegin : kBackBegin), waits_for(v, 0.1f);
            return v;
        }

        // It is over
        auto leaves(Visitor& v) { Persons::LeaveDoor(machine, v.a.p->state, *v.state); }

        void Doors()
        {
            real(*machine.DefaultObject(kind(u"SHGame.SHPlayerCamera")), u"DistanceInterpTime") = 0.3f;

            // Which animation, and what else begins with it
            for (const auto& [cls, type, locked, child] : { std::tuple{ u"SHGame.PawnActionOpen", 2, false, int(kFrontBegin) }, std::tuple{ u"SHGame.PawnActionOpen", 1, false, int(kBackBegin) }, std::tuple{ u"SHGame.PawnActionOpen", 2, true, int(kJogRight) }, std::tuple{ u"SHGame.PawnActionOpen", 1, true, int(kJogLeft) },
                                                             std::tuple{ u"SHGame.PawnActionCheck", 2, false, int(kJogRight) }, std::tuple{ u"SHGame.PawnActionCheck", 1, false, int(kJogLeft) } })
            {
                Visitor v = visitor();
                Person& p = *v.a.p;
                const bool opens = std::u16string_view(cls).ends_with(u"Open");
                PlayOnBranch(machine, p.state, *v.hands.node, 0, 0, true, true, false), TickStage(machine, p.state, *p.arms, 0.1f);
                byte(*v.door, u"LockState") = locked ? 0 : 1, byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"RootMotionRotationMode") = 9, yes(*p.mesh, u"bIsLooking") = true, in(*v.state, u"PreviousCameraMode") = v.usual, yes(*v.state, u"bUpdatePeeking") = true;
                ScriptObject& action = visits(v, cls, uint8_t(type));
                const bool taken = ask(p, action) == ActionStatus::Busy && on_way(*p.body) == v.state;
                Expect(taken && plays(*p.body, v.ways, child, 0.1f) && phase(v) == 1 && yes(*v.state, u"bFront") == (type == 2) && in(*v.state, u"Door") == (opens ? v.door : nullptr) && in(*v.state, u"DoorTreeNode") == v.ways.node, "a door is opened from one side or the other, or it is locked");
                Expect(Near(real(*v.state, u"InterpTime2Go"), 0.1f) && yes(*v.state, u"bInterpolating") && !yes(*v.state, u"bUpdatePeeking") && !in(*v.state, u"PreviousCameraMode") && byte(*p.mesh, u"RootMotionMode") == 0 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && byte(*p.person, u"Physics") == 0 &&
                           !yes(*p.person, u"bCollideWorld") && ignores(v) == (opens ? 1 : 0) && !yes(*p.mesh, u"bIsLooking") && AllForbid(machine, *p.mesh) == 512 && Near(vector(*v.state, u"SafeLocation"), { 0, 0, 42.19f }) && top(*p.arms).Get<float>(u"TargetWeight") == 0,
                       "the person is led to it, and the door is not in their way");
                Expect(p.state.levels[0].with_tick == (opens ? std::vector<ScriptObject*>{ p.info, p.person, nullptr, v.door } : std::vector<ScriptObject*>{ v.door, p.person, nullptr, p.info }), "it has its turn after them");
            }
            {
                bool right = true;
                std::set<int32_t> seen;
                for (const bool to_min : { false, true })
                    for (const float side : { 100.0f, -100.0f })
                    {
                        Visitor v = visitor();
                        yes(*v.door, u"OpenToMin") = to_min, vector(*v.door, u"Location").x = side;
                        const uint8_t which = SideToCloseDoor(machine, *v.door, v.a.p->person);
                        const int32_t child = which == 1 ? kLeftFront : which == 2 ? kRightFront : which == 3 ? kLeftBack : kRightBack;
                        ask(*v.a.p, visits(v, u"SHGame.PawnActionClose", side > 0 ? 2 : 1));
                        right = right && phase(v) == 1 && plays(*v.a.p->body, v.ways, child, 0.1f) && yes(*v.state, u"bFront") == (side > 0) && in(*v.state, u"Door") == v.door && ignores(v) == 1;
                        seen.insert(child);
                    }
                Expect(right && seen.size() == 4, "one that is open is closed, with either hand");
            }
            {
                const auto enters = [&](Visitor& v, ScriptObject* action) {
                    phase(v) = 3, real(*v.state, u"InterpTime2Go") = 4, doing(v) = action, Persons::EnterDoor(machine, v.a.p->state, *v.state);
                    return phase(v) == 0 && real(*v.state, u"InterpTime2Go") == 0 && !yes(*v.state, u"bInterpolating") && byte(*v.a.p->person, u"Physics") == 1 && yes(*v.a.p->person, u"bCollideWorld");
                };
                Visitor v = visitor(), bare = visitor({ u"DoorFrontPeek" }), without = visitor(), other = visitor();
                named(*without.ways.node, u"NodeName") = name(u"else");
                ScriptObject &wrong = visits(v, u"SHGame.PawnActionOpen"), &none = visits(v, u"SHGame.PawnActionClose");
                in(*in(wrong, u"m_Desc"), u"m_Target") = v.a.p->person, in(none, u"m_Desc") = nullptr;
                Expect(enters(v, nullptr) && enters(v, &make(u"SHGame.PawnActionStand")) && enters(bare, &visits(bare, u"SHGame.PawnActionOpen")) && enters(without, &visits(without, u"SHGame.PawnActionOpen")) && !in(*without.state, u"DoorTreeNode"), "without a reason or an animation it is over at once");
                Expect(fails([&] { enters(v, &wrong); }, "a door that is none") && fails([&] { enters(v, &none); }, "a door that is none"), "it has to be a door");
                in(*other.door, u"Outer") = &make(u"Engine.Object"), put(*other.a.p->mesh, u"IgnoreBlockingActors", other.door), ask(*other.a.p, visits(other, u"SHGame.PawnActionOpen"));
                Expect(phase(other) == 1 && other.a.p->state.levels[0].with_tick.front() == other.door && ignores(other) == 1, "one in another level keeps its turn");
                Visitor busy = visitor();
                busy.a.p->state.levels[0].with_tick.clear(), ask(*busy.a.p, visits(busy, u"SHGame.PawnActionOpen"));
                Expect(phase(busy) == 1 && busy.a.p->state.levels[0].with_tick.empty(), "and one that has none");
            }

            // To the door
            {
                Visitor v = visitor();
                Person& p = *v.a.p;
                ScriptObject& action = visits(v, u"SHGame.PawnActionOpen");
                ask(p, action), in(*v.state, u"PreviousCameraMode") = nullptr, in(*v.camera, u"ActiveCameraMode") = v.usual, real(*v.door, u"AnimationProgress") = 0.7f;
                Field<Rotator>(machine, *v.through, u"LocalRotation") = { 100, 60000, 0 };
                real(*v.state, u"InterpTime2Go") = 0.4f, vector(*p.person, u"Location") = { 0, 0, 40 }, Field<Rotator>(machine, *p.person, u"Rotation") = {};
                waits_for(v, 0.1f);
                const bool on = Near(place_of(v), { 15, 5, 41.25f }) && std::abs(yaw(p) - 4096) < 3 && Near(real(*v.state, u"InterpTime2Go"), 0.3f) && yes(*v.state, u"bInterpolating");
                waits_for(v, 0.1f);
                const bool further = Near(place_of(v), { 30, 10, 42.5f }) && std::abs(yaw(p) - 8192) < 3;
                waits_for(v, 0.25f);
                Expect(on && further && Near(place_of(v), { 60, 20, 45 }) && std::abs(yaw(p) - 16384) < 2 && !yes(*v.state, u"bInterpolating") && status(action) == ActionStatus::Busy, "they come to where they have to stand, at an even pace");
                Expect(real(*v.door, u"AnimationProgress") == 0 && yes(*v.camera, u"bCameraStateFrozen") && in(*v.camera, u"ActiveCameraMode") == v.through && in(*v.state, u"PreviousCameraMode") == v.usual && Near(camera_at(v), { 100, 0, 7 }), "meanwhile the eye is at the gap");
                const Rotator turned = Field<Rotator>(machine, *v.through, u"CameraRotation"), sum = Field<Rotator>(machine, *v.through, u"Rotation");
                const Members fade = at(*v.camera, u"CameraBlendList", list(*v.camera, u"CameraBlendList").count - 1);
                Expect(std::abs(turned.yaw - 16384) < 2 && std::abs(int16_t(sum.yaw - 16384)) < 2 && Near(fade.Get<float>(u"BlendTime2Go"), 0.5f), "and looks along it");
                Field<Rotator>(machine, *v.through, u"LocalRotation") = { 100, 60000, 7 }, yes(*v.camera, u"bCameraStateFrozen") = false, yes(*v.state, u"bFront") = false, waits_for(v, 0.1f);
                const Rotator again = Field<Rotator>(machine, *v.through, u"Rotation");
                Expect(again.pitch == 100 && std::abs(again.yaw - (16384 + 60000 - 65536)) < 2 && again.roll == 7 && Near(camera_at(v), { 100, 0, 9 }) && !yes(*v.camera, u"bCameraStateFrozen") && in(*v.state, u"PreviousCameraMode") == v.usual, "the player's own turn is added, and the other side has another place");
                vector(*p.person, u"Location") = { 1, 2, 3 }, waits_for(v, 0.1f);
                const bool stays = Near(place_of(v), { 1, 2, 3 });
                yes(*v.state, u"bInterpolating") = true, real(*v.state, u"InterpTime2Go") = 0.1f, waits_for(v, 0.1f);
                Expect(stays && Near(place_of(v), { 60, 20, 45 }) && !yes(*v.state, u"bInterpolating"), "only once, and in the last frame exactly");
                in(*v.door, u"SkeletalMeshComponent") = nullptr;
                doing(v) = &visits(v, u"SHGame.PawnActionCheck"), waits_for(v, 0.1f);
                const bool same = Near(camera_at(v), { 100, 0, 9 });
                doing(v) = &make(u"SHGame.PawnActionStand"), yes(*v.state, u"bInterpolating") = true, vector(*p.person, u"Location") = { 1, 2, 3 }, waits_for(v, 0.1f);
                Expect(same && Near(place_of(v), { 1, 2, 3 }), "the camera only goes with one that opens");
                in(*v.state, u"Door") = nullptr, doing(v) = &action, yes(*v.state, u"bInterpolating") = false, waits_for(v, 0.1f), in(*p.mind, u"PlayerCamera") = nullptr, in(*v.state, u"Door") = v.door, waits_for(v, 0.1f);
                Expect(Near(camera_at(v), { 100, 0, 9 }), "nor without a door or a camera");
            }

            // Until the animation is over, and what is behind the door is there
            {
                const auto end_of = [&](int32_t which, uint8_t in_phase, const char16_t* cls = u"SHGame.PawnActionOpen") {
                    Visitor v = visitor();
                    ScriptObject& action = visits(v, cls);
                    ask(*v.a.p, action), phase(v) = in_phase, ends_at(v, which);
                    return std::pair{ int(phase(v)), status(action) == ActionStatus::Done && Near(place_of(v), { 60, 20, 45 }) && std::abs(yaw(*v.a.p) - 16384) < 2 };
                };
                using Got = std::pair<int, bool>;
                bool begins = true, rest = true, finishes = true;
                for (const int32_t which : { kFrontBegin, kBackBegin })
                    begins = begins && end_of(which, 1) == Got{ 4, true } && end_of(which, 1, u"SHGame.PawnActionClose") == Got{ 0, false } && end_of(which, 5) == Got{ 5, false } && end_of(which, 2) == Got{ 2, false };
                for (const int32_t which : { kLeftFront, kLeftBack, kRightFront, kRightBack, kJogLeft, kJogRight })
                    rest = rest && end_of(which, 1) == Got{ 0, false } && end_of(which, 5) == Got{ 5, false } && end_of(which, 4) == Got{ 4, false };
                for (const int32_t which : { kFrontFinish, kBackFinish })
                    finishes = finishes && end_of(which, 5) == Got{ 0, false } && end_of(which, 1) == Got{ 1, false };
                Expect(begins && rest && finishes && end_of(kFrontPeek, 1) == Got{ 1, false } && end_of(kBackPeek, 5) == Got{ 5, false }, "each animation has its end");
                Visitor v = visitor();
                ask(*v.a.p, visits(v, u"SHGame.PawnActionCheck"));
                Persons::DoorHearsOfEnd(machine, v.a.p->state, *v.state, *v.a.p->arms, *v.ways.node, *v.ways.plays[kJogRight]), Persons::DoorHearsOfEnd(machine, v.a.p->state, *v.state, *v.a.p->body, *v.hands.node, *v.ways.plays[kJogRight]);
                const bool elsewhere = phase(v) == 1;
                tick(*v.a.p);
                const bool lasts = on_way(*v.a.p->body) == v.state;
                ends_at(v, kJogRight), tick(*v.a.p);
                Expect(elsewhere && lasts && now(*v.a.p) == v.a.p->rest, "a locked one is left again");
            }
            {
                Visitor v = visitor();
                Person& p = *v.a.p;
                ScriptObject &part = make(u"Engine.LevelStreaming"), &far_away = make(u"Engine.LevelStreaming"), &block = make(u"Engine.LevelStreamingAlwaysLoaded"), &nameless = make(u"Engine.LevelStreaming"), &behind = make(u"Engine.Object"), &game = *(p.state.engine = &make(u"Engine.GameEngine"));
                named(part, u"PackageName") = name(u"Hall_AI"), named(far_away, u"PackageName") = name(u"Yard"), named(block, u"PackageName") = name(u"hall_ai"), yes(block, u"bIsProceduralBuildingLODLevel") = true;
                for (ScriptObject* one : std::initializer_list<ScriptObject*>{ nullptr, &nameless, &far_away, &block, &part })
                    put(*p.info, u"StreamingLevels", one);
                const auto behind_it = [&](std::initializer_list<const char16_t*> names) {
                    ScriptArray& all = list(*v.door, u"StreamingLevels");
                    ResizeArray(ElementOf(machine, *v.door, u"StreamingLevels"), all, int32_t(names.size()));
                    std::copy(names.begin(), names.end(), reinterpret_cast<std::u16string*>(all.data));
                    machine.ClearWarnings();
                    return IsReadyBehindDoor(machine, p.state, *v.door);
                };
                const bool none = behind_it({}), no_part = behind_it({ u"nowhere" }) && !machine.Warnings().empty(), no_name = behind_it({ u"" }) && !machine.Warnings().empty(), not_yet = !behind_it({ u"nowhere", u"hall_ai" });
                in(part, u"LoadedLevel") = &behind;
                const bool not_in_world = !behind_it({ u"hall_ai" });
                p.state.levels.emplace_back().object = &behind;
                const bool there = behind_it({ u"HALL_ai" }) && machine.Warnings().empty(), one_more = !behind_it({ u"hall_ai", u"yard" });
                yes(part, u"bHasUnloadRequestPending") = true;
                const bool goes_away = !behind_it({ u"hall_ai" });
                yes(part, u"bHasUnloadRequestPending") = false, p.state.levels.back().leaving = true;
                const bool leaves = !behind_it({ u"hall_ai" });
                p.state.levels.back().leaving = false;
                InsertInArray(ElementOf(machine, game, u"LevelsToLoadForPendingMapChange"), list(game, u"LevelsToLoadForPendingMapChange"), 0, 1), *reinterpret_cast<ScriptName*>(list(game, u"LevelsToLoadForPendingMapChange").data) = name(u"hall_ai");
                const bool comes_anew = !behind_it({ u"hall_ai" });
                ResizeArray(ElementOf(machine, game, u"LevelsToLoadForPendingMapChange"), list(game, u"LevelsToLoadForPendingMapChange"), 0);
                Expect(none && no_part && no_name && not_yet && not_in_world && there && one_more && goes_away && leaves && comes_anew, "a door knows which parts of the world are behind it");
                in(part, u"LoadedLevel") = nullptr, ask(p, visits(v, u"SHGame.PawnActionOpen")), waits_for(v, 1), phase(v) = 4;
                in(*v.ways.plays[kFrontPeek], u"SkelComponent") = p.mesh, real(*v.ways.plays[kFrontPeek], u"CurrentTime") = 0.8f, real(*v.ways.plays[kFrontPeek], u"PreviousTime") = 0.7f, behind_it({ u"hall_ai" }), waits_for(v, 0.1f);
                const bool waits = phase(v) == 4;
                in(*v.state, u"Door") = nullptr, in(part, u"LoadedLevel") = &behind, waits_for(v, 0.1f);
                const bool no_door = phase(v) == 4;
                in(*v.state, u"Door") = v.door, vector(*v.through, u"CameraLocation") = {}, waits_for(v, 0.1f);
                ScriptObject& gap = *v.ways.plays[kFrontPeek];
                Expect(waits && no_door && phase(v) == 2 && top(*p.body).Get<int32_t>(u"LinkIndex") == kFrontPeek && real(gap, u"CurrentTime") == 0 && real(gap, u"PreviousTime") == 0 && !yes(gap, u"bPlaying") && !yes(*v.door, u"IsPeeking") && Near(camera_at(v), { 100, 0, 7 }), "then they look through");
            }
            for (const bool front : { true, false })
            {
                Visitor v = looks(front);
                const int32_t child = front ? kFrontPeek : kBackPeek;
                ScriptObject &gap = *v.ways.plays[size_t(child)], &breath = animation(*v.a.p, 1), &first = peeks(0.25f), &second = peeks(0.75f), &before = *doing(v);
                yes(*in(breath, u"AnimSeq"), u"bIsAdditive") = true, yes(breath, u"bLooping") = true, real(breath, u"Rate") = 0.6f;
                ScriptObject &both = node(*v.a.p, u"Engine.AnimNodeBlend"), &empty = animation(*v.a.p, 1);
                in(empty, u"AnimSeq") = nullptr, below(both, gap), below(both, breath), below(both, empty), at(*v.ways.node, u"Children", child).Get<ScriptObject*>(u"Anim") = &both;
                const bool asked = phase(v) == 2 && goes(v, first);
                const bool begins = doing(v) == &first && status(first) == ActionStatus::Done && status(before) == ActionStatus::Done && yes(*v.state, u"bUpdatePeeking") && yes(*v.door, u"IsPeeking") && phase(v) == 2 && plays(*v.a.p->body, { v.ways.node, { size_t(12), &breath } }, child, 0) && yes(breath, u"bLooping") && !yes(gap, u"bPlaying");
                real(gap, u"PreviousTime") = 0.1f, vector(*v.through, u"CameraLocation") = {}, real(breath, u"CurrentTime") = 0.4f, waits_for(v, 0.1f);
                const bool one = Near(real(gap, u"CurrentTime"), 0.25f) && real(gap, u"PreviousTime") == 0.1f && !yes(gap, u"bPlaying") && real(breath, u"CurrentTime") == 0.4f && yes(breath, u"bPlaying") && real(*v.door, u"AnimationProgress") == 0.25f && Near(real(*v.swings[1], u"CurrentTime"), 0.5f) &&
                                 !yes(*v.state, u"bUpdatePeeking") && Near(camera_at(v), { 100, 0, front ? 7.0f : 9.0f });
                real(gap, u"CurrentTime") = 0.9f, waits_for(v, 0.1f);
                const bool rests = real(gap, u"CurrentTime") == 0.9f;
                byte(*v.squeak, u"DesiredState") = 0, goes(v, second);
                const bool goes_on = byte(*v.squeak, u"DesiredState") == 0 && doing(v) == &second && real(breath, u"CurrentTime") == 0.4f;
                waits_for(v, 0.1f);
                Expect(asked && begins && one && rests && goes_on && Near(real(gap, u"CurrentTime"), 0.75f) && real(*v.door, u"AnimationProgress") == 0.75f, "the player moves the door, and the person with it");
                yes(*v.state, u"bUpdatePeeking") = true, doing(v) = &before, waits_for(v, 0.1f);
                Expect(!yes(*v.state, u"bUpdatePeeking") && real(*v.door, u"AnimationProgress") == 0.75f, "but nothing else does");
                doing(v) = &first, yes(*v.state, u"bUpdatePeeking") = true, in(*v.state, u"Door") = nullptr, waits_for(v, 0.1f);
                Expect(Near(real(gap, u"CurrentTime"), 0.25f) && real(*v.door, u"AnimationProgress") == 0.75f, "a person without a door only moves");
                yes(*v.state, u"bUpdatePeeking") = true, in(*v.state, u"DoorTreeNode") = nullptr;
                Expect(fails([&] { waits_for(v, 0.1f); }, "without animations") && fails([&] { goes(v, visits(v, u"SHGame.PawnActionOpen")); }, "without animations"), "and not without its animations");
            }

            // In
            for (const bool front : { true, false })
                for (const bool seen : { true, false })
                {
                    Visitor v = looks(front);
                    const int32_t child = front ? kFrontFinish : kBackFinish;
                    goes(v, peeks(0.5f)), waits_for(v, 0.1f);
                    ScriptObject &gap = *v.ways.plays[size_t(front ? kFrontPeek : kBackPeek)], &action = visits(v, u"SHGame.PawnActionOpen"), &before = *doing(v);
                    real(*v.ways.plays[size_t(child)], u"Rate") = 0.5f, count(before, u"m_Status") = 2, yes(gap, u"bPlaying") = true;
                    if (!seen)
                        in(*v.state, u"PreviousCameraMode") = nullptr;
                    const bool taken = goes(v, action);
                    const Members fade = at(*v.camera, u"CameraBlendList", list(*v.camera, u"CameraBlendList").count - 1);
                    Expect(taken && phase(v) == 5 && doing(v) == &action && status(before) == ActionStatus::Done && status(action) == ActionStatus::Busy && plays(*v.a.p->body, v.ways, child, 0.1f) && real(gap, u"CurrentTime") == 1 && !yes(gap, u"bPlaying") && !yes(*v.door, u"IsPeeking") &&
                               in(*v.camera, u"ActiveCameraMode") == (seen ? v.usual : v.through) && Near(fade.Get<float>(u"BlendTime2Go"), seen ? 2.0f : 0.5f) && AllForbid(machine, *v.a.p->mesh) == 513,
                           "they go in, and the camera goes back behind them in that time");
                }
            {
                Visitor v = visitor({ u"DoorFrontBegin", u"DoorFrontPeek" });
                ask(*v.a.p, visits(v, u"SHGame.PawnActionOpen")), phase(v) = 2;
                in(*v.ways.plays[0], u"AnimSeq") = nullptr;
                const bool taken = goes(v, visits(v, u"SHGame.PawnActionOpen"));
                Expect(taken && phase(v) == 0 && AllForbid(machine, *v.a.p->mesh) == 0, "without an animation for that they are there at once");
            }

            // Or closes it again
            for (const bool seen : { true, false })
            {
                Visitor v = looks();
                Person& p = *v.a.p;
                goes(v, peeks(0.5f)), waits_for(v, 0.1f);
                ScriptObject &gap = *v.ways.plays[kFrontPeek], &action = visits(v, u"SHGame.PawnActionClose"), &before = *doing(v);
                count(before, u"m_Status") = 2, real(*v.usual, u"Weight") = real(*v.through, u"Weight") = 0.9f, real(*p.still, u"CurrentTime") = 0.5f, yes(*p.still, u"bLooping") = yes(*p.still, u"bPlaying") = true, more(*p.stands, u"SubTreeInfos").Get<float>(u"BlendTime") = 0.3f;
                if (!seen)
                    in(*v.state, u"PreviousCameraMode") = nullptr;
                const bool taken = goes(v, action);
                Expect(taken && phase(v) == 3 && doing(v) == &action && status(before) == ActionStatus::Done && status(action) == ActionStatus::Busy && real(gap, u"CurrentTime") == 0 && !yes(gap, u"bPlaying") && !yes(*v.door, u"IsPeeking") && AllForbid(machine, *p.mesh) == 513, "they close it again");
                Expect(seen ? shown(p) == p.still && Near(top(*p.body).Get<float>(u"BlendTime"), 0.5f) && real(*p.still, u"CurrentTime") == 0.5f && in(*v.camera, u"ActiveCameraMode") == v.usual && real(*v.camera, u"DistanceInterpTime") == 0 && Near(at(*v.camera, u"CameraBlendList", list(*v.camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go"), 0.5f)
                            : shown(p) == &gap && in(*v.camera, u"ActiveCameraMode") == v.through && real(*v.camera, u"DistanceInterpTime") == 5,
                       "and stand while the camera goes back");
                waits_for(v, 0.1f);
                const bool still = phase(v) == 3;
                real(*in(*v.camera, u"ActiveCameraMode"), u"Weight") = 1, waits_for(v, 0.1f);
                const bool done = still && phase(v) == 0;
                real(*in(*v.camera, u"ActiveCameraMode"), u"Weight") = 0, phase(v) = 3, in(*v.camera, u"ActiveCameraMode") = nullptr, waits_for(v, 0.1f);
                const bool no_mode = phase(v) == 0;
                phase(v) = 3, in(*p.mind, u"PlayerCamera") = nullptr, waits_for(v, 0.1f);
                Expect(done && no_mode && phase(v) == 0, "which ends it");
            }

            // Everything else
            {
                bool others = true, forbids = true;
                for (const uint8_t in_phase : { 0, 1, 3, 4, 5 })
                    for (const char16_t* cls : { u"SHGame.PawnActionOpen", u"SHGame.PawnActionClose", u"SHGame.PawnActionPeek", u"SHGame.PawnActionDamage" })
                    {
                        Visitor v = looks();
                        ScriptObject *const before = doing(v), &action = std::u16string_view(cls).ends_with(u"Peek") ? peeks(1) : std::u16string_view(cls).ends_with(u"Damage") ? make(cls) : visits(v, cls);
                        phase(v) = in_phase;
                        others = others && goes(v, action) && status(action) == ActionStatus::Done && doing(v) == before && phase(v) == in_phase && !yes(*v.state, u"bUpdatePeeking");
                        forbids = forbids && Persons::DoorForbids(machine, *v.state) == (in_phase == 0 ? 0u : in_phase == 3 || in_phase == 5 ? 513u : 512u);
                    }
                Visitor v = looks();
                ScriptObject &harm = make(u"SHGame.PawnActionDamage"), &walks = make(u"SHGame.PawnActionSetLocomotionStyle"), &moves = make(u"SHGame.PawnActionMove");
                in(walks, u"Style") = kind(u"SHGame.LocomotionStyleStrafe");
                const bool hit = goes(v, harm) && status(harm) == ActionStatus::Done && phase(v) == 2, walk = goes(v, walks) && status(walks) == ActionStatus::Done && in(*v.a.p->mesh, u"WantedLocomotionStyle") == kind(u"SHGame.LocomotionStyleStrafe"), waits = !goes(v, moves) && status(moves) == ActionStatus::New;
                ScriptObject* const mesh = in(*v.a.p->body, u"SkelComponent");
                in(*v.a.p->body, u"SkelComponent") = nullptr, count(walks, u"m_Status") = 0;
                const bool nobody = !goes(v, walks) && status(walks) == ActionStatus::New;
                in(*v.a.p->body, u"SkelComponent") = mesh;
                Expect(others && forbids && hit && walk && waits && nobody && fails([&] { Persons::DoorTakes(machine, v.a.p->state, *v.state, nullptr); }, "asked to do nothing"), "nothing hurts them there, and what comes at the wrong time counts as done");
                doing(v) = nullptr;
                Expect(fails([&] { goes(v, peeks(1)); }, "for no reason"), "somebody who looks through has a reason");
                Visitor bare = looks();
                in(*bare.state, u"Door") = nullptr, in(*bare.state, u"DoorTreeNode") = bare.ways.node;
                const bool opens = goes(bare, visits(bare, u"SHGame.PawnActionOpen")) && phase(bare) == 5;
                phase(bare) = 2;
                Expect(opens && goes(bare, visits(bare, u"SHGame.PawnActionClose")) && phase(bare) == 3, "they do not need the door for that");
            }
            {
                Visitor v = looks();
                Person& p = *v.a.p;
                ScriptObject& action = visits(v, u"SHGame.PawnActionOpen");
                goes(v, action), put(*p.mesh, u"IgnoreBlockingActors", p.info), put(*p.mesh, u"IgnoreBlockingActors", v.door), byte(*p.mesh, u"RootMotionMode") = byte(*p.mesh, u"RootMotionRotationMode") = 9;
                vector(*p.person, u"Location") = { -50, 0, 42.19f };
                leaves(v);
                Expect(status(action) == ActionStatus::Done && byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && !yes(*v.camera, u"bCameraStateFrozen") && real(*v.camera, u"DistanceInterpTime") == 0.3f && byte(*p.person, u"Physics") == 2 && yes(*p.person, u"bCollideWorld") &&
                           ignores(v) == 1 && !in(*v.state, u"Door") && plays(*p.arms, v.hands, 0, 0) && Near(place_of(v), { -50, 0, 42.19f }),
                       "all is as it was, and they stand where they are");
                in(*p.mind, u"PlayerCamera") = nullptr, doing(v) = nullptr, leaves(v);
                Expect(ignores(v) == 1 && real(*v.camera, u"DistanceInterpTime") == 0.3f, "also without a door, an action and a camera");
            }
            {
                Visitor v = visitor();
                ScriptObject &hands = *(in(*v.a.p->person, u"m_InventoryController") = &make(u"SHGame.Hands")), &rifle = make(u"SHGame.SHInventory_Weapon");
                more(hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &rifle, Inside(machine, *(in(rifle, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec")), u"m_20Animation").Get<uint8_t>(u"m_UseIK") = 2;
                yes(*v.a.p->mesh, u"bIsLeftHandIK") = true, ask(*v.a.p, visits(v, u"SHGame.PawnActionOpen"));
                const bool free_hand = !yes(*v.a.p->mesh, u"bIsLeftHandIK");
                phase(v) = 0, leaves(v);
                Expect(free_hand && yes(*v.a.p->mesh, u"bIsLeftHandIK"), "the left hand lets go of a weapon for that, and takes it again");
            }

            // Where there is room for them
            {
                const auto room = [&](const Vector& at_first, bool step_up, float thick, bool own = false) {
                    Visitor v = looks();
                    Person& p = *v.a.p;
                    ScriptObject& box = thing(p, u"Engine.Actor", { -200, 0, thick }, 30, thick);
                    yes(box, u"bCanStepUpOn") = step_up, yes(box, u"bWorldGeometry") = true;
                    if (own)
                        put(*p.mesh, u"IgnoreBlockingActors", &box), yes(box, u"bBlockActors") = false;
                    vector(*p.person, u"Location") = at_first, vector(*v.state, u"SafeLocation") = { 7, 8, 9 };
                    AttachComponent(machine, p.state, *in(*p.person, u"CylinderComponent"), p.person, ActorToWorld(machine, *p.person));
                    leaves(v);
                    return place_of(v);
                };
                const Vector up = room({ -200, 0, 42.19f }, true, 10), aside = room({ -200, 0, 42.19f }, false, 10), high = room({ -200, 0, 42.19f }, true, 25), free_place = room({ -100, 0, 42.19f }, false, 10), beside = room({ -200, 0, 42.19f }, false, 10, true);
                Expect(up.x == -200 && up.y == 0 && up.z > 60 && up.z < 61, "on something low they are put on top of it");
                Expect(Near(free_place, { -100, 0, 42.19f }) && Near(beside, { -200, 0, 42.19f }), "with nothing in the way they stay");
                Expect(Near(aside, { -200, 0, 62.08f }, 0.01f) && !Near(up, aside, 1), "if nobody can stand on it they find a place close by");
                Expect(Near(high, { 7, 8, 9 }), "and where there is none they go back to where they were safe");
                Expect(Near(room({ -200, 0, 900 }, false, 900), { -200, 0, 900 }), "deep inside of something they stay");
            }
        }

        ScriptObject* first_of(const ScriptArray& a) { return reinterpret_cast<ScriptObject**>(a.data)[0]; }
        static constexpr const char16_t* kHoldWays[] = { u"Grab", u"GrabBiteProgress", u"GrabBiteSuccess", u"GrabBiteFail" };
        enum : int32_t { kGrab, kProgress, kSuccess, kFail };

        // One of two who hold each other. The animation of the progress is a list of three; all others last a second.
        struct Holder
        {
            Actor a;
            Branch ways;
            ScriptObject *state = nullptr, *pushes = nullptr, *camera = nullptr, *usual = nullptr, *contest = nullptr;
        };

        auto holder(bool player)
        {
            Holder h{ able(u"SHGame.AnimStateCloseCombat", u"SHGame.PawnActionStartCloseCombat"), {} };
            Person& p = *h.a.p;
            h.state = h.a.body, h.ways = grow(p, *p.body, u"CloseCombat", { kHoldWays[0], kHoldWays[1], kHoldWays[2], kHoldWays[3] });
            h.pushes = &node(p, u"Engine.AnimNodeBlendList");
            ResizeArray(ElementOf(machine, *h.pushes, u"TargetWeight"), list(*h.pushes, u"TargetWeight"), 3);
            for (int i = 0; i < 3; i++)
                more(*h.pushes, u"Children").Get<ScriptObject*>(u"Anim") = i ? &animation(p, 1) : h.ways.plays[kProgress], put(i ? *at(*h.pushes, u"Children", i).Get<ScriptObject*>(u"Anim") : *h.ways.plays[kProgress], u"ParentNodes", h.pushes);
            at(*h.ways.node, u"Children", kProgress).Get<ScriptObject*>(u"Anim") = h.pushes, put(*h.pushes, u"ParentNodes", h.ways.node), count(*h.pushes, u"ActiveChildIndex") = 2;
            for (size_t i = 0; i < 4; i++)
                named(*h.ways.plays[i], u"AnimSeqName") = name(((player ? u"own " : u"their ") + std::u16string(kHoldWays[i])).c_str());
            if (player)
            {
                h.camera = in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"), h.usual = &make(u"SHGame.CameraModeMove"), h.contest = &make(u"SHGame.CameraModeContest");
                for (ScriptObject* mode : { h.usual, h.contest })
                    in(*mode, u"Class") = kind(mode == h.usual ? u"SHGame.CameraModeMove" : u"SHGame.CameraModeContest"), in(*mode, u"Camera") = h.camera, put(*h.camera, u"CameraModes", mode);
                in(*h.camera, u"ActiveCameraMode") = h.usual, Field<Rotator>(machine, *h.usual, u"Rotation") = { 100, 200, 300 }, yes(*h.contest, u"bEnableContestCamera") = true;
                Field<Matrix>(machine, *h.camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin({}, {});
            }
            else
                in(*p.person, u"Controller") = nullptr, in(*p.person, u"m_ContestCameraMode") = kind(u"SHGame.CameraModeContest"), vector(*p.person, u"Location") = { 40, -20, 52.19f }, real(*in(*p.person, u"CylinderComponent"), u"CollisionHeight") = 50, Field<Rotator>(machine, *p.person, u"Rotation") = { 0, 8192, 0 };
            return h;
        }

        auto against(Holder& one) -> ScriptObject&
        {
            ScriptObject& action = make(u"SHGame.PawnActionStartCloseCombat");
            in(action, u"m_Enemy") = one.a.p->person;
            return action;
        }

        auto stage_of(Holder& h) { return byte(*h.state, u"InternalState"); }
        auto done(Holder& h) -> bool& { return yes(*h.state, u"bTransitionFinished"); }
        auto hears(Holder& h, int32_t which) { Persons::CloseCombatHearsOfEnd(machine, h.a.p->state, *h.state, *h.a.p->body, *h.ways.node, *h.ways.plays[size_t(which)]); }
        auto passes_by(Holder& h, float seconds) { Persons::TickCloseCombat(machine, h.a.p->state, *h.state, seconds); }
        auto told(Holder& h, ScriptObject& action) { return Persons::CloseCombatTakes(machine, h.a.p->state, *h.state, &action); }
        auto busy_with(Holder& h) -> ScriptObject*& { return in(*h.a.p->body, u"m_ActiveAction"); }
        auto child_now_of(Holder& h) { return count(*h.ways.node, u"ActiveChildIndex"); }
        auto roots(Holder& h) { return byte(*h.a.p->mesh, u"RootMotionMode") * 10 + byte(*h.a.p->mesh, u"RootMotionRotationMode"); }
        auto rate_of(Holder& h, int32_t which) -> float& { return real(*h.ways.plays[size_t(which)], u"Rate"); }

        struct Fight
        {
            Holder own, other;
            ScriptObject* action;
        };

        auto fight(float slow = 0) // the player is held; the other one stands to the side of them
        {
            Fight f{ holder(true), holder(false), nullptr };
            for (Holder* h : { &f.own, &f.other })
                for (int32_t i = 0; i < 4; i++)
                {
                    rate_of(*h, i) = 7;
                    if (slow > 0 && i == kGrab)
                        at(*h->ways.node, u"SubTreeInfos", i).Get<float>(u"BlendTime") = slow;
                }
            f.action = &against(f.other), byte(*f.own.a.p->person, u"Physics") = byte(*f.other.a.p->person, u"Physics") = 2, yes(*f.own.a.p->mesh, u"bIsLooking") = true;
            ask(*f.own.a.p, *f.action);
            return f;
        }

        auto pushing() // both hold each other, and the player does something against it
        {
            Fight f = fight();
            passes_by(f.own, 1), hears(f.own, kGrab), passes_by(f.own, 0.1f);
            return f;
        }

        // How it ends
        auto stopped(uint8_t how, uint8_t end = 0)
        {
            Fight f = pushing();
            ScriptObject& stop = make(u"SHGame.PawnActionStopCloseCombat");
            byte(stop, u"Status") = how, byte(stop, u"CloseCombatEnd") = end, in(*f.own.camera, u"PreviousCameraMode") = f.own.usual, Field<Rotator>(machine, *f.own.usual, u"Rotation") = {};
            told(f.own, stop), f.action = &stop;
            return f;
        }

        void CloseCombat()
        {
            real(*machine.DefaultObject(kind(u"SHGame.CameraModeContest")), u"CameraAnimRate") = 2;
            {
                Fight f = fight();
                Person &own = *f.own.a.p, &other = *f.other.a.p;
                Expect(on_way(*own.body) == f.own.state && stage_of(f.own) == 1 && !done(f.own) && !yes(*f.own.state, u"bIsAttacker") && in(*f.own.state, u"OtherPawn") == other.person && status(*f.action) == ActionStatus::Busy, "somebody is grabbed");
                Expect(roots(f.own) == 31 && roots(f.other) == 31 && !yes(*own.mesh, u"bIsLooking") && byte(*own.person, u"Physics") == 1 && byte(*other.person, u"Physics") == 1 && Persons::ClassObject(machine, own.mesh->type->id), "both stand on the ground, and their animations move them");
                Expect(list(*own.mesh, u"IgnoreBlockingActors").count == 1 && first_of(list(*own.mesh, u"IgnoreBlockingActors")) == other.person && list(*own.mesh, u"MeshesToTick").count == 1 && first_of(list(*own.mesh, u"MeshesToTick")) == other.mesh && yes(*other.mesh, u"bStopAnimate") &&
                           yes(*other.mesh, u"bTickedFromOtherMeshComp") && !yes(*own.mesh, u"bStopAnimate"),
                       "they are not in each other's way, and the player's frame is that of both");
                bool same = true;
                for (int32_t i = 0; i < 4; i++)
                    same &= named(*f.own.ways.plays[size_t(i)], u"AnimSeqName") == name((u"their " + std::u16string(kHoldWays[i])).c_str()) && named(*f.own.ways.plays[size_t(i)], u"AnimSeqName") == named(*f.other.ways.plays[size_t(i)], u"AnimSeqName");
                Expect(same, "both use the animations of the one who attacks");
                Expect(child_now_of(f.own) == kGrab && child_now_of(f.other) == kGrab && rate_of(f.own, kGrab) == 1 && rate_of(f.other, kGrab) == 1 && rate_of(f.own, kFail) == 7 && plays(*own.body, f.own.ways, kGrab, 0.2f) && plays(*other.body, f.other.ways, kGrab, 0.2f), "from its beginning, at the usual speed");
                Expect(in(*f.own.camera, u"ActiveCameraMode") == f.own.contest && Field<Rotator>(machine, *f.own.state, u"PrevCameraModeRotation") == Rotator{ 100, 200, 300 } && Near(real(*f.own.state, u"InterpTime"), 0.2f), "the camera shows it, and remembers how it looked");
                // They come together
                passes_by(f.own, 0.05f);
                Expect(Near(vector(*other.person, u"Location"), { 30, -15, 52.19f }) && Near(real(*f.own.state, u"InterpTime"), 0.15f) && Field<Rotator>(machine, *other.person, u"Rotation").yaw == 6144, "a quarter of the time brings them a quarter closer");
                passes_by(f.own, 0.15f);
                Expect(Near(vector(*other.person, u"Location"), { 0, 0, 52.19f }) && Field<Rotator>(machine, *other.person, u"Rotation") == Rotator{}, "then both are at the same place, on the same ground");
                byte(*own.mesh, u"RootMotionMode") = byte(*other.mesh, u"RootMotionRotationMode") = 0, byte(*own.person, u"Physics") = byte(*other.person, u"Physics") = 2, vector(*other.person, u"Location") = { 5, 5, 5 };
                Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
                Expect(Near(vector(*other.person, u"Location"), { 5, 5, 5 }), "nothing else puts them there yet");
                passes_by(f.own, 0.15f);
                Expect(roots(f.own) == 31 && roots(f.other) == 31 && byte(*own.person, u"Physics") == 1 && byte(*other.person, u"Physics") == 1, "all of it stays as it was at the beginning");
                // The first animation is over
                hears(f.own, kFail);
                const bool early = done(f.own);
                done(f.own) = false, busy_with(f.own) = f.action, count(*f.action, u"m_Status") = 2;
                Persons::CloseCombatHearsOfEnd(machine, own.state, *f.own.state, *own.arms, *f.own.ways.node, *f.own.ways.plays[kGrab]);
                Persons::CloseCombatHearsOfEnd(machine, own.state, *f.own.state, *own.body, *own.stands, *own.still);
                Expect(early && stage_of(f.own) == 1 && status(*f.action) == ActionStatus::Busy, "other animations are not meant");
                hears(f.own, kGrab);
                Expect(stage_of(f.own) == 2 && status(*f.action) == ActionStatus::Done && !done(f.own), "they hold each other");
                hears(f.own, kSuccess - 2);
                Expect(stage_of(f.own) == 2, "only once");
                passes_by(f.own, 0.1f);
                Expect(stage_of(f.own) == 3 && child_now_of(f.own) == kProgress && child_now_of(f.other) == kProgress && count(*f.own.pushes, u"ActiveChildIndex") == 0 && count(*f.other.pushes, u"ActiveChildIndex") == 0 && rate_of(f.own, kProgress) == 1 && rate_of(f.other, kProgress) == 1 && Near(real(*f.own.pushes, u"BlendTimeToGo"), 0.2f), "and the player pushes");
                vector(*other.person, u"Location") = { 5, 5, 5 }, vector(*own.person, u"Location") = { 1, 2, 42 };
                passes_by(f.own, 0.1f);
                const bool stays = Near(vector(*other.person, u"Location"), { 5, 5, 5 });
                Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
                Expect(stays && Near(vector(*other.person, u"Location"), { 1, 2, 52 }), "now the other one is put to the player before the mesh moves");
                in(*own.person, u"CylinderComponent") = nullptr, vector(*own.person, u"Location").z = 7;
                Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
                const float without = vector(*other.person, u"Location").z;
                in(*other.person, u"CylinderComponent") = nullptr;
                Persons::PlaceByCloseCombat(machine, own.state, *f.own.state);
                Expect(Near(without, 57) && Near(vector(*other.person, u"Location").z, 7), "a body without a shape has no height");
            }
            {
                Fight f = fight(0.5f);
                Expect(Near(real(*f.own.state, u"InterpTime"), 0.5f), "how long they need is how long the animation needs");
                in(*f.other.a.p->person, u"CylinderComponent") = nullptr, passes_by(f.own, 1);
                Expect(Near(vector(*f.other.a.p->person, u"Location"), { 40, -20, 52.19f }), "nobody without a shape is put anywhere");
                Fight g = fight();
                in(*g.own.state, u"OtherPawn") = nullptr, byte(*g.own.a.p->person, u"Physics") = 2, passes_by(g.own, 1);
                Persons::PlaceByCloseCombat(machine, g.own.a.p->state, *g.own.state);
                Expect(byte(*g.own.a.p->person, u"Physics") == 2, "and nothing happens with nobody");
            }

            // The one who attacks only waits
            {
                Holder one = holder(false), player = holder(true);
                ScriptObject& action = against(player);
                ask(*one.a.p, action);
                Expect(yes(*one.state, u"bIsAttacker") && stage_of(one) == 0 && !done(one) && status(action) == ActionStatus::Done && roots(one) == 31 && list(*one.a.p->mesh, u"MeshesToTick").count == 0 && list(*one.a.p->mesh, u"IgnoreBlockingActors").count == 1 && child_now_of(one) == -1, "the attacker has nothing to do");
                byte(*one.a.p->person, u"Physics") = 2, byte(*one.state, u"InternalState") = 3, passes_by(one, 1), Persons::PlaceByCloseCombat(machine, one.a.p->state, *one.state);
                Expect(byte(*one.a.p->person, u"Physics") == 2 && Near(vector(*player.a.p->person, u"Location"), { 0, 0, 42.19f }), "and leads nobody");
                byte(*one.state, u"InternalState") = 1, hears(one, kGrab);
                Expect(stage_of(one) == 1, "nor does the end of an animation matter");
                ScriptObject &push = make(u"SHGame.PawnActionSetProgress"), &harm = make(u"SHGame.PawnActionDamage"), &stop = make(u"SHGame.PawnActionStopCloseCombat"), &late = make(u"SHGame.PawnActionDamage");
                byte(*one.state, u"InternalState") = 3, rate_of(one, kProgress) = 7;
                Expect(told(one, push) && status(push) == ActionStatus::Done && rate_of(one, kProgress) == 7 && told(one, harm) && status(harm) == ActionStatus::Done && !done(one), "blows do nothing meanwhile");
                Expect(told(one, stop) && busy_with(one) == &stop && status(stop) == ActionStatus::Busy && stage_of(one) == 4 && child_now_of(one) == -1, "it ends for both");
                Expect(!told(one, late) && done(one) && status(late) == ActionStatus::New, "then a blow is one again");
                done(one) = false, hears(one, kSuccess);
                Expect(done(one) && status(stop) == ActionStatus::Done && list(*one.a.p->person, u"m_NewActions").count == 0, "the attacker survives");
                put(*one.a.p->mesh, u"MeshesToTick", player.a.p->mesh), yes(*player.a.p->mesh, u"bStopAnimate") = true, Persons::LeaveCloseCombat(machine, one.a.p->state, *one.state);
                Expect(!in(*one.state, u"OtherPawn") && list(*one.a.p->mesh, u"IgnoreBlockingActors").count == 0 && yes(*player.a.p->mesh, u"bStopAnimate"), "and lets go");
            }

            // What the player does
            {
                Fight f = pushing();
                ScriptObject &push = make(u"SHGame.PawnActionSetProgress"), &again = make(u"SHGame.PawnActionSetProgress"), &harm = make(u"SHGame.PawnActionDamage"), &weapon = make(u"SHGame.PawnActionWeaponChanged"), &gesture_now = make(u"SHGame.PawnActionGesture");
                real(push, u"m_Progress") = 0.5f, count(push, u"m_Phase") = 1;
                Expect(told(f.own, push) && status(push) == ActionStatus::Done && rate_of(f.own, kProgress) == 0.5f && rate_of(f.other, kProgress) == 0.5f && count(*f.own.pushes, u"ActiveChildIndex") == 1 && count(*f.other.pushes, u"ActiveChildIndex") == 1 && real(*f.own.contest, u"CameraAnimRate") == 1 && stage_of(f.own) == 3, "the harder they push the faster it goes");
                real(*f.own.pushes, u"BlendTimeToGo") = 0.07f, real(again, u"m_Progress") = 0.25f, count(again, u"m_Phase") = 1, in(*f.own.camera, u"ActiveCameraMode") = f.own.usual;
                Expect(told(f.own, again) && Near(real(*f.own.pushes, u"BlendTimeToGo"), 0.07f) && rate_of(f.own, kProgress) == 0.25f && real(*f.own.contest, u"CameraAnimRate") == 1, "the same phase does not begin again");
                Expect(told(f.own, harm) && status(harm) == ActionStatus::Done && !done(f.own) && !told(f.own, weapon) && status(weapon) == ActionStatus::New && told(f.own, gesture_now) && status(gesture_now) == ActionStatus::Failed, "nothing else is possible meanwhile, but another weapon");
                Fight g = fight();
                ScriptObject& early = make(u"SHGame.PawnActionSetProgress");
                real(early, u"m_Progress") = 0.5f;
                Expect(told(g.own, early) && status(early) == ActionStatus::Done && rate_of(g.own, kProgress) == 7, "it is too early at first");
                Expect(fails([&] { Persons::CloseCombatTakes(machine, g.own.a.p->state, *g.own.state, nullptr); }, "is asked to do nothing"), "nothing is no action");
            }
            {
                Fight f = stopped(1);
                Person &own = *f.own.a.p, &other = *f.other.a.p;
                Expect(stage_of(f.own) == 4 && busy_with(f.own) == f.action && status(*f.action) == ActionStatus::Busy && child_now_of(f.own) == kFail && child_now_of(f.other) == kFail && rate_of(f.own, kFail) == 1 && rate_of(f.other, kFail) == 1 && rate_of(f.own, kSuccess) == 7, "the player gets free");
                Expect(in(*f.own.camera, u"ActiveCameraMode") == f.own.usual && Field<Rotator>(machine, *f.own.usual, u"Rotation").yaw == 200 && Near(at(*f.own.camera, u"CameraBlendList", list(*f.own.camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go"), 0.3f), "the camera looks as it did before");
                put(*other.mesh, u"IgnoreBlockingActors", own.person), put(*other.mesh, u"IgnoreBlockingActors", own.info);
                hears(f.own, kFail);
                Expect(done(f.own) && status(*f.action) == ActionStatus::Done && list(*own.mesh, u"IgnoreBlockingActors").count == 0 && list(*other.mesh, u"IgnoreBlockingActors").count == 1 && list(*own.person, u"m_NewActions").count == 0, "and both are in each other's way again");
                put(*own.mesh, u"IgnoreBlockingActors", other.person), busy_with(f.own) = f.action, count(*f.action, u"m_Status") = 2;
                Persons::LeaveCloseCombat(machine, own.state, *f.own.state);
                Expect(!in(*f.own.state, u"OtherPawn") && list(*own.mesh, u"MeshesToTick").count == 0 && list(*own.mesh, u"IgnoreBlockingActors").count == 0 && !yes(*other.mesh, u"bStopAnimate") && !yes(*other.mesh, u"bTickedFromOtherMeshComp") && status(*f.action) == ActionStatus::Done, "each has a frame of their own");
                yes(*other.mesh, u"bStopAnimate") = true, in(*f.own.state, u"OtherPawn") = other.person, Persons::LeaveCloseCombat(machine, own.state, *f.own.state);
                Expect(yes(*other.mesh, u"bStopAnimate"), "which is not changed twice");
                in(*f.own.state, u"OtherPawn") = nullptr;
                Expect(fails([&] { hears(f.own, kFail); }, "a fight with nobody"), "nobody gets free of nobody");
            }
            {
                Fight f = stopped(0);
                Person& own = *f.own.a.p;
                count(*own.person, u"HealthMax") = 77, vector(*own.person, u"Location") = { 3, 2, 1 };
                const bool lost = child_now_of(f.own) == kSuccess && child_now_of(f.other) == kSuccess;
                hears(f.own, kSuccess);
                ScriptObject* const death = list(*own.person, u"m_NewActions").count == 1 ? first_of(list(*own.person, u"m_NewActions")) : nullptr;
                const bool dies = death && yes(*death, u"bKill") && in(*death, u"Outer") == own.person && about(*death).Get<ScriptObject*>(u"m_Instigator") == own.person && about(*death).Get<int32_t>(u"m_Damage") == 77 && Near(about(*death).Get<Vector>(u"m_Location"), { 3, 2, 1 });
                Expect(lost && dies && done(f.own) && status(*f.action) == ActionStatus::Done, "or does not, and dies of it");
                Fight g = stopped(0, 1);
                Person& thrown = *g.own.a.p;
                with_bones(thrown), solid(thrown).SetGravity({}), Field<Rotator>(machine, *g.own.camera, u"Rotation") = { 0, 16384, 0 };
                vector(*g.action, u"CloseCombatEndImpulse") = { 100, 200, 300 };
                hears(g.own, kSuccess);
                const Vector v = solid(thrown).VelocityOf(body(thrown, 0));
                Expect(free(thrown) && byte(*thrown.person, u"Physics") == 10 && list(*thrown.person, u"m_NewActions").count == 1 && v.y > 0 && Near(v.x / v.y, -2, 0.01f) && Near(v.z / v.y, 3, 0.01f), "or is thrown away, as the player sees it");
                Fight unseen = stopped(0, 1);
                Person& other = *unseen.own.a.p;
                with_bones(other), solid(other).SetGravity({}), in(*other.person, u"Controller") = nullptr, vector(*unseen.action, u"CloseCombatEndImpulse") = { 100, 0, 0 };
                hears(unseen.own, kSuccess);
                Expect(solid(other).VelocityOf(body(other, 0)).x > 0 && Near(solid(other).VelocityOf(body(other, 0)).y, 0), "or as it is");
            }
            {
                Fight f = pushing();
                ScriptObject& stop = make(u"SHGame.PawnActionStopCloseCombat");
                in(*f.own.camera, u"ActiveCameraMode") = f.own.usual, Field<Rotator>(machine, *f.own.usual, u"Rotation") = {}, in(*f.own.camera, u"PreviousCameraMode") = f.own.usual, told(f.own, stop);
                const bool stays = Field<Rotator>(machine, *f.own.usual, u"Rotation") == Rotator{};
                Fight g = pushing();
                in(*g.own.camera, u"PreviousCameraMode") = nullptr, told(g.own, make(u"SHGame.PawnActionStopCloseCombat"));
                Expect(stays && in(*g.own.camera, u"ActiveCameraMode") == g.own.contest, "a camera that shows something else is left alone, as is one that showed nothing before");
            }

            // Without all that it needs
            {
                const auto begins = [&](const std::function<void(Fight&)>& with) {
                    Fight f{ holder(true), holder(false), nullptr };
                    f.action = &against(f.other), with(f), ask(*f.own.a.p, *f.action);
                    return f;
                };
                const Rotator none = Field<Rotator>(machine, *begins([&](Fight& f) { yes(*f.own.contest, u"bEnableContestCamera") = false; }).own.state, u"PrevCameraModeRotation");
                Fight plain = begins([&](Fight& f) { in(*f.other.a.p->person, u"m_ContestCameraMode") = nullptr; }), unseen = begins([&](Fight& f) { in(*f.own.a.p->mind, u"PlayerCamera") = nullptr; }), first = begins([&](Fight& f) { in(*f.own.camera, u"ActiveCameraMode") = nullptr; });
                Expect(none == Rotator{} && in(*plain.own.camera, u"ActiveCameraMode") == plain.own.usual && stage_of(plain.own) == 1 && stage_of(unseen.own) == 1 && in(*first.own.camera, u"ActiveCameraMode") == first.own.contest && Field<Rotator>(machine, *first.own.state, u"PrevCameraModeRotation") == Rotator{}, "not every fight is seen in its own way");
                Expect(fails([&] { begins([&](Fight& f) { in(*f.other.a.p->person, u"m_ContestCameraMode") = kind(u"SHGame.CameraModeMove"); }); }, "in an unusual way"), "another kind of view is refused");
                Expect(fails([&] { begins([&](Fight& f) { in(*f.action, u"m_Enemy") = nullptr; }); }, "a fight with nobody") && fails([&] { begins([&](Fight& f) { in(*f.other.a.p->person, u"Mesh") = nullptr; }); }, "a fight with nobody") &&
                           fails([&] { begins([&](Fight& f) { named(*f.other.ways.node, u"NodeName") = {}; }); }, "without animations") && fails([&] { begins([&](Fight& f) { named(*f.own.ways.node, u"NodeName") = {}; }); }, "without animations"),
                       "it needs two, and animations for both");
                Holder h = holder(true);
                Expect(fails([&] { Persons::EnterCloseCombat(machine, h.a.p->state, *h.state); }, "for no reason"), "and a reason");
                done(h) = false, yes(*h.state, u"bIsAttacker") = true, busy_with(h) = &against(h), in(*h.a.p->mesh, u"Owner") = nullptr;
                Persons::EnterCloseCombat(machine, h.a.p->state, *h.state);
                Expect(done(h) && !yes(*h.state, u"bIsAttacker") && stage_of(h) == 0, "a mesh of nobody is over at once");
                Fight seen = fight();
                Expect(at(*seen.own.camera, u"CameraBlendList", list(*seen.own.camera, u"CameraBlendList").count - 1).Get<float>(u"BlendTime2Go") == 0, "the view of a fight comes at once");
                Fight again = pushing();
                ScriptObject &before = make(u"SHGame.PawnActionStartCloseCombat"), &stop = make(u"SHGame.PawnActionStopCloseCombat");
                busy_with(again.own) = &before, count(before, u"m_Status") = 2, told(again.own, stop);
                Expect(status(before) == ActionStatus::Done && busy_with(again.own) == &stop, "the end of a fight is the end of what began it");
            }
        }

        struct Walker
        {
            Actor a;
            ScriptObject *state = nullptr, *action = nullptr;
        };

        auto walker(float to, const char16_t* style = u"SHGame.LocomotionStyleStrafe")
        {
            Walker w{ able(u"SHGame.AnimStateLocomotionStyle", u"SHGame.PawnActionSetLocomotionStyle") };
            w.state = w.a.body, w.action = &make(u"SHGame.PawnActionSetLocomotionStyle"), in(*w.action, u"Style") = kind(style), in(*w.state, u"m_PrevState") = w.a.p->stand;
            vector(*w.a.p->person, u"BodyDirection") = towards(to);
            return w;
        }

        auto turn_in(Walker& w) { return Inside(machine, *w.state, u"LocoTurnInfo"); }
        auto kind_of_turn(Walker& w) -> uint8_t& { return turn_in(w).Get<uint8_t>(u"TurnState"); }
        auto is_over(Walker& w) -> bool& { return yes(*w.state, u"bTransitionFinished"); }
        auto starts(Walker& w) { in(*w.a.p->body, u"m_ActiveAction") = w.action, count(*w.action, u"m_Status") = 2, Persons::EnterLocomotionStyle(machine, w.a.p->state, *w.state); }
        auto goes_on_for(Walker& w, float seconds) { Persons::TickLocomotionStyle(machine, w.a.p->state, *w.state, seconds); }

        void OtherWalks()
        {
            {
                Walker w = walker(100);
                Person& p = *w.a.p;
                starts(w);
                Expect(!is_over(w) && kind_of_turn(w) == 2 && Near(turn_in(w).Get<float>(u"TurnTime2Go"), 100 * 0.3f / 180) && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1 && in(*p.mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleWalk"), "who will walk with the legs to the side turns to where the body points first");
                StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *p.stands, *p.still);
                Persons::LocomotionStyleHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *p.still);
                const bool waits = !is_over(w);
                Persons::LocomotionStyleHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *p.turns[4]);
                Expect(waits && is_over(w), "until that animation ends");
                is_over(w) = false, kind_of_turn(w) = 0, Persons::LocomotionStyleHearsOfEnd(machine, p.state, *w.state, *p.body, *p.stands, *p.turns[4]);
                Expect(!is_over(w), "which means nothing if nobody turns");
                Persons::LeaveLocomotionStyle(machine, p.state, *w.state);
                Expect(byte(*p.mesh, u"RootMotionMode") == 2 && byte(*p.mesh, u"RootMotionRotationMode") == 0 && status(*w.action) == ActionStatus::Done && in(*p.mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleStrafe"), "then they walk that way");
                in(*p.body, u"m_ActiveAction") = nullptr, in(*p.mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleWalk"), Persons::LeaveLocomotionStyle(machine, p.state, *w.state);
                Expect(in(*p.mesh, u"LocomotionStyle") == kind(u"SHGame.LocomotionStyleWalk"), "not without having been asked");
            }
            {
                Walker small = walker(20), moves = walker(20), straight = walker(0), back = walker(100, u"SHGame.LocomotionStyleBlock"), from_walk = walker(100), strafing = walker(100), nothing = walker(100), still = walker(100);
                starts(small), wish(*moves.a.p) = { 1, 0, 0 }, starts(moves), starts(straight), starts(back), in(*from_walk.state, u"m_PrevState") = from_walk.a.p->move, starts(from_walk);
                in(*strafing.a.p->mesh, u"LocomotionStyle") = kind(u"SHGame.LocomotionStyleStrafe"), starts(strafing), in(*nothing.action, u"Style") = nullptr, starts(nothing), named(*still.a.p->stands, u"NodeName") = {}, starts(still);
                Expect(!is_over(small) && kind_of_turn(small) == 5 && Near(turn_in(small).Get<float>(u"TurnTime2Go"), 20 * 0.3f / 180), "a small turn is made without an animation");
                Expect(is_over(moves) && kind_of_turn(moves) == 5 && is_over(straight) && kind_of_turn(straight) == 0 && is_over(back) && is_over(from_walk) && is_over(strafing) && is_over(nothing) && is_over(still), "and no turn is needed otherwise");
                goes_on_for(small, 0.01f);
                const bool on = !is_over(small);
                goes_on_for(small, 1);
                Expect(on && is_over(small) && Near(turn_of(*small.a.p->person, u"Rotation"), 20 * 65536 / 360.0f, 2), "it goes on until it is made");
                Walker nowhere = walker(100);
                in(*nowhere.state, u"m_PrevState") = nullptr;
                Expect(fails([&] { starts(nowhere); }, "from nowhere"), "it comes from somewhere");
            }

            // Without a turn: until standing is seen
            {
                const auto sees = [&](const char16_t* child, float weight, float to, const char16_t* style = u"SHGame.LocomotionStyleBlock", bool other = false) {
                    Walker w = walker(100, style);
                    Person& p = *w.a.p;
                    in(*p.body, u"m_ActiveAction") = w.action, kind_of_turn(w) = 0, is_over(w) = false;
                    other ? PlayOnBranch(machine, p.state, *p.moves, 0, 0.2f) : PlayOnBranch(machine, p.state, *p.stands, ChildNamed(machine, *p.stands, name(child)), 0.2f);
                    top(*p.body).Get<float>(u"BlendWeight") = weight, top(*p.body).Get<float>(u"TargetWeight") = to;
                    goes_on_for(w, 0.01f);
                    return std::tuple{ is_over(w), top(*p.body).Get<int32_t>(u"LinkIndex"), top(*p.body).Get<float>(u"BlendTime"), int32_t(kind_of_turn(w)) };
                };
                const auto partly = sees(u"Stand", 0.5f, 1), fully = sees(u"Stand", 1, 1), goes_away = sees(u"Stand", 1, 0), elsewhere = sees(u"Stand", 0.5f, 1, u"SHGame.LocomotionStyleBlock", true), turns_now = sees(u"Stand", 1, 1, u"SHGame.LocomotionStyleStrafe");
                Expect(!std::get<0>(partly) && std::get<0>(fully) && !std::get<0>(goes_away) && std::get<0>(elsewhere) && !std::get<0>(turns_now) && std::get<3>(turns_now) == 2, "it waits until they stand, and then turns if it has to");
                const auto turning_half = sees(u"Turn", 0.5f, 1), turned_whole = sees(u"Turn", 1, 1);
                Expect(!std::get<0>(turning_half) && std::get<1>(turning_half) == 1 && !std::get<0>(turned_whole) && std::get<1>(turned_whole) == 0 && Near(std::get<2>(turned_whole), 0.25f), "after a turn they stand first");
                Walker none = walker(100);
                is_over(none) = false, ResizeArray(ElementOf(machine, *none.a.p->body, u"ActiveChild"), list(*none.a.p->body, u"ActiveChild"), 0), goes_on_for(none, 0.01f);
                Walker nobody = walker(100);
                is_over(nobody) = false, in(*nobody.a.p->mesh, u"Owner") = nullptr, goes_on_for(nobody, 0.01f);
                Expect(is_over(none) && is_over(nobody), "nothing to see is over at once");
            }
            {
                const auto asked_for = [&](const char16_t* cls) {
                    Walker w = walker(100);
                    is_over(w) = false;
                    ScriptObject& action = make(cls);
                    const bool taken = Persons::LocomotionStyleTakes(machine, w.a.p->state, *w.state, &action);
                    return taken || status(action) != ActionStatus::New ? -1 : int(is_over(w));
                };
                Expect(asked_for(u"SHGame.PawnActionDamage") == 1 && asked_for(u"SHGame.PawnActionStartStun") == 1 && asked_for(u"SHGame.PawnActionStartCloseCombat") == 1 && asked_for(u"SHGame.PawnActionActionPointUse") == 1 && asked_for(u"SHGame.PawnActionMove") == 0, "a blow does not wait for it, all else does");
                Walker w = walker(100);
                Expect(fails([&] { Persons::LocomotionStyleTakes(machine, w.a.p->state, *w.state, nullptr); }, "is asked to do nothing"), "nothing is no action");
            }
        }

        // Shooting

        struct Shooter
        {
            Actor a;
            Branch fires;
            ScriptObject *state = nullptr, *action = nullptr;
            Person& p() const { return *a.p; }
        };
        auto shot(uint8_t type = 0) -> ScriptObject&
        {
            ScriptObject& a = make(u"SHGame.PawnActionAttackStandard");
            byte(a, u"m_Type") = type, vector(a, u"m_TargetPosition") = { 0, 300, 42.19f };
            return a;
        }
        auto shooter(bool aims, const char16_t* style = u"SHGame.LocomotionStyleWalk", bool player = true)
        {
            Shooter s{ able(u"SHGame.AnimStateFire", u"SHGame.PawnActionAttackStandard"), {} };
            Person& p = s.p();
            s.state = s.a.body, s.action = &shot(), s.fires = grow(p, *p.body, u"Fire", { u"Other", u"Fire", u"BlindFire", u"Reload" });
            named(*s.fires.plays[3], u"AnimSeqName") = name(u"exact"), in(*s.fires.plays[3], u"AnimSeq") = nullptr;
            ScriptObject &hands = *(in(*p.person, u"m_InventoryController") = &make(u"SHGame.Hands")), &rifle = make(u"SHGame.SHInventory_Weapon");
            more(hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &rifle, Inside(machine, *(in(rifle, u"m_WeaponSpec") = &make(u"SHGame.WeaponSpec")), u"m_20Animation").Get<uint8_t>(u"m_UseIK") = 2;
            in(*p.mesh, u"LocomotionStyle") = in(*p.mesh, u"WantedLocomotionStyle") = kind(style), yes(*p.mesh, u"bIsAiming") = aims, yes(*p.mesh, u"bIsLooking") = yes(*p.mesh, u"bIsLeftHandIK") = true;
            if (!player)
                in(*p.person, u"Controller") = nullptr;
            return s;
        }
        auto aimed(Shooter& s) -> float& { return at(*s.p().aims, u"Children", 0).Get<float>(u"Weight"); }
        auto begins(Shooter& s) { return ask(s.p(), *s.action); }
        auto passes(Shooter& s) { Persons::TickFire(machine, s.p().state, *s.state, 0.1f); }
        auto ended(Shooter& s, int32_t which) { Persons::FireHearsOfEnd(machine, s.p().state, *s.state, *s.p().body, *s.fires.node, *s.fires.plays[size_t(which)]); }
        auto style_of(Shooter& s) { return in(*s.p().mesh, u"LocomotionStyle"); }
        auto nothing_seen(Shooter& s) { ResizeArray(ElementOf(machine, *s.p().body, u"ActiveChild"), list(*s.p().body, u"ActiveChild"), 0); }
        auto fades(Shooter& s) { return top(*s.p().body).Get<float>(u"TargetWeight") == 0 && Near(top(*s.p().body).Get<float>(u"BlendTime"), 0.3f); }
        auto takes(Shooter& s, ScriptObject& action) { return Persons::FireTakes(machine, s.p().state, *s.state, &action); }
        auto forbids(Shooter& s) { return Persons::FireForbids(machine, *s.state); }

        void Shooting()
        {
            constexpr const char16_t *kWalk = u"SHGame.LocomotionStyleWalk", *kStrafe = u"SHGame.LocomotionStyleStrafe", *kBlind = u"SHGame.LocomotionStyleBlindFire";
            {
                Shooter s = shooter(true);
                Person& p = s.p();
                ScriptObject& state = *s.state;
                aimed(s) = 0.5f, in(state, u"OrigLocomotionStyle") = in(state, u"LocomotionStyleWhenFire") = kind(kWalk), byte(state, u"ShotStatus") = byte(state, u"ReloadStatus") = 2, yes(state, u"bUseLocalAimDirection") = true;
                begins(s);
                Expect(on_way(*p.body) == &state && !yes(state, u"bAttackFinished") && !in(state, u"OrigLocomotionStyle") && !in(state, u"LocomotionStyleWhenFire") && !byte(state, u"ShotStatus") && !byte(state, u"ReloadStatus") && !yes(state, u"bUseLocalAimDirection"), "a shot begins");
                Expect(yes(state, u"bReloadAvailable") && in(*s.fires.plays[3], u"AnimSeq") && !yes(*p.mesh, u"bIsLooking") && forbids(s) == 6208, "with an animation for the time after it");
                passes(s);
                Expect(Near(vector(*p.person, u"AimDirection"), { 0, 1, 0 }) && byte(state, u"ShotStatus") == 0 && !yes(*s.action, u"m_IsBeingProcessed"), "first the weapon is raised");
                aimed(s) = 1, passes(s);
                Expect(plays(*p.body, s.fires, 1, 0) && byte(state, u"ShotStatus") == 1 && yes(*s.action, u"m_IsBeingProcessed") && in(state, u"LocomotionStyleWhenFire") == kind(kWalk) && forbids(s) == 6728, "then it is fired");
                top(*p.body).Get<float>(u"BlendTime") = 7, passes(s);
                Expect(plays(*p.body, s.fires, 1, 7) && !yes(state, u"bAttackFinished"), "once");
                Persons::FireHearsOfEnd(machine, p.state, state, *p.arms, *s.fires.node, *s.fires.plays[1]), Persons::FireHearsOfEnd(machine, p.state, state, *p.body, *p.moves, *p.step);
                const bool others = byte(state, u"ShotStatus") == 1;
                ended(s, 1);
                Expect(others && byte(state, u"ShotStatus") == 2 && status(*s.action) == ActionStatus::Done && fades(s) && !byte(state, u"ReloadStatus") && style_of(s) == kind(kWalk) && !yes(state, u"bAttackFinished"), "its end is heard");
                passes(s);
                const bool fading = !yes(state, u"bAttackFinished");
                nothing_seen(s), passes(s);
                Expect(fading && yes(state, u"bAttackFinished") && forbids(s) == 4160, "and it is over when it is not seen any more");
                tick(p);
                Expect(now(p) == p.rest && yes(*p.mesh, u"bIsLooking"), "they look around again");
            }
            {
                Shooter s = shooter(true, kStrafe);
                aimed(s) = 1, vector(*s.p().person, u"AimDirection") = { 7, 7, 7 }, begins(s), passes(s);
                Expect(vector(*s.p().person, u"AimDirection").x == 7 && byte(*s.state, u"ShotStatus") == 1, "who goes sideways aims with the body");
                Shooter near_by = shooter(true), there = shooter(true), none = shooter(true);
                vector(*near_by.action, u"m_TargetPosition") = { 0, 0, 43.19f }, vector(*there.action, u"m_TargetPosition") = vector(*there.p().person, u"Location");
                begins(near_by), begins(there), begins(none), passes(near_by), passes(there);
                Expect(Near(vector(*near_by.p().person, u"AimDirection"), { 0, 0, 1 }, 0.001f) && vector(*there.p().person, u"AimDirection") == Vector{}, "to somewhere close, or to nowhere");
                in(*none.p().body, u"m_ActiveAction") = nullptr, passes(none);
                named(*near_by.fires.node, u"NodeName") = name(u"Way"), aimed(near_by) = 1, passes(near_by);
                Expect(vector(*none.p().person, u"AimDirection") == Vector{} && yes(*near_by.state, u"bAttackFinished") && byte(*near_by.state, u"ShotStatus") == 1, "without an animation it is over");
            }
            for (const bool ready : { false, true })
            {
                Shooter s = shooter(false, ready ? kStrafe : kWalk);
                Person& p = s.p();
                ScriptObject& state = *s.state;
                if (ready) // it wants to be aimed, but is not yet
                {
                    ScriptObject& strafe = *machine.DefaultObject(kind(kStrafe));
                    yes(strafe, u"bFireWeaponAiming") = true, begins(s), passes(s);
                    Expect(style_of(s) == kind(kStrafe) && !in(state, u"OrigLocomotionStyle") && byte(state, u"ShotStatus") == 0, "who raises a weapon anyway waits for that");
                    in(state, u"OrigLocomotionStyle") = kind(kStrafe), in(*p.mesh, u"LocomotionStyle") = kind(kBlind), byte(state, u"ReloadStatus") = 2, passes(s);
                    Expect(style_of(s) == kind(kStrafe) && byte(state, u"ReloadStatus") == 3 && plays(*p.body, s.fires, 3, 0.2f) && !yes(state, u"bAllowLocomotionStyleChange"), "a weapon that is up is loaded at once");
                    in(state, u"OrigLocomotionStyle") = nullptr, yes(strafe, u"bFireWeaponAiming") = false, nothing_seen(s), byte(state, u"ReloadStatus") = 2, yes(*p.mesh, u"bIsAiming") = true, passes(s);
                    Expect(byte(state, u"ReloadStatus") == 3, "without another way of walking too");
                    continue;
                }
                yaw(p) = 16384, vector(*s.action, u"m_TargetPosition") = { -200, 200, 42.19f }, begins(s), passes(s);
                Expect(style_of(s) == kind(kBlind) && in(state, u"OrigLocomotionStyle") == kind(kWalk) && !yes(*p.mesh, u"bIsLeftHandIK") && yes(state, u"bUseLocalAimDirection") && Near(vector(state, u"LocalAimDirection"), { 0.7071f, 0.7071f, 0 }, 0.001f) && forbids(s) == 6728, "who does not aim shoots without looking");
                yes(*p.mesh, u"bIsAiming") = true, aimed(s) = 1, passes(s);
                Expect(plays(*p.body, s.fires, 2, 0) && in(state, u"LocomotionStyleWhenFire") == kind(kBlind), "that has its own animation");
                ended(s, 2);
                Expect(byte(state, u"ReloadStatus") == 2 && fades(s) && status(*s.action) != ActionStatus::Done && style_of(s) == kind(kBlind), "and the weapon is loaded after it");
                passes(s);
                const bool waits = byte(state, u"ReloadStatus") == 2;
                nothing_seen(s), passes(s);
                Expect(waits && byte(state, u"ReloadStatus") == 1 && style_of(s) == kind(kWalk) && !yes(state, u"bAllowLocomotionStyleChange"), "when nothing of it is seen");
                yes(*p.mesh, u"bIsAiming") = false, aimed(s) = 0.25f, passes(s);
                const bool up = byte(state, u"ReloadStatus") == 1;
                aimed(s) = 0, passes(s);
                Expect(up && byte(state, u"ReloadStatus") == 3 && plays(*p.body, s.fires, 3, 0.2f), "and the weapon is down");
                vector(*p.person, u"AimDirection") = { 7, 7, 7 }, passes(s);
                Expect(vector(*p.person, u"AimDirection").x == 7 && !yes(state, u"bAttackFinished"), "until that is done");
                ScriptObject& hand = control(p, u"Engine.SkelControlBase", u"RightHandIK", u"root");
                real(hand, u"StrengthTarget") = real(hand, u"ControlStrength") = 1;
                ended(s, 3);
                Expect(yes(state, u"bAttackFinished") && status(*s.action) == ActionStatus::Done && fades(s) && real(hand, u"StrengthTarget") == 1, "which is the end");
                in(*p.mesh, u"LocomotionStyle") = kind(kBlind), tick(p);
                Expect(now(p) == p.rest && style_of(s) == kind(kWalk) && !in(state, u"OrigLocomotionStyle") && yes(*p.mesh, u"bIsLeftHandIK") && real(hand, u"StrengthTarget") == 0, "they walk as before");
            }
            {
                Shooter s = shooter(false, kWalk, false), bare = shooter(false, kWalk, false), old = shooter(false);
                begins(s);
                Expect(plays(*s.p().body, s.fires, 0, 0) && byte(*s.state, u"ShotStatus") == 1 && yes(*s.action, u"m_IsBeingProcessed") && !yes(*s.state, u"bAttackFinished"), "others than the player shoot at once");
                vector(*s.p().person, u"AimDirection") = { 7, 7, 7 }, passes(s), ended(s, 0);
                Expect(vector(*s.p().person, u"AimDirection").x == 7 && yes(*s.state, u"bAttackFinished") && fades(s) && byte(*s.state, u"ShotStatus") == 2 && status(*s.action) != ActionStatus::Done, "and that is all");
                named(*bare.fires.node, u"NodeName") = name(u"Way"), begins(bare);
                Expect(yes(*bare.state, u"bAttackFinished"), "if they can");
                ResizeArray(ElementOf(machine, axe_set, u"Sequences"), list(axe_set, u"Sequences"), 0);
                begins(old);
                Expect(!yes(*old.state, u"bReloadAvailable") && !yes(*old.state, u"bAttackFinished"), "not everything has to be loaded");
                byte(*old.state, u"ShotStatus") = 1, in(*old.state, u"LocomotionStyleWhenFire") = kind(kBlind), in(*old.state, u"OrigLocomotionStyle") = kind(kStrafe), ended(old, 2);
                Expect(status(*old.action) == ActionStatus::Done && !byte(*old.state, u"ReloadStatus") && style_of(old) == kind(kStrafe) && !in(*old.state, u"OrigLocomotionStyle"), "then they walk as before at once");
            }
            {
                Shooter s = shooter(true);
                begins(s), byte(*s.state, u"ShotStatus") = 2, yaw(s.p()) = 16384;
                ScriptObject &next = shot(), &thrown = shot(2), &over = shot(), &other = make(u"SHGame.PawnActionAttackSpecial");
                count(over, u"m_Status") = 3;
                Expect(takes(s, thrown) && takes(s, over) && takes(s, other) && status(thrown) == ActionStatus::Failed && status(other) == ActionStatus::Failed && in(*s.p().body, u"m_ActiveAction") == s.action && status(*s.action) != ActionStatus::Done, "another attack is none now");
                Expect(takes(s, next) && status(*s.action) == ActionStatus::Done && in(*s.p().body, u"m_ActiveAction") == &next && !byte(*s.state, u"ShotStatus") && yes(*s.state, u"bUseLocalAimDirection") && Near(vector(*s.state, u"LocalAimDirection"), { 1, 0, 0 }), "but another shot is");
                ScriptObject &style = make(u"SHGame.PawnActionSetLocomotionStyle"), &hand = control(s.p(), u"Engine.SkelControlBase", u"RightHandIK", u"root");
                in(style, u"Style") = kind(kStrafe), real(hand, u"StrengthTarget") = 1;
                Expect(takes(s, style) && status(style) == ActionStatus::Done && style_of(s) == kind(kStrafe) && in(*s.state, u"OrigLocomotionStyle") == kind(kStrafe) && real(hand, u"StrengthTarget") == 0, "another way of walking");
                byte(*s.state, u"ShotStatus") = 1, in(style, u"Style") = kind(kWalk), real(hand, u"StrengthTarget") = 1, takes(s, style);
                Expect(style_of(s) == kind(kStrafe) && in(*s.state, u"OrigLocomotionStyle") == kind(kWalk) && real(hand, u"StrengthTarget") == 1, "waits for the end of a shot");
                Expect(!takes(s, make(u"SHGame.PawnActionStand")) && !yes(*s.state, u"bAttackFinished") && !takes(s, make(u"SHGame.PawnActionDamage")) && yes(*s.state, u"bAttackFinished"), "a blow ends it");
                yes(*s.state, u"bAttackFinished") = false;
                Expect(!takes(s, make(u"SHGame.PawnActionStartCloseCombat")) && yes(*s.state, u"bAttackFinished") && fails([&] { Persons::FireTakes(machine, s.p().state, *s.state, nullptr); }, "asked to do nothing"), "and so does being held");
                Expect(Persons::FireMayBegin(machine, next) && !Persons::FireMayBegin(machine, thrown) && !Persons::FireMayBegin(machine, other), "only shots are shots");
                in(*s.p().body, u"m_ActiveAction") = nullptr, yes(*s.p().mesh, u"bIsLooking") = false, Persons::LeaveFire(machine, s.p().state, *s.state);
                Expect(style_of(s) == kind(kStrafe) && !in(*s.state, u"OrigLocomotionStyle") && yes(*s.p().mesh, u"bIsLooking"), "who leaves without one goes on as they are");
            }
        }

        void Run()
        {
            Blows();
            Attacks();
            Doors();
            CloseCombat();
            OtherWalks();
            Shooting();
        }
    };
}

int main() { return RunTest<Fights>(); }
