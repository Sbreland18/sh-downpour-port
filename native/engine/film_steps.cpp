#include "interface_films.h"

#include "fields.h"
#include "level_steps.h"
#include "sequences.h"

#include <cmath>
#include <string>

// SeqAct_OpenGFxMovieWithLod: a film on something in the level, such as a television, once for a texture
// seen from far away and once for one seen from nearby. Its material blends between the two.
namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint64_t kOfOneRun = uint64_t(1) << 46; // never stored
        enum Sight : uint8_t { Far, Coming, Near_, Going };  // State
        constexpr int32_t kFar = 0, kNear = 1;            // of Players

        ScriptObject*& Player(ScriptMachine& m, ScriptObject& op, int32_t which)
        {
            const ObjectVariable& v = VariableOf(m, *op.type, u"Players");
            return *reinterpret_cast<ScriptObject**>(op.data + v.offset + size_t(which) * v.element_size);
        }

        float Distance(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEE810: from the player to what the step is about
        {
            ScriptObject* const player = FirstPlayer(m, state);
            if (!player)
                return 0.0f;
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            ScriptObject* const thing = As(m, targets.count > 0 ? At(targets, 0) : throw ScriptError("a film on nothing"), u"Engine.Actor");
            if (!thing)
                return 0.0f;
            ScriptObject* const body = Field<ScriptObject*>(m, *player, u"Pawn");
            const auto &from = Field<std::array<float, 3>>(m, body ? *body : *player, u"Location"), &to = Field<std::array<float, 3>>(m, *thing, u"Location");
            const float x = to[0] - from[0], y = to[1] - from[1], z = to[2] - from[2];
            return std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
        }

        void Blend(ScriptMachine& m, ScriptObject& op, float value)
        {
            float& now = Field<float>(m, op, u"BlendValue");
            if (now == value)
                return;
            now = value;
            ScriptObject* const material = m.Use(Field<ScriptObject*>(m, op, u"MaterialInstance"));
            SetMaterialNumber(m, material ? *material : throw ScriptError("a film in the level without its material"), Field<ScriptName>(m, op, u"BlendVariableName"), value);
        }

        void Tick(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds) // 82AEE8C0
        {
            float& elapsed = Field<float>(m, op, u"ElapsedTime");
            elapsed += seconds;
            uint8_t& sight = Field<uint8_t>(m, op, u"State");
            const float edge = Field<float>(m, op, u"BlendDistance"), lasts = Field<float>(m, op, u"BlendTime"), now = Field<float>(m, op, u"BlendValue");
            const auto next = [&](Sight to) { sight = to, elapsed = 0.0f; };
            switch (sight)
            {
            case Far: return Distance(m, state, op) > edge ? Blend(m, op, 1.0f) : next(Coming);
            // By the seconds since it began, and by no part of how long it is to last
            case Coming: return elapsed > lasts ? next(Near_) : Blend(m, op, MulAdd(-now, elapsed, now));
            case Near_: return Distance(m, state, op) < edge ? Blend(m, op, 0.0f) : next(Going);
            case Going: return elapsed > lasts ? next(Far) : Blend(m, op, MulAdd(1.0f - now, elapsed, now));
            default: return;
            }
        }

        void Play(ScriptMachine& m, EngineState& state, ScriptObject* player, bool wanted)
        {
            const auto film = player ? FilmsOf(state).Of(player) : nullptr;
            if (!film)
                return;
            if (FilmShows(state, *player) != wanted)
                ShowFilm(m, state, *player, wanted);
            if (film->plays != wanted)
                PauseFilm(state, *player, !wanted);
        }

        void PlayNeeded(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEEAB0: both while it blends
        {
            const uint8_t sight = Field<uint8_t>(m, op, u"State");
            if (sight > Going)
                return;
            const bool blends = sight == Coming || sight == Going;
            const int32_t first = sight == Far || blends ? kFar : kNear;
            Play(m, state, Player(m, op, first), true);
            Play(m, state, Player(m, op, 1 - first), blends);
        }

        void OpenBoth(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEEC40
        {
            for (const int32_t which : { kFar, kNear })
            {
                ScriptObject* const texture = Field<ScriptObject*>(m, op, which == kFar ? u"RenderTargetLores" : +u"RenderTargetHires");
                ScriptObject* const cls = Field<ScriptObject*>(m, op, u"MoviePlayerClass");
                ScriptObject* const player = cls ? As(m, m.MakeObject(cls->stored, &op, m.NameOf(&op) + u"_" + m.NameOf(texture), nullptr, kOfOneRun, nullptr, true), u"GFxUI.GFxMovie") : nullptr;
                if (!player)
                    throw ScriptError("a film in the level with something that plays none");
                LoseFilm(m, state, *player); // it may stand in the place of the other one
                Field<ScriptObject*>(m, *player, u"MovieInfo") = Field<ScriptObject*>(m, op, u"MovieInfo");
                for (const char16_t* const flag : { u"bAllowInput", u"bAllowFocus", u"bPauseGameWhileActive", u"bCaptureInput" })
                    Field<bool>(m, *player, flag) = false;
                Field<bool>(m, *player, u"bIgnoreMouseInput") = true;
                Field<ScriptObject*>(m, *player, u"RenderTexture") = texture;
                for (const char16_t* const mode : { u"RenderTextureMode", u"TimingMode", u"ScaleMode", u"Align" })
                    Field<uint8_t>(m, *player, mode) = Field<uint8_t>(m, op, mode);
                StartMovie(m, state, *player, true);
                if (FilmsOf(state).Of(player))
                    ShowFilm(m, state, *player, false), PauseFilm(state, *player, true);
                Player(m, op, which) = player;
            }
        }
    }

    bool ActivateFilmInLevel(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEE668
    {
        const auto has = [&](const char16_t* name) { return Field<ScriptObject*>(m, op, name) != nullptr; };
        if (has(u"MovieInfo") && Field<ScriptArray>(m, op, u"Targets").count && has(u"MaterialInstance") && has(u"RenderTargetLores") && has(u"RenderTargetHires") && Field<ScriptArray>(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0))
        {
            Field<uint8_t>(m, op, u"State") = Distance(m, state, op) > Field<float>(m, op, u"BlendDistance") ? Far : Near_;
            Field<float>(m, op, u"ElapsedTime") = 0.0f;
            OpenBoth(m, state, op);
        }
        CallTargets(m, state, op);
        return true;
    }

    bool UpdateFilmInLevel(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds) // 82AEE798
    {
        if (Field<ScriptArray>(m, op, u"InputLinks").count > 1 && HasImpulse(m, op, 1))
            return true;
        Tick(m, state, op, seconds);
        PlayNeeded(m, state, op);
        return false;
    }

    void DeactivateFilmInLevel(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEE728
    {
        for (const int32_t which : { kFar, kNear }) // 82AEEEE8
            if (ScriptObject* const player = Player(m, op, which))
            {
                CloseMovie(m, state, *player, true);
                Player(m, op, which) = nullptr;
            }
        FireAll(m, op);
    }
}
