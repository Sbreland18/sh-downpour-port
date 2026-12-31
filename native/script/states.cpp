// The states of script objects: which one an object is in, how it enters and leaves them, and the events that go with it.
#include "machine.h"

#include <algorithm>

namespace Native
{
    namespace
    {
        constexpr uint32_t kOptional = 0x10;

        // Some of the object's own flags, in the lower (B) and the upper word (A) of the variable ObjectFlags.
        constexpr uint32_t kStateChanged = 0x4;      // B: an event has gone to another state
        constexpr uint32_t kInEndState = 1 << 13;    // A: 1 << 45 in all
        constexpr uint32_t kHasStates = 1 << 25;     // A: 1 << 57
        constexpr uint32_t kClassDefault = 0x200;    // B

        uint32_t& FlagWord(ScriptMachine& m, ScriptObject& object, const char16_t* word)
        {
            NameTable& names = m.World().Names();
            const auto it = object.type->by_name.find({ names.Index(u"ObjectFlags"), 0 });
            if (it != object.type->by_name.end() && it->second->structure)
                if (const auto part = it->second->structure->by_name.find({ names.Index(word), 0 }); part != it->second->structure->by_name.end())
                    return *reinterpret_cast<uint32_t*>(object.data + it->second->offset + part->second->offset);
            throw ScriptError("an object without flags");
        }

        uint64_t Key(ScriptName n) { return uint64_t(n.index) << 32 | n.number; }

        // The engine's own events in the order of its name table, from 300 on; each has a bit in a state's mask.
        constexpr const char16_t* kProbes[] = {
            u"Destroyed", u"GainedChild", u"LostChild", u"HitWall", u"Falling", u"Landed", u"Touch", u"UnTouch", u"Bump", u"BeginState", u"EndState",
            u"BaseChange", u"Attach", u"Detach", u"EncroachingOn", u"EncroachedBy", u"MayFall", u"Tick", u"SeePlayer", u"EnemyNotVisible", u"HearNoise",
            u"UpdateEyeHeight", u"SeeMonster", u"SpecialHandling", u"BotDesireability", u"NotifyBump", u"NotifyLanded", u"NotifyHitWall", u"PreBeginPlay",
            u"PostBeginPlay", u"UnusedProbe", u"All",
        };
    }

    // The event's bit, or 0 for a name that is not one of them. The original looks at the name without its number.
    uint32_t ScriptMachine::ProbeBit(ScriptName name)
    {
        if (m_probes.empty())
            for (size_t i = 0; i < std::size(kProbes); i++)
                m_probes.emplace(m_world.Names().Index(kProbes[i]), uint32_t(1) << i);
        const auto it = m_probes.find(name.index);
        return it == m_probes.end() ? 0 : it->second;
    }

    // 82344560. An object without a state gets every event.
    bool ScriptMachine::IsProbing(const ScriptObject& object, ScriptName event)
    {
        if (!object.state)
            return true;
        const uint32_t bit = ProbeBit(event);
        return bit == 0 || (object.state->probe_mask & bit) != 0;
    }

    const ScriptState& ScriptMachine::State(DefinitionId id)
    {
        if (const auto it = m_states.find(id); it != m_states.end())
            return *it->second;
        const Definition& d = m_program.Get(id);
        auto s = std::make_unique<ScriptState>();
        s->id = id;
        s->is_class = std::holds_alternative<ClassDefinition>(d.what);
        s->definition = s->is_class ? &std::get<ClassDefinition>(d.what).state : std::get_if<StateDefinition>(&d.what);
        if (!s->definition)
            throw ScriptError("not a state");
        const Package& package = m_program.PackageAt(id.package);
        s->name = m_world.Name(id.package, package.Exports()[size_t(id.object) - 1].name);
        for (const auto& [n, reference] : s->definition->functions)
            s->functions.emplace(Key(m_world.Name(id.package, n)), m_program.Resolve(id.package, reference));
        if (const DefinitionId parent = m_program.Resolve(id.package, d.parent))
            s->parent = &State(parent);
        s->body.id = id;
        s->body.name = s->name;
        return *(m_states[id] = std::move(s));
    }

