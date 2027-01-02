// Native::Package and Native::ReadScriptCode on small packages made here (no game data): the tables, paths, copies'
// numbers, a script function, and damaged files, which must be refused and not crash.

#include "package.h"
#include "definitions.h"
#include "script_code.h"
#include "byte_reader.h"
#include "settings_files.h"

#include <cstdio>
#include <random>

namespace
{
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    struct Writer
    {
        std::vector<uint8_t> bytes;
        void U32(uint32_t v)
        {
            for (int shift = 24; shift >= 0; shift -= 8)
                bytes.push_back(uint8_t(v >> shift));
        }
        void Set(size_t at, uint32_t v)
        {
            for (int i = 0; i < 4; i++)
                bytes[at + size_t(i)] = uint8_t(v >> (24 - 8 * i));
        }
        void Text(const char* s)
        {
            const std::string t = s;
            U32(uint32_t(t.size() + 1));
            bytes.insert(bytes.end(), t.begin(), t.end());
            bytes.push_back(0);
        }
        void Name(uint32_t index, uint32_t number = 0)
        {
            U32(index);
            U32(number);
        }
    };

    void TestSettings(std::mt19937& random)
    {
        Writer w;
        const auto text = [&](const char16_t* t) {
            const std::u16string s = t;
            w.U32(s.empty() ? 0u : 0u - uint32_t(s.size() + 1));
            for (size_t i = 0; !s.empty() && i <= s.size(); i++)
                w.bytes.push_back(uint8_t(s.c_str()[i])), w.bytes.push_back(uint8_t(s.c_str()[i] >> 8));
        };
        w.U32(1), text(u"A.ini"), w.U32(2);
        text(u"One"), w.U32(4);
        text(u"Key"), text(u"first"), text(u"Other"), text(u""), text(u"KEY"), text(u"l\u00E4st"), text(u"Third"), text(u"3");
        text(u"Two"), w.U32(0);
        Native::SettingsFiles files = Native::SettingsFiles::Parse(w.bytes);
        const Native::SettingsSection* one = files.Find(u"a.INI", u"one");
        Expect(one && *one->Find(u"key") == u"l\u00E4st" && one->List(u"Key").size() == 2 && *one->List(u"Key")[0] == u"first" && one->Find(u"Other")->empty() && !one->Find(u"Fourth"), "settings: the last value, and lists in order");
        Expect(files.Find(u"A.ini", u"Two") && !files.Find(u"A.ini", u"Three") && !files.Find(u"B.ini", u"One") && !files.Change(u"B.ini", u"One") && files.Changes() == 0, "settings: sections, and no new files");
        Native::SettingsSection& three = *files.Change(u"A.ini", u"Three");
        three.Set(u"K", u"True"), three.Set(u"k", u"true"), three.Add(u"L", u"1"), three.Add(u"L", u"2"), three.Remove(u"l"), three.Set(u"M", u"x"), three.Set(u"M", u"y");
        Expect(files.Changes() == 1 && files.Find(u"A.ini", u"Three")->Entries().size() == 2 && *three.Find(u"K") == u"True" && *three.Find(u"M") == u"y", "settings: changed");
        size_t refused = 0;
        const auto parse = [&](const std::vector<uint8_t>& bytes) {
            try
            {
                Native::SettingsFiles::Parse(bytes);
            }
            catch (const Native::FormatError&)
            {
                refused++;
            }
        };
        for (size_t n = 0; n < w.bytes.size(); n++)
            parse({ w.bytes.begin(), w.bytes.begin() + ptrdiff_t(n) });
        Expect(refused == w.bytes.size(), "settings: every shortened file is refused");
        for (int i = 0; i < 100000; i++)
        {
            std::vector<uint8_t> bad = w.bytes;
            bad[random() % bad.size()] = uint8_t(random());
            parse(bad);
        }
        Expect(true, "settings: 100,000 damaged files are survived");
    }

