// A person who uses something in the level: SHGame.AnimStateActionPoint. They go to the place where it begins, or slide there, and turn as it needs them,
// and then an animation shows them doing it; things in the level may move together with them. Some of it takes as long as the player goes on with it
// (PawnActionStartProgress, PawnActionSetProgress).

#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_poses.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "character_states.h"
#include "components.h"
#include "doors.h"
#include "mind_body.h"
#include "player_camera.h"
#include "poses.h"
#include "sequences.h"
#include "teleport.h"
#include "text.h"
#include "things_used.h"
#include "tree_copies.h"
#include "weapon_animations.h"

#include <cmath>
#include <cstdlib>
#include <string>
#include <tuple>
#include <vector>

namespace Native::Persons
{
    using namespace Steps;

    namespace
    {
        enum Phase : uint8_t // InternalState
        {
            kGoesOn,
            kDone,      // the animation is over
            kSucceeded, // what took a while is over, and at its end
            kFailed,    // or back at its beginning
        };
        enum Progress : uint8_t // AnimProgressType
        {
            kBlends,     // between two animations that repeat
            kBlendsOnce, // between two that do not
            kPlays,      // one, faster or slower
            kRepeats,
        };
        enum Attachment : uint8_t
        {
            kFree,
            kThingToPerson,
            kPersonToThing,
        };
        constexpr uint8_t kNoPhysics = 0, kWalks = 1, kIgnores = 2, kMoves = 3; // Physics; what the root bone does to the person
        constexpr float kTurnTime = 0.3f;

        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        bool& Over(ScriptMachine& m, ScriptObject& state) { return Flag(m, state, u"bTransitionFinished"); }
        uint8_t& PhaseOf(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"InternalState"); }
        float& TimeToGo(ScriptMachine& m, ScriptObject& state) { return Field<float>(m, state, u"MoveTime2Go"); }
        Members TurnOf(ScriptMachine& m, ScriptObject& state) { return Inside(m, state, u"APTurnInfo"); }
        ScriptObject& StageOf(ScriptMachine& m, ScriptObject& state)
        {
            ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (!stage)
                throw ScriptError("something is used without a stage");
            return *stage;
        }
        ScriptObject& NeededTitleMesh(ScriptMachine& m, const Whose& who)
        {
            ScriptObject* const mesh = TitleMesh(m, who.mesh);
            if (!mesh)
                throw ScriptError("somebody without a body of the title uses something");
            return *mesh;
        }
        ScriptObject* Using(ScriptMachine& m, ScriptObject& state) { return As(m, ActionOf(m, StageOf(m, state)), u"SHGame.PawnActionActionPointUse"); }
        ScriptObject* Progressing(ScriptMachine& m, ScriptObject& state) { return As(m, ActionOf(m, StageOf(m, state)), u"SHGame.PawnActionStartProgress"); }
        Rotator Near(const Rotator& r) // 823438B8: each angle within half a turn of 0
        {
            const auto one = [](int32_t a) { return int32_t(int16_t(uint16_t(uint32_t(a)))); };
            return { one(r.pitch), one(r.yaw), one(r.roll) };
        }
        bool Has(ScriptMachine& m, ScriptObject& action, const char16_t* name) { return !(Field<ScriptName>(m, action, name) == ScriptName{}); }

        // ---- The things that move together with the person ----

