#include "input_rules.h"

#include "sequences.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace Native
{
    using Steps::At, Steps::Is;

    namespace
    {
        bool Hears(const ScriptArray& events, KeyEvent event) { return std::find(events.data, events.data + events.count, std::byte(event)) != events.data + events.count; }
        bool Holds(const ScriptArray& names, ScriptName name)
        {
            const ScriptName* const all = reinterpret_cast<const ScriptName*>(names.data);
            return std::find(all, all + names.count, name) != all + names.count;
        }

        // The same for everybody in a list
        void TellAll(ScriptMachine& m, ScriptObject& owner, const char16_t* list, ScriptObject& about)
        {
            const ScriptArray& all = Field<ScriptArray>(m, owner, list);
            for (int32_t i = 0, count = all.count; i < count && i < all.count; i++)
                if (const ScriptDelegate one = reinterpret_cast<const ScriptDelegate*>(all.data)[i]; one.object)
                    CallNamed(m, owner, one, [&](const ScriptFunction& f, std::byte* values) {
                        if (!f.parameters.empty())
                            *reinterpret_cast<ScriptObject**>(values + f.parameters[0]->offset) = &about;
                    });
        }

        // ---- Rules: what the player has to press for a hint or in a sequence ----

        enum RuleState : uint8_t { kWaits, kFinished, kRuns };
        enum RuleResult : uint8_t { kNothing, kTimedOut, kFailed, kSucceeded };
        enum Opacity : uint8_t { kOpaque, kSemitransparent, kTransparent };

        void SetState(ScriptMachine& m, ScriptObject& rule, RuleState to) // 82A4A5F0
        {
            uint8_t& now = Field<uint8_t>(m, rule, u"State");
            if (now == to)
                return;
            now = to;
            TellAll(m, rule, u"RuleStateDelegates", rule);
        }
        bool Finish(ScriptMachine& m, ScriptObject& rule, RuleResult with) // 82A4A6C8: whether it has succeeded
        {
            if (Field<uint8_t>(m, rule, u"Transparency") == kTransparent && with == kFailed)
                with = kNothing;
            uint8_t& result = Field<uint8_t>(m, rule, u"Result");
            if (result != with && with != kNothing)
                result = with, SetState(m, rule, kFinished);
            return result == kSucceeded;
        }
        bool Succeed(ScriptMachine& m, ScriptObject& rule)
        {
            uint8_t& result = Field<uint8_t>(m, rule, u"Result");
            if (result != kSucceeded)
                result = kSucceeded, SetState(m, rule, kFinished);
            return result == kSucceeded;
        }
        bool IsFinished(ScriptMachine& m, ScriptObject& rule) { return Field<uint8_t>(m, rule, u"State") == kFinished; } // function 288
        bool IsOpaque(ScriptMachine& m, ScriptObject& rule) { return Field<uint8_t>(m, rule, u"Transparency") == kOpaque; } // function 284
        bool IsSimple(ScriptMachine& m, ScriptObject& rule) { return Is(m, rule, u"OurGameInput.InputRule_SimpleInput"); }
        bool IsSequence(ScriptMachine& m, ScriptObject& rule) { return Is(m, rule, u"OurGameInput.InputRule_SimpleSequence"); }

        // ---- A stick that has to be turned around ----

        constexpr uint8_t kNoQuarter = 4;
        bool IsRoll(ScriptMachine& m, ScriptObject& rule) { return Is(m, rule, u"OurGameInput.InputRule_Roll"); }
        // The ways of a stick, or of four keys: up, right, down, left. 82A4A8B0 makes these lists in the rule; here nothing reads them.
        int32_t WayOf(ScriptMachine& m, ScriptObject& rule, ScriptName alias)
        {
            static constexpr const char16_t* kLeft[] = { u"Gamepad_LeftStick_Up", u"Gamepad_LeftStick_Right", u"Gamepad_LeftStick_Down", u"Gamepad_LeftStick_Left", u"W", u"D", u"S", u"A" };
            static constexpr const char16_t* kRight[] = { u"Gamepad_RightStick_Up", u"Gamepad_RightStick_Right", u"Gamepad_RightStick_Down", u"Gamepad_RightStick_Left", u"Up", u"Right", u"Down", u"Left" };
            const auto& names = Field<uint8_t>(m, rule, u"Controller") == 0 ? kLeft : kRight;
            for (int32_t i = 0; i < 8; i++)
                if (alias == m.NameFrom(names[i]))
                    return i % 4;
            return -1;
        }
        bool RollInTime(ScriptMachine& m, ScriptObject& rule) // 82A4AC78
        {
            const float limit = Field<float>(m, rule, u"TimeOut");
            return std::fabs(limit) < 1.0e-8f || !(Field<float>(m, rule, u"ElapsedTime") > limit) || Finish(m, rule, kTimedOut);
        }
        // 82A4AD00: the quarter that the stick is in now. Whether it goes the right way.
        bool Roll(ScriptMachine& m, ScriptObject& rule)
        {
            const int32_t x = Field<int32_t>(m, rule, u"DeltaX"), y = Field<int32_t>(m, rule, u"DeltaY");
            if (x == 0 || y == 0)
                return false;
            const uint8_t quarter = x > 0 ? (y > 0 ? 0 : 1) : y < 0 ? 2 : 3;
            uint8_t &first = Field<uint8_t>(m, rule, u"FirstGuad"), &now = Field<uint8_t>(m, rule, u"CurrQuad"), &next = Field<uint8_t>(m, rule, u"NextQuad");
            if (first == kNoQuarter)
                first = quarter;
            else if (quarter == now)
                return false;
            else if (quarter != next)
            {
                next = now = first = kNoQuarter;
                return Finish(m, rule, kFailed);
            }
            now = quarter;
            next = uint8_t(Field<uint8_t>(m, rule, u"Direction") == 0 ? (quarter + 1) % 4 : (quarter + 3) % 4);
            if (next == first)
                Finish(m, rule, kSucceeded);
            return true;
        }
        bool HearRoll(ScriptMachine& m, ScriptObject& rule, ScriptName alias) // 82A4D4E0
        {
            if (!RollInTime(m, rule))
                return false;
            const int32_t way = WayOf(m, rule, alias);
            if (way < 0)
                return Finish(m, rule, kFailed);
            (way % 2 == 0 ? Field<int32_t>(m, rule, u"DeltaY") : Field<int32_t>(m, rule, u"DeltaX")) = way < 2 ? 1 : -1;
            return Roll(m, rule);
        }

        // 82A4B200: whether there is still time for the present part of a sequence
        bool IsInTime(ScriptMachine& m, ScriptObject& rule)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, rule, u"Rules");
            const int32_t now = Field<int32_t>(m, rule, u"CurrentRule");
            if ((Field<uint8_t>(m, rule, u"IgnoreFailures") & 2) != 0 || now < 0 || now >= parts.count)
                return true;
            const float limit = InList(m, rule, u"Rules", parts, now).Get<float>(u"TimeOut");
            if (std::fabs(limit) < 1.0e-8f || Field<float>(m, rule, u"ElapsedRuleTime") <= limit)
                return true;
            return Finish(m, rule, kTimedOut);
        }

        // Function 336: whether a key is for a rule
        bool WaitsFor(ScriptMachine& m, ScriptObject& rule, const RuleInput& in)
        {
            if (IsRoll(m, rule)) // 82A4AAA8
                return WayOf(m, rule, in.alias) >= 0;
            if (IsSimple(m, rule)) // 82A4AEF8
                return Inside(m, rule, u"Data").Get<ScriptName>(u"Alias") == in.alias;
            if (IsSequence(m, rule)) // 82A4B130
            {
                const ScriptArray& parts = Field<ScriptArray>(m, rule, u"Rules");
                for (int32_t i = 0; i < parts.count; i++)
                    if (InList(m, rule, u"Rules", parts, i).Get<ScriptName>(u"Alias") == in.alias)
                        return true;
            }
            return false;
        }

        // Functions 348 and 352: a rule hears a key, or a stick
        bool Hear(ScriptMachine& m, ScriptObject& rule, const RuleInput& in)
        {
            if (IsSimple(m, rule)) // 82A4AF60, 82A4A820, 82A4A788
            {
                if (!WaitsFor(m, rule, in))
                    return false;
                if (Is(m, rule, u"OurGameInput.InputRule_Axis"))
                    Field<float>(m, rule, u"Value") = in.stick ? in.amount : 1.0f;
                else if (Is(m, rule, u"SHGame.InputRule_Dummy"))
                    return false;
                return Succeed(m, rule);
            }
            if (IsRoll(m, rule))
                return HearRoll(m, rule, in.alias);
            if (!IsSequence(m, rule))
                return false;
            const ScriptArray& parts = Field<ScriptArray>(m, rule, u"Rules"); // 82A4D620
            int32_t& now = Field<int32_t>(m, rule, u"CurrentRule");
            if (now < 0 && now >= parts.count)
                return false;
            if (now < 0 || now >= parts.count)
                throw ScriptError("a sequence of keys that is not at one of its parts");
            const ScriptName wanted = InList(m, rule, u"Rules", parts, now).Get<ScriptName>(u"Alias");
            if (!IsInTime(m, rule))
                return false;
            if (in.alias != wanted)
                return (Field<uint8_t>(m, rule, u"IgnoreFailures") & 1) != 0 || Finish(m, rule, kFailed);
            now++;
            Field<float>(m, rule, u"ElapsedRuleTime") = 0.0f;
            if (now >= parts.count)
                Succeed(m, rule);
            return true;
        }
    }

    // Calls the function that a variable names, of the object there or of the owner. Whether there is one.
    bool CallNamed(ScriptMachine& m, ScriptObject& owner, const ScriptDelegate& wanted, const std::function<void(const ScriptFunction&, std::byte*)>& fill,
                   const std::function<void(const ScriptFunction&, const std::byte*)>& read, std::vector<std::byte>* answer)
    {
        ScriptObject* const who = wanted.object ? m.Use(wanted.object) : &owner;
        if (wanted.function == ScriptName{} || who->pending_kill)
            return false;
        const ScriptFunction* const f = m.FindFunction(*who, wanted.function);
        if (!f)
            throw ScriptError("nobody hears what an object tells");
        std::vector<std::byte> result(f->result ? f->result->element_size : 0);
        if (f->result && (f->result->type == VariableType::String || f->result->type == VariableType::Array || f->result->type == VariableType::Structure))
            throw NotWritten("telling a function whose answer needs memory");
        if (!f->IsNative())
            m.Event(*who, *f, [&](std::byte* to) { fill(*f, to); }, read ? std::function<void(const std::byte*)>([&](const std::byte* from) { read(*f, from); }) : nullptr, f->result ? result.data() : nullptr);
        else
        {
            std::vector<std::byte> values(f->type->size);
            ConstructValues(*f->type, values.data());
            struct End
            {
                const ObjectType& type;
                std::byte* values;
                ~End() { DestroyValues(type, values); }
            } end{ *f->type, values.data() };
            fill(*f, values.data());
            m.Call(*who, *f, values.data(), f->result ? result.data() : nullptr);
            if (read)
                read(*f, values.data());
        }
        if (answer)
            *answer = std::move(result);
        return true;
    }

    // Function 320: 82A4A498, 82A4A748 and 82A4AFE8
    void StartRule(ScriptMachine& m, ScriptObject& rule, ScriptObject* owner)
    {
        ScriptObject& usual = *m.DefaultObject(m.World().Refer(rule.type->id.package, rule.type->id.object));
        Field<ScriptObject*>(m, rule, u"Owner") = owner;
        Field<uint8_t>(m, rule, u"State") = Field<uint8_t>(m, usual, u"State");
        Field<uint8_t>(m, rule, u"Result") = Field<uint8_t>(m, usual, u"Result");
        Field<float>(m, rule, u"ElapsedTime") = Field<float>(m, usual, u"ElapsedTime");
        if (Is(m, rule, u"OurGameInput.InputRule_Axis"))
            Field<float>(m, rule, u"Value") = Field<float>(m, usual, u"Value");
        if (IsRoll(m, rule)) // 82A4A8B0
        {
            Field<int32_t>(m, rule, u"DeltaX") = Field<int32_t>(m, usual, u"DeltaX");
            Field<int32_t>(m, rule, u"DeltaY") = Field<int32_t>(m, usual, u"DeltaY");
            Field<uint8_t>(m, rule, u"FirstGuad") = Field<uint8_t>(m, usual, u"FirstGuad");
            Field<uint8_t>(m, rule, u"CurrQuad") = Field<uint8_t>(m, usual, u"CurrQuad");
            Field<uint8_t>(m, rule, u"NextQuad") = Field<uint8_t>(m, usual, u"NextQuad");
        }
        if (!IsSequence(m, rule))
            return;
        Field<float>(m, rule, u"ElapsedRuleTime") = 0.0f;
        int32_t& now = Field<int32_t>(m, rule, u"CurrentRule");
        now = Field<int32_t>(m, usual, u"CurrentRule") + 1;
        if (now >= Field<ScriptArray>(m, rule, u"Rules").count)
            Succeed(m, rule);
    }

    // 82A4D180 and 82A4D2B8
    bool HearRules(ScriptMachine& m, ScriptObject& layer, const RuleInput& in)
    {
        const ScriptArray& rules = Field<ScriptArray>(m, layer, u"Rules");
        const KeyEvent event = in.event;
        ScriptName& last = Field<ScriptName>(m, layer, u"LastAlias");
        uint8_t& last_event = Field<uint8_t>(m, layer, u"LastEvent");
        const auto accepts = [&](ScriptObject& rule) { // 82A4D9B8, 82A4DAA0
            const float threshold = Field<float>(m, rule, u"DeltaTreshold");
            if (in.stick ? std::fabs(in.amount) < threshold : threshold > 1.0f)
                return false;
            if (!Hears(Field<ScriptArray>(m, rule, u"AcceptableEvents"), event) || (in.alias == last && last_event == uint8_t(KeyEvent::Pressed) && event == KeyEvent::Axis))
                return false;
            return Holds(Field<ScriptArray>(m, layer, u"ActiveAliases"), in.alias) || WaitsFor(m, rule, in);
        };
        bool heard = false;
        for (int32_t i = 0; i < rules.count; i++)
        {
            ScriptObject* const rule = m.Use(At(rules, i));
            if (!rule || IsFinished(m, *rule))
                continue;
            TellAll(m, layer, u"CurrentRuleDelegates", *rule);
            if (accepts(*rule) && Hear(m, *rule, in))
            {
                heard = true;
                if (Field<uint8_t>(m, *rule, u"Transparency") == kSemitransparent)
                    break;
            }
            if (IsOpaque(m, *rule))
                break;
        }
        if (heard)
            last = in.alias, last_event = uint8_t(event);
        return heard;
    }

    void TickRules(ScriptMachine& m, ScriptObject& layer, float seconds)
    {
        const ScriptArray& rules = Field<ScriptArray>(m, layer, u"Rules");
        for (int32_t i = 0; i < rules.count; i++)
        {
            ScriptObject* const rule = m.Use(At(rules, i));
            if (!rule)
                continue;
            const bool simple = IsSimple(m, *rule);
            const bool again = simple && Field<bool>(m, *rule, u"bCanReactivate");
            if (IsFinished(m, *rule) && !again) // function 332, 82A40630 and 82A401A8
                continue;
            if (again && IsFinished(m, *rule)) // 82A4AE58
                StartRule(m, *rule, Field<ScriptObject*>(m, *rule, u"Owner"));
            if (Field<uint8_t>(m, *rule, u"State") == kWaits)
                SetState(m, *rule, kRuns);
            Field<float>(m, *rule, u"ElapsedTime") += seconds;
            if (IsSequence(m, *rule)) // 82A4B078
            {
                int32_t& now = Field<int32_t>(m, *rule, u"CurrentRule");
                float& time = Field<float>(m, *rule, u"ElapsedRuleTime");
                time += seconds;
                if (now < 0)
                {
                    now++, time = 0.0f;
                    if (now >= Field<ScriptArray>(m, *rule, u"Rules").count)
                        Succeed(m, *rule);
                }
                IsInTime(m, *rule);
            }
            if (IsRoll(m, *rule)) // 82A4AA48
                RollInTime(m, *rule);
            if (IsOpaque(m, *rule))
                break;
        }
    }
}
