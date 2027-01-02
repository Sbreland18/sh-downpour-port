#include "actions.h"
#include "animations.h"
#include "books.h"
#include "cloths.h"
#include "achievements.h"
#include "films.h"
#include "player_figure.h"
#include "radios.h"
#include "scenery.h"
#include "shadow_people.h"
#include "gadgets.h"
#include "static_cameras.h"
#include "input_sets.h"
#include "level_steps.h"
#include "loading.h"
#include "lightning.h"
#include "graded_sounds.h"
#include "rain.h"
#include "pickup_places.h"
#include "pickups.h"
#include "engine_turn.h"
#include "map_changes.h"
#include "map_marks.h"
#include "mind_ends.h"
#include "crosshair.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "screen_clouds.h"
#include "minds.h"
#include "newcomers.h"
#include "walkable.h"
#include "weather.h"
#include "data_stores.h"
#include "diary.h"
#include "doors.h"
#include "player_commands.h"
#include "player_camera.h"
#include "ragdolls.h"
#include "root_motion.h"
#include "solid_bodies.h"
#include "player_settings.h"
#include "player_turn.h"
#include "sounds.h"
#include "sight.h"
#include "speech.h"
#include "menu_water.h"
#include "police_cars.h"
#include "water.h"
#include "statistics.h"
#include "saved_games.h"
#include "sequences.h"
#include "components.h"
#include "marks.h"
#include "particles.h"
#include "tree_copies.h"
#include "bone_meshes.h"
#include "face_meshes.h"
#include "text.h"
#include "things_used.h"
#include "vector_math.h"
#include "wounds.h"
#include "volumes.h"
#include "forces.h"
#include "fragments.h"
#include "game_begins.h"
#include "game_window.h"
#include "platform.h"
#include "player_keys.h"
#include "surfaces.h"
#include "world_loading.h"

#include <cmath>

