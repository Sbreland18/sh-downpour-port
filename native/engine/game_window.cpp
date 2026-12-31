#include "game_window.h"

#include "character_parts.h"
#include "data_stores.h"
#include "engine.h"
#include "interface_films.h"
#include "saving.h"
#include "sequences.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint64_t kForNow = uint64_t(1) << 46; // among an object's flags: it is never stored

        ScriptObject& Needed(ScriptObject* o, const char* what) { return o ? *o : throw ScriptError(what); }
        ScriptObject& Make(ScriptMachine& m, const std::u16string& cls, ScriptObject* outer, const std::u16string& name = {}, uint64_t flags = 0)
        {
            const DefinitionId id = m.Program().Find(cls);
            return Needed(id ? m.MakeObject(id, outer, name, nullptr, flags) : nullptr, "something of the window can't be made");
        }

        void SortAliases(ScriptMachine& m, ScriptObject& store) // 827E50A8
        {
            ScriptArray& all = Field<ScriptArray>(m, store, u"InputAliases");
            const int32_t count = all.count;
            std::vector<std::pair<std::u16string, int32_t>> order; // 82A410F0: letters are the same, large or small
            for (int32_t i = 0; i < count; i++)
            {
                std::u16string name = m.World().Names().Text(InList(m, store, u"InputAliases", all, i).Get<ScriptName>(u"AliasName"));
                std::ranges::transform(name, name.begin(), [](char16_t c) { return c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c; });
                order.emplace_back(std::move(name), i);
            }
            std::ranges::sort(order);
            InsertInArray(ElementOf(m, store, u"InputAliases"), all, count, count);
            for (int32_t i = 0; i < count; i++)
            {
                const Members from = InList(m, store, u"InputAliases", all, order[size_t(i)].second), to = InList(m, store, u"InputAliases", all, count + i);
                CopyValues(to.Type(), to.Data(), from.Data());
            }
            RemoveFromArray(ElementOf(m, store, u"InputAliases"), all, 0, count);
        }

        // 827C87F8: a store of the client's, ready for use
        ScriptObject* CreateDataStore(ScriptMachine& m, ScriptObject& client, DefinitionId cls)
        {
            if (!cls || !m.Program().IsA(cls, m.Program().Find(u"Engine.UIDataStore")))
                return nullptr;
            ScriptObject& store = Needed(m.MakeObject(cls, &client, {}, nullptr), "a store of values can't be made");
            // Function 344. That of Engine.UIDataStore_InputAlias, 827CBFB0, puts its aliases in the order of their names, and makes a table for finding them, which says nothing new.
            if (Is(m, store, u"Engine.UIDataStore_InputAlias"))
                SortAliases(m, store);
            // That of Engine.UIDataStore_Strings, 827CA5D0, does nothing in the game itself (lwz r11,4076(r11) / bne).
            for (const char16_t* const more : { u"Engine.UIDataStore_OnlineGameSearch", u"Engine.UIDataStore_OnlineGameSettings", u"Engine.UIDataStore_OnlinePlayerData", u"Engine.UIDataStore_OnlineStats",
                     u"Engine.UIDataStore_SessionSettings" })
                if (Is(m, store, more))
                    throw NotWritten("a store of values that is about a game with others");
            if (Is(m, store, u"Engine.UIDataStore_Registry")) // 827CB7A8
            {
                ScriptObject*& provider = Field<ScriptObject*>(m, store, u"RegistryDataProvider");
                if (!provider)
                    provider = &Make(m, u"Engine.UIDynamicFieldProvider", &store, u"UIRegistryDataProvider");
                if (Field<ScriptArray>(m, *provider, u"PersistentDataFields").count > 0) // 827D6B28
                    throw NotWritten("values that the settings keep for menus");
            }
            return &store;
        }

        void BeginDataStores(ScriptMachine& m, ScriptObject& client) // 827C8620
        {
            const auto each = [&](const char16_t* list, const auto& use) {
                for (int32_t i = 0; i < Field<ScriptArray>(m, client, list).count; i++)
                    if (const DefinitionId cls = m.Program().Find(reinterpret_cast<const std::u16string*>(Field<ScriptArray>(m, client, list).data)[i]))
                        use(cls);
            };
            each(u"GlobalDataStoreClasses", [&](DefinitionId cls) {
                ScriptObject* const store = CreateDataStore(m, client, cls);
                if (!store)
                    return;
                const ScriptName tag = Field<ScriptName>(m, *store, u"Tag");
                if (tag == ScriptName{} || FindDataStore(m, client, tag, nullptr))
                    return;
                Append(m, client, u"GlobalDataStores", store);
                // 827CC6C0: Engine.UIDataStore_GameResource lists the kinds of games between which players choose, as the engine's own example has them, in
                // ListElementProviders, a table that no script can read. Nothing in this title looks there, so it stays empty here.
                m.Event(*store, u"Registered", static_cast<ScriptObject*>(nullptr)); // 827CA400
            });
            each(u"PlayerDataStoreClassNames", [&](DefinitionId cls) { Append(m, client, u"PlayerDataStoreClasses", Persons::ClassObject(m, cls)); });
        }

        void BeginInterface(ScriptMachine& m, EngineState& state, ScriptObject& layer) // 827C7738; the events 46 and 51 are about windows that change their size
        {
            for (const char16_t* const key : { u"LeftMouseButton", u"RightMouseButton", u"MiddleMouseButton", u"ThumbMouseButton", u"ThumbMouseButton2" })
            {
                ScriptArray& keys = Field<ScriptArray>(m, layer, u"SupportedDoubleClickKeys"); // 82308DC8: even one that is there already
                InsertInArray(ElementOf(m, layer, u"SupportedDoubleClickKeys"), keys, keys.count, 1);
                reinterpret_cast<ScriptName*>(keys.data)[keys.count - 1] = m.NameFrom(key);
            }
            // Its table of keys that stand for an axis is made here from the defaults of Engine.UIInputConfiguration, where it can be read as well.
            ScriptObject*& stores = Field<ScriptObject*>(m, layer, u"DataStoreManager"); // 827C7510
            if (stores)
                return;
            const ScriptObject& cls = Needed(Field<ScriptObject*>(m, Needed(state.engine, "no engine"), u"DataStoreClientClass"), "an engine without a kind of stores");
            stores = &Needed(m.MakeObject(cls.stored, state.transient, {}, nullptr, kForNow), "the stores of values can't be made");
            KeepObject(m, stores, true);
            BeginDataStores(m, *stores);
        }

        // 8269D700: all effects of a player's chains one after the other, but only one that mixes everything
        void JoinChains(ScriptMachine& m, EngineState& state, ScriptObject& player)
        {
            ScriptObject*& whole = Field<ScriptObject*>(m, player, u"PlayerPostProcess");
            whole = nullptr;
            const auto chain = [&](int32_t i) { return At(Field<ScriptArray>(m, player, u"PlayerPostProcessChains"), i); };
            const int32_t count = Field<ScriptArray>(m, player, u"PlayerPostProcessChains").count;
            if (count == 0)
                return;
            whole = &Make(m, u"Engine.PostProcessChain", state.transient);
            bool mixes = false;
            for (int32_t i = 0; i < count; i++)
                for (int32_t k = 0; chain(i) && k < Field<ScriptArray>(m, *chain(i), u"Effects").count; k++)
                {
                    ScriptObject* const effect = At(Field<ScriptArray>(m, *chain(i), u"Effects"), k);
                    if (!effect)
                        continue;
                    const bool is_mixer = Is(m, *effect, u"Engine.UberPostProcessEffect");
                    if (!is_mixer || !mixes)
                        Append(m, *whole, u"Effects", effect);
                    mixes |= is_mixer;
                }
        }

        void PlayerComes(ScriptMachine& m, EngineState& state, ScriptObject& player) // 8269CD28; the rest of it is the renderer's
        {
            ScriptObject* const usual = state.engine ? Field<ScriptObject*>(m, *state.engine, u"DefaultPostProcess") : nullptr;
            if (Field<ScriptObject*>(m, player, u"PlayerPostProcess") || !usual) // 8269D4A8
                return;
            constexpr uint64_t kStaysByItself = uint64_t(1) << 51; // li r6,-2 / rldicr r6,r6,51,63
            Append(m, player, u"PlayerPostProcessChains", &m.DuplicateObject(*m.Use(usual), state.transient, kStaysByItself));
            JoinChains(m, state, player);
        }

        void CreatePictures(ScriptMachine& m, EngineState& state, ScriptObject& window, ScriptObject* player) // 82A54D18
        {
            ScriptObject*& pictures = Field<ScriptObject*>(m, window, u"PostProcessManager");
            if (pictures)
                return;
            pictures = &Make(m, Field<std::u16string>(m, window, u"PostProcessManagerClassName"), &window, {}, kForNow);
            ScriptObject &made = *pictures, &whose = Needed(player, "effects on the picture of nobody"); // 82A0F9E8
            Field<ScriptObject*>(m, made, u"LocalPlayer") = &whose;
            Field<uint8_t>(m, made, u"PprType") = 0, Field<int32_t>(m, made, u"GlobalPostProcessPosition") = -1;
            if (!Field<ScriptObject*>(m, whose, u"PlayerPostProcess"))
                return;
            ResizeArray(ElementOf(m, whose, u"PlayerPostProcessChains"), Field<ScriptArray>(m, whose, u"PlayerPostProcessChains"), 0); // 8269D668
            ScriptObject& chain = Make(m, u"Engine.PostProcessChain", state.transient);
            Field<ScriptObject*>(m, whose, u"PlayerPostProcess") = &chain;
            Append(m, chain, u"Effects", &Make(m, u"OurEngine.OurUberPostProcessEffect", state.transient));
        }
    }

    void RegisterWindow(ScriptMachine& machine, EngineState& state)
    {
        machine.construct = [&m = machine, &state, before = std::move(machine.construct), player = machine.Program().Find(u"Engine.LocalPlayer")](ScriptObject& made) {
            if (before)
                before(made);
            if (player && m.Program().IsA(made.type->id, player))
                PlayerComes(m, state, made);
        };
        machine.Register(u"Engine.Interaction.Init", [&state](NativeCall& call) { // function 284
            if (Is(call.machine, *call.self, u"Engine.UIInteraction"))
                BeginInterface(call.machine, state, *call.self);
            // VERIFIED_NOOP: 8298B948, that of GFxUI.GFxInteraction, makes the player of films, which is there already; 82A0BD40, that of all others, is only "blr"
        });
        // The window has one layer of the title's own, that of its films
        machine.Register(u"Engine.GameViewportClient.GetNumCustomInteractions", [](NativeCall& call) { // 82595328
            call.Return(int32_t(1)); // function 288, 82A84CA8: li r3,1
        });
        for (const char16_t* const cls : { u"Engine.GameViewportClient", u"OurGameGFx.OurGFxGameViewportClient" })
            machine.Register(cls + std::u16string(u".GetCustomInteractionClass"), [](NativeCall& call) { // 825A33B0
                ScriptMachine& m = call.machine;
                call.Return(Is(m, *call.self, u"OurGameGFx.OurGFxGameViewportClient") ? Field<ScriptObject*>(m, *call.self, u"GFxInteractionClass")
                                                                                         : Persons::ClassObject(m, m.Program().Find(u"GFxUI.GFxInteraction"))); // function 292, 831880D8 and 82698548
            });
        machine.Register(u"Engine.GameViewportClient.SetCustomInteractionObject", [&state](NativeCall& call) { // function 296, 82698550
            if (ScriptObject* const layer = call.Get<ScriptObject*>(0); layer && Is(call.machine, *layer, u"GFxUI.GFxInteraction"))
                FilmsOf(state).interaction = layer;
        });
        machine.Register(u"GFxUI.GFxInteraction.NotifyPlayerAdded", [&state](NativeCall& call) { FilmsOf(state).focused.emplace_back(), FocusFilms(call.machine, state); }); // function 312, 8298BB78
        machine.Register(u"OurGameGFx.OurGFxGameViewportClient.CreateGuiManager", [](NativeCall& call) { // 82A33EA0
            ScriptMachine& m = call.machine;
            ScriptObject*& manager = Field<ScriptObject*>(m, *call.self, u"GuiManager");
            if (manager)
                return;
            manager = &Make(m, Field<std::u16string>(m, *call.self, u"GuiManagerClassName"), call.self, {}, kForNow);
            if (ScriptObject*& player = Field<ScriptObject*>(m, *manager, u"LocalPlayer"); !player) // function 312, 82A39398
                player = call.Get<ScriptObject*>(0);
        });
        machine.Register(u"OurGameFramework.OurGameViewportClient.CreatePostProcessManager", [&state](NativeCall& call) { CreatePictures(call.machine, state, *call.self, call.Get<ScriptObject*>(0)); });
        machine.Register(u"Engine.DataStoreClient.CreateDataStore", [](NativeCall& call) { // 82535638
            const ScriptObject* const cls = call.Get<ScriptObject*>(0);
            call.Return(CreateDataStore(call.machine, *call.self, cls ? cls->stored : DefinitionId{}));
        });
    }
}
