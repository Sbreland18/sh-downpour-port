#include "player_animations.h"

#include "character_parts.h"
#include "sequences.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Persons;
    namespace
    {
        constexpr const char16_t *kItems = u"m_ItemRecords", *kSets = u"m_AnimSetRecords";

        // Where something is, or where it belongs (`found` says which)
        struct Spot
        {
            int32_t at = 0;
            bool found = false;
        };
        Spot FindItem(ScriptMachine& m, ScriptObject& cache, const std::u16string& item) // 82BF6500: they are in order
        {
            const ScriptArray& all = Field<ScriptArray>(m, cache, kItems);
            int32_t low = 0, high = all.count - 1;
            while (low <= high)
            {
                const int32_t middle = (low + high) / 2;
                const std::u16string& there = InList(m, cache, kItems, all, middle).Get<std::u16string>(u"m_ItemID");
                if (const int order = CompareText(item, there); order < 0)
                    high = middle - 1;
                else if (order > 0)
                    low = middle + 1;
                else
                    return { middle, true };
            }
            return { low, false };
        }
        // 82BF6740. The original keeps them in the order of the numbers of their names, which say nothing: here a new one is the last.
        Spot FindSet(ScriptMachine& m, ScriptObject& cache, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, cache, kSets);
            for (int32_t i = 0; i < all.count; i++)
                if (InList(m, cache, kSets, all, i).Get<ScriptName>(u"m_Name").index == name.index)
                    return { i, true };
            return { all.count, false };
        }

        Members Insert(ScriptMachine& m, ScriptObject& cache, const char16_t* list, int32_t at)
        {
            ScriptArray& all = Field<ScriptArray>(m, cache, list);
            InsertInArray(ElementOf(m, cache, list), all, at, 1);
            return InList(m, cache, list, all, at);
        }
        void Remove(ScriptMachine& m, ScriptObject& cache, const char16_t* list, int32_t at)
        {
            RemoveFromArray(ElementOf(m, cache, list), Field<ScriptArray>(m, cache, list), at, 1);
        }
        ScriptName NameIn(const ScriptArray& names, int32_t i) { return reinterpret_cast<const ScriptName*>(names.data)[i]; }

        // 82BB0768: the names of the sets for a thing, those of what it counts as first
        void SetsFor(ScriptMachine& m, ScriptObject& table, ScriptName thing, std::vector<ScriptName>& seen, std::vector<ScriptName>& sets)
        {
            if (std::ranges::count(seen, thing))
                return;
            seen.push_back(thing);
            const ScriptArray& rows = Field<ScriptArray>(m, table, u"AnimSetTable");
            for (int32_t i = 0; i < rows.count; i++)
            {
                const Members row = InList(m, table, u"AnimSetTable", rows, i);
                if (!(row.Get<ScriptName>(u"Weapon") == thing))
                    continue;
                if (const ScriptName parent = row.Get<ScriptName>(u"ParentWeapon"); !(parent == ScriptName{}))
                    SetsFor(m, table, parent, seen, sets);
                if (const ScriptName set = row.Get<ScriptName>(u"AnimSetName"); !(set == ScriptName{}))
                    sets.push_back(set);
            }
        }

        ScriptObject& Usual(ScriptMachine& m, const char16_t* cls) { return *m.DefaultObject(ClassObject(m, m.Program().Find(cls))); }

        // 82BF6418: something else needs what is there already
        void HoldAgain(ScriptMachine& m, ScriptObject& cache, int32_t at, uint8_t priority)
        {
            const Members item = InList(m, cache, kItems, Field<ScriptArray>(m, cache, kItems), at);
            const bool first = ++item.Get<int32_t>(u"m_RefCount") == 1;
            if (!first && (item.Get<int32_t>(u"m_ToLoad") == 0 || priority <= item.Get<uint8_t>(u"m_Priority")))
                return;
            item.Get<uint8_t>(u"m_Priority") = priority;
            const ScriptArray& names = item.Get<ScriptArray>(u"m_AnimSetNames");
            for (int32_t i = names.count; i-- > 0;)
            {
                const Spot spot = FindSet(m, cache, NameIn(names, i));
                if (!spot.found)
                    throw ScriptError("animations that nobody wrote down");
                const Members set = InList(m, cache, kSets, Field<ScriptArray>(m, cache, kSets), spot.at);
                if (first)
                    set.Get<int32_t>(u"m_RefCount")++;
                set.Get<uint8_t>(u"m_Priority") = std::max(set.Get<uint8_t>(u"m_Priority"), priority);
            }
            Field<bool>(m, cache, u"m_Dirty") = true;
        }

        // 82BF6258: the first that needs it
        void HoldFirst(ScriptMachine& m, EngineState& state, ScriptObject& cache, int32_t at, const std::u16string& id, uint8_t priority)
        {
            std::vector<ScriptName> seen, sets;
            SetsFor(m, Usual(m, u"SHGame.WeaponAnimSetsPlayer"), m.NameFrom(id), seen, sets); // 82BF5ED0
            const int32_t count = int32_t(sets.size());

            const Members item = Insert(m, cache, kItems, at);
            item.Get<std::u16string>(u"m_ItemID") = id, item.Get<uint8_t>(u"m_Priority") = priority;
            item.Get<int32_t>(u"m_RefCount") = 1, item.Get<int32_t>(u"m_ToLoad") = count;
            ScriptArray &names = item.Get<ScriptArray>(u"m_AnimSetNames"), &ready = item.Get<ScriptArray>(u"m_AnimSets");
            ResizeArray(item.ElementOf(u"m_AnimSetNames"), names, count), ResizeArray(item.ElementOf(u"m_AnimSets"), ready, count);
            std::ranges::copy(sets, reinterpret_cast<ScriptName*>(names.data));

            for (int32_t i = count; i-- > 0;)
            {
                const Spot spot = FindSet(m, cache, sets[size_t(i)]);
                const Members set = spot.found ? InList(m, cache, kSets, Field<ScriptArray>(m, cache, kSets), spot.at) : Insert(m, cache, kSets, spot.at);
                ScriptObject*& animations = set.Get<ScriptObject*>(u"m_AnimSet");
                if (spot.found)
                {
                    set.Get<int32_t>(u"m_RefCount")++;
                    if (!animations)
                        set.Get<uint8_t>(u"m_Priority") = std::max(set.Get<uint8_t>(u"m_Priority"), priority);
                }
                else // 82BF65F0
                {
                    set.Get<ScriptName>(u"m_Name") = sets[size_t(i)], set.Get<int32_t>(u"m_RefCount") = 1, set.Get<uint8_t>(u"m_Priority") = priority;
                    animations = state.animations_in_memory ? state.animations_in_memory(m.World().Names().Text(sets[size_t(i)])) : nullptr;
                    if (!animations)
                        Field<bool>(m, cache, u"m_Dirty") = true;
                }
                if (animations)
                    reinterpret_cast<ScriptObject**>(ready.data)[i] = animations, item.Get<int32_t>(u"m_ToLoad")--;
            }
        }

        void Hold(ScriptMachine& m, EngineState& state, ScriptObject& cache, const std::u16string& id, uint8_t priority)
        {
            if (const Spot spot = FindItem(m, cache, id); spot.found)
                HoldAgain(m, cache, spot.at, priority);
            else
                HoldFirst(m, state, cache, spot.at, id, priority);
        }

        void LetGo(ScriptMachine& m, ScriptObject& cache, const std::u16string& id) // 82BF60D0
        {
            const Spot spot = FindItem(m, cache, id);
            if (!spot.found)
                return; // the original notes it in its log
            const Members item = InList(m, cache, kItems, Field<ScriptArray>(m, cache, kItems), spot.at);
            if (--item.Get<int32_t>(u"m_RefCount") > 0)
                return;
            const float period = Field<float>(m, cache, u"m_CleanupPeriod");
            const bool at_once = !(period > 0.0f);
            const ScriptArray& names = item.Get<ScriptArray>(u"m_AnimSetNames");
            for (int32_t i = names.count; i-- > 0;)
            {
                const Spot set = FindSet(m, cache, NameIn(names, i));
                if (!set.found)
                    throw ScriptError("animations that nobody wrote down");
                if (--InList(m, cache, kSets, Field<ScriptArray>(m, cache, kSets), set.at).Get<int32_t>(u"m_RefCount") == 0 && at_once)
                    Remove(m, cache, kSets, set.at);
            }
            if (at_once)
            {
                Remove(m, cache, kItems, spot.at);
                if (Field<ScriptArray>(m, cache, kSets).count == 0)
                    Field<bool>(m, cache, u"m_Dirty") = false;
            }
            else if (float& left = Field<float>(m, cache, u"m_Time2Cleanup"); !(left > 0.0f))
                left = period;
        }

        void GiveToItems(ScriptMachine& m, ScriptObject& cache, ScriptName set, ScriptObject* animations) // 82BF6B70: to the things that wait for it
        {
            const ScriptArray& items = Field<ScriptArray>(m, cache, kItems);
            for (int32_t k = 0; k < items.count; k++)
            {
                const Members item = InList(m, cache, kItems, items, k);
                const ScriptArray& names = item.Get<ScriptArray>(u"m_AnimSetNames");
                for (int32_t n = 0; n < names.count && item.Get<int32_t>(u"m_ToLoad") > 0; n++)
                    if (NameIn(names, n) == set)
                    {
                        reinterpret_cast<ScriptObject**>(item.Get<ScriptArray>(u"m_AnimSets").data)[n] = animations, item.Get<int32_t>(u"m_ToLoad")--;
                        break;
                    }
            }
        }

        // What some things are called while they are switched off, which has animations of its own; "" if there is no such name
        std::u16string OtherName(ScriptMachine& m, const std::u16string& item)
        {
            ScriptObject& table = Usual(m, u"SHGame.GadgetSwitchTable");
            const ScriptName name = m.NameFrom(item);
            const ScriptArray& all = Field<ScriptArray>(m, table, u"GadgetNames");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, table, u"GadgetNames", all, i); one.Get<ScriptName>(u"Enabled") == name)
                {
                    const ScriptName other = one.Get<ScriptName>(u"Disabled");
                    return other == ScriptName{} ? std::u16string() : m.World().Names().Text(other);
                }
            return {};
        }
    }

    void HoldAnimations(ScriptMachine& m, EngineState& state, const std::u16string& item, uint8_t priority)
    {
        if (!state.animations || item.empty())
            return;
        Hold(m, state, *state.animations, item, priority);
        if (const std::u16string other = OtherName(m, item); !other.empty())
            Hold(m, state, *state.animations, other, priority);
    }

    void LetGoOfAnimations(ScriptMachine& m, EngineState& state, const std::u16string& item)
    {
        if (!state.animations || item.empty())
            return;
        LetGo(m, *state.animations, item);
        if (const std::u16string other = OtherName(m, item); !other.empty())
            LetGo(m, *state.animations, other);
    }

    void FindAnimations(ScriptMachine& m, EngineState& state)
    {
        ScriptObject& cache = *state.animations;
        const ScriptArray& sets = Field<ScriptArray>(m, cache, kSets);
        for (int32_t i = 0; i < sets.count && state.animations_in_memory; i++)
        {
            const Members set = InList(m, cache, kSets, sets, i);
            const ScriptName name = set.Get<ScriptName>(u"m_Name");
            ScriptObject*& animations = set.Get<ScriptObject*>(u"m_AnimSet");
            if (animations || set.Get<bool>(u"m_NotFound") || !(animations = state.animations_in_memory(m.World().Names().Text(name))))
                continue;
            GiveToItems(m, cache, name, animations);
        }
    }

    void TickAnimations(ScriptMachine& m, EngineState& state, float seconds)
    {
        ScriptObject& cache = *state.animations;
        ScriptArray &sets = Field<ScriptArray>(m, cache, kSets), &items = Field<ScriptArray>(m, cache, kItems);
        if (float& left = Field<float>(m, cache, u"m_Time2Cleanup"); left > 0.0f && !((left -= seconds) > 0.0f)) // 82BF56B8
        {
            for (int32_t i = items.count; i-- > 0;)
                if (InList(m, cache, kItems, items, i).Get<int32_t>(u"m_RefCount") == 0)
                    Remove(m, cache, kItems, i);
            for (int32_t i = sets.count; i-- > 0;)
                if (InList(m, cache, kSets, sets, i).Get<int32_t>(u"m_RefCount") == 0)
                    Remove(m, cache, kSets, i);
            if (sets.count == 0)
                Field<bool>(m, cache, u"m_Dirty") = false;
        }
        if (Field<bool>(m, cache, u"m_Loading") || !Field<bool>(m, cache, u"m_Dirty"))
            return;
        // One after the other: the most urgent, and of these the one that most things need
        std::optional<Members> next;
        for (int32_t i = 0; i < sets.count; i++)
        {
            const Members set = InList(m, cache, kSets, sets, i);
            if (set.Get<ScriptObject*>(u"m_AnimSet") || set.Get<bool>(u"m_NotFound") || set.Get<int32_t>(u"m_RefCount") <= 0)
                continue;
            const auto wish = [](const Members& one) { return std::pair(one.Get<uint8_t>(u"m_Priority"), one.Get<int32_t>(u"m_RefCount")); };
            if (!next || wish(set) > wish(*next))
                next.emplace(set);
        }
        if (!next)
            return;
        const auto file = [&m](ScriptName name) { // "Package.Set" lies in Package_SF
            const std::u16string whole = m.World().Names().Text(name);
            return whole.substr(0, whole.find(u'.')) + u"_SF";
        };
        const std::u16string package = file(next->Get<ScriptName>(u"m_Name"));
        Field<bool>(m, cache, u"m_Loading") = true;
        Field<float>(m, cache, u"m_LoadTime") = Field<float>(m, *Steps::WorldInfo(state), u"RealTimeSeconds");
        Field<bool>(m, cache, u"m_Dirty") = false;
        if (!state.load_package)
            throw NotWritten("animations that are not loaded yet");
        state.load_package(package, [&m, &state, package, file](ScriptObject* loaded) { // 82BF67E8
            if (!state.animations)
                return;
            ScriptObject& cache = *state.animations;
            Field<bool>(m, cache, u"m_Loading") = false, Field<bool>(m, cache, u"m_Dirty") = true;
            float& took = Field<float>(m, cache, u"m_LoadTime");
            took = Field<float>(m, *Steps::WorldInfo(state), u"RealTimeSeconds") - took;
            if (!loaded)
                return;
            const ScriptArray& sets = Field<ScriptArray>(m, cache, kSets);
            for (int32_t i = 0; i < sets.count; i++)
            {
                const Members set = InList(m, cache, kSets, sets, i);
                const ScriptName name = set.Get<ScriptName>(u"m_Name");
                ScriptObject*& animations = set.Get<ScriptObject*>(u"m_AnimSet");
                if (animations || CompareText(file(name), package) != 0)
                    continue;
                const std::u16string whole = m.World().Names().Text(name);
                animations = state.animations_in_memory ? state.animations_in_memory(whole.substr(whole.rfind(u'.') + 1)) : nullptr;
                if (animations)
                    GiveToItems(m, cache, name, animations);
                else
                    set.Get<bool>(u"m_NotFound") = true;
            }
        });
    }

    void RenewAnimations(ScriptMachine& m, EngineState& state)
    {
        ScriptObject& cache = *state.animations;
        Field<bool>(m, cache, u"m_Dirty") = Field<bool>(m, cache, u"m_Loading") = false;
        Field<float>(m, cache, u"m_Time2Cleanup") = -1.0f;
        for (const char16_t* const list : { kItems, kSets })
            ResizeArray(ElementOf(m, cache, list), Field<ScriptArray>(m, cache, list), 0);
        ScriptObject& usual = Usual(m, u"SHGame.WeaponAnimSetsPlayer");
        const ScriptArray& rows = Field<ScriptArray>(m, usual, u"AnimSetTable");
        for (int32_t i = 0; i < rows.count; i++)
            if (const Members row = InList(m, usual, u"AnimSetTable", rows, i); row.Get<ScriptObject*>(u"AnimSet"))
                Hold(m, state, cache, m.World().Names().Text(row.Get<ScriptName>(u"Weapon")), 2);
    }
}
