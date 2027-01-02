// Things that shatter (fragments.h), with a plank of four pieces in a row and no game data. The saved states of the game have a stock of
// pieces but nothing that they could come from, so this is what checks how they fly; the listings say what has to come out.

#include "fragments.h"

#include "frame.h"
#include "mind_world.h"
#include "solid_bodies.h"

#include <algorithm>
#include <cmath>

namespace
{
    using namespace MindTest;

    template <typename T> constexpr bool kList = false; // not inside the test: GCC takes no such special cases in a class
    template <typename T> constexpr bool kList<std::vector<T>> = true;

    struct Test : MindWorld
    {
        static constexpr int32_t kStock = 6;
        static constexpr uint8_t kRigidBody = 10;
        struct Plank
        {
            ScriptObject &actor, &seen, &bones, &mesh;
        };
        ScriptObject *stock = nullptr, *matter = nullptr;
        std::vector<ScriptObject*> back, bursts, burst_apart;
        int painted = 0;

        Test()
        {
            state.solid = std::make_shared<SolidBodies>();
            Solid().SetGravity({});
            state.scene = 1, state.bodies = true, state.world = &Make(u"Engine.Object"), state.current = state.levels[0].object = &Make(u"Engine.Object"), state.before_play = false;
            matter = In(*engine, u"DefaultPhysMaterial") = &Make(u"Engine.PhysicalMaterial"), Real(*matter, u"Density") = 1;
            Real(Default(u"Engine.RB_BodyInstance"), u"InstanceMassScale") = 1, Yes(Default(u"Engine.RB_BodyInstance"), u"bEnableCollisionResponse") = true;
            In(*info, u"WorldInfo") = info, In(*info, u"PhysicsVolume") = &Make(u"Engine.PhysicsVolume"), Yes(*info, u"bBegunPlay") = true;
            Whole(*info, u"MaxNumFacturedChunksToSpawnInAFrame") = 100, Real(*info, u"FractureExplosionVelScale") = 1;
            RegisterFragments(machine, state);
            machine.Register(u"Engine.FractureManager.SpawnPartActor", [this](NativeCall& call) {
                call.Return(Taken(call.Get<ScriptObject*>(0), call.Get<Vector>(1), call.Get<Rotator>(2)));
            });
            machine.Register(u"Engine.FractureManager.ReturnPartActor", [this](NativeCall& call) {
                back.push_back(call.Get<ScriptObject*>(0));
                ScriptArray& free = List(*stock, u"FreeParts");
                ResizeArray(ElementOf(machine, *stock, u"FreeParts"), free, free.count + 1);
                reinterpret_cast<int32_t*>(free.data)[free.count - 1] = Whole(*back.back(), u"PartPoolIndex");
            });
            machine.Register(u"Engine.FractureManager.SpawnChunkDestroyEffect", [this](NativeCall& call) { bursts.push_back(call.Get<ScriptObject*>(0)); });
            machine.Register(u"Engine.FracturedStaticMeshPart.Explode", [this](NativeCall& call) { burst_apart.push_back(call.self); });
            machine.Register(u"Engine.FracturedStaticMeshActor.SetLoseChunkReplacementMaterial", [this](NativeCall&) { painted++; });
            ScriptObject& usual = Default(u"Engine.FracturedStaticMeshPart");
            Byte(usual, u"Role") = 3, Yes(usual, u"bMovable") = true, Real(usual, u"DrawScale") = 1, Way(usual, u"DrawScale3D") = { 1, 1, 1 }, Real(usual, u"CustomTimeDilation") = 1;
            stock = In(*info, u"MyFractureManager") = &Make(u"Engine.FractureManager");
            In(*stock, u"Outer") = state.levels[0].object, In(*stock, u"WorldInfo") = info, Whole(*stock, u"FSMPartPoolSize") = kStock;
            machine.Tell(*stock, u"CreateFSMParts");
            for (int32_t i = 0; i < Count(*stock, u"PartPool"); i++)
                Shape(*At(*stock, u"PartPool", i), u"Engine.FracturedStaticMeshComponent", u"FracturedStaticMeshComponent");
            EndFrame(state);
        }
        ScriptObject* Taken(ScriptObject* parent, const Vector& place, const Rotator& turn) // from the stock
        {
            ScriptObject* part = nullptr;
            const ScriptFunction& f = *machine.FindFunction(*stock, Name(u"GetFSMPart"));
            const auto fill = [&](std::byte* block) {
                *reinterpret_cast<ScriptObject**>(block + f.parameters[0]->offset) = parent;
                *reinterpret_cast<Vector*>(block + f.parameters[1]->offset) = place, *reinterpret_cast<Rotator*>(block + f.parameters[2]->offset) = turn;
            };
            machine.Event(*stock, f, fill, {}, reinterpret_cast<std::byte*>(&part));
            return part;
        }
        SolidWorld& Solid() { return state.solid->world; }
        ScriptObject& Shape(ScriptObject& actor, const char16_t* kind, const char16_t* name)
        {
            ScriptObject& c = *(In(actor, name) = &Make(kind));
            Real(c, u"Scale") = Real(c, u"BoundsScale") = 1, Way(c, u"Scale3D") = { 1, 1, 1 };
            Yes(c, u"CollideActors") = Yes(c, u"BlockRigidBody") = true, Byte(c, u"RBChannel") = 9;
            AttachToActor(machine, state, actor, &c);
            return c;
        }

