#include "interface_films.h"

#include "death_screen.h"

#include "level_steps.h"
#include "playback.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <chrono>
#include <string>

namespace Native
{
    using namespace Steps;

    InterfaceFilm::InterfaceFilm() = default;
    InterfaceFilm::~InterfaceFilm() = default;

    namespace
    {
        using Film = std::shared_ptr<InterfaceFilm>;
        using Films = InterfaceFilms::Films;

        ScriptName Key(ScriptName name) { return { name.index, 0 }; } // the original's sets of keys leave the number out
        ScriptObject* OuterOf(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Outer"); }
        uint8_t PriorityOf(ScriptMachine& m, const InterfaceFilm& film) { return Field<uint8_t>(m, *film.owner, u"Priority"); } // function 312

        // 82980A88: over all that have no higher priority
        void Insert(ScriptMachine& m, Films& films, const Film& film)
        {
            std::erase(films, film);
            const uint8_t priority = PriorityOf(m, *film);
            films.insert(std::find_if(films.begin(), films.end(), [&](const Film& one) { return PriorityOf(m, *one) > priority; }), film);
        }

        // 82980BD8
        void Add(ScriptMachine& m, EngineState& state, const Film& film)
        {
            InterfaceFilms& all = FilmsOf(state);
            if (!film || !film->owner)
                return;
            if (!Field<ScriptObject*>(m, *film->owner, u"RenderTexture"))
            {
                constexpr size_t kUsualLayer = 2;
                if (std::find(all.loaded.begin(), all.loaded.end(), film) == all.loaded.end())
                    all.loaded.push_back(film);
                Insert(m, all.open, film), Insert(m, all.layers[kUsualLayer], film);
            }
            else
                Insert(m, all.on_textures, film);
            FocusFilms(m, state);
        }

        // 82980C98
        void AddToLayer(ScriptMachine& m, EngineState& state, const Film& film, uint8_t layer)
        {
            InterfaceFilms& all = FilmsOf(state);
            if (!film || !film->owner)
                return;
            if (Field<ScriptObject*>(m, *film->owner, u"RenderTexture"))
                return Insert(m, all.on_textures, film);
            for (Films& one : all.layers)
                std::erase(one, film);
            Insert(m, all.open, film);
            if (layer >= all.layers.size())
                throw ScriptError("a film in a layer that there is not");
            Insert(m, all.layers[layer], film);
        }

        double TimeFor(ScriptMachine& m, EngineState& state, uint8_t clock)
        {
            constexpr uint8_t kReal = 1;
            return clock != kReal ? Field<float>(m, *WorldInfo(state), u"TimeSeconds") : RealTime(state);
        }

        // 829884F0: over the whole screen, or over a player's part of it
        void Fit(ScriptMachine& m, EngineState& state, const Film& film)
        {
            const std::array<float, 2> screen = FilmsOf(state).screen.value_or(std::array{ 1280.0f, 720.0f });
            film->place = { 0.0f, 0.0f, screen[0], screen[1] };
            if (film->owner && Field<bool>(m, *film->owner, u"bOnlyOwnerFocusable"))
            {
                const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
                const int32_t which = Field<int32_t>(m, *film->owner, u"LocalPlayerOwnerIndex");
                if (which < 0)
                    throw ScriptError("a film of no player");
                if (ScriptObject* const player = which < players.count ? At(players, which) : nullptr)
                {
                    using Two = std::array<float, 2>;
                    const Two from = Field<Two>(m, *player, u"Origin"), size = Field<Two>(m, *player, u"Size");
                    for (size_t i = 0; i < 2; i++)
                        film->place[i] = float(int64_t(from[i] * screen[i])), film->place[i + 2] = float(int64_t(size[i] * screen[i]));
                }
            }
            PlaybackOf(m, state, film).SetView(film->place[2], film->place[3]);
        }

        // 82986DA8. Its scripts wait until time first goes on.
        void Run(ScriptMachine& m, EngineState& state, const Film& film, ScriptObject* texture, bool plays)
        {
            Flash::Playback& play = PlaybackOf(m, state, film);
            film->plays = plays, film->texture = texture, film->active = film->shown = true;
            if (!texture)
            {
                Fit(m, state, film);
                Add(m, state, film);
            }
            else
            {
                film->place = { 0.0f, 0.0f, float(Field<int32_t>(m, *texture, u"SizeX")), float(Field<int32_t>(m, *texture, u"SizeY")) };
                play.SetView(film->place[2], film->place[3]);
                Insert(m, FilmsOf(state).on_textures, film);
            }
            FocusFilms(m, state);
            film->time = TimeFor(m, state, film->clock);
        }

        // 82982378: a film calls the scripts
        Flash::Value CallScripts(ScriptMachine& m, InterfaceFilm& film, const std::u16string& name, std::span<const Flash::Value> values)
        {
            if (!film.owner || !film.speaks)
                return {};
            if (!name.empty() && name[0] == u'_') // 8297E870: for what is bound to the game's data
            {
                if (Field<ScriptArray>(m, *film.owner, u"DataStoreBindings").count)
                    throw NotWritten("a film with data of the game");
                return {};
            }
            ScriptObject* const who = Field<ScriptObject*>(m, *film.owner, u"ExternalInterface");
            const ScriptFunction* const f = who ? m.FindFunction(*m.Use(who), m.NameFrom(name)) : nullptr;
            if (!f)
                return {};
            return CallScript(m, film, *who, *f, values);
        }

        // 82982048: a film asks for something by a name ("fscommand"). Its screen hears that or, without one, events of the level's script.
        void HearCommand(ScriptMachine& m, InterfaceFilm& film, const std::u16string& command, const std::u16string& values)
        {
            if (!film.owner)
                throw NotWritten("a command of a film that nobody plays");
            ScriptObject* const none = nullptr;
            if (ScriptObject* const hears = Steps::Is(m, *film.owner, u"GFxUI.GFxMovie") ? m.Use(Field<ScriptObject*>(m, *film.owner, u"FSCmdHandler")) : nullptr)
            {
                m.AskWith(*hears, u"FSCommand", film.owner, none, command, values);
                return;
            }
            for (const auto* const some : { &m.World().Objects(), &m.World().Made() }) // no level of the game has such an event
                for (const ScriptObject& any : *some)
                    if (ScriptObject& event = const_cast<ScriptObject&>(any); any.type && !any.pending_kill && Steps::Is(m, event, u"GFxUI.GFxEvent_FSCommand") && Field<ScriptObject*>(m, event, u"Movie") == film.info)
                        throw NotWritten("a command of a film for the level's script");
        }

        // 8298F448 with 8298F768 or 8298F828: a part of a film that the scripts may want to know is there, or goes
        Flash::Value TellOfPart(ScriptMachine& m, InterfaceFilm& film, const char16_t* event, Flash::Call& call)
        {
            if (!film.owner || film.owner->pending_kill)
                return {};
            if (Field<ScriptArray>(m, *film.owner, u"WidgetBindings").count)
                throw NotWritten("parts of a film with classes of their own");
            const auto name = [&](size_t i) { return m.NameFrom(call[i].text ? *call[i].text : call.machine.ToText(call[i])); };
            const ScriptName its_name = name(0), its_way = name(1);
            ScriptObject* const part = ThingInFilm(m, film, call[2]);
            if (event == std::u16string_view(u"WidgetInitialized"))
                Field<bool>(m, *film.owner, u"bWidgetsInitializedThisFrame") = true;
            m.AskWith(*film.owner, event, its_name, its_way, part);
            return {};
        }

        void Open(ScriptMachine& m, EngineState& state, const Film& film)
        {
            const auto movie = FilmFile(m, state, film->info);
            if (!movie)
                throw ScriptError("a film without a file");
            InterfaceFilm* const one = film.get();
            Flash::Host host = HostOfFilms(m, state);
            host.call = [&m, one](Flash::Playback&, const std::u16string& name, std::span<const Flash::Value> values) { return CallScripts(m, *one, name, values); };
            host.command = [&m, one](const std::u16string& command, const std::u16string& values) { HearCommand(m, *one, command, values); };
            film->playback = std::make_unique<Flash::Playback>(movie, host, false);
            film->playback->in_use = [one](Flash::Marker& marker) {
                for (const auto& [object, value] : one->things)
                    marker(value);
            };
        }

        // 8298F208 with 82986C78
        Film Load(ScriptMachine& m, EngineState& state, ScriptObject& player)
        {
            if (FilmsOf(state).Of(&player))
                CloseMovie(m, state, player, true);
            ScriptObject* const info = Field<ScriptObject*>(m, player, u"MovieInfo");
            if (!info || !FilmFile(m, state, info))
                return nullptr;
            const Film film = std::make_shared<InterfaceFilm>();
            film->owner = &player, film->info = info;
            film->takes_keys = Field<bool>(m, player, u"bAllowInput"), film->takes_focus = Field<bool>(m, player, u"bAllowFocus"), film->clock = Field<uint8_t>(m, player, u"TimingMode");
            InterfaceFilms& all = FilmsOf(state);
            all.by_player[&player] = film;
            Open(m, state, film);
            if (ScriptObject*& hears = Field<ScriptObject*>(m, player, u"ExternalInterface"); !hears)
                hears = &player;
            if (Field<ScriptArray>(m, player, u"ExternalTextures").count)
                throw NotWritten("a film with pictures from elsewhere");
            const auto keys = [&](const char16_t* list, auto& sets) {
                if (const ScriptArray& names = Field<ScriptArray>(m, player, list); names.count)
                    for (const ScriptName one : std::span(reinterpret_cast<const ScriptName*>(names.data), size_t(names.count)))
                        sets[&player].insert(Key(one));
            };
            keys(u"CaptureKeys", all.captured), keys(u"FocusIgnoreKeys", all.ignored);
            if (Field<ScriptArray>(m, player, u"DataStoreBindings").count) // function 304, 8297DF40
                throw NotWritten("a film with data of the game");
            return film;
        }

        // 8298FB28
        bool StartPlain(ScriptMachine& m, EngineState& state, ScriptObject& player, bool paused)
        {
            ScriptObject* const texture = Field<ScriptObject*>(m, player, u"RenderTexture");
            if (const Film film = FilmsOf(state).Of(&player))
            {
                if (!film->active)
                    Run(m, state, film, texture, !paused);
                return Field<bool>(m, player, u"bMovieIsOpen") = true;
            }
            const Film film = Load(m, state, player);
            if (!film)
                return false;
            Run(m, state, film, texture, true);
            Field<bool>(m, player, u"bMovieIsOpen") = true;
            Flash::Machine& scripts = PlaybackOf(m, state, film).Scripts();
            const auto function = [&](const char16_t* name, Flash::NativeCode code) { scripts.Set(scripts.global, name, scripts.MakeFunction(std::move(code))); };
            InterfaceFilm* const one = film.get(); // it has the functions
            function(u"gfxProcessSound", [&m, one](Flash::Call&) -> Flash::Value { // 8298F8D8
                if (one->owner && Field<ScriptArray>(m, *one->owner, u"SoundThemes").count)
                    throw NotWritten("the sounds of a film");
                return {};
            });
            function(u"CLIK_loadCallback", [&m, one](Flash::Call& call) { return TellOfPart(m, *one, u"WidgetInitialized", call); });
            function(u"CLIK_unloadCallback", [&m, one](Flash::Call& call) { return TellOfPart(m, *one, u"WidgetUnloaded", call); });
            return true;
        }

        // 829A62F0
        bool StartOnScreen(ScriptMachine& m, EngineState& state, ScriptObject& player, bool paused)
        {
            if (!StartPlain(m, state, player, paused))
                return false;
            const Film film = FilmsOf(state).Of(&player);
            if (!film)
                return true;
            Flash::Playback& play = PlaybackOf(m, state, film);
            const uint8_t scale = Field<uint8_t>(m, player, u"ScaleMode"), align = Field<uint8_t>(m, player, u"Align");
            if (scale != uint8_t(Flash::Playback::Fit::ShowAll))
                play.SetFit(Flash::Playback::Fit(scale));
            if (align)
                play.SetAlign(align);
            Flash::Box box = play.Visible();
            if (const auto& screen = FilmsOf(state).screen; screen && state.engine && Field<ScriptObject*>(m, *state.engine, u"GameViewport"))
            {
                // The original leaves out a tenth of the width at each side, but at the top much more: as much as the screen is wider than high goes too.
                constexpr float kPart = 0.1f;
                const float width = box.right - box.left, height = box.bottom - box.top, unit = width / (*screen)[0];
                const float more = ((*screen)[0] - (*screen)[1]) * unit, side = width * kPart, top = MulAdd(height - more, kPart, more * 0.5f);
                box = { side, top, width - side, height - top };
            }
            play.safe = box;
            if (!Field<ScriptObject*>(m, player, u"RenderTexture"))
                AddToLayer(m, state, film, Field<uint8_t>(m, player, u"DepthPriorityGroup"));
            return true;
        }

        // 82A38170
        bool StartOurs(ScriptMachine& m, EngineState& state, ScriptObject& player, bool paused)
        {
            Field<bool>(m, player, u"bClearPressedKeys") = true;
            return StartOnScreen(m, state, player, paused);
        }

        // The clouds behind a film (SHGame.SHMovie) have the name of its class.
        ScriptName ClassName(ScriptMachine& m, const ScriptObject& player)
        {
            const std::u16string cls = m.Program().Path(player.type->id);
            return m.NameFrom(cls.substr(cls.find_last_of(u'.') + 1));
        }
        ScriptObject* CloudsOf(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const person = FirstPlayer(m, state);
            ScriptObject* const clouds = person ? Field<ScriptObject*>(m, *person, u"OnScreenTextManager") : nullptr;
            if (person && !clouds)
                throw ScriptError("a player without clouds over the screen");
            return clouds;
        }

        std::array<CloudPlace, 2> PlaceOf(ScriptMachine& m, EngineState& state, ScriptObject& player, const std::array<float, 4>& edges)
        {
            const Film film = FilmsOf(state).Of(&player);
            const Flash::Box seen = film ? PlaybackOf(m, state, film).Visible() : Flash::Box(); // 82990548
            return OnScreen(m, state, edges, seen.right - seen.left, seen.bottom - seen.top);
        }

        // 82985700
        void Stop(ScriptMachine& m, EngineState& state, const Film& film, bool unload)
        {
            InterfaceFilms& all = FilmsOf(state);
            film->active = false;
            if (std::erase(all.open, film))
                for (Films& layer : all.layers)
                    std::erase(layer, film);
            else
                std::erase(all.on_textures, film);
            if (unload || !film->owner)
                all.closed.push_back(film);
            FocusFilms(m, state);
            if (unload && film->owner)
                all.by_player.erase(film->owner), film->owner = nullptr;
        }

        // 82988670: from the one on top down
        void ChooseFocused(ScriptMachine& m, const Films& films, Films& focused)
        {
            for (size_t i = films.size(); i-- > 0;)
            {
                const Film& film = films[i];
                if (!film->owner || !film->takes_focus)
                    continue;
                const auto gives_way = [&](const Film& present) { return !present || (present->owner && PriorityOf(m, *present) < PriorityOf(m, *film)); };
                if (!Field<bool>(m, *film->owner, u"bOnlyOwnerFocusable"))
                {
                    for (Film& one : focused)
                        if (gives_way(one))
                            one = film;
                }
                else if (const int32_t which = Field<int32_t>(m, *film->owner, u"LocalPlayerOwnerIndex"); which < 0 || size_t(which) >= focused.size())
                    throw ScriptError("a film of no player");
                else if (gives_way(focused[size_t(which)]))
                    focused[size_t(which)] = film;
            }
        }

        // 829926A0 (function 288), 82AEBF80
        void AdvancedBy(ScriptMachine& m, EngineState& state, ScriptObject& player, float seconds)
        {
            if (Is(m, player, u"SHGame.SHDeathScreen")) // 82AECCA8
                TickDeathScreen(m, state, player);
            if (Is(m, player, u"SHGame.SHModalDialog"))
            {
                if (Field<bool>(m, player, u"bCloseAsync"))
                    CloseMovie(m, state, player, true);
                return;
            }
            const ScriptDelegate wanted = Field<ScriptDelegate>(m, player, u"__OnPostAdvance__Delegate");
            ScriptObject* const who = wanted.object ? m.Use(wanted.object) : &player;
            if (wanted.function != ScriptName{} && !who->pending_kill)
            {
                const ScriptFunction* const f = m.FindFunction(*who, wanted.function);
                if (!f || f->parameters.size() != 1 || f->parameters[0]->type != VariableType::Float)
                    throw ScriptError("nobody hears that a film went on");
                m.Event(*who, *f, [&](std::byte* values) { *reinterpret_cast<float*>(values + f->parameters[0]->offset) = seconds; });
            }
            if (bool& made = Field<bool>(m, player, u"bWidgetsInitializedThisFrame"); made)
                m.Event(player, u"PostWidgetInit"), made = false;
        }

        void OpenByStep(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (!state.engine || !Field<ScriptObject*>(m, *state.engine, u"GameViewport"))
                return;
            CallTargets(m, state, op);
            ScriptObject* const movie = Field<ScriptObject*>(m, op, u"Movie");
            ScriptObject* const cls = Field<ScriptObject*>(m, op, u"MoviePlayerClass");
            ScriptObject*& made = Field<ScriptObject*>(m, op, u"MoviePlayer");
            if (movie && cls)
            {
                made = As(m, m.MakeObject(cls->stored, OuterOf(m, op), {}, nullptr), u"GFxUI.GFxMoviePlayer");
                if (!made)
                    throw ScriptError("a step opens a film with something that plays none");
                Field<ScriptObject*>(m, *made, u"MovieInfo") = movie;
            }
            const auto linked = [&](const char16_t* link) { const std::u16string name = link; return Objects(m, state, op, &name); };
            for (ScriptObject** const one : linked(u"Movie Player"))
                *one = made;
            if (!made)
                return FireIf(m, op, 1);
            ScriptObject& player = *made;
            if (const auto hears = linked(u"External Interface"); !hears.empty())
                Field<ScriptObject*>(m, player, u"ExternalInterface") = *hears[0];
            if (const auto owners = linked(u"Player Owner"); !owners.empty())
            {
                ScriptObject* const person = As(m, *owners[0], u"Engine.PlayerController");
                ScriptObject* const local = person ? As(m, Field<ScriptObject*>(m, *person, u"Player"), u"Engine.LocalPlayer") : nullptr;
                const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
                int32_t& which = Field<int32_t>(m, player, u"LocalPlayerOwnerIndex") = -1;
                for (int32_t i = players.count; i-- > 0;)
                    if (At(players, i) == local)
                        which = i;
            }
            for (const char16_t* flag : { u"bEnableGammaCorrection", u"bDisplayWithHudOff", u"bClearBeforeRendering" })
                Field<bool>(m, player, flag) = Field<bool>(m, op, flag);
            Field<uint8_t>(m, player, u"RenderTextureMode") = Field<uint8_t>(m, op, u"RenderTextureMode");
            Field<ScriptObject*>(m, player, u"RenderTexture") = Field<ScriptObject*>(m, op, u"RenderTexture");
            InterfaceFilms& all = FilmsOf(state);
            const ScriptArray &captured = Field<ScriptArray>(m, op, u"CaptureKeys"), &ignored = Field<ScriptArray>(m, op, u"FocusIgnoreKeys");
            const ScriptName *const capture = reinterpret_cast<const ScriptName*>(captured.data), *const ignore = reinterpret_cast<const ScriptName*>(ignored.data);
            for (int32_t i = 0; i < captured.count; i++)
                if (capture[i] != ScriptName{})
                    all.captured[&player].insert(Key(capture[i]));
            for (int32_t i = 0; i < ignored.count; i++)
                if (ignore[i] != ScriptName{})
                    all.ignored[&player].insert(i < captured.count ? Key(capture[i]) : throw ScriptError("a key past the end of the list")); // the original takes the names from the wrong list
            FireIf(m, op, m.AskWith(player, u"Start", Field<bool>(m, op, u"bStartPaused")) ? 0 : 1);
            const bool keys = Field<bool>(m, op, u"bCaptureInput"), focus = Field<bool>(m, op, u"bTakeFocus");
            const Film film = all.Of(&player);
            Field<bool>(m, player, u"bAllowInput") = Field<bool>(m, player, u"bCaptureInput") = keys, Field<bool>(m, player, u"bAllowFocus") = focus;
            if (film)
                film->takes_keys = keys, film->takes_focus = focus;
        }

        void CloseByStep(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            const std::u16string link = u"Movie Player";
            const auto players = Objects(m, state, op, &link);
            ScriptObject*& player = Field<ScriptObject*>(m, op, u"Movie");
            player = players.empty() ? nullptr : As(m, *players[0], u"GFxUI.GFxMoviePlayer");
            if (player)
                CloseMovie(m, state, *player, Field<bool>(m, op, u"bUnload"));
            FireIf(m, op, player ? 0 : 1);
        }
    }

