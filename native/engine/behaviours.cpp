// What a mind does while something lasts.

#include "behaviours.h"

#include "aims.h"
#include "behaviour_parts.h"
#include "mind_services.h"
#include "scalar_math.h"
#include "static_cameras.h"
#include "vector_math.h"

#include <cmath>

namespace Native
{
    using namespace Behaviours;

    namespace
    {
        enum Applies : uint8_t { kLooks, kAims, kTurns }; // m_ApplyTo

        float Square(float a, float b, float c) { return MulAdd(c, c, MulAdd(b, b, a * a)); } // in this order
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }
        Vector Shortened(const Vector& v, float square) // to a length of 1
        {
            return square == 1.0f ? v : square < 0x1.5798eep-27f ? Vector{} : Times(v, float(1.0 / std::sqrt(double(square))));
        }

        // Where the body is, or how it is turned
        const Vector& NowOf(const Behaviour& b, ScriptObject& resources, const char16_t* which) { return Field<Vector>(b.m, Needed(b.m, resources, which), u"m_Act"); }
        void PutAhead(const Behaviour& b, const char16_t* target, ScriptObject& resources, const Vector& way) // ten metres from the body
        {
            constexpr float kFar = 1000.0f;
            Field<Vector>(b.m, Needed(b.m, b.self, target), u"m_PseudoPosition") = NowOf(b, resources, u"m_Position") + Times(way, kFar);
        }

        // 82CB01A8, 82CB00C8, 82CB0138: a command to look at something, aim at it or turn to it, for a moment
        ScriptObject& Towards(const Behaviour& b, uint8_t how, ScriptObject* target)
        {
            constexpr const char16_t* kKinds[] = { u"SHGameAI.SHAICommandLookAt", u"SHGameAI.SHAICommandAimAt", u"SHGameAI.SHAICommandTurnAt" };
            ScriptObject& command = MakeThought(b.m, b.state, kKinds[how]);
            Field<ScriptObject*>(b.m, command, u"m_Target") = target;
            Field<float>(b.m, command, u"m_MinimalDuration") = Field<float>(b.m, command, u"m_MaximalDuration") = 0.01f;
            return command;
        }

        // ---- Moving ----

        // 82355AD8: turned about an axis of length 1
        Vector TurnedAbout(const Vector& v, int32_t angle, const Vector& axis)
        {
            const float sine = SinOfAngle(angle), cosine = CosOfAngle(angle), rest = 1.0f - cosine;
            const float xy = rest * (axis.x * axis.y), yz = rest * (axis.z * axis.y), zx = rest * (axis.z * axis.x), xs = axis.x * sine, ys = axis.y * sine, zs = axis.z * sine;
            return { MulAdd(zx + ys, v.z, MulAdd(MulAdd(axis.x * axis.x, rest, cosine), v.x, (xy - zs) * v.y)),
                     MulAdd(yz - xs, v.z, MulAdd(MulAdd(axis.y * axis.y, rest, cosine), v.y, (xy + zs) * v.x)),
                     MulAdd(zx - ys, v.x, MulAdd(MulAdd(axis.z * axis.z, rest, cosine), v.z, (yz + xs) * v.y)) };
        }
        // Where the camera looks, but so many degrees higher or lower
        Vector CameraAhead(const Behaviour& b, ScriptObject& input, const char16_t* degrees)
        {
            const Vector& ahead = Field<Vector>(b.m, input, u"m_CameraRotation");
            return TurnedAbout(ahead, WholeNumber(b.Of<float>(degrees) * -182.0416717529297f), { -ahead.y, ahead.x, 0.0f });
        }

