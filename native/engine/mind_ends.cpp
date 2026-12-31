#include "mind_ends.h"

#include "ai_commands.h"
#include "ai_orders.h"
#include "minds.h"
#include "sequences.h"
#include "thinking.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Life : uint8_t { kBegins = 1, kGoesOn = 2, kEnds = 3, kGone = 4 }; // m_Status of what a mind consists of
        enum Answer : uint8_t { kWaiting = 0, kDone = 1, kFailed = 2 };         // m_Status of what is asked of a service
        enum Asked : uint8_t { kAsked = 1, kTakenBack = 3 };                    // m_Status of what an action does (OurGameAI.AIRequest)

        bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }

        // One part of a mind that ends
        struct Ending
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& self;

            ScriptObject*& In(const char16_t* name) const { return Field<ScriptObject*>(m, self, name); }
            bool& Flag(const char16_t* name) const { return Field<bool>(m, self, name); }
            ScriptName Name(const char16_t* name) const { return Field<ScriptName>(m, self, name); }
            ScriptObject& The(ScriptObject* o) const { return o ? *m.Use(o) : throw ScriptError("a mind that ends without one of its parts"); }
            ScriptObject& Needed(const char16_t* name) const { return The(In(name)); }
            static uint8_t& Status(ScriptMachine& m, ScriptObject& o) { return Field<uint8_t>(m, o, u"m_Status"); }
            uint8_t& Status(ScriptObject& o) const { return Status(m, o); }

            template <typename Use> void Each(const char16_t* list, const Use& use) const
            {
                for (int32_t i = 0; i < Field<ScriptArray>(m, self, list).count; i++)
                    use(The(At(Field<ScriptArray>(m, self, list), i)));
            }
            void Empty(const char16_t* list) const { ResizeArray(ElementOf(m, self, list), Field<ScriptArray>(m, self, list), 0); }

            // Parts of it
            void End(ScriptObject* part) const { Finish(m, state, The(part)); }
            void End(const char16_t* part) const { End(In(part)); }
            void EndIfThere(const char16_t* part) const
            {
                if (In(part))
                    End(part);
            }
            void EndAll(const char16_t* list) const // 82D04950
            {
                Each(list, [&](ScriptObject& one) { End(&one); });
            }

            // What it asked of services. 82C758D8, 82D055E0
            void Refuse(const char16_t* list) const
            {
                Each(list, [&](ScriptObject& request) {
                    if (Status(request) != kDone)
                        Status(request) = kFailed;
                });
            }
            void TakeBack(const char16_t* request, bool forgets) const
            {
                if (In(request))
                    Status(Needed(request)) = kFailed;
                if (forgets)
                    In(request) = nullptr;
            }

            // What its body is to do
            CommandPlace Place(const char16_t* name) const { return CommandPlace(Inside(m, self, name)); }
            void GiveUp(const char16_t* name) const { Native::GiveUp(m, Place(name)); }

            // The other services of the mind
            ScriptObject& Mind() const { return Needed(u"m_BrainWrapper"); }
            ScriptObject* Service(const char16_t* name, const char16_t* cls) const { return As(m, ServiceOf(m, The(Field<ScriptObject*>(m, Mind(), u"m_Services")), name), cls); }
            ScriptObject& Now() const { return The(Service(u"State", u"SHGameAI.SHAIServiceState")); }      // 82D03908
            ScriptObject& Memory() const { return The(Service(u"Memory", u"SHGameAI.SHAIServiceMemory")); } // 82C03C70
            void Keep(ScriptObject& memory, ScriptName name, ScriptObject* what) const { KeepInMind(m, state, memory, name, what); }
            void Ask(ScriptObject& request) const // function 304, 82A75840
            {
                PassToService(m, Mind(), request);
            }
            ScriptObject& New(const char16_t* cls) const { return MakeThought(m, state, cls); }
            void Command(ScriptObject& command) const { GiveCommand(m, self, &command); }
        };
        using End = void (*)(const Ending&);

        // ---- Layers ----

        void EndBrain(const Ending& e) // 82A791C0
        {
            for (const char16_t* layer : { u"m_StrategicLayer", u"m_TacticalLayer", u"m_ActionLayer" })
                e.End(layer);
        }
        void EndTactics(const Ending& e) { e.End(u"m_MainBehaviour"), EmptyPlaces(e.m, e.self, u"m_TAICommandContainer"); } // 82A7A028

        // 82A82A98: actions stop, and so does what they were to do
        void EndActions(const Ending& e)
        {
            e.Each(u"m_ActionsBeingProcessed", [&](ScriptObject& action) {
                const CommandPlace what(Inside(e.m, action, u"m_MainCommand"));
                if (LookAfter(e.m, what) != CommandStatus::Done)
                    GiveUp(e.m, what);
                else if (what.command)
                    EndCommand(e.m, *e.m.Use(what.command), true), LetGo(e.m, what), what.status = CommandStatus::Done;
                e.End(&action);
            });
        }
        void FailAll(const Ending& e, const char16_t* list) // 82A82DF0 with 82C759F8
        {
            const ScriptArray& all = Field<ScriptArray>(e.m, e.self, list);
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const command = CommandPlace(InList(e.m, e.self, list, all, i)).command)
                    EndCommand(e.m, *e.m.Use(command), false);
            EmptyPlaces(e.m, e.self, list);
        }
        void EndActionLayer(const Ending& e) { FailAll(e, u"m_InputCommands"), EndActions(e), e.Empty(u"m_ActionsBeingProcessed"); } // 82A7A898

        // ---- Actions ----

        void EndNot(const Ending& e) // 82A77D08
        {
            ScriptObject& action = e.Needed(u"m_SubAction");
            if (e.Status(action) == kGone)
                return;
            e.End(&action);
            const CommandPlace its(Inside(e.m, action, u"m_MainCommand"));
            HeldCommand what(e.m, its.command, its.status);
            if (IsUnderWay(LookAfter(e.m, what.Place())))
                GiveUp(e.m, what.Place());
        }
        void EndRequest(const Ending& e) // 82AB4E80
        {
            ScriptObject& request = e.Needed(u"m_MainRequest");
            if (e.Status(request) == kAsked && Field<bool>(e.m, request, u"m_Interruptible"))
                e.Status(request) = kTakenBack;
        }
        void EndPath(const Ending& e) // 82CB9F28
        {
            const ScriptArray& all = Field<ScriptArray>(e.m, e.self, u"m_SpecialActions");
            const ObjectVariable& element = ElementOf(e.m, e.self, u"m_SpecialActions");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const action = *reinterpret_cast<ScriptObject**>(all.data + size_t(i) * element.element_size))
                    e.End(action);
            EndRequest(e);
        }
        void EndServiceRequest(const Ending& e) // 82CBA3E0
        {
            if (IsUnderWay(LookAfter(e.m, e.Place(u"m_MainCommand"))))
                e.GiveUp(u"m_MainCommand");
            if (ScriptObject& request = e.Needed(u"m_ServiceRequest"); e.Status(request) == kWaiting)
                e.Status(request) = kFailed;
        }

        // ---- Services ----

        void EndResources(const Ending& e) // 82CE6A28
        {
            e.Each(u"m_Proxies", [&](ScriptObject& proxy) {
                if (ScriptObject* const request = As(e.m, Field<ScriptObject*>(e.m, proxy, u"m_AIRequest"), u"OurGameAI.AIRequestCommand"))
                    GiveUp(e.m, CommandPlace(Inside(e.m, *request, u"m_Command")));
            });
        }
        void EndMemory(const Ending& e) { e.Refuse(u"m_NewRequests"), ForgetAll(e.m, e.state, e.self); } // 82CF5230
        void EndState(const Ending& e) { e.Refuse(u"m_NewRequests"), e.TakeBack(u"m_ScriptedInput", false); } // 82D10130
        void LeavePath(const Ending& e) // 82CFC0E8
        {
            if (ScriptObject* const path = e.In(u"m_ActualPathRequest"); path && e.Status(e.The(path)) == kAsked)
                e.Status(*path) = kTakenBack;
            e.In(u"m_ActualPathRequest") = nullptr;
        }
        void EndSteering(const Ending& e) // 82CFD9F8, 82CFEC38
        {
            LeavePath(e);
            const bool second = Is(e.m, e.self, u"SHGameAI.SHAIServicePathFollowingSteering2");
            e.Each(u"m_SteeringBehaviours", [&](ScriptObject& one) {
                if (second)
                    Field<ScriptObject*>(e.m, one, u"m_PathRequest") = nullptr;
                e.End(&one);
            });
        }
        void EndInput(const Ending& e) // 82CE1518
        {
            e.Refuse(u"m_InputRequests");
            const ScriptArray& all = Field<ScriptArray>(e.m, e.self, u"m_ActualPlayerCommands");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(e.m, e.self, u"m_ActualPlayerCommands", all, i);
                GiveUp(e.m, CommandPlace(one.Inside(u"m_Command")));
            }
        }
        void EndSpawning(const Ending& e) // 82CF67B0
        {
            e.Refuse(u"m_NewRequests");
            if (Field<ScriptArray>(e.m, e.self, u"m_AsyncLoadingRequestsIDs").count > 0) // 82B9EF70
                throw NotWritten("people who are not needed any more while they are loaded");
            for (const char16_t* list : { u"m_AsyncLoadingRequestsIDs", u"m_LoadedArchetypes", u"m_ArchetypeNamesToSpawn" })
                e.Empty(list);
        }

        // ---- Conditions and wishes ----

        void EndEnemyState(const Ending& e) // 82CF0540
        {
            if (!e.In(u"m_ActualPawn"))
                return;
            e.End(u"m_ActualDesire");
            Field<ScriptName>(e.m, e.self, u"m_ActualPawnName") = {};
            e.In(u"m_ActualDesire") = e.In(u"m_ActualPawn") = nullptr;
        }

        // ---- Behaviours of everybody ----

        void EndFollowing(const Ending& e) // 82CD0060, 82CD29E0
        {
            if (e.Flag(u"m_EndMoveWhenTerminatedRequired"))
                e.GiveUp(u"m_Command");
        }
        void EndMeeting(const Ending& e) // 82CCD7F0: they know this enemy from now on
        {
            const CommandPlace command = e.Place(u"m_Command");
            if (!IsUnderWay(LookAfter(e.m, command)))
                return;
            GiveUp(e.m, command), Hold(e.m, command, nullptr);
            ScriptObject& memory = e.Memory();
            ScriptObject* const enemy = Field<ScriptObject*>(e.m, memory, u"m_PriorityEnemy");
            if (!enemy)
                return;
            const ScriptName name = e.m.NameFrom(u"AI_KnownEnemies");
            ScriptObject* known = As(e.m, KeptInMind(e.m, e.state, memory, name), u"OurGameAI.UtilArrayOfObjects");
            if (!known)
                known = &e.New(u"OurGameAI.UtilArrayOfObjects"), e.Keep(memory, name, known);
            Append(e.m, *known, u"m_Array", enemy);
        }
        void EndMelee(const Ending& e) // 82CCF908
        {
            e.GiveUp(u"m_CommandAttack"), e.GiveUp(u"m_CommandSecondary");
            e.Command(e.New(u"SHGameAI.SHAICommandCombatStop"));
        }

        // 82CB1120: an animation by its name
        ScriptObject& Animation(const Ending& e, const char16_t* cls, ScriptName name)
        {
            ScriptObject& command = e.New(cls);
            Field<ScriptName>(e.m, command, u"m_AnimID") = name;
            return command;
        }
        void EndPatrolAction(const Ending& e) // 82CD0F18
        {
            constexpr uint8_t kCustomAction = 21; // m_InteractionId
            e.GiveUp(u"m_Command");
            ScriptObject& memory = e.Memory();
            e.Now();
            const ScriptName name = e.Name(u"m_MemTagForAction");
            if (ScriptObject* const place = As(e.m, KeptInMind(e.m, e.state, memory, name), u"SHGameAI.AIAgentInteract"); place && Field<uint8_t>(e.m, *place, u"m_InteractionId") == kCustomAction)
                e.Command(Animation(e, u"SHGameAI.SHAICommandSpecialAnim", e.m.NameFrom(u"LeaveCurrentAP")));
            e.Keep(memory, name, nullptr);
        }
        void EndUsingPlace(const Ending& e) // 82CD1D20: it leaves the place and forgets that it is there
        {
            constexpr uint8_t kLeave = 22; // m_InteractionId
            e.GiveUp(u"m_Command");
            ScriptObject& memory = e.Memory();
            ScriptObject& now = e.Now();
            const ScriptName entered = e.m.NameFrom(PathOf(e.m, &e.self) + u"_Entered");
            Field<uint8_t>(e.m, e.New(u"OurGameAI.AICommandParallel"), u"m_ParallelType") = 0; // it is not used
            ScriptObject* const place = As(e.m, KeptInMind(e.m, e.state, memory, entered), u"SHGameAI.AIAgentInteract");
            if (!place)
                return;
            ScriptObject& both = e.New(u"OurGameAI.AICommandSerial");
            ScriptObject* const actor = As(e.m, Field<ScriptObject*>(e.m, *place, u"m_WrappedObject"), u"Engine.Actor");
            (void)now;
            ScriptObject& agent = e.New(u"SHGameAI.AIAgentInteract"); // 82B126A8
            Field<ScriptObject*>(e.m, agent, u"m_WrappedObject") = actor, Field<uint8_t>(e.m, agent, u"m_InteractionId") = kLeave;
            ScriptObject& leave = e.New(u"SHGameAI.SHAICommandInteract");
            Field<ScriptObject*>(e.m, leave, u"m_Interaction") = &agent;
            AddCommand(e.m, both, leave, true);
            ScriptObject& request = MemoryRequest(e.m, e.state, entered, nullptr);
            ScriptObject& forget = e.New(u"SHGameAI.SHAICommandRequest");
            Field<ScriptObject*>(e.m, forget, u"m_ServiceRequest") = &request, Field<uint8_t>(e.m, forget, u"m_TargetType") = 0;
            AddCommand(e.m, both, forget, false);
            e.Command(both);
        }
        void EndExecuting(const Ending& e) // 82CD5B30
        {
            if (e.Flag(u"m_FailWhenTerminate"))
                EndCommand(e.m, e.The(e.Place(u"m_Command").command), false);
        }
        void EndSettingState(const Ending& e) // 82CD7670: it gives them up and still has them
        {
            for (const char16_t* name : { u"m_CommandCombat", u"m_CommandStrafe" })
            {
                HeldCommand one(e.m, e.Place(name).command, e.Place(name).status);
                GiveUp(e.m, one.Place());
            }
        }
        void EndFromMemory(const Ending& e) // 82CD5500
        {
            if (ScriptObject& one = e.Needed(u"m_SubBehaviour"); e.Status(one) == kEnds || e.Status(one) == kGoesOn)
                e.End(&one);
            e.In(u"m_SubBehaviour") = nullptr;
        }
        void EndPositionRequest(const Ending& e) // 82CD8518: nobody is this one's enemy any more
        {
            e.In(u"m_LastEnemy") = nullptr;
            ScriptObject& enemy = e.New(u"SHGameAI.AIServiceRequestScriptControlSetEnemy"); // 82C076B8
            Field<ScriptObject*>(e.m, enemy, u"m_Enemy") = nullptr, Field<ScriptObject*>(e.m, enemy, u"m_AffectedPawn") = Field<ScriptObject*>(e.m, e.Now(), u"m_Me");
            ScriptObject& request = e.New(u"SHGameAI.SHAIServiceRequestExternal");
            Field<ScriptObject*>(e.m, request, u"m_RequestToPass") = &enemy, Field<ScriptObject*>(e.m, request, u"m_Target") = nullptr;
            e.Ask(request);
        }
        void EndShade(const Ending& e) // 82CD8F58
        {
            for (const char16_t* list : { u"m_FunctionAppliedOnDistance", u"m_FunctionAppliedOnDistanceForGameSpeed", u"m_FunctionAppliedOnHealthPercentage", u"m_FunctionAppliedOnDistanceForDrainingPerSecond" })
                e.EndAll(list);
            if (e.Flag(u"m_Killed"))
                return;
            ScriptObject& command = e.New(u"SHGameAI.SHAICommandShaderValue"); // 82CB0478
            Field<ScriptName>(e.m, command, u"m_ID") = e.m.NameFrom(u"ShadeCloseToMe");
            Field<float>(e.m, command, u"m_FloatValue1") = 0.0f, Field<bool>(e.m, command, u"m_BoolValue1") = false;
            e.Command(command);
        }

        // ---- What a mind remembers ----

        enum MemoryStep : uint8_t { kSet = 0, kForget = 1 };

        void SetMemory(const Ending& e, uint8_t how) // 82CD6270
        {
            ScriptObject* const memory = e.In(u"m_Memory");
            if (!memory || how > kForget)
                return;
            ScriptObject* what = nullptr;
            if (how == kSet)
            {
                what = e.In(u"m_CustomObject") ? e.In(u"m_CustomObject") : &e.self;
                if (e.Flag(u"m_UseMeAsCustomObjectRequired"))
                    what = Field<ScriptObject*>(e.m, e.Now(), u"m_Me");
            }
            e.Keep(*memory, e.Name(u"m_MemoryTag"), what);
        }

        void KeepNumber(const Ending& e, ScriptObject& memory, ScriptName name, float value) // 82CA1A48
        {
            ScriptObject* number = As(e.m, KeptInMind(e.m, e.state, memory, name), u"SHGameAI.SHAIHolderFloat");
            if (!number)
                number = &e.New(u"SHGameAI.SHAIHolderFloat");
            Field<float>(e.m, *number, u"m_Value") = value;
            e.Keep(memory, name, number);
        }
        void StampTime(const Ending& e, uint8_t how) // 82CD7850
        {
            ScriptObject* const memory = e.In(u"m_Memory");
            if (!memory)
                return;
            if (how == kSet) // 82CF5C50
            {
                const float more = Draw(e.m, Inside(e.m, e.self, u"m_ActualTimeModifier"));
                KeepNumber(e, *memory, e.Name(u"m_MemoryTag"), Field<float>(e.m, e.The(WorldInfo(e.state)), u"TimeSeconds") + more);
            }
            else if (how == kForget)
                e.Keep(*memory, e.Name(u"m_MemoryTag"), nullptr);
        }
        void Calculate(const Ending& e, const char16_t* when) // 82CD6698
        {
            enum Rounding : uint8_t { kDown = 1, kNearest = 2 };
            enum Operation : uint8_t { kFirst, kAdd, kSubtract, kMultiply, kDivide, kPower, kRoot, kSize };
            ScriptObject* const memory = e.In(u"m_Memory");
            if (!e.Flag(when) || !memory)
                return;
            const auto number = [&](const char16_t* name) { return Field<float>(e.m, e.self, name); };
            const auto rounded = [&](float v) { // 82CD6600
                const uint8_t how = Field<uint8_t>(e.m, e.self, u"m_Arithmetic");
                return how == kDown ? float(WholeNumber(v)) : how == kNearest ? float(WholeNumber(float(std::floor(double(v + 0.5f))))) : v;
            };
            const auto operand = [&](bool given, const char16_t* value, const char16_t* name, const char16_t* chance) {
                float v = 0.0f;
                if (given)
                    v = number(value);
                else if (ScriptObject* const known = As(e.m, KeptInMind(e.m, e.state, *memory, e.Name(name)), u"SHGameAI.SHAIHolderFloat"))
                    v = Field<float>(e.m, *known, u"m_Value");
                if (const float most = number(chance); most != 0.0f)
                    v = MulAdd(float(e.m.random.Next()) * (most + most), 0x1.0002p-15f, -most) + v; // 82463C90
                return rounded(v);
            };
            const float a = operand(e.Flag(u"showOperandLeft"), u"m_OperandLeft", u"m_OperandLeftMemoryTag", u"m_OperandLeftRandomize");
            const float b = operand(e.Flag(u"showOperandRight"), u"m_OperandRight", u"m_OperandRightMemoryTag", u"m_OperandRightRandomize");
            float result = 0.0f;
            switch (Field<uint8_t>(e.m, e.self, u"m_Operation"))
            {
            case kFirst: result = a; break;
            case kAdd: result = b + a; break;
            case kSubtract: result = a - b; break;
            case kMultiply: result = b * a; break;
            case kDivide: result = b == 0.0f ? 0.0f : a / b; break;
            case kPower: result = float(Exp(double(float(Log(double(a)))) * double(b))); break;
            case kRoot: result = a < 0.0f ? 0.0f : std::sqrt(a); break;
            case kSize: result = std::fabs(a); break;
            default: break;
            }
            KeepNumber(e, *memory, e.Name(u"m_ResultMemoryTag"), rounded(result));
        }

        // ---- The player ----

        void MayJump(const Ending& e) { Field<bool>(e.m, e.Now(), u"m_CanJump") = true; }

        void EndReactions(const Ending& e) // 82CBDB50, and function 304 of SHGameAI.PlayerComplexReaction
        {
            e.Each(u"m_AllowedComplexReaction", [&](ScriptObject& reaction) {
                if (Is(e.m, reaction, u"SHGameAI.PlayerComplexReactionGetOverStun")) // 82CBF1C8
                    Field<float>(e.m, reaction, u"m_LastStunEnd") = Field<float>(e.m, e.Now(), u"m_Time"), MayJump(e);
                else if (Is(e.m, reaction, u"SHGameAI.PlayerComplexReactionLookAtInterestingPoint")) // 82CBF240
                {
                    if (ScriptObject* const request = Field<ScriptObject*>(e.m, reaction, u"m_LookAtRequest"))
                        e.Status(e.The(request)) = kFailed;
                }
                else if (Is(e.m, reaction, u"SHGameAI.PlayerComplexReactionTakeout")) // 82CC0178
                {
                    const ScriptName name = e.m.NameFrom(u"AI_MemTag_TakeMeOutOfHidespot");
                    e.Keep(e.Memory(), name, nullptr);
                    ScriptObject& forget = MemoryRequest(e.m, e.state, name, nullptr);
                    ScriptObject& tell = e.New(u"SHGameAI.SHAIServiceRequestExternal"); // it is not used
                    Field<ScriptObject*>(e.m, tell, u"m_RequestToPass") = &forget, Field<ScriptObject*>(e.m, tell, u"m_Target") = nullptr;
                    const auto part = [&](const char16_t* one) -> ScriptObject& { return e.The(Field<ScriptObject*>(e.m, reaction, one)); };
                    e.Status(part(u"m_TakeOutRequest")) = 3;
                    e.Status(part(u"m_MemoryInsertRequest")) = kFailed, e.Status(part(u"m_HelperRequest")) = kFailed;
                    ScriptObject& command = e.New(u"SHGameAI.SHAICommandRequest"); // 82CB1408
                    Field<ScriptObject*>(e.m, command, u"m_ServiceRequest") = &part(u"m_HelperRequest"), Field<uint8_t>(e.m, command, u"m_TargetType") = 0;
                    e.Command(command);
                }
            });
        }
        void UsualKeys(const Ending& e, bool tilt = false) // what the buttons do is as before
        {
            ScriptObject& rules = e.New(u"SHGameAI.SHAIServiceRequestSetInputRules");
            Field<uint8_t>(e.m, rules, u"m_Operation") = 0;
            if (tilt)
                Field<bool>(e.m, rules, u"m_RequiredPS3TiltLeftRight") = Field<bool>(e.m, rules, u"m_RequiredPS3TiltForwardBackward") = false;
            e.Ask(rules);
        }
        void EndScreamer(const Ending& e) // 82CBCE30
        {
            if (!e.Flag(u"m_CombatEnded"))
                UsualKeys(e);
            EndReactions(e);
        }
        void EndCombatAnimation(const Ending& e) // 82CCBFE0
        {
            if (e.Flag(u"m_CombatEnded"))
                return;
            ScriptObject& command = Animation(e, u"SHGameAI.SHAICommandBodyAnim", e.m.NameFrom(u"CloseCombatEndLooser"));
            e.Command(command), Hold(e.m, e.Place(u"m_MainCommand"), &command), e.Flag(u"m_CombatEnded") = true;
        }
        void EndSettings(const Ending& e) // 82CC7B40
        {
            const ScriptArray& all = Field<ScriptArray>(e.m, e.self, u"m_Setting");
            const ObjectVariable& element = ElementOf(e.m, e.self, u"m_Setting");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const condition = *reinterpret_cast<ScriptObject**>(all.data + size_t(i) * element.element_size))
                    e.End(condition);
        }

        void EndContest(const Ending& e) // 82CC4CF0
        {
            const auto goes_on = [&](ScriptObject& part) { return e.Status(part) == kGoesOn || e.Status(part) == kEnds; };
            if (ScriptObject& contest = e.Needed(u"m_Contest"); goes_on(contest))
                UsualKeys(e), e.End(&contest);
            for (const char16_t* list : { u"m_ContestWinningCondition", u"m_ContestLoosingCondition", u"m_ContestCancelCondition" })
                e.EndAll(list);
            ScriptObject& film = e.Needed(u"m_Animation");
            if (goes_on(film))
                e.End(&film);
            ScriptObject* const other = e.In(u"m_Instigator");
            if (!other)
                return;
            const bool won = Field<bool>(e.m, film, u"m_Winner"), canceled = Field<bool>(e.m, film, u"m_Canceled");
            ScriptObject& tell = e.New(u"SHGameAI.SHAICommandInformAboutActionStatus"); // 82CB1178
            Field<ScriptObject*>(e.m, tell, u"m_Target") = other;
            Field<ScriptName>(e.m, tell, u"m_ActionName") = e.m.NameFrom(won ? u"End Success" : canceled ? u"End Cancel" : u"End Fail");
            Field<ScriptName>(e.m, tell, u"m_ActionStatus") = e.m.NameFrom(u"FinishContest");
            e.Command(tell);
        }
        void EndContestFilm(const Ending& e) // 82CC50C8
        {
            ScriptObject& memory = e.Memory();
            const ScriptName tag = e.Name(u"m_WinnerMemTag");
            if (e.Flag(u"m_Winner") && tag != ScriptName{})
                e.Keep(memory, tag, Field<ScriptObject*>(e.m, e.Now(), u"m_Me"));
        }
        void EndContestFilmOf(const Ending& e) { e.EndAll(u"m_IntensityToProgressConversion"), EndContestFilm(e); } // 82CC5370, 82CC5E50, 82CC5FC0
        void EndContestSpeed(const Ending& e) { e.GiveUp(u"m_ControlCommand"), EndContestFilmOf(e); }                // 82CC5BD8
        void EndContestBlend(const Ending& e) // 82CC56F0
        {
            e.GiveUp(u"m_ControlCommand");
            ScriptObject& memory = e.Memory();
            for (const char16_t* note : { u"m_ContestStartNotification", u"m_ContestEndNotification" })
                if (e.Name(note) != ScriptName{})
                    e.Keep(memory, e.Name(note), nullptr);
            EndContestFilmOf(e);
        }

        // ---- All of them ----

        const std::unordered_map<std::u16string, End>& Ends()
        {
            static const std::unordered_map<std::u16string, End> all = [] {
                std::unordered_map<std::u16string, End> ends;
                const auto put = [&](std::initializer_list<const char16_t*> classes, End end) {
                    for (const char16_t* cls : classes)
                        ends.emplace(cls, end);
                };
                put({ u"AIBrain" }, EndBrain);
                put({ u"AITacticalLayerSimple" }, EndTactics);
                put({ u"AIActionLayerComplexMapping", u"AIActionLayerSimple", u"AIActionLayerSimpleMapping", u"AIActionLayerState" }, EndActionLayer);
                put({ u"AIServiceLayerSimple" }, [](const Ending& e) { e.EndAll(u"m_ServiceBackup"); }); // 82A7B0F8
                put({ u"AIBehaviourDesireHolder", u"AIBehaviourDesireHolderTerminating", u"AIDesireComposite" }, [](const Ending& e) { e.EndAll(u"m_SubDesires"); }); // 82A7B0F8, 82A793B0

                put({ u"AIActionMulti", u"AIActionParallel", u"AIActionSerial" }, EndActions); // 82A77BB0
                put({ u"AIActionNot" }, EndNot);
                put({ u"AIActionFollowPath", u"AIActionRequest", u"SHAIActionAnimRequestID", u"SHAIActionBodyAnimRequestID", u"SHAIActionHandsAnimRequestID", u"SHAIActionSpecialAnimRequestID", u"SHAIActionSpeech" }, EndRequest);
                put({ u"SHAIActionFollowPathComplex" }, EndPath);
                put({ u"SHAIActionRequest" }, EndServiceRequest);

                put({ u"SHAIServiceResources", u"SHAIServiceResourcesAnneMarie", u"SHAIServiceResourcesBogeyman", u"SHAIServiceResourcesBossWheelman", u"SHAIServiceResourcesFerryman", u"SHAIServiceResourcesFlirt",
                        u"SHAIServiceResourcesMiner", u"SHAIServiceResourcesNapier", u"SHAIServiceResourcesPlayer", u"SHAIServiceResourcesPrisoner", u"SHAIServiceResourcesScreamer", u"SHAIServiceResourcesSewell",
                        u"SHAIServiceResourcesShadowDoll" },
                    EndResources);
                put({ u"SHAIGlobalServiceMemory", u"SHAIServiceMemory", u"SHAIServiceMemoryBase" }, EndMemory);
                put({ u"SHAIServiceState" }, EndState);
                put({ u"SHAIServicePathFollowing" }, LeavePath);
                put({ u"SHAIServicePathFollowingSteering", u"SHAIServicePathFollowingSteering2" }, EndSteering);
                put({ u"SHAIServiceInput" }, EndInput);
                put({ u"SHAIServiceNavigation" }, [](const Ending& e) { e.Refuse(u"m_NewRequests"), e.Refuse(u"m_Requests"); });                // 82CFA330
                put({ u"AIServiceScriptControl" }, [](const Ending& e) { e.Refuse(u"m_NewRequests"), e.Refuse(u"m_LongTimeRequests"); });         // 82CE0400
                put({ u"SHAIGlobalServiceNavigation", u"SHAIServiceCollectLocalInformation" }, [](const Ending& e) { e.Refuse(u"m_Requests"); }); // 82CF8DC0, 82CE0BA8
                put({ u"SHAIGlobalServiceSpaceDivision", u"SHAIGlobalServiceAttackerSelection", u"SHAIServiceDebug" }, [](const Ending& e) { e.Refuse(u"m_NewRequests"); }); // 82CF8E18, 82CF5FA0, 82CE12D0
                put({ u"SHAIGlobalServiceDynamicSpawning" }, EndSpawning);

                put({ u"SHAIStateMemDataPresent", u"SHAIStateMemObjectNumber", u"SHAIStateMemTypedAgentPresent", u"SHAIStateMemTypedDataCompare_Float", u"SHAIStateMemTypedDataPresent", u"SHAIStateMemoryBase", u"SHAIStateTimeStampExpired" },
                    [](const Ending& e) { e.In(u"m_Memory") = nullptr; }); // 82CF23C8
                put({ u"SHAIStateReserveEnemy" }, [](const Ending& e) { e.TakeBack(u"m_ReservationRequest", true); }); // 82CF4080
                put({ u"SHAIStateEnemyState" }, EndEnemyState);
                put({ u"AIDesireEnvelope", u"AIDesireEnvelopeNegate", u"AIDesireEnvelopeSleepAfterTermination", u"AIDesireEnvelopeTimeLimited", u"SHAIDesireEnvelopeCloseCombat", u"SHAIDesireEnvelopeEnemyClose", u"SHAIDesireEnvelopeFollow",
                        u"SHAIDesireEnvelopeFollowEnemy", u"SHAIDesireEnvelopeFollowLeader", u"SHAIDesireEnvelopeHasWeapon", u"SHAIDesireEnvelopePlayerIdle", u"SHAIDesireEnvelopeStepAsideFriend" },
                    [](const Ending& e) { e.End(u"m_InnerDesire"); }); // 82A79878
                put({ u"AIDesireEnvelopeIsInState", u"AIDesireEnvelopePreffereIf" }, [](const Ending& e) { e.EndAll(u"m_MyStates"), e.End(u"m_InnerDesire"); }); // 82A79B20
                put({ u"AIDesireSimple" }, [](const Ending& e) { // 82A795D8, 82A796B8
                    if (ScriptObject& behaviour = e.Needed(u"m_AssociatedBehaviour"); e.Status(behaviour) == kGoesOn)
                        e.End(&behaviour);
                });
                put({ u"AIStateAnd", u"AIStateOr", u"AIStateIsInStateForTimePeriod", u"AIStateLimitedValidity", u"AIStateLimitedValidityInTime", u"SHAIStateClause" }, [](const Ending& e) { e.EndAll(u"m_MyStates"); }); // 82AB5268
                put({ u"SHAIDesireEnvelopeTakeOutFromHidespotPossible" }, [](const Ending& e) { e.TakeBack(u"m_RequestInteraction", false), e.End(u"m_InnerDesire"); }); // 82CD9A60

                put({ u"SHAIBehaviourAvoidEnemy", u"SHAIBehaviourBlind", u"SHAIBehaviourFindWeapon", u"SHAIBehaviourFlirtCombatFlee", u"SHAIBehaviourGeneralCombatCloseContest", u"SHAIBehaviourGeneralCombatMedium", u"SHAIBehaviourGeneralDefend",
                        u"SHAIBehaviourGeneralNonCombatEnemyClose", u"SHAIBehaviourGeneralNonCombatReposition", u"SHAIBehaviourGeneralNonCombatScared", u"SHAIBehaviourMoveToSpecificNP", u"SHAIBehaviourNapierMoveTo", u"SHAIBehaviourPatrol",
                        u"SHAIBehaviourRoofMovement", u"SHAIBehaviourScreamer_Idle", u"SHAIBehaviourScreamerNonCombatEnemyClose", u"SHAIBehaviourScreamerNonCombatReposition", u"SHAIBehaviourScreamerNonCombatScared",
                        u"SHAIBehaviourScreamerNonCombatWait", u"SHAIBehaviourGeneralCombatFar", u"SHAIBehaviourFlirtCombatFar", u"SHAIBehaviourScreamerCombatFar", u"SHAIBehaviourScreamerCombatMedium" },
                    [](const Ending& e) { e.GiveUp(u"m_Command"); }); // 82CD4848, 82CD3AD8, 82CCCDF8, 82CCD0C0
                put({ u"SHAIBehaviourTakeOut" }, [](const Ending& e) { e.GiveUp(u"m_MainCommand"); });
                put({ u"SHAIBehaviourFollow", u"SHAIBehaviourFollowActor", u"SHAIBehaviourFollowEnemy", u"SHAIBehaviourFollowLeader", u"SHAIBehaviourFollowSphereOfInfluence", u"SHAIBehaviourGeneralCircleAroundEnemy" }, EndFollowing);
                put({ u"SHAIBehaviourGeneralNonCombatEnemyMet", u"SHAIBehaviourScreamerNonCombatEnemyMet" }, EndMeeting);
                put({ u"SHAIBehaviourFightMelee" }, EndMelee);
                put({ u"SHAIBehaviourScreamer_Combat" }, [](const Ending& e) { e.GiveUp(u"m_CommandAttack"), e.GiveUp(u"m_CommandSecondary"); }); // 82CCBDF8
                put({ u"SHAIBehaviourScreamerCombatClose", u"SHAIBehaviourGeneralCombatClose" }, [](const Ending& e) { // 82CCCB10, 82CD3508
                    e.GiveUp(u"m_CommandAttack"), e.GiveUp(u"m_CommandSecondaryRun"), e.GiveUp(u"m_CommandSecondaryObserve");
                    if (Is(e.m, e.self, u"SHGameAI.SHAIBehaviourGeneralCombatClose"))
                        e.In(u"m_RequestPathFinding") = nullptr;
                });
                put({ u"SHAIBehaviourGeneralNonCombatWaitAndTurn" }, [](const Ending& e) { e.GiveUp(u"m_CommandLook"), e.GiveUp(u"m_CommandTurn"); }); // 82CD4D40
                put({ u"SHAIBehaviourPatrolAction" }, EndPatrolAction);
                put({ u"SHAIBehaviourUseAP" }, EndUsingPlace);
                put({ u"SHAIBehaviourCreateAndTickBehaviourFromMemory" }, EndFromMemory);
                put({ u"SHAIBehaviourEntitiesAroundMe" }, [](const Ending& e) { e.Needed(u"m_EntitiesRequest"), e.TakeBack(u"m_EntitiesRequest", true); }); // 82CD56D8
                put({ u"SHAIBehaviourExecuteCommand" }, EndExecuting);
                put({ u"SHAIBehaviourScriptDriven" }, [](const Ending& e) { FailAll(e, u"m_ScriptCommands"); }); // 82CD6218
                put({ u"SHAIBehaviourSetMemoryData" }, [](const Ending& e) { SetMemory(e, Field<uint8_t>(e.m, e.self, u"m_OperationTerminate")); });                                               // 82CD6388
                put({ u"SHAIBehaviourSetMemoryFloatData" }, [](const Ending& e) { Calculate(e, u"m_OperationOnTerminate"); }); // 82CD6900
                put({ u"SHAIBehaviourSetState" }, EndSettingState);
                put({ u"SHAIBehaviourTimeStamp" }, [](const Ending& e) { StampTime(e, Field<uint8_t>(e.m, e.self, u"m_OperationTerminate")); });                                                                                         // 82CD7958
                put({ u"SHAIBehaviourSelectLeavePoint" }, [](const Ending& e) { e.Refuse(u"m_PathRequests"), e.Empty(u"m_PathRequests"); });           // 82CD7E88
                put({ u"SHAIBehaviourApplyForGroup" }, [](const Ending& e) { e.TakeBack(u"m_Request", true); });                                       // 82CD8330
                put({ u"SHAIBehaviourApplyForGroupPosition" }, EndPositionRequest);
                put({ u"SHAIBehaviourShadeClose" }, EndShade);
                put({ u"SHAIBehaviourFSM", u"SHAIBehaviourFSMTest" }, [](const Ending&) { throw NotWritten("how a behaviour of states ends"); }); // 82CD0320

                put({ u"SHAIBehaviourPlayerNormal" }, [](const Ending& e) { e.TakeBack(u"m_LookAtRequest", false); }); // 82CB55C0
                put({ u"SHAIBehaviourPlayerPeeking" }, MayJump);                                                       // 82CB5818
                put({ u"SHAIBehaviourPlayerStunned" }, [](const Ending& e) { Field<float>(e.m, e.self, u"m_LastStunEnd") = Field<float>(e.m, e.Now(), u"m_Time"), MayJump(e); }); // 82CB5C40
                put({ u"SHAIBehaviourDoor" }, [](const Ending& e) { e.EndIfThere(u"m_StopPeekingState"), e.EndIfThere(u"m_FastOpenState"); });                                    // 82CBC9A0
                put({ u"SHAIBehaviourPlayerCustomizable", u"SHAIBehaviourPlayerActionPoint", u"SHAIBehaviourPlayerScriptedInput" }, EndReactions);                               // 82CBE1B8
                put({ u"SHAIBehaviourPlayerScriptedInputFinish", u"SHAIBehaviourPlayerScriptedInputForce", u"SHAIBehaviourPlayerScriptedInputSearchingInRadius", u"SHAIBehaviourPlayerScriptedInputSequence" },
                    [](const Ending& e) { e.In(u"m_CurrentData") = nullptr, EndReactions(e); }); // 82CC30A0
                put({ u"SHAIBehaviourPlayerCombatScreamer2" }, EndScreamer);
                put({ u"SHAIBehaviourPlayerCustomizableWithInputMapping" }, [](const Ending& e) { UsualKeys(e), EndReactions(e); }); // 82CC7170
                put({ u"SHAIBehaviourPlayerLockOnEnemy" }, [](const Ending& e) { e.Command(Animation(e, u"SHGameAI.SHAICommandSpecialAnim", e.Name(u"m_EndRetargeting"))); }); // 82CC7610
                put({ u"SHAIBehaviourPlayerCustomizable2" }, EndSettings);
                put({ u"SHAIBehaviourScreamerCombatPlayer" }, EndCombatAnimation);
                put({ u"SHAIBehaviourPlayerContest" }, EndContest);
                put({ u"SHAIBehaviourPlayerContestAnimate" }, EndContestFilm);
                put({ u"SHAIBehaviourPlayerContestAnimateBlend2Looped", u"SHAIBehaviourPlayerContestAnimateSpeedLooped", u"SHAIBehaviourPlayerContestAnimateVirtualProgress" }, EndContestFilmOf);
                put({ u"SHAIBehaviourPlayerContestAnimateBlend2NonLooped" }, EndContestBlend);
                put({ u"SHAIBehaviourPlayerContestAnimateSpeed" }, EndContestSpeed);
                put({ u"SHAIBehaviourPlayerContestConditionActualIntensity" }, [](const Ending& e) { e.EndAll(u"m_IntensityConversion"); }); // 82CC6090
                put({ u"SHAIBehaviourPlayerContestConditionAIState" }, [](const Ending& e) { e.EndIfThere(u"m_State"); });                   // 82CC6228
                put({ u"SHAIBehaviourPlayerContestConditionClause" }, [](const Ending& e) { e.EndAll(u"m_Conditions"); });                   // 82CC6390
                put({ u"SHAIBehaviourHolderCustomInputMapping" }, [](const Ending& e) { UsualKeys(e, true), EndTogether(e.m, e.state, e.self); }); // 82CC7438
                return ends;
            }();
            return all;
        }
    }

    void LeavePart(ScriptMachine& m, ScriptObject& part)
    {
        const auto its = [&](const char16_t* name) { return Field<ScriptObject*>(m, part, name); };
        const auto needed = [&](ScriptObject* o) -> ScriptObject& { return o ? *m.Use(o) : throw ScriptError("a mind that is left without one of its parts"); };
        if (Is(m, part, u"OurGameAI.AIBrain")) // 82A79208
            for (const char16_t* layer : { u"m_StrategicLayer", u"m_TacticalLayer", u"m_ActionLayer" })
                LeavePart(m, needed(its(layer)));
        else if (Is(m, part, u"SHGameAI.SHAIBehaviourDoor") && its(u"m_StopPeekingState")) // 82CBCAB8 asks for the same one twice
            LeavePart(m, needed(its(u"m_StopPeekingState"))), LeavePart(m, needed(its(u"m_FastOpenState")));
        Field<ScriptObject*>(m, part, u"m_BrainWrapper") = nullptr;
        for (const char16_t* cls : { u"OurGameAICommon.AIStateAnd", u"OurGameAICommon.AIStateOr", u"OurGameAICommon.AIStateIsInStateForTimePeriod", u"OurGameAICommon.AIStateLimitedValidity", u"OurGameAICommon.AIStateLimitedValidityInTime",
                 u"SHGameAI.SHAIStateClause" })
            if (IsJust(m, part, cls)) // 82AB5300
                for (int32_t i = 0; i < Field<ScriptArray>(m, part, u"m_MyStates").count; i++)
                    LeavePart(m, needed(At(Field<ScriptArray>(m, part, u"m_MyStates"), i)));
    }

    void ChangeMemory(ScriptMachine& m, EngineState& state, ScriptObject& behaviour, const char16_t* when)
    {
        const Ending e{ m, state, behaviour };
        if (Is(m, behaviour, u"SHGameAI.SHAIBehaviourSetMemoryFloatData")) // 82CD6860, 82CD68A8
            return Calculate(e, when == std::u16string_view(u"m_OperationActivate") ? u"m_OperationOnActivate" : u"m_OperationOnProcess");
        const uint8_t how = Field<uint8_t>(m, behaviour, when);
        Is(m, behaviour, u"SHGameAI.SHAIBehaviourTimeStamp") ? StampTime(e, how) : SetMemory(e, how);
    }

    void GiveCommand(ScriptMachine& m, ScriptObject& part, ScriptObject* command, CommandStatus status)
    {
        const auto needed = [&](ScriptObject& of, const char16_t* name) -> ScriptObject& {
            ScriptObject* const o = Field<ScriptObject*>(m, of, name);
            return o ? *m.Use(o) : throw ScriptError("a command without a body that could do it");
        };
        ScriptObject& tactics = needed(needed(needed(part, u"m_BrainWrapper"), u"m_Brain"), u"m_TacticalLayer");
        if (!Is(m, tactics, u"OurGameAI.AITacticalLayerSimple"))
            throw NotWritten("commands for another kind of layer");
        HeldCommand one(m, command, status);
        LookAfter(m, one.Place());
        ScriptArray& all = Field<ScriptArray>(m, tactics, u"m_TAICommandContainer"); // 82A79E90
        InsertInArray(ElementOf(m, tactics, u"m_TAICommandContainer"), all, all.count, 1);
        Hold(m, CommandPlace(InList(m, tactics, u"m_TAICommandContainer", all, all.count - 1)), one.Place().command, one.Place().status);
    }

    bool EndPart(ScriptMachine& m, EngineState& state, ScriptObject& part)
    {
        const auto end = Ends().find(std::u16string(m.Program().Name(m.Use(&part)->type->id)));
        if (end == Ends().end())
            return false;
        end->second(Ending{ m, state, part });
        return true;
    }

    namespace
    {
        ScriptObject& Half(ScriptMachine& m, ScriptObject& mind, const char16_t* name)
        {
            ScriptObject* const o = Field<ScriptObject*>(m, mind, name);
            return o ? *m.Use(o) : throw ScriptError("a mind that ends without its brain or services");
        }
    }

    void EndMind(ScriptMachine& m, EngineState& state, ScriptObject& mind)
    {
        if (Is(m, mind, u"SHGameAI.SHAIManager")) // 82CDA650
        {
            ResizeArray(ElementOf(m, mind, u"m_ObjectPool"), Field<ScriptArray>(m, mind, u"m_ObjectPool"), 0);
            constexpr uint8_t kPlayer = 1;
            ScriptArray& agents = Field<ScriptArray>(m, mind, u"m_ObjectAgents");
            ScriptObject* player = nullptr; // who alone is still known afterwards
            for (int32_t i = 0; i < agents.count; i++)
                if (ScriptObject* const one = As(m, At(agents, i), u"SHGameAI.AIAgentPawn"); one && Field<uint8_t>(m, *one, u"m_AgentPawnType") == kPlayer)
                    player = one;
            ResizeArray(ElementOf(m, mind, u"m_ObjectAgents"), agents, 0);
            if (player)
                Append(m, mind, u"m_ObjectAgents", player);
        }
        if (state.thoughts == &mind && Is(m, mind, u"OurGameAI.AIManager")) // 82A7C000
            state.thoughts = nullptr;
        for (const char16_t* name : { u"m_Brain", u"m_Services" })
            Finish(m, state, Half(m, mind, name));
        Field<uint8_t>(m, mind, u"m_Status") = kGone;
    }

    void StopMind(ScriptMachine& m, EngineState& state, ScriptObject& mind)
    {
        uint8_t& status = Field<uint8_t>(m, mind, u"m_Status");
        if (status == kGoesOn || status == kEnds)
            EndMind(m, state, mind);
        else if (status != 0)
            status = kGone;
    }

    void LeaveMind(ScriptMachine& m, ScriptObject& mind)
    {
        if (Field<uint8_t>(m, mind, u"m_Status") == 0)
            return;
        for (const char16_t* name : { u"m_Brain", u"m_Services" })
            LeavePart(m, Half(m, mind, name));
        for (const char16_t* name : { u"m_Brain", u"m_Services", u"m_Bridge" })
            Field<ScriptObject*>(m, mind, name) = nullptr;
        Field<uint8_t>(m, mind, u"m_Status") = 0;
    }

    void RegisterMindEnds(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"OurGameAI.AIBrainWrapper.Terminate", [&state](NativeCall& call) { StopMind(call.machine, state, *call.self); });
        machine.Register(u"OurGameAI.AIBrainWrapper.Deinitialize", [](NativeCall& call) { LeaveMind(call.machine, *call.self); });
    }
}
