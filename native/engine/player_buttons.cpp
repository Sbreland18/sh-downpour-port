// What the player's buttons do (SHGameAI.SHAIBehaviourPlayerCustomizable and ...2). One kind lists what somebody may do now, and reacts to
// it; the other has tables, each for a condition, of inputs and the commands that they become.

#include "behaviour_parts.h"
#include "command_makers.h"
#include "conditions.h"
#include "mind_body.h"
#include "mind_deeds.h"
#include "mind_services.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>

namespace Native::Behaviours
{
    namespace
    {
        constexpr uint8_t kInteractions = 27;

        std::vector<uint8_t> BytesOf(const ScriptArray& all)
        {
            const auto* const first = reinterpret_cast<const uint8_t*>(all.data);
            return { first, first + all.count };
        }
        std::vector<uint8_t> AllBut(const std::vector<uint8_t>& these)
        {
            std::vector<uint8_t> rest;
            for (uint8_t i = 0; i < kInteractions; i++)
                if (std::ranges::find(these, i) == these.end())
                    rest.push_back(i);
            return rest;
        }
        void AllowInteractions(const Behaviour& b, const std::vector<uint8_t>& allowed, const std::vector<uint8_t>& forced)
        {
            ScriptObject& request = MakeThought(b.m, b.state, u"SHGameAI.SHAIServiceRequestAllowedInteractions");
            const auto append = [&](const char16_t* list, const std::vector<uint8_t>& what) {
                ScriptArray& all = Field<ScriptArray>(b.m, request, list);
                const int32_t first = all.count;
                ResizeArray(ElementOf(b.m, request, list), all, first + int32_t(what.size()));
                std::ranges::copy(what, reinterpret_cast<uint8_t*>(all.data) + first);
            };
            append(u"m_AllowedInteractions", allowed), append(u"m_AllowedForcedInteractions", forced);
            b.Ask(request);
        }

        ScriptObject& Of(const Behaviour& b, const char16_t* cls) { return MakeThought(b.m, b.state, cls); }
        ScriptObject* PlaceOfInput(const Behaviour& b, ScriptObject& input)
        {
            return As(b.m, Field<ScriptObject*>(b.m, input, u"m_InteractionAgent"), u"SHGameAI.AIAgentInteract");
        }

        // ---- Reactions, functions 300 and 296 of an SHGameAI.PlayerComplexReaction ----

        // 82CBF6E8: whoever walks on a trajectory leaves it, if they go on at one of its ends
        ScriptObject* LeaveTrajectory(const Behaviour& b, ScriptObject& reaction)
        {
            constexpr float kClose = 30.0f;
            ScriptMachine& m = b.m;
            const Vector way = Field<Vector>(m, b.Input(), u"m_InputMoveGlobal");
            ScriptObject& resources = b.mind.Resources();
            const CommandPlace leaves(Inside(m, reaction, u"m_FinishingCommand"));
            if (!(double(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y))) > 0x1.a36e2eb1c432dp-14) || IsUnderWay(LookAfter(m, leaves)))
                return nullptr;