        // Four cubes of 20 along x, each touching the next by 400; the first one is fixed to something
        Plank Made(const Vector& at, int32_t core = -1)
        {
            ScriptObject &actor = Make(u"Engine.FracturedStaticMeshActor"), &mesh = Make(u"Engine.StaticMesh"), &setup = Make(u"Engine.RB_BodySetup");
            In(actor, u"WorldInfo") = info, In(actor, u"PhysicsVolume") = In(*info, u"PhysicsVolume"), In(actor, u"Outer") = state.levels[0].object, Way(actor, u"Location") = at, Yes(actor, u"bMovable") = false;
            Real(actor, u"DrawScale") = 1, Way(actor, u"DrawScale3D") = { 1, 1, 1 }, Whole(actor, u"MaxPartsToSpawnAtOnce") = 6, Real(actor, u"ChunkHealthScale") = 1, Yes(actor, u"bTickIsDisabled") = true;
            Real(setup, u"MassScale") = 1;
            const Members all = Inside(machine, setup, u"AggGeom");
            InsertInArray(all.ElementOf(u"BoxElems"), all.Get<ScriptArray>(u"BoxElems"), 0, 1);
            const Members box = all.InList(u"BoxElems", 0);
            box.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, {}), box.Get<float>(u"X") = box.Get<float>(u"Y") = box.Get<float>(u"Z") = 20;
            MeshShape& shape = state.meshes[&mesh];
            shape.can_be_drawn = shape.simple_for_solids = true, shape.bounds = { { { 40, 0, 0 }, { 40, 10, 10 } }, 50 }, shape.bodies = &setup, shape.parts.resize(1), shape.core = core;
            shape.health.by_size = 100, shape.health.least = 5, shape.health.most = 100;
            for (uint8_t i = 0; i < 4; i++)
            {
                MeshPiece piece;
                piece.bounds = { { { 20.0f * i + 10, 0, 0 }, { 10, 10, 10 } }, 18 };
                piece.next = { uint8_t(i ? i - 1 : 255), uint8_t(i < 3 ? i + 1 : 255) }, piece.contact = { i ? 400.0f : 0, i < 3 ? 400.0f : 0 };
                piece.holds = i == 0, piece.can_go = i != 0, piece.outward = { 0, 0, 1 };
                shape.pieces.push_back(piece);
            }
            ScriptObject &bones = Shape(actor, u"Engine.FracturedSkinnedMeshComponent", u"SkinnedComponent"), &seen = Shape(actor, u"Engine.FracturedStaticMeshComponent", u"FracturedStaticMeshComponent");
            Yes(seen, u"bInitialVisibilityValue") = Yes(seen, u"bUseVisibleVertsForBounds") = true, In(seen, u"StaticMesh") = &mesh, ShowFirstPieces(machine, state, seen);
            DetachFrom(machine, state, actor, seen), AttachToActor(machine, state, actor, &seen);
            return { actor, seen, bones, mesh };
        }
        void Blow(Plank& plank, const Vector& from, float radius, float strength, bool fly = true) { machine.Tell(plank.actor, u"BreakOffPartsInRadius", from, radius, strength, fly); }
        std::vector<int> There(ScriptObject& c)
        {
            const auto all = PiecesThere(machine, c);
            return { all.begin(), all.end() };
        }
        // The pieces that fly, the first one to go first
        std::vector<ScriptObject*> Flying()
        {
            std::vector<ScriptObject*> r;
            for (int32_t i = Count(*stock, u"PartPool"); i-- > 0;)
                if (ScriptObject* const one = At(*stock, u"PartPool", i); !Yes(*one, u"bHasBeenRecycled"))
                    r.push_back(one);
            return r;
        }
        ScriptObject& ShapeOfPart(ScriptObject& part) { return *In(part, u"FracturedStaticMeshComponent"); }
        SolidWorld::Id Body(ScriptObject& part) { return BodyOf(machine, state, In(ShapeOfPart(part), u"BodyInstance")); }
        void AllBack()
        {
            machine.Tell(*stock, u"ResetPoolVisibility"), back.clear(), bursts.clear(), Whole(*info, u"NumFacturedChunksSpawnedThisFrame") = 0;
            EndFrame(state);
        }
        static bool Is(const Vector& v, const Vector& like, float by = 0.05f) { return std::fabs(v.x - like.x) < by && std::fabs(v.y - like.y) < by && std::fabs(v.z - like.z) < by; }

