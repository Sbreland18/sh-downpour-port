#include "scene_renderer.h"

#include "engine.h"
#include "poses.h"
#include "sequences.h"
#include "value_lines.h"

#include <algorithm>
#include <cfloat>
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

        constexpr float kNear = 10, kLess = 0.999f; // 1 - the original's Z_PRECISION
        // How the shaders get the distance back from the depth. The original keeps 1 - the depth and tells them other numbers, for the same distance.
        constexpr Color kDepthRange{ 1, -1 / kNear, -kNear * kLess, 1 - kLess };

        // From the world to the eye, and to the screen: without z of the far end
        std::pair<Matrix, Matrix> Look(const View& view, float width, float height)
        {
            Matrix back;
            back.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { -view.eye.x, -view.eye.y, -view.eye.z, 1 } } };
            const Matrix turn = Matrix::FromRotationAndOrigin(view.turn, {}).Transposed();
            Matrix axes;
            axes.m = { { { 0, 0, 1, 0 }, { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 1 } } };
            const float slope = std::tan(view.width_angle * std::numbers::pi_v<float> / 360);
            Matrix lens;
            lens.m = { { { 1 / slope, 0, 0, 0 }, { 0, width / height / slope, 0, 0 }, { 0, 0, kLess, 1 }, { 0, 0, -kNear * kLess, 0 } } };
            const Matrix from_eye = back * turn * axes;
            return { from_eye, from_eye * lens };
        }

        bool Unlit(ScriptMachine& m, const Material& material)
        {
            constexpr uint8_t kUnlit = 2; // MLM_Unlit
            return material.base && Field<uint8_t>(m, *material.base, u"LightingModel") == kUnlit;
        }

        Rhi::AddressMode Repeat(uint8_t way) { return way == 1 ? Rhi::AddressMode::Clamp : way == 2 ? Rhi::AddressMode::Mirror : Rhi::AddressMode::Wrap; }
    }

    SceneRenderer::SceneRenderer(Rhi::Device& device, ScriptMachine& m, const EngineState& state, ReadOutside outside, ShaderCache general, std::function<void(const std::string&)> trouble)
        : m_device(device), m_machine(m), m_outside(std::move(outside)), m_trouble(std::move(trouble)), m_materials(m), m_shaders(device), m_state(state), m_falling(m, state), m_steps(device, std::move(general))
    {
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
        const float ones[4] = { 1, 1, 1, 1 }, nothing[4] = {};
        m_ones = Make(ones, sizeof(ones), 0, Rhi::Format::R32G32B32A32_FLOAT, "Ones");
        m_nothing = Make(nothing, sizeof(nothing), 0, Rhi::Format::R32G32B32A32_FLOAT, "Nothing");
    }
    SceneRenderer::~SceneRenderer() = default;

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

    const SceneRenderer::Mesh* SceneRenderer::MeshOf(ScriptObject& object, bool with_bones)
    {
        const auto [it, is_new] = m_meshes.try_emplace(&object);
        if (!is_new)
            return it->second.get();
        try
        {
            DrawnMesh read = with_bones ? ReadDrawnSkin(m_machine, object) : ReadDrawnMesh(m_machine, object);
            auto mesh = std::make_unique<Mesh>();
            mesh->light_set = read.light_set, mesh->to_bones = std::move(read.to_bones);
            for (DrawnLevel& data : read.levels)
            {
                Level& level = mesh->levels.emplace_back();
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
            it->second = std::move(mesh);
        }
        catch (const FormatError& e)
        {
            Trouble(PlainText(object.path) + ": " + e.what());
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
            light.levels = ReadComponentLevels(m_machine, component);
        }
        catch (const FormatError& e)
        {
            Trouble(PlainText(component.path) + ": " + e.what());
        }
        for (ComponentLevel& level : light.levels)
        {
            const auto& both = level.light.with_direction;
            light.first.push_back(both.empty() ? Stream{} : Make(both.data(), both.size() * 8, 8, Rhi::Format::R8G8B8A8_UNORM, "Light on corners"));
            light.colors.push_back(level.colors.empty() ? Stream{} : Make(level.colors.data(), level.colors.size() * 4, 4, Rhi::Format::R8G8B8A8_UNORM, "Colors"));
        }
        return light;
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

    bool SceneRenderer::IsSeen(ScriptObject& c)
    {
        ScriptMachine& m = m_machine;
        if (!Field<bool>(m, c, u"bAttached") || Field<bool>(m, c, u"HiddenGame"))
            return false;
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, c, u"Owner"));
        return !owner || !Field<bool>(m, *owner, u"bHidden") || Field<bool>(m, c, u"bIgnoreOwnerHidden");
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
            else if (known && Is(m_machine, *picture, u"Engine.TextureRenderTarget2D")) // painted while the game runs, which nothing here does yet: how it begins
            {
                const Color begins = Field<Color>(m_machine, *picture, u"ClearColor");
                PictureData& one = faces.emplace_back();
                one.kind = PictureData::Rgba, one.width = one.height = 1;
                for (const float part : begins)
                    one.bytes.push_back(uint8_t(std::clamp(part, 0.0f, 1.0f) * 255 + 0.5f));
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

    bool SceneRenderer::Piece_(const Piece& piece, const Added& added, const View& view, const Matrix& view_projection)
    {
        ScriptMachine& m = m_machine;
        const Material& material = *piece.material;
        const Level& level = piece.mesh->levels[0];
        const DrawnPart& part = level.data.parts[piece.part];
        const StoredLight* const light = !piece.light->levels.empty() && !(piece.mark && Unlit(m, material)) ? &piece.light->levels[0].light : nullptr;
        const StoredLight::Kind kind = light ? light->kind : StoredLight::None;
        const std::string policy = kind == StoredLight::Pictures ? "FDirectionalLightMapTexturePolicy" : kind == StoredLight::OnCorners ? "FDirectionalVertexLightMapPolicy" : "FNoLightMapPolicy";
        std::string corner_kind = "TBasePassVertexShader" + policy + "FNoDensityPolicy", pixel_kind = "TBasePassPixelShader" + policy + "NoSkyLight";
        const char* const shape = piece.mark ? "FLocalDecalVertexFactory" : piece.mesh->to_bones.empty() ? "FLocalVertexFactory" : "FGPUSkinVertexFactory";
        const FallingLight* const falls = kind == StoredLight::None && !added && !Unlit(m, material) ? piece.falls : nullptr;
        if (added)
        {
            const std::string its = std::string(added.waves ? "FSphericalHarmonicLightPolicy" : added.light->Policy()) + "FNoStaticShadowingPolicy";
            corner_kind = "TLightVertexShader" + its, pixel_kind = "TLightPixelShader" + its;
        }
        else if (falls && (falls->directional || falls->sky))
        {
            const std::string its = falls->directional ? "FDirectionalLightLightMapPolicy" : "FNoLightMapPolicy";
            corner_kind = "TBasePassVertexShader" + its + "FNoDensityPolicy", pixel_kind = "TBasePassPixelShader" + its + (falls->sky ? "SkyLight" : "NoSkyLight");
        }
        const Material::Found corners = material.Find(corner_kind, shape);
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
        std::vector<const Stream*> streams;
        std::vector<Rhi::VertexElement> elements;
        uint32_t formats = 0;
        for (const ShaderPair::Input& input : pair.inputs)
        {
            const Stream* from = &m_nothing;
            uint32_t offset = 0;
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
            streams.push_back(from);
        }
        const bool turned = Field<float>(m, *piece.component, u"LocalToWorldDeterminant") < 0;
        const Kind how{ &pair, formats * 2 + material.through, uint8_t(material.blend), uint8_t(material.two_sided && !material.apart ? 0 : turned != piece.behind ? 2 : 1), bool(added) };
        std::unique_ptr<Rhi::Pipeline>& pipeline = m_pipelines[how];
        if (!pipeline)
        {
            Rhi::PipelineDesc desc;
            desc.vertex_shader = &pair.corners, desc.pixel_shader = &pair.pixels, desc.elements = elements;
            desc.color_format = kColor, desc.depth_format = kDepth;
            desc.cull = how.cull == 0 ? Rhi::CullMode::None : how.cull == 1 ? Rhi::CullMode::Front : Rhi::CullMode::Back; // the outside of a triangle is where its corners go the other way round
            desc.depth_test = !material.through, desc.depth_func = Rhi::CompareFunc::LessEqual, desc.depth_write = material.blend <= Material::Masked && !added;
            const auto blend = [&](Rhi::BlendFactor src, Rhi::BlendFactor dst) { desc.blend = true, desc.src = src, desc.dst = dst, desc.src_alpha = Rhi::BlendFactor::Zero, desc.dst_alpha = Rhi::BlendFactor::One; };
            using enum Rhi::BlendFactor;
            if (added)
                blend(One, One);
            else switch (material.blend)
            {
            case Material::Solid:
            case Material::Masked: break;
            case Material::Additive: blend(One, One); break;
            case Material::Modulate: blend(DestColor, Zero); break;
            case Material::AlphaComposite: blend(One, InvSrcAlpha), desc.src_alpha = One, desc.dst_alpha = InvSrcAlpha; break;
            default: blend(SrcAlpha, InvSrcAlpha); break;
            }
            pipeline = m_device.CreatePipeline(desc);
            if (!pipeline)
            {
                Trouble(corner_kind + ": no pipeline");
                return false;
            }
        }

        const Matrix& world = Field<Matrix>(m, *piece.component, u"LocalToWorld");
        Matrix inverse = world.Inverse();
        if (!piece.mesh->to_bones.empty())
            inverse.m[0][3] = turned ? -1.0f : 1.0f; // 823F1E70
        Constants corner_values, pixel_values;
        const auto fixed = [](Constants& to, const ShaderCode& code) {
            for (const ShaderCode::Fixed& one : code.fixed)
                to.values[one.place] = one.value;
        };
        Matrix on_screen = view_projection;
        for (auto& row : on_screen.m)
            row[2] += piece.nearer * row[3];
        std::memcpy(&corner_values.values[kCornerViewProjection], &on_screen, sizeof(Matrix));
        corner_values.values[kCornerEye] = { view.eye.x, view.eye.y, view.eye.z, 1 };
        fixed(corner_values, pair.corner_code);
        const float eye[4] = { view.eye.x, view.eye.y, view.eye.z, 1 };
        const float sign[4] = { turned ? -1.0f : 1.0f, 0, 0, 0 };
        const CompiledShader& c = *corners.shader;
        corner_values.Put(c.FindForShape("LocalToWorld"), &world, sizeof(world));
        corner_values.Put(c.FindForShape("WorldToLocal"), &inverse, sizeof(inverse));
        corner_values.Put(c.FindForShape("LocalToWorldRotDeterminantFlip"), sign, sizeof(sign));
        if (!piece.mesh->to_bones.empty())
            PutBones(piece, c, corner_values);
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
            const auto [name, value] = shines.Where();
            corner_values.Put(c.Find(name), &value, sizeof(value));
            const Color way{ -shines.axis.x, -shines.axis.y, -shines.axis.z, 1 }; // 82483230
            corner_values.Put(c.Find("LightDirectionAndbDirectional"), &way, sizeof(way));
        }
        const float far_away[4] = { FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX };
        corner_values.Put(c.Find("FogExtinctionDistance"), far_away, sizeof(far_away)); // no fog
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
        const Members bounds = Inside(m, *piece.component, u"Bounds");
        const Vector& origin = bounds.Get<Vector>(u"Origin");
        const float around[4] = { origin.x, origin.y, origin.z, bounds.Get<float>(u"SphereRadius") };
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
        m_materials.Fill(corners, material, view.now, corner_values.values);

        pixel_values.values[kPixelColorScale] = { 1, 1, 1, 1 };
        pixel_values.values[kPixelScreenPlace] = { 0.5f, -0.5f, 0.5f, 0.5f };
        pixel_values.values[kPixelDepthRange] = kDepthRange;
        fixed(pixel_values, pair.pixel_code);
        const CompiledShader& p = *pixels.shader;
        const auto number = [&](const char* name, float value) { pixel_values.Put(p.Find(name), &value, sizeof(value)); };
        pixel_values.Put(p.Find("WorldToLocalMatrix"), &inverse, sizeof(inverse));
        pixel_values.Put(p.Find("WorldToViewMatrix"), &m_from_eye, sizeof(m_from_eye));
        pixel_values.Put(p.Find("InvViewProjectionMatrix"), &m_back, sizeof(m_back));
        number("TwoSidedSign", piece.behind ? -1.0f : 1.0f);
        number("DecalFarPlaneDistance", piece.mark ? piece.mark->far_side : 65536);
        number("OcclusionPercentage", 1);
        number("DeviceAspectRatio", float(m_color->Height()) / float(m_color->Width()));
        number("MatInverseGamma", 1);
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
        const float size[4] = { float(m_color->Width()), float(m_color->Height()), float(m_color->Width()), float(m_color->Height()) }, no_light[4] = { 0, 0, 0, 1 };
        pixel_values.Put(p.Find("BackBufferResolution"), size, sizeof(size));
        pixel_values.Put(p.Find("AmbientColorAndSkyFactor"), no_light, sizeof(no_light));
        pixel_values.Put(p.Find("ViewProjectionMatrix"), &view_projection, sizeof(view_projection));
        m_materials.Fill(pixels, material, view.now, pixel_values.values);

        Shared shared;
        for (uint32_t i = 0; i < 16; i++)
            shared.flat[i] = m_white.index, shared.cube[i] = m_white_cube.index, shared.samplers[i] = m_white.sampler;
        const auto put = [&](uint32_t place, ScriptObject* picture) {
            const Loaded* const one = PictureOf(picture);
            if (place < 16 && one)
                (one->cube ? shared.cube : shared.flat)[place] = one->index, shared.samplers[place] = one->sampler;
        };
        for (const MaterialPlace& one : p.textures)
            put(one.place.extra, size_t(one.value) < pixels.list->pixel_textures.size() ? m_materials.PictureOf(pixels.list->pixel_textures[size_t(one.value)], material) : nullptr);
        for (const MaterialPlace& one : p.cubes)
            put(one.place.extra, size_t(one.value) < pixels.list->pixel_cubes.size() ? m_materials.PictureOf(pixels.list->pixel_cubes[size_t(one.value)], material) : nullptr);
        if (const ShaderPlace* const place = p.Find("LightMapTextures"); place && light)
        {
            for (uint32_t i = 0; i < place->count && i < 2; i++)
                put(place->extra + i, light->pictures[i]);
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
            m_device.SetVertexBuffer(i, *streams[i]->buffer, 0, streams[i]->buffer->Size(), streams[i]->stride);
        m_device.SetIndexBuffer(*level.order, part.first * 2, part.triangles * 6, false);
        m_device.DrawIndexed(part.triangles * 3);
        m_count.parts++, m_count.triangles += part.triangles;
        return true;
    }

    bool SceneRenderer::DrawFog(const Fog& fog, const View& view)
    {
        if (fog.Count() == 0)
            return true;
        ScreenStep* const step = m_steps.Of(fog.CornerKind(), fog.PixelKind(), m_error, kColor, ScreenSteps::Mix::WeighedByAlpha);
        if (!step)
            return false;
        const float slope = std::tan(view.width_angle * std::numbers::pi_v<float> / 360), upwards = slope * float(m_color->Height()) / float(m_color->Width());
        const Matrix axes = Matrix::FromRotationAndOrigin(view.turn, {});
        const auto way = [&](size_t axis, float length) { return Color{ axes.m[axis][0] * length, axes.m[axis][1] * length, axes.m[axis][2] * length, 0 }; };
        Constants corners, values;
        values.values[kPixelDepthRange] = kDepthRange;
        fog.Fill(*step->corners, corners, *step->pixels, values, { way(1, slope), way(2, upwards), way(0, 1) });
        m_device.PushMarker("Fog");
        m_steps.Draw(*step, { { "SceneDepthTexture", m_depth.get() } }, *m_color, corners, values, false);
        m_device.PopMarker();
        return true;
    }

    bool SceneRenderer::Draw(const View& view, uint32_t width, uint32_t height, const std::optional<Finish>& finish)
    {
        ScriptMachine& m = m_machine;
        if (!m_color || m_color->Width() != width || m_color->Height() != height)
        {
            Rhi::TextureDesc desc;
            desc.width = width, desc.height = height, desc.render_target = true, desc.format = kColor, desc.name = "Scene";
            m_color = m_device.CreateTexture(desc);
            desc.format = Rhi::Format::R8G8B8A8_UNORM, desc.name = "Picture of the scene";
            m_picture = m_device.CreateTexture(desc), m_between = m_device.CreateTexture(desc);
            desc.render_target = false, desc.depth_stencil = true, desc.format = kDepth, desc.name = "Depth of the scene";
            m_depth = m_device.CreateTexture(desc);
            if (!m_color || !m_picture || !m_between || !m_depth)
                return m_error = "no memory for the picture", false;
        }
        m_count = {};
        const auto [from_eye, view_projection] = Look(view, float(width), float(height));
        m_from_eye = from_eye, m_back = view_projection.Inverse();
        m_falling.Begin();
        std::deque<FallingLight> falling;
        std::vector<Piece> solid, clear;
        const auto look = [&](ScriptObject& c) {
            if (Is(m, c, u"SHGame.SHSpecialEffects"))
            {
                const ScriptArray& all = Field<ScriptArray>(m, c, u"GlobalParameterValues");
                for (int32_t i = 0; i < all.count && i < 3; i++)
                    m_of_level[size_t(i)] = InList(m, c, u"GlobalParameterValues", all, i).Get<Color>(u"Data");
            }
            const bool with_bones = Is(m, c, u"Engine.SkeletalMeshComponent");
            if ((!with_bones && !Is(m, c, u"Engine.StaticMeshComponent")) || (with_bones && Field<int32_t>(m, c, u"bHideSkin")) || !IsSeen(c))
                return;
            ScriptObject* const object = m.Use(Field<ScriptObject*>(m, c, with_bones ? u"SkeletalMesh" : u"StaticMesh"));
            const Mesh* const mesh = object ? MeshOf(*object, with_bones) : nullptr;
            if (!mesh || mesh->levels.empty())
                return;
            m_count.components++;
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
                        (material.blend <= Material::Masked ? solid : clear).push_back({ &c, mesh, &light, &falls, i, &material, distance, behind });
                }
            }
        };
        std::vector<ScriptObject*> there;
        for (const std::deque<ScriptObject>* const all : { &m.World().Objects(), &m.World().Made() })
        {
            for (const ScriptObject& c : *all)
            {
                if (c.type && c.data)
                    there.push_back(const_cast<ScriptObject*>(&c));
            }
        }
        for (ScriptObject* const c : there) // this can bring new objects, which is why the list is made first
            look(*c);
        std::ranges::stable_sort(clear, std::greater{}, &Piece::distance);

        m_device.PushMarker("Scene");
        const float black[4] = {};
        m_device.ClearTexture(*m_color, black);
        m_device.ClearDepth(*m_depth, 1, 0);
        const auto draw = [&](const std::vector<Piece>& list) {
            m_device.SetRenderTarget(*m_color, m_depth.get());
            m_device.SetViewport(0, 0, float(width), float(height));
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
        m_device.PushMarker("Lights");
        for (const Piece& piece : solid)
        {
            if (Unlit(m, *piece.material))
                continue;
            if (piece.falls->waves)
                m_count.left_out += !Piece_(piece, { &*piece.falls->waves, nullptr }, view, view_projection);
            for (const ShiningLight& one : piece.falls->more)
                m_count.left_out += !Piece_(piece, { nullptr, &one }, view, view_projection);
        }
        m_device.PopMarker();
        m_device.PushMarker("Marks you can see through");
        draw(marks);
        m_device.PopMarker();
        if (!DrawFog(FogOf(m, view.eye), view))
            return m_device.PopMarker(), false;
        draw(clear);
        m_device.PopMarker();

        return DrawFinish(m_device, m_steps, *m_color, *m_between, *m_picture, finish ? *finish : FinishOf(m, [this](const std::string& what) { Trouble(what); }), m_error);
    }
}
