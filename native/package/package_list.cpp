// Reads packages and prints one line for each: a check of the native reader against tools/upk.py
// (tools/check_packages.py), and a quick look at a package. With --objects it lists what is inside.
//
// Usage: NativePackageList [--objects] [--scripts] [--layouts] [--defaults] <package or folder>...
// --scripts decodes all script code and definitions instead, and prints how much there is and what could not be decoded.
// --layouts prints where each variable of each type sits, as tools/live_objects.py does for the running original
// (tools/check_layouts.py compares the two); --defaults does the same with the values of the classes' default objects.

#include "definitions.h"
#include "objects.h"
#include "package.h"
#include "script_code.h"
#include "script_program.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
    // FNV-1a, 64 bit: names the content without printing any of it.
    struct Digest
    {
        uint64_t value = 0xCBF29CE484222325ull;
        void Add(uint8_t byte) { value = (value ^ byte) * 0x100000001B3ull; }
        void Add(std::span<const uint8_t> bytes)
        {
            for (const uint8_t b : bytes)
                Add(b);
        }
        void Add(const std::u16string& text)
        {
            for (const char16_t c : text)
            {
                Add(uint8_t(c >> 8));
                Add(uint8_t(c));
            }
            Add(uint8_t(0));
        }
    };

    std::string Printable(const std::u16string& text)
    {
        std::string s;
        for (const char16_t c : text)
            s += c >= 32 && c < 127 ? char(c) : '?';
        return s;
    }
}

namespace
{
    struct ScriptCount
    {
        size_t blocks = 0, with_code = 0, instructions = 0, failed = 0;
        size_t used[256] = {};
        size_t definitions = 0, definitions_failed = 0, broken_chains = 0, chains = 0, members = 0;

        void Count(const std::vector<Native::Instruction>& list)
        {
            for (const auto& i : list)
            {
                instructions++;
                used[size_t(i.op)]++;
                Count(i.operands);
            }
        }
        // The members of one owner form a list: each says who owns it, and the list must end.
        void Chain(const Native::Package& package, Native::ObjectReference owner, const Native::Definition& d)
        {
            if (d.first_child == 0)
                return;
            chains++;
            std::string error;
            size_t steps = 0;
            for (Native::ObjectReference r = d.first_child; r != 0; steps++)
            {
                const auto child = r > 0 ? Native::ReadDefinition(package, package.Exports()[size_t(r) - 1], error) : std::nullopt;
                if (!child || package.Exports()[size_t(r) - 1].outer != owner || steps > package.Exports().size())
                {
                    broken_chains++;
                    return;
                }
                members++;
                r = child->next;
            }
        }
        void Add(const std::string& file, const Native::Package& package)
        {
            for (size_t i = 0; i < package.Exports().size(); i++)
            {
                const auto& e = package.Exports()[i];
                if (Native::IsDefinition(package, e))
                {
                    definitions++;
                    std::string error;
                    const auto d = Native::ReadDefinition(package, e, error);
                    if (d)
                        Chain(package, Native::ObjectReference(i) + 1, *d);
                    else if (definitions_failed++ < 20)
                        std::printf("%s %s %s: %s\n", file.c_str(), Printable(package.ClassName(e)).c_str(), Printable(package.Path(Native::ObjectReference(i) + 1)).c_str(), error.c_str());
                }
                if (!Native::HasScriptCode(package, e))
                    continue;
                blocks++;
                std::string error;
                if (const auto code = Native::ReadScriptCode(package, e, error))
                {
                    with_code += !code->instructions.empty();
                    Count(code->instructions);
                }
                else if (failed++ < 20)
                    std::printf("%s %s %s: %s\n", file.c_str(), Printable(package.ClassName(e)).c_str(), Printable(package.Path(Native::ObjectReference(i) + 1)).c_str(), error.c_str());
            }
        }
    };
}

