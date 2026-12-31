// What feet do to the ground (foot_steps.h), with made-up people, floors and no game data.
// The comparison with the original is native/parity/script_test.cpp.

#include "foot_steps.h"
#include "mind_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        enum : uint8_t { kNothing, kLeftFoot, kRightFoot, kBodyFalls, kLands };
        ScriptObject *walker, *skin, *feet, *kits, *note, *node, *floor, *marks, *matter, *known, *grass, *puddle_matter;
        ScriptObject *walk_left, *walk_right, *run_left, *mud_sound, *picture;

        Test()
        {
            state.scene = 1, state.playing = true, Yes(*engine, u"bUseSound") = true;
            state.surfaces = &Make(u"SHGame.SHSemanticMaterial2Manager"), state.foot_steps = feet = &Make(u"SHGame.SHPawnFootStepsManager");
            In(*game, u"WorldState") = &Make(u"SHGame.SHWorldState");
            // Somebody with two feet
            walker = &Person(u"SHGame.SHPawn", { 0, 0, 50 }), skin = &Make(u"SHGame.SHAnimSkelMeshComponent");
            Stand(*walker, { 0, 0, 50 }, 20, 50), In(*walker, u"Mesh") = skin, In(*skin, u"Owner") = walker, Of<Matrix>(*skin, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, 50 });
            ScriptObject &bones = Make(u"Engine.SkeletalMesh"), &left = Make(u"Engine.SkeletalMeshSocket"), &right = Make(u"Engine.SkeletalMeshSocket");
            In(*skin, u"SkeletalMesh") = &bones, state.skeletons[&bones].bones = { Name(u"L"), Name(u"R") }, state.skeletons[&bones].parents = { 0, 0 };
            for (const float y : { -10.0f, 10.0f })
            {
                const Members bone = More(*skin, u"SpaceBases");
                bone.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, bone.Get<Vector>(u"Translation") = { 0, y, -45 }, bone.Get<float>(u"Scale") = 1;
            }
            Of<ScriptName>(left, u"SocketName") = Name(u"LeftFoot"), Of<ScriptName>(left, u"BoneName") = Name(u"L"), Of<ScriptName>(right, u"SocketName") = Name(u"RightFoot"), Of<ScriptName>(right, u"BoneName") = Name(u"R");
            Put(bones, u"Sockets", { &left, &right });
            // What they step on
            matter = Matter(known, 1), grass = nullptr, puddle_matter = nullptr;
            floor = &Wall({ 0, 0, -200 });
            Real(*In(*floor, u"CollisionComponent"), u"CollisionRadius") = 100, AttachComponent(machine, state, *In(*floor, u"CollisionComponent"), floor, ActorToWorld(machine, *floor));
            In(*In(*floor, u"CollisionComponent"), u"PhysMaterialOverride") = matter;
            // What the ground gets
            kits = &Make(u"SHGame.SHPawnFootStepsData"), In(*walker, u"m_FootStepsData") = kits;
            walk_left = Cue(), walk_right = Cue(), run_left = Cue(), mud_sound = Cue();
            const Members usual = Inside(machine, *kits, u"m_Default");
            usual.Get<ScriptObject*>(u"m_SoundWalkL") = walk_left, usual.Get<ScriptObject*>(u"m_SoundWalkR") = walk_right, usual.Get<ScriptObject*>(u"m_SoundRunL") = run_left;
            // Who keeps marks
            marks = &Make(u"SHGame.SHDecalManager"), In(*info, u"MyDecalManager") = marks, In(*marks, u"DecalTemplate") = &Make(u"Engine.DecalComponent"), picture = Picture(4), Byte(Default(u"Engine.DecalComponent"), u"DecalTransform") = 2;
            note = &Make(u"SHGame.SHPawnMovementAnimNotify"), node = &Make(u"Engine.AnimNodeSequence"), In(*node, u"SkelComponent") = skin, Real(*node, u"NodeTotalWeight") = 1;
        }
        ScriptObject* Cue()
        {
            ScriptObject& one = Make(u"Engine.SoundCue");
            Real(one, u"Duration") = 5;
            return &one;
        }
        ScriptObject* Matter(ScriptObject*& about, uint8_t id)
        {
            ScriptObject &one = Make(u"Engine.PhysicalMaterial"), &more = Make(u"SHGame.SHPhysicalMaterialProperty"), &surface = Make(u"SHGame.SHSemanticMaterial2_Standard");
            about = &Make(u"SHGame.SHSemanticMaterial2Def_Standard"), Byte(*about, u"m_ID") = id;
            In(one, u"PhysicalMaterialProperty") = &more, In(more, u"m_SemanticMaterial") = &surface, Put(surface, u"m_Definitions", { about });
            return &one;
        }
        ScriptObject* Picture(float forms) // of a mark, with so many forms
        {
            ScriptObject& one = Make(u"Engine.MaterialInstanceConstant");
            if (forms)
            {
                const Members number = More(one, u"ScalarParameterValues");
                number.Get<ScriptName>(u"ParameterName") = Name(u"VariantsNum"), number.Get<float>(u"ParameterValue") = forms;
            }
            return &one;
        }
        Members Special(uint8_t ground, uint8_t usage) // what one kind of ground gets
        {
            const Members one = More(*kits, u"m_Specific");
            one.Get<uint8_t>(u"m_Usage") = usage;
            ResizeArray(one.ElementOf(u"m_Materials"), one.Get<ScriptArray>(u"m_Materials"), 1);
            *reinterpret_cast<uint8_t*>(one.Get<ScriptArray>(u"m_Materials").data) = ground;
            return one;
        }
        void Tell(uint8_t what) { Byte(*note, u"m_ID") = what, HearNoteOfFeet(machine, state, *note, *node); }
        // Which sounds were made since the last time
        std::vector<ScriptObject*> Heard()
        {
            std::vector<ScriptObject*> all;
            for (int32_t i = 0; i < Count(*feet, u"m_Sounds"); i++)
                all.push_back(In(*At(*feet, u"m_Sounds", i), u"SoundCue"));
            return Put(*feet, u"m_Sounds", {}), all;
        }
        std::vector<ScriptObject*> After(uint8_t what) { return Tell(what), Heard(); }
        using Sounds = std::vector<ScriptObject*>;

        void Steps()
        {
            Expect(After(kLeftFoot) == Sounds{ walk_left } && After(kRightFoot) == Sounds{ walk_right }, "each foot sounds");
            Expect(Count(*feet, u"m_FootStepRecords") == 0 && Count(*marks, u"ActiveDecals") == 0, "nothing stays on them");
            state.playing = false;
            const bool stopped = After(kLeftFoot).empty();
            state.playing = true, Real(*node, u"NodeTotalWeight") = 0.05f;
            const bool weak = After(kLeftFoot).empty();
            Real(*node, u"NodeTotalWeight") = 1, Yes(*walker, u"m_DoNotTick") = true;
            const bool rests = After(kLeftFoot).empty();
            Yes(*walker, u"m_DoNotTick") = false;
            Expect(stopped && weak && rests && After(kNothing).empty() && After(9).empty(), "when nobody walks");
            In(*walker, u"m_FootStepsData") = nullptr;
            const bool bare = After(kLeftFoot).empty();
            In(*note, u"m_FootStepsData") = kits;
            Expect(bare && After(kLeftFoot) == Sounds{ walk_left }, "the note itself may say what the ground gets");
            state.foot_steps = nullptr, Tell(kLeftFoot), state.foot_steps = feet, In(*node, u"SkelComponent") = nullptr;
            Expect(Refused([&] { Tell(kLeftFoot); }, "without a mesh"), "an animation of nothing");
            In(*node, u"SkelComponent") = skin, Way(*In(*floor, u"CollisionComponent"), u"Translation") = {}, Way(*floor, u"Location") = { 0, 0, -900 };
            AttachComponent(machine, state, *In(*floor, u"CollisionComponent"), floor, ActorToWorld(machine, *floor));
            Expect(After(kLeftFoot).empty() && After(kLands).empty() && After(kBodyFalls).empty(), "the ground is too far away");
            Put(*In(*skin, u"SkeletalMesh"), u"Sockets", {});
            Expect(After(kLeftFoot).empty(), "somebody without feet");
        }

        void Running()
        {
            ScriptObject& mesh = *In(*murphy, u"Mesh");
            Stand(*murphy, { 0, 0, 50 }, 20, 50), Yes(*In(*walker, u"CollisionComponent"), u"CollideActors") = false;
            In(mesh, u"SkeletalMesh") = In(*skin, u"SkeletalMesh"), In(mesh, u"Owner") = murphy, Of<Matrix>(mesh, u"LocalToWorld") = Of<Matrix>(*skin, u"LocalToWorld");
            CopyValues(ElementOf(machine, *skin, u"SpaceBases"), mesh, u"SpaceBases");
            In(*node, u"SkelComponent") = &mesh, In(*note, u"m_FootStepsData") = kits, In(*murphy, u"Controller") = player, Way(*murphy, u"Velocity") = { 200, 100, 0 };
            const bool runs = After(kLeftFoot) == Sounds{ run_left } && After(kRightFoot) == Sounds{ run_left };
            Way(*murphy, u"Velocity") = { 200, 0, 900 };
            const bool walks = After(kLeftFoot) == Sounds{ walk_left };
            Way(*murphy, u"Velocity") = { 300, 0, 0 }, Byte(*player, u"bRun") = 1;
            Expect(runs && walks && After(kLeftFoot) == Sounds{ walk_left }, "the player runs");
        }
        void CopyValues(const ObjectVariable&, ScriptObject& to, const char16_t* list)
        {
            for (int32_t i = 0; i < 2; i++)
            {
                const Members bone = More(to, list), from = InList(machine, *skin, list, List(*skin, list), i);
                std::copy_n(from.Data(), from.Type().size, bone.Data());
            }
        }

        void Mud() // which stays on the feet
        {
            const Members mud = Special(7, 1);
            mud.Get<ScriptObject*>(u"m_SoundWalkL") = mud_sound, mud.Get<ScriptObject*>(u"m_DecalL") = picture;
            Byte(*known, u"m_ID") = 7;
            const bool first = After(kLeftFoot) == Sounds{ mud_sound } && Count(*feet, u"m_FootStepRecords") == 1 && Count(*marks, u"ActiveDecals") == 1;
            const Members record = InList(machine, *feet, u"m_FootStepRecords", List(*feet, u"m_FootStepRecords"), 0);
            const auto mark = [&](int32_t i) -> ScriptObject& { return *InList(machine, *marks, u"ActiveDecals", List(*marks, u"ActiveDecals"), i).Get<ScriptObject*>(u"Decal"); };
            const Members forms = InList(machine, *feet, u"m_FootStepMaterials", List(*feet, u"m_FootStepMaterials"), 0);
            const auto form = [&](int32_t i) { return reinterpret_cast<ScriptObject**>(forms.Get<ScriptArray>(u"m_Instances").data)[i]; };
            Expect(first && forms.Get<ScriptArray>(u"m_Instances").count == 8 && In(mark(0), u"DecalMaterial") == form(6) && Real(mark(0), u"Width") == 14 && Real(mark(0), u"Height") == 30, "a fresh mark");
            Expect(std::fabs(Way(mark(0), u"Location").z + 5) < 2 && std::abs(Of<Rotator>(mark(0), u"Orientation").pitch) == 16384, "it lies on the ground");
            Expect(After(kRightFoot) == Sounds{ mud_sound } && In(mark(1), u"DecalMaterial") == form(7), "the right foot has its own form");
            // Out of the mud: less from step to step
            Byte(*known, u"m_ID") = 1;
            const bool leaves = After(kLeftFoot) == Sounds{ walk_left, mud_sound } && record.Get<int32_t>(u"m_Steps") == 1 && In(mark(2), u"DecalMaterial") == form(0);
            record.Get<int32_t>(u"m_Steps") = 6;
            Expect(leaves && After(kLeftFoot).size() == 2 && In(mark(3), u"DecalMaterial") == form(4), "it wears off");
            // Into something else that stays
            const Members snow = Special(8, 2);
            snow.Get<ScriptObject*>(u"m_SoundWalkL") = walk_right, Byte(*known, u"m_ID") = 8;
            const bool only_later = After(kLeftFoot).empty() && record.Get<uint8_t>(u"m_MatID") == 8 && record.Get<int32_t>(u"m_Steps") == 0;
            const bool still = After(kLeftFoot).empty();
            Byte(*known, u"m_ID") = 1;
            Expect(only_later && still && After(kLeftFoot) == Sounds{ walk_left, walk_right }, "something that shows only later");
        }

        void Pictures() // the oldest of eight goes
        {
            const Members mud = Special(1, 0);
            const auto step = [&](ScriptObject* with, float now) { mud.Get<ScriptObject*>(u"m_DecalL") = with, Real(*info, u"TimeSeconds") = now, Tell(kLeftFoot); };
            step(Picture(0), 1);
            const bool none = Count(*marks, u"ActiveDecals") == 0;
            for (int32_t i = 0; i < 7; i++)
                step(Picture(1), float(10 - i));
            const auto has = [&](const ScriptObject* what) {
                const ScriptArray& all = List(*feet, u"m_FootStepMaterials");
                for (int32_t i = 0; i < all.count; i++)
                    if (InList(machine, *feet, u"m_FootStepMaterials", all, i).Get<ScriptObject*>(u"m_Template") == what)
                        return true;
                return false;
            };
            ScriptObject *const ninth = Picture(2), *const tenth = Picture(2);
            const int32_t before = Count(*feet, u"m_FootStepMaterials");
            step(ninth, 20), step(tenth, 21);
            Expect(none && before == 8 && Count(*feet, u"m_FootStepMaterials") == 8 && has(ninth) && has(tenth) && Count(*marks, u"ActiveDecals") == 9, "eight pictures are kept");
            In(*info, u"MyDecalManager") = nullptr;
            Expect(Refused([&] { step(tenth, 22); }, "without anybody who keeps it"), "a mark needs somebody who keeps it");
        }

        void Water()
        {
            ScriptObject *wet_known = nullptr, *const wet = Matter(wet_known, 5), &decal = Make(u"Engine.DecalComponent"), &paint = Make(u"Engine.Material");
            const Members in_water = Special(5, 0);
            in_water.Get<ScriptObject*>(u"m_SoundWalkL") = mud_sound;
            const Members puddle = More(*feet, u"m_Splashes");
            puddle.Get<ScriptObject*>(u"m_Decal") = &decal, puddle.Get<Vector>(u"m_Dim") = { 30, 5, 30 }, puddle.Get<Matrix>(u"m_Matrix") = Matrix::FromRotationAndOrigin({}, { 0, -10, 0 });
            const bool dry = After(kLeftFoot) == Sounds{ walk_left };
            In(decal, u"DecalMaterial") = &paint, In(paint, u"PhysMaterial") = wet;
            Expect(dry && After(kLeftFoot) == Sounds{ mud_sound } && After(kRightFoot) == Sounds{ walk_right }, "one foot is in a puddle");
            Put(*feet, u"m_Splashes", {});
            const Members drips = Inside(machine, *kits, u"m_Wet");
            drips.Get<ScriptObject*>(u"m_SoundWalkL") = run_left;
            BeginWetSteps(machine, *feet, *walker, *kits);
            const Members record = InList(machine, *feet, u"m_FootStepRecords", List(*feet, u"m_FootStepRecords"), 0);
            Expect(record.Get<uint8_t>(u"m_MatID") == 255 && record.Get<int32_t>(u"m_Flags") == 1 && After(kLeftFoot) == Sounds{ walk_left, run_left }, "wet feet");
        }

        void Falling()
        {
            ScriptObject *const thud = Cue(), *const lands = Cue(), *const soft = Cue();
            Expect(After(kLands).empty() && After(kBodyFalls).empty(), "without a sound");
            Inside(machine, *kits, u"m_LandDefault").Get<ScriptObject*>(u"m_Sound") = lands, Inside(machine, *known, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = thud;
            const bool usual = After(kLands) == Sounds{ lands } && After(kBodyFalls) == Sounds{ thud };
            const Members on_this = More(*kits, u"m_LandSpecific"), body = More(*known, u"m_MeleeSpec");
            on_this.Get<uint8_t>(u"m_ID") = 1, on_this.Get<ScriptObject*>(u"m_Sound") = soft, body.Get<uint8_t>(u"m_ID") = 3, body.Get<ScriptObject*>(u"m_Sound") = lands;
            Expect(usual && After(kLands) == Sounds{ soft } && After(kBodyFalls) == Sounds{ lands }, "landing and falling over");
            In(*walker, u"m_FootStepsData") = nullptr;
            Expect(After(kLands).empty() && After(kBodyFalls) == Sounds{ lands }, "a body falls anyhow");
        }

        void Places() // what sounds is used again, and only near enough
        {
            ScriptObject& used = Make(u"Engine.AudioComponent");
            Put(*feet, u"m_SoundsPool", { &used }), Tell(kLeftFoot);
            const bool again = Count(*feet, u"m_SoundsPool") == 0 && At(*feet, u"m_Sounds") == &used && std::fabs(Way(used, u"Location").z) < 2 && Real(used, u"AdjustVolumeTargetVolume") == 1;
            Real(*walk_left, u"Duration") = 0.5f, In(*In(*floor, u"CollisionComponent"), u"PhysMaterialOverride") = nullptr;
            Expect(again, "a sound that is over is used again");
            ScriptObject& pool = Make(u"SHGame.SHEmitterPool");
            In(*info, u"MyEmitterPool") = &pool, Inside(machine, *kits, u"m_Default").Get<ScriptObject*>(u"m_ParticleL") = &Make(u"Engine.ParticleSystem");
            Of<int32_t>(pool, u"MaxActiveEffects") = 3, In(pool, u"PSCTemplate") = &Make(u"Engine.ParticleSystemComponent"), Real(*walk_left, u"Duration") = 5;
            Tell(kLeftFoot);
            Expect(Count(pool, u"ActiveComponents") == 1, "dust");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Steps, &Test::Running, &Test::Mud, &Test::Pictures, &Test::Water, &Test::Falling, &Test::Places })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
