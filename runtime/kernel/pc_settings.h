#pragma once
// The PC Settings page (Phase 4 milestone 8): the port's own settings, opened from the game's
// main and pause menus (patches/downpour/menu_rows.cpp, graphics.ini PcSettingsInOptions),
// with F10 or Back+Start, and drawn by the
// overlay (runtime/gpu/achievement_popup.h, PcSettingsPanel) in the style of the game's menus.
// Seven pages: Display, Graphics (with the preset), Ray Tracing (ray tracing, denoisers, DXR 1.2,
// neural rendering, mod packs), Effects, Audio, Controls (mouse, gamepad and every key binding)
// and Achievements. A change is saved at once to graphics.ini (Port::SetConfigValue),
// bindings.ini or audio.ini (Port::SetOwnedSetting); rows the game reads only at start say so.
// While the page is open the world stands still (Kernel::SetClocksStopped) and the title sees
// idle pads, as with the achievement list.
//
// Threads: the host main thread (host_input.cpp) opens it, moves through it and changes values;
// the GPU thread draws a snapshot. Opening is also requested from a guest thread (the Options
// row), which only sets a flag the main thread takes.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Port::PcSettings
{
    enum class Nav
    {
        Up,
        Down,
        Left,     // previous value (a binding row: the first input slot)
        Right,    // next value (a binding row: the second input slot)
        Accept,   // next value; on a binding row, wait for a key or mouse button
        Back,     // close (while waiting for a key: stop waiting)
        PrevPage,
        NextPage,
        Clear,    // a binding row: unbind the selected slot
    };

    // Once at start: what may not be interrupted by the page (Photo Mode), and what stops the world while it is open.
    void SetWorld(bool (*busy)(), void (*stop)(bool));
    // Any thread: open the page at the next main-thread update (TakeOpenRequest).
    void RequestOpen();
    // Main thread: true once for each request.
    bool TakeOpenRequest();
    void Open();
    void Close();
    bool IsOpen();
    void Navigate(Nav nav);
    // Main thread, the mouse (runtime/kernel/menu_pointer.h): point at row `row` of the page
    // shown (slot: a binding's input 0 or 1, or -1 to keep it); section titles are ignored.
    // False if nothing changed or it cannot be pointed at (also while waiting for a key).
    bool Point(int row, int slot);
    // Main thread, the mouse: show page `page`.
    void ShowPage(int page);
    // Waiting for the key or mouse button of a binding.
    bool Capturing();
    // Main thread, while Capturing: the input pressed (an SDL scancode, or mouse button 1-5).
    void Capture(bool mouse, uint32_t code, const std::string& name);

    struct RowView
    {
        std::string label, value, value2; // value2: a binding row's second input
        bool header = false;              // a section title, not selectable
        bool binding = false;
        bool restart = false;             // the game reads it at start
        bool can_change = true;           // more than one value to choose, and available
        std::string reason;               // why it cannot be changed now (greyed out), "" if it can
    };
    struct View
    {
        std::vector<std::string> pages;
        int page = 0;
        std::vector<RowView> rows;
        int selected = 0;
        int slot = 0; // a binding row's selected input (0 or 1)
        bool capturing = false;
        std::string help;   // the selected row's description
        std::string status; // the last change ("Saved to graphics.ini", or why it was refused)
        std::string title;  // the header: the game's name, "// PC PORT"
    };
    // GPU thread.
    View Snapshot();
    // The renderer, once its device is made: why a setting cannot be used on this GPU or backend
    // ("" if it can), by its name in graphics.ini, bindings.ini or audio.ini. Such rows are shown greyed out with the reason.
    void SetCapsReason(std::function<std::string(const char* key)> reason);
}
