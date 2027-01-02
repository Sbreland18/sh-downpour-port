// People who appear while a level is played, made here (no game data): what a new body and what it has with it do when they begin, and the step of
// event graphs that makes them. The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "level_steps.h"
#include "bone_meshes.h"
#include "newcomers.h"
#include "socket_effects.h"
#include "sequences.h"
#include "ai_orders.h"
#include "animation_turns.h"
#include "statistics.h"

namespace
{
    struct Newcomers : Things
    {
        explicit Newcomers(ScriptProgram& given) : Things(given)
        {
            ScriptObject& usual = *(in(*machine.DefaultObject(kind(u"SHGame.SHPawn")), u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent"));
            vector(usual, u"Translation") = { 0, 0, -40 };
        }
        auto turn(ScriptObject& o, const char16_t* n) -> Rotator& { return Field<Rotator>(machine, o, n); }
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto nth(ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject* { return i < list(o, n).count ? slot_of(o, n, i) : nullptr; }
        auto is(ScriptObject* o, const char16_t* cls) { return o && o->type->id == program.Find(cls); }
        // The world that the natives know
        std::unique_ptr<Holder> kept;
        auto world() -> Person&
        {
            of_kind = u"SHGame.SHPawn";
            kept = std::make_unique<Holder>(holder());
            Person& p = world_of(*kept);
            p.state.transient = &make(u"Engine.Object"), p.state.engine = &make(u"Engine.GameEngine");
            RegisterNewcomers(machine, p.state);
            return p;
        }
        auto monster() -> ScriptObject&
        {
            ScriptObject &one = make(u"SHGame.SHPawn"), &mesh = make(u"SHGame.SHAnimSkelMeshComponent");
            in(one, u"Mesh") = &mesh, in(mesh, u"Owner") = &one, in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh");
            return one;
        }

        void Counting()
        {
            Person& p = world();
            ScriptObject &first = make(u"SHGame.SHAIController"), &second = make(u"SHGame.SHAIController"), &someone = make(u"SHGame.SHPawn"), &other = make(u"SHGame.SHPawn");
            CountNewcomer(machine, p.state, first), CountNewcomer(machine, p.state, someone), CountNewcomer(machine, p.state, second);
            Expect(count(first, u"PlayerNum") == 0 && count(second, u"PlayerNum") == 1, "each controller has a number");
            for (ScriptObject* one : { &first, &second, &someone, &other })
                if (is(one, u"SHGame.SHPawn"))
                    in(*one, u"Mesh") = in(monster(), u"Mesh");
            for (ScriptObject* one : { &first, &someone, &second, &other, &someone })
                WelcomeNewcomer(machine, p.state, *one);
            Expect(in(*p.info, u"ControllerList") == &second && in(second, u"NextController") == &first && !in(first, u"NextController"), "the world knows them all, the newest first");
            Expect(in(*p.info, u"PawnList") == &someone && in(someone, u"NextPawn") == &other && !in(other, u"NextPawn"), "and everybody once");
            LeaveWorld(machine, p.state, other), LeaveWorld(machine, p.state, second), LeaveWorld(machine, p.state, second);
            Expect(in(*p.info, u"PawnList") == &someone && !in(someone, u"NextPawn") && in(*p.info, u"ControllerList") == &first, "who goes is not among them");
            yes(second, u"bDeleteMe") = yes(other, u"bDeleteMe") = true;
            WelcomeNewcomer(machine, p.state, second), WelcomeNewcomer(machine, p.state, other), WelcomeNewcomer(machine, p.state, make(u"Engine.Actor"));
            Expect(in(*p.info, u"PawnList") == &someone && in(*p.info, u"ControllerList") == &first, "nor who is gone already");
            Expect(MayAppear(machine, first) && MayAppear(machine, someone) && MayAppear(machine, make(u"SHGame.SHPlayerPawn")) && MayAppear(machine, make(u"SHGame.SHPawnCharlesBase")) && MayAppear(machine, make(u"SHGame.SHPlayerController")) && !MayAppear(machine, make(u"Engine.Pawn")),
                   "monsters and bodies of players can appear, players themselves not yet");
            ScriptObject& miner = make(u"SHGame.SHPawnMinerBase");
            const bool bare = MayAppear(machine, miner);
            in(miner, u"m_DebrisTemplate") = &miner;
            Expect(bare && !MayAppear(machine, miner), "nor one that stones fall from");
        }

        void Looks()
        {
            Person& p = world();
            ScriptObject &man = monster(), &mesh = *in(man, u"Mesh"), &skin = *in(mesh, u"SkeletalMesh"), &usual = make(u"Engine.MaterialInstanceConstant"), &own = make(u"Engine.MaterialInstanceConstant"), &foreign = make(u"Engine.MaterialInstanceConstant"),
                         &twin = make(u"Engine.MaterialInstanceConstant");
            turn(man, u"Rotation") = { 0, 16384, 0 }, yes(mesh, u"CastShadow") = true;
            for (int i = 0; i < 4; i++)
                put(skin, u"Materials", &usual);
            in(own, u"Parent") = &usual, in(foreign, u"Parent") = &own;
            put(mesh, u"Materials", nullptr), put(mesh, u"Materials", &own), put(mesh, u"Materials", &foreign), put(mesh, u"Materials", &twin);
            WelcomeNewcomer(machine, p.state, man);
            for (const char16_t* one : { u"LookDirection", u"AimDirection", u"BodyDirection" })
                Expect(Near(vector(man, one).x, 0) && Near(vector(man, one).y, 1) && vector(man, one).z == 0, "somebody new looks ahead");
            Expect(yes(man, u"DefaultShadowCastSettings"), "and remembers whether they have a shadow");
            const auto made = [&](int32_t i) { ScriptObject* const one = nth(mesh, u"Materials", i); return one && one != &own && one != &foreign && one != &twin && one != &usual && in(*one, u"Parent") == &usual && in(*one, u"Outer") == p.state.transient; };
            Expect(made(0) && nth(mesh, u"Materials", 1) == &own && made(2) && made(3) && nth(mesh, u"Materials", 0) != nth(mesh, u"Materials", 2), "their materials are their own");
            ScriptObject* const before = nth(mesh, u"Materials", 0);
            yes(mesh, u"CastShadow") = false, WelcomeNewcomer(machine, p.state, man);
            Expect(nth(mesh, u"Materials", 0) == before && !yes(man, u"DefaultShadowCastSettings"), "once");
            ScriptObject &plain = monster(), &none = monster();
            in(*in(none, u"Mesh"), u"SkeletalMesh") = nullptr;
            WelcomeNewcomer(machine, p.state, plain), WelcomeNewcomer(machine, p.state, none);
            Expect(list(*in(plain, u"Mesh"), u"Materials").count == 0 && list(*in(none, u"Mesh"), u"Materials").count == 0, "if there are any");

            // for all with the same mesh
            put(man, u"PostBeginMaterials", &foreign);
            Expect(!machine.AskWith(man, u"SetPostBeginMaterials") && nth(mesh, u"Materials", 0) == before && nth(skin, u"Materials", 0) == &usual, "a description that does not fit changes nothing");
            for (ScriptObject* one : { &own, &twin, &twin })
                put(man, u"PostBeginMaterials", one);
            Expect(machine.AskWith(man, u"SetPostBeginMaterials") && nth(mesh, u"Materials", 0) == &foreign && nth(mesh, u"Materials", 1) == &own && nth(skin, u"Materials", 0) == &foreign && nth(skin, u"Materials", 3) == &twin, "materials for the end");
        }

        void Wounds()
        {
            Person& p = world();
            ScriptObject &man = monster(), &mesh = *in(man, u"Mesh"), &skin = *in(mesh, u"SkeletalMesh"), &described = make(u"Engine.PhysicsAsset"), &stone = make(u"Engine.Object"), &flesh = make(u"Engine.Object"), &wood = make(u"Engine.Object");
            p.state.skeletons[&skin].bones = { name(u"root"), name(u"arm"), name(u"head") }, in(*p.state.engine, u"DefaultPhysMaterial") = &stone;
            for (const char16_t* bone : { u"head", u"tail", u"", u"arm" })
            {
                ScriptObject& body = make(u"Engine.RB_BodySetup");
                named(body, u"BoneName") = name(bone), put(described, u"BodySetup", &body);
            }
            in(*slot_of(described, u"BodySetup", 3), u"PhysMaterial") = &flesh;
            turn(man, u"Rotation") = { 1, 2, 3 };
            PrepareNewcomer(machine, p.state, man);
            Expect(!in(man, u"m_DmgModel") && turn(man, u"ViewRotation") == Rotator{ 1, 2, 3 }, "who has no description cannot be hurt somewhere");
            in(man, u"m_DmgModelDef") = &described;
            PrepareNewcomer(machine, p.state, man);
            ScriptObject* const model = in(man, u"m_DmgModel");
            Expect(is(model, u"SHGame.SHPawnDamageModel") && in(*model, u"Outer") == &man && in(*model, u"m_PhysAsset") == &described && in(*model, u"m_SkelMesh") == &mesh && list(*model, u"m_Data").count == 2, "where somebody can be hurt");
            const auto part = [&](ScriptObject& of, int32_t i) { return at(of, u"m_Data", i); };
            Expect(part(*model, 0).Get<ScriptObject*>(u"m_RBodyDef") == slot_of(described, u"BodySetup", 3) && part(*model, 0).Get<int32_t>(u"m_RBodyIndex") == 3 && part(*model, 0).Get<int32_t>(u"m_BoneIndex") == 1 && part(*model, 0).Get<ScriptObject*>(u"m_PhysMaterial") == &flesh, "the last part first");
            Expect(part(*model, 1).Get<int32_t>(u"m_RBodyIndex") == 0 && part(*model, 1).Get<int32_t>(u"m_BoneIndex") == 2 && part(*model, 1).Get<ScriptObject*>(u"m_PhysMaterial") == &stone, "of the usual material if there is no other");
            PrepareNewcomer(machine, p.state, man), PrepareNewcomer(machine, p.state, make(u"SHGame.SHAIController"));
            Expect(in(man, u"m_DmgModel") == model, "once");
            in(man, u"m_DmgModel") = nullptr, in(mesh, u"PhysMaterialOverride") = &wood;
            PrepareNewcomer(machine, p.state, man);
            Expect(part(*in(man, u"m_DmgModel"), 0).Get<ScriptObject*>(u"m_PhysMaterial") == &wood && part(*in(man, u"m_DmgModel"), 1).Get<ScriptObject*>(u"m_PhysMaterial") == &wood, "or all of that of the mesh");
            in(man, u"m_DmgModel") = nullptr, in(mesh, u"SkeletalMesh") = nullptr;
            PrepareNewcomer(machine, p.state, man);
            Expect(in(man, u"m_DmgModel") && list(*in(man, u"m_DmgModel"), u"m_Data").count == 0, "without bones there are no parts");
            in(man, u"m_DmgModel") = nullptr, in(man, u"Mesh") = nullptr;
            Expect(fails([&] { PrepareNewcomer(machine, p.state, man); }, "without something they need"), "a description of nothing");
        }

        void Trees()
        {
            Person& p = world();
            ScriptObject &man = *p.person, &mesh = *p.mesh, &last = make(u"OurGameAnim.AnimStateTerminal");
            count(mesh, u"StageNum") = 7, in(*in(*p.arms, u"m_AnimGraph"), u"TerminalState") = &last;
            // as if somebody had used it before
            ScriptObject &hand = make(u"Engine.SkelControlBase"), &other = make(u"Engine.SkelControlBase");
            const auto lists = [&](ScriptObject& one, const char16_t* n) {
                more(*p.tree, u"SkelControlLists").Get<ScriptObject*>(u"ControlHead") = &one;
                named(one, u"ControlName") = name(n), real(one, u"ControlStrength") = 1;
            };
            lists(hand, u"LeftHandIK"), lists(other, u"Spine");
            const Branch items = grow(p, *p.arms, u"Items_ADD", { u"None", u"Lamp" });
            for (const char16_t* flag : { u"bIsAiming", u"bRequestedWeaponName", u"bIsLeftHandIK" })
                yes(mesh, flag) = true;
            named(mesh, u"ActualWeaponName") = name(u"Axe"), vector(man, u"Location") = { 5, 6, 7 }, real(mesh, u"PawnSpeedZ") = 3;
            BeginStages(machine, p.state, mesh);
            Expect(count(mesh, u"StageNum") == 2 && in(mesh, u"TerminalState") == &last && in(last, u"m_AnimStageNode") == p.body, "a mesh knows its stages and the state in which it ends");
            Expect(yes(mesh, u"bIsLooking") && !yes(mesh, u"bIsAiming") && !yes(mesh, u"bRequestedWeaponName") && !yes(mesh, u"bIsLeftHandIK") && named(mesh, u"ActualWeaponName") == ScriptName{}, "a person begins with nothing in their hands");
            Expect(real(hand, u"ControlStrength") == 0 && real(other, u"ControlStrength") == 1, "which are free");
            Expect(vector(mesh, u"Translation") == Vector{ 0, 0, -40 } && real(mesh, u"MeshZLocation") == -33 && real(mesh, u"TargetMeshZLocation") == -33 && vector(mesh, u"PreviousPawnLocation") == Vector{ 5, 6, 7 } && real(mesh, u"PawnSpeedZ") == 0, "and stands where they are");
            Expect(plays(*p.arms, items, 0, 0), "holding nothing");
            // A state that lets nobody hold things, and lights that go out at once
            ScriptObject &busy = make(u"SHGame.AnimStateTrajectory"), &light = make(u"Engine.SkelControlBase");
            lists(light, u"FlashlightAiming"), yes(busy, u"bDisableItemAdditiveAnim") = true, real(hand, u"ControlStrength") = 1;
            ScriptObject* const before = std::exchange(in(*p.body, u"m_ActiveState"), &busy);
            const int32_t played = list(*p.arms, u"ActiveChild").count;
            BeginStages(machine, p.state, mesh);
            Expect(count(mesh, u"StageNum") == 2 && list(*p.arms, u"ActiveChild").count == played, "the stages are counted anew");
            Expect(real(hand, u"ControlStrength") == 0 && real(light, u"ControlStrength") == 0 && real(light, u"BlendTimeToGo") == 0, "and the hands are free at once");
            in(*p.body, u"m_ActiveState") = before;

            // A state of a class of its own
            in(*in(*p.arms, u"m_AnimGraph"), u"TerminalState") = in(mesh, u"TerminalState") = nullptr, in(mesh, u"TerminalStateClass") = kind(u"OurGameAnim.AnimStateVolatile");
            BeginStages(machine, p.state, mesh);
            Expect(!in(mesh, u"TerminalState"), "it needs a state that ends");
            in(mesh, u"TerminalStateClass") = kind(u"OurGameAnim.AnimStateTerminal");
            BeginStages(machine, p.state, mesh);
            ScriptObject* const own = in(mesh, u"TerminalState");
            Expect(is(own, u"OurGameAnim.AnimStateTerminal") && in(*own, u"Outer") == &mesh && in(*own, u"m_AnimStageNode") == p.body, "or one is made");
            in(*in(*p.arms, u"m_AnimGraph"), u"TerminalState") = &last, BeginStages(machine, p.state, mesh);
            Expect(in(mesh, u"TerminalState") == own, "and stays");
            ScriptObject* const tree = in(mesh, u"Animations");
            in(mesh, u"Animations") = nullptr, BeginStages(machine, p.state, mesh);
            Expect(!in(mesh, u"TerminalState") && count(mesh, u"StageNum") == 0, "without a tree there is none");
            in(mesh, u"Animations") = tree;

            // Meshes of nobody, or that somebody only has with them
            ScriptObject &alone = make(u"SHGame.SHAnimSkelMeshComponent"), &extra = make(u"SHGame.SHAnimSkelMeshComponent"), &simple = make(u"Engine.SkeletalMeshComponent");
            in(extra, u"Owner") = &man;
            for (ScriptObject* one : { &alone, &extra, &simple })
                BeginStages(machine, p.state, *one);
            Expect(!yes(alone, u"bIsLooking") && !yes(extra, u"bIsLooking"), "things do not look around");

            // The tree itself
            ScriptObject& pattern = make(u"OurGameAnim.CustomAnimTree");
            more(pattern, u"Children").Get<ScriptObject*>(u"Anim") = &make(u"Engine.AnimNode");
            BeginBoneMesh(machine, p.state, extra);
            Expect(!in(extra, u"Animations"), "a mesh without a pattern has no tree");
            in(extra, u"AnimTreeTemplate") = &pattern, in(extra, u"SkeletalMesh") = &shape;
            Skeleton& bones = p.state.skeletons[&shape];
            bones.bones = { name(u"root") }, bones.parents = { 0 }, bones.rest = { { { 0, 0, 0, 1 }, { 1, 2, 3 }, 1 } }, bones.details = { { { 0 }, {}, false }, { { 0 }, {}, false } };
            count(extra, u"bForceRefpose") = count(extra, u"bIgnoreControllers") = 1, real(extra, u"Scale") = 1, vector(extra, u"Scale3D") = { 1, 1, 1 };
            BeginBoneMesh(machine, p.state, extra);
            ScriptObject* const grown = in(extra, u"Animations");
            Expect(is(grown, u"OurGameAnim.CustomAnimTree") && grown != &pattern && list(extra, u"SpaceBases").count == 1, "a tree of its own, and a first pose");
            BeginBoneMesh(machine, p.state, extra);
            Expect(in(extra, u"Animations") == grown, "once");
            in(extra, u"Animations") = nullptr, yes(extra, u"bAttached") = true, Inside(machine, extra, u"Bounds").Get<float>(u"SphereRadius") = -1;
            BeginBoneMesh(machine, p.state, extra);
            Expect(Inside(machine, extra, u"Bounds").Get<float>(u"SphereRadius") >= 0, "and one in the world is where its pose is");
        }

        // How fast animations move somebody who stands, walks and runs, which a mind asks for at first
        void Gaits()
        {
            Person& p = world();
            ScriptObject& mesh = *p.mesh;
            using Speeds = std::vector<float>;
            const auto speeds = [&] { return SpeedsOfGaits(machine, p.state, mesh); };
            const auto moving = [&](float speed) -> ScriptObject& { ScriptObject& one = animation(p, 1); return real(one, u"Speed") = speed, one; };
            ScriptObject& more_of = node(p, u"Engine.AnimNodeBlendBase");
            below(*p.moves, more_of, u"Again"), below(more_of, moving(90)), below(more_of, moving(140)), below(more_of, moving(120)), below(more_of, *p.moves);
            Expect(speeds() == Speeds{ 0, 140, 140 }, "the fastest of all that move somebody");
            ScriptObject &first = node(p, u"SHGame.AnimNodeBlendByLocomotion"), &second = node(p, u"SHGame.AnimNodeBlendByLocomotion");
            for (const float one : { 5.0f, 100.0f, 200.0f, 900.0f })
                below(first, moving(one));
            for (const float one : { 1.0f, 150.0f })
                below(second, moving(one));
            below(*p.moves, first, u"First"), below(*p.moves, second, u"Second");
            Expect(speeds() == Speeds{ 5, 150, 200 } && list(first, u"Velocities").count == 4 && list(second, u"Velocities").count == 2, "or of those for each gait");
            real(*at(first, u"Children", 2).Get<ScriptObject*>(u"Anim"), u"Speed") = 1000;
            Expect(speeds() == Speeds{ 5, 150, 200 }, "which are known by then");
            ResizeArray(ElementOf(machine, *p.moves, u"Children"), list(*p.moves, u"Children"), 0), real(*p.person, u"GroundSpeed") = 77;
            Expect(speeds() == Speeds{ 0, 77, 77 }, "without animations it is the person's own speed");
            in(mesh, u"Owner") = &make(u"Engine.Actor");
            Expect(speeds() == Speeds{ 0, 0, 0 }, "things have none");
            in(mesh, u"Owner") = p.person, named(*p.moves, u"NodeName") = name(u"Way");
            Expect(speeds().empty(), "nor who never moves");
            ScriptObject* const tree = std::exchange(in(mesh, u"Animations"), nullptr);
            const bool none = speeds().empty();
            ResizeArray(ElementOf(machine, *tree, u"Children"), list(*tree, u"Children"), 0), in(mesh, u"Animations") = tree;
            Expect(none && speeds().empty(), "nor who has no animations");
        }

        void Controlled()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            ScriptObject &man = monster(), &mind = make(u"SHGame.SHAIController"), &game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo")), &stats = *(in(game, u"GameStats") = &make(u"SHGame.GameStats")), &here_ = *p.state.levels[0].object;
            const auto taken = [&] { machine.Tell(man, u"OnPossess"); };
            in(man, u"Outer") = in(mind, u"Outer") = &here_, byte(man, u"m_SuperType") = 1, yes(man, u"m_CountIntoStatistics") = true;
            Expect(fails(taken, "controlled by nobody"), "somebody has to control them");
            ResizeArray(ElementOf(machine, *around.lists, u"m_Pawns"), list(*around.lists, u"m_Pawns"), 0);
            in(man, u"Controller") = &mind;
            std::vector<ScriptObject*>& actors = p.state.levels[0].actors;
            ScriptObject &fixed = make(u"Engine.Actor"), &moves = make(u"Engine.Actor"), &more_ = make(u"Engine.Actor");
            using All = std::vector<ScriptObject*>;
            actors = { p.info, &fixed, &moves, &man, &more_ }, p.state.levels[0].first_dynamic = 2;
            Expect(fails(taken, "not in their level"), "a controller out of the world");
            actors = { p.info, &fixed, &moves, &man, &more_, &mind };
            taken();
            Expect(actors == All{ p.info, &fixed, &mind, &man, &moves, &more_ }, "both have their turn first, the controller before them");
            Expect(nth(*around.lists, u"m_Pawns", 0) == &man && nth(*around.lists, u"m_HiddenSounds", 0) == &man && real(*around.lists, u"m_TimeToUpdate") == 0, "they are looked for soon");
            Expect(list(*around.glows, u"m_Instigators").count == 0, "but nothing glows for them");
            const auto counted = [&] {
                const ScriptArray& keys = list(stats, u"Keys");
                for (int32_t i = 0; i < keys.count; i++)
                    if (world_text(reinterpret_cast<ScriptName*>(keys.data)[i]) == u"enemy.spawned.SHPawn")
                        return at(stats, u"Values", i).Get<int32_t>(u"Int");
                return 0;
            };
            Expect(counted() == 1, "an enemy more");
            taken();
            Expect(actors == All{ p.info, &fixed, &mind, &man, &moves, &more_ } && list(*around.lists, u"m_Pawns").count == 1 && counted() == 1, "once");
            actors = { p.info, &fixed, &moves, &mind, &man }, taken();
            Expect(actors == All{ p.info, &fixed, &mind, &man, &moves }, "wherever they were");
            actors = { p.info, &fixed, &mind, &moves, &man }, taken();
            Expect(actors == All{ p.info, &fixed, &mind, &man, &moves }, "together");
            p.state.counted.clear(), byte(man, u"m_SuperType") = 0, taken();
            Expect(counted() == 1, "others are not counted");
            actors = { p.info, &fixed, &moves, &man, &mind }, yes(man, u"bDeleteMe") = true, taken();
            Expect(actors[2] == &moves, "nor does the turn of one change who goes");
            yes(man, u"bDeleteMe") = false, in(man, u"Outer") = nullptr;
            Expect(fails(taken, "in no level"), "in some level");
            // a player
            in(man, u"Outer") = &here_;
            ScriptObject& player = make(u"SHGame.SHPlayerController");
            in(player, u"Outer") = &here_, in(man, u"Controller") = &player, actors = { p.info, &fixed, &player, &man }, byte(man, u"m_SuperType") = 1, yes(man, u"m_CountIntoStatistics") = true;
            ResizeArray(ElementOf(machine, *around.lists, u"m_HiddenSounds"), list(*around.lists, u"m_HiddenSounds"), 0), real(*around.lists, u"m_TimeToUpdate") = 4;
            taken();
            Expect(nth(*around.glows, u"m_Instigators", 0) == &man && !yes(man, u"m_CountIntoStatistics") && list(*around.lists, u"m_HiddenSounds").count == 0 && real(*around.lists, u"m_TimeToUpdate") == 0 && counted() == 1, "for a player things glow");
            p.state.touched = p.state.entities = nullptr, taken();
            Expect(list(*around.glows, u"m_Instigators").count == 1, "if there is something for it");
        }
        auto world_text(ScriptName n) -> std::u16string { return machine.World().Names().Text(n); }

        void Things_()
        {
            Person& p = world();
            ScriptObject &man = monster(), &mind = make(u"SHGame.SHAIController"), &reach = make(u"SHGame.SHInteractionManager"), &hands = make(u"SHGame.SHInventoryController"), &bag = make(u"SHGame.Bag");
            in(man, u"Controller") = &mind;
            ScriptObject* const nobody = nullptr;
            byte(reach, u"m_State") = 3, yes(reach, u"m_UseHighlighting") = yes(reach, u"m_UseAltSignalization") = true, Inside(machine, reach, u"m_Selected").Get<ScriptObject*>(u"m_Actor") = &man, Inside(machine, reach, u"m_Selected").Get<bool>(u"m_ForceUpdate") = true;
            machine.Tell(reach, u"Init", &man);
            Expect(in(reach, u"m_Pawn") == &man && byte(reach, u"m_State") == 0 && count(reach, u"m_FramesToEnable") == -1 && yes(reach, u"m_CollectOnly") && !yes(reach, u"m_UseHighlighting") && !yes(reach, u"m_UseAltSignalization"), "whose reach it is");
            Expect(!Inside(machine, reach, u"m_Selected").Get<ScriptObject*>(u"m_Actor") && !Inside(machine, reach, u"m_Selected").Get<bool>(u"m_ForceUpdate"), "with nothing in it");
            Expect(fails([&] { machine.Tell(reach, u"Init", nobody); }, "nobody"), "somebody's");
            in(man, u"Controller") = &make(u"SHGame.SHPlayerController"), machine.Tell(reach, u"Init", &man);
            Expect(!yes(reach, u"m_CollectOnly"), "also a player's");
            in(man, u"m_InventoryManager") = &bag, yes(hands, u"m_Blocking") = true;
            machine.Tell(hands, u"ControllerInit", &man);
            Expect(in(hands, u"m_Pawn") == &man && in(hands, u"m_InvManager") == &bag && in(bag, u"m_Controller") == &hands && yes(bag, u"m_InformController") && !yes(hands, u"m_Blocking"), "whose hands, and which bag");
            Expect(fails([&] { machine.Tell(hands, u"ControllerInit", nobody); }, "nobody"), "somebody's, too");
            yes(bag, u"m_InformController") = false, machine.Tell(man, u"AddDefaultInventory");
            Expect(yes(bag, u"m_InformController"), "who has nothing at first");
            ScriptObject& skin = *in(*in(man, u"Mesh"), u"SkeletalMesh");
            socket(skin, u"hand", u"hand"), machine.Tell(man, u"AttachSocketDataInstances");
            socket(skin, u"eye", u"eye", u"SHGame.SHSkeletalMeshDataSocket");
            Expect(fails([&] { machine.Tell(man, u"AttachSocketDataInstances"); }, "without"), "places on a mesh need somebody who keeps what they bring");

            // Points of the paths
            ScriptObject &one = make(u"Engine.NavigationPoint"), &two = make(u"Engine.NavigationPoint");
            in(man, u"Controller") = nullptr, real(*p.info, u"TimeSeconds") = 9;
            machine.Tell(man, u"SetAnchor", &one);
            Expect(in(man, u"Anchor") == &one && in(man, u"LastAnchor") == &one && real(man, u"LastValidAnchorTime") == 9 && in(one, u"AnchoredPawn") == &man, "where somebody is on the paths");
            real(*p.info, u"TimeSeconds") = 11, machine.Tell(man, u"SetAnchor", &two);
            Expect(!in(one, u"AnchoredPawn") && real(one, u"LastAnchoredPawnTime") == 11 && in(two, u"AnchoredPawn") == &man, "is no longer where they were");
            in(two, u"AnchoredPawn") = &mind, machine.Tell(man, u"SetAnchor", nobody);
            Expect(!in(man, u"Anchor") && in(man, u"LastAnchor") == &two && in(two, u"AnchoredPawn") == &mind && real(two, u"LastAnchoredPawnTime") == 0, "somebody else can be there by now");
            in(two, u"AnchoredPawn") = nullptr, in(man, u"Controller") = &make(u"SHGame.SHPlayerController"), machine.Tell(man, u"SetAnchor", &two);
            Expect(in(man, u"Anchor") == &two && !in(two, u"AnchoredPawn"), "a player takes nobody's place");

            // Where a controller looks
            const Members focus = Inside(machine, mind, u"FocalPosition");
            const auto look = [&](const Vector& to, bool with_base) { machine.Tell(mind, u"SetFocalPoint", to, with_base); };
            look({ 10, 20, 30 }, true);
            Expect(focus.Get<Vector>(u"Position") == Vector{ 10, 20, 30 } && !focus.Get<ScriptObject*>(u"Base"), "a place to look at");
            ScriptObject& cart = make(u"Engine.Actor");
            vector(cart, u"Location") = { 100, 0, 0 }, turn(cart, u"Rotation") = { 0, 16384, 0 }, in(mind, u"Pawn") = &man, in(man, u"Base") = &cart;
            look({ 10, 20, 30 }, false);
            Expect(!focus.Get<ScriptObject*>(u"Base"), "without what somebody stands on");
            look({ 110, 20, 30 }, true);
            const Vector seen = focus.Get<Vector>(u"Position");
            Expect(focus.Get<ScriptObject*>(u"Base") == &cart && Near(seen.x, 20) && Near(seen.y, -10) && Near(seen.z, 30), "or as seen from it");
            Expect(focus.Get<Vector>(u"CachedBaseLocation") == Vector{ 100, 0, 0 } && focus.Get<Rotator>(u"CachedBaseRotation") == Rotator{ 0, 16384, 0 } && focus.Get<Vector>(u"CachedTransPosition") == Vector{ 110, 20, 30 }, "and where that was");
            yes(cart, u"bStatic") = true, look({ 1, 2, 3 }, true);
            Expect(!focus.Get<ScriptObject*>(u"Base") && focus.Get<Vector>(u"Position") == Vector{ 1, 2, 3 }, "what never moves does not count");
            yes(cart, u"bStatic") = false;
            for (const Vector& near_ : { Vector{ 0.00005f, -0.00005f, 0 }, Vector{ 0, 0, 0 } })
            {
                look({ 1, 2, 3 }, true), look(near_, true);
                Expect(!focus.Get<ScriptObject*>(u"Base") && focus.Get<Vector>(u"Position") == Vector{}, "no place at all");
            }
            for (const Vector& far_ : { Vector{ 1, 0, 0 }, Vector{ 0, 1, 0 }, Vector{ 0, 0, -1 } })
                look(far_, true), Expect(focus.Get<ScriptObject*>(u"Base") == &cart, "a place on an axis is one");
        }

        void Kinds()
        {
            world();
            Expect(ModelOfKind(machine, 5) == u"MonsterArchetype_Shade.Shade.Default" && ModelOfKind(machine, 30) == u"MonsterArchetype_JPSater.Normal.Default", "what a kind looks like");
            const auto among = [&](uint8_t of) {
                std::set<std::u16string> all;
                for (int i = 0; i < 200; i++)
                {
                    std::u16string one = ModelOfKind(machine, of);
                    all.insert(one.substr(17, one.size() - 25));
                }
                return all;
            };
            using All = std::set<std::u16string>;
            Expect(among(0) == All{ u"Screamer.GreyHairA", u"Screamer.GreyHairB", u"Screamer.normala" } && among(77) == among(0) && among(31) == among(0), "any of the first ones");
            Expect(among(6) == All{ u"Miner.Normal", u"Miner.normala", u"Miner.ScarredA" }, "any miner but the first and the last");
            Expect(among(17) == All{ u"ShadowDoll.DollA", u"ShadowDoll.DollB" } && among(21) == All{ u"Brawler.Normal" } && among(24) == All{ u"Stabber.Normal" }, "any doll, and only the first of others");
        }

        // The step
        struct Scene
        {
            Person* p;
            ScriptObject *op, *like, *place, *brain_service, *variable, *event, *graph, *game;
        };
        auto scene() -> Scene
        {
            Person& p = world();
            Scene s{ &p, &make(u"SHGame.SeqAct_AIPawnFactory"), &monster(), &make(u"Engine.Actor"), &make(u"SHGameAI.AIServiceScriptControl"), &make(u"Engine.SeqVar_Object"), &make(u"SHGame.SeqEvent_PawnLoaded"), &make(u"Engine.Sequence"), &make(u"SHGame.SHGameInfo") };
            surroundings(p), in(*p.info, u"Game") = s.game, p.state.thoughts = &make(u"SHGameAI.SHAIManager"), p.state.levels[0].graphs = { s.graph };
            in(*s.like, u"Class") = kind(u"SHGame.SHPawn"), in(*s.op, u"m_PawnArchetype") = s.like, in(*s.op, u"m_SpawnPoint") = s.place, yes(*s.op, u"m_TurnAIOn") = true;
            vector(*s.place, u"Location") = { 300, 0, 50 }, turn(*s.place, u"Rotation") = { 0, 16384, 0 };
            // every new controller has a mind that takes orders
            ScriptObject &brain = make(u"OurGameAI.Brain"), &services = *(in(brain, u"m_Services") = &make(u"OurGameAI.AIServiceLayerSimple"));
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), list(services, u"m_ServiceNameBackup"), 0, 1), put(services, u"m_ServiceBackup", s.brain_service);
            in(*machine.DefaultObject(kind(u"SHGame.SHAIController")), u"m_BrainWrapper") = &brain;
            more(*s.op, u"OutputLinks"), link(*s.op, u"Spawned", s.variable), named(*s.variable, u"VarName") = name(u"Guard");
            put(*s.graph, u"SequenceObjects", s.event), in(*s.event, u"ParentSequence") = s.graph, yes(*s.graph, u"bEnabled") = yes(*s.event, u"bEnabled") = true, more(*s.event, u"OutputLinks");
            return s;
        }
        void link(ScriptObject& op, const char16_t* what, ScriptObject* variable)
        {
            const Members one = more(op, u"VariableLinks");
            one.Get<std::u16string>(u"LinkDesc") = what, one.Get<ScriptObject*>(u"ExpectedType") = kind(u"Engine.SeqVar_Object");
            ScriptArray& all = one.Get<ScriptArray>(u"LinkedVariables");
            InsertInArray(one.ElementOf(u"LinkedVariables"), all, 0, 1), reinterpret_cast<ScriptObject**>(all.data)[0] = variable;
        }

