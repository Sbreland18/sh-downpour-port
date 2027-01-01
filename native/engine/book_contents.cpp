#include "book_contents.h"

#include "character_parts.h"

#include "film_texts.h"
#include "interface_films.h"
#include "level_steps.h"
#include "map_marks.h"
#include "notices.h"
#include "playback.h"
#include "reach.h"
#include "sequences.h"
#include "text.h"
#include "statistics.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>

namespace Native
{
    using namespace Steps;

    namespace
    {
        using Texts = std::vector<std::u16string>;
        constexpr const char16_t* kContent = u"SHGame.BookContentBase";
        constexpr const char16_t* kRecords = u"Records";

        enum class Kind : uint8_t { None, Pictures, Tips, Notes, Mysteries, Tasks, Maps };
        Kind KindOf(ScriptMachine& m, ScriptObject& content)
        {
            static constexpr std::pair<const char16_t*, Kind> kKinds[] = {
                { u"SHGame.BookContent", Kind::Pictures }, { u"SHGame.Tips", Kind::Tips }, { u"SHGame.Notes", Kind::Notes },
                { u"SHGame.Mysteries", Kind::Mysteries }, { u"SHGame.Objectives", Kind::Tasks }, { u"SHGame.SHMap", Kind::Maps },
            };
            for (const auto& [name, kind] : kKinds)
                if (Is(m, content, name))
                    return kind;
            return Is(m, content, kContent) ? Kind::None : throw ScriptError("a part of a book that is none");
        }

        const ScriptArray& List(ScriptMachine& m, ScriptObject& content, const char16_t* name) { return Field<ScriptArray>(m, content, name); }
        Members Entry(ScriptMachine& m, ScriptObject& content, const char16_t* name, int32_t i)
        {
            const ScriptArray& all = List(m, content, name);
            return i >= 0 && i < all.count ? InList(m, content, name, all, i) : throw ScriptError("a page or a record that is not in the book");
        }
        void Empty(ScriptMachine& m, ScriptObject& content, const char16_t* name) { ResizeArray(ElementOf(m, content, name), Field<ScriptArray>(m, content, name), 0); }
        Members AddEntry(ScriptMachine& m, ScriptObject& content, const char16_t* name)
        {
            ScriptArray& all = Field<ScriptArray>(m, content, name);
            InsertInArray(ElementOf(m, content, name), all, all.count, 1);
            return InList(m, content, name, all, all.count - 1);
        }
        bool IsDirty(ScriptMachine& m, ScriptObject& content) { return Field<bool>(m, content, u"bDirty"); }
        ScriptName& Newest(ScriptMachine& m, ScriptObject& content) { return Field<ScriptName>(m, content, u"LastAddedRecord"); }

        ScriptObject* Maps(ScriptMachine& m, EngineState& state) // 82ACED00
        {
            ScriptObject* const game = WorldInfo(state) ? GameOf(m, state) : nullptr;
            return game ? m.Use(Field<ScriptObject*>(m, *game, u"MapWorker")) : nullptr;
        }

        void HearOfMaps(ScriptMachine& m, EngineState& state, ScriptObject* who)
        {
            if (ScriptObject* const maps = Maps(m, state))
                for (const char16_t* const what : { u"OnMapVolumeTouched", u"OnNewMapCollected" })
                    Field<ScriptDelegate>(m, *maps, (std::u16string(u"__") + what + u"__Delegate").c_str()) = who ? ScriptDelegate{ who, m.NameFrom(what) } : ScriptDelegate{};
        }
        // The maps that the player has. Each is a double page.
        std::vector<Members> MapsOf(ScriptMachine& m, EngineState& state)
        {
            std::vector<Members> out;
            if (ScriptObject* const maps = Maps(m, state))
                for (int32_t i = 0; i < Field<ScriptArray>(m, *maps, u"CollectedMaps").count; i++)
                    out.push_back(InList(m, *maps, u"CollectedMaps", Field<ScriptArray>(m, *maps, u"CollectedMaps"), i));
            return out;
        }
        ScriptName NameOfMap(ScriptMachine& m, const Members& map) { return m.NameFrom(map.Get<std::u16string>(u"PathName")); }

        // The names of the records in their order, as the kind keeps them
        ScriptName RecordAt(ScriptMachine& m, ScriptObject& content, Kind kind, int32_t i)
        {
            switch (kind)
            {
            case Kind::Notes: return reinterpret_cast<const ScriptName*>(List(m, content, kRecords).data)[i];
            case Kind::Tips: return Entry(m, content, kRecords, i).Get<ScriptName>(u"BriefTextID");
            case Kind::Tasks: return Entry(m, content, kRecords, i).Get<ScriptName>(u"TitleId");
            default: return Entry(m, content, kRecords, i).Get<ScriptName>(u"Identifier");
            }
        }
        int32_t PlaceOf(ScriptMachine& m, ScriptObject& content, Kind kind, ScriptName record)
        {
            const int32_t count = List(m, content, kRecords).count;
            for (int32_t i = 0; i < count; i++)
                if (RecordAt(m, content, kind, i) == record)
                    return i;
            return -1;
        }

        // 82356D18
        bool IsNumber(const std::u16string& text)
        {
            const auto digit = [](char16_t c) { return c >= u'0' && c <= u'9'; };
            if (text.empty() || !(digit(text[0]) || text[0] == u'-' || text[0] == u'.'))
                return false;
            bool point = text[0] == u'.';
            for (size_t i = 1; i < text.size(); i++)
                if (text[i] == u'.' ? std::exchange(point, true) : !digit(text[i]))
                    return false;
            return true;
        }

