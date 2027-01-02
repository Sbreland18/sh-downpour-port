// The levels' event graphs at work: events that something in the world sets off, the steps that follow, and the variables that
// they read and write (the original's USequence, USequenceOp, USequenceEvent and USequenceVariable).

#include "sequences.h"
#include "level_steps.h"
#include "static_cameras.h"
#include "world_checks.h"
#include "text.h"

#include <string>
#include <algorithm>
#include <unordered_map>

namespace Native
{
    namespace Steps
    {
        // What the original calls for a class of steps: when a step is switched on, for each tick while it is on, and when it is
        // switched off. Its addresses name the functions here; the table says which class has which.
        struct OwnFunctions
        {
            uint32_t activated = 0, update = 0, deactivated = 0;
        };
        constexpr struct
        {
            const char16_t* cls;
            OwnFunctions functions;
        } kOwnFunctions[] = {
#include "sequence_classes.inc"
        };
        constexpr uint32_t kNothing = 0x82A0BD40, kDoneAtOnce = 0x82A84CA8, kNeverDone = 0x82882AD0; // "blr", "li r3,1 / blr" and "li r3,0 / blr"

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }

        // One of a step's lists of links, and one link.
        const ScriptArray& Links(ScriptMachine& m, ScriptObject& op, const char16_t* list) { return Field<ScriptArray>(m, op, list); }
        Members Link(ScriptMachine& m, ScriptObject& op, const char16_t* list, int32_t i)
        {
            const ScriptArray& links = Field<ScriptArray>(m, op, list);
            if (i < 0 || i >= links.count)
                throw ScriptError("a step of a level script without a link that it uses");
            return InList(m, op, list, links, i);
        }
        Members Input(ScriptMachine& m, ScriptObject& op, int32_t i) { return Link(m, op, u"InputLinks", i); }
        Members Output(ScriptMachine& m, ScriptObject& op, int32_t i) { return Link(m, op, u"OutputLinks", i); }
        int32_t Outputs(ScriptMachine& m, ScriptObject& op) { return Links(m, op, u"OutputLinks").count; }

        bool HasImpulseIn(ScriptMachine& m, ScriptObject& op, const std::u16string& group, const std::u16string& input)
        {
            const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
            for (int32_t i = 0; i < groups.count; i++)
            {
                const Members one = InList(m, op, u"Groups", groups, i);
                if (Folded(one.Get<std::u16string>(u"m_Name")) != Folded(group))
                    continue;
                const int32_t first = one.Get<int32_t>(u"m_ILinkFirst"), count = one.Get<int32_t>(u"m_ILinksNum");
                for (int32_t k = first; k < first + count; k++)
                    if (Folded(Input(m, op, k).Get<std::u16string>(u"LinkDesc")) == Folded(input))
                        return HasImpulse(m, op, k);
                return false;
            }
            return false;
        }

        bool FireNamed(ScriptMachine& m, ScriptObject& op, const std::u16string& name)
        {
            for (int32_t i = 0; i < Outputs(m, op); i++)
                if (const Members out = Output(m, op, i); Folded(out.Get<std::u16string>(u"LinkDesc")) == Folded(name))
                {
                    Fire(out);
                    return !out.Get<bool>(u"bDisabled");
                }
            return false;
        }

