// The mouse in the title's own menus (bindings.ini MenuMouse): the row under the cursor is selected, a left
// click presses it. The right button and the wheel are the controller's B and up / down (runtime/input/host_input.cpp).
//
// The menus are Scaleform movies whose buttons take a mouse, as in the engine's PC version. sub_82985C68 advances
// the open movies, once a frame. They are two arrays in the engine's movie manager (the pointer at 0x837AA8F0):
//   82985C68 ... lwz r30,-22288(r10) / lwz r7,24(r30) / lwz r11,20(r30) / lwzx r31,r29,r11 / ...
//   lwz r11,160(r30) / lwz r11,156(r30) / lwzx r31,r29,r11 / ... / lwz r8,72(r31) (plays) /
//   lwz r3,52(r31) (its view) / li r5,2 / lwz r11,0(r3) / lwz r10,148(r11) / bctrl
// A movie that takes the player's input has +80 and +84 set, which the engine's own mouse code asks for:
//   829887D8 ... lwz r10,80(r11) / cmplwi cr6,r10,0 / beq / lwz r3,52(r11) / lwz r10,180(r11) / bctrl
//   82987260 ... lwz r10,84(r11) / cmplwi cr6,r10,0 / beq / lwz r3,52(r11) / lwz r10,180(r11) / bctrl
// Seen: both are 0 for the HUD and 1 for the main menu, its pages and the pause menu. The last such movie is the
// menu on top. (That code only looks at the first array, and all the title's movies are in the second.)
//
// The view (vtable 0x8206C5C0) gets events through sub_82EDC420, its function +180, as records of a type
// (1 move, 2 button down, 3 up), a size, x, y and wheel as floats, the button and the cursor's number:
//   lwz r11,0(r31) / ... / lfs f13,4(r31) / lfs f0,8(r31) / lwz r10,16(r31) / lwz r11,20(r31) /
//   lwz r10,2484(r30) / cmplw cr6,r11,r10 / bge cr6,0x82edc458
// so x is at +4 there: the record has no size. +2484 is the number of cursors, 0 on a console.
//
// x and y count in the movie's own picture, 1024x720, which holds a square stage (1920x1920). A movie is drawn
// into the picture at +96 of its object. Most share one, and the screen shows the middle 16:9 of it (the pause
// menu's "Resume" is 271 lines down the picture and 0.279 down the screen). The main menu and its pages have another, shown on a
// surface in the menu's 3D scene, which the camera moves over; the command processor follows that surface
// (CommandProcessor::NoteMenuSurface).

#include "menu_mouse.h"
#include "port_config.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <bit>

extern "C" void __imp__sub_82985C68(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_82EDC420(PPCContext& ctx, uint8_t* base);

namespace
{
    constexpr uint32_t kManager = 0x837AA8F0, kViewTable = 0x8206C5C0, kCursors = 2484;

    constexpr float kPictureWidth = 1024, kPictureHeight = 720;

    struct Menu
    {
        uint32_t view = 0;
        bool surface = false; // shown on a surface in the 3D scene
    };

    // The menu on top; view 0 if there is none.
    Menu TopMenu(uint8_t* base)
    {
        const uint32_t manager = PPC_LOAD_U32(kManager);
        uint32_t top = 0, picture = 0, screen = 0; // the first movie, the one behind the menus, is always a flat one
        for (uint32_t list : {20u, 156u})
            for (uint32_t i = 0; manager != 0 && i < PPC_LOAD_U32(manager + list + 4); i++)
            {
                const uint32_t movie = PPC_LOAD_U32(PPC_LOAD_U32(manager + list) + 4 * i);
                if (movie == 0)
                    continue;
                if (screen == 0)
                    screen = PPC_LOAD_U32(movie + 96);
                if (PPC_LOAD_U32(movie + 72) != 0 && PPC_LOAD_U32(movie + 80) != 0 && PPC_LOAD_U32(movie + 84) != 0)
                    top = PPC_LOAD_U32(movie + 52), picture = PPC_LOAD_U32(movie + 96);
            }
        if (top == 0 || PPC_LOAD_U32(top) != kViewTable)
            return {};
        return {top, picture != screen};
    }

    // False if the menu's surface has not been drawn yet, so the place in it is not known.
    bool Send(PPCContext& ctx, uint8_t* base, const Menu& menu, const Port::MenuMouse::Event& event)
    {
        // The title's 16:9 screen sits in the middle of the picture, in its own shape (widescreen.cpp).
        const auto& c = Port::Config::Get();
        const float width = float(c.render_width), height = float(c.render_height);
        const float half_width = float(Port::Config::kTitleWidth) * 0.5f, half_height = float(Port::Config::kTitleHeight) * 0.5f;
        const float scale = std::min(width * 0.5f / half_width, height * 0.5f / half_height);
        const float sx = (float(event.x) - width * 0.5f) / (scale * half_width);
        const float sy = (float(event.y) - height * 0.5f) / (scale * half_height);
        float x = (sx + 1) * 0.5f * kPictureWidth, y = (sy * half_height / half_width + 1) * 0.5f * kPictureHeight;
        if (menu.surface)
        {
            Port::MenuMouse::Surface m;
            if (!Port::MenuMouse::GetSurface(m))
                return false;
            const float px = float(event.x) * 2 / width - 1, py = 1 - float(event.y) * 2 / height;
            const float w = m[6] * px + m[7] * py + m[8];
            if (!(w > 0))
                return false;
            x = (m[0] * px + m[1] * py + m[2]) / w * kPictureWidth;
            y = (m[3] * px + m[4] * py + m[5]) / w * kPictureHeight;
        }
        PPCContext call = ctx;
        call.r1.u64 = ctx.r1.u32 - 256;
        const uint32_t record = call.r1.u32 + 128;
        PPC_STORE_U32(record, event.kind + 1u);
        PPC_STORE_U32(record + 4, std::bit_cast<uint32_t>(x));
        PPC_STORE_U32(record + 8, std::bit_cast<uint32_t>(y));
        PPC_STORE_U32(record + 12, 0);
        PPC_STORE_U32(record + 16, 0); // the left button
        PPC_STORE_U32(record + 20, 0); // the first cursor
        call.r3.u64 = menu.view, call.r4.u64 = record;
        __imp__sub_82EDC420(call, base);
        return true;
    }
}

PPC_FUNC(sub_82985C68)
{
    static uint32_t s_view = 0;
    const Menu menu = TopMenu(base);
    if (menu.view != 0)
        Port::MenuMouse::Heartbeat(); // with the mouse off too: the camera and the toggles ask whether a menu is up
    if (menu.view != 0 && Port::MenuMouse::Enabled())
    {
        PPC_STORE_U32(menu.view + kCursors, 1);
        Port::MenuMouse::Event events[8];
        if (menu.view != s_view && Port::MenuMouse::LastMove(events[0]))
        {
            // A new menu starts with the cursor where it is and the button up: the press that left a menu is
            // let go while another is up, and the menu would wait for that when it is back.
            if (Send(ctx, base, menu, events[0]))
            {
                events[0].kind = 2;
                Send(ctx, base, menu, events[0]);
                s_view = menu.view;
            }
        }
        else
        {
            s_view = menu.view;
            const uint32_t count = Port::MenuMouse::Take(1, events, 8);
            for (uint32_t i = 0; i < count; i++)
                Send(ctx, base, menu, events[i]);
        }
    }
    else
        s_view = 0;
    __imp__sub_82985C68(ctx, base);
}
