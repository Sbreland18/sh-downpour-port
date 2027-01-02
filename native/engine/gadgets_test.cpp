// Lamps, lighter, recorder and radio, with things made here (no game data): how they are put together, switched, carried, and what they do each frame.
// The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "gadgets.h"
#include "level_steps.h"
#include "sequences.h"
#include "ultraviolet.h"

namespace
{
    enum : uint8_t { kDark, kPlain, kUltraviolet };
    enum : uint8_t { kOnlyPlain, kOnlyUltraviolet, kBoth };

    struct Gadgets : Things
    {
        using Things::Things;

        auto turn(ScriptObject& o, const char16_t* n) -> Rotator& { return Field<Rotator>(machine, o, n); }
        auto number(ScriptObject& paint, const char16_t* called) -> float // a material's own; -1 if it has none
        {
            for (int32_t i = 0; i < list(paint, u"ScalarParameterValues").count; i++)
                if (const Members one = at(paint, u"ScalarParameterValues", i); one.Get<ScriptName>(u"ParameterName") == name(called))
                    return one.Get<float>(u"ParameterValue");
            return -1;
        }
        auto counted(Holder& h, const char16_t* what) -> float
        {
            ScriptObject& all = *in(*in(*h.p().info, u"Game"), u"GameStats");
            for (int32_t i = 0; i < list(all, u"Keys").count; i++)
                if (reinterpret_cast<ScriptName*>(list(all, u"Keys").data)[i] == name(what))
                    return at(all, u"Values", i).Get<float>(u"Float");
            return 0;
        }
        auto tick(Holder& h, ScriptObject& item, float seconds = 0.1f) { TickGadget(machine, h.p().state, item, seconds); }

