#include "key_settings.h"

#include "input_sets.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "player_keys.h"
#include "sequences.h"
#include "settings_files.h"
#include "text.h"
#include "value_text.h"

#include <algorithm>
#include <array>
#include <ranges>

namespace Native
{
    using Steps::As, Steps::At, Steps::WorldInfo;

    // The sections (82A465F8):
    //   InputLayer.<layer>            the layer's own variables, and its Type
    //   InputLayer.<layer>:<set>      a set of commands: Base, InputAliases, Bindings
    //   InputAliases:<set>            what the keys are called in it: <name>=<key> | <key> ; a remark
    //   CommandAliases                <name>=<commands>
    //   InputAvatars, ActionAvatars   <key>=<kind>://<path of a picture>
    namespace
    {
        using Entries = std::vector<std::pair<std::u16string, std::u16string>>;

        constexpr uint64_t kOfOneRun = uint64_t(1) << 46; // never stored
        constexpr uint8_t kOnce = 1;                      // a name that nobody has heard of yet

        void Clear(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }

        // 82A3AF48: by the name of its class alone
        ScriptObject* MakeHelper(ScriptMachine& m, const std::u16string& cls, ScriptObject& outer, const std::u16string& name)
        {
            DefinitionId kind{};
            for (const char16_t* const package : { u"OurGameInput.", u"SHGame." })
                if (!kind)
                    kind = m.Program().Find(package + cls);
            if (!kind)
            {
                m.Warn("a kind of input that is not there");
                return nullptr;
            }
            return m.MakeObject(kind, &outer, name, nullptr, kOfOneRun);
        }

        ScriptObject& HelperOf(ScriptMachine& m, ScriptObject& input, const char16_t* which)
        {
            ScriptObject* const one = m.Use(Field<ScriptObject*>(m, input, which));
            return one ? *one : throw ScriptError("a player's input without its helpers");
        }

        // The last entry of a section with this name comes first, as the original looks for them (82308E28)
        std::vector<const std::u16string*> Values(const Entries& entries, const std::u16string& key)
        {
            std::vector<const std::u16string*> found;
            for (const auto& [name, value] : entries | std::views::reverse)
                if (Folded(name) == Folded(key))
                    found.push_back(&value);
            return found;
        }

        std::u16string Trimmed(const std::u16string& text)
        {
            const auto blank = [](char16_t c) { return c == u' ' || (c >= u'\t' && c <= u'\r'); };
            size_t from = 0, to = text.size();
            while (from < to && blank(text[from]))
                from++;
            while (to > from && blank(text[to - 1]))
                to--;
            return text.substr(from, to - from);
        }

        // 82A45B88: whether a key is one that this machine has
        bool IsOfGamepad(const std::u16string& key)
        {
            const std::u16string folded = Folded(key);
            return folded.starts_with(u"xboxtypes") || folded.starts_with(u"gamepad") || folded.starts_with(u"sixaxis");
        }

        // ---- Layers ----
        // 82A43150; null for what is only there to find mistakes
        ScriptObject* LayerFor(ScriptMachine& m, ScriptObject& input, ScriptObject& layers, const std::u16string& name)
        {
            if (ScriptObject* const known = LayerOfInput(m, &input, m.NameFrom(name)))
                return known;
            const SettingsSection* const section = m.World().Settings()->Find(SettingsFiles::FileFor(u"Input"), u"InputLayer." + name);
            const std::u16string* const only_debug = section ? section->Find(u"bForDebugOnly") : nullptr;
            if (only_debug && std::ranges::count(std::array<std::u16string, 6>{ u"true", u"yes", u"on", u"1", u"1.0", u"t" }, Folded(*only_debug))) // 823070D0
                return nullptr;
            const std::u16string* const type = section ? section->Find(u"Type") : nullptr;
            ScriptObject* const made = MakeHelper(m, u"InputLayer_" + (type ? *type : std::u16string(u"Application")), layers, name);
            if (!made)
            {
                m.Warn("an input layer that cannot be made");
                return nullptr;
            }
            Steps::Append(m, layers, u"Layers", made);
            return made;
        }

        // Function 320, 82A423A8; with rules 82A475C8, for the interface 82A47038
        void ReadLayer(ScriptMachine& m, ScriptObject& controller, ScriptObject& layer, const Entries& entries)
        {
            RenewInputLayer(m, layer);
            ValueReader reader(m.Program(), m.World(), &layer);
            for (const auto& [name, value] : entries)
                if (const auto variable = layer.type->by_name.find({ m.World().Names().Index(name), 0 }); variable != layer.type->by_name.end())
                    reader.Read(*variable->second, value.c_str(), layer.data + variable->second->offset);
            Clear(m, layer, u"Disablers");
            SwitchLayer(m, layer, Field<bool>(m, layer, u"bEnabled"), nullptr);
            Field<uint8_t>(m, layer, u"PendingOpacity") = Field<uint8_t>(m, layer, u"Opacity");
            Field<int32_t>(m, layer, u"PendingOrder") = Field<int32_t>(m, layer, u"Order");
            const Members active = Inside(m, layer, u"ActiveCommandSet");
            DestroyValues(active.Type(), active.Data());
            ConstructValues(active.Type(), active.Data());
            InputLayerChanged(m, layer);
            if (Steps::Is(m, layer, u"OurGameInput.InputLayer_Rules"))
                RemoveRules(m, layer);
            if (Steps::Is(m, layer, u"OurGameInput.InputLayer_Gui"))
                if (ScriptObject* const screens = m.Use(ScreensOf(m, controller)); screens && !screens->pending_kill)
                    Field<ScriptDelegate>(m, *screens, u"__OnNeedCaptureInput__Delegate") = { &layer, m.NameFrom(u"SetEnabled") };
        }

