// The figure of a film that takes the player's place (player_figure.h), with made-up people and no game data.
// The comparison with the original is native/parity/script_test.cpp.

#include "mind_world.h"
#include "level_streaming.h"
#include "player_figure.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        ScriptObject *figure, *body, *own, *unseen, *skin, *hat, *his_tree, *its_tree, *his_set, *its_set, *light, *lit, *face;

        Test()
        {
            RegisterFigures(machine, state);
            state.scene = 1, state.playing = true, In(*info, u"ControllerList") = &Make(u"SHGame.SHAIController"), In(*In(*info, u"ControllerList"), u"NextController") = player, In(*player, u"Pawn") = murphy, In(*murphy, u"Controller") = nullptr;
            skin = &Make(u"Engine.SkeletalMesh"), hat = &Make(u"Engine.CylinderComponent"), light = &Make(u"Engine.DynamicLightEnvironmentComponent"), lit = &Make(u"Engine.DynamicLightEnvironmentComponent");
            Skeleton& bones = state.skeletons[skin];
            bones.bones = { Name(u"Root"), Name(u"Head") }, bones.parents = { 0, 0 }, bones.rest = { {}, {} }, bones.details = { { { 0, 1 } } };
            In(*skin, u"FaceFXAsset") = face = &Make(u"Engine.FaceFXAsset");
            his_set = &Make(u"Engine.AnimSet"), its_set = &Make(u"Engine.AnimSet"), his_tree = &Make(u"OurGameAnim.CustomAnimTree"), its_tree = &Make(u"OurGameAnim.AnimNodeCustomSequence");

            body = In(*murphy, u"Mesh");
            Stand(*murphy, { 100, 0, 80 }, 20, 80), Byte(*murphy, u"Physics") = 1, In(*murphy, u"CylinderComponent") = In(*murphy, u"CollisionComponent"), In(*murphy, u"LightEnvironment") = light, Yes(*light, u"bEnabled") = true;
            Put(*body, u"AnimSets", { his_set }), Dress(*body, *murphy, his_tree), Way(*body, u"Translation") = { 0, 0, -80 };
            const Members hangs = More(*body, u"Attachments");
            hangs.Get<ScriptObject*>(u"Component") = hat, hangs.Get<ScriptName>(u"BoneName") = Name(u"Head"), Way(*hat, u"Scale3D") = { 1, 1, 1 }, Real(*hat, u"Scale") = 1, hangs.Get<Vector>(u"RelativeScale") = { 1, 1, 1 };
            Inside(machine, *hat, u"LightingChannels").Get<bool>(u"Crowd") = true;

            figure = &Make(u"SHGame.PlayerSkeletalMeshActor"), own = &Make(u"SHGame.SHAnimSkelMeshComponent"), unseen = &Make(u"SHGame.SHAnimSkelMeshComponent");
            Real(*figure, u"DrawScale") = 1, Way(*figure, u"DrawScale3D") = { 1, 1, 1 }, Way(*figure, u"Location") = { 0, 500, 0 }, Yes(*figure, u"bMovable") = true, In(*figure, u"WorldInfo") = info;
            In(*figure, u"SkeletalMeshComponent") = In(*figure, u"CollisionComponent") = own, In(*figure, u"ReplacementSkelComponent") = unseen, In(*figure, u"LightEnvironment") = lit, Yes(*lit, u"bOverrideOwnerLightingChannels") = true;
            Put(*own, u"AnimSets", { its_set }), Dress(*own, *figure, its_tree), Inside(machine, *own, u"LightingChannels").Get<bool>(u"Cinematic_1") = true;
            Way(*unseen, u"Scale3D") = { 1, 1, 1 }, Real(*unseen, u"Scale") = 1;
        }
        void Dress(ScriptObject& mesh, ScriptObject& who, ScriptObject* tree)
        {
            Way(mesh, u"Scale3D") = { 1, 1, 1 }, Real(mesh, u"Scale") = 1, In(mesh, u"SkeletalMesh") = skin, In(mesh, u"Animations") = tree;
            Put(who, u"Components", { &mesh }), AttachComponent(machine, state, mesh, &who, ActorToWorld(machine, who));
        }
        bool Lights(ScriptObject& c, const char16_t* channel) { return Inside(machine, c, u"LightingChannels").Get<bool>(channel); }
        ScriptObject* Do(const char16_t* name, ScriptObject* a = nullptr, ScriptObject* b = nullptr, float number = 0) // one of the engine's functions, as a script asks for it
        {
            const ScriptFunction& f = *machine.FindFunction(*figure, Name(name));
            struct alignas(8) Values
            {
                std::byte of[32];
            } block{}, result{};
            const auto put = [&](size_t i, const auto& v) {
                if (i < f.parameters.size() && !(f.parameters[i]->element_size != sizeof(v)))
                    std::memcpy(block.of + f.parameters[i]->offset, &v, sizeof(v));
            };
            put(0, a), put(1, b), put(2, number), machine.Call(*figure, f, block.of, result.of);
            return *reinterpret_cast<ScriptObject**>(result.of);
        }
        ScriptObject* Face() { return Do(u"InternalGetActorFaceFXAsset"); }
        void Begin() { Do(u"InternalInterpolationStarted"); }
        void End() { Do(u"InternalInterpolationFinished"); }
        bool Told(const char16_t* kind) // what somebody asked the player for last
        {
            const int32_t n = Count(*murphy, u"m_NewActions");
            return n > 0 && IsA(At(*murphy, u"m_NewActions", n - 1), kind);
        }

        void Changes()
        {
            Yes(*figure, u"bCopyLocationToPlayer") = Yes(*figure, u"bUseDynamicLightEnvironmentSwitch") = Yes(*figure, u"bTeleportPlayerOnFinish") = Yes(*figure, u"bBlendToPlayerAnimation") = true;
            Real(*figure, u"BlendTimeToPlayerAnimation") = 0.5f;
            Begin();
            Expect(In(*figure, u"SkeletalMeshComponent") == body && In(*body, u"Owner") == figure && In(*murphy, u"Mesh") == unseen && In(*unseen, u"Owner") == murphy, "the player's body hangs on the figure");
            Expect(Told(u"SHGame.PawnActionExternalControlStart") && Byte(*murphy, u"Physics") == 0 && Byte(*figure, u"PlayerPhysics") == 1, "the film moves them");
            Expect(In(*body, u"Animations") == its_tree && At(*body, u"AnimSets") == its_set && In(*figure, u"OrigAnimTree") == his_tree && At(*figure, u"OrigAnimSets") == his_set, "with its animations");
            Expect(Lights(*body, u"Cinematic_1") && Lights(*hat, u"Cinematic_1") && !Lights(*hat, u"Crowd") && Count(*figure, u"OrigLightingChannels") == 2, "the film's lights fall on them");
            Expect(In(*light, u"Owner") == figure && !Yes(*light, u"bEnabled") && !Yes(*lit, u"bOverrideOwnerLightingChannels"), "and its surroundings");
            Expect(Way(*body, u"Translation") == Vector{} && Way(*own, u"Translation") == Vector{ 0, 0, -80 } && Yes(*unseen, u"HiddenGame") && In(*figure, u"CollisionComponent") == body, "where each stands");
            const int32_t asked = Count(*murphy, u"m_NewActions");
            Begin();
            Expect(Count(*murphy, u"m_NewActions") == asked && In(*hat, u"Owner") == figure, "it begins once");
            Expect(Face() == face, "their face");

            End();
            Expect(In(*murphy, u"Mesh") == body && In(*body, u"Owner") == murphy && In(*figure, u"SkeletalMeshComponent") == own && In(*own, u"Owner") == figure && !Yes(*figure, u"bActive"), "each has their own body again");
            Expect(In(*body, u"Animations") == his_tree && At(*body, u"AnimSets") == his_set && In(*own, u"Animations") == its_tree && Count(*figure, u"OrigAnimSets") == 0, "and their own animations");
            Expect(!Lights(*body, u"Cinematic_1") && Lights(*hat, u"Crowd") && In(*light, u"Owner") == murphy && Yes(*light, u"bEnabled"), "and light");
            Expect(std::fabs(Way(*murphy, u"Location").y - 500) < 1 && Byte(*murphy, u"Physics") == 1 && Told(u"SHGame.PawnActionExternalControlStop"), "they stay where the film ended");
            Expect(Way(*body, u"Translation") == Vector{ 0, 0, -80 } && Real(*his_tree, u"GlobalBlendTime") == 0.5f && Count(*his_tree, u"GlobalBlendAtoms") == Count(*body, u"LocalAtoms"), "their body goes over into its own animations");
            const int32_t after = Count(*murphy, u"m_NewActions");
            End();
            Expect(Count(*murphy, u"m_NewActions") == after && Face() == face, "it ends once");
        }

        void Plain() // with as little as there can be
        {
            In(*own, u"Animations") = nullptr, Yes(*figure, u"bUserEvironmentSettings") = true, In(*murphy, u"CollisionComponent") = body;
            Begin();
            Expect(IsA(In(*body, u"Animations"), u"OurGameAnim.AnimNodeCustomSequence") && In(*murphy, u"CollisionComponent") == In(*murphy, u"CylinderComponent") && Yes(*light, u"bEnabled") && Byte(*murphy, u"Physics") == 1, "one without animations gets some");
            EndFigure(machine, state, *figure, true);
            Expect(In(*murphy, u"Mesh") == body && !In(*own, u"Owner") && std::fabs(Way(*murphy, u"Location").x - 100) < 1, "a figure that goes away gives the body back");
            Byte(*murphy, u"Physics") = 10, Begin();
            Expect(Yes(*figure, u"bActive") && In(*murphy, u"Mesh") == body, "not while the player falls over");
            End();
            Expect(!Yes(*figure, u"bActive") && In(*murphy, u"Mesh") == body && In(*figure, u"SkeletalMeshComponent") == own, "and nothing is given back then");
            Byte(*murphy, u"Physics") = 1, Begin();
            ScriptObject& other = Person(u"SHGame.SHPlayerPawn");
            In(other, u"WorldInfo") = info, In(other, u"Mesh") = unseen, In(*player, u"Pawn") = &other, In(*figure, u"SkeletalMeshComponent") = nullptr; // whom the body belonged to is gone
            End();
            Expect(!Yes(*figure, u"bActive") && In(other, u"Mesh") == unseen && In(*figure, u"SkeletalMeshComponent") == own && In(*own, u"Owner") == figure, "nor when the player has another body by then");
        }

        void Leaving() // the level with the film goes before the film has ended
        {
            Yes(*figure, u"bUseDynamicLightEnvironmentSwitch") = true, Begin();
            ScriptObject &part = Make(u"Engine.LevelStreamingKismet"), &level = Make(u"Engine.Object");
            In(part, u"LoadedLevel") = &level, state.levels_to_unload = { &part };
            state.hidden_levels.emplace_back().object = &level, state.hidden_levels.back().actors = { figure };
            GiveBackLevels(machine, state);
            Expect(figure->pending_kill && !own->pending_kill && !body->pending_kill && !light->pending_kill && In(*murphy, u"Mesh") == body && In(*light, u"Owner") == murphy, "the player's body and light do not go with it");
        }

        void Nobody()
        {
            In(*player, u"Pawn") = nullptr, Begin(), End();
            const bool nothing = !Yes(*figure, u"bActive") && !Face();
            In(*info, u"ControllerList") = nullptr, Begin();
            Expect(nothing && !Yes(*figure, u"bActive"), "without a player");

            // The world ends while a film plays
            In(*info, u"ControllerList") = player, In(*player, u"Pawn") = murphy, Begin();
            const bool began = Yes(*figure, u"bActive");
            state.levels.clear(), EndFigure(machine, state, *figure, true);
            Expect(began && !Yes(*figure, u"bActive") && In(*murphy, u"Mesh") != body, "after the end of the world there is nobody to give the body back to");
        }

        void Going() // from one animation to the next
        {
            ScriptObject &before = Make(u"Engine.AnimSequence"), &now = Make(u"Engine.AnimSequence");
            Of<ScriptName>(before, u"SequenceName") = Name(u"One"), Of<ScriptName>(now, u"SequenceName") = Name(u"Two"), Real(before, u"SequenceLength") = 2, Of<int32_t>(before, u"NumFrames") = 2;
            // Two places of its root, and one turn
            std::vector<uint8_t> keys;
            const auto put = [&](float v) {
                for (int32_t i = 3; i >= 0; i--)
                    keys.push_back(uint8_t(std::bit_cast<uint32_t>(v) >> (8 * i)));
            };
            for (const float v : { 0.f, 0.f, 0.f, 100.f, 0.f, 0.f, 0.f, 0.f, 0.f })
                put(v);
            ResizeArray(ElementOf(machine, before, u"CompressedByteStream"), List(before, u"CompressedByteStream"), int32_t(keys.size())), std::copy(keys.begin(), keys.end(), reinterpret_cast<uint8_t*>(List(before, u"CompressedByteStream").data));
            const int32_t tracks[] = { 0, 2, 24, 1 };
            ResizeArray(ElementOf(machine, before, u"CompressedTrackOffsets"), List(before, u"CompressedTrackOffsets"), 4), std::copy(tracks, tracks + 4, reinterpret_cast<int32_t*>(List(before, u"CompressedTrackOffsets").data));
            const auto go = [&](ScriptObject* to, ScriptObject* from, float time) {
                Way(*figure, u"Location") = {}, Of<Rotator>(*figure, u"Rotation") = { 0, 16384, 0 };
                Do(u"InternalSetAnimPosition", to, from, time);
                return Way(*figure, u"Location");
            };
            const Vector half = go(&now, &before, 1);
            Expect(std::fabs(half.x) < 0.01f && std::fabs(half.y - 50) < 0.01f && std::abs(Of<Rotator>(*figure, u"Rotation").yaw - 16384) < 3, "it goes on where the one before has led");
            const bool same = go(&before, &before, 0) == Vector{} && go(nullptr, &before, 0) == Vector{} && go(&now, nullptr, 0) == Vector{};
            Byte(*own, u"RootMotionMode") = 1;
            const bool led = go(&now, &before, 0) == Vector{};
            Byte(*own, u"RootMotionRotationMode") = 1;
            Expect(same && led && std::fabs(go(&now, &before, 0).y - 100) < 0.01f, "unless its root moves it anyway");
            Yes(*own, u"bUseRawData") = true;
            Expect(Refused([&] { go(&now, &before, 0); }, "not compressed"), "one that is not compressed");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Changes, &Test::Plain, &Test::Leaving, &Test::Nobody, &Test::Going })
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
