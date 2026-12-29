// What the title does once in each frame, besides its actors.

#include "game_turn.h"

#include "animation_notes.h"
#include "components.h"
#include "level_steps.h"
#include "pickup_places.h"
#include "sequences.h"
#include "thinking.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Native
{
    namespace
    {
        using Colour = std::array<float, 4>;

        bool Is(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        ScriptObject*& At(const ScriptArray& list, int32_t i) { return reinterpret_cast<ScriptObject**>(list.data)[i]; }

        // An entry goes, and the last one takes its place (82C4CF40 and its like).
        void TakeOut(const ObjectVariable& element, ScriptArray& list, int32_t i)
        {
            if (const int32_t last = list.count - 1; i != last)
            {
                const size_t size = size_t(element.element_size);
                std::swap_ranges(list.data + size_t(i) * size, list.data + size_t(i + 1) * size, list.data + size_t(last) * size);
            }
            ResizeArray(element, list, list.count - 1);
        }

        // 82B53358: the lists of what a person may use, hear or find lose what is gone
        void TidyLists(ScriptMachine& m, ScriptObject& lists)
        {
            Field<float>(m, lists, u"m_TimeToUpdate") = Field<float>(m, lists, u"m_TimeBetweenUpdates");
            for (const char16_t* name : { u"m_Interactions", u"m_HiddenSounds", u"m_Pickups", u"m_WTTargets" })
            {
                ScriptArray& list = Field<ScriptArray>(m, lists, name);
                for (int32_t i = list.count; i-- > 0;)
                    if (!At(list, i) || IsLeaving(m, *At(list, i)))
                        TakeOut(ElementOf(m, lists, name), list, i);
            }
        }

        // 82C3AA78: whether there is something to lie on below, however far
        bool IsAboveGround(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            const Vector& at = Field<Vector>(m, actor, u"Location");
            const auto hits = WorldHits(m, state, &actor, { at.x, at.y, at.z + 5.0f }, { at.x, at.y, at.z - 5000.0f }, { 10.0f, 10.0f, 10.0f }, 0x209F);
            return std::ranges::any_of(hits, [&](const LineHit& hit) { return !hit.actor || (Field<bool>(m, *hit.actor, u"bBlockActors") && !Is(m, *hit.actor, u"SHGame.SHPickup")); });
        }

        // 82C3AF00: what is to appear, once the ground below it is there
        void TryToAppear(ScriptMachine& m, EngineState& state, ScriptObject& pickups)
        {
            const float now = Field<float>(m, *Steps::WorldInfo(state), u"TimeSeconds");
            ScriptArray& list = Field<ScriptArray>(m, pickups, u"m_SpawnRecords");
            for (int32_t i = list.count; i-- > 0;)
            {
                const Members one = InList(m, pickups, u"m_SpawnRecords", list, i);
                ScriptObject* place = one.Get<ScriptObject*>(u"m_Factory");
                if (place && !IsLeaving(m, *place))
                {
                    if (IsAboveGround(m, state, *place)) 
                        AppearIn(m, state, *place, Field<uint8_t>(m, *place, u"m_SpawnEvent"), true);
                    else if (now - one.Get<float>(u"m_Time") < 15.0f)
                        continue;
                }
                TakeOut(ElementOf(m, pickups, u"m_SpawnRecords"), list, i);
            }
        }

        // 82C3B0E0: what was dropped goes when the ground below it has gone
        void RemoveFallen(ScriptMachine& m, EngineState& state, ScriptObject& pickups)
        {
            if (state.entities)
            {
                const ScriptArray& list = Field<ScriptArray>(m, *state.entities, u"m_Pickups");
                for (int32_t i = list.count; i-- > 0;)
                    if (ScriptObject* one = At(list, i); one && Is(m, *one, u"SHGame.SHPickup") && Field<bool>(m, *one, u"m_Dynamic") && !IsLeaving(m, *one) && !IsAboveGround(m, state, *one))
                        RemoveActor(m, state, *one);
            }
            ResizeArray(ElementOf(m, pickups, u"m_RemovedLevels"), Field<ScriptArray>(m, pickups, u"m_RemovedLevels"), 0);
        }

        // 82B23558: a colour of all materials of something that glows
        void SetColour(ScriptMachine& m, ScriptObject& glow, const char16_t* name, const Colour& colour)
        {
            const ScriptArray& materials = Field<ScriptArray>(m, glow, u"m_Materials");
            for (int32_t i = materials.count; i-- > 0;)
                SetMaterialColour(m, *m.Use(At(materials, i)), m.NameFrom(name), colour);
        }

        bool Pulsates(ScriptMachine& m, ScriptObject& glow)
        {
            if (Is(m, glow, u"SHGame.SHInteractionEffect_Pulsation"))
                return true;
            if (!Is(m, glow, u"SHGame.SHInteractionEffect_EnvironmentHighlighting"))
                throw NotWritten("another way to glow");
            return false;
        }

        // 82B14FB8: between its two colours, there and back
        void ShowGlow(ScriptMachine& m, ScriptObject& glow)
        {
            float part = Field<float>(m, glow, u"m_Time") / Field<float>(m, glow, u"m_Duration");
            part = !(part >= 0.0f) ? 0.0f : part >= 1.0f ? 1.0f : part;
            if (Field<int32_t>(m, glow, u"m_Phase") == 1)
                part = 1.0f - part;
            const Colour &from = Field<Colour>(m, glow, u"m_ColorMin"), &to = Field<Colour>(m, glow, u"m_ColorMax");
            Colour now;
            for (size_t i = 0; i < 4; i++)
                now[i] = from[i] + (to[i] - from[i]) * part;
            SetColour(m, glow, u"codeHighlighting", now);
        }

        // Function 292 of what glows: 82B14E70, 82B14D00
        void TickGlow(ScriptMachine& m, ScriptObject& glow, float seconds)
        {
            bool& active = Field<bool>(m, glow, u"m_Active");
            if (!Pulsates(m, glow)) // 82B14D28
            {
                if (active && !Field<ScriptObject*>(m, glow, u"m_Instigator"))
                    active = false;
                return;
            }
            if (!active)
                return;
            float& time = Field<float>(m, glow, u"m_Time");
            time += seconds;
            ShowGlow(m, glow);
            if (time < Field<float>(m, glow, u"m_Duration"))
                return;
            time = 0.0f;
            int32_t& phase = Field<int32_t>(m, glow, u"m_Phase");
            if (Field<bool>(m, glow, u"m_Pulsate"))
                phase = 1 - phase;
            else
                active = false, phase = 0;
        }

        // Function 288, at once: 82B14DC0, 82B14CC0
        void StopGlow(ScriptMachine& m, ScriptObject& glow)
        {
            Field<bool>(m, glow, u"m_Active") = false;
            if (Pulsates(m, glow))
            {
                SetColour(m, glow, u"codeHighlighting", Field<Colour>(m, glow, u"m_ColorMin"));
                Field<int32_t>(m, glow, u"m_Phase") = 0, Field<float>(m, glow, u"m_Time") = 0.0f;
            }
            else if (Field<bool>(m, glow, u"m_Pickable"))
                SetColour(m, glow, u"codeHighlighting2", { 1.0f, 1.0f, 1.0f, 0.0f });
        }

        // Function 288, not at once: it fades. 82B14DC0
        void FadeGlow(ScriptMachine& m, ScriptObject& glow)
        {
            if (!Pulsates(m, glow))
                return StopGlow(m, glow);
            Field<bool>(m, glow, u"m_Pulsate") = false;
            if (int32_t& phase = Field<int32_t>(m, glow, u"m_Phase"); phase == 0)
            {
                float& time = Field<float>(m, glow, u"m_Time");
                time = Field<float>(m, glow, u"m_Duration") - time;
                phase = 1;
            }
        }

        // Function 296: the one before shows again. 82B14FB8, 82B14D28
        void ResumeGlow(ScriptMachine& m, ScriptObject& glow)
        {
            if (Pulsates(m, glow))
                ShowGlow(m, glow);
            else
                TickGlow(m, glow, 0.0f);
        }

        // Function 284: 82B14BF0, 82B14C38, 82B14D48
        void BeginGlow(ScriptMachine& m, ScriptObject& glow, ScriptObject& what, ScriptObject& who, const std::vector<ScriptObject*>& materials)
        {
            Field<ScriptObject*>(m, glow, u"m_Instigator") = &who;
            ScriptArray& own = Field<ScriptArray>(m, glow, u"m_Materials");
            ResizeArray(ElementOf(m, glow, u"m_Materials"), own, int32_t(materials.size()));
            std::copy(materials.begin(), materials.end(), reinterpret_cast<ScriptObject**>(own.data));
            Field<bool>(m, glow, u"m_Active") = true;
            if (!Pulsates(m, glow))
            {
                Field<ScriptObject*>(m, glow, u"m_Target") = &what;
                Field<float>(m, glow, u"m_SqrDist") = 490000.0f;
                Field<bool>(m, glow, u"m_Pickable") = true;
                SetColour(m, glow, u"codeHighlighting2", { 0.5f, 0.8f, 1.0f, 0.8f });
                return;
            }
            if (int32_t& phase = Field<int32_t>(m, glow, u"m_Phase"); phase == 1) // from as bright as it is now
            {
                float& time = Field<float>(m, glow, u"m_Time");
                time = Field<float>(m, glow, u"m_Duration") - time;
                phase = 0;
            }
            Field<bool>(m, glow, u"m_Pulsate") = true;
        }

        // Function 512 of a mesh: how many parts with a material each it has
        int32_t PartsOf(ScriptMachine& m, const EngineState& state, ScriptObject& mesh)
        {
            if (Is(m, mesh, u"Engine.SkeletalMeshComponent")) // 82709600
            {
                ScriptObject* skin = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
                return skin ? Field<ScriptArray>(m, *m.Use(skin), u"Materials").count : 0;
            }
            if (!Is(m, mesh, u"Engine.StaticMeshComponent"))
                throw NotWritten("the parts of a mesh");
            const auto shape = state.meshes.find(Field<ScriptObject*>(m, mesh, u"StaticMesh")); // 82745830
            return shape == state.meshes.end() ? 0 : int32_t(shape->second.parts.size());
        }

        // 82B15BC0: a mesh that one thing less needs. It gets its own materials back when nothing does.
        void GiveBack(ScriptMachine& m, EngineState& state, ScriptObject& touched, int32_t which)
        {
            ScriptArray& meshes = Field<ScriptArray>(m, touched, u"m_Meshes");
            const Members one = InList(m, touched, u"m_Meshes", meshes, which);
            if (int32_t& users = one.Get<int32_t>(u"m_RefCounter"); users > 1)
            {
                users--;
                return;
            }
            if (ScriptObject* mesh = one.Get<ScriptObject*>(u"m_Mesh"))
            {
                const ScriptArray& own = Field<ScriptArray>(m, *mesh, u"Materials");
                for (int32_t i = PartsOf(m, state, *mesh); i-- > 0;)
                {
                    if (!(uint32_t(one.Get<int32_t>(u"m_Mask")) >> i & 1))
                        continue;
                    ScriptObject* now = i < own.count ? At(own, i) : nullptr;
                    if (!now)
                        throw NotWritten("a mesh that glows without a material of its own");
                    if (!Is(m, *now, u"Engine.MaterialInstance"))
                        continue;
                    if (ScriptObject* before = Field<ScriptObject*>(m, *now, u"Parent"); before != now) // 8244C810
                    {
                        At(own, i) = before;
                        MarkComponent(m, state, *mesh, Change::Everything);
                    }
                }
            }
            TakeOut(ElementOf(m, touched, u"m_Meshes"), meshes, which);
            if (const int32_t last = meshes.count; which != last)
            {
                const ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
                for (int32_t i = 0; i < all.count; i++)
                {
                    const ScriptArray& used = InList(m, touched, u"m_Actors", all, i).Get<ScriptArray>(u"m_Components");
                    std::replace(reinterpret_cast<int32_t*>(used.data), reinterpret_cast<int32_t*>(used.data) + used.count, last, which);
                }
            }
        }

        // 82B156E0
        void ForgetTouched(ScriptMachine& m, EngineState& state, ScriptObject& touched, int32_t which)
        {
            ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
            const Members one = InList(m, touched, u"m_Actors", all, which);
            ScriptObject*& glow = one.Get<ScriptObject*>(u"m_Effect");
            for (; glow; glow = Field<ScriptObject*>(m, *glow, u"m_PrevEffect"))
                StopGlow(m, *m.Use(glow));
            const ScriptArray& used = one.Get<ScriptArray>(u"m_Components");
            for (int32_t i = used.count; i-- > 0;)
                GiveBack(m, state, touched, reinterpret_cast<const int32_t*>(used.data)[i]);
            RemoveFromArray(ElementOf(m, touched, u"m_Actors"), all, which, 1);
        }

        // 82C236C0: where the parts of somebody that can be hit are now, and a box around them
        void MovePartsToHit(ScriptMachine& m, ScriptObject& parts)
        {
            const Members box = Inside(m, parts, u"m_BBox");
            Vector &low = box.Get<Vector>(u"Min"), &high = box.Get<Vector>(u"Max"), &scale = Field<Vector>(m, parts, u"m_Scale");
            uint8_t& any = box.Get<uint8_t>(u"IsValid");
            low = high = {}, any = 0;
            ScriptObject& mesh = *m.Use(Field<ScriptObject*>(m, parts, u"m_SkelMesh"));
            const float size = Field<float>(m, mesh, u"Scale");
            const Vector& sizes = Field<Vector>(m, mesh, u"Scale3D");
            scale = { sizes.x * size, sizes.y * size, sizes.z * size };
            if (ScriptObject* owner = Field<ScriptObject*>(m, mesh, u"Owner"))
            {
                const float all = Field<float>(m, *owner, u"DrawScale");
                const Vector& each = Field<Vector>(m, *owner, u"DrawScale3D");
                scale = { scale.x * (each.x * all), scale.y * (each.y * all), scale.z * (each.z * all) };
            }
            constexpr float kSame = 0x1.a36e2ep-14f;
            if (!(std::fabs(scale.x - scale.y) < kSame) || !(std::fabs(scale.y - scale.z) < kSame))
                return; // they need one size in all directions
            const ScriptArray& data = Field<ScriptArray>(m, parts, u"m_Data");
            for (int32_t i = 0; i < data.count; i++)
            {
                const Members part = InList(m, parts, u"m_Data", data, i);
                Matrix& at = part.Get<Matrix>(u"m_BoneMatrix");
                at = BoneInWorld(m, mesh, part.Get<int32_t>(u"m_BoneIndex"));
                const auto& a = at.m;
                const float first = MulSub(a[0][1], a[2][2], a[0][2] * a[2][1]), second = MulSub(a[1][1], a[2][2], a[1][2] * a[2][1]), third = MulSub(a[0][1], a[1][2], a[0][2] * a[1][1]);
                if (!(double(MulAdd(third, a[2][0], MulSub(second, a[0][0], first * a[1][0]))) > 0.0001))
                    continue;
                part.Get<bool>(u"m_Valid") = true;
                at.NormalizeAxes();
                Vector from, to;
                if (!AroundBodies(m, Inside(m, *m.Use(part.Get<ScriptObject*>(u"m_RBodyDef")), u"AggGeom"), at, scale, from, to))
                    continue;
                const auto less = [](float x, float y) { return x - y >= 0.0f ? y : x; };
                const auto more = [](float x, float y) { return x - y >= 0.0f ? x : y; };
                low = any ? Vector{ less(low.x, from.x), less(low.y, from.y), less(low.z, from.z) } : from;
                high = any ? Vector{ more(high.x, to.x), more(high.y, to.y), more(high.z, to.z) } : to;
                any = 1;
            }
        }
    }

    void BeginGameTurn(ScriptMachine& m, EngineState& state, ScriptObject& game, float seconds)
    {
        const float now = Field<float>(m, *Steps::WorldInfo(state), u"RealTimeSeconds");
        float& last = Field<float>(m, game, u"LastRealTickTime");
        Field<float>(m, game, u"DeltaTime") = seconds, Field<float>(m, game, u"RealDeltaTime") = now - last;
        last = now;
        if (Field<bool>(m, game, u"bConfigChanged")) // 82B67FF8
            SayThatSettingsChanged(m, state, game, true);
    }

    void SayThatSettingsChanged(ScriptMachine& m, EngineState& state, ScriptObject& game, bool now)
    {
        // Setting 47, whether films have words under them, is asked for by whoever shows them
        now = now || Steps::WorldWaits(m, state);
        Field<bool>(m, game, u"bConfigChanged") = !now;
        if (now)
            m.Tell(game, u"CallConfigChangedDelegates");
    }

    void EndGameTurn(ScriptMachine& m, EngineState& state, ScriptObject& game, float seconds, bool ticked)
    {
        if (ScriptObject* thoughts = Field<ScriptObject*>(m, game, u"m_AIManager"))
            Think(m, state, *m.Use(thoughts));
        if (!ticked)
            return;
        if (state.impacts && Field<ScriptArray>(m, *state.impacts, u"m_Records").count) // 82B94DD8
            throw NotWritten("the sounds of what falls");
        if (state.noises)
            TickNoteSounds(m, state, *state.noises);
        if (state.pickups)
        {
            float& next = Field<float>(m, *state.pickups, u"m_TimeToSpawnAttempt");
            if (!(next < 0.0f) && !((next -= seconds) > 0.0f))
            {
                TryToAppear(m, state, *state.pickups);
                next = Field<ScriptArray>(m, *state.pickups, u"m_SpawnRecords").count ? 0.5f : -1.0f;
            }
            float& check = Field<float>(m, *state.pickups, u"m_TimeToGroundCheck");
            if (check > 0.0f && !((check -= seconds) > 0.0f))
                RemoveFallen(m, state, *state.pickups);
        }
        if (state.entities)
            if (float& next = Field<float>(m, *state.entities, u"m_TimeToUpdate"); !((next -= seconds) > 0.0f))
                TidyLists(m, *state.entities);
    }

    void StartGlow(ScriptMachine& m, ScriptObject& touched, ScriptObject& what, ScriptObject* who, Glow how)
    {
        const ScriptArray& people = Field<ScriptArray>(m, touched, u"m_Instigators");
        if (!who || !Is(m, *who, u"SHGame.SHPawn") || !std::ranges::count(std::span(reinterpret_cast<ScriptObject**>(people.data), size_t(people.count)), who))
            return;
        const ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, touched, u"m_Actors", all, i);
            if (one.Get<ScriptObject*>(u"m_Actor") != &what)
                continue;
            const ScriptArray& used = one.Get<ScriptArray>(u"m_Components");
            if (used.count == 0)
                return;
            std::vector<ScriptObject*> materials;
            for (int32_t k = used.count; k-- > 0;)
            {
                const ScriptArray& own = InList(m, touched, u"m_Meshes", Field<ScriptArray>(m, touched, u"m_Meshes"), reinterpret_cast<const int32_t*>(used.data)[k]).Get<ScriptArray>(u"m_Materials");
                for (int32_t j = 0; j < own.count; j++)
                    materials.push_back(At(own, j));
            }
            const char16_t* const cls = how == Glow::Near ? u"SHGame.SHInteractionEffect_EnvironmentHighlighting" : how == Glow::Chosen ? u"SHGame.SHInteractionEffect_InteractionSelection" : u"SHGame.SHInteractionEffect_WeaponWearOut";
            ScriptObject*& glow = one.Get<ScriptObject*>(u"m_Effect");
            if (glow && Is(m, *glow, cls))
                return BeginGlow(m, *glow, what, *who, materials);
            ScriptObject* const made = m.MakeObject(m.Program().Find(cls), &touched, {}, nullptr);
            if (!made)
                throw ScriptError("a glow that cannot be made");
            BeginGlow(m, *made, what, *who, materials);
            Field<ScriptObject*>(m, *made, u"m_PrevEffect") = glow;
            glow = made;
            return;
        }
    }

    void EndGlow(ScriptMachine& m, ScriptObject& touched, const ScriptObject* what, bool at_once)
    {
        const ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, touched, u"m_Actors", all, i);
            if (one.Get<ScriptObject*>(u"m_Actor") != what)
                continue;
            ScriptObject*& glow = one.Get<ScriptObject*>(u"m_Effect");
            if (!glow)
                return;
            if (!at_once)
                return FadeGlow(m, *m.Use(glow));
            StopGlow(m, *m.Use(glow));
            glow = Field<ScriptObject*>(m, *glow, u"m_PrevEffect");
            if (glow)
                ResumeGlow(m, *m.Use(glow));
            return;
        }
    }

    void ForgetWhoTouches(ScriptMachine& m, ScriptObject& touched, ScriptObject& person)
    {
        ScriptArray& people = Field<ScriptArray>(m, touched, u"m_Instigators");
        ScriptObject** const first = reinterpret_cast<ScriptObject**>(people.data);
        ScriptObject** const own = std::find(first, first + people.count, &person);
        if (own == first + people.count)
            return;
        *own = first[people.count - 1]; // 82C4CF40
        ResizeArray(ElementOf(m, touched, u"m_Instigators"), people, people.count - 1);
        const ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
        for (int32_t i = 0; i < all.count; i++)
        {
            ScriptObject*& shown = InList(m, touched, u"m_Actors", all, i).Get<ScriptObject*>(u"m_Effect");
            ScriptObject** place = &shown;
            bool any = false;
            while (ScriptObject* const glow = *place)
            {
                ScriptObject*& before = Field<ScriptObject*>(m, *m.Use(glow), u"m_PrevEffect");
                if (Field<ScriptObject*>(m, *glow, u"m_Instigator") == &person)
                    StopGlow(m, *glow), *place = before, any = true;
                else
                    place = &before;
            }
            if (any && shown)
                ResumeGlow(m, *shown);
        }
    }

    void NeverGlow(ScriptMachine& m, EngineState& state, ScriptObject& touched, const ScriptObject& what)
    {
        const ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
        for (int32_t i = 0; i < all.count; i++)
            if (InList(m, touched, u"m_Actors", all, i).Get<ScriptObject*>(u"m_Actor") == &what)
                return ForgetTouched(m, state, touched, i);
    }

    void TickTouched(ScriptMachine& m, EngineState& state, float seconds)
    {
        if (!state.touched)
            return;
        const ScriptArray& all = Field<ScriptArray>(m, *state.touched, u"m_Actors");
        for (int32_t i = all.count; i-- > 0;)
        {
            const Members one = InList(m, *state.touched, u"m_Actors", all, i);
            if (ScriptObject* actor = one.Get<ScriptObject*>(u"m_Actor"); !actor || IsLeaving(m, *actor))
            {
                ForgetTouched(m, state, *state.touched, i);
                continue;
            }
            ScriptObject*& glow = one.Get<ScriptObject*>(u"m_Effect");
            if (glow && !Field<bool>(m, *m.Use(glow), u"m_Active")) // the one before it shows again
            {
                glow = Field<ScriptObject*>(m, *glow, u"m_PrevEffect");
                if (glow)
                    ResumeGlow(m, *m.Use(glow));
            }
            if (glow)
                TickGlow(m, *glow, seconds);
        }
    }

    void FinishTurn(ScriptMachine& m, EngineState& state)
    {
        if (state.entities)
        {
            const ScriptArray& people = Field<ScriptArray>(m, *state.entities, u"m_Pawns");
            for (int32_t i = people.count; i-- > 0;)
                if (ScriptObject* one = At(people, i); one && Is(m, *one, u"SHGame.SHPawn"))
                    if (ScriptObject* parts = Field<ScriptObject*>(m, *one, u"m_DmgModel"))
                        MovePartsToHit(m, *m.Use(parts));
        }
        if (state.lines) // 82602748
            Field<bool>(m, *state.lines, u"bNeedsReattach") = true;
    }

    void TickAction(ScriptMachine& m, ScriptObject& place, float seconds)
    {
        const int32_t active = Field<int32_t>(m, place, u"m_ActiveCompIndex");
        if (active == -1)
            return;
        ScriptObject* condition = Field<ScriptObject*>(m, *m.Use(At(Field<ScriptArray>(m, place, u"m_CompList"), active)), u"m_Condition");
        if (!condition || !Is(m, *condition, u"SHGame.ActionPoint2Condition_PlayerMovesForward"))
            return;
        // 82B26DA0: how long the player has been going forward. What was not told again since the last frame is over.
        ScriptArray& records = Field<ScriptArray>(m, *condition, u"m_Records");
        for (int32_t i = records.count; i-- > 0;)
        {
            const Members one = InList(m, *condition, u"m_Records", records, i);
            if (bool& told = one.Get<bool>(u"m_Valid"); told)
                one.Get<float>(u"m_Duration") += seconds, told = false;
            else
                TakeOut(ElementOf(m, *condition, u"m_Records"), records, i);
        }
    }
}
