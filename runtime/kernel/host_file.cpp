// Host files (host_file.h): Win32 on Windows, POSIX elsewhere.

#include "host_file.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOGDI // wingdi.h defines ERROR, which collides with LogSeverity::ERROR
#include <windows.h>

namespace
{
    uint64_t U64(const FILETIME& ft) { return (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime; }

    uint32_t Attributes(DWORD a)
    {
        const uint32_t kept = a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY);
        return kept != 0 ? kept : HostFile::kAttributeNormal;
    }

    std::string ErrorText(DWORD code)
    {
        return "error " + std::to_string(code);
    }

    std::string Narrow(const wchar_t* w)
    {
        char buf[MAX_PATH * 2];
        const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof(buf), nullptr, nullptr);
        return n > 0 ? std::string(buf) : std::string();
    }

    HANDLE H(intptr_t h) { return reinterpret_cast<HANDLE>(h); }
}

bool HostFile::Query(const std::filesystem::path& path, Info& info)
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a))
        return false;
    info.attributes = Attributes(a.dwFileAttributes);
    info.size = (uint64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    info.creation = U64(a.ftCreationTime);
    info.last_access = U64(a.ftLastAccessTime);
    info.last_write = U64(a.ftLastWriteTime);
    return true;
}

std::vector<HostFile::DirectoryEntry> HostFile::List(const std::filesystem::path& folder)
{
    std::vector<DirectoryEntry> entries;
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW((folder / L"*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE)
        return entries;
    do
    {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        DirectoryEntry e;
        e.name = Narrow(fd.cFileName);
        e.info.attributes = Attributes(fd.dwFileAttributes);
        e.info.size = (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        e.info.creation = U64(fd.ftCreationTime);
        e.info.last_access = U64(fd.ftLastAccessTime);
        e.info.last_write = U64(fd.ftLastWriteTime);
        entries.push_back(std::move(e));
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return entries;
}

std::unique_ptr<HostFile::File> HostFile::File::Open(const std::filesystem::path& path, bool writable, Disposition disposition,
                                                     bool directory, std::string& error)
{
    DWORD host_disposition = OPEN_EXISTING;
    switch (disposition)
    {
    case Disposition::OpenAlways: host_disposition = OPEN_ALWAYS; break;
    case Disposition::CreateNew: host_disposition = CREATE_NEW; break;
    case Disposition::CreateAlways: host_disposition = CREATE_ALWAYS; break;
    case Disposition::TruncateExisting: host_disposition = TRUNCATE_EXISTING; break;
    default: host_disposition = OPEN_EXISTING; break;
    }
    const DWORD access = writable ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
    HANDLE h = CreateFileW(path.c_str(), access, FILE_SHARE_READ | (writable ? FILE_SHARE_WRITE : 0), nullptr, host_disposition,
                           directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        error = ErrorText(GetLastError());
        return nullptr;
    }
    auto f = std::unique_ptr<File>(new File());
    f->m_handle = reinterpret_cast<intptr_t>(h);
    return f;
}

HostFile::File::~File()
{
    if (m_handle != -1)
        CloseHandle(H(m_handle));
}

bool HostFile::File::ReadAt(uint64_t offset, void* buffer, uint32_t length, uint32_t& done, std::string& error)
{
    OVERLAPPED ov{};
    ov.Offset = DWORD(offset);
    ov.OffsetHigh = DWORD(offset >> 32);
    DWORD got = 0;
    if (!ReadFile(H(m_handle), buffer, length, &got, &ov) && GetLastError() != ERROR_HANDLE_EOF)
    {
        error = ErrorText(GetLastError());
        return false;
    }
    done = got;
    return true;
}

bool HostFile::File::WriteAt(uint64_t offset, const void* buffer, uint32_t length, uint32_t& done, std::string& error)
{
    OVERLAPPED ov{};
    ov.Offset = DWORD(offset);
    ov.OffsetHigh = DWORD(offset >> 32);
    DWORD written = 0;
    if (!WriteFile(H(m_handle), buffer, length, &written, &ov))
    {
        error = ErrorText(GetLastError());
        return false;
    }
    done = written;
    return true;
}

void HostFile::File::Flush() { FlushFileBuffers(H(m_handle)); }

bool HostFile::File::Query(Info& info)
{
    BY_HANDLE_FILE_INFORMATION h{};
    if (!GetFileInformationByHandle(H(m_handle), &h))
        return false;
    info.attributes = Attributes(h.dwFileAttributes);
    info.size = (uint64_t(h.nFileSizeHigh) << 32) | h.nFileSizeLow;
    info.creation = U64(h.ftCreationTime);
    info.last_access = U64(h.ftLastAccessTime);
    info.last_write = U64(h.ftLastWriteTime);
    return true;
}

#else // POSIX

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace
{
    // NT time (100 ns since 1601) of a POSIX time.
    uint64_t NtTime(const timespec& t)
    {
        return uint64_t(t.tv_sec) * 10000000ULL + uint64_t(t.tv_nsec) / 100 + 116444736000000000ULL;
    }

    void FromStat(const struct stat& st, HostFile::Info& info)
    {
        uint32_t a = S_ISDIR(st.st_mode) ? HostFile::kAttributeDirectory : 0;
        if ((st.st_mode & S_IWUSR) == 0)
            a |= HostFile::kAttributeReadOnly;
        info.attributes = a != 0 ? a : HostFile::kAttributeNormal;
        info.size = S_ISDIR(st.st_mode) ? 0 : uint64_t(st.st_size);
        // No creation time in struct stat: the last status change stands in.
        info.creation = NtTime(st.st_ctim);
        info.last_access = NtTime(st.st_atim);
        info.last_write = NtTime(st.st_mtim);
    }
}

bool HostFile::Query(const std::filesystem::path& path, Info& info)
{
    struct stat st{};
    if (stat(path.c_str(), &st) != 0)
        return false;
    FromStat(st, info);
    return true;
}

std::vector<HostFile::DirectoryEntry> HostFile::List(const std::filesystem::path& folder)
{
    std::vector<DirectoryEntry> entries;
    DIR* d = opendir(folder.c_str());
    if (d == nullptr)
        return entries;
    while (const dirent* e = readdir(d))
    {
        if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0)
            continue;
        DirectoryEntry entry;
        entry.name = e->d_name;
        struct stat st{};
        if (fstatat(dirfd(d), e->d_name, &st, 0) == 0)
            FromStat(st, entry.info);
        entries.push_back(std::move(entry));
    }
    closedir(d);
    return entries;
}

std::unique_ptr<HostFile::File> HostFile::File::Open(const std::filesystem::path& path, bool writable, Disposition disposition,
                                                     bool directory, std::string& error)
{
    int flags = O_CLOEXEC;
    if (directory)
        flags |= O_RDONLY | O_DIRECTORY;
    else
    {
        flags |= writable ? O_RDWR : O_RDONLY;
        switch (disposition)
        {
        case Disposition::OpenAlways: flags |= O_CREAT; break;
        case Disposition::CreateNew: flags |= O_CREAT | O_EXCL; break;
        case Disposition::CreateAlways: flags |= O_CREAT | O_TRUNC; break;
        case Disposition::TruncateExisting: flags |= O_TRUNC; break;
        default: break;
        }
    }
    const int fd = open(path.c_str(), flags, 0644);
    if (fd < 0)
    {
        error = std::strerror(errno);
        return nullptr;
    }
    auto f = std::unique_ptr<File>(new File());
    f->m_handle = fd;
    return f;
}

HostFile::File::~File()
{
    if (m_handle != -1)
        close(int(m_handle));
}

bool HostFile::File::ReadAt(uint64_t offset, void* buffer, uint32_t length, uint32_t& done, std::string& error)
{
    done = 0;
    while (done < length)
    {
        const ssize_t n = pread(int(m_handle), static_cast<uint8_t*>(buffer) + done, length - done, off_t(offset + done));
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            error = std::strerror(errno);
            return false;
        }
        if (n == 0)
            break; // end of file
        done += uint32_t(n);
    }
    return true;
}

bool HostFile::File::WriteAt(uint64_t offset, const void* buffer, uint32_t length, uint32_t& done, std::string& error)
{
    done = 0;
    while (done < length)
    {
        const ssize_t n = pwrite(int(m_handle), static_cast<const uint8_t*>(buffer) + done, length - done, off_t(offset + done));
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            error = std::strerror(errno);
            return false;
        }
        done += uint32_t(n);
    }
    return true;
}

void HostFile::File::Flush() { fsync(int(m_handle)); }

bool HostFile::File::Query(Info& info)
{
    struct stat st{};
    if (fstat(int(m_handle), &st) != 0)
        return false;
    FromStat(st, info);
    return true;
}

#endif
