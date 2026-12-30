#include "data_stores.h"

#include "sequences.h"

#include <algorithm>
#include <optional>
#include <span>

namespace Native
{
    using namespace Steps;

    namespace
    {
        std::span<ScriptObject*> In(const ScriptArray& stores) { return { reinterpret_cast<ScriptObject**>(stores.data), size_t(stores.count) }; }

        ScriptName TagOf(ScriptMachine& m, ScriptObject* store) // function 356: 827C4690, 827C5030
        {
            if (!store)
                throw ScriptError("an empty place among the data stores");
            return Is(m, *m.Use(store), u"Engine.UIDataStore_Images") ? m.NameFrom(u"Images") : Field<ScriptName>(m, *store, u"Tag");
        }

        ScriptObject* Named(ScriptMachine& m, const ScriptArray& stores, ScriptName tag)
        {
            for (ScriptObject* const store : In(stores))
                if (TagOf(m, store) == tag)
                    return store;
            return nullptr;
        }

        std::optional<Members> GroupOf(ScriptMachine& m, ScriptObject& client, const ScriptObject* player) // 827C8D80
        {
            const ScriptArray& all = Field<ScriptArray>(m, client, u"PlayerDataStores");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, client, u"PlayerDataStores", all, i); one.Get<ScriptObject*>(u"PlayerOwner") == player)
                    return one;
            return {};
        }

        bool TakeOut(const ObjectVariable& element, ScriptArray& stores, const ScriptObject* store)
        {
            const std::span<ScriptObject*> all = In(stores);
            const auto it = std::ranges::find(all, store);
            if (it == all.end())
                return false;
            RemoveFromArray(element, stores, int32_t(it - all.begin()), 1);
            return true;
        }

        void PutIn(const ObjectVariable& element, ScriptArray& stores, ScriptObject* store)
        {
            InsertInArray(element, stores, stores.count, 1);
            In(stores).back() = store;
        }
    }

    ScriptObject* FindDataStore(ScriptMachine& m, ScriptObject& client, ScriptName tag, const ScriptObject* player)
    {
        if (tag == ScriptName{})
            return nullptr;
        if (player)
            if (const auto own = GroupOf(m, client, player))
                if (ScriptObject* const store = Named(m, own->Get<ScriptArray>(u"DataStores"), tag))
                    return store;
        return Named(m, Field<ScriptArray>(m, client, u"GlobalDataStores"), tag);
    }

    bool AddDataStore(ScriptMachine& m, ScriptObject& client, ScriptObject* store, ScriptObject* player)
    {
        if (!store)
            return false;
        const ScriptName tag = TagOf(m, store);
        if (player && !GroupOf(m, client, player))
        {
            ScriptArray& all = Field<ScriptArray>(m, client, u"PlayerDataStores");
            InsertInArray(ElementOf(m, client, u"PlayerDataStores"), all, all.count, 1);
            InList(m, client, u"PlayerDataStores", all, all.count - 1).Get<ScriptObject*>(u"PlayerOwner") = player;
        }
        const auto own = player ? GroupOf(m, client, player) : std::nullopt;
        ScriptArray& stores = own ? own->Get<ScriptArray>(u"DataStores") : Field<ScriptArray>(m, client, u"GlobalDataStores");
        const std::span<ScriptObject*> there = In(stores), of_all = In(Field<ScriptArray>(m, client, u"GlobalDataStores"));
        if (std::ranges::find(there, store) != there.end() || std::ranges::find(of_all, store) != of_all.end())
            return true;
        if (tag == ScriptName{} || FindDataStore(m, client, tag, player))
            return false;
        PutIn(own ? own->ElementOf(u"DataStores") : ElementOf(m, client, u"GlobalDataStores"), stores, store);
        // Functions 348 with more to do: 827CD3E8, 827DFC60 and 827DC638
        for (const char16_t* const more : { u"Engine.UIDataStore_GameResource", u"Engine.UIDataStore_MenuItems", u"Engine.UIDataStore_OnlinePlayerData" })
            if (Is(m, *store, more))
                throw NotWritten("a store that looks for its values when it is added");
        m.Event(*store, u"Registered", player);                         // 827CA400
        return true;
    }

    bool RemoveDataStore(ScriptMachine& m, ScriptObject& client, ScriptObject* store)
    {
        if (!store)
            return false;
        if (TakeOut(ElementOf(m, client, u"GlobalDataStores"), Field<ScriptArray>(m, client, u"GlobalDataStores"), store))
        {
            m.Event(*m.Use(store), u"Unregistered", static_cast<ScriptObject*>(nullptr)); // function 352, 827CA468
            return true;
        }
        ScriptArray& all = Field<ScriptArray>(m, client, u"PlayerDataStores");
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, client, u"PlayerDataStores", all, i);
            ScriptObject* const player = one.Get<ScriptObject*>(u"PlayerOwner");
            if (!TakeOut(one.ElementOf(u"DataStores"), one.Get<ScriptArray>(u"DataStores"), store))
                continue;
            m.Event(*m.Use(store), u"Unregistered", player);
            if (!one.Get<ScriptArray>(u"DataStores").count)
                RemoveFromArray(ElementOf(m, client, u"PlayerDataStores"), all, i, 1);
            break;
        }
        return true;
    }

    void RegisterDataStores(ScriptMachine& machine)
    {
        const auto client = [&](const char16_t* name, auto body) { machine.Register(std::u16string(u"Engine.DataStoreClient.") + name, body); };
        client(u"FindDataStore", [](NativeCall& call) { call.Return(FindDataStore(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<ScriptObject*>(1))); });     // 82535578
        client(u"RegisterDataStore", [](NativeCall& call) { call.Return(AddDataStore(call.machine, *call.self, call.Get<ScriptObject*>(0), call.Get<ScriptObject*>(1))); }); // 825356B0
        client(u"UnregisterDataStore", [](NativeCall& call) { call.Return(RemoveDataStore(call.machine, *call.self, call.Get<ScriptObject*>(0))); });                     // 82535768
        client(u"FindPlayerDataStoreIndex", [](NativeCall& call) {                                                                                                     // 825357E0
            const ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, u"PlayerDataStores");
            int32_t found = -1;
            for (int32_t i = 0; i < all.count && found < 0; i++)
                if (InList(call.machine, *call.self, u"PlayerDataStores", all, i).Get<ScriptObject*>(u"PlayerOwner") == call.Get<ScriptObject*>(0))
                    found = i;
            call.Return(found);
        });
        const auto provider = [&](const char16_t* name, auto body) { machine.Register(std::u16string(u"Engine.UIDynamicDataProvider.") + name, body); };
        provider(u"BindProviderInstance", [](NativeCall& call) { // 8253BF18, 827D5B38
            ScriptMachine& m = call.machine;
            ScriptObject* const source = m.Use(call.Get<ScriptObject*>(0));
            ScriptObject* const cls = Field<ScriptObject*>(m, *call.self, u"DataClass");
            if (!source || (cls && !m.Program().IsA(source->type->id, cls->stored)))
                return call.Return(false);
            Field<ScriptObject*>(m, *call.self, u"DataSource") = source;
            m.Event(*call.self, u"ProviderInstanceBound", source);
            call.Return(true);
        });
        provider(u"UnbindProviderInstance", [](NativeCall& call) { // 8253BF90
            if (ScriptObject* const source = Field<ScriptObject*>(call.machine, *call.self, u"DataSource"))
            {
                Field<ScriptObject*>(call.machine, *call.self, u"DataSource") = nullptr;
                call.machine.Event(*call.self, u"ProviderInstanceUnbound", source);
            }
            call.Return(true);
        });
    }
}
