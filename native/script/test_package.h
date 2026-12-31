#pragma once
// Makes a small package for the tests that need no game data.

#include "machine.h"

#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace TestPackage
{
    using namespace Native;

    struct Bytes
    {
        std::vector<uint8_t> data;
        void U8(uint32_t v) { data.push_back(uint8_t(v)); }
        void U16(uint32_t v) { U8(v >> 8), U8(v); }
        void U32(uint32_t v) { U16(v >> 16), U16(v); }
        void Set32(size_t at, uint32_t v)
        {
            for (int i = 0; i < 4; i++)
                data[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
        }
        void Text(const std::string& s)
        {
            U32(uint32_t(s.size() + 1));
            data.insert(data.end(), s.begin(), s.end());
            U8(0);
        }
        void Add(const Bytes& b) { data.insert(data.end(), b.data.begin(), b.data.end()); }
    };

    // Makes the package. Objects are added first, so that code can refer to them by name; their data comes afterwards.
    class Maker
    {
    public:
        struct Object
        {
            std::string kind, name;
            int32_t outer = 0;
            uint64_t flags = 0;
            Bytes data;
            int32_t of_class = 0, made_from = 0; // objects of the package, for one that is of another class than the first
        };

        uint32_t Name(const std::string& n)
        {
            for (size_t i = 0; i < m_names.size(); i++)
                if (m_names[i] == n)
                    return uint32_t(i);
            m_names.push_back(n);
            return uint32_t(m_names.size() - 1);
        }
        int32_t Add(const std::string& kind, const std::string& name, int32_t outer, uint64_t flags = 0)
        {
            m_objects.push_back({ kind, name, outer, flags, {}, 0, 0 });
            return int32_t(m_objects.size());
        }
        // An object of a class of this package, made from another.
        int32_t AddOf(int32_t cls, const std::string& name, int32_t outer, uint64_t flags = 0, int32_t made_from = 0)
        {
            m_objects.push_back({ "Object", name, outer, flags, {}, cls, made_from });
            return int32_t(m_objects.size());
        }
        // A class of another package, which must be in the program already. Before Finish, and in the place of a parent or a type.
        int32_t Import(const std::string& package, const std::string& cls)
        {
            m_imports.push_back({ package, 0 });
            m_imports.push_back({ cls, -1 - int32_t(m_imports.size()) });
            return -1 - int32_t(m_imports.size());
        }
        Bytes& Data(int32_t object) { return m_objects[size_t(object) - 1].data; }
        void PutName(Bytes& b, const std::string& n) // "Name#3" is Name with the number 3, which reads Name_2
        {
            const size_t mark = n.find('#');
            b.U32(Name(n.substr(0, mark))), b.U32(mark == std::string::npos ? 0 : uint32_t(std::stoul(n.substr(mark + 1))));
        }

        std::vector<uint8_t> Finish()
        {
            std::vector<std::string> kinds;
            const auto kind = [&](const std::string& k) -> int32_t { // -1 is the package Core; what Import named and the classes of Core follow
                const int32_t first = -2 - int32_t(m_imports.size());
                for (size_t i = 0; i < kinds.size(); i++)
                    if (kinds[i] == k)
                        return first - int32_t(i);
                kinds.push_back(k);
                return first + 1 - int32_t(kinds.size());
            };
            Bytes exports;
            std::vector<size_t> places;
            for (const Object& o : m_objects)
            {
                int32_t cls = o.kind == "Class" ? 0 : 1; // an object of the class Object, which is the first
                if (o.kind != "Class" && o.kind != "Object")
                    cls = kind(o.kind);
                if (o.of_class)
                    cls = o.of_class;
                exports.U32(uint32_t(cls)), exports.U32(0), exports.U32(uint32_t(o.outer)), PutName(exports, o.name), exports.U32(uint32_t(o.made_from));
                exports.U32(uint32_t(o.flags >> 32) ^ 0x10000), exports.U32(uint32_t(o.flags)); // 0x10000: it is for the player's computer, unless a test asks for the opposite
                exports.U32(uint32_t(o.data.data.size()));
                places.push_back(exports.data.size());
                for (int i = 0; i < 1 + 1 + 1 + 4 + 1; i++)
                    exports.U32(0);
            }
            Bytes imports;
            const auto import = [&](const std::string& name, int32_t outer) { PutName(imports, "Core"), PutName(imports, outer ? "Class" : "Package"), imports.U32(uint32_t(outer)), PutName(imports, name); };
            import("Core", 0);
            for (const auto& [name, outer] : m_imports)
                import(name, outer);
            for (const std::string& k : kinds)
                import(k, -1);

            Bytes w;
            w.U32(0x9E2A83C1), w.U32(756), w.U32(0), w.Text("None"), w.U32(0x8);
            const size_t tables = w.data.size();
            for (int i = 0; i < 6 + 5 + 4; i++)
                w.U32(0);
            w.U32(1);
            for (int i = 0; i < 3 + 2 + 1 + 1; i++)
                w.U32(0);
            const auto table = [&](size_t index, size_t count) {
                w.Set32(tables + index * 8, uint32_t(count));
                w.Set32(tables + index * 8 + 4, uint32_t(w.data.size()));
            };
            table(0, m_names.size());
            for (const std::string& n : m_names)
                w.Text(n), w.U32(0), w.U32(0);
            table(2, 1 + m_imports.size() + kinds.size());
            w.Add(imports);
            table(1, m_objects.size());
            const size_t start = w.data.size();
            w.Add(exports);
            for (size_t i = 0; i < m_objects.size(); i++)
            {
                w.Set32(start + places[i], uint32_t(w.data.size()));
                w.Add(m_objects[i].data);
            }
            return w.data;
        }

    private:
        std::vector<std::string> m_names{ "None" };
        std::vector<Object> m_objects;
        std::vector<std::pair<std::string, int32_t>> m_imports; // name and outer
    };

    // Script code; objects take 8 bytes in the original's memory and 4 in the package.
    struct Code
    {
        Maker& maker;
        Bytes bytes;
        uint32_t objects = 0;

        uint32_t At() const { return uint32_t(bytes.data.size()) + objects * 4; }
        Code& Do(Op op) { return bytes.U8(uint32_t(op)), *this; }
        Code& Native(uint32_t number) { return bytes.U8(number), *this; }
        Code& Variable(Op op, int32_t object) { return Do(op), bytes.U32(uint32_t(object)), objects++, *this; }
        Code& Int(uint32_t v) { return Do(Op::IntConstant), bytes.U32(v), *this; }
        Code& Name(const char* n) { return Do(Op::NameConstant), maker.PutName(bytes, n), *this; }
        Code& Text(const char* t)
        {
            Do(Op::StringConstant);
            bytes.data.insert(bytes.data.end(), t, t + std::strlen(t) + 1);
            return *this;
        }
        size_t Jump(Op op) { return Do(op), bytes.U16(0), bytes.data.size() - 2; }
        void Land(size_t jump) { bytes.data[jump] = uint8_t(At() >> 8), bytes.data[jump + 1] = uint8_t(At()); }
    };

    constexpr uint64_t kParameter = 0x80, kResult = 0x400;
    constexpr uint32_t kDefined = 0x2, kNative = 0x400;

    struct Member
    {
        const char* name;
        const char* kind;
        uint64_t flags = 0;
        int32_t detail = 0;
        int32_t object = 0;
        int32_t count = 1;
    };

    // Writes classes: their variables and functions, chained as the package wants.
    struct Builder
    {
        Maker& m;

        int32_t Variables(int32_t owner, std::vector<Member>& list, int32_t after)
        {
            for (Member& v : list)
                v.object = m.Add(v.kind, v.name, owner);
            for (size_t i = 0; i < list.size(); i++)
            {
                Bytes& b = m.Data(list[i].object);
                b.U32(0), m.PutName(b, "None"), b.U32(uint32_t(i + 1 < list.size() ? list[i + 1].object : after));
                b.U32(uint32_t(list[i].count)), b.U32(uint32_t(list[i].flags >> 32)), b.U32(uint32_t(list[i].flags));
                if (list[i].detail || std::strcmp(list[i].kind, "ByteProperty") == 0) // a byte says which list of names it takes, or none
                    b.U32(uint32_t(list[i].detail));
                if (std::strcmp(list[i].kind, "DelegateProperty") == 0) // its function, and where that was declared
                    b.U32(0), b.U32(0);
            }
            return list.empty() ? after : list[0].object;
        }
        struct Function
        {
            int32_t object = 0;
            std::vector<Member> variables;
        };
        // What a function, a state and a class begin with. `next` is filled in at offset 12, or 4 for the class.
        void Begin(int32_t object, bool is_class, int32_t first_child, const Code* code)
        {
            Bytes& b = m.Data(object);
            b.U32(0);
            if (!is_class)
                m.PutName(b, "None");
            b.U32(0), b.U32(0), b.U32(uint32_t(first_child));
            b.U32(code ? code->At() : 0), b.U32(code ? uint32_t(code->bytes.data.size()) : 0);
            if (code)
                b.Add(code->bytes);
        }
        // A class with its default object, whose values are still to be written (after a first U32, and then the name None).
        struct Class
        {
            int32_t object = 0, defaults = 0;
        };
        Class AddClass(const char* name, int32_t parent, std::vector<Member>& variables, const std::vector<std::pair<const char*, int32_t>>& functions = {}, uint32_t flags = 0, const char* settings = "None", int32_t object = 0, const std::vector<int32_t>& interfaces = {})
        {
            Class c{ object ? object : m.Add("Class", name, 0) };
            c.defaults = m.AddOf(c.object, std::string("Default__") + name, 0, 0x200);
            const int32_t first = Variables(c.object, variables, 0);
            for (size_t i = 0; i < functions.size(); i++)
                m.Data(functions[i].second).Set32(12, uint32_t(i + 1 < functions.size() ? functions[i + 1].second : first));
            Begin(c.object, true, functions.empty() ? first : functions[0].second, nullptr);
            Bytes& b = m.Data(c.object);
            b.Set32(8, uint32_t(parent));
            b.U32(0), b.U16(0xFFFF), b.U32(0), b.U32(uint32_t(functions.size()));
            for (const auto& [function, of] : functions)
                m.PutName(b, function), b.U32(uint32_t(of));
            b.U32(flags), b.U32(0), m.PutName(b, settings), b.U32(0), b.U32(uint32_t(interfaces.size()));
            for (const int32_t one : interfaces)
                b.U32(uint32_t(one)), b.U32(0);
            m.PutName(b, "None"), b.U32(uint32_t(c.defaults));
            m.Data(c.defaults).U32(0);
            return c;
        }
        Function Add(int32_t owner, const char* name, uint32_t number, uint32_t flags, std::vector<Member> list, const std::function<void(Code&, const std::vector<Member>&)>& write)
        {
            Function f{ m.Add("Function", name, owner), std::move(list) };
            const int32_t first = Variables(f.object, f.variables, 0);
            Code code{ m, {} };
            if (write)
                write(code, f.variables);
            code.Do(Op::EndOfScript);
            Begin(f.object, false, first, &code);
            Bytes& b = m.Data(f.object);
            b.U16(number), b.U8(0), b.U32(flags);
            return f;
        }
    };
}
