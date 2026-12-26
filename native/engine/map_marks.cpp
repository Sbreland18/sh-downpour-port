#include <array>

#include "map_marks.h"

#include "doors.h"
#include "scalar_math.h"
#include "sequences.h"

#include <cstring>

namespace Native
{
    using namespace Steps;

    namespace
    {
        using Number = std::array<int32_t, 4>; // by which a mark is known, also in saved games
        constexpr Number kNone{};

        bool IsInTemplate(ScriptMachine& m, ScriptObject* o)
        {
            for (; o && m.Use(o)->type; o = Field<ScriptObject*>(m, *o, u"Outer")) // what has no variables is the package
                if (o->is_template)
                    return true;
            return false;
        }

        ScriptObject* GameOf(ScriptMachine& m, EngineState& state) { return As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo"); }

        ScriptObject* Maps(ScriptMachine& m, EngineState& state) // 82ACED00
        {
            ScriptObject* game = GameOf(m, state);
            return game ? Field<ScriptObject*>(m, *game, u"MapWorker") : nullptr;
        }

        // Whether it belongs to somebody, once the game is played
        bool IsUsed(ScriptMachine& m, EngineState& state, ScriptObject& mark)
        {
            return !IsInTemplate(m, &mark) && (!state.playing || (Field<ScriptObject*>(m, mark, u"Owner") && Field<ScriptObject*>(m, mark, u"Outer")));
        }

        // 82ADB348: the task that it stands for. The original remarks on any other owner.
        ScriptObject* TaskOf(ScriptMachine& m, ScriptObject& mark)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            ScriptObject* task = As(m, owner, u"SHGame.SHObjective");
            if (owner && !task)
                m.Warn("a mark for a task on something else");
            return task;
        }
        uint8_t StateOf(ScriptMachine& m, ScriptObject& task) { return Inside(m, task, u"Record").Get<uint8_t>(u"State"); }

        bool Shows(ScriptMachine& m, ScriptObject& mark, const char16_t* what, bool otherwise) { return Field<uint8_t>(m, mark, u"Visibility") ? Field<bool>(m, mark, what) : otherwise; }

        // Function 368
        bool IsSaved(ScriptMachine& m, ScriptObject& mark)
        {
            if (Is(m, mark, u"SHGame.SHMapComponent_Door")) // 82B2BE78
                return Shows(m, mark, u"bNeedsSave", false) || Shows(m, mark, u"bIsExplored", false);
            if (Is(m, mark, u"SHGame.SHMapComponent_Objective")) // 82ACB948
            {
                ScriptObject* task = TaskOf(m, mark);
                return task && StateOf(m, *task) < 2 && Shows(m, mark, u"bNeedsSave", false);
            }
            if (Is(m, mark, u"SHGame.SHMapComponent_SHPawn")) // 82C131F8
            {
                ScriptObject* person = As(m, Field<ScriptObject*>(m, mark, u"Owner"), u"SHGame.SHPawn");
                return person && Field<int32_t>(m, *person, u"Health") > 0 && Shows(m, mark, u"bNeedsSave", false);
            }
            return Shows(m, mark, u"bNeedsSave", false);
        }

        // 82B34790: the door that it stands for
        ScriptObject* DoorOf(ScriptMachine& m, ScriptObject& mark)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            ScriptObject* door = As(m, owner, u"SHGame.Door");
            if (owner && !door)
                m.Warn("a mark for a door on something else");
            return door;
        }