        void Blast()
        {
            Plank plank = Made({ 1000, 0, 500 });
            Expect(There(plank.seen) == std::vector<int>{ 1, 1, 1, 1 } && Yes(plank.seen, u"bAttached"), "a whole plank");
            machine.Tell(plank.actor, u"ResetHealth");
            Expect(Count(plank.actor, u"ChunkHealth") == 4 && reinterpret_cast<int32_t*>(List(plank.actor, u"ChunkHealth").data)[1] == 40, "how much each piece bears");
            state.meshes[&plank.mesh].flying.broken_material = matter;
            Blow(plank, { 1070, 0, 400 }, 110, 300);
            // From 100 below the last piece: 100 to it, 101.98 to the next one, 107.7 to the one after; the first one is held
            const std::vector<ScriptObject*> parts = Flying();
            Expect(There(plank.seen) == std::vector<int>{ 1, 0, 0, 0 } && parts.size() == 3 && painted == 1, "what is near goes, and what holds the plank stays");
            Expect(There(ShapeOfPart(*parts[2])) == std::vector<int>{ 0, 0, 0, 1 } && There(ShapeOfPart(*parts[0])) == std::vector<int>{ 0, 1, 0, 0 }, "each one shows itself only");
            const float near = 300 * (1 - 100.0f / 110);
            Expect(Is(Solid().VelocityOf(Body(*parts[2])), { 0, 0, near }), "away from the blow, the faster the nearer");
            const float far = std::sqrt(1600.0f + 10000), by = 300 * (1 - far / 110) / far;
            Expect(Is(Solid().VelocityOf(Body(*parts[0])), { -40 * by, 0, 100 * by }), "another one to the side");
            const Matrix at = Solid().PlaceOf(Body(*parts[2]));
            Expect(Is({ at.m[3][0], at.m[3][1], at.m[3][2] }, { 1000, 0, 500 }) && Is(Solid().CentreOf(Body(*parts[2])), { 1070, 0, 500 }), "its body begins where it was in the plank");
            Expect(std::ranges::all_of(parts, [&](ScriptObject* one) { return Byte(*one, u"Physics") == kRigidBody && !Yes(*one, u"bHidden") && !Yes(*one, u"bTickIsDisabled") && In(*one, u"BaseFracturedMeshActor") == &plank.actor; }), "all of them have their time");
            Expect(std::ranges::all_of(parts, [&](ScriptObject* one) { return std::ranges::count(state.levels[0].with_tick, one) == 1; }) && !Yes(plank.actor, u"bTickIsDisabled"), "and a turn in every frame, as the plank has");
            RenewComponents(machine, state);
            Expect(Count(plank.bones, u"DependentComponents") == 3 && There(plank.bones) == std::vector<int>{ 0, 1, 1, 1 }, "one mesh shows all that fly");
            Solid().Step(0.5f, 1.0f / 60, 30);
            Expect(Is(Solid().CentreOf(Body(*parts[2])), { 1070, 0, 500 + near / 2 }, 2), "they fly");

            // One that is too far away, and the last one
            ScriptObject& one = *parts[2];
            Real(one, u"DestroyPartRadiusFactor") = 2, Inside(machine, plank.seen, u"Bounds").Get<Vector>(u"Origin") = { 1000, 0, 500 }, Inside(machine, plank.seen, u"Bounds").Get<float>(u"SphereRadius") = 50;
            Way(one, u"Location") = { 1099, 0, 500 }, TickFlyingPiece(machine, state, one);
            Expect(back.empty(), "one that is near the plank flies on");
            Way(one, u"Location") = { 1101, 0, 500 }, TickFlyingPiece(machine, state, one);
            Expect(back == std::vector<ScriptObject*>{ &one } && Yes(one, u"bHidden") && !In(ShapeOfPart(one), u"StaticMesh") && Count(plank.bones, u"DependentComponents") == 2 && Count(*stock, u"FreeParts") == kStock - 2, "one that is not goes back to the stock");
            AllBack();
            Expect(Flying().empty() && !In(plank.bones, u"StaticMesh") && Yes(plank.actor, u"bTickIsDisabled") && Count(*stock, u"FreeParts") == kStock, "and with the last one the plank rests");
            machine.Tell(plank.actor, u"ResetVisibility"), Expect(There(plank.seen) == std::vector<int>{ 1, 1, 1, 1 }, "it can be whole again");
        }

        void Few()
        {
            // No more at once than it may; the others wait
            Plank plank = Made({ 2000, 0, 500 });
            Whole(plank.actor, u"MaxPartsToSpawnAtOnce") = 1;
            ScriptObject& effect = Make(u"Engine.ParticleSystem");
            state.meshes[&plank.mesh].flying.effects = { &effect }, Yes(*stock, u"bEnableSpawnChunkEffectForRadialDamage") = true;
            Blow(plank, { 2070, 0, 400 }, 110, 300);
            Expect(Flying().size() == 1 && Count(plank.actor, u"DeferredPartsToSpawn") == 2 && At(*stock, u"ActorsWithDeferredPartsToSpawn") == &plank.actor && There(plank.seen) == std::vector<int>{ 1, 0, 0, 0 }, "only so many at once");
            Expect(bursts == std::vector<ScriptObject*>(3, &effect), "dust where each was");
            const auto more = [&] {
                bool done = false;
                machine.Event(plank.actor, *machine.FindFunction(plank.actor, Name(u"SpawnDeferredParts")), {}, {}, reinterpret_cast<std::byte*>(&done));
                return done;
            };
            Expect(!more() && Flying().size() == 2 && Count(plank.actor, u"DeferredPartsToSpawn") == 1, "the next one later");
            Whole(*info, u"NumFacturedChunksSpawnedThisFrame") = 101;
            Expect(!more() && Flying().size() == 2, "not in a frame that has seen enough");
            Whole(*info, u"NumFacturedChunksSpawnedThisFrame") = 0;
            Expect(more() && Flying().size() == 3, "and then the last one");
            AllBack(), Yes(*stock, u"bEnableSpawnChunkEffectForRadialDamage") = false;

            Plank other = Made({ 3000, 0, 500 });
            Blow(other, { 3070, 0, 400 }, 110, 300, false);
            Expect(Flying().empty() && There(other.seen) == std::vector<int>{ 1, 0, 0, 0 }, "a blow after which nothing flies");
        }

