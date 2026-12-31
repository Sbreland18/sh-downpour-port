#include "books.h"

#include "book_contents.h"
#include "character_parts.h"
#include "film_texts.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "notices.h"
#include "pickups.h"
#include "playback.h"
#include "scalar_math.h"
#include "scenery.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "statistics.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        using Kind = PageAction::Kind;

        ScriptName Called(ScriptMachine& m, ScriptObject& o) { return Field<ScriptName>(m, o, u"Identifier"); }
        bool& Flag(ScriptMachine& m, ScriptObject& book, const char16_t* name) { return Field<bool>(m, book, name); }
        ScriptObject* SceneryOf(ScriptMachine& m, ScriptObject& book) { return m.Use(Field<ScriptObject*>(m, book, u"Scenery")); }
        ScriptObject* ReadyScenery(ScriptMachine& m, ScriptObject& book)
        {
            ScriptObject* const scenery = SceneryOf(m, book);
            return scenery && SceneryIsReady(m, *scenery) ? scenery : nullptr;
        }
        ScriptObject* BookScreen(ScriptMachine& m, ScriptObject& book) // 82ADC668
        {
            ScriptObject* const scenery = SceneryOf(m, book);
            return scenery ? As(m, Field<ScriptObject*>(m, *scenery, u"Screen"), u"SHGame.GuiScreen_Book") : nullptr;
        }

        const ScriptArray& Contents(ScriptMachine& m, ScriptObject& book) { return Field<ScriptArray>(m, book, u"Contents"); }
        ScriptObject& ContentAt(ScriptMachine& m, ScriptObject& book, int32_t i)
        {
            ScriptObject* const one = m.Use(At(Contents(m, book), i));
            return one ? *one : throw ScriptError("a book with a part missing");
        }
        ScriptObject* ContentNamed(ScriptMachine& m, ScriptObject& book, ScriptName name) // 82AE7900
        {
            for (int32_t i = 0; i < Contents(m, book).count; i++)
                if (ScriptObject& one = ContentAt(m, book, i); Called(m, one) == name)
                    return &one;
            return nullptr;
        }
        int32_t PlaceIn(const ScriptArray& all, const ScriptObject* what)
        {
            for (int32_t i = 0; i < all.count; i++)
                if (At(all, i) == what)
                    return i;
            return -1;
        }
        struct Active
        {
            ScriptName& name;
            int32_t& place;
        };
        Active ActiveOf(ScriptMachine& m, ScriptObject& book)
        {
            const Members now = Inside(m, book, u"ActiveContent");
            return { now.Get<ScriptName>(u"Identifier"), now.Get<int32_t>(u"Index") };
        }

        void Refresh(ScriptMachine& m, EngineState& state, ScriptObject& content)
        {
            if (bool& dirty = Field<bool>(m, content, u"bDirty"))
                SpreadOverPages(m, state, content, true), dirty = false;
        }

        // A delegate hears of a book, and then nothing more. 82344120
        void TellOnce(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, ScriptObject& book)
        {
            ScriptDelegate& wanted = Field<ScriptDelegate>(m, sender, variable);
            const ScriptDelegate now = wanted;
            ScriptObject* const who = now.object ? m.Use(now.object) : &sender;
            if (now.function == ScriptName{} || who->pending_kill)
                return;
            const ScriptFunction* const f = m.FindFunction(*who, now.function);
            if (!f)
                throw ScriptError("nobody hears what a book tells");
            alignas(16) std::byte block[64]{};
            if (f->type->size > sizeof(block) || f->parameters.size() != 1 || f->parameters[0]->type != VariableType::Object)
                throw ScriptError("somebody who hears of a book with other parameters");
            *reinterpret_cast<ScriptObject**>(block + f->parameters[0]->offset) = &book;
            m.Call(*who, *f, block, nullptr);
            wanted = {};
        }
        void TellClosed(ScriptMachine& m, ScriptObject& book) // 82AE82C8
        {
            if (!book.pending_kill)
                TellOnce(m, book, u"__NotifyClosed__Delegate", book);
            Field<ScriptDelegate>(m, book, u"__NotifyClosed__Delegate") = {};
        }

        // 82AE7CD8: the book is open there from now on
        void Activate(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject* content)
        {
            if (!content)
                return;
            const Active now = ActiveOf(m, book);
            if (ScriptObject* const before = now.place == -1 ? nullptr : ContentNamed(m, book, now.name))
                ClosePageFilms(m, state, *before);
            now.place = PlaceIn(Contents(m, book), content);
            now.name = Called(m, *content);
            for (int32_t i = 0; i < 3; i++)
                MakePageFilm(m, state, *content, i);
            ContentOpens(m, state, *content);
        }

        // Function 332, 82AE7DE0: the content that somebody looked at or added to last
        ScriptObject* Latest(ScriptMachine& m, EngineState& state, ScriptObject& book)
        {
            ScriptObject* found = nullptr;
            for (int32_t i = 0; i < Contents(m, book).count; i++)
                if (ScriptObject& one = ContentAt(m, book, i); HasSomething(m, state, one) && (!found || Field<int32_t>(m, *found, u"TimeStamp") < Field<int32_t>(m, one, u"TimeStamp")))
                    found = &one;
            return found;
        }

        // Function 328, 82AE81D0: the open pages are painted anew; whether they could be
        bool Paint(ScriptMachine& m, EngineState& state, ScriptObject& book)
        {
            ScriptObject* const screen = BookScreen(m, book);
            ScriptObject* const content = screen && Field<bool>(m, *screen, u"bLoaded") ? ActiveContent(m, book) : nullptr;
            if (!content)
                return false;
            Refresh(m, state, *content);
            if (Flag(m, book, u"bUpdateActiveRecord"))
                ChooseRecord(m, state, *content, VisiblePage(m, *content, 0).Get<int32_t>(u"PageIdx"));
            PaintPages(m, state, *content);
            return true;
        }

        // Function 324, 82AE8098: twice a second another content gets ready, if there is time for it
        void PrepareContents(ScriptMachine& m, EngineState& state, ScriptObject& book, float seconds)
        {
            auto& books = state.books;
            constexpr double kSlow = 33.3f; // milliseconds for a frame
            const InterfaceFilms& films = FilmsOf(state);
            const double now = films.clock ? films.clock() : std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), took = (now - std::exchange(books.last, now)) * 1000.0;
            books.since += seconds;
            if (took > kSlow || books.since < 0.5f)
                return;
            books.since = 0.0f;
            const int32_t count = Contents(m, book).count;
            if (count <= 0)
                return;
            if (books.next >= count)
                books.next = 0;
            ScriptObject& one = ContentAt(m, book, books.next);
            if (bool& dirty = Field<bool>(m, one, u"bDirty"); dirty && SpreadOverPages(m, state, one, false))
                dirty = false;
            books.next++;
        }

        // ---- What an animation means for the pages (SHGame.AnimNotify_DiaryPages.PageAction says how far it is) ----
        struct Page
        {
            int32_t index, player;
            bool left;
        };
        Page ReadPage(ScriptMachine& m, ScriptObject& content, int32_t i)
        {
            const Members one = VisiblePage(m, content, i);
            return { one.Get<int32_t>(u"PageIdx"), one.Get<int32_t>(u"PlayerIdx"), one.Get<bool>(u"bIsLeft") };
        }
        void WritePage(ScriptMachine& m, ScriptObject& content, int32_t i, const Page& page)
        {
            const Members one = VisiblePage(m, content, i);
            one.Get<int32_t>(u"PageIdx") = page.index, one.Get<int32_t>(u"PlayerIdx") = page.player, one.Get<bool>(u"bIsLeft") = page.left;
        }
        int32_t FreePlayer(ScriptMachine& m, ScriptObject& content) // 82AE6A80
        {
            for (int32_t player = 0; player < 3; player++)
                if (ReadPage(m, content, 0).player != player && ReadPage(m, content, 1).player != player && ReadPage(m, content, 2).player != player)
                    return player;
            return -1;
        }

        void TurnPages(ScriptMachine& m, ScriptObject& content, bool forwards, uint8_t step) // 82AE7050, 82AE7168
        {
            constexpr int32_t kTurning = 2; // of the three, between left and right
            const int32_t from = forwards ? 1 : 0, way = forwards ? 1 : -1;
            const uint8_t uncovers = forwards ? 3 : 1, covers = forwards ? 1 : 3;
            const int32_t index = ReadPage(m, content, from).index;
            if (step == 0) // the one that is taken
                WritePage(m, content, kTurning, ReadPage(m, content, from));
            else if (step == 2) // its other side
                WritePage(m, content, kTurning, { index - way, ReadPage(m, content, kTurning).player, forwards });
            else if (step == uncovers) // the one under it
                WritePage(m, content, from, { index + 2 * way, FreePlayer(m, content), !forwards });
            else if (step == covers)
                WritePage(m, content, 1 - from, ReadPage(m, content, kTurning));
        }

        // 82AE6B98: what all of them do. The active record is one that can be seen when the pages lie still again.
        void EndTurn(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject* open, const PageAction& action, uint8_t step)
        {
            constexpr uint8_t kOver = 4;
            if (step == 0 || step == 1 || step == 3)
            {
                Flag(m, book, u"bUpdateActiveRecord") = false;
                if (open)
                    Field<ScriptName>(m, *open, u"ActiveRecordID") = {};
            }
            else if (step == kOver)
            {
                Flag(m, book, u"bUpdateActiveRecord") = true;
                if (action.content && action.record != ScriptName{})
                    Field<ScriptName>(m, *action.content, u"ActiveRecordID") = action.record;
                else if (action.content)
                    ChooseRecord(m, state, *action.content, VisiblePage(m, *action.content, 0).Get<int32_t>(u"PageIdx"));
                if (open)
                    WritePage(m, *open, 2, { -1, -1, false });
            }
        }

        // The actions' first function; whether the pages have to be painted anew
        bool DoStep(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject& scenery, const PageAction& action, uint8_t step)
        {
            if (step > 4)
                return true;
            ScriptObject* open = ActiveContent(m, book);
            const auto is_busy = [&] {
                if (ScriptObject* const screens = ScreensOfPlayer(m, state))
                    SceneryActs(m, *screens, true);
            };
            switch (action.kind)
            {
            case Kind::Show: // 82AE6CA0
                if (step == 0)
                {
                    is_busy();
                    Activate(m, state, book, action.content);
                    m.Tell(scenery, u"StartFade");
                }
                break;
            case Kind::Hide: // 82AE6D38
                if (step == 0)
                    is_busy(), m.Tell(scenery, u"StartFade");
                if (step == 0 || step == 1 || step == 3)
                    if (ScriptObject* const hud = Notices(m, state))
                        ClearHudActions(m, *hud);
                if (step == 4)
                    m.Tell(scenery, u"StopAnim");
                EndTurn(m, state, book, open, action, step);
                return false;
            case Kind::PreviousContent:
            case Kind::NextContent: // 82AE6E00, 82AE6F28
            {
                const int32_t turned = action.kind == Kind::NextContent ? 1 : 0;
                if (step == 0 && open)
                    WritePage(m, *open, 2, ReadPage(m, *open, turned));
                if (step == 2)
                {
                    if (action.content)
                    {
                        Activate(m, state, book, action.content);
                        UpdateBookFilm(m, state, book);
                        Refresh(m, state, *action.content);
                        open = action.content;
                    }
                    if (open)
                        WritePage(m, *open, 2, ReadPage(m, *open, 1 - turned));
                }
                break;
            }
            case Kind::PreviousPage:
            case Kind::NextPage:
                if (open)
                    TurnPages(m, *open, action.kind == Kind::NextPage, step);
                break;
            }
            EndTurn(m, state, book, open, action, step);
            return true;
        }

        // Of the shelf
        ScriptArray& Books(ScriptMachine& m, ScriptObject& shelf) { return Field<ScriptArray>(m, shelf, u"Books"); }
        ScriptObject*& Current(ScriptMachine& m, ScriptObject& shelf) { return Field<ScriptObject*>(m, shelf, u"CurrentBook"); }
        Members Pending(ScriptMachine& m, ScriptObject& shelf) { return Inside(m, shelf, u"PendingBook"); }
        void ForgetPending(ScriptMachine& m, ScriptObject& shelf) { Pending(m, shelf).Get<ScriptObject*>(u"Book") = nullptr, Pending(m, shelf).Get<ScriptName>(u"Content") = {}; }
        void Destroy(ScriptMachine& m, EngineState& state, ScriptObject& book) // function 308, 82AE7348
        {
            if (ScriptObject* const scenery = SceneryOf(m, book))
                EndScenery(m, state, *scenery);
            Field<ScriptObject*>(m, book, u"Scenery") = nullptr;
            ScriptArray& all = Field<ScriptArray>(m, book, u"Contents");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& one = ContentAt(m, book, i);
                if (ScriptObject* const data = Field<ScriptObject*>(m, one, u"SaveDataClass"); data && state.saves && state.playing)
                    RemoveFromSaves(m, *state.saves, &one, data); // function 288 of the game's saves
                ContentRemoved(m, state, one);
            }
            ResizeArray(ElementOf(m, book, u"Contents"), all, 0);
        }

        void BookClosed(ScriptMachine& m, ScriptObject& shelf, ScriptObject* book) // function 332, 82AE8F60
        {
            if (!book || Current(m, shelf) != book)
                return;
            TellOnce(m, shelf, u"__NotifyClosed__Delegate", *m.Use(book));
            Current(m, shelf) = nullptr;
        }

        template <typename Use> void EachBook(ScriptMachine& m, ScriptObject& shelf, const Use& use)
        {
            for (int32_t i = 0; i < Books(m, shelf).count; i++)
                if (ScriptObject* const book = m.Use(At(Books(m, shelf), i)))
                    use(*book);
        }

        void OpenPending(ScriptMachine& m, EngineState& state, ScriptObject& shelf) // 82AE8940
        {
            ScriptObject* const book = m.Use(Pending(m, shelf).Get<ScriptObject*>(u"Book"));
            const ScriptName content = Pending(m, shelf).Get<ScriptName>(u"Content");
            if (!book)
                return;
            Current(m, shelf) = book;
            ForgetPending(m, shelf);
            PrepareBook(m, state, *book);
            if (OpenBook(m, state, *book, content))
            {
                Field<ScriptDelegate>(m, *book, u"__NotifyClosed__Delegate") = { &shelf, m.NameFrom(u"OnBookClosed") };
                return;
            }
            TellOnce(m, shelf, u"__NotifyOpenFailed__Delegate", *book);
            BookClosed(m, shelf, book);
        }
    }

    // ---- Page actions ----
    bool PagesTurn(const EngineState& state) { return !state.books.actions.empty(); }

    bool PagesAreFree(const EngineState& state, int32_t page)
    {
        const auto& all = state.books.actions;
        return all.empty() || (page && (all.front().id != page || all.front().begun != 1));
    }

    int32_t NewPageAction(EngineState& state, PageAction::Kind kind, ScriptObject* content, ScriptName record)
    {
        const int32_t id = ++state.books.last_action;
        state.books.actions.push_back({ kind, content, record, 0, id });
        return id;
    }

    void DropPageAction(EngineState& state, int32_t page)
    {
        std::erase_if(state.books.actions, [&](const PageAction& one) { return one.id == page; });
    }

    // ---- One book ----
    ScriptObject* ActiveContent(ScriptMachine& m, ScriptObject& book)
    {
        const Active now = ActiveOf(m, book);
        return now.place == -1 ? nullptr : ContentNamed(m, book, now.name);
    }

    void UpdateBookFilm(ScriptMachine& m, EngineState& state, ScriptObject& book)
    {
        ScriptObject* const screen = BookScreen(m, book);
        if (!screen || !As(m, Field<ScriptObject*>(m, *screen, u"Client"), u"SHGame.GuiClient_Book")) // 82AE7880
            return;
        ScriptObject* const movie = Field<ScriptObject*>(m, *screen, u"Movie");
        if (const auto film = movie ? FilmsOf(state).Of(movie) : nullptr) // 82A38468
            PlaybackOf(m, state, film).Invoke(u"call", std::vector<Flash::Value>{ Flash::Value(std::u16string(u"Update")) });
    }

    bool OpenBook(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptName content)
    {
        ScriptObject* const scenery = PagesTurn(state) ? nullptr : ReadyScenery(m, book);
        if (!scenery || !ShowScenery(m, state, *scenery))
            return false;
        ScriptObject* first = ContentNamed(m, book, content);
        if (!first)
            first = Latest(m, state, book);
        SetPageAction(m, *scenery, NewPageAction(state, Kind::Show, first));
        ScriptObject* const screen = BookScreen(m, book);
        Field<ScriptObject*>(m, *scenery, u"Book") = &book;
        Field<ScriptObject*>(m, screen ? *screen : throw ScriptError("a book without its screen"), u"Book") = &book;
        return Flag(m, book, u"bVisible") = Flag(m, book, u"bDirty") = true;
    }

    void CloseBook(ScriptMachine& m, EngineState& state, ScriptObject& book) // 82AE76A0
    {
        ScriptObject* const scenery = ReadyScenery(m, book);
        if (!scenery)
            return;
        if (Field<bool>(m, *scenery, u"bVisible"))
            HideScenery(m, state, *scenery);
        Flag(m, book, u"bDirty") = true;
    }

    bool OpenBookAt(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject* content, ScriptName record, bool now) // 82AE7960
    {
        const int32_t place = content && HasSomething(m, state, *content) ? PlaceIn(Contents(m, book), content) : -1;
        if (place == -1)
            return false;
        const auto scenery = [&]() -> ScriptObject& {
            ScriptObject* const its = SceneryOf(m, book);
            return its ? *its : throw ScriptError("a book that turns its pages before it was open");
        };
        const Active active = ActiveOf(m, book);
        bool film = false, turns = false;
        if (active.place != place || active.name != Called(m, *content))
        {
            if (active.place > place)
                turns = true, DoSceneryAction(m, state, scenery(), u"ActionPrevTab", 1, NewPageAction(state, Kind::PreviousContent, content, record));
            else if (active.place < place)
                turns = true, DoSceneryAction(m, state, scenery(), u"ActionNextTab", 1, NewPageAction(state, Kind::NextContent, content, record));
            else
                Activate(m, state, book, content), film = true;
        }
        if (!turns && record != ScriptName{})
        {
            const int32_t from = PageOfRecord(m, state, *content, Field<ScriptName>(m, *content, u"ActiveRecordID")), to = PageOfRecord(m, state, *content, record);
            constexpr uint8_t kPage = 2;
            if (from - from % 2 > to)
                AddSceneryAction(m, scenery(), u"ActionPrevPage", kPage, content, NewPageAction(state, Kind::PreviousPage, content, record));
            else if (from + to % 2 < to)
                AddSceneryAction(m, scenery(), u"ActionNextPage", kPage, content, NewPageAction(state, Kind::NextPage, content, record));
            else
                Field<ScriptName>(m, *content, u"ActiveRecordID") = record, film = true;
        }
        if (now)
            Field<int32_t>(m, *content, u"TimeStamp") = WholeNumber(Field<float>(m, *WorldInfo(state), u"RealTimeSeconds"));
        if (film)
            UpdateBookFilm(m, state, book);
        return Flag(m, book, u"bDirty") = true;
    }

    void AddContent(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject* content) // 82AE7E98
    {
        if (!content)
            return;
        ScriptName& name = Field<ScriptName>(m, *content, u"Identifier");
        if (name == ScriptName{})
            name = m.NameFrom(m.NameOf(Persons::ClassObject(m, m.Use(content)->type->id)));
        if (ContentNamed(m, book, name))
            return;
        ContentAdded(m, state, *content);
        if (ScriptObject* const data = Field<ScriptObject*>(m, *content, u"SaveDataClass"); data && state.saves && state.playing)
            RegisterInSaves(m, *state.saves, content, data); // function 284 of the game's saves
        AppendNew(m, book, u"Contents", content);
    }

    void HearPages(ScriptMachine& m, EngineState& state, ScriptObject& book, uint8_t step)
    {
        ScriptObject* const scenery = ReadyScenery(m, book);
        if (!scenery || !PagesTurn(state))
            return;
        if (step == 0)
            state.books.actions.front().begun = 1;
        const PageAction action = state.books.actions.front(); // another may come while it is done
        Flag(m, book, u"bDirty") = DoStep(m, state, book, *scenery, action, step);
        if (step == 4)
            Flag(m, book, u"bNeedsUpdateMovie") = true;
    }

    void TickBook(ScriptMachine& m, EngineState& state, ScriptObject& book, float seconds)
    {
        if (ScriptObject* const scenery = ReadyScenery(m, book)) // 82AE7450
        {
            TickScenery(m, state, *scenery, seconds);
            if (Flag(m, book, u"bVisible"))
            {
                if (!Field<bool>(m, *scenery, u"bVisible"))
                    Flag(m, book, u"bVisible") = Flag(m, book, u"bDirty") = false, TellClosed(m, book);
                else if (ScriptObject* const screen = BookScreen(m, book); Flag(m, book, u"bNeedsUpdateMovie") && screen && As(m, Field<ScriptObject*>(m, *screen, u"Client"), u"SHGame.GuiClient_Book"))
                    Flag(m, book, u"bNeedsUpdateMovie") = false;
            }
            if (Flag(m, book, u"bDirty"))
                Flag(m, book, u"bDirty") = !Paint(m, state, book);
            else
                PrepareContents(m, state, book, seconds);
        }
        const bool diary = Is(m, book, u"SHGame.DiaryBook");
        if (!Flag(m, book, u"bVisible") || (!diary && !Is(m, book, u"SHGame.Book")))
            return;
        if (ScriptObject* const all = Statistics(m, state)) // 82AEAE38, 82AC5CA8
            AddToStatistic(m, *all, m.NameFrom(diary ? u"player.spendtime.diary" : u"player.spendtime.books"), seconds, true);
    }

    void PutBookAway(ScriptMachine& m, EngineState& state, ScriptObject& book) // 82AE7718
    {
        TellClosed(m, book);
        if (ScriptObject* const scenery = SceneryOf(m, book))
            EndScenery(m, state, *scenery);
        CleanBook(m, state, book, 1);
        CloseBook(m, state, book);
        Field<ScriptObject*>(m, book, u"Scenery") = nullptr;
        Flag(m, book, u"bVisible") = Flag(m, book, u"bDirty") = false;
    }

    void PrepareBook(ScriptMachine& m, EngineState& state, ScriptObject& book) // 82AE7280
    {
        if (ReadyScenery(m, book))
            return;
        ScriptObject*& scenery = Field<ScriptObject*>(m, book, u"Scenery");
        if (scenery)
            EndScenery(m, state, *m.Use(scenery)), scenery = nullptr;
        ScriptObject* const cls = Field<ScriptObject*>(m, book, u"GuiSceneryClass");
        if (!cls)
            return;
        constexpr uint64_t kOfOneRun = uint64_t(1) << 46;
        ScriptObject* const made = m.MakeObject(cls->stored, &book, {}, nullptr, kOfOneRun, nullptr, true);
        scenery = made;
        if (made && !StartScenery(m, state, *made))
            scenery = nullptr;
    }

    void CleanBook(ScriptMachine& m, EngineState& state, ScriptObject& book, int32_t how) // 82AE7798
    {
        for (int32_t i = 0; i < Contents(m, book).count; i++)
        {
            ScriptObject& one = ContentAt(m, book, i);
            ForgetRecords(m, one, how == 1 ? Forget::All : Forget::Unseen);
            if (how == 1)
                ClosePageFilms(m, state, one), ClearPages(m, one);
        }
        ActiveOf(m, book).place = -1;
    }

    // ---- The shelf ----
    ScriptObject* ShelfOf(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const game = GameOf(m, state);
        return game ? m.Use(Field<ScriptObject*>(m, *game, u"BookCase")) : nullptr;
    }

    ScriptObject* FindBook(ScriptMachine& m, ScriptObject& shelf, ScriptName name)
    {
        const auto fits = [&](ScriptObject* book) { return book && Called(m, *m.Use(book)) == name; };
        if (ScriptObject* const open = Current(m, shelf); fits(open))
            return open;
        const ScriptArray& all = Books(m, shelf);
        for (int32_t i = 0; i < all.count; i++)
            if (fits(At(all, i)))
                return At(all, i);
        return nullptr;
    }

    bool HasBook(ScriptMachine& m, ScriptObject& shelf, ScriptName name) // 82AE87E0
    {
        const ScriptArray& all = Books(m, shelf);
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const book = At(all, i); book && Called(m, *m.Use(book)) == name)
                return true;
        return false;
    }

    void CleanShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf) // 82AE8430
    {
        EachBook(m, shelf, [&](ScriptObject& book) { PutBookAway(m, state, book); });
        if (ScriptObject* const book = Current(m, shelf))
            PutBookAway(m, state, *m.Use(book));
        if (ScriptObject* const book = Pending(m, shelf).Get<ScriptObject*>(u"Book"))
            PutBookAway(m, state, *m.Use(book));
        Current(m, shelf) = nullptr;
        ForgetPending(m, shelf);
    }

    void ClearShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf) // 82AE84F8
    {
        CleanShelf(m, state, shelf);
        EachBook(m, shelf, [&](ScriptObject& book) { Destroy(m, state, book); });
        ResizeArray(ElementOf(m, shelf, u"Books"), Books(m, shelf), 0);
    }

    void TickShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf, float seconds) // 82AE8648
    {
        if (Pending(m, shelf).Get<ScriptObject*>(u"Book"))
            OpenPending(m, state, shelf);
        EachBook(m, shelf, [&](ScriptObject& book) {
            PrepareBook(m, state, book);
            TickBook(m, state, book, seconds);
        });
        if (ScriptObject* const open = m.Use(Current(m, shelf)); open && PlaceIn(Books(m, shelf), open) == -1)
            TickBook(m, state, *open, seconds);
    }

    bool AskForBook(ScriptMachine& m, EngineState& state, ScriptObject& shelf, ScriptObject* book, ScriptName content)
    {
        if (!book)
            return false;
        if (ScriptObject* const open = Current(m, shelf))
            return open == book;
        const ScriptArray& forbidden = Field<ScriptArray>(m, shelf, u"ForbiddenBooks");
        const ScriptName* const names = reinterpret_cast<const ScriptName*>(forbidden.data);
        if (std::find(names, names + forbidden.count, Called(m, *m.Use(book))) != names + forbidden.count)
            return false;
        if (ScriptObject* const before = Pending(m, shelf).Get<ScriptObject*>(u"Book"))
            PutBookAway(m, state, *m.Use(before));
        Pending(m, shelf).Get<ScriptObject*>(u"Book") = book, Pending(m, shelf).Get<ScriptName>(u"Content") = content;
        return true;
    }

    void CloseOnShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf, ScriptObject* book)
    {
        if (!book)
            return;
        if (Current(m, shelf) == book)
            CloseBook(m, state, *m.Use(book)), Current(m, shelf) = nullptr;
        if (Pending(m, shelf).Get<ScriptObject*>(u"Book") == book)
            ForgetPending(m, shelf);
        if (!HasBook(m, shelf, Called(m, *m.Use(book))))
            PutBookAway(m, state, *book), Destroy(m, state, *book);
    }

    bool InsertBook(ScriptMachine& m, ScriptObject& shelf, ScriptObject* book, bool replace) // 82AE8C08
    {
        if (!book || Called(m, *m.Use(book)) == ScriptName{})
            return false;
        const ScriptName name = Called(m, *book);
        const bool there = HasBook(m, shelf, name);
        const ScriptArray& all = Books(m, shelf);
        if (!there)
            return Append(m, shelf, u"Books", book), true;
        for (int32_t i = 0; replace && i < all.count; i++)
            if (ScriptObject*& one = reinterpret_cast<ScriptObject**>(all.data)[i]; one && Called(m, *m.Use(one)) == name)
                one = book;
        return replace;
    }

    void ForbidBook(ScriptMachine& m, ScriptObject& shelf, ScriptName name, bool forbidden) // 82AE8D10
    {
        ScriptArray& all = Field<ScriptArray>(m, shelf, u"ForbiddenBooks");
        const ObjectVariable& element = ElementOf(m, shelf, u"ForbiddenBooks");
        const auto names = [&] { return reinterpret_cast<ScriptName*>(all.data); };
        if (!forbidden)
        {
            for (int32_t i = all.count; i-- > 0;)
                if (names()[i] == name)
                    RemoveFromArray(element, all, i, 1);
        }
        else if (std::find(names(), names() + all.count, name) == names() + all.count)
        {
            InsertInArray(element, all, all.count, 1);
            names()[all.count - 1] = name;
        }
    }

    void RemoveBook(ScriptMachine& m, EngineState& state, ScriptObject& shelf, ScriptName name) // 82AE8D58
    {
        if (ScriptObject* const open = Current(m, shelf); open && Called(m, *m.Use(open)) == name)
            CloseOnShelf(m, state, shelf, FindBook(m, shelf, name));
        ScriptArray& all = Books(m, shelf);
        for (int32_t i = 0; i < all.count;)
        {
            ScriptObject* const book = m.Use(At(all, i));
            if (book && Called(m, *book) != name)
            {
                i++;
                continue;
            }
            if (book)
                PutBookAway(m, state, *book);
            RemoveFromArray(ElementOf(m, shelf, u"Books"), all, i, 1);
        }
    }

    void PutBooksAway(ScriptMachine& m, EngineState& state, ScriptObject& shelf)
    {
        EachBook(m, shelf, [&](ScriptObject& book) {
            if (ScriptObject* const scenery = SceneryOf(m, book))
                EndScenery(m, state, *scenery);
        });
    }

    void PrepareBooks(ScriptMachine& m, EngineState& state, ScriptObject& shelf)
    {
        EachBook(m, shelf, [&](ScriptObject& book) {
            if (ScriptObject* const scenery = SceneryOf(m, book))
                StartScenery(m, state, *scenery);
        });
    }

    void RegisterBooks(ScriptMachine& machine, EngineState& state)
    {
        const auto shelf = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.BookCase.") + name, native); };
        shelf(u"Initialize", [&state](NativeCall& call) { AskToBeCleaned(call.machine, state, *call.self); }); // 82AE04E0
        shelf(u"Clean", [&state](NativeCall& call) { CleanShelf(call.machine, state, *call.self); });
        shelf(u"Destroy", [&state](NativeCall& call) { ClearShelf(call.machine, state, *call.self); });
        shelf(u"Tick", [&state](NativeCall& call) { TickShelf(call.machine, state, *call.self, call.Get<float>(0)); });
        shelf(u"GetCurrentBook", [](NativeCall& call) { call.Return(Current(call.machine, *call.self)); });
        shelf(u"FindBook", [](NativeCall& call) { call.Return(FindBook(call.machine, *call.self, call.Get<ScriptName>(0))); });
        shelf(u"ContainsBook", [](NativeCall& call) { call.Return(HasBook(call.machine, *call.self, call.Get<ScriptName>(0))); });
        shelf(u"OpenBook", [&state](NativeCall& call) {
            ScriptMachine& m = call.machine;
            call.Return(AskForBook(m, state, *call.self, FindBook(m, *call.self, call.Get<ScriptName>(0)), call.Get(1, ScriptName{})));
        });
        shelf(u"CloseBook", [&state](NativeCall& call) { CloseOnShelf(call.machine, state, *call.self, FindBook(call.machine, *call.self, call.Get<ScriptName>(0))); });
        shelf(u"InsertBook", [](NativeCall& call) { call.Return(InsertBook(call.machine, *call.self, call.Get<ScriptObject*>(0), call.Get(1, false))); });
        shelf(u"ForbidBook", [](NativeCall& call) { ForbidBook(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<bool>(1)); });
        shelf(u"RemoveBook", [&state](NativeCall& call) { RemoveBook(call.machine, state, *call.self, call.Get<ScriptName>(0)); });
        shelf(u"OnBookClosed", [](NativeCall& call) { // 82AE8F60
            BookClosed(call.machine, *call.self, call.Get<ScriptObject*>(0));
        });
        machine.Register(u"SHGame.BookBase.RegisterContent", [&state](NativeCall& call) { AddContent(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); }); // 82B58330
        machine.Register(u"SHGame.BookContentBase.ValidateAction", [&state](NativeCall& call) {
            ScriptObject* const scenery = As(call.machine, call.Get<ScriptObject*>(0), u"SHGame.GuiScenery_Book");
            const Members action(call.machine, *call.function.parameters.at(1)->structure, call.Place(1));
            call.Return(MayTurn(call.machine, state, *call.self, scenery ? *scenery : throw ScriptError("pages that turn without a book"), action));
        });
    }
}