    double RealTime(EngineState& state)
    {
        using namespace std::chrono;
        const InterfaceFilms& all = FilmsOf(state);
        return all.clock ? all.clock() : duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    std::shared_ptr<const Flash::Movie> FilmFile(ScriptMachine& m, EngineState& state, ScriptObject* info)
    {
        if (!info || !m.Use(info)->type || !info->type->by_name.contains({ m.World().Names().Index(u"RawData"), 0 }))
            return nullptr;
        auto& known = FilmsOf(state).movies[info];
        if (const ScriptArray& data = Field<ScriptArray>(m, *info, u"RawData"); !known && data.count)
        {
            const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(data.data), size_t(data.count));
            const auto other = FilmsOf(state).change ? FilmsOf(state).change(bytes) : std::nullopt;
            known = Flash::ReadMovie(other ? std::span<const uint8_t>(*other) : bytes);
        }
        return known;
    }

    std::shared_ptr<const Flash::Movie> OtherFilmFile(ScriptMachine& m, EngineState& state, const std::u16string& file, const std::shared_ptr<const Flash::Movie>& by, ScriptObject** whose)
    {
        constexpr std::u16string_view kPicture = u"img://"; // as AddressOf makes them
        if (file.starts_with(kPicture))
        {
            std::u16string path = file.substr(kPicture.size());
            std::replace(path.begin(), path.end(), u'/', u'.');
            ScriptObject* picture = m.World().Find(path, u"Texture2D");
            if (!picture) // one that was made while the game runs
                picture = As(m, m.World().Find(path), u"Engine.Texture2D");
            if (!picture || !m.Use(picture)->data)
                return nullptr;
            if (whose)
                *whose = picture;
            std::shared_ptr<const Flash::Movie>& known = FilmsOf(state).pictures[picture];
            if (!known)
            {
                Flash::Picture one;
                one.name = one.file = file, one.width = uint16_t(Field<int32_t>(m, *picture, u"SizeX")), one.height = uint16_t(Field<int32_t>(m, *picture, u"SizeY"));
                const auto movie = std::make_shared<Flash::Movie>();
                movie->bounds = { 0, 0, one.width * Flash::kTwips, one.height * Flash::kTwips };
                movie->characters.emplace(uint16_t(1), one), movie->exports.emplace(file, uint16_t(1));
                Flash::Place place;
                place.depth = 1, place.character = uint16_t(1);
                movie->timeline.frames.push_back({ place });
                known = movie;
            }
            return known;
        }
        const auto found = [&](const ScriptObject* one) {
            if (whose)
                *whose = const_cast<ScriptObject*>(one);
        };
        std::u16string name = Folded(file.substr(0, file.find_last_of(u'.')));
        name = name.substr(name.find_last_of(u'/') + 1);
        for (const auto& [info, movie] : FilmsOf(state).movies)
            if (movie == by)
            {
                const std::u16string path = info->path.substr(0, info->path.find_last_of(u'.') + 1) + name;
                ScriptObject* const next = m.World().Find(path);
                if (const auto one = FilmFile(m, state, next))
                    return found(next), one;
                break;
            }
        const std::u16string end = u"." + name;
        for (const ScriptObject& one : m.World().Objects())
            if (one.path.size() > end.size() && Folded(one.path.substr(one.path.size() - end.size())) == end)
                if (const auto movie = FilmFile(m, state, const_cast<ScriptObject*>(&one)))
                    return found(&one), movie;
        return nullptr;
    }

