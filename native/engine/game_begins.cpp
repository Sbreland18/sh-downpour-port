#include "game_begins.h"

#include "map_changes.h"

#include "ai_orders.h"
#include "begin_play.h"
#include "character_parts.h"
#include "level_steps.h"
#include "interface_films.h"
#include "map_address.h"
#include "minds.h"
#include "newcomers.h"
#include "pickups.h"
#include "rain.h"
#include "scenery.h"
#include "screen_clouds.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "text.h"
#include "weather.h"
#include "../package/settings_files.h"

#include <algorithm>
#include <initializer_list>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a game that begins without something that it needs"); }
        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        ScriptObject& New(ScriptMachine& m, const char16_t* cls, ScriptObject* outer) { return Needed(m.MakeObject(m.Program().Find(cls), outer, {}, nullptr)); }
        void Empty(ScriptMachine& m, ScriptObject& o, std::initializer_list<const char16_t*> lists)
        {
            for (const char16_t* const list : lists)
                ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0);
        }

        // ---- Whom the player is to be ----

        size_t Find(const std::u16string& in, const std::u16string& what) { return Folded(in).find(Folded(what)); }

        // 8235AC30: what stands after a word, in quotation marks or up to a space, a comma or a bracket
        std::u16string After(const std::u16string& line, const std::u16string& word)
        {
            size_t at = Find(line, word);
            if (at == std::u16string::npos)
                return {};
            at += word.size();
            const bool quoted = at < line.size() && line[at] == u'"';
            at += quoted;
            return line.substr(at, line.find_first_of(quoted ? u"\"" : u" ,)", at) - at);
        }

        struct Person
        {
            std::u16string cls, package;
        };
        // 82B659A8: the game's settings name somebody for this map, or for the chapter that is played in it
        Person PersonForMap(ScriptMachine& m, const EngineState& state, ScriptObject& game, const std::u16string* given)
        {
            const std::u16string kChapter = u"chapter=", kEditor = u"UEDPIE";
            const std::u16string chapter = given ? *given : OptionOf(state.address, kChapter).value_or(std::u16string());
            std::u16string map = state.address.map;
            if (const size_t at = Find(map, kEditor); at != std::u16string::npos)
                map = map.substr(at + kEditor.size());
            const SettingsFiles* const files = m.World().Settings();
            const SettingsSection* const section = files ? files->Find(SettingsFiles::FileFor(u"Game"), u"DefaultPawnPerMap") : nullptr;
            for (const std::u16string* const line : section ? section->List(u"Map") : std::vector<const std::u16string*>())
            {
                std::u16string name = After(*line, u"Name=");
                if (const size_t at = Find(name, kChapter); at != std::u16string::npos)
                    name = name.substr(at + kChapter.size());
                if (Folded(name) == Folded(map) || (Folded(map) == u"shsuper" && Folded(name) == Folded(chapter)))
                    return { After(*line, u"PawnClass="), After(*line, u"PawnPackage=") };
            }
            return { Field<std::u16string>(m, game, u"m_DefaultPawnClassName"), Field<std::u16string>(m, game, u"m_DefaultPawnClassPackage") };
        }

        // ---- The mind that all others have in common ----

        void MakeCommonMind(ScriptMachine& m, EngineState& state, ScriptObject& game)
        {
            ScriptObject*& mind = Field<ScriptObject*>(m, game, u"m_AIManager");
            const DefinitionId cls = m.Program().Find(Field<std::u16string>(m, game, u"m_SHAIConfigurationClassName"));
            if (!cls || !m.Program().IsA(cls, m.Program().Find(u"SHGameAI.SHAIConfiguration")))
                return m.Warn("the settings of all minds are not there");
            mind = nullptr;
            ScriptObject* const plan = Of(m, Needed(m.DefaultObject(Persons::ClassObject(m, cls))), u"m_AIManagerTemplate");
            if (!plan || !Of(m, *plan, u"m_EditorSpecificData"))
                return m.Warn("the settings of all minds have no plan");
            mind = As(m, BuildPlan(m, state, *plan), u"SHGameAI.SHAIManager");
            if (!mind)
                return m.Warn("the plan for the common mind does not fit together");
            InitMind(m, *mind, &New(m, u"OurGameAI.AIGameSpecificBridge", state.transient)); // 82A75B48
            StartMind(m, state, *mind);                                                       // 82CDA610
            state.thoughts = mind;
        }

        // ---- Those who keep lists of what is in the level ----

        // Makes one if there is none yet; whether it did
        bool Make(ScriptMachine& m, const EngineState& state, ScriptObject*& place, const char16_t* cls)
        {
            constexpr uint32_t kStays = 0x4000;
            if (place)
                return false;
            place = &New(m, cls, state.transient);
            Inside(m, *place, u"ObjectFlags").Get<uint32_t>(u"B") |= kStays;
            return true;
        }

        void MakeFootSteps(ScriptMachine& m, EngineState& state) // 82C2D7C8
        {
            if (state.foot_steps)
                return;
            ScriptObject* const cls = Persons::ClassObject(m, m.Program().Find(u"SHGame.SHPawnFootStepsManager"));
            if ((state.foot_steps = MakeActor(m, state, cls, nullptr, {}, {}, {}, nullptr, false, nullptr, u"Foot-Steps-Manager")))
                Field<bool>(m, *state.foot_steps, u"m_DebugDraw") = false;
            else
                m.Warn("nobody looks after the traces of feet");
        }

        void MakeKeepers(ScriptMachine& m, EngineState& state)
        {
            MakeFootSteps(m, state);
            if (Make(m, state, state.pickups, u"SHGame.SHPickupsManager")) // 82C3ABE0
            {
                Field<float>(m, *state.pickups, u"m_TimeToSpawnAttempt") = Field<float>(m, *state.pickups, u"m_TimeToGroundCheck") = -1.0f;
                Field<float>(m, *state.pickups, u"m_TimeToSupplyCheck") = 8.0f;
            }
            Make(m, state, state.blows, u"SHGame.MeleeAttackCache");
            Make(m, state, state.impacts, u"SHGame.SHPhysEffectsManager");
            Make(m, state, state.noises, u"SHGame.SHSoundAnimNotifyManager"); // 82C6A420
            if (Make(m, state, state.entities, u"SHGame.ActorLists"))         // 82B530E0
            {
                Field<bool>(m, *state.entities, u"m_SkipStaticActors") = true;
                Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f, Field<float>(m, *state.entities, u"m_TimeBetweenUpdates") = 20.0f;
            }
        }

        // ---- The effects of a whole picture ----

        void InitEffects(ScriptMachine& m, EngineState& state, ScriptObject& effects) // 82C4A2E0
        {
            const auto part = [&](const char16_t* name, const char16_t* cls, ScriptObject* outer) -> ScriptObject& {
                ScriptObject*& one = Field<ScriptObject*>(m, effects, name);
                return one ? *m.Use(one) : *(one = &New(m, cls, outer));
            };
            ScriptObject& screen = part(u"ScreenRainEffect", u"SHGame.SHFxScreenRain", &effects);
            ScriptObject& wind = part(u"SceneWindEffect", u"SHGame.SHFxSceneWind", &effects);
            ScriptObject& water = part(u"WaterCameraEffect", u"SHGame.SHFxWaterCamera", &effects);
            const ScriptArray& numbers = Field<ScriptArray>(m, effects, u"GlobalParameterValues");
            ResizeArray(ElementOf(m, effects, u"GlobalParameterValues"), Field<ScriptArray>(m, effects, u"GlobalParameterValues"), numbers.count + 3);
            part(u"Listener", u"SHGame.SHSpecialEffectsManagerListener", state.transient);
            Empty(m, effects, { u"UVLightActors", u"SHRainOcclusionActors", u"SHMaterialModifyingVolumes" });
            Field<ScriptObject*>(m, effects, u"SceneRainLightning") = nullptr;

            // Function 452, 82C4A630
            Inside(m, screen, u"SpriteGrid").Inside(u"Grid").Get<int32_t>(u"Size") = 8; // 82C45768
            ScriptObject* const game = As(m, Of(m, Needed(WorldInfo(state)), u"Game"), u"SHGame.SHGameInfo");
            const float usual = Field<float>(m, Needed(Of(m, Needed(game), u"SHSpecialEffects")), u"DefaultWindStrength"); // 82C45298, function 364
            for (const char16_t* const what : { u"LastDesiredStateRequest", u"DesiredState", u"CurrentState" })
                Inside(m, wind, what).Get<float>(u"WindStrength") = usual;
            Field<float>(m, wind, u"CurrentTransitionStartTime") = Field<float>(m, wind, u"TransitionBlendDuration") = 0.0f;
            if (Field<bool>(m, wind, u"bEffectEnabled"))
                throw NotWritten("effects that begin while there is wind");
            Field<bool>(m, water, u"bEnabled") = true; // 82C46EF0
            for (int32_t i = 0; i < 3; i++)            // 82C4B7C0
                InList(m, effects, u"GlobalParameterValues", numbers, i).Get<int32_t>(u"NumAttemptsToChange") = 0;
        }

        // 82C4AB10: what in the level has to do with such effects
        void FindForEffects(ScriptMachine& m, EngineState& state, ScriptObject& effects)
        {
            Empty(m, effects, { u"UVLightActors", u"SHRainOcclusionActors", u"SHMaterialModifyingVolumes" });
            const auto keep = [&](const char16_t* list, ScriptObject& actor) {
                ScriptArray& all = Field<ScriptArray>(m, effects, list);
                for (int32_t i = 0; i < all.count; i++)
                    if (At(all, i) == &actor)
                        return;
                ResizeArray(ElementOf(m, effects, list), all, all.count + 1);
                reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = &actor;
            };
            for (const Level& level : state.levels)
                for (size_t i = 0; i < level.actors.size(); i++)
                    if (ScriptObject* const actor = m.Use(level.actors[i]))
                    {
                        if (Is(m, *actor, u"SHGame.SHUVLightActor"))
                            keep(u"UVLightActors", *actor);
                        else if (Is(m, *actor, u"SHGame.SHMaterialModifyingVolume"))
                            keep(u"SHMaterialModifyingVolumes", *actor);
                        else if (Is(m, *actor, u"SHGame.SHRainOcclusionActor"))
                            keep(u"SHRainOcclusionActors", *actor), Shelter(m, state, *actor, Field<ScriptObject*>(m, effects, u"SceneRainEffect"));
                    }
        }

        // 82B688A8: where on their pictures people can be hit, by the kind of mesh. The pictures count downwards.
        void FindHitPlaces(ScriptMachine& m, ScriptObject& game)
        {
            const std::u16string name = Field<std::u16string>(m, game, u"m_PawnHitZonesDataResourcePath");
            ScriptObject* const from = m.Use(FindObject(m, u"CharacterHitZoneDefinitions." + name, Persons::ClassObject(m, m.Program().Find(u"OurGameFramework.PawnHitZoneDefinitions")), true));
            if (!from)
                return;
            ScriptArray &own = Field<ScriptArray>(m, game, u"m_PawnHitZonesData"), &all = Field<ScriptArray>(m, *from, u"HitZones");
            ResizeArray(ElementOf(m, game, u"m_PawnHitZonesData"), own, 0), ResizeArray(ElementOf(m, game, u"m_PawnHitZonesData"), own, all.count);
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members to = InList(m, game, u"m_PawnHitZonesData", own, i), like = InList(m, *from, u"HitZones", all, i);
                CopyValues(to.Type(), to.Data(), like.Data());
                for (int32_t k = 0; k < to.Get<ScriptArray>(u"Coordinates").count; k++)
                {
                    const Members place = to.InList(u"Coordinates", k);
                    place.Get<float>(u"Y") = -place.Get<float>(u"Y");
                    place.Get<float>(u"V") = 1.0f - place.Get<float>(u"V");
                }
            }
        }
    }

    void BeforeGame(ScriptMachine& m, EngineState& state, ScriptObject& game)
    {
        BeforeAnyPlay(m, state, game);
        if (Is(m, game, u"OurGameGFx.OurGFxGameInfo")) // 82A37030: the player's screens are closed when the map ends
            BeCleaned(m, game, ScreensOfPlayer(m, state));
        if (!Is(m, game, u"SHGame.SHGameInfo"))
            return;
        ChoosePerson(m, state, game);
        MakeCommonMind(m, state, game);
        MakeKeepers(m, state);
        Field<float>(m, game, u"LogCurrFrameTime") = Field<float>(m, game, u"LogCurrFramePeriod");
    }

    // 82B66188 and 82B66240
    void ChoosePerson(ScriptMachine& m, EngineState& state, ScriptObject& game, const std::u16string* chapter)
    {
        const Person person = PersonForMap(m, state, game, chapter);
        if (state.load_package_now && !person.package.empty()) // by its name or by that with _SF
            state.load_package_now(state.has_package && !state.has_package(person.package) ? person.package + u"_SF" : person.package);
        const DefinitionId cls = m.Program().Find(person.cls);
        const bool there = cls && m.Program().IsA(cls, m.Program().Find(u"SHGame.SHPawn"));
        if (!there)
            m.Warn("the class of the player's person is not there");
        Field<ScriptObject*>(m, game, u"DefaultPawnClass") = there ? Persons::ClassObject(m, cls) : nullptr;
    }

    void BeginGame(ScriptMachine& m, EngineState& state, ScriptObject& game)
    {
        BeginAnyPlay(m, state, game);
        if (!Is(m, game, u"SHGame.SHGameInfo"))
            return;
        if (state.presence && state.saves)
            RegisterInSaves(m, *m.Use(state.saves), state.presence, Persons::ClassObject(m, m.Program().Find(u"SHGame.RichPresenceManagerSaveData")));
        FindForEffects(m, state, Needed(Of(m, game, u"SHSpecialEffects")));
    }

    void BeginMeetings(ScriptMachine& m, EngineState& state)
    {
        if (Make(m, state, state.touched, u"SHGame.SHInteractionEffectManager"))
            Field<bool>(m, *state.touched, u"m_Initialized") = true; // 82B15098
    }

    void SetReady(ScriptMachine& m, EngineState& state, ScriptObject& game, bool ready)
    {
        bool& now = Field<bool>(m, game, u"bGameIsReadyToGo");
        const bool before = now;
        if (before == ready)
            return;
        now = ready;
        const ScriptArray& hear = Field<ScriptArray>(m, game, u"GameIsReadyToGoDelegates");
        const int32_t count = hear.count;
        for (int32_t i = 0; i < count; i++)
        {
            const ScriptDelegate one = reinterpret_cast<const ScriptDelegate*>(hear.data)[i];
            ScriptObject* const who = m.Use(one.object);
            if (one.function == ScriptName{} || !who || IsLeaving(m, *who))
                continue;
            if (const ScriptFunction* const f = m.FindFunction(*who, one.function))
                m.Event(*who, *f, [&](std::byte* block) { *reinterpret_cast<bool*>(block + f->parameters.at(0)->offset) = ready; });
        }
        if (now && state.loading_films.game_is_ready)
            state.loading_films.game_is_ready();
        if (!Is(m, game, u"SHGame.SHGameInfo") || !now) // 82B69348
            return;
        ScriptObject* const player = FirstPlayer(m, state);
        if (!player)
            return;
        if (state.console_menu_open || Field<bool>(m, *player, u"bIsExternalUIOpen")) // function 1440, 82BF91B8
            m.Tell(*player, u"SetPause2", true);
        ScriptObject* const person = As(m, Of(m, *player, u"Pawn"), u"SHGame.SHPawn");
        if (!person)
            return;
        // Whoever stands in a place that waits for the player touches it anew, and at once
        const bool ignores = Field<bool>(m, game, u"bIgnoreEncroachers"), collides = Field<bool>(m, *person, u"bCollideActors"), blocks = Field<bool>(m, *person, u"bBlockActors");
        state.events_wait = false;
        SetCollision(m, state, *person, false, false, ignores);
        SetCollision(m, state, *person, collides, blocks, Field<bool>(m, game, u"bIgnoreEncroachers"));
        state.events_wait = true;
    }

    void RegisterGameBegins(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHSpecialEffectsManager.Init", [&state](NativeCall& call) { InitEffects(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHSpecialEffectsManager.GetOurPostProcessManager", [&state](NativeCall& call) { call.Return(PicturesOnScreen(call.machine, state)); }); // 82C4B528
        machine.Register(u"OurEngine.OurPostProcessManager.Tick", [&state](NativeCall& call) { TickScreenPictures(call.machine, state, *call.self); });
        machine.Register(u"OurEngine.OurPostProcessManager.ResetManager", [](NativeCall& call) { ResetPictures(call.machine, *call.self), call.Return(false); });         // 82A11350
        machine.Register(u"SHGame.SHGameInfo.BuildUpPawnHitZonesData", [](NativeCall& call) { FindHitPlaces(call.machine, *call.self); });
        machine.Register(u"OurGameFramework.OurGameInfo.SetGameIsReadyToGo", [&state](NativeCall& call) { SetReady(call.machine, state, *call.self, call.Get<bool>(0)); });
        machine.Register(u"SHGame.SHGameInfo.SetGameIsReadyToGo", [&state](NativeCall& call) { SetReady(call.machine, state, *call.self, call.Get<bool>(0)); });
        machine.Register(u"SHGame.SHInventoryUI.Initialize", [&state](NativeCall& call) { AskToBeCleaned(call.machine, state, *call.self); }); // 82AE04E0
        machine.Register(u"SHGame.SHHudWorker.Initialize", [&state](NativeCall& call) { // 82AE3068: if its film is not there yet, it is shown and brought up to date when it is
            ScriptMachine& m = call.machine;
            ScriptObject* const film = Of(m, *call.self, u"Movie");
            if (!film || !FilmShows(state, *film))
                Field<bool>(m, *call.self, u"bPendingVisibility") = Field<bool>(m, *call.self, u"bIsDirty") = true;
        });
        // VERIFIED_NOOP: 82A0BD40 is a single blr
        machine.Register(u"SHGame.GameStats.Initialize", [](NativeCall&) {});
        machine.Register(u"SHGame.SHMapWorker.Initialize", [](NativeCall& call) { // 82ACEEA0: which maps the player has from the beginning
            ScriptMachine& m = call.machine;
            int32_t& first = Field<int32_t>(m, *call.self, u"FisrtTransientMapIndex");
            if (first != -1)
                return;
            first = Field<ScriptArray>(m, *call.self, u"CollectedMaps").count;
            if (first > 0) // 82ACEB30 looks into the film of each for the names of its places
                throw NotWritten("maps that the player has from the beginning");
        });
    }
}
