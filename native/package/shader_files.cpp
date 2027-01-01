#include "shader_files.h"

#include "lzx_decoder.h"

#include <algorithm>
#include <bit>
#include <functional>
#include <mutex>
#include <set>

namespace Native
{
    namespace
    {
        constexpr uint32_t kVersion = 756;
        constexpr uint8_t kConsole = 2;

        std::string Plain(const std::u16string& text)
        {
            std::string plain;
            for (const char16_t c : text)
            {
                if (c >= 128)
                    throw FormatError("a name of a shader with letters that none has");
                plain += char(c);
            }
            return plain;
        }

        // The names of places stay as long as the program does, so that a shader can point at them.
        std::string_view Kept(std::string_view name)
        {
            static std::mutex mutex;
            static std::set<std::string, std::less<>> names;
            const std::lock_guard lock(mutex);
            const auto known = names.find(name);
            return known != names.end() ? *known : *names.emplace(name).first;
        }

        struct CacheReader
        {
            ByteReader in;
            std::function<std::u16string()> Name;
            size_t name_size = 8; // the least that a name takes

            std::string PlainName() { return Plain(Name()); }

            ShaderIdentity Identity()
            {
                ShaderIdentity identity;
                const auto bytes = in.Take(identity.size());
                std::copy(bytes.begin(), bytes.end(), identity.begin());
                return identity;
            }

            ShaderPlace Place()
            {
                ShaderPlace place;
                place.first = in.U16();
                place.count = in.U16();
                place.extra = in.U16();
                return place;
            }

            float Number() { return std::bit_cast<float>(in.U32()); }

            void Ends(size_t end, const char* what)
            {
                if (in.At() != end)
                    throw FormatError(std::string(what) + " ends at " + std::to_string(in.At()) + " and not at " + std::to_string(end));
            }

            std::vector<MaterialPlace> MaterialPlaces()
            {
                std::vector<MaterialPlace> places(in.Count(10));
                for (MaterialPlace& place : places)
                {
                    place.value = in.I32();
                    place.place = Place();
                }
                return places;
            }

            template <class Found>
            void Places(std::string_view names, Found&& found)
            {
                while (!names.empty())
                {
                    const size_t space = names.find(' ');
                    found(names.substr(0, space));
                    names = space == std::string_view::npos ? std::string_view{} : names.substr(space + 1);
                }
            }

            void Shape(CompiledShader& shader)
            {
                shader.shape = PlainName();
                const uint32_t end = in.U32();
                const std::string_view names = ShapeParameterNames(shader.shape);
                if (names.empty())
                    throw FormatError("a kind of shape that is not known: " + shader.shape);
                Places(names, [&](std::string_view name) {
                    const ShaderPlace place = Place();
                    if (place.Wanted())
                        shader.shape_places.emplace_back(Kept(name), place);
                });
                Ends(end, "a shape's part of a shader");
            }

            CompiledShader Shader(ShaderCache& cache)
            {
                CompiledShader shader;
                shader.kind = PlainName();
                shader.identity = Identity();
                const uint32_t end = in.U32();
                if (in.Take(1)[0] != kConsole)
                    throw FormatError("a shader for another machine");
                const uint8_t stage = in.Take(1)[0];
                if (stage > 1)
                    throw FormatError("a shader for neither corners nor pixels");
                shader.for_pixels = stage == 1;
                if (const uint32_t size = in.Count(1); size > 0)
                {
                    const auto code = in.Take(size);
                    cache.code_places.insert_or_assign(shader.identity, ShaderCache::CodePlace{ uint32_t(cache.code.size()), 0, size });
                    cache.code.emplace_back(code.begin(), code.end());
                }
                in.Skip(4);
                if (Identity() != shader.identity || PlainName() != shader.kind)
                    throw FormatError("a shader that is listed as another one");
                shader.instructions = in.U32();
                const std::optional<std::string> names = ShaderParameterNames(shader.kind);
                if (!names) // made for a tool of the game's makers: the original passes over it, too
                {
                    in.MoveTo(end);
                    shader.kind.clear();
                    return shader;
                }
                Places(*names, [&](std::string_view name) {
                    if (name == "SHAPE")
                        return Shape(shader);
                    if (name == "MATERIAL")
                    {
                        shader.numbers = MaterialPlaces();
                        shader.colors = MaterialPlaces();
                        if (shader.for_pixels)
                        {
                            shader.textures = MaterialPlaces();
                            shader.cubes = MaterialPlaces();
                        }
                        return;
                    }
                    const ShaderPlace place = Place();
                    if (place.Wanted() && name != "UNUSED")
                        shader.places.emplace_back(Kept(name), place);
                });
                if (in.At() != end)
                    throw FormatError(shader.kind + " ends at " + std::to_string(in.At()) + " and not at " + std::to_string(end));
                return shader;
            }

