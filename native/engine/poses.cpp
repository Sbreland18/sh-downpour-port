#include "poses.h"

#include "bone_controls.h"
#include "scalar_math.h"
#include "value_lines.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    namespace
    {
        using Bones = std::vector<uint8_t>; // places of bones in their mesh

        bool Has(const Bones& all, uint8_t bone) { return std::find(all.begin(), all.end(), bone) != all.end(); }
        void AddOnce(Bones& all, uint8_t bone)
        {
            if (!Has(all, bone))
                all.push_back(bone);
        }

        // A list of bytes among the component's variables.
        Bones Read(ScriptMachine& m, ScriptObject& c, const char16_t* name)
        {
            const ScriptArray& a = Field<ScriptArray>(m, c, name);
            const uint8_t* first = reinterpret_cast<const uint8_t*>(a.data);
            return a.count > 0 ? Bones(first, first + a.count) : Bones();
        }
        void Write(ScriptMachine& m, ScriptObject& c, const char16_t* name, const Bones& bones)
        {
            ScriptArray& a = Field<ScriptArray>(m, c, name);
            ResizeArray(ElementOf(m, c, name), a, int32_t(bones.size()));
            std::copy(bones.begin(), bones.end(), reinterpret_cast<uint8_t*>(a.data));
        }

        BoneAtom* Atoms(ScriptMachine& m, ScriptObject& c, const char16_t* name, size_t count)
        {
            const ScriptArray& a = Field<ScriptArray>(m, c, name);
            if (size_t(a.count) < count || ElementOf(m, c, name).element_size != sizeof(BoneAtom))
                throw ScriptError("a mesh without places for all of its bones");
            return reinterpret_cast<BoneAtom*>(a.data);
        }

        // 8270D7D0: `more` goes into `all`; both are in order.
        void Merge(Bones& all, const Bones& more)
        {
            for (size_t i = 0, k = 0; k < more.size(); i++)
                if (i == all.size())
                    all.push_back(more[k++]);
                else if (all[i] >= more[k])
                {
                    if (all[i] != more[k])
                        all.insert(all.begin() + ptrdiff_t(i), more[k]);
                    k++;
                }
        }

        // 8270A940: those in both; both are in order.
        Bones InBoth(const Bones& a, const Bones& b)
        {
            Bones r;
            for (size_t i = 0, k = 0; i < a.size() && k < b.size();)
                if (b[k] < a[i])
                    k++;
                else if (b[k] > a[i])
                    i++;
                else
                    r.push_back(a[i]), i++, k++;
            return r;
        }

        ScriptObject* TreeOf(ScriptMachine& m, ScriptObject& c)
        {
            ScriptObject* tree = Field<ScriptObject*>(m, c, u"Animations");
            return tree && m.Program().IsA(m.Use(tree)->type->id, m.Program().Find(u"Engine.AnimTree")) ? tree : nullptr;
        }

        // 8270AA00: an animation tree may want some branches of the skeleton done before the others, and some after them.
        Bones InOrder(ScriptMachine& m, const EngineState& state, ScriptObject& c, const Bones& needed)
        {
            ScriptObject* tree = TreeOf(m, c);
            if (!tree)
                return needed;
            const ScriptObject* mesh = Field<ScriptObject*>(m, c, u"SkeletalMesh");
            const Skeleton& skeleton = SkeletonOf(state, mesh);
            Bones first; // with those that carry them
            const auto branches = [&](const char16_t* list, const Bones& but) {
                Bones r;
                const ScriptArray& names = Field<ScriptArray>(m, *tree, list);
                for (int32_t i = 0; i < names.count; i++)
                {
                    const int32_t bone = BoneNamed(state, mesh, reinterpret_cast<const ScriptName*>(names.data)[i]);
                    if (bone < 0 || Has(but, uint8_t(bone)))
                        continue;
                    AddOnce(r, uint8_t(bone));
                    for (size_t k = size_t(bone) + 1; k < skeleton.bones.size() && skeleton.parents[k] >= bone; k++)
                        AddOnce(r, uint8_t(k));
                }
                std::sort(r.begin(), r.end());
                if (&but != &first)
                    WithCarriers(r, skeleton);
                return InBoth(r, needed);
            };
            first = branches(u"ComposePrePassBoneNames", {});
            const Bones last = branches(u"ComposePostPassBoneNames", first);
            Bones r = first;
            size_t i = 0, k = 0;
            for (const uint8_t bone : needed)
                if (i < first.size() && first[i] == bone)
                    i++;
                else if (k < last.size() && last[k] == bone)
                    k++;
                else
                    r.push_back(bone);
            r.insert(r.end(), last.begin(), last.end());
            return r;
        }
    }

    const Skeleton& SkeletonOf(const EngineState& state, const ScriptObject* mesh)
    {
        const auto it = state.skeletons.find(mesh);
        if (it == state.skeletons.end())
            throw NotWritten("the bones of a mesh" + (mesh ? ": " + PlainText(mesh->path) : std::string(" that is not there")));
        return it->second;
    }

    void WithCarriers(Bones& all, const Skeleton& skeleton)
    {
        for (size_t i = 0; i < all.size();)
            if (const uint8_t carrier = all[i] ? uint8_t(skeleton.parents.at(all[i])) : uint8_t(0); all[i] && !Has(all, carrier))
                all.insert(all.begin() + ptrdiff_t(i), carrier);
            else
                i++;
    }

    int32_t BoneNamed(const EngineState& state, const ScriptObject* mesh, ScriptName name)
    {
        const auto& all = SkeletonOf(state, mesh).bones;
        const auto at = name.index || name.number ? std::find(all.begin(), all.end(), name) : all.end();
        return at == all.end() ? -1 : int32_t(at - all.begin());
    }

    // The order of the sums is the original's.
    Quaternion Turned(const Quaternion& a, const Quaternion& b)
    {
        return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
    }

    Quaternion OfLengthOne(const Quaternion& q)
    {
        const float squares = (q.x * q.x + q.y * q.y) + (q.z * q.z + q.w * q.w);
        if (!(squares >= 0x1.5798eep-27f))
            return { 0, 0, 0, 1 };
        float by = 1.0f / std::sqrt(squares);
        by = by * (0.5f - squares * 0.5f * (by * by)) + by;
        return { q.x * by, q.y * by, q.z * by, q.w * by };
    }

    Quaternion PartOfTurn(const Quaternion& from, const Quaternion& to, float part)
    {
        const float dot = MulAdd(from.w, to.w, MulAdd(from.y, to.y, MulAdd(from.x, to.x, from.z * to.z)));
        const float along = dot >= 0.0f ? dot : -dot;
        float a = 1.0f - part, b = part;
        if (along < 0x1.fff2e4p-1f)
        {
            const float angle = float(Acos(double(along)));
            const float by = 1.0f / float(Sin(double(angle)));
            a = float(Sin(double((1.0f - part) * angle))) * by, b = float(Sin(double(angle * part))) * by;
        }
        if (!(dot >= 0.0f))
            b = -b;
        return { MulAdd(from.x, a, to.x * b), MulAdd(from.y, a, b * to.y), MulAdd(from.z, a, b * to.z), MulAdd(to.w, b, a * from.w) };
    }

    Vector Turned(const Quaternion& q, const Vector& v)
    {
        const float squares = MulAdd(q.x, q.x, MulAdd(q.y, q.y, q.z * q.z)), along = MulAdd(v.x, q.x, MulAdd(v.y, q.y, v.z * q.z)) * 2.0f, twice = q.w * 2.0f;
        const Vector cross{ MulSub(v.z, q.y, v.y * q.z) * twice, MulSub(q.z, v.x, v.z * q.x) * twice, MulSub(v.y, q.x, q.y * v.x) * twice };
        const float left = MulSub(q.w, q.w, squares);
        return { (cross.x + along * q.x) + left * v.x, (cross.y + along * q.y) + v.y * left, (cross.z + along * q.z) + v.z * left };
    }

    Quaternion TurnAbout(const Vector& axis, float angle)
    {
        const float half = angle * 0.5f, sine = float(Sin(double(half)));
        return { axis.x * sine, axis.y * sine, axis.z * sine, float(Cos(double(half))) };
    }

    Quaternion TurnBetween(const Vector& a, const Vector& b)
    {
        const Vector axis{ MulSub(b.z, a.y, b.y * a.z), MulSub(b.x, a.z, a.x * b.z), MulSub(a.x, b.y, b.x * a.y) };
        const float length = std::sqrt(MulAdd(axis.y, axis.y, MulAdd(axis.x, axis.x, axis.z * axis.z)));
        if (double(length) < 1.0e-4)
        {
            if (double(MulAdd(a.y, b.y, MulAdd(a.x, b.x, a.z * b.z))) > -1.0e-4)
                return { 0.0f, 0.0f, 0.0f, 1.0f };
            // The opposite way: about any axis across it. 8234F070
            const float a2 = MulAdd(a.z, a.z, MulAdd(a.x, a.x, a.y * a.y)), b2 = MulAdd(b.z, b.z, MulAdd(b.x, b.x, b.y * b.y));
            Vector v = a2 > b2 ? a : b;
            v.Normalize(1.0e-8f);
            const bool from_x = std::fabs(v.z) > std::fabs(v.x) && std::fabs(v.z) > std::fabs(v.y);
            const Vector other{ from_x ? 1.0f : 0.0f, 0.0f, from_x ? 0.0f : 1.0f };
            const float along = MulAdd(other.x, v.x, MulAdd(v.y, other.y, v.z * other.z));
            Vector across{ other.x - v.x * along, other.y - v.y * along, other.z - v.z * along };
            const float squared = MulAdd(across.x, across.x, MulAdd(across.z, across.z, across.y * across.y));
            if (squared != 1.0f)
            {
                const float by = squared < 1.0e-8f ? 0.0f : float(1.0 / std::sqrt(double(squared)));
                across = { across.x * by, across.y * by, across.z * by };
            }
            return { across.x, across.y, across.z, 0.0f };
        }
        const float angle = float(Asin(double(length < -1.0f ? -1.0f : length < 1.0f ? length : 1.0f)));
        const float turn = MulAdd(a.y, b.y, MulAdd(a.x, b.x, a.z * b.z)) < 0.0f ? float(3.14159265358979323846 - double(angle)) : angle;
        const float half = turn * 0.5f, sine = float(Sin(double(half))), cosine = float(Cos(double(half))), by = 1.0f / length;
        return { by * axis.x * sine, by * axis.y * sine, by * axis.z * sine, cosine };
    }

    BoneAtom Carried(const BoneAtom& by, const BoneAtom& bone)
    {
        const Quaternion &q = by.turn, back{ -q.x, -q.y, -q.z, q.w };
        const Quaternion at = Turned(Turned(q, { by.scale * bone.place.x, by.scale * bone.place.y, by.scale * bone.place.z, 0.0f }), back);
        return { Turned(q, bone.turn), { at.x + by.place.x, at.y + by.place.y, at.z + by.place.z }, bone.scale * by.scale };
    }

    void ChooseBones(ScriptMachine& m, const EngineState& state, ScriptObject& c, int32_t detail)
    {
        ScriptObject& mesh = *Field<ScriptObject*>(m, c, u"SkeletalMesh");
        const Skeleton& skeleton = SkeletonOf(state, &mesh);
        const SkeletonDetail& all = skeleton.details.at(size_t(detail));
        Bones needed = all.bones;
        if (const ScriptArray& details = Field<ScriptArray>(m, c, u"LODInfo"); detail >= 0 && detail < details.count)
            if (const Members one = InList(m, c, u"LODInfo", details, detail); all.whole_weights && one.Get<bool>(u"bAlwaysUseInstanceWeights"))
                needed = all.of_weights.at(size_t(one.Get<int32_t>(u"InstanceWeightIdx")));

        // Bones that a mirrored pose is taken from.
        if (const ScriptArray& mirror = Field<ScriptArray>(m, mesh, u"SkelMirrorTable"); mirror.count == Field<ScriptArray>(m, c, u"LocalAtoms").count)
        {
            Bones others;
            for (const uint8_t bone : needed)
                others.push_back(uint8_t(InList(m, mesh, u"SkelMirrorTable", mirror, bone).Get<int32_t>(u"SourceIndex")));
            std::sort(others.begin(), others.end());
            Merge(needed, others);
        }
        // Those with solid bodies, and those with triangles to run into.
        const auto add = [&](const std::vector<ScriptName>& names) {
            Bones r;
            for (const ScriptName name : names)
                if (const int32_t bone = BoneNamed(state, &mesh, name); bone >= 0)
                    r.push_back(uint8_t(bone));
            std::sort(r.begin(), r.end());
            Merge(needed, r);
        };
        std::vector<ScriptName> names;
        if (ScriptObject* asset = Field<ScriptObject*>(m, c, u"PhysicsAsset"))
        {
            const ScriptArray& bodies = Field<ScriptArray>(m, *asset, u"BodySetup");
            for (int32_t i = 0; i < bodies.count; i++)
                names.push_back(Field<ScriptName>(m, *reinterpret_cast<ScriptObject**>(bodies.data)[i], u"BoneName"));
            add(names);
        }
        if (const ScriptArray& solid = Field<ScriptArray>(m, mesh, u"PerPolyCollisionBones"); solid.count > 0)
        {
            const ScriptName* first = reinterpret_cast<const ScriptName*>(solid.data);
            add(std::vector<ScriptName>(first, first + solid.count));
        }
        WithCarriers(needed, skeleton);
        Write(m, c, u"RequiredBones", needed);
        // The original's bit for "their order is to be found again" is this one by the scripts' count.
        Field<bool>(m, c, u"bNeedsInstanceWeightUpdate") = true;
    }

    void RestPose(ScriptMachine& m, const EngineState& state, ScriptObject& c)
    {
        const Skeleton& skeleton = SkeletonOf(state, Field<ScriptObject*>(m, c, u"SkeletalMesh"));
        BoneAtom* local = Atoms(m, c, u"LocalAtoms", skeleton.bones.size());
        for (const uint8_t bone : Read(m, c, u"RequiredBones"))
            local[bone] = skeleton.rest.at(bone);
    }

    // The tree whose controls may move bones of a mesh now, or null
    static ScriptObject* Controls(ScriptMachine& m, const EngineState& state, ScriptObject& c, bool& seen)
    {
        seen = state.playing && Field<float>(m, *state.levels[0].actors[0], u"TimeSeconds") - Field<float>(m, c, u"LastRenderTime") < 1.0f;
        ScriptObject* const tree = TreeOf(m, c);
        const bool none = tree && (Field<int32_t>(m, c, u"bIgnoreControllers") || (state.playing && Field<bool>(m, c, u"bIgnoreControllersWhenNotRendered") && !seen));
        return none ? nullptr : tree;
    }

    Matrix BoneInAnimation(ScriptMachine& m, const EngineState& state, ScriptObject& c, int32_t bone)
    {
        const Skeleton& skeleton = SkeletonOf(state, Field<ScriptObject*>(m, c, u"SkeletalMesh"));
        const BoneAtom* const local = Atoms(m, c, u"LocalAtoms", skeleton.bones.size());
        const auto matrix = [&](int32_t i) { return ToMatrix(local[i].turn, local[i].place, local[i].scale); };
        Matrix r = matrix(bone);
        while (bone)
            bone = skeleton.parents.at(size_t(bone)), r = r * matrix(bone);
        return r;
    }

    void ComposeWithPlaces(ScriptMachine& m, EngineState& state, ScriptObject& c, float scale, const std::function<std::optional<PlacedBone>(uint8_t bone)>& known)
    {
        const Skeleton& skeleton = SkeletonOf(state, Field<ScriptObject*>(m, c, u"SkeletalMesh"));
        const size_t count = skeleton.bones.size();
        BoneAtom *local = Atoms(m, c, u"LocalAtoms", count), *space = Atoms(m, c, u"SpaceBases", count);
        bool seen = false;
        ScriptObject* const tree = Controls(m, state, c, seen);
        Matrix mesh = Field<Matrix>(m, c, u"LocalToWorld");
        mesh.NormalizeAxes();
        const BoneAtom whole{ ToQuaternion(mesh), { mesh.m[3][0], mesh.m[3][1], mesh.m[3][2] }, 1.0f }; // 82776CF0
        BoneAtom first = Field<BoneAtom>(m, c, u"LocalToWorldBoneAtom"); // what the first bone hangs on. 827773C8
        first.turn = OfLengthOne(first.turn), first.scale = 1.0f;
        // Where bones are in the world: at the places that are known, and the others from the bones that carry them
        std::vector<std::optional<BoneAtom>> world(count);
        const auto in_world = [&](size_t bone) -> const BoneAtom& {
            std::vector<size_t> way;
            for (size_t i = bone; !world[i]; i = size_t(skeleton.parents.at(i)))
            {
                way.push_back(i);
                if (!i)
                    break;
            }
            while (!way.empty())
            {
                const size_t i = way.back();
                way.pop_back();
                BoneAtom own = local[i];
                own.place = { own.place.x * scale, own.place.y * scale, own.place.z * scale };
                world[i] = Carried(i ? *world[size_t(skeleton.parents.at(i))] : whole, own);
            }
            return *world[bone];
        };
        for (const uint8_t bone : Read(m, c, u"RequiredBones"))
        {
            if (const std::optional<PlacedBone> at = known(bone))
            {
                const BoneAtom by = bone ? in_world(size_t(skeleton.parents.at(bone))) : first;
                world[bone] = BoneAtom{ at->turn, at->place, 1.0f };
                // 8277799C: first the way back into the bone that carries it, then the two together. Far from the middle of the world the order shows in the digits.
                BoneAtom back{ { 0.0f, 0.0f, 0.0f, 1.0f }, {}, 1.0f }; // 82777A6C: a bone that has shrunk to nothing
                if (by.scale > 0.0f || by.scale < 0.0f)
                {
                    back = { { -by.turn.x, -by.turn.y, -by.turn.z, by.turn.w }, {}, 1.0f / by.scale };
                    const Quaternion from = Turned(Turned(back.turn, { back.scale * by.place.x, back.scale * by.place.y, back.scale * by.place.z, 0.0f }), by.turn);
                    back.place = { -from.x, -from.y, -from.z };
                }
                const BoneAtom seen_from = Carried(back, *world[bone]);
                const float units = 1.0f / scale;
                const Vector place = { seen_from.place.x * units, seen_from.place.y * units, seen_from.place.z * units };
                const Quaternion turn = OfLengthOne(seen_from.turn);

                BoneAtom& own = local[bone];
                const float w = at->weight, rest = 1.0f - w;
                own.place = { own.place.x + w * (place.x - own.place.x), own.place.y + w * (place.y - own.place.y), own.place.z + w * (place.z - own.place.z) };
                const float sign = (own.turn.x * turn.x + own.turn.y * turn.y) + (own.turn.z * turn.z + own.turn.w * turn.w) >= 0.0f ? rest : -rest;
                own.turn = OfLengthOne({ own.turn.x * sign + turn.x * w, own.turn.y * sign + turn.y * w, own.turn.z * sign + turn.z * w, own.turn.w * sign + turn.w * w });
            }
            space[bone] = bone ? Carried(space[skeleton.parents.at(bone)], local[bone]) : local[0];
            if (tree)
                MoveBoneByControls(m, state, c, *tree, bone, seen, true);
        }
    }

    void ComposePose(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        ScriptObject* mesh = Field<ScriptObject*>(m, c, u"SkeletalMesh");
        if (!mesh)
            return;
        const Skeleton& skeleton = SkeletonOf(state, mesh);
        if (bool& again = Field<bool>(m, c, u"bNeedsInstanceWeightUpdate"))
        {
            Write(m, c, u"ComposeOrderedRequiredBones", InOrder(m, state, c, Read(m, c, u"RequiredBones")));
            again = false;
        }
        bool seen = false;
        ScriptObject* const tree = Controls(m, state, c, seen);
        const size_t count = skeleton.bones.size();
        BoneAtom *local = Atoms(m, c, u"LocalAtoms", count), *placed = Atoms(m, c, u"SpaceBases", count);
        const Bones visible = Read(m, c, u"BoneVisibility");
        for (const uint8_t bone : Read(m, c, u"ComposeOrderedRequiredBones"))
        {
            if (!visible.at(bone))
                local[bone].scale = 0.0f;
            placed[bone] = bone ? Carried(placed[skeleton.parents.at(bone)], local[bone]) : local[0];
            if (tree)
                MoveBoneByControls(m, state, c, *tree, bone, seen);
        }
    }

    // 82355AD8: turned about an axis of length 1
    Vector TurnedAbout(const Vector& v, int32_t angle, const Vector& axis)
    {
        const float sine = SinOfAngle(angle), cosine = CosOfAngle(angle), rest = 1.0f - cosine;
        const float xy = rest * (axis.x * axis.y), yz = rest * (axis.z * axis.y), zx = rest * (axis.z * axis.x), xs = axis.x * sine, ys = axis.y * sine, zs = axis.z * sine;
        return { MulAdd(zx + ys, v.z, MulAdd(MulAdd(axis.x * axis.x, rest, cosine), v.x, (xy - zs) * v.y)),
                 MulAdd(yz - xs, v.z, MulAdd(MulAdd(axis.y * axis.y, rest, cosine), v.y, (xy + zs) * v.x)),
                 MulAdd(zx - ys, v.x, MulAdd(MulAdd(axis.z * axis.z, rest, cosine), v.z, (yz + xs) * v.y)) };
    }
}
