#pragma once
// The engine's own functions that scripts call, beyond Core.Object's (native/script/object_functions.cpp): loops over the
// world's objects, timers, and the way to the engine's few single objects.

#include "collision_tree.h"
#include "light_state.h"
#include "map_address.h"
#include "sound_modes.h"
#include "machine.h"
#include "vector_math.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Native
{
    // A level's list of actors, in the engine's order.
    struct Level
    {
        ScriptObject* object = nullptr;
        std::vector<ScriptObject*> actors; // with empty places where one is gone
        std::vector<ScriptObject*> graphs{}; // its event graphs (GameSequences)
        std::vector<ScriptObject*> with_tick{}, without_tick{}; // those that may move, by whether time passes for them; the first with empty places too
        size_t first_dynamic = 0;          // those before it never move
        bool leaving = false;              // about to be unloaded: nobody sees its actors any more
        bool has_walls = false;            // made of brushes, not of meshes
        std::vector<ScriptObject*> shown_walls{}; // the components that show them (ModelComponents)
        ScriptObject* model = nullptr;     // the Engine.Model of these walls
        std::shared_ptr<const StoredLight> stored_light{};
        std::vector<ScriptObject*> across{}; // those with ways to other levels (CrossLevelActors)
        // The first and the last of its marks for those who walk by themselves, its covers and its nets of ways: each knows the next. Level + 560
        struct Marks
        {
            ScriptObject *first_point = nullptr, *last_point = nullptr, *first_cover = nullptr, *last_cover = nullptr, *first_pylon = nullptr, *last_pylon = nullptr;
        } marks{};
        // What it has behind it while it enters the world (level_streaming.h). Level + 680
        struct Arrival
        {
            bool placed = false, parts = false, walls = false, bodies = false, started = false, begun = false, connected = false, graphs = false, sorted = false;
            size_t next_part = 0, next_body = 0; // the actors who are next
        } arrival{};
    };

    // A box and a ball around the same thing.
    struct MeshBounds
    {
        Box box;
        float radius = 0;
    };

    // A box in a mesh's own space with two smaller ones in it, or with triangles.
    struct MeshNode
    {
        Vector low, high;
        bool leaf = false;
        uint16_t first = 0, second = 0; // the two smaller ones, or how many triangles and the first of them
    };
    struct MeshTriangle
    {
        std::array<uint16_t, 3> corners{};
        uint16_t material = 0;
    };
    // A part of a mesh with a material of its own
    struct MeshPart
    {
        int32_t number = 0;
        ScriptObject* material = nullptr;
    };

    // A piece of a mesh that can shatter (Engine.FracturedStaticMesh)
    struct MeshPiece
    {
        MeshBounds bounds;
        std::vector<uint8_t> next{};   // the pieces that it touches, 255: none
        std::vector<float> contact{};  // how much it touches each
        bool can_go = true;            // it can be broken off
        bool holds = false;            // it holds the mesh in its place
        bool never_flies = false;      // no piece flies off when it breaks
        Vector outward;
    };

    // What an Engine.FracturedStaticMesh says about its pieces that fly. No package has that class. 825B74C8
    struct FlyingPieces
    {
        std::vector<ScriptObject*> effects{};        // one of them where a piece was, as large as effect_scale
        float effect_scale = 1.0f;
        float speed = 150.0f, spin = 4.0f, flat = 3.0f; // `flat`: how much less they fly up
        float blast_speed = 1.0f;
        bool groups_burst = false;                   // several that fly together come apart where they land
        bool drop_loose = false;                     // what nothing holds any more falls
        bool fly = true;
        float chance = 1.0f, blast_chance = 1.0f;
        std::array<float, 2> sizes{ 1.0f, 1.0f }, blast_sizes{ 1.0f, 1.0f }; // the smallest and the largest
        float least_contact = 20.0f;                 // with less than this, two do not hold each other
        ScriptObject *own_material = nullptr, *broken_material = nullptr; // for the outside of a piece that flies, and of what stays
        int32_t outside = 0;                         // the number of that material
        ScriptArray for_scripts{};                   // `effects`, as scripts read them
    };

    // What there is of a mesh to run into, and how large it is.
    struct MeshShape
    {
        bool has_simple = false;                                 // a few bodies made for it
        bool simple_for_lines = false, simple_for_boxes = false, simple_for_solids = false; // and they stand for its triangles
        bool can_be_drawn = false;
        MeshBounds bounds;
        ScriptObject* bodies = nullptr;                          // an Engine.KMeshProps with the few bodies
        std::vector<MeshNode> nodes{};                           // the first holds all
        std::vector<MeshTriangle> triangles{};
        std::vector<Vector> points{};
        std::vector<MeshPart> parts{};
        bool can_come_loose = false; // bCanBecomeDynamic: a pawn that walks into it makes it a solid body of its own
        struct
        {
            float by_size = 1.0f, least = 0.0f, most = 100.0f; // 825B74C8
            bool all_alike = false;
        } health{}; // of its pieces
        std::vector<MeshPiece> pieces{}; // none: it cannot shatter. The material of a triangle then counts the pieces too.
        int32_t core = -1;               // the piece that stays when all others are gone
        FlyingPieces flying{};
    };

    // A piece of ground: heights on a grid of places, each square of it two triangles.
    struct Ground
    {
        struct Layer
        {
            ScriptObject* material = nullptr; // an Engine.TerrainMaterial
            int32_t width = 0;
            std::vector<uint8_t> weights{}; // for each place
        };
        int32_t width = 0, height = 0; // in places
        int32_t detail = 1;            // how many squares have their holes together
        std::vector<uint16_t> heights{}; // for each place, 32768 is none, in 128ths
        std::vector<uint8_t> places{}; // for each: 1 a hole, 2 the square is cut the other way
        std::vector<Layer> layers{};
        std::vector<std::vector<uint8_t>> alphas{}; // how much of each of the actor's Layers is at each place
    };
    // A box in the world around a part of it, with up to four smaller ones, or with squares
    struct GroundNode
    {
        static constexpr uint16_t kNone = 0xFFFF;
        Vector low, high;
        bool leaf = false;
        std::array<uint16_t, 4> parts{}; // the smaller ones, or the first square in x and y and how many
    };
    // What a component holds of it
    struct GroundPart
    {
        const Ground* ground = nullptr;
        int32_t x = 0, y = 0;          // its first place
        int32_t width = 0;             // in squares
        std::vector<GroundNode> nodes{}; // the first holds all
        std::vector<Vector> points{};    // in the world, a row of width + 1 after the other
    };

    // How a bone is turned, where it is and how large, all as something else sees it.
    struct BoneAtom
    {
        Quaternion turn{ 0, 0, 0, 1 };
        Vector place;
        float scale = 1.0f;
    };

    // What one of a mesh's levels of detail needs.
    struct SkeletonDetail
    {
        std::vector<uint8_t> bones;                   // in order
        std::vector<std::vector<uint8_t>> of_weights{}; // with each of the other sets of weights
        bool whole_weights = false;                   // those sets take the place of all of the mesh's own, not of a part of them
    };

    // A corner of a mesh with bones, and how much of it each of up to four bones moves (255 for all of it).
    struct MeshCorner
    {
        Vector place;
        std::array<uint16_t, 4> bones{};
        std::array<uint8_t, 4> weights{};
    };

    // The bones of an Engine.SkeletalMesh.
    struct Skeleton
    {
        std::vector<ScriptName> bones;
        std::vector<int32_t> parents;        // which bone carries each
        std::vector<BoneAtom> rest;          // as that one sees it, before anything moves
        std::vector<SkeletonDetail> details; // the first is the finest
        bool each_with_triangles = false; // some of its bones have triangles of their own to run into
        std::vector<MeshCorner> corners{}; // of the finest detail, only for a mesh with cloth
    };

    // The planes of an Engine.Model, which part its inside from its outside. Each has what lies in front of it and behind it.
    struct BrushTree
    {
        struct Node
        {
            Vector normal;
            float distance = 0;
            int32_t front = -1, back = -1; // others; -1 none
            bool is_wall = false;          // it has a surface that keeps things out
            bool lets_shots_through = false;
            int32_t surface = -1, next = -1; // what covers it, and the next piece in the same plane
            int32_t hull = -1;             // where in `hulls` the convex part behind it begins
            uint32_t first = 0, count = 0; // its corners
        };
        struct Surface
        {
            ScriptObject* material = nullptr;
            bool not_solid = false;
            Vector normal;
        };
        std::vector<Node> nodes;     // the first parts all
        std::vector<Surface> surfaces;
        std::vector<Vector> corners;
        std::vector<uint32_t> hulls; // for each convex part its nodes, 0xFFFFFFFF, and the smallest and the largest place as numbers. Bit 30: the node's other side
        bool outside_is_free = true; // Model.RootOutside
        Vector middle, extent;       // Model.Bounds
        Vector centre;               // 82618D70: the mean of all corners of the polygons
    };

    // What an Engine.ModelComponent shows of a level's own walls
    struct WallPart
    {
        ScriptObject* model = nullptr;
        std::vector<uint16_t> nodes; // BrushTree::nodes
    };

    // What the original keeps in GEngine and GWorld.
    struct SolidBodies;
    struct Faces;

    struct Particles; // particles.h
    struct Water;     // water.h
    struct SoundPlayer; // heard_sounds.h

    struct InterfaceFilms;

    // What an animation of the book in the player's hands means for its pages. It happens in steps, as the animation says. See books.h.
    struct PageAction
    {
        enum class Kind : uint8_t { Show, Hide, PreviousContent, NextContent, PreviousPage, NextPage };
        Kind kind = Kind::Show;
        ScriptObject* content = nullptr; // SHGame.BookContentBase
        ScriptName record{};
        int32_t begun = 0; // 1 since its first step
        int32_t id = 0;    // by which the animations know it
    };

    struct PlayerKeys;
    struct EngineState;
    Level* FindLevel(EngineState& state, const ScriptObject* object); // also one that is hidden; null if there is none. level_streaming.cpp

    struct EngineState
    {
        ScriptObject* engine = nullptr;
        bool quits = false; // the player leaves the game, and its window goes away
        std::optional<float> gamma; // of the screen, once the player has changed it. Client + 68
        std::vector<Level> levels; // the first is the persistent one
        // 828F67C0: the fine ripples of a surface in one frame, which only the picture shows; the water has what pushed them, and for how long
        std::function<void(ScriptObject& surface, Water& water)> ripple;
        std::vector<Level> hidden_levels; // those that are loaded, but not in the world
        struct
        {
            ScriptObject* level = nullptr; // the one that enters the world, which takes several frames. World + 92
            bool told = false;             // whoever wants to know that has been told. -31877:-24064
        } arriving{};
        std::function<std::optional<float>(ScriptObject& sound)> where_in_sound; // how much of an Engine.AudioComponent has been heard; none if nothing of it is. 82665090
        std::function<double()> clock;                        // seconds, for what may take only a part of a frame; without it, it takes no time
        std::function<void(const std::u16string& package)> load_level; // asks for one that is not loaded, which is put into hidden_levels when it is
        std::function<void(const std::u16string& package, const std::function<void(ScriptObject*)>& then)> load_package; // 82316DD8: one that the game can do without for a while; `then` gets it, or null
        std::function<bool(const ScriptObject&)> always;     // what stays although nobody knows it: all that is loaded before the first map. Below 837A9184
        std::vector<ScriptObject*> levels_to_unload;          // the Engine.LevelStreaming whose levels nobody needs any more. -31876:23900
        int32_t level_requests = 0;                           // 1: levels may be asked for at any time; 0: not while something is on its way in; -1: not at all. World + 660
        std::vector<ScriptObject*> subsystems; // in the order in which the engine looks through them
        ScriptObject* current = nullptr; // the level that new actors go to, unless their owner is in another
        bool ticked = false;       // which half of a tick it is, as actors note it (bTicked)
        bool bodies = false;       // there is a world of solid bodies
        std::shared_ptr<SolidBodies> solid; // and these are in it (solid_bodies.h)
        int32_t solid_scene = 0;   // its number
        std::vector<ScriptObject*> spare_bodies, spare_joints; // the Engine.RB_BodyInstance and RB_ConstraintInstance that are done with and used again
        std::unordered_map<const ScriptObject*, std::vector<std::pair<int32_t, int32_t>>> apart; // of an Engine.PhysicsAsset: which of its bodies ignore each other
        bool ticking = false;      // the world's actors are ticking now, or have just done so and what depends on them follows
        bool ticked_late = false;  // the latter
        // Who has their turn in one of the later groups of a frame (frame.h), as it was found while the frame went on
        struct Later
        {
            std::vector<ScriptObject*> actors, components;
        };
        std::array<Later, 4> later{};
        std::vector<ScriptObject*> made_meanwhile; // new actors, which get their first turn after the others of the group
        uint8_t tick_group = 0;    // the group that has its turn
        bool playing = false;      // this is the game, not an editor. 837A0FEC
        bool before_play = false;  // the world's actors have not begun to play yet: WorldInfo.bBegunPlay is off
        bool level_enters = false; // a level is on its way into the world just now. 837A0FF8
        uint32_t scene = 0;        // the renderer's number for this world
        bool audible = false;      // there is something that plays sounds
        SoundPlayer* sound_player = nullptr; // and this does (heard_sounds.h)
        std::vector<ScriptObject*> sounds; // the components that it plays
        CollisionTree tree;        // the components that others can run into
        std::unordered_map<const ScriptObject*, MeshShape> meshes;
        std::unordered_map<const ScriptObject*, std::vector<Vector>> brushes; // of an Engine.Model with polygons: all their corners
        std::unordered_map<const ScriptObject*, BrushTree> walls;             // the same: its planes
        std::unordered_map<const ScriptObject*, WallPart> wall_parts;         // of an Engine.ModelComponent
        std::unordered_map<const ScriptObject*, Ground> grounds;              // of an Engine.Terrain
        std::unordered_map<const ScriptObject*, GroundPart> ground_parts;     // of an Engine.TerrainComponent
        std::unordered_map<const ScriptObject*, Skeleton> skeletons;
        // What only the engine's own part of an object's file says that it uses: the pictures of a material, light maps and
        // shadow maps of what is in a level, the walls that a part of a level's walls shows
        std::unordered_map<const ScriptObject*, std::vector<ScriptObject*>> uses;
        ScriptObject* entities = nullptr;  // SHGame.ActorLists: what a person may use, hear or find
        ScriptObject* presence = nullptr;  // SHGame.RichPresenceManager, which says where in the game the player is
        ScriptObject* pickups = nullptr;   // SHGame.SHPickupsManager: what lies around and appears later
        ScriptObject* saves = nullptr;     // SHGame.SHGameSaveRegistrator: what a saved game will have in it
        bool saving = false;               // the whole game is being saved, not a level that is about to go. 837AC0A0
        std::map<std::pair<const ScriptObject*, int32_t>, std::u16string> setting_texts; // of the player's settings (player_settings.h) by number: those that are texts
        std::function<void(ScriptObject& settings)> load_settings;  // what was stored, if there is any
        std::vector<uint8_t> settings_to_read;                      // the players that wait for theirs
        std::function<void(ScriptObject& settings)> store_settings; // for the next time that the game is played; without it nobody keeps them
        // What saving a whole game needs besides (saving.h)
        struct SavedGames
        {
            struct Time
            {
                int32_t year = 0, month = 0, weekday = 0, day = 0, hour = 0, minute = 0, second = 0, millisecond = 0;
            };
            struct Part
            {
                int32_t kind = 0;
                std::u16string name;
                std::vector<std::byte> bytes;
            };
            std::vector<Part> parts;            // of the saved game that goes on: also those of levels that are not there now, as they were last
            int32_t branch = 1;                 // which of the player's ways through the game this is, 837CE514
            std::u16string branch_base;         // and the saved game with which it began
            uint32_t named = 0;                 // how many names were made, 83790144
            int32_t made = 0;                   // how many games were saved, 83790178
            std::function<Time()> now{};        // on the player's clock
            std::function<std::u16string()> owner{};                                               // who plays, as the console writes their number
            std::function<bool()> ready{};                                                         // whether there is somebody to save for, and room; without it there is
            std::function<void(const std::u16string& name, const std::vector<std::byte>&)> store{}; // keeps a file; without it nothing can be saved
            std::function<bool(const std::u16string& name)> is_own{};                               // whether that file was made by who plays; without it they all were
            std::function<bool()> stored{};                                                        // whether that is done; without it at once

            // And of one that is being loaded
            std::function<void(const std::u16string& name)> fetch{};    // asks for a file, for TakeSavedGame; without it nothing can be loaded
            std::function<void(const std::u16string& address)> go_to{}; // loads a map, once nothing is on its way in or out any more
            std::function<void(bool)> silence{};                        // stops all sounds that are heard, or all but those of the interface (Engine.AudioDevice, 8250AD70)
            std::optional<std::vector<std::byte>> levels, game;         // the parts that are not read yet. -31875:-6976, -6964
            std::vector<std::pair<ScriptName, int32_t>> returned;       // levels that have come back, and in how many frames their things are told. -31875:-6904
            std::vector<ScriptName> present;                            // levels that are there. -31875:-6864
            std::vector<std::u16string> areas;                          // the paths of those in which levels appear that are switched off. -31875:-6952
            int32_t asks_for_levels_in = 0, goes_on_in = 0;             // frames until the next steps. 8379016C, 83790168
            int32_t gives_up_in = 0;                                    // the same if the file is broken. 83790180
            bool broken = false;                                        // it was, and that is long enough ago for the player to be told. 837ACBBC
            bool given_up = false;                                      // nobody is signed in any more: back to the menu instead. 837AC04C
            bool changes_map = false;                                   // while the map is loaded nothing is kept of the old one. 83790188
            bool sign_is_there = false;                                 // the sign that says so was shown before the old levels go. 83790150
            bool check_achievements = false;                            // what was counted is as in a saved game. 837AB7D8
            std::u16string next_map;                                    // which one is on its way, 837CDDE4
        } saved{};
        // Films over the whole screen while something is loaded
        struct
        {
            std::function<bool(const std::u16string& film)> show;                   // whether one plays then; a name that nobody knows changes nothing
            std::function<bool(float after, bool to_the_end, bool at_once)> stop;   // whether one still plays
            // And one that level scripts show
            std::function<bool(const std::u16string& film, bool again, int32_t skipped, bool may_skip)> play; // whether one plays then
            std::function<void()> halt, go_on;
            std::function<bool()> plays;
            std::function<void(bool)> under_menu; // the main menu lies over it, or does no more. 82A09170
            std::function<void()> break_off;      // it ends as soon as the game is ready. Function 56, 82A08AD8
            std::function<void()> game_is_ready;  // it is no longer needed if it only waits for that. Function 120, 82A09C20
            std::function<bool(ScriptName key, bool pressed)> key; // whether that ends the film. 82A0ACC0
        } loading_films{};
        // The platform's own list of achievements for each player
        struct KnownAchievement
        {
            int32_t id = 0;
            std::u16string name, description, how;
            int32_t points = 0;
            bool secret = false, won_online = false, won = false;
        };
        struct
        {
            std::function<bool(uint8_t user, int32_t id)> give; // whether that works; without it nobody gets any
            std::function<std::vector<KnownAchievement>(uint8_t user)> known;
            struct Wait
            {
                uint8_t user;
                bool reads; // otherwise one is given
            };
            std::vector<Wait> waits; // what is done when the platform has its turn (FinishAchievements)
        } achievements{};
        ScriptObject* touched = nullptr;   // SHGame.SHInteractionEffectManager: what glows because it can be used
        ScriptObject* impacts = nullptr;   // SHGame.SHPhysEffectsManager: the sounds and sparks of things that fall and slide
        bool second_impact_sound = false;  // of an Engine.KActor: whether the first of its two is next. -31884:22048
        ScriptObject* animations = nullptr; // SHGame.PlayerAnimCache: which of the player's movements for things are loaded
        std::function<ScriptObject*(const std::u16string& name)> animations_in_memory; // an Engine.AnimSet with this name, if it is loaded
        std::unordered_map<const ScriptObject*, ScriptObject*> brought; // of a state of a person: the action whose animation sets it plays (AnimSetArrayPtr)
        struct
        {
            std::vector<int32_t> order;
            int32_t now = 0;
        } strikes{}; // numbers by which blows are chosen, 0x837CE020
        ScriptObject* surfaces = nullptr;  // SHGame.SHSemanticMaterial2Manager: what is heard and seen where something hits a surface
        ScriptObject* blows = nullptr;     // SHGame.MeleeAttackCache: how the weapons are formed that hands strike with
        ScriptObject* noises = nullptr;    // SHGame.SHSoundAnimNotifyManager: the sounds that belong to what somebody does
        ScriptName subtitle;        // the line under the picture that somebody says, 0x837CE2F0
        float healing = 0.0f;       // seconds since the player last got some health back, 0x837CFC44
        std::u16string menu_choice;     // the saved game that the player is asked about. -31875:-14192
        int32_t dialogs_made = 0;       // how many windows there were that ask the player something. -31884:23620
        std::vector<std::u16string> menu_languages; // that the main menu offers, in its order. -31875:-14204
        std::function<void(const std::u16string& package)> load_package_now; // 82A04650: one that must be there before anything else goes on; without it, it is
        std::function<bool(const std::u16string& name)> has_package; // whether the game has a package with this name; without it, it does
        enum class SignedIn : uint8_t { Nobody = 0, Here = 1, Online = 2 };
        std::array<SignedIn, 4> signed_in{ SignedIn::Here }; // whom the platform knows at each controller
        struct Profile { std::u16string name; uint64_t number = 0; };
        std::array<Profile, 4> profiles{ Profile{ u"User", 0xB13EBABEBABEBABEull } }; // and what it calls them: kernel_xam_user.cpp's own player
        std::function<bool(bool online)> show_sign_in; // the platform asks who plays; whether it does. Without it nobody is asked
        bool events_wait = true; // whether events of level scripts that come again keep to their ReTriggerDelay. 837375B4
        int32_t next_player = 0; // the number that the next player gets. -31884:22044
        int32_t solid_scenes = 1; // the number of the next world of solid bodies. 83731280
        MapAddress address{};    // of the map that is played. World + 220
        bool console_menu_open = false; // whether the console shows something of its own over the game. 837ABC5C
        float input_checked = 0.0f; // seconds since the player last did anything, or the inputs asked what kind of build this is. 837AC0B4
        ScriptObject* foot_steps = nullptr; // SHGame.SHPawnFootStepsManager: the traces of feet
        ScriptObject* lines = nullptr;     // the Engine.LineBatchComponent for lines that stay
        ScriptObject* brief_lines = nullptr; // and the one for those of a single frame
        ScriptObject* thoughts = nullptr;  // SHGameAI.SHAIManager, which keeps the artificial intelligence's objects
        ScriptObject* world = nullptr;     // the Engine.World itself
        ScriptObject* transient = nullptr; // the package of what is only there for the time being
        ScriptObject* audio = nullptr;     // Engine.AudioDevice, if there is one
        SoundMixer mixer;                  // and what it keeps besides
        std::vector<std::pair<std::u16string, ScriptObject*>> texts; // SHGame.LocalizedPackageInfo by name, in the order in which they are looked through
        std::u16string language = u"INT"; // the one they are in
        ScriptObject* text_manager = nullptr; // SHGame.LocalizationManager, to which they belong. 837AC01C
        struct Spot { float x, y, width, height; std::array<float, 4> colour; };
        // Paints the wounds of somebody anew: black, and on it these spots, added up. Without it nobody sees them.
        std::function<void(ScriptObject& picture, ScriptObject* spot, const std::vector<Spot>& spots)> paint_wounds;
        // Makes a picture black; and draws one into another, smeared to its sides and darker there. Texts over the screen use them; without them these texts stay as they are.
        std::function<void(ScriptObject& picture)> clear_picture;                                                                // 82C40B28
        std::function<void(ScriptObject& from, ScriptObject& to, float blur, float scale, float darkening)> blur_picture;      // 82C41078
        struct Smeared { ScriptObject *from, *to; float blur, scale, darkening; }; // without `to`, `from` becomes black
        std::vector<Smeared> smeared; // what of this waits for the next picture, as the renderer keeps it
        struct Wounded { ScriptObject *picture, *spot; std::vector<Spot> spots; };
        std::vector<Wounded> wounded; // and the wounds that wait for it
        bool death_is_shown = false; // since the player died, until somebody comes into the world or leaves it. 0x837ABE78
        bool healed = false; // whether the player of the next saved game that is loaded has all of their health, 0x837ABE7C
        std::shared_ptr<InterfaceFilms> films; // those of the interface (interface_films.h), once there are any
        std::function<void(ScriptObject& screen, float seconds)> show_notices; // function 292 of the notices, 82AE2D00: their film shows how they are now, seconds later
        // In place of OnScreen (crosshair.h), for tests
        std::function<std::optional<std::array<float, 2>>(const Vector& place)> where_on_screen;
        std::function<void(bool goes_on)> sounds_now;  // the sounds get a turn between two frames, as a screen that pauses the game comes or goes; whether the world goes on
        float notices_wait = 0;        // 0x837CFBDC: until short texts come again, once the bag is closed
        int32_t selected_thing = 0;    // 0x837AB420: in the player's bag, by its place
        struct // books.h, scenery.h
        {
            std::vector<PageAction> actions;     // that go on or wait, 0x837CC9AC
            int32_t last_action = 0;
            std::vector<std::pair<ScriptObject*, ScriptName>> related; // to the diary's active record: parts of it with a record each, 0x837CC8AC
            std::vector<ScriptName> hidden;      // the player's own meshes that are not seen behind an open book
            std::array<float, 2> pan{};          // where the player looks on it, in parts of the way. 0x837AB34C
            std::map<ScriptName, bool> sounds;   // that go on while the game waits, and what bIsUISound of theirs was. 82ABB730
            float since = 0;                     // a book that nobody looks at gets ready one content after the other: seconds since the last, 0x837CFBF0
            double last = 0;                     // when it was asked for the last time, 0x837CFBE8
            int32_t next = 0;                    // which content is next, 0x837CFBE0
        } books{};
        bool forgets_pressed_keys = false; // 0x837AAEDC: a puzzle got the player's keys, for which none are held yet
        bool lamp_before_puzzle = false;   // 0x837CFBD8: whether the player's lamp was on before a puzzle hid them
        int32_t quiet_for_screens = 0;                 // how many screens want the console's own music to be silent. 8373F870
        int32_t texts_on_the_way = 0; // how many of these are still being loaded
        // How the renderer showed a mesh with bones last: with which level of detail, and how large. Without it as if from near by and not at all.
        struct Seen
        {
            int32_t detail = 0;
            float size = 0.0f;
        };
        std::function<Seen(ScriptObject& component)> seen;
        std::shared_ptr<Faces> faces; // what moves faces, once there is any (face_meshes.h)
        float near_plane = 10.0f; // how close to the eye something may be to be drawn
        // The level's cameras that are asked for, each a step (SHGame.SeqAct_StaticCamera); the first one shows. 837CE210
        struct WaitingCamera
        {
            const ScriptObject* step;
            bool shows;
        };
        std::vector<WaitingCamera> cameras;
        // Of an area of the player's map, by its number: the marks in it, by theirs, and whether each has been shown. SHMapVolumeInfo.Components, which
        // the script has no way to read.
        using MapNumber = std::array<int32_t, 4>;
        std::map<MapNumber, std::vector<std::pair<MapNumber, int32_t>>> map_contents;
        // What the script has no way to read of the player's input. Of OurGameInput.InputAliases, for each of its sets: the keys that each name stands for
        // (AliasSets.Aliases). Of SHGame.SHInputAvatars: the picture for each thing to do (ActionAvatars).
        std::unordered_map<const ScriptObject*, std::vector<std::map<ScriptName, std::vector<ScriptName>>>> named_keys;
        std::unordered_map<const ScriptObject*, std::map<ScriptName, std::u16string>> action_pictures;
        std::unordered_map<const ScriptObject*, std::map<ScriptName, std::u16string>> key_pictures; // the same for each key (InputAvatars.Avatars)
        std::unordered_map<const ScriptObject*, std::shared_ptr<PlayerKeys>> player_keys; // player_keys.h, by OurGameInput.OurPlayerInput
        ScriptObject* followed = nullptr;  // the mark whose place says in which area the player is, if it isn't the player. 837AB3D4
        std::optional<float> map_time; // since the player's map was last brought up to date. 837D7720
        int32_t areas_wait = 0;     // for how many frames the areas of a level say nothing about which parts of the world are wanted (level_areas.h); -1 for ever. World + 668
        std::vector<ScriptObject*> streaming_areas; // the Engine.LevelStreamingVolume whose play has begun. -31875:-6876
        std::unordered_set<const ScriptObject*> levels_to_show; // that somebody waits to see, Level + 676
        bool clear_up = false;    // the game wants what nobody needs any more to be removed
        float unclean = 0.0f;     // seconds since that was done the last time. World + 400
        std::function<void(bool whole)> clean;          // does it (clearing.h); and whether the memory has to be free at once
        std::function<void(float seconds)> move_bodies; // something else that moves the solid bodies, instead of the world of their own
        std::function<bool()> loads;                    // whether something is on its way in, during which nothing is removed
        std::function<void(float seconds)> tick_services; // the platform's services have a turn in every frame, also while the world waits
        std::function<void(float seconds)> load_now;      // what is on its way in is waited for, but not longer than that
        std::vector<ScriptObject*> light_environments;    // those that are there, in the order in which they came. 837D4944
        int32_t light_environments_seen = 0;              // how many of them had a look whether the level has more light by now
        LightList still_lights, moving_lights; // what does not belong to one light environment; the first never change
        LightList strongest_points, strongest_spots; // the strongest ones of a level, which are in neither of those (Engine.DominantPointLightComponent, ...Spot...). World + 612, 564
        ScriptObject* strongest_sun = nullptr;       // Engine.DominantDirectionalLightComponent. World + 560
        std::unordered_map<const ScriptObject*, std::vector<uint16_t>> shadow_maps; // of strongest lights: how far each of them shines before it meets what never moves (DominantLightShadowMap)
        std::unordered_map<const ScriptObject*, Surroundings> surroundings; // of a light environment
        std::vector<std::u16string> own_light; // the packages, in small letters, whose stored light leaves out other packages' lights
        uint32_t light_seed = 0; // the engine's quick random numbers (NextFraction): when light environments look again, and all of particles. 837A0FC8
        std::unordered_map<const ScriptObject*, std::shared_ptr<Water>> waters; // of an Engine.FluidSurfaceComponent: its waves (water.h)
        std::vector<ScriptObject*> effects_to_show{}; // particle systems that have changed in this frame, for the renderer. -31884:-9976
        std::shared_ptr<Particles> particles{}; // of every Engine.ParticleSystemComponent; made when the first one starts
        std::unordered_map<const ScriptObject*, std::vector<ScriptObject*>> marks_on; // of a component: the marks that lie on it (PrimitiveComponent.DecalList)
        std::function<std::array<int32_t, 4>()> new_number{}; // for what is known by one, also in saved games; from the time if there is none here
        int32_t way_searches = 0, reach_searches = 0; // how often somebody has looked for a way: the points keep which search has seen them last. 83745CC8, 837CFC58
        std::unordered_map<const ScriptObject*, std::vector<ScriptObject*>> points_wanted; // of a rule of a search for a way: the points at its end that it has not come to (m_FreeNavpoints)
        std::unordered_map<const ScriptObject*, std::vector<std::pair<ScriptName, ScriptObject*>>> memories; // of an SHGameAI.SHAIServiceMemoryBase: what it keeps under which name (m_DataStore)
        int32_t controllers_made = 0;  // counts those who control somebody, in this world. World + 344
        int32_t marks_made = 10000; // counts the marks, so that a newer one lies on top. 0x8374560C
        std::unordered_map<const ScriptObject*, std::map<ScriptName, int32_t>> counted; // of an SHGame.SHPawn: how often each statistic counted it (m_Statistics)
        // Of all lamps and flames together: how they flicker (0x837CFC18 to 0x837D2050), and how the player's lamp follows a quick turn (0x837CFC0C to 0x837CFC14)
        struct Flicker
        {
            float since = 0.0f; // the last change, in seconds
            uint32_t count = 0;
            std::optional<float> range; // set once
        } lamp_flicker, flame_flicker;
        struct LampTurn
        {
            bool turns = false;
            int32_t last = 0; // yaw
            float time = 0.0f;
        } lamp_turn;
        bool game_was_loaded = false;   // the level goes on from a saved game. 837ABDF8
        bool chapter_was_chosen = false; // or was chosen from the list of chapters. 837ABD30
        // The way from one chapter to the next
        struct
        {
            int32_t entry = 0;              // where it is entered. 837ABD38
            bool arrives = false;           // the next one that is shown is entered there. 837ABD2C
            bool is_saved = false;          // the game that was saved on the way is being loaded. 837ABD34
            double since = 0;               // when it was left. 837ABD40
            std::function<double()> clock{}; // the seconds that the computer counts; without it its own
            bool comes = false;             // the map that was read last named one. 837AB7BC
            bool level_was_asked_for = false; // since then. Not in the original: see WatchForReadiness
        } chapter{};
        // What the engine does in each frame besides the world (engine_turn.h), and who does the rest of it
        struct
        {
            std::function<void(float seconds)> world;                // for comparisons: has a turn in place of the world and of the interface's films
            std::function<void(float seconds)> keys;                 // looks what has been pressed and moved, for player_keys.h. 829D6D58
            std::function<void()> still;                             // controllers stop shaking, as the next frame may take long. 829D6DC8
            std::function<void(float seconds, bool after)> services; // instead of those of the engine (subsystems.h), before the world and after it
            std::function<void(float seconds)> films;                // over the whole screen: they are drawn. 82A095A0
            std::function<void()> draw;                              // the frame. 8251F4C0
            std::function<bool()> window_is_open;                    // without it there is one
            std::function<float()> work;                             // how many seconds the last frame took, without waiting for the screen
            float least_rate = 30.0f;                                // Engine.Client.MinDesiredFrameRate
            bool ends = false;                                       // the window is closed. 8379878C
            int32_t saves_on_their_way = 0;                          // 837AB04C
            float save_shows = 0.0f;                                 // seconds for which a loading film still says that the game is saved. 837AB7CC
            std::pair<std::u16string, uint8_t> travels_later;        // where to when the game is saved, 837AB7C0
            // When the game can begin after its levels were loaded
            std::optional<bool> watches;     // whether anybody looks for that; the settings say so. 837D7764
            float ready_in = 0.0f;           // 837CFC34
            float stays_hidden = 0.0f;       // seconds until a level that is there and not shown is taken as it is. 837CFC30
            float looks_in = 0.0f;           // 837CFC38
            bool loaded_is_enough = false;   // 837CFC2C
            int32_t last_level = 0;          // how far the level was that was looked at last. 837AAE54
        } turn;
        // What the points of a mesh have for whoever it is of (socket_effects.h), by the SHGame.SocketDataInstanceComponent that holds it
        struct SocketEffect
        {
            ScriptObject *what = nullptr, *mesh = nullptr; // an SHGame.SocketData_ParticleSoundEffect
            ScriptName socket;
            bool ticks = false;
            float delay = 0.0f; // until it starts again
            ScriptObject *sparks = nullptr, *sound = nullptr;
            bool keeps_sounding = false;
            // Of a lamp (SHGame.SocketData_Light), whose `delay` is the time until it goes on or off
            struct Lamp
            {
                ScriptObject *light = nullptr, *around = nullptr;
                bool on = false;
                float rate = 0.0f, level = 0.0f; // how fast it gets brighter, and how bright it is
            };
            std::optional<Lamp> lamp{};
        };
        std::unordered_map<const ScriptObject*, std::vector<SocketEffect>> socket_effects;
        uint64_t bone_meshes_loaded = 1; // 83737508: by its number a set of animations knows again a mesh with bones that it has met
        std::vector<ScriptObject*> drawn_before_interface; // the Core.Components that draw themselves on the screen under the interface's films. 837A931C + 8
        std::vector<ScriptObject*> drawn_in_view;          // the others, which are drawn with the scene. 837A931C + 32
        std::vector<ScriptObject*> heard;  // the Engine.AudioComponents whose sounds are played at this moment
        bool lamp_was_on = false; // when a script switched the player's lamp off. 837CFC40
        int32_t search = 0; // counts how often animation trees were searched, so that a node knows whether it was looked at
    };

    // Time passes for an actor (function 380) while the game is not paused; false if it is not the actor's turn.
    bool TickActor(ScriptMachine& machine, EngineState& state, ScriptObject& actor, float seconds);

    // 826C4F60 (function 256 of an actor): what its state's code waits for, and the code itself.
    void RunState(ScriptMachine& machine, ScriptObject& actor, float seconds);

    // Runs the steps of a level's event graph that are due, and of those inside it.
    void UpdateSequence(ScriptMachine& machine, EngineState& state, ScriptObject& graph, float seconds);

    // What nobody needs any more is to go soon: only what has ended already, or everything that nothing refers to. Part of 825A8768
    void ClearUp(ScriptMachine& machine, EngineState& state, bool all = true);

    // `state` must outlive the machine.
    void RegisterEngineFunctions(ScriptMachine& machine, EngineState& state);
}
