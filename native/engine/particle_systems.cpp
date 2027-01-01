// Effects of particles (Engine.ParticleSystemComponent): how one starts, goes on and stops, how large it is, what scripts tell it, and the pool
// from which the game takes them (Engine.EmitterPool, SHGame.SHEmitterPool).
#include "particles.h"

#include "bone_meshes.h"
#include "components.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vector operator*(const Vector& a, float b) { return { a.x * b, a.y * b, a.z * b }; }

        // The original asks whether particles are allowed at all (always)  and whether the machine shows as much detail as
        // the effect belongs to; the console shows the most.
        constexpr uint8_t kDetail = 2;
        bool TooFine(ScriptMachine& m, ScriptObject& c) { return Field<uint8_t>(m, c, u"DetailMode") > kDetail; }

        // Whether it is only there for others to be copied from, or part of something that is.
        bool IsPattern(ScriptMachine& m, ScriptObject& c)
        {
            for (ScriptObject* o = &c; o && m.Use(o)->type; o = Field<ScriptObject*>(m, *o, u"Outer"))
                if (o->is_template)
                    return true;
            return false;
        }

        ScriptObject* TemplateOf(ScriptMachine& m, ScriptObject& c) { return Field<ScriptObject*>(m, c, u"Template"); }
        bool& Flag(ScriptMachine& m, ScriptObject& c, const char16_t* name) { return Field<bool>(m, c, name); }
        Vector PlaceOf(ScriptMachine& m, ScriptObject& c)
        {
            const Matrix& at = Field<Matrix>(m, c, u"LocalToWorld");
            return { at.m[3][0], at.m[3][1], at.m[3][2] };
        }
        std::vector<std::unique_ptr<Emitter>>& EmittersOf(EngineState& state, const ScriptObject& c) { return ParticlesOf(state).emitters[&c]; }

        // Whether the renderer has something of it to draw. It does from the first time that the effect enters the world or moves in it while it is
        // active and can be seen, until it leaves.
        int32_t& Drawn(ScriptMachine& m, ScriptObject& c) { return Inside(m, c, u"SceneInfo").Get<int32_t>(u"Dummy"); }

        bool IsOn(ScriptMachine& m, const std::unique_ptr<Emitter>& e) { return e && e->detail && Field<bool>(m, *e->detail, u"bEnabled"); }
        bool Counts(ScriptMachine& m, const std::unique_ptr<Emitter>& e) { return IsOn(m, e) && e->rules; }

        // Whether its light depends on the level of detail
        bool IsLit(ScriptMachine& m, ScriptObject& system, int32_t level)
        {
            const ScriptArray& settings = Field<ScriptArray>(m, system, u"LODSettings");
            return level >= 0 && level < settings.count && InList(m, system, u"LODSettings", settings, level).Get<bool>(u"bLit");
        }
        // Function 732, 828AB390: whether one of its meshes leaves a trace of how it moved
        bool Blurs(ScriptMachine& m, ScriptObject& c, int32_t level)
        {
            ScriptObject* system = TemplateOf(m, c);
            if (!system || level == -1)
                return false;
            for (int32_t i = 0; i < Field<ScriptArray>(m, *system, u"Emitters").count; i++)
            {
                ScriptObject* rules = As(m, ObjectIn(m, *system, u"Emitters", i), u"Engine.ParticleSpriteEmitter");
                if (!rules)
                    continue;
                if (level >= Field<ScriptArray>(m, *rules, u"LODLevels").count)
                    return false;
                ScriptObject* detail = ObjectIn(m, *rules, u"LODLevels", level);
                if (ScriptObject* mesh = detail ? As(m, Field<ScriptObject*>(m, *detail, u"TypeDataModule"), u"Engine.ParticleModuleTypeDataMesh") : nullptr; mesh && Field<bool>(m, *mesh, u"bAllowMotionBlur"))
                    return true;
            }
            return false;
        }

        std::unique_ptr<Emitter> NewEmitter(ScriptMachine& m, EngineState& state, ScriptObject* rules, ScriptObject& c) // function 284 of an Engine.ParticleEmitter, 828A8338
        {
            if (!rules || !Field<ScriptArray>(m, *rules, u"LODLevels").count)
                return nullptr;
            auto e = std::make_unique<Emitter>();
            MakeEmitter(m, state, *e, *rules, c);
            e->detail = ObjectIn(m, *rules, u"LODLevels", 0);
            BeginEmitter(m, state, *e);
            return e;
        }

        // Function 736, 828AB458: an emitter for each of the template's.
        void MakeEmitters(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* system = TemplateOf(m, c);
            if (IsPattern(m, c) || !system)
                return;
            Field<float>(m, c, u"WarmupTime") = Field<float>(m, *system, u"WarmupTime");
            Flag(m, c, u"bSkipSpawnCountCheck") = Flag(m, *system, u"bSkipSpawnCountCheck");
            const int32_t count = Field<ScriptArray>(m, *system, u"Emitters").count;
            std::vector<std::unique_ptr<Emitter>>& all = EmittersOf(state, c);
            if (all.empty())
            {
                for (const char16_t* list : { u"SMComponents", u"SMMaterialInterfaces" })
                    ResizeArray(ElementOf(m, c, list), Field<ScriptArray>(m, c, list), 0);
                const ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
                const bool unseen = owner && Flag(m, const_cast<ScriptObject&>(*owner), u"bHidden") && !Flag(m, c, u"bIgnoreOwnerHidden") && !Flag(m, c, u"bCastHiddenShadow");
                if (TooFine(m, c) || unseen || Flag(m, c, u"HiddenGame"))
                    return;
                for (int32_t i = 0; i < count; i++)
                    all.push_back(NewEmitter(m, state, ObjectIn(m, *system, u"Emitters", i), c));
                Flag(m, c, u"bWasCompleted") = false;
                return;
            }
            for (size_t i = 0; i < size_t(count) && i < all.size(); i++)
                if (all[i])
                    all[i]->halted = false;
            while (all.size() < size_t(count))
            {
                ScriptObject* rules = ObjectIn(m, *system, u"Emitters", int32_t(all.size()));
                all.push_back(NewEmitter(m, state, rules, c));
                if (all.back())
                    MakeEmitter(m, state, *all.back(), *rules, c);
            }
            int32_t level = Field<int32_t>(m, c, u"LODLevel");
            for (size_t i = 0; i < all.size(); i++)
            {
                ScriptObject* rules = i < size_t(count) ? ObjectIn(m, *system, u"Emitters", int32_t(i)) : nullptr;
                if (!rules)
                {
                    all[i] = nullptr;
                    continue;
                }
                if (!all[i])
                    all[i] = NewEmitter(m, state, rules, c);
                if (!all[i])
                    continue;
                MakeEmitter(m, state, *all[i], *rules, c);
                BeginEmitter(m, state, *all[i]);
                level = std::min(level, Field<ScriptArray>(m, *rules, u"LODLevels").count - 1);
            }
            Field<int32_t>(m, c, u"LODLevel") = level;
            for (const auto& e : all)
                if (e)
                    e->detail_level = level, e->detail = ObjectIn(m, *e->rules, u"LODLevels", level);
        }

        void Prepare(ScriptMachine& m, EngineState& state, ScriptObject& c) // 828AC690
        {
            if (TooFine(m, c) || IsPattern(m, c))
                return;
            MakeEmitters(m, state, c);
            if (!Flag(m, c, u"bAttached"))
                return;
            Field<float>(m, c, u"AccumTickTime") = 0.0f;
            if (!Flag(m, c, u"bIsActive") && Flag(m, c, u"bAutoActivate") && !Flag(m, c, u"bWasDeactivated"))
                ActivateEffect(m, state, c, false);
        }

        // 828AB9F8. Its emitters begin anew, or there are none any more. The meshes and materials that the original gives back to the pool here
        // (826C4858) are those which it makes for the picture.
        void Restart(ScriptMachine& m, EngineState& state, ScriptObject& c, bool empty)
        {
            Flag(m, c, u"bIsActive") = false;
            std::vector<std::unique_ptr<Emitter>>& all = EmittersOf(state, c);
            if (state.playing && !empty)
            {
                for (const auto& e : all)
                    if (e)
                        e->rules = e->effect = nullptr, RewindEmitter(*e); // it rests until the effect begins again
                return;
            }
            for (const char16_t* list : { u"SMComponents", u"SMMaterialInterfaces" })
                ResizeArray(ElementOf(m, c, list), Field<ScriptArray>(m, c, list), 0);
            all.clear();
        }

        // 828AC558. Emitters that end with their last particle go on the way.
        bool HasEnded(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            if (Field<uint8_t>(m, c, u"ReplayState") != 0)
                return false;
            bool ended = true;
            const bool stopped = Flag(m, c, u"bWasDeactivated");
            for (auto& e : EmittersOf(state, c))
            {
                if (!IsOn(m, e))
                    continue;
                const bool goes_on = Field<int32_t>(m, *m.Use(Field<ScriptObject*>(m, *e->detail, u"RequiredModule")), u"EmitterLoops") <= 0;
                if (stopped && (goes_on || Flag(m, c, u"bSuppressSpawning")))
                    ended = ended && e->particles.empty();
                else if (goes_on || !IsDone(m, state, *e))
                    ended = false;
                else if (e->ends_when_done)
                    e = nullptr;
            }
            return ended;
        }

        // Whoever wants to know that it has ended
        bool IsHeard(ScriptMachine& m, ScriptObject& c, ScriptObject* except)
        {
            const ScriptDelegate& wanted = Field<ScriptDelegate>(m, c, u"__OnSystemFinished__Delegate");
            const ScriptObject* who = wanted.object ? wanted.object : &c;
            return wanted.function != ScriptName{} && !who->pending_kill && !(except && wanted.object == except);
        }

        ScriptObject* CameraOfPlayer(ScriptMachine& m, const EngineState& state) // 826C3D38
        {
            if (!state.engine)
                return nullptr;
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            for (int32_t i = 0; i < players.count; i++)
                if (ScriptObject* player = At(players, i))
                    if (ScriptObject* actor = Field<ScriptObject*>(m, *m.Use(player), u"Actor"))
                        return Field<ScriptObject*>(m, *actor, u"PlayerCamera");
            return nullptr;
        }

        void FaceCamera(ScriptMachine& m, const EngineState& state, ScriptObject& c) // 828AA5F8
        {
            ScriptObject* camera = Field<ScriptObject*>(m, c, u"Owner") ? CameraOfPlayer(m, state) : nullptr;
            if (!camera)
                return;
            Vector to = Field<Vector>(m, *camera, u"Location") - PlaceOf(m, c);
            to.Normalize(1.0e-8f);
            const Matrix own = Field<Matrix>(m, c, u"LocalToWorld").Inverse();
            const auto along = [&](int k) { return MulAdd(own.m[3][k], 0.0f, MulAdd(own.m[0][k], to.x, MulAdd(own.m[2][k], to.z, own.m[1][k] * to.y))); };
            const float y = along(1), z = along(2);
            const float cosine = MulAdd(y, 0.0f, z) / std::sqrt(MulAdd(z, z, y * y));
            const float angle = float(Acos(double(cosine < -1.0f ? -1.0f : cosine < 1.0f ? cosine : 1.0f))); // 82343DD8
            Field<Rotator>(m, c, u"Rotation").roll -= WholeNumber(double(angle * -65536.0f) * 0x1.45f306dc9c883p-3);
        }

        Extremes BoxOf(const MeshBounds& b)
        {
            const Vector &o = b.box.centre, &e = b.box.extent;
            Extremes r;
            r.low = { o.x - e.x, o.y - e.y, o.z - e.z }, r.high = { e.x + o.x, e.y + o.y, e.z + o.z }, r.any = true;
            return r;
        }

        // 828AA490: which level of detail it has, by how far away it was seen last
        void ChooseDetail(ScriptMachine& m, EngineState& state, ScriptObject& c)
        {
            ScriptObject* system = TemplateOf(m, c);
            const auto& seen = ParticlesOf(state).seen_from;
            const auto it = seen.find(&c);
            if (!Drawn(m, c) || it == seen.end() || EmittersOf(state, c).empty())
                return;
            constexpr uint8_t kByDistance = 0;
            if (Field<uint8_t>(m, Flag(m, c, u"bOverrideLODMethod") ? c : *system, u"LODMethod") != kByDistance || !(it->second > 0.0f))
                return;
            const ScriptArray& distances = Field<ScriptArray>(m, *system, u"LODDistances");
            int32_t level = 0;
            while (level + 1 < distances.count && !(reinterpret_cast<const float*>(distances.data)[level + 1] > it->second))
                level++;
            if (level != Field<int32_t>(m, c, u"LODLevel"))
                SetEffectDetail(m, state, c, level);
        }

        void RenewLook(ScriptMachine& m, ScriptObject& c) // 828AC808: what kinds of materials it has, which whoever draws finds out
        {
            if (std::exchange(Flag(m, c, u"bIsViewRelevanceDirty"), false))
                Flag(m, c, u"bRecacheViewRelevance") = true;
        }

        // Its emitters and rules may belong to another template from now on.
        void ForgetTemplate(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* next)
        {
            Flag(m, c, u"bWasCompleted") = false;
            if (!IsPattern(m, c))
                Restart(m, state, c, next != TemplateOf(m, c));
            Field<ScriptObject*>(m, c, u"Template") = next;
            Field<float>(m, c, u"WarmupTime") = next ? Field<float>(m, *next, u"WarmupTime") : 0.0f;
        }
    }

    void StopEffect(ScriptMachine& m, EngineState& state, ScriptObject& c, bool empty) { Restart(m, state, c, empty); }
    bool EffectHasEnded(ScriptMachine& m, EngineState& state, ScriptObject& c) { return HasEnded(m, state, c); }

    void ActivateEffect(ScriptMachine& m, EngineState& state, ScriptObject& c, bool just_attached)
    {
        if (IsPattern(m, c))
            return;
        if (!TooFine(m, c))
        {
            Flag(m, c, u"bLODUpdatePending") = true;
            if (just_attached)
                Flag(m, c, u"bJustAttached") = true;
            ScriptObject* system = TemplateOf(m, c);
            if (system)
            {
                float& wait = Field<float>(m, c, u"EmitterDelay");
                wait = Field<float>(m, *system, u"Delay");
                if (Field<bool>(m, *system, u"bUseDelayRange"))
                {
                    const float low = Field<float>(m, *system, u"DelayLow");
                    wait = MulAdd(Field<float>(m, *system, u"Delay") - low, float(m.random.Next()) * 0x1.0002p-15f, low);
                }
            }
            const bool stopped = Flag(m, c, u"bWasDeactivated");
            for (const char16_t* no_more : { u"bSuppressSpawning", u"bWasDeactivated", u"bWasCompleted" })
                Flag(m, c, no_more) = false;
            Flag(m, c, u"bIsActive") = true;
            if (!Drawn(m, c))
                MarkComponent(m, state, c, Change::Place);
            if (!state.playing && !EmittersOf(state, c).empty())
            {
                for (const auto& e : EmittersOf(state, c))
                    if (e)
                        RewindEmitter(*e), e->halted = false;
            }
            else
                Prepare(m, state, c);
            const bool overridden = Flag(m, c, u"bOverrideLODMethod");
            constexpr uint8_t kByScript = 1; // PARTICLESYSTEMLODMETHOD_DirectSet
            const bool by_distance = (overridden || system) && Field<uint8_t>(m, overridden ? c : *system, u"LODMethod") != kByScript;
            if (ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner"))
            {
                if (stopped)
                    Flag(m, c, u"bNeedsUpdateTransform") = true;
                RenewComponent(m, state, c, owner, ActorToWorld(m, *owner));
            }
            else if (stopped && Flag(m, c, u"bAttached"))
                MoveComponent(m, state, c);
            if (by_distance)
                SetEffectDetail(m, state, c, DetailFrom(m, state, c, PlaceOf(m, c)));
            if (float& time = Field<float>(m, c, u"WarmupTime"); time != 0.0f)
            {
                bool& skips = Flag(m, c, u"bSkipUpdateDynamicDataDuringTick");
                const bool before = std::exchange(skips, true);
                Flag(m, c, u"bWarmingUp") = true;
                for (const auto& e : EmittersOf(state, c))
                    if (e)
                        ForgetBursts(*e);
                if (time > 0.0f)
                {
                    constexpr float kStep = 0x1.0624dep-5f;
                    float done = 0.0f;
                    do
                        TickEffect(m, state, c, kStep), done += kStep;
                    while (done < time);
                }
                time = 0.0f;
                skips = before;
                Flag(m, c, u"bWarmingUp") = false;
            }
            Field<float>(m, c, u"AccumTickTime") = 0.0f;
        }
        state.effects_to_show.push_back(&c);
        Field<float>(m, c, u"LastRenderTime") = Now(m, state);
    }

    void DeactivateEffect(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (IsPattern(m, c))
            return;
        Flag(m, c, u"bSuppressSpawning") = Flag(m, c, u"bWasDeactivated") = true;
        for (auto& e : EmittersOf(state, c))
            if (e && e->ends_when_stopped)
                e = nullptr;
            else if (e)
                EndTrail(m, *e);
        Field<float>(m, c, u"LastRenderTime") = Now(m, state);
    }

    void SetEffectTemplate(ScriptMachine& m, EngineState& state, ScriptObject& c, ScriptObject* to)
    {
        Flag(m, c, u"bIsViewRelevanceDirty") = true;
        const bool pattern = IsPattern(m, c);
        if (ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner"); !pattern && to && owner)
            RenewComponent(m, state, c, owner, ActorToWorld(m, *owner));
        const bool active = Flag(m, c, u"bIsActive"), changes = to != TemplateOf(m, c);
        ForgetTemplate(m, state, c, to);
        bool& lit = Flag(m, c, u"bAcceptsLights");
        if (!to)
        {
            lit = false;
            return;
        }
        if (!pattern && (active || Flag(m, c, u"bAutoActivate")))
            ActivateEffect(m, state, c, false);
        else
            Prepare(m, state, c);
        lit = IsLit(m, *to, Field<int32_t>(m, c, u"LODLevel"));
        if (!Drawn(m, c) || changes)
            MarkComponent(m, state, c, Change::Everything);
    }

    // 828AC2E8. All but what only counts while the game runs is as in what it was copied from.
    void ResetEffect(ScriptMachine& m, EngineState& state, ScriptObject& c)
    {
        if (IsPattern(m, c))
            return;
        DeactivateEffect(m, state, c);
        Flag(m, c, u"bIsViewRelevanceDirty") = true;
        ForgetTemplate(m, state, c, nullptr);
        Flag(m, c, u"bAcceptsLights") = false;
        DetachFromAny(m, state, c);
        ScriptObject* like = Field<ScriptObject*>(m, c, u"ObjectArchetype");
        if (!like || !Is(m, *like, u"Engine.ParticleSystemComponent"))
            throw NotWritten("an effect of particles without a template");
        constexpr uint64_t kNative = 0x1000, kPart = 0x80000, kNotInCopies = 0x200000;
        for (const ObjectType* t = c.type; t && m.Program().IsA(t->id, m.Program().Find(u"Engine.ActorComponent")); t = t->parent)
            for (const ObjectVariable& v : t->variables)
                if (!(v.flags & (kNative | kPart | kNotInCopies)))
                    CopyValue(v, c.data + v.offset, m.Use(like)->data + v.offset);
    }

    void KillParticles(ScriptMachine&, EngineState& state, ScriptObject& c) // 828AE5D0
    {
        for (const auto& e : EmittersOf(state, c))
            if (e)
                e->particles.clear();
    }
    void RewindEffect(ScriptMachine&, EngineState& state, ScriptObject& c) // 828ACCE8
    {
        for (const auto& e : EmittersOf(state, c))
            if (e)
                RewindEmitter(*e);
    }

    // Function 688, 828AD258: the level of detail for how near the closest player looks at a place
    int32_t DetailFrom(ScriptMachine& m, const EngineState& state, ScriptObject& c, const Vector& place)
    {
        ScriptObject *system = TemplateOf(m, c), *world = WorldInfo(state);
        if (!system || !world)
            return 0;
        float nearest = 262144.0f;
        for (ScriptObject* one = Field<ScriptObject*>(m, *world, u"ControllerList"); one; one = Field<ScriptObject*>(m, *one, u"NextController"))
        {
            ScriptObject* player = As(m, one, u"Engine.PlayerController");
            if (!player || !As(m, Field<ScriptObject*>(m, *player, u"Player"), u"Engine.LocalPlayer")) // function 888, 82541408
                continue;
            ScriptObject* camera = Field<ScriptObject*>(m, *player, u"PlayerCamera");
            const Vector from = camera ? Inside(m, *camera, u"LastFrameCameraCache").Inside(u"POV").Get<Vector>(u"Location") : Field<Vector>(m, *player, u"Location"); // without one the player looks at themselves: 82BF8C08
            const Vector way = from - place;
            const float distance = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y)));
            if (nearest == 0.0f || !(distance >= nearest))
                nearest = distance;
        }
        const ScriptArray& distances = Field<ScriptArray>(m, *system, u"LODDistances");
        for (int32_t i = 1; i < distances.count; i++)
            if (nearest < reinterpret_cast<const float*>(distances.data)[i])
                return i - 1;
        return distances.count - 1;
    }

    void SetEffectDetail(ScriptMachine& m, EngineState& state, ScriptObject& c, int32_t level) // 828AD408
    {
        ScriptObject* system = TemplateOf(m, c);
        if (!system)
            return;
        const int32_t last = Field<ScriptArray>(m, *system, u"LODDistances").count - 1; // function 288; the console adds nothing to the level
        level = level < 0 ? 0 : level >= last ? last : level;
        int32_t& now = Field<int32_t>(m, c, u"LODLevel");
        if (now == level)
            return;
        Flag(m, c, u"bRecacheViewRelevance") = true;
        const bool blurred = Blurs(m, c, now), blurs = Blurs(m, c, level);
        const int32_t before = std::exchange(now, level), settings = Field<ScriptArray>(m, *system, u"LODSettings").count;
        if (Field<ScriptObject*>(m, c, u"Owner") && settings > 0 && before < settings && level < settings && (IsLit(m, *system, before) != IsLit(m, *system, level) || blurred != blurs))
            MarkComponent(m, state, c, Change::Everything);
        for (const auto& e : EmittersOf(state, c))
            if (e)
                SetDetail(m, *e, now, true);
    }

    void TickEffect(ScriptMachine& m, EngineState& state, ScriptObject& c, float seconds) // function 308, 828AAA08
    {
        const bool active = Flag(m, c, u"bIsActive");
        ScriptObject* system = TemplateOf(m, c);
        if (!(active || Flag(m, c, u"bAutoActivate")) || !system || EmittersOf(state, c).empty())
            return;
        constexpr uint8_t kOnlyServes = 1; // NM_DedicatedServer
        if (!Flag(m, c, u"bUpdateOnDedicatedServer") && Field<uint8_t>(m, *WorldInfo(state), u"NetMode") == kOnlyServes)
            return;
        if (TooFine(m, c))
        {
            if (active)
                DeactivateEffect(m, state, c);
            return;
        }
        const auto forget = [&](std::initializer_list<const char16_t*> lists) {
            for (const char16_t* list : lists)
                ResizeArray(ElementOf(m, c, list), Field<ScriptArray>(m, c, list), 0);
        };
        const bool warming = Flag(m, c, u"bWarmingUp");
        float& played = Field<float>(m, c, u"AccumTickTime");
        if (!warming)
        {
            Field<float>(m, c, u"AccumLODDistanceCheckTime") += seconds;
            if (Flag(m, c, u"bLODUpdatePending"))
            {
                ChooseDetail(m, state, c);
                Flag(m, c, u"bLODUpdatePending") = false;
            }
            const float own = Field<float>(m, c, u"SecondsBeforeInactive"), usual = Field<float>(m, *system, u"SecondsBeforeInactive");
            const float unseen = own - usual >= 0.0f ? own : usual;
            if (unseen > 0.0f && played > own && state.playing && Now(m, state) > Field<float>(m, c, u"LastRenderTime") + unseen)
            {
                Flag(m, c, u"bForcedInActive") = true;
                forget({ u"SpawnEvents", u"DeathEvents", u"CollisionEvents", u"KismetEvents" });
                return;
            }
        }
        Flag(m, c, u"bForcedInActive") = false;
        ScriptObject* owner = Field<ScriptObject*>(m, c, u"Owner");
        seconds = Field<float>(m, c, u"CustomTimeDilation") * (owner ? Field<float>(m, *owner, u"CustomTimeDilation") : 1.0f) * seconds;
        played = seconds + played;
        if (Flag(m, c, u"bUpdateComponentInTick") && owner && (Flag(m, c, u"bNeedsReattach") || Flag(m, c, u"bNeedsUpdateTransform")))
        {
            const ScriptArray& parts = Field<ScriptArray>(m, *owner, u"Components");
            const auto first = reinterpret_cast<ScriptObject**>(parts.data);
            if (std::find(first, first + parts.count, &c) != first + parts.count)
                RenewComponent(m, state, c, owner, ActorToWorld(m, *owner));
            else if (state.tick_group != uint8_t(1) && !Flag(m, *owner, u"bDeleteMe") && !owner->pending_kill && !owner->is_template) // not beside the physics
                UpdateActorComponents(m, state, *owner);
        }
        if (Field<bool>(m, *system, u"bOrientZAxisTowardCamera"))
            FaceCamera(m, state, c);
        constexpr uint8_t kFixed = 1; // EPSUM_FixedTime
        if (Field<uint8_t>(m, *system, u"SystemUpdateMode") == kFixed)
            seconds = Field<float>(m, *system, u"UpdateTime_Delta");
        forget({ u"SpawnEvents", u"DeathEvents", u"CollisionEvents" });

        for (size_t i = 0; i < EmittersOf(state, c).size(); i++)
            if (const auto& e = EmittersOf(state, c)[i]; Counts(m, e))
                TickEmitter(m, state, *e, seconds, Flag(m, c, u"bSuppressSpawning"));
        forget({ u"KismetEvents" });
        Flag(m, c, u"bJustAttached") = false;

        const bool ended = HasEnded(m, state, c);
        if (ended && !Flag(m, c, u"bWasCompleted"))
        {
            if (IsHeard(m, c, nullptr))
                TellDelegate(m, c, u"__OnSystemFinished__Delegate");
            if (Flag(m, c, u"bIsCachedInPool"))
                DetachComponent(m, state, c), Hide(m, state, c, true);
            else
                Restart(m, state, c, false);
        }
        Flag(m, c, u"bWasCompleted") = ended;

        if (!Flag(m, c, u"bWarmingUp") && !ended && !Field<bool>(m, *m.Use(TemplateOf(m, c)), u"bUseFixedRelativeBoundingBox"))
        {
            Extremes all;
            for (const auto& e : EmittersOf(state, c))
                if (Counts(m, e))
                    all.Add(e->bounds);
            float& since = Field<float>(m, c, u"TimeSinceLastForceUpdateTransform");
            since += seconds;
            const Extremes before = BoxOf(Field<MeshBounds>(m, c, u"Bounds"));
            if (!before.Holds(all.low) || !before.Holds(all.high) || since > Field<float>(m, c, u"MaxTimeBeforeForceUpdateTransform"))
            {
                if (Flag(m, c, u"bAttached"))
                    MoveComponent(m, state, c);
                since = 0.0f;
            }
        }
        const Vector place = PlaceOf(m, c);
        Vector& old = Field<Vector>(m, c, u"OldPosition");
        const float rate = 1.0f / seconds;
        Field<Vector>(m, c, u"PartSysVelocity") = (place - old) * rate;
        old = place;
        RenewLook(m, c);
        if (!Flag(m, c, u"bSkipUpdateDynamicDataDuringTick"))
            state.effects_to_show.push_back(&c);
    }

    // The part of an effect in functions 292, 296, 300 and 360 of a component
    bool BeforeEffectEnters(ScriptMachine& m, EngineState& state, ScriptObject& c) // 828A91E8
    {
        ScriptObject *system = TemplateOf(m, c), *owner = Field<ScriptObject*>(m, c, u"Owner");
        bool with_light = false;
        if (!system)
            return false;
        int32_t& level = Field<int32_t>(m, c, u"LODLevel");
        const bool lit = Flag(m, c, u"bAcceptsLights") = IsLit(m, *system, level);
        const auto light = [&]() -> ScriptObject*& { return Field<ScriptObject*>(m, c, u"LightEnvironment"); };
        ScriptObject* emitter = As(m, owner, u"Engine.Emitter");
        if (owner && lit && light())
            with_light = !Flag(m, *light(), u"bAttached");
        else if (owner && lit)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, *owner, u"Components");
            for (int32_t i = 0; i < parts.count && !light(); i++)
                if (ScriptObject* one = As(m, At(parts, i), u"Engine.ParticleLightEnvironmentComponent"); one && Field<bool>(m, *one, u"bAllowDLESharing"))
                {
                    SetLightEnvironment(m, state, c, one);
                    Field<int32_t>(m, *one, u"ReferenceCount")++;
                }
            if (!light())
            {
                const ScriptObject* cls = Field<ScriptObject*>(m, c, u"LightEnvironmentClass");
                if (!cls)
                    throw ScriptError("an effect without a kind of light");
                ScriptObject* made = m.MakeObject(cls->stored, owner, {}, nullptr);
                SetLightEnvironment(m, state, c, made);
                with_light = true;
                if (emitter)
                    Field<ScriptObject*>(m, *emitter, u"LightEnvironment") = made;
            }
        }
        else if (owner)
        {
            if (light() && Flag(m, *light(), u"bAttached"))
                Field<int32_t>(m, *light(), u"ReferenceCount")--;
            SetLightEnvironment(m, state, c, nullptr);
            if (emitter)
                Field<ScriptObject*>(m, *emitter, u"LightEnvironment") = nullptr;
        }
        if (Field<bool>(m, *system, u"bHasPhysics"))
        {
            Field<uint8_t>(m, c, u"TickGroup") = 0;
            if (emitter)
                Field<uint8_t>(m, *emitter, u"TickGroup") = 0;
        }
        if (level == -1)
            level = 0;
        return with_light;
    }
    void AfterEffectEntered(ScriptMachine& m, EngineState& state, ScriptObject& c, bool with_light)
    {
        const bool by_itself = Flag(m, c, u"bAutoActivate");
        if (TemplateOf(m, c) && by_itself && (EmittersOf(state, c).empty() || Flag(m, c, u"bResetOnDetach")))
            Prepare(m, state, c);
        if (TemplateOf(m, c) && !Flag(m, c, u"bIsActive") && Flag(m, c, u"bAutoActivate") && !EmittersOf(state, c).empty() && !Flag(m, c, u"bWasDeactivated"))
            ActivateEffect(m, state, c, false);
        Flag(m, c, u"bJustAttached") = true;
        if (with_light)
            AttachToActor(m, state, *m.Use(Field<ScriptObject*>(m, c, u"Owner")), Field<ScriptObject*>(m, c, u"LightEnvironment"));
    }
    void DrawEffect(ScriptMachine& m, EngineState& state, ScriptObject& c) // 828DB480
    {
        state.effects_to_show.push_back(&c);
        if (Drawn(m, c) || !Flag(m, c, u"bIsActive") || !TemplateOf(m, c) || !IsDrawn(m, state, c))
            return;
        Drawn(m, c) = 1;
        if (!EmittersOf(state, c).empty())
            RenewLook(m, c);
    }
    void ShowEffects(ScriptMachine& m, EngineState& state)
    {
        std::vector<ScriptObject*> all;
        std::swap(all, state.effects_to_show);
        std::ranges::sort(all);
        all.erase(std::unique(all.begin(), all.end()), all.end()); // each of them once
        for (ScriptObject* const c : all)
        {
            if (!m.Use(c)->type || !Drawn(m, *c))
                continue;
            Flag(m, *c, u"bRecacheViewRelevance") = false; // 828AA400
            if (!Flag(m, *c, u"bIsActive"))
                continue;
            ScriptObject* const system = TemplateOf(m, *c); // 828AA2F8
            if (!system)
                throw ScriptError("an effect that is shown without its template");
            if (float& since = Field<float>(m, *c, u"AccumLODDistanceCheckTime"); EmittersOf(state, *c).size() > 0 && since > Field<float>(m, *system, u"LODDistanceCheckTime"))
                Flag(m, *c, u"bLODUpdatePending") = true, since = 0.0f; // how far away it is counts again
        }
    }
    void BeforeEffectLeaves(ScriptMachine& m, EngineState& state, ScriptObject& c) // 828A95C8
    {
        if (Flag(m, c, u"bResetOnDetach"))
            Restart(m, state, c, false);
        Drawn(m, c) = 0;
        ParticlesOf(state).seen_from.erase(&c);
    }

    namespace
    {
        MeshBounds Around(const Extremes& all) // 823D4C38
        {
            const Vector half = (all.high - all.low) * 0.5f;
            return { { { half.x + all.low.x, half.y + all.low.y, half.z + all.low.z }, half }, std::sqrt(MulAdd(half.z, half.z, MulAdd(half.x, half.x, half.y * half.y))) };
        }
        Extremes BoxIn(const Members& box, const Matrix& place)
        {
            Extremes all;
            all.low = box.Get<Vector>(u"Min"), all.high = box.Get<Vector>(u"Max"), all.any = box.Get<uint8_t>(u"IsValid") != 0;
            return all.In(place);
        }
    }
    MeshBounds MeasureBox(const Members& box, const Matrix& place) { return Around(BoxIn(box, place)); }

    MeshBounds MeasureEffect(ScriptMachine& m, const EngineState& state, ScriptObject& c) // 828AA7E0
    {
        ScriptObject* system = TemplateOf(m, c);
        Extremes all;
        if (system && Field<bool>(m, *system, u"bUseFixedRelativeBoundingBox"))
            all = BoxIn(Inside(m, *system, u"FixedRelativeBoundingBox"), Field<Matrix>(m, c, u"LocalToWorld"));
        else
        {
            all.Add(PlaceOf(m, c));
            if (state.particles)
                if (const auto it = state.particles->emitters.find(&c); it != state.particles->emitters.end())
                    for (const auto& e : it->second)
                        if (e && !e->particles.empty())
                            all.Add(e->bounds);
            const Vector more = (all.high - all.low) * 0.5f * 0.1f;
            all.low = all.low - more, all.high = { more.x + all.high.x, more.y + all.high.y, more.z + all.high.z };
        }
        return Around(all);
    }

    // The pool
    namespace
    {
        ScriptObject* NewEffect(ScriptMachine& m, ScriptObject& pool)
        {
            ScriptObject* like = Field<ScriptObject*>(m, pool, u"PSCTemplate");
            return like ? m.MakeObject(m.Use(like)->type->id, &pool, {}, like) : nullptr;
        }
        void ForgetGone(ScriptMachine& m, ScriptObject& pool, const char16_t* list)
        {
            ScriptArray& all = Field<ScriptArray>(m, pool, list);
            for (int32_t i = all.count; i-- > 0;)
                if (ScriptObject* one = At(all, i); !one || IsLeaving(m, *one))
                    RemoveFromArray(ElementOf(m, pool, list), all, i, 1);
        }
        ScriptObject* TakeAt(ScriptMachine& m, ScriptObject& pool, const char16_t* list, int32_t i)
        {
            ScriptArray& all = Field<ScriptArray>(m, pool, list);
            ScriptObject* one = At(all, i);
            RemoveFromArray(ElementOf(m, pool, list), all, i, 1);
            return one;
        }
        // The one that has been out for longest is stopped, and whoever waits for its end hears of that.
        ScriptObject* TakeOldest(ScriptMachine& m, EngineState& state, ScriptObject& pool)
        {
            const ScriptArray& all = Field<ScriptArray>(m, pool, u"ActiveComponents");
            ScriptObject* const first = all.count > 0 ? m.Use(At(all, 0)) : nullptr;
            if (!first)
                throw ScriptError("a pool that may have no effects at all"); // the original reads address 0 here
            ScriptObject& oldest = *first;
            DeactivateEffect(m, state, oldest);
            if (IsHeard(m, oldest, &pool))
                TellDelegate(m, oldest, u"__OnSystemFinished__Delegate");
            return &oldest;
        }

        ScriptObject* TakeEffect(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject& system) // 82BA09C0
        {
            enum Strategy : uint8_t { kOldest, kNone };
            ForgetGone(m, pool, u"ActiveComponents");
            ScriptArray& resting = Field<ScriptArray>(m, pool, u"PoolComponents");
            int32_t found = -1;
            bool same = false;
            for (int32_t i = resting.count; i-- > 0 && !same;)
                if (ScriptObject* one = At(resting, i); !one || IsLeaving(m, *one))
                    RemoveFromArray(ElementOf(m, pool, u"PoolComponents"), resting, i, 1), found--;
                else
                    found = i, same = TemplateOf(m, *one) == &system;
            const uint8_t strategy = Field<uint8_t>(m, pool, u"m_SpawnStrategy");
            ScriptObject* c = nullptr;
            if (found > -1)
                c = TakeAt(m, pool, u"PoolComponents", found);
            else if (strategy == kNone)
                return nullptr;
            else if (strategy == kOldest && Field<ScriptArray>(m, pool, u"ActiveComponents").count >= Field<int32_t>(m, pool, u"MaxActiveEffects"))
            {
                TakeOldest(m, state, pool);
                c = TakeAt(m, pool, u"ActiveComponents", 0);
            }
            if (c && same)
                RewindEffect(m, state, *c), KillParticles(m, state, *c);
            else
            {
                if (c)
                    ResetEffect(m, state, *c);
                else if (!(c = NewEffect(m, pool)))
                    return nullptr;
                SetEffectTemplate(m, state, *c, &system);
            }
            Field<ScriptDelegate>(m, *c, u"__OnSystemFinished__Delegate") = { &pool, m.NameFrom(u"OnParticleSystemFinished") };
            Append(m, pool, u"ActiveComponents", c);
            return c;
        }

        ScriptObject* TakePooled(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, bool activate) // Engine.EmitterPool.GetPooledComponent, 826C4CD8
        {
            ScriptArray& resting = Field<ScriptArray>(m, pool, u"PoolComponents");
            ScriptObject* c = nullptr;
            while (resting.count > 0 && (!c || IsLeaving(m, *c)))
                c = TakeAt(m, pool, u"PoolComponents", resting.count - 1);
            if (c && IsLeaving(m, *c))
                c = nullptr;
            if (!c)
            {
                ForgetGone(m, pool, u"ActiveComponents");
                if (const int32_t most = Field<int32_t>(m, pool, u"MaxActiveEffects"); most > 0 && Field<ScriptArray>(m, pool, u"ActiveComponents").count >= most)
                {
                    c = TakeOldest(m, state, pool);
                    Field<ScriptDelegate>(m, *c, u"__OnSystemFinished__Delegate") = {};
                    TakeAt(m, pool, u"ActiveComponents", 0);
                }
                else if (!(c = NewEffect(m, pool)))
                    return nullptr;
            }
            if (TemplateOf(m, *c) == system)
            {
                RewindEffect(m, state, *c), KillParticles(m, state, *c);
                Flag(m, *c, u"bJustAttached") = true;
                if (activate)
                    ActivateEffect(m, state, *c, false);
            }
            else
            {
                ResetEffect(m, state, *c);
                SetEffectTemplate(m, state, *c, system);
                Flag(m, *c, u"bOverrideLODMethod") = false;
            }
            Append(m, pool, u"ActiveComponents", c);
            return c;
        }

        void ReturnToPool(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* c) // 825AACB0
        {
            if (!c || IsLeaving(m, *c))
                return;
            DetachFromAny(m, state, *c);
            Field<ScriptDelegate>(m, *c, u"__OnSystemFinished__Delegate") = {};
            if (ScriptObject*& light = Field<ScriptObject*>(m, *c, u"LightEnvironment"))
            {
                if (--Field<int32_t>(m, *light, u"ReferenceCount") == 0)
                    DetachFromAny(m, state, *light);
                light = nullptr;
            }
            Append(m, pool, u"PoolComponents", c);
        }

        void Absolute(ScriptMachine& m, ScriptObject& c, bool yes)
        {
            Flag(m, c, u"AbsoluteTranslation") = Flag(m, c, u"AbsoluteRotation") = yes;
        }
        void PutAt(ScriptMachine& m, ScriptObject& c, const Vector& place, const Rotator& rotation)
        {
            Field<Vector>(m, c, u"Translation") = place, Field<Rotator>(m, c, u"Rotation") = rotation;
        }
    }

    ScriptObject* SpawnEffect(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, const Vector& place, const Rotator& rotation) // 82BA0CD0
    {
        ScriptObject* c = system ? TakeEffect(m, state, pool, *system) : nullptr;
        if (!c)
            return nullptr;
        PutAt(m, *c, place, rotation);
        Absolute(m, *c, true);
        AttachToActor(m, state, pool, c);
        ActivateEffect(m, state, *c, false);
        return c;
    }

    ScriptObject* SpawnEffectOn(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, const Vector& place, const Rotator& rotation, ScriptObject* actor, bool relative) // 82BA0D70
    {
        if (!system || !actor)
            return nullptr;
        const bool building = Is(m, *actor, u"Engine.Brush") && Flag(m, *actor, u"bStatic") && !Is(m, *actor, u"Engine.Volume") && !Is(m, *actor, u"Engine.BrushShape"); // 824D5480
        if (building || !Flag(m, *actor, u"bMovable"))
            return SpawnEffect(m, state, pool, system, place, rotation);
        ScriptObject* c = TakeEffect(m, state, pool, *system);
        if (!c)
            return nullptr;
        if (relative)
        {
            const Matrix own = Matrix::FromRotationAndOrigin(rotation, place) * WorldToActor(m, *actor);
            PutAt(m, *c, { own.m[3][0], own.m[3][1], own.m[3][2] }, own.ToRotator());
        }
        else
            PutAt(m, *c, place, rotation);
        Absolute(m, *c, !relative);
        AttachToActor(m, state, *actor, c);
        ActivateEffect(m, state, *c, false);
        return c;
    }

    // Not at the bone of a socket, but at one with the socket's own name, as in the original.
    ScriptObject* SpawnEffectOnMesh(ScriptMachine& m, EngineState& state, ScriptObject& pool, ScriptObject* system, const Vector& place, const Rotator& rotation, ScriptObject* mesh, ScriptName name, bool socket) // 82BA0FE8
    {
        if (!mesh)
            return nullptr;
        ScriptObject* shape = Field<ScriptObject*>(m, *m.Use(mesh), u"SkeletalMesh");
        Vector at, scale{ 1.0f, 1.0f, 1.0f };
        Rotator turned;
        if (socket)
        {
            ScriptObject* one = nullptr;
            const ScriptArray* all = shape ? &Field<ScriptArray>(m, *shape, u"Sockets") : nullptr;
            for (int32_t i = 0; all && i < all->count && !one; i++)
                if (ScriptObject* o = At(*all, i); o && Field<ScriptName>(m, *o, u"SocketName") == name)
                    one = o;
            if (!one)
                return nullptr;
            at = Field<Vector>(m, *one, u"RelativeLocation"), turned = Field<Rotator>(m, *one, u"RelativeRotation"), scale = Field<Vector>(m, *one, u"RelativeScale");
        }
        else
        {
            const int32_t bone = shape ? BoneNamed(state, shape, name) : -1;
            if (bone == -1)
                return nullptr;
            const Matrix own = Matrix::FromRotationAndOrigin(rotation, place) * BoneInWorld(m, *mesh, bone).Inverse();
            at = { own.m[3][0], own.m[3][1], own.m[3][2] }, turned = own.ToRotator();
        }
        if (!system)
            throw ScriptError("an effect on a mesh without a template");
        ScriptObject* c = TakeEffect(m, state, pool, *system);
        if (!c)
            return nullptr;
        Absolute(m, *c, false);
        HangOnBone(m, state, *mesh, *c, name, at, turned, scale);
        ActivateEffect(m, state, *c, false);
        return c;
    }

    void TickEffectPool(ScriptMachine& m, EngineState& state, ScriptObject& pool, float seconds) // 82606A48, 82BA0938
    {
        ScriptArray& follow = Field<ScriptArray>(m, pool, u"RelativePSCs");
        for (int32_t i = 0; i < follow.count;)
        {
            const Members one = InList(m, pool, u"RelativePSCs", follow, i);
            ScriptObject *c = one.Get<ScriptObject*>(u"PSC"), *base = one.Get<ScriptObject*>(u"Base");
            if (!c || !base || Flag(m, *base, u"bDeleteMe"))
            {
                RemoveFromArray(ElementOf(m, pool, u"RelativePSCs"), follow, i, 1);
                continue;
            }
            const Vector place = Field<Vector>(m, *base, u"Location") + one.Get<Vector>(u"RelativeLocation");
            const Rotator &turned = Field<Rotator>(m, *base, u"Rotation"), &by = one.Get<Rotator>(u"RelativeRotation");
            const Rotator rotation{ turned.pitch + by.pitch, turned.yaw + by.yaw, turned.roll + by.roll };
            bool changed = false;
            if (one.Get<bool>(u"bInheritBaseScale"))
            {
                float& scale = Field<float>(m, *c, u"Scale");
                Vector& each = Field<Vector>(m, *c, u"Scale3D");
                const float whole = Field<float>(m, *base, u"DrawScale");
                const Vector& parts = Field<Vector>(m, *base, u"DrawScale3D");
                const auto same = [&](float a, float b) { return std::fabs(scale * a - b * whole) < 0x1.a36e2ep-14f; };
                if (!same(each.x, parts.x) || !same(each.y, parts.y) || !same(each.z, parts.z))
                    scale = whole, each = parts, changed = true;
            }
            const Rotator& now = Field<Rotator>(m, *c, u"Rotation");
            if (changed || !(Field<Vector>(m, *c, u"Translation") == place) || now.pitch != rotation.pitch || now.yaw != rotation.yaw || now.roll != rotation.roll)
            {
                PutAt(m, *c, place, rotation);
                MarkComponent(m, state, *c, Change::Place);
            }
            i++;
        }
        if (Field<int32_t>(m, pool, u"IdealStaticMeshComponents") > 0 || Field<int32_t>(m, pool, u"IdealMaterialInstanceConstants") > 0)
        {
            float& since = Field<float>(m, pool, u"SMC_MIC_CurrentReductionTime");
            since = seconds + since;
            if (since > Field<float>(m, pool, u"SMC_MIC_ReductionTime"))
            {
                if (Field<ScriptArray>(m, pool, u"FreeSMComponents").count > 0 || Field<ScriptArray>(m, pool, u"FreeMatInstConsts").count > 0) // which are only for the original's picture
                    throw NotWritten("meshes for particles that nobody needs");
                since = 0.0f;
            }
        }
        if (!Is(m, pool, u"SHGame.SHEmitterPool"))
            return;
        Field<uint8_t>(m, pool, u"m_SpawnStrategy") = 0;
        float& wait = Field<float>(m, pool, u"m_TimeToShrink");
        wait -= seconds;
        if (wait > 0.0f)
            return;
        wait = 30.0f;
        ScriptArray& resting = Field<ScriptArray>(m, pool, u"PoolComponents");
        if (const int32_t most = Field<int32_t>(m, pool, u"MaxActiveEffects"); resting.count > most)
            RemoveFromArray(ElementOf(m, pool, u"PoolComponents"), resting, most, resting.count - most);
    }

    void SetEmitterTemplate(ScriptMachine& m, EngineState& state, ScriptObject& emitter, ScriptObject* system, bool ends) // 828A65B8
    {
        if (ScriptObject* c = Field<ScriptObject*>(m, emitter, u"ParticleSystemComponent"))
            WhileOutOfWorld(m, state, *c, [&] {
                SetEffectTemplate(m, state, *c, system);
                if (Flag(m, emitter, u"bPostUpdateTickGroup"))
                    Field<uint8_t>(m, *c, u"TickGroup") = 3;
            });
        Flag(m, emitter, u"bDestroyOnSystemFinish") = ends;
    }

    namespace
    {
        // What a script tells an effect, by name and kind. 828AD578, 828AD668, 828AD778, 828AD848, 828AD918
        template <typename T> void Tell(ScriptMachine& m, ScriptObject& c, ScriptName name, EffectParameter::Kind kind, const char16_t* where, const T& value)
        {
            if (name == ScriptName{})
                return;
            ScriptArray& all = Field<ScriptArray>(m, c, u"InstanceParameters");
            int32_t i = 0;
            const auto one = [&]() -> Members { return InList(m, c, u"InstanceParameters", all, i); };
            while (i < all.count && !(one().template Get<ScriptName>(u"Name") == name && one().template Get<uint8_t>(u"ParamType") == uint8_t(kind)))
                i++;
            if (i == all.count)
            {
                InsertInArray(ElementOf(m, c, u"InstanceParameters"), all, i, 1);
                one().template Get<ScriptName>(u"Name") = name, one().template Get<uint8_t>(u"ParamType") = uint8_t(kind);
            }
            if (kind == EffectParameter::Kind::Material)
                if constexpr (std::is_same_v<T, ScriptObject*>)
                    Flag(m, c, u"bIsViewRelevanceDirty") = one().template Get<ScriptObject*>(where) != value;
            one().template Get<T>(where) = value;
        }
        void Forget(ScriptMachine& m, ScriptObject& c, ScriptName name, uint8_t kind) // 828ADCE0
        {
            ScriptArray& all = Field<ScriptArray>(m, c, u"InstanceParameters");
            for (int32_t i = all.count; i-- > 0;)
                if (const Members one = InList(m, c, u"InstanceParameters", all, i); one.Get<ScriptName>(u"Name") == name && (kind == 0 || one.Get<uint8_t>(u"ParamType") == kind))
                    RemoveFromArray(ElementOf(m, c, u"InstanceParameters"), all, i, 1);
        }
        Emitter* One(EngineState& state, ScriptObject& c, int32_t i)
        {
            auto& all = EmittersOf(state, c);
            return i >= 0 && size_t(i) < all.size() ? all[size_t(i)].get() : nullptr;
        }
    }

    void SetEffectNumber(ScriptMachine& m, ScriptObject& c, ScriptName name, float value) { Tell(m, c, name, EffectParameter::Kind::Number, u"Scalar", value); }

    void SetEffectActive(ScriptMachine& m, EngineState& state, ScriptObject& c, bool yes)
    {
        const bool runs = Flag(m, c, u"bIsActive") && !Flag(m, c, u"bWasDeactivated") && !Flag(m, c, u"bWasCompleted");
        if (runs != yes)
            yes ? ActivateEffect(m, state, c, false) : DeactivateEffect(m, state, c);
    }

    void RegisterParticles(ScriptMachine& machine, EngineState& state)
    {
        const auto effect = [&](const char16_t* name, void (*what)(EngineState&, NativeCall&)) { machine.Register(std::u16string(u"Engine.ParticleSystemComponent.") + name, [&state, what](NativeCall& call) { what(state, call); }); };
        effect(u"ActivateSystem", [](EngineState& s, NativeCall& call) { ActivateEffect(call.machine, s, *call.self, call.Get<bool>(0)); }); // 825608C8
        effect(u"DeactivateSystem", [](EngineState& s, NativeCall& call) { DeactivateEffect(call.machine, s, *call.self); });                 // 82560968
        effect(u"SetTemplate", [](EngineState& s, NativeCall& call) { SetEffectTemplate(call.machine, s, *call.self, call.Get<ScriptObject*>(0)); }); // 82560840
        effect(u"SetActive", [](EngineState& s, NativeCall& call) { SetEffectActive(call.machine, s, *call.self, call.Get<bool>(0)); });             // 82562070
        effect(u"ResetToDefaults", [](EngineState& s, NativeCall& call) { ResetEffect(call.machine, s, *call.self); });                        // 82562100
        effect(u"KillParticlesForced", [](EngineState& s, NativeCall& call) { KillParticles(call.machine, s, *call.self); });                  // 82560978
        effect(u"KillParticlesInEmitter", [](EngineState& s, NativeCall& call) { // 82560988
            for (const auto& e : EmittersOf(s, *call.self))
                if (e && e->rules && Field<ScriptName>(call.machine, *e->rules, u"EmitterName") == call.Get<ScriptName>(0))
                    e->particles.clear();
        });
        effect(u"SetSkipUpdateDynamicDataDuringTick", [](EngineState&, NativeCall& call) { Flag(call.machine, *call.self, u"bSkipUpdateDynamicDataDuringTick") = call.Get<bool>(0); });   // 82560A68
        effect(u"GetSkipUpdateDynamicDataDuringTick", [](EngineState&, NativeCall& call) { call.Return(bool(Flag(call.machine, *call.self, u"bSkipUpdateDynamicDataDuringTick"))); }); // 82560AF8
        effect(u"SetKillOnDeactivate", [](EngineState& s, NativeCall& call) { // 82560B18, 828ACC10
            if (Emitter* e = One(s, *call.self, call.Get<int32_t>(0)))
                e->ends_when_stopped = call.Get<bool>(1);
        });
        effect(u"SetKillOnCompleted", [](EngineState& s, NativeCall& call) { // 82560BD0, 828ACC60
            if (Emitter* e = One(s, *call.self, call.Get<int32_t>(0)))
                e->ends_when_done = call.Get<bool>(1);
        });
        effect(u"RewindEmitterInstance", [](EngineState& s, NativeCall& call) { // 82560C88, 828ACCA8
            if (Emitter* e = One(s, *call.self, call.Get<int32_t>(0)))
                RewindEmitter(*e);
        });
        effect(u"RewindEmitterInstances", [](EngineState& s, NativeCall& call) { RewindEffect(call.machine, s, *call.self); }); // 82560D18
        effect(u"SetStopSpawning", [](EngineState& s, NativeCall& call) { // 82562110
            const int32_t which = call.Get<int32_t>(0);
            for (int32_t i = 0; i < int32_t(EmittersOf(s, *call.self).size()); i++)
                if (Emitter* e = One(s, *call.self, i); e && (which == -1 || which == i))
                    e->halted = call.Get<bool>(1);
        });
        effect(u"DetermineLODLevelForLocation", [](EngineState& s, NativeCall& call) { call.Return(DetailFrom(call.machine, s, *call.self, call.Get<Vector>(0))); }); // 82561588
        effect(u"SetLODLevel", [](EngineState& s, NativeCall& call) { SetEffectDetail(call.machine, s, *call.self, call.Get<int32_t>(0)); });                         // 82561640
        effect(u"SetEditorLODLevel", [](EngineState&, NativeCall& call) { Field<int32_t>(call.machine, *call.self, u"EditorLODLevel") = std::max(call.Get<int32_t>(0), 0); }); // 825616C8
        effect(u"GetLODLevel", [](EngineState&, NativeCall& call) { call.Return(Field<int32_t>(call.machine, *call.self, u"LODLevel")); });                         // 82561758
        effect(u"GetEditorLODLevel", [](EngineState&, NativeCall& call) { call.Return(Field<int32_t>(call.machine, *call.self, u"EditorLODLevel")); });             // 82561770

        for (const char16_t* name : { u"SetBeamType", u"SetBeamTessellationFactor", u"SetBeamDistance" }) // 82560D38, 82560DE8, 82560F50
            effect(name, [](EngineState&, NativeCall&) {}); // VERIFIED_NOOP: each emitter does nothing with it (82A0BD40)
        effect(u"SetBeamEndPoint", [](EngineState& s, NativeCall& call) { // 82560EA0, 82865930
            if (Emitter* e = One(s, *call.self, call.Get<int32_t>(0)); e && e->beams.type)
            {
                if (e->beams.targets.empty())
                    e->beams.targets.resize(1);
                e->beams.targets[0] = call.Get<Vector>(1);
            }
        });
        const auto beam = [&](const char16_t* name, auto EmitterBeams::* list) { // one value for one beam of an emitter
            machine.Register(std::u16string(u"Engine.ParticleSystemComponent.") + name, [&state, list](NativeCall& call) {
                Emitter* const e = One(state, *call.self, call.Get<int32_t>(0));
                const int32_t i = call.Get<int32_t>(2);
                if (!e || !e->beams.type || i < 0)
                    return;
                auto& all = e->beams.*list;
                if (size_t(i) >= all.size())
                    all.resize(size_t(i) + 1);
                all[size_t(i)] = call.Get<std::remove_reference_t<decltype(all[0])>>(1);
            });
        };
        beam(u"SetBeamSourcePoint", &EmitterBeams::sources), beam(u"SetBeamSourceTangent", &EmitterBeams::source_ways);         // 82561008, 825610F0
        beam(u"SetBeamSourceStrength", &EmitterBeams::source_strengths), beam(u"SetBeamTargetPoint", &EmitterBeams::targets);   // 825611D8, 825612C8
        beam(u"SetBeamTargetTangent", &EmitterBeams::target_ways), beam(u"SetBeamTargetStrength", &EmitterBeams::target_strengths); // 825613B0, 82561498

        using Kind = EffectParameter::Kind;
        effect(u"SetFloatParameter", [](EngineState&, NativeCall& call) { SetEffectNumber(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<float>(1)); });             // 82561788
        effect(u"SetVectorParameter", [](EngineState&, NativeCall& call) { Tell(call.machine, *call.self, call.Get<ScriptName>(0), Kind::Vector, u"Vector", call.Get<Vector>(1)); });           // 82561838
        effect(u"SetColorParameter", [](EngineState&, NativeCall& call) { Tell(call.machine, *call.self, call.Get<ScriptName>(0), Kind::Colour, u"Color", call.Get<std::array<uint8_t, 4>>(1)); }); // 825618E0
        effect(u"SetActorParameter", [](EngineState&, NativeCall& call) { Tell(call.machine, *call.self, call.Get<ScriptName>(0), Kind::Actor, u"Actor", call.Get<ScriptObject*>(1)); });       // 82561980
        effect(u"SetMaterialParameter", [](EngineState&, NativeCall& call) { Tell(call.machine, *call.self, call.Get<ScriptName>(0), Kind::Material, u"Material", call.Get<ScriptObject*>(1)); }); // 82561A28
        const auto asks = [&](const char16_t* name, Kind kind, void (*give)(NativeCall&, const EffectParameter&)) { // 82561AD0, 82561BD8, 82561CD0, 82561DC8, 82561EC0
            machine.Register(std::u16string(u"Engine.ParticleSystemComponent.") + name, [kind, give](NativeCall& call) {
                EffectParameter found;
                const bool there = FindParameter(call.machine, *call.self, call.Get<ScriptName>(0), kind, found);
                if (there)
                    give(call, found);
                call.Return(there);
            });
        };
        asks(u"GetFloatParameter", Kind::Number, [](NativeCall& call, const EffectParameter& p) { call.Get<float>(1) = p.number; });
        asks(u"GetVectorParameter", Kind::Vector, [](NativeCall& call, const EffectParameter& p) { call.Get<Vector>(1) = p.vector; });
        asks(u"GetColorParameter", Kind::Colour, [](NativeCall& call, const EffectParameter& p) { call.Get<std::array<uint8_t, 4>>(1) = p.colour; });
        asks(u"GetActorParameter", Kind::Actor, [](NativeCall& call, const EffectParameter& p) { call.Get<ScriptObject*>(1) = p.object; });
        asks(u"GetMaterialParameter", Kind::Material, [](NativeCall& call, const EffectParameter& p) { call.Get<ScriptObject*>(1) = p.object; });
        effect(u"ClearParameter", [](EngineState&, NativeCall& call) { Forget(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<uint8_t>(1)); }); // 82561FB8

        machine.Register(u"Engine.Emitter.SetTemplate", [&state](NativeCall& call) { SetEmitterTemplate(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<bool>(1)); }); // 828A66B0
        machine.Register(u"Engine.EmitterPool.GetPooledComponent", [&state](NativeCall& call) { call.Return(TakePooled(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<bool>(1))); }); // 825AAFD0
        machine.Register(u"Engine.EmitterPool.ReturnToPool", [&state](NativeCall& call) { ReturnToPool(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 825AACB0
        machine.Register(u"Engine.EmitterPool.ClearPoolComponents", [](NativeCall& call) { // 825AAC68
            ResizeArray(ElementOf(call.machine, *call.self, u"PoolComponents"), Field<ScriptArray>(call.machine, *call.self, u"PoolComponents"), 0);
        });
        machine.Register(u"SHGame.SHEmitterPool.SpawnEffect", [&state](NativeCall& call) { // 82B90720
            call.Return(SpawnEffect(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<Vector>(1), call.Get<Rotator>(2)));
        });
        machine.Register(u"SHGame.SHEmitterPool.SpawnAttachedEffect", [&state](NativeCall& call) { // 82B90870
            call.Return(SpawnEffectOn(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<Vector>(1), call.Get<Rotator>(2), call.Get<ScriptObject*>(3), call.Get<bool>(4, true)));
        });
        machine.Register(u"SHGame.SHEmitterPool.SpawnAttachedEffectExt", [&state](NativeCall& call) { // 82B90A50
            call.Return(SpawnEffectOnMesh(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<Vector>(1), call.Get<Rotator>(2), call.Get<ScriptObject*>(3), call.Get<ScriptName>(4), call.Get<bool>(5)));
        });
    }

    void EmptyEffectPool(ScriptMachine& m, EngineState& state, ScriptObject& pool)
    {
        ScriptArray& resting = Field<ScriptArray>(m, pool, u"PoolComponents");
        for (int32_t i = resting.count; i-- > 0;)
            if (ScriptObject* const one = At(resting, i); !one || IsLeaving(m, *one))
                RemoveFromArray(ElementOf(m, pool, u"PoolComponents"), resting, i, 1);
            else
                SetEffectTemplate(m, state, *one, nullptr);
    }
}
