// Debug aid: --chapter NAME makes New Game start another chapter, so that later areas can be
// tested without playing up to them. NAME is a chapter package without its extension, such as
// 00_pe_devils_pit (the list is [DefaultPawnPerMap] in the title's settings).
//
// Every map the title opens goes through sub_8275CF48, the engine's URL constructor (this, base URL,
// text as UTF-16, travel type). It is called with the text of an "OPEN" command, for example:
//   825C04B4 li r6,1 / addi r4,r24,1396 / mr r5,r27 / addi r3,r1,336 / bl 0x8275cf48
// and starts:
//   8275CF48 mflr r12 / bl 0x82fe96f0 / addi r31,r1,-368 / stwu r1,-368(r1) / ... / mr r18,r4 /
//   mr r15,r3 / ... / mr r30,r5 / mr r22,r6
// The text for a new game is "SHSuper?chapter=00_pe_intro_prison"; only that chapter is replaced.

#include "guest_memory.h"
#include "log.h"

#include <ppc_recomp_shared.h>

#include <cctype>
#include <string>

extern "C" void __imp__sub_8275CF48(PPCContext& ctx, uint8_t* base);

namespace
{
    std::string g_chapter;
    constexpr char kFirstChapter[] = "00_pe_intro_prison";
}

namespace Port
{
    void SetStartChapter(const char* name) { g_chapter = name; }
}

PPC_FUNC(sub_8275CF48)
{
    if (!g_chapter.empty() && ctx.r5.u32 != 0)
    {
        std::string text;
        for (uint32_t at = ctx.r5.u32; text.size() < 1024; at += 2)
        {
            const uint16_t c = PPC_LOAD_U16(at);
            if (c == 0)
                break;
            text += c < 128 ? char(std::tolower(c)) : '?';
        }
        const size_t found = text.find(kFirstChapter);
        if (found != std::string::npos)
        {
            text.replace(found, sizeof(kFirstChapter) - 1, g_chapter);
            const uint32_t copy = GuestMemory::Alloc(uint32_t(text.size() + 1) * 2); // kept: a few a run
            if (copy != 0)
            {
                for (size_t i = 0; i <= text.size(); i++)
                    PPC_STORE_U16(copy + uint32_t(i) * 2, i < text.size() ? uint8_t(text[i]) : 0);
                ctx.r5.u64 = copy;
                LOG_PATCH(INFO, "--chapter: opening %s", text.c_str());
            }
        }
    }
    __imp__sub_8275CF48(ctx, base);
}
