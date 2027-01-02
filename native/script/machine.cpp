#include "machine.h"

#include "byte_reader.h"
#include "vector_math.h"
#include "text.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

namespace Native
{
    namespace
    {
        // Flags of variables: 8233FAD0 and 8233FFE0 test them with rlwinm on the word at +76.
        constexpr uint64_t kOptional = 0x10, kReplicated = 0x20, kParameter = 0x80, kOut = 0x100, kResult = 0x400;
        constexpr uint32_t kInterfaceClass = 0x4000; // of a class
        constexpr uint64_t kInstanced = 0x80000;     // of a variable: each object has its own copy of what it refers to
        constexpr uint64_t kResetWithTemplate = 0x2000, kNotCopied = 0x200000;
        constexpr uint64_t kNative = 0x1000, kCopied = 0x400000;
        constexpr uint32_t kAnd = 0x82, kOr = 0x84;  // the two operators whose right side may not run
        constexpr int kDeepestCall = 250;
        constexpr int32_t kLongestList = 1 << 24; // the console's memory ends long before

        template <typename T> T& As(std::byte* value) { return *std::launder(reinterpret_cast<T*>(value)); }

        uint64_t Key(ScriptName n) { return uint64_t(n.index) << 32 | n.number; }

        std::string Plain(const std::u16string& text)
        {
            std::string s;
            for (const char16_t c : text)
                s += c < 0x80 ? char(c) : '?';
            return s;
        }

        void ZeroValue(const ObjectVariable& v, std::byte* value)
        {
            DestroyValue(v, value);
            ConstructValue(v, value);
        }

        ObjectVariable Simple(VariableType type, uint32_t size)
        {
            ObjectVariable v;
            v.type = type;
            v.element_size = size;
            v.alignment = size;
            return v;
        }
        const ObjectVariable kByte = Simple(VariableType::Byte, 1), kInt = Simple(VariableType::Int, 4), kBool = Simple(VariableType::Bool, 1),
                             kFloat = Simple(VariableType::Float, 4), kName = [] {
                                 ObjectVariable v = Simple(VariableType::Name, sizeof(ScriptName));
                                 v.alignment = alignof(ScriptName);
                                 return v;
                             }();

        // The kind of value that a place holds, for when there is no object that has it.
        const ObjectVariable& TypeOf(const ScriptNode& node)
        {
            switch (node.op)
            {
            case Op::Context: case Op::ClassContext: case Op::ArrayElement: return TypeOf(node.operands[1]);
            case Op::DynamicArrayElement: return *TypeOf(node.operands[1]).element;
            case Op::InterfaceContext: case Op::BoolVariable: return TypeOf(node.operands[0]);
            case Op::DynamicArrayLength: return kInt;
            default:
                if (!node.variable)
                    throw NotWritten("an assignment to instruction " + std::to_string(unsigned(node.op)));
                return *node.variable;
            }
        }

        void SetDefaults(ObjectWorld& world, const ObjectVariable& v, std::byte* value)
        {
            if (v.type == VariableType::Structure)
                if (const std::byte* from = world.Defaults(*v.structure))
                    CopyValue(v, value, from);
        }
    }

    // Memory for one value, or for a function's variables.
    class ScriptMachine::Temporary
    {
    public:
        explicit Temporary(const ObjectVariable& v) : m_variable(&v), m_alignment(v.alignment)
        {
            Get(size_t(v.element_size) * v.count);
            for (uint32_t i = 0; i < v.count; i++)
                ConstructValue(v, data + size_t(i) * v.element_size);
        }
        explicit Temporary(const ObjectType& t) : m_type(&t), m_alignment(t.alignment)
        {
            Get(t.size);
            ConstructValues(t, data);
        }
        ~Temporary()
        {
            if (m_type)
                DestroyValues(*m_type, data);
            else
                for (uint32_t i = 0; i < m_variable->count; i++)
                    DestroyValue(*m_variable, data + size_t(i) * m_variable->element_size);
            if (data != m_small)
                ::operator delete(data, std::align_val_t(m_alignment));
        }
        Temporary(const Temporary&) = delete;
        Temporary& operator=(const Temporary&) = delete;

        std::byte* data = nullptr;

    private:
        void Get(size_t size)
        {
            data = size <= sizeof(m_small) && m_alignment <= 16 ? m_small : static_cast<std::byte*>(::operator new(size, std::align_val_t(m_alignment)));
        }

        const ObjectVariable* m_variable = nullptr;
        const ObjectType* m_type = nullptr;
        size_t m_alignment;
        alignas(16) std::byte m_small[128];
    };

    void NativeCall::Mismatch(size_t i) const
    {
        throw ScriptError(Plain(machine.Program().Path(function.id)) + ": parameter " + std::to_string(int64_t(i)) + " is not what its code expects");
    }

    std::u16string WideText(const std::string& text) { return std::u16string(text.begin(), text.end()); }

    int32_t ParseInt(const std::u16string& text)
    {
        const long long v = std::strtoll(Plain(text).c_str(), nullptr, 10);
        return int32_t(std::clamp<long long>(v, INT32_MIN, INT32_MAX));
    }

    float ParseFloat(const std::u16string& text)
    {
        // The original's C library knows neither "inf" nor "nan" nor "0x"; digits, a dot and an exponent only.
        std::string s = Plain(text);
        size_t i = s.find_first_not_of(" \t\r\n\f\v");
        if (i == std::string::npos)
            return 0;
        const size_t start = i;
        i += s[i] == '+' || s[i] == '-';
        i = std::min(s.find_first_not_of("0123456789", i), s.size());
        if (i < s.size() && s[i] == '.')
            i = std::min(s.find_first_not_of("0123456789", i + 1), s.size());
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E' || s[i] == 'd' || s[i] == 'D'))
        {
            s[i] = 'e';
            size_t e = i + 1;
            e += e < s.size() && (s[e] == '+' || s[e] == '-');
            const size_t end = std::min(s.find_first_not_of("0123456789", e), s.size());
            if (end > e)
                i = end;
        }
        return float(std::strtod(s.substr(start, i - start).c_str(), nullptr));
    }

    int CompareText(const std::u16string& a, const std::u16string& b)
    {
        const std::u16string x = Folded(a), y = Folded(b);
        const size_t n = std::min(x.size(), y.size());
        for (size_t i = 0; i < n; i++)
            if (x[i] != y[i])
                return int(x[i]) - int(y[i]);
        return x.size() == y.size() ? 0 : x.size() > n ? int(x[n]) : -int(y[n]);
    }

    ScriptMachine::ScriptMachine(ScriptProgram& program, ObjectWorld& world) : m_program(program), m_world(world) {}

    DefinitionId ScriptMachine::Numbered(uint32_t number)
    {
        if (m_numbered_from != m_program.PackageCount()) // more packages have come
        {
            m_numbered_from = m_program.PackageCount();
            for (const auto& [id, d] : m_program.All())
                if (const auto* f = std::get_if<FunctionDefinition>(&d.what); f && f->native_number != 0)
                    m_numbered.emplace(f->native_number, id);
        }
        const auto it = m_numbered.find(number);
        return it == m_numbered.end() ? DefinitionId{} : it->second;
    }

    void ScriptMachine::Register(std::u16string_view path, std::function<void(NativeCall&)> native)
    {
        auto& known = m_natives[Folded(std::u16string(path))];
        known = std::move(native);
        for (const auto& [id, function] : m_functions) // one that was called already gets the new one too
            if (function && function->IsNative() && Folded(m_program.Path(id)) == Folded(std::u16string(path)))
                function->native = known;
    }

    void ScriptMachine::Warn(std::string text) { m_warnings.push_back(std::move(text)); }

    const ScriptFunction& ScriptMachine::Function(DefinitionId id)
    {
        auto& known = m_functions[id];
        if (known)
            return *known;
        const auto* d = std::get_if<FunctionDefinition>(&m_program.Get(id).what);
        if (!d)
            throw ScriptError("not a function");
        auto f = std::make_unique<ScriptFunction>();
        f->id = id;
        f->definition = d;
        f->name = m_world.Name(id.package, m_program.PackageAt(id.package).Exports()[size_t(id.object) - 1].name);
        f->type = &m_world.Type(id);
        for (const ObjectVariable& v : f->type->variables)
            if (v.flags & kResult)
                f->result = &v;
            else if (v.flags & kParameter)
                f->parameters.push_back(&v);
        if (f->parameters.size() > 64)
            throw ScriptError("a function with too many parameters");
        if (f->IsNative())
            if (const auto it = m_natives.find(Folded(m_program.Path(id))); it != m_natives.end())
                f->native = it->second;
        return *(known = std::move(f));
    }

    // 8236CD00: the state's functions first, then the class's and its parents'.
    const ScriptFunction* ScriptMachine::FindFunction(const ScriptObject& object, ScriptName name, bool state)
    {
        const uint64_t key = Key(name);
        if (object.state && state)
            for (const ScriptState* s = object.state->state; s; s = s->parent)
                if (const auto it = s->functions.find(key); it != s->functions.end())
                    return &Function(it->second);
        if (object.type)
            for (const ScriptState* s = &State(object.type->id); s; s = s->parent)
                if (const auto it = s->functions.find(key); it != s->functions.end())
                    return &Function(it->second);
        return nullptr;
    }

