#pragma once
// Draws the world of the native engine with the game's own shaders on the port's graphics layer.

#include "drawn_meshes.h"
#include "materials.h"
#include "pictures.h"
#include "rhi.h"
#include "scene_shaders.h"
#include "vector_math.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Native::Scene
{
    struct View
    {
        Vector eye;
        Rotator turn;
        float width_angle = 90; // degrees, from the left edge to the right one
        MaterialMoment now;
    };

    class SceneRenderer
    {
    public:
        // `outside`: a part of a file with large pictures. `trouble` hears once of everything that cannot be drawn
        SceneRenderer(Rhi::Device& device, ScriptMachine& m, ReadOutside outside, std::function<void(const std::string&)> trouble);
        ~SceneRenderer();

        bool Draw(const View& view, uint32_t width, uint32_t height); // into Picture()
        Rhi::Texture* Picture() const { return m_picture.get(); }     // as a window shows it
        const std::string& Error() const { return m_error; }

        struct Count
        {
            uint32_t components = 0, parts = 0, triangles = 0, left_out = 0;
        };
        const Count& Counted() const { return m_count; }

    private:
        struct Stream
        {
            std::unique_ptr<Rhi::Buffer> buffer;
            uint32_t stride = 0;
            Rhi::Format format = Rhi::Format::Unknown;
        };
        struct Level
        {
            DrawnLevel data; // without its corners
            Stream places, along, away, colors;
            std::vector<Stream> pictures;
            std::unique_ptr<Rhi::Buffer> order;
        };
        struct Mesh
        {
            std::vector<Level> levels;
            int32_t light_set = 0; // which of a corner's places are those on pictures of light
        };
        struct Lit // a component's own
        {
            std::vector<ComponentLevel> levels;
            std::vector<Stream> first, second, colors; // for each level: light on corners, colors
        };
        struct Loaded
        {
            std::unique_ptr<Rhi::Texture> texture;
            uint32_t index = 0, sampler = 0;
            bool cube = false;
        };
        struct Piece // to be drawn
        {
            ScriptObject* component = nullptr;
            const Mesh* mesh = nullptr;
            const Lit* light = nullptr;
            size_t part = 0;
            const Material* material = nullptr;
            float distance = 0;
            bool behind = false; // its triangles from the other side
        };

        Stream Make(const void* data, size_t bytes, uint32_t stride, Rhi::Format format, const char* name);
        const Mesh* MeshOf(ScriptObject& mesh);
        const Lit& LightOf(ScriptObject& component);
        const Loaded* PictureOf(ScriptObject* picture);
        bool Piece_(const Piece& piece, const View& view, const Matrix& view_projection);
        void Trouble(const std::string& what);

        Rhi::Device& m_device;
        ScriptMachine& m_machine;
        ReadOutside m_outside;
        std::function<void(const std::string&)> m_trouble;
        std::map<std::string, uint32_t> m_troubles;
        Materials m_materials;
        ShaderPairs m_shaders;
        std::unordered_map<const ScriptObject*, std::unique_ptr<Mesh>> m_meshes;
        std::unordered_map<const ScriptObject*, Lit> m_lights;
        std::unordered_map<const ScriptObject*, Loaded> m_pictures;
        struct Kind
        {
            const ShaderPair* pair;
            uint32_t formats;
            uint8_t blend, cull;
            auto operator<=>(const Kind&) const = default;
        };
        std::map<Kind, std::unique_ptr<Rhi::Pipeline>> m_pipelines;
        std::unique_ptr<Rhi::Texture> m_color, m_depth, m_picture;
        Loaded m_white, m_white_cube;
        Stream m_ones, m_nothing; // for what a mesh does not have
        std::vector<uint8_t> m_whole, m_last;
        std::unique_ptr<Rhi::Pipeline> m_last_pipeline;
        std::string m_error;
        Count m_count;
        Matrix m_from_eye, m_back; // from the world to the eye; from the screen to the world
        std::array<Color, 3> m_of_level{};
    };
}
