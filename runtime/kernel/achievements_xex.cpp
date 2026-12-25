// Achievements::Load: the title's XDBF from the loaded XEX (see achievements.h). Apart from
// achievements.cpp so that file builds without guest memory (achievements_test.cpp).
#include "achievements.h"

#include "guest_memory.h"
#include "log.h"
#include "port_config.h"
#include "vfs.h"

#include <cstdio>

namespace Achievements
{
    void Load()
    {
        const uint32_t title_id = GuestMemory::TitleId();
        char name[16];
        snprintf(name, sizeof(name), "%08X", title_id);
        uint32_t address = 0, size = 0;
        if (title_id == 0 || !GuestMemory::FindXexResource(name, address, size) || address == 0)
        {
            LOG_KERNEL(WARN, "Achievements: the XEX has no \"%s\" resource (XDBF); none will unlock", name);
            return;
        }
        std::vector<Info> list;
        std::string error;
        // The XDBF string table of the language the game is told (graphics.ini Language; XDBF
        // language ids are XLanguage values), else English (1).
        const uint8_t* xdbf = GuestMemory::GuestToHost<const uint8_t>(address);
        const uint32_t language = Port::Config::Get().language;
        if (language != 1 && !ParseXdbf(xdbf, size, language, list, error))
        {
            LOG_KERNEL(INFO, "Achievements: no XDBF strings for language %u (%s); English instead", language, error.c_str());
            list.clear();
        }
        if (list.empty() && !ParseXdbf(xdbf, size, 1, list, error))
        {
            LOG_KERNEL(ERROR, "Achievements: XDBF at %08X (%u bytes) not read: %s", address, size, error.c_str());
            return;
        }
        uint32_t total = 0;
        size_t icons = 0;
        for (const Info& a : list)
            total += a.gamerscore, icons += a.image_png.empty() ? 0 : 1;
        const size_t count = list.size();
        const auto file = Vfs::SaveDirectory() / "profile" / name / "achievements.json";
        LoadFrom(std::move(list), file, title_id);
        size_t earned = 0;
        for (const Info& a : List())
            earned += UnlockTime(a.id) != 0 ? 1 : 0;
        LOG_KERNEL(INFO, "Achievements: %zu in the title's XDBF (%u Gamerscore, %zu with icons; %u G reachable offline); %zu earned on this profile (%s)",
                   count, total, icons, OfflineGamerscore(), earned, file.string().c_str());
    }

}
