#include "fragments.h"

#include "character_parts.h"
#include "components.h"
#include "level_steps.h"
#include "scalar_math.h"
#include "sequences.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        // The mesh of a component if it can shatter. 824619C0
        const MeshShape* ShapeOf(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            const ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, c, u"StaticMesh")); // no script knows its class
            if (!mesh)
                return nullptr;
            const auto found = state.meshes.find(mesh);
            return found == state.meshes.end() ? throw NotWritten("the pieces of a mesh") : found->second.pieces.empty() ? nullptr : &found->second;
        }
        int32_t PieceCount(const MeshShape* shape) { return shape ? int32_t(shape->pieces.size()) : 0; } // 825B87B8
        std::span<uint8_t> ThereIn(ScriptMachine& m, ScriptObject& c)
        {
            const ScriptArray& list = Field<ScriptArray>(m, c, u"VisibleFragments");
            return { reinterpret_cast<uint8_t*>(list.data), size_t(list.count) };
        }
        bool IsThere(ScriptMachine& m, ScriptObject& c, int32_t piece) // function 696: 825B8788
        {
            const std::span<const uint8_t> there = ThereIn(m, c);
            return piece >= 0 && size_t(piece) < there.size() && there[size_t(piece)];
        }

        struct Corners
        {
            Vector low, high;
            bool any = false;
            void Add(const Vector& a, const Vector& b) // 823D46D8
            {
                const auto less = [](float x, float y) { return x - y >= 0.0f ? y : x; };
                const auto more = [](float x, float y) { return x - y >= 0.0f ? x : y; };
                low = any ? Vector{ less(low.x, a.x), less(low.y, a.y), less(low.z, a.z) } : a;
                high = any ? Vector{ more(high.x, b.x), more(high.y, b.y), more(high.z, b.z) } : b;
                any = true;
            }
        };
        Corners CornersOf(const MeshBounds& b) // 823D2888
        {
            const Vector &o = b.box.centre, &e = b.box.extent;
            return { { o.x - e.x, o.y - e.y, o.z - e.z }, { o.x + e.x, o.y + e.y, o.z + e.z }, true };
        }
        Corners Put(const Corners& box, const Matrix& at) // 8234FBF0
        {
            Corners r;
            if (box.any)
                for (const float x : { box.low.x, box.high.x })
                    for (const float y : { box.low.y, box.high.y })
                        for (const float z : { box.low.z, box.high.z })
                        {
                            const auto along = [&](size_t k) { return ((x * at.m[0][k] + y * at.m[1][k]) + z * at.m[2][k]) + at.m[3][k]; };
                            const Vector corner{ along(0), along(1), along(2) };
                            r.Add(corner, corner);
                        }
            return r;
        }
        MeshBounds Around(const Corners& c) // 823D4C38, 823D4B88
        {
            MeshBounds r;
            Vector& e = r.box.extent;
            e = { (c.high.x - c.low.x) * 0.5f, (c.high.y - c.low.y) * 0.5f, (c.high.z - c.low.z) * 0.5f };
            r.box.centre = { e.x + c.low.x, e.y + c.low.y, e.z + c.low.z };
            r.radius = std::sqrt(MulAdd(e.z, e.z, MulAdd(e.x, e.x, e.y * e.y)));
            return r;
        }
        Corners BoxOfPiece(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, int32_t piece) // 825BA128
        {
            const Matrix& at = Field<Matrix>(m, c, u"LocalToWorld");
            if (!shape)
            {
                const Vector place{ at.m[3][0], at.m[3][1], at.m[3][2] };
                return { place, place, true };
            }
            return Put(piece >= 0 && piece < PieceCount(shape) ? CornersOf(shape->pieces[size_t(piece)].bounds) : Corners{ {}, {}, true }, at);
        }

        // Function 720: 825B8930, 825B94A0
        void Show(ScriptMachine& m, const EngineState& state, ScriptObject& c, const std::vector<uint8_t>& wanted, bool even_the_same)
        {
            if (!Field<ScriptObject*>(m, c, u"StaticMesh") || (!even_the_same && std::ranges::equal(ThereIn(m, c), wanted)))
                return;
            const auto put = [&](const char16_t* name, const std::vector<uint8_t>& values) {
                ScriptArray& list = Field<ScriptArray>(m, c, name);
                ResizeArray(ElementOf(m, c, name), list, int32_t(values.size()));
                std::ranges::copy(values, reinterpret_cast<uint8_t*>(list.data));
            };
            Field<bool>(m, c, u"bVisibilityHasChanged") = true;
            put(u"VisibleFragments", wanted);
            if (!Is(m, c, u"Engine.FracturedStaticMeshComponent") || Field<bool>(m, c, u"bUseSkinnedRendering"))
                return;
            std::vector<uint8_t> whole(wanted.size(), 1); // whether all that touch a piece are there
            if (std::ranges::find(wanted, 0) != wanted.end())
            {
                const MeshShape* const shape = ShapeOf(m, state, c);
                if (!shape || shape->pieces.size() < wanted.size())
                    throw ScriptError("more pieces than a mesh has");
                for (size_t i = 0; i < wanted.size(); i++)
                    for (const uint8_t next : shape->pieces[i].next)
                        if (next != 255 && !(next < wanted.size() ? wanted[next] : throw ScriptError("a piece beside one that is not known")))
                            whole[i] = 0;
            }
            put(u"FragmentNeighborsVisible", whole);
        }

        // 825B8840
        void BeforeAnyEnters(ScriptMachine& m, const EngineState& state, ScriptObject& c)
        {
            if (int32_t(ThereIn(m, c).size()) != PieceCount(ShapeOf(m, state, c)))
                ShowFirstPieces(m, state, c);
            if (Field<bool>(m, c, u"bUseDynamicIBWithHiddenFragments"))
                Field<bool>(m, c, u"bUseDynamicIndexBuffer") = std::ranges::find(ThereIn(m, c), 0) != ThereIn(m, c).end();
            Field<bool>(m, c, u"bVisibilityHasChanged") = false; // 825B5EF8; the rest is for the console's renderer
        }

        // 82628E78: a place for each piece
        std::span<Matrix> PlacesIn(ScriptMachine& m, ScriptObject& bones, int32_t count, bool anew)
        {
            ScriptArray& list = Field<ScriptArray>(m, bones, u"FragmentTransforms");
            if (anew)
                ResizeArray(ElementOf(m, bones, u"FragmentTransforms"), list, 0), ResizeArray(ElementOf(m, bones, u"FragmentTransforms"), list, count);
            return { reinterpret_cast<Matrix*>(list.data), size_t(list.count) };
        }

        // 825B8BD0. A setting of the platform that is always on (bAllowFracturedDamage) can forbid all of it.
        void ShowPieces(ScriptMachine& m, EngineState& state, ScriptObject& c, const std::vector<uint8_t>& wanted)
        {
            if (std::ranges::equal(ThereIn(m, c), wanted))
                return;
            const bool by_bones = Field<bool>(m, c, u"bUseSkinnedRendering");
            if (ScriptObject* const bones = by_bones ? m.Use(Field<ScriptObject*>(m, c, u"SkinnedComponent")) : nullptr)
                for (size_t i = 0; i < ThereIn(m, c).size(); i++)
                {
                    const std::span<const uint8_t> there = ThereIn(m, *bones);
                    if (i >= wanted.size() || i >= there.size())
                        throw ScriptError("the pieces of two meshes that are not the same");
                    if (ThereIn(m, c)[i] == wanted[i] || there[i] == wanted[i])
                        continue;
                    Field<bool>(m, *bones, u"bVisibilityHasChanged") = true;
                    bool& first = Field<bool>(m, *bones, u"bVisibilityReset");
                    if (first && !Field<bool>(m, *bones, u"bInitialVisibilityValue") && wanted[i])
                        Field<bool>(m, *bones, u"bBecameVisible") = true;
                    first = false;
                    MarkComponent(m, state, *bones, Change::Everything);
                }
            Show(m, state, c, wanted, false);
            if (!by_bones)
                MarkComponent(m, state, c, Change::Everything);
        }
    }

    bool CanShatter(const EngineState& state, const ScriptObject& mesh)
    {
        const auto found = state.meshes.find(&mesh);
        return found == state.meshes.end() ? throw NotWritten("the pieces of a mesh") : !found->second.pieces.empty();
    }

    std::span<const uint8_t> PiecesThere(ScriptMachine& m, ScriptObject& c)
    {
        return Is(m, c, u"Engine.FracturedBaseComponent") ? ThereIn(m, c) : std::span<const uint8_t>{};
    }

    void ShowFirstPieces(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        if (!Field<ScriptObject*>(m, c, u"StaticMesh"))
            return;
        Field<bool>(m, c, u"bVisibilityReset") = true;
        const bool there = Field<bool>(m, c, u"bInitialVisibilityValue");
        if (there && Field<bool>(m, c, u"bUseDynamicIBWithHiddenFragments"))
            Field<bool>(m, c, u"bUseDynamicIndexBuffer") = false;
        Show(m, state, c, std::vector<uint8_t>(size_t(PieceCount(ShapeOf(m, state, c))), there), true);
    }

    void PreparePieces(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        const MeshShape* const shape = ShapeOf(m, state, c);
        if (!shape)
            throw ScriptError("a mesh that cannot shatter where one is needed");
        if (!Is(m, c, u"Engine.FracturedSkinnedMeshComponent")) // 825B8F40
        {
            if (Field<bool>(m, c, u"bUseVisibleVertsForBounds"))
            {
                Corners all;
                const std::span<const uint8_t> there = ThereIn(m, c);
                for (size_t i = 0; there.size() == shape->pieces.size() && i < there.size(); i++)
                    if (there[i])
                    {
                        const Corners one = CornersOf(shape->pieces[i].bounds);
                        all.Add(one.low, one.high);
                    }
                const Members box = Inside(m, c, u"VisibleBox");
                box.Get<Vector>(u"Min") = all.low, box.Get<Vector>(u"Max") = all.high, box.Get<uint8_t>(u"IsValid") = all.any;
            }
            return BeforeAnyEnters(m, state, c);
        }

        // 825BB718
        const int32_t count = PieceCount(shape);
        if (Field<ScriptArray>(m, c, u"FragmentTransforms").count != count)
        {
            for (Matrix& at : PlacesIn(m, c, count, true))
                at = Matrix::FromRotationAndOrigin({}, {});
            Field<bool>(m, c, u"bFragmentTransformsChanged") = true;
        }
        for (size_t i = 0; i < ThereIn(m, c).size(); i++)
        {
            bool there = false;
            const ScriptArray& shown = Field<ScriptArray>(m, c, u"DependentComponents");
            for (int32_t k = 0; k < shown.count && !there; k++)
                there = At(shown, k) && IsThere(m, *m.Use(At(shown, k)), int32_t(i));
            ThereIn(m, c)[i] = there;
        }
        ScriptObject* statue = nullptr;
        if (ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner")))
        {
            const ScriptArray& parts = Field<ScriptArray>(m, *owner, u"Components");
            for (int32_t i = 0; i < parts.count && !statue; i++)
                statue = As(m, At(parts, i), u"Engine.FracturedStaticMeshComponent");
        }
        Field<bool>(m, c, u"bBecameVisible") = false;
        if (statue && Field<ScriptObject*>(m, *statue, u"StaticMesh") == Field<ScriptObject*>(m, c, u"StaticMesh"))
        {
            ScriptArray& materials = Field<ScriptArray>(m, c, u"Materials");
            ResizeArray(ElementOf(m, c, u"Materials"), materials, 0);
            for (int32_t i = 0; i < int32_t(shape->parts.size()); i++)
                Append(m, c, u"Materials", MaterialOfMesh(m, state, *statue, i));
        }
        Field<float>(m, c, u"CachedMaxDrawDistance") = Field<float>(m, c, u"LDMaxDrawDistance");
        BeforeAnyEnters(m, state, c);
        Field<bool>(m, c, u"bFragmentTransformsChanged") = false;
    }

    void MeasureHeights(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        constexpr float kFar = 1e13f; // 9999999827968
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
        if (!owner || Field<bool>(m, *owner, u"bMovable") || !Is(m, c, u"Engine.FracturedStaticMeshComponent"))
            return;
        float &high = Field<float>(m, c, u"FragmentBoundsMaxZ"), &low = Field<float>(m, c, u"FragmentBoundsMinZ");
        high = -kFar, low = kFar;
        const MeshShape* const shape = ShapeOf(m, state, c);
        for (int32_t i = 0; i < PieceCount(shape); i++)
            if (IsThere(m, c, i))
            {
                const Corners box = BoxOfPiece(m, shape, c, i);
                high = high - box.high.z >= 0.0f ? high : box.high.z;
                low = low - box.low.z >= 0.0f ? box.low.z : low;
            }
    }

    std::optional<MeshBounds> AroundPieces(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        const MeshShape* const shape = ShapeOf(m, state, c);
        if (!shape)
            return {};
        if (Is(m, c, u"Engine.FracturedSkinnedMeshComponent")) // 825BB3B8
        {
            Corners all;
            const std::span<const Matrix> places = PlacesIn(m, c, 0, false);
            for (size_t i = 0; i < ThereIn(m, c).size(); i++)
                if (ThereIn(m, c)[i])
                {
                    if (i >= places.size() || i >= shape->pieces.size())
                        throw ScriptError("a piece without its place");
                    if (const Corners one = Put(CornersOf(shape->pieces[i].bounds), places[i]); one.any)
                        all.Add(one.low, one.high);
                }
            return Around(all);
        }
        if (!Field<bool>(m, c, u"bUseVisibleVertsForBounds"))
            return {};
        const Members box = Inside(m, c, u"VisibleBox");
        MeshBounds r = Around(Put({ box.Get<Vector>(u"Min"), box.Get<Vector>(u"Max"), box.Get<uint8_t>(u"IsValid") != 0 }, Field<Matrix>(m, c, u"LocalToWorld")));
        const float by = Field<float>(m, c, u"BoundsScale");
        for (float* const v : { &r.box.extent.x, &r.box.extent.y, &r.box.extent.z, &r.radius })
            *v *= by;
        return r;
    }

    void MovePieces(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (Is(m, c, u"Engine.FracturedSkinnedMeshComponent"))
        {
            Field<bool>(m, c, u"bFragmentTransformsChanged") = false; // only the console's renderer hears of it
            return;
        }
        ScriptObject* const bones = Field<bool>(m, c, u"bUseSkinnedRendering") ? m.Use(Field<ScriptObject*>(m, c, u"SkinnedComponent")) : nullptr;
        for (size_t i = 0; bones && i < ThereIn(m, c).size(); i++)
            if (ThereIn(m, c)[i])
            {
                const int32_t count = int32_t(ThereIn(m, *bones).size());
                const std::span<Matrix> places = PlacesIn(m, *bones, count, count != Field<ScriptArray>(m, *bones, u"FragmentTransforms").count);
                if (i >= places.size())
                    throw ScriptError("a piece without its place");
                places[i] = Field<Matrix>(m, c, u"LocalToWorld");
                MarkComponent(m, state, *bones, Change::Place); // 824AC210
                Field<bool>(m, *bones, u"bFragmentTransformsChanged") = true;
            }
    }

    void PutFragmentBack(ScriptMachine& m, EngineState& state, ScriptObject& piece, bool to_stock)
    {
        if (Field<bool>(m, piece, u"bHasBeenRecycled"))
            return;
        Field<bool>(m, piece, u"bHasBeenRecycled") = true, Field<bool>(m, piece, u"bCompositeThatExplodesOnImpact") = false;
        if (!Field<bool>(m, piece, u"bHidden"))
        {
            Field<bool>(m, piece, u"bHidden") = Field<bool>(m, piece, u"bNetDirty") = true;
            MarkActor(m, state, piece, Change::Everything);
        }
        ScriptObject*& bones = Field<ScriptObject*>(m, piece, u"SkinnedComponent");
        if (ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, piece, u"FracturedStaticMeshComponent")))
        {
            if (bool& hidden = Field<bool>(m, *shape, u"HiddenGame"); !hidden)
                hidden = true, MarkComponent(m, state, *shape, Change::Everything); // 8244B990
            if (bones || Field<ScriptObject*>(m, *shape, u"StaticMesh")) // 825BB570, 825B8A68
                throw NotWritten("a piece of something that has shattered");
        }
        SetPhysics(m, state, piece, 0);
        SetCollision(m, state, piece, false, false, false);
        ClearTimer(m, piece, m.NameFrom(u"TryToCleanUp"));
        if (to_stock)
            if (ScriptObject* const stock = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"MyFractureManager")))
                m.Event(*stock, u"ReturnPartActor", &piece);
        bones = nullptr, Field<ScriptObject*>(m, piece, u"BaseFracturedMeshActor") = nullptr;
        const ScriptArray& components = Field<ScriptArray>(m, piece, u"Components");
        for (int32_t i = 0; i < components.count; i++)
            if (As(m, At(components, i), u"Engine.AudioComponent")) // 825BE1AC: all of them stop
                throw NotWritten("the sounds of something that has shattered");
        TakeTime(m, state, piece, true);
    }

    void MakeFragments(ScriptMachine& m, EngineState& state, ScriptObject& stock)
    {
        constexpr float kFar = 249036.796875f; // -32244:20444: where nobody comes
        constexpr float kShare = 1.0f;         // function 888: a setting of the platform, 837C0B08
        const int32_t count = int32_t(std::floor(kShare * float(Field<int32_t>(m, stock, u"FSMPartPoolSize"))));
        ScriptArray &all = Field<ScriptArray>(m, stock, u"PartPool"), &free = Field<ScriptArray>(m, stock, u"FreeParts");
        const ObjectVariable &one = ElementOf(m, stock, u"PartPool"), &other = ElementOf(m, stock, u"FreeParts");
        if (all.count != count)
            ResizeArray(one, all, 0), ResizeArray(one, all, count);
        ScriptObject* const cls = Persons::ClassObject(m, m.Program().Find(u"Engine.FracturedStaticMeshPart"));
        for (int32_t i = 0; i < all.count; i++)
        {
            if (At(all, i))
                continue;
            ScriptObject* const piece = MakeActor(m, state, cls, &stock, {}, { kFar, kFar, kFar }, {}, nullptr, false, nullptr);
            if (!piece)
                continue;
            Field<float>(m, *piece, u"LifeSpan") = 0.0f;
            PutFragmentBack(m, state, *piece, false);
            Field<int32_t>(m, *piece, u"PartPoolIndex") = i;
            reinterpret_cast<ScriptObject**>(all.data)[i] = piece;
            ResizeArray(other, free, free.count + 1);
            reinterpret_cast<int32_t*>(free.data)[free.count - 1] = i;
        }
    }

    // 825BD590: how much each piece of an actor's mesh bears
    void ResetPieceHealth(ScriptMachine& m, const EngineState& state, ScriptObject& actor)
    {
        ScriptArray& health = Field<ScriptArray>(m, actor, u"ChunkHealth");
        ResizeArray(ElementOf(m, actor, u"ChunkHealth"), health, 0);
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, actor, u"FracturedStaticMeshComponent"));
        if (!shape)
            throw ScriptError("something that breaks without a component"); // lwz r11,472(r31) / lwz r3,504(r11)
        const MeshShape* const pieces = ShapeOf(m, state, *shape);
        if (!pieces) // without a mesh that breaks, there are no pieces
            return;
        ResizeArray(ElementOf(m, actor, u"ChunkHealth"), health, PieceCount(pieces));
        for (int32_t i = 0; i < health.count; i++)
        {
            if (!IsThere(m, *shape, i))
                continue;
            float bears = Field<float>(m, actor, u"ChunkHealthScale");
            if (!pieces->health.all_alike) // as much as its largest side
            {
                const Corners box = BoxOfPiece(m, pieces, *shape, i);
                const float x = box.high.x - box.low.x, y = box.high.y - box.low.y, z = box.high.z - box.low.z;
                const auto more = [](float a, float b) { return a - b >= 0.0f ? a : b; };
                bears = more(more(y * x, z * x), z * y) * bears * pieces->health.by_size * 0x1.0624dep-10f; // 0.001
            }
            const float least = pieces->health.least, most = pieces->health.most;
            reinterpret_cast<int32_t*>(health.data)[i] = int32_t(bears < least ? least : bears < most ? bears : most);
        }
    }

    void RegisterFragments(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.FracturedStaticMeshActor.ResetVisibility", [&state](NativeCall& call) { // 825AA490, function 900: 825BCD80
            ScriptMachine& m = call.machine;
            if (Is(m, *call.self, u"Engine.FracturedStaticMeshPart")) // bl 0x825cb8c0 / cmplwi cr6,r3,0 / bne: a single piece shows what it was made for
                return;
            ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *call.self, u"FracturedStaticMeshComponent"));
            if (!shape)
                throw ScriptError("something that breaks without a component");
            ShowPieces(m, state, *shape, std::vector<uint8_t>(size_t(PieceCount(ShapeOf(m, state, *shape))), Field<bool>(m, *shape, u"bInitialVisibilityValue")));
        });
        machine.Register(u"Engine.FracturedStaticMeshActor.ResetHealth", [&state](NativeCall& call) { ResetPieceHealth(call.machine, state, *call.self); }); // 825699F8
        machine.Register(u"Engine.FractureManager.CreateFSMParts", [&state](NativeCall& call) { MakeFragments(call.machine, state, *call.self); });                                // 825AA4B0
        machine.Register(u"Engine.FracturedStaticMeshPart.RecyclePart", [&state](NativeCall& call) { PutFragmentBack(call.machine, state, *call.self, call.Get<bool>(0)); }); // 82569E70
    }
}
