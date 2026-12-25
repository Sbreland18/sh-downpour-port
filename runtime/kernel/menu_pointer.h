#pragma once
// Mouse pointing in the port's own panels (PC Settings, the achievement list; owner request,
// docs/phase5-rt.md milestone 3). The GPU thread, as it draws a panel, records the rectangles
// the mouse can point at; the host main thread looks the cursor up among them.

#include <cstdint>
#include <vector>

namespace Port::MenuPointer
{
    enum class Kind : uint8_t
    {
        Page,     // a page tab (index: the page)
        Row,      // a setting's row (index: the row)
        Slot,     // a binding row's input slot (index: the row, slot: 0 or 1)
        Decrease, // a value's left arrow (index: the row)
        Increase, // a value's right arrow (index: the row)
        ListRow,  // an achievement in the list (index: its position)
    };
    struct Hit
    {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // display pixels
        Kind kind = Kind::Row;
        int index = 0, slot = 0;
    };

    // GPU thread: the panel drawn this frame and its rectangles, in a display of w x h pixels.
    void SetHits(std::vector<Hit> hits, float display_w, float display_h);
    // GPU thread: no panel is drawn (nothing to point at).
    void Clear();
    // Main thread: the hit under the cursor, given as fractions (0..1) of the window. Later
    // hits (drawn on top, e.g. arrows over their row) win.
    bool Find(float fx, float fy, Hit& out);
}