namespace Native
{
    // 82689B90 and the kinds of its function 320
    float Gravity(ScriptMachine& m, const EngineState& state, ScriptObject& o)
    {
        const auto is = [&](const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); };
        if (is(u"Engine.WorldInfo")) // 82689AC0
        {
            float& now = Field<float>(m, o, u"WorldGravityZ");
            if (now == 0.0f)
            {
                const float global = Field<float>(m, o, u"GlobalGravityZ");
                now = global != 0.0f ? global : Field<float>(m, o, u"DefaultGravityZ");
            }
            return now;
        }
        if (is(u"Engine.GravityVolume")) // 824D79A0
            return Field<float>(m, o, u"GravityZ");
        const float own = is(u"Engine.FracturedStaticMeshPart") ? Field<float>(m, o, u"FracPartGravScale") : 1.0f; // 825BE498
        if (state.levels.empty() || state.levels[0].actors.empty() || !state.levels[0].actors[0])
            throw NotWritten("gravity without a world");
        ScriptObject& world = *state.levels[0].actors[0];
        if (is(u"Engine.PhysicsVolume")) // 82689B48
            return Gravity(m, state, world);
        ScriptObject* volume = Field<ScriptObject*>(m, o, u"PhysicsVolume");
        constexpr uint8_t kRigidBody = 10;
        if (Field<uint8_t>(m, o, u"Physics") != kRigidBody)
            return Gravity(m, state, volume ? *volume : world) * own;
        const float gravity = Gravity(m, state, volume ? *volume : world); // function 916 of a volume, 82A77DC0
        return gravity * Field<float>(m, *Field<ScriptObject*>(m, o, u"WorldInfo"), u"RBPhysicsGravityScaling") * own;
    }

    namespace
    {
        // A null class fits everything.
        bool Fits(ScriptMachine& m, ScriptObject& object, const ScriptObject* cls)
        {
            if (!cls)
                return true;
            if (!m.Use(&object)->type || !cls->stored)
                throw NotWritten("a loop with an object of an unknown class");
            return m.Program().IsA(object.type->id, cls->stored);
        }

        // The statements of a foreach, once for each object that `next` gives. The variable is empty after the last.
        template <typename Next> void Loop(NativeCall& call, Next next)
        {
            ScriptMachine::LoopBody body = call.machine.TakeLoop();
            ScriptObject*& found = call.Get<ScriptObject*>(1);
            for (;;)
            {
                found = nullptr;
                ScriptObject* o = next();
                if (!o)
                    break;
                found = o;
                if (!body.Run())
                    return;
            }
            body.End();
        }

        // Objects that point to each other. What follows one is read before its turn.
        template <typename Passes> void LoopChain(NativeCall& call, ScriptObject* first, const char16_t* link, Passes passes)
        {
            Loop(call, [&call, at = first, link, passes]() mutable {
                while (at)
                {
                    ScriptObject* o = at;
                    at = Field<ScriptObject*>(call.machine, *o, link);
                    if (passes(*o))
                        return o;
                }
                return static_cast<ScriptObject*>(nullptr);
            });
        }

        // The list may change while the loop runs.
        template <typename Passes> void LoopList(NativeCall& call, ScriptObject& owner, const char16_t* list, Passes passes)
        {
            Loop(call, [&call, &owner, list, passes, i = 0]() mutable {
                for (;;)
                {
                    const ScriptArray& a = Field<ScriptArray>(call.machine, owner, list);
                    if (i >= a.count)
                        return static_cast<ScriptObject*>(nullptr);
                    if (ScriptObject* o = reinterpret_cast<ScriptObject**>(a.data)[i++]; o && passes(*o))
                        return o;
                }
            });
        }

        // 826C0E60, 826C10F8 with the iterators 823D0DB0 and 823D1110
        void LoopActors(NativeCall& call, EngineState& state, bool dynamic)
        {
            ScriptMachine& m = call.machine;
            const ScriptObject* cls = call.Get<ScriptObject*>(0);
            const ScriptObject* interface_class = call.Get<ScriptObject*>(2);
            const auto start = [&state, dynamic](size_t level) { return dynamic ? state.levels[level].first_dynamic : level ? 1 : 0; }; // not the other levels' WorldInfo
            Loop(call, [&, level = size_t(0), i = start(0)]() mutable {
                for (; level < state.levels.size(); i = ++level < state.levels.size() ? start(level) : 0)
                {
                    const Level& l = state.levels[level];
                    while (!l.leaving && i < l.actors.size())
                    {
                        ScriptObject* o = l.actors[i++];
                        if (!o || (dynamic && Field<bool>(m, *o, u"bStatic")) || Field<bool>(m, *o, u"bDeleteMe") || !Fits(m, *o, cls))
                            continue;
                        if (interface_class && !m.Program().Implements(o->type->id, interface_class->stored))
                            continue;
                        return o;
                    }
                }
                return static_cast<ScriptObject*>(nullptr);
            });
        }

        void RegisterLoops(ScriptMachine& machine, EngineState& state)
        {
            machine.Register(u"Engine.Actor.AllActors", [&state](NativeCall& call) { LoopActors(call, state, false); });
            machine.Register(u"Engine.Actor.DynamicActors", [&state](NativeCall& call) { LoopActors(call, state, true); });
            const auto chain = [&machine](std::u16string_view path, const char16_t* first, const char16_t* link) {
                machine.Register(path, [first, link](NativeCall& call) {
                    const ScriptObject* cls = call.Get<ScriptObject*>(0);
                    LoopChain(call, Field<ScriptObject*>(call.machine, *call.self, first), link, [&call, cls](ScriptObject& o) { return Fits(call.machine, o, cls); });
                });
            };
            chain(u"Engine.WorldInfo.AllControllers", u"ControllerList", u"NextController"); // 826BE210
            chain(u"Engine.WorldInfo.AllNavigationPoints", u"NavigationPointList", u"nextNavigationPoint"); // 826BD7B8
            machine.Register(u"Engine.WorldInfo.ForceGarbageCollection", [&state](NativeCall& call) { // 825A8768
                const bool all = call.Get<bool>(0);
                ClearUp(call.machine, state, all);
            });
            machine.Register(u"Engine.WorldInfo.AllPawns", [](NativeCall& call) { // 826BE4E8
                const ScriptObject* cls = call.Get<ScriptObject*>(0);
                const Vector center = call.Get<Vector>(2);
                const float radius = call.Get<float>(3);
                LoopChain(call, Field<ScriptObject*>(call.machine, *call.self, u"PawnList"), u"NextPawn", [&call, cls, center, radius](ScriptObject& o) {
                    if (!Fits(call.machine, o, cls))
                        return false;
                    if (radius == 0.0f)
                        return true;
                    const Vector at = Field<Vector>(call.machine, o, u"Location");
                    const float x = at.x - center.x, y = at.y - center.y, z = at.z - center.z;
                    const float yz = float(double(z) * double(z) + double(y * y));
                    return !(std::sqrt(float(double(x) * double(x) + double(yz))) > radius);
                });
            });
            machine.Register(u"Engine.InventoryManager.InventoryActors", [](NativeCall& call) { // 826C38A0
                const ScriptObject* cls = call.Get<ScriptObject*>(0);
                // At most 100 are looked at, in case they go round in a circle.
                Loop(call, [&call, cls, at = Field<ScriptObject*>(call.machine, *call.self, u"InventoryChain"), looked = 0]() mutable {
                    while (at && ++looked <= 100)
                    {
                        ScriptObject* o = at;
                        at = Field<ScriptObject*>(call.machine, *o, u"Inventory");
                        if (Fits(call.machine, *o, cls))
                            return o;
                    }
                    return static_cast<ScriptObject*>(nullptr);
                });
            });
            machine.Register(u"Engine.Actor.LocalPlayerControllers", [&state](NativeCall& call) { // 826C3AB8
                const ScriptObject* cls = call.Get<ScriptObject*>(0);
                if (!cls)
                {
                    call.machine.TakeLoop().End();
                    return;
                }
                Loop(call, [&call, &state, cls, i = 0]() mutable {
                    for (;;)
                    {
                        const ScriptArray& players = Field<ScriptArray>(call.machine, *state.engine, u"GamePlayers");
                        if (i >= players.count)
                            return static_cast<ScriptObject*>(nullptr);
                        if (ScriptObject* player = reinterpret_cast<ScriptObject**>(players.data)[i++])
                            if (ScriptObject* o = Field<ScriptObject*>(call.machine, *player, u"Actor"); o && Fits(call.machine, *o, cls))
                                return o;
                    }
                });
            });
            for (const auto& [path, list] : { std::pair{ u"Engine.Actor.TouchingActors", u"Touching" }, std::pair{ u"Engine.Actor.BasedActors", u"Attached" } }) // 826C1C70, 826C15E8
                machine.Register(path, [list](NativeCall& call) {
                    const ScriptObject* cls = call.Get<ScriptObject*>(0);
                    LoopList(call, *call.self, list, [&call, cls](ScriptObject& o) { return !Field<bool>(call.machine, o, u"bDeleteMe") && Fits(call.machine, o, cls); });
                });
            machine.Register(u"Engine.Actor.AllOwnedComponents", [](NativeCall& call) { // 826C1A58
                const ScriptObject* cls = call.Get<ScriptObject*>(0);
                if (!cls)
                    throw NotWritten("a loop over components of no class, after which the original loses its place in the code");
                LoopList(call, *call.self, u"AllComponents", [&call, cls](ScriptObject& o) { return Fits(call.machine, o, cls); });
            });
        }

        // An actor's timers of a function and an object; the object is the actor itself if none is given.
        template <typename Use> bool ForTimers(ScriptMachine& m, ScriptObject& actor, ScriptName function, ScriptObject* object, bool any_function, Use use)
        {
            ScriptArray& timers = Field<ScriptArray>(m, actor, u"Timers");
            for (int32_t i = 0; i < timers.count; i++)
            {
                const Members timer = InList(m, actor, u"Timers", timers, i);
                if ((any_function || timer.Get<ScriptName>(u"FuncName") == function) && timer.Get<ScriptObject*>(u"TimerObj") == (object ? object : &actor))
                    if (!use(timer))
                        return true;
            }
            return false;
        }

        template <typename Use> bool ForTimers(NativeCall& call, ScriptName function, ScriptObject* object, bool any_function, Use use)
        {
            return ForTimers(call.machine, *call.self, function, object, any_function, use);
        }

        void RegisterTimers(ScriptMachine& machine)
        {
            const auto function = [](NativeCall& call, size_t i) { return call.Get(i, ScriptName{ call.machine.World().Names().Index(u"Timer"), 0 }); };
            machine.Register(u"Engine.Actor.SetTimer", [function](NativeCall& call) { // 825ADD08
                SetTimer(call.machine, *call.self, call.Get<float>(0), call.Get<bool>(1), function(call, 2), call.Get<ScriptObject*>(3));
            });
            machine.Register(u"Engine.Actor.ClearTimer", [function](NativeCall& call) { ClearTimer(call.machine, *call.self, function(call, 0), call.Get<ScriptObject*>(1)); }); // 825ADE70
            machine.Register(u"Engine.Actor.ClearAllTimers", [](NativeCall& call) { // 825ADF48
                ForTimers(call, {}, call.Get<ScriptObject*>(0), true, [](const Members& t) { return t.Get<float>(u"Rate") = 0.0f, true; });
            });
            machine.Register(u"Engine.Actor.PauseTimer", [function](NativeCall& call) { // 825AE030, 826C0DE0
                ForTimers(call, function(call, 1), call.Get<ScriptObject*>(2), false, [&](const Members& t) { return t.Get<bool>(u"bPaused") = call.Get<bool>(0), true; });
            });
            machine.Register(u"Engine.Actor.IsTimerActive", [function](NativeCall& call) { // 825AE148
                bool active = false;
                ForTimers(call, function(call, 0), call.Get<ScriptObject*>(1), false, [&](const Members& t) { return active = t.Get<float>(u"Rate") > 0.0f, false; });
                call.Return(active);
            });
            for (const auto& [path, value] : { std::pair{ u"Engine.Actor.GetTimerCount", u"Count" }, std::pair{ u"Engine.Actor.GetTimerRate", u"Rate" } }) // 825AE2C8, 825AE428
                machine.Register(path, [function, value](NativeCall& call) {
                    float result = -1.0f;
                    ForTimers(call, function(call, 0), call.Get<ScriptObject*>(1), false, [&](const Members& t) { return result = t.Get<float>(value), false; });
                    call.Return(result);
                });
        }

        // 824A7E80: what is seen by, or hidden from, the owner; also for the actors that this one owns.
        void MarkOwned(ScriptMachine& m, EngineState& state, ScriptObject& actor, int depth = 0)
        {
            if (depth > 200) // the original never ends here
                throw ScriptError("actors that own each other");
            const DefinitionId primitive = m.Program().Find(u"Engine.PrimitiveComponent");
            const ScriptArray& components = Field<ScriptArray>(m, actor, u"AllComponents");
            for (int32_t i = 0; i < components.count; i++)
            {
                ScriptObject* c = reinterpret_cast<ScriptObject**>(components.data)[i];
                if (!c)
                    continue;
                if (m.Program().IsA(m.Use(c)->type->id, primitive) && (Field<bool>(m, actor, u"bOnlyOwnerSee") || Field<bool>(m, *c, u"bOnlyOwnerSee") || Field<bool>(m, *c, u"bOwnerNoSee")))
                    MarkComponent(m, state, *c, Change::Everything);
            }
            const ScriptArray& children = Field<ScriptArray>(m, actor, u"Children");
            for (int32_t i = 0; i < children.count; i++)
                if (ScriptObject* child = reinterpret_cast<ScriptObject**>(children.data)[i]; child && !Field<bool>(m, *child, u"bDeleteMe") && !child->pending_kill)
                    MarkOwned(m, state, *child, depth + 1);
        }

        void RegisterActors(ScriptMachine& machine, EngineState& state)
        {
            machine.Register(u"Engine.Actor.SetOwner", [&state](NativeCall& call) { SetOwner(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 825ABBE8
            machine.Register(u"Engine.Actor.IsOwnedBy", [](NativeCall& call) { // 826C8E78
                const ScriptObject* wanted = call.Get<ScriptObject*>(0);
                const ScriptObject* o = call.self;
                while (o && o != wanted)
                    o = Field<ScriptObject*>(call.machine, const_cast<ScriptObject&>(*o), u"Owner");
                call.Return(o != nullptr);
            });
            machine.Register(u"Engine.Actor.SetHidden", [&state](NativeCall& call) { // 825AD298
                bool& hidden = Field<bool>(call.machine, *call.self, u"bHidden");
                if (hidden == call.Get<bool>(0))
                    return;
                hidden = call.Get<bool>(0);
                Field<bool>(call.machine, *call.self, u"bNetDirty") = true;
                MarkActor(call.machine, state, *call.self, Change::Everything);
            });
            machine.Register(u"Engine.Actor.SetOnlyOwnerSee", [&state](NativeCall& call) { // 825AD348
                Field<bool>(call.machine, *call.self, u"bOnlyOwnerSee") = call.Get<bool>(0);
                MarkActor(call.machine, state, *call.self, Change::Everything);
            });
            machine.Register(u"Engine.Actor.SetDrawScale", [&state](NativeCall& call) { // 825AB5E8
                float& scale = Field<float>(call.machine, *call.self, u"DrawScale");
                if (scale == call.Get<float>(0))
                    return;
                scale = call.Get<float>(0);
                MarkActor(call.machine, state, *call.self, Change::Place);
                Field<bool>(call.machine, *call.self, u"bNetDirty") = true;
            });
            machine.Register(u"Engine.Actor.SetDrawScale3D", [&state](NativeCall& call) { // 825AB698, 824A6868
                Vector& scale = Field<Vector>(call.machine, *call.self, u"DrawScale3D");
                const Vector to = call.Get<Vector>(0);
                if (scale == to)
                    return;
                scale = to;
                MarkActor(call.machine, state, *call.self, Change::Place);
            });
            machine.Register(u"Engine.Actor.SetForcedInitialReplicatedProperty", [](NativeCall& call) { // 825ABC90, 824A9C98
                ScriptMachine& m = call.machine;
                if (!Field<bool>(m, *call.self, u"bStatic") && !Field<bool>(m, *call.self, u"bNoDelete"))
                    return;
                ScriptObject* world = Field<ScriptObject*>(m, *call.self, u"WorldInfo");
                // Kinds of play: 0 alone, 3 as another's guest. Only a host has something to send.
                if (const uint8_t mode = world ? Field<uint8_t>(m, *world, u"NetMode") : 0; mode != 0 && mode != 3)
                    throw NotWritten("a variable for the other players");
            });
            machine.Register(u"Engine.Actor.PlayerCanSeeMe", [](NativeCall& call) { // 825AEB80, 8267DC98: whether it was drawn within the last second
                ScriptMachine& m = call.machine;
                ScriptObject* const world = Field<ScriptObject*>(m, *call.self, u"WorldInfo");
                if (!world)
                    throw ScriptError("an actor without its world");
                if (const uint8_t mode = Field<uint8_t>(m, *world, u"NetMode"); mode != 0 && mode != 3)
                    throw NotWritten("what the players of other computers see");
                call.Return(Field<float>(m, *world, u"TimeSeconds") - Field<float>(m, *call.self, u"LastRenderTime") < 1.0f);
            });
            machine.Register(u"Engine.PlayerController.ServerUpdateLevelVisibility", [](NativeCall&) {}); // 8259A0D0, 825418F0: VERIFIED_NOOP: only for somebody on another computer
            machine.Register(u"Engine.PlayerController.IsLocalPlayerController", [](NativeCall& call) { // 8295A178, 82541408
                ScriptObject* player = Field<ScriptObject*>(call.machine, *call.self, u"Player");
                call.Return(player && call.machine.Program().IsA(call.machine.Use(player)->type->id, call.machine.Program().Find(u"Engine.LocalPlayer")));
            });
            machine.Register(u"Engine.Pawn.SetRemoteViewPitch", [](NativeCall& call) { // 82597A40
                Field<uint8_t>(call.machine, *call.self, u"RemoteViewPitch") = uint8_t(call.Get<int32_t>(0) >> 8);
            });
        }

        // A component's place next to its actor, or another value that the renderer has a copy of.
        template <typename T> void SetPart(NativeCall& call, EngineState& state, const char16_t* name, Change change)
        {
            T& value = Field<T>(call.machine, *call.self, name);
            const T to = call.Get<T>(0);
            if (value == to)
                return;
            value = to;
            MarkComponent(call.machine, state, *call.self, change);
        }

        void RegisterComponents(ScriptMachine& machine, EngineState& state)
        {
            machine.Register(u"Engine.PrimitiveComponent.SetTranslation", [&state](NativeCall& call) { SetPart<Vector>(call, state, u"Translation", Change::Place); }); // 8244C2A8
            machine.Register(u"Engine.PrimitiveComponent.SetRotation", [&state](NativeCall& call) { SetPart<Rotator>(call, state, u"Rotation", Change::Place); }); // 8244C368
            machine.Register(u"Engine.PrimitiveComponent.SetScale", [&state](NativeCall& call) { SetPart<float>(call, state, u"Scale", Change::Place); }); // 8244C420
            machine.Register(u"Engine.LightComponent.SetEnabled", [&state](NativeCall& call) { SetPart<bool>(call, state, u"bEnabled", Change::Everything); }); // 823FB648
            machine.Register(u"Engine.Terrain.CalcLayerBounds", [&state](NativeCall& call) { // 8290F5B8: the part of the ground that each layer covers
                ScriptMachine& m = call.machine;
                ScriptObject& ground = *call.self;
                const ScriptArray& layers = Field<ScriptArray>(m, ground, u"Layers");
                const int32_t width = Field<int32_t>(m, ground, u"NumVerticesX"), height = Field<int32_t>(m, ground, u"NumVerticesY");
                for (int32_t i = 0; i < layers.count; i++)
                {
                    const Members layer = InList(m, ground, u"Layers", layers, i);
                    int32_t &left = layer.Get<int32_t>(u"MinX"), &top = layer.Get<int32_t>(u"MinY"), &right = layer.Get<int32_t>(u"MaxX"), &bottom = layer.Get<int32_t>(u"MaxY");
                    const int32_t alpha = layer.Get<int32_t>(u"AlphaMapIndex");
                    if (i == 0)
                        left = top = 0, right = width - 1, bottom = height - 1;
                    else if (alpha != -1)
                    {
                        const auto it = state.grounds.find(&ground);
                        if (it == state.grounds.end() || size_t(alpha) >= it->second.alphas.size())
                            throw NotWritten("where the layers of the ground are");
                        const std::vector<uint8_t>& weights = it->second.alphas[size_t(alpha)];
                        left = width - 1, top = height - 1, right = bottom = 0;
                        bool any = false;
                        for (int32_t x = 0; x < width; x++)
                            for (int32_t y = 0; y < height; y++)
                                if (weights.at(size_t(y) * size_t(width) + size_t(x)) != 0)
                                    left = std::min(left, x), top = std::min(top, y), right = std::max(right, x), bottom = std::max(bottom, y), any = true;
                        if (!any)
                            left = top = right = bottom = 0;
                    }
                }
            });
            machine.Register(u"Engine.ActorComponent.SetTickGroup", [](NativeCall& call) { Field<uint8_t>(call.machine, *call.self, u"TickGroup") = call.Get<uint8_t>(0); }); // 82594F68
            for (const auto& [path, side] : { std::pair{ u"Engine.CoverLink.GetSlotIdxToLeft", -1 }, std::pair{ u"Engine.CoverLink.GetSlotIdxToRight", 1 } }) // 825A74C8, 825A75C0
                machine.Register(path, [side](NativeCall& call) {
                    const int32_t count = Field<ScriptArray>(call.machine, *call.self, u"Slots").count;
                    int64_t i = int64_t(call.Get<int32_t>(0)) + side * int64_t(call.Get(1, int32_t(1)));
                    if (Field<bool>(call.machine, *call.self, u"bLooped") && (side < 0 ? i < 0 : i >= count))
                    {
                        if (count <= 0)
                            throw ScriptError("a looped cover without places"); // the original never comes back
                        i = side < 0 ? (i % count + count) % count : i % count;
                    }
                    call.Return(i < 0 || i >= count ? -1 : int32_t(i));
                });
        }

        bool SetDesiredRotation(NativeCall& call) { return WishRotation(call.machine, *call.self, call.Get<Rotator>(0), call.Get<bool>(1), call.Get<bool>(2), call.Get(3, -1.0f), call.Get(4, true)); }

        // 826D3E20: the variables that a step of a level script is connected with, of the links with a name or of all.
        void LoopLinked(NativeCall& call)
        {
            ScriptMachine& m = call.machine;
            const ScriptObject* cls = call.Get<ScriptObject*>(0);
            const std::u16string wanted = Folded(call.Get<std::u16string>(2));
            if (!cls)
            {
                m.Warn("VarClass of None passed into SequenceOp::LinkedVariables()");
                m.TakeLoop().End();
                return;
            }
            Loop(call, [&, link = 0, i = 0]() mutable {
                for (;; link++) // as in the original, `i` goes on from one link to the next
                {
                    const ScriptArray& links = Field<ScriptArray>(m, *call.self, u"VariableLinks");
                    if (link >= links.count)
                        return static_cast<ScriptObject*>(nullptr);
                    const Members l = InList(m, *call.self, u"VariableLinks", links, link);
                    if (!wanted.empty() && Folded(l.Get<std::u16string>(u"LinkDesc")) != wanted)
                        continue;
                    const ScriptArray& variables = l.Get<ScriptArray>(u"LinkedVariables");
                    while (i < variables.count)
                        if (ScriptObject* o = reinterpret_cast<ScriptObject**>(variables.data)[i++]; o && Fits(m, *o, cls))
                            return o;
                }
            });
        }

        void RegisterMore(ScriptMachine& machine, EngineState& state)
        {
            for (const char16_t* path : { u"Engine.Actor.GetGravityZ", u"Engine.WorldInfo.GetGravityZ" }) // 825AEFF0
                machine.Register(path, [&state](NativeCall& call) { call.Return(Gravity(call.machine, state, *call.self)); });
            machine.Register(u"Engine.Pawn.SetDesiredRotation", [](NativeCall& call) { call.Return(SetDesiredRotation(call)); }); // 82596E78
            machine.Register(u"Engine.Pawn.ClearPathStep", [](NativeCall&) {}); // VERIFIED_NOOP: 825984C0 calls function 1020, 82A0BD40, which only returns
            machine.Register(u"Engine.SequenceOp.LinkedVariables", LoopLinked);
            machine.Register(u"SHGame.SeqAct_StaticCamera.OnBackPressed", [](NativeCall& call) { // 82B54108
                ScriptObject* const rule = call.Get<ScriptObject*>(0);
                if (!rule)
                    throw ScriptError("a camera hears of a key, but of no rule");
                CameraHearsBack(call.machine, *call.self, *rule);
            });
            machine.Register(u"Engine.SequenceOp.ActivateOutputLink", [](NativeCall& call) { // 8252E0D8
                const int32_t i = call.Get<int32_t>(0);
                const ScriptArray& links = Field<ScriptArray>(call.machine, *call.self, u"OutputLinks");
                if (i < 0 || i >= links.count)
                    return call.Return(false);
                const Members link = InList(call.machine, *call.self, u"OutputLinks", links, i);
                const bool open = !link.Get<bool>(u"bDisabled");
                if (open)
                    link.Get<bool>(u"bHasImpulse") = true;
                call.Return(open);
            });
            machine.Register(u"Engine.SubsystemManager.GetSubsystem", [&state](NativeCall& call) { // 8293BB18, 8293BA98
                const ScriptObject* cls = call.Get<ScriptObject*>(0);
                for (ScriptObject* s : state.subsystems)
                    if (s && (!cls || (cls->stored && call.machine.Program().IsA(call.machine.Use(s)->type->id, cls->stored))))
                        return call.Return(s);
                call.Return(static_cast<ScriptObject*>(nullptr));
            });
            machine.Register(u"Engine.Pawn.IsHumanControlled", [](NativeCall& call) { // 82597F38; function 732 says whether it is a player's
                ScriptObject* controller = call.Get<ScriptObject*>(0);
                if (!controller)
                    controller = Field<ScriptObject*>(call.machine, *call.self, u"Controller");
                call.Return(controller && call.machine.Program().IsA(call.machine.Use(controller)->type->id, call.machine.Program().Find(u"Engine.PlayerController")));
            });
            machine.Register(u"Engine.PlayerController.GetPlayerControllerFromNetId", [&state](NativeCall& call) { // 8259A328
                ScriptMachine& m = call.machine;
                if (state.levels.empty() || state.levels[0].actors.empty() || !state.levels[0].actors[0])
                    throw NotWritten("players without a world");
                const auto wanted = call.Get<std::array<uint32_t, 2>>(0);
                for (ScriptObject* c = Field<ScriptObject*>(m, *state.levels[0].actors[0], u"ControllerList"); c; c = Field<ScriptObject*>(m, *c, u"NextController"))
                    if (m.Program().IsA(m.Use(c)->type->id, m.Program().Find(u"Engine.PlayerController")))
                        if (ScriptObject* about = Field<ScriptObject*>(m, *c, u"PlayerReplicationInfo"); about && Field<std::array<uint32_t, 2>>(m, *about, u"UniqueId") == wanted)
                            return call.Return(c);
                call.Return(static_cast<ScriptObject*>(nullptr));
            });
            machine.Register(u"Engine.Actor.IsInPersistentLevel", [&state](NativeCall& call) { // 825AF568
                ScriptMachine& m = call.machine;
                if (!state.levels.empty() && Field<ScriptObject*>(m, *call.self, u"Outer") == state.levels[0].object)
                    return call.Return(true);
                if (ScriptObject* world = call.Get<bool>(0) ? Field<ScriptObject*>(m, *call.self, u"WorldInfo") : nullptr; world && Field<ScriptArray>(m, *world, u"StreamingLevels").count > 0)
                    throw NotWritten("whether an actor is in the first streamed level");
                call.Return(false);
            });
            for (const auto& [path, name] : { std::pair{ u"OurGameAICommon.AIControllerCommon.GetGameBridge", u"m_GameBridge" }, std::pair{ u"SHGame.SHGameInfo.GetSpecialEffectsManager", u"SHSpecialEffects" } }) // 82AB2E50, 82B8EDE8
                machine.Register(path, [name](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, name)); });
            machine.Register(u"Engine.PlayerController.GetViewTarget", [](NativeCall& call) { // 82598148
                ScriptMachine& m = call.machine;
                if (!m.Program().IsA(call.self->type->id, m.Program().Find(u"SHGame.SHPlayerController")))
                    throw NotWritten("what another kind of player sees"); // 82545F78
                ScriptObject* camera = Field<ScriptObject*>(m, *call.self, u"PlayerCamera"); // 82BF8C08
                if (!camera)
                {
                    call.Return(call.self);
                    return;
                }
                const ObjectVariable& view = *m.Use(camera)->type->by_name.at({ m.World().Names().Index(u"ViewTarget"), 0 });
                call.Return(Members(m, *view.structure, camera->data + view.offset).Get<ScriptObject*>(u"Target"));
            });
            machine.Register(u"GameFramework.GameCrowdAgent.IsPanicked", [](NativeCall& call) { // 8295A178, 82949EF0
                ScriptObject* behavior = Field<ScriptObject*>(call.machine, *call.self, u"CurrentBehavior");
                call.Return(behavior && Field<bool>(call.machine, *behavior, u"bIsPanicked"));
            });
            RegisterShadows(machine, state);
            machine.Register(u"SHGame.SHPawn.GetDoNotTick", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"m_DoNotTick")); }); // 82B89B08, 82C13420
            // 82C25A88, 82C258E8 and 82C25818: a lamp in the hand, or else in a pocket
            struct Lamp
            {
                const char16_t *function, *cls, *held_as;
            };
            static constexpr Lamp kLamps[] = { { u"GetFlashUV", u"SHGame.SHInventory_GadgetFlashUV", u"m_Item" }, { u"GetUVLight", u"SHGame.SHInventory_GadgetUVLight", u"m_Item" },
                { u"GetFlashLight", u"SHGame.SHInventory_WeaponFlashlight", u"m_Weapon" }, { u"GetFlashLightWeapon", u"SHGame.SHInventory_WeaponFlashlight", u"m_Weapon" } };
            for (const Lamp& lamp : kLamps)
                machine.Register(std::u16string(u"SHGame.SHPlayerPawn.") + lamp.function, [&lamp](NativeCall& call) {
                    bool in_hand = false;
                    ScriptObject* const found = FirstCarried(call.machine, *call.self, lamp.cls, in_hand, lamp.held_as);
                    if (found)
                        call.Get<int32_t>(0) = in_hand;
                    call.Return(found);
                });
            machine.Register(u"SHGame.SHInventory_GadgetFlashUV.CinematicMode", [&state](NativeCall& call) { LampInFilm(call.machine, state, *call.self, call.Get<bool>(0)); }); // 82B866B8
            machine.Register(u"SHGame.SHPlayerPawn.SwitchFlashLight", [&state](NativeCall& call) { call.Return(SwitchLampOf(call.machine, state, *call.self, call.Get<uint8_t>(0))); }); // 82B88E80
            machine.Register(u"SHGame.SHPlayerPawn.GetLighter", [](NativeCall& call) { // 82C25C80: in the first hand
                ScriptMachine& m = call.machine;
                ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, *call.self, u"m_InventoryController"));
                const ScriptArray* const all = hands ? &Field<ScriptArray>(m, *hands, u"m_AttachPoints") : nullptr;
                call.Return(all && all->count > 0 ? Steps::As(m, InList(m, *hands, u"m_AttachPoints", *all, 0).Get<ScriptObject*>(u"m_Item"), u"SHGame.SHInventory_GadgetLighter") : nullptr);
            });
            machine.Register(u"SHGame.SHPlayerPawn.GetGoldenWatch", [](NativeCall& call) { // 82C25B58
                ScriptMachine& m = call.machine;
                ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, *call.self, u"m_InventoryManager"));
                if (!bag)
                    throw ScriptError("a player without a bag");
                const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
                ScriptObject* last = nullptr;
                for (int32_t i = 0; i < slots.count; i++)
                    if ((last = Steps::As(m, InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item"), u"SHGame.SHInventory_Puzzle")))
                    {
                        ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, *last, u"m_Definition"));
                        if (!kind)
                            throw ScriptError("a thing that is of no kind");
                        if (CompareText(Inside(m, *kind, u"m_Data").Get<std::u16string>(u"m_ID"), u"GoldenWatch") == 0)
                            break;
                    }
                call.Return(last); // without a watch: what the last slot has, if it is one for riddles
            });
            struct Seen
            {
                const char16_t *function, *variable;
            };
            static constexpr Seen kSeen[] = { { u"GetPlayerClothEffect", u"ClothEffect" }, { u"GetPlayerDitherEffect", u"DitherEffect" }, { u"GetPlayerPostProcess", u"PostProcesses" } }; // 82C25D28, 82C25D18, 82C25D20
            for (const Seen& seen : kSeen)
                machine.Register(std::u16string(u"SHGame.SHPlayerPawn.") + seen.function, [&seen](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *call.self, seen.variable)); });
            machine.Register(u"SHGame.SHPlayerPawn.OnEdgeTouch", [](NativeCall& call) { // 82C25D30
                ScriptObject* const volume = call.Get<ScriptObject*>(0);
                ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"IntersectedEdgeVolumes");
                for (int32_t i = 0; i < all.count; i++)
                    if (Steps::At(all, i) == volume)
                        return;
                Steps::Append(call.machine, *call.self, u"IntersectedEdgeVolumes", volume);
            });
            machine.Register(u"SHGame.SHPlayerPawn.OnEdgeUnTouch", [](NativeCall& call) { // 82C25D60
                ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"IntersectedEdgeVolumes");
                for (int32_t i = all.count; i-- > 0;)
                    if (Steps::At(all, i) == call.Get<ScriptObject*>(0))
                        RemoveFromArray(ElementOf(call.machine, *call.self, u"IntersectedEdgeVolumes"), all, i, 1);
            });
            machine.Register(u"SHGame.SHPawn.IsInFlashlightCone", [&state](NativeCall& call) { // 82B8B8A8
                call.Return(IsInLampLight(call.machine, state, *call.self, call.Get<float>(0), call.Get<uint8_t>(1)));
            });
            machine.Register(u"SHGame.SHPawn.PawnStateIs", [](NativeCall& call) { // 82B8A048, 82C1A710: one bit for each state
                struct Bits
                {
                    int32_t high, low;
                };
                const Bits bits = Field<Bits>(call.machine, *call.self, u"m_PawnState");
                const uint8_t state = call.Get<uint8_t>(0) & 127; // the processor's shift uses seven bits
                call.Return(state < 64 && (((uint64_t(uint32_t(bits.high)) << 32) | uint32_t(bits.low)) >> state & 1) != 0);
            });
            machine.Register(u"IpDrv.InternetLink.IpAddrToString", [](NativeCall& call) { // 8295A578, 829628C8
                struct Address
                {
                    int32_t address, port;
                };
                const Address a = call.Get<Address>(0);
                std::u16string text;
                for (int shift = 24; shift >= 0; shift -= 8)
                    for (const char c : std::to_string(uint32_t(a.address) >> shift & 0xFF) + (shift ? "." : ":"))
                        text += char16_t(c);
                for (const char c : std::to_string(a.port))
                    text += char16_t(c);
                call.Return(text);
            });
            machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.IsControllerConnected", [](NativeCall& call) { // 829DD8D0, 829E89C8
                const int32_t i = call.Get<int32_t>(0) & 63;
                call.Return(i < 32 && (uint32_t(Field<int32_t>(call.machine, *call.self, u"LastInputDeviceConnectedMask")) >> i & 1) != 0);
            });
            machine.Register(u"Engine.PrimitiveComponent.SetHidden", [&state](NativeCall& call) { SetPart<bool>(call, state, u"HiddenGame", Change::Everything); }); // 8244B8F0, 8244B990
            machine.Register(u"Engine.PrimitiveComponent.SetOwnerNoSee", [&state](NativeCall& call) { SetPart<bool>(call, state, u"bOwnerNoSee", Change::Everything); }); // 8244B5D8, 8244B678
            machine.Register(u"Engine.PrimitiveComponent.SetOnlyOwnerSee", [&state](NativeCall& call) { SetPart<bool>(call, state, u"bOnlyOwnerSee", Change::Everything); }); // 8244B698, 8244B7E8
            machine.Register(u"Engine.PrimitiveComponent.SetIgnoreOwnerHidden", [&state](NativeCall& call) { // 8244B748, 8244B738
                Field<bool>(call.machine, *call.self, u"bIgnoreOwnerHidden") = call.Get<bool>(0);
                MarkComponent(call.machine, state, *call.self, Change::Everything);
            });
            machine.Register(u"Engine.PrimitiveComponent.SetCullDistance", [&state](NativeCall& call) { SetPart<float>(call, state, u"CachedMaxDrawDistance", Change::Everything); }); // 8244BB30, 8244BBC8
            machine.Register(u"Engine.PrimitiveComponent.SetDepthPriorityGroup", [&state](NativeCall& call) { SetPart<uint8_t>(call, state, u"DepthPriorityGroup", Change::Everything); }); // 8244BC70, 8244BD00
        }

        void RegisterSingles(ScriptMachine& machine, EngineState& state)
        {
            for (const auto& [path, font] : { std::pair{ u"Engine.Engine.GetTinyFont", u"TinyFont" }, std::pair{ u"Engine.Engine.GetSmallFont", u"SmallFont" }, std::pair{ u"Engine.Engine.GetMediumFont", u"MediumFont" },
                     std::pair{ u"Engine.Engine.GetLargeFont", u"LargeFont" }, std::pair{ u"Engine.Engine.GetSubtitleFont", u"SubtitleFont" } }) // 825AFDF8 to 825AFE78
                machine.Register(path, [&state, font](NativeCall& call) { call.Return(Field<ScriptObject*>(call.machine, *state.engine, font)); });
            machine.Register(u"Engine.Engine.GetAdditionalFont", [&state](NativeCall& call) { // 825AFE98
                const ScriptArray& fonts = Field<ScriptArray>(call.machine, *state.engine, u"AdditionalFonts");
                const int32_t i = call.Get<int32_t>(0);
                if (i < 0 || i >= fonts.count)
                    throw ScriptError("a font that is not in the list");
                call.Return(reinterpret_cast<ScriptObject**>(fonts.data)[i]);
            });
            machine.Register(u"Engine.Engine.IsSplitScreen", [&state](NativeCall& call) { call.Return(Field<ScriptArray>(call.machine, *state.engine, u"GamePlayers").count > 1); }); // 825AFF30
            for (const char16_t* path : { u"Engine.Engine.GetCurrentWorldInfo", u"Engine.SequenceObject.GetWorldInfo" }) // 825AFD30, 8252DC28
                machine.Register(path, [&state](NativeCall& call) { call.Return(state.levels.empty() || state.levels[0].actors.empty() ? nullptr : state.levels[0].actors[0]); });
            machine.Register(u"SHGame.RichPresenceManager.GetPresenceID", [](NativeCall& call) { // 82B912C8: exploring is the second of what friends can be told, fighting the first
                const uint8_t what = call.Get<uint8_t>(0);
                call.Return(what == 0 ? 1 : what == 1 ? 0 : -1);
            });
            // 829DED30, 829ED848: hands the console what the player does (XUserSetContext), for friends to see.
            // VERIFIED_NOOP: nothing of the game's own changes there, it has no answer, and here nobody is signed in to be told about
            machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.SetOnlineStatus", [](NativeCall&) {});
            machine.Register(u"Engine.UIRoot.GetCurrentUIController", [&state](NativeCall& call) { // 827E6D30
                ScriptObject* view = state.engine ? Field<ScriptObject*>(call.machine, *state.engine, u"GameViewport") : nullptr;
                call.Return(view ? Field<ScriptObject*>(call.machine, *view, u"UIController") : nullptr);
            });
            for (const bool speaks : { true, false }) // functions 648 and 652, 829EFD48 and 829EFD70
                machine.Register(speaks ? u"OnlineSubsystemLive.OnlineSubsystemLive.StartNetworkedVoice" : u"OnlineSubsystemLive.OnlineSubsystemLive.StopNetworkedVoice", [speaks](NativeCall& call) {
                    const ObjectVariable& all = VariableOf(call.machine, *call.self->type, u"LocalTalkers");
                    if (const uint8_t player = call.Get<uint8_t>(0); player < 4)
                        Members(call.machine, *all.structure, call.self->data + all.offset + size_t(player) * all.element_size).Get<bool>(u"bHasNetworkedVoice") = speaks;
                });
            machine.Register(u"Engine.OnlineSubsystem.AreUniqueNetIdsEqual", [](NativeCall& call) { // 825A0430
                using Id = std::array<uint32_t, 2>;
                call.Return(call.Get<Id>(0) == call.Get<Id>(1));
            });
            machine.Register(u"Engine.SeqAct_Interp.SetPosition", [&state](NativeCall& call) { Steps::JumpInFilm(call.machine, state, *call.self, call.Get<float>(0, 0.0f), call.Get<bool>(1, false)); }); // 8252FE38
            machine.Register(u"Engine.SeqAct_Interp.AddPlayerToDirectorTracks", [&state](NativeCall& call) { // 8252FF20
                Steps::AddPlayerToFilm(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0)));
            });
            machine.Register(u"Engine.PlayerController.GetPlayerNetworkAddress", [](NativeCall& call) { call.Return(std::u16string()); }); // 82598B00: only one who plays over a network has one
            machine.Register(u"Engine.PlayerController.ConsoleCommand", [&state](NativeCall& call) { // 825AB268
                const std::u16string said = CommandForPlayer(call.machine, state, *call.self, call.Get<std::u16string>(0));
                call.Return(call.Get(1, true) ? std::u16string() : said); // otherwise it is only for the log
            });
            machine.Register(u"Engine.PlayerController.SetNetSpeed", [](NativeCall&) {}); // VERIFIED_NOOP: 82598A30 does nothing without a connection to others
            machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.GetLoginStatus", [&state](NativeCall& call) { // 829DC8F0, 829E7C48
                const uint8_t player = call.Get<uint8_t>(0);
                call.Return(uint8_t(player < state.signed_in.size() ? state.signed_in[player] : EngineState::SignedIn::Nobody));
            });
            machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.GetPlayerNickname", [&state](NativeCall& call) { // 829DCB60, 829E7E00
                const uint8_t player = call.Get<uint8_t>(0);
                const bool known = player < state.signed_in.size() && state.signed_in[player] != EngineState::SignedIn::Nobody;
                call.Return(known ? state.profiles[player].name : std::u16string());
            });
            machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.GetUniquePlayerId", [&state](NativeCall& call) { // 829DCA70, 829E7DA8, 829DAA40
                const uint8_t player = call.Get<uint8_t>(0);
                const bool known = player < state.signed_in.size() && state.signed_in[player] != EngineState::SignedIn::Nobody;
                if (known) // ld r11,80(r1) / std r11,0(r31): the upper half is the first of the two numbers
                    call.Get<std::array<uint32_t, 2>>(1) = { uint32_t(state.profiles[player].number >> 32), uint32_t(state.profiles[player].number) };
                call.Return(known);
            });
            for (const char16_t* path : { u"Engine.WorldInfo.IsDemoBuild", u"Engine.WorldInfo.IsPlayInEditor" }) // 825AFCF8, 825A8748: never in the finished game
                machine.Register(path, [](NativeCall& call) { call.Return(false); });
            machine.only_in_engine[u"xedrv.xnaforcefeedbackmanager"] = machine.Program().Find(u"Engine.ForceFeedbackManager"); // which shakes the controller
            machine.Register(u"Core.Object.ScriptTrace", [](NativeCall&) {}); // VERIFIED_NOOP: 82715140 only passes over its code
            machine.Register(u"Engine.Engine.GetEngine", [&state](NativeCall& call) { call.Return(state.engine); }); // 825B0598
            machine.Register(u"Engine.GameEngine.GetOnlineSubsystem", [&state](NativeCall& call) { // 825C75A0
                ScriptMachine& m = call.machine;
                ScriptObject* e = state.engine;
                call.Return(e && m.Program().IsA(e->type->id, m.Program().Find(u"Engine.GameEngine")) ? Field<ScriptObject*>(m, *e, u"OnlineSubsystem") : nullptr);
            });
            machine.Register(u"Engine.UIInteraction.GetDataStoreClient", [&state](NativeCall& call) { // 82536008, 827C7BD8
                ScriptMachine& m = call.machine;
                ScriptObject* view = state.engine ? Field<ScriptObject*>(m, *state.engine, u"GameViewport") : nullptr;
                ScriptObject* controller = view ? Field<ScriptObject*>(m, *view, u"UIController") : nullptr;
                if (!controller)
                    controller = m.World().Load(u"Engine.Default__UIInteraction");
                call.Return(controller ? Field<ScriptObject*>(m, *controller, u"DataStoreManager") : nullptr);
            });
            // 825A8688: the kinds 0 (any) and 1 (the console that the scripts were made for).
            machine.Register(u"Engine.WorldInfo.IsConsoleBuild", [](NativeCall& call) { call.Return(call.Get<uint8_t>(0) <= 1); });
        }
    }

    // 824A7F68
    void SetOwner(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* owner)
    {
        ScriptObject*& current = Field<ScriptObject*>(m, actor, u"Owner");
        ScriptObject* before = current;
        if (before == owner || Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill)
            return;
        for (ScriptObject* o = owner; o; o = Field<ScriptObject*>(m, *o, u"Owner"))
            if (o == &actor)
                return;
        if (before)
        {
            m.Event(*before, u"LostChild", &actor);
            if (current != before)
                return;
            ScriptArray& children = Field<ScriptArray>(m, *before, u"Children");
            for (int32_t i = children.count; i-- > 0;)
                if (reinterpret_cast<ScriptObject**>(children.data)[i] == &actor)
                    RemoveFromArray(ElementOf(m, *before, u"Children"), children, i, 1);
        }
        current = owner;
        if (owner)
        {
            ScriptArray& children = Field<ScriptArray>(m, *owner, u"Children");
            InsertInArray(ElementOf(m, *owner, u"Children"), children, children.count, 1);
            reinterpret_cast<ScriptObject**>(children.data)[children.count - 1] = &actor;
            m.Event(*owner, u"GainedChild", &actor);
            if (current != owner)
                return;
        }
        MarkOwned(m, state, actor);
        Field<bool>(m, actor, u"bNetDirty") = true;
    }

    void ClearTimer(ScriptMachine& m, ScriptObject& actor, ScriptName function, ScriptObject* object)
    {
        ForTimers(m, actor, function, object, false, [](const Members& t) { return t.Get<float>(u"Rate") = 0.0f, true; });
    }

    void SetTimer(ScriptMachine& m, ScriptObject& actor, float seconds, bool again, ScriptName function, ScriptObject* object)
    {
        if (Field<bool>(m, actor, u"bStatic"))
            return;
        const auto set = [&](const Members& t) {
            if (seconds == 0.0f)
                t.Get<float>(u"Rate") = 0.0f;
            else
            {
                t.Get<bool>(u"bLoop") = again;
                t.Get<float>(u"Rate") = seconds;
                t.Get<float>(u"Count") = 0.0f;
            }
            t.Get<bool>(u"bPaused") = false;
            return false;
        };
        if (ForTimers(m, actor, function, object, false, set))
            return;
        ScriptArray& timers = Field<ScriptArray>(m, actor, u"Timers");
        InsertInArray(ElementOf(m, actor, u"Timers"), timers, timers.count, 1);
        const Members t = InList(m, actor, u"Timers", timers, timers.count - 1);
        t.Get<ScriptObject*>(u"TimerObj") = object ? object : &actor;
        t.Get<ScriptName>(u"FuncName") = function;
        t.Get<bool>(u"bLoop") = again;
        t.Get<bool>(u"bPaused") = false;
        t.Get<float>(u"Rate") = seconds;
        t.Get<float>(u"Count") = 0.0f;
        t.Get<float>(u"TimerTimeDilation") = 1.0f;
    }

    void ClearUp(ScriptMachine& machine, EngineState& state, bool all)
    {
        if (!state.engine)
            throw ScriptError("clearing up without an engine");
        state.unclean = Field<float>(machine, *state.engine, u"TimeBetweenPurgingPendingKillObjects") + 1.0f; // so it is due in the next frame
        state.clear_up |= all;
    }

    void RegisterEngineFunctions(ScriptMachine& machine, EngineState& state)
    {
        RegisterLoops(machine, state);
        RegisterTimers(machine);
        RegisterActors(machine, state);
        RegisterComponents(machine, state);
        RegisterMore(machine, state);
        RegisterCollision(machine, state);
        RegisterAttaching(machine, state);
        RegisterWorldChecks(machine, state);
        RegisterVolumes(machine, state);
        RegisterPhysics(machine, state);
        RegisterWater(machine, state);
        RegisterMenuWater(machine);
        RegisterPoliceCars(machine, state);
        RegisterMoves(machine, state);
        RegisterWaiting(machine);
        RegisterSequences(machine, state);
        RegisterSingles(machine, state);
        RegisterAnimations(machine, state);
        RegisterTrees(machine, state);
        RegisterBoneMeshes(machine, state);
        RegisterFaces(machine, state);
        RegisterSolidBodies(machine, state);
        RegisterCloths(machine, state);
        RegisterRagdolls(machine, state);
        RegisterInputSets(machine, state);
        RegisterPlayerCommands(machine, state);
        RegisterSounds(machine, state);
        RegisterRadios(machine, state);
        RegisterSoundModes(machine, state);
        RegisterMaterials(machine);
        RegisterEntities(machine, state);
        RegisterPickups(machine, state);
        RegisterPickupPlaces(machine, state);
        RegisterActions(machine, state);
        RegisterUses(machine, state);
        RegisterSpeech(machine, state);
        RegisterSight(machine, state);
        RegisterFigures(machine, state);
        RegisterStatistics(machine);
        RegisterPlayerSettings(machine, state);
        RegisterPlayerTurns(machine, state);
        RegisterDoors(machine, state);
        RegisterMap(machine, state);
        RegisterNewcomers(machine, state);
        RegisterWalking(machine, state);
        RegisterMinds(machine, state);
        RegisterMindEnds(machine, state);
        RegisterScreenClouds(machine, state);
        RegisterDataStores(machine);
        RegisterWindow(machine, state), RegisterPlatform(machine), RegisterSurfaces(machine);
        RegisterWorldLoading(machine, state), RegisterGameBegins(machine, state), RegisterFragments(machine, state), RegisterForces(machine, state), RegisterMapChanges(machine, state), RegisterEngineTurn(machine, state), RegisterAchievements(machine, state);
        RegisterCrosshair(machine, state);
        RegisterInterfaceFilms(machine, state);
        RegisterInterfaceScreens(machine, state);
        RegisterScreenClients(machine, state);
        RegisterBooks(machine, state);
        RegisterDiary(machine, state);
        RegisterScenery(machine, state);
        RegisterSavedGames(machine, state);
        RegisterLoading(machine, state);
        RegisterWounds(machine, state);
        RegisterEffects(machine, state);
        RegisterLightning(machine, state);
        RegisterLethalLightning(machine, state);
        RegisterRain(machine, state);
        RegisterDynamicSounds(machine, state);
        RegisterPlayerCamera(machine, state);
        RegisterParticles(machine, state);
        RegisterMarks(machine, state);
    }

    static void TellDelegateWith(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, VariableType kind, const auto& what)
    {
        const ScriptDelegate wanted = Field<ScriptDelegate>(m, sender, variable);
        ScriptObject* const who = wanted.object ? m.Use(wanted.object) : &sender;
        if (wanted.function == ScriptName{} || who->pending_kill)
            return;
        const ScriptFunction* f = m.FindFunction(*who, wanted.function);
        if (!f)
            throw ScriptError("nobody hears what an object tells");
        const auto fill = [&](std::byte* values) {
            const VariableType first = f->parameters.empty() ? VariableType::Byte : f->parameters[0]->type;
            if (!f->parameters.empty() && (first == kind || (kind == VariableType::Object && first == VariableType::Component)))
                *reinterpret_cast<std::remove_cvref_t<decltype(what)>*>(values + f->parameters[0]->offset) = what;
        };
        if (!f->IsNative())
            return m.Event(*who, *f, fill);
        std::vector<std::byte> values(f->type->size);
        fill(values.data());
        m.Call(*who, *f, values.data(), nullptr);
    }
    void TellDelegate(ScriptMachine& m, ScriptObject& sender, const char16_t* variable) { TellDelegateWith(m, sender, variable, VariableType::Object, &sender); }
    void TellDelegate(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, ScriptObject* what) { TellDelegateWith(m, sender, variable, VariableType::Object, what); }
    void TellDelegate(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, int32_t number) { TellDelegateWith(m, sender, variable, VariableType::Int, number); }
}
