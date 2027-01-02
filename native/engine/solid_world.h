#pragma once
// Solid bodies that push each other, fall and rest: what the original leaves to PhysX. Here Jolt Physics does it, so what moves freely does
// not move exactly as in the original; what each body is made of and whom it meets is the same. All sizes are the game's own (50 to a metre).
// It knows nothing of the game's objects (solid_bodies.h does).

#include "vector_math.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace Native
{
    // What a body is made of, in the space of the body.
    struct SolidShape
    {
        struct Ball
        {
            Vector centre;
            float radius = 0;
        };
        struct Block
        {
            Matrix place; // without scale
            Vector extent; // half sizes
        };
        struct Capsule
        {
            Matrix place; // along its Z axis
            float radius = 0, length = 0; // the length is without the round ends
        };
        using Hull = std::vector<Vector>; // the smallest convex body around these
        // For bodies that nothing moves but the game itself
        struct Triangles
        {
            std::vector<Vector> points;
            std::vector<uint32_t> corners; // a, b and c for each; (b - a) x (c - a) points outwards
        };
        std::vector<Ball> balls;
        std::vector<Block> blocks;
        std::vector<Capsule> capsules;
        std::vector<Hull> hulls;
        Triangles triangles;
        bool Empty() const { return balls.empty() && blocks.empty() && capsules.empty() && hulls.empty() && triangles.corners.empty(); }
    };

    struct SolidBody
    {
        SolidShape shape;
        Matrix place; // without scale
        enum class Kind : uint8_t
        {
            Still,   // for ever
            Led,     // goes where it is told, and pushes others
            Free
        } kind = Kind::Still;
        // Two bodies meet when one of them is of a kind that the other wants to meet; it need not be mutual. 830EF108 and 8313DBB0.
        uint32_t is = 0, meets = 0;
        bool solid = true;         // else nothing meets it
        bool ghost = false;        // is met, but pushes nothing
        bool fast = false;         // looks for others along its way
        bool awake = true;
        float friction = 0, bounce = 0;
        float density = 1, mass_scale = 1; // the mass is (density x volume in cubic metres, with a skin of 25 mm) to the power of 0.75, times the scale: 8277C5B0
        float mass = 0;            // instead of that, if it is not 0
        float linear_damping = 0, angular_damping = 0;
        Vector mass_centre;        // how far its centre of mass is from where the shape has it
        Vector velocity, spin;
        uint32_t family = 0, member = 0; // bodies of one family may ignore each other (Ignore)
    };

    // What holds two bodies together
    struct SolidJoint
    {
        struct End
        {
            Vector place;       // as its body sees it, or in the world if there is no body
            Vector along, side; // the axis around which it twists, and one across it; both of length 1
        } first, second;
        // How far the first may be from where the second holds it. None: as far as it likes. 0: not at all.
        std::optional<float> way_along, way_side, way_other; // along the three axes of the second
        std::optional<float> twist, swing_side, swing_other; // radians: around the axis itself, around `side`, and around the third axis
    };
    // Turns the first towards a goal, and takes it there, as a spring does
    struct SolidDrive
    {
        bool twist = false, swing = false, way = false;
        float spring = 0, damping = 0, most = 0; // 0 is without end
        float way_spring = 0, way_damping = 0;
    };

    // Keeps the first going at a speed, as the second sees it: along the first two axes of the joint, and around the third
    struct SolidPace
    {
        std::optional<float> along, side, turn; // units and radians in a second; none: nothing drives it that way
        float most = 0;                         // force in newtons, or as much around the axis
    };

    // A cloth of triangles. Its corners run into bodies, but push none.
    struct SolidCloth
    {
        std::vector<Vector> points;    // in the world; the cloth wants to keep the lengths between them
        std::vector<uint32_t> corners; // three for each triangle
        uint32_t is = 0, meets = 0;    // as a body's
        float stretch = 1;             // how much of a wrong length each of its turns corrects, up to 1
        float thickness = 0;           // how far it stays from bodies
        float density = 1;             // kilograms in a square metre
        float friction = 0;
        int32_t turns = 5;             // in each step
    };

    // Two bodies that touched in the last step, once for each side of them that did
    struct SolidContact
    {
        uint32_t first = 0, second = 0;
        std::vector<Vector> places;
        Vector normal;   // from the second to the first
        float depth = 0; // how far they were in each other; less than nothing if they were only about to meet
    };

    class SolidWorld
    {
    public:
        using Id = uint32_t; // 0 is none

        SolidWorld();
        ~SolidWorld();
        SolidWorld(const SolidWorld&) = delete;
        SolidWorld& operator=(const SolidWorld&) = delete;

        std::optional<Id> Add(const SolidBody& body); // none if there is no body to be made of the shape
        void Remove(Id id);
        bool Has(Id id) const;
        size_t Count() const;
        void Ignore(uint32_t family, uint32_t a, uint32_t b, bool ignore = true);
        void Forget(uint32_t family); // which of them ignore each other
        void IgnoreBodies(Id a, Id b, bool ignore = true); // any two, until one of them ends
        void SetKind(Id id, uint32_t is, uint32_t meets);
        std::pair<uint32_t, uint32_t> KindOf(Id id) const; // the two
        void SetSolid(Id id, bool solid); // or nothing meets it, whatever it is
        bool IsSolid(Id id) const;

        Matrix PlaceOf(Id id) const;
        void Put(Id id, const Matrix& place);  // at once
        void Lead(Id id, const Matrix& place); // there by the end of the next step, pushing what is in the way; for one that is led
        std::optional<Matrix> GoalOf(Id id) const; // where it is led to in the next step
        void SetGhost(Id id, bool ghost);      // still met, but pushes nothing any more
        bool IsGhost(Id id) const;
        void SetFast(Id id, bool fast);        // looks for others along its way
        void SetDamping(Id id, float linear, float angular);
        bool IsFast(Id id) const;
        void SetFree(Id id, bool free);        // or led; not for one that is still. It goes on as fast as it was led in the last step
        bool IsFree(Id id) const;
        bool IsStill(Id id) const; // for ever
        bool IsAwake(Id id) const;
        void Wake(Id id, bool awake = true);
        Vector CentreOf(Id id) const; // of its mass, in the world
        float MassOf(Id id) const;
        Vector VelocityOf(Id id) const; // of one that is led: in the last step
        Vector SpinOf(Id id) const; // radians in a second
        void SetVelocity(Id id, const Vector& velocity, const Vector& spin);
        // A sudden push, in mass times speed; at a place in the world or on the centre of mass.
        void Push(Id id, const Vector& impulse, const std::optional<Vector>& place = {});
        void PushOn(Id id, const Vector& newtons, const Vector& place); // all through the next step
        void TurnOn(Id id, const Vector& newton_metres);              // the same around its centre
        std::pair<Vector, Vector> ForcesOn(Id id) const; // in newtons, and how they turn it around its centre of mass, in newton metres
        Vector SpeedAt(Id id, const Vector& place) const;               // how fast the part of it moves that is there

        // Two bodies that are held together, also if the game leads one or both; 0 is the world itself. A joint ends with either body.
        Id Join(Id first, Id second, const SolidJoint& joint);
        void Part(Id joint);
        bool AreJoined(Id joint) const;
        size_t Joints() const;
        void SetDrive(Id joint, const SolidDrive& drive);
        void SetGoal(Id joint, const Quaternion& turn, const Vector& way = {}); // of the first, as the second sees it
        Quaternion BendOf(Id joint) const;              // the same, as it is now
        void SetPace(Id joint, const SolidPace& pace);  // instead of a drive

        // One more block on a body, as the body sees it: others meet it, but it weighs nothing. One at a time.
        void AddBlock(Id id, const SolidShape::Block& block);
        void TakeBlock(Id id);
        bool HasBlock(Id id) const;

        // Cloths have numbers of their own. One sleeps until a corner of it is held, or something that moves comes near.
        std::optional<Id> AddCloth(const SolidCloth& cloth); // none if there is nothing to be made
        void RemoveCloth(Id id);
        size_t Cloths() const;
        void HoldCorner(Id id, size_t corner, const Vector& place); // it is there by the end of the next step, and stays. Wakes the cloth
        void PutCloth(Id id, const std::vector<Vector>& points);    // at once, and at rest
        void StopCloth(Id id, bool stop);                           // it stays as it is until it may move again
        bool ClothSleeps(Id id) const;
        void SleepCloth(Id id);                                     // at rest
        void WakeCloth(Id id);
        std::vector<Vector> PointsOf(Id id) const;
        std::vector<Vector> SpeedsOf(Id id) const;
        void SetSpeeds(Id id, const std::vector<Vector>& speeds);
        void SpeedUp(Id id, const Vector& acceleration); // from now on, besides gravity
        void PushCorner(Id id, size_t corner, const Vector& impulse, bool speed); // mass times speed, or only speed

        void SetGravity(const Vector& gravity);
        // Time passes, in steps of at most `longest` seconds and at most `most` of them.
        void Step(float seconds, float longest, int32_t most);
        std::vector<SolidContact> TakeContacts(); // what has touched since they were last taken, in the last step; in order

    private:
        struct Inside;
        std::unique_ptr<Inside> m_inside;
    };

    // How many steps, and how long each: 827A7740
    struct SolidSteps
    {
        int32_t count;
        float seconds;
    };
    SolidSteps StepsFor(float seconds, float longest, int32_t most);
}