    // Its code, looked up when the object first goes there.
    void ScriptMachine::Prepare(const ScriptState& state)
    {
        const ScriptFunction& f = state.body;
        if (f.ready)
            return;
        std::string error;
        const auto code = ReadScriptCode(m_program.PackageAt(f.id.package), m_program.PackageAt(f.id.package).Exports()[size_t(f.id.object) - 1], error);
        if (!code)
            throw ScriptError(error);
        std::map<uint32_t, uint32_t> statements;
        for (size_t i = 0; i < code->instructions.size(); i++)
            statements.emplace(code->instructions[i].address, uint32_t(i));
        statements.emplace(code->memory_size, uint32_t(code->instructions.size()));
        for (const Instruction& i : code->instructions)
        {
            for (const auto& [name, at] : i.labels)
                if (const ScriptName label = m_world.Name(f.id.package, name); label != ScriptName{})
                {
                    const auto it = statements.find(at);
                    if (it == statements.end())
                        throw ScriptError("a label inside a statement");
                    state.labels.emplace(label, it->second);
                }
            f.code.push_back(Bind(f.id.package, i, statements, true));
        }
        f.ready = true;
    }

    // In the order in which the original meets them: a class's own from the last declared on, then its parents'.
    const std::vector<const ScriptState*>& ScriptMachine::StatesOf(DefinitionId cls)
    {
        const auto [it, added] = m_class_states.try_emplace(cls);
        if (added)
        {
            std::vector<const ScriptState*> states;
            for (DefinitionId c = cls; c; c = m_program.Resolve(c.package, m_program.Get(c).parent))
                for (DefinitionId d = m_program.Resolve(c.package, m_program.Get(c).first_child); d; d = m_program.Resolve(d.package, m_program.Get(d).next))
                    if (std::holds_alternative<StateDefinition>(m_program.Get(d).what))
                        states.push_back(&State(d));
            it->second = std::move(states);
        }
        return it->second;
    }

    // 8236CF20
    const ScriptState* ScriptMachine::FindState(const ScriptObject& object, ScriptName name)
    {
        for (const ScriptState* s : StatesOf(object.type->id))
            if (s->name == name)
                return s;
        return nullptr;
    }

    // 8233EA18
    ScriptName ScriptMachine::StateName(const ScriptObject& object)
    {
        return object.state && object.state->state ? object.state->state->name : ScriptName{};
    }

    // 8236C428, 82377850
    void ScriptMachine::StartStates(ScriptObject& object)
    {
        uint32_t &low = FlagWord(*this, object, u"B"), &high = FlagWord(*this, object, u"A");
        if (low & kClassDefault)
            return;
        high |= kHasStates;
        object.state = std::make_unique<StateFrame>();
        object.state->state = object.state->code = &State(object.type->id);
        object.state->probe_mask = ~0u; // until it goes to a state
    }

    void ScriptMachine::TakeStoredState(ScriptObject& object)
    {
        StateFrame& f = *object.state;
        const uint32_t package = object.stored.package;
        const auto find = [&](ObjectReference r) -> const ScriptState* {
            const DefinitionId id = m_program.Resolve(package, r);
            if (r != 0 && !id)
                throw ScriptError("a stored state that no package has");
            return id ? &State(id) : nullptr;
        };
        const auto statement = [&](const ScriptState* s, uint32_t offset) {
            if (!s || offset == ~0u)
                return StateFrame::kNoCode;
            Prepare(*s);
            for (size_t i = 0; i < s->body.code.size(); i++)
                if (s->body.code[i].address == offset)
                    return i;
            throw ScriptError("a stored state inside a statement");
        };
        f.is_stored = false;
        f.state = find(f.stored.state);
        f.code = find(f.stored.code);
        f.next = statement(f.code, f.stored.offset);
        for (const StateFrame::Stored& s : f.stored_stack)
        {
            const ScriptState *state = find(s.state), *code = find(s.code);
            f.stack.push_back({ state, code, statement(code, s.offset) });
        }
        f.stored_stack.clear();
    }

