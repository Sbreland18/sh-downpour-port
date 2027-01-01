#pragma once
// The compiled shaders of the game's files: the shader cache that every package with something to draw has, and the file with the shaders that belong
// to no material (GlobalShaderCache-Xbox360.bin).
//
// Cache (a ShaderCache object after its u32 and "None"; the file: "GSMB", u32 version 756, u32 0):
//   u8 2 (the console)
//   u32 count of kinds of shaders, each its name and u32 checksum
//   the code: u32 count of kinds, each its name; u32 count of shaders, each 16 bytes identity, u16 block, u16 0, u16 place in the block, u16 size;
//     u32 count of blocks, each u32 size, u32 packed size, LZX
//   the shaders: u32 count, each the name of its kind, 16 bytes identity, u32 where it ends (from the start of the file), and
//     u8 2, u8 0 for corners or 1 for pixels, u32 size of its code and the code (0 when it is above), u32 checksum, 16 bytes identity, name of its kind, u32 count of instructions,
//     then what it wants to be told: a list that belongs to its kind (shader_parameters.cpp)
//   and, in a package alone:
//   u32 count of kinds of shapes, each its name and u32 checksum
//   the materials: u32 count, each its choices, u32 756, u32 0, u32 where it ends, its own shaders, u32 count of shapes, each its shaders and the name of
//     its kind, 16 bytes identity, its name as a text, its choices again, six lists of values (UniformExpression), u32 2
// A name is the package's u32 index and u32 number; in the file, a text.

#include "byte_reader.h"
#include "package.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Native
{
    using ShaderIdentity = std::array<uint8_t, 16>;

    // Where a value goes: a place among the constants in bytes, or the number of a texture's place. Nothing was asked for when `count` is 0.
    struct ShaderPlace
    {
        uint16_t first = 0; // byte of the first constant, or the texture's place
        uint16_t count = 0; // bytes, or textures
        uint16_t extra = 0; // the group of constants, or the sampler
        bool Wanted() const { return count != 0; }
    };

    // One value of the material and its place: `value` counts within the material's list (numbers go four at a time).
    struct MaterialPlace
    {
        int32_t value = 0;
        ShaderPlace place;
    };

    struct CompiledShader
    {
        std::string kind;            // "TBasePassPixelShaderFNoLightMapPolicyNoSkyLight"
        ShaderIdentity identity{};
        bool for_pixels = false;
        uint32_t instructions = 0;
        std::vector<std::pair<std::string_view, ShaderPlace>> places; // in the file's order, only those that are wanted
        std::vector<MaterialPlace> numbers, colors, textures, cubes;  // what comes from the material
        std::string shape;           // "FLocalVertexFactory"; empty for pixels and for shaders without a shape
        std::vector<std::pair<std::string_view, ShaderPlace>> shape_places;

        // None when the shader does not ask for it.
        const ShaderPlace* Find(std::string_view name) const;
        const ShaderPlace* FindForShape(std::string_view name) const;
    };

    // How a value of a material is worked out from its parameters and the time.
    struct UniformExpression
    {
        enum Kind : uint8_t
        {
            Constant, ColorParameter, NumberParameter, Texture, TextureParameter, Time, RealTime, Sine, Folded, Periodic, SquareRoot, Floor, Ceiling, Fraction,
            Absolute, Append, Smaller, Larger, Remainder, Clamp
        };
        Kind kind = Constant;
        std::array<float, 4> value{};  // Constant, and what a parameter is when nobody sets it
        std::u16string name;           // of a parameter
        int32_t option = 0;            // Constant: which parts count; Texture: its number; Sine: 1 for the cosine; Folded: 0 +, 1 -, 2 *, 3 /, 4 dot; Append: parts of the first
        std::vector<UniformExpression> parts;
    };

    // The choices that make one material into several.
    struct MaterialChoices
    {
        struct Switch { std::u16string name; bool on = false, chosen = false; ShaderIdentity identity{}; };
        struct Mask { std::u16string name; std::array<bool, 4> parts{}; bool chosen = false; ShaderIdentity identity{}; };
        struct Normal { std::u16string name; uint8_t packing = 0; bool chosen = false; ShaderIdentity identity{}; };
        struct Layer { std::u16string name; int32_t weight_map = 0; bool chosen = false; ShaderIdentity identity{}; };
        ShaderIdentity material{};
        std::vector<Switch> switches;
        std::vector<Mask> masks;
        std::vector<Normal> normals;
        std::vector<Layer> layers;
    };

    struct MaterialShaders
    {
        using Shaders = std::map<std::string, ShaderIdentity, std::less<>>; // kind of shader: which one
        MaterialChoices choices;
        ShaderIdentity material{};
        std::u16string name;
        Shaders shaders;                       // those that need no shape
        std::map<std::string, Shaders, std::less<>> shapes; // by the kind of shape
        std::vector<UniformExpression> pixel_colors, pixel_numbers, pixel_textures, pixel_cubes, corner_colors, corner_numbers;
    };

    struct ShaderCache
    {
        std::map<ShaderIdentity, CompiledShader> shaders;
        std::vector<MaterialShaders> materials;
        uint32_t left_out = 0; // of kinds that the game does not have

        // The code of a shader, as the console's graphics chip has it. Empty when it is not there.
        std::span<const uint8_t> Code(const ShaderIdentity& identity) const;

        struct CodePlace { uint32_t block = 0, first = 0, size = 0; };
        std::map<ShaderIdentity, CodePlace> code_places;
        std::vector<std::vector<uint8_t>> code;
    };

    // What a material's own object says of its shaders, after its variables (82427BA0; an instance with choices of its own has them at the end, 8241B118)
    struct MaterialFile
    {
        ShaderIdentity identity{};
        std::vector<ObjectReference> pictures; // UniformExpression::option of a texture counts in these
        std::optional<MaterialChoices> choices;
        size_t end = 0; // what follows it
    };
    MaterialFile ReadMaterialFile(const Package& package, std::span<const uint8_t> object, size_t at, bool instance); // throws FormatError
    // Whether these lead to the same shaders; whether somebody chose them, and which step of the calculation asks, does not matter
    bool SameChoices(const MaterialChoices& a, const MaterialChoices& b);

    // Throws FormatError.
    ShaderCache ReadShaderCache(const Package& package, const PackageExport& object);
    ShaderCache ReadGlobalShaders(std::span<const uint8_t> file);

    // What a kind of shader and a kind of shape want to be told, in the order of the files, with spaces between; nothing for one that nobody knows.
    // MATERIAL stands for the values of the material, SHAPE for what the shape wants, UNUSED for 6 bytes that nothing reads. "-" is a place that this kind never asks for.
    std::optional<std::string> ShaderParameterNames(std::string_view kind);
    std::string_view ShapeParameterNames(std::string_view kind);
}
