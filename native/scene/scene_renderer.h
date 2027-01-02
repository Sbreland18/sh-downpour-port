#pragma once
// Draws the world of the native engine with the game's own shaders on the port's graphics layer.

#include "box_counter.h"
#include "drawn_ground.h"
#include "drawn_water.h"
#include "drawn_marks.h"
#include "drawn_meshes.h"
#include "drawn_beams.h"
#include "drawn_copies.h"
#include "drawn_films.h"
#include "drawn_particles.h"
#include "falling_light.h"
#include "finish.h"
#include "fog.h"
#include "haze.h"
#include "light_shafts.h"
#include "materials.h"
#include "mirrors.h"
#include "pictures.h"
#include "rhi.h"
#include "scene_shaders.h"
#include "fine_ripples.h"
#include "screen_steps.h"
#include "thrown_shadow.h"
#include "vector_math.h"

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Native::Scene
{
    struct View
    {
        Vector eye;
        Rotator turn;
        float width_angle = 90; // degrees, from the left edge to the right one
        MaterialMoment now; // Draw takes it from the world
        float farthest = 0; // that things are drawn, or 0: however far
        float times_as_far = 1; // that effects are, when they choose how much detail they have (Engine.PlayerController.LODDistanceFactor)
    };

    // What is seen on a picture of that shape, its width for its height: more at the sides if it is wider than 16:9, more above and below if it is higher
    void ShowMore(View& view, float shape);
    // What the first player sees now, through the camera of the game; nothing when there is no player or no camera yet
    std::optional<View> ViewOfPlayer(ScriptMachine& m, const EngineState& state);

    class SceneRenderer
    {
    public:
        // `outside`: a part of a file with large pictures. `general`: the shaders that belong to no material. `trouble` hears once of everything that cannot be drawn
        SceneRenderer(Rhi::Device& device, ScriptMachine& m, EngineState& state, ReadOutside outside, ShaderCache general, std::function<void(const std::string&)> trouble);
        ~SceneRenderer();

        // Into Picture(). `finish`: its last steps, in place of those that the player's chain of effects asks for
        bool Draw(const View& view, uint32_t width, uint32_t height, const std::optional<Finish>& finish = {});
        Rhi::Texture* Picture() const { return m_picture.get(); }     // as a window shows it
        const std::string& Error() const { return m_error; }

        struct Count
        {
            uint32_t components = 0, parts = 0, triangles = 0, particles = 0, left_out = 0;
        };
        const Count& Counted() const { return m_count; }
        Show::FilmRenderer::Found PictureNamed(const std::u16string& path); // an Engine.Texture2D of the game, for what is drawn beside the scene
        bool DrawFilms(); // over Picture(), after Draw: the films of the interface that are open, and the picture that the others are painted on
        // Where a place on Picture(), from 0 to 1 to the right and down, lies on a picture that films are painted on: on the thing in the scene that showed it in the last one,
        // or over the whole screen (DrawFilms). Nothing where it isn't
        std::optional<std::array<float, 2>> OnPainted(const ScriptObject& picture, const std::array<float, 2>& at) const;
        // What the player doesn't want to see is left out, though the game asks for it
        struct Wanted
        {
            bool depth_of_field = true, bloom = true, light_shafts = true, lens_flares = true;
        };
        void Want(const Wanted& wanted) { m_wanted = wanted; }
        void Ripples(WaitingRipples& waiting) { m_waiting = &waiting; } // water has none without it

    private:
        Wanted m_wanted;
        struct Stream
        {
            std::unique_ptr<Rhi::Buffer> buffer;
            uint32_t stride = 0;
            Rhi::Format format = Rhi::Format::Unknown;
        };
        struct Level
        {
            DrawnLevel data;
            Stream places, along, away, colors, bones, weights;
            std::vector<Stream> pictures;
            std::unique_ptr<Rhi::Buffer> order;
        };
        struct Mesh
        {
            std::vector<Level> levels;
            std::vector<BoneAtom> to_bones; // DrawnMesh
            Vector middle;    // of a ball around it
            float radius = 0;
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
            bool cube = false, gamma = false, painted = false; // painted: by films, while the game runs
        };
        struct Mark // on one surface
        {
            std::vector<float> known; // what it was cut with
            DrawnMark cut;
            Mesh mesh;
            Lit light;
        };
        struct Land // a part of a piece of ground
        {
            DrawnGround drawn;
            Mesh mesh;
        };
        struct Built // a part of a level's own walls
        {
            Mesh mesh;
            std::vector<Lit> lights; // of each part of it
        };
        struct Sea // a surface of water, as it is in this picture
        {
            DrawnWater drawn;
            Mesh mesh; // what lies still
            std::unique_ptr<Rhi::Texture> heights;
            uint32_t index = 0;
        };
        struct Flock // the particles of one emitter
        {
            DrawnParticles drawn;
            bool flare = false;  // ... or the four corners of a lamp's glow (FlareCorner)
            bool copies = false; // ... or copies of a mesh (CopyCorner)
            float uncovered = 1; // how much of that lamp
            std::unique_ptr<Rhi::Buffer> corners, order; // as large as they have ever had to be
        };
        struct Piece // to be drawn
        {
            ScriptObject* component = nullptr; // without one it lies on the screen
            const Mesh* mesh = nullptr;
            const Lit* light = nullptr;
            const FallingLight* falls = nullptr;
            size_t part = 0;
            const Material* material = nullptr;
            float distance = 0;
            bool behind = false; // its triangles from the other side
            const DrawnMark* mark = nullptr;
            float nearer = 0; // in the depth, which lets it win over what it lies on
            const Flock* flock = nullptr; // in place of a mesh
            const Land* land = nullptr;   // the mesh is of this
            const Sea* sea = nullptr;     // the mesh is of this
            bool waves = false;           // ... and it is the part that moves
            int32_t later = 0; // than others that are seen through
            const MeshParticle* one = nullptr; // the mesh is this particle
            bool both_sides = false; // throw its shadow, also with the usual material
            bool in_front = false;   // of everything in the scene
            bool finished = false;   // it lies on Picture(), as a window shows it, and not in the scene
        };

        struct Shadow
        {
            ShadowSpace space;
            ShadowSize size;
            Vector lamp;
            float reach = 0;
            Color color{};                 // what is left of the light in it
            std::array<float, 3> fades{};  // towards the lamp's reach: an exponent, then the part of the reach times the second, and the third
            std::vector<const Piece*> of;
        };
        struct Lamp // one that shines only where its shadows and its pattern let it
        {
            ShiningLight light;
            std::vector<Shadow> shadows;
            const Material* pattern = nullptr;
            Vector pattern_size{ 1, 1, 1 };
            std::vector<const Piece*> lit;
        };
        struct Thing // with all that throws its shadow together with it
        {
            ScriptObject* component;
            std::vector<const Piece*> pieces;
        };

        // What a piece is drawn for: itself, with the light that comes with it, or to add one more light to it, or into the picture of its shadow
        struct Added
        {
            const std::array<Color, 7>* waves = nullptr;
            const ShiningLight* light = nullptr;
            const Shadow* shadow = nullptr;
            bool less = false; // the light is weakened by the picture of how much of it arrives
            bool darkens = false; // onto the picture that takes light away
            const Haze* haze = nullptr; // fog that fills it: how much there is up to its sides, or, `over_scene`, the fog itself
            bool over_scene = false;
            explicit operator bool() const { return waves || light || shadow || darkens || haze; }
        };

        Stream Make(const void* data, size_t bytes, uint32_t stride, Rhi::Format format, const char* name);
        Stream Wide(const std::vector<std::array<uint8_t, 4>>& from, const char* name);
        struct Canvas // what the scene is drawn into, as large as the picture that it is for
        {
            std::unique_ptr<Rhi::Texture> color, depth;
            std::unique_ptr<Rhi::Texture> color_seen; // the colors to look at, as they were before the first thing that does
            std::unique_ptr<Rhi::Texture> depth_seen; // the depth to look at while its own is in use
            std::unique_ptr<Rhi::Texture> reaching;   // how much of a lamp's light arrives
        };
        bool Fit(Canvas& canvas, uint32_t width, uint32_t height);
        bool Scene_(const View& view, const Seeing& from, const Shown& shown); // onto m_canvas
        bool Captures(const View& view, const Seeing& from); // pictures of the scene that things in it show
        enum class What : uint8_t { Nothing, LevelEffects, Particles, Flare, Ground, Walls, Water, Skin, Mesh, Copies, Mirror, Camera, Above };
        What WhatIs(const ObjectType& type); // for the picture
        void Look(); // what is there: fills m_there
        bool IsSeen(ScriptObject& component);
        bool IsInView(ScriptObject& component, const View& view);
        bool IsTooFar(ScriptObject& component, const View& view);
        void Remember(ScriptObject& component);
        const Mesh* MeshOf(ScriptObject& mesh, bool with_bones);
        void PutBones(const Piece& piece, const CompiledShader& shader, Constants& values);
        const Lit& LightOf(ScriptObject& component);
        const Land* LandOf(ScriptObject& component);
        void Send(Lit& light);            // the same
        const Built* BuiltOf(ScriptObject& component);
        Mesh Made(DrawnMesh&& read); // on the graphics card
        const Sea* SeaOf(ScriptObject& component);
        static const char* ShapeOf(const Piece& piece); // the kind of its corners for the shaders
        const Mark* MarkOn(ScriptObject& mark, ScriptObject& surface, const Mesh& mesh, const Lit& light);
        std::vector<Piece> Marks(std::deque<FallingLight>& falling);
        const Loaded* PictureOf(ScriptObject* picture);
        void PutPictures(const Material::Found& pixels, const Material& material, Shared& shared);
        std::vector<Thing> Throwers(const std::vector<const Piece*>& pieces);
        uint8_t ShadowMode(ScriptObject& lamp);
        ShadowSize SizeFor(ScriptObject& lamp, const ShadowSpace& space, const Vector& middle, float radius, const View& view);
        std::optional<Shadow> ShadowOf(const Thing& thing, ScriptObject& lamp, const View& view);
        std::vector<Shadow> Shadows(const std::vector<Piece>& solid, const View& view);
        std::vector<Lamp> Lamps(const std::vector<Piece>& solid, const View& view);
        // `less`: into the picture of how much of a lamp's light arrives, in place of the scene's
        bool DrawShadows(const std::vector<Shadow>& shadows, const View& view, const Matrix& view_projection, bool less = false);
        bool MakeBoxOrder();
        bool DrawPattern(const Lamp& lamp, const View& view);
        void Flare_(ScriptObject& flare, const View& view, const Matrix& view_projection, std::vector<Piece>& clear);
        void Copies_(ScriptObject& component, const View& view, std::deque<FallingLight>& falling, std::vector<Piece>& solid, std::vector<Piece>& clear);
        bool SendFlock(Flock& flock, const void* corners, size_t bytes);
        bool DrawDarkening(const std::vector<Piece>& clear, const View& view, const Matrix& view_projection);
        bool DrawLamp(const Lamp& lamp, const View& view, const Matrix& view_projection);
        bool DrawHaze(const Piece& piece, const View& view, const Matrix& view_projection);
        bool DrawShafts(const View& view, const Matrix& view_projection);
        bool DrawFog();
        bool WholeScreen(); // makes m_whole
        void PaintOn(Rhi::Texture& to, ScriptObject& paint, const std::array<float, 4>& place); // left, top, width and height in dots of it
        bool Smear(const EngineState::Smeared& what); // false: the reason is in Error()
        bool Wound(const EngineState::Wounded& what);
        MaterialMoment m_now_of_films;
        bool LayOver(const std::vector<ScriptObject*>& materials, const View& view);
        void Particles_(ScriptObject& effect, const View& view, std::deque<FallingLight>& falling, std::vector<Piece>& solid, std::vector<Piece>& clear);
        bool Piece_(const Piece& piece, const Added& added, const View& view, const Matrix& view_projection);
        void Trouble(const std::string& what);
        void LookBehind(const CompiledShader& pixels, Shared& shared);

        Rhi::Device& m_device;
        ScriptMachine& m_machine;
        ReadOutside m_outside;
        std::function<void(const std::string&)> m_trouble;
        std::map<std::string, uint32_t> m_troubles;
        Materials m_materials;
        ShaderPairs m_shaders;
        EngineState& m_state; // random numbers are drawn from it, and beams that tremble move on when they are drawn
        FallingLights m_falling;
        Fog m_fog;
        std::vector<std::pair<ScriptObject*, What>> m_there; // everything that a picture may need
        std::unordered_map<const ObjectType*, What> m_kinds;
        std::unordered_map<const ScriptObject*, std::unique_ptr<Mesh>> m_meshes;
        std::unordered_map<const ScriptObject*, Lit> m_lights;
        std::unordered_map<const ScriptObject*, std::unique_ptr<Land>> m_lands;
        std::unordered_map<const ScriptObject*, std::unique_ptr<Built>> m_built;
        std::unordered_map<const ScriptObject*, Sea> m_seas;
        std::map<std::pair<const ScriptObject*, const ScriptObject*>, Mark> m_marks;
        std::unordered_map<const ScriptObject*, Loaded> m_pictures;
        struct Kind
        {
            const ShaderPair* pair;
            uint32_t formats;
            uint8_t blend, cull;
            uint8_t added; // what it is drawn for
            auto operator<=>(const Kind&) const = default;
        };
        std::map<Kind, std::unique_ptr<Rhi::Pipeline>> m_pipelines;
        struct Showing // a painted picture, on a part of a mesh
        {
            const ScriptObject* picture;
            const Level* level;
            const DrawnPart* part;
            Matrix world;
        };
        std::vector<Showing> m_showing; // in the last picture of the scene
        std::vector<const ScriptObject*> m_put_painted; // by the last PutPictures
        Canvas m_canvas, m_other; // the second: while a picture that is in the scene is drawn, that of the scene, and otherwise that of the last such picture
        std::unique_ptr<Rhi::Texture> m_between, m_picture;
        std::unordered_map<const ScriptObject*, float> m_captured; // when each of those pictures was last drawn
        bool HowFar(const View& view, ScriptObject& capture);
        bool m_color_is_seen = false, m_depth_is_seen = false; // in this picture
        std::unique_ptr<Rhi::Texture> m_shadow, m_shadow_beside; // the picture of a shadow, and what stands next to it as a target
        std::vector<std::unique_ptr<Rhi::Buffer>> m_shadow_boxes;
        std::deque<Flock> m_flocks; // the first ones are in use
        size_t m_flocks_used = 0;
        std::deque<MeshParticle> m_mesh_particles;
        std::unique_ptr<Rhi::Buffer> m_box_order;
        struct PutShadow
        {
            ScreenStep step; // its pipeline: where the depth lies within a shadow's box
            std::unique_ptr<Rhi::Pipeline> darken;
        };
        PutShadow m_put_shadow, m_put_less; // on the scene, and into m_reaching
        std::map<std::pair<const ShaderPair*, bool>, std::unique_ptr<Rhi::Pipeline>> m_patterns; // the second ones in a mirror
        std::vector<std::unique_ptr<Rhi::Buffer>> m_pattern_boxes;
        size_t m_patterns_used = 0;
        const Lit m_unlit;
        Mesh m_whole; // the screen
        Loaded m_white, m_white_cube;
        uint32_t m_exact = 0, m_even = 0; // samplers: the dots as they are, and what is between them
        uint32_t m_of_waves = 0, m_of_ripples = 0;
        Stream m_ones, m_nothing; // for what a mesh does not have
        ScreenSteps m_steps;
        ScreenStep m_wound; // a spot that is added to a picture
        std::unique_ptr<Rhi::Buffer> m_spots;
        FineRipples m_ripples;
        std::unique_ptr<DrawnFilms> m_films;
        WaitingRipples* m_waiting = nullptr;
        BoxCounter m_boxes;
        std::unordered_map<const ScriptObject*, float> m_uncovered; // of each lamp whose glow has been in view: 824506F0
        Rhi::Texture* m_left = nullptr; // how much light is left where something darkens what is there, a quarter as wide and high. Null: all of it
        std::array<Rhi::Texture*, 2> m_haze{}; // how much fog there is up to the near sides of a shape and up to the far ones, while that is drawn
        uint8_t m_hazes = 0;                   // the last number in the stencil that one of them has left there
        std::string m_error;
        Count m_count;
        Seeing m_seeing;
        Shown m_shown;
        Color m_depth_range; // how far away something is, from its depth: 82823208
        Matrix m_from_eye, m_back; // from the world to the eye; from the screen to the world
        Vector m_ahead, m_right, m_up; // the eye's directions
        std::array<Color, 3> m_of_level{};
    };
}
