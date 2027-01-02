#include "loading.h"

#include "books.h"
#include "diary.h"
#include "hands.h"
#include "level_steps.h"
#include "newcomers.h"
#include "pickups.h"
#include "reach.h"
#include "saved_games.h"
#include "sequences.h"
#include "text.h"
#include "value_text.h"

#include <bit>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("loading a game needs something that is not there"); }

        ScriptObject* PersonOfPlayer(ScriptMachine& m, EngineState& state) // as 82BF9AE8 and others begin: the first controller of the world
        {
            ScriptObject* const player = m.Use(FirstPlayer(m, state));
            return player ? m.Use(Field<ScriptObject*>(m, *player, u"Pawn")) : nullptr;
        }

        // Function 288 of the kinds of data: what they are about, if nothing has the name that was saved
        ScriptObject* FindFor(ScriptMachine& m, EngineState& state, ScriptObject& data)
        {
            const auto kind = [&](const char16_t* cls) { return Is(m, data, cls); };
            const auto carried = [&](const char16_t* name) -> ScriptObject* {
                ScriptObject* const person = PersonOfPlayer(m, state);
                return person ? Field<ScriptObject*>(m, *person, name) : nullptr;
            };
            if (kind(u"SHGame.RichPresenceManagerSaveData")) // 82B9DBB8
                return state.presence;
            if (kind(u"SHGame.SHGameInfoSaveData")) // 82BA4C90
                return Field<ScriptObject*>(m, *WorldInfo(state), u"Game");
            if (kind(u"SHGame.PsychoProfileSaveData")) // 82BF9AE8
                return carried(u"ProfileRecord");
            if (kind(u"SHGame.SHInventoryControllerSaveData")) // 82B11178
                return carried(u"m_InventoryController");
            if (kind(u"SHGame.SHInventoryManagerSaveData")) // 82B111F0
                return carried(u"m_InventoryManager");
            if (kind(u"SHGame.PuzzleSaveData")) // 82AD5B18
            {
                for (ScriptObject* const one : state.subsystems)
                    if (As(m, one, u"SHGame.PuzzleManager"))
                        return one;
                return nullptr;
            }
            for (const auto& [cls, name, part] : { std::tuple(u"SHGame.SHMapSaveData", u"Map", u"SHGame.SHMap"), std::tuple(u"SHGame.MysteriesSaveData", u"Mysteries", u"SHGame.Mysteries"), std::tuple(u"SHGame.NotesSaveData", u"Notes", u"SHGame.Notes"),
                                                   std::tuple(u"SHGame.ObjectivesSaveData", u"Objectives", u"SHGame.Objectives"), std::tuple(u"SHGame.TipsSaveData", u"Tips", u"SHGame.Tips") })
                if (kind(cls))
                    return DiaryPart(m, state, name, part);
            if (kind(u"SHGame.SHPawnSaveData") && Field<bool>(m, data, u"PlayerPawn")) // 82C23FC0: nobody; but the body until now goes, and the books that it has in its hands
                if (ScriptObject* const person = PersonOfPlayer(m, state); person && Is(m, *person, u"SHGame.SHPawn"))
                    if (ScriptObject* const shelf = ShelfOf(m, state))
                        PutBooksAway(m, state, *shelf);
            return nullptr; // 82882AD0
        }

        // Function 284 of the kinds of data: a person or a thing that is not in the level any more
        ScriptObject* MakeFor(ScriptMachine& m, EngineState& state, ScriptObject& data)
        {
            if (Is(m, data, u"SHGame.SHPawnSaveData"))
                return BringSaved(m, state, data);
            if (!Is(m, data, u"SHGame.SHPickupSaveData"))
                return nullptr; // 82882AD0
            // 82C34980
            ScriptObject* const item = MakeSaved(m, state, Inside(m, data, u"m_ItemData"));
            if (!item)
                return nullptr;
            ScriptObject* const pickup = LayOut(m, state, nullptr, *item, Field<Vector>(m, data, u"m_Location"), Field<Rotator>(m, data, u"m_Rotation"), true, Field<float>(m, data, u"m_MaxDrawDist"));
            if (pickup)
                LieDown(m, state, *pickup, Field<bool>(m, data, u"m_PhysActive") ? Lying::Free : Lying::Waiting);
            return pickup;
        }

        // 82B9F7D0: a function of theirs, if they have it. What belongs to a level that has only just come may not know its world yet
        void TellLoaded(ScriptMachine& m, EngineState& state, ScriptObject& thing, const char16_t* function, ScriptObject& data)
        {
            const ScriptFunction* const load = m.FindFunction(thing, m.NameFrom(function));
            if (!load)
                return;
            ScriptObject** const world = Is(m, thing, u"Engine.Actor") ? &Field<ScriptObject*>(m, thing, u"WorldInfo") : nullptr;
            ScriptObject* const own = world ? *world : nullptr;
            if (world)
                *world = WorldInfo(state);
            m.Event(thing, *load, [&](std::byte* block) {
                if (!load->parameters.empty())
                    *reinterpret_cast<ScriptObject**>(block + load->parameters[0]->offset) = &data;
            });
            if (world)
                *world = own;
        }

        // 82B9F288: somebody who appears later, when what they need is there
        void WaitFor(ScriptMachine& m, EngineState& state, ScriptObject& loading, ScriptObject& data, const std::u16string& level)
        {
            constexpr const char16_t *kWaiting = u"m_SaveDataForLoad", *kNeeds = u"m_Prerequisities";
            ScriptArray& waiting = Field<ScriptArray>(m, loading, kWaiting);
            ResizeArray(ElementOf(m, loading, kWaiting), waiting, waiting.count + 1);
            const Members one = InList(m, loading, kWaiting, waiting, waiting.count - 1);
            one.Get<ScriptObject*>(u"m_Save") = &data, one.Get<std::u16string>(u"m_Level") = level;
            const ScriptArray& packages = Field<ScriptArray>(m, data, u"RequiredPackages");
            for (int32_t i = 0; i < packages.count; i++) // 82B9F3A0
            {
                const std::u16string& name = reinterpret_cast<const std::u16string*>(packages.data)[i];
                ScriptArray& needs = Field<ScriptArray>(m, loading, kNeeds);
                bool known = false;
                for (int32_t k = 0; k < needs.count && !known; k++)
                    known = CompareText(InList(m, loading, kNeeds, needs, k).Get<std::u16string>(u"m_Name"), name) == 0;
                if (known)
                    continue;
                ScriptObject* const there = FindObject(m, name, nullptr, false);
                const int32_t number = there ? 0 : AskForObject(m, state, loading, name, { &loading, m.NameFrom(u"PrerequisityAsyncLoadComplete") }, nullptr);
                ResizeArray(ElementOf(m, loading, kNeeds), needs, needs.count + 1);
                const Members need = InList(m, loading, kNeeds, needs, needs.count - 1);
                need.Get<std::u16string>(u"m_Name") = name, need.Get<ScriptObject*>(u"m_object") = there, need.Get<int32_t>(u"m_ID") = number;
            }
        }

        bool HasPackage(ScriptMachine& m, const EngineState& state, const std::u16string& name)
        {
            for (const Level& level : state.levels)
                if (CompareText(PackageOf(m, level.object), name) == 0)
                    return true;
            const DefinitionId id = m.Program().FindObject(name);
            return id && m.Program().Kind(id) == u"Package";
        }

        // One thing: true if the original notes how long finding it took
        void LoadThing(ScriptMachine& m, EngineState& state, ScriptObject& saves, SaveReader& in, const std::u16string& package, LoadFor which)
        {
            constexpr const char* kTook = "how long loading took";
            const std::u16string about = in.Text(), path = in.Text();
            // "Class SHGame.SHPawnSaveData" without its first word. The data of those who still waited to appear come with their own names instead
            // (WriteThings), which are found nowhere: they are lost.
            const DefinitionId cls = m.Program().Find(about.size() > 6 ? about.substr(6) : std::u16string());
            const bool known = cls && m.Program().IsClass(cls);
            ScriptObject& data = Needed(m.MakeObject(known ? cls : m.Program().Find(u"SHGame.SHGameSaveDataContainer"), &saves, {}, nullptr));
            if (!ReadVariables(m, data, in) && known)
                return;
            m.Warn(kTook);
            if (!known || (which != LoadFor::All && uint8_t(which) != Field<uint8_t>(m, data, u"LoadMode")))
                return;
            if (Is(m, data, u"SHGame.SHPawnSaveData") && !Field<bool>(m, data, u"PlayerPawn")) // function 308, 82C3A400
                if (ScriptObject* const loading = LoadingService(m, state))
                    return WaitFor(m, state, *loading, data, package);

            ScriptArray& records = Field<ScriptArray>(m, saves, u"Records");
            ResizeArray(ElementOf(m, saves, u"Records"), records, records.count + 1);
            const Members record = InList(m, saves, u"Records", records, records.count - 1);
            record.Get<std::u16string>(u"InstancePath") = path, record.Get<ScriptObject*>(u"Container") = &data;
            ScriptObject* thing = m.Use(FindObject(m, path, nullptr, false));
            if (thing && IsLeaving(m, *thing))
                thing = nullptr;
            if (!thing && Field<bool>(m, data, u"AllowFind"))
                thing = m.Use(FindFor(m, state, data));
            if (!thing && Field<bool>(m, data, u"AllowCreate"))
                thing = m.Use(MakeFor(m, state, data));
            m.Warn(kTook);
            if (thing)
                TellLoaded(m, state, *thing, u"Load", data);
        }
    }

    void BringWaiting(ScriptMachine& m, EngineState& state, ScriptObject& loading)
    {
        constexpr const char16_t *kWaiting = u"m_SaveDataForLoad", *kNeeds = u"m_Prerequisities";
        ResizeArray(ElementOf(m, loading, u"m_ThisFrameSpawnedPawns"), Field<ScriptArray>(m, loading, u"m_ThisFrameSpawnedPawns"), 0);
        ScriptArray &waiting = Field<ScriptArray>(m, loading, kWaiting), &needs = Field<ScriptArray>(m, loading, kNeeds);
        const auto ready = [&](const Members& one) {
            const ScriptArray& packages = Field<ScriptArray>(m, Needed(m.Use(one.Get<ScriptObject*>(u"m_Save"))), u"RequiredPackages"); // 82B9F6D8
            for (int32_t i = 0; i < packages.count; i++)
            {
                bool there = false;
                for (int32_t k = 0; k < needs.count && !there; k++)
                    if (const Members need = InList(m, loading, kNeeds, needs, k); need.Get<ScriptObject*>(u"m_object"))
                        there = CompareText(need.Get<std::u16string>(u"m_Name"), reinterpret_cast<const std::u16string*>(packages.data)[i]) == 0;
                if (!there)
                    return false;
            }
            const ScriptName level = m.NameFrom(one.Get<std::u16string>(u"m_Level"));
            const ScriptArray& levels = Field<ScriptArray>(m, *WorldInfo(state), u"StreamingLevels"); // 82A03170
            for (int32_t i = levels.count; i-- > 0;)
                if (ScriptObject* const part = m.Use(At(levels, i)); part && Field<ScriptName>(m, *part, u"PackageName") == level)
                    return Field<bool>(m, *part, u"bIsVisible") && Field<bool>(m, *part, u"bShouldBeVisible");
            return false;
        };
        for (int32_t i = 0; i < waiting.count && Field<ScriptArray>(m, loading, u"m_ThisFrameSpawnedPawns").count < Field<int32_t>(m, loading, u"m_FrameSpawnedPawnsLimit"); i++)
        {
            const Members one = InList(m, loading, kWaiting, waiting, i);
            if (!ready(one))
                continue;
            ScriptObject& data = *m.Use(one.Get<ScriptObject*>(u"m_Save"));
            ScriptObject* const made = MakeFor(m, state, data);
            if (made)
                TellLoaded(m, state, *made, u"Load", data), TellLoaded(m, state, *made, u"AfterLoad", data);
            else if (const Members left = InList(m, loading, kWaiting, waiting, i); ++left.Get<int32_t>(u"m_SpawningTries") < Field<int32_t>(m, loading, u"m_MaximalSpawningTries"))
                break;
            RemoveFromArray(ElementOf(m, loading, kWaiting), waiting, i, 1);
            break; // one in each frame
        }
        if (waiting.count == 0)
            ResizeArray(ElementOf(m, loading, kNeeds), needs, 0);
    }

    uint8_t SaveReader::Byte() { return m_place < m_bytes.size() ? uint8_t(m_bytes[m_place++]) : throw FormatError("a saved game that ends too early"); }
    int32_t SaveReader::Int()
    {
        uint32_t value = 0;
        for (int i = 0; i < 4; i++)
            value = value << 8 | Byte();
        return int32_t(value);
    }
    float SaveReader::Float() { return std::bit_cast<float>(Int()); }

    std::u16string SaveReader::Text()
    {
        const int64_t length = Int();
        const bool wide = length < 0;
        const uint64_t count = uint64_t(wide ? -length : length);
        if (count * (wide ? 2 : 1) > m_bytes.size() - std::min(m_place, m_bytes.size()))
            throw FormatError("a text in a saved game that is longer than the rest");
        std::u16string text;
        for (uint64_t i = 0; i < count; i++)
        {
            const char16_t first = Byte(); // the lower one
            text += wide ? char16_t(Byte() << 8 | first) : first;
        }
        return text.substr(0, text.find(u'\0'));
    }

    bool ReadVariables(ScriptMachine& m, ScriptObject& object, SaveReader& in)
    {
        ValueReader reader(m.Program(), m.World(), &object);
        bool all = true;
        for (int32_t count = in.Int(); count > 0; count--)
        {
            const std::u16string name = in.Text();
            in.Byte();
            const std::u16string value = in.Text();
            const ObjectVariable* found = nullptr; // 82A03CD8
            for (const ObjectType* type = m.Use(&object)->type; type && !found && m.Program().Path(type->id) != u"Core.Object"; type = type->parent)
                for (const ObjectVariable& v : type->variables)
                    if (CompareText(m.World().Names().Text(v.name), name) == 0)
                    {
                        found = &v;
                        break;
                    }
            if (found)
                reader.Read(*found, value.c_str(), object.data + found->offset);
            all = all && found;
        }
        return all;
    }

    bool LoadThings(ScriptMachine& m, EngineState& state, SaveReader& in, const std::u16string& package, LoadFor which)
    {
        ScriptObject& saves = Needed(m.Use(state.saves));
        ForgetGone(m, saves);
        for (const char16_t* list : { u"Records", u"DependencyTable" })
            ResizeArray(ElementOf(m, saves, list), Field<ScriptArray>(m, saves, list), 0);
        if (in.Size() < 4)
            return false;
        const int32_t count = in.Int(), packages = in.Int();
        if (packages <= 0)
            return false;
        const size_t first = in.Place();
        in.GoTo(size_t(packages));
        for (int32_t left = in.Int(); left > 0; left--)
        {
            const std::u16string name = in.Text();
            ScriptArray& known = Field<ScriptArray>(m, saves, u"DependencyTable");
            const auto* const texts = reinterpret_cast<const std::u16string*>(known.data);
            if (std::any_of(texts, texts + known.count, [&](const std::u16string& one) { return CompareText(one, name) == 0; }))
                continue;
            ResizeArray(ElementOf(m, saves, u"DependencyTable"), known, known.count + 1);
            reinterpret_cast<std::u16string*>(known.data)[known.count - 1] = name;
            if (!HasPackage(m, state, name))
                throw NotWritten("loading a package that a saved game needs");
            m.Warn("how long loading a package took");
        }
        in.GoTo(first);
        for (int32_t i = 0; i < count; i++)
            LoadThing(m, state, saves, in, package, which);
        m.Warn("how long loading a saved game took");
        return true;
    }

    void ReadValues(ScriptMachine& m, SaveReader& in, const std::vector<ScriptObject*>& events)
    {
        for (int32_t count = in.Int(); count > 0; count--)
        {
            const uint8_t kind = in.Byte();
            ScriptObject* const v = m.Use(FindObject(m, in.Text(), nullptr, false));
            if (!v)
                continue; // and its value is taken for the next one, in the original too
            if (Is(m, *v, u"Engine.SeqVar_Bool"))
            {
                if (kind == 1)
                    Field<int32_t>(m, *v, u"bValue") = in.Int();
            }
            else if (Is(m, *v, u"Engine.SeqVar_Int"))
            {
                if (kind == 2)
                    Field<int32_t>(m, *v, u"IntValue") = in.Int();
            }
            else if (Is(m, *v, u"Engine.SeqVar_String"))
            {
                if (kind == 3)
                    in.Text(); // the original reads it into a copy of the variable's text and forgets that
            }
            else if (Is(m, *v, u"Engine.SeqVar_Float") && kind == 4)
                Field<float>(m, *v, u"FloatValue") = in.Float();
        }
        for (ScriptObject* const event : events)
            if (const int32_t most = Field<int32_t>(m, *event, u"MaxTriggerCount"); most > 1 && Field<int32_t>(m, *event, u"TriggerCount") < most && Links(m, *event, u"OutputLinks").count > 1)
                FireIf(m, *event, 1);
    }
}
