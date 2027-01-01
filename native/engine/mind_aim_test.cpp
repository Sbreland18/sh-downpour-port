// Where a player aims (aiming.cpp) and the mark for it on the screen (crosshair.h), with made-up people and no game data. The comparison with the
// original is native/parity/mind_parity.inl.

#include "ai_orders.h"
#include "components.h"
#include "crosshair.h"
#include "film_words.h"
#include "interface_films.h"
#include "mind_body.h"
#include "mind_world.h"
#include "minds.h"
#include "playback.h"

#include <array>
#include <cmath>
#include <cstring>
#include <optional>

namespace
{
    using namespace MindTest;

    bool Near(const Vector& a, const Vector& b, float by = 1e-2f) { return std::abs(a.x - b.x) < by && std::abs(a.y - b.y) < by && std::abs(a.z - b.z) < by; }
    float Long(const Vector& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

    struct Test : MindWorld
    {
        const Vector eyes{ 0, 0, 60 };
        ScriptObject& mark = Make(u"SHGame.Crosshair");
        std::vector<Vector> marked; // where the mark was put

        Test()
        {
            state.world = &Make(u"Engine.Object", u"World");
            Yes(*info, u"bBegunPlay") = true, In(mark, u"Outer") = player;
            RegisterCrosshair(machine, state);
            state.where_on_screen = [this](const Vector& place) -> std::optional<std::array<float, 2>> {
                marked.push_back(place);
                return place.x < 0 ? std::nullopt : std::optional(std::array{ place.y, place.z });
            };
        }

        void Curve(float wide)
        {
            const Members curve = Inside(machine, *body, u"m_SnapCurve");
            ResizeArray(curve.ElementOf(u"m_Points"), curve.Get<ScriptArray>(u"m_Points"), 1);
            curve.InList(u"m_Points", 0).Get<float>(u"Y") = wide;
        }
        // Somebody with a ball for a body. Their head is 40 above their middle, and their hips are there.
        ScriptObject& Enemy(const Vector& at, bool has_bones = true)
        {
            ScriptObject &who = Person(u"SHGame.SHPawn"), &skin = Make(u"SHGame.SHAnimSkelMeshComponent"), &parts = Make(u"SHGame.SHPawnDamageModel"), &setup = Make(u"Engine.RB_BodySetup");
            Stand(who, at, 20, 50);
            In(who, u"Mesh") = &skin, In(skin, u"Owner") = &who, In(who, u"m_DmgModel") = &parts, In(parts, u"m_SkelMesh") = &skin, Way(parts, u"m_Scale") = { 1, 1, 1 };
            Of<Matrix>(skin, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, at);
            if (has_bones)
            {
                ScriptObject& bones = *(In(skin, u"SkeletalMesh") = &Make(u"Engine.SkeletalMesh"));
                state.skeletons[&bones].bones = { Name(u"Head"), Name(u"Hips") }, state.skeletons[&bones].parents = { 0, 0 };
                for (const float z : { 40.0f, 0.0f })
                {
                    const Members bone = More(skin, u"SpaceBases");
                    bone.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, bone.Get<Vector>(u"Translation") = { 0, 0, z }, bone.Get<float>(u"Scale") = 1;
                }
            }
            const Members geometry = Inside(machine, setup, u"AggGeom");
            InsertInArray(geometry.ElementOf(u"SphereElems"), geometry.Get<ScriptArray>(u"SphereElems"), 0, 1);
            geometry.InList(u"SphereElems", 0).Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, {}), geometry.InList(u"SphereElems", 0).Get<float>(u"Radius") = 15;
            const Members one = More(parts, u"m_Data");
            one.Get<ScriptObject*>(u"m_RBodyDef") = &setup, one.Get<bool>(u"m_Valid") = true, one.Get<Matrix>(u"m_BoneMatrix") = Matrix::FromRotationAndOrigin({}, at);
            Inside(machine, parts, u"m_BBox").Get<uint8_t>(u"IsValid") = 1;
            Agent(&who);
            return who;
        }
        ScriptObject* AgentFor(ScriptObject& who) { return &*AgentOf(machine, state, &who); }

        void Aims()
        {
            Way(*In(*body, u"m_PosHands"), u"m_Act") = { 1, 2, 3 }, Way(*murphy, u"AimDirection") = { 0, 1, 0 };
            Way(*input, u"m_CameraPosition") = eyes, Way(*input, u"m_CameraRotation") = { 1, 0, 0 }, Real(*bridge, u"m_DeltaTime") = 0.1f;
            const auto target = [&] { return Way(*body, u"m_AimingTarget"); };
            const auto held = [&]() -> ScriptObject*& { return In(*body, u"m_CurrentlySnapped"); };
            const auto aim = [&] { AimBody(machine, state, *body); };
            const auto anew = [&] { held() = nullptr, aim(); };
            In(*bridge, u"m_Controller") = nullptr, aim();
            const bool nothing = target() == Vector{};
            In(*bridge, u"m_Controller") = player, held() = info, aim();
            Expect(nothing && Near(target(), { 1, 4002, 3 }) && held() == info, "without aiming the target is ahead of the hands");
            In(*player, u"m_Crosshair") = &mark, aim();
            Expect(!held() && Near(Way(*body, u"m_OnScreenAimingPoint"), { 100, 0, 0 }) && marked.empty(), "and the mark holds on to nobody");

            // Nobody there
            KeepInMind(machine, state, *memory, Name(u"TargetingOn"), info);
            Curve(30);
            aim();
            Expect(Near(target(), { 4000, 0, 60 }, 0.1f) && Near(Way(*murphy, u"AimDirection"), { 1, 0, 0 }) && marked.size() == 1 && !Yes(mark, u"bVisible"), "one aims with the camera; without a weapon the mark is not seen");
            Yes(*now, u"m_FireWeaponReady") = true, Real(*body, u"m_ScaleOfAimCross") = 2;
            Of<std::array<float, 4>>(*body, u"m_ColorTargetIn") = { 1, 0, 0, 1 }, Of<std::array<float, 4>>(*body, u"m_ColorTargetOut") = { 0, 1, 0, 1 };
            const auto colour = [&] { return Of<std::array<float, 4>>(mark, u"CrossColorMult"); };
            aim();
            Expect(Yes(mark, u"bVisible") && colour()[1] == 1 && Of<std::array<float, 2>>(mark, u"CrossScaleMult") == std::array{ 2.0f, 2.0f }, "with one it is");

            // Somebody near the middle
            ScriptObject& first = Enemy({ 500, 0, 50 });
            Put(*memory, u"m_MyEnemies", { AgentFor(first) }), aim();
            Expect(held() == AgentFor(first) && colour()[0] == 1 && Near(target(), { 4000, 0, 60 }, 1), "the mark holds on to an enemy near the middle");
            Way(*input, u"m_CameraRotation") = { 0.997f, 0.08f, 0 }, aim();
            Expect(held() == AgentFor(first) && std::abs(target().y) < 1 && colour()[0] == 1, "also when one looks a little past them");
            Way(*input, u"m_CameraRotation") = { 0.98f, 0.2f, 0 }, aim();
            Expect(!held() && target().y > 700 && colour()[0] == 0, "but not farther");
            Way(*input, u"m_CameraRotation") = { 0.997f, 0.08f, 0 }, aim();
            Expect(!held(), "to take hold one has to be nearer");

            // Whom it does not take
            Way(*input, u"m_CameraRotation") = { 1, 0, 0 };
            ScriptObject &kind = Make(u"SHGameAI.AIActorTypeDirect"), &all = *(In(*body, u"m_AutoTargetedEntitiesFireAndThrow") = &kind);
            Put(all, u"m_ActorType", { Class(u"SHGame.SHPlayerPawn") }), aim();
            Expect(!held(), "only certain people count");
            Put(all, u"m_ActorType", { Class(u"SHGame.SHPawn") });
            ScriptObject*& parts = In(first, u"m_DmgModel");
            ScriptObject* const own = parts;
            parts = nullptr, anew();
            const bool no_parts = !held() && colour()[0] == 1; // what is under the mark is still an enemy
            parts = own;
            ScriptObject& wall = Wall({ 250, 0, 60 });
            anew();
            Expect(no_parts && !held() && colour()[0] == 0, "nor somebody behind a wall");
            Byte(wall, u"CollisionType") = 1, anew();
            Expect(held() == AgentFor(first), "what stops no weapons is no wall");
            In(wall, u"CollisionComponent") = nullptr, held() = nullptr, aim();
            Expect(!held(), "what has no such way counts as one");
            Yes(*At(wall, u"Components"), u"CollideActors") = false;

            // Of two the one who is farther aside
            ScriptObject& second = Enemy({ 500, 25, 50 }, false);
            Put(*memory, u"m_MyEnemies", { AgentFor(first), AgentFor(second) }), anew();
            Expect(held() == AgentFor(second) && target().y > 100, "of two it takes the one farther from the middle");
            Whole(second, u"Health") = 0, Put(*memory, u"m_MyEnemies", {}), aim();
            Expect(!held(), "who is gone is let go of");
            Whole(second, u"Health") = 100;
            KeepInMind(machine, state, *memory, Name(u"Locked"), AgentFor(second)), Way(*input, u"m_CameraRotation") = { 0, 1, 0 }, aim();
            Expect(Near(target(), { 500, 25, 50 }) && !held(), "somebody that the camera is locked on is aimed at");
            KeepInMind(machine, state, *memory, Name(u"Locked"), nullptr);

            // The mark glides
            Way(*body, u"m_OnScreenAimingPoint") = { 100, 0, 0 }, Real(*body, u"m_SnapSpeed") = 100;
            Way(*input, u"m_CameraRotation") = { 1, 0, 0 };
            Put(*memory, u"m_MyEnemies", { AgentFor(second) }), Curve(60), aim();
            const Vector late = target(), at = Way(*body, u"m_OnScreenAimingPoint");
            for (int i = 0; i < 10; i++)
                aim();
            Expect(held() == AgentFor(second) && Near(late, target(), 1), "a mark that is fast enough is there at once");
            Way(*body, u"m_OnScreenAimingPoint") = { 100, 0, 0 }, Real(*body, u"m_SnapSpeed") = 10, aim();
            const Vector slow = target();
            Expect(Near(Way(*body, u"m_OnScreenAimingPoint"), { 100 + (at.x - 100) / Long({ at.x - 100, at.y, at.z }), at.y / Long({ at.x - 100, at.y, at.z }), at.z / Long({ at.x - 100, at.y, at.z }) }, 0.05f) && slow.y > 10 && slow.y < late.y,
                "a slow one is on its way");
            for (int i = 0; i < 20; i++)
                aim();
            Expect(Near(target(), late, 1), "and comes there");

            // The hand is not still
            Put(*memory, u"m_MyEnemies", {}), held() = nullptr, Real(*body, u"m_SnapSpeed") = 0;
            ScriptObject& ball = *(In(*body, u"m_AimDispersion") = &Make(u"SHGameAI.SHAIRandomSphereWalk"));
            Yes(*body, u"m_AimDispersionEnabled") = true, Real(ball, u"m_Radius") = 2, Real(ball, u"m_MoveSpeed") = 3, Real(ball, u"m_DirectionChangeSpeed") = 4, Way(ball, u"m_ActualPosition") = { 0, 2, 0 }, Way(ball, u"m_ActualDirection") = { 0, 0, 1 };
            bool on_ball = true, moves = true;
            for (int i = 0; i < 10; i++)
            {
                const Vector before = Way(ball, u"m_ActualPosition");
                aim();
                const Vector& there = Way(ball, u"m_ActualPosition");
                on_ball = on_ball && std::abs(Long(there) - 2) < 1e-3f && std::abs(Long({ target().x, target().y, target().z - 60 }) - 4000) < 1, moves = moves && !Near(before, there, 1e-4f);
            }
            Expect(on_ball && moves && !Near(target(), { 4000, 0, 60 }, 1), "the hand wanders over a ball");

            In(*player, u"m_Crosshair") = nullptr, marked.clear(), aim();
            Expect(marked.empty(), "there may be no mark");
            In(*player, u"m_Crosshair") = &mark, held() = AgentFor(first), Put(*memory, u"m_MyEnemies", { AgentFor(first) }), Yes(*murphy, u"m_DebugDrawDirs") = true;
            Expect(Refused(aim, "showing where"), "drawing lines for its makers is not written");
        }

        void Blows()
        {
            for (const char16_t* name : { u"m_MaxTargetAngleMelee", u"m_MaxTargetAngleMeleeFinishing" })
                Real(*body, name) = 60;
            for (const char16_t* name : { u"m_TargetDistanceMelee", u"m_TargetDistanceMeleeFinishing" })
                Real(*body, name) = 200;
            Real(*body, u"m_DistanceAngleRatioMelee") = Real(*body, u"m_DistanceAngleRatioMeleeFinishing") = 0.5f;
            const TargetRules rules{ u"m_AutoTargetedEntities", u"m_MaxTargetAngleMelee", u"m_TargetDistanceMelee", u"m_DistanceAngleRatioMelee" };
            const auto find = [&](const Vector& way) { return FindTarget(machine, state, *body, eyes, way, rules); };
            Target found = find({ 1, 0, 0 });
            Expect(!found.who && Near(found.place, { 200, 0, 60 }) && Near(found.direction, { 1, 0, 0 }), "nobody is there: as far as one can reach");
            ScriptObject &near_one = Enemy({ 100, 20, 60 }), &far_one = Enemy({ 180, 0, 60 }), &behind = Enemy({ -50, 0, 60 });
            found = find({ 1, 0, 0 });
            Expect(found.who == &near_one && Near(found.place, { 100, 20, 60 }) && Near(found.direction, { 0.98058f, 0.19612f, 0 }), "the best is chosen by distance and direction");
            Real(*body, u"m_DistanceAngleRatioMelee") = 1, found = find({ 1, 0, 0 });
            Expect(found.who == &far_one, "or by direction alone");
            ScriptObject &wall = Wall({ 130, 0, 60 }), &kind = Make(u"SHGameAI.AIActorTypeDirect");
            found = find({ 1, 0, 0 });
            In(*body, u"m_AutoTargetedEntities") = &kind, Put(kind, u"m_ActorType", { Class(u"SHGame.SHPawn") });
            Expect(found.who == &wall && find({ 1, 0, 0 }).who == &near_one, "a wall counts too, but nobody behind it");
            Put(kind, u"m_ActorType", { Class(u"SHGame.SHPlayerPawn") }), found = find({ 1, 0, 0 });
            Expect(!found.who && found.place.x > 60 && found.place.x < 115, "one cannot reach through it");
            Put(kind, u"m_ActorType", { Class(u"SHGame.SHPawn") }), Real(*body, u"m_MaxTargetAngleMelee") = 180, found = find({ 0, 1, 0 });
            Expect(found.who != nullptr, "any direction may count");
            Expect(FindTarget(machine, state, *body, eyes, { -1, 0, 0 }, { rules.kind, rules.angle, rules.distance, rules.ratio, 40.0f }).who == nullptr, "somebody else says how far");
            Real(*body, u"m_MaxTargetAngleMelee") = 60, Real(*body, u"m_TargetDistanceMelee") = 0, Yes(*At(wall, u"Components"), u"CollideActors") = false;
            for (ScriptObject* one : { &near_one, &far_one })
                Yes(*At(*one, u"Components"), u"CollideActors") = false;
            Expect(Near(find({ 1, 0, 0 }).place, { 300, 0, 60 }), "without a distance it is 3 metres");
            Real(*body, u"m_TargetDistanceMelee") = 200;

            // What one aims at on somebody
            ScriptObject &skin = *In(near_one, u"Mesh"), &socket = Make(u"Engine.SkeletalMeshSocket");
            Of<ScriptName>(socket, u"SocketName") = Name(u"FireAttackWeakSpot"), Of<ScriptName>(socket, u"BoneName") = Name(u"Head"), Way(socket, u"RelativeLocation") = { 1, 2, 3 };
            Put(*In(skin, u"SkeletalMesh"), u"Sockets", { &socket });
            Expect(Near(WeakSpotOf(machine, state, *AgentFor(near_one)), { 101, 22, 103 }) && Near(WeakSpotOf(machine, state, *AgentFor(far_one)), { 180, 0, 60 }), "some have a weak spot");

            // The way of a blow
            Way(*input, u"m_CameraRotation") = { 0, 1, 0 }, Way(*In(*body, u"m_DirBody"), u"m_Act") = { 0, 0, 1 };
            const auto way = [&](uint8_t usual, uint8_t control) { return WayOfBlow(machine, *body, usual, control); };
            const bool still = Near(way(0, 0), { 0, 1, 0 }) && Near(way(1, 0), { 0, 0, 1 });
            Way(*input, u"m_InputMoveLocal") = { 0.5f, 0, 0 }, Way(*input, u"m_InputMoveGlobal") = { -3, 0, 4 };
            const bool goes = Near(way(0, 0), { -0.6f, 0, 0.8f }) && Near(way(0, 1), { 0, 1, 0 });
            Yes(*now, u"m_InStrafeMode") = true;
            Expect(still && goes && Near(way(0, 0), { 0, 1, 0 }), "a blow goes with the camera, the body or the stick");
            Yes(*now, u"m_InStrafeMode") = false;

            // A blow that begins follows the stick
            ScriptObject& blow = Make(u"SHGame.PawnActionAttackStandard");
            Way(*In(*body, u"m_PosHead"), u"m_Act") = eyes;
            const auto turned = [&] { Way(blow, u"m_Direction") = {}, TurnBlow(machine, state, *body); return Way(blow, u"m_Direction") != Vector{}; };
            const bool unasked = turned();
            Yes(*body, u"m_MeleeTargetRecalculationDesired") = true;
            const bool none = turned();
            In(*body, u"m_LastAttackAction") = &blow;
            const bool other = turned();
            Byte(blow, u"m_Type") = 1;
            const bool waits = turned();
            Whole(blow, u"m_Status") = 2, Way(*input, u"m_InputMoveGlobal") = {};
            const bool no_stick = turned();
            Expect(!unasked && !none && !other && !waits && !no_stick, "only a blow that goes on, with the stick");
            Way(*input, u"m_InputMoveGlobal") = { -3, 0, 0 };
            Expect(turned() && In(blow, u"m_Target") == &behind && Near(Way(blow, u"m_TargetPosition"), { -50, 0, 60 }), "it turns to somebody there");
            Put(kind, u"m_ActorType", { Class(u"SHGame.SHPlayerPawn") }), Yes(*At(behind, u"Components"), u"CollideActors") = false;
            Expect(turned() && In(blow, u"m_Target") == &behind, "or to somebody that one can finish off");
            In(*body, u"m_AutoTargetedEntitiesFinishing") = &kind;
            Expect(turned() && !In(blow, u"m_Target") && Near(Way(blow, u"m_TargetPosition"), { -200, 0, 60 }), "or to where the stick points");
        }

        void Mark()
        {
            HideCrosshair(machine, state, mark);
            PutCrosshairAt(machine, state, Make(u"SHGame.Crosshair"), { 1, 0.5f, 0.25f }); // a mark that is nobody's
            const Members look = Inside(machine, mark, u"CrossInfo");
            PutCrosshairAt(machine, state, mark, { 1, 0.5f, 0.25f });
            Expect(Yes(mark, u"bDirty") && Of<std::array<float, 2>>(mark, u"CrossLocation") == std::array{ 0.5f, 0.25f }, "the mark is put over a place");
            PutCrosshairAt(machine, state, mark, { -1, 9, 9 });
            Expect(Of<std::array<float, 2>>(mark, u"CrossLocation") == std::array{ 0.5f, 0.25f }, "one behind the player changes nothing");
            ChooseCrosshair(machine, mark, {});
            const bool usual = Of<ScriptName>(mark, u"CrossInfoName") == Name(u"Normal");
            ChooseCrosshair(machine, mark, Name(u"Gun")), SizeCrosshair(machine, mark, 2), ColourCrosshair(machine, mark, { 1, 1, 1, 0.5f / 255 });
            Expect(usual && Of<ScriptName>(mark, u"CrossInfoName") == Name(u"Gun"), "which one, how large and in what colour");

            // Nothing that can show it
            ScriptObject* const own_game = In(*info, u"Game");
            In(*info, u"Game") = nullptr;
            Expect(!ShowCrosshair(machine, state, mark), "without a game it is not shown");
            In(*info, u"Game") = own_game;
            TickCrosshair(machine, state, mark);
            Expect(Yes(mark, u"bVisible") && Yes(mark, u"bDirty") && Count(*game, u"CleanRequesters") == 1, "it is shown first");
            TickCrosshair(machine, state, mark);
            Expect(Yes(mark, u"bDirty") && look.Get<ScriptName>(u"Identifier") == ScriptName{}, "nobody knows what it looks like");
            look.Get<ScriptName>(u"Identifier") = Name(u"Gun"), TickCrosshair(machine, state, mark);
            Expect(Yes(mark, u"bDirty"), "there is nothing to draw it");
            look.Get<ScriptName>(u"Identifier") = {};

            // The film of the interface
            ScriptObject &screen = *(In(*game, u"HUD") = &Make(u"SHGame.SHHudWorker")), &movie = Make(u"GFxUI.GFxMoviePlayer"), &file = Make(u"GFxUI.SwfMovie", u"Hud"), &picture = Make(u"GFxUI.SwfMovie", u"Cross");
            More(screen, u"Crosshairs");
            const Members gun_look = More(screen, u"Crosshairs");
            gun_look.Get<ScriptName>(u"Identifier") = Name(u"Gun"), gun_look.Get<ScriptObject*>(u"Resource") = &picture, gun_look.Get<std::array<int32_t, 2>>(u"Scale") = { 32, 16 };
            const Members colour = gun_look.Inside(u"Color");
            colour.Get<uint8_t>(u"R") = 255, colour.Get<uint8_t>(u"A") = 255;
            TickCrosshair(machine, state, mark);
            Expect(!Yes(mark, u"bDirty") && look.Get<ScriptObject*>(u"Resource") == &picture, "with a screen it is found and drawn");
            const std::vector<uint8_t> bytes = TestFilm::File(TestFilm::kShow);
            ScriptArray& raw = List(file, u"RawData");
            InsertInArray(ElementOf(machine, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
            const auto film = std::make_shared<InterfaceFilm>();
            film->owner = &movie, film->info = &file, FilmsOf(state).by_player[&movie] = film, In(screen, u"Movie") = &movie;
            const auto text = [](double v) { const std::string s = std::to_string(int64_t(v)); return std::u16string(s.begin(), s.end()); };
            std::vector<std::u16string> said;
            FilmsOf(state).overhear = [&](const std::u16string& function, std::span<const Flash::Value> values) {
                said = { function };
                for (const Flash::Value& v : values)
                    said.push_back(v.IsText() ? *v.text : text(v.number));
            };
            const auto draw = [&] { said.clear(), Yes(mark, u"bDirty") = true, TickCrosshair(machine, state, mark); };
            draw();
            const bool silent = said.empty();
            film->active = true, draw();
            const std::vector<std::u16string> without = said;
            const Flash::Box seen = PlaybackOf(machine, state, film).Visible();
            FilmsOf(state).screen = { 1000.0f, 500.0f }, draw();
            const float wide = seen.right - seen.left, high = wide / 2;
            Expect(silent && without.size() == 9 && without[1] == u"0" && said.size() == 9 && said[0] == u"UpdateCrosshair" && said[1] == text(std::floor(wide * 0.5f + seen.left + 0.5f)) &&
                       said[2] == text(std::floor(high * 0.25f + (seen.bottom - seen.top - high) / 2 + seen.top + 0.5f)) && said[3] == u"64" && said[4] == u"32" && said[5] == u"127" && said[6] == u"16711680" && said[7].starts_with(u"gfx://") && said[8] == u"true",
                "the film hears where it is, how large, in what colour and which picture");
            said.clear(), HideCrosshair(machine, state, mark);
            const bool not_shown = said.empty();
            ShowCrosshair(machine, state, mark), film->shown = true, HideCrosshair(machine, state, mark);
            Expect(not_shown && said.size() == 9 && said[8] == u"false" && Count(*game, u"CleanRequesters") == 0, "a film that is seen hears when the mark goes");
            state.where_on_screen = nullptr;
            const auto before = Of<std::array<float, 2>>(mark, u"CrossLocation");
            PutCrosshairAt(machine, state, mark, { 1, 2, 3 });
            Expect(Of<std::array<float, 2>>(mark, u"CrossLocation") == before, "without a player's camera it stays");
            const auto on = [](const Vector& place, const Rotator& turn = {}) { return PlaceOnScreen({ 10, 20, 30 }, turn, 90, 0.5f, place).value_or(std::array{ -9.0f, -9.0f }); };
            const auto is = [](const std::array<float, 2>& a, float x, float y) { return std::abs(a[0] - x) < 1e-4f && std::abs(a[1] - y) < 1e-4f; };
            Expect(is(on({ 110, 20, 30 }), 0.5f, 0.5f) && is(on({ 110, 120, 30 }), 1, 0.5f) && is(on({ 110, -30, 30 }), 0.25f, 0.5f) && is(on({ 110, 20, 80 }), 0.5f, 0) && is(on({ 110, 20, 5 }), 0.5f, 0.75f), "ahead is the middle, and right and up are where they are");
            Expect(is(on({ -90, 20, 30 }), -9, -9) && is(on({ 10, 20, 30 }), -9, -9) && is(on({ 10, 120, 30 }, { 0, 16384, 0 }), 0.5f, 0.5f), "nothing is there behind somebody, until they turn round");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Aims, &Test::Blows, &Test::Mark })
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
