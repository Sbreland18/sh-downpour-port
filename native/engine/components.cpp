#include "components.h"

#include "scalar_math.h"

#include <cmath>
#include <cstring>

namespace Native
{
    namespace
    {
        constexpr float kSmall = 0x1.5798eep-27f;

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        bool IsExactly(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }
        ScriptObject*& OwnerOf(ScriptMachine& m, ScriptObject& c) { return Field<ScriptObject*>(m, c, u"Owner"); }
        bool Gone(ScriptMachine& m, ScriptObject& actor) { return Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill || actor.is_template; }
        float Greatest(float a, float b) { return a - b >= 0.0f ? a : b; }

        // What a component does when it enters, moves and leaves.
        enum class Kind
        {
            Plain,    // is only known to its actor
            Fog,      // the renderer's matter too, but for its height
            Sound,    // plays, or only has a place
            Lights,   // the light around an actor; the renderer's matter
            Picture,  // can be drawn, without a size of its own
            Cylinder, // only for collisions
            Mesh,
        };
        // Whether the engine does nothing with it itself: it neither measures it nor puts it where others can meet it.
        bool OnlyKnown(Kind kind) { return kind == Kind::Plain || kind == Kind::Lights || kind == Kind::Fog || kind == Kind::Sound; }
        Kind KindOf(ScriptMachine& m, ScriptObject& c)
        {
            if (Is(m, c, u"Engine.CylinderComponent"))
                return Kind::Cylinder;
            for (const char16_t* one : { u"Engine.StaticMeshComponent", u"Engine.BillboardMeshComponent", u"SHGame.SHFxLightningBoltComponent" })
                if (IsExactly(m, c, one))
                    return Kind::Mesh;
            for (const char16_t* one : { u"Engine.LineBatchComponent", u"SHGame.SHFxSceneRainSurfaceComponent" })
                if (IsExactly(m, c, one))
                    return Kind::Picture;
            if (IsExactly(m, c, u"Engine.DynamicLightEnvironmentComponent"))
                return Kind::Lights;
            if (IsExactly(m, c, u"SHGame.SocketDataInstanceComponent"))
                return Kind::Plain;
            if (IsExactly(m, c, u"Engine.HeightFogComponent"))
                return Kind::Fog;
            if (IsExactly(m, c, u"Engine.AudioComponent"))
                return Kind::Sound;
            const std::u16string name = m.Program().Name(c.type->id);
            throw NotWritten("the component " + std::string(name.begin(), name.end()) + " entering, moving or leaving");
        }

        void Add(ScriptMachine& m, ScriptObject& to, const char16_t* list, ScriptObject& c)
        {
            ScriptArray& a = Field<ScriptArray>(m, to, list);
            InsertInArray(ElementOf(m, to, list), a, a.count, 1);
            reinterpret_cast<ScriptObject**>(a.data)[a.count - 1] = &c;
        }

        // 824ACC50: how many there were
        int32_t Remove(ScriptMachine& m, ScriptObject& from, const char16_t* list, const ScriptObject& c)
        {
            ScriptArray& a = Field<ScriptArray>(m, from, list);
            int32_t removed = 0;
            for (int32_t i = a.count; i-- > 0;)
                if (reinterpret_cast<ScriptObject**>(a.data)[i] == &c)
                    RemoveFromArray(ElementOf(m, from, list), a, i, 1), removed++;
            return removed;
        }

        // 823D4798
        float Determinant(const Matrix& a)
        {
            const auto& m = a.m;
            const auto pair = [&](size_t r, size_t s, size_t c, size_t d) { return MulSub(m[r][c], m[s][d], m[r][d] * m[s][c]); };
            const float x = pair(0, 3, 2, 3), y = pair(2, 3, 2, 3), z = pair(1, 3, 2, 3), u = pair(0, 2, 2, 3), v = pair(1, 2, 2, 3), w = pair(0, 1, 2, 3);
            const float a10 = MulAdd(u, m[3][1], MulSub(m[0][1], y, x * m[2][1]));
            const float a20 = MulAdd(w, m[3][1], MulSub(m[0][1], z, x * m[1][1]));
            const float a00 = MulAdd(m[3][1], v, MulSub(m[1][1], y, m[2][1] * z));
            const float a30 = MulAdd(w, m[2][1], MulSub(m[0][1], v, u * m[1][1]));
            return -MulSub(a30, m[3][0], MulAdd(a20, m[2][0], MulSub(a00, m[0][0], a10 * m[1][0])));
        }

        // 82464488: size, then turn, then place
        Matrix Transform(const Vector& scale, const Rotator& rotation, const Vector& place)
        {
            Matrix r = Matrix::FromRotationAndOrigin(rotation, place);
            const float by[] = { scale.x, scale.y, scale.z };
            for (size_t row = 0; row < 3; row++)
                for (size_t c = 0; c < 3; c++)
                    r.m[row][c] *= by[row];
            return r;
        }

