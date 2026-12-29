#pragma once
// ActionScript 2 as Flash movies of versions 8 to 10 have it: values, objects, and the machine that runs a movie's code. The language is that of Adobe's
// "SWF File Format Specification" (the actions) and ECMA-262, third edition (the operators); nothing here knows what is on the screen.

#include "movie.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Native::Flash
{
    class Machine;
    struct Object;
    struct Function;

    struct Value
    {
        enum Kind : uint8_t { Undefined, Null, Bool, Number, Text, Thing };

        Value() = default;
        Value(bool v) : kind(Bool), number(v) {}
        Value(double v) : kind(Number), number(v) {}
        Value(float v) : kind(Number), number(v) {}
        Value(int32_t v) : kind(Number), number(v) {}
        Value(uint32_t v) : kind(Number), number(v) {}
        Value(std::u16string v) : kind(Text), text(std::make_shared<const std::u16string>(std::move(v))) {}
        Value(const char16_t* v) : Value(std::u16string(v)) {}
        Value(Object* v) : kind(v ? Thing : Null), object(v) {}
        static Value Nothing() { return Value(static_cast<Object*>(nullptr)); }

        bool IsUndefined() const { return kind == Undefined; }
        bool IsEmpty() const { return kind <= Null; } // undefined or null
        bool IsText() const { return kind == Text; }
        bool IsNumber() const { return kind == Number; }
        Object* AsObject() const { return kind == Thing ? object : nullptr; }

        Kind kind = Undefined;
        double number = 0; // also of a Bool
        Object* object = nullptr;
        std::shared_ptr<const std::u16string> text;
    };

    // What a function is called with
    struct Call
    {
        Machine& machine;
        Value self;
        std::span<const Value> values;
        bool making = false; // by `new`
        Value operator[](size_t i) const { return i < values.size() ? values[i] : Value(); }
        size_t Count() const { return values.size(); }
    };
    using NativeCode = std::function<Value(Call&)>;

    struct Property
    {
        enum : uint8_t { Hidden = 1, Kept = 2, Fixed = 4 }; // from `for … in`, from `delete`, from being changed
        Value value;
        Function *getter = nullptr, *setter = nullptr; // of `addProperty`
        uint8_t flags = 0;
        uint64_t order = 0; // they are gone through from the newest to the oldest
    };

    class Marker // finds what is still in use
    {
    public:
        void operator()(const Value& v) { (*this)(v.AsObject()); }
        void operator()(Object* object);
        void Finish();

    private:
        std::vector<Object*> m_open;
    };

    struct Object
    {
        Object() = default;
        Object(const Object&) = delete;
        Object& operator=(const Object&) = delete;
        virtual ~Object() = default;

        // What the object itself knows by a name, before its properties: the length of a list, the place of a clip
        virtual bool GetSpecial(Machine&, const std::u16string&, Value&) { return false; }
        virtual bool SetSpecial(Machine&, const std::u16string&, const Value&) { return false; }
        virtual void NamesOf(Machine&, std::vector<std::u16string>&) {} // the special ones that `for … in` finds
        virtual void Mark(Marker& marker);
        virtual const char16_t* KindName() const { return u"object"; } // of `typeof`
        virtual Value Simple() const { return {}; }                    // of a number, text or bool in an object
        virtual bool IsGone() const { return false; }                  // a clip that was removed

        Property* Own(const std::u16string& name);
        void Put(const std::u16string& name, Value value, uint8_t flags = 0);

        Object* parent = nullptr; // __proto__
        std::unordered_map<std::u16string, Property> own;
        std::vector<Object*> interfaces;
        uint32_t mark = 0;
    };

    struct ScriptCode // of a function in a movie
    {
        std::shared_ptr<const Movie> movie;
        Code code;
        std::shared_ptr<const std::vector<std::u16string>> pool;
        std::vector<std::pair<uint8_t, std::u16string>> parameters; // a register, or 0 for a variable
        uint16_t flags = 0;
        uint8_t registers = 0;
        bool newer = false; // DefineFunction2
    };

    struct Function : Object
    {
        const char16_t* KindName() const override { return u"function"; }
        void Mark(Marker& marker) override;

        NativeCode native; // or else a script's
        std::shared_ptr<const ScriptCode> script;
        std::vector<Object*> scopes; // from the outermost
        Object* clip = nullptr;      // where it was defined
        std::function<Object*(Machine&)> make; // what `new` begins with; a plain object if there is none
    };

    struct List : Object
    {
        std::vector<Value> values;
        bool GetSpecial(Machine&, const std::u16string& name, Value& out) override;
        bool SetSpecial(Machine&, const std::u16string& name, const Value& v) override;
        void NamesOf(Machine&, std::vector<std::u16string>& out) override;
        void Mark(Marker& marker) override;
    };

    struct Boxed : Object // new Number(3)
    {
        Value value;
        Value Simple() const override { return value; }
        bool GetSpecial(Machine&, const std::u16string& name, Value& out) override;
    };

    struct Super : Object // `super` within a method
    {
        const char16_t* KindName() const override { return u"object"; }
        void Mark(Marker& marker) override;
        Value self;
        Object* home = nullptr; // the prototype that the method was found in
    };

    // What a movie's code asks of the clip that it runs in
    struct Stage
    {
        virtual ~Stage() = default;
        virtual void Play(Object* clip, bool play) = 0;
        virtual void Go(Object* clip, const Value& frame, bool play) = 0; // a number from 1, or a label
        virtual Value GetProperty(Object* clip, int32_t index) = 0;
        virtual void SetProperty(Object* clip, int32_t index, const Value& v) = 0;
        virtual Object* Root(Object* clip) = 0;
        virtual Object* Parent(Object* clip) = 0;
        virtual Object* Level(int32_t number) = 0;
        virtual Object* Target(Object* clip, const std::u16string& path) = 0;
        virtual std::u16string PathOf(Object* clip) = 0; // empty if it is no clip
        virtual void GetUrl(const std::u16string& url, const std::u16string& target) = 0;
    };

    class Machine
    {
    public:
        Machine();
        ~Machine();
        Machine(const Machine&) = delete;
        Machine& operator=(const Machine&) = delete;

        // ---- Objects ----
        template <typename T, typename... A>
        T* Make(A&&... a)
        {
            auto one = std::make_unique<T>(std::forward<A>(a)...);
            T* const raw = one.get();
            m_objects.push_back(std::move(one));
            return raw;
        }
        Object* MakeObject();
        List* MakeList(std::vector<Value> values = {});
        Function* MakeFunction(NativeCode code);
        // `global.name`, with a prototype
        Function* MakeClass(Object* in, const std::u16string& name, NativeCode code, Object* parent = nullptr);
        void Method(Object* in, const std::u16string& name, NativeCode code);
        Object* PrototypeOf(const std::u16string& path); // of a class by its name, or null
        // Frees what is no longer in use. Never while code runs
        void Clean();
        std::function<void(Marker&)> marks; // what else is in use
        size_t Count() const { return m_objects.size(); }

        // ---- Values ----
        double ToNumber(const Value& v);
        int32_t ToInt(const Value& v);
        bool ToBool(const Value& v) const;
        std::u16string ToText(const Value& v);
        Object* ToObject(const Value& v); // null for undefined and null
        Value ToSimple(const Value& v, bool number);
        bool AreEqual(const Value& a, const Value& b);
        static bool AreSame(const Value& a, const Value& b); // ===
        Value IsLess(const Value& a, const Value& b);
        bool IsA(const Value& v, const Value& cls);
        static std::u16string NumberText(double v, int base = 10);
        static double ParseNumber(const std::u16string& text);

        // ---- Members ----
        Value Get(const Value& of, const std::u16string& name);
        void Set(const Value& of, const std::u16string& name, const Value& v);
        // As `Get`; also the object of the chain that has it
        bool Find(Object* of, const std::u16string& name, Value& out, Object** home = nullptr, const Value* self = nullptr);
        bool Has(Object* of, const std::u16string& name);
        bool Delete(Object* of, const std::u16string& name);
        std::vector<std::u16string> Names(Object* of); // for `for … in`, first the newest

        // ---- Calls ----
        Value Run(const Value& function, const Value& self, std::span<const Value> values, Object* home = nullptr);
        Value RunMethod(const Value& of, const std::u16string& name, std::span<const Value> values = {});
        Value New(const Value& cls, std::span<const Value> values);
        // Runs a class's constructor on something that is there already
        void Construct(Object* object, Function* cls, std::span<const Value> values = {});
        void RunCode(const std::shared_ptr<const Movie>& movie, Code code, Object* clip);

        Object* global = nullptr;
        Stage* stage = nullptr;
        std::function<double()> now;         // milliseconds, of getTimer
        std::function<double()> random;      // from 0 to 1
        std::function<void(const std::u16string&)> trace;
        std::map<std::u16string, uint32_t> unknown; // native functions that were called and are not there
        Object *object_prototype = nullptr, *function_prototype = nullptr, *list_prototype = nullptr, *text_prototype = nullptr, *number_prototype = nullptr, *bool_prototype = nullptr;

    private:
        friend class Runner;
        void MakeLanguage(); // script_language.cpp
        std::vector<std::unique_ptr<Object>> m_objects;
        uint32_t m_mark = 0, m_depth = 0;
    };
}