        void Loose()
        {
            // The third piece is hit: the fourth has nothing to hold on to
            Plank plank = Made({ 4000, 0, 500 });
            state.meshes[&plank.mesh].flying.groups_burst = true;
            Blow(plank, { 4050, 0, 489 }, 15, 300);
            std::vector<ScriptObject*> parts = Flying();
            Expect(There(plank.seen) == std::vector<int>{ 1, 1, 0, 0 } && parts.size() == 2 && There(ShapeOfPart(*parts[1])) == std::vector<int>{ 0, 0, 0, 1 }, "what nothing holds falls as well");
            AllBack();
            // The second one: two fall together, and burst where they land
            Plank two = Made({ 5000, 0, 500 });
            state.meshes[&two.mesh].flying.groups_burst = true;
            Blow(two, { 5030, 0, 489 }, 15, 300), parts = Flying();
            Expect(parts.size() == 2 && There(ShapeOfPart(*parts[1])) == std::vector<int>{ 0, 0, 1, 1 } && Yes(*parts[1], u"bCompositeThatExplodesOnImpact"), "two that hold each other fall together");
            const Box block = BlockOfPieces(machine, state, *parts[1]);
            Expect(Is(block.centre, { 60, 0, 0 }) && Is(block.extent, { 20, 10, 10 }), "as one block");
            PieceLands(machine, state, *parts[0], {}, 100);
            Expect(burst_apart.empty(), "a single one stays whole where it lands");
            PieceLands(machine, state, *parts[1], {}, 100);
            Expect(burst_apart == std::vector<ScriptObject*>{ parts[1] }, "two come apart");
            AllBack();
        }

        void Turns()
        {
            // One that trembles
            Plank plank = Made({ 6000, 0, 500 });
            Blow(plank, { 6070, 0, 489 }, 15, 300);
            ScriptObject& part = *Flying().at(0);
            Yes(*stock, u"bEnableAntiVibration") = true, Real(*stock, u"DestroyVibrationLevel") = 2, Real(*stock, u"DestroyMinAngVel") = 1;
            const auto turn = [&](float spin) { Way(part, u"AngularVelocity") = { 0, 0, spin }, TickFlyingPiece(machine, state, part); };
            turn(2), turn(-2), turn(2);
            Expect(Real(part, u"CurrentVibrationLevel") == 2 && back.empty(), "one that turns to and fro");
            turn(2), Expect(Real(part, u"CurrentVibrationLevel") == 1.75f, "calms down");
            turn(-0.5f), Expect(Real(part, u"CurrentVibrationLevel") == 2.75f && back.empty(), "slowly it may"), turn(2);
            Expect(back == std::vector<ScriptObject*>{ &part }, "or is taken away");
            AllBack(), Yes(*stock, u"bEnableAntiVibration") = false;

            // One that lies still is of another kind for the others
            Plank other = Made({ 7000, 0, 500 });
            state.meshes[&other.mesh].flying.spin = 0;
            Blow(other, { 7070, 0, 489 }, 15, 300);
            ScriptObject& lies = *Flying().at(0);
            Yes(lies, u"bChangeRBChannelWhenAsleep") = true, Byte(lies, u"AsleepRBChannel") = 5, TickFlyingPiece(machine, state, lies);
            Expect(Byte(ShapeOfPart(lies), u"RBChannel") == 9, "one that flies is as it was");
            const Vector v = Solid().VelocityOf(Body(lies));
            const float mass = Solid().MassOf(Body(lies));
            Solid().Push(Body(lies), { -v.x * mass, -v.y * mass, -v.z * mass });
            for (int i = 0; i < 600 && Solid().IsAwake(Body(lies)); i++)
                Solid().Step(1.0f / 60, 1.0f / 60, 1);
            TickFlyingPiece(machine, state, lies);
            Expect(!Solid().IsAwake(Body(lies)) && Byte(ShapeOfPart(lies), u"RBChannel") == 5, "one that lies still is not");
            AllBack();
        }

