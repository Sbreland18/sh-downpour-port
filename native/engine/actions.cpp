#include "actions.h"
#include "shadow_people.h"

#include "ai_orders.h"
#include "aims.h"
#include "animation_notes.h"
#include "blow_hits.h"
#include "bone_meshes.h"
#include "books.h"
#include "character_parts.h"
#include "components.h"
#include "death_screen.h"
#include "dialogs.h"
#include "gadgets.h"
#include "hands.h"
#include "interface_screens.h"
#include "particles.h"
#include "pickups.h"
#include "player_camera.h"
#include "player_pictures.h"
#include "player_turn.h"
#include "poses.h"
#include "reach.h"
#include "sequences.h"
#include "socket_effects.h"
#include "sounds.h"
#include "speech.h"
#include "statistics.h"
#include "surfaces.h"
#include "thinking.h"
#include "wheelman.h"
#include "wounds.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Course : int32_t { kInactive, kWaiting, kActive, kSucceeded, kDidNotSucceed }; // ActorAction.m_Status
        // Of m_PawnState, as far as actions change them
        enum : uint32_t { kStrafes = 0, kFights = 1, kBlocks = 2, kWrestles = 3, kPushes = 4, kStunned = 7, kAtDoor = 8, kUnhurt = 9, kAtPoint = 10, kLies = 11, kStaysDown = 12,
                          kScared = 15, kScaredLow = 16, kLed = 24, kUsesPoint = 29 };

        ScriptObject& The(ScriptObject* o, const char* what) { return o ? *o : throw ScriptError(what); }
        int32_t& CourseOf(ScriptMachine& m, ScriptObject& action) { return Field<int32_t>(m, action, u"m_Status"); }
        ScriptObject* ControllerOf(ScriptMachine& m, ScriptObject& person, const char16_t* cls) { return As(m, m.Use(Field<ScriptObject*>(m, person, u"Controller")), cls); }
        ScriptObject* PlayerOf(ScriptMachine& m, ScriptObject& person) { return ControllerOf(m, person, u"SHGame.SHPlayerController"); }
        bool IsPlayed(ScriptMachine& m, ScriptObject& person) // function 364: 8267D490
        {
            return ControllerOf(m, person, u"Engine.PlayerController") != nullptr;
        }
        float Now(ScriptMachine& m, EngineState& state) { return Field<float>(m, The(WorldInfo(state), "an action outside the world"), u"TimeSeconds"); }
        ScriptObject* TargetOf(ScriptMachine& m, ScriptObject& interaction) // what is used, 0 if nothing
        {
            return m.Use(Field<ScriptObject*>(m, The(m.Use(Field<ScriptObject*>(m, interaction, u"m_Desc")), "an interaction without its kind"), u"m_Target"));
        }
        uint8_t KindOfUse(ScriptMachine& m, ScriptObject& interaction) { return Field<uint8_t>(m, The(m.Use(Field<ScriptObject*>(m, interaction, u"m_Desc")), "an interaction without its kind"), u"m_ID"); }
        ScriptObject& PicturesOf(ScriptMachine& m, ScriptObject& player) { return The(m.Use(Field<ScriptObject*>(m, player, u"PostProcesses")), "a player without pictures"); }

        // ---- Damage ----

        // 82B06C50: how it sounds and looks to be hurt
        void ShowHarm(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action, const Members& harm)
        {
            ScriptObject* matter = m.Use(harm.Get<ScriptObject*>(u"m_PhyMaterial"));
            if (!matter)
                if (ScriptObject* const material = m.Use(harm.Get<ScriptObject*>(u"m_Material")))
                    matter = MatterOfSurface(m, material);
            ScriptObject& mesh = The(m.Use(Field<ScriptObject*>(m, person, u"Mesh")), "somebody without a mesh is hurt");
            if (!matter)
                if (ScriptObject* const bodies = m.Use(Field<ScriptObject*>(m, mesh, u"PhysicsAsset")))
                    if (const ScriptArray& all = Field<ScriptArray>(m, *bodies, u"BodySetup"); all.count > 0)
                        matter = m.Use(Field<ScriptObject*>(m, The(m.Use(At(all, 0)), "a body without its setup"), u"PhysMaterial"));
            ScriptObject* known = nullptr; // 82BF52A0: what there is to know about flesh of this kind
            for (int32_t depth = 0; matter && !known && depth < 32; depth++, matter = m.Use(Field<ScriptObject*>(m, *matter, u"Parent")))
                if (ScriptObject* const more = As(m, m.Use(Field<ScriptObject*>(m, *matter, u"PhysicalMaterialProperty")), u"SHGame.SHPhysicalMaterialProperty"))
                    known = As(m, m.Use(Field<ScriptObject*>(m, *more, u"m_SemanticMaterial")), u"SHGame.SHSemanticMaterial2_Pawn");
            if (!known && state.surfaces)
                known = m.Use(Field<ScriptObject*>(m, *m.Use(state.surfaces), u"m_DefMaterialPawn"));
            if (!known)
                return;
            constexpr int32_t kLight = 2; // of the reaction
            const bool heavy = harm.Get<int32_t>(u"m_Reaction") > kLight;
            if (!harm.Get<bool>(u"m_WithoutInjurySound"))
                if (ScriptObject* const scream = Inside(m, *known, u"m_Injury").Get<ScriptObject*>(heavy ? u"m_SoundHeavy" : u"m_SoundNormal"); scream && state.noises && MayBeHeardToo(m, *state.noises, person))
                    if (ScriptObject* const sound = MakeSound(m, state, scream, &person, false, false))
                    {
                        Field<bool>(m, *sound, u"bIsUISound") = false;
                        for (const char16_t* flag : { u"bUseOwnerLocation", u"bAutoDestroy", u"bStopWhenOwnerDestroyed", u"bAllowSpatialization" })
                            Field<bool>(m, *sound, flag) = true;
                        StartSound(m, state, *sound);
                        KeepSound(m, state, *state.noises, person, &action, { 0.0f, 0.1f, 0.1f, true, true }, *sound);
                    }
            if (!harm.Get<ScriptObject*>(u"m_Instigator") || harm.Get<uint8_t>(u"m_AttackType") == 0)
                return;
            constexpr const char16_t* kWeapons[] = { u"m_Blunt", u"m_Sharp", u"m_FireArm" };
            const uint8_t weapon = harm.Get<uint8_t>(u"m_WpnCharacter");
            if (weapon >= std::size(kWeapons))
                throw ScriptError("a weapon of a kind that there is not");
            const Members effects = Inside(m, *known, kWeapons[weapon]).Inside(heavy ? u"m_2Heavy" : u"m_1Normal");
            const Vector place = harm.Get<Vector>(u"m_Location");
            if (!harm.Get<bool>(u"m_WithoutImpactSound"))
                PlayFor(m, state, person, m.Use(effects.Get<ScriptObject*>(u"m_Sound")), place, false, false);
            if (ScriptObject* const system = m.Use(effects.Get<ScriptObject*>(u"m_Particle")); system && !harm.Get<bool>(u"m_WithoutParticleEffect"))
                if (ScriptObject* const pool = As(m, m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"MyEmitterPool")), u"SHGame.SHEmitterPool")) // 82B0C3B8
                    SpawnEffectOnMesh(m, state, *pool, system, place, ToRotator(harm.Get<Vector>(u"m_Normal")), &mesh, harm.Get<ScriptName>(u"m_BoneName"), false);
        }

        // 82B06F10: a blow that somebody blocks sounds like what they hold
        void ShowBlocked(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& harm)
        {
            ScriptObject* surface = nullptr;
            if (ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, person, u"m_InventoryController")))
                if (const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints"); points.count > 0)
                    if (ScriptObject* const weapon = m.Use(InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Weapon")))
                        if (ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *weapon, u"m_Mesh")))
                        {
                            ScriptObject& bodies = The(m.Use(Field<ScriptObject*>(m, *mesh, u"PhysicsAsset")), "a weapon without a body");
                            const ScriptArray& all = Field<ScriptArray>(m, bodies, u"BodySetup");
                            surface = SurfaceOf(m, state, m.Use(Field<ScriptObject*>(m, The(all.count > 0 ? m.Use(At(all, 0)) : nullptr, "a weapon without a body"), u"PhysMaterial")));
                        }
            if (!surface && state.surfaces)
                for (const char16_t* usual : { u"m_BodyMaterial", u"m_DefMaterialStandard" })
                    if (!surface)
                        surface = m.Use(Field<ScriptObject*>(m, *m.Use(state.surfaces), usual));
            ScriptObject* const known = surface ? KnownAbout(m, state, surface, 0) : nullptr;
            ScriptObject* const world = WorldInfo(state);
            if (!known || !world)
                return;
            const uint8_t matter = harm.Get<uint8_t>(u"m_WpnMaterial");
            ScriptObject* sound = Inside(m, *known, u"m_Melee").Get<ScriptObject*>(u"m_Sound");
            const ScriptArray& special = Field<ScriptArray>(m, *known, u"m_MeleeSpec");
            for (int32_t i = 0; i < special.count; i++)
                if (const Members one = InList(m, *known, u"m_MeleeSpec", special, i); one.Get<uint8_t>(u"m_ID") == matter)
                {
                    sound = one.Get<ScriptObject*>(u"m_Sound");
                    break;
                }
            PlayFor(m, state, *world, m.Use(sound), Field<Vector>(m, person, u"Location"), false, false);
        }

        // 82C1F710, 82C1F808: the level hears of somebody's death, the last of its steps first
        void TellLevelOfDeath(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* by)
        {
            ScriptObject* const graph = state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0];
            for (const char16_t* kind : { u"SHGame.SeqEvent_PawnDead", u"SHGame.SeqEvent_PawnsDead" })
            {
                const std::vector<ScriptObject*> events = AllInside(m, graph, kind);
                for (size_t i = events.size(); i-- > 0;)
                    RaiseEvent(m, state, *events[i], &person, by, 0);
            }
        }

        void Rumble(ScriptMachine& m, ScriptObject& mind, ScriptObject* how) // 82B0DC40
        {
            m.Tell(mind, u"ClientPlayForceFeedbackWaveform", how, static_cast<ScriptObject*>(nullptr));
        }

        // How hard the player's gamepad shakes lies between two ways to, by how much of the most that can be lost is
        void RumbleBetween(ScriptMachine& m, ScriptObject& mind, ScriptObject& type, bool blocked, int32_t damage, int32_t most)
        {
            const auto sample = [&](const char16_t* name) {
                ScriptObject& wave = The(m.Use(Field<ScriptObject*>(m, type, name)), "a kind of damage that does not shake");
                const ScriptArray& all = Field<ScriptArray>(m, wave, u"Samples");
                if (all.count < 1)
                    throw ScriptError("a way to shake without anything in it");
                return InList(m, wave, u"Samples", all, 0);
            };
            const Members least = sample(blocked ? u"BlockedFFWaveform" : u"DamagedFFWaveform"), full = sample(blocked ? u"BlockedFFWaveform2" : u"DamagedFFWaveform2");
            const Members out = sample(u"InterpFFWaveform");
            const float part = float(damage) / float(most), share = part - 1.0f >= 0.0f ? 1.0f : part;
            for (const char16_t* side : { u"LeftAmplitude", u"RightAmplitude" })
            {
                const int32_t from = least.Get<uint8_t>(side), to = full.Get<uint8_t>(side);
                out.Get<uint8_t>(side) = uint8_t(int64_t(MulAdd(float(to - from), share, float(from))));
            }
            const float from = least.Get<float>(u"Duration");
            out.Get<float>(u"Duration") = MulAdd(full.Get<float>(u"Duration") - from, share, from);
            for (const char16_t* side : { u"LeftFunction", u"RightFunction" })
                out.Get<uint8_t>(side) = least.Get<uint8_t>(side);
            Rumble(m, mind, m.Use(Field<ScriptObject*>(m, type, u"InterpFFWaveform")));
        }

        void Die(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& harm, int32_t before, ScriptObject* attacker, bool by_player, ScriptObject* mind, ScriptObject* type)
        {
            constexpr uint8_t kUsual = 1, kFirearm = 2;
            ScriptObject* const by = m.Use(harm.Get<ScriptObject*>(u"m_Instigator"));
            if (before > 0)
            {
                TellLevelOfDeath(m, state, person, by);
                if (by_player && Field<uint8_t>(m, person, u"m_SuperType") != kUsual)
                    CountPerson(m, state, person, u"boss.killed.*", 1, 1);
                else if (by_player && !HasPawnState(m, person, kLies) && !Field<bool>(m, person, u"m_CountKillInKnockDown"))
                {
                    CountPerson(m, state, person, u"enemy.instantlykilled.*", 1, 1);
                    Field<bool>(m, person, u"m_CountIntoStatistics") = false;
                }
                else if (by_player)
                {
                    CountPerson(m, state, person, harm.Get<uint8_t>(u"m_WpnCharacter") == kFirearm ? u"enemy.killed.firearm.*" : u"enemy.killed.melee.*", 1, 1);
                    if (HasPawnState(m, person, kLies))
                        CountPerson(m, state, person, u"enemy.incapacitatednotkilled.*", -1, -1);
                }
            }
            ScriptObject* const player = mind ? As(m, mind, u"SHGame.SHPlayerController") : nullptr;
            if (player)
                Field<bool>(m, *player, u"bRestoreStateAfterRespawn") = true;
            m.GotoState(person, m.NameFrom(u"Dying"), false, false);
            Field<bool>(m, person, u"bTearOff") = true, Field<bool>(m, person, u"bReplicateMovement") = false;
            const Vector push = Field<Vector>(m, person, u"TearOffMomentum") = harm.Get<Vector>(u"m_Momentum");
            Vector& speed = Field<Vector>(m, person, u"Velocity");
            speed = { push.x + speed.x, push.y + speed.y, push.z + speed.z };
            m.Tell(person, u"CallDied", attacker ? Field<ScriptObject*>(m, *attacker, u"Controller") : nullptr, static_cast<ScriptObject*>(nullptr), harm.Get<Vector>(u"m_Location"));
            if (mind && type)
                Rumble(m, *mind, m.Use(Field<ScriptObject*>(m, *type, u"KilledFFWaveform")));
            if (!player || state.death_is_shown)
                return;
            ShowDeathScreen(m, state, attacker);
            state.death_is_shown = state.healed = true;
            constexpr int32_t kGoesOn = 2, kOver = 4;
            for (const char16_t* const kind : { u"SHGame.PawnActionUIOpenDiary", u"SHGame.PawnActionUIOpenInventory" }) // 82C1F900, 82C1F9A0
            {
                const ScriptArray& doing = Field<ScriptArray>(m, person, u"m_ActiveActions");
                for (int32_t i = 0; i < doing.count; i++)
                    if (ScriptObject* const one = As(m, m.Use(At(doing, i)), kind); one && Field<int32_t>(m, *one, u"m_Status") == kGoesOn)
                    {
                        Field<int32_t>(m, *one, u"m_Status") = kOver;
                        break;
                    }
            }
        }

        void Wound(ScriptMachine& m, EngineState& state, ScriptObject& person, const Members& harm) // it is seen where they are hurt
        {
            ScriptObject& wounds = The(m.Use(Field<ScriptObject*>(m, person, u"m_HitEffect")), "somebody without wounds is hurt");
            ScriptObject& mesh = The(m.Use(Field<ScriptObject*>(m, person, u"Mesh")), "somebody without a mesh is hurt");
            const Matrix back = Field<Matrix>(m, mesh, u"LocalToWorld").Inverse(); // 82C2F788
            const Vector at = harm.Get<Vector>(u"m_Location");
            const auto along = [&](size_t i) { return MulAdd(back.m[2][i], at.z, MulAdd(back.m[0][i], at.x, back.m[1][i] * at.y)) + back.m[3][i]; };
            const float x = MulAdd(back.m[0][0], at.x, MulAdd(back.m[1][0], at.y, back.m[2][0] * at.z)) + back.m[3][0];
            HitWounds(m, state, wounds, { x, along(1), along(2) }, 1.0f);
            TickWounds(m, state, wounds);
        }

        // Function 1492, 82C1B5D8: the first part of a body above the bone that was hit breaks off, once
        void BreakOff(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptName hit)
        {
            ScriptArray& parts = Field<ScriptArray>(m, person, u"m_DestructibleBodyParts");
            ScriptObject* const mesh = parts.count > 0 ? As(m, m.Use(Field<ScriptObject*>(m, person, u"Mesh")), u"OurGameAnim.AnimSkelMeshComponent") : nullptr; // 82AF78D0
            ScriptObject* const look = mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")) : nullptr;
            if (!look)
                return;
            const Skeleton& skeleton = SkeletonOf(state, look);
            const auto place = [&](ScriptName name) { return int32_t(std::ranges::find(skeleton.bones, name) - skeleton.bones.begin()); };
            const int32_t count = int32_t(skeleton.bones.size()), at = place(hit);
            if (at == count)
                return;
            int32_t which = 0, bone = -1;
            for (; which < parts.count; which++)
            {
                const ScriptName name = InList(m, person, u"m_DestructibleBodyParts", parts, which).Get<ScriptName>(u"m_Bone");
                bone = name == ScriptName{} ? count : place(name);
                if (bone == count)
                    continue;
                int32_t above = at;
                while (above != 0 && above != bone)
                    above = skeleton.parents.at(size_t(above));
                if (above == bone)
                    break;
            }
            if (which == parts.count)
                return;
            const Members part = InList(m, person, u"m_DestructibleBodyParts", parts, which);
            const ScriptName socket = part.Get<ScriptName>(u"m_ParticleSocket");
            if (ScriptObject* const sparks = m.Use(part.Get<ScriptObject*>(u"m_ParticleTemplate")))
            {
                constexpr uint8_t kAfterUpdate = 3; // of Object.ETickingGroup
                ScriptObject& effect = The(m.MakeObject(m.Program().Find(u"Engine.ParticleSystemComponent"), &person, {}, nullptr), "no particles for what breaks off");
                Field<uint8_t>(m, effect, u"TickGroup") = kAfterUpdate;
                SetEffectTemplate(m, state, effect, sparks);
                HangOnSocket(m, state, *mesh, effect, socket);
                Append(m, person, u"m_ActiveComponents", &effect);
            }
            if (ScriptObject* const cue = m.Use(part.Get<ScriptObject*>(u"m_Sound")))
                if (ScriptObject* const sound = MakeSound(m, state, cue, &person, false, false))
                {
                    for (const char16_t* const how : { u"bUseOwnerLocation", u"bStopWhenOwnerDestroyed", u"bAllowSpatialization" })
                        Field<bool>(m, *sound, how) = true;
                    HangOnSocket(m, state, *mesh, *sound, socket);
                    StartSound(m, state, *sound);
                    Append(m, person, u"m_ActiveComponents", sound);
                }
            HideBone(m, state, *mesh, bone);
            UseOwnWeights(m, *mesh);
            const ScriptArray& own = Field<ScriptArray>(m, *mesh, u"InstanceVertexWeightBones");
            const auto* const first = reinterpret_cast<const std::array<ScriptName, 2>*>(own.data);
            std::vector<std::array<ScriptName, 2>> bones(first, first + own.count);
            const int32_t carrier = skeleton.parents.at(size_t(bone));
            bones.push_back({ skeleton.bones[size_t(bone)], carrier < 0 ? ScriptName{} : skeleton.bones.at(size_t(carrier)) });
            GiveOwnWeights(m, *mesh, bones);
            MarkComponent(m, state, *mesh, Change::Everything);
            RemoveFromArray(ElementOf(m, person, u"m_DestructibleBodyParts"), parts, which, 1);
        }

        void Suffer(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action) // 82C17278
        {
            const Members harm = Inside(m, action, u"m_PawnDamageInfo");
            if (harm.Get<int32_t>(u"m_Damage") > 0)
                Wound(m, state, person, harm);
            ScriptObject* const attacker = As(m, m.Use(harm.Get<ScriptObject*>(u"m_Instigator")), u"SHGame.SHPawn");
            const bool by_player = attacker && PlayerOf(m, *attacker);
            if (by_player && MayBecomeEnemyOf(m, state, person, *attacker)) // function 1412
            {
                ScriptObject& request = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlSetEnemy"); // 82C076B8
                Field<ScriptObject*>(m, request, u"m_Enemy") = AgentOf(m, state, attacker), Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
                GiveOrder(m, person, request);
            }
            if (attacker)
                if (ScriptObject* const mind = ControllerOf(m, person, u"OurGameAI.AIControllerBase"))
                    m.Event(*mind, u"SeePlayer", attacker);

            int32_t& health = Field<int32_t>(m, person, u"Health");
            const int32_t before = health, damage = harm.Get<int32_t>(u"m_Damage");
            if (Field<bool>(m, action, u"bKill"))
                health = 0;
            else if (float(damage) > 0.0f)
                health = std::max(health - WholeNumber(float(std::floor(double(float(damage) + 0.5f)))), 1);
            const bool blocked = harm.Get<bool>(u"m_Blocked");
            if (attacker && blocked)
                ShowBlocked(m, state, person, harm);
            else
                ShowHarm(m, state, person, action, harm);
            BreakOff(m, state, person, harm.Get<ScriptName>(u"m_BoneName"));
            ScriptObject* const mind = ControllerOf(m, person, u"Engine.PlayerController");
            ScriptObject* const kind = m.Use(harm.Get<ScriptObject*>(u"m_DamageType"));
            ScriptObject* const type = kind ? As(m, m.DefaultObject(kind), u"SHGame.SHDamageType") : nullptr;
            const bool stays_down = Field<bool>(m, action, u"bPermanentKnockDown");
            if ((health <= 0 || stays_down) && state.saves)
                RemoveFromSaves(m, *m.Use(state.saves), &person, Persons::ClassObject(m, m.Program().Find(u"SHGame.SHPawnSaveData")));
            if (health <= 0)
                return Die(m, state, person, harm, before, attacker, by_player, mind, type);
            if (stays_down && !HasPawnState(m, person, kStaysDown))
            {
                TellLevelOfDeath(m, state, person, m.Use(harm.Get<ScriptObject*>(u"m_Instigator")));
                SetPawnState(m, person, kStaysDown, true, nullptr);
            }
            if (mind && type)
                RumbleBetween(m, *mind, *type, blocked, damage, Field<int32_t>(m, person, u"MaxDamage"));
        }

        // ---- An action is done ----

        void UseThing(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action) // 82AF77E0
        {
            const ScriptName id = Field<ScriptName>(m, action, u"m_ID");
            const bool takes = id == m.NameFrom(u"Equip");
            if (!takes && id != m.NameFrom(u"Unequip"))
                return;
            const ScriptArray& places = Field<ScriptArray>(m, action, u"m_Indices");
            if (places.count < 1)
                throw ScriptError("something from the bag, but not what");
            const int32_t place = reinterpret_cast<const int32_t*>(places.data)[0];
            ScriptObject& request = InputRequest(m, state, takes ? u"Equip" : u"ThrowOrDrop");
            if (takes)
            {
                ScriptObject& bag = The(m.Use(Field<ScriptObject*>(m, person, u"m_InventoryManager")), "somebody without a bag");
                const ScriptArray& slots = Field<ScriptArray>(m, bag, u"m_Slots");
                ScriptObject& item = The(place >= 0 && place < slots.count ? m.Use(InList(m, bag, u"m_Slots", slots, place).Get<ScriptObject*>(u"m_Item")) : nullptr, "nothing is there in the bag");
                Field<std::u16string>(m, request, u"m_Detail") = Inside(m, The(m.Use(Field<ScriptObject*>(m, item, u"m_Definition")), "a thing of no kind"), u"m_Data").Get<std::u16string>(u"m_ID");
                Field<ScriptObject*>(m, request, u"m_ContextDependentVariable") = &item;
            }
            GiveOrder(m, person, request);
            Field<int32_t>(m, action, u"m_ResultIndex") = place;
            CourseOf(m, action) = kSucceeded;
        }

        ScriptObject* CameraOf(ScriptMachine& m, ScriptObject& person)
        {
            ScriptObject* const player = PlayerOf(m, person);
            return player ? As(m, m.Use(Field<ScriptObject*>(m, *player, u"PlayerCamera")), u"SHGame.SHPlayerCamera") : nullptr;
        }

        void Do(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action) // 82C17080, without its end
        {
            const auto is = [&](const char16_t* cls) { return Is(m, action, (std::u16string(u"SHGame.PawnAction") + cls).c_str()); };
            const auto done = [&] { CourseOf(m, action) = kSucceeded; };
            const auto set = [&](uint32_t which, ScriptObject* what = nullptr) { SetPawnState(m, person, which, true, what); };
            if (is(u"Use") || is(u"Lock") || is(u"Unlock"))
                return done();
            if (is(u"Blocked"))
            {
                ScriptObject& request = MemoryRequest(m, state, m.NameFrom(u"AttackBlocked"), AgentOf(m, state, &person));
                GiveOrder(m, person, request);
                if (!IsPlayed(m, person))
                    Field<float>(m, person, u"m_BlockedSlowdownTimer") = Field<float>(m, person, u"m_BlockedSlowdownTime");
                return;
            }
            if (is(u"Attack"))
            {
                Field<ScriptObject*>(m, person, u"m_BatTarget") = As(m, m.Use(Field<ScriptObject*>(m, action, u"m_Target")), u"SHGame.SHPawn");
                return;
            }
            if (is(u"Examine"))
                return void(Speak(m, state, person, Field<std::u16string>(m, action, u"m_SpeechID"), Field<bool>(m, action, u"m_SpeechIsGeneric"), &action));
            if (is(u"Gesture") || is(u"Speech"))
            {
                const bool gesture = is(u"Gesture");
                if (!gesture && Field<uint8_t>(m, action, u"m_Operation") != 0)
                    return void(StopSpeaking(m, state, person));
                const ScriptName line = Field<ScriptName>(m, action, u"m_ID");
                return void(Speak(m, state, person, line == ScriptName{} ? u"None" : m.World().Names().Text(line), Field<bool>(m, action, u"m_IsGeneric"), gesture ? nullptr : &action));
            }
            if (is(u"Damage"))
                return Suffer(m, state, person, action);
            if (is(u"Heal"))
            {
                int32_t& health = Field<int32_t>(m, person, u"Health");
                const int32_t more = Field<int32_t>(m, The(m.Use(Field<ScriptObject*>(m, action, u"m_Medikit")), "a medikit of no kind"), u"m_ModHealth");
                health = std::min(health + more, Field<int32_t>(m, person, u"HealthMax"));
                return done();
            }
            if (is(u"Inventory"))
                return UseThing(m, state, person, action);
            if (is(u"ActionPointUse"))
                return set(kUsesPoint), set(kAtPoint, TargetOf(m, action));
            if (is(u"Hit"))
                return done();
            if (is(u"StartCloseCombat"))
                return set(kFights), set(kWrestles, m.Use(Field<ScriptObject*>(m, action, u"m_Enemy"))), SetPawnState(m, person, kBlocks, false, nullptr);
            if (is(u"SetCamera"))
            {
                if (ScriptObject* const camera = CameraOf(m, person); camera && !Field<bool>(m, *camera, u"bCameraStateFrozen")) // function 944, 82B455A0
                    SetMode(m, state, *camera, m.Use(Field<ScriptObject*>(m, action, u"m_Mode")), 0.0f);
                return done();
            }
            if (is(u"SetCameraZoom"))
            {
                if (ScriptObject* const camera = CameraOf(m, person))
                    ZoomCamera(m, state, *camera, Field<bool>(m, action, u"m_Zoom"), Field<float>(m, action, u"m_BlendTime"));
                return done();
            }
            if (is(u"SetCameraTarget"))
            {
                if (ScriptObject* const camera = CameraOf(m, person))
                    Field<ScriptObject*>(m, *camera, u"CameraTarget") = Field<ScriptObject*>(m, action, u"m_Target");
                return done();
            }
            if (is(u"ExternalControlStart"))
                return set(kLed);
            if (is(u"SpawnBats"))
            {
                Field<ScriptObject*>(m, person, u"m_BatTarget") = As(m, m.Use(Field<ScriptObject*>(m, action, u"m_Target")), u"SHGame.SHPawn");
                if (Field<ScriptObject*>(m, person, u"m_BatArchetype") && Field<ScriptObject*>(m, person, u"m_BatMaterial")) // 82C1BA88
                    throw NotWritten("bats");
                return done();
            }
            if (is(u"SocketData"))
            {
                const ScriptName which = Field<ScriptName>(m, action, u"m_SocketID");
                ScriptObject& effects = The(m.Use(Field<ScriptObject*>(m, person, u"SocketDataInstances")), "somebody without effects");
                if (Field<uint8_t>(m, action, u"m_Operation") == 0)
                    StartSocketEffects(m, state, effects, which);
                else
                    StopSocketEffects(m, state, effects, which, false);
                return done();
            }
            if (is(u"SetGameSpeed"))
            {
                ScriptObject& world = The(m.Use(Field<ScriptObject*>(m, person, u"WorldInfo")), "somebody outside the world");
                if (ScriptObject* const info = WorldInfo(state))
                    if (ScriptObject* const game = As(m, m.Use(Field<ScriptObject*>(m, *info, u"Game")), u"SHGame.SHGameInfo"))
                        Field<float>(m, *game, u"GameSpeed") = Field<float>(m, action, u"m_GameSpeed");
                Field<float>(m, world, u"TimeDilation") = Field<float>(m, action, u"m_TimeDilatation");
                return done();
            }
            if (is(u"StandUp"))
            {
                const ScriptArray& all = Field<ScriptArray>(m, person, u"m_ActiveActions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* const blow = As(m, m.Use(At(all, i)), u"SHGame.PawnActionAttack"))
                        CourseOf(m, *blow) = kDidNotSucceed;
                return;
            }
            if (is(u"UIOpenDiary") || is(u"UIOpenInventory")) // function 1496, 82C181B8
            {
                const bool diary = is(u"UIOpenDiary");
                ScriptObject* const from = diary ? ShelfOf(m, state) : BagScreen(m, state);
                if (!from || !(diary ? AskForBook(m, state, *from, FindBook(m, *from, m.NameFrom(u"Diary")), Field<ScriptName>(m, action, u"m_Content")) : OpenBag(m, state, *from)))
                    CourseOf(m, action) = kDidNotSucceed;
                else
                    Field<ScriptDelegate>(m, *from, u"__NotifyClosed__Delegate") = { &person, m.NameFrom(u"OnUIClosed") }, CourseOf(m, action) = kActive;
            }
        }

        void DoAsPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action) // 82C17080
        {
            Do(m, state, person, action);
            constexpr uint8_t kAtOnce = 15; // of the kinds of use
            if (Is(m, action, u"SHGame.PawnActionInteraction") && KindOfUse(m, action) == kAtOnce)
                CourseOf(m, action) = kSucceeded;
            if (Is(m, action, u"SHGame.PawnActionAttackName") && Field<bool>(m, action, u"m_CountAsBlock"))
                SetPawnState(m, person, kBlocks, true, nullptr);
        }

        // Function 1388
        void DoAction(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, action, (std::u16string(u"SHGame.PawnAction") + cls).c_str()); };
            if (Is(m, person, u"SHGame.SHPawnScreamerBase")) // 82C27D70
            {
                ScriptObject*& scream = Field<ScriptObject*>(m, person, u"m_ScreamAction");
                if (is(u"AttackSpecial"))
                    scream = &action;
                else if (scream && is(u"Damage"))
                    m.Event(person, u"ScreamEnd"), StopSpeaking(m, state, person);
            }
            if (Is(m, person, u"SHGame.SHPawnShadowBase") && is(u"Damage") && !Field<bool>(m, action, u"bKill")) // 82C288A0
                if (ScriptObject* const heart = Field<ScriptObject*>(m, person, u"m_PawnHeart"); heart && heart != &person)
                {
                    HurtHeart(m, state, person, *heart, Inside(m, action, u"m_PawnDamageInfo"));
                    Inside(m, action, u"m_PawnDamageInfo").Get<int32_t>(u"m_Damage") = 0;
                }
            if (Is(m, person, u"SHGame.SHPawnBoss_WheelmanBigBase") && WheelmanDoes(m, state, person, action))
                return;
            DoAsPerson(m, state, person, action);
            if (!Is(m, person, u"SHGame.SHPlayerPawn"))
                return;
            if (is(u"SwapModelNotify")) // 82C24F68
                RenewWounds(m, state, The(m.Use(Field<ScriptObject*>(m, person, u"m_HitEffect")), "a player without wounds"));
            if (Is(m, person, u"SHGame.SHPawnFlirtBase") && is(u"ActionPointUse")) // 82C268A8
                CourseOf(m, action) = kSucceeded;
            if (!Is(m, person, u"SHGame.SHPawnCharlesBase")) // 82C24938
                return;
            const auto heart = [&]() -> ScriptObject& { return The(m.Use(Field<ScriptObject*>(m, person, u"HeartBeatEffect")), "a player without a heart"); };
            if (is(u"Damage"))
                TellHeart(m, heart(), Inside(m, action, u"m_PawnDamageInfo").Get<int32_t>(u"m_Damage"), Field<int32_t>(m, person, u"Health"));
            else if (is(u"Heal"))
                Field<int32_t>(m, heart(), u"PawnHealth") = Field<int32_t>(m, person, u"Health"); // function 284
            else if (is(u"GadgetUse"))
            {
                CourseOf(m, action) = kSucceeded;
                if (ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, person, u"m_InventoryController")))
                    if (const ScriptArray& points = Field<ScriptArray>(m, *hands, u"m_AttachPoints"); points.count > 0)
                        if (ScriptObject* const item = As(m, m.Use(InList(m, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item")), u"SHGame.SHInventory_Gadget"))
                            UseGadget(m, state, *item);
            }
            else if (is(u"TrajectoryEnter"))
            {
                if (ScriptObject* const point = As(m, TargetOf(m, action), u"SHGame.ActionPoint2_Trajectory"); point && !Inside(m, *point, u"m_Effects").Get<bool>(u"m_HeartBeat"))
                    Field<bool>(m, heart(), u"bDisabled") = true;
            }
            else if (is(u"TrajectoryLeave"))
                Field<bool>(m, heart(), u"bDisabled") = false;
            else if (is(u"AutohealSetting"))
            {
                const Members from = Inside(m, action, u"m_AutoHealDef"), to = Inside(m, person, u"AutoHealDef");
                CopyValues(to.Type(), to.Data(), from.Data());
                CourseOf(m, action) = kSucceeded;
            }
        }

        // Function 1384, 82C16F00
        void BeforeAction(ScriptMachine& m, ScriptObject& person, ScriptObject& action)
        {
            if (Is(m, action, u"SHGame.PawnActionDamage"))
            {
                const Members harm = Inside(m, action, u"m_PawnDamageInfo");
                bool& kills = Field<bool>(m, action, u"bKill");
                if (HasPawnState(m, person, kUnhurt))
                    harm.Get<int32_t>(u"m_Damage") = 0, kills = false;
                if (kills && IsPlayed(m, person))
                    harm.Get<bool>(u"m_WithoutInjurySound") = true;
            }
            else if (Is(m, action, u"SHGame.PawnActionActionPointUse"))
                if (ScriptObject* const point = As(m, TargetOf(m, action), u"SHGame.ActionPoint2"))
                {
                    const ObjectVariable& element = ElementOf(m, person, u"m_AnimLinkActors");
                    ScriptArray& all = Field<ScriptArray>(m, person, u"m_AnimLinkActors");
                    const ScriptArray& more = Field<ScriptArray>(m, *point, u"m_AnimLinkActors");
                    for (int32_t i = 0; i < more.count; i++)
                    {
                        InsertInArray(element, all, all.count, 1);
                        CopyValue(element, all.data + size_t(all.count - 1) * element.element_size, more.data + size_t(i) * element.element_size);
                    }
                }
        }

        // ---- An action is over ----

        void EndWell(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action) // 82C15040
        {
            const auto is = [&](const char16_t* cls) { return Is(m, action, (std::u16string(u"SHGame.PawnAction") + cls).c_str()); };
            const auto on = [&](uint32_t which, ScriptObject* what = nullptr) { SetPawnState(m, person, which, true, what); };
            const auto off = [&](std::initializer_list<uint32_t> all) {
                for (const uint32_t which : all)
                    SetPawnState(m, person, which, false, nullptr);
            };
            const auto fought = [&] { Field<float>(m, person, u"m_LastCombatActionTimeStamp") = Now(m, state); };
            const auto mind = [&] { return ControllerOf(m, person, u"Engine.PlayerController"); };
            if (is(u"AttackStandard"))
            {
                if (Field<uint8_t>(m, action, u"m_Type") != 0)
                    fought();
            }
            else if (is(u"Attack"))
                fought();
            else if (is(u"StopActionPointUse"))
                off({ kAtPoint, kUsesPoint });
            else if (is(u"SetLocomotionStyle"))
            {
                off({ kFights, kBlocks, kScared, kScaredLow, kStrafes });
                const ScriptObject* const style = Field<ScriptObject*>(m, action, u"Style");
                const auto called = [&](const char16_t* cls) { return style && style->stored == m.Program().Find(std::u16string(u"SHGame.LocomotionStyle") + cls); };
                if (called(u"Combat"))
                    on(kFights), fought();
                else if (called(u"Strafe"))
                    on(kStrafes), fought();
                else if (called(u"ScaredNormal"))
                    on(kScared);
                else if (called(u"ScaredDown"))
                    on(kScaredLow);
                else if (called(u"Block"))
                    on(kBlocks), fought();
            }
            else if (is(u"Open"))
            {
                if (HasPawnState(m, person, kAtDoor))
                    off({ kAtDoor });
                else
                    on(kAtDoor, Field<ScriptObject*>(m, action, u"m_Desc") ? As(m, TargetOf(m, action), u"SHGame.Door") : nullptr);
            }
            else if (is(u"Close"))
                off({ kAtDoor });
            else if (is(u"PushStart"))
                on(kPushes, As(m, TargetOf(m, action), u"SHGame.PushableObject"));
            else if (is(u"PushStop"))
                off({ kPushes });
            else if (is(u"StartStun"))
            {
                on(kStunned), off({ kBlocks });
                if (ScriptObject* const player = mind())
                    Rumble(m, *player, m.Use(Field<ScriptObject*>(m, person, u"StunnedFFWaveform")));
            }
            else if (is(u"StopStun"))
            {
                off({ kStunned });
                if (ScriptObject* const player = mind()) // 82ADEA28
                    m.Tell(*player, u"ClientStopForceFeedbackWaveform", m.Use(Field<ScriptObject*>(m, person, u"StunnedFFWaveform")));
            }
            else if (is(u"StartCloseCombat"))
                on(kFights), on(kWrestles, m.Use(Field<ScriptObject*>(m, action, u"m_Enemy"))), off({ kBlocks });
            else if (is(u"StopCloseCombat"))
                off({ kWrestles });
            else if (is(u"BlockStart"))
            {
                off({ kFights, kScared, kScaredLow }), on(kBlocks);
                Field<float>(m, person, u"m_LastBlockActionTimeStamp") = Now(m, state);
            }
            else if (is(u"BlockStop"))
                off({ kBlocks });
            else if (is(u"ActionPointUse"))
            {
                const uint8_t use = KindOfUse(m, action);
                if (use == 21 || use == 22)
                {
                    if (Field<ScriptName>(m, action, u"CustomIdle") == ScriptName{})
                        off({ kAtPoint, kUsesPoint });
                    else
                        on(kAtPoint, TargetOf(m, action)), on(kUsesPoint);
                }
                else if (!Field<bool>(m, action, u"bDoNotFinish"))
                {
                    ResizeArray(ElementOf(m, person, u"m_AnimLinkActors"), Field<ScriptArray>(m, person, u"m_AnimLinkActors"), 0);
                    off({ kAtPoint, kUsesPoint });
                }
            }
            else if (is(u"TrajectoryEnter") || is(u"HidespotEnter"))
                on(kAtPoint, TargetOf(m, action));
            else if (is(u"TrajectoryLeave") || is(u"HidespotLeave") || is(u"HidespotTakenOut"))
                off({ kAtPoint });
            else if (is(u"ExternalControlStop"))
                off({ kLed });
            else if (is(u"StandUp"))
                Field<int32_t>(m, person, u"Health") = WholeNumber(float(Field<int32_t>(m, person, u"HealthMax")) * Field<float>(m, action, u"m_HealthPercentage") * 0.01f);
        }

    }

    void ShowHurt(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action)
    {
        const Members harm = Inside(m, action, u"m_PawnDamageInfo");
        Wound(m, state, person, harm);
        ShowHarm(m, state, person, action, harm);
    }

    void EndAction(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& action)
    {
        constexpr uint8_t kAuthority = 3;
        const auto is = [&](const char16_t* cls) { return Is(m, action, (std::u16string(u"SHGame.PawnAction") + cls).c_str()); };
        const bool own = Field<uint8_t>(m, person, u"Role") == kAuthority;
        const auto failed = [&] { return CourseOf(m, action) == kDidNotSucceed; };
        if (own && !failed() && Is(m, person, u"SHGame.SHPlayerPawn") && (is(u"TrajectoryEnter") || is(u"TrajectoryLeave"))) // 82C24FF8
            SetReachState(m, state, The(m.Use(Field<ScriptObject*>(m, person, u"m_InteractionManager")), "a player who reaches nothing"), is(u"TrajectoryEnter") ? 2 : 0);
        if (Is(m, person, u"SHGame.SHPawnScreamerBase") && is(u"AttackSpecial")) // 82C27E20
        {
            Field<ScriptObject*>(m, person, u"m_ScreamAction") = nullptr;
            m.Event(person, u"ScreamEmitterEnd");
            StopSpeaking(m, state, person);
        }
        if (Is(m, person, u"SHGame.SHPawnShadowBase") && is(u"Attack")) // 82C28818, function 1520: it goes out of sight again
            Field<bool>(m, person, u"VisibilityState") = false;
        if (own && !failed() && Is(m, person, u"SHGame.SHPawnBogeymanBase") && Is(m, action, u"SHGame.BogeymanActionAttack") && Field<uint8_t>(m, action, u"m_AttackType") == 3) // 82C26808
            Field<int32_t>(m, person, u"Health") = Field<int32_t>(m, person, u"HealthMax");

        if (own)
        {
            ScriptArray& waiting = Field<ScriptArray>(m, person, u"m_WaitingActions");
            for (int32_t i = 0; i < waiting.count; i++)
            {
                ScriptObject& one = The(m.Use(At(waiting, i)), "nothing waits for the end of an action");
                if (Field<ScriptObject*>(m, one, u"m_First") != &action)
                    continue;
                ScriptObject* const next = m.Use(Field<ScriptObject*>(m, one, u"m_Second"));
                if (failed())
                    CourseOf(m, The(next, "nothing comes after an action")) = kDidNotSucceed;
                else
                    Append(m, person, u"m_NewActions", next); // function 1228
                RemoveFromArray(ElementOf(m, person, u"m_WaitingActions"), waiting, i, 1);
                break;
            }
            if (!failed())
                EndWell(m, state, person, action);
            else if (is(u"Inventory"))
            {
                if (Field<ScriptName>(m, action, u"m_ID") == m.NameFrom(u"Use"))
                    Speak(m, state, person, u"MurphySelf_164", false, nullptr);
            }
            else if (is(u"UIOpenDiary") || is(u"UIOpenInventory")) // 82C14E28
            {
                if (ScriptObject* const from = is(u"UIOpenDiary") ? ShelfOf(m, state) : BagScreen(m, state); from && is(u"UIOpenDiary"))
                    CloseOnShelf(m, state, *from, FindBook(m, *from, m.NameFrom(u"Diary")));
                else if (from)
                    CloseBag(m, state, *from);
            }
        }
        if (is(u"AttackName") && Field<bool>(m, action, u"m_CountAsBlock"))
            SetPawnState(m, person, kBlocks, false, nullptr);
        if (is(u"Attack")) // function 336: 82626A68, 82BAA518, 82BA9BF8
            Field<ScriptObject*>(m, action, u"m_Target") = nullptr;
        else if (is(u"Damage"))
            for (const char16_t* what : { u"m_Instigator", u"m_Component", u"m_Material", u"m_PhyMaterial" })
                Inside(m, action, u"m_PawnDamageInfo").Get<ScriptObject*>(what) = nullptr;
        else if (is(u"RideEnter"))
            ResizeArray(ElementOf(m, action, u"m_AnimSets"), Field<ScriptArray>(m, action, u"m_AnimSets"), 0);
    }

    namespace
    {
        // ---- What the player sees of it ----

        // Function 1548, 82C253D0
        void ShowActionInPictures(ScriptMachine& m, EngineState& state, ScriptObject& player, ScriptObject* action)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, *action, (std::u16string(u"SHGame.PawnAction") + cls).c_str()); };
            const auto show = [&](PlayerPicture which) { ShowPlayerPicture(m, state, PicturesOf(m, player), which); };
            if (!action)
                return ShowHealthOf(m, state, player);
            if (is(u"Damage"))
            {
                const Members harm = Inside(m, *action, u"m_PawnDamageInfo");
                const int32_t damage = harm.Get<int32_t>(u"m_Damage");
                if (!harm.Get<bool>(u"m_Blocked") && damage <= 0)
                    return;
                if (!harm.Get<bool>(u"m_WithoutHUDEffect"))
                {
                    const float part = float(damage) / float(Field<int32_t>(m, player, u"MaxDamage"));
                    show(PlayerPicture::Hit);
                    SetPictureStrength(m, PicturesOf(m, player), PlayerPicture::Hit, part - 1.0f >= 0.0f ? 1.0f : part);
                }
            }
            else if (is(u"StartStun"))
                show(PlayerPicture::Screamer);
            else if (is(u"TrajectoryEnter"))
            {
                const bool balances = Field<bool>(m, *action, u"m_ShouldBalance");
                if (ScriptObject* const point = As(m, TargetOf(m, *action), u"SHGame.ActionPoint2_Trajectory"))
                {
                    if (balances && Inside(m, *point, u"m_Effects").Get<uint8_t>(u"m_PostProcess") == 1)
                        show(PlayerPicture::Balance);
                }
                else
                {
                    if (balances && As(m, TargetOf(m, *action), u"SHGame.ActionPointMoveOnTrajectory"))
                        show(PlayerPicture::Balance);
                    return;
                }
            }
            else if (is(u"TrajectoryLeave"))
                EndPlayerPicture(m, state, PicturesOf(m, player), PlayerPicture::Balance);
            else if (is(u"JPTentacleHit"))
            {
                CourseOf(m, *action) = kSucceeded;
                if (Field<uint8_t>(m, *action, u"State") != 0)
                    show(PlayerPicture::Tentacle);
            }
            ShowHealthOf(m, state, player);
        }

        // Function 1552, 82C250E0. The effect of wrestling with a shadow (SHGame.SHPlayerShadeContestEffect) begins only here, so without it nothing of it goes on.
        void ShowActionInMaterials(ScriptMachine& m, ScriptObject& player, ScriptObject* action)
        {
            if (!action)
                return;
            if (Is(m, *action, u"SHGame.PawnActionStartCloseCombat"))
                if (ScriptObject* const enemy = m.Use(Field<ScriptObject*>(m, *action, u"m_Enemy")); enemy && Is(m, *enemy, u"SHGame.SHPawnShadeMassBase"))
                    throw NotWritten("how the player looks while wrestling with a shadow");
            bool& killed = Field<bool>(m, player, u"bKilledByShadeMass");
            if (!Is(m, *action, u"SHGame.PawnActionSpecialEffect") || killed)
                return;
            bool chased = false;
            float ratio = 0.0f;
            if (Field<ScriptName>(m, *action, u"m_ID") == m.NameFrom(u"ShadeClose"))
            {
                ratio = Field<float>(m, *action, u"m_FloatValue1");
                killed = Field<bool>(m, *action, u"m_BoolValue1");
                chased = !killed;
                CourseOf(m, *action) = kSucceeded;
            }
            Field<bool>(m, player, u"ChaseState") = chased;
            if (chased)
                Field<float>(m, player, u"ChaseDistanceRatio") = ratio; // function 1540, 82C24B38
        }
    }

    int32_t BlowsGoingOn(ScriptMachine& m, ScriptObject& person)
    {
        const ScriptArray& all = Field<ScriptArray>(m, person, u"m_ActiveActions");
        int32_t count = 0;
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const blow = As(m, m.Use(At(all, i)), u"SHGame.PawnActionAttackStandard"))
                count += Field<uint8_t>(m, *blow, u"m_Type") != 0 && CourseOf(m, *blow) == kActive;
        return count;
    }

    void ShowHealthOf(ScriptMachine& m, EngineState& state, ScriptObject& player)
    {
        const float health = float(Field<int32_t>(m, player, u"Health"));
        ScriptObject& pictures = PicturesOf(m, player);
        SetPictureStrength(m, pictures, PlayerPicture::Bleeding, 1.0f - health / float(Field<int32_t>(m, player, u"HealthMax"))); // 82C31848
        ShowDeath(m, state, pictures, health);
    }

    void ScreenWasClosed(ScriptMachine& m, ScriptObject& person, ScriptObject* what)
    {
        const char16_t* const kind = what && Is(m, *what, u"SHGame.DiaryBook") ? u"SHGame.PawnActionUIOpenDiary" : what && Is(m, *what, u"SHGame.SHInventoryUI") ? +u"SHGame.PawnActionUIOpenInventory" : nullptr;
        const ScriptArray& doing = Field<ScriptArray>(m, person, u"m_ActiveActions"); // 82C1F900, 82C1F9A0
        for (int32_t i = 0; kind && i < doing.count; i++)
            if (ScriptObject* const one = m.Use(At(doing, i)); one && Is(m, *one, kind) && CourseOf(m, *one) == kActive)
            {
                CourseOf(m, *one) = kSucceeded;
                return;
            }
    }

    void RegisterActions(ScriptMachine& machine, EngineState& state)
    {
        const auto action = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(u"OurGameFramework.ActorAction.") + name, [body](NativeCall& call) { body(call, CourseOf(call.machine, *call.self)); });
        };
        using C = NativeCall;
        action(u"IsDone", [](C& call, int32_t& now) { call.Return(now == kSucceeded || now == kDidNotSucceed); });      // 82595328, 82A612A8
        action(u"IsNotDone", [](C& call, int32_t& now) { call.Return(now != kSucceeded && now != kDidNotSucceed); });   // 8295BD08, 82A612C8
        action(u"IsInactive", [](C& call, int32_t& now) { call.Return(now == kInactive); });                            // 8295CA68, 82A61300
        action(u"IsWaiting", [](C& call, int32_t& now) { call.Return(now == kWaiting); });                              // 82B82DA0, 82A61310
        action(u"IsActive", [](C& call, int32_t& now) { call.Return(now == kActive); });                                // 82AB4490, 82A61328
        action(u"IsSuccess", [](C& call, int32_t& now) { call.Return(now == kSucceeded); });                            // 8252AA60, 82A61340
        action(u"IsFailed", [](C& call, int32_t& now) { call.Return(now == kDidNotSucceed); });                         // 82A35250, 82A61358
        action(u"Waiting", [](C&, int32_t& now) { now = kWaiting; });                                                   // 82A53448, 82A61370
        action(u"Activate", [](C&, int32_t& now) { now = kActive; });                                                   // 82A56AB8, 82A61380
        action(u"Success", [](C&, int32_t& now) { now = kSucceeded; });                                                 // 82A53468, 82A61390
        action(u"Fail", [](C&, int32_t& now) { now = kDidNotSucceed; });                                                // 82A56B68, 82A613A0

        const auto person = [&](std::initializer_list<const char16_t*> classes, const char16_t* name, void (*body)(ScriptMachine&, EngineState&, ScriptObject&, ScriptObject*)) {
            for (const char16_t* cls : classes)
                machine.Register(std::u16string(u"SHGame.") + cls + u"." + name, [&state, body](NativeCall& call) { body(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); });
        };
        using M = ScriptMachine;
        using S = EngineState;
        using O = ScriptObject;
        constexpr const char* kNone = "an action that is none";
        person({ u"SHPawn", u"SHPlayerPawn" }, u"PreDoAction", [](M& m, S&, O& self, O* what) { BeforeAction(m, self, The(what, kNone)); }); // 82B8AD70
        person({ u"SHPawn", u"SHPlayerPawn", u"SHPawnCharlesBase", u"SHPawnHomerBase", u"SHPawnNapierBase", u"SHPawnScreamerBase" }, u"DoAction",
            [](M& m, S& s, O& self, O* what) { DoAction(m, s, self, The(what, kNone)); }); // 82B8AE00
        person({ u"SHPawn" }, u"OnUIClosed", [](M& m, S&, O& self, O* what) { ScreenWasClosed(m, self, what); }); // 82B8ACE0
        person({ u"SHPawn" }, u"ActionHasEnded", [](M& m, S& s, O& self, O* what) { EndAction(m, s, self, The(what, kNone)); }); // 82B8A578
        person({ u"SHPlayerPawn" }, u"HandlePostProcessActions", ShowActionInPictures); // 82B893C0
        person({ u"SHPlayerPawn" }, u"HandleMaterialRelatedActions", [](M& m, S&, O& self, O* what) { ShowActionInMaterials(m, self, what); }); // 82B89450
        machine.Register(u"SHGame.SHInventoryController.OnInventoryUIClosed", [](NativeCall& call) { BagWasClosed(call.machine, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); }); // 82B856E8
        machine.Register(u"SHGame.SHInventoryController.ProcessAction", [&state](NativeCall& call) { DoWithHands(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); }); // 8256B610
    }
}
