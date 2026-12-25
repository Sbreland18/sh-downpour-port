// xam content (saved games) and storage devices, redirected to a portable save directory with
// rolling backups (CLAUDE.md §5.2, Phase 3). Semantics follow Xenia (xam_content.cc,
// xam_content_device.cc, content_manager.cc, xam_enum.cc, xam_ui.cc):
//
// Devices: one storage device, the hard disk, id 1 (type 1, 20 GiB, 3 GiB free, as Xenia's
// dummy HDD). XamShowDeviceSelectorUI selects it without showing anything. Xenia also lists a
// read-only optical device (id 2); it is listed here too, with no content.
//
// Content packages live in <save dir>\content\<title id>\<content type>\<file name>\ (Xenia's
// layout under its content root). Beside each package directory:
//   <file name>.xcontent      the XCONTENT_DATA the title created it with (display name)
//   <file name>.thumbnail.png XamContentSetThumbnail data
// XamContentCreate(Ex) mounts the package as "<root>:\" in the VFS until XamContentClose.
// When a package was changed while open (newer or different files), it is copied to
// <save dir>\backups\<content type>\<file name>\<timestamp>\ at close; the newest
// kBackupsKept copies are kept. XamContentDelete backs the package up before removing it.
//
// XCONTENT_DATA (0x134 bytes, big-endian): +0x0 device id, +0x4 content type, +0x8 display
// name (128 UTF-16 BE chars), +0x108 file name (42 chars, not always terminated), +0x132 pad.
// X_CONTENT_DEVICE_DATA (0x50): +0x0 device id, +0x4 type, +0x8 total bytes (u64), +0x10
// free bytes (u64), +0x18 name (28 UTF-16 BE chars).

#include "guest_memory.h"
#include "imports.h"
#include "kernel_objects.h"
#include "log.h"
#include "vfs.h"
#include "xam_common.h"

