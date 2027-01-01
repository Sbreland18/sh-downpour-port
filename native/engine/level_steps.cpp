#include "level_steps.h"

#include "blow_hits.h"
#include "player_camera.h"
#include "reach.h"
#include "teleport.h"
#include "components.h"
#include "gadgets.h"
#include "scalar_math.h"
#include "slides.h"
#include "sequences.h"
#include "sounds.h"
#include "text.h"

#include <cmath>
#include <cstring>

namespace Native
{
    using namespace Steps;

    namespace
    {
        // 82ADA748 after 826E8CE0: a person of this game, or the one that a controller has
        ScriptObject* PersonOf(ScriptMachine& m, ScriptObject* o)
        {
            if (ScriptObject* controller = As(m, o, u"Engine.Controller"))
                o = Field<ScriptObject*>(m, *controller, u"Pawn");
            return As(m, o, u"SHGame.SHPawn");
        }

        // The first player's controller, if it is of this game's kind
        ScriptObject* ThePlayer(ScriptMachine& m, EngineState& state)
        {
            for (ScriptObject* player : Players(m, state))
                if (Is(m, *player, u"SHGame.SHPlayerController"))
                    return player;
            return nullptr;
        }

        // 826E6F20: hurts or heals what is around each target; the targets themselves have a function for it.
        void ChangeHealth(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (!Field<bool>(m, op, u"bRadial"))
                return CallTargets(m, state, op);
            ScriptObject* by = Field<ScriptObject*>(m, op, u"Instigator");
            if (ScriptObject* pawn = As(m, by, u"Engine.Pawn"))
                by = Field<ScriptObject*>(m, *pawn, u"Controller");
            by = As(m, by, u"Engine.Controller");
            const float radius = Field<float>(m, op, u"Radius"), momentum = Field<float>(m, op, u"Momentum");
            ScriptObject* const kind = Field<ScriptObject*>(m, op, u"DamageType");
            const std::u16string name = u"Target";
            for (ScriptObject** target : Objects(m, state, op, &name))
            {
                ScriptObject* actor = As(m, *target, u"Engine.Actor");
                if (ScriptObject* controller = As(m, actor, u"Engine.Controller"))
                    actor = Field<ScriptObject*>(m, *controller, u"Pawn");
                if (!actor || Field<bool>(m, *actor, u"bDeleteMe"))
                    continue;
                const Vector centre = Field<Vector>(m, *actor, u"Location");
                // 8267B060: what can be run into and reaches into the sphere
                std::vector<ScriptObject*> near;
                state.tree.Within({ centre.x - radius, centre.y - radius, centre.z - radius }, { centre.x + radius, centre.y + radius, centre.z + radius }, [&](ScriptObject& part) {
                    ScriptObject* owner = Field<ScriptObject*>(m, part, u"Owner");
                    if (!owner || owner == actor || !Field<bool>(m, part, u"CollideActors") || !Field<bool>(m, *owner, u"bCollideActors") || std::find(near.begin(), near.end(), owner) != near.end())
                        return false;
                    const Members bounds = Inside(m, part, u"Bounds");
                    const Vector middle = bounds.Get<Vector>(u"Origin"), half = bounds.Get<Vector>(u"BoxExtent");
                    const auto beyond = [](float at, float from, float size) { return at < from - size ? at - (from - size) : at > from + size ? at - (from + size) : 0.0f; };
                    const float x = beyond(centre.x, middle.x, half.x), y = beyond(centre.y, middle.y, half.y), z = beyond(centre.z, middle.z, half.z);
                    if (radius * radius >= x * x + y * y + z * z)
                        near.push_back(owner);
                    return false;
                });
                for (size_t i = near.size(); i-- > 0;) // the last one found first
                {
                    ScriptObject& hit = *near[i];
                    const Vector at = Field<Vector>(m, hit, u"Location");
                    Vector way{ at.x - centre.x, at.y - centre.y, at.z - centre.z };
                    const float distance = std::sqrt(MulAdd(way.x, way.x, MulAdd(way.y, way.y, way.z * way.z)));
                    if (distance > radius)
                        continue;
                    constexpr double kNothing = 0x1.a36e2eb1c432dp-14;
                    if (distance > kNothing)
                    {
                        const float part = 1.0f / distance;
                        way = { part * way.x, way.y * part, way.z * part };
                    }
                    float amount = Field<float>(m, op, u"Amount");
                    if (Field<bool>(m, op, u"bFalloff") && radius > kNothing)
                        amount = (1.0f - distance / radius) * amount;
                    if (Field<bool>(m, op, u"bHeal"))
                        m.Tell(hit, u"HealDamage", WholeNumber(amount), by, kind);
                    else
                        TellHarm(m, hit, WholeNumber(amount), by, centre, { way.x * momentum, way.y * momentum, way.z * momentum }, kind);
                }
            }
            CallTargets(m, state, op);
        }

