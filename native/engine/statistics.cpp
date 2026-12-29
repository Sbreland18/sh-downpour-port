#include "statistics.h"

#include "scalar_math.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kInt = 0, kFloat = 1, kText = 2, kAny = 3; // GameStats.EGameStatType; the last: whichever it is

        std::u16string TextOf(ScriptMachine& m, ScriptName name) { return m.World().Names().Text(name); }
        bool ForSeveral(ScriptMachine& m, ScriptName name) { return TextOf(m, name).find(u'*') != std::u16string::npos; } // 82B95EB8
        bool IsNone(ScriptName name) { return name.index == 0 && name.number == 0; }

        // 82B96B00
        std::optional<Members> Entry(ScriptMachine& m, ScriptObject& all, ScriptName name)
        {
            const ScriptArray &keys = Field<ScriptArray>(m, all, u"Keys"), &values = Field<ScriptArray>(m, all, u"Values");
            for (int32_t i = 0; i < keys.count; i++)
                if (reinterpret_cast<const ScriptName*>(keys.data)[i] == name)
                {
                    if (i >= values.count)
                        throw ScriptError("a statistic without its value");
                    return InList(m, all, u"Values", values, i);
                }
            return std::nullopt;
        }

        // The same, or a new one: 82B96A20
        std::optional<Members> EntryOrNew(ScriptMachine& m, ScriptObject& all, ScriptName name)
        {
            if (const auto one = Entry(m, all, name))
                return one;
            if (ForSeveral(m, name)) // the original writes to its log that this is no name for one
                return std::nullopt;
            ScriptArray &keys = Field<ScriptArray>(m, all, u"Keys"), &values = Field<ScriptArray>(m, all, u"Values");
            InsertInArray(ElementOf(m, all, u"Keys"), keys, keys.count, 1);
            reinterpret_cast<ScriptName*>(keys.data)[keys.count - 1] = name;
            InsertInArray(ElementOf(m, all, u"Values"), values, values.count, 1);
            return InList(m, all, u"Values", values, values.count - 1);
        }

        bool IsSuspended(ScriptMachine& m, ScriptObject& all) { return Field<bool>(m, all, u"bSuspended"); }
        int32_t Rounded(float value) { return WholeNumber(float(Floor(value + 0.5f))); }

        // 82B95F60: whether a name fits one with a *. The rest of the pattern may be missing at the end of the name, if the last letters looked at
        // were the same.
        bool Fits(const std::u16string& name, const std::u16string& pattern)
        {
            if (name.empty() || pattern.empty())
                return false;
            char16_t wanted = u' ', found = u' ';
            for (size_t i = 0, k = 0; k < name.size() && i < pattern.size() && wanted == found; i++, k++)
            {
                wanted = pattern[i], found = name[k];
                if (wanted != u'*' || i + 1 >= pattern.size())
                    continue;
                wanted = pattern[++i];
                while (wanted != found && ++k < name.size())
                    found = name[k];
            }
            return wanted == u'*' || wanted == found;
        }

        // 82B96890: all that fit together, each to the hundredth
        float SumOf(ScriptMachine& m, ScriptObject& all, ScriptName names)
        {
            const std::u16string text = TextOf(m, names);
            std::vector<std::u16string> patterns;
            for (size_t from = 0; from <= text.size();)
            {
                const size_t to = std::min(text.find(u'|', from), text.size());
                if (to > from)
                    patterns.push_back(text.substr(from, to - from));
                from = to + 1;
            }
            float sum = 0.0f;
            const ScriptArray& keys = Field<ScriptArray>(m, all, u"Keys");
            for (int32_t i = 0; i < keys.count; i++)
            {
                const ScriptName key = reinterpret_cast<const ScriptName*>(keys.data)[i];
                for (const std::u16string& pattern : patterns)
                    if (Fits(TextOf(m, key), pattern))
                    {
                        sum = float(Rounded(NumberOf(m, all, key) * 100.0f)) + sum;
                        break;
                    }
            }
            return sum * 0.01f;
        }

        // 82B96178
        bool Contains(ScriptMachine& m, ScriptObject& all, ScriptName name, uint8_t type)
        {
            if (ForSeveral(m, name))
                return true;
            const auto one = Entry(m, all, name);
            return one && (type == kAny || one->Get<uint8_t>(u"Type") == type);
        }

        // 82B96628
        int32_t WholeNumberOf(ScriptMachine& m, ScriptObject& all, ScriptName name)
        {
            if (ForSeveral(m, name))
                return Rounded(SumOf(m, all, name));
            const auto one = Entry(m, all, name);
            if (!one)
                return 0;
            switch (one->Get<uint8_t>(u"Type"))
            {
            case kInt: return one->Get<int32_t>(u"Int");
            case kFloat: return Rounded(one->Get<float>(u"Float"));
            case kText: return ParseInt(one->Get<std::u16string>(u"String"));
            default: return 0;
            }
        }

        std::u16string Written(float value) // "%f"
        {
            char text[64];
            std::snprintf(text, sizeof(text), "%f", double(value));
            return WideText(text);
        }

        std::u16string WordsOf(const Members& one) // 82B95D38
        {
            switch (one.Get<uint8_t>(u"Type"))
            {
            case kInt: return WideText(std::to_string(one.Get<int32_t>(u"Int")));
            case kFloat: return Written(one.Get<float>(u"Float"));
            case kText: return one.Get<std::u16string>(u"String");
            default: return {};
            }
        }

        // 82B967F0
        std::u16string WordsOf(ScriptMachine& m, ScriptObject& all, ScriptName name)
        {
            if (ForSeveral(m, name))
                return Written(SumOf(m, all, name));
            const auto one = Entry(m, all, name);
            return one ? WordsOf(*one) : std::u16string{};
        }

        // 82B962F0, 82B96278, 82B96388
        template <typename T> bool Set(ScriptMachine& m, ScriptObject& all, ScriptName name, uint8_t type, const char16_t* member, const T& value)
        {
            if (IsSuspended(m, all))
                return false;
            const auto one = EntryOrNew(m, all, name);
            if (!one)
                return false;
            one->template Get<uint8_t>(u"Type") = type;
            one->template Get<T>(member) = value;
            return true;
        }

        // 82B96408
        int32_t AddWhole(ScriptMachine& m, ScriptObject& all, ScriptName name, int32_t more, bool create = false)
        {
            const auto one = IsSuspended(m, all) ? std::nullopt : create ? EntryOrNew(m, all, name) : Entry(m, all, name);
            if (one && create)
                one->Get<uint8_t>(u"Type") = kInt;
            if (!one || one->Get<uint8_t>(u"Type") > kFloat)
                return 0;
            if (one->Get<uint8_t>(u"Type") == kFloat)
            {
                float& value = one->Get<float>(u"Float");
                value = float(more) + value;
                return Rounded(value);
            }
            int32_t& value = one->Get<int32_t>(u"Int");
            return value = int32_t(uint32_t(value) + uint32_t(more));
        }

        // 82A0E938: the first variable at the first link of that name
        ScriptObject* VariableAt(ScriptMachine& m, ScriptObject& op, const char16_t* name)
        {
            const ScriptArray& links = Field<ScriptArray>(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                if (Folded(link.Get<std::u16string>(u"LinkDesc")) != Folded(name))
                    continue;
                const ScriptArray& all = link.Get<ScriptArray>(u"LinkedVariables");
                return all.count > 0 ? At(all, 0) : nullptr;
            }
            return nullptr;
        }

        ScriptObject& TheStatistics(ScriptMachine& m, EngineState& state)
        {
            if (ScriptObject* all = Statistics(m, state))
                return *all;
            throw ScriptError("a step for the statistics without them");
        }

        // 82B97B00
        bool Read(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptName name)
        {
            ScriptObject& all = TheStatistics(m, state);
            ScriptObject* const to = Contains(m, all, name, kAny) ? VariableAt(m, op, u"Value") : nullptr;
            if (!to)
                return false;
            if (Is(m, *to, u"Engine.SeqVar_Bool"))
                Field<int32_t>(m, *to, u"bValue") = WholeNumberOf(m, all, name) != 0;
            else if (Is(m, *to, u"Engine.SeqVar_Float"))
                Field<float>(m, *to, u"FloatValue") = NumberOf(m, all, name);
            else if (Is(m, *to, u"Engine.SeqVar_Int"))
                Field<int32_t>(m, *to, u"IntValue") = WholeNumberOf(m, all, name);
            else if (Is(m, *to, u"Engine.SeqVar_String"))
                Field<std::u16string>(m, *to, u"StrValue") = WordsOf(m, all, name);
            else
                return false;
            return true;
        }

        // 82B97F20
        bool Write(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptName name)
        {
            ScriptObject* const from = VariableAt(m, op, u"Value");
            if (!from)
                return false;
            ScriptObject& all = TheStatistics(m, state);
            if (Is(m, *from, u"Engine.SeqVar_Bool"))
                Set(m, all, name, kInt, u"Int", int32_t(Field<int32_t>(m, *from, u"bValue") != 0));
            else if (Is(m, *from, u"Engine.SeqVar_Float"))
                Set(m, all, name, kFloat, u"Float", Field<float>(m, *from, u"FloatValue"));
            else if (Is(m, *from, u"Engine.SeqVar_Int"))
                Set(m, all, name, kInt, u"Int", Field<int32_t>(m, *from, u"IntValue"));
            else if (Is(m, *from, u"Engine.SeqVar_String"))
                Set(m, all, name, kText, u"String", Field<std::u16string>(m, *from, u"StrValue"));
            else
                return false;
            return true; // even if nothing is to be counted now
        }

        // 82B97D38
        bool Change(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptName name)
        {
            ScriptObject& all = TheStatistics(m, state);
            if (!Field<bool>(m, op, u"bCreateIfNeeded") && !Contains(m, all, name, kAny))
                return false;
            float by = Field<float>(m, op, u"Addend");
            if (ScriptObject* v = VariableAt(m, op, u"Addend")) // 82A0E9E0
            {
                if (Is(m, *v, u"Engine.SeqVar_Float"))
                    by = Field<float>(m, *v, u"FloatValue");
                else if (Is(m, *v, u"Engine.SeqVar_Int"))
                    by = float(Field<int32_t>(m, *v, u"IntValue"));
                else if (Is(m, *v, u"Engine.SeqVar_String"))
                    by = ParseFloat(Field<std::u16string>(m, *v, u"StrValue"));
            }
            const int32_t inputs = Links(m, op, u"InputLinks").count;
            if (inputs > 0 && HasImpulse(m, op, 0))
                ;
            else if (inputs > 1 && HasImpulse(m, op, 1))
                by = -by;
            else
                return false;
            AddToStatistic(m, all, name, by, true);
            return true;
        }
    }

    void CountOne(ScriptMachine& m, EngineState& state, const char16_t* what)
    {
        if (ScriptObject* const all = Statistics(m, state))
            AddWhole(m, *all, m.NameFrom(what), 1, true);
    }

    void CountPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, const char16_t* what, int32_t more, int32_t most)
    {
        ScriptObject* const all = Field<bool>(m, person, u"m_CountIntoStatistics") ? Statistics(m, state) : nullptr;
        if (!all)
            return;
        const std::u16string cls = m.Program().Name(person.type->id);
        std::u16string text = what;
        for (size_t at = text.find(u'*'); at != std::u16string::npos; at = text.find(u'*', at + cls.size()))
            text.replace(at, 1, cls);
        const ScriptName name = m.NameFrom(text);
        int32_t& before = state.counted[&person][name];
        if (most > 0 && before >= most)
            return;
        AddWhole(m, *all, name, more, true);
        if (most >= 0)
            before++;
    }

    ScriptObject* Statistics(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const game = Field<ScriptObject*>(m, *WorldInfo(state), u"Game");
        return game && Is(m, *game, u"SHGame.SHGameInfo") ? m.Use(Field<ScriptObject*>(m, *game, u"GameStats")) : nullptr;
    }

    void SetStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, float value) { Set(m, all, name, kFloat, u"Float", value); }

    float AddToStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, float more, bool create)
    {
        if (IsSuspended(m, all))
            return 0.0f;
        const auto one = create ? EntryOrNew(m, all, name) : Entry(m, all, name);
        if (!one)
            return 0.0f;
        uint8_t& type = one->Get<uint8_t>(u"Type");
        if (create)
            type = kFloat;
        if (type == kFloat)
        {
            float& value = one->Get<float>(u"Float");
            return value = more + value;
        }
        if (type != kInt)
            return 0.0f;
        int32_t& value = one->Get<int32_t>(u"Int");
        value = Rounded(float(value) + more);
        return float(value);
    }

    float NumberOf(ScriptMachine& m, ScriptObject& all, ScriptName name)
    {
        if (ForSeveral(m, name))
            return SumOf(m, all, name);
        const auto one = Entry(m, all, name);
        if (!one)
            return 0.0f;
        switch (one->Get<uint8_t>(u"Type"))
        {
        case kInt: return float(one->Get<int32_t>(u"Int"));
        case kFloat: return one->Get<float>(u"Float");
        case kText: return ParseFloat(one->Get<std::u16string>(u"String"));
        default: return 0.0f;
        }
    }

    bool HasStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name) { return Contains(m, all, name, kAny); }
    int32_t WholeStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name) { return WholeNumberOf(m, all, name); }
    void AddToWholeStatistic(ScriptMachine& m, ScriptObject& all, ScriptName name, int32_t more) { AddWhole(m, all, name, more, true); }

    void RecallStatistics(ScriptMachine& m, ScriptObject& all, ScriptObject& details)
    {
        const ScriptArray &names = Field<ScriptArray>(m, details, u"gamestats_keys"), &types = Field<ScriptArray>(m, details, u"gamestats_types"), &words = Field<ScriptArray>(m, details, u"gamestats_values");
        if (types.count < names.count || words.count < names.count)
            throw ScriptError("a statistic without its value");
        ScriptArray &keys = Field<ScriptArray>(m, all, u"Keys"), &values = Field<ScriptArray>(m, all, u"Values");
        ResizeArray(ElementOf(m, all, u"Keys"), keys, names.count);
        ResizeArray(ElementOf(m, all, u"Values"), values, 0);
        ResizeArray(ElementOf(m, all, u"Values"), values, names.count);
        for (int32_t i = 0; i < names.count; i++)
        {
            reinterpret_cast<ScriptName*>(keys.data)[i] = m.NameFrom(reinterpret_cast<const std::u16string*>(names.data)[i]);
            const std::u16string& text = reinterpret_cast<const std::u16string*>(words.data)[i];
            const uint8_t type = uint8_t(reinterpret_cast<const int32_t*>(types.data)[i]);
            const Members one = InList(m, all, u"Values", values, i); // 82B95DC8
            one.Get<uint8_t>(u"Type") = type;
            if (type == kInt)
                one.Get<int32_t>(u"Int") = ParseInt(text);
            else if (type == kFloat)
                one.Get<float>(u"Float") = ParseFloat(text);
            else if (type == kText)
                one.Get<std::u16string>(u"String") = text;
        }
    }

    void KeepStatistics(ScriptMachine& m, ScriptObject& all, ScriptObject& details)
    {
        const ScriptArray &keys = Field<ScriptArray>(m, all, u"Keys"), &values = Field<ScriptArray>(m, all, u"Values");
        if (values.count < keys.count)
            throw ScriptError("a statistic without its value");
        const auto list = [&](const char16_t* name) -> std::byte* {
            ScriptArray& all_of_it = Field<ScriptArray>(m, details, name);
            ResizeArray(ElementOf(m, details, name), all_of_it, 0);
            ResizeArray(ElementOf(m, details, name), all_of_it, keys.count);
            return all_of_it.data;
        };
        std::byte *const names = list(u"gamestats_keys"), *const types = list(u"gamestats_types"), *const words = list(u"gamestats_values");
        for (int32_t i = 0; i < keys.count; i++)
        {
            const Members one = InList(m, all, u"Values", values, i);
            reinterpret_cast<std::u16string*>(names)[i] = TextOf(m, reinterpret_cast<const ScriptName*>(keys.data)[i]);
            reinterpret_cast<int32_t*>(types)[i] = one.Get<uint8_t>(u"Type");
            reinterpret_cast<std::u16string*>(words)[i] = WordsOf(one);
        }
    }

    bool ActivateStatisticStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        const auto step = [&](bool (*what)(ScriptMachine&, EngineState&, ScriptObject&, ScriptName)) {
            const ScriptName name = Field<ScriptName>(m, op, u"ValueName");
            FireNamed(m, op, !IsNone(name) && what(m, state, op, name) ? u"Succeeded" : u"Failed");
            return true;
        };
        switch (function)
        {
        case 0x82B97A90: return step(Read);
        case 0x82B97EB0: return step(Write);
        case 0x82B97CC8: return step(Change);
        case 0x82B97E40:
            if (ScriptObject* all = Statistics(m, state))
                Field<bool>(m, *all, u"bSuspended") = Links(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0);
            return true;
        default: return false;
        }
    }

    void RegisterStatistics(ScriptMachine& machine)
    {
        const auto add = [&](const std::u16string& name, auto what) {
            machine.Register(u"SHGame.GameStats." + name, [what](NativeCall& call) { what(call, call.machine, *call.self, call.Get<ScriptName>(0)); });
        };
        // How somebody plays, by kind: SHGame.PsychoProfile. The table itself is kept by its script.
        static constexpr const char16_t* kKinds[] = { u"default", u"honesty", u"temper", u"sanity", u"logic", u"drugs", u"sexuality" };
        machine.Register(u"SHGame.PsychoProfile.UpdateStats", [](NativeCall& call) { // 82BF9750
            const uint8_t kind = call.Get<uint8_t>(0);
            call.Return(kind > 0 && kind < std::size(kKinds));
        });
        machine.Register(u"SHGame.PsychoProfile.ConvertCategoryToString", [](NativeCall& call) { // 82BF9770
            const uint8_t kind = call.Get<uint8_t>(0);
            call.Return(std::u16string(kind < std::size(kKinds) ? kKinds[kind] : u"invalid CategoryId"));
        });
        machine.Register(u"SHGame.PsychoProfile.ConvertStringToCategory", [](NativeCall& call) { // 82BF9830
            const auto kind = std::ranges::find_if(kKinds, [&](const char16_t* name) { return CompareText(call.Get<std::u16string>(0), name) == 0; });
            if (kind == std::end(kKinds))
                call.machine.Warn("a kind of player that does not exist");
            call.Return(uint8_t(kind == std::end(kKinds) ? 0 : kind - kKinds));
        });

        add(u"Contains", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(Contains(m, all, name, call.Get<uint8_t>(1, kAny))); }); // 82B97040
        add(u"GetType", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { // 82B97100
            const auto one = Entry(m, all, name);
            call.Return(one ? one->Get<uint8_t>(u"Type") : kAny);
        });
        add(u"GetValueInt", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(WholeNumberOf(m, all, name)); });   // 82B97198
        add(u"GetValueFloat", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(NumberOf(m, all, name)); });     // 82B97268
        add(u"GetValueString", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(WordsOf(m, all, name)); });     // 82B97338
        add(u"SetValueInt", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(Set(m, all, name, kInt, u"Int", call.Get<int32_t>(1))); });       // 82B97428
        add(u"SetValueFloat", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(Set(m, all, name, kFloat, u"Float", call.Get<float>(1))); });   // 82B97528
        add(u"SetValueString", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(Set(m, all, name, kText, u"String", call.Get<std::u16string>(1))); }); // 82B97638
        add(u"IncreaseValueInt", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(AddWhole(m, all, name, call.Get<int32_t>(1, 1))); });        // 82B97760
        add(u"DecreaseValueInt", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(AddWhole(m, all, name, int32_t(0u - uint32_t(call.Get<int32_t>(1, 1))))); }); // 82B978F8
        add(u"IncreaseValueFloat", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(AddToStatistic(m, all, name, call.Get<float>(1, 1.0f), false)); });  // 82B97828
        add(u"DecreaseValueFloat", [](NativeCall& call, ScriptMachine& m, ScriptObject& all, ScriptName name) { call.Return(AddToStatistic(m, all, name, -call.Get<float>(1, 1.0f), false)); }); // 82B979C0
    }
}
