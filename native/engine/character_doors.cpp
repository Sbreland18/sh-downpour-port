// A character at a door (SHGame.AnimStateDoor): opens it a little, looks through as far as the player says, and goes in or closes it again;
// or finds it locked, or closes one that is open.

#include "character_parts.h"
#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animations.h"
#include "character_states.h"
#include "components.h"
#include "doors.h"
#include "player_camera.h"
#include "poses.h"
#include "sequences.h"
#include "teleport.h"
#include "world_checks.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace Native::Persons
{
    using namespace Steps;

    namespace
    {
        enum Phase : uint8_t // SHGame.AnimStateDoor's InternalState
        {
            kOver,
            kBegins,  // the first animation: a hand on the door
            kLooks,   // the player moves the door
            kCloses,  // until the camera is back
            kWaits,   // for what is behind it
            kGoesIn,
        };
        constexpr uint32_t kHandsBusy = 1024;
        constexpr float kSoon = 0.1f, kCameraTurns = 0.5f;
        constexpr uint8_t kNoPhysics = 0, kFalling = 2, kFront = 2;

        uint8_t& PhaseOf(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"InternalState"); }
        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        ScriptObject*& DoorOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"Door"); }
        ScriptObject* TreeOf(ScriptMachine& m, ScriptObject& state) { return Field<ScriptObject*>(m, state, u"DoorTreeNode"); }
        ScriptObject* DoorAt(ScriptMachine& m, ScriptObject& action) // that an action is about
        {
            ScriptObject* const use = Field<ScriptObject*>(m, action, u"m_Desc");
            ScriptObject* const door = use ? As(m, Field<ScriptObject*>(m, *use, u"m_Target"), u"SHGame.Door") : nullptr;
            if (!door)
                throw ScriptError("somebody opens a door that is none");
            return door;
        }
        // The child that a stage shows, or -1 if it shows another branch.
        int32_t Shown(ScriptMachine& m, ScriptObject& tree)
        {
            ScriptObject* const stage = StageAbove(m, tree);
            return stage && LastBranch(m, *stage) == &tree ? Field<int32_t>(m, tree, u"ActiveChildIndex") : -1;
        }
        std::vector<ScriptObject*> ShownSequences(ScriptMachine& m, ScriptObject& tree) { return SequencesBelow(m, tree, Shown(m, tree)); }
        bool Plays(ScriptMachine& m, EngineState& engine, ScriptObject& tree, ScriptName name, float seconds, bool anew)
        {
            const int32_t child = ChildNamed(m, tree, name, false);
            if (child == -1)
                return false;
            PlayOnBranch(m, engine, tree, child, seconds, true, anew, false);
            return true;
        }

        // ---- The person ----

        Vector PlaceFor(ScriptMachine& m, ScriptObject& person, ScriptObject& action) // the middle of the body
        {
            const Vector& at = Field<Vector>(m, action, u"m_StartPos");
            return { at.x, at.y, at.z + Field<float>(m, *Field<ScriptObject*>(m, person, u"CylinderComponent"), u"CollisionHeight") };
        }
        void PutBefore(ScriptMachine& m, EngineState& engine, ScriptObject& person, ScriptObject& action)
        {
            PutAt(m, engine, person, PlaceFor(m, person, action));
            TurnAtOnce(m, engine, person, { 0, ToRotator(Field<Vector>(m, action, u"m_StartDir")).yaw, 0 });
        }
        void LeadToDoor(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person, ScriptObject& action, float seconds)
        {
            const float left = Field<float>(m, state, u"InterpTime2Go");
            if (!(left > seconds))
            {
                PutBefore(m, engine, person, action);
                Flag(m, state, u"bInterpolating") = false;
                return;
            }
            const Vector at = Field<Vector>(m, person, u"Location"), to = PlaceFor(m, person, action);
            const float part = seconds / left;
            PutAt(m, engine, person, { at.x + (to.x - at.x) * part, at.y + (to.y - at.y) * part, at.z + (to.z - at.z) * part });
            const Vector way = AlongArc(Ahead(Field<Rotator>(m, person, u"Rotation")), Field<Vector>(m, action, u"m_StartDir"), part);
            TurnAtOnce(m, engine, person, { 0, ToRotator(way).yaw, 0 });
            Field<float>(m, state, u"InterpTime2Go") = left - seconds;
        }

        // 82BACFC8: on the ground where somebody is now, or where there is room close by, or else at `safe`. Nothing if nothing is in their way.
        void MakeRoom(ScriptMachine& m, EngineState& engine, ScriptObject& person, const Vector& safe)
        {
            constexpr uint32_t kSolid = 8351;
            const auto stops = [&](const LineHit& hit) { return hit.actor && hit.actor != &person && Stops(m, person, *hit.actor, hit.component); }; // 82BC3B48
            const Vector at = Field<Vector>(m, person, u"Location"), extent = ActorExtent(m, person);
            const std::vector<LineHit> here = WorldPlaces(m, engine, at, extent, kSolid);
            if (std::ranges::none_of(here, stops))
                return;
            ScriptObject& body = *Field<ScriptObject*>(m, person, u"CylinderComponent");
            const float height = Field<float>(m, body, u"CollisionHeight"), radius = Field<float>(m, body, u"CollisionRadius");
            const Vector from{ at.x, at.y, at.z + height }, to{ at.x, at.y, at.z - height };
            for (const LineHit& hit : WorldHits(m, engine, &person, from, to, { radius, radius, 0.5f }, kSolid)) // 82C217D0
            {
                if (hit.actor && !Stops(m, person, *hit.actor, hit.component))
                    continue;
                Vector place{ (to.x - from.x) * hit.time + from.x, (to.y - from.y) * hit.time + from.y, (to.z - from.z) * hit.time + from.z + height };
                if (place.z - at.z > Field<float>(m, person, u"MaxStepHeight") || (hit.actor && !Field<bool>(m, *hit.actor, u"bCanStepUpOn")))
                {
                    place = at;
                    if (!FindSpot(m, engine, extent, place, false))
                        place = safe;
                }
                return PutAt(m, engine, person, place);
            }
        }

        // ---- The camera ----

        ScriptObject* DoorMode(ScriptMachine& m, ScriptObject* mode) { return As(m, mode, u"SHGame.CameraModeDoorExt"); }

        void LeadCamera(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD37E0: through the gap, where a bone of the door is
        {
            const Whose who = WhoseIs(m, state, u"Engine.Pawn");
            ScriptObject *const door = who ? DoorOf(m, state) : nullptr, *const camera = door ? CameraOf(m, *who.person) : nullptr;
            if (!camera)
                return;
            ScriptObject* mode = DoorMode(m, ActiveMode(m, *camera));
            if (!mode)
            {
                Field<ScriptObject*>(m, state, u"PreviousCameraMode") = ActiveMode(m, *camera);
                mode = DoorMode(m, SetMode(m, engine, *camera, ClassObject(m, m.Program().Find(u"SHGame.CameraModeDoorExt")), kCameraTurns));
                if (!mode)
                    return;
                Freeze(m, *camera, true);
            }
            Matrix eye;
            for (size_t i = 0; i < 4; i++)
                eye.m[i][i] = 1.0f;
            if (ScriptObject* mesh = Field<ScriptObject*>(m, *door, u"SkeletalMeshComponent"))
                if (const int32_t bone = BoneNamed(engine, Field<ScriptObject*>(m, *mesh, u"SkeletalMesh"), Named(m, Flag(m, state, u"bFront") ? u"camera_front" : u"camera_back")); bone != -1)
                    eye = BoneInWorld(m, *mesh, bone);
            // Its function 376, 82B4C9F0
            Field<Vector>(m, *mode, u"CameraLocation") = { eye.m[3][0], eye.m[3][1], eye.m[3][2] };
            const Rotator to = Field<Rotator>(m, *mode, u"CameraRotation") = eye.ToRotator(), own = Field<Rotator>(m, *mode, u"LocalRotation");
            const auto sum = [](int32_t a, int32_t b) { return int32_t(int16_t(uint16_t(uint32_t(a) + uint32_t(b)))); };
            Field<Rotator>(m, *mode, u"Rotation") = { sum(to.pitch, own.pitch), sum(to.yaw, own.yaw), sum(to.roll, own.roll) };
        }
        void CameraGoesBack(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& camera, float seconds)
        {
            SetMode(m, engine, camera, Field<ScriptObject*>(m, *Field<ScriptObject*>(m, state, u"PreviousCameraMode"), u"Class"), seconds);
        }

        // ---- Looking through ----

        void Hold(ScriptMachine& m, EngineState& engine, ScriptObject& node, float at, bool notifies) // an animation that stands still
        {
            SetSequencePosition(m, engine, node, at, notifies);
            StopAnimation(m, node);
        }
        bool IsAdditive(ScriptMachine& m, ScriptObject& node) { return Field<bool>(m, *Field<ScriptObject*>(m, node, u"AnimSeq"), u"bIsAdditive"); }

        void BeginToLook(ScriptMachine& m, EngineState& engine, ScriptObject& state, bool opens) // 82BD33E0
        {
            ScriptObject* const tree = WhoseIs(m, state, u"Engine.Pawn") ? TreeOf(m, state) : nullptr;
            if (!tree)
                return;
            Plays(m, engine, *tree, Named(m, Flag(m, state, u"bFront") ? u"DoorFrontPeek" : u"DoorBackPeek"), 0.0f, true);
            for (ScriptObject* node : ShownSequences(m, *tree))
            {
                if (!Field<ScriptObject*>(m, *node, u"AnimSeq"))
                    continue;
                if (IsAdditive(m, *node))
                {
                    PlayAnimation(m, engine, *node, Field<bool>(m, *node, u"bLooping"), Field<float>(m, *node, u"Rate"), 0.0f);
                    continue;
                }
                SetSequencePosition(m, engine, *node, 0.0f, false);
                Field<float>(m, *node, u"PreviousTime") = Field<float>(m, *node, u"CurrentTime");
                StopAnimation(m, *node);
            }
            if (ScriptObject* door = DoorOf(m, state); door && opens)
            {
                LookThroughDoor(m, engine, *door, true);
                MoveDoor(m, engine, *door, 0.0f);
            }
            LeadCamera(m, engine, state);
        }
        void GoOnLooking(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD3620
        {
            ScriptObject* const action = ActionOf(m, *Field<ScriptObject*>(m, state, u"m_AnimStageNode"));
            if (!action || !Is(m, *action, u"SHGame.PawnActionPeek"))
                return;
            const float progress = Field<float>(m, *action, u"m_Progress");
            ScriptObject* const tree = TreeOf(m, state);
            if (!tree)
                throw ScriptError("somebody looks through a door without animations for it");
            for (ScriptObject* node : ShownSequences(m, *tree))
            {
                ScriptObject* const sequence = Field<ScriptObject*>(m, *node, u"AnimSeq");
                if (!sequence || IsAdditive(m, *node))
                    continue;
                const float before = Field<float>(m, *node, u"PreviousTime");
                SetSequencePosition(m, engine, *node, Field<float>(m, *sequence, u"SequenceLength") * progress, true);
                Field<float>(m, *node, u"PreviousTime") = before;
                StopAnimation(m, *node);
            }
            if (ScriptObject* door = DoorOf(m, state))
                MoveDoor(m, engine, *door, progress);
            LeadCamera(m, engine, state);
        }
        // Function 512 of a branch, 82A9EB48: all that it shows is at a part of its time, and stays there
        void HoldAt(ScriptMachine& m, EngineState& engine, ScriptObject& tree, float part)
        {
            for (ScriptObject* node : ShownSequences(m, tree))
            {
                if (!Field<ScriptObject*>(m, *node, u"AnimSeq"))
                    SetSequence(m, *node, Field<ScriptName>(m, *node, u"AnimSeqName")); // function 320
                if (ScriptObject* sequence = Field<ScriptObject*>(m, *node, u"AnimSeq"))
                    if (const float length = Field<float>(m, *sequence, u"SequenceLength"); double(length) > 0x1.5798ee2308c3ap-27)
                        Hold(m, engine, *node, length * part, true);
            }
        }
        void GoTo(ScriptMachine& m, ScriptObject& state, ScriptObject& action) // from what they do to the next thing
        {
            ScriptObject& stage = *Field<ScriptObject*>(m, state, u"m_AnimStageNode");
            if (!ActionOf(m, stage))
                throw ScriptError("somebody looks through a door for no reason");
            Finish(m, ActionOf(m, stage));
            Begin(m, stage, action);
        }
    }

    void EnterDoor(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD2540
    {
        PhaseOf(m, state) = kOver;
        Field<ScriptObject*>(m, state, u"PreviousCameraMode") = DoorOf(m, state) = nullptr;
        Flag(m, state, u"bInterpolating") = Flag(m, state, u"bUpdatePeeking") = false;
        Field<float>(m, state, u"InterpTime2Go") = 0.0f;
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return;
        ScriptObject& person = *who.person;
        Field<Vector>(m, state, u"SafeLocation") = Field<Vector>(m, person, u"Location");
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"DoorTreeNode") = BranchNamed(m, *who.stage, Named(m, u"Door"));
        if (!tree)
            return;
        SetLeftHand(m, *mesh, false, false);
        if (!IsForbidden(m, *mesh, kHandsBusy))
            if (ScriptObject* hands = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                if (ScriptObject* stage = StageAbove(m, *hands))
                    FadeStage(m, *stage, 0.0f);

        ScriptObject* const action = ActionOf(m, *who.stage);
        if (!action)
            return;
        bool& front = Flag(m, state, u"bFront");
        ScriptName shows{};
        if (Is(m, *action, u"SHGame.PawnActionOpen"))
        {
            front = Field<uint8_t>(m, *action, u"m_OpenType") == kFront;
            ScriptObject& door = *(DoorOf(m, state) = DoorAt(m, *action));
            shows = Named(m, IsDoorLocked(m, door) ? front ? u"JogDoorRight" : u"JogDoorLeft" : front ? u"DoorFrontBegin" : u"DoorBackBegin");
        }
        else if (Is(m, *action, u"SHGame.PawnActionClose"))
        {
            constexpr const char16_t* kSides[] = { u"CloseLeftFront", u"CloseRightFront", u"CloseLeftBack", u"CloseRightBack" }; // ECloseDefinition from 1 on
            front = Field<uint8_t>(m, *action, u"m_CloseType") == kFront;
            ScriptObject& door = *(DoorOf(m, state) = DoorAt(m, *action));
            const uint8_t side = SideToCloseDoor(m, door, &person);
            if (side < 1 || side > std::size(kSides))
                return;
            shows = Named(m, kSides[side - 1]);
        }
        else if (Is(m, *action, u"SHGame.PawnActionCheck"))
        {
            front = Field<uint8_t>(m, *action, u"m_OpenType") == kFront;
            shows = Named(m, front ? u"JogDoorRight" : u"JogDoorLeft");
        }
        else
            return;
        if (!Plays(m, engine, *tree, shows, kSoon, false))
            return;

        const ScriptArray& active = Field<ScriptArray>(m, *who.stage, u"ActiveChild");
        Field<float>(m, state, u"InterpTime2Go") = active.count ? InList(m, *who.stage, u"ActiveChild", active, active.count - 1).Get<float>(u"BlendTime") : 0.0f;
        Flag(m, state, u"bInterpolating") = true;
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
        PhaseOf(m, state) = kBegins;
        SetPhysics(m, engine, person, kNoPhysics, Field<ScriptObject*>(m, person, u"Base"), { 0, 0, 1 });
        Flag(m, person, u"bCollideWorld") = false;
        ScriptObject* const door = DoorOf(m, state);
        if (door) // function 692, 82A98818
            AppendNew(m, *who.mesh, u"IgnoreBlockingActors", door);
        StopLooking(m, *mesh);
        if (!door)
            return;
        // The door gets its turn in a frame after the person.
        const auto level_of = [&](ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Outer"); };
        if (!level_of(*door) || level_of(*door) != level_of(person))
            return;
        for (Level& level : engine.levels)
            if (level.object == level_of(*door))
                if (const auto at = std::ranges::find(level.with_tick, door); at != level.with_tick.end())
                    std::swap(*at, level.with_tick.back());
    }

    void TickDoorState(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BD2270
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        uint8_t& phase = PhaseOf(m, state);
        if (phase == kBegins)
        {
            ScriptObject* const action = ActionOf(m, *who.stage);
            if (Flag(m, state, u"bInterpolating") && action && Is(m, *action, u"SHGame.PawnActionInteraction"))
                LeadToDoor(m, engine, state, *who.person, *action, seconds);
            if (action && Is(m, *action, u"SHGame.PawnActionOpen"))
            {
                if (ScriptObject* door = DoorOf(m, state))
                    MoveDoor(m, engine, *door, 0.0f);
                LeadCamera(m, engine, state);
            }
        }
        if (ScriptObject* door = DoorOf(m, state); phase == kWaits && door && IsReadyBehindDoor(m, engine, *door))
        {
            BeginToLook(m, engine, state, false);
            phase = kLooks;
        }
        if (bool& moves = Flag(m, state, u"bUpdatePeeking"); phase == kLooks && moves)
        {
            GoOnLooking(m, engine, state);
            moves = false;
        }
        if (phase == kCloses)
        {
            phase = kOver;
            ScriptObject *const camera = CameraOf(m, *who.person), *const mode = camera ? ActiveMode(m, *camera) : nullptr;
            if (mode && Field<float>(m, *mode, u"Weight") < 1.0f)
                phase = kCloses;
        }
    }

    void LeaveDoor(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD2AC0
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        if (!mesh)
            return;
        ScriptObject& person = *who.person;
        Finish(m, ActionOf(m, *who.stage));
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = 2, Field<uint8_t>(m, *who.mesh, u"RootMotionRotationMode") = 0;
        if (ScriptObject* camera = CameraOf(m, person))
        {
            Freeze(m, *camera, false);
            Field<float>(m, *camera, u"DistanceInterpTime") = Field<float>(m, *m.DefaultObject(ClassObject(m, m.Program().Find(u"SHGame.SHPlayerCamera"))), u"DistanceInterpTime");
        }
        SetPhysics(m, engine, person, kFalling, Field<ScriptObject*>(m, person, u"Base"), { 0, 0, 1 });
        Flag(m, person, u"bCollideWorld") = true;
        if (ScriptObject* door = DoorOf(m, state)) // function 696, 82A98850
        {
            ScriptArray& ignored = Field<ScriptArray>(m, *who.mesh, u"IgnoreBlockingActors");
            for (int32_t i = ignored.count; i-- > 0;)
                if (At(ignored, i) == door)
                    RemoveFromArray(ElementOf(m, *who.mesh, u"IgnoreBlockingActors"), ignored, i, 1);
        }
        DoorOf(m, state) = nullptr;
        SetLeftHand(m, *mesh, true, false);
        if (!IsForbidden(m, *mesh, kHandsBusy))
            if (ScriptObject* hands = AnyBranchNamed(m, *mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *hands, 0, 0.0f, true, true, false);
        MakeRoom(m, engine, person, Field<Vector>(m, state, u"SafeLocation"));
    }

    void DoorHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BD2C78
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who || who.stage != &stage || TreeOf(m, state) != &branch)
            return;
        uint8_t& phase = PhaseOf(m, state);
        const ScriptName name = LinkTo(m, branch, node);
        const auto is = [&](std::initializer_list<const char16_t*> names) { return std::ranges::any_of(names, [&](const char16_t* one) { return name == Named(m, one); }); };
        if (phase == kGoesIn)
        {
            if (is({ u"DoorFrontFinish", u"DoorBackFinish" }))
                phase = kOver;
            return;
        }
        if (phase != kBegins)
            return;
        if (!is({ u"DoorFrontBegin", u"DoorBackBegin" }))
        {
            if (is({ u"CloseLeftFront", u"CloseLeftBack", u"CloseRightFront", u"CloseRightBack", u"JogDoorLeft", u"JogDoorRight" }))
                phase = kOver;
            return;
        }
        ScriptObject* const action = ActionOf(m, stage);
        if (!action || !Is(m, *action, u"SHGame.PawnActionOpen"))
        {
            phase = kOver;
            return;
        }
        Finish(m, action);
        PutBefore(m, engine, *who.person, *action);
        phase = kWaits;
    }

    bool DoorTakes(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* asked) // 82BD2ED0
    {
        if (!asked)
            throw ScriptError("somebody at a door is asked to do nothing");
        ScriptObject& action = *asked;
        uint8_t& phase = PhaseOf(m, state);
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        ScriptObject *const door = DoorOf(m, state), *const camera = who && Field<ScriptObject*>(m, state, u"PreviousCameraMode") ? CameraOf(m, *who.person) : nullptr;
        const auto tree = [&]() -> ScriptObject& {
            ScriptObject* const one = TreeOf(m, state);
            if (!one)
                throw ScriptError("somebody looks through a door without animations for it");
            return *one;
        };
        const bool opens = Is(m, action, u"SHGame.PawnActionOpen"), closes = !opens && Is(m, action, u"SHGame.PawnActionClose"), looks = !opens && !closes && Is(m, action, u"SHGame.PawnActionPeek");
        if (opens && phase == kLooks)
        {
            GoTo(m, state, action);
            HoldAt(m, engine, tree(), 1.0f);
            const ScriptName name = Named(m, Flag(m, state, u"bFront") ? u"DoorFrontFinish" : u"DoorBackFinish");
            if (Plays(m, engine, tree(), name, kSoon, false))
            {
                const float time = LongestBelow(m, tree(), ChildNamed(m, tree(), name, false));
                if (camera)
                    CameraGoesBack(m, engine, state, *camera, time);
                phase = kGoesIn;
            }
            else
                phase = kOver;
            if (door)
                LookThroughDoor(m, engine, *door, false);
            return true;
        }
        if (closes && phase == kLooks)
        {
            GoTo(m, state, action);
            HoldAt(m, engine, tree(), 0.0f);
            if (camera)
            {
                CameraGoesBack(m, engine, state, *camera, kCameraTurns);
                Field<float>(m, *camera, u"DistanceInterpTime") = 0.0f;
                const ScriptName stand = Named(m, u"Stand"); // 82A9A4B8
                if (ScriptObject* branch = BranchNamed(m, *Field<ScriptObject*>(m, state, u"m_AnimStageNode"), stand))
                    if (const int32_t child = ChildNamed(m, *branch, stand, false); child != -1)
                        PlayOnBranch(m, engine, *branch, child, kCameraTurns, true, false, true);
            }
            if (door)
                LookThroughDoor(m, engine, *door, false);
            phase = kCloses;
            return true;
        }
        if (looks && phase == kLooks)
        {
            ScriptObject* const now = ActionOf(m, *Field<ScriptObject*>(m, state, u"m_AnimStageNode"));
            if (now && !Is(m, *now, u"SHGame.PawnActionPeek"))
            {
                BeginToLook(m, engine, state, true);
                phase = kLooks;
            }
            GoTo(m, state, action);
            Finish(m, &action);
            Flag(m, state, u"bUpdatePeeking") = true;
            return true;
        }
        if (opens || closes || looks || Is(m, action, u"SHGame.PawnActionDamage"))
        {
            Finish(m, &action);
            return true;
        }
        if (!Is(m, action, u"SHGame.PawnActionSetLocomotionStyle"))
            return false;
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        ScriptObject* const mesh = stage ? TitleMesh(m, Field<ScriptObject*>(m, *stage, u"SkelComponent")) : nullptr;
        if (!mesh)
            return false;
        SetStyle(m, engine, *mesh, Field<ScriptObject*>(m, action, u"Style"));
        Finish(m, &action);
        return true;
    }

    uint32_t DoorForbids(ScriptMachine& m, ScriptObject& state) // 82BD39F0
    {
        const uint8_t phase = PhaseOf(m, state);
        return phase == kOver ? 0 : phase == kGoesIn || phase == kCloses ? 513 : 512;
    }
}
