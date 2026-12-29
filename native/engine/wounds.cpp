#include "wounds.h"

#include "bone_meshes.h"
#include "components.h"
#include "engine.h"
#include "level_steps.h"
#include "notices.h"
#include "scalar_math.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o, const char* what) { return o ? *o : throw ScriptError(what); }

        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject& wounds) { return As(m, Field<ScriptObject*>(m, wounds, u"Outer"), u"SHGame.SHPawn"); }
        ScriptObject& MeshOf(ScriptMachine& m, ScriptObject& wounds)
        {
            ScriptObject* const person = PersonOf(m, wounds);
            ScriptObject* const mesh = person ? As(m, Field<ScriptObject*>(m, *person, u"Mesh"), u"Engine.SkeletalMeshComponent") : nullptr;
            return mesh ? *mesh : throw ScriptError("wounds without a mesh");
        }

        // The parts of the skin of one of the meshes in the game's list; none for a number that is not in it
        std::vector<Members> PartsOf(ScriptMachine& m, EngineState& state, uint8_t which)
        {
            std::vector<Members> parts;
            ScriptObject* const game = GameOf(m, state);
            if (!game)
                return parts;
            if (const ScriptArray& all = Field<ScriptArray>(m, *game, u"m_PawnHitZonesData"); which < all.count)
            {
                const Members mesh = InList(m, *game, u"m_PawnHitZonesData", all, which);
                for (int32_t i = 0; i < mesh.Get<ScriptArray>(u"Coordinates").count; i++)
                    parts.push_back(mesh.InList(u"Coordinates", i));
            }
            return parts;
        }
        std::vector<Members> Parts(ScriptMachine& m, EngineState& state, ScriptObject& wounds) { return PartsOf(m, state, Field<uint8_t>(m, wounds, u"ActiveMeshIndex")); } // 82C2F418

        std::optional<uint8_t> Known(ScriptMachine& m, EngineState& state, ScriptObject& wounds) // 82C2FD90: which of the list the person's mesh is
        {
            ScriptObject& mesh = MeshOf(m, wounds);
            ScriptObject* const game = GameOf(m, state);
            if (!game)
                return std::nullopt;
            ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
            const std::u16string looks = shape ? m.Program().Name(shape->type->id) + u" " + PathOf(m, shape) : u"None";
            const ScriptArray& known = Field<ScriptArray>(m, *game, u"m_PawnHitZonesData");
            for (int32_t i = 0; i < known.count; i++)
            {
                std::u16string name = m.World().Names().Text(InList(m, *game, u"m_PawnHitZonesData", known, i).Get<ScriptName>(u"SkeletalMeshResource"));
                std::ranges::replace(name, u'\'', u' '); // SkeletalMesh'package.name'
                name.resize(name.find_last_not_of(u" \t") + 1);
                if (CompareText(name, looks) == 0)
                    return uint8_t(i);
            }
            return std::nullopt;
        }

        bool& Used(ScriptMachine& m, ScriptObject& wounds, int32_t part) // whether a part has a spot
        {
            const ScriptArray& used = Field<ScriptArray>(m, wounds, u"UsedHits");
            return part >= 0 && part < used.count ? reinterpret_cast<bool*>(used.data)[part] : throw ScriptError("a wound where there is no skin");
        }
        void NoneUsed(ScriptMachine& m, EngineState& state, ScriptObject& wounds)
        {
            ScriptArray& used = Field<ScriptArray>(m, wounds, u"UsedHits");
            ResizeArray(ElementOf(m, wounds, u"UsedHits"), used, 0), ResizeArray(ElementOf(m, wounds, u"UsedHits"), used, int32_t(Parts(m, state, wounds).size()));
        }

        int32_t FreePartNear(ScriptMachine& m, EngineState& state, ScriptObject& wounds, const Vector& where) // 82C2F4D8
        {
            constexpr uint8_t kNowhere = 2; // RenderTargetChannelType
            const std::vector<Members> parts = Parts(m, state, wounds);
            float nearest = std::numeric_limits<float>::max();
            int32_t found = 0;
            for (int32_t i = 0; i < int32_t(parts.size()); i++)
            {
                const Members& part = parts[size_t(i)];
                const float x = where.x - part.Get<float>(u"X"), y = where.y - part.Get<float>(u"Y"), z = where.z - part.Get<float>(u"Z");
                const float away = std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
                if (nearest < away || part.Get<uint8_t>(u"RenderTargetChannelType") == kNowhere || part.Get<bool>(u"EventSpecific") || Used(m, wounds, i))
                    continue;
                nearest = away, found = i;
            }
            return found;
        }

        void Add(ScriptMachine& m, ScriptObject& wounds, const char16_t* list, int32_t part, float strength) // 827E1BF0
        {
            ScriptArray& all = Field<ScriptArray>(m, wounds, list);
            InsertInArray(ElementOf(m, wounds, list), all, all.count, 1);
            const Members one = InList(m, wounds, list, all, all.count - 1);
            one.Get<int32_t>(u"Index") = part, one.Get<float>(u"hitStrength") = strength, one.Get<float>(u"fadeoutStrength") = 1.0f;
        }

        void FadeAll(ScriptMachine& m, ScriptObject& wounds) // 82C30558
        {
            const ScriptArray& hits = Field<ScriptArray>(m, wounds, u"InitializedHits");
            for (int32_t i = 0; i < hits.count; i++)
                if (const Members hit = InList(m, wounds, u"InitializedHits", hits, i); !hit.Get<bool>(u"fadeoutState"))
                    Used(m, wounds, hit.Get<int32_t>(u"Index")) = false, hit.Get<bool>(u"fadeoutState") = true;
        }

        void MoveSpots(ScriptMachine& m, EngineState& state, ScriptObject& wounds) // 82C2FFB0: from the mesh of before to the present one
        {
            const std::vector<Members> before = PartsOf(m, state, Field<uint8_t>(m, wounds, u"LastActiveMeshIndex"));
            const ScriptArray& hits = Field<ScriptArray>(m, wounds, u"InitializedHits");
            for (int32_t i = 0; i < hits.count; i++)
            {
                int32_t& part = InList(m, wounds, u"InitializedHits", hits, i).Get<int32_t>(u"Index");
                if (part < 0 || size_t(part) >= before.size())
                    throw ScriptError("a wound where there was no skin");
                const Members& old = before[size_t(part)];
                part = FreePartNear(m, state, wounds, { old.Get<float>(u"X"), old.Get<float>(u"Y"), old.Get<float>(u"Z") });
                Used(m, wounds, part) = true;
            }
        }

        void WearPicture(ScriptMachine& m, EngineState& state, ScriptObject& wounds) // 82C30688
        {
            ScriptObject* const person = PersonOf(m, wounds);
            if (!person)
                return;
            ScriptObject& mesh = MeshOf(m, wounds);
            ScriptObject *const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh")), *const picture = Field<ScriptObject*>(m, wounds, u"RTResource");
            const ScriptName texture = m.NameFrom(u"codeHitZoneTexture");
            for (int32_t i = 0; shape && i < Field<ScriptArray>(m, *shape, u"Materials").count; i++)
            {
                ScriptObject* const usual = At(Field<ScriptArray>(m, *shape, u"Materials"), i);
                const auto name = [&](ScriptObject* o) { return o ? PathOf(m, o) : u"None"; };
                ScriptObject* own = As(m, MaterialOf(m, mesh, i), u"Engine.MaterialInstanceConstant");
                if (own && CompareText(name(usual), name(Field<ScriptObject*>(m, *own, u"Parent"))) == 0)
                {
                    SetMaterialTexture(m, *own, texture, picture);
                    continue;
                }
                own = m.MakeObject(m.Program().Find(u"OurEngine.OurMaterialInstanceConstant"), state.transient, {}, nullptr);
                Field<ScriptObject*>(m, *own, u"Parent") = usual;
                SetMaterialTexture(m, *own, texture, picture);
                Field<ScriptObject*>(m, *own, u"RenderTarget") = picture;
                PaintMesh(m, state, mesh, i, own);
            }
        }

        void Paint(ScriptMachine& m, EngineState& state, ScriptObject& wounds) // 82C309B8
        {
            constexpr float kScar = 0x1.ccccccp-1f; // -32244:18116
            constexpr uint8_t kRed = 0;
            ScriptObject& picture = Needed(m.Use(Field<ScriptObject*>(m, wounds, u"RTResource")), "wounds without a picture");
            ScriptObject* const spot = m.Use(Field<ScriptObject*>(m, wounds, u"TextureSprite"));
            std::vector<EngineState::Spot> spots;
            if (spot)
            {
                const std::vector<Members> parts = Parts(m, state, wounds);
                const auto size = [&](ScriptObject& o, const char16_t* side) { // functions 284 and 288
                    return Is(m, o, u"Engine.Texture2D") || Is(m, o, u"Engine.TextureRenderTarget2D") ? float(Field<int32_t>(m, o, side)) : throw NotWritten("a wound with a picture that is not flat");
                };
                const auto put = [&](int32_t which, float scale, std::array<float, 4> colour) {
                    if (which < 0 || size_t(which) >= parts.size())
                        throw ScriptError("a wound where there is no skin");
                    const Members& part = parts[size_t(which)];
                    const float range = part.Get<float>(u"Range");
                    const float width = size(*spot, u"SizeX") * range * Field<float>(m, wounds, u"SpriteSizeFactorX") * scale, height = size(*spot, u"SizeY") * range * Field<float>(m, wounds, u"SpriteSizeFactorY") * scale;
                    spots.push_back({ MulSub(size(picture, u"SizeX"), part.Get<float>(u"U"), width * 0.5f), MulSub(size(picture, u"SizeY"), part.Get<float>(u"V"), height * 0.5f), width, height, colour });
                };
                const ScriptArray& scars = Field<ScriptArray>(m, wounds, u"InitializedScars"); // 82C2F890
                for (int32_t i = 0; i < scars.count; i++)
                    put(InList(m, wounds, u"InitializedScars", scars, i).Get<int32_t>(u"Index"), kScar, { 0, 0, 1, 1 });
                ScriptArray& hits = Field<ScriptArray>(m, wounds, u"InitializedHits"); // 82C2FA78
                for (int32_t i = 0; i < hits.count; i++)
                {
                    const Members hit = InList(m, wounds, u"InitializedHits", hits, i);
                    float& left = hit.Get<float>(u"fadeoutStrength");
                    if (hit.Get<bool>(u"fadeoutState"))
                    {
                        const float now = left - Field<float>(m, Needed(WorldInfo(state), "wounds in no world"), u"DeltaSeconds") / Field<float>(m, wounds, u"HitDecayTime");
                        left = now >= 0.0f ? now : 0.0f;
                    }
                    if (!(left > 0.0f)) // the last one takes its place
                    {
                        const ObjectVariable& kind = ElementOf(m, wounds, u"InitializedHits");
                        if (i + 1 < hits.count)
                            CopyValue(kind, hits.data + size_t(i) * kind.element_size, hits.data + size_t(hits.count - 1) * kind.element_size);
                        ResizeArray(kind, hits, hits.count - 1);
                        i--;
                        continue;
                    }
                    const int32_t which = hit.Get<int32_t>(u"Index");
                    if (which < 0 || size_t(which) >= parts.size())
                        throw ScriptError("a wound where there is no skin");
                    const bool red = parts[size_t(which)].Get<uint8_t>(u"RenderTargetChannelType") == kRed;
                    put(which, 1.0f, red ? std::array<float, 4>{ left, 0, 0, 1 } : std::array<float, 4>{ 0, left, 0, 1 });
                }
            }
            if (state.paint_wounds)
                state.paint_wounds(picture, spot, spots);
        }

        void AddScar(ScriptMachine& m, EngineState& state, ScriptObject& wounds, float strength) // 82C300F0
        {
            constexpr float kPart = 0x1.0002p-15f, kLittle = 0x1.a36e2ep-14f; // -32244:17972, 18140
            if (!Field<bool>(m, wounds, u"DataInitialized"))
                return;
            const float count = float(Parts(m, state, wounds).size()), share = float(m.random.Next()) * kPart;
            Add(m, wounds, u"InitializedScars", WholeNumber(float(std::floor(double(MulSub(count, share, kLittle))))), strength);
        }
    }

    void BeginWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds, int32_t scars)
    {
        constexpr int32_t kSize = 128;
        ScriptObject* const picture = m.MakeObject(m.Program().Find(u"Engine.TextureRenderTarget2D"), state.transient, {}, nullptr);
        Field<ScriptObject*>(m, wounds, u"RTResource") = picture;
        Field<int32_t>(m, *picture, u"SizeX") = Field<int32_t>(m, *picture, u"SizeY") = kSize;
        Field<uint8_t>(m, *picture, u"Format") = 2;
        Field<bool>(m, *picture, u"bForceLinearGamma") = true;
        const std::optional<uint8_t> which = Known(m, state, wounds);
        if (!which)
        {
            Field<bool>(m, wounds, u"DataInitialized") = false;
            return;
        }
        if (uint8_t& active = Field<uint8_t>(m, wounds, u"ActiveMeshIndex"); active != *which)
        {
            Field<bool>(m, wounds, u"DataInitialized") = true;
            Field<uint8_t>(m, wounds, u"LastActiveMeshIndex") = active, active = *which;
            MoveSpots(m, state, wounds);
            WearPicture(m, state, wounds);
        }
        for (; scars > 0; scars--)
            AddScar(m, state, wounds, 1.0f);
        NoneUsed(m, state, wounds);
    }

    void RenewWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds)
    {
        Field<bool>(m, wounds, u"DataInitialized") = false;
        WearPicture(m, state, wounds);
        const std::optional<uint8_t> which = Known(m, state, wounds);
        if (!which)
            return;
        Field<bool>(m, wounds, u"DataInitialized") = true;
        if (uint8_t& active = Field<uint8_t>(m, wounds, u"ActiveMeshIndex"); active != *which)
        {
            Field<uint8_t>(m, wounds, u"LastActiveMeshIndex") = active, active = *which;
            NoneUsed(m, state, wounds);
            MoveSpots(m, state, wounds);
        }
        TickWounds(m, state, wounds);
    }

    void TickWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds)
    {
        if (ScriptObject* const person = PersonOf(m, wounds); person && WholeNumber(Field<float>(m, wounds, u"LastPlayersHealth")) != Field<int32_t>(m, *person, u"Health"))
            HitWounds(m, state, wounds, Field<Vector>(m, wounds, u"LastPlayersHitLocation"), 1.0f);
        bool& second = Field<bool>(m, wounds, u"bRenderHalfFrameRateSwitch");
        if (second && Field<bool>(m, wounds, u"DataInitialized"))
            Paint(m, state, wounds);
        second = !second;
    }

    void HitWounds(ScriptMachine& m, EngineState& state, ScriptObject& wounds, const Vector& where, float strength)
    {
        ScriptObject* const person = PersonOf(m, wounds);
        const bool ready = Field<bool>(m, wounds, u"DataInitialized");
        if (!person)
            return;
        const int32_t health = Field<int32_t>(m, *person, u"Health");
        Field<float>(m, wounds, u"LastPlayersHealth") = float(health);
        if (!ready)
            return;
        Field<Vector>(m, wounds, u"LastPlayersHitLocation") = where;
        const ScriptArray& used = Field<ScriptArray>(m, wounds, u"UsedHits");
        const float all = float(used.count), taken = float(std::count(reinterpret_cast<const bool*>(used.data), reinterpret_cast<const bool*>(used.data) + used.count, true));
        const float step = 1.0f / all, more = float(health) / float(Field<int32_t>(m, *person, u"HealthMax")) - (1.0f - taken / all);
        for (float left = std::fabs(more); left > step; left -= step)
        {
            if (more > 0.0f)
            {
                FadeAll(m, wounds);
                continue;
            }
            const int32_t part = FreePartNear(m, state, wounds, where);
            Add(m, wounds, u"InitializedHits", part, strength);
            Used(m, wounds, part) = true;
        }
    }

    void RegisterWounds(ScriptMachine& machine, EngineState& state)
    {
        const auto on = [&](const char16_t* name, auto what) { machine.Register(std::u16string(u"SHGame.SHPawnHitEffectBase.") + name, std::move(what)); };
        on(u"Initialize", [&state](NativeCall& call) { BeginWounds(call.machine, state, *call.self, call.Get<int32_t>(0)); });
        on(u"UpdateHitEffect", [&state](NativeCall& call) { TickWounds(call.machine, state, *call.self); });
        on(u"AddHit", [&state](NativeCall& call) { HitWounds(call.machine, state, *call.self, call.Get<Vector>(0), call.Get<float>(1)); });
        on(u"RemoveHit", [](NativeCall& call) { FadeAll(call.machine, *call.self); });
        on(u"ForceHitZonesUpdate", [&state](NativeCall& call) { RenewWounds(call.machine, state, *call.self); });
        on(u"AddRandomScar", [&state](NativeCall& call) { AddScar(call.machine, state, *call.self, call.Get<float>(0)); });
        // Those of parts that only level scripts hurt
        const auto special = [&state](NativeCall& call) {
            const std::vector<Members> parts = Parts(call.machine, state, *call.self);
            const int32_t which = call.Get<int32_t>(0);
            return which >= 0 && size_t(which) < parts.size() && parts[size_t(which)].Get<bool>(u"EventSpecific");
        };
        on(u"AddESHit", [special](NativeCall& call) { // 82C301A0
            const int32_t which = call.Get<int32_t>(0);
            if (!special(call) || Used(call.machine, *call.self, which))
                return;
            Used(call.machine, *call.self, which) = true;
            Add(call.machine, *call.self, u"InitializedHits", which, 1.0f);
        });
        on(u"RemoveESHit", [special](NativeCall& call) { // 82C30260
            ScriptMachine& m = call.machine;
            const int32_t which = call.Get<int32_t>(0);
            if (!special(call) || !Used(m, *call.self, which))
                return;
            Used(m, *call.self, which) = false;
            const ScriptArray& hits = Field<ScriptArray>(m, *call.self, u"InitializedHits");
            for (int32_t i = 0; i < hits.count; i++)
                if (const Members hit = InList(m, *call.self, u"InitializedHits", hits, i); hit.Get<int32_t>(u"Index") == which)
                {
                    hit.Get<bool>(u"fadeoutState") = true;
                    return;
                }
        });
    }
}
