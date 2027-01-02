#include "animation_notes.h"

#include "animation_stages.h"
#include "animation_trees.h"
#include "blows.h"
#include "blow_hits.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "foot_steps.h"
#include "gadgets.h"
#include "doors.h"
#include "hand_attacks.h"
#include "hands.h"
#include "offers.h"
#include "socket_effects.h"
#include "poses.h"
#include "sequences.h"
#include "shots.h"
#include "smashed_things.h"
#include "sounds.h"
#include "thinking.h"
#include "wheelman.h"
#include "world_checks.h"

#include <algorithm>
#include <string>

namespace Native
{
    using namespace Steps;
    namespace
    {
        using Persons::ActionOf;
        using Persons::StageOn;

        ScriptObject* MeshOf(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            if (!mesh)
                throw ScriptError("an animation of no mesh");
            return mesh;
        }
        ScriptObject* OwnerOf(ScriptMachine& m, ScriptObject& node) { return m.Use(Field<ScriptObject*>(m, *MeshOf(m, node), u"Owner")); }
        float WeightOf(ScriptMachine& m, ScriptObject& node) { return Field<float>(m, node, u"NodeTotalWeight"); }

        // 82A89D78: the state that the node's stage is in, or goes to
        void TellState(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            ScriptObject* const stage = StageOn(m, node);
            if (!stage)
                return;
            ScriptObject* now = Field<ScriptObject*>(m, *stage, u"m_TransitionState");
            if (!now)
                now = Field<ScriptObject*>(m, *stage, u"m_ActiveState");
            if (now)
                Persons::StateHearsNote(m, engine, *now, note, node);
        }

        // 82C69EE8: whether a node is part of what its stage shows last
        bool IsShown(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject* branch = FirstAbove(m, node);
            while (branch && !Is(m, *branch, u"OurGameAnim.AnimSubTreeNode"))
                branch = FirstAbove(m, *branch);
            ScriptObject* const stage = branch ? FirstAbove(m, *branch) : nullptr;
            if (!stage || !Is(m, *stage, u"OurGameAnim.AnimStageNode") || LastBranch(m, *stage) != branch)
                return false;
            const std::vector<ScriptObject*> below = Persons::NodesBelowChild(m, *branch, Field<int32_t>(m, *branch, u"ActiveChildIndex"), u"Engine.AnimNode");
            return std::ranges::count(below, &node) != 0;
        }

        // ---- SHGame.AnimNotifyToggleSkelControl, 82BB4FC8 ----

        void ToggleControl(ScriptMachine& m, ScriptObject& note, ScriptObject& node)
        {
            ScriptObject& mesh = *MeshOf(m, node);
            ScriptObject* const tree = As(m, Field<ScriptObject*>(m, mesh, u"Animations"), u"Engine.AnimTree");
            const uint8_t what = Field<uint8_t>(m, note, u"Operation"); // 0: on, 1: off
            if (!tree || what > 1)
                return;
            const bool on = what == 0, titled = Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent");
            const ScriptName name = Field<ScriptName>(m, note, u"SkelControlName");
            std::vector<ScriptObject*> meant;
            const ScriptArray& lists = Field<ScriptArray>(m, *tree, u"SkelControlLists");
            for (int32_t i = 0; i < lists.count; i++)
                for (ScriptObject* one = InList(m, *tree, u"SkelControlLists", lists, i).Get<ScriptObject*>(u"ControlHead"); one; one = Field<ScriptObject*>(m, *one, u"NextControl"))
                    if (Field<ScriptName>(m, *one, u"ControlName") == name)
                        meant.push_back(one);
            if (meant.empty() || (on && titled && Field<bool>(m, note, u"bEnableOnlyWhenAiming") && !Field<bool>(m, mesh, u"bIsAiming")))
                return;
            if (titled && name == m.NameFrom(u"LeftHandIK"))
                return SetLeftHand(m, mesh, on, false);
            for (ScriptObject* one : meant)
                SetControl(m, *one, on);
        }

        // ---- Notes for what is used ----

        void HearNoteOfUse(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node) // 82B11918
        {
            if (!engine.playing)
                return;
            ScriptObject* const who = OwnerOf(m, node);
            ScriptObject* const use = who ? UseOf(m, *who) : nullptr;
            if (!use)
                return;
            const ScriptName id = Field<ScriptName>(m, note, u"Id");
            Persons::HearsWhenUsed(m, engine, Field<ScriptObject*>(m, *use, u"m_Target"), id);
            Persons::HearsWhenUsed(m, engine, Field<ScriptObject*>(m, *use, u"m_Instigator"), id);
            // 82BFEA88: and the scripts of the level
            ScriptObject *const user = Field<ScriptObject*>(m, *use, u"m_Instigator"), *const target = Field<ScriptObject*>(m, *use, u"m_Target");
            for (ScriptObject* one : { user, target })
                if (one)
                    RaiseNote(m, engine, *one, u"SHGame.SeqEvent_InteractionAnimNotify", id, target, user, 0);
        }

        // ---- SHGame.SHAnimNotify_Pawn, 82C290C0 and 82C1B3F0 ----

