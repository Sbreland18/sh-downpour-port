// A world that begins, the game in it, and a player who comes into it, made here (no game data). The comparison with the original is
// native/parity/world_begins_parity.inl.

#include "things_people.h"

#include "doors.h"
#include "fragments.h"
#include "game_begins.h"
#include "level_steps.h"
#include "sequences.h"
#include "settings_files.h"
#include "world_loading.h"
#include "animation_trees.h"

#include <array>

namespace
{
    struct Beginnings : Things
    {
        explicit Beginnings(ScriptProgram& given) : Things(given)
        {
            machine.Register(u"Engine.GameInfo.KindOfGame", [this](NativeCall& c) { asked = c.Get<std::u16string>(0) + u"|" + c.Get<std::u16string>(1) + u"|" + c.Get<std::u16string>(2), c.Return(kind_of_game); });
            machine.Register(u"Engine.GameInfo.Inits", [this](NativeCall& c) { said.push_back(u"Init " + c.Get<std::u16string>(0)); });
            machine.Register(u"Engine.GameInfo.LetsIn", [this](NativeCall& c) {
                said.push_back(u"Login " + c.Get<std::u16string>(0) + u"|" + c.Get<std::u16string>(1)), number = c.Get<std::array<int32_t, 2>>(2), c.Return(newcomer);
            });
            machine.Register(u"Engine.GameInfo.IsIn", [this](NativeCall& c) { said.push_back(c.Get<ScriptObject*>(0) == newcomer ? u"PostLogin" : u"somebody else"); });
            machine.Register(u"Engine.PlayerController.Hears", [this](NativeCall&) { said.push_back(u"Input"); });
            machine.Register(u"Engine.PlayerController.Sees", [this](NativeCall&) { said.push_back(u"Camera"); });
            machine.Register(u"Engine.PlayerController.IsPlayed", [this](NativeCall&) { said.push_back(u"Received"); });
            machine.Register(u"Engine.LocalPlayer.NameOfPlayer", [this](NativeCall& c) { c.Return(nickname); });
            machine.Register(u"Engine.LocalPlayer.NumberOfPlayer", [](NativeCall& c) { c.Return(std::array<int32_t, 2>{ 5, 6 }); });
            machine.Register(u"SHGame.SHPlayerController.SetPause2", [this](NativeCall& c) { said.push_back(c.Get<bool>(0) ? u"Pause" : u"Go on"); });
            machine.Register(u"SHGame.SHPlayerController.IsReady", [this](NativeCall& c) { said.push_back(c.Get<bool>(0) ? u"Ready" : u"Not ready"); });
        }