    Flash::Host HostOfFilms(ScriptMachine& m, EngineState& state)
    {
        Flash::Host host;
        host.load = [&m, &state](const std::u16string& file, const std::shared_ptr<const Flash::Movie>& by) { return OtherFilmFile(m, state, file, by); };
        const auto texts = [&m](const char16_t* section) { return m.World().Settings() ? m.World().Settings()->Find(uR"(..\..\SHGame\Localization\INT\GFxUI.int)", section) : nullptr; };
        // "$hydra" stands for the font that the texts name so: "hydra,Normal"
        host.font = [fonts = texts(u"Fonts")](const std::u16string& name, bool, bool) {
            if (name.size() < 2 || name[0] != u'$')
                return std::u16string();
            const std::u16string* const font = fonts ? fonts->Find(name.substr(1)) : nullptr;
            return font ? font->substr(0, font->find(u',')) : name.substr(1);
        };
        if (const auto letters = FilmFile(m, state, m.World().Find(FilmLetters(m))))
            host.fonts.push_back(letters);
        else if (FilmsOf(state).letters)
            host.fonts.push_back(FilmsOf(state).letters);
        host.random = [&random = FilmsOf(state).random] { return std::uniform_real_distribution<>()(random); }; // it has numbers of its own
        return host;
    }