        // How fast: full speed only after some time at more than a part of it
        float Hurry(const Behaviour& b, float length)
        {
            const float time = b.Now(), most = b.Of<float>(u"m_MaximalSpeedCoefficient");
            float& since = b.Of<float>(u"m_MaximalInputSpeedUsedSinceThisTime");
            if (length < most)
                since = time;
            return since + b.Of<float>(u"m_DelayToMaximalSpeed") > time && length > most ? most : length;
        }
        ScriptObject& Move(const Behaviour& b, ScriptObject& resources, const Vector& way) // 82CB0F88
        {
            const float speed = SpeedOf(b.m, resources);
            ScriptObject& command = MakeThought(b.m, b.state, u"SHGameAI.SHAICommandPlayerMove");
            Field<Vector>(b.m, command, u"m_Acceleration") = way, Field<float>(b.m, command, u"m_MaximalRelativeSpeed") = speed;
            return command;
        }
        Vector Backwards(const Vector& body, const Vector& camera) // 82CBE578
        {
            const float same = MulAdd(body.x, camera.x, MulAdd(body.z, camera.z, body.y * camera.y));
            const Vector turned = TurnedAbout(body, same > 0.0f ? 1 : -1, { 0.0f, 0.0f, 1.0f });
            return { -turned.x, -turned.y, turned.z };
        }
        constexpr double kMoves = 0x1.a36e2eb1c432dp-14; // 0.0001, of a squared length

        uint8_t BeginMoving(const Behaviour& b) // 82CCA4D0, 82CC9D58
        {
            b.Of<float>(u"m_MaximalInputSpeedUsedSinceThisTime") = b.Now();
            return kGoesOn;
        }
        void MoveOn(const Behaviour& b) // 82CCA518
        {
            const Vector way = Field<Vector>(b.m, b.Input(), u"m_InputMoveGlobal");
            ScriptObject& resources = b.mind.Resources();
            const float square = Square(way.z, way.y, way.x);
            if (double(square) > kMoves)
            {
                const float speed = Hurry(b, std::sqrt(square));
                b.Give(Move(b, resources, Times(Shortened(way, Square(way.y, way.z, way.x)), speed)));
            }
        }

        // ---- Looking and aiming ----

        void AimOn(const Behaviour& b) // 82CC90D8
        {
            enum Type : uint8_t { kAsBody, kAsCamera, kAsInput, kAsMoved, kBackwards }; // m_AimType
            ScriptObject &input = b.Input(), &resources = b.mind.Resources();
            Vector way;
            switch (b.Of<uint8_t>(u"m_AimType"))
            {
            case kAsCamera: way = CameraAhead(b, input, u"m_ZAngleOffsetAim"); break;
            case kAsInput: way = Field<Vector>(b.m, input, u"m_InputRotation"); break;
            case kAsMoved: way = Field<Vector>(b.m, input, u"m_LastMoveGlobal"); break;
            case kBackwards: way = NowOf(b, resources, u"m_DirBody"), way = { -way.x, -way.y, -way.z }; break;
            default: way = NowOf(b, resources, u"m_DirBody");
            }
            if (!b.Of<bool>(u"m_HoldLastDirectionRequested") || std::sqrt(Square(way.z, way.y, way.x)) > b.Of<float>(u"m_DeadZone"))
                way.Normalize(0x1.5798eep-27f), PutAhead(b, u"m_TargetAim", resources, way);
            if (const uint8_t to = b.Of<uint8_t>(u"m_ApplyTo"); to <= kTurns)
                b.Give(Towards(b, to, b.Of<ScriptObject*>(u"m_TargetAim")));
        }