    const ObjectVariable* ScriptMachine::Variable(uint32_t package, ObjectReference reference)
    {
        const DefinitionId id = m_program.Resolve(package, reference);
        if (!id)
            return nullptr;
        const DefinitionId owner = m_program.Resolve(id.package, m_program.PackageAt(id.package).Exports()[size_t(id.object) - 1].outer);
        if (!owner)
            throw ScriptError("a variable without an owner");
        const ObjectType& type = m_world.Type(owner);
        for (const ObjectVariable& v : type.variables)
            if (v.id == id)
                return &v;
        for (const ObjectVariable& v : type.variables) // a list's element
            if (v.element && v.element->id == id)
                return v.element.get();
        throw ScriptError("a variable that its owner does not have");
    }

    ScriptNode ScriptMachine::Bind(uint32_t package, const Instruction& i, const std::map<uint32_t, uint32_t>& statements, bool top)
    {
        ScriptNode n;
        n.op = i.op;
        n.address = i.address;
        n.number = i.number;
        n.text.assign(i.text.begin(), i.text.end());
        for (char16_t& c : n.text)
            c &= 0xFF;
        std::copy(std::begin(i.vector), std::end(i.vector), n.vector.begin());
        std::copy(std::begin(i.rotation), std::end(i.rotation), n.rotation.begin());
        for (const Instruction& operand : i.operands)
            n.operands.push_back(Bind(package, operand, statements, false));

        const auto variable = [&](ObjectReference r) { return r != 0 ? Variable(package, r) : nullptr; };
        switch (i.op)
        {
        case Op::LocalVariable: case Op::InstanceVariable: case Op::DefaultVariable: case Op::LocalOutVariable: case Op::NativeParameter:
        case Op::ReturnNothing: case Op::DiscardReturnValue: case Op::DelegateProperty: case Op::DelegateCall: case Op::Switch:
            n.variable = variable(i.object);
            if (!n.variable && i.op == Op::InstanceVariable && i.object != 0)
                if (const auto it = engine_variables.find(m_world.Refer(package, i.object)->path); it != engine_variables.end())
                    n.of_engine = &it->second, n.variable = &it->second.variable;
            n.missing = !n.variable && i.op != Op::ReturnNothing && i.op != Op::DiscardReturnValue && i.op != Op::DelegateProperty && i.op != Op::Switch;
            break;
        case Op::StructMember:
            n.variable = variable(i.object);
            n.missing = !n.variable;
            n.structure = &m_world.Type(m_program.Resolve(package, i.second_object));
            break;
        case Op::StructEqual: case Op::StructNotEqual:
            n.structure = &m_world.Type(m_program.Resolve(package, i.object));
            break;
        case Op::Context: case Op::ClassContext:
            if (const DefinitionId id = m_program.Resolve(package, i.object); id && std::holds_alternative<VariableDefinition>(m_program.Get(id).what))
                n.variable = Variable(package, i.object);
            else if (id && std::holds_alternative<EnumDefinition>(m_program.Get(id).what))
                n.number = 1; // 823443D0: an enum's name stands for a Byte
            else if (id)
                throw NotWritten("a context whose value is a " + Plain(m_program.Kind(id)));
            break;
        case Op::ObjectConstant: case Op::MetaCast: case Op::DynamicCast: case Op::InterfaceCast:
            n.object = m_world.Refer(package, i.object);
            break;
        case Op::FinalFunction:
        {
            const DefinitionId id = m_program.Resolve(package, i.object);
            if (!id)
                throw ScriptError("a function that no package declares");
            n.function = &Function(id);
            break;
        }
        case Op::NativeCall:
        {
            const DefinitionId id = Numbered(i.number);
            if (!id)
                throw ScriptError("no function has the number " + std::to_string(i.number));
            n.function = &Function(id);
            break;
        }
        default:
            break;
        }
        switch (i.op)
        {
        case Op::NameConstant: case Op::InstanceDelegate: case Op::VirtualFunction: case Op::GlobalFunction: case Op::DelegateCall: case Op::DelegateProperty:
            n.name = m_world.Name(package, i.name);
            break;
        case Op::Jump: case Op::JumpIfNot: case Op::Case: case Op::Iterator: case Op::DynamicArrayIterator:
            if (i.target)
            {
                const auto it = statements.find(*i.target);
                if (it == statements.end() || !top)
                    throw ScriptError("a jump into the middle of a statement");
                n.target = it->second;
                n.has_target = true;
            }
            break;
        default:
            break;
        }
        return n;
    }

    void ScriptMachine::Prepare(const ScriptFunction& f)
    {
        if (f.ready)
            return;
        std::string error;
        const Package& package = m_program.PackageAt(f.id.package);
        const auto code = ReadScriptCode(package, package.Exports()[size_t(f.id.object) - 1], error);
        if (!code)
            throw ScriptError(error);
        std::map<uint32_t, uint32_t> statements;
        for (size_t i = 0; i < code->instructions.size(); i++)
            statements.emplace(code->instructions[i].address, uint32_t(i));
        statements.emplace(code->memory_size, uint32_t(code->instructions.size()));
        std::vector<ScriptNode> nodes;
        for (const Instruction& i : code->instructions)
            nodes.push_back(Bind(f.id.package, i, statements, true));
        f.code = std::move(nodes);
        f.ready = true;
    }

    ScriptObject* ScriptMachine::Use(ScriptObject* object)
    {
        if (object && !object->loaded)
            m_world.Load(*object);
        if (object && object->state && object->state->is_stored)
            TakeStoredState(*object);
        if (object && reached)
            reached->push_back(object);
        return object;
    }

    // The original marks an object whose replicated variable changes (function 192, 8249DA70: an actor's bNetDirty).
    void ScriptMachine::Touch()
    {
        if (!m_owner || !m_variable || !(m_variable->flags & kReplicated) || !m_owner->type)
            return;
        const auto it = m_owner->type->by_name.find({ m_world.Names().Index(u"bNetDirty"), 0 });
        if (it != m_owner->type->by_name.end() && it->second->type == VariableType::Bool)
            As<bool>(m_owner->data + it->second->offset) = true;
    }

    ScriptObject* ScriptMachine::EvaluateObject(const ScriptNode& node, Frame& frame, ScriptObject* self)
    {
        ScriptObject* object = nullptr;
        Evaluate(node, frame, self, reinterpret_cast<std::byte*>(&object));
        return object;
    }

    // 8231F718
    ScriptObject* ScriptMachine::DefaultObject(ScriptObject* cls)
    {
        const auto* c = cls->stored ? std::get_if<ClassDefinition>(&m_program.Get(cls->stored).what) : nullptr;
        if (!c || c->default_object == 0)
            throw NotWritten("the default object of " + Plain(cls->path));
        return Use(m_world.Refer(cls->stored.package, c->default_object));
    }

    ScriptMachine::Place ScriptMachine::Locate(const ScriptNode& node, Frame& frame, ScriptObject* self)
    {
        if (node.missing)
            throw ScriptError("a variable that no package declares");
        Place place;
        ran[size_t(node.op)]++;
        switch (node.op)
        {
        case Op::LocalVariable: // 82329CA8
            m_variable = node.variable;
            m_owner = nullptr;
            return { frame.locals + node.variable->offset };
        case Op::LocalOutVariable: // 82329ED8
        {
            const auto& p = frame.function->parameters;
            const size_t i = size_t(std::find(p.begin(), p.end(), node.variable) - p.begin());
            if (i >= frame.places.size())
                throw ScriptError("a parameter of another function");
            m_variable = node.variable;
            m_owner = nullptr;
            return { frame.places[i] };
        }
        case Op::InstanceVariable: // 82329D48
        case Op::DefaultVariable:  // 82329DE8
        {
            if (node.of_engine)
            {
                std::byte* const at = node.of_engine->at(*self);
                if (!at)
                    throw ScriptError("a variable that the object does not have");
                m_variable = node.variable;
                m_owner = nullptr;
                return { at };
            }
            ScriptObject* object = self;
            if (node.op == Op::DefaultVariable)
            {
                // The object's own template, as far as it has the variable. A default object stands for itself.
                if (self->stored && m_program.PackageAt(self->stored.package).Exports()[size_t(self->stored.object) - 1].object_flags & 0x200)
                    object = self;
                else if (const ScriptObject* t = self->object_template; t && t->type && node.variable->offset < t->type->size)
                    object = const_cast<ScriptObject*>(t);
                else
                    object = DefaultObject(m_world.Refer(self->type->id.package, self->type->id.object));
            }
            if (!object->data && node.op == Op::InstanceVariable && m_world.Names().Text(node.variable->name) == u"Name") // a class or something else that a program is made of
            {
                ScriptName& name = m_names_of_definitions[object];
                name = m_world.Names().Split(object->path.substr(object->path.rfind(u'.') + 1));
                m_variable = node.variable, m_owner = nullptr;
                return { reinterpret_cast<std::byte*>(&name) };
            }
            if (!object->data || uint64_t(node.variable->offset) + uint64_t(node.variable->element_size) * node.variable->count > object->type->size)
                throw ScriptError("a variable that the object does not have");
            m_variable = node.variable;
            m_owner = node.op == Op::DefaultVariable ? nullptr : self;
            return { object->data + node.variable->offset };
        }
        case Op::BoolVariable: // 8232BD70
            place = Locate(node.operands[0], frame, self);
            m_owner = self;
            return place;
        case Op::InterfaceContext: // 8232A068
            return Locate(node.operands[0], frame, self);
        case Op::StructMember:
            EvaluateMember(node, frame, self, nullptr, &place);
            return place;
        case Op::Context: case Op::ClassContext:
            EvaluateContext(node, frame, self, nullptr, &place);
            return place;
        case Op::DynamicArrayElement: // 8232A430
        {
            int32_t index = 0;
            Evaluate(node.operands[0], frame, frame.self, reinterpret_cast<std::byte*>(&index));
            m_variable = nullptr;
            place = Locate(node.operands[1], frame, self);
            m_owner = self;
            if (!m_variable || !place.address)
                return {};
            const ObjectVariable& element = *m_variable->element;
            ScriptArray& array = As<ScriptArray>(place.address);
            if (index >= array.count && !m_no_growth)
            {
                if (index > kLongestList)
                    throw ScriptError("a list of an impossible length");
                const int32_t from = array.count;
                InsertInArray(element, array, from, index - from + 1);
                for (int32_t i = from; i <= index; i++)
                    SetDefaults(m_world, element, array.data + size_t(i) * element.element_size);
            }
            if (index < 0 || index >= array.count)
            {
                Warn("Accessed array out of bounds");
                return {};
            }
            return { array.data + size_t(index) * element.element_size };
        }
        case Op::ArrayElement: // 8232A270
        {
            int32_t index = 0;
            Evaluate(node.operands[0], frame, frame.self, reinterpret_cast<std::byte*>(&index));
            m_variable = nullptr;
            place = Locate(node.operands[1], frame, self);
            m_owner = self;
            if (!m_variable || !place.address)
                return {};
            const int32_t count = int32_t(m_variable->count);
            if (index < 0 || index >= count)
            {
                Warn("Accessed array out of bounds");
                index = index < 0 ? 0 : count - 1;
            }
            return { place.address + size_t(index) * m_variable->element_size };
        }
        case Op::DynamicArrayLength: // 8232A708
            m_variable = nullptr;
            place = Locate(node.operands[0], frame, self);
            m_owner = self;
            place.is_length = place.address != nullptr;
            return place;
        case Op::EmptyParameter: // 8232C3E0
            m_owner = nullptr;
            m_variable = nullptr;
            m_left_out = true;
            return {};
        case Op::VirtualFunction: case Op::FinalFunction: case Op::GlobalFunction: case Op::NativeCall:
            Evaluate(node, frame, self, nullptr);
            return {};
        default:
            throw NotWritten("instruction " + std::to_string(unsigned(node.op)) + " as a place");
        }
    }