#include <ppc_context.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    constexpr uint32_t kContentDataSize = 0x134;
    constexpr uint32_t kDeviceDataSize = 0x50;
    constexpr uint32_t kFileNameOffset = 0x108, kFileNameLength = 42;
    constexpr uint32_t kHddDeviceId = 1, kOddDeviceId = 2;
    constexpr uint32_t kBackupsKept = 5;

    struct Device
    {
        uint32_t id, type;
        uint64_t total_bytes, free_bytes;
        const char16_t* name;
    };
    // Xenia xam_content_device.cc dummy devices.
    const Device kDevices[] = {
        {kHddDeviceId, 1, 20ull << 30, 3ull << 30, u"Dummy HDD"},
        {kOddDeviceId, 4, 7ull << 30, 0, u"Dummy ODD"},
    };

    const Device* FindDevice(uint32_t id)
    {
        for (const Device& d : kDevices)
            if (d.id == id)
                return &d;
        return nullptr;
    }

    // ---- enumerators ----
    struct Enumerator
    {
        uint32_t item_size = 0, items_per_enumerate = 0, current = 0;
        std::vector<uint8_t> items;
        Xam::EnumeratorWriter writer; // if set, writes the items instead of copying `items`
    };
    std::mutex g_enum_mutex;
    std::map<uint32_t, std::shared_ptr<Enumerator>> g_enumerators;
    uint32_t g_next_enum_handle = 0xFA000004;

    std::shared_ptr<Enumerator> FindEnumerator(uint32_t handle)
    {
        std::lock_guard lock(g_enum_mutex);
        auto it = g_enumerators.find(handle);
        return it == g_enumerators.end() ? nullptr : it->second;
    }

    // ---- content ----
    struct OpenPackage
    {
        fs::path path;
        std::string file_name;
        uint32_t content_type = 0;
        std::map<std::string, fs::file_time_type> files_at_open;
    };
    std::mutex g_content_mutex;
    std::map<std::string, OpenPackage> g_open; // lower-case root name -> package

    std::string Lower(std::string s)
    {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    }

    std::string ReadGuestString(uint32_t addr, uint32_t max)
    {
        std::string s;
        for (uint32_t i = 0; i < max; ++i)
        {
            const char c = static_cast<char>(GuestMemory::Base()[addr + i]);
            if (c == 0)
                break;
            s.push_back(c);
        }
        return s;
    }

    fs::path TypeRoot(const char* area, uint32_t content_type)
    {
        char type_dir[16], title_dir[16];
        snprintf(type_dir, sizeof(type_dir), "%08X", content_type);
        snprintf(title_dir, sizeof(title_dir), "%08X", GuestMemory::TitleId());
        if (strcmp(area, "content") == 0)
            return Vfs::SaveDirectory() / "content" / title_dir / type_dir;
        return Vfs::SaveDirectory() / area / title_dir / type_dir;
    }

    // XCONTENT_DATA at `data` -> content type and a file name that is safe as one host path
    // component (false, logged, otherwise).
    bool ReadContentData(uint32_t data, uint32_t& content_type, std::string& file_name)
    {
        content_type = GuestMemory::Read32(data + 0x4);
        file_name = ReadGuestString(data + kFileNameOffset, kFileNameLength);
        const bool safe = !file_name.empty() && file_name != "." && file_name != ".." &&
                          file_name.find_first_of("\\/:*?\"<>|") == std::string::npos;
        if (!safe)
            LOG_KERNEL(WARN, "xam content: unusable file name \"%s\" (type %08X)", file_name.c_str(), content_type);
        return safe;
    }

    std::map<std::string, fs::file_time_type> Snapshot(const fs::path& dir)
    {
        std::map<std::string, fs::file_time_type> files;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec))
                files[it->path().lexically_relative(dir).string()] = it->last_write_time(ec);
        return files;
    }

    // Whether folders `a` and `b` hold the same files with the same bytes.
    bool SameTree(const fs::path& a, const fs::path& b)
    {
        std::error_code ec;
        std::vector<fs::path> files;
        size_t count_b = 0;
        for (auto it = fs::recursive_directory_iterator(a, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec))
                files.push_back(it->path().lexically_relative(a));
        if (ec)
            return false;
        for (auto it = fs::recursive_directory_iterator(b, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec))
                count_b++;
        if (ec || count_b != files.size())
            return false;
        for (const fs::path& rel : files)
        {
            std::ifstream fa(a / rel, std::ios::binary), fb(b / rel, std::ios::binary);
            if (!fa || !fb)
                return false;
            if (!std::equal(std::istreambuf_iterator<char>(fa), std::istreambuf_iterator<char>(), std::istreambuf_iterator<char>(fb),
                            std::istreambuf_iterator<char>()))
                return false;
        }
        return true;
    }

    // Copy `package` to backups\<type>\<name>\<timestamp>\ and keep the newest kBackupsKept. A
    // package the same as the newest backup is not copied again (round 35: every save backed
    // up twice, when the file was replaced and when it was closed, so the five kept copies
    // held about two different saves).
    void Backup(const fs::path& package, uint32_t content_type, const std::string& file_name, const char* why)
    {
        std::error_code ec;
        const fs::path root = TypeRoot("backups", content_type) / file_name;
        {
            std::vector<fs::path> existing;
            for (auto& e : fs::directory_iterator(root, ec))
                if (e.is_directory())
                    existing.push_back(e.path());
            if (!existing.empty() && SameTree(package, *std::max_element(existing.begin(), existing.end())))
            {
                LOG_KERNEL(INFO, "xam content: %s not backed up (%s): the same as its newest backup", file_name.c_str(), why);
                return;
            }
            ec.clear();
        }
        const auto now = std::chrono::system_clock::now();
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
        localtime_s(&tm, &t);
        char stamp[32];
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
        snprintf(stamp, sizeof(stamp), "%04d%02d%02d-%02d%02d%02d-%03d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                 tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms));
        const fs::path target = root / stamp;
        fs::create_directories(target, ec);
        fs::copy(package, target, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec)
        {
            LOG_KERNEL(WARN, "xam content: backup of %s failed: %s", package.string().c_str(), ec.message().c_str());
            return;
        }
        std::vector<fs::path> backups;
        for (auto& e : fs::directory_iterator(root, ec))
            if (e.is_directory())
                backups.push_back(e.path());
        std::sort(backups.begin(), backups.end()); // timestamps sort chronologically
        while (backups.size() > kBackupsKept)
        {
            fs::remove_all(backups.front(), ec);
            backups.erase(backups.begin());
        }
        LOG_KERNEL(INFO, "xam content: %s backed up (%s) to %s", file_name.c_str(), why, target.string().c_str());
    }

    void WriteUtf16(uint32_t addr, const std::u16string& s, uint32_t capacity)
    {
        for (uint32_t i = 0; i < capacity; ++i)
            GuestMemory::Write16(addr + i * 2, i < s.size() ? static_cast<uint16_t>(s[i]) : 0);
    }

    std::vector<uint8_t> MakeContentData(const fs::path& type_root, uint32_t device_id, uint32_t content_type,
                                         const std::string& file_name)
    {
        std::vector<uint8_t> item(kContentDataSize, 0);
        std::ifstream f(type_root / (file_name + ".xcontent"), std::ios::binary);
        if (f.read(reinterpret_cast<char*>(item.data()), kContentDataSize))
            return item; // as the title created it
        // No header (package copied in by hand): display name = file name, as Xenia does.
        auto put32 = [&](uint32_t off, uint32_t v) {
            item[off] = uint8_t(v >> 24), item[off + 1] = uint8_t(v >> 16), item[off + 2] = uint8_t(v >> 8), item[off + 3] = uint8_t(v);
        };
        put32(0x0, device_id);
        put32(0x4, content_type);
        for (size_t i = 0; i < file_name.size() && i < 127; ++i)
            item[0x8 + i * 2 + 1] = static_cast<uint8_t>(file_name[i]);
        memcpy(&item[kFileNameOffset], file_name.data(), std::min<size_t>(file_name.size(), kFileNameLength));
        return item;
    }

    // Xenia xeXamContentCreate. Returns the X_RESULT; *disposition 1 created, 2 opened.
    uint32_t ContentCreate(uint32_t user, uint32_t root_ptr, uint32_t data, uint32_t flags, uint32_t& disposition)
    {
        disposition = 0;
        const std::string root = ReadGuestString(root_ptr, 64);
        uint32_t content_type = 0;
        std::string file_name;
        if (root.empty() || !ReadContentData(data, content_type, file_name))
            return Xam::X_ERROR_INVALID_PARAMETER;
        const fs::path type_root = TypeRoot("content", content_type);
        const fs::path package = type_root / file_name;
        std::error_code ec;
        const bool exists = fs::is_directory(package, ec);
        bool create = false;
        switch (flags & 0xF)
        {
        case 1: // CREATE_NEW
            if (exists)
                return Xam::X_ERROR_ALREADY_EXISTS;
            create = true;
            break;
        case 2: // CREATE_ALWAYS
            if (exists)
            {
                Backup(package, content_type, file_name, "replaced");
                fs::remove_all(package, ec);
            }
            create = true;
            break;
        case 3: // OPEN_EXISTING
            if (!exists)
                return Xam::X_ERROR_PATH_NOT_FOUND;
            break;
        case 4: // OPEN_ALWAYS
            create = !exists;
            break;
        case 5: // TRUNCATE_EXISTING
            if (!exists)
                return Xam::X_ERROR_PATH_NOT_FOUND;
            Backup(package, content_type, file_name, "truncated");
            fs::remove_all(package, ec);
            create = true;
            break;
        default:
            LOG_KERNEL(WARN, "xam content: unknown create flags %08X for %s", flags, file_name.c_str());
            return Xam::X_ERROR_INVALID_PARAMETER;
        }
        std::lock_guard lock(g_content_mutex);
        if (g_open.count(Lower(root)) != 0)
            return Xam::X_ERROR_ALREADY_EXISTS;
        if (create)
        {
            fs::create_directories(package, ec);
            if (ec)
                return Xam::X_ERROR_ACCESS_DENIED;
            std::vector<uint8_t> header(kContentDataSize);
            memcpy(header.data(), GuestMemory::Base() + data, kContentDataSize);
            std::ofstream(type_root / (file_name + ".xcontent"), std::ios::binary)
                .write(reinterpret_cast<const char*>(header.data()), kContentDataSize);
        }
        if (!Vfs::MountContent(root, package))
            return Xam::X_ERROR_ALREADY_EXISTS;
        g_open[Lower(root)] = OpenPackage{package, file_name, content_type, Snapshot(package)};
        disposition = create ? 1 : 2;
        LOG_KERNEL(INFO, "xam content: %s %s:\\ (user %u, type %08X, \"%s\") -> %s", create ? "created" : "opened", root.c_str(),
                   user, content_type, file_name.c_str(), package.string().c_str());
        return Xam::X_ERROR_SUCCESS;
    }

    void CreateCommon(PPCContext& ctx, uint32_t overlapped)
    {
        const uint32_t disposition_ptr = ctx.r7.u32, license_ptr = ctx.r8.u32;
        uint32_t disposition = 0;
        const uint32_t result = ContentCreate(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, disposition);
        if (disposition_ptr != 0)
            GuestMemory::Write32(disposition_ptr, disposition);
        if (result == Xam::X_ERROR_SUCCESS && license_ptr != 0)
            GuestMemory::Write32(license_ptr, 0);
        if (result != Xam::X_ERROR_SUCCESS)
        {
            uint32_t content_type = 0;
            std::string file_name;
            if (!ReadContentData(ctx.r5.u32, content_type, file_name))
                file_name.clear();
            LOG_KERNEL(INFO, "xam content: create %s:\\ (type %08X, \"%s\") flags %08X -> error %u (lr=%08X)",
                       ReadGuestString(ctx.r4.u32, 64).c_str(), content_type, file_name.c_str(), ctx.r6.u32, result,
                       uint32_t(ctx.lr));
        }
        if (overlapped != 0)
        {
            Xam::CompleteOverlapped(overlapped, result, Xam::HresultFromWin32(result), disposition);
            ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
            return;
        }
        ctx.r3.u64 = result;
    }

    void Finish(PPCContext& ctx, uint32_t overlapped, uint32_t result)
    {
        if (overlapped != 0)
        {
            Xam::CompleteOverlappedImmediate(overlapped, result);
            ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
            return;
        }
        ctx.r3.u64 = result;
    }
}

