// In place of solid_world.cpp when the source of Jolt Physics is not there (tools/fetch_sdks.py): everything but a world of solid bodies works.
#include "solid_world.h"

#include <stdexcept>

namespace Native
{
    struct SolidWorld::Inside
    {
    };

    namespace
    {
        [[noreturn]] void Missing() { throw std::runtime_error("built without Jolt Physics, so there are no solid bodies"); }
    }

    SolidWorld::SolidWorld() { Missing(); }
    SolidWorld::~SolidWorld() = default;
    std::optional<SolidWorld::Id> SolidWorld::Add(const SolidBody&) { Missing(); }
    void SolidWorld::Remove(Id) { Missing(); }
    bool SolidWorld::Has(Id) const { Missing(); }
    size_t SolidWorld::Count() const { Missing(); }
    void SolidWorld::Ignore(uint32_t, uint32_t, uint32_t, bool) { Missing(); }
    void SolidWorld::Forget(uint32_t) { Missing(); }
    void SolidWorld::SetKind(Id, uint32_t, uint32_t) { Missing(); }
    std::pair<uint32_t, uint32_t> SolidWorld::KindOf(Id) const { Missing(); }
    void SolidWorld::SetSolid(Id, bool) { Missing(); }
    bool SolidWorld::IsSolid(Id) const { Missing(); }
    Matrix SolidWorld::PlaceOf(Id) const { Missing(); }
    void SolidWorld::Put(Id, const Matrix&) { Missing(); }
    void SolidWorld::Lead(Id, const Matrix&) { Missing(); }
    std::optional<Matrix> SolidWorld::GoalOf(Id) const { Missing(); }
    void SolidWorld::SetFast(Id, bool) { Missing(); }
    bool SolidWorld::IsFast(Id) const { Missing(); }
    void SolidWorld::SetFree(Id, bool) { Missing(); }
    bool SolidWorld::IsFree(Id) const { Missing(); }
    bool SolidWorld::IsStill(Id) const { Missing(); }
    bool SolidWorld::IsAwake(Id) const { Missing(); }
    void SolidWorld::Wake(Id, bool) { Missing(); }
    Vector SolidWorld::CentreOf(Id) const { Missing(); }
    float SolidWorld::MassOf(Id) const { Missing(); }
    Vector SolidWorld::VelocityOf(Id) const { Missing(); }
    Vector SolidWorld::SpinOf(Id) const { Missing(); }
    void SolidWorld::SetVelocity(Id, const Vector&, const Vector&) { Missing(); }
    void SolidWorld::Push(Id, const Vector&, const std::optional<Vector>&) { Missing(); }
    SolidWorld::Id SolidWorld::Join(Id, Id, const SolidJoint&) { Missing(); }
    void SolidWorld::Part(Id) { Missing(); }
    bool SolidWorld::AreJoined(Id) const { Missing(); }
    size_t SolidWorld::Joints() const { Missing(); }
    void SolidWorld::SetDrive(Id, const SolidDrive&) { Missing(); }
    void SolidWorld::SetGoal(Id, const Quaternion&, const Vector&) { Missing(); }
    Quaternion SolidWorld::BendOf(Id) const { Missing(); }
    void SolidWorld::SetGravity(const Vector&) { Missing(); }
    void SolidWorld::Step(float, float, int32_t) { Missing(); }
}