    void ScriptMachine::ZeroResult(const ScriptNode& context, std::byte* result)
    {
        if (!result)
            return;
        if (context.variable) // 823443B8: all of the variable
        {
            for (uint32_t i = 0; i < context.variable->count; i++)
                ZeroValue(*context.variable, result + size_t(i) * context.variable->element_size);
            return;
        }
        switch (context.number) // 823443F8: a kind of value instead
        {
        case 0: break;
        case 1: As<uint8_t>(result) = 0; break;
        case 2: As<int32_t>(result) = 0; break;
        case 3: As<bool>(result) = false; break;
        case 4: As<float>(result) = 0; break;
        case 6: As<ScriptName>(result) = {}; break;
        default: throw NotWritten("a missing object where the value is of kind " + std::to_string(context.number));
        }
    }

    // 8232CF40 and 8232A0D8. With a missing object the rest is passed over and the value is zero.
    void ScriptMachine::EvaluateContext(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result, Place* place)
    {
        m_variable = nullptr;
        ScriptObject* object = Use(EvaluateObject(node.operands[0], frame, self));
        if (object && node.op == Op::ClassContext)
            object = DefaultObject(object);
        if (object)
        {
            if (place)
                *place = Locate(node.operands[1], frame, object);
            else
                Evaluate(node.operands[1], frame, object, result);
            return;
        }
        Warn("Accessed None");
        m_variable = nullptr;
        m_owner = nullptr;
        ZeroResult(node, result);
    }

    // 8232BE48
    void ScriptMachine::EvaluateMember(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result, Place* place)
    {
        const bool copy = (node.number >> 8) != 0, changed = (node.number & 0xFF) != 0;
        std::optional<Temporary> whole;
        Place base;
        const bool no_growth = m_no_growth;
        if (node.operands[0].op == Op::DynamicArrayElement)
            m_no_growth = true;
        if (copy)
            Evaluate(node.operands[0], frame, self, whole.emplace(*node.structure).data);
        else
            base = Locate(node.operands[0], frame, self);
        m_no_growth = no_growth;
        if (changed)
            Touch();
        m_variable = node.variable;
        m_owner = self;
        std::byte* from = whole ? whole->data + node.variable->offset : base.address ? base.address + node.variable->offset : nullptr;
        if (place)
            *place = { whole ? nullptr : from };
        else if (result)
        {
            if (from)
                CopyWhole(*node.variable, result, from);
            else
                for (uint32_t i = 0; i < node.variable->count; i++)
                    ZeroValue(*node.variable, result + size_t(i) * node.variable->element_size);
        }
    }

