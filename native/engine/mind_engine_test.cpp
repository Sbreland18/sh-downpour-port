// Functions of the engine that scripts call (engine.h): loops over actors, timers, owners, sizes, graphs, players, and who is signed in. With
// made-up classes and no game data. The comparison with the original is native/parity/script_test.cpp.

#include "mind_world.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;
    using Text = std::u16string;

    struct Test : BehavingWorld
    {
        std::vector<ScriptObject*> seen;
        std::vector<Text> told;
        ScriptObject* one = nullptr;

        Test()
        {
            RegisterEngineFunctions(machine, state);
            machine.Register(u"Engine.Object.Seen", [this](NativeCall& call) { seen.push_back(call.Get<ScriptObject*>(0)); });
            one = &Make(u"Engine.Actor"), In(*one, u"WorldInfo") = info;
        }

        void Cleared() // an object of a level that is no longer there
        {
            const Text kind = u"Engine.WorldInfo";
            const bool known = world.Find(kind);
            world.is_there = [&](const ScriptObject& o) { return PathOf(machine, &o) != kind; };
            Expect(known && !world.Find(kind) && world.Find(u"Engine.Actor"), "what was cleared away is not found by its name");
            world.is_there = {};
        }

        // A function with these values for its parameters, in their order; what it changes comes back in them
        template <typename R = bool, typename... P> R Do(ScriptObject& self, const char16_t* name, P&&... given)
        {
            const ScriptFunction* const f = machine.FindFunction(self, Name(name));
            if (!f)
                throw std::runtime_error("no function " + std::string(name, name + std::char_traits<char16_t>::length(name)));
            alignas(16) std::byte block[256]{};
            alignas(16) std::byte result[64]{};
            size_t i = 0;
            (std::memcpy(block + f->parameters[i++]->offset, &given, sizeof(given)), ...);
            machine.Call(self, *f, block, result);
            i = 0;
            [[maybe_unused]] const auto back = [&]<typename T>(T& to, const std::byte* from) {
                if constexpr (!std::is_const_v<T>)
                    std::memcpy(&to, from, sizeof(T));
            };
            (back(given, block + f->parameters[i++]->offset), ...);
            return *reinterpret_cast<const R*>(result);
        }
        Text Says(ScriptObject& self, const char16_t* name, const auto& given)
        {
            const ScriptFunction& f = *machine.FindFunction(self, Name(name));
            alignas(16) std::byte block[64]{};
            std::memcpy(block + f.parameters[0]->offset, &given, sizeof(given));
            Text text;
            machine.Call(self, f, block, reinterpret_cast<std::byte*>(&text));
            return text;
        }
        std::vector<ScriptObject*> Seen(ScriptObject& self, const char16_t* loop, const char16_t* kind, auto... more)
        {
            seen.clear();
            Do(self, loop, kind ? Class(kind) : static_cast<ScriptObject*>(nullptr), static_cast<ScriptObject*>(nullptr), more...);
            return seen;
        }
        using All = std::vector<ScriptObject*>;

        void Loops()
        {
            ScriptObject* const nobody = nullptr;
            ScriptObject &a = Make(u"Engine.Actor"), &b = Make(u"SHGame.SHPawn"), &gone = Make(u"SHGame.SHPawn");
            Yes(gone, u"bDeleteMe") = true, Yes(a, u"bStatic") = true;
            state.levels[0].first_dynamic = 1;
            state.levels.emplace_back(), state.levels[1].actors = { &Make(u"Engine.WorldInfo") };
            ScriptObject& far_away = Make(u"SHGame.SHPawn");
            state.levels[0].actors.pop_back(), state.levels[1].actors.push_back(&far_away), state.levels[1].actors.push_back(nullptr);
            state.levels.emplace_back().leaving = true, state.levels[2].actors = { nullptr, &b };
            Expect(Seen(*one, u"EachAllActors", u"SHGame.SHPawn", nobody) == All{ murphy, &b, &far_away }, "all of a kind, in all levels that stay");
            Expect(Seen(*one, u"FirstAllActors", u"SHGame.SHPawn", nobody) == All{ murphy }, "until somebody leaves");
            const All moving = Seen(*one, u"EachDynamicActors", nullptr, nobody);
            Expect(std::find(moving.begin(), moving.end(), &a) == moving.end() && std::find(moving.begin(), moving.end(), &b) != moving.end(), "those that can move");
            In(*info, u"PawnList") = murphy, In(*murphy, u"NextPawn") = &b, In(b, u"NextPawn") = &gone, Way(b, u"Location") = { 30, 40, 0 };
            const Vector here{};
            Expect(Seen(*info, u"EachAllPawns", u"SHGame.SHPawn", here, 0.0f) == All{ murphy, &b, &gone } && Seen(*info, u"EachAllPawns", u"SHGame.SHPlayerPawn", here, 0.0f) == All{ murphy }, "people");
            Way(gone, u"Location") = { 0, 0, 51 };
            Expect(Seen(*info, u"EachAllPawns", u"SHGame.SHPawn", here, 50.0f) == All{ murphy, &b }, "near by");
            ScriptObject &gun = Make(u"Engine.Inventory"), &axe = Make(u"Engine.Inventory"), &many = Make(u"Engine.InventoryManager");
            In(many, u"InventoryChain") = &gun, In(gun, u"Inventory") = &axe, In(axe, u"Inventory") = &gun;
            Expect(Seen(many, u"EachInventoryActors", u"Engine.Inventory").size() == 100 && Seen(many, u"EachInventoryActors", u"Engine.Pawn").empty(), "things, a hundred at most");
            Expect(Seen(*one, u"EachLocalPlayerControllers", u"Engine.PlayerController") == All{ player } && Seen(*one, u"EachLocalPlayerControllers", nullptr).empty(), "players here");
            Put(*one, u"Touching", { &a, nullptr, &gone, &b }), Put(*one, u"Attached", { &b });
            Expect(Seen(*one, u"EachTouchingActors", nullptr) == All{ &a, &b } && Seen(*one, u"EachBasedActors", u"Engine.Actor") == All{ &b }, "whom it touches, and who stands on it");
            ScriptObject &box = Make(u"Engine.CylinderComponent"), &light = Make(u"Engine.PointLightComponent");
            Put(*one, u"AllComponents", { &light, nullptr, &box });
            Expect(Seen(*one, u"EachAllOwnedComponents", u"Engine.PrimitiveComponent") == All{ &box } && Refused([&] { Seen(*one, u"EachAllOwnedComponents", nullptr); }, "of no class"), "its parts");
            state.levels.resize(1);
        }

        void Timers()
        {
            const ScriptName ring = Name(u"Ring"), wait = Name(u"Wait");
            ScriptObject* const nobody = nullptr;
            const auto active = [&](ScriptName which) { return Do(*one, u"IsTimerActive", which, nobody); };
            const auto rate = [&](ScriptName which) { return Do<float>(*one, u"GetTimerRate", which, nobody); };
            Do(*one, u"SetTimer", 2.0f, true, ring, nobody), Do(*one, u"SetTimer", 3.0f, false, wait, nobody), Do(*one, u"SetTimer", 5.0f, false, wait, murphy);
            Expect(Count(*one, u"Timers") == 3 && active(ring) && rate(ring) == 2 && rate(wait) == 3 && Do<float>(*one, u"GetTimerRate", wait, murphy) == 5 && rate(Name(u"Other")) == -1, "three timers");
            const Members first = InList(machine, *one, u"Timers", List(*one, u"Timers"), 0);
            first.Get<float>(u"Count") = 1, Do(*one, u"PauseTimer", true, ring, nobody);
            const bool paused = first.Get<bool>(u"bPaused") && Do<float>(*one, u"GetTimerCount", ring, nobody) == 1;
            Do(*one, u"SetTimer", 4.0f, false, ring, nobody);
            Expect(paused && !first.Get<bool>(u"bPaused") && !first.Get<bool>(u"bLoop") && first.Get<float>(u"Count") == 0 && rate(ring) == 4, "one that waits, and begins anew");
            Do(*one, u"SetTimer", 0.0f, false, ring, nobody);
            const bool off = !active(ring);
            Do(*one, u"ClearTimer", wait, nobody);
            const bool only = !active(wait) && Do(*one, u"IsTimerActive", wait, murphy);
            Do(*one, u"ClearAllTimers", murphy);
            Expect(off && only && !Do(*one, u"IsTimerActive", wait, murphy), "and ends");
            ScriptObject& fixed = Make(u"Engine.Actor");
            Yes(fixed, u"bStatic") = true, Do(fixed, u"SetTimer", 1.0f, false, ring, nobody);
            Expect(Count(fixed, u"Timers") == 0, "none for what never moves");
        }

        void Owners()
        {
            ScriptObject *const nobody = nullptr, &child = Make(u"Engine.Actor"), &toy = Make(u"Engine.Actor"), &part = Make(u"Engine.CylinderComponent");
            Do(child, u"SetOwner", one), Do(toy, u"SetOwner", &child);
            Expect(In(child, u"Owner") == one && At(*one, u"Children") == &child && Do(toy, u"IsOwnedBy", one) && !Do(*one, u"IsOwnedBy", &toy) && Yes(child, u"bNetDirty"), "an owner of an owner");
            Do(*one, u"SetOwner", &toy);
            Expect(!In(*one, u"Owner"), "not in a circle");
            Put(toy, u"AllComponents", { nullptr, &part }), Yes(part, u"bOwnerNoSee") = true, Do(child, u"SetOwner", murphy);
            const bool moved = Count(*one, u"Children") == 0 && In(child, u"Owner") == murphy;
            Do(child, u"SetOwner", nobody);
            Expect(moved && !In(child, u"Owner") && Count(*murphy, u"Children") == 0, "another one, and none");
            Put(toy, u"Children", { &child });
            Expect(Refused([&] { Do(child, u"SetOwner", one); }, "own each other"), "a circle that was there before");
            Put(toy, u"Children", {});
        }

        void Looks()
        {
            const auto touched = [&] { return std::exchange(Yes(*one, u"bNetDirty"), false); };
            touched(), Do(*one, u"SetHidden", true);
            const bool hidden = Yes(*one, u"bHidden") && touched();
            Do(*one, u"SetHidden", true);
            Expect(hidden && !touched(), "hidden, once");
            Do(*one, u"SetDrawScale", 2.0f);
            const bool larger = Real(*one, u"DrawScale") == 2 && touched();
            Do(*one, u"SetDrawScale", 2.0f), Do(*one, u"SetDrawScale3D", Vector{ 1, 2, 3 }), Do(*one, u"SetDrawScale3D", Vector{ 1, 2, 3 }), Do(*one, u"SetOnlyOwnerSee", true);
            Expect(larger && !touched() && Way(*one, u"DrawScale3D") == Vector{ 1, 2, 3 } && Yes(*one, u"bOnlyOwnerSee"), "larger, and only for its owner");
            ScriptObject &part = Make(u"Engine.CylinderComponent"), &light = Make(u"Engine.PointLightComponent");
            Do(part, u"SetTranslation", Vector{ 1, 2, 3 }), Do(part, u"SetTranslation", Vector{ 1, 2, 3 }), Do(part, u"SetRotation", Rotator{ 1, 2, 3 }), Do(part, u"SetScale", 3.0f), Do(light, u"SetEnabled", true);
            Do(part, u"SetHidden", true), Do(part, u"SetOwnerNoSee", true), Do(part, u"SetOnlyOwnerSee", true), Do(part, u"SetIgnoreOwnerHidden", true), Do(part, u"SetCullDistance", 9.0f), Do(part, u"SetDepthPriorityGroup", uint8_t(2)), Do(part, u"SetTickGroup", uint8_t(1));
            Expect(Way(part, u"Translation") == Vector{ 1, 2, 3 } && Of<Rotator>(part, u"Rotation").yaw == 2 && Real(part, u"Scale") == 3 && Yes(light, u"bEnabled"), "parts of it");
            Expect(Yes(part, u"HiddenGame") && Yes(part, u"bOwnerNoSee") && Yes(part, u"bOnlyOwnerSee") && Yes(part, u"bIgnoreOwnerHidden") && Real(part, u"CachedMaxDrawDistance") == 9 && Byte(part, u"DepthPriorityGroup") == 2 && Byte(part, u"TickGroup") == 1, "and who sees them");
            const ScriptName name = Name(u"Location");
            Yes(*one, u"bNoDelete") = false, Do(*one, u"SetForcedInitialReplicatedProperty", name), Yes(*one, u"bNoDelete") = true, Do(*one, u"SetForcedInitialReplicatedProperty", name), Byte(*info, u"NetMode") = 1;
            Expect(Refused([&] { Do(*one, u"SetForcedInitialReplicatedProperty", name); }, "other players"), "there are no other players");
            Byte(*info, u"NetMode") = 0;
        }

        void Pull() // of the earth
        {
            const auto of = [&](ScriptObject& o) { return Gravity(machine, state, o); };
            ScriptObject &volume = Make(u"Engine.PhysicsVolume"), &strange = Make(u"Engine.GravityVolume");
            Real(*info, u"DefaultGravityZ") = -500, Real(*info, u"WorldGravityZ") = 0, Real(strange, u"GravityZ") = -7;
            const bool usual = of(*info) == -500 && of(*info) == -500 && of(volume) == -500 && of(*one) == -500;
            Real(*info, u"WorldGravityZ") = 0, Real(*info, u"GlobalGravityZ") = -300, Real(*info, u"RBPhysicsGravityScaling") = 2, Byte(*one, u"Physics") = 10;
            Expect(usual && of(*one) == -600, "of the world");
            In(*one, u"PhysicsVolume") = &strange;
            const bool there = of(*one) == -14;
            Byte(*one, u"Physics") = 0;
            Expect(there && of(*one) == -7, "of a place");
            auto levels = std::exchange(state.levels, {});
            In(*one, u"PhysicsVolume") = nullptr;
            Expect(Refused([&] { of(*one); }, "without a world"), "or nowhere");
            state.levels = std::move(levels);
        }

        void Graphs()
        {
            ScriptObject &step = Make(u"Engine.SequenceAction"), &a = Make(u"Engine.SeqVar_Object"), &b = Make(u"Engine.SeqVar_Int"), &c = Make(u"Engine.SeqVar_Object");
            for (const auto& [name, all] : { std::pair(u"Target", std::vector{ &a, &b }), std::pair(u"Other", std::vector{ &b, static_cast<ScriptObject*>(nullptr), &c }) })
            {
                const Members link = More(step, u"VariableLinks");
                link.Get<Text>(u"LinkDesc") = name;
                ScriptArray& to = link.Get<ScriptArray>(u"LinkedVariables");
                InsertInArray(link.ElementOf(u"LinkedVariables"), to, 0, int32_t(all.size()));
                std::copy(all.begin(), all.end(), reinterpret_cast<ScriptObject**>(to.data));
            }
            const auto of = [&](const char16_t* kind, const Text& link) {
                seen.clear();
                const ScriptFunction& f = *machine.FindFunction(step, Name(u"EachLinkedVariables"));
                alignas(16) std::byte block[128]{};
                ScriptObject* const cls = kind ? Class(kind) : nullptr;
                std::memcpy(block + f.parameters[0]->offset, &cls, sizeof(cls));
                Text& text = *::new (block + f.parameters[2]->offset) Text(link);
                machine.Call(step, f, block, nullptr), text.~Text();
                return seen;
            };
            Expect(of(u"Engine.SeqVar_Object", {}) == All{ &a, &c } && of(u"Engine.SeqVar_Int", u"target") == All{ &b } && of(u"Engine.SeqVar_Object", u"OTHER") == All{ &c }, "values of a step");
            machine.ClearWarnings();
            Expect(of(nullptr, {}).empty() && machine.Warnings().size() == 1, "of no kind");
            More(step, u"OutputLinks"), More(step, u"OutputLinks").Get<bool>(u"bDisabled") = true;
            const auto open = [&](int32_t i) { return Do(step, u"ActivateOutputLink", i); };
            Expect(open(0) && !open(1) && !open(2) && !open(-1) && InList(machine, step, u"OutputLinks", List(step, u"OutputLinks"), 0).Get<bool>(u"bHasImpulse"), "what comes next");
        }

        void Players()
        {
            ScriptObject *const nobody = nullptr, &local = *At(*engine, u"GamePlayers"), &other = Make(u"SHGame.SHPlayerController"), &foe = Make(u"SHGame.SHAIController");
            In(*player, u"Player") = &local;
            Expect(Do(*player, u"IsLocalPlayerController") && !Do(other, u"IsLocalPlayerController"), "a player of this console");
            Expect(Do(*murphy, u"IsHumanControlled", nobody) && !Do(*murphy, u"IsHumanControlled", &foe) && !Do(Make(u"SHGame.SHPawn"), u"IsHumanControlled", nobody), "led by a player");
            Real(*info, u"TimeSeconds") = 20, Real(*murphy, u"LastRenderTime") = 19.5f;
            const bool seen = Do(*murphy, u"PlayerCanSeeMe");
            Real(*murphy, u"LastRenderTime") = 19;
            Expect(seen && !Do(*murphy, u"PlayerCanSeeMe"), "somebody who was drawn a moment ago");
            ScriptObject& hurts = Make(u"SHGame.SHDamageVolume");
            In(hurts, u"WorldInfo") = info;
            Do(hurts, u"EnableVolume");
            const bool on = Yes(hurts, u"m_Enabled") && Yes(hurts, u"bCollideActors");
            Do(hurts, u"DisableVolume");
            Expect(on && !Yes(hurts, u"m_Enabled") && !Yes(hurts, u"bCollideActors"), "a place that hurts, on and off");
            Do(*murphy, u"SetRemoteViewPitch", 0x1234);
            const bool pitch = Byte(*murphy, u"RemoteViewPitch") == 0x12;
            using Id = std::array<uint32_t, 2>;
            const Id mine{ 1, 2 }, yours{ 1, 3 };
            ScriptObject& about = Make(u"Engine.PlayerReplicationInfo");
            Of<Id>(about, u"UniqueId") = mine, In(*player, u"PlayerReplicationInfo") = &about, In(*info, u"ControllerList") = &foe, In(foe, u"NextController") = &other, In(other, u"NextController") = player;
            Expect(pitch && Do<ScriptObject*>(*player, u"GetPlayerControllerFromNetId", mine) == player && !Do<ScriptObject*>(*player, u"GetPlayerControllerFromNetId", yours), "by their number");
            const bool self = Do<ScriptObject*>(*player, u"GetViewTarget") == player;
            ScriptObject& camera = Make(u"SHGame.SHPlayerCamera");
            In(*player, u"PlayerCamera") = &camera, Inside(machine, camera, u"ViewTarget").Get<ScriptObject*>(u"Target") = murphy;
            Expect(self && Do<ScriptObject*>(*player, u"GetViewTarget") == murphy, "whom the camera shows");
            ScriptObject& level = Make(u"Engine.Object");
            state.levels[0].object = &level, In(*one, u"Outer") = &level;
            const bool here = Do(*one, u"IsInPersistentLevel", true);
            In(*one, u"Outer") = nullptr;
            const bool not_here = !Do(*one, u"IsInPersistentLevel", true);
            Put(*info, u"StreamingLevels", { &level });
            Expect(here && not_here && Refused([&] { Do(*one, u"IsInPersistentLevel", true); }, "first streamed") && !Do(*one, u"IsInPersistentLevel", false), "in the first level");
            Put(*info, u"StreamingLevels", {});
        }

        void Murphy()
        {
            ScriptObject &lighter = Make(u"SHGame.SHInventory_GadgetLighter"), &watch = Make(u"SHGame.SHInventory_Puzzle"), &key = Make(u"SHGame.SHInventory_Puzzle"), &kind = Make(u"SHGame.SHInventoryDef"), &other = Make(u"SHGame.SHInventoryDef");
            const bool none = !Do<ScriptObject*>(*murphy, u"GetLighter");
            More(*hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Item") = &lighter;
            Expect(none && Do<ScriptObject*>(*murphy, u"GetLighter") == &lighter, "the lighter in the hand");
            Inside(machine, kind, u"m_Data").Get<Text>(u"m_ID") = u"goldenwatch";
            const auto slot = [&](ScriptObject* what) { More(*bag, u"m_Slots").Get<ScriptObject*>(u"m_Item") = what; };
            const auto found = [&] { return Do<ScriptObject*>(*murphy, u"GetGoldenWatch"); };
            In(watch, u"m_Definition") = &kind, In(key, u"m_Definition") = &other;
            const bool empty = !found();
            slot(&key);
            const bool last = found() == &key; // as the original has it
            slot(&watch), slot(&lighter);
            Expect(empty && last && found() == &watch, "the watch in the bag");
            In(watch, u"m_Definition") = nullptr;
            Expect(Refused([&] { found(); }, "of no kind"), "a thing of no kind");
            ScriptObject* const taken = std::exchange(In(*murphy, u"m_InventoryManager"), nullptr);
            Expect(Refused([&] { found(); }, "without a bag"), "nobody's bag");
            In(*murphy, u"m_InventoryManager") = taken;
            ScriptObject& edge = Make(u"Engine.Actor");
            for (const char16_t* call : { u"OnEdgeTouch", u"OnEdgeTouch" })
                Do(*murphy, call, &edge);
            const bool touches = Count(*murphy, u"IntersectedEdgeVolumes") == 1;
            Do(*murphy, u"OnEdgeUnTouch", one), Do(*murphy, u"OnEdgeUnTouch", &edge);
            Expect(touches && Count(*murphy, u"IntersectedEdgeVolumes") == 0, "at an edge");
            using Bits = std::array<int32_t, 2>;
            Of<Bits>(*murphy, u"m_PawnState") = { 1, 4 };
            const auto is = [&](uint8_t which) { return Do(*murphy, u"PawnStateIs", which); };
            Expect(is(2) && is(32) && !is(1) && !is(64) && !is(3) && is(130), "states");
        }

        void Platform()
        {
            ScriptObject &platform = Make(u"OnlineSubsystemLive.OnlineSubsystemLive"), &services = Make(u"Engine.SubsystemManager"), &view = Make(u"Engine.GameViewportClient");
            Whole(platform, u"LastInputDeviceConnectedMask") = 2;
            Expect(Do(platform, u"IsControllerConnected", 1) && !Do(platform, u"IsControllerConnected", 0) && !Do(platform, u"IsControllerConnected", 33), "a gamepad");
            state.signed_in = {}, state.signed_in[1] = EngineState::SignedIn::Online, state.profiles[1] = { u"Anne", 0x100000002 };
            using Id = std::array<uint32_t, 2>;
            Id id{ 7, 7 };
            const uint8_t first = 0, second = 1, ninth = 9;
            const bool unknown = !Do(platform, u"GetUniquePlayerId", first, id) && id == Id{ 7, 7 }, known = Do(platform, u"GetUniquePlayerId", second, id) && id == Id{ 1, 2 };
            Expect(unknown && known && Do<uint8_t>(platform, u"GetLoginStatus", second) == uint8_t(EngineState::SignedIn::Online) && Do<uint8_t>(platform, u"GetLoginStatus", ninth) == 0 && Says(platform, u"GetPlayerNickname", second) == u"Anne" && Says(platform, u"GetPlayerNickname", first).empty(),
                "who is signed in");
            Expect(Do(platform, u"AreUniqueNetIdsEqual", id, Id{ 1, 2 }) && !Do(platform, u"AreUniqueNetIdsEqual", id, Id{ 1, 3 }), "the same person");
            state.subsystems = { nullptr, &services, &platform };
            Expect(Do<ScriptObject*>(services, u"GetSubsystem", Class(u"OnlineSubsystemLive.OnlineSubsystemLive")) == &platform && !Do<ScriptObject*>(services, u"GetSubsystem", Class(u"Engine.Pawn")), "a service of a kind");
            In(*engine, u"OnlineSubsystem") = &platform;
            const bool there = Do<ScriptObject*>(*engine, u"GetEngine") == engine && Do<ScriptObject*>(*engine, u"GetOnlineSubsystem") == &platform;
            ScriptObject &fonts = Make(u"Engine.Object"), &layer = Make(u"Engine.UIInteraction"), &store = Make(u"Engine.DataStoreClient"), &root = Make(u"Engine.UIRoot");
            Put(*engine, u"AdditionalFonts", { &fonts });
            Expect(there && !Do(*engine, u"IsSplitScreen") && Do<ScriptObject*>(*engine, u"GetAdditionalFont", 0) == &fonts && Refused([&] { Do<ScriptObject*>(*engine, u"GetAdditionalFont", 1); }, "not in the list"), "what the engine has");
            const bool without = !Do<ScriptObject*>(root, u"GetCurrentUIController");
            In(*engine, u"GameViewport") = &view, In(view, u"UIController") = &layer, In(layer, u"DataStoreManager") = &store;
            Expect(without && Do<ScriptObject*>(root, u"GetCurrentUIController") == &layer && Do<ScriptObject*>(layer, u"GetDataStoreClient") == &store, "what the window has");
            Expect(Do(*info, u"IsConsoleBuild", first) && !Do(*info, u"IsConsoleBuild", ninth), "a console");
            const float before = state.unclean;
            Real(*engine, u"TimeBetweenPurgingPendingKillObjects") = before + 5, Do(*info, u"ForceGarbageCollection", true);
            Expect(state.unclean == before + 6 && state.clear_up, "clearing up soon");
        }

        void Ground()
        {
            ScriptObject &ground = Make(u"Engine.Terrain"), &cover = Make(u"Engine.CoverLink");
            Whole(ground, u"NumVerticesX") = 3, Whole(ground, u"NumVerticesY") = 2;
            for (const int32_t alpha : { -1, 0, 1, -1 })
                More(ground, u"Layers").Get<int32_t>(u"AlphaMapIndex") = alpha;
            Expect(Refused([&] { Do(ground, u"CalcLayerBounds"); }, "layers of the ground"), "ground without its data");
            state.grounds[&ground].alphas = { { 0, 5, 0, 0, 5, 5 }, std::vector<uint8_t>(6) };
            Do(ground, u"CalcLayerBounds");
            const auto is = [&](int32_t i, std::array<int32_t, 4> box) {
                const Members l = InList(machine, ground, u"Layers", List(ground, u"Layers"), i);
                return l.Get<int32_t>(u"MinX") == box[0] && l.Get<int32_t>(u"MinY") == box[1] && l.Get<int32_t>(u"MaxX") == box[2] && l.Get<int32_t>(u"MaxY") == box[3];
            };
            Expect(is(0, { 0, 0, 2, 1 }) && is(1, { 1, 0, 2, 1 }) && is(2, { 0, 0, 0, 0 }), "where its layers are");
            const auto next = [&](const char16_t* way, int32_t from, int32_t by) { return Do<int32_t>(cover, way, from, by); };
            Yes(cover, u"bLooped") = true;
            const bool none = Refused([&] { next(u"GetSlotIdxToRight", 0, 1); }, "without places");
            More(cover, u"Slots"), More(cover, u"Slots"), More(cover, u"Slots");
            const bool round = next(u"GetSlotIdxToLeft", 0, 1) == 2 && next(u"GetSlotIdxToRight", 2, 2) == 1 && next(u"GetSlotIdxToRight", 0, 1) == 1;
            Yes(cover, u"bLooped") = false;
            Expect(none && round && next(u"GetSlotIdxToLeft", 0, 1) == -1 && next(u"GetSlotIdxToRight", 2, 1) == -1, "places in a cover");
        }
    };
}

