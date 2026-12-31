// Reads the shaders of packages, and prints how many there are: every byte must have a meaning.
//
// Usage: NativeShaderList [--names] <package, file with global shaders, or folder>...
// --names reads kinds of shaders from the standard input and prints what each wants to be told.

#include "shader_files.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>

using namespace Native;

int main(int count, char** arguments)
{
    std::vector<std::filesystem::path> files;
    for (int i = 1; i < count; i++)
    {
        const std::filesystem::path path = arguments[i];
        std::error_code error;
        if (!std::strcmp(arguments[i], "--names"))
        {
            for (std::string kind; std::getline(std::cin, kind);)
            {
                const auto names = ShaderParameterNames(kind);
                std::printf("%s|%s\n", kind.c_str(), names ? names->c_str() : "NOT KNOWN");
            }
            return 0;
        }
        if (!std::filesystem::exists(path, error)) // without the game's files there is nothing to read
        {
            std::printf("%s: not there\n", arguments[i]);
            continue;
        }
        if (!std::filesystem::is_directory(path, error))
        {
            files.push_back(path);
            continue;
        }
        for (const auto& entry : std::filesystem::directory_iterator(path, error))
        {
            std::string name = entry.path().filename().string();
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if ((name.ends_with(".xxx") && !name.starts_with("loc_") && name != "guidcache.xxx") || name.starts_with("globalshadercache")) // texts and voices; a list of ids
                files.push_back(entry.path());
        }
    }
    if (files.empty())
    {
        std::printf("no files\n");
        return 77;
    }
    std::sort(files.begin(), files.end());
    size_t caches = 0, materials = 0, bad = 0, without_code = 0, without_shader = 0, left_out = 0;
    std::set<ShaderIdentity> shaders;
    std::set<std::string> kinds, shapes;
    const auto add = [&](const ShaderCache& cache) {
        caches++;
        materials += cache.materials.size();
        left_out += cache.left_out;
        for (const auto& [identity, shader] : cache.shaders)
        {
            shaders.insert(identity);
            kinds.insert(shader.kind);
            if (!shader.shape.empty())
                shapes.insert(shader.shape);
            without_code += cache.Code(identity).empty();
        }
        for (const MaterialShaders& material : cache.materials)
        {
            for (const auto& [kind, identity] : material.shaders)
                without_shader += !cache.shaders.contains(identity);
            for (const auto& [shape, list] : material.shapes)
            {
                for (const auto& [kind, identity] : list)
                    without_shader += !cache.shaders.contains(identity);
            }
        }
    };
    for (const std::filesystem::path& file : files)
    {
        const std::string name = file.filename().string();
        try
        {
            if (file.extension() == ".bin")
            {
                std::ifstream in(file, std::ios::binary);
                const std::vector<uint8_t> bytes{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
                add(ReadGlobalShaders(bytes));
                continue;
            }
            std::string error;
            const auto package = Package::Load(file, error);
            if (!package)
                throw FormatError(error);
            for (const PackageExport& object : package->Exports())
            {
                if (package->ClassName(object) == u"ShaderCache")
                    add(ReadShaderCache(*package, object));
            }
        }
        catch (const FormatError& e)
        {
            std::printf("%s: %s\n", name.c_str(), e.what());
            bad++;
        }
    }
    std::printf("%zu files, %zu with shaders: %zu shaders of %zu kinds for %zu kinds of shapes, %zu times a material; %zu without code, %zu named but not there, %zu of kinds that the game does not have; %zu files not read\n",
                files.size(), caches, shaders.size(), kinds.size(), shapes.size(), materials, without_code, without_shader, left_out, bad);
    return bad || without_code || !caches;
}