    void ScriptMachine::Evaluate(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result)
    {
        if (limit-- == 0)
        {
            limit = 0;
            throw ScriptError("the limit on instructions is reached");
        }
        ran[size_t(node.op)]++;
        if (node.missing)
            throw ScriptError("a variable that no package declares");
        const auto evaluate = [&]<typename T>(size_t i, T value) {
            Evaluate(node.operands[i], frame, frame.self, reinterpret_cast<std::byte*>(&value));
            return value;
        };
        const auto give = [&]<typename T>(T value) {
            if (result)
                As<T>(result) = std::move(value);
        };
        switch (node.op)
        {
        case Op::LocalVariable: case Op::InstanceVariable: case Op::DefaultVariable: case Op::LocalOutVariable:
        {
            const Place place = Locate(node, frame, self);
            if (result)
                CopyWhole(*node.variable, result, place.address);
            return;
        }
        case Op::DynamicArrayElement:
        {
            // When it is read, a list does not grow (8232A4F4: cmplwi cr6,r24,0).
            const bool no_growth = m_no_growth;
            if (result)
                m_no_growth = true;
            const Place place = Locate(node, frame, self);
            m_no_growth = no_growth;
            if (result && m_variable)
            {
                if (place.address)
                    CopyValue(*m_variable->element, result, place.address);
                else if (m_variable->element)
                    ZeroValue(*m_variable->element, result);
            }
            return;
        }
        case Op::ArrayElement:
        {
            const Place place = Locate(node, frame, self);
            if (result && place.address)
                CopyValue(*m_variable, result, place.address);
            return;
        }
        case Op::BoolVariable:
        {
            const Place place = Locate(node, frame, self);
            give(place.address ? As<bool>(place.address) : false);
            return;
        }
        case Op::InterfaceContext:
            Evaluate(node.operands[0], frame, self, result);
            return;
        case Op::StructMember: EvaluateMember(node, frame, self, result, nullptr); return;
        case Op::Context: case Op::ClassContext: EvaluateContext(node, frame, self, result, nullptr); return;
        case Op::DynamicArrayLength:
            if (const Place place = Locate(node, frame, self); place.address)
                give(As<ScriptArray>(place.address).count);
            return;

        case Op::Let: // 8232CB88
        {
            const Place place = Locate(node.operands[0], frame, frame.self);
            const ObjectVariable* v = m_variable;
            if (!place.address)
            {
                Warn("Attempt to assign variable through None");
                const Temporary nowhere(TypeOf(node.operands[0]));
                Evaluate(node.operands[1], frame, frame.self, nowhere.data);
                return;
            }
            Touch();
            if (!place.is_length)
            {
                Evaluate(node.operands[1], frame, frame.self, place.address);
                return;
            }
            const int32_t count = evaluate(1, int32_t(0));
            ScriptArray& array = As<ScriptArray>(place.address);
            const ObjectVariable& element = *v->element;
            if (count > kLongestList)
                throw ScriptError("a list of an impossible length");
            if (count > array.count)
            {
                const int32_t from = array.count;
                InsertInArray(element, array, from, count - from);
                for (int32_t i = from; i < count; i++)
                    SetDefaults(m_world, element, array.data + size_t(i) * element.element_size);
            }
            else if (count < array.count)
            {
                if (count < 0)
                    throw ScriptError("a list of a negative length");
                RemoveFromArray(element, array, count, array.count - count);
            }
            return;
        }
        case Op::LetBool: // 8232CDD0
        {
            m_variable = nullptr;
            m_owner = nullptr;
            const Place place = Locate(node.operands[0], frame, frame.self);
            Touch();
            const bool value = evaluate(1, false);
            if (place.address)
                As<bool>(place.address) = value;
            return;
        }
        case Op::LetDelegate: // 8232D4D8
        {
            m_variable = nullptr;
            m_owner = nullptr;
            const Place place = Locate(node.operands[0], frame, frame.self);
            const ScriptDelegate value = evaluate(1, ScriptDelegate{});
            if (place.address)
                As<ScriptDelegate>(place.address) = value;
            return;
        }

        case Op::Nothing: case Op::EndOfParameters: case Op::EndOfDefaultParameter: case Op::EndOfScript:
            return;
        case Op::Self: give(self); return;
        case Op::IntConstant: give(int32_t(node.number)); return;
        case Op::FloatConstant: give(node.vector[0]); return;
        case Op::StringConstant: give(node.text); return;
        case Op::ObjectConstant: give(node.object); return;
        case Op::NameConstant: give(node.name); return;
        case Op::RotationConstant: give(Rotator{ node.rotation[0], node.rotation[1], node.rotation[2] }); return;
        case Op::VectorConstant: give(Vector{ node.vector[0], node.vector[1], node.vector[2] }); return;
        case Op::ByteConstant: give(uint8_t(node.number)); return;
        case Op::IntZero: give(int32_t(0)); return;
        case Op::IntOne: give(int32_t(1)); return;
        case Op::SmallIntConstant: give(int32_t(node.number)); return;
        case Op::True: give(true); return;
        case Op::False: give(false); return;
        case Op::NoObject: give(static_cast<ScriptObject*>(nullptr)); return;
        case Op::EmptyDelegate: give(ScriptDelegate{}); return;
        case Op::InstanceDelegate: give(ScriptDelegate{ self, node.name }); return; // 8232DD20
        case Op::EmptyParameter: Locate(node, frame, self); return;

        case Op::ReturnNothing: // 8232C250
            Warn("a function returned no value");
            if (result && node.variable)
                for (uint32_t i = 0; i < node.variable->count; i++)
                    ZeroValue(*node.variable, result + size_t(i) * node.variable->element_size);
            return;
        case Op::DiscardReturnValue: // the value of the statement that follows
            return;

        case Op::MetaCast: // 8232DF30
        {
            ScriptObject* cls = evaluate(0, static_cast<ScriptObject*>(nullptr));
            const bool fits = cls && cls->stored && node.object->stored && std::holds_alternative<ClassDefinition>(m_program.Get(cls->stored).what) &&
                              m_program.IsA(cls->stored, node.object->stored);
            give(fits ? cls : nullptr);
            return;
        }
        case Op::DynamicCast: // 8232DE10
        {
            ScriptObject* object = Use(evaluate(0, static_cast<ScriptObject*>(nullptr)));
            const auto* c = node.object->stored ? std::get_if<ClassDefinition>(&m_program.Get(node.object->stored).what) : nullptr;
            if (const auto kind = c ? engine_kinds.end() : engine_kinds.find(node.object->path); kind != engine_kinds.end())
            {
                give(object && kind->second(*object) ? object : nullptr);
                return;
            }
            if (!c)
                throw NotWritten("a cast to " + Plain(node.object->path));
            if (object && !object->type)
            {
                // A class, function or variable comes from Object by way of classes that only the engine has.
                if (!m_program.Find(object->path))
                    throw NotWritten("a cast of " + Plain(object->path));
                give(node.object->path == u"Core.Object" ? object : nullptr);
                return;
            }
            if (c->flags & kInterfaceClass) // 82343F70; the interface itself is not an interface to ask for
            {
                give(object && node.object->path != u"Core.Interface" && m_program.Implements(object->type->id, node.object->stored) ? object : nullptr);
                return;
            }
            give(object && m_program.IsA(object->type->id, node.object->stored) ? object : nullptr);
            return;
        }
        case Op::InterfaceCast: // 8232E908
        {
            ScriptObject* object = Use(evaluate(0, static_cast<ScriptObject*>(nullptr)));
            const auto* c = node.object->stored ? std::get_if<ClassDefinition>(&m_program.Get(node.object->stored).what) : nullptr;
            if (!c || (object && !object->type))
                throw NotWritten("a cast to " + Plain(node.object->path));
            give(object && (c->flags & kInterfaceClass) && node.object->path != u"Core.Interface" && m_program.Implements(object->type->id, node.object->stored) ? object : nullptr);
            return;
        }
        case Op::New: give(New(node, frame)); return;
        case Op::Cast: EvaluateCast(node, frame, result); return;
        case Op::Conditional: // 8232C8B0
            Evaluate(node.operands[evaluate(0, false) ? 1 : 2], frame, frame.self, result);
            return;
        case Op::StructEqual: case Op::StructNotEqual: // 8232D590
        {
            const Temporary a(*node.structure), b(*node.structure);
            Evaluate(node.operands[0], frame, self, a.data);
            Evaluate(node.operands[1], frame, self, b.data);
            give(EqualStructures(*node.structure, a.data, b.data) == (node.op == Op::StructEqual));
            return;
        }
        case Op::DelegatesNotEqual: case Op::DelegateEqualsFunction: // 8232D8E8, 8232DA08
        {
            ScriptDelegate a = evaluate(0, ScriptDelegate{}), b = evaluate(1, ScriptDelegate{});
            for (ScriptDelegate* d : { &a, &b })
                if (!d->object && d->function != ScriptName{})
                    d->object = self;
            give((a.object == b.object && a.function == b.function) != (node.op == Op::DelegatesNotEqual));
            return;
        }
        case Op::DelegateProperty: // 8232D3F0
        {
            if (node.variable)
                if (const ScriptDelegate& d = As<ScriptDelegate>(self->data + node.variable->offset); Callable(d, nullptr))
                {
                    give(d);
                    return;
                }
            give(ScriptDelegate{ node.name != ScriptName{} ? self : nullptr, node.name });
            return;
        }

        case Op::NativeCall:
            if (node.number == kAnd || node.number == kOr) // 8232F4F0, 8232F6C8
            {
                bool value = evaluate(0, false);
                if (value == (node.number == kAnd))
                {
                    const ScriptNode& right = node.operands[1];
                    bool other = false;
                    Evaluate(right.op == Op::Skip ? right.operands[0] : right, frame, frame.self, reinterpret_cast<std::byte*>(&other));
                    value = other;
                }
                give(value);
                return;
            }
            Invoke(*node.function, node.operands, frame, self, result);
            return;
        case Op::FinalFunction: // 8232D148
            Invoke(*node.function, node.operands, frame, self, result);
            return;
        case Op::VirtualFunction: case Op::GlobalFunction: // 8232D0D8, 8232D198
        {
            const ScriptFunction* f = FindFunction(*self, node.name, node.op == Op::VirtualFunction);
            if (!f)
                throw ScriptError("no function " + Plain(m_world.Names().Text(node.name)) + " in " + Plain(self->path));
            Invoke(*f, node.operands, frame, self, result);
            return;
        }
        case Op::GotoLabel: // 8232CAC0
        {
            ScriptName label;
            Evaluate(node.operands[0], frame, frame.self, reinterpret_cast<std::byte*>(&label));
            if (!GotoLabel(*self, label))
                Warn("GotoLabel (" + Plain(m_world.Names().Text(label)) + "): Label not found");
            return;
        }
        case Op::DelegateCall: EvaluateDelegateCall(node, frame, self, result); return;

        case Op::DynamicArrayInsert: case Op::DynamicArrayRemove: case Op::DynamicArrayAdd: case Op::DynamicArrayAddItem: case Op::DynamicArrayInsertItem:
        case Op::DynamicArrayRemoveItem: case Op::DynamicArrayFind: case Op::DynamicArrayFindStruct:
            EvaluateList(node, frame, self, result);
            return;
        default:
            throw NotWritten("instruction " + std::to_string(unsigned(node.op)));
        }
    }

    // 8232A7B0, 8232B188, 8232AA20, 8232ABD8, 8232ADA0, 8232AF98, 8232B438, 8232B650
    void ScriptMachine::EvaluateList(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result)
    {
        const auto give = [&](int32_t value) {
            if (result)
                As<int32_t>(result) = value;
        };
        const auto integer = [&](size_t i) {
            int32_t value = 0;
            Evaluate(node.operands[i], frame, frame.self, reinterpret_cast<std::byte*>(&value));
            return value;
        };
        const auto length = [&](size_t i) {
            const int32_t value = integer(i);
            if (value > kLongestList)
                throw ScriptError("a list of an impossible length");
            return value;
        };
        m_variable = nullptr;
        const Place place = Locate(node.operands[0], frame, self);
        const ObjectVariable* list = m_variable;
        if (place.address && (!list || list->type != VariableType::Array))
            throw ScriptError("a list operation on something else");
        if (!place.address)
        {
            switch (node.op)
            {
            case Op::DynamicArrayInsert: case Op::DynamicArrayRemove: integer(1), integer(2); return;
            case Op::DynamicArrayAdd: integer(1); return;
            default: give(-1); return; // the item is passed over
            }
        }
        const ObjectVariable& element = *list->element;
        const size_t size = element.element_size;
        // The place is found before the parameters, which might change the list; only its header is kept.
        ScriptArray& array = As<ScriptArray>(place.address);
        const auto defaults = [&](int32_t from, int32_t count) {
            for (int32_t i = from; i < from + count; i++)
                SetDefaults(m_world, element, array.data + size_t(i) * size);
        };
        switch (node.op)
        {
        case Op::DynamicArrayInsert:
        {
            int32_t at = integer(1);
            const int32_t count = length(2);
            if (count == 0)
                return;
            if (count < 0)
                return Warn("Attempt to insert a negative number of elements");
            if (at < 0 || at > array.count)
            {
                Warn("Attempt to insert elements at an index outside the list");
                at = at < 0 ? 0 : array.count;
            }
            InsertInArray(element, array, at, count);
            defaults(at, count);
            return;
        }
        case Op::DynamicArrayRemove:
        {
            int32_t at = integer(1), count = integer(2);
            if (count == 0)
                return;
            if (count < 0)
                return Warn("Attempt to remove a negative number of elements");
            if (at < 0 || at >= array.count || int64_t(at) + count > array.count)
            {
                Warn("Attempt to remove elements outside the list");
                at = at < 0 ? 0 : std::min(at, array.count);
                count = std::min(count, array.count - at);
            }
            RemoveFromArray(element, array, at, count);
            return;
        }
        case Op::DynamicArrayAdd:
        {
            const int32_t count = length(1);
            if (count == 0)
                return;
            if (count < 0)
                return Warn("Attempt to add a negative number of elements");
            const int32_t at = array.count;
            InsertInArray(element, array, at, count);
            defaults(at, count);
            give(at);
            return;
        }
        case Op::DynamicArrayAddItem:
        {
            const Temporary item(element);
            Evaluate(node.operands[1], frame, frame.self, item.data);
            const int32_t at = array.count;
            InsertInArray(element, array, at, 1);
            CopyValue(element, array.data + size_t(at) * size, item.data);
            give(at);
            return;
        }
        case Op::DynamicArrayInsertItem:
        {
            const int32_t at = integer(1);
            const Temporary item(element);
            Evaluate(node.operands[2], frame, frame.self, item.data);
            if (at < 0 || at > array.count)
                throw ScriptError("an item for an index outside the list");
            InsertInArray(element, array, at, 1);
            CopyValue(element, array.data + size_t(at) * size, item.data);
            give(at);
            return;
        }
        case Op::DynamicArrayRemoveItem:
        {
            const Temporary item(element);
            Evaluate(node.operands[1], frame, frame.self, item.data);
            int32_t last = -1;
            for (int32_t i = 0; i < array.count; i++)
                if (EqualValues(element, item.data, array.data + size_t(i) * size))
                {
                    last = i;
                    RemoveFromArray(element, array, i--, 1);
                }
            give(last);
            return;
        }
        case Op::DynamicArrayFind:
        {
            const Temporary item(element);
            Evaluate(node.operands[1], frame, frame.self, item.data);
            int32_t found = -1;
            for (int32_t i = 0; i < array.count && found < 0; i++)
                if (EqualValues(element, item.data, array.data + size_t(i) * size))
                    found = i;
            give(found);
            return;
        }
        default: // DynamicArrayFindStruct: by one member
        {
            ScriptName name;
            Evaluate(node.operands[1], frame, frame.self, reinterpret_cast<std::byte*>(&name));
            const auto member = element.structure ? element.structure->by_name.find(name) : decltype(element.structure->by_name.end()){};
            if (!element.structure || member == element.structure->by_name.end())
                throw ScriptError("a search for a member that the structure does not have");
            const ObjectVariable& v = *member->second;
            const Temporary item(v);
            Evaluate(node.operands[2], frame, frame.self, item.data);
            int32_t found = -1;
            for (int32_t i = 0; i < array.count && found < 0; i++)
            {
                bool same = true;
                for (uint32_t k = 0; k < v.count && same; k++)
                    same = EqualValues(v, item.data + size_t(k) * v.element_size, array.data + size_t(i) * size + v.offset + size_t(k) * v.element_size);
                if (same)
                    found = i;
            }
            give(found);
            return;
        }
        }
    }

