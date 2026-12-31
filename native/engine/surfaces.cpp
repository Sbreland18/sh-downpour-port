#include "surfaces.h"

#include "sequences.h"

namespace Native
{
    using namespace Steps;
    namespace
    {
        ScriptObject* Usual(ScriptMachine& m, const EngineState& state)
        {
            if (!state.surfaces)
                throw ScriptError("matter in a game that knows no surfaces");
            return m.Use(Field<ScriptObject*>(m, *state.surfaces, u"m_DefMaterialStandard"));
        }
    }

    ScriptObject* SurfaceOf(ScriptMachine& m, const EngineState& state, ScriptObject* matter)
    {
        ScriptObject* const usual = Usual(m, state);
        for (; matter; matter = m.Use(Field<ScriptObject*>(m, *matter, u"Parent")))
            if (ScriptObject* const more = m.Use(Field<ScriptObject*>(m, *matter, u"PhysicalMaterialProperty")); more && Is(m, *more, u"SHGame.SHPhysicalMaterialProperty"))
                if (ScriptObject* const its = m.Use(Field<ScriptObject*>(m, *more, u"m_SemanticMaterial")); its && Is(m, *its, u"SHGame.SHSemanticMaterial2_Standard"))
                    return its;
        return usual;
    }

    ScriptObject* KnownAbout(ScriptMachine& m, const EngineState& state, ScriptObject* surface, uint8_t world)
    {
        for (ScriptObject* from : { surface, Usual(m, state) })
            if (from)
                for (int32_t i = Field<ScriptArray>(m, *from, u"m_Definitions").count; i-- > 0;)
                    if (ScriptObject* const one = m.Use(Steps::At(Field<ScriptArray>(m, *from, u"m_Definitions"), i)); one && Field<uint8_t>(m, *one, u"m_WorldType") == world)
                        return one;
        return nullptr;
    }

    void FindContact(ScriptMachine& m, ScriptObject* matter, bool slides, const Members& found)
    {
        ScriptObject *&effect = found.Get<ScriptObject*>(u"Effect"), *&sound = found.Get<ScriptObject*>(u"Sound");
        float &from = found.Get<float>(u"Threshold"), &again = found.Get<float>(u"ReFireDelay");
        effect = sound = nullptr, from = again = 0.0f;
        // What one leaves open is as with the one that it comes from
        for (; matter && !(effect && sound && from != 0.0f && again != 0.0f); matter = m.Use(Field<ScriptObject*>(m, *matter, u"Parent")))
        {
            const auto take = [&]<typename T>(T& value, const char16_t* blow, const char16_t* slide) {
                if (value == T{})
                    value = Field<T>(m, *matter, slides ? slide : blow);
            };
            take(effect, u"ImpactEffect", u"SlideEffect"), take(sound, u"ImpactSound", u"SlideSound");
            take(from, u"ImpactThreshold", u"SlideThreshold"), take(again, u"ImpactReFireDelay", u"SlideReFireDelay");
        }
    }

    void RegisterSurfaces(ScriptMachine& machine)
    {
        machine.Register(u"Engine.PhysicalMaterial.FindPhysEffectInfo", [](NativeCall& call) { // 8255B570
            if (call.Result())
                FindContact(call.machine, call.self, call.Get<uint8_t>(0) != 0, Members(call.machine, *call.function.result->structure, call.Result()));
        });
    }
}
