#include "smashed_things.h"
#include "animation_trees.h"
#include "animation_turns.h"
#include "animations.h"
#include "bone_meshes.h"
#include "components.h"
#include "particles.h"
#include "sequences.h"
#include "sounds.h"
#include "text.h"

#include <algorithm>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kBroken = 2; // SmashableActor.State

        // 82B1EA20. `part`: 0 if a part of it broke, 1 if that was the last
        void TellBroken(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject* attacker, int32_t part)
        {
            RaiseEvents(m, state, actor, u"SHGame.SeqEvent_SmashableActor", attacker, part);
        }

        Members StepOf(ScriptMachine& m, ScriptObject& actor)
        {
            const ScriptArray& steps = Field<ScriptArray>(m, actor, u"SmashSteps");
            const int32_t now = Field<int32_t>(m, actor, u"CurrentSmashStep");
            if (now < 0 || now >= steps.count)
                throw ScriptError("a thing that breaks in more steps than it has");
            return InList(m, actor, u"SmashSteps", steps, now);
        }

        // 82B18910, 82B189D8: how a blow sounds and looks, as the step has it or else as the thing has
        void ShowBlow(ScriptMachine& m, EngineState& state, ScriptObject& actor, const char16_t* sound, const char16_t* particles)
        {
            const Members own = StepOf(m, actor).Inside(u"Effect"), usual = Inside(m, actor, u"DefaultEffect");
            const auto one = [&](const char16_t* name) {
                ScriptObject* const is = own.Get<ScriptObject*>(name);
                return m.Use(is ? is : usual.Get<ScriptObject*>(name));
            };
            ScriptObject *const cue = one(sound), *const speaker = m.Use(Field<ScriptObject*>(m, actor, u"AudioComponent"));
            if (cue && speaker)
            {
                HaltSound(m, state, *speaker);
                Field<ScriptObject*>(m, *speaker, u"SoundCue") = cue;
                Field<Vector>(m, *speaker, u"Location") = Field<Vector>(m, actor, u"Location");
                StartSound(m, state, *speaker);
            }
            if (ScriptObject* const effect = one(particles))
            {
                DeactivateEffect(m, state, *effect);
                ActivateEffect(m, state, *effect, false);
            }
        }

        // Its animation, which begins where it stood
        ScriptObject* AnimationOf(ScriptMachine& m, ScriptObject& actor)
        {
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"));
            return mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"Animations")) : nullptr;
        }
    }

    void ShowSmashed(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        ScriptObject* const pieces = Field<ScriptObject*>(m, actor, u"SkeletalMeshComponentDestroyed");
        const bool shows = pieces && Field<ScriptObject*>(m, *pieces, u"SkeletalMesh");
        if (shows)
        {
            if (ScriptObject* whole = Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"))
                DetachFrom(m, state, actor, *whole);
            AttachToActor(m, state, actor, Field<ScriptObject*>(m, actor, u"SkeletalMeshComponentDestroyed"));
        }
        Field<ScriptObject*>(m, actor, u"CollisionComponent") = nullptr;
        Field<bool>(m, actor, u"bCollideActors") = Field<bool>(m, actor, u"bCollideWorld") = shows;
        Field<uint8_t>(m, actor, u"State") = kBroken;
    }

    // Function 952, 82B18610: it is as far as it was when the game was saved. The last hundredth of a second of its animation is played again.
    void SmashAsSaved(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& data)
    {
        constexpr float kAgain = 0.01f;
        const float at = Field<float>(m, actor, u"AnimStartTime") = Field<float>(m, data, u"AnimStartTime");
        const int32_t step = Field<int32_t>(m, actor, u"CurrentSmashStep") = Field<int32_t>(m, data, u"CurrentSmashStep");
        const uint8_t now = Field<uint8_t>(m, actor, u"State") = uint8_t(Field<int32_t>(m, data, u"State"));
        ScriptObject& mesh = *m.Use(Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent")); // whoever calls this has looked at it
        if (ScriptObject* const animation = m.Use(Field<ScriptObject*>(m, mesh, u"Animations")); at != 0.0f)
        {
            if (Is(m, *animation, u"Engine.AnimNodeSequence")) // function 384; 82A0BD40 of a tree does nothing
                SetSequencePosition(m, state, *animation, at, false);
            StopAnimation(m, state, *animation);
            Field<bool>(m, mesh, u"bNeedsUpdateTransform") = Field<bool>(m, mesh, u"bUpdateKinematicBonesFromAnimation") = true;
            if (step != 0)
                PlayAnimation(m, state, *animation, false, 1.0f, at - kAgain);
            if (now == kBroken)
            {
                Field<ScriptObject*>(m, actor, u"CollisionComponent") = nullptr;
                Field<bool>(m, actor, u"bCollideActors") = Field<bool>(m, actor, u"bCollideWorld") = false;
                if (ScriptObject* const pieces = m.Use(Field<ScriptObject*>(m, actor, u"SkeletalMeshComponentDestroyed")); pieces && Field<ScriptObject*>(m, *pieces, u"SkeletalMesh"))
                    ShowSmashed(m, state, actor);
            }
        }
        PoseAtOnce(m, state, mesh);
        RenewAnimations(m, state, mesh);
        TickControls(m, mesh, kAgain);
    }

    // 82B181F0: what the player breaks in steps
    void TickSmashable(ScriptMachine& m, EngineState& state, ScriptObject& actor)
    {
        if (Field<int32_t>(m, actor, u"CurrentSmashStep") >= Field<int32_t>(m, actor, u"SmashStepsCount") && Field<uint8_t>(m, actor, u"State") != kBroken)
            ShowSmashed(m, state, actor);
        ScriptObject* const data = m.Use(Field<ScriptObject*>(m, actor, u"SaveDataTmp"));
        if (!data)
            return;
        ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, actor, u"SkeletalMeshComponent"));
        if (!mesh)
            throw ScriptError("a thing to smash without a mesh");
        if (!Field<ScriptObject*>(m, *mesh, u"Animations"))
            return; // it waits until there are any
        SmashAsSaved(m, state, actor, *data);
        Field<ScriptObject*>(m, actor, u"SaveDataTmp") = nullptr;
    }

    void Smash(ScriptMachine& m, EngineState& state, ScriptObject& actor, int32_t damage, ScriptObject* attacker)
    {
        ScriptObject*& last = Field<ScriptObject*>(m, actor, u"AttackerInstigator");
        last = nullptr;
        if (ScriptObject* const body = m.Use(attacker) ? m.Use(Field<ScriptObject*>(m, *attacker, u"Pawn")) : nullptr)
        {
            last = attacker;
            ScriptObject* const person = As(m, body, u"SHGame.SHPawn");
            if (!person)
                return m.Warn("something else than a person strikes a thing that breaks");
            ScriptObject* const hands = m.Use(Field<ScriptObject*>(m, *person, u"m_InventoryController"));
            const ScriptArray* const all = hands ? &Field<ScriptArray>(m, *hands, u"m_AttachPoints") : nullptr;
            ScriptObject* const weapon = all && all->count > 0 ? m.Use(InList(m, *hands, u"m_AttachPoints", *all, 0).Get<ScriptObject*>(u"m_Weapon")) : nullptr;
            if (!weapon)
                return m.Warn("somebody without a weapon strikes a thing that breaks");
            const std::u16string id = Folded(Inside(m, *m.Use(Field<ScriptObject*>(m, *weapon, u"m_Definition")), u"m_Data").Get<std::u16string>(u"m_ID"));
            const ScriptArray& kinds = Field<ScriptArray>(m, actor, u"WeaponsCausingDamage");
            const auto *first = reinterpret_cast<const std::u16string*>(kinds.data), *end = first + kinds.count;
            if (std::none_of(first, end, [&](const std::u16string& kind) { return !kind.empty() && id.starts_with(Folded(kind)); })) // 8230CB40: each stands for all that begin with it
                return;
        }
        if (Field<int32_t>(m, actor, u"CurrentSmashStep") >= Field<int32_t>(m, actor, u"SmashStepsCount"))
            return;
        float& strength = StepOf(m, actor).Get<float>(u"Hitpoints");
        const float had = std::exchange(strength, strength - float(damage));
        if (had > float(damage))
        {
            ShowBlow(m, state, actor, u"SoundHit", u"ParticleHit");
            return TellBroken(m, state, actor, attacker, 0);
        }
        if (ScriptObject* const animation = AnimationOf(m, actor))
            PlayAnimation(m, state, *animation, false, 1.0f, Field<float>(m, actor, u"AnimStartTime"));
        ShowBlow(m, state, actor, u"SoundDestroy", u"ParticleDestroy");
    }

    void HearNoteOfSmashed(ScriptMachine& m, EngineState& state, ScriptObject& actor, ScriptObject& node)
    {
        constexpr float kFurther = 0.1f; // seconds behind the note
        ScriptObject* const animation = AnimationOf(m, actor);
        if (!animation)
            return;
        float& start = Field<float>(m, actor, u"AnimStartTime");
        if (Field<float>(m, node, u"CurrentTime") < start)
            return; // the note of an earlier part
        int32_t& step = Field<int32_t>(m, actor, u"CurrentSmashStep");
        const ScriptArray& notes = Field<ScriptArray>(m, actor, u"AnimNotifies");
        if (step < 0 || step >= notes.count)
            throw ScriptError("a thing that breaks in more steps than its animation has");
        start = reinterpret_cast<const float*>(notes.data)[step] + kFurther;
        SetSequencePosition(m, state, *animation, start, false);
        StopAnimation(m, state, *animation);
        const bool last = ++step == Field<int32_t>(m, actor, u"SmashStepsCount");
        TellBroken(m, state, actor, Field<ScriptObject*>(m, actor, u"AttackerInstigator"), last);
        if (last)
            ShowSmashed(m, state, actor);
    }
}
