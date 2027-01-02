#pragma once
// What the blows and habits of several monsters have in common (character_monsters.cpp, character_enemies.cpp).

#include "animation_trees.h"
#include "animation_stages.h"
#include "aims.h"
#include "character_parts.h"
#include "character_states.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"

#include <algorithm>
#include <cmath>

namespace Native::Persons::Monsters
{
    using namespace Steps;

    enum Told : uint8_t // SHGame.AnimNotifySHInfo.Info
    {
        kTurnsFrom = 1,
        kTurnsUntil,
        kBreaksFrom, // from here on, something else may begin
        kNearFeet,   // the weakest moments of a loop, to go on from
        kNearHands,
        kShiftsFrom = 10,
        kShiftsUntil,
        kGrabsFrom = 18,
        kGrabsUntil,
    };
    constexpr double kTiny = 0x1.5798ee2308c3ap-27; // 1e-8
    constexpr float kTinyPlain = 0x1.5798eep-27f;
    constexpr double kDegree = 0x1.1df46a2529d39p-6; // in radians
    constexpr float kRoom = 20.0f; // around somebody without a body for collisions

    inline bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
    inline bool HasFailed(ScriptMachine& m, ScriptObject& action) { return Field<int32_t>(m, action, u"m_Status") == 4; } // function 308, 82A61358
    inline void SetRootMotion(ScriptMachine& m, ScriptObject& mesh, uint8_t place, uint8_t turn)
    {
        Field<uint8_t>(m, mesh, u"RootMotionMode") = place, Field<uint8_t>(m, mesh, u"RootMotionRotationMode") = turn;
    }
    inline ScriptObject& StageOf(ScriptMachine& m, ScriptObject& state)
    {
        ScriptObject* const stage = Field<ScriptObject*>(m, state, u"m_AnimStageNode");
        if (!stage)
            throw ScriptError("a state that is on no stage");
        return *stage;
    }
    inline ScriptObject* Doing(ScriptMachine& m, ScriptObject& state, const char16_t* cls) { return As(m, ActionOf(m, StageOf(m, state)), cls); }
    inline ScriptObject* TreeOf(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return BranchNamed(m, StageOf(m, state), Named(m, name)); }
    inline bool IsNamed(ScriptMachine& m, ScriptObject& branch, const char16_t* name) { return Field<ScriptName>(m, branch, u"NodeName") == Named(m, name); }
    inline void FinishIfBusy(ScriptMachine& m, ScriptObject* action)
    {
        if (action && !IsOver(m, *action))
            Finish(m, action);
    }
    // Function 472 of a branch, 82A9E4A8: the child with a name. False if there is none.
    inline bool Play(ScriptMachine& m, EngineState& engine, ScriptObject& tree, const char16_t* name, bool anew = false)
    {
        const int32_t child = ChildNamed(m, tree, Named(m, name), false);
        if (child != -1)
            PlayOnBranch(m, engine, tree, child, 0.2f, true, anew, false);
        return child != -1;
    }

    inline bool Shorten(Vector& v) // 82343A08: to a length of 1
    {
        const float square = MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y));
        if (!(square > 1.0e-8f))
            return false;
        const float by = float(1.0 / std::sqrt(double(square)));
        v = { v.x * by, v.y * by, v.z * by };
        return true;
    }
    inline Vector Towards(ScriptMachine& m, const EngineState& engine, ScriptObject& person, ScriptObject& attack)
    {
        const Vector to = AimOf(m, engine, attack), &at = Field<Vector>(m, person, u"Location");
        return { to.x - at.x, to.y - at.y, to.z - at.z };
    }
    inline float Distance(const Vector& way) { return std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y))); }
    inline Vector FromAngle(float angle) { return { float(Cos(double(angle))), float(Sin(double(angle))), 0.0f }; } // 82BD97B0
    inline Vector Between(const Vector& from, const Vector& to, float part)
    {
        const float rest = 1.0f - part;
        return { from.x * rest + to.x * part, from.y * rest + to.y * part, from.z * rest + to.z * part };
    }

    inline float RadiusOf(ScriptMachine& m, ScriptObject& person, float otherwise)
    {
        ScriptObject* const body = Field<ScriptObject*>(m, person, u"CylinderComponent");
        return body ? Field<float>(m, *body, u"CollisionRadius") : otherwise;
    }

    // How fast somebody moves after a blow that was parried: slowly for a while, then faster and faster again.
    inline void Recover(ScriptMachine& m, ScriptObject& state, float seconds)
    {
        float &rate = Field<float>(m, state, u"AfterHitAnimRate"), &hold = Field<float>(m, state, u"AfterHitAnimRateHoldTime"), &rest = Field<float>(m, state, u"AfterHitAnimRateRecoveryTime");
        if (hold > 0.0f)
        {
            hold -= seconds;
            if (hold > 0.0f)
                return;
            rest += hold, hold = 0.0f;
        }
        if (!(seconds >= rest))
            rate = MulAdd(seconds / rest, 1.0f - rate, rate), rest -= seconds;
        else
            Flag(m, state, u"bAfterHit") = false, rate = 1.0f, rest = 0.0f;
    }
    inline void SlowDown(ScriptMachine& m, ScriptObject& state, ScriptObject& person)
    {
        Flag(m, state, u"bAfterHit") = true;
        for (const char16_t* one : { u"AfterHitAnimRate", u"AfterHitAnimRateHoldTime", u"AfterHitAnimRateRecoveryTime" })
            Field<float>(m, state, one) = Field<float>(m, person, one);
    }
}
