#include "light_environments.h"

#include "components.h"
#include "aims.h"
#include "byte_reader.h"
#include "package.h"
#include "scalar_math.h"
#include "sequences.h"
#include "text.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <random>

namespace Native
{
    float LightOf(uint8_t stored)
    {
        static const std::array<float, 256> kPowers = [] {
            std::array<float, 256> all{};
            for (size_t i = 0; i < all.size(); i++)
                all[i] = float(std::pow(double(i) / 255.0, 2.2));
            return all;
        }();
        return kPowers[stored];
    }

    namespace
    {
        constexpr float kSmall = 1.0e-8f, kWhite = 3.544907808303833f; // twice the root of pi: what makes light from all around white
        constexpr double kDegree = 0.017453292519943295;
        constexpr uint32_t kDynamic = 0x10000000, kComposite = 0x08000000;

        bool Is(ScriptMachine& m, const ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(o.type->id, m.Program().Find(cls)); }
        float Greatest(float a, float b) { return a - b >= 0.0f ? a : b; }
        float Between(float v, float low, float high) { return v < low ? low : v >= high ? high : v; }
        Vector Less(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        // Lights shine along their z axis, and actors look along x.
        Matrix AlongX()
        {
            Matrix swap;
            swap.m = { { { 0, 0, 1, 0 }, { 0, 1, 0, 0 }, { 1, 0, 0, 0 }, { 0, 0, 0, 1 } } };
            return swap;
        }
        Vector Times(const Vector& a, float by) { return { a.x * by, a.y * by, a.z * by }; }

        // Of the length 1, for a direction with that squared length. Nothing for one that is hardly there.
        Vector Unit(const Vector& v, float squared)
        {
            if (squared == 1.0f)
                return v;
            return squared < kSmall ? Vector{} : Times(v, float(1.0 / std::sqrt(double(squared))));
        }

        // The lights that something takes part in, a bit for each flag of the structure, the first at the top
        uint32_t ChannelsOf(const Members& of)
        {
            uint32_t bits = 0, bit = 0x80000000;
            for (const ObjectVariable& v : of.Type().variables)
                bits |= *reinterpret_cast<const bool*>(of.Data() + v.offset) ? bit : 0, bit >>= 1;
            return bits;
        }
        uint32_t ChannelsOf(ScriptMachine& m, ScriptObject& o) { return ChannelsOf(Inside(m, o, u"LightingChannels")); }
        void SetChannels(ScriptMachine& m, ScriptObject& o, uint32_t bits)
        {
            const Members to = Inside(m, o, u"LightingChannels");
            uint32_t bit = 0x80000000;
            for (const ObjectVariable& v : to.Type().variables)
                *reinterpret_cast<bool*>(to.Data() + v.offset) = (bits & bit) != 0, bit >>= 1;
        }

        Colour ColourIn(const Members& of) { return { of.Get<float>(u"R"), of.Get<float>(u"G"), of.Get<float>(u"B"), of.Get<float>(u"A") }; }
        // A stored colour as light; how much covers is as it is.
        Colour Bright(const Members& of)
        {
            return { LightOf(of.Get<uint8_t>(u"R")), LightOf(of.Get<uint8_t>(u"G")), LightOf(of.Get<uint8_t>(u"B")), float(of.Get<uint8_t>(u"A")) * 0.003921569f };
        }
        // 82301328: the other way, with the strength apart
        void Store(const Colour& light, const Members& colour, float& strength)
        {
            const float most = Greatest(light.r, Greatest(light.g, light.b));
            strength = 1.0e-5f - most >= 0.0f ? 1.0e-5f : most;
            const Colour c = light * (1.0f / strength);
            const auto byte = [](float v) { return uint8_t(std::clamp(WholeNumber(v * 255.0f), 0, 255)); }; // 8230EEA8
            const auto root = [&](float v) { return byte(float(Exp(double(float(Log(double(v)))) * 0.45454543828964233))); };
            colour.Get<uint8_t>(u"R") = root(c.r);
            colour.Get<uint8_t>(u"G") = root(c.g);
            colour.Get<uint8_t>(u"B") = root(c.b);
            colour.Get<uint8_t>(u"A") = byte(c.a);
        }
        // Towards grey of the same strength
        Colour Faded(const Colour& c, float grey, float by) { return { (grey - c.r) * by + c.r, (grey - c.g) * by + c.g, (grey - c.b) * by + c.b, -c.a * by + c.a }; }

        std::u16string PackageOf(const ScriptObject& o) { return Folded(o.path.substr(0, o.path.find(u'.'))); }

        // 82766A70: that of the level whose surroundings count, which another may bring along
        ScriptObject& InfoOf(ScriptMachine& m, const EngineState& state)
        {
            ScriptObject* info = Steps::WorldInfo(state);
            if (!info)
                throw ScriptError("a world without a level");
            const ScriptArray& more = Field<ScriptArray>(m, *info, u"StreamingLevels");
            ScriptObject* first = more.count > 0 ? reinterpret_cast<ScriptObject**>(more.data)[0] : nullptr;
            ScriptObject* loaded = first ? Field<ScriptObject*>(m, *first, u"LoadedLevel") : nullptr;
            if (loaded && Is(m, *first, u"Engine.LevelStreamingPersistent"))
                for (const Level& level : state.levels)
                    if (level.object == loaded && !level.actors.empty())
                        return *level.actors[0];
            return *info;
        }

        // Lights.

        bool Forced(ScriptMachine& m, ScriptObject& light) { return Field<bool>(m, light, u"bForceDynamicLight") || Field<ScriptObject*>(m, light, u"LightEnvironment"); }
        // 823F9B18: whether it shines on what is in another package.
        bool ShinesInto(ScriptMachine& m, const EngineState& state, ScriptObject& light, const std::u16string& package)
        {
            const std::u16string own = PackageOf(light);
            if (own != package && std::find(state.own_light.begin(), state.own_light.end(), package) != state.own_light.end() && IsStored(m, light))
                return false;
            if (!Field<bool>(m, light, u"bOnlyAffectSameAndSpecifiedLevels") || own == package)
                return true;
            const ScriptArray& others = Field<ScriptArray>(m, light, u"OtherLevelsToAffect");
            for (int32_t i = 0; i < others.count; i++)
                if (Folded(m.World().Names().Text(reinterpret_cast<const ScriptName*>(others.data)[i])) == package)
                    return true;
            return false;
        }

        bool HasPlace(ScriptMachine& m, const ScriptObject& light) { return Is(m, light, u"Engine.PointLightComponent"); }
        Vector PlaceOf(ScriptMachine& m, ScriptObject& light)
        {
            const Matrix& at = Field<Matrix>(m, light, u"LightToWorld");
            return { at.m[3][0], at.m[3][1], at.m[3][2] };
        }
        Vector AxisOf(ScriptMachine& m, ScriptObject& light)
        {
            const Matrix& to = Field<Matrix>(m, light, u"WorldToLight");
            return { to.m[0][2], to.m[1][2], to.m[2][2] };
        }
        // A spot light's angles in radians, which may not be half a turn
        void AnglesOf(ScriptMachine& m, ScriptObject& light, float& inner, float& outer)
        {
            constexpr float kRadians = float(kDegree), kWidest = 1.5543429851531982f;
            const float degrees = Field<float>(m, light, u"InnerConeAngle");
            inner = degrees < 0.0f ? 0.0f : degrees >= 89.0f ? 89.0f : degrees;
            const float least = MulAdd(inner, kRadians, 0.001f), wanted = Field<float>(m, light, u"OuterConeAngle") * kRadians;
            inner = inner * kRadians;
            outer = Between(wanted, least, kWidest);
        }

        // Function 344: 823F9A48, 824474B8, 82482360. Whether it gets to something that large at all.
        bool Reaches(ScriptMachine& m, ScriptObject& light, const Vector& at, float radius)
        {
            if (HasPlace(m, light))
            {
                const Vector to = Less(at, PlaceOf(m, light));
                const float far_away = Field<float>(m, light, u"Radius") + radius;
                if (!(MulAdd(to.y, to.y, MulAdd(to.z, to.z, to.x * to.x)) <= far_away * far_away))
                    return false;
            }
            if (Field<bool>(m, light, u"bUseVolumes") && (Field<ScriptArray>(m, light, u"InclusionConvexVolumes").count || Field<ScriptArray>(m, light, u"ExclusionConvexVolumes").count))
                throw NotWritten("a light that only shines in some places");
            if (!Is(m, light, u"Engine.SpotLightComponent"))
                return true;
            float inner, outer;
            AnglesOf(m, light, inner, outer);
            const float sine = float(Sin(double(outer))), cosine = float(Cos(double(outer)));
            const Vector axis = AxisOf(m, light), from = PlaceOf(m, light);
            const float back = radius / sine;
            const Vector p = Less(at, { from.x - axis.x * back, from.y - axis.y * back, from.z - axis.z * back });
            const float along = MulAdd(axis.x, p.x, MulAdd(axis.z, p.z, axis.y * p.y));
            if (!(along > 0.0f && along * along >= MulAdd(p.x, p.x, MulAdd(p.z, p.z, p.y * p.y)) * cosine * cosine))
                return false;
            const Vector q = Less(at, from);
            const float behind = -MulAdd(axis.x, q.x, MulAdd(axis.z, q.z, axis.y * q.y)), squared = MulAdd(q.x, q.x, MulAdd(q.z, q.z, q.y * q.y));
            return !(behind > 0.0f && behind * behind >= squared * sine * sine) || squared <= radius * radius;
        }

        struct From // function 352: a place, or a direction if `is_place` is 0
        {
            Vector at;
            float is_place = 0;
        };
        From Origin(ScriptMachine& m, ScriptObject& light)
        {
            if (HasPlace(m, light))
                return { PlaceOf(m, light), 1.0f };
            if (Is(m, light, u"Engine.DirectionalLightComponent")) // 823BA1D8
            {
                const Vector axis = AxisOf(m, light);
                const float distance = Field<float>(m, light, u"TraceDistance");
                return { { -axis.x * distance, -axis.y * distance, -axis.z * distance }, 0.0f };
            }
            return { { 0.0f, 0.0f, 1.0f }, 0.0f };
        }

        // Function 360: 823FC010, 824479C8, 82482838. How strong it is at a place.
        Colour Direct(ScriptMachine& m, ScriptObject& light, const Vector& at)
        {
            if (!Field<bool>(m, light, u"bEnabled"))
                return { 0.0f, 0.0f, 0.0f, 1.0f };
            const float strength = Field<float>(m, light, u"Brightness");
            Colour c = Bright(Inside(m, light, u"LightColor")) * strength;
            if (!HasPlace(m, light))
                return c;
            const Vector from = PlaceOf(m, light), d = Less(from, at);
            const float by = 1.0f / Field<float>(m, light, u"Radius");
            const float x = d.x * by, y = d.y * by, z = d.z * by;
            const float left = Greatest(1.0f - MulAdd(x, x, MulAdd(z, z, y * y)), 0.0f);
            c = c * float(Exp(double(float(Log(double(left)))) * double(Field<float>(m, light, u"FalloffExponent"))));
            if (!Is(m, light, u"Engine.SpotLightComponent"))
                return c;
            float inner, outer;
            AnglesOf(m, light, inner, outer);
            const float edge = float(Cos(double(outer))), middle = float(Cos(double(inner)));
            const Vector q = Less(at, from), n = Unit(q, MulAdd(q.x, q.x, MulAdd(q.z, q.z, q.y * q.y))), axis = AxisOf(m, light);
            const float t = Between((MulAdd(axis.x, n.x, MulAdd(axis.z, n.z, axis.y * n.y)) - edge) / (middle - edge), 0.0f, 1.0f);
            return c * (t * t);
        }
        // Function 364 (823FC0C8): and what it throws back from what it hits
        Colour Bounced(ScriptMachine& m, ScriptObject& light, const Vector& at) { return Direct(m, light, at) * Bright(Inside(m, light, u"LightEnv_BouncedModulationColor")) * Field<float>(m, light, u"LightEnv_BouncedLightBrightness"); }

        // 823DC0E8
        ColourWaves OfSky(ScriptMachine& m, ScriptObject& environment, ScriptObject& light)
        {
            const Colour back = Bright(Inside(m, light, u"LightEnv_BouncedModulationColor")) * Field<float>(m, light, u"LightEnv_BouncedLightBrightness") * Field<float>(m, environment, u"BouncedLightingFactor");
            const Colour above = Bright(Inside(m, light, u"LightColor")) * Field<float>(m, light, u"Brightness"), below = Bright(Inside(m, light, u"LowerColor")) * Field<float>(m, light, u"LowerBrightness");
            ColourWaves w;
            w.Add(WavesFromAbove(), below * back + above);
            w.Add(WavesFromBelow(), above * back + below);
            return w;
        }

        // Light environments.

        // 823DC9A8
        void Measure(ScriptMachine& m, EngineState& state, ScriptObject& environment, Surroundings& s)
        {
            enum : uint8_t { kOwner, kGiven, kLit };
            const uint8_t method = Field<uint8_t>(m, environment, u"BoundsMethod");
            const bool own_channels = Field<bool>(m, environment, u"bOverrideOwnerLightingChannels");
            bool any = false;
            const auto include = [&](ScriptObject& c) {
                const Members of = Inside(m, c, u"Bounds");
                const Box box{ of.Get<Vector>(u"Origin"), of.Get<Vector>(u"BoxExtent") };
                const float radius = of.Get<float>(u"SphereRadius");
                if (!any)
                    s.bounds = box, s.radius = radius, s.channels = ChannelsOf(m, c);
                else
                    Widen(s.bounds, s.radius, box, radius), s.channels |= ChannelsOf(m, c);
                any = true;
            };
            ScriptObject* owner = Field<ScriptObject*>(m, environment, u"Owner");
            if (owner && (method == kOwner || (method == kGiven && !own_channels)))
            {
                for (int32_t i = 0; i < Field<ScriptArray>(m, *owner, u"Components").count; i++)
                    if (ScriptObject* c = reinterpret_cast<ScriptObject**>(Field<ScriptArray>(m, *owner, u"Components").data)[i]; c && !Field<bool>(m, *c, u"bAttached"))
                        AttachComponent(m, state, *c, owner, ActorToWorld(m, *owner));
                s.bounds = {}, s.radius = 0.0f, s.channels = 0x80000000;
                const ScriptArray& all = Field<ScriptArray>(m, *owner, u"AllComponents");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* c = reinterpret_cast<ScriptObject**>(all.data)[i]; c && Is(m, *m.Use(c), u"Engine.PrimitiveComponent") && Field<ScriptObject*>(m, *c, u"LightEnvironment") == &environment)
                        include(*c);
                s.package = PackageOf(*owner);
            }
            if (method == kGiven)
            {
                const Members given = Inside(m, environment, u"OverriddenBounds");
                s.bounds = { given.Get<Vector>(u"Origin"), given.Get<Vector>(u"BoxExtent") };
                s.radius = given.Get<float>(u"SphereRadius");
            }
            if (method == kLit)
            {
                const ScriptArray& lit = Field<ScriptArray>(m, environment, u"AffectedComponents");
                any = false;
                for (int32_t i = 0; i < lit.count; i++)
                    if (ScriptObject* c = reinterpret_cast<ScriptObject**>(lit.data)[i])
                        include(*c);
                if (lit.count <= 0)
                    s.bounds = { {}, { 1.0f, 1.0f, 1.0f } }, s.radius = 1.0f, s.channels |= 0x7FFFFFFF;
            }
            const float scale = Field<float>(m, environment, u"LightingBoundsScale");
            s.bounds.extent = Times(s.bounds.extent, scale);
            s.radius = scale * s.radius;
            if (own_channels)
                s.channels = ChannelsOf(Inside(m, environment, u"OverriddenLightingChannels"));
            s.place = s.bounds.centre;

            const int32_t points = Field<int32_t>(m, environment, u"NumVolumeVisibilitySamples");
            if (int32_t(s.points.size()) == points)
                return;
            s.points.clear();
            uint32_t seed = 0;
            const auto next = [&] {
                seed = seed * 196314165u + 907633515u;
                const float f = std::bit_cast<float>((seed & 0x7FFFFF) | 0x3F800000);
                return MulSub(f - std::trunc(f), 2.0f, 1.0f);
            };
            for (int32_t i = 1; i < points; i++)
            {
                Vector& p = s.points.emplace_back();
                p.z = next(), p.y = next(), p.x = next();
            }
            s.points.push_back({});
        }

