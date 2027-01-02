#include "level_steps.h"
#include "sequences.h"

#include <algorithm>
#include <vector>

namespace Native
{
    namespace
    {
        // 82421658, 82421A88, 82421E30: the value of that name in a list, a new one if there is none yet
        template <typename T> void SetValue(ScriptMachine& m, ScriptObject& material, const char16_t* list, ScriptName name, const T& value)
        {
            if (!Steps::Is(m, material, u"Engine.MaterialInstanceConstant"))
                throw NotWritten("a value for a material that is no instance with constant values"); // among them those that change with time
            ScriptArray& values = Field<ScriptArray>(m, material, list);
            int32_t i = 0;
            while (i < values.count && InList(m, material, list, values, i).Get<ScriptName>(u"ParameterName") != name)
                i++;
            const bool made = i == values.count;
            if (made)
            {
                InsertInArray(ElementOf(m, material, list), values, i, 1);
                InList(m, material, list, values, i).Get<ScriptName>(u"ParameterName") = name;
            }
            // 824224B8, 82422398, 82422580: what is equal is not stored, so that a zero keeps its sign; a new one starts as something else
            if (T& now = InList(m, material, list, values, i).Get<T>(u"ParameterValue"); made || !(now == value))
                now = value;
        }
    }

    std::optional<float> MaterialNumber(ScriptMachine& m, ScriptObject& material, ScriptName name)
    {
        std::vector<const ScriptObject*> seen;
        for (ScriptObject* one = &material; m.Use(one);)
        {
            if (Steps::Is(m, *one, u"Engine.Material")) // 82408BE8
            {
                const ScriptArray& all = Field<ScriptArray>(m, *one, u"Expressions");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* value = Steps::As(m, Steps::At(all, i), u"Engine.MaterialExpressionScalarParameter"); value && Field<ScriptName>(m, *value, u"ParameterName") == name)
                        return Field<float>(m, *value, u"DefaultValue");
                return std::nullopt;
            }
            if (Steps::Is(m, *one, u"Engine.MaterialInstanceTimeVarying"))
                throw NotWritten("a value of a material that changes with time");
            if (!Steps::Is(m, *one, u"Engine.MaterialInstanceConstant") || std::find(seen.begin(), seen.end(), one) != seen.end()) // 82882AD0, 824228E0
                return std::nullopt;
            seen.push_back(one);
            const ScriptArray& own = Field<ScriptArray>(m, *one, u"ScalarParameterValues");
            for (int32_t i = 0; i < own.count; i++)
                if (const Members value = InList(m, *one, u"ScalarParameterValues", own, i); value.Get<ScriptName>(u"ParameterName") == name)
                    return value.Get<float>(u"ParameterValue");
            one = Field<ScriptObject*>(m, *one, u"Parent");
        }
        return std::nullopt;
    }
    void SetMaterialNumber(ScriptMachine& m, ScriptObject& material, ScriptName name, float value) { SetValue(m, material, u"ScalarParameterValues", name, value); }
    void SetMaterialColour(ScriptMachine& m, ScriptObject& material, ScriptName name, const std::array<float, 4>& value) { SetValue(m, material, u"VectorParameterValues", name, value); }
    void SetMaterialTexture(ScriptMachine& m, ScriptObject& material, ScriptName name, ScriptObject* value) { SetValue(m, material, u"TextureParameterValues", name, value); }

    void RegisterMaterials(ScriptMachine& machine)
    {
        for (const char16_t* name : { u"Engine.MaterialInstance.SetParent", u"Engine.MaterialInstanceConstant.SetParent", u"Engine.MaterialInstanceTimeVarying.SetParent" }) // 82B8D0D0, 82424E80
            machine.Register(name, [](NativeCall& call) { Field<ScriptObject*>(call.machine, *call.self, u"Parent") = call.Get<ScriptObject*>(0); });
        machine.Register(u"Engine.MaterialInstanceConstant.SetScalarParameterValue", [](NativeCall& call) { SetMaterialNumber(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<float>(1)); }); // 825969B0
        machine.Register(u"Engine.MaterialInstanceConstant.SetVectorParameterValue", [](NativeCall& call) { SetMaterialColour(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<std::array<float, 4>>(1)); }); // 825968C0
        machine.Register(u"Engine.MaterialInstanceConstant.SetTextureParameterValue", [](NativeCall& call) { SetMaterialTexture(call.machine, *call.self, call.Get<ScriptName>(0), call.Get<ScriptObject*>(1)); }); // 82596B80
    }
}
