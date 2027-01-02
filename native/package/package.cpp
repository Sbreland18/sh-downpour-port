#include "package.h"

#include "byte_reader.h"
#include "lzx_decoder.h"

#include <fstream>
#include <utility>

namespace Native
{
    namespace
    {
        constexpr uint32_t kPackageTag = 0x9E2A83C1; // starts a package and also a chunk
        constexpr uint32_t kBlockSize = 0x20000;
        constexpr uint32_t kLargestPackage = 0x20000000; // the console had this much memory in all
    }

    void UnpackChunk(ByteReader& in, std::vector<uint8_t>& out)
    {
        if (in.U32() != kPackageTag)
            throw FormatError("no chunk at " + std::to_string(in.At() - 4));
        const uint32_t block_size = in.U32();
        in.U32(); // packed size of all blocks
        const uint32_t size = in.U32();
        if (block_size != kBlockSize || size > kLargestPackage - out.size())
            throw FormatError("a chunk of an unknown kind");

        std::vector<std::pair<uint32_t, uint32_t>> blocks((uint64_t(size) + block_size - 1) / block_size);
        if (blocks.size() > in.Left() / 8)
            throw FormatError("a chunk's block table is cut off");
        for (auto& [packed, unpacked] : blocks)
        {
            packed = in.U32();
            unpacked = in.U32();
        }
        const size_t end = out.size() + size;
        out.reserve(end);
        Lzx::Decoder decoder;
        std::string error;
        for (const auto& [packed, unpacked] : blocks)
        {
            const auto bytes = in.Take(packed);
            decoder.Reset(); // each block is a stream of its own
            if (unpacked > end - out.size() || !Lzx::DecompressCall(decoder, bytes.data(), bytes.size(), out, unpacked, error))
                throw FormatError("a block does not unpack: " + error);
        }
        if (out.size() != end)
            throw FormatError("a chunk has the wrong size");
    }