    std::u16string FilmLetters(ScriptMachine& m)
    {
        const SettingsSection* const library = m.World().Settings() ? m.World().Settings()->Find(uR"(..\..\SHGame\Localization\INT\GFxUI.int)", u"FontLib") : nullptr;
        const std::u16string* const which = library ? library->Find(u"FontLib") : nullptr;
        return which ? *which : u"fonts_en.fonts_en";
    }

    InterfaceFilms& FilmsOf(EngineState& state)
    {
        if (!state.films)
            state.films = std::make_shared<InterfaceFilms>();
        return *state.films;
    }

    std::shared_ptr<InterfaceFilm> InterfaceFilms::Of(const ScriptObject* player) const
    {
        const auto it = by_player.find(player);
        return it != by_player.end() ? it->second : nullptr;
    }

    Flash::Playback& PlaybackOf(ScriptMachine& m, EngineState& state, const std::shared_ptr<InterfaceFilm>& film)
    {
        if (film->playback)
            return *film->playback;
        // One that was open before, whose calls the scripts have heard already
        Open(m, state, film);
        film->speaks = false, film->playback->Begin(), film->speaks = true;
        return *film->playback;
    }

    bool StartMovie(ScriptMachine& m, EngineState& state, ScriptObject& player, bool paused)
    {
        if (Is(m, player, u"SHGame.SHDeathScreen")) // 82AECB60
        {
            if (!StartOurs(m, state, player, paused))
                return false;
            BeginDeathScreen(m, state, player);
            return true;
        }
        return (Is(m, player, u"OurGameGFx.OurGFxMovie") ? StartOurs : Is(m, player, u"GFxUI.GFxMovie") ? StartOnScreen : StartPlain)(m, state, player, paused);
    }

