// The port's rows in the title's own menus: PC SETTINGS in the main menu and the pause menu
// (graphics.ini PcSettingsInOptions), ACHIEVEMENTS in the pause menu (AchievementsInPauseMenu), and
// the QUIT row both menus already have but hide on a console.
//
// The menus are Scaleform movies inside the title's packages. Their bytes reach the movie player
// through sub_829812B0(r3 opener, r4 path), which finds the movie object and makes a memory file:
//   82981538 lwz r11,64(r30) / lwz r9,60(r30) / ... / stw r11,12(r31) (size) / stw r9,8(r31) (bytes)
// For the two menus, known by a hash of their bytes, the file is pointed at an edited copy in
// memory: one more button object for each row, one more script block for the frame. Nothing is
// written to disk, and a menu whose bytes differ is left as it is.
//
// The scripts talk to the title through flash.external.ExternalInterface.call("Translate", key),
// as the title's own buttons do for their text. It arrives in UGuiClient::execTranslate:
//   82A34AD0 mflr r12 / bl 0x82fe9724 / stwu r1,-176(r1) / lwz r11,24(r4) / ... / mr r27,r5
//   82A34BC8 addi r4,r1,104 / mr r3,r27 / bl 0x823efc40      (the text goes to the FString at r5)
// A key the title does not know comes back inside the text, so the port's own keys are found there:
// "downpour.text.*" gets the row's name and "downpour.open.*" opens the page.

#include "guest_memory.h"
#include "log.h"
#include "menu_films.h"

#include <ppc_recomp_shared.h>

#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <utility>

extern "C" void __imp__sub_829812B0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_82A34AD0(PPCContext& ctx, uint8_t* base);
extern "C" void __imp__sub_8230DDB8(PPCContext& ctx, uint8_t* base); // FString(const char*)
extern "C" void __imp__sub_823EFC40(PPCContext& ctx, uint8_t* base); // FString::operator=
extern "C" void __imp__sub_82B24318(PPCContext& ctx, uint8_t* base); // ~FString

namespace
{
    // Gives the FString at `text` a new value, the way execTranslate does with its own result.
    void SetText(PPCContext& ctx, uint8_t* base, uint32_t text, const std::u16string& value)
    {
        static const uint32_t s_letters = GuestMemory::Alloc(64);
        if (s_letters == 0 || value.size() >= 64)
            return;
        for (uint32_t i = 0; i < 64; i++)
            PPC_STORE_U8(s_letters + i, i < value.size() ? 'x' : 0);
        PPCContext call = ctx;
        call.r1.u64 = ctx.r1.u32 - 256;
        const uint32_t temporary = call.r1.u32 + 128;
        call.r3.u64 = temporary, call.r4.u64 = s_letters;
        __imp__sub_8230DDB8(call, base);
        for (uint32_t i = 0; i < value.size(); i++)
            PPC_STORE_U16(PPC_LOAD_U32(temporary) + i * 2, value[i]);
        call.r3.u64 = text, call.r4.u64 = temporary;
        __imp__sub_823EFC40(call, base);
        call.r3.u64 = temporary;
        __imp__sub_82B24318(call, base);
    }
}

PPC_FUNC(sub_829812B0)
{
    __imp__sub_829812B0(ctx, base);
    const uint32_t file = ctx.r3.u32;
    if (file == 0 || PPC_LOAD_U32(file) != 0x821B9690u) // the memory file's class: lis r10,-32228 / addi r7,r10,-26992
        return;
    const uint32_t bytes = PPC_LOAD_U32(file + 8), size = PPC_LOAD_U32(file + 12);
    if (const uint64_t known = Port::MenuFilms::Known(base + bytes, size); known != 0)
    {
        static std::mutex s_lock;
        // Kept for the run: the title keeps pointers into them.
        static std::map<uint64_t, std::pair<uint32_t, uint32_t>> s_edited;
        std::lock_guard lock(s_lock);
        auto [it, fresh] = s_edited.try_emplace(known, 0u, 0u);
        if (fresh)
            if (const auto film = Port::MenuFilms::Edit(base + bytes, size, true))
                if (const uint32_t copy = GuestMemory::Alloc(uint32_t(film->size())); copy != 0)
                {
                    std::memcpy(base + copy, film->data(), film->size());
                    it->second = {copy, uint32_t(film->size())};
                }
        if (it->second.first != 0)
        {
            PPC_STORE_U32(file + 8, it->second.first);
            PPC_STORE_U32(file + 12, it->second.second);
        }
    }
    static bool s_told = false;
    if (Port::MenuFilms::SelectOnRollOver(base + PPC_LOAD_U32(file + 8), PPC_LOAD_U32(file + 12)) && !std::exchange(s_told, true))
        LOG_PATCH(INFO, "Menu mouse: pointing at a button selects it");
}

PPC_FUNC(sub_82A34AD0)
{
    const uint32_t result = ctx.r5.u32;
    __imp__sub_82A34AD0(ctx, base);
    const uint32_t letters = PPC_LOAD_U32(result), count = PPC_LOAD_U32(result + 4);
    if (letters == 0 || count < 10 || count > 200)
        return;
    std::string text;
    for (uint32_t i = 0; i + 1 < count; i++)
        text += char(PPC_LOAD_U16(letters + i * 2));
    if (const auto answer = Port::MenuFilms::Answer(text); answer && !answer->empty())
        SetText(ctx, base, result, *answer);
}
