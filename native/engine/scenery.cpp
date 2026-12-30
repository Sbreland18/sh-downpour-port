#include "scenery.h"

#include "books.h"
#include "character_parts.h"
#include "components.h"
#include "frame.h"
#include "gadgets.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "light_environments.h"
#include "notices.h"
#include "player_camera.h"
#include "scalar_math.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr int32_t kMeshes = 3;                                        // Components
        constexpr uint8_t kNoMesh = 3;                                        // GuiScenery.CurrentAction.ComponentID when nothing is done
        enum Fade : uint8_t { kNoFade, kDarker, kDark, kLighter };            // FadeState
        constexpr const char16_t *kShow = u"ActionShow", *kHide = u"ActionHide";
        constexpr uint32_t kBlack = 0;

        ScriptObject* OuterOf(ScriptMachine& m, ScriptObject& o) { return Field<ScriptObject*>(m, o, u"Outer"); }

        ScriptObject*& MeshAt(ScriptMachine& m, ScriptObject& scenery, int32_t i) { return (&Field<ScriptObject*>(m, scenery, u"Components"))[i]; }
        template <typename Use> void EachMesh(ScriptMachine& m, ScriptObject& scenery, const Use& use)
        {
            for (int32_t i = 0; i < kMeshes; i++)
                if (ScriptObject* const mesh = m.Use(MeshAt(m, scenery, i)))
                    use(*mesh);
        }
        void ShowMesh(ScriptMachine& m, EngineState& state, ScriptObject& scenery, int32_t i, bool shown)
        {
            ScriptObject* const mesh = m.Use(MeshAt(m, scenery, i));
            Hide(m, state, mesh ? *mesh : throw ScriptError("a scenery without its mesh"), !shown);
        }
        void CheckMesh(uint8_t i)
        {
            if (i >= kMeshes)
                throw ScriptError("a mesh that no scenery has");
        }

        bool Flag(ScriptMachine& m, ScriptObject& scenery, const char16_t* name) { return Field<bool>(m, scenery, name); }
        ScriptName Animation(ScriptMachine& m, ScriptObject& scenery, const char16_t* action) { return Inside(m, scenery, action).Get<ScriptName>(u"AnimName"); }
        ScriptName Now(ScriptMachine& m, ScriptObject& scenery) { return Animation(m, scenery, u"CurrentAction"); }

        ScriptObject* PlayerOf(ScriptMachine& m, ScriptObject* person, const char16_t* kind) { return person ? As(m, Field<ScriptObject*>(m, *person, u"Controller"), kind) : nullptr; }

        // 82AB9460: how the camera looks while it is shown, if it does
        ScriptObject* ItsMode(ScriptMachine& m, ScriptObject* holder)
        {
            ScriptObject* const player = PlayerOf(m, holder, u"Engine.PlayerController");
            ScriptObject* const camera = player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera") : nullptr;
            ScriptObject* const mode = camera ? m.Use(ActiveMode(m, *camera)) : nullptr;
            return mode && mode->type->id == m.Program().Find(u"SHGame.CameraModeFixedEye") ? mode : nullptr;
        }

        // 82ABA0F0
        bool LampIsOn(ScriptMachine& m, ScriptObject* holder)
        {
            if (!holder)
                return false;
            bool in_hand = false;
            if (ScriptObject* const lamp = LampOf(m, *holder, in_hand))
                return IsGadgetOn(m, *lamp);
            if (HasLampOnWeapon(m, *holder))
                throw NotWritten("a lamp on a weapon");
            return false;
        }

        // 82AB9EC8: the light of its own is the one around the holder, and somewhat brighter
        void LightUp(ScriptMachine& m, EngineState& state, ScriptObject& scenery, bool on, bool anyway)
        {
            if (!Flag(m, scenery, u"bUseDynamicLightEnvironment"))
                return;
            ScriptObject* const holder = HolderOf(m, state, scenery);
            ScriptObject* const light = holder ? m.Use(Field<ScriptObject*>(m, scenery, u"LightEnvironment")) : nullptr;
            ScriptObject* const around = holder ? m.Use(Field<ScriptObject*>(m, *holder, u"LightEnvironment")) : nullptr;
            if (!holder || light == around)
                return;
            if (!light || !around)
                throw ScriptError("a scenery without light");
            if (!anyway && Field<bool>(m, *light, u"bEnabled") == on)
                return;
            float more = Field<float>(m, scenery, u"AmbientLightCoefficient");
            if (Flag(m, scenery, u"bAffectByFlashlight"))
            {
                const bool lamp = Field<bool>(m, scenery, u"bFlashlightEnabled") = LampIsOn(m, holder);
                if (on && lamp)
                    more = 0.5f;
            }
            SwitchLight(m, state, *light, true);
            using Colour = std::array<float, 4>;
            Colour& glow = Field<Colour>(m, *light, u"AmbientGlow") = Field<Colour>(m, *around, u"AmbientGlow");
            for (int i = 0; i < 3; i++)
                glow[i] += more;
            if (Surroundings* const all = state.surroundings.contains(light) ? &state.surroundings.at(light) : nullptr)
                all->first = true;
        }

        // 82AB9DB8
        void TakeLight(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
        {
            if (!Flag(m, scenery, u"bUseDynamicLightEnvironment"))
                return EachMesh(m, scenery, [&](ScriptObject& mesh) { // no light of the level shines on them
                    const Members channels = Inside(m, mesh, u"LightingChannels");
                    for (const ObjectVariable& v : channels.Type().variables)
                        if (v.name != m.NameFrom(u"bInitialized"))
                            *reinterpret_cast<bool*>(channels.Data() + v.offset) = false;
                    MarkComponent(m, state, mesh, Change::Everything);
                });
            ScriptObject* const holder = HolderOf(m, state, scenery);
            if (!holder)
                return;
            ScriptObject*& light = Field<ScriptObject*>(m, scenery, u"LightEnvironment");
            ScriptObject* const around = m.Use(Field<ScriptObject*>(m, *holder, u"LightEnvironment"));
            if (light)
                AttachToActor(m, state, *holder, m.Use(light));
            else
                light = around;
            EachMesh(m, scenery, [&](ScriptObject& mesh) {
                SetLightEnvironment(m, state, mesh, light);
                if (!light || !around)
                    throw ScriptError("a scenery without light");
                if (light != around)
                    RemoveQuickly(m, *around, u"AffectedComponents", mesh);
                Append(m, *light, u"AffectedComponents", &mesh);
            });
            LightUp(m, state, scenery, true, true);
        }

        // 82ABA010: the first material looks wet in the other world
        void Wet(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
        {
            ScriptObject* const mesh = Flag(m, scenery, u"bUseWaterEffectOnMaterial") ? m.Use(MeshAt(m, scenery, 0)) : nullptr;
            ScriptObject* const shape = mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")) : nullptr;
            const ScriptArray* const all = shape ? &Field<ScriptArray>(m, *shape, u"Materials") : nullptr;
            ScriptObject* const material = all && all->count > 0 ? As(m, At(*all, 0), u"Engine.MaterialInstanceConstant") : nullptr;
            if (!material)
                return;
            ScriptObject* const game = GameOf(m, state); // 82B931D0
            const bool other_world = game && Inside(m, *m.Use(Field<ScriptObject*>(m, *game, u"WorldState")), u"WorldType").Get<uint8_t>(u"Current") == 1;
            SetMaterialNumber(m, *material, m.NameFrom(u"WaterAlpha"), other_world ? 0.5f : 0.0f);
        }

        // 82AB9538: the holder's other meshes are not seen while it is shown
        void HideHolder(ScriptMachine& m, EngineState& state, ScriptObject& scenery, bool hidden)
        {
            ScriptObject* const holder = HolderOf(m, state, scenery);
            if (!holder)
                return;
            const auto name = [&](ScriptObject& o) { return m.NameFrom(m.NameOf(&o)); };
            auto& were = state.books.hidden; // by name
            const ScriptArray& all = Field<ScriptArray>(m, *holder, u"Components");
            std::vector<ScriptName> own;
            EachMesh(m, scenery, [&](ScriptObject& mesh) { own.push_back(name(mesh)); });
            if (hidden)
                were.clear();
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject* const mesh = As(m, At(all, i), u"Engine.SkeletalMeshComponent");
                if (!mesh)
                    continue;
                if (!hidden)
                {
                    if (std::ranges::find(were, name(*mesh)) != were.end())
                        Hide(m, state, *mesh, false);
                }
                else if (!Field<bool>(m, *mesh, u"HiddenGame") && std::ranges::find(own, name(*mesh)) == own.end())
                    Hide(m, state, *mesh, true), were.push_back(name(*mesh));
            }
            if (!hidden)
                were.clear();
            ScriptObject* const fades = m.Use(Field<ScriptObject*>(m, *holder, u"DitherEffect"));
            m.Tell(fades ? *fades : throw ScriptError("a player who does not fade"), u"SetEnabled", !hidden, 1.0f);
        }

        bool IsUsers(ScriptMachine& m, EngineState& state, ScriptObject& camera, const ScriptObject& player) { return ViewOf(m, state, camera) == &player; }

        // 82ABA560: the camera goes to its place in front of the scenery, or back to how it looked before
        void MoveCamera(ScriptMachine& m, EngineState& state, ScriptObject& scenery, ScriptObject& player)
        {
            ScriptObject* const camera = As(m, Field<ScriptObject*>(m, player, u"PlayerCamera"), u"SHGame.SHPlayerCamera");
            if (!camera)
                return;
            const DefinitionId fixed = m.Program().Find(u"SHGame.CameraModeFixedEye");
            ScriptObject*& before = Field<ScriptObject*>(m, scenery, u"OldCameraMode");
            float &its_time = Field<float>(m, scenery, u"OldCameraModeBlendTime1"), &fixed_time = Field<float>(m, scenery, u"OldCameraModeBlendTime2");
            const auto time_of = [&](ScriptObject& mode) -> float& { return Field<float>(m, *m.Use(&mode), u"BlendTime"); };
            const ScriptName now = Now(m, scenery);
            if (now == Animation(m, scenery, kShow))
            {
                if (before)
                    return m.Warn("a scenery that has the camera already");
                before = ActiveMode(m, *camera);
                if (before && !IsUsers(m, state, *camera, player))
                    its_time = std::exchange(time_of(*before), 0.0f);
                Inside(m, scenery, u"ZoomInfo").Get<bool>(u"bZoomed") = false;
                Inside(m, scenery, u"PanInfo").Get<std::array<float, 2>>(u"CurrPan") = {};
                SetMode(m, state, *camera, Persons::ClassObject(m, fixed), 0.0f);
                ScriptObject* const mode = m.Use(ActiveMode(m, *camera));
                if (!mode)
                    return;
                Field<Vector>(m, *mode, u"PivotLocation") = Field<Vector>(m, scenery, u"PivotLocation");
                const float first = Field<float>(m, scenery, u"FOV1"), second = Field<float>(m, scenery, u"FOV2");
                Field<float>(m, *mode, u"FOV") = first - second >= 0.0f ? first : second;
                if (!IsUsers(m, state, *camera, player))
                    fixed_time = std::exchange(time_of(*mode), 0.0f);
            }
            else if (now == Animation(m, scenery, kHide))
            {
                if (!before)
                    return m.Warn("a scenery that does not have the camera");
                if (!(fixed_time < 0.0f))
                {
                    if (ScriptObject* const mode = m.Use(ActiveMode(m, *camera)); mode && mode->type->id == fixed)
                        time_of(*mode) = fixed_time;
                    fixed_time = -1.0f;
                }
                SetMode(m, state, *camera, Persons::ClassObject(m, m.Use(before)->type->id), 1e-8f);
                if (!(its_time < 0.0f))
                    time_of(*before) = std::exchange(its_time, -1.0f);
                before = nullptr;
                m.Tell(scenery, u"UnfreezeCamera", &player);
            }
        }

        void FadeScreen(ScriptMachine& m, ScriptObject& player, bool on, uint32_t colour, std::array<float, 2> strength, float seconds)
        {
            const ScriptFunction* const f = m.FindFunction(player, m.NameFrom(u"ClientSetCameraFade"));
            m.Event(player, f ? *f : throw ScriptError("a player whose screen cannot get dark"), [&](std::byte* block) {
                const auto at = [&](size_t i) { return block + f->parameters.at(i)->offset; };
                *reinterpret_cast<bool*>(at(0)) = on;
                std::memcpy(at(1), &colour, sizeof(colour));
                std::memcpy(at(2), strength.data(), sizeof(strength));
                *reinterpret_cast<float*>(at(3)) = seconds;
            });
        }

        // 82ABA190: the screen gets dark; then the camera and all that is seen change places; and light again
        void GoOnFading(ScriptMachine& m, EngineState& state, ScriptObject& scenery, float seconds)
        {
            ScriptObject* const holder = HolderOf(m, state, scenery);
            ScriptObject* const player = PlayerOf(m, holder, u"SHGame.SHPlayerController");
            if (!player)
                return;
            if (ScriptObject* const camera = m.Use(Field<ScriptObject*>(m, *player, u"PlayerCamera")); camera && state.world && WorldWaits(m, state))
            {
                TickActor(m, state, *camera, seconds);
                m.Tell(*camera, u"UpdateCamera", seconds);
            }
            uint8_t& fade = Field<uint8_t>(m, scenery, u"FadeState");
            float& left = Field<float>(m, scenery, u"FadeTimeRemaining");
            if (fade == kNoFade)
            {
                if (Flag(m, scenery, u"bCameraLocked") && !Flag(m, scenery, u"bVisible"))
                    m.Tell(scenery, u"UnfreezeCamera", player);
                left = 0.0f;
                return;
            }
            const float then = left - seconds;
            left = -then >= 0.0f ? 0.0f : then;
            if (left > 0.0f)
                return;
            left = Field<float>(m, scenery, u"FadeTime") * 0.5f;
            const bool fades = Flag(m, scenery, u"bUseFade");
            uint32_t colour = 0;
            static_assert(sizeof(colour) == 4);
            std::memcpy(&colour, Inside(m, scenery, u"FadeColor").Data(), sizeof(colour));
            switch (fade)
            {
            case kDarker:
                m.Tell(scenery, u"FreezeCamera", player);
                if (fades)
                    FadeScreen(m, *player, true, colour, { 0.0f, 1.0f }, left);
                fade = kDark;
                break;
            case kDark:
            {
                const ScriptName now = Now(m, scenery);
                const bool shows = now == Animation(m, scenery, kShow), hides = !shows && now == Animation(m, scenery, kHide);
                if (shows || hides)
                    HideHolder(m, state, scenery, shows);
                if (Field<uint8_t>(m, scenery, u"MeshVisibility") == 1 && (shows || hides))
                    ShowMesh(m, state, scenery, 0, shows);
                MoveCamera(m, state, scenery, *player);
                if (fades)
                    FadeScreen(m, *player, true, colour, { 1.0f, 0.0f }, left);
                fade = kLighter;
                break;
            }
            case kLighter:
                if (fades)
                    FadeScreen(m, *player, false, kBlack, {}, 0.0f);
                fade = kNoFade;
                break;
            default: break;
            }
        }

        // 82ABAEE8: the camera follows what the player wants to see within half a second
        void GoOnPanning(ScriptMachine& m, EngineState& state, ScriptObject& scenery, float seconds)
        {
            ScriptObject* const mode = ItsMode(m, HolderOf(m, state, scenery));
            if (!mode)
                return;
            const Members most = Inside(m, scenery, u"PanMaxOffset"), wanted = Inside(m, scenery, u"PanInfo").Inside(u"CurrPan");
            for (const auto& [pan, side] : { std::pair{ u"PanY", u"X" }, { u"PanZ", u"Y" } })
            {
                float& now = Field<float>(m, *mode, pan);
                const float way = wanted.Get<float>(side) - now, takes = std::fabs(way) / most.Get<float>(side) * 0.5f;
                now = MulAdd(way, seconds < takes ? seconds / takes : 1.0f, now);
            }
        }

        void GoOnZooming(ScriptMachine& m, EngineState& state, ScriptObject& scenery, float seconds)
        {
            const Members zoom = Inside(m, scenery, u"ZoomInfo");
            float& left = zoom.Get<float>(u"Time");
            ScriptObject* const mode = left > 0.0f && seconds > 0.0f ? ItsMode(m, HolderOf(m, state, scenery)) : nullptr;
            if (!mode)
                return;
            float& angle = Field<float>(m, *mode, u"FOV");
            left -= seconds;
            if (!(left > 0.0f))
            {
                angle = zoom.Get<float>(u"NextFOV"), left = 0.0f;
                return;
            }
            constexpr float kThousandths = 1000.0f;
            const float part = (zoom.Get<float>(u"NextFOV") - zoom.Get<float>(u"PrevFOV")) / (Field<float>(m, scenery, u"FOVTransitionTime") * kThousandths);
            angle = MulAdd(part, seconds * kThousandths, angle);
        }

        // 82ABB660: while the game waits nobody else moves the meshes
        void MoveMeshes(ScriptMachine& m, EngineState& state, ScriptObject& scenery, float seconds)
        {
            if (!state.world || !WorldWaits(m, state))
                return;
            for (int32_t i = 0; i < kMeshes; i++)
            {
                ScriptObject* const mesh = m.Use(MeshAt(m, scenery, i));
                if (!mesh || (i != 0 && Field<bool>(m, *mesh, u"HiddenGame")))
                    continue;
                if (Field<bool>(m, *mesh, u"bAttached"))
                    TickComponent(m, state, *mesh, seconds);
                if (Field<bool>(m, *mesh, u"bAttached"))
                    MoveComponent(m, state, *mesh);
                MarkComponent(m, state, *mesh, Change::Everything);
            }
        }

        // 82AED998: the pictures over the screen that go on; those that only fade away are gone at once
        void ShowAllClouds(ScriptMachine& m, EngineState& state, bool shown)
        {
            ScriptObject* const player = FirstPlayer(m, state);
            if (!player)
                return;
            ScriptObject* const clouds = m.Use(Field<ScriptObject*>(m, *player, u"OnScreenTextManager"));
            ShowClouds(m, state, clouds ? *clouds : throw ScriptError("a player without texts over the screen"), shown);
        }

        void KeepSounds(ScriptMachine& m, EngineState& state, bool on) // 82ABB730: what is heard now goes on while the game waits
        {
            auto& were = state.books.sounds;
            for (ScriptObject* const sound : state.heard)
            {
                const ScriptName name = m.NameFrom(m.NameOf(sound));
                bool& goes_on = Field<bool>(m, *sound, u"bIsUISound");
                if (on)
                    were[name] = std::exchange(goes_on, true);
                else if (const auto was = were.find(name); was != were.end())
                    goes_on = was->second;
            }
            if (!on)
                were.clear();
        }

        std::vector<Members> Waiting(ScriptMachine& m, ScriptObject& scenery)
        {
            const ScriptArray& all = Field<ScriptArray>(m, scenery, u"PendingActions");
            std::vector<Members> out;
            for (int32_t i = 0; i < all.count; i++)
                out.push_back(InList(m, scenery, u"PendingActions", all, i));
            return out;
        }
        int32_t& PageOf(const Members& action) { return *reinterpret_cast<int32_t*>(action.Inside(u"UserData").Data()); }

        bool IsBook(ScriptMachine& m, ScriptObject& scenery) { return Is(m, scenery, u"SHGame.GuiScenery_Book"); }

        // 82AB9C00
        bool IsPossible(ScriptMachine& m, ScriptObject& scenery, const Members& wanted)
        {
            const Members action = wanted.Inside(u"Action");
            if (action.Get<ScriptName>(u"AnimName") == Now(m, scenery))
                return false;
            ScriptObject* const judge = m.Use(wanted.Get<ScriptObject*>(u"Validator"));
            const ScriptName function = wanted.Get<ScriptName>(u"Function");
            if (!judge || function == ScriptName{})
                return true;
            const ScriptFunction* const f = m.FindFunction(*judge, function);
            if (!f)
                return m.Warn("a scenery's action that nobody judges"), false;
            if (f->parameters.size() < 2 || !f->result || f->result->type != VariableType::Bool || !f->parameters[1]->structure || f->parameters[1]->structure->size != action.Type().size)
                throw ScriptError("a judge of a scenery's actions with other parameters");
            alignas(16) std::byte block[256]{};
            if (f->type->size > sizeof(block))
                throw ScriptError("a judge of a scenery's actions with other parameters");
            *reinterpret_cast<ScriptObject**>(block + f->parameters[0]->offset) = &scenery;
            CopyValue(*f->parameters[1], block + f->parameters[1]->offset, action.Data());
            bool answer = false;
            m.Call(*judge, *f, block, reinterpret_cast<std::byte*>(&answer));
            return answer;
        }

        // 82AB9A88: the next that waits, if nothing is done now
        void DoNext(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
        {
            ScriptArray& all = Field<ScriptArray>(m, scenery, u"PendingActions");
            if (Now(m, scenery) != ScriptName{} || !all.count)
                return;
            const Members first = InList(m, scenery, u"PendingActions", all, 0), action = first.Inside(u"Action");
            int32_t page = PageOf(action);
            if (IsBook(m, scenery) && !PagesAreFree(state, page)) // function 328
                return;
            const bool possible = IsPossible(m, scenery, first);
            const ScriptName animation = action.Get<ScriptName>(u"AnimName");
            ScriptObject* const sound = m.Use(action.Get<ScriptObject*>(u"SoundCue"));
            const uint8_t mesh = first.Get<uint8_t>(u"ComponentID");
            RemoveFromArray(ElementOf(m, scenery, u"PendingActions"), all, 0, 1);
            if (!possible)
                return DropPageAction(state, page);
            if (IsBook(m, scenery) && !page && animation == Animation(m, scenery, kHide)) // function 332
                page = NewPageAction(state, PageAction::Kind::Hide);
            m.Tell(scenery, u"PlayAnim", animation, mesh);
            const Members now = Inside(m, scenery, u"CurrentAction");
            if (sound && HolderOf(m, state, scenery))
                now.Get<ScriptObject*>(u"SoundCue") = sound, PlayInterfaceSound(m, state, sound);
            PageOf(now) = page;
        }

        // 82ABB3D0
        void IsHidden(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
        {
            ScriptObject*& screen = Field<ScriptObject*>(m, scenery, u"Screen");
            if (screen)
                ShowAllClouds(m, state, true);
            if (Field<uint8_t>(m, scenery, u"MeshVisibility") == 0)
                ShowMesh(m, state, scenery, 0, false);
            LightUp(m, state, scenery, false, false);
            if (ScriptObject* const client = screen ? As(m, Field<ScriptObject*>(m, *m.Use(screen), u"Client"), u"SHGame.GuiClientScenery") : nullptr)
                Field<ScriptObject*>(m, *client, u"Scenery") = nullptr;
            if (ScriptObject* const screens = ScreensOfPlayer(m, state))
            {
                CloseScreen(m, state, *screens, screen, true);
                TickScreens(m, state, *screens, 0.0f);
                screen = nullptr;
            }
            Field<bool>(m, scenery, u"bVisible") = false;
            KeepSounds(m, state, false);
            if (ScriptObject* const book = IsBook(m, scenery) ? m.Use(Field<ScriptObject*>(m, scenery, u"Book")) : nullptr) // function 364
                CleanBook(m, state, *book, 0);
        }

        // What it did is over
        void IsDone(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
        {
            const ScriptName now = Now(m, scenery);
            if (now == Animation(m, scenery, kHide) && now != Animation(m, scenery, kShow))
                IsHidden(m, state, scenery);
            if (Now(m, scenery) != ScriptName{})
            {
                if (ScriptObject* const screens = ScreensOfPlayer(m, state))
                    SceneryActs(m, *screens, false);
                m.Tell(scenery, u"StopAnim");
                const Members was = Inside(m, scenery, u"CurrentAction");
                was.Get<ScriptObject*>(u"SoundCue") = nullptr, was.Get<uint8_t>(u"ComponentID") = kNoMesh, was.Get<ScriptName>(u"AnimName") = {};
                DropPageAction(state, std::exchange(PageOf(was), 0));
                if (ScriptObject* const screen = As(m, Field<ScriptObject*>(m, scenery, u"Screen"), u"SHGame.GuiScreen_Book"))
                    if (ScriptObject* const book = m.Use(Field<ScriptObject*>(m, *screen, u"Book")))
                        UpdateBookFilm(m, state, *book);
            }
            DoNext(m, state, scenery);
        }
    }

    ScriptObject* ScreensOfPlayer(ScriptMachine& m, EngineState& state)
    {
        ScriptObject* const player = FirstPlayer(m, state);
        return player ? As(m, ScreensOf(m, *player), u"SHGame.GuiManagerSH") : nullptr;
    }

    void SetPageAction(ScriptMachine& m, ScriptObject& scenery, int32_t page) { PageOf(Inside(m, scenery, u"CurrentAction")) = page; }

    ScriptObject* HolderOf(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
    {
        const auto held_by = [&](ScriptObject* player) { return As(m, player ? Field<ScriptObject*>(m, *player, u"Pawn") : nullptr, u"SHGame.SHPlayerPawn"); };
        if (ScriptObject* const screen = m.Use(Field<ScriptObject*>(m, scenery, u"Screen")))
        {
            ScriptObject* const manager = As(m, OuterOf(m, *screen), u"OurGameGFx.OurGFxGuiManager");
            ScriptObject* const user = manager ? m.Use(Field<ScriptObject*>(m, *manager, u"LocalPlayer")) : nullptr;
            return held_by(user ? As(m, Field<ScriptObject*>(m, *user, u"Actor"), u"Engine.PlayerController") : nullptr);
        }
        for (ScriptObject* in = OuterOf(m, scenery); in; in = m.Use(in)->type ? OuterOf(m, *in) : nullptr) // 82AB93C8
            if (ScriptObject* const person = As(m, in, u"SHGame.SHPlayerPawn"))
                return person;
        return held_by(FirstPlayer(m, state));
    }

    bool SceneryIsReady(ScriptMachine& m, ScriptObject& scenery) { return Flag(m, scenery, u"bInitialized") && MeshAt(m, scenery, 0); }

    bool StartScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
    {
        if (SceneryIsReady(m, scenery))
            return true;
        ScriptObject* const holder = HolderOf(m, state, scenery);
        if (!holder)
            return false;
        if (!MeshAt(m, scenery, 0))
            return m.Warn("a book without meshes"), false;
        EachMesh(m, scenery, [&](ScriptObject& mesh) { // function 316, 82ABB4F8
            AttachToActor(m, state, *holder, &mesh);
            Hide(m, state, mesh, true);
        });
        TakeLight(m, state, scenery);
        LightUp(m, state, scenery, true, true);
        return Field<bool>(m, scenery, u"bInitialized") = true;
    }

    void EndScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
    {
        ScriptObject* const holder = SceneryIsReady(m, scenery) ? HolderOf(m, state, scenery) : nullptr;
        if (!holder)
            return;
        if (Flag(m, scenery, u"bUseDynamicLightEnvironment"))
        {
            if (ScriptObject* const light = m.Use(Field<ScriptObject*>(m, scenery, u"LightEnvironment")); light != Field<ScriptObject*>(m, *holder, u"LightEnvironment") && light)
                DetachFrom(m, state, *holder, *light);
            EachMesh(m, scenery, [&](ScriptObject& mesh) { SetLightEnvironment(m, state, mesh, nullptr); });
        }
        EachMesh(m, scenery, [&](ScriptObject& mesh) { // function 320, 82ABB560
            if (!IsLeaving(m, mesh))
                Hide(m, state, mesh, true);
            if (!IsLeaving(m, *holder))
                DetachFrom(m, state, *holder, mesh);
        });
        Field<bool>(m, scenery, u"bInitialized") = false;
    }

    void AddSceneryAction(ScriptMachine& m, ScriptObject& scenery, const char16_t* action, uint8_t mesh, ScriptObject* validator, int32_t page)
    {
        ScriptArray& all = Field<ScriptArray>(m, scenery, u"PendingActions");
        InsertInArray(ElementOf(m, scenery, u"PendingActions"), all, all.count, 1);
        const Members one = InList(m, scenery, u"PendingActions", all, all.count - 1), to = one.Inside(u"Action"), from = Inside(m, scenery, action);
        to.Get<ScriptName>(u"AnimName") = from.Get<ScriptName>(u"AnimName"), to.Get<ScriptObject*>(u"SoundCue") = from.Get<ScriptObject*>(u"SoundCue");
        PageOf(to) = page;
        one.Get<uint8_t>(u"ComponentID") = mesh;
        if (validator)
            one.Get<ScriptObject*>(u"Validator") = validator, one.Get<ScriptName>(u"Function") = m.NameFrom(u"ValidateAction");
    }

    void DoSceneryAction(ScriptMachine& m, EngineState& state, ScriptObject& scenery, const char16_t* action, uint8_t mesh, int32_t page)
    {
        for (const Members& one : Waiting(m, scenery))
            DropPageAction(state, PageOf(one.Inside(u"Action")));
        ScriptArray& all = Field<ScriptArray>(m, scenery, u"PendingActions");
        RemoveFromArray(ElementOf(m, scenery, u"PendingActions"), all, 0, all.count);
        AddSceneryAction(m, scenery, action, mesh, nullptr, page);
        DoNext(m, state, scenery);
    }

    bool ShowScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
    {
        if (Flag(m, scenery, u"bVisible"))
            return true;
        if (!SceneryIsReady(m, scenery) || Animation(m, scenery, kShow) == ScriptName{} || Animation(m, scenery, kHide) == ScriptName{} || Now(m, scenery) != ScriptName{})
            return false;
        ScriptObject*& screen = Field<ScriptObject*>(m, scenery, u"Screen");
        if (ScriptObject* const screens = ScreensOfPlayer(m, state))
        {
            screen = OpenScreen(m, state, *screens, Field<ScriptObject*>(m, scenery, u"ScreenTemplate"), &scenery);
            if (!screen)
                return false;
            if (ScriptObject* const client = As(m, Field<ScriptObject*>(m, *m.Use(screen), u"Client"), u"SHGame.GuiClientScenery"))
                Field<ScriptObject*>(m, *client, u"Scenery") = &scenery;
        }
        DoSceneryAction(m, state, scenery, kShow, 0);
        LightUp(m, state, scenery, true, false);
        Wet(m, state, scenery);
        if (Field<uint8_t>(m, scenery, u"MeshVisibility") == 0)
            ShowMesh(m, state, scenery, 0, true);
        if (Field<uint8_t>(m, scenery, u"FadeStart") == 0)
            Field<uint8_t>(m, scenery, u"FadeState") = kDarker;
        KeepSounds(m, state, true);
        if (screen)
            ShowAllClouds(m, state, false);
        Field<bool>(m, scenery, u"bVisible") = true, Field<bool>(m, scenery, u"bPendingHide") = false;
        return true;
    }

    void HideScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery)
    {
        if (!SceneryIsReady(m, scenery) || !Flag(m, scenery, u"bVisible"))
            return;
        if (Now(m, scenery) != ScriptName{})
        {
            Field<bool>(m, scenery, u"bPendingHide") = true;
            return;
        }
        if (IsBook(m, scenery) && !state.books.actions.empty()) // function 360
            return;
        DoSceneryAction(m, state, scenery, kHide, 0);
        if (Field<uint8_t>(m, scenery, u"FadeStart") == 0)
            Field<uint8_t>(m, scenery, u"FadeState") = kDarker;
        for (const int32_t i : { 2, 1 })
            if (ScriptObject* const mesh = m.Use(MeshAt(m, scenery, i)))
                Hide(m, state, *mesh, true);
    }

    void TickScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery, float seconds)
    {
        if (!SceneryIsReady(m, scenery))
            return;
        if (!Flag(m, scenery, u"bVisible") && Now(m, scenery) == ScriptName{})
        {
            if (Flag(m, scenery, u"bUseDynamicLightEnvironment"))
                if (ScriptObject* const light = m.Use(Field<ScriptObject*>(m, scenery, u"LightEnvironment")); Field<bool>(m, light ? *light : throw ScriptError("a scenery without light"), u"bNeedsReattach"))
                    LightUp(m, state, scenery, false, false);
            return;
        }
        if (Now(m, scenery) == ScriptName{} && Flag(m, scenery, u"bPendingHide"))
        {
            Field<bool>(m, scenery, u"bPendingHide") = false;
            return HideScenery(m, state, scenery);
        }
        MoveMeshes(m, state, scenery, seconds);
        if (Field<ScriptObject*>(m, scenery, u"Screen"))
            if (ScriptObject* const holder = As(m, HolderOf(m, state, scenery), u"SHGame.SHPawnCharlesBase"))
            {
                ScriptObject* const fades = m.Use(Field<ScriptObject*>(m, *holder, u"DitherEffect"));
                m.AskWith(fades ? *fades : throw ScriptError("a player who does not fade"), u"UpdateDistanceBasedDithering", seconds);
            }
        GoOnFading(m, state, scenery, seconds);
        GoOnPanning(m, state, scenery, seconds);
        GoOnZooming(m, state, scenery, seconds);
        const bool plays = m.Ask(scenery, u"IsPlaying");
        if (Now(m, scenery) == Animation(m, scenery, kShow) || LampIsOn(m, HolderOf(m, state, scenery)) != Flag(m, scenery, u"bFlashlightEnabled"))
            LightUp(m, state, scenery, true, true);
        if (!plays)
            IsDone(m, state, scenery);
    }

    bool SceneryIsNear(ScriptMachine& m, ScriptObject& scenery) { return Inside(m, scenery, u"ZoomInfo").Get<bool>(u"bZoomed"); }

    void ZoomScenery(ScriptMachine& m, EngineState& state, ScriptObject& scenery, bool near_by) // 82ABAD08
    {
        ScriptObject* const mode = ItsMode(m, HolderOf(m, state, scenery));
        if (!mode)
            return;
        const Members zoom = Inside(m, scenery, u"ZoomInfo");
        zoom.Get<bool>(u"bZoomed") = near_by;
        const float from = zoom.Get<float>(u"PrevFOV") = Field<float>(m, *mode, u"FOV");
        const float first = Field<float>(m, scenery, u"FOV1"), second = Field<float>(m, scenery, u"FOV2");
        const bool first_is_wider = first - second >= 0.0f;
        const float to = zoom.Get<float>(u"NextFOV") = near_by == first_is_wider ? second : first;
        zoom.Get<float>(u"Time") = from == to ? 0.0f : Field<float>(m, scenery, u"FOVTransitionTime");
    }

    void PanScenery(ScriptMachine& m, ScriptObject& scenery, std::array<float, 2> to, bool anyway) // 82ABADB0
    {
        if (!anyway && !SceneryIsNear(m, scenery))
            return;
        const Members most = Inside(m, scenery, u"PanMaxOffset"), pan = Inside(m, scenery, u"PanInfo").Inside(u"CurrPan");
        for (const auto& [side, i] : { std::pair{ u"X", 0 }, { u"Y", 1 } })
        {
            const float edge = most.Get<float>(side);
            pan.Get<float>(side) = to[i] < -edge ? -edge : to[i] < edge ? to[i] : edge;
        }
    }

    std::array<float, 2> PanOffset(const EngineState& state) { return state.books.pan; }

    void SetPanOffset(ScriptMachine& m, EngineState& state, ScriptObject& scenery, std::array<float, 2> parts) // 82ABAE40
    {
        for (int i = 0; i < 2; i++)
            state.books.pan[i] = parts[i] < -1.0f ? -1.0f : parts[i] < 1.0f ? parts[i] : 1.0f;
        const Members most = Inside(m, scenery, u"PanMaxOffset");
        PanScenery(m, scenery, { most.Get<float>(u"X") * state.books.pan[0], most.Get<float>(u"Y") * state.books.pan[1] }, false);
    }

    void ResetPan(ScriptMachine& m, ScriptObject& scenery) { PanScenery(m, scenery, {}, true); }

    void RegisterScenery(ScriptMachine& machine, EngineState& state)
    {
        const auto scenery = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.GuiScenery.") + name, native); };
        scenery(u"IsVisible", [](NativeCall& call) { call.Return(Flag(call.machine, *call.self, u"bVisible")); });
        scenery(u"Initialize", [&state](NativeCall& call) { call.Return(StartScenery(call.machine, state, *call.self)); });
        scenery(u"Deinitialize", [&state](NativeCall& call) { EndScenery(call.machine, state, *call.self); });
        scenery(u"Show", [&state](NativeCall& call) { call.Return(ShowScenery(call.machine, state, *call.self)); });
        scenery(u"Hide", [&state](NativeCall& call) { HideScenery(call.machine, state, *call.self); });
        scenery(u"ToggleVisibility", [&state](NativeCall& call) {
            if (Flag(call.machine, *call.self, u"bVisible"))
                HideScenery(call.machine, state, *call.self);
            else
                ShowScenery(call.machine, state, *call.self);
        });
        scenery(u"ToggleZoom", [&state](NativeCall& call) { ZoomScenery(call.machine, state, *call.self, !SceneryIsNear(call.machine, *call.self)); });
        scenery(u"GetZoomState", [](NativeCall& call) { call.Return(SceneryIsNear(call.machine, *call.self)); });
        scenery(u"SetZoomState", [&state](NativeCall& call) { ZoomScenery(call.machine, state, *call.self, call.Get<bool>(0)); });
        scenery(u"SetPan", [](NativeCall& call) { PanScenery(call.machine, *call.self, { call.Get<float>(0), call.Get<float>(1) }, call.Get(2, false)); });
        scenery(u"GetPanOffset", [&state](NativeCall& call) {
            const auto [x, y] = PanOffset(state);
            call.Get<float>(0) = x, call.Get<float>(1) = y;
        });
        scenery(u"SetPanOffset", [&state](NativeCall& call) { SetPanOffset(call.machine, state, *call.self, { call.Get<float>(0), call.Get<float>(1) }); });
        scenery(u"ResetPan", [](NativeCall& call) { ResetPan(call.machine, *call.self); });
        scenery(u"Tick", [&state](NativeCall& call) { TickScenery(call.machine, state, *call.self, call.Get<float>(0)); });
        scenery(u"AttachComponent", [&state](NativeCall& call) { // 82ABB4F8
            CheckMesh(call.Get<uint8_t>(0));
            ScriptObject* const mesh = call.machine.Use(MeshAt(call.machine, *call.self, call.Get<uint8_t>(0)));
            if (ScriptObject* const holder = mesh ? HolderOf(call.machine, state, *call.self) : nullptr)
                AttachToActor(call.machine, state, *holder, mesh), Hide(call.machine, state, *mesh, true);
        });
        scenery(u"DettachComponent", [&state](NativeCall& call) { // 82ABB560
            CheckMesh(call.Get<uint8_t>(0));
            ScriptObject* const mesh = call.machine.Use(MeshAt(call.machine, *call.self, call.Get<uint8_t>(0)));
            ScriptObject* const holder = mesh ? HolderOf(call.machine, state, *call.self) : nullptr;
            if (!holder)
                return;
            if (!IsLeaving(call.machine, *mesh))
                Hide(call.machine, state, *mesh, true);
            if (!IsLeaving(call.machine, *holder))
                DetachFrom(call.machine, state, *holder, *mesh);
        });
        scenery(u"SetComponentVisible", [&state](NativeCall& call) { // 82ABB610
            CheckMesh(call.Get<uint8_t>(0));
            ScriptObject* const mesh = call.machine.Use(MeshAt(call.machine, *call.self, call.Get<uint8_t>(0)));
            if (mesh && !IsLeaving(call.machine, *mesh))
                Hide(call.machine, state, *mesh, !call.Get<bool>(1));
        });
        scenery(u"Handle", [&state](NativeCall& call) { // 82ABB928
            const bool cancels = Folded(call.Get<std::u16string>(1)) == u"cancel";
            if (cancels)
                HideScenery(call.machine, state, *call.self);
            call.Return(cancels);
        });
    }
}
