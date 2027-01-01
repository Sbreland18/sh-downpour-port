#pragma once
// A test's classes from a few words, and their functions.

#include "test_types.h"

#include <deque>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace TestPackage
{
    using namespace Native;

    // The variables of a class in short: a word for the kind, then the names
    constexpr uint64_t kOwnPart = 0x80000; // of a variable: each object has its own copy of what it refers to
    constexpr uint64_t kSticks = 0x4;     // of a variable that scripts read the sticks from
    struct Words
    {
        Types& t;
        std::map<std::string, int32_t> structures;

        std::vector<Member> operator()(const std::string& text)
        {
            static std::deque<std::string> kept; // the members point to their names
            std::vector<Member> all;
            std::istringstream in(text);
            std::string kind, word;
            while (in >> word)
            {
                if (word.back() == ':')
                {
                    kind = word.substr(0, word.size() - 1);
                    continue;
                }
                const char* const name = kept.emplace_back(word).c_str();
                if (kind == "real") all.push_back(Real(name));
                else if (kind == "whole") all.push_back(Whole(name));
                else if (kind == "flag") all.push_back(Flag(name));
                else if (kind == "byte") all.push_back(Byte(name));
                else if (kind == "name") all.push_back(Named(name));
                else if (kind == "one") all.push_back(One(name, t.anything));
                else if (kind == "stick") all.push_back({ name, "FloatProperty", kSticks });
                else if (kind == "button") all.push_back({ name, "ByteProperty", kSticks });
                else if (kind == "maybe") all.push_back({ name, "FloatProperty", 0x10 }); // of a parameter: it may be left out
                else if (kind == "part") all.push_back({ name, "ComponentProperty", kOwnPart, t.anything });
                else if (kind == "parts") all.push_back(t.List(name, "ComponentProperty", t.anything, kOwnPart));
                else if (kind == "things") all.push_back(t.Things(name));
                else if (kind == "names") all.push_back(t.List(name, "NameProperty"));
                else if (kind == "reals") all.push_back(t.List(name, "FloatProperty"));
                else if (kind == "wholes") all.push_back(t.List(name, "IntProperty"));
                else if (kind == "flags") all.push_back(t.List(name, "BoolProperty"));
                else if (kind == "bytes") all.push_back(t.Bytes_(name));
                else if (kind == "four") all.push_back({ name, "FloatProperty", 0, 0, 0, 4 });
                else if (kind == "three") all.push_back({ name, "ObjectProperty", 0, t.anything, 0, 3 });
                else if (kind == "trio") all.push_back({ name, "ByteProperty", 0, 0, 0, 3 });
                else if (kind == "texts") all.push_back(t.List(name, "StrProperty"));
                else if (kind == "text") all.push_back({ name, "StrProperty" });
                else if (kind == "delegates") all.push_back(t.List(name, "DelegateProperty"));
                else if (kind == "delegate") all.push_back({ name, "DelegateProperty" });
                else if (kind.starts_with("list-")) all.push_back(t.List(name, "StructProperty", structures.at(kind.substr(5))));
                else all.push_back({ name, "StructProperty", 0, structures.at(kind) });
            }
            return all;
        }
        void Structure(const char* name, const std::string& members) { structures[name] = t.Structure(name, (*this)(members)); }
        void Usual()
        {
            Structure("Vector", "real: X Y Z"), Structure("Rotator", "whole: Pitch Yaw Roll"), Structure("LinearColor", "real: R G B A");
        }
    };

    // A class with functions that are written in C++, or events that do nothing
    struct Task
    {
        const char* name;
        std::string parameters;
        std::string result;
        bool native = true;
        std::function<void(Code&, const std::vector<Member>&)> code = nullptr;
        bool changes = true; // its code may give the caller its parameters back
        bool typed = false;  // the player's keys and lines of text may call it
    };
    constexpr uint64_t kChanged = 0x100; // of a parameter: the caller gets it back
    inline int32_t With(Maker& m, Builder& build, Words& words, const char* name, int32_t parent, const std::string& members, std::vector<Task> tasks)
    {
        const int32_t cls = m.Add("Class", name, 0);
        std::vector<std::pair<const char*, int32_t>> all;
        for (Task& task : tasks)
        {
            std::vector<Member> given = words(task.parameters);
            for (Member& v : given)
                v.flags |= !task.typed && (task.native || (task.code && task.changes)) ? kParameter | kChanged : kParameter;
            for (Member& v : words(task.result))
                v.flags |= kParameter | kResult, given.push_back(v);
            const auto nothing = [](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); };
            all.push_back({ task.name, build.Add(cls, task.name, 0, (task.native ? kDefined | kNative : kDefined) | (task.typed ? 0x200u : 0u), given, task.native ? task.code : task.code ? task.code : nothing).object });
        }
        std::vector<Member> variables = words(members);
        m.PutName(m.Data(build.AddClass(name, parent, variables, all, 0, "None", cls).defaults), "None");
        return cls;
    }
}
