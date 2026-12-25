#pragma once
// Achievement pop-up: when an
// achievement unlocks (runtime/kernel/achievements.h), a toast in the Xbox 360's manner, drawn
// with the overlay's Dear ImGui context (perf_overlay.h):
//   - the icon square fades and grows in (0.35 s), the panel opens out from it (0.4 s),
//     stays (4.75 s), then closes back and fades (0.5 s); queued unlocks follow one another;
//   - the achievement's icon from the title's XDBF (a chequered flag, drawn here, if it
//     has none), "ACHIEVEMENT UNLOCKED", its title, its description and its Gamerscore;
//   - the look of the title's menus: a near-black panel hatched with diagonal stripes, white
//     corner brackets and orange accents, a condensed face for the heading and title and a
//     monospace face for the details (the
//     system's Bahnschrift and Consolas on Windows, DejaVu Sans Condensed and Mono on Linux,
//     Dear ImGui's own font if neither is there: no font is shipped);
//   - sized from the window's height (1.0 at 1080 lines), so 1080p, 4K and ultrawide match;
//     the corner or edge from graphics.ini AchievementPosition, inside a 5% margin;
//   - the chime (runtime/audio/ui_sound.h) as it starts, unless AchievementSound is off.
// AchievementPopups = off shows nothing (unlocks still happen and are kept).

#include "perf_overlay.h"

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

struct ImFont;
struct ImTextureData;

class AchievementPopup final : public OverlayPanel
{
public:
    AchievementPopup() = default;
    ~AchievementPopup() override;
    AchievementPopup(const AchievementPopup&) = delete;
    AchievementPopup& operator=(const AchievementPopup&) = delete;

    void OnContextCreated() override;
    bool Wanted(uint64_t now_ns) override;
    void Build(uint64_t now_ns) override;

    // The icon atlas and fonts, shared with the achievement list (F4).
    struct Icon
    {
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        bool valid = false;
    };
    Icon IconFor(uint16_t id) const;
    ImTextureData* Atlas() const { return m_atlas; }
    ImFont* DisplayFont() const { return m_display; }
    ImFont* MonoFont() const { return m_mono; }

    // Seconds the toast is on screen in all.
    static constexpr double kDuration = 6.0;

private:
    void BuildAtlas();

    std::deque<uint16_t> m_queue;
    uint16_t m_current = 0;
    uint64_t m_start_ns = 0;
    bool m_showing = false;
    ImTextureData* m_atlas = nullptr;
    std::map<uint16_t, Icon> m_icons;
    ImFont* m_display = nullptr;
    ImFont* m_mono = nullptr;
    bool m_context = false;
};

// The overlay's Achievements tab (runtime/kernel/achievement_list.h: F4 / Back + left stick
// click): a panel over the dimmed game with the
// earned count and Gamerscore, and one row per achievement in the title's order: icon (in
// grey while locked), title, description (the locked text, or "Locked", until earned),
// Gamerscore and the local date and time it was earned. The selected row is marked in orange
// and kept in view. Uses the pop-up's icons and fonts.
class AchievementList final : public OverlayPanel
{
public:
    explicit AchievementList(const AchievementPopup& popup) : m_popup(popup) {}
    bool Wanted(uint64_t now_ns) override;
    void Build(uint64_t now_ns) override;

private:
    const AchievementPopup& m_popup;
    int m_first = 0; // first row shown
};

// PC Settings (runtime/kernel/pc_settings.h), drawn like the achievement list: a page strip,
// one row per setting with its value between arrows (binding rows: two input slots), the
// selected row's description, the last change and the keys at the foot.
class PcSettingsPanel final : public OverlayPanel
{
public:
    explicit PcSettingsPanel(const AchievementPopup& popup) : m_popup(popup) {}
    bool Wanted(uint64_t now_ns) override;
    void Build(uint64_t now_ns) override;

private:
    const AchievementPopup& m_popup;
    int m_first = 0, m_page = -1;
};