            void Code(ShaderCache& cache)
            {
                for (uint32_t kinds = in.Count(name_size + 8); kinds > 0; kinds--)
                {
                    Name();
                    const uint32_t first_block = uint32_t(cache.code.size());
                    std::vector<ShaderCache::CodePlace> places(in.Count(24));
                    std::vector<ShaderIdentity> identities;
                    for (ShaderCache::CodePlace& place : places)
                    {
                        identities.push_back(Identity());
                        place.block = first_block + in.U16();
                        in.Skip(2);
                        place.first = in.U16();
                        place.size = in.U16();
                    }
                    for (uint32_t blocks = in.Count(8); blocks > 0; blocks--)
                    {
                        const uint32_t size = in.U32(), packed = in.U32();
                        Lzx::Decoder decoder(17);
                        std::string error;
                        if (!Lzx::DecompressCall(decoder, in.Take(packed).data(), packed, cache.code.emplace_back(), size, error))
                            throw FormatError("the code of shaders: " + error);
                    }
                    for (size_t i = 0; i < places.size(); i++)
                    {
                        if (places[i].block >= cache.code.size() || size_t(places[i].first) + places[i].size > cache.code[places[i].block].size())
                            throw FormatError("the code of a shader is not inside its block");
                        cache.code_places.insert_or_assign(identities[i], places[i]);
                    }
                }
            }

            void Shaders(ShaderCache& cache)
            {
                if (in.Take(1)[0] != kConsole)
                    throw FormatError("shaders for another machine");
                for (uint32_t kinds = in.Count(name_size + 4); kinds > 0; kinds--)
                {
                    Name();
                    in.Skip(4);
                }
                Code(cache);
                for (uint32_t count = in.Count(name_size + 20); count > 0; count--)
                {
                    CompiledShader shader = Shader(cache);
                    if (shader.kind.empty())
                    {
                        cache.left_out++;
                        continue;
                    }
                    const ShaderIdentity identity = shader.identity;
                    cache.shaders.insert_or_assign(identity, std::move(shader));
                }
            }

            bool Truth()
            {
                const uint32_t value = in.U32();
                if (value > 1)
                    throw FormatError("neither yes nor no at " + std::to_string(in.At() - 4));
                return value == 1;
            }

            MaterialChoices Choices()
            {
                MaterialChoices choices;
                choices.material = Identity();
                for (uint32_t count = in.Count(name_size + 24); count > 0; count--)
                {
                    auto& one = choices.switches.emplace_back();
                    one.name = Name();
                    one.on = Truth();
                    one.chosen = Truth();
                    one.identity = Identity();
                }
                for (uint32_t count = in.Count(name_size + 36); count > 0; count--)
                {
                    auto& one = choices.masks.emplace_back();
                    one.name = Name();
                    for (bool& part : one.parts)
                        part = Truth();
                    one.chosen = Truth();
                    one.identity = Identity();
                }
                for (uint32_t count = in.Count(name_size + 21); count > 0; count--)
                {
                    auto& one = choices.normals.emplace_back();
                    one.name = Name();
                    one.packing = in.Take(1)[0];
                    one.chosen = Truth();
                    one.identity = Identity();
                }
                for (uint32_t count = in.Count(name_size + 24); count > 0; count--)
                {
                    auto& one = choices.layers.emplace_back();
                    one.name = Name();
                    one.weight_map = in.I32();
                    one.chosen = Truth();
                    one.identity = Identity();
                }
                return choices;
            }

