#include "animation_notes.h"

#include "animation_stages.h"
#include "animation_trees.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "doors.h"
#include "hands.h"
#include "poses.h"
#include "sequences.h"
#include "sounds.h"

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

        // Function 16 of what can be used: how it is used now
        ScriptObject* UseOf(ScriptMachine& m, ScriptObject& what)
        {
            const auto is = [&](const char16_t* cls) { return Is(m, what, cls); };
            if (is(u"SHGame.SHPawn")) // 82C1B0E0
            {
                constexpr uint32_t kUses = 14; // the action by which they use something
                const ObjectVariable& data = *what.type->by_name.at({ m.World().Names().Index(u"m_PawnStateData"), 0 });
                ScriptObject* const action = As(m, reinterpret_cast<ScriptObject**>(what.data + data.offset)[kUses], u"SHGame.PawnActionInteraction");
                return action ? Field<ScriptObject*>(m, *action, u"m_Desc") : nullptr;
            }
            if (is(u"SHGame.SHPickup"))
                return Field<ScriptObject*>(m, what, u"m_Interaction");
            if (is(u"SHGame.EntityBaseInteractions") || is(u"SHGame.SHPickupFactory") || is(u"SHGame.SHPickupStack"))
                return Field<ScriptObject*>(m, what, u"m_CurrInteraction");
            return nullptr; // 82882AD0
        }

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

        void HearNoteOfPerson(ScriptMachine& m, EngineState& engine, ScriptObject& note, ScriptObject& node)
        {
            ScriptObject* const person = As(m, OwnerOf(m, node), u"SHGame.SHPawn");
            if (!person)
                return;
            const ScriptName id = Field<ScriptName>(m, note, u"m_ID");
            const auto is = [&](const char16_t* name) { return id == m.NameFrom(name); };
            if (is(u"PlayerKilledByShade"))
                throw NotWritten("the game going slower when a shade kills the player");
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
                for (const char16_t* cls : { u"SHGame.SHInventory_GadgetFlashUV", u"SHGame.SHInventory_GadgetFlashlight", u"SHGame.SHInventory_GadgetUVLight", u"SHGame.SHInventory_GadgetLighter", u"SHGame.SHInventory_WeaponFlashlight" }) // functions 284
                    if (Is(m, *item, cls))
                        throw NotWritten("a light in a holster that is hidden or shown");
                ScriptObject* const mesh = Field<ScriptObject*>(m, *item, u"m_Mesh"); // 82AFFF28
                if (!mesh)
                    throw ScriptError("a thing in a holster that cannot be seen");
                if (bool& hidden = Field<bool>(m, *mesh, u"HiddenGame"); hidden == shows)
                {
                    hidden = !shows;
                    MarkComponent(m, engine, *mesh, Change::Everything);
                }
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

        // 82C6A7F8: no sound of an actor's wants to be alone.
        bool MayBeHeardToo(ScriptMachine& m, ScriptObject& manager, const ScriptObject& actor)
        {
            for (int32_t i = 0; i < RecordsOf(m, manager).count; i++)
                if (const Members record = RecordAt(m, manager, i); record.Get<ScriptObject*>(u"m_Actor") == &actor)
                    for (int32_t k = 0; k < record.Get<ScriptArray>(u"m_Sounds").count; k++)
                        if (!record.InList(u"m_Sounds", k).Get<bool>(u"m_AllowOverlaps"))
                            return false;
            return true;
        }

        // 82C6A598
        void KeepSound(ScriptMachine& m, EngineState& engine, ScriptObject& manager, ScriptObject& actor, ScriptObject* action, ScriptObject& note, ScriptObject& sound)
        {
            const auto each = [&](const auto& what) {
                for (int32_t i = 0; i < RecordsOf(m, manager).count; i++)
                    if (const Members record = RecordAt(m, manager, i); record.Get<ScriptObject*>(u"m_Actor") == &actor && what(record))
                        return true;
                return false;
            };
            if (Field<bool>(m, note, u"m_StopPrevious"))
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
                for (const char16_t* time : { u"m_FTimeOnDestroy", u"m_FTimeOnFailure", u"m_FTimeOnStop" })
                    one.Get<float>(time) = Field<float>(m, note, time);
                one.Get<bool>(u"m_AllowOverlaps") = Field<bool>(m, note, u"m_AllowOverlaps");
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
            StartSound(m, engine, *sound);
            if (engine.playing && engine.noises)
                KeepSound(m, engine, *engine.noises, *actor, action, note, *sound);
        }

        // ---- SHGame.SHInventoryAnimNotify, 82C6F758 ----

        // 82AF20D8: what hands do at a note
        void HandsHearNote(ScriptMachine& m, EngineState& engine, ScriptObject& hands, uint8_t id, ScriptObject* action)
        {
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
                    throw NotWritten("a shell that a weapon throws out");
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
                            const bool under_way = Field<ScriptObject*>(m, strikes, u"m_AttackAction") != nullptr;
                            if (id == one.first + 2 && under_way) // 82B08E70
                                throw NotWritten("a blow that does not hurt any more");
                            if (id == one.first + 2 || under_way) // 82B08A78
                                return;
                            if (Field<ScriptObject*>(m, strikes, u"m_Weapon"))
                                throw NotWritten("a blow that begins to hurt");
                            return Persons::Finish(m, action, false);
                        }
                const uint8_t kind = Field<uint8_t>(m, *action, u"m_Type");
                if (kind == 2 && id == 6 && has(0, u"m_Weapon")) // 82AF4110
                    throw NotWritten("a weapon that is thrown");
                if (kind == 2 && id == 7 && !has(0, u"m_Weapon"))
                    throw NotWritten("the sound of a throw");
                if (kind == 0 && id == 8 && has(0, u"m_Weapon") && has(0, u"m_AttackF")) // 82AF4458
                    throw NotWritten("a shot");
                if (kind == 0)
                    drops_shell();
                return;
            }
            const auto takes_off = [&](int32_t i) { // 82AF2A90
                if (has(i, u"m_Item"))
                    throw NotWritten("a thing that falls out of a hand");
            };
            switch (id)
            {
                case 1:
                    if (is(u"SHGame.PawnActionPickUp"))
                        TouchFound(m, engine, hands, *action);
                    return;
                case 2:
                    if (is(u"SHGame.PawnActionDrop"))
                        takes_off(Field<int32_t>(m, *action, u"m_AttachIndex"));
                    return;
                case 3: return takes_off(0);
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
                HandsHearNote(m, engine, *hands, id, stage ? ActionOf(m, *stage) : nullptr);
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
                throw NotWritten("a thing that breaks further with its animation");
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
        else if (is(u"SHGame.SHAnimNotify_Pawn") && !is(u"SHGame.SHAnimNotify_SocketDataInstance"))
            HearNoteOfPerson(m, engine, note, node);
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
}
