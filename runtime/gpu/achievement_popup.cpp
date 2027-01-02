// Achievement pop-up (see achievement_popup.h).
#include "achievement_popup.h"
#include "menu_pointer.h"

#include "../audio/ui_sound.h"
#include "achievement_list.h"
#include "achievements.h"
#include "log.h"
#include "panel_look.h"
#include "port_config.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <vector>

using namespace PanelLook;

namespace
{
    constexpr double kGrow = 0.35, kOpen = 0.40, kClose = 0.50; // seconds (kDuration in the header)
    constexpr int kIconSize = 64, kAtlasColumns = 8;

    double Seconds(uint64_t ns)
    {
        return double(ns) / 1e9;
    }
    float Smooth(double t)
    {
        t = std::clamp(t, 0.0, 1.0);
        return float(t * t * (3 - 2 * t));
    }

    // A face from the system's fonts: the first of `paths` that exists.
    ImFont* LoadFont(const std::vector<const char*>& paths, const char* role)
    {
        for (const char* path : paths)
        {
            std::error_code ec;
            if (!std::filesystem::exists(path, ec))
                continue;
            if (ImFont* font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 18.0f); font != nullptr)
            {
                LOG_GPU(INFO, "Achievement pop-up: %s face %s", role, path);
                return font;
            }
        }
        LOG_GPU(INFO, "Achievement pop-up: no system %s face found; using Dear ImGui's own", role);
        return nullptr;
    }

    // For an achievement with no icon: a drop of rain.
    void DrawBadge(ImDrawList* dl, ImVec2 p0, float size, float alpha)
    {
        dl->AddRectFilled(p0, ImVec2(p0.x + size, p0.y + size), Rgb(kPanel, alpha));
        const float cx = p0.x + size * 0.5f, cy = p0.y + size * 0.6f, r = size * 0.2f;
        dl->AddCircleFilled(ImVec2(cx, cy), r, Rgb(kAccent, alpha));
        dl->AddTriangleFilled(ImVec2(cx - r * 0.94f, cy - r * 0.34f), ImVec2(cx, p0.y + size * 0.16f), ImVec2(cx + r * 0.94f, cy - r * 0.34f), Rgb(kAccent, alpha));
    }
}

AchievementPopup::~AchievementPopup()
{
    if (m_atlas != nullptr)
    {
        if (m_context && ImGui::GetCurrentContext() != nullptr)
            ImGui::UnregisterUserTexture(m_atlas);
        IM_DELETE(m_atlas);
    }
}

void AchievementPopup::OnContextCreated()
{
    m_context = true;
    // Dear ImGui's own font stays the default (the performance overlay's): it is added first.
    if (ImGui::GetIO().Fonts->Fonts.empty())
        ImGui::GetIO().Fonts->AddFontDefault();
#ifdef _WIN32
    m_display = LoadFont({"C:\\Windows\\Fonts\\courbd.ttf", "C:\\Windows\\Fonts\\consolab.ttf"}, "display");
    m_mono = LoadFont({"C:\\Windows\\Fonts\\courbd.ttf", "C:\\Windows\\Fonts\\consolab.ttf"}, "monospace");
#else
    m_display = LoadFont({"/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
                          "/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf"},
                         "display");
    m_mono = LoadFont({"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", "/usr/share/fonts/TTF/DejaVuSansMono.ttf"},
                      "monospace");
#endif
    BuildAtlas();
}

