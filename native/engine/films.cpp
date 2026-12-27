// Films. One has groups of tracks; when it starts, each group gets an instance for each actor that it is about, with an
// instance of each track. Every tick the film's position moves on, and each track brings its actor to where it is then.

#include "films.h"
#include "components.h"
#include "animation_keys.h"
#include "animations.h"
#include "poses.h"
#include "scalar_math.h"
#include "sounds.h"
#include "text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>

namespace Native::Steps
{
    namespace
    {
        constexpr float kNearlyNothing = 0x1.a36e2ep-14f; // 0.0001

        ScriptObject* OuterOf(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Outer"); }
        bool Flag(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<bool>(m, o, name); }
        std::vector<ScriptObject*> All(ScriptMachine& m, ScriptObject& o, const char16_t* list)
        {
            const ScriptArray& all = Field<ScriptArray>(m, o, list);
            const auto first = reinterpret_cast<ScriptObject**>(all.data);
            return { first, first + all.count };
        }
        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

        // The entries of a list of plain structures, as the structure here that has the same members.
        template <typename T> struct Entries
        {
            const T* data = nullptr;
            int32_t count = 0;
            const T& operator[](int32_t i) const { return data[i]; }
            const T& Last() const { return data[count - 1]; }
        };
        template <typename T> Entries<T> EntriesOf(const ObjectVariable& list, const std::byte* at)
        {
            if (list.type != VariableType::Array || list.element->element_size != sizeof(T))
                throw NotWritten("a track with other keys");
            const auto& a = *reinterpret_cast<const ScriptArray*>(at);
            return { reinterpret_cast<const T*>(a.data), a.count };
        }
        template <typename T> Entries<T> Keys(ScriptMachine& m, ScriptObject& track, const char16_t* list)
        {
            const ScriptArray& a = Field<ScriptArray>(m, track, list);
            if (ElementOf(m, track, list).element_size != sizeof(T))
                throw NotWritten("a track with other keys");
            return { reinterpret_cast<const T*>(a.data), a.count };
        }

        // Curves: values at times, and how to come from one to the next.
        template <typename T> struct CurvePoint
        {
            float time;
            T value, arrive, leave;
            uint8_t mode;
        };
        constexpr uint8_t kLinear = 0, kConstant = 2; // of EInterpCurveMode; the others are curves
        constexpr uint8_t kTangentsAreWhole = 2;      // of EInterpMethodType: they do not depend on the time between two points

        template <typename T> struct Curve
        {
            Entries<CurvePoint<T>> points;
            bool whole = false;
        };
        template <typename T> Curve<T> CurveOf(ScriptMachine& m, ScriptObject& track, const char16_t* name)
        {
            const Members c = Inside(m, track, name);
            const ObjectVariable& points = *c.Type().by_name.at({ m.World().Names().Index(u"Points"), 0 });
            return { EntriesOf<CurvePoint<T>>(points, c.Data() + points.offset), c.Get<uint8_t>(u"InterpMethod") == kTangentsAreWhole };
        }

        float Between(const CurvePoint<float>& a, const CurvePoint<float>& b, float gap, bool whole, float t) // 82341140
        {
            if (a.mode == kLinear)
                return MulAdd(b.value - a.value, t, a.value);
            const float t2 = t * t, t3 = t2 * t, three = t2 * 3.0f;
            const float leave = MulAdd(t2, -2.0f, t3) + t, from = MulSub(t3, 2.0f, three) + 1.0f, arrive = t3 - t2, to = MulAdd(t3, -2.0f, three);
            if (whole)
                return MulAdd(arrive, b.arrive, MulAdd(to, b.value, MulAdd(leave, a.leave, from * a.value)));
            return MulAdd(to, b.value, MulAdd(from, a.value, MulAdd(leave, a.leave * gap, arrive * (b.arrive * gap))));
        }

        Vector Between(const CurvePoint<Vector>& a, const CurvePoint<Vector>& b, float gap, bool whole, float t) // 823412F8, 82342EE0
        {
            const auto each = [&](const auto& f) { return Vector{ f(&Vector::x), f(&Vector::y), f(&Vector::z) }; };
            if (a.mode == kLinear)
                return each([&](float Vector::* i) { return a.value.*i + (b.value.*i - a.value.*i) * t; });
            const float t2 = t * t, t3 = t2 * t, three = t2 * 3.0f;
            const float leave = MulAdd(t2, -2.0f, t3) + t, from = MulSub(t3, 2.0f, three) + 1.0f, arrive = t3 - t2, to = MulAdd(t3, -2.0f, three);
            return each([&](float Vector::* i) {
                const float out = whole ? a.leave.*i : a.leave.*i * gap, in = whole ? b.arrive.*i : b.arrive.*i * gap;
                return ((a.value.*i * from + out * leave) + in * arrive) + b.value.*i * to;
            });
        }

        template <typename T> T At(const Curve<T>& curve, float time, const T& otherwise)
        {
            const auto& p = curve.points;
            if (p.count == 0)
                return otherwise;
            if (p.count < 2 || time <= p[0].time)
                return p[0].value;
            if (!(time < p.Last().time))
                return p.Last().value;
            int32_t i = 1;
            while (!(time < p[i].time))
                i++;
            const float gap = p[i].time - p[i - 1].time;
            if (gap <= 0.0f || p[i - 1].mode == kConstant)
                return p[i - 1].value;
            return Between(p[i - 1], p[i], gap, curve.whole, (time - p[i - 1].time) / gap);
        }

        // What belongs to an instance of a track or group.
        ScriptObject* ActorOf(ScriptMachine& m, ScriptObject& group) // function 284: 825D7738
        {
            ScriptObject* actor = Field<ScriptObject*>(m, group, u"GroupActor");
            return actor && !Flag(m, *actor, u"bDeleteMe") ? actor : nullptr;
        }
        ScriptObject& GroupOf(ScriptMachine& m, ScriptObject& track_instance)
        {
            ScriptObject* group = OuterOf(m, track_instance);
            if (!group)
                throw ScriptError("a track without a group");
            return *group;
        }
        // The film of a group's instance; null if it is something else, which plays only a group
        ScriptObject* FilmOf(ScriptMachine& m, ScriptObject& group) { return As(m, OuterOf(m, group), u"Engine.SeqAct_Interp"); }

        // Some tracks are only for players who want to see blood, or only for the others.
        bool Applies(ScriptMachine& m, ScriptObject& track, ScriptObject* film)
        {
            const uint8_t condition = Field<uint8_t>(m, track, u"ActiveCondition");
            return !film || !((condition == 1 && !Flag(m, *film, u"bShouldShowGore")) || (condition == 2 && Flag(m, *film, u"bShouldShowGore")));
        }

        // 825D8660: what an actor's place is relative to
        Matrix BaseMatrix(ScriptMachine& m, ScriptObject* actor)
        {
            Matrix r;
            for (size_t i = 0; i < 4; i++)
                r.m[i][i] = 1.0f;
            if (ScriptObject* base = actor ? Field<ScriptObject*>(m, *actor, u"Base") : nullptr)
            {
                if (Field<ScriptObject*>(m, *actor, u"BaseSkelComponent"))
                    throw NotWritten("a film with an actor on a bone");
                r = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *base, u"Rotation"), Field<Vector>(m, *base, u"Location"));
            }
            r.NormalizeAxes();
            return r;
        }

        struct Place
        {
            Vector at;
            Rotator turned;
        };

        // 825DA060 and 825DA390: along one of a movement's two curves
        Vector AlongMove(ScriptMachine& m, ScriptObject& track, const char16_t* curve, float time)
        {
            const Members lookup = Inside(m, track, u"LookupTrack");
            const ObjectVariable& points = *lookup.Type().by_name.at({ m.World().Names().Index(u"Points"), 0 });
            struct Point
            {
                ScriptName group;
                float time;
            };
            const auto groups = EntriesOf<Point>(points, lookup.Data() + points.offset);
            for (int32_t i = 0; i < groups.count; i++)
                if (groups[i].group != ScriptName{})
                    throw NotWritten("a film that moves something to where another actor is");
            return At(CurveOf<Vector>(m, track, curve), time, Vector{});
        }

        // Function 384: 825DA6C0
        Place KeyPlace(ScriptMachine& m, ScriptObject& track, float time)
        {
            if (Flag(m, track, u"bUseQuatInterpolation"))
                throw NotWritten("a film that turns something the shortest way");
            constexpr float kUnits = 0x1.6c16c2p+7f; // 65,536 / 360
            const Vector angles = AlongMove(m, track, u"EulerTrack", time);
            return { AlongMove(m, track, u"PosTrack", time), { WholeNumber(angles.y * kUnits), WholeNumber(angles.z * kUnits), WholeNumber(angles.x * kUnits) } };
        }

        constexpr uint8_t kInWorld = 0, kFromStart = 1; // of EInterpTrackMoveFrame

        // Functions 392 and 825DA998: from the track's space to the world's
        Place InWorld(ScriptMachine& m, ScriptObject& track, ScriptObject& instance, const Place& place)
        {
            Matrix frame = BaseMatrix(m, ActorOf(m, GroupOf(m, instance)));
            const uint8_t kind = Field<uint8_t>(m, track, u"MoveFrame");
            if (kind == kFromStart)
            {
                frame = Field<Matrix>(m, instance, u"InitialTM") * frame;
                frame.NormalizeAxes();
            }
            else if (kind != kInWorld)
                throw NotWritten("a film with a movement of another kind");

            // Whole turns are taken apart, as a matrix cannot hold them.
            const auto turns = [](int32_t a) { return int32_t(uint32_t(a) - uint32_t(int32_t(int16_t(uint16_t(uint32_t(a)))))); };
            const Rotator& r = place.turned;
            const Rotator whole{ turns(r.pitch), turns(r.yaw), turns(r.roll) };
            const Matrix there = Matrix::FromRotationAndOrigin({ r.pitch - whole.pitch, r.yaw - whole.yaw, r.roll - whole.roll }, place.at) * frame;
            const auto part = [](int32_t a) { return (float(a) * 0x1.68p-8f) * 0x1.6c16c2p-9f; };
            const float roll = part(whole.roll), pitch = part(whole.pitch), yaw = part(whole.yaw);
            const auto back = [&](size_t i) {
                const float turned = MulAdd(frame.m[3][i], 0.0f, MulAdd(frame.m[0][i], roll, MulAdd(frame.m[2][i], yaw, frame.m[1][i] * pitch)));
                return WholeNumber((float(WholeNumber(float(Floor(turned + 0.5f)))) * 360.0f) * 0x1.6c16c2p+7f); // 825D8578
            };
            const Rotator now = there.ToRotator(0x1.4f8b58p-17f);
            const auto add = [](int32_t a, int32_t b) { return int32_t(uint32_t(a) + uint32_t(b)); };
            return { { there.m[3][0], there.m[3][1], there.m[3][2] }, { add(now.pitch, back(1)), add(now.yaw, back(2)), add(now.roll, back(0)) } };
        }

