#include "animation_stages.h"

#include "animation_nodes.h"
#include "animation_poses.h"
#include "animation_turns.h"
#include "animations.h"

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

        // The mesh of a state, if its person is there.
        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& state, const char16_t* person)
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            ScriptObject* const mesh = stage ? As(m, Field<ScriptObject*>(m, *stage, u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent") : nullptr;
            return mesh && As(m, Field<ScriptObject*>(m, *mesh, u"Owner"), person) ? mesh : nullptr;
        }

        // Function 304 of a state
        void Join(ScriptMachine& m, ScriptObject& state, ScriptObject& stage)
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

        // Function 404 of a state: what else the person may not do meanwhile, a bit for each thing.
        uint32_t Forbids(ScriptMachine& m, ScriptObject& state)
        {
            const std::u16string& cls = m.Program().Path(m.Use(&state)->type->id);
            constexpr const char16_t *kThree[] = { u"SHGame.AnimStateStand", u"SHGame.AnimStateLocomotionStyle", u"SHGame.AnimStateMove", u"SHGame.AnimStateTurn" }, // 823D2EE8
                                     *kOne[] = { u"SHGame.AnimStateLocomotion", u"SHGame.AnimStateBlock", u"SHGame.AnimStatePush", u"SHGame.AnimStateStep", u"SHGame.AnimStateWeaponChange" }, // 82A84CA8
                                     *kNothing[] = { u"OurGameAnim.AnimStateVolatile", u"OurGameAnim.AnimStatePlay" }; // 82882AD0
            const auto among = [&](const auto& all) { return std::any_of(std::begin(all), std::end(all), [&](const char16_t* one) { return cls == one; }); };
            if (among(kThree))
                return 3;
            if (among(kOne))
                return 1;
            if (among(kNothing))
                return 0;
            throw NotWritten("what the states of a person forbid");
        }
        bool IsForbidden(ScriptMachine& m, ScriptObject& mesh, uint32_t what) // 82BB3DD8
        {
            ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"OurGameAnim.CustomAnimTree");
            const auto stage_at = [&](ScriptObject& node, int32_t i) { return As(m, Child(m, node, i).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimStageNode"); };
            for (ScriptObject* stage = tree && Count(m, *tree, u"Children") ? stage_at(*tree, 0) : nullptr; stage; stage = Count(m, *stage, u"Children") ? stage_at(*stage, Count(m, *stage, u"Children") - 1) : nullptr)
            {
                ScriptObject* now = Field<ScriptObject*>(m, *stage, u"m_TransitionState");
                now = now ? now : Field<ScriptObject*>(m, *stage, u"m_ActiveState");
                if (now && Forbids(m, *now) & what)
                    return true;
            }
            return false;
        }

        // Which of the ways of walking a mesh has, as its description says; null if it has none.
        ScriptObject* StyleOf(ScriptMachine& m, ScriptObject& mesh)
        {
            ScriptObject* const style = Field<ScriptObject*>(m, mesh, u"LocomotionStyle");
            return style ? m.DefaultObject(style) : nullptr;
        }

        void EachControl(ScriptMachine& m, ScriptObject& mesh, const std::function<void(ScriptObject&)>& what)
        {
            ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimTree");
            if (!tree)
                return;
            const ScriptArray& lists = Field<ScriptArray>(m, *tree, u"SkelControlLists");
            for (int32_t i = 0; i < lists.count; i++)
                for (ScriptObject* one = InList(m, *tree, u"SkelControlLists", lists, i).Get<ScriptObject*>(u"ControlHead"); one; one = Field<ScriptObject*>(m, *one, u"NextControl"))
                    what(*one);
        }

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
        // The person is moved by what the root bone does.
        void MoveByRoot(ScriptMachine& m, ScriptObject& mesh) { Field<uint8_t>(m, mesh, u"RootMotionMode") = 3, Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = 1; }
        ScriptName StandName(ScriptMachine& m) { return { m.World().Names().Index(u"Stand"), 0 }; }

        // Both below begin with a stage that has no action to do.
        void EnterStand(ScriptMachine& m, ScriptObject& state) // 82BE89E0
        {
            Inside(m, state, u"StandTurnInfo").Get<uint8_t>(u"TurnState") = 0;
            Field<bool>(m, state, u"bTurnEndNotify") = false, Field<float>(m, state, u"PawnMovingTime") = 0.0f;
            ScriptObject* const mesh = MeshOf(m, state, u"SHGame.SHPawn");
            if (!mesh)
                return;
            Field<ScriptObject*>(m, state, u"StandTreeNode") = BranchNamed(m, *Field<ScriptObject*>(m, state, u"m_AnimStageNode"), StandName(m));
            MoveByRoot(m, *mesh);
            if (ScriptObject* body = As(m, Field<ScriptObject*>(m, *Field<ScriptObject*>(m, *mesh, u"Owner"), u"Mesh"), u"SHGame.SHAnimSkelMeshComponent"))
                SetLeftHand(m, *body, true, false);
        }
        void EnterLocomotion(ScriptMachine& m, ScriptObject& state) // 82BD6FE8
        {
            ScriptObject* const mesh = MeshOf(m, state, u"SHGame.SHPawn");
            if (!mesh || !Is(m, *mesh, u"SHGame.SHAnimSkelMeshComponent"))
                return;
            ScriptObject& person = *Field<ScriptObject*>(m, *mesh, u"Owner");
            struct Bits
            {
                uint32_t high, low;
            };
            Bits& states = Field<Bits>(m, person, u"m_PawnState");
            const ObjectVariable& data = *person.type->by_name.at({ m.World().Names().Index(u"m_PawnStateData"), 0 });
            const auto set = [&](uint32_t which, bool on) { // 82C1A808, 82C1A738
                uint32_t& half = which < 32 ? states.low : states.high;
                half = on ? half | 1u << (which & 31) : half & ~(1u << (which & 31));
                *reinterpret_cast<ScriptObject**>(person.data + data.offset + which * data.element_size) = nullptr;
            };
            for (uint32_t which : { 19u, 20u, 21u, 22u })
                set(which, false);
            const uint8_t now = Field<uint8_t>(m, state, u"PawnState");
            if (now == 11 || now >= 64)
                throw NotWritten("a person who begins in a special state");
            set(now, true);
            Field<ScriptObject*>(m, state, u"LocomotionTreeNode") = BranchNamed(m, *Field<ScriptObject*>(m, state, u"m_AnimStageNode"), Field<ScriptName>(m, state, u"m_Name"));
            MoveByRoot(m, *mesh);
            LetLook(m, *mesh, false);
            Field<uint8_t>(m, state, u"LocomotionState") = 0, Field<ScriptObject*>(m, state, u"AttackAction") = nullptr;
            Field<bool>(m, state, u"CanChangeState") = Field<bool>(m, state, u"ShouldClearPawnState") = true;
        }
        void Enter(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            const std::u16string& cls = m.Program().Path(m.Use(&state)->type->id);
            if (cls == u"OurGameAnim.AnimStateVolatile" || cls == u"OurGameAnim.AnimStateTransition") // 82A0BD40
                return;
            if (cls == u"OurGameAnim.AnimStatePlay")
                return EnterPlay(m, engine, state);
            if (cls == u"SHGame.AnimStateStand")
                return EnterStand(m, state);
            if (cls == u"SHGame.AnimStateLocomotion")
                return EnterLocomotion(m, state);
            throw NotWritten("the beginning of an " + std::string(cls.begin() + ptrdiff_t(cls.find(u'.') + 1), cls.end()));
        }
    }

    std::vector<ScriptObject*> StatesOf(ScriptMachine& m, ScriptObject& graph)
    {
        const int32_t tag = ++Field<int32_t>(m, graph, u"m_TraverseTag");
        std::vector<ScriptObject*> all{ &graph };
        const auto add = [&](ScriptObject* one) {
            if (one && Field<int32_t>(m, *one, u"m_TraverseTag") != tag)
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
        EachControl(m, mesh, [&](ScriptObject& one) {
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
        EachControl(m, mesh, [&](ScriptObject& one) {
            if (Is(m, one, u"Engine.SkelControlLookAt"))
                throw NotWritten("a control that turns the head");
        });
        Field<bool>(m, mesh, u"bIsLooking") = true;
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
                    throw NotWritten("a node that is told when its branch plays");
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

    void PlayOnBranch(ScriptMachine& m, EngineState& state, ScriptObject& branch, int32_t child, float seconds)
    {
        ScriptObject* const stage = FirstAbove(m, branch);
        if (!stage || !Is(m, *stage, u"OurGameAnim.AnimStageNode"))
            return;
        for (int32_t i = Count(m, *stage, u"Children"); i-- > 0;)
            if (Child(m, *stage, i).Get<ScriptObject*>(u"Anim") == &branch)
                return PlayBranch(m, state, *stage, i, child, seconds, true, true, false);
    }

    ScriptObject* StageNamed(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
    {
        ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"OurGameAnim.CustomAnimTree");
        const auto stage_at = [&](ScriptObject& node, int32_t i) { return As(m, Child(m, node, i).Get<ScriptObject*>(u"Anim"), u"OurGameAnim.AnimStageNode"); };
        for (ScriptObject* stage = tree && Count(m, *tree, u"Children") ? stage_at(*tree, 0) : nullptr; stage; stage = Count(m, *stage, u"Children") ? stage_at(*stage, Count(m, *stage, u"Children") - 1) : nullptr)
            if (Field<ScriptName>(m, *stage, u"NodeName") == name)
                return stage;
        return nullptr;
    }

    int32_t ChildNamed(ScriptMachine& m, ScriptObject& branch, ScriptName name)
    {
        int32_t child = Count(m, branch, u"Children") - 1;
        if (name == ScriptName{})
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

    void TickStage(ScriptMachine& m, ScriptObject& stage, float seconds)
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
                            SetSequence(m, *node, {});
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
                Join(m, *one, stage);
            ScriptObject* const first = Field<ScriptObject*>(m, *graph, u"m_InitialState");
            if (As(m, first, u"OurGameAnim.AnimStateVolatile"))
            {
                Field<ScriptObject*>(m, stage, u"m_ActiveState") = first;
                Enter(m, engine, *first);
            }
            else if (As(m, first, u"OurGameAnim.AnimStateTransition"))
            {
                Field<ScriptObject*>(m, stage, u"m_TransitionState") = first;
                Field<ScriptObject*>(m, stage, u"m_PendingState") = As(m, Field<ScriptObject*>(m, *first, u"m_NextState"), u"OurGameAnim.AnimStateVolatile");
                Enter(m, engine, *first);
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
