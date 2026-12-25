// Reads packages and prints one line for each: a check of the native reader against tools/upk.py
// (tools/check_packages.py), and a quick look at a package. With --objects it lists what is inside.
//
// Usage: NativePackageList [--objects] [--scripts] [--layouts] [--defaults [--settings FILE]] [--functions] <package or folder>...
// --scripts decodes all script code and definitions instead, and prints how much there is and what could not be decoded.
// --layouts prints where each variable of each type sits, as tools/live_objects.py does for the running original
// (tools/check_layouts.py compares the two); --defaults does the same with the values of the classes' default objects.
// --levels loads every object of the packages that is no definition;
// with --begin it then does what the engine does before the first tick, with --values it prints them like --defaults (tools/check_levels.py compares them).
// --functions looks up everything that the code of all functions refers to, and lists the engine's own functions with how
// many places in the scripts call each and whether it is written yet. --code FUNCTION prints one function's instructions.

#include "definitions.h"
#include "level_start.h"
#include "machine.h"
#include "objects.h"
#include "package.h"
#include "script_code.h"
#include "script_program.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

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
    int PrintDefaults(Native::ScriptProgram& program, const std::filesystem::path& settings_file)
    {
        int failed = 0;
        Native::SettingsFiles settings;
        if (!settings_file.empty())
        {
            std::ifstream in(settings_file, std::ios::binary);
            settings = Native::SettingsFiles::Parse(std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {}));
        }
        Native::ObjectWorld world(program);
        world.UseSettings(&settings);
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
        std::fprintf(stderr, "%zu settings that are no value for their variable\n", world.SettingsNotRead());
        return failed;
    }

    // Loads every object that is no definition: levels and what they use. Prints what could not be loaded and how much was, by class.
    int LoadLevels(Native::ScriptProgram& program, bool values, bool begin)
    {
        Native::ObjectWorld world(program);
        size_t loaded = 0, plain = 0, elsewhere = 0, with_state = 0;
        std::map<std::string, size_t> failures, rest;
        std::vector<Native::ScriptObject*> objects;
        for (uint32_t p = 0; p < program.PackageCount(); p++)
            for (size_t i = 0; i < program.PackageAt(p).Exports().size(); i++)
            {
                const Native::DefinitionId id{ p, Native::ObjectReference(i + 1) };
                if (program.All().contains(id))
                    continue;
                const std::string cls = Printable(program.PackageAt(p).ClassName(program.PackageAt(p).Exports()[i]));
                try
                {
                    Native::ScriptObject* o = world.Refer(id, program.Path(id));
                    if (o->stored != id)
                    {
                        elsewhere++; // several packages carry it
                        continue;
                    }
                    world.Load(*o);
                    (o->type ? loaded : plain)++;
                    with_state += o->state != nullptr;
                    if (o->type)
                        objects.push_back(o);
                    if (o->engine_data)
                        rest[cls]++;
                }
                catch (const std::exception& e)
                {
                    if (failures[cls + ": " + e.what()]++ == 0)
                        std::fprintf(stderr, "%s %s: %s\n", cls.c_str(), Printable(program.Path(id)).c_str(), e.what());
                }
            }
        if (begin)
        {
            Native::ScriptMachine machine(program, world);
            Native::EngineState state;
            Native::RegisterObjectFunctions(machine);
            Native::RegisterEngineFunctions(machine, state);
            const auto each_one = [&](Native::ScriptObject* o, const auto& use) {
                try
                {
                    use(*o);
                }
                catch (const std::exception& e)
                {
                    if (failures[std::string("starting: ") + e.what()]++ == 0)
                        std::fprintf(stderr, "%s: %s\n", Printable(o->path).c_str(), e.what());
                }
            };
            for (Native::ScriptObject* o : objects)
                each_one(o, [&](Native::ScriptObject& loaded) { Native::AfterLoading(machine, loaded); });
            struct Level
            {
                Native::ScriptObject *graph = nullptr, *info = nullptr;
                bool added = false;
            };
            std::map<std::u16string, Level> all;
            const std::u16string graph = u".TheWorld.PersistentLevel.Main_Sequence", info = u".TheWorld.PersistentLevel.WorldInfo";
            for (Native::ScriptObject* o : objects)
                if (o->path.ends_with(graph))
                    all[o->path.substr(0, o->path.find(u'.'))].graph = o;
                else if (o->path.find(info) == o->path.find(u'.'))
                    all[o->path.substr(0, o->path.find(u'.'))].info = o;
            const auto world = std::find_if(all.begin(), all.end(), [](const auto& level) { return Printable(level.first) == "SHSuper"; }); // the title's persistent level
            const auto add = [&](const auto& self, const std::u16string& name, Level& level) -> void {
                if (level.added || !level.graph)
                    return;
                level.added = true;
                if (world != all.end() && &level != &world->second)
                {
                    auto found = std::find_if(all.begin(), all.end(), [&](const auto& by) { return by.second.info && &by.second != &level && Native::Streams(machine, *by.second.info, name); });
                    if (found == all.end())
                        found = world;
                    Level* around = &found->second;
                    self(self, found->first, *around);
                    if (around->graph)
                        Native::JoinSequence(machine, *level.graph, *around->graph);
                }
                each_one(level.graph, [&](Native::ScriptObject& o) { Native::StartSequence(machine, o); });
            };
            if (world != all.end())
                add(add, world->first, world->second);
            for (auto& [name, level] : all)
                add(add, name, level);
        }
        for (const Native::ScriptObject* o : objects)
            if (values)
            {
                std::printf("object %s\n", Printable(o->path).c_str());
                PrintValues(world.Names(), "", *o->type, o->data);
            }
        size_t failed = 0;
        for (const auto& [what, count] : failures)
            std::printf("FAILED %s: %zu\n", what.c_str(), count), failed += count;
        std::printf("%zu objects loaded (%zu in a state), %zu of the engine's own classes, %zu also in another package, %zu failed\nwith data for the engine:", loaded, with_state, plain,
                    elsewhere, failed);
        for (const auto& [cls, count] : rest)
            std::printf(" %s:%zu", cls.c_str(), count);
        std::printf("\n");
        return int(failed);
    }

    void CountCalls(const Native::ScriptNode& n, std::map<Native::DefinitionId, size_t>& calls)
    {
        if (n.function)
            calls[n.function->id]++;
        for (const auto& operand : n.operands)
            CountCalls(operand, calls);
    }

    void PrintNode(Native::ScriptProgram& program, Native::ObjectWorld& world, const Native::ScriptNode& n)
    {
        std::printf("%02x", unsigned(n.op));
        if (n.variable)
            std::printf(":%s", Printable(world.Names().Text(n.variable->name)).c_str());
        if (n.function)
            std::printf(":%s", Printable(program.Path(n.function->id)).c_str());
        if (n.object)
            std::printf(":%s", Printable(n.object->path).c_str());
        if (n.name.index)
            std::printf(":'%s'", Printable(world.Names().Text(n.name)).c_str());
        if (n.number)
            std::printf("#%x", n.number);
        if (n.has_target)
            std::printf("->%u", n.target);
        if (n.missing)
            std::printf("?");
        if (n.operands.empty())
            return;
        std::printf("(");
        for (size_t i = 0; i < n.operands.size(); i++)
        {
            std::printf(i ? ", " : "");
            PrintNode(program, world, n.operands[i]);
        }
        std::printf(")");
    }

    // One function's statements, for a look at what differs from the original.
    int PrintCode(Native::ScriptProgram& program, const std::string& name)
    {
        Native::ObjectWorld world(program);
        Native::ScriptMachine machine(program, world);
        const Native::DefinitionId id = program.FindObject(std::u16string(name.begin(), name.end()));
        const Native::ScriptFunction& f = machine.Function(id);
        std::printf("%s flags %x\n", name.c_str(), f.definition->flags);
        machine.Prepare(f);
        for (size_t i = 0; i < f.code.size(); i++)
        {
            std::printf("%4zu ", i);
            PrintNode(program, world, f.code[i]);
            std::printf("\n");
        }
        return 0;
    }

    int PrintFunctions(Native::ScriptProgram& program)
    {
        Native::ObjectWorld world(program);
        Native::ScriptMachine machine(program, world);
        Native::RegisterObjectFunctions(machine);
        std::map<Native::DefinitionId, size_t> calls;
        std::map<std::string, size_t> failures;
        size_t scripted = 0, natives = 0, written = 0;
        int failed = 0;
        std::vector<Native::DefinitionId> ids;
        for (const auto& [id, d] : program.All())
            if (std::holds_alternative<Native::FunctionDefinition>(d.what))
                ids.push_back(id);
        for (const auto id : ids)
            try
            {
                const Native::ScriptFunction& f = machine.Function(id);
                calls.try_emplace(id);
                if (f.IsNative())
                    continue;
                scripted++;
                machine.Prepare(f);
                for (const auto& n : f.code)
                    CountCalls(n, calls);
            }
            catch (const Native::NotWritten& e)
            {
                failures[e.what()]++;
            }
            catch (const std::exception& e)
            {
                std::fprintf(stderr, "%s: %s\n", Printable(program.Path(id)).c_str(), e.what());
                failed++;
            }
        for (const auto& [id, count] : calls)
        {
            const Native::ScriptFunction& f = machine.Function(id);
            if (!f.IsNative())
                continue;
            natives++;
            written += f.native ? 1 : 0;
            std::printf("%s %s %zu", f.native ? "+" : "-", Printable(program.Path(id)).c_str(), count);
            for (const auto* v : f.parameters)
                std::printf(" %s:%u%s", Printable(program.Kind(v->id)).c_str(), v->element_size, v->flags & 0x100 ? "&" : v->flags & 0x10 ? "?" : "");
            if (f.result)
                std::printf(" -> %s:%u", Printable(program.Kind(f.result->id)).c_str(), f.result->element_size);
            std::printf("\n");
        }
        for (const auto& [what, count] : failures)
            std::printf("not written: %s (%zu functions)\n", what.c_str(), count);
        std::printf("%zu functions of script, %d wrong; %zu of the engine, %zu written\n", scripted, failed, natives, written);
        return failed;
    }
}

int main(int argc, char** argv)
{
    bool objects = false, scripts = false, layouts = false, defaults = false, functions = false, levels = false, values = false, begin = false;
    std::string code;
    std::filesystem::path settings;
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
        else if (!std::strcmp(argv[i], "--levels"))
            levels = true;
        else if (!std::strcmp(argv[i], "--values"))
            values = true;
        else if (!std::strcmp(argv[i], "--begin"))
            begin = true;
        else if (!std::strcmp(argv[i], "--functions"))
            functions = true;
        else if (!std::strcmp(argv[i], "--code") && i + 1 < argc)
            code = argv[++i];
        else if (!std::strcmp(argv[i], "--settings") && i + 1 < argc)
            settings = argv[++i];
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
        if (layouts || defaults || functions || levels || !code.empty())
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
        failed += PrintDefaults(program, settings);
    if (functions)
        failed += PrintFunctions(program);
    if (levels)
        failed += LoadLevels(program, values, begin);
    if (!code.empty())
        failed += PrintCode(program, code);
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