        // Function 316, 82A42578, 82A414E8: one of its sets of commands
        void ReadSet(ScriptMachine& m, ScriptObject& layer, const std::u16string& name, const Entries& entries)
        {
            const Members set = CommandSetFor(m, layer, m.NameFrom(name));
            if (const auto base = Values(entries, u"Base"); !base.empty())
                set.Get<ScriptName>(u"Base") = m.NameFrom(*base[0]);
            if (const auto names = Values(entries, u"InputAliases"); !names.empty())
                set.Get<ScriptName>(u"InputAliases") = m.NameFrom(*names[0]);
            if (const auto keys = Values(entries, u"Bindings"); !keys.empty()) // 82A413F8
            {
                const ObjectVariable& element = set.ElementOf(u"Bindings");
                ScriptArray& list = set.Get<ScriptArray>(u"Bindings");
                ResizeArray(element, list, 0);
                ResizeArray(element, list, int32_t(keys.size()));
                ValueReader reader(m.Program(), m.World(), &layer);
                for (size_t i = 0; i < keys.size(); i++)
                    reader.Read(element, keys[i]->c_str(), list.data + i * element.element_size);
            }
            InputLayerChanged(m, layer);
        }

        // 82A43618; whether it is a section for a layer
        bool ReadForLayers(ScriptMachine& m, ScriptObject& input, ScriptObject& layers, const std::u16string& section, const Entries& entries)
        {
            const size_t dot = section.find(u'.');
            if (dot == std::u16string::npos || Folded(section.substr(0, dot)) != u"inputlayer")
                return false;
            const std::u16string rest = section.substr(dot + 1);
            const size_t colon = rest.find(u':');
            ScriptObject* const layer = LayerFor(m, input, layers, rest.substr(0, colon));
            if (!layer)
                return false;
            ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, input, u"Outer"));
            if (colon == std::u16string::npos)
                ReadLayer(m, controller ? *controller : throw ScriptError("input of nobody"), *layer, entries);
            else
                ReadSet(m, *layer, rest.substr(colon + 1), entries);
            return true;
        }

        // ---- Names ----
        // Function 284 of the names, 82A418F8
        bool ReadNames(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& aliases, const std::u16string& section, const Entries& entries)
        {
            constexpr std::u16string_view kNames = u"InputAliases:";
            const std::u16string folded = Folded(section);
            PlayerKeys& keys = KeysOfPlayer(state, input);
            if (folded == u"commandaliases")
            {
                for (const auto& [name, commands] : entries)
                    keys.commands[m.NameFrom(name)] = commands;
            }
            else if (!folded.starts_with(u"inputaliases"))
                return false;
            else
            {
                const ScriptName name = m.NameFrom(section.size() > kNames.size() ? section.substr(kNames.size()) : std::u16string());
                ScriptArray& sets = Field<ScriptArray>(m, aliases, u"AliasSets");
                int32_t at = 0; // 82A418A0
                while (at < sets.count && InList(m, aliases, u"AliasSets", sets, at).Get<ScriptName>(u"Name") != name)
                    at++;
                auto& named = state.named_keys[&aliases];
                if (at == sets.count)
                {
                    InsertInArray(ElementOf(m, aliases, u"AliasSets"), sets, at, 1);
                    InList(m, aliases, u"AliasSets", sets, at).Get<ScriptName>(u"Name") = name;
                }
                named.resize(size_t(sets.count)), keys.names.resize(size_t(sets.count));
                const float now = Field<float>(m, *WorldInfo(state), u"TimeSeconds");
                for (const auto& [word, value] : entries)
                {
                    const ScriptName alias = m.NameFrom(word);
                    auto& its = named[size_t(at)][alias];
                    its.clear();
                    keys.heard[{ at, alias }] = { kOnce, now };
                    for (const auto part : value | std::views::split(u'|'))
                    {
                        std::u16string key(part.begin(), part.end());
                        key = Trimmed(key.substr(0, key.find(u';')));
                        if (key.empty() || !IsOfGamepad(key))
                            continue;
                        const ScriptName its_name = m.NameFrom(key);
                        its.push_back(its_name);
                        keys.names[size_t(at)][{ its_name.index, 0 }] = alias;
                    }
                }
            }
            Field<bool>(m, input, u"bIsDirty") = true;
            Inside(m, aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy") = 0;
            return true;
        }

        // ---- Pictures ----
        // 82A35CB8: the path in "kind://path", with points
        std::u16string PathOfPicture(const std::u16string& address)
        {
            const size_t from = address.find(u"://");
            std::u16string path = from == std::u16string::npos ? address : address.substr(from + 3);
            std::ranges::replace(path, u'/', u'.');
            return path;
        }

        // 82A45C88, 82A363B8: has a picture loaded. Another in its place if it can't be is not written: the game has them all.
        void PreparePicture(ScriptMachine& m, EngineState& state, const std::u16string& address)
        {
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"OurGameGFx.OurGFxGameInfo");
            ScriptObject* const known = game ? m.Use(Field<ScriptObject*>(m, *game, u"AvatarCache")) : nullptr;
            if (!known)
                return;
            const size_t from = address.find(u"://");
            if (from == std::u16string::npos || address.find(u'.') == std::u16string::npos || !PictureAt(m, *known, address.substr(from + 3)))
                throw NotWritten("a key whose picture is not there");
        }

        // Function 284 of the pictures, 82C66C30 and 82A42020
        void ReadPictures(ScriptMachine& m, EngineState& state, ScriptObject& pictures, const std::u16string& section, const Entries& entries)
        {
            const std::u16string folded = Folded(section);
            if (folded == u"actionavatars")
                for (const auto& [name, address] : entries)
                {
                    PreparePicture(m, state, address);
                    state.action_pictures[&pictures][m.NameFrom(name)] = address;
                }
            else if (folded == u"inputavatars")
                for (const auto& [name, address] : entries)
                    if (!name.starts_with(u';') && IsOfGamepad(name))
                    {
                        PreparePicture(m, state, address);
                        state.key_pictures[&pictures][m.NameFrom(name)] = PathOfPicture(address);
                    }
        }

        // Function 388, 82A462A8
        void Forget(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& layers, ScriptObject& aliases, ScriptObject& pictures)
        {
            PlayerKeys& keys = KeysOfPlayer(state, input);
            keys.cross = -1, keys.cross_since = 0.0f;
            keys.directions.clear(), keys.commands.clear(), keys.names.clear(), keys.heard.clear();
            Clear(m, layers, u"Layers");
            Clear(m, aliases, u"AliasSets"); // 82A3CA98
            state.named_keys.erase(&aliases);
            Inside(m, aliases, u"ActiveAliasSet").Get<int32_t>(u"Dummy") = 0;
            state.key_pictures.erase(&pictures), state.action_pictures.erase(&pictures); // 82C6DD90
            Field<bool>(m, input, u"bIsDirty") = true;
        }
    }

    void MakeInputHelpers(ScriptMachine& m, ScriptObject& input)
    {
        for (const auto& [helper, cls] : { std::pair{ u"Layers", u"LayersClassName" }, { u"Aliases", u"AliasesClassName" }, { u"Avatars", u"AvatarsClassName" } })
            if (!Field<ScriptObject*>(m, input, helper))
            {
                const std::u16string name = m.World().Names().Text(Field<ScriptName>(m, input, cls));
                ScriptObject* const made = MakeHelper(m, name, input, name);
                Field<ScriptObject*>(m, input, helper) = made;
            }
    }

    void LoadKeySettings(ScriptMachine& m, EngineState& state, ScriptObject& input)
    {
        const SettingsFiles* const settings = m.World().Settings();
        const std::u16string file = SettingsFiles::FileFor(u"Input");
        const auto known = settings ? std::ranges::find_if(settings->Files(), [&](const SettingsFiles::File& f) { return Folded(f.name) == Folded(file); }) : std::deque<SettingsFiles::File>::const_iterator{};
        if (!settings || known == settings->Files().end())
            return;
        ScriptObject &layers = HelperOf(m, input, u"Layers"), &aliases = HelperOf(m, input, u"Aliases"), &pictures = HelperOf(m, input, u"Avatars");
        Forget(m, state, input, layers, aliases, pictures);
        for (const auto& [axis, stick] : SticksOfSettings(m))
            KeysOfPlayer(state, input).directions[axis] = { stick.as };
        for (const auto& [name, section] : known->sections | std::views::reverse) // 823068C8 puts each one before the others
            if (!ReadForLayers(m, input, layers, name, section.Entries()) && !ReadNames(m, state, input, aliases, name, section.Entries()))
                ReadPictures(m, state, pictures, name, section.Entries());
        ScriptObject* const controller = m.Use(Field<ScriptObject*>(m, input, u"Outer"));
        if (ScriptObject* const screens = controller ? m.Use(ScreensOf(m, *controller)) : nullptr; screens && !screens->pending_kill)
            Field<ScriptDelegate>(m, *screens, u"__OnNeedDisableInput__Delegate") = { &input, m.NameFrom(u"IgnoreInput") };
    }
}
