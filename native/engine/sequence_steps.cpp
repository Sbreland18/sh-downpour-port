// Kinds of steps in the levels' event graphs beyond the plain ones: the picture's fading, sounds, and parts of the world that
// come and go.

#include "ai_orders.h"
#include "aims.h"
#include "collectibles.h"
#include "diary.h"
#include "films.h"
#include "input_sets.h"
#include "level_steps.h"
#include "player_change.h"
#include "player_settings.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "saved_games.h"
#include "screen_clouds.h"
#include "puzzles.h"
#include "sign_in.h"
#include "small_steps.h"
#include "speech.h"
#include "statistics.h"
#include "text.h"
#include "world_checks.h"

namespace Native::Steps
{
    namespace
    {
        // 825CE4A8: the version that a step made today would have
        int32_t ClassVersion(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptFunction* f = m.FindFunction(op, { m.World().Names().Index(u"GetObjClassVersion"), 0 });
            if (!f || !f->parameters.empty() || !f->result || f->result->element_size != sizeof(int32_t))
                throw ScriptError("a step without its class's version");
            int32_t version = 0;
            std::vector<std::byte> block(f->type->size + f->type->alignment);
            void* at = block.data();
            size_t space = block.size();
            m.Call(op, *f, static_cast<std::byte*>(std::align(f->type->alignment, f->type->size, at, space)), reinterpret_cast<std::byte*>(&version));
            return version;
        }

        struct Fade
        {
            float from = 0, to = 0;
        };

        // 826E6718: CameraFade
        void FadePicture(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            float& opacity = Field<float>(m, op, u"FadeOpacity");
            Fade fade{ 0, opacity };
            if (Field<int32_t>(m, op, u"ObjInstanceVersion") < ClassVersion(m, op))
            {
                fade = Field<Fade>(m, op, u"FadeAlpha");
                opacity = fade.to;
            }
            Field<float>(m, op, u"FadeTimeRemaining") = Field<float>(m, op, u"FadeTime");
            ResizeArray(ElementOf(m, op, u"CachedPCs"), Field<ScriptArray>(m, op, u"CachedPCs"), 0);
            const auto start = [&](ScriptObject& player) {
                ScriptObject* camera = Field<ScriptObject*>(m, player, u"PlayerCamera");
                fade.from = camera ? Field<float>(m, *camera, u"FadeAmount") : 0.0f; // from how dark it is now
                m.Tell(player, u"ClientSetCameraFade", true, Field<uint32_t>(m, op, u"FadeColor"), fade, Field<float>(m, op, u"FadeTime"));
                Append(m, op, u"CachedPCs", &player);
            };
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            for (int32_t i = 0; i < targets.count; i++)
            {
                ScriptObject* target = At(targets, i);
                if (ScriptObject* pawn = As(m, target, u"Engine.Pawn"))
                    target = Field<ScriptObject*>(m, *pawn, u"Controller");
                if (ScriptObject* player = As(m, target, u"Engine.PlayerController"))
                    start(*player);
            }
            if (targets.count == 0)
                for (ScriptObject* player : Players(m, state))
                    start(*player);
            Fire(Output(m, op, 0));
        }

        // 826E6A18
        bool FadeOn(ScriptMachine& m, ScriptObject& op, float seconds)
        {
            float& left = Field<float>(m, op, u"FadeTimeRemaining");
            left -= seconds;
            if (left > 0.0f)
                return false;
            ScriptArray& players = Field<ScriptArray>(m, op, u"CachedPCs");
            if (!Field<bool>(m, op, u"bPersistFade") || Field<float>(m, op, u"FadeOpacity") == 0.0f)
                for (int32_t i = 0; i < players.count; i++)
                    if (ScriptObject* player = At(players, i))
                        m.Tell(*player, u"ClientSetCameraFade", false, uint32_t(0), Fade{}, 0.0f);
            ResizeArray(ElementOf(m, op, u"CachedPCs"), players, 0);
            Fire(Output(m, op, 1));
            return true;
        }