        // ---- The films of the pages (SHGame.BookMovie) ----
        void PutTexts(const ObjectVariable& list, ScriptArray& to, const Texts& texts)
        {
            constexpr uint8_t kText = 3; // GFxMoviePlayer.ASType.AS_String
            ResizeArray(*list.element, to, 0);
            ResizeArray(*list.element, to, int32_t(texts.size()));
            const ObjectVariable &type = list.element->structure->variables.at(0), &text = list.element->structure->variables.at(3);
            if (type.type != VariableType::Byte || text.type != VariableType::String)
                throw ScriptError("values for a film of another form");
            for (size_t i = 0; i < texts.size(); i++)
            {
                std::byte* const one = to.data + i * list.element->element_size;
                *reinterpret_cast<uint8_t*>(one + type.offset) = kText;
                *reinterpret_cast<std::u16string*>(one + text.offset) = texts[i];
            }
        }

        const ScriptFunction& FunctionOf(ScriptMachine& m, ScriptObject& film, const char16_t* name)
        {
            const ScriptFunction* const f = m.FindFunction(film, m.NameFrom(name));
            return f ? *f : throw ScriptError("a film of a page without its function");
        }

        // 82AE9B70
        void SetPage(ScriptMachine& m, EngineState& state, ScriptObject& film, bool left, const Texts& texts)
        {
            bool& is_left = Field<bool>(m, film, u"bIsLeft");
            ScriptArray& data = Field<ScriptArray>(m, film, u"Data");
            const auto same = [&] { // 82AF67E8
                for (int32_t i = 0; i < data.count; i++)
                    if (const Members one = InList(m, film, u"Data", data, i); one.Get<uint8_t>(u"Type") != 3 || Folded(one.Get<std::u16string>(u"S")) != Folded(texts[size_t(i)]))
                        return false;
                return true;
            };
            if (is_left == left && data.count == int32_t(texts.size()) && same())
                return;
            is_left = left;
            PutTexts(VariableOf(m, *film.type, u"Data"), data, texts);
            const ScriptFunction& f = FunctionOf(m, film, u"CallSetData");
            m.Event(film, f, [&](std::byte* values) {
                *reinterpret_cast<bool*>(values + f.parameters.at(0)->offset) = left;
                PutTexts(*f.parameters.at(1), *reinterpret_cast<ScriptArray*>(values + f.parameters.at(1)->offset), texts);
            });
            AdvanceFilm(m, state, film, 0.0f);
        }

        // 82AE9C48: only the film knows how much text goes on a page
        Texts SplitTexts(ScriptMachine& m, EngineState& state, ScriptObject& content, const Texts& texts)
        {
            const ScriptArray& films = List(m, content, u"Players");
            ScriptObject* const film = films.count ? m.Use(At(films, 0)) : nullptr;
            if (!film)
                return {};
            const ScriptFunction& f = FunctionOf(m, *film, u"CallSplitText");
            ScriptObject* parts = nullptr;
            m.Event(*film, f, [&](std::byte* values) { PutTexts(*f.parameters.at(0), *reinterpret_cast<ScriptArray*>(values + f.parameters.at(0)->offset), texts); }, {}, reinterpret_cast<std::byte*>(&parts));
            if (!parts)
                return {};
            const auto open = FilmsOf(state).Of(film);
            const auto thing = open ? open->things.find(parts) : decltype(open->things.find(parts)){};
            if (!open || thing == open->things.end())
                return {};
            Flash::Machine& scripts = PlaybackOf(m, state, open).Scripts();
            const Flash::Value list = thing->second;
            const int32_t count = WholeNumber(float(scripts.ToNumber(scripts.Get(list, u"length"))));
            Texts out;
            for (int32_t i = 0; i < count; i++)
                out.push_back(scripts.ToText(scripts.Get(list, Number(i))));
            return out;
        }

        // ---- What the films are told ----
        std::u16string LineText(ScriptMachine& m, EngineState& state, ScriptName line) { return LineOf(m, state, line); }

        // The style of a text of a page: SHGame.BookContentBase.BookTextStyle
        void SayStyle(std::u16string& to, const Members& style, const char16_t* height, const char16_t* colour, bool selected)
        {
            Say(to, height, Number(style.Inside(selected ? u"Selected" : u"Normal").Get<int32_t>(u"Height")));
            Say(to, colour, style.Inside(selected ? u"Selected" : u"Normal").Get<std::u16string>(u"Color"));
        }

        std::u16string FilmText(ScriptMachine& m, const std::u16string& path, ScriptObject* film) // 82AD32B0, 82AEAF58
        {
            std::u16string out;
            Say(out, u"identifier", Replaced(path, u".", u"_"));
            Say(out, u"source", AddressOf(m, film));
            return out;
        }

        std::u16string TipText(ScriptMachine& m, EngineState& state, ScriptObject& tips, int32_t i) // 82AD2228
        {
            const Members record = Entry(m, tips, kRecords, i);
            const ScriptName full = record.Get<ScriptName>(u"FullTextID");
            std::u16string out;
            Say(out, u"text", TextOf(m, state, full == ScriptName{} ? record.Get<ScriptName>(u"BriefTextID") : full));
            Say(out, u"selected", false);
            SayStyle(out, Inside(m, tips, u"PageStyle").Inside(u"Text"), u"textHeight", u"textColor", false);
            return out;
        }

