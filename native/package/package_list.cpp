// Reads packages and prints one line for each: a check of the native reader against tools/upk.py
// (tools/check_packages.py), and a quick look at a package. With --objects it lists what is inside.
//
// Usage: NativePackageList [--objects] <package or folder>...

#include "package.h"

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

int main(int argc, char** argv)
{
    bool objects = false;
    std::vector<std::filesystem::path> files;
    for (int i = 1; i < argc; i++)
    {
        if (!std::strcmp(argv[i], "--objects"))
            objects = true;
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
        const auto package = Native::Package::Load(file, error);
        if (!package)
        {
            std::printf("%s FAILED: %s\n", file.filename().string().c_str(), error.c_str());
            failed++;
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
    std::fprintf(stderr, "%zu packages, %d failed\n", files.size(), failed);
    return failed ? 1 : 0;
}