        // 826E1578: where a sound comes from; none if the step names nobody
        std::vector<ScriptObject*> Sources(ScriptMachine& m, EngineState& state, ScriptObject& op, bool& named)
        {
            const std::u16string name = u"Target";
            std::vector<ScriptObject*> sources;
            const std::vector<ScriptObject**> objects = Objects(m, state, op, &name);
            named = !objects.empty();
            for (ScriptObject** o : objects)
            {
                ScriptObject* controller = As(m, *o, u"Engine.Controller");
                ScriptObject* pawn = controller ? Field<ScriptObject*>(m, *controller, u"Pawn") : nullptr;
                sources.push_back(pawn ? pawn : *o);
            }
            return sources;
        }

        // 826E1400: the first recording in a sound, the last branches first
        ScriptObject* Recording(ScriptMachine& m, ScriptObject* node)
        {
            std::vector<ScriptObject*> nodes{ node };
            for (int steps = 0; !nodes.empty(); steps++)
            {
                if (steps == 100000)
                    throw ScriptError("a sound that contains itself");
                node = nodes.back();
                nodes.pop_back();
                if (!node)
                    continue;
                if (As(m, node, u"Engine.SoundNodeWave"))
                    return node;
                const ScriptArray& children = Field<ScriptArray>(m, *node, u"ChildNodes");
                for (int32_t i = 0; i < children.count; i++)
                    nodes.push_back(At(children, i));
            }
            return nullptr;
        }

        // 826E1938
        void StopSound(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            bool named = false;
            const std::vector<ScriptObject*> sources = Sources(m, state, op, named);
            ScriptObject* sound = Field<ScriptObject*>(m, op, u"PlaySound");
            const auto stop = [&](ScriptObject& player, ScriptObject* source) { m.Tell(player, u"Kismet_ClientStopSound", sound, source, Field<float>(m, op, u"FadeOutTime")); };
            if (!named)
                for (ScriptObject* player : Players(m, state))
                    stop(*player, player);
            for (ScriptObject* source : sources)
                if (As(m, source, u"Engine.Actor"))
                    for (ScriptObject* player : Players(m, state))
                        stop(*player, source);
            Field<float>(m, op, u"SoundDuration") = 0;
            Input(m, op, 1).Get<bool>(u"bHasImpulse") = false;
            Field<bool>(m, op, u"bStopped") = true;
        }

        // 826E1658: PlaySound
        void PlaySound(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            Field<bool>(m, op, u"bStopped") = false;
            ScriptObject* sound = Field<ScriptObject*>(m, op, u"PlaySound");
            if (sound && HasImpulse(m, op, 0))
            {
                bool named = false;
                const std::vector<ScriptObject*> sources = Sources(m, state, op, named);
                const auto play = [&](ScriptObject& player, ScriptObject* source, bool everywhere) {
                    m.Tell(player, u"Kismet_ClientPlaySound", sound, source, Field<float>(m, op, u"VolumeMultiplier"), Field<float>(m, op, u"PitchMultiplier"), Field<float>(m, op, u"FadeInTime"),
                           Field<bool>(m, op, u"bSuppressSubtitles"), everywhere);
                };
                if (!named)
                    for (ScriptObject* player : Players(m, state))
                        play(*player, player, true);
                for (ScriptObject* source : sources)
                    if (As(m, source, u"Engine.Actor"))
                        for (ScriptObject* player : Players(m, state))
                            play(*player, source, false);
                float& duration = Field<float>(m, op, u"SoundDuration");
                duration = 0;
                if (ScriptObject* recording = Recording(m, Field<ScriptObject*>(m, *sound, u"FirstNode")))
                    if (ScriptObject* info = WorldInfo(state))
                        duration = (Field<float>(m, *recording, u"Duration") + Field<float>(m, op, u"ExtraDelay")) * Field<float>(m, *info, u"TimeDilation");
                Input(m, op, 0).Get<bool>(u"bHasImpulse") = false;
            }
            else if (sound && HasImpulse(m, op, 1))
                StopSound(m, state, op);
            Fire(Output(m, op, 0));
        }