void AchievementPopup::BuildAtlas()
{
    const std::vector<Achievements::Info> list = Achievements::List();
    if (list.empty())
        return;
    const int rows = int((list.size() + kAtlasColumns - 1) / kAtlasColumns);
    m_atlas = IM_NEW(ImTextureData)();
    m_atlas->Create(ImTextureFormat_RGBA32, kAtlasColumns * kIconSize, rows * kIconSize);
    std::memset(m_atlas->GetPixels(), 0, size_t(m_atlas->GetSizeInBytes()));
    size_t loaded = 0;
    for (size_t i = 0; i < list.size(); i++)
    {
        const Achievements::Info& a = list[i];
        if (a.image_png.empty())
            continue;
        SDL_IOStream* io = SDL_IOFromConstMem(a.image_png.data(), a.image_png.size());
        SDL_Surface* surface = io != nullptr ? SDL_LoadPNG_IO(io, true) : nullptr;
        SDL_Surface* rgba = surface != nullptr ? SDL_ConvertSurface(surface, SDL_PIXELFORMAT_ABGR8888) : nullptr;
        if (rgba != nullptr && rgba->w == kIconSize && rgba->h == kIconSize)
        {
            const int x = int(i % kAtlasColumns) * kIconSize, y = int(i / kAtlasColumns) * kIconSize;
            for (int row = 0; row < kIconSize; row++)
                std::memcpy(m_atlas->GetPixelsAt(x, y + row), static_cast<const uint8_t*>(rgba->pixels) + row * rgba->pitch,
                            size_t(kIconSize) * 4);
            Icon icon;
            icon.u0 = float(x) / float(m_atlas->Width);
            icon.v0 = float(y) / float(m_atlas->Height);
            icon.u1 = float(x + kIconSize) / float(m_atlas->Width);
            icon.v1 = float(y + kIconSize) / float(m_atlas->Height);
            icon.valid = true;
            m_icons[a.id] = icon;
            loaded++;
        }
        else
            LOG_GPU(WARN, "Achievement pop-up: icon of %u not read (%s); a chequered flag stands in", a.id,
                    rgba == nullptr ? SDL_GetError() : "not 64x64");
        SDL_DestroySurface(rgba);
        SDL_DestroySurface(surface);
    }
    m_atlas->UseColors = true;
    ImGui::RegisterUserTexture(m_atlas);
    LOG_GPU(INFO, "Achievement pop-up: %zu of %zu icons in a %dx%d atlas", loaded, list.size(), m_atlas->Width,
            m_atlas->Height);
}

AchievementPopup::Icon AchievementPopup::IconFor(uint16_t id) const
{
    const auto it = m_icons.find(id);
    return it != m_icons.end() ? it->second : Icon{};
}

bool AchievementPopup::Wanted(uint64_t now_ns)
{
    const Port::Config& c = Port::Config::Get();
    uint16_t id = 0;
    while (Achievements::PopUnlocked(id))
        if (c.achievement_popups)
            m_queue.push_back(id);
    if (m_showing && Seconds(now_ns - m_start_ns) >= kDuration)
        m_showing = false;
    if (!m_showing && !m_queue.empty() && c.achievement_popups)
    {
        m_current = m_queue.front();
        m_queue.pop_front();
        m_start_ns = now_ns;
        m_showing = true;
        if (c.achievement_sound)
            Audio::UiSound::Play(Audio::UiSound::Cue::Achievement);
    }
    if (!c.achievement_popups)
        m_queue.clear(), m_showing = false;
    return m_showing;
}