        // What the player's stick asks for, with the camera or without it
        Vector Asked(const Behaviour& b) // 82CC9498
        {
            enum From : uint8_t { kMove, kTurn }; // m_InputType
            const uint8_t from = b.Of<uint8_t>(u"m_InputType");
            if (from > kTurn)
                throw ScriptError("another kind of input to aim with");
            const Vector way = Field<Vector>(b.m, b.Input(), from == kMove ? u"m_InputMoveLocal" : u"m_InputRotationLocal");
            return std::sqrt(Square(way.y, way.x, way.z)) < b.Of<float>(u"m_DeadZone") ? Vector{} : way;
        }
        Vector Reference(const Behaviour& b) // 82CC93D8: the direction that this counts from
        {
            enum From : uint8_t { kBody, kInput, kMoved }; // m_ReferenceType
            const uint8_t from = b.Of<uint8_t>(u"m_ReferenceType");
            if (from > kMoved)
                throw ScriptError("another kind of direction to aim from");
            Vector way = from == kBody ? NowOf(b, b.mind.Resources(), u"m_DirBody") : Field<Vector>(b.m, b.Input(), from == kInput ? u"m_InputRotation" : u"m_LastMoveGlobal");
            if (b.Of<bool>(u"m_ResetZ"))
                way.z = 0.0f;
            return way;
        }
        Matrix Facing(const Vector& way) { return Matrix::FromRotationAndOrigin(ToRotator(way), {}); }
        // Through a matrix, with its axes in this order
        Vector Through(const Vector& v, const Matrix& a, int first, int second, int third)
        {
            const float by[] = { v.x, v.y, v.z };
            const auto one = [&](int i) { return MulAdd(a.m[3][i], 0.0f, MulAdd(a.m[third][i], by[third], MulAdd(a.m[second][i], by[second], a.m[first][i] * by[first]))); };
            return { one(0), one(1), one(2) };
        }

        uint8_t BeginAimingFrom(const Behaviour& b) // 82CC96F0
        {
            Status(b.m, b.self) = kGoesOn;
            const Vector way = Asked(b);
            Vector &from = b.Of<Vector>(u"m_ReferenceDirection"), &last = b.Of<Vector>(u"m_LastInputDirection");
            if (std::sqrt(Square(way.z, way.y, way.x)) < b.Of<float>(u"m_DeadZone"))
            {
                static constexpr const char16_t* kParts[] = { u"m_DirHead", u"m_DirHands", u"m_DirBody" };
                const uint8_t to = b.Of<uint8_t>(u"m_ApplyTo");
                from = to <= kTurns ? NowOf(b, b.mind.Resources(), kParts[to]) : way;
                last = { 1.0f, 0.0f, 0.0f };
            }
            else
            {
                const Vector turned = Through(last, Facing(Field<Vector>(b.m, b.Input(), u"m_InputRotation")), 1, 2, 0);
                from = Reference(b);
                last = Through(turned, Facing(from).Inverse(), 2, 1, 0);
            }
            b.Of<float>(u"m_InputIdleTimer") = b.Of<float>(u"m_InputCloseToInitialPositionTimer") = 0.0f;
            return kGoesOn;
        }
        void AimOnFrom(const Behaviour& b) // 82CC99C8
        {
            const Vector way = Asked(b);
            ScriptObject& now = b.mind.State();
            bool again = false;
            const float square = Square(way.y, way.z, way.x);
            if (b.Of<bool>(u"m_ResetReferenceOnInputCloseToInitialPosition"))
            {
                float& timer = b.Of<float>(u"m_InputCloseToInitialPositionTimer");
                if (std::sqrt(square) < b.Of<float>(u"m_InputCloseValue"))
                    timer = Field<float>(b.m, now, u"m_DeltaTime") + timer, again = timer > b.Of<float>(u"m_InputCloseToInitialPositionMinimalTime");
                else
                    timer = 0.0f;
            }
            again = again || std::sqrt(square) == 0.0f;
            Vector &from = b.Of<Vector>(u"m_ReferenceDirection"), &last = b.Of<Vector>(u"m_LastInputDirection");
            if (again)
            {
                const Vector turned = Through(last, Facing(from), 1, 2, 0);
                from = Reference(b);
                last = Through(turned, Facing(from).Inverse(), 1, 2, 0);
            }
            else
                last = Shortened(way, square);
            const Vector ahead = Through(last, Facing(from), 1, 2, 0);
            PutAhead(b, u"m_TargetAim", b.mind.Resources(), Shortened(ahead, Square(ahead.y, ahead.x, ahead.z))); // 82CC9558
            if (const uint8_t to = b.Of<uint8_t>(u"m_ApplyTo"); to <= kTurns)
                b.Give(Towards(b, to, b.Of<ScriptObject*>(u"m_TargetAim")));
        }