        void Stock()
        {
            const auto take = [&](ScriptObject* parent) { return Taken(parent, { 1, 2, 3 }, { 0, 16384, 0 }); };
            for (int32_t i = 0; i < kStock; i++)
                Real(*info, u"TimeSeconds") += 1, take(nullptr);
            ScriptObject* const oldest = At(*stock, u"PartPool", kStock - 1);
            Expect(Flying().size() == kStock && Count(*stock, u"FreeParts") == 0 && Vector(Way(*oldest, u"Location")) == Vector{ 1, 2, 3 }, "all are in use");
            Expect(take(oldest) == At(*stock, u"PartPool", kStock - 2), "then the oldest is used again, but not the one that bursts");
            Real(*oldest, u"DrawScale") = 3, Way(*oldest, u"DrawScale3D") = { 2, 2, 2 };
            Expect(take(nullptr) == oldest && Real(*oldest, u"DrawScale") == 1 && Way(*oldest, u"DrawScale3D") == Vector{ 1, 1, 1 }, "as large as a new one");
            for (int32_t i = 0; i < kStock; i++)
                Real(*At(*stock, u"PartPool", i), u"LastSpawnTime") = Real(*info, u"TimeSeconds");
            Expect(!take(nullptr), "none that has only just been used");
            AllBack();
            Whole(*stock, u"FSMPartPoolSize") = 0, Expect(!take(nullptr), "none at all without a stock"), Whole(*stock, u"FSMPartPoolSize") = kStock;
        }

