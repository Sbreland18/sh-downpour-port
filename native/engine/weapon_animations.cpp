#include "weapon_animations.h"

#include "animation_stages.h"
#include "animations.h"
#include "bone_meshes.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <climits>

namespace Native
{
    using namespace Steps;

    std::vector<ScriptObject*> SetsForItem(ScriptMachine& m, ScriptObject& cache, const std::u16string& name)
    {
        std::vector<ScriptObject*> found;
        const ScriptArray& known = Field<ScriptArray>(m, cache, u"m_ItemRecords");
        for (int32_t i = 0; i < known.count; i++)
        {
            const Members one = InList(m, cache, u"m_ItemRecords", known, i);
            if (Folded(one.Get<std::u16string>(u"m_ItemID")) != Folded(name))
                continue;
            const ScriptArray& sets = one.Get<ScriptArray>(u"m_AnimSets");
            for (int32_t k = 0; k < sets.count; k++)
                if (ScriptObject* const set = At(sets, k); set && std::ranges::find(found, set) == found.end())
                    found.push_back(set);
            break;
        }
        return found; // (the original writes to its log that the player has none for this one)
    }
    namespace
    {
        constexpr uint32_t kOtherWeapon = 64, kAdditions = 1024; // what a state may forbid

        ScriptName Named(ScriptMachine& m, const char16_t* text) { return { m.World().Names().Index(text), 0 }; }
        void Empty(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }
        void AddOnce(ScriptMachine& m, ScriptObject& mesh, ScriptObject* set)
        {
            const ScriptArray& all = Field<ScriptArray>(m, mesh, u"AnimSets");
            for (int32_t i = 0; i < all.count; i++)
                if (At(all, i) == set)
                    return;
            Append(m, mesh, u"AnimSets", set);
        }

        void AddCached(ScriptMachine& m, ScriptObject& cache, ScriptObject& mesh, const std::u16string& name)
        {
            for (ScriptObject* const set : SetsForItem(m, cache, name))
                AddOnce(m, mesh, set);
        }

        // Function 328 of each node that is ticked: what it plays comes from the new sets.
        void Renew(ScriptMachine& m, EngineState& state, ScriptObject& mesh, const char16_t* list)
        {
            for (int32_t i = 0; i < Field<ScriptArray>(m, mesh, list).count; i++)
                if (ScriptObject* node = At(Field<ScriptArray>(m, mesh, list), i))
                    RenewNode(m, state, mesh, *node);
                else
                    throw ScriptError("a mesh ticks a node that is not there");
        }

        // 82BB0880: a weapon and those that it counts as, the nearest first
        void Kinds(ScriptMachine& m, ScriptObject& table, ScriptName name, std::vector<ScriptName>& all)
        {
            if (std::find(all.begin(), all.end(), name) != all.end())
                return;
            all.push_back(name);
            const ScriptArray& rows = Field<ScriptArray>(m, table, u"AnimSetTable");
            for (int32_t i = 0; i < rows.count; i++)
                if (const Members row = InList(m, table, u"AnimSetTable", rows, i); row.Get<ScriptName>(u"Weapon") == name)
                    if (const ScriptName parent = row.Get<ScriptName>(u"ParentWeapon"); !(parent == ScriptName{}))
                        Kinds(m, table, parent, all);
        }

        // 82BB0768: the animations for a weapon, after those for what it counts as
        void AddKinds(ScriptMachine& m, ScriptObject& table, ScriptName name, ScriptObject& mesh, std::vector<ScriptName>& known)
        {
            if (std::find(known.begin(), known.end(), name) != known.end())
                return;
            known.push_back(name);
            const ScriptArray& rows = Field<ScriptArray>(m, table, u"AnimSetTable");
            for (int32_t i = 0; i < rows.count; i++)
            {
                const Members row = InList(m, table, u"AnimSetTable", rows, i);
                if (row.Get<ScriptName>(u"Weapon") != name)
                    continue;
                if (const ScriptName parent = row.Get<ScriptName>(u"ParentWeapon"); parent != ScriptName{})
                    AddKinds(m, table, parent, mesh, known);
                if (ScriptObject* set = row.Get<ScriptObject*>(u"AnimSet"))
                    AddOnce(m, mesh, set);
            }
        }
    }

    ScriptName WeaponName(ScriptMachine& m, ScriptObject* item)
    {
        if (!item)
            return {};
        ScriptObject* const what = Field<ScriptObject*>(m, *item, u"m_Definition");
        if (!what)
            throw ScriptError("a thing without a description");
        return m.NameFrom(Inside(m, *what, u"m_Data").Get<std::u16string>(u"m_ID"));
    }

