#include "begin_play.h"

#include "ai_orders.h"
#include "animation_stages.h"
#include "animations.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "diary.h"
#include "doors.h"
#include "game_begins.h"
#include "graded_sounds.h"
#include "level_steps.h"
#include "marks.h"
#include "particles.h"
#include "menu_water.h"
#include "newcomers.h"
#include "pickup_places.h"
#include "pickups.h"
#include "pushed_things.h"
#include "reach.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "ultraviolet.h"
#include "value_lines.h"
#include "volumes.h"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something in a level without a part that it needs to begin");
            return *one;
        }
        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        bool IsAny(ScriptMachine& m, ScriptObject& o, std::initializer_list<const char16_t*> classes)
        {
            return std::ranges::any_of(classes, [&](const char16_t* cls) { return Is(m, o, cls); });
        }

        // ---- Places for actions ----

        // Function 284 of an SHGame.ActionPoint2Entry: whether somebody can come to the place that way
        bool FitsEntry(ScriptMachine& m, ScriptObject& entry, ScriptObject& place)
        {
            Field<ScriptObject*>(m, entry, u"m_ActionPoint") = &place;
            if (Is(m, entry, u"SHGame.ActionPoint2Entry_Volume")) // 82B1DEA0
                return Field<ScriptObject*>(m, entry, u"m_Volume") != nullptr;
            if (!Is(m, entry, u"SHGame.ActionPoint2Entry_Line")) // 82B1D518
                return true;
            const ScriptArray& nodes = Field<ScriptArray>(m, entry, u"m_Nodes"); // 82B1D718: a line needs two of them, one after the other
            for (int32_t i = 0; i + 1 < nodes.count; i++)
                if (At(nodes, i) && At(nodes, i + 1))
                    return true;
            return false;
        }
        // Function 284 of an SHGame.ActionPoint2Component: whether what can be done there fits the place
        bool FitsPlace(ScriptMachine& m, ScriptObject& part, ScriptObject& place, int32_t i)
        {
            const auto belong = [&] { Field<ScriptObject*>(m, part, u"m_Owner") = &place, Field<int32_t>(m, part, u"m_Index") = i; };
            if (Is(m, part, u"SHGame.ActionPoint2Component_UseItem")) // 82B26400
            {
                belong();
                const ScriptArray& sets = Field<ScriptArray>(m, part, u"m_ItemSets");
                for (int32_t k = 0; k < sets.count; k++) // what is needed: something, and nothing without a name
                {
                    const ScriptArray& items = InList(m, part, u"m_ItemSets", sets, k).Get<ScriptArray>(u"m_Items");
                    const auto* const names = reinterpret_cast<const std::u16string*>(items.data);
                    if (items.count == 0 || std::any_of(names, names + items.count, [](const std::u16string& name) { return name.empty(); }))
                        return false;
                }
                return true;
            }
            if ((Is(m, part, u"SHGame.ActionPoint2Component_HideSpot") && !Is(m, place, u"SHGame.ActionPoint2_HideSpot")) ||      // 82B25908
                (Is(m, part, u"SHGame.ActionPoint2Component_Trajectory") && !Is(m, place, u"SHGame.ActionPoint2_Trajectory"))) // 82B25D70
                return false;
            belong(); // 82B25010; every condition fits: 82A84CA8
            return true;
        }

        std::vector<ScriptObject*> MeshesOf(ScriptMachine& m, const ScriptArray& actors) // 82B1EDD0
        {
            std::vector<ScriptObject*> meshes;
            for (int32_t i = actors.count; i-- > 0;)
                if (ScriptObject* const actor = m.Use(At(actors, i)))
                {
                    const ScriptArray& parts = Field<ScriptArray>(m, *actor, u"Components");
                    for (int32_t k = parts.count; k-- > 0;)
                        if (ScriptObject* const mesh = As(m, m.Use(At(parts, k)), u"Engine.MeshComponent"))
                            meshes.push_back(mesh);
                }
            return meshes;
        }

        void InitActions(ScriptMachine& m, EngineState& state, ScriptObject& place) // 82B1C408, 82B1D448
        {
            bool& valid = Field<bool>(m, place, u"m_Valid");
            valid = true;
            if (ScriptObject* const entry = Of(m, place, u"m_Entry"); !entry || !FitsEntry(m, *entry, place))
                valid = false;
            const ScriptArray& parts = Field<ScriptArray>(m, place, u"m_CompList");
            for (int32_t i = parts.count; i-- > 0;)
                if (ScriptObject* const part = m.Use(At(parts, i)); !part || !FitsPlace(m, *part, place, i))
                    valid = false;
            if (parts.count == 0)
                valid = false;
            if (valid)
            {
                Field<int32_t>(m, place, u"m_ActiveCompIndex") = 0; // the function 292 of that part does nothing: 82A84CA8 for each kind
                ScriptArray& points = Field<ScriptArray>(m, place, u"m_InteractionPoints");
                for (int32_t i = points.count; i-- > 0;)
                    if (!At(points, i))
                        RemoveFromArray(ElementOf(m, place, u"m_InteractionPoints"), points, i, 1);
                KeepInSaves(m, state, place, u"SHGame.ActionPoint2SaveData");
            }
            if (valid && Is(m, place, u"SHGame.ActionPoint2_Trajectory"))
            {
                const ScriptArray& path = Field<ScriptArray>(m, place, u"m_Path");
                for (int32_t i = path.count; i-- > 0;)
                    if (!At(path, i))
                        valid = false;
            }
        }

        // ---- Older places for actions ----

        void InitPlace(ScriptMachine& m, EngineState& state, ScriptObject& place) // 82B195E8
        {
            KeepInSaves(m, state, place, u"SHGame.ActionPointSaveData");
            if (!Field<ScriptObject*>(m, place, u"m_InteractionEntry"))
                m.Warn("a place for actions without a way to come to it");
            const auto fits = [&](ScriptObject& offer) { // function 284
                if (Is(m, offer, u"SHGame.OfferTrajectory")) // 82B1C088
                    return (Field<ScriptObject*>(m, offer, u"m_Trajectory") = As(m, &place, u"SHGame.ActionPointMoveOnTrajectory")) != nullptr;
                if (Is(m, offer, u"SHGame.OfferInteractionHidespot")) // 82B1B0B0
                    return (Field<ScriptObject*>(m, offer, u"HSpot") = As(m, &place, u"SHGame.Hidespot")) != nullptr;
                if (IsAny(m, offer, { u"SHGame.OfferExamine", u"SHGame.OfferInventoryOpen", u"SHGame.OfferSimpleActionPointUse" })) // 82B1BEC0
                    Field<ScriptObject*>(m, offer, u"m_ActionPoint") = &place;
                return true;
            };
            ScriptArray& offers = Field<ScriptArray>(m, place, u"m_OfferInteractions");
            for (int32_t i = offers.count; i-- > 0;)
                if (ScriptObject* const offer = m.Use(At(offers, i)); !offer || !fits(*offer))
                    RemoveFromArray(ElementOf(m, place, u"m_OfferInteractions"), offers, i, 1);
            ScriptArray& points = Field<ScriptArray>(m, place, u"InteractionPoints");
            for (int32_t i = points.count; i-- > 0;)
                if (!At(points, i))
                    RemoveFromArray(ElementOf(m, place, u"InteractionPoints"), points, i, 1);
            if (const std::vector<ScriptObject*> meshes = MeshesOf(m, Field<ScriptArray>(m, place, u"m_XActors")); !meshes.empty())
            {
                if (!state.touched)
                    throw ScriptError("something that glows without what makes it glow");
                MayGlow(m, state, *state.touched, place, meshes);
                Field<bool>(m, place, u"m_Reg4Effects") = true;
            }
        }
        void InitHiding(ScriptMachine& m, ScriptObject& place) // the rest of 82B1D168: how each kind of person moves there
        {
            bool& valid = Field<bool>(m, place, u"m_Valid");
            if (!valid)
                return;
            const auto complete = [&](const char16_t* list, std::initializer_list<const char16_t*> names) {
                const ScriptArray& all = Field<ScriptArray>(m, place, list);
                for (int32_t i = 0; i < all.count; i++)
                    if (std::ranges::any_of(names, [&](const char16_t* name) { return InList(m, place, list, all, i).Get<ScriptName>(name) == ScriptName{}; }))
                        valid = false;
            };
            complete(u"m_DataHide", { u"m_AnimEnter", u"m_AnimIdle", u"m_AnimLeave", u"m_AnimTakeOut" });
            complete(u"m_DataPull", { u"m_AnimTakeOut" });
            if (!valid)
                m.Warn("a place to hide without all of its animations");
        }

        // ---- Heavy things to push ----

        void InitPushed(ScriptMachine& m, EngineState& state, ScriptObject& object) // 82B2FDA8
        {
            constexpr uint8_t kBlocksAll = 2, kNoPhysics = 0;
            const auto make = [&](const char16_t* name, const char16_t* cls) -> ScriptObject& {
                ScriptObject* const one = m.MakeObject(m.Program().Find(cls), &object, {}, nullptr);
                return *(Field<ScriptObject*>(m, object, name) = one);
            };
            // 82B301F8: its mesh
            if (ScriptObject*& before = Field<ScriptObject*>(m, object, u"m_SkelMesh"); m.Use(before))
                DetachFrom(m, state, object, *before), before = nullptr;
            if (ScriptObject* const shape = Of(m, object, u"m_AssetModel"))
            {
                ScriptObject& mesh = make(u"m_SkelMesh", u"SHGame.PushableObjectSkelComp");
                Field<ScriptObject*>(m, mesh, u"SkeletalMesh") = shape;
                Field<ScriptObject*>(m, mesh, u"PhysicsAsset") = Of(m, object, u"m_AssetPhysics");
                for (const char16_t* on : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent", u"CanBlockCamera", u"BlockRigidBody", u"bNotifyRigidBodyCollision" })
                    Field<bool>(m, mesh, on) = true;
                SetLightEnvironment(m, state, mesh, Of(m, object, u"m_DynLightEnv"));
                AttachToActor(m, state, object, &mesh);
                FindHolds(m, state, object);
                MarkActor(m, state, object, Change::Everything);
                if (state.playing)
                {
                    if (!state.touched)
                        throw ScriptError("something that glows without what makes it glow");
                    ScriptObject* const all[] = { &mesh };
                    MayGlow(m, state, *state.touched, object, all);
                }
                GiveBoneBodies(m, state, mesh, true);
                Field<float>(m, mesh, u"PhysicsWeight") = 0.0f;
                HoldBones(m, state, mesh);
                Field<uint8_t>(m, object, u"CollisionType") = kBlocksAll;
                Field<ScriptObject*>(m, object, u"CollisionComponent") = &mesh;
            }
            ScriptObject& sound = make(u"m_AudioComponent", u"SHGame.SHAudioComponent");
            Field<ScriptObject*>(m, sound, u"SoundCue") = nullptr;
            Field<bool>(m, sound, u"bUseOwnerLocation") = true, Field<bool>(m, sound, u"bAutoPlay") = Field<bool>(m, sound, u"bAutoDestroy") = false;
            AttachToActor(m, state, object, &sound);

            Field<Vector>(m, object, u"PrevLocation") = Field<Vector>(m, object, u"Location");
            Field<float>(m, object, u"m_MaterialCheckTime") = 0.0f;
            Field<bool>(m, object, u"m_IsMoving") = Field<bool>(m, object, u"m_IsRotating") = false;
            Field<int32_t>(m, object, u"m_BuffIdx") = Field<int32_t>(m, object, u"m_BuffNum") = 0;
            Field<Vector>(m, object, u"Velocity") = {};
            SetPhysics(m, state, object, kNoPhysics);
            KeepInSaves(m, state, object, u"SHGame.PushableObjectSaveData");
        }

        // ---- Things that break after some blows ----

        void InitSmashable(ScriptMachine& m, EngineState& state, ScriptObject& thing) // 82B17E98
        {
            if (Field<uint8_t>(m, thing, u"Version") == 0)
                return m.Warn("a thing to smash that is too old");
            KeepInSaves(m, state, thing, u"SHGame.SmashableActorSaveData");
            ScriptObject& mesh = Needed(Of(m, thing, u"SkeletalMeshComponent"));
            ScriptObject* node = nullptr; // 824E9C18: the first of the tree's nodes that plays an animation
            if (Of(m, mesh, u"Animations"))
            {
                const ScriptArray& all = Field<ScriptArray>(m, mesh, u"AnimTickArray");
                if (all.count <= 0)
                    throw NotWritten("a thing to smash whose animations have not begun");
                for (int32_t i = 0; i < all.count && !node; i++)
                    node = As(m, m.Use(At(all, i)), u"Engine.AnimNodeSequence");
            }
            if (!node)
                return m.Warn("a thing to smash without animations");
            int32_t &notes = Field<int32_t>(m, thing, u"NotifiesCount"), &steps = Field<int32_t>(m, thing, u"SmashStepsCount");
            notes = 0;
            if (ScriptObject* const animation = Of(m, *node, u"AnimSeq"))
            {
                const ScriptArray& all = Field<ScriptArray>(m, *animation, u"Notifies");
                const ObjectVariable& element = ElementOf(m, thing, u"AnimNotifies");
                ScriptArray& own = Field<ScriptArray>(m, thing, u"AnimNotifies");
                for (int32_t i = 0; i < all.count; i++)
                {
                    const Members note = InList(m, *animation, u"Notifies", all, i);
                    if (!As(m, m.Use(note.Get<ScriptObject*>(u"Notify")), u"SHGame.AnimNotifyEntityBase"))
                        continue;
                    InsertInArray(element, own, own.count, 1);
                    CopyValue(element, own.data + size_t(own.count - 1) * element.element_size, note.Data());
                    notes++;
                }
            }
            else
                m.Warn("a thing to smash whose animation is not there");
            steps = std::min(notes, Field<ScriptArray>(m, thing, u"SmashSteps").count);
            Field<ScriptObject*>(m, thing, u"CollisionComponent") = &mesh;
            SetCollisionType(m, state, thing, 2);
            Field<uint8_t>(m, thing, u"State") = 1;
            SetPhysics(m, state, thing, 0);
            WakeBodies(m, state, mesh, false); // function 452
        }

        // 82CB1AC8: the artificial intelligence hears that something is there
        void Introduce(ScriptMachine& m, EngineState& state, ScriptObject& what, const char16_t* service)
        {
            if (!state.thoughts)
                throw ScriptError("something for an artificial intelligence that is not there");
            ScriptObject* const agent = AgentOf(m, state, &what);
            ScriptObject& request = MakeThought(m, state, u"SHGameAI.SHAIServiceRequestAgentStatus");
            Field<ScriptObject*>(m, request, u"m_Agent") = agent;
            Field<ScriptName>(m, request, u"m_ServiceID") = m.NameFrom(service);
            PassToService(m, *state.thoughts, request);
        }

        // ---- Things that lie in the level ----

        void BeginPlace(ScriptMachine& m, EngineState& state, ScriptObject& place) // 82C34CD8, 82C3A6A0
        {
            constexpr uint8_t kFromTheBeginning = 0, kInTheLevel = 0;
            if (!Field<bool>(m, place, u"m_Valid"))
                return;
            const bool mystery = Is(m, place, u"SHGame.SHPickupFactory_Mystery");
            if (Field<uint8_t>(m, place, u"m_State") == 0)
                AppearIn(m, state, place, kFromTheBeginning, false);
            if (!Field<bool>(m, place, u"m_Enabled"))
            {
                if (mystery && Field<ScriptObject*>(m, place, u"m_MoviePlayer")) // 82C3A740
                    throw NotWritten("the film of a mystery that is not there yet");
                DisablePlace(m, state, place);
            }
            if (Field<uint8_t>(m, place, u"m_SpawnType") == kInTheLevel)
                EnterInteractions(m, state, place);
            KeepInSaves(m, state, place, u"SHGame.SHPickupFactorySaveData");
            if (mystery && Field<bool>(m, place, u"m_Enabled") && Field<bool>(m, place, u"m_Valid"))
                throw NotWritten("the film of a mystery that lies in the level"); // 82C3A7A0
        }

        void BeginStack(ScriptMachine& m, EngineState& state, ScriptObject& stack) // 82C3B450, 82C3C240
        {
            const bool weapons = Is(m, stack, u"SHGame.SHPickupStack_Weapon");
            if (bool& ready = Field<bool>(m, stack, u"m_Initialized"); !ready)
            {
                ready = true;
                const auto aim = [&](const Vector& at) { // 82353E40
                    ScriptArray& all = Field<ScriptArray>(m, stack, u"m_TarPoints");
                    InsertInArray(ElementOf(m, stack, u"m_TarPoints"), all, all.count, 1);
                    reinterpret_cast<Vector*>(all.data)[all.count - 1] = at;
                };
                ScriptObject& model = Needed(Of(m, stack, u"m_Model"));
                const Matrix& place = Field<Matrix>(m, model, u"LocalToWorld");
                aim({ place.m[3][0], place.m[3][1], place.m[3][2] });
                const ScriptArray& points = Field<ScriptArray>(m, stack, u"m_IntPoints");
                for (int32_t i = points.count; i-- > 0;)
                    if (ScriptObject* const point = m.Use(At(points, i)))
                        aim(Field<Vector>(m, *point, u"Location"));

                bool& valid = Field<bool>(m, stack, u"m_Valid");
                if (valid)
                {
                    ScriptObject& game = Needed(As(m, m.Use(Field<ScriptObject*>(m, Needed(WorldInfo(state)), u"Game")), u"SHGame.SHGameInfo"));
                    const Members on = Inside(m, stack, u"m_SpawnDifficulty");
                    const uint8_t now = on.Get<uint8_t>(u"m_BasedOn") == 0 ? GameDifficulty(m, state, game) : AdventureDifficulty(m, state, game);
                    valid = on.Get<bool>(now == 0 ? u"m_On1Easy" : now == 1 ? u"m_On2Normal" : u"m_On3Hard");
                }
                if (valid)
                {
                    EnterInteractions(m, state, stack);
                    if (state.touched)
                    {
                        ScriptObject* const mesh = &model;
                        MayGlow(m, state, *state.touched, stack, std::span(&mesh, 1));
                    }
                }
            }
            if (weapons)
                Field<int32_t>(m, stack, u"m_NextIndex") = 0;
        }

        // ---- Others ----

        void BeginCamera(ScriptMachine& m, ScriptObject& camera) // 82B43820
        {
            const Vector at = Field<Vector>(m, camera, u"Location");
            const Rotator turned = Field<Rotator>(m, camera, u"Rotation");
            Field<Rotator>(m, camera, u"InitRotation") = turned;
            for (const char16_t* none : { u"LocalRotation", u"ControlledActorRotation" })
                Field<Rotator>(m, camera, none) = {};
            for (const char16_t* none : { u"InputTranslation", u"AppliedInputTranslation" })
                Field<Vector>(m, camera, none) = {};
            if (ScriptObject* const with = Of(m, camera, u"ControlledActor"))
            {
                const Matrix place = ActorToWorld(m, *with);
                const auto& t = place.m;
                const float x = at.x - t[3][0], y = at.y - t[3][1], z = at.z - t[3][2];
                const auto along = [&](int axis) { return MulAdd(x, t[axis][0], MulAdd(t[axis][2], z, t[axis][1] * y)); };
                Field<Vector>(m, camera, u"LocalOffsetToControlledActor") = { along(0), along(1), along(2) };
            }
            const Members seen = Inside(m, camera, u"CachedPOV");
            seen.Get<Vector>(u"Location") = at, seen.Get<Rotator>(u"Rotation") = turned, seen.Get<float>(u"FOV") = Field<float>(m, camera, u"FOVAngle");
        }

        void BeginIdling(ScriptMachine& m, EngineState& state, ScriptObject& actor) // 82C32708
        {
            const ScriptName idle = Field<ScriptName>(m, actor, u"IdleAnimName"), kIdle = m.NameFrom(u"Idle");
            ScriptObject* const mesh = idle == ScriptName{} ? nullptr : As(m, Of(m, actor, u"SkeletalMeshComponent"), u"OurGameAnim.AnimSkelMeshComponent");
            ScriptObject* const branch = mesh ? AnyBranchNamed(m, *mesh, kIdle) : nullptr;
            const int32_t child = branch ? ChildNamed(m, *branch, kIdle, false) : -1;
            if (child == -1)
                return;
            for (ScriptObject* const node : Persons::SequencesBelow(m, *branch, child))
                SetSequence(m, state, *node, idle);
            PlayOnBranch(m, state, *branch, child, 0.0f, true, true, false);
        }

        void BeginObjective(ScriptMachine& m, EngineState& state, ScriptObject& objective) // 82ACBBA8
        {
            if (!Field<ScriptObject*>(m, objective, u"m_MapComponent"))
                return m.Warn("an objective without a mark on the map");
            ScriptObject* const page = DiaryPart(m, state, u"Objectives", u"SHGame.Objectives"); // 82AC9190
            if (!page)
                return;
            const Members own = Inside(m, objective, u"Record");
            const ScriptArray& all = Field<ScriptArray>(m, *page, u"Records");
            for (int32_t i = 0; i < all.count; i++) // 82ACA980
                if (const Members one = InList(m, *page, u"Records", all, i); one.Get<ScriptName>(u"TitleId") == own.Get<ScriptName>(u"TitleId"))
                {
                    if (one.Get<uint8_t>(u"State") < 3)
                        own.Get<uint8_t>(u"State") = one.Get<uint8_t>(u"State");
                    break;
                }
            AppendNew(m, *page, u"Objectives", &objective);
        }

        // 82C31A08: a plane that looks like fog takes over what its actor says about it. The actor's own script does not begin.
        void BeginFogPlane(ScriptMachine& m, EngineState& state, ScriptObject& actor)
        {
            ScriptObject& plane = Needed(Of(m, actor, u"FogPlane"));
            ScriptObject *const now = MaterialOf(m, plane, 0), *own = As(m, now, u"Engine.MaterialInstanceConstant");
            if (!own) // 82C31938
            {
                own = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), &actor, {}, nullptr);
                Field<ScriptObject*>(m, *own, u"Parent") = now; // function 436
                PaintMesh(m, state, plane, 0, own);
                MarkActor(m, state, actor, Change::Place);
            }
            SetMaterialNumber(m, *own, m.NameFrom(u"Density"), Field<float>(m, actor, u"FogStrength"));
            SetMaterialNumber(m, *own, m.NameFrom(u"DepthBlend"), -Field<float>(m, actor, u"DepthBlend"));
            SetMaterialNumber(m, *own, m.NameFrom(u"MaxFogIntensity"), Field<float>(m, actor, u"MaxFogIntensity"));
            const Vector& colour = Field<Vector>(m, actor, u"FogColor");
            SetMaterialColour(m, *own, m.NameFrom(u"Color"), { colour.x, colour.y, colour.z, 1.0f });
            MarkActor(m, state, actor, Change::Place);
        }
    }

    void EnterVolumes(ScriptMachine& m, EngineState& state, ScriptObject& actor, std::span<ScriptObject* const> volumes)
    {
        if (Is(m, actor, u"Engine.Volume") || Is(m, actor, u"Engine.WorldInfo")) // 82A0BD40
            return;
        ScriptObject*& current = Field<ScriptObject*>(m, actor, u"PhysicsVolume");
        const bool mark = Is(m, actor, u"Engine.NavigationPoint");
        if (mark) // 82673308
            current = Field<ScriptObject*>(m, Needed(WorldInfo(state)), u"PhysicsVolume");
        for (ScriptObject* const volume : volumes) // 825FC130
        {
            if (!volume || Field<bool>(m, *volume, u"bBlockActors"))
                continue;
            ScriptObject* const physics = As(m, volume, u"Engine.PhysicsVolume");
            const bool both = Field<bool>(m, actor, u"bCollideActors") && Field<bool>(m, *volume, u"bCollideActors"), all = Field<bool>(m, *volume, u"bProcessAllActors");
            if ((!both && !physics && !all) || !IsInVolume(m, state, *volume, Field<Vector>(m, actor, u"Location")))
                continue;
            if (both)
                Append(m, *volume, u"Touching", &actor), Append(m, actor, u"Touching", volume);
            if (physics && Field<int32_t>(m, *physics, u"Priority") > Field<int32_t>(m, Needed(current), u"Priority"))
                current = physics;
            if (all)
                m.Event(*volume, u"ProcessActorSetVolume", &actor);
        }
        if (mark && current)
            Field<bool>(m, actor, u"bMayCausePain") = Field<float>(m, *current, u"DamagePerSec") != 0.0f;
    }

    void BeforeAnyPlay(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        constexpr uint8_t kRigidBody = 10, kAfterBodies = 2;
        m.Event(actor, u"PreBeginPlay");
        if (Field<bool>(m, actor, u"bDeleteMe"))
            return;
        AfterMove(m, state, actor, !state.playing || state.level_enters, true);
        // lbz r11,151(r31); cl,r11,10; lbz r11,153(r31); cl,r11,2; beq; stb r10,153(r31)
        if (Field<uint8_t>(m, actor, u"Physics") == kRigidBody)
            Field<uint8_t>(m, actor, u"TickGroup") = kAfterBodies;
    }

    void BeforePlay(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (IsAny(m, actor, { u"GameFramework.GameCrowdAgent", u"SHGame.SHPawn" }))
            throw NotWritten("a special actor of a level before play begins");
        if (Is(m, actor, u"Engine.GameInfo"))
            return BeforeGame(m, state, actor);
        if (Is(m, actor, u"SHGame.SHDecalManager"))
            return PrepareMarks(m, actor);
        BeforeAnyPlay(m, state, actor);
        if (Is(m, actor, u"SHGame.SHPostAsyncTicker"))
            BeginMeetings(m, state);
        if (Is(m, actor, u"SHGame.EntityBase")) // 82B2C150, 826C8B30
        {
            ScriptObject* const mark = Of(m, actor, u"m_MapComponent");
            if (mark)
                DetachFrom(m, state, actor, *mark, true), AttachToActor(m, state, actor, mark);
        }
        else if (Is(m, actor, u"Engine.LevelStreamingVolume")) // 82C56698, 82C615D8
            if (std::ranges::find(state.streaming_areas, &actor) == state.streaming_areas.end())
                state.streaming_areas.push_back(&actor);
    }

    void BeginAnyPlay(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        m.Event(actor, u"PostBeginPlay");
        if (Field<bool>(m, actor, u"bDeleteMe"))
            return;
        m.Event(actor, u"SetInitialState");
        const uint8_t physics = Field<uint8_t>(m, actor, u"Physics");
        if (!Field<ScriptObject*>(m, actor, u"Base") && Field<bool>(m, actor, u"bCollideWorld") && Field<bool>(m, actor, u"bShouldBaseAtStartup") && (physics == 0 || physics == 5))
            FindBase(m, state, actor);
    }

    void ShowGlass(ScriptMachine& m, EngineState& state, ScriptObject& glass)
    {
        constexpr uint8_t kNoCollision = 1, kBlocksAll = 2;
        if (ScriptObject* const body = state.playing ? Of(m, glass, u"CollisionComponent") : nullptr)
        {
            SetBlockBodies(m, state, *body, false);
            SetCollision(m, state, glass, false, false, true);
            Field<ScriptObject*>(m, glass, u"CollisionComponent") = nullptr;
            Field<uint8_t>(m, glass, u"CollisionType") = kNoCollision;
        }
        ScriptObject*& mesh = Field<ScriptObject*>(m, glass, u"m_Mesh");
        if (m.Use(mesh))
            DetachFrom(m, state, glass, *mesh);
        const bool whole = Field<int32_t>(m, glass, u"m_Durability") >= 0;
        ScriptObject* const shape = Inside(m, glass, u"m_Assets").Get<ScriptObject*>(whole ? u"m_MeshNormal" : +u"m_MeshBroken");
        if (!shape)
            mesh = nullptr;
        else if (!mesh)
        {
            mesh = m.MakeObject(m.Program().Find(u"Engine.StaticMeshComponent"), &glass, {}, nullptr);
            Field<bool>(m, *mesh, u"bCastDynamicShadow") = Field<bool>(m, *mesh, u"CastShadow") = false;
        }
        if (!mesh)
            return;
        ChangeStaticMesh(m, state, *mesh, shape);
        SetLightEnvironment(m, state, *mesh, Of(m, glass, u"LightEnvironment"));
        AttachToActor(m, state, glass, mesh);
        if (!whole || !state.playing)
            return;
        Field<uint8_t>(m, glass, u"CollisionType") = kBlocksAll, Field<ScriptObject*>(m, glass, u"CollisionComponent") = mesh;
        SetCollision(m, state, glass, true, true, false);
        ScriptObject& body = Needed(Of(m, glass, u"CollisionComponent"));
        Field<bool>(m, body, u"BlockZeroExtent") = Field<bool>(m, body, u"BlockNonZeroExtent") = true;
        MakeBody(m, state, body, true);
        SetBlockBodies(m, state, body, true);
    }

    void StrikeGlass(ScriptMachine& m, EngineState& state, ScriptObject& glass, int32_t damage)
    {
        if ((Field<int32_t>(m, glass, u"m_Durability") -= damage) >= 0)
            return;
        ShowGlass(m, state, glass);
        const Members made_of = Inside(m, glass, u"m_Assets");
        const Vector at = Field<Vector>(m, glass, u"Location");
        if (ScriptObject* const info = WorldInfo(state))
            if (ScriptObject* const pool = As(m, Of(m, *info, u"MyEmitterPool"), u"SHGame.SHEmitterPool"))
                SpawnEffect(m, state, *pool, made_of.Get<ScriptObject*>(u"m_EffectGfx"), at, Field<Rotator>(m, glass, u"Rotation"));
        PlayFor(m, state, glass, made_of.Get<ScriptObject*>(u"m_EffectSfx"), at, true, false);
    }

    void InitEntity(ScriptMachine& m, EngineState& state, ScriptObject& entity)
    {
        if (!As(m, m.Use(Field<ScriptObject*>(m, Needed(WorldInfo(state)), u"Game")), u"SHGame.SHGameInfo")) // 82B2C398 has a list of those that wait for it
            throw NotWritten("a thing in a level without the game around it");
        Field<bool>(m, entity, u"m_IsInited") = true;
        if (Is(m, entity, u"SHGame.Door")) // 82B27B80
            InitDoor(m, state, entity);
        else if (Is(m, entity, u"SHGame.ActionPoint2"))
        {
            InitActions(m, state, entity);
            if (Is(m, entity, u"SHGame.ActionPoint2_HideSpot"))
                InitHiding(m, entity);
        }
        else if (Is(m, entity, u"SHGame.ActionPoint"))
        {
            InitPlace(m, state, entity);
            if (Is(m, entity, u"SHGame.Hidespot")) // 82B1A1B8
                Field<ScriptObject*>(m, entity, u"Intruder") = nullptr;
        }
        else if (Is(m, entity, u"SHGame.PushableObject"))
            InitPushed(m, state, entity);
        else if (Is(m, entity, u"SHGame.BreakableGlass")) // 82B2F570
        {
            KeepInSaves(m, state, entity, u"SHGame.BreakableGlassSaveData");
            if (state.playing)
                ShowGlass(m, state, entity);
        }
        else if (Is(m, entity, u"SHGame.Radio")) // 82B2F198
            KeepInSaves(m, state, entity, u"SHGame.RadioSaveData");
        else if (Is(m, entity, u"SHGame.SmashableActor"))
            InitSmashable(m, state, entity);
        else if (Is(m, entity, u"SHGame.WalkieTalkieTarget")) // 82B39088
            KeepInSaves(m, state, entity, u"SHGame.EntityBaseSaveData");
        else if (Is(m, entity, u"SHGameAI.SHAISphereOfInfluence")) // 82D000E8
            Introduce(m, state, entity, u"Memory");
        else if (IsAny(m, entity, { u"SHGame.TalkPrompt", u"SHGame.HiddenSoundObject", u"SHGame.ObjectCaster", u"SHGame.ProfiledItemsManager" })) // none of the game's levels has one
            throw NotWritten("a special thing in a level when play begins: " + PlainText(m.Program().Path(entity.type->id)));
    }

    void BeginPlay(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (Is(m, actor, u"Engine.StaticMeshActorBase")) // 825FC830
        {
            Field<bool>(m, actor, u"bScriptInitialized") = true;
            return;
        }
        if (IsAny(m, actor, { u"SHGame.SHSceneCapture2DActor", u"SHGame.SHSunActor", u"SHGame.SkeletalMeshSocketDataActor",
                              u"Engine.Pawn", u"Engine.Controller", u"Engine.Pylon" }))
            throw NotWritten("a special actor of a level when play begins: " + PlainText(m.Program().Path(actor.type->id)));
        if (Is(m, actor, u"Engine.GameInfo"))
            return BeginGame(m, state, actor);
        if (Is(m, actor, u"SHGame.PlaneVolumeFogActor"))
            return BeginFogPlane(m, state, actor);
        BeginAnyPlay(m, state, actor);
        const auto is = [&](const char16_t* cls) { return Is(m, actor, cls); };
        if (is(u"SHGame.EntityBase")) // 82B2C188
        {
            InitEntity(m, state, actor);
            if (bool& on = Field<bool>(m, actor, u"m_IsEnabled"); on)
                on = false, EnableEntity(m, state, actor);
            if (is(u"SHGame.SHObjective"))
                BeginObjective(m, state, actor);
            else if (is(u"SHGameAI.SHAISphereOfInfluenceSpawningZone")) // 82D00378
                Introduce(m, state, actor, u"DynamicSpawning");
        }
        else if (is(u"SHGame.SHTrigger")) // 82C3C520
        {
            if (Field<bool>(m, actor, u"m_OfferUse"))
                EnterInteractions(m, state, actor);
        }
        else if (is(u"SHGame.SHTriggerVolume")) // 82C3CAA8
            SwitchTrigger(m, state, actor, Field<bool>(m, actor, u"m_Enabled"));
        else if (is(u"Engine.Emitter")) // 828A5FB8
        {
            constexpr uint8_t kAfterUpdate = 3;
            if (ScriptObject* const particles = Of(m, actor, u"ParticleSystemComponent"); particles && Field<bool>(m, actor, u"bPostUpdateTickGroup"))
                Field<uint8_t>(m, *particles, u"TickGroup") = kAfterUpdate;
            if (is(u"SHGame.EmitterWeatherBase")) // 82C21AB0
            {
                if (bool& hidden = Field<bool>(m, actor, u"bHidden"); !hidden)
                {
                    hidden = Field<bool>(m, actor, u"bNetDirty") = true;
                    MarkActor(m, state, actor, Change::Everything);
                }
                m.Event(actor, u"ShutDown");
            }
        }
        else if (is(u"SHGame.SHCameraActor"))
            BeginCamera(m, actor);
        else if (is(u"SHGame.SHPickupFactory"))
            BeginPlace(m, state, actor);
        else if (is(u"SHGame.SHPickupStack"))
            BeginStack(m, state, actor);
        else if (is(u"SHGame.SHUVLightActor")) // 82C32A88
            ShowMarks(m, actor, 0.0f);
        else if (is(u"SHGame.SHUVMaterialModifyingVolume")) // 82C3E4E0
            LightMaterials(m, actor, 0.0f);
        else if (is(u"SHGame.SHSkeletalMeshActor"))
            BeginIdling(m, state, actor);
        else if (is(u"SHGame.PlayerSkeletalMeshActor")) // 82C73588
        {
            ScriptObject& light = Needed(Of(m, actor, u"LightEnvironment"));
            Field<bool>(m, actor, u"bUserEvironmentSettings") = Field<bool>(m, light, u"bEnabled");
        }
        else if (is(u"SHGame.SHDamageVolume")) // 82C3F8F8
        {
            if (!Field<bool>(m, actor, u"m_Enabled"))
                SetCollision(m, state, actor, false, Field<bool>(m, actor, u"bBlockActors"), false);
            Field<uint8_t>(m, actor, u"CollisionType") = 3;
            KeepInSaves(m, state, actor, u"SHGame.SHDamageVolumeSaveData");
        }
        else if (is(u"SHGame.SHVolumetricActor")) // 82C509D0
            PaintShaft(m, state, actor);
        else if (is(u"SHGame.SHDynamicSoundBase")) // 82C69580
            BeginDynamicSound(m, state, actor);
    }
}
