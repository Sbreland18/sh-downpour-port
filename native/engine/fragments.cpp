#include "fragments.h"

#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "level_steps.h"
#include "light_environments.h"
#include "scalar_math.h"
#include "marks.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "sorting.h"
#include "sounds.h"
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
        Field<float>(m, c, u"CachedMaxDrawDistance") = Field<float>(m, c, u"CullDistance");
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

    namespace
    {
        // 825BB570: a component no longer shows its pieces by the bones that all of them share. The last one that leaves takes the mesh away.
        void LeaveShared(ScriptMachine& m, EngineState& state, ScriptObject& bones, ScriptObject& c)
        {
            ScriptArray& all = Field<ScriptArray>(m, bones, u"DependentComponents");
            int32_t at = 0;
            while (at < all.count && At(all, at) != &c)
                at++;
            if (at == all.count)
                throw ScriptError("a piece that its mesh does not know"); // it would write in front of the list
            RemoveSwapping(ElementOf(m, bones, u"DependentComponents"), all, at);
            Field<bool>(m, bones, u"bVisibilityHasChanged") = true;
            if (all.count == 0)
            {
                if (ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, bones, u"Owner")); owner && !Field<bool>(m, *owner, u"bBreakChunksOnActorTouch"))
                    TakeTime(m, state, *owner, true);
                if (ScriptObject* const lights = m.Use(Field<ScriptObject*>(m, bones, u"LightEnvironment")))
                    SwitchLight(m, state, *lights, false);
                ChangeStaticMesh(m, state, bones, nullptr);
                ResizeArray(ElementOf(m, bones, u"FragmentTransforms"), Field<ScriptArray>(m, bones, u"FragmentTransforms"), 0);
                ResizeArray(ElementOf(m, bones, u"VisibleFragments"), Field<ScriptArray>(m, bones, u"VisibleFragments"), 0);
                Field<bool>(m, bones, u"bFragmentTransformsChanged") = true;
            }
            MarkComponent(m, state, bones, Change::Everything);
        }

        // ---- Pieces that break off ----

        void ResetPieceHealth(ScriptMachine& m, const EngineState& state, ScriptObject& actor);

        constexpr uint8_t kRigidBody = 10;

        const MeshPiece* PieceOf(const MeshShape* shape, int32_t piece) { return shape && piece >= 0 && piece < PieceCount(shape) ? &shape->pieces[size_t(piece)] : nullptr; }

        // 825BA4E8: those at the upper or the lower edge hold all others, for a mesh that has it so
        bool AtEdge(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, int32_t piece)
        {
            const Corners box = BoxOfPiece(m, shape, c, piece);
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
            if (!owner || Field<bool>(m, *owner, u"bMovable"))
                return false;
            const float near = Field<float>(m, c, u"TopBottomFragmentDistThreshold");
            return (Field<bool>(m, c, u"bTopFragmentsRootNonDestroyable") && Field<float>(m, c, u"FragmentBoundsMaxZ") - box.high.z < near) ||
                   (Field<bool>(m, c, u"bBottomFragmentsRootNonDestroyable") && box.low.z - Field<float>(m, c, u"FragmentBoundsMinZ") < near);
        }
        bool ByEdges(ScriptMachine& m, ScriptObject& c) { return Field<bool>(m, c, u"bTopFragmentsRootNonDestroyable") || Field<bool>(m, c, u"bBottomFragmentsRootNonDestroyable"); }
        bool Holds(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, int32_t piece) // 825BA010
        {
            if (!shape)
                return false;
            if (ByEdges(m, c))
                return AtEdge(m, shape, c, piece);
            const MeshPiece* const one = PieceOf(shape, piece);
            return one && one->holds;
        }
        bool CanGo(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, int32_t piece) // 825B9F68
        {
            if (!shape)
                return false;
            if (ByEdges(m, c))
                return !AtEdge(m, shape, c, piece);
            const MeshPiece* const one = PieceOf(shape, piece);
            return one && one->can_go;
        }
        bool NeverFlies(const MeshShape* shape, int32_t piece) // 825BA0B0
        {
            const MeshPiece* const one = PieceOf(shape, piece);
            return one && one->never_flies;
        }

        Vector Normal(const Vector& v, float square)
        {
            if (square == 1.0f)
                return v;
            if (square < 1e-8f)
                return {};
            const float by = float(1.0 / std::sqrt(double(square)));
            return { by * v.x, by * v.y, by * v.z };
        }
        // 825BA1E8: the way out of the mesh where a piece is, in the world
        Vector Outwards(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, int32_t piece)
        {
            if (!shape)
                return {};
            const MeshPiece* const one = PieceOf(shape, piece);
            const Vector v = one ? one->outward : Vector{};
            const auto& a = Field<Matrix>(m, c, u"LocalToWorld").m;
            const float by[3][3] = { // 823D2450
                { MulSub(a[1][1], a[2][2], a[1][2] * a[2][1]), MulSub(a[2][0], a[1][2], a[1][0] * a[2][2]), MulSub(a[1][0], a[2][1], a[2][0] * a[1][1]) },
                { MulSub(a[0][2], a[2][1], a[0][1] * a[2][2]), MulSub(a[0][0], a[2][2], a[0][2] * a[2][0]), MulSub(a[0][1], a[2][0], a[0][0] * a[2][1]) },
                { MulSub(a[0][1], a[1][2], a[0][2] * a[1][1]), MulSub(a[0][2], a[1][0], a[0][0] * a[1][2]), MulSub(a[0][0], a[1][1], a[0][1] * a[1][0]) },
            };
            Vector r{ MulAdd(by[0][0], v.x, MulAdd(by[2][0], v.z, by[1][0] * v.y)), MulAdd(by[1][1], v.y, MulAdd(by[0][1], v.x, by[2][1] * v.z)), MulAdd(by[1][2], v.y, MulAdd(by[0][2], v.x, by[2][2] * v.z)) };
            if (Field<float>(m, c, u"LocalToWorldDeterminant") < 0.0f)
                r = { -r.x, -r.y, -r.z };
            return Normal(r, MulAdd(r.x, r.x, MulAdd(r.z, r.z, r.y * r.y)));
        }

        // 825BA6B8, 825BA5A8: those that are there without `gone`, each with all that hold on to it by more than `least`
        struct Group
        {
            std::vector<int32_t> pieces;
            bool held = false;
        };
        std::vector<Group> GroupsOf(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, std::span<const int32_t> gone, float least)
        {
            std::vector<Group> r;
            if (!shape)
                return r;
            const std::span<const uint8_t> now = ThereIn(m, c);
            std::vector<uint8_t> there(now.begin(), now.end()), seen(shape->pieces.size());
            for (const int32_t one : gone)
                if (one >= 0 && size_t(one) < there.size())
                    there[size_t(one)] = 0;
            const auto is_there = [&](size_t i) { return i < there.size() ? there[i] != 0 : throw ScriptError("the pieces of a mesh that were not counted"); };
            struct Step
            {
                size_t piece, next;
            };
            for (size_t first = 0; first < seen.size(); first++)
            {
                if (!is_there(first) || seen[first])
                    continue;
                Group& group = r.emplace_back();
                std::vector<Step> way;
                const auto enter = [&](size_t i) {
                    if (!is_there(i) || seen[i])
                        return;
                    group.pieces.push_back(int32_t(i));
                    seen[i] = 1;
                    group.held = Holds(m, shape, c, int32_t(i)) || group.held;
                    way.push_back({ i, 0 });
                };
                for (enter(first); !way.empty();)
                {
                    const MeshPiece& piece = shape->pieces[way.back().piece];
                    const size_t i = way.back().next++;
                    if (i >= piece.next.size())
                        way.pop_back();
                    else if (piece.next[i] != 255 && !((i < piece.contact.size() ? piece.contact[i] : throw ScriptError("a piece that touches another without a measure")) < least))
                        enter(piece.next[i]);
                }
            }
            return r;
        }

        // 825BA940: those that are not there beside others that are, or that `also` are; the one that touches them most comes first
        std::vector<int32_t> HolesBeside(ScriptMachine& m, const MeshShape* shape, ScriptObject& c, std::span<const int32_t> also)
        {
            if (!shape)
                return {};
            std::vector<uint8_t> there(ThereIn(m, c).begin(), ThereIn(m, c).end());
            for (const int32_t one : also)
                if (one >= 0 && size_t(one) < there.size())
                    there[size_t(one)] = 1;
            std::vector<std::pair<int32_t, float>> by;
            for (size_t i = 0; i < there.size(); i++)
            {
                float touches = 0.0f;
                if (const MeshPiece* const piece = there[i] ? nullptr : PieceOf(shape, int32_t(i)))
                    for (size_t k = 0; k < piece->next.size() && k < piece->contact.size(); k++)
                        if (const uint8_t other = piece->next[k]; other != 255 && other < there.size() && there[other])
                            touches = piece->contact[k] + touches;
                by.emplace_back(int32_t(i), touches);
            }
            SortAsEngine(by, [](const auto& a, const auto& b) { return int32_t(std::ceil(a.second - b.second)); }); // 825CB678
            std::vector<int32_t> r;
            for (const auto& [piece, touches] : by)
                if (touches > 0.0f)
                    r.push_back(piece);
            return r;
        }

        // 8276AD50: what the world has set for all such meshes, or the level that is always there beside it
        ScriptObject& RulesOf(ScriptMachine& m, EngineState& state, ScriptObject& world)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, world, u"StreamingLevels");
            ScriptObject* const first = parts.count > 0 ? m.Use(At(parts, 0)) : nullptr;
            ScriptObject* const level = first ? m.Use(Field<ScriptObject*>(m, *first, u"LoadedLevel")) : nullptr;
            if (!level || !Is(m, *first, u"Engine.LevelStreamingPersistent"))
                return world;
            const Level* const known = FindLevel(state, level);
            ScriptObject* const own = known && !known->actors.empty() ? As(m, known->actors[0], u"Engine.WorldInfo") : nullptr; // 82604A78
            return own ? *own : throw ScriptError("a level that is always there, without what is known about it");
        }
        bool MayMakeMore(ScriptMachine& m, EngineState& state, ScriptObject& world) { return Field<int32_t>(m, world, u"NumFacturedChunksSpawnedThisFrame") <= Field<int32_t>(m, RulesOf(m, state, world), u"MaxNumFacturedChunksToSpawnInAFrame"); }

        float Chance(ScriptMachine& m) { return float(m.random.Next()) * 0x1.0002p-15f; } // 8230EFF8
        int32_t AnyOf(ScriptMachine& m, int32_t count) { return int32_t(float(m.random.Next()) * float(count) * 0x1.0p-15f); } // 82343E20
        Vector AnyWay(ScriptMachine& m) // 82343920
        {
            const auto next = [&] { return MulSub(float(m.random.Next()), 0x1.0002p-14f, 1.0f); };
            for (;;)
            {
                const float x = next(), y = next(), z = next();
                if (const float square = MulAdd(x, x, MulAdd(z, z, y * y)); !(square > 1.0f))
                {
                    const float by = float(1.0 / std::sqrt(double(square)));
                    return { by * x, by * y, by * z };
                }
            }
        }
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }

        // 82799178: the solid bodies of two components do not meet, or meet again
        void IgnoreEachOther(ScriptMachine& m, EngineState& state, ScriptObject& a, ScriptObject* b, bool ignore)
        {
            const SolidWorld::Id one = b && b != &a ? BodyOf(m, state, Field<ScriptObject*>(m, a, u"BodyInstance")) : 0, other = one ? BodyOf(m, state, Field<ScriptObject*>(m, *m.Use(b), u"BodyInstance")) : 0;
            if (one && other)
                state.solid->world.IgnoreBodies(one, other, ignore);
        }
        void IgnorePieces(ScriptMachine& m, EngineState& state, ScriptObject& c) // rlwinm r10,r11,0,15,13 / stw r10,328(r3), and function 552
        {
            Inside(m, c, u"RBCollideWithChannels").Get<bool>(u"FracturedMeshPart") = false;
            RenewBodyKind(m, state, c);
        }

        // 825B44C0: what flies about where a piece was
        void ShowBurst(ScriptMachine& m, ScriptObject& stock, ScriptObject* effect, const Corners& box, const Vector& way, float scale)
        {
            const ScriptFunction* const f = m.FindFunction(stock, m.NameFrom(u"SpawnChunkDestroyEffect"));
            if (!f || f->parameters.size() < 4)
                throw ScriptError("a stock of pieces without its effects");
            m.Event(stock, *f, [&](std::byte* block) {
                const auto at = [&](size_t i) { return block + f->parameters[i]->offset; };
                *reinterpret_cast<ScriptObject**>(at(0)) = effect;
                const Members around(m, *f->parameters[1]->structure, at(1));
                around.Get<Vector>(u"Min") = box.low, around.Get<Vector>(u"Max") = box.high, around.Get<uint8_t>(u"IsValid") = box.any;
                *reinterpret_cast<Vector*>(at(2)) = way, *reinterpret_cast<float*>(at(3)) = scale;
            });
        }
        ScriptObject* StockOf(ScriptMachine& m, ScriptObject& world) { return m.Use(Field<ScriptObject*>(m, world, u"MyFractureManager")); }

        struct Flight
        {
            Vector velocity, spin;
            float scale = 1.0f;
            bool blast = false;
        };
        // 825BCE28: an actor for a few pieces that fly together. Null if there is none
        ScriptObject* LetFly(ScriptMachine& m, EngineState& state, ScriptObject& actor, const std::vector<int32_t>& pieces, const Flight& how)
        {
            ScriptObject *const c = m.Use(Field<ScriptObject*>(m, actor, u"FracturedStaticMeshComponent")), *const bones = m.Use(Field<ScriptObject*>(m, actor, u"SkinnedComponent"));
            const MeshShape* const shape = c && bones ? ShapeOf(m, state, *c) : nullptr;
            if (!shape || std::ranges::any_of(pieces, [&](int32_t one) { return !PieceOf(shape, one); }))
                return nullptr;
            ScriptObject* const mesh = Field<ScriptObject*>(m, *c, u"StaticMesh");
            ScriptObject* const own_world = m.Use(Field<ScriptObject*>(m, actor, u"WorldInfo"));
            ScriptObject* const stock = own_world ? StockOf(m, *own_world) : nullptr;
            if (!stock)
                return nullptr;
            ScriptObject& world = *WorldInfo(state);
            ScriptObject& rules = RulesOf(m, state, world);
            float scale = how.scale;
            Vector middle;
            if (pieces.size() == 1)
            {
                const MeshBounds box = Around(BoxOfPiece(m, shape, *c, pieces[0]));
                middle = box.box.centre;
                const bool limited = Field<bool>(m, rules, how.blast ? u"bLimitExplosionChunkSize" : u"bLimitDamageChunkSize");
                const float wanted = Field<float>(m, rules, how.blast ? u"MaxExplosionChunkSize" : u"MaxDamageChunkSize"), most = wanted - 1.0f >= 0.0f ? wanted : 1.0f;
                const Vector& e = box.box.extent;
                const float wide = e.x - e.y >= 0.0f ? e.x : e.y, largest = wide - e.z >= 0.0f ? wide : e.z;
                if (limited && largest > most)
                    scale = most / largest * scale;
            }
            const Vector from = Field<Vector>(m, actor, u"Location");
            const float off = 1.0f - scale;
            const Vector place{ (middle.x - from.x) * off + from.x, (middle.y - from.y) * off + from.y, (middle.z - from.z) * off + from.z };
            ScriptObject* part = nullptr;
            const ScriptFunction* const spawn = m.FindFunction(*stock, m.NameFrom(u"SpawnPartActor"));
            if (!spawn || spawn->parameters.size() < 3 || !spawn->result)
                throw ScriptError("a stock of pieces that gives none");
            m.Event(*stock, *spawn, [&](std::byte* block) {
                *reinterpret_cast<ScriptObject**>(block + spawn->parameters[0]->offset) = &actor;
                *reinterpret_cast<Vector*>(block + spawn->parameters[1]->offset) = place;
                *reinterpret_cast<Rotator*>(block + spawn->parameters[2]->offset) = Field<Rotator>(m, actor, u"Rotation");
            }, {}, reinterpret_cast<std::byte*>(&part));
            if (!(part = m.Use(part)))
                return nullptr;
            Field<int32_t>(m, world, u"NumFacturedChunksSpawnedThisFrame")++;
            if (ScriptObject* const lights = m.Use(Field<ScriptObject*>(m, *bones, u"LightEnvironment")))
                SwitchLight(m, state, *lights, true);
            ScriptObject* const seen = m.Use(Field<ScriptObject*>(m, *part, u"FracturedStaticMeshComponent"));
            if (!seen)
                throw ScriptError("a piece without a component");
            Field<ScriptObject*>(m, *part, u"SkinnedComponent") = Field<ScriptObject*>(m, *seen, u"SkinnedComponent") = bones;
            if (Is(m, actor, u"Engine.FracturedStaticMeshPart"))
                Field<ScriptObject*>(m, *part, u"BaseFracturedMeshActor") = Field<ScriptObject*>(m, actor, u"BaseFracturedMeshActor");
            else
                Field<ScriptObject*>(m, *part, u"BaseFracturedMeshActor") = &actor, TakeTime(m, state, actor, false);
            ChangeStaticMesh(m, state, *bones, mesh);
            Append(m, *bones, u"DependentComponents", seen);
            MarkComponent(m, state, *bones, Change::Everything);
            EndBody(m, state, *seen);
            Field<bool>(m, *seen, u"bDisableAllRigidBody") = true;
            SetPhysics(m, state, *part, kRigidBody);
            const Vector& wide = Field<Vector>(m, actor, u"DrawScale3D");
            const float whole = Field<float>(m, actor, u"DrawScale");
            if (const Vector to{ wide.x * whole * scale, wide.y * whole * scale, wide.z * whole * scale }; Field<Vector>(m, *part, u"DrawScale3D") != to)
                Field<Vector>(m, *part, u"DrawScale3D") = to, MarkActor(m, state, *part, Change::Place); // 824A6868
            ChangeStaticMesh(m, state, *seen, mesh);
            Field<bool>(m, *seen, u"bDisableAllRigidBody") = false;
            CopyValue(VariableOf(m, *seen->type, u"Materials"), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, *seen, u"Materials")), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, *c, u"Materials")));
            Field<ScriptObject*>(m, *seen, u"PhysMaterialOverride") = Field<ScriptObject*>(m, *c, u"PhysMaterialOverride");
            const Members to = Inside(m, *part, u"PartImpactEffect");
            CopyValues(to.Type(), to.Data(), Inside(m, actor, u"PartImpactEffect").Data());
            for (const char16_t* const sound : { u"ExplosionFractureSound", u"SingleChunkFractureSound" })
                Field<ScriptObject*>(m, *part, sound) = Field<ScriptObject*>(m, actor, sound);
            MarkComponent(m, state, *seen, Change::Everything);
            if (shape->flying.own_material && shape->flying.outside >= 0)
                PaintMesh(m, state, *seen, shape->flying.outside, shape->flying.own_material);
            std::vector<uint8_t> there(shape->pieces.size());
            for (const int32_t one : pieces)
                there[size_t(one)] = 1;
            ShowPieces(m, state, *seen, there);
            PlaceComponent(m, state, *seen, ActorToWorld(m, *part));
            MakeBody(m, state, *seen, false);
            if (pieces.size() == 1)
            {
                if (Inside(m, actor, u"PartImpactEffect").Get<ScriptObject*>(u"Sound"))
                    Field<bool>(m, *seen, u"bNotifyRigidBodyCollision") = true;
                else
                    Field<bool>(m, actor, u"bHasShownMissingSoundWarning") = true;
                if (ScriptObject* const sound = Field<ScriptObject*>(m, actor, u"SingleChunkFractureSound"); sound && !how.blast)
                    PlayFor(m, state, actor, sound, middle, true, true);
            }
            WakeBodies(m, state, *seen);
            SetSpeed(m, state, *seen, how.velocity, false);
            SetSpin(m, state, *seen, how.spin, false);
            if (Field<bool>(m, actor, u"bBreakChunksOnActorTouch") && pieces.size() > 1)
                Field<bool>(m, *part, u"bBreakChunksOnActorTouch") = true;
            ResetPieceHealth(m, state, *part);
            return part;
        }

        // 825BBFE0: what nothing holds any more falls. `parts` have just flown off and do not meet it
        void DropLoose(ScriptMachine& m, EngineState& state, ScriptObject& actor, std::vector<uint8_t>& there, std::span<const int32_t> gone, const Vector& way, std::span<ScriptObject* const> parts, bool fly)
        {
            ScriptObject* const c = m.Use(Field<ScriptObject*>(m, actor, u"FracturedStaticMeshComponent"));
            const MeshShape* const shape = c ? ShapeOf(m, state, *c) : nullptr;
            if (!shape)
                throw ScriptError("something that breaks without its mesh"); // lfs f1,464(r23)
            const FlyingPieces& rule = shape->flying;
            ScriptObject& world = *WorldInfo(state);
            const std::vector<Group> groups = GroupsOf(m, shape, *c, gone, rule.least_contact);
            for (size_t i = 0; i < groups.size(); i++)
            {
                const Group& group = groups[i];
                if (group.held && (Field<uint8_t>(m, actor, u"Physics") != kRigidBody || i == 0))
                    continue;
                if (fly)
                {
                    Flight how;
                    how.spin = Times(Times(Times(AnyWay(m), 0.25f), rule.spin), 0.5f);
                    how.scale = MulAdd(rule.sizes[1] - rule.sizes[0], Chance(m), rule.sizes[0]);
                    if (!MayMakeMore(m, state, world))
                        return;
                    const Vector& now = Field<Vector>(m, actor, u"Velocity");
                    how.velocity = { way.x * rule.speed + now.x, way.y * rule.speed + now.y, way.z * rule.speed + now.z };
                    ScriptObject* const part = LetFly(m, state, actor, group.pieces, how);
                    if (!part)
                        continue;
                    ScriptObject& seen = *m.Use(Field<ScriptObject*>(m, *part, u"FracturedStaticMeshComponent"));
                    for (ScriptObject* const other : parts)
                        IgnoreEachOther(m, state, seen, Field<ScriptObject*>(m, other ? *m.Use(other) : throw ScriptError("a part that is not there"), u"FracturedStaticMeshComponent"), true);
                    IgnoreEachOther(m, state, seen, c, true);
                    const bool bursts = rule.groups_burst && group.pieces.size() > 1, sounds = Inside(m, *part, u"PartImpactEffect").Get<ScriptObject*>(u"Sound") && group.pieces.size() == 1;
                    if (bursts && !sounds)
                        Field<bool>(m, *part, u"bCompositeThatExplodesOnImpact") = true;
                    Field<bool>(m, seen, u"bNotifyRigidBodyCollision") = bursts || sounds;
                }
                for (const int32_t piece : group.pieces)
                    there.at(size_t(piece)) = 0;
            }
        }

        // 825BC310: those that were too many in an earlier frame. Whether none is left
        bool LetWaitingFly(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            ScriptArray& waiting = Field<ScriptArray>(m, actor, u"DeferredPartsToSpawn");
            int32_t done = 0;
            for (; done < waiting.count && done < Field<int32_t>(m, actor, u"MaxPartsToSpawnAtOnce") && MayMakeMore(m, state, *WorldInfo(state)); done++)
            {
                const Members one = InList(m, actor, u"DeferredPartsToSpawn", waiting, done);
                const Flight how{ one.Get<Vector>(u"InitialVel"), one.Get<Vector>(u"InitialAngVel"), one.Get<float>(u"RelativeScale"), one.Get<bool>(u"bExplosion") };
                ScriptObject* const part = LetFly(m, state, actor, { one.Get<int32_t>(u"ChunkIndex") }, how);
                if (!part)
                    continue;
                ScriptObject& seen = *m.Use(Field<ScriptObject*>(m, *part, u"FracturedStaticMeshComponent"));
                IgnoreEachOther(m, state, seen, Field<ScriptObject*>(m, actor, u"FracturedStaticMeshComponent"), true);
                IgnorePieces(m, state, seen);
            }
            const ObjectVariable& element = ElementOf(m, actor, u"DeferredPartsToSpawn");
            for (int32_t i = 0; i < done; i++) // the last ones take the places of the first: bl 0x82fe97a0
                if (const int32_t last = std::max(waiting.count - done, done) + i; last < waiting.count)
                    CopyValue(element, waiting.data + size_t(i) * element.element_size, waiting.data + size_t(last) * element.element_size);
            ResizeArray(element, waiting, waiting.count - done);
            return waiting.count == 0;
        }

        // 825BB220: a body of what is there now, as fast as the last one
        void RenewBody(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            Vector spin;
            if (ScriptObject* const instance = Field<ScriptObject*>(m, c, u"BodyInstance"))
            {
                if (const SolidWorld::Id id = BodyOf(m, state, instance); id && !state.solid->world.IsStill(id))
                    spin = state.solid->world.SpinOf(id); // 8277B768
                EndBody(m, state, c);
            }
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
            MakeBody(m, state, c, !owner || Field<uint8_t>(m, *owner, u"Physics") != kRigidBody);
            SetSpin(m, state, c, spin, false);
            WakeBodies(m, state, c);
        }

        // 825BC4D8: everything nearer than that flies off
        void BreakAround(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& from, float radius, float strength, bool fly)
        {
            ScriptObject* const c = m.Use(Field<ScriptObject*>(m, actor, u"FracturedStaticMeshComponent"));
            const MeshShape* const shape = c ? ShapeOf(m, state, *c) : nullptr;
            if (!shape)
                throw ScriptError("something that breaks without its mesh"); // lwz r4,472(r25)
            const FlyingPieces& rule = shape->flying;
            ScriptObject& world = *WorldInfo(state);
            std::vector<uint8_t> there(ThereIn(m, *c).begin(), ThereIn(m, *c).end());
            if (rule.broken_material && size_t(std::ranges::count_if(there, [](uint8_t one) { return one != 0; })) == there.size()) // function 704
                m.Event(actor, u"SetLoseChunkReplacementMaterial");
            ScriptObject& rules = RulesOf(m, state, world);
            const float by_world = Field<float>(m, rules, u"FractureExplosionVelScale");
            std::vector<int32_t> gone;
            std::vector<ScriptObject*> parts;
            bool wait = false;
            for (int32_t i = 0; i < int32_t(there.size()); i++)
            {
                if (!there[size_t(i)] || i == shape->core || !CanGo(m, shape, *c, i))
                    continue;
                const Corners box = BoxOfPiece(m, shape, *c, i);
                const Vector way{ (box.low.x + box.high.x) * 0.5f - from.x, (box.high.y + box.low.y) * 0.5f - from.y, (box.high.z + box.low.z) * 0.5f - from.z };
                const float far = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)));
                if (far >= radius)
                    continue;
                there[size_t(i)] = 0;
                gone.push_back(i);
                // Function 896 of the stock, 825BEAE0: a setting of the platform, 1
                const float chance = Field<bool>(m, rules, u"bEnableChanceOfPhysicsChunkOverride") ? Field<float>(m, rules, u"ChanceOfPhysicsChunkOverride") : rule.blast_chance;
                if (!fly || !rule.fly || Chance(m) >= chance || NeverFlies(shape, i))
                    continue;
                const float near = float(1.0 - double(far / radius));
                Flight how;
                how.blast = true;
                if (shape->core != -1)
                {
                    Vector out = Outwards(m, shape, *c, i);
                    const float flat = MulAdd(out.y, out.y, out.x * out.x);
                    out.z = (out.z >= 0.0f ? out.z : 0.0f) / rule.flat;
                    out = Normal(out, MulAdd(out.z, out.z, flat));
                    how.velocity = Times(out, rule.blast_speed * by_world * near * strength);
                }
                else
                {
                    const float by = 1.0f / far;
                    how.velocity = Times(Times(Times(Times(Times(way, by), strength), near), rule.blast_speed), by_world);
                }
                how.scale = MulAdd(Chance(m), rule.blast_sizes[1] - rule.blast_sizes[0], rule.blast_sizes[0]);
                how.spin = Times(AnyWay(m), rule.spin);
                if (int32_t(parts.size()) < Field<int32_t>(m, actor, u"MaxPartsToSpawnAtOnce") && MayMakeMore(m, state, world))
                {
                    ScriptObject* const part = LetFly(m, state, actor, { i }, how);
                    if (!part)
                        continue;
                    ScriptObject& seen = *m.Use(Field<ScriptObject*>(m, *part, u"FracturedStaticMeshComponent"));
                    IgnoreEachOther(m, state, seen, c, true);
                    IgnorePieces(m, state, seen);
                    parts.push_back(part);
                }
                else
                {
                    ScriptArray& waiting = Field<ScriptArray>(m, actor, u"DeferredPartsToSpawn");
                    ResizeArray(ElementOf(m, actor, u"DeferredPartsToSpawn"), waiting, waiting.count + 1);
                    const Members one = InList(m, actor, u"DeferredPartsToSpawn", waiting, waiting.count - 1);
                    one.Get<int32_t>(u"ChunkIndex") = i, one.Get<Vector>(u"InitialVel") = how.velocity, one.Get<Vector>(u"InitialAngVel") = how.spin;
                    one.Get<float>(u"RelativeScale") = how.scale, one.Get<bool>(u"bExplosion") = true;
                    wait = true;
                }
                ScriptObject* const stock = StockOf(m, world);
                if (!stock || !Field<bool>(m, *stock, u"bEnableSpawnChunkEffectForRadialDamage"))
                    continue;
                const ScriptArray& own = Field<ScriptArray>(m, actor, u"OverrideFragmentDestroyEffects");
                ScriptObject* const effect = own.count > 0 ? At(own, AnyOf(m, own.count)) : !rule.effects.empty() ? rule.effects.at(size_t(AnyOf(m, int32_t(rule.effects.size())))) : nullptr;
                if (effect)
                    ShowBurst(m, *stock, effect, box, how.velocity, rule.effect_scale);
            }
            if (ScriptObject* const stock = wait ? StockOf(m, world) : nullptr)
                Append(m, *stock, u"ActorsWithDeferredPartsToSpawn", &actor);
            if (shape->core == -1)
            {
                const Vector middle = Inside(m, *c, u"Bounds").Get<Vector>(u"Origin"), way{ middle.x - from.x, middle.y - from.y, middle.z - from.z };
                DropLoose(m, state, actor, there, gone, Normal(way, MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y))), parts, fly);
            }
            ShowPieces(m, state, *c, there);
            if (ScriptObject* const sound = Field<ScriptObject*>(m, actor, u"ExplosionFractureSound"); sound && gone.size() > 3)
                PlayFor(m, state, actor, sound, from, true, true);
            if (Field<uint8_t>(m, actor, u"Physics") == kRigidBody)
                RenewBody(m, state, *c);
        }

        // ---- The stock ----

        // 825BDE78: a piece may begin to fly
        void BeginFragment(ScriptMachine& m, EngineState& state, ScriptObject& part)
        {
            TakeTime(m, state, part, false);
            Field<bool>(m, part, u"bHasBeenRecycled") = false;
            if (bool& hidden = Field<bool>(m, part, u"bHidden"); hidden)
                hidden = false, Field<bool>(m, part, u"bNetDirty") = true, MarkActor(m, state, part, Change::Everything);
            ScriptObject* const c = m.Use(Field<ScriptObject*>(m, part, u"FracturedStaticMeshComponent"));
            if (!c)
                throw ScriptError("a piece without a component"); // lwz r3,472(r31) / lwz r11,0(r3)
            if (bool& hidden = Field<bool>(m, *c, u"HiddenGame"); hidden)
                hidden = false, MarkComponent(m, state, *c, Change::Everything);
            SetPhysics(m, state, part, kRigidBody);
            SetCollision(m, state, part, true, false, false);
            Field<float>(m, part, u"CurrentVibrationLevel") = 0.0f;
        }

        // 825BED58: one that nobody uses, or else the oldest, and rather one whose thing nobody has seen for a second
        ScriptObject* TakeFragment(ScriptMachine& m, EngineState& state, ScriptObject& stock, const ScriptObject* parent, const Vector& place, const Rotator& turned)
        {
            const int32_t size = Field<int32_t>(m, stock, u"FSMPartPoolSize"); // times function 888, a setting of the platform that is 1
            if (size == 0)
                return nullptr;
            const ScriptArray& all = Field<ScriptArray>(m, stock, u"PartPool");
            ScriptArray& free = Field<ScriptArray>(m, stock, u"FreeParts");
            if (all.count < size)
                MakeFragments(m, state, stock);
            const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
            const auto one_of = [&](int32_t i) {
                if (!At(all, i))
                    MakeFragments(m, state, stock);
                return m.Use(At(all, i));
            };
            ScriptObject* part = nullptr;
            if (free.count > 0)
            {
                const int32_t i = reinterpret_cast<const int32_t*>(free.data)[free.count - 1];
                ResizeArray(ElementOf(m, stock, u"FreeParts"), free, free.count - 1);
                part = i >= 0 && i < all.count ? one_of(i) : throw ScriptError("a free piece that the stock does not have");
            }
            if (!part)
            {
                ScriptObject* seen = nullptr;
                float longest = 0.0f, longest_seen = 0.0f;
                for (int32_t i = 0; i < all.count; i++)
                {
                    ScriptObject* const one = one_of(i);
                    if (!one || one == parent || double(Field<float>(m, *one, u"LastSpawnTime")) + 0.2 > double(now))
                        continue;
                    const float age = now - Field<float>(m, *one, u"LastSpawnTime");
                    ScriptObject* const of = m.Use(Field<ScriptObject*>(m, *one, u"BaseFracturedMeshActor"));
                    ScriptObject* const bones = of ? m.Use(Field<ScriptObject*>(m, *of, u"SkinnedComponent")) : nullptr;
                    if (bones && now - Field<float>(m, *bones, u"LastRenderTime") > 1.0f)
                    {
                        if (age > longest)
                            part = one, longest = age;
                    }
                    else if (age > longest_seen)
                        seen = one, longest_seen = age;
                }
                if (!part && !(part = seen))
                    return nullptr;
            }
            if (!Field<bool>(m, *part, u"bHasBeenRecycled"))
                PutFragmentBack(m, state, *part, false);
            PlaceActor(m, state, *part, place);
            Persons::TurnTo(m, state, *part, turned); // its body ended when it was put back, so functions 440 and 444 move none
            if (float& scale = Field<float>(m, *part, u"DrawScale"); scale != 1.0f)
                scale = 1.0f, MarkActor(m, state, *part, Change::Everything), Field<bool>(m, *part, u"bNetDirty") = true;
            if (Vector& wide = Field<Vector>(m, *part, u"DrawScale3D"); wide != Vector{ 1.0f, 1.0f, 1.0f })
                wide = { 1.0f, 1.0f, 1.0f }, MarkActor(m, state, *part, Change::Place);
            BeginFragment(m, state, *part);
            Field<float>(m, *part, u"LastSpawnTime") = now;
            return part;
        }

        // Variables of Engine.FracturedStaticMesh that scripts read, whose class no package has
        void KnowMeshes(ScriptMachine& machine, EngineState& state)
        {
            const std::u16string cls = u"Engine.FracturedStaticMesh";
            const auto shape_of = [&state](const ScriptObject& o) {
                const auto found = state.meshes.find(&o);
                return found == state.meshes.end() || found->second.pieces.empty() ? nullptr : &found->second;
            };
            machine.engine_kinds[cls] = [shape_of](const ScriptObject& o) { return shape_of(o) != nullptr; };
            const auto know = [&](const char16_t* name, VariableType type, auto place) -> ObjectVariable& {
                EngineVariable& made = machine.engine_variables[cls + u"." + name];
                made.variable = PlainVariable(type);
                made.at = [shape_of, place](ScriptObject& o) {
                    MeshShape* const shape = shape_of(o);
                    return shape ? reinterpret_cast<std::byte*>(place(*shape)) : nullptr;
                };
                return made.variable;
            };
            const auto real = [&](const char16_t* name, float FlyingPieces::*of) { know(name, VariableType::Float, [of](MeshShape& s) { return &(s.flying.*of); }); };
            const auto flag = [&](const char16_t* name, bool FlyingPieces::*of) { know(name, VariableType::Bool, [of](MeshShape& s) { return &(s.flying.*of); }); };
            const auto one = [&](const char16_t* name, ScriptObject* FlyingPieces::*of) { know(name, VariableType::Object, [of](MeshShape& s) { return &(s.flying.*of); }); };
            real(u"FragmentDestroyEffectScale", &FlyingPieces::effect_scale), real(u"ChunkLinVel", &FlyingPieces::speed), real(u"ChunkAngVel", &FlyingPieces::spin), real(u"ChunkLinHorizontalScale", &FlyingPieces::flat);
            real(u"ExplosionVelScale", &FlyingPieces::blast_speed), real(u"ChanceOfPhysicsChunk", &FlyingPieces::chance), real(u"ExplosionChanceOfPhysicsChunk", &FlyingPieces::blast_chance), real(u"MinConnectionSupportArea", &FlyingPieces::least_contact);
            flag(u"bCompositeChunksExplodeOnImpact", &FlyingPieces::groups_burst), flag(u"bFixIsolatedChunks", &FlyingPieces::drop_loose), flag(u"bSpawnPhysicsChunks", &FlyingPieces::fly);
            one(u"DynamicOutsideMaterial", &FlyingPieces::own_material), one(u"LoseChunkOutsideMaterial", &FlyingPieces::broken_material);
            know(u"OutsideMaterialIndex", VariableType::Int, [](MeshShape& s) { return &s.flying.outside; });
            know(u"NormalPhysicsChunkScaleMin", VariableType::Float, [](MeshShape& s) { return &s.flying.sizes[0]; });
            know(u"NormalPhysicsChunkScaleMax", VariableType::Float, [](MeshShape& s) { return &s.flying.sizes[1]; });
            know(u"ExplosionPhysicsChunkScaleMin", VariableType::Float, [](MeshShape& s) { return &s.flying.blast_sizes[0]; });
            know(u"ExplosionPhysicsChunkScaleMax", VariableType::Float, [](MeshShape& s) { return &s.flying.blast_sizes[1]; });
            know(u"FragmentDestroyEffects", VariableType::Array, [](MeshShape& s) {
                s.flying.for_scripts = { reinterpret_cast<std::byte*>(s.flying.effects.data()), int32_t(s.flying.effects.size()), int32_t(s.flying.effects.size()) };
                return &s.flying.for_scripts;
            }).element = std::make_unique<ObjectVariable>(PlainVariable(VariableType::Object));
        }
    }

    Box BlockOfPieces(ScriptMachine& m, const EngineState& state, ScriptObject& part)
    {
        ScriptObject* const c = m.Use(Field<ScriptObject*>(m, part, u"FracturedStaticMeshComponent"));
        const MeshShape* const shape = c ? ShapeOf(m, state, *c) : throw ScriptError("a piece without a component");
        Corners all;
        for (size_t i = 0; i < ThereIn(m, *c).size(); i++)
            if (ThereIn(m, *c)[i])
            {
                const MeshPiece* const piece = PieceOf(shape, int32_t(i));
                const Corners one = piece ? CornersOf(piece->bounds) : Corners{ {}, {}, true };
                all.Add(one.low, one.high);
            }
        const float whole = Field<float>(m, part, u"DrawScale");
        const Vector& wide = Field<Vector>(m, part, u"DrawScale3D");
        const auto half = [&](float low, float high, float by) { return std::fabs((high - low) * 0.5f * whole * by); }; // the 25 mm more on each side are the skin that all shapes count with
        const auto middle = [&](float low, float high, float by) { return (high + low) * 0.5f * whole * by; };
        return { { middle(all.low.x, all.high.x, wide.x), middle(all.low.y, all.high.y, wide.y), middle(all.low.z, all.high.z, wide.z) },
                 { half(all.low.x, all.high.x, wide.x), half(all.low.y, all.high.y, wide.y), half(all.low.z, all.high.z, wide.z) } };
    }

    void TickFlyingPiece(ScriptMachine& m, EngineState& state, ScriptObject& part)
    {
        if (ScriptObject* const of = m.Use(Field<ScriptObject*>(m, part, u"BaseFracturedMeshActor")))
        {
            const Members around = Inside(m, *m.Use(Field<ScriptObject*>(m, *of, u"FracturedStaticMeshComponent")), u"Bounds");
            const float most = around.Get<float>(u"SphereRadius") * Field<float>(m, part, u"DestroyPartRadiusFactor");
            const Vector at = Field<Vector>(m, part, u"Location"), to = around.Get<Vector>(u"Origin"), off{ at.x - to.x, at.y - to.y, at.z - to.z };
            if (most > 0.0f && MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)) > most * most)
                PutFragmentBack(m, state, part, true);
        }
        if (ScriptObject* const stock = StockOf(m, *WorldInfo(state)); stock && Field<bool>(m, *stock, u"bEnableAntiVibration"))
        {
            // One that turns to and fro in every frame goes
            Vector& before = Field<Vector>(m, part, u"OldVelocity");
            const Vector was = before, now = Field<Vector>(m, part, u"AngularVelocity");
            before = now;
            float& trembles = Field<float>(m, part, u"CurrentVibrationLevel");
            if (double(MulAdd(now.x, was.x, MulAdd(was.z, now.z, was.y * now.y))) < -0.0001)
                trembles += 1.0f;
            else
                trembles = trembles - 0.25f >= 0.0f ? trembles - 0.25f : 0.0f;
            const float least = Field<float>(m, *stock, u"DestroyMinAngVel");
            if (trembles > Field<float>(m, *stock, u"DestroyVibrationLevel") && MulAdd(now.z, now.z, MulAdd(now.x, now.x, now.y * now.y)) > least * least)
                PutFragmentBack(m, state, part, true);
        }
        ScriptObject* const c = m.Use(Field<ScriptObject*>(m, part, u"FracturedStaticMeshComponent"));
        if (!Field<bool>(m, part, u"bChangeRBChannelWhenAsleep") || (c && IsAwake(m, state, *c)))
            return;
        if (!c)
            throw ScriptError("a piece without a component"); // stb r11,283(r3)
        Field<uint8_t>(m, *c, u"RBChannel") = Field<uint8_t>(m, part, u"AsleepRBChannel");
        RenewBodyKind(m, state, *c);
    }

    void PieceLands(ScriptMachine& m, EngineState& state, ScriptObject& part, const Vector& place, float speed)
    {
        if (Field<bool>(m, part, u"bCompositeThatExplodesOnImpact"))
            return m.Event(part, u"Explode");
        const Members effect = Inside(m, part, u"PartImpactEffect");
        ScriptObject* const sound = effect.Get<ScriptObject*>(u"Sound");
        const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
        float& last = Field<float>(m, part, u"LastImpactSoundTime");
        if (Field<uint8_t>(m, part, u"Physics") != kRigidBody || !sound || !(now - last > effect.Get<float>(u"ReFireDelay")) || !(std::fabs(speed) > effect.Get<float>(u"Threshold")))
            return;
        PlayFor(m, state, part, sound, place, true, true);
        last = now;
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
            if (ScriptObject* const shown_by = m.Use(bones))
                LeaveShared(m, state, *shown_by, *shape);
            ChangeStaticMesh(m, state, *shape, nullptr);
        }
        SetPhysics(m, state, piece, 0);
        SetCollision(m, state, piece, false, false, false);
        ClearTimer(m, piece, m.NameFrom(u"TryToCleanUp"));
        if (to_stock)
            if (ScriptObject* const stock = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"MyFractureManager")))
                m.Event(*stock, u"ReturnPartActor", &piece);
        bones = nullptr, Field<ScriptObject*>(m, piece, u"BaseFracturedMeshActor") = nullptr;
        std::vector<ScriptObject*> sounds;
        const ScriptArray& components = Field<ScriptArray>(m, piece, u"Components");
        for (int32_t i = 0; i < components.count; i++)
            if (ScriptObject* const sound = As(m, At(components, i), u"Engine.AudioComponent"))
                sounds.push_back(sound);
        for (ScriptObject* const sound : sounds) // 825BE1AC
        {
            HaltSound(m, state, *sound);
            if (const ScriptDelegate hears = Field<ScriptDelegate>(m, *sound, u"__OnAudioFinished__Delegate"); hears.object || hears.function.index)
                throw NotWritten("somebody who waits for the end of a sound of something that has shattered");
        }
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

    namespace
    {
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
        KnowMeshes(machine, state);
        const auto shape_of = [&state](NativeCall& call) { return ShapeOf(call.machine, state, *call.self); };
        const auto component = [&machine](const char16_t* name, auto does) { machine.Register(u"Engine.FracturedStaticMeshComponent." + std::u16string(name), does); };
        const auto pieces_in = [](const ScriptArray& list) { return std::vector<int32_t>(reinterpret_cast<const int32_t*>(list.data), reinterpret_cast<const int32_t*>(list.data) + list.count); };
        const auto bytes_in = [](const ScriptArray& list) { return std::vector<uint8_t>(reinterpret_cast<const uint8_t*>(list.data), reinterpret_cast<const uint8_t*>(list.data) + list.count); };
        component(u"SetVisibleFragments", [&state, bytes_in](NativeCall& call) { ShowPieces(call.machine, state, *call.self, bytes_in(call.Get<ScriptArray>(0))); });                     // 825691A0
        component(u"IsFragmentDestroyable", [shape_of](NativeCall& call) { call.Return(CanGo(call.machine, shape_of(call), *call.self, call.Get<int32_t>(0))); });                       // 82569230
        component(u"IsRootFragment", [shape_of](NativeCall& call) { call.Return(Holds(call.machine, shape_of(call), *call.self, call.Get<int32_t>(0))); });                              // 825692A8
        component(u"IsNoPhysFragment", [shape_of](NativeCall& call) { call.Return(NeverFlies(shape_of(call), call.Get<int32_t>(0))); });                                                 // 82569320
        component(u"GetFragmentBox", [shape_of](NativeCall& call) {                                                                                                                      // 82569398
            const Corners box = BoxOfPiece(call.machine, shape_of(call), *call.self, call.Get<int32_t>(0));
            if (!call.Result())
                return;
            const Members to(call.machine, *call.function.result->structure, call.Result());
            to.Get<Vector>(u"Min") = box.low, to.Get<Vector>(u"Max") = box.high, to.Get<uint8_t>(u"IsValid") = box.any;
        });
        component(u"GetFragmentAverageExteriorNormal", [shape_of](NativeCall& call) { call.Return(Outwards(call.machine, shape_of(call), *call.self, call.Get<int32_t>(0))); });          // 82569428
        component(u"GetCoreFragmentIndex", [shape_of](NativeCall& call) { const MeshShape* const shape = shape_of(call); call.Return(shape ? shape->core : -1); });                       // 825694B8
        component(u"GetFragmentGroups", [shape_of, pieces_in](NativeCall& call) {                                                                                                        // 82569510
            const std::vector<Group> groups = GroupsOf(call.machine, shape_of(call), *call.self, pieces_in(call.Get<ScriptArray>(0)), call.Get<float>(1));
            if (!call.Result())
                return;
            const ObjectVariable& element = *call.function.result->element;
            ScriptArray& list = *reinterpret_cast<ScriptArray*>(call.Result());
            ResizeArray(element, list, 0), ResizeArray(element, list, int32_t(groups.size()));
            for (size_t i = 0; i < groups.size(); i++)
            {
                const Members to(call.machine, *element.structure, list.data + i * element.element_size);
                ScriptArray& pieces = to.Get<ScriptArray>(u"FragmentIndices");
                ResizeArray(*VariableOf(call.machine, *element.structure, u"FragmentIndices").element, pieces, int32_t(groups[i].pieces.size()));
                std::ranges::copy(groups[i].pieces, reinterpret_cast<int32_t*>(pieces.data));
                to.Get<bool>(u"bGroupIsRooted") = groups[i].held;
            }
        });
        component(u"GetBoundaryHiddenFragments", [shape_of, pieces_in](NativeCall& call) { // 825695F8
            const std::vector<int32_t> holes = HolesBeside(call.machine, shape_of(call), *call.self, pieces_in(call.Get<ScriptArray>(0)));
            if (!call.Result())
                return;
            ScriptArray& list = *reinterpret_cast<ScriptArray*>(call.Result());
            ResizeArray(*call.function.result->element, list, int32_t(holes.size()));
            std::ranges::copy(holes, reinterpret_cast<int32_t*>(list.data));
        });
        component(u"RecreatePhysState", [&state](NativeCall& call) { RenewBody(call.machine, state, *call.self); }); // 825696B8
        const auto base = [&machine](const char16_t* name, auto does) { machine.Register(u"Engine.FracturedBaseComponent." + std::u16string(name), does); };
        base(u"GetVisibleFragments", [](NativeCall& call) { // 82568F48
            if (call.Result())
                CopyValue(*call.function.result, call.Result(), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(call.machine, *call.self, u"VisibleFragments")));
        });
        base(u"IsFragmentVisible", [](NativeCall& call) { call.Return(IsThere(call.machine, *call.self, call.Get<int32_t>(0))); }); // 82568FC0
        base(u"GetNumFragments", [shape_of](NativeCall& call) { call.Return(PieceCount(shape_of(call))); });                       // 82569040
        base(u"GetNumVisibleFragments", [](NativeCall& call) {                                                                     // 82569088
            const auto there = ThereIn(call.machine, *call.self);
            call.Return(int32_t(std::ranges::count_if(there, [](uint8_t one) { return one != 0; })));
        });
        const auto actor = [&machine](const char16_t* name, auto does) { machine.Register(u"Engine.FracturedStaticMeshActor." + std::u16string(name), does); };
        const auto flight = [](NativeCall& call) { return Flight{ call.Get<Vector>(1), call.Get<Vector>(2), call.Get<float>(3), call.Get<bool>(4) }; };
        actor(u"SpawnPart", [&state, flight](NativeCall& call) { call.Return(LetFly(call.machine, state, *call.self, { call.Get<int32_t>(0) }, flight(call))); });                               // 82569708
        actor(u"SpawnPartMulti", [&state, flight, pieces_in](NativeCall& call) { call.Return(LetFly(call.machine, state, *call.self, pieces_in(call.Get<ScriptArray>(0)), flight(call))); }); // 82569870
        actor(u"SpawnDeferredParts", [&state](NativeCall& call) { call.Return(LetWaitingFly(call.machine, state, *call.self)); });                                                            // 82569C10
        actor(u"BreakOffIsolatedIslands", [&state, bytes_in, pieces_in](NativeCall& call) {                                                                                                  // 82569A08
            ScriptArray& list = call.Get<ScriptArray>(0);
            const ScriptArray& others = call.Get<ScriptArray>(3);
            std::vector<uint8_t> there = bytes_in(list);
            const std::vector<ScriptObject*> parts(reinterpret_cast<ScriptObject**>(others.data), reinterpret_cast<ScriptObject**>(others.data) + others.count);
            DropLoose(call.machine, state, *call.self, there, pieces_in(call.Get<ScriptArray>(1)), call.Get<Vector>(2), parts, call.Get<bool>(4));
            std::ranges::copy(there, reinterpret_cast<uint8_t*>(list.data));
        });
        actor(u"BreakOffPartsInRadius", [&state](NativeCall& call) { BreakAround(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<float>(1), call.Get<float>(2), call.Get<bool>(3)); }); // 82569D38
        actor(u"RemoveDecals", [&state](NativeCall& call) { // 82569C58
            const int32_t which = call.Get<int32_t>(0);
            const ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"Components");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const mark = As(call.machine, At(all, i), u"Engine.DecalComponent"); mark && Field<int32_t>(call.machine, *mark, u"FracturedStaticMeshComponentIndex") == which)
                    ResetMark(call.machine, state, *mark);
        });
        machine.Register(u"Engine.FracturedStaticMeshPart.Initialize", [&state](NativeCall& call) { BeginFragment(call.machine, state, *call.self); }); // 82B59568
        machine.Register(u"Engine.StaticMeshComponent.DisableRBCollisionWithSMC", [&state](NativeCall& call) { IgnoreEachOther(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<bool>(1)); }); // 82799230
        machine.Register(u"Engine.WorldInfo.GetWorldFractureSettings", [&state](NativeCall& call) { // 825A9540
            if (!call.Result())
                return;
            ScriptObject& rules = RulesOf(call.machine, state, *call.self);
            const Members to(call.machine, *call.function.result->structure, call.Result());
            for (const char16_t* const name : { u"ChanceOfPhysicsChunkOverride", u"MaxExplosionChunkSize", u"MaxDamageChunkSize", u"FractureExplosionVelScale" })
                to.Get<float>(name) = Field<float>(call.machine, rules, name);
            for (const char16_t* const name : { u"bEnableChanceOfPhysicsChunkOverride", u"bLimitExplosionChunkSize", u"bLimitDamageChunkSize" })
                to.Get<bool>(name) = Field<bool>(call.machine, rules, name);
            to.Get<int32_t>(u"MaxNumFacturedChunksToSpawnInAFrame") = Field<int32_t>(call.machine, rules, u"MaxNumFacturedChunksToSpawnInAFrame");
        });
        // Settings of the platform, 837C0B08 to 837C0B14: all are 1
        for (const char16_t* const name : { u"GetNumFSMPartsScale", u"GetFSMDirectSpawnChanceScale", u"GetFSMRadialSpawnChanceScale", u"GetFSMFractureCullDistanceScale" }) // 8256A4A0, 8256A4E8, 8256A530, 8256A578
            machine.Register(u"Engine.FractureManager." + std::u16string(name), [](NativeCall& call) { call.Return(1.0f); });
        machine.Register(u"Engine.FractureManager.ResetPoolVisibility", [&state](NativeCall& call) { // 82B59568, function 908: 825BECE0
            const ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"PartPool");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = call.machine.Use(At(all, i)); one && !Field<bool>(call.machine, *one, u"bHasBeenRecycled"))
                    PutFragmentBack(call.machine, state, *one, true);
        });
        machine.Register(u"Engine.FractureManager.GetFSMPart", [&state](NativeCall& call) { call.Return(TakeFragment(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<Vector>(1), call.Get<Rotator>(2))); }); // 8256A5C0
        machine.Register(u"Engine.FractureManager.CreateFSMParts", [&state](NativeCall& call) { MakeFragments(call.machine, state, *call.self); });                                // 825AA4B0
        machine.Register(u"Engine.FracturedStaticMeshPart.RecyclePart", [&state](NativeCall& call) { PutFragmentBack(call.machine, state, *call.self, call.Get<bool>(0)); }); // 82569E70
    }
}