    void SetWeapon(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName name, bool force)
    {
        ScriptName& now = Field<ScriptName>(m, mesh, u"ActualWeaponName");
        if (!force && name == now)
            return;
        if (IsForbidden(m, mesh, kOtherWeapon))
        {
            Field<ScriptName>(m, mesh, u"RequestedWeaponName") = name, Field<bool>(m, mesh, u"bRequestedWeaponName") = true;
            return;
        }
        now = name;
        ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
        if (!person || !Field<ScriptObject*>(m, mesh, u"WeaponAnimSetsClass"))
            return;

        Empty(m, mesh, u"AnimSets");
        ScriptObject* const model = m.DefaultObject(m.World().Refer(person->type->id.package, person->type->id.object));
        if (ScriptObject* own = model ? As(m, Field<ScriptObject*>(m, *model, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent") : nullptr)
            for (int32_t i = 0; i < Field<ScriptArray>(m, *own, u"AnimSets").count; i++)
                AddOnce(m, mesh, At(Field<ScriptArray>(m, *own, u"AnimSets"), i));
        if (state.animations)
        {
            const bool armed = !(name == ScriptName{});
            const int32_t before = Field<ScriptArray>(m, mesh, u"AnimSets").count;
            AddCached(m, *state.animations, mesh, armed ? m.World().Names().Text(name) : u"NoWeapon");
            if (armed && Field<ScriptArray>(m, mesh, u"AnimSets").count == before)
                AddCached(m, *state.animations, mesh, u"DefaultWeapon");
        }
        Renew(m, state, mesh, u"AnimTickArray");
        Renew(m, state, mesh, u"AnimAlwaysTickArray");
        if (!IsForbidden(m, mesh, kAdditions))
            if (ScriptObject* branch = AnyBranchNamed(m, mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, state, *branch, 0, 0.0f, true, true, false);
        SetLeftHand(m, mesh, true, false);
    }

    void SetDeathAnimations(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptName name)
    {
        ScriptObject* const cls = Field<ScriptObject*>(m, mesh, u"WeaponAnimSetsDeathClass");
        if (!cls)
            return;
        ScriptObject* const table = m.DefaultObject(cls);
        if (!table)
            throw ScriptError("a kind of weapon animations without a description");
        const int32_t before = Field<ScriptArray>(m, mesh, u"AnimSets").count;
        std::vector<ScriptName> known;
        AddKinds(m, *table, name == ScriptName{} ? Named(m, u"NoWeapon") : name, mesh, known);
        if (Field<ScriptArray>(m, mesh, u"AnimSets").count == before)
        {
            known.clear();
            AddKinds(m, *table, Named(m, u"DefaultWeapon"), mesh, known);
        }
        Renew(m, state, mesh, u"AnimTickArray");
    }

    bool KnowsWeapon(ScriptMachine& m, ScriptObject& mesh, ScriptName name)
    {
        ScriptObject* const cls = Field<ScriptObject*>(m, mesh, u"WeaponAnimSetsClass");
        ScriptObject* const table = cls ? m.DefaultObject(cls) : nullptr;
        const ScriptArray* const rows = table ? &Field<ScriptArray>(m, *table, u"AnimSetTable") : nullptr;
        for (int32_t i = 0; rows && i < rows->count; i++)
            if (InList(m, *table, u"AnimSetTable", *rows, i).Get<ScriptName>(u"Weapon") == name)
                return true;
        return false;
    }

    ScriptName SwapAnimation(ScriptMachine& m, ScriptObject& mesh, ScriptName from, ScriptName to)
    {
        ScriptObject* const cls = Field<ScriptObject*>(m, mesh, u"WeaponAnimSetsClass");
        if (!cls)
            return {};
        ScriptObject* const table = m.DefaultObject(cls);
        if (!table)
            throw ScriptError("a kind of weapon animations without a description");
        const auto kinds = [&](ScriptName name) {
            std::vector<ScriptName> all;
            Kinds(m, *table, name == ScriptName{} ? Named(m, u"NoWeapon") : name, all);
            return all;
        };
        const std::vector<ScriptName> sources = kinds(from), ends = kinds(to);
        ScriptName best;
        int32_t least = INT_MAX;
        const ScriptArray& rows = Field<ScriptArray>(m, *table, u"AnimNameTable");
        for (int32_t i = rows.count; i-- > 0 && least;) // of those that fit equally well, the last
        {
            const Members row = InList(m, *table, u"AnimNameTable", rows, i);
            const auto a = std::find(sources.begin(), sources.end(), row.Get<ScriptName>(u"SrcWeapon")), b = std::find(ends.begin(), ends.end(), row.Get<ScriptName>(u"DstWeapon"));
            if (a == sources.end() || b == ends.end() || *a == ScriptName{} || *b == ScriptName{})
                continue;
            if (const int32_t far_off = int32_t(a - sources.begin()) + int32_t(b - ends.begin()); far_off < least)
                least = far_off, best = row.Get<ScriptName>(u"AnimName");
        }
        return best;
    }

    void SetSequenceFrom(ScriptMachine& m, EngineState& state, ScriptObject& node, ScriptName name, const ScriptArray* sets)
    {
        ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
        if (!mesh)
            return;
        std::vector<ScriptObject*> usual, only;
        const auto read = [](const ScriptArray& all, std::vector<ScriptObject*>& to) {
            for (int32_t i = 0; i < all.count; i++)
                to.push_back(At(all, i));
        };
        const auto write = [&](const std::vector<ScriptObject*>& all) {
            ScriptArray& to = Field<ScriptArray>(m, *mesh, u"AnimSets");
            ResizeArray(ElementOf(m, *mesh, u"AnimSets"), to, int32_t(all.size()));
            std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(to.data));
        };
        if (sets)
            read(*sets, only);
        const bool others = std::any_of(only.begin(), only.end(), [](ScriptObject* one) { return one != nullptr; });
        if (others)
            read(Field<ScriptArray>(m, *mesh, u"AnimSets"), usual), write(only);
        SetSequence(m, state, node, name);
        BeginNode(m, state, node);
        if (others)
            write(usual);
    }
}
