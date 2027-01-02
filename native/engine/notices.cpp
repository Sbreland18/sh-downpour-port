#include "notices.h"
#include "interface_clients.h"

#include "interface_films.h"
#include "player_settings.h"
#include "reach.h"
#include "sequences.h"
#include "sounds.h"
#include "speech.h"
#include "text.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;

    void PlayInterfaceSound(ScriptMachine& m, EngineState& state, ScriptObject* cue)
    {
        if (!cue || !state.audio)
            return;
        ScriptObject* const sound = m.MakeObject(m.Program().Find(u"Engine.AudioComponent"), state.audio, {}, nullptr);
        if (!sound)
            return;
        Field<ScriptObject*>(m, *sound, u"SoundCue") = cue;
        for (const char16_t* flag : { u"bAllowSpatialization", u"bStopWhenOwnerDestroyed", u"bNoReverb" })
            Field<bool>(m, *sound, flag) = false;
        for (const char16_t* flag : { u"bAutoDestroy", u"bIgnoreForFlushing", u"bIsUISound" })
            Field<bool>(m, *sound, flag) = true;
        StartSound(m, state, *sound);
    }

    namespace
    {
        // 82AE3008 (function 300): the screen's film is open and can be seen
        bool Shows(ScriptMachine& m, EngineState& state, ScriptObject& screen)
        {
            ScriptObject* const film = Field<ScriptObject*>(m, screen, u"Movie");
            return film && FilmShows(state, *film);
        }

        // What stands for a line that there is not: 82C53788
        std::u16string Unknown(ScriptMachine& m, const EngineState& state, ScriptName line) { return u"?" + state.language + u"?" + m.World().Names().Text(line) + u"?"; }

        // 82AE4178: one of the screen's own sounds
        void Sound(ScriptMachine& m, EngineState& state, ScriptObject& screen, const char16_t* name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, screen, u"Sounds");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = InList(m, screen, u"Sounds", all, i);
                if (one.Get<ScriptName>(u"Ident") != m.NameFrom(name))
                    continue;
                return PlayInterfaceSound(m, state, one.Get<ScriptObject*>(u"Sound"));
            }
        }

        // 82AE39D0 (function 348)
        void ShowText(ScriptMachine& m, EngineState& state, ScriptObject& screen, const std::u16string& text, float seconds)
        {
            constexpr int32_t kTipsSetting = 50;
            if (!GameOf(m, state) || PlayerSetting(m, state, kTipsSetting) <= 0) // function 1020 of the game, 82B67BC8
                return;
            const ScriptArray& all = Field<ScriptArray>(m, screen, u"PendingInfos");
            if (all.count < 2)
                throw ScriptError("a screen without a place for short texts");
            const Members place = InList(m, screen, u"PendingInfos", all, 1);
            place.Get<std::u16string>(u"Text") = text;
            place.Get<bool>(u"bIsPlainText") = true;
            place.Get<float>(u"Duration") = place.Get<float>(u"DisplayedFor") = seconds;
            Sound(m, state, screen, u"TipDisplay");
            place.Get<bool>(u"bIsDirty") = Field<bool>(m, screen, u"bIsDirty") = true;
        }

        std::vector<std::u16string> Split(const std::u16string& text, const char16_t* at) // 82356DD8: without the empty parts
        {
            std::vector<std::u16string> parts;
            const size_t length = std::char_traits<char16_t>::length(at);
            for (size_t from = 0; from <= text.size();)
            {
                const size_t to = std::min(text.find(at, from), text.size());
                if (to > from)
                    parts.push_back(text.substr(from, to - from));
                from = to + length;
            }
            return parts;
        }

        float Seconds(const std::u16string& time) // 82A04328: "00:01:02,500"
        {
            std::vector<std::u16string> parts = Split(time, u":");
            const size_t comma = parts.size() < 3 ? std::u16string::npos : parts[2].find(u',');
            if (comma == std::u16string::npos)
                throw ScriptError("a subtitle with a time that is none");
            parts[2][comma] = u'.';
            const float seconds = ParseFloat(parts[2]) + 0.0f;
            const float minutes = float(int32_t(uint32_t(ParseInt(parts[1])) * 60)) + seconds;
            return float(int32_t(uint32_t(ParseInt(parts[0])) * 3600)) + minutes;
        }

        struct Timed
        {
            std::u16string text;
            float from, to;
        };

        // 82A04040: a line whose parts each have their time; nothing for one that isn't written like that
        std::optional<std::vector<Timed>> TimedParts(const std::u16string& text)
        {
            constexpr const char16_t* kArrow = u"-->";
            constexpr size_t kLeast = 3; // so many letters at least has a line that goes on with the last one; a number has fewer
            const std::vector<std::u16string> lines = Split(text, u"\n");
            if (lines.size() < 3)
                return std::nullopt;
            std::vector<Timed> all;
            for (size_t i = 0; i < lines.size(); i++)
            {
                if (lines[i].find(kArrow) == std::u16string::npos)
                    continue;
                const std::vector<std::u16string> times = Split(lines[i], kArrow);
                if (times.size() < 2 || i + 1 >= lines.size())
                    throw ScriptError("a subtitle without its times or its text");
                Timed one{ lines[i + 1], Seconds(times[0]), Seconds(times[1]) };
                for (size_t k = i + 2; k < lines.size() && lines[k].size() >= kLeast; k++)
                    one.text += u"\n" + lines[k];
                all.push_back(std::move(one));
            }
            return all;
        }

        Members Track(ScriptMachine& m, ScriptObject& subtitles, int32_t i)
        {
            const ObjectVariable& tracks = VariableOf(m, *subtitles.type, u"Tracks");
            return Members(m, *tracks.structure, subtitles.data + tracks.offset + size_t(i) * tracks.element_size);
        }

        // 82AF6CF8
        Members NewPart(const Members& track)
        {
            ScriptArray& all = track.Get<ScriptArray>(u"Subtitles");
            InsertInArray(track.ElementOf(u"Subtitles"), all, all.count, 1);
            return track.InList(u"Subtitles", all.count - 1);
        }

        void Empty(const Members& track) { ResizeArray(track.ElementOf(u"Subtitles"), track.Get<ScriptArray>(u"Subtitles"), 0); } // 82AF6C70
    }

    ScriptObject* GameOf(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const info = WorldInfo(state); // none between two worlds: 82C49FE0
        return info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
    }

    ScriptObject* Notices(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const game = GameOf(m, state);
        return game ? Field<ScriptObject*>(m, *game, u"HUD") : nullptr;
    }

    std::u16string AddressOf(ScriptMachine& m, ScriptObject* resource)
    {
        if (!resource)
            return {};
        const char16_t* kind = u"img://";
        if (!As(m, resource, u"Engine.Texture"))
        {
            kind = u"gfx://";
            if (!As(m, resource, u"GFxUI.SwfMovie"))
            {
                ScriptObject* const player = As(m, resource, u"GFxUI.GFxMoviePlayer");
                ScriptObject* const film = player ? Field<ScriptObject*>(m, *player, u"MovieInfo") : nullptr;
                if (!film)
                    return PathOf(m, resource);
                resource = film;
            }
        }
        std::u16string path = PathOf(m, resource);
        std::replace(path.begin(), path.end(), u'.', u'/');
        return kind + path;
    }

    namespace
    {
        float KeySetting(ScriptMachine& m, const char16_t* name, float usual) // 82307020
        {
            const SettingsFiles* const files = m.World().Settings();
            const SettingsSection* const section = files ? files->Find(SettingsFiles::FileFor(u"Input"), u"OurGameInput.OurPlayerInput") : nullptr;
            const std::u16string* const value = section ? section->Find(name) : nullptr;
            return value ? float(std::strtod(std::string(value->begin(), value->end()).c_str(), nullptr)) : usual;
        }

        // 82ABB9A8: the picture for something to do ("Set:Name.Suffix"), or for it without its last part. `name` becomes the last one that was tried.
        ScriptObject* PictureNamed(ScriptMachine& m, EngineState& state, std::u16string& name)
        {
            for (;;)
            {
                const std::u16string bitmap = name + u".bitmap";
                if (ScriptObject* const found = PictureOfKeys(m, state, m.NameFrom(bitmap)); found && As(m, found, u"Engine.Texture2D"))
                    return name = bitmap, found;
                const size_t dot = name.rfind(u'.');
                if (dot == std::u16string::npos)
                    return nullptr;
                name.resize(dot);
            }
        }

        // 82ABBA90: "%input:Name%" in a text becomes the picture of the key for it
        std::u16string WithPictures(ScriptMachine& m, EngineState& state, const std::u16string& text)
        {
            static constexpr std::u16string_view kMark = u"%input:";
            std::u16string made;
            for (size_t from = 0;;)
            {
                const size_t mark = Folded(text).find(kMark, from);
                made += text.substr(from, mark == std::u16string::npos ? mark : mark - from);
                if (mark == std::u16string::npos)
                    return made.empty() ? text : made;
                const size_t end = text.find(u'%', mark + 1);
                if (end == std::u16string::npos)
                    throw ScriptError("a text with the name of a key that has no end"); // the original never gets out of it
                std::u16string name = text.substr(mark + kMark.size(), end - mark - kMark.size());
                if (ScriptObject* const picture = PictureNamed(m, state, name))
                {
                    const float size = KeySetting(m, u"InputAvatarSizeMultiplier", 100.0f), offset = KeySetting(m, u"InputAvatarVerticalOffset", 100.0f);
                    const float width = float(Field<int32_t>(m, *picture, u"SizeX")) / float(Field<int32_t>(m, *picture, u"SizeY")) * size;
                    made += u"<img src='" + AddressOf(m, picture) + WideText(std::format("' width='{:f}em' height='{:f}em' vspace='{:f}em'></img>", double(width), double(size), double(offset)));
                }
                else
                    made += u"<br/><br/>ERROR: Resource for '" + name + u"' doesn't exist!<br/><br/>";
                from = end + 1;
            }
        }
    }

    std::u16string LineOf(ScriptMachine& m, EngineState& state, ScriptName line)
    {
        const auto one = LineNamed(m, state, line);
        return one ? one->Get<std::u16string>(u"Text") : Unknown(m, state, line);
    }

    std::u16string TextOf(ScriptMachine& m, EngineState& state, ScriptName line)
    {
        static constexpr const char16_t* kLevels[] = { u"easy", u"normal", u"hard" };
        std::u16string text;
        if (ScriptObject* const game = GameOf(m, state)) // 82ABC020
            if (const uint8_t level = AdventureDifficulty(m, state, *game); level < std::size(kLevels))
                if (const auto one = LineNamed(m, state, m.NameFrom(m.World().Names().Text(line) + u"." + kLevels[level])))
                    text = one->Get<std::u16string>(u"Text");
        if (text.empty())
            text = LineOf(m, state, line);
        return WithPictures(m, state, text);
    }

    void HideHud(ScriptMachine& m, EngineState& state, ScriptObject& screen, bool at_once)
    {
        if (!Shows(m, state, screen) && !at_once)
            return;
        Field<bool>(m, screen, u"bPendingVisibility") = false;
        if (at_once)
            PutHudIntoEffect(m, state, screen);
        else
            Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void ShowHud(ScriptMachine& m, EngineState& state, ScriptObject& screen)
    {
        if (!Shows(m, state, screen))
            Field<bool>(m, screen, u"bPendingVisibility") = Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void PutHudIntoEffect(ScriptMachine& m, EngineState& state, ScriptObject& screen)
    {
        const auto wanted = [&] { return Field<bool>(m, screen, u"bPendingVisibility"); };
        if (Shows(m, state, screen) == wanted())
            return;
        ScriptObject*& film = Field<ScriptObject*>(m, screen, u"Movie");
        if (!film)
        {
            film = m.MakeObject(m.Program().Find(u"SHGame.SHHudMovie"), &screen, u"HudMovie", nullptr, uint64_t(1) << 46);
            ScriptObject& like = *m.Use(Field<ScriptObject*>(m, screen, u"MovieTemplate"));
            for (const char16_t* one : { u"MovieInfo", u"RenderTexture" })
                Field<ScriptObject*>(m, *film, one) = Field<ScriptObject*>(m, like, one);
            for (const char16_t* one : { u"RenderTextureMode", u"TimingMode" })
                Field<uint8_t>(m, *film, one) = Field<uint8_t>(m, like, one);
            StartMovie(m, state, *film, false);
            AdvanceFilm(m, state, *film, 0.0f);
        }
        PauseFilm(state, *film, !wanted());
        ShowFilm(m, state, *film, wanted());
    }

    void SetHudLayout(ScriptMachine& m, ScriptObject& screen, uint8_t layout)
    {
        Inside(m, screen, u"LayoutType").Get<int32_t>(u"PendingType") = layout;
        Field<bool>(m, screen, u"bIsDirty") = true;
    }

    uint8_t HudLayout(ScriptMachine& m, ScriptObject& screen) { return uint8_t(Inside(m, screen, u"LayoutType").Get<int32_t>(u"CurrentType")); }

    void ClearHudHints(ScriptMachine& m, ScriptObject& screen)
    {
        const Members hints = Inside(m, screen, u"PendingHints");
        ResizeArray(hints.ElementOf(u"Hints"), hints.Get<ScriptArray>(u"Hints"), 0);
        hints.Get<float>(u"Time") = 0.15f;
        hints.Get<bool>(u"bDisplayed") = false, hints.Get<bool>(u"bIsDirty") = true, Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void GiveHudActions(ScriptMachine& m, ScriptObject& screen, const std::vector<Members>& actions)
    {
        const Members pending = Inside(m, screen, u"PendingActions");
        ScriptArray& all = pending.Get<ScriptArray>(u"Actions");
        const ObjectVariable& element = pending.ElementOf(u"Actions");
        for (const Members& one : actions)
            if (one.Get<bool>(u"ShowHint"))
            {
                InsertInArray(element, all, all.count, 1);
                CopyValue(element, all.data + size_t(all.count - 1) * element.element_size, one.Data());
            }
        pending.Get<bool>(u"bDisplayed") = pending.Get<bool>(u"bIsDirty") = Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void ClearHudActions(ScriptMachine& m, ScriptObject& screen)
    {
        const Members pending = Inside(m, screen, u"PendingActions");
        ResizeArray(pending.ElementOf(u"Actions"), pending.Get<ScriptArray>(u"Actions"), 0);
        pending.Get<bool>(u"bDisplayed") = false;
        pending.Get<bool>(u"bIsDirty") = Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void ShowFoundThing(ScriptMachine& m, ScriptObject& screen, const std::u16string& text, ScriptObject* picture, float seconds)
    {
        const Members items = Inside(m, screen, u"PendingItems");
        ScriptArray& all = items.Get<ScriptArray>(u"Data");
        ResizeArray(items.ElementOf(u"Data"), all, all.count + 1);
        const Members one = items.InList(u"Data", all.count - 1);
        one.Get<std::u16string>(u"Text") = text;
        one.Get<bool>(u"bIsPlainText") = true;
        one.Get<std::u16string>(u"Image") = AddressOf(m, picture);
        one.Get<float>(u"Duration") = one.Get<float>(u"DisplayedFor") = seconds;
        float& longest = items.Get<float>(u"DisplayedFor");
        longest = longest - seconds >= 0.0f ? longest : seconds;
        items.Get<bool>(u"bIsDirty") = Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void ShowBriefText(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName line, float seconds)
    {
        if (Shows(m, state, screen))
            ShowText(m, state, screen, TextOf(m, state, line), seconds);
    }

    void ShowNewIcon(ScriptMachine& m, EngineState& state, ScriptObject& screen, const std::u16string& picture, bool with_sound)
    {
        const Members icons = Inside(m, screen, u"PendingNotifyIcons");
        ScriptArray& all = icons.Get<ScriptArray>(u"Icons");
        bool there = false; // 82390658
        for (int32_t i = 0; i < all.count && !there; i++)
            there = Folded(reinterpret_cast<std::u16string*>(all.data)[i]) == Folded(picture);
        if (!there)
        {
            InsertInArray(icons.ElementOf(u"Icons"), all, all.count, 1);
            reinterpret_cast<std::u16string*>(all.data)[all.count - 1] = picture;
        }
        icons.Get<float>(u"DisplayedFor") = 1.0f;
        if (Shows(m, state, screen) && with_sound)
            Field<float>(m, screen, u"NotifyAfter") = Field<float>(m, screen, u"NotifyDelay");
        Field<bool>(m, screen, u"bIsDirty") = true;
    }

    void ShowTask(ScriptMachine& m, ScriptObject& screen, ScriptName title, std::u16string picture, float seconds)
    {
        constexpr int32_t kTask = 2; // of the texts, the one about what there is to do
        const ScriptArray& all = Field<ScriptArray>(m, screen, u"PendingInfos");
        if (all.count <= kTask)
            throw ScriptError("a screen without a place for what there is to do");
        const Members one = InList(m, screen, u"PendingInfos", all, kTask);
        std::replace(picture.begin(), picture.end(), u'.', u'/');
        one.Get<ScriptName>(u"TextID") = title;
        one.Get<std::u16string>(u"Image") = std::move(picture);
        one.Get<float>(u"Duration") = one.Get<float>(u"DisplayedFor") = seconds;
        one.Get<bool>(u"bIsDirty") = Field<bool>(m, screen, u"bIsDirty") = true;
    }

    // 82AE2420
    void ShowSubtitle(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName line, float seconds, float from)
    {
        enum { kSpeech, kOthers, kSilent };
        ScriptObject* const subtitles = m.Use(Field<ScriptObject*>(m, screen, u"Subtitles"));
        if (!subtitles)
            return;
        Field<bool>(m, screen, u"bIsDirty") = true;
        if (line == ScriptName{})
            return;
        const auto what = LineNamed(m, state, line);
        const auto has = [&](const char16_t* flag) {
            const ScriptArray& flags = what->Get<ScriptArray>(u"Flags");
            const ScriptName* const all = reinterpret_cast<const ScriptName*>(flags.data);
            return std::find(all, all + flags.count, m.NameFrom(flag)) != all + flags.count;
        };
        const std::u16string text = what ? what->Get<std::u16string>(u"Text") : Unknown(m, state, line);
        int32_t which = kSpeech; // 82AE2150
        ScriptObject* const cue = what ? what->Get<ScriptObject*>(u"SoundCue") : nullptr;
        if (what)
            which = !cue ? kSilent : Folded(m.NameOf(cue)) == u"defaultspeechcue" ? kSpeech : kOthers;
        const bool speech = what && (cue || has(u"speech")), trimmed = speech && from > 0.0f;
        const Members track = Track(m, *subtitles, which);
        Empty(track);
        track.Get<float>(u"Elapsed") = 0.0f;
        track.Get<ScriptName>(u"TextID") = line;
        if (const auto parts = what && has(u"timing") ? TimedParts(text) : std::nullopt) // 82AE22D8
        {
            for (const Timed& part : *parts)
                if (part.to > from)
                {
                    const Members one = NewPart(track);
                    one.Get<std::u16string>(u"Text") = part.text;
                    one.Get<float>(u"StartTime") = part.from - from;
                    one.Get<float>(u"Duration") = part.to - part.from;
                    one.Get<bool>(u"bIsSpeech") = speech;
                    one.Get<bool>(u"bTrimLeft") = trimmed && track.Get<ScriptArray>(u"Subtitles").count == 1;
                }
            return;
        }
        const Members one = NewPart(track); // 82AE2250
        one.Get<std::u16string>(u"Text") = text;
        one.Get<float>(u"Duration") = seconds;
        one.Get<bool>(u"bIsSpeech") = speech;
        one.Get<bool>(u"bTrimLeft") = trimmed;
    }

    void HideSubtitle(ScriptMachine& m, ScriptObject& screen, ScriptName line)
    {
        ScriptObject* const subtitles = m.Use(Field<ScriptObject*>(m, screen, u"Subtitles"));
        if (!subtitles)
            return;
        const int32_t tracks = int32_t(VariableOf(m, *subtitles->type, u"Tracks").count);
        int32_t empty = 0;
        for (int32_t i = 0; i < tracks; i++)
        {
            const Members track = Track(m, *subtitles, i);
            if (line == ScriptName{} || track.Get<ScriptName>(u"TextID") == line)
                Empty(track);
            empty += track.Get<ScriptArray>(u"Subtitles").count == 0;
        }
        Field<bool>(m, *subtitles, u"bForceUpdate") = empty == tracks;
        Field<bool>(m, screen, u"bIsDirty") = true;
    }
}
