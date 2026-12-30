#include "level_areas.h"

#include "level_steps.h"
#include "sequences.h"
#include "volumes.h"

#include <array>
#include <map>
#include <optional>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        // Engine.LevelStreamingVolume.EStreamingVolumeUsage
        enum class Usage : uint8_t { Load, LoadAndShow, ShowAndWait, LoadAndWait, LoadHidden };

        // What the areas around the players want of a part of the world
        struct Wish
        {
            bool shown = false, waits = false, decides_shown = false;
            bool IsAll() const { return shown && waits; }
        };

        // 8260AED0
        Wish WishOf(uint8_t usage)
        {
            switch (Usage(usage))
            {
            case Usage::Load: return {};
            case Usage::LoadAndShow: return { true, false, true };
            case Usage::ShowAndWait: return { true, true, true };
            case Usage::LoadAndWait: return { false, true, false };
            case Usage::LoadHidden: return { false, false, true };
            }
            throw ScriptError("an area that wants something unknown of a part of the world");
        }

        bool Counts(ScriptMachine& m, ScriptObject* area)
        {
            return area && !Field<bool>(m, *area, u"bEditorPreVisOnly") && !Field<bool>(m, *area, u"bDisabled");
        }

        // Every player who may look into the world, by the list of those who control somebody
        template<typename What>
        void ForPlayers(ScriptMachine& m, EngineState& state, const What& what)
        {
            for (ScriptObject* c = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"ControllerList")); c; c = m.Use(Field<ScriptObject*>(m, *c, u"NextController")))
                if (m.Program().IsA(c->type->id, m.Program().Find(u"Engine.PlayerController")))
                    what(*c);
        }
    }

    Vector PlaceForAreas(ScriptMachine& m, ScriptObject& player)
    {
        const ScriptFunction* const f = m.FindFunction(player, m.NameFrom(u"GetViewPointForStreamingVolume"));
        if (!f || f->parameters.empty())
            throw ScriptError("a player who does not know which parts of the world they need");
        Vector place;
        m.Event(player, *f, {}, [&](const std::byte* values) { place = *reinterpret_cast<const Vector*>(values + f->parameters[0]->offset); });
        return place;
    }

    bool IsInArea(ScriptMachine& m, const EngineState& state, ScriptObject& area, const Vector& place)
    {
        if (IsInVolume(m, state, area, place))
            return true;
        if (Field<bool>(m, area, u"bTestDistanceToVolume") && Field<ScriptObject*>(m, area, u"BrushComponent"))
            throw NotWritten("how far it is to an area in which parts of the world are shown");
        return false;
    }

    void AreasDecide(ScriptMachine& m, EngineState& state)
    {
        if (state.areas_wait > 0)
        {
            state.areas_wait--;
            return;
        }
        if (state.areas_wait == -1)
            return;
        ScriptObject& info = *WorldInfo(state);
        struct Part
        {
            ScriptObject* what;
            bool may_go; // when nobody is in its areas any more
            std::optional<Wish> wish{};
        };
        std::vector<Part> parts;
        const ScriptArray& all = Field<ScriptArray>(m, info, u"StreamingLevels");
        for (int32_t i = 0; i < all.count; i++)
        {
            ScriptObject* const part = m.Use(At(all, i));
            if (!part)
                continue;
            const ScriptArray& areas = Field<ScriptArray>(m, *part, u"EditorStreamingVolumes");
            for (int32_t k = 0; k < areas.count; k++)
                if (ScriptObject* const area = m.Use(At(areas, k)); Counts(m, area)) // the first one that counts says it for all of them
                {
                    parts.push_back({ part, Usage(Field<uint8_t>(m, *area, u"StreamingUsage")) != Usage::LoadAndWait });
                    break;
                }
            if (Field<ScriptObject*>(m, *part, u"EditorGridVolume"))
                throw NotWritten("parts of the world that lie in a grid");
        }

        bool looks = false;
        ForPlayers(m, state, [&](ScriptObject& player) {
            if (!Field<bool>(m, player, u"bIsUsingStreamingVolumes"))
                return;
            looks = true;
            const Vector place = PlaceForAreas(m, player);
            std::map<const ScriptObject*, bool> known;
            for (Part& part : parts)
            {
                if (part.wish && part.wish->IsAll())
                    continue;
                const ScriptArray& areas = Field<ScriptArray>(m, *part.what, u"EditorStreamingVolumes");
                for (int32_t k = 0; k < areas.count; k++)
                {
                    ScriptObject* const area = m.Use(At(areas, k));
                    if (!Counts(m, area))
                        continue;
                    auto inside = known.find(area);
                    if (inside == known.end())
                        inside = known.emplace(area, IsInArea(m, state, *area, place)).first;
                    if (!inside->second)
                        continue;
                    const Wish more = WishOf(Field<uint8_t>(m, *area, u"StreamingUsage")), before = part.wish.value_or(Wish{});
                    part.wish = Wish{ before.shown || more.shown, before.waits || more.waits, before.decides_shown || more.decides_shown };
                    if (part.wish->IsAll())
                        break;
                }
            }
        });
        if (!looks)
            return;

        const float now = Field<float>(m, info, u"TimeSeconds");
        for (const Part& part : parts)
        {
            ScriptObject& o = *part.what;
            const auto now_wanted = [&] { return std::array{ bool(Field<bool>(m, o, u"bShouldBeLoaded")), bool(Field<bool>(m, o, u"bShouldBeVisible")), bool(Field<bool>(m, o, u"bShouldBlockOnLoad")) }; };
            const std::array before = now_wanted();
            if (part.wish)
            {
                Field<bool>(m, o, u"bShouldBeLoaded") = true;
                if (part.wish->decides_shown)
                    Field<bool>(m, o, u"bShouldBeVisible") = part.wish->shown;
                Field<bool>(m, o, u"bShouldBlockOnLoad") = part.wish->waits;
            }
            else if (!part.may_go)
                continue;
            else if (const float last = Field<float>(m, o, u"LastVolumeUnloadRequestTime"); now - last > Field<float>(m, o, u"MinTimeBetweenVolumeUnloadRequests") || last < 0.1f)
                ForPlayers(m, state, [&](ScriptObject&) {
                    Field<float>(m, o, u"LastVolumeUnloadRequestTime") = now;
                    Field<bool>(m, o, u"bShouldBeLoaded") = Field<bool>(m, o, u"bShouldBeVisible") = false;
                });
            if (const std::array after = now_wanted(); after != before)
                ForPlayers(m, state, [&](ScriptObject& player) {
                    m.Tell(player, u"LevelStreamingStatusChanged", &o, Field<bool>(m, o, u"bShouldBeLoaded"), Field<bool>(m, o, u"bShouldBeVisible"), Field<bool>(m, o, u"bShouldBlockOnLoad"));
                });
        }
    }
}