        // 82C01F18, 82BF8718: a fright for the player, which lasts and then goes
        void Frighten(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (ScriptObject* player = ThePlayer(m, state))
            {
                const float value = Field<float>(m, op, u"Value"), lasts = Field<float>(m, op, u"SustainTime"), goes = Field<float>(m, op, u"DecayTime");
                ScriptArray& frights = Field<ScriptArray>(m, *player, u"ScareImpulses");
                if (value > 0.0f && !(lasts < 0.0f) && !(goes < 0.0f) && frights.count < 10)
                {
                    InsertInArray(ElementOf(m, *player, u"ScareImpulses"), frights, frights.count, 1);
                    const Members fright = InList(m, *player, u"ScareImpulses", frights, frights.count - 1);
                    fright.Get<float>(u"Value") = value, fright.Get<float>(u"DecayTime") = goes, fright.Get<float>(u"Time2Go") = lasts + goes;
                }
            }
            FireIf(m, op, 0);
        }
        // 82C01FC0: how frightened the player is at least, or at most
        void LimitFright(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (ScriptObject* player = ThePlayer(m, state))
            {
                const bool most = Field<bool>(m, op, u"bSetMaxLevel");
                Field<float>(m, *player, most ? u"TargetScareMaxLevel" : +u"TargetScareMinLevel") = Field<float>(m, op, u"Value");
                Field<float>(m, *player, most ? u"ScareMaxLevelTime2Go" : +u"ScareMinLevelTime2Go") = Field<float>(m, op, u"Time");
            }
            FireIf(m, op, 0);
        }

        // 82BFD7F8, 82AF10B0, 82AFFF28: shows or hides what people carry
        void ShowWeapons(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            const bool shows = HasImpulse(m, op, 0), all = Field<bool>(m, op, u"m_AllAttached");
            const ScriptArray targets = Field<ScriptArray>(m, op, u"Targets");
            for (int32_t i = targets.count; i-- > 0;)
            {
                ScriptObject* person = PersonOf(m, At(targets, i));
                ScriptObject* hands = person ? Field<ScriptObject*>(m, *person, u"m_InventoryController") : nullptr;
                if (!hands)
                    continue;
                ScriptObject* bag = Field<ScriptObject*>(m, *hands, u"m_InvManager");
                if (!bag)
                    throw ScriptError("hands without a bag");
                const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
                for (int32_t k = slots.count; k-- > 0;)
                {
                    ScriptObject* thing = InList(m, *bag, u"m_Slots", slots, k).Get<ScriptObject*>(u"m_Item");
                    if (!thing)
                        throw ScriptError("a place in a bag with nothing in it");
                    if (Field<int32_t>(m, *thing, u"m_AttachPointIndex") == -1 && !(Field<bool>(m, *thing, u"m_InHolster") && all))
                        continue;
                    ShowItem(m, state, *thing, shows);
                }
            }
            FireIf(m, op, 0);
        }

