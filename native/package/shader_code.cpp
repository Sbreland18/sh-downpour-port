#include "shader_code.h"

#include <algorithm>
#include <bit>

namespace Native
{
    ShaderCode ReadShaderCode(std::span<const uint8_t> container)
    {
        ByteReader in(container);
        const uint32_t kind = in.U32(), front = in.U32(), back = in.U32();
        if ((kind & ~1u) != 0x102A1100)
            throw FormatError("not a compiled shader");
        if (front > container.size() || back > container.size() - front)
            throw FormatError("a compiled shader that is cut off");
        in.Skip(8);
        const uint32_t fixed_at = in.U32(), shader_at = in.U32();
        const std::span<const uint8_t> behind = container.subspan(front, back);
        ShaderCode code;
        code.for_pixels = (kind & 1) == 0;

        ByteReader shader(container.first(front), shader_at);
        const uint32_t first = shader.U32(), size = shader.U32(), control = shader.U32(), misc = shader.U32();
        shader.Skip(4);
        const uint32_t passed = shader.U32() >> 5 & 0x1F;
        if (size == 0 || size % 12 != 0)
            throw FormatError("a compiled shader without whole instructions");
        ByteReader words(behind, first);
        for (uint32_t i = 0; i < size / 4; i++)
            code.instructions.push_back(words.U32());
        const auto what = [](uint32_t value) {
            if (value > uint32_t(CornerValue::Sample))
                throw FormatError("a shader with values that are not known");
            return CornerValue(value);
        };
        if (code.for_pixels)
        {
            if (control & 1u << 18)
                code.position_register = misc >> 8 & 0xFF;
            shader.Skip(4);
            code.targets = shader.U32();
        }
        else
        {
            const uint32_t before = shader.U32(), count = shader.U32();
            shader.Skip(4);
            for (uint32_t i = 0; i < before; i++)
                shader.Skip(4);
            for (uint32_t i = 0; i < count; i++)
            {
                const uint32_t one = shader.U32();
                code.fetches.push_back({ one & 0xFFF, what(one >> 12 & 15), uint8_t(one >> 16 & 15) });
            }
        }
        for (uint32_t i = 0; i < passed; i++)
        {
            const uint32_t one = shader.U32();
            code.passed.push_back({ what(one >> 4 & 15), uint8_t(one & 15), code.for_pixels ? uint8_t(one >> 8 & 15) : uint8_t(i) });
        }

        if (fixed_at == 0)
            return code;
        ByteReader fixed(container.first(front), fixed_at);
        fixed.Skip(20);
        while (const uint32_t one = fixed.U32())
        {
            const uint32_t place = one >> 16, numbers = one & 0xFFFF;
            ByteReader values(behind, fixed.U32());
            for (uint32_t i = 0; i < numbers; i += 4)
            {
                ShaderCode::Fixed& f = code.fixed.emplace_back();
                f.place = place + i / 4 - (code.for_pixels ? 256 : 0);
                if (f.place >= 256)
                    throw FormatError("a fixed value outside the shader's registers");
                for (float& number : f.value)
                    number = std::bit_cast<float>(values.U32());
            }
        }
        while (const uint32_t one = fixed.U32())
        {
            const uint32_t place = one >> 16, count = one & 0xFFFF;
            for (uint32_t i = 0; i < count; i++)
            {
                if (place < 8992 || (place - 8992) / 4 + i >= 32)
                    throw FormatError("the count of a loop that no shader has");
                code.loops.push_back({ (place - 8992) / 4 + i, fixed.U32() });
            }
        }
        return code;
    }
}
