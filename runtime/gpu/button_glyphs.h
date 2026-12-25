#pragma once
// Button prompts for other inputs (ButtonPrompts, PC Settings > Controls).
//
// The title's prompts are 64 x 64 DXT5 pictures in Startup_INT.xxx (InputIconResources_Xenon and its Bitmaps
// group): A, B, X, Y, the bumpers, triggers, Back, Start, the D-pad's directions and the sticks'. They are known
// by their identity (MaterialOverrides::Identity), so nothing of the game's is needed here. While another set
// is shown, the renderer uploads the picture drawn here in the place of each (CommandProcessor::BindTexture):
//   PlayStation  the cross, circle, square and triangle, L1, R1, L2, R2, SELECT and START
//   Keyboard     the key or mouse button that is bound to the control (Port::SetPromptLabels), as a key cap
// The letters come from a font of the system; without one the title's pictures stay.

#include "material_overrides.h"
#include "rhi.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class ButtonGlyphs
{
public:
    enum class Set
    {
        Xbox, // the title's own pictures
        PlayStation,
        Keyboard
    };
    enum class Kind
    {
        A, B, X, Y, LB, RB, LT, RT, Back, Start, DpadUp, DpadDown, DpadLeft, DpadRight,
        LeftStick, LeftUp, LeftDown, LeftLeft, LeftRight, LeftUpDown, LeftShake,
        RightStick, RightUp, RightDown, RightLeft, RightRight, RightUpDown, RightShake,
        Count
    };
    // Names of the bound inputs ("E", "Left Shift", "Mouse Left"), by control name as in bindings.ini.
    using Labels = std::map<std::string, std::string>;
    static constexpr uint32_t kSize = 128; // of the pictures drawn here, each side

    // The prompt that the picture with this identity is, or false.
    static bool Match(uint64_t identity, Kind& kind);
    // The picture for a set, made on first use and then kept; nullptr: the title's own stays.
    const MaterialOverrides::Image* Get(Set set, Kind kind);
    void SetLabels(Labels labels); // drops the keyboard pictures made so far
    // The drawing: kSize x kSize RGBA texels, or nothing.
    static std::vector<uint8_t> Draw(Set set, Kind kind, const Labels& labels);

    static const char* Name(Kind kind);
    static const char* Name(Set set);

private:
    std::map<std::pair<Set, Kind>, MaterialOverrides::Image> m_made;
    Labels m_labels;
};
