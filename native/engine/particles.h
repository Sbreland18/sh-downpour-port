#pragma once
// Particles: small pictures or meshes that an effect (Engine.ParticleSystemComponent) throws out and moves. An effect has an emitter for each
// Engine.ParticleEmitter of its Engine.ParticleSystem; the rules of a particle's life are Engine.ParticleModule objects.

#include "particle_numbers.h"

#include <array>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Native
{
    // How a particle circles around its place. Engine.ParticleModuleOrbit
    struct ParticleOrbit
    {
        Vector start, offset;       // as it was when the particle began, and now
        Vector turned;              // in turns, as the two below
        Vector start_rate, rate;    // each second
        Vector before;              // the offset that was drawn last
    };
    // Which of a picture's parts a particle shows, in parts of the whole picture.
    struct ParticleImages
    {
        float changed = 0; // when a random one was last chosen
        float across = 0, down = 0;
        float blend = 0;   // how much there is of the next one
        float next_across = 0, next_down = 0;
        bool operator==(const ParticleImages&) const = default;
    };
    struct ParticleMovie
    {
        float time = 0; // since the picture last changed
        int32_t image = 0;
    };

    // What a modifier changes of one end of a beam: its place, the way it leaves, and how strongly it does.
    struct BeamChange
    {
        struct Kind
        {
            bool changes = false, scales = false; // by what is added, or multiplied
        };
        Kind place_kind, way_kind, strength_kind;
        Vector place, way;
        float strength = 0;
    };
    // A particle that is a line from one place to another
    struct ParticleBeam
    {
        Vector source, source_way;
        float source_strength = 0;
        Vector target, target_way;
        float target_strength = 0;
        bool arrived = false;              // its front has come to the end
        int32_t most_noise = 0;            // how many places tremble between the ends
        int32_t bends = 0;                 // how many of `points` are used
        Vector way;                        // from end to end, of length 1
        float step = 0;                    // how long each part is
        int32_t steps = 0;                 // how many parts can be seen, and how much of the next one
        float part = 0;
        int32_t triangles = 0;
        std::vector<Vector> points;
        float noise_time = 0, noise_step = 0;
        std::vector<Vector> noise, next_noise;
        std::vector<float> taper;          // how wide it is from end to end
        float noise_scale = 0;
        BeamChange source_change, target_change;
    };

    // A particle that is a point of a trail (particle_trails.cpp)
    struct ParticleTrail
    {
        enum Part : uint8_t { Loose, Dead, Middle, Start, End }; // Dead: the start of one that nothing is put before any more
        Part part = Loose;
        int32_t number = -1, previous = -1, next = -1; // its own number, and those of the newer and the older point
        int32_t triangles = 0;
        float time = 0;            // when it was made, on the clock of the trail
        float back = 0;            // how long before the end of that step
        float tile = 0;            // how often the picture was repeated up to here
        bool between = false;      // put between two others
        uint8_t pictured = 1;      // how many points are drawn from here to the next
        Vector slope, up;
    };
    struct Particle
    {
        enum Flags : uint32_t { kFrozen = 1, kStaysThere = 4, kDoesNotTurn = 8 };

        Vector old_place;
        float age = 0;           // 1 at the end of its life
        Vector place;
        float over_life = 0;     // 1 / how long it lives
        Vector start_velocity;
        float turned = 0;
        Vector velocity;
        float start_spin = 0;
        Vector start_size;
        float spin = 0;
        Vector size;
        uint32_t flags = 0;
        std::array<float, 4> colour{}, start_colour{};

        ParticleImages images;
        Vector mesh_turned, mesh_spin, mesh_start_spin; // degrees
        int32_t mesh_number = 0;                        // how many there were before it
        std::array<float, 4> parameters{};              // for its material

        // For each rule of these kinds
        std::vector<ParticleOrbit> orbits;
        std::vector<Vector> pushes;        // accelerations that never change
        std::vector<float> clocks;         // of the sizes that depend on time
        std::vector<ParticleMovie> movies;

        std::optional<ParticleBeam> beam;
        std::optional<ParticleTrail> trail;
    };

    // The space that particles take, in their own space or the world's.
    struct Extremes
    {
        Vector low, high;
        bool any = false;
        void Add(const Vector& v);
        void Add(const Extremes& other);          // 823D46D8
        Extremes In(const Matrix& to) const;      // 8234FBF0
        bool Holds(const Vector& v) const;        // 82463CF8: not for one on a side
    };

    // The rules of beams that count, for one level of detail. Engine.ParticleModuleTypeDataBeam2, BeamSource and so on
    struct BeamRules
    {
        ScriptObject *type = nullptr, *source = nullptr, *target = nullptr, *noise = nullptr, *source_change = nullptr, *target_change = nullptr;
    };
    struct EmitterBeams : BeamRules
    {
        std::vector<BeamRules> rules; // for each level of detail
        uint8_t method = 0;
        int32_t most = 0;
        // What scripts set, for each beam
        std::vector<Vector> sources, source_ways, targets, target_ways;
        std::vector<float> source_strengths, target_strengths;
        ScriptObject *source_actor = nullptr, *target_actor = nullptr;
    };

    struct TrailPoint // of what draws a trail
    {
        Vector place, up, way;
        Quaternion turn{ 0, 0, 0, 1 };
        float strength = 0;
    };
    struct Emitter;
    struct EmitterTrail
    {
        ScriptObject *type = nullptr, *source = nullptr; // its rules
        ScriptObject* source_actor = nullptr;            // what draws it: an actor, or a particle of another emitter
        Emitter* source_emitter = nullptr;
        int32_t chosen = -1, choices = -1;               // which particle
        float source_age = 0, source_age_before = 0;
        TrailPoint now, before;
        float time = 0, spawned = 0, last_turn = 0, length = 0;
        int32_t numbers = 0;
        bool older = false;    // of the older kind, Engine.ParticleModuleTypeDataTrail2: a point comes only when the effect has moved
        bool flat = false;     // its points have no slope
        Vector from;           // where the older kind drew last, and how far the effect went since the last point
        float travelled = 0;
    };
    struct TrailStep // while new points are made
    {
        int32_t start = -1;
        Vector up;
    };

    struct Emitter
    {
        ScriptObject* rules = nullptr;     // Engine.ParticleEmitter
        ScriptObject* effect = nullptr;    // Engine.ParticleSystemComponent
        ScriptObject* detail = nullptr;    // the Engine.ParticleLODLevel that counts now, and its number
        int32_t detail_level = 0;
        bool ends_when_stopped = false, ends_when_done = false, halted = false;
        bool has_images = false, has_parameters = false;

        std::vector<Particle> particles;
        int32_t room = 0;                  // how many there may be before it must grow
        float unspawned = 0;               // the part of a particle that is left over from the last frame
        float seconds = 0, time = 0;       // since it began, and since its present round did
        float duration = 0, delay = 0;
        std::vector<float> durations;      // of a round, for each level of detail
        std::vector<std::vector<bool>> burst; // for each level of detail: which of its bursts have been
        int32_t rounds = 0;
        int32_t sort_mode = 0;
        Vector place, old_place;
        Extremes bounds;
        bool changed = false;              // what is drawn must be brought up to date
        ScriptObject* material = nullptr;
        ScriptObject* axis_lock = nullptr; // Engine.ParticleModuleOrientationAxisLock

        // Only of meshes
        ScriptObject* mesh = nullptr;      // Engine.ParticleModuleTypeDataMesh
        bool mesh_turns = false;
        int32_t meshes = 0;                // made so far
        std::vector<ScriptObject*> mesh_materials;

        EmitterBeams beams;                // only of beams: its `type` is null for all others
        EmitterTrail trail;                // the same for trails

        std::unordered_map<const ScriptObject*, int32_t> places; // of a rule of the finest level: which of its kind it is
        size_t orbits = 0, pushes = 0, clocks = 0, movies = 0;   // how many there are of each kind
        std::unordered_map<const ScriptObject*, int32_t> counters; // of rules that take the particles of another emitter in turn
    };

    struct Particles
    {
        std::unordered_map<const ObjectType*, int> kinds; // KindAmong
        // An effect's emitters; empty where the effect has none for a place in the list
        std::unordered_map<const ScriptObject*, std::vector<std::unique_ptr<Emitter>>> emitters;
        std::unordered_map<const ScriptObject*, float> seen_from; // how far away an effect was when it was last drawn; whoever draws sets it
    };
    Particles& ParticlesOf(EngineState& state);

    // What a script told an effect, by name (Engine.ParticleSystemComponent.InstanceParameters)
    struct EffectParameter
    {
        enum class Kind : uint8_t { None, Number, Vector, Colour, Actor, Material }; // EParticleSysParamType
        float number = 0;
        Vector vector;
        std::array<uint8_t, 4> colour{}; // blue, green, red, alpha
        ScriptObject* object = nullptr;
    };
    bool FindParameter(ScriptMachine& m, ScriptObject& effect, ScriptName name, EffectParameter::Kind kind, EffectParameter& found); // `kind` None: of any

    ScriptObject* ObjectIn(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t i); // from a list of objects; null outside it

    // Rules (particle_rules.cpp)
    ScriptObject& DetailOf(ScriptMachine& m, EngineState& state, Emitter& e); // 8243E9F0
    void PlaceRules(ScriptMachine& m, EngineState& state, Emitter& e);        // finds out what each particle needs room for
    bool TurnsMeshes(ScriptMachine& m, EngineState& state, ScriptObject& rule); // function 380
    void ApplyAtStart(ScriptMachine& m, EngineState& state, Emitter& e, ScriptObject& rule, const ScriptObject* finest, Particle& p, float time); // function 284
    void ApplyInTime(ScriptMachine& m, EngineState& state, Emitter& e, ScriptObject& rule, const ScriptObject* finest, float seconds);            // function 288
    void KillParticle(Emitter& e, size_t i);                                  // 8286D508

    // Beams (particle_beams.cpp)
    void PrepareBeams(ScriptMachine& m, Emitter& e);
    void FindBeamRules(ScriptMachine& m, Emitter& e);
    void ChooseBeamRules(Emitter& e, int32_t level);
    void MakeBeam(ScriptMachine& m, EngineState& state, Emitter& e, Particle& p, bool thrown);
    void GoOnWithBeams(ScriptMachine& m, EngineState& state, Emitter& e, float seconds);
    void MoveBeams(ScriptMachine& m, EngineState& state, Emitter& e, const Vector& scale, float seconds);

    void ForgetRule(ScriptMachine& m, ScriptObject& detail, const char16_t* list, const ScriptObject* rule); // takes it out of a list of rules

    // Trails (particle_trails.cpp)
    void PrepareTrail(ScriptMachine& m, EngineState& state, Emitter& e);
    void FindTrailRules(ScriptMachine& m, Emitter& e);
    void FollowSource(ScriptMachine& m, EngineState& state, Emitter& e, bool first);
    void KillTrail(ScriptMachine& m, EngineState& state, Emitter& e);
    void PrepareOlderTrail(ScriptMachine& m, Emitter& e);
    void FollowEffect(ScriptMachine& m, Emitter& e);
    void TieToOlderTrail(ScriptMachine& m, Emitter& e, bool first); // the newest particle
    void KillOldest(Emitter& e, int32_t count);
    TrailStep BeginTrailStep(ScriptMachine& m, Emitter& e);
    void TieToTrail(ScriptMachine& m, Emitter& e, TrailStep& step, float back, float into, float seconds); // the newest particle
    void MoveTrail(ScriptMachine& m, EngineState& state, Emitter& e, const Vector& scale, float seconds);
    void EndTrail(ScriptMachine& m, Emitter& e);

    // Emitters (particle_emitters.cpp)
    void MakeEmitter(ScriptMachine& m, EngineState& state, Emitter& e, ScriptObject& rules, ScriptObject& effect); // function 16
    void BeginEmitter(ScriptMachine& m, EngineState& state, Emitter& e);                          // function 20
    void SetDurations(ScriptMachine& m, Emitter& e);                          // 8286D768
    void TickEmitter(ScriptMachine& m, EngineState& state, Emitter& e, float seconds, bool stop); // function 28
    void SetDetail(ScriptMachine& m, Emitter& e, int32_t level, bool whole);                      // function 56
    void ForgetBursts(Emitter& e);                                                                // function 88, 8286B410: they come again
    void RewindEmitter(Emitter& e);                                                               // function 60
    void ForceSpawn(ScriptMachine& m, EngineState& state, Emitter& e, float seconds, int32_t count, int32_t burst, const Vector& place, const Vector& velocity); // function 116
    bool IsDone(ScriptMachine& m, EngineState& state, Emitter& e);                                // function 124

    // Whole effects, each an Engine.ParticleSystemComponent (particle_systems.cpp)
    bool EffectHasEnded(ScriptMachine& m, EngineState& state, ScriptObject& effect);                              // 828AC558
    void ActivateEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect, bool just_attached);          // 828ABDE8
    void SetEffectActive(ScriptMachine& m, EngineState& state, ScriptObject& effect, bool yes);                   // 828AC288
    void DeactivateEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect);                            // 828AC190: no new particles
    void StopEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect, bool empty);                      // 828AB9F8: nothing of it is there until it begins again. `empty`: it has no emitters any more
    void SetEffectTemplate(ScriptMachine& m, EngineState& state, ScriptObject& effect, ScriptObject* system);     // 828ABC20
    void SetEffectNumber(ScriptMachine& m, ScriptObject& effect, ScriptName name, float value);                   // 828AD578
    void ResetEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect);                                 // 828AC2E8: as when it was made
    void KillParticles(ScriptMachine& m, EngineState& state, ScriptObject& effect);                               // 828AE5D0
    void RewindEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect);                                // function 644
    int32_t DetailFrom(ScriptMachine& m, const EngineState& state, ScriptObject& effect, const Vector& place);    // function 688
    void SetEffectDetail(ScriptMachine& m, EngineState& state, ScriptObject& effect, int32_t level);              // 828AD408
    void TickEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect, float seconds);                   // 828AAA08

    void ShowEffects(ScriptMachine& m, EngineState& state); // 82869660: at the end of a frame the renderer gets what has changed

    // What is special about an effect that enters the world, moves in it, leaves it or is measured (components.cpp)
    bool BeforeEffectEnters(ScriptMachine& m, EngineState& state, ScriptObject& effect); // whether its light must enter too
    void AfterEffectEntered(ScriptMachine& m, EngineState& state, ScriptObject& effect, bool with_light);
    void DrawEffect(ScriptMachine& m, EngineState& state, ScriptObject& effect);         // from now on, if there is anything to see
    void BeforeEffectLeaves(ScriptMachine& m, EngineState& state, ScriptObject& effect);
    MeshBounds MeasureBox(const Members& box, const Matrix& place); // around a box that is somewhere: 8234FBF0, 823D4C38
    MeshBounds MeasureEffect(ScriptMachine& m, const EngineState& state, ScriptObject& effect);

    // From a pool (Engine.EmitterPool), where they are again when they are over. Null if the pool gives none.
    ScriptObject* SpawnEffect(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, const Vector& place, const Rotator& rotation);
    ScriptObject* SpawnEffectOn(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, const Vector& place, const Rotator& rotation, ScriptObject* actor, bool relative);
    ScriptObject* SpawnEffectOnMesh(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, const Vector& place, const Rotator& rotation, ScriptObject* mesh, ScriptName name, bool socket);
    void EmptyEffectPool(ScriptMachine& m, EngineState& state, ScriptObject& pool); // 82BA1280: those that rest in it forget what they showed last
    void TickEffectPool(ScriptMachine& m, EngineState& state, ScriptObject& pool, float seconds);
    void SetEmitterTemplate(ScriptMachine& m, EngineState& state, ScriptObject& emitter, ScriptObject* system, bool ends); // of an Engine.Emitter
    void RegisterParticles(ScriptMachine& machine, EngineState& state);
}
