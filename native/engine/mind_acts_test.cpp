// What people do and what is done to them (actions.h), and what they say (speech.h). With made-up people and no game data.
// The comparison with the original is native/parity/script_test.cpp.

#include "actions.h"
#include "ai_orders.h"
#include "mind_world.h"
#include "player_pictures.h"
#include "player_turn.h"
#include "speech.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        enum Course : int32_t { kInactive, kWaiting, kActive, kSucceeded, kDidNotSucceed };
        enum : uint32_t { kStrafes = 0, kFights = 1, kBlocks = 2, kWrestles = 3, kPushes = 4, kStunned = 7, kAtDoor = 8, kUnhurt = 9, kAtPoint = 10, kLies = 11, kStaysDown = 12, kScared = 15, kScaredLow = 16, kLed = 24, kUsesPoint = 29 };
        using Words = std::vector<std::string>;

        std::vector<std::pair<const char*, const ScriptFunction*>> watched; // scripts that do nothing: one is read when it is first called
        ScriptObject *foe = nullptr, *pictures = nullptr, *his_mind = nullptr;

        Test()
        {
            RegisterActions(machine, state), RegisterSpeech(machine, state);
            for (const auto& [cls, what] : { std::pair(u"SHGame.SHAIController", "SeePlayer"), { u"SHGame.SHPlayerController", "ClientPlayForceFeedbackWaveform" }, { u"SHGame.SHPlayerController", "ClientStopForceFeedbackWaveform" },
                                             { u"SHGame.SHPlayerController", "ClientHearSound" }, { u"SHGame.SHPawn", "CallDied" }, { u"SHGame.SHPawnScreamerBase", "ScreamEnd" }, { u"SHGame.SHPawnScreamerBase", "ScreamEmitterEnd" } })
                watched.push_back({ what, machine.FindFunction(Default(cls), Name(std::u16string(what, what + std::strlen(what)).c_str())) });
            foe = &Enemy(u"SHGame.SHPawn");
            for (ScriptObject* const one : { murphy, foe })
                Body(*one);
            ScriptObject &view = Make(u"OurEngine.OurEngineViewportClient"), &screen = Make(u"OurEngine.OurPostProcessManager");
            In(*At(*engine, u"GamePlayers"), u"ViewportClient") = &view, In(view, u"PostProcessManager") = &screen;
            // Eight pictures over the screen of the player
            pictures = &Make(u"SHGame.SHPlayerPostProcess"), In(*murphy, u"PostProcesses") = pictures;
            for (const char16_t* kind : { u"AddUber", u"Hit", u"Screamer", u"BleedOut", u"Flashlight", u"Balancing", u"JPTentacleHit", u"Death" })
            {
                ScriptObject &one = Make(std::u16string(u"SHGame.PlayerPostProcess") + kind), &chain = Make(u"Engine.PostProcessChain");
                In(one, u"Chain") = &chain, Put(chain, u"Effects", { &Make(u"Engine.RenderEffectToTexture"), &Make(u"Engine.RenderEffectToTexture") });
                More(*pictures, u"PlayerPostProcesses").Get<ScriptObject*>(u"PlayerPostProcess") = &one;
            }
        }
        ScriptObject& Enemy(const char16_t* kind)
        {
            ScriptObject& one = Person(kind);
            his_mind = &Make(u"SHGame.SHAIController");
            In(one, u"Controller") = his_mind, In(*his_mind, u"Pawn") = &one, In(one, u"WorldInfo") = info;
            return one;
        }
        void Body(ScriptObject& one)
        {
            ScriptObject& skin = Make(u"SHGame.SHAnimSkelMeshComponent");
            Of<Matrix>(skin, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {}), In(one, u"Mesh") = &skin, In(skin, u"Owner") = &one;
            In(one, u"m_HitEffect") = &Make(u"SHGame.SHPawnHitEffectBase");
            Whole(one, u"HealthMax") = Whole(one, u"Health") = 100, Whole(one, u"MaxDamage") = 50, Byte(one, u"Role") = 3;
        }

        ScriptObject& Action(const char16_t* kind)
        {
            ScriptObject& one = Make((std::u16string(u"SHGame.PawnAction") + kind).c_str());
            if (Steps::Is(machine, one, u"SHGame.PawnActionInteraction"))
                In(one, u"m_Desc") = &Make(u"SHGame.SHInteraction");
            return one;
        }
        Members Harm(ScriptObject& action) { return Inside(machine, action, u"m_PawnDamageInfo"); }
        ScriptObject& Blow(int32_t damage, ScriptObject* by)
        {
            ScriptObject& one = Action(u"Damage");
            Harm(one).Get<int32_t>(u"m_Damage") = damage, Harm(one).Get<ScriptObject*>(u"m_Instigator") = by;
            return one;
        }
        int32_t& Course(ScriptObject& action) { return Whole(action, u"m_Status"); }
        int32_t Do(ScriptObject& person, ScriptObject& action) { return machine.Tell(person, u"DoAction", &action), Course(action); }
        void End(ScriptObject& person, ScriptObject& action, int32_t how = kSucceeded) { Course(action) = how, machine.Tell(person, u"ActionHasEnded", &action); }
        void Set(uint32_t which, bool on = true, ScriptObject* person = nullptr) { SetPawnState(machine, person ? *person : *murphy, which, on, nullptr); }
        bool Has(std::initializer_list<uint32_t> all, ScriptObject* person = nullptr) // these and no others
        {
            for (uint32_t i = 0; i < 40; i++)
                if (HasPawnState(machine, person ? *person : *murphy, i) != (std::find(all.begin(), all.end(), i) != all.end()))
                    return false;
            return true;
        }
        bool Heard(const Words& wanted)
        {
            Words heard;
            for (const auto& [name, function] : watched)
                if (std::exchange(function->ready, false))
                    heard.push_back(name);
            if (heard != wanted)
                for (const std::string& one : heard)
                    std::printf("      heard %s\n", one.c_str());
            return heard == wanted;
        }
        ScriptObject& Use(const char16_t* kind, ScriptObject* target, uint8_t id = 0)
        {
            ScriptObject &action = Action(kind), &what = Make(u"SHGame.SHInteraction");
            In(action, u"m_Desc") = &what, In(what, u"m_Target") = target, Byte(what, u"m_ID") = id;
            return action;
        }

        void Courses()
        {
            ScriptObject& one = Action(u"Turn");
            const auto is = [&](std::initializer_list<const char16_t*> all) {
                for (const char16_t* name : { u"IsDone", u"IsNotDone", u"IsInactive", u"IsWaiting", u"IsActive", u"IsSuccess", u"IsFailed" })
                    if (machine.AskWith(one, name) != (std::find_if(all.begin(), all.end(), [&](const char16_t* x) { return std::u16string(x) == name; }) != all.end()))
                        return false;
                return true;
            };
            const bool first = is({ u"IsNotDone", u"IsInactive" });
            machine.Tell(one, u"Waiting");
            const bool waits = is({ u"IsNotDone", u"IsWaiting" });
            machine.Tell(one, u"Activate");
            const bool active = is({ u"IsNotDone", u"IsActive" });
            machine.Tell(one, u"Success");
            const bool well = is({ u"IsDone", u"IsSuccess" });
            machine.Tell(one, u"Fail");
            Expect(first && waits && active && well && is({ u"IsDone", u"IsFailed" }), "how far an action is");
            ScriptObject &blow = Action(u"AttackStandard"), &step = Action(u"AttackStandard");
            Course(blow) = Course(step) = kActive, Byte(blow, u"m_Type") = 1, Put(*murphy, u"m_ActiveActions", { &blow, &step, &one });
            Expect(BlowsGoingOn(machine, *murphy) == 1, "blows that go on");
        }

        void Hurting()
        {
            ScriptObject& hit = Blow(30, foe);
            Do(*murphy, hit);
            Expect(Whole(*murphy, u"Health") == 70 && Heard({}), "a blow");
            Do(*murphy, Blow(500, foe));
            Expect(Whole(*murphy, u"Health") == 1, "that alone never kills");
            // The gamepad shakes between two ways, by how hard it was
            ScriptObject& type = Default(u"SHGame.SHDamageType");
            const auto wave = [&](const char16_t* name, uint8_t left, float seconds) {
                ScriptObject& one = Make(u"Engine.ForceFeedbackWaveform");
                const Members sample = More(one, u"Samples");
                sample.Get<uint8_t>(u"LeftAmplitude") = left, sample.Get<float>(u"Duration") = seconds, sample.Get<uint8_t>(u"LeftFunction") = left, In(type, name) = &one;
                return sample;
            };
            wave(u"DamagedFFWaveform", 10, 1), wave(u"DamagedFFWaveform2", 110, 3), wave(u"BlockedFFWaveform", 1, 1), wave(u"BlockedFFWaveform2", 1, 1);
            const Members out = wave(u"InterpFFWaveform", 0, 0);
            Whole(*murphy, u"Health") = 100;
            ScriptObject& typed = Blow(25, foe);
            Harm(typed).Get<ScriptObject*>(u"m_DamageType") = Class(u"SHGame.SHDamageType");
            Do(*murphy, typed);
            Expect(out.Get<uint8_t>(u"LeftAmplitude") == 60 && out.Get<float>(u"Duration") == 2 && out.Get<uint8_t>(u"LeftFunction") == 10 && Heard({ "ClientPlayForceFeedbackWaveform" }), "the gamepad shakes");
            Harm(typed).Get<bool>(u"m_Blocked") = true, Harm(typed).Get<int32_t>(u"m_Damage") = 500, Do(*murphy, typed);
            Expect(out.Get<uint8_t>(u"LeftAmplitude") == 1 && Heard({ "ClientPlayForceFeedbackWaveform" }), "less if it is blocked");
            In(type, u"InterpFFWaveform") = nullptr;
            Expect(Refused([&] { Do(*murphy, typed); }, "does not shake"), "a kind of damage without that");
            // Somebody with a mind of their own sees who it was
            ScriptObject& back = Blow(10, murphy);
            Do(*foe, back);
            Expect(Whole(*foe, u"Health") == 90 && Heard({ "SeePlayer" }), "they see who it was");
            // Before it: some can't be hurt
            Set(kUnhurt), Yes(hit, u"bKill") = true;
            machine.Tell(*murphy, u"PreDoAction", &hit);
            const bool unhurt = Harm(hit).Get<int32_t>(u"m_Damage") == 0 && !Yes(hit, u"bKill");
            Set(kUnhurt, false), Yes(hit, u"bKill") = true, machine.Tell(*murphy, u"PreDoAction", &hit);
            Expect(unhurt && Harm(hit).Get<bool>(u"m_WithoutInjurySound"), "nobody screams who is killed at once");
            // Afterwards nothing is kept of it
            End(*murphy, typed);
            Expect(!Harm(typed).Get<ScriptObject*>(u"m_Instigator"), "and what belongs to it is let go");
        }

        void Breaking() // parts of a body
        {
            ScriptObject &skin = *In(*foe, u"Mesh"), &look = Make(u"Engine.SkeletalMesh"), &sparks = Make(u"Engine.ParticleSystem"), &asset = Make(u"Engine.PhysicsAsset"), &bodies = Make(u"Engine.PhysicsAssetInstance");
            ScriptObject &wrist = Make(u"Engine.SkeletalMeshSocket"), &arm_body = Make(u"Engine.RB_BodyInstance"), &head_body = Make(u"Engine.RB_BodyInstance"), &arm_setup = Make(u"Engine.RB_BodySetup"), &head_setup = Make(u"Engine.RB_BodySetup");
            In(skin, u"SkeletalMesh") = &look, state.skeletons[&look].bones = { Name(u"Hips"), Name(u"Arm"), Name(u"Hand"), Name(u"Head") }, state.skeletons[&look].parents = { 0, 0, 1, 0 };
            Of<ScriptName>(wrist, u"SocketName") = Name(u"Wrist"), Of<ScriptName>(wrist, u"BoneName") = Name(u"Hand"), Put(look, u"Sockets", { &wrist });
            In(skin, u"PhysicsAsset") = &asset, In(skin, u"PhysicsAssetInstance") = &bodies, Put(asset, u"BodySetup", { &arm_setup, &head_setup }), Put(bodies, u"Bodies", { &arm_body, &head_body });
            Of<ScriptName>(arm_setup, u"BoneName") = Name(u"Hand"), Of<ScriptName>(head_setup, u"BoneName") = Name(u"Head");
            Yes(arm_body, u"bEnableCollisionResponse") = Yes(head_body, u"bEnableCollisionResponse") = true;
            ResizeArray(ElementOf(machine, skin, u"LocalAtoms"), List(skin, u"LocalAtoms"), 4), ResizeArray(ElementOf(machine, skin, u"BoneVisibility"), List(skin, u"BoneVisibility"), 4);
            auto* const atoms = reinterpret_cast<BoneAtom*>(List(skin, u"LocalAtoms").data);
            auto* const seen = reinterpret_cast<uint8_t*>(List(skin, u"BoneVisibility").data);
            for (int i = 0; i < 4; i++)
                atoms[i].scale = 1, seen[i] = 1;
            More(skin, u"LODInfo"), More(skin, u"LODInfo");
            InList(machine, skin, u"LODInfo", List(skin, u"LODInfo"), 1).Get<uint8_t>(u"InstanceWeightUsage") = 1, Whole(skin, u"bRequiredBonesUpToDate") = 7;
            for (const auto& [name, bone] : { std::pair{ u"Nothing", u"None" }, { u"Arm", u"Arm" }, { u"Head", u"Head" } })
            {
                const Members part = More(*foe, u"m_DestructibleBodyParts");
                part.Get<ScriptName>(u"m_Name") = Name(name), part.Get<ScriptName>(u"m_Bone") = std::u16string_view(bone) == u"None" ? ScriptName{} : Name(bone);
                part.Get<ScriptName>(u"m_ParticleSocket") = Name(u"Wrist"), part.Get<ScriptObject*>(u"m_ParticleTemplate") = name[0] == u'A' ? &sparks : nullptr;
            }
            const auto hit = [&](const char16_t* bone) {
                ScriptObject& blow = Blow(1, murphy);
                Harm(blow).Get<ScriptName>(u"m_BoneName") = Name(bone), Do(*foe, blow);
                return Count(*foe, u"m_DestructibleBodyParts");
            };
            Expect(hit(u"Hips") == 3 && hit(u"Tail") == 3 && !Count(*foe, u"m_ActiveComponents"), "a blow where nothing can break off");
            const bool breaks = hit(u"Hand") == 2;
            ScriptObject* const flies = Count(*foe, u"m_ActiveComponents") == 1 ? At(*foe, u"m_ActiveComponents") : nullptr;
            Expect(breaks && flies && In(*flies, u"Template") == &sparks && Byte(*flies, u"TickGroup") == 3, "an arm breaks off when the hand is hit, with sparks");
            Expect(atoms[1].scale == 0 && !seen[1] && atoms[2].scale == 1 && atoms[3].scale == 1 && !Yes(arm_body, u"bEnableCollisionResponse") && Yes(head_body, u"bEnableCollisionResponse"), "it is not seen any more, and pushes nobody");
            const auto detail = [&](int32_t i) { return InList(machine, skin, u"LODInfo", List(skin, u"LODInfo"), i); };
            const auto pair = [&](int32_t i) { return reinterpret_cast<const ScriptName*>(List(skin, u"InstanceVertexWeightBones").data) + i * 2; };
            Expect(detail(0).Get<bool>(u"bAlwaysUseInstanceWeights") && detail(0).Get<bool>(u"bNeedsInstanceWeightUpdate") && detail(1).Get<bool>(u"bAlwaysUseInstanceWeights") && Whole(skin, u"bRequiredBonesUpToDate") == 0, "the corners around it have other weights");
            Expect(Count(skin, u"InstanceVertexWeightBones") == 1 && pair(0)[0] == Name(u"Arm") && pair(0)[1] == Name(u"Hips"), "those of the shoulder");
            Whole(skin, u"bRequiredBonesUpToDate") = 7;
            Expect(hit(u"Hand") == 2 && hit(u"Head") == 1 && Count(skin, u"InstanceVertexWeightBones") == 2 && pair(1)[0] == Name(u"Head") && Whole(skin, u"bRequiredBonesUpToDate") == 7, "each goes once");
            Expect(Count(*foe, u"m_ActiveComponents") == 1, "without sparks if it has none");
        }

        void Dying()
        {
            const auto dies = [&](ScriptObject& who, ScriptObject* by, bool firearm = false) {
                ScriptObject& last = Blow(5, by);
                Yes(last, u"bKill") = true, Harm(last).Get<Vector>(u"m_Momentum") = { 1, 2, 3 }, Harm(last).Get<uint8_t>(u"m_WpnCharacter") = firearm ? 2 : 0;
                Way(who, u"Velocity") = { 10, 0, 0 }, Do(who, last);
                return Whole(who, u"Health") == 0 && Way(who, u"Velocity") == Vector{ 11, 2, 3 } && Yes(who, u"bTearOff");
            };
            ScriptObject &game = *In(*info, u"Game"), &counts = Make(u"SHGame.GameStats");
            In(game, u"GameStats") = &counts;
            const bool plain = dies(*foe, nullptr);
            Expect(plain && Heard({ "CallDied" }), "somebody dies");
            Expect(dies(*foe, murphy) && Heard({ "SeePlayer", "CallDied" }), "who is dead already dies once more");
            Expect(dies(*murphy, foe) && state.death_is_shown, "the player's death has a screen of its own");
            Expect(Yes(*player, u"bRestoreStateAfterRespawn"), "and is remembered");
            // Lying there for good is like death for the level
            ScriptObject &other = Enemy(u"SHGame.SHPawn"), &down = Blow(5, murphy);
            Body(other), Yes(down, u"bPermanentKnockDown") = true, Do(other, down);
            Expect(Has({ kStaysDown }, &other) && Whole(other, u"Health") == 95, "or somebody never stands up again");
        }

        void States()
        {
            const auto end = [&](const char16_t* kind) { End(*murphy, Action(kind)); };
            const auto style = [&](const char16_t* kind) {
                ScriptObject& one = Action(u"SetLocomotionStyle");
                In(one, u"Style") = Class((std::u16string(u"SHGame.LocomotionStyle") + kind).c_str()), End(*murphy, one);
            };
            Real(*info, u"TimeSeconds") = 50;
            style(u"Combat");
            const bool fights = Has({ kFights }) && Real(*murphy, u"m_LastCombatActionTimeStamp") == 50;
            style(u"Strafe");
            const bool strafes = Has({ kStrafes });
            style(u"ScaredNormal");
            const bool scared = Has({ kScared });
            style(u"ScaredDown");
            const bool low = Has({ kScaredLow });
            style(u"Block");
            const bool blocks = Has({ kBlocks });
            style(u"Normal");
            Expect(fights && strafes && scared && low && blocks && Has({}), "ways to go");

            Set(kFights), end(u"BlockStart");
            const bool begins = Has({ kBlocks }) && Real(*murphy, u"m_LastBlockActionTimeStamp") == 50;
            end(u"BlockStop");
            Expect(begins && Has({}), "blocking");
            Real(*murphy, u"m_LastCombatActionTimeStamp") = 0, end(u"AttackStandard");
            const bool step = Real(*murphy, u"m_LastCombatActionTimeStamp") == 0;
            ScriptObject& blow = Action(u"AttackStandard");
            Byte(blow, u"m_Type") = 1, In(blow, u"m_Target") = foe, End(*murphy, blow);
            Expect(step && Real(*murphy, u"m_LastCombatActionTimeStamp") == 50 && !In(blow, u"m_Target"), "a blow is remembered");
            Real(*murphy, u"m_LastCombatActionTimeStamp") = 0, end(u"AttackSpecial");
            Expect(Real(*murphy, u"m_LastCombatActionTimeStamp") == 50, "a special one too");

            ScriptObject &door = Make(u"SHGame.Door"), &open = Use(u"Open", &door);
            End(*murphy, open);
            const bool at_door = Has({ kAtDoor });
            End(*murphy, open);
            const bool through = Has({});
            End(*murphy, open), end(u"Close");
            Expect(at_door && through && Has({}), "a door");
            End(*murphy, Use(u"PushStart", &Make(u"SHGame.PushableObject")));
            const bool pushes = Has({ kPushes });
            end(u"PushStop");
            Expect(pushes && Has({}), "something to push");
            Set(kBlocks), end(u"StartStun");
            const bool stunned = Has({ kStunned }) && Heard({ "ClientPlayForceFeedbackWaveform" });
            end(u"StopStun");
            Expect(stunned && Has({}) && Heard({ "ClientStopForceFeedbackWaveform" }), "stunned");
            ScriptObject& close = Action(u"StartCloseCombat");
            In(close, u"m_Enemy") = foe, Set(kBlocks), Do(*murphy, close);
            const bool wrestles = Has({ kFights, kWrestles });
            End(*murphy, close), end(u"StopCloseCombat");
            Expect(wrestles && Has({ kFights }), "wrestling");
            Set(kFights, false), Do(*murphy, Action(u"ExternalControlStart"));
            const bool led = Has({ kLed });
            end(u"ExternalControlStop");
            Expect(led && Has({}), "led by somebody else");
            ScriptObject& up = Action(u"StandUp");
            Real(up, u"m_HealthPercentage") = 30, Whole(*foe, u"HealthMax") = 200, Course(blow) = kActive, Put(*foe, u"m_ActiveActions", { &blow }), Do(*foe, up);
            const bool stops = Course(blow) == kDidNotSucceed;
            End(*foe, up);
            Expect(stops && Whole(*foe, u"Health") == 60, "standing up again");
        }

        void Points() // where something can be done
        {
            ScriptObject &point = Make(u"SHGame.ActionPoint2"), &use = Use(u"ActionPointUse", &point);
            Put(point, u"m_AnimLinkActors", {}), More(point, u"m_AnimLinkActors"), More(point, u"m_AnimLinkActors");
            machine.Tell(*foe, u"PreDoAction", &use);
            const bool linked = Count(*foe, u"m_AnimLinkActors") == 2;
            Do(*foe, use);
            const bool at = Has({ kAtPoint, kUsesPoint }, foe);
            Yes(use, u"bDoNotFinish") = true, End(*foe, use);
            const bool stays = Has({ kAtPoint, kUsesPoint }, foe) && Count(*foe, u"m_AnimLinkActors") == 2;
            Yes(use, u"bDoNotFinish") = false, End(*foe, use);
            Expect(linked && at && stays && Has({}, foe) && Count(*foe, u"m_AnimLinkActors") == 0, "at a point");
            ScriptObject& idles = Use(u"ActionPointUse", &point, 21);
            Of<ScriptName>(idles, u"CustomIdle") = Name(u"Sits"), End(*foe, idles);
            const bool sits = Has({ kAtPoint, kUsesPoint }, foe);
            Of<ScriptName>(idles, u"CustomIdle") = {}, End(*foe, idles);
            const bool leaves = Has({}, foe);
            Do(*foe, use), End(*foe, Action(u"StopActionPointUse"));
            Expect(sits && leaves && Has({}, foe), "until they stop");
            End(*foe, Use(u"HidespotEnter", &point));
            const bool hides = Has({ kAtPoint }, foe);
            End(*foe, Action(u"HidespotLeave"));
            Expect(hides && Has({}, foe), "hiding");
            ScriptObject& at_once = Use(u"Open", nullptr, 15);
            Expect(Do(*foe, at_once) == kSucceeded && Do(*foe, Use(u"Open", nullptr)) == kInactive, "some things are done at once");
        }

        void Small()
        {
            const auto at_once = [&](const char16_t* kind) { return Do(*murphy, Action(kind)) == kSucceeded; };
            Expect(at_once(u"Use") && at_once(u"Lock") && at_once(u"Unlock") && at_once(u"Hit") && at_once(u"SetCamera") && at_once(u"SetCameraZoom") && at_once(u"SetCameraTarget") && at_once(u"SpawnBats"), "what is done at once");
            ScriptObject &heals = Action(u"Heal"), &kit = Make(u"SHGame.SHInventoryDef_Medikit");
            Whole(kit, u"m_ModHealth") = 50, In(heals, u"m_Medikit") = &kit, Whole(*murphy, u"Health") = 30;
            const bool some = Do(*murphy, heals) == kSucceeded && Whole(*murphy, u"Health") == 80;
            Do(*murphy, heals);
            Expect(some && Whole(*murphy, u"Health") == 100, "a medikit");
            ScriptObject& speed = Action(u"SetGameSpeed");
            Real(speed, u"m_GameSpeed") = 0.5f, Real(speed, u"m_TimeDilatation") = 0.25f;
            Expect(Do(*murphy, speed) == kSucceeded && Real(*In(*info, u"Game"), u"GameSpeed") == 0.5f && Real(*info, u"TimeDilation") == 0.25f, "the speed of the game");
            ScriptObject &camera = Make(u"SHGame.SHPlayerCamera"), &looks = Action(u"SetCameraTarget");
            In(*player, u"PlayerCamera") = &camera, In(looks, u"m_Target") = foe, Do(*murphy, looks);
            Expect(In(camera, u"CameraTarget") == foe, "what the camera looks at");
            ScriptObject& blow = Action(u"AttackSpecial");
            In(blow, u"m_Target") = murphy, Do(*foe, blow);
            Expect(In(*foe, u"m_BatTarget") == murphy, "whom a blow is for");
            Agent(foe), Real(*foe, u"m_BlockedSlowdownTime") = 3, Do(*foe, Action(u"Blocked"));
            Expect(Real(*foe, u"m_BlockedSlowdownTimer") == 3, "somebody whose blow was blocked is slower");
            Do(*murphy, Action(u"Blocked"));
            Expect(Count(*memory, u"m_NewRequests") == 1, "the player remembers it");
            ScriptObject& named = Action(u"AttackName");
            Yes(named, u"m_CountAsBlock") = true, Do(*murphy, named);
            const bool blocks = Has({ kBlocks });
            End(*murphy, named);
            Expect(blocks && Has({}), "a blow that counts as blocking");
            const auto refuses = [&](ScriptObject& who, const char16_t* kind, const char* why) { return Refused([&] { Do(who, Action(kind)); }, why); };
            In(*foe, u"m_BatArchetype") = In(*foe, u"m_BatMaterial") = info;
            Expect(refuses(*foe, u"SpawnBats", "bats"), "what is not written");
            // The diary is asked for and opens with the next frame
            ScriptObject &shelf = Make(u"SHGame.BookCase"), &diary = Make(u"SHGame.DiaryBook"), &reads = Action(u"UIOpenDiary"), &looks_in = Action(u"UIOpenInventory");
            In(*info, u"Game") = game, In(*game, u"BookCase") = In(*game, u"Inventory") = nullptr;
            const bool nothing = Do(*murphy, reads) == kDidNotSucceed && Do(*murphy, looks_in) == kDidNotSucceed;
            In(*game, u"BookCase") = &shelf, Of<ScriptName>(diary, u"Identifier") = Name(u"Diary"), Of<ScriptName>(reads, u"m_Content") = Name(u"Map");
            const bool none = Do(*murphy, reads) == kDidNotSucceed;
            Put(shelf, u"Books", { &diary });
            const Members wanted = Inside(machine, shelf, u"PendingBook");
            const ScriptDelegate& tells = Of<ScriptDelegate>(shelf, u"__NotifyClosed__Delegate");
            Expect(nothing && none && Do(*murphy, reads) == kActive && wanted.Get<ScriptObject*>(u"Book") == &diary && wanted.Get<ScriptName>(u"Content") == Name(u"Map") && tells.object == murphy && tells.function == Name(u"OnUIClosed"), "the diary, if there is one");
            Put(*murphy, u"m_ActiveActions", { nullptr, &named, &reads });
            ScriptObject* const nobody = nullptr;
            machine.Tell(*murphy, u"OnUIClosed", nobody), machine.Tell(*murphy, u"OnUIClosed", &named);
            const bool still = Course(reads) == kActive;
            machine.Tell(*murphy, u"OnUIClosed", &diary);
            const bool read = Course(reads) == kSucceeded;
            End(*murphy, reads, kDidNotSucceed), End(*murphy, looks_in, kDidNotSucceed);
            Expect(still && read && !wanted.Get<ScriptObject*>(u"Book"), "closed, they have done it; if they could not, nothing opens any more");
            Put(*murphy, u"m_ActiveActions", {});
            // From the bag
            ScriptObject &takes = Action(u"Inventory"), &item = Make(u"SHGame.SHInventory"), &kind = Make(u"SHGame.SHInventoryDef");
            More(*bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &item, In(item, u"m_Definition") = &kind, Inside(machine, kind, u"m_Data").Get<std::u16string>(u"m_ID") = u"Axe";
            Of<ScriptName>(takes, u"m_ID") = Name(u"Equip");
            Expect(Refused([&] { Do(*murphy, takes); }, "but not what"), "something from the bag");
            ResizeArray(ElementOf(machine, takes, u"m_Indices"), List(takes, u"m_Indices"), 1);
            const bool taken = Do(*murphy, takes) == kSucceeded;
            Of<ScriptName>(takes, u"m_ID") = Name(u"Unequip");
            const bool away = Do(*murphy, takes) == kSucceeded;
            Of<ScriptName>(takes, u"m_ID") = Name(u"Use"), Course(takes) = kActive;
            Expect(taken && away && Do(*murphy, takes) == kActive, "taken in the hand, or put away");
        }

        void Next() // what waits for something else
        {
            ScriptObject &first = Action(u"Turn"), &second = Action(u"Turn"), &wait = Make(u"OurGameAI.Pair"), &fails = Make(u"OurGameAI.Pair");
            In(wait, u"m_First") = In(fails, u"m_First") = &first, In(wait, u"m_Second") = In(fails, u"m_Second") = &second, Put(*foe, u"m_WaitingActions", { &wait, &fails });
            End(*foe, first);
            const bool goes = At(*foe, u"m_NewActions") == &second && Count(*foe, u"m_WaitingActions") == 1;
            End(*foe, first, kDidNotSucceed);
            Expect(goes && Course(second) == kDidNotSucceed && Count(*foe, u"m_WaitingActions") == 0, "one after the other, if the first went well");
        }

        void Kinds() // of people
        {
            ScriptObject &screams = Enemy(u"SHGame.SHPawnScreamerBase"), &scream = Action(u"AttackSpecial");
            Body(screams), Do(screams, scream);
            const bool begins = In(screams, u"m_ScreamAction") == &scream;
            Do(screams, Blow(1, nullptr));
            const bool hurt = Heard({ "ScreamEnd" });
            End(screams, scream);
            Expect(begins && hurt && !In(screams, u"m_ScreamAction") && Heard({ "ScreamEmitterEnd" }), "one who screams");
            ScriptObject &shadow = Enemy(u"SHGame.SHPawnShadowBase"), &wheel = Enemy(u"SHGame.SHPawnBoss_WheelmanBigBase"), &bogey = Enemy(u"SHGame.SHPawnBogeymanBase");
            In(shadow, u"m_PawnHeart") = foe;
            Of<ScriptName>(Default(u"SHGameAI.SHAIServiceRequestDamage"), u"m_ServiceID") = Name(u"Input");
            Body(shadow), In(shadow, u"m_PawnHeart") = murphy;
            ScriptObject& through = Blow(7, foe);
            Of<Vector>(*murphy, u"Location") = { 10, 20, 30 }, Of<Vector>(*foe, u"Location") = { 10, 20, 90 };
            Do(shadow, through);
            const Members told = Harm(*In(*At(*input, u"m_OtherRequests"), u"m_DamageInfo"));
            const Vector at = told.Get<Vector>(u"m_Location"), from = told.Get<Vector>(u"m_Normal");
            Expect(Count(*input, u"m_OtherRequests") == 1 && told.Get<int32_t>(u"m_Damage") == 7 && told.Get<ScriptObject*>(u"m_Instigator") == foe && told.Get<ScriptObject*>(u"m_DamageType") == Class(u"SHGame.SHDamageType_NoAnimReaction") && at == Vector{ 10, 20, 30 } && from == Vector{ 0, 0, 1 }, "what hurts a shadow hurts who throws it");
            Expect(Whole(shadow, u"Health") == 100 && Harm(through).Get<int32_t>(u"m_Damage") == 0, "and not the shadow");
            Yes(shadow, u"VisibilityState") = true, End(shadow, Action(u"Turn"));
            const bool stays = Yes(shadow, u"VisibilityState");
            End(shadow, Action(u"AttackSpecial"));
            Expect(stays && !Yes(shadow, u"VisibilityState"), "after a blow it goes out of sight");
            Do(wheel, Action(u"Turn"));
            ScriptObject& takes = Make(u"SHGame.BogeymanActionAttack");
            Body(bogey), Whole(bogey, u"Health") = 5, Byte(takes, u"m_AttackType") = 3, End(bogey, takes);
            Expect(Whole(bogey, u"Health") == 100, "one who takes strength from others");
            // Murphy's heart
            ScriptObject &charles = Person(u"SHGame.SHPawnCharlesBase"), &heart = Make(u"SHGame.HeartBeat"), &trail = Make(u"SHGame.ActionPoint2_Trajectory"), &heals = Action(u"Heal");
            Body(charles), In(charles, u"HeartBeatEffect") = &heart, In(heals, u"m_Medikit") = &Make(u"SHGame.SHInventoryDef_Medikit");
            Do(charles, Blow(20, nullptr));
            const bool heard = Whole(heart, u"PawnHealth") == 80 && Whole(heart, u"ShockDamage") == 20;
            Whole(charles, u"Health") = 60, Do(charles, heals);
            const bool better = Whole(heart, u"PawnHealth") == 60;
            Do(charles, Use(u"TrajectoryEnter", &trail));
            const bool quiet = Yes(heart, u"bDisabled");
            Do(charles, Action(u"TrajectoryLeave"));
            Expect(heard && better && quiet && !Yes(heart, u"bDisabled"), "the player's heart");
            Expect(Do(charles, Action(u"GadgetUse")) == kSucceeded && Do(charles, Action(u"AutohealSetting")) == kSucceeded, "and settings");
        }

        int32_t Sounds() // how many screams belong to the only action that is remembered
        {
            const ScriptArray& all = List(*state.noises, u"m_Records");
            return all.count == 1 ? InList(machine, *state.noises, u"m_Records", all, 0).Get<ScriptArray>(u"m_Sounds").count : -all.count;
        }
        void Hearing()
        {
            ScriptObject &loud = Make(u"Engine.SoundCue"), &screams = Make(u"Engine.SoundCue"), &hits = Make(u"Engine.SoundCue"), &flesh = Make(u"SHGame.SHSemanticMaterial2_Pawn");
            for (ScriptObject* const cue : { &loud, &screams, &hits })
                Real(*cue, u"Duration") = 5;
            state.surfaces = &Make(u"SHGame.SHSemanticMaterial2Manager"), state.noises = &Make(u"SHGame.SHSoundAnimNotifyManager"), Yes(*engine, u"bUseSound") = true;
            Inside(machine, flesh, u"m_Injury").Get<ScriptObject*>(u"m_SoundHeavy") = &loud, Inside(machine, flesh, u"m_Injury").Get<ScriptObject*>(u"m_SoundNormal") = &screams;
            Inside(machine, flesh, u"m_Sharp").Inside(u"m_1Normal").Get<ScriptObject*>(u"m_Sound") = &hits;
            // What there is to know hangs on the matter, on one it comes from, on the body, or is the usual
            ScriptObject &matter = Make(u"Engine.PhysicalMaterial"), &from = Make(u"Engine.PhysicalMaterial"), &more = Make(u"SHGame.SHPhysicalMaterialProperty"), &bodies = Make(u"Engine.PhysicsAsset"), &part = Make(u"Engine.RB_BodySetup");
            In(matter, u"Parent") = &from, In(from, u"PhysicalMaterialProperty") = &more, In(more, u"m_SemanticMaterial") = &flesh;
            ScriptObject& hit = Blow(1, foe);
            Harm(hit).Get<uint8_t>(u"m_AttackType") = 1, Harm(hit).Get<uint8_t>(u"m_WpnCharacter") = 1, Harm(hit).Get<ScriptObject*>(u"m_PhyMaterial") = &matter;
            Do(*murphy, hit);
            const bool both = Sounds() == 1 && Heard({ "ClientHearSound" });
            Harm(hit).Get<ScriptObject*>(u"m_PhyMaterial") = nullptr, Do(*murphy, hit);
            const bool unknown = Heard({});
            In(*In(*murphy, u"Mesh"), u"PhysicsAsset") = &bodies, Put(bodies, u"BodySetup", { &part }), In(part, u"PhysMaterial") = &from, Harm(hit).Get<int32_t>(u"m_Reaction") = 3;
            Harm(hit).Get<bool>(u"m_WithoutImpactSound") = true, Do(*murphy, hit);
            const bool heavy = Sounds() == 2 && Heard({});
            In(part, u"PhysMaterial") = nullptr, In(*state.surfaces, u"m_DefMaterialPawn") = &flesh, Harm(hit).Get<int32_t>(u"m_Reaction") = 0, Harm(hit).Get<bool>(u"m_WithoutImpactSound") = false, Do(*murphy, hit);
            Expect(both && unknown && heavy && Heard({ "ClientHearSound" }), "what a blow sounds like");
            Harm(hit).Get<uint8_t>(u"m_WpnCharacter") = 3;
            Expect(Refused([&] { Do(*murphy, hit); }, "that there is not"), "a weapon of an unknown kind");
            // One that is blocked sounds like what holds it off
            ScriptObject &wood = Make(u"SHGame.SHSemanticMaterial2_Standard"), &known = Make(u"SHGame.SHSemanticMaterial2Def_Standard"), &knock = Make(u"Engine.SoundCue"), &clang = Make(u"Engine.SoundCue");
            Real(knock, u"Duration") = Real(clang, u"Duration") = 5;
            Put(wood, u"m_Definitions", { &known }), Inside(machine, known, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = &knock;
            const Members metal = More(known, u"m_MeleeSpec");
            metal.Get<uint8_t>(u"m_ID") = 2, metal.Get<ScriptObject*>(u"m_Sound") = &clang;
            Harm(hit).Get<bool>(u"m_Blocked") = true, In(*state.surfaces, u"m_DefMaterialStandard") = &wood, Do(*murphy, hit);
            const bool usual = Heard({ "ClientHearSound" });
            Harm(hit).Get<uint8_t>(u"m_WpnMaterial") = 2;
            ScriptObject &axe = Make(u"SHGame.SHInventory"), &shape = Make(u"Engine.SkeletalMeshComponent");
            More(*hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &axe, In(axe, u"m_Mesh") = &shape, In(shape, u"PhysicsAsset") = &bodies, In(part, u"PhysMaterial") = &from, In(more, u"m_SemanticMaterial") = &wood, Do(*murphy, hit);
            Expect(usual && Heard({ "ClientHearSound" }), "what holds a blow off");
        }

        void Speaking()
        {
            // Two files with lines
            ScriptObject &file = Make(u"SHGame.LocalizedPackageInfo"), &table = Make(u"SHGame.LocalizationTable"), &empty = Make(u"SHGame.LocalizedPackageInfo"), &wave = Make(u"Engine.SoundNodeWave"), &cue = Make(u"Engine.SoundCue");
            state.texts = { { u"loc_other", &empty }, { u"LOC_bus", &file } }, In(file, u"mLocalizationTable") = &table, Real(wave, u"Duration") = 3, Real(cue, u"Duration") = 3, Yes(*engine, u"bUseSound") = true;
            const auto line = [&](const char16_t* name, const char16_t* group, uint8_t whose, bool sounds) {
                const Members one = More(table, u"Chunks");
                one.Get<ScriptName>(u"Token") = Name(name), one.Get<std::u16string>(u"Group") = group, one.Get<std::u16string>(u"Text") = u"1234567890", one.Get<uint8_t>(u"PawnType") = whose;
                one.Get<ScriptObject*>(u"Sound") = sounds ? &wave : nullptr, one.Get<ScriptObject*>(u"SoundCue") = &cue;
            };
            line(u"Hello", u"Greets", 1, true), line(u"Bye", u"Leaves", 5, true), line(u"Hm", u"", 1, false);
            Byte(*foe, u"m_PawnType") = 3, Real(*foe, u"ReadSpeed") = 0.5f;
            const auto lasts = [&](const char16_t* name, bool reads) { return LengthOfSpeech(machine, state, *foe, name, reads); };
            Expect(lasts(u"Hello", false) == 3 && lasts(u"Hello", true) == 5.5f && lasts(u"Nothing", true) == 0 && lasts(u"", true) == 0, "how long a line takes");
            Expect(LineNamed(machine, state, Name(u"bus.Hello")) && !LineNamed(machine, state, Name(u"other.Hello")) && !LineNamed(machine, state, Name(u"none.Hello")), "a line by its file");
            const auto say = [&](const char16_t* what, bool group = false) {
                ScriptObject& action = Action(u"Turn");
                return Speak(machine, state, *foe, what, group, &action) == (Course(action) == kSucceeded) && Course(action) == kSucceeded;
            };
            const auto voice = [&]() -> ScriptObject& { return *In(*foe, u"m_SpeechAudioComponent"); };
            Expect(say(u"") && !In(*foe, u"m_SpeechAudioComponent"), "nothing to say");
            const bool says = say(u"Hello");
            Expect(says && In(voice(), u"SoundCue") == In(*foe, u"m_SpeechSoundCue") && In(*foe, u"m_SpeechSoundCue") != &cue && Real(*In(*foe, u"m_SpeechSoundCue"), u"Duration") == 3 && Yes(voice(), u"bAlwaysPlay"), "somebody says something");
            ScriptObject* const first = In(*foe, u"m_SpeechSoundCue");
            Expect(say(u"Greets", true) && In(*foe, u"m_SpeechSoundCue") == first && !say(u"Leaves", true) && !say(u"Unknown", true), "any line of a group that is for them");
            Expect(!say(u"Hm") && !say(u"Nothing"), "lines that nobody can say");
            Yes(voice(), u"bWasPlaying") = true, Yes(voice(), u"bFinished") = false;
            const bool stops = StopSpeaking(machine, state, *foe);
            Yes(voice(), u"bFinished") = true;
            Expect(stops && !StopSpeaking(machine, state, *foe) && !say(u"!Stop_Speech!"), "they stop");
            // What characters do says the same
            ScriptObject &speaks = Action(u"Speech"), &gesture = Action(u"Gesture");
            Of<ScriptName>(speaks, u"m_ID") = Name(u"Hello"), Of<ScriptName>(gesture, u"m_ID") = Name(u"Hello");
            Expect(Do(*foe, speaks) == kSucceeded && Do(*foe, gesture) == kInactive, "as an action");
            Byte(speaks, u"m_Operation") = 1, Do(*foe, speaks);
            In(*first, u"FaceFXAnimSetRef") = info, SpeechEnds(machine, state, *foe, nullptr);
            Expect(!In(*first, u"FaceFXAnimSetRef"), "afterwards the face rests");
            // A file that nobody needs any more
            ScriptObject& holder = Make(u"SHGame.LocalizationResourceReferencer");
            ResizeArray(ElementOf(machine, holder, u"mPackages"), List(holder, u"mPackages"), 2);
            reinterpret_cast<std::u16string*>(List(holder, u"mPackages").data)[0] = u"loc_BUS", reinterpret_cast<std::u16string*>(List(holder, u"mPackages").data)[1] = u"loc_none";
            Whole(file, u"mRefCount") = 2, GiveUpTexts(machine, state, holder);
            const bool still = state.texts.size() == 2;
            GiveUpTexts(machine, state, holder);
            Expect(still && state.texts.size() == 1, "a file of lines is let go");
        }

        void Pictures()
        {
            const auto on = [&](PlayerPicture which) { return Yes(*InList(machine, *pictures, u"PlayerPostProcesses", List(*pictures, u"PlayerPostProcesses"), int32_t(which)).Get<ScriptObject*>(u"PlayerPostProcess"), u"Active"); };
            const auto strength = [&](PlayerPicture which) { return InList(machine, *pictures, u"PlayerPostProcesses", List(*pictures, u"PlayerPostProcesses"), int32_t(which)).Get<float>(u"Value"); };
            const auto show = [&](ScriptObject* action) { machine.Tell(*murphy, u"HandlePostProcessActions", action); };
            Whole(*murphy, u"Health") = 25, show(nullptr);
            Expect(strength(PlayerPicture::Bleeding) == 0.75f && !on(PlayerPicture::Hit), "how much the player bleeds");
            show(&Blow(0, foe));
            const bool none = !on(PlayerPicture::Hit);
            show(&Blow(25, foe));
            const bool half = on(PlayerPicture::Hit) && strength(PlayerPicture::Hit) == 0.5f;
            show(&Blow(99, foe));
            Expect(none && half && strength(PlayerPicture::Hit) == 1, "a blow");
            show(&Action(u"StartStun"));
            Expect(on(PlayerPicture::Screamer), "a scream");
            ScriptObject &trail = Make(u"SHGame.ActionPoint2_Trajectory"), &enters = Use(u"TrajectoryEnter", &trail);
            show(&enters);
            const bool plain = !on(PlayerPicture::Balance);
            Yes(enters, u"m_ShouldBalance") = true, Inside(machine, trail, u"m_Effects").Get<uint8_t>(u"m_PostProcess") = 1, show(&enters);
            Expect(plain && on(PlayerPicture::Balance), "balancing");
            show(&Action(u"TrajectoryLeave")), show(&Use(u"TrajectoryEnter", nullptr));
            ScriptObject& tentacle = Action(u"JPTentacleHit");
            Byte(tentacle, u"State") = 1, show(&tentacle);
            Expect(on(PlayerPicture::Tentacle) && Course(tentacle) == kSucceeded, "a tentacle");
            Whole(*murphy, u"Health") = 0, show(nullptr);
            Expect(on(PlayerPicture::Death), "death");

            const auto look = [&](ScriptObject* action) { machine.Tell(*murphy, u"HandleMaterialRelatedActions", action); };
            ScriptObject &chase = Action(u"SpecialEffect"), &wrestles = Action(u"StartCloseCombat");
            Of<ScriptName>(chase, u"m_ID") = Name(u"ShadeClose"), Real(chase, u"m_FloatValue1") = 0.5f, look(nullptr), look(&chase);
            const bool chased = Yes(*murphy, u"ChaseState") && Real(*murphy, u"ChaseDistanceRatio") == 0.5f;
            Yes(chase, u"m_BoolValue1") = true, look(&chase), look(&chase);
            Expect(chased && !Yes(*murphy, u"ChaseState") && Yes(*murphy, u"bKilledByShadeMass"), "chased by the void");
            In(wrestles, u"m_Enemy") = &Make(u"SHGame.SHPawnShadeMassBase");
            Expect(Refused([&] { look(&wrestles); }, "wrestling with a shadow"), "what is not written");
        }
    };
}

int main()
{
    more_tasks.push_back({ "SHModalDialog", "Clean", "", false, false }); // of the screen after the death, whose film there is not
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Courses, &Test::Hurting, &Test::Breaking, &Test::Dying, &Test::States, &Test::Points, &Test::Small, &Test::Next, &Test::Kinds, &Test::Hearing, &Test::Speaking, &Test::Pictures })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
