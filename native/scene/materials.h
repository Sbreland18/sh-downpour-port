#pragma once
// The materials of the world for a graphics card: which shaders belong to one, and what its values are.

#include "engine.h"
#include "fields.h"
#include "shader_files.h"

#include <array>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Native::Scene
{
    using Color = std::array<float, 4>;

    struct MaterialMoment // for values that change
    {
        float time = 0, real_time = 0; // seconds of the game, and of the clock
        std::span<const std::pair<std::u16string_view, Color>> given{}; // what a particle says in place of the material, by names in small letters
    };

    // A material as it is worn by something: an Engine.Material or an Engine.MaterialInstance
    struct Material
    {
        ScriptObject* worn = nullptr;
        ScriptObject* base = nullptr;                // the Engine.Material behind it
        std::vector<const MaterialShaders*> shaders; // each package has those that its own things need
        std::vector<const ShaderCache*> caches;      // where each of them is
        std::vector<ScriptObject*> pictures;         // UniformExpression::option of a texture counts in these
        std::string trouble;                         // why it has no shaders
        std::vector<ScriptObject*> several;          // all that cover a piece of ground, whose values these are in place of `worn`
        std::vector<ScriptObject*> weights;          // pictures of how much of each of them is where: four on each
        enum Blend : uint8_t { Solid, Masked, Translucent, Additive, Modulate, Soft, AlphaComposite } blend = Solid;
        bool two_sided = false, apart = false; // the back and the front one after the other
        bool holes = false;                    // that its shadow shows
        bool keeps_alpha = false;              // what it is drawn on becomes at least as little seen through as it is itself
        bool through = false;                  // it is seen through everything
        bool darkens = false;                  // bUsesPartialPostProcess: it also takes light away from what is drawn after it where it lies
        bool in_fog = false;                   // fog lies on it, if it is seen through
        bool covers = false;                   // it mixes itself with the picture behind it, so it is laid over that as it is
        bool bends = false;                    // what is behind it looks bent
        bool of_haze = false;                  // bUsedWithFogVolumes: it is only how fog looks that fills a shape

        struct Found
        {
            const ShaderCache* cache = nullptr;
            const MaterialShaders* list = nullptr;
            const CompiledShader* shader = nullptr;
        };
        Found Find(std::string_view kind, std::string_view shape) const; // `shape` is empty for those that need none
    };

    class Materials
    {
    public:
        explicit Materials(ScriptMachine& m) : m_machine(m) {}

        const Material& Of(ScriptObject* worn); // null: the engine's default material
        // All of `ground` (an Engine.Terrain) that lies together in some place: bits of Ground::layers
        const Material& OfGround(ScriptObject& ground, const Ground& its, uint64_t covered);
        // What a value is now. `material` is what the thing wears.
        Color Worth(const UniformExpression& expression, const Material& material, const MaterialMoment& now) const;
        ScriptObject* PictureOf(const UniformExpression& expression, const Material& material) const; // null: none

        // The places of a shader for the values of its material, among 256 constants
        void Fill(const Material::Found& found, const Material& material, const MaterialMoment& now, std::span<Color> constants) const;

    private:
        void ReadCaches(); // of packages that have come since
        bool Read(Material& material);
        void ReadGround(Material& material, const Ground& its, uint64_t covered);
        void FindShaders(Material& material, const MaterialChoices& choices);
        template <typename T>
        const T* Given(const Material& material, const char16_t* list, const std::u16string& name) const;
        bool HasOwn(const ObjectType* type) const; // whether that class is a material with values of its own

        ScriptMachine& m_machine;
        uint32_t m_packages = 0; // that many have been looked at
        std::deque<ShaderCache> m_caches;
        mutable std::unordered_map<const ObjectType*, bool> m_instances;
        std::unordered_map<const ScriptObject*, Material> m_materials;
        std::map<std::pair<const ScriptObject*, uint64_t>, Material> m_grounds;
    };
}
