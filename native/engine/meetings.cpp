#include "meetings.h"

#include "aims.h"
#include "animation_stages.h"
#include "blow_hits.h"
#include "character_parts.h"
#include "bone_meshes.h"
#include "components.h"
#include "engine.h"
#include "fragments.h"
#include "particles.h"
#include "pickups.h"
#include "police_cars.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "surfaces.h"
#include "weapon_breaks.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kOnComponent = 0x20C00;
        constexpr float kUnit = 0x1.5798eep-27f; // what is shorter than its root has no direction

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something that ran into something without a part that it needs");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector Times(const Vector& a, float by) { return { a.x * by, a.y * by, a.z * by }; }

        // The original adds up its products in different orders, and rounds each time.
        float YZX(const Vector& a, const Vector& b) { return MulAdd(a.x, b.x, MulAdd(a.z, b.z, a.y * b.y)); }
        float YXZ(const Vector& a, const Vector& b) { return MulAdd(a.z, b.z, MulAdd(a.x, b.x, a.y * b.y)); }
        float ZXY(const Vector& a, const Vector& b) { return MulAdd(a.y, b.y, MulAdd(a.x, b.x, a.z * b.z)); }
        Vector OfLengthOne(const Vector& v, float square)
        {
            return square > kUnit ? Times(v, float(1.0 / std::sqrt(double(square)))) : Vector{};
        }
        Vector FlatUnit(const Vector& v) // 82C167E8
        {
            const float square = MulAdd(v.y, v.y, v.x * v.x);
            if (square == 1.0f)
                return { v.x, v.y, 0.0f };
            if (square < kUnit)
                return {};
            const float by = float(1.0 / std::sqrt(double(square)));
            return { v.x * by, v.y * by, 0.0f };
        }

        // How fast something was when they met: as its body was before, or else as the body is now at that place
        Vector SpeedBefore(ScriptMachine& m, const SolidSide& side, const Vector& there)
        {
            if (ScriptObject* const body = side.component ? FirstBody(m, *side.component) : nullptr)
                if (const Vector& before = Field<Vector>(m, *body, u"PreviousVelocity"); before.x != 0.0f || before.y != 0.0f || before.z != 0.0f)
                    return before;
            return there;
        }
        Vector RelativeSpeed(ScriptMachine& m, const SolidSide& mine, const SolidSide& other, const SolidTouch& touch)
        {
            const Vector own = SpeedBefore(m, mine, touch.speed[0]);
            return Less(SpeedBefore(m, other, touch.speed[1]), own);
        }

        // ---- What every actor does ----

        ScriptObject* FirstMaterial(ScriptMachine& m, const EngineState& state, ScriptObject& mesh)
        {
            return Is(m, mesh, u"Engine.StaticMeshComponent") ? MaterialOfMesh(m, state, mesh, 0) : MaterialOf(m, mesh, 0);
        }

        // 82774CA8
        void TellEvents(ScriptMachine& m, EngineState& state, ScriptObject& actor, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches)
        {
            const float force = std::fabs(YZX(touches[0].normal, RelativeSpeed(m, mine, other, touches[0])));
            if (mine.actor != &actor)
                return;
            // Function 644, 8279B238: a piece of the building that comes loose. No mesh of the game allows that.
            if (ScriptObject* const c = mine.component; c && Field<bool>(m, actor, u"bWorldGeometry") && Is(m, *c, u"Engine.StaticMeshComponent"))
                if (const auto mesh = state.meshes.find(Field<ScriptObject*>(m, *c, u"StaticMesh")); mesh != state.meshes.end() && mesh->second.can_come_loose && !Field<bool>(m, *c, u"bNeverBecomeDynamic") && Field<bool>(m, *c, u"BlockRigidBody") && !Field<bool>(m, *c, u"bDisableAllRigidBody")) // 827451B8
                    throw NotWritten("a part of the building that comes loose");
            // The script's own function RigidBodyCollision, if the blow is harder than the component's ScriptRigidBodyCollisionThreshold:
            // VERIFIED_NOOP: only Engine.SVehicle has one that does anything, and HearMeeting refuses those.
            for (int32_t i = 0; i < Field<ScriptArray>(m, actor, u"GeneratedEvents").count; i++)
            {
                ScriptObject* const event = m.Use(At(Field<ScriptArray>(m, actor, u"GeneratedEvents"), i));
                if (!event || !Is(m, *event, u"Engine.SeqEvent_RigidBodyCollision") || !(force > Field<float>(m, *event, u"MinCollisionVelocity"))) // 82775038
                    continue;
                if (!MayHappen(m, state, *event, mine.actor, other.actor))
                    continue;
                GiveNumber(m, *event, u"ImpactVelocity", force);
                GivePlace(m, *event, u"ImpactLocation", touches[0].place);
            }
        }

        // ---- Things that the level lets fall (Engine.KActor): 82774390 ----

        struct Pose
        {
            Vector place;
            Rotator turned;
        };
        void Sound(ScriptMachine& m, ScriptObject& sound, const char16_t* name, float value) { SetSoundNumber(m, sound, m.NameFrom(name), value); }
        void PlaceEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect, const Pose& pose)
        {
            Field<Vector>(m, effect, u"Translation") = pose.place, Field<Rotator>(m, effect, u"Rotation") = pose.turned;
            MarkComponent(m, state, effect, Change::Place);
        }

        // A place and a direction in the space of what fell
        Vector PlaceIn(const Matrix& to, const Vector& p)
        {
            const auto along = [&](size_t k) { return MulAdd(p.x, to.m[0][k], MulAdd(p.z, to.m[2][k], p.y * to.m[1][k])) + to.m[3][k]; };
            return { along(0), along(1), along(2) };
        }
        Vector WayIn(const Matrix& to, const Vector& p)
        {
            const auto along = [&](size_t k) { return MulAdd(to.m[3][k], 0.0f, MulAdd(p.x, to.m[0][k], MulAdd(p.z, to.m[2][k], p.y * to.m[1][k]))); };
            return { along(0), along(1), along(2) };
        }

        void ThingFalls(ScriptMachine& m, EngineState& state, ScriptObject& actor, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches)
        {
            const SolidTouch& touch = touches[0];
            const auto spin = [&](const SolidSide& side) {
                ScriptObject* const body = side.component ? FirstBody(m, *side.component) : nullptr;
                const SolidWorld::Id id = body ? BodyOf(m, state, body) : 0;
                return id && !state.solid->world.IsStill(id) ? state.solid->world.SpinOf(id) : Vector{};
            };
            const Vector way = RelativeSpeed(m, mine, other, touch), turns = Less(spin(other), spin(mine)), &n = touch.normal;
            const float into = YZX(n, way);
            const float spins = float(std::sqrt(MulAdd(turns.y, turns.y, MulAdd(turns.x, turns.x, turns.z * turns.z)))) * 70.0f;
            const float hard = std::fabs(into) < spins ? spins : std::fabs(into);
            const Vector along{ way.x - n.x * into, way.y - n.y * into, way.z - n.z * into };
            const float slides = std::sqrt(MulAdd(along.y, along.y, MulAdd(along.x, along.x, along.z * along.z)));

            const Matrix to = ActorToWorld(m, actor).Inverse();
            Vector points = WayIn(to, n);
            if (const float square = MulAdd(points.x, points.x, MulAdd(points.z, points.z, points.y * points.y)); square != 1.0f)
                points = square < kUnit ? Vector{} : Times(points, float(1.0 / std::sqrt(double(square))));
            if (mine.actor != &actor)
                points = { -points.x, -points.y, -points.z };
            const Pose pose{ PlaceIn(to, touch.place), ToRotator(points) };

            const auto part = [&](const char16_t* name) { return m.Use(Field<ScriptObject*>(m, actor, name)); };
            const float now = Field<float>(m, Needed(m.Use(WorldInfo(state))), u"TimeSeconds");
            bool struck = false;
            const Members blow = Inside(m, actor, u"ImpactEffectInfo"), slide = Inside(m, actor, u"SlideEffectInfo");
            if (float& last = Field<float>(m, actor, u"LastImpactTime"); hard > blow.Get<float>(u"Threshold") && now - last > blow.Get<float>(u"ReFireDelay") && !Field<bool>(m, actor, u"bSlideActive"))
            {
                if (ScriptObject* const effect = part(u"ImpactEffectComponent"))
                {
                    PlaceEffect(m, state, *effect, pose);
                    SetEffectNumber(m, *effect, m.NameFrom(u"ImpactVel"), hard);
                    ActivateEffect(m, state, *effect, false);
                }
                // Two take turns, so that one can still be heard when the next begins
                ScriptObject *const first = part(u"ImpactSoundComponent"), *const second = part(u"ImpactSoundComponent2");
                if (first && second)
                {
                    ScriptObject& sound = state.second_impact_sound ? *first : *second;
                    state.second_impact_sound = !state.second_impact_sound;
                    Sound(m, sound, u"ImpactVel", hard);
                    StartSound(m, state, sound);
                }
                struck = true;
                last = now;
            }

            bool& sliding = Field<bool>(m, actor, u"bSlideActive");
            const bool slides_now = Field<bool>(m, actor, u"bCurrentSlide") = slides > slide.Get<float>(u"Threshold");
            ScriptObject *const effect = part(u"SlideEffectComponent"), *const sound = part(u"SlideSoundComponent");
            if (!sliding && slides_now && now - Field<float>(m, actor, u"LastSlideTime") > slide.Get<float>(u"ReFireDelay") && !struck)
            {
                if (effect)
                {
                    SetEffectNumber(m, *effect, m.NameFrom(u"SlideVel"), slides);
                    ActivateEffect(m, state, *effect, false);
                }
                if (sound)
                {
                    Sound(m, *sound, u"SlideVel", slides);
                    FadeSoundIn(m, state, *sound, 0.5f, 1.0f);
                }
                sliding = true;
            }
            if (!sliding)
                return;
            if (effect)
            {
                SetEffectNumber(m, *effect, m.NameFrom(u"SlideVel"), slides);
                PlaceEffect(m, state, *effect, pose);
            }
            if (sound)
                Sound(m, *sound, u"SlideVel", slides);
        }

        // ---- Others ----

        // 82B320F0: what somebody pushes goes along what it meets
        void PushedThingMeets(ScriptMachine& m, EngineState& state, ScriptObject& thing, const SolidSide& mine, std::span<const SolidTouch> touches)
        {
            ScriptObject* const body = mine.component ? FirstBody(m, *mine.component) : nullptr;
            if (!body)
                return;
            const SolidWorld::Id id = BodyOf(m, state, body);
            Vector& speed = Field<Vector>(m, thing, u"ContactVelocity");
            speed = id && !state.solid->world.IsStill(id) ? state.solid->world.VelocityOf(id) : Vector{};
            for (const SolidTouch& touch : touches)
            {
                const Vector& n = touch.normal;
                const float into = MulAdd(n.x, speed.x, MulAdd(n.z, speed.z, n.y * speed.y));
                speed = { speed.x - into * n.x, speed.y - n.y * into, speed.z - n.z * into };
            }
        }

        // 82C33F48: something that was thrown meets something
        void MissileMeets(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const SolidSide& other, const SolidTouch& touch)
        {
            ScriptObject &body = Part(m, pickup, u"CollisionComponent"), &item = Part(m, pickup, u"m_Item");
            Field<uint8_t>(m, pickup, u"m_State") = 3; // from now on it only falls
            Inside(m, body, u"RBCollideWithChannels").Get<bool>(u"Pawn") = false;
            RenewBodyKind(m, state, body);
            DampBones(m, state, Part(m, item, u"m_Mesh"), 0.3f, 0.4f);

            const Vector v = Field<Vector>(m, pickup, u"Velocity");
            Vector n = touch.normal;
            if (MulAdd(v.x, n.x, MulAdd(v.y, n.y, v.z * n.z)) > 0.1f)
                n = { -n.x, -n.y, -n.z };
            const Vector &at = touch.place, start{ n.x * 20.0f + at.x, at.y + n.y * 20.0f, at.z + n.z * 20.0f }, end = Less(at, Times(n, 80.0f));
            constexpr Vector kSmall{ 4.0f, 4.0f, 4.0f };
            ScriptObject* const whom = other.actor;
            ScriptObject* const creater = m.Use(Field<ScriptObject*>(m, pickup, u"m_Creater"));
            LineHit hit;
            bool wards = false;
            if (whom && Is(m, *whom, u"SHGame.SHPawn"))
                LineMeetsPerson(m, state, *whom, pickup, start, end, 0.0f, wards, hit);
            else
            {
                bool met = false;
                if (!whom)
                {
                    constexpr uint32_t kInTheWay = 0x22C04;
                    hit = WorldLine(m, state, &pickup, start, end, kSmall, kInTheWay);
                    met = hit.actor != nullptr;
                }
                else if (ScriptObject* const theirs = m.Use(Field<ScriptObject*>(m, *whom, u"CollisionComponent")))
                    met = ComponentLine(m, state, *theirs, start, end, kSmall, kOnComponent, hit);
                else
                    met = ActorLine(m, state, *whom, start, end, kSmall, kOnComponent, hit);
                if (!met)
                {
                    hit.location = at, hit.normal = n, hit.material = nullptr, hit.phys_material = touch.matter[1];
                    ScriptObject& c = Needed(m.Use(other.component));
                    if (ScriptObject* const instead = Field<ScriptObject*>(m, c, u"PhysMaterialOverride"))
                        hit.phys_material = instead;
                    else if (Is(m, c, u"Engine.MeshComponent"))
                        if (ScriptObject* const material = FirstMaterial(m, state, c))
                            hit.phys_material = MatterOfSurface(m, material);
                }
                ShowBlow(m, state, Needed(creater), Field<uint8_t>(m, item, u"m_MaterialID"), hit, hit.location, 0.0f);
            }

            ScriptObject &spec = Part(m, item, u"m_WeaponSpec"), &definition = Needed(m.Use(Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")));
            const Members how = Inside(m, spec, u"m_30Throw"), throws = Inside(m, definition, u"m_XThrow");
            Harm harm;
            constexpr uint8_t kThrown = 2;
            harm.person = creater, harm.type = how.Get<ScriptObject*>(u"m_DamageType"), harm.wards = wards;
            harm.motion = kThrown, harm.character = Inside(m, spec, u"m_30Melee").Get<uint8_t>(u"m_WpnCharacter");
            harm.amount = WholeNumber(float(std::floor(double(MulAdd(float(throws.Get<int32_t>(u"m_HitDamage")), how.Get<float>(u"m_DamageCoef"), 0.5f)))));
            harm.reaction = Field<int32_t>(m, Needed(m.DefaultObject(&Needed(m.Use(harm.type)))), u"HitReaction");
            harm.speed = touch.speed[0];
            if (whom)
                HurtSomething(m, state, *whom, harm, hit);
            BreakThrown(m, state, pickup, float(throws.Get<int32_t>(u"m_WearOut")), hit.normal);
            SetTimer(m, pickup, 2.0f, false, m.NameFrom(u"DisableCCD"));
        }

        // 82C1B548: whoever slides down a slope
        void PersonMeets(ScriptMachine& m, EngineState& state, ScriptObject& person, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches)
        {
            ScriptObject* const mesh = As(m, m.Use(Field<ScriptObject*>(m, person, u"Mesh")), u"OurGameAnim.AnimSkelMeshComponent");
            ScriptObject* const tree = mesh ? As(m, m.Use(Field<ScriptObject*>(m, *mesh, u"Animations")), u"OurGameAnim.CustomAnimTree") : nullptr;
            ScriptObject* const stage = tree ? FirstStage(m, *mesh) : nullptr;
            ScriptObject* const now = stage ? StateNow(m, *stage) : nullptr;
            if (now && Is(m, *now, u"SHGame.AnimStateSlide"))
                SlideMeets(m, state, *now, mine, other, touches);
        }

        // Function 1196 of a person, 82C167E8: what they walk against is pushed away, harder where they are faster and deeper in it
        void PersonShoves(ScriptMachine& m, EngineState& state, ScriptObject& person, const SolidSide& what, std::span<const SolidTouch> touches)
        {
            const Vector v = Field<Vector>(m, person, u"Velocity"), ahead = FlatUnit(v);
            constexpr float kPart = 0x1.74d3b8p-15f;
            const float fast = MulAdd(v.x * v.x, kPart, v.y * v.y * kPart), push = fast < 2.0f ? fast : 2.0f;
            if (fast < 0.0f || push <= 0.0f)
                return;
            SolidWorld::Id body = 0;
            if (ScriptObject* const c = what.component) // 8276F6F0
            {
                ScriptObject* const bones = Is(m, *c, u"Engine.SkeletalMeshComponent") && !Field<int32_t>(m, *c, u"bUseSingleBodyPhysics") ? Field<ScriptObject*>(m, *c, u"PhysicsAssetInstance") : nullptr;
                body = BodyOf(m, state, bones ? At(Field<ScriptArray>(m, *bones, u"Bodies"), what.body) : FirstBody(m, *c));
            }
            for (size_t i = touches.size(); i-- > 0;)
            {
                const Vector to = FlatUnit(Less(touches[i].place, Field<Vector>(m, person, u"Location")));
                if (MulAdd(to.x, ahead.x, MulAdd(to.y, ahead.y, to.z * ahead.z)) <= 0.0f)
                    continue;
                if (!body)
                    throw ScriptError("somebody who pushes something without a body");
                const Vector way = FlatUnit({ ahead.x * 2.0f + to.x, ahead.y * 2.0f + to.y, 0.0f });
                const float deep = (touches[i].depth - 8.0f) * 0.1f;
                const float strength = ((deep < 0.0f ? 0.0f : deep < 1.0f ? deep : 1.0f) + push) * Field<float>(m, person, u"RBPushStrength");
                state.solid->world.PushOn(body, Times(way, strength), touches[i].place);
            }
        }
    }

    void HearMeeting(ScriptMachine& m, EngineState& state, ScriptObject& actor, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches)
    {
        for (const char16_t* kind : { u"Engine.SVehicle", u"Engine.PhysXDestructible", u"Engine.PhysXDestructiblePart" }) // 8275A660, 82442568, 82442848
            if (Is(m, actor, kind))
                throw NotWritten("a car or something that breaks into pieces that runs into something");
        if (Is(m, actor, u"Engine.FracturedStaticMeshPart")) // as fast as both are once they have met, not before as elsewhere
            return PieceLands(m, state, actor, touches[0].place, YZX(touches[0].normal, Less(touches[0].speed[1], touches[0].speed[0])));
        if (Is(m, actor, u"SHGame.SHPoliceCarBase"))
            return PoliceCarMeets(m, state, actor, other);
        if (Is(m, actor, u"SHGame.Door")) // VERIFIED_NOOP: 82A0BD40 is an empty function
            return;
        const bool piece = Is(m, actor, u"SHGame.SHSimplePhysObject");
        if (Is(m, actor, u"SHGame.SHPawn"))
            PersonMeets(m, state, actor, mine, other, touches);
        else if (Is(m, actor, u"SHGame.PushableObject"))
            PushedThingMeets(m, state, actor, mine, touches);
        else if (piece || Is(m, actor, u"SHGame.SHPickup")) // 82C3DE70, 82C33EB8
        {
            constexpr uint8_t kFlies = 2;
            if (piece || Field<uint8_t>(m, actor, u"m_State") != kFlies)
                ShowFall(m, state, Needed(state.impacts), actor, mine, other, touches);
            else if (other.actor != Field<ScriptObject*>(m, actor, u"m_Creater"))
                MissileMeets(m, state, actor, other, touches[0]);
        }
        else
        {
            TellEvents(m, state, actor, mine, other, touches);
            if (Is(m, actor, u"Engine.KActor"))
                ThingFalls(m, state, actor, mine, other, touches);
        }
    }

    // ---- Who hears of it ----

    void TellOfMeetings(ScriptMachine& m, EngineState& state, const std::vector<Meeting>& meetings, const std::vector<Shove>& shoves)
    {
        const auto goes = [&](const ScriptObject* one) { return one && Field<bool>(m, *const_cast<ScriptObject*>(one), u"bDeleteMe"); };
        for (const Meeting& one : meetings)
        {
            if (one.touches.empty())
                continue;
            const auto& [first, second] = one.sides;
            if (one.hears[0] && first.actor && !goes(first.actor) && !goes(second.actor))
                HearMeeting(m, state, *m.Use(first.actor), first, second, one.touches);
            if (!one.hears[1] || !second.actor || goes(first.actor) || goes(second.actor))
                continue;
            std::vector<SolidTouch> theirs = one.touches; // as the second sees it. The normals stay as they are.
            for (SolidTouch& touch : theirs)
                std::swap(touch.speed[0], touch.speed[1]), std::swap(touch.matter[0], touch.matter[1]);
            HearMeeting(m, state, *m.Use(second.actor), second, first, theirs);
        }
        for (const Shove& one : shoves)
            if (one.person && !goes(one.person) && Is(m, *m.Use(one.person), u"SHGame.SHPawn"))
                PersonShoves(m, state, *one.person, one.what, one.touches);
    }

    void FindMeetings(ScriptMachine& m, EngineState& state, std::vector<Meeting>& meetings, std::vector<Shove>& shoves)
    {
        if (!state.solid)
            return;
        SolidWorld& world = state.solid->world;
        const std::vector<SolidContact> contacts = world.TakeContacts();
        if (contacts.empty())
            return;
        std::unordered_map<SolidWorld::Id, ScriptObject*> bodies;
        for (const auto& [instance, id] : state.solid->of)
            bodies.emplace(id, m.Use(const_cast<ScriptObject*>(instance)));
        struct End
        {
            ScriptObject* body = nullptr;
            SolidSide side;
            bool hears = false, pushes = false;
        };
        const auto end_of = [&](SolidWorld::Id id) {
            End r;
            const auto at = bodies.find(id);
            if (at == bodies.end())
                return r;
            r.body = at->second;
            r.side.body = -1;
            r.pushes = Field<bool>(m, *r.body, u"bPushBody");
            if (ScriptObject* const c = m.Use(Field<ScriptObject*>(m, *r.body, u"OwnerComponent")))
            {
                r.side = { m.Use(Field<ScriptObject*>(m, *c, u"Owner")), c, Field<int32_t>(m, *r.body, u"BodyIndex") };
                r.hears = Field<bool>(m, *c, u"bNotifyRigidBodyCollision");
            }
            return r;
        };
        for (const SolidContact& contact : contacts)
        {
            if (!world.Has(contact.first) || !world.Has(contact.second))
                continue;
            const std::array<End, 2> ends{ end_of(contact.first), end_of(contact.second) };
            const bool shove = ends[0].pushes || ends[1].pushes;
            if (!shove && !ends[0].hears && !ends[1].hears)
                continue;
            const auto touch_of = [&](const Vector& place) {
                SolidTouch touch{ place, contact.normal, contact.depth, {}, {} };
                for (size_t i = 0; i < 2; i++)
                {
                    touch.speed[i] = world.SpeedAt(i ? contact.second : contact.first, place);
                    touch.matter[i] = ends[i].body ? MatterOf(m, state, *ends[i].body) : nullptr;
                }
                return touch;
            };
            std::vector<SolidTouch> touches;
            for (const Vector& place : contact.places)
                touches.push_back(touch_of(place));
            if (shove)
            {
                const size_t who = ends[0].pushes ? 0 : 1;
                if (world.IsFree(who ? contact.first : contact.second))
                    shoves.push_back({ ends[who].side.actor, ends[1 - who].side, std::move(touches) });
            }
            else
                meetings.push_back({ { ends[0].side, ends[1].side }, { ends[0].hears, ends[1].hears }, std::move(touches) });
        }
    }

    // ---- What is heard and seen of small things that fall ----

    namespace
    {
        constexpr int32_t kShown = 1; // of a thing: something new was heard of it since the last frame
        constexpr int32_t kOfBlow = 1, kOfSlide = 2;

        struct Fall // what is about to be heard and seen
        {
            ScriptObject *sound = nullptr, *effect = nullptr;
            Pose pose;
            float speed = 0.0f, least_seen = 0.0f, least_heard = 0.0f;
            int32_t flags = 0;
        };

        // 82B94148: what a mesh is made of at a place
        ScriptObject* MatterAt(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const SolidTouch& touch)
        {
            const Vector &at = touch.place, &n = touch.normal;
            LineHit hit;
            if (ComponentLine(m, state, mesh, { at.x + n.x * 20.0f, at.y + n.y * 20.0f, at.z + n.z * 20.0f }, Less(at, Times(n, 60.0f)), { 8.0f, 8.0f, 8.0f }, kOnComponent, hit))
            {
                if (hit.phys_material)
                    return hit.phys_material;
                if (ScriptObject* const matter = hit.material ? MatterOfSurface(m, m.Use(hit.material)) : nullptr)
                    return matter;
            }
            else
                hit = {};
            if (ScriptObject* const instead = Field<ScriptObject*>(m, mesh, u"PhysMaterialOverride"))
                return instead;
            ScriptObject* const material = FirstMaterial(m, state, mesh);
            return material ? MatterOfSurface(m, material) : nullptr;
        }

        // 82B94308: the same of a landscape
        ScriptObject* MatterOfGround(ScriptMachine& m, EngineState& state, ScriptObject& landscape, const SolidTouch& touch)
        {
            const Vector &at = touch.place, &n = touch.normal;
            LineHit hit;
            if (!ActorLine(m, state, landscape, { at.x + n.x * 20.0f, at.y + n.y * 20.0f, at.z + n.z * 20.0f }, Less(at, Times(n, 60.0f)), { 8.0f, 8.0f, 8.0f }, kOnComponent, hit))
                return nullptr;
            return hit.phys_material ? hit.phys_material : hit.material ? MatterOfSurface(m, m.Use(hit.material)) : nullptr;
        }

        // 82B94468: what two surfaces make when they meet; it depends on what the thing itself is made of (its m_ID)
        void Surfaces(ScriptMachine& m, EngineState& state, const SolidSide& other, const SolidTouch& touch, bool slides, Fall& fall)
        {
            ScriptObject* theirs = touch.matter[1];
            if (other.component && Is(m, *other.component, u"Engine.StaticMeshComponent"))
                theirs = MatterAt(m, state, *other.component, touch);
            else if (other.actor && Is(m, *other.actor, u"Engine.Terrain"))
                theirs = MatterOfGround(m, state, *other.actor, touch);
            ScriptObject* const own = KnownHere(m, state, touch.matter[0]);
            ScriptObject& known = Needed(KnownHere(m, state, theirs));
            const char16_t* const list = slides ? u"m_SlideSpec" : u"m_MeleeSpec";
            const ScriptArray& special = Field<ScriptArray>(m, known, list);
            std::optional<Members> found;
            for (int32_t i = 0; i < special.count && !found; i++)
                if (const Members one = InList(m, known, list, special, i); one.Get<uint8_t>(u"m_ID") == Field<uint8_t>(m, Needed(own), u"m_ID"))
                    found.emplace(one);
            if (!found)
                found.emplace(Inside(m, known, slides ? u"m_Slide" : +u"m_Melee"));
            fall.sound = found->Get<ScriptObject*>(u"m_Sound"), fall.effect = found->Get<ScriptObject*>(u"m_Particle");
        }

        // One that is not in use, or a new one
        ScriptObject& FromPool(ScriptMachine& m, ScriptObject& effects, const char16_t* pool, const char16_t* cls)
        {
            ScriptArray& all = Field<ScriptArray>(m, effects, pool);
            if (all.count > 0)
            {
                ScriptObject* const last = m.Use(At(all, all.count - 1));
                RemoveFromArray(ElementOf(m, effects, pool), all, all.count - 1, 1);
                if (last)
                    return *last;
            }
            return *m.MakeObject(m.Program().Find(cls), &effects, {}, nullptr);
        }
        float Loudness(float speed, float least)
        {
            const float r = (speed - least) * 0x1.767dcep-9f;
            return r < 0.2f ? 0.2f : r < 0.8f ? r : 0.8f;
        }
        ScriptObject* Hear(ScriptMachine& m, EngineState& state, ScriptObject& effects, ScriptObject& actor, const Fall& fall) // 82B951B8
        {
            if (!fall.sound)
                return nullptr;
            ScriptObject& sound = FromPool(m, effects, u"m_SfxPool", u"Engine.AudioComponent");
            HaltSound(m, state, sound);
            Field<ScriptObject*>(m, sound, u"SoundCue") = fall.sound;
            Field<float>(m, sound, u"AdjustVolumeTargetVolume") = Loudness(fall.speed, fall.least_heard);
            Field<float>(m, sound, u"AdjustVolumeStartTime") = Field<float>(m, sound, u"AdjustVolumeStopTime") = Field<float>(m, sound, u"PlaybackTime");
            Field<bool>(m, sound, u"bUseOwnerLocation") = Field<bool>(m, sound, u"bAutoPlay") = Field<bool>(m, sound, u"bAllowSpatialization") = true;
            Field<bool>(m, sound, u"bAutoDestroy") = Field<bool>(m, sound, u"bStopWhenOwnerDestroyed") = false;
            AttachToActor(m, state, actor, &sound);
            return &sound;
        }
        ScriptObject* See(ScriptMachine& m, EngineState& state, ScriptObject& effects, ScriptObject& actor, const Fall& fall) // 82B952F8
        {
            if (!fall.effect || fall.speed < fall.least_seen)
                return nullptr;
            ScriptObject& effect = FromPool(m, effects, u"m_GfxPool", u"Engine.ParticleSystemComponent");
            SetEffectTemplate(m, state, effect, m.Use(fall.effect));
            Field<Vector>(m, effect, u"Translation") = fall.pose.place, Field<Rotator>(m, effect, u"Rotation") = fall.pose.turned;
            Field<float>(m, effect, u"Scale") = Loudness(fall.speed, fall.least_seen);
            Field<bool>(m, effect, u"bAutoActivate") = true;
            AttachToActor(m, state, actor, &effect);
            return &effect;
        }

        void TakeFrom(ScriptMachine& m, EngineState& state, ScriptObject* actor, ScriptObject& component)
        {
            if (actor && Field<bool>(m, component, u"bAttached"))
                DetachFrom(m, state, *actor, component);
        }

        // What a thing was heard and seen with can be used again
        void LetGo(ScriptMachine& m, EngineState& state, ScriptObject& effects, ScriptObject* actor, const Members& one)
        {
            if (ScriptObject* const effect = one.Get<ScriptObject*>(u"m_GfxEffect")) // 82B954E8
            {
                TakeFrom(m, state, actor, *effect);
                SetEffectTemplate(m, state, *effect, nullptr);
                Append(m, effects, u"m_GfxPool", effect);
            }
            if (ScriptObject* const sound = one.Get<ScriptObject*>(u"m_SfxEffect")) // 82B95460
            {
                TakeFrom(m, state, actor, *sound);
                HaltSound(m, state, *sound);
                Field<ScriptObject*>(m, *sound, u"SoundCue") = nullptr;
                Append(m, effects, u"m_SfxPool", sound);
            }
        }

        // 82B94528: whether something of it can still be heard or seen; after ten seconds it must end
        bool GoesOn(ScriptMachine& m, EngineState& state, const Members& one, float seconds)
        {
            ScriptObject *const effect = m.Use(one.Get<ScriptObject*>(u"m_GfxEffect")), *const sound = m.Use(one.Get<ScriptObject*>(u"m_SfxEffect"));
            if ((one.Get<float>(u"m_LifeTime") += seconds) > 10.0f)
            {
                if (effect)
                    DeactivateEffect(m, state, *effect);
                if (sound)
                {
                    HaltSound(m, state, *sound);
                    Field<bool>(m, *sound, u"bStopWhenOwnerDestroyed") = true;
                }
                return false;
            }
            return (effect && !Field<bool>(m, *effect, u"bWasCompleted")) || (sound && Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished"));
        }
    }

    void ShowFall(ScriptMachine& m, EngineState& state, ScriptObject& effects, ScriptObject& actor, const SolidSide& mine, const SolidSide& other, std::span<const SolidTouch> touches, const Rests& rests)
    {
        ScriptArray& records = Field<ScriptArray>(m, effects, u"m_Records");
        int32_t which = records.count - 1;
        while (which >= 0 && InList(m, effects, u"m_Records", records, which).Get<ScriptObject*>(u"m_Actor") != &actor)
            which--;
        if (which < 0)
        {
            which = records.count;
            InsertInArray(ElementOf(m, effects, u"m_Records"), records, which, 1);
            const Members made = InList(m, effects, u"m_Records", records, which);
            made.Get<ScriptObject*>(u"m_Actor") = &actor, made.Get<float>(u"m_TimeToNextImpact") = made.Get<float>(u"m_TimeToNextSlide") = -1.0f;
        }
        const Members record = InList(m, effects, u"m_Records", records, which);
        if (record.Get<int32_t>(u"m_Flags") & kShown)
            return;

        const SolidTouch& touch = touches[0];
        const Vector way = RelativeSpeed(m, mine, other, touch), &n = touch.normal;
        const float into = std::fabs(YXZ(n, way));
        const Vector along{ way.x - n.x * into, way.y - n.y * into, way.z - n.z * into };
        const float fast = std::sqrt(MulAdd(along.y, along.y, MulAdd(along.x, along.x, along.z * along.z)));
        const auto limit = [&](const char16_t* name) { return Field<float>(m, effects, name); };
        const bool strikes = !(into < limit(u"m_ImpactSfxVelThreshold")), slides = !(fast < limit(u"m_SlideSfxVelThreshold")) && !(record.Get<float>(u"m_TimeToNextSlide") > 0.0f);
        if (!strikes && !slides)
            return;

        const Matrix to = ActorToWorld(m, actor).Inverse();
        Fall fall;
        const auto place = [&](size_t k) { return MulAdd(touch.place.y, to.m[1][k], MulAdd(touch.place.x, to.m[0][k], touch.place.z * to.m[2][k])) + to.m[3][k]; };
        fall.pose.place = { place(0), place(1), place(2) };
        float& rest = record.Get<float>(strikes ? u"m_TimeToNextImpact" : u"m_TimeToNextSlide");
        if (strikes)
        {
            if (rest > 0.0f)
                return;
            const auto turned = [&](size_t k) { return MulAdd(to.m[3][k], 0.0f, MulAdd(n.y, to.m[1][k], MulAdd(n.x, to.m[0][k], n.z * to.m[2][k]))); };
            const Vector points{ turned(0), turned(1), turned(2) };
            fall.pose.turned = ToRotator(OfLengthOne(points, ZXY(points, points)));
            fall.speed = into, fall.least_seen = limit(u"m_ImpactGfxVelThreshold"), fall.least_heard = limit(u"m_ImpactSfxVelThreshold"), fall.flags = kOfBlow;
        }
        else
        {
            fall.pose.turned = ToRotator(Times(along, 1.0f / fast)); // in the world, unlike the place
            fall.speed = fast, fall.least_seen = limit(u"m_SlideGfxVelThreshold"), fall.least_heard = limit(u"m_SlideSfxVelThreshold"), fall.flags = kOfSlide;
        }
        Surfaces(m, state, other, touch, !strikes, fall);

        ScriptObject* const sound = Hear(m, state, effects, actor, fall); // 82B94F68
        ScriptObject* const effect = See(m, state, effects, actor, fall);
        if (sound || effect)
        {
            ScriptArray& all = record.Get<ScriptArray>(u"m_Effects");
            InsertInArray(record.ElementOf(u"m_Effects"), all, all.count, 1);
            const Members one = record.InList(u"m_Effects", all.count - 1);
            one.Get<ScriptObject*>(u"m_SfxEffect") = sound, one.Get<ScriptObject*>(u"m_GfxEffect") = effect, one.Get<int32_t>(u"m_Flags") = fall.flags;
        }
        record.Get<int32_t>(u"m_Flags") |= kShown;
        const float pause = strikes ? rests.blow : rests.slide;
        rest = 0.1f - pause >= 0.0f ? 0.1f : pause;
    }

    void TickFalls(ScriptMachine& m, EngineState& state, ScriptObject& effects, float seconds)
    {
        ScriptArray& records = Field<ScriptArray>(m, effects, u"m_Records");
        for (int32_t i = records.count; i-- > 0;)
        {
            const Members record = InList(m, effects, u"m_Records", records, i);
            ScriptObject* const actor = m.Use(record.Get<ScriptObject*>(u"m_Actor"));
            record.Get<float>(u"m_TimeToNextImpact") -= seconds, record.Get<float>(u"m_TimeToNextSlide") -= seconds;
            record.Get<int32_t>(u"m_Flags") &= ~kShown;
            ScriptArray& all = record.Get<ScriptArray>(u"m_Effects");
            for (int32_t k = all.count; k-- > 0;)
            {
                const Members one = record.InList(u"m_Effects", k);
                if (GoesOn(m, state, one, seconds))
                    continue;
                LetGo(m, state, effects, actor, one);
                RemoveFromArray(record.ElementOf(u"m_Effects"), all, k, 1);
            }
            if (all.count == 0)
                RemoveSwapping(ElementOf(m, effects, u"m_Records"), records, i); // 82BA5BE0
        }
    }

    void StopFallsIn(ScriptMachine& m, EngineState& state, ScriptObject& effects, const ScriptObject& level)
    {
        RemoveSwapping(m, effects, u"m_Records", [&](const Members& record) { // 82B950E0
            ScriptObject* const actor = m.Use(record.Get<ScriptObject*>(u"m_Actor"));
            if (!actor || Field<ScriptObject*>(m, *actor, u"Outer") != &level)
                return false;
            for (int32_t k = record.Get<ScriptArray>(u"m_Effects").count; k-- > 0;)
                LetGo(m, state, effects, actor, record.InList(u"m_Effects", k));
            return true;
        });
    }

    void StopAllFalls(ScriptMachine& m, EngineState& state, ScriptObject& effects)
    {
        for (ScriptArray& records = Field<ScriptArray>(m, effects, u"m_Records"); records.count > 0; RemoveSwapping(ElementOf(m, effects, u"m_Records"), records, 0))
        {
            const Members record = InList(m, effects, u"m_Records", records, 0);
            for (int32_t k = record.Get<ScriptArray>(u"m_Effects").count; k-- > 0;)
                LetGo(m, state, effects, m.Use(record.Get<ScriptObject*>(u"m_Actor")), record.InList(u"m_Effects", k));
        }
        for (const char16_t* const pool : { u"m_GfxPool", u"m_SfxPool" })
            ResizeArray(ElementOf(m, effects, pool), Field<ScriptArray>(m, effects, pool), 0);
    }
}