void AchievementPopup::Build(uint64_t now_ns)
{
    Achievements::Info info;
    if (!Achievements::Find(m_current, info))
        return;
    const ImGuiIO& io = ImGui::GetIO();
    // 1.0 at 1080 lines; not below 0.85, where the description would get too small to read.
    const float scale = std::max(0.85f, io.DisplaySize.y / 1080.0f);
    const double t = Seconds(now_ns - m_start_ns);

    // Timeline: icon in, panel open, hold, close and fade.
    const float grow = Smooth(t / kGrow);
    const float open = t < kDuration - kClose ? Smooth((t - kGrow) / kOpen) : 1.0f - Smooth((t - (kDuration - kClose)) / kClose);
    const float alpha = t < kDuration - kClose * 0.6 ? grow : 1.0f - Smooth((t - (kDuration - kClose * 0.6)) / (kClose * 0.6));

    const float height = 92.0f * scale, icon = 64.0f * scale, pad = (height - icon) * 0.5f;
    const float full_width = std::min(560.0f * scale, io.DisplaySize.x * 0.9f);
    const float width = height + (full_width - height) * open;

    // Position: the configured corner or edge, 5% in.
    using P = Port::Config::PopupPosition;
    const P where = Port::Config::Get().achievement_position;
    const float margin_x = io.DisplaySize.x * 0.05f, margin_y = io.DisplaySize.y * 0.05f;
    const bool top = where == P::TopLeft || where == P::TopCenter || where == P::TopRight;
    const bool left = where == P::BottomLeft || where == P::TopLeft;
    const bool right = where == P::BottomRight || where == P::TopRight;
    const float y = top ? margin_y : io.DisplaySize.y - margin_y - height;
    // Centred toasts open out both ways from the middle; corner toasts from their edge.
    const float x = left ? margin_x : right ? io.DisplaySize.x - margin_x - width : (io.DisplaySize.x - width) * 0.5f;
    const ImVec2 p0(x, y), p1(x + width, y + height);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float a = alpha;
    // Drop shadow / vignette around the panel.
    for (int i = 4; i >= 1; i--)
    {
        const float g = float(i) * 3.0f * scale;
        dl->AddRectFilled(ImVec2(p0.x - g, p0.y - g), ImVec2(p1.x + g, p1.y + g), IM_COL32(0, 0, 0, int(28 * a)),
                          (2.0f + g) * scale);
    }
    DrawPanel(dl, p0, p1, scale, a, 9.0f);
    dl->PushClipRect(p0, p1, true);

    // The icon, in a frame.
    const float ix = x + pad, iy = y + pad;
    const float grown = icon * (0.7f + 0.3f * grow);
    const ImVec2 i0(ix + (icon - grown) * 0.5f, iy + (icon - grown) * 0.5f), i1(i0.x + grown, i0.y + grown);
    dl->AddRect(ImVec2(i0.x - 2 * scale, i0.y - 2 * scale), ImVec2(i1.x + 2 * scale, i1.y + 2 * scale), Rgb(kAccent, 0.85f * a),
                0, 0, 1.5f * scale);
    if (const Icon ic = IconFor(info.id); ic.valid && m_atlas != nullptr)
        dl->AddImage(m_atlas->GetTexRef(), i0, i1, ImVec2(ic.u0, ic.v0), ImVec2(ic.u1, ic.v1), IM_COL32(255, 255, 255, int(255 * a)));
    else
        DrawBadge(dl, i0, grown, a);

    // Text, revealed as the panel opens.
    if (open > 0.05f)
    {
        const float ta = a * Smooth((open - 0.4f) / 0.6f);
        ImFont* display = m_display != nullptr ? m_display : ImGui::GetFont();
        ImFont* mono = m_mono != nullptr ? m_mono : ImGui::GetFont();
        const float tx = ix + icon + 16.0f * scale;
        const float right_edge = p1.x - pad;
        // Gamerscore at the right: "50 G" in blue.
        char score[16];
        snprintf(score, sizeof(score), "%u G", unsigned(info.gamerscore));
        const float score_size = 24.0f * scale;
        const ImVec2 ss = display->CalcTextSizeA(score_size, FLT_MAX, 0, score);
        dl->AddText(display, score_size, ImVec2(right_edge - ss.x, y + pad - 1.0f * scale), Rgb(kAccent, ta), score);
        // Heading, letter-spaced, in blue.
        const char* heading = "ACHIEVEMENT UNLOCKED";
        const float heading_size = 14.0f * scale;
        float hx = tx;
        for (const char* c = heading; *c != 0; c++)
        {
            const char ch[2] = {*c, 0};
            dl->AddText(display, heading_size, ImVec2(hx, y + pad - 2.0f * scale), Rgb(kAccent, ta), ch);
            hx += display->CalcTextSizeA(heading_size, FLT_MAX, 0, ch).x + 1.6f * scale;
        }
        // Title (off-white) and description (monospace, ash grey), clipped at the score.
        const float text_width = right_edge - ss.x - 12.0f * scale - tx;
        dl->PushClipRect(ImVec2(tx, y), ImVec2(right_edge - ss.x - 8.0f * scale, p1.y), true);
        dl->AddText(display, 24.0f * scale, ImVec2(tx, y + pad + 14.0f * scale), Rgb(kPaper, ta), info.name.c_str());
        const std::string& desc = info.unlocked_desc.empty() ? info.locked_desc : info.unlocked_desc;
        dl->AddText(mono, 15.5f * scale, ImVec2(tx, y + pad + 42.0f * scale), Rgb(kAsh, ta), desc.c_str(), nullptr, text_width);
        dl->PopClipRect();
    }
    dl->PopClipRect();
}

bool AchievementList::Wanted(uint64_t now_ns)
{
    (void)now_ns;
    return Port::AchievementList::IsOpen();
}