        // The end of 82C1B3F0, and 82C32E10: SHGame.SHAnimNotify_SocketDataInstance
        void EffectsOfNote(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& who)
        {
            if (!Is(m, note, u"SHGame.SHAnimNotify_SocketDataInstance"))
                return;
            const uint8_t command = Field<uint8_t>(m, note, u"m_Command");
            if (command > 1)
                return;
            ScriptObject* const holder = m.Use(Field<ScriptObject*>(m, who, u"SocketDataInstances"));
            if (!holder)
                throw ScriptError("effects of an animation for somebody who has none");
            const ScriptName which = Field<ScriptName>(m, note, u"m_ID");
            if (command == 0)
                StartSocketEffects(m, engine, *holder, which);
            else
                StopSocketEffects(m, engine, *holder, which, false);
        }

        // 82C72C90: an animation in which somebody hurts themself, or whoever they hold on to or strike
        void HearNoteOfHarm(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            constexpr uint32_t kOnComponent = 0x20C00;
            constexpr int32_t kHolds = 3; // of m_PawnStateData
            constexpr float kAround = 20.0f;
            if (WeightOf(m, node) < 0.1f)
                return;
            ScriptObject* const person = As(m, OwnerOf(m, node), u"SHGame.SHPawn");
            if (!person)
                return m.Warn("nobody is hurt by an animation");
            ScriptObject* enemy = nullptr;
            float charge = 0.0f;
            if (ScriptObject* held = reinterpret_cast<ScriptObject* const*>(&Field<ScriptObject*>(m, *person, u"m_PawnStateData"))[kHolds])
                enemy = As(m, held, u"SHGame.SHPawn");
            if (!enemy)
            {
                ScriptObject* stage = &node; // 82C69E60
                while (stage && !Is(m, *stage, u"OurGameAnim.AnimStageNode"))
                    stage = FirstAbove(m, *stage);
                if (ScriptObject* attack = stage ? As(m, ActionOf(m, *stage), u"SHGame.PawnActionAttackStandard") : nullptr)
                    enemy = As(m, Field<ScriptObject*>(m, *attack, u"m_Target"), u"SHGame.SHPawn"), charge = Field<float>(m, *attack, u"m_PowerAttackCharge");
            }
            ScriptObject* const whom = Field<bool>(m, note, u"m_ForEnemy") ? enemy : person;
            if (!whom)
                return m.Warn("an animation hurts an enemy who is not there");
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *whom, u"Mesh"));
            if (!mesh)
                throw ScriptError("an animation hurts somebody without a body");
            Matrix at;
            if (!SocketOnMesh(m, engine, *mesh, m.World().Names().Text(Field<ScriptName>(m, note, u"m_Socket")).c_str(), at))
                return m.Warn("an animation hurts a place that the body does not have");
            const Vector place{ at.m[3][0], at.m[3][1], at.m[3][2] }, ahead = Persons::Ahead(at.ToRotator()), way{ ahead.x * kAround, ahead.y * kAround, ahead.z * kAround };
            LineHit hit;
            if (!ComponentLine(m, engine, *mesh, { place.x + way.x, place.y + way.y, place.z + way.z }, { place.x - way.x, place.y - way.y, place.z - way.z }, {}, kOnComponent, hit))
                return m.Warn("an animation hurts nothing");
            Persons::HurtPerson(m, engine, *whom, [&](const Members& news) {
                news.Get<ScriptObject*>(u"m_Instigator") = person;
                news.Get<uint8_t>(u"m_WpnCharacter") = Field<uint8_t>(m, note, u"m_WpnChar");
                ScriptObject* const weapon = m.Use(Field<ScriptObject*>(m, note, u"m_WpnDef"));
                news.Get<int32_t>(u"m_Damage") = weapon ? Inside(m, *weapon, u"m_XMelee").Inside(u"m_Attack").Get<int32_t>(u"m_HitDamage") : Field<int32_t>(m, note, u"m_DmgValue");
                news.Get<ScriptObject*>(u"m_DamageType") = Field<ScriptObject*>(m, note, u"m_DmgType"), news.Get<float>(u"m_PowerAttackCharge") = charge;
                news.Get<ScriptObject*>(u"m_Component") = hit.component, news.Get<Vector>(u"m_Location") = hit.location, news.Get<Vector>(u"m_Normal") = hit.normal;
                news.Get<ScriptName>(u"m_BoneName") = hit.bone, news.Get<ScriptObject*>(u"m_Material") = hit.material, news.Get<ScriptObject*>(u"m_PhyMaterial") = hit.phys_material;
                news.Get<bool>(u"m_WithoutImpactSound") = !Field<bool>(m, note, u"m_ImpactSfx");
            });
        }

        // 82BB48E0: a component is lit with somebody, or with the things that an actor lights; or no longer
        void LitWith(ScriptMachine& m, EngineState& engine, ScriptObject& actor, ScriptObject& part, bool on)
        {
            if (ScriptObject* light = Is(m, actor, u"SHGame.SHPawn") ? Field<ScriptObject*>(m, actor, u"LightEnvironment") : nullptr)
                return SetLightEnvironment(m, engine, part, on ? light : nullptr);
            const ScriptArray& all = Field<ScriptArray>(m, actor, u"Components");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* light = As(m, At(all, i), u"Engine.LightEnvironmentComponent"))
                {
                    RemoveQuickly(m, *light, u"AffectedComponents", part);
                    if (on)
                        Append(m, *light, u"AffectedComponents", &part);
                }
        }

        // 82BB49D8: the meshes of a thing at which somebody does something hang on a bone from now on, or go back to the thing
        void HearNoteOfLink(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            ScriptObject* const mesh = As(m, MeshOf(m, node), u"SHGame.SHAnimSkelMeshComponent");
            ScriptObject* const person = mesh ? As(m, OwnerOf(m, node), u"SHGame.SHPawn") : nullptr;
            if (!person)
                return;
            const ScriptName id = Field<ScriptName>(m, note, u"ActorNameId");
            ScriptObject* thing = nullptr;
            const ScriptArray& things = Field<ScriptArray>(m, *person, u"m_AnimLinkActors");
            for (int32_t i = 0; i < things.count; i++)
                if (const Members one = InList(m, *person, u"m_AnimLinkActors", things, i); one.Get<ScriptName>(u"m_ActorNameId") == id)
                {
                    thing = m.Use(one.Get<ScriptObject*>(u"m_Actor"));
                    break;
                }
            if (!thing)
                return;
            ScriptArray& hanging = Field<ScriptArray>(m, *mesh, u"ActionPointAttachments");
            const ObjectVariable& element = ElementOf(m, *mesh, u"ActionPointAttachments");
            if (!Field<bool>(m, note, u"bUnlink"))
            {
                const ScriptArray& parts = Field<ScriptArray>(m, *thing, u"Components");
                for (int32_t i = 0; i < parts.count; i++)
                    if (ScriptObject* part = As(m, At(parts, i), u"Engine.MeshComponent"))
                    {
                        LitWith(m, engine, *thing, *part, false);
                        HangOnBone(m, engine, *mesh, *part, Field<ScriptName>(m, note, u"BoneName"), Field<Vector>(m, note, u"RelativeLocation"), Field<Rotator>(m, note, u"RelativeRotation"), { 1.0f, 1.0f, 1.0f });
                        InsertInArray(element, hanging, hanging.count, 1);
                        const Members last = InList(m, *mesh, u"ActionPointAttachments", hanging, hanging.count - 1);
                        last.Get<ScriptObject*>(u"Component") = part, last.Get<ScriptName>(u"ActorNameId") = id;
                        LitWith(m, engine, *person, *part, true);
                    }
                return;
            }
            for (int32_t i = 0; i < hanging.count; i++)
            {
                const Members one = InList(m, *mesh, u"ActionPointAttachments", hanging, i);
                if (one.Get<ScriptName>(u"ActorNameId") != id)
                    continue;
                ScriptObject& part = *m.Use(one.Get<ScriptObject*>(u"Component"));
                LitWith(m, engine, *person, part, false);
                if (Field<bool>(m, note, u"bKeepTransformationOnUnlink"))
                {
                    const Matrix in = Field<Matrix>(m, part, u"LocalToWorld") * ActorToWorld(m, *thing).Inverse();
                    Field<Vector>(m, part, u"Translation") = { in.m[3][0], in.m[3][1], in.m[3][2] }, Field<Rotator>(m, part, u"Rotation") = in.ToRotator();
                }
                AttachToActor(m, engine, *thing, &part);
                LitWith(m, engine, *thing, part, true);
                RemoveFromArray(element, hanging, i, 1);
                i = 0; // the original goes on with the second one
            }
        }

        // 82C29488: everything that hangs on the hand of the big Wheelman is switched, from the last one to the first
        void SwitchAllOf(ScriptMachine& m, EngineState& engine, ScriptObject& boss, const char16_t* list, bool on)
        {
            const ScriptName handler = m.NameFrom(u"OnToggle");
            for (int32_t i = Field<ScriptArray>(m, boss, list).count; i-- > 0;)
            {
                ScriptObject* thing = m.Use(At(Field<ScriptArray>(m, boss, list), i));
                if (!thing)
                    continue;
                if (!m.FindFunction(*thing, handler))
                {
                    ScriptObject* other = nullptr;
                    if (Is(m, *thing, u"Engine.Pawn"))
                        other = Field<ScriptObject*>(m, *thing, u"Controller");
                    else if (Is(m, *thing, u"Engine.Controller"))
                        other = Field<ScriptObject*>(m, *thing, u"Pawn");
                    thing = m.Use(other);
                    if (!thing || !m.FindFunction(*thing, handler))
                        continue;
                }
                if (IsLeaving(m, *thing))
                    continue;
                ScriptObject& step = *m.MakeObject(m.Program().Find(u"Engine.SeqAct_Toggle"), engine.transient, {}, nullptr);
                InList(m, step, u"InputLinks", Field<ScriptArray>(m, step, u"InputLinks"), on ? 0 : 1).Get<bool>(u"bHasImpulse") = true;
                m.Event(*thing, u"OnToggle", &step);
            }
        }

        // 82C2C1B0
        void HearNoteOfWheelman(ScriptMachine& m, EngineState& engine, ScriptObject& boss, const ScriptName& id)
        {
            const auto is = [&](const char16_t* name) { return id == m.NameFrom(name); };
            if (is(u"EnableBlocking") || is(u"DisableBlocking"))
                SwitchAllOf(m, engine, boss, u"m_RHandVolBlock", is(u"EnableBlocking"));
            else if (is(u"EnableDamage") || is(u"DisableDamage"))
                SwitchAllOf(m, engine, boss, u"m_RHandVolDamage", is(u"EnableDamage"));
            else if (is(u"EnableAttackBreak") || is(u"DisableAttackBreak"))
                Field<bool>(m, boss, u"m_CanBreakAttack") = is(u"EnableAttackBreak");
        }

        // 82C27598
        void HearNoteOfMiner(ScriptMachine& m, EngineState& engine, ScriptObject& miner, const ScriptName& id)
        {
            constexpr int32_t kHarm = 4, kReaction = 4;
            if (id == m.NameFrom(u"Landed")) // from the ceiling: it hurts every living enemy around; 82C18B18, 82B93FB0
            {
                ScriptObject* const info = WorldInfo(engine);
                if (!info)
                    throw ScriptError("a miner lands outside the world");
                const float radius = Field<float>(m, miner, u"m_LandedDamageRadius");
                const Vector centre = Field<Vector>(m, miner, u"Location");
                std::vector<ScriptObject*> hurt;
                for (ScriptObject* one = Field<ScriptObject*>(m, *info, u"PawnList"); one; one = Field<ScriptObject*>(m, *m.Use(one), u"NextPawn"))
                {
                    if (one == &miner)
                        continue;
                    const Vector at = Field<Vector>(m, *m.Use(one), u"Location");
                    const float x = at.x - centre.x, y = at.y - centre.y, z = at.z - centre.z;
                    if (!(MulAdd(y, y, MulAdd(z, z, x * x)) <= radius * radius) && radius != -1.0f)
                        continue;
                    if (Is(m, *one, u"SHGame.SHPawn") && Field<int32_t>(m, *one, u"Health") > 0)
                        hurt.push_back(one);
                }
                std::erase_if(hurt, [&](ScriptObject* one) { return !IsEnemyOf(m, engine, miner, *one); });
                for (ScriptObject* const one : hurt)
                    Persons::HurtPerson(m, engine, *one, [&](const Members& news) {
                        news.Get<ScriptObject*>(u"m_Instigator") = &miner, news.Get<int32_t>(u"m_Damage") = kHarm, news.Get<int32_t>(u"m_Reaction") = kReaction;
                        news.Get<Vector>(u"m_Location") = Field<Vector>(m, *one, u"Location"), news.Get<Vector>(u"m_Normal") = { 0, 0, 1 };
                    });
            }
            else if (id == m.NameFrom(u"BatsRelease") && Field<ScriptObject*>(m, miner, u"m_BatArchetype") && Field<ScriptObject*>(m, miner, u"m_BatMaterial")) // 82C1BA88; no package gives anybody bats
                throw NotWritten("bats");
        }

        void HearNoteOfPerson(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            ScriptObject* const person = As(m, OwnerOf(m, node), u"SHGame.SHPawn");
            if (!person)
            {
                // 82BAB880: this kind of note is also heard by a thing with such effects
                if (ScriptObject* const thing = As(m, OwnerOf(m, node), u"SHGame.SkeletalMeshSocketDataActor"))
                    EffectsOfNote(m, engine, note, *thing);
                return;
            }
            const ScriptName id = Field<ScriptName>(m, note, u"m_ID");
            const auto is = [&](const char16_t* name) { return id == m.NameFrom(name); };
            if (Is(m, *person, u"SHGame.SHPawnBoss_WheelmanBigBase")) // function 1488
            {
                if (is(u"ShiftEnd"))
                {
                    Field<bool>(m, *person, u"m_BashAttackCanShift") = false;
                    return;
                }
                HearNoteOfWheelman(m, engine, *person, id);
            }
            else if (Is(m, *person, u"SHGame.SHPawnMinerBase"))
                HearNoteOfMiner(m, engine, *person, id);
            EffectsOfNote(m, engine, note, *person);
            if (is(u"PlayerKilledByShade"))
            {
                Append(m, *person, u"m_NewActions", m.MakeObject(m.Program().Find(u"SHGame.PawnActionSetGameSpeed"), engine.transient, {}, nullptr)); // function 1228
                return;
            }
            const bool shows = is(u"ShowHolsteredItems");
            if (!shows && !is(u"HideHolsteredItems"))
                return;
            ScriptObject* const hands = Field<ScriptObject*>(m, *person, u"m_InventoryController");
            if (!hands)
                return;
            ScriptObject* const bag = Field<ScriptObject*>(m, *hands, u"m_InvManager"); // 82AF10B0
            if (!bag)
                throw ScriptError("hands without a bag");
            for (int32_t i = Field<ScriptArray>(m, *bag, u"m_Slots").count; i-- > 0;)
            {
                ScriptObject* const item = InList(m, *bag, u"m_Slots", Field<ScriptArray>(m, *bag, u"m_Slots"), i).Get<ScriptObject*>(u"m_Item");
                if (!item)
                    throw ScriptError("a bag with nothing in one of its places");
                if (!Field<bool>(m, *item, u"m_InHolster"))
                    continue;
                ShowItem(m, engine, *item, shows);
            }
        }

        // ---- SHGame.SHSoundAnimNotify, 82C69FA8 ----

        enum Course : int32_t // how what a sound belongs to is going, 82C6A380
        {
            kGoesOn = 0,
            kFailed = 2,
            kGone = 3,
        };
        Course CourseOf(ScriptMachine& m, ScriptObject* actor, ScriptObject* action)
        {
            if (!actor || IsLeaving(m, *actor))
                return kGone;
            return action && Field<int32_t>(m, *action, u"m_Status") == int32_t(ActionStatus::Failed) ? kFailed : kGoesOn;
        }
        bool IsHeard(ScriptMachine& m, ScriptObject* sound) { return sound && Field<bool>(m, *sound, u"bWasPlaying") && !Field<bool>(m, *sound, u"bFinished"); }
        // Whether something else has not made it go away already
        bool MayFade(ScriptMachine& m, ScriptObject& sound) { return Field<float>(m, sound, u"FadeOutTargetVolume") != 0.0f; }

        const ScriptArray& RecordsOf(ScriptMachine& m, ScriptObject& manager) { return Field<ScriptArray>(m, manager, u"m_Records"); }
        Members RecordAt(ScriptMachine& m, ScriptObject& manager, int32_t i) { return InList(m, manager, u"m_Records", RecordsOf(m, manager), i); }

    }

    bool MayBeHeardToo(ScriptMachine& m, ScriptObject& manager, const ScriptObject& actor)
    {
        for (int32_t i = 0; i < RecordsOf(m, manager).count; i++)
            if (const Members record = RecordAt(m, manager, i); record.Get<ScriptObject*>(u"m_Actor") == &actor)
                for (int32_t k = 0; k < record.Get<ScriptArray>(u"m_Sounds").count; k++)
                    if (!record.InList(u"m_Sounds", k).Get<bool>(u"m_AllowOverlaps"))
                        return false;
        return true;
    }

    void KeepSound(ScriptMachine& m, EngineState& engine, ScriptObject& manager, ScriptObject& actor, ScriptObject* action, const SoundEnds& ends, ScriptObject& sound)
    {
        const auto each = [&](const auto& what) {
            for (int32_t i = 0; i < RecordsOf(m, manager).count; i++)
                if (const Members record = RecordAt(m, manager, i); record.Get<ScriptObject*>(u"m_Actor") == &actor && what(record))
                    return true;
            return false;
        };
        if (ends.stops_previous)
            each([&](const Members& record) {
                for (int32_t k = 0; k < record.Get<ScriptArray>(u"m_Sounds").count; k++)
                {
                    const Members one = record.InList(u"m_Sounds", k);
                    ScriptObject* const other = one.Get<ScriptObject*>(u"m_Sound");
                    const float seconds = one.Get<float>(u"m_FTimeOnStop");
                    if (seconds < 0.0f || !IsHeard(m, other) || !MayFade(m, *other))
                        continue;
                    FadeSoundOut(m, engine, *other, seconds, 0.0f);
                    one.Get<int32_t>(u"m_Status") = 1;
                }
                return false;
            });
        const auto add = [&](const Members& record) {
            ScriptArray& sounds = record.Get<ScriptArray>(u"m_Sounds");
            InsertInArray(record.ElementOf(u"m_Sounds"), sounds, sounds.count, 1);
            const Members one = record.InList(u"m_Sounds", sounds.count - 1);
            one.Get<ScriptObject*>(u"m_Sound") = &sound;
            one.Get<float>(u"m_FTimeOnDestroy") = ends.on_destroy, one.Get<float>(u"m_FTimeOnFailure") = ends.on_failure, one.Get<float>(u"m_FTimeOnStop") = ends.on_stop;
            one.Get<bool>(u"m_AllowOverlaps") = ends.allows_overlaps;
            return true;
        };
        if (each([&](const Members& record) { return record.Get<ScriptObject*>(u"m_Action") == action && add(record); }))
            return;
        ScriptArray& records = Field<ScriptArray>(m, manager, u"m_Records");
        InsertInArray(ElementOf(m, manager, u"m_Records"), records, records.count, 1);
        const Members record = RecordAt(m, manager, records.count - 1);
        record.Get<ScriptObject*>(u"m_Actor") = &actor, record.Get<ScriptObject*>(u"m_Action") = action;
        record.Get<int32_t>(u"m_Status") = CourseOf(m, &actor, action);
        add(record);
    }

    namespace
    {
        void StartNoteSound(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            ScriptObject* const cue = Field<ScriptObject*>(m, note, u"m_SoundCue");
            if (!cue || (!IsShown(m, node) && WeightOf(m, node) < 0.9f))
                return;
            ScriptObject* const mesh = Field<ScriptObject*>(m, node, u"SkelComponent");
            if (!mesh)
                return;
            ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, *mesh, u"Owner"));
            ScriptObject* action = nullptr;
            if (engine.playing)
            {
                if (!actor || (Field<bool>(m, *actor, u"bHidden") && !Field<bool>(m, note, u"m_PlayIfHidden")) || IsLeaving(m, *actor))
                    return;
                if (engine.noises && !MayBeHeardToo(m, *engine.noises, *actor))
                    return;
                if (ScriptObject* stage = StageOn(m, node))
                    action = ActionOf(m, *stage);
                if (action && Persons::IsOver(m, *action))
                    return;
            }
            ScriptObject* const sound = MakeSound(m, engine, cue, actor, false, false);
            if (!sound)
                return;
            const auto set = [&](const char16_t* what, bool on) { Field<bool>(m, *sound, what) = on; };
            set(u"bUseOwnerLocation", false);
            Vector place;
            if (const ScriptName bone = Field<ScriptName>(m, note, u"m_BoneName"); bone == ScriptName{})
            {
                const auto& at = Field<Matrix>(m, *mesh, u"LocalToWorld").m[3];
                place = { at[0], at[1], at[2] };
            }
            else if (ScriptObject* skin = Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")) // without the bone in the middle of the world
                if (const int32_t which = BoneNamed(engine, skin, bone); which != -1)
                {
                    const Matrix at = BoneInWorld(m, *mesh, which);
                    place = { at.m[3][0], at.m[3][1], at.m[3][2] };
                }
            Field<Vector>(m, *sound, u"Location") = place;
            set(u"bAllowSpatialization", Field<bool>(m, *sound, u"bAllowSpatialization") && engine.playing);
            set(u"bAutoDestroy", true);
            set(u"bIsUISound", !engine.playing);
            set(u"bStopWhenOwnerDestroyed", Field<float>(m, note, u"m_FTimeOnDestroy") == 0.0f);
            set(u"bShouldRemainActiveIfDropped", Field<bool>(m, note, u"bShouldRemainActiveIfDropped"));
            const auto of = [&](const char16_t* time) { return Field<float>(m, note, time); };
            StartSound(m, engine, *sound);
            if (engine.playing && engine.noises)
                KeepSound(m, engine, *engine.noises, *actor, action, { of(u"m_FTimeOnDestroy"), of(u"m_FTimeOnFailure"), of(u"m_FTimeOnStop"), Field<bool>(m, note, u"m_AllowOverlaps"), Field<bool>(m, note, u"m_StopPrevious") }, *sound);
        }

        // ---- SHGame.SHInventoryAnimNotify, 82C6F758 ----

        // 82AF20D8: what hands do at a note
        void HandsHearNote(ScriptMachine& m, EngineState& engine, ScriptObject& hands, uint8_t id, ScriptObject* action, ScriptObject& note, ScriptObject& node)
        {
            const float time = Field<float>(m, note, u"m_Time");
            const float now = Is(m, node, u"OurGameAnim.AnimNodeCustomSequence") ? Field<float>(m, node, u"CurrentMoveDelta") + Field<float>(m, node, u"CurrentTime") : Field<float>(m, node, u"CurrentTime"); // 82C6F870
            if (!action)
                return;
            const auto is = [&](const char16_t* cls) { return Is(m, *action, cls); };
            if (!is(u"SHGame.PawnActionDamage") && Persons::IsOver(m, *action))
                return;
            const ScriptArray& points = Field<ScriptArray>(m, hands, u"m_AttachPoints");
            const auto point = [&](int32_t i) {
                if (i < 0 || i >= points.count)
                    throw ScriptError("a hand that a person does not have");
                return InList(m, hands, u"m_AttachPoints", points, i);
            };
            const auto has = [&](int32_t i, const char16_t* what) { return point(i).Get<ScriptObject*>(what) != nullptr; };
            const auto drops_shell = [&] {
                if (id == 10 && has(0, u"m_Weapon") && has(0, u"m_AttackF")) // 82B08590
                    ThrowShell(m, engine, *point(0).Get<ScriptObject*>(u"m_AttackF"));
            };
            if (is(u"SHGame.PawnActionAttackStandard"))
            {
                // Each part of the body that strikes has four notes: two where it begins to hurt, one where that ends, and one that is not used here.
                struct Striker
                {
                    const char16_t* bone;
                    uint8_t first;
                };
                for (int32_t i = 0; i < points.count; i++)
                    for (const Striker& one : { Striker{ u"Jaw", 11 }, { u"LeftHand", 19 }, { u"RightHand", 15 }, { u"MeleeSpecA", 23 }, { u"MeleeSpecB", 27 }, { u"MeleeSpecC", 31 } }) // 82AEF8C8
                        if (id >= one.first && id < one.first + 4 && has(i, u"m_AttackM") && point(i).Get<ScriptName>(u"m_Socket") == m.NameFrom(one.bone))
                        {
                            if (id == one.first + 3)
                                return;
                            ScriptObject& strikes = *point(i).Get<ScriptObject*>(u"m_AttackM");
                            if (id == one.first + 2)
                                return EndBlow(m, strikes);
                            return BeginBlow(m, engine, strikes, action, node, now, time, Field<ScriptObject*>(m, note, u"m_DmgType"));
                        }
                const uint8_t kind = Field<uint8_t>(m, *action, u"m_Type");
                if (kind == 2 && id == 6 && has(0, u"m_Weapon")) // 82AF4110
                    ThrowWeapon(m, engine, hands, *action, time);
                // At note 7 the original looks for the sound of a throw in the weapon that has just left the hand, so that it finds none.
                if (kind == 0 && id == 8 && has(0, u"m_Weapon") && has(0, u"m_AttackF")) // 82AF4458
                    Shoot(m, engine, hands, *action);
                if (kind == 0)
                    drops_shell();
                return;
            }
            switch (id)
            {
                case 1:
                    if (is(u"SHGame.PawnActionPickUp"))
                        TouchFound(m, engine, hands, *action);
                    return;
                case 2:
                    if (is(u"SHGame.PawnActionDrop"))
                        DropFromHand(m, engine, hands, Field<int32_t>(m, *action, u"m_AttachIndex"));
                    return;
                case 3: return DropFromHand(m, engine, hands, 0);
                case 4:
                    if (is(u"SHGame.PawnActionEquip") || is(u"SHGame.PawnActionSwapItem"))
                    {
                        ScriptObject* const bag = m.Use(Field<ScriptObject*>(m, hands, u"m_InvManager"));
                        if (!bag)
                            throw ScriptError("hands without a bag");
                        const std::u16string& id_of = Field<std::u16string>(m, *action, is(u"SHGame.PawnActionEquip") ? u"m_ItemName" : u"m_ItemID");
                        TakeInHand(m, engine, hands, Field<int32_t>(m, *action, u"m_AttachIndex"), PlaceInBag(m, *bag, id_of));
                    }
                    return;
                case 5:
                    if (is(u"SHGame.PawnActionPickUp") && !Field<bool>(m, *action, u"m_Unequip"))
                        KeepFound(m, engine, hands, *action);
                    else if (is(u"SHGame.PawnActionUnequip") || is(u"SHGame.PawnActionPickUp") || is(u"SHGame.PawnActionSwapItem"))
                        PutAway(m, engine, hands, Field<int32_t>(m, *action, u"m_AttachIndex"), is(u"SHGame.PawnActionSwapItem") && Field<bool>(m, *action, u"m_Hide"));
                    return;
                case 9:
                    if (is(u"SHGame.PawnActionReload"))
                        LoadWeapon(m, engine, hands, *action);
                    return;
                default:
                    if (is(u"SHGame.PawnActionReload"))
                        drops_shell();
            }
        }

        void HearNoteOfThings(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            if (!engine.playing || (!IsShown(m, node) && WeightOf(m, node) < 0.8f))
                return;
            const uint8_t id = Field<uint8_t>(m, note, u"m_ID");
            ScriptObject* const person = id ? As(m, OwnerOf(m, node), u"SHGame.SHPawn") : nullptr;
            if (!person)
                return;
            if (float& time = Field<float>(m, note, u"m_Time"); time == -1.0f) // 82C6F870: when it is, found out once
            {
                ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
                if (!sequence)
                    throw ScriptError("a note of no animation");
                const ScriptArray& all = Field<ScriptArray>(m, *sequence, u"Notifies");
                for (int32_t i = 0; i < all.count; i++)
                    if (const Members one = InList(m, *sequence, u"Notifies", all, i); one.Get<ScriptObject*>(u"Notify") == &note)
                    {
                        time = one.Get<float>(u"Time");
                        break;
                    }
            }
            ScriptObject* const stage = StageOn(m, node);
            if (ScriptObject* hands = Field<ScriptObject*>(m, *person, u"m_InventoryController"))
                HandsHearNote(m, engine, *hands, id, stage ? ActionOf(m, *stage) : nullptr, note, node);
            TellState(m, engine, note, node);
        }

        // ---- For the level ----

        void HearNoteOfEntity(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node) // 82BB4ED8
        {
            ScriptObject* const what = As(m, OwnerOf(m, node), u"SHGame.EntityBase");
            if (!what)
                return;
            ScriptObject*& from = Field<ScriptObject*>(m, note, u"Node");
            from = &node;
            if (Is(m, *what, u"SHGame.Door"))
                SoundOfDoor(m, engine, *what, Field<ScriptName>(m, note, u"Id")); // 82B2BA50
            else if (Is(m, *what, u"SHGame.SmashableActor")) // 82B187B8
                HearNoteOfSmashed(m, engine, *what, node);
            from = nullptr;
        }

        void HearNoteOfScripts(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node) // 82703220
        {
            ScriptObject* const who = OwnerOf(m, node);
            const ScriptName name = Field<ScriptName>(m, note, u"NotifyName");
            const ScriptObject* const world = WorldInfo(engine);
            if (who && !(name == ScriptName{}) && world && Field<bool>(m, *WorldInfo(engine), u"bBegunPlay"))
                RaiseNote(m, engine, *who, u"Engine.SeqEvent_AnimNotify", name, who, who, -1);
        }
    }

    bool HearNote(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, note, cls); };
        if (is(u"SHGame.AnimNotifySHInfo")) // 82A97568
            TellState(m, engine, note, node);
        else if (is(u"SHGame.SHInventoryAnimNotify"))
            HearNoteOfThings(m, engine, note, node);
        else if (is(u"SHGame.SHSoundAnimNotify"))
            StartNoteSound(m, engine, note, node);
        else if (is(u"SHGame.AnimNotifyToggleSkelControl"))
            ToggleControl(m, note, node);
        else if (is(u"SHGame.SHInteractionAnimNotify"))
            HearNoteOfUse(m, engine, note, node);
        else if (is(u"SHGame.AnimNotifyEntityBase"))
            HearNoteOfEntity(m, engine, note, node);
        else if (is(u"Engine.AnimNotify_Kismet"))
            HearNoteOfScripts(m, engine, note, node);
        else if (is(u"SHGame.SHPawnMovementAnimNotify"))
            HearNoteOfFeet(m, engine, note, node);
        else if (is(u"SHGame.SHAnimNotify_Pawn"))
            HearNoteOfPerson(m, engine, note, node);
        else if (is(u"SHGame.SHPawnDamageAnimNotify"))
            HearNoteOfHarm(m, engine, note, node);
        else if (is(u"SHGame.SHAnimNotify_ScreamStart")) // 82C29130
        {
            ScriptObject* const screamer = As(m, OwnerOf(m, node), u"SHGame.SHPawnScreamerBase");
            ScriptObject* const scream = screamer ? m.Use(Field<ScriptObject*>(m, *screamer, u"m_ScreamAction")) : nullptr;
            if (scream && Field<int32_t>(m, *scream, u"m_Status") != 0) // function 304
                m.Event(*screamer, u"ScreamBegin");
        }
        else if (is(u"SHGame.SHAnimNotify_ScreamStop")) // 82C291E0
        {
            if (ScriptObject* screamer = As(m, OwnerOf(m, node), u"SHGame.SHPawnScreamerBase"); screamer && Field<bool>(m, *screamer, u"m_Screaming"))
                m.Event(*screamer, u"ScreamEnd"); // 82C39628
        }
        else if (is(u"Engine.AnimNotify_Footstep")) // 82703350
        {
            if (ScriptObject* person = As(m, OwnerOf(m, node), u"Engine.Pawn")) // function 744
                m.Tell(*person, u"PlayFootStepSound", Field<int32_t>(m, note, u"FootDown"));
        }
        else if (is(u"Engine.AnimNotify_PlayFaceFXAnim")) // 827030B0
        {
            ScriptObject *const owner = OwnerOf(m, node), *const world = WorldInfo(engine);
            if (owner && world && Field<bool>(m, *world, u"bBegunPlay"))
                m.Tell(note, u"Notify", owner, &node);
        }
        else if (is(u"SHGame.AnimNotifyActionPointLink"))
            HearNoteOfLink(m, engine, note, node);
        else
            return false;
        return true;
    }

    void TickNoteSounds(ScriptMachine& m, EngineState& engine, ScriptObject& manager)
    {
        const auto remove = [](const ObjectVariable& element, ScriptArray& all, int32_t i) { // the last takes its place
            if (i != all.count - 1)
                CopyValue(element, all.data + size_t(i) * element.element_size, all.data + size_t(all.count - 1) * element.element_size);
            ResizeArray(element, all, all.count - 1);
        };
        ScriptArray& records = Field<ScriptArray>(m, manager, u"m_Records");
        for (int32_t i = records.count; i-- > 0;)
        {
            const Members record = RecordAt(m, manager, i);
            const Course now = CourseOf(m, record.Get<ScriptObject*>(u"m_Actor"), record.Get<ScriptObject*>(u"m_Action"));
            ScriptArray& sounds = record.Get<ScriptArray>(u"m_Sounds");
            for (int32_t k = sounds.count; k-- > 0;)
            {
                const Members one = record.InList(u"m_Sounds", k);
                ScriptObject* const sound = one.Get<ScriptObject*>(u"m_Sound");
                if (!IsHeard(m, sound)) // 82C6A9B8
                {
                    if (sound && !Field<bool>(m, *sound, u"bAutoDestroy"))
                    {
                        Field<bool>(m, *sound, u"bAutoDestroy") = true;
                        HaltSound(m, engine, *sound);
                    }
                    remove(record.ElementOf(u"m_Sounds"), sounds, k);
                    continue;
                }
                int32_t& before = one.Get<int32_t>(u"m_Status");
                if (before >= now || !MayFade(m, *sound))
                    continue;
                if (const float seconds = now == kGone ? one.Get<float>(u"m_FTimeOnDestroy") : now == kFailed ? one.Get<float>(u"m_FTimeOnFailure") : -1.0f; !(seconds < 0.0f))
                    FadeSoundOut(m, engine, *sound, seconds, 0.0f);
                before = now;
            }
            if (sounds.count > 0)
                record.Get<int32_t>(u"m_Status") = now;
            else // 82C6BEA8
                remove(ElementOf(m, manager, u"m_Records"), records, i);
        }
    }

    void SwitchAll(ScriptMachine& m, EngineState& engine, ScriptObject& boss, const char16_t* list, bool on) { SwitchAllOf(m, engine, boss, list, on); }
}
