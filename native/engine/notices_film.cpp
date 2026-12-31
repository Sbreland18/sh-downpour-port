// What the film of the notices on the screen (SHGame.SHHudMovie) is told: function 292 of SHGame.SHHudWorker, 82AE2D00.

#include "film_texts.h"
#include "input_hints.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "notices.h"
#include "player_settings.h"
#include "scalar_math.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Layout : uint8_t { kSmallest, kCompact, kNormal };

        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }
        void Tell(ScriptMachine& m, EngineState& state, ScriptObject& film, const std::u16string& function, Answers values) // 82ABD168, 82ABD238
        {
            values.insert(values.begin(), Flash::Value(function));
            TellFilm(m, state, film, u"call", values);
        }

        std::u16string Address(const std::u16string& picture) { return Replaced(picture, u".", u"/"); }

        std::u16string WithPlaces(float v) // %f
        {
            char text[64];
            return std::u16string(text, text + std::snprintf(text, sizeof(text), "%f", double(v)));
        }

        void TellInfo(ScriptMachine& m, EngineState& state, ScriptObject& film, const std::u16string& function, const std::u16string& words, bool plain, const std::u16string& picture, float seconds) // 82AE1C58
        {
            std::u16string text;
            Say(text, plain ? u"text" : u"htmlText", words);
            Say(text, u"image", Address(picture));
            Say(text, u"time", WithPlaces(seconds));
            Tell(m, state, film, function, { Flash::Value(text) });
        }
        void TellInfo(ScriptMachine& m, EngineState& state, ScriptObject& film, const std::u16string& function, const Members& info)
        {
            const ScriptName line = info.Get<ScriptName>(u"TextID");
            TellInfo(m, state, film, function, line == ScriptName{} ? info.Get<std::u16string>(u"Text") : TextOf(m, state, line), info.Get<bool>(u"bIsPlainText"), info.Get<std::u16string>(u"Image"),
                     info.Get<float>(u"Duration"));
        }

        bool HasPlace(const Members& hint) // it stands beside something, not in the list
        {
            const Members at = hint.Inside(u"Align");
            return std::any_of(at.Data(), at.Data() + 12, [](std::byte b) { return b != std::byte{}; });
        }

        void TellHints(ScriptMachine& m, EngineState& state, ScriptObject& film, const std::vector<Members>& hints) // 82AE13B8
        {
            Answers all;
            for (const Members& one : hints)
            {
                if (HasPlace(one)) // 82AE1898
                    throw NotWritten("a hint of a key beside something in the level");
                const ScriptName line = one.Get<ScriptName>(u"ActionName");
                const std::u16string key = AddressOf(m, PictureOfKeys(m, state, one.Get<ScriptName>(u"Input")));
                std::u16string text;
                Say(text, u"text", line == ScriptName{} ? std::u16string() : TextOf(m, state, line));
                Say(text, u"image", key);
                Say(text, u"images", u"[" + key + u"," + Address(one.Get<std::u16string>(u"ActionIcon")) + u"," + Address(one.Get<std::u16string>(u"CustomIcon")) + u"]");
                Say(text, u"visible", true);
                Say(text, u"active", !one.Get<bool>(u"bNotActive"));
                all.push_back(Flash::Value(text));
            }
            Tell(m, state, film, u"SetHints", all);
        }

        void TellLayout(ScriptMachine& m, EngineState& state, ScriptObject& film, int32_t which) // 82AE12B8
        {
            constexpr const char16_t* kNames[]{ u"minimal", u"compact", u"normal" };
            if (uint32_t(which) >= std::size(kNames))
                return m.Warn("notices of no known layout");
            std::u16string text;
            Say(text, u"name", kNames[which]);
            Say(text, u"value", Number(which));
            Tell(m, state, film, u"SetLayoutType", { Flash::Value(text) });
        }

        std::vector<Members> AllOf(const Members& of, const char16_t* list)
        {
            std::vector<Members> out;
            for (int32_t i = 0; i < of.Get<ScriptArray>(list).count; i++)
                out.push_back(of.InList(list, i));
            return out;
        }

        // What of its time is left; whether anything is
        bool GoesOn(float& left, float seconds)
        {
            const float now = left - seconds;
            left = -now >= 0.0f ? 0.0f : now;
            return left > 0.0f;
        }

        // 82AE27C0: whether subtitles are there at all
        bool TellSubtitles(ScriptMachine& m, EngineState& state, ScriptObject& subtitles, ScriptObject& film, ScriptObject& controller, float seconds)
        {
            const ObjectVariable& tracks = VariableOf(m, *subtitles.type, u"Tracks");
            const auto track = [&](uint32_t i) { return Members(m, *tracks.structure, subtitles.data + tracks.offset + size_t(i) * tracks.element_size); };
            bool& anyway = Field<bool>(m, subtitles, u"bForceUpdate");
            bool any = anyway;
            for (uint32_t i = 0; i < tracks.count; i++)
                any = any || track(i).Get<ScriptArray>(u"Subtitles").count > 0;
            if (!any || !GameOf(m, state))
                return false;
            const bool wanted = PlayerSetting(m, state, int32_t(Setting::Subtitles)) > 0; // function 1012 of the game
            std::u16string text;
            float stays = 0.0f;
            if (!Field<bool>(m, controller, u"bCinematicMode") || !WorldWaits(m, state))
            {
                bool shows = false; // only one of the tracks
                for (uint32_t i = 0; i < tracks.count; i++)
                {
                    const Members own = track(i);
                    ScriptArray& all = own.Get<ScriptArray>(u"Subtitles");
                    float& elapsed = own.Get<float>(u"Elapsed");
                    for (int32_t k = all.count - 1; k >= 0; k--)
                        if (const Members one = own.InList(u"Subtitles", k); one.Get<float>(u"Duration") + one.Get<float>(u"StartTime") < elapsed)
                            RemoveFromArray(own.ElementOf(u"Subtitles"), all, k, 1);
                    elapsed += seconds;
                    if (all.count == 0)
                        continue;
                    const Members first = own.InList(u"Subtitles", 0);
                    bool& active = first.Get<bool>(u"bActive");
                    if (shows)
                    {
                        active = false;
                        continue;
                    }
                    if (!active)
                    {
                        const float until = first.Get<float>(u"StartTime") - elapsed, whole = first.Get<float>(u"Duration");
                        if (until > 0.0f || (first.Get<bool>(u"bIsSpeech") && !wanted))
                            continue;
                        stays = whole + until;
                        text = first.Get<std::u16string>(u"Text");
                        if (first.Get<bool>(u"bTrimLeft") && std::fabs(until) > 0.2f) // it began a while ago: from a word on
                        {
                            const int32_t length = int32_t(text.size()), from = WholeNumber(std::floor(stays / whole * float(length) + 0.5f));
                            const size_t space = from > 0 ? text.rfind(u' ', size_t(from) - 1) : std::u16string::npos;
                            if (space != std::u16string::npos)
                                text = u"..." + text.substr(space);
                        }
                        active = true;
                    }
                    shows = true;
                }
            }
            if (anyway || !text.empty())
                TellInfo(m, state, film, u"SetSubtitles", text, true, {}, stays);
            anyway = false;
            return true;
        }

        bool BagIsOpen(ScriptMachine& m, EngineState& state) // function 296 of an SHGame.SHInventoryUI, 82AE0590
        {
            ScriptObject* const game = GameOf(m, state);
            ScriptObject* const bag = game ? Of(m, *game, u"Inventory") : nullptr;
            ScriptObject* const screen = bag ? Of(m, *bag, u"ScreenTemplate") : nullptr;
            ScriptObject* const player = screen ? FirstPlayer(m, state) : nullptr;
            ScriptObject* const screens = player ? ScreensOf(m, *player) : nullptr;
            return screens && ScreenIsOpen(m, *screens, Field<ScriptName>(m, *screen, u"Name"));
        }

        bool TellInfos(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptObject& film, float seconds) // 82AE3290
        {
            constexpr int32_t kAtOnce = 4;
            float& wait = state.notices_wait;
            if (BagIsOpen(m, state))
                return wait = 0.1f, true;
            if (wait -= seconds; wait > 0.0f)
                return true;
            wait = 0.0f;
            bool more = false;
            const ScriptArray& all = Field<ScriptArray>(m, screen, u"PendingInfos");
            for (int32_t i = 0, count = std::min(all.count, kAtOnce); i < count; i++)
            {
                const Members one = InList(m, screen, u"PendingInfos", all, i);
                more = GoesOn(one.Get<float>(u"DisplayedFor"), seconds) || more;
                bool& changed = one.Get<bool>(u"bIsDirty");
                if (const std::u16string function = one.Get<std::u16string>(u"Callback"); changed && !function.empty())
                {
                    TellInfo(m, state, film, function, one);
                    changed = false;
                }
            }
            return more;
        }
    }

    void TellNotices(ScriptMachine& m, EngineState& state, ScriptObject& screen, float seconds)
    {
        PutHudIntoEffect(m, state, screen);
        ScriptObject* const movie = Of(m, screen, u"Movie");
        if (!movie || !FilmShows(state, *movie))
            return;
        ScriptObject& film = *movie;
        bool& changed = Field<bool>(m, screen, u"bIsDirty");
        changed = false;
        seconds = -seconds >= 0.0f ? 0.0f : seconds;
        if (float& after = Field<float>(m, screen, u"NotifyAfter"); after > 0.0f)
            if (after -= seconds; !(after > 0.0f))
                PlayOfScreen(m, state, screen, Field<ScriptName>(m, screen, u"NotifyIconSound")); // 82AE4178
        ScriptObject* const controller = FirstPlayer(m, state);
        if (!controller)
            return;
        if (Field<bool>(m, *controller, u"bIsExternalUIOpen"))
        {
            PauseFilm(state, film, true);
            changed = true;
            return;
        }

        const Members layout = Inside(m, screen, u"LayoutType");
        int32_t& now = layout.Get<int32_t>(u"CurrentType");
        if (const int32_t next = layout.Get<int32_t>(u"PendingType"); now != next)
        {
            now = next;
            if (now == kNormal)
                Tell(m, state, film, u"SetActions", {});
            else
                TellHints(m, state, film, {});
            TellLayout(m, state, film, now);
        }
        const uint8_t kind = uint8_t(now); // function 312, 82AE33F8

        if (const Members hints = Inside(m, screen, u"PendingHints"); kind == kNormal && hints.Get<bool>(u"bIsDirty")) // 82AE3588
        {
            float& time = hints.Get<float>(u"Time");
            if (time -= seconds; time > 0.0f)
                changed = true;
            else
            {
                TellHints(m, state, film, AllOf(hints, u"Hints"));
                ScriptArray& all = hints.Get<ScriptArray>(u"Hints");
                for (int32_t i = all.count - 1; i >= 0; i--)
                    if (!HasPlace(hints.InList(u"Hints", i)))
                        RemoveFromArray(hints.ElementOf(u"Hints"), all, i, 1);
                hints.Get<bool>(u"bIsDirty") = all.count > 0;
            }
        }
        if (const Members actions = Inside(m, screen, u"PendingActions"); actions.Get<bool>(u"bIsDirty"))
        {
            ScriptArray& all = actions.Get<ScriptArray>(u"Actions");
            if (kind == kCompact)
            {
                Answers texts;
                for (const Members& one : AllOf(actions, u"Actions"))
                    texts.push_back(Flash::Value(ActionText(m, state, one)));
                Tell(m, state, film, u"SetActions", texts); // 82AE1A60
            }
            ResizeArray(actions.ElementOf(u"Actions"), all, 0);
            actions.Get<bool>(u"bIsDirty") = false;
        }
        if (const Members items = Inside(m, screen, u"PendingItems"); kind == kNormal) // 82AE3E48
        {
            changed = GoesOn(items.Get<float>(u"DisplayedFor"), seconds) || changed;
            if (items.Get<bool>(u"bIsDirty"))
            {
                ScriptArray& all = items.Get<ScriptArray>(u"Data");
                while (all.count > 0) // the newest first
                {
                    TellInfo(m, state, film, u"SetItems", items.InList(u"Data", all.count - 1));
                    ResizeArray(items.ElementOf(u"Data"), all, all.count - 1);
                }
                items.Get<bool>(u"bIsDirty") = false;
            }
        }
        const Members icons = Inside(m, screen, u"PendingNotifyIcons");
        changed = GoesOn(icons.Get<float>(u"DisplayedFor"), seconds) || changed;
        if (ScriptArray& all = icons.Get<ScriptArray>(u"Icons"); all.count > 0) // 82AE1DD8
        {
            Answers pictures;
            for (int32_t i = 0; i < all.count; i++)
                pictures.push_back(Flash::Value(Address(reinterpret_cast<const std::u16string*>(all.data)[i])));
            Tell(m, state, film, u"SetNotifyIcons", pictures);
            ResizeArray(icons.ElementOf(u"Icons"), all, 0);
        }
        if (ScriptObject* const subtitles = Of(m, screen, u"Subtitles"))
            changed = TellSubtitles(m, state, *subtitles, film, *controller, seconds) || changed;
        changed = TellInfos(m, state, screen, film, seconds) || changed;
        if (Field<ScriptArray>(m, film, u"Components").count > 0) // 82AE0EE0
            throw NotWritten("hints of keys beside something in the level");
        PauseFilm(state, film, false);
    }
}
