#pragma once
// Runs the game's script code (script_code.h) on the objects of an ObjectWorld, instruction by instruction the way the
// original does: its handlers are the table at 0x83776A38 (lis r9,-31881 / addi r9,r9,27192), a call is sub_8233FAD0 and a
// function's body sub_8233FFE0. What is not written yet throws NotWritten, never a made-up result.

#include "objects.h"
#include "scalar_math.h"
#include "script_code.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace Native
{
    class ScriptMachine;
    class NativeCall;
    struct ScriptFunction;

    // The script asks for something that this code cannot do yet; the message says what.
    struct NotWritten : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };
    // The code or the objects do not fit together, or the limit on instructions is reached.
    struct ScriptError : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    // An instruction with its objects, names, variables and functions looked up.
    // A variable of a class that only the engine's own code has, and where an object keeps it.
    struct EngineVariable
    {
        ObjectVariable variable;
        std::function<std::byte*(ScriptObject&)> at; // null if the object has none
    };

    struct ScriptNode
    {
        Op op = Op::Nothing;
        uint32_t address = 0, number = 0;
        uint32_t target = 0;                        // a jump's statement
        bool has_target = false;
        bool missing = false;                       // its variable is not in the game (a few functions nobody reaches)
        const ObjectVariable* variable = nullptr;
        const EngineVariable* of_engine = nullptr;  // instead of a place among the object's variables
        const ObjectType* structure = nullptr;
        const ScriptFunction* function = nullptr;
        ScriptObject* object = nullptr;
        ScriptName name;
        std::array<float, 3> vector{};
        std::array<int32_t, 3> rotation{};
        std::u16string text;
        std::vector<ScriptNode> operands;
    };

    struct ScriptFunction
    {
        static constexpr uint32_t kDefined = 0x2, kSingular = 0x20, kNative = 0x400, kStatic = 0x2000;

        DefinitionId id;
        ScriptName name;
        const FunctionDefinition* definition = nullptr;
        const ObjectType* type = nullptr;           // parameters and other variables
        std::vector<const ObjectVariable*> parameters; // without the result
        const ObjectVariable* result = nullptr;
        std::function<void(NativeCall&)> native;    // empty for one that is not written
        mutable std::vector<ScriptNode> code;       // looked up when first run
        mutable bool ready = false;

        bool IsNative() const { return definition->native_number != 0 || (definition->flags & kNative) != 0; }
    };

    // A state of a class, or a class as the state its objects are in without another (the original's UState).
    struct ScriptState
    {
        static constexpr uint32_t kAuto = 0x2;

        DefinitionId id;
        ScriptName name;
        bool is_class = false;
        const StateDefinition* definition = nullptr;
        const ScriptState* parent = nullptr;
        std::unordered_map<uint64_t, DefinitionId> functions; // by name
        ScriptFunction body;                                  // its code
        mutable std::map<ScriptName, uint32_t> labels;        // statements
    };

    // The parameters of a call to a function of the engine itself, already evaluated.
    class NativeCall
    {
    public:
        NativeCall(ScriptMachine& m, const ScriptFunction& f, ScriptObject* s, const std::vector<std::byte*>& p, uint64_t given, std::byte* r)
            : machine(m), function(f), self(s), m_places(p), m_given(given), m_result(r)
        {
        }

        ScriptMachine& machine;
        const ScriptFunction& function;
        ScriptObject* self;

        // Whether the caller wrote the parameter; the others hold zero values.
        bool Given(size_t i) const { return (m_given >> i & 1) != 0; }
        // A parameter's value; for one that the function changes, the caller's own variable.
        template <typename T> T& Get(size_t i) const
        {
            if (i >= function.parameters.size() || function.parameters[i]->element_size != sizeof(T))
                Mismatch(i);
            return *reinterpret_cast<T*>(m_places[i]);
        }
        template <typename T> T Get(size_t i, T otherwise) const { return Given(i) ? Get<T>(i) : otherwise; }
        std::byte* Place(size_t i) const { return m_places[i]; }
        template <typename T> void Return(const T& value) const
        {
            if (!function.result || function.result->element_size != sizeof(T))
                Mismatch(~size_t(0));
            if (m_result)
                *reinterpret_cast<T*>(m_result) = value;
        }
        std::byte* Result() const { return m_result; }

        // Whose code calls: the function, or null for a state's code, and what it was given itself.
        const ScriptFunction* caller = nullptr;
        std::span<std::byte* const> caller_places;
        std::byte* caller_locals = nullptr;
        std::byte* CallerPlace(size_t i) const { return i < caller_places.size() ? caller_places[i] : caller_locals + caller->parameters[i]->offset; }

    private:
        [[noreturn]] void Mismatch(size_t i) const;

        const std::vector<std::byte*>& m_places;
        uint64_t m_given;
        std::byte* m_result;
    };

    class ScriptMachine
    {
    public:
        ScriptMachine(ScriptProgram& program, ObjectWorld& world);

        ObjectWorld& World() { return m_world; }
        ScriptProgram& Program() { return m_program; }

        // Functions of the engine itself, by path ("Core.Object.Add_IntInt").
        void Register(std::u16string_view path, std::function<void(NativeCall&)> native);

        const ScriptFunction& Function(DefinitionId id);
        // The function that a call by name reaches; null if the object's class has none.
        const ScriptFunction* FindFunction(const ScriptObject& object, ScriptName name, bool state = true);
        // Looks up the function's code, which its first run does by itself.
        void Prepare(const ScriptFunction& function);
        void Prepare(const ScriptState& state);
        // Calls with a block that holds the parameters, laid out as function.type; `result` may be null. A bit of `left_out`
        // stands for an optional parameter that gets its default.
        void Call(ScriptObject& self, const ScriptFunction& function, std::byte* block, std::byte* result, uint64_t left_out = 0);

        // States (states.cpp).
        enum class StateChange { NotFound, Done, Preempted };
        const ScriptState& State(DefinitionId id);
        // The state of that name in an object's class or its parents; null if there is none.
        const ScriptState* FindState(const ScriptObject& object, ScriptName name);
        ScriptName StateName(const ScriptObject& object); // the class's name when in no state
        // Gives the object a place for its state, which is its class at first.
        void StartStates(ScriptObject& object);
        StateChange GotoState(ScriptObject& object, ScriptName name, bool force_events, bool keep_stack);
        bool GotoLabel(ScriptObject& object, ScriptName label);
        void PushState(ScriptObject& object, ScriptName name, ScriptName label);
        void PopState(ScriptObject& object, bool all);
        bool IsInState(const ScriptObject& object, ScriptName name, bool in_stack);
        void SetProbe(ScriptObject& object, ScriptName event, bool on);
        // Runs the code of the object's state until it stops, waits for something (latent_action) or `gone` says that the object is.
        void RunStateCode(ScriptObject& object, const std::function<bool()>& gone);
        ScriptObject* DefaultObject(ScriptObject* cls); // of a class
        // Calls one of the scripts' events as the engine does; nothing happens if the object's state does not want it.
        bool IsProbing(const ScriptObject& object, ScriptName event); // whether its state wants to hear of such an event now. 82344560
        void Event(ScriptObject& object, std::u16string_view name) { CallEvent(object, name, nullptr); }
        void Event(ScriptObject& object, std::u16string_view name, ScriptName parameter);
        void Event(ScriptObject& object, std::u16string_view name, ScriptObject* parameter);
        void Event(ScriptObject& object, std::u16string_view name, float parameter);
        bool Ask(ScriptObject& object, std::u16string_view name);
        bool Ask(ScriptObject& object, std::u16string_view name, ScriptObject* parameter);
        bool Ask(ScriptObject& object, std::u16string_view name, float parameter); // an event that answers yes or no; no if it is not wanted
        void Event(ScriptObject& object, const ScriptFunction& function, const std::function<void(std::byte*)>& fill = {}, const std::function<void(const std::byte*)>& read = {}, std::byte* result = nullptr); // with 0 for its parameters that `fill` does not set; `read` sees them afterwards

        // Calls an event by name with values for its first parameters, which must have their sizes.
        template <typename... T> void Tell(ScriptObject& object, std::u16string_view name, const T&... values) { TellFor(object, name, false, values...); }
        // The same for an event that answers yes or no; no if it is not wanted.
        template <typename... T> bool AskWith(ScriptObject& object, std::u16string_view name, const T&... values) { return TellFor(object, name, true, values...); }

        // Messages that the original writes to its log from script code: a missing object, a bad index, a division by 0.
        void Warn(std::string text);
        const std::vector<std::string>& Warnings() const { return m_warnings; }
        // An object that is not an actor; none, with a warning, if the class or the owner does not allow it.
        // What it has for itself is made with it: `parts` remembers what was made for the whole, and is only given for a part.
        struct Parts
        {
            const ScriptObject* root_template = nullptr;
            ScriptObject* root = nullptr;
            std::unordered_map<const ScriptObject*, ScriptObject*> objects, components; // by what they were copied from
            int depth = 0;
        };
        // `whole`: also what is only meant for the time being is as in the template.
        ScriptObject* MakeObject(DefinitionId cls, ScriptObject* outer, const std::u16string& name, const ScriptObject* object_template, uint64_t flags = 0, Parts* parts = nullptr, bool whole = false);
        // A copy of an object, which is no template of it. Its parts stay those of the first one. `whole`: also what is only meant for the time being.
        ScriptObject& CopyObject(const ScriptObject& from, ScriptObject* outer, bool whole);
        // 823756A8: a copy of an object with copies of all that is inside it, which are called as before. What is outside stays the same.
        // `without`: flags that the copies do not get.
        ScriptObject& DuplicateObject(ScriptObject& from, ScriptObject* outer, uint64_t without = 0);
        // An object is as if it had just been made after another one, and keeps its name and owner. 8236FC10
        void MakeAgain(ScriptObject& object, const ScriptObject& from);
        // Classes that only the engine's own code has, by their paths in small letters, and the classes in the packages that they are the only kinds of
        std::map<std::u16string, DefinitionId> only_in_engine;
        // Classes that no package has although scripts use them, by their paths: whether an object is one, and their variables by their paths.
        std::map<std::u16string, std::function<bool(const ScriptObject&)>> engine_kinds;
        std::map<std::u16string, EngineVariable> engine_variables;
        // Asked before a function of the engine's that nobody has written is refused: true passes over it, to see what else is missing. What follows is wrong then.
        std::function<bool(const ScriptFunction&)> passes_over;
        std::function<void(ScriptObject&)> construct; // what the engine's own constructors do to such a new object, once it has its values. May be empty
        ScriptName NameFrom(const std::u16string& text);
        void ClearWarnings() { m_warnings.clear(); }

        // The foreach whose list or world the present engine function goes through. Only such functions may ask for it.
        class LoopBody
        {
        public:
            // The statements, once. False if they left the loop.
            bool Run();
            // Goes on after the loop.
            void End();

        private:
            friend ScriptMachine;
            ScriptMachine* m_machine = nullptr;
            void* m_frame = nullptr;
            size_t m_start = 0, m_after = 0;
        };
        LoopBody TakeLoop();
        // Before an object's variables are read or changed: loads it, takes up its stored state and notes it in `reached`.
        ScriptObject* Use(ScriptObject* object);

        // Instructions that may still run; ScriptError when they are used up.
        uint64_t limit = ~0ull;
        RandomNumbers random;
        // If set, collects the objects that scripts reach.
        std::vector<ScriptObject*>* reached = nullptr;
        // How often each instruction ran, for the tests' account of what they reached. Conversions count from 256 on.
        std::array<uint64_t, 512> ran{};

        // The value conversions of the instruction Cast, for whoever needs the same (not a part of a script).
        std::u16string NameOf(const ScriptObject* object);

    private:
        struct Place
        {
            std::byte* address = nullptr;
            bool is_length = false; // the length of the list at `address`, which can be assigned
        };
        struct Frame
        {
            ScriptObject* self = nullptr;
            const ScriptFunction* function = nullptr; // or a state's code
            std::byte* locals = nullptr;
            std::vector<std::byte*> places; // where each parameter is
            size_t next = 0;                // statement
        };
        class Temporary;

        ScriptNode Bind(uint32_t package, const Instruction& instruction, const std::map<uint32_t, uint32_t>& statements, bool top);
        const ObjectVariable* Variable(uint32_t package, ObjectReference reference);

        void Evaluate(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result);
        Place Locate(const ScriptNode& node, Frame& frame, ScriptObject* self);
        void EvaluateContext(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result, Place* place);
        void EvaluateMember(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result, Place* place);
        void EvaluateCast(const ScriptNode& node, Frame& frame, std::byte* result);
        void EvaluateList(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result);
        void EvaluateDelegateCall(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result);
        ScriptObject* EvaluateObject(const ScriptNode& node, Frame& frame, ScriptObject* self);
        void ResetPassing(ScriptObject& object, const ScriptObject& from);
        void MakeParts(const ObjectType& type, std::byte* data, const std::byte* defaults, ScriptObject& owner, Parts& parts, bool copies);
        void MakePart(const ObjectVariable& variable, std::byte* value, const std::byte* before, ScriptObject& owner, Parts& parts, bool copies);
        bool IsWanted(ScriptObject& component);
        ScriptObject* CopyComponent(ScriptObject& component_template, ScriptObject& present, ScriptObject& owner, Parts& parts);
        void ZeroResult(const ScriptNode& context, std::byte* result);
        void Invoke(const ScriptFunction& function, const std::vector<ScriptNode>& arguments, Frame& frame, ScriptObject* self, std::byte* result);
        void Run(Frame& frame, std::byte* result);
        void Step(Frame& frame);
        void Iterate(const ScriptNode& node, Frame& frame);
        template <typename... T> bool TellFor(ScriptObject& object, std::u16string_view name, bool answers, const T&... values)
        {
            const ScriptFunction* f = FindFunction(object, { World().Names().Index(std::u16string(name)), 0 });
            if (!f)
                throw ScriptError("no event " + std::string(name.begin(), name.end()));
            if (answers != (f->result != nullptr) || (answers && f->result->type != VariableType::Bool))
                throw ScriptError("an event with another answer: " + std::string(name.begin(), name.end()));
            bool answer = false;
            Event(object, *f, [&](std::byte* block) {
                size_t i = 0;
                [[maybe_unused]] const auto set = [&]<typename V>(const V& value) {
                    if (i >= f->parameters.size() || f->parameters[i]->element_size != sizeof(V))
                        throw ScriptError("an event with other parameters");
                    *reinterpret_cast<V*>(block + f->parameters[i++]->offset) = value;
                };
                (set(values), ...);
            }, {}, answers ? reinterpret_cast<std::byte*>(&answer) : nullptr);
            return answer;
        }
        void CallEvent(ScriptObject& object, std::u16string_view name, const ScriptNode* parameter, bool* answer = nullptr);
        bool Wants(const ScriptObject& object, const ScriptFunction& event, ScriptName name);
        void IterateEngine(const ScriptNode& node, Frame& frame);
        LoopBody BodyOf(const ScriptNode& node, Frame& frame);
        void Switch(const ScriptNode& node, Frame& frame);
        void Touch();
        const std::vector<const ScriptState*>& StatesOf(DefinitionId cls);
        void Enter(ScriptObject& object, const ScriptState& state);
        uint32_t ProbeBit(ScriptName name);
        void TakeStoredState(ScriptObject& object);
        bool Callable(const ScriptDelegate& d, ScriptObject* self);
        ScriptObject* New(const ScriptNode& node, Frame& frame);

        ScriptProgram& m_program;
        ObjectWorld& m_world;
        std::map<DefinitionId, std::unique_ptr<ScriptFunction>> m_functions;
        std::map<DefinitionId, std::unique_ptr<ScriptState>> m_states; // classes too
        std::map<DefinitionId, std::vector<const ScriptState*>> m_class_states;
        std::unordered_map<uint32_t, uint32_t> m_probes; // bits by name
        DefinitionId Numbered(uint32_t number); // the engine function that code calls by it
        std::map<uint32_t, DefinitionId> m_numbered;
        size_t m_numbered_from = 0; // that many packages were looked through for it
        std::map<std::u16string, std::function<void(NativeCall&)>> m_natives;
        std::vector<std::string> m_warnings;
        std::map<const ScriptObject*, ScriptName> m_names_of_definitions; // those that scripts have asked for

        // The original's globals: the variable that was found last and its object, whether a parameter was left out, and
        // whether a list may not grow (a member of an element is meant).
        const ObjectVariable* m_variable = nullptr; // 0x83790724
        ScriptObject* m_owner = nullptr;            // 0x83790740
        bool m_left_out = false, m_no_growth = false; // 0x83790744, bits 2 and 4
        int m_depth = 0;
        LoopBody m_loop; // without a machine when there is none
    };

    // Core.Object's own functions, as far as they are written.
    void RegisterObjectFunctions(ScriptMachine& machine);

    // The path as the original writes it, with a colon where the inside of an object begins.
    std::u16string PathOf(ScriptMachine& machine, const ScriptObject* object);
    // 8236FA18, 82372B78: the object at a path, in any letters, if it is of a class. It may be written with that class, as Class'Path'.
    // `in_packages`: not those inside of other objects. A name alone is a package here; the original also finds anything else that is called so.
    ScriptObject* FindObject(ScriptMachine& m, std::u16string path, ScriptObject* cls, bool in_packages);

    // settings_functions.cpp
    void RegisterSettingsFunctions(ScriptMachine& machine); // RegisterObjectFunctions calls it
    // A value as the settings files have it; `inside` a structure or list texts and names are quoted, and nothing stands for an empty one.
    // With a `usual` value, only what is different in the members of structures (saved games have it like that).
    std::u16string ValueText(ScriptMachine& machine, const ObjectVariable& variable, const std::byte* value, bool inside, const std::byte* usual = nullptr);
    void SaveSettings(ScriptMachine& machine, ScriptObject& object);

    // The original's conversions to text and back.
    std::u16string WideText(const std::string& text);
    int32_t ParseInt(const std::u16string& text); // sub_82FE55B8
    float ParseFloat(const std::u16string& text); // sub_82FE5648
    int CompareText(const std::u16string& a, const std::u16string& b); // sub_82FE52B8: capitals do not matter
}
