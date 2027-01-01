#include "drawn_particles.h"

#include "components.h"
#include "poses.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace Native::Scene
{
    namespace
    {
        constexpr size_t kMost = 65536 / 4; // corners have numbers of 16 bits

        Vector OfLengthOne(const Vector& v)
        {
            const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
            if (square == 1)
                return v;
            if (square < 1e-8f)
                return {};
            const float by = float(1 / std::sqrt(double(square)));
            return { v.x * by, v.y * by, v.z * by };
        }

        Vector Turned(const Vector& v, const Matrix& by, bool y_first = false) // as a direction. `y_first`: in which order it is added up
        {
            const auto part = [&](size_t i) {
                return y_first ? MulAdd(v.x, by.m[0][i], MulAdd(v.z, by.m[2][i], v.y * by.m[1][i])) : MulAdd(v.x, by.m[0][i], MulAdd(v.y, by.m[1][i], v.z * by.m[2][i]));
            };
            return { part(0), part(1), part(2) };
        }
        Vector Carried(const Vector& v, const Matrix& by) // as a place
        {
            const Vector turned = Turned(v, by);
            return { turned.x + by.m[3][0], turned.y + by.m[3][1], turned.z + by.m[3][2] };
        }

        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }

        constexpr Matrix kAsItIs = [] {
            Matrix one;
            for (size_t i = 0; i < 4; i++)
                one.m[i][i] = 1;
            return one;
        }();

        // 8286DC18: the effect's size, and its actor's
        Vector SizeOf(ScriptMachine& m, ScriptObject& effect)
        {
            const Vector scale = Times(Field<Vector>(m, effect, u"Scale3D"), Field<float>(m, effect, u"Scale"));
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, effect, u"Owner"));
            if (!owner || Field<bool>(m, effect, u"AbsoluteScale"))
                return scale;
            const Vector its = Times(Field<Vector>(m, *owner, u"DrawScale3D"), Field<float>(m, *owner, u"DrawScale"));
            return { scale.x * its.x, scale.y * its.y, scale.z * its.z };
        }
        // How many of them may be drawn
        size_t CountOf(ScriptMachine& m, ScriptObject& needs, size_t count)
        {
            const int32_t most = Field<bool>(m, needs, u"bUseMaxDrawCount") ? Field<int32_t>(m, needs, u"MaxDrawCount") : -1;
            return most >= 0 ? std::min(count, size_t(most)) : count;
        }
        // What counts of circling is what the last rule for it found; -1 without one
        int32_t CircleOf(ScriptMachine& m, Emitter& emitter)
        {
            if (const int32_t rules = Field<ScriptArray>(m, *emitter.detail, u"OrbitModules").count; rules > 0)
                if (ScriptObject* const finest = ObjectIn(m, *emitter.rules, u"LODLevels", 0))
                    if (const auto it = emitter.places.find(ObjectIn(m, *finest, u"OrbitModules", rules - 1)); it != emitter.places.end())
                        return it->second;
            return -1;
        }
    }

    std::vector<uint16_t> OrderOfParticles(const std::vector<Particle>& particles, int32_t mode, const Matrix* space, const ParticleEye& eye)
    {
        enum Mode : int32_t { kAsTheyAre, kDepth, kDistance, kOldestFirst, kYoungestFirst }; // EParticleSortMode
        std::vector<uint16_t> order;
        std::vector<float> keys;
        for (const Particle& p : particles)
        {
            order.push_back(uint16_t(order.size()));
            const Vector at = space ? Carried(p.place, *space) : p.place, away{ eye.place.x - at.x, eye.place.y - at.y, eye.place.z - at.z };
            switch (mode)
            {
            case kDepth: keys.push_back(-(away.x * eye.ahead.x + away.y * eye.ahead.y + away.z * eye.ahead.z)); break;
            case kDistance: keys.push_back(MulAdd(away.x, away.x, MulAdd(away.z, away.z, away.y * away.y))); break;
            case kOldestFirst: keys.push_back(p.age); break;
            case kYoungestFirst: keys.push_back(1 - p.age); break;
            default: keys.push_back(0); break;
            }
        }
        std::ranges::stable_sort(order, [&](uint16_t a, uint16_t b) { return keys[a] > keys[b]; });
        return order;
    }

    void LockParticles(ParticleStand& stand, const Matrix& space, bool own)
    {
        const auto axis = [&](size_t i) { return Vector{ space.m[i][0], space.m[i][1], space.m[i][2] }; };
        const auto other = [&](size_t i) { return Vector{ -space.m[i][0], -space.m[i][1], -space.m[i][2] }; };
        switch (stand.lock)
        {
        case 1: stand.up = axis(2), stand.right = axis(1); break;
        case 2: stand.up = axis(2), stand.right = other(0); break;
        case 3: stand.up = axis(0), stand.right = other(1); break;
        case 4: stand.up = axis(2), stand.right = other(1); break;
        case 5: stand.up = axis(2), stand.right = axis(0); break;
        case 6: stand.up = axis(0), stand.right = axis(1); break;
        case 7: stand.up = own ? OfLengthOne(axis(0)) : Vector{ 1, 0, 0 }, stand.right = {}; break;
        case 8: stand.up = own ? OfLengthOne(axis(1)) : Vector{ 0, 1, 0 }, stand.right = {}; break;
        case 9: stand.up = {}, stand.right = own ? OfLengthOne(axis(2)) : Vector{ 0, 0, -1 }; break;
        default: break;
        }
    }

    std::vector<ParticleCorner> CornersOfParticles(std::vector<Particle>& particles, std::span<const uint16_t> order, const ParticleLook& look)
    {
        std::vector<ParticleCorner> corners;
        corners.reserve(order.size() * 4);
        const float one_across = 1 / float(look.across), one_down = 1 / float(look.down);
        for (const uint16_t one : order)
        {
            Particle& p = particles[one];
            ParticleCorner corner;
            corner.size = { p.size.x * look.scale.x, p.size.y * look.scale.y, p.size.z * look.scale.z };
            if (look.shape == ParticleStand::Square)
                corner.size.y = corner.size.x;
            corner.place = p.place, corner.old_place = p.old_place, corner.turned = p.turned, corner.color = p.colour;
            if (look.circles >= 0 && size_t(look.circles) < p.orbits.size())
            {
                ParticleOrbit& orbit = p.orbits[size_t(look.circles)];
                const Vector offset = look.own ? orbit.offset : Turned(orbit.offset, look.place, look.parts_of_picture);
                corner.place = corner.place + offset, corner.old_place = corner.old_place + orbit.before;
                orbit.before = offset;
            }
            if (look.has_parameters)
                corner.parameters = p.parameters;
            const ParticleImages& images = p.images;
            for (const auto& [u, v] : { std::pair(0.0f, 0.0f), std::pair(0.0f, 1.0f), std::pair(1.0f, 1.0f), std::pair(1.0f, 0.0f) })
            {
                if (!look.parts_of_picture)
                    corner.on_picture = { u, v };
                else
                    corner.on_picture = { (std::trunc(images.across) + u) * one_across, (std::trunc(images.down) + v) * one_down, (std::trunc(images.next_across) + u) * one_across,
                                          (std::trunc(images.next_down) + v) * one_down, images.blend, 0, u, v };
                corners.push_back(corner);
            }
        }
        return corners;
    }

    DrawnParticles ReadDrawnParticles(ScriptMachine& m, Emitter& emitter, const ParticleEye& eye, bool mixes)
    {
        DrawnParticles drawn;
        if (emitter.particles.empty() || !emitter.detail || !Field<bool>(m, *emitter.detail, u"bEnabled"))
            return drawn;
        ScriptObject& effect = *emitter.effect;
        ScriptObject& needs = *m.Use(Field<ScriptObject*>(m, *emitter.detail, u"RequiredModule"));
        const Matrix& place = Field<Matrix>(m, effect, u"LocalToWorld");
        const bool own = Field<bool>(m, needs, u"bUseLocalSpace");
        ParticleStand& stand = drawn.stand;
        stand.shape = Field<uint8_t>(m, needs, u"ScreenAlignment");
        drawn.world = own ? place : kAsItIs;
        if (emitter.axis_lock && Field<bool>(m, *emitter.axis_lock, u"bEnabled"))
        {
            stand.lock = Field<uint8_t>(m, *emitter.axis_lock, u"LockAxisFlags");
            LockParticles(stand, drawn.world, own);
        }
        drawn.parts_of_picture = emitter.has_images;
        stand.normals = Field<uint8_t>(m, needs, u"EmitterNormalsMode");
        stand.centre = Field<Vector>(m, needs, u"NormalsSphereCenter"), stand.axis = Field<Vector>(m, needs, u"NormalsCylinderDirection");
        if (!drawn.parts_of_picture) // the others keep them as they are
            stand.centre = Carried(stand.centre, place), stand.axis = Turned(stand.axis, place);

        const Vector scale = SizeOf(m, effect);
        const size_t count = std::min(CountOf(m, needs, emitter.particles.size()), kMost);
        const int32_t mode = emitter.sort_mode;
        const std::vector<uint16_t> order = OrderOfParticles(emitter.particles, mixes || mode == 3 || mode == 4 ? mode : 0, own ? &place : nullptr, eye);

        int32_t across = 1, down = 1;
        if (drawn.parts_of_picture)
        {
            across = Field<int32_t>(m, needs, u"SubImages_Horizontal"), down = Field<int32_t>(m, needs, u"SubImages_Vertical");
            if (Field<bool>(m, needs, u"bDirectUV"))
                throw NotWritten("particles whose part of a picture is given in dots");
        }
        const int32_t circles = CircleOf(m, emitter);

        drawn.corners = CornersOfParticles(emitter.particles, std::span(order).first(count), { scale, stand.shape, own, place, circles, drawn.parts_of_picture, across, down, emitter.has_parameters });
        drawn.order.reserve(count * 6);
        for (size_t i = 0; i < count; i++)
            for (const size_t one : { 0, 2, 3, 0, 1, 2 })
                drawn.order.push_back(uint16_t(i * 4 + one));
        return drawn;
    }

    std::vector<MeshParticle> PlacesOfMeshes(const std::vector<Particle>& particles, size_t count, const MeshParticleLook& look, const Vector& eye)
    {
        constexpr float kToAngle = 65536.0f / 360;
        const auto& to_world = look.place.m;
        // Each of their numbers is added up in its own order
        const auto sum = [&](size_t i, float a, size_t first, float b, size_t second, float c, size_t third) { return MulAdd(a, to_world[first][i], MulAdd(b, to_world[second][i], c * to_world[third][i])); };
        const bool faces = look.shape == ParticleStand::FacingAxis;
        std::vector<MeshParticle> all;
        for (size_t i = std::min(count, particles.size()); i-- > 0;)
        {
            const Particle& p = particles[i];
            if (p.age >= 1)
                continue;
            Vector at = p.place;
            Rotator turn;
            if (faces)
            {
                if (look.own)
                    at = { sum(0, at.y, 1, at.x, 0, at.z, 2) + to_world[3][0], sum(1, at.x, 0, at.z, 2, at.y, 1) + to_world[3][1], sum(2, at.x, 0, at.z, 2, at.y, 1) + to_world[3][2] };
                Vector to{ eye.x - at.x, eye.y - at.y, eye.z - at.z };
                if (!to.Normalize(1e-8f) || MulAdd(to.x, to.x, MulAdd(to.y, to.y, to.z * to.z)) < 0.5f)
                    to = { 1, 0, 0 };
                turn = ToMatrix(TurnBetween({ 1, 0, 0 }, to)).ToRotator();
                turn.roll = 0;
                const Quaternion about = TurnAbout(to, p.turned);
                turn = ToMatrix(Native::Turned(about, ToQuaternion(Matrix::FromRotationAndOrigin(turn, {})))).ToRotator();
            }
            else if (look.turns)
                turn = { WholeNumber(p.mesh_turned.y * kToAngle), WholeNumber(p.mesh_turned.z * kToAngle), WholeNumber(p.mesh_turned.x * kToAngle) };
            else
                turn.pitch = turn.yaw = turn.roll = WholeNumber(float(double(p.turned * 180) * std::numbers::inv_pi) * kToAngle);

            MeshParticle one;
            Matrix size{}, moved = kAsItIs;
            size.m[0][0] = p.size.x * look.scale.x, size.m[1][1] = p.size.y * look.scale.y, size.m[2][2] = p.size.z * look.scale.z, size.m[3][3] = 1;
            moved.m[3] = { at.x, at.y, at.z, 1 };
            one.place = size * Matrix::FromRotationAndOrigin(turn, {}) * moved;
            if (look.circles >= 0 && size_t(look.circles) < p.orbits.size())
            {
                Vector offset = p.orbits[size_t(look.circles)].offset;
                if (!look.own)
                    offset = { sum(0, offset.x, 0, offset.z, 2, offset.y, 1), sum(1, offset.y, 1, offset.x, 0, offset.z, 2), sum(2, offset.y, 1, offset.x, 0, offset.z, 2) };
                moved.m[3] = { offset.x, offset.y, offset.z, 1 };
                one.place = one.place * moved;
            }
            if (look.own && !faces)
                one.place = one.place * look.place;

            one.color = p.colour;
            if (look.parts_of_picture)
            {
                one.part = { p.images.across, p.images.down, p.images.blend, 0 }, one.next_part = { p.images.next_across, p.images.next_down, 0, 0 };
                one.part_size = look.scaled_picture ? Color{ 1 / float(look.across), 1 / float(look.down), 0, 0 } : Color{ 1, 1, 0, 0 };
            }
            if (look.has_parameters)
                one.parameters = p.parameters;
            all.push_back(one);
        }
        return all;
    }

    std::vector<MeshParticle> ReadMeshParticles(ScriptMachine& m, Emitter& emitter, const Vector& eye)
    {
        if (emitter.particles.empty() || !emitter.detail || !emitter.mesh || !Field<bool>(m, *emitter.detail, u"bEnabled"))
            return {};
        ScriptObject& needs = *m.Use(Field<ScriptObject*>(m, *emitter.detail, u"RequiredModule"));
        ScriptObject& form = *emitter.mesh;
        for (const char16_t* const name : { u"Pitch", u"Roll", u"Yaw" })
        {
            if (Field<float>(m, form, name) != 0)
                throw NotWritten("meshes of particles that are turned before all else");
        }
        if (Field<bool>(m, form, u"bCameraFacing") || Field<uint8_t>(m, form, u"AxisLockOption") != 0 || (emitter.axis_lock && Field<uint8_t>(m, *emitter.axis_lock, u"LockAxisFlags") != 0))
            throw NotWritten("meshes of particles that are locked to an axis");
        MeshParticleLook look;
        look.scale = SizeOf(m, *emitter.effect), look.place = Field<Matrix>(m, *emitter.effect, u"LocalToWorld");
        look.shape = Field<uint8_t>(m, needs, u"ScreenAlignment"), look.own = Field<bool>(m, needs, u"bUseLocalSpace");
        if (look.shape == ParticleStand::FacingAxis && Field<uint8_t>(m, form, u"MeshAlignment") != 0)
            throw NotWritten("meshes of particles that stand in the wind");
        look.circles = CircleOf(m, emitter), look.turns = emitter.mesh_turns;
        look.parts_of_picture = emitter.has_images, look.scaled_picture = Field<bool>(m, needs, u"bScaleUV");
        look.across = Field<int32_t>(m, needs, u"SubImages_Horizontal"), look.down = Field<int32_t>(m, needs, u"SubImages_Vertical");
        look.has_parameters = emitter.has_parameters;
        return PlacesOfMeshes(emitter.particles, CountOf(m, needs, emitter.particles.size()), look, eye);
    }

    void FillParticles(const CompiledShader& corners, Constants& values, const ParticleStand& stand, const Matrix& world, const Vector& eye, const Vector& right, const Vector& up)
    {
        const auto put = [&](const char* name, const Color& value) { values.Put(corners.FindForShape(name), &value, sizeof(value)); };
        put("CameraWorldPosition", { eye.x, eye.y, eye.z, 0 });
        Color upwards{ 0, 0, 0, 1 }, sideways = upwards, which{ 1, 0, 0, 0 };
        if (stand.lock == 0)
        {
            upwards = { -right.x, -right.y, -right.z, 0 }, sideways = { -up.x, -up.y, -up.z, 0 };
            if (stand.shape == ParticleStand::AlongTheWay)
                which = { 0, 1, 0, 0 };
        }
        else if (stand.lock >= 7 && stand.lock <= 9)
        {
            const float first = stand.lock == 9 ? 0.0f : 1.0f;
            const Color axes[2] = { { stand.up.x, stand.up.y, stand.up.z, first }, { stand.right.x, stand.right.y, stand.right.z, first - 1 } };
            values.Put(corners.FindForShape("AxisRotationVectors"), axes, sizeof(axes));
            put("AxisRotationVectorSourceIndex", { 1 - first, 0, 0, 0 });
            which = { 0, 0, 1, 0 };
        }
        else
            upwards = { stand.up.x, stand.up.y, stand.up.z, 0 }, sideways = { stand.right.x, stand.right.y, stand.right.z, 0 };
        put("CameraRight", sideways), put("CameraUp", upwards);
        put("ScreenAlignment", { float(stand.shape), 0, 0, 0 });
        put("ParticleUpRightResultScalars", which);
        values.Put(corners.FindForShape("LocalToWorld"), &world, sizeof(world));
        put("NormalsType", { float(stand.normals), 0, 0, 0 });
        if (stand.normals == 1 || stand.normals == 2)
            put("NormalsSphereCenter", { stand.centre.x, stand.centre.y, stand.centre.z, 0 });
        if (stand.normals == 2)
        {
            const Vector axis = OfLengthOne(stand.axis);
            put("NormalsCylinderUnitDirection", { axis.x, axis.y, axis.z, 0 });
        }
    }
}
