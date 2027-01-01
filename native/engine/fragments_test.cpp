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

        void Refusals()
        {
            Plank plank = Made({ 8000, 0, 500 }, 1); // with a piece that always stays
            Blow(plank, { 8070, 0, 489 }, 15, 300);
            Expect(Flying().size() == 1 && Is(Solid().VelocityOf(Body(*Flying()[0])), { 0, 0, 300 * (1 - 11.0f / 15) }, 0.1f), "one with a core: pieces fly outwards");
            AllBack();
            ScriptObject &streams = Make(u"Engine.LevelStreamingPersistent"), &always = Make(u"Engine.Object");
            In(streams, u"LoadedLevel") = &always, Put(*info, u"StreamingLevels", { &streams });
            Expect(Refused([&] { Blow(plank, { 8050, 0, 489 }, 15, 300); }, "always there"), "a level that is always there is not written"), Put(*info, u"StreamingLevels", {});
            ScriptObject& nothing = Make(u"Engine.FracturedStaticMeshActor");
            Expect(Refused([&] { machine.Tell(nothing, u"BreakOffPartsInRadius", Vector{}, 1.0f, 1.0f, true); }, "without its mesh"), "what has no mesh cannot break");
            Expect(Refused([&] { machine.Tell(nothing, u"ResetHealth"); }, "without a component"), "nor be mended");
        }
    };
}

int main()
{
    more_tasks = {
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
            t.Blast(), t.Few(), t.Loose(), t.Turns(), t.Stock(), t.Refusals();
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