        // Function 492 (8244BF68): from the actor's place and its own to the world's.
        void Place(ScriptMachine& m, ScriptObject& c)
        {
            Matrix parent = Field<Matrix>(m, c, u"CachedParentToWorld");
            if (Field<bool>(m, c, u"AbsoluteTranslation"))
                parent.m[3][0] = parent.m[3][1] = parent.m[3][2] = 0.0f;
            if (Field<bool>(m, c, u"AbsoluteScale"))
                for (size_t r = 0; r < 3; r++)
                {
                    Vector axis{ parent.m[r][0], parent.m[r][1], parent.m[r][2] };
                    axis.Normalize(kSmall);
                    parent.m[r][0] = axis.x, parent.m[r][1] = axis.y, parent.m[r][2] = axis.z;
                }
            if (Field<bool>(m, c, u"AbsoluteRotation"))
                for (size_t r = 0; r < 3; r++)
                {
                    auto& row = parent.m[r];
                    const float length = std::sqrt(MulAdd(row[0], row[0], MulAdd(row[2], row[2], row[1] * row[1])));
                    row[0] = row[1] = row[2] = 0.0f;
                    row[r] = length;
                }
            const float scale = Field<float>(m, c, u"Scale");
            const Vector& each = Field<Vector>(m, c, u"Scale3D");
            Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
            world = Transform({ scale * each.x, each.y * scale, each.z * scale }, Field<Rotator>(m, c, u"Rotation"), Field<Vector>(m, c, u"Translation")) * parent;
            Field<float>(m, c, u"LocalToWorldDeterminant") = Determinant(world);
        }

        // 823EF390: a box and a ball around a thing that a matrix moves
        MeshBounds Moved(const MeshBounds& b, const Matrix& a)
        {
            const auto& m = a.m;
            const auto turned = [&](const Vector& v) {
                return Vector{ MulAdd(v.z, m[2][0], MulAdd(v.y, m[1][0], v.x * m[0][0])), MulAdd(v.x, m[0][1], MulAdd(v.z, m[2][1], v.y * m[1][1])), MulAdd(v.z, m[2][2], MulAdd(v.x, m[0][2], v.y * m[1][2])) };
            };
            MeshBounds r;
            const Vector o = turned(b.box.centre);
            r.box.centre = { o.x + m[3][0], o.y + m[3][1], o.z + m[3][2] };
            for (const float x : { -1.0f, 1.0f })
                for (const float y : { -1.0f, 1.0f })
                    for (const float z : { -1.0f, 1.0f })
                    {
                        const Vector& e = b.box.extent;
                        const Vector v{ e.x * x, e.y * y, e.z * z };
                        Vector corner = turned(v);
                        corner.z = MulAdd(v.z, m[2][2], MulAdd(v.y, m[1][2], v.x * m[0][2])); // in another order than for the centre
                        r.box.extent = { Greatest(corner.x, r.box.extent.x), Greatest(corner.y, r.box.extent.y), Greatest(corner.z, r.box.extent.z) };
                    }
            const auto length = [&](size_t i) { return MulAdd(m[i][0], m[i][0], MulAdd(m[i][2], m[i][2], m[i][1] * m[i][1])); };
            r.radius = std::sqrt(Greatest(length(0), Greatest(length(1), length(2)))) * b.radius;
            return r;
        }

        struct Corners
        {
            Vector low, high;
            bool any = false;
            void Add(const Vector& a, const Vector& b) // 823D46D8
            {
                const auto less = [](float x, float y) { return x - y >= 0.0f ? y : x; };
                low = any ? Vector{ less(low.x, a.x), less(low.y, a.y), less(low.z, a.z) } : a;
                high = any ? Vector{ Greatest(high.x, b.x), Greatest(high.y, b.y), Greatest(high.z, b.z) } : b;
                any = true;
            }
            MeshBounds Around() const // 823D4C38
            {
                MeshBounds r;
                r.box.extent = { (high.x - low.x) * 0.5f, (high.y - low.y) * 0.5f, (high.z - low.z) * 0.5f };
                r.box.centre = { r.box.extent.x + low.x, r.box.extent.y + low.y, r.box.extent.z + low.z };
                r.radius = std::sqrt(MulAdd(r.box.extent.z, r.box.extent.z, MulAdd(r.box.extent.x, r.box.extent.x, r.box.extent.y * r.box.extent.y)));
                return r;
            }
        };

