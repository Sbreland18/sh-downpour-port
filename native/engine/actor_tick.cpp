// What time does to an actor: its Tick event, the code of its state and what that waits for, its timers, and its end.

#include "controller_turn.h"
#include "components.h"
#include "gadgets.h"
#include "marks.h"
#include "menu_water.h"
#include "particles.h"
#include "doors.h"
#include "films.h"
#include "forces.h"
#include "fragments.h"
#include "fields.h"
#include "game_turn.h"
#include "pawn_moves.h"
#include "player_turn.h"
#include "police_cars.h"
#include "radios.h"
#include "scalar_math.h"
#include "rain.h"
#include "pushed_things.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "special_ticks.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Native
{
    namespace
    {
        // The numbers of the engine functions that see whether the wait is over, in the original's table of instructions.
        constexpr uint16_t kSleeping = 384, kFinishingAnimation = 385, kTurning = 509, kLanding = 528;
        constexpr uint8_t kNone = 0, kFalling = 2, kInterpolating = 7, kRotating = 5, kProjectile = 6, kRigidBody = 10; // of Actor.EPhysics
        constexpr uint8_t kSimulatedProxy = 1, kAutonomousProxy = 2, kAuthority = 3;                   // of Actor.ENetRole
        constexpr uint32_t kSimulatedState = 0x4;

        StateFrame& Frame(ScriptObject& o)
        {
            if (!o.state)
                throw ScriptError("an object without states waits");
            return *o.state;
        }

        // Goes on waiting, or lets the code run on.
        void Wait(ScriptMachine& m, ScriptObject& actor, float seconds)
        {
            StateFrame& f = Frame(actor);
            switch (f.latent_action)
            {
            case kSleeping: // 826BE940
            {
                float& left = Field<float>(m, actor, u"LatentFloat");
                left -= seconds;
                if (double(left) < double(seconds) * 0.5)
                    f.latent_action = 0;
                return;
            }
            case kFinishingAnimation: // 824E8328
            {
                ScriptObject*& animation = Field<ScriptObject*>(m, actor, u"LatentSeqNode");
                if (animation && Field<bool>(m, *animation, u"bPlaying") && Field<bool>(m, *animation, u"bRelevant"))
                    return;
                animation = nullptr;
                f.latent_action = 0;
                return;
            }
            case kLanding: // 82542B20
            {
                ScriptObject* pawn = Field<ScriptObject*>(m, actor, u"Pawn");
                if (pawn && Field<uint8_t>(m, *pawn, u"Physics") != kFalling)
                {
                    f.latent_action = 0;
                    return;
                }
                float& left = Field<float>(m, actor, u"LatentFloat");
                left -= seconds;
                if (!(left > 0.0f))
                    m.Event(actor, u"LongFall");
                return;
            }
            default: throw NotWritten("waiting for the engine function " + std::to_string(f.latent_action));
            }
        }
    }

    namespace
    {
        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }

        void Refuse(ScriptMachine& m, ScriptObject& o, std::initializer_list<const char16_t*> special, const char* what)
        {
            for (const char16_t* cls : special)
                if (Is(m, o, cls))
                    throw NotWritten(what);
        }

        bool Gone(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, actor, u"bDeleteMe"); }

    }

    bool IsLeaving(ScriptMachine& m, ScriptObject& o)
    {
        if (o.pending_kill) // 823133B0
            return true;
        if (Is(m, o, u"Engine.Actor")) // 823A6148
            return Gone(m, o);
        if (Is(m, o, u"Core.Component")) // 82326E80: with what has it
        {
            ScriptObject* const outer = Field<ScriptObject*>(m, o, u"Outer");
            return outer && (outer->pending_kill || (m.Use(outer)->type && IsLeaving(m, *outer)));
        }
        ScriptObject* graph = Is(m, o, u"Engine.SequenceObject") ? Field<ScriptObject*>(m, o, u"ParentSequence") : nullptr; // 826D2208
        return graph && IsLeaving(m, *graph);
    }

    namespace
    {
        ScriptObject* At(const ScriptArray& list, int32_t i) { return reinterpret_cast<ScriptObject**>(list.data)[i]; }
    }

    // 82607A20
    void RunTimers(ScriptMachine& m, ScriptObject& actor, float seconds)
    {
        ScriptArray& timers = Field<ScriptArray>(m, actor, u"Timers");
        const auto timer = [&](int32_t i) { return InList(m, actor, u"Timers", timers, i); };
        for (int32_t i = 0; i < timers.count; i++)
            if (const Members t = timer(i); !t.Get<bool>(u"bPaused"))
                t.Get<float>(u"Count") = MulAdd(t.Get<float>(u"TimerTimeDilation"), seconds, t.Get<float>(u"Count"));
        for (int32_t i = 0; i < timers.count; i++)
        {
            if (IsLeaving(m, actor))
                return;
            bool over = true;
            const Members t = timer(i);
            ScriptObject* object = m.Use(t.Get<ScriptObject*>(u"TimerObj"));
            const float rate = t.Get<float>(u"Rate");
            if (rate != 0.0f && object && !IsLeaving(m, *object))
            {
                float& count = t.Get<float>(u"Count");
                if (rate >= count)
                    continue;
                const bool loop = t.Get<bool>(u"bLoop");
                int32_t calls = 1;
                if (loop)
                    calls = int32_t(std::clamp(double(count / rate), -2147483648.0, 2147483647.0));
                const ScriptFunction* function = m.FindFunction(*object, t.Get<ScriptName>(u"FuncName"));
                if (function && loop)
                {
                    count = float(double(count) - double(rate) * float(calls));
                    over = false;
                }
                for (; function && calls > 0; calls--)
                {
                    m.Event(*object, *function);
                    if (IsLeaving(m, actor))
                        continue;
                    // The function may have changed the list.
                    if (i >= timers.count)
                        throw NotWritten("a timer that takes itself out of the list");
                    if (timer(i).Get<float>(u"Rate") == 0.0f)
                    {
                        over = true;
                        break;
                    }
                    if (timer(i).Get<float>(u"Count") == 0.0f) // set again
                        over = false;
                }
            }
            if (over && !IsLeaving(m, actor))
                RemoveFromArray(ElementOf(m, actor, u"Timers"), timers, i--, 1);
        }
    }

    void Interpolate(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        bool moved = false;
        if (!Steps::MoveByFilm(m, state, actor, seconds, moved))
            Field<Vector>(m, actor, u"Velocity") = {};
        bool& moving = Field<bool>(m, actor, u"bIsMoving");
        if (moving && !moved)
        {
            MarkActor(m, state, actor, Change::Place); // 824AB558, 8271BB58
            if (!Gone(m, actor) && !actor.pending_kill && !actor.is_template)
                UpdateActorComponents(m, state, actor);
        }
        moving = moved;
    }

    void TellOfTouch(ScriptMachine& m, ScriptObject& actor)
    {
        if (!Field<ScriptObject*>(m, actor, u"PendingTouch"))
            return;
        m.Event(*Field<ScriptObject*>(m, actor, u"PendingTouch"), u"PostTouch", &actor); // 82616E48
        ScriptObject*& touched = Field<ScriptObject*>(m, actor, u"PendingTouch");
        if (!touched)
            return;
        ScriptObject* const told = touched;
        touched = Field<ScriptObject*>(m, *told, u"PendingTouch");
        Field<ScriptObject*>(m, *told, u"PendingTouch") = nullptr;
    }

    // Function 532: 8268B338
    void TurnByItself(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        const Rotator rate = Field<Rotator>(m, actor, u"RotationRate"), before = Field<Rotator>(m, actor, u"Rotation");
        const auto turned = [&](int32_t from, int32_t by) { return int32_t(uint32_t(from) + uint32_t(WholeNumber(float(by) * seconds))); };
        const Rotator to{ turned(before.pitch, rate.pitch), turned(before.yaw, rate.yaw), turned(before.roll, rate.roll) };
        if (to.pitch != (before.pitch & 0xFFFF) || to.yaw != (before.yaw & 0xFFFF) || to.roll != (before.roll & 0xFFFF))
            MoveActor(m, state, actor, {}, to);
        Field<Vector>(m, actor, u"AngularVelocity") = Steps::TurningSpeed(before, to, seconds);
    }

    namespace
    {
        // Function 508 of an actor that is no pawn: 8268F268
        void HitSomething(ScriptMachine& m, ScriptObject& actor, const LineHit& hit)
        {
            constexpr uint8_t kInterpolating = 7, kRigidBody = 10;
            ScriptObject* const wall = m.Use(hit.actor);
            if (wall && Is(m, *wall, u"Engine.PortalTeleporter")) // 826B7DE0
                throw NotWritten("flying through a portal");
            if (wall && !Field<bool>(m, actor, u"bBlockActors") && Is(m, *wall, u"Engine.Pawn"))
            {
                const uint8_t physics = Field<uint8_t>(m, *wall, u"Physics");
                if (!Field<bool>(m, *wall, u"bCollideActors") || (physics != kRigidBody && physics != kInterpolating && !Field<bool>(m, *wall, u"bCollideAsEncroacher")))
                    return;
            }
            m.Tell(actor, u"HitWall", hit.normal, hit.actor, hit.component);
        }

        // Function 500: 82693E68. Straight ahead, until it hits something
        void Fly(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            constexpr uint8_t kNone = 0, kFalling = 2;
            if (Is(m, actor, u"Engine.Projectile"))
                throw NotWritten("the flight of a projectile"); // 82694148
            bool &teleported = Field<bool>(m, actor, u"bJustTeleported"), &gone = Field<bool>(m, actor, u"bDeleteMe");
            teleported = false;
            Vector& velocity = Field<Vector>(m, actor, u"Velocity");
            const uint8_t& physics = Field<uint8_t>(m, actor, u"Physics");
            if (const Vector push = Field<Vector>(m, actor, u"Acceleration"); push.x != 0.0f || push.y != 0.0f || push.z != 0.0f)
            {
                velocity = { push.x * seconds + velocity.x, push.y * seconds + velocity.y, push.z * seconds + velocity.z };
                // Function 504, 826941E0: no faster than it is pushed
                const float most = MulAdd(push.x, push.x, MulAdd(push.y, push.y, push.z * push.z));
                if (const float now = MulAdd(velocity.z, velocity.z, MulAdd(velocity.x, velocity.x, velocity.y * velocity.y)); now > most)
                {
                    const Vector way = now < 0x1.5798eep-27f ? Vector{} : velocity; // what has no length stays so
                    const float scale = now == 1.0f ? 1.0f : float(1.0 / std::sqrt(double(now)));
                    const float length = std::sqrt(most);
                    velocity = { way.x * scale * length, way.y * scale * length, way.z * scale * length };
                }
            }
            int32_t bounces = 0;
            for (float left = seconds; left > 0.0f && !gone && physics != kNone;)
            {
                const float step = std::exchange(left, 0.0f);
                LineHit hit;
                const Rotator turned = Field<Rotator>(m, actor, u"Rotation");
                MoveActor(m, state, actor, { step * velocity.x, velocity.y * step, velocity.z * step }, turned, 0, hit);
                if (gone || !(hit.time < 1.0f) || teleported)
                    return;
                HitSomething(m, actor, hit);
                if (gone || !Field<bool>(m, actor, u"bBounce"))
                    return;
                if (bounces < 2)
                    left = (1.0f - hit.time) * step;
                bounces++;
                if (physics == kFalling)
                    throw NotWritten("a thing that falls after it has flown"); // function 516: 826918E0
            }
        }
    }

    // 8268A568
    void PerformPhysics(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        Refuse(m, actor, { u"GameFramework.GameCrowdAgent" }, "moving somebody in a crowd");
        if (Is(m, actor, u"Engine.Pawn"))
            return PerformPawnPhysics(m, state, actor, seconds);
        if (!Field<ScriptObject*>(m, actor, u"PhysicsVolume"))
            AfterMove(m, state, actor);
        const uint8_t physics = Field<uint8_t>(m, actor, u"Physics");
        if (physics == kNone)
            return;
        if (physics == kInterpolating)
            Interpolate(m, state, actor, seconds);
        else if (physics == kRigidBody)
        {
            MoveWithBody(m, state, actor, seconds);
        }
        else if (physics == kProjectile)
            Fly(m, state, actor, seconds);
        else if (physics != kRotating)
            throw NotWritten("moving an actor by physics of kind " + std::to_string(physics));
        if (Gone(m, actor))
            return;
        if (const Rotator& rate = Field<Rotator>(m, actor, u"RotationRate"); physics != kInterpolating && ((rate.pitch | rate.yaw | rate.roll) & 0xFFFF))
            TurnByItself(m, state, actor, seconds);
        TellOfTouch(m, actor);
    }

    namespace
    {
        // 82616EB0
        void TickEvent(ScriptMachine& m, ScriptObject& actor, float seconds) { m.Event(actor, u"Tick", seconds); }

        // 82606190 (function 448)
        void TickHere(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            Refuse(m, actor, { u"Engine.SVehicle" }, "the tick of a vehicle");
            TickEvent(m, actor, seconds);
            RunState(m, actor, seconds);
            RunTimers(m, actor, seconds);
            float& life = Field<float>(m, actor, u"LifeSpan");
            if (life != 0.0f)
            {
                life -= seconds;
                if (life <= 0x1.a36e2ep-14f)
                {
                    RemoveActor(m, state, actor);
                    return;
                }
            }
            if (!Gone(m, actor) && Field<uint8_t>(m, actor, u"Physics") != kNone && Field<uint8_t>(m, actor, u"Role") != kAutonomousProxy)
                PerformPhysics(m, state, actor, seconds);
        }

        // Whether one of the actor's events is of a class and may still happen.
        bool Expects(ScriptMachine& m, ScriptObject& actor, const char16_t* cls)
        {
            const ScriptArray& events = Field<ScriptArray>(m, actor, u"GeneratedEvents");
            for (int32_t i = 0; i < events.count; i++)
                if (ScriptObject* e = At(events, i); e && Is(m, *e, cls) && Field<bool>(m, *e, u"bEnabled"))
                    if (const int32_t most = Field<int32_t>(m, *e, u"MaxTriggerCount"); most == 0 || Field<int32_t>(m, *e, u"TriggerCount") < most)
                        return true;
            return false;
        }

        // 82A60C80, 82606970, 82688AF0: what a character's body does besides
        void TickBreath(ScriptMachine& m, ScriptObject& body, float seconds)
        {
            Refuse(m, body, { u"Engine.Vehicle", u"Engine.Scout" }, "the special tick of a class");
            if (float& breath = Field<float>(m, body, u"BreathTime"); Field<uint8_t>(m, body, u"Role") == kAuthority && breath > 0.0f)
            {
                breath -= seconds;
                if (breath < 0.001f)
                {
                    breath = 0.0f;
                    m.Event(body, u"BreathTimer");
                }
            }
            if (Field<uint8_t>(m, body, u"Physics") == kNone)
                if (ScriptObject* controller = m.Use(Field<ScriptObject*>(m, body, u"Controller")))
                    Field<float>(m, *controller, u"MoveTimer") -= seconds;
            if (Field<ScriptObject*>(m, body, u"Mesh") && Field<ScriptArray>(m, body, u"ScalarParameterInterpArray").count > 0)
                throw NotWritten("values of a body's materials that change with time");
            if (Is(m, body, u"OurGameFramework.OurPawn") && Field<ScriptArray>(m, body, u"m_NetworkActionSendQueue").count > 0) // 82A61090
                throw NotWritten("actions for other machines");
        }
    }

    void TickSpecial(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        if (Is(m, actor, u"Engine.Pawn"))
            return TickBreath(m, actor, seconds);
        if (Is(m, actor, u"Engine.EmitterPool"))
            return TickEffectPool(m, state, actor, seconds);
        if (Is(m, actor, u"Engine.DecalManager"))
            return TickMarks(m, state, actor, seconds);
        Refuse(m, actor,
               { u"Engine.DynamicAnchor", u"Engine.PortalTeleporter", u"Engine.NxForceField", u"Engine.NxGenericForceFieldBrush", u"Engine.InteractiveFoliageActor", u"GameFramework.GameCrowdAgent",
                 u"GameFramework.GameCrowdForcePoint", u"SHGame.SkeletalMeshSocketDataActor" },
               "the special tick of a class");
        if (Is(m, actor, u"SHGame.SHPoliceCarBase"))
            return TickPoliceCar(m, state, actor, seconds);
        if (Is(m, actor, u"SHGame.SHSimplePhysObject")) // 82C3DDB0
        {
            if (float& life = Field<float>(m, actor, u"m_LifeTime"); life > 0.0f && !Field<bool>(m, actor, u"bPendingDelete") && !((life -= seconds) > 0.0f))
            {
                if (!IsLeaving(m, actor)) // 82B36D58
                    RemoveActor(m, state, actor);
                return;
            }
            if (float& falls = Field<float>(m, actor, u"m_PhysTime"); falls > 0.0f && !((falls -= seconds) > 0.0f))
                m.Event(actor, u"DisablePhysics");
            return;
        }
        if (Is(m, actor, u"Engine.FluidSurfaceActor"))
            return PushWater(m, state, actor);
        const bool pickup = Is(m, actor, u"SHGame.SHPickup"); // 82C33708
        if (pickup)
            if (bool& removed = Field<bool>(m, actor, u"m_LevelRemoved"))
            {
                removed = false;
                if (!IsLeaving(m, actor))
                    RemoveActor(m, state, actor);
                return;
            }
        if (ScriptObject* const body = Field<bool>(m, actor, u"bCallRigidBodyWakeEvents") ? m.Use(Field<ScriptObject*>(m, actor, u"CollisionComponent")) : nullptr) // 826068A0
        {
            const bool awake = IsAwake(m, state, *body);
            if (bool& was = Field<bool>(m, actor, u"bRigidBodyWasAwake"); awake != was)
                was = awake, m.Event(actor, awake ? u"OnWakeRBPhysics" : u"OnSleepRBPhysics");
        }
        if (pickup)
        {
            ScriptObject* const item = m.Use(Field<ScriptObject*>(m, actor, u"m_Item"));
            if (!item)
                throw ScriptError("a pickup without a thing");
            if (IsGadget(m, *item))
                TickGadget(m, state, *item, seconds); // function 320
        }
        if (Is(m, actor, u"GameFramework.GamePlayerController")) // 82948618
        {
            if (Field<bool>(m, actor, u"bWarnCrowdMembers") && Field<ScriptObject*>(m, actor, u"Pawn"))
                throw NotWritten("a crowd that makes way for the player");
        }
        else if (Is(m, actor, u"Engine.MatineeActor")) // 825D2E80
        {
            if (Field<uint8_t>(m, actor, u"Role") < kAuthority)
                throw NotWritten("a film that another machine plays");
        }
        else if (Is(m, actor, u"Engine.InterpActor")) // 825D2F00
        {
            if (Field<bool>(m, actor, u"bMonitorMover"))
                throw NotWritten("an elevator that paths wait for");
            Field<float>(m, actor, u"MaxZVelocity") = 0.0f;
        }
        else if (Is(m, actor, u"Engine.SkeletalMeshActor") && Field<ScriptArray>(m, actor, u"ControlTargets").count > 0) // 8271BAA0
            throw NotWritten("a skeleton that turns towards something");
        else if (Is(m, actor, u"SHGame.SHPawnFootStepsManager"))
            TickFootSteps(m, state, actor, seconds);
        else if (Is(m, actor, u"SHGame.SHTrigger")) // 82C3C760
        {
            if (Expects(m, actor, u"SHGame.SeqEvent_LineOfSight"))
                throw NotWritten("whether a player sees a place");
        }
        else if (Is(m, actor, u"OurGameFramework.OurGameReplicationInfo")) // 82A63040, 82A635D0
        {
            if (Field<ScriptArray>(m, actor, u"m_NewActions").count > 0)
                throw NotWritten("actions for other machines");
        }
        else if (Is(m, actor, u"Engine.FracturedStaticMeshActor")) // 825BD738
        {
            if (Field<bool>(m, actor, u"bBreakChunksOnActorTouch"))
                throw NotWritten("something that breaks when it is touched");
            if (Is(m, actor, u"Engine.FracturedStaticMeshPart"))
                TickFlyingPiece(m, state, actor);
        }
        else if (Is(m, actor, u"Engine.KActor")) // 82773EC8
        {
            if (Field<bool>(m, actor, u"bEnableStayUprightSpring"))
                throw NotWritten("a solid body that stands up again");
        }
        else if (Is(m, actor, u"Engine.RB_RadialForceActor") || Is(m, actor, u"Engine.RB_CylindricalForceActor")) // 82775EE8, 82776920
            PushAround(m, state, actor);
    }

    // 82606E68
    bool TickAsActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        Field<bool>(m, actor, u"bTicked") = state.ticked;
        if (state.engine && Field<bool>(m, *state.engine, u"HACK_UseTickFrequency") && (Field<float>(m, actor, u"TickFrequency") != 0.0f || Field<float>(m, actor, u"TickFrequencyAtEndDistance") > 0.0f))
            throw NotWritten("an actor that is not ticked every time");
        if (Field<uint8_t>(m, actor, u"RemoteRole") == kAutonomousProxy)
            throw NotWritten("an actor that a player on another machine moves");
        const uint8_t role = Field<uint8_t>(m, actor, u"Role");
        if (role > kSimulatedProxy)
            TickHere(m, state, actor, seconds);
        else if (role == kSimulatedProxy)
            throw NotWritten("an actor that another machine moves");
        else if (const uint8_t physics = Field<uint8_t>(m, actor, u"Physics"); !Gone(m, actor) && (physics == kFalling || (physics >= kRotating && physics <= kInterpolating)))
            PerformPhysics(m, state, actor, seconds);
        if (Gone(m, actor))
            return true;
        TickSpecial(m, state, actor, seconds);
        if (bool& outside = Field<bool>(m, actor, u"bComponentOutsideWorld"))
        {
            m.Event(actor, u"OutsideWorldBounds");
            SetCollision(m, state, actor, false, false, Field<bool>(m, actor, u"bIgnoreEncroachers"));
            SetPhysics(m, state, actor, kNone);
            outside = false;
        }
        return true;
    }

    namespace
    {
        // 82B181F0: what the player breaks in steps
        void TickSmashable(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            constexpr uint8_t kBroken = 2;
            uint8_t& now = Field<uint8_t>(m, actor, u"State");
            if (Field<int32_t>(m, actor, u"CurrentSmashStep") >= Field<int32_t>(m, actor, u"SmashStepsCount") && now != kBroken) // 82B184B8
            {
                ScriptObject* const pieces = Field<ScriptObject*>(m, actor, u"SkeletalMeshComponentDestroyed");
                const bool shows = pieces && Field<ScriptObject*>(m, *pieces, u"SkeletalMesh");
                if (shows)
                {
                    if (ScriptObject* whole = Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"))
                        DetachFrom(m, state, actor, *whole);
                    AttachToActor(m, state, actor, Field<ScriptObject*>(m, actor, u"SkeletalMeshComponentDestroyed"));
                }
                Field<ScriptObject*>(m, actor, u"CollisionComponent") = nullptr;
                Field<bool>(m, actor, u"bCollideActors") = Field<bool>(m, actor, u"bCollideWorld") = shows;
                now = kBroken;
            }
            if (Field<ScriptObject*>(m, actor, u"SaveDataTmp")) // 82B18610
                throw NotWritten("a thing to smash that was saved");
        }

        // 82C32B48: what only shows in ultraviolet light tells its events when it was lit well for long enough
        void TickUltraviolet(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            bool& told = Field<bool>(m, actor, u"bTriggered");
            const float &light = Field<float>(m, actor, u"UVLightIntensity");
            if (double(light) < 0.0001)
            {
                told = false;
                return;
            }
            if (told)
                return;
            const ScriptArray& events = Field<ScriptArray>(m, actor, u"GeneratedEvents");
            for (int32_t i = 0; i < events.count; i++)
            {
                ScriptObject* e = At(events, i);
                if (!e || !Is(m, *e, u"SHGame.SeqEvent_UVLightObjectVisible"))
                    continue;
                float& seen = Field<float>(m, *e, u"TimeVisible");
                if (!(light > 0.0f) || !(Field<float>(m, actor, u"UVLightVisibility") > Field<float>(m, *e, u"PercentVisible") * 0.01f))
                    seen = 0.0f;
                else if (seen < Field<float>(m, *e, u"TimeToTriggerEvent"))
                    seen += seconds;
                else
                {
                    Steps::ActivateEvent(m, state, *e, actor);
                    told = true;
                }
            }
        }

        // 82B2C320 and its function 908
        void TickEntity(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            Refuse(m, actor, { u"SHGame.ObjectCaster", u"SHGame.TalkPrompt" }, "the tick of a thing to use");
            if (Is(m, actor, u"SHGame.Radio")) // 82B2EA68
                return TickLevelRadio(m, state, actor, seconds);
            if (Is(m, actor, u"SHGame.EdgeActor_Fall")) // 82B2D878
                return !Field<bool>(m, actor, u"m_IsEnabled") || Field<ScriptArray>(m, actor, u"m_Records").count == 0 ? void() : throw NotWritten("somebody at an edge that one falls from");
            if (Is(m, actor, u"SHGame.Door"))
                TickDoor(m, state, actor, seconds);
            else if (Is(m, actor, u"SHGame.PushableObject"))
                TickPushed(m, state, actor, seconds);
            else if (Is(m, actor, u"SHGame.SmashableActor"))
                TickSmashable(m, state, actor);
            else if (Is(m, actor, u"SHGame.ActionPoint2")) // 82B1C8C8
            {
                if (state.playing)
                    TickAction(m, actor, seconds);
            }
            else if (Is(m, actor, u"SHGame.SHMapEntity")) // 82ACE248
            {
                ScriptObject* c = Field<ScriptObject*>(m, actor, u"CollisionComponent");
                if (!c || !Is(m, *c, u"Engine.CylinderComponent"))
                    throw ScriptError("a thing on the map without its cylinder");
                if (bool& hidden = Field<bool>(m, *c, u"HiddenEditor"); !hidden)
                {
                    hidden = true;
                    MarkComponent(m, state, *c, Change::Everything);
                }
            }
        }
    }

    bool TickActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
    {
        Refuse(m, actor,
               { u"Engine.RB_Thruster", u"GameFramework.GameCrowdAgent", u"IpDrv.InternetLink", u"SHGame.SHPointLightSpawnable",
                 u"SHGame.SHSceneCapture2DActor", u"SHGame.SHSunActor", u"SHGame.Tree", u"SHGame.SHMaterialPositionVolume",
                 u"SHGame.SHFlamableActorBase", u"SHGame.SHFlamableActor" },
               "the tick of a class");
        if (Is(m, actor, u"Engine.Controller"))
        {
            if (!Is(m, actor, u"Engine.PlayerController") && !Is(m, actor, u"GameFramework.GameAIController")) // 826071C0
            {
                Field<bool>(m, actor, u"bTicked") = state.ticked;
                if (Field<uint8_t>(m, actor, u"Role") >= kSimulatedProxy)
                    TickHere(m, state, actor, seconds);
                WatchAndTurn(m, state, actor, seconds);
                return true;
            }
            if (!Is(m, actor, u"SHGame.SHPlayerController"))
                throw NotWritten("the turn of a controller of the engine's own kinds");
            TickController(m, state, actor, seconds);
            return true;
        }
        if (Is(m, actor, u"Engine.Pawn"))
        {
            if (!Is(m, actor, u"SHGame.SHPawn"))
                throw NotWritten("the tick of a class");
            if (Is(m, actor, u"SHGame.SHPawnShadowBase"))
                throw NotWritten("the turn of a shadow"); // 82C28920
            return TickBody(m, state, actor, seconds);
        }
        if (Is(m, actor, u"SHGame.SHSceneRainActor"))
        {
            TickRain(m, state, actor, seconds);
            return true;
        }
        if (Is(m, actor, u"SHGame.SHMenuFluidSurfaceActor"))
            return TickMenuWater(m, state, actor, seconds);
        if (Is(m, actor, u"SHGame.SHVolumetricActor")) // 82C50908
        {
            TickAsActor(m, state, actor, seconds);
            PaintShaft(m, state, actor);
            return true;
        }
        if (Is(m, actor, u"SHGame.PlayerSkeletalMeshActor"))
            LeadPlayer(m, state, actor, seconds);
        const bool game = Is(m, actor, u"SHGame.SHGameInfo");
        if (game)
            BeginGameTurn(m, state, actor, seconds);
        const bool ticked = TickAsActor(m, state, actor, seconds);
        if (game)
            EndGameTurn(m, state, actor, seconds, ticked);
        if (!ticked)
            return false;
        if (Is(m, actor, u"SHGame.SHPostAsyncTicker")) // 82B957D0
            TickTouched(m, state, seconds);
        else if (Is(m, actor, u"SHGame.SHPostUpdateTicker")) // 82B95880
            FinishTurn(m, state);
        else if (Is(m, actor, u"SHGame.EntityBase"))
            TickEntity(m, state, actor, seconds);
        else if (Is(m, actor, u"SHGame.SHUVLightActor")) // 82C32C88
            TickUltraviolet(m, state, actor, seconds);
        else if (Is(m, actor, u"SHGame.SHNavigationPointDoor")) // 82C687F0
        {
            if (ScriptObject* door = m.Use(Field<ScriptObject*>(m, actor, u"m_Door")))
                Field<bool>(m, actor, u"bBlocked") = !IsDoorOpen(m, *door);
        }
        else if (Is(m, actor, u"SHGame.SHTriggerVolume")) // 82C3CD98
        {
            if (ScriptObject* director = Field<ScriptObject*>(m, actor, u"m_Director"))
                Field<Rotator>(m, actor, u"m_Rot") = Field<Rotator>(m, *director, u"Rotation");
            if (Expects(m, actor, u"SHGame.SeqEvent_LineOfSight")) // 82C119D8
                throw NotWritten("whether a player sees a place");
        }
        else if (Is(m, actor, u"Engine.Emitter")) // 828A6008
        {
            const ScriptArray& events = Field<ScriptArray>(m, actor, u"GeneratedEvents");
            for (int32_t i = 0; Field<ScriptObject*>(m, actor, u"ParticleSystemComponent") && i < events.count; i++)
                if (ScriptObject* e = At(events, i); e && Is(m, *e, u"Engine.SeqEvent_ParticleEvent"))
                    throw NotWritten("a level script that waits for particles");
            if (Is(m, actor, u"OurGameFramework.EmitterSound"))
                TickNoisyEffect(m, state, actor, seconds);
        }
        return true;
    }

    void RunState(ScriptMachine& m, ScriptObject& actor, float seconds)
    {
        m.Use(&actor);
        if (!actor.state || actor.state->next == StateFrame::kNoCode)
            return;
        if (Field<uint8_t>(m, actor, u"Role") < kAuthority && !(actor.state->state->definition->flags & kSimulatedState))
            return;
        const bool& gone = Field<bool>(m, actor, u"bDeleteMe");
        if (gone || actor.pending_kill)
            return;
        if (actor.state->latent_action != 0)
            Wait(m, actor, seconds);
        m.RunStateCode(actor, [&] { return gone; });
    }

    void RegisterWaiting(ScriptMachine& machine)
    {
        machine.Register(u"Engine.Actor.Sleep", [](NativeCall& call) { // 825AB388
            Frame(*call.self).latent_action = kSleeping;
            Field<float>(call.machine, *call.self, u"LatentFloat") = call.Get<float>(0);
        });
        machine.Register(u"Engine.Actor.FinishAnim", [](NativeCall& call) { // 825AB420
            Frame(*call.self).latent_action = kFinishingAnimation;
            Field<ScriptObject*>(call.machine, *call.self, u"LatentSeqNode") = call.Get<ScriptObject*>(0);
        });
        machine.Register(u"Engine.Controller.FinishRotation", [](NativeCall& call) { Frame(*call.self).latent_action = kTurning; }); // 8259B138
        machine.Register(u"Engine.Controller.WaitForLanding", [](NativeCall& call) { // 82542A60
            Field<float>(call.machine, *call.self, u"LatentFloat") = call.Get<float>(0, 4.0f);
            if (ScriptObject* pawn = Field<ScriptObject*>(call.machine, *call.self, u"Pawn"); pawn && Field<uint8_t>(call.machine, *pawn, u"Physics") == kFalling)
                Frame(*call.self).latent_action = kLanding;
        });
    }
}
