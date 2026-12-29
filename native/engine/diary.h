#pragma once
// The player's diary: the tips, notes, mysteries and maps in it, and the steps of event graphs that add to it (SHGame.BookCase and its books).

#include "fields.h"

namespace Native
{
    ScriptObject* DiaryPart(ScriptMachine& m, EngineState& state, const char16_t* name, const char16_t* kind); // 82AD1D28, 82AD2D90: null if there is none

    // Functions 360 of the parts. `notify`: the screen says so; `open`: the diary opens there.
    void AddTip(ScriptMachine& m, EngineState& state, ScriptObject& tips, ScriptName brief, ScriptName full, bool notify, bool open);                                  // 82AD24C0
    void AddNote(ScriptMachine& m, EngineState& state, ScriptObject& notes, ScriptName note, bool notify, bool open);                                                  // 82AC82B8
    void AddMystery(ScriptMachine& m, EngineState& state, ScriptObject& mysteries, ScriptObject* film, const ScriptArray& tags, bool notify, bool open); // 82AD3950

    // The player is somebody else from now on. What the books look like in their hands is taken from the one before, and the one after has it.
    // 82AE8EF0 with 82ABA918 and 82ABA7E0
    void PutBooksAway(ScriptMachine& m, EngineState& state, ScriptObject& shelf);
    void PrepareBooks(ScriptMachine& m, EngineState& state, ScriptObject& shelf);

    // SeqAct_AddTip, _AddMystery, _AddNote, _InsertMapToDiary, _SetDiaryEnabled and _Subtitle, by the original's function
    bool ActivateDiaryStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function);
}