        struct NoteText
        {
            ScriptName record;
            std::u16string header, text, picture;
            int32_t width = 0, height = 0;
        };
        std::u16string TextOfNote(ScriptMachine& m, ScriptObject& notes, const NoteText& note) // 82AC7F48
        {
            const bool active = Field<ScriptName>(m, notes, u"ActiveRecordID") == note.record;
            const Members style = Inside(m, notes, u"PageStyle");
            std::u16string out;
            Say(out, u"identifier", m.World().Names().Text(note.record));
            Say(out, u"selected", active);
            Say(out, u"header", note.header);
            SayStyle(out, style.Inside(u"Header"), u"headerHeight", u"headerColor", active);
            Say(out, u"text", note.text);
            SayStyle(out, style.Inside(u"Text"), u"textHeight", u"textColor", active);
            Say(out, u"image", Replaced(note.picture, u".", u"/"));
            Say(out, u"imageWidth", Number(note.width));
            Say(out, u"imageHeight", Number(note.height));
            return out;
        }

        // 82AC75C0: the name of a picture ends with its size, as in Letter_x512y256
        std::pair<int32_t, int32_t> SizeInName(const std::u16string& name)
        {
            const std::u16string folded = Folded(name);
            const size_t none = std::u16string::npos, y = folded.rfind(u'y'), x = y == 0 ? none : folded.rfind(u'x', y == none ? none : y - 1);
            const size_t from = x == none ? 0 : x + 1, to = y == none ? 0 : y;
            const std::u16string width = to > from ? name.substr(from, to - from) : std::u16string(), height = name.substr(y == none ? 0 : y + 1);
            const int32_t wide = IsNumber(width) ? ParseInt(width) : 0;
            return wide > 0 && IsNumber(height) ? std::pair{ wide, ParseInt(height) } : std::pair{ 0, 0 };
        }

        // 82AC7BD8: a note goes over as many pages as it needs
        void AddPagesOfNote(ScriptMachine& m, EngineState& state, ScriptObject& notes, const Members& info)
        {
            const ScriptName record = info.Get<ScriptName>(u"Title"), picture = info.Get<ScriptName>(u"Bitmap");
            NoteText whole{ record, LineText(m, state, record), Replaced(LineText(m, state, info.Get<ScriptName>(u"Text")), u"\n", u"<br/>"), picture == ScriptName{} ? u"" : u"..." };
            std::tie(whole.width, whole.height) = SizeInName(m.World().Names().Text(picture));
            const Texts parts = SplitTexts(m, state, notes, { TextOfNote(m, notes, whole) });
            const size_t count = std::max<size_t>(parts.size(), 1);
            const int32_t first = List(m, notes, u"Pages").count;
            for (size_t i = 0; i < count; i++)
                AddEntry(m, notes, u"Pages");
            if (record == Newest(m, notes))
                OpenAtPage(m, state, notes, first), Newest(m, notes) = {};
            for (size_t i = 0; i < count; i++)
            {
                const Members page = Entry(m, notes, u"Pages", first + int32_t(i));
                page.Get<ScriptName>(u"RecordID") = record;
                if (i == 0)
                {
                    page.Get<std::u16string>(u"Header") = LineText(m, state, record);
                    page.Get<ScriptName>(u"BitmapReference") = picture;
                    const Members size = page.Inside(u"BitmapSize");
                    size.Get<int32_t>(u"X") = whole.width, size.Get<int32_t>(u"Y") = whole.height;
                }
                if (i < parts.size())
                    page.Get<std::u16string>(u"Text") = parts[i];
            }
        }

        std::u16string TaskText(ScriptMachine& m, EngineState& state, ScriptObject& tasks, int32_t i) // 82AC9920
        {
            constexpr uint8_t kDone = 2;
            const Members task = Entry(m, tasks, kRecords, i), style = Inside(m, tasks, u"PageStyle"); // an ObjectivesPageStyle is a BookPageStyle with more
            const uint8_t is = task.Get<uint8_t>(u"State");
            const int32_t most = task.Get<int32_t>(u"MaxCount");
            std::u16string header = LineText(m, state, task.Get<ScriptName>(u"TitleId"));
            if (most > 1 && is != kDone)
                header += u" " + Number(task.Get<int32_t>(u"Count")) + u"/" + Number(most);
            std::u16string out;
            Say(out, u"identifier", m.World().Names().Text(task.Get<ScriptName>(u"TitleId")));
            Say(out, u"selected", false);
            Say(out, u"strikeout", Number(is == kDone));
            Say(out, u"header", header);
            SayStyle(out, style.Inside(u"Header"), u"headerHeight", u"headerColor", false);
            Say(out, u"text", is == kDone ? std::u16string() : LineText(m, state, task.Get<ScriptName>(u"TextID")));
            SayStyle(out, style.Inside(u"Text"), u"textHeight", u"textColor", false);
            constexpr uint8_t kOther = 3;
            Say(out, u"image", AddressOf(m, Entry(m, tasks, u"StateIcons", std::min(is, kOther)).Get<ScriptObject*>(u"Page")));
            Say(out, u"imageWidth", Number(style.Get<int32_t>(u"IconWidth")));
            Say(out, u"imageHeight", Number(style.Get<int32_t>(u"IconHeight")));
            return out;
        }