    // 823298D0: the common part of every change of state.
    void ScriptMachine::Enter(ScriptObject& object, const ScriptState& state)
    {
        StateFrame& f = *object.state;
        f.latent_action = 0;
        f.state = f.code = &state;
        f.next = StateFrame::kNoCode;
        f.probe_mask = State(object.type->id).definition->probe_mask | state.definition->probe_mask;
        f.continued = false;
    }

    // 823295B8
    ScriptMachine::StateChange ScriptMachine::GotoState(ScriptObject& object, ScriptName name, bool force_events, bool keep_stack)
    {
        if (!object.state)
            return StateChange::NotFound;
        StateFrame& f = *object.state;
        if (!f.state)
            throw ScriptError("an object without a state");
        const ScriptState& cls = State(object.type->id);
        uint32_t &low = FlagWord(*this, object, u"B"), &high = FlagWord(*this, object, u"A");
        const ScriptName old = f.state == &cls ? ScriptName{} : f.state->name;

        const ScriptState* to = nullptr;
        if (name == ScriptName{ m_world.Names().Index(u"Auto"), 0 })
        {
            if (!(cls.definition->flags & ScriptState::kAuto))
                for (const ScriptState* s : StatesOf(object.type->id))
                    if (s->definition->flags & ScriptState::kAuto)
                    {
                        to = s;
                        break;
                    }
        }
        else
            to = FindState(object, name);
        name = to ? to->name : ScriptName{};
        if (!to)
            to = &cls;

        if (!keep_stack)
        {
            if (!f.stack.empty())
                PopState(object, true);
            f.stack.clear();
        }

        if (force_events || (old != ScriptName{} && name != old))
            if ((f.probe_mask & ProbeBit({ m_world.Names().Index(u"EndState"), 0 })) != 0 && !(high & kInEndState))
            {
                low &= ~kStateChanged;
                high |= kInEndState;
                Event(object, u"EndState", name);
                high &= ~kInEndState;
                if (low & kStateChanged)
                    return StateChange::Preempted;
            }

        Enter(object, *to);
        const uint32_t begin = ProbeBit({ m_world.Names().Index(u"BeginState"), 0 });
        if (force_events || (name != ScriptName{} && name != old && (f.probe_mask & begin) != 0))
        {
            low &= ~kStateChanged;
            Event(object, u"BeginState", old);
            if (low & kStateChanged)
                return StateChange::Preempted;
        }
        if (name == ScriptName{})
            return StateChange::NotFound;
        low |= kStateChanged;
        return StateChange::Done;
    }

    // 82329B40
    bool ScriptMachine::GotoLabel(ScriptObject& object, ScriptName label)
    {
        if (!object.state)
            return false;
        StateFrame& f = *object.state;
        f.latent_action = 0;
        if (label != ScriptName{})
            for (const ScriptState* s = f.state; s; s = s->parent)
            {
                if (s->definition->label_table == 0xFFFF)
                    continue;
                Prepare(*s);
                if (const auto it = s->labels.find(label); it != s->labels.end())
                {
                    f.code = s;
                    f.next = it->second;
                    return true;
                }
            }
        f.next = StateFrame::kNoCode;
        return false;
    }

    // 8233D598
    void ScriptMachine::PushState(ScriptObject& object, ScriptName name, ScriptName label)
    {
        if (!object.state)
            return;
        StateFrame& f = *object.state;
        const ScriptState* to = FindState(object, name);
        if (!to || to == f.state || std::any_of(f.stack.begin(), f.stack.end(), [&](const auto& w) { return w.state == to; }))
            return;
        Event(object, u"PausedState");
        f.stack.push_back({ f.state, f.code, f.next });
        Enter(object, *to);
        Event(object, u"PushedState");
        GotoLabel(object, label != ScriptName{} ? label : ScriptName{ m_world.Names().Index(u"Begin"), 0 });
    }

