// What a character does to carry out a command of their mind: attacks, taking things in hand and warding off blows, and how the player aims at somebody.
// The other commands are in mind_deeds_others.cpp.

#include "mind_deeds.h"
#include "../core/scalar_math.h"
#include "../core/text.h"
#include "ai_orders.h"
#include "animation_stages.h"
#include "blow_hits.h"
#include "character_parts.h"
#include "conditions.h"
#include "gadgets.h"
#include "hand_attacks.h"
#include "hands.h"
#include "mind_body.h"
#include "minds.h"
#include "player_turn.h"
#include "reach.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace Deeds
    {
        ScriptObject& Make(ScriptMachine& m, EngineState& state, const char16_t* cls, ScriptObject* outer)
        {
            return The(m, m.MakeObject(m.Program().Find(cls), outer ? outer : state.transient, {}, nullptr));
        }

        ScriptObject& ChangeStyle(ScriptMachine& m, EngineState& state, const char16_t* style)
        {
            ScriptObject& action = Make(m, state, u"SHGame.PawnActionSetLocomotionStyle");
            Field<ScriptObject*>(m, action, u"Style") = Persons::ClassObject(m, m.Program().Find(style));
            return action;
        }

        ScriptObject* Person(ScriptMachine& m, ScriptObject* o) { return As(m, o, u"SHGame.SHPawn"); }

        ScriptObject* WeaponInHand(ScriptMachine& m, ScriptObject& person)
        {
            constexpr uint32_t kHoldsWeapon = 5; // of m_PawnStateData
            const ObjectVariable& data = VariableOf(m, *m.Use(&person)->type, u"m_PawnStateData");
            return As(m, reinterpret_cast<ScriptObject**>(person.data + data.offset)[kHoldsWeapon], u"SHGame.SHInventory_Weapon");
        }
        ScriptObject& KindOf(ScriptMachine& m, ScriptObject& weapon) { return The(m, Inside(m, Needed(m, weapon, u"m_WeaponSpec"), u"m_10Basic").Get<ScriptObject*>(u"m_Definition")); }

        Vector ToWhere(ScriptMachine& m, ScriptObject& service, ScriptObject& target)
        {
            const Vector at = PlaceOf(m, target), from = Field<Vector>(m, Needed(m, service, u"m_PosBody"), u"m_Act");
            Vector way{ at.x - from.x, at.y - from.y, at.z - from.z };
            way.Normalize(kTiny);
            return way;
        }
        Vector UnitTo(const Vector& from, const Vector& to)
        {
            const Vector v{ to.x - from.x, to.y - from.y, to.z - from.z };
            return UnitVector(v, MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z)));
        }

        namespace
        {
            enum Kind : uint8_t { kShot = 0, kBlow = 1, kThrow = 2 }; // m_Type of an SHGame.PawnActionAttack

            ScriptObject& Attack(ScriptMachine& m, EngineState& state, Kind kind, const Vector& way, const Vector& place)
            {
                ScriptObject& action = Make(m, state, u"SHGame.PawnActionAttackStandard");
                Field<uint8_t>(m, action, u"m_Type") = kind, Field<Vector>(m, action, u"m_Direction") = way, Field<Vector>(m, action, u"m_TargetPosition") = place;
                return action;
            }
        }
        ScriptObject& Shoot(ScriptMachine& m, EngineState& state, const Vector& way, const Vector& place) { return Attack(m, state, kShot, way, place); }
        ScriptObject& Throw(ScriptMachine& m, EngineState& state, const Vector& way, const Vector& place, const Vector& velocity, float after)
        {
            ScriptObject& action = Attack(m, state, kThrow, way, place);
            Field<Vector>(m, action, u"m_ThrowProjectileVelocity") = velocity, Field<float>(m, action, u"m_ThrowHitTime") = after;
            return action;
        }
        ScriptObject* Strike(ScriptMachine& m, EngineState& state, ScriptObject& person, const Vector& way, const Vector& place)
        {
            ScriptObject* const hands = Field<ScriptObject*>(m, person, u"m_InventoryController");
            const ScriptArray* const points = hands ? &Field<ScriptArray>(m, *hands, u"m_AttachPoints") : nullptr;
            const auto weapon_at = [&](int32_t i) { return points && i < points->count ? InList(m, *hands, u"m_AttachPoints", *points, i).Get<ScriptObject*>(u"m_Weapon") : nullptr; };
            ScriptObject* weapon = weapon_at(0);
            if (!weapon && Is(m, person, u"SHGame.SHPlayerPawn")) // function 1460, 82C3A080: the bare hands
                weapon = hands && points->count > 2 ? weapon_at(2) : throw ScriptError("a player without bare hands");
            if (!weapon)
                return nullptr;
            const Members moves = Inside(m, Needed(m, *weapon, u"m_WeaponSpec"), u"m_20Animation");
            ScriptObject& action = Attack(m, state, kBlow, way, place);
            Field<float>(m, action, u"m_AnimSpeedCoef") = moves.Get<float>(u"m_AttackSpeed"), Field<float>(m, action, u"m_AnimShiftCoef") = moves.Get<float>(u"m_AttackShift");
            Field<float>(m, action, u"m_WpnReachDiff") = moves.Get<float>(u"m_ReachDifference");
            return &action;
        }
    }

    using namespace Deeds;

    namespace
    {
        constexpr const char16_t* kLocked = u"Locked"; // what the memory keeps the one under whom the player aims at
        constexpr TargetRules kForBlows{ u"m_AutoTargetedEntities", u"m_MaxTargetAngleMelee", u"m_TargetDistanceMelee", u"m_DistanceAngleRatioMelee" },
            kForLastBlows{ u"m_AutoTargetedEntitiesFinishing", u"m_MaxTargetAngleMeleeFinishing", u"m_TargetDistanceMeleeFinishing", u"m_DistanceAngleRatioMeleeFinishing" },
            kForBlocks{ u"m_AutoTargetedEntitiesBlock", u"m_MaxTargetAngleBlock", u"m_TargetDistanceBlock", u"m_DistanceAngleRatioBlock" },
            kForAims{ u"m_AutoTargetedEntitiesFireAndThrow", u"m_MaxTargetAngleThrow", u"m_TargetDistanceThrow", u"m_DistanceAngleRatioThrow" },
            kWithoutAim{ u"m_AutoTargetedEntitiesBlindFireAndThrow", u"m_MaxTargetAngleBlindFire", u"m_TargetDistanceThrow", u"m_DistanceAngleRatioBlindFire" };

        // The mind of a player and their body, while a command is looked at
        struct Doer
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& service;
            const Mind mind;
            ScriptObject& person;

            Doer(ScriptMachine& machine, EngineState& s, ScriptObject& part)
                : m(machine), state(s), service(part), mind{ m, part }, person(The(m, Person(m, Field<ScriptObject*>(m, mind.Bridge(), u"m_Pawn")))) {}

            const Vector& Of(const char16_t* part) const { return Field<Vector>(m, Needed(m, service, part), u"m_Act"); }
            ScriptObject* Success() const { return Field<ScriptObject*>(m, service, u"m_ActionSuccess"); }
            ScriptObject* Failure() const { return Field<ScriptObject*>(m, service, u"m_ActionFail"); }
            ScriptObject& Own(const char16_t* cls) const { return Make(m, state, cls, &service); }
            ScriptObject* Locked() const { return As(m, KeptInMind(m, state, mind.Memory(), m.NameFrom(kLocked)), u"SHGameAI.AIAgentActor"); }
            void Lock(ScriptObject* agent) const { KeepInMind(m, state, mind.Memory(), m.NameFrom(kLocked), agent); }
            ScriptObject* Wrapped(ScriptObject& agent) const { return As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"Engine.Actor"); }
            Target Find(const Vector& from, const Vector& way, const TargetRules& rules) const { return FindTarget(m, state, service, from, way, rules); }
        };

        // ---- Attacks ----

        // 82BB3B28: when, in the animation for it, the hand lets go of what it throws; how fast it moves then, and where it is
        struct Release
        {
            float time;
            Vector speed, hand;
        };
        std::optional<Release> ReleaseOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            constexpr uint8_t kLetsGo = 6;
            constexpr double kNothing = 1e-08;
            ScriptObject* const tree = As(m, m.Use(Field<ScriptObject*>(m, mesh, u"Animations")), u"OurGameAnim.CustomAnimTree");
            const ScriptArray* const children = tree ? &Field<ScriptArray>(m, *tree, u"Children") : nullptr;
            ScriptObject* const stage = children && children->count > 0 ? As(m, m.Use(InList(m, *tree, u"Children", *children, 0).Get<ScriptObject*>(u"Anim")), u"OurGameAnim.AnimStageNode") : nullptr;
            ScriptObject* const branch = stage ? BranchNamed(m, *stage, m.NameFrom(u"Combat")) : nullptr;
            const int32_t child = branch ? ChildNamed(m, *branch, m.NameFrom(u"AttackThrow"), false) : -1;
            ScriptObject* const node = child == -1 ? nullptr : Persons::FirstSequence(m, *branch, child);
            ScriptObject* const sequence = node ? m.Use(Field<ScriptObject*>(m, *node, u"AnimSeq")) : nullptr;
            if (!sequence)
                return {};
            Release release{ -1.0f, {}, {} };
            const ScriptArray& notes = Field<ScriptArray>(m, *sequence, u"Notifies");
            for (int32_t i = 0; i < notes.count; i++)
            {
                const Members note = InList(m, *sequence, u"Notifies", notes, i);
                if (ScriptObject* const tells = As(m, note.Get<ScriptObject*>(u"Notify"), u"SHGame.SHInventoryAnimNotify"); tells && Field<uint8_t>(m, *tells, u"m_ID") == kLetsGo)
                {
                    release.time = note.Get<float>(u"Time");
                    break;
                }
            }
            if (release.time < 0.0f)
                return {};
            Vector hand;
            release.speed = SpeedOfBoneIn(m, state, mesh, *node, u"RightHand", release.time, &hand);
            const auto& to = Field<Matrix>(m, mesh, u"LocalToWorld").m;
            release.hand = { MulAdd(hand.x, to[0][0], MulAdd(to[2][0], hand.z, to[1][0] * hand.y)) + to[3][0], MulAdd(to[1][1], hand.y, MulAdd(to[2][1], hand.z, to[0][1] * hand.x)) + to[3][1],
                             MulAdd(to[1][2], hand.y, MulAdd(to[2][2], hand.z, to[0][2] * hand.x)) + to[3][2] };
            for (const float rate : { Field<float>(m, *sequence, u"RateScale"), Field<float>(m, *node, u"Rate") })
                if (double(rate) > kNothing)
                    release.time /= rate;
            return release;
        }

        struct Attacked
        {
            ScriptObject *action = nullptr, *who = nullptr;
        };
        Attacked StrikeAt(const Doer& d, const Vector& way, const Vector& place, ScriptObject* who)
        {
            ScriptObject& action = The(d.m, Strike(d.m, d.state, d.person, way, place));
            Field<ScriptObject*>(d.m, action, u"m_Target") = who;
            return { &action, who };
        }
        Attacked Blow(const Doer& d, const Vector& way)
        {
            const Vector& eyes = d.Of(u"m_PosHead");
            Target target = d.Find(eyes, way, kForBlows);
            if (!target.who)
                target = d.Find(eyes, way, kForLastBlows);
            return StrikeAt(d, target.direction, target.place, target.who);
        }

        Attacked Shot(const Doer& d, const Vector& way)
        {
            ScriptMachine& m = d.m;
            ScriptObject* const weapon = WeaponInHand(m, d.person);
            if (!weapon)
                return {};
            if (HasState(m, d.person, 0)) // the player aims
            {
                const Vector& to = Field<Vector>(m, d.service, u"m_AimingTarget");
                ScriptObject& input = The(m, d.mind.Find(u"Input", u"SHGameAI.SHAIServiceInput"));
                ScriptObject& action = Shoot(m, d.state, UnitTo(Field<Vector>(m, input, u"m_CameraPosition"), to), to);
                Field<ScriptObject*>(m, action, u"m_Target") = nullptr;
                return { &action, nullptr };
            }
            const auto range = float(Inside(m, KindOf(m, *weapon), u"m_XFire").Get<int32_t>(u"m_Range"));
            const Members fires = Inside(m, Needed(m, *weapon, u"m_WeaponSpec"), u"m_30Fire");
            TargetRules rules = kWithoutAim;
            rules.reach = range;
            Target target = d.Find(d.Of(u"m_PosHead"), way, rules);
            const Vector& hands = d.Of(u"m_PosHands");
            bool far_off = false;
            if (target.who)
            {
                const Vector spot = WeakSpotOf(m, d.state, The(m, AgentOf(m, d.state, target.who))), off{ spot.x - hands.x, spot.y - hands.y, spot.z - hands.z };
                target.direction = UnitTo(hands, spot);
                far_off = std::sqrt(MulAdd(off.y, off.y, MulAdd(off.x, off.x, off.z * off.z))) > fires.Get<float>(u"m_BlindfireDispersionDistance");
            }
            const Vector& to = target.direction;
            ScriptObject& action = Shoot(m, d.state, to, { hands.x + to.x * range, hands.y + range * to.y, hands.z + range * to.z });
            Field<ScriptObject*>(m, action, u"m_Target") = target.who;
            if (far_off)
                Field<float>(m, action, u"m_FireDispersion") = fires.Get<float>(u"m_BlindfireDispersion");
            return { &action, target.who };
        }

        Attacked ThrowIt(const Doer& d, const Vector& to_target)
        {
            constexpr float kSlowest = 400.0f, kNearest = 150.0f;
            ScriptMachine& m = d.m;
            if (!WeaponInHand(m, d.person))
                return {};
            const Vector& hands = d.Of(u"m_PosHands");
            Vector way = to_target, moves; // `moves`: the target
            Target target;
            if (!HasState(m, d.person, 0))
                target = d.Find(hands, way, kWithoutAim);
            else
            {
                ScriptObject& input = The(m, d.mind.Find(u"Input", u"SHGameAI.SHAIServiceInput"));
                const Vector from = Field<Vector>(m, input, u"m_CameraPosition");
                way = Field<Vector>(m, input, u"m_CameraRotation"), target.place = Field<Vector>(m, d.service, u"m_AimingTarget");
                if (ScriptObject* const locked = d.Locked())
                {
                    target.who = d.Wrapped(*locked), target.place = WeakSpotOf(m, d.state, *locked);
                    moves = Field<Vector>(m, The(m, target.who), u"Velocity");
                }
                else
                    target = d.Find(from, way, kWithoutAim);
                target.direction = { target.place.x - from.x, target.place.y - from.y, target.place.z - from.z };
            }
            const std::optional<Release> release = ReleaseOf(m, d.state, The(m, As(m, Field<ScriptObject*>(m, d.person, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent")));
            if (!release)
                return {};
            const auto flat = [&](const Vector& to) {
                const float x = to.x - hands.x, y = to.y - hands.y;
                return std::sqrt(MulAdd(x, x, y * y));
            };
            const auto more = [](float a, float b) { return a - b >= 0.0f ? a : b; };
            const Vector &swing = release->speed;
            const float speed = more(std::sqrt(MulAdd(swing.z, swing.z, MulAdd(swing.x, swing.x, swing.y * swing.y))), kSlowest), nearest = more(flat(release->hand), kNearest);
            if (!(flat(target.place) > nearest))
                return StrikeAt(d, target.direction, target.place, target.who);

            const std::optional<Meeting> meeting = Meet(hands, speed, release->time, target.place, moves);
            if (!meeting)
                return {};
            float time = meeting->time;
            Vector place = meeting->place, velocity;
            if (const std::optional<Vector> arc = Arc(hands, place, time))
                velocity = *arc;
            else
            {
                if (time > 0.0f)
                {
                    const float part = 1.0f / time;
                    velocity = { (place.x - hands.x) * part, part * (place.y - hands.y), part * (place.z - hands.z) };
                }
                else
                {
                    const Vector ahead = UnitVector(way, MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z)));
                    velocity = { ahead.x * speed, ahead.y * speed, ahead.z * speed }, time = 2.0f;
                    place = { hands.x + velocity.x * time, hands.y + velocity.y * time, hands.z + velocity.z * time };
                }
                // half way up
                const float square = MulAdd(velocity.x, velocity.x, velocity.y * velocity.y), fast = std::sqrt(MulAdd(velocity.z, velocity.z, square));
                Vector up = UnitVector({ velocity.x, velocity.y, 0.0f }, square);
                up.z = 1.0f, up = UnitVector(up, MulAdd(up.x, up.x, up.y * up.y) + 1.0f);
                velocity = { up.x * fast, up.y * fast, up.z * fast };
            }
            const Vector there{ place.x - hands.x, place.y - hands.y, place.z - hands.z };
            if (!(std::sqrt(MulAdd(there.x, there.x, MulAdd(there.z, there.z, there.y * there.y))) > nearest))
                return StrikeAt(d, there, place, target.who);
            ScriptObject& action = Throw(m, d.state, UnitVector(velocity, MulAdd(velocity.z, velocity.z, MulAdd(velocity.x, velocity.x, velocity.y * velocity.y))), place, velocity, time);
            Field<ScriptObject*>(m, action, u"m_Target") = target.who;
            if (Field<bool>(m, d.person, u"m_DebugDrawDirs"))
                throw NotWritten("showing where something is thrown to");
            return { &action, target.who };
        }

        // Whoever is attacked learns of it
        void WarnOf(const Doer& d, ScriptObject& victim, ScriptObject& attack, uint8_t how)
        {
            constexpr uint32_t kLies = 11;
            ScriptMachine& m = d.m;
            const float reach = how == 2 || how == 3 ? 4000.0f : how <= 1 && WeaponInHand(m, d.person) && Field<ScriptObject*>(m, *WeaponInHand(m, d.person), u"m_WeaponSpec") ? 250.0f : 0.0f; // function 388, 82CE6988
            ScriptObject& attacker = MakeThought(m, d.state, u"SHGameAI.AIAgentAttacker");
            Field<ScriptObject*>(m, attacker, u"m_WrappedObject") = &d.person, Field<float>(m, attacker, u"m_EffectiveAttackRange") = reach;
            Field<ScriptObject*>(m, attacker, u"m_AttackAction") = &attack;
            if (IsThere(m, attacker)) // 82CBACA0
                TickAgent(m, d.state, attacker, The(m, d.state.thoughts));
            GiveOrder(m, victim, MemoryRequest(m, d.state, m.NameFrom(u"AI_ActualAttacker"), &attacker));
            if (HasState(m, victim, kLies) && Field<uint8_t>(m, attack, u"m_Type") == 1) // a blow
                Field<bool>(m, attack, u"m_Finishing") = true;
        }

        ScriptObject* AttackFor(const Doer& d, ScriptObject& command)
        {
            enum How : uint8_t { kAtLocked, kNear, kThrown, kFired, kNoWay, kReleased };
            ScriptMachine& m = d.m;
            const uint8_t how = Field<uint8_t>(m, command, u"m_Type");
            const Vector way = ToWhere(m, d.service, Needed(m, command, u"m_Target"));
            Attacked done;
            if (how == kAtLocked || how == kNear)
            {
                ScriptObject* const locked = how == kAtLocked ? d.Locked() : nullptr;
                if (locked)
                {
                    const Vector at = PlaceOf(m, *locked);
                    done = StrikeAt(d, UnitTo(d.Of(u"m_PosHands"), at), at, d.Wrapped(*locked));
                }
                else
                    done = Blow(d, way);
            }
            else if (how == kThrown)
                done = ThrowIt(d, way);
            else if (how == kFired)
                done = Shot(d, way);
            if (!done.action)
                return d.Failure();
            if (ScriptObject* const victim = Person(m, done.who))
                WarnOf(d, *victim, *done.action, how);
            return done.action;
        }

        // ---- Things for the hands ----

        // What an SHGameAI.SHAICommandEquip means: the name of a thing, or of what the player usually has
        std::u16string NameOfThing(const Doer& d, const std::u16string& name)
        {
            ScriptMachine& m = d.m;
            const std::u16string folded = Folded(name);
            const auto is = [&](const char16_t* one) { return folded == Folded(one); };
            const bool gun = is(u"DefaultFireWeaponIdentifier");
            ScriptObject* best = nullptr;
            if (gun || is(u"DefaultMeleeWeaponIdentifier") || is(u"DefaultWeaponIdentifier"))
            {
                ScriptObject& bag = Needed(m, d.person, u"m_InventoryManager");
                const ScriptArray& slots = Field<ScriptArray>(m, bag, u"m_Slots");
                const auto harm = [&](ScriptObject& weapon) {
                    return float(Inside(m, KindOf(m, weapon), u"m_XMelee").Inside(u"m_Attack").Get<int32_t>(u"m_HitDamage")) * Inside(m, Needed(m, weapon, u"m_WeaponSpec"), u"m_30Melee").Get<float>(u"m_DamageCoef");
                };
                for (int32_t i = 0; i < slots.count; i++)
                {
                    ScriptObject* const weapon = As(m, InList(m, bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item"), u"SHGame.SHInventory_Weapon");
                    if (!weapon || !Inside(m, KindOf(m, *weapon), gun ? u"m_XFire" : u"m_XMelee").Get<bool>(u"m_Allowed"))
                        continue;
                    if (!best || (gun ? Field<int32_t>(m, *weapon, u"m_Ammo") > Field<int32_t>(m, *best, u"m_Ammo") : harm(*weapon) > harm(*best)))
                        best = weapon;
                }
            }
            else if (bool in_hand = false; (is(u"DefaultGadgetIdentifier") || name.empty()) && Is(m, d.person, u"SHGame.SHPlayerPawn"))
                best = LampOf(m, d.person, in_hand);
            return best ? Inside(m, Needed(m, *best, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID") : name;
        }

        // ---- Whom the player aims at ----

        ScriptObject& LookAtOne(const Doer& d, ScriptObject* who)
        {
            ScriptObject& action = d.Own(u"SHGame.PawnActionSetCameraTarget");
            Field<ScriptObject*>(d.m, action, u"m_Target") = who;
            return action;
        }
        Target TargetOfBlock(const Doer& d)
        {
            const Vector way = WayOfBlow(d.m, d.service, Field<uint8_t>(d.m, d.service, u"m_DefaultBlockDirection"), Field<uint8_t>(d.m, d.service, u"m_BlockControl"));
            return d.Find(d.Of(u"m_PosHead"), way, kForBlocks);
        }

        // 82CB21E0: how far one has to turn to somebody, from 0 to a whole circle
        float TurnTo(ScriptMachine& m, const Vector& from, const Vector& ahead, ScriptObject& agent)
        {
            const Vector at = PlaceOf(m, agent);
            float x = at.x - from.x, y = at.y - from.y; // 82403470
            const float square = MulAdd(x, x, y * y), scale = square > kTiny ? float(1.0 / std::sqrt(double(square))) : 0.0f;
            x *= scale, y *= scale;
            float along = MulAdd(x, ahead.x, y * ahead.y);
            const float aside = MulAdd(y, ahead.x, x * -ahead.y);
            along = along < -1.0f ? -1.0f : along < 1.0f ? along : 1.0f;
            const auto angle = float(std::acos(double(along)));
            return aside >= 0.0f ? angle : float(6.283185307179586 - double(angle));
        }

        ScriptObject* AimAtNext(const Doer& d, bool first) // the first one on one side, or on the other
        {
            constexpr uint32_t kInTheWay = 8343;
            ScriptMachine& m = d.m;
            ScriptObject* const locked = d.Locked();
            const Vector from = d.Of(u"m_PosBody");
            Vector ahead = d.Of(u"m_DirBody");
            if (locked)
            {
                const Vector at = PlaceOf(m, *locked);
                ahead = { at.x - from.x, at.y - from.y, at.z - from.z };
            }
            ahead.Normalize(kTiny);
            ScriptObject *const kind = m.Use(Field<ScriptObject*>(m, d.service, u"m_AutoTargetedEntitiesFireAndThrow")), *best = nullptr;
            float least = 0.0f;
            for (ScriptObject* const one : NearPerson(m, d.state, d.person, Field<float>(m, d.service, u"m_TargetDistanceThrow")))
            {
                if (one == &d.person || (locked && d.Wrapped(*locked) == one) || (kind && !IsOfKind(m, d.state, *kind, one)))
                    continue;
                if (const LineHit hit = WorldLine(m, d.state, &d.person, from, Field<Vector>(m, *one, u"Location"), {}, kInTheWay); hit.time < 1.0f && hit.actor != one)
                    continue;
                ScriptObject& agent = The(m, As(m, AgentOf(m, d.state, one), u"SHGameAI.AIAgentActor"));
                const float turn = TurnTo(m, from, ahead, agent);
                if (!best || (first ? turn < least : turn >= least))
                    best = &agent, least = turn;
            }
            if (!best)
                return d.Failure();
            d.Lock(best);
            return &LookAtOne(d, d.Wrapped(*best));
        }

        // ---- Commands with a name ----

        ScriptObject* RunOrNot(const Doer& d, bool runs)
        {
            ScriptObject& part = Needed(d.m, d.service, u"m_Running");
            ScriptObject*& owner = Field<ScriptObject*>(d.m, part, u"m_KeyOwner");
            if (owner && owner != &d.service)
                return d.Failure();
            owner = &d.service, Field<bool>(d.m, part, u"m_Req") = runs;
            return d.Success();
        }

        ScriptObject* ShowHolstered(const Doer& d, bool shows) // 82AF10B0
        {
            ScriptMachine& m = d.m;
            ScriptObject* const hands = Field<ScriptObject*>(m, d.person, u"m_InventoryController");
            if (!hands)
                return d.Failure();
            ScriptObject& bag = Needed(m, *hands, u"m_InvManager");
            for (int32_t i = Field<ScriptArray>(m, bag, u"m_Slots").count; i-- > 0;)
                if (ScriptObject& item = The(m, InList(m, bag, u"m_Slots", Field<ScriptArray>(m, bag, u"m_Slots"), i).Get<ScriptObject*>(u"m_Item")); Field<bool>(m, item, u"m_InHolster"))
                    ShowItem(m, d.state, item, shows);
            return d.Success();
        }

        // Whether it is one of these; then `action` is what is to be done.
        bool PlayersOwn(const Doer& d, ScriptName id, ScriptObject*& action)
        {
            enum : uint8_t { kOpen = 10, kClose = 11 };
            ScriptMachine& m = d.m;
            const auto is = [&](const char16_t* name) { return id == m.NameFrom(name); };
            const auto simply = [&](const char16_t* cls) { return &d.Own(cls); };
            const auto styled = [&](const char16_t* style) { return &ChangeStyle(m, d.state, style); };
            if (is(u"CombatStart") && !WeaponInHand(m, d.person))
                return false;
            if (is(u"CombatStart") || is(u"LocomotionStyleCombat"))
                action = styled(u"SHGame.LocomotionStyleCombat");
            else if (const bool closes = is(u"ClosePeekedDoor"); closes || is(u"OpenPeekedDoor"))
            {
                ScriptObject& door = Needed(m, d.mind.State(), u"m_DoorPeeked");
                action = &ToDo(m, d.state, closes ? u"SHGame.PawnActionClose" : u"SHGame.PawnActionOpen", MakeOffer(m, d.state, closes ? kClose : kOpen, d.person, The(m, d.Wrapped(door))));
            }
            else if (const bool ends = is(u"LeaveTrajectoryEnd"); ends || is(u"LeaveTrajectoryStart"))
                action = LeaveTrajectory(m, d.state, d.person, ends);
            else if (is(u"GadgetUse"))
                action = simply(u"SHGame.PawnActionGadgetUse");
            else if (is(u"RideStop"))
                action = simply(u"SHGame.PawnActionRideLeave");
            else if (is(u"Unequip"))
            {
                ScriptObject& now = d.mind.State();
                action = !Field<ScriptObject*>(m, now, u"m_CurrentItem") ? d.Failure() : simply(Field<bool>(m, now, u"m_DropOfCurrentItemRequired") ? u"SHGame.PawnActionDrop" : u"SHGame.PawnActionUnequip");
            }
            else if (const bool in = is(u"CameraZoomIn"); in || is(u"CameraZoomOut"))
            {
                action = simply(u"SHGame.PawnActionSetCameraZoom");
                Field<bool>(m, *action, u"m_Zoom") = in, Field<float>(m, *action, u"m_BlendTime") = 0.3f;
            }
            else if (is(u"TargetAtEnemy"))
            {
                const Vector way = WayOfBlow(m, d.service, Field<uint8_t>(m, d.service, u"m_DefaultAttackDirectionFire"), Field<uint8_t>(m, d.service, u"m_AttackControlFire"));
                const Target target = d.Find(d.Of(u"m_PosHead"), way, kForAims);
                d.Lock(As(m, AgentOf(m, d.state, target.who), u"SHGameAI.AIAgentActor"));
                action = &LookAtOne(d, target.who);
            }
            else if (is(u"EndRetargeting"))
                d.Lock(nullptr), action = &LookAtOne(d, nullptr);
            else if (is(u"TargetAtEnemyBlock"))
                action = &LookAtOne(d, TargetOfBlock(d).who);
            else if (const bool left = is(u"LeftRetarget"); left || is(u"RightRetarget"))
                action = AimAtNext(d, left);
            else if (is(u"BlockEnemy"))
            {
                const Vector way = TargetOfBlock(d).direction;
                action = simply(u"SHGame.PawnActionTurn"), Field<Vector>(m, *action, u"m_DesiredDirection") = way;
            }
            else if (is(u"ClearTargetedEnemy"))
                action = simply(u"SHGame.PawnActionSetCameraTarget");
            else if (is(u"SlideStart"))
                action = simply(u"SHGame.PawnActionSlideStart");
            else if (const bool runs = is(u"RunStart"); runs || is(u"RunStop"))
                action = RunOrNot(d, runs);
            else if (const bool shows = is(u"ShowHolsteredItems"); shows || is(u"HideHolsteredItems"))
                action = ShowHolstered(d, shows);
            else if (is(u"RunInputStop"))
            {
                if (ScriptObject* const player = As(m, Field<ScriptObject*>(m, d.mind.Bridge(), u"m_Controller"), u"SHGame.SHPlayerController")) // function 1280, 82BF7DD0
                    Field<bool>(m, *player, u"PressedRun") = false;
                action = d.Success();
            }
            else if (is(u"LocomotionStyleNormal"))
                action = styled(u"SHGame.LocomotionStyleNormal");
            else if (is(u"LocomotionStyleStrafe"))
                action = styled(u"SHGame.LocomotionStyleStrafe");
            else if (is(u"LocomotionStyleScaredNormal"))
                action = styled(u"SHGame.LocomotionStyleScaredNormal");
            else if (is(u"LocomotionStyleScaredDown"))
                action = styled(u"SHGame.LocomotionStyleScaredDown");
            else if (is(u"LocomotionStyleBlock"))
                action = styled(u"SHGame.LocomotionStyleBlock");
            else
                return false;
            return true;
        }
    }

    ScriptObject* DeedFor(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject* command)
    {
        constexpr uint8_t kReleased = 5;
        if (!command)
            return nullptr;
        for (const char16_t* const own : { u"SHGameAI.SHAIServiceResourcesAnneMarie", u"SHGameAI.SHAIServiceResourcesBogeyman", u"SHGameAI.SHAIServiceResourcesFlirt", u"SHGameAI.SHAIServiceResourcesMiner",
                                           u"SHGameAI.SHAIServiceResourcesNapier", u"SHGameAI.SHAIServiceResourcesPrisoner", u"SHGameAI.SHAIServiceResourcesScreamer", u"SHGameAI.SHAIServiceResourcesShadowDoll" })
            if (IsJust(m, service, own)) // 82CE6D60, 82CE6DF0, 82CE7138, 82CE7378, 82CE7BD0, 82CED578, 82CED800, 82CEDEE8
                throw NotWritten("what a monster of its own kind does");
        if (!IsJust(m, service, u"SHGameAI.SHAIServiceResourcesPlayer"))
            return DeedForAnybody(m, state, service, *command);
        if (Is(m, *command, u"SHGameAI.SHAICommandAttack") && Field<uint8_t>(m, *command, u"m_Type") == kReleased)
            return &Make(m, state, u"SHGame.PawnActionAttackReleased", &service);
        const Doer d(m, state, service);
        if (Is(m, *command, u"SHGameAI.SHAICommandAttack"))
            return AttackFor(d, *command);
        if (Is(m, *command, u"SHGameAI.SHAICommandEquip"))
        {
            const std::u16string name = NameOfThing(d, Field<std::u16string>(m, *command, u"m_ItemName"));
            if (name.empty())
                return d.Failure();
            ScriptObject& action = d.Own(u"SHGame.PawnActionEquip");
            Field<std::u16string>(m, action, u"m_ItemName") = name;
            return &action;
        }
        if (Is(m, *command, u"SHGameAI.SHAICommandBlock"))
        {
            const Target target = d.Find(d.Of(u"m_PosHead"), ToWhere(m, service, Needed(m, *command, u"m_Target")), kForBlocks);
            ScriptObject& action = d.Own(u"SHGame.PawnActionBlockStart");
            Field<ScriptObject*>(m, action, u"m_Target") = target.who, Field<Vector>(m, action, u"m_Direction") = target.direction;
            return &action;
        }
        if (Is(m, *command, u"SHGameAI.SHAICommandPeekDoor"))
        {
            ScriptObject& action = Make(m, state, u"SHGame.PawnActionPeek");
            Field<float>(m, action, u"m_Progress") = Field<float>(m, *command, u"m_Progress");
            return &action;
        }
        if (ScriptObject* action = nullptr; Is(m, *command, u"SHGameAI.SHAICommandBodyAnim") && PlayersOwn(d, Field<ScriptName>(m, *command, u"m_AnimID"), action))
            return action;
        return DeedForAnybody(m, state, service, *command);
    }
}
