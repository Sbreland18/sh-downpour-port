// The player's input layers and their sets of commands, on small packages made here (no game data). The comparison with the original
// is native/parity/script_test.cpp.

#include "input_sets.h"
#include "test_package.h"

#include <cstdio>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
}

int main()
{
    constexpr uint64_t kChanged = 0x100; // of a parameter: the caller gets it back
    Maker m;
    Builder build{ m };
    const int32_t root = m.Add("Class", "Object", 0);
    const auto element = [&](const char* kind, const std::string& name, int32_t detail) {
        const int32_t object = m.Add(kind, name, root);
        Bytes& b = m.Data(object);
        b.U32(0), m.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0);
        if (detail || std::strcmp(kind, "ByteProperty") == 0)
            b.U32(uint32_t(detail));
        return object;
    };
    const auto structure = [&](const char* name, std::vector<Member> members) {
        const int32_t object = m.Add("ScriptStruct", name, root);
        build.Begin(object, false, build.Variables(object, members, 0), nullptr);
        m.Data(object).U32(0), m.PutName(m.Data(object), "None");
        return object;
    };
    const int32_t objects = element("ObjectProperty", "Objects_Element", root);
    const auto one = [&](const char* name) { return Member{ name, "ObjectProperty", 0, root }; };
    const auto list = [&](const char* name, int32_t of = 0) { return Member{ name, "ArrayProperty", 0, of ? of : objects }; };
    const auto flag = [](const char* name) { return Member{ name, "BoolProperty" }; };
    const auto whole = [](const char* name) { return Member{ name, "IntProperty" }; };
    const auto text = [](const char* name) { return Member{ name, "StrProperty" }; };
    const auto named = [](const char* name) { return Member{ name, "NameProperty" }; };
    const auto byte = [](const char* name) { return Member{ name, "ByteProperty" }; };
    const auto list_of = [&](const char* name, std::vector<Member> members) { return element("StructProperty", std::string(name) + "_Element", structure(name, std::move(members))); };
    const int32_t names = element("NameProperty", "Names_Element", 0);
    struct Function
    {
        const char* name;
        std::vector<Member> parameters;
    };
    const auto add = [&](Maker& maker, Builder& builder, const char* name, int32_t parent, std::vector<Member> variables = {}, std::vector<Function> functions = {}, int32_t object = 0) {
        if (!object)
            object = maker.Add("Class", name, 0);
        std::vector<std::pair<const char*, int32_t>> all;
        for (Function& f : functions)
        {
            for (Member& p : f.parameters)
                p.flags |= kParameter;
            all.push_back({ f.name, builder.Add(object, f.name, 0, kDefined | kNative, f.parameters, [&](Code& c, const std::vector<Member>&) { c.Do(Op::Return).Do(Op::Nothing); }).object });
        }
        const Builder::Class c = builder.AddClass(name, parent, variables, all, 0, "None", object);
        maker.PutName(maker.Data(c.defaults), "None");
        return c.object;
    };
    const auto result = [](Member v) { return v.flags |= kParameter | kResult, v; };

    add(m, build, "Object", 0, { one("Outer"), named("Name") }, {}, root);
    const int32_t keys = list_of("KeyBinding", { named("Name"), text("Command"), flag("Control"), flag("Shift"), flag("Alt"), flag("bForDebugOnly"), flag("bForceCheckState") });
    const std::vector<Member> of_set{ named("Name"), named("Base"), named("InputAliases"), list("Bindings", keys) };
    const int32_t set = structure("InputCommandSet", of_set), sets = element("StructProperty", "Sets_Element", set);
    const int32_t layer = add(m, build, "InputLayer", root,
        { flag("bEnabled"), flag("bIsDirty"), flag("bUsesGlobalInputAliasSet"), list("Disablers", names), byte("Opacity"), byte("PendingOpacity"), whole("Order"), whole("PendingOrder"), named("DefaultCommandSetName"),
            list("CommandSets", sets), { "ActiveCommandSet", "StructProperty", 0, set }, named("PendingActiveCommandSet"), list("Bindings", keys) });
    const int32_t game_layer = add(m, build, "InputLayer_Game", layer, { flag("bNeedsFlushInput") });
    add(m, build, "InputLayer_Rules", game_layer, { list("Rules"), list("ActiveAliases", names), list("AggregatedAcceptableEvents", names), list("RulesRemovedDelegates") });
    add(m, build, "InputLayers", root, { list("Layers") });
    add(m, build, "InputAliases", root, { list("AliasSets", list_of("InputAliasSet", { named("Name") })), { "ActiveAliasSet", "StructProperty", 0, structure("Pointer", { whole("Dummy") }) } });
    add(m, build, "OurPlayerInput", root, { list("Bindings", keys), list("PressedKeys", names), flag("bUseOurInputSystem"), flag("bIsFlushing"), flag("bIsDirty"), one("Layers"), one("Aliases") });
    add(m, build, "OurInputController", root, { one("PlayerInput"), one("Player"), list("GameLayerCommandSetStack", names) },
        { { "ActivateInputLayer", { named("LayerName"), flag("State"), one("Disabler"), result(flag("ReturnValue")) } },
            { "ActivateInputCommandSet", { named("LayerName"), named("SetName"), flag("State"), flag("bForceFlushInput"), result(flag("ReturnValue")) } },
            { "GetActiveInputCommandSet", { named("LayerName"), result(named("ReturnValue")) } } });
    add(m, build, "Step", root, { list("Targets"), list("InputLinks", list_of("SeqOpInputLink", { flag("bHasImpulse"), flag("bDisabled") })), list("OutputLinks", list_of("SeqOpOutputLink", { { "LinkDesc", "StrProperty" }, flag("bHasImpulse"), flag("bDisabled") })), named("LayerName"), named("CommandSetName") });

    std::string error;
    ScriptProgram program;
    const auto use = [&](const char16_t* name, Maker& maker) {
        auto package = Package::Parse(maker.Finish(), error);
        const bool well = package && program.Add(name, std::move(*package), error);
        if (!well)
            std::printf("FAIL: %s\n", error.c_str());
        return well;
    };
    if (!use(u"OurGameInput", m))
        return 1;

    // The lamp in the player's hand or pockets
    Maker g;
    Builder more{ g };
    const int32_t anything = g.Import("OurGameInput", "Object");
    const auto things = [&](const char* name) {
        std::vector<Member> members{ { "m_Item", "ObjectProperty", 0, anything } };
        const int32_t of = g.Add("ScriptStruct", (std::string(name) + "_Struct").c_str(), 0);
        more.Begin(of, false, more.Variables(of, members, 0), nullptr);
        g.Data(of).U32(0), g.PutName(g.Data(of), "None");
        const int32_t one_of = g.Add("StructProperty", (std::string(name) + "_Element").c_str(), 0);
        Bytes& b = g.Data(one_of);
        b.U32(0), g.PutName(b, "None"), b.U32(0), b.U32(1), b.U32(0), b.U32(0), b.U32(uint32_t(of));
        return Member{ name, "ArrayProperty", 0, one_of };
    };
    add(g, more, "SHInventory_GadgetFlashUV", anything), add(g, more, "SHInventoryController", anything, { things("m_AttachPoints") }), add(g, more, "SHInventoryManager", anything, { things("m_Slots") });
    add(g, more, "SHPlayerPawn", anything, { { "m_InventoryController", "ObjectProperty", 0, anything }, { "m_InventoryManager", "ObjectProperty", 0, anything } },
        { { "GetFlashUV", { { "IsInHand", "IntProperty", kChanged }, result({ "ReturnValue", "ObjectProperty", 0, anything }) } } });
    if (!use(u"SHGame", g))
        return 1;

    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        RegisterEngineFunctions(machine, state);
        const auto name = [&](const char16_t* n) { return ScriptName{ world.Names().Index(n), 0 }; };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto whole_of = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto list_in = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        int made = 0;
        const auto make = [&](const char16_t* cls, ScriptObject* outer = nullptr) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            ScriptObject& o = *world.Create(program.Find(cls), u"thing" + std::u16string(number.begin(), number.end()));
            in(o, u"Outer") = outer;
            return o;
        };
        const auto put = [&]<typename T>(ScriptObject& o, const char16_t* n, T what) {
            ScriptArray& a = list_in(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            reinterpret_cast<T*>(a.data)[a.count - 1] = what;
        };
        const auto link = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& a = list_in(o, n);
            InsertInArray(ElementOf(machine, o, n), a, a.count, 1);
            return InList(machine, o, n, a, a.count - 1);
        };
        const auto refused = [&](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            catch (const ScriptError&)
            {
                return true;
            }
            return false;
        };

        ScriptObject &player = make(u"OurGameInput.OurInputController"), &input = make(u"OurGameInput.OurPlayerInput", &player), &layers = make(u"OurGameInput.InputLayers", &input), &aliases = make(u"OurGameInput.InputAliases", &input);
        in(player, u"PlayerInput") = &input;
        in(input, u"Layers") = &layers, in(input, u"Aliases") = &aliases;
        yes(input, u"bUseOurInputSystem") = true;
        const auto layer_of = [&](const char16_t* cls, const char16_t* called, int32_t order) -> ScriptObject& {
            ScriptObject& l = make(cls, &layers);
            Field<ScriptName>(machine, l, u"Name") = name(called), whole_of(l, u"Order") = whole_of(l, u"PendingOrder") = order, yes(l, u"bEnabled") = true;
            put(layers, u"Layers", &l);
            return l;
        };
        ScriptObject &game = layer_of(u"OurGameInput.InputLayer_Game", u"Game", 3), &rules = layer_of(u"OurGameInput.InputLayer_Rules", u"Rules", 2), &system = layer_of(u"OurGameInput.InputLayer", u"System", 1);
        const auto set_of = [&](ScriptObject& l, const char16_t* called, const char16_t* base, const char16_t* keys_named) {
            const Members s = link(l, u"CommandSets");
            s.Get<ScriptName>(u"Name") = name(called), s.Get<ScriptName>(u"InputAliases") = name(keys_named);
            if (base)
                s.Get<ScriptName>(u"Base") = name(base);
            return list_in(l, u"CommandSets").count - 1;
        };
        const auto key = [&](ScriptObject& l, int32_t of, const char16_t* called, const char16_t* command, bool shift = false, bool hidden = false) {
            ScriptArray& all = InList(machine, l, u"CommandSets", list_in(l, u"CommandSets"), of).Get<ScriptArray>(u"Bindings");
            const ObjectVariable& e = ElementOf(machine, l, u"Bindings");
            InsertInArray(e, all, all.count, 1);
            const Members k(machine, *e.structure, all.data + size_t(all.count - 1) * e.element_size);
            k.Get<ScriptName>(u"Name") = name(called), k.Get<std::u16string>(u"Command") = command, k.Get<bool>(u"Shift") = shift, k.Get<bool>(u"bForDebugOnly") = hidden;
        };
        // The keys of a layer now, as "name command" and so on
        const auto keys_of = [&](ScriptObject& l) {
            std::u16string all;
            for (int32_t i = 0; i < list_in(l, u"Bindings").count; i++)
            {
                const Members k = InList(machine, l, u"Bindings", list_in(l, u"Bindings"), i);
                all += world.Names().Text(k.Get<ScriptName>(u"Name")) + (k.Get<bool>(u"Shift") ? u"+" : u"-") + k.Get<std::u16string>(u"Command") + u" ";
            }
            return all;
        };
        for (const char16_t* called : { u"Plain", u"Film" })
            link(aliases, u"AliasSets").Get<ScriptName>(u"Name") = name(called);
        const auto keys_named = [&] { return Inside(machine, aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy"); };
        const auto now = [&](ScriptObject& l) { return Inside(machine, l, u"ActiveCommandSet").Get<ScriptName>(u"Name"); };
        const int32_t usual = set_of(game, u"Default", nullptr, u"Plain"), film = set_of(game, u"Cinematic", u"Default", u"Film");
        key(game, usual, u"Jump", u"jump"), key(game, usual, u"Run", u"run"), key(game, usual, u"Cheat", u"cheat", false, true);
        key(game, film, u"Run", u"skip"), key(game, film, u"Run", u"menu", true);
        yes(game, u"bUsesGlobalInputAliasSet") = true, Field<ScriptName>(machine, game, u"DefaultCommandSetName") = name(u"Default");
        set_of(system, u"Only", nullptr, u"Plain");
        const auto sw = [&](const char16_t* l, const char16_t* s, bool on, bool at_once = true) { return SwitchCommandSet(machine, state, player, name(l), name(s), on, at_once); };

        Expect(sw(u"Game", u"Default", true) && now(game) == name(u"Default") && keys_of(game) == u"Jump-jump Run-run " && keys_named() == 1, "a set of commands, without the keys for making the game");
        Expect(reinterpret_cast<ScriptObject**>(list_in(layers, u"Layers").data)[0] == &system && now(system) == ScriptName{}, "the layers in their order; those that stay the same are left alone");
        Expect(sw(u"Game", u"Cinematic", true, false) && now(game) == name(u"Default") && yes(input, u"bIsDirty"), "another one, not at once");
        RenewInput(machine, state, input);
        Expect(now(game) == name(u"Cinematic") && keys_of(game) == u"Jump-jump Run-skip Run+menu " && keys_named() == 2 && !yes(input, u"bIsDirty"), "it changes and adds to the one that it builds on");
        Expect(!sw(u"Game", u"Nothing", true) && !sw(u"Nowhere", u"Default", true) && now(game) == name(u"Cinematic"), "sets and layers that are not there");
        Expect(sw(u"Game", u"Cinematic", false) && now(game) == name(u"Default") && list_in(player, u"GameLayerCommandSetStack").count == 1, "back to the one before");
        Expect(sw(u"Game", u"Default", false) && now(game) == name(u"Default") && !list_in(player, u"GameLayerCommandSetStack").count, "and to the usual one");
        Expect(ActiveCommandSet(machine, player, name(u"Game")) == name(u"Default") && ActiveCommandSet(machine, player, name(u"Nowhere")) == ScriptName{}, "asking for it");

        // Layers on and off
        put(rules, u"ActiveAliases", name(u"Jump")), put(rules, u"AggregatedAcceptableEvents", name(u"Jump"));
        ScriptObject& other = make(u"OurGameInput.InputAliases");
        const auto layer_shall = [&](const char16_t* l, bool on, ScriptObject* who = nullptr) { return SwitchInputLayer(machine, player, name(l), on, who); };
        layer_shall(u"Rules", false), layer_shall(u"Rules", false), layer_shall(u"Rules", false, &other);
        const bool still_on = yes(rules, u"bEnabled") && list_in(rules, u"Disablers").count == 2;
        RenewInput(machine, state, input);
        Expect(still_on && !yes(rules, u"bEnabled") && !list_in(rules, u"ActiveAliases").count && !list_in(rules, u"AggregatedAcceptableEvents").count, "a layer that two want off");
        layer_shall(u"Rules", true), RenewInput(machine, state, input);
        const bool still_off = !yes(rules, u"bEnabled");
        put(rules, u"ActiveAliases", name(u"Jump"));
        layer_shall(u"Rules", true, &other), RenewInput(machine, state, input);
        Expect(still_off && yes(rules, u"bEnabled") && list_in(rules, u"ActiveAliases").count == 1 && !layer_shall(u"Nowhere", true), "is on when neither does any more");
        whole_of(system, u"PendingOrder") = 9, Field<uint8_t>(machine, system, u"PendingOpacity") = 1, yes(input, u"bIsDirty") = true;
        RenewInput(machine, state, input);
        Expect(whole_of(system, u"Order") == 9 && Field<uint8_t>(machine, system, u"Opacity") == 1 && now(system) == name(u"Only"), "a layer without a usual set takes its first");
        // As scripts ask for them
        const auto by_script = [&](const char16_t* what, std::vector<ScriptName> of_names, std::vector<bool> flags) {
            const ScriptFunction& f = *machine.FindFunction(player, name(what));
            alignas(16) std::byte block[64]{};
            for (size_t i = 0; i < of_names.size(); i++)
                std::memcpy(block + f.parameters.at(i)->offset, &of_names[i], sizeof(ScriptName));
            for (size_t i = 0; i < flags.size(); i++)
                *reinterpret_cast<bool*>(block + f.parameters.at(of_names.size() + i)->offset) = flags[i];
            ScriptName answer;
            machine.Call(player, f, block, reinterpret_cast<std::byte*>(&answer));
            return answer;
        };
        by_script(u"ActivateInputCommandSet", { name(u"Game"), name(u"Cinematic") }, { true, true });
        const bool cinematic = by_script(u"GetActiveInputCommandSet", { name(u"Game") }, {}) == name(u"Cinematic");
        by_script(u"ActivateInputCommandSet", { name(u"Game"), name(u"Cinematic") }, { false, true });
        by_script(u"ActivateInputLayer", { name(u"Rules") }, { false }), RenewInput(machine, state, input);
        const bool layer_off = !yes(rules, u"bEnabled");
        by_script(u"ActivateInputLayer", { name(u"Rules") }, { true }), RenewInput(machine, state, input);
        Expect(cinematic && now(game) == name(u"Default") && layer_off && yes(rules, u"bEnabled"), "a script switches them too");

        // Keys that are held
        put(input, u"PressedKeys", name(u"Jump"));
        yes(input, u"bIsDirty") = true;
        RenewInput(machine, state, input);
        yes(game, u"bNeedsFlushInput") = true;
        const bool still_held = list_in(input, u"PressedKeys").count == 1;
        Expect(!yes(input, u"bIsDirty") && still_held && sw(u"Game", u"Cinematic", true) && now(game) == name(u"Cinematic") && !list_in(input, u"PressedKeys").count, "they are let go when the layer needs it");
        yes(rules, u"bIsDirty") = yes(input, u"bIsDirty") = true;
        put(rules, u"Rules", &other);
        Expect(refused([&] { RenewInput(machine, state, input); }), "what is no rule");
        list_in(rules, u"Rules").count = 0, yes(rules, u"bIsDirty") = false;
        InList(machine, game, u"CommandSets", list_in(game, u"CommandSets"), usual).Get<ScriptName>(u"Base") = name(u"Cinematic"), yes(game, u"bIsDirty") = yes(input, u"bIsDirty") = true;
        Expect(refused([&] { RenewInput(machine, state, input); }), "two sets that build on each other");
        InList(machine, game, u"CommandSets", list_in(game, u"CommandSets"), usual).Get<ScriptName>(u"Base") = ScriptName{};
        yes(input, u"bUseOurInputSystem") = false, RenewInput(machine, state, input);
        Expect(yes(game, u"bIsDirty"), "a player without the game's kind of input");
        yes(input, u"bUseOurInputSystem") = true, RenewInput(machine, state, input);

        // The step of a level's graph
        ScriptObject& op = make(u"OurGameInput.Step");
        link(op, u"InputLinks").Get<bool>(u"bHasImpulse") = true;
        link(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Success", link(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Failed";
        const auto fired = [&](int32_t output) { return std::exchange(InList(machine, op, u"OutputLinks", list_in(op, u"OutputLinks"), output).Get<bool>(u"bHasImpulse"), false); };
        put(op, u"Targets", &player), Field<ScriptName>(machine, op, u"LayerName") = name(u"Rules"), Field<ScriptName>(machine, op, u"CommandSetName") = name(u"Quiet");
        set_of(rules, u"Quiet", nullptr, u"Plain"), set_of(rules, u"Loud", nullptr, u"Plain"), Field<ScriptName>(machine, rules, u"DefaultCommandSetName") = name(u"Loud");
        layer_shall(u"Rules", false, &op), list_in(player, u"GameLayerCommandSetStack").count = 0;
        ActivateCommandSetStep(machine, state, op), RenewInput(machine, state, input);
        const bool switched = now(rules) == name(u"Quiet") && yes(rules, u"bEnabled");
        InList(machine, op, u"InputLinks", list_in(op, u"InputLinks"), 0).Get<bool>(u"bHasImpulse") = false;
        ActivateCommandSetStep(machine, state, op), RenewInput(machine, state, input);
        Expect(switched && fired(0) && !fired(1) && now(rules) == name(u"Loud"), "a level script switches a layer's set, and back");
        list_in(op, u"Targets").count = 0;
        ActivateCommandSetStep(machine, state, op);
        Expect(!fired(0) && fired(1), "but not without a player");

        // The lamp
        ScriptObject &pawn = make(u"SHGame.SHPlayerPawn"), &hands = make(u"SHGame.SHInventoryController"), &pockets = make(u"SHGame.SHInventoryManager"), &lamp = make(u"SHGame.SHInventory_GadgetFlashUV");
        const auto lamp_is = [&](ScriptObject* there, int32_t in_hand) {
            ScriptObject* found = nullptr;
            int32_t hand = 7;
            const ScriptFunction& f = *machine.FindFunction(pawn, name(u"GetFlashUV"));
            alignas(16) std::byte block[64]{};
            std::memcpy(block + f.parameters.at(0)->offset, &hand, sizeof(hand));
            machine.Call(pawn, f, block, reinterpret_cast<std::byte*>(&found));
            std::memcpy(&hand, block + f.parameters.at(0)->offset, sizeof(hand));
            return found == there && hand == in_hand;
        };
        const bool none = lamp_is(nullptr, 7);
        in(pawn, u"m_InventoryController") = &hands, in(pawn, u"m_InventoryManager") = &pockets;
        link(hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Item") = &other, link(pockets, u"m_Slots");
        const bool neither = lamp_is(nullptr, 7);
        link(pockets, u"m_Slots").Get<ScriptObject*>(u"m_Item") = &lamp;
        const bool pocket = lamp_is(&lamp, 0);
        InList(machine, hands, u"m_AttachPoints", list_in(hands, u"m_AttachPoints"), 0).Get<ScriptObject*>(u"m_Item") = &lamp;
        Expect(none && neither && pocket && lamp_is(&lamp, 1), "the lamp in a pocket or the hand");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
