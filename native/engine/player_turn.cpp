#include "player_turn.h"

#include "blows.h"
#include "input_hints.h"
#include "level_steps.h"
#include "player_camera.h"
#include "reach.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "statistics.h"
#include "hands.h"
#include "weapon_breaks.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kNone = 0, kFalling = 2;                           // of Actor.EPhysics
        constexpr uint8_t kSimulatedProxy = 1, kAutonomousProxy = 2, kAuthority = 3; // of Actor.ENetRole

        bool HasState(ScriptMachine& m, ScriptObject& body, uint32_t which) // 82C1A710
        {
            struct Bits
            {
                uint32_t high, low;
            };
            const Bits bits = Field<Bits>(m, body, u"m_PawnState");
            return ((uint64_t(bits.high) << 32 | bits.low) >> which & 1) != 0;
        }

        // 82AE0480, 82AE0590: whether the player looks into the bag
        bool IsBagOpen(ScriptMachine& m, EngineState& state, ScriptObject& game)
        {
            ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, game, u"Inventory"));
            ScriptObject* const screen = bag ? Field<ScriptObject*>(m, *bag, u"ScreenTemplate") : nullptr;
            ScriptObject* const view = screen ? m.Use(Field<ScriptObject*>(m, *state.engine, u"GameViewport")) : nullptr;
            ScriptObject* const screens = view ? m.Use(Field<ScriptObject*>(m, *view, u"GuiManager")) : nullptr;
            if (!screens)
                return false;
            const ScriptName name = m.NameFrom(m.NameOf(screen));
            const ScriptArray& open = Field<ScriptArray>(m, *screens, u"Screens"); // 82A39548
            for (int32_t i = 0; i < open.count; i++)
                if (InList(m, *screens, u"Screens", open, i).Get<ScriptName>(u"Identifier") == name)
                    return true;
            return false;
        }

        // How somebody gets from one place to another, for the statistics
        const char16_t* WayOfMoving(ScriptMachine& m, ScriptObject& body)
        {
            constexpr uint32_t kSliding = 26;
            if (HasState(m, body, kSliding))
                return u"player.distance.sliding";
            if (Field<uint8_t>(m, body, u"Physics") == kFalling) // 82C15BE8
                throw NotWritten("whether somebody falls or only steps down");
            for (const uint32_t slow : { 0u, 2u, 3u, 15u, 10u })
                if (HasState(m, body, slow))
                    return u"player.distance.walking";
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, body, u"Controller")); // 82C25E18
            if (!controller || !Is(m, *controller, u"Engine.PlayerController") || Field<uint8_t>(m, *controller, u"bRun") != 0)
                return u"player.distance.walking";
            const Vector& way = Field<Vector>(m, body, u"Velocity");
            return std::sqrt(MulAdd(way.x, way.x, way.y * way.y)) > 210.5f ? u"player.distance.running" : u"player.distance.walking";
        }

        // How the player is, and how long and how far they went
        void Count(ScriptMachine& m, EngineState& state, ScriptObject& all, ScriptObject& body, float seconds)
        {
            SetStatistic(m, all, m.NameFrom(u"player.health"), float(Field<int32_t>(m, body, u"Health")) / float(Field<int32_t>(m, body, u"HealthMax")) * 100.0f);
            ScriptObject& game = *m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game")); // it is there, as it has the statistics
            ScriptObject* const world = m.Use(Field<ScriptObject*>(m, game, u"WorldState"));   // 82B931D0
            if (!world)
                throw ScriptError("a game without its two worlds");
            if (const uint8_t which = Inside(m, *world, u"WorldType").Get<uint8_t>(u"Current"); which < 2)
            {
                const char16_t* const what = IsBagOpen(m, state, game) ? u"player.spendtime.inventory" : which == 1 ? u"player.spendtime.otherworld" : u"player.spendtime.realworld";
                AddToStatistic(m, all, m.NameFrom(what), seconds, true);
            }
            const Vector& way = Field<Vector>(m, body, u"Velocity");
            const float far_along = float(double(std::sqrt(MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y))) * seconds) * 0.01); // in metres
            if (far_along > 0.0f)
                AddToStatistic(m, all, m.NameFrom(WayOfMoving(m, body)), far_along, true);
        }

        // 827C1790: a frame of what listens to the player's keys; -1 for the time when the frame's work is done
        void TickInput(ScriptMachine& m, ScriptObject& input, float seconds)
        {
            if (Is(m, input, u"Engine.UIInteraction"))
                throw NotWritten("something else that listens to the player's keys");
            if (!Is(m, input, u"Engine.Input")) // 82616EB0
                ;
            else if (seconds != -1.0f)
            {
                if (Field<ScriptArray>(m, input, u"PressedKeys").count > 0) // 82C67358
                    throw NotWritten("keys that are held down");
            }
            else // what the scripts read of the sticks is for one frame. The original has a list of these variables, AxisArray.
                for (const ObjectType* type = input.type; type; type = type->parent)
                    for (const ObjectVariable& v : type->variables)
                    {
                        constexpr uint64_t kInput = 0x4;
                        if (v.type == VariableType::Float && (v.flags & kInput))
                            for (uint32_t i = 0; i < v.count; i++)
                                *reinterpret_cast<float*>(input.data + v.offset + i * v.element_size) = 0.0f;
                    }
            m.Event(input, u"Tick", seconds);
        }

        // 82548040: a part of the way to another angle; at once if it is far
        int32_t Follow(int32_t now, int32_t to, float seconds)
        {
            to &= 0xFFFF;
            if (std::abs(to - now) > 32767)
                (now > to ? to : now) += 65536;
            if (std::abs(to - now) > 4096)
                return to & 0xFFFF;
            const float part = seconds * 24.0f;
            return WholeNumber(MulAdd(1.0f - part >= 0.0f ? part : 1.0f, float(to - now), float(now))) & 0xFFFF;
        }

        // 825480F0: how somebody whom the player watches looks around
        void FollowView(ScriptMachine& m, ScriptObject& controller, ScriptObject& body, float seconds)
        {
            Rotator& to = Field<Rotator>(m, controller, u"TargetViewRotation");
            if (Field<bool>(m, body, u"bSimulateGravity"))
                to.roll = 0;
            Rotator& now = Field<Rotator>(m, controller, u"BlendedTargetViewRotation");
            now = { Follow(now.pitch, to.pitch, seconds), Follow(now.yaw, to.yaw, seconds), Follow(now.roll, to.roll, seconds) };
        }

        // 82546AB0
        void ShowSelf(ScriptMachine& m, EngineState& state, ScriptObject& controller)
        {
            if (!Field<ScriptObject*>(m, controller, u"Pawn"))
                return;
            for (ScriptObject* one = Field<ScriptObject*>(m, *WorldInfo(state), u"ControllerList"); one; one = Field<ScriptObject*>(m, *one, u"NextController"))
                if (one != &controller)
                    throw NotWritten("whether another character sees the player");
        }

        bool Gone(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, actor, u"bDeleteMe"); }

        // 826073C8
        void TickPlayer(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds)
        {
            Field<bool>(m, controller, u"bTicked") = state.ticked;
            if (Field<uint8_t>(m, controller, u"RemoteRole") == kAutonomousProxy) // 82541408
            {
                ScriptObject* const player = Field<ScriptObject*>(m, controller, u"Player");
                if (!player || !Is(m, *player, u"Engine.LocalPlayer"))
                    throw NotWritten("a player on another machine");
            }
            const uint8_t role = Field<uint8_t>(m, controller, u"Role");
            if (role >= kSimulatedProxy)
            {
                if (!Field<ScriptObject*>(m, controller, u"PlayerInput"))
                    m.Event(controller, u"InitInputSystem");
                const auto listeners = [&](float time) {
                    const ScriptArray& all = Field<ScriptArray>(m, controller, u"Interactions");
                    for (int32_t i = 0; i < all.count; i++)
                        if (ScriptObject* one = At(all, i))
                            TickInput(m, *one, time);
                };
                listeners(seconds);
                if (Field<ScriptObject*>(m, controller, u"PlayerInput"))
                    m.Event(controller, u"PlayerTick", seconds);
                listeners(-1.0f);
                RunState(m, controller, seconds);
                RunTimers(m, controller, seconds);
                if (Gone(m, controller))
                    return;
                if (Field<uint8_t>(m, controller, u"Physics") != kNone && role != kAutonomousProxy)
                    PerformPhysics(m, state, controller, seconds);
                if (ScriptObject* seen = Field<ScriptObject*>(m, controller, u"ViewTarget"); seen && seen != Field<ScriptObject*>(m, controller, u"Pawn") && Is(m, *seen, u"Engine.Pawn"))
                    FollowView(m, controller, *seen, seconds);
                if (!Gone(m, controller))
                    TickSpecial(m, controller, seconds);
            }
            if (Field<uint8_t>(m, controller, u"Role") != kAuthority)
                return;
            float& sight = Field<float>(m, controller, u"SightCounter");
            if (sight < 0.0f)
                sight = Field<float>(m, controller, u"SightCounterInterval") + sight;
            sight -= seconds;
            if (ScriptObject* body = Field<ScriptObject*>(m, controller, u"Pawn"); body && !Field<bool>(m, *body, u"bHidden"))
                ShowSelf(m, state, controller);
        }

        // 82C1A388: the water that somebody stands in
        void FindWater(ScriptMachine& m, EngineState& state, ScriptObject& body)
        {
            Field<ScriptObject*>(m, body, u"WaterVolume") = nullptr;
            Field<float>(m, body, u"WaterVolumeSinkRatio") = 0.0f;
            Vector size;
            if (ScriptObject* c = m.Use(Field<ScriptObject*>(m, body, u"CylinderComponent")))
                size = { Field<float>(m, *c, u"CollisionRadius"), Field<float>(m, *c, u"CollisionRadius"), Field<float>(m, *c, u"CollisionHeight") };
            for (const LineHit& hit : WorldPlaces(m, state, Field<Vector>(m, body, u"Location"), size, kTraceVolumes | kTracePhysicsVolumes))
                if (hit.actor && Is(m, *hit.actor, u"SHGame.SHWaterVolume"))
                    throw NotWritten("how deep somebody stands in water"); // 82C1A068
        }

        // 82C25D98
        bool IsWet(ScriptMachine& m, ScriptObject& body)
        {
            ScriptObject *const shower = m.Use(Field<ScriptObject*>(m, body, u"ShowerEffect")), *const water = m.Use(Field<ScriptObject*>(m, body, u"WaterEffect"));
            if (!shower)
                throw ScriptError("a body without what makes it wet");
            if (Field<float>(m, *shower, u"WaterIntensity") > 0.666f)
                return true;
            if (!water)
                throw ScriptError("a body without what makes it wet");
            const float a = Field<float>(m, *water, u"WaterBlendStrength"), b = Field<float>(m, *water, u"WaterBlendStrength2");
            return (a - b >= 0.0f ? a : b) > 0.333f;
        }

        // 82C2E028: wet people leave other traces
        void TellFootSteps(ScriptMachine& m, ScriptObject& manager, ScriptObject& body, bool wet)
        {
            ScriptArray& records = Field<ScriptArray>(m, manager, u"m_FootStepRecords");
            const auto record = [&](int32_t i) { return InList(m, manager, u"m_FootStepRecords", records, i); };
            ScriptObject* const mesh = Field<ScriptObject*>(m, body, u"Mesh");
            if (!wet)
            {
                for (int32_t i = 0; i < records.count; i++)
                    if (record(i).Get<ScriptObject*>(u"m_Mesh") == mesh)
                        record(i).Get<int32_t>(u"m_Flags") &= ~1;
                ScriptArray& all = Field<ScriptArray>(m, manager, u"m_WetPawns"); // 824ACC50
                for (int32_t i = all.count; i-- > 0;)
                    if (At(all, i) == &body)
                        RemoveFromArray(ElementOf(m, manager, u"m_WetPawns"), all, i, 1);
                return;
            }
            bool known = false;
            for (int32_t i = 0; i < records.count; i++)
                known |= record(i).Get<ScriptObject*>(u"m_Mesh") == mesh;
            if (ScriptObject* traces = m.Use(Field<ScriptObject*>(m, body, u"m_FootStepsData")); traces && !known)
                throw NotWritten("the traces of wet feet"); // 82C36C68
            Append(m, manager, u"m_WetPawns", &body); // 823BC520: it may be there already
        }

        // 82C137E0: somebody on a floor above the player's has no shadow there
        void FadeShadow(ScriptMachine& m, EngineState& state, ScriptObject& body)
        {
            ScriptObject* const player = FirstPlayer(m, state);
            ScriptObject* const other = player ? m.Use(Field<ScriptObject*>(m, *player, u"Pawn")) : nullptr;
            if (!other || !Is(m, *other, u"SHGame.SHPawn"))
                return;
            const auto feet = [&](ScriptObject& whose) {
                ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, whose, u"Mesh"));
                if (!mesh)
                    throw ScriptError("a body without its mesh");
                const Members bounds = Inside(m, *mesh, u"Bounds");
                return bounds.Get<Vector>(u"Origin").z - bounds.Get<Vector>(u"BoxExtent").z;
            };
            const float theirs = feet(*other);
            const bool above = feet(body) - theirs > Field<float>(m, body, u"ZShadowFadingDistance");
            ScriptObject* const light = m.Use(Field<ScriptObject*>(m, body, u"LightEnvironment"));
            if (!light)
                throw ScriptError("a body without its light");
            bool &mesh_casts = Field<bool>(m, *Field<ScriptObject*>(m, body, u"Mesh"), u"CastShadow"), &light_casts = Field<bool>(m, *light, u"bCastShadows");
            if (above && (mesh_casts || light_casts))
                if (const auto it = state.surroundings.find(light); it != state.surroundings.end())
                    it->second.first = true;
            mesh_casts = light_casts = !above && Field<bool>(m, body, u"DefaultShadowCastSettings");
        }
    }

    void TickFright(ScriptMachine& m, ScriptObject& controller, float seconds)
    {
        ScriptObject* const body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
        if (!body || !Is(m, *body, u"SHGame.SHPawn"))
            return;
        float level = 0.0f;
        ScriptArray& scares = Field<ScriptArray>(m, controller, u"ScareImpulses");
        for (int32_t i = 0; i < scares.count; i++)
        {
            const Members one = InList(m, controller, u"ScareImpulses", scares, i);
            float& left = one.Get<float>(u"Time2Go");
            if (!(left > seconds))
            {
                RemoveFromArray(ElementOf(m, controller, u"ScareImpulses"), scares, i--, 1);
                continue;
            }
            const float decay = one.Get<float>(u"DecayTime");
            level = MulAdd(one.Get<float>(u"Value"), left < decay ? left / decay : 1.0f, level);
            left -= seconds;
        }
        const auto blend = [&](const char16_t* value, const char16_t* target, const char16_t* time) {
            float &now = Field<float>(m, controller, value), &left = Field<float>(m, controller, time);
            const float part = seconds < left ? seconds / left : 1.0f, after = left - seconds;
            left = after >= 0.0f ? after : 0.0f;
            return now = MulAdd(Field<float>(m, controller, target) - now, part, now);
        };
        const float least = blend(u"ScareMinLevel", u"TargetScareMinLevel", u"ScareMinLevelTime2Go"), most = blend(u"ScareMaxLevel", u"TargetScareMaxLevel", u"ScareMaxLevelTime2Go");
        level = level < least ? least : level < most ? level : most;
        Field<float>(m, *body, u"ScareLevel") = level < 0.0f ? 0.0f : level < 1.0f ? level : 1.0f;
    }

    void TickController(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds)
    {
        ScriptObject* const statistics = Statistics(m, state);
        ScriptObject* body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
        if (body && !Is(m, *body, u"SHGame.SHPawn"))
            body = nullptr;
        if (ScriptObject* cheats = m.Use(Field<ScriptObject*>(m, controller, u"CheatManager")); cheats && Is(m, *cheats, u"SHGame.SHCheatManager") && Field<bool>(m, *cheats, u"bShowAudioListener"))
            throw NotWritten("a cheat that shows where the player hears"); // 82BF7218
        if (body)
            Field<Vector>(m, controller, u"Location") = Field<Vector>(m, *body, u"Location");
        if (statistics && body && !Field<bool>(m, controller, u"bCinematicMode"))
            Count(m, state, *statistics, *body, seconds);
        TickFright(m, controller, seconds);
        TickPlayer(m, state, controller, seconds);
    }

    bool TickBody(ScriptMachine& m, EngineState& state, ScriptObject& body, float seconds)
    {
        if (Field<bool>(m, body, u"m_DoNotTick"))
            return false;
        // 82688840
        if (ScriptObject* base = m.Use(Field<ScriptObject*>(m, body, u"Base")); base && Field<bool>(m, body, u"bNeedsBaseTickedFirst") && Field<bool>(m, *base, u"bTicked") != state.ticked &&
                                                                                !Field<bool>(m, *base, u"bStatic") && !Field<bool>(m, *base, u"bTickIsDisabled") &&
                                                                                Field<uint8_t>(m, *base, u"TickGroup") == Field<uint8_t>(m, body, u"TickGroup"))
            TickActor(m, state, *base, seconds);
        TickAsActor(m, state, body, seconds);
        if (!Is(m, body, u"SHGame.SHPlayerPawn"))
            throw NotWritten("a character that is not the player");
        FindWater(m, state, body);
        const bool wet = IsWet(m, body);
        if (bool& before = Field<bool>(m, body, u"m_WasWet"); before != wet)
            if (ScriptObject* manager = state.foot_steps)
            {
                before = wet;
                TellFootSteps(m, *manager, body, wet);
            }
        const Matrix turned = Matrix::FromRotationAndOrigin(Field<Rotator>(m, body, u"Rotation"), {});
        const float by = Field<float>(m, body, u"m_MeleeAttackTargetEnum_Offset");
        const Vector& at = Field<Vector>(m, body, u"Location");
        Field<Vector>(m, body, u"m_MeleeAttackTargetEnum_Center") = { at.x + turned.m[0][0] * by, at.y + turned.m[0][1] * by, at.z + turned.m[0][2] * by };
        if (Field<ScriptObject*>(m, body, u"DissolveEffect"))
            throw NotWritten("a body that dissolves");
        if (ScriptObject* attached = m.Use(Field<ScriptObject*>(m, body, u"SocketDataInstances")); attached && Field<ScriptArray>(m, *attached, u"Instances").count > 0) // 82BABDB8
            throw NotWritten("what is attached to a body");
        ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, body, u"Controller")); // 8267D490
        if (!controller || !Is(m, *controller, u"Engine.PlayerController"))
            throw NotWritten("a character without the player's controls");
        if (ScriptObject* mesh = m.Use(Field<ScriptObject*>(m, body, u"Mesh")); mesh && Is(m, *mesh, u"SHGame.SHAnimSkelMeshComponent"))
        {
            // Somebody who was blocked stands still for a while, and then moves faster and faster until all is as before.
            float &wait = Field<float>(m, body, u"m_BlockedSlowdownTimer"), &rate = Field<float>(m, *mesh, u"AnimRateScale");
            if (wait > 0.0f)
            {
                const float left = wait - seconds;
                wait = -left >= 0.0f ? 0.0f : left;
                rate = 0.0f;
            }
            else if (rate < 1.0f)
            {
                const float next = seconds / Field<float>(m, body, u"m_BlockedSlowdownRecoveryTime") + rate;
                rate = 1.0f - next >= 0.0f ? next : 1.0f;
            }
        }
        FadeShadow(m, state, body);
        return true;
    }

    bool HasPawnState(ScriptMachine& m, ScriptObject& body, uint32_t which)
    {
        const ObjectVariable& bits = *body.type->by_name.at({ m.World().Names().Index(u"m_PawnState"), 0 });
        return reinterpret_cast<const uint32_t*>(body.data + bits.offset)[which < 32] >> (which & 31) & 1;
    }

    void SetPawnState(ScriptMachine& m, ScriptObject& body, uint32_t which, bool on, ScriptObject* what)
    {
        const ObjectVariable& bits = *body.type->by_name.at({ m.World().Names().Index(u"m_PawnState"), 0 });
        uint32_t& word = reinterpret_cast<uint32_t*>(body.data + bits.offset)[which < 32];
        word = on ? word | 1u << (which & 31) : word & ~(1u << (which & 31));
        const ObjectVariable& data = *body.type->by_name.at({ m.World().Names().Index(u"m_PawnStateData"), 0 });
        reinterpret_cast<ScriptObject**>(body.data + data.offset)[which] = on ? what : nullptr;

        // Whom the player knocks down is counted.
        constexpr uint32_t kLies = 11;
        constexpr int32_t kBusy = 2; // of an action
        if (!on || which != kLies)
            return;
        const ScriptArray& actions = Field<ScriptArray>(m, body, u"m_ActiveActions");
        for (int32_t i = 0; i < actions.count; i++)
            if (ScriptObject* harm = As(m, At(actions, i), u"SHGame.PawnActionDamage"); harm && Field<int32_t>(m, *harm, u"m_Status") == kBusy)
            {
                ScriptObject* const by = As(m, Inside(m, *harm, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_Instigator"), u"SHGame.SHPawn");
                if (by && As(m, Field<ScriptObject*>(m, *by, u"Controller"), u"SHGame.SHPlayerController") && Field<bool>(m, body, u"m_CountIntoStatistics"))
                    throw NotWritten("counting whom the player knocks down"); // 82C1BF78
                break;
            }
    }

    namespace
    {
        // 82C13A38, function 1332: whether what somebody does is over, and what they have in the hand
        void CheckActions(ScriptMachine& m, ScriptObject& body)
        {
            if (Field<ScriptArray>(m, body, u"m_ActiveActions").count > 0)
                throw NotWritten("whether what somebody does is over");
            constexpr uint32_t kWeapon = 5, kItem = 17, kGadget = 18; // 82C1A838
            ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, body, u"m_InventoryController"));
            if (!hands)
                throw ScriptError("a body without hands");
            const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints");
            ScriptObject* item = points.count > 0 ? m.Use(InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item")) : nullptr;
            if (item && !Is(m, *item, u"SHGame.SHInventory"))
                item = nullptr;
            const auto held = [&](uint32_t which, const char16_t* cls) { SetPawnState(m, body, which, item && Is(m, *item, cls), item); };
            held(kWeapon, u"SHGame.SHInventory_Weapon"), held(kGadget, u"SHGame.SHInventory_Gadget"), held(kItem, u"SHGame.SHInventory");
        }
    }

    namespace
    {
        ScriptObject* TheGame(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const game = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game"));
            return game && Is(m, *game, u"SHGame.SHGameInfo") ? game : nullptr;
        }

        // What an object is part of, if that is a body
        ScriptObject* BodyOf(ScriptMachine& m, ScriptObject& part, const char16_t* cls)
        {
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, part, u"Outer"));
            return As(m, body, cls);
        }

        // Something for every material of a body that has values of its own. Function 632 of a mesh: 82709620
        template <typename Do> void EachMaterial(ScriptMachine& m, ScriptObject& body, bool all, Do what)
        {
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, body, u"Mesh"));
            if (!mesh)
                return;
            const ScriptArray& own = Field<ScriptArray>(m, *mesh, u"Materials");
            ScriptObject* const model = m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh"));
            const ScriptArray* const usual = model ? &Field<ScriptArray>(m, *model, u"Materials") : nullptr;
            const int32_t count = all ? own.count : usual ? usual->count : 0;
            for (int32_t i = 0; i < count; i++)
            {
                ScriptObject* one = i < own.count ? m.Use(At(own, i)) : nullptr;
                if (!one && usual && i < usual->count)
                    one = m.Use(At(*usual, i));
                if (one && Is(m, *one, u"Engine.MaterialInstanceConstant"))
                    what(*one);
            }
        }

        // 82AF1590, function 296
        void FinishHands(ScriptMachine& m, ScriptObject& hands)
        {
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, hands, u"m_Pawn"));
            ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, hands, u"m_InvManager"));
            if (!body || !bag)
                throw ScriptError("hands without a body or a bag");
            constexpr uint32_t kBlocks = 2; // of m_PawnState
            if (bool& blocking = Field<bool>(m, hands, u"m_Blocking"); blocking != HasState(m, *body, kBlocks))
            {
                blocking = !blocking;
                const ScriptArray& points = Field<ScriptArray>(m, hands, u"m_AttachPoints");
                for (int32_t i = 0; i < points.count; i++)
                    if (ScriptObject* weapon = m.Use(InList(m, hands, u"m_AttachPoints", points, i).Get<ScriptObject*>(u"m_Weapon")); weapon && Field<ScriptObject*>(m, *weapon, u"m_Mesh")) // 82BAF718
                        throw NotWritten("a weapon that somebody begins or ends to block with");
            }
            // Function 320 of each thing; it is empty for most
            const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
            for (int32_t i = 0; i < slots.count; i++)
            {
                ScriptObject* const thing = m.Use(InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item"));
                if (!thing)
                    throw ScriptError("a place in the bag without a thing");
                for (const char16_t* busy : { u"SHGame.SHInventory_GadgetFlashUV", u"SHGame.SHInventory_GadgetLighter", u"SHGame.SHInventory_GadgetRecorder", u"SHGame.SHInventory_GadgetWalkieTalkie", u"SHGame.SHInventory_WeaponFlashlight" })
                    if (Is(m, *thing, busy)) // 82B02DB0, 82B04830, 82B05328, 82B05AA8, 82AFE090
                        throw NotWritten("lights and radios in the bag, each frame");
            }
        }

        // 82C25A88: whether somebody has a lamp, in the first hand or the bag
        bool HasLamp(ScriptMachine& m, ScriptObject& body)
        {
            const auto lamp = [&](ScriptObject* thing) { return thing && Is(m, *m.Use(thing), u"SHGame.SHInventory_GadgetFlashUV"); };
            if (ScriptObject* hands = m.Use(Field<ScriptObject*>(m, body, u"m_InventoryController")))
                if (const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints"); points.count > 0 && lamp(InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item")))
                    return true;
            if (ScriptObject* bag = m.Use(Field<ScriptObject*>(m, body, u"m_InventoryManager")))
            {
                const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
                for (int32_t i = 0; i < slots.count; i++)
                    if (lamp(InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item")))
                        return true;
            }
            return false;
        }

        // 82AE4BA8, function 284 of the mark in the middle of the picture
        void TickCrosshair(ScriptMachine& m, ScriptObject& mark)
        {
            if (Field<bool>(m, mark, u"bDirty"))
                throw NotWritten("the mark for aiming");
        }

        // 82C305D0, function 288 of what draws a body's wounds
        void TickWounds(ScriptMachine& m, ScriptObject& wounds)
        {
            if (ScriptObject* body = BodyOf(m, wounds, u"SHGame.SHPawn"); body && Field<int32_t>(m, *body, u"Health") != WholeNumber(Field<float>(m, wounds, u"LastPlayersHealth")))
                throw NotWritten("a new wound that shows");
            bool& skip = Field<bool>(m, wounds, u"bRenderHalfFrameRateSwitch");
            if (Field<bool>(m, wounds, u"DataInitialized") && !skip) // 82C309B8
                throw NotWritten("the picture with a body's wounds");
            skip = !skip;
        }

        // 82C30BA0: a second, older line of wetness dries
        void DryOldWater(ScriptMachine& m, ScriptObject& water)
        {
            const auto f = [&](const char16_t* name) -> float& { return Field<float>(m, water, name); };
            float &height = f(u"WaterHeight"), &older = f(u"WaterHeight2"), &strength = f(u"WaterBlendStrength2");
            const float dries = f(u"DrySpeedFactor"), seconds = f(u"DeltaTimeWatering");
            if (older < height && strength == 0.0f)
                older = height, height = 0.0f, strength = f(u"WaterBlendStrength");
            const float left = LessMul(1.0f / (strength * strength) * seconds, dries, strength);
            strength = f(u"materialWaterBlendStrength2") = left >= 0.0f ? left : 0.0f;
            if (strength < 0.3)
                older = strength > 0.0f ? LessMul(seconds, dries, older) : 0.0f;
            f(u"materialWaterHeight2") = older;
        }

        // 82C30C40: how high somebody is wet, and how much
        void WetBody(ScriptMachine& m, ScriptObject& water, float depth, float seconds)
        {
            const auto f = [&](const char16_t* name) -> float& { return Field<float>(m, water, name); };
            float &now = f(u"CurrentDepth"), &height = f(u"WaterHeight"), &strength = f(u"WaterBlendStrength"), &older = f(u"WaterBlendStrength2");
            now = depth / f(u"ActorHeight");
            f(u"DeltaTimeWatering") = seconds;
            if (depth > 0.0f)
            {
                if (now > 1.0f)
                    now = 1.0f;
                if (now < height - 0.1f || older != 0.0f)
                    DryOldWater(m, water);
                if (now > height)
                    height = f(u"materialWaterHeight") = now;
                const float most = f(u"MaxWaterBlendStrength"), next = MulAdd((most - strength) * f(u"WetSpeedFactor"), seconds, strength);
                strength = f(u"materialWaterBlendStrength") = next - most >= 0.0f ? most : next;
            }
            else if (height != 0.0f)
            {
                if (height < 0.0f)
                    height = f(u"materialWaterHeight") = 0.0f;
                else
                {
                    const float dries = f(u"DrySpeedFactor"), left = LessMul(1.0f / (strength * strength) * dries, seconds, strength);
                    strength = f(u"materialWaterBlendStrength") = left >= 0.0f ? left : 0.0f;
                    if (strength < 0.3)
                        height = f(u"materialWaterHeight") = strength > 0.0f ? LessMul(dries, seconds, height) : 0.0f;
                }
                if (older > 0.0f)
                    DryOldWater(m, water);
            }
            // Function 288, 82C30E10
            if (ScriptObject* body = BodyOf(m, water, u"SHGame.SHPlayerPawn"))
                EachMaterial(m, *body, true, [&](ScriptObject& material) {
                    SetMaterialNumber(m, material, m.NameFrom(u"WaterHeight"), f(u"materialWaterHeight"));
                    SetMaterialNumber(m, material, m.NameFrom(u"WaterBlendStrength"), f(u"materialWaterBlendStrength"));
                    SetMaterialNumber(m, material, m.NameFrom(u"WaterHeight2"), f(u"materialWaterHeight2"));
                    SetMaterialNumber(m, material, m.NameFrom(u"WaterBlendStrength2"), f(u"materialWaterBlendStrength2"));
                    SetMaterialColour(m, material, m.NameFrom(u"codeWaterColor"), Field<std::array<float, 4>>(m, water, u"WaterColor"));
                });
        }

        // 82C47860, function 284: showers and rain make somebody wet
        void ShowerBody(ScriptMachine& m, EngineState& state, ScriptObject& shower, float seconds)
        {
            ScriptObject* const body = BodyOf(m, shower, u"SHGame.SHPawn");
            if (!body)
                return;
            float& wet = Field<float>(m, shower, u"WaterIntensity");
            std::array<float, 4>& colour = Field<std::array<float, 4>>(m, shower, u"CurrentWaterColor");
            const auto towards = [&](const std::array<float, 4>& other, float part) {
                for (size_t i = 0; i < 4; i++)
                    colour[i] = colour[i] + (other[i] - colour[i]) * part;
            };
            constexpr std::array<float, 4> kWhite = { 1.0f, 1.0f, 1.0f, 1.0f };
            ScriptObject* area = nullptr;
            const ScriptArray& touching = Field<ScriptArray>(m, *body, u"Touching");
            for (int32_t i = 0; i < touching.count && !area; i++)
                if (ScriptObject* one = m.Use(At(touching, i)); one && Is(m, *one, u"SHGame.SHShowerVolume") && Field<bool>(m, *one, u"bCollideActors"))
                    area = one;
            ScriptObject *const game = TheGame(m, state), *const effects = game ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
            if (area)
            {
                const float part = seconds / Field<float>(m, *area, u"WaterStrength"), next = part + wet; // 82C32700
                wet = next - 1.0f >= 0.0f ? 1.0f : next;
                towards(Field<std::array<float, 4>>(m, *area, u"WaterColor"), part); // 82C326D8
            }
            else if (effects && (Field<int32_t>(m, *effects, u"EnabledEffectsMask") & 1) && Field<float>(m, *effects, u"MaximumCharacterWatering") > 0.0f) // 82C4A2B0, 82C4BA20
            {
                const float most = Field<float>(m, *effects, u"MaximumCharacterWatering"), next = MulAdd(seconds, 0.05f, wet); // 823E8BB0
                wet = next - most >= 0.0f ? most : next;
                towards(kWhite, seconds / Field<float>(m, shower, u"IntensityFalloff"));
            }
            else
            {
                const float part = seconds / Field<float>(m, shower, u"IntensityFalloff"), next = wet - part;
                wet = next >= 0.0f ? next : 0.0f;
                towards(kWhite, part);
            }
            if (!Field<ScriptObject*>(m, *body, u"Mesh"))
                throw ScriptError("a body without its mesh");
            EachMaterial(m, *body, true, [&](ScriptObject& material) {
                SetMaterialNumber(m, material, m.NameFrom(u"DryToWetRatio"), wet);
                SetMaterialColour(m, material, m.NameFrom(u"ShowerWaterColor"), colour);
            });
        }

        // 82C2C638, function 288: a body that is close to the camera is seen through; whether it did something
        bool FadeNearCamera(ScriptMachine& m, EngineState& state, ScriptObject& dither, float seconds_given)
        {
            (void)seconds_given; // the original takes the game's own time
            ScriptObject* const game = TheGame(m, state);
            if (!Field<bool>(m, dither, u"bIsEnabled") || !game)
                return false;
            const float seconds = Field<float>(m, *game, u"RealDeltaTime"); // 82B67328
            ScriptObject* const body = BodyOf(m, dither, u"SHGame.SHPlayerPawn");
            float& strength = Field<float>(m, dither, u"DitherStrength");
            const auto show = [&] { // 82C2CA98
                const ScriptName name = m.NameFrom(u"codeDitherStrength");
                if (body)
                    EachMaterial(m, *body, false, [&](ScriptObject& material) { SetMaterialNumber(m, material, name, strength); });
                const ScriptArray& more = Field<ScriptArray>(m, dither, u"Materials");
                for (int32_t i = 0; i < more.count; i++)
                    if (ScriptObject* material = m.Use(At(more, i)))
                        SetMaterialNumber(m, *material, name, strength);
                    else
                        throw ScriptError("a body that fades without a material");
            };
            ScriptObject* const controller = body ? m.Use(Field<ScriptObject*>(m, *body, u"Controller")) : nullptr;
            const bool film = controller && Is(m, *controller, u"SHGame.SHPlayerController") && Field<bool>(m, *controller, u"bCinematicMode");
            ScriptObject* camera = nullptr;
            if (body && !film)
            {
                if (!Field<ScriptObject*>(m, *game, u"SHSpecialEffects"))
                    throw ScriptError("a game without its effects");
                const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); // 82C4B600
                ScriptObject* const first = players.count > 0 ? m.Use(Field<ScriptObject*>(m, *m.Use(At(players, 0)), u"Actor")) : nullptr;
                camera = first ? m.Use(Field<ScriptObject*>(m, *first, u"PlayerCamera")) : nullptr;
                if (camera && !Is(m, *camera, u"SHGame.SHPlayerCamera"))
                    camera = nullptr;
            }
            if (!camera)
            {
                strength = 0.0f;
                show();
                return false;
            }
            const Vector &from = Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"), &at = Field<Vector>(m, *body, u"Location"); // 82B46738
            const float x = at.x - from.x, y = at.y - from.y, above = std::fabs(at.z - from.z) - 100.0f;
            const float distance = std::sqrt(MulAdd(y, y, x * x)) + (above >= 0.0f ? above : 0.0f), time = Field<float>(m, dither, u"TransitionTime");
            if (distance < Field<float>(m, dither, u"TresholdDistance"))
            {
                const float next = seconds / time + strength;
                strength = next - 1.0f >= 0.0f ? 1.0f : next;
            }
            else if (strength > 0.0f)
            {
                Field<bool>(m, *body, u"bUseDitherAndDissolveShaderChunk") = true;
                const float next = strength - seconds / time;
                strength = next >= 0.0f ? next : 0.0f;
            }
            else
                strength = 0.0f;
            show();
            return true;
        }

        // 82C24420: the heart hears of a wound, or of health that comes back
        void TellHeart(ScriptMachine& m, ScriptObject& heart, int32_t damage, int32_t health)
        {
            const auto f = [&](const char16_t* name) -> float& { return Field<float>(m, heart, name); };
            const auto b = [&](const char16_t* name) -> bool& { return Field<bool>(m, heart, name); };
            int32_t& lost = Field<int32_t>(m, heart, u"ShockDamage");
            lost += damage;
            Field<int32_t>(m, heart, u"PawnHealth") = health;
            if (b(u"bForceHeartBeat"))
                return;
            if (!b(u"ShockCheckStarted"))
            {
                b(u"ShockCheckStarted") = true, f(u"ShockAccumTime") = 0.0f;
                return;
            }
            if (!(f(u"ShockAccumTime") < f(u"MaxShockAccumTime")))
            {
                lost = damage, b(u"ShockCheckStarted") = false;
                return;
            }
            if (float(lost) < f(u"ShockTreshold"))
                return;
            b(u"bShockActive") = true;
            if (b(u"bDisabled"))
                return;
            f(u"BeatInterval") = f(u"ShockInterval"), f(u"CurrentVolume") = f(u"ShockVolume");
            b(u"bFadeOut") = false, b(u"bPlaySound") = true;
            f(u"FadeOutTime") = 0.0f, f(u"CurrentInterval") = 0.0f;
        }

        // 82C244F8: the heart is heard when the health is low, or for a while after a shock
        void TickHeart(ScriptMachine& m, EngineState& state, ScriptObject& heart, float seconds)
        {
            const auto f = [&](const char16_t* name) -> float& { return Field<float>(m, heart, name); };
            const auto b = [&](const char16_t* name) -> bool& { return Field<bool>(m, heart, name); };
            if (!b(u"bForceHeartBeat"))
            {
                if (b(u"ShockCheckStarted"))
                    f(u"ShockAccumTime") += seconds;
                const int32_t points = Field<int32_t>(m, heart, u"PawnHealth");
                const float health = float(points), low = f(u"NormalTreshold");
                bool& normal = b(u"bNormalActive");
                if (!(health > low) && points > 0)
                {
                    if (!normal)
                    {
                        normal = true;
                        if (!b(u"bDisabled"))
                        {
                            f(u"FadeOutTime") = 0.0f, f(u"BeatInterval") = f(u"NormalInterval"), f(u"CurrentInterval") = 0.0f, f(u"CurrentVolume") = f(u"NormalVolume");
                            b(u"bFadeOut") = false, b(u"bPlaySound") = true;
                        }
                    }
                }
                else if (normal)
                    f(u"FadeOutTime") = f(u"NormalFadeOutTime"), b(u"bFadeOut") = true, normal = false;
                if (b(u"bShockActive"))
                {
                    float& lasts = f(u"CurrentShockDuration");
                    lasts += seconds;
                    if (!(lasts < f(u"ShockDuration")))
                    {
                        b(u"bShockActive") = false, lasts = 0.0f;
                        if (health > low)
                            b(u"bFadeOut") = true, f(u"FadeOutTime") = f(u"ShockFadeOutTime");
                    }
                }
            }
            if (b(u"bPlaySound"))
            {
                float& wait = f(u"CurrentInterval");
                if (wait > 0.0f)
                    wait -= seconds;
                else
                {
                    wait = f(u"BeatInterval");
                    ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, heart, u"HeartBeatAudio"));
                    if (!sound)
                        throw ScriptError("a heart without its sound");
                    if (!Field<bool>(m, *sound, u"bWasPlaying") || Field<bool>(m, *sound, u"bFinished"))
                        FadeSoundIn(m, state, *sound, 0.0f, f(u"CurrentVolume"));
                }
            }
            if (b(u"bFadeOut"))
            {
                float &time = f(u"FadeOutTime"), &volume = f(u"CurrentVolume");
                if (time > 0.0001)
                    volume = LessMul(volume / time, seconds, volume);
                else
                    volume = 0.0f, b(u"bFadeOut") = false, b(u"bForceHeartBeat") = false, b(u"bPlaySound") = false;
                time -= seconds;
            }
        }

        // 82C19C60, function 1264: the breath for running, and 82C19D58, function 1284: the strength for blows
        void TickStamina(ScriptMachine& m, ScriptObject& body, float seconds)
        {
            const auto f = [&](const char16_t* name) -> float& { return Field<float>(m, body, name); };
            ScriptObject* controller = m.Use(Field<ScriptObject*>(m, body, u"Controller"));
            if (controller && !Is(m, *controller, u"SHGame.SHPlayerController"))
                controller = nullptr;
            const auto within = [](float value, float most) { return value < 0.0f ? 0.0f : value < most ? value : most; };
            if (controller && !Field<bool>(m, body, u"m_StaminaUnlimited"))
            {
                const Vector& way = Field<Vector>(m, body, u"Velocity");
                const float speed = std::sqrt(MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)));
                constexpr double kStands = 0x1.5798ee2308c3ap-27; // 1e-8
                const float change = f(speed < kStands ? u"m_StaminaModificationWhileStanding" : Field<uint8_t>(m, *controller, u"bRun") == 1 ? u"m_StaminaModificationWhileWalking" : u"m_StaminaModificationWhileRunning");
                f(u"m_Stamina") = within(MulAdd(change, seconds, f(u"m_Stamina")), f(u"m_MaximalStamina"));
            }
            else
                f(u"m_Stamina") = f(u"m_MaximalStamina");
            if (!controller)
                return;
            if (Field<ScriptArray>(m, body, u"m_ActiveActions").count > 0)
                throw NotWritten("the strength for blows while somebody does something");
            f(u"m_CombatStamina") = within(MulAdd(f(u"m_CombatStaminaRegeneration"), seconds, f(u"m_CombatStamina")), f(u"m_MaximalCombatStamina"));
        }

        // 82C253D0, function 1548, without an action: what the player sees at the edges with little health
        void ShowHealth(ScriptMachine& m, ScriptObject& body)
        {
            const float health = float(Field<int32_t>(m, body, u"Health"));
            ScriptObject* const pictures = m.Use(Field<ScriptObject*>(m, body, u"PostProcesses"));
            if (!pictures)
                throw ScriptError("a body without its pictures");
            const ScriptArray& all = Field<ScriptArray>(m, *pictures, u"PlayerPostProcesses");
            constexpr int32_t kBleeding = 3, kDeath = 7;
            if (all.count <= kDeath)
                throw ScriptError("a body without all its pictures");
            InList(m, *pictures, u"PlayerPostProcesses", all, kBleeding).Get<float>(u"Value") = 1.0f - health / float(Field<int32_t>(m, body, u"HealthMax")); // 82C31848
            ScriptObject& death = *m.Use(InList(m, *pictures, u"PlayerPostProcesses", all, kDeath).Get<ScriptObject*>(u"PlayerPostProcess"));               // 82C31910
            constexpr uint8_t kStays = 2;
            if (!(health > 0.0f) || (Field<bool>(m, death, u"Active") && Field<uint8_t>(m, death, u"Usage") != kStays))
                throw NotWritten("the picture of the player's death");
        }

        // 82C314B0, function 288: what the player sees of wounds, a lamp in the eyes and so on. Each has a strength, and time to end by itself.
        void TickPictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures)
        {
            const ScriptArray& all = Field<ScriptArray>(m, pictures, u"PlayerPostProcesses");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members entry = InList(m, pictures, u"PlayerPostProcesses", all, i);
                ScriptObject* const one = m.Use(entry.Get<ScriptObject*>(u"PlayerPostProcess"));
                if (!one)
                    throw ScriptError("a picture effect that is missing");
                if (!Field<bool>(m, *one, u"Active"))
                    continue;
                // 82A0EB20, 82A0EB90: how much of its time is over. Before the world's first moment nothing is.
                constexpr double kNothing = 0x1.5798ee2308c3ap-27; // 1e-8
                const float now = Now(m, state), lasts = float(Field<float>(m, *one, u"Duration") + kNothing), passed = now - Field<float>(m, *one, u"StartTime");
                const float part = (passed - lasts >= 0.0f ? lasts : passed) / lasts;
                const float over = now == 0.0f ? 0.0f : part, left = now == 0.0f ? 0.0f : float((1.0 - part) + part * 0.0f);
                constexpr uint8_t kEndsByItself = 1;
                if (Field<uint8_t>(m, *one, u"Usage") == kEndsByItself && over == 1.0f) // 82C51088
                    throw NotWritten("a picture effect that ends");
                const float value = entry.Get<float>(u"Value");
                const auto f = [&](const char16_t* name) { return Field<float>(m, *one, name); };
                const auto show = [&](const char16_t* material, const char16_t* name, float number) {
                    ScriptObject* const of = m.Use(Field<ScriptObject*>(m, *one, material));
                    if (!of)
                        throw ScriptError("a picture effect without its material");
                    SetMaterialNumber(m, *of, m.NameFrom(name), number);
                };
                // Function 304 of each
                if (Is(m, *one, u"SHGame.PlayerPostProcessHit")) // 82C51468
                {
                    const float strength = f(u"HitEffectStrength"), pale = MulSub(left, 2.0f, 1.0f);
                    show(u"MaterialInstance1", u"BloodTexStrength", f(u"BloodTexStrengthFactor") * strength * left);
                    show(u"MaterialInstance1", u"SceneSaturationStrength", (pale >= 0.0f ? pale : 0.0f) * strength);
                    show(u"MaterialInstance1", u"codeFlashbackBlendStrength", strength * left);
                }
                else if (Is(m, *one, u"SHGame.PlayerPostProcessScreamer")) // 82C51750
                {
                    show(u"MaterialInstance1", u"BloodTexStrength", f(u"ScreamerBloodTexStrengthFactor") * left);
                    show(u"MaterialInstance1", u"SceneSaturationStrength", float(left * 0.75));
                    show(u"MaterialInstance1", u"codeFlashbackBlendStrength", left);
                }
                else if (Is(m, *one, u"SHGame.PlayerPostProcessBleedOut")) // 82C50FF0
                {
                    const float much = value - 0.666f;
                    show(u"MaterialInstance1", u"codeBleedOutStrength", value < 0.666 ? 0.0f : (much >= 0.0f ? much : 0.0f) * 3.0f * f(u"BleedOutEffectIntensity"));
                }
                else if (Is(m, *one, u"SHGame.PlayerPostProcessBalancing")) // 82C50E18
                    show(u"MaterialInstance1", u"codePulseIntensity", f(u"PulseIncreaseCoeff") * value);
                else if (Is(m, *one, u"SHGame.PlayerPostProcessJPTentacleHit")) // 82C51640
                {
                    const float late = over - 0.2f, fast = over * 20.0f, slow = (late >= 0.0f ? late : 0.0f) * 1.25f;
                    show(u"Material", u"BlendBlurParameter", (fast - 1.0f >= 0.0f ? 1.0f : fast) - (slow - 1.0f >= 0.0f ? 1.0f : slow));
                }
                else if (Is(m, *one, u"SHGame.PlayerPostProcessFlashlight")) // 82C511A0
                {
                    ScriptObject* const player = PlayerCameraOf(m, state) ? m.Use(Field<ScriptObject*>(m, *PlayerCameraOf(m, state), u"PCOwner")) : nullptr;
                    ScriptObject* const body = player ? As(m, m.Use(Field<ScriptObject*>(m, *player, u"Pawn")), u"SHGame.SHPlayerPawn") : nullptr;
                    if (body && HasLamp(m, *body))
                        throw NotWritten("a lamp that shines into the camera");
                    show(u"MaterialInstance1", u"codeFlashlightIntensity", 0.0f);
                }
                else if (!Is(m, *one, u"SHGame.PlayerPostProcessAddUber") && !Is(m, *one, u"SHGame.PlayerPostProcessDeath")) // 82A0BD40
                    throw NotWritten("another picture effect");
            }
        }

        // 8267DF78, function 1036: a body remembers its last two noises, and those who can hear learn of them
        void MakeNoise(ScriptMachine& m, EngineState& state, ScriptObject& body, ScriptObject& maker, float loudness)
        {
            ScriptObject* const world = WorldInfo(state);
            if (!Field<ScriptObject*>(m, body, u"Controller") || Field<bool>(m, *world, u"bPlayersOnly"))
                return;
            if (&maker == &body || Field<ScriptObject*>(m, maker, u"Owner") == &body) // 8267DF48
            {
                ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, body, u"Instigator"));
                if (!owner)
                    throw ScriptError("a noise of nobody");
                loudness = Field<float>(m, *owner, u"SoundDampening") * loudness;
            }
            else
                loudness = 1.0f * loudness;
            struct Noise
            {
                Vector& place;
                float &time, &loudness;
            };
            const Noise first{ Field<Vector>(m, body, u"noise1spot"), Field<float>(m, body, u"noise1time"), Field<float>(m, body, u"noise1loudness") };
            const Noise second{ Field<Vector>(m, body, u"noise2spot"), Field<float>(m, body, u"noise2time"), Field<float>(m, body, u"noise2loudness") };
            const float now = Field<float>(m, *world, u"TimeSeconds");
            const Vector here = Field<Vector>(m, maker, u"Location");
            constexpr float kNear = 2500.0f;
            const float recent = now - 0.2f;
            for (const Noise* noise : { &first, &second })
            {
                const float x = noise->place.x - here.x, y = noise->place.y - here.y, z = noise->place.z - here.z;
                if (noise->time > recent && MulAdd(x, x, MulAdd(y, y, z * z)) < kNear && noise->loudness >= loudness * 0.9f)
                    return;
            }
            const float old = now - 0.18f;
            const auto store = [&](const Noise& to) { to.time = now, to.place = here, to.loudness = loudness; };
            const float x = first.place.x - here.x, y = first.place.y - here.y, z = first.place.z - here.z;
            if (first.time < old)
                store(first);
            else if (second.time < old)
                store(second);
            else if ((MulAdd(x, x, MulAdd(z, z, y * y)) < kNear && first.loudness <= loudness) || !(second.loudness > loudness))
                store(first);
            for (ScriptObject* one = m.Use(Field<ScriptObject*>(m, *world, u"ControllerList")); one; one = m.Use(Field<ScriptObject*>(m, *one, u"NextController")))
                if (ScriptObject* own = Field<ScriptObject*>(m, *one, u"Pawn"); own && own != &body && !Is(m, *one, u"Engine.PlayerController")) // function 944
                    throw NotWritten("a character that hears a noise");
        }

        // 82C24C68, function 1544: who is killed by shadows fades away, with what is attached
        void FadeAway(ScriptMachine& m, EngineState& state, ScriptObject& body, float seconds)
        {
            (void)seconds; // the original takes the game's own time
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, body, u"Mesh"));
            if (!mesh)
                throw ScriptError("a body without its mesh");
            const auto each = [&](ScriptObject& part, auto what) {
                const ScriptArray& all = Field<ScriptArray>(m, part, u"Materials");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* one = As(m, m.Use(At(all, i)), u"Engine.MaterialInstance"))
                        what(*one);
            };
            float& gone = Field<float>(m, body, u"ChaseDistanceRatio");
            bool &chased = Field<bool>(m, body, u"ChaseState"), &chunk = Field<bool>(m, body, u"bUseDitherAndDissolveShaderChunk");
            if (!chased)
            {
                if (Field<bool>(m, body, u"bKilledByShadeMass"))
                {
                    ScriptObject* const game = TheGame(m, state);
                    if (!game)
                        return;
                    const float next = MulAdd(Field<float>(m, *game, u"RealDeltaTime"), 0.1f, gone);
                    chunk = true;
                    gone = next - 1.0f >= 0.0f ? 1.0f : next;
                    const ScriptArray& parts = Field<ScriptArray>(m, *mesh, u"Attachments");
                    for (int32_t i = 0; i < parts.count; i++)
                        if (ScriptObject* part = As(m, m.Use(InList(m, *mesh, u"Attachments", parts, i).Get<ScriptObject*>(u"Component")), u"Engine.SkeletalMeshComponent"))
                            each(*part, [&](ScriptObject& material) { SetMaterialNumber(m, material, m.NameFrom(u"codeDissolveRatio"), gone); });
                }
                else
                    gone = 0.0f;
            }
            each(*mesh, [&](ScriptObject& material) {
                SetMaterialNumber(m, material, m.NameFrom(u"codeDissolveRatio"), gone);
                SetMaterialNumber(m, material, m.NameFrom(u"MaskClamp"), chased ? 1.0f : 0.0f);
            });
            if (gone > 0.0001)
                chunk = true;
            chased = false;
        }

        // Function 1392 of a body, 82C184E8, and 82C24820 for the player's
        void TickSpecifics(ScriptMachine& m, EngineState& state, ScriptObject& body, float seconds)
        {
            if (!Is(m, body, u"SHGame.SHPawnCharlesBase"))
                throw NotWritten("what another kind of character does in each frame");
            if (!Field<bool>(m, body, u"m_DoNotTick"))
            {
                TickStamina(m, body, seconds);
                const ScriptArray& parts = Field<ScriptArray>(m, body, u"m_ActiveComponents");
                for (int32_t i = 0; i < parts.count; i++)
                    if (At(parts, i))
                        throw NotWritten("sounds and particles of a character that are over");
                if (Field<ScriptObject*>(m, body, u"m_BatArchetype") && Field<ScriptObject*>(m, body, u"m_BatMaterial"))
                    throw NotWritten("bats");
            }
            int32_t& health = Field<int32_t>(m, body, u"Health");
            if (health <= 0)
                return;
            ScriptObject* const heart = m.Use(Field<ScriptObject*>(m, body, u"HeartBeatEffect"));
            if (!heart)
                throw ScriptError("a body without a heart");
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, body, u"Controller"));
            if (!controller || !Is(m, *controller, u"SHGame.SHPlayerController") || !Field<bool>(m, *controller, u"bCinematicMode")) // 82BF7BB8
                TickHeart(m, state, *heart, seconds);
            const Members heals = Inside(m, body, u"AutoHealDef");
            if (health >= heals.Get<int32_t>(u"m_HealthTreshold"))
                return;
            state.healing += seconds;
            if (state.healing < 1.0f)
                return;
            state.healing = 0.0f;
            health = std::min(health + heals.Get<int32_t>(u"m_HpPerSecond"), Field<int32_t>(m, body, u"HealthMax"));
            TellHeart(m, *heart, 0, health);
            ShowHealth(m, body);
        }

        // 82BF78C8: which way the player goes, by the stick and the view
        Vector WayToGo(const Vector& stick, const Rotator& view)
        {
            const float push = std::sqrt(MulAdd(stick.y, stick.y, MulAdd(stick.z, stick.z, stick.x * stick.x)));
            if (push < 0.05f)
                return {};
            const float scale = push > 0.9f ? 2.0f / push : MulAdd(push - 0.05f, 0x1.2d2d2ep+0f, 1.0f) / push;
            const float x = scale * stick.x, y = scale * stick.y, z = stick.z * scale;
            const Matrix a = Matrix::FromRotationAndOrigin(view, {});
            const auto one = [&](size_t i, size_t first, float u, size_t last, float v) { return MulAdd(a.m[3][i], 0.0f, MulAdd(a.m[last][i], v, MulAdd(a.m[2][i], z, a.m[first][i] * u))); };
            return { one(0, 1, y, 0, x), one(1, 0, x, 1, y), one(2, 0, x, 1, y) };
        }

        ScriptObject* CameraOf(ScriptMachine& m, ScriptObject& controller)
        {
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, controller, u"PlayerCamera"));
            return camera && Is(m, *camera, u"SHGame.SHPlayerCamera") ? camera : nullptr;
        }

        // 82BF7760: whether the view has just been cut to look another way
        bool IsViewCut(ScriptMachine& m, ScriptObject& controller)
        {
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
            ScriptObject* const camera = body && Is(m, *body, u"SHGame.SHPawn") ? CameraOf(m, controller) : nullptr;
            if (!camera || !Field<bool>(m, *camera, u"bViewRotationCut"))
                return false;
            Field<bool>(m, *camera, u"bViewRotationCut") = false;
            const uint32_t turn = uint32_t(Field<Rotator>(m, *camera, u"ViewRotationCut").yaw) - uint32_t(Field<Rotator>(m, *body, u"ViewRotation").yaw);
            constexpr float kDegrees = 0x1.68p-8f; // 360 / 65,536
            return std::fabs(float(int16_t(uint16_t(turn))) * kDegrees) > 30.0f;
        }

        // 82BF7850: whether the camera that is active lets the player do something
        bool MayMove(ScriptMachine& m, ScriptObject& controller)
        {
            ScriptObject* const camera = CameraOf(m, controller);
            if (!camera)
                return true;
            const ScriptArray& all = Field<ScriptArray>(m, *camera, u"CameraActors");
            ScriptObject* const last = all.count > 0 ? m.Use(InList(m, *camera, u"CameraActors", all, all.count - 1).Get<ScriptObject*>(u"CameraActor")) : nullptr;
            return !last || !Is(m, *last, u"SHGame.SHCameraActor") || Field<bool>(m, *last, u"bEnablePlayerInput");
        }

        // 82BF8508: with a view that leans to the side, the sticks do too. The original makes a turn to the side of the lean, not a lean.
        void LeanSticks(ScriptMachine& m, ScriptObject& controller, Rotator& turn)
        {
            ScriptObject* const body = m.Use(Field<ScriptObject*>(m, controller, u"Pawn"));
            ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, controller, u"PlayerCamera"));
            const int32_t lean = camera ? Field<Rotator>(m, *camera, u"Rotation").roll : 0;
            if (!body || !Is(m, *body, u"SHGame.SHPawn") || lean == 0)
                return;
            constexpr float kDegrees = 0x1.68p-8f, kUnits = 0x1.6c16c2p+7f;
            const Matrix a = Matrix::FromRotationAndOrigin({ 0, lean, 0 }, {});
            Vector& stick = Field<Vector>(m, *body, u"InputMove");
            const auto one = [&](size_t i) { return MulAdd(a.m[0][i], stick.x, MulAdd(a.m[1][i], stick.y, a.m[2][i] * stick.z)) + a.m[3][i] * 0.0f; };
            const Vector moved{ one(0), one(1), one(2) };
            stick = std::fabs(float(lean) * kDegrees) > 90.0f ? Vector{ -moved.x, moved.y, 0.0f } : moved;
            const float pitch = float(turn.pitch) * kDegrees, yaw = float(turn.yaw) * kDegrees;
            const auto angle = [&](size_t i) { return WholeNumber((MulAdd(a.m[2][i], 0.0f, MulAdd(a.m[1][i], yaw, a.m[0][i] * pitch)) + a.m[3][i] * 0.0f) * kUnits); };
            turn = { angle(0), angle(1), 0 };
        }
    }

    void RegisterPlayerTurns(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHPlayerInput.SequenceRuleAdded", [&state](NativeCall& call) { // 82B8DAB0
            ScriptObject* const rule = call.machine.Use(call.Get<ScriptObject*>(0));
            if (!rule)
                throw ScriptError("nothing that was to be pressed");
            RuleHasCome(call.machine, state, *call.self, *rule);
        });
        machine.Register(u"SHGame.SHPlayerInput.SequenceRulesRemoved", [](NativeCall& call) { // 82B8DBD0
            ScriptObject* const layer = call.machine.Use(call.Get<ScriptObject*>(0));
            if (!layer)
                throw ScriptError("no layer whose keys have gone");
            RulesHaveGone(call.machine, *call.self, *layer);
        });
        machine.Register(u"SHGame.SHPlayerInput.UpdateHud", [&state](NativeCall& call) { UpdateHints(call.machine, state, *call.self); }); // 82B86290
        machine.Register(u"SHGame.SHPlayerInput.Update", [&state](NativeCall& call) { // 82B8DD28: every ten minutes, for all inputs together
            state.input_checked += call.Get<float>(0, 0.0f);
            if (state.input_checked >= 600.0f) // 82C66EA0: for a build that was shown at a fair
                throw NotWritten("whether this build is one for a fair");
        });
        machine.Register(u"SHGame.SHPawn.CheckActiveActions", [](NativeCall& call) { CheckActions(call.machine, *call.self); }); // 82B8A558
        for (const char16_t* name : { u"SHGame.SHPawn.PawnSpecificTick", u"SHGame.SHPawnCharlesBase.PawnSpecificTick", u"SHGame.SHPawnScreamerBase.PawnSpecificTick" })
            machine.Register(name, [&state](NativeCall& call) { TickSpecifics(call.machine, state, *call.self, call.Get<float>(0, 0.0f)); }); // 82B8AE90
        machine.Register(u"SHGame.SHPawn.GetWaterVolume", [](NativeCall& call) { // 82B8AC10, 82C1A540
            ScriptMachine& m = call.machine;
            ScriptObject* const volume = Field<ScriptObject*>(m, *call.self, u"WaterVolume");
            call.Get<float>(0) = volume ? Field<float>(m, *call.self, u"WaterVolumeSinkRatio") : 0.0f;
            call.Return(volume);
        });
        machine.Register(u"SHGame.SHInventoryController.PreProcessActions", [&state](NativeCall& call) { TickHands(call.machine, state, *call.self, call.Get<float>(0, 0.0f)); }); // 82B8C010
        machine.Register(u"SHGame.SHInventoryController.PostProcessActions", [](NativeCall& call) { FinishHands(call.machine, *call.self); });                              // 82B58490
        machine.Register(u"SHGame.SHInteractionManager.Update", [&state](NativeCall& call) { UpdateReach(call.machine, state, *call.self); }); // 82B12EC8
        machine.Register(u"SHGame.SHPlayerPostProcess.Tick", [&state](NativeCall& call) { TickPictures(call.machine, state, *call.self); }); // 82B8C010
        machine.Register(u"SHGame.SHPlayerPawn.UpdateChaseMaterialInstances", [&state](NativeCall& call) { FadeAway(call.machine, state, *call.self, call.Get<float>(0, 0.0f)); }); // 82B89328
        machine.Register(u"Engine.Actor.MakeNoise", [&state](NativeCall& call) { // 825AEA80
            ScriptMachine& m = call.machine;
            constexpr uint8_t kClient = 3; // of WorldInfo.ENetMode
            if (ScriptObject* by = m.Use(Field<ScriptObject*>(m, *call.self, u"Instigator")); by && Field<uint8_t>(m, *WorldInfo(state), u"NetMode") != kClient)
                MakeNoise(m, state, *by, *call.self, call.Get<float>(0, 0.0f));
        });
        machine.Register(u"SHGame.Crosshair.Tick", [](NativeCall& call) { TickCrosshair(call.machine, *call.self); });                                                       // 82B8C398
        machine.Register(u"SHGame.SHPawnHitEffectBase.UpdateHitEffect", [](NativeCall& call) { TickWounds(call.machine, *call.self); });                                // 82B904C0
        machine.Register(u"SHGame.SHPawnWaterEffect.UpdateWaterEffect", [](NativeCall& call) { // 82B88920
            WetBody(call.machine, *call.self, call.Get<float>(0, 0.0f), call.Get<float>(1, 0.0f));
            call.Return(true);
        });
        machine.Register(u"SHGame.SHPawnWaterEffect.UpdateWaterEffectAndColor", [](NativeCall& call) { // 82B88810
            Field<std::array<float, 4>>(call.machine, *call.self, u"WaterColor") = call.Get<std::array<float, 4>>(2);
            WetBody(call.machine, *call.self, call.Get<float>(0, 0.0f), call.Get<float>(1, 0.0f));
            call.Return(true);
        });
        machine.Register(u"SHGame.SHPawnDitherEffect.UpdateDistanceBasedDithering", [&state](NativeCall& call) { call.Return(FadeNearCamera(call.machine, state, *call.self, call.Get<float>(0, 0.0f))); }); // 82B88D30
        machine.Register(u"SHGame.SHPawnShowerEffect.UpdateMaterialsOnAssociatedActors", [&state](NativeCall& call) { ShowerBody(call.machine, state, *call.self, call.Get<float>(0, 0.0f)); });            // 82B8C398
        machine.Register(u"SHGame.SHPlayerController.ComputeMoveVelocity", [](NativeCall& call) { call.Return(WayToGo(call.Get<Vector>(0), call.Get<Rotator>(1))); }); // 82B8DF28
        machine.Register(u"SHGame.SHPlayerController.IsChangeInViewTarget", [](NativeCall& call) { call.Return(IsViewCut(call.machine, *call.self)); });              // 82B8DE98
        machine.Register(u"SHGame.SHPlayerController.IsPlayerInputEnabled", [](NativeCall& call) { call.Return(MayMove(call.machine, *call.self)); });                // 82B8DEE0
        machine.Register(u"SHGame.SHPlayerController.FixInputToRoll", [](NativeCall& call) { LeanSticks(call.machine, *call.self, call.Get<Rotator>(0)); });          // 82B8E018
        machine.Register(u"SHGame.SHPlayerController.DebugAllwaysRun", [](NativeCall& call) { call.Return(false); });                                                  // 82B8E870, 82882AD0
    }

    // 82AF1168, function 288 of what somebody has in the hands
    void TickHands(ScriptMachine& m, EngineState& state, ScriptObject& hands, float seconds)
    {
        const ScriptArray& kinds = Field<ScriptArray>(m, hands, u"m_Actions");
        for (int32_t i = 0; i < kinds.count; i++)
            for (const char16_t* name : { u"m_Active", u"m_Buffered" })
            {
                const Members kind = InList(m, hands, u"m_Actions", kinds, i);
                ScriptArray& all = kind.Get<ScriptArray>(name);
                for (int32_t k = all.count; k-- > 0;)
                    if (At(all, k))
                        throw NotWritten("what somebody does with a thing in the hand");
                    else
                        RemoveFromArray(kind.ElementOf(name), all, k, 1);
            }
        const ScriptArray& points = Field<ScriptArray>(m, hands, u"m_AttachPoints");
        for (int32_t i = 0; i < points.count; i++)
        {
            const Members point = InList(m, hands, u"m_AttachPoints", points, i);
            if (ScriptObject* blow = m.Use(point.Get<ScriptObject*>(u"m_AttackM")); blow && Field<ScriptObject*>(m, *blow, u"m_AttackAction"))
                if (Broken left; GoOnWithBlow(m, state, *blow, seconds, left))
                    ChangeWeapon(m, state, hands, i, left.weapon ? 1 : 2, left.weapon, left.model);
            if (ScriptObject* shot = m.Use(point.Get<ScriptObject*>(u"m_AttackF")))
            {
                const auto over = [&](const char16_t* name) {
                    float& left = Field<float>(m, *shot, name);
                    return left >= 0.0f && (left -= seconds) <= 0.0f;
                };
                if (over(u"m_LightTime"))
                    if (ScriptObject* light = m.Use(Field<ScriptObject*>(m, *shot, u"m_Light")); !light || Field<bool>(m, *light, u"bEnabled"))
                        throw NotWritten("the end of a shot's light");
                if (over(u"m_Time2Shooting")) // 82B07E00
                    throw NotWritten("a shot");
            }
        }
    }
}
