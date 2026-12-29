#include "diary.h"

#include "components.h"
#include "level_steps.h"
#include "notices.h"
#include "scalar_math.h"
#include "sequences.h"
#include "statistics.h"
#include "text.h"

#include <algorithm>
#include <string>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject* PartOfGame(ScriptMachine& m, EngineState& state, const char16_t* name)
        {
            ScriptObject* const game = GameOf(m, state);
            return game ? m.Use(Field<ScriptObject*>(m, *game, name)) : nullptr;
        }

        // 82AE8748 (function 304): the open book, if it has the name, or the first that does
        ScriptObject* BookNamed(ScriptMachine& m, ScriptObject& shelf, ScriptName name)
        {
            const auto fits = [&](ScriptObject* book) { return book && Field<ScriptName>(m, *m.Use(book), u"Identifier") == name; };
            if (ScriptObject* const open = Field<ScriptObject*>(m, shelf, u"CurrentBook"); fits(open))
                return open;
            const ScriptArray& all = Field<ScriptArray>(m, shelf, u"Books");
            for (int32_t i = 0; i < all.count; i++)
                if (fits(At(all, i)))
                    return At(all, i);
            return nullptr;
        }

        // 82AC5E20
        void OpenDiary(ScriptMachine& m, EngineState& state, ScriptObject& teller) { m.Event(teller, u"OpenDiary", FirstPlayer(m, state)); }

        // What each part does once something is in it: 82AC5D28 and what follows its callers
        void Count(ScriptMachine& m, EngineState& state, ScriptObject& part)
        {
            const std::u16string what = u"diary.collected." + m.World().Names().Text(Field<ScriptName>(m, part, u"Identifier"));
            CountOne(m, state, what.c_str());
        }

        void Finish(ScriptMachine& m, EngineState& state, ScriptObject& part, bool open)
        {
            Field<int32_t>(m, part, u"TimeStamp") = WholeNumber(Field<float>(m, *WorldInfo(state), u"RealTimeSeconds"));
            Field<bool>(m, part, u"bDirty") = true;
            if (open)
                OpenDiary(m, state, part);
        }

        void SayNew(ScriptMachine& m, EngineState& state, ScriptObject& part)
        {
            if (ScriptObject* const screen = Notices(m, state))
                ShowNewIcon(m, state, *screen, AddressOf(m, Field<ScriptObject*>(m, part, u"BookIcon")), true);
        }

        const ScriptName* NamesIn(const ScriptArray& list) { return reinterpret_cast<const ScriptName*>(list.data); }
        bool Has(const ScriptArray& list, ScriptName name) { return std::find(NamesIn(list), NamesIn(list) + list.count, name) != NamesIn(list) + list.count; }

        // 82ACBD38. Only for maps that the player has already.
        void InsertMaps(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptArray& maps = Field<ScriptArray>(m, op, u"Maps");
            ScriptObject*& first = Field<ScriptObject*>(m, op, u"Map");
            ScriptObject* const keeper = maps.count || first ? PartOfGame(m, state, u"MapWorker") : nullptr;
            if (!keeper)
                return;
            if (!maps.count) // 82ACBE28
            {
                Append(m, op, u"Maps", first);
                first = nullptr;
            }
            for (int32_t i = 0; i < maps.count; i++) // 82ACF2A0
            {
                ScriptObject* const map = At(maps, i);
                if (!map)
                    continue;
                const std::u16string path = Folded(PathOf(m, map));
                const ScriptArray& all = Field<ScriptArray>(m, *keeper, u"CollectedMaps");
                bool there = false; // 82ACF4E0
                for (int32_t k = 0; k < all.count && !there; k++)
                    there = Folded(InList(m, *keeper, u"CollectedMaps", all, k).Get<std::u16string>(u"PathName")) == path;
                if (!there)
                    throw NotWritten("a map that is new to the player");
                if (i == 0 && Field<bool>(m, op, u"bOpenDiary"))
                    OpenDiary(m, state, *keeper);
                Field<bool>(m, *keeper, u"bForceUpdate") = true;
            }
        }

        // 82AC6E48, 82AE8D10 (function 324): whether the player can open the diary
        void AllowDiary(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const shelf = PartOfGame(m, state, u"BookCase");
            if (!shelf)
                return;
            const ScriptName diary = m.NameFrom(u"Diary");
            ScriptArray& forbidden = Field<ScriptArray>(m, *shelf, u"ForbiddenBooks");
            const ObjectVariable& element = ElementOf(m, *shelf, u"ForbiddenBooks");
            if (Links(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0))
            {
                for (int32_t i = forbidden.count - 1; i >= 0; i--)
                    if (NamesIn(forbidden)[i] == diary)
                        RemoveFromArray(element, forbidden, i, 1);
            }
            else if (!Has(forbidden, diary))
            {
                InsertInArray(element, forbidden, forbidden.count, 1);
                reinterpret_cast<ScriptName*>(forbidden.data)[forbidden.count - 1] = diary;
            }
        }

        // 82AE07B8
        void Subtitle(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const screen = Notices(m, state);
            const ScriptName line = Field<ScriptName>(m, op, u"TextID");
            if (screen && line != ScriptName{})
            {
                const int32_t inputs = Links(m, op, u"InputLinks").count;
                if (inputs > 0 && HasImpulse(m, op, 0))
                    ShowSubtitle(m, state, *screen, line, Field<float>(m, op, u"DisplayFor"), 0.0f);
                else if (inputs > 1 && HasImpulse(m, op, 1))
                    HideSubtitle(m, *screen, line);
            }
            CallTargets(m, state, op);
        }
    }

    ScriptObject* DiaryPart(ScriptMachine& m, EngineState& state, const char16_t* name, const char16_t* kind)
    {
        ScriptObject* const shelf = PartOfGame(m, state, u"BookCase");
        ScriptObject* const book = shelf ? As(m, BookNamed(m, *shelf, m.NameFrom(u"Diary")), u"SHGame.DiaryBook") : nullptr; // 82AC5C38
        if (!book)
            return nullptr;
        const ScriptName wanted = m.NameFrom(name);
        const ScriptArray& all = Field<ScriptArray>(m, *book, u"Contents"); // 82AE7900
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const part = At(all, i); !part)
                throw ScriptError("a book with a part missing");
            else if (Field<ScriptName>(m, *m.Use(part), u"Identifier") == wanted)
                return As(m, part, kind);
        return nullptr;
    }

    void AddTip(ScriptMachine& m, EngineState& state, ScriptObject& tips, ScriptName brief, ScriptName full, bool notify, bool open)
    {
        ScriptArray& all = Field<ScriptArray>(m, tips, u"Records");
        for (int32_t i = 0; i < all.count; i++)
            if (InList(m, tips, u"Records", all, i).Get<ScriptName>(u"BriefTextID") == brief)
                return;
        Field<ScriptName>(m, tips, u"LastAddedRecord") = brief;
        constexpr float kShown = 5.0f; // seconds
        if (ScriptObject* const screen = notify ? Notices(m, state) : nullptr)
            ShowBriefText(m, state, *screen, brief, kShown);
        if (full == ScriptName{})
            return;
        InsertInArray(ElementOf(m, tips, u"Records"), all, all.count, 1);
        const Members one = InList(m, tips, u"Records", all, all.count - 1);
        one.Get<ScriptName>(u"BriefTextID") = brief, one.Get<ScriptName>(u"FullTextID") = full;
        Count(m, state, tips);
        Finish(m, state, tips, open);
    }

    void AddNote(ScriptMachine& m, EngineState& state, ScriptObject& notes, ScriptName note, bool notify, bool open)
    {
        ScriptArray& all = Field<ScriptArray>(m, notes, u"Records");
        if (note == ScriptName{} || Has(all, note))
            return;
        InsertInArray(ElementOf(m, notes, u"Records"), all, all.count, 1);
        reinterpret_cast<ScriptName*>(all.data)[all.count - 1] = note;
        Field<ScriptName>(m, notes, u"LastAddedRecord") = note;
        if (notify)
            SayNew(m, state, notes);
        Count(m, state, notes);
        Finish(m, state, notes, open);
    }

    void AddMystery(ScriptMachine& m, EngineState& state, ScriptObject& mysteries, ScriptObject* film, const ScriptArray& tags, bool notify, bool open)
    {
        if (!film)
            return m.Warn("a mystery without a film");
        const ScriptName name = m.NameFrom(PathOf(m, film));
        ScriptArray& all = Field<ScriptArray>(m, mysteries, u"Records");
        const auto record = [&](int32_t i) { return InList(m, mysteries, u"Records", all, i); };
        bool there = false;
        for (int32_t i = 0; i < all.count && !there; i++)
            there = record(i).Get<ScriptName>(u"Identifier") == name;
        if (!there)
        {
            // Behind the last one with its first tag, or with its second if no other has the first, and so on; otherwise at the end
            const int32_t at = [&] {
                for (int32_t t = 0; t < tags.count; t++)
                    for (int32_t i = all.count - 1; i >= 0; i--)
                        if (Has(record(i).Get<ScriptArray>(u"Tags"), NamesIn(tags)[t]))
                            return i + 1;
                return all.count;
            }();
            InsertInArray(ElementOf(m, mysteries, u"Records"), all, at, 1);
            const Members one = record(at);
            one.Get<ScriptName>(u"Identifier") = name;
            ScriptArray& copy = one.Get<ScriptArray>(u"Tags");
            ResizeArray(one.ElementOf(u"Tags"), copy, tags.count);
            std::copy_n(NamesIn(tags), tags.count, reinterpret_cast<ScriptName*>(copy.data));
            one.Get<ScriptObject*>(u"Renderer") = film;
            if (notify)
                SayNew(m, state, mysteries);
            Count(m, state, mysteries);
        }
        Field<ScriptName>(m, mysteries, u"LastAddedRecord") = name;
        Finish(m, state, mysteries, open);
    }

    namespace
    {
        ScriptObject* OuterOf(ScriptMachine& m, const ScriptObject* o)
        {
            const size_t end = o->path.find_last_of(u".:");
            return end == std::u16string::npos ? nullptr : m.World().Find(o->path.substr(0, end));
        }

        // 82AB9868: whose hands hold a book, or would if it were open
        ScriptObject* HolderOf(ScriptMachine& m, EngineState& state, ScriptObject& looks)
        {
            const auto held_by = [&](ScriptObject* player) { return As(m, player ? Field<ScriptObject*>(m, *player, u"Pawn") : nullptr, u"SHGame.SHPlayerPawn"); };
            if (ScriptObject* const screen = m.Use(Field<ScriptObject*>(m, looks, u"Screen")))
            {
                ScriptObject* const manager = As(m, OuterOf(m, screen), u"OurGameGFx.OurGFxGuiManager");
                ScriptObject* const user = manager ? m.Use(Field<ScriptObject*>(m, *manager, u"LocalPlayer")) : nullptr;
                return held_by(user ? As(m, Field<ScriptObject*>(m, *user, u"Actor"), u"Engine.PlayerController") : nullptr);
            }
            for (ScriptObject* in = OuterOf(m, &looks); in; in = OuterOf(m, in)) // 82AB93C8
                if (ScriptObject* const person = As(m, in, u"SHGame.SHPlayerPawn"))
                    return person;
            return held_by(FirstPlayer(m, state));
        }

        constexpr int32_t kLooks = 3; // meshes of a book: Components
        template <typename Use> void EachMesh(ScriptMachine& m, ScriptObject& looks, const Use& use)
        {
            for (int32_t i = 0; i < kLooks; i++)
                if (ScriptObject* const mesh = m.Use((&Field<ScriptObject*>(m, looks, u"Components"))[i]))
                    use(*mesh);
        }

        template <typename Use> void EachLooks(ScriptMachine& m, ScriptObject& shelf, const Use& use)
        {
            const ScriptArray& books = Field<ScriptArray>(m, shelf, u"Books");
            for (int32_t i = 0; i < books.count; i++)
                if (ScriptObject* const book = m.Use(At(books, i)))
                    if (ScriptObject* const looks = m.Use(Field<ScriptObject*>(m, *book, u"Scenery")))
                        use(*looks, Field<bool>(m, *looks, u"bInitialized"), Field<ScriptObject*>(m, *looks, u"Components") != nullptr);
        }
        void NeedsNoLight(ScriptMachine& m, ScriptObject& looks)
        {
            if (Field<bool>(m, looks, u"bUseDynamicLightEnvironment"))
                throw NotWritten("a book with a light environment of its own"); // no book of the title has one
        }
    }

    void PutBooksAway(ScriptMachine& m, EngineState& state, ScriptObject& shelf)
    {
        EachLooks(m, shelf, [&](ScriptObject& looks, bool ready, bool has_mesh) {
            ScriptObject* const holder = ready && has_mesh ? HolderOf(m, state, looks) : nullptr;
            if (!holder)
                return;
            NeedsNoLight(m, looks);
            EachMesh(m, looks, [&](ScriptObject& mesh) { // function 320, 82ABB560
                if (!IsLeaving(m, mesh))
                    Hide(m, state, mesh, true);
                if (!IsLeaving(m, *holder))
                    DetachFrom(m, state, *holder, mesh);
            });
            Field<bool>(m, looks, u"bInitialized") = false;
        });
    }

    void PrepareBooks(ScriptMachine& m, EngineState& state, ScriptObject& shelf)
    {
        EachLooks(m, shelf, [&](ScriptObject& looks, bool ready, bool has_mesh) {
            ScriptObject* const holder = ready && has_mesh ? nullptr : HolderOf(m, state, looks);
            if (!holder)
                return;
            if (!has_mesh)
                return m.Warn("a book without meshes");
            NeedsNoLight(m, looks);
            EachMesh(m, looks, [&](ScriptObject& mesh) { // function 316, 82ABB4F8
                AttachToActor(m, state, *holder, &mesh);
                Hide(m, state, mesh, true);
            });
            EachMesh(m, looks, [&](ScriptObject& mesh) { // 82AB9DB8: no light of the level shines on them
                const Members channels = Inside(m, mesh, u"LightingChannels");
                for (const ObjectVariable& v : channels.Type().variables)
                    if (v.name != m.NameFrom(u"bInitialized"))
                        *reinterpret_cast<bool*>(channels.Data() + v.offset) = false;
                MarkComponent(m, state, mesh, Change::Everything);
            });
            Field<bool>(m, looks, u"bInitialized") = true;
        });
    }

    bool ActivateDiaryStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        const auto name = [&](const char16_t* called) { return Field<ScriptName>(m, op, called); };
        const auto flag = [&](const char16_t* called) { return Field<bool>(m, op, called); };
        switch (function)
        {
        case 0x82AD1CC8: // AddTip
            CallTargets(m, state, op);
            if (ScriptObject* const tips = DiaryPart(m, state, u"Tips", u"SHGame.Tips"))
                AddTip(m, state, *tips, name(u"TipBriefText"), name(u"TipFullText"), flag(u"bTipNotify"), flag(u"bTipOpenDiary"));
            return true;
        case 0x82AC8948: // AddNote
            CallTargets(m, state, op);
            if (ScriptObject* const notes = DiaryPart(m, state, u"Notes", u"SHGame.Notes"))
                AddNote(m, state, *notes, name(u"RecordID"), flag(u"bRecordNotify"), flag(u"bRecordOpenDiary"));
            return true;
        case 0x82AD42E8: // AddMystery
            CallTargets(m, state, op);
            if (ScriptObject* const mysteries = DiaryPart(m, state, u"Mysteries", u"SHGame.Mysteries"))
            {
                CountOne(m, state, u"items.pickedup.mystery");
                AddMystery(m, state, *mysteries, Field<ScriptObject*>(m, op, u"RecordRenderer"), Field<ScriptArray>(m, op, u"RecordTags"), flag(u"bRecordNotify"), flag(u"bRecordOpenDiary"));
            }
            return true;
        case 0x82ACBD38: // InsertMapToDiary
            CallTargets(m, state, op);
            InsertMaps(m, state, op);
            return true;
        case 0x82AC6E48: AllowDiary(m, state, op); return true;
        case 0x82AE07B8: Subtitle(m, state, op); return true;
        default: return false;
        }
    }
}