    // 82344120
    bool ScriptMachine::Callable(const ScriptDelegate& d, ScriptObject* self)
    {
        if (d.function == ScriptName{})
            return false;
        const ScriptObject* object = d.object ? d.object : self;
        return object && !object->pending_kill;
    }

    // 8232D208
    void ScriptMachine::EvaluateDelegateCall(const ScriptNode& node, Frame& frame, ScriptObject* self, std::byte* result)
    {
        ScriptDelegate& d = As<ScriptDelegate>((node.number != 0 ? frame.locals : self->data) + node.variable->offset);
        ScriptObject* object = self;
        ScriptName name = d.function;
        if (Use(d.object))
        {
            if (d.object->pending_kill)
                d = {};
            else
                object = d.object;
            name = d.function;
        }
        if (!d.object && name == ScriptName{})
        {
            // Not set: the class's own function of that name, except for a variable that borrows another's kind.
            if (std::get<VariableDefinition>(m_program.Get(node.variable->id).what).second_detail != 0)
                throw NotWritten("a call through an empty delegate variable");
            name = node.name;
        }
        const ScriptFunction* f = FindFunction(*object, name);
        if (!f)
            throw ScriptError("no function " + Plain(m_world.Names().Text(name)) + " for a delegate");
        Invoke(*f, node.operands, frame, object, result);
    }

    // 8233FAD0
    void ScriptMachine::Invoke(const ScriptFunction& f, const std::vector<ScriptNode>& arguments, Frame& frame, ScriptObject* self, std::byte* result)
    {
        if (++m_depth > kDeepestCall)
        {
            m_depth--;
            throw ScriptError("calls too deep in each other");
        }
        struct Leave
        {
            ScriptMachine& m;
            ~Leave()
            {
                m.m_depth--;
                m.m_left_out = false;
            }
        } leave{ *this };

        const bool native = f.IsNative();
        if (native && !f.native && !(passes_over && passes_over(f)))
            throw NotWritten(Plain(m_program.Path(f.id)));
        if (!native)
            Prepare(f);
        std::optional<Temporary> unused;
        if (!result && f.result)
            result = unused.emplace(*f.result).data;

        const Temporary block(*f.type);
        Frame inner;
        inner.self = self;
        inner.function = &f;
        inner.locals = block.data;
        uint64_t given = 0;
        size_t argument = 0;
        for (size_t i = 0; i < f.parameters.size(); i++)
        {
            const ObjectVariable& v = *f.parameters[i];
            std::byte* place = inner.locals + v.offset;
            m_left_out = false;
            m_variable = nullptr;
            m_owner = nullptr;
            if (argument >= arguments.size() || arguments[argument].op == Op::EndOfParameters)
            {
                if (!(v.flags & kOptional) && !native)
                    throw ScriptError("too few parameters for " + Plain(m_program.Path(f.id)));
                m_left_out = true;
            }
            else
            {
                const ScriptNode& a = arguments[argument++];
                if (v.flags & kOut)
                {
                    if (const Place p = Locate(a, frame, frame.self); p.address && !p.is_length)
                    {
                        place = p.address;
                        Touch();
                    }
                }
                else
                    Evaluate(a, frame, frame.self, place);
                if (a.op != Op::EmptyParameter)
                {
                    m_left_out = false;
                    given |= uint64_t(1) << i;
                }
            }
            inner.places.push_back(place);
            if ((v.flags & kOptional) && !native)
            {
                if (m_left_out)
                    for (uint32_t k = 0; k < v.count; k++)
                        SetDefaults(m_world, v, place + size_t(k) * v.element_size);
                if (inner.next >= f.code.size())
                    throw ScriptError("no default for a parameter");
                const ScriptNode& otherwise = f.code[inner.next++];
                if (otherwise.op == Op::DefaultParameter) // 82329F90
                {
                    if (m_left_out)
                        Evaluate(otherwise.operands[0], inner, self, place);
                }
                else if (otherwise.op != Op::Nothing)
                    throw ScriptError("no default for a parameter");
                m_left_out = false;
            }
        }
        if (argument >= arguments.size() || arguments[argument].op != Op::EndOfParameters)
            throw ScriptError("too many parameters for " + Plain(m_program.Path(f.id)));
        m_left_out = false;

        if (native)
        {
            NativeCall call(*this, f, self, inner.places, given, result);
            call.caller = frame.function && frame.function->type ? frame.function : nullptr, call.caller_places = frame.places, call.caller_locals = frame.locals;
            if (f.native)
                f.native(call);
            return;
        }
        for (const ObjectVariable& v : f.type->variables)
            if (!(v.flags & (kParameter | kResult)))
                for (uint32_t k = 0; k < v.count; k++)
                    SetDefaults(m_world, v, inner.locals + v.offset + size_t(k) * v.element_size);
        Run(inner, result);
    }

    void ScriptMachine::Call(ScriptObject& self, const ScriptFunction& f, std::byte* block, std::byte* result, uint64_t left_out)
    {
        Use(&self);
        if (m_depth == 0) // an earlier call may have ended with an exception
            m_left_out = m_no_growth = false;
        // As a script would call it, with a variable for each parameter.
        Frame frame;
        frame.self = &self;
        frame.function = &f;
        frame.locals = block;
        std::vector<ScriptNode> arguments(f.parameters.size() + 1);
        for (size_t i = 0; i < f.parameters.size(); i++)
        {
            arguments[i].op = (left_out >> i & 1) != 0 ? Op::EmptyParameter : Op::LocalVariable;
            arguments[i].variable = f.parameters[i];
        }
        arguments.back().op = Op::EndOfParameters;
        Invoke(f, arguments, frame, &self, result);
    }

    // 8233FFE0
    void ScriptMachine::Run(Frame& frame, std::byte* result)
    {
        const uint32_t flags = frame.function->definition->flags;
        ScriptObject& self = *frame.self;
        const bool singular = (flags & ScriptFunction::kSingular) != 0;
        if (!(flags & ScriptFunction::kDefined) || (singular && self.singular) || !IsProbing(self, frame.function->name))
        {
            if (const ObjectVariable* v = frame.function->result; v && result)
                for (uint32_t i = 0; i < v->count; i++)
                    ZeroValue(*v, result + size_t(i) * v->element_size);
            return;
        }
        struct Leave
        {
            ScriptObject* object;
            ~Leave()
            {
                if (object)
                    object->singular = false;
            }
        } leave{ singular ? &self : nullptr };
        if (singular)
            self.singular = true;
        const auto& code = frame.function->code;
        for (;;)
        {
            if (frame.next >= code.size())
                throw ScriptError("a function without an end");
            if (code[frame.next].op == Op::Return)
            {
                Evaluate(code[frame.next].operands[0], frame, frame.self, result);
                return;
            }
            Step(frame);
        }
    }

