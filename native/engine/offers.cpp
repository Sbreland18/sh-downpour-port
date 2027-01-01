#include "offers.h"

#include "aims.h"
#include "components.h"
#include "doors.h"
#include "level_steps.h"
#include "scalar_math.h"
#include "reach.h"
#include "sequences.h"
#include "text.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Way : uint8_t // SHInteraction.E_InteractionId
        {
            kBeginOwn = 21,
            kEndOwn = 22,
            kUsePlace = 1,
            kHide,
            kLeaveHiding,
            kPullOut,
            kWalkAlong,
            kPickUp = 7,
            kTryDoor,
            kOpen = 10,
            kClose,
            kLock,
            kUnlock,
            kExamine,
            kReadHint,
            kUse,
            kUseItem,
            kStartPushing = 19,
            kStopPushing,
            kUnlockKnown = 26, // a door that was found locked before
        };
        // The hint for each of them, 82B11378
        constexpr const char16_t* kHints[] = { u"None", u"ActionPointUse", u"HidespotEnter", u"HidespotLeave", u"HidespotTakeOut", u"TrajectoryEnter", u"TrajectoryLeave", u"PickUp", u"Open", u"Peek",
            u"Open", u"Close", u"Lock", u"Unlock", u"Examine", u"BriefInfo", u"Use", u"OpenInventory", u"Push", u"PushStart", u"PushStop", u"None", u"None", u"SetOnFire", u"None", u"None", u"Unlock" };
        constexpr uint8_t kByHand = 2;      // of SHInteraction.E_InteractionExecution
        constexpr uint8_t kLiesThere = 2;   // of SHPickupFactory.E_PickupFactoryState
        constexpr float kLeast = 0x1.5798eep-27f;
        constexpr uint32_t kSeen = 0x2097, kSeenThroughPeople = 0x2497, kSeenOfPlaces = 0x202097, kInTheWay = 0x20DF; // how a line looks for what is in its way

        template <typename T> void Add(const ObjectVariable& element, ScriptArray& list, const T& one)
        {
            InsertInArray(element, list, list.count, 1);
            reinterpret_cast<T*>(list.data)[list.count - 1] = one;
        }

        ScriptObject* Person(ScriptMachine& m, ScriptObject* who) { return As(m, who, u"SHGame.SHPawn"); }
        Vector Eyes(ScriptMachine& m, ScriptObject& who) { return EyesOf(m, who); }
        Vector Ahead(const Rotator& turn) // 8234FF38
        {
            const Matrix axes = Matrix::FromRotationAndOrigin(turn, {});
            return { axes.m[0][0], axes.m[0][1], axes.m[0][2] };
        }
        Vector AheadOf(ScriptMachine& m, ScriptObject& who) { return Ahead(Field<Rotator>(m, who, u"Rotation")); }

        // One of the title's distances and angles for what can be used
        LookRange RangeOf(ScriptMachine& m, EngineState& state, int32_t which)
        {
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
            const ScriptArray* const all = game ? &Field<ScriptArray>(m, *game, u"m_InteractionRangeDesc") : nullptr;
            if (!all || which >= all->count)
                throw ScriptError("a game that does not know how far one can reach");
            const Members one = InList(m, *game, u"m_InteractionRangeDesc", *all, which);
            return { one.Get<float>(u"m_1stDistXY"), one.Get<float>(u"m_1stDefAngle"), one.Get<float>(u"m_2ndDistXY"), one.Get<float>(u"m_2ndDefAngle"), one.Get<float>(u"m_MaxDistZ") };
        }

        // 82B11378: one way to use something
        ScriptObject& Offer(ScriptMachine& m, EngineState& state, uint8_t what, ScriptObject& who, ScriptObject& target, uint8_t execution = kByHand, uint8_t type = 0, ScriptObject* places = nullptr, ScriptObject* data = nullptr)
        {
            ScriptObject* const made = m.MakeObject(m.Program().Find(u"SHGame.SHInteraction"), state.transient, {}, nullptr);
            if (!made)
                throw ScriptError("a way to use something that cannot be made");
            Field<uint8_t>(m, *made, u"m_ID") = what, Field<uint8_t>(m, *made, u"m_Execution") = execution, Field<uint8_t>(m, *made, u"m_Type") = type;
            Field<ScriptName>(m, *made, u"m_Hint") = m.NameFrom(what < std::size(kHints) ? kHints[what] : u"None");
            Field<ScriptObject*>(m, *made, u"m_Instigator") = &who, Field<ScriptObject*>(m, *made, u"m_Target") = &target;
            Field<ScriptObject*>(m, *made, u"m_ExecDesc") = places, Field<ScriptObject*>(m, *made, u"m_Data") = data;
            Add(ElementOf(m, *made, u"m_TargetPoints"), Field<ScriptArray>(m, *made, u"m_TargetPoints"), Field<Vector>(m, target, u"Location"));
            return *made;
        }
        void AimAt(ScriptMachine& m, ScriptObject& offer, const std::vector<Vector>& places)
        {
            ScriptArray& points = Field<ScriptArray>(m, offer, u"m_TargetPoints");
            ResizeArray(ElementOf(m, offer, u"m_TargetPoints"), points, int32_t(places.size()));
            std::copy(places.begin(), places.end(), reinterpret_cast<Vector*>(points.data));
        }
        bool OfferAt(ScriptMachine& m, EngineState& state, uint8_t what, ScriptObject& who, ScriptObject& target, const std::vector<Vector>& places, std::vector<ScriptObject*>& found)
        {
            if (places.empty())
                return false;
            found.push_back(&Offer(m, state, what, who, target));
            AimAt(m, *found.back(), places);
            return true;
        }

        // Whether somebody may take a thing at all, and the player's movements for it are there
        bool MayTake(ScriptMachine& m, EngineState& state, ScriptObject& who, ScriptObject* thing)
        {
            constexpr uint8_t kCharles = 2, kDenise = 3; // of EPawnType
            if (!thing)
                return false;
            const Members may = Inside(m, *m.Use(thing), u"m_PickupPermission");
            const uint8_t kind = Field<uint8_t>(m, who, u"m_PawnType");
            if (!(may.Get<bool>(u"m_Charles") && kind == kCharles) && !(may.Get<bool>(u"m_Denise") && kind == kDenise) && !may.Get<bool>(u"m_Enemies"))
                return false;
            if (!state.animations)
                return true;
            const std::u16string name = Folded(Inside(m, *thing, u"m_Data").Get<std::u16string>(u"m_ID")); // 82BF5D38
            const ScriptArray& known = Field<ScriptArray>(m, *state.animations, u"m_ItemRecords");
            for (int32_t i = 0; i < known.count; i++)
                if (const Members one = InList(m, *state.animations, u"m_ItemRecords", known, i); Folded(one.Get<std::u16string>(u"m_ItemID")) == name)
                    return one.Get<int32_t>(u"m_ToLoad") == 0;
            return false;
        }

        Vector PlaceOf(ScriptMachine& m, ScriptObject* mesh)
        {
            if (!mesh)
                throw ScriptError("a thing to pick up without a mesh");
            const Matrix& at = Field<Matrix>(m, *m.Use(mesh), u"LocalToWorld"); // lfs f0,168(r11) / lfs f13,164(r11) / lfs f12,160(r11)
            return { at.m[3][0], at.m[3][1], at.m[3][2] };
        }
        // 82712090: nowhere if the mesh has no such point
        Vector PointOn(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName name)
        {
            Matrix at;
            if (!Is(m, mesh, u"Engine.SkeletalMeshComponent"))
                throw ScriptError("a point of a mesh that has no bones");
            return SocketOnMesh(m, state, mesh, m.World().Names().Text(name).c_str(), at) ? Vector{ at.m[3][0], at.m[3][1], at.m[3][2] } : Vector{};
        }

        // 82C33C90, 82C366E0, 82C3C040
        bool GlowsAsPickup(ScriptMachine& m, ScriptObject& what)
        {
            constexpr uint8_t kTaken = 4; // of SHPickup.E_PickupState
            const auto is = [&](const char16_t* flag) { return Field<bool>(m, what, flag); };
            if (Is(m, what, u"SHGame.SHPickup"))
                return is(u"m_Pickable") && Field<uint8_t>(m, what, u"m_State") != kTaken;
            if (Is(m, what, u"SHGame.SHPickupStack"))
                return is(u"m_Valid") && is(u"m_Enabled");
            if (!Is(m, what, u"SHGame.SHPickupFactory") || !is(u"m_Enabled") || Field<uint8_t>(m, what, u"m_State") != kLiesThere)
                return false;
            if (!Is(m, what, u"SHGame.SHPickupFactory_Weapon")) // function 932
                return true;
            ScriptObject* const weapon = m.Use(Field<ScriptObject*>(m, what, u"m_XWeaponSpec")); // 82C3AA30
            return weapon && Inside(m, *weapon, u"m_10Basic").Get<bool>(u"m_Pickable");
        }

        // 82C36400
        bool OffersOf_Factory(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            ScriptObject* const body = GlowsAsPickup(m, what) ? Person(m, &who) : nullptr;
            if (!body || !MayTake(m, state, *body, Field<ScriptObject*>(m, what, u"m_ItemDef")))
                return false;
            const LookRange range = RangeOf(m, state, 1);
            const Vector ahead = AheadOf(m, *body), eyes = Eyes(m, *body), &here = Field<Vector>(m, *body, u"Location");
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, what, u"m_Model"));
            std::vector<Vector> places;
            const auto look = [&](const Vector& at) {
                if (IsInRange(range, at, here, ahead, true) && Sees(m, state, *body, eyes, &what, at, kSeen))
                    places.push_back(at);
            };
            look(PlaceOf(m, mesh));
            const ScriptArray& points = Field<ScriptArray>(m, what, u"m_Targeting");
            for (int32_t i = points.count; i-- > 0;)
                look(PointOn(m, state, *mesh, reinterpret_cast<ScriptName*>(points.data)[i]));
            return OfferAt(m, state, kPickUp, who, what, places, found);
        }

        // 82C3BDF8: a heap of things
        bool OffersOf_Stack(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            ScriptObject* const body = GlowsAsPickup(m, what) ? Person(m, &who) : nullptr;
            if (!body)
                return false;
            ScriptObject* thing = nullptr; // function 892
            if (Is(m, what, u"SHGame.SHPickupStack_Weapon")) // 82C3C4C8
            {
                const ScriptArray& all = Field<ScriptArray>(m, what, u"m_SpawnItem");
                const int32_t next = Field<int32_t>(m, what, u"m_NextIndex");
                if (next < 0 || next >= all.count)
                    throw ScriptError("a heap of weapons that has no next one");
                thing = InList(m, what, u"m_SpawnItem", all, next).Get<ScriptObject*>(u"m_Def");
            }
            if (!MayTake(m, state, *body, thing))
                return false;
            const LookRange range = RangeOf(m, state, 1);
            const Vector ahead = AheadOf(m, *body), eyes = Eyes(m, *body), &here = Field<Vector>(m, *body, u"Location");
            std::vector<Vector> places;
            const ScriptArray& points = Field<ScriptArray>(m, what, u"m_TarPoints");
            for (int32_t i = points.count; i-- > 0;)
                if (const Vector& at = reinterpret_cast<Vector*>(points.data)[i]; IsInRange(range, at, here, ahead, true) && Sees(m, state, *body, eyes, &what, at, kSeen))
                    places.push_back(at);
            return OfferAt(m, state, kPickUp, who, what, places, found);
        }

        // 82C32F08: whether somebody can get at a thing that lies there. What is right in front of it does not matter, nor do the dead.
        bool GetsAt(ScriptMachine& m, EngineState& state, ScriptObject& who, const LookRange& range, const Vector& ahead, const Vector& eyes, ScriptObject& what, const Vector& at)
        {
            constexpr uint32_t kDead = 11;
            if (!IsInRange(range, at, Field<Vector>(m, who, u"Location"), ahead, true))
                return false;
            const float x = at.x - eyes.x, y = at.y - eyes.y, z = at.z - eyes.z;
            const float close = 1.0f - 3.0f / std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
            for (const LineHit& hit : WorldHits(m, state, &who, eyes, at, {}, kSeenThroughPeople))
            {
                if (hit.actor == &what)
                    return true;
                if (!hit.actor || !Field<bool>(m, *hit.actor, u"bBlockActors") || !(hit.time < close))
                    continue;
                if (ScriptObject* const other = Person(m, hit.actor); !other || !HasState(m, *other, kDead))
                    return false;
            }
            return true;
        }

        // 82C33970: a thing that lies there
        bool OffersOf_Thing(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            if (!Field<bool>(m, what, u"m_Pickable") || Field<ScriptObject*>(m, what, u"m_Interaction"))
                return false;
            if (const Vector& v = Field<Vector>(m, what, u"Velocity"); MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y)) > 19600.0f)
                return false;
            ScriptObject* const body = Person(m, &who);
            if (!body)
                return false;
            ScriptObject* const thing = m.Use(Field<ScriptObject*>(m, what, u"m_Item"));
            if (!thing)
                throw ScriptError("something to pick up that is empty");
            if (!MayTake(m, state, *body, Field<ScriptObject*>(m, *thing, u"m_Definition")))
                return false;
            const LookRange range = RangeOf(m, state, 1);
            const Vector ahead = AheadOf(m, *body), eyes = Eyes(m, *body);
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *thing, u"m_Mesh"));
            std::vector<Vector> places;
            const auto look = [&](const Vector& at) {
                if (GetsAt(m, state, *body, range, ahead, eyes, what, at))
                    places.push_back(at);
            };
            look(PlaceOf(m, mesh));
            const ScriptArray& points = Field<ScriptArray>(m, what, u"m_Targeting");
            for (int32_t i = points.count; i-- > 0;)
                look(PointOn(m, state, *mesh, reinterpret_cast<ScriptName*>(points.data)[i]));
            return OfferAt(m, state, kPickUp, who, what, places, found);
        }

        // 82C3C888: a place that a level's event graph makes useful
        bool OffersOf_Trigger(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            ScriptObject* const body = Person(m, &who);
            if (!body || !Field<bool>(m, what, u"m_OfferUse"))
                return false;
            const Vector& here = Field<Vector>(m, *body, u"Location");
            Vector at = Field<Vector>(m, what, u"Location");
            if (!Field<bool>(m, what, u"m_DistFromCenter")) // its edge towards the person
            {
                float x = here.x - at.x, y = here.y - at.y;
                const float squared = MulAdd(x, x, y * y);
                if (squared != 1.0f)
                {
                    const float by = squared < 0x1.5798eep-27f ? 0.0f : float(1.0 / std::sqrt(double(squared)));
                    x = squared < 0x1.5798eep-27f ? 0.0f : by * x, y = squared < 0x1.5798eep-27f ? 0.0f : by * y;
                }
                const float radius = Field<float>(m, what, u"m_CylRadius");
                at.x += x * radius, at.y += y * radius, at.z += 0.0f * radius;
            }
            if (!IsInRange(RangeOf(m, state, 0), at, here, AheadOf(m, *body), true) || !Sees(m, state, *body, here, &what, at, kSeen))
                return false;
            return OfferAt(m, state, kUse, who, what, { at }, found);
        }

        // Function 940: whether somebody notices a place. 82B2C600, and 82ACE3D0 for those that have a distance
        bool Notices(ScriptMachine& m, EngineState& state, ScriptObject* who, ScriptObject& what)
        {
            if (!who)
                return false;
            if (Is(m, what, u"SHGame.SHMapEntity"))
            {
                const Vector &a = Field<Vector>(m, what, u"Location"), &b = Field<Vector>(m, *who, u"Location");
                const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
                if (std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y))) > Field<float>(m, what, u"Distance"))
                    return false;
            }
            Vector low, high;
            ActorBox(m, what, low, high);
            return Sees(m, state, *who, Eyes(m, *who), &what, { (high.x + low.x) * 0.5f, (high.y + low.y) * 0.5f, (high.z + low.z) * 0.5f }, kSeenOfPlaces);
        }
        // A flat direction of length 1
        struct Flat
        {
            float x = 0, y = 0;
        };
        Flat FlatOf(float x, float y, float squared)
        {
            if (squared == 1.0f)
                return { x, y };
            if (squared < kLeast)
                return {};
            const float by = float(1.0 / std::sqrt(double(squared)));
            return { by * x, by * y };
        }
        float AngleBetween(const Flat& a, const Flat& b) // in degrees
        {
            const float same = MulAdd(a.x, b.x, MulAdd(a.y, b.y, 0.0f));
            return float(Acos(same < -1.0f ? -1.0f : same < 1.0f ? same : 1.0f)) * 57.29578f;
        }
        // 82B1A418: whether a place is ahead of somebody, within an angle that is twice as wide close by
        bool IsAhead(const Vector& place, const Vector& from, const Vector& ahead, float angle)
        {
            const float x = place.x - from.x, y = place.y - from.y, z = place.z - from.z, flat = MulAdd(y, y, x * x);
            const float half = MulAdd(z, z, flat) < 10000.0f ? angle * 0.5f * 2.0f : angle * 0.5f;
            return !(AngleBetween(FlatOf(x, y, flat), FlatOf(ahead.x, ahead.y, MulAdd(ahead.x, ahead.x, ahead.y * ahead.y))) > half);
        }
        // 82B17A20: the same for a point that may have an angle and a side of its own
        bool IsAhead(ScriptMachine& m, ScriptObject& point, const Vector& from, const Vector& ahead, float angle)
        {
            if (const float own = Field<float>(m, point, u"m_Deflection"); own > 0.0f)
                angle = own;
            if (Field<bool>(m, point, u"m_UseOwnDir"))
            {
                const Rotator& turn = Field<Rotator>(m, point, u"Rotation");
                const float x = -(CosOfAngle(turn.yaw) * CosOfAngle(turn.pitch)), y = -(SinOfAngle(turn.yaw) * CosOfAngle(turn.pitch));
                return !(AngleBetween(FlatOf(ahead.x, ahead.y, MulAdd(ahead.y, ahead.y, ahead.x * ahead.x)), FlatOf(x, y, MulAdd(y, y, x * x))) > angle * 0.5f);
            }
            const Vector& at = Field<Vector>(m, point, u"Location");
            const float x = at.x - from.x, y = at.y - from.y, z = at.z - from.z;
            const float half = MulAdd(z, z, x * x) + y * y < 10000.0f ? angle * 0.5f * 2.0f : angle * 0.5f;
            return !(AngleBetween(FlatOf(ahead.x, ahead.y, MulAdd(ahead.x, ahead.x, ahead.y * ahead.y)), FlatOf(x, y, x * x + y * y)) > half);
        }

        ScriptObject& Made(ScriptMachine& m, EngineState& state, const char16_t* cls, ScriptObject* owner = nullptr)
        {
            ScriptObject* const made = m.MakeObject(m.Program().Find(cls), owner ? owner : state.transient, {}, nullptr);
            if (!made)
                throw ScriptError("what a way to use something is about cannot be made");
            return *made;
        }

        // Where somebody has to stand to begin, and which way they face there
        struct Start
        {
            Vector at, way;
        };
        using Starts = std::vector<Start>;
        ScriptObject& PlacesFor(ScriptMachine& m, EngineState& state, const Starts& starts) // 82B11890
        {
            ScriptObject& made = Made(m, state, u"SHGame.SHInteractionExecDesc");
            ScriptArray& points = Field<ScriptArray>(m, made, u"m_Points");
            for (const Start& one : starts)
                Add(ElementOf(m, made, u"m_Points"), points, one);
            return made;
        }

        // 82B14790: whether something solid is between two places, but for the last bit of the way
        bool IsBlocked(ScriptMachine& m, EngineState& state, ScriptObject& who, const Vector& from, const Vector& to, const Vector& extent)
        {
            const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
            const float close = 1.0f - 8.0f / std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
            for (const LineHit& hit : WorldHits(m, state, &who, from, to, extent, kInTheWay))
                if (hit.time > close)
                    return false;
                else if (!hit.actor || Field<bool>(m, *hit.actor, u"bBlockActors"))
                    return true;
            return false;
        }
        // 82B148C0: whether somebody cannot get to a place where they would begin. With a size, the body has to fit in there, too.
        bool IsOutOfReach(ScriptMachine& m, EngineState& state, ScriptObject& who, const Vector& at, float size)
        {
            const Vector above{ at.x, at.y, at.z + 5.0f };
            if (IsBlocked(m, state, who, Eyes(m, who), above, {}))
                return true;
            if (!(size > 0.0f))
                return false;
            const Vector body = ActorExtent(m, who);
            const Vector low{ at.x, at.y, above.z + body.x };
            const float higher = MulSub(body.z - body.x, 2.0f, 5.0f);
            return IsBlocked(m, state, who, { at.x, at.y, (-higher >= 0.0f ? 0.0f : higher) + low.z }, low, { body.x * size, body.x * size, body.x });
        }
        void KeepReachable(ScriptMachine& m, EngineState& state, ScriptObject& who, bool fits, Starts& starts) // 82B1D5C0
        {
            for (size_t i = starts.size(); i-- > 0;)
                if (IsOutOfReach(m, state, who, starts[i].at, fits ? 0.75f : -1.0f))
                {
                    starts[i] = starts.back();
                    starts.pop_back();
                }
        }

        float HeightOf(ScriptMachine& m, ScriptObject& who)
        {
            ScriptObject* const cylinder = m.Use(Field<ScriptObject*>(m, who, u"CylinderComponent"));
            if (!cylinder)
                throw ScriptError("somebody without a size");
            return Field<float>(m, *cylinder, u"CollisionHeight");
        }
        Vector FeetOf(ScriptMachine& m, ScriptObject& who)
        {
            const Vector& at = Field<Vector>(m, who, u"Location");
            return { at.x, at.y, at.z - HeightOf(m, who) };
        }

        // Function 292 of ActionPoint2Entry: whether somebody is where one can begin
        bool IsAtEntry(ScriptMachine& m, ScriptObject& entry, ScriptObject& who)
        {
            const Vector& here = Field<Vector>(m, who, u"Location");
            const auto flat = [](const Vector& a, const Vector& b) {
                const float x = a.x - b.x, y = a.y - b.y;
                return MulAdd(y, y, x * x);
            };
            if (Is(m, entry, u"SHGame.ActionPoint2Entry_None"))
                return true;
            if (Is(m, entry, u"SHGame.ActionPoint2Entry_Volume")) // 82B1DFD0
            {
                ScriptObject* const volume = m.Use(Field<ScriptObject*>(m, entry, u"m_Volume"));
                if (!volume)
                    throw ScriptError("a place that begins in a volume it does not have");
                const ScriptArray& inside = Field<ScriptArray>(m, *volume, u"Touching");
                for (int32_t i = 0; i < inside.count; i++)
                    if (At(inside, i) == &who)
                        return true;
                return false;
            }
            if (Is(m, entry, u"SHGame.ActionPoint2Entry_Line")) // 82B1D9A0
            {
                const ScriptArray& nodes = Field<ScriptArray>(m, entry, u"m_Nodes");
                const float distance = Field<float>(m, entry, u"m_Distance");
                for (int32_t i = 0; i < nodes.count - 1; i++)
                {
                    ScriptObject *const from = m.Use(At(nodes, i)), *const to = m.Use(At(nodes, i + 1));
                    if (!from || !to)
                        continue;
                    const Vector &a = Field<Vector>(m, *from, u"Location"), &b = Field<Vector>(m, *to, u"Location"); // 8234F230
                    const Vector way{ b.x - a.x, b.y - a.y, b.z - a.z };
                    const float along = -1.0f / MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) * MulAdd(a.y - here.y, way.y, MulAdd(a.z - here.z, way.z, (a.x - here.x) * way.x));
                    const float part = along < 0.0f ? 0.0f : along < 1.0f ? along : 1.0f;
                    if (flat(here, { a.x + way.x * part, a.y + way.y * part, 0.0f }) < distance * distance)
                        return true;
                }
                return false;
            }
            if (!Is(m, entry, u"SHGame.ActionPoint2Entry_Point")) // 82B1DD18
                return false;
            ScriptObject& place = *m.Use(Field<ScriptObject*>(m, entry, u"m_ActionPoint"));
            const Vector& at = Field<Vector>(m, place, u"Location");
            const float distance = Field<float>(m, entry, u"m_Distance");
            const bool from_points = Field<bool>(m, entry, u"m_FromIP");
            bool near_by = flat(here, at) < distance * distance;
            if (!near_by && !from_points)
                return false;
            constexpr float kHeight = 150.0f;
            if (!(at.z - Eyes(m, who).z < kHeight) || !(FeetOf(m, who).z - at.z < kHeight))
                return false;
            const ScriptArray& points = Field<ScriptArray>(m, place, u"m_InteractionPoints");
            if (from_points && points.count != 0)
            {
                near_by = false;
                for (int32_t i = points.count; i-- > 0 && !near_by;)
                    near_by = flat(here, Field<Vector>(m, *m.Use(At(points, i)), u"Location")) < distance * distance;
            }
            return near_by;
        }

        // Function 288: where somebody could begin
        Starts StartsOf(ScriptMachine& m, EngineState& state, ScriptObject& entry, ScriptObject& who)
        {
            ScriptObject* const its = m.Use(Field<ScriptObject*>(m, entry, u"m_ActionPoint"));
            if (!its)
                throw ScriptError("a way to begin without a place");
            ScriptObject& place = *its;
            const Vector& at = Field<Vector>(m, place, u"Location");
            Starts starts;
            if (Is(m, entry, u"SHGame.ActionPoint2Entry_None")) // 82B1DB70
                starts.push_back({ FeetOf(m, who), AheadOf(m, place) });
            else if (Is(m, entry, u"SHGame.ActionPoint2Entry_Point") || Is(m, entry, u"SHGame.ActionPoint2Entry_Volume")) // 82B1DC28, 82B1DEC0
            {
                const bool there = Field<bool>(m, entry, u"m_ForcePos");
                starts.push_back({ there ? at : FeetOf(m, who), AheadOf(m, Field<bool>(m, entry, u"m_ForceDir") ? place : who) });
                if (there)
                    KeepReachable(m, state, who, Field<bool>(m, entry, u"m_CheckEntry"), starts);
            }
            else if (Is(m, entry, u"SHGame.ActionPoint2Entry_Line")) // 82B1D788
            {
                enum : uint8_t { kWhereOneIs, kAtPlace, kAtNodes }; // E_AP2LineEntryPos
                const Vector way = AheadOf(m, Field<uint8_t>(m, entry, u"m_EntryDir") ? place : who);
                const uint8_t where = Field<uint8_t>(m, entry, u"m_EntryPos");
                if (where == kWhereOneIs)
                    return { { FeetOf(m, who), way } };
                if (where == kAtPlace)
                    starts.push_back({ at, way });
                else if (where == kAtNodes) // and halfway between them
                {
                    const ScriptArray& nodes = Field<ScriptArray>(m, entry, u"m_Nodes");
                    ScriptObject* const last = nodes.count > 0 ? m.Use(At(nodes, nodes.count - 1)) : nullptr;
                    if (!last)
                        throw ScriptError("a line to begin at without its last point");
                    for (int32_t i = 0; i < nodes.count - 1; i++)
                    {
                        ScriptObject *const from = m.Use(At(nodes, i)), *const to = m.Use(At(nodes, i + 1));
                        if (!from || !to)
                            continue;
                        const Vector &a = Field<Vector>(m, *from, u"Location"), &b = Field<Vector>(m, *to, u"Location");
                        starts.push_back({ a, way });
                        starts.push_back({ { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f }, way });
                    }
                    starts.push_back({ Field<Vector>(m, *last, u"Location"), way });
                }
                KeepReachable(m, state, who, Field<bool>(m, entry, u"m_CheckEntry"), starts);
            }
            return starts;
        }

        // Function 292 of ActionPoint2Condition. 82B26A10: whether somebody has one of some things in their hand
        bool MayBegin(ScriptMachine& m, ScriptObject* condition, ScriptObject& who)
        {
            if (!condition || !Is(m, *m.Use(condition), u"SHGame.ActionPoint2Condition_CurrentItem"))
                return true;
            ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, who, u"m_InventoryController"));
            const ScriptArray* const hands = bag ? &Field<ScriptArray>(m, *bag, u"m_AttachPoints") : nullptr;
            ScriptObject* const item = hands && hands->count > 0 ? m.Use(InList(m, *bag, u"m_AttachPoints", *hands, 0).Get<ScriptObject*>(u"m_Item")) : nullptr;
            if (!item)
                return false;
            const std::u16string name = Folded(Inside(m, *m.Use(Field<ScriptObject*>(m, *item, u"m_Definition")), u"m_Data").Get<std::u16string>(u"m_ID"));
            const ScriptArray& wanted = Field<ScriptArray>(m, *condition, u"m_Items");
            const std::u16string* const all = reinterpret_cast<const std::u16string*>(wanted.data);
            return std::any_of(all, all + wanted.count, [&](const std::u16string& one) { return Folded(one) == name; });
        }

        // Function 296. 82B26A90: whether the player has pushed the stick forwards for a while
        bool MayUse(ScriptMachine& m, ScriptObject* condition, ScriptObject& who)
        {
            if (!condition || !Is(m, *m.Use(condition), u"SHGame.ActionPoint2Condition_PlayerMovesForward"))
                return true;
            if (!Is(m, who, u"SHGame.SHPlayerPawn"))
                throw NotWritten("a place that somebody else than the player uses by walking on");
            const Vector& stick = Field<Vector>(m, who, u"InputMove");
            if (const float least = Field<float>(m, *condition, u"m_Deflection"); MulAdd(stick.x, stick.x, stick.y * stick.y) < least * least)
                return false;
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, who, u"Controller"), u"Engine.PlayerController"); // 82ADAA18
            ScriptObject* const input = controller ? As(m, Field<ScriptObject*>(m, *controller, u"PlayerInput"), u"SHGame.SHPlayerInput") : nullptr;
            if (!input)
                return false;
            ScriptArray& records = Field<ScriptArray>(m, *condition, u"m_Records");
            int32_t which = records.count;
            while (which-- > 0)
                if (InList(m, *condition, u"m_Records", records, which).Get<ScriptObject*>(u"m_Input") == input)
                    break;
            if (which < 0)
            {
                which = records.count;
                InsertInArray(ElementOf(m, *condition, u"m_Records"), records, which, 1);
                InList(m, *condition, u"m_Records", records, which).Get<ScriptObject*>(u"m_Input") = input;
            }
            const Rotator& turn = Field<Rotator>(m, who, u"Rotation");
            const Vector& moves = Field<Vector>(m, who, u"MoveVelocity");
            const float x = CosOfAngle(turn.yaw) * CosOfAngle(turn.pitch), y = SinOfAngle(turn.yaw) * CosOfAngle(turn.pitch);
            const Flat ahead = FlatOf(x, y, MulAdd(x, x, y * y)), way = FlatOf(moves.x, moves.y, MulAdd(moves.x, moves.x, moves.y * moves.y));
            const Members record = InList(m, *condition, u"m_Records", records, which);
            const bool forwards = record.Get<bool>(u"m_Valid") = MulAdd(way.x, ahead.x, MulAdd(way.y, ahead.y, 0.0f)) > float(Cos(0x1.0c1524p-1));
            return forwards && !(record.Get<float>(u"m_Duration") < Field<float>(m, *condition, u"m_Duration"));
        }

        // Of a list of what characters of different kinds do, that of somebody
        std::optional<Members> RecordFor(ScriptMachine& m, ScriptObject& owner, const char16_t* list, const char16_t* kind, ScriptObject& who)
        {
            const ScriptArray& all = Field<ScriptArray>(m, owner, list);
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, owner, list, all, i); one.Get<uint8_t>(kind) == Field<uint8_t>(m, who, u"m_PawnType"))
                    return one;
            return std::nullopt;
        }
        ScriptObject& TextFor(ScriptMachine& m, EngineState& state, const Members& what) // 82B14A40
        {
            ScriptObject& made = Made(m, state, u"SHGame.SHInteractionData_Examine");
            Field<std::u16string>(m, made, u"m_SpeechID") = what.Get<std::u16string>(u"m_SpeechID");
            Field<bool>(m, made, u"m_GenericSpeech") = bool(what.Get<bool>(u"m_SpeechGeneric"));
            return made;
        }

        // How a place is used by somebody, or (82B268D0) is used after something out of the bag has been chosen
        ScriptObject& DataOfUse(ScriptMachine& m, EngineState& state, ScriptObject& part, const Members& use, bool item)
        {
            ScriptObject& data = Made(m, state, u"SHGame.SHInteractionData_ActionPointUse");
            const Members tweaks = Inside(m, *m.Use(Field<ScriptObject*>(m, part, u"m_Owner")), u"m_Tweaks");
            Field<ScriptName>(m, data, u"AnimUseName") = use.Get<ScriptName>(u"m_AnimUse"), Field<ScriptName>(m, data, u"AnimIdleName") = use.Get<ScriptName>(u"m_AnimIdle");
            Field<float>(m, data, u"AnimUseBlendTime") = use.Get<float>(u"m_AnimUseBlendTime"), Field<float>(m, data, u"AnimIdleBlendTime") = use.Get<float>(u"m_AnimIdleBlendTime");
            Field<bool>(m, data, u"DoNotFinish") = bool(use.Get<bool>(u"m_DoNotFinish"));
            Field<bool>(m, data, u"TeleportOnEntryPosition") = bool(tweaks.Get<bool>(u"m_Teleport"));
            Field<bool>(m, data, u"DisableActorCollision") = !use.Get<bool>(u"m_CollideWithActors"), Field<bool>(m, data, u"DisableWorldCollision") = !use.Get<bool>(u"m_CollideWithWorld");
            Field<float>(m, data, u"ApproachSpeed") = tweaks.Get<float>(u"m_ApproachSpeed");
            Field<float>(m, data, u"NewPawnCylinderRadius") = use.Get<float>(u"m_CollCylinderRadius"), Field<float>(m, data, u"NewPawnCylinderHeight") = use.Get<float>(u"m_CollCylinderHeight");
            if (!item)
                Field<bool>(m, data, u"FixRightHand") = bool(use.Get<bool>(u"m_FixRightHand")), Field<bool>(m, data, u"SnapToTerrain") = bool(tweaks.Get<bool>(u"m_Snap")), Field<float>(m, data, u"StartAnimRate") = use.Get<float>(u"m_StartAnimRate");
            return data;
        }

        // Function 304 of ActionPoint2Component
        void OffersOf_Component(ScriptMachine& m, EngineState& state, ScriptObject& part, ScriptObject& who, const Starts& starts, std::vector<ScriptObject*>& found)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, part, cls); };
            const auto offer = [&](uint8_t what, uint8_t execution, ScriptObject* places, ScriptObject* data) {
                ScriptObject& made = Offer(m, state, what, who, *m.Use(Field<ScriptObject*>(m, part, u"m_Owner")), execution, Field<uint8_t>(m, part, u"m_Type"), places, data);
                if (const ScriptName hint = Field<ScriptName>(m, part, u"m_XHint"); hint != ScriptName{})
                    Field<ScriptName>(m, made, u"m_Hint") = hint;
                found.push_back(&made);
            };
            const uint8_t execution = Field<uint8_t>(m, part, u"m_Xecution");
            if (is(u"SHGame.ActionPoint2Component_Use")) // 82B260F0
            {
                const std::optional<Members> use = RecordFor(m, part, u"m_AllowedUsers", u"m_PawnType", who); // 82B26298
                if (!use)
                    return;
                offer(kUsePlace, execution, &PlacesFor(m, state, starts), &DataOfUse(m, state, part, *use, false));
            }
            else if (is(u"SHGame.ActionPoint2Component_UseItem")) // 82B26510
            {
                if ((Field<bool>(m, part, u"m_OnlyOnce") && Field<bool>(m, part, u"m_Used")) || !RecordFor(m, part, u"m_AllowedUsers", u"m_PawnType", who))
                    return;
                ScriptObject& data = Made(m, state, u"SHGame.SHInteractionData_OpenInventory"); // 82B14AD8
                CopyValue(*data.type->by_name.at({ m.World().Names().Index(u"m_Sets"), 0 }), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, data, u"m_Sets")), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, part, u"m_ItemSets")));
                offer(kUseItem, execution, nullptr, &data);
            }
            else if (is(u"SHGame.ActionPoint2Component_Examine")) // 82B25630
            {
                const Members next = Inside(m, part, u"m_NextExecutions");
                const int32_t times = Field<int32_t>(m, part, u"m_ExecutionsNum"), most = next.Get<int32_t>(u"m_AllowedNum");
                if (most != -1 && times > most)
                    return;
                ScriptObject& data = TextFor(m, state, times == 0 ? Inside(m, part, u"m_FirstExecution") : next);
                offer(kExamine, execution, &PlacesFor(m, state, starts), &data);
            }
            else if (is(u"SHGame.ActionPoint2Component_Trajectory")) // 82B25E58
            {
                if (WalkerOf(m, *m.Use(Field<ScriptObject*>(m, part, u"m_Owner")), who))
                    offer(kWalkAlong, execution, &PlacesFor(m, state, starts), nullptr);
            }
            else if (is(u"SHGame.ActionPoint2Component_HideSpot")) // 82B25A28
            {
                ScriptObject& owner = *m.Use(Field<ScriptObject*>(m, part, u"m_Owner"));
                ScriptObject* const hidden = Field<ScriptObject*>(m, owner, u"m_HiddenPawn");
                const uint8_t what = !hidden ? kHide : hidden == &who ? kLeaveHiding : kPullOut;
                if (what != kLeaveHiding && !RecordFor(m, owner, hidden ? u"m_DataPull" : u"m_DataHide", u"m_PawnType", who))
                    return;
                offer(what, what != kHide && execution < kByHand ? kByHand : execution, &PlacesFor(m, state, starts), nullptr); // only hiding can go by itself
            }
            else if (is(u"SHGame.ActionPoint2Component_BriefInfo")) // 82B250C0
            {
                if (const int32_t most = Field<int32_t>(m, part, u"m_NextMax"); most == -1 || !(Field<int32_t>(m, part, u"m_ExecNum") > most))
                    offer(kReadHint, execution, nullptr, nullptr);
            }
            else if (is(u"SHGame.ActionPoint2Component_CustomAction")) // 82B252F0
            {
                const ScriptArray& users = Field<ScriptArray>(m, part, u"m_AllowedUsers"); // 82B255D8
                int32_t which = 0;
                while (which < users.count && InList(m, part, u"m_AllowedUsers", users, which).Get<uint8_t>(u"m_PawnType") != Field<uint8_t>(m, who, u"m_PawnType"))
                    which++;
                if (which == users.count || InList(m, part, u"m_AllowedUsers", users, which).Get<ScriptName>(u"m_AnimAction") == ScriptName{})
                    return;
                ScriptObject& places = PlacesFor(m, state, starts);
                ScriptObject& data = Made(m, state, u"SHGame.SHInteractionData_CustomAction");
                const ScriptArray& parts = Field<ScriptArray>(m, *m.Use(Field<ScriptObject*>(m, part, u"m_Owner")), u"m_CompList");
                int32_t place = 0;
                while (place < parts.count && At(parts, place) != &part)
                    place++;
                Inside(m, data, u"m_Data").Get<int32_t>(u"Dummy") = NumberOfUser(place, which);
                // Function 300, 82B25248: nobody who lives is there, or it is they
                ScriptObject* const user = m.Use(Field<ScriptObject*>(m, part, u"m_CurrentUser"));
                if (!user || Field<int32_t>(m, *user, u"Health") <= 0) // function 1472, 82C20388
                    offer(kBeginOwn, execution, &places, &data);
                else if (user == &who)
                    offer(kEndOwn, execution, &places, &data);
            }
        }

        ScriptObject* PartOf(ScriptMachine& m, ScriptObject& what) // the one of a place's ways to use it that counts now
        {
            const ScriptArray& parts = Field<ScriptArray>(m, what, u"m_CompList");
            const int32_t now = Field<int32_t>(m, what, u"m_ActiveCompIndex");
            if (now < 0 || now >= parts.count || !At(parts, now))
                throw ScriptError("a place for an action that has none");
            return m.Use(At(parts, now));
        }
        bool IsFree(ScriptMachine& m, ScriptObject& what) { return Field<bool>(m, what, u"m_IsEnabled") && !Field<ScriptObject*>(m, what, u"m_CurrInteraction"); }

        // 82B1CA68: a place where an action begins
        void OffersOf_Place(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            ScriptObject* const body = IsFree(m, what) ? Person(m, &who) : nullptr;
            if (!body)
                return;
            ScriptObject& part = *PartOf(m, what);
            ScriptObject* const condition = Field<ScriptObject*>(m, part, u"m_Condition");
            ScriptObject* const entry = m.Use(Field<ScriptObject*>(m, what, u"m_Entry"));
            if (!entry)
                throw ScriptError("a place for an action without a beginning");
            if (!MayBegin(m, condition, *body) || !IsAtEntry(m, *entry, *body))
                return;
            std::vector<Vector> places;
            if (const ScriptArray& points = Field<ScriptArray>(m, what, u"m_InteractionPoints"); points.count != 0) // 82B1CDB0
            {
                const Vector ahead = AheadOf(m, *body), eyes = Eyes(m, *body), &here = Field<Vector>(m, *body, u"Location");
                const float angle = RangeOf(m, state, 2).angle_further;
                for (int32_t i = points.count; i-- > 0;)
                {
                    ScriptObject& point = *m.Use(At(points, i));
                    if (const Vector& at = Field<Vector>(m, point, u"Location"); IsAhead(m, point, here, ahead, angle) && Sees(m, state, *body, eyes, &point, at, kSeen))
                        places.push_back(at);
                }
                if (places.empty())
                    return;
            }
            const Starts starts = StartsOf(m, state, *entry, *body);
            if (starts.empty() || !MayUse(m, condition, *body))
                return;
            const size_t before = found.size();
            OffersOf_Component(m, state, part, *body, starts, found);
            for (size_t i = before; i < found.size() && !places.empty(); i++)
                AimAt(m, *found[i], places);
        }

        // 82B19B48: the older kind
        void OffersOf_OldPlace(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            ScriptObject* const body = IsFree(m, what) ? Person(m, &who) : nullptr;
            if (!body)
                return;
            const Vector &here = Field<Vector>(m, *body, u"Location"), &there = Field<Vector>(m, what, u"Location"), eyes = Eyes(m, *body);
            std::vector<Vector> places; // 82B19F58
            const ScriptArray& points = Field<ScriptArray>(m, what, u"InteractionPoints");
            for (int32_t i = points.count; i-- > 0;)
            {
                ScriptObject& point = *m.Use(At(points, i));
                if (const Vector& at = Field<Vector>(m, point, u"Location"); Sees(m, state, *body, eyes, &point, at, kSeen))
                    places.push_back(at);
            }
            ScriptObject* const entry = m.Use(Field<ScriptObject*>(m, what, u"m_InteractionEntry"));
            if ((places.empty() && points.count != 0) || !entry)
                return;
            if (!Is(m, *entry, u"SHGame.EntryPositionPoint"))
                throw NotWritten("an old place for an action that begins along a line or in a volume");
            const float x = here.x - there.x, y = here.y - there.y, z = here.z - there.z, range = Field<float>(m, *entry, u"m_Range");
            if (!(MulAdd(x, x, y * y) < range * range) || !(std::fabs(z) < 150.0f)) // 82B1ABA8
                return;
            const Vector ahead = AheadOf(m, *body);
            if (!places.empty()) // 82B1A5F8
                if (const float angle = RangeOf(m, state, 0).angle_further; std::none_of(places.rbegin(), places.rend(), [&](const Vector& at) { return IsAhead(at, here, ahead, angle); }))
                    return;
            const bool own_place = !Field<bool>(m, *entry, u"m_ForcePos") && !(MulAdd(y, y, MulAdd(x, x, z * z)) > range * range); // 82B1AAA0
            const Starts starts{ { own_place ? FeetOf(m, *body) : there, Field<bool>(m, *entry, u"m_ForceDir") ? AheadOf(m, what) : ahead } };
            const size_t before = found.size();
            const ScriptArray& ways = Field<ScriptArray>(m, what, u"m_OfferInteractions");
            for (int32_t i = 0; i < ways.count; i++)
            {
                ScriptObject& way = *m.Use(At(ways, i));
                if (Is(m, way, u"SHGame.OfferSimpleActionPointUse")) // 82B1BEE0, 82B19A40
                {
                    ScriptObject& place = *m.Use(Field<ScriptObject*>(m, way, u"m_ActionPoint"));
                    const std::optional<Members> use = RecordFor(m, place, u"Entries", u"pawn_type", *body);
                    ScriptObject* data = nullptr;
                    if (use)
                    {
                        data = &Made(m, state, u"SHGame.SHInteractionData_ActionPointUse", &place);
                        Field<ScriptName>(m, *data, u"AnimUseName") = use->Get<ScriptName>(u"anim_name"), Field<ScriptName>(m, *data, u"AnimIdleName") = use->Get<ScriptName>(u"idle_anim_name");
                        Field<bool>(m, *data, u"TeleportOnEntryPosition") = bool(Field<bool>(m, place, u"InstantTeleportOnEntryPosition"));
                        Field<bool>(m, *data, u"DisableActorCollision") = bool(Field<bool>(m, place, u"DisableActorCollision")), Field<bool>(m, *data, u"DisableWorldCollision") = bool(Field<bool>(m, place, u"DisableWorldCollision"));
                        Field<float>(m, *data, u"NewPawnCylinderRadius") = Field<float>(m, place, u"NewPawnCylinderRadius"), Field<float>(m, *data, u"NewPawnCylinderHeight") = Field<float>(m, place, u"NewPawnCylinderHeight");
                    }
                    ScriptObject& desc = PlacesFor(m, state, starts);
                    if (data)
                        found.push_back(&Offer(m, state, kUsePlace, *body, place, kByHand, Field<uint8_t>(m, place, u"TypeOfInteractions"), &desc, data));
                }
                else if (Is(m, way, u"SHGame.OfferExamine")) // 82B1AD40
                {
                    const Members next = Inside(m, way, u"m_NextExecutions");
                    const int32_t times = Field<int32_t>(m, way, u"m_ExecutionsNum"), most = next.Get<int32_t>(u"m_AllowedNum");
                    if (most != -1 && times > most)
                        continue;
                    ScriptObject& data = TextFor(m, state, times == 0 ? Inside(m, way, u"m_FirstExecution") : next);
                    ScriptObject& place = *m.Use(Field<ScriptObject*>(m, way, u"m_ActionPoint"));
                    found.push_back(&Offer(m, state, kExamine, *body, place, kByHand, Field<uint8_t>(m, place, u"TypeOfInteractions"), &PlacesFor(m, state, starts), &data));
                }
                else
                    throw NotWritten("another way to use an old place for an action");
            }
            for (size_t i = before; i < found.size() && !places.empty(); i++)
                AimAt(m, *found[i], places);
        }

        // 82B2C6F8: only that the player has seen it now
        void SeeOnMap(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who)
        {
            ScriptObject* const mark = m.Use(Field<ScriptObject*>(m, what, u"m_MapComponent"));
            if (mark && !(Field<uint8_t>(m, *mark, u"Visibility") && Field<bool>(m, *mark, u"bIsExplored")) && Notices(m, state, Person(m, &who), what)) // 82ACABE0
                Field<bool>(m, *mark, u"bIsExplored") = true;
        }

        // 82B2A9A0
        void OffersOf_Door(ScriptMachine& m, EngineState& state, ScriptObject& door, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            enum : uint8_t { kClosed = 2, kAjar = 3 }; // of Door.EWingState
            enum : uint8_t { kLocked, kUnlocked, kBroken }; // of Door.ELockState
            if (!Field<bool>(m, door, u"m_IsEnabled"))
                return;
            SeeOnMap(m, state, door, who);
            const uint8_t wing = Field<uint8_t>(m, door, u"WingState"), lock = Field<uint8_t>(m, door, u"LockState");
            if (!IsFree(m, door) || lock == kBroken)
                return;
            const Vector middle = MiddleOfDoor(m, state, door), &here = Field<Vector>(m, who, u"Location");
            if (!IsInRange(RangeOf(m, state, 3), middle, here, AheadOf(m, who), true) || !Sees(m, state, who, here, &door, middle, kSeen))
                return;
            Field<uint8_t>(m, door, u"m_CloseDefinition") = SideToCloseDoor(m, door, &who);
            const bool to_min = DoorOpensToMin(m, door, &who);
            ScriptObject& desc = Made(m, state, u"SHGame.SHInteractionExecDesc");
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, door, u"SkeletalMeshComponent"));
            if (!mesh)
                throw ScriptError("a door without a mesh");

            bool others = false; // so close that they could be behind it
            {
                ScriptObject* player = nullptr; // 82C64FF0
                for (ScriptObject* one : Players(m, state))
                    if (!player)
                        player = Person(m, Field<ScriptObject*>(m, *one, u"Pawn"));
                const float distance = Field<float>(m, door, u"MonsterTooCloseForClosing");
                const Vector& hinge = Field<Vector>(m, door, u"Location");
                for (ScriptObject* one = Field<ScriptObject*>(m, *WorldInfo(state), u"PawnList"); one; one = Field<ScriptObject*>(m, *one, u"NextPawn"))
                {
                    const Vector& at = Field<Vector>(m, *m.Use(one), u"Location");
                    const float x = at.x - hinge.x, y = at.y - hinge.y, z = at.z - hinge.z;
                    if (one != player && (!(MulAdd(z, z, MulAdd(y, y, x * x)) > distance * distance) || distance == -1.0f) && Person(m, one))
                        others = true;
                }
            }
            const auto point = [&](const char16_t* name, Matrix& at) { return SocketOnMesh(m, state, *mesh, name, at) ? Vector{ at.m[3][0], at.m[3][1], at.m[3][2] } : Vector{}; };
            const auto stand = [&](bool front) { // 82B27018
                const Vector& normal = Field<Vector>(m, door, u"DirNormal");
                Matrix at;
                const Vector place = point(front ? u"DoorSocketFront" : u"DoorSocketBack", at);
                Add(ElementOf(m, desc, u"m_Points"), Field<ScriptArray>(m, desc, u"m_Points"), Start{ place, front ? normal : Vector{ -normal.x, -normal.y, -normal.z } });
            };
            const auto data = [&](bool front) -> ScriptObject& { // 82B34670
                ScriptObject& made = Made(m, state, u"SHGame.SHInteractionData_DoorOpen");
                Field<uint8_t>(m, made, u"DoorOpenType") = front ? 2 : 1;
                return made;
            };
            const auto offer = [&](uint8_t what, ScriptObject* how, uint8_t type = 0) {
                ScriptObject& made = Offer(m, state, what, who, door, kByHand, type, &desc, how);
                Matrix at;
                AimAt(m, made, { point(u"DoorSocketCenter", at) }); // 82B27128
                found.push_back(&made);
            };
            const auto may = [&](const char16_t* what) { return Field<bool>(m, door, what); };
            if (wing == kClosed)
            {
                if (may(u"AllowOpen"))
                {
                    stand(to_min);
                    ScriptObject& how = data(to_min);
                    Matrix at;
                    const char16_t* const camera = to_min ? u"PeekCameraFront" : u"PeekCameraBack";
                    const bool there = SocketOnMesh(m, state, *mesh, camera, at);
                    Field<Vector>(m, how, u"CameraPosition") = there ? Vector{ at.m[3][0], at.m[3][1], at.m[3][2] } : Vector{};
                    Field<Rotator>(m, how, u"CameraRotation") = there ? at.ToRotator() : Rotator{};
                    offer(lock != kLocked ? kOpen : may(u"UsedByPlayer") ? kUnlockKnown : kTryDoor, &how);
                }
            }
            else if (wing == kAjar)
            {
                stand(true);
                if (may(u"AllowOpen"))
                    offer(kOpen, &data(true));
                offer(kClose, &data(false));
            }
            else if (may(u"AllowClose") && IsAtDoorHandle(m, state, door, here))
            {
                stand(to_min);
                offer(kClose, &data(to_min), others ? 2 : 0);
            }
            if (may(u"AllowLock") && wing == kClosed && lock == kUnlocked)
            {
                stand(to_min);
                offer(kLock, nullptr);
            }
            else if (may(u"AllowUnlock") && wing == kClosed && lock == kLocked)
            {
                stand(to_min);
                offer(kUnlock, nullptr);
            }
        }

        // 82B30898: whether somebody stands at one of the places where a heavy thing can be taken hold of, and looks the way one has to
        bool CanTakeHold(ScriptMachine& m, EngineState& state, ScriptObject& who, const Vector& at, const Vector& way)
        {
            const Vector feet = FeetOf(m, who), ahead = AheadOf(m, who);
            const float x = feet.x - at.x, y = feet.y - at.y;
            return !(MulAdd(y, y, x * x) > 6400.0f) && !(std::fabs(feet.z - at.z) > 60.0f) && !(MulAdd(way.x, ahead.x, MulAdd(way.y, ahead.y, way.z * ahead.z)) < 0x1.6a09e6p-1f) && !IsOutOfReach(m, state, who, at, 0.75f);
        }

        // 82B30B48: something heavy that one pushes and pulls about
        void OffersOf_Heavy(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
        {
            constexpr uint8_t kAtOnce = 1, kAnyTime = 4;
            if (bool& wait = Field<bool>(m, what, u"m_OfferHack"); wait) // just let go
            {
                wait = false;
                return;
            }
            ScriptObject* const body = Field<ScriptObject*>(m, what, u"m_CurrInteraction") ? nullptr : Person(m, &who);
            if (!body)
                return;
            const bool enabled = Field<bool>(m, what, u"m_IsEnabled");
            if (ScriptObject* const holds = Field<ScriptObject*>(m, what, u"m_Manipulator"); holds || !enabled)
            {
                if (holds == body)
                    found.push_back(&Offer(m, state, kStopPushing, who, what, enabled ? kAnyTime : kAtOnce));
                return;
            }
            const ScriptArray& points = Field<ScriptArray>(m, what, u"m_EntryPoints");
            for (int32_t i = points.count; i-- > 0;)
                if (const Members point = InList(m, what, u"m_EntryPoints", points, i); CanTakeHold(m, state, *body, point.Get<Vector>(u"m_Pos"), point.Get<Vector>(u"m_Dir")))
                {
                    ScriptObject& start = PlacesFor(m, state, { { point.Get<Vector>(u"m_Pos"), point.Get<Vector>(u"m_Dir") } }); // 82B30A20
                    found.push_back(&Offer(m, state, kStartPushing, who, what, kByHand, Field<uint8_t>(m, what, u"m_InteractionType"), &start));
                    return;
                }
        }

        // Kinds whose own code is not known yet: no level that was looked at has one
        void RefuseUnknown(ScriptMachine& m, ScriptObject& what)
        {
            for (const char16_t* kind : { u"SHGame.Hidespot", u"SHGame.ActionPointMoveOnTrajectory", u"SHGame.ActionPoint2_HideSpot", u"SHGame.EdgeActor", u"SHGame.SHFlamableActorBase" })
                if (Is(m, what, kind))
                    throw NotWritten("what a hiding place, an edge or a thing that burns lets one do");
        }
    }

    bool CanBeUsed(ScriptMachine& m, ScriptObject& what)
    {
        for (const char16_t* kind : { u"SHGame.EntityBaseInteractions", u"SHGame.SHPickupFactory", u"SHGame.SHPickup", u"SHGame.SHPickupStack", u"SHGame.SHTrigger", u"SHGame.SHTriggerVolume", u"SHGame.SHPawn" })
            if (Is(m, what, kind))
                return true;
        return false;
    }

    void OffersOf(ScriptMachine& m, EngineState& state, ScriptObject& what, ScriptObject& who, std::vector<ScriptObject*>& found)
    {
        RefuseUnknown(m, what);
        if (Is(m, what, u"SHGame.SHPickupFactory"))
            OffersOf_Factory(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.SHPickup"))
            OffersOf_Thing(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.SHPickupStack"))
            OffersOf_Stack(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.SHTrigger"))
            OffersOf_Trigger(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.SHTriggerVolume")) // 82C3CF40
        {
            if (Field<bool>(m, what, u"m_OfferUse") && Person(m, &who))
                throw NotWritten("using something from inside a volume");
        }
        else if (Is(m, what, u"SHGame.ActionPoint2"))
            OffersOf_Place(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.ActionPoint"))
            OffersOf_OldPlace(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.Door"))
            OffersOf_Door(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.PushableObject"))
            OffersOf_Heavy(m, state, what, who, found);
        else if (Is(m, what, u"SHGame.EntityBaseInteractions"))
            SeeOnMap(m, state, what, who);
    }

    ScriptObject& MakeOffer(ScriptMachine& m, EngineState& state, uint8_t what, ScriptObject& who, ScriptObject& target, uint8_t execution, uint8_t type, ScriptObject* places, ScriptObject* data)
    {
        return Offer(m, state, what, who, target, execution, type, places, data);
    }

    std::optional<Members> WalkerOf(ScriptMachine& m, ScriptObject& way, ScriptObject& who)
    {
        const ScriptArray& all = Field<ScriptArray>(m, way, u"m_UserData");
        if (all.count == 0)
            return std::nullopt;
        const Members first = InList(m, way, u"m_UserData", all, 0);
        return first.Get<uint8_t>(u"m_PawnType") == Field<uint8_t>(m, who, u"m_PawnType") ? std::optional(first) : std::nullopt;
    }

    int32_t NumberOfUser(int32_t part, int32_t user) { return (part << 16) + user + 1; }
    Members UserOfPlace(ScriptMachine& m, ScriptObject& place, int32_t number)
    {
        const ScriptArray& parts = Field<ScriptArray>(m, place, u"m_CompList");
        const int32_t which = number >> 16, user = (number & 0xFFFF) - 1;
        ScriptObject* const part = which >= 0 && which < parts.count ? As(m, At(parts, which), u"SHGame.ActionPoint2Component_CustomAction") : nullptr;
        if (!part || user < 0 || user >= Field<ScriptArray>(m, *part, u"m_AllowedUsers").count)
            throw ScriptError("an action of its own kind that the place does not have");
        return InList(m, *part, u"m_AllowedUsers", Field<ScriptArray>(m, *part, u"m_AllowedUsers"), user);
    }

    void BeginChoice(ScriptMachine& m, ScriptObject& what)
    {
        RefuseUnknown(m, what);
        if (Is(m, what, u"SHGame.Door")) // 82B2B818
            Field<bool>(m, what, u"PlayerInteracted") = true;
        else if (Is(m, what, u"SHGame.ActionPoint2")) // 82B1CCF0: function 320 of its part. 82B25168
        {
            if (Is(m, *PartOf(m, what), u"SHGame.ActionPoint2Component_BriefInfo"))
                throw NotWritten("a short text at a place");
        }
        else if (Is(m, what, u"SHGame.ActionPoint")) // 82B19E68
        {
            const ScriptArray& ways = Field<ScriptArray>(m, what, u"m_OfferInteractions");
            for (int32_t i = ways.count; i-- > 0;)
                if (ScriptObject& way = *m.Use(At(ways, i)); !Is(m, way, u"SHGame.OfferSimpleActionPointUse") && !Is(m, way, u"SHGame.OfferExamine"))
                    throw NotWritten("another way to use an old place for an action");
        }
    }

    void EndChoice(ScriptMachine& m, ScriptObject& what)
    {
        if (!Is(m, what, u"SHGame.Door")) // the others do nothing here that they do not do at the beginning
            BeginChoice(m, what);
    }

    bool GlowsWhenChosen(ScriptMachine& m, ScriptObject& what)
    {
        RefuseUnknown(m, what);
        if (Is(m, what, u"SHGame.ActionPoint2")) // 82B0E7F0
            return Field<bool>(m, what, u"m_Valid");
        return Is(m, what, u"SHGame.SHPickupFactory") || Is(m, what, u"SHGame.SHPickup") || Is(m, what, u"SHGame.SHPickupStack") || Is(m, what, u"SHGame.PushableObject"); // 82A84CA8
    }

    bool CanBegin(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject* who)
    {
        ScriptObject* const entry = m.Use(Field<ScriptObject*>(m, place, u"m_Entry"));
        return Field<bool>(m, place, u"m_IsEnabled") && who && Is(m, *who, u"SHGame.SHPawn") && entry && !StartsOf(m, state, *entry, *who).empty();
    }

    ScriptObject* PlacesToBegin(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject* who)
    {
        return CanBegin(m, state, place, who) ? &PlacesFor(m, state, StartsOf(m, state, *m.Use(Field<ScriptObject*>(m, place, u"m_Entry")), *who)) : nullptr;
    }

    ScriptObject* DataOfItem(ScriptMachine& m, EngineState& state, ScriptObject& part, ScriptObject& who)
    {
        const std::optional<Members> use = RecordFor(m, part, u"m_AllowedUsers", u"m_PawnType", who);
        return use ? &DataOfUse(m, state, part, *use, true) : nullptr;
    }

    ScriptObject* UseOf(ScriptMachine& m, ScriptObject& what)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, what, cls); };
        if (is(u"SHGame.SHPawn")) // 82C1B0E0
        {
            constexpr uint32_t kUses = 14; // the action by which they use something
            const ObjectVariable& data = *what.type->by_name.at({ m.World().Names().Index(u"m_PawnStateData"), 0 });
            ScriptObject* const action = As(m, reinterpret_cast<ScriptObject**>(what.data + data.offset)[kUses], u"SHGame.PawnActionInteraction");
            return action ? Field<ScriptObject*>(m, *action, u"m_Desc") : nullptr;
        }
        if (is(u"SHGame.SHPickup"))
            return Field<ScriptObject*>(m, what, u"m_Interaction");
        if (is(u"SHGame.EntityBaseInteractions") || is(u"SHGame.SHPickupFactory") || is(u"SHGame.SHPickupStack"))
            return Field<ScriptObject*>(m, what, u"m_CurrInteraction");
        return nullptr; // 82882AD0
    }

    namespace
    {
        // Function 300 of ActionPoint2Component
        bool MayOfferPart(ScriptMachine& m, ScriptObject& part, uint8_t way, ScriptObject& who)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, part, cls); };
            const auto known = [&](ScriptObject& owner, const char16_t* list) { return RecordFor(m, owner, list, u"m_PawnType", who).has_value(); };
            if (is(u"SHGame.ActionPoint2Component_Use")) // 82B260A8
                return way == kUsePlace && known(part, u"m_AllowedUsers");
            if (is(u"SHGame.ActionPoint2Component_UseItem")) // 82B264C8
                return way == kUseItem && known(part, u"m_AllowedUsers");
            if (is(u"SHGame.ActionPoint2Component_Examine")) // 82B1AD30
                return way == kExamine;
            if (is(u"SHGame.ActionPoint2Component_BriefInfo")) // 82B250B0
                return way == kReadHint;
            if (is(u"SHGame.ActionPoint2Component_Trajectory")) // 82B25DF8: only the first of the list counts, as in WalkerOf
            {
                ScriptObject& place = *m.Use(Field<ScriptObject*>(m, part, u"m_Owner"));
                const ScriptArray& all = Field<ScriptArray>(m, place, u"m_UserData");
                return way == kWalkAlong && all.count != 0 && InList(m, place, u"m_UserData", all, 0).Get<uint8_t>(u"m_PawnType") == Field<uint8_t>(m, who, u"m_PawnType");
            }
            if (is(u"SHGame.ActionPoint2Component_HideSpot")) // 82B25990
            {
                ScriptObject& place = *m.Use(Field<ScriptObject*>(m, part, u"m_Owner"));
                if (known(place, u"m_DataHide"))
                    return way == kHide || (way == kLeaveHiding && Field<ScriptObject*>(m, place, u"m_HiddenPawn") == &who);
                return way == kPullOut && known(place, u"m_DataPull");
            }
            if (is(u"SHGame.ActionPoint2Component_CustomAction")) // 82B25248
            {
                ScriptObject* const user = m.Use(Field<ScriptObject*>(m, part, u"m_CurrentUser"));
                if (way == kEndOwn)
                    return user == &who;
                const std::optional<Members> own = way == kBeginOwn ? RecordFor(m, part, u"m_AllowedUsers", u"m_PawnType", who) : std::nullopt;
                return own && own->Get<ScriptName>(u"m_AnimAction") != ScriptName{} && (!user || Field<int32_t>(m, *user, u"Health") <= 0); // function 1472, 82C20388
            }
            return false;
        }
    }

    bool MayOffer(ScriptMachine& m, ScriptObject& what, uint8_t way, ScriptObject* who)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, what, cls); };
        if (is(u"SHGame.ActionPoint2")) // 82B1C918
        {
            ScriptObject* const body = Person(m, who);
            const ScriptArray& parts = Field<ScriptArray>(m, what, u"m_CompList");
            for (int32_t i = body ? parts.count : 0; i-- > 0;)
                if (MayOfferPart(m, *m.Use(At(parts, i)), way, *body))
                    return true;
            return false;
        }
        if (is(u"SHGame.ActionPoint")) // 82B198D8
        {
            ScriptObject* const body = Person(m, who);
            if (is(u"SHGame.Hidespot") && way == kPullOut)
                throw NotWritten("whether somebody can be pulled out of an old hiding place"); // 82B1A2E8
            if (!body || !RecordFor(m, what, u"Entries", u"pawn_type", *body)) // 82B22768
                return false;
            const ScriptArray& ways = Field<ScriptArray>(m, what, u"m_OfferInteractions");
            for (int32_t i = ways.count; i-- > 0;)
            {
                ScriptObject& one = *m.Use(At(ways, i));
                const auto of = [&](const char16_t* cls) { return Is(m, one, cls); };
                if ((of(u"SHGame.OfferSimpleActionPointUse") && way == kUsePlace) || (of(u"SHGame.OfferExamine") && way == kExamine) || (of(u"SHGame.OfferInventoryOpen") && way == kUseItem) || // 82B1BED0, 82B1AD30, 82B1BAE8
                    (of(u"SHGame.OfferTrajectory") && way == kWalkAlong) || (of(u"SHGame.OfferInteractionHidespot") && (way == kHide || way == kLeaveHiding || way == kPullOut)))                     // 82B1C0C8, 82B1B0F0
                    return true;
            }
            return false;
        }
        if (is(u"SHGame.Door")) // 82B2A588
        {
            enum : uint8_t { kClosed = 2 };
            enum : uint8_t { kLocked, kUnlocked, kBroken };
            const uint8_t wing = Field<uint8_t>(m, what, u"WingState"), lock = Field<uint8_t>(m, what, u"LockState");
            if (UseOf(m, what) || lock == kBroken)
                return false;
            switch (way)
            {
            case kTryDoor: return wing == kClosed;
            case kOpen: return wing == kClosed && (lock == kUnlocked || !Field<bool>(m, what, u"UsedByPlayer"));
            case 9: return wing == kClosed && lock == kUnlocked; // to peek through it
            case kClose: case kLock: return wing != kClosed && lock == kUnlocked;
            case kUnlock: return wing == kClosed && lock == kLocked;
            }
            return false;
        }
        if (is(u"SHGame.SHPickupFactory") || is(u"SHGame.SHPickup")) // 82C36338
            return way == kPickUp;
        if (is(u"SHGame.SHPickupStack")) // 82C3BD08
            return way == kPickUp && Field<bool>(m, what, u"m_Valid");
        if (is(u"SHGame.SHTrigger") || is(u"SHGame.SHTriggerVolume")) // 82C3C798, 82C3CE28
            return way == kUse && Field<bool>(m, what, u"m_OfferUse");
        return false; // 82882AD0
    }

    bool GlowsNearby(ScriptMachine& m, ScriptObject& what)
    {
        RefuseUnknown(m, what);
        if (Is(m, what, u"SHGame.ActionPoint2") || Is(m, what, u"SHGame.ActionPoint")) // 82B19F08
            return IsFree(m, what);
        if (Is(m, what, u"SHGame.SmashableActor")) // 82B18548
            return Field<bool>(m, what, u"m_IsEnabled");
        if (Is(m, what, u"SHGame.PushableObject")) // 82B30E50
            return Field<bool>(m, what, u"m_IsEnabled") && !Field<ScriptObject*>(m, what, u"m_Manipulator") && !Field<bool>(m, what, u"m_OfferHack");
        return GlowsAsPickup(m, what);
    }
}
