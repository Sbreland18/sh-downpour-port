#pragma once
// Ways to an object's variables for the engine's functions, and what these files share.

#include "engine.h"
#include "vector_math.h"

#include <algorithm>

namespace Native
{
    // An object's variable by name.
    template <typename T> T& Field(ScriptMachine& m, ScriptObject& object, const char16_t* name)
    {
        if (m.Use(&object)->type)
            if (const auto it = object.type->by_name.find({ m.World().Names().Index(name), 0 }); it != object.type->by_name.end() && it->second->element_size == sizeof(T))
                return *reinterpret_cast<T*>(object.data + it->second->offset);
        throw NotWritten("an engine function on an object without its variable " + std::string(name, name + std::char_traits<char16_t>::length(name)));
    }

    // The same for a name with a number at its end, such as Level_1, which m.NameFrom takes apart.
    template <typename T> T& Field(ScriptMachine& m, ScriptObject& object, ScriptName name)
    {
        if (m.Use(&object)->type)
            if (const auto it = object.type->by_name.find(name); it != object.type->by_name.end() && it->second->element_size == sizeof(T))
                return *reinterpret_cast<T*>(object.data + it->second->offset);
        throw NotWritten("an engine function on an object without one of its numbered variables");
    }

    inline const ObjectVariable& VariableOf(ScriptMachine& m, const ObjectType& type, const char16_t* name)
    {
        const auto it = type.by_name.find({ m.World().Names().Index(name), 0 });
        return it != type.by_name.end() ? *it->second : throw ScriptError("something without its variable " + std::string(name, name + std::char_traits<char16_t>::length(name)));
    }

    // The variables of a structure by name, for one inside a list or an object.
    class Members
    {
    public:
        Members(ScriptMachine& m, const ObjectType& type, std::byte* data) : m_machine(m), m_type(type), m_data(data) {}
        template <typename T> T& Get(const char16_t* name) const
        {
            const auto it = m_type.by_name.find({ m_machine.World().Names().Index(name), 0 });
            if (it == m_type.by_name.end() || it->second->element_size != sizeof(T))
                throw ScriptError("a structure without its variable " + std::string(name, name + std::char_traits<char16_t>::length(name)));
            return *reinterpret_cast<T*>(m_data + it->second->offset);
        }
        Members Inside(const char16_t* name) const
        {
            const ObjectVariable& v = VariableOf(m_machine, m_type, name);
            return Members(m_machine, *v.structure, m_data + v.offset);
        }
        // What a list among them holds, and one of these
        const ObjectVariable& ElementOf(const char16_t* list) const { return *VariableOf(m_machine, m_type, list).element; }
        Members InList(const char16_t* list, int32_t i) const
        {
            const ObjectVariable& element = ElementOf(list);
            return Members(m_machine, *element.structure, Get<ScriptArray>(list).data + size_t(i) * element.element_size);
        }
        const ObjectType& Type() const { return m_type; }
        std::byte* Data() const { return m_data; }

    private:
        ScriptMachine& m_machine;
        const ObjectType& m_type;
        std::byte* m_data;
    };

    inline Members InList(ScriptMachine& m, const ScriptObject& object, const char16_t* list, const ScriptArray& a, int32_t i)
    {
        const ObjectVariable& element = *VariableOf(m, *object.type, list).element;
        return Members(m, *element.structure, a.data + size_t(i) * element.element_size);
    }

    inline const ObjectVariable& ElementOf(ScriptMachine& m, const ScriptObject& object, const char16_t* list)
    {
        return *VariableOf(m, *object.type, list).element;
    }

    // A structure among an object's variables.
    inline Members Inside(ScriptMachine& m, ScriptObject& object, const char16_t* name)
    {
        const auto it = m.Use(&object)->type->by_name.find({ m.World().Names().Index(name), 0 });
        if (it == object.type->by_name.end() || !it->second->structure)
            throw NotWritten("an engine function on an object without its variable " + std::string(name, name + std::char_traits<char16_t>::length(name)));
        return Members(m, *it->second->structure, object.data + it->second->offset);
    }

    // Takes one out of a list; the last one takes its place.
    inline void RemoveSwapping(const ObjectVariable& element, ScriptArray& list, int32_t i)
    {
        if (const int32_t last = list.count - 1; i != last)
        {
            const size_t size = size_t(element.element_size);
            std::swap_ranges(list.data + size_t(i) * size, list.data + size_t(i + 1) * size, list.data + size_t(last) * size);
        }
        ResizeArray(element, list, list.count - 1);
    }
    // All structures that fit, from the last on
    template <typename Fits> void RemoveSwapping(ScriptMachine& m, ScriptObject& o, const char16_t* name, const Fits& fits)
    {
        ScriptArray& list = Field<ScriptArray>(m, o, name);
        for (int32_t i = list.count; i-- > 0;)
            if (fits(InList(m, o, name, list, i)))
                RemoveSwapping(ElementOf(m, o, name), list, i);
    }