namespace Xam
{
    uint32_t StackArg(const PPCContext& ctx, uint32_t index)
    {
        return GuestMemory::Read32(ctx.r1.u32 + 0x54 + (index - 8) * 8);
    }

    void CompleteOverlapped(uint32_t overlapped, uint32_t result, uint32_t extended_error, uint32_t length)
    {
        GuestMemory::Write32(overlapped + 0x0, result);
        GuestMemory::Write32(overlapped + 0x18, extended_error);
        GuestMemory::Write32(overlapped + 0x4, length);
        if (const uint32_t event = GuestMemory::Read32(overlapped + 0xC); event != 0 && !Kernel::SetEventHandle(event))
            LOG_KERNEL(WARN, "XOVERLAPPED %08X: event %08X is not an event", overlapped, event);
        // The completion routine, as Xenia's KernelState::CompleteOverlappedEx: an APC
        // routine(result, length, overlapped) on the thread that started the operation (Xenia
        // finds it through the handle it stores at +0x14; every completion here runs on that
        // thread), delivered at its next alertable wait. Big Bumpin's CharacterTool passes one
        // (0x820908A0).
        if (const uint32_t routine = GuestMemory::Read32(overlapped + 0x10); routine != 0)
        {
            if (!Kernel::QueueApcToCurrentThread(routine, result, length, overlapped))
                LOG_KERNEL(WARN, "XOVERLAPPED %08X: completion routine %08X dropped (not on a guest thread)", overlapped, routine);
        }
    }