            MaterialShaders::Shaders Listed()
            {
                MaterialShaders::Shaders shaders;
                for (uint32_t count = in.Count(2 * name_size + 16); count > 0; count--)
                {
                    const std::string kind = PlainName();
                    const ShaderIdentity identity = Identity();
                    if (PlainName() != kind)
                        throw FormatError("a shader of a material that is listed as another one");
                    shaders.insert_or_assign(kind, identity);
                }
                return shaders;
            }

            UniformExpression Expression(int depth = 0)
            {
                using E = UniformExpression;
                struct Known
                {
                    std::string_view name;
                    E::Kind kind;
                    int parts;
                };
                static constexpr Known kKnown[] = {
                    { "Constant", E::Constant, 0 }, { "VectorParameter", E::ColorParameter, 0 }, { "ScalarParameter", E::NumberParameter, 0 }, { "Texture", E::Texture, 0 },
                    { "TextureParameter", E::TextureParameter, 0 }, { "Time", E::Time, 0 }, { "RealTime", E::RealTime, 0 }, { "Sine", E::Sine, 1 }, { "FoldedMath", E::Folded, 2 },
                    { "Periodic", E::Periodic, 1 }, { "SquareRoot", E::SquareRoot, 1 }, { "Floor", E::Floor, 1 }, { "Ceil", E::Ceiling, 1 }, { "Frac", E::Fraction, 1 },
                    { "Abs", E::Absolute, 1 }, { "AppendVector", E::Append, 2 }, { "Min", E::Smaller, 2 }, { "Max", E::Larger, 2 }, { "Fmod", E::Remainder, 2 }, { "Clamp", E::Clamp, 3 },
                };
                static constexpr std::string_view kStart = "FMaterialUniformExpression";
                if (depth > 200)
                    throw FormatError("a value of a material inside too many others");
                const std::string name = PlainName();
                const Known* known = nullptr;
                for (const Known& k : kKnown)
                {
                    if (name.starts_with(kStart) && std::string_view(name).substr(kStart.size()) == k.name)
                        known = &k;
                }
                if (!known)
                    throw FormatError("a value of a material that is not known: " + name);
                E e;
                e.kind = known->kind;
                for (int i = 0; i < known->parts; i++)
                    e.parts.push_back(Expression(depth + 1));
                switch (e.kind)
                {
                case E::Constant:
                    for (float& f : e.value)
                        f = Number();
                    e.option = in.Take(1)[0];
                    break;
                case E::ColorParameter:
                    e.name = Name();
                    for (float& f : e.value)
                        f = Number();
                    break;
                case E::NumberParameter:
                    e.name = Name();
                    e.value[0] = Number();
                    break;
                case E::TextureParameter:
                    e.name = Name();
                    e.option = in.I32();
                    break;
                case E::Texture:
                case E::Append:
                    e.option = in.I32();
                    break;
                case E::Sine:
                    e.option = Truth();
                    break;
                case E::Folded:
                    e.option = in.Take(1)[0];
                    if (e.option > 4)
                        throw FormatError("a way to reckon that is not known");
                    break;
                default:
                    break;
                }
                return e;
            }

            MaterialShaders Material()
            {
                MaterialShaders material;
                material.choices = Choices();
                if (in.U32() != kVersion || in.U32() != 0)
                    throw FormatError("shaders of a material from another version");
                const uint32_t end = in.U32();
                material.shaders = Listed();
                for (uint32_t count = in.Count(name_size + 4); count > 0; count--)
                {
                    auto shaders = Listed();
                    material.shapes.insert_or_assign(PlainName(), std::move(shaders));
                }
                material.material = Identity();
                material.name = in.Text();
                Choices(); // the same once more
                for (auto* list : { &material.pixel_colors, &material.pixel_numbers, &material.pixel_textures, &material.pixel_cubes, &material.corner_colors, &material.corner_numbers })
                {
                    for (uint32_t count = in.Count(name_size); count > 0; count--)
                        list->push_back(Expression());
                }
                if (in.U32() != kConsole)
                    throw FormatError("shaders of a material for another machine");
                Ends(end, "a material's shaders");
                return material;
            }
        };