int main()
{
    constexpr const char* kFor = "name: Which one: Whose";
    static const std::string timer = std::string(kFor) + " flag: Result", number = std::string(kFor) + " real: Result";
    more_tasks = {
        { "Object", "Seen", "one: What" },
        { "Actor", "SetTimer", "real: Seconds flag: Again name: Which one: Whose" }, { "Actor", "ClearTimer", kFor }, { "Actor", "ClearAllTimers", "one: Whose" }, { "Actor", "PauseTimer", "flag: Waits name: Which one: Whose" },
        { "Actor", "IsTimerActive", timer.c_str() }, { "Actor", "GetTimerCount", number.c_str() }, { "Actor", "GetTimerRate", number.c_str() },
        { "Actor", "SetOwner", "one: New" }, { "Actor", "IsOwnedBy", "one: Who flag: Result" }, { "Actor", "LostChild", "one: Which", false, false }, { "Actor", "GainedChild", "one: Which", false, false },
        { "Actor", "SetHidden", "flag: New" }, { "Actor", "SetOnlyOwnerSee", "flag: New" }, { "Actor", "SetDrawScale", "real: New" }, { "Actor", "SetDrawScale3D", "Vector!: New" }, { "Actor", "SetForcedInitialReplicatedProperty", "name: Which" },
        { "Actor", "IsInPersistentLevel", "flag: Streamed Result" }, { "Actor", "PlayerCanSeeMe", "flag: Result" }, { "Actor", "CollisionChanged", "", false, false }, { "SHDamageVolume", "EnableVolume", "" }, { "SHDamageVolume", "DisableVolume", "" },
        { "PrimitiveComponent", "SetTranslation", "Vector!: New" }, { "PrimitiveComponent", "SetRotation", "Rotator!: New" }, { "PrimitiveComponent", "SetScale", "real: New" }, { "LightComponent", "SetEnabled", "flag: New" },
        { "PrimitiveComponent", "SetHidden", "flag: New" }, { "PrimitiveComponent", "SetOwnerNoSee", "flag: New" }, { "PrimitiveComponent", "SetOnlyOwnerSee", "flag: New" }, { "PrimitiveComponent", "SetIgnoreOwnerHidden", "flag: New" },
        { "PrimitiveComponent", "SetCullDistance", "real: New" }, { "PrimitiveComponent", "SetDepthPriorityGroup", "byte: New" }, { "ActorComponent", "SetTickGroup", "byte: New" },
        { "SequenceOp", "ActivateOutputLink", "whole: Which flag: Result" },
        { "PlayerController", "IsLocalPlayerController", "flag: Result" }, { "Pawn", "IsHumanControlled", "one: Who flag: Result" }, { "Pawn", "SetRemoteViewPitch", "whole: New" },
        { "PlayerController", "GetPlayerControllerFromNetId", "name: Id one: Result" }, { "PlayerController", "GetViewTarget", "one: Result" },
        { "SHPlayerPawn", "GetLighter", "one: Result" }, { "SHPlayerPawn", "GetGoldenWatch", "one: Result" }, { "SHPlayerPawn", "OnEdgeTouch", "one: Which" }, { "SHPlayerPawn", "OnEdgeUnTouch", "one: Which" }, { "SHPawn", "PawnStateIs", "byte: Which flag: Result" },
        { "OnlineSubsystemLive", "IsControllerConnected", "whole: Which flag: Result" }, { "OnlineSubsystemLive", "GetLoginStatus", "byte: Who Result" }, { "OnlineSubsystemLive", "GetPlayerNickname", "byte: Who text: Result" },
        { "OnlineSubsystemLive", "GetUniquePlayerId", "byte: Who name: Wrong flag: Result" }, { "OnlineSubsystem", "AreUniqueNetIdsEqual", "name: A B flag: Result" },
        { "SubsystemManager", "GetSubsystem", "one: Kind Result" }, { "Engine", "GetEngine", "one: Result" }, { "GameEngine", "GetOnlineSubsystem", "one: Result" }, { "Engine", "GetAdditionalFont", "whole: Which one: Result" }, { "Engine", "IsSplitScreen", "flag: Result" },
        { "UIRoot", "GetCurrentUIController", "one: Result" }, { "UIInteraction", "GetDataStoreClient", "one: Result" },
        { "WorldInfo", "IsConsoleBuild", "byte: Which flag: Result" }, { "WorldInfo", "ForceGarbageCollection", "flag: All" },
        { "Terrain", "CalcLayerBounds", "" }, { "CoverLink", "GetSlotIdxToLeft", "whole: From By Result" }, { "CoverLink", "GetSlotIdxToRight", "whole: From By Result" },
    };
    loops = {
        { "Actor", "AllActors", "one: Kind Found As" }, { "Actor", "DynamicActors", "one: Kind Found As" }, { "WorldInfo", "AllPawns", "one: Kind Found Vector!: Place real: Radius" }, { "InventoryManager", "InventoryActors", "one: Kind Found" },
        { "Actor", "LocalPlayerControllers", "one: Kind Found" }, { "Actor", "TouchingActors", "one: Kind Found" }, { "Actor", "BasedActors", "one: Kind Found" }, { "Actor", "AllOwnedComponents", "one: Kind Found" },
        { "SequenceOp", "LinkedVariables", "one: Kind Found text: Link" },
    };
    int failures = 0;
    for (void (Test::*part)() : { &Test::Cleared, &Test::Loops, &Test::Timers, &Test::Owners, &Test::Looks, &Test::Pull, &Test::Graphs, &Test::Players, &Test::Murphy, &Test::Platform, &Test::Ground })
        try
        {
            Test t;
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what()), failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