        // 8277E7F8: around the bodies that stand for a mesh when something runs into it
        Corners BodiesOf(ScriptMachine& m, const MeshShape& shape, ScriptObject& c)
        {
            if (!shape.bodies)
                throw NotWritten("the bodies of a mesh");
            // 8244A048: the scale goes to the bodies themselves instead of the matrix.
            const Vector& each = Field<Vector>(m, c, u"Scale3D");
            const float all = Field<float>(m, c, u"Scale");
            Vector scale{ each.x * all, all * each.y, each.z * all };
            if (ScriptObject* owner = OwnerOf(m, c); owner && !Field<bool>(m, c, u"AbsoluteScale"))
            {
                const Vector& further = Field<Vector>(m, *owner, u"DrawScale3D");
                const float by = Field<float>(m, *owner, u"DrawScale");
                scale = { scale.x * (further.x * by), scale.y * (further.y * by), scale.z * (further.z * by) };
            }
            constexpr float kNothing = 0x1.a36e2ep-14f;
            Matrix world;
            if (std::fabs(scale.x) < kNothing && std::fabs(scale.y) < kNothing && std::fabs(scale.z) < kNothing)
                world.m[0][0] = world.m[1][1] = world.m[2][2] = world.m[3][3] = 1.0f;
            else
            {
                world = Field<Matrix>(m, c, u"LocalToWorld");
                const float back[] = { 1.0f / scale.x, 1.0f / scale.y, 1.0f / scale.z };
                for (size_t i = 0; i < 3; i++)
                    for (size_t k = 0; k < 3; k++)
                        world.m[i][k] *= back[i];
            }

            const Members bodies = Inside(m, *shape.bodies, u"AggGeom");
            const auto each_of = [&](const char16_t* list, const auto& use) {
                const ObjectVariable& v = *bodies.Type().by_name.at({ m.World().Names().Index(list), 0 });
                const auto& a = *reinterpret_cast<const ScriptArray*>(bodies.Data() + v.offset);
                for (int32_t i = 0; i < a.count; i++)
                    use(Members(m, *v.element->structure, a.data + size_t(i) * v.element->element_size));
            };
            Corners r;
            if (std::fabs(scale.x - scale.y) < kNothing && std::fabs(scale.y - scale.z) < kNothing)
            {
                each_of(u"SphereElems", [&](const Members& ball) { // 82782628
                    Matrix at = ball.Get<Matrix>(u"TM");
                    for (size_t k = 0; k < 3; k++)
                        at.m[3][k] *= scale.x;
                    at = at * world;
                    const float radius = ball.Get<float>(u"Radius") * scale.x;
                    r.Add({ at.m[3][0] - radius, at.m[3][1] - radius, at.m[3][2] - radius }, { at.m[3][0] + radius, at.m[3][1] + radius, at.m[3][2] + radius });
                });
                each_of(u"BoxElems", [](const Members&) { throw NotWritten("how large a mesh with a box for its shape is"); });
                each_of(u"SphylElems", [](const Members&) { throw NotWritten("how large a mesh with a capsule for its shape is"); });
            }
            Matrix sizes;
            sizes.m[0][0] = scale.x, sizes.m[1][1] = scale.y, sizes.m[2][2] = scale.z, sizes.m[3][3] = 1.0f;
            const Matrix sized = sizes * world;
            each_of(u"ConvexElems", [&](const Members& hull) { // 82784E48, 8234FBF0
                const Members box = hull.Inside(u"ElemBox");
                if (!box.Get<uint8_t>(u"IsValid"))
                    return;
                const Vector &a = box.Get<Vector>(u"Min"), &b = box.Get<Vector>(u"Max");
                for (const float x : { a.x, b.x })
                    for (const float y : { a.y, b.y })
                        for (const float z : { a.z, b.z })
                        {
                            const auto along = [&](size_t k) { return ((x * sized.m[0][k] + y * sized.m[1][k]) + z * sized.m[2][k]) + sized.m[3][k]; };
                            const Vector corner{ along(0), along(1), along(2) };
                            r.Add(corner, corner);
                        }
            });
            return r;
        }

        // 827575A0: makes a box and ball large enough for more. The ball need not reach around it, as in the original.
        void Include(MeshBounds& now, const Corners& more)
        {
            if (!more.any)
                return;
            const MeshBounds other = more.Around();
            Corners both;
            for (const MeshBounds* b : { &std::as_const(now), &other })
                for (const float side : { -1.0f, 1.0f })
                {
                    const Vector corner{ b->box.centre.x + side * b->box.extent.x, b->box.centre.y + side * b->box.extent.y, b->box.centre.z + side * b->box.extent.z };
                    both.Add(corner, corner);
                }
            MeshBounds r = both.Around();
            const Vector &n = r.box.centre, &a = now.box.centre, &b = other.box.centre;
            const Vector to_a{ a.x - n.x, a.y - n.y, a.z - n.z }, to_b{ b.x - n.x, b.y - n.y, b.z - n.z };
            const float first = std::sqrt(MulAdd(to_a.y, to_a.y, MulAdd(to_a.x, to_a.x, to_a.z * to_a.z))) + now.radius;
            const float second = std::sqrt(MulAdd(to_b.z, to_b.z, MulAdd(to_b.y, to_b.y, to_b.x * to_b.x)));
            const float reach = Greatest(first, second);
            r.radius = r.radius - reach >= 0.0f ? reach : r.radius;
            now = r;
        }

