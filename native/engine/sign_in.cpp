#include "sign_in.h"

#include "dialogs.h"
#include "input_rules.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "player_keys.h"
#include "loading_game.h"
#include "main_menu.h"
#include "saving.h"
#include "scenery.h"
#include "screen_clouds.h"
#include "sequences.h"
#include "text.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kManager = u"OurGameOnlineSubsystem.OurSignInManager";
        constexpr const char16_t* kKeys = u"OurGameOnlineSubsystem.OurSignInInteraction";
        constexpr const char16_t *kSignedIn = u"SignedInDelegates", *kCanSignIn = u"CanSignInDelegates", *kSignedOut = u"SignedOutDelegates", *kCanSignOut = u"CanSignOutDelegates";

        ScriptObject* Manager(ScriptMachine& m, EngineState& state) { return Subsystem(m, state, kManager); } // 82A531F0

        SignInManagerState StateOf(ScriptMachine& m, ScriptObject& signs) { return SignInManagerState(Field<uint8_t>(m, signs, u"SignInState")); }
        void Set(ScriptMachine& m, ScriptObject& signs, SignInManagerState to) { Field<uint8_t>(m, signs, u"SignInState") = uint8_t(to); }

        ScriptObject* Controller(ScriptMachine& m, EngineState& state) // 82A12CF0 for the engine: the first player's
        {
            const ScriptArray& players = Field<ScriptArray>(m, *state.engine, u"GamePlayers");
            ScriptObject* const first = players.count > 0 ? m.Use(At(players, 0)) : nullptr;
            return first ? As(m, Field<ScriptObject*>(m, *first, u"Actor"), u"Engine.PlayerController") : nullptr;
        }
        ScriptObject* Local(ScriptMachine& m, EngineState& state) // 82A51078
        {
            ScriptObject* const controller = Controller(m, state);
            return controller ? As(m, Field<ScriptObject*>(m, *controller, u"Player"), u"Engine.LocalPlayer") : nullptr;
        }
        int32_t NumberOf(ScriptMachine& m, ScriptObject& local) { return Field<int32_t>(m, local, u"ControllerId"); }
        bool IsThere(ScriptMachine& m, ScriptObject& signs, int32_t user) { return m.AskWith(signs, u"IsPlayerSignedIn", user); } // 82A4E478

        ScriptObject* Window(ScriptMachine& m, EngineState& state) { return As(m, Field<ScriptObject*>(m, *state.engine, u"GameViewport"), u"Engine.GameViewportClient"); } // 82A52F28

        // ---- Those who listen ----
        ScriptDelegate Listener(ScriptMachine& m, ScriptObject& signs, const char16_t* list, int32_t i)
        {
            const ScriptArray& all = Field<ScriptArray>(m, signs, list);
            return i < all.count ? reinterpret_cast<const ScriptDelegate*>(all.data)[i] : ScriptDelegate{};
        }
        bool Hears(const ScriptDelegate& one) { return one.function != ScriptName{} && one.object && !one.object->pending_kill; }

        void FillUser(const ScriptFunction& f, std::byte* values, uint8_t user)
        {
            if (!f.parameters.empty() && f.parameters[0]->type == VariableType::Byte)
                *reinterpret_cast<uint8_t*>(values + f.parameters[0]->offset) = user;
        }
        void Tell(ScriptMachine& m, ScriptObject& signs, const char16_t* list, uint8_t user, SignInStep how) // 82A53018
        {
            const int32_t all = Field<ScriptArray>(m, signs, list).count;
            for (int32_t i = 0; i < all; i++)
                if (const ScriptDelegate one = Listener(m, signs, list, i); Hears(one))
                    CallNamed(m, signs, one, [&](const ScriptFunction& f, std::byte* values) {
                        FillUser(f, values, user);
                        if (f.parameters.size() > 1 && f.parameters[1]->type == VariableType::Byte)
                            *reinterpret_cast<uint8_t*>(values + f.parameters[1]->offset) = uint8_t(how);
                    });
        }
        // What one of them answers; the usual answer if it gives none of that size
        template <typename T> T Ask(ScriptMachine& m, ScriptObject& signs, const ScriptDelegate& one, uint8_t user, T usual)
        {
            std::vector<std::byte> answer;
            CallNamed(m, signs, one, [&](const ScriptFunction& f, std::byte* values) { FillUser(f, values, user); }, {}, &answer);
            return answer.size() == sizeof(T) ? *reinterpret_cast<const T*>(answer.data()) : usual;
        }

        MaySignIn CanSignIn(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user) // 82A52328
        {
            ScriptObject* const local = Local(m, state);
            if (!local)
                return MaySignIn::Failed;
            ScriptObject* const player = m.Use(Field<ScriptObject*>(m, *local, u"Actor"));
            if (!player || Field<bool>(m, *player, u"bIsExternalUIOpen"))
                return MaySignIn::Pending;
            const int32_t all = Field<ScriptArray>(m, signs, kCanSignIn).count;
            int32_t ready = 0;
            for (int32_t i = 0; i < all; i++)
            {
                const ScriptDelegate one = Listener(m, signs, kCanSignIn, i);
                if (!Hears(one))
                    continue;
                const auto answer = MaySignIn(Ask<uint8_t>(m, signs, one, user, uint8_t(MaySignIn::Succeed)));
                if (answer == MaySignIn::Failed)
                    return answer;
                ready += answer == MaySignIn::Succeed;
            }
            return ready == all ? MaySignIn::Succeed : MaySignIn::Pending; // one that is not there any more keeps everybody waiting
        }

        bool CanSignOut(ScriptMachine& m, ScriptObject& signs, uint8_t user) // 82A52570
        {
            const int32_t all = Field<ScriptArray>(m, signs, kCanSignOut).count;
            int32_t ready = 0;
            for (int32_t i = 0; i < all; i++)
                if (const ScriptDelegate one = Listener(m, signs, kCanSignOut, i); Hears(one))
                    ready += Ask<bool>(m, signs, one, user, true);
            return ready == all;
        }

        // ---- The keys that somebody who comes may press ----
        void DropKeys(ScriptMachine& m, ScriptObject& window, int32_t place)
        {
            RemoveFromArray(ElementOf(m, window, u"GlobalInteractions"), Field<ScriptArray>(m, window, u"GlobalInteractions"), place, 1);
        }
        int32_t PlaceOfKeys(ScriptMachine& m, ScriptObject& window, bool last)
        {
            const ScriptArray& all = Field<ScriptArray>(m, window, u"GlobalInteractions");
            for (int32_t i = 0; i < all.count; i++)
                if (const int32_t at = last ? all.count - 1 - i : i; At(all, at) && Is(m, *At(all, at), kKeys))
                    return at;
            return -1;
        }

        bool PrepareKeys(ScriptMachine& m, EngineState& state, ScriptObject& signs) // 82A51C10: whether there is a window for them
        {
            ScriptObject* const window = Window(m, state);
            if (!window)
                return false;
            if (const int32_t place = PlaceOfKeys(m, *window, false); place >= 0)
            {
                if (place == 1 && At(Field<ScriptArray>(m, *window, u"GlobalInteractions"), 1) == Field<ScriptObject*>(m, signs, u"SignInInteraction"))
                    return true;
                DropKeys(m, *window, place);
            }
            if (!Field<ScriptObject*>(m, signs, u"SignInInteraction"))
            {
                ScriptObject* const made = m.MakeObject(m.Program().Find(kKeys), window, u"", nullptr, 0, nullptr, true); // a place of its own first: making it may move what is there
                m.StartStates(*made); // its constructor, 82A50328
                Field<ScriptObject*>(m, signs, u"SignInInteraction") = made;
            }
            const ScriptFunction* const insert = m.FindFunction(*window, m.NameFrom(u"InsertInteraction"));
            if (!insert || insert->parameters.size() < 2)
                throw ScriptError("a window that takes no keys for who signs in");
            int32_t place = 0;
            m.Event(*window, *insert, [&](std::byte* values) {
                *reinterpret_cast<ScriptObject**>(values + insert->parameters[0]->offset) = Field<ScriptObject*>(m, signs, u"SignInInteraction");
                *reinterpret_cast<int32_t*>(values + insert->parameters[1]->offset) = 1;
            }, {}, reinterpret_cast<std::byte*>(&place));
            return true;
        }

        // ---- Windows ----
        // 82A02DD8 with 0: whether some level is still on its way in, or there but not shown yet
        bool LevelsAreComing(ScriptMachine& m, EngineState& state)
        {
            ScriptObject& info = *WorldInfo(state);
            const ScriptArray& parts = Field<ScriptArray>(m, info, u"StreamingLevels");
            for (int32_t i = 0; i < parts.count; i++)
            {
                ScriptObject* const part = At(parts, i);
                if (!part || (Is(m, *part, u"Engine.LevelStreamingAlwaysLoaded") && Field<bool>(m, *part, u"bIsProceduralBuildingLODLevel")) || Field<ScriptName>(m, *part, u"PackageName") == ScriptName{})
                    continue;
                const ScriptObject* const level = Field<ScriptObject*>(m, *part, u"LoadedLevel");
                if (!level || Field<bool>(m, *part, u"bHasUnloadRequestPending"))
                {
                    if (Field<bool>(m, *part, u"bHasLoadRequestPending")) // the original asks how far its loader is with that file
                        return true;
                }
                else if (state.levels_to_show.contains(level) || !std::ranges::any_of(state.levels, [&](const Level& l) { return l.object == level && !l.leaving; }))
                    return true;
            }
            return Field<ScriptArray>(m, *state.engine, u"LevelsToLoadForPendingMapChange").count > 0;
        }

        void CloseDialogs(ScriptMachine& m, EngineState& state) // function 332 of the screens' manager, 82AB8E20
        {
            ScriptObject* const screens = ScreensOfPlayer(m, state);
            if (!screens)
                return;
            const DefinitionId kind = m.Program().Find(u"SHGame.SHModalDialog");
            std::vector<ScriptObject*> all;
            for (const auto* const some : { &m.World().Objects(), &m.World().Made() })
                for (const ScriptObject& o : *some)
                    if (o.type && !o.pending_kill && !m.World().IsClassDefault(o) && m.Program().IsA(o.type->id, kind))
                        all.push_back(const_cast<ScriptObject*>(&o));
            for (ScriptObject* const one : all)
                CloseMovie(m, state, *one, true);
            ResizeArray(ElementOf(m, *screens, u"Dialogs"), Field<ScriptArray>(m, *screens, u"Dialogs"), 0);
        }

        // 82BA0280: in the menu the player is told that nobody is signed in any more, once nothing else is going on
        void TellPlayer(ScriptMachine& m, EngineState& state, ScriptObject& signs)
        {
            ScriptName &title = Field<ScriptName>(m, signs, u"MsgBoxTitleID"), &text = Field<ScriptName>(m, signs, u"MsgBoxTextID");
            const SignInManagerState now = StateOf(m, signs);
            if (text == ScriptName{} || Field<ScriptObject*>(m, signs, u"ModalDialog") || !IsInMainMenu(m, state) || now < SignInManagerState::SigningIn || now > SignInManagerState::CheckingSignIn)
                return;
            if ((state.loading_films.plays && state.loading_films.plays()) || LevelsAreComing(m, state))
                return;
            ScriptObject* const local = Local(m, state);
            ScriptObject* const player = local ? m.Use(Field<ScriptObject*>(m, *local, u"Actor")) : nullptr;
            int32_t& turns = Field<int32_t>(m, signs, u"TicksToOpenMessageBox");
            if (!player || Field<bool>(m, *player, u"bIsExternalUIOpen") || --turns > 0)
                return;
            const Question question{ UsualDialog(m), title, text, { &signs, m.NameFrom(u"OnModalDialogResult") }, std::vector<int32_t>{ 0 } };
            ScriptObject* const dialog = AskPlayer(m, state, question);
            Field<ScriptObject*>(m, signs, u"ModalDialog") = dialog, turns = 0, title = text = {};
        }

        void RaiseAll(ScriptMachine& m, EngineState& state, const char16_t* kind, ScriptObject& local)
        {
            if (state.levels.empty() || state.levels[0].graphs.empty())
                return;
            const std::vector<ScriptObject*> events = AllInside(m, state.levels[0].graphs[0], kind);
            ScriptObject* const player = Field<ScriptObject*>(m, local, u"Actor");
            for (size_t i = events.size(); i-- > 0;)
                HappensAnyway(m, state, *events[i], player, player);
        }

        void StopListeningForKeys(ScriptMachine& m, ScriptObject& signs)
        {
            ScriptObject* const keys = m.Use(Field<ScriptObject*>(m, signs, u"SignInInteraction"));
            Field<ScriptDelegate>(m, keys ? *keys : throw ScriptError("somebody signs in without the keys for it"), u"__OnSignInKeyPressed__Delegate") = {};
        }

        // ---- The step ----
        bool OpenFilm(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82A52BE8
        {
            ScriptObject *const kind = Field<ScriptObject*>(m, op, u"MoviePlayerClass"), *const film = Field<ScriptObject*>(m, op, u"MovieInfo");
            if (!kind || !film)
                return false;
            ScriptObject* const player = m.MakeObject(kind->stored, &op, m.NameOf(film), nullptr, 0, nullptr, true);
            if (!player)
                throw ScriptError("a film for who signs in with something that plays none");
            LoseFilm(m, state, *player); // it may stand in the place of one from before
            Field<ScriptObject*>(m, op, u"MoviePlayer") = player;
            Field<ScriptObject*>(m, *player, u"MovieInfo") = film, Field<ScriptObject*>(m, *player, u"RenderTexture") = Field<ScriptObject*>(m, op, u"RenderTexture");
            for (const char16_t* const mode : { u"RenderTextureMode", u"ScaleMode" })
                Field<uint8_t>(m, *player, mode) = Field<uint8_t>(m, op, mode);
            Field<uint8_t>(m, *player, u"Align") = 0, Field<uint8_t>(m, *player, u"TimingMode") = 1;
            for (const char16_t* const flag : { u"bCaptureInput", u"bAllowInput", u"bAllowFocus" })
                Field<bool>(m, *player, flag) = false;
            Field<bool>(m, *player, u"bIgnoreMouseInput") = true;
            if (!StartMovie(m, state, *player, false))
                return Field<ScriptObject*>(m, op, u"MoviePlayer") = nullptr, false;
            AdvanceFilm(m, state, *player, 0.0f);
            return true;
        }

        void Begin(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82A528D8
        {
            CallTargets(m, state, op);
            Field<uint8_t>(m, op, u"State") = 1; // it has failed, until somebody is there
            ScriptObject* const signs = Manager(m, state);
            if (!signs || !OpenFilm(m, state, op))
                return;
            AddListener(m, *signs, kSignedIn, op, u"SignedIn"), AddListener(m, *signs, kSignedOut, op, u"SignedOut");
            WaitForSignIn(m, state, *signs);
            AskToBeCleaned(m, state, op);
            Field<bool>(m, op, u"bLatentExecution") = true;
        }

        void Result(ScriptMachine& m, EngineState& state, ScriptObject& op, uint8_t user, bool came) // 82A52B80
        {
            ScriptObject*& player = Field<ScriptObject*>(m, op, u"MoviePlayer");
            if (player)
                CloseMovie(m, state, *m.Use(player), true), player = nullptr;
            if (user != 255 && came)
                Field<uint8_t>(m, op, u"State") = 0;
            Field<bool>(m, op, u"bLatentExecution") = false;
        }

        void Clean(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82A52A88
        {
            ForgetToClean(m, state, op);
            if (ScriptObject* const signs = Manager(m, state))
                RemoveListener(m, *signs, kSignedIn, op, u"SignedIn"), RemoveListener(m, *signs, kSignedOut, op, u"SignedOut");
        }
    }

    void SignInGoes(ScriptMachine& m, EngineState& state, ScriptObject& op) { Clean(m, state, op); }

    bool AddListener(ScriptMachine& m, ScriptObject& signs, const char16_t* list, ScriptObject& who, const char16_t* function) // 82A3C8B0
    {
        ScriptArray& all = Field<ScriptArray>(m, signs, list);
        const ScriptDelegate one{ &who, m.NameFrom(function) };
        for (int32_t i = 0; i < all.count; i++)
            if (const ScriptDelegate& other = reinterpret_cast<const ScriptDelegate*>(all.data)[i]; other.object == one.object && other.function == one.function)
                return false;
        InsertInArray(ElementOf(m, signs, list), all, all.count, 1);
        reinterpret_cast<ScriptDelegate*>(all.data)[all.count - 1] = one;
        return true;
    }

    bool RemoveListener(ScriptMachine& m, ScriptObject& signs, const char16_t* list, const ScriptObject& who, const char16_t* function)
    {
        ScriptArray& all = Field<ScriptArray>(m, signs, list);
        const ScriptName name = m.NameFrom(function);
        for (int32_t i = 0; i < all.count; i++)
            if (const ScriptDelegate& other = reinterpret_cast<const ScriptDelegate*>(all.data)[i]; other.object == &who && other.function == name)
                return RemoveFromArray(ElementOf(m, signs, list), all, i, 1), true;
        return false;
    }

    void BeginSignIns(ScriptMachine& m, EngineState& state, ScriptObject& signs) { m.Tell(signs, u"RegisterCallbacks", Local(m, state)); }

    void EndSignIns(ScriptMachine& m, EngineState& state, ScriptObject& signs)
    {
        for (const char16_t* const list : { kSignedIn, kCanSignIn, kSignedOut, kCanSignOut })
            ResizeArray(ElementOf(m, signs, list), Field<ScriptArray>(m, signs, list), 0);
        m.Tell(signs, u"UnregisterCallbacks", Local(m, state));
    }

    void ForgetSignInKeys(ScriptMachine& m, EngineState& state, ScriptObject& signs)
    {
        if (ScriptObject* const window = Window(m, state))
            if (const int32_t place = PlaceOfKeys(m, *window, true); place >= 0)
                DropKeys(m, *window, place);
        Field<ScriptObject*>(m, signs, u"SignInInteraction") = nullptr;
    }

    void TickSignIns(ScriptMachine& m, EngineState& state, ScriptObject& signs)
    {
        if (ScriptObject* const local = Local(m, state)) // 82A51D68
        {
            const uint8_t user = uint8_t(NumberOf(m, *local));
            if (StateOf(m, signs) == SignInManagerState::CheckingSignIn)
            {
                if (const MaySignIn may = CanSignIn(m, state, signs, user); may != MaySignIn::Pending)
                    FinishSignIn(m, state, signs, uint8_t(NumberOf(m, *local)), may == MaySignIn::Succeed);
            }
            else if (StateOf(m, signs) == SignInManagerState::SigningOut && CanSignOut(m, signs, user))
                SignOut(m, state, signs, uint8_t(NumberOf(m, *local)));
        }
        if (!Is(m, signs, u"SHGame.SHSignInManager"))
            return;
        TellPlayer(m, state, signs);
        if (ScriptObject* const keys = m.Use(Field<ScriptObject*>(m, signs, u"SignInInteraction")))
            Field<bool>(m, *keys, u"bIgnoreInput") = Field<ScriptObject*>(m, signs, u"ModalDialog") || StateOf(m, signs) == SignInManagerState::CheckingSignIn;
    }

    void WaitForSignIn(ScriptMachine& m, EngineState& state, ScriptObject& signs)
    {
        Set(m, signs, SignInManagerState::SigningIn);
        if (!PrepareKeys(m, state, signs))
            return FinishSignIn(m, state, signs, 255, false);
        ScriptObject* const keys = m.Use(Field<ScriptObject*>(m, signs, u"SignInInteraction"));
        Field<ScriptDelegate>(m, keys ? *keys : throw ScriptError("no keys for who signs in"), u"__OnSignInKeyPressed__Delegate") = { &signs, m.NameFrom(u"OnSignInKeyPressed") };
        if (ScriptObject* const controller = Controller(m, state))
            if (ScriptObject* const input = As(m, Field<ScriptObject*>(m, *controller, u"PlayerInput"), u"Engine.PlayerInput"))
                LetGoOfKeys(m, state, *input); // its function 316
        ScriptObject* const local = Local(m, state);
        Tell(m, signs, kSignedIn, uint8_t(local ? NumberOf(m, *local) : -1), SignInStep::Reset);
    }

    void FinishSignIn(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user, bool succeeded)
    {
        if (succeeded)
            Set(m, signs, SignInManagerState::SignedIn), Tell(m, signs, kSignedIn, user, SignInStep::Finished);
        else
            SignOut(m, state, signs, user);
        StopListeningForKeys(m, signs);
    }

    void SignOut(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user)
    {
        ScriptObject* const local = Local(m, state);
        if (!local)
            return;
        const bool was_there = StateOf(m, signs) == SignInManagerState::SigningOut; // 82A52460
        Set(m, signs, SignInManagerState::SignedOut);
        Tell(m, signs, kSignedOut, user, SignInStep::Finished);
        if (was_there)
            RaiseAll(m, state, u"OurGameOnlineSubsystem.SeqEvent_SignedOut", *local);
        if (!Is(m, signs, u"SHGame.SHSignInManager"))
            return;
        if (ScriptObject* const manager = SaveManager(m, state); manager && Field<bool>(m, *manager, u"LoadInProgress"))
        {
            state.saved.given_up = true;
            return;
        }
        if (IsInMainMenu(m, state))
            return;
        ForgetChapterInAddress(m, state);
        if (!Field<ScriptObject*>(m, *local, u"Actor"))
            throw ScriptError("nobody who could go back to the menu");
        if (!state.saved.go_to)
            throw NotWritten("another map");
        state.saved.go_to(u"SHMenu"); // the player's command "LocalTravel"
    }

    void SignInKeyPressed(ScriptMachine& m, EngineState& state, ScriptObject& signs, int32_t controller)
    {
        ScriptObject* const local = Local(m, state);
        if (Is(m, signs, u"SHGame.SHSignInManager") && local)
            RaiseAll(m, state, u"SHGame.SeqEvent_SignInStarted", *local);
        ScriptObject* const who = Local(m, state); // 82A521A8
        if (!who)
            return;
        m.Tell(signs, u"SetControllerId", who, controller);
        Set(m, signs, SignInManagerState::WaitingForLogIn);
        if (IsThere(m, signs, controller))
            LogInChanged(m, state, signs, uint8_t(controller));
        else
            m.AskWith(signs, u"ShowLoginUI");
    }

    void LogInChanged(ScriptMachine& m, EngineState& state, ScriptObject& signs, uint8_t user)
    {
        const bool was_leaving = StateOf(m, signs) == SignInManagerState::SigningOut;
        ScriptObject* const local = Local(m, state); // 82A52668
        if (NumberOf(m, local ? *local : throw ScriptError("somebody signs in where nobody plays")) == user)
        {
            const bool there = IsThere(m, signs, user);
            if (const SignInManagerState now = StateOf(m, signs); now == SignInManagerState::WaitingForLogIn)
            {
                Tell(m, signs, kSignedIn, uint8_t(NumberOf(m, *local)), SignInStep::Started);
                if (there)
                    Set(m, signs, SignInManagerState::CheckingSignIn);
                else
                    FinishSignIn(m, state, signs, user, false);
            }
            else if ((now == SignInManagerState::SignedOut || now >= SignInManagerState::SignedIn) && Field<ScriptObject*>(m, *local, u"Actor") && !there)
                Tell(m, signs, kSignedOut, uint8_t(NumberOf(m, *local)), SignInStep::Started), Set(m, signs, SignInManagerState::SigningOut);
        }
        if (!Is(m, signs, u"SHGame.SHSignInManager") || was_leaving || StateOf(m, signs) != SignInManagerState::SigningOut)
            return;
        CloseDialogs(m, state);
        if (IsInMainMenu(m, state))
            return;
        CloseDialogs(m, state); // the original does it twice
        Field<ScriptName>(m, signs, u"MsgBoxTitleID") = {}, Field<ScriptName>(m, signs, u"MsgBoxTextID") = m.NameFrom(u"menu.profile_sign_in");
        Field<int32_t>(m, signs, u"TicksToOpenMessageBox") = 3;
    }

    bool KeyForSignIn(ScriptMachine& m, EngineState& state, ScriptObject& interaction, int32_t controller, ScriptName key, bool pressed)
    {
        const ScriptDelegate wanted = Field<ScriptDelegate>(m, interaction, u"__OnSignInKeyPressed__Delegate");
        if (Field<bool>(m, interaction, u"bIgnoreInput") || !SignInWantsInput(m, interaction) || (state.loading_films.plays && state.loading_films.plays()) || !pressed)
            return false;
        const ScriptArray& keys = Field<ScriptArray>(m, interaction, u"SignInKeys");
        const ScriptName* const first = reinterpret_cast<const ScriptName*>(keys.data);
        if (std::find(first, first + keys.count, key) == first + keys.count)
            return false;
        CallNamed(m, interaction, wanted, [&](const ScriptFunction& f, std::byte* values) {
            if (f.parameters.size() > 0 && f.parameters[0]->type == VariableType::Int)
                *reinterpret_cast<int32_t*>(values + f.parameters[0]->offset) = controller;
            if (f.parameters.size() > 1 && f.parameters[1]->type == VariableType::Name)
                *reinterpret_cast<ScriptName*>(values + f.parameters[1]->offset) = key;
        });
        return true;
    }

    bool SignInWantsInput(ScriptMachine& m, const ScriptObject& interaction)
    {
        ScriptObject& o = const_cast<ScriptObject&>(interaction);
        const ScriptDelegate& wanted = Field<ScriptDelegate>(m, o, u"__OnSignInKeyPressed__Delegate");
        return !Field<bool>(m, o, u"bIgnoreInput") && wanted.function != ScriptName{} && !(wanted.object ? wanted.object : &o)->pending_kill; // 82344120
    }

    bool ActivateSignInStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82A528D8: Begin(m, state, op); return true; // SignIn
        case 0x82A52D70: // IsSignedIn
        {
            ScriptObject* const local = Local(m, state);
            FireIf(m, op, local && m.AskWith(op, u"IsPlayerSignedIn", NumberOf(m, *local)) ? 0 : 1);
            return true;
        }
        default: return false;
        }
    }

    void DeactivateSignInStep(ScriptMachine& m, ScriptObject& op)
    {
        m.Tell(op, u"Clean"); // function 444
        if (const uint8_t how = Field<uint8_t>(m, op, u"State"); how < Outputs(m, op))
            FireIf(m, op, how);
        FireAll(m, op);
    }

    void RegisterSignIn(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"Engine.Interaction.Init", [](NativeCall& call) { // function 284
            for (const char16_t* const kind : { u"Engine.UIInteraction", u"GFxUI.GFxInteraction", u"SHGame.PawnActionInteraction" })
                if (Is(call.machine, *call.self, kind))
                    throw NotWritten("Engine.Interaction.Init of something that begins with more");
            // VERIFIED_NOOP: 82A0BD40 is only "blr"
        });
        machine.Register(u"OurGameOnlineSubsystem.OurSignInInteraction.NotifyGameSessionEnded", [](NativeCall& call) { // 82A51BF0
            Field<ScriptDelegate>(call.machine, *call.self, u"__OnSignInKeyPressed__Delegate") = {};
        });
        const auto signs = [&](const char16_t* name, auto body) {
            for (const char16_t* const cls : { u"OurGameOnlineSubsystem.OurSignInManager.", u"SHGame.SHSignInManager." })
                machine.Register(std::u16string(cls) + name, body);
        };
        signs(u"OnLoginChange", [&state](NativeCall& call) { LogInChanged(call.machine, state, *call.self, call.Get<uint8_t>(0)); });
        signs(u"OnSignInKeyPressed", [&state](NativeCall& call) { SignInKeyPressed(call.machine, state, *call.self, call.Get<int32_t>(0)); });
        machine.Register(u"SHGame.SHSignInManager.OnModalDialogResult", [](NativeCall& call) { Field<ScriptObject*>(call.machine, *call.self, u"ModalDialog") = nullptr; }); // 82BA0400
        for (const auto& [name, list, comes] : { std::tuple{ u"RegisterSignedInDelegate", kSignedIn, true }, std::tuple{ u"UnregisterSignedInDelegate", kSignedIn, false }, std::tuple{ u"RegisterCanSignInDelegate", kCanSignIn, true },
                 std::tuple{ u"UnregisterCanSignInDelegate", kCanSignIn, false }, std::tuple{ u"RegisterSignedOutDelegate", kSignedOut, true }, std::tuple{ u"UnregisterSignedOutDelegate", kSignedOut, false },
                 std::tuple{ u"RegisterCanSignOutDelegate", kCanSignOut, true }, std::tuple{ u"UnregisterCanSignOutDelegate", kCanSignOut, false } }) // 82A52778 to 82A52888
            machine.Register(std::u16string(u"OurGameOnlineSubsystem.OurSignInManager.") + name, [list, comes](NativeCall& call) {
                ScriptObject* const who = call.Get<ScriptObject*>(0);
                if (!who)
                    throw ScriptError("nobody who wants to hear who plays");
                const std::u16string function = call.machine.World().Names().Text(call.Get<ScriptName>(1));
                comes ? AddListener(call.machine, *call.self, list, *who, function.c_str()) : RemoveListener(call.machine, *call.self, list, *who, function.c_str());
            });

        machine.Register(u"OurGameOnlineSubsystem.SeqAct_SignIn.SignInResult", [&state](NativeCall& call) { Result(call.machine, state, *call.self, call.Get<uint8_t>(0), call.Get<bool>(1)); });
        machine.Register(u"OurGameOnlineSubsystem.SeqAct_SignIn.Clean", [&state](NativeCall& call) { Clean(call.machine, state, *call.self); });

        // 829DC7D0, 829E7AE0: the console shows a window of its own in which somebody signs in (XShowSigninUI); whether it does
        machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.ShowLoginUI", [&state](NativeCall& call) {
            if (int32_t& players = Field<int32_t>(call.machine, *call.self, u"NumLogins"); players != 1 && players != 2 && players != 4) // so many can sign in at once
                players = 1;
            const bool shown = state.show_sign_in && state.show_sign_in(call.Get<bool>(0));
            if (shown)
                Field<bool>(call.machine, *call.self, u"bIsInSignInUI") = true;
            call.Return(shown);
        });

        // Saved games, when somebody comes or goes. The original lets the player choose a device to keep them on (82C58270), and knows which are there only after that; here
        // there is one folder, which is always there, and nothing to be chosen or found again.
        const auto saves = [&](const char16_t* name, auto body) { machine.Register(std::u16string(u"SHGame.SHGameSaveMgr.") + name, body); };
        saves(u"CanSignIn", [](NativeCall& call) { call.Return(uint8_t(MaySignIn::Succeed)); }); // 82C583E8
        saves(u"CanSignOut", [](NativeCall& call) { // 82C585A0: not yet while loading is to be given up and that has not begun
            const auto is = [&](const char16_t* flag) { return Field<bool>(call.machine, *call.self, flag); };
            call.Return(!is(u"ShouldCancelLoading") || is(u"LoadInProgress") || is(u"SaveInProgress"));
        });
        saves(u"OnUserSignedIn", [](NativeCall&) {}); // VERIFIED_NOOP: 82C584B0 only begins to look for devices and what is on them
        saves(u"OnUserSignedOut", [&state](NativeCall& call) { // 82C584F8
            ScriptMachine& m = call.machine;
            if (call.Get<uint8_t>(1) == uint8_t(SignInStep::Started) && Field<bool>(m, *call.self, u"LoadInProgress"))
            {
                ScriptObject* const things = m.Use(state.saves);
                ForgetThings(m, things ? *things : throw ScriptError("a game that loads without what is to be saved"));
                Field<bool>(m, *call.self, u"ShouldCancelLoading") = true;
            }
            if (ScriptObject*& last = Field<ScriptObject*>(m, *call.self, u"LastSaveDetails"))
                KeepObject(m, last, false), last = nullptr;
        });
    }
}
