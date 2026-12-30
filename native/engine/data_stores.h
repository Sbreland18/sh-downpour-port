#pragma once
// The stores of values for menus (Engine.UIDataStore), which Engine.DataStoreClient keeps: some for all, some for one player

#include "fields.h"

namespace Native
{
    ScriptObject* FindDataStore(ScriptMachine& m, ScriptObject& client, ScriptName tag, const ScriptObject* player); // 827C88A0: a player's own first
    bool AddDataStore(ScriptMachine& m, ScriptObject& client, ScriptObject* store, ScriptObject* player);            // 827C89E8: whether it is there
    bool RemoveDataStore(ScriptMachine& m, ScriptObject& client, ScriptObject* store);                               // 827C8B78
    void RegisterDataStores(ScriptMachine& machine);
}
