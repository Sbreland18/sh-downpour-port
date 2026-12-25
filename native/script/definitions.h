#pragma once
// What the scripts declare: classes, structures, states, functions, variables, enums and constants, as stored in the
// packages. Each is an object of its own; `next` and `first_child` link the members of one owner in declared order.

#include "package.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Native
{
    // One stored value: "this variable differs from its default". The value stays packed, at `offset` in the package.
    struct PropertyValue
    {
        PackageName name;
        PackageName type;        // "IntProperty" and so on
        PackageName detail;      // the structure's or the enum's name, for those types
        uint32_t array_index = 0;
        bool boolean = false;    // the value itself, for BoolProperty
        uint32_t offset = 0, size = 0;
    };

    enum class VariableType : uint8_t
    {
        Byte, Int, Bool, Float, Object, Component, Class, Interface, Name, String, Array, Map, Structure, Delegate,
    };

    // From the class of the variable's object, "IntProperty" and so on.
    std::optional<VariableType> VariableTypeFromName(std::u16string_view name);

    struct VariableDefinition
    {
        static constexpr uint64_t kReplicated = 0x20;

        VariableType type = VariableType::Int;
        int32_t count = 1; // more than 1 for a fixed array
        uint64_t flags = 0;
        std::optional<uint16_t> replication; // where the class's replication condition is, for network play
        // Byte: the enum or 0. Object, Component, Interface: the class. Class: Class and the class it must be. Structure: the
        // structure. Array: the element. Map: key and value. Delegate: the function and where it was declared.
        ObjectReference detail = 0, second_detail = 0;
    };

    struct FunctionDefinition
    {
        static constexpr uint32_t kReplicated = 0x40;

        uint16_t native_number = 0; // for functions that script code calls by number
        uint8_t operator_precedence = 0;
        uint32_t flags = 0;
        std::optional<uint16_t> replication;
    };

    struct StateDefinition
    {
        uint32_t probe_mask = 0; // which of the engine's events it answers
        uint16_t label_table = 0xFFFF;
        uint32_t flags = 0;
        std::vector<std::pair<PackageName, ObjectReference>> functions;
    };

    // A class is also a state (the one its objects are in without another).
    struct ClassDefinition
    {
        StateDefinition state;
        uint32_t flags = 0;
        ObjectReference within = 0; // the class that the owner of its objects must have
        PackageName config_name;
        std::vector<std::pair<PackageName, ObjectReference>> components;
        std::vector<std::pair<ObjectReference, ObjectReference>> interfaces; // the interface, and the variable for its methods
        PackageName library;
        ObjectReference default_object = 0;
    };

    struct StructureDefinition
    {
        uint32_t flags = 0;
        uint32_t defaults_offset = 0; // in the package, of the values below
        std::vector<PropertyValue> defaults;
    };

    struct EnumDefinition
    {
        std::vector<PackageName> names;
    };

    struct ConstantDefinition
    {
        std::u16string value;
    };

    struct Definition
    {
        ObjectReference next = 0;
        ObjectReference parent = 0, first_child = 0; // not for variables, enums and constants
        std::variant<VariableDefinition, FunctionDefinition, StateDefinition, ClassDefinition, StructureDefinition, EnumDefinition, ConstantDefinition> what;
    };

    bool IsDefinition(const Package& package, const PackageExport& object);
    // Empty with a message in `error` unless the object's data comes out exactly, to its last byte.
    std::optional<Definition> ReadDefinition(const Package& package, const PackageExport& object, std::string& error);
}