        void AddPagesOfTasks(ScriptMachine& m, EngineState& state, ScriptObject& tasks, uint8_t which) // 82AC9590
        {
            std::vector<int32_t> places;
            Texts texts;
            for (int32_t i = 0; i < List(m, tasks, kRecords).count; i++)
                if (const Members task = Entry(m, tasks, kRecords, i); task.Get<uint8_t>(u"State") == which && IsTaskWanted(m, state, task))
                    texts.push_back(TaskText(m, state, tasks, i)), places.push_back(i);
            int32_t from = 0;
            for (const std::u16string& part : SplitTexts(m, state, tasks, texts))
            {
                if (!IsNumber(part))
                    continue;
                const int32_t last = ParseInt(part);
                const Members page = AddEntry(m, tasks, u"Pages");
                ScriptArray& on = page.Get<ScriptArray>(u"Indexes");
                if (from > last)
                    continue;
                if (last >= int32_t(places.size()))
                    throw ScriptError("a film that puts tasks on a page that there are not");
                ResizeArray(page.ElementOf(u"Indexes"), on, last - from + 1);
                std::copy(places.begin() + from, places.begin() + last + 1, reinterpret_cast<int32_t*>(on.data));
                from = last + 1;
            }
        }

        bool SpreadTips(ScriptMachine& m, EngineState& state, ScriptObject& tips) // 82AD1FC0
        {
            Empty(m, tips, u"Pages");
            Texts texts;
            for (int32_t i = 0; i < List(m, tips, kRecords).count; i++)
                texts.push_back(TipText(m, state, tips, i));
            const auto newest = [&] { // the last one, as the original looks for it
                int32_t found = -1;
                for (int32_t i = 0; i < List(m, tips, kRecords).count; i++)
                    if (RecordAt(m, tips, Kind::Tips, i) == Newest(m, tips))
                        found = i;
                return found;
            }();
            const Texts parts = SplitTexts(m, state, tips, texts);
            int32_t open = -1;
            for (size_t i = 0; i < parts.size(); i++)
                if (IsNumber(parts[i]))
                {
                    const int32_t last = ParseInt(parts[i]);
                    ScriptArray& pages = Field<ScriptArray>(m, tips, u"Pages");
                    InsertInArray(ElementOf(m, tips, u"Pages"), pages, pages.count, 1);
                    reinterpret_cast<int32_t*>(pages.data)[pages.count - 1] = last;
                    if (newest >= last)
                        open = int32_t(i);
                }
            if (open > -1)
                OpenAtPage(m, state, tips, open), Newest(m, tips) = {};
            return true;
        }

        bool SpreadNotes(ScriptMachine& m, EngineState& state, ScriptObject& notes) // 82AC7928
        {
            ScriptObject* const known = m.Use(Field<ScriptObject*>(m, notes, u"RecordProvider"));
            if (!known)
                return false;
            Empty(m, notes, u"Pages");
            const ScriptArray& infos = Field<ScriptArray>(m, *known, kRecords);
            for (int32_t i = 0; i < List(m, notes, kRecords).count; i++)
                for (int32_t k = 0; k < infos.count; k++)
                    if (const Members info = InList(m, *known, kRecords, infos, k); info.Get<ScriptName>(u"Title") == RecordAt(m, notes, Kind::Notes, i))
                    {
                        AddPagesOfNote(m, state, notes, info);
                        break;
                    }
            return true;
        }

        bool SpreadTasks(ScriptMachine& m, EngineState& state, ScriptObject& tasks) // 82AC9458: first those of one state, then those of the next
        {
            const ScriptArray& all = List(m, tasks, kRecords);
            const size_t size = ElementOf(m, tasks, kRecords).element_size;
            const auto is = [&](int32_t i) { return Entry(m, tasks, kRecords, i).Get<uint8_t>(u"State"); };
            for (int32_t end = all.count - 1, next = 0; end > 0; end = next, next = 0)
                for (int32_t i = 0; i < end; i++)
                    if (is(i) > is(i + 1))
                        std::swap_ranges(all.data + i * size, all.data + (i + 1) * size, all.data + (i + 1) * size), next = i;
            Empty(m, tasks, u"Pages");
            for (uint8_t which = 0; which < 3; which++)
                AddPagesOfTasks(m, state, tasks, which);
            return true;
        }

        bool SpreadMysteries(ScriptMachine& m, EngineState& state, ScriptObject& mysteries, bool now) // 82AD31D8: each has its page already
        {
            if (Newest(m, mysteries) == ScriptName{})
                return false;
            if (const int32_t place = PlaceOf(m, mysteries, Kind::Mysteries, Newest(m, mysteries)); place >= 0)
            {
                OpenAtPage(m, state, mysteries, place);
                if (!now)
                    ForgetRecords(m, mysteries, Forget::Unseen);
                Newest(m, mysteries) = {};
            }
            return true;
        }

