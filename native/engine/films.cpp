// Films. One has groups of tracks; when it starts, each group gets an instance for each actor that it is about, with an
// instance of each track. Every tick the film's position moves on, and each track brings its actor to where it is then.

#include "films.h"
#include "aims.h"
#include "components.h"
#include "animation_keys.h"
#include "animations.h"
#include "bone_meshes.h"
#include "curves.h"
#include "face_meshes.h"
#include "level_steps.h"
#include "lightning.h"
#include "notices.h"
#include "particles.h"
#include "player_camera.h"
#include "poses.h"
#include "scalar_math.h"
#include "sounds.h"
#include "speech.h"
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

        Matrix BaseOf(ScriptMachine& m, const EngineState& state, ScriptObject& actor, ScriptObject& base) // or the bone of it that the actor is on
        {
            if (ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, actor, u"BaseSkelComponent")))
                if (ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")))
                    if (const int32_t bone = BoneNamed(state, shape, Field<ScriptName>(m, actor, u"BaseBoneName")); bone >= 0)
                        return BoneInWorld(m, *mesh, bone);
            return Matrix::FromRotationAndOrigin(Field<Rotator>(m, base, u"Rotation"), Field<Vector>(m, base, u"Location"));
        }

        // 825D8660: what an actor's place is relative to
        Matrix BaseMatrix(ScriptMachine& m, const EngineState& state, ScriptObject* actor)
        {
            Matrix r;
            for (size_t i = 0; i < 4; i++)
                r.m[i][i] = 1.0f;
            if (ScriptObject* base = actor ? Field<ScriptObject*>(m, *actor, u"Base") : nullptr)
                r = BaseOf(m, state, *actor, *base);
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
                return { AlongMove(m, track, u"PosTrack", time), ToMatrix(TurnAlongCamera(m, track, time)).ToRotator() };
            constexpr float kUnits = 0x1.6c16c2p+7f; // 65,536 / 360
            const Vector angles = AlongMove(m, track, u"EulerTrack", time);
            return { AlongMove(m, track, u"PosTrack", time), { WholeNumber(angles.y * kUnits), WholeNumber(angles.z * kUnits), WholeNumber(angles.x * kUnits) } };
        }

        constexpr uint8_t kInWorld = 0, kFromStart = 1; // of EInterpTrackMoveFrame

        // Functions 392 and 825DA998: from the track's space to the world's
        Place InWorld(ScriptMachine& m, const EngineState& state, ScriptObject& track, ScriptObject& instance, const Place& place)
        {
            Matrix frame = BaseMatrix(m, state, ActorOf(m, GroupOf(m, instance)));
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
        void StartMove(ScriptMachine& m, const EngineState& state, ScriptObject& track, ScriptObject& instance, bool from_beginning)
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
                now = now * BaseMatrix(m, state, actor).Inverse();
            const Place key = KeyPlace(m, track, from_beginning || !film ? 0.0f : Field<float>(m, *film, u"Position"));
            Matrix& start = Field<Matrix>(m, instance, u"InitialTM");
            start = Matrix::FromRotationAndOrigin(key.turned, key.at).Inverse() * now;
            start.NormalizeAxes();
            Field<Quaternion>(m, instance, u"InitialQuat") = ToQuaternion(start);
        }

        // 82BB6598, and what 82B425A0 does after 825DB0B0: how the actor stands now
        void KeepPlace(ScriptMachine& m, ScriptObject& instance)
        {
            ScriptObject* const actor = ActorOf(m, GroupOf(m, instance));
            if (!actor && Is(m, instance, u"SHGame.InterpTrackInstCameraPath"))
                return;
            const Vector at = actor ? Field<Vector>(m, *actor, u"Location") : Vector{};
            const Rotator turned = actor ? Field<Rotator>(m, *actor, u"Rotation") : Rotator{};
            const Matrix now = Matrix::FromRotationAndOrigin(turned, at);
            Field<Matrix>(m, instance, u"InitialTM") = now;
            Field<Quaternion>(m, instance, u"InitialQuat") = ToQuaternion(now);
            if (Is(m, instance, u"SHGame.InterpTrackInstTeleport"))
                Field<Vector>(m, instance, u"ActorLocation") = at, Field<Rotator>(m, instance, u"ActorRotation") = turned;
        }

        // 82BB5910: each of the track's keys that has gone by takes the actor a little further at once, or back
        Place AfterTeleports(ScriptMachine& m, ScriptObject& track, ScriptObject& instance, const Place& now, float time)
        {
            Field<Vector>(m, instance, u"ActorLocation") = now.at;
            Field<Rotator>(m, instance, u"ActorRotation") = now.turned;
            const auto places = CurveOf<Vector>(m, track, u"TeleportPosTrack").points, turns = CurveOf<Vector>(m, track, u"TeleportEulerTrack").points;
            const auto last = [&](float until) { // 82BB56E0
                int32_t i = 0;
                while (i < places.count && !(places[i].time > until))
                    i++;
                return places.count <= 0 ? -1 : std::max(i - 1, 0);
            };
            float& before = Field<float>(m, instance, u"PrevTime");
            const int32_t from = last(before), to = last(time);
            before = time;
            if (from == -1 || from == to)
                return now;
            Vector by{};
            std::array<uint32_t, 3> turn{};
            const auto add = [&](int32_t i, bool back) { // 82BB57B0
                if (i >= turns.count)
                    throw ScriptError("a film that takes something somewhere without turning it");
                constexpr float kUnits = 0x1.6c16c2p+7f; // 65,536 / 360
                const Vector& v = turns[i].value;
                Matrix there = ToMatrix(ToQuaternion(Matrix::FromRotationAndOrigin({ WholeNumber(v.y * kUnits), WholeNumber(v.z * kUnits), WholeNumber(v.x * kUnits) }, {})), places[i].value);
                if (Field<uint8_t>(m, track, u"MoveFrame") == kFromStart)
                    there = there * Field<Matrix>(m, instance, u"InitialTM");
                const auto& at = there.m[3];
                const Rotator r = there.ToRotator();
                const std::array<uint32_t, 3> more{ uint32_t(r.pitch), uint32_t(r.yaw), uint32_t(r.roll) };
                by = back ? Vector{ by.x - at[0], by.y - at[1], by.z - at[2] } : Vector{ by.x + at[0], by.y + at[1], by.z + at[2] };
                for (size_t k = 0; k < 3; k++)
                    turn[k] = back ? turn[k] - more[k] : turn[k] + more[k];
            };
            for (int32_t i = from + 1; i <= to; i++)
                add(i, false);
            for (int32_t i = from; i > to; i--)
                add(i, true);
            if (by.x == 0.0f && by.y == 0.0f && by.z == 0.0f && !((turn[0] | turn[1] | turn[2]) & 0xffff))
                return now;
            const auto on = [&](int32_t a, size_t k) { return int32_t(uint32_t(a) + turn[k]); };
            return { { now.at.x + by.x, now.at.y + by.y, now.at.z + by.z }, { on(now.turned.pitch, 0), on(now.turned.yaw, 1), on(now.turned.roll, 2) } };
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

        // 825DBEA0: particles, lens flares and lights go on and off
        void Switch(ScriptMachine& m, EngineState& state, ScriptObject* film, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            struct Key
            {
                float time;
                uint8_t action;
            };
            enum : uint8_t { kOff, kOn, kToggle, kTrigger }; // ETrackToggleAction
            ScriptObject* const actor = ActorOf(m, GroupOf(m, instance));
            if (!actor)
                return;
            if (!film)
                throw ScriptError("a switch of no film");
            float& last = Field<float>(m, instance, u"LastUpdatePosition");
            ScriptObject* const emitter = As(m, actor, u"Engine.Emitter");
            const auto effect = [&]() -> ScriptObject& {
                ScriptObject* const one = m.Use(Field<ScriptObject*>(m, *emitter, u"ParticleSystemComponent"));
                if (!one)
                    throw ScriptError("an emitter without an effect");
                return *one;
            };
            const auto keys = Keys<Key>(m, track, u"ToggleTrack");
            if (emitter && Flag(m, track, u"bActivateSystemEachUpdate"))
            {
                if (time > last && !jump && keys.count > 0)
                {
                    if (const Key& key = keys[keys.count - 1]; key.action == kOn)
                        ActivateEffect(m, state, effect(), false);
                    else if (key.action != kTrigger)
                        DeactivateEffect(m, state, effect());
                    else if (key.time >= last)
                        SetEffectActive(m, state, effect(), true);
                }
                last = time;
                return;
            }

            const Passed passed = PassedSince(m, track, *film, last, time, jump);
            int32_t chosen = -1;
            for (int32_t i = 0; passed.counts && i < keys.count; i++)
                if (!passed.Has(keys[i].time))
                    continue;
                else if (keys[i].action != kTrigger)
                    chosen = chosen == -1 || (passed.back ? i < chosen : i > chosen) ? i : chosen;
                else if (!jump && emitter)
                    ActivateEffect(m, state, effect(), false);
            last = time;
            if (chosen == -1)
                return;
            const bool on = (keys[chosen].action == kOn) != passed.back;
            if (emitter)
            {
                SetEffectActive(m, state, effect(), on);
                Field<bool>(m, *emitter, u"bCurrentlyActive") = on;
                if (!Flag(m, *film, u"bClientSideOnly"))
                {
                    Field<bool>(m, *emitter, u"bNetDirty") = true;
                    m.Event(*emitter, u"ForceNetRelevant");
                }
            }
            else if (ScriptObject* const flare = Is(m, *actor, u"Engine.LensFlareSource") ? m.Use(Field<ScriptObject*>(m, *actor, u"LensFlareComp")) : nullptr)
                Field<bool>(m, *flare, u"bIsActive") = on; // 828E6430; what is drawn asks for it
            else if (Is(m, *actor, u"Engine.Light")) // function 904: whether it may
            {
                bool may = false;
                for (const char16_t* cls : { u"DirectionalLightToggleable", u"DominantDirectionalLight", u"DominantPointLight", u"DominantSpotLight", u"PointLightMovable", u"PointLightToggleable", u"SkyLightToggleable", u"SpotLightMovable", u"SpotLightToggleable" })
                    may = may || Is(m, *actor, (u"Engine." + std::u16string(cls)).c_str());
                if (!may)
                    return;
                ScriptObject* const light = m.Use(Field<ScriptObject*>(m, *actor, u"LightComponent"));
                if (!light)
                    throw ScriptError("a light without its component");
                if (bool& now = Field<bool>(m, *light, u"bEnabled"); now != on)
                    now = on, MarkComponent(m, state, *light, Change::Everything);
            }
        }

        // 825E6720: an effect shows again what was recorded of it
        void Replay(ScriptMachine& m, EngineState& state, ScriptObject* film, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            struct Key
            {
                float time, duration;
                int32_t clip;
            };
            constexpr uint8_t kReplaying = 2;
            ScriptObject* const actor = ActorOf(m, GroupOf(m, instance));
            if (!actor)
                return;
            float& last = Field<float>(m, instance, u"LastUpdatePosition");
            ScriptObject* const effect = Is(m, *actor, u"Engine.Emitter") ? m.Use(Field<ScriptObject*>(m, *actor, u"ParticleSystemComponent")) : nullptr;
            if (effect)
            {
                if (Flag(m, track, u"bIsCapturingReplay"))
                    throw NotWritten("a film that records an effect");
                if (!film)
                    throw ScriptError("an effect in no film");
                uint8_t& how = Field<uint8_t>(m, *effect, u"ReplayState");
                const auto show = [&](int32_t clip, int32_t frame) {
                    how = kReplaying;
                    Field<int32_t>(m, *effect, u"ReplayClipIDNumber") = clip;
                    Field<int32_t>(m, *effect, u"ReplayFrameIndex") = frame;
                };
                const auto keys = Keys<Key>(m, track, u"TrackKeys");
                if (jump)
                {
                    int32_t i = keys.count - 1;
                    while (i >= 0 && !(keys[i].time < time))
                        i--;
                    const float fixed = Field<float>(m, track, u"FixedTimeStep");
                    const int32_t frame = i < 0 ? 0 : WholeNumber((time - keys[i].time) / (kNearlyNothing - fixed >= 0.0f ? kNearlyNothing : fixed));
                    bool there = false;
                    for (ScriptObject* const clip : i < 0 ? std::vector<ScriptObject*>{} : All(m, *effect, u"ReplayClips"))
                        if (clip && Field<int32_t>(m, *clip, u"ClipIDNumber") == keys[i].clip)
                        {
                            there = frame < Field<ScriptArray>(m, *clip, u"Frames").count;
                            break;
                        }
                    show(there ? keys[i].clip : -1, there ? frame : -1);
                    SetEffectActive(m, state, *effect, there);
                }
                else
                {
                    for (int32_t i = 0; time > last && i < keys.count; i++)
                    {
                        const Key& key = keys[i];
                        if (key.time < time && key.time >= last)
                            show(key.clip, 0), SetEffectActive(m, state, *effect, true);
                        if (const float end = key.time + key.duration; end < time && end >= last)
                            SetEffectActive(m, state, *effect, false), show(-1, -1);
                    }
                    if (how == kReplaying)
                        Field<int32_t>(m, *effect, u"ReplayFrameIndex") += Flag(m, *film, u"bReversePlayback") ? -1 : 1;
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
        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& player, ScriptObject& actor, const Transition& how)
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
                if (ScriptObject* const mode = Flag(m, actor, u"bResetPlayerCamera") ? ActiveMode(m, *camera) : nullptr)
                {
                    constexpr float kUnits = 65536.0f / 360.0f; // of a degree
                    const Rotator& own_turn = Field<Rotator>(m, actor, u"Rotation");
                    TurnMode(m, *mode, Flag(m, actor, u"bSetCameraActorAnglesToPlayerCamera") ? Rotator{ own_turn.pitch, own_turn.yaw, 0 }
                                                                                            : Rotator{ WholeNumber(Field<float>(m, actor, u"ResetPlayerCameraVerAngle") * kUnits),
                                                                                                       WholeNumber(Field<float>(m, actor, u"ResetPlayerCameraHorAngle") * kUnits), 0 });
                }
                // 82B45050: the sounds of a camera that turns
                for (const char16_t* part : { u"AudioComponent_TurnLeft", u"AudioComponent_TurnRight", u"AudioComponent_TurnUp", u"AudioComponent_TurnDown", u"AudioComponent_ZoomIn", u"AudioComponent_ZoomOut" })
                    if (ScriptObject* sound = Field<ScriptObject*>(m, actor, part); sound && Field<ScriptObject*>(m, *sound, u"SoundCue") && Flag(m, *sound, u"bWasPlaying") && !Flag(m, *sound, u"bFinished"))
                        HaltSound(m, state, *sound);
            }
        }

        struct Cut
        {
            float time, transition;
            ScriptName group;
        };

        void GiveBack(ScriptMachine& m, EngineState& state, ScriptObject& player, ScriptObject*& shown, float time)
        {
            if (shown)
                Leave(m, state, player, *shown, { time });
            shown = nullptr;
        }
        void NoLonger(ScriptMachine& m, ScriptObject& player)
        {
            m.Tell(player, u"NotifyDirectorControl", false);
            Field<bool>(m, player, u"bClientSimulatingViewTarget") = false;
            Field<ScriptObject*>(m, player, u"ControllingDirTrackInst") = nullptr;
        }

        // 825DEAB0, with 825DED68: the camera that is on now
        void Direct(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject& track, ScriptObject& instance, float time)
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
                GiveBack(m, state, *player, old, now.transition);
                Show(m, *player, *camera, { now.transition });
                old = camera;
                Field<bool>(m, *player, u"bClientSimulatingViewTarget") = Flag(m, track, u"bSimulateCameraCutsOnClients");
                Field<ScriptObject*>(m, *player, u"ControllingDirTrackInst") = &instance;
                m.Tell(*player, u"NotifyDirectorControl", true);
            }
            else if (old)
            {
                GiveBack(m, state, *player, old, now.transition);
                NoLonger(m, *player);
            }
        }

        // 825DEEC8
        void EndDirect(ScriptMachine& m, EngineState& state, ScriptObject& instance)
        {
            if (ScriptObject* player = PlayerOf(m, ActorOf(m, GroupOf(m, instance))))
            {
                GiveBack(m, state, *player, Field<ScriptObject*>(m, instance, u"OldViewTarget"), 0.0f);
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

        // The film's own volume: 825D36C8, 825D7CC8
        void Overall(ScriptMachine& m, ScriptObject* film, float time, float& volume, float& pitch)
        {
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

            Overall(m, film, time, volume, pitch);
            if (sound())
            {
                Field<float>(m, *sound(), u"VolumeMultiplier") = volume;
                Field<float>(m, *sound(), u"PitchMultiplier") = pitch;
                Field<float>(m, *sound(), u"SubtitlePriority") = Flag(m, track, u"bSuppressSubtitles") ? 0.0f : 10000.0f;
            }
            before = time;
        }

        // 825E1A78, 82C54010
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

        // 82C54F98: a line of the game's texts is heard
        void SayLine(ScriptMachine& m, EngineState& state, ScriptObject& group, ScriptObject& instance, const Members& line)
        {
            const auto sound = [&]() -> ScriptObject*& { return Field<ScriptObject*>(m, instance, u"PlayAudioComp"); };
            if (sound())
                HaltSound(m, state, *sound());
            ScriptObject* like = m.Use(line.Get<ScriptObject*>(u"SoundCue"));
            if (!like && !state.text_manager)
                throw ScriptError("a line that people say without anything that keeps the texts");
            if (!like && !(like = m.Use(Field<ScriptObject*>(m, *m.Use(state.text_manager), u"DefaultSpeechCue"))))
                return;
            ScriptObject* const cue = m.MakeObject(m.Program().Find(u"Engine.SoundCue"), state.transient, {}, like);
            if (!cue)
                return;
            if (!sound())
            {
                ScriptObject* const actor = ActorOf(m, group);
                sound() = MakeSound(m, state, cue, actor, false, false);
                if (sound() && (!actor || Is(m, *Field<ScriptObject*>(m, group, u"Group"), u"Engine.InterpGroupDirector")))
                    Field<bool>(m, *sound(), u"bAllowSpatialization") = false;
            }
            if (!sound())
                return;
            if (ScriptObject* const wave = m.Use(line.Get<ScriptObject*>(u"Sound")))
            {
                HaltSound(m, state, *sound());
                Field<ScriptObject*>(m, *sound(), u"SoundCue") = cue;
                SetSoundWave(m, *sound(), m.NameFrom(u"SpeechSoundCueWave"), wave);
                Field<float>(m, *cue, u"Duration") = Field<float>(m, *wave, u"Duration");
            }
            StartSound(m, state, *sound());
        }

        // 82C54958: what is said in a film, and shown as text
        void PlaySpeech(ScriptMachine& m, EngineState& state, ScriptObject* film, ScriptObject& group, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            const ScriptArray& all = Field<ScriptArray>(m, track, u"Speeches");
            if (all.count <= 0)
                return;
            const auto begun = [&](float until) {
                int32_t i = -1;
                while (i < all.count - 1 && !(InList(m, track, u"Speeches", all, i + 1).Get<float>(u"Time") >= until))
                    i++;
                return i;
            };
            float &before = Field<float>(m, instance, u"LastUpdatePosition"), volume = 1.0f, pitch = 1.0f;
            if (time > before && !jump)
            {
                const int32_t last = begun(before), now = begun(time);
                if (const auto louder = CurveOf<Vector>(m, track, u"VectorTrack"); Inside(m, track, u"VectorTrack").Get<ScriptArray>(u"Points").count > 0)
                {
                    const Vector by = At(louder, time, Vector{ 1.0f, 1.0f, 1.0f });
                    volume = by.x, pitch = by.y;
                }
                if (last != now)
                {
                    const Members key = InList(m, track, u"Speeches", all, std::max(now, 0)); // 82C54868
                    const std::u16string& id = key.Get<std::u16string>(u"SpeechID");
                    const ScriptName name = id.empty() ? ScriptName{} : m.NameFrom(id);
                    if (const std::optional<Members> line = LineNamed(m, state, name)) // 82C54F18
                    {
                        ScriptObject* const wave = m.Use(line->Get<ScriptObject*>(u"Sound"));
                        if (wave)
                            SayLine(m, state, group, instance, *line);
                        if (const size_t length = line->Get<std::u16string>(u"Text").size(); !Flag(m, track, u"bSuppressSubtitles") && length > 0)
                        {
                            float seconds = key.Get<float>(u"SubtitleDuration");
                            if (!(double(seconds) > 1e-8)) // 82C54DF8
                                seconds = wave ? float(double(Field<float>(m, *wave, u"Duration")) * 1.25 + 0.5) : MulAdd(float(length), 0x1.99999ap-5f, 0.5f);
                            if (ScriptObject* const notices = Notices(m, state))
                                ShowSubtitle(m, state, *notices, name, seconds, 0.0f);
                        }
                    }
                }
            }
            Overall(m, film, time, volume, pitch);
            ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, instance, u"PlayAudioComp"));
            if (sound)
            {
                Field<float>(m, *sound, u"VolumeMultiplier") = volume;
                Field<float>(m, *sound, u"PitchMultiplier") = pitch;
                Field<float>(m, *sound, u"SubtitlePriority") = Flag(m, track, u"bSuppressSubtitles") ? 0.0f : 10000.0f;
            }
            if (film && Flag(m, track, u"bSyncMatineeToThisTrack") && Flag(m, *film, u"bSyncToAudioTrack"))
                Field<ScriptObject*>(m, *film, u"SyncAudioComp") = sound;
            before = time;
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

        // Functions 516 and 520 of a component: what one of its parts is painted with, and with what it shall be
        ScriptObject* PaintOfPart(ScriptMachine& m, EngineState& state, ScriptObject& shape, int32_t part)
        {
            if (Is(m, shape, u"Engine.StaticMeshComponent"))
                return PaintOf(m, state, shape, part);
            if (Is(m, shape, u"Engine.SkeletalMeshComponent"))
                return MaterialOf(m, shape, part);
            if (Is(m, shape, u"Engine.DecalComponent")) // 823AADC0
                return part == 0 ? m.Use(Field<ScriptObject*>(m, shape, u"DecalMaterial")) : nullptr;
            throw NotWritten("a film that changes the material of something else");
        }
        void PaintPart(ScriptMachine& m, EngineState& state, ScriptObject& shape, int32_t part, ScriptObject& material)
        {
            if (!Is(m, shape, u"Engine.DecalComponent"))
                return PaintMesh(m, state, shape, part, &material); // 8244C810
            if (part == 0) // 823AADD8
                Field<ScriptObject*>(m, shape, u"DecalMaterial") = &material, MarkComponent(m, state, shape, Change::Everything);
        }

        // Function 512 of a component: how many parts of it have a material of their own
        int32_t PartsOf(ScriptMachine& m, const EngineState& state, ScriptObject& shape)
        {
            if (Is(m, shape, u"Engine.SkeletalMeshComponent"))
                return MaterialCount(m, shape);
            if (Is(m, shape, u"Engine.DecalComponent")) // 82A84CA8
                return 1;
            if (Is(m, shape, u"Engine.LensFlareComponent"))
                throw NotWritten("a film that looks for a material on a lens flare"); // 828E69C0
            if (!Is(m, shape, u"Engine.StaticMeshComponent"))
                return 0;
            const auto mesh = state.meshes.find(Field<ScriptObject*>(m, shape, u"StaticMesh")); // 82745830
            return mesh == state.meshes.end() ? 0 : int32_t(mesh->second.parts.size());
        }

        // 82602110: which parts of a level's things have a material, or a copy of it that the running game has made
        void FindUsers(ScriptMachine& m, EngineState& state, const Level& level, const Members& of)
        {
            const ScriptObject* const wanted = of.Get<ScriptObject*>(u"TargetMaterial");
            ScriptArray& users = of.Get<ScriptArray>(u"AffectedMaterialRefs");
            for (ScriptObject* const actor : level.actors)
            {
                if (!actor || Flag(m, *actor, u"bDeleteMe"))
                    continue;
                for (ScriptObject* const shape : All(m, *actor, u"AllComponents"))
                {
                    if (!shape || !Is(m, *shape, u"Engine.PrimitiveComponent"))
                        continue;
                    const int32_t parts = PartsOf(m, state, *shape);
                    for (int32_t i = 0; i < parts; i++)
                    {
                        ScriptObject* const now = PaintOfPart(m, state, *shape, i);
                        const bool copy = now && now != wanted && !now->stored && Is(m, *now, u"Engine.MaterialInstanceConstant") && Field<ScriptObject*>(m, *now, u"Parent") == wanted;
                        if (now != wanted && !copy)
                            continue;
                        InsertInArray(of.ElementOf(u"AffectedMaterialRefs"), users, users.count, 1);
                        const Members one = of.InList(u"AffectedMaterialRefs", users.count - 1);
                        one.Get<ScriptObject*>(u"Primitive") = shape, one.Get<int32_t>(u"MaterialIndex") = i;
                    }
                }
            }
        }

        // 825E1FE0: the materials of a track, and who has them. `actor`: one that stands for another material, if the group has such a one
        void FindMaterials(ScriptMachine& m, EngineState& state, ScriptObject& track, ScriptObject* actor)
        {
            const Level* level = nullptr; // 825EAA68
            for (const Level& one : state.levels)
                if (one.object && track.path.starts_with(one.object->path + u'.'))
                    level = &one;
            const ScriptArray& all = Field<ScriptArray>(m, track, u"Materials");
            ScriptObject* const more = actor && Is(m, *actor, u"Engine.MaterialInstanceActor") ? Field<ScriptObject*>(m, *actor, u"MatInst") : nullptr;
            bool known = !more;
            for (int32_t i = 0; i < all.count && !known; i++)
                known = InList(m, track, u"Materials", all, i).Get<ScriptObject*>(u"TargetMaterial") == more;
            if (!known)
            {
                InsertInArray(ElementOf(m, track, u"Materials"), Field<ScriptArray>(m, track, u"Materials"), all.count, 1);
                const Members added = InList(m, track, u"Materials", all, all.count - 1);
                added.Get<ScriptObject*>(u"TargetMaterial") = more;
                if (level)
                    FindUsers(m, state, *level, added);
            }
            bool& renew = Field<bool>(m, track, u"bNeedsMaterialRefsUpdate");
            for (int32_t i = 0; renew && i < all.count; i++)
            {
                const Members of = InList(m, track, u"Materials", all, i);
                ResizeArray(of.ElementOf(u"AffectedMaterialRefs"), of.Get<ScriptArray>(u"AffectedMaterialRefs"), 0);
                if (level)
                    FindUsers(m, state, *level, of);
            }
            renew = false;
        }

        // 825E23E0: what uses the track's materials gets copies of them that can change
        void StartMaterial(ScriptMachine& m, EngineState& state, ScriptObject& track, ScriptObject& instance)
        {
            FindMaterials(m, state, track, ActorOf(m, GroupOf(m, instance)));
            const ScriptArray &wanted = Field<ScriptArray>(m, track, u"Materials"), &all = Field<ScriptArray>(m, instance, u"MICInfos");
            Empty(m, instance, u"MICInfos");
            ResizeArray(ElementOf(m, instance, u"MICInfos"), Field<ScriptArray>(m, instance, u"MICInfos"), wanted.count);
            for (int32_t i = 0; i < wanted.count; i++)
            {
                const Members of = InList(m, track, u"Materials", wanted, i), to = InList(m, instance, u"MICInfos", all, i);
                const int32_t users = of.Get<ScriptArray>(u"AffectedMaterialRefs").count;
                ScriptArray& own = to.Get<ScriptArray>(u"MICs");
                ResizeArray(to.ElementOf(u"MICs"), own, users);
                for (int32_t k = 0; k < users; k++)
                {
                    const Members user = of.InList(u"AffectedMaterialRefs", k);
                    ScriptObject* const shape = m.Use(user.Get<ScriptObject*>(u"Primitive"));
                    const int32_t part = user.Get<int32_t>(u"MaterialIndex");
                    ScriptObject* const now = shape ? PaintOfPart(m, state, *shape, part) : nullptr;
                    if (!now)
                        continue;
                    ScriptObject* copy = now;
                    if (now->stored || !Is(m, *now, u"Engine.MaterialInstanceConstant")) // no copy that was made while the game goes on
                    {
                        copy = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), &instance, {}, nullptr);
                        if (!copy)
                            throw ScriptError("a material that cannot be made");
                        Field<ScriptObject*>(m, *copy, u"Parent") = now; // 82424E80
                        PaintPart(m, state, *shape, part, *copy);
                    }
                    reinterpret_cast<ScriptObject**>(own.data)[k] = copy;
                }
            }
        }

        void ChangeMaterial(ScriptMachine& m, ScriptObject& track, ScriptObject& instance, float time) // 825E22D0
        {
            const bool colours = Is(m, track, u"Engine.InterpTrackVectorMaterialParam"); // 825E2AB8
            const float value = colours ? 0.0f : At(CurveOf<float>(m, track, u"FloatTrack"), time, 0.0f);
            const Vector colour = colours ? At(CurveOf<Vector>(m, track, u"VectorTrack"), time, Vector{}) : Vector{};
            const ScriptName name = Field<ScriptName>(m, track, u"ParamName");
            const ScriptArray& all = Field<ScriptArray>(m, instance, u"MICInfos");
            for (int32_t i = 0; i < all.count; i++)
            {
                const ScriptArray& own = InList(m, instance, u"MICInfos", all, i).Get<ScriptArray>(u"MICs");
                for (int32_t k = 0; k < own.count; k++)
                    if (ScriptObject* const material = m.Use(Steps::At(own, k)))
                    {
                        if (colours)
                            SetMaterialColour(m, *material, name, { colour.x, colour.y, colour.z, 1.0f });
                        else
                            SetMaterialNumber(m, *material, name, value);
                    }
            }
        }

        float LastTick(ScriptMachine& m, const EngineState& state) // how long the world's last turn was
        {
            ScriptObject* const world = WorldInfo(state);
            if (!world)
                throw ScriptError("a film without a world");
            return Field<float>(m, *world, u"DeltaSeconds");
        }

        // Faces: the animation of a face that begins at a time
        struct Line
        {
            std::u16string group, name;
            ScriptObject* sound = nullptr;
            float begins = 0;
            bool operator==(const Line& o) const { return Folded(group) == Folded(o.group) && Folded(name) == Folded(o.name) && begins == o.begins && sound == o.sound; }
        };
        Line LineAt(ScriptMachine& m, ScriptObject& track, float time) // 825E4098
        {
            const ScriptArray &all = Field<ScriptArray>(m, track, u"FaceFXSeqs"), &sounds = Field<ScriptArray>(m, track, u"FaceFXSoundCueKeys");
            const auto begins = [&](int32_t i) { return InList(m, track, u"FaceFXSeqs", all, i).Get<float>(u"StartTime"); };
            if (all.count == 0 || time < begins(0))
                return {};
            int32_t i = 0;
            while (i + 1 < all.count && !(begins(i + 1) > time))
                i++;
            const Members one = InList(m, track, u"FaceFXSeqs", all, i);
            return { one.Get<std::u16string>(u"FaceFXGroupName"), one.Get<std::u16string>(u"FaceFXSeqName"),
                     i < sounds.count ? InList(m, track, u"FaceFXSoundCueKeys", sounds, i).Get<ScriptObject*>(u"FaceFXSoundCue") : nullptr, begins(i) };
        }

        // 825E5700: the actor's face learns the track's animations
        void StartFace(ScriptMachine& m, EngineState& state, ScriptObject& track, ScriptObject& instance)
        {
            ScriptObject& group = GroupOf(m, instance);
            if (ScriptObject* const actor = ActorOf(m, group))
            {
                const ScriptFunction* const f = m.FindFunction(*actor, m.NameFrom(u"GetActorFaceFXAsset"));
                if (!f || !f->result || f->result->element_size != sizeof(ScriptObject*))
                    throw ScriptError("an actor that cannot say what its face is");
                ScriptObject* face = nullptr;
                m.Event(*actor, *f, {}, {}, reinterpret_cast<std::byte*>(&face));
                if ((face = m.Use(face)))
                    for (ScriptObject* const set : All(m, track, u"FaceFXAnimSets"))
                        if (set)
                            MountFaceSet(m, state, *face, set);
            }
            ScriptObject* const film = FilmOf(m, group);
            if (!film)
                throw ScriptError("a face in no film");
            Field<float>(m, instance, u"LastUpdatePosition") = Field<float>(m, *film, u"Position");
            Field<bool>(m, instance, u"bFirstUpdate") = true;
        }

        // 825E43F8
        void MoveFaceOf(ScriptMachine& m, EngineState& state, ScriptObject* film, ScriptObject& group, ScriptObject& track, ScriptObject& instance, float time, bool jump)
        {
            ScriptObject* const actor = ActorOf(m, group);
            if (!actor)
                return;
            float& before = Field<float>(m, instance, u"LastUpdatePosition");
            if (time > before && !jump)
            {
                const Line last = LineAt(m, track, before), now = LineAt(m, track, time);
                bool& first = Field<bool>(m, instance, u"bFirstUpdate");
                if ((first && !now.name.empty()) || !(last == now))
                {
                    m.AskWith(*actor, u"PlayActorFaceFXAnim", static_cast<ScriptObject*>(nullptr), now.group, now.name, now.sound);
                    first = false;
                }
                if (film && Flag(m, *film, u"bSyncToAudioTrack") && Field<ScriptObject*>(m, *film, u"SyncAudioComp") && !now.name.empty() && Is(m, *actor, u"Engine.Pawn"))
                    if (ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *actor, u"Mesh"))) // the film leads the face itself from now on
                        ShowFaceAt(m, state, *mesh, now.name, now.group, MulAdd(LastTick(m, state), 0.5f, time - now.begins));
            }
            before = time;
        }

        // What each class of tracks does, by the original's functions 332 of a track and 292 and 296 of its instance.
        enum class Kind { Nothing, Move, Event, Visibility, Property, Director, Fade, ColorScale, Slomo, Sound, Animation, Material, Face, Speech, Teleport, CameraPath, Switch, Replay, Effect, Weight };
        Kind KindOf(ScriptMachine& m, ScriptObject& track)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, track, cls); };
            constexpr std::pair<const char16_t*, Kind> kOthers[] = { { u"SHGame.InterpTrackTeleport", Kind::Teleport }, { u"SHGame.InterpTrackCameraPath", Kind::CameraPath }, { u"Engine.InterpTrackToggle", Kind::Switch },
                { u"Engine.InterpTrackParticleReplay", Kind::Replay }, { u"Engine.InterpTrackFloatParticleParam", Kind::Effect }, { u"Engine.InterpTrackMorphWeight", Kind::Weight }, { u"Engine.InterpTrackSkelControlScale", Kind::Weight },
                { u"Engine.InterpTrackVectorMaterialParam", Kind::Material }, { u"Engine.InterpTrackLinearColorProp", Kind::Property } };
            for (const auto& [cls, kind] : kOthers)
                if (is(cls))
                    return kind;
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
            if (is(u"Engine.InterpTrackFloatMaterialParam"))
                return Kind::Material;
            if (is(u"Engine.InterpTrackFaceFX"))
                return Kind::Face;
            if (is(u"SHGame.InterpTrackSpeech"))
                return Kind::Speech;
            const std::u16string name = m.Program().Name(track.type->id);
            throw NotWritten("a film's " + std::string(name.begin(), name.end()));
        }

        // The tracks of a group's instance, each with its own instance
        template <typename Use> void EachTrack(ScriptMachine& m, ScriptObject& group, const Use& use, bool ends = false)
        {
            ScriptObject* definition = Field<ScriptObject*>(m, group, u"Group");
            if (!definition)
                throw ScriptError("an instance of no group");
            const std::vector<ScriptObject*> tracks = All(m, *definition, u"InterpTracks"), instances = All(m, group, u"TrackInst");
            for (size_t i = 0; i < (ends ? instances : tracks).size(); i++)
            {
                if (i >= tracks.size() || !tracks[i] || i >= instances.size() || !instances[i])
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
                case Kind::Move: StartMove(m, state, *track, *made, false); break;
                case Kind::CameraPath: // 82B425A0
                    StartMove(m, state, *track, *made, false);
                    [[fallthrough]];
                case Kind::Teleport: KeepPlace(m, *made); break;
                case Kind::Event: // 82C53FF8
                case Kind::Sound:
                case Kind::Speech:
                case Kind::Animation:
                    if (ScriptObject* film = FilmOf(m, group))
                        Field<float>(m, *made, u"LastUpdatePosition") = Field<float>(m, *film, u"Position");
                    break;
                case Kind::Slomo: // 825DF420
                    if (ScriptObject* world = WorldToSlow(m, state, *made))
                        Field<float>(m, *made, u"OldTimeDilation") = Field<float>(m, *world, u"TimeDilation");
                    break;
                case Kind::Property: StartProperty(m, *track, *made, !Is(m, *track, u"Engine.InterpTrackColorProp") && !Is(m, *track, u"Engine.InterpTrackLinearColorProp")); break;
                case Kind::Material: StartMaterial(m, state, *track, *made); break;
                case Kind::Face: StartFace(m, state, *track, *made); break;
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
                case Kind::Director: EndDirect(m, state, instance); break;
                case Kind::Material: Empty(m, instance, u"MICInfos"); break; // 825E9458
                case Kind::Face: // 825E57E0
                    if (ScriptObject* const actor = ActorOf(m, group))
                        m.Event(*actor, u"StopActorFaceFXAnim");
                    break;
                case Kind::Fade: EndFade(m, track, instance); break;
                case Kind::Speech:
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
            }, true); // one that has ended already has no instances, and may end again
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
                    if (kind == Kind::Property || kind == Kind::Material) // function 288; 825E2878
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
                case Kind::Director: return Direct(m, state, *film, track, instance, time);
                case Kind::Material: return ChangeMaterial(m, track, instance, time);
                case Kind::Switch: return Switch(m, state, film, track, instance, time, jump);
                case Kind::Replay: return Replay(m, state, film, track, instance, time, jump);
                case Kind::Effect: // 825E1B18
                    if (ScriptObject* const emitter = As(m, ActorOf(m, group), u"Engine.Emitter"))
                        if (ScriptObject* const effect = m.Use(Field<ScriptObject*>(m, *emitter, u"ParticleSystemComponent")))
                            SetEffectNumber(m, *effect, Field<ScriptName>(m, track, u"ParamName"), At(CurveOf<float>(m, track, u"FloatTrack"), time, 0.0f));
                    return;
                case Kind::Weight: // 825E59F8, 825E5C08
                    if (ScriptObject* const actor = ActorOf(m, group))
                    {
                        const bool morph = Is(m, track, u"Engine.InterpTrackMorphWeight");
                        m.Tell(*actor, morph ? u"SetMorphWeight" : u"SetSkelControlScale", Field<ScriptName>(m, track, morph ? u"MorphNodeName" : u"SkelControlName"), At(CurveOf<float>(m, track, u"FloatTrack"), time, 0.0f));
                    }
                    return;
                case Kind::Face: return MoveFaceOf(m, state, film, group, track, instance, time, jump);
                case Kind::Fade: return FadeTo(m, state, track, instance, time, jump);
                case Kind::Sound: return PlaySounds(m, state, film, group, track, instance, time, jump);
                case Kind::Speech: return PlaySpeech(m, state, film, group, track, instance, time, jump);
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
        void RestartMoves(ScriptMachine& m, const EngineState& state, ScriptObject& film)
        {
            if (!Field<ScriptObject*>(m, film, u"InterpData"))
                return;
            for (ScriptObject* group : All(m, film, u"GroupInst"))
                EachTrack(m, *group, [&](ScriptObject& track, ScriptObject& instance) {
                    if (Is(m, instance, u"Engine.InterpTrackInstMove"))
                        StartMove(m, state, track, instance, true);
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
                    RestartMoves(m, state, film);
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

        void AddGroup(ScriptMachine& m, EngineState& state, ScriptObject& film, const char16_t* cls, ScriptObject& definition, ScriptObject* actor)
        {
            ScriptObject* const made = m.MakeObject(m.Program().Find(cls), &film, {}, nullptr, kTransactional);
            if (!made)
                throw ScriptError("a film's group that cannot be made");
            Append(m, film, u"GroupInst", made);
            StartGroup(m, state, *made, definition, actor);
        }

        // 825D60D8: a film that plays already also counts for a player who comes
        void AddPlayer(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject* player)
        {
            ScriptObject* const data = m.Use(Field<ScriptObject*>(m, film, u"InterpData"));
            if (!player || !data || Field<ScriptArray>(m, film, u"GroupInst").count <= 0 || !state.playing)
                return;
            for (ScriptObject* const group : All(m, *data, u"InterpGroups"))
            {
                if (!group || !Is(m, *group, u"Engine.InterpGroupDirector"))
                    continue;
                const std::vector<ScriptObject*> there = All(m, film, u"GroupInst");
                const bool known = std::ranges::any_of(there, [&](ScriptObject* one) { return Field<ScriptObject*>(m, *one, u"Group") == group && Field<ScriptObject*>(m, *one, u"GroupActor") == player; });
                if (!known && IsFor(m, state, film, *player))
                    AddGroup(m, state, film, u"Engine.InterpGroupInstDirector", *group, player);
            }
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
            const auto make = [&](const char16_t* cls, ScriptObject& definition, ScriptObject* actor) { AddGroup(m, state, film, cls, definition, actor); };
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
            bool ends = false, heard = false;
            float to = 0;
            if (ScriptObject* const sound = Flag(m, film, u"bSyncToAudioTrack") ? m.Use(Field<ScriptObject*>(m, film, u"SyncAudioComp")) : nullptr)
            {
                ends = Flag(m, film, u"bRequestToSkip");
                if (const std::optional<float> at = state.audio && state.where_in_sound ? state.where_in_sound(*sound) : std::nullopt)
                {
                    heard = true;
                    to = MulAdd(LastTick(m, state), 0.5f, *at);
                    float& last = Field<float>(m, film, u"PrevPlaybackTime");
                    ends = ends || ((!Flag(m, *sound, u"bWasPlaying") || Flag(m, *sound, u"bFinished")) && Field<float>(m, film, u"Position") > 0.0f) || *at < last;
                    last = *at;
                }
            }
            const float rate = Field<float>(m, film, u"PlayRate"), now = Field<float>(m, film, u"Position"), length = Field<float>(m, *data, u"InterpLength");
            const bool loops = Flag(m, film, u"bLooping");
            bool looped = false, over = false;
            if (heard)
                ;
            else if (!Flag(m, film, u"bReversePlayback"))
            {
                to = MulAdd(rate, seconds, now);
                if (to > length)
                {
                    if (loops)
                    {
                        SetPosition(m, state, film, length, false, false);
                        if (Flag(m, film, u"bNoResetOnRewind"))
                            RestartMoves(m, state, film);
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
            if (over || ends)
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

    bool MoveAlong(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& track, ScriptObject& instance, float time, float seconds)
    {
        const auto now = [&] { return Place{ Field<Vector>(m, actor, u"Location"), Field<Rotator>(m, actor, u"Rotation") }; };
        const Place before = now();
        constexpr uint8_t kLooks = 1, kByItself = 2; // of EInterpTrackMoveRotMode
        const uint8_t turns = Field<uint8_t>(m, track, u"RotMode");
        Place to = before;
        if (Is(m, track, u"SHGame.InterpTrackTeleport"))
            to = AfterTeleports(m, track, instance, before, time);
        else if (CurveOf<Vector>(m, track, u"EulerTrack").points.count == 0) // 825DAC78
            return false;
        else
        {
            to = InWorld(m, state, track, instance, KeyPlace(m, track, time));
            if (turns == kByItself)
                to.turned = before.turned;
            else if (const ScriptName group = Field<ScriptName>(m, track, u"LookAtGroupName"); turns == kLooks && group != ScriptName{})
            {
                ScriptObject *const film = FilmOf(m, GroupOf(m, instance)), *other = nullptr;
                if (!film)
                    throw ScriptError("something that looks at a part of no film");
                for (ScriptObject* const one : All(m, *film, u"GroupInst")) // 825D66E8
                    if (Field<ScriptName>(m, *m.Use(Field<ScriptObject*>(m, *m.Use(one), u"Group")), u"GroupName") == group)
                    {
                        other = ActorOf(m, *one);
                        break;
                    }
                if (other && Is(m, *other, u"Engine.PlayerController"))
                    if (ScriptObject* const pawn = m.Use(Field<ScriptObject*>(m, *other, u"Pawn")))
                        other = pawn;
                if (other)
                {
                    const Vector there = Field<Vector>(m, *other, u"Location");
                    Vector way{ there.x - before.at.x, there.y - before.at.y, there.z - before.at.z };
                    if (const float squares = MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x)); squares < 0x1.5798eep-27f)
                        way = {};
                    else if (squares != 1.0f)
                    {
                        const float scale = float(1.0 / std::sqrt(double(squares)));
                        way = { scale * way.x, scale * way.y, scale * way.z };
                    }
                    to.turned = ToRotator(way);
                }
            }
        }
        MoveActor(m, state, actor, { to.at.x - before.at.x, to.at.y - before.at.y, to.at.z - before.at.z }, to.turned);
        if (turns == kByItself)
            TurnByItself(m, state, actor, seconds);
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
        const bool moved = !(before.turned == after.turned) || !(before.at == after.at);
        if (ScriptObject* base = Field<ScriptObject*>(m, actor, u"Base"))
        {
            const Matrix relative = Matrix::FromRotationAndOrigin(after.turned, after.at) * BaseOf(m, state, actor, *base).Inverse();
            Field<Vector>(m, actor, u"RelativeLocation") = { relative.m[3][0], relative.m[3][1], relative.m[3][2] };
            Field<Rotator>(m, actor, u"RelativeRotation") = relative.ToRotator();
        }
        return moved;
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
        const float time = Applies(m, *by.track, by.film) ? Field<float>(m, *by.film, u"Position") : 0.0f;
        moved = MoveAlong(m, state, actor, *by.track, *by.instance, time, seconds);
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
        ShowElsewhere(m, state, film);
    }

    void ShowElsewhere(ScriptMachine& m, EngineState& state, ScriptObject& film)
    {
        if (Flag(m, film, u"bClientSideOnly") || Field<uint8_t>(m, *WorldInfo(state), u"NetMode") == 3)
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

    void JumpInFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float to, bool jump)
    {
        constexpr uint8_t kInterpolating = 7; // Physics
        const bool runs = Flag(m, film, u"bActive");
        if (!runs)
            Prepare(m, state, film);
        SetPosition(m, state, film, to, false, jump);
        for (ScriptObject** const place : Objects(m, state, film, nullptr))
        {
            ScriptObject* const actor = As(m, *place, u"Engine.Actor");
            if (!actor || Flag(m, *actor, u"bDeleteMe") || Field<uint8_t>(m, *actor, u"Physics") != kInterpolating)
                continue;
            AppendNew(m, *actor, u"LatentActions", &film);
            const ScriptArray& steps = Field<ScriptArray>(m, *actor, u"LatentActions");
            int32_t which = 0;
            while (At(steps, which) != &film)
                which++;
            ScriptObject* const world = m.Use(Field<ScriptObject*>(m, *actor, u"WorldInfo"));
            if (!world)
                throw ScriptError("an actor of no world that a film moves");
            Interpolate(m, state, *actor, Field<float>(m, *world, u"DeltaSeconds")); // function 568
            RemoveFromArray(ElementOf(m, *actor, u"LatentActions"), Field<ScriptArray>(m, *actor, u"LatentActions"), which, 1);
        }
        if (!runs)
            Forget(m, state, film);
        UpdateCopy(m, film);
    }

    void LeaveOutFilms(ScriptMachine& m, EngineState& state, ScriptObject& controller, float seconds)
    {
        constexpr float kLast = 0.1f; // of a film, that is still to be seen
        if (!Flag(m, controller, u"bCinematicMode"))
            return;
        std::vector<ScriptObject*> films;
        for (const auto* const some : { &m.World().Objects(), &m.World().Made() })
            for (const ScriptObject& one : *some)
                if (one.type && !one.is_template && !one.pending_kill && m.Program().IsA(one.type->id, m.Program().Find(u"Engine.SeqAct_Interp")))
                    films.push_back(const_cast<ScriptObject*>(&one));
        bool any = false;
        for (ScriptObject* const film : films)
        {
            if (!Flag(m, *film, u"bIsPlaying") || !Flag(m, *film, u"bIsSkippable")) // it also asks whether somebody on another machine sees the film
                continue;
            if (Flag(m, *film, u"bSyncToAudioTrack") && Field<ScriptObject*>(m, *film, u"SyncAudioComp"))
                Field<bool>(m, *film, u"bRequestToSkip") = true;
            for (int32_t i = 0; i < Field<ScriptArray>(m, *film, u"GroupInst").count; i++)
            {
                if (ActorOf(m, *At(Field<ScriptArray>(m, *film, u"GroupInst"), i)) != &controller)
                    continue;
                const float end = Field<float>(m, *m.Use(Field<ScriptObject*>(m, *film, u"InterpData")), u"InterpLength") - kLast, now = Field<float>(m, *film, u"Position");
                if (now < end && now >= seconds)
                    JumpInFilm(m, state, *film, end, true), any = true; // and tells listeners of event 52, of which there are none
            }
        }
        if (ScriptObject* const game = any && state.playing ? m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game")) : nullptr)
            m.Tell(*game, u"MatineeCancelled"); // 826A2DD0
    }

    void AddPlayerToFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, ScriptObject* player) { AddPlayer(m, state, film, player); }

    void ResumeFilm(ScriptMachine& m, EngineState& state, ScriptObject& film)
    {
        if (!Flag(m, film, u"bIsPlaying"))
            return;
        Prepare(m, state, film);
        const ScriptArray& actors = Field<ScriptArray>(m, film, u"LatentActors");
        for (int32_t i = 0; i < actors.count; i++)
            if (ScriptObject* const actor = m.Use(Steps::At(actors, i)))
                Append(m, *actor, u"LatentActions", &film); // also if it is there already, as when the world begins anew
        ShowElsewhere(m, state, film);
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

    void ForgetFilm(ScriptMachine& m, EngineState& state, ScriptObject& film) { Forget(m, state, film); }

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
    void UpdateFilmGroup(ScriptMachine& m, EngineState& state, ScriptObject& group, float time, bool jump) { UpdateGroup(m, state, group, time, false, jump); }
    ScriptObject* FilmActorOf(ScriptMachine& m, ScriptObject& group) { return ActorOf(m, group); }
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
