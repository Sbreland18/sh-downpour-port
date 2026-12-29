#pragma once
// What the files about the player's camera (player_camera.h) have in common: the way it looks (SHGame.CameraMode), the paths it can follow and
// the films that move it.

#include "aims.h"
#include "films.h"
#include "player_camera.h"
#include "scalar_math.h"
#include "sequences.h"

#include <cmath>
#include <vector>

namespace Native::CameraParts
{
    using namespace Steps;

    constexpr double kNothing = 0x1.5798ee2308c3ap-27; // 1e-8
    constexpr float kUnits = 0x1.6c16c2p+7f;           // 65,536 / 360
    constexpr float kDegrees = 0x1.68p-8f;             // 360 / 65,536
    constexpr float kFar = 0x1.ff933cp+127f;

    // 823438B8: each angle within half a turn of 0
    inline Rotator Near(const Rotator& r)
    {
        const auto one = [](int32_t a) { return int32_t(int16_t(uint16_t(uint32_t(a)))); };
        return { one(r.pitch), one(r.yaw), one(r.roll) };
    }
    inline int32_t Plus(int32_t a, int32_t b) { return int32_t(uint32_t(a) + uint32_t(b)); }
    inline Rotator Plus(const Rotator& a, const Rotator& b) { return { Plus(a.pitch, b.pitch), Plus(a.yaw, b.yaw), Plus(a.roll, b.roll) }; }
    inline Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }

    // The sums' order differs from place to place in the original.
    inline float SquareXzy(const Vector& v) { return MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y)); }

    Matrix Identity();
    inline Vector Origin(const Matrix& a) { return { a.m[3][0], a.m[3][1], a.m[3][2] }; }
    Vector FromPlayer(const Matrix& a, const Vector& v); // from the player's space to the world's

    ScriptObject* PawnOf(ScriptMachine& m, ScriptObject& camera);
    ScriptObject& CameraOf(ScriptMachine& m, ScriptObject& mode);
    const ScriptObject* ClassOf(ScriptMachine& m, ScriptObject& o);
    ScriptObject* ClassNamed(ScriptMachine& m, const char16_t* path);
    bool Counts(ScriptMachine& m, ScriptObject& mode, const ScriptObject* cls); // 82B4A180: whether a mode is of a class, or a variant of one

    void PlaceEye(ScriptMachine& m, ScriptObject& mode);                      // function 368: from where to where a mode looks, as the player's place sees it
    void CutTo(ScriptMachine& m, ScriptObject& camera, ScriptObject& mode);   // the sticks are for a new view
    Matrix DyingBone(ScriptMachine& m, EngineState& state, ScriptObject& mode); // 82B4C7A0

    // Along a path: a track of points and turns, which may be relative to an actor.
    struct Path
    {
        ScriptMachine& m;
        ScriptObject &mode, &track;

        int32_t Count() const { return CameraPoints(m, track); }                       // 825E6428
        float Time(int32_t i) const { return CameraPointTime(m, track, i); }           // 82B432B0
        Vector Point(int32_t i) const { return InWorld(CameraPoint(m, track, i)); }    // 82B4F818
        Vector At(float time) const { return InWorld(AlongCamera(m, track, time)); }   // 82B4F498
        Rotator TurnedAt(float time) const;                                            // 82B4F598
        Vector InWorld(const Vector& v) const;
    };
    Vector TargetOf(ScriptMachine& m, ScriptObject& mode); // function 384: the point of the player that a path's camera looks at. 82B4F168
    ScriptObject* TrackOf(ScriptMachine& m, ScriptObject& mode, const char16_t* which); // 82B3E050, 82B3E0E0: the track of a path's group

    // 82B50340: a place on a path counts if it is closer to a distance from `centre` than the best one
    struct Best
    {
        Vector at;
        int32_t segment = -1;
        void Try(const Vector& place, const Vector& centre, int32_t i, float distance);
    };
    Best BeginCurve(const Path& path, const Vector& start);       // 82B503E0: the place on a path at the wanted distance from the player
    float TimeAt(const Path& path, int32_t i, const Vector& at); // 82B4F920: when a film along the path is at a place between two points
    struct Moment
    {
        float time;
        ScriptName name;
    };
    std::vector<Moment> MomentsOf(ScriptMachine& m, ScriptObject& path); // 82B3E170: the moments of a path's first track of events
    // 82B513B0: of the points with a moment, the nearest that is at least the wanted distance away; the farthest if none is
    Best BeginPoints(const Path& path, const std::vector<Moment>& moments, const Vector& start);
    float TimeClosest(const Path& path, const Vector& at);                                        // 82B51C60: when a path is closest to a place
    Rotator Limited(ScriptMachine& m, ScriptObject& mode, const Rotator& from, const Rotator& to); // 82B4F328: as `to` as a path's limits allow, seen from `from`

    // 82B46128: some of a list of what the camera fades between leave
    void Drop(ScriptMachine& m, EngineState& state, ScriptObject& camera, const char16_t* list, int32_t first, int32_t count);

    void Stop(ScriptMachine& m, EngineState& state, ScriptObject& film, bool at_once); // 8251D800
    // 82B48918: how strong the shaking is where the player is
    struct Strength
    {
        float scale = 1.0f, rate = 1.0f;
        uint8_t left, right;
    };
    Strength StrengthOf(ScriptMachine& m, ScriptObject& camera);

    // What a camera shows
    struct View
    {
        Vector at;
        Rotator turned;
        float fov = 0.0f;
    };

    View EyesOf(ScriptMachine& m, ScriptObject& actor); // 82B922A8: from where and to where an actor looks; not how wide

    // 82B44F60, camera_turns.cpp: one sound of a level's camera begins unless it plays, and the other one ends
    void Heard(ScriptMachine& m, EngineState& state, ScriptObject& actor, int32_t way, const char16_t* more, const char16_t* less);

    // camera_views.cpp
    struct Look : View // function 308 of a mode
    {
        Vector target; // what it shows
    };
    Look LookBy(ScriptMachine& m, EngineState& state, ScriptObject& mode, float seconds);
    float AnimatedWidth(ScriptMachine& m, ScriptObject& mode, float seconds, bool goes_on); // function 372, 82B4A060
    bool KeepClear(ScriptMachine& m, EngineState& state, ScriptObject& mode, const Vector& target, Vector& at); // function 316: closer to the target if something is in the way
    bool KeepsClear(ScriptMachine& m, ScriptObject& mode);  // function 336: whether it does that
    bool ForItself(ScriptMachine& m, ScriptObject& mode);   // function 340: paths and level cameras do not count
    bool ShiftsBody(ScriptMachine& m, ScriptObject& mode);  // function 348: a body too close to the eye is drawn farther away
    bool KeepsDistance(ScriptMachine& m, ScriptObject& mode); // function 356
    bool ShowsDeath(ScriptMachine& m, ScriptObject& mode);  // function 328

    // camera_frame.cpp
    View LookThroughLevel(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds); // function 892 of an SHGame.SHCameraActor: 82B443C0
    void UpdateFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds, bool jump); // 8251D328
    void ApplyModifiers(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& view); // 8251AEB0
    void UpdateView(ScriptMachine& m, EngineState& state, ScriptObject& camera, const Members& out, float seconds); // function 960: 82B46D20
}