        // Function 360: how large it is.
        void Measure(ScriptMachine& m, const EngineState& state, ScriptObject& c, Kind kind)
        {
            MeshBounds now{ { {}, { 262144.0f, 262144.0f, 262144.0f } }, std::sqrt(0x1.8p+37f) }; // 8244A208: the whole world
            if (kind == Kind::Cylinder)                                                           // 8244D168
            {
                const Matrix& world = Field<Matrix>(m, c, u"LocalToWorld");
                const float r = Field<float>(m, c, u"CollisionRadius"), h = Field<float>(m, c, u"CollisionHeight");
                now = { { { world.m[3][0], world.m[3][1], world.m[3][2] }, { r, r, h } }, std::sqrt(MulAdd(r, r, MulAdd(h, h, r * r))) };
            }
            else if (const ScriptObject* mesh = kind == Kind::Mesh ? Field<ScriptObject*>(m, c, u"StaticMesh") : nullptr) // 82745F00
            {
                const auto it = state.meshes.find(mesh);
                if (it == state.meshes.end())
                    throw NotWritten("the shape of a mesh");
                now = Moved(it->second.bounds, Field<Matrix>(m, c, u"LocalToWorld"));
                if (it->second.has_simple)
                    Include(now, BodiesOf(m, it->second, c));
                const float by = Field<float>(m, c, u"BoundsScale");
                for (float* v : { &now.box.extent.x, &now.box.extent.y, &now.box.extent.z, &now.radius })
                    *v = (*v + 1.0f) * by;
            }
            static_assert(sizeof(MeshBounds) == 7 * sizeof(float));
            Field<MeshBounds>(m, c, u"Bounds") = now;
        }

        void PutInTree(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* owner = OwnerOf(m, c);
            if (!Field<bool>(m, c, u"CollideActors") || (owner && !Field<bool>(m, *owner, u"bCollideActors")))
                return;
            const bool moves = (state.playing && !(owner && Field<bool>(m, *owner, u"bStatic"))) || (owner && Field<bool>(m, *owner, u"bForceOctreeSNFilter"));
            std::vector<ScriptObject*> gathered;
            if (state.tree.Add(c, Field<MeshBounds>(m, c, u"Bounds").box, moves, &gathered))
            {
                Field<bool>(m, c, u"bWasSNFiltered") = moves;
                for (ScriptObject* o : gathered)
                    Field<bool>(m, *o, u"bWasSNFiltered") = true;
            }
            else if (owner)
                Field<bool>(m, *owner, u"bComponentOutsideWorld") = true;
        }

        bool Casts(ScriptMachine& m, ScriptObject& c) { return Field<bool>(m, c, u"CastShadow") && Field<bool>(m, c, u"bCastDynamicShadow"); }

        // Function 316: whether there is anything to put into the world.
        bool Valid(ScriptMachine& m, const EngineState& state, ScriptObject& c, Kind kind)
        {
            if (c.pending_kill)
                return false;
            if (kind != Kind::Mesh) // 824ABB08
                return true;
            const ScriptObject* mesh = Field<ScriptObject*>(m, c, u"StaticMesh"); // 827460B8
            if (!mesh)
                return false;
            const auto it = state.meshes.find(mesh);
            if (it == state.meshes.end())
                throw NotWritten("the shape of a mesh");
            return it->second.can_be_drawn;
        }

        // Moving a light environment that is switched on changes nothing here, but it makes and drops its lights when it enters and leaves.
        void RefuseLights(ScriptMachine& m, ScriptObject& c, Kind kind)
        {
            if (kind == Kind::Lights && Field<bool>(m, c, u"bEnabled"))
                throw NotWritten("a light environment entering or leaving");
        }

        // Function 292: 8244A420, 82746120, 824ABB40
        void Enter(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind)
        {
            RefuseLights(m, c, kind);
            ScriptObject* owner = OwnerOf(m, c);
            if (OnlyKnown(kind))
            {
                Field<bool>(m, c, u"bAttached") = true;
                if (owner)
                    Add(m, *owner, u"AllComponents", c);
                if (kind == Kind::Sound && Field<bool>(m, c, u"bAutoPlay")) // 8250B968
                    throw NotWritten("a sound that plays when it enters");
                return;
            }
            if (kind == Kind::Mesh)
            {
                if (Field<ScriptArray>(m, c, u"LODData").count > 0 && !Field<bool>(m, c, u"bUsePrecomputedShadows"))
                    throw NotWritten("a mesh that forgets its stored light");
                uint8_t& group = Field<uint8_t>(m, c, u"TickGroup");
                group = group < 2 ? !Field<bool>(m, c, u"BlockActors") : 2;
            }
            if (Field<ScriptObject*>(m, c, u"FogVolumeComponent"))
                throw NotWritten("a component with fog of its own");
            if (Field<ScriptArray>(m, c, u"DecalsToReattach").count > 0)
                throw NotWritten("decals on a component");

            const Members channels = Inside(m, c, u"LightingChannels");
            const auto other_channels = [&] {
                bool any = false;
                for (const auto& [name, variable] : channels.Type().by_name)
                    any = any || (variable->type == VariableType::Bool && m.World().Names().Text(name.index) != u"bInitialized" && m.World().Names().Text(name.index) != u"Flashlight" && *reinterpret_cast<const bool*>(channels.Data() + variable->offset));
                return any;
            };
            if (!channels.Get<bool>(u"bInitialized") || (Field<bool>(m, c, u"bAcceptsLights") && !other_channels()))
            {
                const bool still = Field<bool>(m, c, u"bUsePrecomputedShadows");
                channels.Get<bool>(u"Static") = still;
                if (!Field<bool>(m, c, u"bDontForceEnableDynamicChannel"))
                    channels.Get<bool>(u"Dynamic") = !still;
                channels.Get<bool>(u"bInitialized") = true;
                channels.Get<bool>(u"CompositeDynamic") = false;
            }

            float& distance = Field<float>(m, c, u"CachedMaxDrawDistance");
            if (distance == 0.0f && Field<float>(m, c, u"MaxDrawDistance") > 0.0f)
                distance = Field<float>(m, c, u"MaxDrawDistance");
            Field<bool>(m, c, u"bAttached") = true;
            if (owner)
                Add(m, *owner, u"AllComponents", c);
            Place(m, c);
            Measure(m, state, c, kind);
            PutInTree(m, state, c);
            if (ScriptObject* lights = Field<ScriptObject*>(m, c, u"LightEnvironment"))
                Add(m, *lights, u"AffectedComponents", c);

            // Its shadow belongs to that of what its actor stands on.
            if (!Field<bool>(m, c, u"bHasExplicitShadowParent") && owner && Field<bool>(m, *owner, u"bShadowParented") && Casts(m, c))
            {
                ScriptObject* base = Field<ScriptObject*>(m, *owner, u"Base");
                ScriptObject*& parent = Field<ScriptObject*>(m, c, u"ShadowParent");
                if (ScriptObject* bones = Field<ScriptObject*>(m, *owner, u"BaseSkelComponent"))
                    parent = bones;
                else if (base)
                {
                    parent = nullptr;
                    const ScriptArray& list = Field<ScriptArray>(m, *base, u"Components");
                    for (int32_t i = 0; i < list.count && !parent; i++)
                        if (ScriptObject* o = reinterpret_cast<ScriptObject**>(list.data)[i]; o && Is(m, *o, u"Engine.PrimitiveComponent") && Casts(m, *o))
                            parent = o;
                }
            }
        }

