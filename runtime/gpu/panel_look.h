#pragma once
// How the port's own panels look: the pop-up and the list of achievements (achievement_popup.cpp) and PC Settings (pc_settings_panel.cpp).

#include <imgui.h>

#include <algorithm>
#include <cstdint>

namespace PanelLook
{
    constexpr ImU32 Rgb(uint32_t rgb, float alpha)
    {
        return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, int(alpha * 255.0f + 0.5f));
    }
    // The title's own menus: black banners with torn edges, white text, a grey brush stroke behind the
    // selected line and slate blue for the others.
    inline constexpr uint32_t kPanel = 0x050506, kSlate = 0x3A4048, kAccent = 0x93A9C4, kPaper = 0xF0F0EC, kAsh = 0xB2B7C0, kBrush = 0x6E7074;

    // A repeatable value in 0..1 for step n of an edge (torn edges and brush strokes: the same every frame).
    inline float Rough(int n, int seed)
    {
        uint32_t h = uint32_t(n) * 0x9E3779B1u ^ uint32_t(seed) * 0x85EBCA77u;
        h = (h ^ h >> 15) * 0xC2B2AE3Du;
        return float((h ^ h >> 13) & 0xFFFF) / 65535.0f;
    }

    // A panel: black, with torn upper and lower edges that reach up to `tear` beyond it.
    inline void DrawPanel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float scale, float alpha, float tear = 16.0f)
    {
        const ImU32 fill = Rgb(kPanel, 0.94f * alpha);
        dl->AddRectFilled(p0, p1, fill);
        const float step = 9.0f * scale, depth = tear * scale;
        const auto rag = [&](int n, int seed) { return depth * (0.25f + 0.45f * Rough(n / 7, seed + 2) + 0.3f * Rough(n, seed)); };
        for (int side = 0; side < 2; side++)
        {
            const float edge = side == 0 ? p0.y : p1.y, out = side == 0 ? -1.0f : 1.0f;
            int n = 0;
            for (float x = p0.x; x < p1.x; x += step, n++)
            {
                const float x1 = std::min(x + step, p1.x);
                const ImVec2 q[4] = {{x, edge}, {x1, edge}, {x1, edge + out * rag(n + 1, side)}, {x, edge + out * rag(n, side)}};
                dl->PathLineTo(q[0]), dl->PathLineTo(q[1]), dl->PathLineTo(q[2]), dl->PathLineTo(q[3]);
                dl->PathFillConvex(fill);
            }
        }
    }

    // The selected row: a grey brush stroke, ragged at both ends.
    inline void DrawSelection(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float scale)
    {
        const int strands = std::max(5, int((p1.y - p0.y) / (4.0f * scale)));
        const float h = (p1.y - p0.y) / float(strands);
        for (int i = 0; i < strands; i++)
        {
            const float x0 = p0.x + 14.0f * scale * Rough(i, 11), x1 = p1.x - 30.0f * scale * Rough(i, 12);
            const float y = p0.y + float(i) * h;
            dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + h), Rgb(kBrush, 0.50f + 0.14f * Rough(i, 13)));
        }
    }
}