        // 826E3630: a part of the world by its package's name, unless it is known already
        ScriptObject* FindPart(ScriptMachine& m, EngineState& state, ScriptObject*& part, ScriptName name)
        {
            if (part || name == ScriptName{})
                return part;
            ScriptObject* info = WorldInfo(state);
            if (!info)
                throw NotWritten("a level script without a world");
            const ScriptArray& parts = Field<ScriptArray>(m, *info, u"StreamingLevels");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* p = At(parts, i); p && Field<ScriptName>(m, *p, u"PackageName") == name)
                    return part = p;
            return nullptr;
        }

        // Tells every player's machine how a part of the world shall be (825CC538).
        void Announce(ScriptMachine& m, EngineState& state, ScriptObject& part)
        {
            for (ScriptObject* player : Players(m, state))
                m.Tell(*player, u"LevelStreamingStatusChanged", &part, Field<bool>(m, part, u"bShouldBeLoaded"), Field<bool>(m, part, u"bShouldBeVisible"), Field<bool>(m, part, u"bShouldBlockOnLoad"));
        }

        void Drop(ScriptMachine& m, ScriptObject& part)
        {
            for (const char16_t* flag : { u"bShouldBeLoaded", u"bShouldBeVisible" })
                Field<bool>(m, part, flag) = false;
        }

        // 826E3788
        void LoadOrDrop(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* part)
        {
            if (!part)
                return;
            if (HasImpulse(m, op, 0))
            {
                Field<bool>(m, *part, u"bShouldBeLoaded") = true;
                Field<bool>(m, *part, u"bShouldBeVisible") |= Field<bool>(m, op, u"bMakeVisibleAfterLoad");
                Field<bool>(m, *part, u"bShouldBlockOnLoad") = Field<bool>(m, op, u"bShouldBlockOnLoad");
            }
            else if (HasImpulse(m, op, 1))
                Drop(m, *part);
            Announce(m, state, *part);
        }

        // 826E3878: whether a part of the world is as it shall be
        bool IsSettled(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* part)
        {
            if (!part)
                return true;
            const bool loaded = Field<ScriptObject*>(m, *part, u"LoadedLevel") != nullptr;
            if (!Field<bool>(m, *part, u"bShouldBeLoaded"))
            {
                if (!loaded || Field<bool>(m, *part, u"bHasUnloadRequestPending"))
                    return true;
                if (!state.engine)
                    throw NotWritten("a level script without an engine");
                return !Field<bool>(m, *state.engine, u"bUseBackgroundLevelStreaming");
            }
            return loaded && (!Field<bool>(m, op, u"bMakeVisibleAfterLoad") || Field<bool>(m, *part, u"bIsVisible"));
        }

        // The entries of MultiLevelStreaming
        template <typename Use> void EachPart(ScriptMachine& m, ScriptObject& op, const Use& use)
        {
            const ScriptArray& parts = Field<ScriptArray>(m, op, u"Levels");
            for (int32_t i = 0; i < parts.count; i++)
                if (!use(InList(m, op, u"Levels", parts, i)))
                    return;
        }

        // 826E3AD0: MultiLevelStreaming
        void StreamParts(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            EachPart(m, op, [&](const Members& part) {
                LoadOrDrop(m, state, op, FindPart(m, state, part.Get<ScriptObject*>(u"Level"), part.Get<ScriptName>(u"LevelName")));
                return true;
            });
            ScriptObject* info = WorldInfo(state);
            if (!Field<bool>(m, op, u"bUnloadAllOtherLevels") || !info)
                return;
            const ScriptArray& all = Field<ScriptArray>(m, *info, u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject* other = At(all, i);
                if (!other)
                    continue;
                bool stays = false;
                EachPart(m, op, [&](const Members& part) { return !(stays = part.Get<ScriptObject*>(u"Level") == other || part.Get<ScriptName>(u"LevelName") == Field<ScriptName>(m, *other, u"PackageName")); });
                if (stays)
                    continue;
                Drop(m, *other);
                Announce(m, state, *other);
            }
        }