        std::vector<ScriptObject*> Others(ScriptMachine& m, ScriptObject& state)
        {
            const ScriptArray& all = Field<ScriptArray>(m, state, u"OtherMeshes");
            std::vector<ScriptObject*> found;
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* one = At(all, i))
                    found.push_back(one);
            return found;
        }

        void LetThemGo(ScriptMachine& m, ScriptObject& state) // 82BBECA8
        {
            ScriptObject* const mesh = TitleMesh(m, Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent"));
            if (mesh)
                for (ScriptObject* one : Others(m, state))
                {
                    ScriptArray& together = Field<ScriptArray>(m, *mesh, u"MeshesToTick"); // 82BADFE8
                    bool found = false;
                    for (int32_t i = together.count; i-- > 0;)
                        if (At(together, i) == one)
                            RemoveFromArray(ElementOf(m, *mesh, u"MeshesToTick"), together, i, 1), found = true;
                    if (found)
                    {
                        Field<bool>(m, *one, u"bStopAnimate") = false;
                        if (ScriptObject* title = TitleMesh(m, one))
                            Field<bool>(m, *title, u"bTickedFromOtherMeshComp") = false;
                    }
                    // An SHGame.SHSkeletalMeshActor would hear of it here (function 912), but does nothing then
                }
            ResizeArray(ElementOf(m, state, u"OtherMeshes"), Field<ScriptArray>(m, state, u"OtherMeshes"), 0);
        }

        // Function 908 of a thing with bones, 82C329C8: it needs a tree for what comes now.
        void PrepareThing(ScriptMachine& m, EngineState& engine, ScriptObject& thing)
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, thing, u"SkeletalMeshComponent");
            if (!mesh)
                throw ScriptError("a thing with bones, but without a mesh");
            ScriptObject* const tree = Field<ScriptObject*>(m, *mesh, u"Animations");
            if (tree && Is(m, *tree, u"OurGameAnim.CustomAnimTree"))
                return;
            if (ScriptObject*& before = Field<ScriptObject*>(m, thing, u"AnimSeqNode"); !before)
                before = As(m, tree, u"Engine.AnimNodeSequence");
            if (Field<ScriptObject*>(m, thing, u"AnimTree"))
                throw NotWritten("a thing with bones that gets its tree back");
            if (ScriptObject* pattern = Field<ScriptObject*>(m, *mesh, u"AnimTreeTemplate"); pattern && Is(m, *pattern, u"OurGameAnim.CustomAnimTree"))
                GiveTree(m, engine, *mesh, pattern);
        }

        void TakeAlong(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& action) // 82BBEBD8
        {
            ScriptObject* const mesh = TitleMesh(m, Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent"));
            const ScriptArray& all = Field<ScriptArray>(m, action, u"OtherMeshes");
            for (int32_t i = 0; mesh && i < all.count; i++)
            {
                ScriptObject* const one = As(m, At(all, i), u"OurGameAnim.AnimSkelMeshComponent");
                const auto holds = [&](ScriptObject& o, const char16_t* list) {
                    const ScriptArray& those = Field<ScriptArray>(m, o, list);
                    for (int32_t k = 0; k < those.count; k++)
                        if (At(those, k) == one)
                            return true;
                    return false;
                };
                if (!one || holds(state, u"OtherMeshes"))
                    continue;
                Append(m, state, u"OtherMeshes", one);
                if (!holds(*mesh, u"MeshesToTick")) // 82BADF60
                {
                    Append(m, *mesh, u"MeshesToTick", one);
                    Field<bool>(m, *one, u"bStopAnimate") = true;
                    if (ScriptObject* title = TitleMesh(m, one))
                        Field<bool>(m, *title, u"bTickedFromOtherMeshComp") = true;
                }
                if (ScriptObject* thing = As(m, Field<ScriptObject*>(m, *one, u"Owner"), u"SHGame.SHSkeletalMeshActor"))
                    PrepareThing(m, engine, *thing);
            }
        }

        // ---- The animations ----

        // The branch with the animations of the person, and those of the things; each may be missing.
        struct Branch
        {
            ScriptObject* tree = nullptr;
            const ScriptArray* sets = nullptr; // where they come from, if not from the mesh's own sets
        };
        ScriptObject* OwnBranch(ScriptMachine& m, ScriptObject& state) { return BranchNamed(m, StageOf(m, state), Named(m, u"ActionPoint")); }
        std::vector<Branch> BranchesOf(ScriptMachine& m, ScriptObject& state)
        {
            std::vector<Branch> all;
            if (ScriptObject* own = OwnBranch(m, state))
                all.push_back({ own, &Field<ScriptArray>(m, state, u"AnimSets") });
            for (ScriptObject* one : Others(m, state))
                if (ScriptObject* tree = AnyBranchNamed(m, *one, Named(m, u"ActionPoint")))
                    all.push_back({ tree, nullptr });
            return all;
        }

        // Each kind of animation is there twice, so that one can go over to the next one.
        struct Pair
        {
            const char16_t *first, *second;
        };
        constexpr Pair kMain{ u"MainAnim1", u"MainAnim2" }, kIdle{ u"IdleAnim1", u"IdleAnim2" }, kBlend{ u"ProgressBlend1", u"ProgressBlend2" }, kRate{ u"ProgressRate1", u"ProgressRate2" },
            kFail{ u"ProgressIdleFail1", u"ProgressIdleFail2" }, kSuccess{ u"ProgressIdleSuccess1", u"ProgressIdleSuccess2" };
        int32_t NowOf(ScriptMachine& m, ScriptObject& state, ScriptObject& tree, const Pair& names)
        {
            return ChildNamed(m, tree, Named(m, Field<int32_t>(m, state, u"ActiveLinkId") ? names.second : names.first), false);
        }
        void TakeTheOther(ScriptMachine& m, ScriptObject& state)
        {
            int32_t& now = Field<int32_t>(m, state, u"ActiveLinkId");
            now = (now + 1) % 2;
        }
        bool IsOneOf(ScriptMachine& m, ScriptName name, const Pair& names) { return name == Named(m, names.first) || name == Named(m, names.second); }

        // The child that a branch shows if its stage went over to it last, or -1
        bool IsChild(ScriptMachine& m, ScriptObject& tree, int32_t child) { return child >= 0 && child < Children(m, tree).Count(); }

        void PlayIfThere(ScriptMachine& m, EngineState& engine, ScriptObject& tree, int32_t child, float seconds, bool anew, bool exact) // function 472
        {
            if (child != -1)
                PlayOnBranch(m, engine, tree, child, seconds, true, anew, exact);
        }

        void SetAnimation(ScriptMachine& m, EngineState& engine, const Branch& in, int32_t child, ScriptName name, bool loops) // 82BBE250
        {
            if (!IsChild(m, *in.tree, child))
                return;
            for (ScriptObject* one : SequencesBelow(m, *in.tree, child))
            {
                SetSequenceFrom(m, engine, *one, name, in.sets);
                PlayAnimation(m, engine, *one, loops, Field<float>(m, *one, u"Rate"), 0.0f);
            }
        }
        void PrepareNode(ScriptMachine& m, EngineState& engine, ScriptObject& node, const ScriptArray* sets, ScriptName name, bool loops)
        {
            SetSequenceFrom(m, engine, node, name, sets);
            Field<float>(m, node, u"Rate") = 1.0f, Field<bool>(m, node, u"bLooping") = loops;
        }
        // 82BBE0D8. `free`: set if the animation does not tell when the player begins to decide about its speed. Then that is so from the start.
        void PrepareAnimation(ScriptMachine& m, EngineState& engine, const Branch& in, int32_t child, ScriptName name, bool* free, bool shows, bool loops)
        {
            constexpr uint8_t kRateChange = 20;
            if (!IsChild(m, *in.tree, child) || name == ScriptName{})
                return;
            for (ScriptObject* one : SequencesBelow(m, *in.tree, child))
            {
                PrepareNode(m, engine, *one, in.sets, name, loops);
                if (free && ToldAt(m, *one, kRateChange, -1.0f) < 0.0f)
                    *free = true;
            }
            if (shows)
                PlayOnBranch(m, engine, *in.tree, child, 0.1f, true, true, false);
        }
        void PrepareBlend(ScriptMachine& m, EngineState& engine, const Branch& in, int32_t child, ScriptName none, ScriptName all, bool loops) // 82BBDF08
        {
            ScriptObject* const blend = IsChild(m, *in.tree, child) ? FirstBelow(m, *in.tree, child, u"Engine.AnimNodeBlend") : nullptr;
            if (!blend)
                return;
            for (int32_t i = 0; i < 2; i++)
                for (ScriptObject* one : SequencesBelow(m, *blend, i))
                    PrepareNode(m, engine, *one, in.sets, i ? all : none, loops);
            Field<float>(m, *blend, u"BlendTimeToGo") = Field<float>(m, *blend, u"Child2Weight") = 0.0f;
            PlayOnBranch(m, engine, *in.tree, child, 0.1f, true, true, false);
        }
    }

    void SetBlendTarget(ScriptMachine& m, ScriptObject& blend, float to, float seconds)
    {
        const bool adds = Is(m, blend, u"Engine.AnimNodeAdditiveBlending") || Is(m, blend, u"Engine.AnimNodeBlendPerBone"); // 824EE430: the second animation goes over the first one, which stays
        to = to >= 0.0f ? (to < 1.0f ? to : 1.0f) : 0.0f;
        Field<float>(m, blend, u"Child2WeightTarget") = to;
        bool at_once = false;
        if (Field<bool>(m, blend, u"bSkipBlendWhenNotRendered"))
        {
            ScriptObject* const mesh = Field<ScriptObject*>(m, blend, u"SkelComponent");
            if (!mesh)
                throw ScriptError("animations go over to others without a mesh");
            at_once = !Field<bool>(m, *mesh, u"bRecentlyRendered");
        }
        if (at_once)
            seconds = 0.0f;
        if (at_once || !(seconds > 0.0f))
        {
            const Children both(m, blend);
            if (both.Count() < 2)
                throw ScriptError("two animations of which one is missing");
            Field<float>(m, blend, u"Child2Weight") = to;
            both[0].Get<float>(u"Weight") = 1.0f - to, both[1].Get<float>(u"Weight") = to;
        }
        Field<float>(m, blend, u"BlendTimeToGo") = seconds;
        if (adds)
            if (const Children both(m, blend); both.Count() > 0)
                both[0].Get<float>(u"Weight") = 1.0f;
    }

    void HearsWhenUsed(ScriptMachine& m, EngineState& engine, ScriptObject* what, ScriptName note)
    {
        if (!what)
            return;
        const auto told = [&](const char16_t* name) { return note == Named(m, name); };
        if (Is(m, *what, u"SHGame.Door"))
            return DoorHearsNote(m, engine, *what, note);
        if (Is(m, *what, u"SHGame.SHPawn")) // 82C1B220
        {
            const std::u16string text = Folded(m.World().Names().Text(note));
            for (const bool locks : { true, false })
                if (text == (locks ? u"playdoorlock" : u"playdoorunlock"))
                {
                    constexpr float kNear = 100.0f;
                    for (ScriptObject* const near_by : NearPerson(m, engine, *what, kNear)) // 82C1B128
                        if (Is(m, *near_by, u"SHGame.Door"))
                            return SoundOfLock(m, engine, *near_by, locks);
                    return m.Warn("somebody without a door is heard at its lock");
                }
            return;
        }
        ScriptObject* use = nullptr;
        if (Is(m, *what, u"SHGame.ActionPoint") || Is(m, *what, u"SHGame.ActionPoint2"))
            use = Field<ScriptObject*>(m, *what, u"m_CurrInteraction");
        if (!use) // 82A0BD40
            return;
        if (Is(m, *what, u"SHGame.ActionPoint")) // 82B19DF8
        {
            const ScriptArray& offers = Field<ScriptArray>(m, *what, u"m_OfferInteractions");
            for (int32_t i = offers.count; i-- > 0;)
                if (ScriptObject* const offer = m.Use(At(offers, i)); offer && Is(m, *offer, u"SHGame.OfferInteractionHidespot")) // 82B1B548
                    for (const auto& [name, event, exit] : { std::tuple{ u"NotifyHidespotEntering", 11, 0 }, { u"NotifyHidespotEntered", 11, 1 }, { u"NotifyHidespotLeaving", 12, 0 }, { u"NotifyHidespotLeft", 12, 1 },
                             { u"NotifyBeingTakenOut", 13, 0 }, { u"NotifyTakenOut", 13, 1 } })
                        if (told(name))
                        {
                            TellOldPlace(m, engine, *what, *use, uint8_t(event), exit);
                            break;
                        }
            return;
        }
        const ScriptArray& parts = Field<ScriptArray>(m, *what, u"m_CompList"); // 82B1CCD0
        const int32_t now = Field<int32_t>(m, *what, u"m_ActiveCompIndex");
        if (now < 0 || now >= parts.count || !At(parts, now))
            throw ScriptError("a place for an action that has none");
        ScriptObject& part = *At(parts, now);
        const uint8_t kind = Field<uint8_t>(m, *use, u"m_ID");
        const auto is = [&](const char16_t* cls) { return Is(m, part, cls); };
        if (is(u"SHGame.ActionPoint2Component_HideSpot")) // 82B25BA0
            for (const auto& [name, event, exit] : { std::tuple{ u"NotifyHidespotEntering", 9, 0 }, { u"NotifyHidespotEntered", 9, 2 }, { u"NotifyHidespotLeaving", 10, 0 }, { u"NotifyHidespotLeft", 10, 2 },
                     { u"NotifyBeingTakenOut", 11, 0 }, { u"NotifyTakenOut", 11, 2 } })
                if (told(name))
                    return TellPlace(m, engine, part, *use, uint8_t(event), exit);
        if (!told(u"StartOfAnimPlayback"))
            return;
        if (is(u"SHGame.ActionPoint2Component_Use") || (is(u"SHGame.ActionPoint2Component_UseItem") && kind == 1)) // 82B26200, 82B26828
            TellPlace(m, engine, part, *use, 4);
        else if (is(u"SHGame.ActionPoint2Component_CustomAction")) // 82B25528
            TellPlace(m, engine, part, *use, kind == 21 ? 6 : 7);
        else if (is(u"SHGame.ActionPoint2Component_HideSpot") && (kind == 2 || kind == 3)) // 82B25BA0
            TellPlace(m, engine, part, *use, kind == 2 ? 9 : 10);
        else if (is(u"SHGame.ActionPoint2Component_Trajectory") && kind == 5) // 82B25FE8
            TellPlace(m, engine, part, *use, 13);
        else if (is(u"SHGame.ActionPoint2Component_Trajectory") && kind == 6)
        {
            ScriptObject* const data = As(m, Field<ScriptObject*>(m, *use, u"m_Data"), u"SHGame.SHInteractionData_TrajectoryLeave");
            if (!data)
                throw ScriptError("somebody leaves a way without saying where");
            TellPlace(m, engine, part, *use, Field<bool>(m, *data, u"m_AtTheEnd") ? 15 : 14);
        }
    }

    void TellBoth(ScriptMachine& m, EngineState& engine, ScriptObject& action) // 82BA2E60
    {
        ScriptObject* const use = Field<ScriptObject*>(m, action, u"m_Desc");
        if (!use)
            throw ScriptError("something is used, but nobody knows what");
        for (const char16_t* who : { u"m_Target", u"m_Instigator" })
            HearsWhenUsed(m, engine, Field<ScriptObject*>(m, *use, who), Named(m, u"StartOfAnimPlayback"));
    }

    namespace
    {
        // ---- The way there ----

        Vector PlaceFor(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& action)
        {
            ScriptObject* const body = Field<ScriptObject*>(m, person, u"CylinderComponent");
            if (!body)
                throw ScriptError("a person without a shape uses something");
            Vector place = Field<Vector>(m, action, u"m_StartPos");
            float height = Field<float>(m, *body, u"CollisionHeight");
            if (Field<bool>(m, action, u"SnapToTerrain"))
                place = OnGround(m, engine, person, place, 50.0f), height += 0x1.133334p+1f;
            place.z += height;
            return place;
        }

        // 82BBA970: whether somebody looks elsewhere, by more than so many degrees
        bool LooksAway(ScriptMachine& m, ScriptObject& person, const Vector& way, float degrees)
        {
            if (way.x == 0.0f && way.y == 0.0f && way.z == 0.0f)
                return false;
            const Vector ahead = Ahead(Field<Rotator>(m, person, u"Rotation"));
            return MulAdd(ahead.x, way.x, MulAdd(ahead.z, way.z, ahead.y * way.y)) < float(Cos(double(float(double(degrees) * 0x1.1df46a2529d39p-6))));
        }
        void TurnTowards(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& tree, const Vector& way)
        {
            const Rotator to = ToRotator(way);
            TurnWish wish{ TurnOf(m, state), &tree, nullptr, kTurnTime };
            wish.to = &to, wish.link = Field<ScriptName>(m, state, u"TurnLinkName");
            StartTurn(m, engine, person, wish);
        }

        // 82BBCFF8: they are there, or nearly so, and it begins. False if there is nothing to wait for.
        bool StartUse(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            ScriptObject* const action = who ? Using(m, state) : nullptr;
            if (!action || !OwnBranch(m, state))
                return false;
            ScriptObject& person = *who.person;
            LetThemGo(m, state);
            TakeAlong(m, engine, state, *action);
            const bool plays = Has(m, *action, u"AnimName"), waits = Has(m, *action, u"CustomIdle");
            if (plays || waits)
                TakeTheOther(m, state);
            Flag(m, state, u"bSlideToTarget") = false;
            float& rate = Field<float>(m, state, u"AnimRate");
            rate = 1.0f;
            const float blend = Field<float>(m, *action, u"AnimationBlendTime");
            for (const Branch& in : BranchesOf(m, state))
            {
                const auto begin = [&](const Pair& names, const char16_t* what, bool shows) {
                    const int32_t child = NowOf(m, state, *in.tree, names);
                    SetAnimation(m, engine, in, child, Field<ScriptName>(m, *action, what), !plays || !shows);
                    if (!shows)
                        return;
                    PlayOnBranch(m, engine, *in.tree, child, blend, true, true, double(blend) > 0x1.5798ee2308c3ap-27);
                    SetRate(m, *in.tree, child, rate);
                };
                if (plays)
                    begin(kMain, u"AnimName", true);
                if (waits)
                    begin(kIdle, u"CustomIdle", !plays);
            }
            if (bool& begun = Flag(m, state, u"bAnimStarted"); !begun)
                TellBoth(m, engine, *action), begun = true;
            if (Field<bool>(m, *action, u"bActivateRightHandAnim"))
            {
                ScriptObject* tree = nullptr; // on one of the stages below, for parts of the body
                for (ScriptObject* stage = StageBelow(m, *who.stage); stage && !tree; stage = StageBelow(m, *stage))
                    tree = BranchNamed(m, *stage, Named(m, u"ActionPoint"));
                if (tree)
                    PlayIfThere(m, engine, *tree, ChildNamed(m, *tree, Named(m, u"RightHand"), false), 0.2f, true, false);
            }

            const Vector to = PlaceFor(m, engine, person, *action);
            const Rotator turned{ 0, ToRotator(Field<Vector>(m, *action, u"m_StartDir")).yaw, 0 };
            bool slides = false;
            if (!Field<bool>(m, *action, u"InstantTeleportOnEntryPosition"))
            {
                const Vector& at = Field<Vector>(m, person, u"Location");
                const Rotator& now = Field<Rotator>(m, person, u"Rotation");
                Vector& way = Field<Vector>(m, state, u"SlideDeltaLocation");
                Rotator& turn = Field<Rotator>(m, state, u"SlideDeltaRotation");
                way = { to.x - at.x, to.y - at.y, to.z - at.z };
                turn = Near({ int32_t(0u - uint32_t(now.pitch)), int32_t(uint32_t(turned.yaw) - uint32_t(now.yaw)), int32_t(0u - uint32_t(now.roll)) });
                slides = std::fabs(way.x) > 5.0f || std::fabs(way.y) > 5.0f || std::abs(turn.yaw) > 910;
                Flag(m, state, u"bSlideToTarget") = slides;
            }
            if (slides)
            {
                rate = Field<float>(m, *action, u"StartAnimRate");
                const ScriptArray& shown = Field<ScriptArray>(m, *who.stage, u"ActiveChild");
                const float seconds = shown.count ? InList(m, *who.stage, u"ActiveChild", shown, shown.count - 1).Get<float>(u"BlendTime") : 0.0f;
                TimeToGo(m, state) = seconds - 0.2f >= 0.0f ? seconds : 0.2f;
            }
            else
            {
                PutAt(m, engine, person, to);
                TurnAtOnce(m, engine, person, turned);
            }
            Flag(m, state, u"bDisableRootMotion") = !plays && !waits;
            if (plays || slides)
                return true;
            Finish(m, action);
            return Field<bool>(m, *action, u"bDoNotFinish");
        }
        void StartOrEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state) { Over(m, state) = !StartUse(m, engine, state); }

        // 82BBD7C0: they walk there first, or turn, if that is worth it.
        bool StartWay(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            const Whose who = WhoseIs(m, state);
            ScriptObject* const action = Using(m, state);
            if (!action || !who)
                return false;
            ScriptObject& person = *who.person;
            ScriptObject* const tree = BranchNamed(m, *who.stage, Field<ScriptName>(m, state, u"StandTreeName"));
            if (!tree)
                return StartUse(m, engine, state);
            const Vector to = Field<Vector>(m, state, u"EndPos") = PlaceFor(m, engine, person, *action);
            const Vector end = Field<Vector>(m, state, u"EndDir") = FlatUnit(Field<Vector>(m, *action, u"m_StartDir"));
            const Vector& at = Field<Vector>(m, person, u"Location");
            const float x = to.x - at.x, y = to.y - at.y, far_away = std::sqrt(MulAdd(x, x, y * y));

            ScriptObject* const last = LastBranch(m, *who.stage);
            bool moving = false;
            if (last && Field<ScriptName>(m, *last, u"NodeName") == Field<ScriptName>(m, state, u"MoveTreeName"))
                if (const int32_t child = Field<int32_t>(m, *last, u"ActiveChildIndex"); IsChild(m, *last, child))
                    moving = Children(m, *last)[child].Get<ScriptName>(u"Name") == Field<ScriptName>(m, state, u"MoveLinkName");
            const float angle = Field<float>(m, state, moving ? u"MinAngleToTurnWhenMoving" : u"MinAngleToTurnWhenStanding");
            const bool walks = Flag(m, state, u"bWalkToTarget") = far_away > Field<float>(m, state, moving ? u"MinDistToWalkWhenMoving" : u"MinDistToWalkWhenStanding");
            if (walks)
            {
                const float one = 1.0f / far_away;
                if (const Vector way{ one * x, one * y, 0.0f }; LooksAway(m, person, way, angle))
                    TurnTowards(m, engine, state, person, *tree, way);
                TimeToGo(m, state) = far_away / Field<float>(m, *action, u"ApproachSpeed");
                return true;
            }
            const Members turn = TurnOf(m, state);
            if (LooksAway(m, person, end, angle))
            {
                TurnTowards(m, engine, state, person, *tree, end);
                TimeToGo(m, state) = turn.Get<float>(u"TurnTime2Go");
                Flag(m, state, u"bSlideToTarget") = true;
            }
            return turn.Get<uint8_t>(u"TurnState") != kStill || StartUse(m, engine, state);
        }

        // 82BBAA40: how much of a step somebody makes who has only begun to walk
        float PartOfStep(ScriptMachine& m, EngineState& engine, ScriptObject& state)
        {
            ScriptObject& stage = StageOf(m, state);
            const ScriptName name = Field<ScriptName>(m, state, u"MoveTreeName"), link = Field<ScriptName>(m, state, u"MoveLinkName");
            if (ScriptObject* last = LastBranch(m, stage); last && Field<ScriptName>(m, *last, u"NodeName") == name)
                if (const int32_t child = Field<int32_t>(m, *last, u"ActiveChildIndex"); IsChild(m, *last, child) && Children(m, *last)[child].Get<ScriptName>(u"Name") == link)
                    return Children(m, *last).Weight(child);
            ScriptObject* const tree = BranchNamed(m, stage, name);
            const int32_t child = tree ? ChildNamed(m, *tree, link, false) : -1;
            if (child == -1)
                return 1.0f;
            PlayOnBranch(m, engine, *tree, child, 0.2f, true, false, false);
            return Children(m, *tree).Weight(child);
        }

        void Walk(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, float seconds)
        {
            const float step = PartOfStep(m, engine, state) * seconds;
            float& left = TimeToGo(m, state);
            const float part = step < left ? step / left : 1.0f;
            left = left - step;
            const Vector &to = Field<Vector>(m, state, u"EndPos"), &at = Field<Vector>(m, person, u"Location");
            const Vector way = Field<Vector>(m, state, u"MoveDelta") = { (to.x - at.x) * part, (to.y - at.y) * part, (to.z - at.z) * part };
            const float one = double(step) > 0x1.5798ee2308c3ap-27 ? 1.0f / step : 0.0f;
            Field<Vector>(m, person, u"MoveVelocity") = double(step) > 0x1.5798ee2308c3ap-27 ? Vector{ way.x * one, way.y * one, way.z * one } : Vector{};
            Field<bool>(m, person, u"bNormalizedMoveVelocity") = false;
            if (double(std::sqrt(MulAdd(way.y, way.y, way.x * way.x))) > kLittle)
                TurnAtOnce(m, engine, person, BetweenTurns(Field<Rotator>(m, person, u"Rotation"), { 0, ToRotator(way).yaw, 0 }, part));
        }

        void Slide(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, float seconds)
        {
            Vector& way = Field<Vector>(m, state, u"SlideDeltaLocation");
            Rotator& turn = Field<Rotator>(m, state, u"SlideDeltaRotation");
            float &left = TimeToGo(m, state), &rate = Field<float>(m, state, u"AnimRate");
            Vector step = way;
            Rotator by = turn;
            if (seconds < left)
            {
                const float part = seconds / left;
                step = { way.x * part, way.y * part, way.z * part };
                by = { 0, int32_t(float(turn.yaw) * part), 0 };
                way = { way.x - step.x, way.y - step.y, way.z - step.z };
                turn = Near({ turn.pitch, int32_t(uint32_t(turn.yaw) - uint32_t(by.yaw)), turn.roll });
                rate = MulAdd(1.0f - rate, part, rate);
                left = left - seconds;
            }
            else
            {
                rate = 1.0f;
                Flag(m, state, u"bSlideToTarget") = false;
                if (ScriptObject* action = Using(m, state); action && !Has(m, *action, u"AnimName"))
                {
                    Finish(m, action);
                    Over(m, state) = !Field<bool>(m, *action, u"bDoNotFinish");
                }
            }
            const Vector& at = Field<Vector>(m, person, u"Location");
            PutAt(m, engine, person, { at.x + step.x, at.y + step.y, at.z + step.z });
            const Rotator& now = Field<Rotator>(m, person, u"Rotation");
            TurnAtOnce(m, engine, person, { int32_t(uint32_t(now.pitch) + uint32_t(by.pitch)), int32_t(uint32_t(now.yaw) + uint32_t(by.yaw)), int32_t(uint32_t(now.roll) + uint32_t(by.roll)) });

            const ScriptName name = Named(m, u"ActionPoint");
            const auto set_rate = [&](ScriptObject* stage) {
                if (ScriptObject* last = stage ? LastBranch(m, *stage) : nullptr; last && Field<ScriptName>(m, *last, u"NodeName") == name)
                    SetRate(m, *last, ShownChild(m, *last), rate);
            };
            set_rate(&StageOf(m, state));
            for (ScriptObject* one : Others(m, state))
                set_rate(FirstStage(m, *one));
        }

        // ---- When something is over ----

        void AfterUse(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BBE6F8
        {
            Over(m, state) = true;
            PhaseOf(m, state) = kGoesOn;
            ScriptObject* const action = Using(m, state);
            if (!action)
                return;
            Finish(m, action);
            if (!Has(m, *action, u"CustomIdle"))
            {
                Over(m, state) = !Field<bool>(m, *action, u"bDoNotFinish");
                return;
            }
            const float blend = Field<float>(m, *action, u"AnimationIdleBlendTime");
            const bool exact = double(blend) > 0x1.5798ee2308c3ap-27;
            for (const Branch& in : BranchesOf(m, state))
                PlayIfThere(m, engine, *in.tree, NowOf(m, state, *in.tree, kIdle), exact ? blend : 0.1f, true, exact);
            Over(m, state) = false;
        }

        void AfterProgress(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BBE8E8
        {
            uint8_t& phase = PhaseOf(m, state);
            if (ScriptObject* action = Progressing(m, state))
            {
                const bool well = phase == kSucceeded;
                Finish(m, action, well);
                if (Has(m, *action, well ? u"ProgressIdle1" : u"ProgressIdle0"))
                    for (const Branch& in : BranchesOf(m, state))
                        PlayIfThere(m, engine, *in.tree, NowOf(m, state, *in.tree, well ? kSuccess : kFail), 0.2f, false, false);
            }
            if (ScriptObject* action = ActionOf(m, StageOf(m, state)); action && !IsOver(m, *action))
                Finish(m, action);
            ScriptObject*& waiting = Field<ScriptObject*>(m, state, u"ActionToFinish");
            Finish(m, waiting);
            waiting = nullptr;
            phase = kGoesOn;
        }

    }

    int32_t ShownChild(ScriptMachine& m, ScriptObject& tree)
    {
        ScriptObject* const stage = As(m, FirstAbove(m, tree), u"OurGameAnim.AnimStageNode");
        return stage && LastBranch(m, *stage) == &tree ? Field<int32_t>(m, tree, u"ActiveChildIndex") : -1;
    }
    bool IsCalled(ScriptMachine& m, ScriptObject& tree, int32_t child, const char16_t* name) // 82A85D68
    {
        const Children all(m, tree);
        return child >= 0 && child < all.Count() && all[child].Get<ScriptName>(u"Name") == Named(m, name);
    }

    float SwapRadius(ScriptMachine& m, EngineState& engine, ScriptObject& person, float radius)
    {
        ScriptObject* const body = Field<ScriptObject*>(m, person, u"CylinderComponent");
        if (!body)
            return 0.0f;
        float& now = Field<float>(m, *body, u"CollisionRadius");
        const float before = now;
        now = radius;
        MarkComponent(m, engine, *body, Change::Everything);
        MeasureComponent(m, engine, *body);
        return before;
    }

    // ---- The state ----

    void EnterActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BBB7B8
    {
        Over(m, state) = true;
        for (const char16_t* flag : { u"bWalkToTarget", u"bSlideToTarget", u"bDisableRootMotion", u"bEnableRateChange", u"bEnableInputCheck", u"bAnimStarted", u"bTeleported" })
            Flag(m, state, flag) = false;
        Field<ScriptObject*>(m, state, u"ActionToFinish") = nullptr;
        TimeToGo(m, state) = 0.0f, Field<Vector>(m, state, u"MoveDelta") = {}, Field<float>(m, state, u"AnimRate") = 1.0f;
        ScriptArray& sets = Field<ScriptArray>(m, state, u"AnimSets");
        ResizeArray(ElementOf(m, state, u"AnimSets"), sets, 0);
        TurnOf(m, state).Get<uint8_t>(u"TurnState") = kStill;
        Field<uint8_t>(m, state, u"AttachmentType") = kFree, Field<ScriptName>(m, state, u"AttachmentBone") = {};
        PhaseOf(m, state) = kGoesOn;
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        ScriptObject &person = *who.person, &mesh = *who.mesh;
        Field<Vector>(m, state, u"SafeLocation") = Field<Vector>(m, person, u"Location");
        Field<BoneAtom>(m, mesh, u"RootMotionDelta") = { { 0, 0, 0, 1 }, {}, 1.0f };
        ScriptObject* const action = Using(m, state);
        if (!action)
            return;
        const ScriptArray& brought = Field<ScriptArray>(m, *action, u"m_AnimSets");
        for (int32_t i = 0; i < brought.count; i++)
            Append(m, state, u"AnimSets", At(brought, i));
        if (ScriptObject* tree = sets.count ? OwnBranch(m, state) : nullptr)
            for (int32_t i = 0; i < Field<ScriptArray>(m, *tree, u"SubTreeInfos").count; i++)
                InList(m, *tree, u"SubTreeInfos", Field<ScriptArray>(m, *tree, u"SubTreeInfos"), i).Get<bool>(u"bClearSeqWhenNotUsed") = false;

        Field<bool>(m, person, u"bBlockActors") = !Field<bool>(m, *action, u"DisableActorCollision");
        Field<bool>(m, person, u"bCollideActors") = true;
        const bool collides = Field<bool>(m, person, u"bCollideWorld") = !Field<bool>(m, *action, u"DisableWorldCollision");
        const float radius = Field<float>(m, *action, u"NewPawnCylinderRadius");
        Field<float>(m, state, u"PreviousCylinderRadius") = SwapRadius(m, engine, person, radius - 1.0f >= 0.0f ? radius : 1.0f);
        const uint8_t& physics = Field<uint8_t>(m, person, u"Physics");
        if ((Field<uint8_t>(m, state, u"PawnPhysics") = physics) != kNoPhysics)
            SetPhysics(m, engine, person, collides ? kWalks : kNoPhysics, Field<ScriptObject*>(m, person, u"Base"));
        Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = 1;
        Field<uint8_t>(m, mesh, u"PreviousRMM") = Field<uint8_t>(m, mesh, u"RootMotionMode") = physics == kNoPhysics ? 0 : kMoves;

        const bool goes = !Field<bool>(m, *action, u"InstantTeleportOnEntryPosition") && !(double(Field<float>(m, *action, u"ApproachSpeed")) < 0x1.5798ee2308c3ap-27);
        if (!(goes ? StartWay(m, engine, state) : StartUse(m, engine, state)))
            return;
        ScriptObject& body = NeededTitleMesh(m, who);
        PlaceMesh(m, engine, body);
        StopLooking(m, body);
        if (ScriptObject* arms = AnyBranchNamed(m, body, Named(m, u"Items_ADD")))
            if (ScriptObject* stage = StageOn(m, *arms))
                FadeStage(m, *stage, 0.0f);
        const ScriptName hand = Named(m, u"LeftHandIK");
        EachControl(m, body, [&](ScriptObject& control, ScriptName) {
            if (Field<ScriptName>(m, control, u"ControlName") == hand)
                SetControl(m, control, false);
        });
        Field<bool>(m, body, u"bIsLeftHandIK") = false;
        Over(m, state) = false;
    }

    void TickActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BBACB8
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        ScriptObject& person = *who.person;
        if (const uint8_t phase = PhaseOf(m, state); phase == kDone)
            AfterUse(m, engine, state);
        else if (phase == kSucceeded || phase == kFailed)
            AfterProgress(m, engine, state);

        const Members turn = TurnOf(m, state);
        uint8_t& turns = turn.Get<uint8_t>(u"TurnState");
        if (turns != kStill)
        {
            if (GoOnTurning(m, engine, person, turn, seconds))
            {
                turns = kStill;
                if (!Flag(m, state, u"bWalkToTarget"))
                    StartOrEnd(m, engine, state);
            }
            if (turns != kStill && turns != kSliding && Flag(m, state, u"bSlideToTarget")) // it is not far: on the way while they turn
            {
                float& left = TimeToGo(m, state);
                const float part = seconds < left ? seconds / left : 1.0f;
                const Vector &at = Field<Vector>(m, person, u"Location"), &to = Field<Vector>(m, state, u"EndPos");
                PutAt(m, engine, person, { at.x + (to.x - at.x) * part, at.y + (to.y - at.y) * part, at.z + (to.z - at.z) * part });
                Flag(m, state, u"bSlideToTarget") = seconds < left;
                left = left - seconds;
            }
        }
        else if (Flag(m, state, u"bWalkToTarget"))
            Walk(m, engine, state, person, seconds);
        else if (Flag(m, state, u"bSlideToTarget"))
            Slide(m, engine, state, person, seconds);
        if (Flag(m, state, u"bEnableInputCheck"))
            if (const Vector& wish = Field<Vector>(m, person, u"MoveVelocity"); double(MulAdd(wish.x, wish.x, wish.y * wish.y)) > kLittle)
                Over(m, state) = true;
    }

    // Function 312, 82BBB3C0: how far they walk is not what their animation says, but what the way needs.
    void PoseOfActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state, Pose& pose)
    {
        if (pose.moves_root && Flag(m, state, u"bDisableRootMotion"))
        {
            pose.root = { { 0, 0, 0, 1 }, {}, 1.0f };
            return;
        }
        const Members turn = TurnOf(m, state);
        if (!Flag(m, state, u"bWalkToTarget") || turn.Get<uint8_t>(u"TurnState") != kStill)
            return;
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody walks to what they want to use");
        const Vector way = Field<Vector>(m, state, u"MoveDelta");
        const Matrix& world = Field<Matrix>(m, *who.mesh, u"LocalToWorld");
        const auto along = [&](size_t row) { return MulAdd(way.z, world.m[row][2], MulAdd(way.x, world.m[row][0], world.m[row][1] * way.y)); };
        const auto across = [&](size_t row) { return MulAdd(way.x, world.m[row][0], MulAdd(way.y, world.m[row][1], world.m[row][2] * way.z)); };
        pose.root.turn = { 0, 0, 0, 1 };
        pose.root.place = { across(0), along(1), along(2) };
        pose.moves_root = true;
        if (TimeToGo(m, state) > 0.0f)
            return;
        Flag(m, state, u"bWalkToTarget") = false;
        if (const Vector end = Field<Vector>(m, state, u"EndDir"); LooksAway(m, *who.person, end, 45.0f))
            if (ScriptObject* tree = BranchNamed(m, *who.stage, Field<ScriptName>(m, state, u"StandTreeName")))
                TurnTowards(m, engine, state, *who.person, *tree, end);
        if (turn.Get<uint8_t>(u"TurnState") == kStill)
            StartOrEnd(m, engine, state);
    }

    // Function 320, 82BBB618: one of the two hangs on a bone of the other.
    void PlaceByActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state)
    {
        const uint8_t kind = Field<uint8_t>(m, state, u"AttachmentType");
        if (kind != kThingToPerson && kind != kPersonToThing)
            return;
        const ScriptArray& others = Field<ScriptArray>(m, state, u"OtherMeshes");
        ScriptObject *const own = As(m, Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent"), u"OurGameAnim.AnimSkelMeshComponent"), *const thing = others.count ? At(others, 0) : nullptr;
        ScriptObject *const hangs = kind == kPersonToThing ? own : thing, *const holds = kind == kPersonToThing ? thing : own;
        ScriptObject* const actor = hangs && holds ? Field<ScriptObject*>(m, *hangs, u"Owner") : nullptr;
        ScriptObject* const skeleton = actor ? Field<ScriptObject*>(m, *holds, u"SkeletalMesh") : nullptr;
        const int32_t bone = skeleton ? BoneNamed(engine, skeleton, Field<ScriptName>(m, state, u"AttachmentBone")) : -1;
        if (bone == -1)
            return;
        PutInPlace(m, engine, *hangs);
        PutInPlace(m, engine, *holds);
        const Matrix to = BoneInWorld(m, *holds, bone);
        TurnAtOnce(m, engine, *actor, { 0, to.ToRotator().yaw, 0 });
        const Matrix root = BoneInWorld(m, *hangs, 0);
        const Vector& at = Field<Vector>(m, *actor, u"Location");
        PutAt(m, engine, *actor, { at.x + (to.m[3][0] - root.m[3][0]), at.y + (to.m[3][1] - root.m[3][1]), at.z + (to.m[3][2] - root.m[3][2]) });
        PutInPlace(m, engine, *hangs);
    }

    void LeaveActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BBBBB0
    {
        Finish(m, ActionOf(m, StageOf(m, state)));
        ScriptObject*& waiting = Field<ScriptObject*>(m, state, u"ActionToFinish");
        Finish(m, waiting);
        waiting = nullptr;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        ScriptObject &person = *who.person, &mesh = *who.mesh;
        Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = 0, Field<uint8_t>(m, mesh, u"RootMotionMode") = kIgnores;
        SwapRadius(m, engine, person, Field<float>(m, state, u"PreviousCylinderRadius"));
        if (ScriptArray& sets = Field<ScriptArray>(m, state, u"AnimSets"); sets.count)
        {
            if (ScriptObject* tree = OwnBranch(m, state))
                for (int32_t i = 0; i < Children(m, *tree).Count(); i++)
                    TakeSequences(m, engine, *tree, i);
            ResizeArray(ElementOf(m, state, u"AnimSets"), sets, 0);
        }
        if (ScriptObject* player = Field<ScriptObject*>(m, person, u"Controller"); player && Is(m, *player, u"Engine.PlayerController") && Is(m, person, u"SHGame.SHPawn"))
            Field<bool>(m, person, u"bNormalizedMoveVelocity") = true;
        const bool walked = Field<uint8_t>(m, person, u"Physics") == kWalks && Field<bool>(m, person, u"bCollideWorld") && Field<bool>(m, person, u"bBlockActors");
        if (const uint8_t physics = Field<uint8_t>(m, state, u"PawnPhysics"); physics != kNoPhysics)
        {
            for (const char16_t* one : { u"bBlockActors", u"bCollideActors", u"bCollideWorld" })
                Field<bool>(m, person, one) = true;
            SetPhysics(m, engine, person, physics, Field<ScriptObject*>(m, person, u"Base"));
        }
        if (!walked && !Flag(m, state, u"bTeleported"))
            MakeRoom(m, engine, person, Field<Vector>(m, state, u"SafeLocation"));
        LetThemGo(m, state);
        for (ScriptObject* stage = StageBelow(m, *who.stage); stage; stage = StageBelow(m, *stage))
            if (BranchNamed(m, *stage, Named(m, u"ActionPoint")))
            {
                FadeStage(m, *stage, 0.2f);
                break;
            }
        ScriptObject& body = NeededTitleMesh(m, who);
        constexpr uint32_t kNoThings = 1024;
        if (!IsForbidden(m, body, kNoThings))
            if (ScriptObject* arms = AnyBranchNamed(m, body, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *arms, 0, 0.0f, true, true, false);
        SetLeftHand(m, body, true, false);
    }

    void ActionPointHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BBCD20
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode"))
            return;
        if (!(Field<ScriptName>(m, branch, u"NodeName") == Named(m, u"ActionPoint")))
        {
            if (const Members turn = TurnOf(m, state); IsEndOfTurn(m, turn, branch, node))
            {
                turn.Get<uint8_t>(u"TurnState") = kStill;
                if (!Flag(m, state, u"bWalkToTarget"))
                    StartOrEnd(m, engine, state);
            }
            return;
        }
        const ScriptName child = LinkTo(m, branch, node);
        if (IsOneOf(m, child, kMain))
        {
            PhaseOf(m, state) = kDone;
            return;
        }
        ScriptObject* const action = Progressing(m, state);
        if (!action)
            return;
        if (IsOneOf(m, child, kBlend))
        {
            if (Field<uint8_t>(m, *action, u"AnimProgressType") == kBlendsOnce && !(Field<float>(m, node, u"NodeTotalWeight") < 0.5f))
                Finish(m, action);
            for (ScriptObject* one : Others(m, state))
                if (ScriptObject* tree = AnyBranchNamed(m, *one, Named(m, u"ActionPoint")))
                    if (ScriptObject* on = StageOn(m, *tree); on && As(m, FirstAbove(m, *on), u"OurGameAnim.AnimStageNode"))
                        FadeStage(m, *on, 0.2f);
        }
        else if (IsOneOf(m, child, kRate) && Is(m, node, u"Engine.AnimNodeSequence"))
        {
            const float now = Field<float>(m, node, u"CurrentTime");
            ScriptObject* const sequence = Field<ScriptObject*>(m, node, u"AnimSeq");
            const bool at_end = !sequence || std::fabs(now) > std::fabs(now - Field<float>(m, *sequence, u"SequenceLength"));
            PhaseOf(m, state) = at_end ? kSucceeded : kFailed;
        }
    }

    namespace
    {
        void BeginProgress(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& action)
        {
            LetThemGo(m, state);
            TakeAlong(m, engine, state, action);
            Field<uint8_t>(m, state, u"AttachmentType") = Field<uint8_t>(m, action, u"AttachmentType");
            Field<ScriptName>(m, state, u"AttachmentBone") = Field<ScriptName>(m, action, u"AttachmentBone");
            const uint8_t kind = Field<uint8_t>(m, action, u"AnimProgressType");
            const auto name = [&](const char16_t* field) { return Field<ScriptName>(m, action, field); };
            const bool shows = OwnBranch(m, state);
            if (shows && kind <= kRepeats)
            {
                TakeTheOther(m, state);
                bool free = false, own = true;
                for (const Branch& in : BranchesOf(m, state))
                {
                    if (kind == kBlends || kind == kBlendsOnce)
                        PrepareBlend(m, engine, in, NowOf(m, state, *in.tree, kBlend), name(u"ProgressAnim0"), name(u"ProgressAnim1"), kind == kBlends);
                    else
                        PrepareAnimation(m, engine, in, NowOf(m, state, *in.tree, kRate), name(u"ProgressAnim0"), own ? &free : nullptr, true, kind == kRepeats);
                    if (kind == kPlays)
                    {
                        PrepareAnimation(m, engine, in, NowOf(m, state, *in.tree, kFail), name(u"ProgressIdle0"), nullptr, false, true);
                        PrepareAnimation(m, engine, in, NowOf(m, state, *in.tree, kSuccess), name(u"ProgressIdle1"), nullptr, false, true);
                    }
                    own = false;
                }
                if (kind == kPlays)
                    Flag(m, state, u"bEnableRateChange") = free;
            }
            if (!shows || kind == kBlends || kind == kRepeats) // nothing of it comes to an end
                Finish(m, &action);
            ScriptObject& stage = StageOf(m, state);
            Finish(m, ActionOf(m, stage));
            ScriptObject*& waiting = Field<ScriptObject*>(m, state, u"ActionToFinish");
            Finish(m, waiting);
            waiting = nullptr;
            Begin(m, stage, action);
            Flag(m, state, u"bDisableRootMotion") = false;
        }

        void GoOnWithProgress(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& action)
        {
            ScriptObject* const begun = Progressing(m, state);
            const uint8_t kind = begun ? Field<uint8_t>(m, *begun, u"AnimProgressType") : uint8_t(0xff);
            const float progress = Field<float>(m, action, u"m_Progress");
            if (kind == kPlays && !Flag(m, state, u"bEnableRateChange"))
            {
                Field<ScriptObject*>(m, state, u"ActionToFinish") = &action;
                return;
            }
            if (kind == kBlends || kind == kBlendsOnce)
            {
                const float part = progress < 0.0f ? 0.0f : progress < 1.0f ? progress : 1.0f;
                for (const Branch& in : BranchesOf(m, state))
                    if (ScriptObject* blend = FirstBelow(m, *in.tree, NowOf(m, state, *in.tree, kBlend), u"Engine.AnimNodeBlend"))
                        if (const float now = Field<float>(m, *blend, u"Child2WeightTarget"); now != part)
                            SetBlendTarget(m, *blend, part, std::fabs(part - now) * 0.2f);
            }
            else if (kind == kPlays || kind == kRepeats)
                for (const Branch& in : BranchesOf(m, state))
                {
                    const int32_t child = NowOf(m, state, *in.tree, kRate);
                    if (child != ShownChild(m, *in.tree))
                        PlayOnBranch(m, engine, *in.tree, child, 0.2f, true, true, false);
                    SetRate(m, *in.tree, child, progress);
                }
            Finish(m, &action);
        }
    }

    bool ActionPointTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BBBE80
    {
        const auto is = [&](const char16_t* cls) { return action && Is(m, *action, cls); };
        if (is(u"SHGame.PawnActionStopActionPointUse"))
        {
            Over(m, state) = true;
            Finish(m, action);
            return true;
        }
        if (is(u"SHGame.PawnActionActionPointUse"))
        {
            ScriptObject& stage = StageOf(m, state);
            Finish(m, ActionOf(m, stage));
            Begin(m, stage, *action);
            const ScriptArray& brought = Field<ScriptArray>(m, *action, u"m_AnimSets");
            for (int32_t i = 0; i < brought.count; i++) // to those that are there already
                Append(m, state, u"AnimSets", At(brought, i));
            Flag(m, state, u"bAnimStarted") = false;
            StartOrEnd(m, engine, state);
            return true;
        }
        if (is(u"SHGame.PawnActionStartProgress"))
            return BeginProgress(m, engine, state, *action), true;
        if (is(u"SHGame.PawnActionSetProgress"))
            return GoOnWithProgress(m, engine, state, *action), true;
        if (is(u"SHGame.PawnActionDamage"))
            return Finish(m, action), true;
        if (is(u"SHGame.PawnActionSetLocomotionStyle"))
            if (ScriptObject* mesh = TitleMesh(m, Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent")))
            {
                SetStyle(m, engine, *mesh, Field<ScriptObject*>(m, *action, u"Style"));
                Finish(m, action);
                return true;
            }
        return false;
    }

    uint32_t ActionPointForbids(ScriptMachine& m, ScriptObject& state) // 82BBE350
    {
        const uint32_t all = Over(m, state) ? 4160 : 5696;
        ScriptObject* const mesh = Using(m, state) ? Field<ScriptObject*>(m, StageOf(m, state), u"SkelComponent") : nullptr;
        ScriptObject* const person = mesh ? Field<ScriptObject*>(m, *mesh, u"Owner") : nullptr;
        return person && Field<uint8_t>(m, *person, u"Physics") == kNoPhysics ? all | 1 : all;
    }

    void TeleportActionPoint(ScriptMachine& m, EngineState& engine, ScriptObject& state, bool stops) // 82BBE3D8
    {
        Flag(m, state, u"bTeleported") = true;
        if (stops)
            for (const Branch& in : BranchesOf(m, state))
                for (int32_t i = 0; i < Children(m, *in.tree).Count(); i++)
                    for (ScriptObject* one : SequencesBelow(m, *in.tree, i))
                        StopAnimation(m, engine, *one);
        if (Flag(m, state, u"bWalkToTarget"))
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            if (!who)
                throw ScriptError("nobody is somewhere else at once");
            TimeToGo(m, state) = 0.0f, Field<Vector>(m, state, u"MoveDelta") = {}, Field<Vector>(m, state, u"EndPos") = Field<Vector>(m, *who.person, u"Location");
        }
        else if (Flag(m, state, u"bSlideToTarget"))
            TimeToGo(m, state) = 0.0f, Field<Vector>(m, state, u"SlideDeltaLocation") = {}, Field<Rotator>(m, state, u"SlideDeltaRotation") = {};
    }
}
