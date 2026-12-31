#pragma once
// Books that the player opens (SHGame.BookBase): the diary, and those that lie around. The game's shelf (SHGame.BookCase) has them. An open one is held before
// the camera; see scenery.h for that, and book_contents.h for what is in it.

#include "fields.h"

namespace Native
{
    // ---- One book ----
    // It is closed, open or on the way between these; most of what it does begins an animation, which then tells the pages when to change.
    bool OpenBook(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptName content);                                   // function 316: where something is new, if there is no such content
    void CloseBook(ScriptMachine& m, EngineState& state, ScriptObject& book);                                                      // 320
    bool OpenBookAt(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject* content, ScriptName record, bool now); // 288. `now`: that is what was looked at last
    void AddContent(ScriptMachine& m, EngineState& state, ScriptObject& book, ScriptObject* content);                              // 284
    void HearPages(ScriptMachine& m, EngineState& state, ScriptObject& book, uint8_t step);                                        // 292: the animation is that far
    void TickBook(ScriptMachine& m, EngineState& state, ScriptObject& book, float seconds);                                        // 312
    void PutBookAway(ScriptMachine& m, EngineState& state, ScriptObject& book);                                                    // 300
    void PrepareBook(ScriptMachine& m, EngineState& state, ScriptObject& book);                                                    // 304
    void CleanBook(ScriptMachine& m, EngineState& state, ScriptObject& book, int32_t how);                                         // 296: 1 for nothing left of its pages
    void UpdateBookFilm(ScriptMachine& m, EngineState& state, ScriptObject& book); // 82AE9D98: the film around it shows its tabs and commands anew
    ScriptObject* ActiveContent(ScriptMachine& m, ScriptObject& book);

    bool PagesTurn(const EngineState& state);                  // whether a page action goes on or waits
    bool PagesAreFree(const EngineState& state, int32_t page); // function 328 of the scenery: whether an action can begin now
    int32_t NewPageAction(EngineState& state, PageAction::Kind kind, ScriptObject* content = nullptr, ScriptName record = {}); // its number
    void DropPageAction(EngineState& state, int32_t page);

    // ---- The shelf ----
    ScriptObject* ShelfOf(ScriptMachine& m, EngineState& state); // 82AE83D0
    void CleanShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf);                                                    // 288
    void ClearShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf);                                                    // 292: no book is left
    void TellOnce(ScriptMachine& m, ScriptObject& sender, const char16_t* variable, ScriptObject& book); // 82344120: a delegate hears of a book (or of the bag), and then nothing more
    void TickShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf, float seconds);                                      // 296
    ScriptObject* FindBook(ScriptMachine& m, ScriptObject& shelf, ScriptName name);                                                // 304: also the open one, if it is not on the shelf
    bool HasBook(ScriptMachine& m, ScriptObject& shelf, ScriptName name);                                                          // 308
    bool AskForBook(ScriptMachine& m, EngineState& state, ScriptObject& shelf, ScriptObject* book, ScriptName content);            // 82AE88A8: it opens with the next frame
    void CloseOnShelf(ScriptMachine& m, EngineState& state, ScriptObject& shelf, ScriptObject* book);                              // 82AE8B48
    bool InsertBook(ScriptMachine& m, ScriptObject& shelf, ScriptObject* book, bool replace);                                      // 320
    void ForbidBook(ScriptMachine& m, ScriptObject& shelf, ScriptName name, bool forbidden);                                       // 324
    void RemoveBook(ScriptMachine& m, EngineState& state, ScriptObject& shelf, ScriptName name);                                   // 328
    // The player is somebody else from now on: 82AE8EF0
    void PutBooksAway(ScriptMachine& m, EngineState& state, ScriptObject& shelf);
    void PrepareBooks(ScriptMachine& m, EngineState& state, ScriptObject& shelf);

    void RegisterBooks(ScriptMachine& machine, EngineState& state);
}
