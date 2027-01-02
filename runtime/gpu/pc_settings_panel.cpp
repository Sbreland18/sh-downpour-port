// PC Settings as a panel (achievement_popup.h). In a file of its own, as the settings know all of the port, while the achievements are also shown by the native program.
#include "achievement_popup.h"
#include "menu_pointer.h"

#include "panel_look.h"
#include "pc_settings.h"
#include "port_config.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace PanelLook;

bool PcSettingsPanel::Wanted(uint64_t now_ns)
{
    (void)now_ns;
    return Port::PcSettings::IsOpen();
}

// PC Settings (runtime/kernel/pc_settings.h), in the same panel as the achievement list: a page
// strip, one row per setting with its value between arrows, the selected row's description and the
// last change at the foot.
void PcSettingsPanel::Build(uint64_t now_ns)
{
    const Port::PcSettings::View v = Port::PcSettings::Snapshot();
    const ImGuiIO& io = ImGui::GetIO();
    const float scale = std::max(0.85f, io.DisplaySize.y / 1080.0f);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* display = m_popup.DisplayFont() != nullptr ? m_popup.DisplayFont() : ImGui::GetFont();
    ImFont* mono = m_popup.MonoFont() != nullptr ? m_popup.MonoFont() : ImGui::GetFont();

    // HDR calibration: the panel ends higher and nothing is drawn below it, where the marks are
    // (present_shaders.h TestMarks, from 0.72 of the height).
    const bool marks = Port::HdrCalibrating();
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(io.DisplaySize.x, io.DisplaySize.y * (marks ? 0.68f : 1.0f)), IM_COL32(0, 0, 0, 160));
    const float full = std::min(io.DisplaySize.y * 0.88f, 920.0f * scale);
    const float w = std::min(io.DisplaySize.x * 0.9f, 1200.0f * scale);
    const ImVec2 p0((io.DisplaySize.x - w) * 0.5f, (io.DisplaySize.y - full) * 0.5f);
    const ImVec2 p1(p0.x + w, marks ? io.DisplaySize.y * 0.67f : p0.y + full);
    DrawPanel(dl, p0, p1, scale, 1.0f);
    dl->PushClipRect(p0, p1, true);

    // Header and page strip. hits: what the mouse can point at (menu_pointer.h).
    std::vector<Port::MenuPointer::Hit> hits;
    const float m = 28.0f * scale;
    float y = p0.y + m;
    dl->AddText(mono, 15.5f * scale, ImVec2(p0.x + m, y), Rgb(kAsh, 1), v.title.c_str());
    {
        const char* hint = "SAVED AS YOU CHANGE THEM";
        const ImVec2 hs = mono->CalcTextSizeA(15.5f * scale, FLT_MAX, 0, hint);
        dl->AddText(mono, 15.5f * scale, ImVec2(p1.x - m - hs.x, y), Rgb(kAccent, 0.85f), hint);
    }
    y += 24.0f * scale;
    const float title_size = 30.0f * scale;
    const ImVec2 ts = display->CalcTextSizeA(title_size, FLT_MAX, 0, "PC SETTINGS");
    dl->AddText(display, title_size, ImVec2(p0.x + m, y), Rgb(kPaper, 1), "PC SETTINGS");
    y += ts.y + 12.0f * scale;
    {
        float x = p0.x + m;
        const float tab_size = 21.0f * scale;
        for (size_t i = 0; i < v.pages.size(); i++)
        {
            const ImVec2 s = display->CalcTextSizeA(tab_size, FLT_MAX, 0, v.pages[i].c_str());
            const bool on = int(i) == v.page;
            if (on)
            {
                dl->AddRectFilled(ImVec2(x - 10 * scale, y - 4 * scale), ImVec2(x + s.x + 10 * scale, y + s.y + 4 * scale),
                                  Rgb(kAccent, 0.35f));
                dl->AddLine(ImVec2(x - 10 * scale, y + s.y + 4 * scale), ImVec2(x + s.x + 10 * scale, y + s.y + 4 * scale),
                            Rgb(kAccent, 1), 2.0f * scale);
            }
            dl->AddText(display, tab_size, ImVec2(x, y), on ? Rgb(kPaper, 1) : Rgb(0xCCCCCC, 0.6f), v.pages[i].c_str());
            hits.push_back({x - 10 * scale, y - 4 * scale, x + s.x + 10 * scale, y + s.y + 4 * scale, Port::MenuPointer::Kind::Page, int(i), 0});
            x += s.x + 34.0f * scale;
        }
        const char* keys = "Q / E  LB / RB";
        const ImVec2 ks = mono->CalcTextSizeA(14.5f * scale, FLT_MAX, 0, keys);
        dl->AddText(mono, 14.5f * scale, ImVec2(p1.x - m - ks.x, y + 6 * scale), Rgb(kAsh, 0.9f), keys);
        y += 21.0f * scale + 18.0f * scale;
    }
    dl->AddLine(ImVec2(p0.x + m, y), ImVec2(p1.x - m, y), Rgb(kSlate, 1), 1.0f * scale);
    y += 8.0f * scale;

    // Rows.
    const float footer = 106.0f * scale;
    const float row_h = 40.0f * scale;
    const int count = int(v.rows.size());
    const int visible = std::max(1, int((p1.y - footer - y) / row_h));
    if (v.page != m_page)
        m_first = 0, m_page = v.page;
    if (v.selected < m_first + 1)
        m_first = std::max(0, v.selected - 1); // keep a section title above its first row in view
    if (v.selected >= m_first + visible)
        m_first = v.selected - visible + 1;
    m_first = std::clamp(m_first, 0, std::max(0, count - visible));
    const float label_size = 22.0f * scale, value_size = 21.0f * scale;
    const float value_x = p0.x + w * 0.52f, value_w = p1.x - m - 14.0f * scale - value_x;
    for (int i = m_first; i < std::min(count, m_first + visible); i++)
    {
        const Port::PcSettings::RowView& r = v.rows[size_t(i)];
        const ImVec2 r0(p0.x + m, y + float(i - m_first) * row_h), r1(p1.x - m - 14.0f * scale, r0.y + row_h - 4.0f * scale);
        const float ty = r0.y + (r1.y - r0.y - label_size) * 0.5f;
        if (r.header)
        {
            dl->AddText(mono, 16.5f * scale, ImVec2(r0.x, r1.y - 20.0f * scale), Rgb(kAccent, 1), r.label.c_str());
            dl->AddLine(ImVec2(r0.x, r1.y), ImVec2(r1.x, r1.y), Rgb(kAccent, 0.4f), 1.0f * scale);
            continue;
        }
        const bool selected = i == v.selected;
        hits.push_back({r0.x, r0.y, r1.x, r1.y, Port::MenuPointer::Kind::Row, i, 0});
        if (selected)
        {
            DrawSelection(dl, r0, r1, scale);
        }
        const bool greyed = !r.reason.empty(); // the GPU or a parent setting rules it out (the footer says why)
        dl->AddText(display, label_size, ImVec2(r0.x + 16.0f * scale, ty),
                    greyed ? Rgb(0x888888, 0.7f) : Rgb(selected ? 0xFFFFFF : 0xB9B8B0, 1), r.label.c_str());
        if (r.restart || greyed)
        {
            const float lx = r0.x + 16.0f * scale + display->CalcTextSizeA(label_size, FLT_MAX, 0, r.label.c_str()).x + 10.0f * scale;
            dl->AddText(mono, 14.5f * scale, ImVec2(lx, ty + 6.0f * scale), greyed ? Rgb(kAccent, 0.8f) : Rgb(kAsh, 0.8f),
                        greyed ? "UNAVAILABLE" : "NEXT START");
        }
        if (r.binding)
        {
            // Two input slots; the selected one framed (blinking while waiting for a key).
            const float slot_w = value_w * 0.5f - 6.0f * scale;
            for (int s = 0; s < 2; s++)
            {
                const ImVec2 s0(value_x + float(s) * (slot_w + 12.0f * scale), r0.y + 5.0f * scale), s1(s0.x + slot_w, r1.y - 5.0f * scale);
                hits.push_back({s0.x, s0.y, s1.x, s1.y, Port::MenuPointer::Kind::Slot, i, s});
                const std::string& text = s == 0 ? r.value : r.value2;
                const bool here = selected && v.slot == s;
                const bool waiting = here && v.capturing;
                dl->AddRectFilled(s0, s1, IM_COL32(0, 0, 0, 90));
                if (here && (!waiting || (now_ns / 400'000'000ull) % 2 == 0))
                    dl->AddRect(s0, s1, Rgb(kAccent, 1), 0, 0, 1.5f * scale);
                const char* shown = waiting ? "PRESS A KEY" : text.empty() ? "-" : text.c_str();
                const ImVec2 vs = display->CalcTextSizeA(value_size * 0.9f, FLT_MAX, 0, shown);
                dl->AddText(display, value_size * 0.9f, ImVec2(s0.x + (slot_w - vs.x) * 0.5f, s0.y + (s1.y - s0.y - vs.y) * 0.5f),
                            waiting ? Rgb(kAccent, 1) : Rgb(text.empty() ? kAsh : kPaper, 1), shown);
            }
            continue;
        }
        const ImVec2 vs = display->CalcTextSizeA(value_size, FLT_MAX, 0, r.value.c_str());
        const float cx = value_x + value_w * 0.5f;
        if (r.can_change)
        {
            // The value's outer thirds step it back and forward (the arrows show on the selected row).
            hits.push_back({value_x, r0.y, value_x + value_w / 3.0f, r1.y, Port::MenuPointer::Kind::Decrease, i, 0});
            hits.push_back({value_x + value_w * 2.0f / 3.0f, r0.y, value_x + value_w, r1.y, Port::MenuPointer::Kind::Increase, i, 0});
        }
        dl->AddText(display, value_size, ImVec2(cx - vs.x * 0.5f, ty),
                    greyed ? Rgb(0x888888, 0.7f) : Rgb(selected ? 0xFFFFFF : 0xB9B8B0, 1), r.value.c_str());
        if (selected && r.can_change)
        {
            const float ay = r0.y + (r1.y - r0.y) * 0.5f, a = 7.0f * scale;
            const float lx = value_x + 8.0f * scale, rx = value_x + value_w - 8.0f * scale;
            dl->AddTriangleFilled(ImVec2(lx, ay), ImVec2(lx + a, ay - a), ImVec2(lx + a, ay + a), Rgb(kAccent, 1));
            dl->AddTriangleFilled(ImVec2(rx, ay), ImVec2(rx - a, ay - a), ImVec2(rx - a, ay + a), Rgb(kAccent, 1));
        }
    }
    if (count > visible)
    {
        const float top = y, bottom = y + float(visible) * row_h;
        const float bar0 = top + (bottom - top) * float(m_first) / float(count);
        const float bar1 = top + (bottom - top) * float(m_first + visible) / float(count);
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, top), ImVec2(p1.x - m * 0.5f + 2 * scale, bottom), Rgb(kSlate, 1));
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, bar0), ImVec2(p1.x - m * 0.5f + 2 * scale, bar1), Rgb(kAccent, 0.9f));
    }

    // Footer: description, last change, keys.
    const float fy = p1.y - footer;
    dl->AddLine(ImVec2(p0.x + m, fy), ImVec2(p1.x - m, fy), Rgb(kSlate, 1), 1.0f * scale);
    dl->AddText(mono, 16.5f * scale, ImVec2(p0.x + m, fy + 10.0f * scale), Rgb(0xCCCCCC, 1), v.help.c_str(), nullptr, w - 2 * m);
    if (!v.status.empty())
        dl->AddText(mono, 15.5f * scale, ImVec2(p0.x + m, fy + 50.0f * scale), Rgb(kAccent, 1), v.status.c_str());
    dl->AddText(mono, 14.5f * scale, ImVec2(p0.x + m, p1.y - 32.0f * scale), Rgb(kAsh, 0.9f),
                v.capturing ? "PRESS THE KEY OR MOUSE BUTTON    ESC  B: CANCEL"
                            : "UP/DOWN  POINT: SELECT    LEFT/RIGHT  ENTER  A  CLICK: CHANGE    BACKSPACE  X: UNBIND    ESC  B  RIGHT CLICK: CLOSE");
    dl->PopClipRect();
    Port::MenuPointer::SetHits(std::move(hits), io.DisplaySize.x, io.DisplaySize.y);
}
