#pragma once
// Minimal virtual file system (CLAUDE.md §5.2): maps Xbox 360 device paths to host
// directories.
//   d:\Save\...                              -> <save dir>\...   (writable)
//   d:\..., game:\..., \Device\Cdrom0\...    -> <game dir>\...   (read-only disc)
// The save directory lives outside the repository (default %LOCALAPPDATA%\DOWNPOURRecomp\save)
// so nothing the game writes can end up next to the extracted disc or in git.
// Lookup ignores case: the Windows file system does; on other hosts (Linux, the Steam Deck) each
// path component takes the spelling of an existing entry that matches it ignoring ASCII case
// (vfs.cpp Join). Guest separators ('\\' or '/') are split per component. Unknown devices are refused.

#include <cstdint>
#include <filesystem>
#include <string>

namespace Vfs
{
    // Directory that holds the extracted disc (default.xex, *.Arch00, ...).
    void SetGameDirectory(const std::filesystem::path& dir);
    // Writable directory for d:\Save (created on demand).
    // Loose-file mods (CLAUDE.md /mods/): a file at <mods dir>\<path> replaces the disc file
    // <path> (d:\, game:\ and \Device\Cdrom0\ paths) when the title opens it. A file inside the
    // title's archives is replaced the same way, by <mods dir>\<path as the title asks for it>, e.g.
    // mods\LANGUAGES\ENGLISH.BIN (patches/downpour/mods_archive.cpp). Directory listings still show the
    // disc. Empty path: no mods.
    void SetModsDirectory(const std::filesystem::path& dir);
    // True if the mods directory has a regular file at `relative` ('/' or '' separators).
    bool HasModFile(const std::string& relative);
    // The mods directory (empty: no mods). Set before the title starts.
    std::filesystem::path ModsDirectory();
    void SetSaveDirectory(const std::filesystem::path& dir);
    // %LOCALAPPDATA%\DOWNPOURRecomp\save (or .\save if LOCALAPPDATA is not set).
    std::filesystem::path DefaultSaveDirectory();
    // The save directory in use (the default once anything asked for it), created on demand.
    std::filesystem::path SaveDirectory();

    // Content packages (xam content, kernel_xam_content.cpp): "root:\..." -> host directory,
    // writable. `root` is the name without the colon, case-insensitive. False if `root` is
    // already mounted.
    bool MountContent(const std::string& root, const std::filesystem::path& host);
    bool UnmountContent(const std::string& root);

    // Translate a guest path to a host path. Returns false (and logs) for devices that are
    // not mapped; `host` is left empty then. `writable` reports whether the mount is writable.
    bool Resolve(const std::string& guest_path, std::filesystem::path& host, bool* writable = nullptr);

    // Read filters: a patch that edits a disc file in memory (CLAUDE.md "apply UI edits in
    // memory and gate them by hash", e.g. patches/bigbumpin/live_menu_rows.cpp) registers one,
    // usually from a static initializer. NtReadFile calls every filter after each read that
    // returned data, with the guest path as the title opened it, the file offset, the bytes read
    // (in guest memory) and their count, before the read's event is set or its completion APC
    // runs. A filter may change those bytes; it must check the path, offset and contents itself.
    using ReadFilter = void (*)(const std::string& guest_path, uint64_t offset, uint8_t* data, uint32_t size);
    void AddReadFilter(ReadFilter filter);
    void ApplyReadFilters(const std::string& guest_path, uint64_t offset, uint8_t* data, uint32_t size);
}
