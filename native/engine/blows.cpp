#include "blows.h"

#include "character_parts.h"
#include "components.h"
#include "poses.h"
#include "sequences.h"
#include "sorting.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr float kSampleStep = 0.0125f; // seconds between two places of a weapon that are kept
        constexpr int32_t kEnds = 2;           // the last nodes of a weapon's form are for a segment that is only there at times

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a blow without something that it needs");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        ScriptObject& ShapeOf(ScriptMachine& m, ScriptObject& mesh) { return Needed(Field<ScriptObject*>(m, mesh, u"SkeletalMesh")); }
        ScriptObject& MeshOf(ScriptMachine& m, ScriptObject& person) { return Part(m, person, u"Mesh"); }
        Vector PlaceOf(const Matrix& at) { return { at.m[3][0], at.m[3][1], at.m[3][2] }; }

        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }
        void Empty(const Members& of, const char16_t* list) { ResizeArray(of.ElementOf(list), of.Get<ScriptArray>(list), 0); }
        Members Add(const Members& of, const char16_t* list)
        {
            ScriptArray& all = of.Get<ScriptArray>(list);
            InsertInArray(of.ElementOf(list), all, all.count, 1);
            return of.InList(list, all.count - 1);
        }
        void AddPlace(ScriptMachine& m, ScriptObject& o, const char16_t* list, const Vector& place)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            InsertInArray(ElementOf(m, o, list), all, all.count, 1);
            reinterpret_cast<Vector*>(all.data)[all.count - 1] = place;
        }
        ScriptObject& MakeRecord(ScriptMachine& m, EngineState& state, const char16_t* cls, const char16_t* list)
        {
            ScriptObject& made = Needed(m.MakeObject(m.Program().Find(cls), state.blows, {}, nullptr));
            Append(m, *state.blows, list, &made);
            return made;
        }

        // ---- The form of a weapon ----

        const ScriptArray& SocketsOf(ScriptMachine& m, ScriptObject& shape) { return Field<ScriptArray>(m, shape, u"Sockets"); }
        Matrix PlaceOfSocket(ScriptMachine& m, ScriptObject& socket)
        {
            return Matrix::FromRotationAndOrigin(Field<Rotator>(m, socket, u"RelativeRotation"), Field<Vector>(m, socket, u"RelativeLocation"));
        }
        // The bones of a mesh as it was built, with its root on something
        std::vector<Matrix> BonesOn(const Skeleton& skeleton, const Matrix& on)
        {
            std::vector<Matrix> all;
            for (size_t i = 0; i < skeleton.rest.size(); i++)
                all.push_back(ToMatrix(skeleton.rest[i].turn, skeleton.rest[i].place) * (i ? all.at(size_t(skeleton.parents[i])) : on));
            return all;
        }
        // Where the nodes of a form are, but for the last two
        std::vector<Vector> NodesOn(ScriptMachine& m, const EngineState& state, ScriptObject& form, const Matrix& on)
        {
            ScriptObject& shape = Needed(Field<ScriptObject*>(m, form, u"m_WpnModel"));
            const std::vector<Matrix> bones = BonesOn(SkeletonOf(state, &shape), on);
            const Members model = Inside(m, form, u"m_DmgModel");
            std::vector<Vector> all;
            for (int32_t i = 0; i < model.Get<ScriptArray>(u"m_Nodes").count - kEnds; i++)
            {
                const Members node = model.InList(u"m_Nodes", i);
                const int32_t bone = node.Get<int32_t>(u"m_BoneIndex");
                if (bone < 0 || size_t(bone) >= bones.size())
                    throw ScriptError("a point of a weapon at no bone");
                all.push_back(PlaceOf(PlaceOfSocket(m, Needed(At(SocketsOf(m, shape), node.Get<int32_t>(u"m_SocketIndex")))) * bones[size_t(bone)]));
            }
            return all;
        }

        // 82BA51F8: what a socket says about the blows of its mesh
        ScriptObject* DefinitionAt(ScriptMachine& m, ScriptObject* socket)
        {
            if (!socket || !Is(m, *socket, u"SHGame.SHSkeletalMeshDataSocket"))
                return nullptr;
            const ScriptArray& data = Field<ScriptArray>(m, *socket, u"SocketData");
            for (int32_t i = 0; i < data.count; i++)
                if (Is(m, Needed(At(data, i)), u"SHGame.SocketData_WeaponDamageModel"))
                    return At(data, i);
            return nullptr;
        }

        // 82B110A8: the node at a socket
        int32_t NodeAt(ScriptMachine& m, const EngineState& state, ScriptObject& shape, const Members& model, int32_t socket)
        {
            ScriptObject& there = *At(SocketsOf(m, shape), socket);
            const ScriptName name = Field<ScriptName>(m, there, u"SocketName");
            for (int32_t i = model.Get<ScriptArray>(u"m_Nodes").count; i-- > 0;)
                if (model.InList(u"m_Nodes", i).Get<ScriptName>(u"m_SocketName") == name)
                    return i;
            const Members node = Add(model, u"m_Nodes");
            node.Get<ScriptName>(u"m_SocketName") = name, node.Get<int32_t>(u"m_SocketIndex") = socket;
            node.Get<int32_t>(u"m_BoneIndex") = BoneNamed(state, &shape, Field<ScriptName>(m, there, u"BoneName"));
            return model.Get<ScriptArray>(u"m_Nodes").count - 1;
        }

        // 82B10748. The original notes in its log what is missing.
        void FindForm(ScriptMachine& m, EngineState& state, ScriptObject& form, ScriptObject& mesh, ScriptName socket)
        {
            Field<int32_t>(m, form, u"m_RefCount") = 0;
            ScriptObject& shape = ShapeOf(m, mesh);
            Field<ScriptObject*>(m, form, u"m_WpnModel") = &shape;
            const Members model = Inside(m, form, u"m_DmgModel");
            Empty(model, u"m_Nodes"), Empty(model, u"m_Segments");
            float& least = model.Get<float>(u"m_MinSegExtent");
            least = 1.0e6f;

            const ScriptArray& sockets = SocketsOf(m, shape);
            const auto last_called = [&](ScriptName name) {
                int32_t i = sockets.count;
                while (i-- > 0 && !(Field<ScriptName>(m, Needed(At(sockets, i)), u"SocketName") == name))
                    ;
                return i;
            };
            ScriptObject* definition = nullptr;
            if (socket == ScriptName{})
                for (int32_t i = sockets.count; i-- > 0 && !definition;)
                    definition = DefinitionAt(m, At(sockets, i));
            else
                definition = DefinitionAt(m, SocketNamed(m, &shape, m.World().Names().Text(socket).c_str()));
            if (!definition)
                return;
            const ScriptArray& segments = Field<ScriptArray>(m, *definition, u"m_Segments");
            if (segments.count < 1)
                return;
            for (int32_t i = 0; i < segments.count; i++)
            {
                const Members said = InList(m, *definition, u"m_Segments", segments, i);
                const int32_t a = last_called(said.Get<ScriptName>(u"m_SocketA")), b = last_called(said.Get<ScriptName>(u"m_SocketB"));
                if (a == -1 || b == -1) // 82B10F48
                {
                    Empty(model, u"m_Nodes"), Empty(model, u"m_Segments");
                    return;
                }
                const float extent = said.Get<float>(u"m_Extent");
                least = least - extent >= 0.0f ? extent : least;
                const int32_t from = NodeAt(m, state, shape, model, a), to = NodeAt(m, state, shape, model, b);
                const Members segment = Add(model, u"m_Segments");
                segment.Get<int32_t>(u"m_NodeA") = from, segment.Get<int32_t>(u"m_NodeB") = to, segment.Get<float>(u"m_Extent") = extent;
            }
            for (int32_t i = 0; i < kEnds; i++)
            {
                const Members node = Add(model, u"m_Nodes");
                node.Get<int32_t>(u"m_SocketIndex") = -1, node.Get<int32_t>(u"m_BoneIndex") = -1;
            }
            const int32_t count = model.Get<ScriptArray>(u"m_Nodes").count;
            const Members own = Add(model, u"m_Segments");
            own.Get<int32_t>(u"m_NodeA") = count - 2, own.Get<int32_t>(u"m_NodeB") = count - 1, own.Get<float>(u"m_Extent") = 2.0f;

            // Each segment goes from the hand outwards.
            Matrix still;
            for (size_t i = 0; i < 4; i++)
                still.m[i][i] = 1.0f;
            std::vector<float> far_off;
            for (const Vector& at : NodesOn(m, state, form, still))
                far_off.push_back(MulAdd(at.z, at.z, MulAdd(at.x, at.x, at.y * at.y)));
            for (int32_t i = 0; i < model.Get<ScriptArray>(u"m_Segments").count - 1; i++)
            {
                const Members segment = model.InList(u"m_Segments", i);
                if (int32_t &a = segment.Get<int32_t>(u"m_NodeA"), &b = segment.Get<int32_t>(u"m_NodeB"); far_off[size_t(a)] > far_off[size_t(b)])
                    std::swap(a, b);
            }
        }

        // ---- How an animation swings a weapon ----

        // 82BB1180: a bone at a moment, as the person sees it who has the mesh, without the way that the animation moves its person
        Matrix BoneSeen(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node, int32_t bone, float seconds)
        {
            const float length = Field<float>(m, Part(m, node, u"AnimSeq"), u"SequenceLength");
            const Matrix at = Persons::BoneAt(m, state, mesh, node, bone, seconds - length >= 0.0f ? length : seconds, false);
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mesh, u"Owner"));
            return owner ? at * Field<Matrix>(m, mesh, u"LocalToWorld") * ActorToWorld(m, *owner).Inverse() : at;
        }

        // 82B0F9A0: the parts of an animation in which a point hurts, from their notes. False if they do not go together.
        bool FindParts(ScriptMachine& m, ScriptObject& sequence, ScriptName socket, const Members& motion)
        {
            struct Striker
            {
                const char16_t* socket;
                int32_t first; // the first of its notes: two for the begin, one for the end
            };
            int32_t first = -1;
            for (const Striker& one : { Striker{ u"Jaw", 11 }, { u"LeftHand", 19 }, { u"RightHand", 15 }, { u"MeleeSpecA", 23 }, { u"MeleeSpecB", 27 }, { u"MeleeSpecC", 31 } })
                if (socket == m.NameFrom(one.socket))
                    first = one.first;
            const ScriptArray& notes = Field<ScriptArray>(m, sequence, u"Notifies");
            std::optional<float> begin;
            uint8_t kind = 0;
            for (int32_t i = 0; i < notes.count && first != -1; i++)
            {
                const Members one = InList(m, sequence, u"Notifies", notes, i);
                ScriptObject* const note = one.Get<ScriptObject*>(u"Notify");
                if (!note || !Is(m, *note, u"SHGame.SHInventoryAnimNotify"))
                    continue;
                const int32_t id = Field<uint8_t>(m, *note, u"m_ID") - first;
                const float time = one.Get<float>(u"Time");
                if (id == 0 || id == 1)
                {
                    if (begin)
                        return false;
                    begin = time, kind = uint8_t(3 + id);
                }
                else if (id == 2)
                {
                    if (!begin || !(*begin < time))
                        return false;
                    const Members part = Add(motion, u"m_Parts");
                    part.Get<uint8_t>(u"m_Type") = kind, part.Get<float>(u"m_STime") = *begin, part.Get<float>(u"m_ETime") = time;
                    begin.reset();
                }
            }
            return motion.Get<ScriptArray>(u"m_Parts").count != 0;
        }

        // 82B0F838
        void FindMotion(ScriptMachine& m, EngineState& state, ScriptObject& motion, ScriptObject& person, ScriptName socket, ScriptObject& form, ScriptObject& node)
        {
            ScriptObject& mesh = MeshOf(m, person);
            ScriptObject& shape = ShapeOf(m, mesh);
            Field<ScriptObject*>(m, motion, u"m_PawnMesh") = &shape, Field<ScriptName>(m, motion, u"m_AnimName") = Field<ScriptName>(m, node, u"AnimSeqName");
            Field<ScriptName>(m, motion, u"m_SocketName") = socket, Field<ScriptObject*>(m, motion, u"m_WpnRecord") = &form, Field<int32_t>(m, motion, u"m_RefCount") = 0;
            const Members data = Inside(m, motion, u"m_AnimData");
            data.Get<float>(u"m_Rate") = -1.0f;
            Empty(data, u"m_Parts");
            ScriptObject& sequence = Part(m, node, u"AnimSeq");
            if (!FindParts(m, sequence, socket, data))
                return;
            const auto each_moment = [&](const auto& act) {
                for (int32_t i = 0; i < data.Get<ScriptArray>(u"m_Parts").count; i++)
                {
                    const Members part = data.InList(u"m_Parts", i);
                    const float end = part.Get<float>(u"m_ETime");
                    for (float time = part.Get<float>(u"m_STime"); time < end;)
                    {
                        const Members sample = Add(part, u"m_Samples");
                        sample.Get<float>(u"m_Time") = time;
                        act(sample, time);
                        const float next = time + kSampleStep;
                        time = next - end >= 0.0f ? end : next;
                    }
                }
            };
            const auto keep = [](const Members& sample, const std::vector<Vector>& places) {
                ScriptArray& all = sample.Get<ScriptArray>(u"m_Pos");
                ResizeArray(sample.ElementOf(u"m_Pos"), all, int32_t(places.size()));
                std::ranges::copy(places, reinterpret_cast<Vector*>(all.data));
            };
            if (Field<ScriptObject*>(m, form, u"m_WpnModel") == &shape) // 82B10080: the body itself strikes
            {
                struct Point
                {
                    Matrix on_bone;
                    int32_t bone;
                };
                std::vector<Point> points;
                const Members model = Inside(m, form, u"m_DmgModel");
                for (int32_t i = 0; i < model.Get<ScriptArray>(u"m_Nodes").count - kEnds; i++) // what the original keeps for the other two has no meaning
                    if (const Members one = model.InList(u"m_Nodes", i); one.Get<int32_t>(u"m_BoneIndex") >= 0)
                        points.push_back({ PlaceOfSocket(m, Needed(At(SocketsOf(m, shape), one.Get<int32_t>(u"m_SocketIndex")))), one.Get<int32_t>(u"m_BoneIndex") });
                    else
                        throw ScriptError("a point of a body at no bone");
                each_moment([&](const Members& sample, float time) {
                    std::vector<Vector> places;
                    for (const Point& one : points)
                        places.push_back(PlaceOf(one.on_bone * BoneSeen(m, state, mesh, node, one.bone, time)));
                    keep(sample, places);
                });
            }
            else // 82B0FC98: a weapon at a socket
            {
                if (ScriptObject* const held = SocketNamed(m, &shape, m.World().Names().Text(socket).c_str()))
                {
                    const Matrix in_hand = PlaceOfSocket(m, *held);
                    const int32_t bone = BoneNamed(state, &shape, Field<ScriptName>(m, *held, u"BoneName"));
                    if (bone == -1)
                        throw ScriptError("a weapon held at no bone");
                    each_moment([&](const Members& sample, float time) {
                        const Matrix at = in_hand * BoneSeen(m, state, mesh, node, bone, time);
                        sample.Get<Vector>(u"m_BasePos") = PlaceOf(at);
                        sample.Get<Quaternion>(u"m_BaseRot") = ToQuaternion(Matrix::FromRotationAndOrigin(at.ToRotator(), {}));
                        keep(sample, NodesOn(m, state, form, at));
                    });
                }
            }
            data.Get<float>(u"m_Rate") = Field<float>(m, sequence, u"RateScale");
        }

        // 82B0F600 and 82B0F4E8: what is known of the animation of a node with a weapon
        ScriptObject& MotionOf(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptName socket, ScriptObject& form, ScriptObject& node)
        {
            ScriptObject& cache = Needed(state.blows);
            ScriptArray& known = Field<ScriptArray>(m, cache, u"m_AnmRecords");
            ScriptObject* const shape = &ShapeOf(m, MeshOf(m, person));
            for (int32_t i = known.count; i-- > 0;)
            {
                ScriptObject& one = Needed(m.Use(At(known, i)));
                if (Field<ScriptObject*>(m, one, u"m_PawnMesh") != shape || !(Field<ScriptName>(m, one, u"m_AnimName") == Field<ScriptName>(m, node, u"AnimSeqName"))
                    || !(Field<ScriptName>(m, one, u"m_SocketName") == socket) || Field<ScriptObject*>(m, one, u"m_WpnRecord") != &form)
                    continue;
                RemoveFromArray(ElementOf(m, cache, u"m_AnmRecords"), known, i, 1); // the last used is the last
                Append(m, cache, u"m_AnmRecords", &one);
                return one;
            }
            ScriptObject* free = nullptr;
            if (known.count >= Field<int32_t>(m, cache, u"m_OptimalCachedAnimations"))
                for (int32_t i = 0; i < known.count && !free; i++)
                {
                    ScriptObject& one = Needed(m.Use(At(known, i)));
                    ScriptObject* const its = Field<ScriptObject*>(m, one, u"m_WpnRecord");
                    if (!Field<ScriptObject*>(m, one, u"m_PawnMesh") || Field<int32_t>(m, one, u"m_RefCount") <= 0 || !its || !Field<ScriptObject*>(m, *its, u"m_WpnModel") || Field<int32_t>(m, *its, u"m_RefCount") <= 0)
                        free = &one;
                }
            ScriptObject& made = free ? *free : MakeRecord(m, state, u"SHGame.MeleeAttackCache_AnimRecord", u"m_AnmRecords");
            FindMotion(m, state, made, person, socket, form, node);
            return made;
        }

        // 82B0B2F8: the last sample of the part that goes on which is before a moment, or the first
        int32_t SampleBefore(const Members& part, float time)
        {
            int32_t i = part.Get<ScriptArray>(u"m_Samples").count;
            while (i-- > 0)
                if (time > part.InList(u"m_Samples", i).Get<float>(u"m_Time"))
                    return i;
            return 0;
        }

        // 82B0B6C0: where the nodes of a weapon are in the world at a moment, and the sample before it
        std::vector<Vector> NodesAt(ScriptMachine& m, const EngineState& state, ScriptObject& model, float time, int32_t& sample)
        {
            const Members part = Inside(m, Part(m, model, u"m_AnimCacheRec"), u"m_AnimData").InList(u"m_Parts", Field<int32_t>(m, model, u"m_CurrPart"));
            const int32_t count = part.Get<ScriptArray>(u"m_Samples").count;
            sample = SampleBefore(part, time);
            if (count < 1)
                throw ScriptError("a blow whose animation says nothing about its weapon");
            ScriptObject& person = Part(m, model, u"m_Pawn");
            const auto to = ActorToWorld(m, person).m;
            const auto in_world = [&](const Vector& at) {
                const auto part_of = [&](size_t k) { return MulAdd(to[1][k], at.y, MulAdd(to[0][k], at.x, to[2][k] * at.z)) + to[3][k]; };
                return Vector{ part_of(0), part_of(1), part_of(2) };
            };
            const Members now = part.InList(u"m_Samples", sample);
            std::optional<Members> next;
            float way = 0.0f;
            if (sample + 1 < count)
            {
                next.emplace(part.InList(u"m_Samples", sample + 1));
                const float from = now.Get<float>(u"m_Time"), gone = (time - from) / (next->Get<float>(u"m_Time") - from);
                way = gone < 0.0f ? 0.0f : gone < 1.0f ? gone : 1.0f;
            }
            const auto between = [&](const Vector& a, const Vector& b) { return Vector{ a.x + (b.x - a.x) * way, a.y + (b.y - a.y) * way, a.z + (b.z - a.z) * way }; };
            const auto place = [](const Members& one, int32_t i) {
                const ScriptArray& all = one.Get<ScriptArray>(u"m_Pos");
                if (i >= all.count)
                    throw ScriptError("a moment of a blow without all points of its weapon");
                return reinterpret_cast<const Vector*>(all.data)[i];
            };
            std::vector<Vector> places;
            for (int32_t i = 0; i < Field<ScriptArray>(m, model, u"m_NData").count - kEnds; i++)
                places.push_back(in_world(next ? between(place(now, i), place(*next, i)) : place(now, i)));
            if (Field<bool>(m, model, u"m_AddSpecSeg"))
            {
                Matrix there;
                if (!SocketOnMesh(m, state, MeshOf(m, person), m.World().Names().Text(Field<ScriptName>(m, model, u"m_SocketNameSpec")).c_str(), there))
                    throw ScriptError("a blow with a point that its person does not have");
                places.push_back(PlaceOf(there));
                const Vector& base = now.Get<Vector>(u"m_BasePos");
                if (next)
                    places.push_back(in_world(between(base, next->Get<Vector>(u"m_BasePos"))));
                else // at the end the original adds up in another order
                {
                    const auto part_of = [&](size_t k) { return MulAdd(base.x, to[0][k], MulAdd(base.z, to[2][k], base.y * to[1][k])) + to[3][k]; };
                    places.push_back({ in_world(base).x, part_of(1), part_of(2) });
                }
            }
            return places;
        }

        // How many nodes count now
        int32_t NodesOf(ScriptMachine& m, ScriptObject& model) { return Field<ScriptArray>(m, model, u"m_NData").count - (Field<bool>(m, model, u"m_AddSpecSeg") ? 0 : kEnds); }

        // 82B0B360: the same just at a sample. The original adds up in another order here.
        std::vector<Vector> NodesAtSample(ScriptMachine& m, const EngineState& state, ScriptObject& model, const Members& sample)
        {
            ScriptObject& person = Part(m, model, u"m_Pawn");
            const auto to = ActorToWorld(m, person).m;
            std::vector<Vector> places;
            const ScriptArray& all = sample.Get<ScriptArray>(u"m_Pos");
            const int32_t count = Field<ScriptArray>(m, model, u"m_NData").count - kEnds;
            if (all.count < count)
                throw ScriptError("a moment of a blow without all points of its weapon");
            for (int32_t i = 0; i < count; i++)
            {
                const Vector& at = reinterpret_cast<const Vector*>(all.data)[i];
                const auto part_of = [&](size_t k) { return MulAdd(to[2][k], at.z, MulAdd(to[1][k], at.y, to[0][k] * at.x)) + to[3][k]; };
                places.push_back({ part_of(0), part_of(1), part_of(2) });
            }
            if (Field<bool>(m, model, u"m_AddSpecSeg"))
            {
                Matrix there;
                if (!SocketOnMesh(m, state, MeshOf(m, person), m.World().Names().Text(Field<ScriptName>(m, model, u"m_SocketNameSpec")).c_str(), there))
                    throw ScriptError("a blow with a point that its person does not have");
                places.push_back(PlaceOf(there));
                const Vector& at = sample.Get<Vector>(u"m_BasePos");
                const auto part_of = [&](size_t k) { return MulAdd(at.x, to[0][k], MulAdd(at.z, to[2][k], at.y * to[1][k])) + to[3][k]; };
                places.push_back({ part_of(0), part_of(1), part_of(2) });
            }
            return places;
        }

        // 82B0A8F8: the weapon gets from where it was to other places, in so many steps that it does not pass by something
        void Stride(ScriptMachine& m, ScriptObject& model, float from, float seconds, const std::vector<Vector>& places, std::vector<Stroke>& strokes)
        {
            const int32_t nodes = NodesOf(m, model);
            const float accuracy = Field<float>(m, model, u"m_HitAccuracy");
            const auto node = [&](int32_t i) { return InList(m, model, u"m_NData", Field<ScriptArray>(m, model, u"m_NData"), i); };
            for (int32_t i = 0; i < nodes; i++)
            {
                const Members one = node(i);
                const Vector &was = one.Get<Vector>(u"m_Pos"), &to = places.at(size_t(i));
                const float x = to.x - was.x, y = to.y - was.y, z = to.z - was.z;
                one.Get<int32_t>(u"m_StepsNum") = int32_t(uint32_t(WholeNumber(std::sqrt(MulAdd(x, x, MulAdd(y, y, z * z))) / accuracy)) + 1);
                AddPlace(m, model, u"m_DbgTrailsN", to);
            }

            struct Way // SHMeleeWeaponDamageModel.DmgModel_Segment
            {
                Vector a, step_a, b, step_b;
                float extent, time, step;
                int32_t steps;
            };
            ScriptArray& kept = Field<ScriptArray>(m, model, u"m_SData");
            static_assert(sizeof(Way) == 64);
            if (ElementOf(m, model, u"m_SData").element_size != sizeof(Way))
                throw ScriptError("parts of a weapon that are laid out in another way");
            Way* const ways = reinterpret_cast<Way*>(kept.data);
            const Members form = Inside(m, Part(m, model, u"m_WpnCacheRec"), u"m_DmgModel");
            const int32_t count = kept.count - (Field<bool>(m, model, u"m_AddSpecSeg") ? 0 : 1);
            for (int32_t i = 0; i < count; i++)
            {
                const Members part = form.InList(u"m_Segments", i);
                const int32_t a = part.Get<int32_t>(u"m_NodeA"), b = part.Get<int32_t>(u"m_NodeB");
                const Members first = node(a), second = node(b);
                Way& way = ways[i];
                way.steps = std::max(first.Get<int32_t>(u"m_StepsNum"), second.Get<int32_t>(u"m_StepsNum"));
                const float each = 1.0f / float(way.steps);
                const auto step = [&](const Vector& to, const Vector& was) { return Vector{ (to.x - was.x) * each, (to.y - was.y) * each, (to.z - was.z) * each }; };
                way.time = from, way.step = each * seconds, way.extent = part.Get<float>(u"m_Extent");
                way.a = first.Get<Vector>(u"m_Pos"), way.b = second.Get<Vector>(u"m_Pos");
                way.step_a = step(places.at(size_t(a)), way.a), way.step_b = step(places.at(size_t(b)), way.b);
            }
            const auto add = [](Vector& to, const Vector& what) { to = { what.x + to.x, what.y + to.y, what.z + to.z }; };
            for (bool goes_on = count > 0; goes_on;) // one step of each part, then the next
            {
                goes_on = false;
                for (int32_t i = 0; i < count; i++)
                    if (Way& way = ways[i]; way.steps > 0)
                    {
                        way.steps--, add(way.a, way.step_a), add(way.b, way.step_b), way.time += way.step;
                        AddPlace(m, model, u"m_DbgTrailsS", way.a), AddPlace(m, model, u"m_DbgTrailsS", way.b);
                        strokes.push_back({ way.a, way.b, way.extent, way.time, i });
                        goes_on = true;
                    }
            }
            for (int32_t i = 0; i < nodes; i++)
                node(i).Get<Vector>(u"m_Pos") = places[size_t(i)];
        }

        // 82B0A4E0: from here on the weapon is followed. False if nothing is known about it.
        bool BeginSwing(ScriptMachine& m, EngineState& state, ScriptObject& model, ScriptObject& node, float now, float noted)
        {
            ScriptObject* const form = m.Use(Field<ScriptObject*>(m, model, u"m_WpnCacheRec"));
            if (!form)
                return false;
            Field<ScriptObject*>(m, model, u"m_AnimNodeSeq") = &node;
            ScriptObject& motion = MotionOf(m, state, Part(m, model, u"m_Pawn"), Field<ScriptName>(m, model, u"m_SocketName"), *form, node);
            Field<int32_t>(m, motion, u"m_RefCount")++;
            Field<ScriptObject*>(m, model, u"m_AnimCacheRec") = &motion;
            const Members data = Inside(m, motion, u"m_AnimData");
            const int32_t parts = data.Get<ScriptArray>(u"m_Parts").count;
            if (parts == 0)
                return false;
            int32_t part = 0;
            for (; part < parts; part++)
                if (const Members one = data.InList(u"m_Parts", part); !(one.Get<float>(u"m_STime") > noted) && noted <= one.Get<float>(u"m_ETime"))
                    break;
            Field<int32_t>(m, model, u"m_CurrPart") = part < parts ? part : -1;
            if (part == parts)
                return false;

            const int32_t count = NodesOf(m, model);
            Field<float>(m, model, u"m_PrevTime") = now, Field<float>(m, model, u"m_CurrTime") = now;
            const std::vector<Vector> places = NodesAt(m, state, model, now, Field<int32_t>(m, model, u"m_CurrSample"));
            Field<bool>(m, model, u"m_DbgDrawTrails") = false;
            Empty(m, model, u"m_DbgTrailsN"), Empty(m, model, u"m_DbgTrailsS");
            const ScriptArray& nodes = Field<ScriptArray>(m, model, u"m_NData");
            for (int32_t i = 0; i < count; i++)
            {
                InList(m, model, u"m_NData", nodes, i).Get<Vector>(u"m_Pos") = places.at(size_t(i));
                AddPlace(m, model, u"m_DbgTrailsN", places[size_t(i)]);
            }
            return true;
        }
        void EndSwing(ScriptMachine& m, ScriptObject& model) // 82B0AF98
        {
            if (Field<ScriptObject*>(m, model, u"m_AnimNodeSeq"))
            {
                ScriptObject*& motion = Field<ScriptObject*>(m, model, u"m_AnimCacheRec");
                if (motion)
                    Field<int32_t>(m, *m.Use(motion), u"m_RefCount")--;
                motion = nullptr;
            }
            const ScriptArray& nodes = Field<ScriptArray>(m, model, u"m_NData");
            for (int32_t i = 0, count = NodesOf(m, model); i < count; i++)
                AddPlace(m, model, u"m_DbgTrailsN", InList(m, model, u"m_NData", nodes, i).Get<Vector>(u"m_Pos"));
            Field<bool>(m, model, u"m_DbgDrawTrails") = Field<ScriptArray>(m, model, u"m_DbgTrailsN").count > 0 && Field<ScriptArray>(m, model, u"m_DbgTrailsS").count > 0;
        }

        // ---- Who is in reach ----

        // 82B09080: an actor, or one of its components, if it is near enough
        void AddTarget(ScriptMachine& m, ScriptObject& blow, ScriptObject& actor, ScriptObject* component, float wear)
        {
            const Vector& from = Field<Vector>(m, Part(m, blow, u"m_Pawn"), u"m_MeleeAttackTargetEnum_Center");
            float squared = 0.0f;
            if (!component)
            {
                const Vector& at = Field<Vector>(m, actor, u"Location");
                const Vector off{ from.x - at.x, from.y - at.y, from.z - at.z };
                squared = MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y));
            }
            else
            {
                const Box box = BoundsOf(m, *component);
                const auto add = [&](float centre, float extent, float at) { // the original goes by the corners
                    const float low = centre - extent, half = (extent + centre - low) * 0.5f;
                    if (const float off = std::abs(half + low - at) - half; off > 0.0f)
                        squared = MulAdd(off, off, squared);
                };
                add(box.centre.x, box.extent.x, from.x), add(box.centre.y, box.extent.y, from.y), add(box.centre.z, box.extent.z, from.z);
            }
            if (squared > Field<float>(m, blow, u"m_TargetsEnumSqrRad"))
                return;
            ScriptArray& all = Field<ScriptArray>(m, blow, u"m_Targets");
            InsertInArray(ElementOf(m, blow, u"m_Targets"), all, all.count, 1);
            const Members one = InList(m, blow, u"m_Targets", all, all.count - 1);
            one.Get<ScriptObject*>(u"m_Actor") = &actor, one.Get<ScriptObject*>(u"m_Component") = component;
            one.Get<float>(u"m_Dist") = squared, one.Get<float>(u"m_WearOutCoef") = wear;
        }

        // 82B08EE0
        void MayTarget(ScriptMachine& m, ScriptObject& blow, ScriptObject& actor)
        {
            if (&actor == Field<ScriptObject*>(m, blow, u"m_Pawn") || Field<bool>(m, actor, u"bPendingDelete"))
                return;
            const ScriptArray& kinds = Field<ScriptArray>(m, blow, u"m_TargetsDef");
            std::optional<float> wear;
            for (int32_t i = 0; i < kinds.count && !wear; i++)
            {
                const Members kind = InList(m, blow, u"m_TargetsDef", kinds, i);
                if (ScriptObject* const cls = kind.Get<ScriptObject*>(u"m_Class"); !cls || m.Program().IsA(actor.type->id, cls->stored))
                    wear = kind.Get<float>(u"m_WearOutCoef");
            }
            if (!wear)
                return;
            if (Is(m, actor, u"Engine.StaticMeshCollectionActor"))
            {
                const ScriptArray& parts = Field<ScriptArray>(m, actor, u"Components");
                for (int32_t i = parts.count; i-- > 0;)
                    if (ScriptObject* const one = As(m, At(parts, i), u"Engine.PrimitiveComponent"); one && Field<bool>(m, *one, u"CollideActors"))
                        AddTarget(m, blow, actor, one, *wear);
                return;
            }
            if (Is(m, actor, u"SHGame.SHPawn"))
                return AddTarget(m, blow, actor, nullptr, *wear);
            constexpr uint8_t kBlockAll = 2, kBlockWeapons = 3;
            ScriptObject* const component = Field<ScriptObject*>(m, actor, u"CollisionComponent");
            const uint8_t kind = Field<uint8_t>(m, actor, u"CollisionType");
            if (component && Field<bool>(m, actor, u"bCollideActors") && (kind == kBlockAll || kind == kBlockWeapons))
                AddTarget(m, blow, actor, component, *wear);
        }

        void FindTargets(ScriptMachine& m, EngineState& state, ScriptObject& blow)
        {
            ScriptObject& person = Part(m, blow, u"m_Pawn");
            Empty(m, blow, u"m_Targets");
            for (ScriptObject* one : ActorsAround(m, state, Field<Vector>(m, person, u"m_MeleeAttackTargetEnum_Center"), Field<float>(m, person, u"m_MeleeAttackTargetEnum_Radius")))
                MayTarget(m, blow, *one);
            struct Target // SHAttack_Melee.MeleeAttack_Target
            {
                ScriptObject *actor, *component;
                float squared, wear;
                int32_t flags;
            };
            std::vector<Target> sorted;
            const ScriptArray& all = Field<ScriptArray>(m, blow, u"m_Targets");
            const auto at = [&](int32_t i) { return InList(m, blow, u"m_Targets", all, i); };
            for (int32_t i = 0; i < all.count; i++)
                sorted.push_back({ at(i).Get<ScriptObject*>(u"m_Actor"), at(i).Get<ScriptObject*>(u"m_Component"), at(i).Get<float>(u"m_Dist"), at(i).Get<float>(u"m_WearOutCoef"), at(i).Get<int32_t>(u"m_Flags") });
            SortAsEngine(sorted, [](const Target& a, const Target& b) { return a.squared - b.squared; }); // 82B0C4A8
            for (int32_t i = 0; i < all.count; i++)
            {
                const Target& one = sorted[size_t(i)];
                at(i).Get<ScriptObject*>(u"m_Actor") = one.actor, at(i).Get<ScriptObject*>(u"m_Component") = one.component;
                at(i).Get<float>(u"m_Dist") = one.squared, at(i).Get<float>(u"m_WearOutCoef") = one.wear, at(i).Get<int32_t>(u"m_Flags") = one.flags;
            }
        }
    }

    ScriptObject& FormOf(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName socket)
    {
        ScriptObject& cache = Needed(state.blows);
        ScriptObject* const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
        const ScriptArray& known = Field<ScriptArray>(m, cache, u"m_WpnRecords");
        const auto uses = [&](ScriptObject& one) -> int32_t& { return Field<int32_t>(m, one, u"m_RefCount"); };
        for (int32_t i = known.count; i-- > 0;)
            if (ScriptObject& one = Needed(m.Use(At(known, i))); Field<ScriptObject*>(m, one, u"m_WpnModel") == shape && Field<ScriptName>(m, one, u"m_Socket") == socket)
            {
                uses(one)++;
                return one;
            }
        // 82B0F6E0. The original does not keep the socket, so that it never finds the form of a body again.
        ScriptObject* free = nullptr;
        if (known.count > Field<int32_t>(m, cache, u"m_OptimalCachedWeapons"))
            for (int32_t i = known.count; i-- > 0 && !free;)
                if (ScriptObject& one = Needed(m.Use(At(known, i))); !Field<ScriptObject*>(m, one, u"m_WpnModel") || uses(one) <= 0)
                    free = &one;
        if (free)
        {
            const ScriptArray& motions = Field<ScriptArray>(m, cache, u"m_AnmRecords");
            for (int32_t i = motions.count; i-- > 0;)
                if (ScriptObject*& its = Field<ScriptObject*>(m, Needed(m.Use(At(motions, i))), u"m_WpnRecord"); its == free)
                    its = nullptr;
        }
        else
            free = &MakeRecord(m, state, u"SHGame.MeleeAttackCache_WpnRecord", u"m_WpnRecords");
        FindForm(m, state, *free, mesh, socket);
        uses(*free)++;
        return *free;
    }

    void BeginBlow(ScriptMachine& m, EngineState& state, ScriptObject& blow, ScriptObject* action, ScriptObject& node, float now, float noted, ScriptObject* harm)
    {
        if (Field<ScriptObject*>(m, blow, u"m_AttackAction")) // the original notes it in its log
            return;
        ScriptObject* const weapon = m.Use(Field<ScriptObject*>(m, blow, u"m_Weapon"));
        if (!weapon)
            return Persons::Finish(m, action, false);
        ScriptObject& model = Part(m, blow, u"m_DmgModel");
        if (!BeginSwing(m, state, model, node, now, noted))
            return;
        Empty(m, blow, u"m_DbgHits");
        Field<bool>(m, blow, u"m_TestLevel") = true, Field<bool>(m, blow, u"m_FirstHit") = true, Field<bool>(m, blow, u"m_StopOnHit") = false, Field<bool>(m, blow, u"m_ApplyWearOut") = true;
        const Members strikes = Inside(m, Part(m, *weapon, u"m_WeaponSpec"), u"m_30Melee");
        Field<float>(m, blow, u"m_DmgCoef") = strikes.Get<float>(u"m_DamageCoef");
        ScriptObject* const kind = harm ? harm : strikes.Get<ScriptObject*>(u"m_DamageType");
        Field<ScriptObject*>(m, blow, u"m_DmgType") = kind;
        ScriptObject* const usual = kind ? m.DefaultObject(kind) : nullptr;
        if (!usual || !Is(m, *usual, u"SHGame.SHDamageType"))
            throw ScriptError("a blow that does no kind of harm");
        Field<int32_t>(m, blow, u"m_HitReaction") = Field<int32_t>(m, *usual, u"HitReaction");
        Field<ScriptObject*>(m, blow, u"m_AttackAction") = action;
        FindTargets(m, state, blow);

        Field<int32_t>(m, blow, u"m_DbgTargetsNum") = Field<ScriptArray>(m, blow, u"m_Targets").count;
        ScriptObject* const form = Field<ScriptObject*>(m, model, u"m_WpnCacheRec");
        Field<int32_t>(m, blow, u"m_DbgSegNum") = form ? Inside(m, *form, u"m_DmgModel").Get<ScriptArray>(u"m_Segments").count - (Field<bool>(m, model, u"m_AddSpecSeg") ? 0 : 1) : -1;
        Field<int32_t>(m, blow, u"m_DbgGenSegNum") = 0, Field<int32_t>(m, blow, u"m_DbgLevelChecksNum") = 0, Field<int32_t>(m, blow, u"m_DbgActorChecksNum") = 0;
    }

    void EndBlow(ScriptMachine& m, ScriptObject& blow)
    {
        ScriptObject*& action = Field<ScriptObject*>(m, blow, u"m_AttackAction");
        if (!action)
            return;
        EndSwing(m, Part(m, blow, u"m_DmgModel"));
        Field<ScriptObject*>(m, *m.Use(action), u"m_Target") = nullptr;
        action = nullptr;
        Empty(m, blow, u"m_Targets");
    }

    std::vector<Stroke> FollowSwing(ScriptMachine& m, EngineState& state, ScriptObject& model, float seconds)
    {
        const Members motion = Inside(m, Part(m, model, u"m_AnimCacheRec"), u"m_AnimData"), part = motion.InList(u"m_Parts", Field<int32_t>(m, model, u"m_CurrPart"));
        float& now = Field<float>(m, model, u"m_CurrTime");
        int32_t& sample = Field<int32_t>(m, model, u"m_CurrSample");
        const float rate = Field<float>(m, MeshOf(m, Part(m, model, u"m_Pawn")), u"GlobalAnimRateScale") * Field<float>(m, Part(m, model, u"m_AnimNodeSeq"), u"Rate") * motion.Get<float>(u"m_Rate");
        const float after = MulAdd(rate, seconds, now), last = part.Get<float>(u"m_ETime"), end = after - last >= 0.0f ? last : after;
        const int32_t to = SampleBefore(part, end);
        Field<float>(m, model, u"m_PrevTime") = now;
        std::vector<Stroke> strokes;
        for (float gone = 0.0f; sample <= to; sample++) // from one sample to the next, and then to where it is now
        {
            std::vector<Vector> places;
            float takes = 0.0f;
            if (sample < to)
            {
                const Members next = part.InList(u"m_Samples", sample + 1);
                takes = next.Get<float>(u"m_Time") - now, places = NodesAtSample(m, state, model, next);
            }
            else
                takes = end - now, places = NodesAt(m, state, model, end, sample);
            Stride(m, model, gone, takes, places, strokes);
            gone += takes, now += takes;
        }
        now = end, sample--;
        return strokes;
    }

    Vector SpeedOfSwing(ScriptMachine& m, ScriptObject& model, const Stroke& at)
    {
        const Members part = Inside(m, Part(m, model, u"m_AnimCacheRec"), u"m_AnimData").InList(u"m_Parts", Field<int32_t>(m, model, u"m_CurrPart"));
        const Members segment = Inside(m, Part(m, model, u"m_WpnCacheRec"), u"m_DmgModel").InList(u"m_Segments", at.part);
        const float time = Field<float>(m, model, u"m_PrevTime") + at.time;
        const int32_t count = part.Get<ScriptArray>(u"m_Samples").count;
        int32_t first = count - 1;
        while (first >= 0 && !(time >= part.InList(u"m_Samples", first).Get<float>(u"m_Time")))
            first--;
        first = std::min(first, count - 2); // the last two if there is none after it
        const auto place = [&](int32_t sample, const char16_t* node) -> const Vector& {
            const ScriptArray& all = part.InList(u"m_Samples", sample).Get<ScriptArray>(u"m_Pos");
            const int32_t i = segment.Get<int32_t>(node);
            if (i < 0 || i >= all.count)
                throw ScriptError("a blow with a point that its animation does not have");
            return reinterpret_cast<const Vector*>(all.data)[i];
        };
        if (first < 0)
            throw ScriptError("a blow before its animation");
        const Vector &a = place(first, u"m_NodeA"), &a_next = place(first + 1, u"m_NodeA"), &b = place(first, u"m_NodeB"), &b_next = place(first + 1, u"m_NodeB");
        constexpr float kOfTheMiddle = 0.5f / kSampleStep;
        const Vector v{ ((b_next.x - b.x) + (a_next.x - a.x)) * kOfTheMiddle, ((b_next.y - b.y) + (a_next.y - a.y)) * kOfTheMiddle, ((b_next.z - b.z) + (a_next.z - a.z)) * kOfTheMiddle };
        const auto to = ActorToWorld(m, Part(m, model, u"m_Pawn")).m;
        const auto part_of = [&](size_t k) { return MulAdd(to[3][k], 0.0f, MulAdd(to[0][k], v.x, MulAdd(to[2][k], v.z, to[1][k] * v.y))); };
        return { part_of(0), part_of(1), part_of(2) };
    }

    void ForgetOldBlows(ScriptMachine& m, ScriptObject& cache)
    {
        const auto forget = [&](const char16_t* list, auto is_used) {
            ScriptArray& all = Field<ScriptArray>(m, cache, list);
            for (int32_t i = all.count; i-- > 0;)
                if (ScriptObject* const one = m.Use(At(all, i)); !one || !is_used(*one))
                    RemoveFromArray(ElementOf(m, cache, list), all, i, 1);
        };
        const auto weapon = [&](ScriptObject& one) { return Field<ScriptObject*>(m, one, u"m_WpnModel") && Field<int32_t>(m, one, u"m_RefCount") > 0; };
        forget(u"m_AnmRecords", [&](ScriptObject& one) {
            ScriptObject* const its = m.Use(Field<ScriptObject*>(m, one, u"m_WpnRecord"));
            return Field<ScriptObject*>(m, one, u"m_PawnMesh") && Field<int32_t>(m, one, u"m_RefCount") > 0 && its && weapon(*its);
        });
        forget(u"m_WpnRecords", weapon);
    }
}