    void ScriptMachine::Step(Frame& frame)
    {
        const ScriptNode& node = frame.function->code[frame.next++];
        ran[size_t(node.op)]++;
        switch (node.op)
        {
        case Op::Jump: // 8232C7E8; only this can make a loop, so it must count
            if (limit-- == 0)
            {
                limit = 0;
                throw ScriptError("the limit on instructions is reached");
            }
            frame.next = node.target;
            return;
        case Op::JumpIfNot:
        {
            bool value = false;
            Evaluate(node.operands[0], frame, frame.self, reinterpret_cast<std::byte*>(&value));
            if (!value)
                frame.next = node.target;
            return;
        }
        case Op::Switch: Switch(node, frame); return;
        case Op::Case: // 8232C760: running into the next case
            return;
        case Op::Assert: // 8232C9A0
        {
            bool value = false;
            Evaluate(node.operands[0], frame, frame.self, reinterpret_cast<std::byte*>(&value));
            if (!value)
            {
                Warn("called from " + Plain(m_program.Path(frame.function->id)));
                Warn("Assertion failed, line " + std::to_string(node.number));
            }
            return;
        }
        case Op::DynamicArrayIterator: Iterate(node, frame); return;
        case Op::Iterator: IterateEngine(node, frame); return;
        case Op::Return: throw ScriptError("a return inside a loop over a list");
        default: Evaluate(node, frame, frame.self, nullptr); return;
        }
    }

    // 8232C540
    void ScriptMachine::Switch(const ScriptNode& node, Frame& frame)
    {
        const ObjectVariable* v = node.variable;
        if (!v)
        {
            constexpr uint32_t kByteKind = 1, kIntKind = 2, kBoolKind = 3, kFloatKind = 4, kNameKind = 6;
            v = node.number == kByteKind ? &kByte : node.number == kIntKind ? &kInt : node.number == kBoolKind ? &kBool
              : node.number == kFloatKind ? &kFloat : node.number == kNameKind ? &kName : nullptr;
            if (!v)
                throw NotWritten("a switch on a value of kind " + std::to_string(node.number));
        }
        const Temporary value(*v);
        Evaluate(node.operands[0], frame, frame.self, value.data);
        const auto& code = frame.function->code;
        for (;;)
        {
            if (frame.next >= code.size() || code[frame.next].op != Op::Case)
                throw ScriptError("a switch without a case");
            const ScriptNode& c = code[frame.next++];
            if (!c.has_target)
                return;
            const Temporary other(*v);
            Evaluate(c.operands[0], frame, frame.self, other.data);
            if (EqualValues(*v, value.data, other.data))
                return;
            frame.next = c.target;
        }
    }

    // 8233CD90
    ScriptObject* ScriptMachine::New(const ScriptNode& node, Frame& frame)
    {
        ScriptObject* self = frame.self;
        const auto evaluate = [&]<typename T>(size_t operand, T value) {
            Evaluate(node.operands[operand], frame, self, reinterpret_cast<std::byte*>(&value));
            return value;
        };
        ScriptObject* outer = evaluate(0, static_cast<ScriptObject*>(nullptr));
        const std::u16string name = evaluate(1, std::u16string());
        const int32_t flags = evaluate(2, int32_t(0));
        ScriptObject* cls = evaluate(3, static_cast<ScriptObject*>(nullptr));
        ScriptObject* object_template = Use(evaluate(4, static_cast<ScriptObject*>(nullptr)));
        if (!cls)
        {
            Warn("no class for a new object");
            return nullptr;
        }
        if (flags < 0)
            Warn("flags that a new object cannot have");
        const auto* c = cls->stored ? std::get_if<ClassDefinition>(&m_program.Get(cls->stored).what) : nullptr;
        if (!c)
            throw NotWritten("a new " + Plain(cls->path));
        if (m_program.IsA(cls->stored, m_program.Find(u"Engine.Actor")))
        {
            Warn("an actor cannot be made with new");
            return nullptr;
        }
        return MakeObject(cls->stored, outer ? outer : m_world.Refer(DefinitionId{}, u"Transient"), name, object_template);
    }

    // 82375448
    ScriptObject* ScriptMachine::MakeObject(DefinitionId cls, ScriptObject* outer, const std::u16string& name, const ScriptObject* object_template, uint64_t flags, Parts* given, bool whole)
    {
        constexpr uint32_t kAbstract = 0x1, kConfiguredAlone = 0x400;
        const auto& c = std::get<ClassDefinition>(m_program.Get(cls).what);
        if ((c.flags & kAbstract) && std::ranges::none_of(only_in_engine, [&](const auto& one) { return one.second == cls; }))
        {
            Warn("an object of an abstract class");
            return nullptr;
        }
        const DefinitionId within = m_program.Resolve(cls.package, c.within);
        if (within && !(outer->type ? m_program.IsA(outer->type->id, within) : m_program.Path(within) == u"Core.Object"))
        {
            Warn("an object in a place that its class does not allow");
            return nullptr;
        }
        const ScriptObject* from = object_template ? object_template : DefaultObject(m_world.Refer(cls.package, cls.object));
        const ObjectType& type = m_world.Type(cls);
        ScriptObject* object = Use(m_world.New(cls, outer, NameFrom(name), flags, from));
        if (const SettingsFiles* const files = m_world.Settings(); files && (c.flags & kConfiguredAlone)) // a section with its own name
            if (files->Find(m_world.SettingsFileOf(cls), object->path.substr(object->path.rfind(u'.') + 1) + u" " + m_program.Name(cls)))
                throw NotWritten("settings of a new object of " + Plain(m_program.Path(cls)));
        Parts own;
        if (!given)
            own = { from, object, {}, {}, 0 };
        Parts& parts = given ? *given : own;
        parts.objects[from] = object;
        if (++parts.depth > 32)
            throw ScriptError("parts of an object that contain each other");
        constexpr uint64_t kKeepsPassing = uint64_t(1) << 41; // 82374580: ld r11,8(r31) / rldicr r12,r12,41,63
        if (given || (object_template && !whole && !(flags & kKeepsPassing)))
            ResetPassing(*object, *from);
        for (const bool copies : { true, false }) // 8237D8A0 while the values are copied, 8231EE58 after that
            MakeParts(type, object->data, from->data, *object, parts, copies);
        parts.depth--;
        if (construct)
            construct(*object);
        return object;
    }

    // 8236FD58: a part or copy does not take over what is only meant for the time being.
    void ScriptMachine::ResetPassing(ScriptObject& object, const ScriptObject& from)
    {
        const DefinitionId cls = object.type->id;
        if (const ScriptObject* plain = DefaultObject(m_world.Refer(cls.package, cls.object)); plain != &from)
            for (const ObjectType* t = object.type; t->parent; t = t->parent)
                for (const ObjectVariable& v : t->variables)
                    if (v.flags & (kResetWithTemplate | kNotCopied))
                        CopyWhole(v, object.data + v.offset, plain->data + v.offset);
    }

    // 82375448 in the place of an object that is there
    void ScriptMachine::MakeAgain(ScriptObject& object, const ScriptObject& from)
    {
        for (const ObjectType* t = object.type; t && t->parent; t = t->parent) // all but its name and owner
            for (const ObjectVariable& v : t->variables)
                CopyWhole(v, object.data + v.offset, from.data + v.offset);
        ResetPassing(object, from);
        Parts parts{ &from, &object, {}, {}, 1 };
        parts.objects[&from] = &object;
        for (const bool copies : { true, false })
            MakeParts(*object.type, object.data, from.data, object, parts, copies);
        if (construct)
            construct(object);
    }

    ScriptObject& ScriptMachine::CopyObject(const ScriptObject& from, ScriptObject* outer, bool whole)
    {
        const DefinitionId cls = from.type->id;
        ScriptObject& object = *Use(m_world.New(cls, outer ? outer : m_world.Refer(DefinitionId{}, u"Transient"), {}, 0, &from));
        if (!whole)
        {
            ResetPassing(object, from);
            return object;
        }
        // Function 240: its template is the default object of its class.
        ScriptObject* const plain = DefaultObject(m_world.Refer(cls.package, cls.object));
        object.object_template = plain;
        As<ScriptObject*>(object.data + object.type->by_name.at({ m_world.Names().Index(u"ObjectArchetype"), 0 })->offset) = plain;
        return object;
    }

