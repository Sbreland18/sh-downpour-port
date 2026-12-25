#include "engine.h"
#include "vector_math.h"

#include <cmath>

namespace Native
{
    namespace
    {
        // An object's variable by name.
        template <typename T> T& Field(ScriptMachine& m, ScriptObject& object, const char16_t* name)
        {
            if (m.Use(&object)->type)
                if (const auto it = object.type->by_name.find({ m.World().Names().Index(name), 0 }); it != object.type->by_name.end() && it->second->element_size == sizeof(T))
                    return *reinterpret_cast<T*>(object.data + it->second->offset);
            throw NotWritten("an engine function on an object without its variable");
        }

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

        // One entry of an actor's list Timers.
        class Timer
        {
        public:
            Timer(ScriptMachine& m, const ObjectType& type, std::byte* data) : m_machine(m), m_type(type), m_data(data) {}
            template <typename T> T& Get(const char16_t* name) const
            {
                const auto it = m_type.by_name.find({ m_machine.World().Names().Index(name), 0 });
                if (it == m_type.by_name.end() || it->second->element_size != sizeof(T))
                    throw ScriptError("a timer without its variable");
                return *reinterpret_cast<T*>(m_data + it->second->offset);
            }

        private:
            ScriptMachine& m_machine;
            const ObjectType& m_type;
            std::byte* m_data;
        };

        // An actor's timers of a function and an object; the object is the actor itself if none is given.
        template <typename Use> bool ForTimers(NativeCall& call, ScriptName function, ScriptObject* object, bool any_function, Use use)
        {
            ScriptArray& timers = Field<ScriptArray>(call.machine, *call.self, u"Timers");
            const ObjectVariable& element = *call.self->type->by_name.at({ call.machine.World().Names().Index(u"Timers"), 0 })->element;
            for (int32_t i = 0; i < timers.count; i++)
            {
                const Timer timer(call.machine, *element.structure, timers.data + size_t(i) * element.element_size);
                if ((any_function || timer.Get<ScriptName>(u"FuncName") == function) && timer.Get<ScriptObject*>(u"TimerObj") == (object ? object : call.self))
                    if (!use(timer))
                        return true;
            }
            return false;
        }

        void RegisterTimers(ScriptMachine& machine)
        {
            const auto function = [](NativeCall& call, size_t i) { return call.Get(i, ScriptName{ call.machine.World().Names().Index(u"Timer"), 0 }); };
            machine.Register(u"Engine.Actor.SetTimer", [function](NativeCall& call) { // 825ADD08, 826C0B90
                ScriptMachine& m = call.machine;
                const float rate = call.Get<float>(0);
                const bool loop = call.Get<bool>(1);
                const ScriptName name = function(call, 2);
                ScriptObject* object = call.Get<ScriptObject*>(3);
                if (Field<bool>(m, *call.self, u"bStatic"))
                    return;
                const auto set = [&](const Timer& t) {
                    if (rate == 0.0f)
                        t.Get<float>(u"Rate") = 0.0f;
                    else
                    {
                        t.Get<bool>(u"bLoop") = loop;
                        t.Get<float>(u"Rate") = rate;
                        t.Get<float>(u"Count") = 0.0f;
                    }
                    t.Get<bool>(u"bPaused") = false;
                    return false;
                };
                if (ForTimers(call, name, object, false, set))
                    return;
                ScriptArray& timers = Field<ScriptArray>(m, *call.self, u"Timers");
                const ObjectVariable& element = *call.self->type->by_name.at({ m.World().Names().Index(u"Timers"), 0 })->element;
                InsertInArray(element, timers, timers.count, 1);
                const Timer t(m, *element.structure, timers.data + size_t(timers.count - 1) * element.element_size);
                t.Get<ScriptObject*>(u"TimerObj") = object ? object : call.self;
                t.Get<ScriptName>(u"FuncName") = name;
                t.Get<bool>(u"bLoop") = loop;
                t.Get<bool>(u"bPaused") = false;
                t.Get<float>(u"Rate") = rate;
                t.Get<float>(u"Count") = 0.0f;
                t.Get<float>(u"TimerTimeDilation") = 1.0f;
            });
            machine.Register(u"Engine.Actor.ClearTimer", [function](NativeCall& call) { // 825ADE70, 826C0D60
                ForTimers(call, function(call, 0), call.Get<ScriptObject*>(1), false, [](const Timer& t) { return t.Get<float>(u"Rate") = 0.0f, true; });
            });
            machine.Register(u"Engine.Actor.ClearAllTimers", [](NativeCall& call) { // 825ADF48
                ForTimers(call, {}, call.Get<ScriptObject*>(0), true, [](const Timer& t) { return t.Get<float>(u"Rate") = 0.0f, true; });
            });
            machine.Register(u"Engine.Actor.PauseTimer", [function](NativeCall& call) { // 825AE030, 826C0DE0
                ForTimers(call, function(call, 1), call.Get<ScriptObject*>(2), false, [&](const Timer& t) { return t.Get<bool>(u"bPaused") = call.Get<bool>(0), true; });
            });
            machine.Register(u"Engine.Actor.IsTimerActive", [function](NativeCall& call) { // 825AE148
                bool active = false;
                ForTimers(call, function(call, 0), call.Get<ScriptObject*>(1), false, [&](const Timer& t) { return active = t.Get<float>(u"Rate") > 0.0f, false; });
                call.Return(active);
            });
            for (const auto& [path, value] : { std::pair{ u"Engine.Actor.GetTimerCount", u"Count" }, std::pair{ u"Engine.Actor.GetTimerRate", u"Rate" } }) // 825AE2C8, 825AE428
                machine.Register(path, [function, value](NativeCall& call) {
                    float result = -1.0f;
                    ForTimers(call, function(call, 0), call.Get<ScriptObject*>(1), false, [&](const Timer& t) { return result = t.Get<float>(value), false; });
                    call.Return(result);
                });
        }

