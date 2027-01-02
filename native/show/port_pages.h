#pragma once
// The port's own pages over the whole picture: its settings (runtime/kernel/pc_settings.h) with F10, or Back and Start of a gamepad, and the list of achievements
// (runtime/kernel/achievement_list.h) with F4, or Back and the left stick. The same opens and closes each. The game stands still meanwhile.

#include <SDL3/SDL.h>

#include <string>

namespace Native::Show
{
    // Which pages there are: `list`: that of achievements, which needs their names
    void OfferPages(bool list);
    bool PageHears(SDL_Window* window, const SDL_Event& event); // whether the event was for a page, so that nobody else needs it
    void PageGoesOn(double now);            // in seconds: a direction that is held goes on and on, and what was asked for in the game's menus opens
    bool PageIsOpen();
    std::string WhyNot(const std::string& setting);             // why the native game cannot do that of graphics.ini and the other files, as the page says it; empty if it can
}