        // Function 300: 8244A910, 824ABB88
        // 8250BB88: a sound is as if it had never been played.
        void Rewind(ScriptMachine& m, ScriptObject& c)
        {
            if (Field<bool>(m, c, u"bWasPlaying"))
                throw NotWritten("halting a playing sound");
            for (const char16_t* zero : { u"PlaybackTime", u"LastOcclusionCheckTime", u"OcclusionCheckInterval", u"FadeInStartTime", u"FadeOutStartTime", u"AdjustVolumeStartTime" })
                Field<float>(m, c, zero) = 0.0f;
            for (const char16_t* never : { u"FadeInStopTime", u"FadeOutStopTime", u"AdjustVolumeStopTime" })
                Field<float>(m, c, never) = -1.0f;
            for (const char16_t* full : { u"FadeInTargetVolume", u"FadeOutTargetVolume", u"AdjustVolumeTargetVolume", u"CurrAdjustVolumeTargetVolume", u"SourceInteriorVolume", u"SourceInteriorLPF",
                                          u"CurrentInteriorVolume", u"CurrentInteriorLPF" })
                Field<float>(m, c, full) = 1.0f;
            const Members updated = Inside(m, c, u"LastUpdateTime");
            updated.Get<int32_t>(u"A") = updated.Get<int32_t>(u"B") = 0;
        }

        // `returns`: only while something about it changes.
        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind, bool returns)
        {
            RefuseLights(m, c, kind);
            ScriptObject* owner = OwnerOf(m, c);
            if (!OnlyKnown(kind))
            {
                if (Field<ScriptArray>(m, c, u"DecalList").count > 0)
                    throw NotWritten("decals on a component");
                if (Field<ScriptObject*>(m, c, u"FogVolumeComponent"))
                    throw NotWritten("a component with fog of its own");
                if (owner && Field<bool>(m, *owner, u"bShadowParented") && !Field<bool>(m, c, u"bHasExplicitShadowParent"))
                    Field<ScriptObject*>(m, c, u"ShadowParent") = nullptr;
                state.tree.Remove(c);
                if (ScriptObject*& before = Field<ScriptObject*>(m, c, u"PreviousLightEnvironment"))
                {
                    Remove(m, *before, u"AffectedComponents", c);
                    before = nullptr;
                }
                else if (ScriptObject* lights = Field<ScriptObject*>(m, c, u"LightEnvironment"))
                    Remove(m, *lights, u"AffectedComponents", c);
            }
            if (kind == Kind::Sound && !returns && (!owner || Field<bool>(m, c, u"bStopWhenOwnerDestroyed"))) // 8250BA90
                Rewind(m, c);
            Field<bool>(m, c, u"bAttached") = false;
            if (owner)
                Remove(m, *owner, u"AllComponents", c);
        }

        // Functions 288 and 296 (824ABC68): it is somewhere else now.
        void Move(ScriptMachine& m, EngineState& state, ScriptObject& c, Kind kind)
        {
            if (!Field<bool>(m, c, u"bAttached") || OnlyKnown(kind))
                return;
            if (Field<ScriptObject*>(m, c, u"BodyInstance"))
                throw NotWritten("moving a solid body");
            Place(m, c);
            Measure(m, state, c, kind);
            ScriptObject* owner = OwnerOf(m, c);
            if (Field<bool>(m, c, u"CollideActors") && (!owner || Field<bool>(m, *owner, u"bCollideActors")))
            {
                state.tree.Remove(c);
                PutInTree(m, state, c);
            }
        }

