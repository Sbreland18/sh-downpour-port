#include "material_shader.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string_view>

namespace
{
    int Component(char c)
    {
        return c == 'x' ? 0 : c == 'y' ? 1 : c == 'z' ? 2 : c == 'w' ? 3 : -1;
    }

    // Where a register's component comes from.
    struct Origin
    {
        enum Kind : uint8_t { None, Interpolator, Texel } kind = None;
        uint8_t index = 0;     // the interpolator, or the fetch
        uint8_t component = 0; // its component
        bool scaled = false;
        MaterialShader::Constant add; // Texel: what was added
    };
    struct Fetch
    {
        uint8_t sampler = 0;
        int8_t uv = -1;
        bool uv_zw = false, scaled = false, colour = false, doubled = false;
        MaterialShader::Constant scale, bias;
        std::array<MaterialShader::Constant, 3> tint;
        int weight = 0; // times one channel was spread over a vector (a blend mask), less those it was used as a colour
    };
    struct Operand
    {
        bool constant = false;
        int index = 0; // the register (32: ps) or constant
        char swizzle[5] = {};
        int length = 0;
        size_t begin = 0, end = 0; // in the text, the sign included
        bool negative = false;
        int At(int i) const { return Component(swizzle[length == 1 ? 0 : std::min(i, length - 1)]); }
    };

    int Number(std::string_view s, size_t& at)
    {
        int n = 0;
        while (at < s.size() && std::isdigit(uint8_t(s[at])))
            n = n * 10 + (s[at++] - '0');
        return n;
    }

    std::vector<Operand> Operands(std::string_view s)
    {
        std::vector<Operand> out;
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (i > 0 && (std::isalnum(uint8_t(s[i - 1])) || s[i - 1] == '_' || s[i - 1] == '.'))
                continue;
            Operand o;
            size_t at = i;
            if (s[i] == 'r' && i + 1 < s.size() && std::isdigit(uint8_t(s[i + 1])))
                o.index = Number(s, ++at);
            else if (s.substr(i, 2) == "C(" && i + 2 < s.size() && std::isdigit(uint8_t(s[i + 2])))
            {
                at += 2;
                o.constant = true;
                o.index = Number(s, at);
                if (at < s.size() && s[at] == ')')
                    ++at;
            }
            else if (s.substr(i, 2) == "ps" && (i + 2 == s.size() || !std::isalnum(uint8_t(s[i + 2]))))
                at += 2, o.index = 32, o.swizzle[0] = 'x', o.length = 1;
            else
                continue;
            if (at < s.size() && s[at] == '.')
                for (++at; at < s.size() && o.length < 4 && Component(s[at]) >= 0; ++at)
                    o.swizzle[o.length++] = s[at];
            if (o.length == 0)
                std::memcpy(o.swizzle, "xyzw", 4), o.length = 4;
            o.negative = i > 0 && s[i - 1] == '-';
            o.begin = o.negative ? i - 1 : i;
            o.end = at;
            out.push_back(o);
            i = at - 1;
        }
        return out;
    }

    MaterialShader::Constant ToConstant(const Operand& o, int i)
    {
        return {int16_t(o.index), int8_t(std::max(o.At(i), 0)), o.negative ? -1.0f : 1.0f};
    }
}

float MaterialShader::Constant::Value(const uint32_t* constants) const
{
    if (index < 0 || index >= 256)
        return 0.0f;
    float v;
    std::memcpy(&v, &constants[4 * index + component], 4);
    return v * sign;
}

bool MaterialShader::Colour::IsNormalMap(const uint32_t* constants) const
{
    return doubled || (scale.index >= 0 && bias.index >= 0 && std::abs(scale.Value(constants) - 2.0f) < 0.01f &&
                       std::abs(bias.Value(constants) + 1.0f) < 0.02f);
}

void MaterialShader::Colour::Tint(const uint32_t* constants, float (&out)[3]) const
{
    for (size_t i = 0; i < 3; ++i)
    {
        const float v = tint[i].index < 0 ? 1.0f : tint[i].Value(constants);
        out[i] = std::isfinite(v) ? std::clamp(v, 0.0f, 4.0f) : 1.0f;
    }
}

float MaterialShader::MaskReference(const uint32_t* constants) const
{
    const float v = mask_limit.Value(constants) - mask_add.Value(constants);
    return std::isfinite(v) ? std::clamp(v, 1.0f / 255.0f, 1.0f) : 0.5f;
}

