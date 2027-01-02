// What the loading screen says (loading_hints.h), and the films over the whole screen (full_screen_films.h), with made-up texts and films and no game data.
// The comparison of the hints with the original is native/parity/loading_hints_parity.inl.

#include "loading_hints.h"

#include "film_words.h"
#include "full_screen_films.h"
#include "interface_films.h"
#include "loading_screens.h"
#include "mind_world.h"
#include "settings_files.h"

#include <algorithm>

namespace
{
    using namespace MindTest;
    using Texts = std::vector<std::u16string>;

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

            FullScreenFilms films(machine, state);
            films.Prepare([&](const std::string& what) { said.push_back(what); });
            Expect(std::ranges::count(said, "there is no film loader.Gone") == 1, "a film that is missing is told of");
            Expect(films.Movies().size() == 3 && films.Movies()[0].path == u"loader.Main" && films.Movies()[1].path == u"more.Other" && films.Movies()[2].path == u"more.library", "the films, with those that they take things from");
            films.Tick(0.1f), films.Go(0.1f);
            std::array<float, 2> size{};
            Expect(!films.Shows() && !asks.plays() && films.Picture(size).empty() && !asks.stop(0, false, true), "none plays");
            Expect(!asks.show(u"Nobody") && !asks.show(u"Gone") && !asks.show(u"Broken"), "what nobody knows doesn't either");
            said.clear();
            Expect(!asks.show(u"VIDEO") && said == std::vector<std::string>{ R"(not shown yet: mov://a\b.wmv)" }, "a video is not written, and says so");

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
    };
}

int main()
{
    Test t;
    try
    {
        t.Chosen(), t.Looked(), t.Shown();
    }
    catch (const std::exception& e)
    {
        t.Expect(false, e.what());
    }
    std::printf("%d failures\n", t.failures);
    return t.failures != 0;
}