        // 824AC150, 824AC210: the renderer's copy of a component is out of date; it is renewed with the actor's next tick.
        void MarkComponent(ScriptMachine& m, ScriptObject& component, const char16_t* mark)
        {
            Field<bool>(m, component, mark) = true;
            ScriptObject* owner = Field<ScriptObject*>(m, component, u"Owner");
            if (!owner)
                throw NotWritten("renewing a component without an actor");
            if ((Field<bool>(m, *owner, u"bStatic") || Field<bool>(m, *owner, u"bTickIsDisabled")) && !Field<bool>(m, *owner, u"bDeleteMe") && !owner->pending_kill)
                throw NotWritten("renewing the components of an actor without ticks");
        }

        // 824AB1B0
        void MarkActor(ScriptMachine& m, ScriptObject& actor, bool only_place)
        {
            if (Field<bool>(m, actor, u"bStatic"))
                throw NotWritten("renewing the components of an actor without ticks");
            const ScriptArray list = Field<ScriptArray>(m, actor, u"AllComponents");
            for (int32_t i = 0; i < list.count; i++)
                if (ScriptObject* c = reinterpret_cast<ScriptObject**>(list.data)[i])
                    MarkComponent(m, *c, only_place ? u"bNeedsUpdateTransform" : u"bNeedsReattach");
        }

        // 824A7E80: what is seen by, or hidden from, the owner; also for the actors that this one owns.
        void MarkOwned(ScriptMachine& m, ScriptObject& actor)
        {
            const DefinitionId primitive = m.Program().Find(u"Engine.PrimitiveComponent");
            const ScriptArray& components = Field<ScriptArray>(m, actor, u"AllComponents");
            for (int32_t i = 0; i < components.count; i++)
            {
                ScriptObject* c = reinterpret_cast<ScriptObject**>(components.data)[i];
                if (!c)
                    continue;
                if (m.Program().IsA(m.Use(c)->type->id, primitive) && (Field<bool>(m, actor, u"bOnlyOwnerSee") || Field<bool>(m, *c, u"bOnlyOwnerSee") || Field<bool>(m, *c, u"bOwnerNoSee")))
                    MarkComponent(m, *c, u"bNeedsReattach");
            }
            const ScriptArray& children = Field<ScriptArray>(m, actor, u"Children");
            for (int32_t i = 0; i < children.count; i++)
                if (ScriptObject* child = reinterpret_cast<ScriptObject**>(children.data)[i]; child && !Field<bool>(m, *child, u"bDeleteMe") && !child->pending_kill)
                    MarkOwned(m, *child);
        }

        const ObjectVariable& ElementOf(ScriptMachine& m, const ScriptObject& object, const char16_t* list)
        {
            return *object.type->by_name.at({ m.World().Names().Index(list), 0 })->element;
        }

        // 824A7F68
        void SetOwner(ScriptMachine& m, ScriptObject& actor, ScriptObject* owner)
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
            MarkOwned(m, actor);
            Field<bool>(m, actor, u"bNetDirty") = true;
        }

