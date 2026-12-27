#pragma once
// What the files about the nodes of an animation tree share.

#include "sequences.h"

namespace Native
{
    constexpr float kUnseen = 0x1.4f8b58p-17f; // 0.00001: a node that counts less does not count

    // A node's children, whose list does not change its size while one of these is used.
    class Children
    {
    public:
        Children(ScriptMachine& m, ScriptObject& node) : m_machine(m), m_node(node), m_list(Field<ScriptArray>(m, node, u"Children")) {}
        int32_t Count() const { return m_list.count; }
        Members operator[](int32_t i) const
        {
            if (i < 0 || i >= m_list.count)
                throw ScriptError("a node of an animation tree without the child that it needs");
            return InList(m_machine, m_node, u"Children", m_list, i);
        }
        ScriptObject*& Node(int32_t i) const { return (*this)[i].Get<ScriptObject*>(u"Anim"); }
        float& Weight(int32_t i) const { return (*this)[i].Get<float>(u"Weight"); }

    private:
        ScriptMachine& m_machine;
        ScriptObject& m_node;
        const ScriptArray& m_list;
    };

    // Whether a node keeps step with others: it is in one of its tree's groups.
    inline bool InGroup(ScriptMachine& m, ScriptObject& node) { return !(Field<ScriptName>(m, node, u"SynchGroupName") == ScriptName{}); }
}
