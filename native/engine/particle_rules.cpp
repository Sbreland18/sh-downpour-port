#include "particles.h"

#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Native
{
    enum class RuleKind : int8_t
    {
        Unknown = -1,
        Acceleration, AccelerationOverLifetime, AttractorPoint, Colour, ColourByParameter, ColourOverLife, ColourScaleOverLife, KillBox, Lifetime, Location,
        LocationEmitter, Sphere, Cylinder, MeshMaterial, MeshRotation, MeshRotationRate, MeshRotationRateMultiplyLife, Orbit, AxisLock, ParameterDynamic,
        Rotation, RotationRate, Size, SizeMultiplyLife, SizeScaleByTime, SubUV, SubUVMovie, TypeDataMesh, Velocity, VelocityInheritParent, VelocityOverLifetime,
        Required, Spawn, TypeDataBeam, BeamSource, BeamTarget, BeamNoise, BeamModifier,
        TypeDataRibbon, TrailSource, TrailSpawn, TrailTaper
    };

    namespace
    {
        RuleKind KindOf(ScriptMachine& m, EngineState& state, ScriptObject& rule)
        {
            return RuleKind(KindAmong(m, state, rule, {
                u"Engine.ParticleModuleAcceleration", u"Engine.ParticleModuleAccelerationOverLifetime", u"Engine.ParticleModuleAttractorPoint", u"Engine.ParticleModuleColor",
                u"Engine.ParticleModuleColorByParameter", u"Engine.ParticleModuleColorOverLife", u"Engine.ParticleModuleColorScaleOverLife", u"Engine.ParticleModuleKillBox",
                u"Engine.ParticleModuleLifetime", u"Engine.ParticleModuleLocation", u"Engine.ParticleModuleLocationEmitter", u"Engine.ParticleModuleLocationPrimitiveSphere",
                u"Engine.ParticleModuleLocationPrimitiveCylinder", u"Engine.ParticleModuleMeshMaterial", u"Engine.ParticleModuleMeshRotation", u"Engine.ParticleModuleMeshRotationRate",
                u"Engine.ParticleModuleMeshRotationRateMultiplyLife", u"Engine.ParticleModuleOrbit", u"Engine.ParticleModuleOrientationAxisLock", u"Engine.ParticleModuleParameterDynamic",
                u"Engine.ParticleModuleRotation", u"Engine.ParticleModuleRotationRate", u"Engine.ParticleModuleSize", u"Engine.ParticleModuleSizeMultiplyLife",
                u"Engine.ParticleModuleSizeScaleByTime", u"Engine.ParticleModuleSubUV", u"Engine.ParticleModuleSubUVMovie", u"Engine.ParticleModuleTypeDataMesh",
                u"Engine.ParticleModuleVelocity", u"Engine.ParticleModuleVelocityInheritParent", u"Engine.ParticleModuleVelocityOverLifetime",
                u"Engine.ParticleModuleRequired", u"Engine.ParticleModuleSpawn",
                u"Engine.ParticleModuleTypeDataBeam2", u"Engine.ParticleModuleBeamSource", u"Engine.ParticleModuleBeamTarget", u"Engine.ParticleModuleBeamNoise",
                u"Engine.ParticleModuleBeamModifier", u"Engine.ParticleModuleTypeDataRibbon", u"Engine.ParticleModuleTrailSource", u"Engine.ParticleModuleTrailSpawn",
                u"Engine.ParticleModuleTrailTaper" }));
        }

        constexpr double kTurn = 6.28318530717958647693; // 2 pi
        constexpr float kTiny = 1.0e-8f;

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float b) { return { a.x * b, a.y * b, a.z * b }; }
        Vector operator*(const Vector& a, const Vector& b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }
        void Add(Vector& a, const Vector& b) { a = a + b; }

        // The sums of a vector through a matrix, in the order in which the original adds them: this decides their last digits.
        using Order = std::array<uint8_t, 3>;
        constexpr Order kXYZ{ 0, 1, 2 }, kXZY{ 0, 2, 1 }, kYXZ{ 1, 0, 2 }, kYZX{ 1, 2, 0 }, kZXY{ 2, 0, 1 }, kZYX{ 2, 1, 0 };
        float Through(const Matrix& a, const Vector& v, int k, const Order& o)
        {
            const std::array<float, 3> n{ v.x, v.y, v.z };
            return MulAdd(a.m[3][k], 0.0f, MulAdd(a.m[o[2]][k], n[o[2]], MulAdd(a.m[o[1]][k], n[o[1]], a.m[o[0]][k] * n[o[0]])));
        }
        Vector Through(const Matrix& a, const Vector& v, const Order& x, const Order& y, const Order& z) { return { Through(a, v, 0, x), Through(a, v, 1, y), Through(a, v, 2, z) }; }
        Vector Through(const Matrix& a, const Vector& v, const Order& all) { return Through(a, v, all, all, all); }

        float LengthOf(const Vector& v) { return std::sqrt(MulAdd(v.x, v.x, MulAdd(v.z, v.z, v.y * v.y))); }

        // What a rule works with
        struct Rule
        {
            ScriptMachine& m;
            EngineState& state;
            Emitter& e;
            ScriptObject& rule;
            const ScriptObject* finest; // the same rule of the finest level of detail

            bool Yes(const char16_t* name) const { return Field<bool>(m, rule, name); }
            float Number(const char16_t* name, float time) const { return NumberAt(m, state, Inside(m, rule, name), time, e.effect); }
            Vector Three(const char16_t* name, float time) const { return VectorAt(m, state, Inside(m, rule, name), time, e.effect); }
            ScriptObject& Required() const { return Need(Field<ScriptObject*>(m, DetailOf(m, state, e), u"RequiredModule")); }
            bool IsLocal() const { return Field<bool>(m, Required(), u"bUseLocalSpace"); }
            const Matrix& ToWorld() const { return Field<Matrix>(m, *e.effect, u"LocalToWorld"); }
            Vector Origin() const { return { ToWorld().m[3][0], ToWorld().m[3][1], ToWorld().m[3][2] }; }
            Matrix FromWorld() const { return ToWorld().Inverse(); }

            // How large the effect is, and what it hangs on
            Vector OwnScale() const { return Field<Vector>(m, *e.effect, u"Scale3D") * Field<float>(m, *e.effect, u"Scale"); }
            Vector Scale() const
            {
                Vector s = OwnScale();
                if (ScriptObject* owner = Field<ScriptObject*>(m, *e.effect, u"Owner"); owner && !Field<bool>(m, *e.effect, u"AbsoluteScale"))
                    s = Field<Vector>(m, *owner, u"DrawScale3D") * Field<float>(m, *owner, u"DrawScale") * s;
                return s;
            }
            Vector WantedScale() const { return Yes(u"bApplyOwnerScale") ? Scale() : Vector{ 1.0f, 1.0f, 1.0f }; }

            static ScriptObject& Need(ScriptObject* o)
            {
                if (!o)
                    throw ScriptError("particles without one of their rules");
                return *o;
            }
        };

        // Every particle that is not frozen, from the last to the first
        template <typename F> void Each(Emitter& e, const F& what)
        {
            for (size_t i = e.particles.size(); i-- > 0;)
                if (!(e.particles[i].flags & Particle::kFrozen))
                    what(e.particles[i]);
        }

        // Numbers that belong to a particle for one of several rules of a kind
        template <typename T> T& PartOf(std::vector<T>& parts, int32_t place)
        {
            if (place < 0 || size_t(place) >= parts.size())
                throw ScriptError("a rule of particles that the finest level does not have");
            return parts[size_t(place)];
        }

        Vector UnitOf(Vector v, float squared)
        {
            if (squared == 1.0f)
                return v;
            if (squared < kTiny)
                return {};
            const float by = float(1.0 / std::sqrt(double(squared)));
            return { by * v.x, v.y * by, v.z * by };
        }

        void AddColour(Particle& p, const std::array<float, 4>& c) { p.colour = p.start_colour = c; }

        void SizeByAge(const Rule& r, Particle& p)
        {
            const Vector v = r.Three(u"LifeMultiplier", p.age);
            if (r.Yes(u"MultiplyX"))
                p.size.x *= v.x;
            if (r.Yes(u"MultiplyY"))
                p.size.y *= v.y;
            if (r.Yes(u"MultiplyZ"))
                p.size.z *= v.z;
        }

        // A number from -1 to 1, 0 to 1, -1 to 0 or 0 on each axis. 828B61B8
        Vector DirectionOf(const Rule& r)
        {
            const float x = NextFraction(r.state.light_seed), y = NextFraction(r.state.light_seed), z = NextFraction(r.state.light_seed);
            const auto one = [&](float f, const char16_t* up, const char16_t* down) {
                const bool positive = r.Yes(up), negative = r.Yes(down);
                return positive && negative ? MulSub(f, 2.0f, 1.0f) : positive ? f : negative ? -f : 0.0f;
            };
            return { one(x, u"Positive_X", u"Negative_X"), one(y, u"Positive_Y", u"Negative_Y"), one(z, u"Positive_Z", u"Negative_Z") };
        }
        float Within(float v, float limit)
        {
            if (v < -limit)
                return -limit;
            return v < limit ? v : limit;
        }

        void OnSphere(const Rule& r, Particle& p) // 828B7120
        {
            const Vector start = r.Three(u"StartLocation", r.e.time);
            Vector way = DirectionOf(r), unit = way;
            unit.Normalize(kTiny);
            if (r.Yes(u"SurfaceOnly"))
                way.Normalize(kTiny);
            const float radius = r.Number(u"StartRadius", r.e.time);
            const auto one = [&](float w, float u, const char16_t* up, const char16_t* down) { return r.Yes(up) || r.Yes(down) ? Within(w * radius, std::fabs(u) * radius) : 0.0f; };
            const Vector at = start + Vector{ one(way.x, unit.x, u"Positive_X", u"Negative_X"), one(way.y, unit.y, u"Positive_Y", u"Negative_Y"), one(way.z, unit.z, u"Positive_Z", u"Negative_Z") };
            const Vector to = r.IsLocal() ? at : Through(r.ToWorld(), at, kYZX);
            Add(p.place, to);
            if (r.Yes(u"Velocity"))
            {
                const Vector v = (to - start) * r.Number(u"VelocityScale", r.e.time);
                Add(p.velocity, v), Add(p.start_velocity, v);
            }
        }

        void OnCylinder(const Rule& r, Particle& p) // 828B6380
        {
            constexpr float Vector::* kAxes[] = { &Vector::x, &Vector::y, &Vector::z };
            const uint8_t axis = Field<uint8_t>(r.m, r.rule, u"HeightAxis"); // PMLPC_HEIGHTAXIS_X, _Y, _Z
            const auto a = kAxes[axis < 1 ? 1 : 0], b = kAxes[axis < 2 ? 2 : 1], h = kAxes[axis < 1 ? 0 : axis == 1 ? 1 : 2];
            const Vector start = r.Three(u"StartLocation", r.e.time);
            const Vector way = DirectionOf(r);
            Vector unit = way;
            unit.Normalize(kTiny);
            // Around the axis only. 82403470
            float ua = way.*a, ub = way.*b;
            const float squared = MulAdd(ua, ua, ub * ub);
            const float by = squared > kTiny ? float(1.0 / std::sqrt(double(squared))) : 0.0f;
            ua *= by, ub *= by;
            const float radius = r.Number(u"StartRadius", r.e.time), half = r.Number(u"StartHeight", r.e.time) * 0.5f;
            Vector offset, limit;
            offset.*h = way.*h * half;
            unit.*a = ua, unit.*b = ub;
            const bool on_side = r.Yes(u"SurfaceOnly") && std::fabs(offset.*h) != half;
            offset.*a = (on_side ? unit : way).*a * radius, offset.*b = (on_side ? unit : way).*b * radius;
            limit.*a = std::fabs(unit.*a) * radius, limit.*b = std::fabs(unit.*b) * radius, limit.*h = half;
            for (const auto i : kAxes)
                offset.*i = Within(offset.*i, limit.*i);
            const Vector at = offset + start;
            const Vector to = r.IsLocal() ? at : Through(r.ToWorld(), at, kYZX, kZXY, kZXY);
            Add(p.place, to);
            if (r.Yes(u"Velocity"))
            {
                Vector v = to - start;
                if (r.Yes(u"RadialVelocity"))
                    v.*h = 0.0f;
                v = v * r.Number(u"VelocityScale", r.e.time);
                Add(p.velocity, v), Add(p.start_velocity, v);
            }
        }

        void ByParameter(const Rule& r, Particle& p) // 828C31C0
        {
            EffectParameter found;
            if (FindParameter(r.m, *r.e.effect, Field<ScriptName>(r.m, r.rule, u"ColorParam"), EffectParameter::Kind::None, found))
            {
                const auto one = [](uint8_t c) { const float f = float(c) * 0x1.00199cp-8f; return f < 0.0f ? 0.0f : f < 1.0f ? f : 1.0f; };
                return AddColour(p, { one(found.colour[2]), one(found.colour[1]), one(found.colour[0]), one(found.colour[3]) });
            }
            const Members c = Inside(r.m, r.rule, u"DefaultColor");
            const auto light = [](uint8_t v) { return float(std::pow(v / 255.0, 2.2)); }; // a table at 83736DD8
            AddColour(p, { light(c.Get<uint8_t>(u"R")), light(c.Get<uint8_t>(u"G")), light(c.Get<uint8_t>(u"B")), float(c.Get<uint8_t>(u"A")) * 0x1.010102p-8f });
        }

        void AtEmitter(const Rule& r, Particle& p) // 828B5C40
        {
            const ScriptName name = Field<ScriptName>(r.m, r.rule, u"EmitterName");
            if (name == ScriptName{})
                return;
            const auto& all = ParticlesOf(r.state).emitters[r.e.effect];
            const auto it = std::find_if(all.begin(), all.end(), [&](const auto& e) { return e && Field<ScriptName>(r.m, *e->rules, u"EmitterName") == name; });
            if (it == all.end())
                return;
            const Emitter& from = **it;
            const int32_t count = int32_t(from.particles.size());
            int32_t i = 0;
            if (const uint8_t way = Field<uint8_t>(r.m, r.rule, u"SelectionMethod"); way < 1) // ELESM_Random, ELESM_Sequential
                i = std::min(WholeNumber(NextFraction(r.state.light_seed) * float(count)), count - 1);
            else if (way == 1)
            {
                int32_t& next = r.e.counters[r.finest];
                if (++next >= count)
                    next = 0;
                i = next;
            }
            if (i < 0 || i >= count)
                return;
            const Particle& other = from.particles[size_t(i)];
            if (other.age == 0.0f && other.place == Vector{})
                p.place = r.Origin();
            else
                p.place = other.place;
            if (r.Yes(u"InheritSourceVelocity"))
            {
                const Vector v = other.velocity * Field<float>(r.m, r.rule, u"InheritSourceVelocityScale");
                Add(p.start_velocity, v), Add(p.velocity, v);
            }
            if (r.Yes(u"bInheritSourceRotation"))
                p.turned = MulAdd(other.turned, Field<float>(r.m, r.rule, u"InheritSourceRotationScale"), p.turned);
        }

        // Pictures that hold several images. The images may be chosen by a curve, one after the other with or without passing into the next
        // one, or by chance.
        enum Choice : uint8_t { kNoImages, kInOrder, kInOrderBlended, kRandom, kRandomBlended }; // EParticleSubUVInterpMethod
        struct Images
        {
            int32_t across = 0, down = 0;
            uint8_t choice = 0;
            float one_across = 1.0f, one_down = 1.0f; // a mesh wants parts of the whole, a sprite the image's number
            float between = 0;
        };
        std::optional<Images> ImagesOf(const Rule& r, ScriptObject& required)
        {
            Images i;
            i.choice = Field<uint8_t>(r.m, required, u"InterpolationMethod");
            if (i.choice == kNoImages || !r.e.has_images)
                return {};
            ScriptObject* type = Field<ScriptObject*>(r.m, *r.e.detail, u"TypeDataModule");
            if (type && !r.m.Program().IsA(r.m.Use(type)->type->id, r.m.Program().Find(u"Engine.ParticleModuleTypeDataMesh")))
                return {};
            Field<bool>(r.m, required, u"bDirectUV") = false;
            i.across = Field<int32_t>(r.m, required, u"SubImages_Horizontal"), i.down = Field<int32_t>(r.m, required, u"SubImages_Vertical");
            i.between = Field<float>(r.m, required, u"RandomImageTime");
            if (i.across == 0)
                throw ScriptError("a picture without images");
            if (type)
                i.one_across = 1.0f / float(i.across), i.one_down = 1.0f / float(i.down);
            return i;
        }

        // Which image it is now; false for the same one without the next. 828BA1E0
        bool ImageAt(const Rule& r, const Images& i, Particle& p, int32_t& image, float& blend)
        {
            const int32_t total = i.across * i.down;
            image = WholeNumber(MulAdd(p.images.down, float(i.across), p.images.across));
            bool changed = true;
            if (i.choice == kInOrder || i.choice == kInOrderBlended)
            {
                const float at = r.Number(u"SubImageIndex", p.age);
                image = std::clamp(WholeNumber(at), 0, total - 1);
                blend = at > float(image) ? at - float(image) : float(image) - at;
                if (i.choice == kInOrder)
                    blend = 0.0f;
                return true;
            }
            if (i.choice != kRandom && i.choice != kRandomBlended)
            {
                blend = 0.0f, image = 0;
                return true;
            }
            if (i.between == 0.0f || p.age - p.images.changed > i.between || p.images.changed == 0.0f)
            {
                blend = NextFraction(r.state.light_seed);
                image = WholeNumber(float(total) * blend);
                p.images.changed = p.age;
            }
            else
                changed = false;
            if (i.choice == kRandom)
                blend = 0.0f;
            return changed;
        }
        // The same for one after the other at a speed. 828BA768
        bool MovieAt(const Rule& r, const Images& i, Particle& p, ParticleMovie& movie, float seconds, int32_t& image, float& blend)
        {
            movie.time += seconds;
            const float one = 1.0f / r.Number(u"FrameRate", r.Yes(u"bUseEmitterTime") ? r.e.time : p.age);
            if (movie.time > one)
            {
                if (++movie.image == i.across * i.down)
                    movie.image = 0;
                movie.time -= one;
            }
            image = movie.image;
            blend = i.choice == kInOrderBlended ? movie.time / one : 0.0f;
            blend = blend < 0.0f ? 0.0f : blend < 1.0f ? blend : 1.0f;
            return true;
        }

        void StartImages(const Rule& r, Particle& p, ParticleMovie* movie, float time) // 828B9D30, 828BA4E0
        {
            ScriptObject& required = r.Required();
            const auto i = ImagesOf(r, required);
            if (!i)
                return;
            int32_t image = 0;
            const bool in_order = i->choice == kInOrder || i->choice == kInOrderBlended;
            if (movie && in_order)
            {
                const int32_t total = i->across * i->down, start = Field<int32_t>(r.m, r.rule, u"StartingFrame");
                movie->time = 0.0f;
                movie->image = start > 1 ? std::min(start, total - 1) : start == 0 ? WholeNumber(NextFraction(r.state.light_seed) * float(total - 1)) : 0;
                image = movie->image;
            }
            else
            {
                float blend = 0;
                if (!(movie ? MovieAt(r, *i, p, *movie, time, image, blend) : ImageAt(r, *i, p, image, blend)))
                    return;
            }
            p.images.across = float(image % i->across) * i->one_across, p.images.down = float(image / i->across) * i->one_down;
            if (movie && in_order)
                p.images.next_across = p.images.across, p.images.next_down = p.images.down;
        }

        void GoOnWithImages(const Rule& r, int32_t place, float seconds, bool is_movie) // 828B9F20
        {
            ScriptObject& required = r.Required();
            if (const uint8_t c = Field<uint8_t>(r.m, required, u"InterpolationMethod"); (c == kRandom || c == kRandomBlended) && Field<int32_t>(r.m, required, u"RandomImageChanges") == 0)
                return;
            const auto i = ImagesOf(r, required);
            if (!i)
                return;
            Each(r.e, [&](Particle& p) {
                if (p.age > 1.0f)
                    return;
                int32_t image = 0;
                float blend = p.images.blend;
                const bool changed = is_movie ? MovieAt(r, *i, p, PartOf(p.movies, place), seconds, image, blend) : ImageAt(r, *i, p, image, blend);
                const int32_t across = image % i->across, down = image / i->across;
                int32_t next_across = across, next_down = down;
                if (changed && across != i->across - 1)
                    next_across = across + 1;
                else if (changed)
                    next_across = 0, next_down = down == i->down - 1 ? 0 : down + 1;
                p.images.blend = blend;
                p.images.across = float(across) * i->one_across, p.images.down = float(down) * i->one_down;
                p.images.next_across = float(next_across) * i->one_across, p.images.next_down = float(next_down) * i->one_down;
            });
        }

        // The numbers that a rule gives its particles' material. 82887880, 82884848
        void SetParameters(const Rule& r, Particle& p, bool starts)
        {
            const ScriptArray& list = Field<ScriptArray>(r.m, r.rule, u"DynamicParams");
            for (int32_t i = 0; i < std::min(list.count, 4); i++)
            {
                const Members one = InList(r.m, r.rule, u"DynamicParams", list, i);
                if (!starts && one.Get<bool>(u"bSpawnTimeOnly"))
                    continue;
                const uint8_t way = one.Get<uint8_t>(u"ValueMethod"); // EEmitterDynamicParameterValue
                float value = 1.0f;
                if (one.Get<bool>(u"bScaleVelocityByParamValue") || way == 0)
                    value = NumberAt(r.m, r.state, one.Inside(u"ParamValue"), one.Get<bool>(u"bUseEmitterTime") ? r.e.time : p.age, r.e.effect);
                const Vector& v = p.velocity;
                if (way == 1)
                    value *= v.x;
                else if (way == 2)
                    value *= v.y;
                else if (way == 3)
                    value *= v.z;
                else if (way == 4)
                    value *= starts ? std::sqrt(MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y))) : std::sqrt(MulAdd(v.x, v.x, MulAdd(v.y, v.y, v.z * v.z)));
                p.parameters[size_t(i)] = value;
            }
        }

        void Attract(const Rule& r, float seconds) // 828C5518
        {
            Vector point = r.Three(u"Position", r.e.time);
            float range = r.Number(u"Range", r.e.time);
            const bool local = r.IsLocal(), as_is = local || r.Yes(u"bUseWorldSpacePosition"), by_distance = r.Yes(u"StrengthByDistance"), start_too = r.Yes(u"bAffectBaseVelocity");
            Vector scale{ 1.0f, 1.0f, 1.0f }; // for one that uses its own space too
            if (!as_is)
            {
                const Matrix& a = r.ToWorld();
                const auto one = [&](int k) { return MulAdd(a.m[0][k], point.x, MulAdd(a.m[1][k], point.y, a.m[2][k] * point.z)) + a.m[3][k]; };
                point = { one(0), one(1), one(2) };
                scale = r.Scale();
            }
            const float size = LengthOf(scale);
            range = size * range;
            Each(r.e, [&](Particle& p) {
                Vector way = point - p.place;
                const float distance = LengthOf(way);
                if (distance > range)
                    return;
                float strength;
                if (!by_distance)
                    strength = r.Number(u"Strength", r.e.time);
                else
                    strength = range == 0.0f ? 0.0f : NumberAt(r.m, r.state, Inside(r.m, r.rule, u"Strength"), (range - distance) / range, nullptr);
                if (!as_is)
                    strength *= size;
                way.Normalize(kTiny);
                const Vector v = way * strength * seconds;
                Add(p.velocity, v);
                if (start_too)
                    Add(p.start_velocity, v);
            });
        }

        void KillIn(const Rule& r) // 828C40D8
        {
            Vector low = r.Three(u"LowerLeftCorner", r.e.time), high = r.Three(u"UpperRightCorner", r.e.time);
            if (!r.Yes(u"bAbsolute"))
            {
                const Vector at = r.Origin();
                low = low + at, high = high + at;
            }
            const bool local = r.IsLocal(), inside_dies = r.Yes(u"bKillInside");
            for (size_t i = r.e.particles.size(); i-- > 0;)
            {
                const Particle& p = r.e.particles[i];
                if (p.flags & Particle::kFrozen)
                    continue;
                const Vector at = local ? Through(r.ToWorld(), p.place, kZYX) : p.place;
                const bool inside = at.x > low.x && at.x < high.x && at.y > low.y && at.y < high.y && at.z > low.z && at.z < high.z;
                if (inside == inside_dies)
                    KillParticle(r.e, i);
            }
        }

        void StartVelocity(const Rule& r, Particle& p) // 828C2010
        {
            Vector v = r.Three(u"StartVelocity", r.e.time);
            const Vector scale = r.WantedScale();
            const bool local = r.IsLocal(), world = r.Yes(u"bInWorldSpace");
            Vector from;
            if (local)
                from = UnitOf(p.place, MulAdd(p.place.z, p.place.z, MulAdd(p.place.x, p.place.x, p.place.y * p.place.y)));
            else
            {
                const Vector d = p.place - r.e.place;
                from = UnitOf(d, MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y)));
            }
            if (local == world)
                v = Through(local ? r.FromWorld() : r.ToWorld(), v, kZYX);
            const float radial = r.Number(u"StartVelocityRadial", r.e.time);
            const Vector sum = from * radial * scale + v * scale;
            Add(p.velocity, sum), Add(p.start_velocity, sum);
        }

        void ScaleVelocity(const Rule& r) // 828C2860
        {
            const Vector scale = r.WantedScale();
            const bool absolute = r.Yes(u"Absolute"), local = r.IsLocal(), world = r.Yes(u"bInWorldSpace");
            const Matrix a = local ? r.FromWorld() : r.ToWorld();
            Each(r.e, [&](Particle& p) {
                Vector v = r.Three(u"VelOverLife", p.age);
                if (local == world)
                    v = absolute && !local ? Through(a, v, kZYX, kYXZ, kYXZ) : Through(a, v, kZYX);
                v = v * scale;
                p.velocity = absolute ? v : p.velocity * v;
            });
        }
    }

    Particles& ParticlesOf(EngineState& state)
    {
        if (!state.particles)
            state.particles = std::make_shared<Particles>();
        return *state.particles;
    }

    bool FindParameter(ScriptMachine& m, ScriptObject& effect, ScriptName name, EffectParameter::Kind kind, EffectParameter& found)
    {
        if (kind != EffectParameter::Kind::None && name == ScriptName{})
            return false;
        const ScriptArray& list = Field<ScriptArray>(m, effect, u"InstanceParameters");
        for (int32_t i = 0; i < list.count; i++)
        {
            const Members one = InList(m, effect, u"InstanceParameters", list, i);
            if (one.Get<ScriptName>(u"Name") != name || (kind != EffectParameter::Kind::None && EffectParameter::Kind(one.Get<uint8_t>(u"ParamType")) != kind))
                continue;
            found.number = one.Get<float>(u"Scalar"), found.vector = one.Get<Vector>(u"Vector");
            const Members c = one.Inside(u"Color");
            found.colour = { c.Get<uint8_t>(u"B"), c.Get<uint8_t>(u"G"), c.Get<uint8_t>(u"R"), c.Get<uint8_t>(u"A") };
            found.object = one.Get<ScriptObject*>(kind == EffectParameter::Kind::Material ? u"Material" : u"Actor");
            return true;
        }
        return false;
    }

    ScriptObject* ObjectIn(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t i)
    {
        const ScriptArray& a = Field<ScriptArray>(m, o, list);
        return i >= 0 && i < a.count ? reinterpret_cast<ScriptObject**>(a.data)[i] : nullptr;
    }

    ScriptObject& DetailOf(ScriptMachine&, EngineState& state, Emitter& e)
    {
        if (!state.playing)
            throw NotWritten("particles in the editor");
        return Rule::Need(e.detail);
    }

    bool TurnsMeshes(ScriptMachine& m, EngineState& state, ScriptObject& rule)
    {
        const RuleKind kind = KindOf(m, state, rule);
        return kind == RuleKind::MeshRotation || kind == RuleKind::MeshRotationRate;
    }

    void KillParticle(Emitter& e, size_t i) { e.particles.erase(e.particles.begin() + ptrdiff_t(i)); }

    void PlaceRules(ScriptMachine& m, EngineState& state, Emitter& e)
    {
        ScriptObject& finest = Rule::Need(ObjectIn(m, *e.rules, u"LODLevels", 0));
        e.places.clear();
        e.orbits = e.pushes = e.clocks = e.movies = 0;
        e.has_parameters = false;
        const ScriptArray& rules = Field<ScriptArray>(m, finest, u"Modules");
        for (int32_t i = 0; i < rules.count; i++)
        {
            ScriptObject& rule = Rule::Need(ObjectIn(m, finest, u"Modules", i));
            const auto place = [&](size_t& count) { e.places[&rule] = int32_t(count++); };
            switch (KindOf(m, state, rule))
            {
            case RuleKind::Unknown: throw NotWritten("particles with a rule of another kind");
            case RuleKind::Orbit: place(e.orbits); break;
            case RuleKind::Acceleration: place(e.pushes); break;
            case RuleKind::SizeScaleByTime: place(e.clocks); break;
            case RuleKind::SubUVMovie: place(e.movies); break;
            case RuleKind::ParameterDynamic: e.has_parameters = true; break;
            default: break;
            }
        }
        // What an emitter remembers for itself (82869BC8)
        e.axis_lock = nullptr;
        ScriptObject& detail = DetailOf(m, state, e);
        const ScriptArray& now = Field<ScriptArray>(m, detail, u"Modules");
        for (int32_t i = 0; i < now.count; i++)
        {
            ScriptObject& rule = Rule::Need(ObjectIn(m, detail, u"Modules", i));
            const RuleKind kind = KindOf(m, state, rule);
            if (kind == RuleKind::AxisLock)
                e.axis_lock = &rule;
            else if (kind == RuleKind::MeshMaterial && e.mesh && Field<bool>(m, rule, u"bEnabled")) // 82886D38
            {
                e.mesh_materials.clear();
                for (int32_t k = 0; k < Field<ScriptArray>(m, rule, u"MeshMaterials").count; k++)
                    e.mesh_materials.push_back(ObjectIn(m, rule, u"MeshMaterials", k));
            }
            else if (kind == RuleKind::Unknown)
                throw NotWritten("particles with a rule of another kind");
        }
    }

    void ApplyAtStart(ScriptMachine& m, EngineState& state, Emitter& e, ScriptObject& rule, const ScriptObject* finest, Particle& p, float time)
    {
        const Rule r{ m, state, e, rule, finest };
        const auto place = e.places.find(finest);
        const int32_t at = place == e.places.end() ? -1 : place->second;
        const float now = e.time;
        switch (KindOf(m, state, rule))
        {
        case RuleKind::Acceleration: // 828BB308
        {
            Vector& push = PartOf(p.pushes, at);
            push = r.Three(u"Acceleration", now);
            if (r.Yes(u"bApplyOwnerScale"))
                push = push * r.Scale();
            const Vector v = (r.Yes(u"bAlwaysInWorldSpace") && r.IsLocal() ? Through(r.FromWorld(), push, kYZX) : push) * time;
            Add(p.velocity, v), Add(p.start_velocity, v);
            break;
        }
        case RuleKind::Colour: // 828C30F0
        {
            const Vector c = r.Three(u"StartColor", now);
            AddColour(p, { c.x, c.y, c.z, r.Number(u"StartAlpha", now) });
            break;
        }
        case RuleKind::ColourByParameter: ByParameter(r, p); break;
        case RuleKind::ColourOverLife: // 828C3850
        {
            const Vector c = r.Three(u"ColorOverLife", p.age);
            AddColour(p, { c.x, c.y, c.z, r.Number(u"AlphaOverLife", p.age) });
            break;
        }
        case RuleKind::ColourScaleOverLife: // 828C3C70
        {
            const float t = r.Yes(u"bEmitterTime") ? now : p.age;
            const Vector c = r.Three(u"ColorScaleOverLife", t);
            const float alpha = r.Number(u"AlphaScaleOverLife", t);
            p.colour = { p.colour[0] * c.x, p.colour[1] * c.y, p.colour[2] * c.z, p.colour[3] * alpha };
            break;
        }
        case RuleKind::Lifetime: // 828C48F8
        {
            const float life = r.Number(u"Lifetime", now);
            if (p.over_life > 0.0f)
                p.over_life = 1.0f / (1.0f / p.over_life + life);
            else
                p.over_life = life > 0.0f ? 1.0f / life : 0.0f;
            p.age = p.over_life * time;
            break;
        }
        case RuleKind::Location: // 828B5470
        {
            const Vector v = r.Three(u"StartLocation", now);
            Add(p.place, r.IsLocal() ? v : Through(r.ToWorld(), v, kZYX, kXYZ, kXYZ));
            break;
        }
        case RuleKind::LocationEmitter: AtEmitter(r, p); break;
        case RuleKind::Sphere: OnSphere(r, p); break;
        case RuleKind::Cylinder: OnCylinder(r, p); break;
        case RuleKind::MeshRotation: // 828B8940
            if (e.mesh)
            {
                Vector v = r.Three(u"StartRotation", now);
                if (r.Yes(u"bInheritParent"))
                {
                    const Rotator own = r.ToWorld().ToRotator();
                    const auto one = [](int32_t a, float b) { return MulAdd(float(a) * 0x1.68p-8f, 0x1.6c16c2p-9f, b); };
                    v = { one(own.roll, v.x), one(own.pitch, v.y), one(own.yaw, v.z) };
                }
                p.mesh_turned = { MulAdd(v.x, 360.0f, p.mesh_turned.x), MulAdd(v.y, 360.0f, p.mesh_turned.y), MulAdd(v.z, 360.0f, p.mesh_turned.z) };
            }
            break;
        case RuleKind::MeshRotationRate: // 828B8A90
            if (e.mesh)
            {
                const Vector v = r.Three(u"StartRotationRate", now) * 360.0f;
                Add(p.mesh_start_spin, v), Add(p.mesh_spin, v);
            }
            break;
        case RuleKind::MeshRotationRateMultiplyLife: // 828B8C08
            if (e.mesh)
                p.mesh_spin = p.mesh_spin * r.Three(u"LifeMultiplier", p.age);
            break;
        case RuleKind::Orbit: // 82887438
        {
            ParticleOrbit& o = PartOf(p.orbits, at);
            const auto draw = [&](const char16_t* amount, const char16_t* options, const auto& give) {
                const Members how = Inside(m, rule, options);
                if (how.Get<bool>(u"bProcessDuringSpawn"))
                    give(r.Three(amount, how.Get<bool>(u"bUseEmitterTime") ? now : p.age));
            };
            draw(u"OffsetAmount", u"OffsetOptions", [&](const Vector& v) { Add(o.start, v), Add(o.offset, v); });
            draw(u"RotationAmount", u"RotationOptions", [&](const Vector& v) { Add(o.turned, v); });
            draw(u"RotationRateAmount", u"RotationRateOptions", [&](const Vector& v) { Add(o.start_rate, v), Add(o.rate, v); });
            break;
        }
        case RuleKind::ParameterDynamic: SetParameters(r, p, true); break;
        case RuleKind::Rotation: // 828B9108
            p.turned = float(double(r.Number(u"StartRotation", now)) * kTurn + double(p.turned));
            break;
        case RuleKind::RotationRate: // 828B9178
        {
            const float v = float(double(r.Number(u"StartRotationRate", now)) * kTurn);
            p.spin += v, p.start_spin += v;
            break;
        }
        case RuleKind::Size: // 828B9390
        {
            const Vector v = r.Three(u"StartSize", now);
            Add(p.size, v), Add(p.start_size, v);
            break;
        }
        case RuleKind::SizeMultiplyLife: SizeByAge(r, p); break; // 828B9668
        case RuleKind::SizeScaleByTime: PartOf(p.clocks, at) = time; break; // 828B9B30
        case RuleKind::SubUV: StartImages(r, p, nullptr, time); break;
        case RuleKind::SubUVMovie: StartImages(r, p, &PartOf(p.movies, at), time); break;
        case RuleKind::TypeDataMesh: // 828BC6B0
            if (r.Yes(u"bAllowMotionBlur"))
                p.mesh_number = e.meshes++;
            break;
        case RuleKind::Velocity: StartVelocity(r, p); break;
        case RuleKind::VelocityInheritParent: // 828C2508
        {
            Vector v = Field<Vector>(m, *e.effect, u"PartSysVelocity");
            if (r.IsLocal())
                v = Through(r.FromWorld(), v, kYZX);
            v = r.Three(u"Scale", now) * v;
            Add(p.velocity, v), Add(p.start_velocity, v);
            break;
        }
        case RuleKind::VelocityOverLifetime: // 828C26B8
            if (r.Yes(u"Absolute"))
                p.velocity = p.start_velocity = r.Three(u"VelOverLife", p.age) * r.WantedScale();
            break;
        case RuleKind::Unknown: throw NotWritten("particles with a rule of another kind");
        default: break; // nothing at the start
        }
    }

    void ApplyInTime(ScriptMachine& m, EngineState& state, Emitter& e, ScriptObject& rule, const ScriptObject* finest, float seconds)
    {
        const Rule r{ m, state, e, rule, finest };
        const auto place = e.places.find(finest);
        const int32_t at = place == e.places.end() ? -1 : place->second;
        const float now = e.time;
        switch (KindOf(m, state, rule))
        {
        case RuleKind::Acceleration: // 828BB5D8
        {
            const bool turns = r.Yes(u"bAlwaysInWorldSpace") && r.IsLocal();
            const Matrix a = turns ? r.FromWorld() : Matrix{};
            Each(e, [&](Particle& p) {
                const Vector& push = PartOf(p.pushes, at);
                const Vector v = (turns ? Through(a, push, kYZX, kXZY, kXZY) : push) * seconds;
                Add(p.velocity, v), Add(p.start_velocity, v);
            });
            break;
        }
        case RuleKind::AccelerationOverLifetime: // 828BBE30
        {
            const bool turns = r.Yes(u"bAlwaysInWorldSpace") && r.IsLocal();
            const Matrix a = turns ? r.FromWorld() : Matrix{};
            Each(e, [&](Particle& p) {
                Vector v = r.Three(u"AccelOverLife", p.age);
                v = (turns ? Through(a, v, kZYX, kXYZ, kXYZ) : v) * seconds;
                Add(p.velocity, v), Add(p.start_velocity, v);
            });
            break;
        }
        case RuleKind::AttractorPoint: Attract(r, seconds); break;
        case RuleKind::ColourOverLife: // 828C38F0
            Each(e, [&](Particle& p) {
                const Vector c = r.Three(u"ColorOverLife", p.age);
                p.colour = { c.x, c.y, c.z, r.Number(u"AlphaOverLife", p.age) };
            });
            break;
        case RuleKind::ColourScaleOverLife: // 828C3D50
        {
            const bool all = r.Yes(u"bEmitterTime");
            Each(e, [&](Particle& p) {
                const float t = all ? now : p.age;
                const Vector c = r.Three(u"ColorScaleOverLife", t);
                const float alpha = r.Number(u"AlphaScaleOverLife", t);
                p.colour = { p.colour[0] * c.x, p.colour[1] * c.y, p.colour[2] * c.z, p.colour[3] * alpha };
            });
            break;
        }
        case RuleKind::KillBox: KillIn(r); break;
        case RuleKind::MeshRotationRateMultiplyLife: // 828B8CC8
            if (e.mesh)
                Each(e, [&](Particle& p) { p.mesh_spin = p.mesh_spin * r.Three(u"LifeMultiplier", p.age); });
            break;
        case RuleKind::Orbit: // 82887660
            Each(e, [&](Particle& p) {
                ParticleOrbit& o = PartOf(p.orbits, at);
                const auto draw = [&](const char16_t* amount, const char16_t* options, Vector& to) {
                    const Members how = Inside(m, rule, options);
                    if (how.Get<bool>(u"bProcessDuringUpdate"))
                        Add(to, r.Three(amount, how.Get<bool>(u"bUseEmitterTime") ? now : p.age));
                };
                draw(u"OffsetAmount", u"OffsetOptions", o.offset);
                draw(u"RotationAmount", u"RotationOptions", o.turned);
                draw(u"RotationRateAmount", u"RotationRateOptions", o.rate);
            });
            break;
        case RuleKind::ParameterDynamic: // 828879A8
            Each(e, [&](Particle& p) { SetParameters(r, p, false); });
            break;
        case RuleKind::SizeMultiplyLife: // 828B9738
            Each(e, [&](Particle& p) { SizeByAge(r, p); });
            break;
        case RuleKind::SizeScaleByTime: // 828B9B58
        {
            const bool x = r.Yes(u"bEnableX"), y = r.Yes(u"bEnableY"), z = r.Yes(u"bEnableZ");
            Each(e, [&](Particle& p) {
                float& clock = PartOf(p.clocks, at);
                clock += seconds;
                const Vector v = r.Three(u"SizeScaleByTime", clock);
                p.size = p.size * Vector{ x ? v.x : 1.0f, y ? v.y : 1.0f, z ? v.z : 1.0f };
            });
            break;
        }
        case RuleKind::SubUV: GoOnWithImages(r, at, seconds, false); break;
        case RuleKind::SubUVMovie: GoOnWithImages(r, at, seconds, true); break;
        case RuleKind::VelocityOverLifetime: ScaleVelocity(r); break;
        case RuleKind::Unknown: throw NotWritten("particles with a rule of another kind");
        default: break; // nothing as time passes
        }
    }
}
