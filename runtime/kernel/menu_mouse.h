#pragma once
// The mouse in the game's own Scaleform menus (main menu, pause, Options, the multiplayer
// screens; owner request after Phase 7, docs/phase5-rt.md milestone 13).
//
// The host main thread (runtime/input) records the free cursor, in the game's back-buffer
// pixels, and the left button. The game's UI thread hands them to the Scaleform movies as they
// advance (patches/menu_mouse.cpp). The menus' own routine, added to their ActionScript by the
// same patch, reports each frame that a menu is up (Heartbeat), which frees the cursor.

#include <array>
#include <cstdint>

namespace Port::MenuMouse
{
    // bindings.ini MenuMouse (default on).
    bool Enabled();
    void SetEnabled(bool on);

    // Main thread: the cursor moved to back-buffer pixel (x, y); the left button went down / up.
    void Move(int32_t x, int32_t y);
    void Button(bool down);

    // UI thread: a menu is up this frame (the menus' routine, through its trace output).
    void Heartbeat();
    // UI thread: the menus' routine reports, each frame, whether the cursor is on a row; the
    // first report after a left press was handed to a movie decides whether it clicked a row.
    // Main thread: take that click (once), to press A for the player. Returns true for a click.
    bool Report(bool on_row);
    bool TakeClick();
    // Any thread: a menu reported itself within the last quarter second.
    bool MenuUp();

    // UI thread: the events not yet given to the movie `wrapper` (one of the game's Scaleform
    // movie objects), oldest first. kind 0 move, 1 button down, 2 button up.
    struct Event
    {
        uint8_t kind = 0;
        int32_t x = 0, y = 0;
    };
    // Up to `max` events for `wrapper`, ending at the first button change; returns how many
    // were written.
    uint32_t Take(uint32_t wrapper, Event* out, uint32_t max);
    // UI thread: the cursor's last place; false if it has not moved yet.
    bool LastMove(Event& out);

    // The surface in the 3D scene the main menu is shown on, as last drawn. Rows of a 3x3 matrix: a place on
    // the screen (x and y from -1 to 1, y up, 1) to the menu's picture (u w, v w, w), 0 to 1.
    // The GPU thread sets it, the UI thread asks; false if it was not drawn in the last quarter second.
    using Surface = std::array<float, 9>;
    void SetSurface(const Surface& to_picture);
    bool GetSurface(Surface& to_picture);
}