MaterialShader MaterialShader::Read(const std::string& hlsl)
{
    MaterialShader out;
    const size_t main = hlsl.rfind("main(");
    if (main == std::string::npos)
        return out;
    std::array<std::array<Origin, 4>, 33> regs{}; // 32: ps
    std::vector<Fetch> fetches;
    int mask_fetch = -1;
    std::string_view text = std::string_view(hlsl).substr(main);
    while (!text.empty())
    {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        while (!line.empty() && std::isspace(uint8_t(line.front())))
            line.remove_prefix(1);

        if (line.starts_with("float4 r"))
        {
            size_t at = 8;
            const int reg = Number(line, at);
            const size_t from = line.find("= iTexCoord");
            if (from != std::string_view::npos && reg < 32)
            {
                at = from + 11;
                const int n = Number(line, at);
                for (int c = 0; c < 4; ++c)
                    regs[reg][c] = {Origin::Interpolator, uint8_t(n), uint8_t(c), false, {}};
            }
            continue;
        }
        if (line.starts_with("clip(any("))
        {
            const auto ops = Operands(line);
            if (mask_fetch < 0 && ops.size() == 2 && ops[0].constant && !ops[1].constant && ops[1].index <= 32 && line.find(" > ") != std::string_view::npos)
            {
                const Origin& o = regs[ops[1].index][ops[1].At(0)];
                if (o.kind == Origin::Texel && fetches[o.index].uv >= 0)
                {
                    mask_fetch = o.index;
                    out.mask_sampler = int8_t(fetches[o.index].sampler);
                    out.mask_channel = o.component;
                    out.mask_add = o.add;
                    out.mask_limit = ToConstant(ops[0], 0);
                }
            }
            continue;
        }
        const size_t equals = line.find(" = ");
        if (equals == std::string_view::npos || !(line[0] == 'r' || line.starts_with("ps")))
            continue;
        const auto left = Operands(line.substr(0, equals));
        if (left.size() != 1 || left[0].constant || left[0].index > 32)
            continue;
        const Operand& to = left[0];
        std::string_view value = line.substr(equals + 3);
        std::array<Origin, 4> result{};
        for (const Operand& o : Operands(value))
            if (!o.constant && o.index <= 32 && o.length >= 3 && regs[o.index][o.At(0)].kind == Origin::Texel)
                fetches[regs[o.index][o.At(0)].index].weight += o.At(0) == o.At(1) && o.At(1) == o.At(2) ? 1 : -1;
        const size_t fetch = value.find("tfetch2D(s");
        if (fetch == 0)
        {
            Fetch f;
            size_t at = 10;
            f.sampler = uint8_t(Number(value, at));
            const size_t close = value.rfind(").");
            const auto ops = Operands(value.substr(0, close));
            if (ops.size() == 1 && !ops[0].constant && ops[0].index < 32 && close != std::string_view::npos)
            {
                const Origin &u = regs[ops[0].index][ops[0].At(0)], &v = regs[ops[0].index][ops[0].At(1)];
                if (u.kind == Origin::Interpolator && v.kind == Origin::Interpolator && u.index == v.index && u.component / 2 == v.component / 2)
                    f.uv = int8_t(u.index), f.uv_zw = u.component >= 2, f.scaled = u.scaled || v.scaled;
                const std::string_view swizzle = value.substr(close + 2);
                int channels = 0;
                for (int i = 0; i < to.length && size_t(i) < swizzle.size(); ++i)
                    if (const int c = Component(swizzle[i]); c >= 0)
                    {
                        result[i] = {Origin::Texel, uint8_t(fetches.size()), uint8_t(c), false, {}};
                        channels |= 1 << c;
                    }
                f.colour = (channels & 7) == 7;
                fetches.push_back(f);
            }
        }
        else if (value.find("dot(") == std::string_view::npos && value.find("floor(") == std::string_view::npos &&
                 value.find("frac(") == std::string_view::npos && value.find("select(") == std::string_view::npos && value.find('?') == std::string_view::npos &&
                 value.find(">=") == std::string_view::npos && value.find("rsqrt(") == std::string_view::npos)
        {
            const auto ops = Operands(value);
            std::vector<const Operand*> from, constants;
            for (const Operand& o : ops)
                (o.constant ? constants : from).push_back(&o);
            const bool add = value.find(" + ") != std::string_view::npos, multiply = value.find(" * ") != std::string_view::npos;
            const bool same = from.size() == 2 && from[0]->index == from[1]->index && std::strcmp(from[0]->swizzle, from[1]->swizzle) == 0;
            for (int i = 0; i < to.length; ++i)
            {
                const Operand* source = nullptr;
                int texels = 0;
                for (const Operand* o : from)
                    if (o->index <= 32 && regs[o->index][o->At(i)].kind == Origin::Texel)
                        texels++, source = o;
                // Coordinates moved by a texture (parallax) or the view stay the interpolator's.
                const Operand* coordinate = nullptr;
                for (const Operand* o : from)
                    if (o->index <= 32 && regs[o->index][o->At(i)].kind == Origin::Interpolator &&
                        (coordinate == nullptr || regs[o->index][o->At(i)].index < regs[coordinate->index][coordinate->At(i)].index))
                        coordinate = o;
                if (coordinate != nullptr && (add || texels == 0))
                {
                    result[i] = regs[coordinate->index][coordinate->At(i)];
                    result[i].scaled |= multiply;
                }
                else if (texels == 1 || (texels == 2 && same))
                {
                    Origin o = regs[source->index][source->At(i)];
                    // texel * scale + bias, texel + texel: how a normal map is unpacked.
                    if (from.size() == 1 && add && multiply && constants.size() == 2)
                        fetches[o.index].scale = ToConstant(*constants[0], i), fetches[o.index].bias = ToConstant(*constants[1], i);
                    // texel * C(n), each channel by its own component: a tint (the first).
                    if (from.size() == 1 && !add && multiply && constants.size() == 1 && o.component < 3 && o.add.index < 0)
                        if (const auto c = ToConstant(*constants[0], i); c.component == o.component && c.sign > 0.0f && fetches[o.index].tint[o.component].index < 0)
                            fetches[o.index].tint[o.component] = c;
                    if (same && add && !multiply)
                        fetches[o.index].doubled = true;
                    if (add && !constants.empty() && o.add.index < 0)
                        o.add = ToConstant(*constants.back(), i);
                    result[i] = o;
                }
            }
        }
        for (int i = 0; i < to.length; ++i)
            regs[to.index][to.At(i)] = result[i];
    }

    // A light map's two textures are the shader's last two, alone on coordinates of their own. The
    // material's coordinates are those most of the others (or the hole texture) are read at.
    const auto group = [](const Fetch& f) { return f.uv * 2 + (f.uv_zw ? 1 : 0); };
    std::array<uint32_t, 34> samplers{}; // by coordinates: the samplers read there
    std::array<bool, 34> plain;
    plain.fill(true);
    int last = -1, groups = 0;
    for (const Fetch& f : fetches)
    {
        last = std::max<int>(last, f.sampler);
        if (f.uv < 0 || f.uv > 15 || f.sampler > 31)
            continue;
        groups += samplers[group(f)] == 0 ? 1 : 0;
        samplers[group(f)] |= 1u << f.sampler;
        plain[group(f)] = plain[group(f)] && f.colour && !f.scaled;
    }
    int best = -1, most = 0;
    for (int g = 0; g < 32; ++g)
    {
        if (groups > 1 && last > 0 && plain[g] && samplers[g] == 3u << (last - 1))
            continue;
        if (const int n = std::popcount(samplers[g]); n > most)
            most = n, best = g;
    }
    if (mask_fetch >= 0)
        best = group(fetches[mask_fetch]);
    if (best >= 0)
        out.uv = int8_t(best / 2), out.uv_zw = (best & 1) != 0;
    // The hole texture itself, then colours (blend masks last), the tiled ones after.
    std::vector<std::pair<int, const Fetch*>> order;
    for (const Fetch& f : fetches)
        if (f.colour && group(f) == best)
            order.push_back({out.mask_sampler == int8_t(f.sampler) ? 0 : (f.weight > 0 ? 4 : 0) + (f.scaled ? 2 : 1), &f});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [rank, f] : order)
    {
        out.colours.push_back({f->sampler, f->scaled, f->doubled, f->scale, f->bias, {}});
        if (f->tint[0].index >= 0 && f->tint[0].index == f->tint[1].index && f->tint[0].index == f->tint[2].index)
            out.colours.back().tint = f->tint;
    }
    return out;
}
