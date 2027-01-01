// Reads the engine's own part of a level (Engine.Level) and as much of its brushes (Engine.Model) as decides whether it has walls.

#include "level_files.h"

#include "byte_reader.h"
#include "scalar_math.h"
#include "text.h"

#include <algorithm>
#include <bit>

namespace Native
{
    namespace
    {
        struct EngineData
        {
            uint32_t package;
            ByteReader in;

            EngineData(ScriptMachine& m, ScriptObject& object) : package(object.stored.package), in(DataOf(m, object))
            {
                in.Skip(4); // a number for playing with others
                const auto word = [&] {
                    const uint32_t index = in.U32(), number = in.U32();
                    return m.Program().PackageAt(package).Text({ index, number });
                };
                while (word() != u"None") // how large its pictures of light and shadow are is all that a level says so
                {
                    if (word() != u"FloatProperty")
                        throw FormatError("a level with other variables than numbers");
                    in.Skip(12);
                }
            }

            static std::span<const uint8_t> DataOf(ScriptMachine& m, const ScriptObject& object)
            {
                if (!object.stored)
                    throw ScriptError("an object that no package has");
                const Package& from = m.Program().PackageAt(object.stored.package);
                return from.Data(from.Exports()[size_t(object.stored.object) - 1]);
            }
            float Real() { return std::bit_cast<float>(in.U32()); }
            Vector Place()
            {
                const float x = Real(), y = Real(), z = Real();
                return { x, y, z };
            }
            ScriptObject* Object(ScriptMachine& m) { return m.World().Refer(package, in.I32()); }
            std::vector<ScriptObject*> Objects(ScriptMachine& m) // 82919A38
            {
                std::vector<ScriptObject*> all(in.Count(4));
                for (ScriptObject*& one : all)
                    one = Object(m);
                return all;
            }
            uint32_t SkipValues() // 82528830: values as they are in memory, with the size of one in front
            {
                const size_t size = in.U32();
                const uint32_t count = in.Count(std::max<size_t>(size, 1));
                in.Skip(size * count);
                return count;
            }
            void SkipLists() // 82528960
            {
                for (uint32_t left = in.Count(8); left-- > 0;)
                    SkipValues();
            }
        };

        bool HasWalls(ScriptMachine& m, ScriptObject* model)
        {
            if (!model)
                return false;
            m.Use(model);
            EngineData data(m, *model);
            data.in.Skip(28);                        // the box and the ball around it
            data.SkipValues(), data.SkipValues();    // directions and points
            return data.SkipValues() != 0;           // the planes that part the space
        }

        std::shared_ptr<const StoredLight> ReadLight(EngineData& data) // 82448300
        {
            if (data.in.U32() == 0)
                return nullptr;
            const Vector low = data.Place(), high = data.Place();
            data.in.Skip(1); // whether that is a box
            data.in.Skip(4); // how far apart the samples are
            std::vector<LightSample> samples(data.in.Count(33));
            for (LightSample& sample : samples) // 82447E38
            {
                sample.place = data.Place(), sample.radius = data.Real();
                std::ranges::copy(data.in.Take(4), sample.directions.begin());
                for (auto& colour : sample.colours)
                    std::ranges::copy(data.in.Take(4), colour.begin());
                sample.in_shadow = data.in.Take(1)[0] != 0;
            }
            return std::make_shared<const StoredLight>(SortLight(low, high, samples));
        }
    }