        ScriptObject*& Parent(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"ParentSequence"); }

        ScriptObject* WorldInfo(const EngineState& state)
        {
            return state.levels.empty() || state.levels[0].actors.empty() ? nullptr : state.levels[0].actors[0];
        }

        bool WorldWaits(ScriptMachine& m, const EngineState& state)
        {
            ScriptObject* info = WorldInfo(state);
            if (!info)
                return false;
            constexpr uint8_t kClient = 3;
            return (Field<ScriptObject*>(m, *info, u"Pauser") && Field<float>(m, *info, u"TimeSeconds") >= Field<float>(m, *info, u"PauseDelay")) ||
                   (Field<bool>(m, *info, u"bRequestedBlockOnAsyncLoading") && Field<uint8_t>(m, *info, u"NetMode") == kClient) ||
                   (state.engine && Is(m, *state.engine, u"Engine.GameEngine") && Field<bool>(m, *state.engine, u"bShouldCommitPendingMapChange"));
        }
        float Now(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* info = WorldInfo(state);
            if (!info)
                throw NotWritten("a level script without a world");
            return Field<float>(m, *info, u"TimeSeconds");
        }

        std::vector<ScriptObject*> ActorsOf(ScriptMachine& m, EngineState& state, const char16_t* kind)
        {
            std::vector<ScriptObject*> found;
            for (size_t l = 0; l < state.levels.size(); l++)
                for (size_t i = l ? 1 : 0; !state.levels[l].leaving && i < state.levels[l].actors.size(); i++) // not the other levels' WorldInfo
                    if (ScriptObject* const one = As(m, state.levels[l].actors[i], kind))
                        found.push_back(one);
            return found;
        }

        std::vector<ScriptObject*> Players(ScriptMachine& m, EngineState& state)
        {
            std::vector<ScriptObject*> players;
            ScriptObject* info = WorldInfo(state);
            for (ScriptObject* c = info ? Field<ScriptObject*>(m, *info, u"ControllerList") : nullptr; c; c = Field<ScriptObject*>(m, *c, u"NextController"))
                if (As(m, c, u"Engine.PlayerController"))
                    players.push_back(c);
            return players;
        }

        // The remark that a step may show on the screen when it is set off.
        void ShowComment(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (!Field<bool>(m, op, u"bOutputObjCommentToScreen") || !state.engine || !Field<bool>(m, *state.engine, u"bOnScreenKismetWarnings"))
                return;
            for (ScriptObject* c : Players(m, state)) // 823D12E0
                m.Tell(*c, u"ClientMessage", Field<std::u16string>(m, op, u"ObjComment"));
        }

        // 826D6358
        bool IsEnabled(ScriptMachine& m, ScriptObject& graph)
        {
            for (ScriptObject* g = &graph; g; g = Parent(m, *g))
                if (!Field<bool>(m, *g, u"bEnabled"))
                    return false;
            return true;
        }

        // 826D2460: the graph around all others
        ScriptObject* Root(ScriptMachine& m, ScriptObject& o)
        {
            if (ScriptObject* parent = Parent(m, o))
            {
                ScriptObject* root = Root(m, *parent);
                return root ? root : parent;
            }
            ScriptObject* found = nullptr;
            for (ScriptObject* x = Field<ScriptObject*>(m, o, u"Outer"); x && m.Use(x)->type && Is(m, *x, u"Engine.Sequence"); x = Field<ScriptObject*>(m, *x, u"Outer"))
                found = x;
            return found;
        }

        // 826D7518 and 826D7660: the objects of a kind in a graph, then those in the graphs inside it
        template <typename Wanted> void FindInside(ScriptMachine& m, ScriptObject& graph, const Wanted& wanted, bool everywhere, std::vector<ScriptObject*>& found)
        {
            const auto each = [&](const char16_t* list, const auto& use) {
                const ScriptArray& all = Field<ScriptArray>(m, graph, list);
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* o = At(all, i))
                        use(*o);
            };
            each(u"SequenceObjects", [&](ScriptObject& o) { if (wanted(o)) found.push_back(&o); });
            if (everywhere)
                each(u"NestedSequences", [&](ScriptObject& o) { FindInside(m, o, wanted, true, found); });
        }

        // 826D7E10 (function 444 of a graph): the next steps, the last first
        void Queue(ScriptMachine& m, ScriptObject* graph, ScriptObject& op, bool first)
        {
            if (!graph)
                throw ScriptError("a step without a graph");
            ScriptArray& next = Field<ScriptArray>(m, *graph, u"ActiveSequenceOps");
            for (int32_t i = 0; i < next.count; i++)
                if (At(next, i) == &op)
                    return;
            const int32_t at = first ? next.count : 0;
            InsertInArray(ElementOf(m, *graph, u"ActiveSequenceOps"), next, at, 1);
            reinterpret_cast<ScriptObject**>(next.data)[at] = &op;
        }

        // 826D7F08 (function 448)
        void QueueLater(ScriptMachine& m, ScriptObject* graph, ScriptObject& from, ScriptObject* op, int32_t input, float delay)
        {
            if (!graph)
                throw ScriptError("a step without a graph");
            ScriptArray& later = Field<ScriptArray>(m, *graph, u"DelayedActivatedOps");
            const auto entry = [&](int32_t i) { return InList(m, *graph, u"DelayedActivatedOps", later, i); };
            int32_t i = 0;
            while (i < later.count && !(entry(i).Get<ScriptObject*>(u"Op") == op && entry(i).Get<int32_t>(u"InputIdx") == input))
                i++;
            // 826D7FCC: stw r31,0(r11). One that waits already waits for the graph from now on.
            ScriptObject* asks = graph;
            if (i == later.count)
            {
                InsertInArray(ElementOf(m, *graph, u"DelayedActivatedOps"), later, i, 1);
                asks = &from;
            }
            entry(i).Get<ScriptObject*>(u"ActivatorOp") = asks;
            entry(i).Get<ScriptObject*>(u"Op") = op;
            entry(i).Get<int32_t>(u"InputIdx") = input;
            entry(i).Get<float>(u"RemainingDelay") = delay;
        }

        // 826D2100: whether a link takes variables of a class
        bool Takes(ScriptMachine& m, const Members& link, const char16_t* cls, bool exactly)
        {
            if (link.Get<bool>(u"bAllowAnyType"))
                return true;
            const ScriptObject* expected = link.Get<ScriptObject*>(u"ExpectedType");
            const auto find = [&](const char16_t* c) { return m.Program().Find(c); };
            if (!expected || !m.Program().IsA(expected->stored, find(u"Engine.SequenceVariable")))
                return false;
            const DefinitionId wanted = find(cls), object = find(u"Engine.SeqVar_Object");
            if (exactly ? expected->stored == wanted : m.Program().IsA(wanted, expected->stored))
                return true;
            return (exactly ? wanted == object : m.Program().IsA(wanted, object)) && expected->stored == find(u"Engine.SeqVar_Vector"); // an object stands for its place
        }

        // The variables of the links with a name that take a class.
        template <typename Use> void EachVariable(ScriptMachine& m, ScriptObject& op, const char16_t* cls, bool exactly, const std::u16string* name, const Use& use)
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                if (!Takes(m, link, cls, exactly) || (name && Folded(link.Get<std::u16string>(u"LinkDesc")) != Folded(*name)))
                    continue;
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                for (int32_t k = 0; k < variables.count; k++)
                    if (ScriptObject* v = At(variables, k))
                        use(*v);
            }
        }

        // 826E8150, 826E82A0, 826E83F0, 826E8750; asking a random variable makes a new number (its function 400)
        template <typename T> std::vector<T*> Values(ScriptMachine& m, ScriptObject& op, const char16_t* cls, const char16_t* field, const std::u16string* name)
        {
            std::vector<T*> values;
            EachVariable(m, op, cls, true, name, [&](ScriptObject& v) {
                if (!Is(m, v, cls))
                    return;
                T& value = Field<T>(m, v, field);
                if constexpr (std::is_same_v<T, float>)
                {
                    if (Is(m, v, u"Engine.SeqVar_RandomFloat")) // 826CFE48
                    {
                        const float from = Field<float>(m, v, u"Min"), part = float(m.random.Next()) * 0x1.0002p-15f;
                        value = MulAdd(Field<float>(m, v, u"Max") - from, part, from);
                    }
                }
                else if constexpr (std::is_same_v<T, int32_t>)
                    if (Is(m, v, u"Engine.SeqVar_RandomInt")) // 826D01D0
                    {
                        const int32_t a = Field<int32_t>(m, v, u"Min"), b = Field<int32_t>(m, v, u"Max");
                        const int64_t low = std::min(a, b), numbers = int64_t(std::max(a, b)) - low + 1;
                        value = int32_t(m.random.Next() % numbers + low);
                    }
                values.push_back(&value);
            });
            return values;
        }
        std::vector<int32_t*> Bools(ScriptMachine& m, ScriptObject& op, const std::u16string* name) { return Values<int32_t>(m, op, u"Engine.SeqVar_Bool", u"bValue", name); }
        std::vector<int32_t*> Ints(ScriptMachine& m, ScriptObject& op, const std::u16string* name) { return Values<int32_t>(m, op, u"Engine.SeqVar_Int", u"IntValue", name); }
        std::vector<float*> Floats(ScriptMachine& m, ScriptObject& op, const std::u16string* name) { return Values<float>(m, op, u"Engine.SeqVar_Float", u"FloatValue", name); }
        std::vector<std::u16string*> Texts(ScriptMachine& m, ScriptObject& op, const std::u16string* name) { return Values<std::u16string>(m, op, u"Engine.SeqVar_String", u"StrValue", name); }

        // Function 372 of a variable: the place of its object, or of one of its objects; null when there are no more
        ScriptObject** ObjectOf(ScriptMachine& m, EngineState& state, ScriptObject& v, int32_t i)
        {
            if (!Is(m, v, u"Engine.SeqVar_Object")) // 82882AD0
                return nullptr;
            ScriptObject*& value = Field<ScriptObject*>(m, v, u"ObjValue");
            const auto in = [&](const char16_t* list) {
                const ScriptArray& all = Field<ScriptArray>(m, v, list);
                return i >= 0 && i < all.count ? &reinterpret_cast<ScriptObject**>(all.data)[i] : nullptr;
            };
            if (Is(m, v, u"Engine.SeqVar_ObjectList")) // 826DC930
                return in(u"ObjList");
            if (Is(m, v, u"Engine.SeqVar_Player")) // 826DC398, 826DC2A0
            {
                ScriptArray& players = Field<ScriptArray>(m, v, u"Players");
                ResizeArray(ElementOf(m, v, u"Players"), players, 0);
                ScriptObject* info = WorldInfo(state);
                for (ScriptObject* c = info ? Field<ScriptObject*>(m, *info, u"ControllerList") : nullptr; c; c = Field<ScriptObject*>(m, *c, u"NextController"))
                    if (Field<bool>(m, *c, u"bIsPlayer")) // function 920
                    {
                        InsertInArray(ElementOf(m, v, u"Players"), players, 0, 1);
                        reinterpret_cast<ScriptObject**>(players.data)[0] = c;
                    }
                if (Field<bool>(m, v, u"bAllPlayers"))
                    return in(u"Players");
                if (i != 0)
                    return nullptr;
                if (const int32_t which = Field<int32_t>(m, v, u"PlayerIdx"); which >= 0 && which < players.count)
                    value = At(players, which);
                return &value;
            }
            if (Is(m, v, u"Engine.SeqVar_Character")) // 826E7970
            {
                ScriptObject* info = i == 0 ? WorldInfo(state) : nullptr;
                const ScriptObject* cls = Field<ScriptObject*>(m, v, u"PawnClass");
                if (!info)
                    return nullptr;
                ScriptObject* pawn = Field<ScriptObject*>(m, *info, u"PawnList");
                while (pawn && cls && !m.Program().IsA(m.Use(pawn)->type->id, cls->stored))
                    pawn = Field<ScriptObject*>(m, *pawn, u"NextPawn");
                if (pawn)
                    if (ScriptObject* vehicle = Field<ScriptObject*>(m, *pawn, u"DrivenVehicle"))
                        pawn = vehicle;
                value = pawn;
                if (ScriptObject* controller = pawn ? Field<ScriptObject*>(m, *pawn, u"Controller") : nullptr)
                    value = controller;
                return value ? &value : nullptr;
            }
            for (const char16_t* cls : { u"Engine.SeqVar_Group", u"Engine.SeqVar_ObjectVolume" }) // 826DC6D0, 826DC440
                if (Is(m, v, cls))
                    throw NotWritten("the objects of a group or in a volume for a level script");
            return i == 0 ? &value : nullptr; // 826D0448
        }

        // 826D32B0
        std::vector<ScriptObject**> Objects(ScriptMachine& m, EngineState& state, ScriptObject& op, const std::u16string* name)
        {
            std::vector<ScriptObject**> objects;
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                if ((name && Folded(link.Get<std::u16string>(u"LinkDesc")) != Folded(*name)))
                    continue;
                const bool lists = Takes(m, link, u"Engine.SeqVar_ObjectList", true);
                if (!lists && !Takes(m, link, u"Engine.SeqVar_Object", false))
                    continue;
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                for (int32_t k = 0; k < variables.count; k++)
                {
                    ScriptObject* v = At(variables, k);
                    if (!v || (lists && !Is(m, *v, u"Engine.SeqVar_ObjectList")))
                        continue;
                    int32_t n = 0;
                    while (ScriptObject** place = ObjectOf(m, state, *v, n++))
                        objects.push_back(place);
                }
            }
            return objects;
        }

        // 826E8508 and 826E8638: values of their own, then where objects are
        std::vector<Vector*> Vectors(ScriptMachine& m, ScriptObject& op, const std::u16string* name)
        {
            std::vector<Vector*> values;
            EachVariable(m, op, u"Engine.SeqVar_Vector", true, name, [&](ScriptObject& v) {
                if (Is(m, v, u"Engine.SeqVar_Vector"))
                    values.push_back(&Field<Vector>(m, v, u"VectValue"));
            });
            EachVariable(m, op, u"Engine.SeqVar_Object", true, name, [&](ScriptObject& v) {
                if (!Is(m, v, u"Engine.SeqVar_Object"))
                    return;
                ScriptObject* actor = Field<ScriptObject*>(m, v, u"ObjValue"); // 826DB3E0
                if (!actor || !Is(m, *actor, u"Engine.Actor"))
                    return;
                if (Is(m, *actor, u"Engine.Controller"))
                    actor = Field<ScriptObject*>(m, *actor, u"Pawn");
                if (!actor)
                    throw ScriptError("where the pawn of a controller without one is");
                values.push_back(&(Field<Vector>(m, v, u"ActorLocation") = Field<Vector>(m, *actor, u"Location")));
            });
            return values;
        }

        // What kind of value a property of a step holds, for the variables that stand for it.
        bool IsVector(ScriptMachine& m, const ObjectVariable& v)
        {
            return v.type == VariableType::Structure && Folded(m.Program().Name(v.structure->id)) == u"vector";
        }
        // Whether an object may be the value of a property.
        bool Allowed(ScriptMachine& m, const ObjectVariable& v, ScriptObject& object)
        {
            const VariableDefinition* d = std::get_if<VariableDefinition>(&m.Program().Get(v.id).what);
            if (v.type != VariableType::Object || !d)
                throw NotWritten("a class for a property of a level script's step");
            const DefinitionId wanted = m.Program().Resolve(v.id.package, d->detail);
            if (!wanted || !m.Use(&object)->type)
                throw NotWritten("an object of an unknown class in a level script");
            return m.Program().IsA(object.type->id, wanted);
        }
        // A remark on the screen, for who builds the level, that a step got something of the wrong class. 823D12E0
        void Complain(ScriptMachine& m, EngineState& state, const std::u16string& who, const std::u16string* link, size_t i, ScriptObject& object, const ObjectVariable& v)
        {
            if (!state.engine || !Field<bool>(m, *state.engine, u"bOnScreenKismetWarnings"))
                return;
            const std::string digits = std::to_string(i);
            const std::u16string text = who + u" linked to VariableLink '" + (link ? *link : std::u16string()) + u" (" + std::u16string(digits.begin(), digits.end()) + u")'.  Value is '" + m.Program().Name(object.type->id) + u" " + PathOf(m, &object) +
                                        u"', required type is '" + m.Program().Path(m.Program().Resolve(v.id.package, std::get<VariableDefinition>(m.Program().Get(v.id).what).detail)) + u"'";
            for (ScriptObject* player : Players(m, state))
                m.Tell(*player, u"ClientMessage", text);
        }
        const ObjectVariable* ElementIf(const ObjectVariable& v) { return v.type == VariableType::Array ? v.element.get() : nullptr; }

        // A list with a new size, all zero.
        ScriptArray& Renew(const ObjectVariable& v, std::byte* at, size_t count)
        {
            ScriptArray& list = *reinterpret_cast<ScriptArray*>(at);
            ResizeArray(*v.element, list, 0);
            ResizeArray(*v.element, list, int32_t(count));
            return list;
        }

        // Functions 384 and 388 of a variable: a step's property gets the value of the link's variables, or gives them its own.
        void Exchange(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& first, const ObjectVariable& property, const std::u16string* name, bool give)
        {
            std::byte* const at = op.data + property.offset;
            const ObjectVariable* element = ElementIf(property);
            // Numbers and vectors: the property is the sum, a list has them all.
            const auto numbers = [&]<typename T>(const std::vector<T*>& values, bool fits, bool list_fits) {
                T* own = reinterpret_cast<T*>(at);
                if (fits)
                {
                    T sum{};
                    for (T* v : values)
                        give ? void(*v = *own) : void(sum = sum + *v);
                    if (!give)
                        *own = sum;
                }
                else if (list_fits)
                {
                    const ScriptArray& list = give ? *reinterpret_cast<ScriptArray*>(at) : Renew(property, at, values.size());
                    for (size_t i = 0; i < values.size() && i < size_t(list.count); i++)
                    {
                        T& entry = *reinterpret_cast<T*>(list.data + i * element->element_size);
                        give ? void(*values[i] = entry) : void(entry = *values[i]);
                    }
                }
            };
            const auto is = [&](VariableType type) { return property.type == type; };
            const auto list_of = [&](VariableType type) { return element && element->type == type; };
            const auto called = [&](ScriptObject& o) { return m.World().Names().Text(Field<ScriptName>(m, o, u"Name")); };
            const auto vectors = [&] { numbers(Vectors(m, op, name), IsVector(m, property), element && IsVector(m, *element)); };
            if (Is(m, first, u"Engine.SeqVar_Bool")) // 826DA648, 826DA750
            {
                const std::vector<int32_t*> values = Bools(m, op, name);
                bool& own = *reinterpret_cast<bool*>(at);
                if (!is(VariableType::Bool))
                    return;
                if (give) // the original gives the property's own bit, whichever that is; a variable is only asked whether it is 0
                    for (int32_t* v : values)
                        *v = own;
                else
                    own = std::all_of(values.begin(), values.end(), [](const int32_t* v) { return *v != 0; });
            }
            else if (Is(m, first, u"Engine.SeqVar_Float")) // 826DA820, 826DA9D8
                numbers(Floats(m, op, name), is(VariableType::Float), list_of(VariableType::Float));
            else if (Is(m, first, u"Engine.SeqVar_Int")) // 826DAB60, 826DAD10
                numbers(Ints(m, op, name), is(VariableType::Int), list_of(VariableType::Int));
            else if (Is(m, first, u"Engine.SeqVar_Vector")) // 826DAE98, 826DB170
                vectors();
            else if (Is(m, first, u"Engine.SeqVar_String")) // 826DBFE8, 826DC158
                numbers(Texts(m, op, name), is(VariableType::String), list_of(VariableType::String));
            else if (Is(m, first, u"Engine.SeqVar_Object")) // 826DB568, 826DBE60
            {
                const std::vector<ScriptObject**> objects = Objects(m, state, op, name);
                const bool one = is(VariableType::Object) || is(VariableType::Class) || is(VariableType::Component);
                if (one && give)
                    for (ScriptObject** o : objects)
                        *o = *reinterpret_cast<ScriptObject**>(at);
                else if (one)
                {
                    for (size_t i = 0; i < objects.size(); i++)
                        if (ScriptObject* o = *objects[i])
                        {
                            if (!Allowed(m, property, *o))
                            {
                                Complain(m, state, called(op) + u": Invalid value " + called(first), name, i, *o, property);
                                continue;
                            }
                            *reinterpret_cast<ScriptObject**>(at) = o;
                            break;
                        }
                }
                else if (list_of(VariableType::Object) || list_of(VariableType::Class) || list_of(VariableType::Component))
                {
                    const ScriptArray& list = give ? *reinterpret_cast<ScriptArray*>(at) : Renew(property, at, objects.size());
                    for (size_t i = 0; i < objects.size() && i < size_t(list.count); i++)
                    {
                        ScriptObject*& entry = reinterpret_cast<ScriptObject**>(list.data)[i];
                        if (give)
                            *objects[i] = entry;
                        else if (ScriptObject* o = *objects[i])
                        {
                            if (Allowed(m, *element, *o))
                                entry = o;
                            else
                                Complain(m, state, called(first) + u": Invalid value", name, i, *o, *element);
                        }
                    }
                }
                else if (!give)
                    vectors();
            }
        }

        // Functions 376 (826D48F0) and 372 (826D49E8) of a step
        void ExchangeAll(ScriptMachine& m, EngineState& state, ScriptObject& op, bool give)
        {
            const bool film = !give && Is(m, op, u"Engine.SeqAct_Interp");
            const float rate = film ? Field<float>(m, op, u"PlayRate") : 0.0f;
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                const ScriptName property = link.Get<ScriptName>(u"PropertyName");
                if (variables.count <= 0 || property == ScriptName{})
                    continue;
                const auto it = op.type->by_name.find(property);
                if (it == op.type->by_name.end())
                    continue;
                for (int32_t k = 0; k < variables.count; k++)
                    if (ScriptObject* v = At(variables, k))
                    {
                        Exchange(m, state, op, *v, *it->second, &link.Get<std::u16string>(u"LinkDesc"), give);
                        break;
                    }
            }
            if (film && Field<float>(m, op, u"PlayRate") != rate) // 825D4C78
                if (ScriptObject* copy = Field<ScriptObject*>(m, op, u"ReplicatedActor"))
                    m.Event(*copy, u"Update");
        }

        // Function 400: 826D3158, and 826D9128 of an event
        void NameThoseInvolved(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const int32_t player = Field<int32_t>(m, op, u"PlayerIndex");
            for (int32_t* v : Named(Ints, m, op, u"Player Index"))
                *v = player;
            int32_t gamepad = -1;
            if (state.engine && player >= 0)
                if (const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers"); player < players.count)
                {
                    if (!At(players, player))
                        throw ScriptError("a step set off by a player who is not there");
                    gamepad = Field<int32_t>(m, *At(players, player), u"ControllerId");
                }
            for (int32_t* v : Named(Ints, m, op, u"Gamepad Id"))
                *v = gamepad;
            if (Is(m, op, u"Engine.SequenceEvent"))
            {
                const std::u16string kInstigator = u"Instigator";
                for (ScriptObject** v : Objects(m, state, op, &kInstigator))
                    *v = Field<ScriptObject*>(m, op, u"Instigator");
            }
        }

        // Function 396: a step learns which player set it off
        void TakeImpulse(ScriptMachine& m, ScriptObject& op, ScriptObject* from)
        {
            if (Is(m, op, u"Engine.SeqAct_AndGate")) // 826E7AD8
                throw NotWritten("a step that waits for several others");
            if (!from) // 826D4838
                return;
            Field<int32_t>(m, op, u"PlayerIndex") = Field<int32_t>(m, *from, u"PlayerIndex");
            Field<uint8_t>(m, op, u"GamepadID") = Field<uint8_t>(m, *from, u"GamepadID");
        }

        // An impulse at one of a step's inputs; false if that is closed.
        bool Arrive(ScriptMachine& m, ScriptObject& op, int32_t input)
        {
            const Members link = Input(m, op, input);
            if (link.Get<bool>(u"bDisabled"))
                return false;
            if (link.Get<bool>(u"bHasImpulse"))
                link.Get<int32_t>(u"QueuedActivations")++;
            link.Get<bool>(u"bHasImpulse") = true;
            return true;
        }

        const OwnFunctions& FunctionsOf(ScriptMachine& m, ScriptObject& op)
        {
            static thread_local std::unordered_map<const ObjectType*, OwnFunctions> known;
            static thread_local const ScriptProgram* program = nullptr;
            if (program != &m.Program())
                known.clear(), program = &m.Program();
            const auto [it, is_new] = known.try_emplace(m.Use(&op)->type);
            if (is_new)
                for (const ObjectType* t = op.type; t; t = t->parent)
                {
                    const std::u16string path = m.Program().Path(t->id);
                    for (const auto& [cls, own] : kOwnFunctions)
                        if (path == cls)
                        {
                            OwnFunctions& f = it->second;
                            f.activated = f.activated ? f.activated : own.activated;
                            f.update = f.update ? f.update : own.update;
                            f.deactivated = f.deactivated ? f.deactivated : own.deactivated;
                        }
                }
            return it->second;
        }

        [[noreturn]] void Missing(ScriptMachine& m, ScriptObject& op)
        {
            const std::u16string name = m.Program().Name(op.type->id);
            throw NotWritten("the level scripts' step " + std::string(name.begin(), name.end()));
        }

        // 826D9FB0 (function 436)
        void Remember(ScriptMachine& m, ScriptObject& op, ScriptObject& actor)
        {
            Append(m, op, u"LatentActors", &actor);
            Append(m, actor, u"LatentActions", &op);
        }

        // 826D9C20: an action calls the function of that name in each of its targets
        void CallTargets(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            NameThoseInvolved(m, state, op);
            if (!Field<bool>(m, op, u"bCallHandler"))
                return;
            ScriptName& handler = Field<ScriptName>(m, op, u"HandlerName");
            if (handler == ScriptName{}) // 826D9AF0: "On" and what follows the first _ of the class's name
            {
                const std::u16string cls = m.Program().Name(op.type->id);
                if (const size_t at = cls.find(u'_'); at != cls.npos)
                    handler = m.NameFrom(u"On" + cls.substr(at + 1));
            }
            if (handler == ScriptName{})
                return;
            bool changes_targets = false;
            const ScriptName targets_name{ m.World().Names().Index(u"Targets"), 0 };
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count && !changes_targets; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                changes_targets = link.Get<bool>(u"bModifiesLinkedObject") && link.Get<ScriptName>(u"PropertyName") == targets_name;
            }
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            for (int32_t i = 0; i < targets.count; i++)
            {
                ScriptObject* target = At(targets, i);
                if (!target || !m.Use(target)->type || IsLeaving(m, *target))
                    continue;
                const ScriptFunction* f = m.FindFunction(*target, handler);
                if (!f)
                {
                    // A pawn's controller, or a controller's pawn, may know what to do.
                    ScriptObject* other = Is(m, *target, u"Engine.Pawn") ? Field<ScriptObject*>(m, *target, u"Controller") : nullptr;
                    if (!other && Is(m, *target, u"Engine.Controller"))
                        other = Field<ScriptObject*>(m, *target, u"Pawn");
                    target = other;
                    f = target ? m.FindFunction(*target, handler) : nullptr;
                    if (!f)
                        continue;
                }
                if (IsLeaving(m, *target) || f->parameters.size() + (f->result ? 1 : 0) != 1 || f->result || f->parameters[0]->type != VariableType::Object)
                    continue;
                if (!Allowed(m, *f->parameters[0], op))
                    continue;
                if (Is(m, *target, u"Engine.Actor"))
                {
                    // 824A8D78 (function 348): what never moves cannot be changed on other players' machines either.
                    if (changes_targets && ((Field<bool>(m, *target, u"bStatic") && Field<uint8_t>(m, *target, u"RemoteRole") == 0 && !Field<bool>(m, *target, u"bForceAllowKismetModification")) ||
                                            Field<bool>(m, *target, u"bTearOff")))
                        continue;
                    if (Is(m, op, u"Engine.SeqAct_Latent"))
                        Remember(m, op, *target);
                }
                if (handler.number != 0)
                    throw NotWritten("a level script's event with a number in its name");
                m.Event(*target, m.World().Names().Text(handler.index), &op);
            }
        }

        void ActivateEvent(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* originator, ScriptObject* instigator, const std::vector<int32_t>* outputs, bool first, bool queued);
        bool CheckActivate(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* originator, ScriptObject* instigator, bool test, const std::vector<int32_t>* outputs, bool first);

        void RunStep(ScriptMachine& m, EngineState& state, ScriptObject& graph, ScriptObject& op, float seconds, std::vector<ScriptObject*>& go_on);

        // 826E26A0: the event with which a graph begins that another one switches on
        void EnterFromOutside(ScriptMachine& m, EngineState& state, ScriptObject& event)
        {
            const int32_t most = Field<int32_t>(m, event, u"MaxTriggerCount");
            ScriptObject* const info = WorldInfo(state);
            if (Field<bool>(m, event, u"bEnabled") && info && Field<uint8_t>(m, *info, u"NetMode") != (Field<bool>(m, event, u"bClientSideOnly") ? 1 : 3) &&
                (most == 0 || Field<int32_t>(m, event, u"TriggerCount") < most))
                ActivateEvent(m, state, event, nullptr, nullptr, nullptr, false, false);
        }

        // The five results of comparing two numbers
        template <typename T> void FireComparison(ScriptMachine& m, ScriptObject& op, T a, T b)
        {
            const bool results[] = { !(a > b), a > b, a == b, a < b, !(a < b) };
            for (int32_t i = 0; i < 5; i++)
                if (results[i])
                    Output(m, op, i).Get<bool>(u"bHasImpulse") = true;
        }

        // Function 384: a step is switched on
        void Activated(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const uint32_t own = FunctionsOf(m, op).activated;
            const auto flag = [&](const char16_t* name) -> bool& { return Field<bool>(m, op, name); };
            const auto number = [&](const char16_t* name) -> int32_t& { return Field<int32_t>(m, op, name); };
            switch (own)
            {
            case 0:
            case kNothing: return;
            case 0x826D9C20: // SequenceAction
            case 0x82A63B98: // GameIsReadyToGo
                return CallTargets(m, state, op);
            case 0x826D73B8: // Sequence: the events inside that stand for its inputs
            {
                NameThoseInvolved(m, state, op);
                const int32_t inputs = Links(m, op, u"InputLinks").count;
                std::vector<ScriptObject*> events;
                const ScriptArray& inside = Field<ScriptArray>(m, op, u"SequenceObjects");
                for (int32_t i = 0; i < inside.count; i++)
                    if (ScriptObject* o = At(inside, i); o && Is(m, *o, u"Engine.SeqEvent_SequenceActivated"))
                        events.push_back(o);
                for (int32_t i = 0; i < inputs; i++)
                    if (HasImpulse(m, op, i))
                        for (ScriptObject* e : events)
                            if (e == Input(m, op, i).Get<ScriptObject*>(u"LinkedOp"))
                                EnterFromOutside(m, state, *e);
                flag(u"bActive") = false;
                return;
            }
            case 0x826E6098: // ActivateRemoteEvent
            {
                ScriptObject* info = WorldInfo(state);
                ScriptObject*& instigator = Field<ScriptObject*>(m, op, u"Instigator");
                if (!instigator)
                    instigator = info;
                std::vector<ScriptObject*> events;
                if (ScriptObject* root = Root(m, op))
                    FindInside(m, *root, [&](ScriptObject& o) { return Is(m, o, u"Engine.SeqEvent_RemoteEvent"); }, true, events);
                for (ScriptObject* e : events)
                    if (Field<ScriptName>(m, *e, u"EventName") == Field<ScriptName>(m, op, u"EventName") && Field<bool>(m, *e, u"bEnabled"))
                    {
                        ExchangeAll(m, state, *e, false);
                        CheckActivate(m, state, *e, info, instigator, false, nullptr, false);
                    }
                return;
            }
            case 0x826DA268: // Toggle, ToggleHidden
            {
                const bool on = HasImpulse(m, op, 0), off = !on && HasImpulse(m, op, 1), other = !on && !off && HasImpulse(m, op, 2);
                for (int32_t* v : Named(Bools, m, op, u"Bool"))
                    if (on || off || other)
                        *v = on || (other && !*v);
                const ScriptArray events = Link(m, op, u"EventLinks", 0).Get<ScriptArray>(u"LinkedEvents");
                for (int32_t i = 0; i < events.count; i++)
                {
                    ScriptObject* e = At(events, i);
                    if (!e)
                        continue;
                    bool& enabled = Field<bool>(m, *e, u"bEnabled");
                    if (on || off || other)
                        enabled = on || (other && !enabled);
                    const ScriptArray& same = Field<ScriptArray>(m, *e, u"DuplicateEvts");
                    for (int32_t k = 0; k < same.count; k++)
                        if (ScriptObject* copy = At(same, k))
                        {
                            Field<bool>(m, *copy, u"bEnabled") = enabled;
                            m.Event(*copy, u"Toggled");
                        }
                    m.Event(*e, u"Toggled");
                }
                CallTargets(m, state, op);
                return;
            }
            case 0x826E1D60: // SetBool
            {
                const std::vector<int32_t*> from = Named(Bools, m, op, u"Value");
                const bool value = from.empty() ? flag(u"DefaultValue") : std::all_of(from.begin(), from.end(), [](const int32_t* v) { return *v != 0; });
                for (int32_t* v : Named(Bools, m, op, u"Target"))
                    *v = value;
                return;
            }
            case 0x826CCC58: // SetInt
            {
                const ScriptArray& values = Field<ScriptArray>(m, op, u"Value");
                number(u"Target") = 0;
                for (int32_t i = 0; i < values.count; i++)
                    number(u"Target") = int32_t(uint32_t(number(u"Target")) + reinterpret_cast<const uint32_t*>(values.data)[i]);
                return;
            }
            case 0x826E0F18: // CompareBool
            {
                const std::vector<int32_t*> values = Named(Bools, m, op, u"Bool");
                const bool all = flag(u"bResult") = std::all_of(values.begin(), values.end(), [](const int32_t* v) { return *v != 0; });
                return Fire(Output(m, op, all ? 0 : 1));
            }
            case 0x826CDCF0: return FireComparison(m, op, number(u"ValueA"), number(u"ValueB")); // CompareInt
            case 0x826CDB98: return FireComparison(m, op, Field<float>(m, op, u"ValueA"), Field<float>(m, op, u"ValueB")); // CompareFloat
            case 0x826CDFA8: // Increment
                number(u"ValueA") = int32_t(uint32_t(number(u"ValueA")) + uint32_t(number(u"IncrementAmount")));
                return FireComparison(m, op, number(u"ValueA"), number(u"ValueB"));
            case 0x826C9DE0: // Gate
            {
                const bool in = HasImpulse(m, op, 0);
                bool& open = flag(u"bOpen");
                bool opens = false;
                if (HasImpulse(m, op, 1))
                    open = opens = true;
                else if (HasImpulse(m, op, 2))
                    open = false;
                else if (HasImpulse(m, op, 3))
                    open = opens = !open;
                if (opens)
                    number(u"CurrentCloseCount") = number(u"ActivateCount") + number(u"AutoCloseCount") - (in ? 1 : 0);
                if (!open || !in)
                    return;
                Fire(Output(m, op, 0));
                if (number(u"AutoCloseCount") > 0 && number(u"ActivateCount") >= number(u"CurrentCloseCount"))
                    open = false;
                return;
            }
            case 0x826CD508: // Switch
            {
                const ScriptArray& indices = Field<ScriptArray>(m, op, u"Indices");
                for (int32_t i = 0; i < indices.count; i++)
                {
                    int32_t& index = reinterpret_cast<int32_t*>(indices.data)[i];
                    const int32_t outputs = Outputs(m, op);
                    if (index - 1 >= 0 && index - 1 < outputs)
                        if (const Members out = Output(m, op, index - 1); !out.Get<bool>(u"bDisabled"))
                        {
                            Fire(out);
                            if (flag(u"bAutoDisableLinks"))
                                out.Get<bool>(u"bDisabled") = true;
                        }
                    if (const int32_t step = number(u"IncrementAmount"); step != 0)
                    {
                        const int32_t next = index + step;
                        if (flag(u"bLooping") && outputs == 0)
                            throw NotWritten("a switch without outputs");
                        index = flag(u"bLooping") ? (next - 1) % outputs + 1 : next;
                    }
                }
                return;
            }
            case 0x826E0840: // Delay
                Field<float>(m, op, u"RemainingTime") = Field<float>(m, op, u"Duration");
                Field<float>(m, op, u"LastUpdateTime") = Now(m, state);
                return;
            case 0x826DEA98: // FinishSequence: goes on after the graph that it is in
            {
                ScriptObject* graph = Parent(m, op);
                for (int32_t i = 0; graph && i < Outputs(m, *graph); i++)
                {
                    const Members out = Output(m, *graph, i);
                    if (out.Get<ScriptObject*>(u"LinkedOp") != &op || out.Get<bool>(u"bDisabled"))
                        continue;
                    const ScriptArray& links = out.Get<ScriptArray>(u"Links");
                    ScriptObject* around = Parent(m, *graph);
                    for (int32_t k = 0; k < links.count; k++)
                    {
                        const Members to(m, *out.Type().by_name.at({ m.World().Names().Index(u"Links"), 0 })->element->structure, links.data + size_t(k) * out.Type().by_name.at({ m.World().Names().Index(u"Links"), 0 })->element->element_size);
                        ScriptObject* next = to.Get<ScriptObject*>(u"LinkedOp");
                        const int32_t input = to.Get<int32_t>(u"InputLinkIdx");
                        if (!next || input < 0 || input >= Links(m, *next, u"InputLinks").count)
                            continue;
                        const float delay = Input(m, *next, input).Get<float>(u"ActivateDelay") + out.Get<float>(u"ActivateDelay");
                        if (delay > 0.0f)
                            QueueLater(m, around, op, next, input, delay);
                        else if (Arrive(m, *next, input))
                        {
                            Queue(m, around, *next, true);
                            ShowComment(m, state, *next);
                        }
                    }
                    return;
                }
                return;
            }
            case 0x82C71EF0: // WaitForLevelsVisible and others that go on for a while
                flag(u"bAborted") = false;
                CallTargets(m, state, op);
                if (Field<ScriptArray>(m, op, u"LatentActors").count == 0)
                    flag(u"bAborted") = true;
                return;
            case 0x82C0B5C0: // CurrentPlatform: the third stands for this console, and for this PC port of it
                if (Outputs(m, op) > 2)
                    Fire(Output(m, op, 2));
                return;
            default: return ActivateStep(m, state, op, own);
            }
        }

        // Function 380: whether a step is done
        bool Update(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
        {
            const uint32_t own = FunctionsOf(m, op).update;
            switch (own)
            {
            case 0:
            case kDoneAtOnce: return true;
            case kNeverDone: return false;
            case 0x826D63B8: UpdateSequence(m, state, op, seconds); return false;
            case 0x826E0878: // Delay
            {
                bool& runs = Field<bool>(m, op, u"bDelayActive");
                if (HasImpulse(m, op, 0))
                {
                    if (Field<bool>(m, op, u"bStartWillRestart"))
                    {
                        Field<float>(m, op, u"RemainingTime") = Field<float>(m, op, u"Duration");
                        Field<float>(m, op, u"LastUpdateTime") = Now(m, state);
                    }
                    runs = true;
                }
                else if (HasImpulse(m, op, 1))
                {
                    runs = false;
                    return true;
                }
                else if (HasImpulse(m, op, 2))
                    runs = false;
                if (!runs || Now(m, state) == Field<float>(m, op, u"LastUpdateTime"))
                    return false;
                float& left = Field<float>(m, op, u"RemainingTime");
                left -= seconds;
                if (left > 0.0f)
                    return false;
                Fire(Output(m, op, 0));
                return true;
            }
            case 0x826DA080: // Latent
            {
                ScriptArray& actors = Field<ScriptArray>(m, op, u"LatentActors");
                const ObjectVariable& element = ElementOf(m, op, u"LatentActors");
                if (Field<bool>(m, op, u"bAborted"))
                    ResizeArray(element, actors, 0);
                for (int32_t i = 0; i < actors.count; i++)
                {
                    ScriptObject* actor = At(actors, i);
                    bool busy = false;
                    if (actor && !IsLeaving(m, *actor))
                    {
                        const ScriptArray& steps = Field<ScriptArray>(m, *actor, u"LatentActions");
                        for (int32_t k = 0; k < steps.count && !busy; k++)
                            busy = At(steps, k) == &op;
                    }
                    if (!busy)
                        RemoveFromArray(element, actors, i--, 1);
                }
                return !m.Ask(op, u"Update", seconds) && actors.count == 0;
            }
            default: return UpdateStep(m, state, op, own, seconds);
            }
        }

        // Function 388
        void Deactivated(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const uint32_t own = FunctionsOf(m, op).deactivated;
            switch (own)
            {
            case kNothing: return;
            case 0x82C09238: EndCamera(m, state, op); return FireAll(m, op); // StaticCamera
            case 0x82A5AC68: // ActivatePostProcess: one of its outputs says how it went
            {
                uint8_t& went = Field<uint8_t>(m, op, u"CurrentState");
                if (went < 128)
                    FireIf(m, op, went);
                went = 0;
                return FireAll(m, op);
            }
            case 0x82BFE8E8: FireIf(m, op, 0); return FireAll(m, op); // ModifyDynamicLightEnvironment, ToggleSceneRain and the like
            case 0: // 826D4858
            case 0x82C00350: // the same, for TogglePawn
                return FireAll(m, op);
            case 0x826DA1F0: // Latent
            case 0x82C71F40: // the same, for WaitForLocalizedPackages
            {
                bool& aborted = Field<bool>(m, op, u"bAborted");
                if (const int32_t outputs = Outputs(m, op); outputs > 0)
                    Fire(Output(m, op, aborted && outputs > 1 ? 1 : 0));
                aborted = false;
                return;
            }
            default: return DeactivateStep(m, state, op, own);
            }
        }

        // 826D8C00 (function 448 of an event)
        void ActivateEvent(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* originator, ScriptObject* instigator, const std::vector<int32_t>* outputs, bool first, bool queued)
        {
            Field<ScriptObject*>(m, event, u"Originator") = originator;
            Field<ScriptObject*>(m, event, u"Instigator") = instigator;
            if (!queued)
            {
                Field<int32_t>(m, event, u"TriggerCount")++;
                Field<float>(m, event, u"ActivationTime") = Now(m, state);
            }
            ScriptObject* graph = Parent(m, event);
            bool& active = Field<bool>(m, event, u"bActive");
            if (active && graph) // once more, later
            {
                ScriptArray& waiting = Field<ScriptArray>(m, *graph, u"QueuedActivations");
                InsertInArray(ElementOf(m, *graph, u"QueuedActivations"), waiting, waiting.count, 1);
                const Members entry = InList(m, *graph, u"QueuedActivations", waiting, waiting.count - 1);
                entry.Get<ScriptObject*>(u"ActivatedEvent") = &event;
                entry.Get<ScriptObject*>(u"InOriginator") = originator;
                entry.Get<ScriptObject*>(u"InInstigator") = instigator;
                entry.Get<bool>(u"bPushTop") = first;
                if (outputs)
                {
                    const ObjectVariable& list = *entry.Type().by_name.at({ m.World().Names().Index(u"ActivateIndices"), 0 });
                    const ScriptArray& indices = Renew(list, entry.Data() + list.offset, outputs->size());
                    std::copy(outputs->begin(), outputs->end(), reinterpret_cast<int32_t*>(indices.data));
                }
                return;
            }
            active = true;
            Activated(m, state, event);
            m.Event(event, u"Activated");
            NameThoseInvolved(m, state, event);
            ExchangeAll(m, state, event, true);
            const int32_t count = Outputs(m, event);
            if (!outputs)
                for (int32_t i = 0; i < count; i++)
                    Fire(Output(m, event, i));
            else
                for (const int32_t i : *outputs)
                    if (i >= 0 && i < count)
                        Fire(Output(m, event, i));
            ShowComment(m, state, event);
            Queue(m, graph, event, first);
        }

        // 824A8D00: whether an actor belongs to a player in the end
        bool IsPlayers(ScriptMachine& m, ScriptObject& actor)
        {
            ScriptObject* top = &actor;
            while (ScriptObject* owner = Field<ScriptObject*>(m, *top, u"Owner"))
                top = owner;
            return Is(m, *top, u"Engine.Controller") && Field<bool>(m, *top, u"bIsPlayer");
        }

        // 826D8F48 (function 436 of an event)
        bool CheckActivate(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* originator, ScriptObject* instigator, bool test, const std::vector<int32_t>* outputs, bool first)
        {
            if (Is(m, event, u"Engine.SeqEvent_Touch")) // 826D93E0: it only ever looks
            {
                test = true;
                const auto any = [&](const char16_t* list) {
                    const ScriptArray& classes = Field<ScriptArray>(m, event, list);
                    for (int32_t i = 0; i < classes.count; i++)
                        if (!At(classes, i) || m.Program().IsA(m.Use(instigator)->type->id, At(classes, i)->stored))
                            return true;
                    return false;
                };
                if (!Field<bool>(m, event, u"bEnabled") || !instigator || any(u"IgnoredClassProximityTypes"))
                    return false;
                if (Field<ScriptArray>(m, event, u"ClassProximityTypes").count > 0 && !any(u"ClassProximityTypes"))
                    return false;
            }
            for (const char16_t* cls : { u"Engine.SeqEvent_AISeeEnemy", u"Engine.SeqEvent_GetInventory", u"Engine.SeqEvent_ParticleEvent", u"Engine.SeqEvent_ProjectileLanded", u"Engine.SeqEvent_SeeDeath",
                                         u"Engine.SeqEvent_Used", u"GameFramework.SeqEvent_CrowdAgentReachedDestination" })
                if (Is(m, event, cls))
                    throw NotWritten("an event of level scripts with conditions of its own");
            if (Is(m, event, u"SHGame.SeqEvent_Shockwave")) // 82BF9CD0: a wave came into one of its volumes
            {
                if (!Field<bool>(m, event, u"bEnabled") || test)
                    return false;
                const std::u16string name = u"Volume";
                ScriptObject* const volume = As(m, instigator, u"Engine.Volume");
                if (std::ranges::none_of(Objects(m, state, event, &name), [&](ScriptObject** one) { return As(m, *one, u"Engine.Volume") == volume; }))
                    return false;
            }
            // Events about people: 82C02C28 somebody is there, 82C02A28 went with their level, 82C025E8 and 82C07770 died. They wait for some of them,
            // if they name any. (82C02A28 would give the health to "Hitpoints Left" too, but only looks for it among what stands for an object.)
            const bool loaded = Is(m, event, u"SHGame.SeqEvent_PawnLoaded"), dead = Is(m, event, u"SHGame.SeqEvent_PawnDead"), many = Is(m, event, u"SHGame.SeqEvent_PawnsDead");
            if (loaded || dead || many || Is(m, event, u"SHGame.SeqEvent_PawnKilledByStreaming"))
            {
                constexpr uint8_t kKnockedDown = 1, kAny = 2; // SHGame's EPawnStatus: the health is not all gone, or it does not matter
                const auto person = [&](ScriptObject* o) { return o && Is(m, *o, u"Engine.Controller") ? As(m, Field<ScriptObject*>(m, *o, u"Pawn"), u"SHGame.SHPawn") : As(m, o, u"SHGame.SHPawn"); };
                const auto named = [&](const std::u16string& name, const ScriptObject* one) {
                    const std::vector<ScriptObject**> awaited = Objects(m, state, event, &name);
                    return awaited.empty() || std::ranges::any_of(awaited, [&](ScriptObject** other) { return person(*other) == one; });
                };
                ScriptObject* const who = Field<bool>(m, event, u"bEnabled") && !test ? person(originator) : nullptr;
                if (!who)
                    return false;
                if (dead || many)
                {
                    ScriptObject* const by = person(instigator);
                    const uint8_t wanted = Field<uint8_t>(m, event, u"m_DesiredPawnStatus");
                    if ((many && !by) || (wanted != kAny && (wanted == kKnockedDown) != (Field<int32_t>(m, *who, u"Health") > 0)))
                        return false;
                    const auto kind = [&](const char16_t* list, ScriptObject& one) {
                        const ScriptArray& kinds = Field<ScriptArray>(m, event, list);
                        const uint8_t own = Field<uint8_t>(m, one, u"m_PawnType");
                        return kinds.count == 0 || std::ranges::count(reinterpret_cast<const uint8_t*>(kinds.data), reinterpret_cast<const uint8_t*>(kinds.data) + kinds.count, own) > 0;
                    };
                    if (many ? !kind(u"m_VictimType", *who) || !kind(u"m_KillerType", *by) : !named(u"Victim", who) || !named(u"Killer", by))
                        return false;
                }
                else if (!named(loaded ? u"Pawn" : u"Victim", who))
                    return false;
            }
            ScriptObject* info = WorldInfo(state);
            if (!info || Field<uint8_t>(m, *info, u"NetMode") == (Field<bool>(m, event, u"bClientSideOnly") ? 1 : 3) || !Field<bool>(m, *info, u"bBegunPlay") || IsLeaving(m, event))
                return false;
            if (ScriptObject* graph = Parent(m, event); graph && !IsEnabled(m, *graph))
                return false;
            if (!originator || (Field<bool>(m, event, u"bPlayerOnly") && (!instigator || !IsPlayers(m, *instigator))))
                return false;
            const int32_t times = Field<int32_t>(m, event, u"TriggerCount"), most = Field<int32_t>(m, event, u"MaxTriggerCount");
            if (most != 0 && times >= most)
                return false;
            const float pause = Field<float>(m, event, u"ReTriggerDelay");
            if (pause != 0.0f && times != 0 && state.events_wait && !(Now(m, state) - Field<float>(m, event, u"ActivationTime") > pause))
                return false;
            if (!test && Field<bool>(m, event, u"bEnabled"))
                ActivateEvent(m, state, event, originator, instigator, outputs, first, false);
            return true;
        }

        // Who counts as touching: for some events the one who shot a projectile
        ScriptObject* WhoTouches(ScriptMachine& m, ScriptObject& event, ScriptObject& other)
        {
            if (Field<bool>(m, event, u"bUseInstigator") && Is(m, other, u"Engine.Projectile"))
                if (ScriptObject* who = Field<ScriptObject*>(m, other, u"Instigator"))
                    return who;
            return &other;
        }

        // 82BFF010, in front of 82BFEF70 and 82BFEFC0
        bool IsAwaited(ScriptMachine& m, ScriptObject& event, ScriptObject& other)
        {
            const DefinitionId named = m.Program().Find(u"SHGame.SeqEvent_TouchNamed"), entity = m.Program().Find(u"SHGame.EntityBase");
            if (!named || !m.Program().IsA(m.Use(&event)->type->id, named))
                return true;
            const std::u16string name = entity && m.Program().IsA(m.Use(&other)->type->id, entity) ? Folded(Field<std::u16string>(m, other, u"m_Name")) : std::u16string{};
            const ScriptArray& names = Field<ScriptArray>(m, event, u"m_Names");
            for (int32_t i = 0; i < names.count; i++)
                if (Folded(reinterpret_cast<const std::u16string*>(names.data)[i]) == name)
                    return true;
            return false;
        }

        bool HasSides(ScriptMachine& m, ScriptObject& event)
        {
            const DefinitionId sides = m.Program().Find(u"SHGame.SeqEvent_Touch2Sided");
            return sides && m.Program().IsA(m.Use(&event)->type->id, sides);
        }
        bool IsInFront(ScriptMachine& m, ScriptObject& area, ScriptObject& other) // 82BFECC8
        {
            if (!Is(m, area, u"SHGame.SHTriggerVolume"))
                throw ScriptError("the sides of something that has none");
            const Vector &from = Field<Vector>(m, area, u"Location"), &to = Field<Vector>(m, other, u"Location");
            const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z, square = MulAdd(y, y, MulAdd(x, x, z * z));
            const float times = square == 1.0f ? 1.0f : square < 1.0e-8f ? 0.0f : float(1.0 / std::sqrt(double(square)));
            const auto ahead = Matrix::FromRotationAndOrigin(Field<Rotator>(m, area, u"m_Rot"), {}).m[0];
            return MulAdd(ahead[1], times * y, MulAdd(ahead[2], times * z, ahead[0] * (times * x))) > 0.0f;
        }

        // 826D5A80: all steps that are due, and those that follow from them
        void RunSteps(ScriptMachine& m, EngineState& state, ScriptObject& graph, float seconds)
        {
            ScriptArray& later = Field<ScriptArray>(m, graph, u"DelayedActivatedOps");
            for (int32_t i = 0; i < later.count; i++)
            {
                const Members entry = InList(m, graph, u"DelayedActivatedOps", later, i);
                if ((entry.Get<float>(u"RemainingDelay") -= seconds) > 0.0f)
                    continue;
                ScriptObject* op = entry.Get<ScriptObject*>(u"Op");
                if (!op)
                    throw ScriptError("an impulse for no step");
                if (Arrive(m, *op, entry.Get<int32_t>(u"InputIdx")))
                {
                    TakeImpulse(m, *op, entry.Get<ScriptObject*>(u"ActivatorOp"));
                    ShowComment(m, state, *op);
                    Queue(m, &graph, *op, false);
                }
                RemoveFromArray(ElementOf(m, graph, u"DelayedActivatedOps"), later, i--, 1);
            }

            ScriptArray& next = Field<ScriptArray>(m, graph, u"ActiveSequenceOps");
            std::vector<ScriptObject*> go_on; // that are still on afterwards
            for (int32_t steps = 1; next.count > 0 && steps < 1000; steps++)
            {
                ScriptObject* op = At(next, next.count - 1);
                RemoveFromArray(ElementOf(m, graph, u"ActiveSequenceOps"), next, next.count - 1, 1);
                if (op)
                    RunStep(m, state, graph, *op, seconds, go_on);
                ScriptArray& waiting = Field<ScriptArray>(m, graph, u"QueuedActivations");
                if (next.count == 0 && waiting.count > 0)
                {
                    const Members entry = InList(m, graph, u"QueuedActivations", waiting, 0);
                    const ScriptArray& indices = entry.Get<ScriptArray>(u"ActivateIndices");
                    const auto* from = reinterpret_cast<const int32_t*>(indices.data);
                    const std::vector<int32_t> outputs(from, from + indices.count);
                    ScriptObject* event = entry.Get<ScriptObject*>(u"ActivatedEvent");
                    if (!event)
                        throw ScriptError("no event waits");
                    ActivateEvent(m, state, *event, entry.Get<ScriptObject*>(u"InOriginator"), entry.Get<ScriptObject*>(u"InInstigator"), outputs.empty() ? nullptr : &outputs, entry.Get<bool>(u"bPushTop"), true);
                    RemoveFromArray(ElementOf(m, graph, u"QueuedActivations"), waiting, 0, 1);
                }
            }
            for (; !go_on.empty(); go_on.pop_back())
                if (Field<bool>(m, *go_on.back(), u"bActive"))
                    Queue(m, &graph, *go_on.back(), true);
        }

        void RunStep(ScriptMachine& m, EngineState& state, ScriptObject& graph, ScriptObject& op, float seconds, std::vector<ScriptObject*>& go_on)
        {
            bool& active = Field<bool>(m, op, u"bActive");
            const bool& latent = Field<bool>(m, op, u"bLatentExecution");
            ExchangeAll(m, state, op, false);
            if (!active)
            {
                active = true;
                Field<int32_t>(m, op, u"ActivateCount")++;
                Activated(m, state, op);
                m.Event(op, u"Activated");
            }
            struct Impulse
            {
                ScriptObject* op;
                int32_t input;
            };
            std::vector<Impulse> impulses;
            if (active)
            {
                active = !Update(m, state, op, seconds);
                if (!active)
                {
                    Deactivated(m, state, op);
                    m.Event(op, u"Deactivated");
                    ExchangeAll(m, state, op, true);
                }
                else if (latent && std::find(go_on.begin(), go_on.end(), &op) == go_on.end())
                    go_on.push_back(&op);
                if (!active || latent)
                    for (int32_t i = 0; i < Outputs(m, op); i++)
                    {
                        const Members out = Output(m, op, i);
                        if (!out.Get<bool>(u"bHasImpulse"))
                            continue;
                        const ScriptArray& links = out.Get<ScriptArray>(u"Links");
                        const ObjectVariable& element = *out.Type().by_name.at({ m.World().Names().Index(u"Links"), 0 })->element;
                        for (int32_t k = 0; k < links.count; k++)
                        {
                            const Members to(m, *element.structure, links.data + size_t(k) * element.element_size);
                            ScriptObject* follower = to.Get<ScriptObject*>(u"LinkedOp");
                            if (!follower)
                                continue;
                            const int32_t input = to.Get<int32_t>(u"InputLinkIdx");
                            const float delay = Input(m, *follower, input).Get<float>(u"ActivateDelay") + out.Get<float>(u"ActivateDelay");
                            if (delay > 0.0f)
                                QueueLater(m, &graph, op, follower, input, delay);
                            else
                                impulses.push_back({ follower, input });
                        }
                    }
            }
            const int32_t inputs = Links(m, op, u"InputLinks").count;
            for (int32_t i = 0; i < inputs; i++)
            {
                const Members in = Input(m, op, i);
                int32_t& queued = in.Get<int32_t>(u"QueuedActivations");
                if (queued > 0 && !latent)
                {
                    queued--;
                    Queue(m, &graph, op, false);
                }
                else
                {
                    in.Get<bool>(u"bHasImpulse") = false;
                    queued = 0;
                }
            }
            for (int32_t i = 0; i < Outputs(m, op); i++)
                Output(m, op, i).Get<bool>(u"bHasImpulse") = false;
            for (; !impulses.empty(); impulses.pop_back())
                if (const auto [to, input] = impulses.back(); Arrive(m, *to, input))
                {
                    TakeImpulse(m, *to, &op);
                    Queue(m, &graph, *to, true);
                    ShowComment(m, state, *to);
                }
        }
    }

    // 826D63B8 (function 380 of a graph)
    std::vector<ScriptObject*> Steps::EventsOfLevel(ScriptMachine& m, EngineState& state, const char16_t* kind)
    {
        std::vector<ScriptObject*> events;
        ScriptObject* const graph = state.levels.empty() || state.levels[0].graphs.empty() ? nullptr : state.levels[0].graphs[0];
        if (!graph)
            return events;
        ScriptObject* const root = Root(m, *graph);
        FindInside(m, root ? *root : *graph, [&](ScriptObject& o) { return Is(m, o, kind); }, true, events);
        return events;
    }

    void Steps::ActivateRemoteEvents(ScriptMachine& m, EngineState& state, ScriptName name)
    {
        for (ScriptObject* e : EventsOfLevel(m, state, u"Engine.SeqEvent_RemoteEvent"))
            if (Field<ScriptName>(m, *e, u"EventName") == name && Field<bool>(m, *e, u"bEnabled"))
            {
                ExchangeAll(m, state, *e, false);
                HappensAnyway(m, state, *e, nullptr, nullptr); // function 448, whatever its conditions are
            }
    }

    bool Steps::ActivateEvent(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject& actor) { return Steps::CheckActivate(m, state, event, &actor, nullptr, false, nullptr, false); }

    // 826D9860, 826D96F0, 82BFEF70
    void Steps::RaiseEvents(ScriptMachine& m, EngineState& state, ScriptObject& actor, const char16_t* kind, ScriptObject* who, int32_t output, const std::function<bool(ScriptObject&)>& fits)
    {
        std::vector<ScriptObject*> waiting; // 82B34D68: all of them are found before the first one happens
        const ScriptArray& events = Field<ScriptArray>(m, actor, u"GeneratedEvents");
        for (int32_t i = 0; i < events.count; i++)
            if (ScriptObject* event = At(events, i); event && Is(m, *event, kind) && Field<bool>(m, *event, u"bEnabled"))
                if (const int32_t most = Field<int32_t>(m, *event, u"MaxTriggerCount"); most == 0 || Field<int32_t>(m, *event, u"TriggerCount") < most)
                    waiting.push_back(event);
        const std::vector<int32_t> outputs{ output };
        for (ScriptObject* event : waiting)
            if (!fits || fits(*event))
                CheckActivate(m, state, *event, &actor, who, false, &outputs, false);
    }

    void Steps::RaiseEvent(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* actor, ScriptObject* who, int32_t output)
    {
        const std::vector<int32_t> outputs{ output };
        CheckActivate(m, state, event, actor, who, false, &outputs, false);
    }

    void Steps::GraphBegins(ScriptMachine& m, EngineState& state, ScriptObject& graph)
    {
        constexpr std::u16string_view kLevel = u".PersistentLevel";
        const ScriptObject* const around = Field<ScriptObject*>(m, graph, u"Outer");
        const bool outermost = !around || around->path.ends_with(kLevel);
        const ScriptArray& inside = Field<ScriptArray>(m, graph, u"SequenceObjects");
        for (int32_t i = 0; i < inside.count; i++)
        {
            ScriptObject* const one_inside = m.Use(At(inside, i));
            if (!one_inside)
                throw ScriptError("an event graph with nothing in one of its places");
            ScriptObject& event = *one_inside;
            if (Is(m, event, u"SHGame.SeqEvent_PawnLoaded")) // function 364, 82C02D68: the first of its people that is there already
            {
                const std::u16string pawn = u"Pawn";
                for (ScriptObject** const one : Objects(m, state, event, &pawn))
                {
                    ScriptObject* who = m.Use(*one);
                    if (who && Is(m, *who, u"Engine.Controller"))
                        who = m.Use(Field<ScriptObject*>(m, *who, u"Pawn"));
                    if (who && Is(m, *who, u"SHGame.SHPawn"))
                    {
                        RaiseEvent(m, state, event, who, who, 1);
                        break;
                    }
                }
            }
            if (outermost && Is(m, event, u"Engine.SeqEvent_SequenceActivated"))
                EnterFromOutside(m, state, event);
            if (Is(m, event, u"Engine.SeqEvent_LevelLoaded") && Outputs(m, event) > 0 && Output(m, event, 0).Get<ScriptArray>(u"Links").count > 0)
                RaiseEvent(m, state, event, WorldInfo(state), nullptr, 0);
        }
    }

    bool Steps::MayHappen(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* actor, ScriptObject* who) { return CheckActivate(m, state, event, actor, who, false, nullptr, false); }
    void Steps::GiveNumber(ScriptMachine& m, ScriptObject& op, const std::u16string& name, float value)
    {
        for (float* one : Floats(m, op, &name))
            *one = value;
    }
    void Steps::GivePlace(ScriptMachine& m, ScriptObject& op, const std::u16string& name, const Vector& value)
    {
        for (Vector* one : Vectors(m, op, &name))
            *one = value;
    }

    void Steps::HappensAnyway(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject* actor, ScriptObject* who) { ActivateEvent(m, state, event, actor, who, nullptr, false, false); }

    std::vector<ScriptObject*> Steps::AllInside(ScriptMachine& m, ScriptObject* graph, const char16_t* kind)
    {
        std::vector<ScriptObject*> found;
        if (graph)
            FindInside(m, *graph, [&](ScriptObject& o) { return Is(m, o, kind); }, true, found);
        return found;
    }

    void Steps::RaiseNote(ScriptMachine& m, EngineState& state, ScriptObject& holder, const char16_t* kind, ScriptName name, ScriptObject* actor, ScriptObject* who, int32_t output)
    {
        const ScriptArray& events = Field<ScriptArray>(m, holder, u"GeneratedEvents");
        const std::vector<int32_t> outputs{ output };
        const bool all = output < 0;
        const auto ask = [&](ScriptObject* event) {
            if (event && Is(m, *event, kind) && Field<ScriptName>(m, *event, all ? u"NotifyName" : +u"m_NotifyID") == name)
                CheckActivate(m, state, *event, actor, who, false, all ? nullptr : &outputs, false);
        };
        if (all)
            for (int32_t i = 0; i < events.count; i++)
                ask(At(events, i));
        else
            for (int32_t i = events.count; i-- > 0;)
                ask(At(events, i));
    }

    bool Steps::TouchBegins(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject& actor, ScriptObject& other, bool test)
    {
        if (!IsAwaited(m, event, other))
            return false;
        ScriptObject* who = WhoTouches(m, event, other);
        if (!Field<bool>(m, event, u"bAllowDeadPawns") && Is(m, *who, u"Engine.Pawn") && Field<int32_t>(m, *who, u"Health") <= 0)
            if (ScriptObject* controller = Field<ScriptObject*>(m, *who, u"Controller"); !controller || Field<bool>(m, *controller, u"bDeleteMe"))
                return false;
        if (!CheckActivate(m, state, event, &actor, who, test, nullptr, false))
            return false;
        if (LineHit hit; Field<bool>(m, event, u"bForceOverlapping") && !ActorsOverlap(m, state, *who, actor, hit, nullptr, nullptr, {}))
            return false;
        if (test)
            return true;
        if (HasSides(m, event)) // 82BFEDE8
        {
            Append(m, event, u"TouchedList", who);
            const std::vector<int32_t> side{ IsInFront(m, actor, *who) ? 0 : 2 };
            ActivateEvent(m, state, event, &actor, who, &side, false, false);
            return true;
        }
        const std::vector<int32_t> touched{ 0 };
        ActivateEvent(m, state, event, &actor, who, &touched, false, false);
        Append(m, event, u"TouchedList", who);
        return true;
    }

    // 826D99B0, 826D97A0, 82BFEFC0
    void Steps::TouchEnds(ScriptMachine& m, EngineState& state, ScriptObject& event, ScriptObject& actor, ScriptObject& other)
    {
        if (!IsAwaited(m, event, other))
            return;
        ScriptObject* who = WhoTouches(m, event, other);
        ScriptArray& touched = Field<ScriptArray>(m, event, u"TouchedList");
        int32_t at = 0;
        while (at < touched.count && At(touched, at) != who)
            at++;
        if (at == touched.count)
            return;
        // The end counts even right after the beginning, and for others than players.
        float& last = Field<float>(m, event, u"ActivationTime");
        bool& only_players = Field<bool>(m, event, u"bPlayerOnly");
        const float last_before = last;
        const bool only_players_before = only_players;
        last = 0.0f;
        only_players = false;
        const bool goes = CheckActivate(m, state, event, &actor, who, false, nullptr, false);
        last = last_before;
        only_players = only_players_before;
        if (!goes)
            return;
        RemoveFromArray(ElementOf(m, event, u"TouchedList"), touched, at, 1);
        if (HasSides(m, event)) // 82BFEEB8
        {
            const std::vector<int32_t> side{ IsInFront(m, actor, *who) ? 1 : 3 };
            return ActivateEvent(m, state, event, &actor, who, &side, false, false);
        }
        std::vector<int32_t> outputs{ 1 };
        if (touched.count == 0)
            outputs.push_back(2);
        ActivateEvent(m, state, event, &actor, who, &outputs, false, false);
    }

    void UpdateSequence(ScriptMachine& m, EngineState& state, ScriptObject& graph, float seconds)
    {
        using namespace Steps;
        if (Field<ScriptArray>(m, graph, u"UnregisteredEvents").count > 0)
            throw NotWritten("an event of level scripts that waits for what sets it off");
        if (!IsEnabled(m, graph))
            return;
        RunSteps(m, state, graph, seconds);
        ScriptArray& inside = Field<ScriptArray>(m, graph, u"NestedSequences");
        for (int32_t i = 0; i < inside.count; i++)
            if (ScriptObject* g = At(inside, i))
                UpdateSequence(m, state, *g, seconds);
            else
                RemoveFromArray(ElementOf(m, graph, u"NestedSequences"), inside, i--, 1);
    }

    void RegisterSequences(ScriptMachine& machine, EngineState& state)
    {
        using namespace Steps;
        // They add to the list that they are given.
        machine.Register(u"Engine.SequenceOp.GetObjectVars", [&state](NativeCall& call) { // 826D3700
            const std::u16string& name = call.Get<std::u16string>(1);
            ScriptArray& list = call.Get<ScriptArray>(0);
            for (ScriptObject** v : Objects(call.machine, state, *call.self, name.empty() ? nullptr : &name))
            {
                InsertInArray(*call.function.parameters[0]->element, list, list.count, 1);
                reinterpret_cast<ScriptObject**>(list.data)[list.count - 1] = *v;
            }
        });
        machine.Register(u"Engine.SequenceOp.GetBoolVars", [](NativeCall& call) { // 826D3988
            const std::u16string& name = call.Get<std::u16string>(1);
            ScriptArray& list = call.Get<ScriptArray>(0);
            for (const int32_t* v : Bools(call.machine, *call.self, name.empty() ? nullptr : &name))
            {
                InsertInArray(*call.function.parameters[0]->element, list, list.count, 1);
                reinterpret_cast<uint8_t*>(list.data)[list.count - 1] = *v != 0;
            }
        });
        machine.Register(u"Engine.SequenceOp.ActivateNamedOutputLink", [](NativeCall& call) { // 8252E1A8, 826D4208: the first of that name
            call.Return(FireNamed(call.machine, *call.self, call.Get<std::u16string>(0)));
        });
        machine.Register(u"Engine.SequenceOp.PopulateLinkedVariableValues", [&state](NativeCall& call) { ExchangeAll(call.machine, state, *call.self, true); }); // 8252E240
        machine.Register(u"Engine.SequenceOp.PublishLinkedVariableValues", [&state](NativeCall& call) { ExchangeAll(call.machine, state, *call.self, false); }); // 8252E260
        machine.Register(u"Engine.SequenceOp.ForceActivateInput", [](NativeCall& call) { // 8252E280
            const int32_t input = call.Get<int32_t>(0);
            if (input < 0 || input >= Links(call.machine, *call.self, u"InputLinks").count)
                return;
            Input(call.machine, *call.self, input).Get<bool>(u"bHasImpulse") = true;
            Queue(call.machine, Parent(call.machine, *call.self), *call.self, false);
        });
        machine.Register(u"Engine.SequenceOp.HasLinkedOps", [](NativeCall& call) { // 8252DED8, 826D42F8: whether anything follows it, or belongs to it, or (if asked for) leads to it
            ScriptMachine& m = call.machine;
            ScriptObject& op = *call.self;
            const auto any = [&](const char16_t* list, const char16_t* linked, const char16_t* object) {
                const ScriptArray& links = Links(m, op, list);
                for (int32_t i = 0; i < links.count; i++)
                {
                    const Members link = InList(m, op, list, links, i);
                    const ScriptArray& to = link.Get<ScriptArray>(linked);
                    const ObjectVariable& element = *link.Type().by_name.at({ m.World().Names().Index(linked), 0 })->element;
                    for (int32_t k = 0; k < to.count; k++)
                        if (std::byte* at = to.data + size_t(k) * element.element_size; object ? Members(m, *element.structure, at).Get<ScriptObject*>(object) : *reinterpret_cast<ScriptObject**>(at))
                            return true;
                }
                return false;
            };
            bool found = any(u"OutputLinks", u"Links", u"LinkedOp") || any(u"VariableLinks", u"LinkedVariables", nullptr) || any(u"EventLinks", u"LinkedEvents", nullptr);
            for (int32_t i = 0; !found && call.Get(0, false) && i < Links(m, op, u"InputLinks").count; i++)
                found = Input(m, op, i).Get<ScriptObject*>(u"LinkedOp") != nullptr;
            call.Return(found);
        });
        machine.Register(u"Engine.Sequence.FindSeqObjectsByClass", [](NativeCall& call) { // 826D8840
            const ScriptObject* cls = call.Get<ScriptObject*>(0);
            std::vector<ScriptObject*> found;
            FindInside(call.machine, *call.self, [&](ScriptObject& o) { return !cls || call.machine.Program().IsA(call.machine.Use(&o)->type->id, cls->stored); }, call.Get<bool>(1), found);
            ScriptArray& list = call.Get<ScriptArray>(2);
            for (ScriptObject* o : found)
            {
                InsertInArray(*call.function.parameters[2]->element, list, list.count, 1);
                reinterpret_cast<ScriptObject**>(list.data)[list.count - 1] = o;
            }
        });
        machine.Register(u"Engine.Actor.GetALocalPlayerController", [&state](NativeCall& call) { // 825AEFC0, 826C3D38
            const ScriptArray& players = Field<ScriptArray>(call.machine, *state.engine, u"GamePlayers");
            ScriptObject* controller = nullptr;
            for (int32_t i = 0; i < players.count && !controller; i++)
                if (ScriptObject* player = At(players, i))
                    controller = Field<ScriptObject*>(call.machine, *player, u"Actor");
            call.Return(controller);
        });
        machine.Register(u"Engine.PlayerController.ClientUpdateLevelStreamingStatus", [&state](NativeCall& call) { // 82599F88, 82541790
            ScriptMachine& m = call.machine;
            const ScriptName name = call.Get<ScriptName>(0);
            if (ScriptObject* const engine = As(m, state.engine, u"Engine.GameEngine"); engine && Field<bool>(m, *engine, u"bShouldCommitPendingMapChange"))
            {
                ScriptArray& later = Field<ScriptArray>(m, *engine, u"PendingLevelStreamingStatusUpdates"); // CommitMapChange does it
                InsertInArray(ElementOf(m, *engine, u"PendingLevelStreamingStatusUpdates"), later, later.count, 1);
                const Members one = InList(m, *engine, u"PendingLevelStreamingStatusUpdates", later, later.count - 1);
                one.Get<ScriptName>(u"PackageName") = name, one.Get<bool>(u"bShouldBeLoaded") = call.Get<bool>(1), one.Get<bool>(u"bShouldBeVisible") = call.Get<bool>(2);
                return;
            }
            ScriptObject* info = WorldInfo(state);
            if (name == ScriptName{} || !info)
                return;
            const ScriptArray& parts = Field<ScriptArray>(m, *info, u"StreamingLevels");
            for (int32_t i = 0; i < parts.count; i++)
                if (ScriptObject* p = At(parts, i); p && Field<ScriptName>(m, *p, u"PackageName") == name)
                {
                    Field<bool>(m, *p, u"bShouldBeLoaded") = call.Get<bool>(1);
                    Field<bool>(m, *p, u"bShouldBeVisible") = call.Get<bool>(2);
                    Field<bool>(m, *p, u"bShouldBlockOnLoad") = call.Get<bool>(3);
                    return;
                }
        });
        machine.Register(u"Engine.SoundCue.GetCueDuration", [](NativeCall& call) { // 8259CA70, 82514B28
            const float duration = Field<float>(call.machine, *call.self, u"Duration");
            if (duration == 0.0f && Field<ScriptObject*>(call.machine, *call.self, u"FirstNode"))
                throw NotWritten("how long a sound is that has not been measured");
            call.Return(duration);
        });
        for (const auto& [path, on] : { std::pair{ u"SHGame.SHTriggerVolume.EnableTrigger", true }, std::pair{ u"SHGame.SHTriggerVolume.DisableTrigger", false } }) // 82C3D098, 82C3D130
            machine.Register(path, [&state, on](NativeCall& call) {
                SwitchTrigger(call.machine, state, *call.self, on);
            });
        for (const auto& [path, on] : { std::pair{ u"SHGame.SHDamageVolume.EnableVolume", true }, std::pair{ u"SHGame.SHDamageVolume.DisableVolume", false } }) // 82B8BA60, 82B8BA90
            machine.Register(path, [&state, on](NativeCall& call) {
                Field<bool>(call.machine, *call.self, u"m_Enabled") = on;
                SetCollision(call.machine, state, *call.self, on, Field<bool>(call.machine, *call.self, u"bBlockActors"), false);
            });
        machine.Register(u"Engine.Sequence.SetEnabled", [](NativeCall& call) { Field<bool>(call.machine, *call.self, u"bEnabled") = call.Get<bool>(0); }); // 8252E420
        machine.Register(u"Engine.SeqEvent_Touch.CheckTouchActivate", [&state](NativeCall& call) { // 826D94E0, 826D9860, 82BFEF70
            ScriptObject *const actor = call.Get<ScriptObject*>(0), *const other = call.Get<ScriptObject*>(1);
            if (!actor || !other)
                return call.Return(false); // 826D93E0 wants both of them
            call.Return(TouchBegins(call.machine, state, *call.self, *actor, *other, call.Get<bool>(2)));
        });
        machine.Register(u"Engine.SequenceEvent.CheckActivate", [&state](NativeCall& call) { // 826D91E0
            const ScriptArray& given = call.Get<ScriptArray>(3);
            const auto* from = reinterpret_cast<const int32_t*>(given.data);
            const std::vector<int32_t> outputs(from, from + given.count);
            call.Return(CheckActivate(call.machine, state, *call.self, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1), call.Get<bool>(2), outputs.empty() ? nullptr : &outputs, call.Get<bool>(4)));
        });
    }
}
