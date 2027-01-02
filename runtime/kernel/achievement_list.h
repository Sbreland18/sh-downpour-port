#pragma once
// The achievement list (CLAUDE.md §5.5 "Achievement Viewer"): F4, or a gamepad's Back + left
// stick click, opens the overlay's Achievements tab (runtime/gpu/achievement_popup.h,
// AchievementList) over the game: every achievement with its icon, title, description,
// Gamerscore and when it was earned. While it is open the world stands still as in Photo
// Mode (Kernel::SetClocksStopped) and the title sees idle pads; Up / Down, Page Up / Down,
// Home / End, the mouse wheel, the d-pad, the left stick and the bumpers move through it;
// F4, Escape or B close it. Not while Photo Mode is on.
//
// Threads: the host main thread (host_input.cpp) moves and toggles it; the GPU thread draws it.

#include <cstdint>

namespace Port::AchievementList
{
    // What it does to the world: `busy` tells whether it may not open now, `stop` lets the world stand still or go on. Without them only the list itself opens: the native program stops its game by itself.
    void SetWorld(bool (*busy)(), void (*stop)(bool));
    void RequestToggle();
    bool IsOpen();
    // Move the selection by `rows` (negative: up). Large values go to the ends.
    void Move(int rows);
    // The selected row; the GPU thread keeps it in range of the list.
    int Selected();
    void SetSelected(int row);
    // Opened by the title (XamShowAchievementsUI): opens the list unless it is already open or
    // Photo Mode is on (then false). on_closed runs once, on the thread that closes the list.
    bool OpenForTitle(void (*on_closed)());
}
