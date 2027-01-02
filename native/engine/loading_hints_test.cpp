// What the loading screen says (loading_hints.h), and the films over the whole screen (full_screen_films.h), with made-up texts and films and no game data.
// The comparison of the hints with the original is native/parity/loading_hints_parity.inl.

#include "loading_hints.h"

#include "film_words.h"
#include "full_screen_films.h"
#include "interface_films.h"
#include "loading_screens.h"
#include "mind_world.h"
#include "player_settings.h"
#include "settings_files.h"

#include <algorithm>

namespace
{
    using namespace MindTest;
    using Texts = std::vector<std::u16string>;
    bool Near(float a, float b) { return std::abs(a - b) < 1e-3f; }

    struct Test : MindWorld
    {
        ScriptObject* lines = nullptr;
        SettingsFiles settings;
        std::vector<std::string> said;
        int played_out = 0;

        void Line(const char16_t* token, const char16_t* text, std::initializer_list<const char16_t*> tags = {})
        {
            const Members line = More(*lines, u"Chunks");
            line.Get<ScriptName>(u"Token") = Name(token), line.Get<std::u16string>(u"Text") = text;
            ScriptArray& all = line.Get<ScriptArray>(u"Tags");
            ResizeArray(*VariableOf(machine, line.Type(), u"Tags").element, all, int32_t(tags.size()));
            std::ranges::transform(tags, reinterpret_cast<ScriptName*>(all.data), [&](const char16_t* tag) { return Name(tag); });
        }
        void File(const char16_t* name)
        {
            ScriptObject& file = Make(u"SHGame.LocalizedPackageInfo");
            lines = &Make(u"SHGame.LocalizationTable"), In(file, u"mLocalizationTable") = lines, state.texts.emplace_back(name, &file);
        }

        void Chosen()
        {
            std::vector<int32_t> numbers;
            size_t next = 0;
            const auto choose = [&](const LoadingHints& hints, std::vector<int32_t> given) {
                numbers = std::move(given), next = 0;
                const std::u16string one = hints.Choose([&] { return numbers.at(next++); });
                return next == numbers.size() ? one : u"too few numbers";
            };
            const LoadingHints all{ { u"S0", u"S1" }, { u"R0", u"R1" }, { u"U0", u"U1", u"U2" }, { u"C" }, { u"A" } };
            Expect(choose(all, { 111, 3 }) == u"S1", "mostly one about the monster that kills the player");
            Expect(choose(all, { 110, 201, 5 }) == u"R1" && choose(all, { 110, 202, 5 }) == u"U2", "otherwise seldom a rare one");
            LoadingHints some = all;
            some.special.clear();
            Expect(choose(some, { 99, 50, 4 }) == u"U1", "one of the usual ones without such a monster");
            some.usual.clear();
            Expect(choose(some, { 99, 50, 0 }) == u"C", "those of the chapter when there are none");
            some.of_chapter.clear();
            Expect(choose(some, { 99, 50, 0 }) == u"A", "or those for all");
            Expect(choose({}, { 99, 50 }).empty(), "or nothing");
        }

