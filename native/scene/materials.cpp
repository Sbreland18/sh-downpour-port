#include "materials.h"

#include "file_reader.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <cmath>

namespace Native::Scene
{
    using Steps::Is;

    namespace
    {
        // An instance's own value with that name, or its parent's: Engine.MaterialInstance's arrays
        template <typename T>
        const T* Chosen(ScriptMachine& m, ScriptObject* instance, const KnownWord& list, ScriptName name, const auto& has_own)
        {
            for (int depth = 0; instance && depth < 100; depth++)
            {
                if (!has_own(instance->type))
                    return nullptr;
                const ScriptArray& all = Field<ScriptArray>(m, *instance, list);
                if (all.count > 0)
                {
                    const size_t size = ElementOf(m, *instance, list).element_size;
                    const Members first = InList(m, *instance, list, all, 0);
                    const ptrdiff_t name_at = reinterpret_cast<std::byte*>(&first.Get<ScriptName>(u"ParameterName")) - all.data;
                    for (size_t i = 0; i < size_t(all.count); i++)
                        if (*reinterpret_cast<const ScriptName*>(all.data + i * size + name_at) == name)
                            return &InList(m, *instance, list, all, int32_t(i)).template Get<T>(u"ParameterValue");
                }
                instance = m.Use(Field<ScriptObject*>(m, *instance, u"Parent"));
            }
            return nullptr;
        }