        // 823E0D80
        bool Matters(ScriptMachine& m, const EngineState& state, const Surroundings& s, ScriptObject& light, const Vector& at)
        {
            if (!Field<bool>(m, light, u"bEnabled"))
                return false;
            uint32_t channels = ChannelsOf(m, light) & ~kDynamic;
            if (channels & kComposite)
                channels = (channels & ~kComposite) | kDynamic;
            return (s.channels & channels & 0x7FFFFFFF) != 0 && (s.package.empty() || ShinesInto(m, state, light, s.package)) && Reaches(m, light, at, s.radius);
        }

        // 823E0930: from how many of the points inside it is seen, as a part of all. Nothing if from none.
        std::optional<float> Seen(ScriptMachine& m, EngineState& state, ScriptObject& environment, const Surroundings& s, ScriptObject& light)
        {
            constexpr uint32_t kShadow = 0x2397;
            if (Is(m, light, u"Engine.SkyLightComponent") || !Field<bool>(m, light, u"CastShadows") || !Field<bool>(m, light, u"CastStaticShadows"))
                return 1.0f;
            const From from = Origin(m, light);
            Vector centre = s.place;
            if (Field<bool>(m, environment, u"bTraceFromClosestBoundsPoint") || Field<bool>(m, environment, u"bUseBooleanEnvironmentShadowing"))
            {
                Vector to = Less(from.at, Times(s.place, from.is_place));
                to.Normalize();
                centre = s.place + Times(to, s.radius);
            }
            int32_t seen = 0;
            for (const Vector& p : s.points)
            {
                const Vector end{ centre.x + p.x * s.bounds.extent.x, centre.y + p.y * s.bounds.extent.y, centre.z + p.z * s.bounds.extent.z };
                const Vector start = Less(from.at, Times(end, from.is_place)) + end;
                seen += !WorldLine(m, state, Field<ScriptObject*>(m, environment, u"Owner"), start, end, {}, kShadow, &light).actor;
            }
            const float part = float(seen) / float(s.points.size());
            return part > 0.0f ? std::optional(part) : std::nullopt;
        }