        void Looked()
        {
            Expect(ChapterOfHints(machine, state) == u"common", "another engine knows no chapters");
            state.engine = &Make(u"OurEngine.OurEngine");
            Put(*state.engine, u"GamePlayers", { At(*engine, u"GamePlayers") });
            Expect(ChapterOfHints(machine, state) == u"common", "nor does a map without one");
            const Members address = Inside(machine, *state.engine, u"LastURL");
            ScriptArray& options = address.Get<ScriptArray>(u"Op");
            ResizeArray(*VariableOf(machine, address.Type(), u"Op").element, options, 1);
            *reinterpret_cast<std::u16string*>(options.data) = u"Chapter=04_docks_night";
            Expect(ChapterOfHints(machine, state) == u"04_docks_night", "the chapter of the last address");

            File(u"LOC_Help");
            Line(u"loading.1", u"Anywhere"), Line(u"loading.2", u"Here", { u"Map_Docks" }), Line(u"loading.3", u"There", { u"map_town" }), Line(u"loading.4", u"Seldom", { u"RARE" });
            Line(u"loading.5", u"Dolls", { u"Monster_Doll" }), Line(u"loading.6", u"Bats there", { u"monster_bat", u"map_town" }), Line(u"loading.8", u"After a gap");
            Line(u"loading.04_docks_night.1", u"Night"), Line(u"loading.04_docks_night.2", u""), Line(u"loading.04_docks_night.3", u"Fog"), Line(u"loading.common.1", u"Always");
            LoadingHints hints = HintsFor(machine, state, u"04_docks_night", u"shdoll");
            Expect(hints.usual == Texts{ u"Anywhere", u"Here" } && hints.rare == Texts{ u"Seldom" } && hints.special == Texts{ u"Dolls" }, "the hints that fit the chapter and the monster");
            Expect(hints.of_chapter == Texts{ u"Night", u"Fog" } && hints.for_all == Texts{ u"Always" }, "those of the chapter, and those for all");
            hints = HintsFor(machine, state, u"00_town", u"shbat");
            Expect(hints.usual == Texts{ u"Anywhere", u"There" } && hints.special == Texts{ u"Bats there" } && hints.of_chapter.empty(), "others elsewhere");
            Expect(HintsFor(machine, state, u"", u"").special.empty() && HintsFor(machine, state, u"", u"").usual == Texts{ u"Anywhere" }, "without a chapter and a monster only what fits always");

            File(u"LOC_General"), Line(u"loading", u"Loading now"), Line(u"saving", u"Saves");
            Expect(LoadingWord(machine, state) == u"Loading now", "it loads");
            state.turn.save_shows = 1;
            Expect(LoadingWord(machine, state) == u"Saves", "or saves, as long as that is shown");
            state.turn.save_shows = 0;
            ScriptObject& saves = Make(u"SHGame.SHGameSaveMgr");
            state.subsystems.push_back(&saves), Yes(saves, u"SaveInProgress") = true;
            Expect(LoadingWord(machine, state) == u"Saves", "or while it does");
            Yes(saves, u"SaveInProgress") = false;
        }

        // ---- The films ----

        // A triangle as far to the right as the hint is long, and as far down as the word, each in tens of pixels
        static TestFilm::Bytes Film()
        {
            using namespace TestFilm;
            const auto call = [](const char* asked, const char* how) { return CallM(Dot(Dot(V("flash"), "external"), "ExternalInterface"), "call", { K(how), K(asked) }); };
            const Bytes asks = Runs(SetV("hint", call("%loading_hint%", "Translate")) + SetV("word", call("%LOADING_TEXT%", "translate")) + SetV("no", call("%loading_hint%", "Other")) + SetV("none", call("%else%", "Translate")) +
                                    SetM(V("this"), "_x", Two(0x0C, K(10), Dot(V("hint"), "length"))) + SetM(V("this"), "_y", Two(0x0C, K(10), Dot(V("word"), "length"))) +
                                    If(Two(0x49, V("no"), K("x")), SetM(V("this"), "_x", K(900))) + If(Two(0x49, V("none"), K("x")), SetM(V("this"), "_x", K(900))));
            return TestFilm::File(Triangle(1) + ClipOf(2, 2, PlaceNew(1, 1, nullptr, 0, 0) + asks + kShow + asks + kShow) + PlaceNew(1, 2, "clip", 0, 0) + kShow);
        }
        ScriptObject& Movie(const char16_t* path, const TestFilm::Bytes& bytes)
        {
            ScriptObject& info = *world.Create(program.Find(u"GFxUI.SwfMovie"), path);
            ResizeArray(ElementOf(machine, info, u"RawData"), List(info, u"RawData"), int32_t(bytes.size()));
            std::ranges::copy(bytes, reinterpret_cast<uint8_t*>(List(info, u"RawData").data));
            return info;
        }
        static std::array<float, 2> Corner(FullScreenFilms& films) // the leftmost and topmost place that is painted
        {
            std::array<float, 2> size{}, least{ 1e9f, 1e9f };
            for (const Flash::Command& one : films.Picture(size))
                for (const Flash::Corner& corner : one.corners)
                    least = { std::min(least[0], corner.x), std::min(least[1], corner.y) };
            return size == std::array{ 640.0f, 360.0f } ? least : std::array{ -1.0f, -1.0f };
        }

