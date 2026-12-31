#pragma once
// Saved games: what things in the levels say about themselves (functions called Save, for SHGame.SHGameSaveDataContainer and its kinds), and the
// files that this goes into. A saved game has one file for the levels around the player, one for what belongs to no level, and for each level
// one for its things and one for the values that its event graph keeps.

#include "fields.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Native
{
    // What a person carries, into a SHInventoryManagerSaveData and a SHInventoryControllerSaveData
    void SaveBag(ScriptMachine& m, ScriptObject& bag, ScriptObject& data);     // 82AF62B0
    void SaveHands(ScriptMachine& m, ScriptObject& hands, ScriptObject& data); // 82AF4F08

    // The bytes of a file as the console has them: the highest byte of a number comes first, also here, so that both can read each other's.
    class SaveWriter
    {
    public:
        void Byte(uint8_t value) { m_bytes.push_back(std::byte(value)); }
        void Int(int32_t value);
        void Float(float value);
        void Text(const std::u16string& text); // 82357E28
        void Raw(std::span<const std::byte> bytes) { m_bytes.insert(m_bytes.end(), bytes.begin(), bytes.end()); }
        size_t Place() const { return m_bytes.size(); }
        void Change(size_t at, int32_t value); // a number that was not known before
        const std::vector<std::byte>& Bytes() const { return m_bytes; }

    private:
        std::vector<std::byte> m_bytes;
    };

    // 82C5F348: everything that is to be saved and belongs to a package, or all of it for the empty name
    void WriteThings(ScriptMachine& m, EngineState& state, const std::u16string& package, SaveWriter& out);
    bool HasThings(ScriptMachine& m, EngineState& state, const std::u16string& package); // 82C61160

    // 82C62A70, 82C595B0: the values that a level's event graph keeps
    std::vector<ScriptObject*> KeptValues(ScriptMachine& m, EngineState& state, const std::u16string& package);
    void WriteValues(ScriptMachine& m, const std::vector<ScriptObject*>& events, SaveWriter& out);

    // The levels around the player, 82C5AA70, and what belongs to none, 82C5A648. False without a player.
    bool WriteLevels(ScriptMachine& m, EngineState& state, SaveWriter& out);
    bool WriteGame(ScriptMachine& m, EngineState& state, SaveWriter& out);

    // 82A03838: the values of an object by name, as far up as Core.Object
    void WriteVariables(ScriptMachine& m, ScriptObject& object, SaveWriter& out);
    std::u16string PackageOf(ScriptMachine& m, const ScriptObject* o); // the name of what is around it and all else
    // Function 1312 of a person, 82C1C2A0: that of the level that they stand on, or of what holds them; empty if there is nothing under them
    std::u16string PackageUnder(ScriptMachine& m, EngineState& state, ScriptObject& person);
    std::u16string PackageOfThing(ScriptMachine& m, EngineState& state, ScriptObject& thing, ScriptObject& container); // function 316 of the kind of container

    ScriptObject* LoadingService(ScriptMachine& m, EngineState& state); // 82B9ECC8: who brings people who wait to appear
    void ForgetThingsOf(ScriptMachine& m, EngineState& state, const std::u16string& package); // 82C612D8: those of a level that goes
    void ForgetGone(ScriptMachine& m, ScriptObject& saves);            // 82C5F000: things that are not there any more leave the list of those to save

    void RegisterSavedGames(ScriptMachine& machine, EngineState& state);
}