        void SetParent(ScriptMachine& m, ScriptObject& c, Kind kind, const Matrix& parent) // function 288
        {
            if (kind == Kind::Fog) // 823F2B78
                Field<float>(m, c, u"Height") = parent.m[3][2];
            else if (kind == Kind::Sound) // 8250BEE8
                Field<Vector>(m, c, u"ComponentLocation") = { parent.m[3][0], parent.m[3][1], parent.m[3][2] };
            else if (!OnlyKnown(kind))
                Field<Matrix>(m, c, u"CachedParentToWorld") = parent;
        }

        // 823D3330, 823D3278: takes a component out while something about it changes.
        class OutOfWorld
        {
        public:
            OutOfWorld(ScriptMachine& m, EngineState& state, ScriptObject& c) : m_machine(m), m_state(state), m_component(c), m_kind(KindOf(m, c))
            {
                const bool attached = Field<bool>(m, c, u"bAttached");
                m_scene = Field<uint32_t>(m, c, u"Scene");
                m_active = m_scene && (attached || !Valid(m, state, c, m_kind));
                if (!m_active)
                    return;
                if (attached)
                    Leave(m, state, c, m_kind, true);
                m_owner = OwnerOf(m, c);
                OwnerOf(m, c) = nullptr;
                Field<uint32_t>(m, c, u"Scene") = 0;
            }
            void Return()
            {
                if (!m_active)
                    return;
                Field<uint32_t>(m_machine, m_component, u"Scene") = m_scene;
                OwnerOf(m_machine, m_component) = m_owner;
                if (Valid(m_machine, m_state, m_component, m_kind))
                    Enter(m_machine, m_state, m_component, m_kind);
            }

        private:
            ScriptMachine& m_machine;
            EngineState& m_state;
            ScriptObject& m_component;
            Kind m_kind;
            ScriptObject* m_owner = nullptr;
            uint32_t m_scene = 0;
            bool m_active = false;
        };

