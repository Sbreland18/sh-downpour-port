#include "scene_renderer.h"

#include "text.h"
#include "engine.h"
#include "light_environments.h"
#include "poses.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "value_lines.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <numbers>

namespace Native::Scene
{
    using Steps::Is;

    namespace
    {
        constexpr Rhi::Format kColor = Rhi::Format::R16G16B16A16_FLOAT, kDepth = Rhi::Format::D32_FLOAT_S8;

        constexpr Rhi::Format kBeside = Rhi::Format::R8G8B8A8_UNORM;
        constexpr float kNear = 10, kLess = 0.999f; // 1 - the original's Z_PRECISION
        // How the shaders get the distance back from the depth. The original keeps 1 - the depth and tells them other numbers, for the same distance.

        // From the world to the eye; and to the screen from a world whose middle is the eye, as the original draws (82823208): far from the
        // middle of a level small differences are kept. Without z of the far end
        // `shape`: how high the picture is for its width
        Seeing Look(const View& view, float shape)
        {
            Seeing seen;
            seen.eye = view.eye;
            Matrix axes;
            axes.m = { { { 0, 0, 1, 0 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 1 } } };
            seen.axes = Matrix::FromRotationAndOrigin(view.turn, {}).Transposed() * axes;
            const float slope = std::tan(view.width_angle * std::numbers::pi_v<float> / 360);
            seen.lens.m = { { { 1 / slope, 0, 0, 0 }, { 0, 1 / shape / slope, 0, 0 }, { 0, 0, kLess, 1 }, { 0, 0, -kNear * kLess, 0 } } };
            return seen;
        }

        bool Unlit(ScriptMachine& m, const Material& material)
        {
            constexpr uint8_t kUnlit = 2; // MLM_Unlit
            return material.base && Field<uint8_t>(m, *material.base, u"LightingModel") == kUnlit;
        }

        Rhi::AddressMode Repeat(uint8_t way) { return way == 1 ? Rhi::AddressMode::Clamp : way == 2 ? Rhi::AddressMode::Mirror : Rhi::AddressMode::Wrap; }
    }

    void ShowMore(View& view, float shape)
    {
        constexpr float kShape = 16.0f / 9, kHalf = std::numbers::pi_v<float> / 360;
        if (shape > kShape)
            view.width_angle = std::atan(std::tan(view.width_angle * kHalf) * (shape / kShape)) / kHalf;
    }

    std::optional<View> ViewOfPlayer(ScriptMachine& m, const EngineState& state)
    {
        const ScriptArray* const players = state.engine ? &Field<ScriptArray>(m, *state.engine, u"GamePlayers") : nullptr;
        ScriptObject* const player = players && players->count ? m.Use(Steps::At(*players, 0)) : nullptr;
        ScriptObject* const who = player ? m.Use(Field<ScriptObject*>(m, *player, u"Actor")) : nullptr;
        ScriptObject* const camera = who ? m.Use(Field<ScriptObject*>(m, *who, u"PlayerCamera")) : nullptr;
        if (!camera)
            return std::nullopt;
        const Members seen = Inside(m, *camera, u"CameraCache").Inside(u"POV");
        View view;
        view.eye = seen.Get<Vector>(u"Location"), view.turn = seen.Get<Rotator>(u"Rotation"), view.width_angle = seen.Get<float>(u"FOV");
        return view;
    }

    SceneRenderer::SceneRenderer(Rhi::Device& device, ScriptMachine& m, EngineState& state, ReadOutside outside, ShaderCache general, std::function<void(const std::string&)> trouble)
        : m_device(device), m_machine(m), m_outside(std::move(outside)), m_trouble(std::move(trouble)), m_materials(m), m_shaders(device), m_state(state), m_falling(m, state), m_steps(device, std::move(general)), m_ripples(device, m_steps), m_boxes(device)
    {
        m_films = std::make_unique<DrawnFilms>(device, m, state, [this](ScriptObject& picture) -> Show::FilmRenderer::Found {
            const Loaded* const loaded = PictureOf(&picture);
            return loaded ? Show::FilmRenderer::Found{ loaded->texture.get(), loaded->gamma } : Show::FilmRenderer::Found{};
        }, [this](const std::string& what) { Trouble(what); });
        // All of these wait until a picture is drawn, which may be in another thread's time
        state.clear_picture = [&state](ScriptObject& picture) {
            std::erase_if(state.smeared, [&](const auto& one) { return !one.to && one.from == &picture; }), state.smeared.push_back({ &picture, nullptr, 0, 0, 0 });
        };
        state.blur_picture = [&state](ScriptObject& from, ScriptObject& to, float blur, float scale, float darkening) {
            std::erase_if(state.smeared, [&](const auto& one) { return one.to == &to; }), state.smeared.push_back({ &from, &to, blur, scale, darkening });
        };
        state.paint_wounds = [&state](ScriptObject& picture, ScriptObject* spot, const std::vector<EngineState::Spot>& spots) {
            std::erase_if(state.wounded, [&](const auto& one) { return one.picture == &picture; }), state.wounded.push_back({ &picture, spot, spots });
        };
        const uint32_t white = 0xFFFFFFFF;
        Rhi::TextureDesc desc;
        desc.name = "White";
        m_white.texture = device.CreateTexture(desc);
        desc.kind = Rhi::TextureKind::Cube;
        m_white_cube.texture = device.CreateTexture(desc), m_white_cube.cube = true;
        for (uint32_t face = 0; face < 6; face++)
            device.UploadTexture(*m_white_cube.texture, &white, 4, face);
        device.UploadTexture(*m_white.texture, &white, 4);
        for (Loaded* const one : { &m_white, &m_white_cube })
            one->index = device.TextureIndex(*one->texture, {}), one->sampler = device.SamplerIndex({});
        Rhi::SamplerDesc exact;
        exact.u = exact.v = Rhi::AddressMode::Clamp, exact.min = exact.mag = exact.mip = Rhi::Filter::Point;
        m_exact = device.SamplerIndex(exact);
        Rhi::SamplerDesc of_waves; // 828F9920: nothing beyond their sides
        of_waves.u = Rhi::AddressMode::Border;
        m_of_waves = device.SamplerIndex(of_waves);
        Rhi::SamplerDesc of_ripples;
        of_ripples.u = of_ripples.v = of_ripples.w = Rhi::AddressMode::Clamp, of_ripples.mip = Rhi::Filter::Point;
        m_of_ripples = m_even = device.SamplerIndex(of_ripples); // 82390C20
        const float ones[4] = { 1, 1, 1, 1 }, nothing[4] = {};
        m_ones = Make(ones, sizeof(ones), 0, Rhi::Format::R32G32B32A32_FLOAT, "Ones");
        m_nothing = Make(nothing, sizeof(nothing), 0, Rhi::Format::R32G32B32A32_FLOAT, "Nothing");
    }
    SceneRenderer::~SceneRenderer() { m_state.clear_picture = nullptr, m_state.blur_picture = nullptr, m_state.paint_wounds = nullptr, m_state.smeared.clear(), m_state.wounded.clear(); }

    void SceneRenderer::Trouble(const std::string& what)
    {
        if (m_troubles[what]++ == 0 && m_trouble)
            m_trouble(what);
    }

    SceneRenderer::Stream SceneRenderer::Make(const void* data, size_t bytes, uint32_t stride, Rhi::Format format, const char* name)
    {
        Stream made{ m_device.CreateBuffer(uint32_t(std::max(bytes, size_t(4)) + 3 & ~size_t(3)), name), stride, format };
        if (made.buffer && bytes)
        {
            std::vector<std::byte> whole((bytes + 3) & ~size_t(3)); // it is sent in words
            std::memcpy(whole.data(), data, bytes);
            m_device.UploadBuffer(*made.buffer, 0, whole.data(), uint32_t(whole.size()));
        }
        return made;
    }

    // The shaders want 0 to 255 for a part of a direction, as the console's chip gives it.
    SceneRenderer::Stream SceneRenderer::Wide(const std::vector<std::array<uint8_t, 4>>& from, const char* name)
    {
        std::vector<Color> to;
        for (const auto& one : from)
            to.push_back({ float(one[0]), float(one[1]), float(one[2]), float(one[3]) });
        return Make(to.data(), to.size() * 16, 16, Rhi::Format::R32G32B32A32_FLOAT, name);
    }

    SceneRenderer::Mesh SceneRenderer::Made(DrawnMesh&& read)
    {
        Mesh mesh;
        mesh.middle = read.middle, mesh.radius = read.radius, mesh.light_set = read.light_set;
        mesh.to_bones = std::move(read.to_bones);
        for (DrawnLevel& data : read.levels)
        {
            Level& level = mesh.levels.emplace_back();
            level.places = Make(data.places.data(), data.places.size() * 12, 12, Rhi::Format::R32G32B32_FLOAT, "Places");
            level.along = Wide(data.along, "Along"), level.away = Wide(data.away, "Away");
            for (uint32_t set = 0; set < data.picture_sets; set++)
            {
                std::vector<std::array<float, 2>> one;
                for (size_t i = set; i < data.picture_places.size(); i += data.picture_sets)
                    one.push_back(data.picture_places[i]);
                level.pictures.push_back(Make(one.data(), one.size() * 8, 8, Rhi::Format::R32G32_FLOAT, "Places on pictures"));
            }
            if (!data.bones.empty())
                level.bones = Wide(data.bones, "Bones"), level.weights = Make(data.weights.data(), data.weights.size() * 4, 4, Rhi::Format::R8G8B8A8_UNORM, "Weights");
            if (!data.colors.empty())
                level.colors = Make(data.colors.data(), data.colors.size() * 4, 4, Rhi::Format::R8G8B8A8_UNORM, "Colors");
            level.order = Make(data.order.data(), data.order.size() * 2, 2, Rhi::Format::R16_UINT, "Triangles").buffer;
            data.colors = {}, data.bones = {}, data.weights = {}; // the rest is for marks on it
            level.data = std::move(data);
        }
        return mesh;
    }

    const SceneRenderer::Mesh* SceneRenderer::MeshOf(ScriptObject& object, bool with_bones)
    {
        const auto [it, is_new] = m_meshes.try_emplace(&object);
        if (!is_new)
            return it->second.get();
        try
        {
            it->second = std::make_unique<Mesh>(Made(with_bones ? ReadDrawnSkin(m_machine, object) : ReadDrawnMesh(m_machine, object)));
        }
        catch (const FormatError& e)
        {
            Trouble(PlainText(object.path) + ": " + e.what());
        }
        return it->second.get();
    }

    void SceneRenderer::Send(Lit& light)
    {
        for (ComponentLevel& level : light.levels)
        {
            const auto& both = level.light.with_direction;
            light.first.push_back(both.empty() ? Stream{} : Make(both.data(), both.size() * 8, 8, Rhi::Format::R8G8B8A8_UNORM, "Light on corners"));
            light.colors.push_back(level.colors.empty() ? Stream{} : Make(level.colors.data(), level.colors.size() * 4, 4, Rhi::Format::R8G8B8A8_UNORM, "Colors"));
        }
    }

    const SceneRenderer::Built* SceneRenderer::BuiltOf(ScriptObject& component)
    {
        const auto [it, is_new] = m_built.try_emplace(&component);
        if (!is_new)
            return it->second.get();
        try
        {
            DrawnWalls read = ReadDrawnWalls(m_machine, component);
            auto built = std::make_unique<Built>();
            built->mesh = Made(std::move(read.mesh));
            for (ComponentLevel& light : read.light)
            {
                Lit& lit = built->lights.emplace_back();
                lit.levels.push_back(std::move(light));
                Send(lit);
            }
            it->second = std::move(built);
        }
        catch (const FormatError& e)
        {
            Trouble(PlainText(component.path) + ": " + e.what());
        }
        return it->second.get();
    }

    const SceneRenderer::Lit& SceneRenderer::LightOf(ScriptObject& component)
    {
        const auto [it, is_new] = m_lights.try_emplace(&component);
        Lit& light = it->second;
        if (!is_new)
            return light;
        try
        {
            light.levels = Is(m_machine, component, u"Engine.TerrainComponent") ? ReadGroundLight(m_machine, component) : Is(m_machine, component, u"Engine.FluidSurfaceComponent") ? ReadWaterLight(m_machine, component) : ReadComponentLevels(m_machine, component);
        }
        catch (const FormatError& e)
        {
            Trouble(PlainText(component.path) + ": " + e.what());
        }
        Send(light);
        return light;
    }

    const SceneRenderer::Land* SceneRenderer::LandOf(ScriptObject& component)
    {
        const auto [it, is_new] = m_lands.try_emplace(&component);
        if (!is_new)
            return it->second.get();
        try
        {
            const auto part = m_state.ground_parts.find(&component);
            if (part == m_state.ground_parts.end())
                throw FormatError("ground that is in no package");
            auto land = std::make_unique<Land>();
            land->drawn = GroundToDraw(m_machine, component, part->second);
            DrawnGround& drawn = land->drawn;
            if (drawn.order.empty())
                return nullptr;
            Level& level = land->mesh.levels.emplace_back();
            level.places = Make(drawn.places.data(), drawn.places.size() * 16, 16, Rhi::Format::R32G32B32A32_FLOAT, "Places of ground");
            level.along = Make(drawn.slopes.data(), drawn.slopes.size() * 8, 8, Rhi::Format::R32G32_FLOAT, "Slopes of ground");
            if (!drawn.coarser.empty())
                level.away = Make(drawn.coarser.data(), drawn.coarser.size() * 16, 16, Rhi::Format::R32G32B32A32_FLOAT, "Coarser ground");
            level.order = Make(drawn.order.data(), drawn.order.size() * 2, 2, Rhi::Format::R16_UINT, "Triangles of ground").buffer;
            DrawnPart& whole = level.data.parts.emplace_back();
            whole.triangles = uint32_t(drawn.order.size() / 3), whole.highest = uint32_t(drawn.places.size()) - 1;
            drawn.places = {}, drawn.slopes = {}, drawn.order = {};
            it->second = std::move(land);
        }
        catch (const FormatError& e)
        {
            Trouble(PlainText(component.path) + ": " + e.what());
        }
        return it->second.get();
    }

    const SceneRenderer::Sea* SceneRenderer::SeaOf(ScriptObject& component)
    {
        const auto water = m_state.waters.find(&component);
        if (water == m_state.waters.end())
            return nullptr;
        Sea& sea = m_seas[&component];
        sea.drawn = WaterToDraw(m_machine, component, *water->second, m_ahead);
        DrawnWater& drawn = sea.drawn;
        if (sea.mesh.levels.empty())
            sea.mesh.levels.emplace_back().data.parts.emplace_back();
        Level& level = sea.mesh.levels[0];
        const size_t corners = drawn.corners.size() * sizeof(DrawnWater::Corner), order = drawn.order.size() * 2;
        if (!level.places.buffer || level.places.buffer->Size() < corners)
            level.places.buffer = m_device.CreateBuffer(uint32_t(corners), "Corners of water");
        if (!level.order || level.order->Size() < order)
            level.order = m_device.CreateBuffer(uint32_t(order), "Triangles of water");
        if (!level.places.buffer || !level.order)
            return Trouble(PlainText(component.path) + ": no memory for water"), nullptr;
        level.places.stride = sizeof(DrawnWater::Corner);
        m_device.UploadBuffer(*level.places.buffer, 0, drawn.corners.data(), uint32_t(corners));
        m_device.UploadBuffer(*level.order, 0, drawn.order.data(), uint32_t(order));
        DrawnPart& whole = level.data.parts[0];
        whole.triangles = uint32_t(drawn.order.size() / 3), whole.highest = uint32_t(drawn.corners.size()) - 1;
        if (drawn.waves)
        {
            if (!sea.heights || sea.heights->Width() != drawn.across || sea.heights->Height() != drawn.down)
            {
                Rhi::TextureDesc desc;
                desc.width = drawn.across, desc.height = drawn.down, desc.format = Rhi::Format::R16G16B16A16_FLOAT, desc.name = "Waves";
                sea.heights = m_device.CreateTexture(desc);
                if (!sea.heights)
                    return Trouble(PlainText(component.path) + ": no memory for waves"), nullptr;
                sea.index = m_device.TextureIndex(*sea.heights, {});
            }
            m_device.UploadTexture(*sea.heights, drawn.heights.data(), drawn.across * 8);
        }
        return &sea;
    }

    const char* SceneRenderer::ShapeOf(const Piece& piece)
    {
        if (piece.sea)
            return piece.waves ? "FFluidTessellationVertexFactory" : "FFluidVertexFactory";
        if (piece.land)
            return piece.land->drawn.coarser.empty() ? piece.mark ? "FTerrainDecalVertexFactory" : "FTerrainVertexFactory" : piece.mark ? "FTerrainMorphDecalVertexFactory" : "FTerrainMorphVertexFactory";
        return piece.mark ? "FLocalDecalVertexFactory" : piece.mesh->to_bones.empty() ? "FLocalVertexFactory" : "FGPUSkinVertexFactory";
    }

    const SceneRenderer::Mark* SceneRenderer::MarkOn(ScriptObject& object, ScriptObject& surface, const Mesh& mesh, const Lit& light)
    {
        ScriptMachine& m = m_machine;
        std::vector<float> now;
        const auto know = [&](const auto& what) {
            std::array<float, sizeof(what) / sizeof(float)> all;
            std::memcpy(all.data(), &what, sizeof(all));
            now.insert(now.end(), all.begin(), all.end());
        };
        know(Field<Matrix>(m, surface, u"LocalToWorld"));
        for (const char16_t* const name : { u"HitLocation", u"HitTangent", u"HitBinormal", u"HitNormal" })
            know(Field<Vector>(m, object, name));
        for (const char16_t* const name : { u"Width", u"Height", u"TileX", u"TileY", u"OffsetX", u"OffsetY", u"NearPlane", u"FarPlane", u"BackfaceAngle" })
            know(Field<float>(m, object, name));
        Mark& mark = m_marks[{ &object, &surface }];
        if (mark.known == now)
            return &mark;
        mark = {};
        const DrawnLevel& data = mesh.levels[0].data;
        try
        {
            mark.cut = CutMark(m, m_state, object, surface, data, mesh.light_set, light.levels.empty() ? StoredLight::None : light.levels[0].light.kind);
        }
        catch (const ScriptError& e)
        {
            Trouble(PlainText(object.path) + ": " + e.what());
        }
        mark.known = std::move(now);
        const std::vector<MarkCorner>& corners = mark.cut.corners;
        if (corners.empty())
            return &mark;
        Level& level = mark.mesh.levels.emplace_back();
        std::vector<Vector> places;
        std::vector<std::array<uint8_t, 4>> along, away;
        std::vector<std::array<float, 2>> on_light;
        for (const MarkCorner& one : corners)
            places.push_back(one.place), along.push_back(data.along[one.of]), away.push_back(data.away[one.of]), on_light.push_back(one.place_of_light);
        level.places = Make(places.data(), places.size() * 12, 12, Rhi::Format::R32G32B32_FLOAT, "Places of a mark");
        level.along = Wide(along, "Along a mark"), level.away = Wide(away, "Away from a mark");
        level.pictures.push_back(Make(on_light.data(), on_light.size() * 8, 8, Rhi::Format::R32G32_FLOAT, "Places on pictures of a mark"));
        level.order = Make(mark.cut.order.data(), mark.cut.order.size() * 2, 2, Rhi::Format::R16_UINT, "Triangles of a mark").buffer;
        DrawnPart& part = level.data.parts.emplace_back();
        part.triangles = uint32_t(mark.cut.order.size() / 3), part.highest = uint32_t(corners.size()) - 1;
        if (!light.levels.empty())
        {
            const ComponentLevel& its = light.levels[0];
            ComponentLevel& own = mark.light.levels.emplace_back();
            own.light = its.light, own.light.with_direction.clear(), own.light.plain.clear();
            for (const MarkCorner& one : corners)
            {
                if (one.of < its.light.with_direction.size())
                    own.light.with_direction.push_back(its.light.with_direction[one.of]);
            }
            const auto& both = own.light.with_direction;
            mark.light.first.push_back(both.empty() ? Stream{} : Make(both.data(), both.size() * 8, 8, Rhi::Format::R8G8B8A8_UNORM, "Light on corners of a mark"));
        }
        return &mark;
    }