    void CloseMovie(ScriptMachine& m, EngineState& state, ScriptObject& player, bool unload)
    {
        const Film film = state.films ? state.films->Of(&player) : nullptr;
        if (!film)
            return;
        InterfaceFilms& all = *state.films;
        if (Field<ScriptObject*>(m, player, u"DataStoreSubscriber"))
            throw NotWritten("a film with data of the game");
        m.Event(player, u"OnClose");
        if (unload)
            std::erase(all.loaded, film);
        m.Event(player, u"OnCleanup");
        Stop(m, state, film, unload);
        Field<bool>(m, player, u"bMovieIsOpen") = false;
        m.Event(player, u"ConditionalClearPause");
        if (!unload)
            return;
        ScriptArray& things = Field<ScriptArray>(m, player, u"ObjectValues");
        for (int32_t i = 0; i < things.count; i++)
            if (ScriptObject* const one = At(things, i); OuterOf(m, *one) == &player)
                film->things.erase(one), RemoveFromArray(ElementOf(m, player, u"ObjectValues"), things, i--, 1);
        Field<int32_t>(m, player, u"LocalPlayerOwnerIndex") = 0;
        MarkGone(m, player);
    }

    void ForgetMovie(ScriptMachine& m, EngineState& state, ScriptObject& player)
    {
        if (!state.films)
            return;
        if (const Film film = state.films->Of(&player))
            std::erase(state.films->loaded, film), Stop(m, state, film, true);
        state.films->captured.erase(&player), state.films->ignored.erase(&player);
    }

    void EndFilms(ScriptMachine& m, EngineState& state)
    {
        InterfaceFilms& all = FilmsOf(state);
        const auto end = [&](const Films& films, bool also_alone) {
            for (size_t i = films.size(); i-- > 0;)
            {
                if (i >= films.size())
                    continue; // one that closed took others with it
                const Film film = films[i];
                if (!film->owner && also_alone)
                    Stop(m, state, film, true);
                else if (film->owner && Field<bool>(m, *film->owner, u"bCloseOnLevelChange"))
                    CloseMovie(m, state, *film->owner, true);
            }
        };
        end(all.open, true), end(all.loaded, false), end(all.on_textures, true); // 829855B0, 82985680
        all.closed.clear();
        constexpr uint8_t kByGame = 0; // GFxTimingMode
        for (Films& layer : all.layers)
            std::erase_if(layer, [&](const Film& film) { return !film->owner || Field<bool>(m, *film->owner, u"bCloseOnLevelChange") || Field<uint8_t>(m, *film->owner, u"TimingMode") == kByGame; });
    }

    void LoseFilm(ScriptMachine& m, EngineState& state, const ScriptObject& player)
    {
        if (const Film film = state.films ? state.films->Of(&player) : nullptr)
            std::erase(state.films->loaded, film), Stop(m, state, film, true);
    }

    void FocusFilms(ScriptMachine& m, EngineState& state)
    {
        InterfaceFilms& all = FilmsOf(state);
        const int32_t players = state.engine ? Field<ScriptArray>(m, *state.engine, u"GamePlayers").count : 0;
        all.focused.resize(std::max(all.focused.size(), size_t(players))); // each has room since the engine told of it: 8298BB78, 829881E8
        if (all.focused.empty())
            return;
        const Films before = all.focused;
        std::fill(all.focused.begin(), all.focused.end(), nullptr);
        ChooseFocused(m, all.open, all.focused), ChooseFocused(m, all.on_textures, all.focused);
        if (before[0] && !all.focused[0]) // nothing is under the mouse any more
            for (size_t i = 0; i < all.open.size(); i++)
                if (const Film film = all.open[i]; film->shown && film->takes_focus)
                    PlaybackOf(m, state, film).MouseChanged(Flash::MouseEvent::Move, -256.0f, -256.0f);
        for (size_t i = 0; i < all.focused.size(); i++)
        {
            if (before[i] == all.focused[i])
                continue;
            if (before[i] && before[i]->owner && !before[i]->owner->pending_kill)
                m.Tell(*before[i]->owner, u"OnFocusLost", int32_t(i));
            if (all.focused[i] && all.focused[i]->owner && !all.focused[i]->owner->pending_kill)
                m.Tell(*all.focused[i]->owner, u"OnFocusGained", int32_t(i));
        }

        // From the one on top down: whether others under a film are to be blurred or hidden
        struct Above { int32_t all = -1; std::vector<int32_t> own; };
        Above blurs{ -1, std::vector<int32_t>(all.focused.size(), -1) }, hides = blurs;
        for (size_t i = all.open.size(); i-- > 0;)
        {
            if (i >= all.open.size())
                throw ScriptError("a film that was closed while others were told that they are under it");
            const Film film = all.open[i];
            if (!film->owner)
                continue;
            ScriptObject& player = *film->owner;
            const int32_t which = Field<int32_t>(m, player, u"LocalPlayerOwnerIndex"), priority = PriorityOf(m, *film);
            if (which < 0 || size_t(which) >= all.focused.size())
                throw ScriptError("a film of no player");
            const auto is_under = [&](const Above& above) { return priority < above.all || priority < above.own[size_t(which)]; };
            m.Tell(player, u"ApplyPriorityEffect", is_under(blurs), is_under(hides));
            const auto raise = [&](Above& above, const char16_t* flag) {
                if (Field<bool>(m, player, flag))
                    above.all = std::max(above.all, priority), above.own[size_t(which)] = std::max(above.own[size_t(which)], priority);
            };
            raise(blurs, u"bBlurLesserMovies"), raise(hides, u"bHideLesserMovies");
        }
    }