        const ShaderPlace* FindIn(const std::vector<std::pair<std::string_view, ShaderPlace>>& places, std::string_view name)
        {
            for (const auto& [known, place] : places)
            {
                if (known == name)
                    return &place;
            }
            return nullptr;
        }
    }

    const ShaderPlace* CompiledShader::Find(std::string_view name) const { return FindIn(places, name); }
    const ShaderPlace* CompiledShader::FindForShape(std::string_view name) const { return FindIn(shape_places, name); }

    std::span<const uint8_t> ShaderCache::Code(const ShaderIdentity& identity) const
    {
        const auto place = code_places.find(identity);
        if (place == code_places.end())
            return {};
        return std::span(code[place->second.block]).subspan(place->second.first, place->second.size);
    }

    ShaderCache ReadShaderCache(const Package& package, const PackageExport& object)
    {
        // Places in the file count from its start.
        const size_t end = size_t(object.offset) + object.size;
        if (end > package.Bytes().size())
            throw FormatError("shaders that are not inside their package");
        CacheReader reader{ .in = ByteReader(package.Bytes().first(end), object.offset), .Name = {} };
        reader.Name = [&] {
            const uint32_t index = reader.in.U32(), number = reader.in.U32();
            if (index >= package.Names().size())
                throw FormatError("a name that the package does not have");
            return package.Text({ index, number });
        };
        reader.in.Skip(4);
        if (reader.Name() != u"None")
            throw FormatError("shaders with stored values");
        ShaderCache cache;
        reader.Shaders(cache);
        for (uint32_t kinds = reader.in.Count(12); kinds > 0; kinds--)
        {
            reader.Name();
            reader.in.Skip(4);
        }
        for (uint32_t count = reader.in.Count(16); count > 0; count--)
            cache.materials.push_back(reader.Material());
        reader.Ends(end, "the shaders of a package");
        return cache;
    }

    ShaderCache ReadGlobalShaders(std::span<const uint8_t> file)
    {
        CacheReader reader{ .in = ByteReader(file), .Name = {}, .name_size = 4 };
        reader.Name = [&] { return reader.in.Text(); };
        if (reader.in.U32() != 0x47534D42 || reader.in.U32() != kVersion || reader.in.U32() != 0) // "GSMB"
            throw FormatError("not a file with shaders of this game");
        ShaderCache cache;
        reader.Shaders(cache);
        return cache;
    }

    MaterialFile ReadMaterialFile(const Package& package, std::span<const uint8_t> object, size_t at, bool instance)
    {
        CacheReader reader{ .in = ByteReader(object, at), .Name = {} };
        ByteReader& in = reader.in;
        reader.Name = [&] {
            const uint32_t index = in.U32(), number = in.U32();
            if (index >= package.Names().size())
                throw FormatError("a name that the package does not have");
            return package.Text({ index, number });
        };
        MaterialFile file;
        for (uint32_t left = in.Count(4); left > 0; left--)
            in.Text(); // what went wrong when it was made
        in.Skip(size_t(in.Count(8)) * 8);
        in.Skip(4);
        file.identity = reader.Identity();
        in.Skip(4);
        for (uint32_t left = in.Count(4); left > 0; left--)
            file.pictures.push_back(in.I32());
        in.Skip(6 * 4);
        in.Skip(size_t(in.Count(16)) * 16);
        in.Skip(4);
        if (instance)
            file.choices = reader.Choices();
        file.end = in.At();
        return file;
    }

    bool SameChoices(const MaterialChoices& a, const MaterialChoices& b)
    {
        return a.material == b.material
            && std::ranges::equal(a.switches, b.switches, [](const auto& x, const auto& y) { return x.name == y.name && x.on == y.on; })
            && std::ranges::equal(a.masks, b.masks, [](const auto& x, const auto& y) { return x.name == y.name && x.parts == y.parts; })
            && std::ranges::equal(a.normals, b.normals, [](const auto& x, const auto& y) { return x.name == y.name && x.packing == y.packing; })
            && std::ranges::equal(a.layers, b.layers, [](const auto& x, const auto& y) { return x.name == y.name && x.weight_map == y.weight_map; });
    }
}
