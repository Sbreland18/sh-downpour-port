// The level's cameras. What takes the player's controls meanwhile (bCaptureInput) and their own effects on the picture are not written.

#include "static_cameras.h"

#include "components.h"
#include "level_steps.h"
#include "player_camera.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum State : uint8_t // SHGame.SeqAct_StaticCamera.EStaticCameraState
        {
            kOver,
            kLeaves,
            kShows,
            kEnters,
            kWaits,
        };
        enum Mode : uint8_t // EStaticCameraMode
        {
            kNone,
            kFilm,   // the player's own camera, moved by films
            kCamera, // another one
        };

        uint8_t& StateOf(ScriptMachine& m, ScriptObject& op) { return Field<uint8_t>(m, op, u"State"); }
        uint8_t& NextOf(ScriptMachine& m, ScriptObject& op) { return Field<uint8_t>(m, op, u"PendingState"); }
        ScriptObject* PlayersCamera(ScriptMachine& m, ScriptObject& player) { return As(m, Field<ScriptObject*>(m, player, u"PlayerCamera"), u"SHGame.SHPlayerCamera"); }

        // 82C09760
        int32_t PlaceInLine(const EngineState& state, const ScriptObject& op)
        {
            const auto at = std::ranges::find(state.cameras, &op, &EngineState::WaitingCamera::step);
            return at == state.cameras.end() ? -1 : int32_t(at - state.cameras.begin());
        }

        // One of the first group's outputs: 0 when it shows, 1 when it is over
        void FireOf(ScriptMachine& m, ScriptObject& op, int32_t which)
        {
            const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
            if (groups.count <= 0)
                return;
            const Members first = InList(m, op, u"Groups", groups, 0);
            if (first.Get<int32_t>(u"m_OLinksNum") > which)
                FireIf(m, op, first.Get<int32_t>(u"m_OLinkFirst") + which);
        }

        // 82C0A798
        void TakeControls(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (Field<bool>(m, op, u"bCaptureInput") && FirstPlayer(m, state))
                throw NotWritten("a camera of the level that takes the player's controls");
        }
        // 82C0A038
        void ChangePicture(ScriptMachine& m, ScriptObject& op)
        {
            if (Inside(m, op, u"PostProcess").Get<ScriptObject*>(u"Chain"))
                throw NotWritten("a camera of the level with its own effects on the picture");
        }

        void Fade(ScriptMachine& m, ScriptObject& effect, bool goes_on, float strength)
        {
            Field<bool>(m, effect, u"bIsEnabled") = goes_on;
            Field<float>(m, effect, u"DitherStrength") = std::clamp(strength, 0.0f, 1.0f);
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, effect, u"Outer"), u"SHGame.SHPlayerPawn");
            if (!person)
                return;
            const ScriptName name = m.NameFrom(u"codeDitherStrength");
            const auto set = [&](ScriptObject* material) {
                if (material)
                    SetMaterialNumber(m, *material, name, Field<float>(m, effect, u"DitherStrength"));
            };
            if (ScriptObject* component = Field<ScriptObject*>(m, *person, u"Mesh"))
                if (ScriptObject* mesh = Field<ScriptObject*>(m, *component, u"SkeletalMesh")) // 82709600, 82709620
                {
                    const ScriptArray &own = Field<ScriptArray>(m, *component, u"Materials"), &of_mesh = Field<ScriptArray>(m, *m.Use(mesh), u"Materials");
                    for (int32_t i = 0; i < of_mesh.count; i++)
                    {
                        ScriptObject* one = i < own.count ? At(own, i) : nullptr;
                        set(As(m, one ? one : At(of_mesh, i), u"Engine.MaterialInstance"));
                    }
                }
            const ScriptArray& more = Field<ScriptArray>(m, effect, u"Materials");
            for (int32_t i = 0; i < more.count; i++)
                set(At(more, i));
        }

        // 82C0A3F0: hides the player's person or shows it again
        void HidePerson(ScriptMachine& m, EngineState& state, ScriptObject& op, bool hide)
        {
            ScriptObject* player = Field<bool>(m, op, u"bHidePlayerPawn") ? FirstPlayer(m, state) : nullptr;
            ScriptObject* person = player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPlayerPawn") : nullptr;
            if (!person)
                return;
            if (bool& hidden = Field<bool>(m, *person, u"bHidden"); hidden != hide)
            {
                hidden = hide;
                Field<bool>(m, *person, u"bNetDirty") = true;
                MarkActor(m, state, *person, Change::Everything); // 824AB1B0
            }
            if (!Inside(m, op, u"ObserverSettings").Get<bool>(u"bUserBlendTimes"))
                if (ScriptObject* fading = Field<ScriptObject*>(m, *person, u"DitherEffect"))
                    Fade(m, *m.Use(fading), !hide, hide ? 1.0f : 0.0f);
        }

        // 82C0A0E0: the player looks through it
        void Enter(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& camera)
        {
            ScriptObject* const through = As(m, Field<ScriptObject*>(m, op, u"Observer"), u"SHGame.SHCameraActor");
            const Members settings = Inside(m, op, u"ObserverSettings");
            const float seconds = settings.Get<bool>(u"bUserBlendTimes") ? settings.Get<float>(u"BlendInTime") : 0.0f;
            const bool films = Field<ScriptArray>(m, op, u"EntryCameraAnims").count > 0 || Field<ScriptArray>(m, op, u"LeaveCameraAnims").count > 0;
            uint8_t& mode = Field<uint8_t>(m, op, u"Mode");
            mode = through && !films ? kCamera : kFilm;
            if (mode == kCamera)
            {
                if (Field<ScriptObject*>(m, camera, u"PCOwner"))
                    LookThrough(m, camera, through, { .seconds = seconds });
                return;
            }
            if (Field<bool>(m, camera, u"bCameraStateFrozen"))
                return m.Warn("a camera of the level cannot move the player's, which stands still");
            ScriptObject* const before = ActiveMode(m, camera);
            if (!before)
                throw ScriptError("a camera without a way to look");
            settings.Get<ScriptObject*>(u"OldCameraModeClass") = Field<ScriptObject*>(m, *before, u"Class");
            ScriptObject* const linked = LinkCamera(m, state, camera, seconds);
            settings.Get<ScriptObject*>(u"CameraMode") = linked;
            Freeze(m, camera, true);
            if (!linked)
                throw ScriptError("a camera that cannot be linked to something");
            ScriptObject* observer = Field<ScriptObject*>(m, op, u"Observer");
            LinkTo(m, *linked, *(observer ? m.Use(observer) : &camera), settings.Get<Vector>(u"LocationOffset"), settings.Get<Rotator>(u"RotationOffset"));
        }

        // 82C0A2E8: and as before again
        void Leave(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& camera)
        {
            const Members settings = Inside(m, op, u"ObserverSettings");
            const float seconds = settings.Get<bool>(u"bUserBlendTimes") ? settings.Get<float>(u"BlendOutTime") : 0.0f;
            uint8_t& mode = Field<uint8_t>(m, op, u"Mode");
            ScriptObject*& before = settings.Get<ScriptObject*>(u"OldCameraModeClass");
            if (mode == kFilm)
            {
                Freeze(m, camera, false);
                if (before)
                    SetMode(m, state, camera, before, seconds);
            }
            else if (mode == kCamera && Field<ScriptObject*>(m, camera, u"PCOwner"))
                LookAway(m, state, camera, As(m, Field<ScriptObject*>(m, op, u"Observer"), u"SHGame.SHCameraActor"), { .seconds = seconds });
            before = settings.Get<ScriptObject*>(u"CameraMode") = nullptr;
            mode = kNone;
        }

        // 82C0A6B8
        void EndFilm(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const Members films = Inside(m, op, u"AnimData");
            ScriptObject*& film = films.Get<ScriptObject*>(u"Inst");
            if (!film)
                return;
            ScriptObject*& camera = films.Get<ScriptObject*>(u"Camera");
            if (camera)
                StopCameraFilm(m, state, *film);
            std::u16string &group = films.Get<std::u16string>(u"Group"), &name = films.Get<std::u16string>(u"Name");
            if (!name.empty())
                FireNamedOf(m, op, group, name + u" Stop");
            camera = nullptr, group.clear(), name.clear(), film = nullptr;
            ResizeArray(films.ElementOf(u"Stack"), films.Get<ScriptArray>(u"Stack"), 0);
        }
        // The films that begin now
        void SetFilms(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& camera, const char16_t* group, const char16_t* list)
        {
            EndFilm(m, state, op);
            const Members films = Inside(m, op, u"AnimData");
            films.Get<std::u16string>(u"Group") = group;
            const ObjectVariable& stack = *films.Type().by_name.at({ m.World().Names().Index(u"Stack"), 0 }); // 82ADC2D0
            CopyValue(stack, reinterpret_cast<std::byte*>(&films.Get<ScriptArray>(u"Stack")), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, op, list)));
            if (films.Get<ScriptArray>(u"Stack").count > 0)
                films.Get<ScriptObject*>(u"Camera") = &camera;
        }

        // 82C0A4C0: the next film
        void NextFilm(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const Members films = Inside(m, op, u"AnimData");
            ScriptObject* const camera = films.Get<ScriptObject*>(u"Camera");
            if (!camera)
                return;
            ScriptArray& stack = films.Get<ScriptArray>(u"Stack");
            const int32_t left = stack.count;
            CameraFilm how{};
            float lasts = 0.0f;
            while (stack.count > 0 && !how.film)
            {
                const Members next = films.InList(u"Stack", 0);
                how = { .film = next.Get<ScriptObject*>(u"CameraAnim"), .blend_in = next.Get<float>(u"BlendInTime"), .blend_out = next.Get<float>(u"BlendOutTime") };
                lasts = next.Get<float>(u"Duration");
                RemoveFromArray(films.ElementOf(u"Stack"), stack, 0, 1);
            }
            if (!how.film)
                return;
            std::u16string& name = films.Get<std::u16string>(u"Name");
            name = m.World().Names().Text(Field<ScriptName>(m, *m.Use(how.film), u"Name"));
            if (left == 1 && StateOf(m, op) == kEnters) // the last one goes on for as long as the camera shows
                how.loops = true;
            else
                how.lasts = lasts, how.loops = lasts > 0.0f;
            films.Get<ScriptObject*>(u"Inst") = PlayCameraFilm(m, state, *camera, how);
            FireNamedOf(m, op, films.Get<std::u16string>(u"Group"), name + u" Start");
        }

        // 82C09D98
        void ChangeState(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            uint8_t &now = StateOf(m, op), &next = NextOf(m, op);
            if (next == kWaits) // function 460: 82C09650
            {
                if (PlaceInLine(state, op) == 0 && !state.cameras.front().shows)
                {
                    state.cameras.front().shows = true;
                    if (now != kEnters)
                        next = kEnters;
                }
            }
            else if (next == now)
                return;
            now = next;
            const auto camera = [&]() -> ScriptObject* {
                ScriptObject* player = FirstPlayer(m, state);
                return player ? PlayersCamera(m, *player) : nullptr;
            };
            switch (now)
            {
            case kOver:
                TakeControls(m, state, op);
                EndFilm(m, state, op);
                if (ScriptObject* c = camera())
                    Leave(m, state, op, *c);
                ChangePicture(m, op);
                return FireOf(m, op, 1);
            case kLeaves:
                TakeControls(m, state, op);
                HidePerson(m, state, op, false);
                if (ScriptObject* c = camera())
                    SetFilms(m, state, op, *c, u"Leave Anims", u"LeaveCameraAnims");
                return;
            case kShows:
                TakeControls(m, state, op);
                Field<float>(m, op, u"RemainingTime") = Field<float>(m, op, u"AutoDeactivateDelay");
                HidePerson(m, state, op, true);
                return FireOf(m, op, 0);
            case kEnters:
                TakeControls(m, state, op);
                ChangePicture(m, op);
                if (ScriptObject* c = camera())
                {
                    Enter(m, state, op, *c);
                    SetFilms(m, state, op, *c, u"Entry Anims", u"EntryCameraAnims");
                }
                return;
            default: return;
            }
        }
    }

    void FadeIntoPoints(ScriptMachine& m, ScriptObject& effect, bool goes_on, float strength) { Fade(m, effect, goes_on, strength); }

    ScriptObject* LinkCamera(ScriptMachine& m, EngineState& state, ScriptObject& camera, float seconds)
    {
        const DefinitionId linked = m.Program().Find(u"SHGame.CameraModeLinked");
        return As(m, SetMode(m, state, camera, m.World().Refer(linked.package, linked.object), seconds), u"SHGame.CameraModeLinked");
    }

    void LinkTo(ScriptMachine& m, ScriptObject& linked, ScriptObject& actor, const Vector& from_it, const Rotator& turned)
    {
        Field<ScriptObject*>(m, linked, u"Actor") = &actor;
        Field<Vector>(m, linked, u"ActorLocation") = Field<Vector>(m, actor, u"Location");
        Field<Rotator>(m, linked, u"ActorRotation") = Field<Rotator>(m, actor, u"Rotation");
        Field<bool>(m, linked, u"bUpdateLocation") = Field<bool>(m, linked, u"bUpdateRotation") = true;
        Field<Vector>(m, linked, u"RelativeTranslation") = from_it;
        Field<Rotator>(m, linked, u"RelativeRotation") = turned;
    }

    void FireNamedOf(ScriptMachine& m, ScriptObject& op, const std::u16string& group, const std::u16string& output)
    {
        const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
        for (int32_t i = 0; i < groups.count; i++)
        {
            const Members one = InList(m, op, u"Groups", groups, i);
            if (Folded(one.Get<std::u16string>(u"m_Name")) != Folded(group))
                continue;
            const int32_t first = one.Get<int32_t>(u"m_OLinkFirst"), count = one.Get<int32_t>(u"m_OLinksNum");
            for (int32_t k = first; k < first + count; k++)
                if (Folded(Output(m, op, k).Get<std::u16string>(u"LinkDesc")) == Folded(output))
                    return FireIf(m, op, k);
            return;
        }
    }

    void AskForCamera(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        for (int32_t i = 0; i < Outputs(m, op); i++)
            Output(m, op, i).Get<bool>(u"bHasImpulse") = false;
        if (Links(m, op, u"InputLinks").count <= 0 || !HasImpulse(m, op, 0))
        {
            Field<bool>(m, op, u"bActive") = false;
            return;
        }
        // 82C094B0
        if (PlaceInLine(state, op) < 0)
        {
            state.cameras.insert(Field<bool>(m, op, u"bCaptureInput") ? state.cameras.begin() : state.cameras.end(), { &op, false });
            if (StateOf(m, op) != kWaits)
                NextOf(m, op) = kWaits;
            Field<bool>(m, op, u"bLatentExecution") = true;
        }
        // 82C09210 also goes through its groups of links (82BFA390), where this class does nothing (function 444: 82A0BD40).
    }

    bool KeepCamera(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
    {
        const uint8_t &now = StateOf(m, op);
        uint8_t& next = NextOf(m, op);
        if (Links(m, op, u"InputLinks").count > 1 && HasImpulse(m, op, 1))
        {
            if (now == kWaits)
                return true;
            if (now != kLeaves)
                next = kLeaves;
        }
        ChangeState(m, state, op);
        if (now == kWaits)
            return false;
        if (now == kOver)
            return true;
        const Members films = Inside(m, op, u"AnimData");
        ScriptObject* const film = films.Get<ScriptObject*>(u"Inst");
        if (films.Get<ScriptArray>(u"Stack").count > 0)
            NextFilm(m, state, op);
        else if (Field<uint8_t>(m, op, u"Mode") != kFilm || !film || Field<bool>(m, *film, u"bFinished"))
        {
            if (now == kLeaves)
                next = kOver;
            else if (now == kEnters)
                next = kShows;
        }
        if (now == kShows && !(std::fabs(Field<float>(m, op, u"AutoDeactivateDelay")) < 0x1.5798eep-27f))
        {
            float& left = Field<float>(m, op, u"RemainingTime");
            left -= seconds;
            if (!(left > 0.0f))
                next = kLeaves;
        }
        if (now == kShows || now == kEnters)
            TakeControls(m, state, op); // 82C093A8: again, once the player's display has let go of them
        return false;
    }

    void LeaveCameras(ScriptMachine& m, EngineState& state, bool with_controls_only)
    {
        for (const EngineState::WaitingCamera& one : state.cameras)
        {
            ScriptObject* const op = one.shows ? m.Use(const_cast<ScriptObject*>(one.step)) : nullptr;
            if (op && StateOf(m, *op) >= kShows && (!with_controls_only || (Field<bool>(m, *op, u"bCaptureInput") && Field<bool>(m, *op, u"bUserCanDeactivate"))))
                NextOf(m, *op) = kLeaves;
        }
    }

    void EndCamera(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        std::erase_if(state.cameras, [&](const EngineState::WaitingCamera& one) { return one.step == &op; });
        StateOf(m, op) = NextOf(m, op) = kOver;
    }
}