        // 82AD33B0: those on the pages beside come while the game goes on
        void LoadMystery(ScriptMachine& m, EngineState& state, ScriptObject& mysteries, const std::u16string& film)
        {
            std::u16string package = film.substr(0, film.find(u'.'));
            if (state.has_package && !state.has_package(package))
                package += u"_SF"; // as it is on the disc
            if (!state.load_package || (state.has_package && !state.has_package(package)))
                return;
            ScriptArray& pending = Field<ScriptArray>(m, mysteries, u"PendingPackages");
            const auto place = [&m, &mysteries, package] {
                const ScriptArray& all = Field<ScriptArray>(m, mysteries, u"PendingPackages");
                const auto *first = reinterpret_cast<const std::u16string*>(all.data), *end = first + all.count, *at = std::find(first, end, package);
                return at == end ? -1 : int32_t(at - first);
            };
            if (place() >= 0)
                return;
            InsertInArray(ElementOf(m, mysteries, u"PendingPackages"), pending, pending.count, 1);
            reinterpret_cast<std::u16string*>(pending.data)[pending.count - 1] = package;
            state.load_package(package, [&m, &mysteries, place](ScriptObject*) { // 82AD3590
                const int32_t at = place();
                if (at < 0)
                    return;
                RemoveFromArray(ElementOf(m, mysteries, u"PendingPackages"), Field<ScriptArray>(m, mysteries, u"PendingPackages"), at, 1);
                for (int32_t i = 0; i < List(m, mysteries, kRecords).count; i++)
                {
                    const Members record = Entry(m, mysteries, kRecords, i);
                    if (ScriptObject*& renderer = record.Get<ScriptObject*>(u"Renderer"); !renderer)
                        renderer = As(m, m.World().Find(m.World().Names().Text(record.Get<ScriptName>(u"Identifier"))), u"GFxUI.SwfMovie");
                }
            });
        }

        // Function 308: what is on a page
        Texts TextsOn(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page)
        {
            const Kind kind = KindOf(m, content);
            const int32_t count = kind == Kind::Maps ? 0 : List(m, content, kRecords).count; // maps are kept elsewhere
            Texts out;
            switch (kind)
            {
            case Kind::Pictures: // 82AEAEA8
            {
                ScriptObject* const film = Entry(m, content, kRecords, page / 2).Get<ScriptObject*>(page % 2 ? u"RightPage" : u"LeftPage");
                out.push_back(film ? FilmText(m, PathOf(m, film), film) : std::u16string());
                break;
            }
            case Kind::Tips: // 82AD1DD8
            {
                const int32_t* const last = reinterpret_cast<const int32_t*>(List(m, content, u"Pages").data);
                for (int32_t i = page > 0 ? last[page - 1] + 1 : 0, end = std::min(last[page] + 1, count); i < end; i++)
                    out.push_back(TipText(m, state, content, i));
                break;
            }
            case Kind::Notes: // 82AC7A88
            {
                const Members one = Entry(m, content, u"Pages", page), size = one.Inside(u"BitmapSize");
                const ScriptName picture = one.Get<ScriptName>(u"BitmapReference");
                out.push_back(TextOfNote(m, content, { one.Get<ScriptName>(u"RecordID"), one.Get<std::u16string>(u"Header"), one.Get<std::u16string>(u"Text"),
                                                       picture == ScriptName{} ? std::u16string() : u"img://" + m.World().Names().Text(picture), size.Get<int32_t>(u"X"), size.Get<int32_t>(u"Y") }));
                break;
            }
            case Kind::Mysteries: // 82AD2ED8
            {
                const int32_t from = std::max(page, 0), end = std::min(from + 1, count);
                for (int32_t i = std::max(from - 2, 0); i < std::min(end + 2, count); i++)
                    if (!Entry(m, content, kRecords, i).Get<ScriptObject*>(u"Renderer"))
                        LoadMystery(m, state, content, m.World().Names().Text(Entry(m, content, kRecords, i).Get<ScriptName>(u"Identifier")));
                for (int32_t i = from; i < end; i++)
                {
                    const Members record = Entry(m, content, kRecords, i);
                    const std::u16string name = m.World().Names().Text(record.Get<ScriptName>(u"Identifier"));
                    if (ScriptObject*& film = record.Get<ScriptObject*>(u"Renderer"); !film)
                        film = FilmByName(m, state, name);
                    out.push_back(FilmText(m, name, record.Get<ScriptObject*>(u"Renderer")));
                }
                break;
            }
            case Kind::Tasks: // 82AC92A0
            {
                const ScriptArray& on = Entry(m, content, u"Pages", page).Get<ScriptArray>(u"Indexes");
                for (int32_t i = 0; i < on.count; i++)
                    out.push_back(TaskText(m, state, content, reinterpret_cast<const int32_t*>(on.data)[i]));
                break;
            }
            case Kind::Maps:
                if (ScriptObject* const maps = Maps(m, state))
                    return TextsOfMap(m, state, content, *maps, page / 2);
                break;
            case Kind::None: break;
            }
            return out;
        }

        // 82AE8FE8: the first record on the next page that has one, by its place among all
        int32_t FirstRecordFrom(ScriptMachine& m, EngineState& state, ScriptObject& content, const std::vector<ScriptName>& all, int32_t page, int32_t step)
        {
            for (page += step; page >= 0 && page < PagesOf(m, state, content); page += step)
                if (const std::vector<ScriptName> on = RecordsOn(m, state, content, page); !on.empty())
                    return int32_t(std::ranges::find(all, on[0]) - all.begin());
            return -1;
        }

        ScriptName UsualRecordBeside(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptName record, Neighbour which) // 82AE99D0
        {
            const int32_t page = PageOfRecord(m, state, content, record);
            if (page == -1)
                return {};
            const std::vector<ScriptName> all = RecordsOn(m, state, content, -1);
            const int32_t count = int32_t(all.size()), at = int32_t(std::ranges::find(all, record) - all.begin()), step = Field<int32_t>(m, content, u"NextPageStep");
            if (at == count)
                return {};
            const int32_t to = which == Neighbour::PageBefore ? FirstRecordFrom(m, state, content, all, page, -step)
                             : which == Neighbour::PageAfter  ? FirstRecordFrom(m, state, content, all, page, step)
                             : which == Neighbour::Before     ? std::max(at - 1, 0)
                                                              : std::min(at + 1, count - 1);
            return to == -1 || to == at || to >= count ? ScriptName{} : all[size_t(to)];
        }

