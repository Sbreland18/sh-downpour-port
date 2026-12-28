// Where the mesh of a person is, with people made here (no game data).

#include "character_states_people.h"

#include "mesh_places.h"

namespace
{
    struct MeshPlacesTests : People
    {
        using People::People;

        ScriptObject& form = make(u"Engine.SkeletalMesh");

        auto somebody()
        {
            auto kept = born();
            Person& p = *kept;
            ScriptObject &mesh = *p.mesh, &usual = *machine.DefaultObject(kind(of_kind));
            if (!in(usual, u"Mesh"))
                in(usual, u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent");
            vector(*in(usual, u"Mesh"), u"Translation") = { 0, 0, -42 };
            real(mesh, u"Scale") = 1, vector(mesh, u"Scale3D") = { 1, 1, 1 };
            real(mesh, u"MeshTranslateMaxInterpTime") = 0.4f, real(mesh, u"MeshTranslateMinInterpTime") = 0.1f, real(mesh, u"MeshTranslateMaxPawnSpeedZ") = 100;
            vector(mesh, u"PreviousPawnLocation") = vector(*p.person, u"Location");
            in(mesh, u"SkeletalMesh") = &form;
            Skeleton& bones = p.state.skeletons[&form];
            bones.bones = { name(u"LeftHand"), name(u"RightHand") }, bones.parents = { 0, 0 }, bones.rest = { {}, {} };
            more(mesh, u"SpaceBases"), more(mesh, u"SpaceBases");
            const auto at = reinterpret_cast<BoneAtom*>(list(mesh, u"SpaceBases").data);
            at[0] = { { 0, 0, 0, 1 }, { 5, 0, 80 }, 1 }, at[1] = { { 0, 0, 0, 1 }, { 10, 0, 80 }, 1 };
            return kept;
        }
        auto places(Person& p, float seconds = 0.1f) { PlaceMeshOfPerson(machine, p.state, *p.mesh, seconds); }
        auto feet(Person& p) { return vector(*p.mesh, u"Translation").z + vector(*p.person, u"Location").z; } // how high they are in the world
        auto lift(Person& p, float by) { vector(*p.person, u"Location").z += by; } // as on a step

        void Run()
        {
            Feet();
            Hands();
        }

        void Feet()
        {
            {
                auto p = somebody();
                ScriptObject& mesh = *p->mesh;
                yes(mesh, u"bIsTeleport") = true, real(mesh, u"MeshZLocation") = 0, places(*p, 1);
                Expect(std::abs(feet(*p) - 1) < 1 && yes(mesh, u"bMeshTraslationUpdated") && !yes(mesh, u"bIsTeleport"), "feet are on the ground");
                const float ground = feet(*p);
                Expect(Near(Vector{ Field<Matrix>(machine, mesh, u"LocalToWorld").m[3][0], Field<Matrix>(machine, mesh, u"LocalToWorld").m[3][1], Field<Matrix>(machine, mesh, u"LocalToWorld").m[3][2] }, { 0, 0, ground }), "and so is the mesh in the world");
                lift(*p, 20), places(*p, 1);
                Expect(std::abs(feet(*p) - ground) < 0.2f && std::abs(real(mesh, u"PawnSpeedZ") - 20) < 0.01f, "also when the person is higher");
                lift(*p, 60), places(*p, 1);
                Expect(std::abs(feet(*p) - (0.19f + 80 - 50)) < 0.01f, "but not lower than 50 below");
                vector(*p->person, u"Location").z = 22.19f, places(*p, 1); // sunk by 20: the line begins at the middle
                Expect(std::abs(feet(*p) - ground) < 0.2f, "nor in the ground");
                vector(*p->person, u"Location") = { 5000, 0, 42.19f }, real(mesh, u"TargetMeshZLocation") = 11, places(*p, 1);
                Expect(std::abs(feet(*p) - 11) < 0.01f, "without ground they stay where they were");
                real(mesh, u"TargetMeshZLocation") = 500, places(*p, 1);
                Expect(std::abs(feet(*p) - 50.19f) < 0.01f, "or not far from it");
            }
            {
                auto p = somebody();
                ScriptObject& mesh = *p->mesh;
                vector(*p->person, u"Location") = { 5000, 0, 42.19f }, vector(mesh, u"PreviousPawnLocation") = { 5000, 0, 42.19f };
                const auto after = [&](float seconds) {
                    real(mesh, u"MeshZLocation") = 0, real(mesh, u"TargetMeshZLocation") = 40, places(*p, seconds);
                    return feet(*p);
                };
                Expect(std::abs(after(0.1f) - 10) < 0.01f && real(mesh, u"PawnSpeedZ") == 0, "they get there in a while");
                Expect(std::abs(after(0.4f) - 40) < 0.01f && std::abs(after(3) - 40) < 0.01f, "and no further");
                vector(mesh, u"PreviousPawnLocation").z = 37.19f; // 50 in a second
                Expect(std::abs(after(0.1f) - 16) < 0.01f, "sooner if the person goes up or down");
                vector(mesh, u"PreviousPawnLocation").z = 142.19f;
                Expect(std::abs(after(0.05f) - 20) < 0.01f, "but not sooner than that");
                for (const Vector& near_by : { Vector{ 5199, 0, 42.19f }, Vector{ 5000, 199, 42.19f } })
                    vector(mesh, u"PreviousPawnLocation") = near_by, Expect(std::abs(after(0.1f) - 10) < 0.01f, "the same after a wide step");
                vector(mesh, u"PreviousPawnLocation") = { 5000, 201, 42.19f };
                Expect(std::abs(after(0.1f) - 40) < 0.01f, "at once if they have been put there"), Expect(vector(mesh, u"PreviousPawnLocation") == vector(*p->person, u"Location"), "which is over then");
                Expect(after(0) == 0 && real(mesh, u"PawnSpeedZ") == 0, "and not at all without time");

                Expect(std::abs(after(0.1f) - 10) < 0.01f, "in a while again"), yes(mesh, u"bTickedFromOtherMeshComp") = true;
                Expect(std::abs(after(0.1f) - 0.19f) < 0.01f && std::abs(real(mesh, u"TargetMeshZLocation") - 0.19f) < 0.01f, "one that moves with another is where its person is"), yes(mesh, u"bTickedFromOtherMeshComp") = false;
                ScriptObject &lift_of = thing(*p, u"Engine.Actor", { 9000, 0, 0 }, 1, 1), &crate = thing(*p, u"Engine.Actor", { 9500, 0, 0 }, 1, 1);
                in(*p->person, u"Base") = &crate, in(crate, u"Base") = &lift_of;
                const bool still = std::abs(after(0.1f) - 10) < 0.01f;
                yes(lift_of, u"bIsMoving") = true;
                Expect(still && std::abs(after(0.1f) - 0.19f) < 0.01f, "so is one on something that moves"), yes(lift_of, u"bMovable") = false;
                Expect(std::abs(after(0.1f) - 10) < 0.01f, "if it can"), in(*p->person, u"Base") = nullptr;
                const auto was = in(*p->body, u"m_ActiveState");
                in(*p->body, u"m_ActiveState") = &make(u"OurGameAnim.AnimStateVolatile");
                Expect(std::abs(after(0.1f) - 0.19f) < 0.01f, "some states do without the ground"), in(*p->body, u"m_ActiveState") = was;

                vector(mesh, u"ExternalTranslation") = { 1, 2, 3 }, Field<Rotator>(machine, *p->person, u"Rotation") = { 0, 16384, 0 };
                Expect(std::abs(after(0.1f) - 13) < 0.01f && Near(vector(mesh, u"Translation"), { 2, -1, 13 - 42.19f }, 0.01f) && vector(mesh, u"ExternalTranslation") == Vector{}, "somebody else may push it, once");
                vector(*in(*machine.DefaultObject(kind(of_kind)), u"Mesh"), u"Translation") = { 3, 4, -42 }, Field<Rotator>(machine, *p->person, u"Rotation") = { 3000, 7000, 2000 }, yes(mesh, u"bTickedFromOtherMeshComp") = true;
                after(0.1f);
                Expect(Near(vector(mesh, u"Translation"), { 3, 4, -42 }, 0.01f), "the mesh is where the kind of person has it, whichever way they are turned"), yes(mesh, u"bTickedFromOtherMeshComp") = false;
                vector(*in(*machine.DefaultObject(kind(of_kind)), u"Mesh"), u"Translation") = { 0, 0, -42 }, Field<Rotator>(machine, *p->person, u"Rotation") = {}, after(0.1f);
                in(*p->person, u"Mesh") = nullptr, yes(mesh, u"bMeshTraslationUpdated") = false, places(*p);
                Expect(!yes(mesh, u"bMeshTraslationUpdated") && real(mesh, u"MeshZLocation") == 10, "another mesh of theirs stays as it is");
            }
        }

        void Hands()
        {
            auto p = somebody();
            ScriptObject &mesh = *p->mesh, &man = *p->person, &camera = *(in(*p->mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"));
            Inside(machine, camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location") = { -200, 0, 90 };
            places(*p, 1);
            thing(*p, u"Engine.Actor", { 50, 0, 80 }, 20, 60); // a post, from 30 on
            const auto pushed = [&](int type, bool aims, float seconds = 1) {
                byte(mesh, u"AimingItemType") = uint8_t(type), yes(mesh, u"bIsAiming") = aims, vector(man, u"AimDirection") = { 1, 0, 0 }, vector(mesh, u"ItemMeshDelta") = {}, places(*p, seconds);
                return -vector(mesh, u"ItemMeshDelta").x;
            };
            Expect(pushed(0, true) == 0 && pushed(1, false) == 0 && pushed(2, false) == 0 && pushed(3, false) == 0 && pushed(5, true) == 0, "nothing in the way of nothing");
            const float one = pushed(1, true), two = pushed(2, true), three = pushed(3, true), four = pushed(4, false);
            // The box around the line is 2.5 wide: it stops at 27.5
            Expect(std::abs(one - 0.5f) < 1.5f && std::abs(two - one - 14) < 0.1f && std::abs(three - one - 12) < 0.1f && std::abs(four - one - 2) < 0.1f, "what they hold does not go into a post");
            Expect(std::abs(vector(mesh, u"Translation").x + four) < 0.01f, "so the whole mesh goes back");
            Expect(std::abs(pushed(2, true, 0.175f) - two / 2) < 0.01f, "in a third of a second");
            vector(man, u"AimDirection") = { 1, 0, 0 }, Field<Rotator>(machine, man, u"Rotation") = { 0, 32768, 0 };
            Expect(pushed(4, false) == 0, "they hold it where they look, if they do not aim"), Field<Rotator>(machine, man, u"Rotation") = {};
            vector(mesh, u"ItemMeshDelta") = { -10, 4, 2 }, byte(mesh, u"AimingItemType") = 0, places(*p, 0.175f);
            Expect(Near(vector(mesh, u"ItemMeshDelta"), { -5, 2, 1 }, 0.01f), "it comes back when they put it away");
            places(*p, 5);
            Expect(vector(mesh, u"ItemMeshDelta") == Vector{}, "all the way");
            vector(mesh, u"ItemMeshDelta") = { 0.00005f, 0, 0 }, places(*p, 5);
            Expect(vector(mesh, u"ItemMeshDelta").x == 0.00005f, "nearly there is there");
            in(*p->mind, u"PlayerCamera") = nullptr;
            Expect(pushed(4, false) == 0, "without a camera nobody sees it");
        }
    };
}

int main() { return RunTest<MeshPlacesTests>(); }
