#include "interface_clients.h"

#include "book_contents.h"
#include "books.h"
#include "film_texts.h"
#include "input_rules.h"
#include "interface_screens.h"
#include "notices.h"
#include "player_keys.h"
#include "scenery.h"
#include "sequences.h"
#include "text.h"
#include "speech.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kScreen = u"SHGame.GuiScreen_Book";

        const ScriptArray& Contents(ScriptMachine& m, ScriptObject& book) { return Field<ScriptArray>(m, book, u"Contents"); }
        ScriptObject& ContentAt(ScriptMachine& m, ScriptObject& book, int32_t i)
        {
            ScriptObject* const one = m.Use(At(Contents(m, book), i));
            return one ? *one : throw ScriptError("a book with a part missing");
        }
        int32_t PlaceOfActive(ScriptMachine& m, ScriptObject& book) { return Inside(m, book, u"ActiveContent").Get<int32_t>(u"Index"); }

        ScriptObject* BookOf(ScriptMachine& m, ScriptObject& client)
        {
            ScriptObject* const screen = ScreenOf(m, client, kScreen);
            return screen ? m.Use(Field<ScriptObject*>(m, *screen, u"Book")) : nullptr;
        }

        // ---- What is held before the camera ----
        void StepBack(ScriptMachine& m, EngineState& state, ScriptObject& client, bool toggles) // 82AB6720
        {
            ScriptObject* const scenery = m.Use(Field<ScriptObject*>(m, client, u"Scenery"));
            if (!scenery)
                return;
            ZoomScenery(m, state, *scenery, toggles && !SceneryIsNear(m, *scenery));
            if (!SceneryIsNear(m, *scenery))
                ResetPan(m, *scenery);
        }

        // Function 376 of the diary's client, 82AC6C58: whether it only looks at the left or the right page
        bool LooksAtOnePage(ScriptMachine& m, ScriptObject& client)
        {
            if (!Is(m, client, u"SHGame.GuiClient_Diary"))
                return Is(m, client, u"SHGame.GuiClient_Book"); // 82A84CA8
            ScriptObject* const book = BookOf(m, client);
            ScriptObject* const content = book ? As(m, ActiveContent(m, *book), u"SHGame.DiaryContent") : nullptr;
            return !content || Field<bool>(m, *content, u"bFullPagePanX");
        }

        void Pan(ScriptMachine& m, EngineState& state, ScriptObject& client, size_t axis, float by) // 82AB67C0, 82AB6870
        {
            ScriptObject* const scenery = m.Use(Field<ScriptObject*>(m, client, u"Scenery"));
            if (!scenery)
                return;
            std::array<float, 2> to = PanOffset(state);
            to[axis] = axis == 0 && LooksAtOnePage(m, client) ? by : to[axis] + by;
            SetPanOffset(m, state, *scenery, to);
        }

        bool DoWithScenery(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& what) // 82AB6460
        {
            if (what == u"flashlight")
            {
                ScriptObject* const screen = ScreenOf(m, client); // 82AB69A0
                ScriptObject* const screens = screen ? As(m, Field<ScriptObject*>(m, *screen, u"Outer"), u"OurGameGFx.OurGFxGuiManager") : nullptr;
                ScriptObject* const local = screens ? m.Use(Field<ScriptObject*>(m, *screens, u"LocalPlayer")) : nullptr;
                if (ScriptObject* const player = local ? As(m, Field<ScriptObject*>(m, *local, u"Actor"), u"SHGame.SHPlayerController") : nullptr)
                    if (ScriptObject* const input = m.Use(Field<ScriptObject*>(m, *player, u"PlayerInput")))
                        RunCommand(m, state, *input, u"ToggleFlashlight");
                return true;
            }
            if (what == u"zoomin" || what == u"zoomout")
                return StepBack(m, state, client, what == u"zoomin"), true;
            for (const auto& [name, axis, by] : { std::tuple{ u"panup", size_t(1), 1.0f }, { u"pandown", size_t(1), -1.0f }, { u"panright", size_t(0), 1.0f }, { u"panleft", size_t(0), -1.0f } })
                if (what == name)
                    return Pan(m, state, client, axis, by), true;
            return false;
        }

        // ---- A book ----
        bool Go(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptObject* content, ScriptName record) // 82AEAB60
        {
            ScriptObject* const book = BookOf(m, client);
            if (!book || !OpenBookAt(m, state, *book, content, record, true))
                return false;
            StepBack(m, state, client, false);
            return true;
        }

        bool GoBeside(ScriptMachine& m, EngineState& state, ScriptObject& client, Neighbour which) // 82AEAAA8
        {
            ScriptObject* const book = BookOf(m, client);
            ScriptObject* const content = book ? ActiveContent(m, *book) : nullptr;
            const ScriptName record = content ? RecordBeside(m, state, *content, Field<ScriptName>(m, *content, u"ActiveRecordID"), which) : ScriptName{};
            return record != ScriptName{} && Go(m, state, client, content, record);
        }

        bool DoWithBook(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& what) // 82AEA2D8
        {
            if (PagesTurn(state))
                return false;
            if (DoWithScenery(m, state, client, what))
                return true;
            static constexpr std::pair<const char16_t*, Neighbour> kWays[] = {
                { u"go_left", Neighbour::PageBefore }, { u"go_right", Neighbour::PageAfter }, { u"go_up", Neighbour::Before }, { u"go_down", Neighbour::After },
            };
            for (const auto& [name, which] : kWays)
                if (what == name)
                    return GoBeside(m, state, client, which);
            ScriptObject* const book = BookOf(m, client);
            if (!book)
                return false;
            if (what == u"drop" || what == u"keep")
            {
                ScriptObject* const shelf = ShelfOf(m, state);
                if (!shelf)
                    throw ScriptError("a book without a shelf");
                if (what == u"keep")
                    InsertBook(m, *shelf, book, false);
                CloseOnShelf(m, state, *shelf, book);
                return true;
            }
            const int32_t way = what == u"prevtab" ? -1 : what == u"nexttab" ? 1 : 0;
            for (int32_t i = PlaceOfActive(m, *book) + way; way && i >= 0 && i < Contents(m, *book).count; i += way)
                if (Go(m, state, client, At(Contents(m, *book), i), {}))
                    return true;
            return false;
        }

        // 82AEABE0: the next part of the book on the way to this place that has something in it
        ScriptObject* Beside(ScriptMachine& m, EngineState& state, ScriptObject& book, int32_t end)
        {
            const int32_t from = PlaceOfActive(m, book), way = from > end ? -1 : 1;
            if (from == -1 || from == end)
                return nullptr;
            for (int32_t i = from + way; i != end + way; i += way)
                if (ScriptObject& one = ContentAt(m, book, i); HasSomething(m, state, one))
                    return &one;
            return nullptr;
        }

        // 82AC65D8: what other parts of the diary have to say about the active record. Texts with one of its tags belong to it.
        void FindRelated(ScriptMachine& m, EngineState& state, ScriptObject& diary)
        {
            auto& found = state.books.related;
            found.clear();
            ScriptObject* const content = ActiveContent(m, diary);
            const ScriptName record = content ? Field<ScriptName>(m, *content, u"ActiveRecordID") : ScriptName{};
            const auto names = [](const Members& line) {
                const ScriptArray& tags = line.Get<ScriptArray>(u"Tags");
                const ScriptName* const first = reinterpret_cast<const ScriptName*>(tags.data);
                return std::vector<ScriptName>(first, first + tags.count);
            };
            const auto its = record == ScriptName{} ? std::nullopt : LineNamed(m, state, record);
            const std::vector<ScriptName> wanted = its ? names(*its) : std::vector<ScriptName>();
            if (wanted.empty())
                return;
            for (int32_t i = 0; i < Contents(m, diary).count; i++)
            {
                ScriptObject* const other = m.Use(At(Contents(m, diary), i));
                if (!other || other == content)
                    continue;
                for (const ScriptName one : RecordsOn(m, state, *other, -1)) // 82AC69D0
                    if (const auto line = one == record ? std::nullopt : LineNamed(m, state, one))
                        if (const std::vector<ScriptName> tags = names(*line); std::ranges::find_first_of(tags, wanted) != tags.end())
                            found.push_back({ other, one });
            }
        }

        bool DoWithDiary(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& what) // 82AC6BE0
        {
            if (what != u"relatedrecords")
                return DoWithBook(m, state, client, what);
            const auto& found = state.books.related; // 82AC6D08
            if (!As(m, BookOf(m, client), u"SHGame.DiaryBook") || found.empty())
                return false;
            if (found.size() > 1)
                throw NotWritten("the list of related records"); // a film of its own, SHGame.DiaryRelatedRecords
            Go(m, state, client, found[0].first, found[0].second);
            return true;
        }

        // Function 404: whether something can be done now. 82AEA178, 82AC6AD0
        bool IsPossible(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptObject& book, const Members& action, ScriptObject*& leads_to)
        {
            constexpr uint8_t kLiesAround = 1; // BookBase.Type
            const std::u16string what = Folded(m.World().Names().Text(action.Get<ScriptName>(u"Ident")));
            if (what == u"relatedrecords" && Is(m, client, u"SHGame.GuiClient_Diary"))
            {
                ScriptObject* const diary = As(m, &book, u"SHGame.DiaryBook");
                FindRelated(m, state, diary ? *diary : throw ScriptError("a diary that is another book"));
                const size_t count = state.books.related.size();
                if (count)
                    action.Get<ScriptName>(u"TextID") = m.NameFrom(count == 1 ? u"general.diary.RelatedRecord" : u"general.diary.RelatedRecords");
                return count != 0;
            }
            ScriptObject* const shelf = ShelfOf(m, state);
            const bool there = HasBook(m, shelf ? *shelf : throw ScriptError("a book without a shelf"), Field<ScriptName>(m, book, u"Identifier"));
            const bool can_keep = Field<uint8_t>(m, book, u"Type") == kLiesAround && !there;
            if (what == u"back")
                return !can_keep;
            if (what == u"drop" || what == u"keep")
                return can_keep;
            if (what != u"prevtab" && what != u"nexttab")
                return true;
            leads_to = Beside(m, state, book, what == u"prevtab" ? 0 : Contents(m, book).count - 1);
            return leads_to != nullptr;
        }

        void AnswerTabs(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question) // 82AEA7F0
        {
            ScriptObject* const book = BookOf(m, client);
            if (!book || !Field<bool>(m, *book, u"bDisplayTabs"))
                return;
            const ScriptObject* const active = ActiveContent(m, *book);
            Answers answers;
            for (int32_t i = 0; i < Contents(m, *book).count; i++)
            {
                ScriptObject& one = ContentAt(m, *book, i);
                if (!HasSomething(m, state, one))
                    continue;
                const std::u16string name = m.World().Names().Text(Field<ScriptName>(m, one, u"Identifier"));
                std::u16string text;
                Say(text, u"id", InSmallLetters(name));
                Say(text, u"text", TextOf(m, state, m.NameFrom(u"general.diary." + name)));
                Say(text, u"state", std::u16string(&one == active ? u"active" : i > PlaceOfActive(m, *book) ? u"rear" : u"normal"));
                Say(text, u"visible", true);
                answers.push_back(Flash::Value(text));
            }
            Respond(m, state, client, question, std::move(answers));
        }

        void AnswerActions(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question) // 82AE9E40
        {
            ScriptObject* const screen = ScreenOf(m, client, kScreen);
            std::optional<GuiActions> can;
            if (screen)
                can.emplace(BookActions(m, state, client, *screen));
            const std::vector<Members> all = can ? can->All(m) : std::vector<Members>();
            if (ScriptObject* const hud = Notices(m, state))
                ClearHudActions(m, *hud), GiveHudActions(m, *hud, all);
            Answers answers;
            if (!PagesTurn(state))
                for (const Members& one : all)
                    if (one.Get<ScriptArray>(u"Keys").count > 0)
                        answers.push_back(Flash::Value(ActionText(m, state, one)));
            if (question != -1)
                Respond(m, state, client, question, std::move(answers));
        }

        void AnswerCorners(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question) // 82AEA6C8: which pages can be turned
        {
            ScriptObject* const book = BookOf(m, client);
            ScriptObject* const content = book ? ActiveContent(m, *book) : nullptr;
            if (!content)
                return;
            Answers answers;
            for (int32_t i = 0; i < 3; i++)
            {
                const int32_t page = VisiblePage(m, *content, i).Get<int32_t>(u"PageIdx");
                const bool turns = page % 2 == 0 ? page > 0 : page < PagesOf(m, state, *content) - 1;
                answers.push_back(Flash::Value(std::u16string(turns ? u"page" : u"none")));
            }
            Respond(m, state, client, question, std::move(answers));
        }
    }

    GuiActions BookActions(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptObject& screen)
    {
        GuiActions out(VariableOf(m, *screen.type, u"Actions"));
        ScriptObject* const book = m.Use(Field<ScriptObject*>(m, screen, u"Book"));
        if (!book)
            return out;
        ScriptObject* const active = ActiveContent(m, *book);
        const ScriptArray& all = Field<ScriptArray>(m, screen, u"Actions");
        for (int32_t i = 0; i < all.count; i++)
        {
            GuiActions copy(VariableOf(m, *screen.type, u"Actions")); // its text may be another
            const Members one = copy.Add(m, InList(m, screen, u"Actions", all, i));
            if (active && Field<ScriptName>(m, *active, u"Identifier") == one.Get<ScriptName>(u"Ident"))
                continue;
            ScriptObject* leads_to = nullptr;
            if (!IsPossible(m, state, client, *book, one, leads_to))
                continue;
            if (leads_to)
                one.Get<ScriptName>(u"TextID") = m.NameFrom(Replaced(Field<std::u16string>(m, *leads_to, u"LocFormat"), u"%s", m.World().Names().Text(Field<ScriptName>(m, *leads_to, u"Identifier"))));
            out.Add(m, one);
        }
        return out;
    }

    void RegisterBookClients(ScriptMachine& machine, EngineState& state)
    {
        using Do = bool (*)(ScriptMachine&, EngineState&, ScriptObject&, const std::u16string&);
        for (const auto& [kind, act] : { std::pair<const char16_t*, Do>{ u"SHGame.GuiClientScenery", DoWithScenery }, { u"SHGame.GuiClient_Book", DoWithBook }, { u"SHGame.GuiClient_Diary", DoWithDiary } })
            machine.Register(std::u16string(kind) + u".ExecuteAction", [&state, act](NativeCall& call) { call.Return(act(call.machine, state, *call.self, Folded(call.Get<std::u16string>(0)))); });
        const auto book = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.GuiClient_Book.") + name, native); };
        book(u"Loaded", [](NativeCall& call) { // 82AE9E08
            if (ScriptObject* const screen = ScreenOf(call.machine, *call.self, kScreen))
                Field<bool>(call.machine, *screen, u"bLoaded") = true;
        });
        book(u"GetAvailableTabs", [&state](NativeCall& call) { AnswerTabs(call.machine, state, *call.self, call.Get<int32_t>(0)); });
        book(u"GetAvailableActions", [&state](NativeCall& call) {
            if (call.Get<int32_t>(1) == 0)
                AnswerActions(call.machine, state, *call.self, call.Get<int32_t>(0));
        });
        book(u"GetActiveCorners", [&state](NativeCall& call) {
            if (call.Get<int32_t>(1) == 0)
                AnswerCorners(call.machine, state, *call.self, call.Get<int32_t>(0));
        });
    }
}