        void Step()
        {
            Scene s = scene();
            EngineState& state = s.p->state;
            ScriptObject &op = *s.op, &loader = make(u"SHGame.LoadingSubsystem");
            const auto comes = [&] { yes(*s.event, u"bActive") = false, in(op, u"m_PawnArchetype") = s.like, in(*s.variable, u"ObjValue") = nullptr; return BringNewcomer(machine, state, op); };
            const auto who = [&] { return in(*s.variable, u"ObjValue"); };
            const auto waits = [&] { yes(*s.event, u"bActive") = false, ResizeArray(ElementOf(machine, *s.graph, u"ActiveSequenceOps"), list(*s.graph, u"ActiveSequenceOps"), 0); return std::exchange(count(*s.event, u"TriggerCount"), 0) != 0; };
            byte(op, u"m_PawnType") = 5, yes(op, u"m_CountIntoStatistics") = yes(op, u"m_Preloaded") = true;
            in(*s.p->info, u"PawnList") = nullptr;
            Expect(comes() && who() && who() != s.like && is(who(), u"SHGame.SHPawn") && in(*s.p->info, u"PawnList") == who(), "somebody appears");
            ScriptObject &man = *who(), *const mind = in(*s.p->info, u"ControllerList");
            Expect(vector(man, u"Location") == Vector{ 300, 0, 50 } && turn(man, u"Rotation") == Rotator{ 0, 16384, 0 } && yes(man, u"m_CountIntoStatistics") && text(man, u"m_PrerequisityForLoad") == u"MonsterArchetype_Shade.Shade.Default", "where the step says");
            Expect(is(mind, u"SHGame.SHAIController") && in(*mind, u"Possessed") == &man && count(*mind, u"Team") == 255 && vector(*mind, u"Location") == Vector{ 300, 0, 50 } && turn(*mind, u"Rotation") == Rotator{ 0, 16384, 0 }, "with a controller");
            Expect(in(*s.game, u"Given") == &man && yes(op, u"m_Spawned") && Steps::Output(machine, op, 0).Get<bool>(u"bHasImpulse") && in(op, u"m_PawnArchetype") == s.like, "and things; the step is done");
            Expect(list(man, u"m_MyNamedVariables").count == 1 && reinterpret_cast<ScriptName*>(list(man, u"m_MyNamedVariables").data)[0] == name(u"Guard"), "they know what scripts call them");
            Expect(waits() && in(*s.event, u"Originator") == &man && in(*s.event, u"Instigator") == &man, "whoever waits for somebody hears of it");
            Expect(list(*state.saves, u"RegistredEntries").count == 0 && list(*s.brain_service, u"m_NewRequests").count == 0, "nothing else happens");

            // Who is waited for
            ScriptObject &awaited = make(u"Engine.SeqVar_Object"), &boss = make(u"SHGame.SHAIController");
            link(*s.event, u"Pawn", &awaited);
            Expect(comes() && !waits(), "one waits for somebody else");
            in(awaited, u"ObjValue") = &boss, in(boss, u"Pawn") = &man;
            Expect(comes() && !waits(), "or for whom another controls");
            Steps::RaiseEvent(machine, state, *s.event, &man, &man, 0);
            Expect(waits(), "until they are there");
            Steps::RaiseEvent(machine, state, *s.event, &boss, &man, 0);
            Expect(waits(), "by their controller, too");
            slot_in(*s.event) = s.variable;
            Expect(comes() && waits(), "or for this one");
            yes(*s.event, u"bEnabled") = false;
            Expect(comes() && !waits(), "or not at all");
            yes(*s.event, u"bEnabled") = true, Steps::RaiseEvent(machine, state, *s.event, s.place, nullptr, 0);
            Expect(!waits(), "things are nobody");

            // Settings of the step
            yes(op, u"m_Preloaded") = false;
            Expect(comes() && who() && !in(op, u"m_PawnArchetype"), "the looks are let go of");
            yes(op, u"m_Preloaded") = true, yes(op, u"m_SaveAutomatially") = true;
            Expect(comes() && !who(), "one that is saved comes once");
            yes(op, u"m_Spawned") = false;
            Expect(comes() && who() && list(*state.saves, u"RegistredEntries").count == 1 && at(*state.saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Registrator") == who() && at(*state.saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Container") == kind(u"SHGame.SHPawnSaveData"), "and is kept in saved games");
            yes(op, u"m_SaveAutomatially") = false, in(op, u"m_SpawnPoint") = nullptr;
            Expect(comes() && !who(), "nobody comes to no place");
            in(op, u"m_SpawnPoint") = s.place, in(op, u"m_PawnArchetype") = nullptr;
            Expect(!BringNewcomer(machine, state, op), "it waits for the looks");
            in(op, u"m_PawnArchetype") = &make(u"Engine.Actor");
            Expect(BringNewcomer(machine, state, op) && !who(), "of a person");
            state.subsystems = { nullptr, &make(u"Engine.Subsystem"), &loader }, count(loader, u"m_FrameSpawnedPawnsLimit") = 1;
            Expect(comes() && who() && list(loader, u"m_ThisFrameSpawnedPawns").count == 1 && at_text(loader) == PathOf(machine, who()), "those who come are counted");
            Expect(!comes() && !who(), "there are not too many at once");
            count(loader, u"m_FrameSpawnedPawnsLimit") = 100;

            // Whom they fight
            ScriptObject &player = make(u"SHGame.SHPlayerController"), &hero = make(u"SHGame.SHPlayerPawn"), &agent = make(u"SHGameAI.AIAgentPawn");
            yes(player, u"bIsPlayer") = true, in(player, u"Pawn") = &hero, in(agent, u"m_WrappedObject") = &hero, put(*state.thoughts, u"m_ObjectAgents", &agent);
            const auto orders = [&](uint8_t setting) {
                byte(op, u"m_EnemySetting") = setting, in(*s.p->info, u"ControllerList") = &player;
                ResizeArray(ElementOf(machine, *s.brain_service, u"m_NewRequests"), list(*s.brain_service, u"m_NewRequests"), 0);
                comes();
                return list(*s.brain_service, u"m_NewRequests").count;
            };
            const auto order = [&](int32_t i) -> ScriptObject& { return *slot_of(*s.brain_service, u"m_NewRequests", i); };
            const auto sees = [&] { return in(*in(*s.p->info, u"ControllerList"), u"Seen"); };
            Expect(orders(0) == 0 && !sees(), "they may not know the player");
            Expect(orders(1) == 1 && is(&order(0), u"SHGameAI.AIServiceRequestScriptControlSetEnemy") && in(order(0), u"m_Enemy") == &agent && !sees(), "or know");
            Expect(orders(2) == 1 && in(order(0), u"m_Enemy") == &agent && sees() == &hero, "or see them");
            Expect(orders(3) == 0, "or anything else");
            yes(op, u"m_TurnAIOn") = false;
            Expect(orders(1) == 2 && is(&order(1), u"SHGameAI.AIServiceRequestScriptControlSetAI") && !yes(order(1), u"m_Value"), "and may not think at first");
            in(player, u"Pawn") = nullptr;
            Expect(orders(2) == 1 && is(&order(0), u"SHGameAI.AIServiceRequestScriptControlSetAI") && !sees(), "without a player there is nobody to fight");

            // Whoever the artificial intelligence meets for the first time
            ScriptObject &stranger = make(u"SHGame.SHPawn"), &empty = make(u"SHGame.SHPawn");
            in(*state.thoughts, u"m_Services") = &make(u"OurGameAI.AIServiceLayerSimple"), count(stranger, u"Health") = 10, real(*s.p->info, u"TimeSeconds") = 5;
            Expect(fails([&] { AgentOf(machine, state, &stranger); }, "no way to know"), "it has no way to know somebody");
            const auto knows = [&](const char16_t* what, const char16_t* as) {
                const Members one = more(*state.thoughts, u"m_AgentsForClasses");
                one.Get<ScriptObject*>(u"m_ObjectClass") = what ? kind(what) : nullptr, one.Get<ScriptObject*>(u"m_AgentClass") = as ? kind(as) : nullptr;
            };
            knows(nullptr, u"SHGameAI.AIAgentActor"), knows(u"Engine.Controller", u"SHGameAI.AIAgentActor"), knows(u"Engine.Pawn", u"SHGameAI.AIAgentPawn"), knows(u"Engine.Actor", nullptr);
            const int32_t known = list(*state.thoughts, u"m_ObjectAgents").count;
            ScriptObject* const met = AgentOf(machine, state, &stranger);
            Expect(is(met, u"SHGameAI.AIAgentPawn") && in(*met, u"m_WrappedObject") == &stranger && list(*state.thoughts, u"m_ObjectAgents").count == known + 1 && AgentOf(machine, state, &stranger) == met, "now it knows them");
            Expect(byte(*met, u"m_AgentPawnType") != 0, "and thinks about them at once");
            ScriptObject* const dead = AgentOf(machine, state, &empty);
            Expect(dead && dead != met && byte(*dead, u"m_AgentPawnType") == 0, "but not about the dead");
            Expect(fails([&] { AgentOf(machine, state, s.place); }, "without a way"), "nor things that it cannot know");

            // Those who cannot be there
            yes(op, u"m_Spawned") = false, yes(*s.like, u"bCollideWorld") = true, in(*s.like, u"Class") = kind(u"Engine.Actor");
            Expect(comes() && !who() && !yes(op, u"m_Spawned"), "somebody who cannot be made does not come");

            // The looks by name
            in(op, u"m_PawnArchetype") = s.like, yes(op, u"bCallHandler") = true, AskForNewcomer(machine, state, op);
            Expect(in(op, u"m_PawnArchetype") == s.like && named(op, u"HandlerName") == name(u"OnAIPawnFactory"), "looks that are there are taken");
            in(op, u"m_PawnArchetype") = nullptr, text(op, u"m_PawnArchetypeName") = PathOf(machine, s.like), AskForNewcomer(machine, state, op);
            Expect(in(op, u"m_PawnArchetype") == s.like, "or looked for");
            in(op, u"m_PawnArchetype") = nullptr, text(op, u"m_PawnArchetypeName") = PathOf(machine, s.place);
            Expect(fails([&] { AskForNewcomer(machine, state, op); }, "without a game that can load"), "a game that cannot load anything");
            std::u16string asked;
            std::vector<std::function<void(ScriptObject*)>> comes_later;
            state.load_package = [&](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { asked = package, comes_later.push_back(then); };
            const auto waiting = [&] { return list(loader, u"m_CallbackHolders").count; };
            const int32_t before = waiting();
            AskForNewcomer(machine, state, op);
            const int32_t asks = count(op, u"m_UniqueLoadingID");
            Expect(asks > 0 && asks == count(loader, u"m_IDCounter") && asked.ends_with(u"_SF") && waiting() == before + 1 && !in(op, u"m_PawnArchetype"), "or loaded");
            comes_later.back()(nullptr);
            Expect(waiting() == before && count(op, u"m_UniqueLoadingID") == asks, "a package that cannot be read tells nobody");
            AskForNewcomer(machine, state, op);
            ForgetRequest(machine, state, count(op, u"m_UniqueLoadingID")), comes_later.back()(s.like);
            Expect(waiting() == before && !in(op, u"m_PawnArchetype"), "nor one that nobody waits for any more");
            count(loader, u"m_IDCounter") = INT32_MAX, AskForNewcomer(machine, state, op);
            Expect(count(loader, u"m_IDCounter") == 1, "numbers begin again");
            state.subsystems.clear(), AskForNewcomer(machine, state, op);
            Expect(!in(op, u"m_PawnArchetype"), "if something can load them");
        }
        auto slot_in(ScriptObject& event) -> ScriptObject*& { return reinterpret_cast<ScriptObject**>(at(event, u"VariableLinks", 0).Get<ScriptArray>(u"LinkedVariables").data)[0]; }
        auto at_text(ScriptObject& loader) -> std::u16string { return reinterpret_cast<std::u16string*>(list(loader, u"m_ThisFrameSpawnedPawns").data)[0]; }

        // What the points of a mesh bring
        void Points()
        {
            Person& p = world();
            ScriptObject &man = make(u"SHGame.SHPawnShadeMassBase"), &mesh = *(in(man, u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent")), &skin = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh")), &holder_ = make(u"SHGame.SocketDataInstanceComponent");
            in(mesh, u"Owner") = in(holder_, u"Owner") = &man, in(holder_, u"SkeletalMesh") = &mesh, in(man, u"SocketDataInstances") = &holder_;
            p.state.skeletons[&skin].bones = { name(u"root") };
            ScriptObject &point = socket(skin, u"back", u"root", u"SHGame.SHSkeletalMeshDataSocket"), &hum = make(u"SHGame.SocketData_ParticleSoundEffect"), &normal = make(u"SHGame.SocketData_ParticleSoundEffect");
            ScriptObject& cue = make(u"Engine.SoundCue");
            const Members sound = Inside(machine, hum, u"SData");
            sound.Get<ScriptObject*>(u"SoundCue") = &cue, sound.Get<float>(u"VolumeMultiplier") = 0.5f, sound.Get<float>(u"PitchMultiplier") = 2, sound.Get<bool>(u"LoopingSound") = true, sound.Get<float>(u"FadeInTime") = 1, sound.Get<float>(u"FadeOutTime") = 1;
            named(hum, u"DataName") = name(u"Hum"), named(normal, u"DataName") = name(u"NormalEffect"), yes(hum, u"AutoStartInstance") = true, real(hum, u"DelayMin") = real(hum, u"DelayMax") = 3;
            put(point, u"SocketData", nullptr), put(point, u"SocketData", &hum), put(point, u"SocketData", &make(u"SHGame.SocketData_WeaponDamageModel")), put(point, u"SocketData", &normal);
            machine.Tell(man, u"AttachSocketDataInstances");
            std::vector<EngineState::SocketEffect>& all = p.state.socket_effects[&holder_];
            Expect(all.size() == 2 && all[0].what == &hum && all[0].socket == name(u"back") && all[0].ticks && !all[1].ticks && !all[1].sound, "what a point has for somebody, some of it at once");
            ScriptObject* const heard = all[0].sound;
            Expect(heard && in(*heard, u"SoundCue") == &cue && real(*heard, u"VolumeMultiplier") == 0.5f && real(*heard, u"PitchMultiplier") == 2 && yes(*heard, u"bUseOwnerLocation") && all[0].keeps_sounding && all[0].delay == 3 && list(mesh, u"Attachments").count == 1, "a sound on their body");
            TickSocketEffects(machine, p.state, holder_, 1);
            const bool waits = all[0].delay == 2;
            TickSocketEffects(machine, p.state, holder_, 2.5f);
            Expect(waits && all[0].delay == 3 && all[0].sound == heard, "that starts again and again");
            yes(man, u"FadeOut") = true, StartSocketEffects(machine, p.state, holder_, name(u"NormalEffect"));
            const bool shows = !yes(man, u"FadeOut") && all[1].ticks && all[0].ticks;
            StopSocketEffects(machine, p.state, holder_, name(u"NormalEffect"), false);
            Expect(shows && yes(man, u"FadeOut") && !all[1].ticks && all[0].ticks, "one of them by its name, and a shade learns of it");
            StopSocketEffects(machine, p.state, holder_, {}, false);
            Expect(!all[0].ticks && !all[0].keeps_sounding, "or all");
            ScriptObject &hammer = make(u"SHGame.SHPawnBogeymanBase");
            named(hum, u"DataName") = name(u"AttackSlam"), in(holder_, u"Owner") = &hammer;
            StartSocketEffects(machine, p.state, holder_, {});
            Expect(Inside(machine, hammer, u"m_EffectInstance").Get<int32_t>(u"Dummy") == 0, "without a blow his hammer makes no wave"), in(holder_, u"Owner") = nullptr;
            StartSocketEffects(machine, p.state, make(u"SHGame.SocketDataInstanceComponent"), {}), RemoveSocketEffects(machine, p.state, holder_);
            Expect(!p.state.socket_effects.contains(&holder_), "in the end there are none");
        }

        // A lamp at a point of a mesh, which goes on and off by itself
        void Lamps()
        {
            Person& p = world();
            ScriptObject &man = make(u"SHGame.SHPawnShadeMassBase"), &mesh = *(in(man, u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent")), &skin = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh")), &holder_ = make(u"SHGame.SocketDataInstanceComponent");
            in(mesh, u"Owner") = in(holder_, u"Owner") = &man, in(holder_, u"SkeletalMesh") = &mesh, in(man, u"SocketDataInstances") = &holder_;
            p.state.skeletons[&skin].bones = { name(u"root") };
            ScriptObject &point = socket(skin, u"back", u"root", u"SHGame.SHSkeletalMeshDataSocket"), &lamp = make(u"SHGame.SocketData_Light"), &shines = make(u"Engine.PointLightComponent"), &pattern = make(u"Engine.LightFunction"), &paint = make(u"Engine.MaterialInterface");
            in(shines, u"Function") = &pattern, in(pattern, u"Outer") = &shines, in(pattern, u"SourceMaterial") = &paint, real(shines, u"Brightness") = 30, yes(shines, u"bEnabled") = true, yes(shines, u"bHasLightEverBeenBuiltIntoLightMap") = true;
            in(lamp, u"SpotLightComponent") = &shines, named(lamp, u"DataName") = name(u"Hum"), yes(lamp, u"AutoStartInstance") = true;
            const Members data = Inside(machine, lamp, u"LData");
            for (const auto& [time, lasts] : { std::pair{ u"OnTime", 1.0f }, { u"OffTime", 2.0f }, { u"FadeTime", 0.5f } })
                data.Inside(time).Get<float>(u"m_Value") = lasts;
            put(point, u"SocketData", &lamp);
            machine.Tell(man, u"AttachSocketDataInstances");
            EngineState::SocketEffect& one = p.state.socket_effects[&holder_].at(0);
            ScriptObject* const light = one.lamp ? one.lamp->light : nullptr;
            if (!light)
                throw std::runtime_error("a lamp without its light");
            ScriptObject* const inside = in(*light, u"Function");
            Expect(light != &shines && in(*light, u"Outer") == p.state.transient && in(*light, u"Owner") == &man && real(*light, u"Brightness") == 30 && !yes(*light, u"bHasLightEverBeenBuiltIntoLightMap") && list(mesh, u"Attachments").count == 1, "a lamp has a light of its own");
            Expect(inside && inside != &pattern && in(*inside, u"Outer") == light && in(*inside, u"SourceMaterial") == &paint && in(shines, u"Function") == &pattern, "with what is inside it, but not what is outside");
            const auto tick = [&](float seconds) { TickSocketEffects(machine, p.state, holder_, seconds); };
            Expect(one.ticks && one.delay == 1 && one.lamp->level == 1 && one.lamp->on, "it shines at once");
            tick(0.75f);
            const bool shines_still = real(*light, u"Brightness") == 30 && one.lamp->on;
            tick(0.25f);
            Expect(shines_still && !one.lamp->on && one.delay == 2 && one.lamp->level == 0.5f && real(*light, u"Brightness") == 15 && yes(*light, u"bEnabled"), "then gets darker");
            tick(0.5f);
            Expect(one.lamp->level == 0 && !yes(*light, u"bEnabled"), "until it is off");
            tick(1.5f);
            Expect(one.lamp->on && one.delay == 1 && yes(*light, u"bEnabled") && one.lamp->level == 1, "and goes on again");
            StopSocketEffects(machine, p.state, holder_, {}, true);
            const bool stays = yes(*light, u"bEnabled") && !one.ticks;
            StartSocketEffects(machine, p.state, holder_, name(u"Hum")), StopSocketEffects(machine, p.state, holder_, {}, false);
            Expect(stays && !yes(*light, u"bEnabled") && !one.lamp->on, "it is switched off, but not when only sounds are");
            one.mesh = nullptr, StartSocketEffects(machine, p.state, holder_, {});
            Expect(!one.ticks, "a lamp on nothing stays dark");
            in(lamp, u"FlareComponent") = &shines;
            Expect(fails([&] { machine.Tell(man, u"AttachSocketDataInstances"); }, "more than its light"), "one with a flare is not written");
        }

        // The engine's own step that makes people, one after the other
        void Factory()
        {
            using namespace Steps;
            constexpr uint32_t kStep = 0x826DDE48, kGoesOn = 0x826DDE98, kStepEnds = 0x826DE448;
            Scene s = scene();
            EngineState& state = s.p->state;
            ScriptObject &op = make(u"Engine.SeqAct_ActorFactory"), &factory = make(u"Engine.ActorFactoryAI"), &gift = make(u"Engine.Object"), &game = make(u"SHGame.FactoryGame");
            for (int i = 0; i < 4; i++)
                more(op, u"InputLinks"), more(op, u"OutputLinks");
            const auto asks = [&](std::initializer_list<int32_t> inputs) {
                for (int32_t i = 0; i < 4; i++)
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = std::find(inputs.begin(), inputs.end(), i) != inputs.end();
            };
            const auto begins = [&] { asks({ 0 }), ActivateStep(machine, state, op, kStep), asks({}); };
            const auto goes_on = [&](float seconds = 0.25f) { in(*s.variable, u"ObjValue") = nullptr, at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") = false; return UpdateStep(machine, state, op, kGoesOn, seconds); };
            const auto who = [&] { return in(*s.variable, u"ObjValue"); };
            link(op, u"Spawned", s.variable);
            asks({ 1 }), ActivateStep(machine, state, op, kStep);
            const bool on = yes(op, u"bEnabled");
            asks({ 2 }), ActivateStep(machine, state, op, kStep);
            const bool off = !yes(op, u"bEnabled");
            asks({ 3 }), ActivateStep(machine, state, op, kStep);
            Expect(on && off && yes(op, u"bEnabled") && !yes(op, u"bIsSpawning"), "a step that makes people is switched on, off and over");
            begins();
            Expect(!yes(op, u"bIsSpawning") && goes_on(), "without a description it makes nobody");
            in(op, u"Factory") = &factory, count(op, u"SpawnedCount") = 7, real(op, u"RemainingDelay") = 3, begins();
            Expect(yes(op, u"bIsSpawning") && count(op, u"SpawnedCount") == 0 && real(op, u"RemainingDelay") == 0 && goes_on(), "nor without a place");

            // At places, in their order
            count(op, u"SpawnCount") = 3, count(op, u"LastSpawnIdx") = -1, real(op, u"SpawnDelay") = 0.5f;
            for (const Vector& one : { Vector{ 300, 0, 50 }, Vector{ 600, 0, 50 } })
                more(op, u"SpawnLocations"), reinterpret_cast<Vector*>(list(op, u"SpawnLocations").data)[list(op, u"SpawnLocations").count - 1] = one;
            more(op, u"SpawnOrientations"), reinterpret_cast<Vector*>(list(op, u"SpawnOrientations").data)[0] = { 0, 1, 0 };
            Expect(!goes_on() && !who() && count(op, u"SpawnedCount") == 0 && real(op, u"RemainingDelay") == 0.5f, "somebody of no kind is not made");
            in(factory, u"PawnClass") = kind(u"SHGame.FactoryPawn"), in(factory, u"ControllerClass") = kind(u"SHGame.SHAIController"), count(factory, u"TeamIndex") = 4, put(factory, u"InventoryList", &gift), begins();
            Expect(!goes_on() && who() && is(who(), u"SHGame.FactoryPawn") && vector(*who(), u"Location") == Vector{ 300, 0, 50 } && turn(*who(), u"Rotation") == Rotator{ 0, 16384, 0 }, "somebody at the first place, who looks where all do");
            ScriptObject &first = *who(), *const mind = in(*s.p->info, u"ControllerList");
            Expect(in(factory, u"Made") == &first && in(factory, u"NewActorClass") == kind(u"SHGame.FactoryPawn") && in(first, u"Carries") == &gift && yes(first, u"bKillDuringLevelTransition"), "with what they carry");
            Expect(mind && in(*mind, u"Possessed") == &first && count(*mind, u"Team") == 4 && at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") && count(op, u"SpawnedCount") == 1, "and a mind, and the step tells of them");
            Expect(!goes_on() && !who() && real(op, u"RemainingDelay") == 0.25f && !goes_on() && !who() && !goes_on() && who() && vector(*who(), u"Location").x == 600 && count(op, u"LastSpawnIdx") == 1, "the next one after a while, at the next place");
            goes_on(1);
            Expect(goes_on() && who() && vector(*who(), u"Location").x == 300 && count(op, u"SpawnedCount") == 3, "until there are enough");

            // At things, the other way round, where nobody stands yet
            count(op, u"SpawnCount") = 9, real(op, u"SpawnDelay") = 0, real(op, u"RemainingDelay") = 0, count(op, u"LastSpawnIdx") = -1, byte(op, u"PointSelection") = 2;
            ScriptObject& far = make(u"Engine.Actor");
            vector(far, u"Location") = { 0, 900, 50 }, turn(far, u"Rotation") = { 0, 5, 0 };
            put(op, u"SpawnPoints", s.place), put(op, u"SpawnPoints", nullptr), put(op, u"SpawnPoints", &far);
            goes_on();
            Expect(who() && vector(*who(), u"Location").y == 900 && turn(*who(), u"Rotation").yaw == 5 && nth(op, u"SpawnPoints", 2) == s.place, "where things stand, the last of them first");
            goes_on();
            Expect(who() && vector(*who(), u"Location").y == 900 && count(op, u"LastSpawnIdx") == 2, "and turned round again; a thing that is not there is left out");
            byte(op, u"PointSelection") = 1;
            int near_ = 0, far_ = 0;
            for (int i = 0; i < 40; i++)
                count(op, u"SpawnedCount") = 0, goes_on(), (who() && vector(*who(), u"Location").y == 900 ? far_ : near_)++;
            Expect(near_ > 5 && far_ > 5 && nth(op, u"SpawnPoints", 0) != nth(op, u"SpawnPoints", 1), "or anywhere");
            byte(op, u"PointSelection") = 0, ResizeArray(ElementOf(machine, op, u"SpawnPoints"), list(op, u"SpawnPoints"), 0), count(op, u"LastSpawnIdx") = -2;
            Expect(fails([&] { goes_on(); }, "before the first"), "a place before the first is an error");

            // Each place has its own way to look; the other kind of step counts them
            more(op, u"SpawnOrientations"), reinterpret_cast<Vector*>(list(op, u"SpawnOrientations").data)[1] = { -1, 0, 0 };
            count(op, u"LastSpawnIdx") = 0, goes_on();
            Expect(who() && std::abs(turn(*who(), u"Rotation").yaw) == 32768, "each place has its own way to look");
            byte(op, u"PointSelection") = 2, count(op, u"LastSpawnIdx") = -1, goes_on();
            Expect(who() && vector(*who(), u"Location").x == 600 && std::abs(turn(*who(), u"Rotation").yaw) == 32768, "which goes with it");

            // A name, and things of the game
            ScriptObject& known = make(u"SHGame.PlayerReplicationInfo");
            in(*machine.DefaultObject(kind(u"SHGame.SHAIController")), u"PlayerReplicationInfo") = &known, text(factory, u"PawnName") = u"Guard", yes(factory, u"bGiveDefaultInventory") = true, in(*s.p->info, u"Game") = &game;
            goes_on();
            Expect(text(known, u"Called") == u"Guard" && who() && in(game, u"Given") == who(), "they have a name, and what everybody has");
            in(factory, u"ControllerClass") = nullptr, in(*s.p->info, u"ControllerList") = nullptr, goes_on();
            Expect(who() && !in(*s.p->info, u"ControllerList"), "or nobody controls them");

            // Who cannot be made
            yes(*s.p->info, u"bBegunPlay") = true, yes(*machine.DefaultObject(kind(u"SHGame.FactoryPawn")), u"bNoDelete") = true, goes_on();
            Expect(!who() && count(op, u"SpawnedCount") != 9, "nobody who must be there from the beginning"), yes(*machine.DefaultObject(kind(u"SHGame.FactoryPawn")), u"bNoDelete") = false;
            in(op, u"Factory") = &make(u"Engine.ActorFactory");
            Expect(fails([&] { goes_on(); }, "other than a person"), "things are not written, and say so");
            in(op, u"Factory") = &factory;
            DeactivateStep(machine, state, op, kStepEnds);
            Expect(!yes(op, u"bIsSpawning") && goes_on() && !who(), "in the end it makes nobody more");

            // One that counts
            ScriptObject &numbered = make(u"Engine.SeqAct_ActorFactoryEx"), &second = make(u"Engine.SeqVar_Object");
            for (int i = 0; i < 4; i++)
                more(numbered, u"InputLinks");
            for (const char16_t* one : { u"Finished", u"Spawned 1", u"Spawned 2" })
                more(numbered, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = one;
            link(numbered, u"Spawned 1", s.variable), link(numbered, u"Spawned 2", &second);
            in(numbered, u"Factory") = &factory, yes(numbered, u"bEnabled") = yes(numbered, u"bIsSpawning") = true, count(numbered, u"SpawnCount") = 2, count(numbered, u"LastSpawnIdx") = -1, put(numbered, u"SpawnPoints", &far);
            in(*s.variable, u"ObjValue") = nullptr;
            const bool more_to_come = !UpdateStep(machine, state, numbered, kGoesOn, 0.1f);
            const auto fired = [&](int32_t i) { return std::exchange(at(numbered, u"OutputLinks", i).Get<bool>(u"bHasImpulse"), false); };
            Expect(more_to_come && who() && !in(second, u"ObjValue") && fired(0) && fired(1) && !fired(2), "one that counts tells of the first");
            Expect(UpdateStep(machine, state, numbered, kGoesOn, 0.1f) && in(second, u"ObjValue") && in(second, u"ObjValue") != who() && fired(0) && !fired(1) && fired(2), "and of the second apart");
        }

        // Somebody whom a saved game tells of
        void Saved()
        {
            Scene s = scene();
            EngineState& state = s.p->state;
            ScriptObject& data = make(u"SHGame.SHPawnSaveData");
            const auto comes = [&] { in(*s.p->info, u"ControllerList") = in(*s.game, u"Given") = nullptr; return BringSaved(machine, state, data); };
            text(data, u"PawnClassName") = u"SHGame.SHPawn", real(data, u"Health") = 42.5f, yes(data, u"CountIntoStatistics") = true;
            vector(data, u"Location") = { 300, 0, 50 }, turn(data, u"Rotation") = { 0, 16384, 0 };
            Expect(!comes(), "a saved game from before there were any");
            count(data, u"Version") = 3;
            ScriptObject* const man = comes();
            Expect(is(man, u"SHGame.SHPawn") && count(*man, u"Health") == 42 && yes(*man, u"m_CountIntoStatistics") && vector(*man, u"Location") == Vector{ 300, 0, 50 } && Near(vector(*man, u"LookDirection").y, 1), "somebody is as they were");
            ScriptObject* const mind = in(*s.p->info, u"ControllerList");
            Expect(is(mind, u"SHGame.SHAIController") && in(*mind, u"Possessed") == man && count(*mind, u"Team") == 255 && in(*s.game, u"Given") == man, "with a mind and things");
            const auto entries = [&] { return list(*state.saves, u"RegistredEntries").count; };
            Expect(entries() == 1, "and is saved again");

            // Kinds that are not there
            ScriptObject* const usual = machine.DefaultObject(kind(u"SHGame.SHPawn"));
            machine.World().is_there = [&](const ScriptObject& o) { return &o != usual; };
            Expect(!comes(), "nobody comes whose kind was cleared away"), machine.World().is_there = {};
            text(data, u"PawnClassName") = u"Engine.Actor";
            Expect(!comes(), "or who is not a person");
            text(data, u"PawnClassName") = u"Nowhere.Nobody";
            Expect(!comes(), "or of whom nobody knows"), text(data, u"PawnClassName") = u"SHGame.SHPawn";

            // The player's own body
            yes(data, u"PlayerPawn") = true;
            ScriptObject* const alone = comes();
            Expect(alone && !in(*s.p->info, u"ControllerList") && in(*s.game, u"Given") == alone && entries() == 1, "a body without a player");
            ScriptObject &player = make(u"SHGame.SHPlayerController"), &before = monster();
            yes(player, u"bIsPlayer") = true, in(player, u"Pawn") = &before, byte(before, u"Role") = 3, state.levels[0].actors.push_back(&before);
            in(*s.p->info, u"ControllerList") = &player;
            ScriptObject* const own = BringSaved(machine, state, data);
            Expect(own && own != &before && yes(before, u"bDeleteMe") && in(player, u"Heard") == own && entries() == 1, "the player leaves the old one and gets a new one");
        }

        // Nobody controls them any more
        void Leaves()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            ScriptObject &man = monster(), &mind = make(u"SHGame.SHAIController"), &other = monster(), &does = make(u"SHGame.PawnActionLand"), &game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"));
            in(game, u"GameStats") = &make(u"SHGame.GameStats");
            const auto left = [&] { machine.Tell(man, u"OnUnpossess"); };
            Expect(fails(left, "nobody controlled"), "whom nobody controlled nobody can leave");
            in(man, u"Controller") = &mind, byte(man, u"m_SuperType") = 1, count(man, u"Health") = 5;
            for (ScriptObject* one : { &man, &other, &man })
                put(*around.lists, u"m_Pawns", one), put(*around.lists, u"m_HiddenSounds", one);
            put(man, u"m_ActiveActions", &does), left();
            Expect(count(does, u"m_Status") == 4 && list(man, u"m_ActiveActions").count == 0 && yes(man, u"m_ReadyToDestroy"), "what they did is over");
            Expect(list(*around.lists, u"m_Pawns").count == 1 && nth(*around.lists, u"m_Pawns", 0) == &other && list(*around.lists, u"m_HiddenSounds").count == 1 && real(*around.lists, u"m_TimeToUpdate") == 0, "nobody looks for them");
            ScriptObject &player = make(u"SHGame.SHPlayerController"), &wall = make(u"Engine.Actor");
            yes(player, u"bIsPlayer") = true, in(man, u"Controller") = &player, put(*around.glows, u"m_Instigators", &man), put(*around.glows, u"m_Instigators", &other);
            const auto glow = [&](ScriptObject& who, ScriptObject* below) -> ScriptObject& { ScriptObject& one = make(u"SHGame.SHInteractionEffect_EnvironmentHighlighting"); return in(one, u"m_Instigator") = &who, in(one, u"m_PrevEffect") = below, one; };
            ScriptObject &last = glow(man, nullptr), &middle = glow(other, &last), &top = glow(man, &middle);
            const Members touched = more(*around.glows, u"m_Actors");
            touched.Get<ScriptObject*>(u"m_Actor") = &wall, touched.Get<ScriptObject*>(u"m_Effect") = &top, left();
            Expect(list(*around.glows, u"m_Instigators").count == 1 && nth(*around.glows, u"m_Instigators", 0) == &other && at(*around.glows, u"m_Actors", 0).Get<ScriptObject*>(u"m_Effect") == &middle && !in(middle, u"m_PrevEffect"), "nor does anything glow for them");
            left();
            Expect(list(*around.glows, u"m_Instigators").count == 1, "once");
        }

        void Run() { Points(), Lamps(), Leaves(), Counting(), Looks(), Wounds(), Trees(), Gaits(), Controlled(), Things_(), Kinds(), Step(), Factory(), Saved(); }
    };
}

int main() { return RunTest<Newcomers>(); }
