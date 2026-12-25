#pragma once
// The game's script code: UnrealScript compiled to bytecode, stored in the functions, states, classes and structures of
// the packages. This turns it into a tree of instructions. Running it is the script machine's work (not written yet).

#include "package.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Native
{
    enum class Op : uint8_t
    {
        LocalVariable = 0x00, InstanceVariable = 0x01, DefaultVariable = 0x02,
        Return = 0x04, Switch = 0x05, Jump = 0x06, JumpIfNot = 0x07, Stop = 0x08, Assert = 0x09, Case = 0x0A, Nothing = 0x0B,
        LabelTable = 0x0C, GotoLabel = 0x0D, DiscardReturnValue = 0x0E, Let = 0x0F, DynamicArrayElement = 0x10, New = 0x11,
        ClassContext = 0x12, MetaCast = 0x13, LetBool = 0x14, EndOfDefaultParameter = 0x15, EndOfParameters = 0x16, Self = 0x17,
        Skip = 0x18, Context = 0x19, ArrayElement = 0x1A, VirtualFunction = 0x1B, FinalFunction = 0x1C, IntConstant = 0x1D,
        FloatConstant = 0x1E, StringConstant = 0x1F, ObjectConstant = 0x20, NameConstant = 0x21, RotationConstant = 0x22,
        VectorConstant = 0x23, ByteConstant = 0x24, IntZero = 0x25, IntOne = 0x26, True = 0x27, False = 0x28,
        NativeParameter = 0x29, NoObject = 0x2A, SmallIntConstant = 0x2C, BoolVariable = 0x2D, DynamicCast = 0x2E, Iterator = 0x2F,
        IteratorPop = 0x30, IteratorNext = 0x31, StructEqual = 0x32, StructNotEqual = 0x33, StructMember = 0x35,
        DynamicArrayLength = 0x36, GlobalFunction = 0x37, Cast = 0x38, DynamicArrayInsert = 0x39, ReturnNothing = 0x3A,
        DelegatesNotEqual = 0x3C, DelegateEqualsFunction = 0x3D, EmptyDelegate = 0x3F, DynamicArrayRemove = 0x40,
        DelegateCall = 0x42, DelegateProperty = 0x43, LetDelegate = 0x44, Conditional = 0x45, DynamicArrayFind = 0x46,
        DynamicArrayFindStruct = 0x47, LocalOutVariable = 0x48, DefaultParameter = 0x49, EmptyParameter = 0x4A,
        InstanceDelegate = 0x4B, InterfaceContext = 0x51, InterfaceCast = 0x52, EndOfScript = 0x53, DynamicArrayAdd = 0x54,
        DynamicArrayAddItem = 0x55, DynamicArrayRemoveItem = 0x56, DynamicArrayInsertItem = 0x57, DynamicArrayIterator = 0x58,
        NativeCall = 0x60, // stands for all calls by number; the number is in `number`
    };

    struct Instruction
    {
        Op op = Op::Nothing;
        uint32_t address = 0;                   // its place in memory, which jumps refer to (an object takes 8 bytes there)
        uint32_t number = 0;                    // constant, native function, kind of cast, line, size or flags
        std::optional<uint16_t> target;         // where a jump goes; for Skip and contexts, how many bytes to pass over
        ObjectReference object = 0, second_object = 0;
        PackageName name;
        float vector[3] = {};                   // VectorConstant
        int32_t rotation[3] = {};               // RotationConstant
        std::string text;                       // StringConstant
        std::vector<std::pair<PackageName, uint32_t>> labels; // LabelTable
        std::vector<Instruction> operands;      // in stored order; a call's end with EndOfParameters
    };

    struct ScriptCode
    {
        uint32_t memory_size = 0;
        std::vector<Instruction> instructions;
    };

    // True for the classes of objects that hold code.
    bool HasScriptCode(const Package& package, const PackageExport& object);
    // Empty with a message in `error` when the code does not come out exactly right: every byte used, both sizes as
    // stored, every object and name in the tables, every jump at the start of a statement or a part of one.
    std::optional<ScriptCode> ReadScriptCode(const Package& package, const PackageExport& object, std::string& error);
}
