#include "loading.h"

#include "character_parts.h"
#include "components.h"
#include "hands.h"
#include "level_steps.h"
#include "map_marks.h"
#include "newcomers.h"
#include "notices.h"
#include "pickup_places.h"
#include "pushed_things.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "teleport.h"
#include "text.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("loading a game needs something that is not there"); }

        // One of a list of texts or numbers in what was saved. The original does not check whether lists that belong together are as long.
        const std::u16string& TextAt(ScriptMachine& m, ScriptObject& data, const char16_t* list, int32_t i)
        {
            const ScriptArray& all = Field<ScriptArray>(m, data, list);
            return i < all.count ? reinterpret_cast<const std::u16string*>(all.data)[i] : throw ScriptError("a saved game with a list that is too short");
        }
        int32_t NumberAt(ScriptMachine& m, ScriptObject& data, const char16_t* list, int32_t i, std::optional<int32_t> missing = std::nullopt)
        {
            const ScriptArray& all = Field<ScriptArray>(m, data, list);
            if (i < all.count)
                return reinterpret_cast<const int32_t*>(all.data)[i];
            return missing ? *missing : throw ScriptError("a saved game with a list that is too short");
        }
        int32_t Count(ScriptMachine& m, ScriptObject& data, const char16_t* list) { return Field<ScriptArray>(m, data, list).count; }

        // Empties a list and makes it this long again
        ScriptArray& Anew(ScriptMachine& m, ScriptObject& o, const char16_t* list, int32_t count)
        {
            ScriptArray& all = Field<ScriptArray>(m, o, list);
            ResizeArray(ElementOf(m, o, list), all, 0), ResizeArray(ElementOf(m, o, list), all, count);
            return all;
        }

        void LoadEntity(ScriptMachine& m, EngineState& state, ScriptObject& thing, ScriptObject& data) // 82B2C058
        {
            if (Field<bool>(m, thing, u"m_IsEnabled") != Field<bool>(m, data, u"m_IsEnabled"))
                Field<bool>(m, thing, u"m_IsEnabled") ? DisableEntity(m, state, thing) : EnableEntity(m, state, thing);
            if (ScriptObject* const mark = m.Use(Field<ScriptObject*>(m, thing, u"m_MapComponent")))
                Field<bool>(m, *mark, u"bIsExplored") = Field<bool>(m, data, u"m_IsVisibleOnMap");
        }

        // 82B30560: the places at which it can be taken hold of, as they are on its mesh now
        void PlaceHolds(ScriptMachine& m, EngineState& state, ScriptObject& object)
        {
            const ScriptArray& places = Field<ScriptArray>(m, object, u"m_EntryPoints");
            for (int32_t i = 0; i < places.count; i++)
            {
                const Members place = InList(m, object, u"m_EntryPoints", places, i);
                Matrix at = Matrix::FromRotationAndOrigin({}, {});
                SocketOnMesh(m, state, Needed(m.Use(Field<ScriptObject*>(m, object, u"m_SkelMesh"))), m.World().Names().Text(place.Get<ScriptName>(u"m_Name")).c_str(), at);
                place.Get<Vector>(u"m_Pos") = { at.m[3][0], at.m[3][1], at.m[3][2] };
                const Matrix turned = Matrix::FromRotationAndOrigin(at.ToRotator(), {});
                place.Get<Vector>(u"m_Dir") = { turned.m[0][0], turned.m[0][1], turned.m[0][2] };
            }
        }

        // ---- The diary ----

        void OpenAt(ScriptMachine& m, ScriptObject& part, int32_t pages, int32_t page) // 82AE9930: two pages next to each other, as far as there are any
        {
            const int32_t last = (pages - 1) / 2 * 2, left = std::min(std::max(page / 2 * 2, 0), last);
            const ObjectVariable& shown = VariableOf(m, *m.Use(&part)->type, u"VisiblePages");
            for (uint32_t i = 0; i < 3; i++)
                Members(m, *shown.structure, part.data + shown.offset + size_t(i) * shown.element_size).Get<int32_t>(u"PageIdx") = i < 2 ? left + int32_t(i) : -1;
        }

        void LoadMysteries(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82AD3C90
        {
            const int32_t count = Count(m, data, u"Records"), first = Field<int32_t>(m, data, u"FirstPage");
            const ScriptArray& records = Anew(m, part, u"Records", count);
            for (int32_t i = 0; i < count; i++)
            {
                const Members one = InList(m, part, u"Records", records, i);
                const std::u16string& name = TextAt(m, data, u"Records", i);
                one.Get<ScriptName>(u"Identifier") = m.NameFrom(name);
                if (i >= first && i <= first + 1) // 82A3C188: the films of the open pages; the others follow when they are looked at
                {
                    ScriptObject* const film = m.Use(m.World().Find(name));
                    if (!film || !Is(m, *film, u"GFxUI.SwfMovie"))
                        throw NotWritten("loading the film of a mystery");
                    one.Get<ScriptObject*>(u"Renderer") = film;
                }
                ScriptArray& tags = one.Get<ScriptArray>(u"Tags");
                const std::u16string& all = TextAt(m, data, u"Tags", i);
                for (size_t from = 0; from < all.size();) // 82356DD8, without the empty ones
                {
                    const size_t to = std::min(all.find(u',', from), all.size());
                    if (to > from)
                    {
                        ResizeArray(one.ElementOf(u"Tags"), tags, tags.count + 1);
                        reinterpret_cast<ScriptName*>(tags.data)[tags.count - 1] = m.NameFrom(all.substr(from, to - from));
                    }
                    from = to + 1;
                }
            }
            OpenAt(m, part, count, first);
            Field<bool>(m, part, u"bDirty") = true;
        }

        void LoadNotes(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82AC83D0
        {
            const int32_t count = Count(m, data, u"Records");
            OpenAt(m, part, Count(m, part, u"Pages"), Field<int32_t>(m, data, u"FirstPage"));
            const ScriptArray& records = Anew(m, part, u"Records", count);
            for (int32_t i = 0; i < count; i++)
                reinterpret_cast<ScriptName*>(records.data)[i] = m.NameFrom(TextAt(m, data, u"Records", i));
            Field<bool>(m, part, u"bDirty") = true;
        }

        void LoadTips(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82AD2628
        {
            const int32_t count = Count(m, data, u"BriefTexts");
            OpenAt(m, part, Count(m, part, u"Pages"), Field<int32_t>(m, data, u"FirstPage"));
            const ScriptArray& records = Anew(m, part, u"Records", count);
            for (int32_t i = 0; i < count; i++)
            {
                const Members one = InList(m, part, u"Records", records, i);
                one.Get<ScriptName>(u"BriefTextID") = m.NameFrom(TextAt(m, data, u"BriefTexts", i)), one.Get<ScriptName>(u"FullTextID") = m.NameFrom(TextAt(m, data, u"FullTexts", i));
            }
            Field<bool>(m, part, u"bDirty") = true;
        }

        void LoadObjectives(ScriptMachine& m, ScriptObject& part, ScriptObject& data) // 82ACA388
        {
            const int32_t count = Count(m, data, u"Titles");
            OpenAt(m, part, Count(m, part, u"Pages"), Field<int32_t>(m, data, u"FirstPage"));
            const ScriptArray &records = Anew(m, part, u"Records", count), &all = Field<ScriptArray>(m, part, u"Objectives");
            for (int32_t i = 0; i < count; i++)
            {
                const Members one = InList(m, part, u"Records", records, i);
                const ScriptName title = one.Get<ScriptName>(u"TitleId") = m.NameFrom(TextAt(m, data, u"Titles", i));
                one.Get<ScriptName>(u"TextID") = m.NameFrom(TextAt(m, data, u"Texts", i));
                one.Get<uint8_t>(u"LifeSpan") = uint8_t(NumberAt(m, data, u"LifeSpans", i));
                one.Get<int32_t>(u"Count") = NumberAt(m, data, u"Count", i, 0), one.Get<int32_t>(u"MaxCount") = NumberAt(m, data, u"MaxCount", i, 1);
                for (const auto& [flag, list] : { std::pair(u"bEasy", u"Easy"), std::pair(u"bNormal", u"Normal"), std::pair(u"bHard", u"Hard") })
                    one.Get<bool>(flag) = NumberAt(m, data, list, i, 1) & 1;
                const uint8_t now = one.Get<uint8_t>(u"State") = uint8_t(NumberAt(m, data, u"States", i));
                for (int32_t k = 0; k < all.count; k++) // the thing in the level that it is about
                    if (ScriptObject* const thing = m.Use(At(all, k)); thing && Inside(m, *thing, u"Record").Get<ScriptName>(u"TitleId") == title)
                    {
                        if (Field<ScriptObject*>(m, *thing, u"m_MapComponent") && now < 3)
                            Inside(m, *thing, u"Record").Get<uint8_t>(u"State") = now;
                        break;
                    }
            }
            Field<bool>(m, part, u"bDirty") = true;
        }

        // ---- The game itself ----

        void LoadGame(ScriptMachine& m, EngineState& state, ScriptObject& game, ScriptObject& data) // 82B66C40
        {
            const auto named = [&](const std::u16string& path, const char16_t* cls) { return m.Use(FindObject(m, path, Persons::ClassObject(m, m.Program().Find(cls)), false)); };
            Field<int32_t>(m, game, u"TownTravel") = Field<int32_t>(m, data, u"TownTravel");
            Needed(m.Use(Field<ScriptObject*>(m, game, u"SHSpecialEffects")));
            ScriptObject* const pictures = m.Use(PicturesOnScreen(m, state)); // 82C4B528
            if (!pictures)
                return;

            // Function 316 of the pictures, 82A11350: none any more
            Anew(m, *pictures, u"DesiredState", 0);
            Field<bool>(m, *pictures, u"bPostProcessChanged") = true;
            ScriptObject& local = Needed(m.Use(Field<ScriptObject*>(m, *pictures, u"LocalPlayer")));
            Anew(m, local, u"PlayerPostProcessChains", 0), Field<ScriptObject*>(m, local, u"PlayerPostProcess") = nullptr; // function 296, 8269D668
            Anew(m, *pictures, u"MaterialInstances", 0);
            Field<uint8_t>(m, *pictures, u"PprType") = 0;
            const int32_t shown = Count(m, data, u"PostprocessReferences"); // 82A110E0: the last is the one that level scripts show
            for (int32_t i = 0; i + 1 < shown; i++)
                ShowPicture(m, state, *pictures, named(TextAt(m, data, u"PostprocessReferences", i), u"Engine.PostProcessChain"), 1.0f, false, true, 0);
            if (shown < 1)
                throw ScriptError("a saved game without its pictures");
            Field<ScriptObject*>(m, *pictures, u"KismetPostProcessChain") = named(TextAt(m, data, u"PostprocessReferences", shown - 1), u"Engine.PostProcessChain");

            if (const Members music = Inside(m, data, u"MusicTrackInfo"); music.Get<bool>(u"bMusicActive"))
                if (ScriptObject* const cue = named(music.Get<std::u16string>(u"TheSoundCue"), u"Engine.SoundCue"))
                {
                    const Members now = Inside(m, Needed(WorldInfo(state)), u"CurrentMusicTrack");
                    alignas(std::max_align_t) std::array<std::byte, 64> room{};
                    if (now.Type().size > room.size())
                        throw ScriptError("music with more to it than there is");
                    const Members track(m, now.Type(), room.data());
                    track.Get<ScriptObject*>(u"TheSoundCue") = cue;
                    for (const char16_t* name : { u"bAutoPlay", u"bPersistentAcrossLevels" })
                        track.Get<bool>(name) = music.Get<bool>(name);
                    for (const char16_t* name : { u"FadeInTime", u"FadeInVolumeLevel", u"FadeOutTime", u"FadeOutVolumeLevel" })
                        track.Get<float>(name) = music.Get<float>(name);
                    PlayMusic(m, state, track);
                }

            Anew(m, game, u"AmbientSoundInfo", 0);
            const ScriptArray& sounds = Field<ScriptArray>(m, data, u"AmbientSoundInfo");
            for (int32_t i = 0; i < sounds.count; i++)
            {
                const Members one = InList(m, data, u"AmbientSoundInfo", sounds, i);
                const uint8_t kind = one.Get<uint8_t>(u"PlaySoundType");
                if (kind == 2)
                    continue;
                if (kind != 1)
                {
                    m.Warn("a sound of an unknown kind in a saved game");
                    continue;
                }
                ScriptObject *const actor = named(one.Get<std::u16string>(u"TheActor"), u"Engine.Actor"), *const cue = named(one.Get<std::u16string>(u"TheSoundCue"), u"Engine.SoundCue");
                if (ScriptObject* const player = cue ? FirstPlayer(m, state) : nullptr)
                    m.Tell(*player, u"Kismet_ClientPlaySound", cue, actor ? actor : player, one.Get<float>(u"VolumeMultiplier"), one.Get<float>(u"PitchMultiplier"), one.Get<float>(u"FadeInTime"),
                           one.Get<bool>(u"bSuppressSubtitles"), false);
            }
            CopyValue(VariableOf(m, *game.type, u"CurrentPawnClasses"), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, game, u"CurrentPawnClasses")), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, data, u"CurrentPawnClasses")));
            if (ScriptObject* const world = m.Use(Field<ScriptObject*>(m, game, u"WorldState"))) // 82B6A5F0
                m.Tell(*world, u"SwitchWorldType", Field<uint8_t>(m, data, u"WorldType"), 0.0f);
        }

        void LoadPuzzles(ScriptMachine& m, ScriptObject& puzzles, ScriptObject& data) // 82AD5DA0
        {
            const int32_t count = Count(m, data, u"Identifiers");
            const ScriptArray& store = Anew(m, puzzles, u"Store", count);
            for (int32_t i = 0; i < count; i++)
            {
                const Members one = InList(m, puzzles, u"Store", store, i);
                one.Get<std::u16string>(u"Identifier") = TextAt(m, data, u"Identifiers", i), one.Get<std::u16string>(u"Data") = TextAt(m, data, u"Data", i);
            }
        }
    }

    void RegisterLoading(ScriptMachine& machine, EngineState& state)
    {
        // `what` with the thing and the data, if they are of this kind; otherwise the original writes a line to its log
        const auto load = [&](const std::u16string& cls, const char16_t* kind, auto what) {
            machine.Register(u"SHGame." + cls + u".Load", [&state, kind, what](NativeCall& call) {
                ScriptMachine& m = call.machine;
                if (ScriptObject* const data = As(m, m.Use(call.Get<ScriptObject*>(0)), kind))
                    what(m, state, *call.self, *data);
            });
        };
        // These do not look at what they are given
        const auto trust = [&](const std::u16string& cls, const char16_t* kind, auto what) {
            machine.Register(u"SHGame." + cls + u".Load", [&state, kind, what](NativeCall& call) {
                what(call.machine, state, *call.self, Needed(As(call.machine, call.machine.Use(call.Get<ScriptObject*>(0)), kind)));
            });
        };
        // VERIFIED_NOOP: 82A0BD40 is a single blr; 82B1A090 and 82B194D0 only look at what kind of data it is.
        for (const char16_t* name : { u"EntityBase.BeforeLoad", u"HiddenSoundObject.Load", u"SHPawn.AfterLoad", u"SHPickup.Load", u"SHPickup.BeforeLoad", u"ActionPoint.Load", u"TalkPrompt.Load" })
            machine.Register(std::u16string(u"SHGame.") + name, [](NativeCall&) {});
        load(u"ActionPoint2", u"SHGame.ActionPoint2SaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& thing, ScriptObject& data) { // 82B1D0B8
            const int32_t before = std::exchange(Field<int32_t>(m, thing, u"m_ActiveCompIndex"), Field<int32_t>(m, data, u"m_ActiveCompIndex"));
            const ScriptArray& parts = Field<ScriptArray>(m, thing, u"m_CompList");
            for (const int32_t i : { before, Field<int32_t>(m, thing, u"m_ActiveCompIndex") }) // functions 296 and 292 of these parts do nothing: 82A84CA8 for each kind
                if (i != -1 && (i < 0 || i >= parts.count || !At(parts, i)))
                    throw ScriptError("a place for actions without its part");
            LoadEntity(m, s, thing, data);
        });
        load(u"BreakableGlass", u"SHGame.BreakableGlassSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& thing, ScriptObject& data) { // 82B2FD38
            Field<int32_t>(m, thing, u"m_Durability") = Field<int32_t>(m, data, u"m_Durability");
            LoadEntity(m, s, thing, data);
        });
        load(u"PushableObject", u"SHGame.PushableObjectSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& thing, ScriptObject& data) { // 82B311C8
            PutAt(m, s, thing, Field<Vector>(m, data, u"m_Location")), TurnAtOnce(m, s, thing, Field<Rotator>(m, data, u"m_Rotation"));
            PlaceHolds(m, s, thing);
            LoadEntity(m, s, thing, data);
        });
        machine.Register(u"SHGame.SmashableActor.Load", [](NativeCall& call) { // 82B185D8: it looks at them with its next tick
            ScriptMachine& m = call.machine;
            Field<ScriptObject*>(m, *call.self, u"SaveDataTmp") = As(m, m.Use(call.Get<ScriptObject*>(0)), u"SHGame.SmashableActorSaveData");
        });
        trust(u"Mysteries", u"SHGame.MysteriesSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { LoadMysteries(m, part, data); });
        trust(u"Notes", u"SHGame.NotesSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { LoadNotes(m, part, data); });
        trust(u"Tips", u"SHGame.TipsSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { LoadTips(m, part, data); });
        trust(u"Objectives", u"SHGame.ObjectivesSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& part, ScriptObject& data) { LoadObjectives(m, part, data); });
        trust(u"PsychoProfile", u"SHGame.PsychoProfileSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& profile, ScriptObject& data) { // 82BF9A38; function 292 only answers
            const Members table = Inside(m, profile, u"TheTable");
            CopyValue(VariableOf(m, *data.type, u"Profile"), reinterpret_cast<std::byte*>(&table.Get<ScriptArray>(u"Profile")), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, data, u"Profile")));
        });
        trust(u"PuzzleManager", u"SHGame.PuzzleSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& puzzles, ScriptObject& data) { LoadPuzzles(m, puzzles, data); });
        load(u"RichPresenceManager", u"SHGame.RichPresenceManagerSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& says, ScriptObject& data) { // 82B9DB38
            Field<int32_t>(m, says, u"m_LocationVal") = Field<int32_t>(m, data, u"m_Location"), Field<int32_t>(m, says, u"m_ActivityVal") = Field<int32_t>(m, data, u"m_Activity");
            Field<float>(m, says, u"m_ActivityTime") = Field<float>(m, data, u"m_ActivityTime");
            TellFriends(m, s, says);
        });
        load(u"SeqAct_AIPawnFactory", u"SHGame.AIPawnFactorySaveData", [](ScriptMachine& m, EngineState&, ScriptObject& op, ScriptObject& data) { // 82C72A20
            Field<bool>(m, op, u"m_Spawned") = Field<bool>(m, data, u"m_Spawned");
        });
        load(u"SHDamageVolume", u"SHGame.SHDamageVolumeSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& area, ScriptObject& data) { // 82C3FBF8
            Field<bool>(m, area, u"m_Enabled") = Field<bool>(m, data, u"m_Enabled"), Field<int32_t>(m, area, u"m_DmgAccum") = Field<int32_t>(m, data, u"m_DmgAccum");
        });
        load(u"SHPickupFactory", u"SHGame.SHPickupFactorySaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& place, ScriptObject& data) { LoadPlace(m, s, place, data); });
        machine.Register(u"SHGame.SHInventoryManager.BeforeLoad", [&state](NativeCall& call) { EmptyBag(call.machine, state, *call.self); });
        machine.Register(u"SHGame.SHInventoryManager.Load", [&state](NativeCall& call) { FillBag(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); });
        machine.Register(u"SHGame.SHInventoryController.Load", [&state](NativeCall& call) { FillHands(call.machine, state, *call.self, call.machine.Use(call.Get<ScriptObject*>(0))); });
        trust(u"SHPawn", u"SHGame.SHPawnSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& person, ScriptObject& data) {
            LoadPerson(m, s, person, data);
            if (!Is(m, person, u"SHGame.SHPawnMinerBase") || Field<uint8_t>(m, data, u"InitialState") != 1) // 82C27B40
                return;
            constexpr float kReach = 5000.0f;
            constexpr uint32_t kWhat = 9438 | 1024;
            const Vector at = Field<Vector>(m, person, u"Location");
            if (!WorldHits(m, s, &person, at, { at.x, at.y, at.z + kReach }, {}, kWhat).empty())
                throw NotWritten("somebody who hangs from the ceiling in a saved game"); // it does MinerActionJumpUp there
        });
        trust(u"SHPawnCharlesBase", u"SHGame.SHPawnSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& person, ScriptObject& data) { LoadPerson(m, s, person, data); }); // 82C24930
        trust(u"SHGameInfo", u"SHGame.SHGameInfoSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& game, ScriptObject& data) { LoadGame(m, s, game, data); });
        machine.Register(u"SHGame.SHMap.Load", [&state](NativeCall& call) { // 82ACD7D8
            ScriptMachine& m = call.machine;
            if (ScriptObject* const game = GameOf(m, state))
                if (ScriptObject* const maps = m.Use(Field<ScriptObject*>(m, *game, u"MapWorker")))
                    LoadMaps(m, state, *maps, Needed(As(m, m.Use(call.Get<ScriptObject*>(0)), u"SHGame.SHMapSaveData")));
        });
        trust(u"SHMapWorker", u"SHGame.SHMapSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& maps, ScriptObject& data) { LoadMaps(m, s, maps, data); });
        machine.Register(u"SHGame.Radio.BeforeLoad", [](NativeCall& call) { // 82B2F380: silence
            ScriptMachine& m = call.machine;
            ScriptObject& radio = *call.self;
            for (const char16_t* track : { u"CurrentTrack", u"LastTrack" })
                if (Inside(m, radio, track).Get<ScriptArray>(u"AudioComponents").count > 0)
                    throw NotWritten("stopping a radio");
            Field<bool>(m, radio, u"bSubtitlesVisible") = Field<bool>(m, radio, u"bIsTurnedOn") = false;
            Field<uint8_t>(m, radio, u"InternalState") = 0, Field<int32_t>(m, radio, u"CurrentTrackIndex") = -1, Field<float>(m, radio, u"FadeTime") = 0.0f;
        });
        load(u"Radio", u"SHGame.RadioSaveData", [](ScriptMachine& m, EngineState& s, ScriptObject& radio, ScriptObject& data) { // 82B2F3E8
            Field<int32_t>(m, radio, u"CurrentTrackListIndex") = Field<int32_t>(m, data, u"CurrentTrackListIndex");
            if (const uint8_t was = Field<uint8_t>(m, data, u"InternalState"); was >= 1 && was <= 4)
                throw NotWritten("a radio that plays in a saved game");
            LoadEntity(m, s, radio, data);
        });
        load(u"SHTriggerVolume", u"SHGame.SHTriggerVolumeSaveData", [](ScriptMachine& m, EngineState&, ScriptObject& area, ScriptObject& data) { // 82C3D280
            Field<bool>(m, area, u"m_Enabled") = Field<bool>(m, data, u"m_Enabled");
        });
    }
}
