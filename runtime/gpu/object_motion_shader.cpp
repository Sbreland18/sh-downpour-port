// Per-object motion shader variants (see object_motion_shader.h).

#include "object_motion_shader.h"

#include <regex>
#include <vector>

namespace ObjectMotionShader
{
    namespace
    {
        constexpr char kMotionBlock[] = R"HLSL(
cbuffer ObjectMotion : register(b3, space4)
{
    float4 g_MotionParams; // x: 1 if g_ToPrevious is the draw's, yz: viewport size (pixels), w: the scene camera's near plane (0: unknown)
    float4 g_ToPrevious[4]; // rows: the draw's clip space, this frame to the previous
};
)HLSL";

        struct Param
        {
            bool out;
            std::string type, name;
        };

        // The translated entry point: "void main(" PARAMS ")\n{" BODY, the body running to the
        // end of the text, preceded by XenosRecomp's [shader("...")] attribute.
        struct EntryPoint
        {
            std::string prefix, params, body;
            std::vector<Param> list; // in order, each name once (the SPIR-V #ifdef declares iFace twice)
        };

        bool Split(const std::string& hlsl, const char* attribute, EntryPoint& e, std::string& error)
        {
            const size_t main = hlsl.find("\nvoid main(");
            if (main == std::string::npos || hlsl.find("\nvoid main(", main + 1) != std::string::npos)
            {
                error = "not exactly one \"void main(\"";
                return false;
            }
            const size_t open = main + 11;
            const size_t close = hlsl.find(")\n{", open);
            if (close == std::string::npos)
            {
                error = "no \")\\n{\" after main's parameters";
                return false;
            }
            e.prefix = hlsl.substr(0, main + 1);
            const size_t attr = e.prefix.find(attribute);
            if (attr == std::string::npos)
            {
                error = std::string("no ") + attribute;
                return false;
            }
            e.prefix.erase(attr, std::char_traits<char>::length(attribute));
            e.params = hlsl.substr(open, close - open);
            e.body = hlsl.substr(close + 3);
            static const std::regex param(R"(\b(in|out|inout)\s+(\w+)\s+(\w+)\s*:)");
            for (std::sregex_iterator it(e.params.begin(), e.params.end(), param), end; it != end; ++it)
            {
                const std::string name = (*it)[3];
                bool seen = false;
                for (const auto& p : e.list)
                    seen = seen || p.name == name;
                if (!seen)
                    e.list.push_back({(*it)[1] != "in", (*it)[2], name});
            }
            if (e.list.empty())
            {
                error = "no parameters found";
                return false;
            }
            return true;
        }

