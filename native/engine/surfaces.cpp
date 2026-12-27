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
}