        void LookAround(const Behaviour& b) // 82CCA3C0
        {
            ScriptObject* const all = As(b.m, KeptInMind(b.m, b.state, b.mind.Memory(), b.m.NameFrom(u"AI_InterestingEntities")), u"SHGameAI.UtilArrayOfAgents");
            if (!all || Field<ScriptArray>(b.m, *all, u"m_Array").count <= 0)
                return;
            ScriptObject& first = The(b.m, As(b.m, At(Field<ScriptArray>(b.m, *all, u"m_Array"), 0), u"SHGameAI.AIAgentActor"));
            for (const uint8_t how : { kLooks, kAims })
                if (IsInteresting(b.m, first, how == kAims))
                    b.Give(Towards(b, how, &first));
        }

        // ---- Commands ----

        uint8_t BeginSimpleCommand(const Behaviour& b) // 82CD5E68
        {
            enum Type : uint8_t { kBody = 1, kSpecial = 3 }; // m_ActionType. Anything else is for the hands
            Status(b.m, b.self) = kGoesOn;
            const uint8_t type = b.Of<uint8_t>(u"m_ActionType");
            ScriptObject& command = MakeThought(b.m, b.state, type == kBody ? u"SHGameAI.SHAICommandBodyAnim" : type == kSpecial ? u"SHGameAI.SHAICommandSpecialAnim" : u"SHGameAI.SHAICommandHandAnim");
            Field<ScriptName>(b.m, command, u"m_AnimID") = b.Of<ScriptName>(u"m_ActionIdentifier");
            b.HoldAndGive(u"m_Command", command);
            return kGoesOn;
        }
        void AwaitCommand(const Behaviour& b) // 82CD40E0
        {
            if (!IsUnderWay(LookAfter(b.m, b.Place(u"m_Command"))))
                b.Ends();
        }
        void FollowMemory(const Behaviour& b) // 82CD5C28: does what the mind keeps, and begins again when that changes
        {
            HeldCommand kept(b.m, b.Kept(u"m_MemoryTag", u"OurGameAI.AICommand"));
            const CommandStatus status = LookAfter(b.m, kept.Place());
            const CommandPlace own = b.Place(u"m_Command");
            if (IsUnderWay(status) && As(b.m, own.command, u"OurGameAI.AICommand") != kept.Place().command)
                Hold(b.m, own, kept.Place().command, status), b.Give(The(b.m, kept.Place().command), status);
            AwaitCommand(b);
        }
        void FollowScript(const Behaviour& b) // 82CD60F0: takes the commands that a script leaves in the memory
        {
            HeldCommand kept(b.m, b.Kept(u"m_MemoryDataIndex", u"OurGameAI.AICommand"));
            KeepInMind(b.m, b.state, b.mind.Memory(), b.Of<ScriptName>(u"m_MemoryDataIndex"), nullptr);
            if (const CommandStatus status = LookAfter(b.m, kept.Place()); IsUnderWay(status))
                AddPlace(b.m, b.self, u"m_ScriptCommands", kept.Place().command, status), b.Give(The(b.m, kept.Place().command), status);
            ScriptArray& all = b.Of<ScriptArray>(u"m_ScriptCommands"); // 82D04E68
            for (int32_t i = 0; i < all.count;)
            {
                const CommandPlace one(InList(b.m, b.self, u"m_ScriptCommands", all, i));
                HeldCommand copy(b.m, one.command, one.status);
                if (IsUnderWay(LookAfter(b.m, copy.Place()))) // 82C75930. What it finds is not kept
                    i++;
                else
                    LetGo(b.m, one), RemoveFromArray(ElementOf(b.m, b.self, u"m_ScriptCommands"), all, i, 1);
            }
            if (all.count == 0)
                b.Ends();
        }

        // ---- Others ----

