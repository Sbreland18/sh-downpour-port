// The blows and habits of monsters, with people made here (no game data). The comparison with the original is native/parity/monsters_parity.inl.

#include "solid_people.h"

#include "animations.h"
#include "shadow_people.h"
#include "walks.h"
#include "world_checks.h"

namespace
{
    using Native::Persons::MinerCrawlAnswers;
    using Native::Persons::MoveByAttackFlirt;
    using Native::Persons::MoveByAttackNPC;
    using Native::Persons::MoveByAttackScreamer;
    using Native::Persons::WalkerSays;

    struct Monsters : Solids
    {
        using Solids::Solids;

        struct Monster
        {
            Actor a;
            Branch b;
            ScriptObject *state = nullptr, *action = nullptr;
            Person& operator*() { return *a.p; }
            Person* operator->() { return a.p.get(); }
        };

        // Somebody with the animations of a state, who can do an action that leads there
        auto monster(const char16_t* kind_of, const char16_t* cls, const char16_t* does, const char16_t* tree, std::initializer_list<const char16_t*> children)
        {
            of_kind = kind_of;
            Monster one{ able(cls, does), {}, nullptr, &make(does) };
            of_kind = u"SHGame.SHPlayerPawn";
            one.state = one.a.body, one.b = grow(*one, *one->body, tree, children), named(*one.state, u"m_Name") = name(tree), leads(*one->rest, does, *one.state);
            tick(*one);
            return one;
        }
        auto over(Monster& one) { return on_way(*one->body) != one.state; }
        auto note(Monster& one, uint8_t info)
        {
            ScriptObject& told = make(u"SHGame.AnimNotifySHInfo");
            byte(told, u"Info") = info;
            Native::Persons::StateHearsNote(machine, one->state, *one.state, told, *one.b.plays[0]);
        }
        auto reach(Monster& one, float far_away)
        {
            ScriptObject& told = make(u"SHGame.AnimNotifyAttackInfo");
            vector(told, u"RelativeAttackTargetLocation") = { far_away, 0, 0 };
            Native::Persons::StateHearsNote(machine, one->state, *one.state, told, *one.b.plays[0]);
        }
        auto hurt(int32_t reaction) -> ScriptObject&
        {
            ScriptObject& harm = make(u"SHGame.PawnActionDamage");
            Inside(machine, harm, u"m_PawnDamageInfo").Get<int32_t>(u"m_Reaction") = reaction;
            return harm;
        }
        auto enemy(Monster& one, const Vector& where) -> ScriptObject& { return byte(*one.action, u"m_Type") = 1, *(in(*one.action, u"m_Target") = &thing(*one, u"SHGame.SHPawn", where, 20, 40)); }

        auto shows(Monster& one, int32_t child) { return list(*one->body, u"ActiveChild").count && at(*one->body, u"Children", top(*one->body).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == one.b.node && top(*one->body).Get<int32_t>(u"LinkIndex") == child; }

        // An animation that takes whoever does it somewhere, in its second
        void strides(ScriptObject& node, const Vector& to)
        {
            ScriptObject& sequence = *in(node, u"AnimSeq");
            std::vector<uint8_t> keys;
            for (const float one : { 0.0f, 0.0f, 0.0f, to.x, to.y, to.z, 0.0f, 0.0f, 0.0f })
                for (int shift = 24; shift >= 0; shift -= 8)
                    keys.push_back(uint8_t(std::bit_cast<uint32_t>(one) >> shift));
            count(sequence, u"NumFrames") = 2, byte(sequence, u"RotationCompressionFormat") = 1;
            ResizeArray(ElementOf(machine, sequence, u"CompressedTrackOffsets"), list(sequence, u"CompressedTrackOffsets"), 4), ResizeArray(ElementOf(machine, sequence, u"CompressedByteStream"), list(sequence, u"CompressedByteStream"), int32_t(keys.size()));
            const int32_t tracks[] = { 0, 2, 24, 1 };
            std::copy(tracks, tracks + 4, reinterpret_cast<int32_t*>(list(sequence, u"CompressedTrackOffsets").data)), std::copy(keys.begin(), keys.end(), reinterpret_cast<uint8_t*>(list(sequence, u"CompressedByteStream").data));
        }

        void Habits()
        {
            constexpr const char16_t *kShadow = u"SHGame.AnimStateSpecialShadow", *kShadows = u"SHGame.ShadowActionSpecial", *kPawn = u"SHGame.SHPawn";
            {
                Monster one = monster(kPawn, kShadow, kShadows, u"Special", { u"ChangePose" });
                yes(*one.state, u"bWaitForAnimationToFinish") = true;
                const bool begins = ask(*one, *one.action) == ActionStatus::Busy && shows(one, 0);
                tick(*one);
                const bool goes_on = !over(one);
                ends(*one, *one->body, one.b, 0), tick(*one);
                Expect(begins && goes_on && over(one) && status(*one.action) == ActionStatus::Done, "a shadow shows itself in another way, until the animation ends");
                ask(*one, *one.action), ask(*one, hurt(1)), tick(*one);
                Expect(over(one), "or until it is hurt");
                yes(*one.state, u"bWaitForAnimationToFinish") = false, ask(*one, *one.action), tick(*one);
                Expect(over(one) && status(*one.action) == ActionStatus::Done, "if anybody waits for that");
            }
            {
                Monster one = monster(kPawn, u"SHGame.AnimStateSpecialFlirt", u"SHGame.FlirtActionSpecial", u"Special", {});
                ask(*one, *one.action), tick(*one);
                const ScriptName before = named(*one->mesh, u"ActualWeaponName");
                byte(*one.action, u"m_ActionType") = 2, ask(*one, *one.action), tick(*one);
                Expect(before != name(u"NoArms") && named(*one->mesh, u"ActualWeaponName") == name(u"NoArms") && status(*one.action) == ActionStatus::Done, "a flirt goes on without arms");
            }
            {
                Monster one = monster(kPawn, u"SHGame.AnimStateSpecialNapier", u"SHGame.NapierActionSpecial", u"Special", { u"Scared" });
                ask(*one, *one.action);
                const bool shows = plays(*one->body, one.b, 0, 0.2f);
                tick(*one);
                Expect(shows && over(one) && status(*one.action) == ActionStatus::Done, "Napier is scared, and that is done at once");
            }
        }

        void Screamers()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateSpecialScreamer", u"SHGame.ScreamerActionSpecial", u"Special", { u"SpecialIdle", u"SpecialLookAround", u"SpecialLookAtPlayer", u"SpecialDodge", u"SpecialFear" });
            for (const auto& [habit, child] : { std::pair{ 0, 0 }, std::pair{ 1, 1 }, std::pair{ 2, 2 }, std::pair{ 5, 4 } })
            {
                byte(*one.action, u"m_ActionType") = uint8_t(habit);
                const bool begins = ask(*one, *one.action) == ActionStatus::Busy && plays(*one->body, one.b, child, 0.2f) && byte(*one->mesh, u"RootMotionMode") == 3 && byte(*one->mesh, u"RootMotionRotationMode") == 1;
                ends(*one, *one->body, one.b, child == 0 ? 1 : 0), tick(*one);
                const bool other = !over(one);
                ends(*one, *one->body, one.b, child), tick(*one);
                Expect(begins && other && over(one) && status(*one.action) == ActionStatus::Done && byte(*one->mesh, u"RootMotionMode") == 2, "each habit of a screamer has its animation");
            }

            // Who looks at somebody turns as far as needed, in a while
            real(*one.state, u"LookAtAngleLimit") = 30, real(*one.state, u"RotInterpolationTime") = 0.2f;
            byte(*one.action, u"m_ActionType") = 2, in(*one.action, u"m_Target") = &thing(*one, u"SHGame.SHPawn", { 0, 300, 42.19f }, 20, 40);
            ask(*one, *one.action), yaw(*one) = 0, tick(*one);
            const int32_t half = yaw(*one);
            tick(*one, 0.3f);
            Expect(std::abs(half - 5461) < 3 && std::abs(yaw(*one) - 10923) < 3, "a screamer keeps somebody in sight");
            count(*one.action, u"m_Status") = int32_t(ActionStatus::Failed), tick(*one);
            Expect(over(one), "until that fails");

            // Ways to dodge
            strides(*one.b.plays[3], { 10, 20, 30 });
            byte(*one.action, u"m_ActionType") = 3, ask(*one, *one.action), tick(*one);
            Expect(over(one) && status(*one.action) == ActionStatus::Done && list(*one.action, u"m_DodgeRequestOffsets").count == 1, "where each way to dodge leads can be asked");
            ScriptObject& ways = node(*one, u"Engine.AnimNodeBlendList");
            at(*one.b.node, u"Children", 3).Get<ScriptObject*>(u"Anim") = &ways, put(ways, u"ParentNodes", one.b.node);
            ScriptObject &left = animation(*one, 1), &right = animation(*one, 1);
            below(ways, left), below(ways, right), strides(left, { 0, 100, 0 }), strides(right, { 0, -100, 5 });
            {
                ScriptObject &fast = animation(*one, 1), &set = set_of({ u"fast" });
                in(fast, u"AnimSeq") = *reinterpret_cast<ScriptObject**>(list(set, u"Sequences").data), strides(fast, { 30, -40, 0 }), in(fast, u"AnimSeq") = nullptr;
                put(*one->mesh, u"AnimSets", &set), yes(fast, u"bExtractSpeedFromRootMotion") = true, SetSequence(machine, one->state, fast, name(u"fast"));
                Expect(in(fast, u"AnimSeq") && real(fast, u"Speed") == 50, "a node that takes its speed from how far its animation goes");
            }
            ResizeArray(ElementOf(machine, ways, u"TargetWeight"), list(ways, u"TargetWeight"), 2);
            ask(*one, *one.action), tick(*one);
            const ScriptArray& offsets = list(*one.action, u"m_DodgeRequestOffsets");
            const bool two = offsets.count == 2 && Near(reinterpret_cast<Vector*>(offsets.data)[1], { 0, -100, 5 });
            byte(*one.action, u"m_ActionType") = 4, count(*one.action, u"m_DodgeIndex") = 1;
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy;
            Expect(two && begins && yes(right, u"bPlaying") && !yes(left, u"bPlaying") && count(ways, u"ActiveChildIndex") == 1, "and one of them is taken");
            tick(*one), count(*one.action, u"m_Status") = int32_t(ActionStatus::Failed), tick(*one);
            count(*one.action, u"m_DodgeIndex") = 2, ask(*one, *one.action), tick(*one);
            Expect(over(one), "but none that there is not");
            named(*one.b.node, u"NodeName") = name(u"Other"), byte(*one.action, u"m_ActionType") = 3;
            ask(*one, *one.action);
            Expect(offsets.count == 0, "without animations there are no ways");
        }