        std::vector<std::u16string> said;
        std::u16string asked, nickname;
        std::array<int32_t, 2> number{};
        ScriptObject *kind_of_game = nullptr, *newcomer = nullptr;
        std::unique_ptr<Holder> kept;
        ScriptObject *local = nullptr, *player = nullptr, *game = nullptr, *effects = nullptr;
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto nth(ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject* { return i < list(o, n).count ? slot_of(o, n, i) : nullptr; }
        template <class T> T ask(ScriptObject& who, const char16_t* what)
        {
            T answer{};
            std::byte block[8]{};
            machine.Call(who, *machine.FindFunction(who, name(what)), block, reinterpret_cast<std::byte*>(&answer));
            return answer;
        }
        auto now() { return std::exchange(said, {}); }
        auto is(ScriptObject* o, const char16_t* cls) { return o && program.IsA(o->type->id, program.Find(cls)); }
        auto town() -> Person&
        {
            of_kind = u"SHGame.SHPawn";
            kept = std::make_unique<Holder>(holder());
            Person& p = world_of(*kept);
            ScriptObject& engine = *(p.state.engine = &make(u"Engine.GameEngine"));
            p.state.world = p.info, p.state.transient = &make(u"Engine.Object"), in(engine, u"GameViewport") = &make(u"Engine.GameViewportClient");
            local = &make(u"Engine.LocalPlayer"), player = in(*local, u"Actor") = &make(u"SHGame.SHPlayerController"), game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo");
            put(engine, u"GamePlayers", local), in(*player, u"Player") = local, in(*player, u"WorldInfo") = in(*game, u"WorldInfo") = p.info, in(*p.info, u"ControllerList") = player;
            effects = in(*game, u"SHSpecialEffects") = &make(u"SHGame.SHSpecialEffectsManager");
            p.state.levels[0].actors.push_back(game), p.state.levels[0].actors.push_back(player), p.state.levels[0].actors.push_back(p.person);
            return p;
        }

        // Whom the player is to be
        void Whom()
        {
            Person& p = town();
            SettingsFiles files;
            SettingsSection& maps = files.Make(SettingsFiles::FileFor(u"Game"), u"DefaultPawnPerMap");
            maps.Add(u"Map", u"(Name=\"Town\",PawnClass=\"SHGame.SHPlayerPawn\",PawnPackage=\"People\")"), maps.Add(u"Map", u"(Name=chapter=Two, PawnClass=SHGame.SHPawnMinerBase)"), maps.Add(u"Map", u"(Name=Nowhere,PawnClass=SHGame.SHPickup)");
            world.UseSettings(&files);
            text(*game, u"m_DefaultPawnClassName") = u"SHGame.SHPawn", real(*game, u"LogCurrFramePeriod") = 4;
            const auto whom = [&](const char16_t* address) {
                p.state.address = ReadAddress(nullptr, address), BeforeGame(machine, p.state, *game);
                return in(*game, u"DefaultPawnClass");
            };
            const size_t warnings = machine.Warnings().size();
            Expect(whom(u"town") == kind(u"SHGame.SHPlayerPawn") && whom(u"UEDPIETown") == kind(u"SHGame.SHPlayerPawn"), "somebody for a map");
            Expect(whom(u"SHSuper?chapter=two") == kind(u"SHGame.SHPawnMinerBase") && whom(u"Two") == kind(u"SHGame.SHPawnMinerBase") && whom(u"SHSuper") == kind(u"SHGame.SHPawn"), "or for a chapter");
            Expect(whom(u"Elsewhere") == kind(u"SHGame.SHPawn") && machine.Warnings().size() == warnings + 6, "or the usual one"); // each time the common mind is missing
            Expect(!whom(u"Nowhere") && machine.Warnings().size() == warnings + 8, "a thing is nobody"), world.UseSettings(nullptr);
            Expect(whom(u"Town") == kind(u"SHGame.SHPawn") && real(*game, u"LogCurrFrameTime") == 4, "without settings it is the usual one");

            // Who keeps lists
            EngineState& s = p.state;
            Expect(s.foot_steps && is(s.foot_steps, u"SHGame.SHPawnFootStepsManager") && named(*s.foot_steps, u"Tag") == name(u"SHPawnFootStepsManager") && s.levels[0].actors.back() == s.foot_steps, "there is somebody for the traces of feet, who is called as their kind");
            Expect(is(s.pickups, u"SHGame.SHPickupsManager") && real(*s.pickups, u"m_TimeToSupplyCheck") == 8 && real(*s.pickups, u"m_TimeToGroundCheck") == -1 && is(s.blows, u"SHGame.MeleeAttackCache") && is(s.impacts, u"SHGame.SHPhysEffectsManager") && is(s.noises, u"SHGame.SHSoundAnimNotifyManager"), "and for other things");
            Expect(is(s.entities, u"SHGame.ActorLists") && yes(*s.entities, u"m_SkipStaticActors") && real(*s.entities, u"m_TimeBetweenUpdates") == 20 && (Inside(machine, *s.entities, u"ObjectFlags").Get<uint32_t>(u"B") & 0x4000), "who stay");
            ScriptObject *const before = s.entities, *const steps = s.foot_steps;
            whom(u"Town"), Expect(s.entities == before && s.foot_steps == steps, "each of them once");
            BeginMeetings(machine, s);
            Expect(is(s.touched, u"SHGame.SHInteractionEffectManager") && yes(*s.touched, u"m_Initialized"), "things that touch each other are watched");
            yes(*s.touched, u"m_Initialized") = false, BeginMeetings(machine, s), Expect(!yes(*s.touched, u"m_Initialized"), "once"), s.touched = nullptr;
            MakeActor(machine, s, kind(u"SHGame.SHPostAsyncTicker"), nullptr, {}, {}, {}, nullptr, false, nullptr);
            Expect(s.touched, "also when somebody for it comes later");

            text(*game, u"m_SHAIConfigurationClassName") = u"SHGameAI.SHAIManager", whom(u"Town");
            Expect(!in(*game, u"m_AIManager") && !s.thoughts, "the common mind needs settings");
        }

        // The effects of a whole picture
        void Effects()
        {
            Person& p = town();
            real(*effects, u"DefaultWindStrength") = 0.5f, more(*effects, u"GlobalParameterValues");
            RegisterGameBegins(machine, p.state);
            put(*effects, u"UVLightActors", p.person), machine.Tell(*effects, u"Init");
            ScriptObject *const wind = in(*effects, u"SceneWindEffect"), *const screen = in(*effects, u"ScreenRainEffect");
            Expect(is(wind, u"SHGame.SHFxSceneWind") && Inside(machine, *wind, u"CurrentState").Get<float>(u"WindStrength") == 0.5f && Inside(machine, *screen, u"SpriteGrid").Inside(u"Grid").Get<int32_t>(u"Size") == 8 && yes(*in(*effects, u"WaterCameraEffect"), u"bEnabled"), "wind, rain and water have their effects");
            Expect(list(*effects, u"GlobalParameterValues").count == 4 && !nth(*effects, u"UVLightActors", 0) && in(*effects, u"Listener"), "nothing is known of the level");
            machine.Tell(*effects, u"Init");
            Expect(in(*effects, u"SceneWindEffect") == wind, "they stay");
            yes(*wind, u"bEffectEnabled") = true;
            Expect(fails([&] { machine.Tell(*effects, u"Init"); }, "while there is wind"), "wind is not written"), yes(*wind, u"bEffectEnabled") = false;

            std::vector<ScriptObject*>& actors = p.state.levels[0].actors;
            ScriptObject &lamp = make(u"SHGame.SHUVLightActor"), &roof = make(u"SHGame.SHRainOcclusionActor"), &wet = make(u"SHGame.SHMaterialModifyingVolume");
            for (ScriptObject* one : { &lamp, &roof, &wet, &lamp, &roof })
                in(*one, u"WorldInfo") = p.info, actors.push_back(one);
            actors.push_back(nullptr);
            BeginGame(machine, p.state, *game);
            Expect(list(*effects, u"UVLightActors").count == 1 && nth(*effects, u"UVLightActors", 0) == &lamp && nth(*effects, u"SHMaterialModifyingVolumes", 0) == &wet && list(*effects, u"SHRainOcclusionActors").count == 1 && yes(roof, u"bHidden"), "what has to do with them is found, each once; roofs are hidden without rain");
            const Around_ around = surroundings(p);
            p.state.presence = &make(u"Engine.Object"), BeginGame(machine, p.state, *game);
            Expect(list(*around.saves, u"RegistredEntries").count == 1 && at(*around.saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Container") == kind(u"SHGame.RichPresenceManagerSaveData"), "where the player is belongs into saved games");
            ScriptObject& other = make(u"Engine.GameInfo");
            BeforeGame(machine, p.state, other), BeginGame(machine, p.state, other);
            Expect(list(*around.saves, u"RegistredEntries").count == 1, "another game has none of this");

            // Other parts of the game that begin
            Expect(!ask<ScriptObject*>(*effects, u"GetOurPostProcessManager"), "nobody looks at pictures");
            ScriptObject &view = *(in(*local, u"ViewportClient") = &make(u"OurEngine.OurEngineViewportClient")), &pictures = *(in(view, u"PostProcessManager") = &make(u"OurEngine.OurPostProcessManager"));
            in(pictures, u"LocalPlayer") = local, more(pictures, u"DesiredState"), put(pictures, u"MaterialInstances", &lamp), put(*local, u"PlayerPostProcessChains", &lamp), in(*local, u"PlayerPostProcess") = &lamp, byte(pictures, u"PprType") = 2;
            Expect(ask<ScriptObject*>(*effects, u"GetOurPostProcessManager") == &pictures && !ask<bool>(pictures, u"ResetManager") && list(pictures, u"DesiredState").count + list(pictures, u"MaterialInstances").count + list(*local, u"PlayerPostProcessChains").count == 0 && !in(*local, u"PlayerPostProcess") && yes(pictures, u"bPostProcessChanged") && byte(pictures, u"PprType") == 0, "pictures are forgotten");
            ScriptObject &bag = make(u"SHGame.SHInventoryUI"), &hud = make(u"SHGame.SHHudWorker"), &map = make(u"SHGame.SHMapWorker");
            machine.Tell(bag, u"Initialize"), machine.Tell(hud, u"Initialize"), count(map, u"FisrtTransientMapIndex") = -1, machine.Tell(map, u"Initialize");
            Expect(list(*game, u"CleanRequesters").count == 1 && yes(hud, u"bIsDirty") && yes(hud, u"bPendingVisibility") && count(map, u"FisrtTransientMapIndex") == 0, "the bag, the lines on the picture and the maps begin");
            put(map, u"CollectedMaps", &lamp), machine.Tell(map, u"Initialize"), count(map, u"FisrtTransientMapIndex") = -1;
            Expect(fails([&] { machine.Tell(map, u"Initialize"); }, "maps that the player has"), "with maps they are not written");
        }

        // Where people can be hit
        void Places()
        {
            Person& p = town();
            RegisterGameBegins(machine, p.state);
            text(*game, u"m_PawnHitZonesDataResourcePath") = u"Zones", more(*game, u"m_PawnHitZonesData");
            machine.Tell(*game, u"BuildUpPawnHitZonesData");
            Expect(list(*game, u"m_PawnHitZonesData").count == 1, "without places it stays as it is");
            ScriptObject& all = *world.Create(program.Find(u"OurGameFramework.PawnHitZoneDefinitions"), u"CharacterHitZoneDefinitions.Zones");
            for (const char16_t* skin : { u"Man", u"Dog" })
                more(all, u"HitZones").Get<ScriptName>(u"SkeletalMeshResource") = name(skin);
            const Members man = at(all, u"HitZones", 0);
            ScriptArray& places = man.Get<ScriptArray>(u"Coordinates");
            InsertInArray(man.ElementOf(u"Coordinates"), places, 0, 1), man.InList(u"Coordinates", 0).Get<float>(u"Y") = 3, man.InList(u"Coordinates", 0).Get<float>(u"V") = 0.25f;
            machine.Tell(*game, u"BuildUpPawnHitZonesData");
            const Members own = at(*game, u"m_PawnHitZonesData", 0).InList(u"Coordinates", 0);
            Expect(list(*game, u"m_PawnHitZonesData").count == 2 && at(*game, u"m_PawnHitZonesData", 1).Get<ScriptName>(u"SkeletalMeshResource") == name(u"Dog") && own.Get<float>(u"Y") == -3 && own.Get<float>(u"V") == 0.75f && man.InList(u"Coordinates", 0).Get<float>(u"Y") == 3, "they are the other way up in the game");
        }

        // The game may be played
        void Ready()
        {
            Person& p = town();
            const auto state_of = surroundings(p);
            (void)state_of, RegisterGameBegins(machine, p.state);
            const auto hears = [&](ScriptObject* who, const char16_t* function) {
                ScriptArray& all = list(*game, u"GameIsReadyToGoDelegates");
                InsertInArray(ElementOf(machine, *game, u"GameIsReadyToGoDelegates"), all, all.count, 1);
                reinterpret_cast<ScriptDelegate*>(all.data)[all.count - 1] = { who, name(function) };
            };
            ScriptObject& gone = make(u"SHGame.SHPlayerController");
            yes(gone, u"bDeleteMe") = true;
            hears(player, u"HearsReady"), hears(player, u""), hears(nullptr, u"HearsReady"), hears(&gone, u"HearsReady"), hears(player, u"Nothing");
            int films = 0;
            p.state.loading_films.game_is_ready = [&] { films++; };
            const auto ready = [&](bool is) { machine.Tell(*game, u"SetGameIsReadyToGo", is); };
            ready(false), Expect(now().empty(), "nothing changes");
            ready(true), Expect(now() == std::vector<std::u16string>{ u"Ready" } && films == 1 && yes(*game, u"bGameIsReadyToGo"), "who wants to know hears that the game may be played");
            ready(false), Expect(now() == std::vector<std::u16string>{ u"Not ready" } && films == 1, "or not");
            in(*player, u"Pawn") = p.person, yes(*p.person, u"bCollideActors") = yes(*p.person, u"bBlockActors") = true, p.state.console_menu_open = true, p.state.events_wait = true;
            ready(true), Expect(now() == std::vector<std::u16string>{ u"Ready", u"Pause" } && yes(*p.person, u"bCollideActors") && yes(*p.person, u"bBlockActors") && p.state.events_wait, "it waits behind the console's own menu, and the player's person touches all anew");
            p.state.console_menu_open = false, ready(false), in(*p.state.engine, u"GameViewport") = nullptr, in(*local, u"Actor") = nullptr, now();
            ready(true), Expect(now() == std::vector<std::u16string>{ u"Ready" }, "nobody plays");
        }

        // Pieces of what shatters are kept in stock
        void Pieces()
        {
            Person& p = town();
            RegisterFragments(machine, p.state);
            std::vector<ScriptObject*> back;
            machine.Register(u"Engine.FractureManager.GetsBack", [&](NativeCall& c) { back.push_back(c.Get<ScriptObject*>(0)); });
            ScriptObject& stock = *(in(*p.info, u"MyFractureManager") = &make(u"Engine.FractureManager"));
            in(stock, u"Outer") = p.state.levels[0].object, in(stock, u"WorldInfo") = p.info, count(stock, u"FSMPartPoolSize") = 3, byte(*machine.DefaultObject(kind(u"Engine.FracturedStaticMeshPart")), u"Role") = 3;
            machine.Tell(stock, u"CreateFSMParts");
            ScriptObject* const second = nth(stock, u"PartPool", 1);
            Expect(second && count(*second, u"PartPoolIndex") == 1 && list(stock, u"FreeParts").count == 3 && yes(*second, u"bHasBeenRecycled") && yes(*second, u"bHidden") && in(*second, u"Owner") == &stock && back.empty(), "they lie where nobody comes");
            reinterpret_cast<ScriptObject**>(list(stock, u"PartPool").data)[0] = nullptr, list(stock, u"FreeParts").count = 0, machine.Tell(stock, u"CreateFSMParts");
            Expect(nth(stock, u"PartPool", 0) && nth(stock, u"PartPool", 1) == second && list(stock, u"FreeParts").count == 1, "one that is missing is made");
            machine.Tell(*second, u"RecyclePart", true), Expect(back.empty(), "one that lies there stays");
            yes(*second, u"bHasBeenRecycled") = yes(*second, u"bHidden") = false, yes(*second, u"bCollideActors") = true, byte(*second, u"Physics") = 2, in(*second, u"BaseFracturedMeshActor") = &stock;
            ScriptObject& shape = *(in(*second, u"FracturedStaticMeshComponent") = &make(u"Engine.FracturedStaticMeshComponent"));
            machine.Tell(*second, u"RecyclePart", true);
            Expect(back == std::vector<ScriptObject*>{ second } && yes(*second, u"bHidden") && yes(shape, u"HiddenGame") && !yes(*second, u"bCollideActors") && byte(*second, u"Physics") == 0 && !in(*second, u"BaseFracturedMeshActor"), "one that has fallen goes back");
            yes(*second, u"bHasBeenRecycled") = false, in(shape, u"StaticMesh") = &stock;
            machine.Tell(*second, u"RecyclePart", true), Expect(!in(shape, u"StaticMesh") && back.size() == 2, "and looks like nothing then");
        }

        // A world, its game, and who plays
        void Worlds()
        {
            Person& p = town();
            EngineState& s = p.state;
            RegisterWorldLoading(machine, s);
            ScriptObject &info = *p.info, &engine = *s.engine, &still = make(u"Engine.Actor"), &stands = make(u"Engine.StaticMeshActorBase");
            Expect((SetGame(machine, s, {}), in(info, u"Game") == game), "a map with a game keeps it");
            for (ScriptObject* one : { &still, &stands })
                in(*one, u"Outer") = s.levels[0].object, real(*one, u"DrawScale") = 1, vector(*one, u"DrawScale3D") = { 1, 1, 1 };
            yes(stands, u"bStatic") = true;
            Level level;
            level.object = s.levels[0].object, level.actors = { &info, nullptr, &still, &stands };
            yes(info, u"bBegunPlay") = false, in(info, u"Game") = in(info, u"PhysicsVolume") = nullptr, yes(info, u"bIsMenuLevel") = true, s.levels.resize(2), s.lines = s.brief_lines = nullptr;
            EnterWorld(machine, s, info, level);
            Expect(s.levels.size() == 1 && s.current == level.object && in(still, u"WorldInfo") == &info && !yes(info, u"bIsMenuLevel") && s.level_requests == 1, "a new world has one level");

            const MapAddress address = ReadAddress(nullptr, u"Town?a=1?b#Door");
            Expect(fails([&] { SetGame(machine, s, ReadAddress(nullptr, u"Town?Game=Some.Game")); }, "names"), "its address names no game");
            SettingsFiles files;
            SettingsSection& games = files.Make(SettingsFiles::FileFor(u"Game"), u"Engine.GameInfo");
            games.Add(u"DefaultGame", u"SHGame.SHGameInfo"), games.Add(u"DefaultServerGame", u"Nothing.There");
            for (const char16_t* cls : { u"SHGame.SHGameInfo", u"Engine.GameInfo", u"Engine.DefaultPhysicsVolume" })
                byte(*machine.DefaultObject(kind(cls)), u"Role") = 3;
            world.UseSettings(&files);
            SetGame(machine, s, ReadAddress(nullptr, u"Town?Listen"));
            Expect(is(in(info, u"Game"), u"Engine.GameInfo") && !is(in(info, u"Game"), u"SHGame.SHGameInfo") && asked.empty(), "for others there is a plain one");
            in(info, u"Game") = nullptr, kind_of_game = kind(u"SHGame.SHGameInfo"), SetGame(machine, s, address);
            Expect(is(in(info, u"Game"), u"SHGame.SHGameInfo") && asked == u"Town|?a=1?b|Door", "the settings name the game, which chooses its kind");
            in(info, u"Game") = nullptr, InsertInArray(ElementOf(machine, engine, u"PackagesToFullyLoad"), list(engine, u"PackagesToFullyLoad"), 0, 1);
            Expect(fails([&] { SetGame(machine, s, address); }, "with a game"), "it needs no packages"), ResizeArray(ElementOf(machine, engine, u"PackagesToFullyLoad"), list(engine, u"PackagesToFullyLoad"), 0);
            world.UseSettings(nullptr), now();

            s.levels[0].actors.resize(4), s.levels[0].with_tick.clear();
            ScriptObject& rules = *(in(info, u"Game") = &make(u"Engine.GameInfo"));
            in(rules, u"Outer") = level.object, s.levels[0].actors.push_back(&rules), real(info, u"TimeSeconds") = 9;
            BeginWorld(machine, s, address);
            Expect(yes(info, u"bBegunPlay") && !yes(info, u"bStartup") && !s.before_play && s.address == address && real(info, u"TimeSeconds") == 0 && text(info, u"EngineVersion") == u"7026" && text(info, u"ComputerName") == u"Xenon", "play begins, and time with it");
            Expect(now() == std::vector<std::u16string>{ u"Init ?a=1?b" } && yes(stands, u"bScriptInitialized"), "the game begins first, then everybody");
            ScriptObject* const everywhere = in(info, u"PhysicsVolume");
            Expect(is(everywhere, u"Engine.DefaultPhysicsVolume") && count(*everywhere, u"Priority") == -1000000 && yes(*everywhere, u"bNoDelete") && in(still, u"PhysicsVolume") == everywhere, "they are somewhere");
            Expect(s.lines && s.brief_lines && s.bodies, "lines and bodies have their place");
            Expect(s.levels[0].actors[2] == &stands && s.levels[0].first_dynamic == 3 && !s.levels[0].with_tick.empty(), "those that never move stand first");
            BeginWorld(machine, s, ReadAddress(nullptr, u"Other?load"));
            Expect(s.address == address && now().empty() && in(info, u"PhysicsVolume") == everywhere, "it begins once");
            in(rules, u"MyAutoTestManager") = &still;
            Expect(fails([&] { BeginWorld(machine, s, address); }, "tests itself"), "tests are not for players"), in(rules, u"MyAutoTestManager") = nullptr;
            s.levels[0].has_walls = true;
            Expect(fails([&] { BeginWorld(machine, s, address); }, "not read"), "walls without their file"), s.levels[0].has_walls = false;

            // Who plays
            nickname = u"Murphy", in(*player, u"Player") = local;
            Expect(!BringPlayer(machine, s, *local, address) && !in(*local, u"Actor") && now() == std::vector<std::u16string>{ u"Login Door|?a=1?b?Name=Murphy" } && number == std::array<int32_t, 2>{ 5, 6 }, "somebody may not come in");
            nickname = u"", newcomer = &make(u"SHGame.SHPlayerController"), in(*local, u"Actor") = player;
            Expect(BringPlayer(machine, s, *local, address) && in(*local, u"Actor") == newcomer && in(*newcomer, u"Player") == local && !in(*player, u"Player") && byte(*newcomer, u"Role") == 3 && byte(*newcomer, u"RemoteRole") == 1, "somebody who may gets a controller in place of the one before");
            Expect(now() == std::vector<std::u16string>{ u"Login Door|?a=1?b", u"Input", u"Camera", u"Received", u"PostLogin" }, "with keys and a camera");
            s.next_player = 7;
            Expect(ask<int32_t>(rules, u"GetNextPlayerID") == 7 && s.next_player == 8, "each has a number");
        }

        // The game of the map before is not needed any more
        void Goes()
        {
            Person& p = town();
            EngineState& s = p.state;
            in(*game, u"SHSpecialEffects") = nullptr, in(*game, u"m_PostUpdateTicker") = p.person, GameGoes(machine, s, *game);
            Expect(!in(*game, u"m_PostUpdateTicker"), "one for whom nobody keeps lists just goes"), in(*game, u"SHSpecialEffects") = effects;

            const Around_ around = surroundings(p);
            s.entities = nullptr, BeforeGame(machine, s, *game), RegisterGameBegins(machine, s), machine.Tell(*effects, u"Init");
            s.presence = &make(u"Engine.Object"), BeginGame(machine, s, *game);
            ScriptObject &lists = *s.entities, &steps = *s.foot_steps, &noises = *s.noises, &blows = *s.blows, &counts = *(in(*game, u"GameStats") = &make(u"SHGame.GameStats"));
            const auto stays = [&](ScriptObject& o) { return (Inside(machine, o, u"ObjectFlags").Get<uint32_t>(u"B") & 0x4000) != 0; };
            put(lists, u"m_Pawns", p.person), put(steps, u"m_Splashes", p.person), put(noises, u"m_Records", p.person), put(*in(*effects, u"ScreenRainEffect"), u"RainSprites", p.person);
            more(counts, u"Values"), in(*game, u"HUD") = &make(u"SHGame.SHHUD"), in(*game, u"m_PostAsyncTicker") = p.person;
            Expect(stays(lists) && stays(noises) && stays(blows) && list(*around.saves, u"RegistredEntries").count > 0, "until then all stay");
            GameGoes(machine, s, *game);
            Expect(!s.entities && !s.noises && !s.blows && !s.impacts && !s.pickups && !s.foot_steps && !stays(lists) && !stays(noises) && !stays(blows), "with the game go those who kept lists for it");
            Expect(list(lists, u"m_Pawns").count + list(steps, u"m_Splashes").count + list(noises, u"m_Records").count + list(*in(*effects, u"ScreenRainEffect"), u"RainSprites").count + list(counts, u"Values").count == 0, "and what they knew");
            Expect(!in(*game, u"HUD") && !in(*game, u"GameStats") && !in(*game, u"m_PostAsyncTicker") && list(*around.saves, u"RegistredEntries").count == 0, "saved games know nothing of it either");
        }

        // A door begins with its level: closed, ajar or open to one side, and locked or not
        void DoorsBegin()
        {
            struct Made
            {
                ScriptObject *door, *mesh, *squeak, *moves;
                std::vector<ScriptObject*> films;
            };
            Holder h = holder();
            Person& p = world_of(h);
            const Around_ around = surroundings(p);
            const auto door_of = [&](uint8_t wing, uint8_t lock) {
                Made d{ &thing(p, u"SHGame.Door", { 100, 0, 40 }, 5, 40), &make(u"Engine.SkeletalMeshComponent"), &make(u"SHGame.SfxDoorSqueakEffect"), &make(u"Engine.AnimNodeBlendList"), {} };
                ScriptObject &skin = *(in(*d.mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh")), &tree = *(in(*d.mesh, u"Animations") = &make(u"Engine.AnimTree"));
                in(*d.door, u"SkeletalMeshComponent") = d.mesh, in(*d.mesh, u"Owner") = d.door, real(*d.mesh, u"Scale") = 1, vector(*d.mesh, u"Scale3D") = { 1, 1, 1 };
                in(*d.door, u"SoundEffectDoorPeek") = d.squeak, byte(*d.squeak, u"CurrentState") = 3, real(*d.squeak, u"StopTimer") = 5;
                in(*d.door, u"SoundPeek") = &make(u"Engine.SoundCue"), in(*d.door, u"SoundPeekLoop") = &make(u"Engine.SoundCue"), in(*d.door, u"AudioComponentClose") = &make(u"Engine.Object");
                Skeleton& bones = p.state.skeletons[&skin];
                bones.bones = { name(u"root"), name(u"Door") }, bones.parents = { 0, 0 }, bones.rest = { { { 0, 0, 0, 1 }, {} }, { { 0, 0, 0, 1 }, {} } }, bones.details = { { { 0, 1 }, {}, false } };
                named(*d.moves, u"NodeName") = named(*d.door, u"NodeName") = name(u"DoorAnimNode"), named(*d.door, u"BoneName") = name(u"Door");
                in(tree, u"SkelComponent") = in(*d.moves, u"SkelComponent") = d.mesh, more(tree, u"Children").Get<ScriptObject*>(u"Anim") = d.moves;
                ResizeArray(ElementOf(machine, *d.moves, u"TargetWeight"), list(*d.moves, u"TargetWeight"), 14);
                for (int i = 0; i < 14; i++)
                {
                    ScriptObject &swing = make(u"Engine.AnimNodeSequence"), &film = make(u"Engine.AnimSequence");
                    real(film, u"SequenceLength") = float(2 + i), count(film, u"NumFrames") = 20, in(swing, u"SkelComponent") = d.mesh, more(*d.moves, u"Children").Get<ScriptObject*>(u"Anim") = &swing, d.films.push_back(&film);
                }
                StartTree(machine, p.state, *d.mesh, true);
                for (int i = 0; i < 14; i++)
                    in(*at(*d.moves, u"Children", i).Get<ScriptObject*>(u"Anim"), u"AnimSeq") = d.films[size_t(i)];
                byte(*d.door, u"DefaultWingState") = wing, byte(*d.door, u"DefaultLockState") = lock, byte(*d.door, u"WingState") = byte(*d.door, u"LockState") = 7, yes(*d.door, u"IsPeeking") = true;
                return d;
            };
            const auto exactly = [&](const ScriptObject* o, const char16_t* cls) { return o && o->type->id == program.Find(cls); };
            const auto shown = [&](const Made& d) { return count(*d.moves, u"ActiveChildIndex"); };
            const auto stands = [&](const Made& d) { return real(*at(*d.moves, u"Children", shown(d)).Get<ScriptObject*>(u"Anim"), u"CurrentTime"); };

            const Made d = door_of(2, 1);
            const auto note = [&](int32_t film, const char16_t* comment, float when, const char16_t* id = nullptr) {
                const Members one = more(*d.films[size_t(film)], u"Notifies");
                one.Get<ScriptName>(u"Comment") = name(comment), one.Get<float>(u"Time") = when;
                if (id)
                    named(*(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInteractionAnimNotify")), u"Id") = name(id);
            };
            note(0, u"latch", 0.25f), note(0, u"Nothing", 9), note(4, u"Slam", 1.5f, u"PLAYDOOROPEN"), note(13, u"PlayDoorClose", 2.5f);
            InitDoor(machine, p.state, *d.door);
            Expect(byte(*d.door, u"WingState") == 2 && byte(*d.door, u"LockState") == 1 && !yes(*d.door, u"IsPeeking") && shown(d) == 1 && stands(d) == 0, "a door that is closed begins");
            Expect(in(*d.squeak, u"HighSpeedSoundCue") == in(*d.door, u"SoundPeek") && in(*d.squeak, u"LowSpeedSoundCue") == in(*d.door, u"SoundPeekLoop") && in(*d.squeak, u"Owner") == d.door && byte(*d.squeak, u"CurrentState") == 1 && byte(*d.squeak, u"DesiredState") == 1 && real(*d.squeak, u"StopTimer") == 0 && exactly(in(*d.door, u"AudioComponentClose"), u"SHGame.SHAudioComponent"),
                "with what one hears of it");
            Expect(real(*d.door, u"TimeNotifyPlayDoorLatch") == 0.25f && real(*d.door, u"TimeNotifyPlayDoorOpen") == 1.5f && real(*d.door, u"TimeNotifyPlayDoorClose") == 2.5f && real(*d.door, u"TimeNotifyPlayDoorSlam") == 0, "and when");
            Expect(Near(vector(*d.door, u"DirCenter"), { 0, -1, 0 }) && Near(vector(*d.door, u"DirNormal"), { -1, 0, 0 }) && Near(vector(*d.door, u"DirOpenMin"), { -1, 0, 0 }) && Near(vector(*d.door, u"DirOpenMax"), { 1, 0, 0 }), "where its leaf goes");
            Expect(count(*d.door, u"DoorBoneIndex") == 1 && list(*d.door, u"BonesToFix").count == 1 && *reinterpret_cast<ScriptName*>(list(*d.door, u"BonesToFix").data) == name(u"Door") && byte(*d.door, u"CollisionType") == 2 && byte(*d.door, u"Physics") == 0, "and the bone that is its leaf");
            Expect(list(*around.lists, u"m_Interactions").count == 1 && list(*around.saves, u"RegistredEntries").count == 1 && at(*around.saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Container") == kind(u"SHGame.DoorSaveData"), "people can use it, and it belongs into saved games");

            for (const uint8_t side : { 0, 1 })
            {
                const Made open = door_of(side, 1);
                yes(*open.door, u"Autoclose") = side == 1, real(*open.door, u"AutocloseTimeout") = 4;
                InitDoor(machine, p.state, *open.door);
                Expect(byte(*open.door, u"WingState") == side && yes(*open.door, u"OpenToMin") == (side == 0) && yes(*open.door, u"UsedByPlayer") && shown(open) == 4 + side && stands(open) == float(6 + side) && real(*open.door, u"AutocloseTimer") == float(side * 4), "one that is open, to either side");
            }
            const Made both = door_of(1, 0), ajar = door_of(3, 2), locked = door_of(2, 0), odd = door_of(9, 9);
            byte(*both.door, u"LockState") = 0, byte(*ajar.door, u"LockState") = 1;
            for (const Made* one : { &both, &ajar, &locked, &odd })
                InitDoor(machine, p.state, *one->door);
            Expect(byte(*both.door, u"WingState") == 2 && byte(*both.door, u"LockState") == 0 && shown(both) == 5, "one that is locked already looks open, but counts as closed");
            Expect(byte(*ajar.door, u"WingState") == 3 && byte(*ajar.door, u"LockState") == 2, "one that is ajar");
            Expect(byte(*locked.door, u"LockState") == 0 && byte(*odd.door, u"WingState") == 7 && byte(*odd.door, u"LockState") == 7, "a locked one, and one that is nothing of that");
            in(*odd.door, u"SoundEffectDoorPeek") = nullptr;
            Expect(fails([&] { InitDoor(machine, p.state, *odd.door); }, "without a part"), "not without its parts");
        }
        void Run() { Whom(), Effects(), Places(), Ready(), Pieces(), Worlds(), Goes(), DoorsBegin(); }
    };
}

int main() { return RunTest<Beginnings>(); }
