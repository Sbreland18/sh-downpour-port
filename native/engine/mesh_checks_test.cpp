// Lines and boxes against meshes: their triangles, the few simple bodies made for them, and meshes in the world. On a small package made here
// (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "mesh_checks.h"
#include "world_checks.h"
#include "test_types.h"

#include <cmath>
#include <cstdio>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t vector = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), four = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") });
        const int32_t matrix = t.Structure("Matrix", { Of("XPlane", four), Of("YPlane", four), Of("ZPlane", four), Of("WPlane", four) }), box = t.Structure("Box", { Of("Min", vector), Of("Max", vector), Byte("IsValid") });
        const auto list = [&](const char* name, int32_t of) { return t.List(name, "StructProperty", of); };
        t.Class("Object", 0, { One("Outer", root), Named("Name") }, root);
        const int32_t hull = t.Structure("KConvexElem", { list("VertexData", vector), list("PermutedVertexData", four), t.List("FaceTriData", "IntProperty"), list("EdgeDirections", vector), list("FaceNormalDirections", vector),
                                                            list("FacePlaneData", four), Of("ElemBox", box) });
        const int32_t bodies = t.Structure("KAggregateGeom", { list("SphereElems", t.Structure("KSphereElem", { Of("TM", matrix), Real("Radius") })), list("BoxElems", t.Structure("KBoxElem", { Of("TM", matrix), Real("X"), Real("Y"), Real("Z") })),
                                                                 list("SphylElems", t.Structure("KSphylElem", { Of("TM", matrix), Real("Radius"), Real("Length") })), list("ConvexElems", hull), Flag("bSkipCloseAndParallelChecks") });
        const int32_t atom = t.Structure("BoneAtom", { Of("Rotation", four), Of("Translation", vector), Real("Scale") });
        const int32_t props = t.Class("KMeshProps", root, { Of("AggGeom", bodies), One("PhysMaterial", root) });
        t.Class("Engine", root, { One("DefaultPhysMaterial", root), One("DefaultMaterial", root) });
        t.Class("PhysicalMaterial", root, {}), t.Class("StaticMesh", root, {});
        const int32_t surface = t.Class("MaterialInterface", root, { One("PhysMaterial", root), One("PhysMaterialMask", root) });
        t.Class("Material", surface, {}), t.Class("MaterialInstance", surface, { One("Parent", root) });
        std::vector<Member> of_actors{ One("Owner", root), One("Base", root), Byte("Physics"), Real("DrawScale"), Of("DrawScale3D", vector) };
        for (const char* name : { "bCollideActors", "bBlockActors", "bWorldGeometry", "bCollideWorld", "bCollideAsEncroacher", "bIgnoreEncroachers", "bProjTarget" })
            of_actors.push_back(Flag(name));
        of_actors.push_back(t.Things("Components"));
        t.Class("Terrain", t.Class("Actor", root, of_actors), { t.Things("TerrainComponents") });
        std::vector<Member> own{ One("Owner", root), One("PhysMaterialOverride", root), Of("LocalToWorld", matrix), Real("LocalToWorldDeterminant"), Real("Scale"), Of("Scale3D", vector) };
        for (const char* name : { "CollideActors", "BlockActors", "BlockZeroExtent", "BlockNonZeroExtent" })
            own.push_back(Flag(name));
        const int32_t shape = t.Class("PrimitiveComponent", root, own), mesh = t.Class("MeshComponent", shape, { t.Things("Materials") });
        t.Class("BrushComponent", shape, { One("Brush", root), Of("BrushAggGeom", bodies), Flag("bBlockComplexCollisionTrace"), Flag("AbsoluteScale") });
        t.Class("StaticMeshComponent", mesh, { One("StaticMesh", root) }), 
            t.Class("SkeletalMeshComponent", mesh, { One("SkeletalMesh", root), One("PhysicsAsset", root), One("PhysicsAssetInstance", root), One("ParentAnimComponent", root), t.List("SpaceBases", "StructProperty", atom), t.List("ParentBoneMap", "IntProperty"),
                                                     Flag("bEnableLineCheckWithBounds"), Whole("ClothSim"), Whole("SoftBodySim") });
        t.Class("SkeletalMesh", root, { Flag("bEnableClothLineChecks"), Flag("bUseSimpleLineCollision"), Flag("bUseSimpleBoxCollision"), t.List("PerPolyCollisionBones", "IntProperty") });
        t.Class("RB_BodySetup", props, { Named("BoneName"), Flag("bBlockZeroExtent"), Flag("bBlockNonZeroExtent") });
        t.Class("PhysicsAsset", root, { t.Things("BodySetup") }), t.Class("PhysicsAssetInstance", root, { t.Things("Bodies") });
        t.Class("RB_BodyInstance", root, { One("OwnerComponent", root), Whole("BodyIndex"), One("PhysMaterialOverride", root) });
        t.Class("TerrainComponent", mesh, {});
        t.Class("TerrainMaterial", root, { One("Material", root) });
        return m.Finish();
    }

    bool Near(float a, float b, float by = 0.001f) { return std::fabs(a - b) < by; }
    bool Near(const Vector& a, const Vector& b, float by = 0.001f) { return Near(a.x, b.x, by) && Near(a.y, b.y, by) && Near(a.z, b.z, by); }

    // A floor from 0 to 100 and a wall that stands on its far side, at x = 100 and looks back over it.
    MeshShape Room()
    {
        MeshShape s;
        s.points = { { 0, 0, 0 }, { 100, 0, 0 }, { 100, 100, 0 }, { 0, 100, 0 }, { 100, 0, 100 }, { 100, 100, 100 } };
        s.triangles = { { { 0, 2, 1 }, 3 }, { { 0, 3, 2 }, 3 }, { { 1, 2, 5 }, 7 }, { { 1, 5, 4 }, 7 } };
        s.nodes = { { { -1, -1, -1 }, { 101, 101, 101 }, false, 1, 2 }, { { -1, -1, -1 }, { 101, 101, 1 }, true, 2, 0 }, { { 99, -1, -1 }, { 101, 101, 101 }, true, 2, 2 } };
        return s;
    }
    Matrix Sized(const Vector& scale, const Rotator& turn = {}, const Vector& place = {})
    {
        Matrix m = Matrix::FromRotationAndOrigin(turn, place);
        for (size_t k = 0; k < 3; k++)
            m.m[0][k] *= scale.x, m.m[1][k] *= scale.y, m.m[2][k] *= scale.z;
        return m;
    }

    void OfTriangles()
    {
        const MeshShape room = Room();
        const Matrix here = Matrix::FromRotationAndOrigin({}, {});
        const auto line = [&](const Vector& from, const Vector& to, const Vector& extent = {}, bool any = false) -> std::optional<ShapeHit> {
            ShapeHit hit;
            return TrianglesOnLine(room, here, 1.0f, from, to, extent, any, hit) ? std::optional(hit) : std::nullopt;
        };
        const auto is = [](const std::optional<ShapeHit>& hit, float time, const Vector& normal, int32_t material) {
            const bool ok = hit && Near(hit->time, time) && Near(hit->normal, normal) && hit->material == material;
            if (!ok && hit)
                std::printf("      time %g, normal %g %g %g, material %d\n", double(hit->time), double(hit->normal.x), double(hit->normal.y), double(hit->normal.z), hit->material);
            return ok;
        };
        Expect(is(line({ 30, 60, 50 }, { 30, 60, -50 }), 0.5f, { 0, 0, 1 }, 3) && is(line({ 60, 30, -50 }, { 60, 30, 50 }), 0.5f, { 0, 0, 1 }, 3), "a line through the floor, from above and from below");
        Expect(is(line({ 50, 50, 40 }, { 150, 50, -10 }), 0.5f, { -1, 0, 0 }, 7) && is(line({ 50, 50, 20 }, { 150, 50, -80 }), 0.2f, { 0, 0, 1 }, 3), "of the floor and the wall the nearer one");
        Expect(line({ 50, 50, 40 }, { 150, 50, -10 }, {}, true).has_value() && line({ 50, 50, 20 }, { 150, 50, -80 }, { 2, 2, 2 }, true).has_value(), "either, if any will do");
        Expect(!line({ -20, 50, 50 }, { -20, 50, -50 }) && !line({ 30, 60, 50 }, { 30, 60, 10 }) && !line({ 30, 60, 50 }, { 60, 30, 50 }), "past it, short of it, along it");
        Expect(line({ 30, 60, 50 }, { 30, 60, 0.0005f }).has_value() && !line({ 30, 60, 50 }, { 30, 60, 0.01f }), "a line that ends just before the floor meets it");
        Expect(line({ 60, 30, -50 }, { 60, 30, -0.0005f }).has_value() && !line({ 60, 30, -50 }, { 60, 30, -0.01f }) && !line({ 60, 30, 0.0005f }, { 60, 30, 50 }), "the same from below, and one that starts on the floor and goes up");

        const Vector cube{ 10, 10, 10 };
        Expect(is(line({ 30, 60, 50 }, { 30, 60, -50 }, cube), 0.4f, { 0, 0, 1 }, 3) && is(line({ 50, 50, 50 }, { 150, 50, 50 }, cube), 0.4f, { -1, 0, 0 }, 7), "a box stops where its side touches");
        Expect(is(line({ -5, 50, 50 }, { -5, 50, -50 }, cube), 0.4f, { 0, 0, 1 }, 3) && !line({ -15, 50, 50 }, { -15, 50, -50 }, cube), "a box on the edge, and one beside it");
        Expect(is(line({ 50, 60, 5 }, { 50, 60, 0 }, cube), 0.0f, { 0, 0, 1 }, 3) && !line({ 50, 60, 5 }, { 50, 60, 10 }, cube), "a box that starts in the floor may leave it, but not go deeper");
        const auto touching = line({ 40, 60, 10.00005f }, { 45, 60, 9.99997f }, cube);
        Expect(touching && touching->time == 0.0f && touching->normal.x < -0.04f && touching->normal.z > 0.9f, "a box that lies on the floor and is pushed along is stopped, a little against its way");
        const auto under = line({ 40, 60, -10.00005f }, { 45, 60, -9.99997f }, cube);
        Expect(under && under->time == 0.0f && under->normal.x < -0.04f && under->normal.z < -0.9f, "the same under it");

        // The same room elsewhere: turned a quarter, twice as large
        ShapeHit hit;
        const Matrix there = Sized({ 2, 2, 2 }, { 0, 16384, 0 }, { 1000, 0, 0 });
        Expect(TrianglesOnLine(room, there, 8.0f, { 900, 100, 100 }, { 900, 300, 100 }, {}, false, hit) && is(hit, 0.5f, { 0, -1, 0 }, 7), "a room that is turned and larger");
        Expect(TrianglesOnLine(room, there, 8.0f, { 900, 100, 100 }, { 900, 300, 100 }, cube, false, hit) && is(hit, 0.45f, { 0, -1, 0 }, 7), "a box in it keeps its size");
        Expect(TrianglesOnLine(room, Sized({ 1, 1, -1 }), -1.0f, { 30, 60, 50 }, { 30, 60, -50 }, {}, false, hit) && is(hit, 0.5f, { 0, 0, -1 }, 3), "a mirrored floor looks down");
        const Matrix slope = Matrix::FromRotationAndOrigin({ 6000, 0, 7000 }, {});
        const auto along = [&](float more) {
            const auto& [x, y, z, up] = slope.m;
            const float far = 5.0f * (std::fabs(z[0]) + std::fabs(z[1]) + std::fabs(z[2])) + more;
            const auto at = [&](size_t k) { return 60.0f * x[k] + 30.0f * y[k] + far * z[k]; };
            return TrianglesOnLine(room, slope, 1.0f, { at(0), at(1), at(2) }, { at(0) + 0.5f * x[0], at(1) + 0.5f * x[1], at(2) + 0.5f * x[2] }, { 5, 5, 5 }, false, hit);
        };
        Expect(!along(0.7f) && along(-0.7f), "a box beside a slope");

        Vector place, normal;
        int32_t material = 0;
        Expect(TrianglesInBox(room, here, 1.0f, { 50, 40, 5 }, cube, place, normal, material) && Near(place, { 50, 40, 10 }, 0.01f) && Near(normal, { 0, 0, 1 }) && material == 3, "the way out of the floor");
        Expect(TrianglesInBox(room, there, 8.0f, { 900, 193, 100 }, cube, place, normal, material) && Near(place, { 900, 190, 100 }, 0.01f) && Near(normal, { 0, -1, 0 }) && material == 7, "the way out of the larger wall");
        Expect(!TrianglesInBox(room, here, 1.0f, { 50, 40, 11 }, cube, place, normal, material) && !TrianglesInBox(room, here, 1.0f, { 50, 40, 500 }, cube, place, normal, material), "a place that is free");
    }

    // Four by four squares of 100, with a top of 50 in the middle and one beside it that is lower, in four leaves. It begins at the second place of its ground.
    void MakeGround(Ground& ground, GroundPart& part)
    {
        ground.width = 6, ground.height = 5;
        ground.places.assign(30, 0);
        part.ground = &ground, part.x = 1, part.width = 4;
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 5; x++)
                part.points.push_back({ float(x) * 100, float(y) * 100, x == 2 && y == 2 ? 50.0f : x == 1 && y == 1 ? 20.0f : 0.0f });
        part.nodes.push_back({ { 0, 0, 0 }, { 400, 400, 50 }, false, { 1, 2, 3, 4 } });
        for (int i = 0; i < 4; i++)
        {
            const float x = i % 2 ? 200.0f : 0.0f, y = i / 2 ? 200.0f : 0.0f;
            part.nodes.push_back({ { x, y, 0 }, { x + 200, y + 200, 50 }, true, { uint16_t(i % 2 * 2), uint16_t(i / 2 * 2), 2, 2 } });
        }
    }

    void OfGround()
    {
        Ground ground;
        GroundPart part;
        MakeGround(ground, part);
        ShapeHit hit;
        const auto down = [&](float x, float y, const Vector& extent = {}) { return GroundOnLine(part, { x, y, 100 }, { x, y, -100 }, extent, false, hit) ? 100 - 200 * hit.time : -1000.0f; };
        Expect(Near(down(350, 350), 0) && Near(hit.normal, { 0, 0, 1 }) && Near(down(50, 50), 10, 0.01f) && Near(down(150, 150), 35, 0.01f) && Near(down(250, 250), 25, 0.01f), "straight down onto each quarter of the ground");
        Expect(Near(down(250, 150), 0, 0.01f) && Near(down(230, 190), 30, 0.01f) && Near(down(210, 170), 30, 0.01f), "each square has two sides");
        ground.places[1 * 6 + 3] = 2;
        Expect(Near(down(250, 150), 25, 0.01f) && Near(down(210, 110), 5, 0.01f) && Near(down(290, 190), 5, 0.01f), "one that is cut the other way");
        ground.places[1 * 6 + 3] = 1;
        Expect(down(250, 150) == -1000 && Near(down(250, 250), 25, 0.01f), "one that is a hole");
        ground.places[1 * 6 + 3] = 0, ground.places[2 * 6 + 2] = 1, ground.detail = 2;
        Expect(down(150, 250) == -1000 && down(250, 250) == -1000 && down(150, 350) == -1000 && down(50, 250) != -1000 && down(350, 350) != -1000, "holes of four squares");
        ground.places[2 * 6 + 2] = 0, ground.detail = 1;
        ground.places[1 * 6 + 3] = 2;
        Expect(Near(down(290, 190), 5, 0.01f) && hit.normal.z > 0.8f, "its second side looks up too");
        ground.places[1 * 6 + 3] = 0, part.y = 1, ground.places[2 * 6 + 3] = 1;
        Expect(down(250, 150) == -1000 && down(250, 250) != -1000, "a part that begins further down in its ground");
        ground.places[2 * 6 + 3] = 0, part.x = part.y = 0, ground.places[0] = 1;
        Expect(down(50, 50) == -1000 && down(150, 50) != -1000 && down(50, 150) != -1000, "a hole in the first square");
        ground.places[0] = 0, part.x = 3, part.y = 2, ground.places[4 * 6 + 5] = 1;
        Expect(down(250, 250) == -1000 && down(350, 350) == -1000 && down(150, 350) != -1000 && down(350, 150) != -1000, "past the last place the last one counts");
        ground.places[4 * 6 + 5] = 0, part.x = 1, part.y = 0;
        Expect(down(-5, 50) == -1000 && Near(down(-5, 350, { 10, 10, 10 }), 10, 0.01f) && down(-15, 350, { 10, 10, 10 }) == -1000, "beside it, and a box on its edge");
        const auto across = [&](const Vector& from, const Vector& to, const Vector& extent = {}) { return GroundOnLine(part, from, to, extent, false, hit) ? hit.time : -1.0f; };
        Expect(Near(across({ 0, 200, 25 }, { 400, 200, 25 }), 0.375f) && Near(across({ 400, 200, 25 }, { 0, 200, 25 }), 0.375f) && Near(across({ 200, 0, 25 }, { 200, 400, 25 }), 0.375f) && Near(across({ 200, 400, 25 }, { 200, 0, 25 }), 0.375f),
               "from every side the near slope comes first");
        Expect(hit.normal.y > 0.4f && hit.normal.z > 0.8f && Near(across({ 0, 300, 25 }, { 400, 300, 25 }), -1), "the way that a slope looks, and a line past the top");
        Expect(GroundOnLine(part, { 0, 200, 25 }, { 400, 200, 25 }, {}, true, hit) && GroundOnLine(part, { 0, 200, 25 }, { 400, 200, 25 }, { 5, 5, 5 }, true, hit), "any will do");
        Vector place, normal;
        Expect(GroundInBox(part, { 350, 350, 5 }, { 10, 10, 10 }, place, normal) && Near(place, { 350, 350, 10 }, 0.01f) && Near(normal, { 0, 0, 1 }) && !GroundInBox(part, { 350, 350, 12 }, { 10, 10, 10 }, place, normal) &&
                   !GroundInBox(part, { 350, 350, 80 }, { 10, 10, 10 }, place, normal) && GroundInBox(part, { 200, 200, 55 }, { 10, 10, 10 }, place, normal),
               "a box in the ground, and one above it");

        ScriptObject* const grass = reinterpret_cast<ScriptObject*>(16);
        ScriptObject* const sand = reinterpret_cast<ScriptObject*>(32);
        ground.layers = { { grass, 6, std::vector<uint8_t>(30, 100) }, { sand, 6, std::vector<uint8_t>(30, 0) } };
        ground.layers[1].weights[2 * 6 + 3] = 101, ground.layers[1].weights[29] = 101, ground.layers[1].weights[2 * 6 + 1] = 100;
        const auto of = [&](float x, float y) { const Ground::Layer* l = LayerAt(part, { x, y, 0 }); return l ? l->material : nullptr; };
        Expect(of(0, 0) == grass && of(1.6f, 2.4f) == sand && of(2.6f, 2) == grass && of(0, 2) == grass && of(40, 40) == sand && of(-40, -40) == grass, "the layer that counts most at the nearest place");
        ground.layers.clear();
        const GroundPart nothing{ &ground };
        Expect(!of(0, 0) && !GroundOnLine(nothing, {}, { 1, 1, 1 }, {}, false, hit) && !GroundInBox(nothing, {}, { 1, 1, 1 }, place, normal), "ground without layers, and without squares");
    }

    void InTheWorld(ScriptProgram& program)
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        int made = 0;
        const auto make = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto append = [&]<typename T>(const Members& to, const char16_t* list, const T& what) {
            const ObjectVariable& v = *to.Type().by_name.at({ world.Names().Index(list), 0 });
            auto& a = *reinterpret_cast<ScriptArray*>(to.Data() + v.offset);
            InsertInArray(*v.element, a, a.count, 1);
            reinterpret_cast<T*>(a.data)[a.count - 1] = what;
        };
        ScriptObject& props = make(u"Engine.KMeshProps");
        const Members bodies = Inside(machine, props, u"AggGeom");
        const auto body = [&](const char16_t* kind, const Vector& place = {}, const Rotator& turn = {}) {
            const ObjectVariable& v = *bodies.Type().by_name.at({ world.Names().Index(kind), 0 });
            auto& a = *reinterpret_cast<ScriptArray*>(bodies.Data() + v.offset);
            InsertInArray(*v.element, a, a.count, 1);
            const Members b(machine, *v.element->structure, a.data + size_t(a.count - 1) * v.element->element_size);
            if (std::u16string_view(kind) != u"ConvexElems")
                b.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin(turn, place);
            return b;
        };
        const auto empty = [&] {
            for (const char16_t* kind : { u"SphereElems", u"BoxElems", u"SphylElems", u"ConvexElems" })
                ResizeArray(*bodies.Type().by_name.at({ world.Names().Index(kind), 0 })->element, bodies.Get<ScriptArray>(kind), 0);
        };
        const Matrix here = Matrix::FromRotationAndOrigin({}, {});
        const auto line = [&](const Vector& scale, const Vector& from, const Vector& to, const Vector& extent = {}, bool any = false, const Matrix* at = nullptr) -> std::optional<ShapeHit> {
            ShapeHit hit;
            if (!BodiesOnLine(machine, bodies, at ? *at : here, scale, from, to, extent, any, hit))
                return std::nullopt;
            const Vector way{ to.x - from.x, to.y - from.y, to.z - from.z };
            Expect(extent.x != 0.0f || Near(hit.place, { from.x + way.x * hit.time, from.y + way.y * hit.time, from.z + way.z * hit.time }, 0.01f), "where a line through bodies ends");
            return hit;
        };
        const auto is = [](const std::optional<ShapeHit>& hit, float time, const Vector& normal, bool inside = false) {
            const bool ok = hit && Near(hit->time, time) && Near(hit->normal, normal) && hit->inside == inside;
            if (!ok && hit)
                std::printf("      time %g, normal %g %g %g%s\n", double(hit->time), double(hit->normal.x), double(hit->normal.y), double(hit->normal.z), hit->inside ? ", inside" : "");
            return ok;
        };
        Vector place, normal;
        const auto out = [&](const Vector& scale, const Vector& centre, const Vector& extent, const Matrix* at = nullptr) { return BodiesInBox(machine, bodies, at ? *at : here, scale, centre, extent, place, normal); };
        const Vector one{ 1, 1, 1 }, two{ 2, 2, 2 }, five{ 5, 5, 5 };

        body(u"SphereElems", { 20, 0, 0 }).Get<float>(u"Radius") = 10.0f;
        Expect(!line({ 2, 1, 1 }, { 100, 0, 0 }, { 0, 0, 0 }), "nor one that is wider than it is high");
        Expect(is(line(two, { 100, 0, 0 }, { 0, 0, 0 }), 0.4f, { 1, 0, 0 }) && !line(two, { 100, 25, 0 }, { 0, 25, 0 }) && !line(two, { 100, 0, 0 }, { 70, 0, 0 }) && !line(two, { 100, 0, 0 }, { 200, 0, 0 }), "a line and a ball");
        Expect(is(line(two, { 50, 0, 0 }, { 0, 0, 0 }), 0.0f, { 1, 0, 0 }) && is(line(two, { 100, 0, 0 }, { 0, 0, 0 }, five), 0.39f, { 1, 0, 0 }), "from inside of it; for a box it is a smaller cube");
        Expect(!line({ 1, 1, 2 }, { 100, 0, 0 }, { 0, 0, 0 }) && !out(one, { 20, 0, 0 }, five), "a ball that isn't scaled evenly is not there, and a place never asks for balls");
        empty();

        const Members box = body(u"BoxElems", {}, { 0, 16384, 0 });
        box.Get<float>(u"X") = 40.0f, box.Get<float>(u"Y") = 20.0f, box.Get<float>(u"Z") = 10.0f;
        Expect(is(line(one, { 60, 0, 0 }, { -40, 0, 0 }), 0.5f, { 1, 0, 0 }) && is(line(one, { 0, -70, 0 }, { 0, 30, 0 }), 0.5f, { 0, -1, 0 }) && is(line(one, { 0, 0, -55 }, { 0, 0, 45 }), 0.5f, { 0, 0, -1 }), "a line and a turned box, from three sides");
        Expect(is(line(one, { 60, 0, 0 }, { -40, 0, 0 }, five), 0.45f, { 1, 0, 0 }) && is(line(two, { 0, -95, 0 }, { 0, 5, 0 }, five), 0.5f, { 0, -1, 0 }) && !line(one, { 60, 26, 0 }, { -40, 26, 0 }, five), "a box and a turned box");
        Expect(!line(one, { 60, 0, 0 }, { -40, 0, 40 }) && !line(one, { 60, 0, 0 }, { -40, 0, -40 }) && !line(one, { 60, 0, 0 }, { -40, 80, 0 }) && !line(one, { 60, 0, 0 }, { -40, -80, 0 }), "a line that crosses one side's plane beside the box");
        Expect(is(line(one, { -5, 0, 0 }, { 0, 0, 0 }, five), 0.0f, { -1, 0, 0 }, true), "a box that starts in it and goes deeper is sent back");
        Expect(is(line(one, { 0, 0, 0 }, { 0, 0, -1 }, five), 0.0f, { 0, 0, 1 }, true) && !line(one, { 0, 0, 9 }, { 0, 0, 20 }, five), "a box that starts in it may leave it");
        Expect(is(line(one, { 0, 0, 1 }, { 0, 0, 20 }), 0.0f, { 0, 0, 1 }), "a line from inside looks up");
        Expect(out(one, { 0, 0, 8 }, five) && Near(place, { 0, 0, 10 }, 0.01f) && Near(normal, { 0, 0, 1 }) && !out(one, { 0, 0, 11 }, five) && !out(one, { 16, 0, 0 }, five), "the way out of a box");
        const auto resting = line(one, { 0, 0, 10.00005f }, { 5, 0, 9.99997f }, five);
        Expect(resting && resting->time == 0.0f && !resting->inside && resting->normal.y > 0.04f && resting->normal.z > 0.9f, "a box that lies on it and is pushed along (its direction is the turned box's own)");
        bodies.Get<bool>(u"bSkipCloseAndParallelChecks") = true;
        const auto skipped = line(one, { 0, 0, 10.00005f }, { 5, 0, 9.99997f }, five);
        Expect(skipped && skipped->time > 0.5f, "unless the bodies ask for no such care");
        bodies.Get<bool>(u"bSkipCloseAndParallelChecks") = false;
        empty();

        const auto block_of = [&](const Rotator& turn) {
            const Members b = body(u"BoxElems", {}, turn);
            b.Get<float>(u"X") = b.Get<float>(u"Y") = b.Get<float>(u"Z") = 20.0f;
        };
        block_of({ 0, 8192, 0 });
        Expect(!line(one, { 14, 14, 50 }, { 14, 14, -50 }, five) && line(one, { 11, 11, 50 }, { 11, 11, -50 }, five) && !out(one, { 14, 14, 0 }, five) && out(one, { 11, 11, 0 }, five), "beside a box's turned side");
        empty(), block_of({ 8192, 8192, 0 });
        const Vector ten{ 10, 10, 10 }, corner{ -22.858f, -22.726f, -0.787f };
        Expect(!line(one, corner, { corner.x, corner.y, corner.z + 0.5f }, ten) && !out(one, corner, ten) && line(one, corner, { corner.x, corner.y, corner.z + 0.5f }, { 17, 17, 17 }) && out(one, corner, { 17, 17, 17 }), "two boxes, edge beside edge");
        empty();

        const Members capsule = body(u"SphylElems");
        capsule.Get<float>(u"Radius") = 5.0f, capsule.Get<float>(u"Length") = 20.0f;
        Expect(is(line(one, { 0, 0, 65 }, { 0, 0, -35 }), 0.5f, { 0, 0, 1 }) && is(line(one, { 0, 0, -65 }, { 0, 0, 35 }), 0.5f, { 0, 0, -1 }) && is(line(one, { 55, 0, 3 }, { -45, 0, 3 }), 0.5f, { 1, 0, 0 }), "a line and a capsule: its ends and its side");
        Expect(!line(one, { 55, 0, 16 }, { -45, 0, 16 }) && !line(one, { 55, 6, 0 }, { -45, 6, 0 }) && line(one, { 55, 0, 13 }, { -45, 0, 13 }) && !line(one, { 55, 4.5f, 13 }, { -45, 4.5f, 13 }), "past it, and through its round end");
        Expect(!line(one, { 55, 0, 50 }, { -45, 0, -10 }) && !line(one, { 55, 0, -50 }, { -45, 0, 10 }) && !line(one, { 4.9f, 0, 30 }, { 100, 0, 0 }), "past its ends to a height beside it");
        Expect(is(line(one, { 15, 0, 8 }, { -5, 0, -20 }), 0.5f, { 1, 0, 0 }) && !line(one, { 20, 0, 0 }, { 40, 0, 0 }) && !line(one, { 40, 0, 0 }, { 20, 0, 0 }), "its side comes before the ball at its end; away from it and short of it");
        Expect(is(line(one, { 1, 0, 0 }, { 41, 0, 0 }), 0.0f, { -1, 0, 0 }) && is(line(one, { 0, 0, 69 }, { 0, 0, -31 }, five), 0.5f, { 0, 0, 1 }), "from inside of it; for a box it is an upright block");
        empty();

        // A cube as a hull
        const Members hull = body(u"ConvexElems");
        std::vector<Vector> corners;
        for (const float x : { -10.0f, 10.0f })
            for (const float y : { -10.0f, 10.0f })
                for (const float z : { -10.0f, 10.0f })
                    corners.push_back({ x, y, z });
        for (const Vector& c : corners)
            append(hull, u"VertexData", c);
        using Four = std::array<float, 4>;
        for (size_t i = 0; i < 8; i += 4)
        {
            append(hull, u"PermutedVertexData", Four{ corners[i].x, corners[i + 1].x, corners[i + 2].x, corners[i + 3].x });
            append(hull, u"PermutedVertexData", Four{ corners[i].y, corners[i + 1].y, corners[i + 2].y, corners[i + 3].y });
            append(hull, u"PermutedVertexData", Four{ corners[i].z, corners[i + 1].z, corners[i + 2].z, corners[i + 3].z });
        }
        for (const Vector& axis : { Vector{ 1, 0, 0 }, Vector{ 0, 1, 0 }, Vector{ 0, 0, 1 } })
        {
            append(hull, u"EdgeDirections", axis), append(hull, u"FaceNormalDirections", axis);
            append(hull, u"FacePlaneData", Four{ axis.x, axis.y, axis.z, 10.0f }), append(hull, u"FacePlaneData", Four{ -axis.x, -axis.y, -axis.z, 10.0f });
        }
        hull.Inside(u"ElemBox").Get<Vector>(u"Min") = { -10, -10, -10 }, hull.Inside(u"ElemBox").Get<Vector>(u"Max") = { 10, 10, 10 };
        Expect(!line(one, { 60, 0, 0 }, { -40, 0, 0 }), "a hull without faces is not there");
        append(hull, u"FaceTriData", int32_t(0));
        const Vector wide{ 3, 1, 1 };
        Expect(is(line(wide, { 80, 0, 0 }, { -20, 0, 0 }), 0.5f, { 1, 0, 0 }) && !line(wide, { 80, 11, 0 }, { -20, 11, 0 }) && !line(wide, { 80, 0, 0 }, { 40, 0, 0 }), "a line and a hull that isn't scaled evenly");
        Expect(is(line(wide, { 0, 0, 0 }, { 0, 5, 0 }), 0.0f, { 0, -1, 0 }) && is(line(wide, { 85, 0, 0 }, { -15, 0, 0 }, five), 0.5f, { 1, 0, 0 }) && is(line(wide, { 0, 0, 5 }, { 0, 0, 4 }, five), 0.0f, { 0, 0, 1 }, true), "from inside of it, and a box");
        Expect(!line(wide, { 0, 60, 60 }, { 0, 40, 40 }, five) && !line(wide, { 38, 0, 0 }, { 60, 0, 0 }, five), "a box that stays away, and one that leaves");
        const Matrix turned = Sized({ 1, 1, -1 }, { 0, 8192, 0 }, { 0, 0, 100 });
        Expect(out(wide, { 0, 0, 13 }, five) && Near(place, { 0, 0, 15 }, 0.01f) && Near(normal, { 0, 0, 1 }) && !out(wide, { 0, 0, 16 }, five) && out(one, { 0, 0, 113 }, five, &turned) && Near(place, { 0, 0, 115 }, 0.01f), "the way out of a hull");
        Expect(is(line(one, { 0, 0, 160 }, { 0, 0, 60 }, {}, false, &turned), 0.5f, { 0, 0, 1 }), "a hull that is turned and mirrored");
        body(u"SphereElems", { 40, 0, 0 }).Get<float>(u"Radius") = 10.0f;
        Expect(is(line(one, { 100, 0, 0 }, { 0, 0, 0 }), 0.5f, { 1, 0, 0 }) && is(line(one, { 100, 0, 0 }, { 0, 0, 0 }, {}, true), 0.9f, { 1, 0, 0 }), "the nearest of several bodies, or the first that is found");
        empty();
        for (const float x : { 0.0f, 40.0f })
            body(u"SphereElems", { x, 0, 0 }).Get<float>(u"Radius") = 10.0f;
        const Members last = body(u"BoxElems", { 70, 0, 0 });
        last.Get<float>(u"X") = last.Get<float>(u"Y") = last.Get<float>(u"Z") = 20.0f;
        Expect(is(line(one, { 100, 0, 0 }, { 0, 0, 0 }, {}, true), 0.9f, { 1, 0, 0 }) && is(line(one, { 100, 0, 0 }, { 0, 0, 0 }), 0.2f, { 1, 0, 0 }), "the first that is found ends it, also for other kinds");
        empty();

        // 8272A8E8
        Matrix sizes = Sized({ 2, 3, 0 });
        Expect(Near(TakeScale(sizes), { 2, 3, 0 }) && sizes.m[0][0] == 1.0f && Near(sizes.m[1][1], 1.0f) && sizes.m[2][2] == 0.0f, "the scale of a matrix");

        // Meshes in the world
        ScriptObject &engine = make(u"Engine.Engine"), &shape_of = make(u"Engine.StaticMesh"), &tile = make(u"Engine.Material"), &paint = make(u"Engine.Material"), &copy = make(u"Engine.MaterialInstance"), &stone = make(u"Engine.PhysicalMaterial"),
                     &wood = make(u"Engine.PhysicalMaterial"), &glass = make(u"Engine.PhysicalMaterial"), &looker = make(u"Engine.Actor");
        state.engine = &engine, in(engine, u"DefaultPhysMaterial") = &glass;
        in(tile, u"PhysMaterial") = &stone, in(paint, u"PhysMaterial") = &wood, in(copy, u"Parent") = &tile;
        MeshShape& shape = state.meshes[&shape_of] = Room();
        shape.parts = { { 3, &copy }, { 7, &paint } };
        const auto mesh = [&](const Vector& at) -> ScriptObject& {
            ScriptObject &c = make(u"Engine.StaticMeshComponent"), &owner = make(u"Engine.Actor");
            in(c, u"Owner") = &owner, in(c, u"StaticMesh") = &shape_of;
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                yes(c, flag) = true;
            yes(owner, u"bCollideActors") = yes(owner, u"bBlockActors") = true;
            Field<Matrix>(machine, c, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, at);
            Field<float>(machine, c, u"LocalToWorldDeterminant") = 1.0f;
            state.tree.Add(c, { { at.x + 50, at.y + 50, at.z + 50 }, { 52, 52, 52 } }, false);
            return c;
        };
        ScriptObject& room = mesh({});
        LineHit hit;
        Expect(ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, kTraceExactTime, hit) && hit.time == 0.5f && Near(hit.location, { 30, 60, 0 }) && hit.component == &room && hit.actor == in(room, u"Owner") && hit.material == &copy &&
                   hit.item == 0 && Near(hit.normal, { 0, 0, 1 }),
               "a mesh in the world");
        Expect(ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, 0, hit) && Near(hit.time, 0.46f) && Near(hit.location, { 30, 60, 4 }), "the place is a little before the surface");
        const ScriptObject* first = &room;
        const auto through = [&](const Vector& from, const Vector& to, const Vector& extent = {}, uint32_t flags = kTraceOthers) { return WorldLine(machine, state, &looker, from, to, extent, flags); };
        Expect(through({ 30, 60, 50 }, { 30, 60, -50 }).phys_material == &stone && through({ 50, 50, 50 }, { 150, 50, 50 }).phys_material == &wood && !through({ 30, 160, 50 }, { 30, 160, -50 }).component, "what the floor and the wall are made of");
        append(Members(machine, *room.type, room.data), u"Materials", static_cast<ScriptObject*>(nullptr));
        for (int i = 0; i < 3; i++)
            append(Members(machine, *room.type, room.data), u"Materials", i < 2 ? static_cast<ScriptObject*>(nullptr) : &paint);
        Expect(through({ 30, 60, 50 }, { 30, 60, -50 }).material == &paint, "a component with materials of its own");
        in(room, u"PhysMaterialOverride") = &glass;
        Expect(through({ 30, 60, 50 }, { 30, 60, -50 }).phys_material == &glass, "a component that is made of something else");

        ScriptObject &same = mesh({}), &lower = mesh({ 0, 0, -20 });
        const Vector cube{ 5, 5, 5 };
        const auto floor = through({ 30, 60, 50 }, { 30, 60, -50 }), under = through({ 30, 60, -50 }, { 30, 60, 50 });
        Expect(floor.component == first && under.component == &lower, "the nearest of several meshes, and of two at the same place the first");
        Expect(through({ 30, 60, 50 }, { 30, 60, -50 }, cube).component == &same && through({ 30, 60, -50 }, { 30, 60, 50 }, cube).component == &lower, "for a box of two at the same place the last");
        yes(same, u"BlockNonZeroExtent") = false, yes(room, u"BlockZeroExtent") = false;
        Expect(through({ 30, 60, 50 }, { 30, 60, -50 }).component == &same && through({ 30, 60, 50 }, { 30, 60, -50 }, cube).component == first, "a mesh that is only for lines, and one only for boxes");
        in(*in(same, u"Owner"), u"Owner") = &looker;
        Expect(through({ 30, 60, 50 }, { 30, 60, -50 }).component == &lower, "what belongs to the one who looks doesn't count");

        // Simple bodies instead of the triangles
        const Members block = body(u"BoxElems", { 50, 50, 0 });
        block.Get<float>(u"X") = block.Get<float>(u"Y") = 100.0f, block.Get<float>(u"Z") = 40.0f;
        shape.simple_for_lines = true;
        Expect(!ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, kTraceExactTime, hit), "a mesh that says so but has no bodies is not there");
        shape.has_simple = true;
        bool refused = false;
        try
        {
            ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, kTraceExactTime, hit);
        }
        catch (const NotWritten&)
        {
            refused = true;
        }
        shape.bodies = &props;
        Expect(refused && ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, kTraceExactTime, hit) && Near(hit.time, 0.3f) && !hit.phys_material && !hit.material, "a line that meets the simple body");
        ScriptObject* const owner = std::exchange(in(room, u"Owner"), nullptr);
        Expect(ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, kTraceExactTime, hit) && Near(hit.time, 0.5f), "without an owner only the triangles count");
        in(room, u"Owner") = owner;
        in(room, u"PhysMaterialOverride") = nullptr, yes(room, u"BlockZeroExtent") = true, in(props, u"PhysMaterial") = &wood;
        const bool of_bodies = through({ 30, 60, 50 }, { 30, 60, -50 }).phys_material == &wood;
        in(props, u"PhysMaterial") = nullptr;
        const bool by_default = through({ 30, 60, 50 }, { 30, 60, -50 }).phys_material == &glass;
        shape.parts.push_back({ 1, &copy });
        Expect(of_bodies && by_default && through({ 30, 60, 50 }, { 30, 60, -50 }).phys_material == &stone, "simple bodies are made of what they say, or of what one of the mesh's parts is, or of the usual");
        in(props, u"PhysMaterial") = &stone;
        Expect(ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, 0, hit) && Near(hit.time, 0.29f) && ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, {}, kTraceExactTime | kTraceComplex, hit) &&
                   Near(hit.time, 0.5f) && ComponentLine(machine, state, room, { 30, 60, 50 }, { 30, 60, -50 }, cube, kTraceExactTime, hit) && Near(hit.time, 0.45f),
               "a little before it; one that asks for triangles, and a box");
        Expect(ComponentOverlaps(machine, state, room, { 30, 60, 3 }, cube, 0, &hit) && Near(hit.location, { 30, 60, 5 }, 0.01f) && hit.material == &paint, "a place on the triangles");
        shape.simple_for_boxes = true;
        Expect(ComponentOverlaps(machine, state, room, { 30, 60, 23 }, cube, 0, &hit) && Near(hit.location, { 30, 60, 25 }, 0.01f) && hit.component == &room && hit.phys_material == &stone && !ComponentOverlaps(machine, state, room, { 30, 60, 26 }, cube, 0) &&
                   !ComponentOverlaps(machine, state, room, { 30, 60, 23 }, cube, kTraceComplex),
               "a place in the simple body");

        ScriptObject &meadow = make(u"Engine.TerrainComponent"), &green = make(u"Engine.TerrainMaterial");
        in(meadow, u"Owner") = in(room, u"Owner");
        Field<Matrix>(machine, meadow, u"LocalToWorld") = Sized({ 100, 100, 1 });
        const auto falls = [&](uint32_t flags) { return hit = {}, ComponentLine(machine, state, meadow, { 200, 200, 100 }, { 200, 200, 0 }, {}, flags, hit); };
        bool unknown = false;
        try
        {
            falls(0);
        }
        catch (const NotWritten&)
        {
            unknown = true;
        }
        Ground& ground = state.grounds[&meadow];
        MakeGround(ground, state.ground_parts[&meadow]);
        Expect(unknown && falls(0) && Near(hit.time, 0.46f) && Near(hit.location, { 200, 200, 54 }, 0.01f) && hit.component == &meadow && hit.actor == in(room, u"Owner") && !hit.material && falls(kTraceExactTime) && Near(hit.time, 0.5f), "a line onto the ground");
        in(green, u"Material") = &paint, in(paint, u"PhysMaterial") = &wood;
        ground.layers = { { &green, 6, std::vector<uint8_t>(30, 1) } };
        Expect(falls(kTraceMaterial) && hit.material == &paint && hit.phys_material == &wood, "what it is made of there");
        in(green, u"Material") = &copy;
        Expect(falls(kTraceMaterial) && hit.material == &copy && !hit.phys_material, "a copy of a material does not say it");
        Expect(ComponentOverlaps(machine, state, meadow, { 200, 200, 55 }, cube, 0, &hit) && hit.component == &meadow && !ComponentOverlaps(machine, state, meadow, { 200, 200, 65 }, cube, 0), "a place in the ground");
        ScriptObject& land = make(u"Engine.Terrain");
        const auto onto = [&] { return hit = {}, ActorLine(machine, state, land, { 200, 200, 100 }, { 200, 200, 0 }, {}, 0, hit); };
        const bool bare = onto();
        for (ScriptObject* const part : { static_cast<ScriptObject*>(nullptr), &meadow })
            InsertInArray(ElementOf(machine, land, u"TerrainComponents"), Field<ScriptArray>(machine, land, u"TerrainComponents"), 0, 1), reinterpret_cast<ScriptObject**>(Field<ScriptArray>(machine, land, u"TerrainComponents").data)[0] = part;
        Expect(!bare && onto() && hit.component == &meadow && Near(hit.time, 0.46f), "a line onto a whole terrain");
        state.ground_parts[&meadow].nodes.clear(), state.playing = true;
        const bool nothing = !falls(0);
        state.playing = false;
        Expect(nothing, "ground without boxes");
    }

    // The shape of a volume
    void OfBrush(ScriptProgram& program)
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        ScriptObject &box = *world.Create(program.Find(u"Engine.Actor"), u"box"), &c = *world.Create(program.Find(u"Engine.BrushComponent"), u"shape"), &wood = *world.Create(program.Find(u"Engine.PhysicalMaterial"), u"wood");
        const auto yes = [&](const char16_t* n) -> bool& { return Field<bool>(machine, c, n); };
        Field<ScriptObject*>(machine, c, u"Owner") = &box, Field<ScriptObject*>(machine, c, u"PhysMaterialOverride") = &wood;
        Field<float>(machine, box, u"DrawScale") = 0.5f, Field<Vector>(machine, box, u"DrawScale3D") = { 4, 4, 4 };
        float& size = Field<float>(machine, c, u"Scale");
        size = 0.5f, Field<Vector>(machine, c, u"Scale3D") = { 1, 1, 1 };
        Field<Matrix>(machine, c, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1000, 0, 0 });
        for (const char16_t* const flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
            yes(flag) = true;
        const Members all = Inside(machine, c, u"BrushAggGeom");
        InsertInArray(all.ElementOf(u"BoxElems"), all.Get<ScriptArray>(u"BoxElems"), 0, 1);
        const Members one = all.InList(u"BoxElems", 0);
        one.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, {}), one.Get<float>(u"X") = one.Get<float>(u"Y") = one.Get<float>(u"Z") = 20;

        LineHit hit;
        const Vector five{ 5, 5, 5 };
        const auto line = [&](float from, float to, uint32_t flags = 0) { return hit = {}, ComponentLine(machine, state, c, { from, 0, 0 }, { to, 0, 0 }, {}, flags, hit); };
        const auto place = [&](float x, uint32_t flags = 0) { return hit = {}, ComponentOverlaps(machine, state, c, { x, 0, 0 }, five, flags, &hit); };
        Expect(line(1110, 910) && Near(hit.time, 0.495f) && Near(hit.location, { 1011, 0, 0 }, 0.01f) && Near(hit.normal, { 1, 0, 0 }) && hit.actor == &box && hit.component == &c && hit.phys_material == &wood, "a line stops a little before a volume");
        Expect(line(1110, 910, kTraceExactTime) && Near(hit.time, 0.5f) && !line(1110, 1050), "or right at it, or never comes there");
        Expect(!line(1110, 910, kTraceComplex) && (yes(u"bBlockComplexCollisionTrace") = true) && line(1110, 910, kTraceComplex), "one that asks for triangles only meets some volumes");
        Expect(place(1012) && Near(hit.location, { 1015, 0, 0 }, 0.01f) && hit.actor == &box && hit.phys_material == &wood && !place(1016) && !place(1012, kTraceComplex), "a place in it");
        yes(u"AbsoluteScale") = true, Field<Matrix>(machine, c, u"LocalToWorld") = Sized({ 0.5f, 0.5f, 0.5f }, {}, { 1000, 0, 0 }); // its actor's size does not count
        Expect(line(1110, 910, kTraceExactTime) && Near(hit.location.x, 1005, 0.01f), "a volume with a size of its own");
        size = 0;
        Expect(!line(1110, 1005) && !place(1012), "one without any size");
    }

    // A door: two bodies on its bones
    void OfBones(ScriptProgram& program)
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        int made = 0;
        const auto make = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto grow = [&](const Members& to, const char16_t* list) {
            const ObjectVariable& v = *to.Type().by_name.at({ world.Names().Index(list), 0 });
            auto& a = *reinterpret_cast<ScriptArray*>(to.Data() + v.offset);
            InsertInArray(*v.element, a, a.count, 1);
            return std::pair{ v.element.get(), a.data + size_t(a.count - 1) * v.element->element_size };
        };
        const auto add = [&](ScriptObject& to, const char16_t* list, ScriptObject& what) { *reinterpret_cast<ScriptObject**>(grow(Members(machine, *to.type, to.data), list).second) = &what; };

        ScriptObject &engine = make(u"Engine.Engine"), &usual = make(u"Engine.PhysicalMaterial"), &wood = make(u"Engine.PhysicalMaterial"), &iron = make(u"Engine.PhysicalMaterial"), &door = make(u"Engine.Actor");
        ScriptObject &c = make(u"Engine.SkeletalMeshComponent"), &mesh = make(u"Engine.SkeletalMesh"), &asset = make(u"Engine.PhysicsAsset");
        state.engine = &engine, in(engine, u"DefaultPhysMaterial") = &usual;
        in(c, u"Owner") = &door, in(c, u"SkeletalMesh") = &mesh, in(c, u"PhysicsAsset") = &asset;
        Field<float>(machine, door, u"DrawScale") = 0.5f, Field<Vector>(machine, door, u"DrawScale3D") = { 4, 4, 4 };
        Field<float>(machine, c, u"Scale") = 0.5f, Field<Vector>(machine, c, u"Scale3D") = { 1, 1, 1 };
        Field<Matrix>(machine, c, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1000, 0, 0 });
        yes(mesh, u"bUseSimpleLineCollision") = yes(mesh, u"bUseSimpleBoxCollision") = true;
        Skeleton& skeleton = state.skeletons[&mesh];
        ScriptObject* bodies[3];
        const char16_t* const bones[] = { u"Hinge", u"Leaf", u"Nowhere" };
        for (int i = 0; i < 3; i++)
        {
            ScriptObject& body = *(bodies[i] = &make(u"Engine.RB_BodySetup"));
            add(asset, u"BodySetup", body);
            Field<ScriptName>(machine, body, u"BoneName") = machine.NameFrom(bones[i]);
            yes(body, u"bBlockZeroExtent") = yes(body, u"bBlockNonZeroExtent") = true;
            const Members geometry = Inside(machine, body, u"AggGeom");
            const auto [element, data] = grow(geometry, u"BoxElems");
            const Members box(machine, *element->structure, data);
            box.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, {});
            box.Get<float>(u"X") = box.Get<float>(u"Y") = box.Get<float>(u"Z") = 20.0f;
            if (i == 2)
                continue;
            skeleton.bones.push_back(machine.NameFrom(bones[i]));
            const auto [kind, atom] = grow(Members(machine, *c.type, c.data), u"SpaceBases");
            const Members a(machine, *kind->structure, atom);
            a.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, a.Get<Vector>(u"Translation") = { float(i) * 100.0f, 0, 0 }, a.Get<float>(u"Scale") = 1.0f;
        }
        in(*bodies[1], u"PhysMaterial") = &wood;

        LineHit hit;
        const Vector five{ 5, 5, 5 };
        const auto line = [&](float from, float to, const Vector& extent = {}, uint32_t flags = 0) { return hit = {}, ComponentLine(machine, state, c, { from, 0, 0 }, { to, 0, 0 }, extent, flags, hit); };
        const auto place = [&](float x) { return hit = {}, ComponentOverlaps(machine, state, c, { x, 0, 0 }, five, 0, &hit); };
        Expect(line(1210, 1010) && Near(hit.time, 0.5f) && Near(hit.location, { 1110, 0, 0 }) && Near(hit.normal, { 1, 0, 0 }) && hit.item == 1 && hit.bone == machine.NameFrom(u"Leaf") && hit.component == &c && hit.actor == &door &&
                   hit.phys_material == &wood,
               "a line and a door: not a little before it");
        Expect(line(900, 1100) && hit.item == 0 && Near(hit.time, 0.45f) && !hit.phys_material && !line(900, 980), "its other body comes first from the other side");
        Expect(line(1215, 1015, five) && Near(hit.time, 0.48f) && Near(hit.location, { 1119, 0, 0 }, 0.01f) && line(1215, 1015, five, kTraceExactTime) && Near(hit.time, 0.5f) && Near(hit.location, { 1115, 0, 0 }, 0.01f), "a box is stopped a little before it");
        Expect(line(1112, 1110.5f, five) && hit.time == 0.0f && Near(hit.location, { 1112, 0, 0 }), "but not before its start");
        Expect(place(1112) && Near(hit.location, { 1115, 0, 0 }, 0.01f) && hit.item == 1 && hit.bone == machine.NameFrom(u"Leaf") && hit.phys_material == &wood && hit.actor == &door && !place(1116) && place(1000) && hit.item == 0, "a place in it");
        Expect(!line(50, -50) && !place(0), "a body whose bone the mesh does not have is not there");
        in(c, u"PhysMaterialOverride") = &iron;
        Expect(line(1210, 1010) && hit.phys_material == &iron && place(1112) && hit.phys_material == &wood, "a component that is made of something else, which only lines are told");
        in(c, u"PhysMaterialOverride") = nullptr;

        yes(*bodies[1], u"bBlockZeroExtent") = false;
        Expect(line(1210, 950) && hit.item == 0 && line(1215, 1015, five) && hit.item == 1, "a body that lines go through");
        yes(*bodies[1], u"bBlockZeroExtent") = true, yes(*bodies[1], u"bBlockNonZeroExtent") = false;
        Expect(line(1210, 1010) && hit.item == 1 && !line(1215, 1015, five) && !place(1112), "and one that boxes go through");
        yes(*bodies[1], u"bBlockNonZeroExtent") = true;

        ScriptObject& all = make(u"Engine.PhysicsAssetInstance");
        ScriptObject* solid[2];
        for (int i = 0; i < 2; i++)
        {
            add(all, u"Bodies", *(solid[i] = &make(u"Engine.RB_BodyInstance")));
            in(*solid[i], u"OwnerComponent") = &c, Field<int32_t>(machine, *solid[i], u"BodyIndex") = i;
        }
        in(c, u"PhysicsAssetInstance") = &all;
        const auto of = [&](float from, float to) { return line(from, to) ? hit.phys_material : nullptr; };
        Expect(of(1210, 1010) == &wood && of(900, 1100) == &usual, "solid bodies are made of what they were given, or of the usual");
        in(c, u"PhysMaterialOverride") = &iron;
        const bool of_component = of(1210, 1010) == &iron;
        in(*solid[1], u"PhysMaterialOverride") = &usual;
        Expect(of_component && of(1210, 1010) == &usual && of(900, 1100) == &iron, "or of what their component or they themselves say");

        Field<Vector>(machine, c, u"Scale3D") = { 1, 1, 2 };
        Expect(!line(1210, 1010) && !place(1112), "boxes that aren't scaled evenly are not there");
        Field<Vector>(machine, c, u"Scale3D") = { 1, 1, 1 };
        Field<Matrix>(machine, c, u"LocalToWorld") = Sized({ 0.01f, 1, 1 }, {}, { 1000, 0, 0 });
        Expect(line(1100, 900) && Near(hit.time, 0.445f), "a flat mesh's bodies keep their size");
        Field<Matrix>(machine, c, u"LocalToWorld") = Sized({ 0.00001f, 1, 1 }, {}, { 1000, 0, 0 });
        Expect(!line(1100, 900) && !place(1000), "unless it is too flat");

        const auto refuses = [&](auto&& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        yes(mesh, u"bUseSimpleLineCollision") = false;
        const bool triangles = refuses([&] { line(1210, 1010); }) && !refuses([&] { line(1210, 1010, five); });
        yes(mesh, u"bUseSimpleLineCollision") = true, yes(c, u"bEnableLineCheckWithBounds") = true;
        const bool bounds = refuses([&] { line(1210, 1010); });
        yes(c, u"bEnableLineCheckWithBounds") = false, Field<int32_t>(machine, c, u"ClothSim") = 1;
        const bool cloth = !refuses([&] { line(1210, 1010); }) && !refuses([&] { place(5000); }); // one that lines do not meet
        yes(mesh, u"bEnableClothLineChecks") = true;
        Expect(triangles && bounds && cloth && refuses([&] { line(1210, 1010); }) && refuses([&] { place(5000); }), "what is not written says so");
        yes(mesh, u"bEnableClothLineChecks") = false, Field<int32_t>(machine, c, u"ClothSim") = 0, in(c, u"PhysicsAsset") = nullptr;
        const bool without = !line(1210, 1010) && !place(1112);
        in(c, u"PhysicsAsset") = &asset, in(c, u"SkeletalMesh") = nullptr;
        Expect(without && !line(1210, 1010) && !place(1112), "a mesh without bodies, and no mesh");
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    auto package = Package::Parse(Engine(), error);
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    try
    {
        OfTriangles();
        OfGround();
        InTheWorld(program);
        OfBrush(program);
        OfBones(program);
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