        void Bogeyman()
        {
            Monster one = monster(u"SHGame.SHPawnBogeymanBase", u"SHGame.AnimStateAttackBogeyman", u"SHGame.BogeymanActionAttack", u"Blow", { u"Normal", u"NormalLeft", u"NormalRight", u"Swing", u"ShockWave", u"HealBegin", u"HealCall", u"HealLoop", u"HealEnd" });
            ScriptObject &state = *one.state, &person = *one->person, &target = enemy(one, { 200, 0, 42.19f });
            real(state, u"UseTurnAttackAngle") = 40, real(state, u"MoveRotationRate") = 5, real(state, u"MoveShiftRate") = 2, count(state, u"ReactionBreakThreshold") = 3;
            for (const auto& [where, child] : { std::pair{ Vector{ 200, 0, 42.19f }, 0 }, std::pair{ Vector{ 0, 200, 42.19f }, 1 }, std::pair{ Vector{ 0, -200, 42.19f }, 2 } })
            {
                vector(target, u"Location") = where;
                const bool begins = ask(*one, *one.action) == ActionStatus::Busy && plays(*one->body, one.b, child, 0.25f) && count(state, u"SubTreeChildIndex") == child;
                ends(*one, *one->body, one.b, child), tick(*one);
                Expect(begins && over(one) && status(*one.action) == ActionStatus::Done, "the Bogeyman strikes to the side of his enemy");
            }
            vector(target, u"Location") = { 200, 0, 42.19f };
            for (const auto& [type, child] : { std::pair{ 1, 3 }, std::pair{ 2, 4 } })
            {
                byte(*one.action, u"m_AttackType") = uint8_t(type), ask(*one, *one.action);
                Expect(plays(*one->body, one.b, child, 0.25f), "or all around");
                ends(*one, *one->body, one.b, child), tick(*one);
            }
            byte(*one.action, u"m_AttackType") = 3, ask(*one, *one.action);
            bool heals = plays(*one->body, one.b, 5, 0.25f);
            for (int i = 5; i < 8; i++)
                ends(*one, *one->body, one.b, i), tick(*one), heals = heals && !over(one) && plays(*one->body, one.b, i + 1, 0.25f);
            ends(*one, *one->body, one.b, 8), tick(*one);
            Expect(heals && over(one), "he heals himself step by step");
            byte(*one.action, u"m_AttackType") = 4;
            Expect(ask(*one, *one.action) == ActionStatus::Failed, "an unknown blow fails");

            // Notes of the animation allow him to turn, to come nearer and to leave
            byte(*one.action, u"m_AttackType") = 1, ask(*one, *one.action), vector(target, u"Location") = { 0, 200, 42.19f };
            tick(*one);
            const bool stays = yaw(*one) == 0;
            note(one, 1), tick(*one);
            const bool turns = std::abs(yaw(*one) - 8192) < 3;
            note(one, 2), tick(*one);
            Expect(stays && turns && std::abs(yaw(*one) - 8192) < 3, "he turns while he may");
            reach(one, 150);
            const bool near = Near(real(state, u"DesiredDistance"), 50, 0.01f);
            note(one, 10), tick(*one);
            const Vector there = vector(person, u"Location");
            note(one, 11), tick(*one);
            Expect(near && Near(there, { 0, 30, 42.19f }, 0.1f) && Near(vector(person, u"Location"), there), "and comes nearer");
            ScriptObject& next = make(u"SHGame.BogeymanActionAttack");
            ask(*one, next), tick(*one);
            const bool waits = !over(one);
            note(one, 3);
            const bool done = status(*one.action) == ActionStatus::Done;
            tick(*one);
            Expect(waits && done && in(*one->body, u"m_ActiveAction") == &next && status(next) == ActionStatus::Busy, "the next blow waits until he may leave");
            ends(*one, *one->body, one.b, 0), tick(*one);
            ask(*one, *one.action), ask(*one, hurt(2)), tick(*one);
            const bool small = !over(one);
            ask(*one, hurt(3)), tick(*one);
            Expect(small && over(one), "only a strong blow stops him");
        }