        bool Has(const EntryPoint& e, const char* name, bool out)
        {
            for (const auto& p : e.list)
                if (p.name == name && p.out == out)
                    return true;
            return false;
        }
    }

    bool MakeCaptureVariant(const std::string& hlsl, uint32_t uv, bool uv_zw, std::string& out, std::string& error)
    {
        EntryPoint e;
        if (!Split(hlsl, "[shader(\"vertex\")]", e, error))
            return false;
        if (!Has(e, "oPos", true))
        {
            error = "no oPos output";
            return false;
        }
        if (!Has(e, "oTexCoord0", true) || !Has(e, ("oTexCoord" + std::to_string(uv)).c_str(), true))
            uv = 0, uv_zw = false;
        std::string args;
        for (const auto& p : e.list)
            args += (args.empty() ? "" : ", ") + p.name;
        out = e.prefix;
        out += "void xenosMainCapture(" + e.params + ")\n{" + e.body + "\n";
        out += "cbuffer CaptureConstants : register(b3, space4)\n{\n    float4 g_ClipToWorld[4];\n};\n";
        out += "#ifndef __spirv__\n[shader(\"vertex\")]\n#endif\n";
        out += "void main(" + e.params + ")\n{\n";
        out += "\txenosMainCapture(" + args + ");\n";
        out += "\tfloat4 p = float4(dot(g_ClipToWorld[0], oPos), dot(g_ClipToWorld[1], oPos), dot(g_ClipToWorld[2], oPos), "
               "dot(g_ClipToWorld[3], oPos));\n";
        out += "\toPos = float4(p.xyz / p.w, 1.0);\n";
        if (uv != 0 || uv_zw)
            out += "\toTexCoord0 = oTexCoord" + std::to_string(uv) + (uv_zw ? ".zwzw" : "") + ";\n";
        out += "}\n";
        return true;
    }

    bool MakeVariant(const std::string& hlsl, bool pixel, std::string& out, std::string& error)
    {
        EntryPoint e;
        if (!Split(hlsl, pixel ? "[shader(\"pixel\")]" : "[shader(\"vertex\")]", e, error))
            return false;
        if (!pixel)
        {
            if (!Has(e, "oPos", true) || !Has(e, "oColor1", true))
            {
                error = "no oPos / oColor1 output";
                return false;
            }
            const std::string epilogue = "XENOS_VS_EPILOGUE(oPos);";
            const size_t at = e.body.find(epilogue);
            if (at == std::string::npos || e.body.find(epilogue, at + 1) != std::string::npos)
            {
                error = "not exactly one XENOS_VS_EPILOGUE(oPos)";
                return false;
            }
            e.body.insert(at, "g_GuestPosition = oPos; ");
            std::string args;
            for (const auto& p : e.list)
                args += (args.empty() ? "" : ", ") + p.name;
            out = e.prefix;
            out += kMotionBlock;
            out += "static float4 g_GuestPosition; // the clip position the title's code gave\n";
            out += "void xenosVertex(" + e.params + ")\n{" + e.body + "\n";
            out += "#ifndef __spirv__\n[shader(\"vertex\")]\n#endif\n";
            out += "void main(" + e.params + ",\n\tout float4 oMotionCurrent : TEXCOORD16,\n\tout float4 oMotionPrevious : TEXCOORD17)\n{\n";
            out += "\txenosVertex(" + args + ");\n\toMotionCurrent = oPos;\n";
            out += "\tfloat4 previous = float4(dot(g_ToPrevious[0], g_GuestPosition), dot(g_ToPrevious[1], g_GuestPosition),\n"
                   "\t\tdot(g_ToPrevious[2], g_GuestPosition), dot(g_ToPrevious[3], g_GuestPosition));\n";
            out += "\tXENOS_VS_EPILOGUE(previous);\n\toMotionPrevious = previous;\n}\n";
            return true;
        }

        // Pixel shader: the two interpolants go right after COLOR1, where the vertex shader
        // outputs them, ahead of the system values (SV_IsFrontFace) the rasterizer adds.
        static const std::regex color1(R"(in\s+float4\s+iColor1\s*:\s*COLOR1\s*,)");
        std::smatch m;
        if (!std::regex_search(e.params, m, color1))
        {
            error = "no iColor1 : COLOR1 input";
            return false;
        }
        if (Has(e, "oMotion", true) || e.params.find("SV_Target1") != std::string::npos)
        {
            error = "already writes SV_Target1";
            return false;
        }
        std::string params = e.params;
        params.insert(size_t(m.position(0) + m.length(0)),
                      "\n\tin float4 iMotionCurrent : TEXCOORD16,\n\tin float4 iMotionPrevious : TEXCOORD17,");
        std::string args;
        for (const auto& p : e.list)
            args += (args.empty() ? "" : ", ") + p.name;
        out = e.prefix;
        out += "void xenosPixel(" + e.params + ")\n{" + e.body + "\n";
        out += kMotionBlock;
        out += "#ifndef __spirv__\n[shader(\"pixel\")]\n#endif\n";
        out += "void main(" + params + ",\n\tout float4 oMotion : SV_Target1)\n{\n";
        out += "\txenosPixel(" + args + ");\n";
        // w: 1 for a draw made with another camera than the scene's (the first-person arms,
        // element_masks.h). With a projection that has no far plane, clip w - z is the near
        // plane for every point of the draw: 4.3 for the scene, 0.01 for the arms.
        out += "\tconst float near = iMotionCurrent.w - iMotionCurrent.z;\n";
        out += "\tconst float arms = g_MotionParams.w > 0 && abs(near - g_MotionParams.w) > 0.25 * g_MotionParams.w ? 1.0 : 0.0;\n";
        out += "\tif (g_MotionParams.x == 0 || iMotionCurrent.w <= 0 || iMotionPrevious.w <= 0)\n\t{\n\t\toMotion = float4(0, 0, 0, arms);\n\t\treturn;\n\t}\n";
        out += "\tfloat2 current = iMotionCurrent.xy / iMotionCurrent.w, previous = iMotionPrevious.xy / iMotionPrevious.w;\n";
        out += "\toMotion = float4((previous - current) * float2(0.5, -0.5) * g_MotionParams.yz, 1, arms);\n}\n";
        return true;
    }
}