    std::optional<Package> Package::Load(const std::filesystem::path& file, std::string& error)
    {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        std::vector<uint8_t> bytes(in ? size_t(in.tellg()) : 0);
        in.seekg(0);
        if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size())))
        {
            error = "cannot read the file";
            return std::nullopt;
        }
        return Parse(std::move(bytes), error);
    }

    std::optional<Package> Package::Parse(std::vector<uint8_t> file, std::string& error)
    {
        try
        {
            Package package;
            package.m_bytes = std::move(file);
            ByteReader start(package.m_bytes);
            // A chunk over the whole file has the block size where a package has its version.
            if (start.U32() == kPackageTag && start.U32() == kBlockSize)
            {
                std::vector<uint8_t> unpacked;
                start.MoveTo(0);
                UnpackChunk(start, unpacked);
                package.m_bytes = std::move(unpacked);
            }
            package.Read();
            package.Check();
            return package;
        }
        catch (const FormatError& e)
        {
            error = e.what();
            return std::nullopt;
        }
    }

    void Package::Read()
    {
        ByteReader in(m_bytes);
        if (in.U32() != kPackageTag)
            throw FormatError("not a package");
        const uint32_t version = in.U32();
        m_version = uint16_t(version);
        m_licensee_version = uint16_t(version >> 16);
        in.U32();  // size of the summary and the tables
        in.Text(); // folder name
        m_flags = in.U32();
        const uint32_t name_count = in.U32(), names_at = in.U32();
        const uint32_t export_count = in.U32(), exports_at = in.U32();
        const uint32_t import_count = in.U32(), imports_at = in.U32();
        in.Skip(5 * 4); // offsets of the dependency, cross-reference and thumbnail tables
        in.Skip(16);    // the package's id
        in.Skip(size_t(in.Count(12)) * 12); // earlier versions of the package
        in.Skip(2 * 4); // engine and cooker versions
        in.U32();       // kind of compression; the chunk table tells the same
        const uint32_t chunk_count = in.Count(16);
        std::vector<uint8_t> whole;
        for (uint32_t i = 0; i < chunk_count; i++)
        {
            const uint32_t offset = in.U32(), size = in.U32(), packed_at = in.U32();
            in.U32(); // packed size
            if (i == 0)
            {
                if (offset > m_bytes.size())
                    throw FormatError("the first chunk lies outside the file");
                whole.assign(m_bytes.begin(), m_bytes.begin() + offset);
            }
            if (offset < whole.size() || offset > kLargestPackage)
                throw FormatError("the chunks overlap");
            whole.resize(offset);
            ByteReader chunk(m_bytes, packed_at);
            UnpackChunk(chunk, whole);
            if (whole.size() != size_t(offset) + size)
                throw FormatError("a chunk differs from its table entry");
        }
        if (chunk_count)
            m_bytes = std::move(whole);

        const auto table = [&](uint32_t at, uint32_t count, size_t entry_size)
        {
            ByteReader t(m_bytes, at);
            if (count > t.Left() / entry_size)
                throw FormatError("a table lies outside the package");
            return t;
        };
        const auto name = [](ByteReader& t)
        {
            const uint32_t index = t.U32();
            return PackageName{ index, t.U32() };
        };

        ByteReader names = table(names_at, name_count, 12);
        m_names.reserve(name_count);
        for (uint32_t i = 0; i < name_count; i++)
        {
            m_names.push_back(names.Text());
            names.Skip(8); // flags
        }
        ByteReader imports = table(imports_at, import_count, 28);
        m_imports.resize(import_count);
        for (PackageImport& e : m_imports)
        {
            e.class_package = name(imports);
            e.class_name = name(imports);
            e.outer = imports.I32();
            e.name = name(imports);
        }
        ByteReader exports = table(exports_at, export_count, 68);
        m_exports.resize(export_count);
        for (PackageExport& e : m_exports)
        {
            e.object_class = exports.I32();
            e.super = exports.I32();
            e.outer = exports.I32();
            e.name = name(exports);
            e.archetype = exports.I32();
            e.object_flags = exports.U64();
            e.size = exports.U32();
            e.offset = exports.U32();
            e.export_flags = exports.U32();
            exports.Skip(size_t(exports.Count(4)) * 4); // objects per generation, for network play
            exports.Skip(16 + 4);                       // the id and flags of a package inside this one
        }
    }

    void Package::Check() const
    {
        const auto name = [&](PackageName n)
        {
            if (n.index >= m_names.size())
                throw FormatError("a name lies outside the table");
        };
        const auto object = [&](ObjectReference r)
        {
            if (r > 0 ? size_t(r) > m_exports.size() : size_t(-int64_t(r)) > m_imports.size())
                throw FormatError("an object lies outside the tables");
        };
        for (const PackageImport& e : m_imports)
        {
            name(e.class_package);
            name(e.class_name);
            name(e.name);
            object(e.outer);
        }
        for (const PackageExport& e : m_exports)
        {
            name(e.name);
            for (const ObjectReference r : { e.object_class, e.super, e.outer, e.archetype })
                object(r);
            if (uint64_t(e.offset) + e.size > m_bytes.size())
                throw FormatError("an object's data lies outside the package");
        }
        // Following "outer" must end, or Path would not.
        const size_t limit = m_exports.size() + m_imports.size();
        for (size_t i = 0; i < m_exports.size(); i++)
        {
            size_t steps = 0;
            for (ObjectReference r = ObjectReference(i + 1); r != 0; r = r > 0 ? m_exports[size_t(r) - 1].outer : m_imports[size_t(-int64_t(r)) - 1].outer)
                if (steps++ > limit)
                    throw FormatError("objects contain each other");
        }
        for (size_t i = 0; i < m_imports.size(); i++)
        {
            size_t steps = 0;
            for (ObjectReference r = m_imports[i].outer; r != 0; r = r > 0 ? m_exports[size_t(r) - 1].outer : m_imports[size_t(-int64_t(r)) - 1].outer)
                if (steps++ > limit)
                    throw FormatError("objects contain each other");
        }
    }

    std::u16string Package::Text(PackageName name) const
    {
        std::u16string text = m_names[name.index];
        if (name.number)
        {
            text += u'_';
            for (const char c : std::to_string(name.number - 1))
                text += char16_t(c);
        }
        return text;
    }

    std::u16string Package::Path(ObjectReference object) const
    {
        std::u16string path;
        while (object != 0)
        {
            const bool here = object > 0;
            const size_t index = size_t(here ? object : -int64_t(object)) - 1;
            const std::u16string part = Text(here ? m_exports[index].name : m_imports[index].name);
            path = path.empty() ? part : part + u'.' + path;
            object = here ? m_exports[index].outer : m_imports[index].outer;
        }
        return path;
    }

    std::u16string Package::ClassName(const PackageExport& object) const
    {
        const ObjectReference c = object.object_class;
        if (c == 0)
            return u"Class";
        return Text(c > 0 ? m_exports[size_t(c) - 1].name : m_imports[size_t(-int64_t(c)) - 1].name);
    }

    std::span<const uint8_t> Package::Data(const PackageExport& object) const
    {
        return Bytes().subspan(object.offset, object.size);
    }

    size_t Package::EndOfValues(const PackageExport& object) const
    {
        ByteReader in(Data(object));
        in.U32();
        const auto name = [&] {
            PackageName n;
            n.index = in.U32(), n.number = in.U32();
            if (n.index >= Names().size())
                throw FormatError("a name that is not there");
            return Text(n);
        };
        while (name() != u"None")
        {
            const std::u16string type = name();
            const uint32_t size = in.U32();
            in.U32(); // its place in a list
            if (type == u"ByteProperty" || type == u"StructProperty")
                name(); // of what
            in.Skip(type == u"BoolProperty" ? 1 : size);
        }
        return in.At();
    }
}
