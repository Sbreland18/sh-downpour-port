// The player's camera in a frame: it fades between its ways to look, its paths and the level's cameras, films shake it, and it goes to where
// the player will see from.

#include "camera_parts.h"
#include "character_parts.h"
#include "components.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace CameraParts;

    namespace
    {
        constexpr double kNearlyOne = 0x1.ffffffaa19c47p-1;
        constexpr uint32_t kInTheWay = 8351; // as camera_views.cpp has it

        float Part(float seconds, float time) { return seconds < time ? seconds / time : 1.0f; }
        float Greater(float a, float b) { return a - b >= 0.0f ? a : b; }
        Vector Mixed(const Vector& a, const Vector& b, float part) { return { a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part }; }
        Rotator Minus(const Rotator& a, const Rotator& b) { return { Plus(a.pitch, -b.pitch), Plus(a.yaw, -b.yaw), Plus(a.roll, -b.roll) }; }
        Matrix Turn(const Rotator& r) { return Matrix::FromRotationAndOrigin(r, {}); }

        View ViewOf(const Members& pov) { return { pov.Get<Vector>(u"Location"), pov.Get<Rotator>(u"Rotation"), pov.Get<float>(u"FOV") }; }
        void Give(const Members& pov, const View& view)
        {
            pov.Get<Vector>(u"Location") = view.at;
            pov.Get<Rotator>(u"Rotation") = view.turned;
            pov.Get<float>(u"FOV") = view.fov;
        }

        // ---- Fading ----

        float Power(float v, float by) { return float(Exp(double(float(Log(double(v)))) * double(by))); }

        // 82353370, from 0 to 1
        float InAndOut(float part, float power)
        {
            return part < 0.5f ? MulAdd(1.0f, Power(part * 2.0f, power) * 0.5f, 0.0f) : MulAdd(1.0f, -MulSub(Power((1.0f - part) * 2.0f, power), 0.5f, 1.0f), 0.0f);
        }
        float Cubic(float t)
        {
            const float t2 = t * t, t3 = t2 * t, three = t2 * 3.0f;
            const float from = (MulSub(t3, 2.0f, three) + 1.0f) * 0.0f, leave = LessMul(t2, 2.0f, t3) + t;
            return MulAdd(t3 - t2, 0.0f, MulAdd(leave, 0.0f, from) + MulAdd(t3, -2.0f, three));
        }

        // 82B49F60: how much of something is seen, of what it weighs
        float Shown(float weight, float exponent, uint8_t kind)
        {
            if (!(weight > 0.0f) || !(weight < 1.0f))
                return weight;
            switch (kind)
            {
            case 1: return Cubic(weight);
            case 2: return Power(weight, exponent);
            case 3: return Power(weight, 1.0f / exponent);
            case 4: return InAndOut(weight, exponent);
            default: return weight;
            }
        }

        // 82B45238: one of the level's cameras comes or goes. Whether it is there.
        bool Step(const Members& blend, float seconds, bool at_once)
        {
            float &hold = blend.Get<float>(u"HoldTime"), &weight = blend.Get<float>(u"Weight"), &left = blend.Get<float>(u"BlendTime2Go");
            const float target = blend.Get<float>(u"TargetWeight");
            if (hold > 0.0f && target < kNothing && !at_once)
            {
                hold = hold - seconds;
                if (hold > 0.0f)
                    return false;
            }
            if (!(seconds < left))
            {
                weight = target;
                left = 0.0f;
                return true;
            }
            const uint8_t kind = blend.Get<uint8_t>(u"BlendType");
            float part = seconds / left;
            if (kind == 7)
                part = Power(part, blend.Get<float>(u"BlendExponent"));
            else if (kind >= 1 && kind <= 6)
            {
                if (kind == 1)
                    part = Cubic(part);
                else if (kind == 2)
                    part = (float(Sin(double(float(std::fma(double(part), 3.141592653589793, -0x1.921fb5443d6f4p+0))))) + 1.0f) * 0.5f;
                else
                    part = InAndOut(part, float(kind - 1));
                part = part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f;
            }
            weight = MulAdd(target - weight, part, weight);
            left = left - seconds;
            return false;
        }

        // 82B45458
        View Blend(const View& a, const View& b, float part)
        {
            if (!(part > 0.0f))
                return a;
            if (!(part < 1.0f))
                return b;
            return { Mixed(a.at, b.at, part), BetweenTurns(a.turned, b.turned, part), MulAdd(b.fov - a.fov, part, a.fov) };
        }

        // 82B92108: from one place to another around a third
        Vector Around(const Vector& from, const Vector& to, float part, const Vector& pivot)
        {
            const Vector a = Less(from, pivot), b = Less(to, pivot);
            const float first = std::sqrt(MulAdd(a.x, a.x, MulAdd(a.z, a.z, a.y * a.y))), second = std::sqrt(MulAdd(b.x, b.x, MulAdd(b.y, b.y, b.z * b.z)));
            if (!(first > kNothing) || !(second > kNothing))
                return Mixed(from, to, part);
            const float length = MulAdd(second - first, part, first), by_a = 1.0f / first, by_b = 1.0f / second;
            const Vector da{ a.x * by_a, a.y * by_a, a.z * by_a }, db{ b.x * by_b, b.y * by_b, b.z * by_b };
            Vector way = da; // 82B92030
            if (part > 0.0f)
                way = part < 1.0f ? Persons::Ahead(BetweenTurns(ToRotator(da), ToRotator(db), part)) : db;
            return { pivot.x + way.x * length, pivot.y + way.y * length, pivot.z + way.z * length };
        }

        // What a list of modes has shown so far
        struct Mixture
        {
            View view;
            Vector target;
            bool round = false; // the last one goes around what it looks at

            void Add(ScriptMachine& m, ScriptObject& mode, const Look& look, float part)
            {
                const bool goes_round = Field<bool>(m, mode, u"bSphericalBlend");
                if (part < 1.0f)
                {
                    target = Mixed(target, look.target, part);
                    view.at = !round && !goes_round ? Mixed(view.at, look.at, part) : Around(view.at, look.at, part, target);
                    view.fov = MulAdd(look.fov - view.fov, part, view.fov);
                }
                else
                    target = look.target, view.at = look.at, view.fov = look.fov, view.turned = look.turned;
                round = goes_round;
            }
        };

        void Limit(ScriptMachine& m, ScriptObject& camera, float& fov)
        {
            const float least = Field<float>(m, camera, u"MinFOV"), most = Field<float>(m, camera, u"MaxFOV");
            fov = fov < least ? least : fov < most ? fov : most;
        }

        ScriptObject& ModeIn(ScriptMachine& m, const Members& blend)
        {
            ScriptObject* const mode = m.Use(blend.Get<ScriptObject*>(u"CameraMode"));
            return mode ? *mode : throw ScriptError("a camera that fades to nothing");
        }

        // From one turn to another while both go on
        Rotator TurnsBetween(const Rotator& now, const Rotator& to, const Rotator& first, const Rotator& second, float part)
        {
            const Rotator a = BetweenTurns({}, Near(Minus(now, first)), 1.0f - part), b = BetweenTurns({}, Near(Minus(to, second)), part);
            return Near(Plus(Plus(BetweenTurns(first, second, part), a), b));
        }

        // 82B47788: the ways to look at the player
        void ThroughModes(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& out)
        {
            ScriptArray& blends = Field<ScriptArray>(m, camera, u"CameraBlendList");
            const auto one = [&](int32_t i) { return InList(m, camera, u"CameraBlendList", blends, i); };
            bool keeps = true;
            for (int32_t i = 0; i < blends.count; i++)
            {
                const Members blend = one(i);
                ScriptObject* mode = m.Use(blend.Get<ScriptObject*>(u"CameraMode"));
                keeps = keeps && mode && KeepsDistance(m, *mode);
                float weight = blend.Get<float>(u"Weight");
                if (weight >= 1.0f)
                    continue;
                float& left = blend.Get<float>(u"BlendTime2Go");
                if (seconds < left)
                {
                    const float part = seconds / left;
                    left = left - seconds;
                    weight = blend.Get<float>(u"Weight") = MulAdd(part, 1.0f - weight, weight);
                }
                else
                {
                    left = 0.0f;
                    weight = blend.Get<float>(u"Weight") = 1.0f;
                    if (i != 0) // those before it are not seen any more
                    {
                        Drop(m, state, camera, u"CameraBlendList", 0, i);
                        if (i < blends.count) // the original looks again at the same place in the list, where another one is now
                        {
                            const Members other = one(i);
                            mode = m.Use(other.Get<ScriptObject*>(u"CameraMode"));
                            weight = other.Get<float>(u"Weight");
                        }
                        i = 0;
                    }
                }
                if (!mode)
                    throw ScriptError("a camera that fades to nothing");
                Field<float>(m, *mode, u"Weight") = weight;
            }

            const int32_t tag = Field<int32_t>(m, camera, u"UpdateTag");
            Mixture mix{ out, {} };
            for (int32_t i = 0; i < blends.count; i++)
            {
                const Members blend = one(i);
                const float shown = Shown(blend.Get<float>(u"Weight"), blend.Get<float>(u"BlendExponent"), blend.Get<uint8_t>(u"BlendType")), part = i == 0 ? 1.0f : shown;
                ScriptObject& mode = ModeIn(m, blend);
                Look look = LookBy(m, state, mode, seconds);
                if (Field<bool>(m, mode, u"bAnimFOV"))
                    look.fov = AnimatedWidth(m, mode, seconds, tag != Field<int32_t>(m, mode, u"UpdateTag"));
                if (part < 1.0f)
                {
                    Rotator &first = blend.Get<Rotator>(u"SrcRotation"), &second = blend.Get<Rotator>(u"DstRotation");
                    if (bool& known = blend.Get<bool>(u"bBlended"); !known)
                    {
                        first = mix.view.turned;
                        known = true;
                        second = look.turned;
                    }
                    mix.view.turned = TurnsBetween(mix.view.turned, look.turned, first, second, part);
                }
                mix.Add(m, mode, look, part);
                Field<int32_t>(m, mode, u"UpdateTag") = tag;
            }
            out = mix.view;

            if (ScriptObject* const active = ActiveMode(m, camera); active && Field<float>(m, *active, u"Weight") < 1.0f && KeepsClear(m, *active) && blends.count > 1)
                KeepClear(m, state, *active, mix.target, out.at);
            const Vector way = Less(out.at, mix.target);
            const float distance = std::sqrt(MulAdd(way.y, way.y, MulAdd(way.x, way.x, way.z * way.z)));
            float& before = Field<float>(m, camera, u"PreviousDistance");
            if (keeps && distance > 0x1.a36e2eb1c432dp-14 && distance > before) // away from the player only slowly
            {
                before = MulAdd(distance - before, Part(seconds, Field<float>(m, camera, u"DistanceInterpTime")), before);
                const float by = before / distance;
                out.at = { way.x * by + mix.target.x, way.y * by + mix.target.y, way.z * by + mix.target.z };
            }
            else
                before = distance;
            Limit(m, camera, out.fov);
        }

        // 82B47E90: along paths. How much of them is seen.
        float AlongPaths(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& out)
        {
            ScriptArray& blends = Field<ScriptArray>(m, camera, u"CameraPaths");
            const auto one = [&](int32_t i) { return InList(m, camera, u"CameraPaths", blends, i); };
            for (int32_t i = 0; i < blends.count; i++)
            {
                const Members blend = one(i);
                ScriptObject& mode = ModeIn(m, blend);
                float &weight = blend.Get<float>(u"Weight"), &left = blend.Get<float>(u"BlendTime2Go");
                const float target = blend.Get<float>(u"TargetWeight");
                if (seconds < left)
                {
                    const float part = Power(seconds / left, blend.Get<float>(u"BlendExponent"));
                    left = left - seconds;
                    Field<float>(m, mode, u"Weight") = weight = MulAdd(target - weight, part, weight);
                    continue;
                }
                left = 0.0f;
                Field<float>(m, mode, u"Weight") = weight = target;
                if (target < kNothing)
                    Drop(m, state, camera, u"CameraPaths", i--, 1);
            }

            int32_t start = blends.count - 1;
            while (start > 0 && !(one(start).Get<float>(u"Weight") > kNearlyOne))
                start--;
            float most = 0.0f;
            Mixture mix{ out, {} };
            for (int32_t i = start < 0 ? 0 : start; i < blends.count; i++)
            {
                const Members blend = one(i);
                const float shown = Shown(blend.Get<float>(u"Weight"), blend.Get<float>(u"BlendExponent"), blend.Get<uint8_t>(u"BlendType")), part = i == start ? 1.0f : shown;
                most = Greater(most, shown);
                ScriptObject& mode = ModeIn(m, blend);
                const Look look = LookBy(m, state, mode, seconds);
                if (part < 1.0f)
                    mix.view.turned = BetweenTurns(mix.view.turned, look.turned, part);
                mix.Add(m, mode, look, part);
            }
            out = mix.view;
            Limit(m, camera, out.fov);
            return most;
        }

        // 82B48288: through cameras of the level. How much of them is seen.
        float ThroughLevel(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& out, const Members& seen)
        {
            ScriptArray& blends = Field<ScriptArray>(m, camera, u"CameraActors");
            if (blends.count <= 0)
                return 0.0f;
            const auto one = [&](int32_t i) { return InList(m, camera, u"CameraActors", blends, i); };
            const auto wanted = [&](int32_t i) { return one(i).Get<float>(u"TargetWeight") > 0.0f; };
            const auto drop = [&](int32_t i) { Drop(m, state, camera, u"CameraActors", i, 1); };
            for (int32_t i = 0; i < blends.count; i++)
            {
                if (wanted(i))
                {
                    if (!Step(one(i), seconds, false))
                        continue;
                    for (int32_t k = i - 1; k >= 0; k--) // it hides those before it
                        if (wanted(k))
                        {
                            if (one(k).Get<float>(u"TargetWeight") == one(k).Get<float>(u"Weight"))
                                break;
                        }
                        else if (Step(one(k), seconds, true))
                            drop(k), i--;
                    continue;
                }
                bool hidden = false;
                for (int32_t k = i + 1; k < blends.count && !hidden; k++)
                    hidden = wanted(k);
                if (!hidden && Step(one(i), seconds, false))
                    drop(i), i--;
            }

            if (blends.count > 0)
                seen.Get<ScriptObject*>(u"Target") = one(blends.count - 1).Get<ScriptObject*>(u"CameraActor");
            else
            {
                seen.Get<ScriptObject*>(u"Target") = Field<ScriptObject*>(m, camera, u"PCOwner");
                const ScriptArray& paths = Field<ScriptArray>(m, camera, u"CameraPaths");
                if (paths.count > 0)
                    CutTo(m, camera, ModeIn(m, InList(m, camera, u"CameraPaths", paths, paths.count - 1)));
                else if (ScriptObject* const active = ActiveMode(m, camera))
                    CutTo(m, camera, *active);
            }

            int32_t start = blends.count - 1;
            while (start > 0 && one(start).Get<float>(u"Weight") < kNearlyOne)
                start--;
            float most = 0.0f;
            for (int32_t i = start < 0 ? 0 : start; i < blends.count; i++)
            {
                ScriptObject* const actor = m.Use(one(i).Get<ScriptObject*>(u"CameraActor"));
                if (!actor)
                    continue;
                bool& black = Field<bool>(m, camera, u"bConstrainAspectRatio");
                black = black || Field<bool>(m, *actor, u"bConstrainAspectRatio");
                seen.Get<float>(u"AspectRatio") = Field<float>(m, *actor, u"AspectRatio");
                Field<float>(m, camera, u"CamOverridePostProcessAlpha") = Field<float>(m, *actor, u"CamOverridePostProcessAlpha");
                const ObjectVariable &to = VariableOf(m, *camera.type, u"CamPostProcessSettings"), &from = VariableOf(m, *actor->type, u"CamOverridePostProcess");
                CopyValue(to, camera.data + to.offset, actor->data + from.offset);
                View view;
                if (Is(m, *actor, u"SHGame.SHCameraActor"))
                    view = LookThroughLevel(m, state, *actor, seconds);
                else
                {
                    view = EyesOf(m, *actor);
                    view.fov = Field<float>(m, *actor, u"FOVAngle");
                }
                const float weight = one(i).Get<float>(u"Weight");
                out = Blend(out, view, i == start ? 1.0f : weight);
                most = Greater(most, weight);
            }
            Field<Rotator>(m, camera, u"CameraActorViewRotation") = { 0, out.turned.yaw, 0 };
            return most;
        }

        // ---- Films ----

        ScriptObject& UsualActor(ScriptMachine& m) { return *m.DefaultObject(ClassNamed(m, u"Engine.CameraActor")); }

        void CopySettings(ScriptMachine& m, ScriptObject& to, const char16_t* in, ScriptObject& from, const char16_t* what)
        {
            const ObjectVariable &a = VariableOf(m, *to.type, in), &b = VariableOf(m, *from.type, what);
            CopyValue(a, to.data + a.offset, from.data + b.offset);
        }

        // 8251C020: the actor that films move is where they begin
        void ResetActor(ScriptMachine& m, ScriptObject& actor, ScriptObject* anim)
        {
            Field<Vector>(m, actor, u"Location") = {};
            Field<Rotator>(m, actor, u"Rotation") = {};
            if (!anim)
                return;
            ScriptObject& usual = UsualActor(m);
            Field<float>(m, actor, u"AspectRatio") = Field<float>(m, usual, u"AspectRatio");
            Field<float>(m, actor, u"FOVAngle") = Field<float>(m, *anim, u"BaseFOV");
            Field<float>(m, actor, u"DrawScale") = Field<float>(m, usual, u"DrawScale");
            Field<Vector>(m, actor, u"DrawScale3D") = Field<Vector>(m, usual, u"DrawScale3D");
            CopySettings(m, actor, u"CamOverridePostProcess", *anim, u"BasePPSettings");
            Field<float>(m, actor, u"CamOverridePostProcessAlpha") = Field<float>(m, *anim, u"BasePPSettingsAlpha");
        }

        // What a view is moved by, in the space that says
        void Move(View& view, const Vector& by, const Rotator& turn, uint8_t space, const Matrix& own, bool film)
        {
            const Matrix now = Turn(view.turned);
            const auto moved = [&](const Matrix& axes) {
                const auto& r = axes.m;
                const auto one = [&](size_t i) { return MulAdd(r[3][i], 0.0f, MulAdd(r[0][i], by.x, MulAdd(r[2][i], by.z, r[1][i] * by.y))); };
                if (!film)
                    return Vector{ one(0), one(1), one(2) };
                if (space == 0)
                {
                    const auto other = [&](size_t i) { return MulAdd(r[3][i], 0.0f, MulAdd(r[2][i], by.z, MulAdd(r[1][i], by.y, r[0][i] * by.x))); };
                    return Vector{ other(0), other(1), other(2) };
                }
                return Vector{ MulAdd(r[3][0], 0.0f, MulAdd(r[1][0], by.y, MulAdd(r[0][0], by.x, r[2][0] * by.z))), one(1), one(2) };
            };
            const Matrix turned = Turn(turn);
            if (space == 0)
            {
                view.at = view.at + moved(now);
                view.turned = (turned * now).ToRotator();
                return;
            }
            const Matrix axes = space == 2 ? own : Identity();
            view.at = view.at + moved(axes);
            const Matrix there = now * axes.Inverse();
            view.turned = ((there * (turned * there.Inverse())) * now).ToRotator();
        }

        // 8251B548
        void ApplyFilm(ScriptMachine& m, ScriptObject* actor, ScriptObject& film, View& view)
        {
            if (!actor)
                throw ScriptError("a film for a camera without its actor");
            const float weight = Field<float>(m, film, u"CurrentBlendWeight");
            const Vector& at = Field<Vector>(m, *actor, u"Location");
            const Rotator& turned = Field<Rotator>(m, *actor, u"Rotation");
            const auto part = [&](int32_t angle) { return WholeNumber(float(angle) * weight); };
            Move(view, { at.x * weight, at.y * weight, at.z * weight }, { part(turned.pitch), part(turned.yaw), part(turned.roll) }, Field<uint8_t>(m, film, u"PlaySpace"),
                 Field<Matrix>(m, film, u"UserPlaySpaceMatrix"), true);
            view.fov = MulAdd(Field<float>(m, *actor, u"FOVAngle") - Field<float>(m, UsualActor(m), u"FOVAngle"), weight, view.fov);
        }

        void LetGo(ScriptMachine& m, ScriptObject& camera, ScriptObject* film)
        {
            Append(m, camera, u"FreeAnims", film);
        }

        // 82B48AB0: one film more or less strong, with the distance to what shakes the player
        void Shaking(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& view)
        {
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, camera, name); };
            ScriptObject* const film = m.Use(Field<ScriptObject*>(m, camera, u"ShakeCameraAnimInst"));
            if (!film || (WorldInfo(state) && WorldWaits(m, state)))
                return;
            const Strength strength = StrengthOf(m, camera);
            float &weight = number(u"ShakeBlendWeight"), &target = number(u"ShakeBlendTargetWeight"), &time = number(u"ShakeBlendTime2Go");
            Field<float>(m, *film, u"BasePlayScale") = weight * strength.scale;
            Field<float>(m, *film, u"PlayRate") = weight * strength.rate;
            if (ScriptObject* const waveform = m.Use(Field<ScriptObject*>(m, camera, u"ShakeForceFeedbackWaveform")))
                if (const ScriptArray& samples = Field<ScriptArray>(m, *waveform, u"Samples"); samples.count != 0)
                {
                    const Members first = InList(m, *waveform, u"Samples", samples, 0);
                    first.Get<uint8_t>(u"LeftAmplitude") = uint8_t(int64_t(float(strength.left) * weight));
                    first.Get<uint8_t>(u"RightAmplitude") = uint8_t(int64_t(float(strength.right) * weight));
                }
            ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, camera, u"AnimCameraActor"));
            if (actor)
                ResetActor(m, *actor, m.Use(Field<ScriptObject*>(m, *film, u"CamAnim")));
            UpdateFilm(m, state, *film, seconds, false);
            if (Field<float>(m, *film, u"CurrentBlendWeight") > 0.0f)
                ApplyFilm(m, actor, *film, view);
            if (time > 0.0f)
            {
                if (seconds < time)
                {
                    const float part = seconds / time;
                    time = time - seconds;
                    weight = MulAdd(target - weight, part, weight);
                }
                else if (target == 0.0f)
                    Stop(m, state, *film, true);
            }
            if (float& lasts = number(u"ShakeDuration"); lasts > 0.0f)
            {
                if (seconds < lasts)
                    lasts = lasts - seconds;
                else
                {
                    lasts = 0.0f;
                    if (const float fade = number(u"ShakeBlendOut"); fade > 0.0f)
                        target = 0.0f, time = fade;
                    else
                        Stop(m, state, *film, false);
                }
            }
            if (!Field<bool>(m, *film, u"bFinished"))
                return;
            LetGo(m, camera, film);
            Field<ScriptObject*>(m, camera, u"ShakeCameraAnimInst") = nullptr;
            Field<ScriptObject*>(m, camera, u"ShakeCameraTarget") = nullptr;
            m.Tell(camera, u"StopShakeForceFeedbackWaveform");
        }

        // ---- What changes a camera's view (Engine.CameraModifier) ----

        // 8251C230
        void UpdateAlpha(ScriptMachine& m, ScriptObject& modifier, float seconds)
        {
            const float target = Field<bool>(m, modifier, u"bPendingDisable") ? 0.0f : 1.0f; // 8251C208
            Field<float>(m, modifier, u"TargetAlpha") = target;
            float& alpha = Field<float>(m, modifier, u"Alpha");
            const float time = Field<float>(m, modifier, target == 0.0f ? u"AlphaOutTime" : u"AlphaInTime");
            if (!(time > 0.0f))
            {
                alpha = target;
                return;
            }
            const double often = 1.0 / double(time);
            if (alpha > target)
            {
                const float now = float(std::fma(-often, double(seconds), double(alpha)));
                alpha = now - target >= 0.0f ? now : target;
            }
            else
            {
                const float now = float(std::fma(often, double(seconds), double(alpha)));
                alpha = now - target >= 0.0f ? target : now;
            }
        }

        // 8251C308
        float Swing(const Members& oscillator, float seconds, float& offset)
        {
            const float amplitude = oscillator.Get<float>(u"Amplitude");
            if (amplitude == 0.0f)
                return 0.0f;
            offset = MulAdd(oscillator.Get<float>(u"Frequency"), seconds, offset);
            return amplitude * float(Sin(double(offset)));
        }

        // 8251C380
        void OneShake(ScriptMachine& m, ScriptObject& modifier, const Members& shake, float seconds, View& view)
        {
            ScriptObject* const source = m.Use(shake.Get<ScriptObject*>(u"SourceShake"));
            if (!source)
                return;
            const float strength = Field<float>(m, modifier, u"Alpha") * shake.Get<float>(u"Scale"); // function 304
            if (!(strength > 0.0f))
                return;
            if (ScriptObject* const film = m.Use(shake.Get<ScriptObject*>(u"AnimInst")))
            {
                float& scale = Field<float>(m, *film, u"TransientScaleModifier");
                scale = scale * strength;
            }
            float &left = shake.Get<float>(u"OscillatorTimeRemaining"), &in = shake.Get<float>(u"CurrentBlendInTime"), &out = shake.Get<float>(u"CurrentBlendOutTime");
            bool &begins = shake.Get<bool>(u"bBlendingIn"), &ends = shake.Get<bool>(u"bBlendingOut");
            const float lasts_in = Field<float>(m, *source, u"OscillationBlendInTime"), lasts_out = Field<float>(m, *source, u"OscillationBlendOutTime");
            if (left > 0.0f)
            {
                const float now = left - seconds;
                left = -now >= 0.0f ? 0.0f : now;
            }
            const bool began = begins;
            if (began)
                in = in + seconds;
            if (ends)
                out = out + seconds;
            bool over = left == 0.0f;
            if (!over && left < lasts_out)
            {
                ends = true;
                out = lasts_out - left;
            }
            if (began && in > lasts_in)
                begins = false;
            if (ends && out > lasts_out)
            {
                out = lasts_out;
                over = true;
            }
            const float a = begins ? in / lasts_in : 1.0f, b = ends ? 1.0f - out / lasts_out : 1.0f;
            if (over)
                return;
            const float weight = strength * (a - b >= 0.0f ? b : a);
            if (!(weight > 0.0f))
                return;
            const Members places = Inside(m, *source, u"LocOscillation"), turns = Inside(m, *source, u"RotOscillation");
            Vector &place = shake.Get<Vector>(u"LocSinOffset"), &turn = shake.Get<Vector>(u"RotSinOffset");
            const float x = Swing(places.Inside(u"X"), seconds, place.x), y = Swing(places.Inside(u"Y"), seconds, place.y), z = Swing(places.Inside(u"Z"), seconds, place.z);
            const int32_t pitch = WholeNumber(Swing(turns.Inside(u"Pitch"), seconds, turn.x) * weight), yaw = WholeNumber(Swing(turns.Inside(u"Yaw"), seconds, turn.y) * weight);
            const int32_t roll = WholeNumber(Swing(turns.Inside(u"Roll"), seconds, turn.z) * weight);
            Move(view, { x * weight, y * weight, z * weight }, { pitch, yaw, roll }, shake.Get<uint8_t>(u"PlaySpace"), shake.Get<Matrix>(u"UserPlaySpaceMatrix"), false);
            view.fov = MulAdd(Swing(Inside(m, *source, u"FOVOscillation"), seconds, shake.Get<float>(u"FOVSinOffset")), weight, view.fov);
        }

        // Function 284 of a modifier; no one has the last word.
        bool Modify(ScriptMachine& m, EngineState& state, ScriptObject& modifier, float seconds, View& view)
        {
            const bool shakes = Is(m, modifier, u"Engine.CameraModifier_CameraShake");
            if (Is(m, modifier, u"SHGame.SHCameraModifier_CameraShake") && (!WorldInfo(state) || WorldWaits(m, state))) // 82B451C8
                return false;
            if (shakes) // 8251CC28
                UpdateAlpha(m, modifier, seconds);
            if (Field<bool>(m, modifier, u"bPendingDisable") && !(Field<float>(m, modifier, u"Alpha") > 0.0f)) // 8251C170
                m.Tell(modifier, u"DisableModifier", true);
            if (!shakes || !(Field<float>(m, modifier, u"Alpha") > 0.0f))
                return false;
            ScriptArray& all = Field<ScriptArray>(m, modifier, u"ActiveShakes");
            for (int32_t i = 0; i < all.count; i++)
                OneShake(m, modifier, InList(m, modifier, u"ActiveShakes", all, i), seconds, view);
            for (int32_t i = all.count - 1; i >= 0; i--)
            {
                const Members shake = InList(m, modifier, u"ActiveShakes", all, i);
                if (shake.Get<ScriptObject*>(u"SourceShake"))
                {
                    if (shake.Get<float>(u"OscillatorTimeRemaining") != 0.0f)
                        continue;
                    if (ScriptObject* const film = m.Use(shake.Get<ScriptObject*>(u"AnimInst")); film && !Field<bool>(m, *film, u"bFinished"))
                        continue;
                }
                RemoveFromArray(ElementOf(m, modifier, u"ActiveShakes"), all, i, 1);
            }
            return false;
        }

        // Function 888 of the player's camera, 82B47718
        void Changes(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& view)
        {
            if (WorldInfo(state) && !WorldWaits(m, state))
                ApplyModifiers(m, state, camera, seconds, view);
        }

        ScriptObject* FirstPlayersController(ScriptMachine& m, EngineState& state)
        {
            for (ScriptObject* player : Players(m, state))
                if (ScriptObject* const who = As(m, player, u"SHGame.SHPlayerController"))
                    return who;
            return nullptr;
        }
    }

    namespace CameraParts
    {
        void UpdateFilm(ScriptMachine& m, EngineState& state, ScriptObject& film, float seconds, bool jump)
        {
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, film, name); };
            const auto flag = [&](const char16_t* name) -> bool& { return Field<bool>(m, film, name); };
            if (ScriptObject*& node = Field<ScriptObject*>(m, film, u"SourceAnimNode"))
                if (ScriptObject* const mesh = Field<ScriptObject*>(m, *node, u"SkelComponent"); !mesh || IsLeaving(m, *mesh))
                {
                    node = nullptr;
                    Stop(m, state, film, true);
                }
            ScriptObject* const anim = m.Use(Field<ScriptObject*>(m, film, u"CamAnim"));
            if (!anim || flag(u"bFinished"))
                return;
            float &now = number(u"CurTime"), &in = number(u"CurBlendInTime"), &out = number(u"CurBlendOutTime");
            const float lasts = Field<float>(m, *anim, u"AnimLength"), lasts_in = number(u"BlendInTime"), lasts_out = number(u"BlendOutTime");
            bool &begins = flag(u"bBlendingIn"), &ends = flag(u"bBlendingOut"), over = false;
            now = MulAdd(number(u"PlayRate"), seconds, now);
            if (begins)
                in = in + seconds;
            if (ends)
                out = out + seconds;
            if (flag(u"bLooping"))
            {
                if (now > lasts)
                    now = now - lasts;
            }
            else if (now > lasts)
                over = true;
            else if (const float last = lasts - lasts_out; now > last)
            {
                ends = true;
                out = now - last;
            }
            if (begins && in > lasts_in)
                begins = false;
            if (ends && out > lasts_out)
            {
                out = lasts_out;
                over = true;
            }
            const float a = begins ? in / lasts_in : 1.0f, b = ends ? 1.0f - out / lasts_out : 1.0f;
            number(u"CurrentBlendWeight") = ((a - b >= 0.0f ? b : a) * number(u"TransientScaleModifier")) * number(u"BasePlayScale");

            ScriptObject* const group = m.Use(Field<ScriptObject*>(m, film, u"InterpGroupInst"));
            if (!group)
                throw ScriptError("a camera's film without its group");
            UpdateFilmGroup(m, state, *group, now, jump);
            ScriptObject *const track = m.Use(Field<ScriptObject*>(m, film, u"MoveTrack")), *const instance = m.Use(Field<ScriptObject*>(m, film, u"MoveInst"));
            if (ScriptObject* const actor = FilmActorOf(m, *group); actor && track && instance)
                MoveAlong(m, state, *actor, *track, *instance, now, seconds);
            if (over)
                return Stop(m, state, film, true);
            if (float& left = number(u"RemainingTime"); left > 0.0f)
            {
                left = left - seconds;
                if (left <= 0.0f)
                    Stop(m, state, film, false);
            }
        }

        void ApplyModifiers(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds, View& view)
        {
            const ScriptArray& modifiers = Field<ScriptArray>(m, camera, u"ModifierList");
            for (int32_t i = 0; i < modifiers.count; i++)
                if (ScriptObject* const modifier = m.Use(Steps::At(modifiers, i)); modifier && !Field<bool>(m, *modifier, u"bDisabled")) // function 288, 8251C2E8
                    if (Modify(m, state, *modifier, seconds, view))
                        break;

            ScriptObject* const actor = m.Use(Field<ScriptObject*>(m, camera, u"AnimCameraActor"));
            ScriptArray& films = Field<ScriptArray>(m, camera, u"ActiveAnims");
            for (int32_t i = 0; i < films.count; i++)
            {
                ScriptObject* const film = m.Use(Steps::At(films, i));
                if (!film)
                    throw ScriptError("a camera that plays no film");
                if (!Field<bool>(m, *film, u"bFinished"))
                {
                    if (!actor)
                        throw ScriptError("a film for a camera without its actor");
                    ResetActor(m, *actor, m.Use(Field<ScriptObject*>(m, *film, u"CamAnim")));
                    UpdateFilm(m, state, *film, seconds, false);
                    CopySettings(m, *film, u"LastPPSettings", *actor, u"CamOverridePostProcess");
                    Field<float>(m, *film, u"LastPPSettingsAlpha") = Field<float>(m, *actor, u"CamOverridePostProcessAlpha");
                    if (Field<float>(m, *film, u"CurrentBlendWeight") > 0.0f)
                        ApplyFilm(m, actor, *film, view);
                }
                if (Field<bool>(m, *film, u"bFinished") && Field<bool>(m, *film, u"bAutoReleaseWhenFinished"))
                {
                    for (int32_t k = films.count - 1; k >= 0; k--)
                        if (Steps::At(films, k) == film)
                            RemoveFromArray(ElementOf(m, camera, u"ActiveAnims"), films, k, 1);
                    LetGo(m, camera, film);
                    i--;
                }
                Field<float>(m, *film, u"TransientScaleModifier") = 1.0f;
            }
            if (!actor)
                throw ScriptError("a camera without the actor for its films");
            Field<Vector>(m, *actor, u"Location") = {};
            Field<Rotator>(m, *actor, u"Rotation") = {};
        }

        View LookThroughLevel(ScriptMachine& m, EngineState& state, ScriptObject& actor, float seconds)
        {
            const Members known = Inside(m, actor, u"CachedPOV");
            if (WorldInfo(state) && WorldWaits(m, state))
                return ViewOf(known);
            const auto flag = [&](const char16_t* name) { return Field<bool>(m, actor, name); };
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, actor, name); };
            const bool zooms = flag(u"bEnableZoom"), traces = flag(u"bTracePlayer"), shifts = flag(u"bEnableTranslation"), in_film = flag(u"bMatineeAnimated");
            Vector& at = Field<Vector>(m, actor, u"Location");
            Rotator& turned = Field<Rotator>(m, actor, u"Rotation");
            ScriptObject* const base = m.Use(Field<ScriptObject*>(m, actor, u"Base"));
            ScriptObject* const player = zooms || traces || shifts ? FirstPlayersController(m, state) : nullptr;
            ScriptObject* const input = player ? m.Use(Field<ScriptObject*>(m, *player, u"PlayerInput")) : nullptr;
            const auto limited = [](float v, float least, float most) { return v < least ? least : v < most ? v : most; };

            if (zooms && input)
            {
                float& fov = number(u"FOVAngle");
                const float before = fov;
                fov = limited(MulAdd(number(u"ZoomSpeedRatio"), Field<float>(m, *input, u"RawJoyUp"), before), number(u"MinZoomAngle"), number(u"MaxZoomAngle"));
                if (const float change = fov - before; std::fabs(change) > 0.0f)
                    Heard(m, state, actor, change > 0.0f ? 1 : -1, u"AudioComponent_ZoomOut", u"AudioComponent_ZoomIn");
                else
                    Heard(m, state, actor, 0, u"AudioComponent_ZoomIn", u"AudioComponent_ZoomOut");
            }
            if (flag(u"bRotationControlledByPlayerCamera") && in_film)
            {
                const Rotator& more = Field<Rotator>(m, actor, u"LocalRotation");
                if (base)
                {
                    const Matrix below = Turn(Field<Rotator>(m, *base, u"Rotation"));
                    turned = (Turn(Plus((Turn(turned) * below.Inverse()).ToRotator(), more)) * below).ToRotator();
                }
                else
                    turned = Near(Plus(more, turned));
            }
            if (ScriptObject* const pawn = traces && player ? m.Use(Field<ScriptObject*>(m, *player, u"Pawn")) : nullptr)
            {
                const auto r = ActorToWorld(m, *pawn).m;
                const Vector& o = Field<Vector>(m, actor, u"PlayerTracePointOffset");
                const Vector point{ MulAdd(r[0][0], o.x, MulAdd(r[2][0], o.z, r[1][0] * o.y)) + r[3][0], MulAdd(r[1][1], o.y, MulAdd(r[0][1], o.x, r[2][1] * o.z)) + r[3][1],
                                    MulAdd(r[1][2], o.y, MulAdd(r[0][2], o.x, r[2][2] * o.z)) + r[3][2] };
                Vector way = Less(point, at);
                if (const float square = SquareXzy(way); square != 1.0f)
                {
                    const float by = square < 0x1.5798eep-27f ? 0.0f : float(1.0 / std::sqrt(double(square)));
                    way = by == 0.0f ? Vector{} : Vector{ by * way.x, way.y * by, way.z * by };
                }
                const Rotator first = Field<Rotator>(m, actor, u"InitRotation"), aside = Near(Minus(ToRotator(way), first));
                const float pitch = limited(float(aside.pitch) * kDegrees, number(u"AngleDownLimit"), number(u"AngleUpLimit"));
                const float yaw = limited(float(aside.yaw) * kDegrees, number(u"AngleLeftLimit"), number(u"AngleRightLimit"));
                turned = Near({ Plus(WholeNumber(pitch * kUnits), first.pitch), Plus(WholeNumber(yaw * kUnits), first.yaw), first.roll });
                if (base && flag(u"bHardAttach"))
                    Field<Rotator>(m, actor, u"RelativeRotation") = (Turn(turned) * ActorToWorld(m, *base).Inverse()).ToRotator();
            }
            if (shifts && input)
            {
                const float right = Field<float>(m, *input, u"RawJoyRight"), up = Field<float>(m, *input, u"RawJoyUp");
                struct Two
                {
                    float x, y;
                };
                const Two &least = Field<Two>(m, actor, u"MinTranslation"), &most = Field<Two>(m, actor, u"MaxTranslation");
                const float y = right > 0.0f ? most.y * right : -(least.y * right), x = up > 0.0f ? most.x * up : -(least.x * up);
                Vector& by = Field<Vector>(m, actor, u"InputTranslation");
                by = Mixed(by, { x, y, 0.0f }, Part(seconds, number(u"TranslationTime")));
                const auto r = Turn(base ? Field<Rotator>(m, *base, u"Rotation") : turned).m;
                const auto one = [&](size_t i) { return MulAdd(r[3][i], 0.0f, MulAdd(r[0][i], by.x, MulAdd(r[2][i], by.z, r[1][i] * by.y))); };
                const Vector way{ one(0), one(1), one(2) };
                Vector& applied = Field<Vector>(m, actor, u"AppliedInputTranslation");
                if (in_film)
                {
                    at = way + at;
                    applied = {};
                }
                else
                {
                    at = Less(at, applied);
                    applied = way;
                    at = at + applied;
                }
            }
            const View view{ at, turned, number(u"FOVAngle") };
            Give(known, view);
            return view;
        }

        void UpdateView(ScriptMachine& m, EngineState& state, ScriptObject& camera, const Members& out, float seconds)
        {
            const auto number = [&](const char16_t* name) -> float& { return Field<float>(m, camera, name); };
            int32_t& tag = Field<int32_t>(m, camera, u"UpdateTag");
            tag = Plus(tag, 1);
            if (Field<bool>(m, camera, u"bDebugCamera"))
                throw NotWritten("a camera that flies around"); // 82B48D50
            const Members pov = out.Inside(u"POV");
            const View cached = ViewOf(Inside(m, camera, u"CameraCache").Inside(u"POV"));
            ScriptObject* const person = m.Use(PawnOf(m, camera));
            if (!person)
                return Give(pov, cached);

            const auto active = [&] { return m.Use(ActiveMode(m, camera)); };
            ScriptObject* const info = WorldInfo(state);
            if (ScriptObject* const game = info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr)
                if (ScriptObject* const world = m.Use(Field<ScriptObject*>(m, *game, u"WorldState")))
                {
                    const bool other = Inside(m, *world, u"WorldType").Get<uint8_t>(u"Current") == 1;
                    if (bool& known = Field<bool>(m, camera, u"bOtherWorld"); known != other)
                    {
                        known = other;
                        ScriptObject* const mode = active();
                        if (!mode)
                            throw ScriptError("a camera without a way to look");
                        SetMode(m, state, camera, ClassOf(m, *mode), number(u"SwitchWorldBlendTime"));
                    }
                }

            const int32_t& health = Field<int32_t>(m, *person, u"Health");
            Vector place = Field<Vector>(m, *person, u"Location");
            if (health > 0 && Field<ScriptArray>(m, camera, u"CameraActors").count <= 0) // up and down slower than the player
            {
                float change = Origin(Field<Matrix>(m, camera, u"PawnMatrix")).z - place.z;
                change = change < -30.0f ? -30.0f : change < 50.0f ? change : 50.0f;
                place.z = MulAdd(seconds < 0x1.333334p-2f ? LessMul(seconds, 0x1.aaaaaap+1f, 1.0f) : 0.0f, change, place.z);
            }
            Field<Matrix>(m, camera, u"PawnMatrix") = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), place);

            const auto change = [&](const char16_t* what, const char16_t* target, const char16_t* time) {
                float &left = number(time), &value = number(what);
                if (!(left > 0.0f))
                    return false;
                const float part = Part(seconds, left);
                left = left - seconds;
                value = MulAdd(number(target) - value, part, value);
                return true;
            };
            if (change(u"CameraOffsetModifier", u"TargetCameraOffsetModifier", u"CameraOffsetModifierInterpTime2Go"))
            {
                const ScriptArray& modes = Field<ScriptArray>(m, camera, u"CameraModes");
                for (int32_t i = 0; i < modes.count; i++)
                    PlaceEye(m, Steps::At(modes, i) ? *Steps::At(modes, i) : throw ScriptError("a camera with a way to look that is none"));
            }
            change(u"CameraFOVModifier", u"TargetCameraFOVModifier", u"CameraFOVModifierInterpTime2Go");
            change(u"RollAngle", u"TargetRollAngle", u"Time2TargetRollAngle");

            View own, path, level;
            ThroughModes(m, state, camera, seconds, own);
            const float on_path = AlongPaths(m, state, camera, seconds, path), in_level = ThroughLevel(m, state, camera, seconds, level, out);
            if (health <= 0)
            {
                if (ScriptObject* const mode = active(); !mode || !ShowsDeath(m, *mode))
                    own = cached;
                path = cached;
                Drop(m, state, camera, u"CameraPaths", 0, Field<ScriptArray>(m, camera, u"CameraPaths").count);
            }
            if (const float roll = number(u"RollAngle"); std::fabs(roll) > 0.0f)
                own.turned = Near({ own.turned.pitch, own.turned.yaw, Plus(WholeNumber(roll * kUnits), own.turned.roll) });

            ScriptObject* const mode = active();
            const bool alone = mode && ForItself(m, *mode);
            View view = own;
            if (!alone && on_path > 0.0f)
                view = Blend(view, path, on_path);
            bool& known = Field<bool>(m, camera, u"bCamActorBlendRotSet");
            if (alone || !(in_level > 0.0f))
                known = false;
            else if (in_level < 1.0f)
            {
                Rotator &first = Field<Rotator>(m, camera, u"CamActorBlendSrcRot"), &second = Field<Rotator>(m, camera, u"CamActorBlendDstRot");
                if (!known)
                    first = view.turned, second = level.turned, known = true;
                view.turned = TurnsBetween(view.turned, level.turned, first, second, in_level);
                view.at = Mixed(view.at, level.at, in_level);
                view.fov = MulAdd(level.fov - view.fov, in_level, view.fov);
            }
            else
                known = false, view = level;

            if (ScriptObject* const mesh = mode && ShiftsBody(m, *mode) ? As(m, Field<ScriptObject*>(m, *person, u"Mesh"), u"SHGame.SHAnimSkelMeshComponent") : nullptr)
            {
                const Vector& to = Field<Vector>(m, *person, u"Location");
                const float dx = to.x - view.at.x, dy = to.y - view.at.y, distance = std::sqrt(MulAdd(dy, dy, dx * dx)), near_by = number(u"MeshShiftTestDistance");
                float wanted = 0.0f;
                if (distance < near_by)
                    if (const float too_near = near_by - distance, most = number(u"MeshShiftMaxDistance"); !(too_near < 0.0f))
                        wanted = too_near < most ? too_near : most;
                const float by = distance > kNothing ? 1.0f / distance : 0.0f;
                float& shift = number(u"MeshShift");
                shift = (MulAdd(wanted - shift, Part(seconds, number(u"MeshShiftInterpTime")), shift) * (1.0f - in_level)) * (1.0f - on_path);
                Field<Vector>(m, *mesh, u"ExternalTranslation") = { (dx * by) * shift, (dy * by) * shift, (by * 0.0f) * shift };
            }

            const Vector before = view.at;
            Shaking(m, state, camera, seconds, view);
            Changes(m, state, camera, seconds, view);
            if (!(before == view.at)) // not through a wall
            {
                bool *const flags[] = { &Field<bool>(m, camera, u"bCollideActors"), &Field<bool>(m, camera, u"bCollideWorld"), &Field<bool>(m, camera, u"bBlockActors") };
                const bool were[] = { *flags[0], *flags[1], *flags[2] };
                for (bool* flag : flags)
                    *flag = true;
                const float radius = number(u"CameraRadius");
                if (const auto hit = FirstInWay(m, state, camera, before, view.at, { radius, radius, radius }, kInTheWay))
                {
                    const Vector way = Less(view.at, before);
                    view.at = { way.x * hit->time + before.x, way.y * hit->time + before.y, way.z * hit->time + before.z };
                }
                for (size_t i = 0; i < 3; i++)
                    *flags[i] = were[i];
            }
            Give(pov, view);
            PlaceActor(m, state, camera, view.at);
            MoveActor(m, state, camera, {}, view.turned);
            FollowActor(m, state, camera);
        }
    }

    void RegisterCameraFrame(ScriptMachine& machine, EngineState& state)
    {
        const auto view_of = [](NativeCall& call, size_t i) { return Members(call.machine, *call.function.parameters[i]->structure, call.Place(i)); };
        machine.Register(u"SHGame.SHPlayerCamera.InternalUpdateViewTarget", [&state, view_of](NativeCall& call) { // 82B3D7D8
            UpdateView(call.machine, state, *call.self, view_of(call, 0), call.Get<float>(1, 0.0f));
        });
        machine.Register(u"SHGame.SHPlayerCamera.ApplyCameraModifiers", [&state, view_of](NativeCall& call) { // 82595B10
            const Members pov = view_of(call, 1);
            View view = ViewOf(pov);
            Changes(call.machine, state, *call.self, call.Get<float>(0, 0.0f), view);
            Give(pov, view);
        });
        machine.Register(u"SHGame.SHCameraModifier_CameraShake.ModifyCamera", [&state, view_of](NativeCall& call) { // 825951F8
            const Members pov = view_of(call, 2);
            View view = ViewOf(pov);
            const bool last = Modify(call.machine, state, *call.self, call.Get<float>(1, 0.0f), view);
            Give(pov, view);
            call.Return(last);
        });
        machine.Register(u"Engine.CameraModifier.UpdateAlpha", [](NativeCall& call) { UpdateAlpha(call.machine, *call.self, call.Get<float>(1, 0.0f)); }); // 82595370
    }
}