        // 823E0E60. `shaded` gets what is in shadow of the strongest light, `around` what that light and its shadow are made of.
        void AddLight(ScriptMachine& m, EngineState& state, ScriptObject& environment, const Surroundings& s, ScriptObject& light, ColourWaves& lit, ColourWaves& shaded, ColourWaves& around, const Vector& at, bool moving)
        {
            if (!Matters(m, state, s, light, at))
                return;
            const std::optional<float> seen = Seen(m, state, environment, s, light);
            if (!seen)
                return;
            const bool composite = Field<bool>(m, light, u"bCastCompositeShadow"), directed = Field<bool>(m, light, u"bAffectCompositeShadowDirection");
            ColourWaves& to = composite ? lit : shaded;
            ColourWaves some;
            if (Is(m, light, u"Engine.SkyLightComponent"))
            {
                const ColourWaves sky = OfSky(m, environment, light);
                to = to + sky;
                if (directed)
                    some = sky;
                else
                    some.Add(WavesAllAround(), sky.Even() * kWhite);
            }
            else
            {
                const From from = Origin(m, light);
                const Vector d = Less(from.at, Times(at, from.is_place)), n = Unit(d, MulAdd(d.y, d.y, MulAdd(d.x, d.x, d.z * d.z)));
                const Colour direct = Direct(m, light, at) * *seen, bounced = Bounced(m, light, at) * *seen;
                if (!moving || (!Field<bool>(m, environment, u"bForceNonCompositeDynamicLights") && !Field<ScriptObject*>(m, light, u"Function"))) // else it lights things itself
                    to.Add(WavesTowards(n), direct);
                ColourWaves back;
                back.Add(WavesTowards({ -n.x, -n.y, -n.z }), bounced);
                shaded = shaded + back * Field<float>(m, environment, u"BouncedLightingFactor");
                if (directed)
                    some.Add(WavesTowards(n), direct);
                else
                    some.Add(WavesAllAround(), direct * (1.0f / kWhite));
            }
            if (!composite)
                return;
            const Colour dark = ColourIn(Inside(m, light, u"ModShadowColor"));
            around.Add(WavesAllAround(), some.Even() * kWhite * dark);
            around.r = around.r + some.r * (1.0f - dark.r);
            around.g = around.g + some.g * (1.0f - dark.g);
            around.b = around.b + some.b * (1.0f - dark.b);
        }

        // Its strongest light, and with the rest of it from all around
        void Split(ColourWaves& around, Strongest& to)
        {
            if (TakeStrongest(around, to.direction, to.colour, 1.0f))
                to.all = to.colour + PartOf(around, WavesAllAround());
            else
                to.direction = {}, to.colour = to.all = { 0.0f, 0.0f, 0.0f, 1.0f };
        }

        // How far somebody is from the shadow of the strongest light. 823BA300, 82482B08

        constexpr float kDepth = 1.5259021893143654e-05f; // one of 65535
        int32_t Whole(float v) { return v >= -1.0e6f ? int32_t(std::min(v, 1.0e6f)) : -1000000; }

        // What was stored with such a light: how deep it shines, in steps across
        struct ShadowMap
        {
            const std::vector<uint16_t>& depths;
            Matrix to;
            Vector least, most;
            int32_t width, height;
            float Across(int32_t at) const { return float(at) / float(width - 1); }
            float Up(int32_t at) const { return float(at) / float(height - 1); }
            float Depth(int32_t x, int32_t y) const
            {
                const size_t at = size_t(y) * size_t(width) + size_t(x);
                return at < depths.size() ? float(depths[at]) : throw ScriptError("a shadow of a strongest light that is not all there");
            }
            float Row(const Vector& p, size_t i) const { return MulAdd(to.m[0][i], p.x, MulAdd(to.m[2][i], p.z, to.m[1][i] * p.y)) + to.m[3][i]; }
            float RowOfSpot(const Vector& p, size_t i) const { return MulAdd(to.m[1][i], p.y, MulAdd(to.m[0][i], p.x, to.m[2][i] * p.z)) + to.m[3][i]; } // the same, added up in another order
        };
        std::optional<ShadowMap> ShadowMapOf(ScriptMachine& m, const EngineState& state, ScriptObject& light)
        {
            const auto it = state.shadow_maps.find(&light);
            if (it == state.shadow_maps.end() || it->second.empty())
                return std::nullopt;
            const Members info = Inside(m, light, u"DominantLightShadowInfo"), within = info.Inside(u"LightSpaceImportanceBounds");
            return ShadowMap{ it->second, info.Get<Matrix>(u"WorldToLight"), within.Get<Vector>(u"Min"), within.Get<Vector>(u"Max"), info.Get<int32_t>(u"ShadowMapSizeX"), info.Get<int32_t>(u"ShadowMapSizeY") };
        }

        // `known`: this already says whether the light gets there
        float ToShadowOfSun(ScriptMachine& m, const EngineState& state, ScriptObject& light, const Vector& centre, float radius, float start, bool& known)
        {
            const std::optional<ShadowMap> map = ShadowMapOf(m, state, light);
            if (!map)
            {
                ScriptObject* const owner = Field<ScriptObject*>(m, light, u"Owner");
                if (!owner)
                    throw ScriptError("a strongest light that belongs to nothing");
                known = Field<bool>(m, *owner, u"bMovable");
                return 0.0f;
            }
            known = true;
            const Vector p{ map->Row(centre, 0), map->Row(centre, 1), map->Row(centre, 2) }, &least = map->least, &most = map->most;
            if (radius + p.z < least.z)
                return 0.0f;
            const float width = float(map->width), height = float(map->height), x_size = most.x - least.x, y_size = most.y - least.y, by_x = 1.0f / x_size, by_y = 1.0f / y_size;
            const float half = std::sqrt(MulAdd(y_size / height, y_size / height, (x_size / width) * (x_size / width))) * 0.5f;
            const auto first = [&](float at, float from, float steps, float by) { return std::max(Whole(((at - radius) - start - from) * steps * by), 0); };
            const auto last = [&](float at, float from, int32_t steps, float by) { return std::min(Whole(((radius + at) + start - from) * float(steps) * by), steps - 1); };
            const int32_t x_first = first(p.x, least.x, width, by_x), x_last = last(p.x, least.x, map->width, by_x), y_last = last(p.y, least.y, map->height, by_y);
            float best = start;
            for (int32_t y = first(p.y, least.y, height, by_y); y <= y_last && best > 0.0f; y++)
            {
                const float up = MulAdd(map->Up(y), y_size, least.y) - p.y;
                for (int32_t x = x_first; x <= x_last && best > 0.0f; x++)
                {
                    const float depth = MulAdd(map->Depth(x, y) * (most.z - least.z), kDepth, least.z), across = MulAdd(map->Across(x), x_size, least.x) - p.x;
                    const float deep = (p.z - depth >= 0.0f ? depth : p.z) - p.z;
                    const float far_away = Greatest((std::sqrt(MulAdd(across, across, MulAdd(deep, deep, up * up))) - half) - radius, 0.0f);
                    best = far_away < best ? far_away : best;
                }
            }
            return best;
        }

