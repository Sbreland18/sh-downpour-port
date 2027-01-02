#pragma once
// What the files about the levels' event graphs share: a step's links and the variables behind them.

#include "fields.h"

#include <algorithm>
#include <functional>
#include <unordered_map>

namespace Native::Steps
{
    bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls);
    // The same for many objects: it looks each class up once
    class OfKind
    {
    public:
        OfKind(ScriptMachine& m, const char16_t* cls) : m_program(m.Program()), m_class(m.Program().Find(cls)) {}
        bool operator()(const ObjectType* type)
        {
            if (!type)
                return false;
            if (type != m_last)
            {
                const auto [known, added] = m_known.try_emplace(type, false);
                if (added)
                    known->second = m_program.IsA(type->id, m_class);
                m_last = type, m_last_is = known->second;
            }
            return m_last_is;
        }

    private:
        const ScriptProgram& m_program;
        DefinitionId m_class;
        std::unordered_map<const ObjectType*, bool> m_known;
        const ObjectType* m_last = nullptr;
        bool m_last_is = false;
    };
    inline ScriptObject* At(const ScriptArray& list, int32_t i) { return reinterpret_cast<ScriptObject**>(list.data)[i]; }
    // `o` if it is there and of the class
    inline ScriptObject* As(ScriptMachine& m, ScriptObject* o, const KnownWord& cls) { return o && m.Use(o)->type && Is(m, *o, cls) ? o : nullptr; }

    // A step's links. They throw where the original would read past the end.
    const ScriptArray& Links(ScriptMachine& m, ScriptObject& op, const char16_t* list); // InputLinks, OutputLinks, VariableLinks
    Members Input(ScriptMachine& m, ScriptObject& op, int32_t i);
    Members Output(ScriptMachine& m, ScriptObject& op, int32_t i);
    int32_t Outputs(ScriptMachine& m, ScriptObject& op);
    inline bool HasImpulse(ScriptMachine& m, ScriptObject& op, int32_t input) { return Input(m, op, input).Get<bool>(u"bHasImpulse"); }
    // An impulse at an output that is not closed
    inline void Fire(const Members& output)
    {
        if (!output.Get<bool>(u"bDisabled"))
            output.Get<bool>(u"bHasImpulse") = true;
    }
    // The same, if there is such an output
    inline void FireIf(ScriptMachine& m, ScriptObject& op, int32_t i)
    {
        if (i >= 0 && i < Outputs(m, op))
            Fire(Output(m, op, i));
    }
    // 82BFA568, 82BFA458: an impulse at the input of this name in one of the step's groups of links; case does not matter
    bool HasImpulseIn(ScriptMachine& m, ScriptObject& op, const std::u16string& group, const std::u16string& input);
    inline void FireAll(ScriptMachine& m, ScriptObject& op) // 826D4858: all outputs, if the step leaves that to the engine
    {
        if (Field<bool>(m, op, u"bAutoActivateOutputLinks"))
            for (int32_t i = 0; i < Outputs(m, op); i++)
                Fire(Output(m, op, i));
    }

    // The first output of that name; whether there is one that is open. 826D4208
    bool FireNamed(ScriptMachine& m, ScriptObject& op, const std::u16string& name);

    // The variables of the links with a name, or of all links. The places are the variables' own: writing there changes them.
    std::vector<int32_t*> Bools(ScriptMachine& m, ScriptObject& op, const std::u16string* name);
    std::vector<int32_t*> Ints(ScriptMachine& m, ScriptObject& op, const std::u16string* name);
    std::vector<float*> Floats(ScriptMachine& m, ScriptObject& op, const std::u16string* name);
    std::vector<ScriptObject**> Objects(ScriptMachine& m, EngineState& state, ScriptObject& op, const std::u16string* name);
    std::vector<Vector*> Vectors(ScriptMachine& m, ScriptObject& op, const std::u16string* name); // those of objects are where the objects are
    template <typename T> std::vector<T> Named(std::vector<T> (*list)(ScriptMachine&, ScriptObject&, const std::u16string*), ScriptMachine& m, ScriptObject& op, const std::u16string& name) { return list(m, op, &name); }

    // Functions 376 and 372 of a step: its properties get the values of the variables at its links, or give them its own.
    void ExchangeAll(ScriptMachine& m, EngineState& state, ScriptObject& op, bool give);

    // One more object at the end of a list
    inline void Append(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject* what)
    {
        ScriptArray& all = Field<ScriptArray>(m, o, list);
        InsertInArray(ElementOf(m, o, list), all, all.count, 1);
        reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = what;
    }

    // The same, if it is not there yet
    inline void AppendNew(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject* what)
    {
        const ScriptArray& all = Field<ScriptArray>(m, o, list);
        for (int32_t i = 0; i < all.count; i++)
            if (At(all, i) == what)
                return;
        Append(m, o, list, what);
    }

    ScriptObject* Root(ScriptMachine& m, ScriptObject& o); // the graph around all others
    ScriptObject** ObjectOf(ScriptMachine& m, EngineState& state, ScriptObject& variable, int32_t i); // the place of a variable's object; null when there are no more
    void Remember(ScriptMachine& m, ScriptObject& op, ScriptObject& actor); // that a step still does something with an actor

    float Now(ScriptMachine& m, EngineState& state); // the world's time
    ScriptObject* WorldInfo(const EngineState& state);
    bool WorldWaits(ScriptMachine& m, const EngineState& state); // 8260A848: whether nothing goes on in it at the moment
    std::vector<ScriptObject*> Players(ScriptMachine& m, EngineState& state); // their controllers
    std::vector<ScriptObject*> ActorsOf(ScriptMachine& m, EngineState& state, const char16_t* kind); // all of a kind in the levels. 823D0F00

    // What an action does that has nothing of its own: it calls a function in its targets.
    void CallTargets(ScriptMachine& m, EngineState& state, ScriptObject& op);

    [[noreturn]] void Missing(ScriptMachine& m, ScriptObject& op);

    // Functions 452 and 456 of an event that waits for a touch: `other` begins to touch the event's actor, or no longer does.
    bool TouchBegins(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject& actor, ScriptObject& other, bool test = false); // 826D9860; `test`: only whether it would
    void TouchEnds(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject& actor, ScriptObject& other);

    // Every event of a kind that waits at an actor, and may still happen, and `fits`, does, with this one exit. 82B34198 and its like
    void RaiseEvents(ScriptMachine& m, EngineState& state, ScriptObject& actor, const char16_t* kind, ScriptObject* who, int32_t output, const std::function<bool(ScriptObject&)>& fits = {});

    void RaiseEvent(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* actor, ScriptObject* who, int32_t output); // one of them, if it may happen
    bool MayHappen(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* actor, ScriptObject* who);  // function 436: all of its exits, and whether it did
    void GraphBegins(ScriptMachine& m, EngineState& state, ScriptObject& graph); // the events of a graph that happen because it begins: the end of 826D5458
    // Gives a value to the variables that a step has under a name (826E83F0; 826E8508 and 826E8638)
    void GiveNumber(ScriptMachine& m, ScriptObject& op, const std::u16string& name, float value);
    void GivePlace(ScriptMachine& m, ScriptObject& op, const std::u16string& name, const Vector& value);
    void HappensAnyway(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* actor, ScriptObject* who); // function 448, 826D8C00: all of its exits, even if it is switched off

    // The objects of a kind in a graph, then those in the graphs inside it.
    std::vector<ScriptObject*> AllInside(ScriptMachine& m, ScriptObject* graph, const char16_t* kind);

    // The same for events that wait for a note with a name in an animation: those of `holder` hear that it was `actor`'s, and `who`'s. `output`: -1 for all of its exits.
    // The scripts' own kind goes through them forwards (82703220), the title's backwards (82BFEA88).
    void RaiseNote(ScriptMachine& m, EngineState& state, ScriptObject& holder, const char16_t* kind, ScriptName name, ScriptObject* actor, ScriptObject* who, int32_t output);

    // sequence_steps.cpp: the kinds of steps by the original's functions, or Missing
    bool ActivateEvent(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject& actor); // function 436: whether it happens now
    std::vector<ScriptObject*> EventsOfLevel(ScriptMachine& m, EngineState& state, const char16_t* kind); // of the lasting level, with all graphs in its graph
    void ActivateRemoteEvents(ScriptMachine& m, EngineState& state, ScriptName name);                   // 82AB6A08: those of the lasting level with this name
    void ActivateStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
    bool UpdateStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds);
    void StopSoundStep(ScriptMachine& m, EngineState& state, ScriptObject& op); // 826E1938: of an Engine.SeqAct_PlaySound
    void DeactivateStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}
