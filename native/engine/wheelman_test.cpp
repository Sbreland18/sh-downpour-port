// The big Wheelman (wheelman.cpp) and the deadly lightning that he calls down (lethal_lightning.cpp), with made-up people and no game data.
// The comparison with the original is native/parity/wheelman_parity.inl.

#include "components.h"
#include "lightning.h"
#include "mind_world.h"
#include "scalar_math.h"
#include "wheelman.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    enum Attack : uint8_t // m_AttackState
    {
        kNone,
        kThrowing,
        kCallingLightning,
        kBashing,
    };

    float Apart(const Vector& a, const Vector& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

    struct Test : MindWorld
    {
        ScriptObject *boss, *shape, *lists, *tree;

        Test()
        {
            boss = &Person(u"SHGame.SHPawnBoss_WheelmanBigBase"), shape = &Make(u"SHGame.SHAnimSkelMeshComponent"), lists = state.entities = &Make(u"SHGame.ActorLists"), tree = &Make(u"Engine.AnimTree");
            In(*boss, u"Mesh") = shape, In(*shape, u"Owner") = boss, In(*shape, u"Animations") = tree, In(*boss, u"WorldInfo") = info, In(*boss, u"SocketDataInstances") = &Make(u"SHGame.SocketDataInstanceComponent");
            Matrix& at = Of<Matrix>(*shape, u"LocalToWorld");
            at = {};
            at.m[0][0] = at.m[1][1] = at.m[2][2] = 2, at.m[3][3] = 1; // its size does not count
            Stand(*murphy, { 1000, 0, 0 }, 20, 60), Stand(*boss, {}, 50, 300);
            In(*info, u"PhysicsVolume") = &Make(u"Engine.PhysicsVolume"), In(*boss, u"m_HitEffect") = &Make(u"SHGame.SHPawnHitEffectBase");
            Yes(*info, u"bBegunPlay") = true, In(*murphy, u"CylinderComponent") = In(*murphy, u"CollisionComponent");
            Put(*shape, u"AnimTickArray", {});
        }

        ScriptObject& Action(const char16_t* kind, ScriptObject* target)
        {
            ScriptObject& one = Make(kind);
            if (target)
                In(one, u"m_Target") = target;
            return one;
        }
        void Value(ScriptObject& o, const char16_t* name, float value) { Inside(machine, o, name).Get<float>(u"m_Value") = value; }
        std::vector<Members> Harm() // all that was ever done to somebody
        {
            std::vector<Members> all;
            for (const ScriptObject& one : world.Made())
                if (one.type && one.type->id == program.Find(u"SHGameAI.SHAIDamageInfo"))
                    all.push_back(Inside(machine, const_cast<ScriptObject&>(one), u"m_PawnDamageInfo"));
            return all;
        }
        int32_t Status(ScriptObject& action) { return Whole(action, u"m_Status"); }
        uint8_t& State() { return Byte(*boss, u"m_AttackState"); }
        std::u16string Move() // the name of the animation that he began last
        {
            const int32_t count = Count(*boss, u"m_NewActions");
            ScriptObject* const last = At(*boss, u"m_NewActions", count - 1);
            return last && IsA(last, u"SHGame.PawnActionAttackName") ? std::u16string(world.Names().Text(Of<ScriptName>(*last, u"m_AttackName"))) : u"";
        }
        void Tick(float seconds = 0.1f)
        {
            Real(*info, u"TimeSeconds") += seconds;
            TickWheelman(machine, state, *boss, seconds);
        }

        // A thing that lies there
        ScriptObject& Thing(const char16_t* id, const Vector& at)
        {
            ScriptObject &thing = Make(u"SHGame.SHPickup"), &item = Make(u"SHGame.SHInventory_Weapon"), &definition = Make(u"SHGame.SHInventoryDef");
            In(thing, u"m_Item") = &item, In(item, u"m_Definition") = &definition, Inside(machine, definition, u"m_Data").Get<std::u16string>(u"m_ID") = id;
            In(item, u"m_Mesh") = &Make(u"SHGame.SHAnimSkelMeshComponent");
            In(thing, u"WorldInfo") = info, Stand(thing, at, 5, 5);
            Steps::Append(machine, *lists, u"m_Pickups", &thing);
            return thing;
        }
        Members Flying(int32_t i) { return InList(machine, *boss, u"m_ActiveObjects", List(*boss, u"m_ActiveObjects"), i); }

        // An animation begins an effect at one of his sockets
        void Begins(const char16_t* effect, bool started = true)
        {
            ScriptObject &holder = *In(*boss, u"SocketDataInstances"), &data = Make(u"SHGame.SocketData_ParticleSoundEffect");
            Of<ScriptName>(data, u"DataName") = Name(effect);
            auto& all = state.socket_effects[&holder];
            all.emplace_back().what = &data, all.back().mesh = shape;
            TellWheelman(machine, state, *boss, holder, all.size() - 1, started);
        }

        void Throws()
        {
            ScriptObject &brick = Thing(u"Brick", { 300, 0, 0 }), &chair = Thing(u"Chair", { 0, 300, 0 }), &key = Thing(u"Key", { 0, 0, 300 });
            Tick();
            Expect(Count(*boss, u"m_UsableObjects") == 3, "he knows what lies around him");

            ScriptObject& nobody = Action(u"SHGame.WheelmanActionAttackTelekinetic", nullptr);
            Expect(WheelmanDoes(machine, state, *boss, nobody) && Status(nobody) == 4 && State() == kNone, "without an enemy he throws nothing");
            ScriptObject& attack = Action(u"SHGame.WheelmanActionAttackTelekinetic", murphy);
            Value(attack, u"m_RotationSpeedCentre", 0.5f), Value(attack, u"m_DistanceFromCentre", 400), Value(attack, u"m_ThrowingSpeed", 700), Value(attack, u"m_RotationSpeedAxis", 1);
            Way(attack, u"m_CentreOffset") = { 0, 0, 200 }, Real(attack, u"m_ItemCollectionSpeed") = 100'000;
            const Members number = Inside(machine, attack, u"m_NumberOfItems");
            number.Get<int32_t>(u"m_MinValue") = number.Get<int32_t>(u"m_MaxValue") = 2;
            ResizeArray(ElementOf(machine, attack, u"m_ItemIDs"), List(attack, u"m_ItemIDs"), 2);
            reinterpret_cast<std::u16string*>(List(attack, u"m_ItemIDs").data)[0] = u"chair", reinterpret_cast<std::u16string*>(List(attack, u"m_ItemIDs").data)[1] = u"BRICK";
            Real(*boss, u"m_TelekeneticTimeout") = 0.25f;
            Expect(WheelmanDoes(machine, state, *boss, attack) && Status(attack) == 2 && State() == kThrowing && Move() == u"TeleCharge" && Real(*boss, u"m_RotationRadius") == 400, "he lifts his hands");
            Tick();
            Expect(Count(*boss, u"m_ActiveObjects") == 0, "nothing flies before the effect begins");
            Begins(u"TAParticles", false), Begins(u"SomethingElse");
            Expect(!Yes(*boss, u"m_AttackTrigger"), "or with another one");
            Begins(u"TAParticles"), Inside(machine, *boss, u"m_TAEffect").Get<int32_t>(u"Dummy") = 0;
            Expect(Count(*boss, u"m_ActiveObjects") == 2 && Flying(0).Get<ScriptObject*>(u"Object") != &key && Flying(1).Get<ScriptObject*>(u"Object") != &key && std::abs(Apart(Flying(0).Get<Vector>(u"RotationAxis"), {}) - 1) < 1e-3f, "he chooses things that fit");
            Tick(1);
            ScriptObject& first = *Flying(0).Get<ScriptObject*>(u"Object");
            const Vector at = Way(first, u"Location");
            Expect(Whole(*boss, u"m_NumActiveObjects") == 1 && !Flying(1).Get<bool>(u"Activated") && std::abs(std::hypot(at.x, at.y) - 400) < 0.1f && std::abs(at.z - 200) < 281, "one after the other goes around him");
            Tick();
            Expect(Whole(*boss, u"m_NumActiveObjects") == 2 && !Flying(0).Get<bool>(u"Thrown"), "until there are enough");
            Tick(0.2f), Tick(0.2f);
            const Vector v = Flying(0).Get<Vector>(u"Velocity");
            Expect(Flying(0).Get<bool>(u"Thrown") && Flying(1).Get<bool>(u"Thrown") && Move() == u"TeleDischarge" && std::abs(Apart(v, {}) - 700) < 0.1f && v.x > 0, "then he throws them all");
            const float before = Apart(Way(first, u"Location"), { 1000, 0, 0 });
            Tick();
            Expect(std::abs(before - Apart(Way(first, u"Location"), { 1000, 0, 0 }) - 70) < 15 && State() == kThrowing, "at the player");
            Tick(0.3f);
            Expect(Status(attack) == 3 && State() == kNone, "and that is done after a while");
            static_cast<void>(brick), static_cast<void>(chair);
        }

        void Calls()
        {
            In(*game, u"SHSpecialEffects") = &Make(u"SHGame.SHSpecialEffectsManager");
            ScriptObject& effects = *In(*game, u"SHSpecialEffects");
            ScriptObject& attack = Action(u"SHGame.WheelmanActionAttackElectrical", murphy);
            Value(attack, u"m_TotalAttackTime", 1), Real(attack, u"m_AttackBoltsPerSecond") = 2, Whole(attack, u"m_Angle") = 60, Real(attack, u"m_Distance") = 300, Real(attack, u"m_PositionFeather") = 50, Real(attack, u"m_HeightFeather") = 100;
            Real(attack, u"m_DamageRadius") = 150, Real(attack, u"m_MaximumDamage") = 30, Real(attack, u"m_MinimumDamage") = 10, Real(attack, u"m_NoisePlaybackSpeed") = 5;
            const Members layer = More(attack, u"m_NoiseLayers");
            layer.Get<int32_t>(u"mMinTime") = 3, layer.Get<int32_t>(u"mMaxTime") = 9, layer.Get<float>(u"mAplitude") = 0.1f;
            Expect(WheelmanDoes(machine, state, *boss, attack) && State() == kCallingLightning && Move() == u"ElectricCharge" && Yes(*At(*boss, u"m_NewActions", Count(*boss, u"m_NewActions") - 1), u"m_ShouldIgnoreDamageAction"), "he calls lightning");
            Begins(u"LightningEff");
            ScriptObject& types = Make(u"SHGame.SHFxLethalLightning");
            In(effects, u"LethalLightning") = &types, Whole(effects, u"EnabledEffectsMask") = 4;
            More(types, u"AvailableLightningTypes").Get<float>(u"Time_DurationVisible") = 1;
            Put(types, u"AvailableSoundCues", { &Make(u"Engine.SoundCue") });
            In(*player, u"PlayerCamera") = &Make(u"SHGame.SHPlayerCamera");
            Tick();
            Expect(Yes(*boss, u"m_AttackTrigger") && Count(types, u"ActiveLightnings") == 1, "a bolt comes down");
            const Members bolt = InList(machine, types, u"ActiveLightnings", List(types, u"ActiveLightnings"), 0);
            Expect(Apart(bolt.Get<Vector>(u"Position"), { 1000, 0, -60 }) < 301 && bolt.Get<float>(u"MaximumDamage") == 30 && bolt.Get<float>(u"DamageRadius") == 150, "somewhere near the player");
            Expect(std::abs(Of<Rotator>(*boss, u"Rotation").yaw) <= 2000, "he turns to them, but not quite");
            Tick(0.2f);
            Expect(Count(types, u"ActiveLightnings") == 1, "not always");
            Tick(0.8f);
            Expect(State() == kNone && Status(attack) == 3 && Move() == u"ElectricDischarge" && Count(types, u"ActiveLightnings") == 2, "until his time is over");
        }

        ScriptObject& Blend(const char16_t* name)
        {
            ScriptObject& one = Make(u"Engine.AnimNodeBlend");
            Of<ScriptName>(one, u"NodeName") = Name(name), In(one, u"SkelComponent") = shape;
            More(*tree, u"Children").Get<ScriptObject*>(u"Anim") = &one, More(one, u"Children"), More(one, u"Children");
            return one;
        }
        ScriptObject& Plays(const char16_t* name)
        {
            ScriptObject& one = Make(u"OurGameAnim.AnimNodeCustomSequence");
            Of<ScriptName>(one, u"NodeName") = Name(name), In(one, u"SkelComponent") = shape, Yes(one, u"bPlaying") = true;
            More(*tree, u"Children").Get<ScriptObject*>(u"Anim") = &one;
            return one;
        }

        void Strikes()
        {
            ScriptObject &reach = Blend(u"BashAttackBlend"), &once = Plays(u"Bash1"), &twice = Plays(u"Bash2"), &flinch = Blend(u"BlindedReactionBlend");
            Real(*boss, u"m_BashAttackMin") = 600, Real(*boss, u"m_BashAttackMax") = 1400;
            ScriptObject& attack = Action(u"SHGame.WheelmanActionAttackBash", murphy);
            Real(attack, u"m_Damage") = 40, Real(attack, u"m_KnockDownRadius") = 500, Real(attack, u"m_SmallDamageRadius") = 1200;
            Expect(WheelmanDoes(machine, state, *boss, attack) && State() == kBashing && Move() == u"Bash" && In(*boss, u"m_BashAttackBlendNode") == &reach, "he strikes with his hand");
            Tick();
            Expect(std::abs(Real(reach, u"Child2WeightTarget") - 0.5f) < 1e-3f, "as far as the player is");
            Begins(u"Attack");
            Expect(State() == kNone && Status(attack) == 3 && Harm().size() == 1 && Harm()[0].Get<int32_t>(u"m_Damage") == 1, "where it lands it hurts");
            Way(*murphy, u"Location") = { 400, 0, 0 };
            ScriptObject& again = Action(u"SHGame.WheelmanActionAttackBash", murphy);
            Real(again, u"m_Damage") = 40, Real(again, u"m_KnockDownRadius") = 500, Real(again, u"m_SmallDamageRadius") = 1200;
            WheelmanDoes(machine, state, *boss, again), Begins(u"Attack");
            Expect(Harm().size() == 2 && Harm()[1].Get<int32_t>(u"m_Damage") == 40 && Harm()[1].Get<int32_t>(u"m_Reaction") == 3, "close to it, one falls down");

            // What others do to him
            ScriptObject& last = Action(u"SHGame.WheelmanActionAttackBash", murphy);
            WheelmanDoes(machine, state, *boss, last);
            ScriptObject& light = Action(u"SHGame.PawnActionBlindedStart", nullptr);
            Expect(!WheelmanDoes(machine, state, *boss, light) && State() == kBashing && Real(flinch, u"Child2Weight") == 1, "light in his eyes does not stop him");
            Yes(*boss, u"m_CanBreakAttack") = true;
            ScriptObject& hit = Action(u"SHGame.PawnActionDamage", nullptr);
            Expect(WheelmanDoes(machine, state, *boss, hit) && State() == kNone && Status(last) == 4 && Move() == u"BashInterrupt" && !Yes(once, u"bPlaying") && !Yes(twice, u"bPlaying") && Real(flinch, u"Child2Weight") == 0, "a hit does, when it can");
            Expect(!WheelmanDoes(machine, state, *boss, Action(u"SHGame.PawnActionTurn", nullptr)), "he does nothing else");
        }

        void Deadly() // deadly lightning, from its sparks to its end
        {
            ScriptObject &own = Make(u"SHGame.SHFxLethalLightning"), &mesh = Make(u"Engine.SkeletalMeshComponent"), &seen = Make(u"Engine.SkeletalMesh"), &shakes = *(In(own, u"StrikeWaveTemplate") = &Make(u"Engine.ForceFeedbackWaveform")), &pad = Make(u"Engine.ForceFeedbackManager");
            In(Default(u"Engine.SkeletalMeshActorSpawnable"), u"SkeletalMeshComponent") = &mesh, Byte(Default(u"Engine.SkeletalMeshActorSpawnable"), u"Role") = 3, Real(Default(u"Engine.SkeletalMeshActorSpawnable"), u"DrawScale") = 1, Yes(Default(u"Engine.SkeletalMeshActorSpawnable"), u"bMovable") = true;
            state.skeletons[&seen];
            In(*player, u"ForceFeedbackManager") = &pad, Whole(pad, u"CurrentSample") = 7;
            Real(shakes, u"WaveformFalloffStartDistance") = 100, Real(shakes, u"MaxWaveformDistance") = 1000, In(own, u"RumbleWaveTemplate") = &Make(u"Engine.ForceFeedbackWaveform");
            Real(own, u"LightningPrePhaseDuration") = 1;
            const Members type = More(own, u"AvailableLightningTypes");
            type.Get<float>(u"Time_DurationVisible") = 2, type.Get<ScriptObject*>(u"SkelMesh") = &seen;
            Put(own, u"AvailableSoundCues", { nullptr });
            const auto one = [&](int32_t i = 0) { return InList(machine, own, u"ActiveLightnings", List(own, u"ActiveLightnings"), i); };
            const auto later = [&](float seconds) { Real(*info, u"TimeSeconds") += seconds, TickLethalLightning(machine, state, own); };

            StrikeDeadly(machine, state, own, { 900, 0, 0 }, 200, 50, 10), StrikeDeadly(machine, state, own, { 5000, 0, 0 }, 200, 50, 10), later(0.1f);
            ScriptObject* const bolt = one().Get<ScriptObject*>(u"SpawnedLightning");
            Expect(Count(own, u"ActiveLightnings") == 2 && bolt && Apart(Way(*bolt, u"Location"), { 900, 0, 0 }) < 0.01f && one().Get<uint8_t>(u"State") == 1, "it has a place before it strikes");
            later(0.5f);
            Expect(one().Get<uint8_t>(u"State") == 1 && Harm().empty(), "it warns for a while");
            later(0.5f);
            Expect(one().Get<uint8_t>(u"State") == 2 && In(*In(*bolt, u"SkeletalMeshComponent"), u"SkeletalMesh") == &seen, "then the bolt is seen");
            later(0.1f);
            Expect(Harm().size() == 1 && Harm()[0].Get<int32_t>(u"m_Damage") == 30 && one().Get<bool>(u"DamageDelt") && !one(1).Get<bool>(u"DamageDelt"), "whoever is near is hurt, the less the farther away");
            Expect(In(pad, u"FFWaveform") == one().Get<ScriptObject*>(u"RumbleWave") && In(pad, u"WaveformInstigator") == bolt && Whole(pad, u"CurrentSample") == 0, "the controller shakes");
            later(0.1f);
            Expect(Harm().size() == 1, "only once");
            later(2);
            Expect(Count(own, u"ActiveLightnings") == 0 && Yes(*bolt, u"bDeleteMe"), "and it goes");
            later(0.1f);
            Expect(!In(pad, u"FFWaveform") && !In(pad, u"WaveformInstigator"), "nothing shakes any more");

            // Somewhere around the player, now and then
            Yes(own, u"bGenerateRandomLightning") = true, Real(own, u"RangeAroundPlayer") = 500, Real(own, u"Time_AverageLightningDelay") = 4, Real(own, u"Time_LastLightningGenerated") = Real(*info, u"TimeSeconds");
            Real(own, u"MaximumPlayerDamageDistance") = 70, Real(own, u"MaximumPlayerDamage") = 9;
            later(1);
            const int32_t before = Count(own, u"ActiveLightnings");
            later(6);
            Expect(before == 0 && Count(own, u"ActiveLightnings") == 1 && std::abs(one().Get<Vector>(u"Position").x - 1000) <= 500 && std::abs(one().Get<Vector>(u"Position").y) <= 500 && one().Get<float>(u"DamageRadius") == 70, "it strikes by itself");
        }

        void Fails()
        {
            ScriptObject& attack = Action(u"SHGame.WheelmanActionAttackTelekinetic", murphy);
            WheelmanDoes(machine, state, *boss, attack);
            Whole(*In(*boss, u"m_SubAttackAction"), u"m_Status") = 4, Tick();
            Expect(Status(attack) == 4 && State() == kNone, "without its animation an attack comes to nothing");
        }
    };
}

int main()
{
    int failures = 0;
    more_tasks = { { "Actor", "CollisionChanged", "", false, false }, { "Actor", "PreBeginPlay", "", false, false }, { "Actor", "PostBeginPlay", "", false, false }, { "Actor", "SetInitialState", "", false, false }, { "Actor", "Destroyed", "", false, false }, { "Object", "EndState", "name: NextStateName", false, false } };
    for (void (Test::*const what)() : { &Test::Throws, &Test::Calls, &Test::Strikes, &Test::Deadly, &Test::Fails })
    {
        Test test;
        try
        {
            (test.*what)();
        }
        catch (const std::exception& e)
        {
            test.Expect(false, e.what());
        }
        failures += test.failures;
    }
    return failures != 0;
}