        // 82BFCC88: whether a person has things, or has them in their hands
        void LookIntoBag(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            ScriptObject* person = PersonOf(m, Field<ScriptObject*>(m, op, u"m_Pawn"));
            if (!person)
                return;
            const ScriptArray& wanted = Field<ScriptArray>(m, op, u"m_ItemIDs");
            ScriptObject* bag = Field<ScriptObject*>(m, *person, u"m_InventoryManager");
            if (!bag && wanted.count > 0)
                throw ScriptError("a person without a bag");
            int32_t there = 0, held = 0;
            for (int32_t i = wanted.count; i-- > 0;)
            {
                const std::u16string id = Folded(reinterpret_cast<const std::u16string*>(wanted.data)[i]);
                const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
                for (int32_t k = 0; k < slots.count; k++) // 82AF56E8
                {
                    ScriptObject* thing = InList(m, *bag, u"m_Slots", slots, k).Get<ScriptObject*>(u"m_Item");
                    ScriptObject* what = thing ? Field<ScriptObject*>(m, *thing, u"m_Definition") : nullptr;
                    if (!what)
                        throw ScriptError("a place in a bag with nothing in it");
                    if (Folded(Inside(m, *what, u"m_Data").Get<std::u16string>(u"m_ID")) != id)
                        continue;
                    there++;
                    held += Field<int32_t>(m, *thing, u"m_AttachPointIndex") != -1;
                    break;
                }
            }
            const bool in_hands = Field<bool>(m, op, u"m_AsCurrent");
            const bool yes = Field<bool>(m, op, u"m_AllItems") ? there == wanted.count || held == wanted.count : in_hands ? held > 0 : there > 0;
            FireIf(m, op, yes ? 0 : 1);
        }

        // 82BFE330
        void SwitchEntities(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            const bool on = HasImpulse(m, op, 0);
            const ScriptArray targets = Field<ScriptArray>(m, op, u"Targets");
            for (int32_t i = targets.count; i-- > 0;)
                if (ScriptObject* entity = As(m, At(targets, i), u"SHGame.EntityBase"))
                    on ? EnableEntity(m, state, *entity) : DisableEntity(m, state, *entity);
            FireIf(m, op, 0);
        }

        // 82C0B5F0: whether some or all are in a room
        void AreInRoom(ScriptMachine& m, ScriptObject& op)
        {
            ScriptObject* room = As(m, Field<ScriptObject*>(m, op, u"m_Volume"), u"Engine.Volume");
            if (!room)
                return FireIf(m, op, 1);
            const ScriptArray &actors = Field<ScriptArray>(m, op, u"m_Actors"), &inside = Field<ScriptArray>(m, *room, u"Touching");
            const auto in = [&](const ScriptObject* o) {
                for (int32_t i = 0; i < inside.count; i++)
                    if (At(inside, i) == o)
                        return true;
                return false;
            };
            const int32_t needed = Field<bool>(m, op, u"m_AllInside") ? actors.count : 1;
            int32_t there = 0;
            for (int32_t i = 0; i < actors.count; i++)
                if (ScriptObject* actor = As(m, At(actors, i), u"Engine.Actor"))
                {
                    ScriptObject* pawn = As(m, actor, u"Engine.Controller") ? Field<ScriptObject*>(m, *actor, u"Pawn") : nullptr;
                    there += in(actor) || (pawn && in(pawn));
                }
            FireIf(m, op, there >= needed ? 0 : 1);
        }

        bool IsInState(ScriptMachine& m, ScriptObject& person, uint8_t state) // 82C1A710
        {
            struct Bits
            {
                uint32_t high, low;
            };
            const Bits bits = Field<Bits>(m, person, u"m_PawnState");
            state &= 127; // the processor's shift uses seven bits
            return state < 64 && ((state < 32 ? bits.low : bits.high) >> (state & 31) & 1) != 0;
        }

        // 82C02088: whether anyone in a room is in certain states
        void IsAnyoneInRoom(ScriptMachine& m, ScriptObject& op)
        {
            if (ScriptObject* room = Field<ScriptObject*>(m, op, u"m_Volume"))
            {
                const ScriptArray &inside = Field<ScriptArray>(m, *room, u"Touching"), &wanted = Field<ScriptArray>(m, op, u"m_PawnStateQueries");
                for (int32_t i = 0; i < inside.count; i++)
                {
                    ScriptObject* person = As(m, At(inside, i), u"SHGame.SHPawn");
                    if (!person || (Field<bool>(m, op, u"m_ExcludePlayer") && As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"Engine.PlayerController")) ||
                        (Field<bool>(m, op, u"m_CheckOnlyAlive") && Field<int32_t>(m, *person, u"Health") <= 0))
                        continue;
                    bool fits = true;
                    for (int32_t k = 0; k < wanted.count && fits; k++)
                    {
                        const Members state = InList(m, op, u"m_PawnStateQueries", wanted, k);
                        fits = IsInState(m, *person, state.Get<uint8_t>(u"m_State")) == state.Get<bool>(u"m_Set");
                    }
                    if (fits)
                        return FireIf(m, op, 0);
                }
            }
            FireIf(m, op, 1);
        }