        // 825DB0B0: remembers how the actor stands to the track's beginning
        void StartMove(ScriptMachine& m, ScriptObject& track, ScriptObject& instance, bool from_beginning)
        {
            ScriptObject& group = GroupOf(m, instance);
            ScriptObject* film = FilmOf(m, group);
            ScriptObject* actor = ActorOf(m, group);
            if (!actor)
                return;
            if (Is(m, group, u"Engine.InterpGroupInstDirector"))
                throw NotWritten("a film that moves the player's view");
            Matrix now = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *actor, u"Rotation"), Field<Vector>(m, *actor, u"Location"));
            if (Field<ScriptObject*>(m, *actor, u"Base"))
                now = now * BaseMatrix(m, actor).Inverse();
            const Place key = KeyPlace(m, track, from_beginning || !film ? 0.0f : Field<float>(m, *film, u"Position"));
            Matrix& start = Field<Matrix>(m, instance, u"InitialTM");
            start = Matrix::FromRotationAndOrigin(key.turned, key.at).Inverse() * now;
            start.NormalizeAxes();
            Field<Quaternion>(m, instance, u"InitialQuat") = ToQuaternion(start);
        }

        // Properties by name.
        struct Property
        {
            ScriptObject* owner = nullptr;
            const ObjectVariable* variable = nullptr;
            std::byte* place = nullptr;
        };

        const ObjectVariable* VariableOf(ScriptMachine& m, const ObjectType& type, const std::u16string& name)
        {
            const auto it = type.by_name.find(m.NameFrom(name));
            return it == type.by_name.end() ? nullptr : it->second;
        }

        // 82326B58: a component goes by the name that it has in its actor's class
        ScriptName ComponentName(ScriptMachine& m, ScriptObject& c)
        {
            const ScriptName in_class = Field<ScriptName>(m, c, u"TemplateName");
            ScriptObject* outer = OuterOf(m, c);
            return in_class != ScriptName{} && !(outer && m.World().IsClassDefault(*outer)) ? in_class : Field<ScriptName>(m, c, u"Name");
        }

        // 8236C358 and what 826D1A78 does with it
        ScriptObject* ComponentNamed(ScriptMachine& m, ScriptObject& actor, ScriptName name)
        {
            const std::function<ScriptObject*(const ObjectVariable&, std::byte*)> look = [&](const ObjectVariable& v, std::byte* at) -> ScriptObject* {
                if (v.type == VariableType::Component)
                {
                    ScriptObject* c = *reinterpret_cast<ScriptObject**>(at);
                    return c && m.Use(c)->type && ComponentName(m, *c) == name ? c : nullptr;
                }
                if (v.type == VariableType::Array && (v.element->type == VariableType::Component || v.element->type == VariableType::Structure))
                {
                    const auto& list = *reinterpret_cast<const ScriptArray*>(at);
                    for (int32_t i = 0; i < list.count; i++)
                        if (ScriptObject* c = look(*v.element, list.data + size_t(i) * v.element->element_size))
                            return c;
                }
                else if (v.type == VariableType::Structure)
                    for (const ObjectType* t = v.structure; t; t = t->parent)
                        for (const ObjectVariable& inner : t->variables)
                            for (uint32_t i = 0; i < inner.count; i++)
                                if (ScriptObject* c = look(inner, at + inner.offset + i * inner.element_size))
                                    return c;
                return nullptr;
            };
            for (const ObjectType* t = m.Use(&actor)->type; t; t = t->parent)
                for (const ObjectVariable& v : t->variables)
                    for (uint32_t i = 0; i < v.count; i++)
                        if (ScriptObject* c = look(v, actor.data + v.offset + i * v.element_size))
                            return c;
            return nullptr;
        }

        std::pair<std::u16string, std::u16string> Split(const std::u16string& name)
        {
            const size_t dot = name.find(u'.');
            return dot == name.npos ? std::pair{ std::u16string(), name } : std::pair{ name.substr(0, dot), name.substr(dot + 1) };
        }

        // 826D1A78: a number, colour or place of an actor or of one of its components
        Property PropertyOf(ScriptMachine& m, ScriptObject& actor, const std::u16string& name)
        {
            const auto fits = [&](const ObjectVariable* v) { // 826D1940
                if (!v || v->type != VariableType::Structure)
                    return v && (v->type == VariableType::Float || v->type == VariableType::Bool);
                const std::u16string kind = Folded(m.Program().Name(v->structure->id));
                return kind == u"vector" || kind == u"color" || kind == u"linearcolor";
            };
            const auto [first, rest] = Split(name);
            const ObjectType& type = *m.Use(&actor)->type;
            if (!first.empty())
            {
                if (const ObjectVariable* outer = VariableOf(m, type, first); outer && outer->type == VariableType::Structure)
                {
                    const ObjectVariable* v = VariableOf(m, *outer->structure, rest);
                    return fits(v) ? Property{ &actor, v, actor.data + outer->offset + v->offset } : Property{};
                }
                ScriptObject* c = ComponentNamed(m, actor, m.NameFrom(first));
                const ObjectVariable* v = c ? VariableOf(m, *c->type, rest) : nullptr;
                return fits(v) ? Property{ c, v, c->data + v->offset } : Property{};
            }
            if (const ObjectVariable* v = VariableOf(m, type, name); fits(v))
                return { &actor, v, actor.data + v->offset };
            for (ScriptObject* c : All(m, actor, u"Components"))
                if (c && m.Use(c)->type)
                    if (const ObjectVariable* v = VariableOf(m, *c->type, name); fits(v))
                        return { c, v, c->data + v->offset };
            return {};
        }
        std::u16string PropertyName(ScriptMachine& m, ScriptObject& track) { return m.World().Names().Text(Field<ScriptName>(m, track, u"PropertyName")); }

        // 825D8258: a function that the owner wants to be called after each change
        void FindListener(ScriptMachine& m, ScriptObject& actor, ScriptObject& instance, const std::u16string& name)
        {
            const auto [first, rest] = Split(name);
            ScriptObject* owner = &actor;
            if (!first.empty())
            {
                if (const ObjectVariable* outer = VariableOf(m, *actor.type, first); outer && outer->type == VariableType::Structure)
                    return;
                owner = ComponentNamed(m, actor, m.NameFrom(first));
            }
            if (!owner || !VariableOf(m, *m.Use(owner)->type, rest))
                return;
            const ScriptFunction* f = m.FindFunction(*owner, m.NameFrom(u"OnUpdateProperty" + rest));
            if (f)
                throw NotWritten("a film that tells an actor of a changed property");
            Field<ScriptObject*>(m, instance, u"PropertyUpdateCallback") = nullptr;
        }

        // 825D29B8: a camera takes over only those of the picture's settings that are marked
        void MarkPictureSetting(ScriptMachine& m, ScriptObject& actor, const std::u16string& name)
        {
            if (!Is(m, actor, u"Engine.CameraActor"))
                return;
            const std::u16string setting = Folded(Split(name).second);
            const Members settings = Inside(m, actor, u"CamOverridePostProcess");
            const auto mark = [&](const std::u16string& flag) {
                const auto it = settings.Type().by_name.find({ m.World().Names().Index(flag), 0 });
                if (it == settings.Type().by_name.end() || it->second->type != VariableType::Bool)
                    return false;
                *reinterpret_cast<bool*>(settings.Data() + it->second->offset) = true;
                return true;
            };
            constexpr struct
            {
                const char16_t *begins, *effect;
            } kEffects[] = { { u"bloom_", u"EnableBloom" }, { u"dof_", u"EnableDOF" }, { u"motionblur_", u"EnableMotionBlur" }, { u"scene_", u"EnableSceneEffect" } };
            for (const auto& [begins, effect] : kEffects)
            {
                const bool all = setting == Folded(u"b" + std::u16string(effect));
                if (all || (setting.starts_with(begins) && mark(u"bOverride_" + setting)))
                {
                    mark(u"bOverride_" + std::u16string(effect));
                    mark(u"b" + std::u16string(effect));
                    return;
                }
            }
            if (setting == u"ballowambientocclusion" || setting == u"boverriderimshadercolor")
                mark(u"bOverride_" + setting.substr(1));
            else if (setting.starts_with(u"rimshader_"))
                mark(u"bOverride_" + setting);
        }

        void StartProperty(ScriptMachine& m, ScriptObject& track, ScriptObject& instance, bool picture) // 825DCC08, 825DCEF8, 825DD478, 825DD980
        {
            ScriptObject* actor = ActorOf(m, GroupOf(m, instance));
            if (!actor)
                return;
            const std::u16string name = PropertyName(m, track);
            FindListener(m, *actor, instance, name);
            if (picture)
                MarkPictureSetting(m, *actor, name);
        }

        void Renew(ScriptMachine& m, EngineState& state, ScriptObject& actor) // function 284 of an actor
        {
            MarkActor(m, state, actor, Change::Everything);
            if (!Flag(m, actor, u"bDeleteMe") && !actor.pending_kill && !actor.is_template)
                UpdateActorComponents(m, state, actor);
        }

        // 825DCA70, 825DCD28, 825DD768, 825DD320. The original keeps the property's place in the track's instance.
        void ChangeProperty(ScriptMachine& m, EngineState& state, ScriptObject& track, ScriptObject& instance, float time)
        {
            ScriptObject* actor = ActorOf(m, GroupOf(m, instance));
            const Property p = actor ? PropertyOf(m, *actor, PropertyName(m, track)) : Property{};
            if (!p.place)
                return;
            const auto want = [&](size_t size) {
                if (p.variable->element_size != size)
                    throw NotWritten("a film that changes a property of another type");
            };
            if (Is(m, track, u"Engine.InterpTrackFloatProp"))
            {
                want(sizeof(float));
                float& value = *reinterpret_cast<float*>(p.place);
                value = At(CurveOf<float>(m, track, u"FloatTrack"), time, value);
            }
            else if (Is(m, track, u"Engine.InterpTrackVectorProp"))
            {
                want(sizeof(Vector));
                Vector& value = *reinterpret_cast<Vector*>(p.place);
                value = At(CurveOf<Vector>(m, track, u"VectorTrack"), time, value);
            }
            else if (Is(m, track, u"Engine.InterpTrackBoolProp"))
            {
                struct Key
                {
                    float time;
                    bool value;
                };
                if (p.variable->type != VariableType::Bool)
                    throw NotWritten("a film that changes a property of another type");
                const auto keys = Keys<Key>(m, track, u"BoolTrack");
                int32_t i = 0;
                while (i < keys.count && !(time < keys[i].time))
                    i++;
                if (keys.count > 0)
                    *reinterpret_cast<bool*>(p.place) = keys[std::max(i - 1, 0)].value;
            }
            else // InterpTrackColorProp
            {
                want(sizeof(uint32_t));
                const Members color(m, *p.variable->structure, p.place);
                const auto light = [&](const char16_t* part) { return float(std::pow(double(color.Get<uint8_t>(part)) / 255.0, 2.2)); }; // the table at 83736DD8
                const Vector now = At(CurveOf<Vector>(m, track, u"VectorTrack"), time, Vector{ light(u"R"), light(u"G"), light(u"B") });
                const auto byte = [](float x) { return uint8_t(std::clamp(WholeNumber(x * 255.0f), 0, 255)); }; // 8230EEA8
                const auto dark = [&](float x) { return byte(float(Exp(double(float(Log(x))) * double(0x1.d1745cp-2f)))); };
                color.Get<uint8_t>(u"R") = dark(now.x);
                color.Get<uint8_t>(u"G") = dark(now.y);
                color.Get<uint8_t>(u"B") = dark(now.z);
                color.Get<uint8_t>(u"A") = 255;
            }
            Renew(m, state, *actor);
        }

        // The part of a track that has gone by since the last time, for tracks where something happens at a moment.
        struct Passed
        {
            float from = 0, to = 0;
            bool back = false, counts = false;
            bool Has(float key) const { return back ? key > from && key <= to : key >= from && key < to; }
        };
        Passed PassedSince(ScriptMachine& m, ScriptObject& track, ScriptObject& film, float last, float now, bool jump)
        {
            const bool playing = Flag(m, film, u"bIsPlaying");
            Passed p;
            p.back = (playing && Flag(m, film, u"bReversePlayback")) || (jump && !playing && now < last);
            const bool allowed = !jump || (Flag(m, track, u"bFireEventsWhenJumpingForwards") && !p.back);
            if (p.back)
            {
                p.from = now == 0.0f ? now - kNearlyNothing : now;
                p.to = last;
            }
            else
            {
                ScriptObject* group = OuterOf(m, track);
                ScriptObject* data = group ? OuterOf(m, *group) : nullptr;
                if (!data)
                    throw ScriptError("a track without a film");
                p.from = last;
                p.to = now == Field<float>(m, *data, u"InterpLength") ? now + kNearlyNothing : now;
            }
            p.counts = allowed && Flag(m, track, p.back ? u"bFireEventsWhenBackwards" : u"bFireEventsWhenForwards");
            return p;
        }

        // 825DE288 and 825D6B88: sets off the film's output of the same name
        void SetOffEvents(ScriptMachine& m, ScriptObject& film, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            struct Key
            {
                float time;
                ScriptName event;
            };
            float& last = Field<float>(m, instance, u"LastUpdatePosition");
            const Passed passed = PassedSince(m, track, film, last, time, jump);
            const auto keys = Keys<Key>(m, track, u"EventTrack");
            for (int32_t i = 0; passed.counts && i < keys.count; i++)
                if (passed.Has(keys[i].time))
                    for (int32_t k = 0; k < Outputs(m, film); k++)
                        if (const Members output = Output(m, film, k); Folded(output.Get<std::u16string>(u"LinkDesc")) == Folded(m.World().Names().Text(keys[i].event)))
                        {
                            Fire(output);
                            break;
                        }
            last = time;
        }

        // 825E6148
        void ShowOrHide(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            struct Key
            {
                float time;
                uint8_t action, condition;
            };
            enum : uint8_t { kHide, kShow, kToggle }; // EVisibilityTrackAction
            ScriptObject* actor = ActorOf(m, GroupOf(m, instance));
            if (!actor)
                return;
            float& last = Field<float>(m, instance, u"LastUpdatePosition");
            const Passed passed = PassedSince(m, track, film, last, time, jump);
            const auto keys = Keys<Key>(m, track, u"VisibilityTrack");
            for (int32_t i = 0; passed.counts && i < keys.count; i++)
            {
                const Key& key = keys[passed.back ? keys.count - 1 - i : i];
                const bool gore = Flag(m, film, u"bShouldShowGore");
                if (!passed.Has(key.time) || (key.condition == 1 && !gore) || (key.condition == 2 && gore))
                    continue;
                bool& hidden = Field<bool>(m, *actor, u"bHidden");
                const bool to = key.action == kShow ? passed.back : key.action == kHide ? !passed.back : key.action == kToggle ? !hidden : hidden;
                if (hidden != to)
                {
                    hidden = to;
                    Field<bool>(m, *actor, u"bNetDirty") = true;
                    MarkActor(m, state, *actor, Change::Everything);
                }
                if (!Flag(m, film, u"bClientSideOnly") && key.condition == 0)
                {
                    Field<bool>(m, *actor, u"bNetDirty") = true;
                    m.Event(*actor, u"ForceNetRelevant");
                }
            }
            last = time;
        }

        // Tracks that change what a player sees. Their group's actor is the player's controller.
        ScriptObject* PlayerOf(ScriptMachine& m, ScriptObject* actor) { return As(m, actor, u"Engine.PlayerController"); }
        ScriptObject* CameraOf(ScriptMachine& m, ScriptObject* player)
        {
            ScriptObject* camera = player ? Field<ScriptObject*>(m, *player, u"PlayerCamera") : nullptr;
            return camera && !Flag(m, *camera, u"bDeleteMe") ? camera : nullptr;
        }

        constexpr uint8_t kNoBlendType = 7;
        struct Transition
        {
            float time = 0;
            uint8_t curve = 1;
            float exponent = 2.0f;
        };

        // Where an actor looks from its eyes: 82B922A8
        void EyesOf(ScriptMachine& m, ScriptObject& actor, Rotator& turned)
        {
            const ScriptFunction* f = m.FindFunction(actor, m.NameFrom(u"GetActorEyesViewPoint"));
            if (!f || f->parameters.size() != 2 || f->parameters[1]->element_size != sizeof(Rotator))
                throw ScriptError("an actor without eyes");
            const auto at = [&](auto* block) { return block + f->parameters[1]->offset; };
            m.Event(actor, *f, [&](std::byte* block) { std::memcpy(at(block), &turned, sizeof(turned)); }, [&](const std::byte* block) { std::memcpy(&turned, at(block), sizeof(turned)); });
        }

        // Function 992 of a player: whom the camera shows. 82BF8C08
        ScriptObject* SeenBy(ScriptMachine& m, ScriptObject& player)
        {
            if (!Is(m, player, u"SHGame.SHPlayerController"))
                throw NotWritten("whom a player without the game's camera sees");
            ScriptObject* camera = Field<ScriptObject*>(m, player, u"PlayerCamera");
            return camera ? Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target") : nullptr;
        }

        // Function 1152 of a player: the camera goes over to an actor. 82BF8B68, 82B48FA8
        void Show(ScriptMachine& m, ScriptObject& player, ScriptObject& actor, const Transition& how)
        {
            ScriptObject* camera = As(m, Field<ScriptObject*>(m, player, u"PlayerCamera"), u"SHGame.SHPlayerCamera");
            if (!camera || !Is(m, player, u"SHGame.SHPlayerController") || !Is(m, actor, u"Engine.CameraActor"))
                return;
            ScriptArray& all = Field<ScriptArray>(m, *camera, u"CameraActors");
            if (all.count > 0)
                if (const Members last = InList(m, *camera, u"CameraActors", all, all.count - 1); last.Get<ScriptObject*>(u"CameraActor") == &actor && last.Get<float>(u"TargetWeight") > 0.0f)
                    return;
            InsertInArray(ElementOf(m, *camera, u"CameraActors"), all, all.count, 1);
            const Members blend = InList(m, *camera, u"CameraActors", all, all.count - 1);
            blend.Get<float>(u"TargetWeight") = 1.0f;
            blend.Get<ScriptObject*>(u"CameraActor") = &actor;
            const bool own = Is(m, actor, u"SHGame.SHCameraActor"); // brings its own times
            blend.Get<float>(u"BlendTime2Go") = own ? Field<float>(m, actor, u"BlendOutTimeFromPlayerCamera") : how.time;
            blend.Get<float>(u"BlendExponent") = own ? Field<float>(m, actor, u"BlendOutExponent") : how.exponent;
            blend.Get<uint8_t>(u"BlendType") = !own ? how.curve : Flag(m, actor, u"bUseBlendOutType") ? Field<uint8_t>(m, actor, u"BlendOutType") : kNoBlendType;
            if (own)
                blend.Get<float>(u"HoldTime") = Field<float>(m, actor, u"HoldTime");
            ScriptObject* owner = Field<ScriptObject*>(m, *camera, u"PCOwner");
            blend.Get<bool>(u"bCinematicMode") = owner && Flag(m, *owner, u"bCinematicMode");
            Field<bool>(m, *camera, u"bViewRotationCut") = true;
            EyesOf(m, actor, Field<Rotator>(m, *camera, u"ViewRotationCut"));
            Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = &actor;
        }

        // Function 1156 of a player: the camera leaves an actor. 82BF8BB8, 82B490F8
        void Leave(ScriptMachine& m, ScriptObject& player, ScriptObject& actor, const Transition& how)
        {
            ScriptObject* camera = As(m, Field<ScriptObject*>(m, player, u"PlayerCamera"), u"SHGame.SHPlayerCamera");
            if (!camera || !Is(m, player, u"SHGame.SHPlayerController") || !Is(m, actor, u"Engine.CameraActor"))
                return;
            const ScriptArray& all = Field<ScriptArray>(m, *camera, u"CameraActors");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members blend = InList(m, *camera, u"CameraActors", all, i);
                if (blend.Get<ScriptObject*>(u"CameraActor") != &actor || !(blend.Get<float>(u"TargetWeight") > 0.0f))
                    continue;
                blend.Get<float>(u"TargetWeight") = 0.0f;
                const bool own = Is(m, actor, u"SHGame.SHCameraActor");
                blend.Get<float>(u"BlendTime2Go") = own ? Field<float>(m, actor, u"BlendInTimeToPlayerCamera") : how.time;
                blend.Get<float>(u"BlendExponent") = own ? Field<float>(m, actor, u"BlendInExponent") : how.exponent;
                blend.Get<uint8_t>(u"BlendType") = !own ? how.curve : Flag(m, actor, u"bUseBlendInType") ? Field<uint8_t>(m, actor, u"BlendInType") : kNoBlendType;
                if (!own)
                    continue;
                if (Flag(m, actor, u"bResetPlayerCamera") && Field<ScriptObject*>(m, *camera, u"ActiveCameraMode"))
                    throw NotWritten("turning the player's camera after a cut");
                // 82B45050: the sounds of a camera that turns
                for (const char16_t* part : { u"AudioComponent_TurnLeft", u"AudioComponent_TurnRight", u"AudioComponent_TurnUp", u"AudioComponent_TurnDown", u"AudioComponent_ZoomIn", u"AudioComponent_ZoomOut" })
                    if (ScriptObject* sound = Field<ScriptObject*>(m, actor, part); sound && Field<ScriptObject*>(m, *sound, u"SoundCue") && Flag(m, *sound, u"bWasPlaying") && !Flag(m, *sound, u"bFinished"))
                        throw NotWritten("halting a camera's sound");
            }
        }

        struct Cut
        {
            float time, transition;
            ScriptName group;
        };

        void GiveBack(ScriptMachine& m, ScriptObject& player, ScriptObject*& shown, float time)
        {
            if (shown)
                Leave(m, player, *shown, { time });
            shown = nullptr;
        }
        void NoLonger(ScriptMachine& m, ScriptObject& player)
        {
            m.Tell(player, u"NotifyDirectorControl", false);
            Field<bool>(m, player, u"bClientSimulatingViewTarget") = false;
            Field<ScriptObject*>(m, player, u"ControllingDirTrackInst") = nullptr;
        }

        // 825DEAB0, with 825DED68: the camera that is on now
        void Direct(ScriptMachine& m, ScriptObject& film, ScriptObject& track, ScriptObject& instance, float time)
        {
            ScriptObject& group = GroupOf(m, instance);
            ScriptObject* player = PlayerOf(m, ActorOf(m, group));
            constexpr uint8_t kAuthority = 3;
            if (!player || (Field<uint8_t>(m, *player, u"Role") != kAuthority && !Flag(m, film, u"bClientSideOnly") && !Flag(m, track, u"bSimulateCameraCutsOnClients")))
                return;
            const ScriptName own = Field<ScriptName>(m, *Field<ScriptObject*>(m, group, u"Group"), u"GroupName");
            const auto cuts = Keys<Cut>(m, track, u"CutTrack");
            int32_t next = 0;
            while (next < cuts.count && !(cuts[next].time > time))
                next++;
            const Cut now = next > 0 ? cuts[next - 1] : Cut{ 0, 0, own };
            ScriptObject* shown = &group;
            if (now.group != own) // 825D66E8
            {
                shown = nullptr;
                if (now.group != ScriptName{})
                    for (ScriptObject* g : All(m, film, u"GroupInst"))
                        if (!shown && Field<ScriptName>(m, *Field<ScriptObject*>(m, *g, u"Group"), u"GroupName") == now.group)
                            shown = g;
            }
            ScriptObject* before = SeenBy(m, *player);
            ScriptObject* camera = shown ? ActorOf(m, *shown) : nullptr;
            ScriptObject*& old = Field<ScriptObject*>(m, instance, u"OldViewTarget");
            if (camera && camera != player)
            {
                if (before == camera)
                    return;
                GiveBack(m, *player, old, now.transition);
                Show(m, *player, *camera, { now.transition });
                old = camera;
                Field<bool>(m, *player, u"bClientSimulatingViewTarget") = Flag(m, track, u"bSimulateCameraCutsOnClients");
                Field<ScriptObject*>(m, *player, u"ControllingDirTrackInst") = &instance;
                m.Tell(*player, u"NotifyDirectorControl", true);
            }
            else if (old)
            {
                GiveBack(m, *player, old, now.transition);
                NoLonger(m, *player);
            }
        }

        // 825DEEC8
        void EndDirect(ScriptMachine& m, ScriptObject& instance)
        {
            if (ScriptObject* player = PlayerOf(m, ActorOf(m, GroupOf(m, instance))))
            {
                GiveBack(m, *player, Field<ScriptObject*>(m, instance, u"OldViewTarget"), 0.0f);
                NoLonger(m, *player);
            }
        }

        // 825DEFA8
        void FadeTo(ScriptMachine& m, const EngineState& state, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            ScriptObject* camera = CameraOf(m, PlayerOf(m, ActorOf(m, GroupOf(m, instance))));
            if (!camera || (jump && !state.playing))
                return;
            Field<uint32_t>(m, *camera, u"FadeColor") = Field<uint32_t>(m, track, u"FadeColor");
            Field<bool>(m, *camera, u"bEnableFading") = true;
            Field<float>(m, *camera, u"FadeAmount") = std::clamp(At(CurveOf<float>(m, track, u"FloatTrack"), time, 0.0f), 0.0f, 1.0f);
            Field<float>(m, *camera, u"FadeTimeRemaining") = 0.0f;
        }

        // 825DF090
        void EndFade(ScriptMachine& m, ScriptObject& track, ScriptObject& instance)
        {
            ScriptObject* player = PlayerOf(m, Field<ScriptObject*>(m, GroupOf(m, instance), u"GroupActor"));
            ScriptObject* camera = CameraOf(m, player);
            if (!camera || Flag(m, track, u"bPersistFade"))
                return;
            Field<bool>(m, *camera, u"bEnableFading") = false;
            Field<float>(m, *camera, u"FadeAmount") = 0.0f;
            if (!As(m, Field<ScriptObject*>(m, *player, u"Player"), u"Engine.LocalPlayer")) // function 972: 82541408
                m.Tell(*player, u"ClientSetCameraFade", false, uint32_t(0), std::array<float, 2>{}, 0.0f);
        }

        // 825E3498, and 825E3580 at its end
        void ScaleColors(ScriptMachine& m, ScriptObject* actor, const Vector& scale, bool on)
        {
            if (ScriptObject* camera = CameraOf(m, PlayerOf(m, actor)))
            {
                Field<bool>(m, *camera, u"bEnableColorScaling") = on;
                Field<Vector>(m, *camera, u"ColorScale") = scale;
                if (on)
                    Field<bool>(m, *camera, u"bEnableColorScaleInterp") = false;
            }
        }

        // 825DF370: of several players only the first one's film slows down the world.
        ScriptObject* WorldToSlow(ScriptMachine& m, EngineState& state, ScriptObject& instance)
        {
            ScriptObject* world = Steps::WorldInfo(state);
            constexpr uint8_t kClient = 3;
            if (!world || Field<uint8_t>(m, *world, u"NetMode") == kClient)
                return nullptr;
            if (ScriptObject* actor = ActorOf(m, GroupOf(m, instance)))
            {
                const std::vector<ScriptObject*> players = state.engine ? All(m, *state.engine, u"GamePlayers") : std::vector<ScriptObject*>{};
                if (players.empty() || !players[0] || Field<ScriptObject*>(m, *players[0], u"Actor") != actor)
                    return nullptr;
            }
            return world;
        }
        void SlowDown(ScriptMachine& m, ScriptObject& world, float speed)
        {
            Field<float>(m, world, u"TimeDilation") = speed;
            Field<bool>(m, world, u"bNetDirty") = Field<bool>(m, world, u"bForceNetUpdate") = true;
        }

        struct Note
        {
            float time, volume, pitch;
            ScriptObject* sound;
        };

        // How many of a track's sounds have begun, and which one sounds; backwards, each begins at its time and lasts until the one before it
        int32_t Begun(const Entries<Note>& notes, float time, bool backwards)
        {
            int32_t i = backwards ? notes.count : -1;
            if (backwards)
                while (i > 0 && !(notes[i - 1].time <= time))
                    i--;
            else
                while (i < notes.count - 1 && !(notes[i + 1].time >= time))
                    i++;
            return i;
        }
        const Note& NoteAt(const Entries<Note>& notes, float time, bool backwards) // 825E11C0
        {
            const int32_t i = Begun(notes, time, backwards);
            return backwards && i == notes.count ? notes.Last() : notes[std::max(i, 0)];
        }

        // 825E1380
        void PlaySounds(ScriptMachine& m, EngineState& state, ScriptObject* film, ScriptObject& group, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            const auto notes = Keys<Note>(m, track, u"Sounds");
            if (notes.count <= 0)
                return;
            ScriptObject &definition = *Field<ScriptObject*>(m, group, u"Group"), *actor = ActorOf(m, group);
            const bool for_players = Is(m, definition, u"Engine.InterpGroupDirector"), backwards = Flag(m, track, u"bPlayOnReverse");
            ScriptObject* player = for_players && actor ? As(m, actor, u"Engine.PlayerController") : nullptr;
            const bool heard = !player || As(m, Field<ScriptObject*>(m, *player, u"Player"), u"Engine.LocalPlayer"); // function 888: 82541408
            float &before = Field<float>(m, instance, u"LastUpdatePosition"), volume = 1.0f, pitch = 1.0f;
            const auto sound = [&]() -> ScriptObject*& { return Field<ScriptObject*>(m, instance, u"PlayAudioComp"); };
            if ((backwards ? time < before : time > before) && !jump && heard)
            {
                const Note& note = NoteAt(notes, time, backwards);
                const Vector louder = At(CurveOf<Vector>(m, track, u"VectorTrack"), time, Vector{ 1.0f, 1.0f, 1.0f });
                volume = louder.x * note.volume, pitch = louder.y * note.pitch;
                if (Begun(notes, before, backwards) != Begun(notes, time, backwards))
                {
                    if (sound())
                    {
                        HaltSound(m, state, *sound()); // twice, as the original does (825E18D8, 825E18E4)
                        HaltSound(m, state, *sound());
                        Field<ScriptObject*>(m, *sound(), u"SoundCue") = note.sound;
                        Field<float>(m, *sound(), u"VolumeMultiplier") = volume;
                        Field<float>(m, *sound(), u"PitchMultiplier") = pitch;
                        StartSound(m, state, *sound());
                    }
                    else if ((sound() = MakeSound(m, state, note.sound, actor, false, false)))
                    {
                        if (!actor || for_players)
                            Field<bool>(m, *sound(), u"bAllowSpatialization") = false;
                        StartSound(m, state, *sound());
                    }
                }
            }
            else if (sound() && Flag(m, *sound(), u"bWasPlaying") && !Flag(m, *sound(), u"bFinished"))
                HaltSound(m, state, *sound());

            // The film's own volume: 825D36C8, 825D7CC8
            ScriptObject *data = film ? Field<ScriptObject*>(m, *film, u"InterpData") : nullptr, *director = nullptr;
            for (ScriptObject* one : data ? All(m, *data, u"InterpGroups") : std::vector<ScriptObject*>{})
                if (one && Is(m, *one, u"Engine.InterpGroupDirector"))
                    director = one;
            for (ScriptObject* one : director ? All(m, *director, u"InterpTracks") : std::vector<ScriptObject*>{})
                if (one && Is(m, *one, u"Engine.InterpTrackAudioMaster") && !Flag(m, *one, u"bDisableTrack"))
                {
                    const Vector all = At(CurveOf<Vector>(m, *one, u"VectorTrack"), time, Vector{ 1.0f, 1.0f, 0.0f });
                    volume *= all.x, pitch *= all.y;
                    break;
                }
            if (sound())
            {
                Field<float>(m, *sound(), u"VolumeMultiplier") = volume;
                Field<float>(m, *sound(), u"PitchMultiplier") = pitch;
                Field<float>(m, *sound(), u"SubtitlePriority") = Flag(m, track, u"bSuppressSubtitles") ? 0.0f : 10000.0f;
            }
            before = time;
        }

        // 825E1A78
        void EndSound(ScriptMachine& m, EngineState& state, ScriptObject& track, ScriptObject& instance)
        {
            ScriptObject*& sound = Field<ScriptObject*>(m, instance, u"PlayAudioComp");
            if (!sound)
                return;
            if (Flag(m, *sound, u"bWasPlaying") && !Flag(m, *sound, u"bFinished") && Flag(m, track, u"bContinueSoundOnMatineeEnd"))
                Field<bool>(m, *sound, u"bAutoDestroy") = true;
            else
            {
                HaltSound(m, state, *sound);
                DetachFromAny(m, state, *sound);
            }
            sound = nullptr;
        }

        // Animations: the sequence that plays from a time on, a part of it, how fast, and how.
        struct Clip
        {
            float time;
            ScriptName name;
            float start, end, rate; // what is left out at the sequence's beginning and at its end
            bool loops, backwards;
        };
        std::vector<Clip> ClipsOf(ScriptMachine& m, ScriptObject& track)
        {
            const ScriptArray& list = Field<ScriptArray>(m, track, u"AnimSeqs");
            std::vector<Clip> clips;
            for (int32_t i = 0; i < list.count; i++)
            {
                const Members k = InList(m, track, u"AnimSeqs", list, i);
                clips.push_back({ k.Get<float>(u"StartTime"), k.Get<ScriptName>(u"AnimSeqName"), k.Get<float>(u"AnimStartOffset"), k.Get<float>(u"AnimEndOffset"), k.Get<float>(u"AnimPlayRate"), k.Get<bool>(u"bLooping"), k.Get<bool>(u"bReverse") });
            }
            return clips;
        }
        int32_t ClipAt(const std::vector<Clip>& clips, float time)
        {
            int32_t i = -1;
            while (i + 1 < int32_t(clips.size()) && !(clips[size_t(i + 1)].time > time))
                i++;
            return i;
        }

        // A clip in a group's sets of animations
        struct Reel
        {
            const Clip& clip;
            ScriptObject* sequence;
            float length;
            float Turned(float at) const { return clip.backwards && sequence ? ((length - (clip.end + clip.start)) - (at - clip.start)) + clip.start : at; } // 825E0058
            float Loop() const { const float all = length - (clip.end + clip.start); return all - 0.01f >= 0.0f ? all : 0.01f; }
            float Within(float at) const
            {
                const float last = (length - clip.end) + 0x1.a36e2ep-14f;
                return !sequence || (at >= 0.0f && at < last) ? at : at >= 0.0f ? last : 0.0f;
            }
        };
        Reel ReelOf(ScriptMachine& m, ScriptObject& group, const Clip& clip) // 825DFD08
        {
            ScriptObject* sequence = SequenceNamed(m, Field<ScriptArray>(m, group, u"GroupAnimSets"), clip.name);
            return { clip, sequence, sequence ? Field<float>(m, *sequence, u"SequenceLength") : 0.0f };
        }

        // 825E01C8
        void Animate(ScriptMachine& m, ScriptObject& group, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            ScriptObject *actor = ActorOf(m, group), &definition = *Field<ScriptObject*>(m, group, u"Group");
            if (!actor)
                return;
            const ScriptName slot = Field<ScriptName>(m, track, u"SlotName");
            const bool moves_root = Flag(m, track, u"bEnableRootMotion");
            int32_t channel = 0; // 825E0860: the slot's tracks before this one
            for (ScriptObject* one : All(m, definition, u"InterpTracks"))
            {
                if (one == &track)
                    break;
                channel += one && Is(m, *one, u"Engine.InterpTrackAnimControl") && Field<ScriptName>(m, *one, u"SlotName") == slot;
            }
            const auto show = [&](const Clip& clip, float at, bool notifies, bool loops) {
                if (!(clip.name == ScriptName{}))
                    m.Tell(*actor, u"SetAnimPosition", slot, channel, clip.name, at, notifies, loops, moves_root);
            };
            const std::vector<Clip> clips = ClipsOf(m, track);
            float& before = Field<float>(m, instance, u"LastUpdatePosition");
            if (!clips.empty() && time > before && !jump)
            {
                // Everything since the last time, so that no notify is left out
                const int32_t first = ClipAt(clips, before), last = ClipAt(clips, time);
                for (int32_t i = first; i <= last; i++)
                {
                    if (i >= 0)
                    {
                        const Reel reel = ReelOf(m, definition, clips[size_t(i)]);
                        const Clip& clip = reel.clip;
                        const float from = i == first ? before : clip.time, to = i == last ? time : clips[size_t(i + 1)].time;
                        const float at = MulAdd(to - clip.time, clip.rate, clip.start);
                        if (clip.loops && reel.sequence)
                        {
                            const float loop = reel.Loop();
                            if (!clip.backwards)
                            {
                                const float often = 1.0f / loop;
                                const auto rounds = [&](float t) { return int32_t(float(Floor(MulAdd(t - clip.time, clip.rate, clip.start) * often))); };
                                const float end = float(double(reel.length - clip.end) + 0x1.a36e2eb1c432dp-14);
                                for (int32_t n = rounds(to) - rounds(from); n > 0; n--)
                                    show(clip, end, true, true), show(clip, clip.start, false, true);
                            }
                            show(clip, reel.Turned(float(std::fmod((to - clip.time) * clip.rate, loop)) + clip.start), true, true);
                        }
                        else
                            show(clip, clip.loops ? at : reel.Turned(reel.Within(at)), true, clip.loops);
                    }
                    if (i < last || i < 0)
                    {
                        const Reel next = ReelOf(m, definition, clips[size_t(i + 1)]);
                        show(next.clip, next.Turned(next.clip.start), false, next.clip.loops);
                    }
                }
            }
            else if (!clips.empty()) // 825DFD88
            {
                // Where a clip is not among the group's sets, or has not begun, the original leaves to chance whether it loops.
                const int32_t i = ClipAt(clips, time);
                const Reel reel = ReelOf(m, definition, clips[size_t(std::max(i, 0))]);
                const Clip& clip = reel.clip;
                const float gone = (time - clip.time) * clip.rate;
                if (i < 0)
                    show(clip, reel.Turned(clip.start), false, clip.backwards && clip.loops);
                else if (!reel.sequence)
                    show(clip, gone, false, false);
                else
                    show(clip, reel.Turned(clip.loops ? float(std::fmod(gone, reel.Loop())) + clip.start : reel.Within(clip.start + gone)), false, clip.loops);
            }
            before = time;
        }

        // 825E0930: the root bone moves the actor again as it did
        void EndAnimate(ScriptMachine& m, ScriptObject& track, ScriptObject* actor)
        {
            if (!actor || !Flag(m, track, u"bEnableRootMotion"))
                return;
            const bool pawn = Is(m, *actor, u"Engine.Pawn");
            if (!pawn && !Is(m, *actor, u"Engine.SkeletalMeshActor"))
                return;
            const char16_t* const name = pawn ? u"Mesh" : u"SkeletalMeshComponent";
            ScriptObject* mesh = Field<ScriptObject*>(m, *actor, name);
            if (!mesh)
                return;
            uint8_t mode = 2;
            if (pawn)
                mode = Field<uint8_t>(m, *Field<ScriptObject*>(m, *m.DefaultObject(Field<ScriptObject*>(m, *actor, u"Class")), name), u"RootMotionMode");
            Field<uint8_t>(m, *mesh, u"RootMotionMode") = mode;
        }

        // 825D71F0
        void MixAnimations(ScriptMachine& m, ScriptObject& group, float time)
        {
            ScriptObject* actor = Field<ScriptObject*>(m, group, u"GroupActor");
            SlotWeights weights;
            for (ScriptObject* track : All(m, *Field<ScriptObject*>(m, group, u"Group"), u"InterpTracks"))
                if (track && Is(m, *track, u"Engine.InterpTrackAnimControl") && !Flag(m, *track, u"bDisableTrack"))
                {
                    const ScriptName slot = Field<ScriptName>(m, *track, u"SlotName");
                    auto it = std::find_if(weights.begin(), weights.end(), [&](const auto& w) { return w.first == slot; });
                    if (it == weights.end())
                        it = weights.insert(it, { slot, {} });
                    it->second.push_back(At(CurveOf<float>(m, *track, u"FloatTrack"), time, 0.0f));
                }
            if (actor && !weights.empty())
                MixSlots(m, *actor, weights);
        }

        // What each class of tracks does, by the original's functions 332 of a track and 292 and 296 of its instance.
        enum class Kind { Nothing, Move, Event, Visibility, Property, Director, Fade, ColorScale, Slomo, Sound, Animation };
        Kind KindOf(ScriptMachine& m, ScriptObject& track)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, track, cls); };
            if (is(u"Engine.InterpTrackMove"))
                return Kind::Move;
            if (is(u"Engine.InterpTrackEvent"))
                return Kind::Event;
            if (is(u"Engine.InterpTrackVisibility"))
                return Kind::Visibility;
            for (const char16_t* cls : { u"Engine.InterpTrackFloatProp", u"Engine.InterpTrackVectorProp", u"Engine.InterpTrackColorProp", u"Engine.InterpTrackBoolProp" })
                if (is(cls))
                    return Kind::Property;
            if (is(u"Engine.InterpTrackDirector"))
                return Kind::Director;
            if (is(u"Engine.InterpTrackFade"))
                return Kind::Fade;
            if (is(u"Engine.InterpTrackColorScale"))
                return Kind::ColorScale;
            if (is(u"Engine.InterpTrackSlomo"))
                return Kind::Slomo;
            if (is(u"Engine.InterpTrackSound"))
                return Kind::Sound;
            if (is(u"Engine.InterpTrackAnimControl"))
                return Kind::Animation;
            const std::u16string name = m.Program().Name(track.type->id);
            throw NotWritten("a film's " + std::string(name.begin(), name.end()));
        }

        // The tracks of a group's instance, each with its own instance
        template <typename Use> void EachTrack(ScriptMachine& m, ScriptObject& group, const Use& use)
        {
            ScriptObject* definition = Field<ScriptObject*>(m, group, u"Group");
            if (!definition)
                throw ScriptError("an instance of no group");
            const std::vector<ScriptObject*> tracks = All(m, *definition, u"InterpTracks"), instances = All(m, group, u"TrackInst");
            for (size_t i = 0; i < tracks.size(); i++)
            {
                if (!tracks[i] || i >= instances.size() || !instances[i])
                    throw ScriptError("a film's track without its instance");
                use(*tracks[i], *instances[i]);
            }
        }

        void TellAnimation(ScriptMachine& m, ScriptObject& group, const char16_t* event)
        {
            ScriptObject &definition = *Field<ScriptObject*>(m, group, u"Group"), *actor = Field<ScriptObject*>(m, group, u"GroupActor");
            bool animated = false;
            for (ScriptObject* track : All(m, definition, u"InterpTracks"))
                animated = animated || Flag(m, *track, u"bIsAnimControlTrack");
            if (animated && actor && !IsLeaving(m, *actor))
                m.Event(*actor, event, &definition);
        }

        constexpr uint64_t kTransactional = uint64_t(1) << 32;

        // Function 300: 825D7830
        void StartGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, ScriptObject& definition, ScriptObject* actor)
        {
            Field<ScriptObject*>(m, group, u"Group") = &definition;
            Field<ScriptObject*>(m, group, u"GroupActor") = actor;
            for (ScriptObject* track : All(m, definition, u"InterpTracks"))
            {
                const ScriptObject* cls = track ? Field<ScriptObject*>(m, *track, u"TrackInstClass") : nullptr;
                if (!cls)
                    throw ScriptError("a film's track without a class for its instances");
                const Kind kind = KindOf(m, *track);
                ScriptObject* made = m.MakeObject(cls->stored, &group, {}, nullptr, kTransactional);
                if (!made)
                    throw ScriptError("a film's track that cannot be made");
                Append(m, group, u"TrackInst", made);
                switch (kind) // function 292
                {
                case Kind::Move: StartMove(m, *track, *made, false); break;
                case Kind::Event: // 82C53FF8
                case Kind::Sound:
                case Kind::Animation:
                    if (ScriptObject* film = FilmOf(m, group))
                        Field<float>(m, *made, u"LastUpdatePosition") = Field<float>(m, *film, u"Position");
                    break;
                case Kind::Slomo: // 825DF420
                    if (ScriptObject* world = WorldToSlow(m, state, *made))
                        Field<float>(m, *made, u"OldTimeDilation") = Field<float>(m, *world, u"TimeDilation");
                    break;
                case Kind::Property: StartProperty(m, *track, *made, !Is(m, *track, u"Engine.InterpTrackColorProp")); break;
                default: break;
                }
            }
            TellAnimation(m, group, u"BeginAnimControl");
        }

        // Function 304: 825D7A28
        void EndGroup(ScriptMachine& m, EngineState& state, ScriptObject& group)
        {
            EachTrack(m, group, [&](ScriptObject& track, ScriptObject& instance) {
                switch (KindOf(m, track)) // function 296
                {
                case Kind::Property: // 825D83E8
                    Field<ScriptObject*>(m, instance, u"PropertyUpdateCallback") = nullptr;
                    Field<ScriptObject*>(m, instance, u"PropertyOuterObjectInst") = nullptr;
                    break;
                case Kind::Director: EndDirect(m, instance); break;
                case Kind::Fade: EndFade(m, track, instance); break;
                case Kind::Sound: EndSound(m, state, track, instance); break;
                case Kind::Animation: EndAnimate(m, track, ActorOf(m, group)); break;
                case Kind::ColorScale: ScaleColors(m, Field<ScriptObject*>(m, group, u"GroupActor"), { 1.0f, 1.0f, 1.0f }, false); break;
                case Kind::Slomo: // 825DF470
                    if (ScriptObject* world = WorldToSlow(m, state, instance))
                    {
                        float& before = Field<float>(m, instance, u"OldTimeDilation");
                        if (!(before > 0.0f))
                            before = 1.0f;
                        SlowDown(m, *world, before);
                    }
                    break;
                default: break;
                }
            });
            Empty(m, group, u"TrackInst");
            TellAnimation(m, group, u"FinishAnimControl");
        }

        // Function 284 of a group: 825D6E48, with 825D7E38 for each track
        void UpdateGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, float time, bool preview, bool jump)
        {
            if (preview)
                throw NotWritten("a film in an editor");
            ScriptObject* film = FilmOf(m, group);
            EachTrack(m, group, [&](ScriptObject& track, ScriptObject& instance) {
                if (Flag(m, track, u"bDisableTrack") || Flag(m, track, u"bIsRecording"))
                    return;
                const Kind kind = KindOf(m, track);
                if (!Applies(m, track, film))
                {
                    if (kind == Kind::Property) // function 288
                        throw NotWritten("a film that gives a property back");
                    return;
                }
                if (!film && (kind == Kind::Event || kind == Kind::Visibility || kind == Kind::Director))
                    throw ScriptError("an event of no film");
                switch (kind)
                {
                case Kind::Event: return SetOffEvents(m, *film, track, instance, time, jump);
                case Kind::Visibility: return ShowOrHide(m, state, *film, track, instance, time, jump);
                case Kind::Property: return ChangeProperty(m, state, track, instance, time);
                case Kind::Director: return Direct(m, *film, track, instance, time);
                case Kind::Fade: return FadeTo(m, state, track, instance, time, jump);
                case Kind::Sound: return PlaySounds(m, state, film, group, track, instance, time, jump);
                case Kind::Animation: return Animate(m, group, track, instance, time, jump);
                case Kind::ColorScale: return ScaleColors(m, ActorOf(m, group), At(CurveOf<Vector>(m, track, u"VectorTrack"), time, Vector{ 1.0f, 1.0f, 1.0f }), true);
                case Kind::Slomo: // 825DF218
                    if (ScriptObject* world = WorldToSlow(m, state, instance))
                        SlowDown(m, *world, std::max(At(CurveOf<float>(m, track, u"FloatTrack"), time, 0.0f), 0.1f));
                    return;
                default: return; // an actor's physics move it along its track
                }
            });
            MixAnimations(m, group, time);
        }

        // Function 448: 825D6240. What others stand on comes first.
        void SetPosition(ScriptMachine& m, EngineState& state, ScriptObject& film, float to, bool preview, bool jump)
        {
            ScriptObject* data = Field<ScriptObject*>(m, film, u"InterpData");
            if (!data)
                return;
            if (const float length = Field<float>(m, *data, u"InterpLength"); to < 0.0f)
                to = 0.0f;
            else if (!(to < length))
                to = length;
            std::vector<std::pair<int, ScriptObject*>> groups;
            for (ScriptObject* group : All(m, film, u"GroupInst"))
            {
                int depth = 0;
                if (ScriptObject* actor = ActorOf(m, *group))
                    while ((actor = Field<ScriptObject*>(m, *actor, u"Base")))
                        depth++;
                groups.emplace_back(depth, group);
            }
            std::stable_sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [depth, group] : groups)
                UpdateGroup(m, state, *group, to, preview, jump);
            if (Flag(m, film, u"bInterpForPathBuilding"))
                throw NotWritten("a film while paths are built");
            Field<float>(m, film, u"Position") = to;
        }

        // 825D65A8
        void RestartMoves(ScriptMachine& m, ScriptObject& film)
        {
            if (!Field<ScriptObject*>(m, film, u"InterpData"))
                return;
            for (ScriptObject* group : All(m, film, u"GroupInst"))
                EachTrack(m, *group, [&](ScriptObject& track, ScriptObject& instance) {
                    if (Is(m, instance, u"Engine.InterpTrackInstMove"))
                        StartMove(m, track, instance, true);
                });
        }

        // Forwards or back, no longer paused
        void Run(ScriptMachine& m, ScriptObject& film, bool back)
        {
            Field<bool>(m, film, u"bIsPlaying") = true;
            Field<bool>(m, film, u"bPaused") = false;
            Field<bool>(m, film, u"bReversePlayback") = back;
        }

        // 825D5018
        void Play(ScriptMachine& m, EngineState& state, ScriptObject& film)
        {
            const bool playing = Flag(m, film, u"bIsPlaying");
            if (Flag(m, film, u"bForceStartPos") && !playing)
                SetPosition(m, state, film, Field<float>(m, film, u"ForceStartPosition"), false, true);
            else if (Flag(m, film, u"bRewindOnPlay") && (!playing || Flag(m, film, u"bRewindIfAlreadyPlaying")))
            {
                if (Flag(m, film, u"bNoResetOnRewind"))
                    RestartMoves(m, film);
                SetPosition(m, state, film, 0.0f, false, true);
            }
            Run(m, film, false);
        }

        // Finding what a film is about.
        ScriptObject* GraphOf(ScriptMachine& m, ScriptObject& o) { return As(m, OuterOf(m, o), u"Engine.Sequence"); }

        // The variable that stands behind one of a graph's own links: the last such link counts.
        ScriptObject* Outside(ScriptMachine& m, ScriptObject& external, std::vector<ScriptObject*>* all = nullptr)
        {
            ScriptObject* graph = GraphOf(m, external);
            ScriptObject* found = nullptr;
            const ScriptArray* links = graph ? &Links(m, *graph, u"VariableLinks") : nullptr;
            for (int32_t i = 0; links && i < links->count; i++)
            {
                const Members link = InList(m, *graph, u"VariableLinks", *links, i);
                if (link.Get<ScriptName>(u"LinkVar") != Field<ScriptName>(m, external, u"Name"))
                    continue;
                found = nullptr;
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                for (int32_t k = 0; k < variables.count && !found; k++)
                    found = Steps::At(variables, k);
                if (all && std::find(all->begin(), all->end(), found) == all->end())
                    all->push_back(found);
            }
            return found;
        }

        // 826D78D0: the variables with a name, each once
        void VariablesNamed(ScriptMachine& m, ScriptObject& graph, ScriptName name, bool everywhere, std::vector<ScriptObject*>& found)
        {
            if (name == ScriptName{})
                return;
            for (ScriptObject* o : All(m, graph, u"SequenceObjects"))
            {
                if (As(m, o, u"Engine.SequenceVariable") && Field<ScriptName>(m, *o, u"VarName") == name && std::find(found.begin(), found.end(), o) == found.end())
                    found.push_back(o);
                if (everywhere && As(m, o, u"Engine.Sequence"))
                    VariablesNamed(m, *o, name, true, found);
            }
        }

        ScriptObject* RootOf(ScriptMachine& m, ScriptObject& film)
        {
            ScriptObject* root = Root(m, film);
            return root ? root : As(m, &film, u"Engine.Sequence");
        }

        // 825D3F10
        ScriptObject* FindData(ScriptMachine& m, ScriptObject& film)
        {
            ScriptObject* root = RootOf(m, film);
            const ScriptArray& links = Links(m, film, u"VariableLinks");
            if (!root || links.count <= 0)
                return nullptr;
            const Members link = InList(m, film, u"VariableLinks", links, 0);
            const ScriptObject* expected = link.Get<ScriptObject*>(u"ExpectedType");
            const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
            if (!expected || expected->stored != m.Program().Find(u"Engine.InterpData") || variables.count <= 0)
                return nullptr;
            for (ScriptObject* v = Steps::At(variables, 0); v;)
            {
                if (As(m, v, u"Engine.InterpData"))
                    return v;
                if (As(m, v, u"Engine.SeqVar_External"))
                {
                    v = Outside(m, *v);
                    continue;
                }
                if (!As(m, v, u"Engine.SeqVar_Named"))
                    return nullptr;
                std::vector<ScriptObject*> named;
                VariablesNamed(m, *root, Field<ScriptName>(m, *v, u"FindVarName"), false, named);
                return named.size() == 1 ? As(m, named[0], u"Engine.InterpData") : nullptr;
            }
            return nullptr;
        }

        // 825D3B68: more objects of a group, through variables that only name others
        void ObjectsBehind(ScriptMachine& m, EngineState& state, ScriptObject& film, const std::u16string& name, std::vector<ScriptObject**>& objects)
        {
            ScriptObject* root = RootOf(m, film);
            const ScriptArray& links = Links(m, film, u"VariableLinks");
            for (int32_t i = 0; root && i < links.count; i++)
            {
                const Members link = InList(m, film, u"VariableLinks", links, i);
                if (!name.empty() && Folded(link.Get<std::u16string>(u"LinkDesc")) != Folded(name))
                    continue;
                std::vector<ScriptObject*> found;
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                for (int32_t k = 0; k < variables.count; k++)
                {
                    ScriptObject* v = Steps::At(variables, k);
                    if (As(m, v, u"Engine.SeqVar_Named"))
                    {
                        const ScriptName wanted = Field<ScriptName>(m, *v, u"FindVarName");
                        VariablesNamed(m, *root, wanted, true, found);
                        const std::vector<ScriptObject*> graphs = state.levels.empty() ? std::vector<ScriptObject*>{} : state.levels[0].graphs;
                        if (!graphs.empty() && graphs[0] && graphs[0] != root)
                            VariablesNamed(m, *graphs[0], wanted, true, found);
                    }
                    else if (As(m, v, u"Engine.SeqVar_External"))
                        Outside(m, *v, &found);
                }
                for (ScriptObject* v : found)
                {
                    if (!v)
                        throw ScriptError("a film's variable that stands for nothing");
                    if (ScriptObject** place = ObjectOf(m, state, *v, 0))
                        objects.push_back(place);
                }
            }
        }

        // 825D55F0: with a split screen a film may be for one player only
        bool IsFor(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject& controller)
        {
            const int32_t wanted = Field<int32_t>(m, film, u"PreferredSplitScreenNum");
            if (wanted == 0)
                return true;
            ScriptObject* player = As(m, Field<ScriptObject*>(m, controller, u"Player"), u"Engine.LocalPlayer");
            if (!player)
                return false;
            if (!state.engine)
                throw ScriptError("a film for a player without an engine");
            const std::vector<ScriptObject*> players = All(m, *state.engine, u"GamePlayers");
            const auto it = std::find(players.begin(), players.end(), player);
            return (it == players.end() ? 0 : int32_t(it - players.begin()) + 1) == wanted;
        }

        // 825D5D38: where the film's cameras are at its cuts, so that what they see can be loaded in time
        void ListCuts(ScriptMachine& m, ScriptObject& film)
        {
            struct Key
            {
                float time, transition;
                ScriptName group;
            };
            struct Cut
            {
                Vector at;
                float time;
            };
            ScriptObject* data = Field<ScriptObject*>(m, film, u"InterpData");
            if (!data)
                return;
            const std::vector<ScriptObject*> groups = All(m, *data, u"InterpGroups");
            ScriptObject* director = nullptr;
            for (size_t i = 0; i < groups.size() && !director; i++)
                director = As(m, groups[i], u"Engine.InterpGroupDirector");
            const auto enabled = [&](ScriptObject& group, const char16_t* cls) -> ScriptObject* {
                for (ScriptObject* track : All(m, group, u"InterpTracks"))
                    if (As(m, track, cls) && !Flag(m, *track, u"bDisableTrack"))
                        return track;
                return nullptr;
            };
            ScriptObject* cuts = director ? enabled(*director, u"Engine.InterpTrackDirector") : nullptr;
            const auto keys = cuts ? Keys<Key>(m, *cuts, u"CutTrack") : Entries<Key>{};
            for (int32_t i = 0; i < keys.count; i++)
            {
                const auto group = std::find_if(groups.begin(), groups.end(), [&](ScriptObject* g) { return g && Field<ScriptName>(m, *g, u"GroupName") == keys[i].group; });
                ScriptObject* track = keys[i].group != ScriptName{} && group != groups.end() ? enabled(**group, u"Engine.InterpTrackMove") : nullptr;
                if (!track)
                    continue;
                const auto nothing = [](const Vector& v) { return std::fabs(v.x) < kNearlyNothing && std::fabs(v.y) < kNearlyNothing && std::fabs(v.z) < kNearlyNothing; };
                Cut cut{ AlongMove(m, *track, u"PosTrack", keys[i].time), keys[i].time };
                if (nothing(cut.at))
                    cut.at = AlongMove(m, *track, u"PosTrack", keys[i].time + 0x1.47ae14p-7f);
                if (nothing(cut.at))
                    continue;
                ScriptArray& list = Field<ScriptArray>(m, film, u"CameraCuts");
                const ObjectVariable& element = ElementOf(m, film, u"CameraCuts");
                if (element.element_size != sizeof(Cut))
                    throw NotWritten("a film with other cuts");
                InsertInArray(element, list, list.count, 1);
                reinterpret_cast<Cut*>(list.data)[list.count - 1] = cut;
            }
        }

        // 825D5FE0
        void Forget(ScriptMachine& m, EngineState& state, ScriptObject& film)
        {
            for (ScriptObject* group : All(m, film, u"GroupInst"))
            {
                if (Is(m, *group, u"Engine.InterpGroupInstAI")) // 825E7AA8
                    throw NotWritten("a film with people");
                EndGroup(m, state, *group);
            }
            Empty(m, film, u"GroupInst");
            Field<ScriptObject*>(m, film, u"InterpData") = nullptr;
            if (ScriptObject* info = state.playing ? WorldInfo(state) : nullptr)
                Field<float>(m, film, u"TerminationTime") = Field<float>(m, *info, u"TimeSeconds");
        }

        // 825D5828: the film's groups, and who they are about
        void Prepare(ScriptMachine& m, EngineState& state, ScriptObject& film)
        {
            if (Field<ScriptArray>(m, film, u"GroupInst").count != 0)
                Forget(m, state, film);
            ScriptObject* data = Field<ScriptObject*>(m, film, u"InterpData") = FindData(m, film);
            if (!data)
                return;
            bool& gore = Field<bool>(m, film, u"bShouldShowGore");
            gore = true;
            ScriptObject* info = WorldInfo(state);
            if (ScriptObject* game = info ? Field<ScriptObject*>(m, *info, u"GRI") : nullptr)
                gore = m.Ask(*game, u"ShouldShowGore");
            const auto make = [&](const char16_t* cls, ScriptObject& definition, ScriptObject* actor) {
                ScriptObject* made = m.MakeObject(m.Program().Find(cls), &film, {}, nullptr, kTransactional);
                if (!made)
                    throw ScriptError("a film's group that cannot be made");
                Append(m, film, u"GroupInst", made);
                StartGroup(m, state, *made, definition, actor);
            };
            for (ScriptObject* group : All(m, *data, u"InterpGroups"))
            {
                if (!group)
                    throw ScriptError("a film with a group that is not there");
                if (Is(m, *group, u"Engine.InterpGroupDirector"))
                {
                    bool any = false;
                    if (state.playing)
                        for (ScriptObject* player : Players(m, state))
                            if (IsFor(m, state, film, *player))
                            {
                                make(u"Engine.InterpGroupInstDirector", *group, player);
                                any = true;
                            }
                    if (!any)
                        make(u"Engine.InterpGroupInstDirector", *group, nullptr);
                    continue;
                }
                if (Flag(m, *group, u"bIsFolder"))
                    continue;
                if (Is(m, *group, u"Engine.InterpGroupAI"))
                    throw NotWritten("a film with people");
                const std::u16string name = m.World().Names().Text(Field<ScriptName>(m, *group, u"GroupName"));
                std::vector<ScriptObject**> objects = Objects(m, state, film, &name);
                ObjectsBehind(m, state, film, name, objects);
                std::vector<ScriptObject*> actors;
                for (ScriptObject** place : objects)
                    actors.push_back(As(m, *place, u"Engine.Actor"));
                if (actors.empty())
                    actors.push_back(nullptr);
                for (ScriptObject* actor : actors)
                    make(u"Engine.InterpGroupInst", *group, actor);
            }
            Field<float>(m, film, u"PrevPlaybackTime") = 0.0f;
            ListCuts(m, film);
        }

        void UpdateCopy(ScriptMachine& m, ScriptObject& film) // 825EB380
        {
            if (ScriptObject* copy = Field<ScriptObject*>(m, film, u"ReplicatedActor"))
                m.Event(*copy, u"Update");
        }

        // Tells everyone who takes part.
        void TellActors(ScriptMachine& m, ScriptObject& film, const char16_t* event)
        {
            const ScriptArray& actors = Field<ScriptArray>(m, film, u"LatentActors");
            for (int32_t i = 0; i < actors.count; i++)
                if (ScriptObject* actor = Steps::At(actors, i); actor && !IsLeaving(m, *actor))
                    m.Event(*actor, event, &film);
        }

        // Function 444: 825D50F8
        void Step(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds)
        {
            ScriptObject* data = Field<ScriptObject*>(m, film, u"InterpData");
            if (!Flag(m, film, u"bIsPlaying") || Flag(m, film, u"bPaused") || !data)
                return;
            if (Flag(m, film, u"bClientSideOnly") && Flag(m, film, u"bSkipUpdateIfNotVisible"))
            {
                bool seen = false;
                for (ScriptObject** place : Objects(m, state, film, nullptr))
                    if (ScriptObject* actor = As(m, *place, u"Engine.Actor"); actor && !seen)
                    {
                        ScriptObject* info = Field<ScriptObject*>(m, *actor, u"WorldInfo");
                        if (!info)
                            throw ScriptError("an actor without a world");
                        seen = Field<float>(m, *actor, u"LastRenderTime") > Field<float>(m, *info, u"TimeSeconds") - 1.0f;
                    }
                if (!seen)
                    return;
            }
            if (Flag(m, film, u"bSyncToAudioTrack") && Field<ScriptObject*>(m, film, u"SyncAudioComp"))
                throw NotWritten("a film that follows its sound");
            const float rate = Field<float>(m, film, u"PlayRate"), now = Field<float>(m, film, u"Position"), length = Field<float>(m, *data, u"InterpLength");
            const bool loops = Flag(m, film, u"bLooping");
            bool looped = false, over = false;
            float to;
            if (!Flag(m, film, u"bReversePlayback"))
            {
                to = MulAdd(rate, seconds, now);
                if (to > length)
                {
                    if (loops)
                    {
                        SetPosition(m, state, film, length, false, false);
                        if (Flag(m, film, u"bNoResetOnRewind"))
                            RestartMoves(m, film);
                        SetPosition(m, state, film, 0.0f, false, true);
                        if (!(length > 0.0f))
                            throw ScriptError("a film without a length that starts again"); // the original never comes back
                        while (to > length)
                            to -= length;
                        looped = true;
                    }
                    else
                    {
                        to = length;
                        over = true;
                    }
                }
            }
            else
            {
                to = -MulSub(rate, seconds, now);
                if (to < 0.0f)
                {
                    if (loops)
                    {
                        SetPosition(m, state, film, 0.0f, false, false);
                        SetPosition(m, state, film, length, false, true);
                        if (!(length > 0.0f))
                            throw ScriptError("a film without a length that starts again");
                        while (to < 0.0f)
                            to += length;
                        looped = true;
                    }
                    else
                    {
                        to = 0.0f;
                        over = true;
                    }
                }
            }
            SetPosition(m, state, film, to, false, false);
            if (over)
                Field<bool>(m, film, u"bIsPlaying") = Field<bool>(m, film, u"bPaused") = false;
            if (looped)
                UpdateCopy(m, film);
            else if (ScriptObject* copy = Field<ScriptObject*>(m, film, u"ReplicatedActor"))
                Field<float>(m, *copy, u"Position") = to;
        }

        enum : int32_t { kPlay, kReverse, kStop, kPause, kTurnRound }; // a film's inputs

        void TurnRound(ScriptMachine& m, ScriptObject& film) { Run(m, film, !Flag(m, film, u"bReversePlayback")); }

        // 825D2A38: the first film that has a movement for the actor
        struct Movement
        {
            ScriptObject *track = nullptr, *instance = nullptr, *film = nullptr;
        };
        Movement MovementOf(ScriptMachine& m, ScriptObject& actor)
        {
            for (ScriptObject* step : All(m, actor, u"LatentActions"))
            {
                ScriptObject* film = As(m, step, u"Engine.SeqAct_Interp");
                if (!film)
                    continue;
                ScriptObject* group = InstanceFor(m, *film, actor);
                if (!group)
                    throw ScriptError("an actor in a film that does not know it"); // the original reads from null
                Movement found;
                EachTrack(m, *group, [&](ScriptObject& track, ScriptObject& instance) {
                    if (!found.track && Is(m, track, u"Engine.InterpTrackMove") && !Flag(m, track, u"bDisableTrack"))
                        found = { &track, &instance, film };
                });
                if (found.track)
                    return found;
            }
            return {};
        }

        // 826897F8: how fast something turns
        Vector TurningSpeed(const Rotator& from, const Rotator& to, float seconds)
        {
            if (from == to)
                return {};
            const auto minus = [](int32_t a, int32_t b) { return int32_t(uint32_t(a) - uint32_t(b)); };
            float angle = 0;
            const Vector axis = ToAxis(ToQuaternion(Matrix::FromRotationAndOrigin({ minus(to.pitch, from.pitch), minus(to.yaw, from.yaw), minus(to.roll, from.roll) }, {})), angle);
            const float often = 1.0f / seconds;
            return { (axis.x * angle) * often, (axis.y * angle) * often, (axis.z * angle) * often };
        }
    }

    bool MoveByFilm(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds, bool& moved)
    {
        moved = false;
        if (Is(m, actor, u"Engine.Pawn")) // 825D30D0, 826968D8
        {
            const auto in_film = [&](ScriptObject* o) {
                for (ScriptObject* step : o ? All(m, *o, u"LatentActions") : std::vector<ScriptObject*>{})
                    if (As(m, step, u"Engine.SeqAct_Interp"))
                        return true;
                return false;
            };
            if (in_film(&actor) || in_film(Field<ScriptObject*>(m, actor, u"Controller")))
                throw NotWritten("a film that moves a pawn");
            return false;
        }
        const Movement by = MovementOf(m, actor);
        if (!by.track)
            return false;
        // 82696338 (function 560)
        const float time = Applies(m, *by.track, by.film) ? Field<float>(m, *by.film, u"Position") : 0.0f;
        if (CurveOf<Vector>(m, *by.track, u"EulerTrack").points.count == 0) // 825DAC78
            return true;
        if (Field<uint8_t>(m, *by.track, u"RotMode") != 0)
            throw NotWritten("a film that turns something in a way of its own");
        const Place to = InWorld(m, *by.track, *by.instance, KeyPlace(m, *by.track, time));
        const auto now = [&] { return Place{ Field<Vector>(m, actor, u"Location"), Field<Rotator>(m, actor, u"Rotation") }; };
        const Place before = now();
        MoveActor(m, state, actor, { to.at.x - before.at.x, to.at.y - before.at.y, to.at.z - before.at.z }, to.turned);
        const Place after = now();
        Vector speed, turning;
        if (double(seconds) > 0x1.a36e2eb1c432dp-14)
        {
            const float often = 1.0f / seconds;
            speed = { often * (after.at.x - before.at.x), (after.at.y - before.at.y) * often, (after.at.z - before.at.z) * often };
            turning = TurningSpeed(before.turned, to.turned, seconds);
        }
        Field<Vector>(m, actor, u"Velocity") = speed;
        Field<Vector>(m, actor, u"AngularVelocity") = turning;
        moved = !(before.turned == after.turned) || !(before.at == after.at);
        if (ScriptObject* base = Field<ScriptObject*>(m, actor, u"Base"))
        {
            if (Field<ScriptObject*>(m, actor, u"BaseSkelComponent"))
                throw NotWritten("a film with an actor on a bone");
            const Matrix relative = Matrix::FromRotationAndOrigin(after.turned, after.at) * Matrix::FromRotationAndOrigin(Field<Rotator>(m, *base, u"Rotation"), Field<Vector>(m, *base, u"Location")).Inverse();
            Field<Vector>(m, actor, u"RelativeLocation") = { relative.m[3][0], relative.m[3][1], relative.m[3][2] };
            Field<Rotator>(m, actor, u"RelativeRotation") = relative.ToRotator();
        }
        return true;
    }

    void StartFilm(ScriptMachine& m, EngineState& state, ScriptObject& film)
    {
        ScriptObject* info = WorldInfo(state);
        if (!info)
            throw NotWritten("a film without a world");
        const bool here_only = Flag(m, film, u"bClientSideOnly");
        if (Flag(m, film, u"bIsPlaying") || (here_only && Field<uint8_t>(m, *info, u"NetMode") == 1))
            return;
        const bool play = HasImpulse(m, film, kPlay), reverse = !play && HasImpulse(m, film, kReverse), turn = !play && !reverse && HasImpulse(m, film, kTurnRound);
        if (!play && !reverse && !turn)
            return;
        Prepare(m, state, film);
        if (play)
            Play(m, state, film);
        else if (reverse)
            Run(m, film, true);
        else
            TurnRound(m, film);
        for (ScriptObject** place : Objects(m, state, film, nullptr))
        {
            ScriptObject* actor = As(m, *place, u"Engine.Actor");
            ScriptObject* group = actor ? InstanceFor(m, film, *actor) : nullptr;
            if (!group)
                continue;
            Remember(m, film, *actor);
            PerformPhysics(m, state, *actor, 1.0f);
            m.Tell(*actor, u"InterpolationStarted", &film, group);
        }
        if (here_only || Field<uint8_t>(m, *info, u"NetMode") == 3)
            return;
        ScriptObject*& copy = Field<ScriptObject*>(m, film, u"ReplicatedActor");
        if (ScriptObject* cls = Field<ScriptObject*>(m, film, u"ReplicatedActorClass"); cls && (!copy || Flag(m, *copy, u"bDeleteMe")))
        {
            copy = MakeActor(m, state, cls, nullptr, {}, {}, {}, nullptr, false, nullptr);
            if (!copy)
                throw ScriptError("a film's actor for other machines that cannot be made");
            Field<ScriptObject*>(m, *copy, u"InterpAction") = &film;
        }
        UpdateCopy(m, film);
    }

    bool RunFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds)
    {
        const bool playing = Flag(m, film, u"bIsPlaying");
        bool tell = true;
        if (playing && HasImpulse(m, film, kPause))
            Field<bool>(m, film, u"bPaused") = !Flag(m, film, u"bPaused");
        else if (HasImpulse(m, film, kPlay))
            Play(m, state, film);
        else if (HasImpulse(m, film, kReverse))
            Run(m, film, true);
        else if (HasImpulse(m, film, kStop))
        {
            Field<bool>(m, film, u"bIsPlaying") = Field<bool>(m, film, u"bPaused") = false;
            tell = false;
        }
        else if (HasImpulse(m, film, kTurnRound))
            TurnRound(m, film);
        else if (!playing)
            return true;
        else
            tell = false;
        if (tell) // 825D4BC0
        {
            TellActors(m, film, u"InterpolationChanged");
            UpdateCopy(m, film);
        }
        for (int32_t i = kPlay; i <= kTurnRound; i++)
            Input(m, film, i).Get<bool>(u"bHasImpulse") = false;
        Step(m, state, film, seconds);
        return false;
    }

    void EndFilm(ScriptMachine& m, EngineState& state, ScriptObject& film)
    {
        enum : int32_t { kCompleted, kReversed };
        if (ScriptObject* data = Field<ScriptObject*>(m, film, u"InterpData"))
        {
            constexpr double kNearly = 0x1.a36e2eb1c432dp-14;
            const double now = Field<float>(m, film, u"Position");
            const bool follows_sound = Flag(m, film, u"bSyncToAudioTrack") && Field<ScriptObject*>(m, film, u"SyncAudioComp");
            if (!follows_sound && now < kNearly)
                Fire(Output(m, film, kReversed));
            else if (follows_sound || now > double(Field<float>(m, *data, u"InterpLength")) - kNearly)
                Fire(Output(m, film, kCompleted));
        }
        const ScriptArray& actors = Field<ScriptArray>(m, film, u"LatentActors");
        for (int32_t i = 0; i < actors.count; i++)
            if (ScriptObject* actor = Steps::At(actors, i); actor && !IsLeaving(m, *actor))
            {
                ScriptArray& steps = Field<ScriptArray>(m, *actor, u"LatentActions"); // 824ACC50
                for (int32_t k = steps.count; k-- > 0;)
                    if (Steps::At(steps, k) == &film)
                        RemoveFromArray(ElementOf(m, *actor, u"LatentActions"), steps, k, 1);
                m.Event(*actor, u"InterpolationFinished", &film);
            }
        UpdateCopy(m, film);
        Empty(m, film, u"LatentActors");
        Forget(m, state, film);
    }

    void PlayGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, ScriptObject& definition, ScriptObject* actor) { StartGroup(m, state, group, definition, actor); }
    void HaltGroup(ScriptMachine& m, EngineState& state, ScriptObject& group) { EndGroup(m, state, group); }

    ScriptObject* InstanceFor(ScriptMachine& m, ScriptObject& film, ScriptObject& actor)
    {
        if (!Flag(m, actor, u"bDeleteMe"))
            for (ScriptObject* group : All(m, film, u"GroupInst"))
            {
                if (Is(m, *group, u"Engine.InterpGroupInstAI")) // 825E78B8
                    throw NotWritten("a film with people");
                if (Field<ScriptObject*>(m, *group, u"GroupActor") == &actor)
                    return group;
            }
        return nullptr;
    }

    bool BoneInFilm(ScriptMachine& m, const std::vector<ScriptObject*>& tracks, float time, ScriptName bone, bool raw, BoneAtom& at)
    {
        for (ScriptObject* track : tracks)
        {
            if (!track)
                throw ScriptError("a film without one of its tracks");
            const std::vector<Clip> clips = ClipsOf(m, *track);
            const int32_t which = ClipAt(clips, time);
            if (which == -1)
                continue;
            const Clip& clip = clips[size_t(which)];
            ScriptObject* const group = OuterOf(m, *track);
            ScriptObject* const sequence = group ? SequenceNamed(m, Field<ScriptArray>(m, *group, u"GroupAnimSets"), clip.name) : nullptr;
            if (!sequence)
                continue;
            const float moment = MulAdd(time - clip.time, clip.rate, clip.start);
            if (moment < 0.0f || moment > Field<float>(m, *sequence, u"SequenceLength") - clip.end)
                continue;
            ScriptObject* const set = OuterOf(m, *sequence);
            if (!set)
                throw ScriptError("a sequence of no set");
            const ScriptArray& names = Field<ScriptArray>(m, *set, u"TrackBoneNames");
            const ScriptName* const first = reinterpret_cast<const ScriptName*>(names.data);
            const ScriptName* const found = std::find(first, first + names.count, bone);
            if (found == first + names.count)
                continue;
            if (raw)
                throw NotWritten("a film with an animation that is not compressed");
            at = AnimationKeys(m, *sequence).At(int32_t(found - first), moment, false);
            return true;
        }
        return false;
    }

    int32_t CameraPoints(ScriptMachine& m, ScriptObject& track) { return CurveOf<Vector>(m, track, u"PosTrack").points.count; }
    float CameraPointTime(ScriptMachine& m, ScriptObject& track, int32_t i)
    {
        const auto points = CurveOf<Vector>(m, track, u"PosTrack").points;
        return i >= 0 && i < points.count ? points[i].time : 0.0f;
    }
    Vector CameraPoint(ScriptMachine& m, ScriptObject& track, int32_t i)
    {
        const auto points = CurveOf<Vector>(m, track, u"PosTrack").points;
        return i >= 0 && i < points.count ? points[i].value : Vector{};
    }
    Vector AlongCamera(ScriptMachine& m, ScriptObject& track, float time) { return At(CurveOf<Vector>(m, track, u"PosTrack"), time, Vector{}); }
    Quaternion TurnAlongCamera(ScriptMachine& m, ScriptObject& track, float time)
    {
        const auto points = CurveOf<Vector>(m, track, u"EulerTrack").points;
        if (points.count == 0)
            return { 0, 0, 0, 1 };
        const auto turn = [&](int32_t i) { // 82350730
            constexpr float kUnits = 0x1.6c16c2p+7f; // 65,536 / 360
            const Vector& v = points[i].value;
            return ToQuaternion(Matrix::FromRotationAndOrigin({ WholeNumber(v.y * kUnits), WholeNumber(v.z * kUnits), WholeNumber(v.x * kUnits) }, {}));
        };
        int32_t i = 0;
        while (i < points.count && !(time < points[i].time))
            i++;
        if (points.count == 1 || i == 0)
            return turn(0);
        if (i == points.count)
            return turn(i - 1);
        const auto &from = points[i - 1], &to = points[i];
        if (from.mode == kConstant)
            return turn(i - 1);
        return PartOfTurn(turn(i - 1), turn(i), to.time > from.time ? (time - from.time) / (to.time - from.time) : 0.0f);
    }
}