        void RegisterActors(ScriptMachine& machine)
        {
            machine.Register(u"Engine.Actor.SetOwner", [](NativeCall& call) { SetOwner(call.machine, *call.self, call.Get<ScriptObject*>(0)); }); // 825ABBE8
            machine.Register(u"Engine.Actor.IsOwnedBy", [](NativeCall& call) { // 826C8E78
                const ScriptObject* wanted = call.Get<ScriptObject*>(0);
                const ScriptObject* o = call.self;
                while (o && o != wanted)
                    o = Field<ScriptObject*>(call.machine, const_cast<ScriptObject&>(*o), u"Owner");
                call.Return(o != nullptr);
            });
            machine.Register(u"Engine.Actor.SetHidden", [](NativeCall& call) { // 825AD298
                bool& hidden = Field<bool>(call.machine, *call.self, u"bHidden");
                if (hidden == call.Get<bool>(0))
                    return;
                hidden = call.Get<bool>(0);
                Field<bool>(call.machine, *call.self, u"bNetDirty") = true;
                MarkActor(call.machine, *call.self, false);
            });
            machine.Register(u"Engine.Actor.SetOnlyOwnerSee", [](NativeCall& call) { // 825AD348
                Field<bool>(call.machine, *call.self, u"bOnlyOwnerSee") = call.Get<bool>(0);
                MarkActor(call.machine, *call.self, false);
            });
            machine.Register(u"Engine.Actor.SetDrawScale", [](NativeCall& call) { // 825AB5E8
                float& scale = Field<float>(call.machine, *call.self, u"DrawScale");
                if (scale == call.Get<float>(0))
                    return;
                scale = call.Get<float>(0);
                MarkActor(call.machine, *call.self, true);
                Field<bool>(call.machine, *call.self, u"bNetDirty") = true;
            });
            machine.Register(u"Engine.Actor.SetDrawScale3D", [](NativeCall& call) { // 825AB698, 824A6868
                Vector& scale = Field<Vector>(call.machine, *call.self, u"DrawScale3D");
                const Vector to = call.Get<Vector>(0);
                if (scale == to)
                    return;
                scale = to;
                MarkActor(call.machine, *call.self, true);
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
            machine.Register(u"Engine.PlayerController.IsLocalPlayerController", [](NativeCall& call) { // 8295A178, 82541408
                ScriptObject* player = Field<ScriptObject*>(call.machine, *call.self, u"Player");
                call.Return(player && call.machine.Program().IsA(call.machine.Use(player)->type->id, call.machine.Program().Find(u"Engine.LocalPlayer")));
            });
            machine.Register(u"Engine.Pawn.SetRemoteViewPitch", [](NativeCall& call) { // 82597A40
                Field<uint8_t>(call.machine, *call.self, u"RemoteViewPitch") = uint8_t(call.Get<int32_t>(0) >> 8);
            });
        }

        // A component's place next to its actor, or another value that the renderer has a copy of.
        template <typename T> void SetPart(NativeCall& call, const char16_t* name, const char16_t* mark)
        {
            T& value = Field<T>(call.machine, *call.self, name);
            const T to = call.Get<T>(0);
            if (value == to)
                return;
            value = to;
            MarkComponent(call.machine, *call.self, mark);
        }

        void RegisterComponents(ScriptMachine& machine)
        {
            machine.Register(u"Engine.PrimitiveComponent.SetTranslation", [](NativeCall& call) { SetPart<Vector>(call, u"Translation", u"bNeedsUpdateTransform"); }); // 8244C2A8
            machine.Register(u"Engine.PrimitiveComponent.SetRotation", [](NativeCall& call) { SetPart<Rotator>(call, u"Rotation", u"bNeedsUpdateTransform"); }); // 8244C368
            machine.Register(u"Engine.PrimitiveComponent.SetScale", [](NativeCall& call) { SetPart<float>(call, u"Scale", u"bNeedsUpdateTransform"); }); // 8244C420
            machine.Register(u"Engine.LightComponent.SetEnabled", [](NativeCall& call) { SetPart<bool>(call, u"bEnabled", u"bNeedsReattach"); }); // 823FB648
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
            machine.Register(u"Engine.UIRoot.GetCurrentUIController", [&state](NativeCall& call) { // 827E6D30
                ScriptObject* view = state.engine ? Field<ScriptObject*>(call.machine, *state.engine, u"GameViewport") : nullptr;
                call.Return(view ? Field<ScriptObject*>(call.machine, *view, u"UIController") : nullptr);
            });
            for (const char16_t* path : { u"Engine.WorldInfo.IsDemoBuild", u"Engine.WorldInfo.IsPlayInEditor" }) // 825AFCF8, 825A8748: never in the finished game
                machine.Register(path, [](NativeCall& call) { call.Return(false); });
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

    void RegisterEngineFunctions(ScriptMachine& machine, EngineState& state)
    {
        RegisterLoops(machine, state);
        RegisterTimers(machine);
        RegisterActors(machine);
        RegisterComponents(machine);
        RegisterSingles(machine, state);
    }
}
