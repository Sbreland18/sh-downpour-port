#include "game_archive.h"

#include "vfs.h"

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
}

bool GameArchive::Read(const std::string& path, std::vector<uint8_t>& out)
{
    return ReadLoose(path, out);
}
