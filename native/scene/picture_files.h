#pragma once
// The files beside the packages that have the large sizes of pictures.

#include "pictures.h"
#include "value_lines.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <memory>

namespace Native::Scene
{
    inline ReadOutside PictureFiles(const std::filesystem::path& folder)
    {
        return [folder, files = std::make_shared<std::map<std::u16string, std::ifstream>>()](const std::u16string& name, uint32_t where, uint32_t size) {
            std::ifstream& file = (*files)[name];
            if (!file.is_open())
                file.open(folder / (name + u".tfc"), std::ios::binary);
            std::vector<uint8_t> bytes(size);
            file.clear();
            if (!file.seekg(where) || !file.read(reinterpret_cast<char*>(bytes.data()), size))
                throw FormatError("a part of " + PlainText(name) + ".tfc cannot be read");
            return bytes;
        };
    }
}