        // Somebody who plays, with hands, a bag, and eyes that a test turns
        struct Player : Holder
        {
            ScriptObject *mind = nullptr, *camera = nullptr;
        };
        auto player() -> Player
        {
            Player one{ holder() };
            Person& p = world_of(one);
            in(*p.person, u"m_InventoryManager") = one.bag, yes(*one.bag, u"m_InformController") = false;
            one.mind = &make(u"SHGame.SHPlayerController"), one.camera = &make(u"SHGame.SHPlayerCamera");
            in(*one.mind, u"Pawn") = p.person, in(*p.person, u"Controller") = p.mind = one.mind, in(*one.mind, u"PlayerCamera") = one.camera, in(*one.mind, u"WorldInfo") = p.info;
            in(*one.camera, u"ActiveCameraMode") = &make(u"SHGame.CameraModeCombat");
            ScriptObject& seat = make(u"Engine.LocalPlayer");
            in(seat, u"Actor") = one.mind, p.state.engine = &make(u"Engine.GameEngine");
            put(*p.state.engine, u"GamePlayers", nullptr), put(*p.state.engine, u"GamePlayers", &seat);
            in(*(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo")), u"GameStats") = &make(u"SHGame.GameStats");
            surroundings(p);
            return one;
        }
        auto gadget(const char16_t* cls) -> ScriptObject&
        {
            ScriptObject &one = thing_called(u"thing", cls), &mesh = *(in(one, u"m_Mesh") = &form(u"SHGame.SHAnimSkelMeshComponent"));
            count(one, u"m_AttachPointIndex") = -1, count(one, u"m_Amount") = 1;
            real(mesh, u"Scale") = real(mesh, u"BoundsScale") = 1, vector(mesh, u"Scale3D") = { 1, 1, 1 };
            shape_of(mesh, u"Bone01");
            put_at(one, { 0, 0, 0 });
            return one;
        }
        void shape_of(ScriptObject& mesh, const char16_t* bone)
        {
            Skeleton& bones = here->state.skeletons[in(mesh, u"SkeletalMesh")];
            bones.bones = { name(u"root"), name(bone) }, bones.parents = { 0, 0 }, bones.rest = { {}, {} };
            ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 2);
            for (int32_t i = 0; i < 2; i++)
                at(mesh, u"SpaceBases", i).Get<Quaternion>(u"Rotation").w = 1, at(mesh, u"SpaceBases", i).Get<float>(u"Scale") = 1;
        }
        auto has(Holder& h, ScriptObject& item, bool in_hand)
        {
            in(item, u"m_Owner") = h.p().person, in(*in(item, u"m_Mesh"), u"Owner") = h.p().person;
            if (in_hand)
                hand(h, 0).Get<ScriptObject*>(u"m_Item") = &item, count(item, u"m_AttachPointIndex") = 0;
            else
                stow(h, item);
        }

        // ---- Lamps ----

        auto paint(float strength = 0) -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.MaterialInstanceConstant");
            const Members value = more(one, u"ScalarParameterValues");
            value.Get<ScriptName>(u"ParameterName") = name(u"Light Intensity"), value.Get<float>(u"ParameterValue") = strength;
            return one;
        }
        auto lamp(uint8_t kind = kBoth) -> ScriptObject&
        {
            ScriptObject& one = gadget(u"SHGame.SHInventory_GadgetFlashUV");
            for (const auto& [part, cls] : { std::pair{ u"SpotLightComponent", u"Engine.SpotLightComponent" }, { u"SmConeComponent", u"SHGame.SHAnimSkelMeshComponent" }, { u"LightMeshComponent", u"Engine.StaticMeshComponent" }, { u"FlareComponent", u"Engine.LensFlareComponent" },
                                             { u"AudioComponent", u"Engine.AudioComponent" }, { u"LF_Normal", u"Engine.LightFunction" }, { u"LF_Blood", u"Engine.LightFunction" }, { u"Flare", u"Engine.LensFlare" }, { u"SoundOn", u"Engine.SoundCue" }, { u"SoundOff", u"Engine.SoundCue" },
                                             { u"GlowMaterialInstance", u"Engine.MaterialInstanceConstant" }, { u"BillboardMesh", u"Engine.StaticMeshComponent" }, { u"UVLight", u"SHGame.SHUVLightComponent" } })
                in(one, part) = &make(cls);
            ScriptObject &cone = *in(one, u"SmConeComponent"), &mesh = *in(one, u"m_Mesh");
            in(cone, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"), shape_of(cone, u"Bone01");
            for (const char16_t* where : { u"ConeAndLight", u"Glow" })
                vector(socket(*in(mesh, u"SkeletalMesh"), where, u"Bone01"), u"RelativeScale") = { 1, 1, 1 };
            in(*in(one, u"LF_Normal"), u"SourceMaterial") = &paint(), in(*in(one, u"LF_Blood"), u"SourceMaterial") = &make(u"Engine.MaterialInterface");
            in(*in(one, u"SpotLightComponent"), u"Function") = in(one, u"LF_Normal");
            byte(one, u"LightType") = kind, byte(one, u"PrevLightStateON") = kind == kOnlyUltraviolet ? kUltraviolet : kPlain;
            real(one, u"Brightness") = 4, real(one, u"Radius") = 500, real(one, u"InnerConeAngle") = 10, count(one, u"LightColor") = 7;
            real(one, u"UV_Brightness") = 6, real(one, u"UV_Radius") = 300, real(one, u"UV_InnerConeAngle") = 20, count(one, u"UV_LightColor") = 9;
            ScriptObject& flare = *in(one, u"Flare");
            real(flare, u"OuterCone") = 40, yes(*in(one, u"FlareComponent"), u"bAutoActivate") = true;
            real(one, u"GlowDuration") = 2;
            return one;
        }
        auto lit(ScriptObject& one) { return yes(*in(one, u"SpotLightComponent"), u"bEnabled"); }
        auto hangs_on(ScriptObject& mesh, ScriptObject& part) -> std::u16string
        {
            for (int32_t i = 0; i < list(mesh, u"Attachments").count; i++)
                if (at(mesh, u"Attachments", i).Get<ScriptObject*>(u"Component") == &part)
                    return world.Names().Text(at(mesh, u"Attachments", i).Get<ScriptName>(u"BoneName"));
            return u"";
        }

        void PuttingTogether()
        {
            Player h = player();
            EngineState& state = h.p().state;
            ScriptObject &one = lamp(), &light = *in(one, u"SpotLightComponent"), &cone = *in(one, u"SmConeComponent"), &mesh = *in(one, u"m_Mesh"), *const pattern = in(*in(one, u"LF_Normal"), u"SourceMaterial"), *const plain = in(*in(one, u"LF_Blood"), u"SourceMaterial");
            in(mesh, u"Owner") = h.p().person, yes(one, u"SwitchOnImmediately") = true;
            ReadyGadget(machine, state, one);
            bool all = hangs_on(cone, light) == u"Bone01" && hangs_on(cone, *in(one, u"AudioComponent")) == u"Bone01";
            for (const char16_t* part : { u"FlareComponent", u"LightMeshComponent", u"UVLight", u"SmConeComponent", u"BillboardMesh" })
                all = all && hangs_on(mesh, *in(one, part)) == u"Bone01";
            Expect(all && in(light, u"Owner") == h.p().person && in(cone, u"Owner") == h.p().person, "the parts of a lamp hang on each other");
            ScriptObject* const own = in(*in(one, u"LF_Normal"), u"SourceMaterial");
            Expect(own != pattern && in(*own, u"Parent") == pattern && in(*own, u"Outer") == &one && in(*in(one, u"LF_Blood"), u"SourceMaterial") == plain, "it has a pattern of its own to change, unless that cannot be changed");
            Expect(real(light, u"Brightness") == 4 && count(light, u"LightColor") == 7 && real(light, u"InnerConeAngle") == 10, "its light is what the lamp says");
            Expect(yes(one, u"bInitialized") && yes(one, u"m_Enabled") && lit(one) && !in(*in(one, u"FlareComponent"), u"Template") && !yes(cone, u"HiddenGame") && Inside(machine, mesh, u"LightingChannels").Get<bool>(u"Dynamic") && !Inside(machine, mesh, u"LightingChannels").Get<bool>(u"Static"), "it is lit at once if it is to be, but without its flare");
            in(mesh, u"Owner") = nullptr, real(one, u"Brightness") = 1;
            ReadyGadget(machine, state, one);
            Expect(!in(light, u"Owner") && in(*in(one, u"LF_Normal"), u"SourceMaterial") == own && real(light, u"Brightness") == 4, "the second time only the owner is new");

            GadgetOfPerson(machine, state, one, *h.p().person);
            Expect(lit(one) && in(*in(one, u"FlareComponent"), u"Template") == in(one, u"Flare") && !yes(cone, u"HiddenGame") && yes(one, u"GlowOn") && yes(light, u"bForceDynamicLight") && yes(light, u"CastDynamicShadows"), "somebody's lamp shines if it is on");
            ScriptObject& dark = lamp();
            GadgetOfPerson(machine, state, dark, *h.p().person);
            Expect(!lit(dark) && yes(*in(dark, u"SpotLightComponent"), u"bForceDynamicLight"), "and not if it is off");
            in(dark, u"UVLight") = nullptr;
            Expect(fails([&] { SwitchLamp(machine, state, dark, true, false); }, "without something"), "a lamp needs its parts");
        }

        void Kinds()
        {
            Player h = player();
            EngineState& state = h.p().state;
            const auto can = [&](uint8_t kind, uint8_t to) {
                ScriptObject& one = lamp(kind);
                return SetLightType(machine, state, one, to);
            };
            Expect(can(kOnlyPlain, kPlain) && !can(kOnlyPlain, kUltraviolet) && !can(kOnlyUltraviolet, kPlain) && can(kOnlyUltraviolet, kUltraviolet) && can(kBoth, kPlain) && can(kBoth, kUltraviolet) && !can(kBoth, 3) && !can(7, kPlain) && can(kOnlyPlain, kDark), "what a lamp can shine");
            ScriptObject &one = lamp(), &light = *in(one, u"SpotLightComponent");
            SetLightType(machine, state, one, kUltraviolet);
            Expect(real(light, u"Brightness") == 6 && real(light, u"Radius") == 300 && count(light, u"LightColor") == 9 && !yes(light, u"CastShadows") && !yes(*in(one, u"UVLight"), u"bEnabled") && byte(one, u"PrevLightStateON") == kUltraviolet, "UV light looks different");
            SetLightType(machine, state, one, kDark);
            const bool remembers = byte(one, u"LightState") == kDark && byte(one, u"PrevLightStateON") == kUltraviolet;
            yes(one, u"m_Enabled") = true, SetLightType(machine, state, one, kUltraviolet);
            const bool brings_out = yes(*in(one, u"UVLight"), u"bEnabled");
            SetLightType(machine, state, one, kPlain);
            Expect(remembers && brings_out && !yes(*in(one, u"UVLight"), u"bEnabled") && real(light, u"Brightness") == 4 && yes(light, u"CastShadows") && yes(light, u"bCastCompositeShadow") && !yes(light, u"bAffectCompositeShadowDirection"), "and works only while the lamp is on");

            const auto steps = [&](uint8_t kind) {
                ScriptObject& next = lamp(kind);
                std::string all;
                for (int i = 0; i < 4; i++)
                {
                    ToggleLamp(machine, state, next, false);
                    all += char('0' + byte(next, u"LightState")), all += yes(next, u"m_Enabled") == lit(next) && lit(next) == (byte(next, u"LightState") != kDark) ? "" : "!";
                }
                return all;
            };
            const std::string plain = steps(kOnlyPlain), ultraviolet = steps(kOnlyUltraviolet), both = steps(kBoth);
            std::printf("      %s %s %s\n", plain.c_str(), ultraviolet.c_str(), both.c_str());
            Expect(plain == "1010" && ultraviolet == "2020" && both == "1201", "one button goes through all that it can");
        }

        // What UV light brings out: marks in its cone, and materials in volumes
        void Ultraviolet(Player& h, ScriptObject& lamp)
        {
            Person& p = h.p();
            ScriptObject &light = *in(lamp, u"UVLight"), &info = make(u"SHGame.SHGameInfo"), &effects = make(u"SHGame.SHSpecialEffectsManager");
            const auto marks = [&](float x, float y) -> ScriptObject& {
                ScriptObject &one = make(u"SHGame.SHUVLightActor"), &decal = *(in(one, u"Decal") = &make(u"Engine.DecalComponent"));
                vector(one, u"Location") = { x, y, 0 }, real(one, u"DrawScale") = 1, vector(one, u"DrawScale3D") = { 1, 1, 1 };
                in(decal, u"DecalMaterial") = &make(u"Engine.MaterialInstanceConstant");
                const Members box = Inside(machine, decal, u"Bounds");
                box.Get<Vector>(u"Origin") = { x, y, 0 }, box.Get<Vector>(u"BoxExtent") = { 3, 4, 0 };
                return one;
            };
            const auto seen = [&](ScriptObject& one) { return real(one, u"UVLightVisibility"); };
            const auto told = [&](ScriptObject& one) { return list(*in(*in(one, u"Decal"), u"DecalMaterial"), u"VectorParameterValues").count; };
            ScriptObject &near_it = marks(40, 0), &aside = marks(0, 40), &behind = marks(-40, 0), &away = marks(500, 0);
            for (ScriptObject* one : { &near_it, static_cast<ScriptObject*>(nullptr), &aside, &behind, &away })
                put(light, u"UVLightActors", one);
            Field<Matrix>(machine, light, u"LocalToWorld") = ToMatrix({ 0, 0, 0, 1 }, {});
            real(light, u"MaxLightDistance") = 0, real(light, u"ConeAngle") = 40, SwitchUltraviolet(machine, p.state, light, true);
            Expect(yes(light, u"bEnabled") && seen(near_it) == 0 && told(near_it) == 0, "UV light that reaches nothing");
            real(light, u"MaxLightDistance") = 100, SwitchUltraviolet(machine, p.state, light, true);
            std::printf("      marks: %g ahead, %g aside, %g behind, %g far away\n", double(seen(near_it)), double(seen(aside)), double(seen(behind)), double(seen(away)));
            Expect(seen(near_it) > 0 && seen(near_it) <= 1 && seen(aside) == 0 && seen(behind) == 0 && told(near_it) == 2 && told(behind) == 2 && told(away) == 0 && list(light, u"UVLightActors").count == 4, "marks in its cone can be seen");
            Expect(real(near_it, u"UVLightIntensity") == 1 && real(away, u"UVLightIntensity") == 0, "if they are not too far away");
            SwitchUltraviolet(machine, p.state, light, false);
            Expect(!yes(light, u"bEnabled") && real(near_it, u"UVLightIntensity") == 0, "and go with it");
            in(near_it, u"Decal") = nullptr;
            Expect(fails([&] { SwitchUltraviolet(machine, p.state, light, true); }, "without a picture") && fails([&] { ShowMarks(machine, near_it, 1); }, "without a picture"), "marks without a picture are wrong");

            in(*p.info, u"Game") = nullptr, MoveUltraviolet(machine, p.state, light);
            Expect(list(light, u"UVLightActors").count == 4, "without a game it learns nothing new");
            in(*p.info, u"Game") = &info, in(info, u"SHSpecialEffects") = &effects, real(light, u"MaxLightDistance") = 0;
            put(effects, u"UVLightActors", &aside);
            MoveUltraviolet(machine, p.state, light);
            Expect(list(light, u"UVLightActors").count == 1, "what the level has for it");
            in(*p.info, u"Game") = nullptr;
        }

        void Switching()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &cone = *in(one, u"SmConeComponent"), &sound = *in(one, u"AudioComponent");
            bool in_hand = true;
            Expect(!SwitchLampOf(machine, p.state, *p.person, 0) && (in_hand = false, !LampOf(machine, *p.person, in_hand)) && !in_hand, "somebody without a lamp");
            has(h, weapon(u"axe"), false), has(h, one, false);
            Expect(!SwitchLampOf(machine, p.state, *p.person, 0) && IsGadgetOn(machine, one) && lit(one) && !yes(cone, u"HiddenGame") && !yes(*in(one, u"LightMeshComponent"), u"HiddenGame") && in(sound, u"SoundCue") == in(one, u"SoundOn"), "the first lamp of the bag goes on");
            Expect(!SwitchLampOf(machine, p.state, *p.person, 1) && !IsGadgetOn(machine, one) && !lit(one) && yes(cone, u"HiddenGame") && yes(*in(one, u"LightMeshComponent"), u"HiddenGame") && in(sound, u"SoundCue") == in(one, u"SoundOff") && !in(*in(one, u"FlareComponent"), u"Template"), "and off");
            ScriptObject& other = lamp();
            has(h, other, true);
            const bool of_hand = SwitchLampOf(machine, p.state, *p.person, 2) && byte(other, u"LightState") == kPlain && !IsGadgetOn(machine, one);
            SwitchLampOf(machine, p.state, *p.person, 2);
            Expect(of_hand && byte(other, u"LightState") == kUltraviolet && yes(*in(other, u"SmConeComponent"), u"HiddenGame") && lit(other) && yes(*in(other, u"UVLight"), u"bEnabled"), "one in the hand comes first; UV light has no cone");
            Ultraviolet(h, other);

            hand(h, 0).Get<ScriptObject*>(u"m_Item") = nullptr, ResizeArray(ElementOf(machine, *h.bag, u"m_Slots"), list(*h.bag, u"m_Slots"), 0);
            ScriptObject& gun = make(u"SHGame.SHInventory_WeaponFlashlight");
            const bool none = !HasLampOnWeapon(machine, *p.person);
            stow(h, gun);
            Expect(none && HasLampOnWeapon(machine, *p.person) && IsGadget(machine, gun) && IsGadget(machine, one) && !IsGadget(machine, weapon(u"axe")) && fails([&] { SwitchLampOf(machine, p.state, *p.person, 0); }, "on a weapon") && fails([&] { TickGadget(machine, p.state, gun, 0.1f); }, "on a weapon"), "a lamp on a weapon is not written yet");

            // Where it goes to
            GadgetOfPerson(machine, p.state, one, *p.person), SwitchLamp(machine, p.state, one, true, false);
            turn(cone, u"Rotation") = { 5, 6, 7 };
            MoveItem(machine, p.state, one, Goes::Hand, 1);
            const bool taken = count(one, u"m_AttachPointIndex") == 1 && turn(cone, u"Rotation") == Rotator{} && lit(one);
            turn(cone, u"Rotation") = { 5, 6, 7 }, MoveItem(machine, p.state, one, Goes::Bag, -1, true);
            Expect(taken && count(one, u"m_AttachPointIndex") == -1 && yes(one, u"m_InHolster") && lit(one) && turn(cone, u"Rotation").yaw == 6, "in the hand it points ahead");
            ShowItem(machine, p.state, one, false);
            const bool hidden = yes(*in(one, u"m_Mesh"), u"HiddenGame") && !lit(one) && yes(one, u"bShouldBeOn");
            ShowItem(machine, p.state, one, true);
            Expect(hidden && lit(one) && !yes(*in(one, u"m_Mesh"), u"HiddenGame"), "a hidden lamp does not shine, and does again when it is shown");
            LampInFilm(machine, p.state, one, true);
            const bool out = !lit(one);
            LampInFilm(machine, p.state, one, false);
            Expect(out && lit(one), "nor in a film without the player");
            SwitchGadget(machine, p.state, one, false), LampInFilm(machine, p.state, one, true), LampInFilm(machine, p.state, one, false), ShowItem(machine, p.state, one, false), ShowItem(machine, p.state, one, true);
            const bool stays_off = !lit(one);
            UseGadget(machine, p.state, one);
            const bool used = lit(one);
            MoveItem(machine, p.state, one, Goes::Down);
            Expect(stays_off && used && lit(one) && !in(*in(one, u"FlareComponent"), u"Template") && !yes(one, u"m_InHolster"), "on the ground it has no flare");
        }