    std::vector<SceneRenderer::Piece> SceneRenderer::Marks(std::deque<FallingLight>& falling)
    {
        ScriptMachine& m = m_machine;
        std::vector<Piece> all;
        std::vector<std::pair<int32_t, size_t>> order;
        for (const auto& [on, marks] : m_state.marks_on)
        {
            ScriptObject& surface = const_cast<ScriptObject&>(*on);
            for (ScriptObject* const object : marks)
            {
                if (!Field<bool>(m, *object, u"bAttached") || Field<bool>(m, *object, u"HiddenGame") || !IsSeen(surface))
                    continue;
                if (Is(m, surface, u"Engine.TerrainComponent"))
                {
                    const Land* const land = Field<bool>(m, *object, u"bProjectOnTerrain") ? LandOf(surface) : nullptr;
                    if (!land)
                        continue;
                    const Lit& light = LightOf(surface);
                    const bool stored = !light.levels.empty() && light.levels[0].light.kind != StoredLight::None;
                    DrawnMark& mark = m_marks[{ object, &surface }].cut = MarkOnGround(m, *object, surface);
                    Piece piece{ &surface, &land->mesh, &light, &falling.emplace_back(m_falling.On(surface, stored)), 0, &m_materials.Of(m.Use(Field<ScriptObject*>(m, *object, u"DecalMaterial"))) };
                    piece.land = land, piece.mark = &mark, piece.nearer = Field<float>(m, *object, u"DepthBias") * 0.1f;
                    all.push_back(piece);
                    order.push_back({ Field<int32_t>(m, *object, u"SortOrder"), order.size() });
                    continue;
                }
                if (!Is(m, surface, u"Engine.StaticMeshComponent"))
                {
                    Trouble(PlainText(object->path) + ": a mark on something else than a mesh without bones");
                    continue;
                }
                ScriptObject* const worn = m.Use(Field<ScriptObject*>(m, surface, u"StaticMesh"));
                const Mesh* const mesh = worn ? MeshOf(*worn, false) : nullptr;
                if (!mesh || mesh->levels.empty())
                    continue;
                const Mark& mark = *MarkOn(*object, surface, *mesh, LightOf(surface));
                if (mark.mesh.levels.empty())
                    continue;
                const bool stored = !mark.light.levels.empty() && mark.light.levels[0].light.kind != StoredLight::None;
                Piece piece{ &surface, &mark.mesh, &mark.light, &falling.emplace_back(m_falling.On(surface, stored)), 0, &m_materials.Of(m.Use(Field<ScriptObject*>(m, *object, u"DecalMaterial"))) };
                piece.mark = &mark.cut, piece.nearer = Field<float>(m, *object, u"DepthBias");
                all.push_back(piece);
                order.push_back({ Field<int32_t>(m, *object, u"SortOrder"), order.size() });
            }
        }
        std::ranges::sort(order);
        std::vector<Piece> sorted;
        for (const auto& [number, at] : order)
            sorted.push_back(all[at]);
        return sorted;
    }

    SceneRenderer::What SceneRenderer::WhatIs(const ObjectType& type)
    {
        const auto [known, added] = m_kinds.try_emplace(&type, What::Nothing);
        if (added)
        {
            const ScriptProgram& all = m_machine.Program();
            if (type.id == all.Find(u"Engine.SceneCaptureReflectComponent"))
                known->second = What::Mirror;
            else if (type.id == all.Find(u"Engine.SceneCapture2DComponent"))
                known->second = What::Camera;
            else if (type.id == all.Find(u"Engine.SceneCaptureDepthComponent"))
                known->second = What::Above;
            else
                for (const auto& [cls, what] : { std::pair(u"SHGame.SHSpecialEffectsManager", What::LevelEffects), std::pair(u"Engine.ParticleSystemComponent", What::Particles),
                         std::pair(u"Engine.LensFlareComponent", What::Flare), std::pair(u"Engine.TerrainComponent", What::Ground), std::pair(u"Engine.ModelComponent", What::Walls), std::pair(u"Engine.FluidSurfaceComponent", What::Water),
                         std::pair(u"Engine.SkeletalMeshComponent", What::Skin), std::pair(u"Engine.StaticMeshComponent", What::Mesh), std::pair(u"Engine.FoliageComponent", What::Copies) })
                    if (known->second == What::Nothing && all.IsA(type.id, all.Find(cls)))
                        known->second = what;
        }
        return known->second;
    }

    void SceneRenderer::Look()
    {
        m_there.clear();
        const ObjectType* last = nullptr;
        What what = What::Nothing;
        for (const std::deque<ScriptObject>* const some : { &m_machine.World().Objects(), &m_machine.World().Made() })
        {
            for (const ScriptObject& one : *some)
            {
                if (!one.type || !one.data)
                    continue;
                if (one.type != last)
                    what = WhatIs(*one.type), last = one.type;
                if (what != What::Nothing)
                    m_there.push_back({ const_cast<ScriptObject*>(&one), what });
            }
        }
    }

    bool SceneRenderer::IsSeen(ScriptObject& c)
    {
        ScriptMachine& m = m_machine;
        if (!Field<bool>(m, c, u"bAttached") || Field<bool>(m, c, u"HiddenGame"))
            return false;
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
        return !owner || !Field<bool>(m, *owner, u"bHidden") || Field<bool>(m, c, u"bIgnoreOwnerHidden");
    }

    // 8283DBF8: whether all of the box around it is farther away than anything that is drawn
    bool SceneRenderer::IsTooFar(ScriptObject& c, const View& view)
    {
        if (!(view.farthest > 0))
            return false;
        const Members bounds = Inside(m_machine, c, u"Bounds");
        const Vector &middle = bounds.Get<Vector>(u"Origin"), &half = bounds.Get<Vector>(u"BoxExtent");
        const auto beside = [](float from, float to, float half) { return std::max(std::fabs(from - to) - half, 0.0f); };
        const float x = beside(middle.x, view.eye.x, half.x), y = beside(middle.y, view.eye.y, half.y), z = beside(middle.z, view.eye.z, half.z);
        return x * x + y * y + z * z > view.farthest * view.farthest;
    }

    // 823A7010: whether the box around it reaches into what the eye sees
    bool SceneRenderer::IsInView(ScriptObject& c, const View& view)
    {
        const Members bounds = Inside(m_machine, c, u"Bounds");
        const Vector &middle = bounds.Get<Vector>(u"Origin"), &half = bounds.Get<Vector>(u"BoxExtent");
        const Vector from{ middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z };
        if (IsTooFar(c, view))
            return false;
        const float aside = 1 / m_seeing.lens.m[0][0], upwards = 1 / m_seeing.lens.m[1][1];
        const auto outside = [&](const Vector& side, float slope) { // a plane through the eye that leans by so much from straight ahead
            const Vector away{ side.x - m_ahead.x * slope, side.y - m_ahead.y * slope, side.z - m_ahead.z * slope };
            return from.x * away.x + from.y * away.y + from.z * away.z > std::fabs(away.x) * half.x + std::fabs(away.y) * half.y + std::fabs(away.z) * half.z;
        };
        if (!m_seeing.lens.m[2][3]) // things do not get smaller farther away
        {
            const auto beside = [&](const Vector& side, float reach) {
                return std::fabs(from.x * side.x + from.y * side.y + from.z * side.z) > reach + std::fabs(side.x) * half.x + std::fabs(side.y) * half.y + std::fabs(side.z) * half.z;
            };
            return !beside(m_right, aside) && !beside(m_up, upwards);
        }
        const Vector left{ -m_right.x, -m_right.y, -m_right.z }, below{ -m_up.x, -m_up.y, -m_up.z };
        return !outside(m_right, aside) && !outside(left, aside) && !outside(m_up, upwards) && !outside(below, upwards);
    }

