#include "haze.h"

#include "engine.h"
#include "sequences.h"

namespace Native::Scene
{
    std::string Haze::Policy() const
    {
        return kind == Even ? "FConstantDensityPolicy" : kind == AbovePlane ? "FLinearHalfspaceDensityPolicy" : "FSphereDensityPolicy";
    }

    void Haze::Fill(const CompiledShader& pixels, Constants& values, const Matrix& from_screen) const
    {
        const auto put = [&](const char* name, const auto& value) { values.Put(pixels.Find(name), &value, sizeof(value)); };
        const float whole = 1 / most;
        put("ScreenToWorld", from_screen);
        put("FogCameraPosition", Color{ 0, 0, 0, 1 }); // places count from the eye
        put("FirstDensityFunctionParameters", first), put("SecondDensityFunctionParameters", second);
        put("StartDistance", start), put("InvMaxIntegral", whole), put("MaxIntegral", most);
    }

    std::optional<Haze> HazeOf(ScriptMachine& m, ScriptObject& component, const Vector& eye)
    {
        ScriptObject* const fog = m.Use(Field<ScriptObject*>(m, component, u"FogVolumeComponent"));
        if (!fog)
            return std::nullopt;
        Haze haze;
        haze.start = Field<float>(m, *fog, u"StartDistance"); // 8281AC48
        float density = 0;
        if (Steps::Is(m, *fog, u"Engine.FogVolumeConstantDensityComponent")) // 823E4158, 8281AFB0, 8281AE28
            density = Field<float>(m, *fog, u"Density"), haze.most = density * 1000000.0f;
        else if (Steps::Is(m, *fog, u"Engine.FogVolumeLinearHalfspaceDensityComponent")) // 823E42F0, 8281AEB8, 8281AF20
        {
            const Members plane = Inside(m, *fog, u"HalfspacePlane");
            const float x = plane.Get<float>(u"X"), y = plane.Get<float>(u"Y"), z = plane.Get<float>(u"Z");
            haze.kind = Haze::AbovePlane, density = Field<float>(m, *fog, u"PlaneDistanceFactor"), haze.most = density * 100000.0f;
            haze.second = { x, y, z, plane.Get<float>(u"W") - MulAdd(-eye.x, x, MulAdd(-eye.y, y, -eye.z * z)) };
        }
        else if (Steps::Is(m, *fog, u"Engine.FogVolumeSphericalDensityComponent")) // 823E4468, 8281AFD8, 8281B018
        {
            const Vector& middle = Field<Vector>(m, *fog, u"SphereCenter");
            haze.kind = Haze::Ball, density = Field<float>(m, *fog, u"MaxDensity"), haze.most = density * 250000.0f;
            haze.second = { middle.x - eye.x, middle.y - eye.y, middle.z - eye.z, Field<float>(m, *fog, u"SphereRadius") };
        }
        else // no level has such a cone, and no package its shaders
            throw NotWritten("fog that fills a cone"); // 823E4650
        haze.first = { density, 0, 0, 0 };
        return density > 0 ? std::optional(haze) : std::nullopt;
    }
}
