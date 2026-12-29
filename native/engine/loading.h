#pragma once
// Saved games that are read again: the other way round of saved_games.h. Things are found, or made, by what the files say about them, and told to
// load it (functions called Load).

#include "fields.h"

#include <cstddef>
#include <span>
#include <string>

namespace Native
{
    // The bytes of a saved game's file. Throws FormatError at its end.
    class SaveReader
    {
    public:
        explicit SaveReader(std::span<const std::byte> bytes) : m_bytes(bytes) {}
        uint8_t Byte();
        int32_t Int();
        float Float();
        std::u16string Text(); // 82357E28
        size_t Place() const { return m_place; }
        void GoTo(size_t place) { m_place = place; }
        size_t Size() const { return m_bytes.size(); }

    private:
        std::span<const std::byte> m_bytes;
        size_t m_place = 0;
    };

    // 82A03A08: the values of an object by name. False if it has not all of them.
    bool ReadVariables(ScriptMachine& m, ScriptObject& object, SaveReader& in);

    // Which of the things in a file are told: those of a level that comes for the first time since the game was loaded, those of one that comes back, or all
    enum class LoadFor : uint8_t { Loaded = 0, Returned = 1, All = 2 };
    // 82C601F0: what WriteThings wrote. False if the file is empty.
    bool LoadThings(ScriptMachine& m, EngineState& state, SaveReader& in, const std::u16string& package, LoadFor which);
    // LoadingSubsystem's turn in each frame, 82B9F940: one of those who wait appears, once what they need and their level are there
    void BringWaiting(ScriptMachine& m, EngineState& state, ScriptObject& loading);
    // 82C599E8: what WriteValues wrote, for the event graph of a level
    void ReadValues(ScriptMachine& m, SaveReader& in, const std::vector<ScriptObject*>& events);

    // loaded_things.cpp: what each kind of thing does with what was saved about it
    void RegisterLoading(ScriptMachine& machine, EngineState& state);
}