namespace
{
    int PrintLayouts(Native::ScriptProgram& program)
    {
        int failed = 0;
        for (const auto& [id, d] : program.All())
        {
            const std::string kind = Printable(program.Kind(id));
            if (kind != "Class" && kind != "ScriptStruct" && kind != "Function" && kind != "State")
                continue;
            try
            {
                const Native::TypeLayout& layout = program.Layout(id);
                std::printf("type %s %s %u %u\n", kind.c_str(), Printable(program.Path(id)).c_str(), layout.size, layout.alignment);
                for (const auto& v : layout.variables)
                    std::printf(" %s %s %u %u %u %08X\n", Printable(program.Kind(v.variable)).c_str(), Printable(program.Name(v.variable)).c_str(), v.offset, v.element_size,
                                v.count, v.bit);
            }
            catch (const std::exception& e)
            {
                std::fprintf(stderr, "%s: %s\n", Printable(program.Path(id)).c_str(), e.what());
                failed++;
            }
        }
        return failed;
    }
}

namespace
{
    // One line for each value that is not zero, empty or none: "name value", with members as a.b and elements as a[1].
    void PrintValue(const Native::NameTable& names, const std::string& at, const Native::ObjectVariable& v, const std::byte* p);

    void PrintValues(const Native::NameTable& names, const std::string& at, const Native::ObjectType& type, const std::byte* p)
    {
        for (const Native::ObjectType* t = &type; t; t = t->parent)
            for (const auto& v : t->variables)
                for (uint32_t i = 0; i < v.count; i++)
                    PrintValue(names, at + Printable(names.Text(v.name)) + (v.count > 1 ? "[" + std::to_string(i) + "]" : ""), v, p + v.offset + size_t(i) * v.element_size);
    }

    void PrintValue(const Native::NameTable& names, const std::string& at, const Native::ObjectVariable& v, const std::byte* p)
    {
        using Native::VariableType;
        const auto get = [&]<typename T>(const T*) -> const T& { return *reinterpret_cast<const T*>(p); };
        std::string value;
        switch (v.type)
        {
        case VariableType::Byte: value = std::to_string(get(static_cast<uint8_t*>(nullptr))); break;
        case VariableType::Int: value = std::to_string(get(static_cast<int32_t*>(nullptr))); break;
        case VariableType::Bool: value = get(static_cast<bool*>(nullptr)) ? "1" : "0"; break;
        case VariableType::Float:
        {
            char text[16];
            std::snprintf(text, sizeof(text), "%08x", get(static_cast<uint32_t*>(nullptr)));
            value = text;
            break;
        }
        case VariableType::Name: value = Printable(names.Text(get(static_cast<Native::ScriptName*>(nullptr)))); break;
        case VariableType::String: value = '"' + Printable(get(static_cast<std::u16string*>(nullptr))) + '"'; break;
        case VariableType::Delegate:
        {
            const auto& d = get(static_cast<Native::ScriptDelegate*>(nullptr));
            value = (d.object ? Printable(d.object->path) : "None") + ":" + Printable(names.Text(d.function));
            break;
        }
        case VariableType::Structure: PrintValues(names, at + ".", *v.structure, p); return;
        case VariableType::Array:
        {
            const auto& a = get(static_cast<Native::ScriptArray*>(nullptr));
            if (a.count)
                std::printf(" %s# %d\n", at.c_str(), a.count);
            for (int32_t i = 0; i < a.count; i++)
                PrintValue(names, at + "[" + std::to_string(i) + "]", *v.element, a.data + size_t(i) * v.element->element_size);
            return;
        }
        case VariableType::Map: return;
        default:
        {
            const Native::ScriptObject* o = get(static_cast<Native::ScriptObject**>(nullptr));
            value = o ? Printable(o->path) : "None";
        }
        }
        if (value != "0" && value != "00000000" && value != "None" && value != "\"\"" && value != "None:None")
            std::printf(" %s %s\n", at.c_str(), value.c_str());
    }

    // The default objects of all classes and what is inside them.
    int PrintDefaults(Native::ScriptProgram& program)
    {
        int failed = 0;
        Native::ObjectWorld world(program);
        for (uint32_t p = 0; p < program.PackageCount(); p++)
            for (size_t i = 0; i < program.PackageAt(p).Exports().size(); i++)
            {
                const std::u16string path = program.Path({ p, Native::ObjectReference(i + 1) });
                if (path.find(u".Default__") == std::u16string::npos)
                    continue;
                try
                {
                    const Native::ScriptObject* o = world.Load(path);
                    if (!o->type)
                        continue;
                    std::printf("object %s\n", Printable(path).c_str());
                    if (o->engine_data)
                        std::printf(" (engine data) %zu\n", o->engine_data);
                    PrintValues(world.Names(), "", *o->type, o->data);
                }
                catch (const std::exception& e)
                {
                    std::fprintf(stderr, "%s: %s\n", Printable(path).c_str(), e.what());
                    failed++;
                }
            }
        return failed;
    }
}

