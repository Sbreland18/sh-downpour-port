// Where a player aims, and whom a blow or a shot is meant for: the part of mind_body.h about targets.

#include "mind_body.h"
#include "../core/scalar_math.h"
#include "ai_orders.h"
#include "aims.h"
#include "blow_hits.h"
#include "components.h"
#include "conditions.h"
#include "crosshair.h"
#include "hand_attacks.h"
#include "mind_parts.h"
#include "minds.h"
#include "poses.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        constexpr float kFar = 4000.0f, kTiny = 0x1.5798eep-27f;
        constexpr uint32_t kAnything = 0x228BF, kSolid = 8415; // what is in the way of a line
        constexpr Vector kThin{ 1, 1, 1 };

        Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        float Squared(const Vector& v) { return MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y)); } // in the order that most of these take
        float Length(const Vector& v) { return std::sqrt(Squared(v)); }
        Vector Unit(const Vector& v) { return UnitVector(v, Squared(v)); }
        Vector Along(const Vector& from, const Vector& way, float far) { return { way.x * far + from.x, way.y * far + from.y, way.z * far + from.z }; }

        ScriptObject* Person(ScriptMachine& m, ScriptObject* o) { return As(m, o, u"SHGame.SHPawn"); }

        // 8234F230: the nearest place on the way from `a` to `b`
        Vector NearestOnWay(const Vector& a, const Vector& b, const Vector& to)
        {
            const Vector way = Less(b, a);
            const float along = -1.0f / MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) * MulAdd(a.y - to.y, way.y, MulAdd(a.z - to.z, way.z, (a.x - to.x) * way.x));
            const float part = along < 0.0f ? 0.0f : along < 1.0f ? along : 1.0f;
            return Along(a, way, part);
        }

        struct Near
        {
            Vector place;
            float distance = 0;
        };

        // 82CEBA60: where the body, between two of its bones, comes nearest to a line of sight
        std::optional<Near> BodyNearWay(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const Vector& from, const Vector& to)
        {
            const ScriptObject* const bones = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
            const int32_t head = bones ? BoneNamed(state, bones, m.NameFrom(u"Head")) : -1, hips = bones ? BoneNamed(state, bones, m.NameFrom(u"Hips")) : -1;
            if (head == -1 || hips == -1)
                return {};
            const auto place = [&](int32_t bone) {
                const Matrix at = BoneInWorld(m, mesh, bone);
                return Vector{ at.m[3][0], at.m[3][1], at.m[3][2] };
            };
            const Vector top = place(head), low = place(hips), way = Unit(Less(to, from));
            const auto flat = [&](const Vector& p) { // as seen along the way
                const Vector d = Less(p, from);
                const float ahead = MulAdd(d.x, way.x, MulAdd(d.z, way.z, d.y * way.y));
                return Vector{ p.x - ahead * way.x, p.y - way.y * ahead, p.z - way.z * ahead };
            };
            const Vector top_seen = flat(top), low_seen = flat(low);
            const float down = Length(Less(NearestOnWay(top_seen, low_seen, from), top_seen));
            const Vector at = Along(top, Unit(Less(low, top)), down);
            return Near{ at, Length(Less(at, NearestOnWay(from, to, at))) };
        }

        // 82CEBDF0: the place on somebody that is nearest to where one looks
        Near NearestPart(ScriptMachine& m, EngineState& state, const Vector& from, const Vector& to, ScriptObject& agent)
        {
            const Vector spot = WeakSpotOf(m, state, agent);
            Near best{ spot, Length(Less(spot, NearestOnWay(from, to, spot))) };
            if (Is(m, agent, u"SHGameAI.AIAgentPawn"))
            {
                ScriptObject& person = The(m, Person(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject")));
                if (const std::optional<Near> body = BodyNearWay(m, state, The(m, Field<ScriptObject*>(m, person, u"Mesh")), from, to); body && !(body->distance >= best.distance))
                    best = *body;
            }
            return best;
        }

        // 82CB75E8: whether nothing is in the way. `others`: people who count even where the level's boxes do not find them.
        bool IsFree(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& from, const Vector& to, const Vector& extent, uint32_t flags, LineHit& hit, const ScriptArray* others = nullptr)
        {
            enum : uint8_t { kBlocksWeapons = 2, kBlocksAll = 3 };
            bool free = true;
            for (const LineHit& one : WorldHits(m, state, &person, from, to, extent, flags))
            {
                ScriptObject* const met = m.Use(one.actor);
                if (ScriptObject* const body = Person(m, met))
                {
                    if (ScriptObject* const parts = m.Use(Field<ScriptObject*>(m, *body, u"m_DmgModel")))
                    {
                        if (!PartsOnLine(m, *parts, from, to, extent, hit))
                            continue;
                    }
                    else
                        hit = one;
                }
                else if (!met || !Field<ScriptObject*>(m, *met, u"CollisionComponent"))
                    hit = one;
                else if (const uint8_t how = Field<uint8_t>(m, *met, u"CollisionType"); how == kBlocksWeapons || how == kBlocksAll)
                    hit = one;
                else
                    continue;
                free = false;
                break;
            }
            for (int32_t i = 0; others && i < others->count; i++)
            {
                ScriptObject& body = The(m, Person(m, Field<ScriptObject*>(m, The(m, At(*others, i)), u"m_WrappedObject")));
                ScriptObject* const parts = m.Use(Field<ScriptObject*>(m, body, u"m_DmgModel"));
                LineHit met;
                if (parts && PartsOnLine(m, *parts, from, to, extent, met) && (free || met.time < hit.time || hit.actor == met.actor))
                    hit = met, free = false;
            }
            return free;
        }

        // 82CEB868: the enemies that one sees near the middle of the picture
        std::vector<ScriptObject*> SeenEnemies(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& person, const Vector& from, const Vector& to)
        {
            std::vector<ScriptObject*> seen;
            ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, service, u"m_AutoTargetedEntitiesFireAndThrow"));
            const ScriptArray& enemies = Field<ScriptArray>(m, Mind{ m, service }.Memory(), u"m_MyEnemies");
            for (int32_t i = 0; i < enemies.count; i++)
            {
                ScriptObject& agent = The(m, At(enemies, i));
                ScriptObject* const body = Person(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"));
                if (kind && !IsOfKind(m, state, *kind, body))
                    continue;
                ScriptObject* const parts = m.Use(Field<ScriptObject*>(m, The(m, body), u"m_DmgModel"));
                if (!parts)
                    continue;
                const Vector& at = Field<Vector>(m, *body, u"Location");
                const float wide = AlongCurve(Inside(m, service, u"m_SnapCurve"), Length(Less(from, at)));
                LineHit hit;
                if (PartsOnLine(m, *parts, from, to, { wide, wide, wide * 2.0f }, hit) && (IsFree(m, state, person, from, at, kThin, kAnything, hit) || hit.actor == body))
                    seen.push_back(&agent);
            }
            return seen;
        }

        // 82CB20D8: 0 for straight ahead, 2 for behind
        float Aside(ScriptMachine& m, const Vector& from, const Vector& ahead, ScriptObject& agent)
        {
            const Vector way = Unit(Less(PlaceOf(m, agent), from));
            return 1.0f - MulAdd(ahead.x, way.x, MulAdd(ahead.z, way.z, ahead.y * way.y));
        }

        // 82CB6628: the hand is never quite still. A place that wanders over a ball.
        void Wander(ScriptMachine& m, ScriptObject& ball, float seconds)
        {
            const auto chance = [&] { return MulAdd(float(m.random.Next()) * 2.0f, 0x1.0002p-15f, -1.0f); }; // 82463C90
            Vector by;
            by.z = chance(), by.y = chance(), by.x = chance();
            by.Normalize(kTiny);
            const float turn = Field<float>(m, ball, u"m_DirectionChangeSpeed") * seconds;
            Vector &way = Field<Vector>(m, ball, u"m_ActualDirection"), &at = Field<Vector>(m, ball, u"m_ActualPosition"), &moved = Field<Vector>(m, ball, u"m_PositionDelta");
            Vector go = Along(way, by, turn);
            go.Normalize(kTiny);
            const float speed = Field<float>(m, ball, u"m_MoveSpeed"), radius = Field<float>(m, ball, u"m_Radius");
            Vector to{ at.x + go.x * seconds * speed, at.y + go.y * seconds * speed, at.z + go.z * seconds * speed };
            to.Normalize(kTiny);
            to = { to.x * radius, to.y * radius, to.z * radius };
            moved = Less(to, at), at = to;
            way = UnitVector(moved, MulAdd(moved.z, moved.z, MulAdd(moved.x, moved.x, moved.y * moved.y)));
        }

        // The mark glides over the picture to where one aims now. Part of 82CEBF48.
        Vector Glide(ScriptMachine& m, ScriptObject& service, const Vector& from, const Vector& to, const Vector& camera, float seconds)
        {
            constexpr float kPicture = 100.0f; // how far away it is thought to be
            Vector& last = Field<Vector>(m, service, u"m_OnScreenAimingPoint");
            const float speed = Field<float>(m, service, u"m_SnapSpeed");
            if (!(speed > 0.0f))
            {
                last = { kPicture, 0, 0 };
                return to;
            }
            const auto by_height = [](const Vector& v) { return MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z)); };
            const float far = std::sqrt(by_height(Less(to, from)));
            const Matrix view = Matrix::FromRotationAndOrigin(ToRotator(camera), from);
            const auto &a = view.Inverse().m, &b = view.m;
            const Vector seen{ MulAdd(a[0][0], to.x, MulAdd(a[2][0], to.z, a[1][0] * to.y)) + a[3][0], MulAdd(a[1][1], to.y, MulAdd(a[0][1], to.x, a[2][1] * to.z)) + a[3][1],
                               MulAdd(a[1][2], to.y, MulAdd(a[0][2], to.x, a[2][2] * to.z)) + a[3][2] };
            const float square = by_height(seen);
            const float unit = square > kTiny ? float(1.0 / std::sqrt(double(square))) : 0.0f;
            const Vector now = square > kTiny ? Vector{ unit * seen.x * kPicture, seen.y * unit * kPicture, seen.z * unit * kPicture } : Vector{};
            const Vector back = Less(last, now);
            if (!(std::sqrt(by_height(back)) > seconds * speed))
            {
                last = now;
                return to;
            }
            const Vector ahead = Less(now, last), way = UnitVector(ahead, by_height(ahead));
            const Vector next{ last.x + way.x * speed * seconds, last.y + way.y * speed * seconds, way.z * speed * seconds + last.z };
            last = next;
            const auto place = [&](size_t i) { return b[3][i]; };
            const Vector there{ MulAdd(b[1][0], next.y, MulAdd(b[0][0], next.x, b[2][0] * next.z)) + place(0), MulAdd(b[0][1], next.x, MulAdd(b[2][1], next.z, b[1][1] * next.y)) + place(1),
                                MulAdd(b[0][2], next.x, MulAdd(b[2][2], next.z, b[1][2] * next.y)) + place(2) };
            return Along(from, Unit(Less(there, from)), far);
        }
    }

    void AimBody(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        const Mind mind{ m, service };
        ScriptObject& bridge = mind.Bridge();
        ScriptObject* const player = As(m, Field<ScriptObject*>(m, bridge, u"m_Controller"), u"SHGame.SHPlayerController"); // 82ADA658
        if (!player)
            return;
        ScriptObject &memory = mind.Memory(), &person = Needed(m, bridge, u"m_Pawn");
        Vector& target = Field<Vector>(m, service, u"m_AimingTarget");
        target = Along(Field<Vector>(m, Needed(m, service, u"m_PosHands"), u"m_Act"), Field<Vector>(m, person, u"AimDirection"), kFar);
        ScriptObject* const mark = m.Use(Field<ScriptObject*>(m, *player, u"m_Crosshair")); // function 1404
        ScriptObject*& snapped = Field<ScriptObject*>(m, service, u"m_CurrentlySnapped");
        if (!KeptInMind(m, state, memory, m.NameFrom(u"TargetingOn")))
        {
            if (mark)
                HideCrosshair(m, state, *mark), snapped = nullptr, Field<Vector>(m, service, u"m_OnScreenAimingPoint") = { 100.0f, 0, 0 };
            return;
        }

        if (snapped && !IsThere(m, *m.Use(snapped)))
            snapped = nullptr;
        ScriptObject& input = The(m, mind.Find(u"Input", u"SHGameAI.SHAIServiceInput"));
        const Vector eyes = Field<Vector>(m, input, u"m_CameraPosition"), camera = Field<Vector>(m, input, u"m_CameraRotation");
        Vector to = Along(eyes, camera, kFar);
        if (ScriptObject* const locked = As(m, KeptInMind(m, state, memory, m.NameFrom(u"Locked")), u"SHGameAI.AIAgentActor"); locked && IsThere(m, *locked))
            to = WeakSpotOf(m, state, *locked);

        // The mark holds on to somebody near the middle, and lets them go again only farther away
        const auto allowed = [&](const Near& at) { return AlongCurve(Inside(m, service, u"m_SnapCurve"), Length(Less(at.place, eyes))); };
        if (snapped)
            if (const Near at = NearestPart(m, state, eyes, to, *m.Use(snapped)); at.distance > allowed(at) * 1.5f)
                snapped = nullptr;
        if (!snapped)
            if (const std::vector<ScriptObject*> seen = SeenEnemies(m, state, service, person, eyes, to); !seen.empty())
            {
                const Vector ahead = Unit(Unit(Less(to, eyes)));
                ScriptObject* chosen = seen.front();
                float most = Aside(m, eyes, ahead, *chosen);
                for (size_t i = 1; i < seen.size(); i++) // the original takes the one that is farthest from the middle
                    if (const float aside = Aside(m, eyes, ahead, *seen[i]); aside > most)
                        chosen = seen[i], most = aside;
                if (const Near at = NearestPart(m, state, eyes, to, *chosen); at.distance < allowed(at))
                    snapped = chosen;
            }
        if (snapped)
        {
            const Near at = NearestPart(m, state, eyes, to, *m.Use(snapped));
            to = Along(eyes, Unit(Less(at.place, eyes)), Length(Less(to, eyes)));
            if (Field<bool>(m, person, u"m_DebugDrawDirs"))
                throw NotWritten("showing where somebody aims");
        }

        const float seconds = Field<float>(m, bridge, u"m_DeltaTime");
        to = Glide(m, service, eyes, to, camera, seconds);
        if (Field<bool>(m, service, u"m_AimDispersionEnabled") && !snapped)
        {
            constexpr float kBall = 100.0f; // how far away it is
            ScriptObject& ball = Needed(m, service, u"m_AimDispersion");
            Wander(m, ball, seconds);
            const Vector way = Less(to, eyes), ahead = Unit(way), by = Field<Vector>(m, ball, u"m_ActualPosition");
            Vector aside{ ahead.x * kBall + by.x, by.y + ahead.y * kBall, by.z + ahead.z * kBall };
            aside.Normalize(kTiny);
            to = Along(eyes, aside, Length(way));
        }

        LineHit hit;
        const bool free = IsFree(m, state, person, eyes, to, kThin, kAnything, hit, &Field<ScriptArray>(m, memory, u"m_MyEnemies"));
        ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, service, u"m_AutoTargetedEntitiesFireAndThrow"));
        const bool on_enemy = !free && hit.actor && (!kind || IsOfKind(m, state, *kind, hit.actor));
        Field<Vector>(m, person, u"AimDirection") = Unit(Less(to, eyes));
        target = to;
        ScriptObject& body = mind.State();
        if (!mark)
            return;
        PutCrosshairAt(m, state, *mark, to);
        if (!Field<bool>(m, body, u"m_FireWeaponReady"))
        {
            HideCrosshair(m, state, *mark);
            return;
        }
        SizeCrosshair(m, *mark, Field<float>(m, service, u"m_ScaleOfAimCross"));
        ColourCrosshair(m, *mark, Field<std::array<float, 4>>(m, service, on_enemy ? u"m_ColorTargetIn" : u"m_ColorTargetOut"));
        ShowCrosshair(m, state, *mark);
    }

    Vector WeakSpotOf(ScriptMachine& m, const EngineState& state, ScriptObject& agent)
    {
        if (Is(m, agent, u"SHGameAI.AIAgentPawn"))
            if (ScriptObject* const person = Person(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject")))
                if (Matrix at; SocketOnMesh(m, state, The(m, Field<ScriptObject*>(m, *person, u"Mesh")), u"FireAttackWeakSpot", at))
                    return { at.m[3][0], at.m[3][1], at.m[3][2] };
        return PlaceOf(m, agent);
    }

    std::vector<ScriptObject*> NearPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, float radius)
    {
        std::vector<ScriptObject*> found = ActorsNear(m, state, Field<Vector>(m, person, u"Location"), radius); // 82B93E10
        std::erase(found, &person);
        return found;
    }

    Target FindTarget(ScriptMachine& m, EngineState& state, ScriptObject& service, const Vector& from, const Vector& toward, const TargetRules& rules)
    {
        // 82CEAD78: the best of those near, by how far away and how far aside they are
        const auto value = [&](const char16_t* name) { return Field<float>(m, service, name); };
        ScriptObject& person = The(m, As(m, Field<ScriptObject*>(m, Mind{ m, service }.Bridge(), u"m_Pawn"), u"SHGame.SHPawn"));
        ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, service, rules.kind));
        const float angle = value(rules.angle), distance = rules.reach ? *rules.reach : value(rules.distance), ratio = value(rules.ratio);
        const float aside = angle < 179.0f ? float(std::cos(double(float(double(angle) * 0.017453292519943295)))) : -1.0f;
        ScriptObject* best = nullptr;
        float most = -2.0f;
        std::vector<ScriptObject*> all = NearPerson(m, state, person, distance);
        if (kind)
            std::erase_if(all, [&](ScriptObject* one) { return !IsOfKind(m, state, *kind, one); });
        for (ScriptObject* const near_one : all)
        {
            const Vector at = WeakSpotOf(m, state, The(m, AgentOf(m, state, near_one)));
            float x = at.x - from.x, y = at.y - from.y, z = 0.0f;
            const float square = MulAdd(y, y, x * x), far = std::sqrt(square);
            if (square > kTiny)
            {
                const auto unit = float(1.0 / std::sqrt(double(square)));
                x *= unit, y *= unit, z *= unit;
            }
            const float along = MulAdd(toward.x, x, MulAdd(toward.y, y, toward.z * z));
            const float good = MulAdd(1.0f - far / distance, 1.0f - ratio, (along + 1.0f) * 0.5f * ratio);
            if (along < aside || !(good > most))
                continue;
            if (LineHit hit; IsFree(m, state, person, from, at, kThin, kAnything, hit) || hit.actor == near_one)
                most = good, best = near_one;
        }
        if (best)
        {
            Target found{ best, Less(Field<Vector>(m, *best, u"Location"), from), Field<Vector>(m, *best, u"Location") };
            found.direction.Normalize(kTiny);
            return found;
        }
        // Nobody: as far as one can reach
        constexpr Vector kWide{ 14, 14, 14 };
        const float far = distance > 0.0f ? distance : 300.0f;
        LineHit hit;
        const bool free = IsFree(m, state, person, from, Along(from, toward, far), kWide, kSolid, hit);
        const float part = free ? 1.0f : hit.time;
        return { nullptr, toward, { toward.x * far * part + from.x, toward.y * far * part + from.y, toward.z * far * part + from.z } };
    }

    Vector WayOfBlow(ScriptMachine& m, ScriptObject& service, uint8_t usual, uint8_t control)
    {
        enum : uint8_t { kWithCamera }; // `usual`; otherwise with the body
        enum : uint8_t { kWithStick };  // `control`
        const Mind mind{ m, service };
        ScriptObject &body = mind.State(), &input = The(m, mind.Find(u"Input", u"SHGameAI.SHAIServiceInput")), &resources = mind.Resources();
        const Vector way = usual == kWithCamera ? Field<Vector>(m, input, u"m_CameraRotation") : Field<Vector>(m, Needed(m, resources, u"m_DirBody"), u"m_Act");
        if (control != kWithStick || Field<bool>(m, body, u"m_InStrafeMode"))
            return way;
        const Vector& stick = Field<Vector>(m, input, u"m_InputMoveLocal");
        if (!(double(std::sqrt(MulAdd(stick.z, stick.z, MulAdd(stick.y, stick.y, stick.x * stick.x)))) > 1e-08))
            return way;
        Vector there = Field<Vector>(m, input, u"m_InputMoveGlobal");
        there.Normalize(kTiny);
        return there;
    }

    void TurnBlow(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        constexpr uint8_t kMelee = 1;
        constexpr int32_t kDoes = 2;
        if (!Field<bool>(m, service, u"m_MeleeTargetRecalculationDesired"))
            return;
        // The original also asks m_AttackInProgress, but takes the agent itself for the attack, so that it never counts.
        ScriptObject* const blow = As(m, Field<ScriptObject*>(m, service, u"m_LastAttackAction"), u"SHGame.PawnActionAttackStandard");
        if (!blow || Field<uint8_t>(m, *blow, u"m_Type") != kMelee || Field<int32_t>(m, *blow, u"m_Status") != kDoes)
            return;
        const Vector& stick = Field<Vector>(m, The(m, Mind{ m, service }.Find(u"Input", u"SHGameAI.SHAIServiceInput")), u"m_InputMoveGlobal");
        if (!(double(std::sqrt(MulAdd(stick.x, stick.x, MulAdd(stick.y, stick.y, stick.z * stick.z)))) > 1e-08))
            return;
        const Vector way = WayOfBlow(m, service, Field<uint8_t>(m, service, u"m_DefaultAttackDirection"), Field<uint8_t>(m, service, u"m_AttackControl"));
        const Vector eyes = Field<Vector>(m, Needed(m, service, u"m_PosHead"), u"m_Act");
        Target target = FindTarget(m, state, service, eyes, way, { u"m_AutoTargetedEntities", u"m_MaxTargetAngleMelee", u"m_TargetDistanceMelee", u"m_DistanceAngleRatioMelee" });
        if (!target.who)
            target = FindTarget(m, state, service, eyes, way, { u"m_AutoTargetedEntitiesFinishing", u"m_MaxTargetAngleMeleeFinishing", u"m_TargetDistanceMeleeFinishing", u"m_DistanceAngleRatioMeleeFinishing" });
        Field<Vector>(m, *blow, u"m_Direction") = target.direction, Field<Vector>(m, *blow, u"m_TargetPosition") = target.place, Field<ScriptObject*>(m, *blow, u"m_Target") = target.who;
    }
}