    ScriptObject& ScriptMachine::DuplicateObject(ScriptObject& from, ScriptObject* outer, uint64_t without)
    {
        constexpr uint64_t kNotTaken = 0x8000004200; // 82375778: of the flags
        constexpr uint64_t kNotSaved = kNative | kResetWithTemplate | kNotCopied;
        const auto variable = [&]<typename T>(const ScriptObject& o, const char16_t* what, T) { return As<T>(o.data + o.type->by_name.at({ m_world.Names().Index(what), 0 })->offset); };
        std::unordered_map<const ScriptObject*, ScriptObject*> copies;
        std::vector<ScriptObject*> waiting; // to get the values of what they are copies of
        struct Words
        {
            uint32_t high, low;
        };
        const auto mark = [&](ScriptObject& o, uint32_t flags) { As<Words>(o.data + o.type->by_name.at({ m_world.Names().Index(u"ObjectFlags"), 0 })->offset).low |= flags; };
        constexpr uint32_t kPostLoaded = 0x8, kSerialized = 0x10; // functions 24 and 40 note that they were there
        const auto make = [&](ScriptObject& one, ScriptObject* where, ScriptName name) {
            const DefinitionId cls = one.type->id;
            const Words flags = variable(one, u"ObjectFlags", Words{});
            const ScriptObject* const like = one.object_template ? one.object_template : DefaultObject(m_world.Refer(cls.package, cls.object));
            ScriptObject& made = *Use(m_world.New(cls, where, name, (uint64_t(flags.high) << 32 | flags.low) & ~(kNotTaken | without), like));
            ResetPassing(made, *like);
            copies[&one] = &made, waiting.push_back(&one);
            return &made;
        };
        const std::function<ScriptObject*(ScriptObject*)> copy_of = [&](ScriptObject* one) -> ScriptObject* { // null: it stays as it is
            if (!one || !Use(one)->type)
                return nullptr;
            if (const auto it = copies.find(one); it != copies.end())
                return it->second;
            ScriptObject* const where = copy_of(variable(*one, u"Outer", static_cast<ScriptObject*>(nullptr)));
            return where ? make(*one, where, variable(*one, u"Name", ScriptName{})) : nullptr;
        };
        const std::function<void(const ObjectVariable&, std::byte*)> follow = [&](const ObjectVariable& v, std::byte* value) {
            switch (v.type)
            {
            case VariableType::Object:
            case VariableType::Component:
            case VariableType::Interface:
                if (ScriptObject* const copy = copy_of(As<ScriptObject*>(value)))
                    As<ScriptObject*>(value) = copy;
                break;
            case VariableType::Array:
                for (int32_t i = 0; i < As<ScriptArray>(value).count; i++)
                    follow(*v.element, As<ScriptArray>(value).data + size_t(i) * v.element->element_size);
                break;
            case VariableType::Structure:
                for (const ObjectType* t = v.structure; t; t = t->parent)
                    for (const ObjectVariable& part : t->variables)
                        for (uint32_t i = 0; i < part.count; i++)
                            follow(part, value + part.offset + size_t(i) * part.element_size);
                break;
            default: break;
            }
        };
        ScriptObject& whole = *make(from, outer, NameFrom(u"None"));
        std::vector<ScriptObject*> made;
        while (!waiting.empty())
        {
            ScriptObject& one = *waiting.back();
            waiting.pop_back();
            ScriptObject& copy = *copies.at(&one);
            made.push_back(&copy);
            mark(one, kSerialized), mark(copy, kSerialized | kPostLoaded);
            for (const ObjectType* t = copy.type; t->parent; t = t->parent)
                for (const ObjectVariable& v : t->variables)
                    if (!(v.flags & kNotSaved))
                    {
                        CopyWhole(v, copy.data + v.offset, one.data + v.offset);
                        for (uint32_t i = 0; i < v.count; i++)
                            follow(v, copy.data + v.offset + size_t(i) * v.element_size);
                    }
        }
        if (construct)
            for (ScriptObject* const one : made)
                construct(*one);
        return whole;
    }

    // 8231EE58: a class's own variables before its parents'
    void ScriptMachine::MakeParts(const ObjectType& type, std::byte* data, const std::byte* defaults, ScriptObject& owner, Parts& parts, bool copies)
    {
        for (const ObjectType* t = &type; t; t = t->parent)
            for (const ObjectVariable& v : t->variables)
                if (!(v.flags & kNative))
                    for (uint32_t i = 0; i < v.count; i++)
                        MakePart(v, data + v.offset + size_t(i) * v.element_size, defaults ? defaults + v.offset + size_t(i) * v.element_size : nullptr, owner, parts, copies);
    }

    void ScriptMachine::MakePart(const ObjectVariable& v, std::byte* value, const std::byte* before, ScriptObject& owner, Parts& parts, bool copies)
    {
        switch (v.type)
        {
        case VariableType::Object:
            if (copies && (v.flags & kCopied) && As<ScriptObject*>(value)) // 8237D8A0
            {
                constexpr uint64_t kTaken = 0x500000400, kTemplate = 0x400; // of the owner's flags
                struct Words
                {
                    uint32_t high, low;
                };
                const auto variable = [&]<typename T>(const ScriptObject& o, const char16_t* what, T) { return As<T>(o.data + o.type->by_name.at({ m_world.Names().Index(what), 0 })->offset); };
                const Words flags = variable(owner, u"ObjectFlags", Words{});
                const uint64_t taken = (uint64_t(flags.high) << 32 | flags.low) & kTaken;
                if (taken & kTemplate)
                    throw NotWritten("a new template with others of its own, of " + Plain(m_program.Path(owner.type->id)));
                ScriptObject*& one = As<ScriptObject*>(value);
                const DefinitionId cls = Use(one)->type->id;
                // In a default object or a template it is called like the one that it is made from. 8237DA70
                std::u16string name;
                for (const ScriptObject* o = &owner; o && o->type && name.empty(); o = variable(*o, u"Outer", static_cast<const ScriptObject*>(nullptr)))
                    if (constexpr uint32_t kDefaultOrTemplate = 0x600; variable(*o, u"ObjectFlags", Words{}).low & kDefaultOrTemplate)
                    {
                        ScriptName its = variable(*one, u"Name", ScriptName{});
                        if (m_world.Find(owner.path + u"." + m_world.Names().Text(its)))
                            its = m_world.FreeName(cls, &owner, m_world.Names().Text({ its.index, 0 }));
                        name = m_world.Names().Text(its);
                    }
                one = MakeObject(cls, &owner, name, one, taken, &parts);
            }
            break;
        case VariableType::Interface:
            if (copies && (v.flags & kInstanced) && As<ScriptObject*>(value))
                throw NotWritten("a new object with an interface of its own");
            break;
        case VariableType::Component: // 8237EE60
        {
            ScriptObject*& component = As<ScriptObject*>(value);
            if (copies || !component)
                break;
            ScriptObject* first = before ? *reinterpret_cast<ScriptObject* const*>(before) : nullptr;
            if (!first)
                throw NotWritten("a part that the template does not have");
            component = CopyComponent(*first, *component, owner, parts);
            break;
        }
        case VariableType::Array: // 82381318
        {
            const ScriptArray& list = As<ScriptArray>(value);
            const ScriptArray* first = reinterpret_cast<const ScriptArray*>(before);
            if (v.element->type == VariableType::Structure || (v.element->flags & (kInstanced | kCopied)))
                for (int32_t i = 0; i < list.count; i++)
                    MakePart(*v.element, list.data + size_t(i) * v.element->element_size, first && i < first->count ? first->data + size_t(i) * v.element->element_size : nullptr, owner, parts, copies);
            break;
        }
        case VariableType::Structure: MakeParts(*v.structure, value, before, owner, parts, copies); break; // 82383A38
        default: break;
        }
    }

    // 82327138
    ScriptObject* ScriptMachine::CopyComponent(ScriptObject& first, ScriptObject& present, ScriptObject& owner, Parts& parts)
    {
        ScriptObject* source = &present;
        for (const ScriptObject* o = first.object_template; o; o = o->object_template)
            if (o == source)
                source = &first;
        const auto member = [&]<typename T>(ScriptObject& o, const char16_t* name, T) -> T& {
            const auto it = Use(&o)->type->by_name.find({ m_world.Names().Index(name), 0 });
            if (it == o.type->by_name.end() || it->second->element_size != sizeof(T))
                throw ScriptError("a component without its variable");
            return As<T>(o.data + it->second->offset);
        };
        const auto outer_of = [&](ScriptObject& o) { return o.type ? member(o, u"Outer", static_cast<ScriptObject*>(nullptr)) : nullptr; };
        Use(&first);
        bool inside = false;
        for (ScriptObject* o = outer_of(first); o && !inside; o = Use(o)->type ? outer_of(*o) : nullptr)
            inside = o == parts.root_template;
        if (!inside)
            return &present;
        if (const auto it = parts.components.find(&first); it != parts.components.end())
            return it->second;
        if (source != &first && outer_of(*source) == &owner)
            throw NotWritten("a part that an object has already");
        Use(source);
        for (const char16_t* curve : { u"Core.DistributionFloat", u"Core.DistributionVector" })
            if (m_program.IsA(source->type->id, m_program.Find(curve)))
                return nullptr;
        if (!IsWanted(first))
            return &present;
        const auto holder = parts.objects.find(outer_of(first));
        if (holder == parts.objects.end() || !holder->second)
            throw NotWritten("a part of a part that was not made");

        constexpr uint64_t kTaken = 0x500000400; // from the owner's flags
        struct Words
        {
            uint32_t high, low;
        };
        const auto flags_of = [&](ScriptObject& o) {
            const Words w = member(o, u"ObjectFlags", Words{});
            return uint64_t(w.high) << 32 | w.low;
        };
        ScriptObject* made = MakeObject(source->type->id, holder->second, {}, &first, flags_of(*holder->second) & kTaken, &parts);

        // The name that it has inside of its class's default object
        constexpr uint64_t kClassDefault = 0x200, kArchetype = 0x400;
        const bool in_defaults = (flags_of(*outer_of(first)) & kClassDefault) != 0;
        const ScriptName given = member(first, u"TemplateName", ScriptName{});
        if (given == ScriptName{} || in_defaults)
            for (ScriptObject* o = &first; o; o = outer_of(*o))
                if (Use(o)->type && (flags_of(*o) & kArchetype))
                {
                    member(*made, u"TemplateName", ScriptName{}) = given != ScriptName{} && !in_defaults ? given : member(first, u"Name", ScriptName{});
                    break;
                }
        parts.components[&first] = made;
        return made;
    }

    // Functions 136 of components (8244B2F8, 824AB850): what cannot be seen or run into is not needed by a player.
    bool ScriptMachine::IsWanted(ScriptObject& component)
    {
        const auto get = [&]<typename T>(ScriptObject& o, const char16_t* name, T none) {
            const auto it = Use(&o)->type->by_name.find({ m_world.Names().Index(name), 0 });
            return it != o.type->by_name.end() && it->second->element_size == sizeof(T) ? As<T>(o.data + it->second->offset) : none;
        };
        if (m_program.IsA(component.type->id, m_program.Find(u"Engine.PrimitiveComponent")) && get(component, u"HiddenGame", false) && !get(component, u"AlwaysLoadOnClient", false))
        {
            ScriptObject* owner = get(component, u"Owner", static_cast<ScriptObject*>(nullptr));
            if (!get(component, u"CollideActors", false) || (owner && !get(*owner, u"bCollideActors", false)))
                return false;
        }
        return true;
    }