        void Names()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateAttackName", u"SHGame.PawnActionAttackName", u"Blow", { u"First", u"Second" });
            ScriptObject &state = *one.state, &target = enemy(one, { 200, 0, 42.19f });
            named(*one.action, u"m_AttackName") = name(u"Second"), real(*one.action, u"m_AttackPlaybackSpeed") = 1.5f, yes(state, u"CanTurnDefault") = true, real(state, u"MoveRotationRate") = 5, real(state, u"MoveShiftRate") = 2;
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy && plays(*one->body, one.b, 1, 0.25f);
            Expect(begins && real(*one.b.plays[1], u"Rate") == 1.5f && Near(real(state, u"DesiredDistance"), 42, 0.01f) && yes(state, u"IsBreakFreeAttack") && in(state, u"MyAction") == one.action, "a blow is chosen by its name");
            reach(one, 150); // 50 from there
            const bool farther = Near(real(state, u"DesiredDistance"), 50, 0.01f);
            reach(one, 190);
            Expect(farther && Near(real(state, u"DesiredDistance"), 50, 0.01f), "who strikes stays as far away as the farthest note says");
            vector(target, u"Location") = { 0, 200, 42.19f }, tick(*one);
            Expect(std::abs(yaw(*one) - 8192) < 3, "they turn to who is to be struck");
            ends(*one, *one->body, one.b, 1), tick(*one);
            Expect(over(one) && status(*one.action) == ActionStatus::Done, "until it is over");
            named(*one.action, u"m_AttackName") = name(u"Third");
            Expect(ask(*one, *one.action) == ActionStatus::Failed, "an unknown name fails");
        }

        void Miners()
        {
            Monster one = monster(u"SHGame.SHPawnMinerBase", u"SHGame.AnimStateAttackMiner", u"SHGame.MinerActionAttack", u"Blow", { u"AttackFast", u"AttackSlow", u"AttackRange", u"AttackLandOn" });
            ScriptObject &state = *one.state, &target = enemy(one, { 200, 0, 42.19f });
            real(state, u"TurnThreshold") = 20, real(state, u"TurnPrediction") = 1, real(state, u"TurnBlendInTime") = 0.3f, real(state, u"TurnBlendOutTime") = 0.4f;
            for (int i = 0; i < 4; i++)
            {
                byte(*one.action, u"m_AttackType") = uint8_t(i);
                const bool begins = ask(*one, *one.action) == ActionStatus::Busy && plays(*one->body, one.b, i, 0.25f);
                tick(*one), ends(*one, *one->body, one.b, i), tick(*one);
                Expect(begins && over(one) && status(*one.action) == ActionStatus::Done, "a miner has four blows");
            }
            byte(*one.action, u"m_AttackType") = 4;
            Expect(ask(*one, *one.action) == ActionStatus::Failed, "and no more");

            // The animations for a turn go over those of the blow
            ScriptObject &turn = node(*one, u"Engine.AnimNodeBlendPerBone", u"Turn"), &sides = node(*one, u"Engine.AnimNodeBlend", u"TurnLeftOrRight");
            at(*one.b.node, u"Children", 0).Get<ScriptObject*>(u"Anim") = &turn, put(turn, u"ParentNodes", one.b.node);
            below(turn, *one.b.plays[0]), below(turn, sides), at(turn, u"Children", 0).Get<float>(u"Weight") = 1;
            std::vector<ScriptObject*> sizes, weights;
            for (const auto& [size, names] : { std::pair{ u"TurnL90Or180", std::pair{ u"Turn90Weight", u"Turn180Weight" } }, std::pair{ u"TurnR90Or180", std::pair{ u"Turn90Weight", u"Turn180Weight" } } })
            {
                ScriptObject& both = node(*one, u"Engine.AnimNodeBlend", size);
                below(sides, both), sizes.push_back(&both);
                for (const char16_t* weight : { names.first, names.second })
                {
                    ScriptObject& part = node(*one, u"Engine.AnimNodeBlend", weight);
                    below(both, part), below(part, animation(*one, 1)), below(part, animation(*one, 1)), weights.push_back(&part);
                }
            }
            const auto to = [&](ScriptObject* blend) { return real(*blend, u"Child2WeightTarget"); };
            byte(*one.action, u"m_AttackType") = 0;
            for (const auto& [where, right, half, part] : { std::tuple{ Vector{ 0, 200, 42.19f }, true, true, 0.0f }, std::tuple{ Vector{ 200, -200, 42.19f }, false, false, 0.5f }, std::tuple{ Vector{ 200, 200, 42.19f }, true, false, 0.5f } })
            {
                vector(target, u"Location") = { 200, 0, 42.19f }, ask(*one, *one.action), tick(*one);
                const bool straight = !yes(state, u"IsTurning");
                vector(target, u"Location") = where, tick(*one);
                Expect(straight && yes(state, u"IsTurning") && to(&turn) == 1 && Near(real(turn, u"BlendTimeToGo"), 0.3f) && at(turn, u"Children", 0).Get<float>(u"Weight") == 1 && to(&sides) == (right ? 1.0f : 0.0f) && to(sizes[right]) == (half ? 1.0f : 0.0f) &&
                           Near(to(weights[size_t(right) * 2 + half]), part, 0.001f),
                       "who strikes in another direction than ahead turns with animations for a quarter or half a turn");
                ScriptObject& turned = *at(*weights[size_t(right) * 2 + half], u"Children", 0).Get<ScriptObject*>(u"Anim");
                named(turned, u"NodeName") = name(u"Turned"), real(turned, u"NodeTotalWeight") = 0.5f, StatesHearOfEnd(machine, one->state, *one->mesh, *one->body, *one.b.node, turned), named(turned, u"NodeName") = name(u"");
                const bool goes_on = on_way(*one->body) == &state && !yes(state, u"IsTurning") && to(&turn) == 0 && Near(real(turn, u"BlendTimeToGo"), 0.4f);
                named(*one.b.plays[0], u"NodeName") = name(u"Blow"), ends(*one, *one->body, one.b, 0), tick(*one);
                Expect(goes_on && over(one), "the blow goes on when the turn is over");
            }

            ScriptObject &small = hurt(1), &big = hurt(3);
            vector(target, u"Location") = { 200, 0, 42.19f }, ask(*one, *one.action);
            const bool ignores = ask(*one, small) == ActionStatus::Done && !yes(state, u"bTransitionFinished");
            Expect(ignores && ask(*one, big) != ActionStatus::Done && !yes(state, u"bTransitionFinished"), "a wound does not stop a miner");
            yes(state, u"BreakOnDamage") = true, tick(*one), ends(*one, *one->body, one.b, 0), tick(*one), ask(*one, *one.action), ask(*one, hurt(1)), tick(*one);
            Expect(over(one), "unless it should");
        }