        // The game's keeper of saved games
        ScriptObject* Saves(ScriptMachine& m, EngineState& state)
        {
            for (ScriptObject* s : state.subsystems)
                if (As(m, s, u"SHGame.SHGameSaveMgr"))
                    return s;
            return nullptr;
        }
        // 82C0CF40, 82C0D008: waits until a saved game is loaded, or says at once whether one is
        bool IsLoading(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* saves = Saves(m, state);
            return saves && Field<bool>(m, *saves, u"LoadInProgress");
        }
        void AskWhetherLoading(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const bool loading = IsLoading(m, state);
            bool& finished = Field<bool>(m, op, u"IsFinished") = false;
            if (loading && !Field<bool>(m, op, u"TriggerImmediately"))
                return;
            FireIf(m, op, loading ? 1 : 0);
            finished = true;
        }
        bool WaitWhileLoading(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            bool& finished = Field<bool>(m, op, u"IsFinished");
            if (finished || Field<bool>(m, op, u"TriggerImmediately"))
                return finished;
            if (IsLoading(m, state))
                return false;
            FireIf(m, op, 0);
            finished = Saves(m, state) != nullptr;
            return true;
        }

        // The value of a material that rises or falls: 82C0CAB8, 82C0CB98, 82C0CC78
        enum class Blend : uint8_t
        {
            Rises,
            Falls,
            Waits = 3,
        };
        void StartBlend(ScriptMachine& m, ScriptObject& op)
        {
            Field<Blend>(m, op, u"CurrentState") = Blend::Waits;
            if (Field<ScriptArray>(m, op, u"MaterialInstances").count == 0 || Field<ScriptName>(m, op, u"BlendParamName") == ScriptName{})
                return FireIf(m, op, 2);
            for (const char16_t* name : { u"BlendOutTime", u"BlendInTime" })
                if (float& time = Field<float>(m, op, name); !(time > 0.0f))
                    time = 0x1.a36e2ep-14f;
            if (Field<bool>(m, op, u"OverrideInitialBlendValue"))
                Field<float>(m, op, u"CurrentValue") = Field<float>(m, op, u"BlendOverrideValue");
            FireIf(m, op, 0);
        }
        void TurnBlend(ScriptMachine& m, ScriptObject& op, float least, float most)
        {
            Blend& now = Field<Blend>(m, op, u"CurrentState");
            float& value = Field<float>(m, op, u"CurrentValue");
            const int32_t inputs = Links(m, op, u"InputLinks").count;
            const auto asked = [&](int32_t i) { return i < inputs && HasImpulse(m, op, i); };
            const bool other = asked(2);
            if (asked(0))
                now = Blend::Rises;
            else if (asked(1))
                now = Blend::Falls;
            else if (other && (now == Blend::Rises || (now == Blend::Waits && !(value < most))))
                now = Blend::Falls;
            else if (other && (now == Blend::Falls || (now == Blend::Waits && !(value > least))))
                now = Blend::Rises;
            else
                return;
            if (now == Blend::Rises ? value < least : value > most)
                value = now == Blend::Rises ? least : most;
        }
        bool GoOnBlending(ScriptMachine& m, ScriptObject& op, float seconds)
        {
            const float least = Field<float>(m, op, u"BlendMinValue"), most = Field<float>(m, op, u"BlendMaxValue");
            TurnBlend(m, op, least, most);
            Blend& now = Field<Blend>(m, op, u"CurrentState");
            if (now == Blend::Waits)
                return true;
            float& value = Field<float>(m, op, u"CurrentValue");
            float step = 0;
            if (now == Blend::Rises)
                step = seconds / ((most - least) * Field<float>(m, op, u"BlendInTime"));
            else if (now == Blend::Falls)
                step = -1.0f / ((most - least) * Field<float>(m, op, u"BlendOutTime")) * seconds;
            value = value + step;
            if (value < least || value > most)
            {
                value = value < least ? least : most;
                now = Blend::Waits;
                FireIf(m, op, 1);
            }
            const ScriptArray& materials = Field<ScriptArray>(m, op, u"MaterialInstances");
            for (int32_t i = materials.count; i-- > 0;)
                if (ScriptObject* material = At(materials, i))
                    SetMaterialNumber(m, *material, Field<ScriptName>(m, op, u"BlendParamName"), value);
            return false;
        }

