// SHGame.AnimStateAttack: a character that strikes, throws what it holds, and strikes again.
#include "character_parts.h"

#include "aims.h"
#include "animation_keys.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "character_states.h"
#include "player_camera.h"
#include "player_turn.h"
#include "poses.h"
#include "reach.h"
#include "scalar_math.h"
#include "weapon_animations.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        enum Type : uint8_t // SHGame.PawnActionAttackStandard.m_Type
        {
            kShot = 0, // which has no animation here
            kThrow = 2,
        };
        enum Told : uint8_t // moments of an animation, SHGame.AnimNotifySHInfo.Info
        {
            kTurnsFrom = 1,
            kTurnsUntil,
            kOver,        // another attack can begin as if nothing had been
            kGoesOnFrom,  // the next one of a chain may follow
            kGoesOnUntil,
            kChargesFrom,
            kChargesUntil,
            kShiftsFrom = 10, // the person comes as near to the other one as the blow needs
            kShiftsUntil,
        };
        enum Side : uint8_t // AttackAnimDirection
        {
            kRight = 1, // by up to 45 degrees
            kLeft,
            kFarRight,
            kFarLeft,
            kBackRight, // by more than 120
            kBackLeft,
        };
        constexpr uint32_t kLies = 11; // the state of a person
        constexpr double kLeast = 0x1.5798ee2308c3ap-27;

        ScriptObject* Standard(ScriptMachine& m, ScriptObject* action) { return As(m, action, u"SHGame.PawnActionAttackStandard"); }
        uint8_t TypeOf(ScriptMachine& m, ScriptObject& attack) { return Field<uint8_t>(m, attack, u"m_Type"); }
        ScriptObject*& NodeOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"ActiveSequenceNode"); }
        ScriptObject*& NextOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"NextAttackAction"); }
        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        ScriptObject* TreeOf(ScriptMachine& m, ScriptObject& stage) { return BranchNamed(m, stage, Named(m, u"Combat")); }
        float Now(ScriptMachine& m, ScriptObject& node) { return Field<float>(m, node, u"CurrentTime"); }

        // 82BACC80: what an animation says about the blow in it, or null
        ScriptObject* InfoOf(ScriptMachine& m, ScriptObject& node)
        {
            ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            if (!sequence)
                return nullptr;
            const ScriptArray& all = Field<ScriptArray>(m, *sequence, u"Notifies");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* one = As(m, InList(m, *sequence, u"Notifies", all, i).Get<ScriptObject*>(u"Notify"), u"SHGame.AnimNotifyAttackInfo"))
                    return one;
            return nullptr;
        }

        // An entry of one of a person's lists for each difficulty. 82BACD98, 82BACCF8
        float ByDifficulty(ScriptMachine& m, EngineState& engine, ScriptObject& person, const char16_t* list, float otherwise)
        {
            ScriptObject *const world = WorldInfo(engine), *const game = As(m, world ? Field<ScriptObject*>(m, *world, u"Game") : nullptr, u"SHGame.SHGameInfo");
            if (!game)
                return otherwise;
            const int32_t difficulty = GameDifficulty(m, engine, *game);
            const ScriptArray& all = Field<ScriptArray>(m, person, list);
            return difficulty < all.count ? reinterpret_cast<const float*>(all.data)[difficulty] : otherwise;
        }

        // 82BACE38: how fast somebody strikes, by how tired they are and how hard the game is
        float RateOfBlow(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& node, bool tires)
        {
            const float until = ToldAt(m, node, kChargesUntil, 0.0f), from = ToldAt(m, node, kGoesOnFrom, 0.0f), now = Now(m, node);
            if (now > until && now < from)
                return 1.0f;
            float rate = 1.0f;
            if (tires)
            {
                const float most = Field<float>(m, person, u"m_MaximalCombatStamina"), part = double(most) > kLeast ? Field<float>(m, person, u"m_CombatStamina") / most : 1.0f;
                rate = MulAdd(1.0f - part, Field<float>(m, person, u"MinCombatStaminaAnimRate"), Field<float>(m, person, u"MaxCombatStaminaAnimRate") * part);
            }
            ScriptObject* const info = InfoOf(m, node);
            if (!info || !Field<bool>(m, *info, u"bAllowAttackAnimRateChange"))
                return rate;
            return ByDifficulty(m, engine, person, u"AttackAnimRate", 1.0f) * rate;
        }
        void SetRateOfBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& attack, ScriptObject& node, bool tires)
        {
            const float coefficient = Field<float>(m, attack, u"m_AnimSpeedCoef");
            Field<float>(m, node, u"Rate") = RateOfBlow(m, engine, person, node, tires) * Field<float>(m, state, u"AfterHitAnimRate") * coefficient;
        }

        // ---- Directions ----

        Rotator Near(const Rotator& r) // 823438B8
        {
            const auto near = [](int32_t angle) { return int32_t(int16_t(uint16_t(uint32_t(angle)))); };
            return { near(r.pitch), near(r.yaw), near(r.roll) };
        }
        Rotator TurnedBy(const Rotator& r, float degrees) { return Near({ r.pitch, int32_t(uint32_t(r.yaw) + uint32_t(int32_t(degrees * 0x1.6c16c2p+7f))), r.roll }); }

        Side SideOf(ScriptMachine&, const Rotator& from, const Rotator& to) // 82BBEF78
        {
            const float angle = DegreesTo(from, to);
            if (!(std::fabs(angle) > 45.0f))
                return angle > 0.0f ? kRight : kLeft;
            if (angle > 0.0f)
                return angle > 120.0f ? kBackRight : kFarRight;
            return angle < -120.0f ? kBackLeft : kFarLeft;
        }
        bool IsAhead(uint8_t side) { return side == kRight || side == kLeft; }
        bool IsToTheRight(uint8_t side) { return side == kRight || side == kFarRight || side == kBackRight; }

        // 82BBF8D0: `from`, turned to where `to` points, but never by half a circle
        Rotator TurnedTo(const Rotator& from, const Rotator& to)
        {
            const float angle = DegreesTo(from, to);
            return TurnedBy(Near(from), angle < -178.0f ? -178.0f : angle < 178.0f ? angle : 178.0f);
        }
        Rotator TurnTowards(ScriptMachine& m, ScriptObject& person, const Vector& place)
        {
            const Vector& at = Field<Vector>(m, person, u"Location");
            return { 0, ToRotator({ place.x - at.x, place.y - at.y, place.z - at.z }).yaw, 0 };
        }

        struct Blows // two animations for one direction
        {
            const char16_t *to_left, *to_right; // the leg that the person stands on afterwards
            Vector way;                         // where the blow goes to, as the animation sees it
        };
        Blows BlowsTo(uint8_t side, bool from_left) // 82BBF018
        {
            switch (side)
            {
            case kFarRight:
                return from_left ? Blows{ u"AttackPlus90LeftToLeft", u"AttackPlus90LeftToRight", { 0, 1, 0 } } : Blows{ u"AttackPlus90RightToLeft", u"AttackPlus90RightToRight", { 0, 1, 0 } };
            case kFarLeft:
                return from_left ? Blows{ u"AttackMinus90LeftToLeft", u"AttackMinus90LeftToRight", { 0, -1, 0 } } : Blows{ u"AttackMinus90RightToLeft", u"AttackMinus90RightToRight", { 0, -1, 0 } };
            case kBackRight:
                return from_left ? Blows{ u"AttackPlus180LeftToLeft", u"AttackPlus180LeftToRight", { -1, 0, 0 } } : Blows{ u"AttackPlus180RightToLeft", u"AttackPlus180RightToRight", { -1, 0, 0 } };
            case kBackLeft:
                return from_left ? Blows{ u"AttackMinus180LeftToLeft", u"AttackMinus180LeftToRight", { -1, 0, 0 } } : Blows{ u"AttackMinus180RightToLeft", u"AttackMinus180RightToRight", { -1, 0, 0 } };
            default:
                return from_left ? Blows{ u"AttackForwardLeftToLeft", u"AttackForwardLeftToRight", { 1, 0, 0 } } : Blows{ u"AttackForwardRightToLeft", u"AttackForwardRightToRight", { 1, 0, 0 } };
            }
        }

        // ---- Animations ----

        ScriptName NameOfChild(ScriptMachine& m, ScriptObject& tree, int32_t child) { return InList(m, tree, u"Children", Field<ScriptArray>(m, tree, u"Children"), child).Get<ScriptName>(u"Name"); }

        // 82BC2978: an animation of one of two children, of the other one than the last time
        ScriptObject* ChooseBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, const char16_t* one, const char16_t* other)
        {
            const Children children(m, tree);
            ScriptObject* const stage = StageAbove(m, tree);
            const int32_t shows = stage && LastBranch(m, *stage) == &tree ? Field<int32_t>(m, tree, u"ActiveChildIndex") : -1;
            const auto is = [&](const char16_t* name) { return shows >= 0 && shows < children.Count() && NameOfChild(m, tree, shows) == Named(m, name); };
            const bool with_one = !is(one) && (is(other) || (m.random.Next() & 1));
            for (const char16_t* name : { with_one ? one : other, with_one ? other : one })
                if (ScriptObject* node = ChooseOne(m, engine, state, tree, ChildNamed(m, tree, Named(m, name), false), Choice::Strike))
                    return node;
            return nullptr;
        }
        int32_t PlayBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& tree, ScriptObject& node, bool loops)
        {
            const int32_t child = ChildOf(m, tree, node);
            PlayOnBranch(m, engine, tree, child, Field<float>(m, state, u"BlendTime"), false, false, false);
            PlayAnimation(m, engine, node, loops, 1.0f, 0.0f);
            return child;
        }

        // ---- The camera of a last blow ----

        ScriptObject* CombatCamera(ScriptMachine& m, ScriptObject& person)
        {
            ScriptObject* const camera = CameraOf(m, person);
            return camera ? As(m, ActiveMode(m, *camera), u"SHGame.CameraModeCombat") : nullptr;
        }
        const ScriptObject& UsualCamera(ScriptMachine& m) { return *m.DefaultObject(ClassObject(m, m.Program().Find(u"SHGame.CameraModeCombat"))); }

        void ShowLastBlow(ScriptMachine& m, ScriptObject& mode, ScriptObject& of) // its function 376, 82B4B328
        {
            ScriptObject& usual = const_cast<ScriptObject&>(UsualCamera(m));
            const auto value = [&](ScriptObject& o, const char16_t* name) -> float& { return Field<float>(m, o, name); };
            const auto look = [&] {
                const Vector& at = Field<Vector>(m, of, u"Location");
                ScriptObject* const body = As(m, &of, u"Engine.Pawn") ? Field<ScriptObject*>(m, of, u"CylinderComponent") : nullptr;
                Field<Vector>(m, mode, u"FinishAttackLocation") = { at.x, at.y, at.z - (body ? Field<float>(m, *body, u"CollisionHeight") : 0.0f) };
            };
            if (Field<bool>(m, mode, u"bEnableFinishAttackFOV"))
            {
                if (value(mode, u"bFinishAttackOn") != 0.0f)
                    return look();
                value(mode, u"bFinishAttackOn") = 1.0f; // the way back is not over yet
                value(mode, u"FinishAttackFOVTimeIn") = (1.0f - value(mode, u"FinishAttackFOVTimeOut") / value(usual, u"FinishAttackFOVTimeOut")) * value(usual, u"FinishAttackFOVTimeIn");
                return;
            }
            if (!(Field<bool>(m, mode, u"bEnableFinishAttackFOV") = Field<bool>(m, usual, u"bEnableFinishAttackFOV")))
                return;
            value(mode, u"bFinishAttackOn") = 1.0f;
            for (const char16_t* name : { u"FinishAttackFOVTimeIn", u"FinishAttackFOVTimeOut" })
                value(mode, name) = value(usual, name);
            look();
        }
        void LeaveLastBlow(ScriptMachine& m, ScriptObject& person) // 82BBED70 and its function 380, 82B4B4C0
        {
            ScriptObject* const mode = CombatCamera(m, person);
            if (!mode || !Field<bool>(m, *mode, u"bEnableFinishAttackFOV"))
                return;
            ScriptObject& usual = const_cast<ScriptObject&>(UsualCamera(m));
            Field<float>(m, *mode, u"bFinishAttackOn") = 0.0f;
            const float part = Field<float>(m, *mode, u"FinishAttackFOVTimeIn") / Field<float>(m, usual, u"FinishAttackFOVTimeIn");
            Field<float>(m, *mode, u"FinishAttackFOVTimeOut") = (1.0f - part) * Field<float>(m, usual, u"FinishAttackFOVTimeOut");
        }

        // ---- Beginning ----

        bool BeginThrow(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC1BB8
        {
            const Whose who = WhoseIs(m, state);
            ScriptObject* const attack = who ? Standard(m, ActionOf(m, *who.stage)) : nullptr;
            ScriptObject* const tree = attack ? TreeOf(m, *who.stage) : nullptr;
            ScriptObject* const node = tree ? ChooseBlow(m, engine, state, *tree, u"AttackThrow", u"AttackThrow") : nullptr;
            if (!node)
                return false;
            NodeOf(m, state) = node;
            Field<Rotator>(m, state, u"AttackRotation") = Field<Rotator>(m, state, u"TargetAttackRotation") = { 0, ToRotator(Field<Vector>(m, *attack, u"m_Direction")).yaw, 0 };
            Field<Vector>(m, state, u"AttackLocalDirection") = { 1, 0, 0 };
            Field<Rotator>(m, state, u"PawnStartRotation") = Field<Rotator>(m, *who.person, u"Rotation");
            Flag(m, state, u"bAttackAnimFinished") = false;
            PlayBlow(m, engine, state, *tree, *node, Field<bool>(m, *node, u"bLooping"));
            SetRateOfBlow(m, engine, state, *who.person, *attack, *node, true);
            Field<bool>(m, *attack, u"m_IsBeingProcessed") = true;
            if (Is(m, *node, u"OurGameAnim.AnimNodeCustomSequence")) // what is in the hand is not there any more before it is over
                Field<bool>(m, *node, u"bIgnoreAnimSetsUpdate") = true;
            return true;
        }

        // Whether the other one is near enough for a blow that ends the fight
        bool ReachesForLast(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& attack, ScriptObject& info, const Vector& ahead)
        {
            const Vector &way = Field<Vector>(m, state, u"AttackLocalDirection"), &reach = Field<Vector>(m, info, u"RelativeAttackTargetLocation");
            const Vector &at = Field<Vector>(m, person, u"Location"), &to = Field<Vector>(m, *Field<ScriptObject*>(m, attack, u"m_Target"), u"Location");
            const float usual = Field<float>(m, attack, u"m_AnimShiftCoef"), by = double(usual) > kLeast ? usual : 1.0f;
            const float reaches = MulAdd(reach.x, way.x, MulAdd(way.z, reach.z, way.y * reach.y)), far_away = MulAdd(ahead.y, to.y - at.y, MulAdd(ahead.x, to.x - at.x, ahead.z * (to.z - at.z)));
            const float gap = (-far_away >= 0.0f ? 0.0f : far_away) - (-reaches >= 0.0f ? 0.0f : reaches);
            const float most = ByDifficulty(m, engine, person, u"MaxAllowedFinishingAttackShift", 0.0f) * by;
            return gap < 0.0f || gap < most;
        }

        bool BeginBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC1DE0
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            ScriptObject* const attack = stage ? Standard(m, ActionOf(m, *stage)) : nullptr;
            if (!attack || Field<int32_t>(m, *attack, u"m_Status") == int32_t(ActionStatus::Failed))
                return false;
            const Whose who = WhoseIs(m, state);
            ScriptObject* const tree = who ? TreeOf(m, *stage) : nullptr;
            if (!tree)
                return false;
            ScriptObject& person = *who.person;
            LeaveLastBlow(m, person);
            const Rotator turned = Field<Rotator>(m, person, u"Rotation");
            const Rotator to = TurnedTo(turned, TurnTowards(m, person, AimOf(m, engine, *attack)));
            Field<Rotator>(m, state, u"AttackRotation") = Field<Rotator>(m, state, u"TargetAttackRotation") = to;
            Vector& way = Field<Vector>(m, state, u"AttackLocalDirection");
            bool &last = Flag(m, state, u"bIsFinishingAttack"), &smashes = Flag(m, state, u"bIsSmashAttack");
            const bool was_last = last;
            last = smashes = false;

            ScriptObject* node = nullptr;
            ScriptName to_left{};
            ScriptObject *const target = Field<ScriptObject*>(m, *attack, u"m_Target"), *const other = As(m, target, u"SHGame.SHPawn");
            if (other && (Field<bool>(m, *attack, u"m_Finishing") || HasPawnState(m, *other, kLies)))
            {
                node = ChooseBlow(m, engine, state, *tree, u"AttackFinish", u"AttackFinish");
                if (ScriptObject* info = node ? InfoOf(m, *node) : nullptr)
                {
                    way = { 1, 0, 0 };
                    Field<bool>(m, *attack, u"m_Finishing") = last = ReachesForLast(m, engine, state, person, *attack, *info, Ahead(to));
                    if (ScriptObject* mode = last ? CombatCamera(m, person) : nullptr)
                        ShowLastBlow(m, *mode, *other);
                }
            }
            else if (target && !other && Is(m, *target, u"SHGame.SmashableActor"))
            {
                node = ChooseBlow(m, engine, state, *tree, u"AttackSmash", u"AttackSmash");
                if (node)
                    way = { 1, 0, 0 }, smashes = true;
            }
            if (!last && !smashes)
            {
                const bool from_left = Flag(m, state, u"bFromLeftLeg") = !NodeOf(m, state) || was_last || Flag(m, state, u"bToLeftLeg");
                const Side side = SideOf(m, turned, to);
                Field<uint8_t>(m, state, u"AttackAnimDirection") = side;
                const Blows blows = BlowsTo(side, from_left);
                way = blows.way, to_left = Named(m, blows.to_left);
                node = ChooseBlow(m, engine, state, *tree, blows.to_left, blows.to_right);
            }
            if (!node)
                return false;
            NodeOf(m, state) = node;
            for (const char16_t* flag : { u"bNextAttackActionRefused", u"bAfterHit", u"bAttackUpdatePerformed", u"bAttackBlocked", u"bAttackAnimFinished" })
                Flag(m, state, flag) = false;
            Field<Rotator>(m, state, u"PawnStartRotation") = turned;
            Field<float>(m, state, u"AccumulatedAttackShift") = 0.0f, Field<float>(m, state, u"AfterHitAnimRate") = 1.0f;
            const int32_t child = PlayBlow(m, engine, state, *tree, *node, false);
            SetRateOfBlow(m, engine, state, person, *attack, *node, !last);
            Field<bool>(m, *attack, u"m_IsBeingProcessed") = true;
            Field<int32_t>(m, *attack, u"m_ChainCounter") = Field<int32_t>(m, state, u"AttackActionCounter")++;
            Flag(m, state, u"bToLeftLeg") = child != -1 && NameOfChild(m, *tree, child) == to_left;
            return true;
        }

        // 82BC23D0: the blow has only just begun, and the other one is somewhere else by now: another animation
        void ChangeBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            if (!NodeOf(m, state) || Flag(m, state, u"bIsFinishingAttack") || Flag(m, state, u"bIsSmashAttack"))
                return;
            const Whose who = WhoseIs(m, state);
            ScriptObject* const attack = who ? Standard(m, ActionOf(m, *who.stage)) : nullptr;
            ScriptObject* const tree = attack ? TreeOf(m, *who.stage) : nullptr;
            if (!tree)
                return;
            ScriptObject& person = *who.person;
            const Rotator turned = Field<Rotator>(m, person, u"Rotation"), to = TurnedTo(turned, TurnTowards(m, person, AimOf(m, engine, *attack)));
            uint8_t& now = Field<uint8_t>(m, state, u"AttackAnimDirection");
            const auto fits = [&](uint8_t side) { return side == now || (IsAhead(side) && IsAhead(now)); };
            const Side side = SideOf(m, turned, to);
            if (fits(SideOf(m, Field<Rotator>(m, state, u"PawnStartRotation"), to)) || fits(side))
                return;
            bool& left = Flag(m, state, u"bToLeftLeg");
            const Blows blows = BlowsTo(side, Flag(m, state, u"bFromLeftLeg"));
            const char16_t *const one = left ? blows.to_left : blows.to_right, *const other = left ? blows.to_right : blows.to_left; // 82BBF2B8
            ScriptObject* const node = ChooseBlow(m, engine, state, *tree, one, other);
            if (!node)
                return;
            const int32_t child = PlayBlow(m, engine, state, *tree, *node, false);
            SetRateOfBlow(m, engine, state, person, *attack, *node, !Flag(m, state, u"bIsFinishingAttack"));
            if (child != -1)
                left = (NameOfChild(m, *tree, child) == Named(m, one)) == left;
            now = side;
            Field<Rotator>(m, state, u"AttackRotation") = Field<Rotator>(m, state, u"TargetAttackRotation") = to;
            Field<Vector>(m, state, u"AttackLocalDirection") = blows.way;
            Field<Rotator>(m, state, u"PawnStartRotation") = turned;
            Flag(m, state, u"bAttackUpdatePerformed") = true, Flag(m, state, u"bAttackBlocked") = Flag(m, state, u"bAttackAnimFinished") = false;
            NodeOf(m, state) = node;
        }

        void Drops(ScriptMachine& m, EngineState& engine, const Whose& who) // the animations of an empty hand, if it is empty
        {
            if (ScriptObject* mesh = TitleMesh(m, who.mesh); mesh && !Held(m, *who.person))
                SetWeapon(m, engine, *mesh, {}, false);
        }

        // The next action of a chain takes the place of the one that is done.
        void GoOn(ScriptMachine& m, ScriptObject& stage, ScriptObject* next)
        {
            Finish(m, ActionOf(m, stage));
            if (next)
                Begin(m, stage, *next);
            else
                ActionOf(m, stage) = nullptr;
        }

        // 82BA2838: whether somebody whose blow an action is about is hit by this person too
        bool HitEachOther(ScriptMachine& m, ScriptObject& harm, ScriptObject* person)
        {
            ScriptObject* const other = person ? As(m, Inside(m, harm, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_Instigator"), u"SHGame.SHPawn") : nullptr;
            ScriptObject* const mesh = other ? As(m, Field<ScriptObject*>(m, *other, u"Mesh"), u"OurGameAnim.AnimSkelMeshComponent") : nullptr;
            const auto by_them = [&](ScriptObject* action) {
                ScriptObject* const one = As(m, action, u"SHGame.PawnActionDamage");
                return one && Inside(m, *one, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_Instigator") == person && !IsOver(m, *one);
            };
            for (ScriptObject* stage = mesh ? FirstStage(m, *mesh) : nullptr; stage; stage = StageBelow(m, *stage))
            {
                if (by_them(ActionOf(m, *stage)))
                    return true;
                const ScriptArray& queue = Field<ScriptArray>(m, *stage, u"m_ActionQueue");
                for (int32_t i = 0; i < queue.count; i++)
                    if (by_them(At(queue, i)))
                        return true;
            }
            return false;
        }

        bool Hits(ScriptMachine& m, ScriptObject* node) // 82BBF778: what is in the hand can hit something just now
        {
            ScriptObject* const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
            if (!sequence)
                return false;
            const ScriptArray& all = Field<ScriptArray>(m, *sequence, u"Notifies");
            const auto next = [&](int32_t from, std::initializer_list<uint8_t> kinds) {
                for (; from < all.count; from++)
                    if (ScriptObject* one = As(m, InList(m, *sequence, u"Notifies", all, from).Get<ScriptObject*>(u"Notify"), u"SHGame.SHInventoryAnimNotify"))
                        if (std::ranges::find(kinds, Field<uint8_t>(m, *one, u"m_ID")) != kinds.end())
                            break;
                return from;
            };
            const auto time = [&](int32_t i) { return InList(m, *sequence, u"Notifies", all, i).Get<float>(u"Time"); };
            const float now = Now(m, *node);
            const int32_t first = next(0, { 15, 16, 19, 20 });
            if (first >= all.count || now < time(first))
                return false;
            bool ends = false;
            for (int32_t i = next(first + 1, { 17, 21 }); i < all.count; i = next(i + 1, { 17, 21 }))
            {
                ends = true;
                if (now <= time(i))
                    return true;
            }
            return !ends;
        }

        // A blow that has just hit something stops for a moment.
        void Recover(ScriptMachine& m, ScriptObject& state, float seconds)
        {
            bool& slowed = Flag(m, state, u"bAfterHit");
            if (!slowed)
                return;
            float &rate = Field<float>(m, state, u"AfterHitAnimRate"), &holds = Field<float>(m, state, u"AfterHitAnimRateHoldTime"), &left = Field<float>(m, state, u"AfterHitAnimRateRecoveryTime");
            if (holds > 0.0f)
            {
                holds = holds - seconds;
                if (holds > 0.0f)
                    return;
                left = holds + left, holds = 0.0f;
            }
            if (seconds < left)
                rate = MulAdd(seconds / left, 1.0f - rate, rate), left = left - seconds;
            else
                rate = 1.0f, left = 0.0f, slowed = false;
        }

        // 82BBFB88, the part for an attack with an animation: false if it is over at once
        bool TickBlow(ScriptMachine& m, EngineState& engine, ScriptObject& state, const Whose& who, ScriptObject& attack, float seconds)
        {
            if (Field<bool>(m, attack, u"m_StoppedDueToCollision"))
            {
                Flag(m, state, u"bAttackFinished") = true;
                return false;
            }
            if (TypeOf(m, attack) == kThrow || TypeOf(m, attack) == kShot || !NodeOf(m, state))
                return true;
            if (!Flag(m, state, u"bAttackUpdatePerformed") && Now(m, *NodeOf(m, state)) < Field<float>(m, *who.person, u"MaxTimeToChangeAttack"))
                ChangeBlow(m, engine, state);
            Recover(m, state, seconds);
            ScriptObject& node = *NodeOf(m, state);
            const float coefficient = Field<float>(m, attack, u"m_AnimSpeedCoef");
            float rate = RateOfBlow(m, engine, *who.person, node, true) * Field<float>(m, state, u"AfterHitAnimRate") * coefficient;
            if (!Flag(m, state, u"bAttackReleased")) // the longer the button is held, the slower
            {
                float& charge = Field<float>(m, attack, u"m_PowerAttackCharge");
                const float now = Now(m, node), until = ToldAt(m, node, kChargesUntil, 0.4f), from = ToldAt(m, node, kChargesFrom, 0.0f);
                ScriptObject* const info = InfoOf(m, node);
                if (now > until)
                {
                    const float after = info ? Field<float>(m, *info, u"MaximumAfterChargeSpeedRate") : 1.1f;
                    charge = 1.0f, rate = (info && 1.0f - after >= 0.0f ? 1.0f : after) * rate;
                }
                else if (now < from)
                    charge = 0.0f;
                else
                {
                    const float slowest = info ? Field<float>(m, *info, u"MaximumChargeSpeedRate") : 0.1f;
                    charge = now / until;
                    rate = MulAdd((!info || 1.0f - slowest >= 0.0f ? slowest : 1.0f) - 1.0f, charge, 1.0f) * rate;
                }
            }
            Field<float>(m, node, u"Rate") = rate;
            if (ScriptObject* next = NextOf(m, state); next && !(Now(m, node) < ToldAt(m, node, kGoesOnFrom, 0.0f)))
            {
                GoOn(m, *who.stage, next);
                NextOf(m, state) = nullptr;
                BeginBlow(m, engine, state);
            }
            return true;
        }

        // ---- Where the animation takes the person ----

        BoneAtom RootAt(ScriptMachine& m, ScriptObject& mesh, ScriptObject& sequence, float seconds) // 826FFC70
        {
            if (Field<bool>(m, mesh, u"bUseRawData"))
                throw NotWritten("an attack with an animation that is not compressed");
            return AnimationKeys(m, sequence).At(0, seconds, false);
        }
        float AngleBetween(const Quaternion& from, const Quaternion& to)
        {
            float angle = 0.0f;
            ToAxis(Turned(to, { -from.x, -from.y, -from.z, from.w }), angle);
            return angle;
        }

        // The person comes nearer to the other one, or goes back, until the animation hits: how far to go in this frame.
        float Shift(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& attack, float gap, float left, float seconds, const Vector& ahead, const Vector& move)
        {
            const float part = seconds < left ? seconds / left : 1.0f;
            if (Flag(m, state, u"bIsSmashAttack"))
                return part * gap;
            const bool last = Flag(m, state, u"bIsFinishingAttack");
            const float usual = Field<float>(m, attack, u"m_AnimShiftCoef"), by = double(usual) > kLeast ? usual : 1.0f;
            const float most = ByDifficulty(m, engine, person, last ? u"MaxAllowedFinishingAttackShift" : u"MaxAllowedAttackShift", 0.0f) * by;
            if (gap > 0.0f)
                gap = gap - most >= 0.0f ? most : gap;
            else
                gap = gap + most >= 0.0f ? gap : -most;
            float shift = part * gap;
            float& so_far = Field<float>(m, state, u"AccumulatedAttackShift");
            so_far = so_far + shift;
            if (so_far > most)
                shift = shift - (so_far - most), so_far = most;
            if (!last && !(shift >= 0.0f)) // not backwards
            {
                const float goes = MulAdd(move.x, ahead.x, MulAdd(move.z, ahead.z, move.y * ahead.y)), back = -(-goes >= 0.0f ? 0.0f : goes);
                shift = shift >= back ? shift : back;
            }
            return shift;
        }

        // Somebody who throws something keeps away from what is before them: how far to go in this frame.
        Vector StepBack(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& node)
        {
            constexpr uint8_t kLeavesHand = 6;
            constexpr float kFar = 200.0f, kNear = 150.0f;
            ScriptObject& sequence = *Field<ScriptObject*>(m, node, u"AnimSeq");
            const ScriptArray& all = Field<ScriptArray>(m, sequence, u"Notifies");
            float time = 0.0f;
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* one = As(m, InList(m, sequence, u"Notifies", all, i).Get<ScriptObject*>(u"Notify"), u"SHGame.SHInventoryAnimNotify"); one && Field<uint8_t>(m, *one, u"m_ID") == kLeavesHand)
                {
                    time = InList(m, sequence, u"Notifies", all, i).Get<float>(u"Time");
                    break;
                }
            for (const float rate : { Field<float>(m, sequence, u"RateScale"), Field<float>(m, node, u"Rate") })
                if (double(rate) > kLeast)
                    time = time / rate;
            if (!(time > 0.0f) || !(Field<float>(m, node, u"PreviousTime") < time))
                return {};
            const float left = (time - Now(m, node)) / time, part = 1.0f - (left < 0.0f ? 0.0f : left < 1.0f ? left : 1.0f);

            ScriptObject& body = *Field<ScriptObject*>(m, person, u"CylinderComponent");
            const float height = Field<float>(m, body, u"CollisionHeight"), radius = Field<float>(m, body, u"CollisionRadius");
            const Vector extent{ radius, radius, height * 0.5f }, at = Field<Vector>(m, person, u"Location"), from{ at.x, at.y, height * 0.5f + at.z }, way = Ahead(Field<Rotator>(m, person, u"Rotation"));
            const Vector to{ way.x * kFar + from.x, way.y * kFar + from.y, way.z * kFar + from.z };
            for (const LineHit& hit : WorldHits(m, engine, &person, from, to, extent, 8351)) // 82C217D0
            {
                if (hit.actor && !Stops(m, person, *hit.actor, hit.component))
                    continue;
                const Vector &n = hit.normal, wall{ (to.x - from.x) * hit.time + from.x - n.x * extent.x, (to.y - from.y) * hit.time + from.y - n.y * extent.y, (to.z - from.z) * hit.time + from.z - n.z * extent.z };
                const float distance = MulAdd(at.x - wall.x, n.x, MulAdd(at.y - wall.y, n.y, (at.z - wall.z) * n.z));
                ScriptObject* const info = InfoOf(m, node);
                const float least = info ? Field<float>(m, *info, u"MinAllowedThrowDistance") : kNear;
                if (!(distance < least))
                    return {};
                const float by = (least - distance) * part;
                return { by * n.x, n.y * by, n.z * by };
            }
            return {};
        }
    }

    void EnterAttack(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC0DF0
    {
        Flag(m, state, u"bAttackFinished") = true;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        for (const char16_t* flag : { u"bNextAttackActionRefused", u"bWeaponLost", u"bAttackReleased", u"bAttackAnimFinished", u"bIsFinishingAttack", u"bIsSmashAttack", u"bAfterHit", u"bAttackUpdatePerformed", u"bAttackBlocked" })
            Flag(m, state, flag) = false;
        Flag(m, state, u"bFromLeftLeg") = Flag(m, state, u"bToLeftLeg") = true;
        NextOf(m, state) = NodeOf(m, state) = nullptr;
        Field<int32_t>(m, state, u"AttackActionCounter") = 0;
        Field<Rotator>(m, state, u"AttackRotation") = Field<Rotator>(m, state, u"TargetAttackRotation") = Field<Rotator>(m, *who.person, u"Rotation");
        Field<Vector>(m, state, u"AttackLocalDirection") = { 1, 0, 0 };
        Field<uint8_t>(m, state, u"AttackAnimDirection") = 0;
        Field<float>(m, state, u"AfterHitAnimRate") = 1.0f, Field<float>(m, state, u"AfterThrowWaitTime") = 0.0f;
        ScriptObject* const action = ActionOf(m, *who.stage);
        ScriptObject* const attack = action && !IsOver(m, *action) ? Standard(m, action) : nullptr;
        if (!attack || TypeOf(m, *attack) == kShot || !(TypeOf(m, *attack) == kThrow ? BeginThrow(m, engine, state) : BeginBlow(m, engine, state)))
            return;
        Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0, Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 2;
        if (ScriptObject* mesh = TitleMesh(m, who.mesh))
            StopLooking(m, *mesh);
        Flag(m, state, u"bAttackFinished") = false;
    }

    void TickAttack(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BBFB88
    {
        const Whose who = WhoseIs(m, state);
        if (!who || Falls(m, engine, *who.person))
            return;
        if (ScriptObject* node = Flag(m, state, u"bAttackBlocked") ? NodeOf(m, state) : nullptr) // the blow bounces off: a little further, and back
        {
            float &further = Field<float>(m, state, u"BlockPlayForwardTime"), &back = Field<float>(m, state, u"BlockPlayBackwardTime"), &rate = Field<float>(m, *node, u"Rate");
            if (!(further < seconds))
            {
                rate = std::fabs(Field<float>(m, state, u"BlockPlayForwardRate")), further = further - seconds;
                return;
            }
            further = 0.0f;
            if (!(back < seconds))
            {
                rate = -std::fabs(Field<float>(m, state, u"BlockPlayBackwardRate")), back = back - seconds;
                return;
            }
            rate = 1.0f;
            StopAnimation(m, *node);
            Flag(m, state, u"bAttackFinished") = true;
            return;
        }
        if (ScriptObject* attack = Standard(m, ActionOf(m, *who.stage)); attack && !TickBlow(m, engine, state, who, *attack, seconds))
            return;
        if (float& waits = Field<float>(m, state, u"AfterThrowWaitTime"); waits > 0.0f)
        {
            if (waits > seconds)
                waits = waits - seconds;
            else
                Flag(m, state, u"bAttackFinished") = true;
        }
        else if (Flag(m, state, u"bAttackAnimFinished") && !NextOf(m, state)) // who wants to go does not wait for the end
            if (const Vector& wish = Field<Vector>(m, *who.person, u"InputMove"); MulAdd(wish.z, wish.z, MulAdd(wish.x, wish.x, wish.y * wish.y)) > 0x1.47ae16p-5f)
                Flag(m, state, u"bAttackFinished") = true, Flag(m, state, u"bAttackAnimFinished") = false;
        Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = Field<uint8_t>(m, *who.mesh, u"PreviousRMM") = 2;
    }

    void MoveByAttack(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BC0028
    {
        const Whose who = WhoseIs(m, state);
        ScriptObject *const node = who ? NodeOf(m, state) : nullptr, *const sequence = node ? Field<ScriptObject*>(m, *node, u"AnimSeq") : nullptr;
        if (!sequence)
            return;
        ScriptObject &person = *who.person, &mesh = *who.mesh;
        Field<uint8_t>(m, mesh, u"RootMotionMode") = Field<uint8_t>(m, mesh, u"PreviousRMM") = 3;
        if (Flag(m, state, u"bAttackBlocked"))
            return;
        Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = 0;
        const Members moves = Inside(m, mesh, u"RootMotionDelta");
        moves.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 };
        ScriptObject* const attack = Standard(m, ActionOf(m, *who.stage));
        if (!attack)
            return;
        const uint8_t type = TypeOf(m, *attack);

        // To where it goes now, as long as that is still ahead
        const Rotator start = Field<Rotator>(m, state, u"PawnStartRotation");
        Rotator &target = Field<Rotator>(m, state, u"TargetAttackRotation"), &turn = Field<Rotator>(m, state, u"AttackRotation"), to = target;
        uint8_t& side = Field<uint8_t>(m, state, u"AttackAnimDirection");
        const auto same = [](const Rotator& a, const Rotator& b) { return a.pitch == b.pitch && a.yaw == b.yaw && a.roll == b.roll; };
        if (type == kThrow)
            to = { 0, ToRotator(Field<Vector>(m, *attack, u"m_Direction")).yaw, 0 };
        else
        {
            const Vector place = AimOf(m, engine, *attack), &at = Field<Vector>(m, person, u"Location");
            const Vector way{ place.x - at.x, place.y - at.y, 0.0f };
            if (double(MulAdd(way.x, way.x, way.y * way.y)) > kLeast)
                to = TurnedTo(start, ToRotator(way));
        }
        if (!same(to, target))
        {
            const Side there = SideOf(m, start, to);
            if (type == kThrow || (IsAhead(side) && IsAhead(there)) || (IsToTheRight(side) && IsToTheRight(there)))
                target = to;
        }
        turn = BetweenTurns(turn, target, seconds < 0.2f ? seconds * 5.0f : 1.0f);
        side = SideOf(m, start, turn);

        const float now = Now(m, *node), earlier = Field<float>(m, *node, u"PreviousTime");
        const BoneAtom before = RootAt(m, mesh, *sequence, earlier), root = RootAt(m, mesh, *sequence, now);
        const float from = ToldAt(m, *node, kTurnsFrom, 0.0f), until = ToldAt(m, *node, kTurnsUntil, from + 0.25f);
        const bool last = Flag(m, state, u"bIsFinishingAttack"), smashes = Flag(m, state, u"bIsSmashAttack");
        if (now > from && earlier < until) // as the animation turns
        {
            const BoneAtom first = RootAt(m, mesh, *sequence, from);
            const float whole = AngleBetween(first.turn, RootAt(m, mesh, *sequence, until).turn), part = AngleBetween(first.turn, root.turn);
            const float done = double(whole) > kLeast ? part / whole : (now - from) / (until - from);
            TurnTo(m, engine, person, BetweenTurns(start, turn, done < 0.0f ? 0.0f : done < 1.0f ? done : 1.0f));
        }
        else if (const float follows = Field<float>(m, state, u"TargetFollowRotationRate"); now > from && !last && !smashes && type != kShot && type != kThrow && double(follows) > kLittle)
        {
            const Rotator turned = Field<Rotator>(m, person, u"Rotation");
            const float angle = DegreesTo(turned, to), time = std::fabs(angle) / follows;
            TurnTo(m, engine, person, TurnedBy(turned, (seconds < time ? seconds / time : 1.0f) * angle));
        }

        // What the root bone does along the blow leads there.
        const Vector ahead = Ahead(turn), way = Field<Vector>(m, state, u"AttackLocalDirection");
        const float x = root.place.x - before.place.x, y = root.place.y - before.place.y, z = root.place.z - before.place.z;
        const float aside = MulAdd(z, 0.0f, MulAdd(x, -way.y, y * way.x)), along = MulAdd(z, way.z, MulAdd(way.x, x, y * way.y));
        Vector move{ along * ahead.x + -ahead.y * aside, along * ahead.y + aside * ahead.x, ahead.z * along + aside * 0.0f + z };
        if (Field<ScriptObject*>(m, *attack, u"m_Target") && type != kShot && type != kThrow)
        {
            const float begins = ToldAt(m, *node, kShiftsFrom, 0.0f), ends = ToldAt(m, *node, kShiftsUntil, 0.0f);
            if (ScriptObject* info = !(now < begins) && !(earlier > ends) ? InfoOf(m, *node) : nullptr)
            {
                const Vector &reach = Field<Vector>(m, *info, u"RelativeAttackTargetLocation"), &at = Field<Vector>(m, person, u"Location");
                const float reaches = MulAdd(reach.y - root.place.y, way.y, MulAdd(way.x, reach.x - root.place.x, (reach.z - root.place.z) * way.z)) + Field<float>(m, *attack, u"m_WpnReachDiff");
                const Vector place = AimOf(m, engine, *attack);
                const float far_away = MulAdd(place.x - at.x, ahead.x, MulAdd(place.z - at.z, ahead.z, (place.y - at.y) * ahead.y));
                const float left = -(ends - now) >= 0.0f ? 0.0f : ends - now;
                const float shift = Shift(m, engine, state, person, *attack, far_away - (-reaches >= 0.0f ? 0.0f : reaches), left, seconds, ahead, move);
                move = { shift * ahead.x + move.x, shift * ahead.y + move.y, ahead.z * shift + move.z };
            }
        }
        if (type == kThrow)
        {
            const Vector back = StepBack(m, engine, person, *node);
            move = { back.x + move.x, back.y + move.y, back.z + move.z };
        }
        moves.Get<Vector>(u"Translation") = move;
    }

    void LeaveAttack(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BC0F90
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        if (ScriptObject* action = ActionOf(m, *who.stage); action && !IsOver(m, *action))
            Finish(m, action);
        Finish(m, NextOf(m, state), false);
        LeaveLastBlow(m, *who.person);
        if (ScriptObject* node = As(m, NodeOf(m, state), u"OurGameAnim.AnimNodeCustomSequence"))
            if (bool& keeps = Field<bool>(m, *node, u"bIgnoreAnimSetsUpdate"); keeps)
            {
                keeps = false;
                SetSequence(m, engine, *node, Field<ScriptName>(m, *node, u"AnimSeqName"));
            }
        Field<Vector>(m, *who.person, u"Velocity") = Field<Vector>(m, *who.person, u"Acceleration") = {};
        if (ScriptObject* attack = Standard(m, ActionOf(m, *who.stage)); attack && TypeOf(m, *attack) == kThrow && Flag(m, state, u"bWeaponLost"))
            Drops(m, engine, who);
    }

    void AttackHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject&, ScriptObject& branch, ScriptObject& node) // 82BC1178
    {
        if (!(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"Combat")) || &node != NodeOf(m, state))
            return;
        ScriptObject& stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        const Whose who = WhoseIs(m, state);
        ScriptObject* const attack = Standard(m, ActionOf(m, stage));
        if (attack && Field<bool>(m, *attack, u"m_Finishing") && who)
            LeaveLastBlow(m, *who.person);
        if (ScriptObject* next = NextOf(m, state))
        {
            GoOn(m, stage, next);
            NextOf(m, state) = nullptr;
            const bool released = Flag(m, state, u"bAttackReleased");
            EnterAttack(m, engine, state);
            Flag(m, state, u"bAttackReleased") = released;
            return;
        }
        if (attack && TypeOf(m, *attack) == kThrow && Flag(m, state, u"bWeaponLost") && who && TitleMesh(m, who.mesh) && !Held(m, *who.person)) // 82BC2880
        {
            Drops(m, engine, who);
            Field<float>(m, state, u"AfterThrowWaitTime") = 0.4f;
        }
        else
            Flag(m, state, u"bAttackFinished") = true;
    }

    bool AttackTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* given) // 82BC1300
    {
        if (!given)
            throw ScriptError("somebody who attacks is asked to do nothing");
        ScriptObject &action = *given, *const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode"), *const node = NodeOf(m, state);
        const auto is = [&](std::initializer_list<const char16_t*> kinds) { return std::ranges::any_of(kinds, [&](const char16_t* cls) { return Is(m, action, cls); }); };
        const auto fails = [&] { return Finish(m, &action, false), true; };
        const auto done = [&] { return Finish(m, &action), true; };
        const auto ends = [&] { return Flag(m, state, u"bAttackFinished") = true, false; };
        const auto now_done = [&]() -> ScriptObject* { return stage ? ActionOf(m, *stage) : nullptr; };
        if (is({ u"SHGame.PawnActionAttack" })) // the next one of a chain, if it comes at the right moment
        {
            ScriptObject *const person = WhoseIs(m, state).person, *const attack = Standard(m, &action);
            if (!person || Flag(m, state, u"bAttackBlocked") || !attack || !node || TypeOf(m, *attack) == kThrow || TypeOf(m, *attack) == kShot || Flag(m, state, u"bWeaponLost"))
                return fails();
            ScriptObject* const sequence = Field<ScriptObject*>(m, *node, u"AnimSeq");
            const float now = Now(m, *node), from = ToldAt(m, *node, kGoesOnFrom, 0.0f), until = ToldAt(m, *node, kGoesOnUntil, 0.0f);
            const float over = ToldAt(m, *node, kOver, sequence ? Field<float>(m, *sequence, u"SequenceLength") : 0.0f);
            const float shift = from - Field<float>(m, *person, u"AcceptAttackTimeShift"), early = !(shift >= 0.0f) ? 0.0f : shift < from ? shift : from;
            ScriptObject*& next = NextOf(m, state);
            if (!(now < over))
            {
                Finish(m, next, false);
                GoOn(m, *stage, &action);
                EnterAttack(m, engine, state);
                return true;
            }
            if (Flag(m, state, u"bNextAttackActionRefused"))
                return fails();
            if (now < early)
                return Flag(m, state, u"bNextAttackActionRefused") = true, fails();
            if (now < from)
            {
                Finish(m, next, false);
                next = &action;
                return true;
            }
            if (!(now < until))
                return fails();
            Finish(m, next, false);
            next = nullptr;
            GoOn(m, *stage, &action);
            BeginBlow(m, engine, state);
            Flag(m, state, u"bAttackReleased") = false;
            return true;
        }
        if (is({ u"SHGame.PawnActionDamage" }))
        {
            if (HitEachOther(m, action, WhoseIs(m, state, u"Engine.Pawn").person) || Hits(m, node))
                return done();
            Finish(m, now_done(), false);
            return ends();
        }
        if (is({ u"SHGame.PawnActionStartStun", u"SHGame.PawnActionStartCloseCombat" }))
            return ends();
        if (is({ u"SHGame.PawnActionWeaponChanged" }))
        {
            Finish(m, NextOf(m, state), false);
            NextOf(m, state) = nullptr;
            bool& lost = Flag(m, state, u"bWeaponLost");
            if (ScriptObject* attack = Field<ScriptObject*>(m, action, u"m_Weapon") ? nullptr : Standard(m, now_done()))
            {
                if (TypeOf(m, *attack) == kThrow)
                    return lost = true, done();
                if (node && !lost)
                    Field<float>(m, *node, u"Rate") = Field<float>(m, *node, u"Rate") * 1.3f;
            }
            lost = true;
            return false;
        }
        if (is({ u"SHGame.PawnActionAttackReleased" }))
        {
            Flag(m, state, u"bAttackReleased") = true;
            Finish(m, &action);
            ScriptObject *const person = WhoseIs(m, state).person, *const attack = Standard(m, now_done());
            if (attack && node && person)
            {
                const float part = Now(m, *node) / ToldAt(m, *node, kChargesUntil, 0.4f);
                ScriptObject* const info = InfoOf(m, *node);
                const float told = info ? Field<float>(m, *info, u"MaximumAfterChargeSpeedRate") : 1.1f, most = info && 1.0f - told >= 0.0f ? 1.0f : told;
                const float rate = MulAdd(1.0f - part >= 0.0f ? part : 1.0f, most - 1.0f, 1.0f);
                Field<float>(m, *node, u"Rate") = RateOfBlow(m, engine, *person, *node, true) * rate * Field<float>(m, state, u"AfterHitAnimRate") * Field<float>(m, *attack, u"m_AnimSpeedCoef");
            }
            return true;
        }
        if (is({ u"SHGame.PawnActionHit" }))
        {
            ScriptObject* const person = Flag(m, state, u"bIsFinishingAttack") || Flag(m, state, u"bIsSmashAttack") ? nullptr : WhoseIs(m, state).person;
            if (person && Field<bool>(m, *person, u"bAfterHitInAttack"))
            {
                Flag(m, state, u"bAfterHit") = true;
                for (const char16_t* one : { u"AfterHitAnimRate", u"AfterHitAnimRateHoldTime", u"AfterHitAnimRateRecoveryTime" })
                    Field<float>(m, state, one) = Field<float>(m, *person, one);
            }
            return done();
        }
        if (is({ u"SHGame.PawnActionBlocked" }))
        {
            Flag(m, state, u"bAttackBlocked") = true;
            ScriptObject& usual = *m.DefaultObject(ClassObject(m, state.type->id));
            for (const char16_t* time : { u"BlockPlayForwardTime", u"BlockPlayBackwardTime" })
                Field<float>(m, state, time) = Field<float>(m, usual, time);
            return done();
        }
        if (is({ u"SHGame.PawnActionBlockStart", u"SHGame.PawnActionFall" }))
            return ends();
        if (is({ u"SHGame.PawnActionSetLocomotionStyle" }))
        {
            ScriptObject* const style = Field<ScriptObject*>(m, action, u"Style");
            if (style && style == ClassObject(m, m.Program().Find(u"SHGame.LocomotionStyleBlock")))
                if (ScriptObject* attack = Standard(m, now_done()); !attack || (TypeOf(m, *attack) != kShot && TypeOf(m, *attack) != kThrow))
                {
                    Finish(m, now_done(), false);
                    Flag(m, state, u"bAttackFinished") = true;
                }
            if (ScriptObject* mesh = stage ? TitleMesh(m, Field<ScriptObject*>(m, *stage, u"SkelComponent")) : nullptr)
                SetStyle(m, engine, *mesh, style);
            return done();
        }
        if (is({ u"SHGame.PawnActionActionPointUse" }))
            return ends();
        // 82BBEDE0: the hands are not free; anything else waits for the end
        if (is({ u"SHGame.PawnActionEquip", u"SHGame.PawnActionEquipInstant", u"SHGame.PawnActionUnequip", u"SHGame.PawnActionUnequipInstant", u"SHGame.PawnActionSwapItem", u"SHGame.PawnActionDrop", u"SHGame.PawnActionGadgetUse",
                 u"SHGame.PawnActionSwitchFlashLight" }))
            return fails();
        return false;
    }

    bool AttackMayBegin(ScriptMachine& m, ScriptObject& action) // 82BC12C0
    {
        ScriptObject* const attack = Standard(m, &action);
        return !attack || TypeOf(m, *attack) != kShot;
    }
}
