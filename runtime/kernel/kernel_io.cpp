// File-system kernel calls on top of the minimal VFS (vfs.h), plus DbgPrint.
// Phase 1 scope: synchronous I/O; the disc (d:\, game:\) is read-only, d:\Save is writable.
//
// Signatures and guest layouts follow Xenia's xboxkrnl implementation and match the
// boot-log arguments (e.g. NtCreateFile attributes in r5, NtReadFile IO_STATUS_BLOCK in r7,
// NtQueryInformationFile length 0x38 for class 0x22). Guest layouts used here:
//   OBJECT_ATTRIBUTES : be32 root_directory, be32 name (ANSI_STRING*), be32 attributes
//   ANSI_STRING       : be16 length, be16 maximum_length, be32 buffer
//   IO_STATUS_BLOCK   : be32 status, be32 information
//   FILE_NETWORK_OPEN_INFORMATION (0x38): be64 creation, last_access, last_write, change,
//                       allocation_size, end_of_file; be32 attributes; 4 bytes padding
//   FILE_STANDARD_INFORMATION (0x18): be64 allocation_size, end_of_file; be32 links;
//                       u8 delete_pending, u8 directory; 2 bytes padding
//   FILE_POSITION_INFORMATION (8): be64 current_byte_offset

#include "guest_memory.h"
#include "host_file.h"
#include "imports.h"
#include "kernel_objects.h"
#include "log.h"
#include "vfs.h"
#include "xam_common.h"

#include <ppc_context.h>