        // What a parameter is in the material itself: its step of the calculation stays in the packages
        template <typename T>
        const T* Usual(ScriptMachine& m, ScriptObject* worn, const char16_t* kind, const char16_t* value, ScriptName name)
        {
            for (int depth = 0; worn && worn->type && Is(m, *worn, u"Engine.MaterialInstance") && depth < 100; depth++)
                worn = m.Use(Field<ScriptObject*>(m, *worn, u"Parent"));
            if (!worn || !worn->type || !Is(m, *worn, u"Engine.Material"))
                return nullptr;
            const ScriptArray& all = Field<ScriptArray>(m, *worn, u"Expressions");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject* const one = m.Use(static_cast<ScriptObject**>(static_cast<void*>(all.data))[i]);
                if (one && one->type && Is(m, *one, kind) && Field<ScriptName>(m, *one, u"ParameterName") == name)
                    return &Field<T>(m, *one, value);
            }
            return nullptr;
        }
    }

    Material::Found Material::Find(std::string_view kind, std::string_view shape) const
    {
        for (size_t i = 0; i < shaders.size(); i++)
        {
            const MaterialShaders::Shaders* list = &shaders[i]->shaders;
            if (!shape.empty())
            {
                const auto it = shaders[i]->shapes.find(shape);
                if (it == shaders[i]->shapes.end())
                    continue;
                list = &it->second;
            }
            const auto one = list->find(kind);
            if (one == list->end())
                continue;
            if (const auto shader = caches[i]->shaders.find(one->second); shader != caches[i]->shaders.end() && !caches[i]->Code(one->second).empty())
                return { caches[i], shaders[i], &shader->second };
        }
        return {};
    }

    void Materials::ReadCaches()
    {
        const ScriptProgram& program = m_machine.Program();
        const size_t before = m_caches.size();
        for (; m_packages < program.PackageCount(); m_packages++)
        {
            const Package& package = program.PackageAt(m_packages);
            for (const PackageExport& one : package.Exports())
            {
                if (package.ClassName(one) == u"ShaderCache" && one.size > 12)
                    m_caches.push_back(ReadShaderCache(package, one));
            }
        }
        if (m_caches.size() != before)
            m_materials.clear(), m_grounds.clear();
    }

    bool Materials::Read(Material& material)
    {
        ScriptMachine& m = m_machine;
        ScriptObject* with_shaders = nullptr;
        for (ScriptObject* one = material.worn; one; one = m.Use(Field<ScriptObject*>(m, *one, u"Parent")))
        {
            if (Is(m, *one, u"Engine.Material"))
            {
                material.base = one;
                break;
            }
            if (!Is(m, *one, u"Engine.MaterialInstance"))
                break;
            if (!with_shaders && Field<bool>(m, *one, u"bHasStaticPermutationResource"))
                with_shaders = one;
            if (!Field<ScriptObject*>(m, *one, u"Parent")) // as those of an empty hand, whose mesh has no material
                material.base = with_shaders = m.World().Find(u"EngineMaterials.DefaultMaterial");
        }
        if (!material.base)
            return material.trouble = "no material behind it", false;
        const auto blend = Field<uint8_t>(m, *material.base, u"BlendMode");
        material.blend = Material::Blend(blend), material.two_sided = Field<bool>(m, *material.base, u"TwoSided");
        material.holes = Field<bool>(m, *material.base, u"bIsMasked") || Field<bool>(m, *material.base, u"bCastLitTranslucencyShadowAsMasked"); // 82428680, 824286A0
        // 82817AF8: only what light shines on
        const auto lit = Field<uint8_t>(m, *material.base, u"LightingModel");
        material.apart = Field<bool>(m, *material.base, u"TwoSidedSeparatePass") && lit != 1 && lit != 2;
        material.through = Field<bool>(m, *material.base, u"bDisableDepthTest");
        material.in_fog = Field<bool>(m, *material.base, u"bAllowFog") && !Field<bool>(m, *material.base, u"bUsedWithDecals"); // 824282D8
        material.bends = Field<bool>(m, *material.base, u"bUsesDistortion") && !Field<bool>(m, *material.base, u"bUseOneLayerDistortion"); // 82428640
        material.of_haze = Field<bool>(m, *material.base, u"bUsedWithFogVolumes"); // 82428358
        material.keeps_alpha = Field<bool>(m, *material.base, u"bOverwriteDestTargetAlpha");
        material.darkens = Field<bool>(m, *material.base, u"bUsesPartialPostProcess"); // 82428670
        material.covers = blend > Material::Masked && blend != Material::Soft && Field<bool>(m, *material.base, u"bUseOneLayerDistortion"); // 82428308
        if (!with_shaders)
            with_shaders = material.base;
        if (!with_shaders->stored || with_shaders->engine_data == 0)
            return material.trouble = "it is in no package", false;
        const Package& package = m.Program().PackageAt(with_shaders->stored.package);
        const std::span<const uint8_t> data = package.Data(package.Exports()[size_t(with_shaders->stored.object) - 1]);
        const bool instance = with_shaders != material.base;
        MaterialFile file = ReadMaterialFile(package, data, data.size() - with_shaders->engine_data, instance);
        for (const ObjectReference one : file.pictures)
            material.pictures.push_back(m.World().Refer(with_shaders->stored.package, one));
        MaterialChoices choices;
        if (file.choices)
            choices = *file.choices;
        else
            choices.material = file.identity;
        FindShaders(material, choices);
        if (material.shaders.empty())
            return material.trouble = "no package has shaders for it", false;
        return true;
    }

    void Materials::FindShaders(Material& material, const MaterialChoices& choices)
    {
        for (const ShaderCache& cache : m_caches)
        {
            for (const MaterialShaders& one : cache.materials)
            {
                if (SameChoices(one.choices, choices))
                    material.shaders.push_back(&one), material.caches.push_back(&cache);
            }
        }
    }

    const Material& Materials::OfGround(ScriptObject& ground, const Ground& its, uint64_t covered)
    {
        ReadCaches();
        const auto [it, is_new] = m_grounds.try_emplace({ &ground, covered });
        if (!is_new)
            return it->second;
        try
        {
            it->second.worn = &ground;
            ReadGround(it->second, its, covered);
        }
        catch (const FormatError& e)
        {
            it->second.trouble = e.what();
        }
        if (it->second.shaders.empty()) // 8291C410
            return it->second = Of(nullptr);
        return it->second;
    }

    // 8290DEB0: what follows the heights of an Engine.Terrain in its file. 8291BF98, 8291C410. It is never seen through and has no holes: its functions are all the simplest ones.
    void Materials::ReadGround(Material& material, const Ground& its, uint64_t covered)
    {
        ScriptMachine& m = m_machine;
        const ScriptObject& ground = *material.worn;
        if (!ground.stored || ground.engine_data == 0)
            throw FormatError("ground that is in no package");
        const Package& package = m.Program().PackageAt(ground.stored.package);
        const std::span<const uint8_t> data = package.Data(package.Exports()[size_t(ground.stored.object) - 1]);
        if (ground.engine_data > data.size())
            throw FormatError("ground whose file is shorter than what it has read");
        FileReader in(m, ground.stored.package, data, data.size() - ground.engine_data);
        in.SkipList(2), in.SkipList(1);
        for (uint32_t left = in.Count(4); left-- > 0;)
            in.SkipList(1);
        for (uint32_t left = in.Count(4); left-- > 0;)
            material.weights.push_back(in.Object());
        for (uint32_t left = in.Count(1); left-- > 0;)
        {
            const MaterialFile file = ReadMaterialFile(package, data, in.At(), false);
            in.Skip(file.end - in.At());
            in.Skip(4 + 4); // the ground, and how many bits count
            const uint64_t high = in.U32(), which = high << 32 | in.U32();
            in.SkipList(16), in.Skip(16);
            if (which != covered)
                continue;
            for (const ObjectReference one : file.pictures)
                material.pictures.push_back(m.World().Refer(ground.stored.package, one));
            MaterialChoices choices;
            choices.material = file.identity;
            FindShaders(material, choices);
            break;
        }
        for (const Ground::Layer& layer : its.layers)
            material.several.push_back(layer.material ? m.Use(Field<ScriptObject*>(m, *layer.material, u"Material")) : nullptr);
    }

    // 8291BBA0: what the first covering says that knows the name, also where that one is not
    template <typename T>
    const T* Materials::Given(const Material& material, const char16_t* list, const std::u16string& text) const
    {
        const ScriptName name = m_machine.World().Names().Split(text);
        const auto has_own = [this](const ObjectType* type) { return HasOwn(type); };
        if (material.several.empty())
            return Chosen<T>(m_machine, material.worn, list, name, has_own);
        for (ScriptObject* const one : material.several)
        {
            if (const T* const chosen = Chosen<T>(m_machine, one, list, name, has_own))
                return chosen;
            const std::u16string_view kind = list;
            const T* const usual = kind == u"VectorParameterValues" ? Usual<T>(m_machine, one, u"Engine.MaterialExpressionVectorParameter", u"DefaultValue", name)
                : kind == u"ScalarParameterValues" ? Usual<T>(m_machine, one, u"Engine.MaterialExpressionScalarParameter", u"DefaultValue", name)
                                                   : Usual<T>(m_machine, one, u"Engine.MaterialExpressionTextureSampleParameter", u"Texture", name);
            if (usual)
                return usual;
        }
        return nullptr;
    }

    bool Materials::HasOwn(const ObjectType* type) const
    {
        if (!type)
            return false;
        const auto [known, added] = m_instances.try_emplace(type, false);
        if (added)
        {
            const ScriptProgram& all = m_machine.Program();
            known->second = all.IsA(type->id, all.Find(u"Engine.MaterialInstanceConstant")) || all.IsA(type->id, all.Find(u"Engine.MaterialInstanceTimeVarying"));
        }
        return known->second;
    }

    const Material& Materials::Of(ScriptObject* worn)
    {
        ReadCaches();
        worn = m_machine.Use(worn);
        const auto [it, is_new] = m_materials.try_emplace(worn);
        Material& material = it->second;
        if (is_new)
        {
            material.worn = worn ? worn : m_machine.World().Find(u"EngineMaterials.DefaultMaterial");
            if (!material.worn)
                material.trouble = "the engine's default material is not there";
            else
                Read(material);
        }
        return material;
    }

    // The functions of FMaterialUniformExpression...: 82428C90, 82428D08, 82428E38, 82429058, 82429660, 82429808, 824299C8, 82429E80, 8242A108, 8242A418, 8242A618,
    // 8242A7D8, 8242ABA8, 8242AD10, 8242AE78, 8242B008, 8242B168
    Color Materials::Worth(const UniformExpression& e, const Material& material, const MaterialMoment& now) const
    {
        using E = UniformExpression;
        const auto part = [&](size_t i) { return Worth(e.parts[i], material, now); };
        const auto each = [](Color a, auto&& f) {
            for (float& x : a)
                x = f(x);
            return a;
        };
        const auto pairs = [](Color a, const Color& b, auto&& f) {
            for (size_t i = 0; i < a.size(); i++)
                a[i] = f(a[i], b[i]);
            return a;
        };
        Color result{ 0, 0, 0, 1 }; // what stands there before a step that gives one number
        switch (e.kind)
        {
        case E::Constant: return e.value;
        case E::ColorParameter:
            if (const auto given = std::ranges::find_if(now.given, [&](const auto& one) { return FoldedEqual{}(one.first, e.name); }); given != now.given.end())
                return given->second;
            if (const Color* const chosen = Given<Color>(material, u"VectorParameterValues", e.name))
                return *chosen;
            return e.value;
        case E::NumberParameter:
            if (const float* const chosen = Given<float>(material, u"ScalarParameterValues", e.name))
                return { *chosen, 0, 0, 0 };
            return { e.value[0], 0, 0, 0 };
        case E::Time: result[0] = now.time; break;
        case E::RealTime: result[0] = now.real_time; break;
        case E::Sine: result[0] = float(e.option ? std::cos(double(part(0)[0])) : std::sin(double(part(0)[0]))); break;
        case E::SquareRoot: result[0] = std::sqrt(part(0)[0]); break;
        case E::Folded:
        {
            const Color a = part(0), b = part(1);
            switch (e.option)
            {
            case 0: return pairs(a, b, [](float x, float y) { return x + y; });
            case 1: return pairs(a, b, [](float x, float y) { return x - y; });
            case 2: return pairs(a, b, [](float x, float y) { return x * y; });
            case 3: return pairs(a, b, [](float x, float y) { return x / (std::fabs(y) < 1e-5f ? y >= 0 ? 1e-5f : -1e-5f : y); });
            default: return each(a, [dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]](float) { return dot; });
            }
        }
        case E::Periodic:
        case E::Fraction: return each(part(0), [](float x) { return x - std::floor(x); });
        case E::Floor: return each(part(0), [](float x) { return std::floor(x); });
        case E::Ceiling: return each(part(0), [](float x) { return std::ceil(x); });
        case E::Absolute: return each(part(0), [](float x) { return std::fabs(x); });
        case E::Append:
        {
            const Color a = part(0), b = part(1);
            for (int32_t i = 0; i < 4; i++)
                result[size_t(i)] = i < e.option ? a[size_t(i)] : b[size_t(i - std::max(e.option, 0))];
            return result;
        }
        case E::Smaller: return pairs(part(0), part(1), [](float x, float y) { return x - y >= 0 ? y : x; });
        case E::Larger: return pairs(part(0), part(1), [](float x, float y) { return x - y >= 0 ? x : y; });
        case E::Remainder: return pairs(part(0), part(1), [](float x, float y) { return std::fmod(x, y); });
        case E::Clamp:
        {
            const Color value = part(0), least = part(1), most = part(2);
            for (size_t i = 0; i < 4; i++)
                result[i] = value[i] < least[i] ? least[i] : value[i] < most[i] ? value[i] : most[i];
            return result;
        }
        default: break;
        }
        return result;
    }

    ScriptObject* Materials::PictureOf(const UniformExpression& e, const Material& material) const // 82428AB8, 82429278
    {
        if (e.kind == UniformExpression::TextureParameter)
        {
            if (const std::u16string name = material.several.empty() ? std::u16string() : Folded(e.name); name.starts_with(u"tweightmap")) // 8291BAE0
            {
                for (size_t i = 0; i < material.weights.size(); i++)
                {
                    if (name.substr(10) == Folded(std::u16string{ char16_t(u'0' + i) }))
                        return m_machine.Use(material.weights[i]);
                }
            }
            if (ScriptObject* const* const chosen = Given<ScriptObject*>(material, u"TextureParameterValues", e.name); chosen && *chosen)
                return m_machine.Use(*chosen);
        }
        if (e.option < 0 || size_t(e.option) >= material.pictures.size())
            return nullptr;
        return m_machine.Use(material.pictures[size_t(e.option)]);
    }

    void Materials::Fill(const Material::Found& found, const Material& material, const MaterialMoment& now, std::span<Color> constants) const
    {
        const CompiledShader& shader = *found.shader;
        const auto put = [&](const ShaderPlace& place, const Color& value) {
            for (uint32_t i = 0; i < place.count / 4u && i < 4; i++)
            {
                const uint32_t at = place.first / 4u + i;
                if (at / 4 < constants.size())
                    constants[at / 4][at % 4] = value[i];
            }
        };
        const auto& numbers = shader.for_pixels ? found.list->pixel_numbers : found.list->corner_numbers;
        const auto& colors = shader.for_pixels ? found.list->pixel_colors : found.list->corner_colors;
        for (const MaterialPlace& one : shader.numbers)
        {
            Color four{};
            for (size_t i = 0; i < 4; i++)
            {
                if (const size_t which = size_t(one.value) * 4 + i; which < numbers.size())
                    four[i] = Worth(numbers[which], material, now)[0];
            }
            put(one.place, four);
        }
        for (const MaterialPlace& one : shader.colors)
        {
            if (size_t(one.value) < colors.size())
                put(one.place, Worth(colors[size_t(one.value)], material, now));
        }
    }
}
