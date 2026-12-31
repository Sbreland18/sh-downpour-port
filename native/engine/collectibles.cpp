#include "collectibles.h"

#include "notices.h"
#include "player_settings.h"
#include "sequences.h"
#include "statistics.h"

#include <algorithm>
#include <bit>
#include <iterator>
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

    void BeginGallery(ScriptMachine& m, ScriptObject& gallery)
    {
        static constexpr const char16_t* kNames[] = { u"sidequest.cinemaverite.finished", u"vatragames", u"sidequest.gramophone.finished", u"sidequest.mirrormirror.finished", u"sidequest.shadowplay.finished",
            u"sidequest.allpointbulletin.finished", u"sidequest.ashestoashes.finished", u"sidequest.cagedbirds.finished", u"sidequest.stolengoods.finished", u"sidequest.ribbons.finished", u"sidequest.deadmanshand.finished" };
        ScriptArray& all = Field<ScriptArray>(m, gallery, u"Items");
        ResizeArray(ElementOf(m, gallery, u"Items"), all, int32_t(std::size(kNames)));
        for (size_t i = 0; i < std::size(kNames); i++)
            reinterpret_cast<ScriptName*>(all.data)[i] = m.NameFrom(kNames[i]);
    }

    void TickGallery(ScriptMachine& m, EngineState& state, ScriptObject& gallery)
    {
        ScriptObject* const counted = GameOf(m, state) ? Statistics(m, state) : nullptr;
        if (!counted)
            return;
        const int32_t before = PlayerSetting(m, state, int32_t(Setting::Pictures));
        uint32_t won = uint32_t(before);
        const ScriptArray &keys = Field<ScriptArray>(m, *counted, u"Keys"), &all = Field<ScriptArray>(m, gallery, u"Items");
        const ScriptName* const items = reinterpret_cast<const ScriptName*>(all.data);
        for (int32_t i = 0; i < keys.count; i++) // 82B96B70 with 82AEF640: whatever was counted, even 0
            if (const ScriptName* const item = std::find(items, items + all.count, reinterpret_cast<const ScriptName*>(keys.data)[i]); item != items + all.count)
                won |= item - items < 32 ? 1u << (item - items) : 0;
        if (int32_t(won) == before)
            return;
        if (ScriptObject* const settings = SettingsOfPlayer(m, state))
            ChangeSetting(m, *settings, int32_t(Setting::Pictures), int32_t(won));
        StoreSettings(m, state);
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