            ScriptObject* const on = m.Use(Field<ScriptObject*>(m, Needed(m, b.mind.State(), u"m_ActionPoint"), u"m_WrappedObject"));
            const char16_t* const list = !on ? nullptr : Is(m, *on, u"SHGame.ActionPointMoveOnTrajectory") ? u"m_AssociatedPathPoints" : Is(m, *on, u"SHGame.ActionPoint2_Trajectory") ? u"m_Path" : nullptr;
            const ScriptArray* const points = list ? &Field<ScriptArray>(m, *on, list) : nullptr;
            if (!points || points->count < 2)
                throw ScriptError("a trajectory without two points"); // the original then uses what lies on its stack
            const auto point = [&](int32_t i) { return Field<Vector>(m, The(m, At(*points, i)), u"Location"); };
            const Vector first = point(0), last = point(points->count - 1), start = From(first, point(1)), end = From(point(points->count - 2), last);
            const Vector body = Field<Vector>(m, Needed(m, resources, u"m_PosBody"), u"m_Act");
            const auto distance = [](float x, float y) { return std::sqrt(MulAdd(x, x, y * y)); };
            const auto leave = [&](const char16_t* how) {
                ScriptObject& command = Of(b, u"SHGameAI.SHAICommandBodyAnim"); // 82CB1060
                Field<ScriptName>(m, command, u"m_AnimID") = m.NameFrom(how);
                Hold(m, leaves, &command);
                return &command;
            };
            if (distance(body.x - first.x, body.y - first.y) < kClose && MulAdd(way.z, start.z, MulAdd(start.x, way.x, way.y * start.y)) < 0.0f)
                return leave(u"LeaveTrajectoryStart");
            if (distance(body.x - last.x, body.y - last.y) < kClose && MulAdd(end.z, way.z, MulAdd(end.x, way.x, end.y * way.y)) > 0.0f)
                return leave(u"LeaveTrajectoryEnd");
            constexpr uint8_t kAllAtOnce = 1; // m_ParallelType
            ScriptObject &all = Of(b, u"OurGameAI.AICommandParallel"), &move = Of(b, u"SHGameAI.SHAICommandPlayerMove");
            Field<uint8_t>(m, all, u"m_ParallelType") = kAllAtOnce;
            Field<Vector>(m, move, u"m_Acceleration") = way, Field<float>(m, move, u"m_MaximalRelativeSpeed") = SpeedOf(m, resources);
            AddCommand(m, all, move, false);
            return &all;
        }

        void BeginReaction(const Behaviour& b, ScriptObject& reaction)
        {
            if (IsJust(b.m, reaction, u"SHGameAI.PlayerComplexReactionFreeMove")) // 82CBE838
                Field<float>(b.m, reaction, u"m_MaximalInputSpeedUsedSinceThisTime") = b.Now();
            else if (IsJust(b.m, reaction, u"SHGameAI.PlayerComplexReactionLeaveTrajectory")) // 82CBFCF8
                Hold(b.m, CommandPlace(Inside(b.m, reaction, u"m_FinishingCommand")), nullptr);
            else
                throw NotWritten("how the player begins " + NameOf(b.m, reaction));
        }
        void React(const Behaviour& b, ScriptObject& reaction)
        {
            if (IsJust(b.m, reaction, u"SHGameAI.PlayerComplexReactionFreeMove"))
                MoveFreely({ b.m, b.state, reaction, b.mind }, b, true); // 82CBE8A0
            else if (!IsJust(b.m, reaction, u"SHGameAI.PlayerComplexReactionLeaveTrajectory"))
                throw NotWritten("how the player does " + NameOf(b.m, reaction));
            else if (ScriptObject* const command = LeaveTrajectory(b, reaction))
                b.Give(*command);
        }

        // ---- The kind that lists what is allowed ----

        // A place in the air two metres from the body. 82CB1848
        ScriptObject& InTheAir(const Behaviour& b, uint8_t usual, uint8_t control)
        {
            constexpr float kFar = 200.0f;
            const Vector way = WayOfBlow(b.m, b.self, usual, control), from = Field<Vector>(b.m, Needed(b.m, b.mind.Resources(), u"m_Position"), u"m_Act");
            ScriptObject& there = Of(b, u"SHGameAI.AIAgentPseudoActor");
            Field<ScriptObject*>(b.m, there, u"m_WrappedObject") = nullptr;
            Field<Vector>(b.m, there, u"m_PseudoPosition") = { way.x * kFar + from.x, from.y + way.y * kFar, from.z + way.z * kFar };
            return there;
        }
        // ---- What is allowed: function 296 of an SHGameAI.PlayerSimpleAction and of a PlayerInteraction. It may be nothing ----

        ScriptObject* DoSimply(const Behaviour& b, ScriptObject& action)
        {
            ScriptMachine& m = b.m;
            const auto just = [&](const char16_t* cls) { return IsJust(m, action, cls); };
            const auto own = [&] { return CommandPlace(Inside(m, action, u"m_Command")); };
            const auto is_at_it = [&] { return Field<bool>(m, action, u"m_OneAtTime") && IsUnderWay(LookAfter(m, own())); };
            const auto is_armed = [&] { return Field<bool>(m, b.State(), u"m_WeaponReady"); };
            const auto begun = [&](ScriptObject& command) {
                Hold(m, own(), &command);
                return &command;
            };
            const auto in_front = [&]() -> ScriptObject& {
                ScriptObject& player = The(m, b.mind.Find(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer"));
                return InTheAir(b, Field<uint8_t>(m, player, u"m_DefaultAttackDirection"), Field<uint8_t>(m, player, u"m_AttackControl"));
            };
            const auto strike = [&](ScriptObject& there, uint8_t type) -> ScriptObject& { return Attack(b, &there, m.NameFrom(u"ActualWeapon"), type); };
            constexpr uint8_t kStrikes = 0, kLetsGo = 5; // m_Type of a blow
            if (just(u"SHGameAI.PlayerActionDirectControlAction")) // 82CC2690
            {
                enum Type : uint8_t { kBody = 1, kSpecial = 3 }; // m_ActionType
                if (is_at_it())
                    return nullptr;
                const uint8_t type = Field<uint8_t>(m, action, u"m_ActionType");
                ScriptObject& command = New(b, type == kBody ? u"SHGameAI.SHAICommandBodyAnim" : type == kSpecial ? u"SHGameAI.SHAICommandSpecialAnim" : u"SHGameAI.SHAICommandHandAnim"); // 82CB1060, 82CB1120, 82CB1230
                Field<ScriptName>(m, command, u"m_AnimID") = Field<ScriptName>(m, action, u"m_ActionIdentifier");
                return begun(command);
            }
            if (just(u"SHGameAI.PlayerActionDirectControlAttack")) // 82CC24D8
            {
                constexpr uint8_t kWhereItStands = 1;
                if (!is_armed() || is_at_it())
                    return nullptr;
                ScriptObject& there = InTheAir(b, kWhereItStands, 0);
                return begun(Attack(b, &there, Field<ScriptName>(m, action, u"m_AttackIdentifier"), Field<uint8_t>(m, action, u"m_AttackType")));
            }
            if (just(u"SHGameAI.PlayerActionAttackReleased")) // 82CC16A8
                return &strike(in_front(), kLetsGo);
            if (just(u"SHGameAI.PlayerActionAttack")) // 82CC12C0
            {
                const Several all(b, false);
                if (is_armed())
                    return &strike(in_front(), kStrikes);
                // First the usual weapon is taken
                ScriptObject& take = New(b, u"SHGameAI.SHAICommandEquip"); // 82CB0398
                Field<std::u16string>(m, take, u"m_ItemName") = u"DefaultMeleeWeaponIdentifier";
                all.And(take);
                const Several together(b, true);
                Field<uint8_t>(m, together.command, u"m_ParallelType") = 1;
                together.And(strike(in_front(), kStrikes));
                const Several later(b, false);
                later.And(Wait(b, 0.1f)).And(strike(in_front(), kLetsGo));
                together.And(later.command), all.And(together.command);
                return &all.command;
            }
            throw NotWritten("how the player does " + NameOf(m, action));
        }
        ScriptObject* DoWithThing(const Behaviour& b, ScriptObject& interaction, ScriptObject& agent)
        {
            ScriptMachine& m = b.m;
            const auto just = [&](const char16_t* cls) { return IsJust(m, interaction, cls); };
            if (just(u"SHGameAI.PlayerInteractionPushStop")) // 82CC1278
                return &Interact(b, &agent);
            if (just(u"SHGameAI.PlayerInteractionActionPointUse")) // 82CC11E0
                return &Several(b, false).Must(Interact(b, &agent)).command;
            if (just(u"SHGameAI.PlayerInteractionHidespotLeave")) // 82CC0D70
            {
                enum Status : uint8_t { kDone = 2, kGivenUp }; // of a request to all
                const ScriptName out = m.NameFrom(u"AI_MemTag_TakeMeOutOfHidespot");
                if (ScriptObject* const asked = As(m, KeptInMind(m, b.state, b.mind.Memory(), out), u"SHGameAI.SHAIGlobalRequest"))
                {
                    uint8_t& status = Field<uint8_t>(m, *asked, u"m_Status");
                    if (status == kDone)
                        return nullptr;
                    status = kGivenUp;
                }
                ScriptObject& command = Interact(b, &agent);
                KeepInMind(m, b.state, b.mind.Memory(), out, &command); // 82CA19D8
                return &command;
            }
            throw NotWritten("how the player does " + NameOf(m, interaction));
        }

        // What is allowed is found by its name or number, the first of each in its list. 82CBD600, 82CBD6D0
        void AnswerInput(const Behaviour& b, ScriptObject& request) // function 336, 82CBD788
        {
            ScriptMachine& m = b.m;
            if (Is(m, request, u"SHGame.SHAIServiceRequestInputInteract"))
            {
                ScriptObject& agent = The(m, PlaceOfInput(b, request));
                const uint8_t which = Field<uint8_t>(m, agent, u"m_InteractionId");
                const ScriptArray& all = b.Of<ScriptArray>(u"m_AllowedInteractions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject& one = The(m, At(all, i)); Field<uint8_t>(m, one, u"m_InteractionId") == which)
                    {
                        ScriptObject*& asked = Field<ScriptObject*>(m, one, u"m_InputRequest");
                        asked = &request;
                        if (ScriptObject* const command = DoWithThing(b, one, agent))
                            b.Give(*command);
                        asked = nullptr;
                        break;
                    }
            }
            else
            {
                const ScriptArray& all = b.Of<ScriptArray>(u"m_AllowedSimpleActions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* const one = m.Use(At(all, i)); one && Field<ScriptName>(m, *one, u"m_RequestID") == Field<ScriptName>(m, request, u"m_ID"))
                    {
                        ScriptObject*& asked = Field<ScriptObject*>(m, *one, u"m_InputRequest");
                        asked = &request;
                        if (ScriptObject* const command = DoSimply(b, *one))
                            b.Give(*command);
                        asked = nullptr;
                        break;
                    }
            }
        }
    }

    uint8_t BeginCustomizable(const Behaviour& b) // 82CBDA38
    {
        Status(b.m, b.self) = kGoesOn;
        if (b.Of<bool>(u"m_InteractionsRequired")) // 82CBCB40, 82CBDC68
        {
            std::vector<uint8_t> allowed, forced = BytesOf(b.Of<ScriptArray>(u"m_ForcedInteractionArray"));
            b.Each(u"m_AllowedInteractions", [&](ScriptObject& one) {
                if (const uint8_t which = Field<uint8_t>(b.m, one, u"m_InteractionId"); std::ranges::find(allowed, which) == allowed.end())
                    allowed.push_back(which);
            });
            AllowInteractions(b, allowed, b.Of<bool>(u"m_ForcedInteractionsExcludeRequired") ? AllBut(forced) : forced);
        }
        b.Each(u"m_AllowedComplexReaction", [&](ScriptObject& one) { BeginReaction(b, one); });
        return kGoesOn;
    }
    void GoOnCustomizable(const Behaviour& b) // 82CBCBC8
    {
        const ScriptArray& requests = Field<ScriptArray>(b.m, b.Input(), u"m_InputRequests");
        for (int32_t i = 0; i < requests.count; i++)
            AnswerInput(b, The(b.m, At(requests, i)));
        b.Each(u"m_AllowedComplexReaction", [&](ScriptObject& one) { React(b, one); }); // function 340, 82CBD928
    }

    namespace
    {
        // ---- The keys are others meanwhile ----

        uint8_t BeginWithKeys(const Behaviour& b) // 82CC6B30
        {
            BeginCustomizable(b);
            ScriptObject& rules = b.NewRules(Behaviour::kThese); // 82CB1940
            Append(b.m, rules, u"m_Rules", nullptr);
            for (const char16_t* way : { u"MoveForward", u"MoveBackward", u"MoveLeft", u"MoveRight", u"LookUp", u"LookDown", u"LookLeft", u"LookRight" })
                b.AddKey(rules, b.m.NameFrom(std::u16string(u"input_") + way), std::u16string(u"cmd_") + way);
            std::vector<ScriptName> known;
            const ScriptArray& all = b.Of<ScriptArray>(u"m_AllowedSimpleActions");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = b.m.Use(At(all, i)))
                    if (const ScriptName name = Field<ScriptName>(b.m, *one, u"m_RequestID"); std::ranges::find(known, name) == known.end())
                        known.push_back(name), b.AddKey(rules, name, u"ScriptedKey " + std::u16string(b.m.World().Names().Text(name)));
            b.Ask(rules);
            return kGoesOn;
        }

        // ---- The kind with tables ----

        ScriptObject& Fails(const Behaviour& b) { return Of(b, u"SHGameAI.SHAICommandFail"); } // 82D02F48

        ScriptObject& Attack(const Behaviour& b, ScriptObject& like, ScriptObject* target) // 82CB0C28
        {
            ScriptObject& command = Of(b, u"SHGameAI.SHAICommandAttack");
            Field<ScriptObject*>(b.m, command, u"m_Target") = target;
            Field<ScriptName>(b.m, command, u"m_Weapon") = Field<ScriptName>(b.m, like, u"m_Weapon");
            Field<float>(b.m, command, u"m_MinimalDelayAfterAttack") = 0.0f, Field<uint8_t>(b.m, command, u"m_Type") = Field<uint8_t>(b.m, like, u"m_Type");
            return command;
        }

        // What somebody does with the one thing of a kind that they have; with none or several it fails
        ScriptObject& UseThing(const Behaviour& b, ScriptObject& action, const char16_t* cls)
        {
            ScriptMachine& m = b.m;
            ScriptObject& kind = Needed(m, action, u"m_ItemType");
            ScriptObject* const me = IsComplete(m, kind) ? m.Use(Field<ScriptObject*>(m, b.mind.State(), u"m_Me")) : nullptr;
            const std::vector<ScriptObject*> things = me ? ThingsHeld(m, b.state, *me, Field<uint8_t>(m, action, u"m_ItemPlacement"), &kind) : std::vector<ScriptObject*>{};
            for (ScriptObject* thing : things)
                AgentOf(m, b.state, thing); // it knows all of them from now on
            if (things.size() != 1)
                return Fails(b);
            ScriptObject &does = Deeds::Make(m, b.state, cls), &command = Of(b, u"SHGameAI.SHAICommandPawnAction");
            const bool equips = IsJust(m, does, u"SHGame.PawnActionEquip"), swaps = IsJust(m, does, u"SHGame.PawnActionSwapItem");
            Field<std::u16string>(m, does, equips ? u"m_ItemName" : u"m_ItemID") = Inside(m, Needed(m, *things[0], u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID");
            if (equips || swaps)
                Field<int32_t>(m, does, u"m_AttachIndex") = Field<int32_t>(m, action, u"m_NewAttachmentIndex");
            if (swaps)
                Field<bool>(m, does, u"m_Hide") = Field<bool>(m, action, u"m_HideItem");
            Field<ScriptObject*>(m, command, u"m_PawnAction") = &does; // 82CB0018
            return command;
        }

        ScriptObject& Does(const Behaviour& b, ScriptObject& action, ScriptObject& input) // function 296 of an SHAIPlayerAction...
        {
            ScriptMachine& m = b.m;
            const auto just = [&](const char16_t* cls) { return IsJust(m, action, cls); };
            const auto own = [&] { return m.Use(Field<ScriptObject*>(m, action, u"m_Command")); };
            const auto byte = [&](ScriptObject& o, const char16_t* name) { return Field<uint8_t>(m, o, name); };
            if (just(u"SHGameAI.SHAIPlayerActionCommandAttack")) // 82CC83D0
            {
                enum Type : uint8_t { kSecond = 2, kThird, kNowhere, kLast };
                ScriptObject* const like = own();
                if (!like)
                    return Fails(b);
                const uint8_t type = byte(*like, u"m_Type");
                if (type == kNowhere || type > kLast)
                    return Attack(b, *like, nullptr);
                const bool fires = type == kSecond || type == kThird;
                ScriptObject* const player = b.mind.Find(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer");
                const uint8_t control = player ? byte(*player, fires ? u"m_AttackControlFire" : u"m_AttackControl") : 0;
                return Attack(b, *like, &InTheAir(b, player ? byte(*player, fires ? u"m_DefaultAttackDirectionFire" : u"m_DefaultAttackDirection") : 1, control));
            }
            if (just(u"SHGameAI.SHAIPlayerActionCommandAttackCustom")) // 82CC8600
            {
                ScriptObject* const like = own();
                return like ? Attack(b, *like, &InTheAir(b, byte(action, u"m_DefaultAttackDirection"), byte(action, u"m_AttackControl"))) : Fails(b);
            }
            if (just(u"SHGameAI.SHAIPlayerActionCommandEquip")) // 82CC87B0, 82CB0398
            {
                const std::u16string& which = Field<std::u16string>(m, input, u"m_Detail");
                ScriptObject& command = Of(b, u"SHGameAI.SHAICommandEquip");
                Field<std::u16string>(m, command, u"m_ItemName") = !which.empty() ? which : std::u16string(m.World().Names().Text(Field<ScriptName>(m, action, u"m_DefaultIdentifier")));
                return command;
            }
            if (just(u"SHGameAI.SHAIPlayerActionCommandInteract")) // 82CC88E0
                return Is(m, input, u"SHGame.SHAIServiceRequestInputInteract") ? Interact(b, PlaceOfInput(b, input)) : Fails(b);
            if (just(u"SHGameAI.SHAIPlayerActionCommandInteractPickUp")) // 82CC8950, 82CB0610
            {
                if (!Is(m, input, u"SHGame.SHAIServiceRequestInputInteract"))
                    return Fails(b);
                ScriptObject& command = Of(b, u"SHGameAI.SHAICommandPickUp");
                Field<ScriptObject*>(m, command, u"m_Interaction") = PlaceOfInput(b, input);
                Field<bool>(m, command, u"m_KeepInHandRequired") = Field<bool>(m, action, u"m_KeepInHandRequired");
                Field<int32_t>(m, command, u"m_AttachmentIndex") = Field<int32_t>(m, action, u"m_AttachmentIndex");
                return command;
            }
            if (just(u"SHGameAI.SHAIPlayerActionCommandSimple")) // 82CC8A28
            {
                ScriptObject* const like = own();
                return like ? MakeThoughtLike(m, b.state, *like) : Fails(b);
            }
            if (just(u"SHGameAI.SHAIPlayerActionEquipItem")) // 82CC8A80
                return UseThing(b, action, u"SHGame.PawnActionEquip");
            if (just(u"SHGameAI.SHAIPlayerActionLooseItem")) // 82CC8CA0
                return UseThing(b, action, u"SHGame.PawnActionLooseItem");
            if (just(u"SHGameAI.SHAIPlayerActionSwapItems")) // 82CC8EB0
                return UseThing(b, action, u"SHGame.PawnActionSwapItem");
            throw NotWritten("what the player does with " + NameOf(m, action));
        }

        // One line of a table, SHGameAI.SHAIPlayerInputAndAction. Function 300: which input is for it, or -1
        int32_t InputFor(const Behaviour& b, ScriptObject& line, const ScriptArray& inputs)
        {
            ScriptMachine& m = b.m;
            if (IsJust(m, line, u"SHGameAI.SHAIPlayerInputAndActionCustom")) // 82CCB1D8
                return InputMeant(m, b.state, Needed(m, line, u"m_InputID"), inputs, b.self);
            const bool interacts = IsJust(m, line, u"SHGameAI.SHAIPlayerInputAndActionInteract"); // 82CCB2F8, 82CB71D8
            if (!interacts && !IsJust(m, line, u"SHGameAI.SHAIPlayerInputAndActionSimple"))       // 82CCB500
                throw NotWritten("the input of " + NameOf(m, line));
            for (int32_t i = inputs.count; i-- > 0;)
            {
                ScriptObject& input = The(m, At(inputs, i));
                if ((interacts && !Is(m, input, u"SHGame.SHAIServiceRequestInputInteract")) || !(Field<ScriptName>(m, input, u"m_ID") == Field<ScriptName>(m, line, u"m_InputID")))
                    continue;
                if (!interacts)
                    return i;
                const std::vector<uint8_t> ways = BytesOf(Field<ScriptArray>(m, line, u"m_InteractionIds"));
                ScriptObject* const there = PlaceOfInput(b, input);
                if (there && (std::ranges::find(ways, Field<uint8_t>(m, *there, u"m_InteractionId")) != ways.end()) != Field<bool>(m, line, u"m_InteractionsExcludeRequired"))
                    return i;
            }
            return -1;
        }
        ScriptObject& CommandFor(const Behaviour& b, ScriptObject& line, ScriptObject& input) // function 296
        {
            ScriptMachine& m = b.m;
            if (IsJust(m, line, u"SHGameAI.SHAIPlayerInputAndActionCustom")) // 82CCB198
                return Does(b, Needed(m, line, u"m_Action"), input);
            if (IsJust(m, line, u"SHGameAI.SHAIPlayerInputAndActionInteract")) // 82CC88E0
                return Interact(b, PlaceOfInput(b, input));
            ScriptObject* const like = m.Use(Field<ScriptObject*>(m, line, u"m_Command")); // 82CCB558
            return like ? MakeThoughtLike(m, b.state, *like) : Fails(b);
        }

        uint8_t BeginTables(const Behaviour& b) // 82CC7730
        {
            Status(b.m, b.self) = kGoesOn;
            const ScriptArray& tables = b.Of<ScriptArray>(u"m_Setting");
            for (int32_t i = 0; i < tables.count; i++)
                if (ScriptObject* const when = b.m.Use(InList(b.m, b.self, u"m_Setting", tables, i).Get<ScriptObject*>(u"m_State")))
                    b.Begin(*when);
            if (b.Of<bool>(u"m_InteractionSettingRequired")) // 82CC7BE0
            {
                const auto listed = [&](const char16_t* list, const char16_t* others) {
                    const std::vector<uint8_t> all = BytesOf(b.Of<ScriptArray>(list));
                    return b.Of<bool>(others) ? AllBut(all) : all;
                };
                const std::vector<uint8_t> allowed = listed(u"m_InteractionArray", u"m_InteractionsExcludeRequired");
                AllowInteractions(b, allowed, listed(u"m_ForcedInteractionArray", u"m_ForcedInteractionsExcludeRequired"));
            }
            return kGoesOn;
        }
        void FollowTables(const Behaviour& b) // 82CC77E8
        {
            ScriptMachine& m = b.m;
            ScriptObject& service = b.Input();
            const ScriptArray &tables = b.Of<ScriptArray>(u"m_Setting"), &inputs = Field<ScriptArray>(m, service, u"m_InputRequestsBuffered");
            int32_t which = -1;
            ScriptObject* line = nullptr;
            for (int32_t i = 0; i < tables.count; i++)
            {
                const Members table = InList(m, b.self, u"m_Setting", tables, i);
                if (ScriptObject* const when = m.Use(table.Get<ScriptObject*>(u"m_State")))
                {
                    ReplaceSettings(m, *when), GoOnThinking(m, b.state, *when);
                    if (!HoldsAsWanted(m, b.state, *when))
                        continue;
                }
                const ScriptArray& lines = table.Get<ScriptArray>(u"m_Mapping");
                for (int32_t k = 0; k < lines.count; k++)
                    if (const int32_t found = InputFor(b, The(m, At(lines, k)), inputs); found > which)
                        which = found, line = At(lines, k);
            }
            if (!line)
                return;
            ScriptObject &input = The(m, At(inputs, which)), &chosen = The(m, line);
            HeldCommand command(m, &CommandFor(b, chosen, input));
            if (!IsUnderWay(LookAfter(m, command.Place())))
                return;
            const auto how = [&](const char16_t* name) { return Field<uint8_t>(m, chosen, name); };
            ClearUpBehind(m, service, which, how(u"m_OperationBeforeExecution"), how(u"m_SolveRule") == 1);
            const char16_t* const doing = u"m_ActualPlayerCommands";
            ScriptArray& all = Field<ScriptArray>(m, service, doing);
            InsertInArray(ElementOf(m, service, doing), all, all.count, 1);
            const Members one = InList(m, service, doing, all, all.count - 1);
            Hold(m, CommandPlace(one.Inside(u"m_Command")), command.Place().command, command.Place().status);
            one.Get<ScriptObject*>(u"m_Input") = &input;
            for (const char16_t* name : { u"m_OperationBeforeExecution", u"m_OperationAfterFinish", u"m_SolveRule" })
                one.Get<uint8_t>(name) = how(name);
            one.Get<ScriptName>(u"m_SemanticTag") = Field<ScriptName>(m, chosen, u"m_SemanticTag");
            b.Give(The(m, command.Place().command), command.Place().status);
        }

        // ---- Another enemy to look at ----

        void TurnTo(const Behaviour& b, const char16_t* way) // 82CB1120
        {
            ScriptObject& command = Of(b, u"SHGameAI.SHAICommandSpecialAnim");
            Field<ScriptName>(b.m, command, u"m_AnimID") = b.Of<ScriptName>(way);
            b.Give(command);
        }
        uint8_t BeginLockOn(const Behaviour& b) // 82CC74A0
        {
            Status(b.m, b.self) = kGoesOn;
            TurnTo(b, u"m_StartRetargeting");
            b.Of<float>(u"m_LastStickValue") = 0.0f;
            return kGoesOn;
        }
        void LockOn(const Behaviour& b) // 82CC7520
        {
            const float now = Field<Vector>(b.m, b.Input(), u"m_CameraInputVector").y, dead = b.Of<float>(u"m_DeadStickValue");
            float& last = b.Of<float>(u"m_LastStickValue");
            if (!(std::fabs(last) > dead) && std::fabs(now) > dead)
                TurnTo(b, now > 0.0f ? u"m_RightRetargeting" : u"m_LeftRetargeting");
            last = now;
        }
    }

    void BeginHolderWithKeys(const Behaviour& b) // 82CC71D8
    {
        ScriptObject& rules = b.NewRules(Behaviour::kThese); // 82CB1940
        Append(b.m, rules, u"m_Rules", nullptr);
        ScriptArray& all = Field<ScriptArray>(b.m, rules, u"m_CustomBinding");
        const auto add = [&](const Members& key) {
            InsertInArray(ElementOf(b.m, rules, u"m_CustomBinding"), all, all.count, 1);
            CopyValues(key.Type(), InList(b.m, rules, u"m_CustomBinding", all, all.count - 1).Data(), key.Data());
        };
        for (const char16_t* key : { u"m_ACMoveForward", u"m_ACMoveBackward", u"m_ACMoveLeft", u"m_ACMoveRight", u"m_ACCameraUp", u"m_ACCameraDown", u"m_ACCameraLeft", u"m_ACCameraRight" })
            add(b.Part(key));
        const ScriptArray& others = b.Of<ScriptArray>(u"m_OtherBinding");
        for (int32_t i = 0; i < others.count; i++)
            add(InList(b.m, b.self, u"m_OtherBinding", others, i));
        for (const char16_t* tilt : { u"m_RequiredPS3TiltLeftRight", u"m_RequiredPS3TiltForwardBackward" })
            Field<bool>(b.m, rules, tilt) = b.Of<bool>(tilt);
        b.Ask(rules);
    }

    const KindsOfThese& Buttons()
    {
        static const KindsOfThese kAll = {
            { u"SHAIBehaviourPlayerCustomizable", { BeginCustomizable, GoOnCustomizable } },
            { u"SHAIBehaviourPlayerCustomizableWithInputMapping", { BeginWithKeys, GoOnCustomizable } },
            { u"SHAIBehaviourPlayerCustomizable2", { BeginTables, FollowTables } },
            { u"SHAIBehaviourPlayerLockOnEnemy", { BeginLockOn, LockOn } },
        };
        return kAll;
    }
}
