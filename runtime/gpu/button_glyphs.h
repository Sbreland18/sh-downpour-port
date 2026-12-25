#pragma once
// PlayStation button prompts (ButtonPrompts, PC Settings > Controls).
//
// The title draws its controller prompts from 32 x 32 DXT5 pictures in GLOBAL\GLOBALB.BUN: white line
// drawings, with only the alpha telling the lines from the rest. (Its names for them are from another
// version of the game and do not say what is on them: B is TRIANGLE, Y is CIRCLE, LT is L1.) They are
// known by their identity (MaterialOverrides::Identity, the --dump-textures name), so nothing of the
// game's is needed here. While the PlayStation set is shown, the renderer uploads the picture drawn
// here in the place of each (CommandProcessor::BindTexture): the same lines, with the cross, circle,
// square and triangle in the ring, and L1, R1, L2 and R2 on the bumpers and triggers. The sticks and
// the D-pad look alike on both controllers and stay as they are.

#include "material_overrides.h"
#include "rhi.h"

#include <cstdint>
#include <map>
#include <vector>

class ButtonGlyphs
{
public:
    enum class Set
    {
        Xbox,       // the title's own pictures
        PlayStation // drawn by Draw
    };
    enum class Kind
    {
        Cross, Circle, Square, Triangle, // A, B, X, Y
        L1, R1, L2, R2                   // LB, RB, LT, RT
    };
    static constexpr uint32_t kSize = 128; // of the pictures drawn here, each side

    // The prompt that the picture with this identity is, or false.
    static bool Match(uint64_t identity, Kind& kind);
    // Its PlayStation version, as a replacement texture (made on first use, then kept).
    const MaterialOverrides::Image& PlayStation(Kind kind);
    // The drawing: kSize x kSize alpha values.
    static std::vector<uint8_t> Draw(Kind kind);

    static const char* Name(Kind kind);
    static const char* Name(Set set) { return set == Set::PlayStation ? "PlayStation" : "Xbox"; }

private:
    std::map<Kind, MaterialOverrides::Image> m_made;
};
