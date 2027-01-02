#include "newcomers.h"

#include "controller_turn.h"
#include "crowds.h"
#include "ai_orders.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "books.h"
#include "films.h"
#include "hands.h"
#include "game_turn.h"
#include "level_steps.h"
#include "mind_ends.h"
#include "notices.h"
#include "pickups.h"
#include "player_turn.h"
#include "poses.h"
#include "reach.h"
#include "sequences.h"
#include "socket_effects.h"
#include "statistics.h"
#include "text.h"
#include "thinking.h"
#include "wounds.h"
#include "tree_copies.h"
#include "weapon_animations.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace Native
{
    using namespace Steps;

    ScriptObject* LoaderOf(ScriptMachine& m, EngineState& state) // 82B9ECC8
    {
        for (ScriptObject* const one : state.subsystems)
            if (As(m, one, u"SHGame.LoadingSubsystem"))
                return one;
        return nullptr;
    }

    namespace
    {
        ScriptObject& Needed(ScriptMachine& m, ScriptObject& o, const char16_t* name)
        {
            ScriptObject* const what = m.Use(Field<ScriptObject*>(m, o, name));
            return what ? *what : throw ScriptError("somebody new without something they need");
        }
        bool IsPlayers(ScriptMachine& m, ScriptObject& person) { return As(m, Field<ScriptObject*>(m, person, u"Controller"), u"Engine.PlayerController") != nullptr; }

        // 82C23310: where a body can be hurt, one part for each solid body of its description that stands for a bone of the mesh, the last first
        void DescribeWounds(ScriptMachine& m, const EngineState& state, ScriptObject& model, ScriptObject& mesh, ScriptObject& description)
        {
            Field<ScriptObject*>(m, model, u"m_PhysAsset") = &description, Field<ScriptObject*>(m, model, u"m_SkelMesh") = &mesh;
            Field<Vector>(m, model, u"m_Scale") = {};
            const Members box = Inside(m, model, u"m_BBox");
            box.Get<Vector>(u"Min") = box.Get<Vector>(u"Max") = {}, box.Get<uint8_t>(u"IsValid") = 0;
            ScriptObject* const shape = Field<ScriptObject*>(m, mesh, u"SkeletalMesh");
            const std::vector<ScriptName>* const bones = shape ? &SkeletonOf(state, m.Use(shape)).bones : nullptr;
            const ScriptArray& setups = Field<ScriptArray>(m, *m.Use(&description), u"BodySetup");
            ScriptArray& all = Field<ScriptArray>(m, model, u"m_Data");
            ResizeArray(ElementOf(m, model, u"m_Data"), all, 0);
            for (int32_t i = setups.count; i-- > 0;)
            {
                ScriptObject& body = *m.Use(At(setups, i));
                const ScriptName name = Field<ScriptName>(m, body, u"BoneName");
                const auto bone = name != ScriptName{} && bones ? std::ranges::find(*bones, name) : std::vector<ScriptName>::const_iterator{};
                if (name == ScriptName{} || !bones || bone == bones->end())
                    continue; // the original writes this into its log
                ResizeArray(ElementOf(m, model, u"m_Data"), all, all.count + 1);
                const Members part = InList(m, model, u"m_Data", all, all.count - 1);
                part.Get<ScriptObject*>(u"m_RBodyDef") = &body, part.Get<int32_t>(u"m_RBodyIndex") = i, part.Get<int32_t>(u"m_BoneIndex") = int32_t(bone - bones->begin());
                ScriptObject* material = Field<ScriptObject*>(m, mesh, u"PhysMaterialOverride");
                if (!material)
                    material = Field<ScriptObject*>(m, body, u"PhysMaterial");
                part.Get<ScriptObject*>(u"m_PhysMaterial") = material ? material : Field<ScriptObject*>(m, *state.engine, u"DefaultPhysMaterial");
            }
        }

        // 82C1A578: a person has materials of their own, so that one can get wet or fade and others do not
        void GiveMaterials(ScriptMachine& m, EngineState& state, ScriptObject& person)
        {
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, person, u"Mesh"));
            ScriptObject* const shape = mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")) : nullptr;
            for (int32_t i = 0; shape && i < Field<ScriptArray>(m, *shape, u"Materials").count; i++)
            {
                ScriptObject* const usual = At(Field<ScriptArray>(m, *shape, u"Materials"), i);
                const auto name = [&](ScriptObject* o) { return o ? PathOf(m, o) : u"None"; };
                if (ScriptObject* const now = As(m, MaterialOf(m, *mesh, i), u"Engine.MaterialInstanceConstant"))
                {
                    ScriptObject* const parent = Field<ScriptObject*>(m, *now, u"Parent");
                    if (parent == usual || CompareText(name(parent), name(usual)) == 0)
                        continue;
                }
                ScriptObject* const made = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr);
                Field<ScriptObject*>(m, *made, u"Parent") = usual; // 82424E80
                PaintMesh(m, state, *mesh, i, made);
            }
        }

        // 82A97588: how many stages a mesh's tree has, and the state in which its person ends
        void FindLastState(ScriptMachine& m, ScriptObject& mesh)
        {
            // Function 716 goes through all states first to list what they can do. Here that is looked up when it is asked, and only its marks are left
            for (ScriptObject* stage = FirstStage(m, mesh); stage; stage = StageBelow(m, *stage))
                if (ScriptObject* const graph = m.Use(Field<ScriptObject*>(m, *stage, u"m_AnimGraph")))
                    StatesOf(m, *graph);
            Inside(m, mesh, u"IgnoredActions").Get<int32_t>(u"HashSize") = 16; // function 720, 82BAD810 (LeavesToOthers)
            int32_t& stages = Field<int32_t>(m, mesh, u"StageNum");
            stages = 0;
            ScriptObject*& last = Field<ScriptObject*>(m, mesh, u"TerminalState");
            ScriptObject* const first = FirstStage(m, mesh);
            for (ScriptObject* stage = first; stage; stage = StageBelow(m, *stage), stages++)
                if (ScriptObject* const graph = Field<ScriptObject*>(m, *stage, u"m_AnimGraph"); graph && !last)
                    last = Field<ScriptObject*>(m, *m.Use(graph), u"TerminalState");
            if (ScriptObject* const kind = m.Use(Field<ScriptObject*>(m, mesh, u"TerminalStateClass")); kind && !last && m.Program().IsA(kind->stored, m.Program().Find(u"OurGameAnim.AnimStateTerminal")))
                last = m.MakeObject(kind->stored, &mesh, {}, nullptr);
            if (last && first)
                JoinState(m, *m.Use(last), *first);
            else
                last = nullptr;
        }

        // 82BAD950: a person's mesh begins with nothing in the hands and looking around
        void BeginPersonsMesh(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
        {
            constexpr uint32_t kAdding = 1024;
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"Engine.Pawn");
            if (!person || Field<ScriptObject*>(m, *person, u"Mesh") != &mesh)
                return;
            LetLook(m, mesh, false);
            StopAiming(m, mesh, 0.0f);
            SetWeapon(m, state, mesh, {}, true);
            Field<bool>(m, mesh, u"bRequestedWeaponName") = false;
            Persons::PlaceMesh(m, state, mesh, true);
            const ScriptName left = Persons::Named(m, u"LeftHandIK");
            EachControl(m, mesh, [&](ScriptObject& control, ScriptName) {
                if (Field<ScriptName>(m, control, u"ControlName") == left)
                    SetControl(m, control, false);
            });
            Field<bool>(m, mesh, u"bIsLeftHandIK") = false;
            if (!IsForbidden(m, mesh, kAdding))
                if (ScriptObject* const branch = AnyBranchNamed(m, mesh, Persons::Named(m, u"Items_ADD")))
                    PlayOnBranch(m, state, *branch, 0, 0.0f);
            Field<Vector>(m, mesh, u"PreviousPawnLocation") = Field<Vector>(m, *person, u"Location");
            Field<float>(m, mesh, u"PawnSpeedZ") = 0.0f;
        }

        // 82C1AE30: somebody has their turn after whoever controls them, and both before all others
        void PutBehindController(ScriptMachine& m, EngineState& state, ScriptObject& person)
        {
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, person, u"Controller"));
            if (IsLeaving(m, person) || !controller)
                return;
            const auto level = [&](ScriptObject& o) -> Level& {
                const auto it = std::ranges::find_if(state.levels, [&](const Level& l) { return l.object == Field<ScriptObject*>(m, o, u"Outer"); });
                return it != state.levels.end() ? *it : throw ScriptError("somebody in no level");
            };
            const auto place = [](const Level& l, const ScriptObject* o) {
                const auto it = std::find(l.actors.begin() + ptrdiff_t(std::min(l.first_dynamic, l.actors.size())), l.actors.end(), o);
                return it != l.actors.end() ? size_t(it - l.actors.begin()) : throw ScriptError("somebody who is not in their level");
            };
            Level& here = level(person);
            const size_t own = place(here, &person), theirs = place(level(*controller), controller);
            if (theirs == here.first_dynamic && own == theirs + 1)
                return;
            for (const size_t gone : { std::max(own, theirs), std::min(own, theirs) })
                if (gone < here.actors.size())
                    here.actors.erase(here.actors.begin() + ptrdiff_t(gone));
            here.actors.insert(here.actors.begin() + ptrdiff_t(here.first_dynamic), { controller, &person });
        }

        // SHPawn.OnPossess, 82C1A998: somebody is controlled from now on
        void Possessed(ScriptMachine& m, EngineState& state, ScriptObject& person)
        {
            constexpr uint8_t kMonster = 1; // SHTypes.EPawnSuperType
            PutBehindController(m, state, person);
            const auto enlist = [&](const char16_t* list) {
                if (state.entities)
                    AppendNew(m, *state.entities, list, &person), Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
            };
            enlist(u"m_Pawns");
            if (IsPlayers(m, person))
            {
                if (state.touched)
                    AppendNew(m, *state.touched, u"m_Instigators", &person);
                Field<bool>(m, person, u"m_CountIntoStatistics") = false;
                return;
            }
            if (!Field<ScriptObject*>(m, person, u"Controller"))
                throw ScriptError("somebody controlled by nobody");
            enlist(u"m_HiddenSounds");
            if (Field<uint8_t>(m, person, u"m_SuperType") == kMonster)
                CountPerson(m, state, person, u"enemy.spawned.*", 1, 1);
        }

        // SHPawn.OnUnpossess, 82C1AAC0: and by nobody any more
        void Unpossessed(ScriptMachine& m, EngineState& state, ScriptObject& person)
        {
            constexpr int32_t kOver = 4; // of an action
            const auto clear = [&](const char16_t* list) { ResizeArray(ElementOf(m, person, list), Field<ScriptArray>(m, person, list), 0); };
            const ScriptArray& actions = Field<ScriptArray>(m, person, u"m_ActiveActions");
            for (int32_t i = 0; i < actions.count; i++)
                if (ScriptObject* const action = m.Use(At(actions, i)))
                    Field<int32_t>(m, *action, u"m_Status") = kOver; // function 328, 82A613A0
                else
                    throw ScriptError("somebody who does nothing at all");
            clear(u"m_ActiveActions");
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, person, u"Controller"));
            if (controller && !Field<bool>(m, *controller, u"bIsPlayer") && !Field<bool>(m, person, u"m_ReadyToDestroy")) // function 364, 8267D490
                DropMind(m, state, person);
            const auto strike_off = [&](const char16_t* list) {
                if (!state.entities)
                    return;
                ScriptArray& all = Field<ScriptArray>(m, *state.entities, list);
                const int32_t before = all.count;
                for (int32_t i = 0; i < all.count;) // 823FD870: the last one takes the place
                    if (At(all, i) == &person)
                    {
                        reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1);
                        ResizeArray(ElementOf(m, *state.entities, list), all, all.count - 1);
                    }
                    else
                        i++;
                if (all.count != before)
                    Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
            };
            strike_off(u"m_Pawns");
            ScriptObject* const by = Field<ScriptObject*>(m, person, u"Controller");
            if (!by)
                throw ScriptError("somebody whom nobody controlled");
            if (!Is(m, *by, u"Engine.PlayerController"))
                strike_off(u"m_HiddenSounds");
            else if (state.touched)
                ForgetWhoTouches(m, *state.touched, person);
            const ScriptArray& bats = Field<ScriptArray>(m, person, u"m_SpawnedBats");
            for (int32_t i = 0; i < bats.count; i++)
                if (ScriptObject* const bat = At(bats, i))
                    RemoveActor(m, state, *bat);
            clear(u"m_SpawnedBats");
            if (ScriptObject* const sockets = m.Use(Field<ScriptObject*>(m, person, u"SocketDataInstances")))
                RemoveSocketEffects(m, state, *sockets);
        }

        // Controller.SetFocalPoint, 8259A8F0 and 8249D718: a place, also as the actor sees it that it moves with
        void LookAt(ScriptMachine& m, ScriptObject& controller, const Vector& to, bool with_base)
        {
            const Members place = Inside(m, controller, u"FocalPosition");
            ScriptObject* const person = Field<ScriptObject*>(m, controller, u"Pawn");
            ScriptObject* const base = with_base && person ? Field<ScriptObject*>(m, *m.Use(person), u"Base") : nullptr;
            SetBasedPlace(m, place, base, to);
        }


        bool Wants(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& like) // the middle of 82C724C8: somebody comes
        {
            constexpr uint8_t kNoTeam = 255, kKnowsPlayer = 1, kSeesPlayer = 2;
            ScriptObject& place = Needed(m, op, u"m_SpawnPoint");
            const Vector at = Field<Vector>(m, place, u"Location");
            const Rotator turn = Field<Rotator>(m, place, u"Rotation");
            ScriptObject* const made = MakeActor(m, state, Persons::ClassObject(m, like.type->id), nullptr, {}, at, turn, &like, false, nullptr);
            ScriptObject* const person = As(m, made, u"SHGame.SHPawn");
            if (!person)
                return false;
            CountInFrame(m, state, *person);
            Field<bool>(m, *person, u"m_CountIntoStatistics") = Field<bool>(m, op, u"m_CountIntoStatistics");
            Field<std::u16string>(m, *person, u"m_PrerequisityForLoad") = ModelOfKind(m, Field<uint8_t>(m, op, u"m_PawnType"));

            const DefinitionId kind = m.Program().Find(u"SHGame.SHAIController");
            const Vector there = Field<Vector>(m, place, u"Location");
            const Rotator turned = Field<Rotator>(m, place, u"Rotation");
            ScriptObject* const mind = MakeActor(m, state, Persons::ClassObject(m, kind), nullptr, {}, there, turned, nullptr, false, nullptr);
            if (!mind)
                return false;
            m.Tell(*mind, u"SetTeam", int32_t(kNoTeam));
            m.Tell(*mind, u"Possess", person, false);
            m.Tell(Needed(m, *WorldInfo(state), u"Game"), u"AddDefaultInventory", person);

            ScriptObject* const controller = FirstPlayer(m, state);
            if (ScriptObject* const player = controller ? As(m, Field<ScriptObject*>(m, *controller, u"Pawn"), u"SHGame.SHPawn") : nullptr)
            {
                ScriptObject* const agent = As(m, AgentOf(m, state, player), u"SHGameAI.AIAgentPawn");
                const uint8_t setting = Field<uint8_t>(m, op, u"m_EnemySetting");
                if (setting == kKnowsPlayer || setting == kSeesPlayer)
                    PassOrder(m, *mind, EnemyRequest(m, state, agent));
                if (setting == kSeesPlayer)
                    m.Event(*mind, u"SeePlayer", player);
            }
            if (!Field<bool>(m, op, u"m_TurnAIOn"))
            {
                ScriptObject& request = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlSetAI");
                Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr, Field<bool>(m, request, u"m_Value") = false;
                PassOrder(m, *mind, request);
            }
            Field<bool>(m, op, u"m_Spawned") = true;
            if (Field<bool>(m, op, u"m_SaveAutomatially"))
                KeepInSaves(m, state, *person, u"SHGame.SHPawnSaveData");

            const std::u16string link = u"Spawned";
            for (ScriptObject** const variable : Objects(m, state, op, &link))
                *variable = person;
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                const Members one = InList(m, op, u"VariableLinks", links, i);
                if (CompareText(one.Get<std::u16string>(u"LinkDesc"), link) != 0)
                    continue;
                const ScriptArray& variables = one.Get<ScriptArray>(u"LinkedVariables");
                for (int32_t k = 0; k < variables.count; k++)
                    if (ScriptObject* const variable = m.Use(At(variables, k)))
                    {
                        ScriptArray& names = Field<ScriptArray>(m, *person, u"m_MyNamedVariables");
                        InsertInArray(ElementOf(m, *person, u"m_MyNamedVariables"), names, names.count, 1);
                        reinterpret_cast<ScriptName*>(names.data)[names.count - 1] = Field<ScriptName>(m, *variable, u"VarName");
                    }
            }
            SayThatThere(m, state, *person, 0);
            Output(m, op, 0).Get<bool>(u"bHasImpulse") = true;
            return true;
        }
    }

    ScriptObject& EnemyRequest(ScriptMachine& m, EngineState& state, ScriptObject* enemy)
    {
        ScriptObject& request = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlSetEnemy");
        Field<ScriptObject*>(m, request, u"m_Enemy") = enemy, Field<ScriptObject*>(m, request, u"m_AffectedPawn") = nullptr;
        return request;
    }

    void CountInFrame(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        ScriptObject* const loader = LoaderOf(m, state);
        if (!loader)
            return;
        ScriptArray& names = Field<ScriptArray>(m, *loader, u"m_ThisFrameSpawnedPawns");
        InsertInArray(ElementOf(m, *loader, u"m_ThisFrameSpawnedPawns"), names, names.count, 1);
        reinterpret_cast<std::u16string*>(names.data)[names.count - 1] = PathOf(m, &person);
    }

    void SayThatLost(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        const std::vector<ScriptObject*> events = AllInside(m, state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0], u"SHGame.SeqEvent_PawnKilledByStreaming"); // 82C1FE50
        for (size_t i = events.size(); i-- > 0;)
            RaiseEvent(m, state, *events[i], &person, nullptr, 0);
    }

    void SayThatThere(ScriptMachine& m, EngineState& state, ScriptObject& person, int32_t output)
    {
        const Level& main = state.levels.at(0);
        const std::vector<ScriptObject*> waiting = AllInside(m, main.graphs.empty() ? nullptr : main.graphs[0], u"SHGame.SeqEvent_PawnLoaded");
        for (size_t i = waiting.size(); i-- > 0;)
            RaiseEvent(m, state, *waiting[i], &person, &person, output);
    }

    void DropMind(ScriptMachine& m, EngineState& state, ScriptObject& person)
    {
        constexpr uint8_t kMonster = 1; // SHTypes.EPawnSuperType
        Field<bool>(m, person, u"m_ReadyToDestroy") = true;
        if (Field<uint8_t>(m, person, u"m_SuperType") == kMonster && Field<int32_t>(m, person, u"Health") > 0 && !HasPawnState(m, person, 12) && !HasPawnState(m, person, 11))
            CountPerson(m, state, person, u"enemy.escaped.*", 1, 1);
        ScriptObject* const thinker = TakesOrders(m, m.Use(Field<ScriptObject*>(m, person, u"Controller")));
        if (ScriptObject* const mind = thinker ? m.Use(Field<ScriptObject*>(m, *thinker, u"m_BrainWrapper")) : nullptr)
        {
            // Its thoughts are told, have one more turn, and end
            ScriptObject* const agent = As(m, AgentOf(m, state, &person), u"SHGameAI.AIAgentPawn");
            ScriptObject& off = MakeThought(m, state, u"SHGameAI.AIServiceRequestScriptControlSetAI"); // 82B128C8
            Field<ScriptObject*>(m, off, u"m_AffectedPawn") = agent, Field<bool>(m, off, u"m_Value") = false;
            PassToService(m, *mind, off);
            TickMind(m, state, *mind);
            if (uint8_t& life = Field<uint8_t>(m, *mind, u"m_Status"); life == 2 || life == 3) // 82A75F48
                EndMind(m, state, *mind);
            else if (life != 0)
                life = 4;
        }
    }

    bool MayAppear(ScriptMachine& m, ScriptObject& like)
    {
        if (Is(m, like, u"Engine.Controller"))
            return Is(m, like, u"SHGame.SHAIController") || Is(m, like, u"SHGame.SHPlayerController"); // their functions 388, 484, 488 and 592 are the same
        // Another that function 488 makes something for: 82C27438, for a miner that things fall from
        return Is(m, like, u"SHGame.SHPawn") && !(Is(m, like, u"SHGame.SHPawnMinerBase") && Field<ScriptObject*>(m, like, u"m_DebrisTemplate"));
    }

    void CountNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (Is(m, actor, u"Engine.Controller"))
            Field<int32_t>(m, actor, u"PlayerNum") = state.controllers_made++;
    }

    void PrepareNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (!Is(m, actor, u"SHGame.SHPawn"))
            return;
        Field<Rotator>(m, actor, u"ViewRotation") = Field<Rotator>(m, actor, u"Rotation");
        ScriptObject*& model = Field<ScriptObject*>(m, actor, u"m_DmgModel");
        ScriptObject* const description = m.Use(Field<ScriptObject*>(m, actor, u"m_DmgModelDef"));
        if (!model && description)
        {
            model = m.MakeObject(m.Program().Find(u"SHGame.SHPawnDamageModel"), &actor, {}, nullptr);
            DescribeWounds(m, state, *model, Needed(m, actor, u"Mesh"), *description);
        }
    }

    void WelcomeNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        const bool gone = Field<bool>(m, actor, u"bDeleteMe");
        ScriptObject& info = *WorldInfo(state);
        if (Is(m, actor, u"Engine.Controller"))
        {
            if (!gone)
                Field<ScriptObject*>(m, actor, u"NextController") = std::exchange(Field<ScriptObject*>(m, info, u"ControllerList"), &actor);
            return;
        }
        if (!Is(m, actor, u"SHGame.SHPawn"))
            return;
        if (!gone) // 82766978: first among all, once
        {
            LeaveWorld(m, state, actor);
            Field<ScriptObject*>(m, actor, u"NextPawn") = std::exchange(Field<ScriptObject*>(m, info, u"PawnList"), &actor);
        }
        const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, actor, u"Rotation"), {});
        for (const char16_t* one : { u"LookDirection", u"AimDirection", u"BodyDirection" })
            Field<Vector>(m, actor, one) = { axes.m[0][0], axes.m[0][1], axes.m[0][2] };
        state.death_is_shown = false;
        GiveMaterials(m, state, actor);
        Field<bool>(m, actor, u"DefaultShadowCastSettings") = Field<bool>(m, Needed(m, actor, u"Mesh"), u"CastShadow");
        if (!Is(m, actor, u"SHGame.SHPlayerPawn"))
            return;
        // 82C24B40: whole, and nothing hunts them
        Field<bool>(m, actor, u"bKilledByShadeMass") = Field<bool>(m, actor, u"ChaseState") = false;
        Field<float>(m, actor, u"ChaseDistanceRatio") = 0.0f;
        const ScriptArray& materials = Field<ScriptArray>(m, Needed(m, actor, u"Mesh"), u"Materials");
        for (int32_t i = 0; i < materials.count; i++)
            if (ScriptObject* const one = At(materials, i); one && Is(m, *m.Use(one), u"Engine.MaterialInstanceConstant"))
                SetMaterialNumber(m, *one, m.NameFrom(u"codeDissolveRatio"), -0.01f), SetMaterialNumber(m, *one, m.NameFrom(u"MaskClamp"), 0.0f);
        if (Is(m, actor, u"SHGame.SHPawnCharlesBase")) // 82C24790
            Field<ScriptObject*>(m, actor, u"HeartBeatEffect") = m.MakeObject(m.Program().Find(u"SHGame.HeartBeat"), &actor, {}, nullptr);
    }

    void LeaveWorld(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        const bool controller = Is(m, actor, u"Engine.Controller");
        const char16_t* const next = controller ? u"NextController" : u"NextPawn";
        ScriptObject** place = &Field<ScriptObject*>(m, *WorldInfo(state), controller ? u"ControllerList" : u"PawnList");
        while (*place && *place != &actor)
            place = &Field<ScriptObject*>(m, **place, next);
        if (*place)
            *place = Field<ScriptObject*>(m, actor, next);
    }

    void BeginBoneMesh(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (ScriptObject* const pattern = Field<ScriptObject*>(m, mesh, u"AnimTreeTemplate"); pattern && !Field<ScriptObject*>(m, mesh, u"Animations"))
        {
            GiveTree(m, state, mesh, pattern);
            PoseMesh(m, state, mesh, 0.0f);
            if (Field<bool>(m, mesh, u"bAttached"))
                MoveComponent(m, state, mesh);
        }
    }

    void BeginStages(ScriptMachine& m, EngineState& state, ScriptObject& mesh)
    {
        if (Is(m, mesh, u"OurGameAnim.AnimSkelMeshComponent"))
            FindLastState(m, mesh);
        if (Is(m, mesh, u"SHGame.SHAnimSkelMeshComponent"))
            BeginPersonsMesh(m, state, mesh);
    }

    ScriptObject* BringSaved(ScriptMachine& m, EngineState& state, ScriptObject& data)
    {
        constexpr int32_t kCounts = 3, kLooks = 4; // the first versions that say who counts, and like whom they are
        constexpr int32_t kNoTeam = 255;
        const int32_t version = Field<int32_t>(m, data, u"Version");
        if (version < 1)
            return nullptr;
        ScriptObject* const like = version >= kLooks ? m.Use(FindObject(m, Field<std::u16string>(m, data, u"PawnArchetype"), Persons::ClassObject(m, m.Program().Find(u"SHGame.SHPawn")), false)) : nullptr;
        DefinitionId kind = like ? like->type->id : m.Program().Find(Field<std::u16string>(m, data, u"PawnClassName"));
        const auto cleared_away = [&] { // a class whose package is no longer there, such as that of a monster of an earlier chapter
            const ScriptObject* const usual = m.World().Refer(kind.package, std::get<ClassDefinition>(m.Program().Get(kind).what).default_object);
            return m.World().is_there && usual && !m.World().is_there(*usual);
        };
        if (!kind || !m.Program().IsClass(kind) || !m.Program().IsA(kind, m.Program().Find(u"SHGame.SHPawn")) || (!like && cleared_away()))
        {
            m.Warn("somebody in a saved game of a kind that is not known");
            return nullptr;
        }
        const bool played = Field<bool>(m, data, u"PlayerPawn");
        if (played) // the body that the player has until then goes
        {
            if (ScriptObject* const player = FirstPlayer(m, state))
            {
                ScriptObject* const before = m.Use(Field<ScriptObject*>(m, *player, u"Pawn"));
                m.Tell(*player, u"UnPossess");
                if (before)
                    RemoveActor(m, state, *before);
            }
            else
                m.Warn("somebody in a saved game whom no player plays");
        }
        const Vector at = Field<Vector>(m, data, u"Location");
        const Rotator turn = Field<Rotator>(m, data, u"Rotation");
        ScriptObject* const person = As(m, MakeActor(m, state, Persons::ClassObject(m, kind), nullptr, {}, at, turn, like, true, nullptr), u"SHGame.SHPawn");
        if (!person)
            return nullptr;
        Field<int32_t>(m, *person, u"Health") = WholeNumber(Field<float>(m, data, u"Health"));
        const Matrix axes = Matrix::FromRotationAndOrigin(turn, {});
        for (const char16_t* one : { u"LookDirection", u"AimDirection", u"BodyDirection" })
            Field<Vector>(m, *person, one) = { axes.m[0][0], axes.m[0][1], axes.m[0][2] };
        if (version >= kCounts)
            Field<bool>(m, *person, u"m_CountIntoStatistics") = Field<bool>(m, data, u"CountIntoStatistics");
        if (played)
        {
            if (ScriptObject* const player = FirstPlayer(m, state))
                m.Tell(*player, u"Possess", person, false);
        }
        else if (ScriptObject* const mind = MakeActor(m, state, Persons::ClassObject(m, m.Program().Find(u"SHGame.SHAIController")), nullptr, {}, at, turn, nullptr, false, nullptr))
        {
            m.Tell(*mind, u"SetTeam", kNoTeam);
            m.Tell(*mind, u"Possess", person, false);
            KeepInSaves(m, state, *person, u"SHGame.SHPawnSaveData");
        }
        m.Tell(Needed(m, *WorldInfo(state), u"Game"), u"AddDefaultInventory", person);
        return person;
    }

    // What somebody loaded was like: SHPawn.Load, 82C13E00
    void LoadPerson(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& data)
    {
        constexpr int32_t kCounts = 3; // the first version that says who counts
        constexpr uint8_t kMonster = 1, kKnowsPlayer = 1, kSeesPlayer = 2;
        if (Field<int32_t>(m, data, u"Version") >= kCounts)
            Field<bool>(m, person, u"m_CountIntoStatistics") = Field<bool>(m, data, u"CountIntoStatistics");
        ScriptObject* const mind = m.Use(Field<ScriptObject*>(m, person, u"Controller"));
        const bool player = mind && Field<bool>(m, *mind, u"bIsPlayer"); // function 364
        if (player)
        {
            Field<int32_t>(m, person, u"Health") = std::exchange(state.healed, false) ? Field<int32_t>(m, person, u"HealthMax") : WholeNumber(Field<float>(m, data, u"Health"));
            if (As(m, mind, u"Engine.PlayerController"))
                m.Tell(*mind, u"ResetCameraMode");
            ScriptObject* const game = GameOf(m, state);
            if (ScriptObject* const diary = game ? m.Use(Field<ScriptObject*>(m, *game, u"BookCase")) : nullptr)
                PrepareBooks(m, state, *diary);
        }
        ScriptObject& mesh = Needed(m, person, u"Mesh");
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
        if (const std::u16string& looks = Field<std::u16string>(m, data, u"ModelName"); CompareText(looks, shape ? PathOf(m, shape) : u"None") != 0)
        {
            if (ScriptObject* const other = m.Use(FindObject(m, looks, Persons::ClassObject(m, m.Program().Find(u"Engine.SkeletalMesh")), false)))
                ChangeBoneMesh(m, state, mesh, other, false);
            else
                m.Warn("somebody in a saved game with looks that are not there");
        }
        RenewWounds(m, state, Needed(m, person, u"m_HitEffect"));
        ScriptArray& names = Field<ScriptArray>(m, person, u"m_MyNamedVariables");
        CopyValue(VariableOf(m, *person.type, u"m_MyNamedVariables"), reinterpret_cast<std::byte*>(&names), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, data, u"m_MyNamedVariables")));
        if (player)
            return;
        if (Field<uint8_t>(m, person, u"m_SuperType") == kMonster) // loading is no new meeting
            CountPerson(m, state, person, u"enemy.spawned.*", -1, -1), CountPerson(m, state, person, u"enemy.escaped.*", -1, -1);

        ScriptObject* const controller = FirstPlayer(m, state);
        if (ScriptObject* const enemy = controller ? As(m, Field<ScriptObject*>(m, *controller, u"Pawn"), u"SHGame.SHPlayerPawn") : nullptr)
        {
            ScriptObject* const agent = As(m, AgentOf(m, state, enemy), u"SHGameAI.AIAgentPawn");
            const uint8_t setting = Field<uint8_t>(m, data, u"EnemySetting");
            if (setting == kKnowsPlayer || setting == kSeesPlayer)
                GiveOrder(m, person, EnemyRequest(m, state, agent));
            if (setting == kSeesPlayer)
                m.Event(mind ? *mind : throw ScriptError("somebody without a mind who sees the player"), u"SeePlayer", enemy);
        }
        const Level& main = state.levels.at(0);
        if (names.count > 0 && !main.graphs.empty() && main.graphs[0]) // level scripts know them by these names
        {
            std::vector<ScriptObject*> variables;
            for (int32_t i = 0; i < names.count; i++)
                VariablesNamed(m, *main.graphs[0], reinterpret_cast<const ScriptName*>(names.data)[i], true, variables);
            for (ScriptObject* const variable : variables)
                for (int32_t i = 0; ScriptObject** const place = ObjectOf(m, state, *variable, i); i++)
                    *place = &person;
        }
        SayThatThere(m, state, person, 1);
    }

    std::u16string ModelOfKind(ScriptMachine& m, uint8_t kind)
    {
        constexpr const char16_t* kAny = nullptr;
        // Those without a name are any of the ones behind them
        static constexpr const char16_t* kModels[] = {
            kAny, u"Screamer.GreyHairA", u"Screamer.GreyHairB", u"Screamer.normala", u"Screamer.NormalB", u"Shade.Shade", kAny, u"Miner.blood", u"Miner.Normal", u"Miner.normala", u"Miner.ScarredA", u"Miner.ScarredB",
            u"Juggernaut.Normal", u"Juggernaut.PlayerJuggernaut", u"Napier.Napier", u"Sewell.Sewell", u"Shadow.Shadow", kAny, u"ShadowDoll.DollA", u"ShadowDoll.DollB", u"ShadowDoll.DollC", kAny, u"Brawler.Normal",
            u"Brawler.normala", kAny, u"Stabber.Normal", u"Stabber.normala", u"Bogeyman.Bogeyman", u"AnneMarie.AnneMarie", u"Homer.Homer", u"JPSater.Normal" };
        for (;;)
        {
            if (kind >= std::size(kModels))
                kind = 0;
            if (const char16_t* const name = kModels[kind])
                return u"MonsterArchetype_" + std::u16string(name) + u".Default";
            const float choices = kind == 17 ? 2.0f : kind == 0 || kind == 6 ? 3.0f : 1.0f; // not all of them: the first miner and the last ones are never among them
            kind = uint8_t(kind + (kind == 6 ? 2 : 1) + WholeNumber(float(m.random.Next()) * (choices * 0x1p-15f)));
        }
    }

    void AskForNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        CallTargets(m, state, op);
        ScriptObject*& like = Field<ScriptObject*>(m, op, u"m_PawnArchetype");
        if (like)
            return;
        std::u16string& name = Field<std::u16string>(m, op, u"m_PawnArchetypeName");
        like = As(m, m.World().Find(name), u"SHGame.SHPawn");
        ScriptObject* const loader = like ? nullptr : LoaderOf(m, state);
        if (!loader)
            return;
        name = ModelOfKind(m, Field<uint8_t>(m, op, u"m_PawnType"));
        const int32_t number = AskForObject(m, state, *loader, name, { &op, m.NameFrom(u"AsyncLoadComplete") }, nullptr);
        Field<int32_t>(m, op, u"m_UniqueLoadingID") = number;
    }

    bool BringNewcomer(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        if (Field<ScriptObject*>(m, op, u"m_SpawnPoint") && !(Field<bool>(m, op, u"m_SaveAutomatially") && Field<bool>(m, op, u"m_Spawned")))
        {
            ScriptObject* const like = m.Use(Field<ScriptObject*>(m, op, u"m_PawnArchetype"));
            if (!like)
                return false;
            if (ScriptObject* const loader = LoaderOf(m, state)) // 82CB7A40: not too many at once
                if (Field<ScriptArray>(m, *loader, u"m_ThisFrameSpawnedPawns").count >= Field<int32_t>(m, *loader, u"m_FrameSpawnedPawnsLimit"))
                    return false;
            if (Is(m, *like, u"SHGame.SHPawn"))
                Wants(m, state, op, *like);
        }
        if (!Field<bool>(m, op, u"m_Preloaded"))
            Field<ScriptObject*>(m, op, u"m_PawnArchetype") = nullptr;
        return true;
    }

    void SetAnchor(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject* next)
    {
        const auto now = [&] {
            ScriptObject* const info = WorldInfo(state);
            return info ? Field<float>(m, *info, u"TimeSeconds") : throw ScriptError("the time of no world");
        };
        ScriptObject*& at = Field<ScriptObject*>(m, person, u"Anchor");
        if (at && Field<ScriptObject*>(m, *m.Use(at), u"AnchoredPawn") == &person)
            Field<ScriptObject*>(m, *at, u"AnchoredPawn") = nullptr, Field<float>(m, *at, u"LastAnchoredPawnTime") = now();
        at = next;
        if (!next)
            return;
        Field<ScriptObject*>(m, person, u"LastAnchor") = next, Field<float>(m, person, u"LastValidAnchorTime") = now();
        if (!IsPlayers(m, person)) // function 732 of the controller
            Field<ScriptObject*>(m, *next, u"AnchoredPawn") = &person;
    }

    namespace
    {
        // 82B9EFC0: a package has come, or cannot
        void RequestDone(ScriptMachine& m, EngineState& state, ScriptObject* package, int32_t number)
        {
            constexpr const char16_t* kHolders = u"m_CallbackHolders";
            ScriptObject* const loader = LoaderOf(m, state);
            if (!loader)
                return;
            ScriptArray& all = Field<ScriptArray>(m, *loader, kHolders);
            int32_t which = 0;
            while (which < all.count && InList(m, *loader, kHolders, all, which).Get<int32_t>(u"m_ID") != number)
                which++;
            if (which >= all.count)
                return;
            if (package)
            {
                const Members one = InList(m, *loader, kHolders, all, which);
                const std::u16string& path = one.Get<std::u16string>(u"m_ResourceName");
                ScriptObject* const come = path.empty() ? package : m.Use(FindObject(m, path, nullptr, false));
                const ScriptDelegate tell = one.Get<ScriptDelegate>(u"m_Delegate");
                ScriptObject* const about = one.Get<ScriptObject*>(u"m_CustomData");
                if (tell.object && !m.Use(tell.object)->pending_kill)
                {
                    const ScriptFunction* const f = m.FindFunction(*tell.object, tell.function);
                    if (!f || f->parameters.size() != 3)
                        throw ScriptError("nobody hears that something has been loaded");
                    alignas(16) std::byte block[64]{};
                    if (f->type->size > sizeof(block))
                        throw ScriptError("somebody who hears that something has been loaded with other parameters");
                    *reinterpret_cast<ScriptObject**>(block + f->parameters[0]->offset) = come;
                    *reinterpret_cast<ScriptObject**>(block + f->parameters[1]->offset) = about;
                    *reinterpret_cast<int32_t*>(block + f->parameters[2]->offset) = number;
                    m.Call(*tell.object, *f, block, nullptr);
                }
            }
            if (which < all.count)
                RemoveFromArray(ElementOf(m, *loader, kHolders), all, which, 1);
        }
    }

    int32_t AskForObject(ScriptMachine& m, EngineState& state, ScriptObject& loader, const std::u16string& path, const ScriptDelegate& tell, ScriptObject* about)
    {
        int32_t& counter = Field<int32_t>(m, loader, u"m_IDCounter");
        if (counter == INT32_MAX)
            counter = 0;
        const int32_t number = ++counter;
        const size_t dot = path.find(u'.');
        const std::u16string file = path.substr(0, dot) + u"_SF";
        ScriptArray& all = Field<ScriptArray>(m, loader, u"m_CallbackHolders");
        InsertInArray(ElementOf(m, loader, u"m_CallbackHolders"), all, all.count, 1);
        const Members one = InList(m, loader, u"m_CallbackHolders", all, all.count - 1);
        one.Get<int32_t>(u"m_ID") = number, one.Get<ScriptObject*>(u"m_CustomData") = about;
        one.Get<std::u16string>(u"m_PackageName") = file + u".XXX";
        one.Get<std::u16string>(u"m_ResourceName") = dot == std::u16string::npos ? std::u16string() : path;
        one.Get<ScriptDelegate>(u"m_Delegate") = tell;
        if (!state.load_package)
            throw NotWritten("loading people without a game that can load");
        state.load_package(file, [&m, &state, number](ScriptObject* package) { RequestDone(m, state, package, number); }); // 82B9F238
        return number;
    }

    void ForgetRequest(ScriptMachine& m, EngineState& state, int32_t number)
    {
        ScriptObject* const loader = LoaderOf(m, state);
        if (!loader)
            return;
        const ScriptArray& all = Field<ScriptArray>(m, *loader, u"m_CallbackHolders");
        for (int32_t i = 0; i < all.count; i++)
            if (const Members one = InList(m, *loader, u"m_CallbackHolders", all, i); one.Get<int32_t>(u"m_ID") == number)
            {
                one.Get<ScriptDelegate>(u"m_Delegate").object = nullptr;
                break;
            }
    }

    void RegisterNewcomers(ScriptMachine& machine, EngineState& state)
    {
        RegisterCrowds(machine, state);
        machine.Register(u"SHGame.LoadingSubsystem.RegisterLoadRequest", [&state](NativeCall& call) { // 82B5CA28
            call.Return(AskForObject(call.machine, state, *call.self, call.Get<std::u16string>(0), call.Get<ScriptDelegate>(1), call.Get<ScriptObject*>(2)));
        });
        machine.Register(u"SHGame.LoadingSubsystem.PrerequisityAsyncLoadComplete", [](NativeCall& call) { // 82B9FC00
            ScriptMachine& m = call.machine;
            const ScriptArray& needs = Field<ScriptArray>(m, *call.self, u"m_Prerequisities");
            for (int32_t i = 0; i < needs.count; i++)
                if (const Members one = InList(m, *call.self, u"m_Prerequisities", needs, i); one.Get<int32_t>(u"m_ID") == call.Get<int32_t>(2))
                {
                    one.Get<ScriptObject*>(u"m_object") = call.Get<ScriptObject*>(0), one.Get<int32_t>(u"m_ID") = 0;
                    break;
                }
        });
        machine.Register(u"SHGame.SeqAct_AIPawnFactory.AsyncLoadComplete", [](NativeCall& call) { // 82C72A68: what is no person makes the step end without one
            ScriptMachine& m = call.machine;
            ScriptObject* const come = As(m, call.Get<ScriptObject*>(0), u"SHGame.SHPawn");
            Field<int32_t>(m, *call.self, u"m_UniqueLoadingID") = 0;
            Field<ScriptObject*>(m, *call.self, u"m_PawnArchetype") = come ? come : call.self;
        });
        machine.Register(u"Engine.Controller.SetFocalPoint", [](NativeCall& call) { LookAt(call.machine, *call.self, call.Get<Vector>(0), call.Get<bool>(1)); });
        machine.Register(u"Engine.Pawn.SetAnchor", [&state](NativeCall& call) { SetAnchor(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); }); // function 944
        machine.Register(u"SHGame.SHPawn.AttachSocketDataInstances", [&state](NativeCall& call) { // 82C13928
            ScriptMachine& m = call.machine;
            const ScriptArray& sockets = Field<ScriptArray>(m, Needed(m, Needed(m, *call.self, u"Mesh"), u"SkeletalMesh"), u"Sockets");
            for (int32_t i = 0; i < sockets.count; i++)
                if (ScriptObject* const one = As(m, At(sockets, i), u"SHGame.SHSkeletalMeshDataSocket"))
                    AttachSocketEffects(m, state, Needed(m, *call.self, u"SocketDataInstances"), *one);
        });
        machine.Register(u"SHGame.SHPawn.SetPostBeginMaterials", [&state](NativeCall& call) { // 82C13998
            ScriptMachine& m = call.machine;
            ScriptObject& mesh = Needed(m, *call.self, u"Mesh");
            const ScriptArray &own = Field<ScriptArray>(m, *call.self, u"PostBeginMaterials"), &usual = Field<ScriptArray>(m, Needed(m, mesh, u"SkeletalMesh"), u"Materials");
            const bool fits = own.count == usual.count;
            for (int32_t i = 0; fits && i < usual.count; i++)
            {
                reinterpret_cast<ScriptObject**>(usual.data)[i] = At(own, i); // for everybody with this mesh
                PaintMesh(m, state, mesh, i, At(own, i));
            }
            call.Return(fits);
        });
        machine.Register(u"SHGame.SHPawn.OnPossess", [&state](NativeCall& call) { Possessed(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHPawn.OnUnpossess", [&state](NativeCall& call) { Unpossessed(call.machine, state, *call.self); });
        for (const char16_t* name : { u"SHGame.SHPawn.AddDefaultInventory", u"SHGame.SHPawnCharlesBase.AddDefaultInventory" }) // 82C24818
            machine.Register(name, [&state](NativeCall& call) { GetFirstThings(call.machine, state, *call.self); });
        machine.Register(u"Engine.WorldInfo.GetGameSequence", [&state](NativeCall& call) { // 825A8490
            call.Return(state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0]);
        });
        machine.Register(u"SHGame.SHInteractionManager.Init", [&state](NativeCall& call) { BeginReach(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
        machine.Register(u"SHGame.SHInteractionManager.Done", [&state](NativeCall& call) { EndReach(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHInventoryController.ControllerDone", [&state](NativeCall& call) { LeaveHands(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHInventoryController.ControllerInit", [](NativeCall& call) { // 82AF0E70
            ScriptMachine& m = call.machine;
            ScriptObject* const person = m.Use(call.Get<ScriptObject*>(0));
            if (!person)
                throw ScriptError("the hands of nobody");
            Field<ScriptObject*>(m, *call.self, u"m_Pawn") = person;
            Field<bool>(m, *call.self, u"m_Blocking") = false;
            ScriptObject& pockets = Needed(m, *person, u"m_InventoryManager");
            Field<ScriptObject*>(m, *call.self, u"m_InvManager") = &pockets;
            Field<ScriptObject*>(m, pockets, u"m_Controller") = call.self;
            Field<bool>(m, pockets, u"m_InformController") = true;
        });
    }
}