        float ToShadowOfSpot(ScriptMachine& m, const EngineState& state, ScriptObject& light, const Vector& centre, float radius, float start, bool& known)
        {
            float inner, cone;
            AnglesOf(m, light, inner, cone);
            const Vector d = Less(centre, PlaceOf(m, light)), axis = AxisOf(m, light);
            const float away = std::sqrt(MulAdd(d.y, d.y, MulAdd(d.x, d.x, d.z * d.z))), reach = Field<float>(m, light, u"Radius");
            float outside = away; // of what it shines on
            if (double(away) > 0.0001)
            {
                const float angle = float(Acos(double(Between(MulAdd(axis.y, d.y, MulAdd(axis.x, d.x, axis.z * d.z)) / away, -1.0f, 1.0f)))) - cone;
                float beside = 0.0f, along = away;
                if (angle > 0.0f)
                {
                    constexpr float kQuarter = 1.5707963705062866f;
                    beside = angle < kQuarter ? float(Sin(double(angle))) * away : away, along = angle < kQuarter ? float(Cos(double(angle))) * away : 0.0f;
                }
                const float beyond = -(along - reach) >= 0.0f ? 0.0f : along - reach;
                outside = std::sqrt(MulAdd(beyond, beyond, beside * beside));
            }
            outside = Greatest(outside - radius, 0.0f);
            const std::optional<ShadowMap> map = ShadowMapOf(m, state, light);
            known = map.has_value();
            if (!map)
                return outside;
            const Vector &least = map->least, &most = map->most;
            const float width = float(map->width), height = float(map->height);
            {
                const float x = (most.x - least.x) / width, y = (most.y - least.y) / height;
                if (outside >= MulAdd(std::sqrt(MulAdd(x, x, y * y)), 0.5f, start))
                    return start;
            }
            const Vector p{ map->Row(centre, 0), map->RowOfSpot(centre, 1), map->RowOfSpot(centre, 2) };
            if (p.z + radius < least.z)
                return start;
            const float by = 1.0f / most.z, left = by * (p.z * least.x), low = (least.y * p.z) * by, x_size = by * (most.x * p.z) - left, y_size = (most.y * p.z) * by - low;
            const float by_x = 1.0f / x_size, by_y = 1.0f / y_size, x_step = x_size / width, y_step = y_size / height, half = std::sqrt(MulAdd(y_step, y_step, x_step * x_step)) * 0.5f;
            const float length = std::sqrt(MulAdd(p.x, p.x, p.y * p.y) + p.z * p.z);
            const auto cell = [](float at, int32_t steps, float by_size) { return std::clamp(Whole((at * float(steps)) * by_size), 0, steps - 1); };
            const int32_t x_first = cell((((p.x - radius) - start) - half) - left, map->width, by_x), x_last = cell((((p.x + half) + radius) + start) - left, map->width, by_x);
            const int32_t y_first = cell((((p.y - radius) - start) - half) - low, map->height, by_y), y_last = cell((((p.y + half) + radius) + start) - low, map->height, by_y);
            constexpr float kShortest = 9.999999747378752e-05f;
            const float corner = std::sqrt(MulAdd(most.z, most.z, MulAdd(most.x, most.x, most.y * most.y))), deepest = corner - kShortest >= 0.0f ? corner : kShortest, edge = float(Cos(double(cone)));
            float best = start;
            for (int32_t y = y_first; y <= y_last && best > 0.0f; y++)
            {
                const float up = MulAdd(map->Up(y), y_size, low);
                for (int32_t x = x_first; x <= x_last && best > 0.0f; x++)
                {
                    const float depth = (map->Depth(x, y) * deepest) * kDepth, across = MulAdd(map->Across(x), x_size, left);
                    const Vector n = Unit({ across, up, p.z }, MulAdd(up, up, across * across) + p.z * p.z);
                    if (!(n.z > edge))
                        continue;
                    const Vector q = Less(Times(n, length - depth >= 0.0f ? depth : length), p);
                    const float far_away = Greatest((std::sqrt(MulAdd(q.x, q.x, MulAdd(q.z, q.z, q.y * q.y))) - half) - radius, 0.0f);
                    best = far_away < best ? far_away : best;
                }
            }
            const float beyond = (away - reach) - radius;
            return beyond >= 0.0f && best < start ? (beyond - best >= 0.0f ? beyond : best) : best;
        }