    // Steps of the engine that the files of this folder have in common.
    void SetBase(ScriptMachine& m, const EngineState& state, ScriptObject& actor, ScriptObject* base, const Vector& floor, ScriptObject* bones, ScriptName bone, bool notify);
    void TurnRelative(ScriptMachine& m, ScriptObject& actor, ScriptObject& base);            // 824A68E0: how it is turned as its base sees it
    void NameCollisionType(ScriptMachine& m, ScriptObject& first);                                       // 824A57A0
    void FindBase(ScriptMachine& m, EngineState& state, ScriptObject& actor);                            // function 300
    void EndTouch(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& other); // 824A7CF0
    void SetOwner(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* owner);       // 824A7F68
    void FindTouching(ScriptMachine& m, EngineState& state, ScriptObject& actor);            // 824A6390

    // Bit 61 of the object's flags: nothing refers to it any more when the scripts look.
    inline void MarkGone(ScriptMachine& m, ScriptObject& o)
    {
        Inside(m, o, u"ObjectFlags").Get<uint32_t>(u"A") |= 1u << 29;
        o.pending_kill = true;
    }

    // `floor`: what it is on from now on, if that is known
    void SetPhysics(ScriptMachine& m, EngineState& state, ScriptObject& actor, uint8_t to, ScriptObject* floor = nullptr, const Vector& normal = { 0.0f, 0.0f, 1.0f });
    void SetCollision(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool collide, bool block, bool ignore);
    void SetCollisionType(ScriptMachine& m, EngineState& state, ScriptObject& actor, uint8_t type); // 824A5958
    bool RemoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor);
    // Finds the volume that an actor is in now, among those that it touches or `everywhere`. If it is `quiet`, nobody hears of it.
    void AfterMove(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool quiet = false, bool everywhere = false);
    bool PlaceActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& to); // puts it somewhere else, not along the way there. 825F88E8
    bool MoveActor(ScriptMachine& m, EngineState& state, ScriptObject& actor, const Vector& way, const Rotator& to, uint32_t flags = 0); // MoveFlags
    ScriptObject* MakeActor(ScriptMachine& m, EngineState& state, ScriptObject* cls, ScriptObject* owner, ScriptName tag, const Vector& at, const Rotator& turned, ScriptObject* like, bool anywhere, ScriptObject* instigator, const std::u16string& name = {});
    ScriptObject& Everywhere(ScriptMachine& m, EngineState& state, ScriptObject& world); // 825FDEC8: the volume of all places that are in no other; it is made if there is none
    void TakeTime(ScriptMachine& m, EngineState& state, ScriptObject& actor, bool to); // 824A7A98: whether an actor does without its turn in each frame
    void ClearTimer(ScriptMachine& m, ScriptObject& actor, ScriptName function, ScriptObject* object = nullptr); // 826C0D60
    void SetTimer(ScriptMachine& m, ScriptObject& actor, float seconds, bool again, ScriptName function, ScriptObject* object = nullptr); // 826C0B90: `function` of `object`, or of the actor
    void PerformPhysics(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds); // function 496
    void TurnByItself(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds);   // function 532: 8268B338

    void Interpolate(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds);   // 82696928: moved by a film
    void TellOfTouch(ScriptMachine& m, ScriptObject& actor);                                      // 8268A7A4: of a touch that was to wait until it had moved
    float Gravity(ScriptMachine& m, const EngineState& state, ScriptObject& o);                  // function 320, 82689B90
    ScriptObject& LevelInfo(ScriptMachine& m, const EngineState& state);                         // 82766A70: of the level whose surroundings count

    // Calls the function that a variable of `sender` names, of the object there or of `sender` itself, with `sender`; nothing if there is none. 82344120, 82340550
    void TellDelegate(ScriptMachine& m, ScriptObject& sender, const char16_t* variable);
    void TellDelegate(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, int32_t number); // or with a number
    void TellDelegate(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, ScriptObject* what); // or with another object

    bool IsLeaving(ScriptMachine& m, ScriptObject& object); // function 48: whether it is about to go

    void RegisterCollision(ScriptMachine& machine, EngineState& state);
    void RegisterWorldChecks(ScriptMachine& machine, EngineState& state);
    void RegisterPhysics(ScriptMachine& machine, EngineState& state);
    void RegisterMoves(ScriptMachine& machine, EngineState& state);
    void RegisterWaiting(ScriptMachine& machine);
    void RegisterSequences(ScriptMachine& machine, EngineState& state);
}