        // 824ABFF0
        void DetachFromAny(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            if (!Field<bool>(m, c, u"bAttached"))
                return;
            ScriptObject* owner = OwnerOf(m, c);
            if (!owner)
                return DetachComponent(m, state, c);
            if (Remove(m, *owner, u"Components", c) > 0) // 826C8AD8
                DetachComponent(m, state, c);
            if (!Field<bool>(m, c, u"bAttached"))
                return;
            if (!(owner = OwnerOf(m, c)))
                throw ScriptError("a component in the world without its actor");
            const ScriptArray& all = Field<ScriptArray>(m, *owner, u"AllComponents");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* o = reinterpret_cast<ScriptObject**>(all.data)[i]; o && Is(m, *o, u"Engine.SkeletalMeshComponent"))
                    throw NotWritten("a component on a mesh with bones");
        }

        // 824AC0A8
        void Renew(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject& owner, const Matrix& parent)
        {
            if (!Field<bool>(m, c, u"bAttached"))
                AttachComponent(m, state, c, &owner, parent);
            else if (Field<bool>(m, c, u"bNeedsReattach"))
            {
                DetachComponent(m, state, c, true);
                AttachComponent(m, state, c, &owner, parent);
            }
            else if (Field<bool>(m, c, u"bNeedsUpdateTransform"))
            {
                const Kind kind = KindOf(m, c);
                Field<bool>(m, c, u"bNeedsUpdateTransform") = false;
                SetParent(m, c, kind, parent);
                Move(m, state, c, kind);
            }
            if (Is(m, c, u"Engine.SkeletalMeshComponent")) // function 312, 82708038
                throw NotWritten("renewing a mesh with bones");
        }

        void RefuseBody(ScriptMachine& m, ScriptObject& c)
        {
            if (Field<ScriptObject*>(m, c, u"BodyInstance") || (Is(m, c, u"Engine.SkeletalMeshComponent") && Field<ScriptObject*>(m, c, u"PhysicsAssetInstance")))
                throw NotWritten("the solid body of a component");
        }

        // 826C8A30
        void AttachToActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* c)
        {
            if (!c || Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill)
                return;
            AttachComponent(m, state, *c, &actor, ActorToWorld(m, actor));
            Add(m, actor, u"Components", *c);
        }
    }

    Matrix ActorToWorld(ScriptMachine& m, ScriptObject& actor)
    {
        const Rotator& turn = Field<Rotator>(m, actor, u"Rotation");
        const Vector &at = Field<Vector>(m, actor, u"Location"), &each = Field<Vector>(m, actor, u"DrawScale3D"), &pivot = Field<Vector>(m, actor, u"PrePivot");
        const float all = Field<float>(m, actor, u"DrawScale");
        const float sx = each.x * all, sy = each.y * all, sz = each.z * all;
        const float sp = SinOfAngle(turn.pitch), cp = CosOfAngle(turn.pitch), sw = SinOfAngle(turn.yaw), cw = CosOfAngle(turn.yaw), sr = SinOfAngle(turn.roll), cr = CosOfAngle(turn.roll);
        Matrix r;
        r.m[0] = { sx * cw * cp, sx * cp * sw, sx * sp, 0.0f };
        r.m[1] = { MulSub(cw * sp, sr, cr * sw) * sy, MulAdd(sw * sp, sr, cw * cr) * sy, -(sy * cp * sr), 0.0f };
        r.m[2] = { -(MulAdd(cw * cr, sp, sw * sr) * sz), MulSub(cw, sr, cr * sw * sp) * sz, sz * cp * cr, 0.0f };
        const float x = sx * pivot.x, y = sy * pivot.y, z = sz * pivot.z;
        const float side = MulAdd(y, cr, z * sr);
        const auto less = [](float a, float b, float c) { return -MulSub(a, b, c); }; // c - a * b
        r.m[3] = { MulAdd(side, sw, less(y * cw * sp, sr, MulAdd(z * cw * cr, sp, less(x * cw, cp, at.x)))),
                   at.y - MulAdd(y * sw * sp, sr, less(z * cr * sw, sp, MulAdd(x * cp, sw, side * cw))), at.z - less(y * cp, sr, MulAdd(z * cp, cr, x * sp)), 1.0f };
        return r;
    }

    void AttachComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* owner, const Matrix& parent)
    {
        const Kind kind = KindOf(m, c);
        DetachFromAny(m, state, c);
        Field<uint32_t>(m, c, u"Scene") = state.scene;
        OwnerOf(m, c) = owner;
        Field<bool>(m, c, u"bNeedsReattach") = Field<bool>(m, c, u"bNeedsUpdateTransform") = false;
        SetParent(m, c, kind, parent);
        if (Valid(m, state, c, kind))
            Enter(m, state, c, kind);
    }

    void DetachComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, bool returns)
    {
        if (Field<bool>(m, c, u"bAttached"))
            Leave(m, state, c, KindOf(m, c), returns);
        Field<uint32_t>(m, c, u"Scene") = 0;
        OwnerOf(m, c) = nullptr;
    }

    // 824AB420, 82746F38, 8251D210
    void UpdateActorComponents(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        for (const char16_t* own : { u"Engine.NavigationPoint", u"Engine.ReverbVolume", u"Engine.PortalVolume", u"Engine.PostProcessVolume", u"Engine.StaticLightCollectionActor", u"Engine.EnvironmentVolume",
                                     u"Engine.AmbientSound", u"Engine.Landscape", u"Engine.Terrain", u"Engine.SplineLoftActor", u"Engine.Pylon" })
            if (Is(m, actor, own)) // their function 792 does more
                throw NotWritten("renewing the components of a special actor");
        const Matrix place = ActorToWorld(m, actor);
        const bool collection = Is(m, actor, u"Engine.StaticMeshCollectionActor"); // whose meshes have their own places
        const ScriptArray& list = Field<ScriptArray>(m, actor, u"Components");
        for (int32_t i = 0; i < list.count; i++)
            if (ScriptObject* c = reinterpret_cast<ScriptObject**>(list.data)[i])
                Renew(m, state, *c, actor, collection && Is(m, *c, u"Engine.StaticMeshComponent") ? Matrix(Field<Matrix>(m, *c, u"CachedParentToWorld")) : place);
        if (Is(m, actor, u"Engine.CameraActor")) // 8251D210: the lines that show its view in an editor
            if (ScriptObject* lines = Field<ScriptObject*>(m, actor, u"DrawFrustum"))
            {
                Field<float>(m, *lines, u"FrustumAngle") = Field<float>(m, actor, u"FOVAngle");
                Field<float>(m, *lines, u"FrustumStartDist") = 10.0f;
                Field<float>(m, *lines, u"FrustumEndDist") = 1000.0f;
                Field<float>(m, *lines, u"FrustumAspectRatio") = Field<float>(m, actor, u"AspectRatio");
            }
    }

    void MarkComponent(ScriptMachine& m, EngineState& state, ScriptObject& c, Change change)
    {
        Field<bool>(m, c, change == Change::Place ? u"bNeedsUpdateTransform" : u"bNeedsReattach") = true;
        ScriptObject* owner = OwnerOf(m, c);
        if (owner)
        {
            if ((Field<bool>(m, *owner, u"bStatic") || Field<bool>(m, *owner, u"bTickIsDisabled")) && !Gone(m, *owner))
                UpdateActorComponents(m, state, *owner);
        }
        else if (change == Change::Everything)
            OutOfWorld(m, state, c).Return();
        else if (Field<bool>(m, c, u"bAttached"))
            Move(m, state, c, KindOf(m, c));
    }

    void MarkActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, Change change)
    {
        const ScriptArray& list = Field<ScriptArray>(m, actor, u"AllComponents");
        const std::vector<ScriptObject*> all(reinterpret_cast<ScriptObject**>(list.data), reinterpret_cast<ScriptObject**>(list.data) + list.count);
        const bool still = Field<bool>(m, actor, u"bStatic");
        for (ScriptObject* c : all)
            if (c)
                still ? DetachComponent(m, state, *c) : MarkComponent(m, state, *c, change);
        if (still && !Gone(m, actor))
            UpdateActorComponents(m, state, actor);
    }

    void RegisterAttaching(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Actor.AttachComponent", [&state](NativeCall& call) { AttachToActor(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 825AD568
        machine.Register(u"Engine.Actor.DetachComponent", [&state](NativeCall& call) { // 825AD5F0
            ScriptObject* c = call.Get<ScriptObject*>(0);
            if (c && Remove(call.machine, *call.self, u"Components", *c) > 0)
                DetachComponent(call.machine, state, *c);
        });
        machine.Register(u"Engine.Actor.ReattachComponent", [&state](NativeCall& call) { // 825AD688, 826C8B30
            ScriptObject* c = call.Get<ScriptObject*>(0);
            if (!c)
                return;
            if (Remove(call.machine, *call.self, u"Components", *c) > 0)
                DetachComponent(call.machine, state, *c, true);
            AttachToActor(call.machine, state, *call.self, c);
        });
        machine.Register(u"Engine.ActorComponent.DetachFromAny", [&state](NativeCall& call) { DetachFromAny(call.machine, state, *call.self); }); // 82595088
        machine.Register(u"Engine.ActorComponent.ForceUpdate", [&state](NativeCall& call) {                                                     // 824ABD28
            ScriptMachine& m = call.machine;
            ScriptObject& c = *call.self;
            ScriptObject* owner = OwnerOf(m, c);
            if (!Field<bool>(m, c, u"bAttached") || !owner)
                return;
            const ScriptArray& list = Field<ScriptArray>(m, *owner, u"Components");
            bool there = false;
            for (int32_t i = 0; i < list.count; i++)
                there = there || reinterpret_cast<ScriptObject**>(list.data)[i] == &c;
            if (!there)
                return;
            MarkComponent(m, state, c, call.Get<bool>(0) ? Change::Place : Change::Everything);
            if (!(owner = OwnerOf(m, c)))
                throw ScriptError("a component that lost its actor");
            Renew(m, state, c, *owner, ActorToWorld(m, *owner));
        });
        machine.Register(u"Engine.PrimitiveComponent.SetScale3D", [&state](NativeCall& call) { // 8244C4C0
            Vector& scale = Field<Vector>(call.machine, *call.self, u"Scale3D");
            if (const Vector to = call.Get<Vector>(0); !(to == scale))
            {
                scale = to;
                MarkComponent(call.machine, state, *call.self, Change::Place);
            }
        });
        machine.Register(u"Engine.PrimitiveComponent.SetAbsolute", [&state](NativeCall& call) { // 8244C598
            size_t i = 0;
            for (const char16_t* which : { u"AbsoluteTranslation", u"AbsoluteRotation", u"AbsoluteScale" })
            {
                bool& flag = Field<bool>(call.machine, *call.self, which);
                flag = call.Get(i++, bool(flag));
            }
            MarkComponent(call.machine, state, *call.self, Change::Place);
        });
        machine.Register(u"Engine.StaticMeshComponent.SetStaticMesh", [&state](NativeCall& call) { // 82744FF8, 82744F10
            ScriptMachine& m = call.machine;
            ScriptObject& c = *call.self;
            ScriptObject*& mesh = Field<ScriptObject*>(m, c, u"StaticMesh");
            ScriptObject* to = call.Get<ScriptObject*>(0);
            ScriptObject* owner = OwnerOf(m, c);
            if ((to == mesh && !call.Get(1, false)) || (owner && Field<bool>(m, *owner, u"bStatic")))
                return call.Return(false);
            RefuseBody(m, c);
            OutOfWorld out(m, state, c);
            mesh = to;
            out.Return();
            if (to && Field<bool>(m, c, u"bAttached") && !Field<bool>(m, c, u"bDisableAllRigidBody")) // function 324, 82798C38
                throw NotWritten("the solid body of a component");
            call.Return(true);
        });
        machine.Register(u"Engine.PrimitiveComponent.SetBlockRigidBody", [](NativeCall& call) { // 8278DF38, 8278DE88, 82790890
            RefuseBody(call.machine, *call.self);
            Field<bool>(call.machine, *call.self, u"BlockRigidBody") = call.Get<bool>(0);
        });
        machine.Register(u"Engine.PrimitiveComponent.SetRBChannel", [](NativeCall& call) { // 82790578
            RefuseBody(call.machine, *call.self);
            Field<uint8_t>(call.machine, *call.self, u"RBChannel") = call.Get<uint8_t>(0);
        });
        machine.Register(u"Engine.PrimitiveComponent.SetRBCollidesWithChannel", [](NativeCall& call) { // 82790410
            RefuseBody(call.machine, *call.self);
            const Members channels = Inside(call.machine, *call.self, u"RBCollideWithChannels");
            // slw with 31 - i: what is left of the number are its last six bits.
            if (const int i = 31 - ((31 - call.Get<uint8_t>(0)) & 63); i >= 0 && size_t(i) < channels.Type().variables.size())
                *reinterpret_cast<bool*>(channels.Data() + channels.Type().variables[size_t(i)].offset) = call.Get<bool>(1);
        });
        machine.Register(u"Engine.PrimitiveComponent.SetTraceBlocking", [](NativeCall& call) { // 8244B3B0
            Field<bool>(call.machine, *call.self, u"BlockZeroExtent") = call.Get<bool>(0);
            Field<bool>(call.machine, *call.self, u"BlockNonZeroExtent") = call.Get<bool>(1);
        });
    }
}
