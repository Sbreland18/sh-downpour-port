#pragma once
// The port's changes to the title's own films of the interface, as bytes in memory: the rows PC SETTINGS,
// ACHIEVEMENTS and QUIT in its menus, and larger subtitles. A film is known by a hash of its bytes, and one
// that differs is left as it is. For the playable port (patches/downpour/menu_rows.cpp) and the native game.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Port::MenuFilms
{
    using Bytes = std::vector<uint8_t>;

    // Another number for each film and way in which the settings have it changed; 0: it stays as it is.
    uint64_t Known(const uint8_t* data, size_t size);
    // The changed film; nothing if it stays as it is. `list`: whether there is a list of achievements.
    std::optional<Bytes> Edit(const uint8_t* data, size_t size, bool list);
    // Pointing at a button selects it, as pressing it does. Whether the film has the title's buttons.
    bool SelectOnRollOver(uint8_t* data, size_t size);
    // What a new row asks the title's Translate for, in a text that has its key in it: the row's name in
    // the title's language, or "" after the page was asked for. Nothing if the key is not the port's.
    std::optional<std::u16string> Answer(const std::string& text);
}