#include <cstring>
#include <memory>
#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr uint32_t X_STATUS_SUCCESS = 0x00000000;
    constexpr uint32_t X_STATUS_PENDING = 0x00000103;
    // NT create options: the handle's I/O is synchronous (FILE_SYNCHRONOUS_IO_ALERT / _NONALERT).
    constexpr uint32_t X_FILE_SYNCHRONOUS_IO = 0x00000030;
    constexpr uint32_t X_STATUS_INVALID_INFO_CLASS = 0xC0000003;
    constexpr uint32_t X_STATUS_INFO_LENGTH_MISMATCH = 0xC0000004;
    constexpr uint32_t X_STATUS_INVALID_HANDLE = 0xC0000008;
    constexpr uint32_t X_STATUS_INVALID_PARAMETER = 0xC000000D;
    constexpr uint32_t X_STATUS_END_OF_FILE = 0xC0000011;
    constexpr uint32_t X_STATUS_ACCESS_DENIED = 0xC0000022;
    constexpr uint32_t X_STATUS_OBJECT_NAME_NOT_FOUND = 0xC0000034;
    constexpr uint32_t X_STATUS_OBJECT_PATH_NOT_FOUND = 0xC000003A;

    // Creation dispositions; the disc is read-only, so only "open existing" variants work.
    constexpr uint32_t X_FILE_SUPERSEDE = 0;
    constexpr uint32_t X_FILE_OPEN = 1;
    constexpr uint32_t X_FILE_CREATE = 2;
    constexpr uint32_t X_FILE_OPEN_IF = 3;
    constexpr uint32_t X_FILE_OVERWRITE = 4;
    constexpr uint32_t X_FILE_OVERWRITE_IF = 5;
    // IO_STATUS_BLOCK.information after an open
    constexpr uint32_t X_FILE_OPENED = 1;
    constexpr uint32_t X_FILE_CREATED = 2;
    constexpr uint32_t X_FILE_OVERWRITTEN = 3;
    constexpr uint32_t X_FILE_DIRECTORY_FILE = 0x1; // create option
    constexpr uint32_t X_STATUS_OBJECT_NAME_COLLISION = 0xC0000035;

    constexpr uint32_t X_FileStandardInformation = 5;
    constexpr uint32_t X_FilePositionInformation = 14;
    constexpr uint32_t X_FileNetworkOpenInformation = 34;

    // Guest handle values for files: a runtime choice (non-zero, 4-aligned, far from the
    // pseudo handles -1/-2). Not a console value.
    constexpr uint32_t kFirstFileHandle = 0xF8000004;

    struct OpenFileState
    {
        std::unique_ptr<HostFile::File> handle;
        bool directory = false;
        bool writable = false;
        // Opened with FILE_SYNCHRONOUS_IO_*: reads and writes return their own status; on any
        // other handle they complete at once but return STATUS_PENDING, as Xenia's
        // NtReadFile / NtWriteFile (the result arrives through the event, the I/O status block
        // and the completion APC).
        bool synchronous = true;
        uint64_t position = 0;
        std::string guest_path;
        std::filesystem::path host_path;

        // Directory enumeration state (NtQueryDirectoryFile).
        bool enumerated = false;
        std::vector<HostFile::DirectoryEntry> entries;
        size_t next_entry = 0;
    };

    std::mutex g_files_mutex;
    std::unordered_map<uint32_t, std::shared_ptr<OpenFileState>> g_files;
    uint32_t g_next_handle = kFirstFileHandle;

    std::shared_ptr<OpenFileState> LookupFile(uint32_t handle)
    {
        std::lock_guard lock(g_files_mutex);
        auto it = g_files.find(handle);
        return it == g_files.end() ? nullptr : it->second;
    }

    uint16_t Read16(uint32_t addr)
    {
        const uint8_t* p = GuestMemory::Base() + addr;
        return uint16_t((p[0] << 8) | p[1]);
    }

    uint64_t Read64(uint32_t addr)
    {
        return (uint64_t(GuestMemory::Read32(addr)) << 32) | GuestMemory::Read32(addr + 4);
    }

    // Path named by an OBJECT_ATTRIBUTES. Absolute guest paths ("d:\x") are used as they
    // are; a root directory handle that is one of our file handles is prefixed.
    std::string ObjectAttributesPath(uint32_t obj_attrs)
    {
        if (obj_attrs == 0)
            return {};
        const uint32_t name = GuestMemory::Read32(obj_attrs + 4);
        if (name == 0)
            return {};
        const uint16_t len = Read16(name);
        const uint32_t buf = GuestMemory::Read32(name + 4);
        if (buf == 0)
            return {};
        std::string path(reinterpret_cast<const char*>(GuestMemory::Base() + buf), len);
        const uint32_t root = GuestMemory::Read32(obj_attrs);
        if (auto dir = LookupFile(root); dir != nullptr && dir->directory)
            path = dir->guest_path + "\\" + path;
        // Other root values (boot log: 0xFFFFFFFD with "d:\..." names) carry no prefix.
        return path;
    }

    void SetIoStatus(uint32_t io_status, uint32_t status, uint32_t information)
    {
        if (io_status == 0)
            return;
        GuestMemory::Write32(io_status, status);
        GuestMemory::Write32(io_status + 4, information);
    }

    // Fill a FILE_NETWORK_OPEN_INFORMATION (0x38 bytes) from host file information.
    void WriteNetworkOpenInfo(uint32_t info, const HostFile::Info& a)
    {
        GuestMemory::Write64(info + 0x00, a.creation);
        GuestMemory::Write64(info + 0x08, a.last_access);
        GuestMemory::Write64(info + 0x10, a.last_write);
        GuestMemory::Write64(info + 0x18, a.last_write); // change time
        GuestMemory::Write64(info + 0x20, a.size);       // allocation size
        GuestMemory::Write64(info + 0x28, a.size);       // end of file
        // Only directory/read-only/normal bits are meaningful for the disc (HostFile's).
        GuestMemory::Write32(info + 0x30, a.attributes);
        GuestMemory::Write32(info + 0x34, 0);
    }

    // Shared body of NtCreateFile / NtOpenFile. `options` are the NT create options
    // (FILE_DIRECTORY_FILE = 1 creates/opens a directory).
    uint32_t OpenFile(const char* api, uint32_t handle_out, uint32_t access, uint32_t obj_attrs, uint32_t io_status,
                      uint32_t disposition, uint32_t options, uint32_t lr)
    {
        if (handle_out != 0)
            GuestMemory::Write32(handle_out, 0);
        const std::string guest_path = ObjectAttributesPath(obj_attrs);
        std::filesystem::path host;
        bool writable = false;
        if (guest_path.empty() || !Vfs::Resolve(guest_path, host, &writable))
        {
            LOG_KERNEL(WARN, "%s \"%s\" -> path not found (lr=%08X)", api, guest_path.c_str(), lr);
            SetIoStatus(io_status, X_STATUS_OBJECT_PATH_NOT_FOUND, 0);
            return X_STATUS_OBJECT_PATH_NOT_FOUND;
        }
        const bool opens_existing_only = disposition == X_FILE_OPEN;
        if (!writable && disposition != X_FILE_OPEN && disposition != X_FILE_OPEN_IF)
        {
            LOG_KERNEL(WARN, "%s \"%s\" disposition %u on read-only disc -> access denied (lr=%08X)", api,
                       guest_path.c_str(), disposition, lr);
            SetIoStatus(io_status, X_STATUS_ACCESS_DENIED, 0);
            return X_STATUS_ACCESS_DENIED;
        }

        HostFile::Info existing;
        const bool exists = HostFile::Query(host, existing);
        uint32_t attrs = exists ? existing.attributes : 0;
        uint32_t information = X_FILE_OPENED;
        if (!exists && (!writable || opens_existing_only))
        {
            LOG_KERNEL(INFO, "%s \"%s\" -> not found (lr=%08X)", api, guest_path.c_str(), lr);
            // A title that packs its files asks for the loose file first, then reads its archive, so
            // the request counts for --exit-on-open too.
            Kernel::NoteFileOpened(guest_path);
            SetIoStatus(io_status, X_STATUS_OBJECT_NAME_NOT_FOUND, 0);
            return X_STATUS_OBJECT_NAME_NOT_FOUND;
        }
        if (exists && disposition == X_FILE_CREATE)
        {
            SetIoStatus(io_status, X_STATUS_OBJECT_NAME_COLLISION, 0);
            return X_STATUS_OBJECT_NAME_COLLISION;
        }
        if (!exists && (options & X_FILE_DIRECTORY_FILE))
        {
            std::error_code ec;
            std::filesystem::create_directories(host, ec);
            if (ec)
            {
                LOG_KERNEL(WARN, "%s \"%s\": cannot create directory (%s)", api, guest_path.c_str(), ec.message().c_str());
                SetIoStatus(io_status, X_STATUS_ACCESS_DENIED, 0);
                return X_STATUS_ACCESS_DENIED;
            }
            attrs = HostFile::kAttributeDirectory;
            information = X_FILE_CREATED;
        }

        auto file = std::make_shared<OpenFileState>();
        file->directory = exists ? (attrs & HostFile::kAttributeDirectory) != 0 : (options & X_FILE_DIRECTORY_FILE) != 0;
        file->guest_path = guest_path;
        file->host_path = host;
        file->synchronous = (options & X_FILE_SYNCHRONOUS_IO) != 0;
        HostFile::Disposition host_disposition = HostFile::Disposition::OpenExisting;
        if (writable && !file->directory)
        {
            switch (disposition)
            {
            case X_FILE_SUPERSEDE:
            case X_FILE_OVERWRITE_IF: host_disposition = HostFile::Disposition::CreateAlways; break;
            case X_FILE_CREATE: host_disposition = HostFile::Disposition::CreateNew; break;
            case X_FILE_OPEN_IF: host_disposition = HostFile::Disposition::OpenAlways; break;
            case X_FILE_OVERWRITE: host_disposition = HostFile::Disposition::TruncateExisting; break;
            default: host_disposition = HostFile::Disposition::OpenExisting; break;
            }
            if (!exists)
                information = X_FILE_CREATED;
            else if (disposition == X_FILE_SUPERSEDE || disposition == X_FILE_OVERWRITE ||
                     disposition == X_FILE_OVERWRITE_IF)
                information = X_FILE_OVERWRITTEN;
        }
        file->writable = writable;
        std::string error;
        file->handle = HostFile::File::Open(host, writable, host_disposition, file->directory, error);
        if (file->handle == nullptr)
        {
            LOG_KERNEL(WARN, "%s \"%s\": host open failed (%s) (lr=%08X)", api, guest_path.c_str(), error.c_str(), lr);
            SetIoStatus(io_status, X_STATUS_ACCESS_DENIED, 0);
            return X_STATUS_ACCESS_DENIED;
        }

        uint32_t handle;
        {
            std::lock_guard lock(g_files_mutex);
            handle = g_next_handle;
            g_next_handle += 4;
            g_files.emplace(handle, file);
        }
        if (handle_out != 0)
            GuestMemory::Write32(handle_out, handle);
        SetIoStatus(io_status, X_STATUS_SUCCESS, information);
        LOG_KERNEL(INFO, "%s \"%s\" access=%08X disposition=%u -> handle %08X%s%s (lr=%08X)", api, guest_path.c_str(),
                   access, disposition, handle, file->directory ? " [dir]" : "",
                   information == X_FILE_CREATED ? " [created]" : "", lr);
        Kernel::NoteFileOpened(guest_path);
        return X_STATUS_SUCCESS;
    }
    std::string GuestCString(uint32_t addr, size_t max = 512)
    {
        if (addr == 0)
            return "(null)";
        const char* s = reinterpret_cast<const char*>(GuestMemory::Base() + addr);
        return std::string(s, strnlen(s, max));
    }
}