    void TickFilms(ScriptMachine& m, EngineState& state)
    {
        if (!state.films)
            return;
        InterfaceFilms& all = *state.films;
        all.closed.clear(); // 82985A80
        const double world = TimeFor(m, state, 0), real = TimeFor(m, state, 1);
        for (Films* const films : { &all.open, &all.on_textures })
            for (size_t i = 0; i < films->size(); i++)
            {
                const Film film = (*films)[i];
                const double before = std::exchange(film->time, film->clock == 1 ? real : world);
                if (!film->plays)
                    continue;
                const float seconds = float(film->time - before);
                PlaybackOf(m, state, film).Advance(seconds);
                if (film->owner)
                    AdvancedBy(m, state, *film->owner, seconds);
            }
    }

    void PauseFilm(EngineState& state, ScriptObject& player, bool paused)
    {
        if (const Film film = FilmsOf(state).Of(&player)) // 82990320
            film->plays = !paused;
    }

    void SetFilmPriority(ScriptMachine& m, EngineState& state, ScriptObject& player, uint8_t priority)
    {
        Field<uint8_t>(m, player, u"Priority") = priority; // 8297E6B0
        const Film film = FilmsOf(state).Of(&player);
        Add(m, state, film);
        if (film && Is(m, player, u"GFxUI.GFxMovie") && !Field<ScriptObject*>(m, player, u"RenderTexture")) // 829A6508
            AddToLayer(m, state, film, Field<uint8_t>(m, player, u"DepthPriorityGroup"));
    }

    void ShowFilm(ScriptMachine& m, EngineState& state, ScriptObject& player, bool shown)
    {
        const Film film = state.films ? state.films->Of(&player) : nullptr;
        if (!film)
            return;
        film->shown = shown;
        if (Is(m, player, u"SHGame.SHMovie")) // function 408, 82ABD7E8: its cloud goes with it
            if (ScriptObject* const clouds = CloudsOf(m, state))
                ShowCloud(m, *clouds, ClassName(m, player), shown);
    }

    void AdvanceFilm(ScriptMachine& m, EngineState& state, ScriptObject& player, float seconds)
    {
        const Film film = FilmsOf(state).Of(&player);
        if (!film)
            return;
        PlaybackOf(m, state, film).Advance(seconds);
        AdvancedBy(m, state, player, seconds);
    }

    std::array<CloudPlace, 2> OnScreen(ScriptMachine& m, EngineState& state, const std::array<float, 4>& edges, float width, float height)
    {
        const auto& screen = FilmsOf(state).screen;
        if (!screen || !state.engine || !Field<ScriptObject*>(m, *state.engine, u"GameViewport"))
            return {};
        const auto [left, top, right, bottom] = edges;
        const float across = 1.0f / width;
        const float whole = (*screen)[1] * (width / (*screen)[0]), down = 1.0f / whole, above = (whole - height) * 0.5f;
        const auto less = [](float a, float b) { return a - b >= 0.0f ? b : a; };
        const auto more = [](float a, float b) { return a - b >= 0.0f ? a : b; };
        return { CloudPlace{ less(left, right) * across, (less(top, bottom) + above) * down }, CloudPlace{ more(left, right) * across, (more(top, bottom) + above) * down } };
    }

    bool FilmShows(const EngineState& state, const ScriptObject& player)
    {
        const Film film = state.films ? state.films->Of(&player) : nullptr;
        return film && film->shown;
    }

    ScriptObject* FocusedPlayer(const EngineState& state, int32_t player)
    {
        const Film film = state.films && player >= 0 && size_t(player) < state.films->focused.size() ? state.films->focused[size_t(player)] : nullptr;
        return film ? film->owner : nullptr;
    }

    // 82990A98
    ScriptObject* ThingInFilm(ScriptMachine& m, InterfaceFilm& film, const Flash::Value& v, DefinitionId kind)
    {
        ScriptObject* const one = m.MakeObject(kind ? kind : m.Program().Find(u"GFxUI.GFxObject"), film.owner, {}, nullptr);
        if (!one)
            throw ScriptError("no object for something in a film");
        film.things[one] = v;
        Append(m, *film.owner, u"ObjectValues", one);
        return one;
    }

    Flash::Value CallScript(ScriptMachine& m, InterfaceFilm& film, ScriptObject& who, const ScriptFunction& f, std::span<const Flash::Value> values)
    {
        const auto fill = [&](std::byte* block) {
            for (size_t i = 0; i < f.parameters.size() && i < values.size(); i++)
                ToScript(m, film, *f.parameters[i], block + f.parameters[i]->offset, values[i]);
        };
        if (!f.result)
            return m.Event(who, f, fill), Flash::Value();
        struct Result
        {
            const ObjectVariable& variable;
            std::vector<std::byte> room;
            std::byte* at;
            explicit Result(const ObjectVariable& v) : variable(v), room(v.element_size + v.alignment)
            {
                void* place = room.data();
                size_t space = room.size();
                at = static_cast<std::byte*>(std::align(v.alignment, v.element_size, place, space));
                ConstructValue(v, at);
            }
            ~Result() { DestroyValue(variable, at); }
        } result(*f.result);
        m.Event(who, f, fill, {}, result.at);
        return FromScript(m, film, *f.result, result.at);
    }

