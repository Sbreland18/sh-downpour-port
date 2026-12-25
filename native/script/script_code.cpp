#include "script_code.h"

#include "byte_reader.h"

#include <algorithm>
#include <bit>
#include <unordered_set>

namespace Native
{
    namespace
    {
        constexpr uint32_t kObjectBytesInMemory = 8; // 4 in the file
        constexpr uint8_t kFirstNative = 0x70, kFirstExtendedNative = 0x60;
        constexpr uint16_t kNoNextCase = 0xFFFF;
        constexpr int kDeepest = 200;

        class CodeReader
        {
        public:
            CodeReader(const Package& package, std::span<const uint8_t> code) : m_package(package), m_in(code) {}

            ScriptCode ReadAll(uint32_t memory_size)
            {
                ScriptCode code;
                code.memory_size = memory_size;
                while (m_in.Left())
                    code.instructions.push_back(ReadOne());
                if (Memory() != memory_size)
                    throw FormatError("the code takes " + std::to_string(Memory()) + " bytes in memory, not " + std::to_string(memory_size));
                for (const uint32_t t : m_targets)
                    if (!m_starts.contains(t) && t != memory_size)
                        throw FormatError("a jump into the middle of an instruction, to " + std::to_string(t));
                return code;
            }

        private:
            uint32_t Memory() const { return uint32_t(m_in.At()) + m_objects * (kObjectBytesInMemory - 4); }
            uint8_t Byte() { return m_in.Take(1)[0]; }
            uint16_t Short()
            {
                const auto b = m_in.Take(2);
                return uint16_t(b[0] << 8 | b[1]);
            }
            ObjectReference Object()
            {
                const ObjectReference r = m_in.I32();
                if (r > 0 ? size_t(r) > m_package.Exports().size() : size_t(-int64_t(r)) > m_package.Imports().size())
                    throw FormatError("an object outside the tables");
                m_objects++;
                return r;
            }
            PackageName Name()
            {
                PackageName n;
                n.index = m_in.U32();
                n.number = m_in.U32();
                if (n.index >= m_package.Names().size())
                    throw FormatError("a name outside the table");
                return n;
            }
            uint16_t JumpTarget()
            {
                const uint16_t t = Short();
                m_targets.push_back(t);
                return t;
            }

            void Operands(Instruction& i, int count)
            {
                for (int k = 0; k < count; k++)
                    i.operands.push_back(ReadOne());
            }
            void Parameters(Instruction& i)
            {
                do
                    i.operands.push_back(ReadOne());
                while (i.operands.back().op != Op::EndOfParameters);
            }

            Instruction ReadOne()
            {
                if (++m_depth > kDeepest)
                    throw FormatError("instructions nested too deep");
                Instruction i = Read();
                m_depth--;
                return i;
            }