    // 8233D858
    void ScriptMachine::PopState(ScriptObject& object, bool all)
    {
        if (!object.state || !object.state->state)
            return;
        StateFrame& f = *object.state;
        for (int popped = 0; !f.stack.empty() && (all || popped == 0);)
        {
            Event(object, u"PoppedState");
            if (f.stack.empty())
                continue;
            const StateFrame::Waiting last = f.stack.back();
            f.stack.pop_back();
            popped++;
            Enter(object, *last.state);
            f.code = last.code;
            f.next = last.next;
            f.continued = true;
            Event(object, u"ContinuedState");
        }
    }

    // The loop of 826C4F60. A statement may take the object elsewhere: to another state, a label, or a state on top of this one.
    void ScriptMachine::RunStateCode(ScriptObject& object, const std::function<bool()>& gone)
    {
        constexpr size_t kInside = StateFrame::kNoCode - 1; // the code goes on, from within a statement
        Use(&object);
        if (!object.state)
            return;
        if (m_depth == 0) // an earlier call may have ended with an exception
            m_left_out = m_no_growth = false;
        StateFrame& f = *object.state;
        const ScriptState* code = f.code;
        size_t next = f.next, under = f.stack.size();
        const auto again = [&] { code = f.code, next = f.next, under = f.stack.size(); };
        for (int elsewhere = 0; !gone() && next != StateFrame::kNoCode && f.latent_action == 0;)
        {
            Prepare(*code);
            if (next >= code->body.code.size())
                throw ScriptError("a state's code without an end");
            f.continued = false;
            f.next = kInside;
            if (code->body.code[next].op == Op::Stop) // 8232C6D0
                next = StateFrame::kNoCode;
            else
            {
                Frame frame;
                frame.self = &object;
                frame.function = &code->body;
                frame.next = next;
                Step(frame);
                next = frame.next;
            }
            if (f.stack.size() > under)
                f.stack[under].next = next;
            if (f.code != code)
            {
                if (++elsewhere > 4) // the rest is for the next tick
                    return;
                again();
            }
            else if (f.next != kInside)
                again();
            else
                f.next = next;
        }
    }

    // 823299F8. The class and its parents count as states here.
    bool ScriptMachine::IsInState(const ScriptObject& object, ScriptName name, bool in_stack)
    {
        if (!object.state)
            return false;
        for (const ScriptState* s = object.state->state; s; s = s->parent)
            if (s->name == name)
                return true;
        return in_stack && std::any_of(object.state->stack.begin(), object.state->stack.end(), [&](const auto& w) { return w.state->name == name; });
    }

    void ScriptMachine::SetProbe(ScriptObject& object, ScriptName event, bool on)
    {
        const uint32_t bit = ProbeBit(event);
        if (!bit || !object.state)
            return Warn("not an event to enable or disable: " + std::string(on ? "Enable" : "Disable"));
        const uint32_t wanted = State(object.type->id).definition->probe_mask | (object.state->state ? object.state->state->definition->probe_mask : 0);
        if (!on)
            object.state->probe_mask &= ~bit;
        else
            object.state->probe_mask |= wanted & bit;
    }

    // 8236CDD8 and 823401C8
    void ScriptMachine::Event(ScriptObject& object, std::u16string_view name, ScriptName parameter)
    {
        ScriptNode node;
        node.op = Op::NameConstant;
        node.name = parameter;
        CallEvent(object, name, &node);
    }

    void ScriptMachine::Event(ScriptObject& object, std::u16string_view name, ScriptObject* parameter)
    {
        ScriptNode node;
        node.op = Op::ObjectConstant;
        node.object = parameter;
        CallEvent(object, name, &node);
    }

    void ScriptMachine::Event(ScriptObject& object, std::u16string_view name, float parameter)
    {
        ScriptNode node;
        node.op = Op::FloatConstant;
        node.vector[0] = parameter;
        CallEvent(object, name, &node);
    }