int main(int argc, char** argv)
{
    bool objects = false, scripts = false, layouts = false, defaults = false;
    Native::ScriptProgram program;
    ScriptCount count;
    std::vector<std::filesystem::path> files;
    for (int i = 1; i < argc; i++)
    {
        if (!std::strcmp(argv[i], "--objects"))
            objects = true;
        else if (!std::strcmp(argv[i], "--scripts"))
            scripts = true;
        else if (!std::strcmp(argv[i], "--layouts"))
            layouts = true;
        else if (!std::strcmp(argv[i], "--defaults"))
            defaults = true;
        else if (std::filesystem::is_directory(argv[i]))
        {
            for (const auto& e : std::filesystem::recursive_directory_iterator(argv[i]))
                if (e.path().extension() == ".xxx")
                    files.push_back(e.path());
        }
        else
            files.emplace_back(argv[i]);
    }
    std::sort(files.begin(), files.end());
    int failed = 0;
    for (const auto& file : files)
    {
        std::string error;
        auto package = Native::Package::Load(file, error);
        if (!package)
        {
            std::printf("%s FAILED: %s\n", file.filename().string().c_str(), error.c_str());
            failed++;
            continue;
        }
        if (layouts || defaults)
        {
            if (!program.Add(file.stem().u16string(), std::move(*package), error))
            {
                std::fprintf(stderr, "%s: %s\n", file.filename().string().c_str(), error.c_str());
                failed++;
            }
            continue;
        }
        if (scripts)
        {
            count.Add(file.filename().string(), *package);
            continue;
        }
        Digest bytes, text;
        bytes.Add(package->Bytes());
        for (const auto& n : package->Names())
            text.Add(n);
        for (size_t i = 0; i < package->Imports().size(); i++)
            text.Add(package->Path(-Native::ObjectReference(i) - 1));
        for (size_t i = 0; i < package->Exports().size(); i++)
        {
            const auto& e = package->Exports()[i];
            text.Add(package->ClassName(e));
            text.Add(package->Path(Native::ObjectReference(i) + 1));
            for (const uint32_t v : { e.size, e.offset })
                for (int shift = 24; shift >= 0; shift -= 8)
                    text.Add(uint8_t(v >> shift));
            if (objects)
                std::printf("%6zu %8u %s %s\n", i + 1, e.size, Printable(package->ClassName(e)).c_str(), Printable(package->Path(Native::ObjectReference(i) + 1)).c_str());
        }
        std::printf("%s %u %zu %zu %zu %zu %016llx %016llx\n", file.filename().string().c_str(), package->Version(), package->Names().size(),
                    package->Imports().size(), package->Exports().size(), package->Bytes().size(), static_cast<unsigned long long>(bytes.value),
                    static_cast<unsigned long long>(text.value));
    }
    if (layouts)
        failed += PrintLayouts(program);
    if (defaults)
        failed += PrintDefaults(program);
    if (scripts)
    {
        std::printf("%zu blocks of script (%zu not empty), %zu instructions, %zu not decoded\nkinds:", count.blocks, count.with_code, count.instructions, count.failed);
        for (int op = 0; op < 256; op++)
            if (count.used[op])
                std::printf(" %02x:%zu", unsigned(op), count.used[op]);
        std::printf("\n");
        std::printf("%zu definitions, %zu not read; %zu owners with %zu members in all, %zu broken lists\n", count.definitions, count.definitions_failed, count.chains, count.members,
                    count.broken_chains);
        failed += count.failed || count.definitions_failed || count.broken_chains ? 1 : 0;
    }
    std::fprintf(stderr, "%zu packages, %d failed\n", files.size(), failed);
    return failed ? 1 : 0;
}
