#include "game_archive.h"

#include "lzx_decoder.h"
#include "vfs.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace
{
    bool ReadLoose(const std::string& path, std::vector<uint8_t>& out)
    {
        std::filesystem::path file;
        std::error_code ec;
        if (!Vfs::Resolve("d:\\" + path, file) || !std::filesystem::is_regular_file(file, ec))
            return false;
        std::ifstream in(file, std::ios::binary);
        out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return in.good() || in.eof();
    }

    constexpr uint32_t kTag = 0x9E2A83C1;
    constexpr char kPackageFolder[] = "SHGame\\CookedXenon";

    struct Bad
    {
        std::string what;
    };

    // Big-endian reads from memory; anything out of range ends the parse.
    struct Cursor
    {
        const uint8_t* data;
        size_t size, at = 0;

        const uint8_t* Take(size_t n)
        {
            if (n > size || at > size - n)
                throw Bad{"data past the end"};
            at += n;
            return data + at - n;
        }
        uint32_t U32()
        {
            const uint8_t* p = Take(4);
            return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
        }
        std::string Text()
        {
            const int32_t n = int32_t(U32());
            if (n >= 0)
            {
                const char* p = reinterpret_cast<const char*>(Take(size_t(n)));
                return std::string(p, p + std::max(0, n - 1));
            }
            const uint8_t* p = Take(size_t(-int64_t(n)) * 2);
            std::string s;
            for (int64_t i = 0; i + 1 < -int64_t(n); i++)
                s += p[i * 2] == 0 ? char(p[i * 2 + 1]) : '?';
            return s;
        }
    };

    class PackageFile
    {
    public:
        explicit PackageFile(const std::string& path)
        {
            std::filesystem::path file;
            if (!Vfs::Resolve("d:\\" + path, file))
                throw Bad{"no such file"};
            m_in.open(file, std::ios::binary);
            if (!m_in)
                throw Bad{"cannot be opened"};
            std::vector<uint8_t> head = Raw(0, 8);
            if (Cursor c{head.data(), head.size()}; c.U32() != kTag)
                throw Bad{"not a package"};
            else if (c.U32() == 0x20000) // one chunk over the whole file
            {
                m_data = Chunk(0);
                m_whole = true;
            }
        }

        // Unpacked bytes [offset, offset + size).
        std::vector<uint8_t> Bytes(uint64_t offset, uint64_t size)
        {
            if (m_whole)
            {
                if (offset + size > m_data.size())
                    throw Bad{"data past the end"};
                return {m_data.begin() + ptrdiff_t(offset), m_data.begin() + ptrdiff_t(offset + size)};
            }
            std::vector<uint8_t> out;
            for (Span& s : m_chunks)
            {
                if (offset + out.size() < s.offset || offset + out.size() >= uint64_t(s.offset) + s.size || out.size() == size)
                    continue;
                if (s.data.empty())
                    s.data = Chunk(s.packed_at);
                const size_t from = size_t(offset + out.size() - s.offset);
                const size_t n = size_t(std::min<uint64_t>(size - out.size(), s.data.size() - from));
                out.insert(out.end(), s.data.begin() + ptrdiff_t(from), s.data.begin() + ptrdiff_t(from + n));
            }
            if (out.size() != size)
                throw Bad{"data outside the chunks"};
            return out;
        }

        void ReadSummary()
        {
            const std::vector<uint8_t> head = m_whole ? std::vector<uint8_t>(m_data.begin(), m_data.begin() + ptrdiff_t(std::min<size_t>(m_data.size(), 0x10000)))
                                                      : Raw(0, 0x10000, true);
            Cursor c{head.data(), head.size(), 4};
            c.U32(), header_size = c.U32();
            c.Text(), c.U32();
            names = c.U32(), names_at = c.U32(), exports = c.U32(), exports_at = c.U32(), imports = c.U32(), imports_at = c.U32();
            c.Take(5 * 4 + 16);
            const uint32_t generations = c.U32();
            c.Take(size_t(generations) * 12);
            c.Take(3 * 4);
            for (uint32_t n = c.U32(); n > 0; n--)
            {
                Span s;
                s.offset = c.U32(), s.size = c.U32(), s.packed_at = c.U32(), c.U32();
                m_chunks.push_back(std::move(s));
            }
        }

        uint32_t header_size = 0, names = 0, names_at = 0, exports = 0, exports_at = 0, imports = 0, imports_at = 0;

    private:
        struct Span
        {
            uint32_t offset = 0, size = 0, packed_at = 0;
            std::vector<uint8_t> data;
        };

        std::vector<uint8_t> Raw(uint64_t offset, size_t size, bool short_ok = false)
        {
            std::vector<uint8_t> out(size);
            m_in.clear();
            m_in.seekg(std::streamoff(offset));
            m_in.read(reinterpret_cast<char*>(out.data()), std::streamsize(size));
            if (size_t(m_in.gcount()) != size)
            {
                if (!short_ok)
                    throw Bad{"file too short"};
                out.resize(size_t(m_in.gcount()));
            }
            return out;
        }

        std::vector<uint8_t> Chunk(uint64_t at)
        {
            const std::vector<uint8_t> head = Raw(at, 16);
            Cursor c{head.data(), head.size()};
            if (c.U32() != kTag)
                throw Bad{"no chunk where the table says"};
            const uint32_t block = c.U32();
            c.U32();
            const uint32_t total = c.U32();
            if (block == 0 || total > 0x20000000)
                throw Bad{"bad chunk"};
            const size_t blocks = (size_t(total) + block - 1) / block;
            const std::vector<uint8_t> table = Raw(at + 16, blocks * 8);
            Cursor t{table.data(), table.size()};
            uint64_t from = at + 16 + blocks * 8;
            std::vector<uint8_t> out;
            out.reserve(total);
            Lzx::Decoder decoder(17);
            std::string error;
            for (size_t i = 0; i < blocks; i++)
            {
                const uint32_t packed = t.U32(), size = t.U32();
                const std::vector<uint8_t> in = Raw(from, packed);
                from += packed;
                decoder.Reset();
                if (!Lzx::DecompressCall(decoder, in.data(), in.size(), out, size, error))
                    throw Bad{"LZX: " + error};
            }
            if (out.size() != total)
                throw Bad{"chunk of the wrong size"};
            return out;
        }

        std::ifstream m_in;
        std::vector<Span> m_chunks;
        std::vector<uint8_t> m_data; // m_whole: the unpacked file
        bool m_whole = false;
    };

    void ReadShaderCache(const std::vector<uint8_t>& object, const std::function<void(const uint8_t*, size_t)>& found)
    {
        Cursor c{object.data(), object.size()};
        c.Take(12);
        if (*c.Take(1) != 2)
            throw Bad{"a shader cache of another platform"};
        const uint32_t types = c.U32();
        c.Take(size_t(types) * 12);
        for (uint32_t groups = c.U32(); groups > 0; groups--)
        {
            c.Take(8);
            const uint32_t count = c.U32();
            Cursor entries{c.Take(size_t(count) * 24), size_t(count) * 24};
            std::vector<std::vector<uint8_t>> code;
            for (uint32_t blocks = c.U32(); blocks > 0; blocks--)
            {
                const uint32_t size = c.U32(), packed = c.U32();
                Lzx::Decoder decoder(17);
                std::string error;
                if (!Lzx::DecompressCall(decoder, c.Take(packed), packed, code.emplace_back(), size, error))
                    throw Bad{"LZX: " + error};
            }
            for (uint32_t i = 0; i < count; i++)
            {
                entries.Take(16);
                const uint32_t block = entries.U32() >> 16, place = entries.U32(), offset = place >> 16, size = place & 0xFFFF;
                if (block >= code.size() || offset + size > code[block].size())
                    throw Bad{"shader past its block"};
                found(code[block].data() + offset, size);
            }
        }
    }
}

