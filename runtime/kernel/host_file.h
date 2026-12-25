#pragma once
// Host files for the kernel's Nt*File functions (kernel_io.cpp): Win32 on Windows, POSIX
// elsewhere (host_file.cpp). Attributes and times are given as the NT kernel has them, so the
// guest's structures are filled the same way on every host.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace HostFile
{
    // NT file attributes (the only ones the disc's files need).
    constexpr uint32_t kAttributeReadOnly = 0x01;
    constexpr uint32_t kAttributeDirectory = 0x10;
    constexpr uint32_t kAttributeNormal = 0x80;

    struct Info
    {
        uint32_t attributes = 0; // kAttribute*: read-only and directory, or normal
        uint64_t size = 0;
        // 100 ns units since 1601-01-01 UTC (NT's FILETIME).
        uint64_t creation = 0, last_access = 0, last_write = 0;
    };

    // The file or folder's information; false if it does not exist.
    bool Query(const std::filesystem::path& path, Info& info);

    struct DirectoryEntry
    {
        std::string name; // UTF-8
        Info info;
    };
    // The folder's entries, without "." and "..".
    std::vector<DirectoryEntry> List(const std::filesystem::path& folder);

    // How Open treats an existing or missing file (Windows' creation dispositions).
    enum class Disposition
    {
        OpenExisting,
        OpenAlways,
        CreateNew,
        CreateAlways,
        TruncateExisting,
    };

    class File
    {
    public:
        // Opens a file (or with `directory` a folder, for Query only), shared for reading by
        // others (and writing, when writable). nullptr on failure, with the host's error text.
        static std::unique_ptr<File> Open(const std::filesystem::path& path, bool writable, Disposition disposition,
                                          bool directory, std::string& error);
        ~File();

        // At `offset`, independent of any position. `done` is less than `length` at the end of
        // the file (0 past it). False on a host error, with its text.
        bool ReadAt(uint64_t offset, void* buffer, uint32_t length, uint32_t& done, std::string& error);
        bool WriteAt(uint64_t offset, const void* buffer, uint32_t length, uint32_t& done, std::string& error);
        void Flush();
        bool Query(Info& info);

    private:
        File() = default;
        intptr_t m_handle = -1; // HANDLE or file descriptor
    };
}