    // 82841780: when it was drawn, by which the engine knows what need not move
    void SceneRenderer::Remember(ScriptObject& c)
    {
        ScriptMachine& m = m_machine;
        const float now = Field<float>(m, *Steps::WorldInfo(m_state), u"TimeSeconds");
        Field<float>(m, c, u"LastRenderTime") = now;
        if (ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner")))
            Field<float>(m, *owner, u"LastRenderTime") = now;
        if (const auto its = m_state.marks_on.find(&c); its != m_state.marks_on.end())
            for (ScriptObject* const mark : its->second)
                Field<float>(m, *mark, u"LastRenderTime") = now;
    }

    const SceneRenderer::Loaded* SceneRenderer::PictureOf(ScriptObject* picture)
    {
        picture = m_machine.Use(picture);
        if (!picture)
            return nullptr;
        const auto [it, is_new] = m_pictures.try_emplace(picture);
        Loaded& loaded = it->second;
        if (!is_new)
            return loaded.texture ? &loaded : nullptr;
        const auto read = [&](const ScriptObject& one) {
            if (!one.stored)
                throw FormatError("it is in no package");
            const Package& package = m_machine.Program().PackageAt(one.stored.package);
            return ReadPicture(package, package.Exports()[size_t(one.stored.object) - 1], m_outside);
        };
        const bool known = picture->type && picture->data; // those with stored light are of a class that no script knows
        try
        {
            std::vector<PictureData> faces;
            if (known && Is(m_machine, *picture, u"Engine.TextureRenderTarget2D")) // films paint on it. How it begins
            {
                Rhi::TextureDesc desc;
                desc.width = uint32_t(std::max(1, Field<int32_t>(m_machine, *picture, u"SizeX"))), desc.height = uint32_t(std::max(1, Field<int32_t>(m_machine, *picture, u"SizeY")));
                desc.format = Rhi::Format::R8G8B8A8_UNORM, desc.render_target = true, desc.name = "Picture that films are painted on";
                const Color empty = Field<Color>(m_machine, *picture, u"ClearColor");
                loaded.painted = true, loaded.texture = m_device.CreateTexture(desc);
                if (!loaded.texture)
                    throw FormatError("no memory for it");
                m_device.ClearTexture(*loaded.texture, empty.data());
                // 82499748: what it holds has the screen's gamma, if nothing else is said
                float gamma = Field<float>(m_machine, *picture, u"TargetGamma");
                if (!(gamma > 0.001))
                    gamma = Field<uint8_t>(m_machine, *picture, u"Format") == 9 || Field<bool>(m_machine, *picture, u"bForceLinearGamma") ? 1.0f : Finish{}.gamma;
                loaded.gamma = std::abs(gamma - 1) >= 0.0001;
                loaded.index = m_device.TextureIndex(*loaded.texture, {}) | (loaded.gamma ? 1u << 24 : 0u);
                Rhi::SamplerDesc how;
                how.u = Repeat(Field<uint8_t>(m_machine, *picture, u"AddressX")), how.v = Repeat(Field<uint8_t>(m_machine, *picture, u"AddressY"));
                loaded.sampler = m_device.SamplerIndex(how);
                return &loaded;
            }
            if (known && Is(m_machine, *picture, u"Engine.TextureCube"))
            {
                loaded.cube = true;
                for (const char16_t* const face : { u"FacePosX", u"FaceNegX", u"FacePosY", u"FaceNegY", u"FacePosZ", u"FaceNegZ" })
                {
                    ScriptObject* const one = m_machine.Use(Field<ScriptObject*>(m_machine, *picture, face));
                    if (!one)
                        throw FormatError("a side of it is missing");
                    faces.push_back(read(*one));
                }
            }
            else if (!known || Is(m_machine, *picture, u"Engine.Texture2D"))
                faces.push_back(read(*picture));
            else
                throw FormatError("a picture that is made while the game runs: " + PlainText(m_machine.Program().Path(picture->type->id)));
            const PictureData& first = faces[0];
            constexpr Rhi::Format kFormats[] = { Rhi::Format::BC1_UNORM, Rhi::Format::BC2_UNORM, Rhi::Format::BC3_UNORM, Rhi::Format::R8_UNORM, Rhi::Format::R8G8B8A8_UNORM };
            Rhi::TextureDesc desc;
            desc.width = first.width, desc.height = first.height, desc.format = kFormats[first.kind], desc.name = "Picture", desc.mips = uint32_t(first.smaller.size()) + 1;
            if (loaded.cube)
                desc.kind = Rhi::TextureKind::Cube;
            loaded.texture = m_device.CreateTexture(desc);
            if (!loaded.texture)
                throw FormatError("no memory for it");
            for (uint32_t i = 0; i < faces.size(); i++)
            {
                if (faces[i].width != first.width || faces[i].height != first.height || faces[i].kind != first.kind || faces[i].smaller.size() != first.smaller.size())
                    throw FormatError("sides that are not alike");
                m_device.UploadTexture(*loaded.texture, faces[i].bytes.data(), faces[i].RowSize(), i);
                for (uint32_t less = 1; less < desc.mips; less++)
                    m_device.UploadTexture(*loaded.texture, faces[i].smaller[less - 1].bytes.data(), faces[i].smaller[less - 1].RowSize(), i, less);
            }
            Rhi::Swizzle order;
            if (first.kind == PictureData::Gray)
                order = { { 0, 0, 0, 5 } };
            loaded.gamma = first.gamma;
            loaded.index = m_device.TextureIndex(*loaded.texture, order) | (first.gamma ? 1u << 24 : 0u);
            Rhi::SamplerDesc how;
            how.anisotropy = 4, how.mip = Rhi::Filter::Linear;
            if (known && !loaded.cube)
                how.u = Repeat(Field<uint8_t>(m_machine, *picture, u"AddressX")), how.v = Repeat(Field<uint8_t>(m_machine, *picture, u"AddressY"));
            loaded.sampler = m_device.SamplerIndex(how);
        }
        catch (const std::exception& e)
        {
            Trouble(PlainText(picture->path) + ": " + e.what());
            loaded.texture.reset();
        }
        return loaded.texture ? &loaded : nullptr;
    }

    // 823F1CD0: how the bones of a part have moved since the mesh was made. 8272E7F0 works it out
    void SceneRenderer::PutBones(const Piece& piece, const CompiledShader& shader, Constants& values)
    {
        ScriptMachine& m = m_machine;
        ScriptObject& c = *piece.component;
        const Mesh& mesh = *piece.mesh;
        const DrawnLevel& level = mesh.levels[0].data;
        const std::vector<uint16_t>& group = level.groups[level.parts[piece.part].group];
        const ScriptArray& others = Field<ScriptArray>(m, c, u"ParentBoneMap");
        ScriptObject* const parent = size_t(others.count) == mesh.to_bones.size() ? m.Use(Field<ScriptObject*>(m, c, u"ParentAnimComponent")) : nullptr;
        ScriptObject& posed = parent ? *parent : c;
        const ScriptArray& pose = Field<ScriptArray>(m, posed, u"SpaceBases");
        std::vector<Color> rows;
        for (const uint16_t bone : group)
        {
            const int32_t at = bone >= mesh.to_bones.size() ? -1 : parent ? reinterpret_cast<const int32_t*>(others.data)[bone] : bone;
            BoneAtom moved;
            if (at >= 0 && at < pose.count)
            {
                const Members one = InList(m, posed, u"SpaceBases", pose, at);
                moved = Carried({ one.Get<Quaternion>(u"Rotation"), one.Get<Vector>(u"Translation"), one.Get<float>(u"Scale") }, mesh.to_bones[bone]);
            }
            const Matrix all = ToMatrix(moved.turn, moved.place, moved.scale);
            for (size_t i = 0; i < 3; i++)
                rows.push_back({ all.m[0][i], all.m[1][i], all.m[2][i], all.m[3][i] });
        }
        values.Put(shader.FindForShape("BoneMatrices"), rows.data(), rows.size() * sizeof(Color));
        const float most = 4;
        values.Put(shader.FindForShape("MaxBoneInfluences"), &most, sizeof(most));
        values.Put(shader.FindForShape("MeshOrigin"), &level.start, sizeof(Vector));
        values.Put(shader.FindForShape("MeshExtension"), &level.size, sizeof(Vector));
    }

    // Those of a material, where its shader looks for them
    void SceneRenderer::PutPictures(const Material::Found& pixels, const Material& material, Shared& shared)
    {
        m_put_painted.clear();
        for (uint32_t i = 0; i < 16; i++)
            shared.flat[i] = m_white.index, shared.cube[i] = m_white_cube.index, shared.samplers[i] = m_white.sampler;
        const auto put = [&](uint32_t place, ScriptObject* picture) {
            const Loaded* const one = PictureOf(picture);
            if (one && one->painted)
                m_put_painted.push_back(picture);
            if (place < 16 && one)
                (one->cube ? shared.cube : shared.flat)[place] = one->index, shared.samplers[place] = one->sampler;
        };
        for (const MaterialPlace& one : pixels.shader->textures)
            put(one.place.extra, size_t(one.value) < pixels.list->pixel_textures.size() ? m_materials.PictureOf(pixels.list->pixel_textures[size_t(one.value)], material) : nullptr);
        for (const MaterialPlace& one : pixels.shader->cubes)
            put(one.place.extra, size_t(one.value) < pixels.list->pixel_cubes.size() ? m_materials.PictureOf(pixels.list->pixel_cubes[size_t(one.value)], material) : nullptr);
    }

    // What you can see through may look at what is behind it (82850520): its depth, for soft edges, and its colors, as they are before the first thing that wants them (82861CD0)
    void SceneRenderer::LookBehind(const CompiledShader& pixels, Shared& shared)
    {
        const ShaderPlace *const depth = pixels.Find("SceneDepthTexture"), *const color = pixels.Find("SceneColorTexture");
        const bool new_depth = depth && depth->count && !m_depth_is_seen, new_color = color && color->count && !m_color_is_seen;
        if (new_color && (!m_canvas.color_seen || m_canvas.color_seen->Width() != m_canvas.color->Width() || m_canvas.color_seen->Height() != m_canvas.color->Height()))
        {
            Rhi::TextureDesc desc;
            desc.width = m_canvas.color->Width(), desc.height = m_canvas.color->Height(), desc.format = kColor, desc.name = "Colors to look at";
            m_canvas.color_seen = m_device.CreateTexture(desc);
        }
        if (new_color && m_canvas.color_seen)
            m_device.CopyTexture(*m_canvas.color_seen, 0, 0, *m_canvas.color, 0, 0, m_canvas.color->Width(), m_canvas.color->Height());
        if (new_depth)
            m_device.CopyTexture(*m_canvas.depth_seen, 0, 0, *m_canvas.depth, 0, 0, m_canvas.depth->Width(), m_canvas.depth->Height());
        m_color_is_seen |= new_color, m_depth_is_seen |= new_depth;
        if (new_depth || new_color)
        {
            m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
            m_device.SetViewport(0, 0, float(m_canvas.color->Width()), float(m_canvas.color->Height()), 1, 0);
            m_device.SetScissor(0, 0, int32_t(m_canvas.color->Width()), int32_t(m_canvas.color->Height()));
        }
        if (depth && depth->count && depth->extra < 16)
            shared.flat[depth->extra] = m_device.TextureIndex(*m_canvas.depth_seen, {}), shared.samplers[depth->extra] = m_exact;
        if (color && color->count && color->extra < 16 && m_canvas.color_seen)
            shared.flat[color->extra] = m_device.TextureIndex(*m_canvas.color_seen, {}), shared.samplers[color->extra] = m_even;
    }

    bool SceneRenderer::Piece_(const Piece& piece, const Added& added, const View& view, const Matrix& view_projection)
    {
        ScriptMachine& m = m_machine;
        const Material& material = *piece.material;
        static const Level kNoLevel;
        static const DrawnPart kNoPart;
        const Flock* const flock = piece.flock;
        const Level& level = flock ? kNoLevel : piece.mesh->levels[0];
        const DrawnPart& part = flock ? kNoPart : level.data.parts[piece.part];
        // A material that takes no light has no shaders with stored light either
        const StoredLight* const light = !piece.light->levels.empty() && !Unlit(m, material) ? &piece.light->levels[0].light : nullptr;
        const StoredLight::Kind kind = light ? light->kind : StoredLight::None;
        const std::string policy = kind == StoredLight::Pictures ? "FDirectionalLightMapTexturePolicy" : kind == StoredLight::OnCorners ? "FDirectionalVertexLightMapPolicy" : "FNoLightMapPolicy";
        std::string corner_kind = "TBasePassVertexShader" + policy + "FNoDensityPolicy", pixel_kind = "TBasePassPixelShader" + policy + "NoSkyLight";
        const bool with_bones = !flock && !piece.mesh->to_bones.empty();
        const char* shape = !flock ? ShapeOf(piece) : flock->copies ? "FFoliageVertexFactory" : flock->flare ? "FLensFlareVertexFactory" : flock->drawn.strips ? "FParticleBeamTrailVertexFactory" : flock->drawn.parts_of_picture ? "FParticleSubUVVertexFactory" : "FParticleVertexFactory";
        const FallingLight* const falls = kind == StoredLight::None && !added && !Unlit(m, material) ? piece.falls : nullptr;
        if (added)
        {
            const std::string its = std::string(!added.light ? "FSphericalHarmonicLightPolicy" : added.light->Policy()) + "FNoStaticShadowingPolicy";
            corner_kind = "TLightVertexShader" + its, pixel_kind = "TLightPixelShader" + its;
            if (added.shadow)
                corner_kind = "TShadowDepthVertexShader<ShadowDepth_OutputDepth>", pixel_kind = "TShadowDepthPixelShaderFALSEFALSE";
            if (added.darkens) // 829365A0
                corner_kind = "TPPPMeshVertexShader<FPPPMeshPolicy>", pixel_kind = "TPPPMeshPixelShader<FPPPMeshPolicy>";
            if (added.haze) // 82829B18, 8281B240
                corner_kind = added.over_scene ? "FFogVolumeApplyVertexShader" : "TFogIntegralVertexShader<" + added.haze->Policy() + ">", pixel_kind = added.over_scene ? "FFogVolumeApplyPixelShader" : "TFogIntegralPixelShader<" + added.haze->Policy() + ">";
        }
        else if (falls && (falls->directional || falls->sky))
        {
            const std::string its = falls->directional ? "FDirectionalLightLightMapPolicy" : "FNoLightMapPolicy";
            corner_kind = "TBasePassVertexShader" + its + "FNoDensityPolicy", pixel_kind = "TBasePassPixelShader" + its + (falls->sky ? "SkyLight" : "NoSkyLight");
        }
        Material::Found corners = material.Find(corner_kind, shape);
        if (!corners.shader && flock && !flock->flare && !flock->copies) // materials that take values from particles have only these
        {
            shape = flock->drawn.strips ? "FParticleBeamTrailDynamicParameterVertexFactory" : flock->drawn.parts_of_picture ? "FParticleSubUVDynamicParameterVertexFactory" : "FParticleDynamicParameterVertexFactory";
            corners = material.Find(corner_kind, shape);
        }
        Material::Found pixels = material.Find(pixel_kind, shape);
        if (!pixels.shader)
            pixels = material.Find(pixel_kind, {});
        if (!corners.shader || !pixels.shader)
        {
            Trouble(PlainText(material.worn ? material.worn->path : u"nothing") + ": " + (!material.trouble.empty() ? material.trouble : "without " + (corners.shader ? pixel_kind : corner_kind)));
            return false;
        }
        const ShaderPair& pair = m_shaders.Of(*corners.cache, corners.shader->identity, *pixels.cache, pixels.shader->identity);
        if (!pair.error.empty())
        {
            Trouble(corner_kind + ": " + pair.error);
            return false;
        }

        // What each input reads
        struct Source
        {
            Rhi::Buffer* buffer;
            uint32_t stride;
        };
        std::vector<Source> streams;
        std::vector<Rhi::VertexElement> elements;
        uint32_t formats = 0;
        for (const ShaderPair::Input& input : pair.inputs)
        {
            const Stream* from = &m_nothing;
            uint32_t offset = 0;
            if (flock && flock->flare) // 828E9868
            {
                Rhi::Format format = Rhi::Format::R32G32B32A32_FLOAT;
                switch (input.what)
                {
                case CornerValue::Place: offset = offsetof(FlareCorner, place); break;
                case CornerValue::Tangent: offset = offsetof(FlareCorner, size); break;
                case CornerValue::BlendWeight: offset = offsetof(FlareCorner, turned), format = Rhi::Format::R32_FLOAT; break;
                case CornerValue::Texture:
                    offset = input.which == 0 ? offsetof(FlareCorner, on_picture) : input.which == 1 ? offsetof(FlareCorner, color) : offsetof(FlareCorner, distances);
                    format = input.which == 0 ? Rhi::Format::R32G32_FLOAT : format;
                    break;
                default: Trouble("a glow's value " + std::to_string(int(input.what)) + " is not known"); break;
                }
                elements.push_back({ input.semantic, format, uint32_t(streams.size()), offset });
                formats = formats * 31 + uint32_t(format) * 64 + offset;
                streams.push_back({ flock->corners.get(), sizeof(FlareCorner) });
                continue;
            }
            if (flock && flock->copies) // 828F2E70
            {
                Rhi::Format format = Rhi::Format::R32G32B32_FLOAT;
                switch (input.what)
                {
                case CornerValue::Place: offset = offsetof(CopyCorner, place); break;
                case CornerValue::Tangent: offset = offsetof(CopyCorner, along), format = Rhi::Format::R32G32B32A32_FLOAT; break;
                case CornerValue::Normal: offset = offsetof(CopyCorner, away), format = Rhi::Format::R32G32B32A32_FLOAT; break;
                case CornerValue::Color: offset = offsetof(CopyCorner, own); break;
                case CornerValue::Texture:
                {
                    constexpr uint32_t kPlaces[] = { offsetof(CopyCorner, on_picture), offsetof(CopyCorner, at), offsetof(CopyCorner, x), offsetof(CopyCorner, y), offsetof(CopyCorner, z) };
                    offset = kPlaces[std::min<size_t>(input.which, 4)], format = input.which == 0 ? Rhi::Format::R32G32_FLOAT : format;
                    break;
                }
                default: Trouble("a copy's value " + std::to_string(int(input.what)) + " " + std::to_string(input.which) + " is not known"); break;
                }
                elements.push_back({ input.semantic, format, uint32_t(streams.size()), offset });
                formats = formats * 31 + uint32_t(format) * 64 + offset;
                streams.push_back({ flock->corners.get(), sizeof(CopyCorner) });
                continue;
            }
            if (flock) // 828996C8, 828999B0; 82868C68, 82868F28 of beams and trails
            {
                Rhi::Format format = Rhi::Format::R32G32B32_FLOAT;
                switch (input.what)
                {
                case CornerValue::Place: offset = offsetof(ParticleCorner, place); break;
                case CornerValue::Normal: offset = offsetof(ParticleCorner, old_place); break;
                case CornerValue::Tangent: offset = offsetof(ParticleCorner, size); break;
                case CornerValue::BlendWeight: offset = offsetof(ParticleCorner, turned), format = Rhi::Format::R32_FLOAT; break;
                case CornerValue::Texture:
                {
                    constexpr uint32_t kPlaces[] = { offsetof(ParticleCorner, on_picture), offsetof(ParticleCorner, color), offsetof(ParticleCorner, on_picture) + 16, offsetof(ParticleCorner, parameters) };
                    offset = kPlaces[flock->drawn.strips && input.which == 2 ? 3 : std::min<size_t>(input.which, 3)], format = Rhi::Format::R32G32B32A32_FLOAT;
                    break;
                }
                default: Trouble("a particle's value " + std::to_string(int(input.what)) + " is not known"); break;
                }
                elements.push_back({ input.semantic, format, uint32_t(streams.size()), offset });
                formats = formats * 31 + uint32_t(format) * 64 + offset;
                streams.push_back({ flock->corners.get(), sizeof(ParticleCorner) });
                continue;
            }
            if (piece.sea) // 828FA240
            {
                const auto [format, offset_there] = input.what == CornerValue::Place ? std::pair(Rhi::Format::R32_FLOAT, offsetof(DrawnWater::Corner, height)) : std::pair(Rhi::Format::R32G32_FLOAT, input.what == CornerValue::Texture ? offsetof(DrawnWater::Corner, place) : offsetof(DrawnWater::Corner, slope));
                elements.push_back({ input.semantic, format, uint32_t(streams.size()), uint32_t(offset_there) });
                formats = formats * 31 + uint32_t(format) * 64 + uint32_t(offset_there);
                streams.push_back({ level.places.buffer.get(), level.places.stride });
                continue;
            }
            switch (input.what)
            {
            case CornerValue::Place: from = &level.places; break;
            case CornerValue::BlendIndices: from = level.bones.buffer ? &level.bones : &m_nothing; break;
            case CornerValue::BlendWeight: from = level.weights.buffer ? &level.weights : &m_nothing; break;
            case CornerValue::Tangent: from = &level.along; break;
            case CornerValue::Normal: from = &level.away; break;
            case CornerValue::Color:
                if (input.which == 0) // where it is on the picture of its light
                    from = &level.pictures[std::min(size_t(std::max(piece.mesh->light_set, 0)), level.pictures.size() - 1)];
                else
                    from = !piece.light->colors.empty() && piece.light->colors[0].buffer ? &piece.light->colors[0] : level.colors.buffer ? &level.colors : &m_ones;
                break;
            case CornerValue::Texture:
                if (input.which < 5)
                    from = &level.pictures[std::min(size_t(input.which), level.pictures.size() - 1)];
                else if (!piece.light->first.empty() && piece.light->first[0].buffer)
                    from = &piece.light->first[0], offset = (input.which - 5u) * 4;
                break;
            default: Trouble("a corner's value " + std::to_string(int(input.what)) + " is not known"); break;
            }
            elements.push_back({ input.semantic, from->format, uint32_t(streams.size()), offset });
            formats = formats * 31 + uint32_t(from->format) * 64 + offset;
            streams.push_back({ from->buffer.get(), from->stride });
        }
        const bool turned = piece.component && Field<float>(m, *piece.component, u"LocalToWorldDeterminant") < 0;
        // 82852118: the same for everything in the picture of a shadow
        const uint8_t cull = added.shadow ? (material.two_sided || piece.both_sides ? 0 : 1) : !piece.component || (material.two_sided && !material.apart) ? 0 : ((turned != piece.behind) != (piece.waves && piece.sea->drawn.other_way)) != m_seeing.turned ? 2 : 1;
        const Kind how{ &pair, formats * 2 + material.through, uint8_t(material.blend | (material.covers ? 0x80 : 0)), cull, uint8_t(added.haze ? added.over_scene ? 7 : 6 : piece.in_front ? 5 : added.darkens ? 4 : piece.finished ? 3 : added.shadow ? 2 : added ? 1 : 0) };
        std::unique_ptr<Rhi::Pipeline>& pipeline = m_pipelines[how];
        if (!pipeline)
        {
            Rhi::PipelineDesc desc;
            desc.vertex_shader = &pair.corners, desc.pixel_shader = &pair.pixels, desc.elements = elements;
            const bool alone = piece.finished || added.darkens || (added.haze && !added.over_scene); // on a picture without depth
            desc.color_format = alone ? Rhi::Format::R8G8B8A8_UNORM : kColor, desc.depth_format = alone ? Rhi::Format::Unknown : kDepth;
            desc.cull = how.cull == 0 ? Rhi::CullMode::None : how.cull == 1 ? Rhi::CullMode::Front : Rhi::CullMode::Back; // the outside of a triangle is where its corners go the other way round
            desc.depth_test = !material.through && !alone && !piece.in_front, desc.depth_func = added.shadow ? Rhi::CompareFunc::LessEqual : Rhi::CompareFunc::GreaterEqual, desc.depth_write = material.blend <= Material::Masked && !added && !piece.finished;
            const auto blend = [&](Rhi::BlendFactor src, Rhi::BlendFactor dst) { desc.blend = true, desc.src = src, desc.dst = dst, desc.src_alpha = Rhi::BlendFactor::Zero, desc.dst_alpha = Rhi::BlendFactor::One; };
            using enum Rhi::BlendFactor;
            if (added.shadow)
                desc.color_format = kBeside, desc.write_mask = 0, desc.depth_test = desc.depth_write = true;
            else if (added.darkens) // 82935A80: the darkest stays
                blend(One, One), desc.src_alpha = desc.dst_alpha = One, desc.op = desc.op_alpha = Rhi::BlendOp::Min;
            else if (added.haze && !added.over_scene) // 823C8740
                blend(One, One), desc.src_alpha = desc.dst_alpha = One;
            else if (added.haze) // 8282CD98, and each dot only once: 8281B488
            {
                blend(InvSrcAlpha, SrcAlpha), desc.depth_test = false, desc.stencil_test = true;
                desc.front = desc.back = { Rhi::CompareFunc::NotEqual, Rhi::StencilOp::Keep, Rhi::StencilOp::Keep, Rhi::StencilOp::Replace };
            }
            else if (added)
                blend(material.blend == Material::Translucent || material.blend == Material::Soft ? SrcAlpha : One, One);
            else if (material.covers) // 82806F50
                desc.write_mask = 7;
            else switch (material.blend)
            {
            case Material::Solid:
            case Material::Masked: break;
            case Material::Additive: blend(One, One); break;
            case Material::Modulate: blend(DestColor, Zero); break;
            case Material::AlphaComposite: blend(One, InvSrcAlpha), desc.src_alpha = One, desc.dst_alpha = InvSrcAlpha; break;
            default: blend(SrcAlpha, InvSrcAlpha); break;
            }
            if (piece.finished && material.keeps_alpha) // 0A660706 in the original's picture of its menus
                desc.op_alpha = Rhi::BlendOp::Max, desc.src_alpha = desc.dst_alpha = One;
            pipeline = m_device.CreatePipeline(desc);
            if (!pipeline)
            {
                Trouble(corner_kind + ": no pipeline");
                return false;
            }
        }

        Matrix world = piece.one ? piece.one->place : flock && flock->flare ? flock->drawn.world : !piece.component ? Matrix::FromRotationAndOrigin({}, {}) : Field<Matrix>(m, *piece.component, u"LocalToWorld");
        Matrix inverse = world.Inverse();
        const Vector& middle = added.shadow ? added.shadow->space.from : view.eye; // everything is seen from the lamp or from the eye
        const auto seen = [&](Matrix at) {
            at.m[3][0] -= middle.x, at.m[3][1] -= middle.y, at.m[3][2] -= middle.z;
            return at;
        };
        const Matrix placed = seen(world);
        if (with_bones)
            inverse.m[0][3] = turned ? -1.0f : 1.0f; // 823F1E70
        MaterialMoment now = view.now;
        std::array<std::pair<std::u16string_view, Color>, 5> given; // 828DC830
        if (piece.one)
        {
            given = { { { u"meshemittervertexcolor", piece.one->color },
                        { u"textureoffsetparameter", piece.one->part },
                        { u"textureoffset1parameter", piece.one->next_part },
                        { u"texturescaleparameter", piece.one->part_size },
                        { u"meshemitterdynamicparameter", piece.one->parameters } } };
            now.given = given;
        }
        std::array<std::pair<std::u16string_view, Color>, 2> on_water; // 828F9F78
        if (piece.sea)
        {
            on_water = { { { u"detailcoordoffset", piece.sea->drawn.fine_start }, { u"detailcoordscale", piece.sea->drawn.fine_size } } };
            now.given = on_water;
        }
        Constants corner_values, pixel_values;
        const auto fixed = [](Constants& to, const ShaderCode& code) {
            for (const ShaderCode::Fixed& one : code.fixed)
                to.values[one.place] = one.value;
        };
        Matrix on_screen = view_projection;
        for (auto& row : on_screen.m)
            row[2] += piece.nearer * row[3];
        std::memcpy(&corner_values.values[kCornerViewProjection], &on_screen, sizeof(Matrix));
        corner_values.values[kCornerEye] = { 0, 0, 0, 1 }, corner_values.values[kCornerFromWorld] = { -middle.x, -middle.y, -middle.z, 1 }; // 829C85C8
        fixed(corner_values, pair.corner_code);
        const float eye[4] = { view.eye.x, view.eye.y, view.eye.z, 1 };
        const float sign[4] = { turned ? -1.0f : 1.0f, 0, 0, 0 };
        const CompiledShader& c = *corners.shader;
        corner_values.Put(c.FindForShape("LocalToWorld"), &placed, sizeof(placed));
        corner_values.Put(c.FindForShape("WorldToLocal"), &inverse, sizeof(inverse));
        corner_values.Put(c.FindForShape("LocalToWorldRotDeterminantFlip"), sign, sizeof(sign));
        if (with_bones)
            PutBones(piece, c, corner_values);
        if (flock && flock->flare)
            FillFlare(c, corner_values, placed, m_back);
        else if (flock && !flock->copies)
            FillParticles(c, corner_values, flock->drawn.stand, seen(flock->drawn.world), middle, m_right, m_up);
        if (piece.land)
            FillGround(c, corner_values, piece.land->drawn, world * m_from_eye);
        if (piece.sea)
            FillWater(c, corner_values, piece.sea->drawn, piece.waves);
        if (piece.mark) // 823FD0F8
        {
            const DrawnMark& mark = *piece.mark;
            corner_values.Put(c.FindForShape("DecalMatrix"), &mark.onto, sizeof(mark.onto));
            corner_values.Put(c.FindForShape("DecalLocation"), &mark.place, sizeof(mark.place));
            corner_values.Put(c.FindForShape("DecalOffset"), &mark.offset, sizeof(mark.offset));
            corner_values.Put(c.FindForShape("DecalLocalBinormal"), &mark.up, sizeof(mark.up));
            corner_values.Put(c.FindForShape("DecalLocalTangent"), &mark.across, sizeof(mark.across));
            corner_values.Put(c.FindForShape("DecalLocalNormal"), &mark.away, sizeof(mark.away));
            corner_values.Put(c.FindForShape("DecalBlendInterval"), &mark.slopes, sizeof(mark.slopes));
        }
        if (added.light || (falls && falls->directional))
        {
            const ShiningLight& shines = added.light ? *added.light : *falls->directional;
            auto [name, value] = shines.Where();
            if (shines.kind != ShiningLight::Directional) // 82483230
                value = { value[0] - middle.x, value[1] - middle.y, value[2] - middle.z, value[3] };
            corner_values.Put(c.Find(name), &value, sizeof(value));
            const Color way{ -shines.axis.x, -shines.axis.y, -shines.axis.z, 1 }; // 82483230
            corner_values.Put(c.Find("LightDirectionAndbDirectional"), &way, sizeof(way));
        }
        if (added.shadow) // 828514A0. bClampToNearPlane stays 0
        {
            const float by_depth = 1 / added.shadow->space.depth, farther = ShadowBias(added.shadow->size, added.shadow->space.whole);
            corner_values.Put(c.Find("ProjectionMatrix"), &added.shadow->space.thrower, sizeof(Matrix));
            corner_values.Put(c.Find("InvMaxSubjectDepth"), &by_depth, sizeof(by_depth));
            corner_values.Put(c.Find("DepthBias"), &farther, sizeof(farther));
        }
        m_fog.FillThing(c, corner_values, material.in_fog && !piece.finished);
        if (light)
        {
            const float place[4] = { light->scale[0], light->scale[1], light->start[1], light->start[0] };
            corner_values.Put(c.Find("LightmapCoordinateScaleBias"), place, sizeof(place));
            float strength[8] = {};
            for (size_t i = 0; i < 2; i++)
                strength[i * 4] = light->strength[i].x, strength[i * 4 + 1] = light->strength[i].y, strength[i * 4 + 2] = light->strength[i].z;
            corner_values.Put(c.Find("LightMapScale"), strength, sizeof(strength));
            pixel_values.Put(pixels.shader->Find("LightMapScale"), strength, sizeof(strength));
        }
        // 827B10F8, 827B1DD0, 827B2C88 and 8280A7E8 of the original: what the shaders of a material hear about the thing, the view and the level
        float around[4] = {};
        if (piece.component)
        {
            const Members bounds = Inside(m, *piece.component, u"Bounds");
            const Vector& origin = bounds.Get<Vector>(u"Origin");
            around[0] = origin.x, around[1] = origin.y, around[2] = origin.z, around[3] = bounds.Get<float>(u"SphereRadius");
        }
        const std::array<float, 4>& up = world.m[2];
        const float square = up[0] * up[0] + up[1] * up[1] + up[2] * up[2], length = square < 1e-8f ? 0 : 1 / std::sqrt(square);
        const float upwards[4] = { up[0] * length, up[1] * length, up[2] * length };
        for (const auto& [values, shader] : { std::pair(&corner_values, &c), std::pair(&pixel_values, pixels.shader) })
        {
            values->Put(shader->Find("CameraWorldPos"), eye, sizeof(eye));
            values->Put(shader->Find("ObjectWorldPositionAndRadius"), around, sizeof(around));
            values->Put(shader->Find("LocalToWorldMatrix"), &world, sizeof(world));
            for (size_t i = 0; i < 3; i++)
                values->Put(shader->Find(std::array{ "GlobalShaderParameter_1", "GlobalShaderParameter_2", "GlobalShaderParameter_3" }[i]), &m_of_level[i], sizeof(Color));
        }
        corner_values.Put(c.Find("ObjectOrientation"), upwards, 12);
        m_materials.Fill(corners, material, now, corner_values.values);

        pixel_values.values[kPixelColorScale] = { 1, 1, 1, 1 };
        pixel_values.values[kPixelScreenPlace] = { 0.5f, -0.5f, 0.5f, 0.5f };
        pixel_values.values[kPixelDepthRange] = m_depth_range;
        fixed(pixel_values, pair.pixel_code);
        const CompiledShader& p = *pixels.shader;
        const auto number = [&](const char* name, float value) { pixel_values.Put(p.Find(name), &value, sizeof(value)); };
        pixel_values.Put(p.Find("WorldToLocalMatrix"), &inverse, sizeof(inverse));
        pixel_values.Put(p.Find("WorldToViewMatrix"), &m_from_eye, sizeof(m_from_eye));
        pixel_values.Put(p.Find("InvViewProjectionMatrix"), &m_back, sizeof(m_back));
        number("TwoSidedSign", piece.behind ? -1.0f : 1.0f);
        number("DecalFarPlaneDistance", piece.mark ? piece.mark->far_side : 65536);
        number("OcclusionPercentage", flock ? flock->uncovered : 1); // 828F5888
        number("DeviceAspectRatio", float(m_canvas.color->Height()) / float(m_canvas.color->Width()));
        number("MatInverseGamma", piece.finished ? 1 / Finish{}.gamma : 1); // 827B9790
        if (added.waves)
            pixel_values.Put(p.Find("WorldIncidentLighting"), added.waves, sizeof(*added.waves)); // 82473778
        if (added.light || (falls && falls->directional)) // 82481F18
        {
            const ShiningLight& shines = added.light ? *added.light : *falls->directional;
            const Color angles{ shines.edge, shines.inside, 0, 0 };
            pixel_values.Put(p.Find("LightColorAndFalloffExponent"), &shines.color, sizeof(shines.color));
            pixel_values.Put(p.Find("SpotDirection"), &shines.axis, sizeof(shines.axis));
            pixel_values.Put(p.Find("SpotAngles"), &angles, sizeof(angles));
        }
        if (falls && falls->sky)
        {
            pixel_values.Put(p.Find("UpperSkyColor"), &(*falls->sky)[0], sizeof(Color));
            pixel_values.Put(p.Find("LowerSkyColor"), &(*falls->sky)[1], sizeof(Color));
        }
        const float size[4] = { float(m_canvas.color->Width()), float(m_canvas.color->Height()), float(m_canvas.color->Width()), float(m_canvas.color->Height()) }, no_light[4] = { 0, 0, 0, 1 };
        pixel_values.Put(p.Find("BackBufferResolution"), size, sizeof(size));
        pixel_values.Put(p.Find("AmbientColorAndSkyFactor"), no_light, sizeof(no_light));
        pixel_values.Put(p.Find("ViewProjectionMatrix"), &view_projection, sizeof(view_projection));
        if (added.haze)
        {
            if (!added.over_scene) // the original's dots have their middle where the first of four dots of the scene has it
                pixel_values.values[kPixelScreenPlace] = { 0.5f, -0.5f, 0.5f - 0.5f / size[1], 0.5f - 0.5f / size[0] };
            const float beside[2] = { 1 / size[0], 1 / size[1] }; // 82830F88
            const float four[8] = { -beside[0], 0, 0, beside[1], beside[0], 0, 0, -beside[1] };
            pixel_values.Put(p.Find("DepthFilterSampleOffsets"), four, sizeof(four));
            added.haze->Fill(p, pixel_values, view_projection.Inverse());
        }
        m_materials.Fill(pixels, material, now, pixel_values.values);

        Shared shared;
        shared.choices = added.shadow || added.darkens || (added.haze && !added.over_scene) || piece.finished ? 0 : kIntoSmallFloats;
        PutPictures(pixels, material, shared);
        if (!added && m_shown.effects && piece.component && !flock && !with_bones)
            for (const ScriptObject* const picture : m_put_painted)
                m_showing.push_back({ picture, &level, &part, world });
        if (material.blend > Material::Masked && !added.shadow)
            LookBehind(p, shared);
        if (Rhi::Texture* const steepness = piece.sea ? m_ripples.Steepness(*piece.component) : nullptr) // 828FA0F0
        {
            for (const MaterialPlace& one : pixels.shader->textures)
            {
                if (size_t(one.value) >= pixels.list->pixel_textures.size() || one.place.extra >= 16)
                    continue;
                if (const UniformExpression& e = pixels.list->pixel_textures[size_t(one.value)]; e.kind == UniformExpression::TextureParameter && Folded(e.name) == u"fluiddetailnormal")
                    shared.flat[one.place.extra] = m_device.TextureIndex(*steepness, { { 0, 1, 5, 5 } }), shared.samplers[one.place.extra] = m_of_ripples;
            }
        }
        if (const ShaderPlace* const at = p.Find("PartialPostProcessMask"); at && at->count && at->extra < 16) // 82850488
            shared.flat[at->extra] = m_left ? m_device.TextureIndex(*m_left, {}) : m_white.index, shared.samplers[at->extra] = m_even;
        if (added.over_scene) // 828158F8
        {
            for (const auto& [name, picture] : { std::pair("AccumulatedFrontfacesLineIntegralTexture", m_haze[0]), std::pair("AccumulatedBackfacesLineIntegralTexture", m_haze[1]) })
                if (const ShaderPlace* const at = p.Find(name); at && at->count && at->extra < 16)
                    shared.flat[at->extra] = m_device.TextureIndex(*picture, {}), shared.samplers[at->extra] = m_even;
        }
        if (piece.waves)
        {
            const DrawnWater& water = piece.sea->drawn;
            shared.indexing[1] = uint32_t(std::ceil(water.pieces));
            if (const ShaderPlace* const at = c.FindForShape("Heightmap"); at && at->extra < 32)
                (at->extra < 16 ? shared.flat : shared.more_flat)[at->extra % 16] = piece.sea->index, (at->extra < 16 ? shared.samplers : shared.more_samplers)[at->extra % 16] = m_of_waves;
        }
        if (added.less)
        {
            shared.switches[4] |= 1; // bReceiveDynamicShadows
            if (const ShaderPlace* const at = p.Find("LightAttenuationTexture"); at && at->extra < 16)
                shared.flat[at->extra] = m_device.TextureIndex(*m_canvas.reaching, {}), shared.samplers[at->extra] = m_exact;
        }
        if (const ShaderPlace* const place = p.Find("LightMapTextures"); place && light)
        {
            for (uint32_t i = 0; i < place->count && i < 2; i++)
            {
                if (const Loaded* const one = PictureOf(light->pictures[i]); one && place->extra + i < 16)
                    shared.flat[place->extra + i] = one->index, shared.samplers[place->extra + i] = one->sampler;
            }
        }
        for (const ShaderCode* const code : { &pair.corner_code, &pair.pixel_code })
        {
            for (const ShaderCode::Loop& one : code->loops)
                shared.loops[one.place] = one.value;
        }

        m_device.SetPipeline(*pipeline);
        m_device.SetConstants(Rhi::ConstantBlock::Vertex, corner_values.values.data(), sizeof(corner_values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Pixel, pixel_values.values.data(), sizeof(pixel_values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Shared, &shared, sizeof(shared));
        for (uint32_t i = 0; i < streams.size(); i++)
            m_device.SetVertexBuffer(i, *streams[i].buffer, 0, streams[i].buffer->Size(), streams[i].stride);
        if (piece.waves) // patches that the shader finds by their number
        {
            const uint32_t corners = uint32_t(piece.sea->drawn.patches[0]) * uint32_t(piece.sea->drawn.patches[1]) * shared.indexing[1] * shared.indexing[1] * 6;
            m_device.Draw(corners);
            m_count.parts++, m_count.triangles += corners / 3;
            return true;
        }
        const uint32_t triangles = flock ? uint32_t(flock->drawn.order.size() / 3) : part.triangles;
        m_device.SetIndexBuffer(flock ? *flock->order : *level.order, part.first * 2, triangles * 6, false);
        m_device.DrawIndexed(triangles * 3);
        m_count.parts++, m_count.triangles += triangles;
        return true;
    }

    bool SceneRenderer::WholeScreen()
    {
        if (m_whole.levels.empty())
        {
            Level level;
            const Vector places[] = { { 1, -1, 0 }, { 1, 1, 0 }, { -1, -1, 0 }, { -1, 1, 0 } };
            const float on_picture[][2] = { { 1, 1 }, { 1, 0 }, { 0, 1 }, { 0, 0 } };
            const uint16_t order[] = { 0, 1, 2, 2, 1, 3 };
            level.places = Make(places, sizeof(places), 12, Rhi::Format::R32G32B32_FLOAT, "Corners of the screen");
            level.pictures.push_back(Make(on_picture, sizeof(on_picture), 8, Rhi::Format::R32G32_FLOAT, "Places on the screen"));
            level.along = Wide(std::vector<std::array<uint8_t, 4>>(4, { 255, 127, 127, 255 }), "Across the screen");
            level.away = Wide(std::vector<std::array<uint8_t, 4>>(4, { 127, 127, 255, 255 }), "Away from the screen");
            level.order = Make(order, sizeof(order), 2, Rhi::Format::R16_UINT, "Triangles of the screen").buffer;
            if (!level.places.buffer || !level.pictures[0].buffer || !level.along.buffer || !level.away.buffer || !level.order)
                return m_error = "no memory for the corners of the screen", false;
            level.data.corners = 4;
            level.data.parts.emplace_back().triangles = 2, level.data.parts[0].highest = 3;
            m_whole.levels.push_back(std::move(level));
        }
        return true;
    }

    // 82617258, 8249ADA8: a square over the whole screen (8249A990), which the material sees as something that stands at the middle of the world, before an eye without a place
    bool SceneRenderer::LayOver(const std::vector<ScriptObject*>& materials, const View& view)
    {
        if (materials.empty())
            return true;
        if (!WholeScreen())
            return false;
        View there = view;
        there.eye = {};
        m_device.PushMarker("Materials over the scene");
        for (ScriptObject* const one : materials)
        {
            const Material& material = m_materials.Of(one);
            if (!Unlit(m_machine, material)) // 82617158: the original wears EmissiveTexturedMaterial of the engine then; no file of the game has one
            {
                Trouble(PlainText(one->path) + ": a material over the scene that takes light");
                continue;
            }
            m_color_is_seen = false;
            m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
            m_device.SetViewport(0, 0, float(m_canvas.color->Width()), float(m_canvas.color->Height()), 1, 0);
            m_device.SetScissor(0, 0, int32_t(m_canvas.color->Width()), int32_t(m_canvas.color->Height()));
            Piece piece{ nullptr, &m_whole, &m_unlit };
            piece.material = &material;
            m_count.left_out += !Piece_(piece, {}, there, Matrix::FromRotationAndOrigin({}, {}));
        }
        m_device.PopMarker();
        return true;
    }

    // 828C6D10, 828C8020
    void SceneRenderer::Particles_(ScriptObject& effect, const View& view, std::deque<FallingLight>& falling, std::vector<Piece>& solid, std::vector<Piece>& clear)
    {
        ScriptMachine& m = m_machine;
        if (!m_state.particles || !Field<bool>(m, effect, u"bIsActive"))
            return;
        const auto its = m_state.particles->emitters.find(&effect);
        if (its == m_state.particles->emitters.end())
            return;
        const Matrix& place = Field<Matrix>(m, effect, u"LocalToWorld");
        if (m_shown.effects)
            m_state.particles->seen_from[&effect] = std::hypot(place.m[3][0] - view.eye.x, place.m[3][1] - view.eye.y, place.m[3][2] - view.eye.z) * view.times_as_far; // 828DA278
        const Vector& middle = Inside(m, effect, u"Bounds").Get<Vector>(u"Origin");
        const float distance = std::hypot(middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z);
        const FallingLight* falls = nullptr;
        m_count.components++;
        for (const std::unique_ptr<Emitter>& emitter : its->second)
        {
            if (!emitter || emitter->particles.empty())
                continue;
            const auto its_light = [&] { return falls ? falls : falls = &falling.emplace_back(m_falling.On(effect, false)); };
            const int32_t later = Field<int32_t>(m, effect, u"TranslucencySortPriority");
            if (emitter->mesh) // 828C8C90
            {
                ScriptObject* const form = m.Use(Field<ScriptObject*>(m, *emitter->mesh, u"Mesh"));
                const Mesh* const mesh = form ? MeshOf(*form, false) : nullptr;
                if (!mesh || mesh->levels.empty())
                    continue;
                std::vector<MeshParticle> all;
                try
                {
                    all = ReadMeshParticles(m, *emitter, view.eye);
                }
                catch (const std::runtime_error& e)
                {
                    Trouble(PlainText(effect.path) + ": " + e.what());
                }
                m_count.particles += uint32_t(all.size());
                const std::vector<DrawnPart>& parts = mesh->levels[0].data.parts;
                for (const MeshParticle& its_place : all)
                {
                    const MeshParticle& one = m_mesh_particles.emplace_back(its_place);
                    for (size_t i = 0; i < parts.size(); i++)
                    {
                        if (parts[i].triangles == 0)
                            continue;
                        // 8286E890
                        ScriptObject* worn = i < emitter->mesh_materials.size() ? emitter->mesh_materials[i] : nullptr;
                        if (!worn && Field<bool>(m, *emitter->mesh, u"bOverrideMaterial"))
                            worn = emitter->material;
                        const Material& material = m_materials.Of(worn ? worn : parts[i].material);
                        for (const bool behind : { true, false })
                        {
                            if (behind && !(material.two_sided && material.apart))
                                continue;
                            Piece piece{ &effect, mesh, &m_unlit, its_light(), i, &material, distance, behind };
                            piece.one = &one, piece.later = later;
                            (material.blend <= Material::Masked ? solid : clear).push_back(piece);
                        }
                    }
                }
                continue;
            }
            const Material& material = m_materials.Of(emitter->material);
            DrawnParticles drawn;
            try
            {
                if (IsBeamOrTrail(*emitter)) // 828CC850, 828D6430
                {
                    const std::vector<Particle> before = m_shown.effects ? std::vector<Particle>{} : emitter->particles; // drawing makes beams tremble on, which is for the player's picture only
                    drawn = ReadDrawnBeams(m, m_state, *emitter, { view.eye, emitter->trail.type && !emitter->trail.older ? m_ahead : m_up });
                    if (!m_shown.effects)
                        emitter->particles = before;
                }
                else
                    drawn = ReadDrawnParticles(m, *emitter, { view.eye, m_ahead }, material.blend == Material::Translucent || material.blend == Material::AlphaComposite || material.bends);
            }
            catch (const std::runtime_error& e)
            {
                Trouble(PlainText(effect.path) + ": " + e.what());
            }
            if (drawn.order.empty())
                continue;
            if (m_flocks_used == m_flocks.size())
                m_flocks.emplace_back();
            Flock& flock = m_flocks[m_flocks_used++];
            flock.drawn = std::move(drawn);
            m_count.particles += uint32_t(flock.drawn.corners.size() / 4);
            flock.flare = flock.copies = false, flock.uncovered = 1;
            if (!SendFlock(flock, flock.drawn.corners.data(), flock.drawn.corners.size() * sizeof(ParticleCorner)))
                continue;
            Piece piece{ &effect, nullptr, &m_unlit, its_light(), 0, &material, distance };
            piece.flock = &flock, piece.later = later;
            (material.blend <= Material::Masked ? solid : clear).push_back(piece);
        }
    }

    void SceneRenderer::Copies_(ScriptObject& c, const View& view, std::deque<FallingLight>& falling, std::vector<Piece>& solid, std::vector<Piece>& clear)
    {
        ScriptMachine& m = m_machine;
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, c, u"InstanceStaticMesh"));
        const Mesh* const mesh = shape ? MeshOf(*shape, false) : nullptr;
        if (!mesh || mesh->levels.empty() || !m_seeing.lens.m[2][3]) // 828DFB10: only where what is farther away is smaller
            return;
        const DrawnLevel& level = mesh->levels[0].data;
        const float aside = 1 / m_seeing.lens.m[0][0], upwards = 1 / m_seeing.lens.m[1][1];
        const auto sees = [&](const Vector& at, float radius) { // 823A7100
            const Vector from{ at.x - view.eye.x, at.y - view.eye.y, at.z - view.eye.z };
            const auto outside = [&](const Vector& side, float way, float slope) {
                const Vector away{ side.x * way - m_ahead.x * slope, side.y * way - m_ahead.y * slope, side.z * way - m_ahead.z * slope };
                return from.x * away.x + from.y * away.y + from.z * away.z > radius * std::sqrt(1 + slope * slope);
            };
            return !outside(m_right, 1, aside) && !outside(m_right, -1, aside) && !outside(m_up, 1, upwards) && !outside(m_up, -1, upwards);
        };
        std::vector<Copy> copies;
        try
        {
            copies = ReadCopies(m, c, mesh->middle, mesh->radius, view.eye, sees);
        }
        catch (const std::runtime_error& e)
        {
            Trouble(PlainText(c.path) + ": " + e.what());
        }
        ScriptObject* const own = m.Use(Field<ScriptObject*>(m, c, u"Material")); // 828E19C8
        const Material& material = m_materials.Of(own ? own : level.parts.empty() ? nullptr : level.parts[0].material);
        const Vector& middle = Inside(m, c, u"Bounds").Get<Vector>(u"Origin");
        const float distance = std::hypot(middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z);
        m_count.components++;
        const FallingLight& falls = falling.emplace_back(m_falling.On(c, false));
        for (size_t from = 0; from < copies.size();)
        {
            DrawnCopies drawn = CornersOfCopies(level, copies, from);
            from = drawn.next;
            if (drawn.order.empty())
                continue;
            if (m_flocks_used == m_flocks.size())
                m_flocks.emplace_back();
            Flock& flock = m_flocks[m_flocks_used++];
            flock.drawn = {}, flock.drawn.order = std::move(drawn.order);
            flock.copies = true, flock.flare = false, flock.uncovered = 1;
            if (!SendFlock(flock, drawn.corners.data(), drawn.corners.size() * sizeof(CopyCorner)))
                return;
            for (const bool behind : { true, false })
            {
                if (behind && !(material.two_sided && material.apart))
                    continue;
                Piece piece{ &c, nullptr, &m_unlit, &falls, 0, &material, distance, behind };
                piece.flock = &flock, piece.later = Field<int32_t>(m, c, u"TranslucencySortPriority");
                (material.blend <= Material::Masked ? solid : clear).push_back(piece);
            }
        }
    }

    bool SceneRenderer::SendFlock(Flock& flock, const void* corners, size_t bytes)
    {
        const auto send = [&](std::unique_ptr<Rhi::Buffer>& to, const void* data, size_t size, const char* name) {
            if (!to || to->Size() < size)
                to = m_device.CreateBuffer(uint32_t(size * 2), name);
            if (to)
                m_device.UploadBuffer(*to, 0, data, uint32_t(size));
            return to != nullptr;
        };
        if (send(flock.corners, corners, bytes, "Particles") && send(flock.order, flock.drawn.order.data(), flock.drawn.order.size() * 2, "Triangles of particles"))
            return true;
        Trouble("no memory for particles");
        return false;
    }

    // 828E9040, 828E9400
    void SceneRenderer::Flare_(ScriptObject& flare, const View& view, const Matrix& view_projection, std::vector<Piece>& clear)
    {
        ScriptMachine& m = m_machine;
        ScriptObject* const pattern = m.Use(Field<ScriptObject*>(m, flare, u"Template"));
        if (!pattern || !Field<bool>(m, flare, u"bIsActive"))
            return;
        m_count.components++;
        const FlareEye eye{ Matrix::FromRotationAndOrigin({}, { -view.eye.x, -view.eye.y, -view.eye.z }) * view_projection, m_back, view.eye, m_ahead };
        const FlareBox box = BoxOfFlare(m, flare);
        float& uncovered = m_uncovered[&flare];
        // Nothing counted yet: bFirstFrameOcclusion, which every glow has, makes it nothing at all
        if (m_shown.effects)
            uncovered = Uncovered(m, m_state, uncovered, m_boxes.Counted(flare).value_or(0) / float(m_canvas.color->Width() * m_canvas.color->Height()), box, eye.onto_screen, float(m_canvas.color->Width()), float(m_canvas.color->Height()));
        const std::optional<float> strength = StrengthOfFlare(m, flare, eye);
        if (!strength)
            return;
        const float shown = NumberAt(m, m_state, Inside(m, *pattern, u"ScreenPercentageMap"), uncovered, nullptr);
        const Vector& middle = Inside(m, flare, u"Bounds").Get<Vector>(u"Origin");
        const float distance = std::hypot(middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z);
        for (const DrawnFlare& square : SquaresOfFlare(m, m_state, flare, eye, *strength))
        {
            const Material& material = m_materials.Of(square.material);
            if (material.blend <= Material::Masked) // 828E9178: only what one can see through
                continue;
            if (m_flocks_used == m_flocks.size())
                m_flocks.emplace_back();
            Flock& flock = m_flocks[m_flocks_used++];
            flock.drawn = {}, flock.drawn.order = { 0, 1, 2, 2, 1, 3 }, flock.drawn.world = square.world;
            flock.flare = true, flock.copies = false, flock.uncovered = shown;
            if (!SendFlock(flock, square.corners.data(), sizeof(square.corners)))
                return;
            Piece piece{ &flare, nullptr, &m_unlit, nullptr, 0, &material, distance };
            piece.flock = &flock, piece.later = Field<int32_t>(m, flare, u"TranslucencySortPriority"), piece.in_front = square.in_front;
            clear.push_back(piece);
        }
    }

    // Things, each with all that throws its shadow together with it
    std::vector<SceneRenderer::Thing> SceneRenderer::Throwers(const std::vector<const Piece*>& pieces)
    {
        ScriptMachine& m = m_machine;
        std::vector<Thing> things;
        std::unordered_map<const ScriptObject*, size_t> at;
        for (const Piece* const piece : pieces)
        {
            ScriptObject& c = *piece->component;
            if (piece->behind || piece->flock || piece->one || !Field<bool>(m, c, u"CastShadow"))
                continue;
            ScriptObject* const parent = m.Use(Field<ScriptObject*>(m, c, u"ShadowParent"));
            ScriptObject* const thing = parent ? parent : &c;
            const auto [it, is_new] = at.try_emplace(thing, things.size());
            if (is_new)
                things.push_back({ thing, {} });
            things[it->second].pieces.push_back(piece);
        }
        std::erase_if(things, [&](const Thing& one) {
            ScriptObject& c = *one.component;
            return !Field<bool>(m, c, u"CastShadow") || !Field<bool>(m, c, u"bCastDynamicShadow") || !IsSeen(c) || Field<ScriptObject*>(m, c, u"ShadowParent");
        });
        return things;
    }

    // 8281E968: 0 takes the lamp's light away, the others darken what is there
    uint8_t SceneRenderer::ShadowMode(ScriptObject& lamp)
    {
        ScriptMachine& m = m_machine;
        return !Field<bool>(m, lamp, u"bPrecomputedLightingIsValid") && (IsStored(m, lamp) || IsStill(m, lamp)) ? 0 : Field<uint8_t>(m, lamp, u"LightShadowMode");
    }

    ShadowSize SceneRenderer::SizeFor(ScriptObject& lamp, const ShadowSpace& space, const Vector& middle, float radius, const View& view)
    {
        ScriptMachine& m = m_machine;
        const float scale = float(m_canvas.color->Width()) * 0.5f * m_seeing.lens.m[0][0];
        const float distance = (middle.x - view.eye.x) * m_ahead.x + (middle.y - view.eye.y) * m_ahead.y + (middle.z - view.eye.z) * m_ahead.z;
        return SizeOfShadow(space, radius, scale, distance, Field<int32_t>(m, lamp, u"MinShadowResolution"), Field<int32_t>(m, lamp, u"MaxShadowResolution"), Field<int32_t>(m, lamp, u"ShadowFadeResolution"));
    }

    std::optional<SceneRenderer::Shadow> SceneRenderer::ShadowOf(const Thing& thing, ScriptObject& lamp, const View& view)
    {
        ScriptMachine& m = m_machine;
        Box box;
        float radius = 0;
        const ScriptObject* last = nullptr;
        const auto include = [&](ScriptObject& c, bool first) {
            const Members bounds = Inside(m, c, u"Bounds");
            const Box one{ bounds.Get<Vector>(u"Origin"), bounds.Get<Vector>(u"BoxExtent") };
            if (first)
                box = one, radius = bounds.Get<float>(u"SphereRadius");
            else
                Widen(box, radius, one, bounds.Get<float>(u"SphereRadius"));
        };
        include(*thing.component, true);
        for (const Piece* const piece : thing.pieces)
        {
            if (piece->component != thing.component && piece->component != last)
                include(*piece->component, false);
            last = piece->component;
        }
        Shadow shadow;
        const Matrix& place = Field<Matrix>(m, lamp, u"LightToWorld");
        shadow.lamp = { place.m[3][0], place.m[3][1], place.m[3][2] }, shadow.reach = Field<float>(m, lamp, u"Radius");
        const std::optional<ShadowSpace> space = SpaceOfShadow({ shadow.lamp, shadow.reach, Field<float>(m, lamp, u"ShadowRadiusMultiplier") }, { box.centre, box.extent, radius });
        if (!space)
            return {};
        shadow.space = *space, shadow.size = SizeFor(lamp, *space, box.centre, radius, view);
        if (!shadow.size.shown)
            return {};
        shadow.color = Field<Color>(m, lamp, u"ModShadowColor"), shadow.color[3] = 1;
        // 824460B8: dark up to MinShadowFalloffRadius
        const float begins = Field<float>(m, lamp, u"MinShadowFalloffRadius");
        shadow.fades = { Field<float>(m, lamp, u"ShadowFalloffExponent"), 1 / std::max(1 - begins / shadow.reach, 1e-5f), -(begins / (shadow.reach - begins)) };
        shadow.of = thing.pieces;
        return shadow;
    }

    // 82822070, 82824548, 8285C140: the shadows that darken what is there. A light environment's lamp throws them from the things that stand in it, any other
    // from the things without one
    std::vector<SceneRenderer::Shadow> SceneRenderer::Shadows(const std::vector<Piece>& solid, const View& view)
    {
        ScriptMachine& m = m_machine;
        std::vector<Shadow> all;
        std::vector<const Piece*> pieces;
        for (const Piece& piece : solid)
            pieces.push_back(&piece);
        for (const Thing& thing : Throwers(pieces))
        {
            std::vector<ScriptObject*> lamps;
            ScriptObject* const around = m.Use(Field<ScriptObject*>(m, *thing.component, u"LightEnvironment"));
            if (around && Field<bool>(m, *around, u"bEnabled"))
            {
                const auto its = m_state.surroundings.find(around);
                if (its != m_state.surroundings.end() && its->second.shadow && Field<bool>(m, *its->second.shadow, u"bAttached"))
                    lamps.push_back(its->second.shadow);
            }
            else if (!Field<bool>(m, *thing.component, u"bUsePrecomputedShadows")) // 8285BF30
            {
                for (const ShiningLight& one : thing.pieces[0]->falls->more)
                {
                    if (one.kind != ShiningLight::Directional)
                        lamps.push_back(one.of);
                }
            }
            for (ScriptObject* const lamp : lamps)
            {
                if (!Field<bool>(m, *lamp, u"CastShadows") || !Field<bool>(m, *lamp, u"CastDynamicShadows") || ShadowMode(*lamp) == 0)
                    continue;
                if (std::optional<Shadow> shadow = ShadowOf(thing, *lamp, view))
                    all.push_back(std::move(*shadow));
            }
        }
        return all;
    }

    // 8285C140, 8281DBF0: the lamps of which not all the light arrives
    std::vector<SceneRenderer::Lamp> SceneRenderer::Lamps(const std::vector<Piece>& solid, const View& view)
    {
        ScriptMachine& m = m_machine;
        std::vector<Lamp> all;
        std::unordered_map<const ScriptObject*, size_t> at;
        for (const Piece& piece : solid)
        {
            if (Unlit(m, *piece.material))
                continue;
            for (const ShiningLight& one : piece.falls->more)
            {
                const auto [it, is_new] = at.try_emplace(one.of, all.size());
                if (is_new)
                    all.emplace_back().light = one;
                all[it->second].lit.push_back(&piece);
            }
        }
        for (Lamp& lamp : all)
        {
            ScriptObject& c = *lamp.light.of;
            const Color& bright = lamp.light.color;
            if (bright[0] * bright[0] + bright[1] * bright[1] + bright[2] * bright[2] < 1e-5f)
                continue;
            if (ScriptObject* const function = m.Use(Field<ScriptObject*>(m, c, u"Function")))
            {
                ScriptObject* const source = m.Use(Field<ScriptObject*>(m, *function, u"SourceMaterial"));
                const Material* const pattern = source ? &m_materials.Of(source) : nullptr;
                if (pattern && pattern->base && Field<bool>(m, *pattern->base, u"bUsedAsLightFunction"))
                    lamp.pattern = pattern, lamp.pattern_size = Field<Vector>(m, *function, u"Scale");
            }
            if (!m_shown.shadows || !Field<bool>(m, c, u"CastShadows") || !Field<bool>(m, c, u"CastDynamicShadows") || ShadowMode(c) != 0)
                continue;
            if (lamp.light.kind == ShiningLight::Directional)
            {
                Trouble(PlainText(c.path) + ": a shadow that takes away light from far away");
                continue;
            }
            std::vector<Thing> things = Throwers(lamp.lit);
            if (!Field<bool>(m, c, u"bSelfShadowOnly") && !Field<bool>(m, c, u"bNonModulatedSelfShadowing") && !IsStored(m, c)) // 8285AEB0: one for all that it reaches
            {
                const RoomLamp room{ Field<Matrix>(m, c, u"WorldToLight"), Field<Matrix>(m, c, u"LightToWorld"), Field<float>(m, c, u"Radius") };
                std::vector<ShadowSpace> spaces;
                if (lamp.light.kind == ShiningLight::Spot)
                    spaces.push_back(SpaceOfCone(room, std::acos(lamp.light.edge)));
                else
                {
                    const int32_t least = Field<int32_t>(m, c, u"MinShadowResolution");
                    std::ranges::copy(SpacesAround(room, least > 0 ? least : 32), std::back_inserter(spaces));
                }
                for (const ShadowSpace& space : spaces)
                {
                    Shadow shadow;
                    shadow.space = space, shadow.lamp = lamp.light.place, shadow.reach = room.reach;
                    shadow.size = SizeFor(c, space, lamp.light.place, room.reach, view);
                    if (!shadow.size.shown)
                        continue;
                    for (const Thing& thing : things)
                        shadow.of.insert(shadow.of.end(), thing.pieces.begin(), thing.pieces.end());
                    lamp.shadows.push_back(std::move(shadow));
                }
                continue;
            }
            for (const Thing& thing : things)
            {
                if (Field<bool>(m, *thing.component, u"bUsePrecomputedShadows"))
                    continue;
                if (std::optional<Shadow> shadow = ShadowOf(thing, c, view))
                    lamp.shadows.push_back(std::move(*shadow));
            }
        }
        std::erase_if(all, [](const Lamp& lamp) { return lamp.shadows.empty() && !lamp.pattern; });
        return all;
    }

    namespace
    {
        constexpr uint16_t kSides[36] = { 0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3 };
    }

    bool SceneRenderer::MakeBoxOrder()
    {
        if (!m_box_order && (m_box_order = m_device.CreateBuffer(sizeof(kSides), "Sides of a box")))
            m_device.UploadBuffer(*m_box_order, 0, kSides, sizeof(kSides));
        return m_box_order != nullptr;
    }

    // 82855A98: each darkens what is behind the thing, as seen from the lamp
    bool SceneRenderer::DrawShadows(const std::vector<Shadow>& shadows, const View& view, const Matrix& view_projection, bool less)
    {
        if (shadows.empty())
            return true;
        if (!m_shadow)
        {
            Rhi::TextureDesc desc;
            desc.width = desc.height = kShadowPicture, desc.depth_stencil = true, desc.format = kDepth, desc.name = "Shadow";
            m_shadow = m_device.CreateTexture(desc);
            desc.depth_stencil = false, desc.render_target = true, desc.format = kBeside, desc.name = "Beside the shadow";
            m_shadow_beside = m_device.CreateTexture(desc);
            if (!m_shadow || !m_shadow_beside || !MakeBoxOrder())
                return m_error = "no memory for shadows", false;
        }
        PutShadow& put = less ? m_put_less : m_put_shadow;
        ScreenStep& step = put.step;
        if (!step.pair)
        {
            step = less ? m_steps.Shaders("FShadowProjectionVertexShader", "TShadowProjectionPixelShader<F4SampleManualPCF>", m_error) :
                          m_steps.Shaders("FModShadowProjectionVertexShader", "TModShadowProjectionPixelShaderFPointLightPolicyF4SampleManualPCF", m_error);
            if (!step.pair)
                return false;
            Rhi::PipelineDesc how;
            how.vertex_shader = &step.pair->corners, how.pixel_shader = &step.pair->pixels, how.color_format = less ? kBeside : kColor, how.depth_format = kDepth;
            for (const ShaderPair::Input& input : step.pair->inputs)
                how.elements.push_back({ input.semantic, Rhi::Format::R32G32B32A32_FLOAT, 0, 0 });
            // First the dots that lie in the box are found: more of its near sides than of its far ones are in front of them. This counts right wherever the eye is.
            how.write_mask = 0, how.depth_test = true, how.depth_func = Rhi::CompareFunc::GreaterEqual, how.stencil_test = true;
            how.front.depth_fail = Rhi::StencilOp::IncrementWrap, how.back.depth_fail = Rhi::StencilOp::DecrementWrap;
            step.pipeline = m_device.CreatePipeline(how);
            // Then each of them once
            how.write_mask = 0xF, how.depth_test = false, how.depth_func = Rhi::CompareFunc::Always;
            how.front = how.back = { Rhi::CompareFunc::NotEqual, Rhi::StencilOp::Keep, Rhi::StencilOp::Keep, Rhi::StencilOp::Zero };
            how.blend = true, how.src = Rhi::BlendFactor::DestColor, how.dst = Rhi::BlendFactor::Zero, how.src_alpha = Rhi::BlendFactor::Zero, how.dst_alpha = Rhi::BlendFactor::One;
            put.darken = m_device.CreatePipeline(how);
        }
        if (!step.pipeline || !put.darken)
            return m_error = "no pipeline for shadows", false;

        // From the eye, where the numbers are small
        const Matrix& on_screen = view_projection;
        const Matrix back = on_screen.Inverse();
        Matrix lens;
        lens.m[2][2] = m_seeing.lens.m[2][2], lens.m[3][2] = m_seeing.lens.m[3][2];
        const Matrix to_world = FromDots(lens) * back;
        m_device.CopyTexture(*m_canvas.depth_seen, 0, 0, *m_canvas.depth, 0, 0, m_canvas.depth->Width(), m_canvas.depth->Height());
        const CompiledShader& p = *step.pixels;
        for (size_t i = 0; i < shadows.size(); i++)
        {
            const Shadow& shadow = shadows[i];
            m_device.PushMarker("Shadow");
            m_device.ClearDepth(*m_shadow, 1, 0);
            m_device.SetRenderTarget(*m_shadow_beside, m_shadow.get());
            m_device.SetViewport(float(kShadowEdge), float(kShadowEdge), float(shadow.size.width), float(shadow.size.height));
            m_device.SetScissor(int32_t(kShadowEdge), int32_t(kShadowEdge), int32_t(kShadowEdge + shadow.size.width), int32_t(kShadowEdge + shadow.size.height));
            for (const Piece* const piece : shadow.of)
            {
                if (!piece->mesh->levels[0].data.parts[piece->part].throws_shadow)
                    continue;
                Piece one = *piece;
                if (!one.material->holes) // 82851CD8: what covers all of its triangles does not need its own shaders
                {
                    one.both_sides = one.material->two_sided;
                    const Material& usual = m_materials.Of(nullptr);
                    if (usual.Find("TShadowDepthVertexShader<ShadowDepth_OutputDepth>", ShapeOf(one)).shader)
                        one.material = &usual;
                }
                m_count.left_out += !Piece_(one, { nullptr, nullptr, &shadow }, view, view_projection);
            }

            std::array<Color, 8> corners; // 828535D8
            const Matrix from_shadow = shadow.space.receiver.Inverse();
            const Vector& lamp = shadow.space.from;
            for (size_t k = 0; k < 8; k++)
            {
                const Color at{ k & 4 ? 1.0f : -1.0f, k & 2 ? 1.0f : -1.0f, k & 1 ? 1.0f : 0.0f, 1 };
                Color to{};
                for (size_t to_axis = 0; to_axis < 4; to_axis++)
                    for (size_t axis = 0; axis < 4; axis++)
                        to[to_axis] += at[axis] * from_shadow.m[axis][to_axis];
                corners[k] = { to[0] / to[3] + lamp.x - view.eye.x, to[1] / to[3] + lamp.y - view.eye.y, to[2] / to[3] + lamp.z - view.eye.z, 1 };
            }
            if (m_shadow_boxes.size() <= i)
                m_shadow_boxes.push_back(m_device.CreateBuffer(sizeof(corners), "Box of a shadow"));
            if (!m_shadow_boxes[i])
                return m_device.PopMarker(), m_error = "no memory for the box of a shadow", false;
            m_device.UploadBuffer(*m_shadow_boxes[i], 0, corners.data(), sizeof(corners));

            Constants corner_values, values;
            std::memcpy(corner_values.values.data(), &on_screen, sizeof(on_screen));
            values.values[kPixelColorScale] = { 1, 1, 1, 1 }, values.values[kPixelScreenPlace] = { 0.5f, -0.5f, 0.5f, 0.5f }, values.values[kPixelDepthRange] = m_depth_range;
            Shared shared;
            for (const auto& [to_fill, code] : { std::pair(&corner_values, &step.pair->corner_code), std::pair(&values, &step.pair->pixel_code) })
            {
                for (const ShaderCode::Fixed& one : code->fixed)
                    to_fill->values[one.place] = one.value;
                for (const ShaderCode::Loop& one : code->loops)
                    shared.loops[one.place] = one.value;
            }
            const Matrix into = FromScreenToShadow(shadow.space, shadow.size, lens, back, view.eye);
            const Color place{ shadow.lamp.x - view.eye.x, shadow.lamp.y - view.eye.y, shadow.lamp.z - view.eye.z, 1 / shadow.reach };
            const Color size{ float(kShadowPicture), float(kShadowPicture), 60, 0 };
            values.Put(p.Find("ScreenToShadowMatrix"), &into, sizeof(into));
            values.Put(p.Find("ScreenToWorld"), &to_world, sizeof(to_world));
            values.Put(p.Find("ShadowModulateColor"), &shadow.color, sizeof(shadow.color));
            values.Put(p.Find("ShadowBufferSizeAndSoftTransitionScale"), &size, sizeof(size));
            values.Put(p.Find("LightPosition"), &place, sizeof(place)); // 82446B20
            values.Put(p.Find("FalloffParameters"), &shadow.fades, sizeof(shadow.fades));
            values.Put(p.Find("ShadowFadeFraction"), &shadow.size.strength, sizeof(shadow.size.strength));
            std::ranges::fill(shared.flat, m_white.index), std::ranges::fill(shared.samplers, m_exact);
            for (const auto& [name, picture] : { std::pair("SceneDepthTexture", m_canvas.depth_seen.get()), std::pair("ShadowDepthTexture", m_shadow.get()) })
            {
                if (const ShaderPlace* const at = p.Find(name); at && at->extra < std::size(shared.flat))
                    shared.flat[at->extra] = m_device.TextureIndex(*picture, {});
            }
            m_device.SetRenderTarget(less ? *m_canvas.reaching : *m_canvas.color, m_canvas.depth.get());
            m_device.SetViewport(0, 0, float(m_canvas.color->Width()), float(m_canvas.color->Height()), 1, 0);
            m_device.SetScissor(0, 0, int32_t(m_canvas.color->Width()), int32_t(m_canvas.color->Height()));
            m_device.SetStencilRef(0);
            for (Rhi::Pipeline* const pipeline : { step.pipeline.get(), put.darken.get() })
            {
                m_device.SetPipeline(*pipeline);
                m_device.SetConstants(Rhi::ConstantBlock::Vertex, corner_values.values.data(), sizeof(corner_values.values));
                m_device.SetConstants(Rhi::ConstantBlock::Pixel, values.values.data(), sizeof(values.values));
                m_device.SetConstants(Rhi::ConstantBlock::Shared, &shared, sizeof(shared));
                m_device.SetVertexBuffer(0, *m_shadow_boxes[i], 0, sizeof(corners), sizeof(Color));
                m_device.SetIndexBuffer(*m_box_order, 0, 72, false);
                m_device.DrawIndexed(36);
            }
            m_device.PopMarker();
        }
        return true;
    }

    // 8281D1D8: what a lamp shines through, which takes some of its light away
    bool SceneRenderer::DrawPattern(const Lamp& lamp, const View& view)
    {
        const Material& material = *lamp.pattern;
        const Material::Found corners = material.Find("FLightFunctionVertexShader", {}), pixels = material.Find("FLightFunctionPixelShader", {});
        if (!corners.shader || !pixels.shader)
            return Trouble(PlainText(material.worn->path) + ": " + (!material.trouble.empty() ? material.trouble : "without the shaders of a light's pattern")), m_count.left_out++, true;
        const ShaderPair& pair = m_shaders.Of(*corners.cache, corners.shader->identity, *pixels.cache, pixels.shader->identity);
        if (!pair.error.empty())
            return Trouble(PlainText(material.worn->path) + ": " + pair.error), m_count.left_out++, true;
        std::unique_ptr<Rhi::Pipeline>& pipeline = m_patterns[{ &pair, m_seeing.turned }];
        if (!pipeline)
        {
            Rhi::PipelineDesc how;
            how.vertex_shader = &pair.corners, how.pixel_shader = &pair.pixels, how.color_format = kBeside, how.depth_format = kDepth;
            for (const ShaderPair::Input& input : pair.inputs)
                how.elements.push_back({ input.semantic, Rhi::Format::R32G32B32A32_FLOAT, 0, 0 });
            how.cull = m_seeing.turned ? Rhi::CullMode::Back : Rhi::CullMode::Front; // only the far sides of the box are drawn, which are there wherever the eye is
            how.blend = true, how.src = Rhi::BlendFactor::DestColor, how.dst = Rhi::BlendFactor::Zero, how.src_alpha = Rhi::BlendFactor::Zero, how.dst_alpha = Rhi::BlendFactor::One;
            pipeline = m_device.CreatePipeline(how);
        }
        if (m_pattern_boxes.size() <= m_patterns_used)
            m_pattern_boxes.push_back(m_device.CreateBuffer(8 * sizeof(Color), "Box of a light"));
        Rhi::Buffer* const box = m_pattern_boxes[m_patterns_used++].get();
        if (!pipeline || !box || !MakeBoxOrder())
            return m_error = "no memory for a light's pattern", false;
        const Vector& at = lamp.light.place;
        const float reach = 1 / lamp.light.by_radius;
        std::array<Color, 8> places;
        for (size_t k = 0; k < 8; k++)
            places[k] = { at.x - view.eye.x + (k & 4 ? reach : -reach), at.y - view.eye.y + (k & 2 ? reach : -reach), at.z - view.eye.z + (k & 1 ? reach : -reach), 1 };
        m_device.UploadBuffer(*box, 0, places.data(), sizeof(places));

        const Matrix on_screen = m_seeing.axes * m_seeing.lens;
        Matrix lens, move, smaller;
        lens.m[2][2] = m_seeing.lens.m[2][2], lens.m[3][2] = m_seeing.lens.m[3][2];
        move.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { view.eye.x, view.eye.y, view.eye.z, 1 } } };
        smaller.m = { { { 1 / lamp.pattern_size.x, 0, 0, 0 }, { 0, 1 / lamp.pattern_size.y, 0, 0 }, { 0, 0, 1 / lamp.pattern_size.z, 0 }, { 0, 0, 0, 1 } } };
        const Matrix into = FromDots(lens) * on_screen.Inverse() * move * Field<Matrix>(m_machine, *lamp.light.of, u"WorldToLight") * smaller;
        Constants corner_values, values;
        Shared shared;
        std::memcpy(&corner_values.values[kCornerViewProjection], &on_screen, sizeof(on_screen));
        values.values[kPixelColorScale] = { 1, 1, 1, 1 }, values.values[kPixelScreenPlace] = { 0.5f, -0.5f, 0.5f, 0.5f }, values.values[kPixelDepthRange] = m_depth_range;
        for (const auto& [to_fill, code] : { std::pair(&corner_values, &pair.corner_code), std::pair(&values, &pair.pixel_code) })
        {
            for (const ShaderCode::Fixed& one : code->fixed)
                to_fill->values[one.place] = one.value;
            for (const ShaderCode::Loop& one : code->loops)
                shared.loops[one.place] = one.value;
        }
        const CompiledShader& p = *pixels.shader;
        const float gray = 0;
        values.Put(p.Find("ScreenToLight"), &into, sizeof(into));
        values.Put(p.Find("GreyscaleFactor"), &gray, sizeof(gray));
        m_materials.Fill(corners, material, view.now, corner_values.values), m_materials.Fill(pixels, material, view.now, values.values);
        PutPictures(pixels, material, shared);
        if (const ShaderPlace* const depth = p.Find("SceneDepthTexture"); depth && depth->extra < 16)
            shared.flat[depth->extra] = m_device.TextureIndex(*m_canvas.depth_seen, {}), shared.samplers[depth->extra] = m_exact;
        m_device.PushMarker("Pattern of a light");
        m_device.SetPipeline(*pipeline);
        m_device.SetConstants(Rhi::ConstantBlock::Vertex, corner_values.values.data(), sizeof(corner_values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Pixel, values.values.data(), sizeof(values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Shared, &shared, sizeof(shared));
        m_device.SetVertexBuffer(0, *box, 0, sizeof(places), sizeof(Color));
        m_device.SetIndexBuffer(*m_box_order, 0, 72, false);
        m_device.DrawIndexed(36);
        m_device.PopMarker();
        return true;
    }

    // 8281DBF0
    // 82924C48. What takes light away is drawn twice: first here, how dark it makes what is under it, then like all that is seen through. The materials that
    // ask for it weaken themselves by this picture
    bool SceneRenderer::DrawDarkening(const std::vector<Piece>& clear, const View& view, const Matrix& view_projection)
    {
        m_left = nullptr;
        if (std::ranges::none_of(clear, [](const Piece& piece) { return piece.material->darkens; }))
            return true;
        const uint32_t width = m_canvas.color->Width() / 4, height = m_canvas.color->Height() / 4;
        Rhi::Texture *const left = m_steps.Between("Light that is left", width, height, Rhi::Format::R8G8B8A8_UNORM, 1),
                     *const other = m_steps.Between("Light that is left, blurred along lines", width, height, Rhi::Format::R8G8B8A8_UNORM);
        if (!left || !other)
            return m_error = "no memory for the light that is left", false;
        m_device.PushMarker("Light that is left");
        if (!m_depth_is_seen)
            m_device.CopyTexture(*m_canvas.depth_seen, 0, 0, *m_canvas.depth, 0, 0, m_canvas.depth->Width(), m_canvas.depth->Height()), m_depth_is_seen = true;
        const float all[4] = { 1, 1, 1, 1 };
        m_device.ClearTexture(*left, all);
        m_device.SetRenderTarget(*left, nullptr);
        m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
        m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
        Added darkens;
        darkens.darkens = true;
        for (const Piece& piece : clear)
        {
            if (piece.material->darkens)
                m_count.left_out += !Piece_(piece, darkens, view, view_projection);
        }
        const bool blurred = m_steps.Blur(*left, *other, Rhi::Format::R8G8B8A8_UNORM, BlurTaps(4, 1), { -1, -1, 2, 2 }, m_error);
        m_device.PopMarker();
        m_left = left;
        return blurred;
    }

    // 8281B488: how much fog is before the far sides of the shape and how much before its near ones, in pictures half as wide and high, and then
    // the difference over the scene. Nothing stands before the sides themselves; the fog ends at what is there
    bool SceneRenderer::DrawHaze(const Piece& piece, const View& view, const Matrix& view_projection)
    {
        const std::optional<Haze> haze = piece.component ? HazeOf(m_machine, *piece.component, view.eye) : std::nullopt;
        if (!haze)
            return true;
        const uint32_t width = std::max(m_canvas.color->Width() / 2, 1u), height = std::max(m_canvas.color->Height() / 2, 1u);
        m_haze = { m_steps.Between("Fog before the near sides", width, height, Rhi::Format::R8G8B8A8_UNORM), m_steps.Between("Fog before the far sides", width, height, Rhi::Format::R8G8B8A8_UNORM) };
        if (!m_haze[0] || !m_haze[1])
            return m_error = "no memory for fog that fills a shape", false;
        const Rhi::ScopedMarker marker(m_device, "Fog that fills a shape");
        if (!m_depth_is_seen)
            m_device.CopyTexture(*m_canvas.depth_seen, 0, 0, *m_canvas.depth, 0, 0, m_canvas.depth->Width(), m_canvas.depth->Height()), m_depth_is_seen = true;
        Piece sides = piece;
        constexpr float kNothing[4] = {};
        bool drawn = true;
        for (const bool far_sides : { true, false })
        {
            sides.behind = far_sides;
            m_device.ClearTexture(*m_haze[far_sides], kNothing);
            m_device.SetRenderTarget(*m_haze[far_sides], nullptr);
            m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
            m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
            drawn &= Piece_(sides, { .haze = &*haze }, view, view_projection);
        }
        if (m_hazes == 255) // the original clears the stencil, which the depth would not outlive here
            return Trouble("more than 255 shapes full of fog"), true;
        m_hazes++;
        m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
        m_device.SetViewport(0, 0, float(m_canvas.color->Width()), float(m_canvas.color->Height()), 1, 0);
        m_device.SetScissor(0, 0, int32_t(m_canvas.color->Width()), int32_t(m_canvas.color->Height()));
        m_device.SetStencilRef(m_hazes);
        sides.behind = true;
        m_count.left_out += !(drawn && Piece_(sides, { .haze = &*haze, .over_scene = true }, view, view_projection));
        return true;
    }

    bool SceneRenderer::DrawLamp(const Lamp& lamp, const View& view, const Matrix& view_projection)
    {
        const uint32_t width = m_canvas.color->Width(), height = m_canvas.color->Height();
        if (!m_canvas.reaching || m_canvas.reaching->Width() != width || m_canvas.reaching->Height() != height)
        {
            Rhi::TextureDesc desc;
            desc.width = width, desc.height = height, desc.render_target = true, desc.format = kBeside, desc.name = "Light that arrives";
            std::ranges::fill(desc.clear_color, 1.0f);
            if (m_canvas.reaching = m_device.CreateTexture(desc); !m_canvas.reaching)
                return m_error = "no memory for the light that arrives", false;
        }
        const auto into = [&](Rhi::Texture& picture) {
            m_device.SetRenderTarget(picture, m_canvas.depth.get());
            m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
            m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
        };
        const float all[4] = { 1, 1, 1, 1 };
        m_device.ClearTexture(*m_canvas.reaching, all);
        if (!DrawShadows(lamp.shadows, view, view_projection, true))
            return false;
        if (lamp.pattern)
        {
            m_device.CopyTexture(*m_canvas.depth_seen, 0, 0, *m_canvas.depth, 0, 0, width, height);
            into(*m_canvas.reaching);
            if (!DrawPattern(lamp, view))
                return false;
        }
        into(*m_canvas.color);
        for (const Piece* const piece : lamp.lit)
            m_count.left_out += !Piece_(*piece, { nullptr, &lamp.light, nullptr, true }, view, view_projection);
        return true;
    }

    bool SceneRenderer::DrawFog()
    {
        const Fog& fog = m_fog;
        if (fog.Count() == 0)
            return true;
        ScreenStep* const step = m_steps.Of(fog.CornerKind(), fog.PixelKind(), m_error, kColor, ScreenSteps::Mix::WeighedByAlpha);
        if (!step)
            return false;
        const auto way = [&](const Vector& axis, float length) { return Color{ axis.x * length, axis.y * length, axis.z * length, 0 }; };
        Constants corners, values;
        values.values[kPixelDepthRange] = m_depth_range;
        fog.Fill(*step->corners, corners, *step->pixels, values, { way(m_right, 1 / m_seeing.lens.m[0][0]), way(m_up, 1 / m_seeing.lens.m[1][1]), way(m_ahead, 1) });
        m_device.PushMarker("Fog");
        m_steps.Draw(*step, { { "SceneDepthTexture", m_canvas.depth.get() } }, *m_canvas.color, corners, values, false);
        m_device.PopMarker();
        return true;
    }

    // 82821378, 8282B138, 828212A8: for one light after the other, with what the light before it has left
    bool SceneRenderer::DrawShafts(const View& view, const Matrix& view_projection)
    {
        constexpr Rhi::Format kSmallColor = Rhi::Format::R16G16B16A16_FLOAT, kShafts = Rhi::Format::R16G16B16A16_SNORM; // as the original's, where nothing is brighter than 1
        const uint32_t width = m_canvas.color->Width(), height = m_canvas.color->Height();
        const Matrix onto_screen = Matrix::FromRotationAndOrigin({}, { -view.eye.x, -view.eye.y, -view.eye.z }) * view_projection;
        std::vector<ScriptObject*> lights;
        for (const std::vector<ScriptObject*>& some : { m_state.moving_lights.All(), m_state.still_lights.All(), m_state.strongest_points.All(), m_state.strongest_spots.All(), std::vector{ m_state.strongest_sun } })
            lights.insert(lights.end(), some.begin(), some.end());
        Rhi::Texture* half = nullptr;
        for (ScriptObject* const light : lights)
        {
            if (!m_wanted.light_shafts || !light || !Field<bool>(m_machine, *light, u"bEnabled") || !IsInPicture(m_machine, *light))
                continue;
            const std::optional<LightShafts> shafts = ShaftsOf(m_machine, *light, view.eye, onto_screen, width, height);
            if (!shafts)
                continue;
            const Rhi::ScopedMarker marker(m_device, "Shafts of light");
            const float dot_wide = 1 / float(width), dot_high = 1 / float(height);
            if (!half) // the original sees its picture as one of half the size with four samples a dot, and as half as bright
            {
                half = m_steps.Between("Half of the scene", std::max(width / 2, 1u), std::max(height / 2, 1u), kSmallColor);
                ScreenStep* const less = m_steps.Of("TFilterVertexShader<4>", "TFilterPixelShaderDepthInAlpha<4>", m_error, kSmallColor);
                if (!half || !less)
                    return m_error = m_error.empty() ? "no half of the scene" : m_error, false;
                Constants corners, values;
                values.values[kPixelDepthRange] = m_depth_range;
                const float x = 0.5f * dot_wide, y = 0.5f * dot_high;
                const std::vector<Color> places = TapPlaces({ { -x, -y }, { x, -y }, { -x, y }, { x, y } });
                corners.Put(less->corners->Find("SampleOffsets"), places.data(), places.size() * sizeof(Color));
                std::array<Color, 4> even;
                even.fill({ 0.125f, 0.125f, 0.125f, 0.125f });
                values.Put(less->pixels->Find("SampleWeights"), even.data(), sizeof(even));
                m_steps.Draw(*less, { { "FilterTexture", m_canvas.color.get() }, { "SceneDepthTexture", m_canvas.depth.get() } }, *half, corners, values);
            }
            const uint32_t wide = std::max(width / LightShafts::kSmaller, 1u), high = std::max(height / LightShafts::kSmaller, 1u);
            Rhi::Texture *const bright = m_steps.Between("What shines around a lamp", wide, high, kShafts), *const smeared = m_steps.Between("Shafts of light", wide, high, kShafts);
            ScreenStep* const gather = m_steps.Of("FDownsampleLightShaftsVertexShader", shafts->has_place ? "TDownsampleLightShaftsPixelShader<TRUE>" : "TDownsampleLightShaftsPixelShader<FALSE>", m_error, kShafts);
            ScreenStep* const smear = gather ? m_steps.Of("FScreenVertexShader", "FBlurLightShaftsPixelShader", m_error, kShafts) : nullptr;
            ScreenStep* const lay = smear ? m_steps.Of("FApplyLightShaftsVertexShader", "FApplyLightShaftsPixelShader", m_error, kColor, ScreenSteps::Mix::WeighedByAlpha) : nullptr;
            if (!bright || !smeared || !lay)
                return m_error = m_error.empty() ? "no memory for shafts of light" : m_error, false;
            {
                // For the original a dot is where its upper left corner is. So its rays are those of the first of the dots that it puts together
                constexpr float kAside = float(LightShafts::kSmaller - 1);
                const auto way = [](const Vector& axis, float length) { return Color{ axis.x * length, axis.y * length, axis.z * length, 0 }; };
                std::array<Color, 3> rays{ way(m_right, 1 / m_seeing.lens.m[0][0]), way(m_up, 1 / m_seeing.lens.m[1][1]), way(m_ahead, 1) };
                for (size_t i = 0; i < 3; i++)
                    rays[2][i] += rays[1][i] * kAside * dot_high - rays[0][i] * kAside * dot_wide;
                Constants corners, values;
                corners.Put(gather->corners->Find("ScreenToWorld"), rays.data(), sizeof(rays));
                values.values[kPixelDepthRange] = m_depth_range;
                shafts->Fill(*gather->pixels, values);
                const std::array<Color, 2> dots{ { { 0, 0, 2 * dot_wide, 0 }, { 0, 2 * dot_high, 2 * dot_wide, 2 * dot_high } } };
                values.Put(gather->pixels->Find("SampleOffsets"), dots.data(), sizeof(dots));
                m_steps.Draw(*gather, { { "SmallSceneColorTexture", half }, { "SceneDepthTexture", m_canvas.depth.get() } }, *bright, corners, values, true, nullptr, "SceneDepthTexture");
            }
            {
                Constants corners, values;
                shafts->Fill(*smear->pixels, values);
                m_steps.Draw(*smear, { { "SourceTexture", bright } }, *smeared, corners, values);
            }
            Constants corners, values;
            const auto onto = [&](const char* name, float dots_wide, float dots_high) { // 82820D58, half a dot of each picture aside
                const Color place{ 0.5f, -0.5f, 0.5f + 0.5f / dots_high - 0.5f * dot_high, 0.5f + 0.5f / dots_wide - 0.5f * dot_wide };
                corners.Put(lay->corners->Find(name), place.data(), sizeof(place));
            };
            onto("SourceTextureScaleBias", float(wide), float(high)), onto("SceneColorScaleBias", float(half->Width()), float(half->Height()));
            shafts->Fill(*lay->pixels, values);
            m_steps.Draw(*lay, { { "SourceTexture", smeared }, { "SmallSceneColorTexture", half } }, *m_canvas.color, corners, values);
        }
        return true;
    }

    Show::FilmRenderer::Found SceneRenderer::PictureNamed(const std::u16string& path)
    {
        const Loaded* const loaded = PictureOf(m_machine.World().Find(path, u"Texture2D"));
        return loaded ? Show::FilmRenderer::Found{ loaded->texture.get(), loaded->gamma } : Show::FilmRenderer::Found{};
    }

    bool SceneRenderer::DrawFilms()
    {
        if (!m_picture)
            return m_error = "films need a picture to lie on", false;
        m_films->Over(*m_picture, m_picture->Width(), m_picture->Height());
        // 82A37280: the picture that the other films are painted on, over the whole screen
        ScriptMachine& m = m_machine;
        ScriptObject* const window = m.Use(Field<ScriptObject*>(m, *m_state.engine, u"GameViewport"));
        ScriptObject* const way = window && Is(m, *window, u"OurGameGFx.OurGFxGameViewportClient") ? m.Use(Field<ScriptObject*>(m, *window, u"UIApplyMaterial")) : nullptr;
        if (!way) // the original lays the picture there by itself then; the game always has one
            return true;
        if (!WholeScreen())
            return false;
        const Rhi::ScopedMarker marker(m_device, "Interface");
        const float width = float(m_picture->Width()), height = float(m_picture->Height());
        for (ScriptObject* const cloud : m_state.drawn_in_view)
            if (Is(m, *cloud, u"SHGame.CloudComponent"))
                if (const auto one = PaintOf(m, *cloud, { width, height }, { width, height }))
                    PaintOn(*m_picture, *one->paint, { one->left, one->top, one->width, one->height });
        // As high as it is wide, whatever the window's shape: the films have square stages that are squeezed into the picture, and are drawn for what then stays at the middle
        PaintOn(*m_picture, *way, { 0, (height - width) * 0.5f, width, width });
        return true;
    }

    std::optional<std::array<float, 2>> SceneRenderer::OnPainted(const ScriptObject& picture, const std::array<float, 2>& at) const
    {
        if (!m_picture || !(at[0] >= 0 && at[0] <= 1 && at[1] >= 0 && at[1] <= 1))
            return {};
        // From the eye through that place: two points of the line, one near and one farther away
        const auto onto = [](const Matrix& a, const Color& p) {
            Color r{};
            for (size_t k = 0; k < 4; k++)
                r[k] = p[0] * a.m[0][k] + p[1] * a.m[1][k] + p[2] * a.m[2][k] + p[3] * a.m[3][k];
            return Vector{ r[0] / r[3], r[1] / r[3], r[2] / r[3] };
        };
        const float x = at[0] * 2 - 1, y = 1 - at[1] * 2;
        const auto less = [](const Vector& a, const Vector& b) { return Vector{ a.x - b.x, a.y - b.y, a.z - b.z }; };
        const auto cross = [](const Vector& a, const Vector& b) { return Vector{ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; };
        const auto dot = [](const Vector& a, const Vector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        std::optional<std::array<float, 2>> found;
        float nearest = std::numeric_limits<float>::infinity();
        bool in_scene = false;
        for (const Showing& one : m_showing)
        {
            const DrawnLevel& data = one.level->data;
            if (one.picture != &picture || !data.picture_sets)
                continue;
            in_scene = true;
            const Matrix back = m_back * one.world.Inverse();
            const Vector from = onto(back, { x, y, 1, 1 }), ray = less(onto(back, { x, y, 0.5f, 1 }), from);
            for (uint32_t i = 0; i < one.part->triangles; i++)
            {
                const uint16_t* const corner = &data.order[one.part->first + i * 3];
                const Vector &a = data.places[corner[0]], along = less(data.places[corner[1]], a), beside = less(data.places[corner[2]], a);
                const Vector p = cross(ray, beside), start = less(from, a), q = cross(start, along);
                const float size = dot(along, p);
                if (size == 0)
                    continue;
                const float u = dot(start, p) / size, v = dot(ray, q) / size, far = dot(beside, q) / size;
                if (!(u >= 0 && v >= 0 && u + v <= 1 && far >= 0 && far < nearest))
                    continue;
                const auto &ta = data.picture_places[corner[0] * data.picture_sets], &tb = data.picture_places[corner[1] * data.picture_sets], &tc = data.picture_places[corner[2] * data.picture_sets];
                nearest = far;
                found = { ta[0] + (tb[0] - ta[0]) * u + (tc[0] - ta[0]) * v, ta[1] + (tb[1] - ta[1]) * u + (tc[1] - ta[1]) * v };
            }
        }
        if (in_scene)
            return found;
        const float width = float(m_picture->Width()), height = float(m_picture->Height()); // as DrawFilms lays it
        return std::array{ at[0], (at[1] * height - (height - width) * 0.5f) / width };
    }

    // 827B9790
    void SceneRenderer::PaintOn(Rhi::Texture& to, ScriptObject& paint, const std::array<float, 4>& place)
    {
        const float width = float(to.Width()), height = float(to.Height());
        m_device.SetRenderTarget(to, nullptr);
        m_device.SetViewport(0, 0, width, height);
        m_device.SetScissor(0, 0, int32_t(to.Width()), int32_t(to.Height()));
        Piece piece{ nullptr, &m_whole, &m_unlit };
        piece.material = &m_materials.Of(&paint), piece.finished = true;
        Matrix there = Matrix::FromRotationAndOrigin({}, {});
        there.m[0][0] = place[2] / width, there.m[3][0] = (place[0] * 2 + place[2]) / width - 1;
        there.m[1][1] = place[3] / height, there.m[3][1] = 1 - (place[1] * 2 + place[3]) / height;
        View view;
        view.now = m_now_of_films;
        m_count.left_out += !Piece_(piece, {}, view, there);
    }

    bool SceneRenderer::Smear(const EngineState::Smeared& what)
    {
        const Loaded *const from = PictureOf(what.from), *const to = what.to ? PictureOf(what.to) : from;
        if (!from || !to || !to->painted)
            return true;
        if (!what.to) // 82C40B28
        {
            constexpr float kNothing[4] = { 0, 0, 0, 1 }; // 837375D4
            m_device.ClearTexture(*to->texture, kNothing);
            return true;
        }
        // 82C41078: lfs f0,16(r31) / lfs f13,12(r31) / fmuls f12,f0,f13 / fdivs f11,f12,f30, and 20(r31) as it is
        ScreenStep* const step = m_steps.Of("THiSampleBlurFilterVertexShader", "THiSampleBlurFilterPixelShader<64>", m_error);
        if (!step)
            return false;
        const Rhi::ScopedMarker marker(m_device, "Text that is blurred");
        Constants corners, values;
        const Color offset{ what.scale * what.blur / float(to->texture->Width()), 0, 0, 0 }, less{ what.darkening, 0, 0, 0 };
        values.Put(step->pixels->Find("Offset"), offset.data(), sizeof(offset)), values.Put(step->pixels->Find("SampleIntensityDecrease"), less.data(), sizeof(less));
        m_steps.Draw(*step, { { "FilterTexture", from->texture.get() } }, *to->texture, corners, values);
        return true;
    }

    // 82C309B8: the picture becomes black, and each spot is added to it: 827BC158 with "li r25,3; stw r25,116(r1)", the third way of mixing
    bool SceneRenderer::Wound(const EngineState::Wounded& what)
    {
        struct Corner { float place[4], on[2], color[4]; };
        const Loaded *const to = PictureOf(what.picture), *const spot = what.spot ? PictureOf(what.spot) : nullptr;
        if (!to || !to->painted)
            return true;
        const Rhi::ScopedMarker marker(m_device, "Wounds");
        constexpr float kNothing[4] = { 0, 0, 0, 1 };
        m_device.ClearTexture(*to->texture, kNothing);
        if (!spot || what.spots.empty())
            return true;
        if (!m_wound.pair)
        {
            m_wound = m_steps.Shaders("FSimpleElementVertexShader", "FSimpleElementPixelShader", m_error);
            if (!m_wound.pair)
                return false;
            Rhi::PipelineDesc how;
            how.vertex_shader = &m_wound.pair->corners, how.pixel_shader = &m_wound.pair->pixels, how.color_format = Rhi::Format::R8G8B8A8_UNORM;
            how.blend = true, how.src = how.dst = Rhi::BlendFactor::One, how.src_alpha = Rhi::BlendFactor::Zero, how.dst_alpha = Rhi::BlendFactor::One;
            for (const ShaderPair::Input& input : m_wound.pair->inputs)
            {
                const bool place = input.what == CornerValue::Place, on = input.what == CornerValue::Texture;
                how.elements.push_back({ input.semantic, on ? Rhi::Format::R32G32_FLOAT : Rhi::Format::R32G32B32A32_FLOAT, 0, uint32_t(place ? offsetof(Corner, place) : on ? offsetof(Corner, on) : offsetof(Corner, color)) });
            }
            m_wound.pipeline = m_device.CreatePipeline(how);
        }
        if (!m_wound.pipeline)
            return m_error = "no pipeline for wounds", false;
        std::vector<Corner> corners;
        for (const EngineState::Spot& one : what.spots)
        {
            const auto at = [&](float right, float down) {
                return Corner{ { one.x + one.width * right, one.y + one.height * down, 0, 1 }, { right, down }, { one.colour[0], one.colour[1], one.colour[2], one.colour[3] } };
            };
            for (const Corner& corner : { at(0, 0), at(1, 0), at(0, 1), at(0, 1), at(1, 0), at(1, 1) })
                corners.push_back(corner);
        }
        const uint32_t size = uint32_t(corners.size() * sizeof(Corner));
        if (!m_spots || m_spots->Size() < size)
            m_spots = m_device.CreateBuffer(size, "Wounds");
        if (!m_spots)
            return m_error = "no memory for wounds", false;
        m_device.UploadBuffer(*m_spots, 0, corners.data(), size);
        const float width = float(to->texture->Width()), height = float(to->texture->Height());
        Matrix on_picture = Matrix::FromRotationAndOrigin({}, { -1, 1, 0 });
        on_picture.m[0][0] = 2 / width, on_picture.m[1][1] = -2 / height;
        Constants corner_values, values;
        corner_values.Put(m_wound.corners->Find("Transform"), &on_picture, sizeof(on_picture));
        values.values[kPixelColorScale] = { 1, 1, 1, 1 };
        Shared shared;
        for (const auto& [to_fill, code] : { std::pair(&corner_values, &m_wound.pair->corner_code), std::pair(&values, &m_wound.pair->pixel_code) })
        {
            for (const ShaderCode::Fixed& one : code->fixed)
                to_fill->values[one.place] = one.value;
            for (const ShaderCode::Loop& one : code->loops)
                shared.loops[one.place] = one.value;
        }
        std::ranges::fill(shared.flat, spot->index), std::ranges::fill(shared.samplers, spot->sampler);
        m_device.SetRenderTarget(*to->texture);
        m_device.SetViewport(0, 0, width, height);
        m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
        m_device.SetPipeline(*m_wound.pipeline);
        m_device.SetConstants(Rhi::ConstantBlock::Vertex, corner_values.values.data(), sizeof(corner_values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Pixel, values.values.data(), sizeof(values.values));
        m_device.SetConstants(Rhi::ConstantBlock::Shared, &shared, sizeof(shared));
        m_device.SetVertexBuffer(0, *m_spots, 0, size, sizeof(Corner));
        m_device.Draw(uint32_t(corners.size()));
        return true;
    }

    bool SceneRenderer::Draw(const View& given, uint32_t width, uint32_t height, const std::optional<Finish>& finish)
    {
        ScriptMachine& m = m_machine;
        if (!Fit(m_canvas, width, height))
            return false;
        if (!m_picture || m_picture->Width() != width || m_picture->Height() != height)
        {
            Rhi::TextureDesc desc;
            desc.width = width, desc.height = height, desc.render_target = true, desc.format = Rhi::Format::R8G8B8A8_UNORM, desc.name = "Picture of the scene";
            m_picture = m_device.CreateTexture(desc), m_between = m_device.CreateTexture(desc);
            if (!m_picture || !m_between)
                return m_error = "no memory for the picture", false;
        }
        m_count = {};
        View view = given;
        if (ScriptObject* const world = Steps::WorldInfo(m_state)) // 82698630: lfs f0,920(r7) / lfs f12,916(r7), of the WorldInfo
            view.now.time = Field<float>(m, *world, u"TimeSeconds"), view.now.real_time = Field<float>(m, *world, u"RealTimeSeconds");
        m_now_of_films = view.now;
        const auto painted = [&](ScriptObject& picture) -> Rhi::Texture* {
            const Loaded* const on = PictureOf(&picture);
            return on && on->painted ? on->texture.get() : nullptr;
        };
        for (const EngineState::Smeared& one : std::exchange(m_state.smeared, {}))
            if (!Smear(one))
                return false;
        for (const EngineState::Wounded& one : std::exchange(m_state.wounded, {}))
            if (!Wound(one))
                return false;
        // 826985C0, 823F10E0: what lies under the films comes first, and then the films leave it there
        ScriptObject* const under = m_state.drawn_before_interface.empty() ? nullptr : m.World().Find(u"RenderTargets.UITexture");
        if (Rhi::Texture* const to = under ? painted(*m.Use(under)) : nullptr; to && WholeScreen())
        {
            constexpr float kNothing[4] = {};
            const Rhi::ScopedMarker marker(m_device, "Under the interface");
            m_device.ClearTexture(*to, kNothing);
            for (ScriptObject* const cloud : m_state.drawn_before_interface)
                if (Is(m, *cloud, u"SHGame.CloudComponent"))
                    if (const auto one = PaintOf(m, *cloud, { float(to->Width()), float(to->Height()) }, { float(width), float(height) }))
                        PaintOn(*to, *one->paint, { one->left, one->top, one->width, one->height });
        }
        m_films->OnPictures(painted, under);
        m_falling.Begin();
        const Seeing from = Scene::Look(view, float(height) / float(width));
        Look();
        if (!Captures(view, from) || !Scene_(view, from, { true, true, true, true }))
            return false;
        Finish last = finish ? *finish : FinishOf(m, [this](const std::string& what) { Trouble(what); });
        if (!m_wanted.depth_of_field) // as the original does where a level has none (823D6260)
            last.soft.near_most = last.soft.far_most = 0;
        if (!m_wanted.bloom)
            last.soft.bloom_scale = 0;
        if (!LayOver(last.over_scene, view))
            return false;
        const Seen seen{ m_canvas.depth.get(), m_depth_range, view.eye, m_ahead };
        return DrawFinish(m_device, m_steps, *m_canvas.color, seen, *m_between, *m_picture, last, m_error);
    }

    bool SceneRenderer::Fit(Canvas& canvas, uint32_t width, uint32_t height)
    {
        if (canvas.color && canvas.color->Width() == width && canvas.color->Height() == height)
            return true;
        canvas = {};
        Rhi::TextureDesc desc;
        desc.width = width, desc.height = height, desc.render_target = true, desc.format = kColor, desc.name = "Scene";
        canvas.color = m_device.CreateTexture(desc);
        desc.render_target = false, desc.depth_stencil = true, desc.format = kDepth, desc.name = "Depth of the scene";
        canvas.depth = m_device.CreateTexture(desc);
        desc.name = "Depth to look at";
        canvas.depth_seen = m_device.CreateTexture(desc);
        return (canvas.color && canvas.depth && canvas.depth_seen) || (m_error = "no memory for the scene", false);
    }

    // 826B5A60 and 826B5C18, 826B2F30 and 826B3960
    bool SceneRenderer::Captures(const View& view, const Seeing& from)
    {
        ScriptMachine& m = m_machine;
        std::vector<ScriptObject*> all;
        for (const auto& [c, what] : m_there)
            if ((what == What::Mirror || what == What::Camera) && Field<bool>(m, *c, u"bAttached") && Field<bool>(m, *c, u"bEnabled"))
                all.push_back(c);
        const float now = all.empty() ? 0 : Field<float>(m, *Steps::WorldInfo(m_state), u"TimeSeconds");
        for (ScriptObject* const capture : all)
        {
            const Loaded* const to = PictureOf(Field<ScriptObject*>(m, *capture, u"TextureTarget"));
            float& last = m_captured[capture];
            if (!to || !to->painted || !IsDue(m, *capture, last, now, view.eye))
                continue;
            last = now;
            const Shown shown = ShownIn(m, *capture);
            if (shown.effects)
                Trouble(PlainText(capture->path) + ": effects on a picture that is in the scene");
            const bool mirror = WhatIs(*capture->type) == What::Mirror;
            const Seeing its = mirror ? InMirror(from, FlatOf(m, *capture)) : ThroughCamera(m, *capture);
            View other = view;
            other.eye = its.eye, other.farthest = Field<float>(m, *capture, u"MaxViewDistanceOverride");
            const Rhi::ScopedMarker marker(m_device, mirror ? "Mirror" : "Camera in the level");
            std::swap(m_canvas, m_other);
            const bool good = Fit(m_canvas, to->texture->Width(), to->texture->Height()) && Scene_(other, its, { shown.lights, shown.shadows, shown.fog, false });
            std::swap(m_canvas, m_other);
            ScreenStep* const step = good ? m_steps.Of("FGammaCorrectionVertexShader", "FGammaCorrectionPixelShader", m_error) : nullptr;
            if (!step)
                return false;
            Constants corners, values; // 8283AC78
            const float gamma = to->gamma ? 1 / Finish{}.gamma : 1;
            const Color as_it_is{ 1, 1, 1, 1 }, nothing{};
            values.Put(step->pixels->Find("InverseGamma"), &gamma, sizeof(gamma));
            values.Put(step->pixels->Find("ColorScale"), &as_it_is, sizeof(as_it_is)), values.Put(step->pixels->Find("OverlayColor"), &nothing, sizeof(nothing));
            m_steps.Draw(*step, { { "SceneColorTexture", m_other.color.get() } }, *to->texture, corners, values, false);
        }
        for (const auto& [c, what] : m_there)
            if (what == What::Above && Field<bool>(m, *c, u"bAttached") && Field<bool>(m, *c, u"bEnabled") && !HowFar(view, *c))
                return false;
        m_count = {};
        return true;
    }

    // 826B98E8 and 8283B608: a picture of how far everything is from a camera, such as the one that looks down with the rain
    bool SceneRenderer::HowFar(const View& view, ScriptObject& capture)
    {
        ScriptMachine& m = m_machine;
        const Loaded* const to = PictureOf(Field<ScriptObject*>(m, capture, u"TextureTarget"));
        const auto [known, is_new] = m_captured.try_emplace(&capture, 0.0f);
        const float taken = Field<float>(m, capture, u"LastUpdateTime"); // when its look was last handed on, which makes one picture
        if (!to || !to->painted || (!is_new && known->second == taken))
            return true;
        known->second = taken;
        const Seeing its = ThroughCamera(m, capture);
        View other = view;
        other.eye = its.eye, other.farthest = 0;
        const Rhi::ScopedMarker marker(m_device, "How far things are");
        std::swap(m_canvas, m_other);
        const bool good = Fit(m_canvas, to->texture->Width(), to->texture->Height()) && Scene_(other, its, { false, false, false, false });
        std::swap(m_canvas, m_other);
        ScreenStep* const step = good ? m_steps.Of("FGammaCorrectionVertexShader", "SceneCaptureDepthActorPixelShader", m_error) : nullptr;
        if (!step)
            return false;
        Constants corners, values;
        values.values[kPixelDepthRange] = m_depth_range;
        m_steps.Draw(*step, { { "SceneColorTexture", m_other.color.get() }, { "SceneDepthTexture", m_other.depth.get() } }, *to->texture, corners, values, false);
        return true;
    }

    bool SceneRenderer::Scene_(const View& view, const Seeing& from, const Shown& shown)
    {
        ScriptMachine& m = m_machine;
        const uint32_t width = m_canvas.color->Width(), height = m_canvas.color->Height();
        m_color_is_seen = m_depth_is_seen = false;
        m_seeing = from, m_shown = shown, m_showing.clear();
        m_left = nullptr;
        const float flat = 1 - from.lens.m[2][2];
        m_depth_range = { from.lens.m[2][3], flat / -from.lens.m[3][2], -from.lens.m[3][2], flat };
        const Matrix view_projection = from.axes * from.lens;
        m_from_eye = from.FromWorld(), m_back = view_projection.Inverse() * Matrix::FromRotationAndOrigin({}, view.eye);
        for (const auto& [to, axis] : { std::pair(&m_ahead, 2), std::pair(&m_right, 0), std::pair(&m_up, 1) })
            *to = { from.axes.m[0][axis], from.axes.m[1][axis], from.axes.m[2][axis] };
        m_flocks_used = m_patterns_used = 0, m_mesh_particles.clear();
        m_fog = shown.fog ? FogOf(m, view.eye) : Fog{};
        std::deque<FallingLight> falling;
        std::vector<Piece> solid, clear;
        std::vector<ScriptObject*> flares;
        const bool main = shown.effects; // the picture of the player, and not one that is in the scene
        const auto look = [&](ScriptObject& c, What what) {
            if (what == What::LevelEffects)
            {
                const ScriptArray& all = Field<ScriptArray>(m, c, u"GlobalParameterValues");
                for (int32_t i = 0; i < all.count && i < 3; i++)
                    m_of_level[size_t(i)] = InList(m, c, u"GlobalParameterValues", all, i).Get<Color>(u"Data");
            }
            if (what == What::Particles)
            {
                if (IsSeen(c) && IsInView(c, view))
                    Remember(c), Particles_(c, view, falling, solid, clear);
                return;
            }
            if (what == What::Flare)
            {
                if (m_wanted.lens_flares && IsSeen(c) && IsInView(c, view))
                    Remember(c), flares.push_back(&c), Flare_(c, view, view_projection, clear);
                return;
            }
            if (what == What::Copies)
            {
                if (IsSeen(c) && IsInView(c, view))
                    Remember(c), Copies_(c, view, falling, solid, clear);
                return;
            }
            if (what == What::Ground)
            {
                const Land* const land = IsSeen(c) ? LandOf(c) : nullptr;
                if (!land)
                    return;
                m_count.components++;
                if (IsInView(c, view))
                    Remember(c);
                const GroundPart& part = m_state.ground_parts.at(&c);
                const Lit& light = LightOf(c);
                Piece piece{ &c, &land->mesh, &light, &falling.emplace_back(m_falling.On(c, !light.levels.empty() && light.levels[0].light.kind != StoredLight::None)) };
                piece.material = &m_materials.OfGround(*m.Use(Field<ScriptObject*>(m, c, u"Outer")), *part.ground, land->drawn.covered), piece.land = land;
                solid.push_back(piece);
                return;
            }
            if (what == What::Walls) // 8261EF60
            {
                const Built* const built = IsSeen(c) ? BuiltOf(c) : nullptr;
                if (!built)
                    return;
                m_count.components++;
                if (IsInView(c, view))
                    Remember(c);
                const Vector& middle = Inside(m, c, u"Bounds").Get<Vector>(u"Origin");
                const float distance = std::hypot(middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z);
                const std::vector<DrawnPart>& parts = built->mesh.levels[0].data.parts;
                for (size_t i = 0; i < parts.size(); i++)
                {
                    if (parts[i].triangles == 0)
                        continue;
                    const Lit& light = built->lights[i];
                    const FallingLight& falls = falling.emplace_back(m_falling.On(c, light.levels[0].light.kind != StoredLight::None));
                    const Material& material = m_materials.Of(parts[i].material);
                    for (const bool behind : { true, false })
                        if (!behind || (material.two_sided && material.apart))
                            (material.blend <= Material::Masked ? solid : clear).push_back({ &c, &built->mesh, &light, &falls, i, &material, distance, behind });
                }
                return;
            }
            if (what == What::Water) // 828FAD28
            {
                if (main && m_waiting && !m_ripples.Draw(c, m_waiting->Take(c), m_error))
                    Trouble(m_error);
                const Sea* const sea = IsSeen(c) ? SeaOf(c) : nullptr;
                if (!sea)
                    return;
                m_count.components++;
                if (IsInView(c, view))
                    Remember(c);
                const Lit& light = LightOf(c);
                const Vector& middle = Inside(m, c, u"Bounds").Get<Vector>(u"Origin");
                const float distance = std::hypot(middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z);
                const Material& material = m_materials.Of(m.Use(Field<ScriptObject*>(m, c, u"FluidMaterial")));
                const FallingLight& falls = falling.emplace_back(m_falling.On(c, !light.levels.empty() && light.levels[0].light.kind != StoredLight::None));
                for (const bool behind : { true, false })
                {
                    if (behind && !(material.two_sided && material.apart))
                        continue;
                    for (const bool waves : { false, true })
                    {
                        if (waves && !sea->drawn.waves)
                            continue;
                        Piece piece{ &c, &sea->mesh, &light, &falls, 0, &material, distance, behind };
                        piece.sea = sea, piece.waves = waves, piece.later = Field<int32_t>(m, c, u"TranslucencySortPriority");
                        (material.blend <= Material::Masked ? solid : clear).push_back(piece);
                    }
                }
                return;
            }
            const bool with_bones = what == What::Skin;
            if ((!with_bones && what != What::Mesh) || (with_bones && Field<int32_t>(m, c, u"bHideSkin")) || !IsSeen(c))
                return;
            ScriptObject* const object = m.Use(Field<ScriptObject*>(m, c, with_bones ? u"SkeletalMesh" : u"StaticMesh"));
            const Mesh* const mesh = object ? MeshOf(*object, with_bones) : nullptr;
            if (!mesh || mesh->levels.empty())
                return;
            m_count.components++;
            if (IsInView(c, view))
                Remember(c);
            const Lit& light = with_bones ? m_unlit : LightOf(c);
            const FallingLight& falls = falling.emplace_back(m_falling.On(c, !light.levels.empty() && light.levels[0].light.kind != StoredLight::None));
            const ScriptArray& own = Field<ScriptArray>(m, c, u"Materials");
            const std::vector<DrawnPart>& parts = mesh->levels[0].data.parts;
            const Vector& middle = Inside(m, c, u"Bounds").Get<Vector>(u"Origin");
            const float distance = std::hypot(middle.x - view.eye.x, middle.y - view.eye.y, middle.z - view.eye.z);
            for (size_t i = 0; i < parts.size(); i++)
            {
                if (parts[i].triangles == 0)
                    continue;
                ScriptObject* worn = parts[i].number >= 0 && parts[i].number < own.count ? m.Use(static_cast<ScriptObject**>(static_cast<void*>(own.data))[parts[i].number]) : nullptr;
                const Material& material = m_materials.Of(worn ? worn : parts[i].material);
                for (const bool behind : { true, false })
                {
                    if (!behind || (material.two_sided && material.apart))
                    {
                        Piece piece{ &c, mesh, &light, &falls, i, &material, distance, behind };
                        piece.later = Field<int32_t>(m, c, u"TranslucencySortPriority");
                        (material.blend <= Material::Masked ? solid : clear).push_back(piece);
                    }
                }
            }
        };
        for (const auto& [c, what] : m_there) // this can bring new objects, which wait for the next picture
            look(*c, what);
        std::ranges::stable_sort(clear, [](const Piece& a, const Piece& b) { return a.in_front != b.in_front ? b.in_front : a.later != b.later ? a.later < b.later : a.distance > b.distance; });

        m_device.PushMarker("Scene");
        const float black[4] = {};
        m_device.ClearTexture(*m_canvas.color, black);
        m_device.ClearDepth(*m_canvas.depth, 0, 0); // as in the original, what is nearer has more depth
        const auto draw = [&](const std::vector<Piece>& list) {
            m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
            m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
            m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
            for (const Piece& piece : list)
                m_count.left_out += !Piece_(piece, {}, view, view_projection);
        };
        // Marks that cover what is under them go with the meshes, as the original draws them; the others wait for the lights.
        std::vector<Piece> marks = Marks(falling);
        const auto covering = std::ranges::stable_partition(marks, [](const Piece& piece) { return piece.material->blend > Material::Masked; });
        draw(solid);
        m_device.PushMarker("Marks");
        draw({ covering.begin(), covering.end() });
        m_device.PopMarker();
        marks.erase(covering.begin(), covering.end());
        if (main && !flares.empty()) // 82839EB0
        {
            const Rhi::ScopedMarker marker(m_device, "How much of each lamp is uncovered");
            const Matrix onto_screen = Matrix::FromRotationAndOrigin({}, { -view.eye.x, -view.eye.y, -view.eye.z }) * view_projection;
            for (ScriptObject* const flare : flares)
            {
                if (const FlareBox box = BoxOfFlare(m, *flare); !box.Holds(view.eye) && !m_boxes.Count(*flare, box, onto_screen, kColor, kDepth, m_error))
                    return m_device.PopMarker(), false;
            }
        }
        // 82840158, 8281DBF0: first the lights that shadows darken, then these shadows, then the lights that shine into them
        const std::vector<Lamp> lamps = shown.lights ? Lamps(solid, view) : std::vector<Lamp>{};
        for (const bool before : { true, false })
        {
            if (!shown.lights)
                break;
            if (!before && shown.shadows && !DrawShadows(Shadows(solid, view), view, view_projection))
                return m_device.PopMarker(), false;
            m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
            m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
            m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
            const Rhi::ScopedMarker marker(m_device, before ? "Lights that shadows darken" : "Lights");
            for (const Piece& piece : solid)
            {
                if (Unlit(m, *piece.material))
                    continue;
                if (piece.falls->waves && piece.falls->waves_before == before)
                    m_count.left_out += !Piece_(piece, { &*piece.falls->waves, nullptr }, view, view_projection);
                for (const ShiningLight& one : piece.falls->more)
                {
                    if (one.before == before && std::ranges::none_of(lamps, [&](const Lamp& lamp) { return lamp.light.of == one.of; }))
                        m_count.left_out += !Piece_(piece, { nullptr, &one }, view, view_projection);
                }
            }
            for (const Lamp& lamp : lamps)
            {
                if (lamp.light.before == before && !DrawLamp(lamp, view, view_projection))
                    return m_device.PopMarker(), false;
            }
        }
        m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
        m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
        m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
        m_device.PushMarker("Marks you can see through");
        draw(marks);
        m_device.PopMarker();
        if (!DrawFog() || (m_shown.effects && !DrawDarkening(clear, view, view_projection)))
            return m_device.PopMarker(), false;
        m_device.SetRenderTarget(*m_canvas.color, m_canvas.depth.get());
        m_device.SetViewport(0, 0, float(width), float(height), 1, 0);
        m_device.SetScissor(0, 0, int32_t(width), int32_t(height));
        m_hazes = 0;
        for (const Piece& piece : clear) // 82861670: each with its lights before the next one
        {
            if (piece.material->of_haze)
            {
                if (!DrawHaze(piece, view, view_projection))
                    return m_device.PopMarker(), false;
                continue;
            }
            m_count.left_out += !Piece_(piece, {}, view, view_projection);
            if (!shown.lights || !piece.falls || Unlit(m, *piece.material))
                continue;
            if (piece.falls->waves)
                m_count.left_out += !Piece_(piece, { &*piece.falls->waves }, view, view_projection);
            for (const ShiningLight& one : piece.falls->more)
                m_count.left_out += !Piece_(piece, { nullptr, &one }, view, view_projection);
        }
        const bool all = !shown.lights || !shown.shadows || DrawShafts(view, view_projection);
        m_device.PopMarker();
        return all;
    }
}
