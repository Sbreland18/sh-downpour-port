#pragma once
// Short ways to write the classes of a test's packages.

#include "test_package.h"

namespace TestPackage
{
    inline Member One(const char* name, int32_t of) { return { name, "ObjectProperty", 0, of }; }
    inline Member Flag(const char* name) { return { name, "BoolProperty" }; }
    inline Member Whole(const char* name) { return { name, "IntProperty" }; }
    inline Member Real(const char* name) { return { name, "FloatProperty" }; }
    inline Member Named(const char* name) { return { name, "NameProperty" }; }
    inline Member Byte(const char* name, int32_t count = 1) { return { name, "ByteProperty", 0, 0, 0, count }; }

    // A package's structures and lists
    struct Types
    {
        Maker& m;
        Builder& build;
        int32_t anything = 0; // the class Object

        int32_t Structure(const char* name, std::vector<Member> members, int32_t outer = 0)
        {
            const int32_t object = m.Add("ScriptStruct", name, outer), first = build.Variables(object, members, 0);
            Code none{ m, {} };
            build.Begin(object, false, first, &none);
            m.Data(object).U32(0), m.PutName(m.Data(object), "None");
            return object;
        }
        Member List(const char* name, const char* kind, int32_t detail = 0, uint64_t flags = 0) // flags: of what is in it
        {
            const int32_t object = m.Add(kind, std::string(name) + "_Element", 0);
            Bytes& b = m.Data(object);
            b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(uint32_t(flags >> 32)), b.U32(uint32_t(flags));
            if (detail || std::strcmp(kind, "ByteProperty") == 0)
                b.U32(uint32_t(detail));
            if (std::strcmp(kind, "DelegateProperty") == 0) // its function, and where that was declared
                b.U32(0), b.U32(0);
            return { name, "ArrayProperty", 0, object };
        }
        Member Bytes_(const char* name) { return List(name, "ByteProperty"); }
        Member Things(const char* name) { return List(name, "ObjectProperty", anything); }
        int32_t Class(const char* name, int32_t parent, std::vector<Member> variables, int32_t object = 0)
        {
            const Builder::Class c = build.AddClass(name, parent, variables, {}, 0, "None", object ? object : m.Add("Class", name, 0));
            m.PutName(m.Data(c.defaults), "None");
            return c.object;
        }
    };
}
