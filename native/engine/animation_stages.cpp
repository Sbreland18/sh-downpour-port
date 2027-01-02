#include "animation_stages.h"

#include "animation_nodes.h"
#include "animation_poses.h"
#include "animation_turns.h"
#include "animations.h"
#include "character_parts.h"
#include "character_states.h"
#include "poses.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <functional>

namespace Native
{
    using namespace Steps;
    namespace
    {
        Members Child(ScriptMachine& m, ScriptObject& node, int32_t i) { return InList(m, node, u"Children", Field<ScriptArray>(m, node, u"Children"), i); }
        int32_t Count(ScriptMachine& m, ScriptObject& node, const char16_t* list) { return Field<ScriptArray>(m, node, list).count; }
        void Resize(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t count) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), count); }

        // ---- Nodes that hear when their branch begins to play (function 8 of OurGameAnim.AnimNodeInterface) ----

        // 82A8DA70: turning on the spot. The first child stands; two each turn to a side, by a quarter and by half of a whole turn. The two next to the angle play mixed.
        void BeginTurnOnSpot(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            constexpr double kQuarter = 0x1.921fb54442d18p+0, kPerQuarter = 0x1.45f306dc9c883p-1, kPerHalf = 0x1.45f306dc9c883p-2; // pi / 2, 2 / pi, 1 / pi
            constexpr int32_t kAll = 5;
            const Children children(m, node);
            if (children.Count() < kAll)
                throw ScriptError("a node that turns without all of its animations");
            const auto weight = [&](int32_t i) -> float& { return children[i].Get<float>(u"Weight"); };
            const auto sequence_at = [&](int32_t i) { return As(m, children.Node(i), u"Engine.AnimNodeSequence"); };
            Field<Quaternion>(m, node, u"AccRootRotation") = Field<Quaternion>(m, node, u"AccBlendedRootRotation") = { 0, 0, 0, 1 };
            const bool takes_root = !Field<bool>(m, node, u"bProcessTurnNodeExists");
            for (int32_t i = 0; i < kAll; i++)
            {
                weight(i) = 0.0f;
                ScriptObject* const one = sequence_at(i); // 82A8D8A8
                if (!one)
                    continue;
                uint8_t *const moves = &Field<uint8_t>(m, *one, u"RootBoneOption"), *const turns = &Field<uint8_t>(m, *one, u"RootRotationOption");
                for (size_t k = 0; k < 3; k++)
                    moves[k] = takes_root ? 2 : 0, turns[k] = takes_root ? (k == 2 ? 2 : 1) : 0;
                ForgetPose(m, *one);
                if (Is(m, *one, u"OurGameAnim.AnimNodeCustomSequence"))
                    Field<bool>(m, *one, u"bTickWhenZeroWeight") = Field<bool>(m, *one, u"bStopTickingOnStop") = true;
                Field<ScriptName>(m, *one, u"SynchGroupName") = {};
            }

            // Where to, as the person sees it
            Vector to;
            ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            if (ScriptObject* person = mesh ? Field<ScriptObject*>(m, *mesh, u"Owner") : nullptr)
            {
                const Vector& way = Field<Vector>(m, node, u"TurnDirection");
                Vector flat{ way.x, way.y, 0.0f };
                if (const float squared = MulAdd(way.x, way.x, way.y * way.y); squared == 1.0f)
                    flat.z = way.z;
                else
                {
                    const float scale = squared < 0x1.5798eep-27f ? 0.0f : float(1.0 / std::sqrt(double(squared)));
                    flat = { way.x * scale, way.y * scale, 0.0f };
                }
                const auto row = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {}).m;
                to = { MulAdd(row[0][0], flat.x, MulAdd(row[0][2], flat.z, row[0][1] * flat.y)), MulAdd(row[1][1], flat.y, MulAdd(row[1][2], flat.z, row[1][0] * flat.x)), 0.0f };
            }
            const float angle = float(Atan2(double(to.y), double(to.x)));

            const auto play = [&](ScriptObject& one, float rate) { PlayAnimation(m, state, one, false, rate, 0.0f); };
            const auto mix = [&](int32_t first, int32_t second, double part) { // a quarter or half with standing
                weight(first) = 1.0f - float(part), weight(second) = float(part);
                for (const int32_t i : { first, second })
                    if (ScriptObject* one = sequence_at(i))
                        play(*one, 1.0f);
            };
            const bool right = angle > 0.0f;
            const double far = right ? double(angle) : -double(angle);
            const int32_t quarter = right ? 3 : 1, half = right ? 4 : 2;
            if (far < kQuarter)
                return mix(0, quarter, far * kPerQuarter);
            if (!Field<bool>(m, node, u"bBlend90and180"))
                return mix(0, half, far * kPerHalf);
            // Two turns together, so that both take the same time
            const float part = float((far - kQuarter) * kPerQuarter);
            weight(quarter) = 1.0f - part, weight(half) = part;
            ScriptObject *const one = sequence_at(quarter), *const other = sequence_at(half);
            if (!one || !other)
                return;
            const auto lasts = [&](ScriptObject* sequence) {
                const float rate = Field<float>(m, *sequence, u"RateScale");
                return double(rate) > 0x1.5798ee2308c3ap-27 ? Field<float>(m, *sequence, u"SequenceLength") / rate : 0.0f;
            };
            ScriptObject *const a = Field<ScriptObject*>(m, *one, u"AnimSeq"), *const b = Field<ScriptObject*>(m, *other, u"AnimSeq");
            if (!a || !b)
                return;
            const float time = MulAdd(lasts(b) - lasts(a), part, lasts(a));
            if (!(double(time) > 0x1.5798ee2308c3ap-27))
                return;
            play(*one, 1.0f / time * lasts(a)), play(*other, 1.0f / time * lasts(b));
        }
    }

    // Function 312 of a node: all animations below it begin again. 824E7C60, 824ED458
    void PlayAll(ScriptMachine& m, EngineState& state, ScriptObject& node)
    {
        if (Is(m, node, u"Engine.AnimNodeSequence"))
            PlayAnimation(m, state, node, Field<bool>(m, node, u"bLooping"), Field<float>(m, node, u"Rate"), 0.0f);
        else if (Is(m, node, u"Engine.AnimNodeBlendBase"))
            for (int32_t i = 0; i < Count(m, node, u"Children"); i++)
                if (ScriptObject* one = Child(m, node, i).Get<ScriptObject*>(u"Anim"))
                    PlayAll(m, state, *one);
    }

    namespace
    {
        bool Shorten(Vector& v) // 82343A08: to a length of 1
        {
            const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
            if (!(square > 1.0e-8f))
                return false;
            const float by = float(1.0 / std::sqrt(double(square)));
            v = { v.x * by, v.y * by, v.z * by };
            return true;
        }

        // 82BF4C58: towards the target of an attack, or where somebody looks or goes. The first child stands; two each turn to a side, by a quarter and by half of a whole turn.
        void BeginTurnToTarget(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            constexpr int32_t kAll = 5;
            const Children children(m, node);
            if (children.Count() < kAll)
                throw ScriptError("a node that turns to a target without all of its animations");
            for (int32_t i = 0; i < kAll; i++)
                children.Weight(i) = 0.0f;
            ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            ScriptObject* const person = mesh ? As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), u"SHGame.SHPawn") : nullptr;
            if (!person)
                throw ScriptError("a node that turns nobody to a target");

            const auto attack_with = [&](int32_t status) -> ScriptObject* { // 82C03460
                const ScriptArray& all = Field<ScriptArray>(m, *person, u"m_ActiveActions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* one = As(m, m.Use(At(all, i)), u"SHGame.PawnActionAttack"); one && Field<int32_t>(m, *one, u"m_Status") == status)
                        return one;
                return nullptr;
            };
            ScriptObject* attack = attack_with(2);
            if (!attack)
                attack = attack_with(1);
            Vector to;
            if (attack && Field<ScriptObject*>(m, *attack, u"m_Target"))
            {
                const Vector at = Persons::AimOf(m, state, *attack), &from = Field<Vector>(m, *person, u"Location");
                to = { at.x - from.x, at.y - from.y, at.z - from.z };
            }
            else if (attack)
                to = Persons::Ahead(Field<Rotator>(m, *person, u"Rotation"));
            else if (const uint8_t kind = Field<uint8_t>(m, node, u"TurnToTargetType"); kind < 2)
                to = Field<Vector>(m, *person, kind == 0 ? u"LookDirection" : +u"MoveVelocity");
            else
                throw ScriptError("a node that turns to an unknown kind of target");
            if (Shorten(to))
            {
                const Quaternion turn = ToQuaternion(Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {})); // 8234FF90
                to = Turned({ -turn.x, -turn.y, -turn.z, turn.w }, to);
                to.z = 0.0f;
                Shorten(to);
            }

            const bool right = to.y >= 0.0f, quarter = !(to.x < 0.0f) && !(to.x > 1.0f);
            const float part = quarter ? LessMul(float(Cos(double(float(Acos(double(to.x))) * 2.0f))), 0.5f, 0.5f) : LessMul(to.x, 0.5f, 0.5f);
            const int32_t chosen = (right ? 3 : 1) + (quarter ? 0 : 1);
            children.Weight(0) = 1.0f - part, children.Weight(chosen) = part;
            ScriptObject* const one = children.Node(chosen);
            if (!one)
                throw ScriptError("a node that turns to a target without an animation for it");
            PlayAll(m, state, *one);
        }

        void BranchPlays(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            if (Is(m, node, u"SHGame.AnimNodeTurnToTarget"))
                return BeginTurnToTarget(m, state, node);
            if (Is(m, node, u"OurGameAnim.AnimNodeBlendTurn"))
                return BeginTurnOnSpot(m, state, node);
            if (Is(m, node, u"OurGameAnim.AnimNodeProcessTurn")) // 82A93338: from how the skeleton rests
            {
                ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
                if (!mesh)
                    throw ScriptError("a node that turns nobody");
                BoneAtom& before = Field<BoneAtom>(m, node, u"PreviousRootAtom");
                before = SkeletonOf(state, Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")).rest.at(0), before.scale = 1.0f;
                Field<Quaternion>(m, node, u"AccRootRotation") = Field<Quaternion>(m, node, u"AccBlendedRootRotation") = { 0, 0, 0, 1 };
                return;
            }
            if (Is(m, node, u"OurGameAnim.AnimNodeBlendRandom")) // 82A8D368
                return ChooseRandom(m, state, node, Field<int32_t>(m, node, u"ActiveChildIndex"), Field<bool>(m, node, u"bAutomaticSequenceNodesPlay"));
            if (Is(m, node, u"OurGameAnim.AnimNodeBlendSequence")) // 82A8D858
                return ChooseChild(m, state, node, 0, Field<float>(m, node, u"BlendTime"));
            if (Is(m, node, u"SHGame.AnimNodeStrafeByDirection")) // 82A0BD40
                return;
            const std::u16string& kind = m.Program().Path(m.Use(&node)->type->id);
            throw NotWritten("a node that is told when its branch plays: " + std::string(kind.begin(), kind.end()));
        }

        // The mesh of a state, if its person is there.
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& state, const char16_t* person)
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            ScriptObject* const mesh = stage ? As(m, Field<ScriptObject*>(m, *stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent") : nullptr;
            return mesh && As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), person) ? mesh : nullptr;
        }

    }

    void JoinState(ScriptMachine& m, ScriptObject& state, ScriptObject& stage)
    {
        Field<ScriptObject*>(m, state, u"m_AnimStageNode") = &stage; // 82A9C250
        if (Is(m, state, u"OurGameAnim.AnimStateTransition")) // 82A9D468
            Field<ScriptObject*>(m, state, u"m_PrevState") = nullptr;
        if (!Is(m, state, u"OurGameAnim.AnimStateVolatile")) // 82A9DE90: as many of all as there are ways out
            return;
        const auto fit = [&](const char16_t* list) { Resize(m, state, list, Count(m, state, u"m_OutputStates")); };
        fit(u"m_SupportedRequest");
        for (int32_t i = Count(m, state, u"m_OutputStates"); i-- > 0;)
            if (!At(Field<ScriptArray>(m, state, u"m_OutputStates"), i))
                for (const char16_t* list : { u"m_SupportedRequest", u"m_OutputStates" })
                    RemoveFromArray(ElementOf(m, state, list), Field<ScriptArray>(m, state, list), i, 1);
        fit(u"m_OutputDrawY"), fit(u"m_OutputKnotX"), fit(u"m_OutputKnotY");
    }

    namespace
    {

        // ---- What states do when they begin (function 328) ----

        void EnterPlay(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82A9C840
        {
            bool& finished = Field<bool>(m, state, u"bAnimFinished");
            finished = true;
            ScriptObject* const mesh = MeshOf(m, state, u"Engine.Pawn");
            if (!mesh)
                return;
            ScriptObject &person = *Field<ScriptObject*>(m, *mesh, u"Owner"), &stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (const ScriptName name = Field<ScriptName>(m, state, u"SubTreeName"); !(name == ScriptName{}))
                if (ScriptObject* const branch = Field<ScriptObject*>(m, state, u"AnimSubTreeNode") = BranchNamed(m, stage, name))
                {
                    const int32_t child = ChildNamed(m, *branch, Field<ScriptName>(m, state, u"LinkName"));
                    if (child != -1)
                    {
                        int32_t index = 0; // 82A9E528
                        while (Child(m, stage, index).Get<ScriptObject*>(u"Anim") != branch)
                            index++;
                        PlayBranch(m, engine, stage, index, child, Field<float>(m, state, u"BlendTime"), true, true, false);
                        if (!Field<bool>(m, state, u"bFinishState"))
                        {
                            const std::vector<ScriptObject*> all = NodesBelow(m, Child(m, *branch, child).Get<ScriptObject*>(u"Anim"));
                            finished = std::any_of(all.begin(), all.end(), [&](ScriptObject* one) { return one && Is(m, *one, u"Engine.AnimNodeSequence") && Field<bool>(m, *one, u"bLooping"); });
                        }
                    }
                }
            if (const uint8_t mode = Field<uint8_t>(m, state, u"CollideWorld"))
                Field<bool>(m, person, u"bCollideWorld") = mode == 1;
            if (const uint8_t mode = Field<uint8_t>(m, state, u"CollideActors"))
                Field<bool>(m, person, u"bBlockActors") = mode == 1;
            if (const uint8_t mode = Field<uint8_t>(m, state, u"RootMotionMode"); mode >= 1 && mode <= 3)
                Field<uint8_t>(m, *mesh, u"RootMotionMode") = mode == 1 ? 2 : mode == 2 ? 0 : 3;
            if (const uint8_t mode = Field<uint8_t>(m, state, u"RootMotionRotationMode"); mode == 1 || mode == 2)
                Field<uint8_t>(m, *mesh, u"RootMotionRotationMode") = mode - 1;
        }
    }

    uint32_t Forbids(ScriptMachine& m, ScriptObject& state)
    {
        const std::u16string& cls = m.Program().Path(m.Use(&state)->type->id);
        constexpr const char16_t *kThree[] = { u"SHGame.AnimStateStand", u"SHGame.AnimStateStandMiner", u"SHGame.AnimStateLocomotionStyle", u"SHGame.AnimStateMove", u"SHGame.AnimStateTurn" }, // 823D2EE8
                                 *kOne[] = { u"SHGame.AnimStateBlock", u"SHGame.AnimStateStep" }, // 82A84CA8
                                 *kNothing[] = { u"OurGameAnim.AnimStateVolatile", u"OurGameAnim.AnimStatePlay", u"SHGame.AnimStateBackgroundAdditiveDamage", u"SHGame.AnimStateMinerDamage" }; // 82882AD0
        if (const Persons::Act* act = Persons::ActOf(m, state))
            return act->forbids(m, state);
        const auto among = [&](const auto& all) { return std::any_of(std::begin(all), std::end(all), [&](const char16_t* one) { return cls == one; }); };
        if (among(kThree))
            return 3;
        if (among(kOne))
            return 1;
        if (among(kNothing))
            return 0;
        throw NotWritten("what the states of a person forbid");
    }

    void EnterState(ScriptMachine& m, EngineState& engine, ScriptObject& state)
    {
        const std::u16string& cls = m.Program().Path(m.Use(&state)->type->id);
        if (cls == u"OurGameAnim.AnimStateVolatile" || cls == u"OurGameAnim.AnimStateTransition" || cls == u"SHGame.AnimStateBackgroundAdditiveDamage" || cls == u"SHGame.AnimStateMinerDamage") // 82A0BD40
            return;
        if (cls == u"OurGameAnim.AnimStatePlay")
            return EnterPlay(m, engine, state);
        if (cls == u"SHGame.AnimStateStand")
            return EnterStand(m, engine, state);
        if (cls == u"SHGame.AnimStateStandMiner")
            return EnterStandMiner(m, engine, state);
        if (cls == u"SHGame.AnimStateMove")
            return EnterMove(m, state);
        if (cls == u"SHGame.AnimStateBlock")
            return Persons::EnterBlock(m, engine, state);
        if (const Persons::Act* act = Persons::ActOf(m, state))
            return act->enter(m, engine, state);
        throw NotWritten("the beginning of an " + std::string(cls.begin() + ptrdiff_t(cls.find(u'.') + 1), cls.end()));
    }

    ScriptObject* FirstStage(ScriptMachine& m, ScriptObject& mesh)
    {
        ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"OurGameAnim.CustomAnimTree");
        return tree && Count(m, *tree, u"Children") ? As(m, Child(m, *tree, 0).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimStageNode") : nullptr;
    }

    ScriptObject* StageBelow(ScriptMachine& m, ScriptObject& stage)
    {
        const int32_t count = Count(m, stage, u"Children");
        return count ? As(m, Child(m, stage, count - 1).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimStageNode") : nullptr;
    }

    ScriptObject* StateNow(ScriptMachine& m, ScriptObject& stage)
    {
        ScriptObject* const on_the_way = Field<ScriptObject*>(m, stage, u"m_TransitionState");
        return on_the_way ? on_the_way : Field<ScriptObject*>(m, stage, u"m_ActiveState");
    }

    uint32_t AllForbid(ScriptMachine& m, ScriptObject& mesh)
    {
        uint32_t all = 0;
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            if (ScriptObject* now = StateNow(m, *stage))
                all |= Forbids(m, *now);
        return all;
    }

    bool IsForbidden(ScriptMachine& m, ScriptObject& mesh, uint32_t what)
    {
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            if (ScriptObject* now = StateNow(m, *stage); now && Forbids(m, *now) & what)
                return true;
        return false;
    }

    ScriptObject* StyleOf(ScriptMachine& m, ScriptObject& mesh)
    {
        ScriptObject* const style = Field<ScriptObject*>(m, mesh, u"LocomotionStyle");
        return style ? m.DefaultObject(style) : nullptr;
    }

    void EachControl(ScriptMachine& m, ScriptObject& mesh, const std::function<void(ScriptObject&, ScriptName)>& what)
    {
        ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimTree");
        if (!tree)
            return;
        const ScriptArray& lists = Field<ScriptArray>(m, *tree, u"SkelControlLists");
        for (int32_t i = 0; i < lists.count; i++)
        {
            const Members list = InList(m, *tree, u"SkelControlLists", lists, i);
            for (ScriptObject* one = list.Get<ScriptObject*>(u"ControlHead"); one; one = Field<ScriptObject*>(m, *one, u"NextControl"))
                what(*one, list.Get<ScriptName>(u"BoneName"));
        }
    }

    std::vector<ScriptObject*> StatesOf(ScriptMachine& m, ScriptObject& graph, bool marks)
    {
        const int32_t tag = marks ? ++Field<int32_t>(m, graph, u"m_TraverseTag") : 0;
        std::vector<ScriptObject*> all{ &graph };
        const auto add = [&](ScriptObject* one) {
            if (one && !marks && std::find(all.begin(), all.end(), one) == all.end())
                all.push_back(one);
            else if (one && marks && Field<int32_t>(m, *one, u"m_TraverseTag") != tag)
                Field<int32_t>(m, *one, u"m_TraverseTag") = tag, all.push_back(one);
        };
        for (size_t i = 0; i < all.size(); i++)
            if (Is(m, *all[i], u"OurGameAnim.AnimStateVolatile"))
            {
                const ScriptArray& next = Field<ScriptArray>(m, *all[i], u"m_OutputStates");
                for (int32_t k = 0; k < next.count; k++)
                    add(At(next, k));
            }
            else if (Is(m, *all[i], u"OurGameAnim.AnimStateTransition"))
                add(Field<ScriptObject*>(m, *all[i], u"m_NextState"));
            else if (Is(m, *all[i], u"OurGameAnim.AnimGraph"))
                add(Field<ScriptObject*>(m, *all[i], u"m_InitialState"));
        return all;
    }

    ScriptObject* BranchNamed(ScriptMachine& m, ScriptObject& stage, ScriptName name)
    {
        for (int32_t i = 0; i < Count(m, stage, u"Children"); i++)
            if (ScriptObject* one = As(m, Child(m, stage, i).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimSubTreeNode"); one && Field<ScriptName>(m, *one, u"NodeName") == name)
                return one;
        return nullptr;
    }

    // Whether a control turns the head to what its person looks at
    bool TurnsHead(ScriptMachine& m, ScriptObject& control)
    {
        return Is(m, control, u"Engine.SkelControlLookAt") && !(Is(m, control, u"SHGame.SHSkelControlLookAt") && Field<bool>(m, control, u"bIgnoredByHandleLookingFunction"));
    }

    void SetControl(ScriptMachine& m, ScriptObject& control, bool on)
    {
        for (ScriptObject* one = &control; one; one = Field<bool>(m, *one, u"bPropagateSetActive") ? Field<ScriptObject*>(m, *one, u"NextControl") : nullptr)
        {
            float &strength = Field<float>(m, *one, u"ControlStrength"), &left = Field<float>(m, *one, u"BlendTimeToGo");
            const float target = Field<float>(m, *one, u"StrengthTarget") = on ? 1.0f : 0.0f;
            left = std::fabs(target - strength) * Field<float>(m, *one, on ? u"BlendInTime" : u"BlendOutTime");
            if (!(left > 0.0f))
                strength = target, left = 0.0f;
        }
    }

    void SetLeftHand(ScriptMachine& m, ScriptObject& mesh, bool on, bool force)
    {
        if (!force && IsForbidden(m, mesh, 512))
            return;
        if (on)
        {
            on = false;
            if (ScriptObject* person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn"))
                if (ScriptObject* inventory = Field<ScriptObject*>(m, *person, u"m_InventoryController"))
                    if (const ScriptArray& points = Field<ScriptArray>(m, *inventory, u"m_AttachPoints"); points.count > 0)
                        if (ScriptObject* weapon = InList(m, *inventory, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Weapon"))
                        {
                            ScriptObject* const spec = Field<ScriptObject*>(m, *weapon, u"m_WeaponSpec");
                            if (!spec)
                                throw ScriptError("a weapon without a description");
                            const uint8_t use = Inside(m, *spec, u"m_20Animation").Get<uint8_t>(u"m_UseIK"); // 1: only while aiming, 2: always
                            on = use == 2 || (use == 1 && Field<bool>(m, mesh, u"bIsAiming"));
                        }
            if (ScriptObject* style = StyleOf(m, mesh))
                on = on && !Field<bool>(m, *style, u"bNoLeftHandIK");
        }
        bool& now = Field<bool>(m, mesh, u"bIsLeftHandIK");
        if (!force && on == now)
            return;
        const ScriptName hand{ m.World().Names().Index(u"LeftHandIK"), 0 };
        EachControl(m, mesh, [&](ScriptObject& one, ScriptName) {
            if (Field<ScriptName>(m, one, u"ControlName") == hand)
                SetControl(m, one, on);
        });
        now = on;
    }

    void LetLook(ScriptMachine& m, ScriptObject& mesh, bool force)
    {
        if (!force)
        {
            if (Field<bool>(m, mesh, u"bReverseCamera"))
            {
                Field<bool>(m, mesh, u"bIsLookingOld") = true;
                return;
            }
            if (ScriptObject* style = StyleOf(m, mesh); style && !Field<bool>(m, *style, u"bLooking"))
                return;
            if (IsForbidden(m, mesh, 2048))
                return;
        }
        EachControl(m, mesh, [&](ScriptObject& one, ScriptName) {
            if (TurnsHead(m, one))
                SetControl(m, one, true);
        });
        Field<bool>(m, mesh, u"bIsLooking") = true;
    }

    void StopLooking(ScriptMachine& m, ScriptObject& mesh)
    {
        if (Field<bool>(m, mesh, u"bReverseCamera"))
        {
            Field<bool>(m, mesh, u"bIsLookingOld") = false;
            return;
        }
        EachControl(m, mesh, [&](ScriptObject& one, ScriptName) {
            if (TurnsHead(m, one))
                SetControl(m, one, false);
        });
        Field<bool>(m, mesh, u"bIsLooking") = false;
    }

    void PlayBranch(ScriptMachine& m, EngineState& state, ScriptObject& stage, int32_t index, int32_t child, float seconds, bool plays, bool anew, bool exact)
    {
        if (index < 0 || index >= Count(m, stage, u"Children"))
            return;
        ScriptObject* const branch = As(m, Child(m, stage, index).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimSubTreeNode");
        if (!branch || child < 0 || child >= Count(m, *branch, u"Children"))
            return;
        const ScriptArray& infos = Field<ScriptArray>(m, *branch, u"SubTreeInfos");
        const bool described = child < infos.count;
        const auto info = [&] { return InList(m, *branch, u"SubTreeInfos", infos, child); };
        if (!exact && described && info().Get<float>(u"BlendTime") > 0.0f)
            seconds = info().Get<float>(u"BlendTime");
        if (ScriptObject* first = Child(m, *branch, child).Get<ScriptObject*>(u"Anim"))
            for (ScriptObject* one : NodesBelow(m, first))
            {
                if (Is(m, *one, u"Engine.AnimNodeSequence"))
                {
                    if (plays)
                    {
                        const bool loops = Field<bool>(m, *one, u"bLooping"), goes_on = loops && !anew;
                        const float before = Field<float>(m, *one, u"PreviousTime");
                        PlayAnimation(m, state, *one, loops, Field<float>(m, *one, u"Rate"), goes_on ? Field<float>(m, *one, u"CurrentTime") : 0.0f);
                        if (goes_on)
                            Field<float>(m, *one, u"PreviousTime") = before;
                    }
                    if (ScriptObject* sequence = Field<ScriptObject*>(m, *one, u"AnimSeq"); sequence && !exact)
                    {
                        const ScriptArray& all = Field<ScriptArray>(m, *sequence, u"MetaData");
                        for (int32_t i = 0; i < all.count; i++)
                            if (ScriptObject* data = As(m, At(all, i), u"OurGameAnim.AnimMetaData_SetBlendTime"))
                                seconds = Field<float>(m, *data, u"BlendTime");
                    }
                }
                if (m.Program().Implements(m.Use(one)->type->id, m.Program().Find(u"OurGameAnim.AnimNodeInterface")))
                    BranchPlays(m, state, *one);
            }

        const ScriptArray& active = Field<ScriptArray>(m, stage, u"ActiveChild");
        const auto entry = [&](int32_t i) { return InList(m, stage, u"ActiveChild", active, i); };
        if (active.count)
            if (const Members last = entry(active.count - 1); last.Get<int32_t>(u"Index") == index && last.Get<int32_t>(u"LinkIndex") == child)
                if (last.Get<float>(u"TargetWeight") > 0.0f || (described && info().Get<bool>(u"bAdditiveBlend")))
                {
                    // It is on its way already, or on its way out.
                    if (!(last.Get<float>(u"TargetWeight") > 0.0f))
                        last.Get<float>(u"TargetWeight") = 1.0f;
                    last.Get<float>(u"BlendTime") = (1.0f - last.Get<float>(u"BlendWeight")) * seconds;
                    return;
                }
        if (active.count >= 4) // the oldest has to go soon
            entry(active.count - 4).Get<float>(u"TargetWeight") = 0.0f, entry(active.count - 4).Get<float>(u"BlendTime") = entry(active.count - 4).Get<float>(u"BlendWeight") * 0.2f;
        Resize(m, stage, u"ActiveChild", active.count + 1);
        const Members added = entry(active.count - 1);
        added.Get<int32_t>(u"Index") = index, added.Get<int32_t>(u"LinkIndex") = child;
        added.Get<float>(u"BlendTime") = seconds, added.Get<float>(u"BlendWeight") = 0.0f, added.Get<float>(u"TargetWeight") = 1.0f;
        added.Get<uint8_t>(u"BlendType") = described ? info().Get<uint8_t>(u"BlendType") : Field<uint8_t>(m, *branch, u"BlendType");
        Field<int32_t>(m, *branch, u"ActiveChildIndex") = child;
    }

    void PlayOnBranch(ScriptMachine& m, EngineState& state, ScriptObject& branch, int32_t child, float seconds, bool plays, bool anew, bool exact)
    {
        ScriptObject* const stage = FirstAbove(m, branch);
        if (!stage || !Is(m, *stage, u"OurGameAnim.AnimStageNode"))
            return;
        for (int32_t i = Count(m, *stage, u"Children"); i-- > 0;)
            if (Child(m, *stage, i).Get<ScriptObject*>(u"Anim") == &branch)
                return PlayBranch(m, state, *stage, i, child, seconds, plays, anew, exact);
    }

    ScriptObject* StageNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
    {
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            if (Field<ScriptName>(m, *stage, u"NodeName") == name)
                return stage;
        return nullptr;
    }

    std::optional<BoneAtom> StoredBone(ScriptMachine& m, ScriptObject& stage, ScriptName bone)
    {
        const ScriptArray& kept = Field<ScriptArray>(m, stage, u"BonesToStore");
        for (int32_t i = 0; i < kept.count; i++)
            if (const Members one = InList(m, stage, u"BonesToStore", kept, i); one.Get<ScriptName>(u"BoneName") == bone)
                return one.Get<BoneAtom>(u"BoneAtom");
        return std::nullopt;
    }

    ScriptObject* AnyBranchNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
    {
        for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
            if (ScriptObject* branch = BranchNamed(m, *stage, name))
                return branch;
        return nullptr;
    }

    int32_t ChildNamed(ScriptMachine& m, ScriptObject& branch, ScriptName name, bool else_first)
    {
        int32_t child = Count(m, branch, u"Children") - 1;
        if (else_first && name == ScriptName{})
            return child < 0 ? -1 : 0;
        while (child >= 0 && !(Child(m, branch, child).Get<ScriptName>(u"Name") == name && Child(m, branch, child).Get<ScriptObject*>(u"Anim")))
            child--;
        return child;
    }

    ScriptObject* LastBranch(ScriptMachine& m, ScriptObject& stage)
    {
        const ScriptArray& active = Field<ScriptArray>(m, stage, u"ActiveChild");
        const int32_t index = active.count ? InList(m, stage, u"ActiveChild", active, active.count - 1).Get<int32_t>(u"Index") : -1;
        return index >= 0 && index < Count(m, stage, u"Children") ? As(m, Child(m, stage, index).Get<ScriptObject*>(u"Anim"), u"Engine.AnimNodeBlendBase") : nullptr;
    }

    void FadeStage(ScriptMachine& m, ScriptObject& stage, float seconds)
    {
        if (const float own = Field<float>(m, stage, u"FadeOutTime"); own > 0x1.5798ee2308c3ap-27)
            seconds = own;
        const ScriptArray& active = Field<ScriptArray>(m, stage, u"ActiveChild");
        for (int32_t i = 0; i < active.count; i++)
        {
            const Members one = InList(m, stage, u"ActiveChild", active, i);
            float &left = one.Get<float>(u"BlendTime"), &wanted = one.Get<float>(u"TargetWeight");
            left = wanted > 0.0f || left - seconds >= 0.0f ? seconds : left;
            wanted = 0.0f;
        }
    }

    void TickStage(ScriptMachine& m, const EngineState& state, ScriptObject& stage, float seconds)
    {
        struct Active
        {
            int32_t branch, child;
            uint8_t type;
        };
        const Children branches(m, stage);
        const ScriptArray& active = Field<ScriptArray>(m, stage, u"ActiveChild");
        const auto entry = [&](int32_t i) { return InList(m, stage, u"ActiveChild", active, i); };
        const auto read = [&](int32_t i) { return Active{ entry(i).Get<int32_t>(u"Index"), entry(i).Get<int32_t>(u"LinkIndex"), entry(i).Get<uint8_t>(u"BlendType") }; };
        const auto branch_at = [&](int32_t i) -> ScriptObject& {
            ScriptObject* const one = As(m, branches.Node(i), u"Engine.AnimNodeBlendBase");
            return one ? *one : throw ScriptError("a stage whose branch is none");
        };
        // 82A9ACF8. `least`: it may count for more already.
        const auto set = [&](const Active& one, float weight, bool least) {
            const Children children(m, branch_at(one.branch));
            if (weight > 0.0f && weight < 1.0f)
                weight = Eased(weight, one.type);
            float& now = children.Weight(one.child);
            now = least && now - weight >= 0.0f ? now : weight;
            bool counts = weight > 0.0f;
            for (int32_t i = 0; !counts && i < children.Count(); i++)
                counts = children.Weight(i) > 0.0f;
            branches.Weight(one.branch) = counts ? 1.0f : 0.0f;
        };
        const auto remove = [&](int32_t from, int32_t count) { // 82A9AA30
            if (from >= active.count)
                return;
            count = std::min(count, active.count - from);
            for (int32_t i = 0; i < count; i++)
            {
                const Active one = read(from + i);
                if (from == 0)
                    set(one, 0.0f, false);
                if (one.branch < 0 || one.branch >= branches.Count() || !As(m, branches.Node(one.branch), u"OurGameAnim.AnimSubTreeNode"))
                    continue;
                ScriptObject& branch = *branches.Node(one.branch);
                const ScriptArray& infos = Field<ScriptArray>(m, branch, u"SubTreeInfos");
                if (one.child < 0 || one.child >= infos.count || !InList(m, branch, u"SubTreeInfos", infos, one.child).Get<bool>(u"bClearSeqWhenNotUsed"))
                    continue;
                bool again = false;
                for (int32_t k = from + i + 1; k < active.count; k++)
                    again |= read(k).branch == one.branch && read(k).child == one.child;
                if (!again && Children(m, branch).Node(one.child))
                    for (ScriptObject* node : NodesBelow(m, Children(m, branch).Node(one.child)))
                        if (Is(m, *node, u"Engine.AnimNodeSequence"))
                            SetSequence(m, state, *node, {});
            }
            RemoveFromArray(ElementOf(m, stage, u"ActiveChild"), Field<ScriptArray>(m, stage, u"ActiveChild"), from, count);
        };

        ScriptObject* const above = FirstAbove(m, stage);
        if (!above)
            throw ScriptError("a stage that is in no tree");
        const bool lowest = Is(m, *above, u"OurGameAnim.CustomAnimTree"); // nothing is below it, so that its first branch counts whole
        for (int32_t i = 0; i < active.count; i++)
            branches.Weight(read(i).branch) = 0.0f, Children(m, branch_at(read(i).branch)).Weight(read(i).child) = 0.0f;
        for (int32_t i = 0; i < active.count; i++)
        {
            float &left = entry(i).Get<float>(u"BlendTime"), &weight = entry(i).Get<float>(u"BlendWeight");
            const float wanted = entry(i).Get<float>(u"TargetWeight");
            if (left < seconds)
            {
                weight = wanted, left = 0.0f;
                if (!(wanted > 0.0f))
                {
                    remove(i--, 1);
                    continue;
                }
                if (i > 0)
                {
                    // The original goes on with what is now in the place where this one was.
                    const Active there = read(i + i < active.count ? i + i : i);
                    remove(0, i);
                    i = 0;
                    set(there, 1.0f, true);
                }
                else
                    set(read(i), 1.0f, true);
                continue;
            }
            const float rate = (wanted - weight) / left;
            left = left - seconds;
            weight = MulAdd(rate, seconds, weight);
            set(read(i), i == 0 && lowest ? 1.0f : weight, true);
        }
        if (const int32_t last = branches.Count() - 1; last >= 0 && As(m, branches.Node(last), u"OurGameAnim.AnimStageNode"))
            branches.Weight(last) = 1.0f;
        PassWeights(m, stage);
    }

    void StartStage(ScriptMachine& m, EngineState& engine, ScriptObject& mesh, ScriptObject& stage)
    {
        StartAnyNode(m, mesh, stage);
        for (const char16_t* one : { u"m_ActiveState", u"m_TransitionState", u"m_PendingState", u"m_PreviousState", u"m_ActiveAction" })
            Field<ScriptObject*>(m, stage, one) = nullptr;
        Resize(m, stage, u"ActiveChild", 0);
        if (ScriptObject* graph = Field<ScriptObject*>(m, stage, u"m_AnimGraph"))
        {
            for (ScriptObject* one : StatesOf(m, *graph))
                JoinState(m, *one, stage);
            ScriptObject* const first = Field<ScriptObject*>(m, *graph, u"m_InitialState");
            if (As(m, first, u"OurGameAnim.AnimStateVolatile"))
            {
                Field<ScriptObject*>(m, stage, u"m_ActiveState") = first;
                EnterState(m, engine, *first);
            }
            else if (As(m, first, u"OurGameAnim.AnimStateTransition"))
            {
                Field<ScriptObject*>(m, stage, u"m_TransitionState") = first;
                Field<ScriptObject*>(m, stage, u"m_PendingState") = As(m, Field<ScriptObject*>(m, *first, u"m_NextState"), u"OurGameAnim.AnimStateVolatile");
                EnterState(m, engine, *first);
            }
        }
        for (int32_t i = 0; i < Count(m, stage, u"Children"); i++)
        {
            if (ScriptObject* branch = As(m, Child(m, stage, i).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimSubTreeNode"))
                for (int32_t k = 0; k < Count(m, *branch, u"Children"); k++)
                    Child(m, *branch, k).Get<float>(u"Weight") = 0.0f;
            Child(m, stage, i).Get<float>(u"Weight") = 0.0f;
        }
    }
}
