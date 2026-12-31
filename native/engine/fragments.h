#pragma once
// The stock of pieces that fly off things which shatter (Engine.FractureManager). A level gets all of them when it begins; the game itself has
// nothing that shatters, so that they stay in the stock.

#include "fields.h"

namespace Native
{
    void MakeFragments(ScriptMachine& m, EngineState& state, ScriptObject& stock);                 // 825BEB00
    void PutFragmentBack(ScriptMachine& m, EngineState& state, ScriptObject& piece, bool to_stock); // 825BDF60: it rests, and nobody sees it
    void RegisterFragments(ScriptMachine& machine, EngineState& state);
}
