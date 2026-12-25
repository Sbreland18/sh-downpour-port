#pragma once
// Host-side reader for the title's data files, for work the port does ahead of the title, such as
// building shaders at launch (gpu/shader_prebuild.h). Loose files only: this title's package format has
// not been read yet, and its reader belongs here once it has.

#include <cstdint>
#include <string>
#include <vector>

namespace GameArchive
{
    // The bytes of the title's file `path`: from the mods folder, else from the game folder.
    // False if there is no such file or it cannot be read.
    bool Read(const std::string& path, std::vector<uint8_t>& out);
}
