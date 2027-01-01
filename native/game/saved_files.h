#pragma once
// The player's saved games as files of a folder.

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Native
{
    using SavedFiles = std::map<std::u16string, std::vector<std::byte>>; // by their names

    SavedFiles ReadSavedFiles(const std::filesystem::path& folder); // none if it is not there
    // Writes what differs from `known`, which is `now` then, and takes away what is no more. Each file is whole at any time: it is written beside the old one first. Whether all could be written
    bool WriteSavedFiles(const std::filesystem::path& folder, const SavedFiles& now, SavedFiles& known);
}
