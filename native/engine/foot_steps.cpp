#include "foot_steps.h"
#include "aims.h"
#include "blow_hits.h"
#include "components.h"
#include "level_steps.h"
#include "marks.h"
#include "particles.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sounds.h"
#include "surfaces.h"
#include "world_checks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kGround = 0x2288E; // what counts as such for a line
        constexpr float kFar = 180.0f, kWide = 8.0f;
        constexpr int32_t kRight = 1; // of the feet

        // SHPawnFootStepsData.FootStepsData: what one kind of ground gets from the feet
        class Kit
        {
        public:
            Kit() = default;
            explicit Kit(const Members& from)
            {
                for (size_t i = 0; i < std::size(kNames); i++)
                    m_all[i] = from.Get<ScriptObject*>(kNames[i]);
            }
            void To(const Members& to) const
            {
                for (size_t i = 0; i < std::size(kNames); i++)
                    to.Get<ScriptObject*>(kNames[i]) = m_all[i];
            }
            ScriptObject* Mark(int32_t foot) const { return Pick(0, foot); }
            ScriptObject* Effect(int32_t foot) const { return Pick(2, foot); }
            ScriptObject* Sound(int32_t foot, bool runs) const
            {
                ScriptObject* const running = runs ? Pick(6, foot) : nullptr;
                return running ? running : Pick(4, foot);
            }

        private:
            static constexpr const char16_t* kNames[] = { u"m_DecalL", u"m_DecalR", u"m_ParticleL", u"m_ParticleR", u"m_SoundWalkL", u"m_SoundWalkR", u"m_SoundRunL", u"m_SoundRunR", u"m_SoundLand" };
            ScriptObject* Pick(size_t from, int32_t foot) const { return foot == kRight && m_all[from + 1] ? m_all[from + 1] : m_all[from]; } // the left one does for both
            std::array<ScriptObject*, std::size(kNames)> m_all{};
        };

        struct Trace // where a foot comes down
        {
            int32_t foot = 0;
            Rotator turn; // of the foot
            Vector at, normal;
            ScriptObject* known = nullptr; // about the ground there, an SHSemanticMaterial2Def_Standard
        };

        // 82C2D580: whether a place is in a puddle
        bool IsIn(const Vector& place, const Vector& half, const Matrix& box)
        {
            const Matrix in = box.Inverse();
            const auto along = [&](size_t i) { return MulAdd(in.m[2][i], place.z, MulAdd(in.m[0][i], place.x, in.m[1][i] * place.y)) + in.m[3][i]; };
            return !(std::fabs(along(0)) > half.x) && !(std::fabs(along(1)) > half.y) && std::fabs(along(2)) <= half.z;
        }

        std::optional<LineHit> GroundUnder(ScriptMachine& m, EngineState& state, ScriptObject& who, const Vector& from, float wide, float high)
        {
            const float z = Field<Vector>(m, who, u"Location").z;
            const LineHit hit = WorldLine(m, state, &who, { from.x, from.y, z }, { from.x, from.y, z - kFar }, { wide, wide, high }, kGround);
            return hit.actor ? std::optional(hit) : std::nullopt;
        }

        // 82C2E168
        std::optional<Trace> TraceOf(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject& mesh, int32_t foot)
        {
            Matrix at;
            if (!SocketOnMesh(m, state, mesh, foot ? u"RightFoot" : u"LeftFoot", at))
                return m.Warn("a character without feet"), std::nullopt;
            ScriptObject* const who = m.Use(Field<ScriptObject*>(m, mesh, u"Owner"));
            if (!who)
                throw ScriptError("feet of nobody");
            const std::optional<LineHit> hit = GroundUnder(m, state, *who, { at.m[3][0], at.m[3][1], at.m[3][2] }, kWide, 1.0f);
            if (!hit)
                return std::nullopt;
            Trace trace{ foot, at.ToRotator(), hit->location, hit->normal, KnownAt(m, state, *hit) };
            const ScriptArray& puddles = Field<ScriptArray>(m, manager, u"m_Splashes");
            for (int32_t i = 0; i < puddles.count; i++)
            {
                const Members puddle = InList(m, manager, u"m_Splashes", puddles, i);
                if (!IsIn(trace.at, puddle.Get<Vector>(u"m_Dim"), puddle.Get<Matrix>(u"m_Matrix")))
                    continue;
                if (ScriptObject* const material = m.Use(Field<ScriptObject*>(m, *m.Use(puddle.Get<ScriptObject*>(u"m_Decal")), u"DecalMaterial")))
                    if (ScriptObject* const surface = SurfaceOf(m, state, MatterOfSurface(m, material)))
                        trace.known = AsInWorld(m, state, *surface);
            }
            return trace;
        }

        // 82C2CBE0: what a kind of ground gets, and whether it stays on the feet for some steps (0: no, it is the usual one)
        uint8_t KitFor(ScriptMachine& m, ScriptObject& data, uint8_t ground, Kit& kit)
        {
            const ScriptArray& all = Field<ScriptArray>(m, data, u"m_Specific");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, data, u"m_Specific", all, i);
                const ScriptArray& grounds = one.Get<ScriptArray>(u"m_Materials");
                for (int32_t k = 0; k < grounds.count; k++)
                    if (reinterpret_cast<const uint8_t*>(grounds.data)[k] == ground)
                        return kit = Kit(one), one.Get<uint8_t>(u"m_Usage");
            }
            return kit = Kit(Inside(m, data, u"m_Default")), uint8_t(0);
        }

        // 82C2F170
        void PlayStep(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject& cue, float volume, const Vector& place)
        {
            if (!IsHeard(m, state, cue, place))
                return;
            const ScriptArray& pool = Field<ScriptArray>(m, manager, u"m_SoundsPool");
            ScriptObject* sound = nullptr;
            if (pool.count > 0)
            {
                sound = At(pool, pool.count - 1);
                RemoveFromArray(ElementOf(m, manager, u"m_SoundsPool"), Field<ScriptArray>(m, manager, u"m_SoundsPool"), pool.count - 1, 1);
            }
            else
                sound = m.MakeObject(m.Program().Find(u"Engine.AudioComponent"), &manager, {}, nullptr);
            if (!sound)
                return;
            for (const char16_t* const flag : { u"bUseOwnerLocation", u"bAutoPlay", u"bAutoDestroy" })
                Field<bool>(m, *sound, flag) = false;
            HaltSound(m, state, *sound);
            Field<ScriptObject*>(m, *sound, u"SoundCue") = &cue;
            const float now = Field<float>(m, *sound, u"PlaybackTime");
            Field<float>(m, *sound, u"AdjustVolumeStartTime") = Field<float>(m, *sound, u"AdjustVolumeStopTime") = now, Field<float>(m, *sound, u"AdjustVolumeTargetVolume") = volume;
            Field<Vector>(m, *sound, u"Location") = place;
            AttachToActor(m, state, manager, sound);
            StartSound(m, state, *sound);
            Append(m, manager, u"m_Sounds", sound); // 823BC520
        }

        // 82C2CEA8: a mark has several forms side by side in its picture, each for the left foot and for the right one
        void MakeForms(ScriptMachine& m, EngineState& state, ScriptObject& pattern, const Members& record)
        {
            const std::optional<float> number = MaterialNumber(m, pattern, m.NameFrom(u"VariantsNum"));
            if (!number)
                return m.Warn("a mark of feet without the number of its forms");
            const float wide = 1.0f / *number;
            float at = 0.0f;
            for (int32_t left = WholeNumber(*number); left != 0; left--, at += wide)
                for (const float side : { 0.0f, 0.5f })
                {
                    ScriptObject* const made = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr);
                    if (made)
                    {
                        Field<ScriptObject*>(m, *made, u"Parent") = &pattern; // 82424E80
                        SetMaterialNumber(m, *made, m.NameFrom(u"UOffset"), at), SetMaterialNumber(m, *made, m.NameFrom(u"VOffset"), side);
                    }
                    ScriptArray& all = record.Get<ScriptArray>(u"m_Instances");
                    InsertInArray(record.ElementOf(u"m_Instances"), all, all.count, 1);
                    reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = made;
                }
        }

        // 82C2EC30: the fresher the step, the later the form
        ScriptObject* MarkFor(ScriptMachine& m, EngineState& state, ScriptObject& manager, const Kit& kit, int32_t foot, float fresh)
        {
            constexpr int32_t kMost = 8;
            ScriptObject* const pattern = m.Use(kit.Mark(foot));
            if (!pattern)
                return nullptr;
            ScriptArray& all = Field<ScriptArray>(m, manager, u"m_FootStepMaterials");
            const auto record = [&](int32_t i) { return InList(m, manager, u"m_FootStepMaterials", all, i); };
            const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
            int32_t which = 0;
            while (which < all.count && record(which).Get<ScriptObject*>(u"m_Template") != pattern)
                which++;
            if (which == all.count)
            {
                const ObjectVariable& element = ElementOf(m, manager, u"m_FootStepMaterials");
                if (all.count >= kMost) // the one that was not used for the longest time goes
                {
                    int32_t oldest = -1;
                    float when = 0x1.fffffep+127f;
                    for (int32_t i = 0; i < all.count; i++)
                        if (const float used = record(i).Get<float>(u"m_TimeStamp"); used < when)
                            when = used, oldest = i;
                    if (oldest < 0)
                        throw ScriptError("marks of feet without a time");
                    if (oldest + 1 < all.count) // 82C36CD8
                        CopyValue(element, all.data + size_t(oldest) * element.element_size, all.data + size_t(all.count - 1) * element.element_size);
                    RemoveFromArray(element, all, all.count - 1, 1);
                }
                which = all.count;
                InsertInArray(element, all, which, 1);
                record(which).Get<ScriptObject*>(u"m_Template") = pattern;
                MakeForms(m, state, *pattern, record(which));
            }
            const Members one = record(which);
            const ScriptArray& forms = one.Get<ScriptArray>(u"m_Instances");
            one.Get<float>(u"m_TimeStamp") = now;
            if (forms.count == 0)
                return nullptr;
            return At(forms, WholeNumber(float(forms.count / 2 - 1) * fresh) * 2 + foot);
        }

        // 82C2CCB0: a mark lies on the ground and points where the foot does
        Rotator Lies(const Rotator& foot, const Vector& normal)
        {
            const auto cross = [](const Vector& a, const Vector& b) { return Vector{ MulSub(b.z, a.y, b.y * a.z), MulSub(b.x, a.z, b.z * a.x), MulSub(a.x, b.y, b.x * a.y) }; };
            const auto unit = [](const Vector& v, float squared) {
                constexpr float kTiny = 0x1.5798eep-27f;
                if (squared == 1.0f)
                    return v;
                const float by = squared < kTiny ? 0.0f : float(1.0 / std::sqrt(double(squared)));
                return squared < kTiny ? Vector{} : Vector{ by * v.x, by * v.y, by * v.z };
            };
            const Vector down{ -normal.x, -normal.y, -normal.z };
            const Vector ahead{ CosOfAngle(foot.yaw) * CosOfAngle(foot.pitch), SinOfAngle(foot.yaw) * CosOfAngle(foot.pitch), SinOfAngle(foot.pitch) };
            Vector side = cross(ahead, down);
            side = unit(side, MulAdd(side.x, side.x, MulAdd(side.z, side.z, side.y * side.y)));
            Vector along{ MulSub(side.z, down.y, side.y * down.z), MulSub(down.z, side.x, side.z * down.x), MulSub(side.y, down.x, side.x * down.y) };
            along = unit(along, MulAdd(along.x, along.x, MulAdd(along.z, along.z, along.y * along.y)));
            Matrix axes;
            axes.m[0] = { down.x, down.y, down.z, 0.0f }, axes.m[1] = { side.x, side.y, side.z, 0.0f }, axes.m[2] = { along.x, along.y, along.z, 0.0f }, axes.m[3] = { 0.0f, 0.0f, 0.0f, 1.0f };
            return axes.ToRotator(); // 82C38660
        }

        bool Runs(ScriptMachine& m, ScriptObject& person) // function 1468, 82C25E18 of the player and 82882AD0 of others
        {
            constexpr float kRuns = 210.5f;
            ScriptObject* const controller = Is(m, person, u"SHGame.SHPlayerPawn") ? As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController") : nullptr;
            if (!controller || Field<uint8_t>(m, *controller, u"bRun") != 0)
                return false;
            const Vector& way = Field<Vector>(m, person, u"Velocity");
            return std::sqrt(MulAdd(way.x, way.x, way.y * way.y)) > kRuns;
        }

        void LeaveMarkOfFoot(ScriptMachine& m, EngineState& state, const Trace& trace, ScriptObject& material)
        {
            ScriptObject* const manager = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"MyDecalManager"), u"SHGame.SHDecalManager");
            if (!manager)
                throw ScriptError("a mark of a foot without anybody who keeps it");
            const ScriptFunction* const makes = m.FindFunction(*manager, m.NameFrom(u"SpawnManagedDecal"));
            if (!makes || makes->parameters.empty() || !makes->parameters[0]->structure)
                throw ScriptError("somebody who keeps marks but cannot make them");
            constexpr float kBefore = 5.0f;
            const ObjectType& type = *makes->parameters[0]->structure; // SHDecalManager.DecalDesc
            std::vector<std::max_align_t> room((type.size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
            std::byte* const data = reinterpret_cast<std::byte*>(room.data());
            ConstructValues(type, data);
            const Members wanted(m, type, data); // plain numbers and references: nothing to give back
            const Vector& n = trace.normal;
            wanted.Get<ScriptObject*>(u"m_Material") = &material;
            wanted.Get<Vector>(u"m_Location") = { trace.at.x - n.x * kBefore, trace.at.y - n.y * kBefore, trace.at.z - n.z * kBefore };
            wanted.Get<Rotator>(u"m_Orientation") = Lies(trace.turn, n);
            wanted.Get<float>(u"m_Rotation") = 0.0f, wanted.Get<float>(u"m_LifeSpan") = 60.0f;
            wanted.Get<float>(u"m_Width") = 14.0f, wanted.Get<float>(u"m_Height") = 30.0f, wanted.Get<float>(u"m_Thickness") = 20.0f;
            for (const char16_t* on : { u"m_ProjectOnBSP", u"m_ProjectOnTerrain", u"m_ProjectOnStaticMeshes", u"m_ProjectOnSkeletalMeshes" }) // 82B0DCB0
                wanted.Get<bool>(on) = true;
            wanted.Get<float>(u"m_BackfacesAngle") = 0.01f, wanted.Get<std::array<float, 2>>(u"m_BlendRange") = { 89.5f, 180.0f };
            wanted.Get<int32_t>(u"m_HitNodeIndex") = wanted.Get<int32_t>(u"m_HitLevelIndex") = -1;
            MakeMark(m, state, *manager, wanted);
        }

        // 82C2DC28: what one step leaves. `under`: what the ground gets that somebody walks on who has something else on their feet, which gets less from step to step
        void Step(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject& mesh, const Trace& trace, float worn, uint8_t usage, const Kit& kit, const Kit* under)
        {
            constexpr uint8_t kOnlyLater = 2;
            if (!under && usage == kOnlyLater)
                return;
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
            const bool runs = person && Runs(m, *person);
            float loud = 0.0f; // the ground
            if (ScriptObject* const cue = under ? m.Use(under->Sound(trace.foot, runs)) : nullptr)
                loud = MulAdd(worn, 0.6f, 0.4f), PlayStep(m, state, manager, *cue, loud, trace.at);
            if (ScriptObject* const cue = m.Use(kit.Sound(trace.foot, runs)))
                PlayStep(m, state, manager, *cue, 1.0f - loud, trace.at);
            if (ScriptObject* const pool = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"MyEmitterPool"), u"SHGame.SHEmitterPool")) // 82B0C3B8
                if (ScriptObject* const effect = m.Use((under ? *under : kit).Effect(trace.foot)))
                    SpawnEffect(m, state, *pool, effect, trace.at, ToRotator(trace.normal));
            if (ScriptObject* const material = MarkFor(m, state, manager, kit, trace.foot, worn))
                LeaveMarkOfFoot(m, state, trace, *material);
        }

        Members NewRecord(ScriptMachine& m, ScriptObject& manager, ScriptObject* mesh, uint8_t ground, uint8_t usage, const Kit& kit) // 82C36C68
        {
            ScriptArray& records = Field<ScriptArray>(m, manager, u"m_FootStepRecords");
            InsertInArray(ElementOf(m, manager, u"m_FootStepRecords"), records, records.count, 1);
            const Members made = InList(m, manager, u"m_FootStepRecords", records, records.count - 1);
            made.Get<ScriptObject*>(u"m_Mesh") = mesh, made.Get<uint8_t>(u"m_MatID") = ground, made.Get<uint8_t>(u"m_MatUsage") = usage;
            kit.To(made.Inside(u"m_MatData"));
            return made;
        }

        // 82C2DA08
        void FootDown(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject* mesh, ScriptObject* data, int32_t foot)
        {
            if (!mesh || !data)
                return;
            const std::optional<Trace> trace = TraceOf(m, state, manager, *mesh, foot);
            if (!trace)
                return;
            const uint8_t ground = trace->known ? Field<uint8_t>(m, *trace->known, u"m_ID") : uint8_t(0);
            const ScriptArray& records = Field<ScriptArray>(m, manager, u"m_FootStepRecords");
            Kit kit;
            for (int32_t i = 0; i < records.count; i++)
            {
                const Members record = InList(m, manager, u"m_FootStepRecords", records, i);
                if (record.Get<ScriptObject*>(u"m_Mesh") != mesh)
                    continue;
                const Members on_feet = record.Inside(u"m_MatData");
                int32_t& steps = record.Get<int32_t>(u"m_Steps");
                if (record.Get<uint8_t>(u"m_MatID") == ground)
                    return steps = 0, Step(m, state, manager, *mesh, *trace, 1.0f, record.Get<uint8_t>(u"m_MatUsage"), Kit(on_feet), nullptr);
                if (const uint8_t usage = KitFor(m, *data, ground, kit))
                {
                    steps = 0, record.Get<uint8_t>(u"m_MatID") = ground, record.Get<uint8_t>(u"m_MatUsage") = usage, record.Get<int32_t>(u"m_Flags") &= ~1;
                    kit.To(on_feet);
                    return Step(m, state, manager, *mesh, *trace, 1.0f, usage, kit, nullptr);
                }
                steps++;
                return Step(m, state, manager, *mesh, *trace, float(steps) * 0.1f, record.Get<uint8_t>(u"m_MatUsage"), Kit(on_feet), &kit);
            }
            const uint8_t usage = KitFor(m, *data, ground, kit);
            if (usage)
                NewRecord(m, manager, mesh, ground, usage, kit);
            Step(m, state, manager, *mesh, *trace, 1.0f, usage, kit, nullptr);
        }

        // 82C2D670: what the title knows about the ground under somebody, and where that is
        ScriptObject* GroundOf(ScriptMachine& m, EngineState& state, ScriptObject& who, Vector& place)
        {
            const std::optional<LineHit> hit = GroundUnder(m, state, who, Field<Vector>(m, who, u"Location"), kWide, kWide);
            return hit ? place = hit->location, KnownAt(m, state, *hit) : nullptr;
        }

        // 82C2F328
        void Land(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject& who, ScriptObject* data)
        {
            Vector place;
            ScriptObject* const known = data ? GroundOf(m, state, who, place) : nullptr;
            if (!known)
                return;
            ScriptObject* cue = nullptr;
            const ScriptArray& all = Field<ScriptArray>(m, *data, u"m_LandSpecific");
            int32_t i = 0;
            while (i < all.count && InList(m, *data, u"m_LandSpecific", all, i).Get<uint8_t>(u"m_ID") != Field<uint8_t>(m, *known, u"m_ID"))
                i++;
            cue = m.Use((i < all.count ? InList(m, *data, u"m_LandSpecific", all, i) : Inside(m, *data, u"m_LandDefault")).Get<ScriptObject*>(u"m_Sound"));
            if (cue)
                PlayStep(m, state, manager, *cue, 1.0f, place);
        }

        void Fall(ScriptMachine& m, EngineState& state, ScriptObject& manager, ScriptObject& who) // sounds as a blow by a body does there
        {
            constexpr uint8_t kBody = 3; // of what strikes
            Vector place;
            ScriptObject* const known = GroundOf(m, state, who, place);
            if (!known)
                return;
            const ScriptArray& all = Field<ScriptArray>(m, *known, u"m_MeleeSpec");
            int32_t i = 0;
            while (i < all.count && InList(m, *known, u"m_MeleeSpec", all, i).Get<uint8_t>(u"m_ID") != kBody)
                i++;
            if (ScriptObject* const cue = m.Use((i < all.count ? InList(m, *known, u"m_MeleeSpec", all, i) : Inside(m, *known, u"m_Melee")).Get<ScriptObject*>(u"m_Sound")))
                PlayStep(m, state, manager, *cue, 1.0f, place);
        }
    }

    void HearNoteOfFeet(ScriptMachine& m, EngineState& state, ScriptObject& note, ScriptObject& node)
    {
        enum : uint8_t { kNothing, kLeftFoot, kRightFoot, kBodyFalls, kLands }; // m_ID
        constexpr float kLeast = 0.1f;                                         // of an animation, so that its feet count
        if (!state.playing)
            return;
        const uint8_t what = Field<uint8_t>(m, note, u"m_ID");
        if (what == kNothing)
            return m.Warn("a note about feet that says nothing");
        if (Field<float>(m, node, u"NodeTotalWeight") < kLeast)
            return;
        ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, node, u"SkelComponent"));
        if (!mesh)
            throw ScriptError("an animation without a mesh");
        ScriptObject* const who = m.Use(Field<ScriptObject*>(m, *mesh, u"Owner"));
        ScriptObject* const person = As(m, who, u"SHGame.SHPawn");
        if (person && Field<bool>(m, *person, u"m_DoNotTick")) // function 1240, 82C13420
            return;
        ScriptObject* data = m.Use(Field<ScriptObject*>(m, note, u"m_FootStepsData"));
        if (!data && person)
            data = m.Use(Field<ScriptObject*>(m, *person, u"m_FootStepsData"));
        if (what > kLands)
            return m.Warn("a note about feet that nobody knows");
        ScriptObject* const manager = state.foot_steps;
        if (!manager)
            return;
        if (what == kLeftFoot || what == kRightFoot)
            FootDown(m, state, *manager, mesh, data, what - kLeftFoot);
        else if (who && what == kBodyFalls)
            Fall(m, state, *manager, *who);
        else if (who)
            Land(m, state, *manager, *who, data);
    }

    void BeginWetSteps(ScriptMachine& m, ScriptObject& manager, ScriptObject& person, ScriptObject& kit)
    {
        constexpr uint8_t kNoGround = 255;
        NewRecord(m, manager, Field<ScriptObject*>(m, person, u"Mesh"), kNoGround, 1, Kit(Inside(m, kit, u"m_Wet"))).Get<int32_t>(u"m_Flags") |= 1;
    }
}
