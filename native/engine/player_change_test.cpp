// A level script has the player play somebody else, and what goes with a new body: what the player sees when it is hurt or dies, what the camera
// looks at, what the hands and the books on them leave behind, and the list of what is saved. On small packages made here (no game data); the
// comparison with the original is in native/parity/script_test.cpp.

#include "player_change.h"

#include "diary.h"
#include "level_steps.h"
#include "player_camera.h"
#include "player_pictures.h"
#include "saved_games.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "test_words.h"
#include "weather.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("Plane", "real: X Y Z W"), words.Structure("Matrix", "Plane: XPlane YPlane ZPlane WPlane"), words.Structure("BoxSphereBounds", "Vector: Origin BoxExtent real: SphereRadius");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer Class ObjectArchetype name: Name", root);
        const int32_t actor = With(m, build, words, "Actor", root,
            "Vector: Location DrawScale3D PrePivot Rotator: Rotation real: DrawScale one: Owner WorldInfo PlayerReplicationInfo things: Components AllComponents flag: bDeleteMe bPendingDelete bStatic bTickIsDisabled",
            { { "BecomeViewTarget", "one: By", "", false }, { "EndViewTarget", "one: By", "", false } });
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds RealTimeSeconds byte: NetMode"), cls("GameInfo", actor, "one: DefaultPawnClass");
        cls("PlayerReplicationInfo", actor, ""), cls("Pawn", actor, "one: Controller Mesh whole: Health HealthMax");
        cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: Player PlayerCamera ViewTarget RealViewTarget");
        words.Structure("Sight", "Vector: Location Rotator: Rotation real: FOV"), words.Structure("SightCache", "real: TimeStamp Sight: POV"), words.Structure("SeenActor", "one: Target Controller Sight: POV real: AspectRatio one: PRI");
        words.Structure("Passage", "real: BlendTime byte: BlendFunction real: BlendExp flag: bLockOutgoing");
        With(m, build, words, "Camera", actor, "one: PCOwner real: DefaultFOV DefaultAspectRatio BlendTimeToGo SightCache: CameraCache LastFrameCameraCache SeenActor: ViewTarget PendingViewTarget Passage: BlendParams",
            { { "SetViewTarget", "one: What Passage: How", "" }, { "CheckViewTarget", "SeenActor: Seen", "" } });
        cls("GameEngine", root, "things: GamePlayers"), cls("LocalPlayer", root, "one: Actor ViewportClient");
        cls("PostProcessChain", root, "things: Effects"), cls("UberPostProcessEffect", root, "");
        cls("MaterialEffect", root, "one: Material name: BlendParameterName"), cls("RenderEffectToTexture", root, "flag: bFirstPass");
        words.Structure("Number", "name: ParameterName real: ParameterValue"), cls("MaterialInstanceConstant", cls("MaterialInstance", root, ""), "list-Number: ScalarParameterValues");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc");
        words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        cls("SequenceOp", root, "one: ParentSequence list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler bLatentExecution bAutoActivateOutputLinks name: HandlerName whole: PlayerIndex");
        return m.Finish();
    }

    std::vector<uint8_t> Ours()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        t.Class("OurEngineViewportClient", t.anything, words("one: PostProcessManager"));
        words.Structure("DesiredPPStateInfo", "one: ProcessChain real: BlendTime whole: Priority flag: EffectsDuplicationRequested Persistent");
        words.Structure("MaterialInstanceInfo", "one: Effect Instance name: ParameterName real: BlendStartTime BlendDuration byte: BlendState wholes: ChainIndexes");
        t.Class("OurPostProcessManager", t.anything, words("list-DesiredPPStateInfo: DesiredState list-MaterialInstanceInfo: MaterialInstances flag: bPostProcessChanged bEngineShuttingDown one: KismetPostProcessChain byte: PprType"));
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), op = m.Import("Engine", "SequenceOp");
        Types t{ m, build, anything };
        Words words{ t, {} };
        words.Usual();
        const auto cls = [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent, words(members)); };
        cls("SHGameInfo", m.Import("Engine", "GameInfo"), "one: SHSpecialEffects HUD BookCase texts: CurrentPawnClasses text: m_DefaultPawnClassPackage");
        words.Structure("Layout", "whole: CurrentType PendingType"), cls("SHHudWorker", anything, "Layout: LayoutType flag: bIsDirty");
        const int32_t person = cls("SHPlayerPawn", cls("SHPawn", m.Import("Engine", "Pawn"), "one: m_InventoryManager m_InventoryController"), "");
        cls("Murphy", person, ""), cls("Officer", person, "");
        cls("SHPlayerController", m.Import("Engine", "PlayerController"), "flag: bOnlyChangingPawn Rotator: bFormerPawnRotation Vector: bFormerPawnLocation");
        With(m, build, words, "SeqAct_ChangePawn", op,
            "one: m_AffectedPawn m_NewPawnClass m_Lastpawn m_LastController m_InventoryManagerSaveData m_InventoryControllerSaveData m_PawnClassToChangeTo flag: m_TransferInventory m_AllowRestorePreviousPawn m_AllowHealthTransfer whole: m_Health byte: m_State",
            { { "CallPlayerRespawn", "one: Player", "", false } });
        words.Structure("Four", "LinearColor: Data"), cls("SHSpecialEffects", anything, "list-Four: GlobalParameterValues real: Dissolve_StartValue Dissolve_EndValue Dissolve_Time");
        cls("SeqAct_DissolveMaterials", op, "real: DissolveOut_StartValue DissolveOut_EndValue DissolveOut_Time DissolveIn_StartValue DissolveIn_EndValue DissolveIn_Time Vector: MaterialBlendOrigin real: MaterialBlendRadius");

        words.Structure("PictureEntry", "one: PlayerPostProcess real: Value");
        With(m, build, words, "SHPlayerPostProcess", anything, "list-PictureEntry: PlayerPostProcesses",
            { { "Init", "", "" }, { "Tick", "real: DeltaTime", "" }, { "HandlePostProcessHit", "real: Strength", "" }, { "HandlePostProcessScreamer", "", "" }, { "HandlePostProcessBleedOut", "real: Strength", "" }, { "HandlePostProcessDeath", "real: Health", "" },
              { "SetBalancingPositionParameter", "real: To", "" }, { "StartPostProcessBalancing", "", "" }, { "EndPostProcessBalancing", "", "" }, { "HandlePostProcessJPTentacleHit", "flag: Hit", "" }, { "ResetPlayerPostProcesses", "", "" } });
        const int32_t picture = cls("PlayerPostProcessBase", anything, "one: Chain byte: Usage flag: Active real: StartTime Duration BlendDuration");
        for (const auto& [name, own] : { std::pair{ "AddUber", "" }, { "Death", "" }, { "Hit", "one: MaterialInstance1 real: BloodTexStrengthFactor HitEffectStrength" }, { "Screamer", "one: MaterialInstance1 real: ScreamerBloodTexStrengthFactor" },
                                         { "BleedOut", "one: MaterialInstance1 real: BleedOutEffectIntensity" }, { "Flashlight", "one: MaterialInstance1 real: FlashlightPostProcessStrength" }, { "Balancing", "one: MaterialInstance1 real: PulseIncreaseCoeff" }, { "JPTentacleHit", "one: Material" } })
        {
            static std::deque<std::string> names;
            cls(names.emplace_back(std::string("PlayerPostProcess") + name).c_str(), picture, own);
        }

        words.Structure("Entry", "one: Registrator Container"), words.Structure("Needs", "one: Obj things: Targets");
        const std::string two = "one: Obj Other";
        With(m, build, words, "SHGameSaveRegistrator", anything, "list-Entry: RegistredEntries list-Needs: RegistredDependencies RegistredDependenciesData",
            { { "GetInstance", "", "one: ReturnValue" }, { "Register", two, "" }, { "Unregister", two, "" }, { "RegisterDependencySaveOrder", two, "" }, { "UnregisterDependencySaveOrder", two, "" }, { "RegisterDependencyData", two, "" }, { "UnregisterDependencyData", two, "" } });

        cls("BookCase", anything, "things: Books"), cls("Book", anything, "one: Scenery"), words.Structure("Channels", "flag: bInitialized Static Dynamic");
        std::vector<Member> looks = words("one: Screen Components flag: bInitialized bUseDynamicLightEnvironment");
        looks[1].count = 3, t.Class("GuiScenery", anything, looks);
        cls("WetLensCameraComponent", anything, "one: Owner flag: bAttached bNeedsReattach bNeedsUpdateTransform HiddenGame byte: TickGroup Channels: LightingChannels whole: Scene"); // a component that has nothing to do when it comes and goes
        return m.Finish();
    }

    struct Test
    {
        ScriptProgram& program;
        ObjectWorld world{ program };
        ScriptMachine machine{ program, world };
        EngineState state;
        ScriptObject *info = nullptr, *game = nullptr, *player = nullptr, *screen = nullptr;
        int made = 0;

        auto make(const std::u16string& cls) -> ScriptObject&
        {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(cls.find(u'.') == cls.npos ? u"SHGame." + cls : cls), u"Things.thing" + std::u16string(number.begin(), number.end()));
            Field<ScriptName>(machine, o, u"Name") = { world.Names().Index(u"thing"), uint32_t(made) };
            if (cls.find(u"SeqAct") != cls.npos)
                Field<int32_t>(machine, o, u"PlayerIndex") = -1;
            return o;
        }
        auto in(ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); }
        auto yes(ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); }
        auto real(ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); }
        auto whole(ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); }
        auto byte(ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); }
        auto count(ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(machine, o, n).count; }
        auto at(ScriptObject& o, const char16_t* n, int32_t i) { return InList(machine, o, n, Field<ScriptArray>(machine, o, n), i); }
        auto class_of(const char16_t* path) -> ScriptObject*
        {
            const DefinitionId id = program.Find(path);
            return world.Refer(id.package, id.object);
        }
        void put(ScriptObject& o, const char16_t* n, ScriptObject* what)
        {
            ScriptArray& all = Field<ScriptArray>(machine, o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = what;
        }
        void links(ScriptObject& op, const std::vector<const char16_t*>& outputs, int32_t inputs, int32_t set_off)
        {
            ScriptArray &from = Field<ScriptArray>(machine, op, u"InputLinks"), &all = Field<ScriptArray>(machine, op, u"OutputLinks");
            ResizeArray(ElementOf(machine, op, u"InputLinks"), from, inputs), ResizeArray(ElementOf(machine, op, u"OutputLinks"), all, int32_t(outputs.size()));
            at(op, u"InputLinks", set_off).Get<bool>(u"bHasImpulse") = true;
            for (size_t i = 0; i < outputs.size(); i++)
                at(op, u"OutputLinks", int32_t(i)).Get<std::u16string>(u"LinkDesc") = outputs[i];
        }
        int fired(ScriptObject& op) // which outputs are set off, as bits; and none is any more
        {
            int which = 0;
            for (int32_t i = 0; i < count(op, u"OutputLinks"); i++)
                if (bool& one = at(op, u"OutputLinks", i).Get<bool>(u"bHasImpulse"); one)
                    which |= 1 << i, one = false;
            return which;
        }
        template <typename... T> ScriptObject* call(ScriptObject& o, const char16_t* name, T... values)
        {
            alignas(16) std::byte block[256]{}, answer[32]{};
            const ScriptFunction& f = *machine.FindFunction(o, machine.NameFrom(name));
            size_t i = 0;
            (new (block + f.parameters[i++]->offset) T(values), ...);
            machine.Call(o, f, block, answer);
            return *reinterpret_cast<ScriptObject**>(answer);
        }
        template <typename Problem, typename What> bool fails(const What& what)
        {
            try
            {
                what();
            }
            catch (const Problem&)
            {
                return true;
            }
            return false;
        }
        ScriptObject& chain(std::initializer_list<ScriptObject*> effects)
        {
            ScriptObject& one = make(u"Engine.PostProcessChain");
            for (ScriptObject* const effect : effects)
                put(one, u"Effects", effect);
            return one;
        }

        // ---- A picture with a material of its own ----
        void Materials()
        {
            float& now = real(*info, u"RealTimeSeconds");
            now = 10;
            ScriptObject &effect = make(u"Engine.MaterialEffect"), &material = make(u"Engine.MaterialInstanceConstant");
            in(effect, u"Material") = &material, Field<ScriptName>(machine, effect, u"BlendParameterName") = machine.NameFrom(u"Strength");
            ScriptObject &first = chain({ &effect, nullptr }), &second = chain({ &effect }), &plain = chain({ &make(u"Engine.RenderEffectToTexture") });
            ShowPicture(machine, state, *screen, &plain, 0, false, false, 0);
            Expect(count(*screen, u"MaterialInstances") == 0, "a picture without a material");
            Expect(ShowPicture(machine, state, *screen, &first, 4, false, false, 0) == 1 && count(first, u"Effects") == 1 && count(*screen, u"MaterialInstances") == 1, "one with");
            const auto entry = [&] { return at(*screen, u"MaterialInstances", 0); };
            const auto by = [&](int32_t i) { return reinterpret_cast<int32_t*>(entry().Get<ScriptArray>(u"ChainIndexes").data)[i]; };
            const auto users = [&] { return entry().Get<ScriptArray>(u"ChainIndexes").count; };
            Expect(entry().Get<ScriptObject*>(u"Instance") == &material && entry().Get<float>(u"BlendStartTime") == 10 && entry().Get<float>(u"BlendDuration") == 4 && entry().Get<uint8_t>(u"BlendState") == 1 && users() == 1 && by(0) == 1 &&
                       entry().Get<ScriptName>(u"ParameterName") == machine.NameFrom(u"Strength"),
                "comes in the time that its picture has");
            ShowPicture(machine, state, *screen, &second, 9, false, false, 0);
            Expect(count(*screen, u"MaterialInstances") == 1 && users() == 2 && by(1) == 2 && entry().Get<float>(u"BlendDuration") == 4, "another picture can use it too");
            EndPicture(machine, state, *screen, &second);
            Expect(users() == 2 && entry().Get<uint8_t>(u"BlendState") == 1, "as in the original, that one's end is not noticed");
            entry().Get<ScriptArray>(u"ChainIndexes").count = 1;
            EndPicture(machine, state, *screen, &plain);
            Expect(users() == 1 && by(0) == 0, "the places of the pictures move up");
            now = 11, EndPicture(machine, state, *screen, &first);
            Expect(users() == 0 && entry().Get<uint8_t>(u"BlendState") == 2 && Near(entry().Get<float>(u"BlendStartTime"), 8), "it goes from as far as it has come");
            now = 12, ShowPicture(machine, state, *screen, &first, 4, false, false, 0);
            Expect(users() == 1 && by(0) == 0 && entry().Get<uint8_t>(u"BlendState") == 1 && Near(entry().Get<float>(u"BlendStartTime"), 12), "and can come again");
            EndPicture(machine, state, *screen, &first), now = 0, ShowPicture(machine, state, *screen, &first, 4, false, false, 0);
            Expect(entry().Get<float>(u"BlendStartTime") == -4, "before the first moment nothing has passed"), EndPicture(machine, state, *screen, &first);
        }

        // ---- What the player sees ----
        void Pictures()
        {
            ScriptObject& all = make(u"SHPlayerPostProcess");
            float& now = real(*info, u"TimeSeconds");
            now = 5;
            Expect(fails<ScriptError>([&] { call(all, u"HandlePostProcessBleedOut", 1.0f); }), "there are no pictures before the beginning");
            in(*player, u"ViewportClient") = nullptr;
            Expect(fails<ScriptError>([&] { call(all, u"Init"); }), "nor without a screen");
            in(*player, u"ViewportClient") = client;
            Expect(fails<ScriptError>([&] { call(all, u"Init"); }), "nor without what the lamp shines on"), Field<ScriptArray>(machine, all, u"PlayerPostProcesses").count = 0;
            ScriptObject& blood = make(u"Engine.MaterialInstanceConstant");
            in(*machine.DefaultObject(class_of(u"SHGame.PlayerPostProcessFlashlight")), u"MaterialInstance1") = &blood;
            call(all, u"Init");
            const auto one = [&](PlayerPicture which) -> ScriptObject& { return *at(all, u"PlayerPostProcesses", int32_t(which)).Get<ScriptObject*>(u"PlayerPostProcess"); };
            const auto value = [&](PlayerPicture which) { return at(all, u"PlayerPostProcesses", int32_t(which)).Get<float>(u"Value"); };
            const auto on = [&](PlayerPicture which) { return yes(one(which), u"Active"); };
            Expect(count(all, u"PlayerPostProcesses") == 8 && !on(PlayerPicture::Hit) && !on(PlayerPicture::Always), "eight pictures, none of which is there yet");
            const auto shown = [&](PlayerPicture which) {
                for (int32_t i = 0; i < count(*screen, u"DesiredState"); i++)
                    if (at(*screen, u"DesiredState", i).Get<ScriptObject*>(u"ProcessChain") == in(one(which), u"Chain"))
                        return true;
                return false;
            };
            const auto number = [&](ScriptObject& material, const char16_t* name) {
                for (int32_t i = 0; i < count(material, u"ScalarParameterValues"); i++)
                    if (const Members n = at(material, u"ScalarParameterValues", i); n.Get<ScriptName>(u"ParameterName") == machine.NameFrom(name))
                        return n.Get<float>(u"ParameterValue");
                return -1.0f;
            };
            ScriptObject &blur = make(u"Engine.MaterialInstanceConstant"), &smear = make(u"Engine.MaterialEffect"), &texture = make(u"Engine.RenderEffectToTexture"), &before = make(u"Engine.RenderEffectToTexture");
            in(smear, u"Material") = &blur, yes(texture, u"bFirstPass") = yes(before, u"bFirstPass") = true;
            for (const PlayerPicture which : { PlayerPicture::Hit, PlayerPicture::Screamer, PlayerPicture::Bleeding, PlayerPicture::Lamp, PlayerPicture::Balance })
                in(one(which), u"MaterialInstance1") = &blood;
            for (const PlayerPicture which : { PlayerPicture::Hit, PlayerPicture::Screamer, PlayerPicture::Tentacle })
                byte(one(which), u"Usage") = 1, real(one(which), u"Duration") = 2;
            Expect(fails<ScriptError>([&] { call(all, u"HandlePostProcessHit", 0.5f); }), "a picture without its parts");
            yes(one(PlayerPicture::Hit), u"Active") = false;
            in(one(PlayerPicture::Hit), u"Chain") = &chain({ &smear, &texture }), in(one(PlayerPicture::Screamer), u"Chain") = &chain({ &before }), in(one(PlayerPicture::Tentacle), u"Chain") = &chain({ &smear });
            in(one(PlayerPicture::Balance), u"Chain") = &chain({}), in(one(PlayerPicture::Death), u"Chain") = &chain({});
            real(one(PlayerPicture::Hit), u"HitEffectStrength") = real(one(PlayerPicture::Hit), u"BloodTexStrengthFactor") = real(one(PlayerPicture::Screamer), u"ScreamerBloodTexStrengthFactor") = 1;
            real(one(PlayerPicture::Bleeding), u"BleedOutEffectIntensity") = real(one(PlayerPicture::Balance), u"PulseIncreaseCoeff") = 1;

            call(all, u"HandlePostProcessHit", 3.0f);
            Expect(on(PlayerPicture::Hit) && shown(PlayerPicture::Hit) && value(PlayerPicture::Hit) == 1 && !yes(texture, u"bFirstPass") && real(one(PlayerPicture::Hit), u"StartTime") == 5, "a blow is seen");
            now = 6, call(all, u"Tick", 1.0f);
            Expect(Near(number(blood, u"BloodTexStrength"), 0.5f), "and fades");
            call(all, u"HandlePostProcessScreamer");
            Expect(!on(PlayerPicture::Hit) && !shown(PlayerPicture::Hit) && on(PlayerPicture::Screamer) && !yes(before, u"bFirstPass"), "a scream takes its place");
            now = 8, call(all, u"Tick", 1.0f);
            Expect(!on(PlayerPicture::Screamer) && !shown(PlayerPicture::Screamer) && Near(number(blood, u"BloodTexStrength"), 0), "it ends by itself");
            call(all, u"HandlePostProcessJPTentacleHit", false);
            Expect(!on(PlayerPicture::Tentacle), "no arm, no picture");
            call(all, u"HandlePostProcessJPTentacleHit", true);
            Expect(shown(PlayerPicture::Tentacle) && in(one(PlayerPicture::Tentacle), u"Material") == &blur, "an arm from the ground blurs the view");
            now = 8.5f, call(all, u"Tick", 1.0f);
            Expect(Near(number(blur, u"BlendBlurParameter"), 0.9375f), "for a moment");

            call(all, u"StartPostProcessBalancing"), call(all, u"SetBalancingPositionParameter", 0.75f), call(all, u"Tick", 1.0f);
            Expect(shown(PlayerPicture::Balance) && on(PlayerPicture::Tentacle) && Near(number(blood, u"codePulseIntensity"), 0.75f), "balancing goes with others");
            now = 9, call(all, u"EndPostProcessBalancing");
            Expect(!shown(PlayerPicture::Balance) && real(one(PlayerPicture::Balance), u"StartTime") == 9, "until it is over");

            call(all, u"HandlePostProcessDeath", 0.0f);
            Expect(shown(PlayerPicture::Death), "death has a picture"), call(all, u"HandlePostProcessDeath", 1.0f);
            Expect(!shown(PlayerPicture::Death), "as long as there is no health");
            byte(one(PlayerPicture::Death), u"Usage") = 2, call(all, u"HandlePostProcessDeath", 0.0f), call(all, u"HandlePostProcessDeath", 1.0f);
            Expect(on(PlayerPicture::Death), "unless it is one that stays"), byte(one(PlayerPicture::Death), u"Usage") = 0;

            call(all, u"HandlePostProcessBleedOut", 0.866f), yes(one(PlayerPicture::Bleeding), u"Active") = yes(one(PlayerPicture::Lamp), u"Active") = true;
            machine.Call(all, *machine.FindFunction(all, machine.NameFrom(u"ResetPlayerPostProcesses")), nullptr, nullptr);
            bool any = false;
            for (int32_t i = 0; i < 8; i++)
                any |= on(PlayerPicture(i));
            Expect(!any && number(blood, u"codeFlashlightIntensity") == 0 && number(blood, u"codeBleedOutStrength") == 0, "a new beginning takes all away");
        }

        // ---- What the camera looks at ----
        void Views()
        {
            ScriptObject &camera = make(u"Engine.Camera"), &mind = make(u"SHPlayerController"), &body = make(u"Murphy"), &other = make(u"Officer"), &thing = make(u"Engine.Actor"), &sheet = make(u"Engine.PlayerReplicationInfo");
            const Members seen = Inside(machine, camera, u"ViewTarget"), next = Inside(machine, camera, u"PendingViewTarget");
            const auto look = [&](ScriptObject* what, float seconds = 0) { SetView(machine, state, camera, what, { seconds, 3, 1.5f }, true); };
            Expect(fails<ScriptError>([&] { look(&thing); }), "a camera of nobody");
            in(camera, u"PCOwner") = &mind, real(camera, u"DefaultFOV") = 80, real(camera, u"DefaultAspectRatio") = 1.5f;
            in(mind, u"Player") = &make(u"Engine.LocalPlayer"), in(mind, u"Pawn") = &body;
            look(nullptr);
            Expect(seen.Get<ScriptObject*>(u"Target") == &mind && in(mind, u"ViewTarget") == &mind, "without anything to look at it looks at the player");
            look(&body);
            Expect(seen.Get<ScriptObject*>(u"Target") == &body && in(mind, u"ViewTarget") == &body && seen.Get<float>(u"AspectRatio") == 1.5f && seen.Inside(u"POV").Get<float>(u"FOV") == 80, "at once");
            real(camera, u"BlendTimeToGo") = 0, Inside(machine, camera, u"LastFrameCameraCache").Inside(u"POV").Get<float>(u"FOV") = 33;
            look(&other, 2);
            const Members how = Inside(machine, camera, u"BlendParams");
            Expect(seen.Get<ScriptObject*>(u"Target") == &body && next.Get<ScriptObject*>(u"Target") == &other && real(camera, u"BlendTimeToGo") == 2 && how.Get<uint8_t>(u"BlendFunction") == 3 && how.Get<float>(u"BlendExp") == 1.5f &&
                       how.Get<bool>(u"bLockOutgoing") && seen.Inside(u"POV").Get<float>(u"FOV") == 33,
                "or little by little");
            real(camera, u"BlendTimeToGo") = 1, look(&other, 2);
            Expect(real(camera, u"BlendTimeToGo") == 1, "it is on its way already"), look(&body, 2);
            Expect(!next.Get<ScriptObject*>(u"Target"), "and may stay after all");
            in(other, u"PlayerReplicationInfo") = &sheet, look(&other);
            Expect(in(mind, u"RealViewTarget") == &sheet, "whose person it is");
            yes(other, u"bDeleteMe") = true, look(&other);
            Expect(seen.Get<ScriptObject*>(u"Target") == &body, "who is gone cannot be looked at");
            yes(other, u"bDeleteMe") = false, look(&other);
            ScriptObject &owner = make(u"Engine.Controller"), &fresh = make(u"Officer");
            in(sheet, u"Owner") = &owner, in(owner, u"Pawn") = &fresh, in(other, u"PlayerReplicationInfo") = nullptr, seen.Get<ScriptObject*>(u"PRI") = &sheet;
            look(nullptr);
            Expect(seen.Get<ScriptObject*>(u"Target") == &mind, "back to the player");
            yes(body, u"bPendingDelete") = true, seen.Get<ScriptObject*>(u"Target") = &thing, yes(thing, u"bDeleteMe") = true, look(&thing);
            Expect(seen.Get<ScriptObject*>(u"Target") == &mind, "or to them if their person goes too");
            in(mind, u"Player") = nullptr;
            Expect(fails<NotWritten>([&] { look(&other); }), "players at other machines are not written");
        }

        // ---- What is saved ----
        void Saves()
        {
            ScriptObject &saves = make(u"SHGameSaveRegistrator"), &who = make(u"Engine.Actor"), &on = make(u"Engine.Actor"), &more = make(u"Engine.Actor");
            ScriptObject* const kind = class_of(u"SHGame.Book");
            state.saves = &saves;
            Expect(call(saves, u"GetInstance") == &saves, "there is one list");
            const auto told = [&](const char16_t* what, ScriptObject* a, ScriptObject* b) { call(saves, what, a, b); };
            state.playing = false, told(u"Register", &who, kind);
            Expect(count(saves, u"RegistredEntries") == 0, "only a game has it");
            state.playing = true, told(u"Register", &who, kind), told(u"Register", &who, kind), told(u"Register", &on, kind);
            Expect(count(saves, u"RegistredEntries") == 2, "each thing is there once"), told(u"Unregister", &who, kind), told(u"Unregister", &who, kind);
            Expect(count(saves, u"RegistredEntries") == 1 && at(saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Registrator") == &on, "until it goes");
            for (const char16_t* what : { u"RegisterDependencySaveOrder", u"RegisterDependencyData" })
                told(what, &who, &on), told(what, &who, &on), told(what, &who, &more);
            Expect(count(saves, u"RegistredDependencies") == 1 && at(saves, u"RegistredDependencies", 0).Get<ScriptArray>(u"Targets").count == 2 && count(saves, u"RegistredDependenciesData") == 1, "what needs what");
            told(u"UnregisterDependencySaveOrder", &on, &on), told(u"UnregisterDependencySaveOrder", &who, &on);
            Expect(at(saves, u"RegistredDependencies", 0).Get<ScriptArray>(u"Targets").count == 1, "no longer");
            told(u"UnregisterDependencyData", &who, &on), told(u"UnregisterDependencyData", &who, &more);
            Expect(count(saves, u"RegistredDependencies") == 0 && count(saves, u"RegistredDependenciesData") == 1, "as in the original, the last need takes the thing out of the list of the order, whichever list it was in");
            told(u"RegisterDependencyData", &who, &on);
            Expect(fails<ScriptError>([&] { told(u"UnregisterDependencyData", &who, &on); }), "which it must be in");
        }

        // ---- The books in the hands of the one before ----
        ScriptObject& Shelf(ScriptObject*& looks, ScriptObject*& mesh)
        {
            ScriptObject &shelf = make(u"BookCase"), &book = make(u"Book");
            looks = in(book, u"Scenery") = &make(u"GuiScenery"), mesh = &make(u"WetLensCameraComponent");
            put(shelf, u"Books", &book), put(shelf, u"Books", nullptr);
            return shelf;
        }
        void Books()
        {
            ScriptObject &mind = make(u"SHPlayerController"), &body = make(u"Murphy"), *looks, *mesh;
            in(*player, u"Actor") = in(*info, u"ControllerList") = &mind, in(mind, u"Pawn") = &body;
            ScriptObject& shelf = Shelf(looks, mesh);
            machine.ClearWarnings();
            PrepareBooks(machine, state, shelf);
            Expect(!yes(*looks, u"bInitialized") && machine.Warnings().size() == 1, "a book without meshes stays as it is");
            in(*looks, u"Components") = mesh;
            const Members light = Inside(machine, *mesh, u"LightingChannels");
            light.Get<bool>(u"bInitialized") = light.Get<bool>(u"Static") = light.Get<bool>(u"Dynamic") = true;
            PrepareBooks(machine, state, shelf);
            Expect(yes(*looks, u"bInitialized") && count(body, u"Components") == 1 && in(*mesh, u"Owner") == &body && yes(*mesh, u"HiddenGame") && light.Get<bool>(u"bInitialized") && !light.Get<bool>(u"Static") && !light.Get<bool>(u"Dynamic"),
                "a book is held by the player, out of sight and without the level's light");
            yes(*mesh, u"HiddenGame") = false, PutBooksAway(machine, state, shelf);
            Expect(!yes(*looks, u"bInitialized") && count(body, u"Components") == 0 && yes(*mesh, u"HiddenGame"), "and put away");
            in(mind, u"Pawn") = nullptr, PrepareBooks(machine, state, shelf);
            Expect(!yes(*looks, u"bInitialized"), "nobody holds it");
            in(mind, u"Pawn") = &body, yes(*looks, u"bUseDynamicLightEnvironment") = true;
            Expect(fails<NotWritten>([&] { PrepareBooks(machine, state, shelf); }), "one with a light of its own is not written");
        }

        // ---- Dissolving ----
        void Dissolves()
        {
            ScriptObject &op = make(u"SeqAct_DissolveMaterials"), &effects = make(u"SHSpecialEffects");
            const auto run = [&](int32_t which) {
                links(op, {}, 3, which);
                for (int32_t i = 0; i < 3; i++)
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == which;
                return ActivateDissolveStep(machine, state, op, 0x82C71EA0);
            };
            real(op, u"DissolveOut_EndValue") = 1, real(op, u"DissolveOut_Time") = 4, real(op, u"DissolveIn_StartValue") = 1, real(op, u"DissolveIn_Time") = 2;
            Field<Vector>(machine, op, u"MaterialBlendOrigin") = { 1, 2, 3 }, real(op, u"MaterialBlendRadius") = 50;
            in(*game, u"SHSpecialEffects") = nullptr;
            Expect(!ActivateDissolveStep(machine, state, op, 1) && run(0), "without effects nothing dissolves");
            in(*game, u"SHSpecialEffects") = &effects;
            Expect(fails<ScriptError>([&] { run(0); }), "nor without the numbers of all materials");
            ResizeArray(ElementOf(machine, effects, u"GlobalParameterValues"), Field<ScriptArray>(machine, effects, u"GlobalParameterValues"), 2);
            const auto four = [&](int32_t which) { return at(effects, u"GlobalParameterValues", which).Get<std::array<float, 4>>(u"Data").data(); };
            four(0)[3] = 0.25f, run(0);
            Expect(real(effects, u"Dissolve_EndValue") == 1 && real(effects, u"Dissolve_Time") == 3 && four(0)[3] == 0.25f && four(1)[1] == 2 && four(1)[3] == 50, "from as far as things have dissolved, in the time that is left");
            four(0)[3] = 0.5f, run(1);
            Expect(real(effects, u"Dissolve_StartValue") == 1 && real(effects, u"Dissolve_Time") == 1, "and back"), four(0)[3] = 3, run(1);
            Expect(four(0)[3] == 1 && real(effects, u"Dissolve_Time") == 6, "never from beyond the beginning"), four(0)[3] = 3, run(0);
            Expect(four(0)[3] == 1 && real(effects, u"Dissolve_Time") == 0, "nor the end"), real(effects, u"Dissolve_Time") = 9, run(2);
            Expect(real(effects, u"Dissolve_Time") == 9, "other inputs do nothing");
        }

        // ---- The step itself ----
        void Changes()
        {
            constexpr uint32_t kStarts = 0x82C00CC0, kGoesOn = 0x82C00C30, kEnds = 0x82C00D80;
            ScriptObject &op = make(u"SeqAct_ChangePawn"), &mind = make(u"SHPlayerController"), &body = make(u"Murphy"), &hud = make(u"SHHudWorker"), *looks, *mesh;
            ScriptObject &murphy = *class_of(u"SHGame.Murphy"), &officer = *class_of(u"SHGame.Officer"), &shelf = Shelf(looks, mesh);
            links(op, { u"Finish", u"Failed", u"New Pawn", u"Previous Pawn" }, 1, 0);
            constexpr int kFinish = 1, kFailed = 2, kNew = 4, kBefore = 8;
            const auto starts = [&] { return ActivateChangeStep(machine, state, op, kStarts), fired(op); };
            const auto ends = [&] { return DeactivateChangeStep(machine, op, kEnds), fired(op); };
            Expect(!ActivateChangeStep(machine, state, op, 1) && !UpdateChangeStep(machine, state, op, 1) && !DeactivateChangeStep(machine, op, 1), "other steps are not this one");
            Expect(starts() == 0 && byte(op, u"m_State") == 1 && *UpdateChangeStep(machine, state, op, kGoesOn) && ends() == kFailed, "nobody to become");
            in(op, u"m_NewPawnClass") = &officer;
            Expect(starts() == 0 && ends() == kFailed, "nobody to change");
            in(op, u"m_AffectedPawn") = &mind, in(mind, u"Pawn") = &body, in(body, u"Controller") = &mind;
            whole(body, u"Health") = 70, Field<Vector>(machine, body, u"Location") = { 1, 2, 3 }, Field<Rotator>(machine, body, u"Rotation") = { 4, 5, 6 };
            yes(op, u"m_AllowRestorePreviousPawn") = yes(op, u"m_AllowHealthTransfer") = true, Field<std::u16string>(machine, *game, u"m_DefaultPawnClassPackage") = u"People";
            in(*game, u"HUD") = &hud, in(*game, u"BookCase") = &shelf, in(*looks, u"Components") = mesh, yes(*looks, u"bInitialized") = true, in(*player, u"Actor") = in(*info, u"ControllerList") = &mind;
            Inside(machine, hud, u"LayoutType").Get<int32_t>(u"CurrentType") = 2;
            Expect(starts() == kNew && byte(op, u"m_State") == 2 && in(op, u"m_PawnClassToChangeTo") == &officer && in(*game, u"DefaultPawnClass") == &officer, "somebody else");
            const auto text = [&](int32_t i) { return reinterpret_cast<std::u16string*>(Field<ScriptArray>(machine, *game, u"CurrentPawnClasses").data)[i]; };
            Expect(count(*game, u"CurrentPawnClasses") == 3 && text(0) == u"SHGame.Murphy" && text(1) == u"SHGame.Officer" && text(2) == u"People", "the game remembers who it was");
            Expect(yes(mind, u"bOnlyChangingPawn") && Field<Vector>(machine, mind, u"bFormerPawnLocation").y == 2 && Field<Rotator>(machine, mind, u"bFormerPawnRotation").yaw == 5 && whole(op, u"m_Health") == 70 && !yes(*looks, u"bInitialized"),
                "where they were, how they were; and the books are put away");
            Expect(!*UpdateChangeStep(machine, state, op, kGoesOn), "it takes until the new one is there");
            std::vector<int32_t> shows;
            state.show_notices = [&](ScriptObject& o, float) { shows.push_back(Inside(machine, o, u"LayoutType").Get<int32_t>(u"PendingType")); };
            yes(mind, u"bOnlyChangingPawn") = false;
            Expect(*UpdateChangeStep(machine, state, op, kGoesOn) && shows == std::vector<int32_t>{ 3 } && Inside(machine, hud, u"LayoutType").Get<int32_t>(u"PendingType") == 2 && yes(hud, u"bIsDirty") && yes(*looks, u"bInitialized") &&
                       !in(op, u"m_Lastpawn") && byte(op, u"m_State") == 0,
                "then the screen shows all once, and the books are back");
            yes(op, u"bAutoActivateOutputLinks") = false;
            Expect(ends() == kFinish && !in(op, u"m_PawnClassToChangeTo"), "over"), yes(op, u"bAutoActivateOutputLinks") = true;
            Expect(ends() == 15, "a step of the usual kind sets off all its outputs"), yes(op, u"bAutoActivateOutputLinks") = false;

            in(op, u"m_NewPawnClass") = &murphy, yes(op, u"m_AllowRestorePreviousPawn") = false;
            Expect(starts() == kNew && byte(op, u"m_State") == 0 && ends() == kFinish, "who is that already need not change");
            yes(op, u"m_AllowRestorePreviousPawn") = true;
            reinterpret_cast<std::u16string*>(Field<ScriptArray>(machine, *game, u"CurrentPawnClasses").data)[0] = u"SHGame.Officer";
            Expect(starts() == kBefore && in(op, u"m_PawnClassToChangeTo") == &officer, "but back to who they were");
            yes(mind, u"bOnlyChangingPawn") = false, UpdateChangeStep(machine, state, op, kGoesOn), ends();
            ResizeArray(ElementOf(machine, *game, u"CurrentPawnClasses"), Field<ScriptArray>(machine, *game, u"CurrentPawnClasses"), 0); // with its texts
            Expect(starts() == 0 && ends() == kFailed, "if they were anybody");
        }

        ScriptObject* client = nullptr;
        void Run()
        {
            RegisterPlayerPictures(machine, state), RegisterSavedGames(machine, state);
            info = &make(u"Engine.WorldInfo"), game = &make(u"SHGameInfo"), player = &make(u"Engine.LocalPlayer"), screen = &make(u"OurEngine.OurPostProcessManager"), client = &make(u"OurEngine.OurEngineViewportClient");
            state.levels.emplace_back().actors = { info }, state.world = info, state.playing = true, in(*info, u"Game") = game;
            state.engine = &make(u"Engine.GameEngine"), state.transient = &make(u"Engine.Object"), put(*state.engine, u"GamePlayers", player);
            in(*player, u"ViewportClient") = client, in(*client, u"PostProcessManager") = screen;
            Materials(), Pictures(), Views(), Saves(), Books(), Dissolves(), Changes();
        }
    };
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::string error;
    ScriptProgram program;
    try
    {
        for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurEngine", Ours() }, std::pair{ u"SHGame", Game() } })
        {
            auto package = Package::Parse(bytes, error);
            if (!package || !program.Add(name, std::move(*package), error))
            {
                std::printf("FAIL: %s\n", error.c_str());
                return 1;
            }
        }
        Test test(program);
        test.Run();
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