        // 826E41B0: whether all the parts of the world that a step names are there
        bool AreThere(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const ScriptArray& names = Field<ScriptArray>(m, op, u"LevelNames");
            ScriptObject* info = WorldInfo(state);
            if (!info)
                throw NotWritten("a level script without a world");
            const ScriptArray& parts = Field<ScriptArray>(m, *info, u"StreamingLevels");
            for (int32_t i = 0; i < names.count; i++)
            {
                const ScriptName name = reinterpret_cast<const ScriptName*>(names.data)[i];
                if (name == ScriptName{})
                    continue;
                const ScriptObject* level = nullptr;
                bool known = false;
                for (int32_t k = 0; k < parts.count && !level; k++)
                    if (ScriptObject* p = At(parts, k); p && Field<ScriptName>(m, *p, u"PackageName") == name)
                        known = true, level = Field<ScriptObject*>(m, *p, u"LoadedLevel");
                for (const Level& one : state.levels) // 823773C8 finds the package by its name, whoever it belongs to
                    if (!known && CompareText(PackageOf(m, one.object), m.World().Names().Text(name)) == 0)
                        level = one.object;
                if (level)
                {
                    const auto it = std::find_if(state.levels.begin(), state.levels.end(), [&](const Level& l) { return l.object == level; });
                    if (it == state.levels.end() || it->leaving)
                        return false;
                    continue;
                }
                if (Field<bool>(m, op, u"bShouldBlockOnLoad"))
                    Field<bool>(m, *info, u"bRequestedBlockOnAsyncLoading") = true;
                return false;
            }
            return true;
        }

