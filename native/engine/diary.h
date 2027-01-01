#pragma once
// The player's diary: the tips, notes, mysteries and maps in it, and the steps of event graphs that add to it (SHGame.BookCase and its books).

#include "fields.h"

namespace Native
{
    ScriptObject* Diary(ScriptMachine& m, EngineState& state); // 82AC5C38: the player's, or null
    ScriptObject* DiaryPart(ScriptMachine& m, EngineState& state, const char16_t* name, const char16_t* kind); // 82AD1D28, 82AD2D90: null if there is none

    // Functions 360 of the parts. `notify`: the screen says so; `open`: the diary opens there.
    void AddTip(ScriptMachine& m, EngineState& state, ScriptObject& tips, ScriptName brief, ScriptName full, bool notify, bool open);                                  // 82AD24C0
    void AddNote(ScriptMachine& m, EngineState& state, ScriptObject& notes, ScriptName note, bool notify, bool open);                                                  // 82AC82B8
    void AddMystery(ScriptMachine& m, EngineState& state, ScriptObject& mysteries, ScriptObject* film, const ScriptArray& tags, bool notify, bool open); // 82AD3950

    // What there is to do (SHGame.Objectives), each told by an SHGame.SHObjective: functions 360, 364 and 368. Only those that belong to how hard the
    // player wants the game are told of; the others are kept as well.
    void AddObjective(ScriptMachine& m, EngineState& state, ScriptObject& tasks, ScriptObject* objective, bool notify, bool open);                    // 82AC9F48
    void RemoveObjective(ScriptMachine& m, EngineState& state, ScriptObject& tasks, ScriptObject* objective, bool notify);                            // 82ACA0A8
    void SetObjectiveState(ScriptMachine& m, EngineState& state, ScriptObject& tasks, ScriptObject* objective, uint8_t to, bool notify, bool open); // 82ACA228
    void GetFromMap(ScriptMachine& m, EngineState& state, ScriptObject& item);     // the middle of 82B00258: what an SHGame.SHInventory_Map has comes into the diary
    void GetFromMystery(ScriptMachine& m, EngineState& state, ScriptObject& item); // the same of 82B005D8, for an SHGame.SHInventory_Mystery
    void RegisterDiary(ScriptMachine& machine, EngineState& state);

    // SeqAct_AddTip, _AddMystery, _AddNote, _InsertMapToDiary, _SetDiaryEnabled and _Subtitle, by the original's function
    bool ActivateDiaryStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}