        // Function 380: which of its pictures it shows
        int32_t PictureOf(ScriptMachine& m, EngineState& state, ScriptObject& mark)
        {
            if (Is(m, mark, u"SHGame.SHMapComponent_Objective")) // 82ACB898
            {
                if (ScriptObject* game = GameOf(m, state))
                {
                    const uint8_t difficulty = Field<uint8_t>(m, *game, u"SHAdventureDifficulty");
                    if (difficulty == 3)
                        throw NotWritten("how hard the player's settings say that the game is");
                    if (difficulty == 2)
                        return 0;
                }
                ScriptObject* task = TaskOf(m, mark);
                return task && StateOf(m, *task) == 0 ? 0 : 1;
            }
            if (Is(m, mark, u"SHGame.SHMapComponent_SmashableActor")) // 82B17E68
            {
                ScriptObject* thing = As(m, Field<ScriptObject*>(m, mark, u"Owner"), u"SHGame.SmashableActor");
                if (!thing)
                    throw NotWritten("a mark for something to break on something else");
                return Field<uint8_t>(m, *thing, u"State") == 2;
            }
            if (Is(m, mark, u"SHGame.SHMapComponent_Door"))
            {
                ScriptObject* door = DoorOf(m, mark);
                return door ? PictureOfDoor(m, state, *door, Field<bool>(m, mark, u"bShowEvenNotUsedByPlayer")) : 0;
            }
            return Field<ScriptArray>(m, mark, u"Resources").count > 0 ? 0 : -1; // 82ACDA90
        }

        // 82ACE928: what the list says of a mark that is in the world
        void Describe(ScriptMachine& m, EngineState& state, const Members& entry, ScriptObject& mark)
        {
            if (!Field<bool>(m, mark, u"bAttached"))
                return;
            ScriptObject* const door = Is(m, mark, u"SHGame.SHMapComponent_Door") ? DoorOf(m, mark) : nullptr;
            const ScriptArray& pictures = Field<ScriptArray>(m, mark, u"Resources");
            const int32_t which = PictureOf(m, state, mark);
            const bool any = which >= 0 && which < pictures.count;
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            if (!owner)
                throw NotWritten("the place of a mark that nobody has");
            entry.Get<Vector>(u"Location") = door ? IconOfDoor(m, state, *door) : Field<Vector>(m, *owner, u"Location"); // 82B2BD90, 82ACDA28
            using Two = std::array<float, 2>;
            using Colour = std::array<uint8_t, 4>;
            if (any)
            {
                const Members picture = InList(m, mark, u"Resources", pictures, which);
                entry.Get<ScriptObject*>(u"Resource") = picture.Get<ScriptObject*>(u"Resource");
                entry.Get<Colour>(u"Color") = picture.Get<Colour>(u"Color");
                entry.Get<Two>(u"Scale") = picture.Get<Two>(u"Scale");
            }
            else
            {
                entry.Get<ScriptObject*>(u"Resource") = nullptr;
                entry.Get<Colour>(u"Color") = { 255, 255, 255, 255 };
                entry.Get<Two>(u"Scale") = {};
            }
            entry.Get<uint8_t>(u"ZOrder") = Field<uint8_t>(m, mark, u"ZOrder");
            float turn = pictures.count > 0 ? InList(m, mark, u"Resources", pictures, 0).Get<float>(u"Rotation") : 0.0f;
            if (Is(m, mark, u"SHGame.SHMapComponent_SHPawn")) // 82C131A0: people look somewhere
                turn = MulAdd(float(Field<Rotator>(m, *owner, u"Rotation").yaw), 0x1.680168p-8f, turn);
            if (Is(m, mark, u"SHGame.SHMapComponent_Door")) // 82B2BDF0
            {
                PictureOf(m, state, mark), DoorOf(m, mark); // it looks for both again, and may remark on the owner again
                turn = any ? InList(m, mark, u"Resources", pictures, which).Get<float>(u"Rotation") : 0.0f;
                if (door)
                    turn = MulAdd(float(Field<Rotator>(m, *door, u"Rotation").yaw), 0x1.680168p-8f, turn) + 90.0f;
            }
            entry.Get<float>(u"Rotation") = turn;
            entry.Get<uint8_t>(u"DisplayIn") = Field<uint8_t>(m, mark, u"DisplayIn");
            entry.Get<bool>(u"bExplored") = Shows(m, mark, u"bIsExplored", false);
            entry.Get<bool>(u"bHidden") = Shows(m, mark, u"bIsHidden", true);
            entry.Get<bool>(u"bNeedsSave") = IsSaved(m, mark);
        }

        int32_t Find(const Members& marks, const Number& number)
        {
            for (int32_t i = 0; i < marks.Get<ScriptArray>(u"Infos").count; i++)
                if (marks.InList(u"Infos", i).Get<Number>(u"ComponentID") == number)
                    return i;
            return -1;
        }