        // 82C0EAA0: SetWeather
        void SetWeather(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const bool on = Links(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0);
            ScriptObject* emitter = on ? Field<ScriptObject*>(m, op, u"WeatherEmitter") : nullptr;
            ScriptObject* info = WorldInfo(state);
            if (ScriptObject* game = info ? As(m, Field<ScriptObject*>(m, *info, u"GRI"), u"SHGame.SHGameReplicationInfo") : nullptr)
                m.Tell(*game, u"SetCurrentWeather", emitter);
            CallTargets(m, state, op);
        }
    }

    namespace
    {
        // 826CA448: ActorFactory's inputs to switch it on, off or over
        void SwitchFactory(ScriptMachine& m, ScriptObject& op)
        {
            bool& on = Field<bool>(m, op, u"bEnabled");
            if (HasImpulse(m, op, 1))
                on = true;
            else if (HasImpulse(m, op, 2))
                on = false;
            else if (HasImpulse(m, op, 3))
                on = !on;
        }

        // 824E08C8 and 824E21F0: somebody with a mind of their own, as an ActorFactoryAI describes them. The game has no other kind of factory.
        ScriptObject* MakePerson(ScriptMachine& m, EngineState& state, ScriptObject& factory, const Vector& at, const Rotator& turned, bool checks)
        {
            if (m.Use(&factory)->type->id != m.Program().Find(u"Engine.ActorFactoryAI"))
                throw NotWritten("a level script that makes something other than a person");
            ScriptObject* const pawn_class = m.Use(Field<ScriptObject*>(m, factory, u"PawnClass"));
            if (!pawn_class)
                return nullptr;
            if (checks) // 824E0A60: nobody may stand there. Without the check the original asks for no pawns, so that it finds none.
                for (const LineHit& hit : WorldPlaces(m, state, at, { 36.0f, 36.0f, 78.0f }, kTracePawns | kTraceMovers | kTraceLevel | kTraceVolumes | kTraceOthers | kTraceLevelGeometry | kTraceTerrain))
                    if (hit.actor && Is(m, *hit.actor, u"Engine.Pawn"))
                        return nullptr;

            Field<ScriptObject*>(m, factory, u"NewActorClass") = pawn_class; // 824E21D0
            ScriptObject& usual = *m.DefaultObject(pawn_class);
            const bool begun = WorldInfo(state) && Field<bool>(m, *WorldInfo(state), u"bBegunPlay");
            if (begun && (Field<bool>(m, usual, u"bStatic") || Field<bool>(m, usual, u"bNoDelete")))
                return nullptr;
            ScriptObject* const person = MakeActor(m, state, pawn_class, nullptr, {}, at, turned, nullptr, false, nullptr);
            m.Tell(factory, u"PostCreateActor", person);
            if (!person)
                return nullptr;
            if (ScriptObject* const mind_class = m.Use(Field<ScriptObject*>(m, factory, u"ControllerClass")))
                if (ScriptObject* const mind = MakeActor(m, state, mind_class, nullptr, {}, at, turned, nullptr, false, nullptr))
                {
                    m.Tell(*mind, u"SetTeam", Field<int32_t>(m, factory, u"TeamIndex"));
                    m.Tell(*mind, u"Possess", person, false);
                    const std::u16string name = Field<std::u16string>(m, factory, u"PawnName");
                    if (ScriptObject* const known = m.Use(Field<ScriptObject*>(m, *mind, u"PlayerReplicationInfo")); known && !name.empty())
                        m.Tell(*known, u"SetPlayerName", name);
                }
            if (Field<bool>(m, factory, u"bGiveDefaultInventory"))
                if (ScriptObject* const info = m.Use(Field<ScriptObject*>(m, *person, u"WorldInfo")))
                    if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, *info, u"Game")))
                        m.Tell(*game, u"AddDefaultInventory", person);
            const ScriptArray& things = Field<ScriptArray>(m, factory, u"InventoryList");
            for (int32_t i = 0; i < things.count; i++)
                m.Tell(*person, u"CreateInventory", At(things, i), false);
            return person;
        }

        // Function 444, 826DE3A0 and 826DE8F8: who asks for them gets to know the new one
        void TellOfNew(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject* made)
        {
            const bool counts = Is(m, op, u"Engine.SeqAct_ActorFactoryEx");
            std::u16string name = u"Spawned";
            if (counts)
                for (const char digit : " " + std::to_string(Field<int32_t>(m, op, u"SpawnedCount")))
                    name += char16_t(digit);
            for (ScriptObject** const place : Objects(m, state, op, &name))
                *place = made;
            if (!counts)
                Output(m, op, 0).Get<bool>(u"bHasImpulse") = true; // even if it is closed
            else
                Fire(Output(m, op, 0)), FireNamed(m, op, name);
        }

        // One more at the next place that has room
        void MakeNext(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const ScriptArray &points = Field<ScriptArray>(m, op, u"SpawnPoints"), &places = Field<ScriptArray>(m, op, u"SpawnLocations"), &looks = Field<ScriptArray>(m, op, u"SpawnOrientations");
            const bool at_points = points.count > 0, each_looks = places.count == looks.count;
            const int32_t count = at_points ? points.count : places.count;
            int32_t& last = Field<int32_t>(m, op, u"LastSpawnIdx");
            const auto swap = [&](int32_t a, int32_t b) {
                if (a == b)
                    return;
                if (at_points)
                    return std::swap(reinterpret_cast<ScriptObject**>(points.data)[a], reinterpret_cast<ScriptObject**>(points.data)[b]);
                std::swap(reinterpret_cast<Vector*>(places.data)[a], reinterpret_cast<Vector*>(places.data)[b]);
                if (each_looks)
                    std::swap(reinterpret_cast<Vector*>(looks.data)[a], reinterpret_cast<Vector*>(looks.data)[b]);
            };
            if (const uint8_t order = Field<uint8_t>(m, op, u"PointSelection"); count > 1 && order == 2) // the other way round, each time
                for (int32_t i = 0; i < count / 2; i++)
                    swap(i, count - 1 - i);
            else if (count > 1 && order == 1)
            {
                for (int32_t i = 0; i < count; i++)
                    swap(i + int32_t(m.random.Next()) % (count - i), i);
                last = -1;
            }
            ScriptObject* made = nullptr;
            for (int32_t tried = 0, i = last; tried < count && !made; tried++)
            {
                i = i + 1 < count ? i + 1 : 0;
                if (i < 0)
                    throw ScriptError("a place before the first one"); // 826DDE98 reads there
                Vector at;
                Rotator turned{};
                if (at_points)
                {
                    ScriptObject* const point = m.Use(At(points, i));
                    if (!point)
                        continue;
                    at = Field<Vector>(m, *point, u"Location"), turned = Field<Rotator>(m, *point, u"Rotation");
                }
                else
                {
                    at = reinterpret_cast<const Vector*>(places.data)[i];
                    if (looks.count > 0)
                        turned = ToRotator(reinterpret_cast<const Vector*>(looks.data)[each_looks ? i : 0]);
                }
                made = MakePerson(m, state, *m.Use(Field<ScriptObject*>(m, op, u"Factory")), at, turned, Field<bool>(m, op, u"bCheckSpawnCollision"));
                if (!made)
                    continue;
                Field<bool>(m, *made, u"bKillDuringLevelTransition") = true;
                m.Event(*made, u"SpawnedByKismet"); // 826E93C8
                Field<int32_t>(m, op, u"SpawnedCount")++;
                TellOfNew(m, state, op, made);
                last = i;
            }
        }

        // 826DDE98: whether it is done
        bool RunFactory(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
        {
            SwitchFactory(m, op);
            if (!Field<bool>(m, op, u"bEnabled") || !Field<bool>(m, op, u"bIsSpawning") || !Field<ScriptObject*>(m, op, u"Factory")
                || (Field<ScriptArray>(m, op, u"SpawnPoints").count <= 0 && Field<ScriptArray>(m, op, u"SpawnLocations").count <= 0))
                return true;
            float& wait = Field<float>(m, op, u"RemainingDelay");
            if (wait > 0.0f)
                wait -= seconds;
            else
                MakeNext(m, state, op), wait = Field<float>(m, op, u"SpawnDelay");
            return Field<int32_t>(m, op, u"SpawnedCount") >= Field<int32_t>(m, op, u"SpawnCount");
        }
    }

    void ActivateStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x826DDE48: // ActorFactory
            if (!HasImpulse(m, op, 0) || !Field<ScriptObject*>(m, op, u"Factory"))
                return SwitchFactory(m, op);
            Field<bool>(m, op, u"bIsSpawning") = true;
            Field<int32_t>(m, op, u"SpawnedCount") = 0, Field<float>(m, op, u"RemainingDelay") = 0.0f;
            return;
        case 0x826E6718: return FadePicture(m, state, op);
        case 0x825D4920: return StartFilm(m, state, op);
        case 0x826E1658: return PlaySound(m, state, op);
        case 0x826E3918: // LevelStreaming
            return LoadOrDrop(m, state, op, FindPart(m, state, Field<ScriptObject*>(m, op, u"Level"), Field<ScriptName>(m, op, u"LevelName")));
        case 0x826E3AD0: return StreamParts(m, state, op);
        case 0x826E3ED0: // LevelVisibility
            if (ScriptObject* part = FindPart(m, state, Field<ScriptObject*>(m, op, u"Level"), Field<ScriptName>(m, op, u"LevelName")))
            {
                if (HasImpulse(m, op, 0))
                    Field<bool>(m, *part, u"bShouldBeLoaded") = Field<bool>(m, *part, u"bShouldBeVisible") = true;
                else if (HasImpulse(m, op, 1))
                    Field<bool>(m, *part, u"bShouldBeVisible") = false;
                Announce(m, state, *part);
            }
            return;
        case 0x82C0B540: // CompareString
            return FireIf(m, op, Folded(Field<std::u16string>(m, op, u"m_StrA")) == Folded(Field<std::u16string>(m, op, u"m_StrB")) ? 0 : 1);
        case 0x82C0EAA0: return SetWeather(m, state, op);
        case 0x82A46A30: return ActivateCommandSetStep(m, state, op);
        case 0x82C0D638: return StartSpeech(m, state, op);
        case 0x82CDA870:
        case 0x82CDE720: return StartOrders(m, state, op);
        case 0x82CDACB0: return StartOrderForAll(m, state, op);
        default:
            if (!ActivatePuzzleStep(m, state, op, function) && !ActivateTextStep(m, state, op, function) && !ActivateScreenStep(m, state, op, function) && !ActivateSignInStep(m, state, op, function) && !ActivateValueStep(m, state, op, function) && !ActivateLevelStep(m, state, op, function) && !ActivateGameStep(m, state, op, function) && !ActivateSceneStep(m, state, op, function) && !ActivateStatisticStep(m, state, op, function) && !ActivateDiaryStep(m, state, op, function) && !ActivateCollectibleStep(m, state, op, function) && !ActivateSettingStep(m, state, op, function) && !ActivateSmallStep(m, state, op, function))
                Missing(m, op);
        }
    }

    bool UpdateStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x826DDE98: return RunFactory(m, state, op, seconds);
        case 0x826E6A18: return FadeOn(m, op, seconds);
        case 0x825D4CD0: return RunFilm(m, state, op, seconds);
        case 0x826E1B50: // PlaySound
        {
            float& left = Field<float>(m, op, u"SoundDuration");
            if (HasImpulse(m, op, 0))
                PlaySound(m, state, op);
            else if (HasImpulse(m, op, 1))
                StopSound(m, state, op);
            else
                left -= seconds;
            return !(left > 0.0f);
        }
        case 0x826E39F0: return IsSettled(m, state, op, Field<ScriptObject*>(m, op, u"Level"));
        case 0x826E3E68:
        {
            bool all = true;
            EachPart(m, op, [&](const Members& part) { return all = IsSettled(m, state, op, part.Get<ScriptObject*>(u"Level")); });
            return all;
        }
        case 0x826E4188: // LevelVisibility
        {
            ScriptObject* part = Field<ScriptObject*>(m, op, u"Level");
            return !part || Field<bool>(m, *part, u"bIsVisible") == Field<bool>(m, *part, u"bShouldBeVisible");
        }
        case 0x826E41B0: return AreThere(m, state, op);
        case 0x82C0D8F0: return GoOnSpeaking(m, state, op, seconds);
        case 0x82CDA9F0: return FollowOrders(m, op);
        case 0x82CDE728: return FollowInput(m, op);
        case 0x82A505B0: return !Field<bool>(m, op, u"bLatentExecution"); // SignIn
        case 0x82AEE798: return UpdateFilmInLevel(m, state, op, seconds);
        default:
            if (const std::optional<bool> done = UpdatePuzzleStep(m, state, op, function, seconds))
                return *done;
            if (const std::optional<bool> done = UpdateScreenStep(m, op, function, seconds))
                return *done;
            if (const std::optional<bool> done = UpdateValueStep(m, state, op, function, seconds))
                return *done;
            if (const std::optional<bool> done = UpdateLevelStep(m, state, op, function, seconds))
                return *done;
            if (const std::optional<bool> done = UpdateSceneStep(m, state, op, function, seconds))
                return *done;
            if (const std::optional<bool> done = UpdateSmallStep(m, state, op, function, seconds))
                return *done;
            Missing(m, op);
        }
    }

    void DeactivateStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x826E1BE8: return FireIf(m, op, Field<bool>(m, op, u"bStopped") ? 2 : 1); // PlaySound
        case 0x825D4E50: return EndFilm(m, state, op);
        case 0x82CDAB20:
        case 0x82CDE768: return EndOrders(m, op);
        case 0x82A529F0: return DeactivateSignInStep(m, op);
        case 0x82AEE728: return DeactivateFilmInLevel(m, state, op);
        case 0x826DE448: Field<bool>(m, op, u"bIsSpawning") = false; return; // ActorFactory
        default:
            if (!DeactivatePuzzleStep(m, state, op, function) && !DeactivateScreenStep(m, state, op, function) && !DeactivateValueStep(m, op, function) && !DeactivateLevelStep(m, op, function) && !DeactivateSceneStep(m, op, function) && !DeactivateChangeStep(m, op, function))
                Missing(m, op);
        }
    }

    void StopSoundStep(ScriptMachine& m, EngineState& state, ScriptObject& op) { StopSound(m, state, op); }
}