std::vector<std::string> GameArchive::Packages()
{
    std::vector<std::string> out;
    std::filesystem::path folder;
    std::error_code ec;
    if (!Vfs::Resolve(std::string("d:\\") + kPackageFolder, folder))
        return out;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
    {
        const std::string name = entry.path().filename().string();
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (lower.ends_with(".xxx") && !lower.starts_with("loc_") && lower != "guidcache.xxx") // texts and voices; a list of ids
            out.push_back(std::string(kPackageFolder) + "\\" + name);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool GameArchive::ReadPackageShaders(const std::string& path, const std::function<void(const uint8_t*, size_t)>& found, std::string& error)
{
    try
    {
        PackageFile file(path);
        file.ReadSummary();
        const std::vector<uint8_t> names = file.Bytes(file.names_at, file.imports_at - file.names_at);
        Cursor n{names.data(), names.size()};
        uint32_t wanted = file.names;
        for (uint32_t i = 0; i < file.names; i++)
        {
            if (n.Text() == "ShaderCache")
                wanted = i;
            n.Take(8);
        }
        if (wanted == file.names)
            return true;
        const std::vector<uint8_t> imports = file.Bytes(file.imports_at, size_t(file.imports) * 28);
        Cursor m{imports.data(), imports.size()};
        std::vector<bool> is_cache(file.imports);
        for (uint32_t i = 0; i < file.imports; i++)
        {
            m.Take(20);
            is_cache[i] = m.U32() == wanted;
            m.U32();
        }
        const std::vector<uint8_t> exports = file.Bytes(file.exports_at, file.header_size - file.exports_at);
        Cursor e{exports.data(), exports.size()};
        for (uint32_t i = 0; i < file.exports; i++)
        {
            const int32_t cls = int32_t(e.U32());
            e.Take(4 + 4 + 8 + 4 + 8);
            const uint32_t size = e.U32(), offset = e.U32();
            e.U32();
            const uint32_t objects = e.U32();
            e.Take(size_t(objects) * 4 + 20);
            if (cls < 0 && size_t(-int64_t(cls)) <= is_cache.size() && is_cache[size_t(-int64_t(cls)) - 1])
                ReadShaderCache(file.Bytes(offset, size), found);
        }
        return true;
    }
    catch (const Bad& bad)
    {
        error = bad.what;
        return false;
    }
}

bool GameArchive::Read(const std::string& path, std::vector<uint8_t>& out)
{
    return ReadLoose(path, out);
}
