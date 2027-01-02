// Meshes in the world and how large they are, on a small package made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "components.h"
#include "vector_math.h"
#include "test_package.h"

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
}

int main()
{
    Maker m;
    Builder build{ m };
    const int32_t root = m.Add("Class", "Object", 0);
    const auto element = [&](const char* kind, const std::string& name, int32_t detail) {
        const int32_t object = m.Add(kind, name, root);
        Bytes& b = m.Data(object);
        b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0);
        if (detail || std::strcmp(kind, "ByteProperty") == 0)
            b.U32(uint32_t(detail));
        return object;
    };
    const auto structure = [&](const char* name, std::vector<Member> members) {
        const int32_t object = m.Add("ScriptStruct", name, root);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        m.Data(object).U32(0), m.PutName(m.Data(object), "None");
        return object;
    };
    const int32_t objects = element("ObjectProperty", "Objects_Element", root);
    const auto one = [&](const char* name) { return Member{ name, "ObjectProperty", 0, root }; };
    const auto list = [&](const char* name, int32_t of = 0) { return Member{ name, "ArrayProperty", 0, of ? of : objects }; };
    const auto flag = [](const char* name) { return Member{ name, "BoolProperty" }; };
    const auto whole = [](const char* name) { return Member{ name, "IntProperty" }; };
    const auto real = [](const char* name) { return Member{ name, "FloatProperty" }; };
    const auto named = [](const char* name) { return Member{ name, "NameProperty" }; };
    const auto byte = [](const char* name) { return Member{ name, "ByteProperty" }; };
    const auto of = [](const char* name, int32_t kind) { return Member{ name, "StructProperty", 0, kind }; };
    using Functions = std::vector<std::pair<const char*, std::vector<Member>>>; // that the engine has, and what they are given
    const auto add = [&](const char* name, int32_t parent, std::vector<Member> variables, int32_t object = 0, const Functions& natives = {}) {
        if (!object)
            object = m.Add("Class", name, 0);
        std::vector<std::pair<const char*, int32_t>> functions;
        for (const auto& [called, with] : natives)
        {
            std::vector<Member> given = with;
            for (Member& one : given)
                one.flags |= kParameter;
            functions.push_back({ called, build.Add(object, called, 0, kDefined | kNative, std::move(given), nullptr).object });
        }
        const Builder::Class c = build.AddClass(name, parent, variables, functions, 0, "None", object);
        m.PutName(m.Data(c.defaults), "None");
        return c.object;
    };
    add("Object", 0, { one("Outer"), named("Name") }, root);
    const int32_t vector = structure("Vector", { real("X"), real("Y"), real("Z") }), rotator = structure("Rotator", { whole("Pitch"), whole("Yaw"), whole("Roll") });
    const int32_t four = structure("Plane", { real("X"), real("Y"), real("Z"), real("W") }), matrix = structure("Matrix", { of("X", four), of("Y", four), of("Z", four), of("W", four) });
    const int32_t bounds = structure("BoxSphereBounds", { of("Origin", vector), of("BoxExtent", vector), real("SphereRadius") }), pointer = structure("Pointer", { whole("Dummy") });
    const int32_t atom = structure("BoneAtom", { of("Rotation", four), of("Translation", vector), real("Scale") });
    const int32_t channels = structure("LightingChannelContainer", { flag("bInitialized"), flag("Static"), flag("Dynamic"), flag("CompositeDynamic") });
    const auto list_of = [&](const char* name, int32_t kind) { return Member{ name, "ArrayProperty", 0, element("StructProperty", std::string(name) + "_Element", kind) }; };
    const int32_t numbers = element("IntProperty", "Numbers_Element", 0);

    const int32_t shapes = structure("KAggregateGeom", { list_of("SphereElems", structure("KSphereElem", { of("TM", matrix), real("Radius") })), list_of("BoxElems", structure("KBoxElem", { of("TM", matrix), real("X"), real("Y"), real("Z") })),
                                                           list_of("SphylElems", structure("KSphylElem", { of("TM", matrix), real("Radius"), real("Length") })),
                                                           list_of("ConvexElems", structure("KConvexElem", { of("ElemBox", structure("Box", { of("Min", vector), of("Max", vector), byte("IsValid") })) })) });
    const int32_t bodies = add("KMeshProps", root, { of("AggGeom", shapes) });
    add("RB_BodySetup", bodies, { named("BoneName") });
    add("PhysicsAsset", root, { list("BodySetup"), list("BoundsBodies", numbers) });
    add("StaticMesh", root, {});
    add("SkeletalMesh", root, { of("Bounds", bounds), of("Origin", vector), of("RotOrigin", rotator), one("BoundsPreviewAsset") });
    const int32_t actor = add("Actor", root, { of("Location", vector), of("Rotation", rotator), of("DrawScale3D", vector), of("PrePivot", vector), real("DrawScale"), byte("Physics"), one("Base"), one("BaseSkelComponent"),
                                                 list("Components"), list("AllComponents"), list("Attached"), flag("bDeleteMe"), flag("bStatic"), flag("bCollideActors"), flag("bShadowParented"), flag("bForceOctreeSNFilter"), flag("bComponentOutsideWorld"), flag("bTickIsDisabled"), one("CollisionComponent"), list("Touching") },
        0, { { "AttachComponent", { one("C") } }, { "DetachComponent", { one("C") } }, { "ReattachComponent", { one("C") } } });
    add("WorldInfo", actor, { real("TimeSeconds"), real("RealTimeSeconds") });
    std::vector<Member> own{ one("Owner"), of("LocalToWorld", matrix), of("CachedParentToWorld", matrix), of("Bounds", bounds), of("Translation", vector), of("Scale3D", vector), of("Rotation", rotator), of("LightingChannels", channels),
        real("Scale"), real("BoundsScale"), real("LocalToWorldDeterminant"), real("CachedMaxDrawDistance"), real("MaxDrawDistance"), real("LastRenderTime"), whole("Scene"), list("DecalList"), list("DecalsToReattach"), byte("TickGroup") };
    for (const char* n : { "bAttached", "bNeedsReattach", "bNeedsUpdateTransform", "CollideActors", "BlockActors", "AbsoluteTranslation", "AbsoluteRotation", "AbsoluteScale", "bAcceptsLights", "bUsePrecomputedShadows",
                           "bDontForceEnableDynamicChannel", "bHasExplicitShadowParent", "CastShadow", "bCastDynamicShadow", "bWasSNFiltered", "BlockRigidBody" })
        own.push_back(flag(n));
    for (const char* n : { "FogVolumeComponent", "LightEnvironment", "PreviousLightEnvironment", "ShadowParent", "BodyInstance" })
        own.push_back(one(n));
    const int32_t some = add("ActorComponent", root, {}, 0, { { "DetachFromAny", {} }, { "ForceUpdate", { flag("bTransformOnly") } } });
    own.push_back(flag("AlwaysCheckCollision")), own.push_back(flag("BlockZeroExtent")), own.push_back(flag("BlockNonZeroExtent"));
    const int32_t primitive = add("PrimitiveComponent", some, own, 0,
        { { "SetScale3D", { of("To", vector) } }, { "SetAbsolute", { flag("bPlace"), flag("bTurn"), flag("bSize") } }, { "SetActorCollision", { flag("bCollide"), flag("bBlock"), flag("bAlways") } }, { "SetTraceBlocking", { flag("bLines"), flag("bBoxes") } } });
    const int32_t capture = add("SceneCaptureComponent", some, { one("Owner"), whole("Scene"), one("PostProcess"), flag("bAttached"), flag("bNeedsReattach"), flag("bNeedsUpdateTransform"), flag("bEnabled"), flag("bEnablePostProcess"), flag("bUpdateMatrices"), flag("bForceUpdate"), flag("bUseOrthogonalProjection"),
        flag("AbsoluteTranslation"), flag("AbsoluteRotation"), real("LastUpdateTime"), real("FrameRate"), real("NearPlane"), real("FarPlane"), real("FieldOfView"), whole("FrustumSize"), one("TextureTarget"), of("ProjMatrix", matrix), of("ViewMatrix", matrix), of("Rotation", vector), of("Translation", vector) });
    add("SceneCaptureDepthComponent", capture, {}), add("SceneCapture2DComponent", capture, {});
    add("Model", root, {});
    const int32_t curve = structure("InterpCurveVector", { list_of("Points", structure("InterpCurvePointVector", { real("InVal"), of("OutVal", vector), of("ArriveTangent", vector), of("LeaveTangent", vector), byte("InterpMode") })) });
    add("SplineComponent", primitive, { of("SplineInfo", curve) }), add("ModelComponent", primitive, {});
    add("DrawSphereComponent", primitive, { real("SphereRadius") }), add("RB_RadialImpulseComponent", primitive, { real("ImpulseRadius"), one("PreviewSphere") });
    add("DrawFrustumComponent", primitive, { real("FrustumEndDist") });
    add("Texture2D", root, { whole("SizeX"), whole("SizeY") }), add("SpriteComponent", primitive, { one("Sprite") });
    add("LensFlare", root, { flag("bUseFixedRelativeBoundingBox"), of("FixedRelativeBoundingBox", structure("FlareBox", { of("Min", vector), of("Max", vector), byte("IsValid") })) });
    add("LensFlareComponent", primitive, { one("Template") });
    add("FoliageComponent", primitive, { one("InstanceStaticMesh"), list_of("LitInstances", structure("FoliageInstance", { of("Location", vector) })) });
    add("Terrain", actor, { whole("MaxTesselationLevel") });
    add("TerrainComponent", primitive, { whole("SectionSizeX"), whole("SectionSizeY"), whole("SectionBaseX"), whole("SectionBaseY"), list_of("PatchBounds", structure("TerrainPatchBounds", { real("MinHeight"), real("MaxHeight"), real("MaxDisplacement") })) });
    add("BrushComponent", primitive, { one("Brush") });
    add("DynamicLightEnvironmentComponent", root, { one("Owner"), flag("bEnabled"), flag("bAttached"), flag("bNeedsReattach"), flag("bNeedsUpdateTransform"), whole("Scene") });
    add("StaticMeshComponent", primitive, { one("StaticMesh"), list("LODData") });
    add("SkeletalMeshComponent", primitive, { one("SkeletalMesh"), one("PhysicsAsset"), one("PhysicsAssetInstance"), one("ParentAnimComponent"), list_of("SpaceBases", atom), list("ParentBoneMap", numbers), list("Attachments"),
                                                whole("bForceRawOffset"), whole("bTransformFromAnimParent"), whole("bUseSingleBodyPhysics"), whole("FramesPhysicsAsleep"), flag("bRecentlyRendered"), flag("bConsiderAllBodiesForBounds"), flag("bHasHadPhysicsBlendedIn"), flag("bForceUpdateAttachmentsInTick"),
                                                of("ClothSim", pointer), of("SoftBodySim", pointer), of("RootBoneTranslation", vector), of("LocalToWorldBoneAtom", atom) });

    std::string error;
    ScriptProgram program;
    auto package = Package::Parse(m.Finish(), error);
    if (!package || !program.Add(u"Engine", std::move(*package), error))
    {
        std::printf("FAIL: %s\n", error.c_str());
        return 1;
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto size = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto at = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto list_in = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        int made = 0;
        const auto make = [&](const char16_t* cls) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto put = [&]<typename T>(ScriptObject& o, const char16_t* n, T what) {
            ScriptArray& a = list_in(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<T*>(a.data)[a.count - 1] = what;
        };
        const auto refused = [&](const auto& what) {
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
        const auto near = [](const Vector& a, const Vector& b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.01f; };
        const auto same = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
        const auto around = [&](ScriptObject& c) -> MeshBounds& { return Field<MeshBounds>(machine, c, u"Bounds"); };
        const auto is = [&](ScriptObject& c, const Vector& centre, const Vector& extent, float radius) {
            const MeshBounds& b = around(c);
            const bool ok = near(b.box.centre, centre) && near(b.box.extent, extent) && same(b.radius, radius);
            if (!ok)
                std::printf("      at %g %g %g, half %g %g %g, radius %g\n", double(b.box.centre.x), double(b.box.centre.y), double(b.box.centre.z), double(b.box.extent.x), double(b.box.extent.y), double(b.box.extent.z), double(b.radius));
            return ok;
        };
        // A new body of a list of an Object.KAggregateGeom, turned by `turn` and at `place`
        const auto body = [&](ScriptObject& of_bodies, const char16_t* kind, const Vector& place, const Rotator& turn = {}) {
            const Members all = Inside(machine, of_bodies, u"AggGeom");
            const ObjectVariable& v = *all.Type().by_name.at(name(kind));
            ScriptArray& a = *reinterpret_cast<ScriptArray*>(all.Data() + v.offset);
            InsertInArray(*v.element, a, a.count, 1);
            const Members b(machine, *v.element->structure, a.data + size_t(a.count - 1) * v.element->element_size);
            if (std::u16string_view(kind) != u"ConvexElems")
                b.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin(turn, place);
            return b;
        };
        const auto empty = [&](ScriptObject& of_bodies) {
            for (const char16_t* kind : { u"SphereElems", u"BoxElems", u"SphylElems", u"ConvexElems" })
                Inside(machine, of_bodies, u"AggGeom").Get<ScriptArray>(kind).count = 0;
        };

        ScriptObject &info = make(u"Engine.WorldInfo"), &cart = make(u"Engine.Actor");
        state.levels.push_back({ nullptr, { &info } });
        size(info, u"TimeSeconds") = 100.0f;
        at(cart, u"DrawScale3D") = { 1, 1, 1 }, size(cart, u"DrawScale") = 1.0f;
        const auto component = [&](const char16_t* cls) -> ScriptObject& {
            ScriptObject& c = make(cls);
            at(c, u"Scale3D") = { 1, 1, 1 }, size(c, u"Scale") = size(c, u"BoundsScale") = 1.0f;
            return c;
        };
        const auto moves = [&](ScriptObject& c) {
            yes(c, u"bNeedsUpdateTransform") = true;
            UpdateActorComponents(machine, state, cart);
        };

        // The shape of a volume
        {
            ScriptObject &brush = component(u"Engine.BrushComponent"), &model = make(u"Engine.Model"), &yard = make(u"Engine.Actor");
            at(yard, u"DrawScale3D") = { 1, 1, 1 }, size(yard, u"DrawScale") = 1.0f, at(yard, u"Location") = { 0, 50, 0 };
            put(yard, u"Components", &brush);
            AttachComponent(machine, state, brush, &yard, ActorToWorld(machine, yard));
            Expect(!yes(brush, u"bAttached") && !CanEnter(machine, state, brush), "a volume without a shape stays out");
            in(brush, u"Brush") = &model;
            AttachComponent(machine, state, brush, &yard, ActorToWorld(machine, yard));
            Expect(yes(brush, u"bAttached") && around(brush).box.extent.x == 262144.0f, "one without corners is everywhere");
            state.brushes[&model] = { { -10, 0, 0 }, { 30, 0, 0 }, { 10, 40, 8 } };
            yes(brush, u"bNeedsUpdateTransform") = true;
            UpdateActorComponents(machine, state, yard);
            Expect(is(brush, { 10, 70, 4 }, { 20, 20, 4 }, std::sqrt(816.0f)), "one with corners is around them");
            model.pending_kill = true;
            Expect(!CanEnter(machine, state, brush), "nor one whose shape is gone");
        }

        // A mesh without bones, with bodies made for it
        ScriptObject &plain = component(u"Engine.StaticMeshComponent"), &mesh = make(u"Engine.StaticMesh"), &shape = make(u"Engine.KMeshProps");
        in(plain, u"StaticMesh") = &mesh;
        state.meshes[&mesh] = { false, false, false, false, true, { { {}, { 10, 10, 10 } }, 17.0f }, &shape };
        put(cart, u"Components", &plain);
        at(cart, u"Location") = { 100, 0, 0 };
        AttachComponent(machine, state, plain, &cart, ActorToWorld(machine, cart));
        Expect(yes(plain, u"bAttached") && is(plain, { 100, 0, 0 }, { 11, 11, 11 }, 18), "a mesh in the world, a little larger than it is");
        state.meshes[&mesh].has_simple = true;
        body(shape, u"SphereElems", { 20, 0, 0 }).Get<float>(u"Radius") = 5.0f;
        moves(plain);
        Expect(is(plain, { 107.5f, 0, 0 }, { 18.5f, 11, 11 }, std::sqrt(17.5f * 17.5f + 200.0f) + 1.0f), "a ball beside it makes it larger");
        empty(shape);
        size(cart, u"DrawScale") = 2.0f;
        const Members box = body(shape, u"BoxElems", { 0, 0, 20 }, { 0, 16384, 0 });
        box.Get<float>(u"X") = 40.0f, box.Get<float>(u"Y") = 10.0f, box.Get<float>(u"Z") = 2.0f;
        moves(plain);
        Expect(is(plain, { 100, 0, 11 }, { 21, 41, 32 }, around(plain).radius), "a box that is turned, in an actor of twice the size");
        empty(shape), size(cart, u"DrawScale") = 1.0f;
        const Members capsule = body(shape, u"SphylElems", { 0, 0, 0 }, { 16384, 0, 0 });
        capsule.Get<float>(u"Radius") = 3.0f, capsule.Get<float>(u"Length") = 40.0f;
        moves(plain);
        Expect(is(plain, { 100, 0, 0 }, { 24, 11, 11 }, around(plain).radius), "a capsule that lies down");
        const Members hull = body(shape, u"ConvexElems", {});
        hull.Inside(u"ElemBox").Get<Vector>(u"Min") = { 0, 0, -50 }, hull.Inside(u"ElemBox").Get<Vector>(u"Max") = { 5, 5, 0 };
        moves(plain);
        const bool unused = near(around(plain).box.extent, { 24, 11, 11 });
        hull.Inside(u"ElemBox").Get<uint8_t>(u"IsValid") = 1;
        at(plain, u"Scale3D") = { 1, 1, 2 };
        moves(plain);
        Expect(unused && is(plain, { 100, 0, -40 }, { 11, 11, 61 }, around(plain).radius), "a mesh that isn't scaled evenly has only its hulls");
        at(plain, u"Scale3D") = { 1, 1, 1 };
        yes(plain, u"AbsoluteScale") = true, size(cart, u"DrawScale") = 3.0f;
        moves(plain);
        Expect(near(around(plain).box.extent, { 24, 11, 31 }), "a size of its own, whatever its actor's");
        size(cart, u"DrawScale") = 1.0f, list_in(cart, u"Components").count = 0;

        // A mesh with bones. It can't enter yet, so it is put there.
        ScriptObject &figure = component(u"Engine.SkeletalMeshComponent"), &skin = make(u"Engine.SkeletalMesh"), &asset = make(u"Engine.PhysicsAsset"), &foot = make(u"Engine.RB_BodySetup"), &head = make(u"Engine.RB_BodySetup");
        Expect(refused([&] { in(figure, u"SkeletalMesh") = &skin, AttachComponent(machine, state, figure, &cart, ActorToWorld(machine, cart)); }), "a mesh with bones that enters is not written, and says so");
        in(figure, u"Owner") = &cart, yes(figure, u"bAttached") = true, put(cart, u"Components", &figure);
        state.skeletons[&skin].bones = { name(u"Foot"), name(u"Head") };
        Field<MeshBounds>(machine, skin, u"Bounds") = { { { 0, 0, 5 }, { 1, 2, 3 } }, 4.0f };
        const auto pose = [&](ScriptObject& c, const Quaternion& turn, const Vector& place, float scale = 1.0f) {
            ScriptArray& a = list_in(c, u"SpaceBases");
            InsertInArray(ElementOf(machine, c, u"SpaceBases"), a, a.count, 1);
            const Members b = InList(machine, c, u"SpaceBases", a, a.count - 1);
            b.Get<Quaternion>(u"Rotation") = turn, b.Get<Vector>(u"Translation") = place, b.Get<float>(u"Scale") = scale;
        };
        at(figure, u"RootBoneTranslation") = { 7, 0, 0 }, size(figure, u"BoundsScale") = 2.0f, size(figure, u"LastRenderTime") = 99.5f;
        moves(figure);
        Expect(is(figure, { 107, 0, 5 }, { 2, 4, 6 }, 8) && yes(figure, u"bRecentlyRendered"), "a mesh with bones, as its root has moved");
        size(figure, u"LastRenderTime") = 98.5f, size(figure, u"BoundsScale") = 1.0f, at(figure, u"RootBoneTranslation") = {};
        at(skin, u"Origin") = { 0, 10, 0 }, Field<Rotator>(machine, skin, u"RotOrigin") = { 0, 16384, 0 }, size(cart, u"DrawScale") = 2.0f;
        moves(figure);
        const Members now = Inside(machine, figure, u"LocalToWorldBoneAtom");
        const Quaternion turned = now.Get<Quaternion>(u"Rotation");
        Expect(is(figure, { 80, 0, 10 }, { 4, 2, 6 }, 8) && !yes(figure, u"bRecentlyRendered") && near(now.Get<Vector>(u"Translation"), { 80, 0, 0 }) && same(now.Get<float>(u"Scale"), 2) && same(std::fabs(turned.z), 0.7071f) &&
                   same(std::fabs(turned.w), 0.7071f),
               "with a place, a turn and a size of its own");
        count(figure, u"bForceRawOffset") = 1, size(cart, u"DrawScale") = 1.0f;
        moves(figure);
        Expect(is(figure, { 100, 0, 5 }, { 1, 2, 3 }, 4), "and without them");

        // Its bones have bodies: a foot at the actor, and a head above it, turned by a quarter
        pose(figure, { 0, 0, 0, 1 }, {}), pose(figure, { 0, 0, std::sqrt(0.5f), std::sqrt(0.5f) }, { 0, 0, 100 });
        in(figure, u"PhysicsAsset") = &asset;
        for (ScriptObject* o : { &foot, &head })
            put(asset, u"BodySetup", o);
        put(asset, u"BoundsBodies", int32_t(1));
        Field<ScriptName>(machine, foot, u"BoneName") = name(u"Foot"), Field<ScriptName>(machine, head, u"BoneName") = name(u"Head");
        body(foot, u"SphereElems", {}).Get<float>(u"Radius") = 10.0f;
        body(head, u"SphereElems", { 20, 0, 0 }).Get<float>(u"Radius") = 10.0f;
        moves(figure);
        Expect(is(figure, { 100, 20, 100 }, { 10, 10, 10 }, std::sqrt(300.0f)), "as large as the bodies of its bones that count");
        yes(figure, u"bConsiderAllBodiesForBounds") = true;
        moves(figure);
        Expect(is(figure, { 100, 10, 50 }, { 10, 20, 60 }, std::sqrt(4100.0f)), "or as all of them");
        InList(machine, figure, u"SpaceBases", list_in(figure, u"SpaceBases"), 1).Get<float>(u"Scale") = 0.0f;
        moves(figure);
        const bool hidden = is(figure, { 100, 0, 0 }, { 10, 10, 10 }, std::sqrt(300.0f));
        Field<ScriptName>(machine, foot, u"BoneName") = name(u"Tail"), Field<ScriptName>(machine, head, u"BoneName") = ScriptName{};
        moves(figure);
        Expect(hidden && is(figure, { 100, 0, 0 }, {}, 0), "bones that are hidden or missing count for nothing");
        Field<ScriptName>(machine, foot, u"BoneName") = name(u"Foot"), Field<ScriptName>(machine, head, u"BoneName") = name(u"Head");
        in(figure, u"PhysicsAsset") = nullptr, in(skin, u"BoundsPreviewAsset") = &asset;
        moves(figure);
        Expect(is(figure, { 100, 0, 0 }, { 10, 10, 10 }, std::sqrt(300.0f)), "the mesh's own bodies come first");
        in(skin, u"BoundsPreviewAsset") = nullptr;

        // Another mesh leads it
        ScriptObject& leader = component(u"Engine.SkeletalMeshComponent");
        in(figure, u"ParentAnimComponent") = &leader, in(leader, u"PhysicsAsset") = &asset;
        pose(leader, { 0, 0, 0, 1 }, { 0, 0, 30 });
        for (const int32_t bone : { 0, -1 })
            put(figure, u"ParentBoneMap", bone);
        Field<Matrix>(machine, leader, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 500, 0, 0 });
        moves(figure);
        Expect(is(figure, { 60, 0, 15 }, { 50, 10, 25 }, around(figure).radius),
               "bones as another mesh has them; one that it lacks is at the world's origin");
        list_in(figure, u"ParentBoneMap").count = 1, count(figure, u"bTransformFromAnimParent") = 1;
        moves(figure);
        Expect(near({ Field<Matrix>(machine, figure, u"LocalToWorld").m[3][0], 0, 0 }, { 500, 0, 0 }), "and in its place");
        in(figure, u"ParentAnimComponent") = nullptr;

        // Others, by what is known of them
        {
            const auto measured = [&](ScriptObject& c, const Vector& place) -> MeshBounds& {
                Field<Matrix>(machine, c, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, place);
                MeasureComponent(machine, state, c);
                return around(c);
            };
            const auto fits = [&](const MeshBounds& b, const Vector& centre, const Vector& extent, float radius) { return near(b.box.centre, centre) && near(b.box.extent, extent) && same(b.radius, radius); };
            ScriptObject &ball = make(u"Engine.DrawSphereComponent"), &push = make(u"Engine.RB_RadialImpulseComponent"), &cone = make(u"Engine.DrawFrustumComponent");
            size(ball, u"SphereRadius") = 5, size(push, u"ImpulseRadius") = 7, size(cone, u"FrustumEndDist") = 100;
            Expect(fits(measured(ball, { 1, 2, 3 }), { 1, 2, 3 }, { 5, 5, 5 }, 5) && fits(measured(push, { 1, 2, 3 }), { 1, 2, 3 }, { 7, 7, 7 }, 7), "balls");
            Expect(fits(measured(cone, { 1, 2, 3 }), { 1, 2, 3 }, { 100, 100, 100 }, 100), "what a camera sees");

            ScriptObject& way = make(u"Engine.SplineComponent");
            Expect(fits(measured(way, { 1, 2, 3 }), { 1, 2, 3 }, {}, 0), "a way without points");
            const Members points = Inside(machine, way, u"SplineInfo");
            ScriptArray& stops = points.Get<ScriptArray>(u"Points");
            InsertInArray(points.ElementOf(u"Points"), stops, 0, 3);
            const auto stop = [&](int32_t i) { return points.InList(u"Points", i); };
            stop(1).Get<float>(u"InVal") = 1, stop(1).Get<Vector>(u"OutVal") = { 10, 0, 0 }, stop(2).Get<float>(u"InVal") = 2, stop(2).Get<Vector>(u"OutVal") = { 10, 4, 0 };
            stop(0).Get<Vector>(u"LeaveTangent") = { 0, 0, 12 }, stop(0).Get<uint8_t>(u"InterpMode") = 3; // it rises to 12 t (1 - t)^2, at a third of the time
            Expect(fits(measured(way, {}), { 5, 2, 0.8889f }, { 5, 2, 0.8889f }, std::sqrt(29.79f)), "a way that bends out of the box around its points");
            stop(0).Get<uint8_t>(u"InterpMode") = 0;
            Expect(measured(way, {}).box.extent.z == 0, "and a straight one");

            ScriptObject &sign = make(u"Engine.SpriteComponent"), &picture = make(u"Engine.Texture2D");
            Expect(fits(measured(sign, {}), {}, { 1, 1, 1 }, std::sqrt(3.0f)), "a sign without a picture");
            count(picture, u"SizeX") = 32, count(picture, u"SizeY") = 64, in(sign, u"Sprite") = &picture, in(sign, u"Owner") = &cart;
            const float before = std::exchange(size(cart, u"DrawScale"), 2.0f);
            Expect(fits(measured(sign, {}), {}, { 128, 128, 128 }, 128 * std::sqrt(3.0f)), "one of somebody who is twice as large"), size(cart, u"DrawScale") = before;

            ScriptObject &flare = make(u"Engine.LensFlareComponent"), &glow = make(u"Engine.LensFlare");
            in(flare, u"Template") = &glow;
            Expect(measured(flare, {}).box.extent.x == 262144, "a flare that could be anywhere");
            yes(glow, u"bUseFixedRelativeBoundingBox") = true, Inside(machine, glow, u"FixedRelativeBoundingBox").Get<Vector>(u"Min") = { -1, -2, -3 }, Inside(machine, glow, u"FixedRelativeBoundingBox").Get<Vector>(u"Max") = { 3, 2, 1 };
            Expect(near(measured(flare, { 10, 0, 0 }).box.centre, { 11, 0, -1 }) && near(around(flare).box.extent, { 2, 2, 2 }), "and one whose box is known");

            ScriptObject &bushes = make(u"Engine.FoliageComponent"), &bush = make(u"Engine.StaticMesh");
            InsertInArray(ElementOf(machine, bushes, u"LitInstances"), list_in(bushes, u"LitInstances"), 0, 2);
            InList(machine, bushes, u"LitInstances", list_in(bushes, u"LitInstances"), 1).Get<Vector>(u"Location") = { -10, 4, 0 };
            Expect(fits(measured(bushes, {}), { -5, 2, 0 }, { 5, 2, 0 }, std::sqrt(29.0f)), "copies of a mesh that is not there");
            in(bushes, u"InstanceStaticMesh") = &bush;
            Expect(refused([&] { measured(bushes, {}); }), "one whose shape nobody has read");
            state.meshes[&bush].bounds.radius = 1;
            Expect(near(measured(bushes, {}).box.extent, { 6, 3, 1 }), "and around each of them");

            ScriptObject &land = make(u"Engine.Terrain"), &piece = make(u"Engine.TerrainComponent");
            in(piece, u"Outer") = &land, count(land, u"MaxTesselationLevel") = 2, count(piece, u"SectionSizeX") = 2, count(piece, u"SectionSizeY") = 1, count(piece, u"SectionBaseX") = 1;
            const auto wrong = [&](const char* why) {
                try
                {
                    measured(piece, {});
                }
                catch (const ScriptError& e)
                {
                    return std::string(e.what()).find(why) != std::string::npos;
                }
                return false;
            };
            Expect(wrong("without the ground"), "a part of no ground");
            Ground& ground = state.grounds[&land];
            Expect(wrong("without its heights"), "ground without heights");
            ground.width = 4, ground.height = 3, ground.heights.assign(12, 32768);
            ground.heights[6] = 32768 + 1280, ground.heights[3] = 32768 - 256; // at 2, 1 ten up, and the last of the first row two down
            const MeshBounds& whole_land = measured(piece, {});
            const ScriptArray& patches = list_in(piece, u"PatchBounds");
            const auto patch = [&](int32_t i, const char16_t* what) { return InList(machine, piece, u"PatchBounds", patches, i).Get<float>(what); };
            Expect(patches.count == 2 && patch(0, u"MaxHeight") == 10 && patch(0, u"MinHeight") == -2 && patch(1, u"MaxHeight") == 0 && patch(1, u"MinHeight") == -2 && patch(1, u"MaxDisplacement") == 1, "how high and low the squares of ground are");
            Expect(near(whole_land.box.centre, { 2, 1, 4 }) && near(whole_land.box.extent, { 4, 3, 7 }), "and all of them");
        }

        // Cameras of a level itself
        {
            ScriptObject &tower = make(u"Engine.Actor"), &depth = make(u"Engine.SceneCaptureDepthComponent"), &look = make(u"Engine.SceneCapture2DComponent");
            at(tower, u"DrawScale3D") = { 1, 1, 1 }, size(tower, u"DrawScale") = 1, at(tower, u"Location") = { 100, 0, 0 };
            const uint32_t scene = std::exchange(state.scene, 1u);
            const auto sees = [&](ScriptObject& c, const char16_t* which, const Vector& p) {
                const auto& t = Field<Matrix>(machine, c, which).m;
                const auto along = [&](size_t i) { return p.x * t[0][i] + p.y * t[1][i] + p.z * t[2][i] + t[3][i]; };
                return Vector{ along(0), along(1), along(2) };
            };
            const auto now_is = [&](float time) { size(info, u"RealTimeSeconds") = time; };
            const auto comes_in = [&](ScriptObject& c) { AttachComponent(machine, state, c, &tower, ActorToWorld(machine, tower)); };
            const auto goes_on = [&] {
                for (ScriptObject* c : { &depth, &look })
                    yes(*c, u"bNeedsUpdateTransform") = true;
                UpdateActorComponents(machine, state, tower);
            };
            for (ScriptObject* c : { &depth, &look })
                yes(*c, u"bEnabled") = yes(*c, u"bUpdateMatrices") = true, size(*c, u"FrameRate") = 10, size(*c, u"NearPlane") = 10, size(*c, u"FarPlane") = 110, size(*c, u"FieldOfView") = 90, put(tower, u"Components", c);
            now_is(5), yes(depth, u"bUseOrthogonalProjection") = true, count(depth, u"FrustumSize") = 50, at(depth, u"Rotation") = { 1, 0, 0 }, at(depth, u"Translation") = { 0, 5, 0 };
            comes_in(depth);
            Expect(yes(depth, u"bAttached") && near(sees(depth, u"ViewMatrix", { 150, 25, 30 }), { 20, 30, 50 }) && near(sees(depth, u"ProjMatrix", { 100, 50, 60 }), { 2, 1, 0.599f }) && size(depth, u"LastUpdateTime") == 5, "a camera that only takes how far everything is");
            at(tower, u"Location") = { 200, 0, 0 }, now_is(5.05f), goes_on();
            const bool waits = near(sees(depth, u"ViewMatrix", { 150, 25, 30 }), { 20, 30, 50 });
            now_is(5.2f), goes_on();
            const bool follows = near(sees(depth, u"ViewMatrix", { 250, 25, 30 }), { 20, 30, 50 }) && size(depth, u"LastUpdateTime") == 5.2f;
            at(tower, u"Location") = { 300, 0, 0 }, yes(depth, u"bForceUpdate") = true, goes_on();
            Expect(waits && follows && near(sees(depth, u"ViewMatrix", { 350, 25, 30 }), { 20, 30, 50 }) && !yes(depth, u"bForceUpdate"), "it only follows when it takes its next picture, or is told to");
            Field<Rotator>(machine, tower, u"Rotation") = { 0, 16384, 0 }, yes(depth, u"bForceUpdate") = true, goes_on();
            const bool turns = near(sees(depth, u"ViewMatrix", { 300, 50, 0 }), { -5, 0, 50 }); // its own place is 5 to the side, which is now against x
            yes(depth, u"AbsoluteRotation") = yes(depth, u"bForceUpdate") = true, goes_on();
            const bool own_way = near(sees(depth, u"ViewMatrix", { 350, 25, 30 }), { 20, 30, 50 });
            yes(depth, u"AbsoluteTranslation") = yes(depth, u"bForceUpdate") = true, goes_on();
            Expect(turns && own_way && near(sees(depth, u"ViewMatrix", { 50, 25, 30 }), { 20, 30, 50 }), "with its actor, or in a direction and at a place of its own");
            yes(depth, u"bUseOrthogonalProjection") = false, yes(depth, u"bForceUpdate") = true;
            const bool narrows = refused(goes_on);
            yes(depth, u"bForceUpdate") = true, yes(depth, u"bUpdateMatrices") = false, goes_on();
            Expect(narrows && near(sees(depth, u"ViewMatrix", { 50, 25, 30 }), { 20, 30, 50 }) && !yes(depth, u"bForceUpdate"), "one that sees far things smaller is not written; one that stays as it is");

            at(tower, u"Location") = { 100, 0, 0 }, Field<Rotator>(machine, tower, u"Rotation") = {};
            comes_in(look), put(tower, u"Components", &look); // which it left, since it had been there already
            Expect(near(sees(look, u"ViewMatrix", { 150, 20, 30 }), { 20, 30, 50 }) && near(sees(look, u"ProjMatrix", { 9, 9, 110 }), { 9, 16, 110 }), "a camera whose picture is shown somewhere");
            ScriptObject& canvas = make(u"Engine.Texture2D");
            count(canvas, u"SizeX") = 200, count(canvas, u"SizeY") = 100, in(look, u"TextureTarget") = &canvas, size(look, u"FarPlane") = 0, yes(look, u"bNeedsUpdateTransform") = true;
            goes_on();
            Expect(near(sees(look, u"ProjMatrix", { 9, 9, 1000 }), { 9, 18, 989.01f }), "as wide as that picture, and as far as anything goes");
            Field<Matrix>(machine, look, u"ProjMatrix") = {}, yes(look, u"bEnabled") = false, goes_on();
            const bool nothing = near(sees(look, u"ProjMatrix", { 9, 9, 1000 }), {});
            DetachComponent(machine, state, look), size(look, u"NearPlane") = -4, size(look, u"FarPlane") = 0.5f, size(look, u"FieldOfView") = 200, comes_in(look);
            const bool least = size(look, u"NearPlane") == 1 && size(look, u"FarPlane") == 1 && size(look, u"FieldOfView") == 179;
            DetachComponent(machine, state, look), size(look, u"FieldOfView") = -3, size(look, u"FarPlane") = std::numeric_limits<float>::infinity(), comes_in(look);
            Expect(nothing && least && size(look, u"FieldOfView") == 1 && size(look, u"FarPlane") == std::numeric_limits<float>::max(), "within what a camera can do");
            DetachComponent(machine, state, look), yes(look, u"bEnablePostProcess") = true, comes_in(look), DetachComponent(machine, state, look), in(look, u"PostProcess") = &canvas;
            Expect(refused([&] { comes_in(look); }), "effects of its own are not written");
            state.scene = scene;
        }

        // What scripts do with parts of actors
        {
            RegisterAttaching(machine, state);
            const auto call = [&](ScriptObject& o, const char16_t* function, const auto&... values) {
                const ScriptFunction& f = *machine.FindFunction(o, name(function));
                std::byte block[64] = {};
                size_t i = 0;
                (std::memcpy(block + f.parameters[i++]->offset, &values, sizeof(values)), ...);
                machine.Call(o, f, block, nullptr);
            };
            ScriptObject &shelf = make(u"Engine.Actor"), &other = make(u"Engine.Actor"), &ball = component(u"Engine.DrawSphereComponent");
            for (ScriptObject* o : { &shelf, &other })
                at(*o, u"DrawScale3D") = { 1, 1, 1 }, size(*o, u"DrawScale") = 1;
            at(shelf, u"Location") = { 50, 0, 0 }, at(other, u"Location") = { 0, 70, 0 }, size(ball, u"SphereRadius") = 5;
            ScriptObject* const none = nullptr;
            ScriptObject* const it = &ball;
            call(shelf, u"AttachComponent", it);
            Expect(in(ball, u"Owner") == &shelf && yes(ball, u"bAttached") && list_in(shelf, u"Components").count == 1 && is(ball, { 50, 0, 0 }, { 5, 5, 5 }, 5), "a part joins an actor");
            call(shelf, u"ReattachComponent", none), call(shelf, u"DetachComponent", none), call(other, u"DetachComponent", it);
            const bool stays = yes(ball, u"bAttached") && list_in(shelf, u"Components").count == 1;
            size(ball, u"SphereRadius") = 6, call(shelf, u"ReattachComponent", it);
            Expect(stays && is(ball, { 50, 0, 0 }, { 6, 6, 6 }, 6) && list_in(shelf, u"Components").count == 1, "and joins it again");
            size(ball, u"SphereRadius") = 7, call(ball, u"ForceUpdate", false);
            const bool anew = is(ball, { 50, 0, 0 }, { 7, 7, 7 }, 7);
            at(shelf, u"Location") = { 60, 0, 0 }, call(ball, u"ForceUpdate", true);
            Expect(anew && is(ball, { 60, 0, 0 }, { 7, 7, 7 }, 7), "what changed is seen at once");
            const ScriptArray kept = list_in(shelf, u"Components");
            list_in(shelf, u"Components").count = 0, at(shelf, u"Location") = { 80, 0, 0 }, call(ball, u"ForceUpdate", true);
            const bool not_listed = is(ball, { 60, 0, 0 }, { 7, 7, 7 }, 7);
            list_in(shelf, u"Components") = kept;
            const Vector larger{ 2, 2, 2 };
            call(ball, u"SetScale3D", at(ball, u"Scale3D"));
            const bool same_size = !yes(ball, u"bNeedsUpdateTransform");
            call(ball, u"SetScale3D", larger);
            Expect(not_listed && same_size && at(ball, u"Scale3D") == larger && yes(ball, u"bNeedsUpdateTransform"), "a size of its own, in the next turn");
            call(ball, u"SetAbsolute", true, false, true), UpdateActorComponents(machine, state, shelf);
            Expect(yes(ball, u"AbsoluteTranslation") && !yes(ball, u"AbsoluteRotation") && yes(ball, u"AbsoluteScale") && near(around(ball).box.centre, {}), "a place of its own");
            call(ball, u"SetActorCollision", true, true, true), call(ball, u"SetTraceBlocking", true, false);
            Expect(yes(ball, u"CollideActors") && yes(ball, u"BlockActors") && yes(ball, u"AlwaysCheckCollision") && yes(ball, u"BlockZeroExtent") && !yes(ball, u"BlockNonZeroExtent"), "what it meets");
            call(ball, u"DetachFromAny");
            Expect(!yes(ball, u"bAttached") && !in(ball, u"Owner") && list_in(shelf, u"Components").count == 0, "and it leaves whomever it belongs to");
            call(ball, u"ForceUpdate", true), call(other, u"AttachComponent", it), call(other, u"DetachComponent", it);
            Expect(!yes(ball, u"bAttached") && list_in(other, u"Components").count == 0, "or its actor lets it go");
        }

        // At rest
        state.playing = true, count(figure, u"FramesPhysicsAsleep") = 6, Field<uint8_t>(machine, cart, u"Physics") = 10;
        const MeshBounds before = around(figure);
        moves(figure);
        Expect(near(before.box.centre, around(figure).box.centre), "a body at rest is not measured again");
        Field<uint8_t>(machine, cart, u"Physics") = 0;

        // What is not written
        const auto says_so = [&](const auto& set, const auto& reset) {
            set();
            const bool r = refused([&] { moves(figure); });
            reset();
            return r;
        };
        Expect(says_so([&] { state.skeletons[&skin].each_with_triangles = true; }, [&] { state.skeletons[&skin].each_with_triangles = false; }) &&
                   says_so([&] { state.skeletons.clear(); }, [] {}),
               "triangles of bones are not written, and say so");
        ScriptObject& lamp = make(u"Engine.DynamicLightEnvironmentComponent");
        const auto comes = [&] { AttachComponent(machine, state, lamp, &cart, ActorToWorld(machine, cart)); };
        const auto goes = [&] { DetachComponent(machine, state, lamp); };
        yes(lamp, u"bEnabled") = false; // light_environments_test.cpp has those that are switched on
        comes();
        const bool came = yes(lamp, u"bAttached");
        goes();
        const bool gone = !yes(lamp, u"bAttached");
        comes();
        Expect(came && gone && yes(lamp, u"bAttached"), "a light environment that is switched off");
        goes();
        in(figure, u"SkeletalMesh") = nullptr;
        moves(figure);
        Expect(around(figure).box.extent.x == 262144.0f, "without a mesh it is everywhere");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