    // Names Core, Class, Level, None and one in 16-bit text; import Core.Class; exports Level and Level.None_2.
    // The second export's class can be called something else, and have other data.
    std::vector<uint8_t> MakePackage(const char* class_name = "Class", const std::vector<uint8_t>& data = { 0xAA, 0xBB, 0, 1 })
    {
        Writer w;
        w.U32(0x9E2A83C1);
        w.U32(756);
        w.U32(0);
        w.Text("None");
        w.U32(0x8);
        const size_t tables = w.bytes.size();
        for (int i = 0; i < 6 + 5 + 4; i++) // counts and offsets, more offsets, id
            w.U32(0);
        w.U32(1); // one generation
        for (int i = 0; i < 3 + 2 + 1 + 1; i++)
            w.U32(0);

        w.Set(tables, 5);
        w.Set(tables + 4, uint32_t(w.bytes.size()));
        for (const char* n : { "Core", class_name, "Level", "None" })
        {
            w.Text(n);
            w.Name(0);
        }
        w.U32(uint32_t(-2)); // one 16-bit character and the closing zero
        w.bytes.insert(w.bytes.end(), { 0xAC, 0x20, 0, 0 }); // the lower byte first
        w.Name(0);

        w.Set(tables + 16, 2);
        w.Set(tables + 20, uint32_t(w.bytes.size()));
        w.Name(0), w.Name(0), w.U32(0), w.Name(0);          // Core
        w.Name(0), w.Name(1), w.U32(uint32_t(-1)), w.Name(1); // Core.Class

        w.Set(tables + 8, 2);
        w.Set(tables + 12, uint32_t(w.bytes.size()));
        size_t data_offsets[2];
        for (int i = 0; i < 2; i++)
        {
            w.U32(i ? uint32_t(-2) : 0), w.U32(0), w.U32(uint32_t(i)), i ? w.Name(3, 3) : w.Name(2), w.U32(0);
            w.U32(0), w.U32(7);
            w.U32(0);
            data_offsets[i] = w.bytes.size();
            w.U32(0), w.U32(0), w.U32(0);
            for (int k = 0; k < 5; k++)
                w.U32(0);
        }
        for (uint32_t i = 0; i < 2; i++)
        {
            w.Set(data_offsets[i], uint32_t(w.bytes.size()));
            w.Set(data_offsets[i] - 4, uint32_t(data.size()));
            w.bytes.insert(w.bytes.end(), data.begin(), data.end());
        }
        return w.bytes;
    }
}

// A function with the code
//    0  if (!local) jump to 23   07 0017 00 <object>
//   12  return 5                 04 2C 05
//   15  nothing, eight times
//   23  return nothing, end      04 0B 53
std::vector<uint8_t> MakeFunction()
{
    Writer w;
    w.U32(0), w.Name(3), w.U32(0), w.U32(0), w.U32(0); // no properties, next, parent, child
    const std::vector<uint8_t> code = { 0x07, 0, 23, 0x00, 0, 0, 0, 1, 0x04, 0x2C, 5, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x04, 0x0B, 0x53 };
    w.U32(uint32_t(code.size() + 4)), w.U32(uint32_t(code.size())); // one object: 4 bytes more in memory
    w.bytes.insert(w.bytes.end(), code.begin(), code.end());
    return w.bytes;
}