        void Prepare(const Behaviour& b, ScriptObject& kept) // 82A759E8 after function 308
        {
            JoinMind(b.m, kept, b.Of<ScriptObject*>(u"m_BrainWrapper"));
            ReplaceSettings(b.m, kept);
        }
        uint8_t BeginKept(const Behaviour& b) // 82CD5348: does what the mind keeps, which is a behaviour
        {
            Status(b.m, b.self) = kGoesOn;
            ScriptObject* const kept = b.Kept(u"m_MemoryTag", u"OurGameAI.AIBehaviour");
            if (!kept)
                return kGone;
            b.Of<ScriptObject*>(u"m_SubBehaviour") = kept;
            if (Status(b.m, *b.m.Use(kept)) == kBegins)
                Prepare(b, *kept);
            return kGoesOn;
        }
        void DoKept(const Behaviour& b) // 82CD53F0
        {
            ScriptObject*& now = b.Of<ScriptObject*>(u"m_SubBehaviour");
            if (b.Of<bool>(u"m_WhenMemoryChangesChangeBehaviour"))
                if (ScriptObject* const kept = b.Kept(u"m_MemoryTag", u"OurGameAI.AIBehaviour"); kept != now)
                {
                    if (const uint8_t life = now ? Status(b.m, *b.m.Use(now)) : uint8_t(kBegins); life == kGoesOn || life == kEnds)
                        Finish(b.m, b.state, *now);
                    now = kept;
                    if (kept && Status(b.m, *b.m.Use(kept)) == kBegins)
                        Prepare(b, *kept);
                }
            if (now)
                TakeTurn(b.m, b.state, *b.m.Use(now));
            if (!now || Status(b.m, *b.m.Use(now)) == kGone)
                b.Ends();
        }

        uint8_t BeginSearch(const Behaviour& b) // 82CD5558: asks who is around
        {
            ScriptMachine& m = b.m;
            Status(m, b.self) = kGoesOn;
            ScriptObject& resources = b.mind.Resources();
            ScriptObject* const pattern = m.Use(b.Of<ScriptObject*>(u"m_EntitiesRequestTemplate"));
            ScriptObject& request = pattern ? MakeThoughtLike(m, b.state, *pattern) : MakeThought(m, b.state, u"SHGameAI.SHAIServiceRequestInformation");
            b.Of<ScriptObject*>(u"m_EntitiesRequest") = &request;
            Field<Vector>(m, request, u"m_Position") = NowOf(b, resources, u"m_Position");
            Field<bool>(m, request, u"m_Persistent") = true;
            PassToService(m, Needed(m, b.self, u"m_BrainWrapper"), request);
            return kGoesOn;
        }
        void SearchOn(const Behaviour& b) // 82CD5660
        {
            ScriptObject& request = Needed(b.m, b.self, u"m_EntitiesRequest");
            if (Status(b.m, request) == kWaiting)
                Field<Vector>(b.m, request, u"m_Position") = NowOf(b, b.mind.Resources(), u"m_Position");
            else
                b.Ends();
        }

        // ---- All ----

