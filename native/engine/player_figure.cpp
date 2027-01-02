#include "player_figure.h"

#include "actions.h"
#include "animation_keys.h"
#include "animation_trees.h"
#include "animations.h"
#include "bone_meshes.h"
#include "character_states.h"
#include "components.h"
#include "light_environments.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "teleport.h"
#include "tree_copies.h"

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint8_t kNoPhysics = 0, kSolid = 10;

        ScriptObject* Of(ScriptMachine& m, ScriptObject& from, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, from, name)); }
        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a figure that takes the player's place lacks a part");
            return *one;
        }

        ScriptObject* Player(ScriptMachine& m, EngineState& state) // 82C73020
        {
            ScriptObject* const info = WorldInfo(state);
            ScriptObject* one = info ? Of(m, *info, u"ControllerList") : nullptr;
            while (one && !Is(m, *one, u"Engine.PlayerController"))
                one = Of(m, *one, u"NextController");
            if (!one)
                return nullptr; // 82C755B8 asks the engine for its first player, and wants the person in what it gets. That is a controller or the engine itself, never a person.
            return As(m, Of(m, *one, u"Pawn"), u"SHGame.SHPawn");
        }

        // 82C730B0, 82C73190: something else moves the player from now on, or no longer
        void MovedByOthers(ScriptMachine& m, EngineState& state, ScriptObject& player, bool begins)
        {
            ScriptObject* const action = m.MakeObject(m.Program().Find(begins ? u"SHGame.PawnActionExternalControlStart" : u"SHGame.PawnActionExternalControlStop"), &player, {}, nullptr);
            if (!action)
                return;
            if (begins)
                Field<uint8_t>(m, *action, u"Type") = 1;
            int32_t& course = Field<int32_t>(m, *action, u"m_Status");
            if (ScriptObject* const mesh = As(m, Of(m, player, u"Mesh"), u"OurGameAnim.AnimSkelMeshComponent"))
                course = 0, DoAction(m, state, *mesh, action);
            course = 0;
            Append(m, player, u"m_NewActions", action); // function 1228, 82C1EA70
        }

        void Light(ScriptMachine& m, EngineState& state, ScriptObject& c, const std::byte* channels) // function 600, 8244BC68: which lights fall on it
        {
            const Members now = Inside(m, c, u"LightingChannels");
            std::copy_n(channels, now.Type().size, now.Data());
            MarkComponent(m, state, c, Change::Everything);
        }
        // A component, and what hangs on it if it has bones
        template <typename F> void WithParts(ScriptMachine& m, ScriptObject& c, const F& act)
        {
            act(c);
            if (!Is(m, c, u"Engine.SkeletalMeshComponent"))
                return;
            const ScriptArray& all = Field<ScriptArray>(m, c, u"Attachments");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const part = As(m, m.Use(InList(m, c, u"Attachments", all, i).Get<ScriptObject*>(u"Component")), u"Engine.PrimitiveComponent")) // 823EC2D8: not a lamp
                    WithParts(m, *part, act);
        }

        void MoveTo(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject& actor) // 82C73468: with all that hangs on it
        {
            AttachToActor(m, state, actor, &mesh);
            struct Hanging
            {
                ScriptObject* part;
                ScriptName bone;
                Vector place;
                Rotator turn;
                Vector scale;
            };
            std::vector<Hanging> hanging;
            const ScriptArray& all = Field<ScriptArray>(m, mesh, u"Attachments");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, mesh, u"Attachments", all, i);
                hanging.push_back({ m.Use(one.Get<ScriptObject*>(u"Component")), one.Get<ScriptName>(u"BoneName"), one.Get<Vector>(u"RelativeLocation"), one.Get<Rotator>(u"RelativeRotation"), one.Get<Vector>(u"RelativeScale") });
            }
            for (const Hanging& one : hanging)
                if (one.part)
                {
                    TakeOffMesh(m, state, mesh, *one.part);
                    HangOnBone(m, state, mesh, *one.part, one.bone, one.place, one.turn, one.scale);
                }
        }

        void CopySets(ScriptMachine& m, ScriptObject& from, const char16_t* list, ScriptObject& to, const char16_t* into)
        {
            const ScriptArray& all = Field<ScriptArray>(m, from, list);
            ScriptArray& now = Field<ScriptArray>(m, to, into);
            ResizeArray(ElementOf(m, to, into), now, all.count);
            std::copy_n(reinterpret_cast<ScriptObject* const*>(all.data), all.count, reinterpret_cast<ScriptObject**>(now.data));
        }

        void WearTree(ScriptMachine& m, EngineState& state, ScriptObject& mesh, ScriptObject* tree)
        {
            Field<ScriptObject*>(m, mesh, u"Animations") = tree;
            StartTree(m, state, mesh, true);
            RenewAnimations(m, state, mesh);
        }

        void BeginFigure(ScriptMachine& m, EngineState& state, ScriptObject& figure, ScriptObject& player) // 82C738F8
        {
            bool& active = Field<bool>(m, figure, u"bActive");
            if (active)
                return;
            active = true;
            if (Field<uint8_t>(m, player, u"Physics") == kSolid)
                return;
            ScriptObject& own = Needed(Of(m, figure, u"SkeletalMeshComponent"));
            if (!As(m, Of(m, own, u"Animations"), u"OurGameAnim.AnimNodeCustomSequence"))
            {
                ScriptObject& node = Needed(m.MakeObject(m.Program().Find(u"OurGameAnim.AnimNodeCustomSequence"), &own, {}, nullptr));
                for (const char16_t* option : { u"RootBoneOption", u"RootRotationOption" })
                {
                    std::fill_n(&Field<uint8_t>(m, node, option), 3, uint8_t(2));
                    ForgetPose(m, node);
                }
                Field<float>(m, node, u"SwitchAnimBlendTime") = 0.0f;
                Field<bool>(m, node, u"bUseBlendingQueue") = false;
                Field<bool>(m, node, u"bKeepOldAnimSequence") = false;
                Field<ScriptObject*>(m, own, u"Animations") = &node;
            }

            MovedByOthers(m, state, player, true);
            MakePushBody(m, state, player, false); // from now on they push nothing, also after the film
            if (Field<bool>(m, figure, u"bCopyLocationToPlayer"))
            {
                Field<uint8_t>(m, figure, u"PlayerPhysics") = Field<uint8_t>(m, player, u"Physics");
                SetPhysics(m, state, player, kNoPhysics);
            }

            Field<ScriptObject*>(m, figure, u"OrigSkelMeshComponent") = &own;
            DetachFrom(m, state, figure, own);
            ScriptObject& body = Needed(Of(m, player, u"Mesh"));
            Field<ScriptObject*>(m, figure, u"SkeletalMeshComponent") = &body;
            const ObjectVariable& channels = ElementOf(m, figure, u"OrigLightingChannels");
            ScriptArray& kept = Field<ScriptArray>(m, figure, u"OrigLightingChannels");
            ResizeArray(channels, kept, 0);
            WithParts(m, body, [&](ScriptObject& c) { // 82C73268
                ResizeArray(channels, kept, kept.count + 1);
                const Members from = Inside(m, c, u"LightingChannels");
                std::copy_n(from.Data(), from.Type().size, InList(m, figure, u"OrigLightingChannels", kept, kept.count - 1).Data());
            });
            WithParts(m, body, [&](ScriptObject& c) { Light(m, state, c, Inside(m, own, u"LightingChannels").Data()); }); // 82C733E0
            MoveTo(m, state, body, figure);

            if (Field<bool>(m, figure, u"bUseDynamicLightEnvironmentSwitch"))
            {
                if (ScriptObject* const light = Of(m, player, u"LightEnvironment"))
                    DetachFrom(m, state, player, *light), AttachToActor(m, state, figure, light);
                if (ScriptObject* const light = As(m, Of(m, figure, u"LightEnvironment"), u"Engine.DynamicLightEnvironmentComponent"))
                    Field<bool>(m, *light, u"bOverrideOwnerLightingChannels") = false;
            }
            if (!Field<bool>(m, figure, u"bUserEvironmentSettings"))
                SwitchLight(m, state, Needed(Of(m, player, u"LightEnvironment")), false);

            Field<Vector>(m, own, u"Translation") = Field<Vector>(m, body, u"Translation");
            Field<Vector>(m, body, u"Translation") = {};
            if (ScriptObject*& collides = Field<ScriptObject*>(m, player, u"CollisionComponent"); collides == &body)
                collides = Field<ScriptObject*>(m, player, u"CylinderComponent");
            if (ScriptObject*& collides = Field<ScriptObject*>(m, figure, u"CollisionComponent"); collides == &own)
                collides = &body;

            ScriptObject& unseen = Needed(Of(m, figure, u"ReplacementSkelComponent"));
            ChangeBoneMesh(m, state, unseen, Of(m, body, u"SkeletalMesh"), false);
            Hide(m, state, unseen, true);
            MoveTo(m, state, unseen, player);
            Field<ScriptObject*>(m, player, u"Mesh") = &unseen;

            CopySets(m, body, u"AnimSets", figure, u"OrigAnimSets");
            CopySets(m, own, u"AnimSets", body, u"AnimSets");
            Field<ScriptObject*>(m, figure, u"OrigAnimTree") = Field<ScriptObject*>(m, body, u"Animations");
            DropTree(m, state, body);
            WearTree(m, state, body, Of(m, own, u"Animations"));
            FollowActor(m, state, figure);
        }

        // 82C747F8: another animation goes on where the one before has led the root
        void GoOnFrom(ScriptMachine& m, EngineState& state, ScriptObject& figure, ScriptObject* now, ScriptObject* before, float time)
        {
            if (!now || !before || Field<ScriptName>(m, *now, u"SequenceName") == Field<ScriptName>(m, *before, u"SequenceName"))
                return;
            ScriptObject& mesh = Needed(Of(m, figure, u"SkeletalMeshComponent"));
            if (Field<uint8_t>(m, mesh, u"RootMotionMode") != 0 && Field<uint8_t>(m, mesh, u"RootMotionRotationMode") != 1)
                return;
            if (Field<bool>(m, mesh, u"bUseRawData"))
                throw NotWritten("a film's figure with an animation that is not compressed");
            const AnimationKeys keys(m, *before);
            const BoneAtom from = keys.At(0, time, false), to = keys.At(0, Field<float>(m, *before, u"SequenceLength"), false);
            const Vector by{ to.place.x - from.place.x, to.place.y - from.place.y, to.place.z - from.place.z };
            const Rotator turned = Field<Rotator>(m, figure, u"Rotation");
            const auto& a = Matrix::FromRotationAndOrigin(turned, {}).m;
            const auto along = [&](size_t i) { return a[3][i] * 0.0f + MulAdd(a[0][i], by.x, MulAdd(a[2][i], by.z, a[1][i] * by.y)); };
            const Vector at = Field<Vector>(m, figure, u"Location");
            const Quaternion turn = Turned(to.turn, { -from.turn.x, -from.turn.y, -from.turn.z, from.turn.w });
            PutAt(m, state, figure, { at.x + along(0), at.y + along(1), at.z + along(2) });
            const Quaternion whole = Turned(ToQuaternion(Matrix::FromRotationAndOrigin(Field<Rotator>(m, figure, u"Rotation"), {})), turn); // 8234FF90
            TurnAtOnce(m, state, figure, ToMatrix(whole).ToRotator());
        }
    }

    void EndFigure(ScriptMachine& m, EngineState& state, ScriptObject& figure, bool goes)
    {
        bool& active = Field<bool>(m, figure, u"bActive");
        if (!active)
            return;
        ScriptObject* const player = Player(m, state);
        active = false;
        const auto is = [&](const char16_t* what) { return Field<bool>(m, figure, what); };
        Vector place{};
        ScriptObject* const body = Of(m, figure, u"SkeletalMeshComponent");
        if (body)
        {
            Field<int32_t>(m, *body, u"bDisableFaceFxTick") = 0;
            const auto& at = Field<Matrix>(m, *body, u"LocalToWorld").m[3];
            place = { at[0], at[1], at[2] };
            DetachFrom(m, state, figure, *body);
        }
        ScriptObject* const own = Of(m, figure, u"OrigSkelMeshComponent");
        // The original reads through a null pointer in these two cases (docs/phase8-baseline.md)
        if (!own)
            return; // nothing was exchanged: the player was falling over when the film began
        if (player && body) // not if it went with the person whom it was taken from
        {
            const Vector before = Field<Vector>(m, *player, u"Location");
            if (ScriptObject* const unseen = Of(m, *player, u"Mesh"))
                DetachFrom(m, state, *player, *unseen);
            MoveTo(m, state, *body, *player);
            Field<ScriptObject*>(m, *player, u"Mesh") = body;
            if (is(u"bUseDynamicLightEnvironmentSwitch"))
                if (ScriptObject* const light = Of(m, *player, u"LightEnvironment"))
                    DetachFrom(m, state, figure, *light), AttachToActor(m, state, *player, light);
            if (!is(u"bUserEvironmentSettings"))
                SwitchLight(m, state, Needed(Of(m, *player, u"LightEnvironment")), true);
            int32_t i = 0; // 82C73330
            const ScriptArray& kept = Field<ScriptArray>(m, figure, u"OrigLightingChannels");
            WithParts(m, *body, [&](ScriptObject& c) {
                if (i >= kept.count)
                    throw ScriptError("more hangs on the player than when a film took their place");
                Light(m, state, c, InList(m, figure, u"OrigLightingChannels", kept, i++).Data());
            });

            CopySets(m, figure, u"OrigAnimSets", *body, u"AnimSets");
            DropTree(m, state, *own);
            WearTree(m, state, *own, Of(m, *body, u"Animations"));
            DropTree(m, state, *body);
            WearTree(m, state, *body, Of(m, figure, u"OrigAnimTree"));
            const bool of_title = Is(m, *body, u"SHGame.SHAnimSkelMeshComponent");
            if (of_title)
                Field<bool>(m, *body, u"bForceEnableAiming") = true;
            Field<Vector>(m, *body, u"Translation") = Field<Vector>(m, *own, u"Translation");

            if (is(u"bTeleportPlayerOnFinish"))
            {
                const Vector ground = OnGround(m, state, *player, place, 50.0f);
                PutAt(m, state, *player, { ground.x, ground.y, ground.z + (Field<float>(m, Needed(Of(m, *player, u"CylinderComponent")), u"CollisionHeight") + 2.15f) });
                TurnAtOnce(m, state, *player, Field<Rotator>(m, figure, u"Rotation"));
            }
            if (is(u"bBlendToPlayerAnimation"))
                if (ScriptObject* const tree = As(m, Of(m, *body, u"Animations"), u"OurGameAnim.CustomAnimTree"))
                {
                    const float seconds = Field<float>(m, figure, u"BlendTimeToPlayerAnimation");
                    const ScriptArray& pose = Field<ScriptArray>(m, *body, u"LocalAtoms");
                    ScriptObject* const of = Of(m, *tree, u"SkelComponent");
                    if (of && Field<ScriptArray>(m, *of, u"LocalAtoms").count == pose.count && seconds > 0.0f)
                    {
                        ScriptArray& begins = Field<ScriptArray>(m, *tree, u"GlobalBlendAtoms");
                        ResizeArray(ElementOf(m, *tree, u"GlobalBlendAtoms"), begins, pose.count);
                        std::copy_n(reinterpret_cast<const BoneAtom*>(pose.data), pose.count, reinterpret_cast<BoneAtom*>(begins.data));
                        Field<float>(m, *tree, u"GlobalBlendTime") = Field<float>(m, *tree, u"GlobalTime2Blend") = seconds;
                    }
                }
            if (of_title && (is(u"bTeleportPlayerOnFinish") || is(u"bCopyLocationToPlayer")))
            {
                const Vector now = Field<Vector>(m, *player, u"Location");
                MeshTeleported(m, state, *body, { now.x - before.x, now.y - before.y, now.z - before.z }, false);
            }
            MakePushBody(m, state, *player, Field<bool>(m, *player, u"bPushesRigidBodies"));
            if (is(u"bCopyLocationToPlayer"))
            {
                Field<Vector>(m, *player, u"Velocity") = {};
                SetPhysics(m, state, *player, Field<uint8_t>(m, figure, u"PlayerPhysics"));
            }
            MovedByOthers(m, state, *player, false);
        }

        // What belongs to a figure that goes does so too
        if (!goes)
            MoveTo(m, state, *own, figure);
        Field<ScriptObject*>(m, figure, u"SkeletalMeshComponent") = Field<ScriptObject*>(m, figure, u"CollisionComponent") = own;
        Field<Vector>(m, *own, u"Translation") = {};
        if (ScriptObject* const unseen = Of(m, figure, u"ReplacementSkelComponent"); unseen && !goes)
            ChangeBoneMesh(m, state, *unseen, nullptr, false);
        Field<ScriptObject*>(m, figure, u"OrigSkelMeshComponent") = nullptr;
        ResizeArray(ElementOf(m, figure, u"OrigAnimSets"), Field<ScriptArray>(m, figure, u"OrigAnimSets"), 0);
        Field<ScriptObject*>(m, figure, u"OrigAnimTree") = nullptr;
    }

    void RegisterFigures(ScriptMachine& machine, EngineState& state)
    {
        // Functions 900, 904, 908 and 912. While one is active it also hears the engine's event 36 (82C737D8), which nothing in the game sends.
        machine.Register(u"SHGame.PlayerSkeletalMeshActor.InternalInterpolationStarted", [&state](NativeCall& call) { // 82C73650
            if (ScriptObject* const player = Player(call.machine, state))
                BeginFigure(call.machine, state, *call.self, *player);
        });
        machine.Register(u"SHGame.PlayerSkeletalMeshActor.InternalInterpolationFinished", [&state](NativeCall& call) { // 82C736F0
            if (Player(call.machine, state))
                EndFigure(call.machine, state, *call.self);
        });
        machine.Register(u"SHGame.PlayerSkeletalMeshActor.InternalGetActorFaceFXAsset", [&state](NativeCall& call) { // 82C73760
            ScriptMachine& m = call.machine;
            const bool active = Field<bool>(m, *call.self, u"bActive");
            ScriptObject *const who = active ? call.self : Player(m, state), *face = nullptr;
            if (who)
                face = Field<ScriptObject*>(m, Needed(Of(m, Needed(Of(m, *who, active ? u"SkeletalMeshComponent" : u"Mesh")), u"SkeletalMesh")), u"FaceFXAsset");
            call.Return(face);
        });
        machine.Register(u"SHGame.PlayerSkeletalMeshActor.InternalSetAnimPosition", [&state](NativeCall& call) {
            GoOnFrom(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1), call.Get<float>(2));
        });
    }
}