    void ToScript(ScriptMachine& m, InterfaceFilm& film, const ObjectVariable& to, std::byte* value, const Flash::Value& from)
    {
        using Flash::Value;
        const Flash::List* const list = dynamic_cast<const Flash::List*>(from.AsObject());
        if (to.count > 1 && list)
        {
            for (size_t i = 0; i < std::min<size_t>(to.count, list->values.size()); i++)
                ToScript(m, film, to, value + i * to.element_size, list->values[i]);
            return;
        }
        if (from.kind == Value::Bool && to.type == VariableType::Bool)
            *reinterpret_cast<bool*>(value) = from.number != 0;
        else if (from.kind == Value::Number)
        {
            if (to.type == VariableType::Bool)
                *reinterpret_cast<bool*>(value) = from.number > 0;
            else if (to.type == VariableType::Byte)
                *reinterpret_cast<uint8_t*>(value) = uint8_t(int64_t(from.number));
            else if (to.type == VariableType::Int)
                *reinterpret_cast<int32_t*>(value) = from.number >= 2147483647.0 ? INT32_MAX : from.number > -2147483648.0 ? int32_t(from.number) : INT32_MIN;
            else if (to.type == VariableType::Float)
                *reinterpret_cast<float*>(value) = float(from.number);
        }
        else if (to.type == VariableType::String)
            *reinterpret_cast<std::u16string*>(value) = from.IsText() ? *from.text : std::u16string();
        else if (to.type == VariableType::Int && from.IsText())
            *reinterpret_cast<int32_t*>(value) = ParseInt(*from.text);
        else if (to.type == VariableType::Float && from.IsText())
            *reinterpret_cast<float*>(value) = ParseFloat(*from.text);
        else if (to.type == VariableType::Array && list)
        {
            ScriptArray& array = *reinterpret_cast<ScriptArray*>(value);
            ResizeArray(*to.element, array, 0), ResizeArray(*to.element, array, int32_t(list->values.size()));
            for (size_t i = 0; i < list->values.size(); i++)
                ToScript(m, film, *to.element, array.data + i * to.element->element_size, list->values[i]);
        }
        else if (to.type == VariableType::Structure && from.AsObject())
        {
            Flash::Machine& scripts = film.playback->Scripts();
            for (const auto& [name, member] : to.structure->by_name)
                if (const std::u16string text = m.World().Names().Text(name); scripts.Has(from.AsObject(), text))
                    ToScript(m, film, *member, value + member->offset, scripts.Get(from, text));
        }
        else if (to.type == VariableType::Object)
        {
            const auto& definition = std::get<VariableDefinition>(m.Program().Get(to.id).what);
            if (m.Program().IsA(m.Program().Resolve(to.id.package, definition.detail), m.Program().Find(u"GFxUI.GFxObject")))
                *reinterpret_cast<ScriptObject**>(value) = ThingInFilm(m, film, from);
        }
    }

    Flash::Value FromScript(ScriptMachine& m, InterfaceFilm& film, const ObjectVariable& from, const std::byte* value)
    {
        if (from.count > 1)
            throw ScriptError("a fixed array for a film"); // the original never comes to an end with one
        Flash::Machine& scripts = film.playback->Scripts();
        switch (from.type)
        {
        case VariableType::Bool: return *reinterpret_cast<const bool*>(value);
        case VariableType::Byte: return int32_t(*reinterpret_cast<const uint8_t*>(value));
        case VariableType::Int: return *reinterpret_cast<const int32_t*>(value);
        case VariableType::Float: return *reinterpret_cast<const float*>(value);
        case VariableType::String: return *reinterpret_cast<const std::u16string*>(value);
        case VariableType::Interface: return *reinterpret_cast<ScriptObject* const*>(value) != nullptr;
        case VariableType::Array:
        {
            const ScriptArray& array = *reinterpret_cast<const ScriptArray*>(value);
            Flash::List* const list = scripts.MakeList();
            for (int32_t i = 0; i < array.count; i++)
                list->values.push_back(FromScript(m, film, *from.element, array.data + size_t(i) * from.element->element_size));
            return list;
        }
        case VariableType::Structure:
        {
            Flash::Object* const object = scripts.MakeObject();
            for (const ObjectType* type = from.structure; type; type = type->parent)
                for (const ObjectVariable& member : type->variables)
                    scripts.Set(object, m.World().Names().Text(member.name), FromScript(m, film, member, value + member.offset));
            return object;
        }
        case VariableType::Object:
        {
            const auto& definition = std::get<VariableDefinition>(m.Program().Get(from.id).what);
            if (!m.Program().IsA(m.Program().Resolve(from.id.package, definition.detail), m.Program().Find(u"GFxUI.GFxObject")))
                return Flash::Value::Nothing();
            const auto it = film.things.find(*reinterpret_cast<ScriptObject* const*>(value));
            return it != film.things.end() ? it->second : Flash::Value();
        }
        default: return {};
        }
    }

