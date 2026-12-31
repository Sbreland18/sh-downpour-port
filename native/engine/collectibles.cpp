#include "collectibles.h"

#include "notices.h"
#include "player_settings.h"
#include "sequences.h"

#include <bit>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr int32_t kThings = 10;

        Members Thing(ScriptMachine& m, ScriptObject& things, int32_t which)
        {
            const ScriptArray& all = Field<ScriptArray>(m, things, u"Items");
            if (which >= all.count)
                throw ScriptError("fewer things to collect than there are");
            return InList(m, things, u"Items", all, which);
        }
    }

    ScriptObject* Collectibles(ScriptMachine& m, EngineState& state)
    {
        for (ScriptObject* one : state.subsystems)
            if (As(m, one, u"SHGame.Collectibles"))
                return one;
        return nullptr;
    }

    int32_t UnlockedCollectibles(ScriptMachine& m, ScriptObject& things)
    {
        int32_t found = 0;
        for (int32_t i = 0; i < kThings; i++)
            found |= int32_t(Thing(m, things, i).Get<bool>(u"bUnlocked")) << i;
        return found;
    }

    void SetCollectibles(ScriptMachine& m, ScriptObject& things, int32_t found)
    {
        for (int32_t i = 0; i < kThings; i++)
            Thing(m, things, i).Get<bool>(u"bUnlocked") = (found >> i & 1) != 0;
    }

    void UnlockCollectible(ScriptMachine& m, EngineState& state, ScriptObject& things, int32_t which)
    {
        if (which < 0 || which >= kThings)
            return;
        const Members thing = Thing(m, things, which);
        if (thing.Get<bool>(u"bUnlocked"))
            return;
        thing.Get<bool>(u"bUnlocked") = true;
        if (GameOf(m, state))
            StoreSettings(m, state);
        ScriptObject* const screen = Notices(m, state);
        if (!screen)
            return;
        constexpr float kSeconds = 5.0f;
        const std::u16string& name = thing.Get<std::u16string>(u"TextID");
        const std::u16string label = TextOf(m, state, m.NameFrom(name + u".label"));
        const int found = std::popcount(uint32_t(UnlockedCollectibles(m, things)));
        ShowSubtitle(m, state, *screen, m.NameFrom(name + u".text"), kSeconds, 0.0f);
        const std::string count = "\n" + std::to_string(found) + "/" + std::to_string(kThings);
        ShowFoundThing(m, *screen, label + std::u16string(count.begin(), count.end()), thing.Get<ScriptObject*>(u"Resource"), kSeconds);
        ShowBriefText(m, state, *screen, Field<ScriptName>(m, things, u"TipTextID"), kSeconds);
    }

    bool ActivateCollectibleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        ScriptObject* const things = function == 0x82B9E498 || function == 0x82B9E510 ? Collectibles(m, state) : nullptr;
        switch (function)
        {
        case 0x82B9E498:
            CallTargets(m, state, op);
            if (things)
                UnlockCollectible(m, state, *things, Field<uint8_t>(m, op, u"CollectibleItem"));
            return true;
        case 0x82B9E510:
        {
            const int32_t which = Field<uint8_t>(m, op, u"CollectibleItem");
            FireNamed(m, op, things && which < kThings && Thing(m, *things, which).Get<bool>(u"bUnlocked") ? u"True" : u"False");
            return true;
        }
        default: return false;
        }
    }
}