        void ChooseFirst(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page) // 82AE6860
        {
            int32_t taken = -1;
            ScriptName found;
            for (const ScriptName record : RecordsOn(m, state, content, -1))
            {
                if (const int32_t its = PageOfRecord(m, state, content, record); taken == -1 || its <= page + 1)
                    taken = its, found = record;
                if (taken >= page)
                    break;
            }
            if (taken != -1)
                Field<ScriptName>(m, content, u"ActiveRecordID") = found;
        }
    }

    Members VisiblePage(ScriptMachine& m, ScriptObject& content, int32_t place)
    {
        const ObjectVariable& pages = VariableOf(m, *m.Use(&content)->type, u"VisiblePages");
        return Members(m, *pages.structure, content.data + pages.offset + size_t(place) * pages.element_size);
    }

    bool IsTaskWanted(ScriptMachine& m, EngineState& state, const Members& task)
    {
        static constexpr const char16_t* kLevels[] = { u"bEasy", u"bNormal", u"bHard" };
        ScriptObject* const game = GameOf(m, state);
        const size_t level = game ? AdventureDifficulty(m, state, *game) : std::size(kLevels);
        return level < std::size(kLevels) && task.Get<bool>(kLevels[level]);
    }

    bool HasSomething(ScriptMachine& m, EngineState& state, ScriptObject& content)
    {
        switch (KindOf(m, content))
        {
        case Kind::None: return false;
        case Kind::Maps: return !MapsOf(m, state).empty(); // 82ACC410
        case Kind::Tasks: // 82AC9240
            for (int32_t i = 0; i < List(m, content, kRecords).count; i++)
                if (IsTaskWanted(m, state, Entry(m, content, kRecords, i)))
                    return true;
            return false;
        default: return List(m, content, kRecords).count > 0; // 82AB7948
        }
    }

    int32_t PagesOf(ScriptMachine& m, EngineState& state, ScriptObject& content)
    {
        switch (KindOf(m, content))
        {
        case Kind::None: return 0;
        case Kind::Pictures: return List(m, content, kRecords).count * 2;
        case Kind::Mysteries: return List(m, content, kRecords).count;
        case Kind::Maps: return int32_t(MapsOf(m, state).size()) * 2; // 82ACB100
        default: return List(m, content, u"Pages").count;
        }
    }

    int32_t PageOfRecord(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptName record)
    {
        const Kind kind = KindOf(m, content);
        if (kind == Kind::None || IsDirty(m, content))
            return -1;
        const auto first_page = [&](const auto& fits) {
            for (int32_t i = 0; i < List(m, content, u"Pages").count; i++)
                if (fits(i))
                    return i;
            return -1;
        };
        const auto place = [&] { return record == ScriptName{} ? -1 : PlaceOf(m, content, kind, record); };
        switch (kind)
        {
        case Kind::Pictures: // 82AEB068. Of the double pages it looks at every other one.
            for (int32_t i = 0; i < List(m, content, kRecords).count; i += 2)
                for (const auto& [side, more] : { std::pair{ u"LeftPage", 0 }, { u"RightPage", 1 } })
                    if (ScriptObject* const film = Entry(m, content, kRecords, i).Get<ScriptObject*>(side); film && Folded(m.World().Names().Text(record)) == Folded(PathOf(m, film)))
                        return i + more;
            return -1;
        case Kind::Tips: // 82AD23A0
        {
            const int32_t at = place();
            return at < 0 ? -1 : first_page([&](int32_t i) { return at <= reinterpret_cast<const int32_t*>(List(m, content, u"Pages").data)[i]; });
        }
        case Kind::Notes: return first_page([&](int32_t i) { return Entry(m, content, u"Pages", i).Get<ScriptName>(u"RecordID") == record; }); // 82AC8248
        case Kind::Mysteries: return PlaceOf(m, content, kind, record); // 82AD38E0
        case Kind::Tasks:                                               // 82AC9CA8
        {
            const int32_t at = place();
            return at < 0 ? -1 : first_page([&](int32_t i) {
                const ScriptArray& on = Entry(m, content, u"Pages", i).Get<ScriptArray>(u"Indexes");
                return at <= (on.count ? reinterpret_cast<const int32_t*>(on.data)[on.count - 1] : throw ScriptError("a page without tasks"));
            });
        }
        default: // 82ACD1A0
        {
            const std::vector<Members> maps = MapsOf(m, state);
            for (size_t i = 0; i < maps.size(); i++)
                if (Folded(maps[i].Get<std::u16string>(u"PathName")) == Folded(m.World().Names().Text(record)))
                    return int32_t(i) * 2;
            return -1;
        }
        }
    }

