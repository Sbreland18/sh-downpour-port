// The classes and functions that ActionScript 2 itself brings: Object, Function, Array, String, Number, Boolean, Math.

#include "script.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace Native::Flash
{
    namespace
    {
        constexpr double kNoNumber = std::numeric_limits<double>::quiet_NaN();

        // A place in a text or a list: from its end if it is negative
        size_t Place(double at, size_t count)
        {
            if (std::isnan(at))
                at = 0;
            if (at < 0)
                at = std::max(at + double(count), 0.0);
            return size_t(std::min(at, double(count)));
        }
        double Whole(Call& c, size_t i, double otherwise)
        {
            if (i >= c.Count())
                return otherwise;
            const double v = c.machine.ToNumber(c[i]);
            return std::isnan(v) ? 0 : std::trunc(v);
        }
        std::u16string InBase(double v, int32_t base)
        {
            return base == 2 || base == 8 || base == 10 || base == 16 ? Machine::NumberText(v, base) : Machine::NumberText(std::trunc(std::clamp(v, -2147483648.0, 2147483647.0))); // there are no others
        }
        char16_t Lower(char16_t c) { return (c >= u'A' && c <= u'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? char16_t(c + 32) : c; }
        char16_t Upper(char16_t c) { return (c >= u'a' && c <= u'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? char16_t(c - 32) : c; }

        void MakeObjects(Machine& m, Object* prototype)
        {
            m.Method(prototype, u"hasOwnProperty", [](Call& c) -> Value {
                Object* const self = c.machine.ToObject(c.self);
                const std::u16string name = c.machine.ToText(c[0]);
                Value there;
                return self && (self->Own(name) || (self->GetSpecial(c.machine, name, there) && !there.IsUndefined()));
            });
            m.Method(prototype, u"addProperty", [](Call& c) -> Value {
                Object* const self = c.self.AsObject();
                const std::u16string name = c.machine.ToText(c[0]);
                Function *const getter = dynamic_cast<Function*>(c[1].AsObject()), *const setter = dynamic_cast<Function*>(c[2].AsObject());
                if (!self || !getter)
                    return false;
                const Property* const before = self->Own(name);
                self->Put(name, {}, before ? before->flags : uint8_t(0));
                Property& one = *self->Own(name);
                one.getter = getter, one.setter = setter;
                return true;
            });
            m.Method(prototype, u"isPrototypeOf", [](Call& c) -> Value {
                uint32_t steps = 0;
                for (Object* at = c[0].AsObject() ? c[0].object->parent : nullptr; at && ++steps < 256; at = at->parent)
                    if (at == c.self.AsObject())
                        return true;
                return false;
            });
            m.Method(prototype, u"isPropertyEnumerable", [](Call& c) -> Value {
                const Property* const one = c.self.AsObject() ? c.self.object->Own(c.machine.ToText(c[0])) : nullptr;
                return one && !(one->flags & Property::Hidden);
            });
            m.Method(prototype, u"toString", [](Call& c) -> Value { return dynamic_cast<Function*>(c.self.AsObject()) ? u"[type Function]" : u"[object Object]"; });
            m.Method(prototype, u"valueOf", [](Call& c) -> Value { return c.self; });
        }

        void MakeFunctions(Machine& m, Object* prototype)
        {
            m.Method(prototype, u"call", [](Call& c) -> Value { return c.machine.Run(c.self, c[0], c.values.empty() ? c.values : c.values.subspan(1)); });
            m.Method(prototype, u"apply", [](Call& c) -> Value {
                const List* const values = dynamic_cast<List*>(c[1].AsObject());
                const std::vector<Value> with = values ? values->values : std::vector<Value>();
                return c.machine.Run(c.self, c[0], with);
            });
        }

        // ---- Lists ----

        enum SortBy : int32_t { kNoCase = 1, kDescending = 2, kUnique = 4, kIndices = 8, kNumbers = 16 };

        // Sorted as `less` says (an answer over 0: the first comes later); a comparison of a script may contradict itself
        void Sort(std::vector<Value>& all, const std::function<double(const Value&, const Value&)>& compare)
        {
            if (all.size() < 2)
                return;
            std::vector<Value> first(all.begin(), all.begin() + std::ptrdiff_t(all.size() / 2)), second(all.begin() + std::ptrdiff_t(all.size() / 2), all.end());
            Sort(first, compare), Sort(second, compare);
            size_t i = 0, k = 0;
            for (Value& one : all)
                one = k == second.size() || (i < first.size() && !(compare(first[i], second[k]) > 0)) ? first[i++] : second[k++];
        }
        double Compare(Machine& m, const Value& a, const Value& b, int32_t by)
        {
            double r = 0;
            if (by & kNumbers && !a.IsText() && !b.IsText())
                r = m.ToNumber(a) - m.ToNumber(b);
            else
            {
                std::u16string x = m.ToText(a), y = m.ToText(b);
                if (by & kNoCase)
                    std::transform(x.begin(), x.end(), x.begin(), Lower), std::transform(y.begin(), y.end(), y.begin(), Lower);
                r = double(x.compare(y));
            }
            return by & kDescending ? -r : r;
        }

        void MakeLists(Machine& m, Object* prototype)
        {
            const auto method = [&](const char16_t* name, auto code) {
                m.Method(prototype, name, [code](Call& c) -> Value {
                    List* const list = dynamic_cast<List*>(c.self.AsObject());
                    return list ? code(c, list->values) : Value();
                });
            };
            using Values = std::vector<Value>;
            method(u"push", [](Call& c, Values& all) -> Value { return all.insert(all.end(), c.values.begin(), c.values.end()), double(all.size()); });
            method(u"unshift", [](Call& c, Values& all) -> Value { return all.insert(all.begin(), c.values.begin(), c.values.end()), double(all.size()); });
            method(u"pop", [](Call&, Values& all) -> Value {
                if (all.empty())
                    return {};
                const Value last = all.back();
                return all.pop_back(), last;
            });
            method(u"shift", [](Call&, Values& all) -> Value {
                if (all.empty())
                    return {};
                const Value first = all.front();
                return all.erase(all.begin()), first;
            });
            method(u"reverse", [](Call& c, Values& all) -> Value { return std::reverse(all.begin(), all.end()), c.self; });
            method(u"slice", [](Call& c, Values& all) -> Value {
                const size_t from = Place(Whole(c, 0, 0), all.size()), to = Place(Whole(c, 1, double(all.size())), all.size());
                return c.machine.MakeList(from < to ? Values(all.begin() + std::ptrdiff_t(from), all.begin() + std::ptrdiff_t(to)) : Values());
            });
            method(u"splice", [](Call& c, Values& all) -> Value {
                if (!c.Count())
                    return {};
                const size_t from = Place(Whole(c, 0, 0), all.size()), left = all.size() - from;
                const size_t count = size_t(std::clamp(Whole(c, 1, double(left)), 0.0, double(left)));
                const auto at = all.begin() + std::ptrdiff_t(from);
                List* const taken = c.machine.MakeList(Values(at, at + std::ptrdiff_t(count)));
                all.erase(at, at + std::ptrdiff_t(count));
                if (c.Count() > 2)
                    all.insert(all.begin() + std::ptrdiff_t(from), c.values.begin() + 2, c.values.end());
                return taken;
            });
            method(u"concat", [](Call& c, Values& all) -> Value {
                Values out = all;
                for (const Value& v : c.values)
                    if (const List* const more = dynamic_cast<List*>(v.AsObject()))
                        out.insert(out.end(), more->values.begin(), more->values.end());
                    else
                        out.push_back(v);
                return c.machine.MakeList(std::move(out));
            });
            const auto join = [](Machine& machine, const Values& all, const std::u16string& between) {
                std::u16string out;
                for (size_t i = 0; i < all.size(); i++)
                    out += (i ? between : u"") + machine.ToText(all[i]);
                return out;
            };
            method(u"join", [join](Call& c, Values& all) -> Value { const Values now = all; return join(c.machine, now, !c.Count() ? u"," : c.machine.ToText(c[0])); });
            for (const char16_t* const name : { u"toString", u"valueOf" })
                method(name, [join](Call& c, Values& all) -> Value { const Values now = all; return join(c.machine, now, u","); });
            method(u"sort", [](Call& c, Values& all) -> Value {
                Values sorted = all; // what compares may change the list
                const bool own = dynamic_cast<Function*>(c[0].AsObject());
                const int32_t by = c.machine.ToInt(own ? c[1] : c[0]);
                const auto compare = [&](const Value& a, const Value& b) {
                    const Value both[] = { a, b };
                    return own ? c.machine.ToNumber(c.machine.Run(c[0], {}, both)) * (by & kDescending ? -1 : 1) : Compare(c.machine, a, b, by);
                };
                Sort(sorted, compare);
                if (by & kUnique)
                    for (size_t i = 1; i < sorted.size(); i++)
                        if (compare(sorted[i - 1], sorted[i]) == 0)
                            return {}; // and nothing is sorted
                return dynamic_cast<List*>(c.self.AsObject())->values = std::move(sorted), c.self;
            });
            method(u"sortOn", [](Call& c, Values& all) -> Value {
                std::vector<std::pair<std::u16string, int32_t>> fields;
                const List *const names = dynamic_cast<List*>(c[0].AsObject()), *const ways = dynamic_cast<List*>(c[1].AsObject());
                if (names)
                    for (size_t i = 0; i < names->values.size(); i++)
                        fields.push_back({ c.machine.ToText(names->values[i]), c.machine.ToInt(ways && i < ways->values.size() ? ways->values[i] : ways ? Value() : c[1]) });
                else
                    fields.push_back({ c.machine.ToText(c[0]), c.machine.ToInt(c[1]) });
                Values sorted = all;
                Sort(sorted, [&](const Value& a, const Value& b) {
                    for (const auto& [name, by] : fields)
                        if (const double r = Compare(c.machine, c.machine.Get(a, name), c.machine.Get(b, name), by); r != 0)
                            return r;
                    return 0.0;
                });
                return dynamic_cast<List*>(c.self.AsObject())->values = std::move(sorted), c.self;
            });
        }

        // ---- Texts ----

        void MakeTexts(Machine& m, Function* cls, Object* prototype)
        {
            const auto method = [&](const char16_t* name, auto code) {
                m.Method(prototype, name, [code](Call& c) -> Value { return code(c, c.machine.ToText(c.self)); });
            };
            using Text = std::u16string;
            m.Method(cls, u"fromCharCode", [](Call& c) -> Value {
                Text out;
                for (const Value& v : c.values)
                    out.push_back(char16_t(c.machine.ToInt(v)));
                return out;
            });
            method(u"toString", [](Call&, const Text& s) -> Value { return s; });
            method(u"valueOf", [](Call&, const Text& s) -> Value { return s; });
            method(u"charAt", [](Call& c, const Text& s) -> Value { const double i = std::trunc(c.machine.ToNumber(c[0])); return i >= 0 && i < double(s.size()) ? s.substr(size_t(i), 1) : Text(); });
            method(u"charCodeAt", [](Call& c, const Text& s) -> Value { const double i = std::trunc(c.machine.ToNumber(c[0])); return i >= 0 && i < double(s.size()) ? double(s[size_t(i)]) : kNoNumber; });
            method(u"concat", [](Call& c, Text s) -> Value {
                for (const Value& v : c.values)
                    s += c.machine.ToText(v);
                return s;
            });
            method(u"indexOf", [](Call& c, const Text& s) -> Value {
                const Text what = c.machine.ToText(c[0]);
                const size_t at = what.empty() ? 0 : s.find(what, size_t(std::clamp(Whole(c, 1, 0), 0.0, double(s.size()))));
                return at == Text::npos ? -1.0 : double(at);
            });
            method(u"lastIndexOf", [](Call& c, const Text& s) -> Value {
                const double from = Whole(c, 1, double(s.size()));
                const Text what = c.machine.ToText(c[0]);
                const size_t at = what.empty() ? s.size() : from < 0 ? Text::npos : s.rfind(what, size_t(std::min(from, double(s.size()))));
                return at == Text::npos ? -1.0 : double(at);
            });
            method(u"slice", [](Call& c, const Text& s) -> Value {
                // The original begins at the first letter if the place lies before it, but takes as many as there are from that place
                const double size = double(s.size()), to = Whole(c, 1, size), number = c.machine.ToNumber(c[0]), place = !c.Count() ? 0 : std::isnan(number) ? -2.0e9 : std::trunc(number);
                const double from = place < 0 ? place + size : place, count = (to < 0 ? to + size : std::min(to, size)) - from;
                return from < size && count > 0 ? s.substr(size_t(std::max(from, 0.0)), size_t(count)) : Text();
            });
            method(u"substr", [](Call& c, const Text& s) -> Value {
                const size_t from = Place(Whole(c, 0, 0), s.size());
                return s.substr(from, size_t(std::clamp(Whole(c, 1, double(s.size())), 0.0, double(s.size()))));
            });
            method(u"substring", [](Call& c, const Text& s) -> Value {
                size_t from = size_t(std::clamp(Whole(c, 0, 0), 0.0, double(s.size()))), to = size_t(std::clamp(Whole(c, 1, double(s.size())), 0.0, double(s.size())));
                if (from >= s.size())
                    return Text();
                if (from > to)
                    std::swap(from, to);
                return s.substr(from, to - from);
            });
            method(u"split", [](Call& c, const Text& s) -> Value {
                std::vector<Value> out;
                const size_t most = size_t(std::clamp(Whole(c, 1, 1e9), 0.0, 1e9));
                if (c[0].IsUndefined())
                    return c.machine.MakeList({ s });
                const Text by = c.machine.ToText(c[0]);
                if (by.empty())
                    for (const char16_t one : s)
                        out.push_back(Text(1, one));
                else
                    for (size_t from = 0;;)
                    {
                        const size_t at = s.find(by, from);
                        out.push_back(s.substr(from, at == Text::npos ? at : at - from));
                        if (at == Text::npos)
                            break;
                        from = at + by.size();
                    }
                if (out.size() > most && !by.empty())
                    out.resize(most);
                return c.machine.MakeList(std::move(out));
            });
            method(u"toLowerCase", [](Call&, Text s) -> Value { return std::transform(s.begin(), s.end(), s.begin(), Lower), s; });
            method(u"toUpperCase", [](Call&, Text s) -> Value { return std::transform(s.begin(), s.end(), s.begin(), Upper), s; });
        }

        void MakeMath(Machine& m)
        {
            Object* const math = m.MakeFunction({}); // `typeof Math` says so
            m.global->Put(u"Math", math, Property::Hidden);
            const std::pair<const char16_t*, double> kValues[] = { { u"PI", std::numbers::pi }, { u"E", std::numbers::e }, { u"LN2", std::numbers::ln2 }, { u"LN10", std::numbers::ln10 }, { u"LOG2E", std::numbers::log2e },
                { u"LOG10E", std::numbers::log10e }, { u"SQRT2", std::numbers::sqrt2 }, { u"SQRT1_2", std::numbers::sqrt2 / 2 } };
            for (const auto& [name, value] : kValues)
                math->Put(name, value); // they can be changed and deleted
            const std::pair<const char16_t*, double (*)(double)> kOne[] = { { u"abs", [](double v) { return std::fabs(v); } }, { u"ceil", [](double v) { return std::ceil(v); } }, { u"floor", [](double v) { return std::floor(v); } },
                { u"round", [](double v) { return std::floor(v + 0.5); } }, { u"sqrt", [](double v) { return std::sqrt(v); } }, { u"sin", [](double v) { return std::sin(v); } }, { u"cos", [](double v) { return std::cos(v); } },
                { u"tan", [](double v) { return std::tan(v); } }, { u"asin", [](double v) { return std::asin(v); } }, { u"acos", [](double v) { return std::acos(v); } }, { u"atan", [](double v) { return std::atan(v); } },
                { u"exp", [](double v) { return std::exp(v); } }, { u"log", [](double v) { return std::log(v); } } };
            for (const auto& [name, code] : kOne)
                m.Method(math, name, [code](Call& c) -> Value { return code(c.machine.ToNumber(c[0])); }), math->Own(name)->flags |= Property::Kept;
            m.Method(math, u"atan2", [](Call& c) -> Value { return std::atan2(c.machine.ToNumber(c[0]), c.machine.ToNumber(c[1])); });
            m.Method(math, u"pow", [](Call& c) -> Value { return std::pow(c.machine.ToNumber(c[0]), c.machine.ToNumber(c[1])); });
            m.Method(math, u"random", [](Call& c) -> Value { return c.machine.random ? c.machine.random() : 0.0; });
            for (const bool most : { false, true })
                m.Method(math, most ? u"max" : u"min", [most](Call& c) -> Value {
                    if (c.Count() < 2)
                        return kNoNumber;
                    const double a = c.machine.ToNumber(c[0]), b = c.machine.ToNumber(c[1]);
                    return (most ? a > b : a < b) ? a : b; // the second one if the first is no number
                });
        }

        // parseInt: a number at the beginning of a text. Without a base, 0x and 0 at the very beginning say one
        double WholeAtBegin(const std::u16string& text, int32_t base, bool has_base)
        {
            size_t i = 0;
            const auto is_hex = [&] { return i + 1 < text.size() && text[i] == u'0' && Lower(text[i + 1]) == u'x'; };
            if (!has_base)
                base = is_hex() ? 16 : !text.empty() && text[0] == u'0' ? 8 : 10;
            if (base < 2 || base > 36)
                return kNoNumber;
            while (i < text.size() && (text[i] == u' ' || (text[i] >= u'\t' && text[i] <= u'\r')))
                i++;
            const bool minus = i < text.size() && text[i] == u'-';
            if (minus || (i < text.size() && text[i] == u'+'))
                i++;
            if (base == 16 && is_hex())
                i += 2;
            double v = 0;
            bool any = false;
            for (; i < text.size(); i++, any = true)
            {
                const char16_t c = Lower(text[i]);
                const int32_t digit = c >= u'0' && c <= u'9' ? c - u'0' : c >= u'a' && c <= u'z' ? c - u'a' + 10 : 99;
                if (digit >= base)
                    break;
                v = std::min(v * base + digit, 2147483648.0);
            }
            return !any ? kNoNumber : minus ? -v : std::min(v, 2147483647.0);
        }
        double NumberAtBegin(const std::u16string& text)
        {
            size_t at = 0;
            const double v = Machine::ReadDecimal(text, at);
            return at ? v : kNoNumber;
        }
    }

    void Machine::MakeLanguage()
    {
        object_prototype = Make<Object>();
        function_prototype = MakeObject();
        global = MakeObject();

        // Each class's prototype is known before anything of that kind can be made
        const auto simple = [&](const char16_t* name, Object*& prototype, NativeCode code) {
            Function* const cls = MakeClass(global, name, std::move(code), object_prototype);
            return prototype = Get(cls, u"prototype").AsObject(), cls;
        };
        Function* const object = MakeFunction([](Call& c) -> Value { return !c[0].IsEmpty() ? c.making ? Value(c.machine.ToObject(c[0])) : c[0] : c.making ? c.self : Value(c.machine.MakeObject()); });
        object->Put(u"prototype", object_prototype, Property::Hidden), object_prototype->Put(u"constructor", object, Property::Hidden), global->Put(u"Object", object, Property::Hidden);
        Function* const function = MakeFunction([](Call&) -> Value { return {}; });
        function->Put(u"prototype", function_prototype, Property::Hidden), function_prototype->Put(u"constructor", function, Property::Hidden), global->Put(u"Function", function, Property::Hidden);

        Function* const list = simple(u"Array", list_prototype, [](Call& c) -> Value {
            List* const one = c.making && dynamic_cast<List*>(c.self.AsObject()) ? static_cast<List*>(c.self.object) : c.machine.MakeList();
            if (c.Count() == 1 && c[0].IsNumber())
                one->SetSpecial(c.machine, u"length", c[0]);
            else
                one->values.assign(c.values.begin(), c.values.end());
            return one;
        });
        list->make = [](Machine& m) -> Object* { return m.MakeList(); };
        for (const auto& [name, value] : { std::pair{ u"CASEINSENSITIVE", kNoCase }, { u"DESCENDING", kDescending }, { u"UNIQUESORT", kUnique }, { u"RETURNINDEXEDARRAY", kIndices }, { u"NUMERIC", kNumbers } })
            list->Put(name, int32_t(value), Property::Hidden);

        const auto boxed = [&](const char16_t* name, Object*& prototype, Value (*convert)(Call&)) {
            Function* const cls = simple(name, prototype, [convert](Call& c) -> Value {
                const Value v = convert(c);
                if (Boxed* const one = c.making ? dynamic_cast<Boxed*>(c.self.AsObject()) : nullptr)
                    return one->value = v, c.self;
                return v;
            });
            cls->make = [](Machine& m) -> Object* { return m.Make<Boxed>(); };
            return cls;
        };
        Function* const text = boxed(u"String", text_prototype, [](Call& c) -> Value { return c.Count() ? c.machine.ToText(c[0]) : std::u16string(); });
        Function* const number = boxed(u"Number", number_prototype, [](Call& c) -> Value { return c.Count() ? c.machine.ToNumber(c[0]) : c.making ? kNoNumber : 0.0; });
        boxed(u"Boolean", bool_prototype, [](Call& c) -> Value { return c.machine.ToBool(c[0]); });

        MakeObjects(*this, object_prototype), MakeFunctions(*this, function_prototype), MakeLists(*this, list_prototype), MakeTexts(*this, text, text_prototype), MakeMath(*this);
        for (Object* const prototype : { text_prototype, number_prototype, bool_prototype })
        {
            const bool of_text = prototype == text_prototype;
            Method(prototype, u"valueOf", [](Call& c) -> Value { return c.self.AsObject() ? c.self.object->Simple() : c.self; });
            Method(prototype, u"toString", [of_text](Call& c) -> Value {
                const Value v = c.self.AsObject() ? c.self.object->Simple() : c.self;
                return !of_text && v.IsNumber() && c.Count() ? InBase(v.number, c.machine.ToInt(c[0])) : v.kind == Value::Thing ? std::u16string() : c.machine.ToText(v);
            });
        }
        for (const auto& [name, value] : { std::pair{ u"MAX_VALUE", std::numeric_limits<double>::max() }, { u"MIN_VALUE", std::numeric_limits<double>::min() }, { u"NaN", kNoNumber },
                 { u"POSITIVE_INFINITY", std::numeric_limits<double>::infinity() }, { u"NEGATIVE_INFINITY", -std::numeric_limits<double>::infinity() } })
            number->Put(name, value, Property::Hidden | Property::Kept | Property::Fixed);

        global->Put(u"NaN", kNoNumber, Property::Hidden), global->Put(u"Infinity", std::numeric_limits<double>::infinity(), Property::Hidden);
        Method(global, u"isNaN", [](Call& c) -> Value { return bool(std::isnan(c.machine.ToNumber(c[0]))); });
        Method(global, u"isFinite", [](Call& c) -> Value { return bool(std::isfinite(c.machine.ToNumber(c[0]))); });
        Method(global, u"parseInt", [](Call& c) -> Value { return c.Count() ? Value(WholeAtBegin(c.machine.ToText(c[0]), c.machine.ToInt(c[1]), c.Count() > 1)) : Value(); });
        Method(global, u"parseFloat", [](Call& c) -> Value { return c.Count() ? Value(NumberAtBegin(c.machine.ToText(c[0]))) : Value(); });
        // What `for … in` finds, what can be deleted, what can be changed
        Method(global, u"ASSetPropFlags", [](Call& c) -> Value {
            Object* const of = c[0].AsObject();
            if (!of)
                return {};
            const uint8_t on = uint8_t(c.machine.ToInt(c[2]) & 7), off = uint8_t(c.machine.ToInt(c[3]) & 7);
            const auto change = [&](Property& one) { one.flags = uint8_t((one.flags & ~off) | on); };
            std::vector<std::u16string> names;
            if (c[1].IsEmpty())
            {
                return of->own.Each([&](Members::Member& one) { change(one.property); }), Value();
            }
            if (const List* const list = dynamic_cast<List*>(c[1].AsObject()))
                for (const Value& v : list->values)
                    names.push_back(c.machine.ToText(v));
            else
            {
                const std::u16string all = c.machine.ToText(c[1]);
                for (size_t from = 0; from <= all.size();)
                {
                    const size_t end = std::min(all.find(u',', from), all.size());
                    names.push_back(all.substr(from, end - from)), from = end + 1;
                }
            }
            for (const std::u16string& name : names)
                if (Property* const one = of->Own(name))
                    change(*one);
            return {};
        });
    }
}