// NtCreateFile(u32* handle_out, u32 desired_access, OBJECT_ATTRIBUTES* attrs, IO_STATUS_BLOCK* io_status,
//              u64* allocation_size, u32 file_attributes, u32 share_access, u32 creation_disposition)
PPC_FUNC(__imp__NtCreateFile)
{
    (void)base;
    IMPORT_ENTER(NtCreateFile);
    // 9th argument (create_options) is on the caller's stack at r1 + 0x54 (verified at the
    // XAPI caller sub_826BBE78: stw r11,84(r1) with r11 = 0x4021 before the call).
    const uint32_t options = GuestMemory::Read32(ctx.r1.u32 + 0x54);
    ctx.r3.u64 = OpenFile("NtCreateFile", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r10.u32, options,
                          uint32_t(ctx.lr));
}

// NtOpenFile(u32* handle_out, u32 desired_access, OBJECT_ATTRIBUTES* attrs, IO_STATUS_BLOCK* io_status,
//            u32 share_access, u32 open_options)
PPC_FUNC(__imp__NtOpenFile)
{
    (void)base;
    IMPORT_ENTER(NtOpenFile);
    ctx.r3.u64 = OpenFile("NtOpenFile", ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, X_FILE_OPEN, ctx.r8.u32,
                          uint32_t(ctx.lr));
}