    // 82362B38, 82366958: "Actor_2" is the copy with the number 3 of the name Actor.
    ScriptName ScriptMachine::NameFrom(const std::u16string& text)
    {
        const size_t bar = text.find_last_of(u'_');
        if (bar != std::u16string::npos && bar + 1 < text.size() && text.size() - bar <= 10 && (text[bar + 1] != u'0' || bar + 2 == text.size()) &&
            std::all_of(text.begin() + std::ptrdiff_t(bar) + 1, text.end(), [](char16_t c) { return c >= u'0' && c <= u'9'; }))
        {
            if (bar == 0)
                return {};
            uint32_t number = 0;
            for (size_t i = bar + 1; i < text.size(); i++)
                number = number * 10 + uint32_t(text[i] - u'0');
            return { m_world.Names().Index(text.substr(0, bar)), number + 1 };
        }
        return text.empty() ? ScriptName{} : ScriptName{ m_world.Names().Index(text), 0 };
    }

    // 8233F598: foreach over a list. The statements up to IteratorNext or IteratorPop run for each element.
    void ScriptMachine::Iterate(const ScriptNode& node, Frame& frame)
    {
        ScriptObject* self = frame.self;
        m_variable = nullptr;
        const Place list = Locate(node.operands[0], frame, self);
        if (!m_variable)
            throw NotWritten("a loop over a list that is not there");
        const ObjectVariable& element = *m_variable->element;
        const Place item = Locate(node.operands[1], frame, self);
        const Place index = Locate(node.operands[2], frame, self);
        m_left_out = false;
        if (!list.address || !item.address)
            throw NotWritten("a loop over a list that is not there");
        LoopBody body = BodyOf(node, frame);
        // In a list of objects the empty places are passed over, and the variable is empty when the loop is done.
        const bool objects = element.type == VariableType::Object || element.type == VariableType::Component || element.type == VariableType::Class;
        for (int32_t i = 0;; i++)
        {
            if (objects)
                As<ScriptObject*>(item.address) = nullptr;
            for (;; i++)
            {
                const ScriptArray& array = As<ScriptArray>(list.address);
                if (i >= array.count)
                {
                    body.End();
                    return;
                }
                CopyValue(element, item.address, array.data + size_t(i) * element.element_size);
                if (index.address)
                    As<int32_t>(index.address) = i;
                if (!objects || As<ScriptObject*>(item.address))
                    break;
            }
            if (!body.Run())
                return;
        }
    }

    bool ScriptMachine::LoopBody::Run()
    {
        Frame& frame = *static_cast<Frame*>(m_frame);
        const auto& code = frame.function->code;
        frame.next = m_start;
        for (;;)
        {
            if (frame.next >= code.size())
                throw ScriptError("a loop without an end");
            const Op op = code[frame.next].op;
            if (op == Op::IteratorNext)
                return true;
            if (op == Op::IteratorPop)
            {
                frame.next++;
                return false;
            }
            m_machine->Step(frame);
        }
    }

    void ScriptMachine::LoopBody::End()
    {
        static_cast<Frame*>(m_frame)->next = m_after;
    }

    ScriptMachine::LoopBody ScriptMachine::TakeLoop()
    {
        if (!m_loop.m_machine)
            throw ScriptError("a loop of the engine outside foreach");
        return std::exchange(m_loop, LoopBody{});
    }

    // 82A0BD40 does nothing: in the original the engine function that follows runs the statements itself.
    void ScriptMachine::IterateEngine(const ScriptNode& node, Frame& frame)
    {
        const LoopBody outer = std::exchange(m_loop, BodyOf(node, frame));
        struct Leave
        {
            ScriptMachine& m;
            const LoopBody& outer;
            ~Leave() { m.m_loop = outer; }
        } leave{ *this, outer };
        Evaluate(node.operands[0], frame, frame.self, nullptr);
        if (m_loop.m_machine)
            throw NotWritten("foreach with a function that did not run");
    }

    ScriptMachine::LoopBody ScriptMachine::BodyOf(const ScriptNode& node, Frame& frame)
    {
        LoopBody body;
        body.m_machine = this;
        body.m_frame = &frame;
        body.m_start = frame.next;
        body.m_after = size_t(node.target) + 1; // past the IteratorPop
        return body;
    }

    // 82312878: the object's name.
    std::u16string ScriptMachine::NameOf(const ScriptObject* object)
    {
        if (!object)
            return u"None";
        const auto dot = object->path.find_last_of(u'.');
        return dot == std::u16string::npos ? object->path : object->path.substr(dot + 1);
    }

    // The table at 0x83776638.
    void ScriptMachine::EvaluateCast(const ScriptNode& node, Frame& frame, std::byte* result)
    {
        const auto value = [&]<typename T>(T zero) {
            Evaluate(node.operands[0], frame, frame.self, reinterpret_cast<std::byte*>(&zero));
            return zero;
        };
        const auto give = [&]<typename T>(T v) {
            if (result)
                As<T>(result) = std::move(v);
        };
        const auto format = [](const char* pattern, auto... values) {
            char text[256];
            const int length = std::snprintf(text, sizeof(text), pattern, values...);
            return WideText(std::string(text, size_t(std::clamp(length, 0, 255))));
        };
        ran[256 + (node.number & 0xFF)]++;
        switch (node.number)
        {
        case 0x36: give(value(static_cast<ScriptObject*>(nullptr))); return; // 8232EBF8: interface to object
        case 0x38: give(value(static_cast<ScriptObject*>(nullptr)) != nullptr); return; // 8232EB70
        case 0x39: // 82334418: the X axis of the rotation
        {
            const Matrix m = Matrix::FromRotationAndOrigin(value(Rotator{}), {});
            give(Vector{ m.m[0][0], m.m[0][1], m.m[0][2] });
            return;
        }
        case 0x3A: give(int32_t(value(uint8_t(0)))); return;
        case 0x3B: give(value(uint8_t(0)) != 0); return;
        case 0x3C: give(float(value(uint8_t(0)))); return;
        case 0x3D: give(uint8_t(value(int32_t(0)))); return;
        case 0x3E: give(value(int32_t(0)) != 0); return;
        case 0x3F: give(float(value(int32_t(0)))); return;
        case 0x40: give(uint8_t(value(false))); return;
        case 0x41: give(int32_t(value(false))); return;
        case 0x42: give(value(false) ? 1.0f : 0.0f); return;
        case 0x43: give(uint8_t(WholeNumber(value(0.0f)))); return;
        case 0x44: give(WholeNumber(value(0.0f))); return;
        case 0x45: give(value(0.0f) != 0.0f); return;
        case 0x47: give(value(static_cast<ScriptObject*>(nullptr)) != nullptr); return;
        case 0x48: give(value(ScriptName{}) != ScriptName{}); return;
        case 0x49: give(uint8_t(ParseInt(value(std::u16string{})))); return;
        case 0x4A: give(ParseInt(value(std::u16string{}))); return;
        case 0x4B: // 8232F020
        {
            const std::u16string text = value(std::u16string{});
            for (const char16_t* yes : { u"True", u"Yes" })
                if (CompareText(text, yes) == 0)
                    return give(true);
            for (const char16_t* no : { u"False", u"No" })
                if (CompareText(text, no) == 0)
                    return give(false);
            give(ParseInt(text) != 0);
            return;
        }
        case 0x4C: give(ParseFloat(value(std::u16string{}))); return;
        case 0x4F: // 82334168
        {
            const Vector v = value(Vector{});
            give(v.x != 0.0f || v.y != 0.0f || v.z != 0.0f);
            return;
        }
        case 0x50: give(ToRotator(value(Vector{}))); return; // 823342D0
        case 0x51: // 82334368: whole turns are nothing
        {
            const Rotator r = value(Rotator{});
            give(((r.pitch | r.yaw | r.roll) & 0xFFFF) != 0);
            return;
        }
        case 0x52: // 8232E1D0: the name in the enum, if a variable of that enum was read
        {
            m_variable = nullptr;
            const uint8_t b = value(uint8_t(0));
            if (!m_variable || m_variable->type != VariableType::Byte || !m_variable->names)
                give(format("%i", int(b)));
            else if (b < m_variable->names->names.size())
                give(m_world.Names().Text(m_world.Name(m_variable->names_package, m_variable->names->names[b])));
            else
                give(std::u16string(u"None"));
            return;
        }
        case 0x53: give(format("%i", value(int32_t(0)))); return;
        case 0x54: give(std::u16string(value(false) ? u"True" : u"False")); return;
        case 0x55: give(format("%s", DecimalText(double(value(0.0f)), 4).c_str())); return;
        case 0x56: give(NameOf(value(static_cast<ScriptObject*>(nullptr)))); return;
        case 0x57: give(m_world.Names().Text(value(ScriptName{}))); return;
        case 0x58:
        {
            const Vector v = value(Vector{});
            give(format("%s,%s,%s", DecimalText(v.x, 2).c_str(), DecimalText(v.y, 2).c_str(), DecimalText(v.z, 2).c_str()));
            return;
        }
        case 0x59:
        {
            const Rotator r = value(Rotator{});
            give(format("%i,%i,%i", r.pitch, r.yaw, r.roll));
            return;
        }
        case 0x60: give(NameFrom(value(std::u16string{}))); return;
        default: throw NotWritten("conversion " + std::to_string(node.number));
        }
    }
}
