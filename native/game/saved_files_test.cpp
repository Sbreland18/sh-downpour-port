// The player's saved games as files of a folder.

#include "saved_files.h"

#include <cstdio>
#include <fstream>

using namespace Native;

int main()
{
    int failures = 0;
    const auto expect = [&](bool good, const char* what) { good ? 0 : (std::printf("FAIL: %s\n", what), failures++); };
    const std::filesystem::path top = std::filesystem::temp_directory_path() / ("downpour_saved_files_" + std::to_string(std::filesystem::file_time_type::clock::now().time_since_epoch().count()));
    const std::filesystem::path folder = top / "of the player";
    const auto bytes = [](const char* text) {
        std::vector<std::byte> all;
        for (; *text; text++)
            all.push_back(std::byte(*text));
        return all;
    };
    const auto files = [&] {
        size_t count = 0;
        for ([[maybe_unused]] const auto& one : std::filesystem::directory_iterator(folder))
            count++;
        return count;
    };
    expect(ReadSavedFiles(folder).empty(), "no folder");
    SavedFiles now, known;
    expect(WriteSavedFiles(folder, now, known) && !std::filesystem::exists(folder), "nothing to write makes no folder");

    now[u"SaveGame_0"] = bytes("one"), now[u"savegame_0"] = bytes("another"), now[u"..\\A: 100% \x0416"] = bytes("odd"), now[u""] = {};
    expect(WriteSavedFiles(folder, now, known) && known == now && files() == 4, "all are written");
    expect(ReadSavedFiles(folder) == now, "and read, with names that differ only in capital letters or that no file can have");

    now[u"SaveGame_0"] = bytes("one and more");
    std::filesystem::remove(folder / "savegame_0.save"); // one that is not different is not written again
    expect(WriteSavedFiles(folder, now, known) && files() == 3, "only what is different is written");
    now.erase(u"SaveGame_0"), now.erase(u"savegame_0");
    expect(WriteSavedFiles(folder, now, known) && known == now && ReadSavedFiles(folder) == now, "what is no more goes");

    std::ofstream(folder / "notes.txt") << "not ours";
    std::filesystem::create_directories(folder / "folder.save");
    expect(ReadSavedFiles(folder) == now, "other things in the folder");
    // Where nothing can be written
    now[u"late"] = bytes("x");
    std::filesystem::create_directories(folder / "late.save" / "inside");
    expect(!WriteSavedFiles(folder, now, known) && !known.contains(u"late"), "a folder where the file should be");
    std::filesystem::remove_all(folder / "late.save");
    std::filesystem::create_directories(folder / "late.save.new");
    expect(!WriteSavedFiles(folder, now, known) && !known.contains(u"late"), "a folder where the file is written first");
    std::filesystem::remove_all(folder / "late.save.new");
    expect(WriteSavedFiles(folder, now, known) && ReadSavedFiles(folder) == now, "and later it works");

    std::filesystem::remove_all(top);
    std::printf("saved_files_test %d\n", failures);
    return failures != 0;
}