// NtQueryFullAttributesFile(OBJECT_ATTRIBUTES* attrs, FILE_NETWORK_OPEN_INFORMATION* info)
PPC_FUNC(__imp__NtQueryFullAttributesFile)
{
    (void)base;
    IMPORT_ENTER(NtQueryFullAttributesFile);
    const std::string guest_path = ObjectAttributesPath(ctx.r3.u32);
    std::filesystem::path host;
    HostFile::Info a;
    if (guest_path.empty() || !Vfs::Resolve(guest_path, host) || !HostFile::Query(host, a))
    {
        LOG_KERNEL(INFO, "NtQueryFullAttributesFile \"%s\" -> not found (lr=%08X)", guest_path.c_str(),
                   uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_OBJECT_NAME_NOT_FOUND;
        return;
    }
    if (ctx.r4.u32 != 0)
        WriteNetworkOpenInfo(ctx.r4.u32, a);
    LOG_KERNEL(INFO, "NtQueryFullAttributesFile \"%s\" -> size %llu (lr=%08X)", guest_path.c_str(),
               static_cast<unsigned long long>(a.size), uint32_t(ctx.lr));
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtReadFile(u32 handle, u32 event, u32 apc_routine, u32 apc_context, IO_STATUS_BLOCK* io_status,
//            void* buffer, u32 length, u64* byte_offset)
// Completes at once; then the event (if any) is set and the completion APC (if any) is
// queued to this thread, as Xenia. Big Bumpin' (lr 0x8212F7D0) and Sneak King (lr 0x820D3B08)
// read their first package this way and need the APC.
PPC_FUNC(__imp__NtReadFile)
{
    IMPORT_ENTER(NtReadFile);
    const uint32_t handle = ctx.r3.u32, event = ctx.r4.u32, apc = ctx.r5.u32, apc_context = ctx.r6.u32,
                   io_status = ctx.r7.u32;
    const uint32_t buffer = ctx.r8.u32, length = ctx.r9.u32, offset_ptr = ctx.r10.u32;
    auto file = LookupFile(handle);
    if (file == nullptr || file->directory)
    {
        LOG_KERNEL(WARN, "NtReadFile: invalid handle %08X (lr=%08X)", handle, uint32_t(ctx.lr));
        SetIoStatus(io_status, X_STATUS_INVALID_HANDLE, 0);
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    // The read completes synchronously below; the event (if any) is set once it has, so a
    // caller that waits on it returns immediately, and the completion APC is queued.
    struct SignalOnExit
    {
        uint32_t event, apc, apc_context, io_status;
        ~SignalOnExit()
        {
            if (event != 0 && !Kernel::SetEventHandle(event))
                LOG_KERNEL(WARN, "NtReadFile: completion event %08X is not an event", event);
            Kernel::QueueIoCompletionApc(apc, apc_context, io_status);
        }
    } signal_on_exit{event, apc, apc_context, io_status};
    if (event != 0)
        Kernel::ResetEventHandle(event);

    uint64_t offset = file->position;
    if (offset_ptr != 0)
    {
        const uint64_t requested = Read64(offset_ptr);
        // 0xFFFFFFFF'FFFFFFFE = FILE_USE_FILE_POINTER_POSITION
        if (requested != 0xFFFFFFFFFFFFFFFEull)
            offset = requested;
    }

    uint32_t got = 0;
    std::string error;
    if (!file->handle->ReadAt(offset, base + buffer, length, got, error))
    {
        LOG_KERNEL(WARN, "NtReadFile %s: host read failed (%s)", file->guest_path.c_str(), error.c_str());
        SetIoStatus(io_status, X_STATUS_ACCESS_DENIED, 0);
        ctx.r3.u64 = X_STATUS_ACCESS_DENIED;
        return;
    }
    file->position = offset + got;
    {
        // The first reads at INFO, with their completion event and APC (start-up loading).
        static std::atomic<uint32_t> logged{0};
        if (logged.fetch_add(1) < 300)
            LOG_KERNEL(INFO, "NtReadFile %s @%llu len %u -> %u (event %08X, APC %08X(%08X), %s)", file->guest_path.c_str(),
                       static_cast<unsigned long long>(offset), length, got, event, apc, apc_context,
                       file->synchronous ? "synchronous" : "pending");
        else
            LOG_KERNEL(TRACE, "NtReadFile %s @%llu len %u -> %u", file->guest_path.c_str(),
                       static_cast<unsigned long long>(offset), length, got);
    }
    if (got == 0 && length != 0)
    {
        SetIoStatus(io_status, X_STATUS_END_OF_FILE, 0);
        ctx.r3.u64 = X_STATUS_END_OF_FILE;
        return;
    }
    Vfs::ApplyReadFilters(file->guest_path, offset, base + buffer, got); // in-memory patches (vfs.h)
    SetIoStatus(io_status, X_STATUS_SUCCESS, got);
    ctx.r3.u64 = file->synchronous ? X_STATUS_SUCCESS : X_STATUS_PENDING;
}

// NtWriteFile(u32 handle, u32 event, u32 apc_routine, u32 apc_context, IO_STATUS_BLOCK* io_status,
//             const void* buffer, u32 length, u64* byte_offset)  (same layout as NtReadFile)
// Only files on a writable mount (d:\Save) accept writes. Completes synchronously; the completion
// APC is queued as for NtReadFile.
PPC_FUNC(__imp__NtWriteFile)
{
    IMPORT_ENTER(NtWriteFile);
    const uint32_t handle = ctx.r3.u32, event = ctx.r4.u32, io_status = ctx.r7.u32;
    const uint32_t buffer = ctx.r8.u32, length = ctx.r9.u32, offset_ptr = ctx.r10.u32;
    auto file = LookupFile(handle);
    if (file == nullptr || file->directory || !file->writable)
    {
        LOG_KERNEL(WARN, "NtWriteFile: handle %08X is not a writable file (lr=%08X)", handle, uint32_t(ctx.lr));
        SetIoStatus(io_status, X_STATUS_ACCESS_DENIED, 0);
        ctx.r3.u64 = file == nullptr ? X_STATUS_INVALID_HANDLE : X_STATUS_ACCESS_DENIED;
        return;
    }
    uint64_t offset = file->position;
    if (offset_ptr != 0)
    {
        const uint64_t requested = Read64(offset_ptr);
        if (requested != 0xFFFFFFFFFFFFFFFEull) // FILE_USE_FILE_POINTER_POSITION
            offset = requested;
    }
    uint32_t written = 0;
    std::string error;
    if (!file->handle->WriteAt(offset, base + buffer, length, written, error))
    {
        LOG_KERNEL(WARN, "NtWriteFile %s: host write failed (%s)", file->guest_path.c_str(), error.c_str());
        SetIoStatus(io_status, X_STATUS_ACCESS_DENIED, 0);
        ctx.r3.u64 = X_STATUS_ACCESS_DENIED;
        return;
    }
    file->position = offset + written;
    LOG_KERNEL(INFO, "NtWriteFile %s @%llu len %u", file->guest_path.c_str(), static_cast<unsigned long long>(offset),
               length);
    SetIoStatus(io_status, X_STATUS_SUCCESS, written);
    if (event != 0)
        Kernel::SetEventHandle(event);
    Kernel::QueueIoCompletionApc(ctx.r5.u32, ctx.r6.u32, io_status);
    ctx.r3.u64 = file->synchronous ? X_STATUS_SUCCESS : X_STATUS_PENDING;
}

// NtFlushBuffersFile(u32 handle, IO_STATUS_BLOCK* io_status)
PPC_FUNC(__imp__NtFlushBuffersFile)
{
    (void)base;
    IMPORT_ENTER(NtFlushBuffersFile);
    auto file = LookupFile(ctx.r3.u32);
    if (file == nullptr)
    {
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    if (file->writable && !file->directory)
        file->handle->Flush();
    SetIoStatus(ctx.r4.u32, X_STATUS_SUCCESS, 0);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}
// NtQueryInformationFile(u32 handle, IO_STATUS_BLOCK* io_status, void* info, u32 length, u32 info_class)
PPC_FUNC(__imp__NtQueryInformationFile)
{
    (void)base;
    IMPORT_ENTER(NtQueryInformationFile);
    const uint32_t handle = ctx.r3.u32, io_status = ctx.r4.u32, info = ctx.r5.u32, length = ctx.r6.u32;
    const uint32_t info_class = ctx.r7.u32;
    auto file = LookupFile(handle);
    if (file == nullptr)
    {
        LOG_KERNEL(WARN, "NtQueryInformationFile: invalid handle %08X (lr=%08X)", handle, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    HostFile::Info h;
    file->handle->Query(h);
    const uint64_t size = h.size;

    uint32_t needed = 0;
    switch (info_class)
    {
    case X_FileNetworkOpenInformation: needed = 0x38; break;
    case X_FileStandardInformation: needed = 0x18; break;
    case X_FilePositionInformation: needed = 0x08; break;
    case 26: // XFileSectorInformation: a host file has no disc sector. The caller (sub_83000148)
             // turns a failure into -1, "unknown", which only drops the sort by disc position.
        ctx.r3.u64 = X_STATUS_INVALID_PARAMETER;
        return;
    default:
        LOG_KERNEL(WARN, "NtQueryInformationFile %s: class %u not implemented (lr=%08X)", file->guest_path.c_str(),
                   info_class, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_INFO_CLASS;
        return;
    }
    if (length < needed)
    {
        ctx.r3.u64 = X_STATUS_INFO_LENGTH_MISMATCH;
        return;
    }
    if (info_class == X_FileNetworkOpenInformation)
    {
        WriteNetworkOpenInfo(info, h);
    }
    else if (info_class == X_FileStandardInformation)
    {
        GuestMemory::Write64(info + 0x00, size);
        GuestMemory::Write64(info + 0x08, size);
        GuestMemory::Write32(info + 0x10, 1);
        base[info + 0x14] = 0;
        base[info + 0x15] = file->directory ? 1 : 0;
        GuestMemory::Write16(info + 0x16, 0);
    }
    else
    {
        GuestMemory::Write64(info, file->position);
    }
    SetIoStatus(io_status, X_STATUS_SUCCESS, needed);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtSetInformationFile(u32 handle, IO_STATUS_BLOCK* io_status, void* info, u32 length, u32 info_class)
// Only FilePositionInformation is supported (read-only disc).
PPC_FUNC(__imp__NtSetInformationFile)
{
    (void)base;
    IMPORT_ENTER(NtSetInformationFile);
    const uint32_t handle = ctx.r3.u32, io_status = ctx.r4.u32, info = ctx.r5.u32, length = ctx.r6.u32;
    const uint32_t info_class = ctx.r7.u32;
    auto file = LookupFile(handle);
    if (file == nullptr)
    {
        LOG_KERNEL(WARN, "NtSetInformationFile: invalid handle %08X (lr=%08X)", handle, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    if (info_class != X_FilePositionInformation)
    {
        LOG_KERNEL(WARN, "NtSetInformationFile %s: class %u not implemented (lr=%08X)", file->guest_path.c_str(),
                   info_class, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_INFO_CLASS;
        return;
    }
    if (length < 8)
    {
        ctx.r3.u64 = X_STATUS_INFO_LENGTH_MISMATCH;
        return;
    }
    file->position = Read64(info);
    SetIoStatus(io_status, X_STATUS_SUCCESS, 0);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

namespace
{
    constexpr uint32_t X_STATUS_NO_MORE_FILES = 0x80000006;
    constexpr uint32_t X_STATUS_NO_SUCH_FILE = 0xC000000F;
    constexpr uint32_t X_STATUS_BUFFER_OVERFLOW = 0x80000005;

    // Case-insensitive match with '*' and '?' (the patterns FindFirstFile-style callers use).
    bool WildcardMatch(const char* pattern, const char* name)
    {
        if (*pattern == '\0')
            return *name == '\0';
        if (*pattern == '*')
            return WildcardMatch(pattern + 1, name) || (*name != '\0' && WildcardMatch(pattern, name + 1));
        if (*name == '\0')
            return false;
        if (*pattern == '?' || tolower((unsigned char)*pattern) == tolower((unsigned char)*name))
            return WildcardMatch(pattern + 1, name + 1);
        return false;
    }
}

// NtQueryDirectoryFile(u32 handle, u32 event, u32 apc_routine, u32 apc_context, IO_STATUS_BLOCK* io_status,
//                      FILE_DIRECTORY_INFORMATION* info, u32 length, ANSI_STRING* file_name, [restart_scan])
// Boot log: handle in r3, io_status r7, info r8. Returns one entry per call; the pattern
// is taken from the first call on a handle. The 9th argument (restart_scan, on the stack)
// is not read yet.
// FILE_DIRECTORY_INFORMATION: be32 next_entry_offset, be32 file_index, be64 creation,
//   last_access, last_write, change, end_of_file, allocation_size, be32 attributes,
//   be32 file_name_length, char file_name[] (at 0x40, not terminated).
PPC_FUNC(__imp__NtQueryDirectoryFile)
{
    IMPORT_ENTER(NtQueryDirectoryFile);
    const uint32_t handle = ctx.r3.u32, io_status = ctx.r7.u32, info = ctx.r8.u32, length = ctx.r9.u32;
    const uint32_t name_ptr = ctx.r10.u32;
    auto file = LookupFile(handle);
    if (file == nullptr || !file->directory)
    {
        LOG_KERNEL(WARN, "NtQueryDirectoryFile: invalid handle %08X (lr=%08X)", handle, uint32_t(ctx.lr));
        SetIoStatus(io_status, X_STATUS_INVALID_HANDLE, 0);
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }

    if (!file->enumerated)
    {
        file->enumerated = true;
        std::string pattern = "*";
        if (name_ptr != 0)
        {
            const uint16_t len = Read16(name_ptr);
            const uint32_t buf = GuestMemory::Read32(name_ptr + 4);
            if (buf != 0 && len != 0)
                pattern.assign(reinterpret_cast<const char*>(base + buf), len);
        }
        for (HostFile::DirectoryEntry& e : HostFile::List(file->host_path))
            if (WildcardMatch(pattern.c_str(), e.name.c_str()))
                file->entries.push_back(std::move(e));
        LOG_KERNEL(INFO, "NtQueryDirectoryFile \"%s\" pattern \"%s\": %zu entries (lr=%08X)", file->guest_path.c_str(),
                   pattern.c_str(), file->entries.size(), uint32_t(ctx.lr));
        if (file->entries.empty())
        {
            SetIoStatus(io_status, X_STATUS_NO_SUCH_FILE, 0);
            ctx.r3.u64 = X_STATUS_NO_SUCH_FILE;
            return;
        }
    }

    if (file->next_entry >= file->entries.size())
    {
        SetIoStatus(io_status, X_STATUS_NO_MORE_FILES, 0);
        ctx.r3.u64 = X_STATUS_NO_MORE_FILES;
        return;
    }

    const HostFile::DirectoryEntry& entry = file->entries[file->next_entry];
    const std::string& name = entry.name;
    const uint32_t needed = 0x40 + uint32_t(name.size());
    if (length < needed)
    {
        SetIoStatus(io_status, X_STATUS_BUFFER_OVERFLOW, 0);
        ctx.r3.u64 = X_STATUS_BUFFER_OVERFLOW;
        return;
    }
    file->next_entry++;
    const HostFile::Info& fd = entry.info;
    GuestMemory::Write32(info + 0x00, 0); // single entry
    GuestMemory::Write32(info + 0x04, 0);
    GuestMemory::Write64(info + 0x08, fd.creation);
    GuestMemory::Write64(info + 0x10, fd.last_access);
    GuestMemory::Write64(info + 0x18, fd.last_write);
    GuestMemory::Write64(info + 0x20, fd.last_write);
    GuestMemory::Write64(info + 0x28, fd.size);
    GuestMemory::Write64(info + 0x30, fd.size);
    GuestMemory::Write32(info + 0x38, fd.attributes);
    GuestMemory::Write32(info + 0x3C, uint32_t(name.size()));
    memcpy(base + info + 0x40, name.data(), name.size());
    SetIoStatus(io_status, X_STATUS_SUCCESS, needed);
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// NtClose(u32 handle): files here, kernel objects in kernel_objects.cpp.
PPC_FUNC(__imp__NtClose)
{
    (void)base;
    IMPORT_ENTER(NtClose);
    const uint32_t handle = ctx.r3.u32;
    std::shared_ptr<OpenFileState> file;
    {
        std::lock_guard lock(g_files_mutex);
        auto it = g_files.find(handle);
        if (it != g_files.end())
        {
            file = it->second;
            g_files.erase(it);
        }
    }
    if (file != nullptr)
    {
        LOG_KERNEL(TRACE, "NtClose %08X (%s)", handle, file->guest_path.c_str());
    }
    else if (Xam::CloseHandle(handle))
    {
        LOG_KERNEL(TRACE, "NtClose %08X (xam enumerator)", handle);
    }
    else if (!Kernel::CloseObjectHandle(handle))
    {
        LOG_KERNEL(WARN, "NtClose %08X: invalid handle (lr=%08X)", handle, uint32_t(ctx.lr));
        ctx.r3.u64 = X_STATUS_INVALID_HANDLE;
        return;
    }
    ctx.r3.u64 = X_STATUS_SUCCESS;
}

// DbgPrint(const char* format, ...): log the format string and the first register args.
PPC_FUNC(__imp__DbgPrint)
{
    (void)base;
    IMPORT_ENTER(DbgPrint);
    std::string fmt = GuestCString(ctx.r3.u32);
    while (!fmt.empty() && (fmt.back() == '\n' || fmt.back() == '\r'))
        fmt.pop_back();
    LOG_KERNEL(INFO, "DbgPrint: \"%s\" args r4=%08X r5=%08X r6=%08X r7=%08X (lr=%08X)", fmt.c_str(), ctx.r4.u32,
               ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, uint32_t(ctx.lr));
    ctx.r3.u64 = 0;
}