    StoredLight SortLight(const Vector& low, const Vector& high, std::span<const LightSample> samples)
    {
        constexpr size_t kMost = 4;
        constexpr float kLoose = 0x1.1p+0f; // how much larger a part is than an eighth
        StoredLight stored;
        const Vector reach{ (high.x - low.x) * 0.5f, (high.y - low.y) * 0.5f, (high.z - low.z) * 0.5f };
        const float wide = reach.x - reach.y >= 0 ? reach.x : reach.y;
        stored.centre = { (low.x + high.x) * 0.5f, (low.y + high.y) * 0.5f, (low.z + high.z) * 0.5f };
        stored.extent = wide - reach.z >= 0 ? wide : reach.z;
        const float smallest = float(Exp(double(float(Log(0.53125))) * 12.0)) * stored.extent; // of a cube that is still parted
        stored.cubes.emplace_back();
        std::vector<bool> parted{ false };

        const auto add = [&](const auto& again, uint32_t cube, const Vector& centre, float extent, const LightSample& sample) -> void {
            if (!parted[cube])
            {
                if (stored.cubes[cube].samples.size() + 1 <= kMost || !(extent > smallest))
                {
                    stored.cubes[cube].samples.push_back(sample);
                    return;
                }
                const std::vector<LightSample> before = std::exchange(stored.cubes[cube].samples, {});
                parted[cube] = true;
                for (const LightSample& one : before)
                    again(again, cube, centre, extent, one);
            }
            const float part = extent * 0.5f * kLoose, away = extent - part;
            const auto fits = [&](float at, float middle) {
                const float above = at - (middle - away), below = (middle + away) - at;
                return !(sample.radius + (below < above ? below : above) > part);
            };
            if (!fits(sample.place.x, centre.x) || !fits(sample.place.y, centre.y) || !fits(sample.place.z, centre.z))
            {
                stored.cubes[cube].samples.push_back(sample);
                return;
            }
            const bool x = sample.place.x > centre.x, y = sample.place.y > centre.y, z = sample.place.z > centre.z;
            const size_t which = size_t(x) * 4 + size_t(y) * 2 + size_t(z);
            if (stored.cubes[cube].parts[which] == LightCube::kNone)
            {
                stored.cubes[cube].parts[which] = uint32_t(stored.cubes.size());
                stored.cubes.emplace_back(), parted.push_back(false);
            }
            const auto to = [&](float middle, bool beyond) { return beyond ? middle + away : middle - away; };
            again(again, stored.cubes[cube].parts[which], { to(centre.x, x), to(centre.y, y), to(centre.z, z) }, part, sample);
        };
        for (const LightSample& sample : samples)
            add(add, 0, stored.centre, stored.extent, sample);
        return stored;
    }

    Level ReadLevel(ScriptMachine& m, ScriptObject& object)
    {
        m.Use(&object);
        object.pending_kill = false; // it has just come, even if it was here before and went
        EngineData data(m, object);
        ByteReader& in = data.in;
        Level level;
        level.object = &object;
        in.Skip(4); // to whom the list belongs: the level itself
        level.actors = data.Objects(m);
        for (int i = 0; i < 4; i++) // 8275CC80: its address, which nobody asks a level for
            in.Text();
        for (uint32_t options = in.Count(4); options-- > 0;)
            in.Text();
        in.Skip(8);
        ScriptObject* const model = data.Object(m);
        data.Objects(m); // the pieces of its brushes that can be seen
        level.graphs = data.Objects(m);
        for (uint32_t pictures = in.Count(8); pictures-- > 0;) // 82603AA0: where each picture is seen, for loading it in time
        {
            in.Skip(4);
            in.Skip(size_t(in.Count(20)) * 20);
        }
        in.Skip(in.U32());                      // the same for meshes that cloth hangs on
        data.SkipValues();                      // for the solid bodies: the shapes of the brushes,
        in.Skip(size_t(in.Count(20)) * 20);     // which meshes there are in which size,
        for (uint32_t left = in.Count(4); left-- > 0;) // 82603018: the shapes of these, several for each
            data.SkipLists();
        in.Skip(size_t(in.Count(20)) * 20);     // and the same for shapes with triangles
        data.SkipLists();
        in.Skip(8);                             // with which version these were made
        in.Skip(size_t(in.Count(8)) * 8);       // pictures that are always there
        data.SkipLists();                       // shapes of what flows
        in.Skip(4);
        for (ScriptObject** const mark : { &level.marks.first_point, &level.marks.last_point, &level.marks.first_cover, &level.marks.last_cover, &level.marks.first_pylon, &level.marks.last_pylon })
            *mark = data.Object(m);
        level.across = data.Objects(m);
        level.stored_light = ReadLight(data);
        level.has_walls = HasWalls(m, model), level.model = model;

        for (ScriptObject* const actor : level.actors) // 826018A0
            if (m.Use(actor) && !Field<bool>(m, *actor, u"bDeleteMe") && !Field<bool>(m, *actor, u"bStatic") && !Field<bool>(m, *actor, u"bTickIsDisabled"))
                level.with_tick.push_back(actor);
        return level;
    }

    Level ReadLevel(ScriptMachine& m, EngineState& state, ScriptObject& object)
    {
        constexpr uint32_t kOwnLight = 0x01000000;
        Level level = ReadLevel(m, object);
        const std::u16string package = Folded(object.path.substr(0, object.path.find(u'.')));
        if ((m.Program().PackageAt(object.stored.package).Flags() & kOwnLight) && std::ranges::find(state.own_light, package) == state.own_light.end())
            state.own_light.push_back(package);
        return level;
    }
}