        void Shown()
        {
            auto& asks = state.loading_films;
            FullScreenFilms none(machine, state);
            none.Prepare([](const std::string&) {});
            Expect(!asks.show && !none.Shows(), "without settings there are no films");
            world.UseSettings(&settings);
            SettingsSection& about = settings.Make(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie");
            about.Add(u"bForceNoMovies", u"TRUE"), none.Prepare([](const std::string&) {});
            Expect(!asks.show, "nor when the settings want none");
            about = {};

            using namespace TestFilm;
            Bytes other; // something out of the file of another film
            Word(other, "Library.swf"), other = other + Bytes{ 1, 0 }, TestFilm::Two(other, 1), TestFilm::Two(other, 7), Word(other, "Lamp");
            Movie(u"loader.Main", Film()), Movie(u"loader.library", TestFilm::File(kShow)), Movie(u"more.Other", TestFilm::File(Tag(71, other) + kShow)), Movie(u"more.library", TestFilm::File(kShow));
            about.Add(u"NamedMovies", uR"((Name="Common", Resource="loader.Main"))"), about.Add(u"NamedMovies", uR"((name="Video",resource="mov://a\b.wmv"))"), about.Add(u"NamedMovies", uR"((Name="Gone", Resource="loader.Gone"))");
            about.Add(u"NamedMovies", uR"((Name="Other", Resource="more.Other"))"), about.Add(u"NamedMovies", uR"((Name="Broken", Resource="loader.Main)"), about.Add(u"NamedMovies", u"Nothing");
            about.Add(u"SkipKeys", u"Gamepad_A"), about.Add(u"bShouldStopMovieAtEndOfLoadMap", u"TRUE");

            // A picture of the game as a film: what "img://..." asks for
            ScriptObject& disc = *world.Create(program.Find(u"Engine.Texture2D"), u"loader.Disc");
            Field<int32_t>(machine, disc, u"SizeX") = 64, Field<int32_t>(machine, disc, u"SizeY") = 32;
            ScriptObject* whose = nullptr;
            const auto picture = OtherFilmFile(machine, state, u"img://loader/Disc", nullptr, &whose);
            const Flash::Picture* const sheet = picture ? picture->As<Flash::Picture>(1) : nullptr;
            Expect(sheet && sheet->width == 64 && sheet->height == 32 && whose == &disc && picture->exports.contains(u"img://loader/Disc") && picture->timeline.frames.size() == 1, "a picture of the game is a film with this picture");
            Expect(OtherFilmFile(machine, state, u"img://loader/Disc", nullptr) == picture && !OtherFilmFile(machine, state, u"img://loader/Main", nullptr), "always the same one, and only for pictures");

            FullScreenFilms films(machine, state);
            films.Prepare([&](const std::string& what) { said.push_back(what); });
            Expect(std::ranges::count(said, "there is no film loader.Gone") == 1, "a film that is missing is told of");
            Expect(films.Movies().size() == 3 && films.Movies()[0].path == u"loader.Main" && films.Movies()[1].path == u"more.Other" && films.Movies()[2].path == u"more.library", "the films, with those that they take things from");
            films.Tick(0.1f), films.Go(0.1f);
            std::array<float, 2> size{};
            Expect(!films.Shows() && !asks.plays() && films.Picture(size).empty() && !asks.stop(0, false, true), "none plays");
            Expect(!asks.show(u"Nobody") && !asks.show(u"Gone") && !asks.show(u"Broken"), "what nobody knows doesn't either");
            said.clear();
            Expect(!asks.show(u"VIDEO") && said == std::vector<std::string>{ R"(not shown: mov://a\b.wmv: nobody here decodes videos)" }, "without somebody who decodes it there is no video");

            ResizeArray(ElementOf(machine, *lines, u"Chunks"), List(*lines, u"Chunks"), 0), File(u"LOC_Help"), Line(u"loading.1", u"Seven l"), File(u"LOC_General"), Line(u"loading", u"Load"), Line(u"saving", u"Saving");
            std::erase_if(state.texts, [&](const auto& one) { return List(*In(*one.second, u"mLocalizationTable"), u"Chunks").count != 1 && List(*In(*one.second, u"mLocalizationTable"), u"Chunks").count != 2; });
            Expect(asks.show(u"common") && films.Shows() && asks.plays(), "one plays");
            films.Go(0.1f);
            Expect(Corner(films) == std::array{ 70.0f, 40.0f }, "it asks for a hint and the word, and for nothing else");
            state.turn.save_shows = 1, films.Go(0.1f);
            Expect(Corner(films)[1] == 40, "the word changes only with a turn of the game");
            films.Tick(0.1f), films.Go(0.1f), state.turn.save_shows = 0;
            Expect(Corner(films)[1] == 60, "and then does");
            Expect(asks.show(u"Common") && Corner(films)[1] == 60 && asks.show(u"Nobody") && asks.show(u"Video") && asks.show(u"Gone"), "another that is asked for changes nothing");

            asks.halt(), asks.halt(), films.Go(0.1f);
            const bool hidden = !films.Shows() && asks.plays() && films.Picture(size).empty();
            asks.go_on();
            const bool still = !films.Shows();
            asks.go_on(), asks.go_on();
            Expect(hidden && still && films.Shows(), "it can be halted");

            Expect(asks.stop(0.25f, false, false), "it ends after some time");
            films.Tick(0.2f);
            const bool shows = films.Shows();
            films.Tick(0.1f);
            Expect(shows && !films.Shows() && asks.plays(), "when it is gone, but counts until the next turn");
            films.Tick(0.1f);
            Expect(!asks.plays() && !asks.stop(0, false, true), "and then no more");

            asks.show(u"Common"), asks.stop(5, false, true);
            Expect(!films.Shows() && asks.show(u"Common") && films.Shows(), "one that ends at once, and another at the same time");

            asks.game_is_ready();
            Expect(films.Shows(), "it doesn't wait for the game");
            EndLoadingScreen(machine, state);
            Expect(films.Shows(), "after a map is loaded it goes on");
            asks.game_is_ready();
            Expect(!films.Shows(), "until the game is ready");
            films.Tick(0.1f);

            const ScriptName key = Name(u"Gamepad_A");
            Expect(!asks.key(key, true), "no film is there to end");
            asks.show(u"Common");
            Expect(!asks.key(key, true) && films.Shows(), "a loading screen can't be skipped");
            asks.stop(0, false, true), films.Tick(0.1f), asks.play(u"Common", false, 0, true);
            Expect(!asks.key(Name(u"Gamepad_B"), true) && !asks.key(key, false) && films.Shows() && asks.key(key, true) && !films.Shows(), "another can, with the right key");
            films.Tick(0.1f), asks.under_menu(true);

            about = {}, asks.show(u"Common"), EndLoadingScreen(machine, state), asks.game_is_ready();
            Expect(films.Shows(), "the settings can want it to stay");
            asks.break_off = nullptr, EndLoadingScreen(machine, state);
        }

        // ---- The videos ----

        struct Tape // what happened to all videos of a test
        {
            int opened = 0, there = 0, halted = 0;
            bool breaks = false;
            std::u16string file;
        };
        struct Video final : FilmVideo // four pictures of a second in each
        {
            explicit Video(Tape& tape) : tape(tape) { tape.opened++, tape.there++; }
            ~Video() override { tape.there--; }
            void Go(float seconds) override
            {
                time += seconds;
                picture.number = std::min<uint64_t>(4, uint64_t(time) + 1), picture.seconds = double(picture.number - 1), picture.width = 16, picture.height = 8;
            }
            void Halt(bool halted) override { tape.halted = halted; }
            bool Over() const override { return time >= 4; }
            const Picture* Now() const override { return picture.number ? &picture : nullptr; }
            Tape& tape;
            float time = 0;
            Picture picture;
        };

        // The words of a video with a font of four letters: A and B, a space and, for any other, a box
        void Letters(const std::u16string& language)
        {
            const auto within = [&](const std::u16string& name, const char16_t* kind) -> ScriptObject& { return *world.Create(program.Find(kind), u"SubtitleResources." + name); };
            ScriptObject &font = within(language == u"JPN" ? u"SubtitleFont_Unicode_jpn" : u"SubtitleFont_Unicode", u"Engine.Font"), &page = within(u"Page" + language, u"Engine.Texture2D");
            Of<int32_t>(page, u"SizeX") = 128, Of<int32_t>(page, u"SizeY") = 64, Put(font, u"Textures", { &page });
            for (int32_t i = 0; i < 128; i++)
            {
                const Members one = More(font, u"Characters");
                const bool letter = i == 'A' || i == 'B' || i == 127;
                one.Get<int32_t>(u"StartU") = i == 'B' ? 32 : 0, one.Get<int32_t>(u"StartV") = 16;
                one.Get<int32_t>(u"USize") = letter || i == ' ' ? 20 : 0, one.Get<int32_t>(u"VSize") = letter ? 40 : i == ' ' ? 1 : 0, one.Get<int32_t>(u"VerticalOffset") = letter ? 10 : 0;
            }
            Of<int32_t>(font, u"Kerning") = -2, Inside(machine, font, u"ImportOptions").Get<float>(u"Height") = 24;
            ScriptObject& words = within(language + u"Talk", u"OurEngine.SubtitlesResourceObject");
            const auto line = [&](const char16_t* text, float from, float to) {
                const Members one = More(words, u"Records");
                one.Get<std::u16string>(u"Text") = text, one.Get<float>(u"StartTime") = from, one.Get<float>(u"EndTime") = to;
            };
            line(u"A B\n\nAA", 1, 2), line(u"?", 3.5f, 4);
        }

        void Videos()
        {
            auto& asks = state.loading_films;
            settings = {};
            SettingsSection& about = settings.Make(SettingsFiles::FileFor(u"Engine"), u"FullScreenMovie");
            about.Add(u"NamedMovies", uR"((Name="Common", Resource="loader.Main"))"), about.Add(u"NamedMovies", uR"((Name="Talk", Resource="mov://..\Movies\Talk.wmv"))"), about.Add(u"NamedMovies", uR"((Name="Mute", Resource="mov://Mute.wmv"))");
            about.Add(u"SkipKeys", u"Gamepad_A");
            Letters(u"INT");
            Tape tape;
            FullScreenFilms films(machine, state);
            said.clear(), films.Prepare([&](const std::string& what) { said.push_back(what); });
            Expect(films.Movies().size() == 2 && films.Movies()[1].path == u"SubtitleResources.SubtitleFont_Unicode.Pictures", "the font of the videos is painted like a film");
            films.open_video = [&](const std::u16string& file, std::string& why) -> std::unique_ptr<FilmVideo> {
                tape.file = file, why = "torn";
                return tape.breaks ? nullptr : std::make_unique<Video>(tape);
            };
            uint64_t number = 0;
            float power = 0;
            size_t words = 0;
            const auto shown = [&] {
                number = 0, words = 0;
                return films.Video([&](const FilmVideo::Picture& picture, float with, const std::vector<Flash::Command>& over) { number = picture.number, power = with, words = over.size(); });
            };
            const auto go = [&](float seconds) { films.Go(seconds), films.Tick(seconds); };
            std::array<float, 2> size{};

            tape.breaks = true;
            Expect(!asks.play(u"Talk", false, 0, false) && said == std::vector<std::string>{ R"(not shown: mov://..\Movies\Talk.wmv: torn)" }, "a file that can't be read");
            tape.breaks = false;
            Expect(!shown() && asks.play(u"Talk", false, 0, false) && tape.file == uR"(Movies\Talk.wmv)" && films.Shows() && shown() && number == 0, "a video begins without a picture");
            go(0.5f);
            Expect(shown() && number == 1 && Near(power, 2.1f / 2.2f) && words == 0 && films.Picture(size).empty(), "then it has one");
            state.gamma = 2.1f, go(1);
            Expect(shown() && number == 2 && Near(power, 1.0f), "for the gamma that the player wants");
            Expect(asks.play(u"Talk", false, 0, false) && asks.play(u"Mute", false, 0, false) && asks.play(u"Common", false, 0, false) && tape.opened == 1, "another video waits for its end");
            asks.stop(0, false, true), films.Tick(0.1f);
            Expect(!shown() && !asks.plays() && tape.there == 0, "it ends at once");

            asks.play(u"Talk", false, 2, false), go(1.5f);
            Expect(shown() && number == 0, "pictures at its beginning can be left out"), go(1);
            Expect(shown() && number == 3, "those after them are shown");
            asks.halt(), films.Go(1), films.Tick(1);
            Expect(!shown() && tape.halted && !films.Shows(), "it is halted"), asks.go_on();
            Expect(shown() && !tape.halted && number == 3, "and goes on where it was");
            films.Go(2);
            Expect(films.Shows(), "at its end it waits for the turn of the game");
            films.Go(1), films.Tick(0.1f);
            const bool gone = !films.Shows() && asks.plays();
            films.Tick(0.1f);
            Expect(gone && !asks.plays() && tape.there == 0, "and is gone");

            tape.opened = 0, asks.play(u"Mute", true, 0, false);
            for (int i = 0; i < 5; i++)
                go(4);
            Expect(films.Shows() && tape.opened == 6 && tape.there == 1, "one that goes round");
            asks.stop(0, true, false), go(1);
            Expect(films.Shows(), "goes on when it is to end after it"), go(4), go(4), films.Tick(0.1f);
            Expect(!asks.plays() && tape.there == 0, "until then");
            asks.play(u"Mute", true, 0, false), asks.stop(6, false, false), go(4);
            Expect(films.Shows() && tape.there == 1, "one that ends after some time begins once more if it is too short"), go(4), films.Go(4), films.Tick(0.1f), films.Tick(0.1f);
            Expect(!asks.plays(), "and then ends");
            asks.play(u"Mute", true, 0, false), tape.breaks = true, said.clear(), go(4);
            Expect(!asks.plays() && said == std::vector<std::string>{ "not shown again: torn" }, "if the file is gone meanwhile it ends");
            tape.breaks = false;

            asks.play(u"Mute", false, 0, true);
            Expect(asks.key(Name(u"Gamepad_A"), true) && !films.Shows(), "the player can skip one");
            asks.play(u"Mute", false, 0, false);
            Expect(films.Shows() && tape.there == 1, "the next may begin at the same time");
            asks.stop(0, false, true), films.Tick(0.1f), asks.play(u"Common", false, 0, false);
            Expect(asks.play(u"Mute", false, 0, false) && tape.there == 1 && films.Picture(size).empty(), "a video takes the place of a film of the other kind");
            asks.stop(0, false, true), asks.play(u"Common", false, 0, false);
            Expect(tape.there == 0 && !films.Picture(size).empty(), "and the other way");
            asks.stop(0, false, true), films.Tick(0.1f);

            // The words
            ScriptObject &profile = Make(u"OurEngine.PlayerProfile"), &controller = Make(u"SHGame.SHPlayerController"), &local = Make(u"Engine.LocalPlayer");
            In(*info, u"Game") = &Make(u"SHGame.SHGameInfo"), In(controller, u"ProfileSettings") = &profile, In(local, u"Actor") = &controller, Put(*state.engine, u"GamePlayers", { &local });
            More(profile, u"ProfileMappings").Get<int32_t>(u"Id") = int32_t(Setting::Subtitles);
            const Members wanted = More(profile, u"ProfileSettings").Inside(u"ProfileSetting");
            wanted.Get<int32_t>(u"PropertyId") = int32_t(Setting::Subtitles), wanted.Inside(u"Data").Get<uint8_t>(u"Type") = 1;
            asks.play(u"Talk", false, 0, false), go(1.5f);
            Expect(shown() && number == 2 && words == 0, "the player wants nothing written");
            wanted.Inside(u"Data").Get<int32_t>(u"Value1") = 1, go(0.1f);
            Expect(shown() && words == 1, "now it is"), go(1.5f);
            Expect(shown() && number == 4 && words == 0, "as long as it is said"), asks.stop(0, false, true), films.Tick(0.1f);

            VideoWords own;
            Expect(own.Draw(1).empty(), "nothing is written without a font");
            own.Prepare(machine, u"INT"), own.Take(machine, u"INT", uR"(Movies\Talk.wmv)");
            Expect(own.Draw(0.9).empty() && own.Draw(2.5).empty(), "before and after a line nothing is written");
            Expect(own.Font().Measure(u"A B") == std::array{ 58, 40 } && own.Font().Measure(u"AA") == std::array{ 38, 40 } && own.Font().Measure(u"") == std::array{ 0, 0 }, "letters stand closer than they are wide, but not before a space");
            std::vector<Flash::Command> made = own.Draw(1);
            Expect(made.size() == 1 && made[0].corners.size() == 20 && made[0].triangles.size() == 30 && made[0].paint.movie == own.Font().movie && made[0].paint.picture && made[0].paint.picture->file == u"PageINT", "two lines, with the picture of the space between two letters");
            const auto& c = made[0].corners;
            Expect(Near(c[0].x, 611) && Near(c[0].y, 628) && Near(c[2].x, 631) && Near(c[2].y, 668) && Near(c[0].u, 0) && Near(c[0].v, 0.25f) && Near(c[2].u, 20 / 128.0f) && Near(c[2].v, 56 / 64.0f), "the first letter");
            Expect(Near(c[8].x, 649) && Near(c[8].u, 0.25f) && Near(c[12].x, 621) && Near(c[12].y, 658) && Near(c[16].x, 639), "the others: the second line stands below it, in the middle");
            made = own.Draw(4);
            Expect(made.size() == 1 && made[0].corners.size() == 4 && Near(made[0].corners[0].y, 658), "a letter that the font hasn't is a box, and one line stands lower");
            own.Take(machine, u"INT", u"Mute.wmv");
            Expect(own.Draw(1).empty(), "a video without words");
            SettingsSection& how = settings.Make(SettingsFiles::FileFor(u"Engine"), u"VideoPlayerSubtitles");
            how.Add(u"FontSize", u"12"), how.Add(u"VerticalAlign", u"0.5"), how.Add(u"LinesVerticalSpacing", u"7"), Letters(u"JPN");
            own.Prepare(machine, u"JPN"), own.Take(machine, u"JPN", u"Talk.wmv"), made = own.Draw(1);
            Expect(made.size() == 1 && Near(made[0].corners[0].x, 625.5f) && Near(made[0].corners[0].y, 350) && Near(made[0].corners[2].y, 370) && Near(made[0].corners[12].y, 372), "as the settings want them");

            const std::array<uint8_t, 12> pairs{ 0, 0, 0, 2, 0x20, 0x19, 0, 'A', 0, 'x', 0, 9 };
            LetterFont font = own.Font();
            font.places = ReadPlaces(ByteReader(pairs)), font.placed = true;
            Expect(font.places.size() == 2 && font.Of(u'\x2019') == &font.letters['A'] && font.Of(u'x') == &font.letters[9] && font.Of(u'A') == &font.letters[127], "a font that has its letters elsewhere");
            Expect(Refused([&] { ReadPlaces(ByteReader(std::span(pairs).first(8))); }), "a list that is cut off");
            ScriptObject& broken = Make(u"Engine.Font");
            Put(broken, u"Textures", { nullptr });
            Expect(Refused([&] { ReadFont(machine, broken); }, "without one of its pictures"), "a font without its picture");
            Put(broken, u"Textures", { &Make(u"Engine.Texture2D") });
            Expect(Refused([&] { ReadFont(machine, broken); }, "empty picture"), "or with an empty one");
        }
    };
}

int main()
{
    Test t;
    try
    {
        t.Chosen(), t.Looked(), t.Shown(), t.Videos();
    }
    catch (const std::exception& e)
    {
        t.Expect(false, e.what());
    }
    std::printf("%d failures\n", t.failures);
    return t.failures != 0;
}