        void Flickering()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &light = *in(one, u"SpotLightComponent");
            has(h, one, true), GadgetOfPerson(machine, p.state, one, *p.person);
            StartFlicker(machine, one, 1, 20);
            const bool dark = !yes(one, u"bFlicker");
            SwitchLamp(machine, p.state, one, true, false), StartFlicker(machine, one, 1, 20);
            Expect(dark && yes(one, u"bFlicker") && fails([&] { tick(h, one, 0.06f); }, "light is nowhere"), "only a lamp that is on flickers");
            real(one, u"FlickerRemainingTime") = 1, p.state.lamp_flicker = {}, yes(light, u"bAttached") = true;
            tick(h, one, 0.03f);
            const bool waits = real(light, u"Brightness") == 4;
            std::set<float> all;
            float least = 100, most = 0;
            for (int i = 0; i < 15; i++)
                tick(h, one, 0.06f), all.insert(real(light, u"Brightness")), least = std::min(least, real(light, u"Brightness")), most = std::max(most, real(light, u"Brightness"));
            std::printf("      %zu kinds of light from %g to %g\n", all.size(), least, most);
            Expect(waits && all.size() > 10 && least >= 1 && most <= 3 && most - least > 0.5f, "its light changes twenty times a second");
            for (int i = 0; i < 5; i++)
                tick(h, one, 0.06f);
            Expect(!yes(one, u"bFlicker") && real(light, u"Brightness") == 4, "until the time is over");
            Expect(Near(counted(h, u"gadgets.used.flashlight"), 0.03f + 20 * 0.06f + 0.06f, 0.01f) && counted(h, u"gadgets.used.uvlight") == 0, "how long it shines is counted");
            SetLightType(machine, p.state, one, kUltraviolet), tick(h, one, 0.5f), SwitchLamp(machine, p.state, one, false, false), tick(h, one, 0.5f);
            Expect(Near(counted(h, u"gadgets.used.uvlight"), 0.5f), "UV light by itself");
        }

        void Surroundings_()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &light = *in(one, u"SpotLightComponent");
            has(h, one, true), GadgetOfPerson(machine, p.state, one, *p.person);
            ScriptObject& pattern = *in(*in(one, u"LF_Normal"), u"SourceMaterial");
            count(one, u"BloodHealth") = 30, tick(h, one);
            const bool clean = in(light, u"Function") == in(one, u"LF_Normal") && number(pattern, u"codeCaustics") == 0;
            count(*p.person, u"Health") = 29, tick(h, one);
            const bool bloody = in(light, u"Function") == in(one, u"LF_Blood");
            count(*p.person, u"Health") = 30, tick(h, one);
            Expect(clean && bloody && in(light, u"Function") == in(one, u"LF_Normal"), "blood on the glass of somebody who is badly hurt");

