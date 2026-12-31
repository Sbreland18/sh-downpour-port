#pragma once
// What is in a book (SHGame.BookContentBase): the pictures of one that lies around, and the parts of the diary with tips, notes, mysteries, tasks and
// maps. Its records are spread over pages. Films paint the open ones on textures, which are on the book's materials.

#include "fields.h"

#include <string>
#include <vector>

namespace Native
{
    enum class Neighbour : uint8_t { PageBefore, PageAfter, Before, After }; // of a record
    enum class Forget : int32_t { Unseen, All };                             // what is left of a content that nobody looks at

    bool HasSomething(ScriptMachine& m, EngineState& state, ScriptObject& content);                                               // function 288
    int32_t PagesOf(ScriptMachine& m, EngineState& state, ScriptObject& content);                                                 // 300
    int32_t PageOfRecord(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptName record);                         // 320; -1 if it is not there
    std::vector<ScriptName> RecordsOn(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page);                 // 316; all for page -1
    ScriptName RecordBeside(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptName record, Neighbour which);     // 324; none if there is no other
    bool SpreadOverPages(ScriptMachine& m, EngineState& state, ScriptObject& content, bool now);                                  // 304; whether the pages are right after it
    void PaintPages(ScriptMachine& m, EngineState& state, ScriptObject& content);                                                 // 312
    bool MayTurn(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptObject& scenery, const Members& action);      // 284: whether there is a page to turn to
    void ForgetRecords(ScriptMachine& m, ScriptObject& content, Forget what);                                                     // 332
    void ClosePageFilms(ScriptMachine& m, EngineState& state, ScriptObject& content);                                             // 336
    void ClearPages(ScriptMachine& m, ScriptObject& content);                                                                     // 340: the textures with nothing on them
    void ContentAdded(ScriptMachine& m, EngineState& state, ScriptObject& content);                                               // 344
    void ContentRemoved(ScriptMachine& m, EngineState& state, ScriptObject& content);                                             // 348
    void ContentOpens(ScriptMachine& m, EngineState& state, ScriptObject& content);                                               // 352

    bool IsTaskWanted(ScriptMachine& m, EngineState& state, const Members& task); // 82ACB9B8: whether an ObjectiveRecord is for how hard the player wants the game
    void OpenAtPage(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page);                                   // 82AE9930
    void ChooseRecord(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t page);                                 // 82AE6978: one of those that are seen is the active one
    ScriptObject* MakePageFilm(ScriptMachine& m, EngineState& state, ScriptObject& content, int32_t place);                       // 82AE9780
    Members VisiblePage(ScriptMachine& m, ScriptObject& content, int32_t place); // of the three: left, right, and the one that is being turned
}