        const KindsOfThese& Others()
        {
            static const KindsOfThese kAll = {
                { u"SHAIBehaviourPlayerMove", { BeginMoving, MoveOn } },
                { u"SHAIBehaviourPlayerFreeMove", { BeginMoving, [](const Behaviour& b) { MoveFreely(b, b, false); } } },
                { u"SHAIBehaviourPlayerAim", { nullptr, AimOn } },
                { u"SHAIBehaviourPlayerAimExtended", { BeginAimingFrom, AimOnFrom } },
                { u"SHAIBehaviourPlayerLookAtInterestingPoints", { nullptr, LookAround } },
                { u"SHAIBehaviourExecuteSimpleCommand", { BeginSimpleCommand, AwaitCommand } },
                { u"SHAIBehaviourExecuteCommandFromMemory", { nullptr, FollowMemory } },
                { u"SHAIBehaviourScriptDriven", { nullptr, FollowScript } },
                { u"SHAIBehaviourCreateAndTickBehaviourFromMemory", { BeginKept, DoKept } },
                { u"SHAIBehaviourEntitiesAroundMe", { BeginSearch, SearchOn } },
                { u"SHAIBehaviourStopStaticCamera", { nullptr, [](const Behaviour& b) { // 82CD16F8
                      LeaveCameras(b.m, b.state, b.Of<bool>(u"m_WithInputOnly"));
                      b.Ends();
                  } } },
            };
            return kAll;
        }
        const Kind* KindOf(ScriptMachine& m, ScriptObject& behaviour)
        {
            const std::u16string name(m.Program().Name(m.Use(&behaviour)->type->id));
            for (const KindsOfThese* all : { &Others(), &Contests(), &Buttons(), &ScriptedInput(), &Troubles() })
                if (const auto found = all->find(name); found != all->end())
                    return &found->second;
            return nullptr;
        }
    }

    void Behaviours::MoveFreely(const Behaviour& b, const Behaviour& giver, bool reacts)
    {
        constexpr uint8_t kAllAtOnce = 1; // m_ParallelType
        ScriptMachine& m = b.m;
        ScriptObject &input = b.Input(), &resources = b.mind.Resources();
        ScriptObject* const players = b.mind.Find(u"Resources", u"SHGameAI.SHAIServiceResourcesPlayer");
        const auto turns = [&] { return Field<bool>(m, Needed(m, *players, u"m_CameraReverting"), u"m_Act"); };
        PutAhead(b, u"m_TargetAim", resources,
                 Field<bool>(m, input, u"m_CameraStatic") ? NowOf(b, resources, u"m_DirBody")
                 : players && turns()                     ? reacts ? Backwards(NowOf(b, resources, u"m_DirBody"), Field<Vector>(m, input, u"m_CameraRotation")) : Field<Vector>(m, input, u"m_InputRotation")
                                                          : CameraAhead(b, input, u"m_ZAngleOffset"));
        const Vector way = Field<Vector>(m, input, u"m_InputMoveGlobal");
        const float square = Square(way.z, way.y, way.x);
        const bool moves = double(square) > kMoves;
        float speed = 0.0f;
        if (moves)
        {
            Vector ahead = Field<Vector>(m, input, u"m_CameraRotation");
            ahead.z = 0.0f, ahead.Normalize(0x1.5798eep-27f);
            speed = Hurry(b, std::sqrt(square));
            PutAhead(b, u"m_TargetTurn", resources, ahead);
        }
        else
            PutAhead(b, u"m_TargetTurn", resources, NowOf(b, resources, u"m_DirBody"));
        ScriptObject& all = MakeThought(m, b.state, u"OurGameAI.AICommandParallel");
        Field<uint8_t>(m, all, u"m_ParallelType") = kAllAtOnce;
        const HeldCommand held(m, &all);
        const auto add = [&](ScriptObject& part) { AddCommand(m, all, part, false); };
        const auto turn = [&] { add(Towards(b, kTurns, b.Of<ScriptObject*>(u"m_TargetTurn"))); };
        if (moves)
            turn();
        add(Towards(b, kAims, b.Of<ScriptObject*>(u"m_TargetAim")));
        if (moves)
            add(Move(b, resources, Times(Shortened(way, Square(way.z, way.x, way.y)), speed)));
        else
            turn();
        giver.Give(all);
    }

    std::optional<uint8_t> BeginBehaving(ScriptMachine& m, EngineState& state, ScriptObject& behaviour)
    {
        const Kind* const kind = KindOf(m, behaviour);
        return !kind ? std::nullopt : std::optional(kind->begin ? kind->begin({ m, state, behaviour }) : uint8_t(kGoesOn));
    }
    bool GoOnBehaving(ScriptMachine& m, EngineState& state, ScriptObject& behaviour)
    {
        const Kind* const kind = KindOf(m, behaviour);
        if (kind && kind->go_on)
            kind->go_on({ m, state, behaviour });
        return kind != nullptr;
    }
}
