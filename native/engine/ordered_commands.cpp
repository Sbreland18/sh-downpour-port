#include "ordered_commands.h"
#include "character_parts.h"
#include "command_makers.h"

#include <iterator>
#include <optional>
#include <span>

namespace Native
{
    namespace
    {
        using namespace Behaviours;

        struct Orders
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& op;
            ScriptObject& person;
            Behaviour b{ m, state, op }; // only for what it needs to make commands

            template <typename T> T& Of(const char16_t* name) const { return Field<T>(m, op, name); }
            ScriptObject* Actor(ScriptObject* one) const { return As(m, m.Use(one), u"Engine.Actor"); }
            ScriptObject* Agent(ScriptObject* one) const { return As(m, AgentOf(m, state, one), u"SHGameAI.AIAgentActor"); }
            ScriptObject* Pawn(ScriptObject* one) const { return As(m, AgentOf(m, state, one), u"SHGameAI.AIAgentPawn"); }
            ScriptObject& Action(const char16_t* cls) const { return *m.MakeObject(m.Program().Find(cls), state.transient, {}, nullptr); }

            // What a step points at; a controller stands for its person
            ScriptObject* Pointed(const char16_t* name) const
            {
                ScriptObject* const one = m.Use(Of<ScriptObject*>(name));
                ScriptObject* const controller = As(m, one, u"Engine.Controller");
                ScriptObject* const body = As(m, controller ? m.Use(Field<ScriptObject*>(m, *controller, u"Pawn")) : one, u"SHGame.SHPawn");
                return body ? body : Actor(one);
            }
            // Or else a place in the air ten metres ahead
            ScriptObject& Target(ScriptObject* pointed) const
            {
                if (pointed)
                    return The(m, Agent(pointed));
                const Vector ahead = Persons::Ahead(Field<Rotator>(m, person, u"Rotation")), &at = Field<Vector>(m, person, u"Location");
                ScriptObject& there = New(b, u"SHGameAI.AIAgentPseudoActor"); // 82CB1848
                Field<ScriptObject*>(m, there, u"m_WrappedObject") = nullptr;
                Field<Vector>(m, there, u"m_PseudoPosition") = { ahead.x * 1000.0f + at.x, ahead.y * 1000.0f + at.y, ahead.z * 1000.0f + at.z };
                return there;
            }

            ScriptObject& AttackNamed(const char16_t* name, ScriptObject* whom, ScriptObject& target) const // 82CDC598
            {
                ScriptObject& action = Action(u"SHGame.PawnActionAttackName");
                Field<ScriptName>(m, action, u"m_AttackName") = m.NameFrom(name);
                Field<ScriptObject*>(m, action, u"m_Target") = whom;
                Field<Vector>(m, action, u"m_TargetPosition") = PlaceOf(m, target);
                return Act(b, action);
            }
            ScriptObject& AttackWith(const char16_t* weapon, ScriptObject& target) const { return Attack(b, &target, m.NameFrom(weapon), 0); }
            ScriptObject& AnimateNamed(const char16_t* name) const { return Animate(b, m.NameFrom(name)); }
            ScriptObject* Wrapped(ScriptObject& agent) const { return Actor(Field<ScriptObject*>(m, agent, u"m_WrappedObject")); }

            ScriptObject* MoveTo() const // 82CDB4C0
            {
                ScriptObject& path = New(b, u"SHGameAI.AIPath");
                ScriptArray& points = Field<ScriptArray>(m, path, u"m_Points");
                const ScriptArray& given = Of<ScriptArray>(u"m_DefinedPath");
                for (int32_t i = 0; i < given.count; i++)
                    if (ScriptObject* const one = m.Use(At(given, i)))
                    {
                        Append(m, path, u"m_Points", Agent(one));
                        Field<Vector>(m, path, u"m_Destination") = Field<Vector>(m, *one, u"Location");
                    }
                ScriptObject* const last = Actor(Of<ScriptObject*>(u"m_Destination"));
                const uint8_t speed = Of<uint8_t>(u"m_Speed");
                if (points.count > 0)
                {
                    if (last)
                    {
                        Append(m, path, u"m_Points", Agent(last)); // 823BC520: it may be there already
                        Field<Vector>(m, path, u"m_Destination") = Field<Vector>(m, *last, u"Location");
                    }
                    Field<bool>(m, path, u"m_DynamicReductionEnabled") = false;
                    return &Several(b, false).Must(New(b, u"SHGameAI.SHAICommandWaitForInactivity")).Must(Follow(b, &path, speed)).command;
                }
                if (!last)
                    return nullptr;
                ScriptObject& way = PathTo(b, Field<Vector>(m, *last, u"Location"));
                return &Several(b, false).Must(New(b, u"SHGameAI.SHAICommandWaitForInactivity")).And(Go(b, way, speed)).command;
            }