        void RemoveQuickly(const ObjectVariable& element, ScriptArray& list, int32_t i) // the last one takes its place
        {
            if (i != list.count - 1)
                CopyValue(element, list.data + size_t(i) * element.element_size, list.data + size_t(list.count - 1) * element.element_size);
            RemoveFromArray(element, list, list.count - 1, 1);
        }
    }

    // 82ACDCA8, 82ACDD58, 82AD0528
    void EnterMap(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        if (!IsUsed(m, state, mark))
            return;
        const Number number = Field<Number>(m, mark, u"ComponentID");
        if (number == kNone && !(state.playing && Field<bool>(m, mark, u"bNeedsSave")))
            throw NotWritten("a mark that gets a number of its own");
        ScriptObject* maps = Maps(m, state);
        if (!maps)
            return;
        if (number == kNone)
            return m.Warn("a mark on the map without a number");
        if (!state.playing)
            return;
        const Members marks = Inside(m, *maps, u"Components");
        ScriptArray &known = marks.Get<ScriptArray>(u"Registered"), &entries = marks.Get<ScriptArray>(u"Infos");
        bool there = false;
        for (int32_t i = 0; i < known.count; i++)
            there |= At(known, i) == &mark;
        if (!there)
        {
            InsertInArray(marks.ElementOf(u"Registered"), known, known.count, 1);
            reinterpret_cast<ScriptObject**>(known.data)[known.count - 1] = &mark;
        }
        int32_t i = Find(marks, number);
        const bool is_new = i < 0;
        if (is_new)
        {
            i = entries.count;
            InsertInArray(marks.ElementOf(u"Infos"), entries, i, 1);
            marks.InList(u"Infos", i).Get<Number>(u"ComponentID") = number;
        }
        const Members entry = marks.InList(u"Infos", i);
        if (!is_new)
            Field<bool>(m, mark, u"bIsExplored") = entry.Get<bool>(u"bExplored"), Field<bool>(m, mark, u"bIsHidden") = entry.Get<bool>(u"bHidden");
        Describe(m, state, entry, mark);
        if (is_new)
            marks.Get<bool>(u"bDirty") = true;
    }

    // 82ACDED0, 82AD06C8
    void LeaveMap(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        ScriptObject* maps = IsUsed(m, state, mark) ? Maps(m, state) : nullptr;
        const Number number = Field<Number>(m, mark, u"ComponentID");
        if (!maps || number == kNone)
            return;
        const Members marks = Inside(m, *maps, u"Components");
        ScriptArray &known = marks.Get<ScriptArray>(u"Registered"), &entries = marks.Get<ScriptArray>(u"Infos");
        for (int32_t i = 0; i < known.count; i++)
            if (At(known, i) == &mark)
            {
                RemoveQuickly(marks.ElementOf(u"Registered"), known, i);
                break;
            }
        if (const int32_t i = Find(marks, number); i < 0)
            m.Warn("a mark that the map does not know");
        else if (IsSaved(m, mark))
            Describe(m, state, marks.InList(u"Infos", i), mark);
        else
            RemoveQuickly(marks.ElementOf(u"Infos"), entries, i);
        for (int32_t i = known.count; i-- > 0;) // 82AD0418
            if (!At(known, i))
                RemoveQuickly(marks.ElementOf(u"Registered"), known, i);
        Field<bool>(m, *maps, u"bForceUpdate") = true;
        marks.Get<bool>(u"bDirty") = true;
    }

    void RegisterMap(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHMapWorker.Tick", [&state](NativeCall& call) { // 82ACED60
            ScriptMachine& m = call.machine;
            ScriptObject& maps = *call.self;
            const float& delay = Field<float>(m, maps, u"UpdateDelay");
            float& time = state.map_time ? *state.map_time : state.map_time.emplace(delay);
            bool& now = Field<bool>(m, maps, u"bForceUpdate");
            for (const char16_t* what : { u"Volumes", u"Components" })
                now |= Inside(m, maps, what).Get<bool>(u"bDirty");
            time += call.Get<float>(0);
            if (now || !(time < delay)) // 82ACF190, 82ACF8B0, 82AD0080, 82ACEF98
                throw NotWritten("bringing the player's map up to date");
        });
    }
}