        // What scripts ask
        template <typename T> static std::vector<T> AllOf(const ScriptArray& a) { return { reinterpret_cast<const T*>(a.data), reinterpret_cast<const T*>(a.data) + a.count }; }
        template <typename T> void Give(const ObjectVariable& v, std::byte* to, const T& value)
        {
            if constexpr (kList<T>)
            {
                ScriptArray& list = *reinterpret_cast<ScriptArray*>(to);
                ResizeArray(*v.element, list, int32_t(value.size()));
                std::ranges::copy(value, reinterpret_cast<typename T::value_type*>(list.data));
            }
            else
                *reinterpret_cast<T*>(to) = value;
        }
        // `read` gets the answer, or the first parameter when there is none
        template <typename R, typename... T> void Call(ScriptObject& o, const char16_t* name, const R& read, const T&... values)
        {
            const ScriptFunction& f = *machine.FindFunction(o, Name(name));
            std::array<std::byte, 64> answer{};
            const auto fill = [&](std::byte* block) {
                size_t i = 0;
                ((Give(*f.parameters[i], block + f.parameters[i]->offset, values), i++), ...);
            };
            machine.Event(o, f, fill, [&](const std::byte* block) { if (!f.result) read(block + f.parameters[0]->offset); }, f.result ? answer.data() : nullptr);
            if (!f.result)
                return;
            read(static_cast<const std::byte*>(answer.data()));
            DestroyValue(*f.result, answer.data());
        }
        template <typename R, typename... T> R Asked(ScriptObject& o, const char16_t* name, const T&... values)
        {
            R r{};
            Call(o, name, [&](const std::byte* at) {
                if constexpr (kList<R>)
                    r = AllOf<typename R::value_type>(*reinterpret_cast<const ScriptArray*>(at));
                else
                    r = *reinterpret_cast<const R*>(at);
            }, values...);
            return r;
        }
        using Numbers = std::vector<int32_t>;
        using Bytes = std::vector<uint8_t>;
        std::vector<std::pair<Numbers, bool>> Groups(ScriptObject& c, const Numbers& without, float least)
        {
            std::vector<std::pair<Numbers, bool>> r;
            const ObjectVariable& element = *machine.FindFunction(c, Name(u"GetFragmentGroups"))->result->element;
            Call(c, u"GetFragmentGroups", [&](const std::byte* at) {
                const ScriptArray& all = *reinterpret_cast<const ScriptArray*>(at);
                for (int32_t i = 0; i < all.count; i++)
                {
                    const Members one(machine, *element.structure, all.data + size_t(i) * element.element_size);
                    r.emplace_back(AllOf<int32_t>(one.Get<ScriptArray>(u"FragmentIndices")), one.Get<bool>(u"bGroupIsRooted"));
                }
            }, without, least);
            return r;
        }
        void Questions()
        {
            Plank plank = Made({ 9000, 0, 500 });
            ScriptObject& c = plank.seen;
            const auto yes_to = [&](const char16_t* name, int32_t piece) { return Asked<bool>(c, name, piece); };
            Expect(Asked<int32_t>(c, u"GetNumFragments") == 4 && Asked<int32_t>(c, u"GetNumVisibleFragments") == 4 && Asked<Bytes>(c, u"GetVisibleFragments") == Bytes{ 1, 1, 1, 1 }, "how many pieces there are");
            Expect(yes_to(u"IsFragmentVisible", 2) && !yes_to(u"IsFragmentVisible", 4) && !yes_to(u"IsFragmentVisible", -1), "which are there");
            Expect(yes_to(u"IsFragmentDestroyable", 1) && !yes_to(u"IsFragmentDestroyable", 0) && yes_to(u"IsRootFragment", 0) && !yes_to(u"IsRootFragment", 1) && !yes_to(u"IsRootFragment", 9), "which hold it, and which can go");
            state.meshes[&plank.mesh].pieces[3].never_flies = true;
            Expect(yes_to(u"IsNoPhysFragment", 3) && !yes_to(u"IsNoPhysFragment", 2) && Asked<int32_t>(c, u"GetCoreFragmentIndex") == -1, "which never flies, and that none always stays");
            bool box = false;
            const auto& kind = *machine.FindFunction(c, Name(u"GetFragmentBox"))->result->structure;
            Call(c, u"GetFragmentBox", [&](const std::byte* at) {
                const Members b(machine, kind, const_cast<std::byte*>(at));
                box = Is(b.Get<Vector>(u"Min"), { 9020, -10, 490 }) && Is(b.Get<Vector>(u"Max"), { 9040, 10, 510 }) && b.Get<uint8_t>(u"IsValid") == 1;
            }, 1);
            Expect(box, "where one is");
            Expect(Is(Asked<Vector>(c, u"GetFragmentAverageExteriorNormal", 1), { 0, 0, 1 }) && Is(Asked<Vector>(c, u"GetFragmentAverageExteriorNormal", 8), {}), "and the way out of it");
            Real(c, u"LocalToWorldDeterminant") = -1;
            Expect(Is(Asked<Vector>(c, u"GetFragmentAverageExteriorNormal", 1), { 0, 0, -1 }), "or into it, for a mesh that is mirrored"), Real(c, u"LocalToWorldDeterminant") = 1;
            using Set = std::vector<std::pair<Numbers, bool>>;
            Expect(Groups(c, {}, 20) == Set{ { { 0, 1, 2, 3 }, true } } && Groups(c, { 1, 77 }, 20) == Set{ { { 0 }, true }, { { 2, 3 }, false } }, "which hold on to each other");
            Expect(Groups(c, {}, 401).size() == 4, "none that touch too little");

            machine.Event(c, *machine.FindFunction(c, Name(u"SetVisibleFragments")), [&](std::byte* block) { Give(*machine.FindFunction(c, Name(u"SetVisibleFragments"))->parameters[0], block, Bytes{ 1, 0, 0, 1 }); });
            Expect(There(c) == std::vector<int>{ 1, 0, 0, 1 } && Asked<int32_t>(c, u"GetNumVisibleFragments") == 2, "a script can take some away");
            Numbers holes = Asked<Numbers>(c, u"GetBoundaryHiddenFragments", Numbers{});
            std::ranges::sort(holes);
            Expect(holes == Numbers{ 1, 2 } && Asked<Numbers>(c, u"GetBoundaryHiddenFragments", Numbers{ 1, 50 }) == Numbers{ 2 }, "the holes beside others");

            // Held by an edge
            Yes(c, u"bTopFragmentsRootNonDestroyable") = true, Real(c, u"FragmentBoundsMaxZ") = 512, Real(c, u"FragmentBoundsMinZ") = 400, Real(c, u"TopBottomFragmentDistThreshold") = 3;
            Expect(yes_to(u"IsRootFragment", 2) && !yes_to(u"IsFragmentDestroyable", 2), "those at the upper edge can hold all others");
            Real(c, u"FragmentBoundsMaxZ") = 514;
            Expect(!yes_to(u"IsRootFragment", 2) && yes_to(u"IsFragmentDestroyable", 0), "not those below it");
            Yes(c, u"bTopFragmentsRootNonDestroyable") = false, Yes(c, u"bBottomFragmentsRootNonDestroyable") = true;
            Expect(!yes_to(u"IsRootFragment", 2), "nor those above the lower one"), Real(c, u"FragmentBoundsMinZ") = 488;
            Expect(yes_to(u"IsRootFragment", 2), "which can hold as well"), Yes(plank.actor, u"bMovable") = true;
            Expect(!yes_to(u"IsRootFragment", 2), "but nothing holds what can move"), Yes(plank.actor, u"bMovable") = Yes(c, u"bBottomFragmentsRootNonDestroyable") = false;

            // What a script breaks off
            Plank other = Made({ 10000, 0, 500 });
            const auto loose = [&](bool fly) { return Asked<Bytes>(other.actor, u"BreakOffIsolatedIslands", Bytes{ 1, 1, 0, 1 }, Numbers{ 2 }, Vector{ 0, 1, 0 }, std::vector<ScriptObject*>{}, fly); };
            Expect(loose(false) == Bytes{ 1, 1, 0, 0 } && Flying().empty(), "what nothing holds goes");
            Expect(loose(true) == Bytes{ 1, 1, 0, 0 } && Flying().size() == 1 && Is(Solid().VelocityOf(Body(*Flying()[0])), { 0, 150, 0 }), "or flies");
            AllBack();
            ScriptObject* const part = Asked<ScriptObject*>(other.actor, u"SpawnPart", 1, Vector{ 7, 0, 0 }, Vector{ 0, 0, 2 }, 1.0f, false);
            Expect(part && There(ShapeOfPart(*part)) == std::vector<int>{ 0, 1, 0, 0 } && Is(Solid().VelocityOf(Body(*part)), { 7, 0, 0 }) && Is(Solid().SpinOf(Body(*part)), { 0, 0, 2 }), "one piece");
            const auto before = Body(*part);
            machine.Tell(ShapeOfPart(*part), u"RecreatePhysState");
            Expect(Body(*part) && Body(*part) != before && Is(Solid().SpinOf(Body(*part)), { 0, 0, 2 }) && !Solid().IsStill(Body(*part)), "a new body turns as the old one did");
            ScriptObject* const both = Asked<ScriptObject*>(other.actor, u"SpawnPartMulti", Numbers{ 2, 3 }, Vector{}, Vector{}, 1.0f, false);
            Expect(both && There(ShapeOfPart(*both)) == std::vector<int>{ 0, 0, 1, 1 }, "or two as one");
            machine.Tell(ShapeOfPart(*part), u"DisableRBCollisionWithSMC", In(*both, u"FracturedStaticMeshComponent"), true);
            machine.Tell(*part, u"ResetVisibility");
            Expect(There(ShapeOfPart(*part)) == std::vector<int>{ 0, 1, 0, 0 }, "a piece stays the piece that it is");
            machine.Tell(*part, u"RecyclePart", true);
            Expect(Yes(*part, u"bHasBeenRecycled") && Flying().size() == 1, "and goes back when it is asked to"), AllBack();

            ScriptObject &mark = Make(u"Engine.DecalComponent"), &stays = Make(u"Engine.DecalComponent");
            Whole(mark, u"FracturedStaticMeshComponentIndex") = 2, In(mark, u"ObjectArchetype") = &Default(u"Engine.DecalComponent"), Yes(mark, u"bHasBeenAttached") = Yes(stays, u"bHasBeenAttached") = true;
            Put(other.actor, u"Components", { &mark, &stays }), machine.Tell(other.actor, u"RemoveDecals", 2);
            Expect(!Yes(mark, u"bHasBeenAttached") && Yes(stays, u"bHasBeenAttached"), "the marks on a piece go with it");

            // Rules
            Yes(*info, u"bLimitDamageChunkSize") = true, Real(*info, u"MaxDamageChunkSize") = 12;
            const auto& rules = *machine.FindFunction(*info, Name(u"GetWorldFractureSettings"))->result->structure;
            bool right = false;
            Call(*info, u"GetWorldFractureSettings", [&](const std::byte* at) {
                const Members r(machine, rules, const_cast<std::byte*>(at));
                right = r.Get<bool>(u"bLimitDamageChunkSize") && !r.Get<bool>(u"bLimitExplosionChunkSize") && r.Get<float>(u"MaxDamageChunkSize") == 12 && r.Get<float>(u"FractureExplosionVelScale") == 1 && r.Get<int32_t>(u"MaxNumFacturedChunksToSpawnInAFrame") == 100;
            });
            Expect(right && Asked<float>(*stock, u"GetNumFSMPartsScale") == 1, "what the world has set");
            Yes(*info, u"bLimitDamageChunkSize") = false;
        }

