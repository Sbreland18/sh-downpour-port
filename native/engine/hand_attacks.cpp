#include "hand_attacks.h"

#include "aims.h"
#include "animation_stages.h"
#include "character_parts.h"
#include "components.h"
#include "hands.h"
#include "pickups.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr float kGravity = -750.0f; // -31877:-13396

        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name)
        {
            ScriptObject* const one = m.Use(Field<ScriptObject*>(m, o, name));
            if (!one)
                throw ScriptError("an attack without something that it needs");
            return *one;
        }

        Vector UnitOf(const Vector& v, float squared)
        {
            if (squared == 1.0f)
                return v;
            if (squared < 0x1.5798eep-27f)
                return {};
            const float scale = float(1.0 / std::sqrt(double(squared)));
            return { v.x * scale, v.y * scale, v.z * scale };
        }

        // 82A02848: a direction near another one, by chance. `spread` at a distance of 100.
        Vector Near(ScriptMachine& m, const Vector& way, float spread)
        {
            const float up = float(Atan2(way.z, std::sqrt(MulAdd(way.x, way.x, way.y * way.y)))), around = float(Atan2(way.x, way.y));
            const float most = float(Atan2(spread, 100.0));
            const auto chance = [&] { return MulSub(float(m.random.Next()), 0x1.0002p-15f, 0.5f); };
            const float turned = MulAdd(chance(), most, around), raised = MulAdd(chance(), most, up);
            const float flat = float(Cos(raised));
            const float x = float(Sin(turned)) * flat, y = float(Cos(turned)) * flat;
            return { x, y, float(Sin(raised)) };
        }

        // ---- How a throw reaches its target ----

        // 82BB37D0: how fast a bone moves in the animation that its mesh plays now, over the last four hundredths of a second
        Vector SpeedOfBone(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, const char16_t* bone, float time)
        {
            ScriptObject* const tree = As(m, m.Use(Field<ScriptObject*>(m, mesh, u"Animations")), u"OurGameAnim.CustomAnimTree");
            const ScriptArray* const children = tree ? &Field<ScriptArray>(m, *tree, u"Children") : nullptr;
            ScriptObject* const stage = children && children->count > 0 ? As(m, m.Use(InList(m, *tree, u"Children", *children, 0).Get<ScriptObject*>(u"Anim")), u"OurGameAnim.AnimStageNode") : nullptr;
            ScriptObject* const branch = stage ? As(m, LastBranch(m, *stage), u"OurGameAnim.AnimSubTreeNode") : nullptr;
            if (!branch)
                return {};
            const ScriptArray& above = Field<ScriptArray>(m, *branch, u"ParentNodes");
            ScriptObject* const over = above.count > 0 ? As(m, m.Use(At(above, 0)), u"OurGameAnim.AnimStageNode") : nullptr;
            const int32_t child = Field<int32_t>(m, *branch, u"ActiveChildIndex");
            if (!over || LastBranch(m, *over) != branch || child == -1)
                return {};
            ScriptObject* node = nullptr;
            for (ScriptObject* one : Persons::SequencesBelow(m, *branch, child))
                if (!node || Field<float>(m, *one, u"NodeTotalWeight") > Field<float>(m, *node, u"NodeTotalWeight"))
                    node = one;
            ScriptObject* const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
            if (!sequence)
                return {};
            const auto place = [&](float at) {
                const Matrix there = Persons::BoneAt(m, state, mesh, *node, m.NameFrom(bone), at);
                return Vector{ there.m[3][0], there.m[3][1], there.m[3][2] };
            };
            Vector last = place(time), speed;
            for (int i = 0; i < 4; i++)
            {
                const float before = time - 0.01f, length = Field<float>(m, *sequence, u"SequenceLength");
                time = before < 0.0f ? 0.0f : before >= length ? length : before;
                const Vector now = place(time);
                const auto part = [&](float a, float b) { return (a - b) * 100.0f * 0.25f; };
                speed = { speed.x + part(last.x, now.x), speed.y + part(last.y, now.y), speed.z + part(last.z, now.z) };
                last = now;
            }
            const auto& to = Field<Matrix>(m, mesh, u"LocalToWorld").m;
            const auto in_world = [&](size_t k) { return MulAdd(to[3][k], 0.0f, MulAdd(to[0][k], speed.x, MulAdd(to[2][k], speed.z, to[1][k] * speed.y))); };
            return { in_world(0), in_world(1), in_world(2) };
        }

        // 82B064D0: when and where something that flies at `speed` meets what goes from `at` with `way` in each second. This is exact only for what
        // comes straight nearer or goes straight away: the original leaves a part out of the root.
        struct Meeting
        {
            float time;
            Vector place;
        };
        std::optional<Meeting> Meet(const Vector& from, float speed, const Vector& at, const Vector& way)
        {
            const Vector off{ at.x - from.x + way.x * 0.0f, at.y - from.y + way.y * 0.0f, at.z - from.z + way.z * 0.0f };
            const float reach = MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)) * (speed * speed) * 4.0f;
            if (reach < 0.0f)
                return {};
            const float root = std::sqrt(reach);
            const float below = (MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) - speed * speed) * 2.0f;
            if (below == 0.0f)
                return {};
            const float along = MulAdd(way.x, off.x, MulAdd(way.z, off.z, way.y * off.y)), by = 1.0f / below;
            const float one = LessMul(along, 2.0f, root) * by, other = MulSub(along, -2.0f, root) * by;
            const bool more = one - other >= 0.0f;
            float time = more ? other : one;
            if (time < 0.0f)
                time = more ? one : other;
            if (time < 0.0f)
                return {};
            const float later = time + 0.0f;
            return Meeting{ time, { at.x + way.x * later, at.y + way.y * later, at.z + way.z * later } };
        }

        // 82B06620: how something has to start to come down at `to` after some time. Nothing if that is too steep.
        std::optional<Vector> Arc(const Vector& from, const Vector& to, float time)
        {
            const float back_x = from.x - to.x, back_y = from.y - to.y;
            const float flat = std::sqrt(MulAdd(back_y, back_y, back_x * back_x));
            if (!(flat > 0.0f) || !(time > 0.0f))
                return {};
            const float angle = float(Atan2(MulAdd(-kGravity * time * time, 0.5f, to.z - from.z) / flat, 1.0)); // 82FE5878 is the arc tangent of one number
            if (!(angle < 1.0f))
                return {};
            const float speed = flat / (float(Cos(angle)) * time);
            const float up = float(Sin(angle)), ahead = float(Cos(angle));
            const auto turned = Matrix::FromRotationAndOrigin(ToRotator(Persons::FlatUnit({ to.x - from.x, to.y - from.y, to.z - from.z })), {});
            const auto part = [&](size_t k) { return MulAdd(turned.m[2][k], up, MulAdd(turned.m[3][k] + turned.m[1][k], 0.0f, turned.m[0][k] * ahead)) * speed; };
            return Vector{ part(0), part(1), part(2) };
        }

        // 82AF00A0: how a thing has to start to hit what an attack is meant for: as fast as the hand moves, but in an arc
        Vector SpeedOfThrow(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& action, const Vector& from, float time)
        {
            const Vector usual = Field<Vector>(m, action, u"m_ThrowProjectileVelocity");
            const Vector hand = SpeedOfBone(m, state, mesh, u"RightHand", time);
            const float speed = std::sqrt(MulAdd(hand.z, hand.z, MulAdd(hand.x, hand.x, hand.y * hand.y)));
            Vector at = Persons::AimOf(m, state, action), way;
            if (ScriptObject* const target = m.Use(Field<ScriptObject*>(m, action, u"m_Target")))
            {
                at = Field<Vector>(m, *target, u"Location"), way = Field<Vector>(m, *target, u"Velocity");
                if (ScriptObject* const person = As(m, target, u"SHGame.SHPawn"))
                    if (Matrix weak; SocketOnMesh(m, state, Part(m, *person, u"Mesh"), u"FireAttackWeakSpot", weak))
                        at = { weak.m[3][0], weak.m[3][1], weak.m[3][2] };
            }
            const std::optional<Meeting> meeting = Meet(from, speed, at, way);
            if (!meeting)
                return usual;
            constexpr float kFarthest = 1200.0f;
            const Vector& there = meeting->place;
            const Vector off{ there.x - from.x, there.y - from.y, there.z - from.z };
            const float part = kFarthest / std::sqrt(MulAdd(off.y, off.y, MulAdd(off.z, off.z, off.x * off.x)));
            if (part < 1.0f)
                return Arc(from, { from.x + off.x * part, from.y + off.y * part, from.z + off.z * part }, part * meeting->time).value_or(usual);
            return Arc(from, there, meeting->time).value_or(usual);
        }
    }

    void ThrowWeapon(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action, float time)
    {
        const ScriptArray& points = Field<ScriptArray>(m, hands, u"m_AttachPoints");
        if (points.count < 1)
            throw ScriptError("a hand that a person does not have");
        const Members hand = InList(m, hands, u"m_AttachPoints", points, 0);
        ScriptObject* const weapon = m.Use(hand.Get<ScriptObject*>(u"m_Weapon"));
        ScriptObject* const thing = weapon ? m.Use(Field<ScriptObject*>(m, *weapon, u"m_Mesh")) : nullptr;
        if (!thing)
            return;
        LetGo(m, state, hands, 0);

        const Matrix lies = Field<Matrix>(m, *thing, u"LocalToWorld");
        const Vector from{ lies.m[3][0], lies.m[3][1], lies.m[3][2] };
        Persons::AimOf(m, state, action); // it notes where the target is
        ScriptObject &person = Part(m, hands, u"m_Pawn"), &mesh = Part(m, person, u"Mesh");
        ScriptObject* const moves = MovesOfSocket(m, mesh, hand.Get<ScriptName>(u"m_Socket"));
        const Vector exact = SpeedOfThrow(m, state, mesh, action, from, time);
        const float squared = MulAdd(exact.x, exact.x, MulAdd(exact.y, exact.y, exact.z * exact.z)), speed = std::sqrt(squared);
        const Vector way = Near(m, UnitOf(exact, squared), Inside(m, Part(m, *weapon, u"m_WeaponSpec"), u"m_30Throw").Get<float>(u"m_Dispersion"));
        Vector spin; // the original notes it in its log if nobody follows how the hand moves
        if (moves)
        {
            const Vector& of_hand = Field<Vector>(m, *moves, u"CurrAngVel");
            spin = { of_hand.x * 0.08f, of_hand.y * 0.08f, of_hand.z * 0.08f };
        }
        if (ScriptObject* const pickup = LayOut(m, state, person, *weapon, from, lies.ToRotator(), true))
            LetFly(m, state, *pickup, { way.x * speed, way.y * speed, way.z * speed }, spin);
        TellOfWeapon(m, state, person, 4, false, nullptr, 0);
    }
}