    std::vector<ScriptName> RecordsOn(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page)
    {
        const Kind kind = KindOf(m, content);
        if (kind == Kind::None || kind == Kind::Pictures) // 82AE7238 of the first; the second has none of its own
            return {};
        std::vector<ScriptName> out;
        if (kind == Kind::Maps) // 82ACD0F0
        {
            const std::vector<Members> maps = MapsOf(m, state);
            for (size_t i = 0; i < maps.size(); i++)
                if (const ScriptName name = NameOfMap(m, maps[i]); (page == -1 || page == int32_t(i) * 2) && std::ranges::find(out, name) == out.end())
                    out.push_back(name);
            return out;
        }
        for (int32_t i = 0; i < List(m, content, kRecords).count; i++)
        {
            const ScriptName record = RecordAt(m, content, kind, i);
            if (kind == Kind::Tasks && !IsTaskWanted(m, state, Entry(m, content, kRecords, i)))
                continue;
            if ((page == -1 || PageOfRecord(m, state, content, record) == page) && std::ranges::find(out, record) == out.end())
                out.push_back(record);
        }
        return out;
    }

    ScriptName RecordBeside(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptName record, Neighbour which)
    {
        const bool by_page = which == Neighbour::PageBefore || which == Neighbour::PageAfter;
        switch (KindOf(m, content))
        {
        case Kind::Pictures: return {}; // 82A801D0
        case Kind::None: return UsualRecordBeside(m, state, content, record, which);
        case Kind::Maps: // 82ACD248: the floor above or below
        {
            if (by_page)
                return UsualRecordBeside(m, state, content, record, which);
            const std::vector<Members> maps = MapsOf(m, state);
            const int32_t now = VisiblePage(m, content, 0).Get<int32_t>(u"PageIdx") / 2, count = int32_t(maps.size());
            if (now < 0 || now >= count)
                return {};
            const int32_t next = maps[size_t(now)].Get<int32_t>(which == Neighbour::Before ? u"UpMap" : u"DownMap");
            if (next < -1)
                throw ScriptError("a map before the first");
            return next == -1 || next >= count ? ScriptName{} : NameOfMap(m, maps[size_t(next)]);
        }
        case Kind::Tasks:                                            // 82AC9D88
            if (!by_page)
                return {};
            for (;;)
            {
                record = UsualRecordBeside(m, state, content, record, which);
                const int32_t place = PlaceOf(m, content, Kind::Tasks, record);
                if (place < 0 || IsTaskWanted(m, state, Entry(m, content, kRecords, place)))
                    return record;
            }
        default: return by_page ? UsualRecordBeside(m, state, content, record, which) : ScriptName{}; // 82AD2468
        }
    }

    bool SpreadOverPages(ScriptMachine& m, EngineState& state, ScriptObject& content, bool now)
    {
        switch (KindOf(m, content))
        {
        case Kind::Mysteries: return SpreadMysteries(m, state, content, now);
        case Kind::Tips: return now && SpreadTips(m, state, content);
        case Kind::Notes: return now && SpreadNotes(m, state, content);
        case Kind::Tasks: return now && SpreadTasks(m, state, content);
        default: return !IsDirty(m, content); // 82AB7988
        }
    }

    void PaintPages(ScriptMachine& m, EngineState& state, ScriptObject& content) // 82AE9610
    {
        for (int32_t i = 0; i < 3; i++)
        {
            const Members page = VisiblePage(m, content, i);
            const int32_t index = page.Get<int32_t>(u"PageIdx"), player = page.Get<int32_t>(u"PlayerIdx");
            const ScriptArray &films = List(m, content, u"Players"), &materials = List(m, content, u"Materials");
            if (index == -1 || player == -1 || player >= films.count || i >= materials.count || !m.Use(At(materials, i)))
                continue;
            if (player < 0)
                throw ScriptError("a page without a film");
            Texts texts;
            if (index >= 0 && index < PagesOf(m, state, content))
                texts = TextsOn(m, state, content, index);
            ScriptObject* const film = m.Use(At(films, player));
            SetPage(m, state, film ? *film : throw ScriptError("a page without a film"), page.Get<bool>(u"bIsLeft"), texts);
            ScriptObject* const texture = Field<ScriptObject*>(m, *film, u"RenderTexture");
            SetMaterialTexture(m, *At(materials, i), Field<ScriptName>(m, content, u"MaterialTextureParamName"), texture);
            if (texture)
                Field<bool>(m, *texture, u"bCleared") = false;
        }
    }

    bool MayTurn(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptObject& scenery, const Members& action)
    {
        const ScriptName wanted = action.Get<ScriptName>(u"AnimName");
        const auto is = [&](const char16_t* which) { return wanted == Inside(m, scenery, which).Get<ScriptName>(u"AnimName"); };
        if (is(u"ActionPrevPage"))
            return VisiblePage(m, content, 0).Get<int32_t>(u"PageIdx") > 0;
        return is(u"ActionNextPage") && VisiblePage(m, content, 1).Get<int32_t>(u"PageIdx") < PagesOf(m, state, content) - 1;
    }

    void ForgetRecords(ScriptMachine& m, ScriptObject& content, Forget what)
    {
        const Kind kind = KindOf(m, content);
        if (kind == Kind::Maps) // 82ACC628
        {
            if (what == Forget::All)
                Empty(m, content, u"Cache");
            Field<bool>(m, content, u"bNeedDeduceCurrentMap") = true;
        }
        if (kind != Kind::Mysteries) // 82AD2E40
            return;
        const int32_t left = VisiblePage(m, content, 0).Get<int32_t>(u"PageIdx");
        for (int32_t i = 0; i < List(m, content, kRecords).count; i++)
            if (what == Forget::All || i < left || i > left + 1)
                Entry(m, content, kRecords, i).Get<ScriptObject*>(u"Renderer") = nullptr;
        Empty(m, content, u"PendingPackages");
    }

