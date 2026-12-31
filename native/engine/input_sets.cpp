#include "input_sets.h"

#include "input_rules.h"
#include "key_settings.h"
#include "player_keys.h"
#include "sequences.h"

#include <algorithm>
#include <vector>

namespace Native
{
    using Steps::As, Steps::At, Steps::Is;

    namespace
    {
        bool IsNone(ScriptName name) { return name == ScriptName{}; }

        // 82A4C978: the game's kind of input
        ScriptObject* InputOf(ScriptMachine& m, ScriptObject* input) { return As(m, input, u"OurGameInput.OurPlayerInput"); }
        ScriptObject* InputOfController(ScriptMachine& m, ScriptObject& controller) { return InputOf(m, Field<ScriptObject*>(m, controller, u"PlayerInput")); }

        // 82A43090
        ScriptObject* LayerNamed(ScriptMachine& m, ScriptObject& layers, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, layers, u"Layers");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* layer = At(all, i); Field<ScriptName>(m, *layer, u"Name") == name)
                    return layer;
            return nullptr;
        }
        ScriptObject* LayerOf(ScriptMachine& m, ScriptObject* input, ScriptName name)
        {
            if (!input)
                return nullptr;
            ScriptObject* layers = Field<ScriptObject*>(m, *input, u"Layers");
            if (!layers)
                throw ScriptError("a player's input without layers");
            return LayerNamed(m, *layers, name);
        }

        bool IsOn(ScriptMachine& m, ScriptObject& layer) { return Field<ScriptArray>(m, layer, u"Disablers").count <= 0; }

        // 82A422A8
        void HasChanged(ScriptMachine& m, ScriptObject& layer)
        {
            ScriptObject* const layers = Field<ScriptObject*>(m, layer, u"Outer");
            if (!layers)
                throw ScriptError("an input layer on its own");
            if (ScriptObject* input = InputOf(m, Field<ScriptObject*>(m, *layers, u"Outer")))
                Field<bool>(m, *input, u"bIsDirty") = true;
            Field<bool>(m, layer, u"bIsDirty") = true;
        }

        void CopySet(const Members& to, const Members& from)
        {
            if (to.Data() != from.Data())
                CopyValues(to.Type(), to.Data(), from.Data());
        }

        // 82A42600; the original gives an empty set where there is none
        int32_t SetNamed(ScriptMachine& m, ScriptObject& layer, ScriptName name)
        {
            const ScriptArray& sets = Field<ScriptArray>(m, layer, u"CommandSets");
            for (int32_t i = 0; i < sets.count; i++)
                if (InList(m, layer, u"CommandSets", sets, i).Get<ScriptName>(u"Name") == name)
                    return i;
            return -1;
        }
        Members SetAt(ScriptMachine& m, ScriptObject& layer, int32_t i) { return InList(m, layer, u"CommandSets", Field<ScriptArray>(m, layer, u"CommandSets"), i); }

        void Clear(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

        // Function 300, 82A42E00: a layer takes another set
        bool TakeSet(ScriptMachine& m, ScriptObject& layer, ScriptName name)
        {
            const int32_t i = SetNamed(m, layer, name);
            if (i < 0 || IsNone(name))
                return false;
            Field<ScriptName>(m, layer, u"PendingActiveCommandSet") = name;
            if (Inside(m, layer, u"ActiveCommandSet").Get<ScriptName>(u"Name") != name)
                HasChanged(m, layer);
            return true;
        }

        // 82A43C58: and it is on the controller's pile
        bool PushSet(ScriptMachine& m, ScriptObject& controller, ScriptObject& layer, ScriptName name)
        {
            if (!TakeSet(m, layer, name))
            {
                m.Warn("an input layer without that set of commands");
                return false;
            }
            ScriptArray& pile = Field<ScriptArray>(m, controller, u"GameLayerCommandSetStack");
            InsertInArray(ElementOf(m, controller, u"GameLayerCommandSetStack"), pile, pile.count, 1);
            reinterpret_cast<ScriptName*>(pile.data)[pile.count - 1] = name;
            return true;
        }

        // Function 344, 82A427D8: the set that was asked for, or the layer's usual one, or its first
        void ChooseSet(ScriptMachine& m, ScriptObject& layer)
        {
            const Members active = Inside(m, layer, u"ActiveCommandSet");
            const auto take = [&](ScriptName name) {
                if (const int32_t i = SetNamed(m, layer, name); i >= 0)
                    CopySet(active, SetAt(m, layer, i));
                else
                {
                    DestroyValues(active.Type(), active.Data());
                    ConstructValues(active.Type(), active.Data());
                }
            };
            ScriptName& asked = Field<ScriptName>(m, layer, u"PendingActiveCommandSet");
            if (!IsNone(asked))
                take(asked);
            if (IsNone(active.Get<ScriptName>(u"Name")))
                take(Field<ScriptName>(m, layer, u"DefaultCommandSetName"));
            if (IsNone(active.Get<ScriptName>(u"Name")) && Field<ScriptArray>(m, layer, u"CommandSets").count > 0)
                CopySet(active, SetAt(m, layer, 0));
            asked = ScriptName{};
        }

        // Function 352, 82A42940: a set's keys, in place of those that are the same
        void AddKeys(ScriptMachine& m, ScriptObject& layer, const Members& set)
        {
            const ObjectVariable& element = ElementOf(m, layer, u"Bindings");
            const ScriptArray& more = set.Get<ScriptArray>(u"Bindings");
            ScriptArray& keys = Field<ScriptArray>(m, layer, u"Bindings");
            for (int32_t i = 0; i < more.count; i++)
            {
                const Members key(m, *element.structure, more.data + size_t(i) * element.element_size);
                if (key.Get<bool>(u"bForDebugOnly"))
                    continue;
                int32_t at = 0;
                const auto same = [&](const Members& other) {
                    return key.Get<ScriptName>(u"Name") == other.Get<ScriptName>(u"Name") && key.Get<bool>(u"Control") == other.Get<bool>(u"Control") && key.Get<bool>(u"Shift") == other.Get<bool>(u"Shift")
                        && key.Get<bool>(u"Alt") == other.Get<bool>(u"Alt");
                };
                while (at < keys.count && !same(InList(m, layer, u"Bindings", keys, at)))
                    at++;
                if (at == keys.count)
                    InsertInArray(element, keys, at, 1);
                CopyValue(element, keys.data + size_t(at) * element.element_size, key.Data());
            }
        }
        // Function 348, 82A428B8: after those of the set that it builds on
        void AddSet(ScriptMachine& m, ScriptObject& layer, const Members& set, int depth = 0)
        {
            if (IsNone(set.Get<ScriptName>(u"Name")))
                return;
            if (depth > 100)
                throw ScriptError("sets of commands that build on each other in a circle");
            if (const ScriptName base = set.Get<ScriptName>(u"Base"); !IsNone(base))
                if (const int32_t i = SetNamed(m, layer, base); i >= 0)
                    AddSet(m, layer, SetAt(m, layer, i), depth + 1);
            AddKeys(m, layer, set);
        }

        // Function 356, 82A47548: every event that one of the rules waits for, once
        void GatherEvents(ScriptMachine& m, ScriptObject& layer)
        {
            Clear(m, layer, u"AggregatedAcceptableEvents");
            const ObjectVariable& element = ElementOf(m, layer, u"AggregatedAcceptableEvents");
            ScriptArray& all = Field<ScriptArray>(m, layer, u"AggregatedAcceptableEvents");
            const ScriptArray& rules = Field<ScriptArray>(m, layer, u"Rules");
            for (int32_t i = 0; i < rules.count; i++)
                if (ScriptObject* rule = m.Use(At(rules, i)))
                {
                    const ScriptArray& events = Field<ScriptArray>(m, *rule, u"AcceptableEvents");
                    for (int32_t k = 0; k < events.count; k++)
                        if (std::find(all.data, all.data + all.count, events.data[k]) == all.data + all.count)
                        {
                            InsertInArray(element, all, all.count, 1);
                            all.data[all.count - 1] = events.data[k];
                        }
                }
        }

        // Tells everybody in a list of delegates about an object.
        void Tell(ScriptMachine& m, ScriptObject& layer, const char16_t* list, ScriptObject& about)
        {
            const ScriptArray& all = Field<ScriptArray>(m, layer, list);
            for (int32_t i = 0, count = all.count; i < count; i++)
            {
                const ScriptDelegate one = reinterpret_cast<const ScriptDelegate*>(all.data)[i];
                if (IsNone(one.function) || !one.object || IsLeaving(m, *m.Use(one.object)))
                    continue;
                const ScriptFunction* const f = m.FindFunction(*one.object, one.function);
                if (!f || f->parameters.empty())
                    throw ScriptError("something to call that is not there");
                m.Event(*one.object, *f, [&](std::byte* values) { *reinterpret_cast<ScriptObject**>(values + f->parameters[0]->offset) = &about; });
            }
        }

        // Function 312, 82A42300 and, with rules, 82A47370
        void RenewLayer(ScriptMachine& m, ScriptObject& layer)
        {
            Clear(m, layer, u"Bindings");
            const bool on = Field<bool>(m, layer, u"bEnabled") = IsOn(m, layer);
            Field<uint8_t>(m, layer, u"Opacity") = Field<uint8_t>(m, layer, u"PendingOpacity");
            Field<int32_t>(m, layer, u"Order") = Field<int32_t>(m, layer, u"PendingOrder");
            ChooseSet(m, layer);
            AddSet(m, layer, Inside(m, layer, u"ActiveCommandSet"));
            const bool rules = Is(m, layer, u"OurGameInput.InputLayer_Rules");
            if (rules)
                GatherEvents(m, layer);
            Field<bool>(m, layer, u"bIsDirty") = false;
            if (rules && !on)
                RemoveRules(m, layer);
            else if (rules && Field<ScriptArray>(m, layer, u"Rules").count)
                Field<ScriptName>(m, layer, u"LastAlias") = {}, Field<uint8_t>(m, layer, u"LastEvent") = 1;
        }

        // 82A43538: whether the keys that are held have to be let go
        bool LetsGo(ScriptMachine& m, ScriptObject& layers)
        {
            const ScriptArray& all = Field<ScriptArray>(m, layers, u"Layers");
            bool wanted = false;
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& layer = *m.Use(At(all, i));
                const bool on = Field<bool>(m, layer, u"bEnabled");
                if (!Field<bool>(m, layer, u"bIsDirty"))
                {
                    if (on && wanted)
                        return true;
                }
                else if (!Is(m, layer, u"OurGameInput.InputLayer_Game"))
                    return true;
                else if (Field<bool>(m, layer, u"bNeedsFlushInput"))
                {
                    if (on)
                        return true;
                    wanted = true;
                }
            }
            return wanted;
        }

        // 82A418A0, as a number from 1; 0 if there is none. The variable has a structure Pointer for it.
        int32_t AliasesNamed(ScriptMachine& m, ScriptObject& aliases, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, aliases, u"AliasSets");
            for (int32_t i = 0; i < all.count; i++)
                if (InList(m, aliases, u"AliasSets", all, i).Get<ScriptName>(u"Name") == name)
                    return i + 1;
            return 0;
        }

        // 82A43398: the layers in their order, those that have changed renewed; the first one that sets the names of keys does so.
        void RenewLayers(ScriptMachine& m, ScriptObject& layers, int32_t& names, ScriptObject& aliases)
        {
            const ScriptArray& all = Field<ScriptArray>(m, layers, u"Layers");
            ScriptObject** const list = reinterpret_cast<ScriptObject**>(all.data);
            const auto order = [&](ScriptObject* layer) { return Field<int32_t>(m, *layer, u"Order"); };
            for (int32_t end = all.count - 1; end > 0;)
            {
                int32_t last = 0;
                for (int32_t i = 0; i < end; i++)
                    if (order(list[i]) > order(list[i + 1]))
                        std::swap(list[i], list[i + 1]), last = i;
                end = last;
            }
            ScriptObject* first = nullptr;
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& layer = *m.Use(list[i]);
                if (Field<bool>(m, layer, u"bIsDirty") || Field<bool>(m, layer, u"bEnabled") != IsOn(m, layer) || Field<uint8_t>(m, layer, u"Opacity") != Field<uint8_t>(m, layer, u"PendingOpacity")
                    || order(&layer) != Field<int32_t>(m, layer, u"PendingOrder"))
                    RenewLayer(m, layer);
                if (!first && Field<bool>(m, layer, u"bEnabled") && Field<bool>(m, layer, u"bUsesGlobalInputAliasSet"))
                    first = As(m, &layer, u"OurGameInput.InputLayer_Game");
            }
            if (!first)
                return;
            const Members set = Inside(m, *first, u"ActiveCommandSet"); // function 364, 82A46D10
            if (!IsNone(set.Get<ScriptName>(u"Name")))
                if (const int32_t found = AliasesNamed(m, aliases, set.Get<ScriptName>(u"InputAliases")))
                    names = found;
        }
    }

    // Who switches a layer off is remembered by the name of their class.
    void SwitchLayer(ScriptMachine& m, ScriptObject& layer, bool on, ScriptObject* who)
    {
        const ObjectVariable& element = ElementOf(m, layer, u"Disablers");
        ScriptArray& off = Field<ScriptArray>(m, layer, u"Disablers");
        const auto name = [&](int32_t i) { return reinterpret_cast<ScriptName*>(off.data)[i]; };
        const auto remove = [&](ScriptName gone) { // 82580F80
            for (int32_t i = off.count; i-- > 0;)
                if (name(i) == gone)
                    RemoveFromArray(element, off, i, 1);
        };
        remove({});
        ScriptName by;
        if (who)
        {
            const std::u16string path = m.Program().Path(m.Use(who)->type->id);
            by = m.NameFrom(path.substr(path.rfind(u'.') + 1));
        }
        if (on)
            remove(by);
        else
        {
            int32_t i = 0;
            while (i < off.count && name(i) != by)
                i++;
            if (i == off.count)
            {
                InsertInArray(element, off, i, 1);
                reinterpret_cast<ScriptName*>(off.data)[i] = by;
            }
        }
        if (Field<bool>(m, layer, u"bEnabled") != IsOn(m, layer))
            HasChanged(m, layer);
    }

    void InputLayerChanged(ScriptMachine& m, ScriptObject& layer) { HasChanged(m, layer); }

    void RenewInputLayer(ScriptMachine& m, ScriptObject& layer) { RenewLayer(m, layer); }

    Members CommandSetFor(ScriptMachine& m, ScriptObject& layer, ScriptName name)
    {
        if (const int32_t known = SetNamed(m, layer, name); known >= 0)
            return SetAt(m, layer, known);
        ScriptArray& sets = Field<ScriptArray>(m, layer, u"CommandSets");
        InsertInArray(ElementOf(m, layer, u"CommandSets"), sets, sets.count, 1);
        const Members set = SetAt(m, layer, sets.count - 1);
        set.Get<ScriptName>(u"Name") = name, set.Get<ScriptName>(u"InputAliases") = m.NameFrom(u"Default");
        return set;
    }

    bool HasCommandSet(ScriptMachine& m, ScriptObject& layer, ScriptName name) { return SetNamed(m, layer, name) >= 0; }

    void AddCommandSet(ScriptMachine& m, ScriptObject& layer, ScriptName name, bool take, const std::function<void(const Members& set)>& fill)
    {
        if (IsNone(name) || HasCommandSet(m, layer, name))
            return;
        ScriptArray& sets = Field<ScriptArray>(m, layer, u"CommandSets");
        InsertInArray(ElementOf(m, layer, u"CommandSets"), sets, sets.count, 1);
        const Members set = SetAt(m, layer, sets.count - 1);
        set.Get<ScriptName>(u"Name") = name;
        fill(set);
        if (take || IsNone(Inside(m, layer, u"ActiveCommandSet").Get<ScriptName>(u"Name")))
            TakeSet(m, layer, name);
    }

    void RemoveCommandSet(ScriptMachine& m, ScriptObject& layer, ScriptName name)
    {
        if (IsNone(name))
            return;
        if (const Members active = Inside(m, layer, u"ActiveCommandSet"); active.Get<ScriptName>(u"Name") == name)
        {
            DestroyValues(active.Type(), active.Data());
            ConstructValues(active.Type(), active.Data());
            HasChanged(m, layer);
        }
        if (ScriptName& asked = Field<ScriptName>(m, layer, u"PendingActiveCommandSet"); asked == name)
            asked = {}, HasChanged(m, layer);
        ScriptArray& sets = Field<ScriptArray>(m, layer, u"CommandSets");
        for (int32_t i = sets.count; i-- > 0;)
            if (SetAt(m, layer, i).Get<ScriptName>(u"Name") == name)
                RemoveFromArray(ElementOf(m, layer, u"CommandSets"), sets, i, 1);
    }

    void RenewInput(ScriptMachine& m, EngineState& state, ScriptObject& input)
    {
        // The original also keeps it from running inside itself; letting go of keys comes back, but does nothing here then.
        if (!Field<bool>(m, input, u"bIsDirty") || Field<bool>(m, input, u"bIsFlushing") || !Field<bool>(m, input, u"bUseOurInputSystem"))
            return;
        Clear(m, input, u"Bindings");
        ScriptObject *layers = Field<ScriptObject*>(m, input, u"Layers"), *aliases = Field<ScriptObject*>(m, input, u"Aliases");
        if (!layers || !aliases)
            throw ScriptError("a player's input without layers");
        if (LetsGo(m, *layers))
            LetGoOfKeys(m, state, input);
        int32_t& names = Inside(m, *aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy");
        if (const int32_t sets = Field<ScriptArray>(m, *aliases, u"AliasSets").count; !names && sets > 0)
            names = sets;
        RenewLayers(m, *layers, names, *aliases);
        Field<bool>(m, input, u"bIsDirty") = false;
    }

    bool SwitchInputLayer(ScriptMachine& m, ScriptObject& controller, ScriptName name, bool on, ScriptObject* who)
    {
        ScriptObject* layer = LayerOf(m, InputOfController(m, controller), name);
        if (!layer)
        {
            m.Warn("an input layer that is not there");
            return false;
        }
        SwitchLayer(m, *layer, on, who ? who : &controller);
        return true;
    }

    bool SwitchCommandSet(ScriptMachine& m, EngineState& state, ScriptObject& controller, ScriptName name, ScriptName set, bool on, bool at_once)
    {
        ScriptObject* const input = InputOfController(m, controller);
        ScriptObject* const layer = LayerOf(m, input, name);
        if (!layer)
        {
            m.Warn("an input layer that is not there");
            return false;
        }
        bool done;
        if (on)
            done = PushSet(m, controller, *layer, set);
        else
        {
            const ObjectVariable& element = ElementOf(m, controller, u"GameLayerCommandSetStack");
            ScriptArray& pile = Field<ScriptArray>(m, controller, u"GameLayerCommandSetStack");
            for (int32_t i = pile.count; i-- > 0;)
                if (reinterpret_cast<ScriptName*>(pile.data)[i] == set)
                    RemoveFromArray(element, pile, i, 1);
            if (pile.count > 0) // the one below, which PushSet puts back
            {
                const ScriptName before = reinterpret_cast<ScriptName*>(pile.data)[pile.count - 1];
                RemoveFromArray(element, pile, pile.count - 1, 1);
                done = PushSet(m, controller, *layer, before);
            }
            else // function 296, 82A42DE8
                done = TakeSet(m, *layer, Field<ScriptName>(m, *layer, u"DefaultCommandSetName"));
        }
        if (at_once)
            RenewInput(m, state, *input);
        return done;
    }

    ScriptName ActiveCommandSet(ScriptMachine& m, ScriptObject& controller, ScriptName name)
    {
        ScriptObject* layer = LayerOf(m, InputOfController(m, controller), name);
        return layer ? Inside(m, *layer, u"ActiveCommandSet").Get<ScriptName>(u"Name") : ScriptName{};
    }

    ScriptObject* LayerOfInput(ScriptMachine& m, ScriptObject* input, ScriptName name) { return LayerOf(m, input, name); }

    void AddRule(ScriptMachine& m, ScriptObject& layer, ScriptObject& rule)
    {
        ScriptArray& rules = Field<ScriptArray>(m, layer, u"Rules");
        if (rules.count == 0)
            HasChanged(m, layer);
        InsertInArray(ElementOf(m, layer, u"Rules"), rules, rules.count, 1);
        reinterpret_cast<ScriptObject**>(rules.data)[rules.count - 1] = &rule;
        StartRule(m, rule, &layer);
        Tell(m, layer, u"RuleAddedDelegates", rule);
    }

    void RemoveRules(ScriptMachine& m, ScriptObject& layer)
    {
        Tell(m, layer, u"RulesRemovedDelegates", layer);
        Clear(m, layer, u"ActiveAliases");
        const ScriptArray& rules = Field<ScriptArray>(m, layer, u"Rules");
        for (int32_t i = 0; i < rules.count; i++)
            if (ScriptObject* rule = m.Use(At(rules, i))) // function 324 of a rule, 82A4A4F8
            {
                Clear(m, *rule, u"RuleStateDelegates");
                Field<ScriptObject*>(m, *rule, u"Owner") = nullptr;
            }
        Clear(m, layer, u"Rules");
    }

    void RestartRules(ScriptMachine& m, ScriptObject& layer)
    {
        if (!Field<bool>(m, layer, u"bEnabled"))
            return;
        const auto copy = [&]<typename T>(const char16_t* list, T) {
            const ScriptArray& all = Field<ScriptArray>(m, layer, list);
            return std::vector<T>(reinterpret_cast<T*>(all.data), reinterpret_cast<T*>(all.data) + all.count);
        };
        const std::vector<ScriptName> names = copy(u"ActiveAliases", ScriptName{});
        const std::vector<ScriptObject*> rules = copy(u"Rules", static_cast<ScriptObject*>(nullptr));
        RemoveRules(m, layer);
        ScriptArray& active = Field<ScriptArray>(m, layer, u"ActiveAliases"); // function 376, 82A47AC8
        ResizeArray(ElementOf(m, layer, u"ActiveAliases"), active, int32_t(names.size()));
        std::copy(names.begin(), names.end(), reinterpret_cast<ScriptName*>(active.data));
        for (ScriptObject* rule : rules)
            AddRule(m, layer, rule ? *rule : throw ScriptError("no rule among the rules of a layer"));
    }

    void ActivateCommandSetStep(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
        ScriptObject* controller = targets.count > 0 ? As(m, At(targets, 0), u"OurGameInput.OurInputController") : nullptr;
        const ScriptName layer = Field<ScriptName>(m, op, u"LayerName"), set = Field<ScriptName>(m, op, u"CommandSetName");
        const bool on = Field<ScriptArray>(m, op, u"InputLinks").count > 0 && Steps::HasImpulse(m, op, 0);
        const bool done = controller && !IsNone(set) && (!on || SwitchInputLayer(m, *controller, layer, true, &op)) && SwitchCommandSet(m, state, *controller, layer, set, on, false);
        Steps::FireNamed(m, op, done ? u"Success" : u"Failed"); // 826D4208
    }

    void RegisterInputSets(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"OurGameInput.InputLayer.SetEnabled", [](NativeCall& call) { SwitchLayer(call.machine, *call.self, call.Get<bool>(0), call.Get<ScriptObject*>(1)); });
        machine.Register(u"OurGameInput.OurPlayerInput.IgnoreInput", [](NativeCall& call) { Field<bool>(call.machine, *call.self, u"bIgnoreInput") = call.Get<bool>(0); }); // 82A44A88
        machine.Register(u"OurGameInput.OurPlayerInput.CanIgnoreInput", [](NativeCall& call) { // 82A45E98
            call.Return(Field<bool>(call.machine, *call.self, u"bIgnoreInput") && !Field<bool>(call.machine, *call.self, u"bIsFlushing"));
        });
        machine.Register(u"OurGameInput.OurPlayerInput.CreateHelpers", [](NativeCall& call) { MakeInputHelpers(call.machine, *call.self); });
        machine.Register(u"OurGameInput.OurPlayerInput.LoadFromConfig", [&state](NativeCall& call) { LoadKeySettings(call.machine, state, *call.self); }); // 82A3E6F0
        machine.Register(u"OurGameInput.OurPlayerInput.Validate", [&state](NativeCall& call) { RenewInput(call.machine, state, *call.self); });            // 82A3E6E0
        machine.Register(u"OurGameInput.OurPlayerInput.Invalidate", [](NativeCall& call) { Field<bool>(call.machine, *call.self, u"bIsDirty") = true; });  // 82A3E6C0
        machine.Register(u"OurGameInput.OurPlayerInput.GetLayer", [](NativeCall& call) { // 82A45F70
            ScriptObject* const layer = LayerOf(call.machine, call.self, call.Get<ScriptName>(0));
            call.Return(layer);
        });
        // Who wants to hear of the layers: 82A3EE98 and 82A3EF48, 82A3F3A8 and 82A3F458, 82A3F520 and 82A3F5D0, 82A3F698 and 82A3F748
        static constexpr struct { const char16_t *add, *remove, *list; } kListeners[] = {
            { u"OurGameInput.InputLayer_Game.AddInteractionRegisteredDelegate", u"OurGameInput.InputLayer_Game.RemoveInteractionRegisteredDelegate", u"InteractionsRegisteredDelegates" },
            { u"OurGameInput.InputLayer_Rules.AddRuleAddedDelegate", u"OurGameInput.InputLayer_Rules.RemoveRuleAddedDelegate", u"RuleAddedDelegates" },
            { u"OurGameInput.InputLayer_Rules.AddRulesRemovedDelegate", u"OurGameInput.InputLayer_Rules.RemoveRulesRemovedDelegate", u"RulesRemovedDelegates" },
            { u"OurGameInput.InputLayer_Rules.AddCurrentRuleDelegate", u"OurGameInput.InputLayer_Rules.RemoveCurrentRuleDelegate", u"CurrentRuleDelegates" },
        };
        for (const auto& kind : kListeners)
        {
            const auto place = [](NativeCall& call, const ScriptArray& all) { // 82A4B270
                const ScriptDelegate* const first = reinterpret_cast<const ScriptDelegate*>(all.data);
                return int32_t(std::find_if(first, first + all.count, [&](const ScriptDelegate& d) { return d.object == call.Get<ScriptObject*>(0) && d.function == call.Get<ScriptName>(1); }) - first);
            };
            machine.Register(kind.add, [place, list = kind.list](NativeCall& call) {
                ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, list);
                const bool is_new = place(call, all) == all.count;
                if (is_new)
                {
                    InsertInArray(ElementOf(call.machine, *call.self, list), all, all.count, 1);
                    reinterpret_cast<ScriptDelegate*>(all.data)[all.count - 1] = { call.Get<ScriptObject*>(0), call.Get<ScriptName>(1) };
                }
                call.Return(is_new);
            });
            machine.Register(kind.remove, [place, list = kind.list](NativeCall& call) {
                ScriptArray& all = Field<ScriptArray>(call.machine, *call.self, list);
                if (const int32_t i = place(call, all); i < all.count)
                    RemoveFromArray(ElementOf(call.machine, *call.self, list), all, i, 1);
            });
        }
        // VERIFIED_NOOP: tilting the controller, which the Xbox's can't tell: functions 60 to 72 and 312 of the window (82A44348 and what follows) only return
        for (const char16_t* const name : { u"SetControllerTiltDesiredIfAvailable", u"SetControllerTiltActive", u"SetOnlyUseControllerTiltInput", u"SetUseTiltForwardAndBack" })
            machine.Register(std::u16string(u"OurGameInput.OurInputController.") + name, [](NativeCall&) {});
        machine.Register(u"OurGameInput.OurInputController.IsControllerTiltActive", [](NativeCall& call) { call.Return(false); }); // 82882AD0
        machine.Register(u"OurGameInput.OurInputController.ActivateInputLayer", [](NativeCall& call) { // 82A3D608
            call.Return(SwitchInputLayer(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<bool>(1), call.Get<ScriptObject*>(2)));
        });
        machine.Register(u"OurGameInput.OurInputController.ActivateInputCommandSet", [&state](NativeCall& call) { // 82A3D718
            call.Return(SwitchCommandSet(call.machine, state, *call.self, call.Get<ScriptName>(0), call.Get<ScriptName>(1), call.Get<bool>(2), call.Get<bool>(3)));
        });
        machine.Register(u"OurGameInput.OurInputController.GetActiveInputCommandSet", [](NativeCall& call) { // 82A3D8F0
            call.Return(ActiveCommandSet(call.machine, *call.self, call.Get<ScriptName>(0)));
        });
    }
}