        // 823E2098: the strongest light of the level that something is in, and how far it is from its shadow
        ScriptObject* StrongestAround(ScriptMachine& m, EngineState& state, ScriptObject& environment, const Surroundings& s, float& distance)
        {
            const float start = distance = Field<float>(m, environment, u"DominantShadowTransitionStartDistance");
            if (Field<bool>(m, environment, u"bForceCompositeAllLights"))
                return nullptr;
            ScriptObject* found = nullptr;
            bool known = false;
            const auto gets_there = [&](ScriptObject& light) { return Matters(m, state, s, light, s.place) && Seen(m, state, environment, s, light); };
            if (ScriptObject* const sun = state.strongest_sun)
                if (const float away = ToShadowOfSun(m, state, *sun, s.bounds.centre, s.radius, start, known); away < distance && (known || gets_there(*sun)))
                    distance = away, found = sun;
            constexpr double kLittle = 0.0001;
            float nearest = std::numeric_limits<float>::max();
            const auto consider = [&](ScriptObject& light, auto&& how_far) {
                const Vector d = Less(PlaceOf(m, light), s.place);
                const float squared = MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y));
                if (!(double(distance) > kLittle) && squared >= nearest)
                    return;
                const float away = how_far();
                if (!known && !gets_there(light))
                    return;
                if (!(away < distance) && (double(distance) >= kLittle || double(std::fabs(away - distance)) >= kLittle || squared >= nearest))
                    return;
                distance = away, found = &light, nearest = squared;
            };
            // For points the original asks whether the sun has already answered this. (Without a sun it reads what was left on the stack.)
            for (ScriptObject* const light : std::vector<ScriptObject*>(state.strongest_points.All()))
                if (light)
                    consider(*light, [&] {
                        const Vector d = Less(s.bounds.centre, PlaceOf(m, *light));
                        const float away = -MulSub(s.radius, 2.0f, std::sqrt(MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y)))) - Field<float>(m, *light, u"Radius");
                        return away < 0.0f ? 0.0f : away >= start ? start : away;
                    });
            for (ScriptObject* const light : std::vector<ScriptObject*>(state.strongest_spots.All()))
                if (light)
                    consider(*light, [&] { return ToShadowOfSpot(m, state, *light, s.bounds.centre, s.radius, start, known); });
            return found;
        }

        std::vector<ScriptObject*> GivenLights(ScriptMachine& m, ScriptObject& environment)
        {
            const ScriptArray& given = Field<ScriptArray>(m, environment, u"OverriddenLightComponents");
            ScriptObject** all = reinterpret_cast<ScriptObject**>(given.data);
            return { all, all + given.count };
        }

        // 823DD0C0: from lights that never change, and what is stored in the levels
        void GatherStill(ScriptMachine& m, EngineState& state, ScriptObject& environment, Surroundings& s, ScriptObject* strongest)
        {
            ColourWaves around;
            s.still_new = s.still_shadow_new = {};
            s.strongest_new.reach = 1.0f;
            const std::vector<ScriptObject*> given = GivenLights(m, environment);
            const auto add = [&](ScriptObject* light) {
                if (light)
                    AddLight(m, state, environment, s, *light, s.still_new, s.still_shadow_new, around, s.place, false);
            };
            if (given.empty())
            {
                const auto add_all = [&](const LightList& list) {
                    const std::vector<ScriptObject*> all = list.All();
                    std::for_each(all.begin(), all.end(), add);
                };
                add_all(state.still_lights);
                if (Field<bool>(m, environment, u"bForceCompositeAllLights"))
                    add(state.strongest_sun), add_all(state.strongest_points), add_all(state.strongest_spots);
                else if (Field<bool>(m, environment, u"bUseBooleanEnvironmentShadowing") && (!strongest || s.factor > Field<float>(m, environment, u"DominantShadowTransitionStartDistance") || !Seen(m, state, environment, s, *strongest)))
                    s.strongest_new.reach = 0.0f;

                // Of the level beneath, or else that and the first one together
                const bool for_people = Field<bool>(m, environment, u"bIsCharacterLightEnvironment");
                const auto stored_in = [&](const ScriptObject* level, float& weight) {
                    for (const Level& l : state.levels)
                        if (l.object == level && l.stored_light)
                            return StoredLightAt(m, state, *l.stored_light, s.bounds.centre, for_people, weight);
                    return ColourWaves{};
                };
                constexpr uint32_t kGround = 0x22084;
                const Vector& from = s.bounds.centre;
                const LineHit below = WorldLine(m, state, nullptr, from, { from.x, from.y, from.z - 262144.0f }, {}, kGround);
                float weight = 0.0f, first_weight = 0.0f;
                ColourWaves light;
                if (below.component)
                    if (ScriptObject* owner = Field<ScriptObject*>(m, *below.component, u"Owner"))
                        light = stored_in(Field<ScriptObject*>(m, *owner, u"Outer"), weight);
                constexpr double kAny = 1.0e-8;
                if (double(weight) > kAny)
                    light = light * (1.0f / weight);
                else
                {
                    const ColourWaves first = stored_in(state.levels.empty() ? nullptr : state.levels[0].object, first_weight);
                    light = double(first_weight) > kAny ? (light + first) * (1.0f / (first_weight + weight)) : ColourWaves{};
                }
                s.still_new = s.still_new + light;
                around = around + light;
            }
            std::for_each(given.begin(), given.end(), add);

            s.still_new.Add(WavesAllAround(), ColourIn(Inside(m, environment, u"AmbientGlow")) * 4.0f);
            const Vector& way = Field<Vector>(m, environment, u"AmbientShadowSourceDirection");
            around.Add(WavesTowards(Unit(way, MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)))), ColourIn(Inside(m, environment, u"AmbientShadowColor")));
            Split(around, s.strongest_new);
        }

        // 823DE310: from lights that may change
        void GatherMoving(ScriptMachine& m, EngineState& state, ScriptObject& environment, Surroundings& s)
        {
            ColourWaves around;
            s.moving = s.moving_shadow = {};
            if (Field<ScriptArray>(m, environment, u"OverriddenLightComponents").count == 0)
                for (ScriptObject* light : std::vector<ScriptObject*>(state.moving_lights.All()))
                    if (light)
                        AddLight(m, state, environment, s, *light, s.moving, s.moving_shadow, around, s.bounds.centre, true);
            Split(around, s.strongest_moving);
        }

        // 823DF258
        void DropLights(ScriptMachine& m, EngineState& state, Surroundings& s)
        {
            s.shadow = nullptr;
            for (ScriptObject* light : s.lights)
                DetachComponent(m, state, *light);
        }

        // 823EC350, 823EC640, 823EC7B8, 823EC4C8: one that is not used now, or a new one
        ScriptObject& LightFor(ScriptMachine& m, ScriptObject& environment, Surroundings& s, const char16_t* cls)
        {
            ScriptObject* light = nullptr;
            for (ScriptObject* l : s.lights)
                if (!light && !Field<bool>(m, *l, u"bAttached") && Is(m, *l, cls))
                    light = l;
            if (!light)
                s.lights.push_back(light = m.MakeObject(m.Program().Find(cls), &environment, {}, nullptr));
            SetChannels(m, *light, s.channels);
            Field<ScriptObject*>(m, *light, u"LightEnvironment") = &environment;
            return *light;
        }

        Surroundings& Of(ScriptMachine& m, EngineState& state, ScriptObject& environment)
        {
            const auto [it, made] = state.surroundings.try_emplace(&environment); // 823DC640
            if (made)
            {
                it->second.between_unseen = Field<float>(m, environment, u"InvisibleUpdateTime");
                it->second.between = Field<float>(m, environment, u"MinTimeBetweenFullUpdates");
            }
            return it->second;
        }

        Matrix At(const Vector& place)
        {
            Matrix at;
            at.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { place.x, place.y, place.z, 1 } } };
            return at;
        }

        // 823DE610: towards what was worked out last, which is reached when it is worked out again
        void Approach(ScriptMachine& m, const EngineState& state, ScriptObject& environment, Surroundings& s, float seconds, float between)
        {
            const float left = (s.looked + between) - Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds");
            const float t = Between(seconds / (1.0e-5f - left >= 0.0f ? 1.0e-5f : left), 0.0f, 1.0f), rest = 1.0f - t;
            s.still = s.still * rest + s.still_new * t;
            s.still_shadow = s.still_shadow * rest + s.still_shadow_new * t;
            s.strongest.reach = MulAdd(s.strongest_new.reach, t, s.strongest.reach * rest);
            const Vector d = Less(s.looked_from, s.place);
            const float way = std::sqrt(MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y))) * Field<float>(m, environment, u"ShadowInterpolationSpeed");
            s.looked_from = s.place;
            const float turned = way - 1.0f >= 0.0f ? 1.0f : way, old = 1.0f - turned;
            s.strongest.direction = Times(s.strongest.direction, old) + Times(s.strongest_new.direction, turned);
            s.strongest.colour = s.strongest.colour * old + s.strongest_new.colour * turned;
            s.strongest.all = s.strongest.all * old + s.strongest_new.all * turned;
        }
    }

    ScriptObject& LevelInfo(ScriptMachine& m, const EngineState& state) { return InfoOf(m, state); }

    ColourWaves StoredLightAt(ScriptMachine& m, const EngineState& state, const StoredLight& stored, const Vector& at, bool for_people, float& weight)
    {
        constexpr float kPi = 3.1415927f, kLoose = 1.0625f; // a cube is a little larger than its part of the one around it
        ColourWaves all;
        weight = 0.0f;
        ScriptObject& info = LevelInfo(m, state);
        // 82448070
        const auto of_sample = [&](const LightSample& sample) {
            const auto towards = [&](size_t i) {
                const float down = float(sample.directions[i]) * 0.012319971807301044f, around = MulSub(float(sample.directions[i + 1]), 0.02463994361460209f, kPi);
                const float side = float(Sin(double(down)));
                return WavesTowards({ float(Cos(double(around))) * side, float(Sin(double(around))) * side, float(Cos(double(down))) });
            };
            const auto colour = [&](size_t i) { // 82300F90
                const auto& c = sample.colours[i];
                if (c[0] == 0)
                    return Colour{ 0.0f, 0.0f, 0.0f, 1.0f };
                const float by = float(std::ldexp(1.0 / 255.0, int(c[0]) - 128));
                return Colour{ float(c[1]) * by, float(c[2]) * by, float(c[3]) * by, 1.0f };
            };
            const float strength = !for_people ? 1.0f : Field<float>(m, info, sample.in_shadow ? u"CharacterShadowedIndirectBrightness" : u"CharacterLitIndirectBrightness");
            const float contrast = !for_people ? 1.0f : Field<float>(m, info, sample.in_shadow ? u"CharacterShadowedIndirectContrastFactor" : u"CharacterLitIndirectContrastFactor");
            ColourWaves w;
            w.Add(towards(0), colour(0) * (contrast * strength));
            w.Add(towards(2), colour(1) * (contrast * strength));
            w.Add(WavesAllAround(), colour(2) * strength * (1.0f / contrast));
            return w;
        };

        struct Place
        {
            uint32_t cube;
            Vector centre;
            float extent;
        };
        std::vector<Place> left;
        if (!stored.cubes.empty())
            left.push_back({ 0, stored.centre, stored.extent });
        while (!left.empty())
        {
            const Place now = left.back();
            left.pop_back();
            const LightCube& cube = stored.cubes[now.cube];
            for (const LightSample& sample : cube.samples)
            {
                const Vector d = Less(sample.place, at);
                if (!(MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y)) < sample.radius * sample.radius))
                    continue;
                const float by = 1.0f / sample.radius, w = LessMul(std::sqrt(MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y))), by, 1.0f) * by;
                weight = w + weight;
                all = all + of_sample(sample) * w;
            }
            const float part = now.extent * 0.5f * kLoose, offset = now.extent - part;
            const auto sides = [&](float middle, float p) { return std::array{ (middle - offset) + part > p, p > (middle + offset) - part }; };
            const auto x = sides(now.centre.x, at.x), y = sides(now.centre.y, at.y), z = sides(now.centre.z, at.z);
            for (size_t i = 0; i < 8; i++)
                if (cube.parts[i] != LightCube::kNone && x[i >> 2] && y[i >> 1 & 1] && z[i & 1])
                    left.push_back({ cube.parts[i], { i & 4 ? now.centre.x + offset : now.centre.x - offset, i & 2 ? now.centre.y + offset : now.centre.y - offset, i & 1 ? now.centre.z + offset : now.centre.z - offset }, part });
        }
        return all;
    }

    void Widen(Box& box, float& radius, const Box& more, float its)
    {
        const Vector a = box.Low(), b = more.Low(), d = box.High(), e = more.High();
        const auto least = [](float x, float y) { return x - y >= 0.0f ? y : x; };
        const Vector low{ least(a.x, b.x), least(a.y, b.y), least(a.z, b.z) }, high{ Greatest(d.x, e.x), Greatest(d.y, e.y), Greatest(d.z, e.z) };
        const Vector half{ (high.x - low.x) * 0.5f, (high.y - low.y) * 0.5f, (high.z - low.z) * 0.5f }, centre = half + low;
        const auto far_side = [&](const Vector& from, float r) {
            const Vector v = Less(from, centre);
            return std::sqrt(MulAdd(v.y, v.y, MulAdd(v.x, v.x, v.z * v.z))) + r;
        };
        const float reach = Greatest(far_side(box.centre, radius), far_side(more.centre, its));
        const float corner = std::sqrt(MulAdd(half.z, half.z, MulAdd(half.x, half.x, half.y * half.y)));
        box = { centre, half };
        radius = corner - reach >= 0.0f ? reach : corner;
    }

    bool IsStill(ScriptMachine& m, ScriptObject& light)
    {
        ScriptObject* owner = Field<ScriptObject*>(m, light, u"Owner");
        return (!owner || Field<bool>(m, *owner, u"bStatic")) && !Field<ScriptObject*>(m, light, u"Function") && !Forced(m, light);
    }

    bool IsStored(ScriptMachine& m, ScriptObject& light)
    {
        ScriptObject* owner = Field<ScriptObject*>(m, light, u"Owner");
        return (!Is(m, light, u"Engine.SkyLightComponent") || IsStill(m, light)) && (!owner || Field<bool>(m, *owner, u"bStatic") || (Field<bool>(m, *owner, u"bNoDelete") && !Field<bool>(m, *owner, u"bMovable"))) &&
               !Forced(m, light);
    }

    bool IsInPicture(ScriptMachine& m, ScriptObject& light)
    {
        constexpr uint32_t kMoving = 0x10000000, kOfSurroundings = 0x08000000;
        if (!Field<bool>(m, light, u"UseDirectLightMap") || !IsStill(m, light))
            return true;
        const uint32_t channels = ChannelsOf(m, light);
        return Field<bool>(m, light, u"bCanAffectDynamicPrimitivesOutsideDynamicChannel") ? (channels & 0x1FFFFFFF & ~kOfSurroundings) != 0 : (channels & kMoving) != 0;
    }

    bool SharesChannels(ScriptMachine& m, ScriptObject& light, ScriptObject& component) { return (ChannelsOf(m, light) & ChannelsOf(m, component) & 0x7FFFFFFF) != 0; }

    bool LightReaches(ScriptMachine& m, const EngineState& state, ScriptObject& light, ScriptObject& c)
    {
        ScriptObject* around = Field<ScriptObject*>(m, c, u"LightEnvironment");
        if (around && !Field<bool>(m, *around, u"bEnabled"))
            around = nullptr;
        if (around != Field<ScriptObject*>(m, light, u"LightEnvironment") || !Field<bool>(m, c, u"bAcceptsLights") || !(Field<bool>(m, c, u"bAcceptsDynamicLights") || IsStored(m, light)))
            return false;
        const Members bounds = Inside(m, c, u"Bounds");
        return Reaches(m, light, bounds.Get<Vector>(u"Origin"), bounds.Get<float>(u"SphereRadius")) && ShinesInto(m, state, light, PackageOf(c));
    }

    void PlaceLight(ScriptMachine& m, ScriptObject& light, const Matrix& parent)
    {
        if (HasPlace(m, light))
        {
            Field<Matrix>(m, light, u"CachedParentToWorld") = parent;
            return;
        }
        // 823F9D98
        const Matrix swap = AlongX();
        Matrix turned = parent;
        turned.NormalizeAxes();
        const auto& a = turned.m;
        const auto back = [&](size_t i) { return MulAdd(a[i][0], -a[3][0], MulAdd(a[i][2], -a[3][2], a[i][1] * -a[3][1])); };
        const Matrix from = At({ back(0), back(1), back(2) });
        Field<Matrix>(m, light, u"LightToWorld") = swap * turned;
        turned.m[3][0] = turned.m[3][1] = turned.m[3][2] = 0.0f;
        Field<Matrix>(m, light, u"WorldToLight") = from * turned.Inverse() * swap;
    }

    // 82447540, 82482608
    void TurnLight(ScriptMachine& m, ScriptObject& light)
    {
        if (!HasPlace(m, light))
            return;
        Matrix& to_world = Field<Matrix>(m, light, u"LightToWorld");
        const Vector& place = Field<Vector>(m, light, u"Translation");
        to_world = AlongX() * (Is(m, light, u"Engine.SpotLightComponent") ? Matrix::FromRotationAndOrigin(Field<Rotator>(m, light, u"Rotation"), place) : At(place)) * Field<Matrix>(m, light, u"CachedParentToWorld");
        to_world.NormalizeAxes();
        Field<Matrix>(m, light, u"WorldToLight") = to_world.Inverse();
    }

    namespace
    {
        // Of a strongest light that is a point or a spot (5 and 7 of function 356)
        LightList* ListOfStrongest(ScriptMachine& m, EngineState& state, const ScriptObject& light)
        {
            return Is(m, light, u"Engine.DominantPointLightComponent") ? &state.strongest_points : Is(m, light, u"Engine.DominantSpotLightComponent") ? &state.strongest_spots : nullptr;
        }
        // Its shadow map, which its file has before its variables (823BA220, 82482A28)
        void ReadShadowMap(ScriptMachine& m, EngineState& state, ScriptObject& light)
        {
            if (!light.stored || !light.early_data || state.shadow_maps.contains(&light))
                return;
            const Package& package = m.Program().PackageAt(light.stored.package);
            ByteReader in(package.Data(package.Exports()[size_t(light.stored.object) - 1]), light.early_data);
            std::vector<uint16_t> depths(in.Count(2));
            std::ranges::generate(depths, [&] { return in.U16(); });
            if (!depths.empty())
                state.shadow_maps[&light] = std::move(depths);
        }
        // 823FB3C0
        void PutInList(ScriptMachine& m, EngineState& state, ScriptObject& light)
        {
            ReadShadowMap(m, state, light);
            if (Is(m, light, u"Engine.DominantDirectionalLightComponent"))
            {
                state.strongest_sun = &light;
                return;
            }
            if (LightList* const list = ListOfStrongest(m, state, light))
            {
                Field<int32_t>(m, light, u"LightListIndex") = int32_t(list->Add(light)) + 1;
                return;
            }
            const bool still = IsStill(m, light);
            const int32_t at = int32_t((still ? state.still_lights : state.moving_lights).Add(light));
            Field<int32_t>(m, light, u"LightListIndex") = still ? at + 1 : -at - 1;
        }
        // 823F9878: a number of its own
        void NameLight(ScriptMachine& m, const EngineState& state, ScriptObject& light, const char16_t* what)
        {
            auto& id = Field<std::array<uint32_t, 4>>(m, light, what);
            if (id != std::array<uint32_t, 4>{})
                return;
            static std::random_device any;
            const auto given = state.new_number ? state.new_number() : std::array{ int32_t(any()), int32_t(any()), int32_t(any()), int32_t(any()) };
            std::ranges::transform(given, id.begin(), [](int32_t part) { return uint32_t(part); });
        }
    }

    void EnterLight(ScriptMachine& m, EngineState& state, ScriptObject& light)
    {
        TurnLight(m, light);
        NameLight(m, state, light, u"LightGuid");
        NameLight(m, state, light, u"LightmapGuid");
        if (Field<bool>(m, light, u"bEnabled") && !Field<ScriptObject*>(m, light, u"LightEnvironment"))
            PutInList(m, state, light);
    }

    void RenewCopiedLight(ScriptMachine& m, const EngineState& state, ScriptObject& light)
    {
        for (const char16_t* const number : { u"LightGuid", u"LightmapGuid" })
            Field<std::array<uint32_t, 4>>(m, light, number) = {}, NameLight(m, state, light, number);
        Field<bool>(m, light, u"bHasLightEverBeenBuiltIntoLightMap") = false;
    }

    void MoveLight(ScriptMachine& m, EngineState& state, ScriptObject& light)
    {
        TurnLight(m, light);
        if (Field<bool>(m, light, u"bEnabled") && !Field<ScriptObject*>(m, light, u"LightEnvironment") && Field<int32_t>(m, light, u"LightListIndex") == 0)
            PutInList(m, state, light);
    }

    void LeaveLight(ScriptMachine& m, EngineState& state, ScriptObject& light)
    {
        if (Field<ScriptObject*>(m, light, u"LightEnvironment"))
            return;
        int32_t& at = Field<int32_t>(m, light, u"LightListIndex");
        if (state.strongest_sun == &light)
            state.strongest_sun = nullptr;
        else if (LightList* const list = at > 0 ? ListOfStrongest(m, state, light) : nullptr)
            list->Remove(size_t(at - 1));
        else if (at)
            (at > 0 ? state.still_lights : state.moving_lights).Remove(size_t(at > 0 ? at - 1 : -at - 1));
        at = 0;
    }

    void RenewSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment, Surroundings& s)
    {
        Measure(m, state, environment, s);
        float distance;
        ScriptObject* const strongest = StrongestAround(m, state, environment, s, distance);
        GatherStill(m, state, environment, s, strongest);
        GatherMoving(m, state, environment, s);
        s.still = s.still_new;
        s.still_shadow = s.still_shadow_new;
        s.strongest = s.strongest_new;
        MakeLights(m, state, environment, s, strongest, distance, false);
    }

    void MakeLights(ScriptMachine& m, EngineState& state, ScriptObject& c, Surroundings& s, ScriptObject* strongest, float factor, bool anyway)
    {
        const auto flag = [&](const char16_t* name) -> bool& { return Field<bool>(m, c, name); };
        const auto real = [&](const char16_t* name) -> float& { return Field<float>(m, c, name); };
        ColourWaves total = s.still + s.moving, shaded = s.still_shadow + s.moving_shadow;
        Strongest now = s.strongest;
        const auto grey = [](const Colour& l) { return MulAdd(l.r, 0.3f, MulAdd(l.g, 0.59f, l.b * 0.11f)); };
        if (flag(u"bCompositeShadowsFromDynamicLights"))
        {
            const Colour& moving = s.strongest_moving.all;
            if (MulAdd(moving.b, 0.11f, MulAdd(moving.g, 0.59f, moving.r * 0.3f)) > grey(s.strongest.all))
                now.direction = s.strongest_moving.direction;
            now.colour = now.colour + s.strongest_moving.colour;
            now.all = moving + now.all;
        }
        Vector& way = now.direction;
        way = Unit(way, MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x)));

        const float start = real(u"DominantShadowTransitionStartDistance"), end = real(u"DominantShadowTransitionEndDistance");
        if (!(factor < start))
            strongest = nullptr;
        const float over = (start - end) - 1.0f >= 0.0f ? start - end : 1.0f, near_part = Between((1.0f / over) * (factor - end), 0.0f, 1.0f);
        const float cube = now.reach * now.reach * now.reach, most = LessMul(near_part * near_part, near_part, 1.0f);
        const float reach = cube - most >= 0.0f ? most : cube;
        const bool boolean = flag(u"bUseBooleanEnvironmentShadowing");
        float& shown = real(u"DominantShadowFactor");
        constexpr float kLittle = 0.01f;
        if (boolean ? std::fabs(reach - s.used_strongest.reach) > kLittle || std::fabs(shown - s.used_strongest.reach) > kLittle : shown < 1.0f)
            shown = s.used_strongest.reach = reach;

        const auto different = [&] {
            constexpr float kLeast = 1.52587890625e-05f;
            const Strongest& u = s.used_strongest;
            return Distance(total, s.used) > kLeast || Distance(shaded, s.used_shadow) > kLeast || MulAdd(way.x, u.direction.x, MulAdd(u.direction.z, way.z, u.direction.y * way.y)) < 0.99996f ||
                   std::fabs(MulAdd(now.all.g, 0.59f, MulAdd(now.all.r, 0.3f, now.all.b * 0.11f)) - grey(u.all)) > kLittle || std::fabs(factor - s.factor) > start * kLittle || strongest != Field<ScriptObject*>(m, c, u"AffectingDominantLight");
        };
        if (anyway || different())
        {
            s.used = total;
            s.used_shadow = shaded;
            s.factor = factor;
            s.used_strongest = now;
            DropLights(m, state, s);

            // What it lights has to know how the level's strongest light gets here.
            const auto tell = [&] {
                const ScriptArray& list = Field<ScriptArray>(m, c, u"AffectedComponents");
                const std::vector<ScriptObject*> lit(reinterpret_cast<ScriptObject**>(list.data), reinterpret_cast<ScriptObject**>(list.data) + list.count);
                for (ScriptObject* o : lit)
                    if (o)
                        MarkComponent(m, state, *o, Change::Everything);
            };
            ScriptObject*& known = Field<ScriptObject*>(m, c, u"AffectingDominantLight");
            if (flag(u"bForceCompositeAllLights"))
            {
                if (known)
                    known = nullptr, tell();
            }
            else if (const bool shadowed = factor > end; known != strongest || (!flag(u"bAllowDynamicShadowsOnTranslucency") && flag(u"bTranslucencyShadowed") != shadowed) || flag(u"bAllowPreShadow") == boolean)
            {
                known = strongest;
                flag(u"bTranslucencyShadowed") = shadowed;
                flag(u"bAllowPreShadow") = !boolean;
                tell();
            }

            const float contrast = flag(u"bIsCharacterLightEnvironment") ? Field<float>(m, LevelInfo(m, state), u"CharacterLightingContrastFactor") : 1.0f;
            const float faded = real(u"LightDesaturation");
            const auto attach = [&](ScriptObject& light, const Matrix& at) { AttachComponent(m, state, light, nullptr, at); };
            Vector from;
            Colour colour;
            if (flag(u"bSynthesizeDirectionalLight") && factor > end && TakeStrongest(total, from, colour, near_part) && (colour.r > 0.0f || colour.g > 0.0f || colour.b > 0.0f))
            {
                ScriptObject& light = LightFor(m, c, s, u"Engine.DirectionalLightComponent");
                Field<bool>(m, light, u"bCastCompositeShadow") = true;
                Store(Faded(colour, MulAdd(colour.g, 0.59f, MulAdd(colour.r, 0.3f, colour.b * 0.11f)), faded) * contrast, Inside(m, light, u"LightColor"), Field<float>(m, light, u"Brightness")); // 82300EF8
                Field<bool>(m, light, u"CastShadows") = false;
                attach(light, Matrix::FromRotationAndOrigin(ToRotator({ -from.x, -from.y, -from.z }), {}));
            }

            shaded = total + shaded;
            const float by = 1.0f / MulAdd(contrast - 1.0f, near_part, 1.0f);
            const bool casts = flag(u"bCastShadows");
            if (flag(u"bSynthesizeSHLight") && (Field<bool>(m, LevelInfo(m, state), u"bAllowLightEnvSphericalHarmonicLights") || flag(u"bForceAllowLightEnvSphericalHarmonicLights")))
            {
                ScriptObject& light = LightFor(m, c, s, u"Engine.SphericalHarmonicLightComponent");
                auto& numbers = Field<std::array<std::array<float, 12>, 3>>(m, light, u"WorldSpaceIncidentLighting"); // the last three of each are not used
                numbers = {};
                const ColourWaves scaled = shaded * by;
                for (size_t i = 0; const Waves* w : { &scaled.r, &scaled.g, &scaled.b })
                    std::copy(w->of.begin(), w->of.end(), numbers[i++].begin());
                Field<bool>(m, light, u"bCastCompositeShadow") = false;
                Field<bool>(m, light, u"bRenderBeforeModShadows") = !casts;
                attach(light, At({}));
            }
            else
            {
                Colour above{ 0.0f, 0.0f, 0.0f, 1.0f }, below = above;
                TakeHalves(shaded, above, false, true);
                TakeHalves(shaded, below, true, false);
                ScriptObject& light = LightFor(m, c, s, u"Engine.SkyLightComponent");
                Field<bool>(m, light, u"bCastCompositeShadow") = false;
                Store(Faded(above, MulAdd(above.r, 0.3f, MulAdd(above.b, 0.11f, above.g * 0.59f)), faded) * by, Inside(m, light, u"LightColor"), Field<float>(m, light, u"Brightness"));
                Store(Faded(below, MulAdd(below.g, 0.59f, MulAdd(below.b, 0.11f, below.r * 0.3f)), faded) * by, Inside(m, light, u"LowerColor"), Field<float>(m, light, u"LowerBrightness"));
                attach(light, At({}));
            }

            if (casts && factor > end && MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)) > 1.0e-5f)
            {
                const Colour deepest = ColourIn(Inside(m, c, u"MaxModulatedShadowColor"));
                const auto dark = [](float all, float strong, float limit) { // the part of all light that the strongest is
                    const float part = (all - strong) / (all - 1.0e-5f >= 0.0f ? all : 1.0e-5f), no_more = 1.0f - part >= 0.0f ? part : 1.0f;
                    return no_more - limit >= 0.0f ? limit : no_more;
                };
                const auto fades = [&](float to) { return 1.0f + (to - 1.0f) * near_part; }; // 8230BEF0
                const float angle = Between(90.0f - real(u"MinShadowAngle"), 0.0f, 180.0f), lowest = float(Cos(double(float(double(angle) * kDegree))));
                Vector& to = s.used_strongest.direction;
                to.z = to.z - lowest >= 0.0f ? to.z : lowest;
                to = Times(to, float(1.0 / std::sqrt(double(MulAdd(to.z, to.z, MulAdd(to.x, to.x, to.y * to.y))))));

                ScriptObject& light = LightFor(m, c, s, u"Engine.PointLightComponent"); // 823DF188
                Field<bool>(m, light, u"CastShadows") = true;
                Field<float>(m, light, u"Brightness") = 0.0f;
                Field<uint8_t>(m, light, u"LightShadowMode") = Field<uint8_t>(m, c, u"LightShadowMode");
                Field<uint8_t>(m, light, u"ShadowFilterQuality") = Field<uint8_t>(m, c, u"ShadowFilterQuality");
                for (const char16_t* same : { u"ModShadowFadeoutTime", u"ModShadowFadeoutExponent" })
                    Field<float>(m, light, same) = real(same);
                for (const char16_t* same : { u"MinShadowResolution", u"MaxShadowResolution", u"ShadowFadeResolution" })
                    Field<int32_t>(m, light, same) = Field<int32_t>(m, c, same);
                const Members shadow = Inside(m, light, u"ModShadowColor");
                shadow.Get<float>(u"R") = fades(dark(now.all.r, now.colour.r, deepest.r));
                shadow.Get<float>(u"G") = fades(dark(now.all.g, now.colour.g, deepest.g));
                shadow.Get<float>(u"B") = fades(dark(now.all.b, now.colour.b, deepest.b));
                s.shadow = &light;
            }
        }

        if (!s.shadow)
            return;
        const float distance = real(u"LightDistance");
        const Matrix at = At(s.bounds.centre + Times(s.used_strongest.direction, s.radius * distance));
        Field<float>(m, *s.shadow, u"Radius") = ((real(u"ShadowDistance") + distance) + 2.0f) * s.radius;
        Field<float>(m, *s.shadow, u"MinShadowFalloffRadius") = (distance + 1.0f) * s.radius;
        if (Field<bool>(m, *s.shadow, u"bAttached"))
        {
            Field<bool>(m, *s.shadow, u"bNeedsUpdateTransform") = false;
            PlaceLight(m, *s.shadow, at);
            MoveComponent(m, state, *s.shadow);
        }
        else
            AttachComponent(m, state, *s.shadow, nullptr, at);
    }

    void EnterSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment)
    {
        state.light_environments.push_back(&environment); // 823E27B8
        if (!Field<bool>(m, environment, u"bEnabled"))
            return;
        Surroundings& s = Of(m, state, environment);
        if (Steps::WorldWaits(m, state))
            RenewSurroundings(m, state, environment, s);
        MakeLights(m, state, environment, s, Field<ScriptObject*>(m, environment, u"AffectingDominantLight"), s.factor, true);
    }

    void MoveSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment)
    {
        if (Field<bool>(m, environment, u"bEnabled") && Steps::WorldWaits(m, state))
            RenewSurroundings(m, state, environment, Of(m, state, environment));
    }

    void LeaveSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& environment)
    {
        std::erase(state.light_environments, &environment); // 823E29E8
        if (const auto it = state.surroundings.find(&environment); it != state.surroundings.end())
            DropLights(m, state, it->second);
    }

    void RelightNew(ScriptMachine& m, EngineState& state)
    {
        std::vector<ScriptObject*>& all = state.light_environments;
        constexpr int32_t kInOneFrame = 6;
        int32_t done = 0;
        for (int32_t i = int32_t(all.size()) - state.light_environments_seen - 1; i >= 0 && done < kInOneFrame; i--) // as if new ones came first
        {
            ScriptObject* const c = m.Use(all[size_t(i)]);
            ScriptObject* const owner = c ? m.Use(Field<ScriptObject*>(m, *c, u"Owner")) : nullptr;
            const auto s = c ? state.surroundings.find(c) : state.surroundings.end();
            if (!owner || s == state.surroundings.end())
            {
                all[size_t(i)] = all.back(), all.pop_back();
                continue;
            }
            const Vector v = Field<Vector>(m, *owner, u"Velocity");
            if (std::sqrt(MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y))) < 0.0001 && Field<bool>(m, *c, u"bAllowStreamingUpdates"))
                s->second.first = true;
            state.light_environments_seen++, done++;
        }
    }

    // 823DEC30
    void TickSurroundings(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds)
    {
        if (!Field<bool>(m, c, u"bEnabled") || Field<bool>(m, c, u"bNeedsReattach"))
            return;
        const bool at_once = Field<bool>(m, c, u"bRequiresNonLatentUpdates");
        constexpr uint8_t kLast = 3;
        if (at_once)
            Field<uint8_t>(m, c, u"TickGroup") = kLast;
        Surroundings& s = Of(m, state, c);
        if (s.first || at_once)
        {
            RenewSurroundings(m, state, c, s);
            s.first = false;
            return;
        }
        const float now = Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds");
        float drawn = -3.402823466e+38f;
        const ScriptArray& lit = Field<ScriptArray>(m, c, u"AffectedComponents");
        for (int32_t i = 0; i < lit.count; i++)
            if (ScriptObject* o = reinterpret_cast<ScriptObject**>(lit.data)[i]; o && Field<float>(m, *o, u"LastRenderTime") > drawn)
                drawn = Field<float>(m, *o, u"LastRenderTime");
        const bool visible = now - drawn < 1.0f;
        ScriptObject* strongest = Field<ScriptObject*>(m, c, u"AffectingDominantLight");
        float factor = s.factor;
        bool close = false;
        if (Field<bool>(m, c, u"bDynamic"))
        {
            const Vector place = s.place;
            const float radius = s.radius;
            Measure(m, state, c, s);
            const bool moved = place != s.place || radius != s.radius;
            if (moved)
                strongest = StrongestAround(m, state, c, s, factor);
            float squared = 274877906944.0f; // to the nearest player's eye
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (ScriptObject* player = reinterpret_cast<ScriptObject**>(players.data)[i])
                {
                    const Vector d = Less(Field<Vector>(m, *player, u"LastViewLocation"), s.bounds.centre);
                    const float one = MulAdd(d.z, d.z, MulAdd(d.y, d.y, d.x * d.x));
                    squared = squared - one >= 0.0f ? one : squared;
                }
            const float size = 1.0e-5f - s.radius * 4.0f >= 0.0f ? 1.0e-5f : s.radius * 4.0f;
            const float between = (visible ? s.between : s.between_unseen) * Between(std::sqrt(squared) / size, 1.0f, 10.0f);
            if (now - s.looked > between)
            {
                s.looked = now;
                s.looked_from = s.place;
                if (moved)
                    GatherStill(m, state, c, s, strongest);
                const auto next = [&](const char16_t* time) { // not all at the same time
                    return float((double(NextFraction(state.light_seed)) * 0.4 + 0.8) * double(Field<float>(m, c, time)));
                };
                s.between_unseen = next(u"InvisibleUpdateTime");
                s.between = next(u"MinTimeBetweenFullUpdates");
            }
            Approach(m, state, c, s, seconds, between);
            close = squared < size * size;
        }
        if (visible || close)
        {
            GatherMoving(m, state, c, s);
            MakeLights(m, state, c, s, strongest, factor, false);
        }
    }

    void SwitchLight(ScriptMachine& m, EngineState& state, ScriptObject& light, bool on) // 823FC1C0
    {
        if (bool& now = Field<bool>(m, light, u"bEnabled"); now == on)
            return;
        else
            now = on;
        const ScriptArray& lit = Field<ScriptArray>(m, light, u"AffectedComponents");
        for (int32_t i = 0; i < lit.count; i++)
            if (ScriptObject* const one = Steps::At(lit, i); one && Field<bool>(m, *one, u"bAttached"))
                MarkComponent(m, state, *one, Change::Everything);
        if (Field<bool>(m, light, u"bAttached"))
            MarkComponent(m, state, light, Change::Everything);
    }
}