        void Ferryman()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateAttackFerryman", u"SHGame.PawnActionAttackStandard", u"Blow", {});
            yes(*one.state, u"bAfterHit") = true;
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy && !yes(*one.state, u"bAfterHit");
            yes(*one.state, u"bAttackFinished") = true, tick(*one);
            Expect(begins && over(one) && status(*one.action) == ActionStatus::Done, "the ferryman's blow ends when somebody says so");
        }

        void Flirts()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateAttackFlirt", u"SHGame.FlirtActionAttack", u"Combat", { u"AttackSprint", u"AttackFlipLoop", u"AttackFlipAttackFromFeet", u"AttackFlipAttackFromHands", u"AttackFlipJumpOver", u"AttackFlipBackAttack" });
            ScriptObject &state = *one.state, &person = *one->person, &target = enemy(one, { 1000, 0, 42.19f });
            const auto part = [&] { return int(byte(state, u"InternalState")); };
            const auto begins = [&](int type, const Vector& where) { return tick(*one), byte(*one.action, u"AttackType") = uint8_t(type), vector(target, u"Location") = where, ask(*one, *one.action); };
            const auto leaves = [&](int32_t child) { ends(*one, *one->body, one.b, child), tick(*one); };
            for (const int i : { 2, 3, 4 })
                strides(*one.b.plays[size_t(i)], { 100, 0, 0 });
            constexpr Vector kFar{ 1000, 0, 42.19f }, kNear{ 200, 0, 42.19f };

            const bool strikes = begins(4, kFar) == ActionStatus::Busy && part() == 5 && plays(*one->body, one.b, 5, 0.2f);
            leaves(5);
            Expect(strikes && over(one) && status(*one.action) == ActionStatus::Done && byte(*one->mesh, u"RootMotionMode") == 2, "a flirt strikes back");
            Expect(begins(5, kFar) == ActionStatus::Failed, "and does not know other blows");
            const bool sprints = begins(1, kFar) == ActionStatus::Busy && part() == 1 && plays(*one->body, one.b, 0, 0.2f);
            leaves(0);
            Expect(sprints && !over(one) && part() == 2 && plays(*one->body, one.b, 1, 0.2f), "she runs, then she goes head over heels");

            // Near enough, the blow comes from the feet or from the hands, when they are on the ground
            const auto at_time = [&](float time) { real(*one.b.plays[1], u"CurrentTime") = time, tick(*one); };
            at_time(0.75f);
            const bool too_far = part() == 2;
            vector(target, u"Location") = kNear, at_time(0.5f);
            const bool between = part() == 2;
            at_time(0.75f);
            Expect(too_far && between && part() == 3 && plays(*one->body, one.b, 2, 0.2f), "until she is near enough and on her hands");
            leaves(2);
            const bool done = over(one);
            begins(0, kNear), at_time(0.25f);
            Expect(done && part() == 3 && plays(*one->body, one.b, 3, 0.2f), "or on her feet");
            leaves(3);
            begins(2, kNear), at_time(0.75f);
            Expect(part() == 4 && plays(*one->body, one.b, 4, 0.2f), "or she jumps over her enemy");

            // At the end of the jump she comes out beside them
            byte(person, u"Physics") = 1, real(*one.b.plays[4], u"CurrentTime") = 0.9f, real(*one.b.plays[4], u"NodeTotalWeight") = 1;
            const auto delta = [&]() -> Vector& { return Inside(machine, *one->mesh, u"RootMotionDelta").Get<Vector>(u"Translation"); };
            vector(target, u"Location") = { 30, 0, 42.19f }, delta() = {}, MoveByAttackFlirt(machine, one->state, state, 0.1f);
            const Vector half = delta();
            real(*one.b.plays[4], u"CurrentTime") = 1, delta() = {}, MoveByAttackFlirt(machine, one->state, state, 0.1f);
            Expect(Near(half, { -5, 0, 0 }, 0.01f) && Near(delta(), { -10, 0, 0 }, 0.01f), "and does not land on them");
            ScriptObject& wall = thing(*one, u"Engine.Actor", { -45, 0, 40 }, 20, 40);
            yes(wall, u"bWorldGeometry") = true, vector(wall, u"Location") = { -42, 0, 40 }, delta() = {}, MoveByAttackFlirt(machine, one->state, state, 0.1f);
            Expect(std::isfinite(delta().x) && std::fabs(delta().x) < 50, "even if something is in the way");
            leaves(4);

            ScriptObject &small = hurt(1), &big = hurt(3);
            begins(1, kFar);
            const bool takes = ask(*one, small) == ActionStatus::Done && yes(state, u"bDamageArrived");
            tick(*one);
            Expect(takes && over(one), "a wound ends the sprint");
            begins(0, kFar), ask(*one, small), at_time(0.75f), tick(*one);
            Expect(over(one), "and the flips, when she is on her hands");
            begins(4, kFar), ask(*one, big);
            Expect(status(big) != ActionStatus::Done, "a heavy one is not for this state");
            leaves(5), begins(4, kFar);
            yes(person, u"bAfterHitInAttack") = true, real(person, u"AfterHitAnimRate") = 0.2f, real(person, u"AfterHitAnimRateHoldTime") = 0.1f, real(person, u"AfterHitAnimRateRecoveryTime") = 0.2f;
            const bool heard = ask(*one, make(u"SHGame.PawnActionHit")) == ActionStatus::Done;
            tick(*one, 0.05f);
            const float slow = real(*one.b.plays[5], u"Rate");
            tick(*one, 0.1f);
            const float faster = real(*one.b.plays[5], u"Rate");
            tick(*one, 0.3f);
            Expect(heard && Near(slow, 0.2f) && Near(faster, 0.2f + 0.8f * 0.1f / 0.15f, 0.001f) && real(*one.b.plays[5], u"Rate") == 1 && !yes(state, u"bAfterHit"), "who hits something goes on slowly for a while");
        }

        void Enemy(const char16_t* cls, const char16_t* does, int32_t child)
        {
            Monster one = monster(u"SHGame.SHPawn", cls, does, u"Combat", { u"Attack", u"AttackSpecial", u"AttackScreamer" });
            ScriptObject &state = *one.state, &person = *one->person;
            enemy(one, { 200, 0, 42.19f });
            ScriptObject* const game = in(*one->info, u"Game") = &make(u"SHGame.SHGameInfo");
            byte(*game, u"SHGameDifficulty") = 1;
            for (const char16_t* each : { u"AttackAnimRate", u"MaxAllowedAttackShift", u"MaxAllowedFinishingAttackShift" })
            {
                ResizeArray(ElementOf(machine, person, each), list(person, each), 3);
                for (int i = 0; i < 3; i++)
                    reinterpret_cast<float*>(list(person, each).data)[i] = 1;
            }
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy && shows(one, child) && yes(*one.action, u"m_IsBeingProcessed");
            ends(*one, *one->body, one.b, child), tick(*one);
            Expect(begins && over(one) && status(*one.action) == ActionStatus::Done && byte(*one->mesh, u"RootMotionMode") == 0, "an enemy without a way of its own strikes");
            ask(*one, *one.action);
            ScriptObject &again = make(does), &wound = hurt(1);
            Expect(ask(*one, again) == ActionStatus::Failed && status(*one.action) == ActionStatus::Busy, "one blow at a time");
            ask(*one, wound), tick(*one);
            Expect(over(one) && status(*one.action) != ActionStatus::Busy, "a wound ends it");
            ask(*one, *one.action), yes(person, u"bAfterHitInAttack") = true, real(person, u"AfterHitAnimRate") = 0.5f;
            Expect(ask(*one, make(u"SHGame.PawnActionHit")) == ActionStatus::Done && !yes(state, u"bAfterHit"), "only who holds out a weapon slows it down");
            count(*one.action, u"m_Status") = int32_t(ActionStatus::Failed), tick(*one);
            Expect(over(one), "a blow that fails is over");
        }

        void with_game(Monster& one)
        {
            byte(*(in(*one->info, u"Game") = &make(u"SHGame.SHGameInfo")), u"SHGameDifficulty") = 1;
            for (const char16_t* each : { u"AttackAnimRate", u"MaxAllowedAttackShift", u"MaxAllowedFinishingAttackShift" })
            {
                ResizeArray(ElementOf(machine, *one->person, each), list(*one->person, each), 3);
                for (int i = 0; i < 3; i++)
                    reinterpret_cast<float*>(list(*one->person, each).data)[i] = each[0] == u'A' ? 1.5f : 30.0f;
            }
        }
        void notes_at(ScriptObject& node, std::initializer_list<std::pair<uint8_t, float>> all) // notes of an animation: what, and when
        {
            for (const auto& [what, when] : all)
            {
                ScriptObject& told = make(u"SHGame.AnimNotifySHInfo");
                byte(told, u"Info") = what;
                const Members one = more(*in(node, u"AnimSeq"), u"Notifies");
                one.Get<ScriptObject*>(u"Notify") = &told, one.Get<float>(u"Time") = when;
            }
        }
        auto moved(Monster& one) -> Vector& { return Inside(machine, *one->mesh, u"RootMotionDelta").Get<Vector>(u"Translation"); }

        void Dodges()
        {
            Monster one = monster(u"SHGame.SHPlayerPawn", u"SHGame.AnimStateDodge", u"SHGame.PawnActionDodge", u"Special", { u"Other", u"Dodge" });
            Person& p = *one;
            ScriptObject &state = *one.state, &action = *one.action, &ways = node(p, u"Engine.AnimNodeBlendList"), &left = animation(p, 1), &right = animation(p, 1);
            at(*one.b.node, u"Children", 1).Get<ScriptObject*>(u"Anim") = &ways, put(ways, u"ParentNodes", one.b.node), at(*one.b.node, u"SubTreeInfos", 1).Get<float>(u"BlendTime") = 0.25f;
            below(ways, left), below(ways, right), strides(left, { 0, 100, 0 }), strides(right, { 0, -100, 5 }); InsertInArray(ElementOf(machine, ways, u"TargetWeight"), list(ways, u"TargetWeight"), 0, 2);
            const auto steps_out = [&](int32_t which) { return tick(p), count(action, u"DodgeIndex") = which, ask(p, action); };

            yes(action, u"bDodgeRequest") = true, steps_out(0), tick(p);
            const ScriptArray& all = list(action, u"DodgeRequestOffsets");
            Expect(over(one) && status(action) == ActionStatus::Done && all.count == 2 && reinterpret_cast<Vector*>(all.data)[0] == Vector{ 0, 100, 0 } && reinterpret_cast<Vector*>(all.data)[1] == Vector{ 0, -100, 5 }, "where each way out of a blow leads can be asked");
            yes(action, u"bDodgeRequest") = false;
            for (const int32_t which : { -1, 2 })
                steps_out(which), tick(p), Expect(over(one), "there are only so many");
            byte(*p.mesh, u"RootMotionMode") = 0;
            const bool goes = steps_out(1) == ActionStatus::Busy && !yes(state, u"bTransitionFinished") && plays_child(one, 1) && count(ways, u"ActiveChildIndex") == 1 && yes(right, u"bPlaying") && !yes(left, u"bPlaying");
            Expect(goes && Near(top(*p.body).Get<float>(u"BlendTime"), 0.25f) && byte(*p.mesh, u"RootMotionMode") == 3 && byte(*p.mesh, u"RootMotionRotationMode") == 1, "and one of them is taken");

            // Another blow on the way
            const auto hit = [&](int32_t reaction) { ScriptObject& harm = hurt(reaction); return std::pair{ ask(p, harm) == ActionStatus::Done, yes(state, u"bTransitionFinished") }; };
            notes_at(right, { { uint8_t(17), 0.5f } });
            Expect(hit(1) == std::pair{ true, false }, "a blow on the way does nothing"), Expect(hit(3).second, "except for a very strong one");
            tick(p), steps_out(0);
            Expect(hit(1).second, "or if the animation does not say until when");
            tick(p), steps_out(1);
            Expect(ask(p, make(u"SHGame.PawnActionMove")) != ActionStatus::Done && !yes(state, u"bTransitionFinished"), "other wishes wait");
            real(right, u"NodeTotalWeight") = 1, StatesHearOfEnd(machine, p.state, *p.mesh, *p.body, *one.b.node, right), tick(p);
            Expect(over(one) && status(action) == ActionStatus::Done, "until the step is over");
        }
        bool plays_child(Monster& one, int32_t child) { return at(*one->body, u"Children", top(*one->body).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == one.b.node && top(*one->body).Get<int32_t>(u"LinkIndex") == child; }

        void Walks()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateLocomotion", u"SHGame.PawnActionLand", u"Locomotion", { u"Idle", u"Move", u"Turn" });
            Person& p = *one;
            ScriptObject &state = *one.state, &person = *p.person;
            byte(state, u"PawnState") = 20, real(state, u"StopTurnAngle") = 45, real(state, u"MoveThreshold") = 10, real(state, u"MoveRotationRate") = 2, real(state, u"SetRotationRate") = 5, count(state, u"ReactionBreakThreshold") = 2;
            leads(state, u"SHGame.PawnActionDamage", *p.rest), leads(state, u"SHGame.PawnActionAttackStandard", *p.rest), leads(state, u"SHGame.PawnActionStand", *p.rest);
            const auto now = [&] { return int(byte(state, u"LocomotionState")); };
            const auto enters = [&] { yaw(p) = 0, vector(person, u"InputMove") = {}, vector(person, u"LookDirection") = { 1, 0, 0 }, ask(p, *one.action); };
            enters();
            const bool begins = in(*p.body, u"m_ActiveState") == &state && status(*one.action) == ActionStatus::Done && in(state, u"LocomotionTreeNode") == one.b.node && held(p, 20) && !held(p, 19) && now() == 0;
            tick(p);
            Expect(begins && now() == 1 && plays_child(one, 0) && !held(p, 30), "somebody stands who wants nothing");
            vector(person, u"InputMove") = { 20, 0, 0 }, tick(p);
            Expect(now() == 3 && plays_child(one, 1) && yes(state, u"HasInputMove"), "walks if they want to go somewhere");
            vector(person, u"LookDirection") = { 1, 0.5f, 0 }, tick(p);
            const int32_t little = yaw(p); // a fifth of the way
            Expect(little > 800 && little < 1200 && now() == 3, "and turns to what they look at");

            // Too far to turn on the way
            vector(person, u"LookDirection") = { 0, -3, 0 }, yaw(p) = 0, tick(p);
            const bool turns = now() == 2 && plays_child(one, 2) && held(p, 30) && !yes(state, u"CanChangeState");
            vector(person, u"LookDirection") = { 1, 0, 0 }, yaw(p) = 0, tick(p);
            const bool goes_on = now() == 2;
            ends(p, *p.body, one.b, 2);
            const bool done = now() == 0 && yes(state, u"CanChangeState");
            tick(p);
            Expect(turns && goes_on && done && now() == 3 && !held(p, 30), "who looks elsewhere turns first, to the end");
            byte(state, u"TurnTargetType") = 1, vector(person, u"MoveVelocity") = { 0, 2, 0 }, tick(p);
            Expect(now() == 2, "or who goes elsewhere");
            note(one, 3);
            Expect(yes(state, u"CanChangeState"), "an animation may say that this is enough"), byte(state, u"TurnTargetType") = 0, tick(p);

            // What they are asked to do
            ScriptObject& harm = hurt(1);
            const bool small = ask(p, harm) != ActionStatus::Done && in(*p.body, u"m_ActiveState") == &state && on_way(*p.body) != p.rest;
            Expect(small, "a small wound does not stop them");
            ScriptObject &blow = make(u"SHGame.PawnActionAttackStandard"), &other = make(u"SHGame.PawnActionAttackStandard"), &target = thing(p, u"SHGame.SHPawn", { 0, 200, 42.19f }, 20, 40);
            for (ScriptObject* each : { &blow, &other })
                in(*each, u"m_Target") = &target, byte(*each, u"m_Type") = 1;
            yaw(p) = 0, ask(p, blow);
            const bool first = in(state, u"AttackAction") == &blow && in(*p.body, u"m_ActiveState") == &state;
            count(blow, u"m_Status") = int32_t(ActionStatus::Failed), ask(p, other); // the one before has been given up
            Expect(first && in(state, u"AttackAction") == &other, "before they strike they turn to whom it is for");
            tick(p);
            Expect(now() == 2 && Near(vector(state, u"InputLook"), { 0, 1, 0 }, 0.01f), "with all their attention");
            yaw(p) = 16384, ask(p, other);
            Expect(!yes(state, u"ShouldClearPawnState"), "then they do it");
        }

        void Special()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateAttackNPC", u"SHGame.PawnActionAttackSpecial", u"Combat", { u"Attack", u"AttackSpecial" });
            with_game(one);
            ScriptObject &state = *one.state, &target = *(in(*one.action, u"m_Target") = &thing(*one, u"SHGame.SHPawn", { 0, 300, 42.19f }, 20, 40));
            real(state, u"RotationSpeed") = 45;
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy && shows(one, 1) && byte(*one->mesh, u"RootMotionMode") == 3 && byte(*one->mesh, u"RootMotionRotationMode") == 1 && yes(state, u"bChekNotifyRotation");
            Expect(begins && Near(vector(state, u"AttackDirection"), { 0, 1, 0 }, 0.001f) && real(*one.b.plays[1], u"Rate") == 1, "an enemy has a blow of its own");
            yaw(*one) = 0, MoveByAttackNPC(machine, one->state, state, 1);
            const int32_t half = yaw(*one);
            MoveByAttackNPC(machine, one->state, state, 1.5f);
            Expect(std::abs(half - 8192) < 3 && std::abs(yaw(*one) - 16384) < 3, "which turns him to whom it is for");

            // The animation says when
            in(state, u"ActiveSequenceNode") = one.b.plays[1], notes_at(*one.b.plays[1], { { uint8_t(1), 0.25f }, { uint8_t(2), 0.5f } }), yaw(*one) = 0;
            for (const float time : { 0.2f, 0.6f })
                real(*one.b.plays[1], u"CurrentTime") = time, MoveByAttackNPC(machine, one->state, state, 9);
            const bool waits = yaw(*one) == 0;
            real(*one.b.plays[1], u"CurrentTime") = 0.3f, MoveByAttackNPC(machine, one->state, state, 9);
            Expect(waits && std::abs(yaw(*one) - 16384) < 3, "when its animation allows that");
            yes(state, u"bPredictTargetLocation") = true, vector(target, u"Velocity") = { 30, 0, 0 }, yaw(*one) = 0, MoveByAttackNPC(machine, one->state, state, 5);
            const int32_t ahead = yaw(*one);
            vector(target, u"Velocity") = { 300, 0, 0 }, MoveByAttackNPC(machine, one->state, state, 5);
            Expect(ahead < 16384 - 3600 && ahead > 16384 - 3645 && std::abs(ahead - yaw(*one)) < 3, "or to where that one will be, up to 20 degrees farther");
            ends(*one, *one->body, one.b, 1), tick(*one);
            Expect(over(one) && status(*one.action) == ActionStatus::Done, "until it is over");

            // The usual one goes where its animation goes, and a little farther or less far, as it should meet
            Monster other = monster(u"SHGame.SHPawn", u"SHGame.AnimStateAttackNPC", u"SHGame.PawnActionAttackStandard", u"Combat", { u"Attack" });
            with_game(other);
            ScriptObject &blow = *other.state, &plays = *other.b.plays[0], &enemy_of = enemy(other, { 200, 0, 42.19f });
            strides(plays, { 100, 0, 0 }), ask(*other, *other.action);
            real(plays, u"NodeTotalWeight") = 1, real(plays, u"PreviousTime") = 0.2f, real(plays, u"CurrentTime") = 0.5f;
            MoveByAttackNPC(machine, other->state, blow, 0.1f);
            Expect(Near(moved(other), { 30, 0, 0 }, 0.01f) && byte(*other->mesh, u"RootMotionMode") == 3 && byte(*other->mesh, u"PreviousRMM") == 3, "a blow goes as far as its animation");
            vector(enemy_of, u"Location") = { 0, 200, 42.19f }, real(plays, u"PreviousTime") = 0.1f, real(plays, u"CurrentTime") = 0.2f, yaw(*other) = 0, MoveByAttackNPC(machine, other->state, blow, 0.1f);
            const int32_t part = yaw(*other); // until 0.4
            Expect(std::abs(part - 8192) < 3 && Near(moved(other), { 0, 10, 0 }, 0.01f), "where the enemy is, and turns on the way");
            ScriptObject& reaches = make(u"SHGame.AnimNotifyAttackInfo");
            vector(reaches, u"RelativeAttackTargetLocation") = { 150, 0, 0 };
            const Members told = more(*in(plays, u"AnimSeq"), u"Notifies");
            told.Get<ScriptObject*>(u"Notify") = &reaches, told.Get<float>(u"Time") = 0.5f;
            notes_at(plays, { { uint8_t(10), 0.1f }, { uint8_t(11), 0.5f } });
            vector(enemy_of, u"Location") = { 300, 0, 42.19f }, yaw(*other) = 0, real(plays, u"PreviousTime") = 0.2f, real(plays, u"CurrentTime") = 0.3f, real(blow, u"AccumulatedAttackShift") = 0;
            MoveByAttackNPC(machine, other->state, blow, 0.1f);
            const Vector more_than = moved(other);
            const float all = real(blow, u"AccumulatedAttackShift");
            MoveByAttackNPC(machine, other->state, blow, 1);
            Expect(Near(more_than, { 25, 0, 0 }, 0.05f) && Near(all, 15, 0.05f) && Near(moved(other), { 25, 0, 0 }, 0.05f) && Near(real(blow, u"AccumulatedAttackShift"), 30, 0.01f), "farther, if it would not reach, but not without end");
            vector(enemy_of, u"Location") = { 60, 0, 42.19f }, real(blow, u"AccumulatedAttackShift") = 0, MoveByAttackNPC(machine, other->state, blow, 1);
            Expect(Near(moved(other), {}, 0.05f) && Near(real(blow, u"AccumulatedAttackShift"), -10, 0.05f), "less far, if it would reach too far, but not back");
        }

        void Grabs()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateAttackScreamer", u"SHGame.ScreamerActionAttack", u"Combat", { u"Attack", u"AttackSpecial", u"AttackScreamer" });
            with_game(one);
            const Branch close = grow(*one, *one->body, u"CloseCombat", { u"GrabJump", u"Grab", u"GrabBiteFail" }), hide = grow(*one, *one->body, u"Hide", { u"PullOut" });
            ScriptObject &state = *one.state, &leap = *close.plays[0], &target = enemy(one, { 200, 0, 42.19f });
            byte(*one.action, u"m_AttackType") = 1;
            const auto shown_of = [&](const Branch& b, int32_t child) { return at(*one->body, u"Children", top(*one->body).Get<int32_t>(u"Index")).Get<ScriptObject*>(u"Anim") == b.node && top(*one->body).Get<int32_t>(u"LinkIndex") == child; };
            strides(leap, { 100, 0, 0 });
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy && shown_of(close, 0) && byte(state, u"InternalState") == 3 && in(state, u"ActiveSequenceNode") == &leap;
            notes_at(leap, { { uint8_t(18), 0.5f }, { uint8_t(19), 0.8f } });
            real(leap, u"NodeTotalWeight") = 1, Field<Matrix>(machine, *one->mesh, u"LocalToWorld") = ActorToWorld(machine, *one->person);
            const auto at_time = [&](float before, float now) { real(leap, u"PreviousTime") = before, real(leap, u"CurrentTime") = now, MoveByAttackScreamer(machine, one->state, state, 0.1f); return moved(one); };
            const Vector first = at_time(0.2f, 0.3f);
            const bool not_yet = !yes(*one.action, u"m_CloseCombatInitPhasePossible");
            Expect(begins && not_yet && Near(first, { 80, 0, 0 }, 0.05f), "a screamer jumps at somebody, just as far as needed"); // 160 between them, half of the time that is left
            const Vector after = at_time(0.6f, 0.7f);
            const bool may = yes(*one.action, u"m_CloseCombatInitPhasePossible");
            const Vector late = at_time(0.8f, 0.9f);
            Expect(may && Near(after, { 10, 0, 0 }, 0.05f) && Near(late, { 10, 0, 0 }, 0.05f) && !yes(*one.action, u"m_CloseCombatInitPhasePossible"), "can hold on to them for a while, and goes on as the animation does");
            vector(target, u"Location") = { 30, 0, 42.19f };
            const Vector none = at_time(0.2f, 0.3f);
            yes(*one->mesh, u"bTickedFromOtherMeshComp") = true, moved(one) = { 1, 2, 3 };
            Expect(none == Vector{} && at_time(0.6f, 0.7f) == Vector{ 1, 2, 3 }, "who is near enough stays, and who is led by another body does as that one");
            yes(*one->mesh, u"bTickedFromOtherMeshComp") = false, at_time(0.6f, 0.7f);
            ends(*one, *one->body, close, 1);
            const bool goes_on = !yes(state, u"bAttackFinished");
            ends(*one, *one->body, close, 0), tick(*one);
            Expect(goes_on && over(one) && status(*one.action) == ActionStatus::Done && !yes(*one.action, u"m_CloseCombatInitPhasePossible"), "a jump past somebody is over with its animation");
            ask(*one, *one.action);
            ScriptObject& hold = make(u"SHGame.PawnActionStartCloseCombat");
            ask(*one, hold), tick(*one);
            Expect(over(one), "or when it holds on to them");

            // Out of a place to hide
            ScriptObject& out = make(u"SHGame.PawnActionHidespotTakeOut");
            leads(*one->rest, u"SHGame.PawnActionHidespotTakeOut", state), leads(*one->stand, u"SHGame.PawnActionHidespotTakeOut", state);
            vector(out, u"m_StartPos") = { 70, 80, 90 }, vector(out, u"m_StartDir") = { 0, 1, 0 }, named(out, u"m_AnimName") = name(u"usual");
            const bool pulls = ask(*one, out) == ActionStatus::Busy && shown_of(hide, 0) && byte(state, u"InternalState") == 2 && byte(*one->mesh, u"RootMotionMode") == 0;
            Expect(pulls && Near(vector(*one->person, u"Location"), { 70, 80, 42.19f }, 0.1f) && std::abs(yaw(*one) - 16384) < 3, "it pulls somebody out from where they hide");
            ends(*one, *one->body, hide, 0), tick(*one);
            Expect(over(one) && status(out) == ActionStatus::Done, "until that is done");
        }

        void Ceiling()
        {
            Monster one = monster(u"SHGame.SHPawnMinerBase", u"SHGame.AnimStateMinerJump", u"SHGame.MinerActionJump", u"JumpUp", { u"Jump1", u"Jump2", u"Jump3" });
            ScriptObject &state = *one.state, &person = *one->person, &body = *in(person, u"CylinderComponent");
            yes(thing(*one, u"Engine.Actor", { 0, 0, 550 }, 1000, 50), u"bWorldGeometry") = true;
            yes(state, u"JumpUp") = true, real(state, u"MinJummpHeight") = 1, real(state, u"MaxJummpHeight") = 5, real(state, u"ResultingCylenderHeight") = 20, vector(*one.action, u"m_Destination") = { 0, 0, 480 };
            const bool begins = ask(*one, *one.action) == ActionStatus::Busy && plays(*one->body, one.b, 0, 0.25f) && byte(state, u"MinerJumpState") == 1;
            Expect(begins && Near(real(state, u"MinMaxBlendValue"), ((480 - 42.19f - 10) * 0.01f - 1) / 4, 0.001f) && byte(*one->mesh, u"RootMotionMode") == 3, "a miner gathers strength");
            ends(*one, *one->body, one.b, 0);
            Expect(byte(state, u"MinerJumpState") == 2 && plays(*one->body, one.b, 1, 0) && byte(person, u"Physics") == 0 && real(body, u"CollisionHeight") == 20 && Near(vector(*one->mesh, u"Translation"), { 0, 0, -20 }), "and is in the air");
            ScriptObject& somebody = thing(*one, u"SHGame.SHPawn", { 500, 0, 42.19f }, 20, 40);
            put(person, u"m_ActiveActions", one.action);
            const bool passes = !Stops(machine, one->state, person, somebody, in(somebody, u"CylinderComponent"));
            list(person, u"m_ActiveActions").count = 0;
            Expect(passes && Stops(machine, one->state, person, somebody, in(somebody, u"CylinderComponent")), "where nobody is in its way");
            vector(person, u"Location").z = 475, ends(*one, *one->body, one.b, 1);
            Expect(byte(state, u"MinerJumpState") == 3 && byte(person, u"Physics") == 8 && real(person, u"BaseEyeHeight") == 0, "on the ceiling");
            ends(*one, *one->body, one.b, 2), tick(*one);
            Expect(over(one) && status(*one.action) == ActionStatus::Done && held(*one, 22) && !held(*one, 19), "and hangs there");

            // There it crawls
            Monster other = monster(u"SHGame.SHPawnMinerBase", u"SHGame.AnimStateMinerCrawl", u"SHGame.PawnActionCrouch", u"Crawls", { u"Idle", u"Turn", u"MoveForward", u"Land" });
            ScriptObject &crawl = *other.state, &miner = *other->person;
            for (const auto& [what, value] : { std::pair{ u"IdleBlendTime", 0.3f }, std::pair{ u"TurnBlendTime", 0.4f }, std::pair{ u"ForwardBlendTime", 0.5f }, std::pair{ u"MoveRotationRate", 5.0f }, std::pair{ u"StopTurnAngle", 60.0f }, std::pair{ u"MaximumAttackAngle", 30.0f } })
                real(crawl, what) = value;
            const auto how = [&] { return int(byte(crawl, u"CrawlState")); };
            ask(*other, *other.action);
            Expect(now(*other) == &crawl && how() == 1 && plays(*other->body, other.b, 0, 0.3f) && held(*other, 22) && status(*other.action) == ActionStatus::Done, "a miner rests on the ceiling");
            tick(*other);
            Expect(byte(miner, u"Physics") == 8 && Near(vector(miner, u"Floor"), { 0, 0, -1 }) && how() == 1, "which is its floor");
            vector(miner, u"InputMove") = { 1, 0, 7 }, tick(*other);
            Expect(how() == 3 && plays(*other->body, other.b, 2, 0.5f) && yaw(*other) == 0 && !held(*other, 30), "it crawls ahead, never up or down");
            vector(miner, u"InputMove") = { 1, 1, 0 }, tick(*other);
            const int32_t to = yaw(*other);
            Expect(how() == 3 && to > 2000 && to < 8192 && Field<Rotator>(machine, miner, u"Rotation").pitch == 0, "and a little to the side");
            yaw(*other) = 0, vector(miner, u"InputMove") = { 0, 1, 0 }, tick(*other);
            Expect(how() == 2 && plays(*other->body, other.b, 1, 0.4f) && held(*other, 30) && yes(crawl, u"BlockRequest"), "or turns with an animation");
            ScriptObject& attack = make(u"SHGame.MinerActionAttack");
            byte(attack, u"m_Type") = 1, in(attack, u"m_Target") = &thing(*other, u"SHGame.SHPawn", { 0, 300, 42.19f }, 20, 40);
            Expect(MinerCrawlAnswers(machine, other->state, crawl, &attack) == WalkerSays::Later, "meanwhile a blow has to wait");
            real(*other.b.plays[1], u"NodeTotalWeight") = 1, ends(*other, *other->body, other.b, 1);
            Expect(how() == 0 && !yes(crawl, u"BlockRequest"), "until the turn is over");
            vector(miner, u"InputMove") = {}, tick(*other);
            const bool rests = how() == 1;
            Expect(rests && MinerCrawlAnswers(machine, other->state, crawl, &attack) == WalkerSays::Later && in(crawl, u"AttackAction") == &attack, "first it looks at who is to be struck");
            tick(*other);
            const bool turns = how() == 2;
            ends(*other, *other->body, other.b, 1), yaw(*other) = 16384;
            Expect(turns && MinerCrawlAnswers(machine, other->state, crawl, &attack) == WalkerSays::Ask && !in(crawl, u"AttackAction"), "and then it strikes");
            byte(attack, u"m_AttackType") = 3, yaw(*other) = 0;
            ScriptObject& wound = hurt(1);
            yes(crawl, u"BlockRequest") = true;
            const bool waits = MinerCrawlAnswers(machine, other->state, crawl, &wound) == WalkerSays::Later;
            yes(crawl, u"BreakOnDamage") = true;
            const bool takes = MinerCrawlAnswers(machine, other->state, crawl, &wound) == WalkerSays::Ask;
            yes(crawl, u"BlockRequest") = false;
            Expect(waits && takes && MinerCrawlAnswers(machine, other->state, crawl, &attack) == WalkerSays::Ask, "one of its blows goes anywhere");
            other.b.plays.empty() ? void() : ends(*other, *other->body, other.b, 3);
            Expect(how() != 2, "other animations leave it undecided");
        }

        void Mass()
        {
            Monster one = monster(u"SHGame.SHPawn", u"SHGame.AnimStateMoveShadeMass", u"SHGame.PawnActionCrouch", u"Stand2", {});
            ScriptObject& person = *one->person;
            ask(*one, *one.action), real(*one.state, u"RotationRate") = 1, tick(*one);
            const Vector before = vector(person, u"Location");
            vector(person, u"MoveVelocity") = { 0, 50, 0 }, tick(*one, 0.2f);
            const int32_t some = yaw(*one);
            tick(*one, 5);
            Expect(byte(person, u"Physics") == 0 && some > 0 && some < 16384 && std::abs(yaw(*one) - 16384) < 3 && Near(vector(person, u"Location"), { before.x, before.y + 260, before.z }, 0.01f), "the shadow mass goes through everything and turns to where it goes");
            vector(person, u"MoveVelocity") = {}, tick(*one, 5);
            Expect(now(*one) == one.state && std::abs(yaw(*one)) < 3, "and looks to where it wants to when it stands");
        }

        void Shadows()
        {
            of_kind = u"SHGame.SHPawnShadowBase";
            auto p = born();
            of_kind = u"SHGame.SHPlayerPawn";
            ScriptObject& shadow = *p->person;
            in(*p->mesh, u"SkeletalMesh") = &shape, real(shadow, u"VisibilityFalloff") = 2;
            const auto seen = [&]() -> float& { return real(shadow, u"CurrentMaterialVisibility"); };
            const auto after = [&](bool visible, float seconds) { return yes(shadow, u"VisibilityState") = visible, Native::TickShadow(machine, p->state, shadow, seconds), seen(); };
            Expect(Near(after(true, 0.2f), 0.4f) && after(true, 1) == 1 && Near(after(false, 0.3f), 0.4f) && after(false, 1) == 0, "a shadow comes into sight and goes out of it");
            in(*p->mesh, u"SkeletalMesh") = nullptr;
            Expect(fails([&] { Native::TickShadow(machine, p->state, shadow, 1); }, "a shadow without a body"), "if it has a body");
        }

        void Run()
        {
            Shadows();
            Ferryman();
            Flirts();
            Enemy(u"SHGame.AnimStateAttackNPC", u"SHGame.PawnActionAttackStandard", 0);
            Enemy(u"SHGame.AnimStateAttackScreamer", u"SHGame.ScreamerActionAttack", 2);
            Dodges();
            Walks();
            Special();
            Grabs();
            Ceiling();
            Mass();
            Habits();
            Screamers();
            Bogeyman();
            Names();
            Miners();
        }
    };
}

int main() { return RunTest<Monsters>(); }