int main()
{
    std::string error;
    const std::vector<uint8_t> good = MakePackage();
    const auto p = Native::Package::Parse(good, error);
    Expect(p.has_value(), "a small package is read");
    if (!p)
    {
        std::printf("%s\n", error.c_str());
        return 1;
    }
    Expect(p->Version() == 756 && p->Names().size() == 5 && p->Names()[4] == u"\u20AC", "version and names");
    Expect(p->Path(2) == u"Level.None_2" && p->Path(-2) == u"Core.Class" && p->Path(0).empty(), "paths and copy numbers");
    Expect(p->ClassName(p->Exports()[0]) == u"Class" && p->ClassName(p->Exports()[1]) == u"Class" && p->Exports()[1].object_flags == 7, "classes and flags");
    Expect(p->Data(p->Exports()[1]).size() == 4 && p->Data(p->Exports()[1])[3] == 1, "an object's data");

    bool all = true;
    for (size_t size = 0; size < good.size(); size++)
        all &= !Native::Package::Parse({ good.begin(), good.begin() + std::ptrdiff_t(size) }, error);
    Expect(all, "every shortened copy is refused");

    // Damage: any result is fine that is not a crash, a hang or a read outside the package.
    std::mt19937 random(1);
    size_t read = 0;
    for (int i = 0; i < 200000; i++)
    {
        std::vector<uint8_t> bad = good;
        for (uint32_t k = 1 + random() % 4; k > 0; k--)
            bad[random() % bad.size()] = random() % 2 ? uint8_t(random()) : uint8_t(random() % 2 ? 0xFF : 0);
        if (const auto q = Native::Package::Parse(bad, error))
            for (size_t e = 0; e < q->Exports().size(); e++)
                read += q->Path(Native::ObjectReference(e) + 1).size() + q->Data(q->Exports()[e]).size() + q->ClassName(q->Exports()[e]).size();
    }
    Expect(read > 0, "200,000 damaged copies are survived");

    const std::vector<uint8_t> function = MakeFunction();
    const auto f = Native::Package::Parse(MakePackage("Function", function), error);
    const auto code = f ? Native::ReadScriptCode(*f, f->Exports()[1], error) : std::nullopt;
    if (!code)
        std::printf("%s\n", error.c_str());
    using Native::Op;
    Expect(code && Native::HasScriptCode(*f, f->Exports()[1]) && code->instructions.size() == 12, "a function is decoded");
    Expect(code && code->instructions[0].op == Op::JumpIfNot && code->instructions[0].target == 23 && code->instructions[0].operands[0].object == 1 &&
               code->instructions[1].operands[0].number == 5 && code->instructions[10].address == 23,
           "its instructions and their places in memory");
    const auto refused = [&](size_t at, uint8_t value)
    {
        std::vector<uint8_t> bad = function;
        bad[at] = value;
        const auto p2 = Native::Package::Parse(MakePackage("Function", bad), error);
        return p2 && !Native::ReadScriptCode(*p2, p2->Exports()[1], error);
    };
    constexpr size_t kCode = 32;
    Expect(refused(kCode + 2, 24 - 2 - 8), "a jump into an instruction is refused");
    Expect(refused(kCode + 11, 0x5A) && refused(kCode + 7, 9) && refused(27, 1), "an unknown instruction, a bad object and a wrong size are refused");
    size_t decoded = 0;
    for (int i = 0; i < 200000; i++)
    {
        std::vector<uint8_t> bad = function;
        for (uint32_t k = 1 + random() % 3; k > 0; k--)
            bad[24 + random() % (bad.size() - 24)] = uint8_t(random());
        const auto q = Native::Package::Parse(MakePackage("Function", bad), error);
        decoded += q && Native::ReadScriptCode(*q, q->Exports()[1], error) ? 1 : 0;
    }
    Expect(decoded > 0, "200,000 damaged functions are survived");

    // A class without code, one function, one component and one interface.
    Writer w;
    w.U32(0), w.U32(0), w.U32(0), w.U32(1), w.U32(0), w.U32(0); // next, parent, child; no code
    w.U32(5), w.U32(0xFFFF0000), w.U32(9);                      // probe mask; label table and half the state's flags; class flags
    w.bytes.insert(w.bytes.end() - 4, { 0, 7 });                // the other half
    w.U32(0), w.Name(3);
    for (int i = 0; i < 2; i++)
        w.U32(1), i ? w.U32(uint32_t(-1)) : w.Name(0), w.U32(1);
    w.Name(3), w.U32(1);
    // The functions come before the class flags.
    std::vector<uint8_t> functions;
    {
        Writer f2;
        f2.U32(1), f2.Name(0), f2.U32(2);
        functions = f2.bytes;
    }
    w.bytes.insert(w.bytes.begin() + 24 + 10, functions.begin(), functions.end());
    const auto c = Native::Package::Parse(MakePackage("Other", w.bytes), error);
    const auto d = c ? Native::ReadDefinition(*c, c->Exports()[0], error) : std::nullopt;
    if (!d)
        std::printf("%s\n", error.c_str());
    const auto* cls = d ? std::get_if<Native::ClassDefinition>(&d->what) : nullptr;
    Expect(cls && d->first_child == 1 && cls->state.probe_mask == 5 && cls->state.flags == 7 && cls->state.functions.size() == 1 && cls->state.functions[0].second == 2 &&
               cls->flags == 9 && cls->components.size() == 1 && cls->interfaces.size() == 1 && cls->default_object == 1,
           "a class is read");
    size_t classes = 0;
    for (int i = 0; i < 200000; i++)
    {
        std::vector<uint8_t> bad = w.bytes;
        for (uint32_t k = 1 + random() % 3; k > 0; k--)
            bad[random() % bad.size()] = uint8_t(random());
        const auto q = Native::Package::Parse(MakePackage("Other", bad), error);
        classes += q && Native::ReadDefinition(*q, q->Exports()[0], error) ? 1 : 0;
    }
    Expect(classes > 0, "200,000 damaged classes are survived");
    TestSettings(random);
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