void AchievementList::Build(uint64_t now_ns)
{
    (void)now_ns;
    const std::vector<Achievements::Info> list = Achievements::List();
    const ImGuiIO& io = ImGui::GetIO();
    const float scale = std::max(0.85f, io.DisplaySize.y / 1080.0f);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* display = m_popup.DisplayFont() != nullptr ? m_popup.DisplayFont() : ImGui::GetFont();
    ImFont* mono = m_popup.MonoFont() != nullptr ? m_popup.MonoFont() : ImGui::GetFont();

    // The game dimmed behind a panel, centred.
    dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 150));
    const float h = std::min(io.DisplaySize.y * 0.86f, 900.0f * scale);
    const float w = std::min(io.DisplaySize.x * 0.9f, 1100.0f * scale);
    const ImVec2 p0((io.DisplaySize.x - w) * 0.5f, (io.DisplaySize.y - h) * 0.5f), p1(p0.x + w, p0.y + h);
    DrawPanel(dl, p0, p1, scale, 1.0f);
    dl->PushClipRect(p0, p1, true);

    // Header: the title, the totals.
    const float m = 28.0f * scale;
    float y = p0.y + m;
    dl->AddText(mono, 15.5f * scale, ImVec2(p0.x + m, y), Rgb(kAsh, 1), DOWNPOUR_GAME_TITLE);
    {
        // Where else it opens from, so the shortcut is learnt.
        const char* hint = "OPEN ANY TIME: F4  /  BACK + L3";
        const ImVec2 hs = mono->CalcTextSizeA(15.5f * scale, FLT_MAX, 0, hint);
        dl->AddText(mono, 15.5f * scale, ImVec2(p1.x - m - hs.x, y), Rgb(kAccent, 0.85f), hint);
    }
    y += 24.0f * scale;
    const char* tab = "ACHIEVEMENTS";
    const float tab_size = 30.0f * scale;
    const ImVec2 ts = display->CalcTextSizeA(tab_size, FLT_MAX, 0, tab);
    dl->AddText(display, tab_size, ImVec2(p0.x + m, y), Rgb(kPaper, 1), tab);
    dl->AddLine(ImVec2(p0.x + m, y + ts.y + 4 * scale), ImVec2(p0.x + m + ts.x, y + ts.y + 4 * scale), Rgb(kAccent, 1),
                2.0f * scale);
    size_t earned = 0;
    for (const Achievements::Info& a : list)
        earned += Achievements::UnlockTime(a.id) != 0 ? 1 : 0;
    char totals[96];
    const uint32_t offline = Achievements::OfflineGamerscore(), total = Achievements::TotalGamerscore();
    if (offline != total)
        snprintf(totals, sizeof(totals), "%zu / %zu EARNED    %u / %u G  (%u G OFFLINE)", earned, list.size(),
                 Achievements::EarnedGamerscore(), total, offline);
    else
        snprintf(totals, sizeof(totals), "%zu / %zu EARNED    %u / %u G", earned, list.size(), Achievements::EarnedGamerscore(), total);
    const ImVec2 tt = mono->CalcTextSizeA(16.0f * scale, FLT_MAX, 0, totals);
    dl->AddText(mono, 16.0f * scale, ImVec2(p1.x - m - tt.x, y + ts.y - tt.y), Rgb(kAccent, 1), totals);
    y += ts.y + 18.0f * scale;
    dl->AddLine(ImVec2(p0.x + m, y), ImVec2(p1.x - m, y), Rgb(kSlate, 1), 1.0f * scale);
    y += 10.0f * scale;

    // Rows.
    const float footer = 40.0f * scale;
    const float row_h = 80.0f * scale, icon = 64.0f * scale;
    const int visible = std::max(1, int((p1.y - footer - y) / row_h));
    const int count = int(list.size());
    int selected = std::clamp(Port::AchievementList::Selected(), 0, std::max(0, count - 1));
    Port::AchievementList::SetSelected(selected);
    if (selected < m_first)
        m_first = selected;
    if (selected >= m_first + visible)
        m_first = selected - visible + 1;
    m_first = std::clamp(m_first, 0, std::max(0, count - visible));
    std::vector<Port::MenuPointer::Hit> hits; // what the mouse can point at (menu_pointer.h)
    for (int i = m_first; i < std::min(count, m_first + visible); i++)
    {
        const Achievements::Info& a = list[size_t(i)];
        const uint64_t when = Achievements::UnlockTime(a.id);
        const bool got = when != 0;
        const ImVec2 r0(p0.x + m, y + float(i - m_first) * row_h), r1(p1.x - m, r0.y + row_h - 6.0f * scale);
        hits.push_back({r0.x, r0.y, r1.x, r1.y, Port::MenuPointer::Kind::ListRow, i, 0});
        if (i == selected)
        {
            DrawSelection(dl, r0, r1, scale);
        }
        const ImVec2 i0(r0.x + 8 * scale, r0.y + (r1.y - r0.y - icon) * 0.5f), i1(i0.x + icon, i0.y + icon);
        if (const AchievementPopup::Icon ic = m_popup.IconFor(a.id); ic.valid && m_popup.Atlas() != nullptr)
            dl->AddImage(m_popup.Atlas()->GetTexRef(), i0, i1, ImVec2(ic.u0, ic.v0), ImVec2(ic.u1, ic.v1),
                         got ? IM_COL32(255, 255, 255, 255) : IM_COL32(90, 95, 98, 200));
        else
            DrawBadge(dl, i0, icon, got ? 1.0f : 0.4f);
        if (got)
            dl->AddRect(ImVec2(i0.x - 2 * scale, i0.y - 2 * scale), ImVec2(i1.x + 2 * scale, i1.y + 2 * scale),
                        Rgb(kAccent, 0.85f), 0, 0, 1.5f * scale);
        const float tx = i1.x + 16 * scale;
        char score[16];
        snprintf(score, sizeof(score), "%u G", unsigned(a.gamerscore));
        const ImVec2 ss = display->CalcTextSizeA(22.0f * scale, FLT_MAX, 0, score);
        dl->AddText(display, 22.0f * scale, ImVec2(r1.x - 10 * scale - ss.x, r0.y + 10 * scale), Rgb(got ? kAccent : kAsh, got ? 1 : 0.6f),
                    score);
        char stamp[48] = "LOCKED";
        if (a.multiplayer)
            snprintf(stamp, sizeof(stamp), "MULTIPLAYER ONLY");
        if (got)
        {
            const std::time_t t = std::time_t(int64_t(when / 10'000'000ull) - 11'644'473'600ll);
            std::tm tm{};
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            std::strftime(stamp, sizeof(stamp), "EARNED %Y-%m-%d %H:%M", &tm);
        }
        const ImVec2 st = mono->CalcTextSizeA(14.5f * scale, FLT_MAX, 0, stamp);
        dl->AddText(mono, 14.5f * scale, ImVec2(r1.x - 10 * scale - st.x, r0.y + 42 * scale), Rgb(got ? 0xCCCCCC : kAsh, 0.9f), stamp);
        const float text_right = r1.x - 20 * scale - std::max(ss.x, st.x);
        dl->PushClipRect(ImVec2(tx, r0.y), ImVec2(text_right, r1.y), true);
        dl->AddText(display, 22.0f * scale, ImVec2(tx, r0.y + 10 * scale), Rgb(kPaper, got ? 1.0f : 0.6f), a.name.c_str());
        const std::string& desc = got ? a.unlocked_desc : (a.locked_desc.empty() ? std::string("Locked") : a.locked_desc);
        dl->AddText(mono, 15.5f * scale, ImVec2(tx, r0.y + 42 * scale), Rgb(kAsh, got ? 1.0f : 0.7f), desc.c_str(), nullptr,
                    text_right - tx);
        dl->PopClipRect();
    }
    if (count == 0)
        dl->AddText(mono, 16.0f * scale, ImVec2(p0.x + m, y), Rgb(kAsh, 1), "No achievement data in this copy of the game.");

    // Scroll bar and footer.
    if (count > visible)
    {
        const float top = y, bottom = y + float(visible) * row_h;
        const float bar0 = top + (bottom - top) * float(m_first) / float(count);
        const float bar1 = top + (bottom - top) * float(m_first + visible) / float(count);
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, top), ImVec2(p1.x - m * 0.5f + 2 * scale, bottom), Rgb(kSlate, 1));
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, bar0), ImVec2(p1.x - m * 0.5f + 2 * scale, bar1), Rgb(kAccent, 0.9f));
    }
    dl->AddText(mono, 14.5f * scale, ImVec2(p0.x + m, p1.y - footer), Rgb(kAsh, 0.9f),
                "UP/DOWN  D-PAD  WHEEL  POINT: SELECT    PGUP/PGDN  LB/RB: PAGE    F4  ESC  B  RIGHT CLICK: CLOSE");
    dl->PopClipRect();
    Port::MenuPointer::SetHits(std::move(hits), io.DisplaySize.x, io.DisplaySize.y);
}