            Instruction Read()
            {
                Instruction i;
                i.address = Memory();
                m_starts.insert(i.address);
                const uint8_t code = Byte();
                if (code >= kFirstExtendedNative)
                {
                    i.op = Op::NativeCall;
                    i.number = code >= kFirstNative ? code : uint32_t(code - kFirstExtendedNative) << 8 | Byte();
                    Parameters(i);
                    return i;
                }
                i.op = Op(code);
                switch (i.op)
                {
                case Op::Stop: case Op::Nothing: case Op::EndOfDefaultParameter: case Op::EndOfParameters: case Op::Self: case Op::IntZero:
                case Op::IntOne: case Op::True: case Op::False: case Op::NoObject: case Op::IteratorPop: case Op::IteratorNext:
                case Op::EmptyDelegate: case Op::EmptyParameter: case Op::EndOfScript:
                    break;

                case Op::LocalVariable: case Op::InstanceVariable: case Op::DefaultVariable: case Op::LocalOutVariable: case Op::ObjectConstant:
                case Op::NativeParameter: case Op::DiscardReturnValue: case Op::ReturnNothing:
                    i.object = Object();
                    break;

                case Op::IntConstant:
                    i.number = m_in.U32();
                    break;
                case Op::FloatConstant:
                    i.number = m_in.U32();
                    i.vector[0] = std::bit_cast<float>(i.number);
                    break;
                case Op::ByteConstant: case Op::SmallIntConstant:
                    i.number = Byte();
                    break;
                case Op::StringConstant:
                    while (const uint8_t c = Byte())
                        i.text += char(c);
                    break;
                case Op::NameConstant: case Op::InstanceDelegate:
                    i.name = Name();
                    break;
                case Op::RotationConstant:
                    for (int32_t& v : i.rotation)
                        v = m_in.I32();
                    break;
                case Op::VectorConstant:
                    for (float& v : i.vector)
                        v = std::bit_cast<float>(m_in.U32());
                    break;

                case Op::Return: case Op::GotoLabel: case Op::BoolVariable: case Op::DynamicArrayLength: case Op::InterfaceContext:
                    Operands(i, 1);
                    break;
                case Op::Let: case Op::LetBool: case Op::LetDelegate: case Op::DynamicArrayElement: case Op::ArrayElement:
                    Operands(i, 2);
                    break;
                case Op::DynamicArrayAdd: // the last one ends the parameters, here and below
                    Operands(i, 3);
                    break;
                case Op::DynamicArrayInsert: case Op::DynamicArrayRemove:
                    Operands(i, 4);
                    break;
                case Op::New: // outer, name, flags, class, template
                    Operands(i, 5);
                    break;
                case Op::MetaCast: case Op::DynamicCast: case Op::InterfaceCast:
                    i.object = Object();
                    Operands(i, 1);
                    break;
                case Op::StructEqual: case Op::StructNotEqual:
                    i.object = Object();
                    Operands(i, 2);
                    break;
                case Op::Cast:
                    i.number = Byte();
                    Operands(i, 1);
                    break;
                case Op::StructMember:
                    i.object = Object();        // the member
                    i.second_object = Object(); // the structure
                    i.number = Short();         // whether to copy the structure, whether it is changed
                    Operands(i, 1);
                    break;

                case Op::Switch:
                    i.object = Object();
                    i.number = Byte();
                    Operands(i, 1);
                    break;
                case Op::Case:
                    if (const uint16_t next = Short(); next != kNoNextCase)
                    {
                        i.target = next;
                        m_targets.push_back(next);
                        Operands(i, 1);
                    }
                    break;
                case Op::Jump:
                    i.target = JumpTarget();
                    break;
                case Op::JumpIfNot:
                    i.target = JumpTarget();
                    Operands(i, 1);
                    break;
                case Op::Assert:
                    i.number = Short();
                    Byte(); // only in debug mode
                    Operands(i, 1);
                    break;
                case Op::LabelTable:
                    do
                    {
                        const PackageName label = Name();
                        const uint32_t at = m_in.U32();
                        i.labels.emplace_back(label, at);
                    } while (m_package.Names()[i.labels.back().first.index] != u"None");
                    break;
                case Op::Iterator:
                    Operands(i, 1);
                    i.target = JumpTarget();
                    break;
                case Op::DynamicArrayIterator: // list, element, whether there is an index, index
                    Operands(i, 2);
                    i.number = Byte();
                    Operands(i, 1);
                    i.target = JumpTarget();
                    break;

                case Op::Skip: // the right side of && and ||
                    i.target = Short();
                    Operands(i, 1);
                    break;
                case Op::Context: case Op::ClassContext:
                    Operands(i, 1);
                    i.target = Short();
                    i.object = Object();
                    i.number = Byte();
                    Operands(i, 1);
                    break;
                case Op::Conditional:
                    Operands(i, 1);
                    i.target = Short();
                    Operands(i, 1);
                    i.number = Short();
                    Operands(i, 1);
                    break;
                case Op::DefaultParameter:
                    i.target = Short();
                    Operands(i, 2); // the value and its end
                    break;
                case Op::DynamicArrayFind: case Op::DynamicArrayAddItem: case Op::DynamicArrayRemoveItem:
                    Operands(i, 1);
                    i.target = Short();
                    Operands(i, 2); // the last one ends the parameters
                    break;
                case Op::DynamicArrayFindStruct: case Op::DynamicArrayInsertItem:
                    Operands(i, 1);
                    i.target = Short();
                    Operands(i, 3);
                    break;

                case Op::VirtualFunction: case Op::GlobalFunction:
                    i.name = Name();
                    Parameters(i);
                    break;
                case Op::FinalFunction:
                    i.object = Object();
                    Parameters(i);
                    break;
                case Op::DelegatesNotEqual: case Op::DelegateEqualsFunction:
                    Parameters(i);
                    break;
                case Op::DelegateCall:
                    i.number = Byte();
                    i.object = Object();
                    i.name = Name();
                    Parameters(i);
                    break;
                case Op::DelegateProperty:
                    i.name = Name();
                    i.object = Object();
                    break;

                case Op::NativeCall:
                default: // the engine knows more, but this game's packages do not use them
                    throw FormatError("instruction " + std::to_string(code) + " is not known");
                }
                return i;
            }

            const Package& m_package;
            ByteReader m_in;
            uint32_t m_objects = 0;
            int m_depth = 0;
            std::vector<uint32_t> m_targets;
            std::unordered_set<uint32_t> m_starts;
        };
    }

    bool HasScriptCode(const Package& package, const PackageExport& object)
    {
        const std::u16string c = package.ClassName(object);
        return c == u"Function" || c == u"State" || c == u"Class" || c == u"ScriptStruct";
    }

    std::optional<ScriptCode> ReadScriptCode(const Package& package, const PackageExport& object, std::string& error)
    {
        try
        {
            ByteReader in(package.Data(object));
            in.U32(); // index for network play
            if (object.object_class != 0) // everything but a class starts with its properties, here always none
            {
                const uint32_t name = in.U32();
                in.U32();
                if (name >= package.Names().size() || package.Names()[name] != u"None")
                    throw FormatError("properties where none were expected");
            }
            in.Skip(3 * 4); // next object in the owner, parent, first child
            const uint32_t memory_size = in.U32();
            const uint32_t stored_size = in.U32();
            return CodeReader(package, in.Take(stored_size)).ReadAll(memory_size);
        }
        catch (const FormatError& e)
        {
            error = e.what();
            return std::nullopt;
        }
    }
}
