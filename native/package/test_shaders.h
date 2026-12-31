#pragma once
// Writes shaders as the game's files have them, for tests (shader_files.h, shader_code.h)

#include "shader_files.h"
#include "test_package.h"

#include <bit>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace TestShaders
{
    using TestPackage::Bytes;

    inline Native::ShaderIdentity Identity(uint8_t number)
    {
        Native::ShaderIdentity identity{};
        identity[0] = number, identity[15] = uint8_t(~number);
        return identity;
    }
    inline void Put(Bytes& b, const std::vector<uint8_t>& bytes) { b.data.insert(b.data.end(), bytes.begin(), bytes.end()); }
    inline void Real(Bytes& b, float v) { b.U32(std::bit_cast<uint32_t>(v)); }

    // One call of the console's packer that has packed nothing: at most 32768 bytes, as they are
    inline std::vector<uint8_t> Packed(const std::vector<uint8_t>& plain)
    {
        const uint32_t bits = 3u << 28 | uint32_t(plain.size()) << 4; // a bit 0, the kind 3, the size, and 4 bits to the next word
        std::vector<uint8_t> frame{ uint8_t(bits >> 16), uint8_t(bits >> 24), uint8_t(bits), uint8_t(bits >> 8) };
        for (int i = 0; i < 3; i++)
            frame.insert(frame.end(), { 1, 0, 0, 0 });
        frame.insert(frame.end(), plain.begin(), plain.end());
        std::vector<uint8_t> all{ 0xFF, uint8_t(plain.size() >> 8), uint8_t(plain.size()), uint8_t(frame.size() >> 8), uint8_t(frame.size()) };
        all.insert(all.end(), frame.begin(), frame.end());
        return all;
    }

    struct Writer
    {
        Bytes& b;
        std::function<void(const std::string&)> name;
        uint32_t start = 0; // where the bytes will be in the file

        void PutIdentity(uint8_t number)
        {
            const Native::ShaderIdentity identity = Identity(number);
            b.data.insert(b.data.end(), identity.begin(), identity.end());
        }
        size_t Begin() { return b.U32(0), b.data.size() - 4; }
        void End(size_t begun) { b.Set32(begun, start + uint32_t(b.data.size())); }
        void Place(uint32_t first, uint32_t count, uint32_t extra = 0) { b.U16(first), b.U16(count), b.U16(extra); }

        // Every place that the kind may ask for is asked for: the first at constant 0, the next at 1, and so on
        void Places(std::string_view names, const std::string& shape)
        {
            uint32_t at = 0;
            while (!names.empty())
            {
                const size_t space = names.find(' ');
                const std::string_view one = names.substr(0, space);
                names = space == std::string_view::npos ? std::string_view{} : names.substr(space + 1);
                if (one == "SHAPE")
                {
                    name(shape);
                    const size_t end = Begin();
                    Places(Native::ShapeParameterNames(shape), {});
                    End(end);
                }
                else if (one == "MATERIAL")
                    material();
                else
                    Place(16 * at, 16, at + 1), at++;
            }
        }
        std::function<void()> material = [this] { b.U32(0), b.U32(0); };

        void Shader(const std::string& kind, uint8_t identity, bool pixels, const std::vector<uint8_t>& code, const std::string& shape = {})
        {
            name(kind), PutIdentity(identity);
            const size_t end = Begin();
            b.U8(2), b.U8(pixels), b.U32(uint32_t(code.size())), Put(b, code);
            b.U32(77), PutIdentity(identity), name(kind), b.U32(5);
            Places(Native::ShaderParameterNames(kind).value_or("Nothing"), shape);
            End(end);
        }
        void Listed(std::initializer_list<std::pair<const char*, uint8_t>> shaders)
        {
            b.U32(uint32_t(shaders.size()));
            for (const auto& [kind, identity] : shaders)
                name(kind), PutIdentity(identity), name(kind);
        }
    };
}