        void Refusals()
        {
            Plank plank = Made({ 8000, 0, 500 }, 1); // with a piece that always stays
            Blow(plank, { 8070, 0, 489 }, 15, 300);
            Expect(Flying().size() == 1 && Is(Solid().VelocityOf(Body(*Flying()[0])), { 0, 0, 300 * (1 - 11.0f / 15) }, 0.1f), "one with a core: pieces fly outwards");
            AllBack();
            ScriptObject &streams = Make(u"Engine.LevelStreamingPersistent"), &always = Make(u"Engine.Object");
            In(streams, u"LoadedLevel") = &always, Put(*info, u"StreamingLevels", { &streams });
            Expect(Refused([&] { Blow(plank, { 8050, 0, 489 }, 15, 300); }, "always there"), "a level that is always there has its own world");
            ScriptObject& own = Make(u"Engine.WorldInfo");
            Real(own, u"MaxDamageChunkSize") = 77, state.levels.push_back({ .object = &always, .actors = { &own } });
            const auto& rules = *machine.FindFunction(*info, Name(u"GetWorldFractureSettings"))->result->structure;
            float size = 0;
            Call(*info, u"GetWorldFractureSettings", [&](const std::byte* at) { size = Members(machine, rules, const_cast<std::byte*>(at)).Get<float>(u"MaxDamageChunkSize"); });
            Expect(size == 77, "whose rules count"), state.levels.pop_back(), Put(*info, u"StreamingLevels", {});
            ScriptObject& nothing = Make(u"Engine.FracturedStaticMeshActor");
            Expect(Refused([&] { machine.Tell(nothing, u"BreakOffPartsInRadius", Vector{}, 1.0f, 1.0f, true); }, "without its mesh"), "what has no mesh cannot break");
            Expect(Refused([&] { machine.Tell(nothing, u"ResetHealth"); }, "without a component"), "nor be mended");
        }
    };
}

