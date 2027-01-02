#pragma once
// The game's packages (.xxx): Unreal Engine 3 packages cooked for the console. Levels, scripts, textures, sounds and
// menus are all objects ("exports") in them.
//
// File: big-endian. Either one packed chunk over the whole file, or a plain summary whose chunk table covers the rest.
//   chunk    u32 0x9E2A83C1, u32 block size, u32 packed, u32 unpacked; per block u32 packed, u32 unpacked; the blocks
//            (LZX, runtime/kernel/lzx_decoder.h)
//   tables   names (text and 8 bytes of flags); imports (objects of other packages); exports (this package's objects)

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Native
{
    // A name from the package's table, with a number that tells copies apart: "Door", 3 reads "Door_2".
    struct PackageName
    {
        uint32_t index = 0, number = 0;
    };

    // Refers to an object: 0 is none, n > 0 the export n - 1, n < 0 the import -n - 1.
    using ObjectReference = int32_t;

    struct PackageImport
    {
        PackageName class_package, class_name;
        ObjectReference outer = 0;
        PackageName name;
    };

    struct PackageExport
    {
        ObjectReference object_class = 0; // 0: the object is itself a class
        ObjectReference super = 0;
        ObjectReference outer = 0;
        PackageName name;
        ObjectReference archetype = 0;
        uint64_t object_flags = 0;
        uint32_t size = 0, offset = 0; // of its data in the unpacked package
        uint32_t export_flags = 0;
    };

    class ByteReader;

    // Appends what is in a packed chunk (0x9E2A83C1, size of a block, packed size, size; both sizes of each block; the blocks). Throws FormatError.
    void UnpackChunk(ByteReader& in, std::vector<uint8_t>& out);

    class Package
    {
    public:
        // Empty with a message in `error` when the file cannot be read or does not hold together.
        static std::optional<Package> Load(const std::filesystem::path& file, std::string& error);
        static std::optional<Package> Parse(std::vector<uint8_t> file, std::string& error);

        uint16_t Version() const { return m_version; }
        uint16_t LicenseeVersion() const { return m_licensee_version; }
        uint32_t Flags() const { return m_flags; }
        const std::vector<std::u16string>& Names() const { return m_names; }
        const std::vector<PackageImport>& Imports() const { return m_imports; }
        const std::vector<PackageExport>& Exports() const { return m_exports; }
        std::span<const uint8_t> Bytes() const { return m_bytes; } // the whole package, unpacked

        std::u16string Text(PackageName name) const;
        // "Outer.Middle.Object"; empty for 0.
        std::u16string Path(ObjectReference object) const;
        // The class's own name, "Class" for a class.
        std::u16string ClassName(const PackageExport& object) const;
        std::span<const uint8_t> Data(const PackageExport& object) const;
        // Where the values of an object's variables end in Data, which is where its class keeps what is no variable. Throws FormatError.
        size_t EndOfValues(const PackageExport& object) const;

    private:
        void Read();
        void Check() const;

        std::vector<uint8_t> m_bytes;
        uint16_t m_version = 0, m_licensee_version = 0;
        uint32_t m_flags = 0;
        std::vector<std::u16string> m_names;
        std::vector<PackageImport> m_imports;
        std::vector<PackageExport> m_exports;
    };
}