        // 82C07CC8, 82C2C330: what hangs on the right hand of the big Wheelman
        void ArmWheelman(ScriptMachine& m, EngineState& state, ScriptObject& op, const Members& group)
        {
            ScriptObject* const boss = As(m, Field<ScriptObject*>(m, op, u"m_Boss"), u"SHGame.SHPawnBoss_WheelmanBigBase");
            if (!boss)
                return m.Warn("the set-up of the Wheelman's fight without him");
            const Members settings = Inside(m, op, u"m_Settings");
            for (const char16_t* list : { u"m_RHandVolDamage", u"m_RHandVolBlock" })
                for (int32_t i = 0; i < settings.Get<ScriptArray>(list).count; i++)
                {
                    const Members one = settings.InList(list, i);
                    ScriptObject* const thing = m.Use(one.Get<ScriptObject*>(u"m_Actor"));
                    if (!thing)
                        continue;
                    Append(m, *boss, list, thing);
                    SetBase(m, state, *thing, boss, {}, Field<ScriptObject*>(m, *boss, u"Mesh"), one.Get<ScriptName>(u"m_Socket"), false);
                }
            if (group.Get<int32_t>(u"m_OLinksNum") > 0)
                FireIf(m, op, group.Get<int32_t>(u"m_OLinkFirst"));
        }

