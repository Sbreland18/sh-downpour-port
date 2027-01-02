#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS // sscanf
#endif
// What the native program would draw: NativeScene FOLDER [--map ADDRESS] [--turns N] [--at POINT] [--from X,Y,Z,PITCH,YAW,ANGLE] [--list] [--films] [--press TURN:BUTTON] [--picture FILE] [--d3d12 | --vulkan] [--parts N] [--colors N] [--draws N]
// --lamp PATH,X,Y,Z,PITCH,YAW: also with a lamp like the one of that path, such as a flashlight that somebody holds
// --press TURN:BUTTON: what the first player presses for three turns, as the number that the gamepad has for it: 16 is Start, 4096 is A
// --health TURN:N: what is left of the first player from then on
// --draws: also in so many of the last turns, as effects and people rest that nobody sees
// --parts and --colors: at least so many pieces and different colors, or it fails
#include "game.h"
#include "interface_films.h"
#include "light_environments.h"
#include "particles.h"
#include "scene_renderer.h"
#include "script.h"
#include "sequences.h"
#include "test_device.h"
#include "level_steps.h"
#include "value_lines.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <vector>

using namespace Native;

int main(int count, char** given)
{
    std::filesystem::path folder;
    std::u16string map;
    int turns = 30, point = -1, draws = 0;
    bool vulkan = false, list = false, placed = false, films = false;
    const char* picture = nullptr;
    size_t least_parts = 0, least_colors = 0;
    Scene::View view;
    std::optional<Scene::Finish> tones;
    struct Lamp
    {
        std::u16string like;
        Vector place;
        Rotator turn;
    };
    std::vector<Lamp> lamps, effects;
    std::vector<std::pair<int, int>> presses;
    std::vector<std::pair<int, std::u16string>> steps;
    std::vector<std::string> known;
    std::pair<int, int> health{ -1, 0 };
    float splash = 0, splash_radius = 0;
    for (int i = 1; i < count; i++)
        if (!std::strcmp(given[i], "--turns") && i + 1 < count)
            turns = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--map") && i + 1 < count)
            map.assign(given[i + 1], given[i + 1] + std::strlen(given[i + 1])), i++;
        else if (!std::strcmp(given[i], "--vulkan"))
            vulkan = true;
        else if (!std::strcmp(given[i], "--d3d12"))
            vulkan = false;
        else if (!std::strcmp(given[i], "--films")) // the interface, too
            films = true;
        else if (!std::strcmp(given[i], "--press") && i + 1 < count)
        {
            auto& [turn, button] = presses.emplace_back();
            std::sscanf(given[++i], "%d:%d", &turn, &button);
        }
        else if (!std::strcmp(given[i], "--health") && i + 1 < count)
            std::sscanf(given[++i], "%d:%d", &health.first, &health.second);
        else if (!std::strcmp(given[i], "--list")) // what kinds of things are there
            list = true;
        else if (!std::strcmp(given[i], "--at") && i + 1 < count) // that point for walking
            point = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--picture") && i + 1 < count)
            picture = given[++i];
        else if ((!std::strcmp(given[i], "--lamp") || !std::strcmp(given[i], "--effect")) && i + 1 < count)
        {
            std::vector<Lamp>& to = given[i][2] == 'l' ? lamps : effects;
            const char* const from = given[++i];
            const char* const numbers = from + std::strcspn(from, ",");
            Lamp& lamp = to.emplace_back();
            lamp.like.assign(from, numbers);
            std::sscanf(numbers, ",%f,%f,%f,%d,%d", &lamp.place.x, &lamp.place.y, &lamp.place.z, &lamp.turn.pitch, &lamp.turn.yaw);
        }
        else if (!std::strcmp(given[i], "--step") && i + 1 < count) // TURN:NAME: a step of a level's script begins
        {
            const char* const from = given[++i];
            const char* const name = from + std::strcspn(from, ":");
            if (*name)
                steps.emplace_back(std::atoi(from), std::u16string(name + 1, name + std::strlen(name)));
        }
        else if (!std::strcmp(given[i], "--splash") && i + 1 < count) // strength,radius: something falls into all water, again and again
            std::sscanf(given[++i], "%f,%f", &splash, &splash_radius);
        else if (!std::strcmp(given[i], "--draws") && i + 1 < count)
            draws = std::atoi(given[++i]);
        else if (!std::strcmp(given[i], "--parts") && i + 1 < count)
            least_parts = size_t(std::atoi(given[++i]));
        else if (!std::strcmp(given[i], "--known") && i + 1 < count) // something that is known not to be drawn yet, which does not make this fail
            known.push_back(given[++i]);
        else if (!std::strcmp(given[i], "--colors") && i + 1 < count)
            least_colors = size_t(std::atoi(given[++i]));
        else if (!std::strcmp(given[i], "--tones") && i + 1 < count) // SceneHighLights, SceneMidTones and SceneDesaturation, for a level that is seen without the chapter that sets them
        {
            tones.emplace();
            std::sscanf(given[++i], "%f,%f,%f", &tones->high.x, &tones->middle.x, &tones->less_color);
            tones->colors = tones->smooth = true;
            tones->high.y = tones->high.z = tones->high.x, tones->middle.y = tones->middle.z = tones->middle.x;
        }
        else if (!std::strcmp(given[i], "--film") && tones) // after --tones
            tones->film_tones = true;
        else if (!std::strcmp(given[i], "--soft") && i + 1 < count && tones) // after --tones. What is sharp: distance, radius, falloff, size of the blur, near most, far most. The shine: scale, threshold, size
        {
            Scene::Softness& soft = tones->soft;
            std::sscanf(given[++i], "%f,%f,%f,%f,%f,%f,%f,%f,%f", &soft.distance, &soft.inner_radius, &soft.falloff, &soft.size, &soft.near_most, &soft.far_most, &soft.bloom_scale, &soft.bloom_threshold, &soft.bloom_size);
            tones->blur = soft.near_most > 0 || soft.far_most > 0, tones->bloom = soft.bloom_scale > 0;
        }
        else if (!std::strcmp(given[i], "--from") && i + 1 < count) // x,y,z,pitch,yaw,angle
        {
            int pitch = 0, yaw = 0;
            placed = std::sscanf(given[++i], "%f,%f,%f,%d,%d,%f", &view.eye.x, &view.eye.y, &view.eye.z, &pitch, &yaw, &view.width_angle) >= 5;
            view.turn = { pitch, yaw, 0 };
        }
        else
            folder = given[i];
    std::error_code error_code;
    if (!std::filesystem::is_directory(folder, error_code))
        return std::puts("no folder with packages"), 77;
    try
    {
        Game game(folder, [](const std::string& what) { std::puts(what.c_str()); });
        game.Start();
        std::u16string error;
        if (!game.GoToMap(map, error))
            return std::printf("no map: %s\n", PlainText(error).c_str()), 1;
        ScriptMachine& m = game.Machine();
        Scene::WaitingRipples ripples;
        game.State().ripple = [&](ScriptObject& surface, Water& water) { ripples.Move(m, surface, water); };
        int fallen = 0;
        auto turn = [&, now = 0]() mutable {
            Gamepad& pad = game.pads[0];
            pad = {}, pad.there = !presses.empty();
            for (const auto& [from, button] : presses)
                if (now >= from && now < from + 3)
                    pad.buttons |= uint16_t(button);
            for (const auto& [when, name] : steps)
                for (ScriptObject& o : const_cast<std::deque<ScriptObject>&>(m.World().Objects()))
                    if (when == now && o.type && o.data && o.path.ends_with(name) && m.Program().IsA(o.type->id, m.Program().Find(u"Engine.SequenceOp")))
                    {
                        Steps::Input(m, o, 0).Get<bool>(u"bHasImpulse") = true;
                        Steps::AppendNew(m, *m.Use(Field<ScriptObject*>(m, o, u"ParentSequence")), u"ActiveSequenceOps", &o);
                        std::printf("turn %d: %s\n", now, PlainText(o.path).c_str());
                    }
            if (ScriptObject* const player = now == health.first ? FirstPlayer(m, game.State()) : nullptr)
                if (ScriptObject* const person = m.Use(Field<ScriptObject*>(m, *player, u"Pawn")))
                    Field<int32_t>(m, *person, u"Health") = health.second;
            now++, game.Turn(1.0f / 30);
        };
        for (int i = draws; i < turns; i++)
        {
            for (ScriptObject& o : const_cast<std::deque<ScriptObject>&>(m.World().Objects()))
            {
                if (splash == 0 || i % 8 || !o.type || !o.data || !game.State().waters.contains(&o))
                    continue;
                ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, o, u"Owner"));
                if (!owner)
                    continue;
                Field<ScriptObject*>(m, o, u"TargetSimulation") = owner; // the part with waves is in the middle
                Vector at = Field<Vector>(m, *owner, u"Location");
                at.x += float(fallen % 3 - 1) * splash_radius * 3, at.y += float(fallen / 3 % 3 - 1) * splash_radius * 3;
                StrikeWater(m, game.State(), o, at, splash, splash_radius, true), fallen++;
            }
            turn();
        }
        for (const Lamp& effect : effects) // they begin with the first picture of --draws
        {
            ScriptObject* const pool = m.Use(Field<ScriptObject*>(m, *Steps::WorldInfo(game.State()), u"MyEmitterPool"));
            ScriptObject* const like = const_cast<ScriptObject*>(m.World().Find(effect.like));
            if (!pool || !like || !SpawnEffect(m, game.State(), *pool, like, effect.place, effect.turn))
                return std::printf("no effect %s\n", PlainText(effect.like).c_str()), 1;
        }
        for (const Lamp& lamp : lamps)
        {
            const ScriptObject* const like = m.World().Find(lamp.like);
            if (!like || !like->type)
                return std::printf("no lamp %s\n", PlainText(lamp.like).c_str()), 1;
            ScriptObject& made = *m.MakeObject(like->type->id, game.State().transient, u"", like);
            Field<bool>(m, made, u"bEnabled") = true;
            PlaceLight(m, made, Matrix::FromRotationAndOrigin(lamp.turn, lamp.place));
            EnterLight(m, game.State(), made);
        }
        TestDevice window(vulkan ? Rhi::Backend::Vulkan : Rhi::Backend::D3D12);
        if (!window.device)
            return std::puts("no graphics card"), 77;
        std::map<std::u16string, std::ifstream> files;
        const auto outside = [&](const std::u16string& name, uint32_t where, uint32_t size) {
            std::ifstream& file = files[name];
            if (!file.is_open())
                file.open(folder / (name + u".tfc"), std::ios::binary);
            std::vector<uint8_t> bytes(size);
            file.clear();
            if (!file.seekg(where) || !file.read(reinterpret_cast<char*>(bytes.data()), size))
                throw FormatError("a part of " + PlainText(name) + ".tfc cannot be read");
            return bytes;
        };
        std::ifstream shaders(folder / "GlobalShaderCache-Xbox360.bin", std::ios::binary);
        const std::vector<uint8_t> general{ std::istreambuf_iterator<char>(shaders), {} };
        int troubles = 0;
        Scene::SceneRenderer renderer(*window.device, m, game.State(), outside, ReadGlobalShaders(general), [&](const std::string& what) { std::printf("  %s\n", what.c_str()), troubles += std::ranges::none_of(known, [&](const std::string& one) { return what.find(one) != std::string::npos; }); });
        renderer.Ripples(ripples);
        if (const auto seen = placed || point >= 0 ? std::nullopt : Scene::ViewOfPlayer(m, game.State()))
        {
            view.eye = seen->eye, view.turn = seen->turn, view.width_angle = seen->width_angle;
            std::printf("the player sees from %g %g %g, %d %d %d, %g degrees\n", view.eye.x, view.eye.y, view.eye.z, view.turn.pitch, view.turn.yaw, view.turn.roll, view.width_angle);
        }
        else if (!placed)
        {
            point = std::max(point, 0);
            for (ScriptObject& o : const_cast<std::deque<ScriptObject>&>(m.World().Objects()))
            {
                if (o.type && o.data && o.path.find(u"Default__") == o.path.npos && m.Program().IsA(o.type->id, m.Program().Find(u"Engine.NavigationPoint")) && point-- == 0)
                {
                    view.eye = Field<Vector>(m, o, u"Location"), view.turn = Field<Rotator>(m, o, u"Rotation");
                    view.eye.z += 60;
                    std::printf("%s at %g %g %g, %d %d\n", PlainText(o.path).c_str(), view.eye.x, view.eye.y, view.eye.z, view.turn.pitch, view.turn.yaw);
                    break;
                }
            }
        }
        if (list)
        {
            for (const auto& film : FilmsOf(game.State()).loaded)
                std::printf("  film %s%s%s%s\n", film->info ? PlainText(film->info->path).c_str() : "?", film->shown ? ", shown" : "", film->plays ? ", plays" : "", film->takes_keys ? ", takes keys" : "");
            std::map<std::string, int> kinds;
            for (ScriptObject& o : const_cast<std::deque<ScriptObject>&>(m.World().Objects()))
                if (o.type && o.data && Steps::Is(m, o, u"Engine.Actor") && o.path.find(u"Default__") == o.path.npos)
                {
                    const Vector at = Field<Vector>(m, o, u"Location");
                    if (kinds[PlainText(m.Program().Path(o.type->id))]++ < 3)
                        std::printf("%s %g %g %g\n", PlainText(o.path).c_str(), at.x, at.y, at.z);
                }
            for (ScriptObject& o : const_cast<std::deque<ScriptObject>&>(m.World().Objects()))
                if (o.stored && o.path.find(u"PersistentLevel") != o.path.npos)
                {
                    const Package& package = m.Program().PackageAt(o.stored.package);
                    const std::u16string name = package.ClassName(package.Exports()[size_t(o.stored.object) - 1]);
                    if (name.ends_with(u"Component") || name.ends_with(u"Model"))
                        kinds["stored " + PlainText(name)]++;
                }
            for (auto& [k, n] : kinds)
                std::printf("%5d %s\n", n, k.c_str());
        }
        std::vector<uint8_t> rgba;
        for (int i = 0; i < draws; i++)
        {
            if (!renderer.Draw(view, 1280, 720, tones) || !window.device->ReadTexture(*renderer.Picture(), rgba))
                return std::printf("not drawn: %s\n", renderer.Error().c_str()), 1;
            if (list && renderer.Counted().particles)
                std::printf("turn %d: %u particles\n", turns - draws + i, renderer.Counted().particles);
            turn();
        }
        if (!renderer.Draw(view, 1280, 720, tones) || (films && !renderer.DrawFilms()) || !window.device->ReadTexture(*renderer.Picture(), rgba))
            return std::printf("not drawn: %s\n", renderer.Error().c_str()), 1;
        const auto& c = renderer.Counted();
        std::printf("%u components, %u parts, %u triangles, %u particles, %u left out\n", c.components, c.parts, c.triangles, c.particles, c.left_out);
        std::set<uint32_t> colors;
        for (size_t i = 0; i < rgba.size(); i += 4)
            colors.insert(uint32_t(rgba[i]) << 16 | uint32_t(rgba[i + 1]) << 8 | rgba[i + 2]);
        std::printf("%zu colors\n", colors.size());
        const Scene::Finish last = Scene::FinishOf(m, [](const std::string&) {});
        std::printf("last step %s, shadows %g, high %g %g %g, middle %g, less color %g, edges %g %g, %s\n", last.ShaderKind().c_str(), last.shadows.x, last.high.x, last.high.y, last.high.z,
                    last.middle.x, last.less_color, last.dark_edges, last.dark_edges_size, last.smooth ? "smooth" : "not smooth");
        if (picture)
        {
            std::ofstream to(picture, std::ios::binary);
            to << "P6\n1280 720\n255\n";
            const std::array<uint32_t, 256> ramp = Scene::ScreenRamp(); // as the television gets it
            for (uint8_t& one : rgba)
                one = uint8_t(((ramp[one] & 1023) * 255 + 511) / 1023);
            for (size_t i = 0; i < rgba.size(); i += 4)
                to.write(reinterpret_cast<const char*>(&rgba[i]), 3);
        }
        if (c.parts < least_parts || colors.size() < least_colors || troubles)
            return std::printf("FAIL: too little of it, or something could not be drawn\n"), 1;
    }
    catch (const std::exception& e)
    {
        return std::printf("ERROR: %s\n", e.what()), 1;
    }
    return 0;
}