    void CompleteOverlappedImmediate(uint32_t overlapped, uint32_t result)
    {
        CompleteOverlapped(overlapped, result, result, result == 0 ? 0 : 0xFFFFFFFF);
    }

    uint32_t CreateEnumerator(uint32_t item_size, uint32_t items_per_enumerate, std::vector<uint8_t> items,
                              EnumeratorWriter writer)
    {
        auto e = std::make_shared<Enumerator>();
        e->item_size = item_size;
        e->items_per_enumerate = items_per_enumerate;
        e->items = std::move(items);
        e->writer = std::move(writer);
        std::lock_guard lock(g_enum_mutex);
        const uint32_t handle = g_next_enum_handle;
        g_next_enum_handle += 4;
        g_enumerators[handle] = std::move(e);
        return handle;
    }

    bool CloseHandle(uint32_t handle)
    {
        std::lock_guard lock(g_enum_mutex);
        return g_enumerators.erase(handle) != 0;
    }
}

// XamEnumerate(handle, flags, buffer, buffer_length, u32* items_returned, overlapped)
PPC_FUNC(__imp__XamEnumerate)
{
    IMPORT_ENTER(XamEnumerate);
    const uint32_t handle = ctx.r3.u32, buffer = ctx.r5.u32, items_returned = ctx.r7.u32, overlapped = ctx.r8.u32;
    auto e = FindEnumerator(handle);
    if (e == nullptr)
    {
        static std::atomic<uint32_t> logged{0};
        if (logged.fetch_add(1) < 4)
            LOG_KERNEL(WARN, "XamEnumerate(%08X): not an enumerator handle (lr=%08X)", handle, uint32_t(ctx.lr));
        ctx.r3.u64 = Xam::X_ERROR_INVALID_HANDLE;
        return;
    }
    uint32_t result = Xam::X_ERROR_INVALID_PARAMETER, count = 0;
    if (buffer != 0)
    {
        std::lock_guard lock(g_enum_mutex);
        const uint32_t total = static_cast<uint32_t>(e->items.size() / e->item_size);
        count = std::min(total - e->current, e->items_per_enumerate);
        if (count == 0)
            result = Xam::X_ERROR_NO_MORE_FILES;
        else
        {
            if (e->writer)
                e->writer(buffer, e->current, count);
            else
                memcpy(base + buffer, e->items.data() + size_t(e->current) * e->item_size, size_t(count) * e->item_size);
            e->current += count;
            result = Xam::X_ERROR_SUCCESS;
        }
    }
    if (overlapped != 0)
    {
        Xam::CompleteOverlapped(overlapped, result, Xam::HresultFromWin32(result), count);
        ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
        return;
    }
    if (items_returned != 0)
        GuestMemory::Write32(items_returned, result == Xam::X_ERROR_SUCCESS ? count : 0);
    ctx.r3.u64 = result;
}