            // In water whose surface is at 100
            ScriptObject& water = thing(p, u"SHGame.SHWaterVolume", { 400, 0, 50 }, 60, 50);
            in(water, u"BrushComponent") = in(water, u"CollisionComponent");
            const auto waves = [&](float z) {
                put_at(one, { 400, 0, z }, { 0, 16384, 0 });
                tick(h, one);
                return number(pattern, u"codeCaustics");
            };
            const float deep = waves(20), less = waves(75);
            std::printf("      %g %g, %g %g\n", deep, less, number(pattern, u"codeCausticsRotX"), number(pattern, u"codeCausticsRotY"));
            Expect(deep == 1 && Near(less, 0.5f) && Near(number(pattern, u"codeCausticsRotX"), 0.25f) && Near(number(pattern, u"codeCausticsRotY"), 0), "waves in its light under water, the stronger the deeper");
            turn(*in(one, u"SmConeComponent"), u"Rotation") = { 0, -20000, 0 }, waves(20);
            const float back = number(pattern, u"codeCausticsRotX");
            Expect(Near(back, float(65536 + 16384 - 20000) / 65536 - 0, 0.01f) && waves(130) == 0 && waves(100.5f) == 0, "they move with it, and end above");
        }

        void Dazzling()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &glow = *in(one, u"GlowMaterialInstance"), &picture = *in(one, u"BillboardMesh");
            has(h, one, true), GadgetOfPerson(machine, p.state, one, *p.person), SwitchLamp(machine, p.state, one, true, false);
            yes(one, u"EnableGlow") = true, real(*p.info, u"RealTimeSeconds") = 5;
            vector(*h.mind, u"SeesFrom") = { 400, 0, 0 }; // the lamp shines along x
            tick(h, one);
            const float first = number(glow, u"Intensity");
            const Rotator to_eyes = turn(picture, u"Rotation");
            real(*p.info, u"RealTimeSeconds") = 6, tick(h, one);
            const float second = number(glow, u"Intensity"), size = real(picture, u"Scale");
            real(*p.info, u"RealTimeSeconds") = 9, tick(h, one);
            std::printf("      %g %g %g, size %g, turned %d %d\n", first, second, number(glow, u"Intensity"), size, to_eyes.pitch, to_eyes.yaw);
            Expect(Near(first, 0.9f) && Near(second, 0.45f) && Near(number(glow, u"Intensity"), 0) && Near(size, 5) && std::abs(std::abs(to_eyes.yaw) - 32768) < 3 && to_eyes.pitch == 0, "who looks into it is dazzled, for a while");
            vector(*h.mind, u"SeesFrom") = { 0, 400, 0 }, tick(h, one);
            const bool aside = number(glow, u"Intensity") == 0 && !yes(one, u"bGlowInProgress");
            vector(*h.mind, u"SeesFrom") = { 4000, 0, 0 }, tick(h, one);
            Expect(aside && Near(number(glow, u"Intensity"), 0.9f) && real(picture, u"Scale") == 10, "and again after looking away; the picture grows with the distance, but not for ever");
            yes(one, u"GlowOn") = false, tick(h, one);
            const bool off = number(glow, u"Intensity") == 0;
            yes(one, u"GlowOn") = true, in(*in(one, u"m_Mesh"), u"Owner") = nullptr, tick(h, one);
            Expect(off && number(glow, u"Intensity") == 0, "not by one that is off or lies there");
            in(*in(one, u"m_Mesh"), u"Owner") = p.person, list(*in(*in(one, u"m_Mesh"), u"SkeletalMesh"), u"Sockets").count = 1;
            Expect(fails([&] { tick(h, one); }, "place where it glows"), "a lamp without a place for that");
        }

        void Others()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &guard = thing(p, u"SHGame.SHPlayerPawn", { 300, 0, 42 }, 20, 40), &light = *in(one, u"SpotLightComponent");
            in(*in(one, u"m_Mesh"), u"Owner") = &guard, SwitchLamp(machine, p.state, one, true, false), real(light, u"Radius") = 500;
            tick(h, one);
            const bool near_by = lit(one) && !yes(one, u"bMaxDistReached");
            vector(guard, u"Location") = { 1010, 0, 0 }, tick(h, one);
            const bool gone = !lit(one) && yes(one, u"bMaxDistReached") && yes(*in(one, u"m_Mesh"), u"HiddenGame");
            tick(h, one), vector(guard, u"Location") = { 990, 0, 0 }, tick(h, one);
            Expect(near_by && gone && lit(one) && !yes(one, u"bMaxDistReached"), "somebody else's lamp is only seen from nearby");
            Expect(counted(h, u"gadgets.used.flashlight") == 0, "and is not counted");
            ScriptArray& players = list(*p.state.engine, u"GamePlayers");
            players.count = 1;
            const bool nobody = fails([&] { tick(h, one); }, "without a player");
            p.state.engine = nullptr;
            Expect(nobody && fails([&] { tick(h, one); }, "without a game"), "somebody has to look");
        }

        void Pointing()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &cone = *in(one, u"SmConeComponent");
            const auto looks = [&](int32_t yaw, float seconds = 1.0f, int32_t pitch = 0) {
                turn(*h.camera, u"Rotation") = { pitch, yaw, 0 }, tick(h, one, seconds);
                return turn(cone, u"Rotation");
            };
            has(h, one, true), turn(cone, u"Rotation") = { 1, 2, 3 };
            Expect(looks(4000) == Rotator{ 1, 2, 3 }, "a lamp in the hand points where the hand does");
            hand(h, 0).Get<ScriptObject*>(u"m_Item") = nullptr, has(h, one, false);
            const Rotator ahead = looks(1000, 0.1f, 500);
            Expect(std::abs(ahead.yaw - 1000) < 3 && std::abs(ahead.pitch - 500) < 3, "one at the belt follows the eyes");
            Expect(std::abs(looks(14000).yaw - 10012) < 3 && std::abs(looks(-14000).yaw + 10012) < 3, "as far as the body turns");
            const int32_t behind = looks(28000).yaw, behind_left = looks(-28000).yaw, edge = looks(16384).yaw;
            std::printf("      %d %d %d\n", behind, behind_left, edge);
            Expect(std::abs(behind - (32768 - 28000)) < 4 && std::abs(behind_left + (32768 - 28000)) < 4 && edge == 10012, "whoever looks back lights the way ahead");
            ScriptObject& near_mode = make(u"SHGame.CameraModeCombat");
            in(near_mode, u"NormalMode") = &make(u"Engine.Object"), in(*h.camera, u"ActiveCameraMode") = &near_mode;
            const int32_t wide = looks(14000).yaw, wider = looks(20000).yaw;
            Expect(std::abs(wide - 14000) < 3 && wider == 16383, "a near camera lets it turn farther");

            looks(0), looks(0);
            const int32_t a = looks(8000, 0.05f).yaw, b = looks(8000, 0.05f).yaw, c = looks(8000, 0.05f).yaw, d = looks(8000, 0.06f).yaw;
            std::printf("      a quick turn: %d %d %d %d\n", a, b, c, d);
            Expect(a > 1500 && a < 2500 && b > a && c > b && c < 7000 && std::abs(d - 8000) < 3 && std::abs(looks(9000, 0.01f).yaw - 9000) < 3, "a quick turn takes a moment, a slow one does not");
            in(*h.mind, u"PlayerCamera") = nullptr, vector(*p.person, u"AimDirection") = { 0, 1, 0 };
            tick(h, one, 1);
            Expect(turn(cone, u"Rotation").yaw == 10012, "without a camera it goes by the aim");
            in(*h.mind, u"PlayerCamera") = h.camera;
            more(*h.camera, u"CameraActors").Get<ScriptObject*>(u"CameraActor") = &make(u"Engine.Actor"), tick(h, one, 1);
            const bool film = turn(cone, u"Rotation") == Rotator{};
            list(*h.camera, u"CameraActors").count = 0, looks(1000), put(*h.camera, u"CameraPaths", &make(u"Engine.Object")), tick(h, one, 1);
            Expect(film && turn(cone, u"Rotation") == Rotator{}, "and in films straight ahead");
            in(*p.person, u"Controller") = nullptr, turn(cone, u"Rotation") = { 1, 2, 3 }, tick(h, one, 1);
            Expect(turn(cone, u"Rotation").yaw == 2, "nobody turns a lamp without a mind");
        }

        // The flare around it
        void Flares()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &flare = make(u"Engine.LensFlareComponent"), &pattern = make(u"Engine.LensFlare"), &a = make(u"Engine.MaterialInterface"), &b = make(u"Engine.MaterialInterface"), &post_ = post(p, 100, 0);
            const auto part = [&](const Members& one, bool on, std::initializer_list<ScriptObject*> paints) {
                one.Get<bool>(u"bIsEnabled") = on;
                ScriptArray& all = one.Get<ScriptArray>(u"LFMaterials");
                ResizeArray(one.ElementOf(u"LFMaterials"), all, int32_t(paints.size())), std::copy(paints.begin(), paints.end(), reinterpret_cast<ScriptObject**>(all.data));
            };
            FillFlare(machine, flare, false);
            const bool none = list(flare, u"Materials").count == 0;
            part(Inside(machine, pattern, u"SourceElement"), true, { &a, &b }), part(more(pattern, u"Reflections"), false, { &a }), part(more(pattern, u"Reflections"), true, { &b }), part(more(pattern, u"Reflections"), true, {});
            in(flare, u"Template") = &pattern, FillFlare(machine, flare, false);
            const auto shown = [&](int32_t i, int32_t k) {
                const ScriptArray& all = at(flare, u"Materials", i).Get<ScriptArray>(u"ElementMaterials");
                return k < all.count ? reinterpret_cast<ScriptObject**>(all.data)[k] : nullptr;
            };
            Expect(none && list(flare, u"Materials").count == 4 && shown(0, 0) == &a && shown(0, 1) == &b && !shown(1, 0) && shown(2, 0) == &b && !shown(3, 0), "a flare knows the materials of its parts that are shown");
            part(Inside(machine, pattern, u"SourceElement"), true, { &b }), FillFlare(machine, flare, false);
            const bool kept = shown(0, 0) == &a;
            FillFlare(machine, flare, true);
            Expect(kept && shown(0, 0) == &b && list(flare, u"Materials").count == 4, "it asks again only if it has to");

            real(flare, u"Scale") = 1, vector(flare, u"Scale3D") = { 1, 1, 1 };
            AttachComponent(machine, p.state, flare, &post_, ActorToWorld(machine, post_));
            const auto bounds = [&] { return Inside(machine, flare, u"Bounds"); };
            Expect(yes(flare, u"bAttached") && bounds().Get<Vector>(u"BoxExtent").x == 262144, "without a size it is everywhere");
            DetachFrom(machine, p.state, post_, flare);
            const Members room = Inside(machine, pattern, u"FixedRelativeBoundingBox");
            yes(pattern, u"bUseFixedRelativeBoundingBox") = true, room.Get<Vector>(u"Min") = { -10, -20, -30 }, room.Get<Vector>(u"Max") = { 30, 20, 30 };
            AttachComponent(machine, p.state, flare, &post_, ActorToWorld(machine, post_));
            Expect(Near(bounds().Get<Vector>(u"Origin"), { 110, 0, 42 }) && Near(bounds().Get<Vector>(u"BoxExtent"), { 20, 20, 30 }) && Near(bounds().Get<float>(u"SphereRadius"), std::sqrt(1700.0f)) && room.Get<uint8_t>(u"IsValid") == 1, "or as large as it says");
        }

        // ---- The lighter ----

        auto lighter() -> ScriptObject&
        {
            ScriptObject& one = gadget(u"SHGame.SHInventory_GadgetLighter");
            for (const auto& [part, cls] : { std::pair{ u"OmniLightComponent", u"Engine.PointLightComponent" }, { u"ParticleComponent", u"Engine.ParticleSystemComponent" }, { u"AudioComponent", u"Engine.AudioComponent" }, { u"SparkSound", u"Engine.SoundCue" }, { u"LightSound", u"Engine.SoundCue" }, { u"CloseSound", u"Engine.SoundCue" } })
                in(one, part) = &make(cls);
            vector(socket(*in(*in(one, u"m_Mesh"), u"SkeletalMesh"), u"Link01", u"Bone01"), u"RelativeScale") = { 1, 1, 1 };
            real(one, u"Brightness") = 2, real(one, u"Radius") = 150, count(one, u"LightColor") = 5, real(one, u"MaxSpeed") = 100, real(one, u"RandomFlickerRemainingTime") = 1000;
            return one;
        }
        void Flame()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lighter(), &light = *in(one, u"OmniLightComponent"), &sound = *in(one, u"AudioComponent"), &mesh = *in(one, u"m_Mesh");
            in(mesh, u"Owner") = p.person;
            ReadyGadget(machine, p.state, one);
            Expect(yes(one, u"bInitialized") && real(light, u"Brightness") == 2 && real(light, u"Radius") == 150 && count(light, u"LightColor") == 5 && in(light, u"Owner") == p.person && hangs_on(mesh, light) == u"Bone01" && hangs_on(mesh, *in(one, u"ParticleComponent")) == u"Bone01" && !IsGadgetOn(machine, one), "the parts of a lighter");
            in(mesh, u"Owner") = nullptr, real(light, u"Brightness") = 3, ReadyGadget(machine, p.state, one);
            Expect(!in(light, u"Owner") && real(light, u"Brightness") == 3, "are put together once");
            real(light, u"Brightness") = 2, has(h, one, true);

            int sparks = 0, tries = 0;
            for (; tries < 40 && !IsGadgetOn(machine, one); tries++)
            {
                UseGadget(machine, p.state, one);
                sparks += in(sound, u"SoundCue") == in(one, u"SparkSound");
            }
            Expect(IsGadgetOn(machine, one) && sparks == tries - 1 && in(sound, u"SoundCue") == in(one, u"LightSound") && yes(light, u"bEnabled"), "it does not always light");
            in(sound, u"SoundCue") = nullptr, UseGadget(machine, p.state, one);
            Expect(!in(sound, u"SoundCue"), "one that burns is left alone");
            MoveItem(machine, p.state, one, Goes::Bag);
            const bool closed = !IsGadgetOn(machine, one) && !yes(light, u"bEnabled") && in(sound, u"SoundCue") == in(one, u"CloseSound");
            MoveItem(machine, p.state, one, Goes::Hand, 0);
            Expect(closed && IsGadgetOn(machine, one) && count(one, u"m_AttachPointIndex") == 0, "it is closed in the bag and burns in the hand");
            in(sound, u"SoundCue") = nullptr, ShowItem(machine, p.state, one, false);
            const bool hidden = !IsGadgetOn(machine, one) && yes(one, u"WasFireOn") && yes(mesh, u"HiddenGame") && !in(sound, u"SoundCue");
            ShowItem(machine, p.state, one, false), ShowItem(machine, p.state, one, true);
            const bool again = IsGadgetOn(machine, one) && !yes(mesh, u"HiddenGame");
            MoveItem(machine, p.state, one, Goes::Bag), ShowItem(machine, p.state, one, false), ShowItem(machine, p.state, one, true);
            Expect(hidden && again && !IsGadgetOn(machine, one), "hidden it is out, and burns again if it did");

            // Wind
            MoveItem(machine, p.state, one, Goes::Hand, 0), yes(one, u"bOptimized") = true, yes(light, u"bEnabled") = false;
            tick(h, one, 0.5f);
            Expect(!yes(one, u"bOptimized") && yes(light, u"bEnabled") && !yes(one, u"bFlicker") && Near(counted(h, u"gadgets.used.lighter"), 0.5f), "it gives light, and how long is counted");
            vector(*p.person, u"Velocity") = { 80, 0, 0 }, tick(h, one, 0.01f);
            const bool trembles = yes(one, u"bFlicker") && Near(real(one, u"FlickerRemainingTime"), 0.5f, 0.02f) && Near(real(one, u"DimValue"), 0.1f) && count(one, u"FlickerCurrentFrequency") == 20;
            float least = 10, most = 0;
            for (int i = 0; i < 6; i++)
                tick(h, one, 0.06f), least = std::min(least, real(light, u"Brightness")), most = std::max(most, real(light, u"Brightness"));
            const bool dims = least >= 1.6f && most <= 2 && most > least;
            std::printf("      from %g to %g\n", least, most);
            for (int i = 0; i < 4; i++)
                tick(h, one, 0.06f);
            Expect(trembles && dims && !yes(one, u"bFlicker") && real(light, u"Brightness") == 2 && IsGadgetOn(machine, one), "the flame trembles when somebody starts to walk");
            vector(*p.person, u"Velocity") = { 0, 120, 0 };
            for (int i = 0; i < 3; i++)
                tick(h, one, 1.0f);
            const bool holds_on = !yes(one, u"bExtinguishOnEnd");
            tick(h, one, 0.1f);
            const bool last = yes(one, u"bExtinguishOnEnd") && yes(one, u"bFlicker") && Near(real(one, u"DimValue"), 0.3f);
            tick(h, one, 0.6f), tick(h, one, 0.6f), tick(h, one, 0.1f);
            Expect(holds_on && last && !IsGadgetOn(machine, one) && !yes(one, u"bFlicker"), "and goes out after three seconds of running");
            vector(*p.person, u"Velocity") = {}, MoveItem(machine, p.state, one, Goes::Hand, 0), real(one, u"PrevSpeed") = 0;
            tick(h, one, 0.1f);
            real(one, u"RandomFlickerRemainingTime") = 0.05f, tick(h, one, 0.1f);
            const bool not_yet = !yes(one, u"bFlicker");
            tick(h, one, 0.0f);
            Expect(not_yet && yes(one, u"bFlicker") && Near(real(one, u"DimValue"), 0.2f) && real(one, u"RandomFlickerRemainingTime") >= 2 && real(one, u"RandomFlickerRemainingTime") <= 10 && real(one, u"FlickerRemainingTime") >= 0.5f && real(one, u"FlickerRemainingTime") <= 2, "now and then it does so by itself");
            stow(h, make(u"SHGame.SHInventory_WeaponFlashlight"));
            Expect(fails([&] { tick(h, one); }, "beside a lighter"), "not beside a lamp on a weapon");
        }

        // ---- The recorder ----

        auto cue() -> ScriptObject& { return make(u"Engine.SoundCue"); }
        auto plays(ScriptObject* sound) { return sound && yes(*sound, u"bWasPlaying") && !yes(*sound, u"bFinished"); }
        auto recorder() -> ScriptObject&
        {
            ScriptObject &one = gadget(u"SHGame.SHInventory_GadgetRecorder"), &mesh = *in(one, u"m_Mesh");
            put(mesh, u"Materials", &make(u"Engine.MaterialInstanceConstant")), put(mesh, u"Materials", &paint(3)), put(mesh, u"Materials", &make(u"Engine.MaterialInterface"));
            ResizeArray(ElementOf(machine, *in(mesh, u"SkeletalMesh"), u"Materials"), list(*in(mesh, u"SkeletalMesh"), u"Materials"), 3);
            in(one, u"m_Noise") = &cue(), in(one, u"m_TurnOn") = &cue(), in(one, u"m_TurnOff") = &cue();
            return one;
        }
        auto hidden(Person& p, const char16_t* cls, float x, float reach) -> ScriptObject&
        {
            ScriptObject& one = make(cls);
            vector(one, u"Location") = { x, 0, 42.19f }, real(one, u"m_40xRadius") = reach, in(one, u"m_20xSndSecret") = &cue(), in(one, u"m_SndComp") = &make(u"SHGame.SHAudioComponent");
            const float values[3][5] = { { 0, 1, 0.8f, 0.2f, 0 }, { 0.5f, 0.9f, 0.6f, 0.4f, 0.4f }, { 1, 0.5f, 0.2f, 1, 1 } };
            for (const auto& row : values)
            {
                const Members sample = more(one, u"m_HSSDef");
                int i = 0;
                for (const char16_t* n : { u"m_DistCoef", u"m_DefaultPitch", u"m_NoisePitch", u"m_SecretPitch", u"m_SecretVolume" })
                    sample.Get<float>(n) = row[i++];
            }
            put(*p.state.entities, u"m_HiddenSounds", &one);
            return one;
        }
        void Hearing()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject& one = recorder();
            ReadyGadget(machine, p.state, one);
            ScriptObject* const small = in(one, u"m_BlinkMaterial");
            Expect(small == reinterpret_cast<ScriptObject**>(list(*in(one, u"m_Mesh"), u"Materials").data)[1] && Near(number(*small, u"Light Intensity"), 0.1f), "a recorder finds its small lamp");
            has(h, one, true), GadgetOfPerson(machine, p.state, one, *p.person);
            ScriptObject &noise = *in(one, u"m_SndCompNoise"), &secret = *in(one, u"m_SndCompSecret");
            Expect(in(noise, u"SoundCue") == in(one, u"m_Noise") && !in(secret, u"SoundCue") && in(noise, u"Owner") == p.person && yes(secret, u"bAttached") && !yes(noise, u"bAutoDestroy"), "and gets two sounds at the person");
            tick(h, one);
            Expect(!plays(&noise) && !in(one, u"m_Source") && Near(number(*small, u"Light Intensity"), 0.1f), "it is quiet where nothing is hidden");

            ScriptObject &far_one = hidden(p, u"SHGame.HiddenSoundObject", 1000, 800), &source = hidden(p, u"SHGame.HiddenSoundObject", 500, 1000);
            put(*p.state.entities, u"m_HiddenSounds", &make(u"Engine.Actor")), put(*p.state.entities, u"m_HiddenSounds", nullptr);
            real(one, u"m_TimeFromLastBlink") = 1, tick(h, one);
            ScriptObject& at_source = *in(source, u"m_SndComp");
            Expect(in(one, u"m_Source") == &source && plays(&noise) && plays(&secret) && in(secret, u"SoundCue") == in(source, u"m_20xSndSecret") && real(noise, u"AdjustVolumeTargetVolume") == 1 && real(secret, u"AdjustVolumeTargetVolume") == 0, "something hidden is near");
            Expect(number(*small, u"Light Intensity") == 9 && real(at_source, u"m_DstPitchValue") == 1 && real(at_source, u"AdjustVolumeTargetVolume") == 1, "its lamp blinks");
            for (int i = 0; i < 2; i++)
                tick(h, one, 0.06f);
            Expect(Near(number(*small, u"Light Intensity"), 0.1f), "for a moment");

            SwitchGadget(machine, p.state, one, true);
            named(*p.aims, u"NodeName") = {}, Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});

            // It is on: three quarters near, half way between two samples, and it lies ahead
            tick(h, one, 0.01f);
            Expect(IsGadgetOn(machine, one) && Near(real(one, u"m_VolumeDirCoef"), 1) && Near(real(at_source, u"m_DstPitchValue"), 0.7f) && Near(real(noise, u"m_DstPitchValue"), 0.4f) && Near(real(secret, u"m_DstPitchValue"), 0.7f) && Near(real(secret, u"AdjustVolumeTargetVolume"), 0.7f) &&
                       Near(real(noise, u"AdjustVolumeTargetVolume"), 0.3f) && Near(real(at_source, u"AdjustVolumeTargetVolume"), 0.3f),
                   "switched on it brings out what is hidden");
            const auto turned = [&](int32_t yaw_of_mesh) {
                Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, yaw_of_mesh, 0 }, {}), tick(h, one, 0.01f);
                return real(one, u"m_VolumeDirCoef");
            };
            const float half_way = turned(8192), side = turned(16384), behind = turned(32768);
            std::printf("      %g %g %g\n", half_way, side, behind);
            Expect(Near(half_way, 0.55f) && Near(side, 0.1f) && Near(behind, 0.1f), "most of all ahead");
            yes(one, u"m_AimFlipping") = true, real(one, u"m_VolumeDirCoef") = 0.5f;
            Expect(turned(0) == 0.5f, "while the aim changes sides it stays as loud");
            yes(one, u"m_AimFlipping") = false, vector(source, u"Location") = vector(*p.person, u"Location");
            Expect(fails([&] { turned(0); }, "samples on both sides"), "a sound without a sample for that");
            vector(source, u"Location") = { 100, 0, 42.19f }, turned(0);
            Expect(number(*small, u"Light Intensity") == 9, "right beside it, it blinks all the time");

            vector(source, u"Location") = { 5000, 0, 42.19f }, vector(far_one, u"Location") = { 780, 0, 42.19f }, turned(0);
            Expect(in(one, u"m_Source") == &far_one && real(at_source, u"m_DstPitchValue") == 1 && real(at_source, u"AdjustVolumeTargetVolume") == 1 && in(secret, u"SoundCue") == in(far_one, u"m_20xSndSecret"), "another one is nearer now; the first sounds as before");
            vector(far_one, u"Location") = { 5000, 0, 42.19f }, turned(0);
            Expect(!in(one, u"m_Source") && real(noise, u"FadeOutTargetVolume") == 0 && real(noise, u"FadeOutStopTime") > real(noise, u"FadeOutStartTime"), "then nothing");
            MoveItem(machine, p.state, one, Goes::Bag);
            const bool put_away = !IsGadgetOn(machine, one);
            MoveItem(machine, p.state, one, Goes::Hand, 0), UseGadget(machine, p.state, one);
            const bool used = IsGadgetOn(machine, one);
            MoveItem(machine, p.state, one, Goes::Down);
            Expect(put_away && used && !IsGadgetOn(machine, one) && !yes(noise, u"bAttached") && !yes(secret, u"bAttached") && in(one, u"m_SndCompNoise") == &noise, "it goes off in the bag and on the ground");
            hidden(p, u"SHGame.WhisperingPerson", 100, 500);
            Expect(fails([&] { tick(h, one); }, "person who hides"), "people do not hide sounds yet");
            p.state.entities = nullptr, tick(h, one);
            Expect(!in(one, u"m_Source"), "nor is anything known");
        }

        // ---- The radio ----

        auto radio() -> ScriptObject&
        {
            ScriptObject &one = gadget(u"SHGame.SHInventory_GadgetWalkieTalkie"), &mesh = *in(one, u"m_Mesh");
            put(mesh, u"Materials", &paint(3));
            in(one, u"m_Noise") = &cue(), in(one, u"m_SfxOn") = &cue(), in(one, u"m_SfxOff") = &cue();
            real(one, u"m_BlinkRadius") = 1000, real(one, u"m_NoiseRadius") = 500, real(one, u"m_NoiseVolumeMin") = 0.2f, real(one, u"m_NoiseVolumeMax") = 1;
            real(one, u"m_NoiseCutOffTimeMin") = 1, real(one, u"m_NoiseCutOffTimeMax") = 1, real(one, u"m_NoiseReplayTimeMin") = 2, real(one, u"m_NoiseReplayTimeMax") = 2, real(one, u"m_NoiseCutOffDistCoef") = -1, real(one, u"m_NoiseReplayDistCoef") = 1;
            return one;
        }
        void Crackling()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = radio(), &target = make(u"SHGame.WalkieTalkieTarget"), &guard = thing(p, u"SHGame.SHPlayerPawn", { 100, 0, 42.19f }, 20, 40);
            ReadyGadget(machine, p.state, one);
            ScriptObject& small = *in(one, u"m_BlinkMaterial");
            Expect(Near(number(small, u"Light Intensity"), 0.1f) && Near(real(one, u"m_NoiseCutOffTime"), 0.001f, 1e-6f), "a radio has a small lamp too");
            has(h, one, true), GadgetOfPerson(machine, p.state, one, *p.person);
            ScriptObject& noise = *in(one, u"m_SndCompNoise");
            GadgetOfPerson(machine, p.state, one, *p.person);
            Expect(in(one, u"m_SndCompNoise") == &noise && in(noise, u"SoundCue") == in(one, u"m_Noise") && in(one, u"m_SndCompMessage"), "and keeps its sounds");
            yes(guard, u"m_Detectable") = true, put(*p.state.entities, u"m_Pawns", &guard), put(*p.state.entities, u"m_Pawns", nullptr);
            put(*p.state.entities, u"m_WTTargets", &target), vector(target, u"Location") = { 250, 0, 42.19f }, yes(target, u"m_IsEnabled") = true;
            tick(h, one);
            const bool off = Near(number(small, u"Light Intensity"), 0.1f) && !plays(&noise);
            SwitchGadget(machine, p.state, one, true), real(one, u"m_TimeFromLastBlink") = 1, tick(h, one, 0.01f);
            Expect(off && number(small, u"Light Intensity") == 9 && plays(&noise) && Near(real(noise, u"AdjustVolumeTargetVolume"), 0.6f), "switched on it crackles beside a place that a level names");
            tick(h, one, 0.01f);
            const bool silent = real(noise, u"AdjustVolumeTargetVolume") == 0 && Near(real(one, u"m_NoiseCutOffTime"), 0.5f) && Near(real(one, u"m_NoiseReplayTime"), 1);
            tick(h, one, 0.4f);
            const bool still = real(noise, u"AdjustVolumeTargetVolume") == 0;
            tick(h, one, 0.2f);
            Expect(silent && still && Near(real(noise, u"AdjustVolumeTargetVolume"), 0.6f), "for a while, and is silent for a while");
            yes(target, u"m_IsEnabled") = false, tick(h, one, 0.01f);
            Expect(real(one, u"m_NoiseReplayTime") == 0 && real(noise, u"FadeOutTargetVolume") == 0 && real(noise, u"FadeOutStopTime") > 0, "nobody whom it does not fear makes it crackle");
            yes(target, u"m_IsEnabled") = true, vector(target, u"Location") = { 900, 0, 42.19f };
            for (int i = 0; i < 20; i++)
                tick(h, one, 0.1f);
            const bool only_blinks = real(one, u"m_NoiseCutOffTime") == 0;
            Expect(only_blinks, "farther away it only blinks");
            SwitchGadget(machine, p.state, one, false);
            Expect(!IsGadgetOn(machine, one) && !plays(&noise) && real(one, u"m_TimeFromLastBlink") > 1000 && Near(number(small, u"Light Intensity"), 0.1f), "switched off it is quiet");
            MoveItem(machine, p.state, one, Goes::Away);
            Expect(!in(one, u"m_SndCompNoise") && !in(one, u"m_SndCompMessage") && !yes(noise, u"bAttached"), "its sounds go when it does");
            SwitchGadget(machine, p.state, one, true), tick(h, one);
            Expect(IsGadgetOn(machine, one), "it also works without them");
            in(one, u"m_Owner") = nullptr, SwitchGadget(machine, p.state, one, false), tick(h, one);
            Expect(!IsGadgetOn(machine, one), "and without a person");
            ScriptObject& plain = gadget(u"SHGame.SHInventory_Gadget");
            ReadyGadget(machine, p.state, plain), UseGadget(machine, p.state, plain), tick(h, plain), GadgetOfPerson(machine, p.state, plain, *p.person);
            Expect(IsGadgetOn(machine, plain), "other gadgets are only on or off");
        }

        // Whoever draws hears of each change, once the parts are in the level
        void Telling()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = lamp(), &mesh = *in(one, u"m_Mesh"), &cone = *in(one, u"SmConeComponent"), &light = *in(one, u"SpotLightComponent"), &flare = *in(one, u"FlareComponent");
            std::vector<ScriptObject*> all{ &mesh, &cone, &light, &flare };
            const auto told = [&](auto&& change) {
                for (ScriptObject* c : all)
                    in(*c, u"Owner") = p.person, yes(*c, u"bNeedsReattach") = yes(*c, u"bNeedsUpdateTransform") = false;
                change();
                std::string who;
                for (size_t i = 0; i < all.size(); i++)
                    if (yes(*all[i], u"bNeedsReattach") || yes(*all[i], u"bNeedsUpdateTransform"))
                        who += "mclf"[i];
                return who;
            };
            const std::string ready = told([&] { ReadyGadget(machine, p.state, one); });
            has(h, one, true);
            const std::string on = told([&] { SwitchLamp(machine, p.state, one, true, false); }), again = told([&] { SwitchLamp(machine, p.state, one, true, false); }), down = told([&] { MoveItem(machine, p.state, one, Goes::Down); }), hand = told([&] { MoveItem(machine, p.state, one, Goes::Hand, 0); });
            const std::string person = told([&] { GadgetOfPerson(machine, p.state, one, *p.person); }), kind = told([&] { SetLightType(machine, p.state, one, kUltraviolet); }), bleeds = told([&] { count(one, u"BloodHealth") = 1000, tick(h, one); }), off = told([&] { SwitchLamp(machine, p.state, one, false, false); });
            std::printf("      ready %s, on %s, again %s, down %s, hand %s, person %s, kind %s, blood %s, off %s\n", ready.c_str(), on.c_str(), again.c_str(), down.c_str(), hand.c_str(), person.c_str(), kind.c_str(), bleeds.c_str(), off.c_str());
            Expect(ready.starts_with("m") && on.find('l') != on.npos && on.ends_with("f") && again.empty() && down == "f" && hand == "c" && person.ends_with("f") && kind.find('l') != kind.npos && bleeds.find('l') != bleeds.npos && off.find('l') != off.npos && off.ends_with("f"), "whoever draws a lamp hears of its changes");
            Expect(yes(flare, u"bIsActive"), "a flare that starts by itself");
            count(one, u"BloodHealth") = 0, SwitchLamp(machine, p.state, one, true, false);
            yes(one, u"bFlicker") = true, real(one, u"FlickerRemainingTime") = 0, real(light, u"Brightness") = 1, tick(h, one, 0);
            Expect(!yes(one, u"bFlicker") && real(light, u"Brightness") == 4, "after a flicker UV light is as bright as the other");

            ScriptObject &fire = lighter(), &glows = *in(fire, u"OmniLightComponent"), &flame = *in(fire, u"ParticleComponent");
            has(h, fire, true), all = { &glows };
            const std::string burns = told([&] { MoveItem(machine, p.state, fire, Goes::Hand, 0); });
            const bool effect = !yes(flame, u"bWasDeactivated");
            const std::string goes_out = told([&] { MoveItem(machine, p.state, fire, Goes::Bag); });
            Expect(burns == "m" && goes_out == "m" && effect && yes(flame, u"bWasDeactivated"), "and of the lighter's, whose flame goes on and off with it");
        }

        // Numbers in between
        void Between()
        {
            Player h = player();
            Person& p = h.p();
            ScriptObject &one = recorder(), &source = hidden(p, u"SHGame.HiddenSoundObject", 0, 1000);
            ReadyGadget(machine, p.state, one), has(h, one, true), GadgetOfPerson(machine, p.state, one, *p.person), named(*p.aims, u"NodeName") = {};
            ScriptObject &noise = *in(one, u"m_SndCompNoise"), &secret = *in(one, u"m_SndCompSecret"), &small = *in(one, u"m_BlinkMaterial");
            const auto at_distance = [&](float x, float y = 0, float z = 0) { vector(source, u"Location") = { x, y, 42.19f + z }, tick(h, one, 0.01f); };
            at_distance(948.6833f); // a tenth of the way
            Expect(Near(real(noise, u"AdjustVolumeTargetVolume"), 0.3f) && real(noise, u"m_DstPitchValue") == 1 && real(secret, u"m_DstPitchValue") == 1, "it begins softly");
            at_distance(300, 400, 500);
            Expect(real(noise, u"AdjustVolumeTargetVolume") == 1, "it is as loud as can be from a third of the way");
            real(one, u"m_TimeToBlackout") = 0, SetMaterialNumber(machine, small, name(u"Light Intensity"), 0), real(one, u"m_TimeFromLastBlink") = 0.7f, at_distance(300, 400, 500); // interval 1.5 * (1 - 0.5 / 0.98)
            const bool waits = number(small, u"Light Intensity") == 0;
            real(one, u"m_TimeFromLastBlink") = 0.74f, at_distance(300, 400, 500);
            Expect(waits && number(small, u"Light Intensity") == 9, "it blinks faster the nearer it is");
            SwitchGadget(machine, p.state, one, true), Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 5461, 5461, 0 }, {});
            at_distance(30, 40, 50);
            const Vector ahead{ std::cos(5461 * 3.14159265f / 32768) * std::cos(5461 * 3.14159265f / 32768), std::cos(5461 * 3.14159265f / 32768) * std::sin(5461 * 3.14159265f / 32768), std::sin(5461 * 3.14159265f / 32768) };
            const float along = (ahead.x * 30 + ahead.y * 40 + ahead.z * 50) / std::sqrt(5000.0f), expected = (1 - std::acos(along) / 1.5707963f) * 0.9f + 0.1f;
            std::printf("      %g, expected %g\n", real(one, u"m_VolumeDirCoef"), expected);
            Expect(Near(real(one, u"m_VolumeDirCoef"), expected) && real(noise, u"AdjustVolumeTargetVolume") >= 0.1f, "each direction counts");
            const auto turn_on = in(one, u"m_TurnOn");
            in(one, u"m_TurnOn") = nullptr, SwitchGadget(machine, p.state, one, false), in(one, u"m_TurnOn") = turn_on;
            Expect(!IsGadgetOn(machine, one), "a switch may be silent");

            // The radio measures without squares
            ScriptObject &talks = radio(), &target = make(u"SHGame.WalkieTalkieTarget");
            ReadyGadget(machine, p.state, talks), has(h, talks, true), GadgetOfPerson(machine, p.state, talks, *p.person), SwitchGadget(machine, p.state, talks, true);
            put(*p.state.entities, u"m_WTTargets", &target), yes(target, u"m_IsEnabled") = true, vector(target, u"Location") = { 300, 400, 42.19f };
            ScriptObject& lit_up = *in(talks, u"m_BlinkMaterial");
            real(talks, u"m_TimeFromLastBlink") = 0.55f, tick(h, talks, 0.001f); // interval 1.5 * (1 - 0.5 * 1.25)
            const bool dark = number(lit_up, u"Light Intensity") < 1;
            real(talks, u"m_TimeFromLastBlink") = 0.57f, tick(h, talks, 0.001f);
            Expect(dark && number(lit_up, u"Light Intensity") == 9, "a radio blinks faster the nearer something is");
            vector(target, u"Location") = { 150, 0, 42.19f };
            for (int i = 0; i < 3; i++)
                real(talks, u"m_TimeToBlackout") = 0, SetMaterialNumber(machine, lit_up, name(u"Light Intensity"), 0), tick(h, talks, 0.001f);
            Expect(number(lit_up, u"Light Intensity") == 9, "and all the time beside it");
            real(talks, u"m_NoiseCutOffTime") = 0, real(talks, u"m_NoiseReplayTime") = 0, real(talks, u"m_NoiseCutOffDistCoef") = 0, real(talks, u"m_NoiseReplayDistCoef") = 2, real(talks, u"m_NoiseCutOffTimeMin") = 3, real(talks, u"m_NoiseCutOffTimeMax") = 5, tick(h, talks, 0.001f);
            std::printf("      silent for %g, then crackles for %g\n", real(talks, u"m_NoiseCutOffTime"), real(talks, u"m_NoiseReplayTime"));
            Expect(real(talks, u"m_NoiseCutOffTime") >= 3 && real(talks, u"m_NoiseCutOffTime") <= 5 && Near(real(talks, u"m_NoiseReplayTime"), 2 * 0.7f * 2), "for how long may depend on that, or not");
        }

        // ---- What a script does with the player's lamp ----

        void Steps_()
        {
            constexpr uint32_t kStep = 0x82BFC488;
            Player h = player();
            Person& p = h.p();
            ScriptObject &op = make(u"SHGame.Step_Lamp"), &one = lamp();
            for (int32_t i = 0; i < 7; i++)
                more(op, u"InputLinks");
            more(op, u"OutputLinks"), more(op, u"OutputLinks");
            const auto runs = [&](int32_t input) {
                for (int32_t i = 0; i < 7; i++)
                    at(op, u"InputLinks", i).Get<bool>(u"bHasImpulse") = i == input;
                for (int32_t i = 0; i < 2; i++)
                    at(op, u"OutputLinks", i).Get<bool>(u"bHasImpulse") = false;
                ActivateGameStep(machine, p.state, op, kStep);
                return at(op, u"OutputLinks", 0).Get<bool>(u"bHasImpulse") ? 0 : at(op, u"OutputLinks", 1).Get<bool>(u"bHasImpulse") ? 1 : -1;
            };
            count(op, u"PlayerIndex") = -1, byte(op, u"LightType") = kBoth, real(op, u"FlickerTime") = 3, count(op, u"FlickerFrequency") = 9;
            const bool nobody = runs(0) == 1;
            put(op, u"Targets", p.person);
            const bool no_mind = fails([&] { runs(0); }, "without a controller");
            slot_of(op, u"Targets") = h.mind;
            const bool no_lamp = runs(2) == 1;
            has(h, one, false);
            Expect(nobody && no_mind && no_lamp && runs(6) == 1, "a script asks for the player's lamp");
            const bool not_on = runs(2) == 0 && !lit(one);
            yes(op, u"bForceSwitchOn") = true;
            Expect(not_on && runs(2) == 0 && lit(one) && runs(6) == 0, "and switches it on");
            const bool flickers = runs(0) == 0 && yes(one, u"bFlicker") && real(one, u"FlickerRemainingTime") == 3 && count(one, u"FlickerCurrentFrequency") == 9;
            Expect(flickers && runs(1) == 0 && !yes(one, u"bFlicker"), "lets it flicker and stops that");
            yes(op, u"bForceSwitchOn") = false;
            const bool off = runs(3) == 0 && !lit(one);
            Expect(off && runs(2) == 0 && lit(one), "off, and back to how it was");
            byte(op, u"LightType") = kOnlyUltraviolet;
            const bool plain_now = runs(6) == 1;
            SetLightType(machine, p.state, one, kUltraviolet);
            const bool ultraviolet_now = runs(6) == 0;
            byte(op, u"LightType") = kOnlyPlain;
            Expect(plain_now && ultraviolet_now && runs(6) == 1, "it can ask for one kind of light");
            byte(one, u"LightType") = kOnlyUltraviolet;
            const bool no_plain = runs(3) == 1 && lit(one);
            byte(one, u"LightType") = kOnlyPlain, byte(op, u"LightType") = kOnlyUltraviolet;
            Expect(no_plain && runs(3) == 1 && lit(one), "which the lamp has to have");
            byte(op, u"LightType") = kBoth;
            Expect(runs(4) == 0 && runs(5) == 0, "one in the bag is not dropped");
            Expect(!ActivateGameStep(machine, p.state, op, 0x82000000), "other steps are others'");
        }

        void Run() { PuttingTogether(), Kinds(), Switching(), Flickering(), Surroundings_(), Dazzling(), Others(), Pointing(), Flares(), Flame(), Hearing(), Crackling(), Telling(), Between(), Steps_(); }
    };
}

int main() { return RunTest<Gadgets>(); }