    void ClosePageFilms(ScriptMachine& m, EngineState& state, ScriptObject& content)
    {
        ScriptArray& films = Field<ScriptArray>(m, content, u"Players");
        while (films.count > 0)
        {
            ScriptObject* const film = At(films, films.count - 1);
            RemoveFromArray(ElementOf(m, content, u"Players"), films, films.count - 1, 1);
            if (film)
                CloseMovie(m, state, *m.Use(film), true), Field<ScriptObject*>(m, *film, u"RenderTexture") = nullptr;
        }
    }

    void ClearPages(ScriptMachine& m, ScriptObject& content)
    {
        if (content.pending_kill)
            return;
        const ScriptArray& textures = List(m, content, u"RenderTargets");
        for (int32_t i = 0; i < textures.count; i++)
            if (ScriptObject* const texture = m.Use(At(textures, i)); texture && !texture->pending_kill)
                Field<bool>(m, *texture, u"bCleared") = true; // the renderer paints it with its ClearColor
    }

    namespace
    {
        // 82AC7898: what is written in all notes is in a package of its own, which comes while the game goes on
        void LoadNotes(ScriptMachine& m, EngineState& state, ScriptObject& content)
        {
            std::u16string package = u"NotesRecords"; // 82AC86C8
            if (state.has_package && !state.has_package(package) && state.has_package(package + u"_SF"))
                package += u"_SF"; // as it is on the disc
            if (!state.load_package)
                throw NotWritten("loading a package while the game goes on");
            state.load_package(package, [&m, &state, &content](ScriptObject* there) { // 82AC7558
                if (!there)
                    return m.Warn("the texts of the notes can't be loaded");
                const DefinitionId kind = m.Program().Find(u"SHGame.NotesRecordProvider");
                ScriptObject* texts = FindObject(m, u"NotesRecords.Records", Persons::ClassObject(m, kind), true); // 82AC8850
                if (!texts)
                    texts = m.MakeObject(kind, state.transient, u"Records", nullptr);
                Field<ScriptObject*>(m, content, u"RecordProvider") = texts;
            });
        }
    }

    void ContentAdded(ScriptMachine& m, EngineState& state, ScriptObject& content)
    {
        switch (KindOf(m, content))
        {
        case Kind::Notes: return LoadNotes(m, state, content);
        case Kind::Maps: return HearOfMaps(m, state, &content);                // 82ACC450
        default: break;
        }
    }

    void ContentRemoved(ScriptMachine& m, EngineState& state, ScriptObject& content)
    {
        if (KindOf(m, content) == Kind::Maps)
            HearOfMaps(m, state, nullptr); // 82ACC548
    }

    void ContentOpens(ScriptMachine& m, EngineState& state, ScriptObject& content)
    {
        if (KindOf(m, content) == Kind::Maps)
            if (ScriptObject* const maps = Maps(m, state)) // 82ACC5C0
            {
                if (std::exchange(Field<bool>(m, content, u"bNeedSortMaps"), false))
                    SortMaps(m, *maps);
                if (std::exchange(Field<bool>(m, content, u"bNeedDeduceCurrentMap"), false))
                    OpenAtPage(m, state, content, MapAroundPlayer(m, *maps) * 2);
            }
        if (Is(m, content, u"SHGame.DiaryContent")) // 82AC5D18
            CountOne(m, state, (u"diary.displayed." + m.World().Names().Text(Field<ScriptName>(m, content, u"Identifier"))).c_str());
    }

    void OpenAtPage(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page)
    {
        const int32_t last = PagesOf(m, state, content) - 1, even = std::max(page - page % 2, 0), first = std::min(even, last - last % 2);
        const auto index = [&](int32_t i) -> int32_t& { return VisiblePage(m, content, i).Get<int32_t>(u"PageIdx"); };
        index(0) = page - page % 2 < 0 ? 0 : first, index(1) = index(0) + 1, index(2) = -1;
    }

    void ChooseRecord(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page)
    {
        const ScriptName active = Field<ScriptName>(m, content, u"ActiveRecordID");
        if (active == ScriptName{})
            return ChooseFirst(m, state, content, page);
        if (const int32_t its = PageOfRecord(m, state, content, active); its < page || its > page + 1)
            OpenAtPage(m, state, content, its);
    }

    ScriptObject* MakePageFilm(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t place)
    {
        ScriptObject* const info = Field<ScriptObject*>(m, content, u"MovieInfo");
        if (!info)
            return nullptr;
        ScriptObject* const wanted = Field<ScriptObject*>(m, content, u"PlayerClass");
        const DefinitionId cls = wanted ? wanted->stored : m.Program().Find(u"SHGame.BookMovie");
        const std::u16string name = u"BookMovie_" + m.World().Names().Text(Field<ScriptName>(m, content, u"Identifier")) + u"_" + Number(place);
        ScriptObject* const film = m.MakeObject(cls, &content, name, nullptr, 0, nullptr, true); // in the place of the one before
        if (!film)
            throw ScriptError("a film that cannot be made");
        const ScriptArray& textures = List(m, content, u"RenderTargets");
        Field<ScriptObject*>(m, *film, u"MovieInfo") = info;
        Field<ScriptObject*>(m, *film, u"RenderTexture") = place < textures.count ? At(textures, place) : throw ScriptError("a page without its texture");
        StartMovie(m, state, *film, false);
        AdvanceFilm(m, state, *film, 0.0f);
        Append(m, content, u"Players", film);
        return film;
    }
}