    bool ActivateFilmStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x8298C7B0: OpenByStep(m, state, op); return true;
        case 0x8298CC80: CloseByStep(m, state, op); return true;
        case 0x82AEE668: return ActivateFilmInLevel(m, state, op);
        default: return false;
        }
    }

    void RegisterInterfaceFilms(ScriptMachine& machine, EngineState& state)
    {
        const auto player = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"GFxUI.GFxMoviePlayer.") + name, native); };
        const auto movie = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"GFxUI.GFxMovie.") + name, native); };
        const auto of = [&state](NativeCall& call) { return state.films ? state.films->Of(call.self) : nullptr; };
        machine.Register(u"GFxUI.GFxInteraction.NotifyGameSessionEnded", [&state](NativeCall& call) { // 8298BAE8
            if (state.films)
                EndFilms(call.machine, state);
        });
        machine.Register(u"SHGame.SHViewportClient.OnGameSessionEnded", [](NativeCall&) {});          // VERIFIED_NOOP: function 356 is 82A0BD40 as well
        machine.Register(u"Engine.UIInputConfiguration.NotifyGameSessionEnded", [](NativeCall&) {}); // VERIFIED_NOOP: 82A0BD40 is a bare return
        for (const char16_t* const name : { u"GFxUI.GFxMoviePlayer.Start", u"GFxUI.GFxMovie.Start", u"OurGameGFx.OurGFxMovie.Start", u"SHGame.SHDeathScreen.Start" }) // all of them are 82974D90, which calls function 284
            machine.Register(name, [&state](NativeCall& call) { call.Return(StartMovie(call.machine, state, *call.self, call.Get(0, false))); });
        player(u"Close", [&state](NativeCall& call) { CloseMovie(call.machine, state, *call.self, call.Get(0, true)); });
        player(u"SetPause", [&state](NativeCall& call) { PauseFilm(state, *call.self, call.Get(0, true)); });
        player(u"Advance", [&state](NativeCall& call) {
                AdvanceFilm(call.machine, state, *call.self, call.Get<float>(0));
        });
        player(u"SetTimingMode", [&state, of](NativeCall& call) { // 82990340
            const uint8_t clock = Field<uint8_t>(call.machine, *call.self, u"TimingMode") = call.Get<uint8_t>(0);
            if (const Film film = of(call))
                film->clock = clock, film->time = TimeFor(call.machine, state, clock);
        });
        player(u"SetMovieCanReceiveFocus", [of](NativeCall& call) {
            if (const Film film = of(call))
                film->takes_focus = call.Get<bool>(0);
        });
        player(u"SetMovieCanReceiveInput", [of](NativeCall& call) {
            if (const Film film = of(call))
                film->takes_keys = call.Get<bool>(0);
        });
        player(u"AddCaptureKey", [&state](NativeCall& call) { FilmsOf(state).captured[call.self].insert(Key(call.Get<ScriptName>(0))); });     // 829903A0
        player(u"AddFocusIgnoreKey", [&state](NativeCall& call) { FilmsOf(state).ignored[call.self].insert(Key(call.Get<ScriptName>(0))); }); // 82990408
        player(u"ClearCaptureKeys", [&state](NativeCall& call) { FilmsOf(state).captured.erase(call.self); });
        player(u"ClearFocusIgnoreKeys", [&state](NativeCall& call) { FilmsOf(state).ignored.erase(call.self); });
        player(u"GetVisibleFrameRect", [&state, of](NativeCall& call) { // 82990548
            if (const Film film = of(call))
            {
                const Flash::Box seen = PlaybackOf(call.machine, state, film).Visible();
                call.Get<float>(0) = seen.left, call.Get<float>(1) = seen.top, call.Get<float>(2) = seen.right, call.Get<float>(3) = seen.bottom;
            }
        });
        player(u"SetViewScaleMode", [&state, of](NativeCall& call) {
            if (const Film film = of(call))
                PlaybackOf(call.machine, state, film).SetFit(Flash::Playback::Fit(call.Get<uint8_t>(0)));
        });
        player(u"SetAlignment", [&state, of](NativeCall& call) {
            if (const Film film = of(call))
                PlaybackOf(call.machine, state, film).SetAlign(call.Get<uint8_t>(0));
        });
        player(u"GetGameViewportClient", [&state](NativeCall& call) { call.Return(state.engine ? Field<ScriptObject*>(call.machine, *state.engine, u"GameViewport") : nullptr); });
        movie(u"SetPriority", [&state](NativeCall& call) { SetFilmPriority(call.machine, state, *call.self, call.Get<uint8_t>(0)); });
        movie(u"IsLoaded", [of](NativeCall& call) { call.Return(of(call) != nullptr); });
        movie(u"IsVisible", [&state](NativeCall& call) { call.Return(FilmShows(state, *call.self)); });
        movie(u"SetVisible", [&state](NativeCall& call) { ShowFilm(call.machine, state, *call.self, call.Get<bool>(0)); });
        movie(u"HasFocus", [&state, of](NativeCall& call) { // 829A67F8
            const Film film = of(call);
            call.Return(film && FocusedPlayer(state, Field<int32_t>(call.machine, *call.self, u"LocalPlayerOwnerIndex")) == call.self && film->takes_focus && film->takes_keys);
        });
        const auto cloud = [&machine, &state](const char16_t* name, auto act) {
            machine.Register(std::u16string(u"SHGame.SHMovie.") + name, [&state, act](NativeCall& call) {
                if (ScriptObject* const clouds = CloudsOf(call.machine, state))
                    act(call, *clouds, ClassName(call.machine, *call.self));
            });
        };
        const auto edges = [](NativeCall& call) { return std::array{ call.Get<float>(0), call.Get<float>(1), call.Get<float>(2), call.Get<float>(3) }; };
        cloud(u"CreateCloud", [&state, edges](NativeCall& call, ScriptObject& clouds, ScriptName name) { // 82ABD3D8
            const auto [from, to] = PlaceOf(call.machine, state, *call.self, edges(call));
            if (const float strength = call.Get(4, -1.0f); strength >= 0.0f)
                ChangeCloud(call.machine, clouds, name, from, to, strength, call.Get(5, -1.0f));
            else
                AddCloud(call.machine, state, clouds, name, from, to);
        });
        cloud(u"UpdateCloud", [&state, edges](NativeCall& call, ScriptObject& clouds, ScriptName name) { // 82ABD5F8
            const auto [from, to] = PlaceOf(call.machine, state, *call.self, edges(call));
            const float strength = call.Get<float>(4), time = call.Get<float>(5);
            if (ChangeCloud(call.machine, clouds, name, from, to, strength, time))
                return;
            AddCloud(call.machine, state, clouds, name, from, to), ChangeCloud(call.machine, clouds, name, from, to, strength, time);
        });
        cloud(u"ReleaseCloud", [&state](NativeCall& call, ScriptObject& clouds, ScriptName name) { ReleaseCloud(call.machine, state, clouds, name); }); // 82ABD570
        machine.Register(u"OurGameGFx.OurGFxMovie.FilterKeys", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bFilterKeys")); }); // 82A38180
        machine.Register(u"OurGameGFx.OurGFxMovie.IsFilteredKey", [](NativeCall& call) { // 82A38190
            const ScriptArray& keys = Field<ScriptArray>(call.machine, *call.self, u"KeysToFilter");
            const ScriptName* const all = reinterpret_cast<const ScriptName*>(keys.data);
            call.Return(std::find(all, all + keys.count, call.Get<ScriptName>(0)) != all + keys.count);
        });
        machine.Register(u"OurGameGFx.OurGFxMovie.ClearPressedKeys", [](NativeCall& call) { call.Return(std::exchange(Field<bool>(call.machine, *call.self, u"bClearPressedKeys"), false)); }); // 82A381C8
        RegisterFilmValues(machine, state);
    }
}