        // 82BFA390: each of a step's groups of links on its own, if something arrives at one of its inputs
        void RunGroups(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (Field<bool>(m, op, u"Obsolete"))
                return;
            const bool place = Is(m, op, u"SHGame.SeqAct_RichPresence_Location"), activity = Is(m, op, u"SHGame.SeqAct_RichPresence_Activity");
            const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
            for (int32_t i = 0; i < groups.count; i++)
            {
                const Members group = InList(m, op, u"Groups", groups, i);
                const int32_t first = group.Get<int32_t>(u"m_ILinkFirst"), count = group.Get<int32_t>(u"m_ILinksNum");
                bool any = false;
                for (int32_t k = first; k < first + count && !any; k++)
                    any = HasImpulse(m, op, k);
                if (!any)
                    continue;
                if (Is(m, op, u"SHGame.SeqAct_Boss_Wheelman_Setup"))
                {
                    ArmWheelman(m, state, op, InList(m, op, u"Groups", Field<ScriptArray>(m, op, u"Groups"), 0));
                    continue;
                }
                if (!place && !activity)
                    Missing(m, op);
                ScriptObject* told = state.presence;
                if (told && place) // 82C11F90
                {
                    const int32_t where = Field<int32_t>(m, *told, u"m_LocationVal") = Field<uint8_t>(m, op, u"m_Location");
                    if (where == 0)
                        Field<int32_t>(m, *told, u"m_ActivityVal") = 0;
                    TellFriends(m, state, *state.presence);
                }
                else if (told) // 82C11D58
                {
                    constexpr uint8_t kFight = 11; // which another function ends
                    const uint8_t what = Field<uint8_t>(m, op, u"m_Activity");
                    const int32_t value = what < 10 ? what + 1 : 0;
                    int32_t& now = Field<int32_t>(m, *told, u"m_ActivityVal");
                    const float lasts = Field<float>(m, op, u"m_Duration");
                    Field<float>(m, *told, u"m_ActivityTime") = lasts - 30.0f >= 0.0f ? lasts : 30.0f;
                    if (now == kFight)
                        Field<int32_t>(m, *told, u"m_ActivityPrevVal") = value;
                    else
                    {
                        now = value;
                        if (!Field<bool>(m, *told, u"m_InCombat"))
                            TellFriends(m, state, *state.presence);
                    }
                }
                if (const Members outputs = InList(m, op, u"Groups", groups, 0); outputs.Get<int32_t>(u"m_OLinksNum") > 0)
                    FireIf(m, op, outputs.Get<int32_t>(u"m_OLinkFirst"));
            }
        }
    }

    ScriptObject* Subsystem(ScriptMachine& m, const EngineState& state, const char16_t* kind) // 8293BA98
    {
        const auto there = std::ranges::find_if(state.subsystems, [&](ScriptObject* one) { return As(m, one, kind) != nullptr; });
        return there == state.subsystems.end() ? nullptr : *there;
    }

    bool IsInMainMenu(ScriptMachine& m, const EngineState& state)
    {
        ScriptObject* const engine = As(m, state.engine, u"Engine.GameEngine");
        return engine && Folded(Inside(m, *engine, u"LastURL").Get<std::u16string>(u"Map")) == u"shmenu";
    }

    ScriptObject* FirstPlayer(ScriptMachine& m, EngineState& state) { return ThePlayer(m, state); }

    // 8276AB38: other music, with the old one fading out
    void PlayMusic(ScriptMachine& m, EngineState& state, const Members& track)
    {
        ScriptObject& info = *WorldInfo(state);
        const Members current = Inside(m, info, u"CurrentMusicTrack");
        ScriptObject* cue = track.Get<ScriptObject*>(u"TheSoundCue");
        ScriptObject*& music = Field<ScriptObject*>(m, info, u"MusicComp");
        if (music)
        {
            if (cue == current.Get<ScriptObject*>(u"TheSoundCue"))
                return;
            FadeSoundOut(m, state, *music, current.Get<float>(u"FadeOutTime"), current.Get<float>(u"FadeOutVolumeLevel"));
        }
        const bool stays = track.Get<bool>(u"bPersistentAcrossLevels");
        ScriptObject* sound = nullptr;
        if (stays || (cue && state.engine && Field<bool>(m, *state.engine, u"bUseSound")))
            sound = m.MakeObject(m.Program().Find(u"Engine.AudioComponent"), state.transient, {}, nullptr);
        if (sound && stays)
        {
            HaltSound(m, state, *sound);
            Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
        }
        else if (sound)
        {
            for (const char16_t* flag : { u"bIsUISound", u"bUseOwnerLocation", u"bAutoPlay", u"bAutoDestroy", u"bStopWhenOwnerDestroyed" })
                Field<bool>(m, *sound, flag) = false;
            Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
            Matrix here;
            for (size_t i = 0; i < 4; i++)
                here.m[i][i] = 1.0f;
            AttachComponent(m, state, *sound, nullptr, here);
        }
        if ((music = sound))
        {
            Field<bool>(m, *sound, u"bAllowSpatialization") = false;
            for (const char16_t* flag : { u"bAutoDestroy", u"bShouldRemainActiveIfDropped", u"bIsMusic" })
                Field<bool>(m, *sound, flag) = true;
            Field<bool>(m, *sound, u"bAutoPlay") = track.Get<bool>(u"bAutoPlay");
            Field<bool>(m, *sound, u"bIgnoreForFlushing") = stays;
            FadeSoundIn(m, state, *sound, track.Get<float>(u"FadeInTime"), track.Get<float>(u"FadeInVolumeLevel"));
        }
        for (const char16_t* name : { u"CurrentMusicTrack", u"ReplicatedMusicTrack" })
            CopyValue(*info.type->by_name.at({ m.World().Names().Index(name), 0 }), Inside(m, info, name).Data(), track.Data());
        Field<bool>(m, info, u"bNetDirty") = true;
    }

    void TellFriends(ScriptMachine& m, EngineState& state, ScriptObject& presence)
    {
        const std::vector<ScriptObject*> players = Players(m, state);
        ScriptObject* player = players.empty() ? nullptr : As(m, Field<ScriptObject*>(m, *players[0], u"Player"), u"Engine.LocalPlayer");
        const ScriptFunction* const update = m.FindFunction(presence, m.NameFrom(u"UpdateRichPresence"));
        if (!update || update->parameters.empty() || update->parameters[0]->type != VariableType::Int)
            throw ScriptError("nothing to tell friends with");
        std::vector<std::byte> answer(update->result ? size_t(update->result->element_size) : 0);
        const int32_t number = player ? Field<int32_t>(m, *player, u"ControllerId") : -1;
        m.Event(presence, *update, [&](std::byte* block) { *reinterpret_cast<int32_t*>(block + update->parameters[0]->offset) = number; }, {}, answer.data()); // what it answers is not looked at
    }

    bool ActivateLevelStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        const auto material = [&] { return Field<ScriptObject*>(m, op, u"MatInst"); };
        const auto name = [&] { return Field<ScriptName>(m, op, u"ParamName"); };
        switch (function)
        {
        case 0x826E6F20: ChangeHealth(m, state, op); return true;
        case 0x82C01F18: Frighten(m, state, op); return true;
        case 0x82C080A0: ChangePlayerCamera(m, state, op); return true;
        case 0x82C0E950: SetSlideParameters(m, state, op); return true;
        case 0x82C0F290: TeleportActors(m, state, op); return true;
        case 0x82C01FC0: LimitFright(m, state, op); return true;
        case 0x82BFD7F8: ShowWeapons(m, state, op); return true;
        case 0x82BFCC88: LookIntoBag(m, state, op); return true;
        case 0x82BFE330: SwitchEntities(m, state, op); return true;
        case 0x82C0B5F0: AreInRoom(m, op); return true;
        case 0x82C02088: IsAnyoneInRoom(m, op); return true;
        case 0x826EF820: PlayMusic(m, state, Inside(m, op, u"MusicTrack")); return true;
        case 0x82C0CF40: AskWhetherLoading(m, state, op); return true;
        case 0x82C0CAB8: StartBlend(m, op); return true;
        case 0x82BFA390: RunGroups(m, state, op); return true;
        case 0x826E66E8: // SetMatInstScalarParam, SetScalarParam
            if (ScriptObject* o = material())
                SetMaterialNumber(m, *o, name(), Field<float>(m, op, u"ScalarValue"));
            return true;
        case 0x82A0EAC0: // SetVectorParam
            if (ScriptObject* o = material())
                SetMaterialColour(m, *o, name(), Field<std::array<float, 4>>(m, op, u"VectorValue"));
            return true;
        case 0x82A0EAF0: // SetTextureParam
            if (ScriptObject* o = material())
                SetMaterialTexture(m, *o, name(), Field<ScriptObject*>(m, op, u"NewTexture"));
            return true;
        case 0x82C0CE90: // GetDifficulty
        {
            ScriptObject* game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
            Field<int32_t>(m, op, u"AdventureDifficulty") = game ? AdventureDifficulty(m, state, *game) : 0;
            Field<int32_t>(m, op, u"GameDifficulty") = game ? GameDifficulty(m, state, *game) : 0;
            CallTargets(m, state, op);
            return true;
        }
        case 0x82C12F38: // AP2GetActiveComponent
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            ScriptObject* place = targets.count == 1 ? As(m, At(targets, 0), u"SHGame.ActionPoint2") : nullptr;
            if (place)
                Field<int32_t>(m, op, u"m_CompIndex") = Field<int32_t>(m, *place, u"m_ActiveCompIndex");
            FireIf(m, op, place ? 0 : 1);
            return true;
        }
        default: return false;
        }
    }

    std::optional<bool> UpdateLevelStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x82C0D008: return WaitWhileLoading(m, state, op);
        case 0x82C0CC78: return GoOnBlending(m, op, seconds);
        default: return std::nullopt;
        }
    }

    bool DeactivateLevelStep(ScriptMachine& m, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82C0CB88: Field<Blend>(m, op, u"CurrentState") = Blend::Waits; return true; // BlendMatInstScalarParam
        default: return false;
        }
    }
}
