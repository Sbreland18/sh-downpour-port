#include "front_end.h"

#include "engine.h"
#include "scalar_math.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "statistics.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        ScriptObject* Subsystem(ScriptMachine& m, EngineState& state, const char16_t* kind) // 8293BA98
        {
            const auto there = std::ranges::find_if(state.subsystems, [&](ScriptObject* one) { return As(m, one, kind) != nullptr; });
            return there == state.subsystems.end() ? nullptr : *there;
        }

        // 82B9EA18
        void ChooseEnding(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            CallTargets(m, state, op);
            constexpr int32_t kBeforeAll = 4, kUnknown = 5;
            int32_t ending = kUnknown;
            if (Subsystem(m, state, u"SHGame.EndSelector"))
            {
                const std::vector<int32_t> endings = JudgePlayer(m, state).Endings();
                if (endings.back() == kBeforeAll)
                    ending = kBeforeAll;
                else
                    ending = Links(m, op, u"InputLinks").count > 0 && HasImpulse(m, op, 0) ? endings[0] : endings[1];
            }
            FireIf(m, op, ending);
        }

        // 82C0EB80: how hard it rains into the water of the main menu
        void StirWater(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            static constexpr const char16_t* kLevels[] = { u"RaindropsIntensityLevel_1", u"RaindropsIntensityLevel_2", u"RaindropsIntensityLevel_3" };
            ScriptObject* const water = m.Use(Field<ScriptObject*>(m, op, u"FluidActor"));
            for (int32_t i = 0; i < 4; i++)
                if (HasImpulse(m, op, i))
                {
                    if (water && i < 3) // function 892, 82C32C80
                        Field<float>(m, *water, u"RainDropDelay") = 1.0f / Field<float>(m, op, m.NameFrom(kLevels[i]));
                    else if (water) // function 896, 82C32260: one more wave, which begins now
                    {
                        ScriptArray& waves = Field<ScriptArray>(m, *water, u"WavesState");
                        InsertInArray(ElementOf(m, *water, u"WavesState"), waves, waves.count, 1);
                        reinterpret_cast<float*>(waves.data)[waves.count - 1] = 0.0f;
                    }
                    break;
                }
            FireIf(m, op, 0);
            CallTargets(m, state, op);
        }

        // 82C0CDA8, and function 328 of the list of pictures, 82A113A8: how far apart what both eyes see may be
        void LimitDepth(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* const pictures = PicturesOnScreen(m, state);
            if (!pictures)
                throw ScriptError("no view whose depth could be changed");
            ScriptObject* const chain = m.Use(Field<ScriptObject*>(m, *pictures, u"GlobalPostProcessChain"));
            if (!chain)
                return;
            const float most = Field<float>(m, *pictures, u"MaximumStereoscopy") = Field<float>(m, op, u"MaximumStereoscopy");
            const ScriptArray& effects = Field<ScriptArray>(m, *chain, u"Effects");
            for (int32_t i = 0; i < effects.count; i++)
                if (ScriptObject* const effect = As(m, At(effects, i), u"Engine.DepthSimulationPostProcess")) // function 316, 823B8180
                    Field<float>(m, *effect, u"MaxStereoscopy") = most;
        }
    }

    std::vector<int32_t> Judgement::Endings() const
    {
        std::vector<int32_t> endings = Sum() > 0 ? std::vector<int32_t>{ 0, 2 } : std::vector<int32_t>{ 1, 3 };
        if (played)
            endings.push_back(4);
        return endings;
    }

    Judgement JudgePlayer(ScriptMachine& m, EngineState& state)
    {
        Judgement j;
        ScriptObject* const all = Statistics(m, state);
        if (!all)
            return j;
        const auto number = [&](const char16_t* name) { return WholeStatistic(m, *all, m.NameFrom(name)); };
        const auto decision = [&](const char16_t* name) { return !HasStatistic(m, *all, m.NameFrom(name)) ? 0 : number(name) != 0 ? 10 : -10; }; // 82B9E770
        j.decisions = { decision(u"ravine.decision"), decision(u"jp.decision") };
        j.met = number(u"enemy.spawned.*"), j.killed = number(u"enemy.killed.*"), j.spared = number(u"enemy.incapacitatednotkilled.*");
        const auto share = [&](int32_t of) { return j.met > 0 ? WholeNumber(float(std::floor(double(float(of) / float(j.met) * 100.0f + 0.5f)))) : 0; }; // 82B9E7F0
        j.killed_share = share(j.killed), j.spared_share = share(j.spared);
        j.played = Subsystem(m, state, u"OurGameOnlineSubsystem.OurAchievements") && number(u"vatragames") != 0;
        return j;
    }

    bool ActivateMenuStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82B9EA18: ChooseEnding(m, state, op); return true;
        case 0x82B9FDA0:
            CallTargets(m, state, op);
            if (ScriptObject* const who = Subsystem(m, state, u"SHGame.SHSignInManager")) // 82BA6038
                Field<uint8_t>(m, *who, u"FrontendTransitionState") = Field<uint8_t>(m, op, u"State");
            return true;
        case 0x82C0EB80: StirWater(m, state, op); return true;
        case 0x82C0CDA8: LimitDepth(m, state, op); return true;
        case 0x82AEE548: FireIf(m, op, state.pickups && Field<bool>(m, *state.pickups, u"m_Unlocked") ? 0 : 1); return true;
        default: return false;
        }
    }
}
