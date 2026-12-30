#include "mind_actions.h"
#include "../core/scalar_math.h"
#include "ai_orders.h"
#include "conditions.h"
#include "mind_parts.h"
#include "minds.h"
#include "thinking.h"

#include <cmath>
#include <iterator>
#include <list>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        enum Life : uint8_t { kBegins = 1, kGoesOn = 2, kEnds = 3, kGone = 4 };
        enum RequestLife : uint8_t { kIsAsked = 1, kIsOver = 2, kIsRefused = 3 }; // m_Status of an OurGameAI.AIRequest

        // An action and what it has to do with
        struct Action
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& self;

            uint8_t& Life() const { return Field<uint8_t>(m, self, u"m_Status"); }
            CommandPlace Main() const { return CommandPlace(Inside(m, self, u"m_MainCommand")); }
            ScriptObject& Command(const char16_t* cls) const { return The(m, As(m, Main().command, cls)); }
            Mind Of() const { return Mind{ m, self }; }
            float Now() const { return Field<float>(m, Of().State(), u"m_Time"); }
            void Succeed() const { Native::Succeed(m, Main()); }
            void Fail() const { GiveUp(m, Main()); }
            void Ends(bool well) const { well ? Succeed() : Fail(), Life() = kEnds; }
            void Ask(ScriptObject& request) const { PassToService(m, Needed(m, self, u"m_BrainWrapper"), request); }
        };

        ScriptObject*& FirstIn(ScriptArray& list) { return reinterpret_cast<ScriptObject**>(list.data)[0]; }
        void PutFirst(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject& one) // 82477850
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            InsertInArray(ElementOf(m, o, list), all, 0, 1), FirstIn(all) = &one;
        }

        // ---- Parts of the body ----

        // 82A7B200, 82CE21C8, 82CECE70: what may be locked, by its name
        ScriptObject* PartOfBody(ScriptMachine& m, ScriptObject& resources, ScriptName name)
        {
            const auto any = [&](std::initializer_list<const char16_t*> names) -> ScriptObject* {
                for (const char16_t* one : names)
                    if (m.NameFrom(one) == name)
                        return &Needed(m, resources, (u"m_" + std::u16string(one)).c_str());
                return nullptr;
            };
            ScriptObject* part = any({ u"Aiming", u"DirHands", u"DirHead", u"DirBody", u"Position", u"AnimHands", u"AnimHead", u"AnimBody", u"Speech" });
            if (!part && Is(m, resources, u"SHGameAI.SHAIServiceResources"))
                part = any({ u"Move", u"Velocity", u"PosHead", u"PosHands", u"PosBody", u"AnimInjury" });
            if (!part && Is(m, resources, u"SHGameAI.SHAIServiceResourcesPlayer"))
                part = any({ u"CameraZooming", u"CameraReverting", u"Strafing", u"Running", u"Blocking" });
            return part;
        }

        // Function 340: those that an action needs for itself
        std::vector<ScriptName> PartsFor(ScriptMachine& m, ScriptObject& action)
        {
            if (Is(m, action, u"SHGameAI.SHAIActionBodyAnimRequestID")) // 82CB99F8
                return { m.NameFrom(u"AnimBody"), m.NameFrom(u"AnimInjury") };
            if (Is(m, action, u"SHGameAI.SHAIActionHandsAnimRequestID")) // 82CBA170
                return { m.NameFrom(u"AnimHands"), m.NameFrom(u"AnimInjury") };
            if (Is(m, action, u"SHGameAI.SHAIActionSpeech")) // 82CBA670
                return { m.NameFrom(u"Speech") };
            if (Is(m, action, u"SHGameAI.AIActionFollowPath") || Is(m, action, u"SHGameAI.SHAIActionMoveStop")) // 82CB98C0
                return { m.NameFrom(u"Move") };
            if (Is(m, action, u"SHGameAI.SHAIActionPlayerMove")) // 82CBA950
                return { m.NameFrom(u"Move"), m.NameFrom(u"Velocity") };
            if (Is(m, action, u"SHGameAI.SHAIActionDoSomethingAt")) // 82CB9CC8
                return { Field<ScriptName>(m, action, u"m_DirResourceName") };
            if (Is(m, action, u"OurGameAI.AIActionTest")) // 82A750B8
                throw NotWritten("an action for tests");
            return {};
        }

        ScriptObject& Body(ScriptMachine& m, ScriptObject& action) { return The(m, Mind{ m, action }.Find(u"Resources", u"OurGameAI.AIServiceResources")); }

        // 82A7B680, 82A7B6E0
        void Unlock(ScriptMachine& m, ScriptObject& part, ScriptObject& action)
        {
            ScriptObject*& owner = Field<ScriptObject*>(m, part, u"m_KeyOwner");
            if (Is(m, part, u"OurGameAI.AIResourceRequestHolder"))
                if (ScriptObject* const goes_on = m.Use(Field<ScriptObject*>(m, part, u"m_Act")); goes_on && Status(m, *goes_on) == kIsAsked && !Field<bool>(m, *goes_on, u"m_Interruptible"))
                    return;
            if (owner == &action)
                owner = nullptr;
        }
        void UnlockAll(ScriptMachine& m, ScriptObject& action) // 82A772C8
        {
            ScriptObject& body = Body(m, action);
            for (const ScriptName& name : PartsFor(m, action))
                if (ScriptObject* const part = PartOfBody(m, body, name); part && Field<ScriptObject*>(m, *part, u"m_KeyOwner")) // 82A7B5C0
                    Unlock(m, *part, action);
        }
        bool LockAll(ScriptMachine& m, ScriptObject& action) // 82A771A8
        {
            ScriptObject& body = Body(m, action);
            for (const ScriptName& name : PartsFor(m, action))
            {
                ScriptObject* const part = PartOfBody(m, body, name); // 82A7B518
                ScriptObject** const owner = part ? &Field<ScriptObject*>(m, *part, u"m_KeyOwner") : nullptr;
                if (!owner || (*owner && *owner != &action))
                    return UnlockAll(m, action), false;
                *owner = &action;
            }
            return true;
        }

        // What a part of the body is asked for from now on; the old request is no longer wanted
        void Replace(ScriptMachine& m, ScriptObject& holder, ScriptObject* request)
        {
            ScriptObject*& asked = Field<ScriptObject*>(m, holder, u"m_Req");
            if (ScriptObject* const old = m.Use(asked); old && Status(m, *old) == kIsAsked)
                Status(m, *old) = kIsRefused;
            asked = request;
        }

        // ---- Requests with a command ----

        ScriptObject& RequestWith(const Action& a) // 82D03C60, 82C8E908
        {
            ScriptObject& request = MakeThought(a.m, a.state, u"OurGameAI.AIRequestCommand");
            const CommandPlace main = a.Main();
            HeldCommand one(a.m, main.command, main.status);
            Hold(a.m, CommandPlace(Inside(a.m, request, u"m_Command")), one.Place().command, one.Place().status);
            return request;
        }
        ScriptObject& RequestAnimation(const Action& a) // function 348, 82CB98D0
        {
            ScriptObject& request = RequestWith(a);
            const bool own = Field<bool>(a.m, a.self, u"m_OverrideInterruptibleFlagRequired");
            Field<bool>(a.m, request, u"m_Interruptible") = own ? Field<bool>(a.m, a.self, u"m_Interruptible") : Field<bool>(a.m, The(a.m, a.Main().command), u"m_Interruptible");
            return *(Field<ScriptObject*>(a.m, a.self, u"m_MainRequest") = &request);
        }

        // ---- Several commands in one ----

        // 82A77738: each command that has not begun yet gets an action; those that are done go
        void GoOnWithSeveral(const Action& a)
        {
            ScriptMachine& m = a.m;
            std::list<HeldCommand> begun;
            HandOut(m, a.Command(u"OurGameAI.AICommandMulti"), begun);
            std::vector<ScriptObject*> all;
            if (LookAfter(m, a.Main()); !IsUnderWay(a.Main().status))
                a.Life() = kEnds;
            else
                for (HeldCommand& next : begun)
                {
                    HeldCommand one(m, next.Place().command, next.Place().status);
                    LookAfter(m, one.Place());
                    if (!IsUnderWay(one.Place().status))
                        continue;
                    HeldCommand copy(m, one.Place().command, one.Place().status);
                    all.push_back(&MakeAction(m, a.state, Needed(m, Needed(m, Needed(m, a.self, u"m_BrainWrapper"), u"m_Brain"), u"m_ActionLayer"), copy.Place()));
                }
            ScriptArray& before = Field<ScriptArray>(m, a.self, u"m_ActionsBeingProcessed");
            for (int32_t i = 0; i < before.count; i++)
                all.push_back(&The(m, At(before, i)));
            ResizeArray(ElementOf(m, a.self, u"m_ActionsBeingProcessed"), before, 0);
            for (ScriptObject* const one : all)
                TakeTurn(m, a.state, *one);
            for (ScriptObject* const one : all)
            {
                if (Status(m, *one) != kGone)
                {
                    InsertInArray(ElementOf(m, a.self, u"m_ActionsBeingProcessed"), before, before.count, 1);
                    reinterpret_cast<ScriptObject**>(before.data)[before.count - 1] = one;
                    continue;
                }
                const CommandPlace what(Inside(m, *one, u"m_MainCommand"));
                if (LookAfter(m, what); IsUnderWay(what.status))
                    GiveUp(m, what);
            }
        }

        // ---- Looking, turning and aiming at something ----

        bool Shorten(Vector& v) // 82343A08: to a length of 1
        {
            const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
            if (!(square > 1.0e-8f))
                return false;
            const float by = float(1.0 / std::sqrt(double(square)));
            v = { v.x * by, v.y * by, v.z * by };
            return true;
        }
        void BeginAiming(const Action& a) // 82CB9A40
        {
            const float now = a.Now();
            ScriptObject& command = a.Command(u"SHGameAI.SHAICommandDoSomethingAt");
            Field<float>(a.m, a.self, u"m_MinimalTime") = Field<float>(a.m, command, u"m_MinimalDuration") + now;
            Field<float>(a.m, a.self, u"m_MaximalTime") = Field<float>(a.m, command, u"m_MaximalDuration") + now;
        }
        void GoOnAiming(const Action& a) // 82CB9AF0
        {
            ScriptMachine& m = a.m;
            ScriptObject& target = Needed(m, a.Command(u"SHGameAI.SHAICommandDoSomethingAt"), u"m_Target");
            if (!IsThere(m, target))
            {
                a.Life() = kEnds;
                return;
            }
            const auto part = [&](const char16_t* name) -> ScriptObject& {
                return The(m, As(m, PartOfBody(m, a.Of().Resources(), Field<ScriptName>(m, a.self, name)), u"OurGameAI.AIResourceVector")); // 82D03D08
            };
            const Vector from = Field<Vector>(m, part(u"m_PosResourceName"), u"m_Act"), to = PlaceOf(m, target);
            Vector there{ to.x - from.x, to.y - from.y, to.z - from.z };
            Shorten(there);
            ScriptObject& direction = part(u"m_DirResourceName");
            Vector now = Field<Vector>(m, direction, u"m_Act");
            Field<Vector>(m, direction, u"m_Req") = there;
            if (Field<bool>(m, a.self, u"m_ZAxisIgnored"))
                now.z = there.z = 0.0f, Shorten(now), Shorten(there);
            const float time = a.Now();
            if (Field<float>(m, a.self, u"m_MinimalTime") < time && MulAdd(there.z, now.z, MulAdd(there.y, now.y, now.x * there.x)) > Field<float>(m, a.self, u"m_DotThresholdForSuccess"))
                a.Ends(true);
            else if (Field<float>(m, a.self, u"m_MaximalTime") < time)
                a.Ends(false);
        }

        // ---- Walking ----

        void BeginPath(const Action& a) // 82CB9838
        {
            ScriptObject& command = a.Command(u"SHGameAI.AICommandFollowPath");
            ScriptObject& path = Needed(a.m, command, u"m_Path");
            ScriptObject& request = MakeThought(a.m, a.state, u"SHGameAI.AIRequestFollowPath"); // 82CB1F20
            Field<ScriptObject*>(a.m, request, u"m_Path") = &path;
            Field<Vector>(a.m, request, u"m_Target") = Field<Vector>(a.m, path, u"m_Destination");
            Field<uint8_t>(a.m, request, u"m_Speed") = Field<uint8_t>(a.m, command, u"m_Speed");
            Replace(a.m, Needed(a.m, a.Of().Resources(), u"m_Move"), &request);
            Field<ScriptObject*>(a.m, a.self, u"m_MainRequest") = &request;
        }

        bool Fits(const Action& a, ScriptObject& rule, ScriptObject& path) // 82C9E4D0
        {
            ScriptMachine& m = a.m;
            const ScriptArray& points = Field<ScriptArray>(m, path, u"m_Points");
            const auto is = [&](ScriptObject* kind, int32_t point) {
                return IsComplete(m, The(m, kind)) && IsOfKind(m, a.state, *kind, As(m, Field<ScriptObject*>(m, The(m, At(points, point)), u"m_WrappedObject"), u"Engine.Actor"));
            };
            bool fits = true;
            if (Is(m, rule, u"SHGameAI.SHAIPathRuleFirstNPType")) // 82CFA010
                fits = points.count > 0 && is(Field<ScriptObject*>(m, rule, u"m_NPType"), 0);
            else if (Is(m, rule, u"SHGameAI.SHAIPathRuleNPTypes")) // 82CFA0B0
            {
                const ScriptArray& kinds = Field<ScriptArray>(m, rule, u"m_NPTypes");
                fits = points.count >= kinds.count;
                for (int32_t i = 0; i < kinds.count && fits; i++)
                    fits = is(At(kinds, i), i);
            }
            return fits != Field<bool>(m, rule, u"m_Negated");
        }
        ScriptObject* SpecialMove(const Action& a, ScriptObject* path) // 82CB9FC0
        {
            ScriptMachine& m = a.m;
            if (!path)
                return nullptr;
            const ScriptArray& points = Field<ScriptArray>(m, *m.Use(path), u"m_Points");
            for (int32_t i = 0; i < points.count; i++) // 82CDFA88
                if (!IsThere(m, The(m, At(points, i))))
                    return nullptr;
            for (int32_t i = 0; i < Field<ScriptArray>(m, a.self, u"m_SpecialActions").count; i++)
            {
                const Members one = InList(m, a.self, u"m_SpecialActions", Field<ScriptArray>(m, a.self, u"m_SpecialActions"), i);
                if (ScriptObject* const condition = m.Use(one.Get<ScriptObject*>(u"m_State")))
                    if (TakeTurn(m, a.state, *condition); !HoldsAsWanted(m, a.state, *condition))
                        continue;
                if (ScriptObject* const rule = m.Use(one.Get<ScriptObject*>(u"m_Rule")); !rule || Fits(a, *rule, *path))
                    return &MakeThoughtLike(m, a.state, The(m, one.Get<ScriptObject*>(u"m_Command")));
            }
            return nullptr;
        }

        void GoOnAsking(const Action& a) // 82AB4E08
        {
            const uint8_t how = Status(a.m, Needed(a.m, a.self, u"m_MainRequest"));
            if (how == kIsOver || how == kIsRefused)
                a.Ends(how == kIsOver);
        }
        void GoOnAlong(const Action& a) // 82CB9DB8: on the way it may do something else, like opening a door
        {
            ScriptMachine& m = a.m;
            GoOnAsking(a);
            ScriptObject& request = Needed(m, a.self, u"m_MainRequest");
            const auto other = [&] { return CommandPlace(Inside(m, a.self, u"m_MoveSubCommand")); };
            const auto does_other = [&] { return LookAfter(m, other()), IsUnderWay(other().status); };
            constexpr uint8_t kPriority = 3;
            if (Status(m, request) == kIsAsked && !does_other() && a.Life() != kEnds)
                if (ScriptObject* const command = SpecialMove(a, Field<ScriptObject*>(m, request, u"m_Path")))
                {
                    HeldCommand held(m, command);
                    Hold(m, other(), command);
                    a.Ask(RequestFor(m, a.state, *command, kPriority));
                }
            Field<bool>(m, request, u"m_Suspended") = does_other();
        }

        // ---- Others ----

        int32_t SpeechPriority(ScriptMachine& m, ScriptObject* command) // 82CBA500
        {
            if (ScriptObject* const speech = As(m, command, u"SHGameAI.SHAICommandSpeech"))
                return Field<int32_t>(m, *speech, u"m_Priority");
            ScriptObject* const looks = As(m, command, u"SHGameAI.SHAICommandExamine");
            return looks ? Field<int32_t>(m, *looks, u"m_SpeechPriority") : 0;
        }
        void BeginSpeech(const Action& a) // 82CBA568
        {
            ScriptMachine& m = a.m;
            ScriptObject& speech = Needed(m, a.Of().Resources(), u"m_Speech");
            if (ScriptObject* const said = As(m, Wanted(m, a.Of().Resources(), u"m_Speech"), u"OurGameAI.AIRequestCommand"); said && Status(m, *said) == kIsAsked)
                if (SpeechPriority(m, CommandPlace(Inside(m, *said, u"m_Command")).command) > SpeechPriority(m, a.Main().command))
                {
                    a.Fail(), a.Life() = kGone;
                    return;
                }
            ScriptObject& request = RequestWith(a);
            Field<ScriptObject*>(m, a.self, u"m_MainRequest") = &request;
            Replace(m, speech, &request);
        }

        void BeginAsking(const Action& a) // 82CBA240
        {
            enum Target : uint8_t { kOwnMind = 0, kAnybody = 1 };
            ScriptMachine& m = a.m;
            ScriptObject* const command = As(m, a.Main().command, u"SHGameAI.SHAICommandRequest");
            if (!command)
            {
                a.Fail(), a.Life() = kGone;
                return;
            }
            ScriptObject* const request = Field<ScriptObject*>(m, *command, u"m_ServiceRequest");
            Field<ScriptObject*>(m, a.self, u"m_ServiceRequest") = request;
            const uint8_t whose = Field<uint8_t>(m, *command, u"m_TargetType");
            if (whose == kOwnMind)
                return a.Ask(The(m, request));
            ScriptObject& tell = MakeThought(m, a.state, u"SHGameAI.SHAIServiceRequestExternal");
            Field<ScriptObject*>(m, tell, u"m_RequestToPass") = request;
            Field<ScriptObject*>(m, tell, u"m_Target") = whose == kAnybody ? nullptr : Field<ScriptObject*>(m, *command, u"m_TargetAgent");
            a.Ask(tell);
        }
        void GoOnAskingService(const Action& a) // 82CBA338
        {
            uint8_t& answer = Status(a.m, Needed(a.m, a.self, u"m_ServiceRequest"));
            if (answer == kDone || answer == kFailed)
                a.Ends(answer == kDone);
            else if (LookAfter(a.m, a.Main()); !IsUnderWay(a.Main().status))
                answer = kFailed, a.Life() = kEnds;
        }

        void BeginWaiting(const Action& a) // 82CBA680
        {
            const float now = a.Now();
            float& until = Field<float>(a.m, a.self, u"m_RealFinishWaitingTime");
            if (ScriptObject* const some = As(a.m, a.Main().command, u"SHGameAI.SHAICommandWait"))
                until = Field<float>(a.m, *some, u"m_WaitTime") + now;
            else if (ScriptObject* const any = As(a.m, a.Main().command, u"SHGameAI.SHAICommandWaitRandom"))
                until = Draw(a.m, Inside(a.m, *any, u"m_WaitTime")) + now;
        }
    }

    bool BeginAction(ScriptMachine& m, EngineState& state, ScriptObject& action)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
        if (!is(u"OurGameAI.AIAction"))
            return false;
        const Action a{ m, state, action };
        const auto body = [&](const char16_t* part) -> ScriptObject& { return Needed(m, a.Of().Resources(), part); };
        a.Life() = kGoesOn; // 82A776D8, 82A776F8: function 328 of a command with several does nothing
        if (is(u"OurGameAI.AIActionNot")) // 82A77BE8
        {
            const CommandPlace what(Inside(m, a.Command(u"OurGameAI.AICommandNot"), u"m_SubCommand"));
            HeldCommand one(m, what.command, what.status);
            ScriptObject& layer = Needed(m, Needed(m, Needed(m, action, u"m_BrainWrapper"), u"m_Brain"), u"m_ActionLayer");
            ScriptObject& other = MakeAction(m, state, layer, one.Place());
            Field<ScriptObject*>(m, action, u"m_SubAction") = &other;
        }
        else if (is(u"SHGameAI.AIActionFindPath")) // 82CB9788
        {
            ScriptObject& request = Needed(m, a.Command(u"SHGameAI.AICommandFindPath"), u"m_PathRequest");
            Field<ScriptObject*>(m, action, u"m_PathRequest") = &request;
            a.Ask(request);
        }
        else if (is(u"SHGameAI.AIActionFollowPath"))
            BeginPath(a);
        else if (is(u"SHGameAI.SHAIActionBodyAnimRequestID")) // 82CB9978
            Replace(m, body(u"m_AnimBody"), &RequestAnimation(a));
        else if (is(u"SHGameAI.SHAIActionHandsAnimRequestID")) // 82CBA0F0
            Replace(m, body(u"m_AnimHands"), &RequestAnimation(a));
        else if (is(u"SHGameAI.SHAIActionSpecialAnimRequestID")) // 82CBA478
        {
            ScriptObject &request = RequestAnimation(a), &resources = a.Of().Resources();
            ScriptArray& all = Field<ScriptArray>(m, resources, u"m_SpecialRequests");
            InsertInArray(ElementOf(m, resources, u"m_SpecialRequests"), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = &request;
        }
        else if (is(u"SHGameAI.SHAIActionDoSomethingAt"))
            BeginAiming(a);
        else if (is(u"SHGameAI.SHAIActionMoveStop")) // 82CBA1B8
            Replace(m, body(u"m_Move"), nullptr);
        else if (is(u"SHGameAI.SHAIActionPlayerMove")) // 82CBA878
        {
            ScriptObject& command = a.Command(u"SHGameAI.SHAICommandPlayerMove");
            Field<int32_t>(m, action, u"m_Timer") = 0;
            const Vector way = Field<Vector>(m, command, u"m_Acceleration");
            const float by = Field<float>(m, command, u"m_MaximalRelativeSpeed");
            Field<Vector>(m, body(u"m_Velocity"), u"m_Req") = { way.x * by, way.y * by, way.z * by };
        }
        else if (is(u"SHGameAI.SHAIActionRequest"))
            BeginAsking(a);
        else if (is(u"SHGameAI.SHAIActionSpeech"))
            BeginSpeech(a);
        else if (is(u"SHGameAI.SHAIActionWait"))
            BeginWaiting(a);
        else if (is(u"SHGameAI.SHAIActionWaitForInactivity")) // 82CBA7A0
            Field<float>(m, action, u"m_NextPossibleFinish") = a.Now() + Field<float>(m, action, u"m_MinimalWaitingTime");
        return true;
    }

    bool GoOnActing(ScriptMachine& m, EngineState& state, ScriptObject& action)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
        if (!is(u"OurGameAI.AIAction"))
            return false;
        const Action a{ m, state, action };
        if (is(u"OurGameAI.AIActionFail")) // 82A776E8
            a.Life() = kEnds;
        else if (is(u"OurGameAI.AIActionMulti"))
            GoOnWithSeveral(a);
        else if (is(u"OurGameAI.AIActionNot")) // 82A77CB0
        {
            ScriptObject& other = Needed(m, action, u"m_SubAction");
            TakeTurn(m, state, other);
            if (Status(m, other) == kGone)
                a.Life() = kEnds;
        }
        else if (is(u"SHGameAI.AIActionFindPath")) // 82CB97E0
        {
            if (const uint8_t answer = Status(m, Needed(m, action, u"m_PathRequest")); answer != kWaiting)
                a.Ends(answer == kDone);
        }
        else if (is(u"SHGameAI.SHAIActionFollowPathComplex"))
            GoOnAlong(a);
        else if (is(u"OurGameAICommon.AIActionRequest"))
            GoOnAsking(a);
        else if (is(u"SHGameAI.SHAIActionDoSomethingAt"))
            GoOnAiming(a);
        else if (is(u"SHGameAI.SHAIActionPlayerMove")) // 82CBA928
        {
            if (int32_t& turns = Field<int32_t>(m, action, u"m_Timer"); turns > 0)
                a.Life() = kEnds;
            else
                turns++;
        }
        else if (is(u"SHGameAI.SHAIActionRequest"))
            GoOnAskingService(a);
        else if (is(u"SHGameAI.SHAIActionWait")) // 82CBA740
        {
            if (Field<float>(m, action, u"m_RealFinishWaitingTime") < a.Now())
                a.Ends(true);
        }
        else if (is(u"SHGameAI.SHAIActionWaitForInactivity")) // 82CBA7F0
        {
            const float now = a.Now();
            float& next = Field<float>(m, action, u"m_NextPossibleFinish");
            if (Field<int32_t>(m, a.Of().Resources(), u"m_LastActiveActionNumber") != 0)
                next = Field<float>(m, action, u"m_MinimalWaitingTime") + now;
            else if (next < now)
                a.Ends(true);
        }
        return true; // 82A0BD40: an action without an end of its own lasts until its command is over
    }

    void TakeActionTurn(ScriptMachine& m, EngineState& state, ScriptObject& action)
    {
        const Action a{ m, state, action };
        uint8_t& life = a.Life();
        const auto stops = [&] { life = life == kGoesOn ? kEnds : kGone; };
        const auto lasts = [&] { return LookAfter(m, a.Main()), IsUnderWay(a.Main().status); }; // 82A6A2D0
        if (Field<float>(m, action, u"m_EndTime") < a.Now() || !lasts())
            stops();
        bool may = false;
        if (life == kGoesOn || life == kBegins)
        {
            may = LockAll(m, action);
            if (!may)
                stops();
        }
        if (may && life == kBegins)
            ReplaceSettings(m, action), BeginAction(m, state, action);
        if (may && life == kGoesOn)
            ReplaceSettings(m, action), GoOnActing(m, state, action);
        if (life == kEnds)
            Finish(m, state, action);
        if (life == kGone)
        {
            if (LookAfter(m, a.Main()) == CommandStatus::Done)
                a.Succeed();
            else
                a.Fail();
        }
        if (may && life != kGoesOn)
            UnlockAll(m, action);
    }

    namespace
    {
        // Function 344, 82A7A3A0: the first of the actions for this command whose conditions hold
        ScriptObject* PatternFor(ScriptMachine& m, EngineState& state, ScriptObject& layer, ScriptName command)
        {
            const ScriptArray &names = Field<ScriptArray>(m, layer, u"m_CommandBackUp"), &lists = Field<ScriptArray>(m, layer, u"m_StateBackUp");
            for (int32_t i = lists.count; i-- > 0;) // the last one of a name counts, 82A7A2A0
            {
                if (i >= names.count || reinterpret_cast<const ScriptName*>(names.data)[i] != command)
                    continue;
                const ScriptArray& all = Field<ScriptArray>(m, The(m, At(lists, i)), u"m_Array");
                for (int32_t k = 0; k < all.count; k++)
                    for (ScriptObject* choice = &The(m, At(all, k)); choice; choice = m.Use(Field<ScriptObject*>(m, *choice, u"m_NextCheckState"))) // 82A7AD68
                    {
                        const ScriptArray& conditions = Field<ScriptArray>(m, *choice, u"m_MyStates"); // 82AB4EC0
                        bool holds = true;
                        for (int32_t n = 0; n < conditions.count && holds; n++)
                            holds = HoldsAsWanted(m, state, The(m, At(conditions, n)));
                        if (!holds)
                            break;
                        if (!Field<ScriptObject*>(m, *choice, u"m_NextCheckState"))
                        {
                            if (ScriptObject* const action = m.Use(Field<ScriptObject*>(m, *choice, u"m_MyAction")))
                                return action;
                            break;
                        }
                    }
                return nullptr;
            }
            return nullptr;
        }
    }

    ScriptObject& MakeAction(ScriptMachine& m, EngineState& state, ScriptObject& layer, const CommandPlace& command)
    {
        if (!IsJust(m, layer, u"OurGameAI.AIActionLayerComplexMapping"))
            throw NotWritten("the actions of another kind of layer");
        ScriptObject* const mind = Field<ScriptObject*>(m, layer, u"m_BrainWrapper");
        ScriptObject* action = nullptr;
        {
            LookAfter(m, command);
            HeldCommand one(m, command.command, command.status);
            LookAfter(m, one.Place());
            if (ScriptObject* const pattern = IsUnderWay(one.Place().status) ? PatternFor(m, state, layer, one.Place().command ? Field<ScriptName>(m, *one.Place().command, u"m_CommandName") : ScriptName{}) : nullptr)
                action = &MakeThoughtLike(m, state, *pattern); // 82A82C28
            else
                action = &MakeThought(m, state, u"OurGameAI.AIActionFail"); // 82A82CF0
            // Function 336 of the action, 82A773C0
            HeldCommand given(m, one.Place().command, one.Place().status);
            JoinMind(m, *action, mind);
            const float now = Action{ m, state, *action }.Now();
            Hold(m, CommandPlace(Inside(m, *action, u"m_MainCommand")), given.Place().command, given.Place().status);
            LookAfter(m, given.Place());
            Field<float>(m, *action, u"m_EndTime") = IsUnderWay(given.Place().status) ? Field<float>(m, The(m, given.Place().command), u"m_MaxTime") + now : now;
        }
        LetGo(m, command);
        return *action;
    }

    void TakeCommand(ScriptMachine& m, ScriptObject& layer, const CommandPlace& command)
    {
        LookAfter(m, command);
        if (IsUnderWay(command.status))
            AddPlace(m, layer, u"m_InputCommands", command.command, command.status);
        LetGo(m, command);
    }

    void TickActions(ScriptMachine& m, EngineState& state, ScriptObject& layer)
    {
        const auto asked = [&](int32_t i) { return CommandPlace(InList(m, layer, u"m_InputCommands", Field<ScriptArray>(m, layer, u"m_InputCommands"), i)); };
        const int32_t count = Field<ScriptArray>(m, layer, u"m_InputCommands").count;
        if (count > 1) // all of them together
        {
            HeldCommand all(m, &MakeThought(m, state, u"OurGameAI.AICommandParallel")); // 82A827F0
            for (int32_t i = 0; i < count; i++)
            {
                HeldCommand one(m, asked(i).command, asked(i).status);
                AddCommand(m, *all.Place().command, The(m, one.Place().command), false, one.Place().status);
            }
            EmptyPlaces(m, layer, u"m_InputCommands");
            HeldCommand one(m, all.Place().command, all.Place().status);
            PutFirst(m, layer, u"m_ActionsBeingProcessed", MakeAction(m, state, layer, one.Place()));
        }
        else if (count == 1)
        {
            HeldCommand one(m, asked(0).command, asked(0).status);
            PutFirst(m, layer, u"m_ActionsBeingProcessed", MakeAction(m, state, layer, one.Place()));
            EmptyPlaces(m, layer, u"m_InputCommands");
        }
        ScriptArray& actions = Field<ScriptArray>(m, layer, u"m_ActionsBeingProcessed");
        for (int32_t i = 0; i < actions.count; i++)
            TakeTurn(m, state, The(m, At(actions, i)));
        for (int32_t i = actions.count; i-- > 0;)
            if (Status(m, The(m, At(actions, i))) == kGone)
                RemoveFromArray(ElementOf(m, layer, u"m_ActionsBeingProcessed"), actions, i, 1);
    }
}
