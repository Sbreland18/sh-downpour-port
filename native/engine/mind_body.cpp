#include "mind_body.h"
#include "../core/scalar_math.h"
#include "ai_commands.h"
#include "ai_orders.h"
#include "aims.h"
#include "animation_stages.h"
#include "character_parts.h"
#include "conditions.h"
#include "mind_parts.h"
#include "minds.h"
#include "player_turn.h"
#include "reach.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        enum Going : uint8_t { kFresh, kGoes, kOver, kFailedIt }; // of a request (OurGameAI.AIRequest.m_Status)
        enum Doing : int32_t { kWaits = 0, kDoes = 2, kSucceeded = 3, kDidNotSucceed = 4 }; // of an action (OurGameFramework.ActorAction.m_Status)

        int32_t& Doings(ScriptMachine& m, ScriptObject& action) { return Field<int32_t>(m, action, u"m_Status"); }
        float Now(ScriptMachine& m, EngineState& state) { return Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds"); }

        std::optional<CommandPlace> CommandOf(ScriptMachine& m, ScriptObject* request) // 82D03F88
        {
            ScriptObject* const one = As(m, request, u"OurGameAI.AIRequestCommand");
            return one ? std::optional<CommandPlace>(CommandPlace(Inside(m, *one, u"m_Command"))) : std::nullopt;
        }
        ScriptObject* Blow(ScriptMachine& m, ScriptObject* action) { return As(m, action, u"SHGame.PawnActionAttackStandard"); } // 82AF7948

        struct Body
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& service;
            const Mind mind;
            ScriptObject &bridge, &person;
            ScriptObject* const player; // their controller, if it is a player's
            const bool of_player;       // whether the service is the player's own kind. That of others is SHGameAI.SHAIServiceResources with nothing but some deeds of their own.

            Body(ScriptMachine& machine, EngineState& s, ScriptObject& part)
                : m(machine), state(s), service(part), mind{ m, part }, bridge(mind.Bridge()), person(The(m, As(m, Field<ScriptObject*>(m, bridge, u"m_Pawn"), u"SHGame.SHPawn"))),
                  player(As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController")), of_player(Steps::Is(m, part, u"SHGameAI.SHAIServiceResourcesPlayer")) {}

            ScriptObject& Part(const char16_t* name) const { return Needed(m, service, name); }
            void Is(const char16_t* part, const Vector& value) const { Field<Vector>(m, Part(part), u"m_Act") = Field<Vector>(m, Part(part), u"m_Req") = value; }
            const Vector* Asked(const char16_t* part) const { return Field<ScriptObject*>(m, Part(part), u"m_KeyOwner") ? &Field<Vector>(m, Part(part), u"m_Req") : nullptr; }
            const Vector& Velocity() const
            {
                const Vector* const asked = Asked(u"m_Velocity");
                return asked ? *asked : Field<Vector>(m, Part(u"m_Velocity"), u"m_Act");
            }
        };

        // ---- What the person does ----

        void ForgetAttack(ScriptMachine& m, ScriptObject& service, const char16_t* which, const ScriptObject* action) // 82CE66C8
        {
            ScriptObject*& known = Field<ScriptObject*>(m, service, which);
            if (known && Field<ScriptObject*>(m, *m.Use(known), u"m_WrappedObject") == action)
                known = nullptr;
        }

        // Functions 380 and 384, 82CE6720 (82CEB420) and 82CE68B8: something is over
        void HasEnded(const Body& body, ScriptObject& both, bool well)
        {
            ScriptMachine& m = body.m;
            ScriptObject* const action = m.Use(Field<ScriptObject*>(m, both, u"m_PawnAction"));
            if (const auto command = CommandOf(m, Field<ScriptObject*>(m, both, u"m_AIRequest")))
            {
                if (!well)
                    GiveUp(m, *command);
                else if (command->command) // 82A6A3A0
                    EndCommand(m, The(m, command->command), true), LetGo(m, *command), command->status = CommandStatus::Done;
            }
            if (As(m, action, u"SHGame.PawnActionAttack"))
                ForgetAttack(m, body.service, u"m_AttackInProgress", action);
            else if (As(m, action, u"SHGame.PawnActionDamage"))
                ForgetAttack(m, body.service, u"m_DamageInProgress", action);
            else if (ScriptObject* const dodge = As(m, action, u"SHGame.PawnActionDodge"); dodge && Field<bool>(m, *dodge, u"bDodgeRequest"))
            {
                ScriptObject* ways = nullptr;
                if (const ScriptArray& all = Field<ScriptArray>(m, *dodge, u"DodgeRequestOffsets"); well && all.count > 0)
                {
                    ways = &MakeThought(m, body.state, u"SHGameAI.UtilArrayOfVectors");
                    ScriptArray& own = Field<ScriptArray>(m, *ways, u"m_Array");
                    const int32_t before = own.count;
                    ResizeArray(ElementOf(m, *ways, u"m_Array"), own, before + all.count);
                    std::copy_n(reinterpret_cast<const Vector*>(all.data), all.count, reinterpret_cast<Vector*>(own.data) + before);
                }
                KeepInMind(m, body.state, body.mind.Memory(), m.NameFrom(u"AI_GeneralDodges"), ways);
            }
        }

        // Functions 368, 372 and 376: 82CE6560, 82CE65E8 (82CEB568), and for a player 82CEB5E0
        void HasBegun(const Body& body, ScriptObject& both, ScriptObject& action)
        {
            ScriptMachine& m = body.m;
            Field<float>(m, both, u"m_ActivationTime") = Now(m, body.state);
            if (As(m, &action, u"SHGame.PawnActionAttack"))
                Field<ScriptObject*>(m, body.service, u"m_AttackInProgress") = AgentOf(m, body.state, &action);
            else if (As(m, &action, u"SHGame.PawnActionDamage"))
                Field<ScriptObject*>(m, body.service, u"m_DamageInProgress") = AgentOf(m, body.state, &action);
        }
        void GoesOnDoing(const Body& body, ScriptObject& action)
        {
            constexpr uint8_t kThrow = 1;
            ScriptMachine& m = body.m;
            if (As(m, &action, u"SHGame.PawnActionAttack") && Field<bool>(m, body.person, u"m_DebugDrawDirs"))
                throw NotWritten("showing where a blow goes");
            if (ScriptObject* const blow = body.of_player ? Blow(m, &action) : nullptr; blow && Field<uint8_t>(m, *blow, u"m_Type") == kThrow && Field<bool>(m, *blow, u"m_SwingPhase"))
                Field<ScriptObject*>(m, body.service, u"m_LastAttackActionSpeechPlayed") = blow;
        }
        void StillWaits(const Body& body, ScriptObject& both, ScriptObject& action) // a blow that comes too late is none
        {
            ScriptMachine& m = body.m;
            if (body.of_player && Blow(m, &action) && !(Field<float>(m, body.service, u"m_MaximalAttackResponseTime") + Field<float>(m, both, u"m_ExecutionTime") >= Now(m, body.state)))
                Doings(m, action) = kDidNotSucceed;
        }

        void TickDeeds(const Body& body) // 82CE6140
        {
            ScriptMachine& m = body.m;
            const ScriptArray& all = Field<ScriptArray>(m, body.service, u"m_Proxies");
            std::vector<ScriptObject*> kept;
            const int32_t count = all.count;
            for (int32_t i = 0; i < count; i++)
            {
                ScriptObject& both = The(m, At(all, i));
                if (const auto command = CommandOf(m, Field<ScriptObject*>(m, both, u"m_AIRequest")))
                    LookAfter(m, *command);
                ScriptObject &request = Needed(m, both, u"m_AIRequest"), &action = Needed(m, both, u"m_PawnAction");
                uint8_t& status = Status(m, request);
                int32_t& does = Doings(m, action);
                if ((status == kOver || status == kFailedIt) && Field<bool>(m, request, u"m_Interruptible"))
                    does = status == kOver ? kSucceeded : kDidNotSucceed, HasEnded(body, both, status == kOver);
                else if (does == kSucceeded || does == kDidNotSucceed)
                    status = does == kSucceeded ? kOver : kFailedIt, HasEnded(body, both, does == kSucceeded);
                else
                {
                    if (does != kDoes)
                        StillWaits(body, both, action);
                    else if (Field<uint8_t>(m, both, u"m_ActionStatusInLastTick") == kDoes)
                        GoesOnDoing(body, action);
                    else
                        HasBegun(body, both, action);
                    kept.push_back(&both);
                }
                Field<uint8_t>(m, both, u"m_ActionStatusInLastTick") = uint8_t(does);
            }
            Empty(m, body.service, u"m_Proxies");
            for (ScriptObject* both : kept)
                Append(m, body.service, u"m_Proxies", both);
        }

        // Function 364 of a player's, 82CEB468: no more blows in a row than allowed, and the last one makes room for the new one
        void BeginDeed(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& both, ScriptObject* action)
        {
            if (ScriptObject* const attack = As(m, action, u"SHGame.PawnActionAttack"); attack && Is(m, service, u"SHGameAI.SHAIServiceResourcesPlayer"))
            {
                ScriptObject *const known = m.Use(Field<ScriptObject*>(m, service, u"m_AttackInProgress")), *const now = known ? Blow(m, Field<ScriptObject*>(m, *known, u"m_WrappedObject")) : nullptr;
                if (now && Field<int32_t>(m, *now, u"m_ChainCounter") >= Field<int32_t>(m, service, u"m_MaxChainedAttacks"))
                    Doings(m, *attack) = kDidNotSucceed;
                else
                {
                    ScriptObject*& last = Field<ScriptObject*>(m, service, u"m_LastAttackAction");
                    if (ScriptObject* const before = Blow(m, last); before && Doings(m, *before) == kDoes && !Field<bool>(m, *before, u"m_IsBeingProcessed"))
                        Doings(m, *before) = kDidNotSucceed;
                    last = attack;
                }
            }
            Field<float>(m, both, u"m_ExecutionTime") = Now(m, state); // 82CE6540
        }

        void CarryOut(const Body& body, ScriptObject* what) // 82CE28A0
        {
            ScriptMachine& m = body.m;
            const auto command = CommandOf(m, what);
            if (!command)
                return;
            const auto is_under_way = [&] { // 82A6A2D0
                const CommandStatus how = LookAfter(m, *command);
                return IsUnderWay(how);
            };
            ScriptObject& request = *m.Use(what);
            if (is_under_way())
                if (ScriptObject* const action = DeedFor(m, body.state, body.service, As(m, command->command, u"OurGameAI.AICommand")))
                {
                    Undertake(m, body.state, body.service, request, *action);
                    Status(m, request) = kGoes;
                    return;
                }
            if (is_under_way())
                GiveUp(m, *command);
            Status(m, request) = kFailedIt;
        }

        // ---- Before the brain ----

        // 82BB1B88: where the head looks
        Vector HeadOf(ScriptMachine& m, ScriptObject& mesh)
        {
            Vector ahead{ 1, 0, 0 };
            if (ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimTree"))
            {
                const ScriptArray& lists = Field<ScriptArray>(m, *tree, u"SkelControlLists");
                for (int32_t i = 0; i < lists.count; i++)
                    for (ScriptObject* c = m.Use(InList(m, *tree, u"SkelControlLists", lists, i).Get<ScriptObject*>(u"ControlHead")); c; c = m.Use(Field<ScriptObject*>(m, *c, u"NextControl")))
                        if (ScriptObject* const looks = As(m, c, u"SHGame.SHSkelControlLookAt"))
                            ahead = AlongArc(ahead, Field<Vector>(m, *looks, u"ActualLookDir"), Field<float>(m, *looks, u"ControlStrength"));
            }
            const auto& a = Field<Matrix>(m, mesh, u"LocalToWorld").m;
            const auto along = [&](size_t i) { return MulAdd(a[3][i], 0.0f, MulAdd(a[1][i], ahead.y, MulAdd(a[0][i], ahead.x, a[2][i] * ahead.z))); };
            const float x = MulAdd(a[3][0], 0.0f, MulAdd(a[0][0], ahead.x, MulAdd(a[2][0], ahead.z, a[1][0] * ahead.y)));
            return { x, along(1), along(2) };
        }
        void LookAtBody(const Body& body) // 82CE2310
        {
            ScriptMachine& m = body.m;
            TickDeeds(body);
            const auto part = [&](const char16_t* name, const Vector& is, const Vector& asked) { Field<Vector>(m, body.Part(name), u"m_Act") = is, Field<Vector>(m, body.Part(name), u"m_Req") = asked; };
            body.Is(u"m_Velocity", {});
            const Vector here = Field<Vector>(m, body.person, u"Location"), eyes = EyesOf(m, body.person);
            const Rotator turn = Field<Rotator>(m, body.person, u"Rotation");
            const Matrix axes = Matrix::FromRotationAndOrigin(turn, {});
            body.Is(u"m_DirBody", { axes.m[0][0], axes.m[0][1], axes.m[0][2] });
            const Vector ahead = Persons::Ahead(turn);
            ScriptObject* const mesh = As(m, Field<ScriptObject*>(m, body.person, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent");
            part(u"m_DirHead", mesh ? HeadOf(m, *mesh) : ahead, ahead);
            part(u"m_DirHands", mesh ? HandsAhead(m, body.state, *mesh) : ahead, ahead);
            body.Is(u"m_PosHead", eyes), part(u"m_PosHands", eyes, here), body.Is(u"m_PosBody", here), body.Is(u"m_Position", here);
            const auto keep = [&](const char16_t* name) { Field<ScriptObject*>(m, body.Part(name), u"m_Act") = Field<ScriptObject*>(m, body.Part(name), u"m_Req"); };
            keep(u"m_AnimInjury");
            Empty(m, body.service, u"m_SpecialRequests");
            for (const char16_t* name : { u"m_AnimBody", u"m_AnimHands", u"m_AnimHead", u"m_Speech" })
                keep(name);
            // 82A7B490 and function 296, 82A7B6C8 and 82A7B758: nobody has them any more, unless something goes on that must not be stopped
            for (const char16_t* name : { u"m_Aiming", u"m_DirHands", u"m_DirHead", u"m_DirBody", u"m_Position", u"m_Velocity", u"m_PosHead", u"m_PosHands", u"m_PosBody" })
                Field<ScriptObject*>(m, body.Part(name), u"m_KeyOwner") = nullptr;
            if (body.of_player)
                for (const char16_t* name : { u"m_CameraZooming", u"m_CameraReverting", u"m_Strafing", u"m_Running", u"m_Blocking" })
                    Field<ScriptObject*>(m, body.Part(name), u"m_KeyOwner") = nullptr;
            for (const char16_t* name : { u"m_AnimHands", u"m_AnimHead", u"m_AnimBody", u"m_Speech", u"m_Move", u"m_AnimInjury" })
            {
                ScriptObject* const goes = m.Use(Field<ScriptObject*>(m, body.Part(name), u"m_Act"));
                if (!goes || Status(m, *goes) != kGoes || Field<bool>(m, *goes, u"m_Interruptible"))
                    Field<ScriptObject*>(m, body.Part(name), u"m_KeyOwner") = nullptr;
            }
        }

        void LookAtPlayersBody(const Body& body) // 82CEA940
        {
            ScriptMachine& m = body.m;
            LookAtBody(body);
            ScriptObject& hands = body.Part(u"m_AnimHands");
            if (const auto command = CommandOf(m, Field<ScriptObject*>(m, hands, u"m_Req")); command && As(m, command->command, u"SHGameAI.SHAICommandAttack"))
                Field<ScriptObject*>(m, hands, u"m_Act") = Field<ScriptObject*>(m, hands, u"m_Req") = nullptr;
            const auto is = [&](const char16_t* name, bool on, bool asked = false) { Field<bool>(m, body.Part(name), u"m_Act") = on, Field<bool>(m, body.Part(name), u"m_Req") = asked; };
            enum : uint32_t { kStrafes, kFights, kBlocks };
            if (body.player)
            {
                const bool walks = Field<uint8_t>(m, *body.player, u"bRun") == 0; // the stick is meant to run unless a key says otherwise
                is(u"m_Strafing", HasPawnState(m, body.person, kStrafes)), is(u"m_Running", walks, walks), is(u"m_CameraZooming", false), is(u"m_CameraReverting", false);
                ScriptObject* const camera = As(m, Field<ScriptObject*>(m, *body.player, u"PlayerCamera"), u"SHGame.SHPlayerCamera");
                if (ScriptObject* const mode = camera ? m.Use(Field<ScriptObject*>(m, *camera, u"ActiveCameraMode")) : nullptr) // function 928
                    is(u"m_CameraZooming", Field<ScriptObject*>(m, *mode, u"NormalMode") != nullptr), is(u"m_CameraReverting", As(m, mode, u"SHGame.CameraModeReverse") != nullptr);
            }
            is(u"m_InCombat", HasPawnState(m, body.person, kFights)), is(u"m_Blocking", HasPawnState(m, body.person, kBlocks));

            // What the camera is held on may be gone, or nothing to aim at any more
            ScriptObject& memory = body.mind.Memory();
            const ScriptName locked = m.NameFrom(u"Locked");
            ScriptObject* const held = As(m, KeptInMind(m, body.state, memory, locked), u"SHGameAI.AIAgentActor");
            if (!held)
                return;
            if (IsThere(m, *held))
            {
                ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, body.service, u"m_AutoTargetedEntitiesFireAndThrow"));
                if (!kind || IsOfKind(m, body.state, *kind, Field<ScriptObject*>(m, *held, u"m_WrappedObject")))
                    return;
            }
            KeepInMind(m, body.state, memory, locked, nullptr);
            ScriptObject& request = MakeThought(m, body.state, u"OurGameAI.AIRequestCommand");
            ScriptObject& action = The(m, m.MakeObject(m.Program().Find(u"SHGame.PawnActionSetCameraTarget"), &body.service, {}, nullptr));
            Field<ScriptObject*>(m, action, u"m_Target") = nullptr;
            Undertake(m, body.state, body.service, request, action);
        }

        // ---- After it ----

        void LimitSpeed(const Body& body, Vector& velocity) // function 392, 82CE6C88, a player's 82CED458, and a miner's 82CE7B78
        {
            constexpr double kNone = 0.0001;
            constexpr uint32_t kStorms = 22;
            ScriptMachine& m = body.m;
            if (Is(m, body.service, u"SHGameAI.SHAIServiceResourcesMiner") && HasPawnState(m, body.person, kStorms))
                return;
            const auto length = [&] { return std::sqrt(MulAdd(velocity.z, velocity.z, MulAdd(velocity.x, velocity.x, velocity.y * velocity.y))); };
            if (Field<bool>(m, body.service, u"m_ResetMovementZAxisRequired"))
                if (const float speed = length(); speed > kNone)
                {
                    velocity.z = 0;
                    velocity.Normalize(1.0e-8f);
                    velocity = { velocity.x * speed, velocity.y * speed, velocity.z * speed };
                }
            const float speed = length();
            if (!body.of_player || !body.player || !(speed > kNone)) // whoever is played with a mind that is not a player's goes as anybody does
                return;
            const bool runs = Field<bool>(m, body.Part(u"m_Running"), u"m_Act");
            const float how = AlongCurve(Inside(m, body.service, runs ? u"m_InputSpeedToVelocityMappingRun" : u"m_InputSpeedToVelocityMappingWalk"), speed / SpeedOf(m, body.service)), by = 1.0f / speed;
            velocity = { by * velocity.x * how, by * velocity.y * how, velocity.z * by * how };
        }

        void TurnAndMove(const Body& body) // 82CE5640
        {
            ScriptMachine& m = body.m;
            ScriptObject &person = body.person, &state = body.mind.State();
            const auto of = [&](const char16_t* name) -> Vector& { return Field<Vector>(m, person, name); };
            ScriptObject* const request = As(m, Wanted(m, body.service, u"m_AnimBody"), u"OurGameAI.AIRequest");
            const bool busy = request && Status(m, *request) != kOver && Status(m, *request) != kFailedIt;

            const Vector forward = Field<Vector>(m, body.Part(u"m_DirBody"), u"m_Act");
            Vector look = forward, aim = forward, turn = forward;
            if (!busy)
            {
                if (const Vector* const asked = body.Asked(u"m_DirBody"))
                    look = aim = turn = *asked;
                else if (Vector way = body.Velocity(); MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)) > 0.0f)
                    way.Normalize(1.0e-8f), look = aim = turn = way;
            }
            const Vector *const head = body.Asked(u"m_DirHead"), *const hands = body.Asked(u"m_DirHands");
            look = head ? *head : hands ? *hands : look;
            aim = hands ? *hands : head ? *head : aim;
            if (Field<bool>(m, state, u"m_KnockedDown") || Field<ScriptObject*>(m, body.service, u"m_DamageInProgress"))
                look = aim = turn = forward;
            of(u"LookDirection") = look, of(u"AimDirection") = aim, of(u"BodyDirection") = turn;

            Vector& velocity = of(u"MoveVelocity");
            if (busy)
            {
                velocity = of(u"InputMove") = {};
                if (body.player)
                    Field<bool>(m, *body.player, u"bPressedJump") = false;
            }
            else
            {
                velocity = body.player && m.AskWith(*body.player, u"IsMoveInputIgnored") ? Vector{} : body.Velocity();
                if (velocity.x != 0 || velocity.y != 0 || velocity.z != 0)
                {
                    const auto slow = [&](float by) { velocity = { velocity.x * by, by * velocity.y, by * velocity.z }; };
                    const ScriptArray& around = Field<ScriptArray>(m, Needed(m, state, u"m_Me"), u"m_SpheresOfInfluence"); // 82CBBDF8
                    for (int32_t i = 0; i < around.count; i++)
                        if (ScriptObject& one = The(m, At(around, i)); IsThere(m, one))
                            if (ScriptObject* const limits = As(m, Field<ScriptObject*>(m, one, u"m_WrappedObject"), u"SHGameAI.SHAISphereOfInfluenceSpeedLimiter"))
                            {
                                slow(Field<float>(m, *limits, u"m_SpeedLimit"));
                                break;
                            }
                    for (const char16_t* name : { u"AI_MaximalRelativeSpeed", u"LimitMaximalRelativeSpeed" })
                        if (ScriptObject* const most = As(m, KeptInMind(m, body.state, body.mind.Memory(), m.NameFrom(name)), u"SHGameAI.SHAIHolderFloat")) // 82D01B58
                            slow(Field<float>(m, *most, u"m_Value"));
                    if (ScriptObject* const water = m.Use(Field<ScriptObject*>(m, person, u"WaterVolume"))) // function 1376
                        slow(MulAdd(Field<float>(m, *water, u"PawnSpeedRate") - 1.0f, Field<float>(m, person, u"WaterVolumeSinkRatio"), 1.0f));
                }
                LimitSpeed(body, velocity);
                if (As(m, Field<ScriptObject*>(m, body.bridge, u"m_Controller"), u"SHGame.SHAIController")) // as a stick would say it
                {
                    const Vector& way = body.Velocity();
                    const float by = 1.0f / SpeedOf(m, body.service), x = way.x * by, y = way.y * by;
                    const auto a = Matrix::FromRotationAndOrigin(ToRotator(Field<Vector>(m, body.Part(u"m_DirBody"), u"m_Act")), {}).Inverse().m;
                    const auto along = [&](size_t i) { return MulAdd(a[1][i], y, MulAdd(a[3][i] + a[2][i], 0.0f, a[0][i] * x)); };
                    of(u"InputMove") = { MulAdd(x, a[0][0], MulAdd(a[3][0] + a[2][0], 0.0f, a[1][0] * y)), along(1), along(2) };
                }
            }
            const Members focus = Inside(m, The(m, As(m, Field<ScriptObject*>(m, body.bridge, u"m_Controller"), u"Engine.Controller")), u"FocalPosition"); // SetFocalPoint, 8259A8F0: nowhere
            focus.Get<ScriptObject*>(u"Base") = nullptr, focus.Get<Vector>(u"Position") = {};
            if (Field<bool>(m, person, u"m_DebugDrawDirs"))
                throw NotWritten("showing where somebody looks and goes");
        }

        void MoveTheBody(const Body& body) // 82CE26F8
        {
            ScriptMachine& m = body.m;
            const auto hand_over = [&](const char16_t* name) {
                ScriptObject* const part = m.Use(Field<ScriptObject*>(m, body.service, name));
                if (!part || !Field<ScriptObject*>(m, *part, u"m_KeyOwner"))
                    return;
                ScriptObject *const before = Field<ScriptObject*>(m, *part, u"m_Act"), *const now = Field<ScriptObject*>(m, *part, u"m_Req");
                if (before == now)
                    return;
                if (before)
                    Status(m, *m.Use(before)) = kFailedIt;
                CarryOut(body, now);
            };
            for (const char16_t* name : { u"m_AnimInjury", u"m_AnimBody", u"m_AnimHands", u"m_AnimHead" })
                hand_over(name);
            const ScriptArray& others = Field<ScriptArray>(m, body.service, u"m_SpecialRequests");
            for (int32_t i = 0; i < others.count; i++)
                CarryOut(body, At(others, i));
            hand_over(u"m_Speech");
            TurnAndMove(body); // function 360; a player's is 82CED348
            if (body.of_player)
            {
                AimBody(m, body.state, body.service);
                TurnBlow(m, body.state, body.service);
            }
            TickDeeds(body);
            Field<int32_t>(m, body.service, u"m_LastActiveActionNumber") = Field<ScriptArray>(m, body.service, u"m_Proxies").count;
        }

        void MoveThePlayersBody(const Body& body) // 82CEACA8
        {
            ScriptMachine& m = body.m;
            MoveTheBody(body);
            if (!body.player)
                return;
            Field<uint8_t>(m, *body.player, u"bRun") = !Field<bool>(m, body.Part(u"m_Running"), u"m_Req");
            Field<bool>(m, body.person, u"m_StaminaUnlimited") = !KeptInMind(m, body.state, body.mind.Memory(), m.NameFrom(u"AI_StaminaUnlimitedDisabled"));
        }
    }

    float AlongCurve(const Members& curve, float at)
    {
        const ScriptArray& all = curve.Get<ScriptArray>(u"m_Points");
        struct Point
        {
            float x, y;
            bool counts; // for the place itself, where two are at the same one
        };
        const auto point = [&](int32_t i) {
            const Members one = curve.InList(u"m_Points", i);
            return Point{ one.Get<float>(u"X"), one.Get<float>(u"Y"), one.Get<bool>(u"XIncluded") };
        };
        int32_t next = 0;
        while (next < all.count && !(at < point(next).x))
            next++;
        if (all.count == 0)
            throw ScriptError("a curve without points");
        if (next == 0)
            return point(0).y;
        const Point before = point(next - 1);
        if (next == all.count)
            return before.y;
        if (before.x == at)
            return next > 1 && point(next - 2).x == at && point(next - 2).counts ? point(next - 2).y : before.y;
        const Point after = point(next);
        return MulAdd((after.y - before.y) / (after.x - before.x), at - before.x, before.y);
    }

    void Undertake(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request, ScriptObject& action)
    {
        ScriptObject& both = MakeThought(m, state, u"SHGameAI.SHAIUtilRequestActionProxy");
        Field<ScriptObject*>(m, both, u"m_AIRequest") = &request, Field<ScriptObject*>(m, both, u"m_PawnAction") = &action;
        Field<uint8_t>(m, both, u"m_ActionStatusInLastTick") = 0;
        BeginDeed(m, state, service, both, &action);
        Append(m, service, u"m_Proxies", &both);
        const bool well = Field<ScriptObject*>(m, service, u"m_ActionSuccess") == &action;
        if (!well && Field<ScriptObject*>(m, service, u"m_ActionFail") != &action)
        {
            Append(m, The(m, As(m, Field<ScriptObject*>(m, Mind{ m, service }.Bridge(), u"m_Pawn"), u"SHGame.SHPawn")), u"m_NewActions", &action); // function 1228, 82C1EA70
            return;
        }
        Status(m, request) = uint8_t(well ? kOver : kFailedIt); // nothing to do for it
        if (const auto command = CommandOf(m, &request); command && !well)
            GiveUp(m, *command);
        else if (command && command->command)
            EndCommand(m, The(m, command->command), true), LetGo(m, *command), command->status = CommandStatus::Done;
    }

    void TickResources(ScriptMachine& m, EngineState& state, ScriptObject& service, bool late)
    {
        const Body body(m, state, service);
        if (body.of_player)
            late ? MoveThePlayersBody(body) : LookAtPlayersBody(body);
        else
            late ? MoveTheBody(body) : LookAtBody(body);
    }
}