    bool ScriptMachine::Ask(ScriptObject& object, std::u16string_view name)
    {
        bool answer = false;
        CallEvent(object, name, nullptr, &answer);
        return answer;
    }

    bool ScriptMachine::Ask(ScriptObject& object, std::u16string_view name, ScriptObject* parameter)
    {
        ScriptNode node;
        node.op = Op::ObjectConstant;
        node.object = parameter;
        bool answer = false;
        CallEvent(object, name, &node, &answer);
        return answer;
    }

    bool ScriptMachine::Ask(ScriptObject& object, std::u16string_view name, float parameter)
    {
        ScriptNode node;
        node.op = Op::FloatConstant;
        node.vector[0] = parameter;
        bool answer = false;
        CallEvent(object, name, &node, &answer);
        return answer;
    }

    void ScriptMachine::Event(ScriptObject& object, const ScriptFunction& f, const std::function<void(std::byte*)>& fill, const std::function<void(const std::byte*)>& read, std::byte* result)
    {
        Use(&object);
        if (!Wants(object, f, m_world.Name(f.id.package, m_program.PackageAt(f.id.package).Exports()[size_t(f.id.object) - 1].name)))
            return;
        if (f.result && !result)
            throw NotWritten("an event with a result");
        std::vector<std::byte> block(f.type->size + f.type->alignment);
        void* at = block.data();
        size_t space = block.size();
        std::byte* values = static_cast<std::byte*>(std::align(f.type->alignment, f.type->size, at, space));
        ConstructValues(*f.type, values);
        struct End
        {
            const ObjectType& type;
            std::byte* values;
            ~End() { DestroyValues(type, values); }
        } end{ *f.type, values };
        if (fill)
            fill(values);
        Call(object, f, values, result);
        if (read)
            read(values);
    }

    // 823401C8
    bool ScriptMachine::Wants(const ScriptObject& object, const ScriptFunction& f, ScriptName event)
    {
        if (!(f.definition->flags & (ScriptFunction::kNative | ScriptFunction::kDefined)) || !IsProbing(object, event) || object.pending_kill)
            return false;
        // 823A6148: an actor that is about to go gets no events either.
        const auto it = object.type->by_name.find({ m_world.Names().Index(u"bDeleteMe"), 0 });
        return it == object.type->by_name.end() || it->second->type != VariableType::Bool || !*reinterpret_cast<const bool*>(object.data + it->second->offset);
    }

    void ScriptMachine::CallEvent(ScriptObject& object, std::u16string_view name, const ScriptNode* parameter, bool* answer)
    {
        Use(&object);
        const ScriptName event{ m_world.Names().Index(std::u16string(name)), 0 };
        const ScriptFunction* f = FindFunction(object, event);
        if (!f)
            throw ScriptError("no event " + std::string(name.begin(), name.end()));
        if (!Wants(object, *f, event))
            return;
        if (f->IsNative())
            throw NotWritten("an event that is the engine's own: " + std::string(name.begin(), name.end()));
        if (f->parameters.size() != (parameter ? 1u : 0u) || (f->result != nullptr) != (answer != nullptr) || (answer && f->result->type != VariableType::Bool))
            throw ScriptError("an event with other parameters");
        std::vector<ScriptNode> arguments(parameter ? 2 : 1);
        if (parameter)
        {
            const VariableType wanted = f->parameters[0]->type == VariableType::Component ? VariableType::Object : f->parameters[0]->type;
            if (wanted != (parameter->op == Op::NameConstant ? VariableType::Name : parameter->op == Op::FloatConstant ? VariableType::Float : VariableType::Object) || (f->parameters[0]->flags & kOptional) != 0)
                throw ScriptError("an event with other parameters");
            arguments[0] = *parameter;
        }
        arguments.back().op = Op::EndOfParameters;
        Frame frame;
        frame.self = &object;
        frame.function = f;
        Invoke(*f, arguments, frame, &object, reinterpret_cast<std::byte*>(answer));
    }
}
