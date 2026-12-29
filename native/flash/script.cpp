#include "script.h"

#include "byte_reader.h"
#include "machine.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace Native::Flash
{
    namespace
    {
        constexpr double kNoNumber = std::numeric_limits<double>::quiet_NaN();
        constexpr double kEndless = std::numeric_limits<double>::infinity();
        constexpr uint32_t kDeepest = 255; // calls within calls, as Flash allows
        uint64_t g_order = 0;

        std::u16string Wide(std::string_view text) { return { text.begin(), text.end() }; }

        // The number of an entry of a list, or -1
        int64_t IndexOf(const std::u16string& name)
        {
            if (name.empty() || name.size() > 9)
                return -1;
            int64_t v = 0;
            for (const char16_t c : name)
            {
                if (c < u'0' || c > u'9')
                    return -1;
                v = v * 10 + (c - u'0');
            }
            return v;
        }
    }

    // ---- Objects ----

    void Marker::operator()(Object* object)
    {
        if (object && !object->mark)
            object->mark = 1, m_open.push_back(object);
    }
    void Marker::Finish()
    {
        while (!m_open.empty())
        {
            Object* const one = m_open.back();
            m_open.pop_back();
            one->Mark(*this);
        }
    }

    void Object::Mark(Marker& marker)
    {
        marker(parent);
        for (auto& [name, property] : own)
            marker(property.value), marker(property.getter), marker(property.setter);
        for (Object* const one : interfaces)
            marker(one);
    }
    Property* Object::Own(const std::u16string& name)
    {
        const auto one = own.find(name);
        return one == own.end() ? nullptr : &one->second;
    }
    void Object::Put(const std::u16string& name, Value value, uint8_t flags)
    {
        const auto [one, is_new] = own.try_emplace(name);
        if (is_new)
            one->second.order = ++g_order;
        one->second.value = std::move(value), one->second.flags = flags;
    }

    void Function::Mark(Marker& marker)
    {
        Object::Mark(marker);
        for (Object* const one : scopes)
            marker(one);
        marker(clip);
    }
    void Super::Mark(Marker& marker) { Object::Mark(marker), marker(self), marker(home); }

    bool List::GetSpecial(Machine&, const std::u16string& name, Value& out)
    {
        if (name == u"length")
            return out = double(values.size()), true;
        const int64_t i = IndexOf(name);
        if (i < 0)
            return false;
        return out = size_t(i) < values.size() ? values[size_t(i)] : Value(), true; // the original has every one
    }
    bool List::SetSpecial(Machine& m, const std::u16string& name, const Value& v)
    {
        constexpr int64_t kMost = 1 << 24;
        if (name == u"length")
        {
            const int64_t count = m.ToInt(v);
            return values.resize(size_t(std::clamp<int64_t>(count, 0, kMost))), true;
        }
        const int64_t i = IndexOf(name);
        if (i < 0 || i >= kMost)
            return false;
        if (size_t(i) >= values.size())
            values.resize(size_t(i) + 1);
        return values[size_t(i)] = v, true;
    }
    void List::NamesOf(Machine&, std::vector<std::u16string>& out)
    {
        for (size_t i = values.size(); i-- > 0;)
            out.push_back(Machine::NumberText(double(i)));
    }
    void List::Mark(Marker& marker)
    {
        Object::Mark(marker);
        for (const Value& v : values)
            marker(v);
    }

    bool Boxed::GetSpecial(Machine&, const std::u16string& name, Value& out)
    {
        return value.IsText() && name == u"length" ? (out = double(value.text->size()), true) : false;
    }

    Machine::Machine()
    {
        MakeLanguage();
    }
    Machine::~Machine() = default;

    Object* Machine::MakeObject()
    {
        Object* const one = Make<Object>();
        one->parent = object_prototype;
        return one;
    }
    List* Machine::MakeList(std::vector<Value> values)
    {
        List* const one = Make<List>();
        one->parent = list_prototype, one->values = std::move(values);
        return one;
    }
    Function* Machine::MakeFunction(NativeCode code)
    {
        Function* const one = Make<Function>();
        one->parent = function_prototype, one->native = std::move(code);
        return one;
    }
    Function* Machine::MakeClass(Object* in, const std::u16string& name, NativeCode code, Object* of)
    {
        Function* const one = MakeFunction(std::move(code));
        Object* const prototype = Make<Object>();
        prototype->parent = of ? of : object_prototype;
        prototype->Put(u"constructor", one, Property::Hidden);
        one->Put(u"prototype", prototype, Property::Hidden);
        in->Put(name, one, Property::Hidden);
        return one;
    }
    void Machine::Method(Object* in, const std::u16string& name, NativeCode code)
    {
        in->Put(name, MakeFunction(std::move(code)), Property::Hidden);
    }
    Object* Machine::PrototypeOf(const std::u16string& path)
    {
        Value at = global;
        for (size_t from = 0; from <= path.size();)
        {
            const size_t end = std::min(path.find(u'.', from), path.size());
            at = Get(at, path.substr(from, end - from)), from = end + 1;
        }
        return Get(at, u"prototype").AsObject();
    }

    void Machine::Clean()
    {
        if (m_depth)
            throw ScriptError("objects of a movie are cleaned up while its code runs");
        for (const auto& one : m_objects)
            one->mark = 0;
        Marker marker;
        for (Object* const one : { global, object_prototype, function_prototype, list_prototype, text_prototype, number_prototype, bool_prototype })
            marker(one);
        if (marks)
            marks(marker);
        marker.Finish();
        std::erase_if(m_objects, [](const std::unique_ptr<Object>& one) { return !one->mark; });
    }

    // ---- Values ----

    std::u16string Machine::NumberText(double v, int base)
    {
        if (std::isnan(v))
            return u"NaN";
        if (std::isinf(v))
            return v < 0 ? u"-Infinity" : u"Infinity";
        if (v == 0)
            return u"0";
        if (base != 10)
        {
            std::u16string out;
            const bool minus = v < 0;
            for (uint64_t left = uint64_t(std::min(std::fabs(v), 9.0e18)); left || out.empty(); left /= uint64_t(base))
                out.insert(out.begin(), u"0123456789abcdefghijklmnopqrstuvwxyz"[left % uint64_t(base)]);
            return minus ? u"-" + out : out;
        }
        // Fourteen digits as the original ("%.14g"), without the zeros at their end
        char raw[64];
        const auto end = std::to_chars(raw, raw + sizeof(raw), std::fabs(v), std::chars_format::scientific, 13);
        std::string digits(1, raw[0]);
        const std::string_view all(raw, size_t(end.ptr - raw));
        const size_t e = all.find('e');
        digits += all.substr(2, e - 2);
        while (digits.size() > 1 && digits.back() == '0')
            digits.pop_back();
        int power = 0;
        std::from_chars(all.data() + e + (all[e + 1] == '+' ? 2 : 1), all.data() + all.size(), power);
        std::string out = v < 0 ? "-" : "";
        const int count = int(digits.size());
        if (power >= 14 || power < -4)
        {
            out += digits[0];
            if (count > 1)
                out += "." + digits.substr(1);
            out += (power < 0 ? "e-" : "e+") + std::string(std::abs(power) < 10 ? "00" : std::abs(power) < 100 ? "0" : "") + std::to_string(std::abs(power));
        }
        else if (power < 0)
            out += "0." + std::string(size_t(-power - 1), '0') + digits;
        else if (count <= power + 1)
            out += digits + std::string(size_t(power + 1 - count), '0');
        else
            out += digits.substr(0, size_t(power) + 1) + "." + digits.substr(size_t(power) + 1);
        return Wide(out);
    }

    double Machine::ParseNumber(const std::u16string& text)
    {
        std::string s;
        for (const char16_t c : text)
        {
            if (c > 127)
                return kNoNumber;
            s.push_back(char(c));
        }
        const char* const spaces = " \t\r\n";
        const size_t from = s.find_first_not_of(spaces);
        if (from == std::string::npos)
            return kNoNumber;
        s = s.substr(from, s.find_last_not_of(spaces) + 1 - from);
        if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        {
            uint64_t v = 0;
            const auto r = std::from_chars(s.data() + 2, s.data() + s.size(), v, 16);
            return r.ec == std::errc() && r.ptr == s.data() + s.size() ? double(int32_t(uint32_t(v))) : kNoNumber;
        }
        if (s == "Infinity" || s == "+Infinity")
            return kEndless;
        if (s == "-Infinity")
            return -kEndless;
        const bool plus = s[0] == '+';
        const char* const begin = s.data() + plus;
        if (begin == s.data() + s.size() || (*begin != '-' && *begin != '.' && (*begin < '0' || *begin > '9')) || (plus && *begin == '-'))
            return kNoNumber;
        double v = 0;
        const auto r = std::from_chars(begin, s.data() + s.size(), v);
        return r.ec == std::errc() && r.ptr == s.data() + s.size() ? v : kNoNumber;
    }

    Value Machine::ToSimple(const Value& v, bool number)
    {
        Object* const object = v.AsObject();
        if (!object)
            return v;
        for (const bool as_number : { number, !number })
        {
            Value method;
            if (Find(object, as_number ? u"valueOf" : u"toString", method) && method.AsObject())
                if (const Value r = Run(method, v, {}); r.kind != Value::Thing)
                    return r;
        }
        return {};
    }
    double Machine::ToNumber(const Value& v)
    {
        switch (v.kind)
        {
        case Value::Bool:
        case Value::Number: return v.number;
        case Value::Text: return ParseNumber(*v.text);
        case Value::Thing: return dynamic_cast<Function*>(v.object) ? kNoNumber : ToNumber(ToSimple(v, true));
        default: return kNoNumber;
        }
    }
    int32_t Machine::ToInt(const Value& v)
    {
        const double d = ToNumber(v);
        if (!std::isfinite(d))
            return 0;
        const double whole = std::fmod(std::trunc(d), 4294967296.0);
        return int32_t(uint32_t(int64_t(whole)));
    }
    bool Machine::ToBool(const Value& v) const
    {
        switch (v.kind)
        {
        case Value::Bool: return v.number != 0;
        case Value::Number: return v.number != 0 && !std::isnan(v.number);
        case Value::Text: return !v.text->empty();
        case Value::Thing: return true;
        default: return false;
        }
    }
    std::u16string Machine::ToText(const Value& v)
    {
        switch (v.kind)
        {
        case Value::Undefined: return u"undefined";
        case Value::Null: return u"null";
        case Value::Bool: return v.number != 0 ? u"true" : u"false";
        case Value::Number: return NumberText(v.number);
        case Value::Text: return *v.text;
        case Value::Thing: break;
        }
        if (const std::u16string path = stage ? stage->PathOf(v.object) : u""; !path.empty())
            return path;
        const Value simple = ToSimple(v, false);
        return simple.IsUndefined() ? dynamic_cast<Function*>(v.object) ? u"[type Function]" : u"[type Object]" : ToText(simple);
    }
    Object* Machine::ToObject(const Value& v)
    {
        if (v.IsEmpty())
            return nullptr;
        if (v.kind == Value::Thing)
            return v.object;
        Boxed* const one = Make<Boxed>();
        one->value = v, one->parent = v.IsText() ? text_prototype : v.IsNumber() ? number_prototype : bool_prototype;
        return one;
    }

    bool Machine::AreSame(const Value& a, const Value& b)
    {
        if (a.kind != b.kind)
            return false;
        switch (a.kind)
        {
        case Value::Bool:
        case Value::Number: return a.number == b.number;
        case Value::Text: return *a.text == *b.text;
        case Value::Thing: return a.object == b.object;
        default: return true;
        }
    }
    bool Machine::AreEqual(const Value& a, const Value& b)
    {
        if (a.kind == b.kind)
            return AreSame(a, b);
        if (a.IsEmpty() || b.IsEmpty())
            return a.IsEmpty() && b.IsEmpty();
        if (a.kind == Value::Bool)
            return AreEqual(a.number, b);
        if (b.kind == Value::Bool)
            return AreEqual(a, b.number);
        if (a.kind == Value::Thing || b.kind == Value::Thing)
        {
            const Value x = ToSimple(a, true), y = ToSimple(b, true);
            return x.kind != Value::Thing && y.kind != Value::Thing && !x.IsEmpty() && !y.IsEmpty() && AreEqual(x, y);
        }
        return ToNumber(a) == ToNumber(b);
    }
    Value Machine::IsLess(const Value& a, const Value& b)
    {
        const Value x = ToSimple(a, true), y = ToSimple(b, true);
        if (x.IsText() && y.IsText())
            return *x.text < *y.text;
        const double p = ToNumber(x), q = ToNumber(y);
        return std::isnan(p) || std::isnan(q) ? Value() : Value(p < q);
    }
    bool Machine::IsA(const Value& v, const Value& cls)
    {
        Object* const object = v.AsObject();
        Object* const prototype = cls.AsObject() ? Get(cls, u"prototype").AsObject() : nullptr;
        if (!object || !prototype)
            return false;
        uint32_t steps = 0;
        for (Object* at = object->parent; at && ++steps < 256; at = at->parent)
        {
            if (at == prototype)
                return true;
            for (Object* const one : at->interfaces)
                if (one == cls.AsObject() || IsA(Get(one, u"prototype"), cls))
                    return true;
        }
        return false;
    }

    // ---- Members ----

    bool Machine::Find(Object* of, const std::u16string& name, Value& out, Object** home, const Value* self)
    {
        if (!of)
            return false;
        if (const Super* const super = dynamic_cast<Super*>(of))
            return super->home && Find(super->home->parent, name, out, home, &super->self);
        if (name == u"__proto__")
            return out = of->parent ? Value(of->parent) : Value(), true;
        const Value me = self ? *self : Value(of);
        uint32_t steps = 0;
        for (Object* at = of; at && ++steps < 256; at = at->parent)
        {
            if (home)
                *home = at;
            if (at->GetSpecial(*this, name, out))
                return true;
            if (const Property* const one = at->Own(name))
            {
                if (one->getter)
                    out = Run(one->getter, me, {}, at);
                else if (one->setter)
                    out = Value();
                else
                    out = one->value;
                return true;
            }
        }
        if (home)
            *home = nullptr;
        return false;
    }
    Value Machine::Get(const Value& of, const std::u16string& name)
    {
        Value out;
        switch (of.kind)
        {
        case Value::Thing: Find(of.object, name, out); break;
        case Value::Text:
            if (name == u"length")
                return double(of.text->size());
            Find(text_prototype, name, out, nullptr, &of);
            break;
        case Value::Number: Find(number_prototype, name, out, nullptr, &of); break;
        case Value::Bool: Find(bool_prototype, name, out, nullptr, &of); break;
        default: break;
        }
        return out;
    }
    void Machine::Set(const Value& of, const std::u16string& name, const Value& v)
    {
        Object* object = of.AsObject();
        if (const Super* const super = object ? dynamic_cast<Super*>(object) : nullptr)
            object = super->self.AsObject();
        if (!object)
            return;
        if (name == u"__proto__")
        {
            if (v.IsEmpty() || v.AsObject())
                object->parent = v.AsObject();
            return;
        }
        if (object->SetSpecial(*this, name, v))
            return;
        uint32_t steps = 0;
        for (Object* at = object; at && ++steps < 256; at = at->parent)
        {
            Property* const one = at->Own(name);
            if (!one)
                continue;
            if (one->getter || one->setter)
            {
                if (one->setter)
                {
                    const Value values[] = { v };
                    Run(one->setter, object, values, at);
                }
                return;
            }
            if (at == object)
            {
                if (!(one->flags & Property::Fixed))
                    one->value = v;
                return;
            }
        }
        object->Put(name, v);
    }
    bool Machine::Has(Object* of, const std::u16string& name)
    {
        Value ignored;
        return Find(of, name, ignored);
    }
    bool Machine::Delete(Object* of, const std::u16string& name)
    {
        const Property* const one = of ? of->Own(name) : nullptr;
        if (!one || one->flags & Property::Kept)
            return false;
        return of->own.erase(name), true;
    }
    std::vector<std::u16string> Machine::Names(Object* of)
    {
        std::vector<std::u16string> all;
        std::unordered_map<std::u16string, bool> seen;
        uint32_t steps = 0;
        for (Object* at = of; at && ++steps < 256; at = at->parent)
        {
            std::vector<std::u16string> special;
            at->NamesOf(*this, special);
            for (std::u16string& name : special)
                if (seen.insert({ name, true }).second)
                    all.push_back(std::move(name));
            std::vector<std::pair<uint64_t, const std::u16string*>> names;
            for (const auto& [name, property] : at->own)
                if (seen.insert({ name, true }).second && !(property.flags & Property::Hidden))
                    names.push_back({ property.order, &name });
            std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& [order, name] : names)
                all.push_back(*name);
        }
        return all;
    }

    // ---- Running a movie's code ----

    class Runner
    {
    public:
        Runner(Machine& machine, std::shared_ptr<const Movie> movie, Object* clip) : m(machine), m_movie(std::move(movie)), m_clip(clip) {}

        Value self;
        std::vector<Object*> scopes; // from the outermost; the last is that of the function
        std::vector<Value> registers;
        std::shared_ptr<const std::vector<std::u16string>> pool = std::make_shared<const std::vector<std::u16string>>();
        Object* variables = nullptr; // of the function, or null in a frame

        Value Run(Code code);

    private:
        Value Pop()
        {
            if (m_stack.empty())
                return {};
            Value v = std::move(m_stack.back());
            m_stack.pop_back();
            return v;
        }
        void Push(Value v) { m_stack.push_back(std::move(v)); }
        double PopNumber() { return m.ToNumber(Pop()); }
        std::u16string PopText() { return m.ToText(Pop()); }
        std::vector<Value> PopValues()
        {
            const int32_t count = m.ToInt(Pop());
            std::vector<Value> values;
            for (int32_t i = 0; i < count && !m_stack.empty(); i++)
                values.push_back(Pop());
            return values;
        }

        // A name, or a way to it: "a.b.c", "_level0.a", "/a/b:c"
        bool Look(const std::u16string& name, Value& out, Value* of = nullptr, Object** home = nullptr);
        void Store(const std::u16string& name, const Value& v);
        void CallNamed();
        void CallMethod();
        void Define(uint8_t action, std::span<const uint8_t> head, std::span<const uint8_t> code, size_t& at);

        Machine& m;
        std::shared_ptr<const Movie> m_movie;
        Object* m_clip;
        std::vector<Value> m_stack;
    };

    bool Runner::Look(const std::u16string& name, Value& out, Value* of, Object** home)
    {
        if (name == u"this")
            return out = self, true;
        if (name == u"_global")
            return out = m.global, true;
        const size_t dot = name.find_last_of(u".:");
        if (dot != std::u16string::npos && dot)
        {
            Value at;
            const std::u16string way = name.substr(0, dot);
            if (!Look(way, at) && m.stage)
                at = m.stage->Target(m_clip, way);
            if (at.IsEmpty())
                return false;
            if (of)
                *of = at;
            if (at.AsObject())
                return m.Find(at.object, name.substr(dot + 1), out, home);
            return out = m.Get(at, name.substr(dot + 1)), !out.IsUndefined();
        }
        for (size_t i = scopes.size(); i-- > 0;)
            if (m.Find(scopes[i], name, out, home))
            {
                if (of && scopes[i] != variables)
                    *of = scopes[i];
                return true;
            }
        if (m_clip && m.Find(m_clip, name, out, home))
        {
            if (of)
                *of = m_clip;
            return true;
        }
        if (m.stage && m_clip)
        {
            if (name == u"_root")
                return out = m.stage->Root(m_clip), true;
            if (name.starts_with(u"_level") && name.size() > 6)
                return out = m.stage->Level(int32_t(IndexOf(name.substr(6)))), true;
        }
        return m.Find(m.global, name, out, home);
    }

    void Runner::Store(const std::u16string& name, const Value& v)
    {
        const size_t dot = name.find_last_of(u".:");
        if (dot != std::u16string::npos && dot)
        {
            Value at;
            const std::u16string way = name.substr(0, dot);
            if (!Look(way, at) && m.stage)
                at = m.stage->Target(m_clip, way);
            m.Set(at, name.substr(dot + 1), v);
            return;
        }
        for (size_t i = scopes.size(); i-- > 0;)
            if (m.Has(scopes[i], name))
                return m.Set(scopes[i], name, v);
        if (m_clip)
            m.Set(m_clip, name, v);
        else if (variables)
            m.Set(variables, name, v);
    }

    void Runner::CallNamed()
    {
        const std::u16string name = PopText();
        const std::vector<Value> values = PopValues();
        Value function, of;
        Object* home = nullptr;
        if (name == u"super")
        {
            if (!Look(name, function))
                return Push({});
            return Push(m.Run(function, self, values));
        }
        if (!Look(name, function, &of, &home) || !function.AsObject())
            m.unknown[name]++;
        // A function of a clip gets that clip as `this`
        Push(m.Run(function, of, values, home));
    }

    void Runner::CallMethod()
    {
        const Value name = Pop(), of = Pop();
        const std::vector<Value> values = PopValues();
        const std::u16string word = name.IsEmpty() ? u"" : m.ToText(name);
        if (word.empty())
            return Push(m.Run(of, dynamic_cast<Super*>(of.AsObject()) ? self : Value(), values));
        Value function;
        Object* home = nullptr;
        switch (of.kind)
        {
        case Value::Thing: m.Find(of.object, word, function, &home); break;
        case Value::Text: m.Find(m.text_prototype, word, function, &home, &of); break;
        case Value::Number: m.Find(m.number_prototype, word, function, &home, &of); break;
        case Value::Bool: m.Find(m.bool_prototype, word, function, &home, &of); break;
        default: break;
        }
        if (!function.AsObject() && !of.IsEmpty())
            m.unknown[word]++;
        const Super* const super = dynamic_cast<Super*>(of.AsObject());
        Push(m.Run(function, super ? super->self : of, values, home));
    }

    void Runner::Define(uint8_t action, std::span<const uint8_t> head, std::span<const uint8_t> code, size_t& at)
    {
        size_t i = 0;
        const auto byte = [&] { if (i >= head.size()) throw FormatError("the head of a function ends early"); return head[i++]; };
        const auto word = [&] { const uint16_t low = byte(); return uint16_t(low | byte() << 8); };
        const auto text = [&] { std::u16string s; while (const uint8_t c = byte()) s.push_back(c); return s; };
        const auto script = std::make_shared<ScriptCode>();
        script->movie = m_movie, script->pool = pool, script->newer = action == 0x8E;
        const std::u16string name = text();
        const uint16_t count = word();
        if (script->newer)
            script->registers = byte(), script->flags = word();
        for (uint16_t k = 0; k < count; k++)
        {
            const uint8_t place = script->newer ? byte() : uint8_t(0);
            script->parameters.push_back({ place, text() });
        }
        const uint16_t size = word();
        if (size > code.size() - at)
            throw FormatError("a function that is longer than its code");
        script->code = code.subspan(at, size), at += size;
        Function* const function = m.MakeFunction({});
        function->script = script, function->scopes = scopes, function->clip = m_clip;
        Object* const prototype = m.MakeObject();
        prototype->Put(u"constructor", function, Property::Hidden);
        function->Put(u"prototype", prototype, Property::Hidden);
        if (name.empty())
            Push(function);
        else if (variables)
            variables->Put(name, function);
        else if (m_clip)
            m_clip->Put(name, function);
    }

    Value Runner::Run(Code code)
    {
        size_t at = 0;
        while (at < code.size())
        {
            const uint8_t action = code[at++];
            if (!action)
                break;
            std::span<const uint8_t> with;
            if (action >= 0x80)
            {
                if (code.size() - at < 2)
                    throw FormatError("an action ends early");
                const size_t size = size_t(code[at] | code[at + 1] << 8);
                at += 2;
                if (size > code.size() - at)
                    throw FormatError("an action is longer than its code");
                with = code.subspan(at, size), at += size;
            }
            const auto need = [&](size_t i, size_t count) { if (i + count > with.size()) throw FormatError("an action ends early"); };
            const auto u16 = [&](size_t i) { need(i, 2); return uint16_t(with[i] | with[i + 1] << 8); };
            const auto u32 = [&](size_t i) { need(i, 4); return uint32_t(u16(i)) | uint32_t(u16(i + 2)) << 16; };
            const auto text = [&](size_t& i) {
                std::string s;
                while (true)
                {
                    need(i, 1);
                    const char c = char(with[i++]);
                    if (!c)
                        break;
                    s.push_back(c);
                }
                std::u16string out; // UTF-8
                for (size_t k = 0; k < s.size();)
                {
                    const uint8_t c = uint8_t(s[k++]);
                    const int more = c < 0xC0 ? 0 : c < 0xE0 ? 1 : 2;
                    uint32_t v = more ? c & (0x3F >> more) : c;
                    for (int n = 0; n < more && k < s.size(); n++)
                        v = v << 6 | (uint8_t(s[k++]) & 0x3F);
                    out.push_back(char16_t(v));
                }
                return out;
            };
            const auto jump = [&](int16_t by) {
                const int64_t to = int64_t(at) + by;
                if (to < 0 || size_t(to) > code.size())
                    throw FormatError("a jump out of a function");
                at = size_t(to);
            };
            const auto whole = [&](auto&& what) { const int32_t b = m.ToInt(Pop()), a = m.ToInt(Pop()); Push(double(what(a, b))); };

            switch (action)
            {
            case 0x06: m.stage->Play(m_clip, true); break;
            case 0x07: m.stage->Play(m_clip, false); break;
            case 0x0B: { const double b = PopNumber(), a = PopNumber(); Push(a - b); break; }
            case 0x0C: { const double b = PopNumber(), a = PopNumber(); Push(a * b); break; }
            case 0x0D: { const double b = PopNumber(), a = PopNumber(); Push(a / b); break; }
            case 0x12: Push(!m.ToBool(Pop())); break;
            case 0x15: // a part of a text, from 1
            {
                const int32_t count = m.ToInt(Pop()), from = std::max(m.ToInt(Pop()), 1) - 1;
                const std::u16string s = PopText();
                Push(size_t(from) < s.size() ? s.substr(size_t(from), count < 0 ? std::u16string::npos : size_t(count)) : std::u16string());
                break;
            }
            case 0x17: Pop(); break;
            case 0x1C: { Value v; Look(PopText(), v); Push(v); break; }
            case 0x1D: { const Value v = Pop(); Store(PopText(), v); break; }
            case 0x22: { const int32_t i = m.ToInt(Pop()); const Value to = Pop(); Push(m.stage->GetProperty(to.AsObject() ? to.object : m.stage->Target(m_clip, m.ToText(to)), i)); break; }
            case 0x23: { const Value v = Pop(); const int32_t i = m.ToInt(Pop()); const Value to = Pop(); m.stage->SetProperty(to.AsObject() ? to.object : m.stage->Target(m_clip, m.ToText(to)), i, v); break; }
            case 0x26: { const std::u16string s = PopText(); if (m.trace) m.trace(s); break; }
            case 0x2B: { const Value v = Pop(), cls = Pop(); Push(m.IsA(v, cls) ? v : Value::Nothing()); break; }
            case 0x34: Push(std::floor(m.now ? m.now() : 0.0)); break;
            case 0x3A: { const std::u16string name = PopText(); Push(m.Delete(Pop().AsObject(), name)); break; }
            case 0x3B:
            {
                const std::u16string name = PopText();
                Value v, of;
                Push(Look(name, v, &of) && m.Delete(of.AsObject() ? of.object : variables, name.substr(name.find_last_of(u".:") + 1)));
                break;
            }
            case 0x3C:
            {
                const Value v = Pop();
                const std::u16string name = PopText();
                if (variables)
                    variables->Put(name, v);
                else
                    m.Set(m_clip, name, v);
                break;
            }
            case 0x3D: CallNamed(); break;
            case 0x3E: return Pop();
            case 0x3F: { const double b = PopNumber(), a = PopNumber(); Push(std::fmod(a, b)); break; }
            case 0x40:
            {
                const std::u16string name = PopText();
                const std::vector<Value> values = PopValues();
                Value cls;
                if (!Look(name, cls) || !cls.AsObject())
                    m.unknown[u"new " + name]++;
                Push(m.New(cls, values));
                break;
            }
            case 0x41:
            {
                const std::u16string name = PopText();
                Object* const in = variables ? variables : m_clip;
                if (in && !in->Own(name))
                    in->Put(name, {});
                break;
            }
            case 0x42: Push(m.MakeList(PopValues())); break;
            case 0x43:
            {
                const int32_t count = m.ToInt(Pop());
                Object* const one = m.MakeObject();
                std::vector<std::pair<std::u16string, Value>> all;
                for (int32_t i = 0; i < count && !m_stack.empty(); i++)
                {
                    const Value v = Pop();
                    all.push_back({ PopText(), v });
                }
                for (const auto& [name, v] : all)
                    m.Set(one, name, v);
                Push(one);
                break;
            }
            case 0x44:
            {
                const Value v = Pop();
                constexpr const char16_t* kNames[] = { u"undefined", u"null", u"boolean", u"number", u"string", u"object" };
                Push(v.AsObject() ? v.object->KindName() : kNames[v.kind]);
                break;
            }
            case 0x45: { const Value v = Pop(); const std::u16string path = v.AsObject() ? m.stage->PathOf(v.object) : u""; Push(path.empty() ? Value() : Value(path)); break; }
            case 0x47:
            {
                const Value b = m.ToSimple(Pop(), true), a = m.ToSimple(Pop(), true);
                if (a.IsText() || b.IsText())
                    Push(m.ToText(a) + m.ToText(b));
                else
                    Push(m.ToNumber(a) + m.ToNumber(b));
                break;
            }
            case 0x48: { const Value b = Pop(), a = Pop(); Push(m.IsLess(a, b)); break; }
            case 0x49: { const Value b = Pop(), a = Pop(); Push(m.AreEqual(a, b)); break; }
            case 0x4A: Push(PopNumber()); break;
            case 0x4B: Push(PopText()); break;
            case 0x4C: { const Value v = Pop(); Push(v), Push(v); break; }
            case 0x4D: { const Value b = Pop(), a = Pop(); Push(b), Push(a); break; }
            case 0x4E: { const std::u16string name = PopText(); const Value of = Pop(); Push(m.Get(of, name)); break; }
            case 0x4F: { const Value v = Pop(); const std::u16string name = PopText(); m.Set(Pop(), name, v); break; }
            case 0x50: Push(PopNumber() + 1); break;
            case 0x51: Push(PopNumber() - 1); break;
            case 0x52: CallMethod(); break;
            case 0x53:
            {
                const Value name = Pop(), of = Pop();
                const std::vector<Value> values = PopValues();
                const std::u16string word = name.IsEmpty() ? u"" : m.ToText(name);
                const Value cls = word.empty() ? of : m.Get(of, word);
                if (!cls.AsObject())
                    m.unknown[u"new ." + word]++;
                Push(m.New(cls, values));
                break;
            }
            case 0x54: { const Value cls = Pop(); Push(m.IsA(Pop(), cls)); break; }
            case 0x55:
            {
                const Value of = Pop();
                Push(Value::Nothing());
                const std::vector<std::u16string> names = m.Names(of.AsObject());
                for (size_t i = names.size(); i-- > 0;)
                    Push(names[i]);
                break;
            }
            case 0x60: whole([](int32_t a, int32_t b) { return a & b; }); break;
            case 0x61: whole([](int32_t a, int32_t b) { return a | b; }); break;
            case 0x62: whole([](int32_t a, int32_t b) { return a ^ b; }); break;
            case 0x63: whole([](int32_t a, int32_t b) { return int32_t(uint32_t(a) << (b & 31)); }); break;
            case 0x64: whole([](int32_t a, int32_t b) { return a >> (b & 31); }); break;
            case 0x65: whole([](int32_t a, int32_t b) { return uint32_t(a) >> (b & 31); }); break;
            case 0x66: { const Value b = Pop(), a = Pop(); Push(Machine::AreSame(a, b)); break; }
            case 0x67: { const Value b = Pop(), a = Pop(); Push(m.IsLess(b, a)); break; }
            case 0x69: // class … extends
            {
                const Value super = Pop(), cls = Pop();
                if (!cls.AsObject())
                    break;
                Object* const prototype = m.MakeObject();
                prototype->parent = m.Get(super, u"prototype").AsObject();
                prototype->Put(u"__constructor__", super, Property::Hidden);
                cls.object->Put(u"prototype", prototype, Property::Hidden);
                break;
            }
            case 0x81: m.stage->Go(m_clip, double(u16(0)) + 1, false); break;
            case 0x83: { size_t i = 0; const std::u16string url = text(i); m.stage->GetUrl(url, text(i)); break; }
            case 0x87: need(0, 1); if (with[0] < registers.size()) registers[with[0]] = m_stack.empty() ? Value() : m_stack.back(); break;
            case 0x88:
            {
                std::vector<std::u16string> all;
                size_t i = 2;
                for (uint32_t n = u16(0); n; n--)
                    all.push_back(text(i));
                pool = std::make_shared<const std::vector<std::u16string>>(std::move(all));
                break;
            }
            case 0x8C: { size_t i = 0; m.stage->Go(m_clip, text(i), false); break; }
            case 0x8E:
            case 0x9B: Define(action, with, code, at); break;
            case 0x96:
                for (size_t i = 0; i < with.size();)
                {
                    const uint8_t kind = with[i++];
                    switch (kind)
                    {
                    case 0: Push(text(i)); break;
                    case 1: Push(std::bit_cast<float>(u32(i))), i += 4; break;
                    case 2: Push(Value::Nothing()); break;
                    case 3: Push({}); break;
                    case 4: need(i, 1), Push(with[i] < registers.size() ? registers[with[i]] : Value()), i++; break;
                    case 5: need(i, 1), Push(with[i++] != 0); break;
                    case 6: { const uint64_t high = u32(i); Push(std::bit_cast<double>(high << 32 | u32(i + 4))), i += 8; break; }
                    case 7: Push(int32_t(u32(i))), i += 4; break;
                    case 8:
                    case 9:
                    {
                        need(i, 1);
                        const size_t n = kind == 8 ? with[i] : u16(i);
                        i += kind == 8 ? 1 : 2;
                        Push(n < pool->size() ? Value((*pool)[n]) : Value());
                        break;
                    }
                    default: throw FormatError("a value of an unknown kind in a movie's code: " + std::to_string(kind));
                    }
                }
                break;
            case 0x99: jump(int16_t(u16(0))); break;
            case 0x9D: if (m.ToBool(Pop())) jump(int16_t(u16(0))); break;
            case 0x9F: need(0, 1); m.stage->Go(m_clip, Pop(), with[0] & 1); break;
            default: throw NotWritten("the action " + std::to_string(action) + " of a movie's code");
            }
        }
        return {};
    }

    Value Machine::Run(const Value& what, const Value& self, std::span<const Value> values, Object* home)
    {
        Object* object = what.AsObject();
        if (const Super* const super = object ? dynamic_cast<Super*>(object) : nullptr) // super(…)
        {
            const Property* const above = super->home ? super->home->Own(u"__constructor__") : nullptr;
            const Value cls = above ? above->value : Value();
            return Run(cls, super->self, values, Get(cls, u"prototype").AsObject());
        }
        Function* const function = dynamic_cast<Function*>(object);
        if (!function)
            return {};
        if (m_depth >= kDeepest)
            throw ScriptError("a movie's code calls itself without an end");
        struct Deeper
        {
            uint32_t& depth;
            explicit Deeper(uint32_t& d) : depth(d) { depth++; }
            ~Deeper() { depth--; }
        } const deeper(m_depth);
        if (!function->script)
        {
            Call call{ *this, self, values };
            return function->native ? function->native(call) : Value();
        }

        const ScriptCode& script = *function->script;
        Runner runner(*this, script.movie, function->clip);
        runner.scopes = function->scopes, runner.pool = script.pool;
        runner.variables = Make<Object>();
        runner.scopes.push_back(runner.variables);
        runner.self = self;
        enum { kThis = 1, kNoThis = 2, kValues = 4, kNoValues = 8, kSuper = 16, kNoSuper = 32, kRoot = 64, kParent = 128, kGlobal = 256 };
        runner.registers.resize(script.newer ? std::max<size_t>(script.registers, 1) : 4);
        const auto all_values = [&] { List* const list = MakeList({ values.begin(), values.end() }); list->Put(u"callee", function, Property::Hidden); return list; };
        const auto super = [&]() -> Value {
            Object* from = home;
            if (!from)
                from = self.AsObject() ? self.object->parent : nullptr;
            if (!from)
                return {};
            Super* const one = Make<Super>();
            one->self = self, one->home = from;
            return one;
        };
        size_t next = 1;
        const auto put = [&](Value v) { if (next < runner.registers.size()) runner.registers[next] = std::move(v); next++; };
        if (script.flags & kThis)
            put(self);
        if (script.flags & kValues)
            put(all_values());
        else if (!(script.flags & kNoValues))
            runner.variables->Put(u"arguments", all_values());
        if (script.flags & kSuper)
            put(super());
        else if (!(script.flags & kNoSuper))
            runner.variables->Put(u"super", super());
        if (script.flags & kRoot)
            put(stage && function->clip ? Value(stage->Root(function->clip)) : Value());
        if (script.flags & kParent)
            put(stage && function->clip ? Value(stage->Parent(function->clip)) : Value());
        if (script.flags & kGlobal)
            put(global);
        for (size_t i = 0; i < script.parameters.size(); i++)
        {
            const auto& [place, name] = script.parameters[i];
            const Value v = i < values.size() ? values[i] : Value();
            if (!place)
                runner.variables->Put(name, v);
            else if (place < runner.registers.size())
                runner.registers[place] = v;
        }
        return runner.Run(script.code);
    }

    Value Machine::RunMethod(const Value& of, const std::u16string& name, std::span<const Value> values)
    {
        Value function;
        Object* home = nullptr;
        if (!of.AsObject() || !Find(of.object, name, function, &home) || !function.AsObject())
            return {};
        return Run(function, of, values, home);
    }

    void Machine::Construct(Object* object, Function* cls, std::span<const Value> values)
    {
        Object* const prototype = Get(cls, u"prototype").AsObject();
        object->parent = prototype;
        object->Put(u"__constructor__", cls, Property::Hidden);
        Run(cls, object, values, prototype);
    }

    Value Machine::New(const Value& what, std::span<const Value> values)
    {
        Function* const cls = dynamic_cast<Function*>(what.AsObject());
        if (!cls)
            return {};
        Object* const prototype = Get(what, u"prototype").AsObject();
        // A script's class that extends a native one is made as that is
        Function* maker = cls;
        uint32_t steps = 0;
        for (Object* at = prototype; at && maker && !maker->make && ++steps < 256; at = at->parent)
        {
            const Property* const above = at->Own(u"__constructor__");
            maker = above ? dynamic_cast<Function*>(above->value.AsObject()) : maker->native ? nullptr : maker;
        }
        Object* const object = maker && maker->make ? maker->make(*this) : Make<Object>();
        object->parent = prototype;
        if (cls->native)
        {
            Call call{ *this, object, values, true };
            const Value r = cls->native(call);
            return r.AsObject() ? r : Value(object);
        }
        object->Put(u"__constructor__", cls, Property::Hidden);
        const Value r = Run(cls, object, values, prototype);
        return r.AsObject() && r.object != object && dynamic_cast<Function*>(r.object) ? r : Value(object);
    }

    void Machine::RunCode(const std::shared_ptr<const Movie>& movie, Code code, Object* clip)
    {
        Runner runner(*this, movie, clip);
        runner.self = clip;
        runner.registers.resize(4); // the four that all code outside of functions shares
        struct Deeper
        {
            uint32_t& depth;
            explicit Deeper(uint32_t& d) : depth(d) { depth++; }
            ~Deeper() { depth--; }
        } const deeper(m_depth);
        runner.Run(code);
    }
}
