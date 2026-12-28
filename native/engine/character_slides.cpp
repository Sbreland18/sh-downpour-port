// SHGame.AnimStateSlide: somebody slides down a slope full of water and tries to steer. Their body is a doll meanwhile, which slides.h keeps upright;
// this is how it looks, what the player does about it, and how it goes with what is seen and heard.
#include "character_parts.h"

#include "aims.h"
#include "animation_nodes.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "blow_hits.h"
#include "components.h"
#include "particles.h"
#include "player_turn.h"
#include "scalar_math.h"
#include "screen_pictures.h"
#include "sequences.h"
#include "slides.h"
#include "sounds.h"
#include "teleport.h"
#include "world_checks.h"

#include <cmath>

namespace Native::Persons
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kSlides = 26;         // among the states of a person
        constexpr uint32_t kKeepsThings = 1024;  // what a state may forbid: the hands are not free anyway
        constexpr uint32_t kGround = 8351;
        constexpr float kPart = 0x1.0002p-15f;   // of a random number, so that it is from 0 to 1

        float& Number(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<float>(m, state, name); }
        bool& Flag(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<bool>(m, state, name); }
        ScriptObject*& One(ScriptMachine& m, ScriptObject& state, const char16_t* name) { return Field<ScriptObject*>(m, state, name); }
        Vector Row(const Matrix& a, size_t i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }
        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("something is missing of somebody who slides");
            return *one;
        }
        void PlayNamed(ScriptMachine& m, EngineState& engine, ScriptObject& tree, const char16_t* child) { PlayOnBranch(m, engine, tree, ChildNamed(m, tree, Named(m, child), false), 0.2f, true, true, false); }

        void MakeWet(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* person) // 82BE6630
        {
            const float least = Number(m, state, u"SplashGenMinDelayTime"), most = Number(m, state, u"SplashGenMaxDelayTime");
            Number(m, state, u"SplashGenDelay") = MulAdd(most - least, float(m.random.Next()) * kPart, least);
            ScriptObject& lens = Needed(m.MakeObject(m.Program().Find(u"SHGame.WetLensCameraComponent"), person ? person : engine.transient, {}, nullptr));
            One(m, state, u"WetLensCameraComponent") = &lens;
            WetLens(m, engine, lens);
            if (person)
                AttachToActor(m, engine, *person, &lens);
        }
        void MakeDry(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE6710
        {
            ScriptObject*& lens = One(m, state, u"WetLensCameraComponent");
            if (!lens)
                return;
            DryLens(m, engine, *lens);
            if (ScriptObject* const person = WhoseIs(m, state).person)
                DetachFrom(m, engine, *person, *lens);
            lens = nullptr;
        }

        // 82BE6278: water flies up behind them, and below the hand that they lean on. `lean`: 1 left, 2 right
        void ShowWater(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& mesh, ScriptObject& person, int32_t lean)
        {
            const auto show = [&](const char16_t* effect, const char16_t* socket, bool wanted) {
                std::optional<LineHit> hit;
                if (wanted)
                {
                    Matrix at;
                    SocketOnMesh(m, engine, mesh, socket, at);
                    const Vector from = Row(at, 3);
                    hit = FirstInWay(m, engine, person, from, { from.x, from.y, from.z - 30.0f }, {}, kGround);
                }
                ScriptObject& one = Needed(One(m, state, effect));
                if (hit)
                {
                    Field<Rotator>(m, one, u"Rotation") = ToRotator(Row(SlopeAt(hit->normal, hit->location), 2));
                    MarkComponent(m, engine, one, Change::Place);
                }
                SetEffectActive(m, engine, one, hit.has_value());
            };
            show(u"Slide_PSC", u"Slide", true);
            show(u"SlideLH_PSC", u"SlideLH", lean == 1);
            show(u"SlideRH_PSC", u"SlideRH", lean == 2);
        }
    }

    void EnterSlide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE4858
    {
        Flag(m, state, u"bTransitionFinished") = true;
        for (const char16_t* flag : { u"bInRagdoll", u"bFalling", u"bContactWithWetSurface", u"bContactWithDrySurface", u"bBoneLengthsSet" })
            Flag(m, state, flag) = false;
        if (engine.solid)
            engine.solid->slides.erase(&state);
        for (const char16_t* time : { u"ImpulseDelayTime", u"SlideDurationTime", u"AutoDestructionTimer", u"NoContactTimer" })
            Number(m, state, time) = 0.0f;
        Number(m, state, u"GlobalMass") = 70.0f;
        for (const char16_t* list : { u"ImpactSoundsFree", u"ImpactSoundsPlaying" })
            ResizeArray(ElementOf(m, state, list), Field<ScriptArray>(m, state, list), 0);
        const Whose who = WhoseIs(m, state);
        if (!who)
            return;
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.PawnActionSlideStart");
        ScriptObject* const tree = One(m, state, u"SlideTree") = BranchNamed(m, *who.stage, Named(m, u"Slide"));
        if (!tree || !BeginSliding(m, engine, state))
            return;
        PlayNamed(m, engine, *tree, u"Slide");
        Finish(m, &Needed(action));
        MakeWet(m, engine, state, who.person);
        SetPawnState(m, *who.person, kSlides, true, nullptr);
        if (!IsForbidden(m, *who.mesh, kKeepsThings))
            if (ScriptObject* const things = AnyBranchNamed(m, *who.mesh, Named(m, u"Items_ADD")))
                if (ScriptObject* const stage = StageOn(m, *things))
                    FadeStage(m, *stage, 0.0f);
        SetLeftHand(m, *who.mesh, false, false);
        Flag(m, state, u"bTransitionFinished") = false;
    }

    void LeaveSlide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE4A90
    {
        const Whose who = WhoseIs(m, state);
        if (!who)
            throw ScriptError("nobody stops sliding");
        if (ScriptObject* const action = ActionOf(m, *who.stage))
            Finish(m, action);
        EndSliding(m, engine, state, false);
        MakeDry(m, engine, state);
        for (const char16_t* sound : { u"AudioComp_HitDrySurface", u"AudioComp_HitWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_SlideOnWetSurface" })
            HearInstead(m, engine, nullptr, One(m, state, sound));
        LeaveSounds(m, engine, state);
        HushImpacts(m, engine, state);
        SetPawnState(m, *who.person, kSlides, false, nullptr);
        if (!IsForbidden(m, *who.mesh, kKeepsThings))
            if (ScriptObject* const things = AnyBranchNamed(m, *who.mesh, Named(m, u"Items_ADD")))
                PlayOnBranch(m, engine, *things, 0, 0.0f, true, true, false);
        SetLeftHand(m, *who.mesh, true, false);
    }

    void SlideHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject& node) // 82BE4D58
    {
        if (One(m, state, u"m_AnimStageNode") != &stage || Field<ScriptName>(m, branch, u"NodeName") != Named(m, u"Slide") || !IsCalled(m, branch, ChildOf(m, branch, node), u"SlideStart"))
            return;
        Flag(m, state, u"bTransitionFinished") = true;
        if (!BeginSliding(m, engine, state))
            return;
        PlayNamed(m, engine, Needed(One(m, state, u"SlideTree")), u"Slide");
        Flag(m, state, u"bTransitionFinished") = false;
    }

    uint32_t SlideForbids(ScriptMachine& m, ScriptObject& state) { return (Flag(m, state, u"bTransitionFinished") ? 64u : 1600u) | 272u; } // 82BE4E50

    bool SlideTakes(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject* action) // 82BE4C98
    {
        if (action && Is(m, *action, u"SHGame.PawnActionActionPointUse"))
            Flag(m, state, u"bTransitionFinished") = true;
        if (!action || !Is(m, *action, u"SHGame.PawnActionDamage"))
            return false;
        Finish(m, action);
        return true;
    }

    void DieSliding(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE4C60
    {
        EndSliding(m, engine, state, true);
        MakeDry(m, engine, state);
    }

    void PlaceBySlide(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BE4808
    {
        if (Flag(m, state, u"bInRagdoll"))
            StretchBack(m, engine, state);
    }

    void TickSlide(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BE3A70
    {
        if (!Flag(m, state, u"bInRagdoll"))
            return;
        float& lasts = Number(m, state, u"SlideDurationTime");
        lasts += seconds;
        const Whose who = WhoseIs(m, state);
        ScriptObject* const mesh = who ? TitleMesh(m, who.mesh) : nullptr;
        const SolidWorld::Id body = mesh ? HipsOf(m, engine, *mesh) : 0;
        if (!body)
            return;
        ScriptObject& person = *who.person;
        const SolidWorld& world = engine.solid->world;
        const Matrix hips = world.PlaceOf(body), upright = UprightOf(hips);
        const Vector at = Row(upright, 3);
        const ScriptName bone = Named(m, u"Hips");
        const bool matters = lasts > Number(m, state, u"DamageTestDelay");

        // Where the player wants to go
        Vector wish;
        const Matrix view = Matrix::FromRotationAndOrigin({ 0, Field<Rotator>(m, person, u"ViewRotation").yaw, 0 }, {});
        if (ScriptObject* const player = As(m, One(m, person, u"Controller"), u"SHGame.SHPlayerController"))
            if (ScriptObject* const input = One(m, *player, u"PlayerInput"))
            {
                const float side = Field<float>(m, *input, u"RawJoyRight");
                const auto part = [&](size_t i) { return view.m[1][i] * side + view.m[0][i] * 0.0f; };
                wish = { part(0), part(1), part(2) };
            }
        float& wait = Number(m, state, u"ImpulseDelayTime");
        if (wait > seconds)
            wait -= seconds;
        else if (double(MulAdd(wish.x, wish.x, MulAdd(wish.y, wish.y, wish.z * wish.z))) > kLittle)
        {
            const float by = Number(m, state, u"GlobalMass") * Number(m, state, u"ImpulseScale");
            PushBodyAt(m, engine, *mesh, { wish.x * by, wish.y * by, wish.z * by }, {}, bone, false);
            wait = Number(m, state, u"DelayBetweenImpulses");
        }

        // The person goes where the hips are
        Vector place = OnGround(m, engine, person, at, 150.0f);
        place.z += Field<float>(m, Needed(One(m, person, u"CylinderComponent")), u"CollisionHeight") + 0x1.133334p+1f;
        const float rate = double(seconds) > 1e-8 ? 1.0f / seconds : 0.0f;
        const Vector before = Field<Vector>(m, person, u"Location");
        Field<Vector>(m, person, u"Velocity") = { (place.x - before.x) * rate, (place.y - before.y) * rate, (place.z - before.z) * rate };
        PutAt(m, engine, person, place);

        // The slope as it is there
        Matrix& slope = Field<Matrix>(m, state, u"FloorMatrix");
        const Vector up = Row(slope, 2);
        const auto below = FirstInWay(m, engine, person, at, { at.x - up.x * 300.0f, at.y - up.y * 300.0f, at.z - up.z * 300.0f }, {}, kGround);
        const float height = (below ? below->time : 1.0f) * 300.0f;
        if (below && !(below->location.z > slope.m[3][2]))
            slope = SlopeAt(below->normal, below->location);
        else // it goes on as it was, and its place comes along
        {
            const Vector way{ at.x - slope.m[3][0], at.y - slope.m[3][1], at.z - slope.m[3][2] };
            const float over = MulAdd(up.x, way.x, MulAdd(up.z, way.z, up.y * way.y));
            slope.m[3][0] += way.x - over * up.x, slope.m[3][1] += way.y - up.y * over, slope.m[3][2] += way.z - up.z * over;
        }
        KeepUpright(m, engine, state, world.PlaceOf(body), false, matters);

        // What they slide on
        ScriptObject *const on_wet = One(m, state, u"AudioComp_SlideOnWetSurface"), *const on_dry = One(m, state, u"AudioComp_SlideOnDrySurface");
        bool &wet = Flag(m, state, u"bContactWithWetSurface"), &dry = Flag(m, state, u"bContactWithDrySurface");
        float& alone = Number(m, state, u"NoContactTimer");
        if (!wet && !dry)
        {
            if (alone = seconds + alone; alone > 0.2f)
                HearInstead(m, engine, nullptr, on_dry), HearInstead(m, engine, nullptr, on_wet);
        }
        else
        {
            if (alone > 0.2f)
            {
                ScriptObject *const hit_wet = One(m, state, u"AudioComp_HitWetSurface"), *const hit_dry = One(m, state, u"AudioComp_HitDrySurface");
                HearInstead(m, engine, wet ? hit_wet : hit_dry, wet ? hit_dry : hit_wet);
                Splash(m, Needed(One(m, state, u"WetLensCameraComponent")), 1.0f);
            }
            HearInstead(m, engine, wet ? on_wet : on_dry, wet ? on_dry : on_wet);
            alone = 0.0f;
        }
        wet = dry = false;
        bool& falls = Flag(m, state, u"bFalling");
        if (!(height < 100.0f))
            falls = true;
        else if (!(height > 50.0f))
            falls = false;

        // How it looks
        ScriptObject& tree = Needed(One(m, state, u"SlideTree"));
        const char16_t* const now = falls ? u"SlideFalling" : u"Slide";
        const int32_t child = ChildNamed(m, tree, Named(m, now), false);
        if (child != Field<int32_t>(m, tree, u"ActiveChildIndex"))
            PlayNamed(m, engine, tree, now);
        if (ScriptObject* const ways = falls ? nullptr : FirstBelow(m, tree, child, u"Engine.AnimNodeBlendList"))
        {
            int32_t lean = 0;
            const Vector right = Row(upright, 1);
            if (const float side = MulAdd(wish.z, right.z, MulAdd(wish.x, right.x, wish.y * right.y)); matters && std::fabs(side) > 0.25f)
                lean = side > 0.0f ? 2 : 1;
            if (lean != Field<int32_t>(m, *ways, u"ActiveChildIndex"))
            {
                ChooseChild(m, engine, *ways, lean, 0.25f);
                wait = 0.0f;
            }
            ShowWater(m, engine, state, *mesh, person, lean);
        }
        if (float& next = Number(m, state, u"SplashGenDelay"); next < seconds)
        {
            const auto between = [&](const char16_t* least, const char16_t* most) {
                const float from = Number(m, state, least);
                return MulAdd(Number(m, state, most) - from, float(m.random.Next()) * kPart, from);
            };
            const float amount = between(u"SplashGenMinAmount", u"SplashGenMaxAmount");
            next = between(u"SplashGenMinDelayTime", u"SplashGenMaxDelayTime");
            Splash(m, Needed(One(m, state, u"WetLensCameraComponent")), amount);
        }
        else
            next -= seconds;

        for (const char16_t* sound : { u"AudioComp_SlideOnWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_HitWetSurface", u"AudioComp_HitDrySurface" })
            if (ScriptObject* const one = One(m, state, sound))
                Field<Vector>(m, *one, u"Location") = Field<Vector>(m, person, u"Location");
        ClearImpacts(m, engine, state);
        if (!matters)
            return;

        // Never too slow, and whoever lies still at the end is dead
        const Vector x = Row(slope, 0);
        if (const float least = Number(m, state, u"MinimalSlideVelocity"); least > 0.0f)
        {
            const Vector v = world.VelocityOf(body);
            if (const float along = MulAdd(v.y, x.y, MulAdd(x.x, v.x, v.z * x.z)); along < least)
            {
                const float more = least - along;
                PushBodyAt(m, engine, *mesh, { x.x * more, x.y * more, x.z * more }, {}, bone, true);
            }
        }
        const Vector v = world.VelocityOf(body);
        if (MulAdd(x.x, v.x, MulAdd(v.z, x.z, v.y * x.y)) < Number(m, state, u"AutoDestructionSpeed"))
            if (FirstInWay(m, engine, person, at, { at.x, at.y, at.z - 1000.0f }, { 5.0f, 5.0f, 5.0f }, kGround))
                TellHarm(m, person, Field<int32_t>(m, person, u"Health"), One(m, person, u"Controller"), at, {}, nullptr);
    }
}