int main()
{
    more_structures = { "struct FragmentGroup | whole*: FragmentIndices flag: bGroupIsRooted",
                        "struct WorldFractureSettings | real: ChanceOfPhysicsChunkOverride flag: bEnableChanceOfPhysicsChunkOverride bLimitExplosionChunkSize real: MaxExplosionChunkSize flag: bLimitDamageChunkSize real: MaxDamageChunkSize "
                        "whole: MaxNumFacturedChunksToSpawnInAFrame real: FractureExplosionVelScale" };
    more_tasks = {
        { "FracturedBaseComponent", "GetNumFragments", "whole: Result" },
        { "FracturedBaseComponent", "GetNumVisibleFragments", "whole: Result" },
        { "FracturedBaseComponent", "GetVisibleFragments", "byte*: Result" },
        { "FracturedBaseComponent", "IsFragmentVisible", "whole: Piece flag: Result" },
        { "FracturedStaticMeshComponent", "SetVisibleFragments", "byte*: There" },
        { "FracturedStaticMeshComponent", "IsFragmentDestroyable", "whole: Piece flag: Result" },
        { "FracturedStaticMeshComponent", "IsRootFragment", "whole: Piece flag: Result" },
        { "FracturedStaticMeshComponent", "IsNoPhysFragment", "whole: Piece flag: Result" },
        { "FracturedStaticMeshComponent", "GetFragmentBox", "whole: Piece Box!: Result" },
        { "FracturedStaticMeshComponent", "GetFragmentAverageExteriorNormal", "whole: Piece Vector!: Result" },
        { "FracturedStaticMeshComponent", "GetCoreFragmentIndex", "whole: Result" },
        { "FracturedStaticMeshComponent", "GetFragmentGroups", "whole*: Without real: Least FragmentGroup!*: Result" },
        { "FracturedStaticMeshComponent", "GetBoundaryHiddenFragments", "whole*: Also whole*: Result" },
        { "FracturedStaticMeshComponent", "RecreatePhysState", "" },
        { "StaticMeshComponent", "DisableRBCollisionWithSMC", "one: Other flag: Off" },
        { "FracturedStaticMeshActor", "BreakOffIsolatedIslands", "byte*: There whole*: Gone Vector!: Way one*: Parts flag: Fly", false },
        { "FracturedStaticMeshActor", "SpawnPart", "whole: Piece Vector!: Speed Spin real: Size flag: Blast one: Result" },
        { "FracturedStaticMeshActor", "SpawnPartMulti", "whole*: Pieces Vector!: Speed Spin real: Size flag: Blast one: Result" },
        { "FracturedStaticMeshActor", "RemoveDecals", "whole: Piece" },
        { "FracturedStaticMeshPart", "RecyclePart", "flag: ToStock" },
        { "FractureManager", "GetNumFSMPartsScale", "real: Result" },
        { "WorldInfo", "GetWorldFractureSettings", "WorldFractureSettings!: Result" },
        { "Actor", "UnTouch", "one: Who", false, false },
        { "Actor", "Touch", "one: Who What Vector!: Place Out", false, false },
        { "Actor", "CollisionChanged", "", false, false },
        { "Actor", "Spawned", "", false, false },
        { "Actor", "BaseChange", "", false, false },
        { "Actor", "Detach", "one: Other", false, false },
        { "Actor", "Attach", "one: Other", false, false },
        { "Actor", "OutsideWorldBounds", "", false, false },
        { "Actor", "BroadcastLocalizedMessage", "", false, false },
        { "Actor", "SetInitialState", "", false, false },
        { "Actor", "PostBeginPlay", "", false, false },
        { "Actor", "PreBeginPlay", "", false, false },
        { "Actor", "LostChild", "one: Other", false, false },
        { "Actor", "GainedChild", "one: Other", false, false },
        { "FractureManager", "CreateFSMParts", "" },
        { "FractureManager", "ResetPoolVisibility", "" },
        { "FractureManager", "GetFSMPart", "one: Parent Vector!: Place Rotator!: Turn one: Result" },
        { "FractureManager", "SpawnPartActor", "one: Parent Vector!: Place Rotator!: Turn one: Result" },
        { "FractureManager", "ReturnPartActor", "one: Part" },
        { "FractureManager", "SpawnChunkDestroyEffect", "one: Effect Box!: Around Vector!: Way real: Scale" },
        { "FracturedStaticMeshActor", "ResetHealth", "" },
        { "FracturedStaticMeshActor", "ResetVisibility", "" },
        { "FracturedStaticMeshActor", "BreakOffPartsInRadius", "Vector!: From real: Radius Strength flag: Fly" },
        { "FracturedStaticMeshActor", "SpawnDeferredParts", "flag: Result" },
        { "FracturedStaticMeshActor", "SetLoseChunkReplacementMaterial", "" },
        { "FracturedStaticMeshPart", "Explode", "" },
    };
    try
    {
        Test t;
        try
        {
            t.Blast(), t.Few(), t.Loose(), t.Turns(), t.Stock(), t.Questions(), t.Refusals();
        }
        catch (const std::exception& e)
        {
            t.Expect(false, e.what());
        }
        std::printf("%d failures\n", t.failures);
        return t.failures != 0;
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: no world: %s\n", e.what());
        return 1;
    }
}