// XamContentGetDeviceName(device_id, wchar* buffer, capacity) -> X_RESULT
PPC_FUNC(__imp__XamContentGetDeviceName)
{
    (void)base;
    IMPORT_ENTER(XamContentGetDeviceName);
    const Device* d = FindDevice(ctx.r3.u32);
    if (d == nullptr)
    {
        ctx.r3.u64 = Xam::X_ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    const std::u16string name = d->name;
    if (ctx.r5.u32 < name.size() + 1)
    {
        ctx.r3.u64 = Xam::X_ERROR_INSUFFICIENT_BUFFER;
        return;
    }
    WriteUtf16(ctx.r4.u32, name, static_cast<uint32_t>(name.size() + 1));
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamContentGetDeviceState(device_id, overlapped) -> X_RESULT
PPC_FUNC(__imp__XamContentGetDeviceState)
{
    (void)base;
    IMPORT_ENTER(XamContentGetDeviceState);
    const bool known = FindDevice(ctx.r3.u32) != nullptr;
    const uint32_t overlapped = ctx.r4.u32;
    if (overlapped != 0)
    {
        if (known)
            Xam::CompleteOverlappedImmediate(overlapped, Xam::X_ERROR_SUCCESS);
        else
            Xam::CompleteOverlapped(overlapped, Xam::X_ERROR_FUNCTION_FAILED, Xam::X_ERROR_DEVICE_NOT_CONNECTED, 0);
        ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
        return;
    }
    ctx.r3.u64 = known ? Xam::X_ERROR_SUCCESS : Xam::X_ERROR_DEVICE_NOT_CONNECTED;
}

// XamContentGetDeviceData(device_id, X_CONTENT_DEVICE_DATA*) -> X_RESULT
PPC_FUNC(__imp__XamContentGetDeviceData)
{
    IMPORT_ENTER(XamContentGetDeviceData);
    const Device* d = FindDevice(ctx.r3.u32);
    const uint32_t out = ctx.r4.u32;
    if (d == nullptr || out == 0)
    {
        ctx.r3.u64 = Xam::X_ERROR_DEVICE_NOT_CONNECTED;
        return;
    }
    memset(base + out, 0, kDeviceDataSize);
    GuestMemory::Write32(out + 0x0, d->id);
    GuestMemory::Write32(out + 0x4, d->type);
    GuestMemory::Write64(out + 0x8, d->total_bytes);
    GuestMemory::Write64(out + 0x10, d->free_bytes);
    WriteUtf16(out + 0x18, d->name, 28);
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamContentCreateDeviceEnumerator(content_type, content_flags, max_count, u32* buffer_size, u32* handle)
PPC_FUNC(__imp__XamContentCreateDeviceEnumerator)
{
    (void)base;
    IMPORT_ENTER(XamContentCreateDeviceEnumerator);
    const uint32_t max_count = ctx.r5.u32, size_ptr = ctx.r6.u32, handle_ptr = ctx.r7.u32;
    if (size_ptr != 0)
        GuestMemory::Write32(size_ptr, kDeviceDataSize * max_count);
    std::vector<uint8_t> items;
    for (const Device& d : kDevices)
    {
        std::vector<uint8_t> item(kDeviceDataSize, 0);
        auto put = [&](uint32_t off, uint64_t v, int bytes) {
            for (int i = 0; i < bytes; ++i)
                item[off + i] = uint8_t(v >> (8 * (bytes - 1 - i)));
        };
        put(0x0, d.id, 4), put(0x4, d.type, 4), put(0x8, d.total_bytes, 8), put(0x10, d.free_bytes, 8);
        const std::u16string name = d.name;
        for (size_t i = 0; i < name.size() && i < 27; ++i)
            put(0x18 + uint32_t(i) * 2, name[i], 2);
        items.insert(items.end(), item.begin(), item.end());
    }
    const uint32_t handle = Xam::CreateEnumerator(kDeviceDataSize, max_count, std::move(items));
    if (handle_ptr != 0)
        GuestMemory::Write32(handle_ptr, handle);
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamShowDeviceSelectorUI(user, content_type, content_flags, u64 total_requested, u32* device_id, overlapped)
PPC_FUNC(__imp__XamShowDeviceSelectorUI)
{
    (void)base;
    IMPORT_ENTER(XamShowDeviceSelectorUI);
    const uint32_t device_ptr = ctx.r7.u32, overlapped = ctx.r8.u32;
    // As Xenia: the hard disk is chosen without asking (there is only one writable device).
    if (device_ptr != 0)
        GuestMemory::Write32(device_ptr, kHddDeviceId);
    LOG_KERNEL(INFO, "XamShowDeviceSelectorUI(user %u, type %08X): hard disk (id %u) selected (lr=%08X)", ctx.r3.u32, ctx.r4.u32,
               kHddDeviceId, uint32_t(ctx.lr));
    if (overlapped != 0)
    {
        Xam::CompleteOverlapped(overlapped, Xam::X_ERROR_SUCCESS, Xam::X_ERROR_SUCCESS, 0);
        ctx.r3.u64 = Xam::X_ERROR_IO_PENDING;
        return;
    }
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamContentCreateEnumerator(user, device_id, content_type, content_flags, items_per_enumerate,
//                            u32* buffer_size, u32* handle)
PPC_FUNC(__imp__XamContentCreateEnumerator)
{
    (void)base;
    IMPORT_ENTER(XamContentCreateEnumerator);
    const uint32_t device_id = ctx.r4.u32, content_type = ctx.r5.u32, per_enum = ctx.r7.u32;
    const uint32_t size_ptr = ctx.r8.u32, handle_ptr = ctx.r9.u32;
    if ((device_id != 0 && FindDevice(device_id) == nullptr) || handle_ptr == 0)
    {
        if (size_ptr != 0)
            GuestMemory::Write32(size_ptr, 0);
        ctx.r3.u64 = Xam::X_E_INVALIDARG;
        return;
    }
    if (size_ptr != 0)
        GuestMemory::Write32(size_ptr, kContentDataSize * per_enum);
    std::vector<uint8_t> items;
    uint32_t found = 0;
    if (device_id == 0 || device_id == kHddDeviceId)
    {
        const fs::path type_root = TypeRoot("content", content_type);
        std::error_code ec;
        for (auto& e : fs::directory_iterator(type_root, ec))
        {
            if (!e.is_directory())
                continue;
            const auto item = MakeContentData(type_root, kHddDeviceId, content_type, e.path().filename().string());
            items.insert(items.end(), item.begin(), item.end());
            ++found;
        }
    }
    const uint32_t handle = Xam::CreateEnumerator(kContentDataSize, per_enum, std::move(items));
    GuestMemory::Write32(handle_ptr, handle);
    LOG_KERNEL(INFO, "XamContentCreateEnumerator(device %u, type %08X): %u packages -> handle %08X (lr=%08X)", device_id, content_type,
               found, handle, uint32_t(ctx.lr));
    ctx.r3.u64 = Xam::X_ERROR_SUCCESS;
}

// XamContentCreate(user, root_name, XCONTENT_DATA*, flags, u32* disposition, u32* license_mask, overlapped)
PPC_FUNC(__imp__XamContentCreate)
{
    (void)base;
    IMPORT_ENTER(XamContentCreate);
    CreateCommon(ctx, ctx.r9.u32);
}

// XamContentCreateEx(user, root_name, XCONTENT_DATA*, flags, u32* disposition, u32* license_mask,
//                    cache_size, content_size, overlapped (stack))
PPC_FUNC(__imp__XamContentCreateEx)
{
    (void)base;
    IMPORT_ENTER(XamContentCreateEx);
    CreateCommon(ctx, Xam::StackArg(ctx, 8));
}

// XamContentClose(root_name, overlapped)
PPC_FUNC(__imp__XamContentClose)
{
    (void)base;
    IMPORT_ENTER(XamContentClose);
    const std::string root = ReadGuestString(ctx.r3.u32, 64);
    uint32_t result = Xam::X_ERROR_FILE_NOT_FOUND;
    {
        std::lock_guard lock(g_content_mutex);
        auto it = g_open.find(Lower(root));
        if (it != g_open.end())
        {
            Vfs::UnmountContent(root);
            if (Snapshot(it->second.path) != it->second.files_at_open)
                Backup(it->second.path, it->second.content_type, it->second.file_name, "saved");
            LOG_KERNEL(INFO, "xam content: closed %s:\\ (%s)", root.c_str(), it->second.file_name.c_str());
            g_open.erase(it);
            result = Xam::X_ERROR_SUCCESS;
        }
    }
    Finish(ctx, ctx.r4.u32, result);
}

// XamContentFlush(root_name, overlapped): writes reach the host file system directly.
PPC_FUNC(__imp__XamContentFlush)
{
    (void)base;
    IMPORT_ENTER(XamContentFlush);
    Finish(ctx, ctx.r4.u32, Xam::X_ERROR_SUCCESS);
}

// XamContentDelete(user, XCONTENT_DATA*, overlapped)
PPC_FUNC(__imp__XamContentDelete)
{
    (void)base;
    IMPORT_ENTER(XamContentDelete);
    uint32_t content_type = 0;
    std::string file_name;
    uint32_t result = Xam::X_ERROR_FILE_NOT_FOUND;
    if (ctx.r4.u32 != 0 && ReadContentData(ctx.r4.u32, content_type, file_name))
    {
        const fs::path type_root = TypeRoot("content", content_type);
        const fs::path package = type_root / file_name;
        std::lock_guard lock(g_content_mutex);
        bool open = false;
        for (auto& [root, p] : g_open)
            open = open || p.path == package;
        std::error_code ec;
        if (open)
            result = Xam::X_ERROR_ACCESS_DENIED;
        else if (fs::is_directory(package, ec))
        {
            Backup(package, content_type, file_name, "deleted");
            fs::remove_all(package, ec);
            fs::remove(type_root / (file_name + ".xcontent"), ec);
            fs::remove(type_root / (file_name + ".thumbnail.png"), ec);
            result = Xam::X_ERROR_SUCCESS;
            LOG_KERNEL(INFO, "xam content: deleted %s (type %08X)", file_name.c_str(), content_type);
        }
    }
    Finish(ctx, ctx.r5.u32, result);
}

// XamContentGetCreator(user, XCONTENT_DATA*, u32* is_creator, u64* creator_xuid, overlapped)
PPC_FUNC(__imp__XamContentGetCreator)
{
    (void)base;
    IMPORT_ENTER(XamContentGetCreator);
    uint32_t content_type = 0;
    std::string file_name;
    uint32_t result = Xam::X_ERROR_PATH_NOT_FOUND;
    std::error_code ec;
    if (ctx.r4.u32 != 0 && ReadContentData(ctx.r4.u32, content_type, file_name) &&
        fs::is_directory(TypeRoot("content", content_type) / file_name, ec))
    {
        // As Xenia: the signed-in profile created every saved game (content type 1).
        const bool creator = content_type == 1;
        if (ctx.r5.u32 != 0)
            GuestMemory::Write32(ctx.r5.u32, creator ? 1 : 0);
        if (ctx.r6.u32 != 0)
            GuestMemory::Write64(ctx.r6.u32, creator ? 0xB13EBABEBABEBABEull : 0);
        result = Xam::X_ERROR_SUCCESS;
    }
    Finish(ctx, ctx.r7.u32, result);
}

// XamContentGetThumbnail(user, XCONTENT_DATA*, buffer, u32* buffer_size, overlapped)
PPC_FUNC(__imp__XamContentGetThumbnail)
{
    IMPORT_ENTER(XamContentGetThumbnail);
    uint32_t content_type = 0;
    std::string file_name;
    uint32_t result = Xam::X_ERROR_FILE_NOT_FOUND;
    std::vector<char> png;
    if (ctx.r4.u32 != 0 && ReadContentData(ctx.r4.u32, content_type, file_name))
    {
        std::ifstream f(TypeRoot("content", content_type) / (file_name + ".thumbnail.png"), std::ios::binary);
        if (f)
        {
            png.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
            result = Xam::X_ERROR_SUCCESS;
        }
    }
    const uint32_t buffer = ctx.r5.u32, size_ptr = ctx.r6.u32;
    const uint32_t capacity = size_ptr != 0 ? GuestMemory::Read32(size_ptr) : 0;
    if (size_ptr != 0)
        GuestMemory::Write32(size_ptr, static_cast<uint32_t>(png.size()));
    if (result == Xam::X_ERROR_SUCCESS && buffer != 0)
    {
        if (capacity < png.size())
            result = Xam::X_ERROR_INSUFFICIENT_BUFFER;
        else
            memcpy(base + buffer, png.data(), png.size());
    }
    Finish(ctx, ctx.r7.u32, result);
}

// XamContentSetThumbnail(user, XCONTENT_DATA*, buffer, buffer_size, overlapped)
PPC_FUNC(__imp__XamContentSetThumbnail)
{
    IMPORT_ENTER(XamContentSetThumbnail);
    uint32_t content_type = 0;
    std::string file_name;
    uint32_t result = Xam::X_ERROR_FILE_NOT_FOUND;
    std::error_code ec;
    if (ctx.r4.u32 != 0 && ReadContentData(ctx.r4.u32, content_type, file_name))
    {
        const fs::path type_root = TypeRoot("content", content_type);
        if (fs::is_directory(type_root / file_name, ec) && ctx.r5.u32 != 0)
        {
            std::ofstream(type_root / (file_name + ".thumbnail.png"), std::ios::binary)
                .write(reinterpret_cast<const char*>(base + ctx.r5.u32), ctx.r6.u32);
            result = Xam::X_ERROR_SUCCESS;
        }
    }
    Finish(ctx, ctx.r7.u32, result);
}

// XamContentGetLicenseMask(u32* mask, overlapped): no licenses (Xenia's default, 0).
PPC_FUNC(__imp__XamContentGetLicenseMask)
{
    (void)base;
    IMPORT_ENTER(XamContentGetLicenseMask);
    if (ctx.r3.u32 != 0)
        GuestMemory::Write32(ctx.r3.u32, 0);
    Finish(ctx, ctx.r4.u32, Xam::X_ERROR_SUCCESS);
}
