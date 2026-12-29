#include "crosshair.h"

#include "engine.h"
#include "screen_clouds.h"

#include <array>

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

        // Function 292, 82AE4C60
        bool Show(ScriptMachine& m, const EngineState& state, ScriptObject& mark)
        {
            bool& shown = Field<bool>(m, mark, u"bVisible");
            if (!shown && AskToBeCleaned(m, state, mark))
                shown = Field<bool>(m, mark, u"bDirty") = true;
            return shown;
        }
    }

    void TickCrosshair(ScriptMachine& m, ScriptObject& mark)
    {
        if (Field<bool>(m, mark, u"bDirty"))
            throw NotWritten("the mark for aiming");
    }

    void ChooseCrosshair(ScriptMachine& m, ScriptObject& mark, ScriptName which)
    {
        Set(m, mark, u"CrossInfoName", which == ScriptName{} ? m.NameFrom(u"Normal") : which);
    }

    void RegisterCrosshair(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.Crosshair.Tick", [](NativeCall& call) { TickCrosshair(call.machine, *call.self); }); // 82B8C398
        machine.Register(u"SHGame.Crosshair.IsVisible", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"bVisible")); }); // 82AE4C50
        machine.Register(u"SHGame.Crosshair.Show", [&state](NativeCall& call) { call.Return(Show(call.machine, state, *call.self)); });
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
