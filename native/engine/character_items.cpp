// SHGame.AnimStatePickUp: a character that reaches for a thing, or takes, puts away or changes what it holds.
#include "character_parts.h"

#include "aims.h"
#include "animation_keys.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "gadgets.h"
#include "player_camera.h"
#include "poses.h"
#include "scalar_math.h"
#include "teleport.h"
#include "text.h"
#include "weapon_animations.h"

#include <algorithm>
#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    Matrix BoneAt(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node, ScriptName name, float seconds)
    {
        ScriptObject* const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
        return BoneAt(m, state, mesh, node, shape ? BoneNamed(state, shape, name) : -1, seconds);
    }
    Matrix BoneAt(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, ScriptObject& node, int32_t bone, float seconds, bool with_root)
    {
        Matrix at;
        for (size_t i = 0; i < 4; i++)
            at.m[i][i] = 1.0f;
        ScriptObject *const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh"), *const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
        if (!shape || !sequence)
            return at;
        ScriptObject* const set = Field<ScriptObject*>(m, *sequence, u"Outer");
        const ScriptArray* const links = set ? &Field<ScriptArray>(m, *set, u"LinkupCache") : nullptr;
        const int32_t link = Field<int32_t>(m, node, u"AnimLinkupIndex");
        if (!links || link < 0 || link >= links->count)
            throw ScriptError("a set of animations that does not know its mesh");
        const ScriptArray& tracks = InList(m, *set, u"LinkupCache", *links, link).Get<ScriptArray>(u"BoneToTrackTable");
        if (bone == -1)
            return at;
        if (Field<bool>(m, mesh, u"bUseRawData") || Field<ScriptArray>(m, *sequence, u"CurveData").count > 0)
            throw NotWritten("a hand in an animation that is not compressed");
        const Skeleton& skeleton = SkeletonOf(state, shape);
        const AnimationKeys keys(m, *sequence);
        for (const int32_t first = bone;; bone = skeleton.parents.at(size_t(bone)))
        {
            if (bone == 0 && first != 0 && !with_root)
                return at;
            if (bone >= tracks.count)
                throw ScriptError("a bone that a set of animations does not know");
            const int32_t track = reinterpret_cast<const int32_t*>(tracks.data)[bone];
            BoneAtom atom = track == -1 ? skeleton.rest.at(size_t(bone)) : keys.At(track, seconds, false);
            if (track != -1 && bone > 0) // stored the other way round
                atom.turn.w = -atom.turn.w;
            at = at * ToMatrix(atom.turn, atom.place);
            if (bone <= 0)
                return at;
        }
    }

    namespace
    {
        constexpr uint32_t kAdditions = 1024; // what a state may forbid

        bool& Over(ScriptMachine& m, ScriptObject& state) { return Field<bool>(m, state, u"bTransitionFinished"); }
        ScriptObject* Tree(ScriptMachine& m, ScriptObject& stage) { return BranchNamed(m, stage, Named(m, u"Item")); }
        // Function 472 of a branch. False if it has no such child.
        bool Play(ScriptMachine& m, EngineState& engine, ScriptObject& tree, const char16_t* name)
        {
            const int32_t child = ChildNamed(m, tree, Named(m, name), false);
            if (child != -1)
                PlayOnBranch(m, engine, tree, child, 0.2f, true, false, false);
            return child != -1;
        }
        // Function 520, 82A9EDE8: what is below a child does not play any more, except for one node.
        void StopBelow(ScriptMachine& m, EngineState& engine, ScriptObject& tree, int32_t child, const ScriptObject* but)
        {
            for (ScriptObject* one : SequencesBelow(m, tree, child))
                if (one != but)
                    StopAnimation(m, engine, *one);
        }

        // The name of the animations for a thing that somebody carries, or that is only known by its text
        ScriptName NameOfThing(ScriptMachine& m, ScriptObject& person, const std::u16string& id)
        {
            ScriptObject* const bag = Field<ScriptObject*>(m, person, u"m_InventoryManager");
            if (!bag)
                throw ScriptError("a person without a bag takes something");
            const ScriptArray& slots = Field<ScriptArray>(m, *bag, u"m_Slots");
            for (int32_t i = 0; i < slots.count; i++) // 82AF56E8
            {
                ScriptObject* const item = InList(m, *bag, u"m_Slots", slots, i).Get<ScriptObject*>(u"m_Item");
                ScriptObject* const what = item ? Field<ScriptObject*>(m, *item, u"m_Definition") : nullptr;
                if (!what)
                    throw ScriptError("a bag with something unknown in it");
                if (Folded(Inside(m, *what, u"m_Data").Get<std::u16string>(u"m_ID")) == Folded(id))
                    return ShownName(m, item);
            }
            return m.NameFrom(id);
        }

        // ---- Reaching for a thing ----

        Vector PlaceOf(ScriptMachine& m, ScriptObject& action, ScriptObject& mesh)
        {
            ScriptObject* const item = Field<ScriptObject*>(m, action, u"m_Item");
            if (ScriptObject* lies = item ? Field<ScriptObject*>(m, *item, u"m_Owner") : nullptr)
                return Field<Vector>(m, *lies, u"Location");
            const auto& at = Field<Matrix>(m, mesh, u"LocalToWorld").m[3];
            return { at[0], at[1], at[2] };
        }

        // 82BDE578: the hand goes there. False if there is no animation for it.
        bool Reach(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            constexpr uint8_t kTakes = 1; // the moment at which the hand is there
            const Whose who = WhoseIs(m, state);
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            ScriptObject* const action = who && mesh ? As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionPickUp") : nullptr;
            if (!action)
                return false;
            float &move_time = Field<float>(m, state, u"TimeToMove"), &turn_time = Field<float>(m, state, u"TimeToRotate");
            Field<bool>(m, state, u"bWalkToItem") = false, move_time = turn_time = 0.0f;
            StopLooking(m, *mesh);

            const Vector place = PlaceOf(m, *action, *mesh);
            const bool right = Field<int32_t>(m, *action, u"m_AttachIndex") == 0;
            const float height = place.z - Field<Matrix>(m, *mesh, u"LocalToWorld").m[3][2];
            if (right && !Field<bool>(m, *action, u"m_KeepAnimSet"))
            {
                ScriptObject* const item = Field<ScriptObject*>(m, *action, u"m_Item");
                const ScriptName name = ShownName(m, item);
                if ((item && Is(m, *item, u"SHGame.SHInventory_Weapon")) || KnowsWeapon(m, *mesh, name))
                    SetWeapon(m, engine, *mesh, name, false);
            }
            const char16_t* const how = height < 60.0f ? (right ? u"PickUpLow" : u"PickUpLowLeft") : height < 140.0f ? (right ? u"PickUpMid" : u"PickUpMidLeft") : right ? u"PickUpHigh" : u"PickUpHighLeft";
            ScriptObject* const tree = Tree(m, *who.stage);
            const int32_t child = tree ? ChildNamed(m, *tree, Named(m, how), false) : -1;
            if (child == -1)
                return false;
            PlayOnBranch(m, engine, *tree, child, 0.1f, true, false, false);

            const Vector& from = Field<Vector>(m, *who.person, u"Location");
            Rotator& to = Field<Rotator>(m, state, u"TargetRotation");
            to = { 0, ToRotator({ place.x - from.x, place.y - from.y, place.z - from.z }).yaw, 0 };
            turn_time = Field<float>(m, state, u"RotationTime");
            if (!(turn_time > 0.0f))
                TurnAtOnce(m, engine, *who.person, to);

            // The person slides to where the hand will be at the thing.
            if (!Field<bool>(m, state, u"bEnableSliding"))
                return true;
            ScriptObject* const node = FirstSequence(m, *tree, child);
            ScriptObject* const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
            const ScriptArray* const notifies = sequence ? &Field<ScriptArray>(m, *sequence, u"Notifies") : nullptr;
            float time = 0.0f;
            for (int32_t i = 0; notifies && i < notifies->count; i++)
            {
                const Members one = InList(m, *sequence, u"Notifies", *notifies, i);
                if (ScriptObject* what = As(m, one.Get<ScriptObject*>(u"Notify"), u"SHGame.SHInventoryAnimNotify"); what && Field<uint8_t>(m, *what, u"m_ID") == kTakes)
                {
                    time = one.Get<float>(u"Time");
                    break;
                }
            }
            if (!(time > 0.0f))
                return true;
            const auto& origin = Field<Matrix>(m, *mesh, u"LocalToWorld").m[3];
            const auto body = Matrix::FromRotationAndOrigin(to, { origin[0], origin[1], origin[2] }).m;
            const auto hand = BoneAt(m, engine, *mesh, *node, Named(m, right ? u"RightHand" : u"LeftHand"), time).m[3];
            Vector& way = Field<Vector>(m, state, u"MoveDelta");
            way = { place.x - (MulAdd(hand[0], body[0][0], MulAdd(body[1][0], hand[1], body[2][0] * hand[2])) + body[3][0]),
                    place.y - (MulAdd(body[2][1], hand[2], MulAdd(body[0][1], hand[0], body[1][1] * hand[1])) + body[3][1]), 0.0f };
            // but not quite
            const float square = MulAdd(way.x, way.x, way.y * way.y);
            Vector ahead = way;
            if (square < 0x1.5798eep-27f)
                ahead = {};
            else if (square != 1.0f)
            {
                const float by = float(1.0 / std::sqrt(double(square)));
                ahead = { way.x * by, by * way.y, 0.0f };
            }
            way = { way.x - ahead.x * 5.0f, way.y - ahead.y * 5.0f, 0.0f };
            constexpr double kSome = 0x1.5798ee2308c3ap-27;
            if (const float rate = Field<float>(m, *sequence, u"RateScale"); double(rate) > kSome)
                time = time / rate;
            if (const float rate = Field<float>(m, *node, u"Rate"); double(rate) > kSome)
                time = time / rate;
            move_time = time;
            return true;
        }

        // 82BDEB40: the steps to a thing that is too far away
        void Walk(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& person)
        {
            const float speed = Field<bool>(m, person, u"bNormalizedMoveVelocity") ? float(Field<uint8_t>(m, state, u"LocomotionUsedToWalk")) : Field<float>(m, state, u"WalkSpeed");
            const Vector ahead = Ahead(Field<Rotator>(m, person, u"Rotation"));
            Field<Vector>(m, person, u"MoveVelocity") = { speed * ahead.x, speed * ahead.y, speed * ahead.z };
            const ScriptName move = Named(m, u"Move");
            if (ScriptObject* last = LastBranch(m, stage); last && Field<ScriptName>(m, *last, u"NodeName") == move)
            {
                const ScriptArray& children = Field<ScriptArray>(m, *last, u"Children");
                if (const int32_t now = Field<int32_t>(m, *last, u"ActiveChildIndex"); now >= 0 && now < children.count && InList(m, *last, u"Children", children, now).Get<ScriptName>(u"Name") == move)
                    return;
            }
            if (ScriptObject* tree = BranchNamed(m, stage, move))
                if (const int32_t child = ChildNamed(m, *tree, move, false); child != -1)
                    PlayOnBranch(m, engine, *tree, child, 0.2f, false, false, false);
        }

        // The beginning for a thing that is picked up: walks there first, if it is far away.
        void Approach(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, const Vector& place)
        {
            const Vector& from = Field<Vector>(m, person, u"Location");
            const float x = place.x - from.x, y = place.y - from.y, distance = std::sqrt(MulAdd(x, x, y * y));
            bool& walks = Field<bool>(m, state, u"bWalkToItem");
            if (distance > Field<float>(m, state, u"MinDistanceToWalk"))
            {
                const float way = distance - Field<float>(m, state, u"DistanceToStopWalk"), part = 1.0f / distance;
                Field<float>(m, state, u"TimeToMove") = Field<float>(m, state, u"TimeToRotate") = way / Field<float>(m, state, u"WalkSpeed");
                Field<Vector>(m, state, u"MoveDelta") = { (x * part) * way, (y * part) * way, way * 0.0f };
                Field<Rotator>(m, state, u"TargetRotation") = { 0, ToRotator({ x, y, place.z - from.z }).yaw, 0 };
                walks = true, Over(m, state) = false;
            }
            if (!walks)
                Over(m, state) = !Reach(m, engine, state);
        }
    }

    ScriptObject* Held(ScriptMachine& m, ScriptObject& person)
    {
        ScriptObject* const inventory = Field<ScriptObject*>(m, person, u"m_InventoryController");
        const ScriptArray* const points = inventory ? &Field<ScriptArray>(m, *inventory, u"m_AttachPoints") : nullptr;
        return points && points->count > 0 ? InList(m, *inventory, u"m_AttachPoints", *points, 0).Get<ScriptObject*>(u"m_Item") : nullptr;
    }

    ScriptName ShownName(ScriptMachine& m, ScriptObject* item)
    {
        const ScriptName name = WeaponName(m, item);
        if (!item || !Is(m, *item, u"SHGame.SHInventory_Gadget") || Field<bool>(m, *item, u"m_Enabled"))
            return name;
        const auto id = m.Program().Find(u"SHGame.GadgetSwitchTable");
        ScriptObject* const table = m.DefaultObject(m.World().Refer(id.package, id.object));
        if (!table)
            return name;
        const ScriptArray& rows = Field<ScriptArray>(m, *table, u"GadgetNames");
        for (int32_t i = 0; i < rows.count; i++) // 82BB5658
            if (const Members row = InList(m, *table, u"GadgetNames", rows, i); row.Get<ScriptName>(u"Enabled") == name)
            {
                const ScriptName off = row.Get<ScriptName>(u"Disabled");
                return off == ScriptName{} ? name : off;
            }
        return name;
    }

    void EnterPickUp(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BDC988
    {
        Over(m, state) = true;
        for (const char16_t* one : { u"bWalkToItem", u"bFlashlightInHand", u"bDisableLocomotionStyleChange" })
            Field<bool>(m, state, one) = false;
        Field<ScriptObject*>(m, state, u"IKTask") = nullptr;
        for (const char16_t* one : { u"IKTime", u"TimeToRotate", u"TimeToMove" })
            Field<float>(m, state, one) = 0.0f;
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        if (!who || !mesh)
            return;
        ScriptObject &stage = *who.stage, &person = *who.person;
        Field<ScriptName>(m, state, u"OrigItemName") = ShownName(m, Held(m, person));
        ScriptObject* const now = ActionOf(m, stage);
        if (!now)
            return;
        ScriptObject& action = *now;
        const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
        const auto takes = [&](const char16_t* id) { SetWeapon(m, engine, *mesh, NameOfThing(m, person, Field<std::u16string>(m, action, id)), false); };

        if (is(u"SHGame.PawnActionUnequipInstant")) // also an SHGame.PawnActionUnequip
            Over(m, state) = true;
        else if (is(u"SHGame.PawnActionPickUp"))
            Approach(m, engine, state, person, PlaceOf(m, action, *mesh));
        else if (is(u"SHGame.PawnActionEquip") || is(u"SHGame.PawnActionUnequip"))
        {
            const bool equips = is(u"SHGame.PawnActionEquip");
            if (equips)
                takes(u"m_ItemName");
            ScriptObject* const tree = Tree(m, stage);
            if (!tree || !Play(m, engine, *tree, equips ? u"Equip" : u"Unequip"))
                return;
            StopLooking(m, *mesh);
            Over(m, state) = false;
        }
        else if (is(u"SHGame.PawnActionEquipInstant"))
            takes(u"m_ItemName");
        else if (is(u"SHGame.PawnActionWeaponChanged"))
            return SetWeapon(m, engine, *mesh, WeaponName(m, Field<ScriptObject*>(m, action, u"m_Weapon")), false);
        else if (is(u"SHGame.PawnActionGadgetUse"))
        {
            ScriptObject* const lighter = Is(m, person, u"SHGame.SHPlayerPawn") ? Held(m, person) : nullptr; // 82C25C80
            ScriptObject* const tree = lighter && Is(m, *lighter, u"SHGame.SHInventory_GadgetLighter") ? Tree(m, stage) : nullptr;
            if (tree && Play(m, engine, *tree, u"SetFire"))
                Over(m, state) = false;
        }
        else if (is(u"SHGame.PawnActionSwitchFlashLight"))
        {
            if (Is(m, person, u"SHGame.SHPlayerPawn")) // 82C25728
            {
                const bool in_hand = SwitchLampOf(m, engine, person, Field<uint8_t>(m, action, u"SwitchType"));
                Field<bool>(m, state, u"bFlashlightInHand") = in_hand;
                // It takes until the arm that holds it is up, or down.
                if (ScriptObject* const held = in_hand ? As(m, Held(m, person), u"SHGame.SHInventory_Gadget") : nullptr; held && (IsGadgetOn(m, *held) || Field<bool>(m, *mesh, u"bIsAiming")))
                    Over(m, state) = false;
            }
        }
        else if (is(u"SHGame.PawnActionSwapItem"))
        {
            if (Field<bool>(m, action, u"m_Instant"))
                takes(u"m_ItemID");
            else
            {
                Field<bool>(m, state, u"bDisableLocomotionStyleChange") = true;
                ScriptObject* const tree = Tree(m, stage);
                if (!tree)
                    throw ScriptError("somebody changes things without animations for it");
                PlayOnBranch(m, engine, *tree, ChildNamed(m, *tree, Named(m, u"Unequip"), false), 0.2f, true, false, false);
                Over(m, state) = false;
            }
        }

        // Nothing is added to the animations meanwhile.
        bool& no_additions = Field<bool>(m, state, u"bDisableItemAdditiveAnimChange");
        no_additions = false;
        if (!IsForbidden(m, *mesh, kAdditions))
            if (ScriptObject* branch = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                if (ScriptObject* on = StageOn(m, *branch))
                    FadeStage(m, *on, 0.0f);
        no_additions = true;
    }

    void TickPickUp(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BDC6A8
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        const auto person = [&]() -> ScriptObject& { return who ? *who.person : throw ScriptError("nobody picks something up"); };
        if (float& left = Field<float>(m, state, u"TimeToRotate"); left > 0.0f)
        {
            const float part = seconds < left ? seconds / left : 1.0f;
            TurnAtOnce(m, engine, person(), BetweenTurns(Field<Rotator>(m, person(), u"Rotation"), Field<Rotator>(m, state, u"TargetRotation"), part));
            left = left - seconds;
        }
        if (float& left = Field<float>(m, state, u"TimeToMove"); left > 0.0f)
        {
            const float part = seconds < left ? seconds / left : 1.0f;
            Vector& way = Field<Vector>(m, state, u"MoveDelta");
            const Vector step{ way.x * part, part * way.y, part * way.z };
            MoveActor(m, engine, person(), step, Field<Rotator>(m, person(), u"Rotation"));
            way = { way.x - step.x, way.y - step.y, way.z - step.z };
            left = left - seconds;
            if (Field<bool>(m, state, u"bWalkToItem"))
            {
                if (left > 0.0f)
                    Walk(m, engine, state, *who.stage, person());
                else
                    Over(m, state) = !Reach(m, engine, state);
            }
        }
        if (Field<ScriptObject*>(m, state, u"IKTask")) // 82BDDFE0
            throw NotWritten("a hand that something leads to a thing");
        if (ScriptObject* action = who.stage ? ActionOf(m, *who.stage) : nullptr; action && Is(m, *action, u"SHGame.PawnActionSwitchFlashLight") && Field<bool>(m, state, u"bFlashlightInHand"))
        {
            // A lamp is held up, or not any more.
            Over(m, state) = true;
            ScriptObject* const lamp = As(m, Held(m, person()), u"SHGame.SHInventory_Gadget");
            if (!lamp)
                return;
            if (!mesh)
                throw ScriptError("something without animations holds a lamp");
            ScriptObject* const branch = AnyBranchNamed(m, *mesh, Named(m, u"Aim")); // 82BB2B60
            const float up = branch ? Children(m, *branch).Weight(0) : 0.0f;
            Over(m, state) = Field<bool>(m, *lamp, u"m_Enabled") ? double(up) > 0x1.ffffffaa19c47p-1 : double(up) < 0x1.5798ee2308c3ap-27;
        }
    }

    void LeavePickUp(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BDD2C0
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = TitleMesh(m, who.mesh);
        if (!who.stage || !mesh)
            throw ScriptError("something without animations has picked a thing up");
        const auto hold = [&](ScriptName name) { SetWeapon(m, engine, *mesh, name, false); };
        if (ScriptObject* now = ActionOf(m, *who.stage))
        {
            ScriptObject& action = *now;
            const auto is = [&](const char16_t* cls) { return Is(m, action, cls); };
            ScriptObject* const held = who ? Held(m, *who.person) : nullptr;
            const bool at_once = is(u"SHGame.PawnActionUnequipInstant"), unequips = is(u"SHGame.PawnActionUnequip") && !at_once, swaps = is(u"SHGame.PawnActionSwapItem");
            if (is(u"SHGame.PawnActionSwitchFlashLight"))
            {
                if (Field<bool>(m, state, u"bFlashlightInHand") && held && Is(m, *held, u"SHGame.SHInventory_Gadget"))
                    hold(ShownName(m, held));
                Finish(m, &action);
            }
            else if (!swaps || !Field<bool>(m, action, u"m_Instant"))
            {
                Finish(m, &action);
                if (unequips || at_once)
                    hold({});
                if (ScriptObject* tree = swaps ? Tree(m, *who.stage) : nullptr)
                    for (const char16_t* one : { u"Equip", u"Unequip" })
                        StopBelow(m, engine, *tree, ChildNamed(m, *tree, Named(m, one), false), nullptr);
            }
            if (unequips && held) // still
                hold(Field<ScriptName>(m, state, u"OrigItemName"));
            if ((is(u"SHGame.PawnActionPickUp") || is(u"SHGame.PawnActionEquip")) && who && !held)
                hold({});
        }
        if (StageAbove(m, *who.stage))
        {
            ActionOf(m, *who.stage) = nullptr;
            FadeStage(m, *who.stage, 0.1f);
        }
        if (Field<ScriptObject*>(m, state, u"IKTask"))
            throw NotWritten("a hand that something has led to a thing");
        Field<bool>(m, state, u"bDisableItemAdditiveAnimChange") = false;
        if (!IsForbidden(m, *mesh, kAdditions))
            if (ScriptObject* branch = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *branch, 0, 0.0f, true, true, false);
    }

    void PickUpHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BDD990
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || !(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Item")))
            return;
        const int32_t child = ChildOf(m, branch, node);
        const ScriptName link = LinkTo(m, branch, node);
        const auto is = [&](const char16_t* name) { return link == Named(m, name); };
        const auto stop_others = [&] { StopBelow(m, engine, branch, child, Is(m, node, u"Engine.AnimNodeSequence") ? &node : nullptr); };
        ScriptObject* const action = ActionOf(m, stage);
        if (is(u"PickUpLow") || is(u"PickUpLowLeft") || is(u"PickUpMid") || is(u"PickUpMidLeft") || is(u"PickUpHigh") || is(u"PickUpHighLeft")) // 82BEF8D0
        {
            ScriptObject* const picks = As(m, action, u"SHGame.PawnActionPickUp");
            if (!picks)
                return;
            if (Field<bool>(m, *picks, u"m_Unequip")) // puts it away at once
            {
                Play(m, engine, branch, u"Unequip");
                return;
            }
        }
        else if (is(u"Equip"))
            stop_others();
        else if (is(u"Unequip"))
        {
            stop_others();
            if (action && Is(m, *action, u"SHGame.PawnActionSwapItem")) // the other thing comes next
                return;
            if (ScriptObject* mesh = TitleMesh(m, WhoseIs(m, state).mesh))
                SetWeapon(m, engine, *mesh, {}, false);
        }
        else if (!is(u"SetFire"))
            return;
        Over(m, state) = true;
    }

    bool PickUpTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BDDD78
    {
        if (!action)
            throw ScriptError("somebody who picks something up is asked to do nothing");
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        ScriptObject* const now = stage ? ActionOf(m, *stage) : nullptr;
        const auto already = [&](const char16_t* cls) { return Is(m, *action, cls) && now && Is(m, *now, cls); };
        if (Is(m, *action, u"SHGame.PawnActionStartCloseCombat"))
            Over(m, state) = true;
        else if (Is(m, *action, u"SHGame.PawnActionDamage") || already(u"SHGame.PawnActionSwitchFlashLight"))
            return Finish(m, action), true;
        else if (already(u"SHGame.PawnActionSwapItem") || (Is(m, *action, u"SHGame.PawnActionAttackStandard") && Field<uint8_t>(m, *action, u"m_Type") == 0))
            return Finish(m, action, false), true;
        return false;
    }

    uint32_t PickUpForbids(ScriptMachine& m, ScriptObject& state) // 82BDDFB0
    {
        return (Field<bool>(m, state, u"bDisableLocomotionStyleChange") ? 9 : 1) | (Field<bool>(m, state, u"bDisableItemAdditiveAnimChange") ? kAdditions : 0);
    }

    bool PickUpMayBegin(ScriptMachine& m, ScriptObject& state, ScriptObject& action) // 82BDDC18
    {
        ScriptObject* above = StageAbove(m, *Field<ScriptObject*>(m, state, u"m_AnimStageNode"));
        if (Is(m, action, u"SHGame.PawnActionSwitchFlashLight"))
            return above != nullptr; // never with the whole body
        if (!above)
            return true;
        if (AboveDoes(m, *above, action))
            return false;
        for (; above; above = StageAbove(m, *above))
        {
            ScriptObject* now = Field<ScriptObject*>(m, *above, u"m_TransitionState");
            if (!now)
                now = Field<ScriptObject*>(m, *above, u"m_ActiveState");
            if (now && Is(m, *now, u"SHGame.AnimStatePickUp"))
                return false;
        }
        return true;
    }

    void SwapHearsNote(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& node)
    {
        const Whose who = WhoseIs(m, state);
        if (!who.stage)
            throw ScriptError("a state that is on no stage");
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionSwapItem");
        if (!action)
            return;
        // What put the first thing away stops
        int32_t stops = -1;
        if (ScriptObject* branch = BranchAbove(m, node, stops); branch && stops != -1)
            StopBelow(m, engine, *branch, stops, nullptr);

        // 82BDE178: and the other one comes, from the moment on at which its own animation says so
        ScriptObject *const tree = Tree(m, *who.stage), *const mesh = TitleMesh(m, who.mesh);
        Field<bool>(m, state, u"bDisableLocomotionStyleChange") = true;
        if (!who || !tree || !mesh)
            throw ScriptError("somebody changes things without animations for it");
        SetWeapon(m, engine, *mesh, NameOfThing(m, *who.person, Field<std::u16string>(m, *action, u"m_ItemID")), false);
        const int32_t child = ChildNamed(m, *tree, Named(m, u"Equip"), false);
        PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
        float from = 0.0f;
        for (ScriptObject* one : SequencesBelow(m, *tree, child))
        {
            constexpr uint8_t kSwapBegins = 25;
            if (!Field<ScriptObject*>(m, *one, u"AnimSeq"))
                SetSequence(m, engine, *one, Field<ScriptName>(m, *one, u"AnimSeqName"));
            const ScriptObject* const sequence = Field<ScriptObject*>(m, *one, u"AnimSeq");
            const float at = ToldAt(m, *one, kSwapBegins, 0.0f), length = sequence ? Field<float>(m, *Field<ScriptObject*>(m, *one, u"AnimSeq"), u"SequenceLength") : 0.0f;
            float part = double(length) > 0x1.5798ee2308c3ap-27 ? at / length : 0.0f;
            if (!(part > 0.0f))
                continue;
            // As far as it counts among the others
            const ScriptObject* below = one;
            for (ScriptObject* above = FirstAbove(m, *one); above && above != tree; below = above, above = FirstAbove(m, *above))
                if (Is(m, *above, u"Engine.AnimNodeBlendBase"))
                {
                    const Children all(m, *above);
                    float weight = 0.0f;
                    for (int32_t i = 0; i < all.Count(); i++)
                        if (all.Node(i) == below)
                            weight = std::max(weight, all.Weight(i));
                    part = weight * part;
                }
            from = part + from;
        }
        GoToPart(m, engine, *tree, child, from, true);
    }
}
