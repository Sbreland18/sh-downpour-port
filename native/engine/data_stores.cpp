#include "data_stores.h"

#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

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

    namespace
    {
        enum FieldType : uint8_t { kValue = 0, kProvider = 1, kRange = 2, kNetId = 3, kList = 4, kProviders = 5 }; // Engine.UIRoot.EUIDataProviderFieldType

        // The variables of what a provider tells about which the interface may show, 827D2408
        std::vector<const ObjectVariable*> Shown(const ScriptObject& source)
        {
            constexpr uint64_t kDataBinding = 0x40000000;
            std::vector<const ObjectVariable*> all;
            for (const ObjectType* type = source.type; type; type = type->parent)
                for (const ObjectVariable& v : type->variables)
                    if (v.flags & kDataBinding)
                        all.push_back(&v);
            return all;
        }

        FieldType TypeOfStructure(ScriptMachine& m, const ObjectVariable& v)
        {
            for (const ObjectType* type = v.structure; type; type = type->parent)
                if (const std::u16string name = m.Program().Path(type->id); name == u"Engine.UIRoot.UIRangeData")
                    return kRange;
                else if (name == u"Engine.OnlineSubsystem.UniqueNetId")
                    return kNetId;
            return kValue;
        }

        // Function 336, 827D22C8: whether it is one that the provider can write as a text
        bool IsPlain(ScriptMachine& m, ScriptObject& provider, const ObjectVariable& v)
        {
            static constexpr const char16_t* kKinds[] = { u"Byte", u"Int", u"Bool", u"Float", u"Object", u"Component", u"Class", u"Interface", u"Name", u"Str", u"Array", u"Map", u"Struct", u"Delegate" };
            const std::u16string kind = kKinds[size_t(v.type)] + std::u16string(u"Property");
            const ScriptArray& left_out = Field<ScriptArray>(m, provider, u"ComplexPropertyTypes");
            if (std::ranges::none_of(In(left_out), [&](const ScriptObject* cls) { return cls && cls->path.ends_with(u'.' + kind); }))
                return true;
            if (v.type == VariableType::Structure)
                if (const std::u16string name = m.Program().Path(v.structure->id); name.ends_with(u".UIRangeData") || name.ends_with(u".UniqueNetId"))
                    return true;
            if (Field<ScriptDelegate>(m, provider, u"__CanSupportComplexPropertyType__Delegate").function != ScriptName{})
                throw NotWritten("somebody who says which variables the interface can show");
            return false;
        }

        // 827C9AA0: what a field of a provider is, by its name
        std::optional<FieldType> TypeOfField(ScriptMachine& m, ScriptObject& provider, const std::u16string& field)
        {
            if (!Is(m, provider, u"Engine.UIDynamicDataProvider"))
                throw NotWritten("the fields of other providers for the interface");
            const std::u16string name = field.substr(0, field.find(u';')); // function 284, 827C9DC0: without a place in a list
            const auto look = [&](ScriptObject& from, bool lists) -> std::optional<FieldType> {
                ScriptObject* const source = m.Use(Field<ScriptObject*>(m, from, u"DataSource"));
                if (!source)
                    return {};
                for (const ObjectVariable* const v : Shown(*source))
                {
                    if (Folded(m.World().Names().Text(v->name)) != Folded(name) || (!lists && !IsPlain(m, from, *v)))
                        continue;
                    if (!lists) // 827D6248
                        return v->type == VariableType::Array ? kList : v->type == VariableType::Structure ? TypeOfStructure(m, *v) : kValue;
                    // 827D65A0
                    const bool many = v->count > 1 || v->type == VariableType::Array;
                    const ObjectVariable& one = v->count <= 1 && v->type == VariableType::Array ? *v->element : *v;
                    if (one.type == VariableType::Object || one.type == VariableType::Component || one.type == VariableType::Class)
                    {
                        const auto* const d = std::get_if<VariableDefinition>(&m.Program().Get(one.id).what);
                        const DefinitionId cls = d ? m.Program().Resolve(one.id.package, d->detail) : DefinitionId{};
                        return !cls || !m.Program().IsA(cls, m.Program().Find(u"Engine.UIDataProvider")) ? kValue : many ? kProviders : kProvider;
                    }
                    return many ? kList : one.type == VariableType::Structure ? TypeOfStructure(m, one) : kValue;
                }
                return {};
            };
            // Function 304, 827D8638: the player's own provider tells what is told about any player
            ScriptObject* const of_player = Is(m, provider, u"Engine.PlayerOwnerDataProvider") ? m.Use(Field<ScriptObject*>(m, provider, u"PlayerData")) : nullptr;
            if (const std::optional<FieldType> plain = look(of_player ? *of_player : provider, false))
                return plain;
            return look(provider, true);
        }
    }

    void RegisterDataStores(ScriptMachine& machine)
    {
        machine.Register(u"Engine.UIDataProvider.GetProviderFieldType", [](NativeCall& call) { // 82536A58
            const std::optional<FieldType> is = TypeOfField(call.machine, *call.self, call.Get<std::u16string>(0));
            if (is)
                call.Get<uint8_t>(1) = *is;
            call.Return(is.has_value());
        });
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
