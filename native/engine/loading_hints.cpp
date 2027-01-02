#include "loading_hints.h"

#include "engine.h"
#include "level_steps.h"
#include "notices.h"
#include "player_settings.h"
#include "saving.h"
#include "sequences.h"
#include "speech.h"

#include <algorithm>
#include <span>
#include <string_view>

namespace Native
{
    namespace
    {
        using Texts = std::vector<std::u16string>;

        std::u16string OneOf(const Texts& all, const std::function<int32_t()>& random) { return all.empty() ? std::u16string() : all[size_t(random()) % all.size()]; } // 82B64258

        std::u16string Digits(int32_t number)
        {
            const std::string digits = std::to_string(number);
            return { digits.begin(), digits.end() };
        }

        // The tags of a line, as "map_docks"
        struct Tags
        {
            Texts all; // in small letters, as the original makes them
            bool Has(std::u16string_view kind) const // 82B64128
            {
                return std::ranges::any_of(all, [&](const std::u16string& tag) { return tag.starts_with(kind); });
            }
            bool Fit(std::u16string_view kind, const std::u16string& what) const // 82B63F28: what it is about is a part of `what`
            {
                return !what.empty() && std::ranges::any_of(all, [&](const std::u16string& tag) { return tag.starts_with(kind) && what.find(tag.substr(kind.size())) != what.npos; });
            }
        };
    }

    std::u16string LoadingHints::Choose(const std::function<int32_t()>& random) const
    {
        const auto first = [&]() -> const Texts& {
            if (const int32_t chance = random() % 100; !special.empty() && chance > 10)
                return special;
            const int32_t chance = random() % 100;
            return !rare.empty() && chance <= 1 ? rare : usual;
        };
        if (std::u16string one = OneOf(first(), random); !one.empty())
            return one;
        if (std::u16string one = OneOf(of_chapter, random); !one.empty())
            return one;
        return OneOf(for_all, random);
    }

    std::u16string ChapterOfHints(ScriptMachine& m, EngineState& state)
    {
        static constexpr const char16_t* kCommon = u"common";
        if (!Steps::As(m, state.engine, u"OurEngine.OurEngine"))
            return kCommon;
        return OptionOf(Inside(m, *state.engine, u"LastURL"), u"chapter=").value_or(kCommon);
    }

    std::u16string Killer(ScriptMachine& m, EngineState& state)
    {
        if (ScriptObject* const player = FirstPlayer(m, state))
            if (ScriptObject* const person = Steps::As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPawn"); person && Field<int32_t>(m, *person, u"Health") > 0)
                return {};
        const std::u16string deaths = PlayerText(m, state, 51); // "Name#Times", which the death screen counts
        const size_t mark = deaths.rfind(u'#');
        return mark == deaths.npos || ParseInt(deaths.substr(mark + 1)) < 3 ? std::u16string() : Folded(deaths.substr(0, mark));
    }

    LoadingHints HintsFor(ScriptMachine& m, EngineState& state, const std::u16string& chapter, const std::u16string& killer)
    {
        LoadingHints hints;
        for (int32_t i = 1;; i++)
        {
            const auto line = LineNamed(m, state, m.NameFrom(u"help.loading." + Digits(i)));
            if (!line)
                break;
            const ScriptArray& names = line->Get<ScriptArray>(u"Tags");
            Tags tags;
            for (const ScriptName one : std::span(reinterpret_cast<const ScriptName*>(names.data), size_t(names.count)))
                tags.all.push_back(Folded(m.World().Names().Text(one)));
            const std::u16string& text = line->Get<std::u16string>(u"Text");
            const bool here = !tags.Has(u"map_") || tags.Fit(u"map_", chapter);
            if (!here)
                continue;
            if (!tags.Has(u"monster_"))
                (tags.Has(u"rare") ? hints.rare : hints.usual).push_back(text);
            else if (tags.Fit(u"monster_", killer))
                hints.special.push_back(text);
        }
        const auto others = [&](const std::u16string& of) { // 82A3BE80
            Texts all;
            for (int32_t i = 1;; i++)
            {
                const std::u16string text = TextOf(m, state, m.NameFrom(u"help.loading." + of + u"." + Digits(i)));
                if (text.starts_with(u'?')) // there is no such line
                    return all;
                if (!text.empty())
                    all.push_back(text);
            }
        };
        hints.of_chapter = others(chapter), hints.for_all = others(u"common");
        return hints;
    }

    std::u16string LoadingWord(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const saves = SaveManager(m, state);
        const bool is_saved = (saves && Field<bool>(m, *saves, u"SaveInProgress")) || state.turn.save_shows > 0.0f;
        return TextOf(m, state, m.NameFrom(is_saved ? u"general.saving" : u"general.loading"));
    }
}
