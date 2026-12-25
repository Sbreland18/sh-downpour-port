// Achievement pop-up (see achievement_popup.h).
#include "achievement_popup.h"
#include "menu_pointer.h"

#include "../audio/ui_sound.h"
#include "achievement_list.h"
#include "achievements.h"
#include "log.h"
#include "pc_settings.h"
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

namespace
{
    constexpr double kGrow = 0.35, kOpen = 0.40, kClose = 0.50; // seconds (kDuration in the header)
    constexpr int kIconSize = 64, kAtlasColumns = 8;

    constexpr ImU32 Rgb(uint32_t rgb, float alpha)
    {
        return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, int(alpha * 255.0f + 0.5f));
    }
    // The title's own menus: near-black panels hatched with diagonal stripes, grey frames, white
    // corner brackets, and orange for what is selected.
    constexpr uint32_t kPanelTop = 0x1B1B19, kPanelBottom = 0x0B0B0A, kSlate = 0x4A4A44, kOrange = 0xE59A1C, kPaper = 0xF2F1EC,
                       kAsh = 0x9C9B93;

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

    // A panel's background, clipped to it: the dark gradient and the diagonal stripes.
    void DrawPanel(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float scale, float alpha)
    {
        dl->AddRectFilledMultiColor(p0, p1, Rgb(kPanelTop, 0.95f * alpha), Rgb(kPanelTop, 0.95f * alpha), Rgb(kPanelBottom, 0.97f * alpha),
                                    Rgb(kPanelBottom, 0.97f * alpha));
        const float h = p1.y - p0.y, step = 12.0f * scale;
        dl->PushClipRect(p0, p1, true);
        for (float x = p0.x - h; x < p1.x; x += step)
            dl->AddLine(ImVec2(x, p1.y), ImVec2(x + h, p0.y), IM_COL32(255, 255, 255, int(7 * alpha)), step * 0.45f);
        dl->PopClipRect();
    }

    // A bar of bold diagonal stripes, as at the top and bottom of the title's lists.
    void DrawStripes(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float scale)
    {
        dl->AddRectFilled(p0, p1, Rgb(kPanelBottom, 1));
        const float h = p1.y - p0.y, step = 14.0f * scale;
        dl->PushClipRect(p0, p1, true);
        for (float x = p0.x - h; x < p1.x; x += step)
            dl->AddLine(ImVec2(x, p1.y), ImVec2(x + h, p0.y), Rgb(kSlate, 1), step * 0.4f);
        dl->PopClipRect();
    }

    // The four corner brackets the title puts around a dialog (white) and a selection (orange).
    void DrawBrackets(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float arm, float thickness, ImU32 colour)
    {
        const float xs[2] = {p0.x, p1.x}, ys[2] = {p0.y, p1.y};
        for (int i = 0; i < 4; i++)
        {
            const float x = xs[i & 1], y = ys[i >> 1], dx = (i & 1) != 0 ? -arm : arm, dy = (i >> 1) != 0 ? -arm : arm;
            const ImVec2 bracket[3] = {{x + dx, y}, {x, y}, {x, y + dy}};
            dl->AddPolyline(bracket, 3, colour, ImDrawFlags_None, thickness);
        }
    }

    // The selected row: an orange tint that deepens downwards, in orange brackets.
    void DrawSelection(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float scale)
    {
        dl->AddRectFilledMultiColor(p0, p1, Rgb(kOrange, 0.12f), Rgb(kOrange, 0.12f), Rgb(kOrange, 0.42f), Rgb(kOrange, 0.42f));
        DrawBrackets(dl, p0, p1, 10.0f * scale, 2.0f * scale, Rgb(kOrange, 1));
    }

    // For an achievement with no icon: a chequered flag.
    void DrawBadge(ImDrawList* dl, ImVec2 p0, float size, float alpha)
    {
        dl->AddRectFilled(p0, ImVec2(p0.x + size, p0.y + size), Rgb(kPanelTop, alpha));
        const float cell = size * 0.15f, x0 = p0.x + size * 0.2f, y0 = p0.y + size * 0.27f;
        for (int row = 0; row < 3; row++)
            for (int column = 0; column < 4; column++)
                if (((row + column) & 1) == 0)
                    dl->AddRectFilled(ImVec2(x0 + float(column) * cell, y0 + float(row) * cell),
                                      ImVec2(x0 + float(column + 1) * cell, y0 + float(row + 1) * cell), Rgb(kPaper, alpha));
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
    m_display = LoadFont({"C:\\Windows\\Fonts\\bahnschrift.ttf", "C:\\Windows\\Fonts\\arialn.ttf"}, "display");
    m_mono = LoadFont({"C:\\Windows\\Fonts\\consola.ttf", "C:\\Windows\\Fonts\\cour.ttf"}, "monospace");
#else
    m_display = LoadFont({"/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf",
                          "/usr/share/fonts/TTF/DejaVuSansCondensed.ttf"},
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
    DrawPanel(dl, p0, p1, scale, a);
    dl->PushClipRect(p0, p1, true);

    // The icon, in an orange frame.
    const float ix = x + pad, iy = y + pad;
    const float grown = icon * (0.7f + 0.3f * grow);
    const ImVec2 i0(ix + (icon - grown) * 0.5f, iy + (icon - grown) * 0.5f), i1(i0.x + grown, i0.y + grown);
    dl->AddRect(ImVec2(i0.x - 2 * scale, i0.y - 2 * scale), ImVec2(i1.x + 2 * scale, i1.y + 2 * scale), Rgb(kOrange, 0.85f * a),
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
        // Gamerscore at the right: "50 G" in orange.
        char score[16];
        snprintf(score, sizeof(score), "%u G", unsigned(info.gamerscore));
        const float score_size = 24.0f * scale;
        const ImVec2 ss = display->CalcTextSizeA(score_size, FLT_MAX, 0, score);
        dl->AddText(display, score_size, ImVec2(right_edge - ss.x, y + pad - 1.0f * scale), Rgb(kOrange, ta), score);
        // Heading, letter-spaced, in orange.
        const char* heading = "ACHIEVEMENT UNLOCKED";
        const float heading_size = 14.0f * scale;
        float hx = tx;
        for (const char* c = heading; *c != 0; c++)
        {
            const char ch[2] = {*c, 0};
            dl->AddText(display, heading_size, ImVec2(hx, y + pad - 2.0f * scale), Rgb(kOrange, ta), ch);
            hx += display->CalcTextSizeA(heading_size, FLT_MAX, 0, ch).x + 1.6f * scale;
        }
        // Title (off-white) and description (monospace, ash grey), clipped at the score.
        const float text_width = right_edge - ss.x - 12.0f * scale - tx;
        dl->PushClipRect(ImVec2(tx, y), ImVec2(right_edge - ss.x - 8.0f * scale, p1.y), true);
        dl->AddText(display, 24.0f * scale, ImVec2(tx, y + pad + 14.0f * scale), Rgb(kPaper, ta), info.name.c_str());
        const std::string& desc = info.unlocked_desc.empty() ? info.locked_desc : info.unlocked_desc;
        dl->AddText(mono, 14.0f * scale, ImVec2(tx, y + pad + 42.0f * scale), Rgb(kAsh, ta), desc.c_str(), nullptr, text_width);
        dl->PopClipRect();
    }
    dl->PopClipRect();
    dl->AddRect(p0, p1, Rgb(kSlate, a), 0, 0, 1.5f * scale);
    const float out = 4.0f * scale;
    DrawBrackets(dl, ImVec2(p0.x - out, p0.y - out), ImVec2(p1.x + out, p1.y + out), 14.0f * scale, 2.0f * scale, Rgb(kPaper, a));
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
    const float bar = 12.0f * scale;
    DrawStripes(dl, p0, ImVec2(p1.x, p0.y + bar), scale);
    DrawStripes(dl, ImVec2(p0.x, p1.y - bar), p1, scale);

    // Header: the title, the totals.
    const float m = 28.0f * scale;
    float y = p0.y + m;
    dl->AddText(mono, 14.0f * scale, ImVec2(p0.x + m, y), Rgb(kAsh, 1), DOWNPOUR_GAME_TITLE);
    {
        // Where else it opens from, so the shortcut is learnt.
        const char* hint = "OPEN ANY TIME: F4  /  BACK + L3";
        const ImVec2 hs = mono->CalcTextSizeA(14.0f * scale, FLT_MAX, 0, hint);
        dl->AddText(mono, 14.0f * scale, ImVec2(p1.x - m - hs.x, y), Rgb(kOrange, 0.85f), hint);
    }
    y += 24.0f * scale;
    const char* tab = "ACHIEVEMENTS";
    const float tab_size = 30.0f * scale;
    const ImVec2 ts = display->CalcTextSizeA(tab_size, FLT_MAX, 0, tab);
    dl->AddText(display, tab_size, ImVec2(p0.x + m, y), Rgb(kPaper, 1), tab);
    dl->AddLine(ImVec2(p0.x + m, y + ts.y + 4 * scale), ImVec2(p0.x + m + ts.x, y + ts.y + 4 * scale), Rgb(kOrange, 1),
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
    dl->AddText(mono, 16.0f * scale, ImVec2(p1.x - m - tt.x, y + ts.y - tt.y), Rgb(kOrange, 1), totals);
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
                        Rgb(kOrange, 0.85f), 0, 0, 1.5f * scale);
        const float tx = i1.x + 16 * scale;
        char score[16];
        snprintf(score, sizeof(score), "%u G", unsigned(a.gamerscore));
        const ImVec2 ss = display->CalcTextSizeA(22.0f * scale, FLT_MAX, 0, score);
        dl->AddText(display, 22.0f * scale, ImVec2(r1.x - 10 * scale - ss.x, r0.y + 10 * scale), Rgb(got ? kOrange : kAsh, got ? 1 : 0.6f),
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
        const ImVec2 st = mono->CalcTextSizeA(13.0f * scale, FLT_MAX, 0, stamp);
        dl->AddText(mono, 13.0f * scale, ImVec2(r1.x - 10 * scale - st.x, r0.y + 42 * scale), Rgb(got ? 0xCCCCCC : kAsh, 0.9f), stamp);
        const float text_right = r1.x - 20 * scale - std::max(ss.x, st.x);
        dl->PushClipRect(ImVec2(tx, r0.y), ImVec2(text_right, r1.y), true);
        dl->AddText(display, 22.0f * scale, ImVec2(tx, r0.y + 10 * scale), Rgb(kPaper, got ? 1.0f : 0.6f), a.name.c_str());
        const std::string& desc = got ? a.unlocked_desc : (a.locked_desc.empty() ? std::string("Locked") : a.locked_desc);
        dl->AddText(mono, 14.0f * scale, ImVec2(tx, r0.y + 42 * scale), Rgb(kAsh, got ? 1.0f : 0.7f), desc.c_str(), nullptr,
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
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, bar0), ImVec2(p1.x - m * 0.5f + 2 * scale, bar1), Rgb(kOrange, 0.9f));
    }
    dl->AddText(mono, 13.0f * scale, ImVec2(p0.x + m, p1.y - footer), Rgb(kAsh, 0.9f),
                "UP/DOWN  D-PAD  WHEEL  POINT: SELECT    PGUP/PGDN  LB/RB: PAGE    F4  ESC  B  RIGHT CLICK: CLOSE");
    dl->PopClipRect();
    Port::MenuPointer::SetHits(std::move(hits), io.DisplaySize.x, io.DisplaySize.y);
    dl->AddRect(p0, p1, Rgb(kSlate, 1), 0, 0, 2.0f * scale);
    const float out = 6.0f * scale;
    DrawBrackets(dl, ImVec2(p0.x - out, p0.y - out), ImVec2(p1.x + out, p1.y + out), 20.0f * scale, 3.0f * scale, Rgb(kPaper, 1));
}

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

    dl->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 160));
    const float h = std::min(io.DisplaySize.y * 0.88f, 920.0f * scale);
    const float w = std::min(io.DisplaySize.x * 0.9f, 1200.0f * scale);
    const ImVec2 p0((io.DisplaySize.x - w) * 0.5f, (io.DisplaySize.y - h) * 0.5f), p1(p0.x + w, p0.y + h);
    DrawPanel(dl, p0, p1, scale, 1.0f);
    dl->PushClipRect(p0, p1, true);
    const float bar = 12.0f * scale;
    DrawStripes(dl, p0, ImVec2(p1.x, p0.y + bar), scale);
    DrawStripes(dl, ImVec2(p0.x, p1.y - bar), p1, scale);

    // Header and page strip. hits: what the mouse can point at (menu_pointer.h).
    std::vector<Port::MenuPointer::Hit> hits;
    const float m = 28.0f * scale;
    float y = p0.y + m;
    dl->AddText(mono, 14.0f * scale, ImVec2(p0.x + m, y), Rgb(kAsh, 1), v.title.c_str());
    {
        const char* hint = "SAVED AS YOU CHANGE THEM";
        const ImVec2 hs = mono->CalcTextSizeA(14.0f * scale, FLT_MAX, 0, hint);
        dl->AddText(mono, 14.0f * scale, ImVec2(p1.x - m - hs.x, y), Rgb(kOrange, 0.85f), hint);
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
                                  Rgb(kOrange, 0.35f));
                dl->AddLine(ImVec2(x - 10 * scale, y + s.y + 4 * scale), ImVec2(x + s.x + 10 * scale, y + s.y + 4 * scale),
                            Rgb(kOrange, 1), 2.0f * scale);
            }
            dl->AddText(display, tab_size, ImVec2(x, y), on ? Rgb(kPaper, 1) : Rgb(0xCCCCCC, 0.6f), v.pages[i].c_str());
            hits.push_back({x - 10 * scale, y - 4 * scale, x + s.x + 10 * scale, y + s.y + 4 * scale, Port::MenuPointer::Kind::Page, int(i), 0});
            x += s.x + 34.0f * scale;
        }
        const char* keys = "Q / E  LB / RB";
        const ImVec2 ks = mono->CalcTextSizeA(13.0f * scale, FLT_MAX, 0, keys);
        dl->AddText(mono, 13.0f * scale, ImVec2(p1.x - m - ks.x, y + 6 * scale), Rgb(kAsh, 0.9f), keys);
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
            dl->AddText(mono, 15.0f * scale, ImVec2(r0.x, r1.y - 20.0f * scale), Rgb(kOrange, 1), r.label.c_str());
            dl->AddLine(ImVec2(r0.x, r1.y), ImVec2(r1.x, r1.y), Rgb(kOrange, 0.4f), 1.0f * scale);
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
            dl->AddText(mono, 12.0f * scale, ImVec2(lx, ty + 6.0f * scale), greyed ? Rgb(kOrange, 0.8f) : Rgb(kAsh, 0.8f),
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
                    dl->AddRect(s0, s1, Rgb(kOrange, 1), 0, 0, 1.5f * scale);
                const char* shown = waiting ? "PRESS A KEY" : text.empty() ? "-" : text.c_str();
                const ImVec2 vs = display->CalcTextSizeA(value_size * 0.9f, FLT_MAX, 0, shown);
                dl->AddText(display, value_size * 0.9f, ImVec2(s0.x + (slot_w - vs.x) * 0.5f, s0.y + (s1.y - s0.y - vs.y) * 0.5f),
                            waiting ? Rgb(kOrange, 1) : Rgb(text.empty() ? kAsh : kPaper, 1), shown);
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
            dl->AddTriangleFilled(ImVec2(lx, ay), ImVec2(lx + a, ay - a), ImVec2(lx + a, ay + a), Rgb(kOrange, 1));
            dl->AddTriangleFilled(ImVec2(rx, ay), ImVec2(rx - a, ay - a), ImVec2(rx - a, ay + a), Rgb(kOrange, 1));
        }
    }
    if (count > visible)
    {
        const float top = y, bottom = y + float(visible) * row_h;
        const float bar0 = top + (bottom - top) * float(m_first) / float(count);
        const float bar1 = top + (bottom - top) * float(m_first + visible) / float(count);
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, top), ImVec2(p1.x - m * 0.5f + 2 * scale, bottom), Rgb(kSlate, 1));
        dl->AddRectFilled(ImVec2(p1.x - m * 0.5f - 2 * scale, bar0), ImVec2(p1.x - m * 0.5f + 2 * scale, bar1), Rgb(kOrange, 0.9f));
    }

    // Footer: description, last change, keys.
    const float fy = p1.y - footer;
    dl->AddLine(ImVec2(p0.x + m, fy), ImVec2(p1.x - m, fy), Rgb(kSlate, 1), 1.0f * scale);
    dl->AddText(mono, 15.0f * scale, ImVec2(p0.x + m, fy + 10.0f * scale), Rgb(0xCCCCCC, 1), v.help.c_str(), nullptr, w - 2 * m);
    if (!v.status.empty())
        dl->AddText(mono, 14.0f * scale, ImVec2(p0.x + m, fy + 50.0f * scale), Rgb(kOrange, 1), v.status.c_str());
    dl->AddText(mono, 13.0f * scale, ImVec2(p0.x + m, p1.y - 32.0f * scale), Rgb(kAsh, 0.9f),
                v.capturing ? "PRESS THE KEY OR MOUSE BUTTON    ESC  B: CANCEL"
                            : "UP/DOWN  POINT: SELECT    LEFT/RIGHT  ENTER  A  CLICK: CHANGE    BACKSPACE  X: UNBIND    ESC  B  RIGHT CLICK: CLOSE");
    dl->PopClipRect();
    Port::MenuPointer::SetHits(std::move(hits), io.DisplaySize.x, io.DisplaySize.y);
    dl->AddRect(p0, p1, Rgb(kSlate, 1), 0, 0, 2.0f * scale);
    const float out = 6.0f * scale;
    DrawBrackets(dl, ImVec2(p0.x - out, p0.y - out), ImVec2(p1.x + out, p1.y + out), 20.0f * scale, 3.0f * scale, Rgb(kPaper, 1));
}
