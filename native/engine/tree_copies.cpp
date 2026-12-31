#include "tree_copies.h"

#include "animation_stages.h"
#include "animation_trees.h"
#include "sequences.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <unordered_map>

namespace Native
{
    using namespace Steps;
    namespace
    {
        using ObjectList = std::vector<ScriptObject*>;

        void Resize(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t count) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), count); }
        ObjectList All(ScriptMachine& m, ScriptObject& o, const char16_t* list) // as they are now
        {
            const ScriptArray& a = Field<ScriptArray>(m, o, list);
            auto* const first = reinterpret_cast<ScriptObject* const*>(a.data);
            return { first, first + a.count };
        }
        bool Branches(ScriptMachine& m, ScriptObject& node) { return Is(m, node, u"Engine.AnimNodeBlendBase"); }
        ScriptObject*& Child(ScriptMachine& m, ScriptObject& node, int32_t i) { return InList(m, node, u"Children", Field<ScriptArray>(m, node, u"Children"), i).Get<ScriptObject*>(u"Anim"); }
        int32_t Count(ScriptMachine& m, ScriptObject& node, const char16_t* list) { return Field<ScriptArray>(m, node, list).count; }

        // Function 420: a node and all below it, each one once. Branches of the body are taken off their stage meanwhile.
        void Gather(ScriptMachine& m, EngineState& state, ScriptObject& node, ObjectList& all) // 824E9BD0, 824EA510
        {
            const bool body = Is(m, node, u"OurGameAnim.AnimSubTreeNode"); // 82AA0658
            const auto each_free = [&](void (*what)(ScriptMachine&, ScriptObject&, int32_t)) {
                const ScriptArray& infos = Field<ScriptArray>(m, node, u"SubTreeInfos");
                for (int32_t i = Count(m, node, u"Children"); i-- > 0;)
                    if (i < infos.count && InList(m, node, u"SubTreeInfos", infos, i).Get<bool>(u"bConnectFreeInputs"))
                        what(m, node, i);
            };
            if (body)
                each_free(TakeOffStage);
            if (int32_t& tag = Field<int32_t>(m, node, u"SearchTag"); tag != state.search)
            {
                tag = state.search;
                all.push_back(&node);
                if (Branches(m, node))
                    for (int32_t i = 0; i < Count(m, node, u"Children"); i++)
                        if (ScriptObject* child = Child(m, node, i))
                            Gather(m, state, *child, all);
            }
            if (body)
                each_free(PutOnStage);
        }

        // What became of each object. Links to others stay as they are.
        class Copies
        {
        public:
            Copies(ScriptMachine& m) : m_machine(m) {}
            ScriptObject& Make(ScriptObject& from, ScriptObject* outer, bool whole)
            {
                ScriptObject& to = m_machine.CopyObject(from, outer, whole);
                m_copies[&from] = &to;
                return to;
            }
            void Follow(ScriptObject*& link) const
            {
                if (const auto it = m_copies.find(link); link && it != m_copies.end())
                    link = it->second;
            }
            // A list like that of `from`, without what has no copy
            void FollowAll(ScriptObject& to, ScriptObject& from, const char16_t* list) const
            {
                const ObjectList all = All(m_machine, from, list);
                Resize(m_machine, to, list, int32_t(all.size()));
                for (size_t i = 0; i < all.size(); i++)
                {
                    const auto it = m_copies.find(all[i]);
                    reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m_machine, to, list).data)[i] = it == m_copies.end() ? nullptr : it->second;
                }
            }

        private:
            ScriptMachine& m_machine;
            std::unordered_map<const ScriptObject*, ScriptObject*> m_copies;
        };

        // 82AA5008, 82A8AB08: the states of one stage, which belong to it from now on
        void CopyStates(ScriptMachine& m, ScriptObject& stage)
        {
            ScriptObject*& graph = Field<ScriptObject*>(m, stage, u"m_AnimGraph");
            if (!graph)
                return;
            const ObjectList states = StatesOf(m, *graph);
            Copies copies(m);
            ObjectList made;
            for (size_t i = states.size(); i-- > 0;)
            {
                ScriptObject& one = copies.Make(*states[i], &stage, true);
                // Their constructors (82BD9928 and others) forget how the person was turning.
                for (const ObjectType* t = one.type; t; t = t->parent)
                    for (const ObjectVariable& v : t->variables)
                        if (v.structure && m.Program().Path(v.structure->id) == u"SHGame.AnimStateStand.TurnInfo")
                            std::memset(one.data + v.offset, 0, v.element_size);
                made.push_back(&one);
            }
            for (ScriptObject* one : made)
                if (Is(m, *one, u"OurGameAnim.AnimGraph"))
                    copies.Follow(Field<ScriptObject*>(m, *one, u"m_InitialState"));
                else if (Is(m, *one, u"OurGameAnim.AnimStateTransition"))
                    copies.Follow(Field<ScriptObject*>(m, *one, u"m_NextState"));
                else if (Is(m, *one, u"OurGameAnim.AnimStateVolatile"))
                {
                    const ScriptArray& next = Field<ScriptArray>(m, *one, u"m_OutputStates");
                    for (int32_t i = 0; i < next.count; i++)
                        copies.Follow(reinterpret_cast<ScriptObject**>(next.data)[i]);
                }
            copies.Follow(graph);
        }
    }

    ScriptObject& CopyTree(ScriptMachine& m, EngineState& state, ScriptObject& tree, ScriptObject* outer) // 824F1BF0
    {
        Copies copies(m);
        ScriptObject& to = copies.Make(tree, outer, false);

        ObjectList nodes; // 824E9B10
        state.search++;
        Gather(m, state, tree, nodes);
        std::erase(nodes, &tree);
        ObjectList made; // 824F14D0
        for (ScriptObject* node : nodes)
            made.push_back(&copies.Make(*node, &to, true));
        for (ScriptObject* node : made)
            if (Branches(m, *node))
                for (int32_t i = 0; i < Count(m, *node, u"Children"); i++)
                    copies.Follow(Child(m, *node, i));

        ObjectList controls, made_controls; // 824F0F58, 824F1728
        const ScriptArray& lists = Field<ScriptArray>(m, tree, u"SkelControlLists");
        for (int32_t i = 0; i < lists.count; i++)
            for (ScriptObject* one = InList(m, tree, u"SkelControlLists", lists, i).Get<ScriptObject*>(u"ControlHead"); one; one = Field<ScriptObject*>(m, *one, u"NextControl"))
                if (std::find(controls.begin(), controls.end(), one) == controls.end())
                    controls.push_back(one);
        for (ScriptObject* one : controls)
            made_controls.push_back(&copies.Make(*one, &to, true));
        for (ScriptObject* one : made_controls)
            copies.Follow(Field<ScriptObject*>(m, *one, u"NextControl"));

        for (ScriptObject* shape : All(m, tree, u"RootMorphNodes")) // 824F0FF8, 824F1940
            if (shape)
                throw NotWritten("a copy of an animation tree that changes the shape of a mesh");

        copies.Follow(Child(m, to, 0));
        const ScriptArray& own_lists = Field<ScriptArray>(m, to, u"SkelControlLists");
        for (int32_t i = 0; i < own_lists.count; i++)
            copies.Follow(InList(m, to, u"SkelControlLists", own_lists, i).Get<ScriptObject*>(u"ControlHead"));
        for (size_t i = 0; i < made.size(); i++)
        {
            copies.FollowAll(*made[i], *nodes[i], u"ParentNodes");
            if (Is(m, *made[i], u"Engine.AnimNodeAimOffset")) // its function 332, 824F31A0
                throw NotWritten("a copy of an AnimNodeAimOffset");
        }

        // Function 332 of the tree, 824F0580
        const ScriptArray& groups = Field<ScriptArray>(m, to, u"AnimGroups");
        for (int32_t i = 0; i < groups.count; i++)
        {
            const Members group = InList(m, to, u"AnimGroups", groups, i);
            group.Get<ScriptObject*>(u"SynchMaster") = group.Get<ScriptObject*>(u"NotifyMaster") = nullptr;
            const ObjectVariable& list = *group.Type().by_name.at({ m.World().Names().Index(u"SeqNodes"), 0 });
            ResizeArray(*list.element, group.Get<ScriptArray>(u"SeqNodes"), 0);
        }
        copies.FollowAll(to, tree, u"AnimTickArray");
        Field<bool>(m, to, u"bParentNodeArrayBuilt") = Field<bool>(m, tree, u"bParentNodeArrayBuilt");

        // 82AA5008: the states of its stages
        if (Is(m, tree, u"OurGameAnim.CustomAnimTree"))
            for (ScriptObject* stage = Count(m, to, u"Children") ? As(m, Child(m, to, 0), u"OurGameAnim.AnimStageNode") : nullptr; stage;)
            {
                CopyStates(m, *stage);
                const int32_t count = Count(m, *stage, u"Children");
                stage = count ? As(m, Child(m, *stage, count - 1), u"OurGameAnim.AnimStageNode") : nullptr;
            }
        return to;
    }

    void DropTree(ScriptMachine& m, ScriptObject& mesh)
    {
        for (ScriptObject* node : All(m, mesh, u"AnimTickArray"))
            if (node && Is(m, *node, u"Engine.AnimNodeSequence") && Field<ScriptObject*>(m, *node, u"ActiveCameraAnimInstance"))
                throw NotWritten("the end of an animation that moves the camera"); // 824E7DE0
        Field<ScriptObject*>(m, mesh, u"Animations") = nullptr;
        Field<bool>(m, mesh, u"bAnimTreeInitialised") = false;
        for (const char16_t* list : { u"AnimTickArray", u"AnimAlwaysTickArray", u"SkelControlTickArray", u"ActiveMorphs", u"ActiveCurveMorphs" })
            Resize(m, mesh, list, 0); // and the map MorphTargetIndexMap, which no script can see
    }

    void GiveTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* tree_template)
    {
        DropTree(m, mesh);
        Field<ScriptObject*>(m, mesh, u"AnimTreeTemplate") = tree_template;
        if (tree_template)
        {
            Field<ScriptObject*>(m, mesh, u"Animations") = &CopyTree(m, state, *tree_template, &mesh);
            StartTree(m, state, mesh, true);
        }
        if (ScriptObject* owner = Field<ScriptObject*>(m, mesh, u"Owner"))
            m.Event(*owner, u"AnimTreeUpdated", &mesh);
    }

    void RegisterTrees(ScriptMachine& machine, EngineState& state)
    {
        // Function 888, 8267DAA0: the slots of its tree, in which films put their animations
        machine.Register(u"Engine.Pawn.CacheAnimNodes", [](NativeCall& call) {
            ScriptMachine& m = call.machine;
            if (ScriptObject* mesh = Field<ScriptObject*>(m, *call.self, u"Mesh"))
                for (ScriptObject* node : All(m, *mesh, u"AnimTickArray"))
                    if (!node || Is(m, *node, u"Engine.AnimNodeSlot"))
                        Append(m, *call.self, u"SlotNodes", node);
        });
        machine.Register(u"Engine.SkeletalMeshComponent.SetAnimTreeTemplate", [&state](NativeCall& call) { GiveTree(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
    }
}
