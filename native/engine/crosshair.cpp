#include "crosshair.h"

#include "character_parts.h"
#include "engine.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "playback.h"
#include "notices.h"
#include "scalar_math.h"
#include "sequences.h"
#include "screen_clouds.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Native
{
    namespace
    {
        // A value of the mark; if it is another one, the mark is to be drawn again
        template <typename T> void Set(ScriptMachine& m, ScriptObject& mark, const char16_t* name, const T& value)
        {
            T& now = Field<T>(m, mark, name);
            if (now == value)
                return;
            now = value;
            Field<bool>(m, mark, u"bDirty") = true;
        }

        // 82AE1F58: tells the film of the interface how the mark is now
        void TellMark(ScriptMachine& m, EngineState& state, ScriptObject& mark, ScriptObject& player)
        {
            const std::shared_ptr<InterfaceFilm> film = state.films ? state.films->Of(&player) : nullptr;
            if (!film || !film->active)
                return;
            const auto whole = [](float v) { return WholeNumber(float(std::floor(double(v + 0.5f)))); };
            // The part of the film that the screen shows: all of its width, and as much of its height as belongs to that. 82990548, 82ABCED8
            const Flash::Box seen = PlaybackOf(m, state, film).Visible();
            Flash::Box box{};
            if (const auto& screen = state.films->screen)
            {
                const float height = (*screen)[1] * ((seen.right - seen.left) / (*screen)[0]);
                box = { seen.left, MulAdd((seen.bottom - seen.top) - height, 0.5f, seen.top), seen.right, 0.0f };
                box.bottom = box.top + height;
            }
            const auto at = Field<std::array<float, 2>>(m, mark, u"CrossLocation"), larger = Field<std::array<float, 2>>(m, mark, u"CrossScaleMult");
            const Members info = Inside(m, mark, u"CrossInfo"), colour = info.Inside(u"Color");
            const auto size = info.Get<std::array<int32_t, 2>>(u"Scale");
            const auto by = Field<std::array<float, 4>>(m, mark, u"CrossColorMult"); // red, green, blue, and how much is seen
            // 8230EEA8: the original takes the bytes for shares of the full light, so that most colours become the brightest
            const auto byte = [](float v) { return std::clamp(WholeNumber(v * 255.0f), 0, 255); };
            const auto light = [&](size_t i, const char16_t* part) { return by[i] * float(colour.Get<uint8_t>(part)); };
            const auto dark = [&](size_t i, const char16_t* part) { return byte(float(Exp(double(float(Log(light(i, part)))) * double(0x1.d1745cp-2f)))); };
            const int32_t rgb = dark(0, u"R") << 16 | dark(1, u"G") << 8 | dark(2, u"B");
            TellFilm(m, state, player, u"UpdateCrosshair",
                     { Flash::Value(double(whole(MulAdd(box.right - box.left, at[0], box.left)))), Flash::Value(double(whole(MulAdd(box.bottom - box.top, at[1], box.top)))),
                       Flash::Value(double(whole(larger[0] * float(size[0])))), Flash::Value(double(whole(larger[1] * float(size[1])))), Flash::Value(double(byte(light(3, u"A")))), Flash::Value(double(rgb)),
                       Flash::Value(AddressOf(m, info.Get<ScriptObject*>(u"Resource"))), Flash::Value(std::u16string(Field<bool>(m, mark, u"bVisible") ? u"true" : u"false")) });
        }

        bool Draw(ScriptMachine& m, EngineState& state, ScriptObject& mark) // 82AE5150: whether there is something that can draw it
        {
            ScriptObject* const screen = Notices(m, state);
            if (!screen)
                return false;
            ScriptObject* const player = m.Use(Field<ScriptObject*>(m, *m.Use(screen), u"Movie"));
            if (player && (FilmShows(state, *player) || Field<bool>(m, mark, u"bVisible")))
                TellMark(m, state, mark, *player);
            return true;
        }

        bool FindPicture(ScriptMachine& m, EngineState& state, ScriptObject& mark) // 82AE5320: what the wanted one looks like
        {
            const ScriptName wanted = Field<ScriptName>(m, mark, u"CrossInfoName");
            const Members info = Inside(m, mark, u"CrossInfo");
            if (info.Get<ScriptName>(u"Identifier") == wanted)
                return true;
            if (ScriptObject* const screen = m.Use(Notices(m, state)))
            {
                const ScriptArray& all = Field<ScriptArray>(m, *screen, u"Crosshairs");
                for (int32_t i = 0; i < all.count; i++)
                    if (const Members one = InList(m, *screen, u"Crosshairs", all, i); one.Get<ScriptName>(u"Identifier") == wanted)
                    {
                        info.Get<ScriptName>(u"Identifier") = wanted, info.Get<ScriptObject*>(u"Resource") = one.Get<ScriptObject*>(u"Resource");
                        info.Get<std::array<int32_t, 2>>(u"Scale") = one.Get<std::array<int32_t, 2>>(u"Scale"), info.Get<uint32_t>(u"Color") = one.Get<uint32_t>(u"Color");
                        return true;
                    }
            }
            return false; // the original says so in its log
        }
    }

    bool ShowCrosshair(ScriptMachine& m, const EngineState& state, ScriptObject& mark)
    {
        bool& shown = Field<bool>(m, mark, u"bVisible");
        if (!shown && AskToBeCleaned(m, state, mark))
            shown = Field<bool>(m, mark, u"bDirty") = true;
        return shown;
    }

    void HideCrosshair(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        if (!Field<bool>(m, mark, u"bVisible"))
            return;
        ForgetToClean(m, state, mark);
        Field<bool>(m, mark, u"bVisible") = Field<bool>(m, mark, u"bDirty") = false;
        Draw(m, state, mark);
    }

    std::optional<std::array<float, 2>> PlaceOnScreen(const Vector& eye, const Rotator& turn, float width_angle, float shape, const Vector& place)
    {
        const Matrix seen = Matrix::FromRotationAndOrigin(turn, {});
        const Vector way{ place.x - eye.x, place.y - eye.y, place.z - eye.z };
        const auto along = [&](size_t axis) { return MulAdd(way.x, seen.m[axis][0], MulAdd(way.y, seen.m[axis][1], way.z * seen.m[axis][2])); };
        const float ahead = along(0), by = float(Tan(double(width_angle * 0x1.1df46ap-7f)));
        if (!(ahead > 0.0f))
            return std::nullopt;
        return std::array{ MulAdd(along(1) / by / ahead, 0.5f, 0.5f), LessMul(along(2) / by / shape / ahead, 0.5f, 0.5f) };
    }

    std::optional<std::array<float, 2>> OnScreen(ScriptMachine& m, EngineState& state, ScriptObject& player, const Vector& place)
    {
        ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, player, u"Player")) ? m.Use(Field<ScriptObject*>(m, player, u"PlayerCamera")) : nullptr;
        if (!camera)
            return std::nullopt;
        const Members seen = Inside(m, *camera, u"CameraCache").Inside(u"POV");
        const std::array<float, 2> screen = FilmsOf(state).screen.value_or(std::array{ 1280.0f, 720.0f });
        return PlaceOnScreen(seen.Get<Vector>(u"Location"), seen.Get<Rotator>(u"Rotation"), seen.Get<float>(u"FOV"), screen[1] / screen[0], place);
    }

    void PutCrosshairAt(ScriptMachine& m, EngineState& state, ScriptObject& mark, const Vector& place)
    {
        ScriptObject* const player = Steps::As(m, Field<ScriptObject*>(m, mark, u"Outer"), u"Engine.PlayerController"); // 82AE4E20
        if (!player)
            return;
        if (const std::optional<std::array<float, 2>> at = state.where_on_screen ? state.where_on_screen(place) : OnScreen(m, state, *player, place))
            Set(m, mark, u"CrossLocation", *at); // behind the player the original takes what was in its memory before: here it stays where it is
    }

    void SizeCrosshair(ScriptMachine& m, ScriptObject& mark, float size) { Set(m, mark, u"CrossScaleMult", std::array<float, 2>{ size, size }); }
    void ColourCrosshair(ScriptMachine& m, ScriptObject& mark, const std::array<float, 4>& colour) { Set(m, mark, u"CrossColorMult", colour); }

    void TickCrosshair(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        bool& changed = Field<bool>(m, mark, u"bDirty");
        if (!changed)
            return;
        if (!Field<bool>(m, mark, u"bVisible"))
            ShowCrosshair(m, state, mark);
        else if (FindPicture(m, state, mark))
            changed = !Draw(m, state, mark);
    }

    void ChooseCrosshair(ScriptMachine& m, ScriptObject& mark, ScriptName which)
    {
        Set(m, mark, u"CrossInfoName", which == ScriptName{} ? m.NameFrom(u"Normal") : which);
    }

    void RegisterCrosshair(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.Crosshair.Tick", [&state](NativeCall& call) { TickCrosshair(call.machine, state, *call.self); }); // 82B8C398
        machine.Register(u"SHGame.Crosshair.IsVisible", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bVisible")); }); // 82AE4C50
        machine.Register(u"SHGame.Crosshair.Show", [&state](NativeCall& call) { call.Return(ShowCrosshair(call.machine, state, *call.self)); });
        machine.Register(u"SHGame.Crosshair.Hide", [&state](NativeCall& call) { HideCrosshair(call.machine, state, *call.self); });
        machine.Register(u"SHGame.Crosshair.Clean", [&state](NativeCall& call) { // 82AE5050: as it was in the beginning
            ScriptMachine& m = call.machine;
            HideCrosshair(m, state, *call.self);
            ScriptObject& usual = *m.DefaultObject(Persons::ClassObject(m, m.Program().Find(u"SHGame.Crosshair")));
            for (const char16_t* const name : { u"CrossLocation", u"CrossInfoName", u"CrossInfo", u"CrossScaleMult", u"CrossColorMult" })
                if (const ObjectVariable& v = VariableOf(m, *call.self->type, name); true)
                    CopyValue(v, call.self->data + v.offset, usual.data + v.offset);
            Field<bool>(m, *call.self, u"bDirty") = false;
        });
        machine.Register(u"SHGame.Crosshair.SetWorldPos", [&state](NativeCall& call) { PutCrosshairAt(call.machine, state, *call.self, call.Get<Vector>(0)); });
        machine.Register(u"SHGame.Crosshair.SetCrosshair", [](NativeCall& call) { ChooseCrosshair(call.machine, *call.self, call.Get<ScriptName>(0)); });
        machine.Register(u"SHGame.Crosshair.SetScreenPos", [](NativeCall& call) { Set(call.machine, *call.self, u"CrossLocation", call.Get<std::array<float, 2>>(0)); });   // 82AE4DE0
        machine.Register(u"SHGame.Crosshair.SetColor", [](NativeCall& call) { Set(call.machine, *call.self, u"CrossColorMult", call.Get<std::array<float, 4>>(0)); });    // 82AE4F98
        machine.Register(u"SHGame.Crosshair.SetScale", [](NativeCall& call) { Set(call.machine, *call.self, u"CrossScaleMult", call.Get<std::array<float, 2>>(0)); });     // 82AE5010
        machine.Register(u"SHGame.Crosshair.SetResource", [](NativeCall& call) { // 82AE4F78
            ScriptObject*& now = Inside(call.machine, *call.self, u"CrossInfo").Get<ScriptObject*>(u"Resource");
            if (ScriptObject* const picture = call.Get<ScriptObject*>(0); now != picture)
                now = picture, Field<bool>(call.machine, *call.self, u"bDirty") = true;
        });
    }
}
