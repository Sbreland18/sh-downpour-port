// vfs.h, /mods/ loose files (CLAUDE.md §7.3): <mods>\<path> replaces the disc's file of the
// same path (this title's are in SHGame, so <mods>\SHGame\...); other files and the save
// folder are untouched. Builds a made-up disc and mods folder in a temporary directory (no game
// data needed). Exit code 0 on success.

#include "game_archive.h"
#include "vfs.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    void Touch(const fs::path& file)
    {
        fs::create_directories(file.parent_path());
        std::ofstream(file) << "x";
    }
    bool Same(const fs::path& a, const fs::path& b)
    {
        std::error_code ec;
        return fs::equivalent(a, b, ec);
    }
}

int main()
{
    const fs::path root = fs::temp_directory_path() / "downpour_vfs_mods_test";
    std::error_code ec;
    fs::remove_all(root, ec);
    const fs::path disc = root / "disc", mods = root / "mods", save = root / "save";
    Touch(disc / "SHGame" / "Movies" / "intro.bik");
    Touch(disc / "SHGame" / "Movies" / "logo.bik");
    Touch(disc / "autoexec.cfg");
    Touch(mods / "SHGame" / "Movies" / "intro.bik");
    Touch(mods / "fx" / "tracertest.fxp");
    Touch(mods / "autoexec.cfg");
    fs::create_directories(save);

    Vfs::SetGameDirectory(disc);
    Vfs::SetSaveDirectory(save);
    Vfs::SetModsDirectory(mods);

    fs::path host;
    const fs::path intro = mods / "SHGame" / "Movies" / "intro.bik";
    Expect(Vfs::Resolve("d:\\SHGame\\Movies\\intro.bik", host) && Same(host, intro), "d:\\<path> takes <mods>\\<path>");
    Expect(Vfs::Resolve("game:\\SHGAME\\movies\\INTRO.bik", host) && Same(host, intro), "case-insensitive");
    Expect(Vfs::Resolve("d:\\SHGame\\Movies\\logo.bik", host) && Same(host, disc / "SHGame" / "Movies" / "logo.bik"),
           "a file without a mod stays on the disc");
    Expect(Vfs::Resolve("game:\\autoexec.cfg", host) && Same(host, mods / "autoexec.cfg"),
           "a disc file of the same path is replaced");
    Expect(Vfs::HasModFile("fx\\tracertest.fxp") && Vfs::HasModFile("fx/tracertest.fxp"),
           "HasModFile finds an archive path ('\\' or '/')");
    Expect(!Vfs::HasModFile("fx\\world.fxp") && !Vfs::HasModFile(""), "HasModFile: no file, no match");
    Expect(Vfs::Resolve("game:\\fx\\tracertest.fxp", host) && Same(host, mods / "fx" / "tracertest.fxp"),
           "a mod file the disc does not have opens too");
    bool writable = true;
    Expect(Vfs::Resolve("d:\\Save\\checkpoint.sav", host, &writable) && writable &&
               host.parent_path() == save,
           "saves are not redirected");

    // game_archive.h: loose files, the mods folder's first.
    {
        fs::create_directories(disc / "Data");
        std::ofstream(disc / "Data" / "test.bin", std::ios::binary) << "hello";
        std::vector<uint8_t> bytes;
        Expect(GameArchive::Read("Data\\test.bin", bytes) && std::string(bytes.begin(), bytes.end()) == "hello",
               "a loose file of the title's");
        Expect(!GameArchive::Read("Data\\none.bin", bytes), "no such file");
        Touch(mods / "Data" / "test.bin");
        Expect(GameArchive::Read("Data\\test.bin", bytes) && bytes.size() == 1, "the mods folder's replaces it");
    }

    Vfs::SetModsDirectory({});
    Expect(Vfs::Resolve("game:\\autoexec.cfg", host) && Same(host, disc / "autoexec.cfg") &&
               !Vfs::HasModFile("fx\\tracertest.fxp"),
           "no mods folder: the disc");

    fs::remove_all(root, ec);
    std::printf("%s\n", g_failures == 0 ? "PASS" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
