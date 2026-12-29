#include "input_hints.h"

#include "notices.h"

#include "player_settings.h"
#include "reach.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        struct Align // OurGameInput.InputLayer_Game.HintAlign
        {
            ScriptObject* object;
            ScriptName socket;
            std::array<float, 2> offset;
        };

        bool IsNone(ScriptName name) { return name == ScriptName{}; }
        void Clear(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }


        // 82A45B88: whether a key is one of a gamepad, or stands for one
        bool BeginsWith(const std::u16string& text, std::initializer_list<const char16_t*> with)
        {
            const std::u16string small = Folded(text);
            return std::ranges::any_of(with, [&](const char16_t* one) { return small.starts_with(one); });
        }
        bool IsOfGamepad(const std::u16string& key) { return BeginsWith(key, { u"xboxtypes", u"gamepad", u"sixaxis" }); }

        // 82A417C0 and 82A3E990: the keys that a name stands for, in one of the sets of such names or in the one that is in use
        const std::vector<ScriptName>* KeysOf(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName name, ScriptName set)
        {
            ScriptObject* const names = m.Use(Field<ScriptObject*>(m, input, u"Aliases"));
            if (!names)
                throw ScriptError("a player's input without names for its keys");
            const ScriptArray& sets = Field<ScriptArray>(m, *names, u"AliasSets");
            int32_t which = Inside(m, *names, u"ActiveAliasSet").Get<int32_t>(u"Dummy") - 1;
            if (!IsNone(set))
                for (which = 0; which < sets.count; which++)
                    if (InList(m, *names, u"AliasSets", sets, which).Get<ScriptName>(u"Name") == set)
                        break;
            const auto all = state.named_keys.find(names);
            if (which < 0 || all == state.named_keys.end() || size_t(which) >= all->second.size())
                return nullptr;
            const auto found = all->second[size_t(which)].find(name);
            return found == all->second[size_t(which)].end() ? nullptr : &found->second;
        }

        // OurGameInput.InputRule.RuleData
        struct Press
        {
            ScriptName alias;
            std::u16string kind;
            ScriptName text, icon;
            Align align{};
            bool shows = false;
        };

        Press PressFrom(const Members& from)
        {
            return { from.Get<ScriptName>(u"Alias"), from.Get<std::u16string>(u"InputAvatarSubtype"), from.Get<ScriptName>(u"ActionTextID"), from.Get<ScriptName>(u"ActionAvatar"), from.Get<Align>(u"HintAlign"), from.Get<bool>(u"bShowHint") };
        }

        // Function 340 of a rule: what the player can press for it. The original leaves out what is there already; only one that rolls has two, which differ.
        std::vector<Press> PressesFor(ScriptMachine& m, ScriptObject& rule)
        {
            if (Is(m, rule, u"OurGameInput.InputRule_SimpleInput")) // 82A4AF30
                return { PressFrom(Inside(m, rule, u"Data")) };
            if (Is(m, rule, u"OurGameInput.InputRule_SimpleSequence")) // 82A4B190
            {
                const ScriptArray& all = Field<ScriptArray>(m, rule, u"Rules");
                const int32_t now = Field<int32_t>(m, rule, u"CurrentRule");
                return now < 0 || now >= all.count ? std::vector<Press>{} : std::vector{ PressFrom(InList(m, rule, u"Rules", all, now)) };
            }
            if (!Is(m, rule, u"OurGameInput.InputRule_Roll")) // 82882AD0
                return {};
            const auto named = [&](const char16_t* name) { return m.NameFrom(name); }; // 82A4AB30
            const bool left = Field<uint8_t>(m, rule, u"Controller") == 0;
            Press one{ named(left ? u"XboxTypeS_LeftThumbstick" : u"XboxTypeS_RightThumbstick"), Field<std::u16string>(m, rule, u"InputAvatarSubtype"), Field<ScriptName>(m, rule, u"ActionTextID"),
                       Field<ScriptName>(m, rule, u"ActionAvatar"), Field<Align>(m, rule, u"HintAlign"), Field<bool>(m, rule, u"bShowHint") };
            if (one.kind.empty())
                one.kind = Field<uint8_t>(m, rule, u"Direction") == 0 ? u"RollCW" : u"RollCCW";
            Press other = one;
            other.alias = named(left ? u"Wasd" : u"Arrows");
            return { one, other };
        }

        // 82C67948: the hint for a rule, the first that a gamepad has a key for
        void AddHint(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& rule, ScriptName set)
        {
            for (const Press& one : PressesFor(m, rule))
            {
                if (!one.shows)
                    continue;
                std::u16string name = m.World().Names().Text(one.alias);
                if (!IsOfGamepad(name)) // 82C67DE0
                {
                    const std::vector<ScriptName>* const keys = KeysOf(m, state, input, one.alias, set);
                    if (!keys || std::ranges::none_of(*keys, [&](ScriptName key) { return IsOfGamepad(m.World().Names().Text(key)); }))
                        continue;
                }
                if (BeginsWith(name, { u"sixaxis" })) // 82A45C28
                    continue;
                if (!one.kind.empty())
                    name = m.World().Names().Text(m.NameFrom(name + u"." + one.kind));
                ScriptArray& all = Field<ScriptArray>(m, input, u"PendingHints");
                InsertInArray(ElementOf(m, input, u"PendingHints"), all, all.count, 1);
                const Members hint = InList(m, input, u"PendingHints", all, all.count - 1);
                hint.Get<ScriptName>(u"Input") = m.NameFrom(m.World().Names().Text(set) + u":" + name);
                hint.Get<ScriptName>(u"Action") = one.text, hint.Get<ScriptName>(u"ActionIcon") = one.icon;
                hint.Get<bool>(u"bShowHint") = true, hint.Get<bool>(u"bNotActive") = Field<ScriptArray>(m, rule, u"AcceptableEvents").count == 0;
                hint.Get<Align>(u"HintAlign") = one.align;
                return;
            }
        }

        // 82C66DA8: whether hints are wanted: always for what a scene asks for, and for what lies about only if the player wants them
        bool WantsHints(ScriptMachine& m, EngineState& state, const ScriptObject& layer)
        {
            constexpr uint8_t kHard = 2;
            constexpr int32_t kHintsSetting = 55;
            if (Folded(m.NameOf(&layer)) == u"rules")
                return true;
            ScriptObject* const game = GameOf(m, state);
            return !(game && AdventureDifficulty(m, state, *game) >= kHard) && PlayerSetting(m, state, kHintsSetting) > 0;
        }

        // 82C6BB20
        bool Differ(ScriptMachine& m, ScriptObject& input)
        {
            const ScriptArray &shown = Field<ScriptArray>(m, input, u"CurrentHints"), &wanted = Field<ScriptArray>(m, input, u"PendingHints");
            if (shown.count != wanted.count)
                return true;
            for (int32_t i = 0; i < shown.count; i++)
            {
                const Members a = InList(m, input, u"CurrentHints", shown, i), b = InList(m, input, u"PendingHints", wanted, i);
                const auto same = [&](const char16_t* name) { return a.Get<ScriptName>(name) == b.Get<ScriptName>(name); };
                const auto same_flag = [&](const char16_t* name) { return a.Get<bool>(name) == b.Get<bool>(name); };
                const Members at = a.Inside(u"HintAlign"), bt = b.Inside(u"HintAlign");
                const auto &from = at.Get<std::array<float, 2>>(u"Offset"), &to = bt.Get<std::array<float, 2>>(u"Offset");
                if (!same(u"Input") || !same(u"Action") || !same(u"ActionIcon") || Folded(a.Get<std::u16string>(u"CustomIcon")) != Folded(b.Get<std::u16string>(u"CustomIcon")) || !same_flag(u"bShowHint") ||
                    !same_flag(u"bNotActive") || at.Get<ScriptObject*>(u"Object") != bt.Get<ScriptObject*>(u"Object") || at.Get<ScriptName>(u"Socket") != bt.Get<ScriptName>(u"Socket") || from != to)
                    return true;
            }
            return false;
        }

        // 82C6DE48: the picture for what the player can do
        std::u16string PictureFor(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName what)
        {
            ScriptObject* const pictures = As(m, Field<ScriptObject*>(m, input, u"Avatars"), u"SHGame.SHInputAvatars");
            const auto all = state.action_pictures.find(pictures);
            if (!pictures || all == state.action_pictures.end())
                return {};
            const auto found = all->second.find(what);
            return found == all->second.end() ? std::u16string{} : found->second;
        }

        // 82C67448
        void Show(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& screen)
        {
            const Members hints = Inside(m, screen, u"PendingHints");
            ScriptArray& on_screen = hints.Get<ScriptArray>(u"Hints");
            const ObjectVariable& element = hints.ElementOf(u"Hints");
            ResizeArray(element, on_screen, 0); // function 328, 82AE34E8
            hints.Get<float>(u"Time") = 0.15f;
            hints.Get<bool>(u"bDisplayed") = false, hints.Get<bool>(u"bIsDirty") = true, Field<bool>(m, screen, u"bIsDirty") = true;
            const ScriptArray& all = Field<ScriptArray>(m, input, u"CurrentHints");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members from = InList(m, input, u"CurrentHints", all, i);
                if (!from.Get<bool>(u"bShowHint"))
                    continue;
                if (!from.Get<std::u16string>(u"CustomIcon").empty()) // 82A45C88
                    throw NotWritten("a hint with a picture of its own");
                InsertInArray(element, on_screen, on_screen.count, 1); // function 320, 82AE3420
                const Members to = hints.InList(u"Hints", on_screen.count - 1);
                to.Get<ScriptName>(u"Input") = from.Get<ScriptName>(u"Input"), to.Get<ScriptName>(u"ActionName") = from.Get<ScriptName>(u"Action");
                const ScriptName icon = from.Get<ScriptName>(u"ActionIcon");
                to.Get<std::u16string>(u"ActionIcon") = IsNone(icon) ? std::u16string{} : PictureFor(m, state, input, icon);
                to.Get<Align>(u"Align") = from.Get<Align>(u"HintAlign");
                to.Get<bool>(u"bNotActive") = from.Get<bool>(u"bNotActive");
                hints.Get<float>(u"Time") = 0.0f, hints.Get<bool>(u"bDisplayed") = true;
            }
        }
    }

    void RuleHasCome(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptObject& rule)
    {
        constexpr uint8_t kSeeThrough = 2, kFinished = 1; // of OurGameInput.InputRule.ERuleTransparency and ERuleState
        ScriptObject* const layer = m.Use(Field<ScriptObject*>(m, rule, u"Owner"));
        if (!layer)
            throw ScriptError("something to press that belongs to no layer");
        Clear(m, input, u"PendingHints");
        if (WantsHints(m, state, *layer)) // 82C677F8
        {
            const ScriptName set = Inside(m, *layer, u"ActiveCommandSet").Get<ScriptName>(u"InputAliases");
            const ScriptArray& rules = Field<ScriptArray>(m, *layer, u"Rules");
            for (int32_t i = 0; i < rules.count; i++)
            {
                ScriptObject* const one = m.Use(At(rules, i));
                if (!one)
                    continue;
                const uint8_t transparency = Field<uint8_t>(m, *one, u"Transparency");
                if (Field<uint8_t>(m, *one, u"State") == kFinished && transparency != kSeeThrough && Field<uint8_t>(m, *one, u"Result") != 0)
                    continue;
                AddHint(m, state, input, *one, set);
                if (transparency == 0) // it hides those behind it
                    break;
            }
        }
        Field<std::u16string>(m, input, u"LastLayerName") = m.NameOf(layer);
    }

    void RulesHaveGone(ScriptMachine& m, ScriptObject& input, ScriptObject& layer)
    {
        std::u16string& last = Field<std::u16string>(m, input, u"LastLayerName");
        if (Folded(last) != Folded(m.NameOf(&layer)))
            return;
        last.clear();
        Clear(m, input, u"PendingHints");
    }

    ScriptName NamedKeys::With(ScriptMachine& m, ScriptName key) const { return suffix.empty() ? key : m.NameFrom(m.World().Names().Text(key) + u"." + suffix); }

    NamedKeys KeysNamed(ScriptMachine& m, EngineState& state, ScriptObject& input, ScriptName name)
    {
        NamedKeys found;
        std::u16string text = m.World().Names().Text(name);
        ScriptName set{};
        if (const size_t at = text.find(u':'); at != std::u16string::npos)
            set = m.NameFrom(text.substr(0, at)), text = text.substr(at + 1);
        if (const size_t at = text.find(u'.'); at != std::u16string::npos)
            found.suffix = text.substr(at + 1), text = text.substr(0, at);
        found.name = m.NameFrom(text);
        if (const std::vector<ScriptName>* const keys = KeysOf(m, state, input, found.name, set))
            found.keys = *keys;
        return found;
    }

    ScriptName GamepadKeyOf(ScriptMachine& m, const std::vector<ScriptName>& keys)
    {
        const auto one = std::ranges::find_if(keys, [&](ScriptName key) { const std::u16string text = m.World().Names().Text(key); return IsOfGamepad(text) && !BeginsWith(text, { u"sixaxis" }); }); // 82A45C28
        return one != keys.end() ? *one : keys.empty() ? ScriptName{} : keys[0];
    }

    std::vector<ScriptName> GamepadKeysFor(ScriptMachine& m, EngineState& state, ScriptObject& input, const std::vector<ScriptName>& names)
    {
        std::vector<ScriptName> found;
        for (const ScriptName one : names)
        {
            NamedKeys its = KeysNamed(m, state, input, one);
            if (its.keys.empty())
                its.keys = { its.name };
            for (const ScriptName key : its.keys)
                if (const ScriptName whole = its.With(m, key); std::ranges::find(found, whole) == found.end())
                    found.push_back(whole);
        }
        std::erase_if(found, [&](ScriptName key) { return !IsOfGamepad(m.World().Names().Text(key)); });
        return found;
    }

    void UpdateHints(ScriptMachine& m, EngineState& state, ScriptObject& input)
    {
        ScriptObject* const game = GameOf(m, state); // 82AE2C48
        ScriptObject* const screen = game ? m.Use(Field<ScriptObject*>(m, *game, u"HUD")) : nullptr;
        if (!screen)
            return;
        bool& changed = Field<bool>(m, input, u"bNeedsUpdateHud");
        changed = changed || Differ(m, input);
        constexpr uint8_t kWithHints = 2;
        if (uint8_t(Inside(m, *screen, u"LayoutType").Get<int32_t>(u"CurrentType")) != kWithHints)
        {
            changed = true;
            return;
        }
        if (!changed)
            return;
        ScriptArray &shown = Field<ScriptArray>(m, input, u"CurrentHints"), &wanted = Field<ScriptArray>(m, input, u"PendingHints");
        const ObjectVariable& element = ElementOf(m, input, u"CurrentHints");
        ResizeArray(element, shown, wanted.count); // 82A4B720
        for (int32_t i = 0; i < wanted.count; i++)
            CopyValue(element, reinterpret_cast<std::byte*>(shown.data) + i * element.element_size, reinterpret_cast<const std::byte*>(wanted.data) + i * element.element_size);
        Show(m, state, input, *screen);
        changed = false;
    }
}
