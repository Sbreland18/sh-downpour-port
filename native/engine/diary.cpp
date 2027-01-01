#include "diary.h"

#include "book_contents.h"
#include "books.h"
#include "level_steps.h"
#include "map_marks.h"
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

        void SayNew(ScriptMachine& m, EngineState& state, ScriptObject& part, bool with_sound = true)
        {
            if (ScriptObject* const screen = Notices(m, state))
                ShowNewIcon(m, state, *screen, AddressOf(m, Field<ScriptObject*>(m, part, u"BookIcon")), with_sound);
        }

        enum TaskState : uint8_t { kActive, kFailed, kDone, kNoState }; // SHObjective.EObjectiveState

        // 82ACA980: which of the tasks is told of by this name, or all of them
        int32_t FindTask(ScriptMachine& m, ScriptObject& tasks, ScriptName title)
        {
            const ScriptArray& all = Field<ScriptArray>(m, tasks, u"Records");
            int32_t i = 0;
            while (i < all.count && InList(m, tasks, u"Records", all, i).Get<ScriptName>(u"TitleId") != title)
                i++;
            return i;
        }

        // The mark on the map follows it
        void TellMark(ScriptMachine& m, ScriptObject& objective, uint8_t task)
        {
            if (task < kNoState && Field<ScriptObject*>(m, objective, u"m_MapComponent"))
                Inside(m, objective, u"Record").Get<uint8_t>(u"State") = task;
        }

        const ScriptName* NamesIn(const ScriptArray& list) { return reinterpret_cast<const ScriptName*>(list.data); }
        bool Has(const ScriptArray& list, ScriptName name) { return std::find(NamesIn(list), NamesIn(list) + list.count, name) != NamesIn(list) + list.count; }

        // 82ACBD38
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
            for (int32_t i = 0; i < maps.count; i++)
            {
                ScriptObject* const map = At(maps, i);
                if (!map)
                    continue;
                AddMap(m, state, *keeper, map, i == 0 && Field<bool>(m, op, u"bNotifyPlayer"), i == 0 && Field<bool>(m, op, u"bOpenDiary"));
            }
        }

        // 82AC6E48, 82AE8D10 (function 324): whether the player can open the diary
        void AllowDiary(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const shelf = PartOfGame(m, state, u"BookCase");
            if (!shelf)
                return;
            const bool allowed = Links(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0);
            ForbidBook(m, *shelf, m.NameFrom(u"Diary"), !allowed);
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

    ScriptObject* Diary(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const shelf = PartOfGame(m, state, u"BookCase");
        return shelf ? As(m, FindBook(m, *shelf, m.NameFrom(u"Diary")), u"SHGame.DiaryBook") : nullptr;
    }

    ScriptObject* DiaryPart(ScriptMachine& m, EngineState& state, const char16_t* name, const char16_t* kind)
    {
        ScriptObject* const book = Diary(m, state);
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

    void AddObjective(ScriptMachine& m, EngineState& state, ScriptObject& tasks, ScriptObject* objective, bool notify, bool open)
    {
        if (!objective)
            return;
        const Members task = Inside(m, *objective, u"Record");
        ScriptArray& all = Field<ScriptArray>(m, tasks, u"Records");
        if (FindTask(m, tasks, task.Get<ScriptName>(u"TitleId")) < all.count)
            return;
        TellMark(m, *objective, kActive);
        const bool wanted = IsTaskWanted(m, state, task);
        InsertInArray(ElementOf(m, tasks, u"Records"), all, all.count, 1);
        CopyValue(ElementOf(m, tasks, u"Records"), InList(m, tasks, u"Records", all, all.count - 1).Data(), task.Data());
        if (notify && wanted)
        {
            PlayInterfaceSound(m, state, Field<ScriptObject*>(m, tasks, u"ObjectiveAddedSound"));
            if (ScriptObject* const screen = Notices(m, state)) // 82AC9E80
            {
                constexpr float kShown = 5.0f; // seconds
                const Members icon = InList(m, tasks, u"StateIcons", Field<ScriptArray>(m, tasks, u"StateIcons"), std::min<uint8_t>(task.Get<uint8_t>(u"State"), kNoState));
                ShowTask(m, *screen, task.Get<ScriptName>(u"TitleId"), AddressOf(m, icon.Get<ScriptObject*>(u"Screen")), kShown);
            }
            SayNew(m, state, tasks, false);
        }
        Count(m, state, tasks);
        Finish(m, state, tasks, open && wanted);
    }

    void RemoveObjective(ScriptMachine& m, EngineState& state, ScriptObject& tasks, ScriptObject* objective, bool notify)
    {
        if (!objective)
            return;
        const Members task = Inside(m, *objective, u"Record");
        const bool wanted = IsTaskWanted(m, state, task);
        ScriptArray& all = Field<ScriptArray>(m, tasks, u"Records");
        if (const int32_t i = FindTask(m, tasks, task.Get<ScriptName>(u"TitleId")); i < all.count)
        {
            if (notify && wanted)
                SayNew(m, state, tasks, false);
            RemoveFromArray(ElementOf(m, tasks, u"Records"), all, i, 1);
        }
        Finish(m, state, tasks, false);
    }

    void SetObjectiveState(ScriptMachine& m, EngineState& state, ScriptObject& tasks, ScriptObject* objective, uint8_t to, bool notify, bool open)
    {
        if (!objective)
            return;
        const Members task = Inside(m, *objective, u"Record");
        const bool wanted = IsTaskWanted(m, state, task);
        const ScriptArray& all = Field<ScriptArray>(m, tasks, u"Records");
        const int32_t i = FindTask(m, tasks, task.Get<ScriptName>(u"TitleId"));
        if (i == all.count)
            return;
        const Members kept = InList(m, tasks, u"Records", all, i);
        int32_t& times = kept.Get<int32_t>(u"Count");
        if (to != kDone && to != kFailed)
            times = 0;
        if (to != kDone || ++times >= kept.Get<int32_t>(u"MaxCount")) // some are to be done several times
            kept.Get<uint8_t>(u"State") = to;
        if (notify && wanted)
        {
            if (to == kDone)
                PlayInterfaceSound(m, state, Field<ScriptObject*>(m, tasks, u"ObjectiveCompleteSound"));
            SayNew(m, state, tasks, false);
        }
        TellMark(m, *objective, kept.Get<uint8_t>(u"State"));
        Finish(m, state, tasks, open && wanted);
    }

    void RegisterDiary(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.Objectives.Add", [&state](NativeCall& call) { AddObjective(call.machine, state, *call.self, call.Get<ScriptObject*>(0), !call.Given(1) || call.Get<bool>(1), call.Get<bool>(2)); }); // 82B5A648
        machine.Register(u"SHGame.Objectives.Remove", [&state](NativeCall& call) { RemoveObjective(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<bool>(1)); });                // 82B5A768
        machine.Register(u"SHGame.Objectives.SetState", [&state](NativeCall& call) { // 82B5A880
            SetObjectiveState(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<uint8_t>(1), !call.Given(2) || call.Get<bool>(2), call.Get<bool>(3));
        });

        machine.Register(u"SHGame.SHMap.OnNewMapCollected", [&state](NativeCall& call) { // 82ACD718
            ScriptMachine& m = call.machine;
            Field<bool>(m, *call.self, u"bNeedSortMaps") = true;
            if (call.Get<bool>(1))
                SayNew(m, state, *call.self);
            Finish(m, state, *call.self, false);
        });

        // An objective passes on what a step of an event graph tells it: functions 944, 948 and 952
        const auto told = [&](const char16_t* name, auto does) {
            machine.Register(std::u16string(u"SHGame.SHObjective.") + name, [&state, does](NativeCall& call) {
                ScriptMachine& m = call.machine;
                ScriptObject* const step = m.Use(call.Get<ScriptObject*>(0));
                ScriptObject* const tasks = DiaryPart(m, state, u"Objectives", u"SHGame.Objectives"); // 82AC9190
                if (!step || !tasks)
                    throw ScriptError("an objective without a diary");
                does(m, state, *tasks, *call.self, *step, Field<bool>(m, *step, u"RecordNotifyPlayer"), Field<bool>(m, *step, u"RecordOpenDiary"));
            });
        };
        told(u"OnAddObjective", [](ScriptMachine& m, EngineState& s, ScriptObject& tasks, ScriptObject& one, ScriptObject&, bool notify, bool open) { AddObjective(m, s, tasks, &one, notify, open); });  // 82B5A498, 82ACBA98
        told(u"OnRemoveObjective", [](ScriptMachine& m, EngineState& s, ScriptObject& tasks, ScriptObject& one, ScriptObject&, bool notify, bool) { RemoveObjective(m, s, tasks, &one, notify); }); // 82B5A528, 82ACBAF0
        told(u"OnSetObjectiveState", [](ScriptMachine& m, EngineState& s, ScriptObject& tasks, ScriptObject& one, ScriptObject& step, bool notify, bool open) { // 82B5A5B8, 82ACBB48
            SetObjectiveState(m, s, tasks, &one, Field<uint8_t>(m, step, u"RecordState"), notify, open);
        });
    }

    void GetFromMap(ScriptMachine& m, EngineState& state, ScriptObject& item)
    {
        const Members what = Inside(m, item, u"m_MapDef");
        ScriptObject* const keeper = PartOfGame(m, state, u"MapWorker");
        if (!keeper)
            return m.Warn("there is nobody who keeps the maps");
        const ScriptArray& maps = what.Get<ScriptArray>(u"m_Maps");
        for (int32_t i = 0; i < maps.count; i++)
            AddMap(m, state, *keeper, At(maps, i), i == 0 && what.Get<bool>(u"m_NotifyPlayer"), i == 0 && what.Get<bool>(u"m_OpenDiary"));
    }

    void GetFromMystery(ScriptMachine& m, EngineState& state, ScriptObject& item)
    {
        const Members what = Inside(m, item, u"m_MysteryDef");
        if (ScriptObject* const mysteries = DiaryPart(m, state, u"Mysteries", u"SHGame.Mysteries"))
            AddMystery(m, state, *mysteries, m.Use(what.Get<ScriptObject*>(u"m_GfxMovie")), what.Get<ScriptArray>(u"m_DiaryTags"), what.Get<bool>(u"m_NotifyPlayer"), what.Get<bool>(u"m_OpenDiary"));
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