            ScriptObject* PickUp() const // 82CDB970
            {
                constexpr uint8_t kPickUp = 7; // of SHInteractionInterface.E_InteractionID
                ScriptObject* const item = Actor(Of<ScriptObject*>(u"m_Item"));
                if (!item)
                    return nullptr;
                const Several all(b, false);
                all.Must(Go(b, PathTo(b, Field<Vector>(m, *item, u"Location")), 0));
                ScriptObject& way_in = AgentFor(m, state, item, kPickUp, Pawn(&person));
                ScriptObject& take = New(b, u"SHGameAI.SHAICommandPickUp"); // 82CB0610
                Field<ScriptObject*>(m, take, u"m_Interaction") = &way_in;
                Field<bool>(m, take, u"m_KeepInHandRequired") = true, Field<int32_t>(m, take, u"m_AttachmentIndex") = 0;
                return &all.Must(take).command;
            }

            ScriptObject& PutAway() const // 82CDBBB8: brings out again what was put away for something else, or only empties the hands
            {
                ScriptObject* const agent = Pawn(&person);
                ScriptObject* const body = agent ? As(m, Field<ScriptObject*>(m, *agent, u"m_WrappedObject"), u"SHGame.SHPawn") : nullptr;
                ScriptObject* const items = body ? m.Use(Field<ScriptObject*>(m, *body, u"m_InventoryManager")) : nullptr;
                std::optional<ScriptObject*> found; // the first that was found counts, and it looks from the end
                if (items)
                {
                    const ScriptArray& slots = Field<ScriptArray>(m, *items, u"m_Slots");
                    ScriptObject* const hidden = Field<ScriptObject*>(m, *items, u"m_Hidden");
                    for (int32_t i = slots.count; i-- > 0 && !found;)
                        if (ScriptObject* const one = InList(m, *items, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item"); one == hidden)
                            found = one;
                }
                if (!found)
                {
                    ScriptObject& action = Action(u"SHGame.PawnActionUnequip");
                    Field<int32_t>(m, action, u"m_AttachIndex") = 0;
                    return Act(b, action);
                }
                ScriptObject* const item = As(m, *found, u"SHGame.SHInventory");
                ScriptObject* const what = item ? m.Use(Field<ScriptObject*>(m, *item, u"m_Definition")) : nullptr;
                ScriptObject& action = Action(u"SHGame.PawnActionSwapItem"); // 82BA3370
                if (what)
                    Field<std::u16string>(m, action, u"m_ItemID") = Inside(m, *what, u"m_Data").Get<std::u16string>(u"m_ID");
                Field<bool>(m, action, u"m_Hide") = Field<bool>(m, action, u"m_Instant") = false, Field<int32_t>(m, action, u"m_AttachIndex") = 0;
                return Act(b, action);
            }

            ScriptObject& Gestures() const // 82CDB0D0
            {
                constexpr uint8_t kOn = 0, kOff = 1; // m_Operation of a command that switches looking at things
                ScriptObject& gesture = Gesture(b, Of<ScriptName>(u"m_AnimID"), nullptr);
                Field<ScriptName>(m, gesture, u"m_ID") = Of<ScriptName>(u"m_ID"), Field<int32_t>(m, gesture, u"m_Priority") = 2;
                Field<ScriptObject*>(m, gesture, u"m_AnimSet") = Of<ScriptObject*>(u"m_AnimSet");
                for (const auto& [to, from] : { std::pair{ u"m_Generic", u"m_Generic" }, { u"m_FullBodyAnimation", u"m_FullBodyAnimation" }, { u"m_DoNotFinishRequired", u"m_DoNotFinishRequired" } })
                    Field<bool>(m, gesture, to) = Of<bool>(from);
                if (!Of<bool>(u"m_SwitchOffLookAtRequired"))
                    return gesture;
                const auto looking = [&](uint8_t how, const char16_t* time) -> ScriptObject& { // 82CB1658
                    ScriptObject& command = New(b, u"SHGameAI.SHAICommandLookAtToggle");
                    Field<uint8_t>(m, command, u"m_Operation") = how, Field<float>(m, command, u"m_BlendTime") = Of<float>(time);
                    return command;
                };
                const Several all(b, false);
                return all.And(looking(kOff, u"m_SwitchOffBlendTime")).And(gesture).And(looking(kOn, u"m_SwitchOnBlendTime")).command;
            }

            ScriptObject* OfHuman() const // 82CDBF40
            {
                enum : uint8_t { kChases, kChasesNoMore, kSlides, kSlidesNoMore, kRides, kRidesNoMore };
                const uint8_t what = Of<uint8_t>(u"m_CommandType");
                if (what <= kSlidesNoMore)
                    return &ToRemember(b, m.NameFrom(what <= kChasesNoMore ? u"ChaseMode" : u"SlideStart"), what == kChases || what == kSlides ? Pawn(&person) : nullptr);
                if (what == kRidesNoMore)
                    return &AnimateNamed(u"RideStop");
                ScriptObject* const other = what == kRides ? Actor(Of<ScriptObject*>(u"m_OtherActor")) : nullptr;
                if (!other)
                    return nullptr;
                ScriptObject& action = Action(u"SHGame.PawnActionRideEnter");
                Field<ScriptObject*>(m, action, u"m_RideActor") = other, Field<ScriptName>(m, action, u"m_RideActorSocketName") = Of<ScriptName>(u"m_SocketName");
                const ScriptArray& sets = Of<ScriptArray>(u"m_AnimSets");
                for (int32_t i = 0; i < sets.count; i++)
                    Append(m, action, u"m_AnimSets", At(sets, i));
                return &Act(b, action);
            }

            ScriptObject* OfBogeyman() const // 82CDBD30
            {
                constexpr const char16_t* kAttacks[] = { u"BogeymanAttackNormal", u"BogeymanAttackSwing", u"BogeymanAttackShockWave", u"BogeymanAttackHeal" };
                ScriptObject& target = Target(Pointed(u"m_ActionTarget"));
                const uint8_t what = Of<uint8_t>(u"m_CommandType");
                return what < std::size(kAttacks) ? &AttackWith(kAttacks[what], target) : nullptr;
            }

            ScriptObject* OfMiner() const // 82CDC228
            {
                constexpr const char16_t* kAttacks[] = { u"MinerCloseAttackFast", u"MinerCloseAttackSlow", u"MinerAttackFromTheRoof" };
                constexpr uint8_t kFromAfar = 3;
                constexpr const char16_t* kMoves[] = { u"JumpUp", u"JumpDown", u"Stand", u"StandLow", u"Crouch" }; // from 4 on
                ScriptObject& target = Target(Pointed(u"m_ActionTarget"));
                const uint8_t what = Of<uint8_t>(u"m_CommandType");
                if (what < std::size(kAttacks))
                    return &AttackWith(kAttacks[what], target);
                if (what == kFromAfar)
                {
                    ScriptObject& command = AttackNamed(u"AttackRange", Wrapped(target), target);
                    Field<bool>(m, *Field<ScriptObject*>(m, command, u"m_PawnAction"), u"m_BreakableByDamage") = false;
                    return &command;
                }
                const size_t move = size_t(what) - kFromAfar - 1;
                return move < std::size(kMoves) ? &AnimateNamed(kMoves[move]) : nullptr;
            }

            ScriptObject* OfPrisoner() const // 82CDC648
            {
                constexpr const char16_t* kAttacks[] = { u"ComboStage1", u"ComboStage2", u"ComboStage3", u"BreakFree", u"ChargeAttack" };
                constexpr uint8_t kTaunts = 5;
                constexpr const char16_t* kPoses[] = { u"NormalPose", u"CombatPose", u"ChargePose" }; // from 6 on
                ScriptObject& target = Target(Pointed(u"m_ActionTarget"));
                const uint8_t what = Of<uint8_t>(u"m_CommandType");
                if (what < std::size(kAttacks))
                    return &AttackNamed(kAttacks[what], Wrapped(target), target);
                if (what == kTaunts)
                {
                    ScriptObject& action = Action(u"SHGame.PawnActionPlayGesture");
                    Field<ScriptName>(m, action, u"m_GestureLinkName") = m.NameFrom(u"Taunts");
                    return &Act(b, action);
                }
                const size_t pose = size_t(what) - kTaunts - 1;
                return pose < std::size(kPoses) ? &AnimateNamed(kPoses[pose]) : nullptr;
            }

            ScriptObject* OfScreamer() const // 82CDC9C8
            {
                enum : uint8_t { kRestsAgain, kFights, kCloseAttack, kScreams, kMediumAttack, kBites, kHolds };
                ScriptObject* const pointed = Pointed(u"m_ActionTarget");
                ScriptObject& target = Target(pointed);
                switch (Of<uint8_t>(u"m_CommandType"))
                {
                case kRestsAgain: return &Act(b, Action(u"SHGame.PawnActionNormalStart"));
                case kFights: return &Act(b, Action(u"SHGame.PawnActionCombatStart"));
                case kCloseAttack: return &AttackNamed(u"CloseAttack", pointed, target);
                case kScreams: return &AttackWith(u"ScreamerScream", target);
                case kMediumAttack: return &AttackNamed(u"MediumrangeAttack", pointed, target);
                case kBites: return &AttackWith(u"ScreamerMediumAttackWithBite", target);
                case kHolds: break;
                default: return nullptr;
                }
                ScriptObject* const other = As(m, &target, u"SHGameAI.AIAgentPawn");
                if (!other)
                    return nullptr;
                ScriptObject* const me = Pawn(&person);
                const auto against = [&](ScriptObject* whom) -> ScriptObject& { // 82CB0D80
                    ScriptObject& command = New(b, u"SHGameAI.SHAICommandCloseCombatStart");
                    Field<ScriptObject*>(m, command, u"m_Enemy") = whom, Field<bool>(m, command, u"m_Attacker") = false, Field<int32_t>(m, command, u"m_Phase") = 1;
                    return command;
                };
                const Together both{ b };
                both.Add(other, against(me)), both.Add(me, against(other));
                return &Request(b, both.request, true);
            }

            ScriptObject* Command() const // function 444
            {
                const auto is = [&](const char16_t* cls) { return Is(m, op, cls); };
                const auto plain = [&](const char16_t* cls) { return &New(b, cls); };
                if (is(u"SHGameAI.ScriptControlCommand_Gesture"))
                    return &Gestures();
                if (is(u"SHGameAI.ScriptControlCommand_Speech")) // 82CDBAD0, 82C075E0
                {
                    ScriptObject& command = New(b, u"SHGameAI.SHAICommandSpeech");
                    Field<ScriptName>(m, command, u"m_ID") = Of<ScriptName>(u"m_ID"), Field<int32_t>(m, command, u"m_Priority") = 2;
                    Field<bool>(m, command, u"m_Generic") = Of<bool>(u"m_Generic");
                    return &command;
                }
                if (is(u"SHGameAI.ScriptControlCommand_Move"))
                    return MoveTo();
                if (is(u"SHGameAI.ScriptControlCommand_MoveStop")) // 82CDB8B0
                    return plain(u"SHGameAI.SHAICommandMoveStop");
                if (is(u"SHGameAI.ScriptControlCommand_Wait")) // 82CDBCF8
                    return &Wait(b, Of<float>(u"m_Time"));
                if (is(u"SHGameAI.ScriptControlCommand_LookAt") || is(u"SHGameAI.ScriptControlCommand_AimAt")) // 82CDB428, 82CDADA0
                {
                    const bool aims = is(u"SHGameAI.ScriptControlCommand_AimAt");
                    ScriptObject* const at = Pointed(aims ? u"m_AimAtTarget" : u"m_LookAtTarget");
                    return !at ? nullptr : aims ? &AimAt(b, Agent(at), Of<float>(u"m_Time")) : &LookAt(b, Agent(at), Of<float>(u"m_Time"));
                }
                if (is(u"SHGameAI.ScriptControlCommand_TurnAt")) // 82CDBB18: the time says nothing
                {
                    ScriptObject* const at = Pointed(u"m_TurnAtTarget");
                    return at ? &TurnWithSteps(b, Agent(at)) : nullptr;
                }
                if (is(u"SHGameAI.ScriptControlCommand_Attack") || is(u"SHGameAI.ScriptControlCommand_AttackScream")) // 82CDAE38, 82CDAED8
                {
                    ScriptObject* const whom = Actor(Of<ScriptObject*>(u"m_AttackTarget"));
                    if (!whom)
                        return nullptr;
                    if (is(u"SHGameAI.ScriptControlCommand_Attack"))
                        return &Attack(b, Agent(whom), m.NameFrom(u"ActualWeapon"), Of<uint8_t>(u"m_Type"));
                    ScriptObject& command = Attack(b, Agent(whom), m.NameFrom(u"ScreamerScream"), 4, u"SHGameAI.SHAICommandScreamerAttackScream"); // 82CB0D00
                    Field<float>(m, command, u"m_MinimalDelayAfterAttack") = 10.0f;
                    return &command;
                }
                if (is(u"SHGameAI.ScriptControlCommand_Block")) // 82CDAF70, 82CB1358
                {
                    ScriptObject* const whom = Actor(Of<ScriptObject*>(u"m_BlockTarget"));
                    if (!whom)
                        return nullptr;
                    ScriptObject* const agent = Agent(whom);
                    ScriptObject& command = New(b, u"SHGameAI.SHAICommandBlock");
                    Field<ScriptObject*>(m, command, u"m_Target") = agent;
                    return &command;
                }
                if (is(u"SHGameAI.ScriptControlCommand_BlockStop")) // 82CDAFF8
                    return plain(u"SHGameAI.SHAICommandBlockStop");
                if (is(u"SHGameAI.ScriptControlCommand_CombatStart")) // 82CC1BE8
                    return plain(u"SHGameAI.SHAICommandCombatStart");
                if (is(u"SHGameAI.ScriptControlCommand_CombatStop")) // 82CC1C30
                    return plain(u"SHGameAI.SHAICommandCombatStop");
                if (is(u"SHGameAI.ScriptControlCommand_Drop")) // 82CDB040
                    return plain(u"SHGameAI.SHAICommandDrop");
                if (is(u"SHGameAI.ScriptControlCommand_General")) // 82CDB088, 82D03E48
                {
                    ScriptObject* const like = m.Use(Of<ScriptObject*>(u"m_CommandToExecute"));
                    return like ? &MakeThoughtLike(m, state, *like) : plain(u"OurGameAI.AICommand");
                }
                if (is(u"SHGameAI.ScriptControlCommand_Interact")) // 82CDB388
                {
                    ScriptObject* const with = Actor(Of<ScriptObject*>(u"m_InteractionTarget"));
                    return with ? &Interact(b, &AgentFor(m, state, Wrapped(The(m, Agent(with))), Of<uint8_t>(u"m_InteractionId"), Pawn(&person))) : nullptr;
                }
                if (is(u"SHGameAI.ScriptControlCommand_PickUp"))
                    return PickUp();
                if (is(u"SHGameAI.ScriptControlCommand_Unequip"))
                    return &PutAway();
                if (is(u"SHGameAI.ScriptControlCommand_Human"))
                    return OfHuman();
                if (is(u"SHGameAI.ScriptControlCommand_Bogeyman"))
                    return OfBogeyman();
                if (is(u"SHGameAI.ScriptControlCommand_Miner"))
                    return OfMiner();
                if (is(u"SHGameAI.ScriptControlCommand_Prisoner"))
                    return OfPrisoner();
                if (is(u"SHGameAI.ScriptControlCommand_Screamer"))
                    return OfScreamer();
                return nullptr; // 82CC1E70
            }
        };
    }

    ScriptObject* OrderedCommand(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* person)
    {
        constexpr uint8_t kPartOfBody = 3; // m_CommandPriority
        if (!person)
            return nullptr;
        ScriptObject* const command = Orders{ m, state, op, *m.Use(person) }.Command();
        if (!command)
            return nullptr;
        const bool part = Is(m, op, u"SHGameAI.ScriptControlCommand_Gesture") && !Field<bool>(m, op, u"m_FullBodyAnimation"); // 82CDB268
        return &RequestFor(m, state, *command, part ? kPartOfBody : uint8_t(Field<bool>(m, op, u"m_ForcedExecution")));
    }
}
