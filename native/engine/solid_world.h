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
        void SetKind(Id id, uint32_t is, uint32_t meets);
        std::pair<uint32_t, uint32_t> KindOf(Id id) const; // the two
        void SetSolid(Id id, bool solid); // or nothing meets it, whatever it is
        bool IsSolid(Id id) const;

        Matrix PlaceOf(Id id) const;
        void Put(Id id, const Matrix& place);  // at once
        void Lead(Id id, const Matrix& place); // there by the end of the next step, pushing what is in the way; for one that is led
        std::optional<Matrix> GoalOf(Id id) const; // where it is led to in the next step
        void SetFast(Id id, bool fast);        // looks for others along its way
        void SetDamping(Id id, float linear, float angular);
        bool IsFast(Id id) const;
        void SetFree(Id id, bool free);        // or led; not for one that is still
        bool IsFree(Id id) const;
        bool IsStill(Id id) const; // for ever
        bool IsAwake(Id id) const;
        void Wake(Id id, bool awake = true);
        Vector CentreOf(Id id) const; // of its mass, in the world
        float MassOf(Id id) const;
        Vector VelocityOf(Id id) const;
        Vector SpinOf(Id id) const; // radians in a second
        void SetVelocity(Id id, const Vector& velocity, const Vector& spin);
        // A sudden push, in mass times speed; at a place in the world or on the centre of mass.
        void Push(Id id, const Vector& impulse, const std::optional<Vector>& place = {});

        void SetGravity(const Vector& gravity);
        // Time passes, in steps of at most `longest` seconds and at most `most` of them.
        void Step(float seconds, float longest, int32_t most);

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
