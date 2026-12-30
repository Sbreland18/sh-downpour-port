#include "puzzles.h"

#include "book_contents.h"
#include "books.h"
#include "film_texts.h"
#include "frame.h"
#include "gadgets.h"
#include "input_rules.h"
#include "interface_clients.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "notices.h"
#include "pickup_places.h"
#include "player_camera.h"
#include "reach.h"
#include "screen_pictures.h"
#include "script.h"
#include "sequences.h"
#include "static_cameras.h"
#include "statistics.h"
#include "text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum State : uint8_t // SHGame.SeqAct_Puzzle.EPuzzleState. The first four are also the outputs of the first group.
        {
            kShows,
            kNone,
            kClosed,
            kSolved,
            kSolvedSoon, // the player still sees that it is
            kPutAside,
            kNever,
        };
        enum Focus : uint8_t // what its other inputs ask for
        {
            kGain = 2,
            kLose = 3,
            kNothing = 4,
        };
        enum What : int32_t
        {
            kShow,
            kHide,
        };
        constexpr const char16_t* kScreen = u"SHGame.GuiScreen_Puzzle";
        constexpr std::u16string_view kDone = u"__done=";

        bool IsRedeem(ScriptMachine& m, ScriptObject& op) { return Is(m, op, u"SHGame.SeqAct_RedeemCode"); }
        uint8_t& StateOf(ScriptMachine& m, ScriptObject& op) { return Field<uint8_t>(m, op, u"PuzzleState"); }
        ScriptObject* PuzzleOf(ScriptMachine& m, ScriptObject& op) { return Field<ScriptObject*>(m, op, u"Puzzle"); }
        ScriptObject* ScreenIn(ScriptMachine& m, ScriptObject& op) { return m.Use(Field<ScriptObject*>(m, op, u"Screen")); }
        ScriptObject* Manager(ScriptMachine& m, EngineState& state) { return Subsystem(m, state, u"SHGame.PuzzleManager"); } // 82AD5B18
        bool Same(const std::u16string& a, const std::u16string& b) { return Folded(a) == Folded(b); }
        std::u16string& TextIn(const ScriptArray& list, int32_t i) { return reinterpret_cast<std::u16string*>(list.data)[i]; }

        ScriptObject* Screens(ScriptMachine& m, EngineState& state) // 82A35C18
        {
            ScriptObject* const player = FirstPlayer(m, state);
            return player ? ScreensOf(m, *player) : nullptr;
        }
        void SetFocus(ScriptMachine& m, EngineState& state, ScriptObject& op, bool focused)
        {
            if (ScriptObject* const screens = Screens(m, state))
                FocusScreen(m, *screens, PuzzleOf(m, op), focused);
        }
        ScriptObject* Camera(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const player = As(m, FirstPlayer(m, state), u"SHGame.SHPlayerController");
            return player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera") : nullptr;
        }
        ScriptObject* Person(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* const player = As(m, FirstPlayer(m, state), u"SHGame.SHPlayerController");
            return player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPlayerPawn") : nullptr;
        }
        bool HasTargets(ScriptMachine& m, ScriptObject& op) { return Field<ScriptArray>(m, op, u"Targets").count != 0; }

        bool HasInput(ScriptMachine& m, ScriptObject& op, int32_t i) { return i < Links(m, op, u"InputLinks").count && HasImpulse(m, op, i); }
        // 82BFA568, 82BFA458: an impulse at an input of one of its groups
        bool HasInputOf(ScriptMachine& m, ScriptObject& op, const std::u16string& group, const std::u16string& input)
        {
            const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
            for (int32_t i = 0; i < groups.count; i++)
            {
                const Members one = InList(m, op, u"Groups", groups, i);
                if (!Same(one.Get<std::u16string>(u"m_Name"), group))
                    continue;
                const int32_t first = one.Get<int32_t>(u"m_ILinkFirst"), count = one.Get<int32_t>(u"m_ILinksNum");
                for (int32_t k = first; k < first + count; k++)
                    if (Same(Input(m, op, k).Get<std::u16string>(u"LinkDesc"), input))
                        return HasImpulse(m, op, k);
                return false;
            }
            return false;
        }
        void FireOfFirst(ScriptMachine& m, ScriptObject& op, int32_t which)
        {
            const ScriptArray& groups = Field<ScriptArray>(m, op, u"Groups");
            if (groups.count <= 0)
                return;
            const Members first = InList(m, op, u"Groups", groups, 0);
            if (which < first.Get<int32_t>(u"m_OLinksNum"))
                FireIf(m, op, first.Get<int32_t>(u"m_OLinkFirst") + which);
        }
        // 82A12E60: the variables of the first link of a name, if it has some
        const ScriptArray* VariablesOf(ScriptMachine& m, ScriptObject& op, const std::u16string& name)
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; i < links.count && !name.empty(); i++)
                if (const Members link = InList(m, op, u"VariableLinks", links, i); Same(link.Get<std::u16string>(u"LinkDesc"), name))
                {
                    const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                    return variables.count ? &variables : nullptr;
                }
            return nullptr;
        }

        // ---- What its film may know of it: names with values ----
        class DataList
        {
        public:
            explicit DataList(const ObjectVariable& list) : m_list(list) {}
            ~DataList() { DestroyValue(m_list, reinterpret_cast<std::byte*>(&all)); }
            DataList(const DataList&) = delete;
            DataList& operator=(const DataList&) = delete;
            Members operator[](int32_t i) const { return At(*m_machine, m_list, all, i); }
            static Members At(ScriptMachine& m, const ObjectVariable& list, const ScriptArray& all, int32_t i) { return Members(m, *list.element->structure, all.data + size_t(i) * list.element->element_size); }
            void Use(ScriptMachine& m) { m_machine = &m; }
            const ObjectVariable& Variable() const { return m_list; }

            ScriptArray all{};

        private:
            ScriptMachine* m_machine = nullptr;
            const ObjectVariable& m_list;
        };

        // Function 376 of a variable: its value as a text
        std::u16string ValueText(ScriptMachine& m, ScriptObject& variable)
        {
            const auto print = [](const char* how, auto... values) {
                char text[512];
                const int n = std::snprintf(text, sizeof(text), how, values...);
                return std::u16string(text, text + std::clamp(n, 0, int(sizeof(text)) - 1));
            };
            const auto is = [&](const char16_t* cls) { return Is(m, variable, cls); };
            const auto real = [&](const char16_t* name) { return double(Field<float>(m, variable, name)); };
            if (is(u"Engine.SeqVar_Bool")) // 826E9030
                return Field<int32_t>(m, variable, u"bValue") ? u"true" : u"false";
            if (is(u"Engine.SeqVar_RandomInt")) // 826D0248
                return print("%d..%d", Field<int32_t>(m, variable, u"Min"), Field<int32_t>(m, variable, u"Max"));
            if (is(u"Engine.SeqVar_Int")) // 826CFF90
                return print("%d", Field<int32_t>(m, variable, u"IntValue"));
            if (is(u"Engine.SeqVar_RandomFloat")) // 826CFEB0
                return print("%2.2f..%2.2f", real(u"Min"), real(u"Max"));
            if (is(u"Engine.SeqVar_Float")) // 826CFC00
                return print("%2.3f", real(u"FloatValue"));
            if (is(u"Engine.SeqVar_String")) // 826D0C40
                return Field<std::u16string>(m, variable, u"StrValue");
            for (const char16_t* other : { u"Engine.SeqVar_Player", u"Engine.SeqVar_ObjectList", u"Engine.SeqVar_Group", u"Engine.SeqVar_Character", u"Engine.SeqVar_Vector", u"Engine.SeqVar_Named", u"Engine.SeqVar_External",
                                           u"SHGame.SeqVar_WeatherSystemLevelInfo" })
                if (is(other))
                    throw NotWritten("what a puzzle knows of an unusual variable");
            if (is(u"Engine.SeqVar_Object")) // 826D0460
            {
                const ScriptObject* const object = Field<ScriptObject*>(m, variable, u"ObjValue");
                return object ? m.NameOf(object) : u"???";
            }
            return u"Undefined"; // 825CEB80
        }

        // Function 460, 82AD8200: the values of those that a list names; 82AEE110: of all that the step has
        void CollectData(ScriptMachine& m, ScriptObject& op, const ObjectVariable& list, ScriptArray& all)
        {
            const ScriptArray& own = Field<ScriptArray>(m, op, u"PuzzleData");
            if (IsRedeem(m, op))
                return CopyValue(list, reinterpret_cast<std::byte*>(&all), reinterpret_cast<const std::byte*>(&own));
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members one = DataList::At(m, list, all, i);
                const ScriptArray* const variables = VariablesOf(m, op, one.Get<std::u16string>(u"Name"));
                if (!variables)
                    continue;
                if (ScriptObject* const variable = m.Use(At(*variables, 0)))
                    one.Get<std::u16string>(u"Value") = ValueText(m, *variable);
                else if (own.count > 0)
                    throw ScriptError("a puzzle with a link to nothing, where the original looks for its value for ever");
            }
        }

        void SetResult(ScriptMachine& m, ScriptObject& op, const std::u16string& text) // 82AD73E8
        {
            const ScriptArray* const variables = VariablesOf(m, op, u"Result");
            ScriptObject* const variable = variables ? m.Use(At(*variables, 0)) : nullptr;
            if (!variable)
                return;
            if (Is(m, *variable, u"Engine.SeqVar_Float"))
                Field<float>(m, *variable, u"FloatValue") = ParseFloat(text);
            else if (Is(m, *variable, u"Engine.SeqVar_Int"))
                Field<int32_t>(m, *variable, u"IntValue") = ParseInt(text);
            else if (Is(m, *variable, u"Engine.SeqVar_String"))
                Field<std::u16string>(m, *variable, u"StrValue") = text;
        }

        // ---- What is kept of it ----
        std::u16string Identifier(ScriptMachine& m, ScriptObject& op) { return IsRedeem(m, op) ? u"__redeemcode__" : PathOf(m, &op); } // function 480: 82BFD0D8, 82AEE478
        std::u16string* Kept(ScriptMachine& m, ScriptObject& manager, const std::u16string& name, bool makes)
        {
            ScriptArray& store = Field<ScriptArray>(m, manager, u"Store");
            int32_t i = 0;
            while (i < store.count && !Same(InList(m, manager, u"Store", store, i).Get<std::u16string>(u"Identifier"), name))
                i++;
            if (i == store.count)
            {
                if (!makes)
                    return nullptr;
                InsertInArray(ElementOf(m, manager, u"Store"), store, i, 1);
            }
            const Members one = InList(m, manager, u"Store", store, i);
            if (makes)
                one.Get<std::u16string>(u"Identifier") = name;
            return &one.Get<std::u16string>(u"Data");
        }
        void Recall(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD63E0
        {
            if (ScriptObject* const manager = Manager(m, state))
            {
                const std::u16string* const kept = Kept(m, *manager, Identifier(m, op), false);
                Field<std::u16string>(m, op, u"Settings") = kept ? *kept : std::u16string();
            }
        }
        void Keep(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD5CC8
        {
            if (ScriptObject* const manager = Manager(m, state))
                *Kept(m, *manager, Identifier(m, op), true) = Field<std::u16string>(m, op, u"Settings");
        }
        std::u16string ReadSettings(ScriptMachine& m, EngineState& state, ScriptObject& op) // function 472, 82AD8F90
        {
            std::u16string& settings = Field<std::u16string>(m, op, u"Settings");
            if (settings.empty())
                Recall(m, state, op);
            if (Folded(settings).starts_with(kDone))
                Field<bool>(m, op, u"bSuccessful") = ParseInt(settings.substr(kDone.size(), 1)) == 1;
            return settings;
        }
        void WriteSettings(ScriptMachine& m, EngineState& state, ScriptObject& op, std::u16string text) // function 476
        {
            if (Folded(text).starts_with(kDone))
                text.erase(0, std::min(kDone.size() + 2, text.size())); // "__done=1|"
            Field<std::u16string>(m, op, u"Settings") = std::u16string(kDone) + (Field<bool>(m, op, u"bSuccessful") ? u"1|" : u"0|") + text;
            Keep(m, state, op);
        }

        // ---- The camera ----
        void HidePerson(ScriptMachine& m, EngineState& state, bool hide) // 82AD8E88
        {
            ScriptObject* const person = Person(m, state);
            if (!person)
                return;
            if (bool& hidden = Field<bool>(m, *person, u"bHidden"); hidden != hide)
            {
                hidden = hide;
                Field<bool>(m, *person, u"bNetDirty") = true;
                MarkActor(m, state, *person, Change::Everything); // 824AB1B0
            }
            bool in_hand = false;
            ScriptObject* const lamp = LampOf(m, *person, in_hand);
            if (!lamp)
                return;
            const bool on = hide ? false : state.lamp_before_puzzle;
            state.lamp_before_puzzle = hide && IsGadgetOn(m, *lamp);
            SwitchLamp(m, state, *lamp, on, false);
        }
        void FadePerson(ScriptMachine& m, EngineState& state, bool goes_on, float strength)
        {
            if (ScriptObject* const person = Person(m, state))
            {
                ScriptObject* const effect = m.Use(Field<ScriptObject*>(m, *person, u"DitherEffect"));
                if (!effect)
                    throw ScriptError("a player without the effect that hides them");
                FadeIntoPoints(m, *effect, goes_on, strength);
            }
        }

        void LookAt(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& camera) // 82AD8548
        {
            const Members observer = Inside(m, op, u"PuzzleObserver");
            if (observer.Get<ScriptObject*>(u"CameraMode") || observer.Get<ScriptObject*>(u"CameraActor"))
                return;
            ScriptObject* const target = m.Use(At(Field<ScriptArray>(m, op, u"Targets"), 0));
            if (ScriptObject* const through = As(m, target, u"Engine.CameraActor"))
            {
                FadePerson(m, state, false, 1.0f);
                LookThrough(m, camera, through, {}); // the original also says that this picture has nothing to do with the last
                observer.Get<ScriptObject*>(u"CameraActor") = through;
                return HidePerson(m, state, true);
            }
            ScriptObject* const thing = As(m, target, u"Engine.Actor");
            if (!thing)
                return;
            if (Field<bool>(m, camera, u"bCameraStateFrozen"))
                return m.Warn("a puzzle cannot move the player's camera, which stands still");
            ScriptObject* const before = ActiveMode(m, camera);
            if (!before)
                throw ScriptError("a camera without a way to look");
            observer.Get<ScriptObject*>(u"OldCameraModeClass") = Field<ScriptObject*>(m, *before, u"Class");
            ScriptObject* const linked = LinkCamera(m, state, camera, observer.Get<float>(u"BlendInTime"));
            observer.Get<ScriptObject*>(u"CameraMode") = linked;
            if (!linked)
                throw ScriptError("a camera that cannot be linked to something");
            LinkTo(m, *linked, *thing, observer.Get<Vector>(u"LocationOffset"), observer.Get<Rotator>(u"RotationOffset"));
            Freeze(m, camera, true);
            HidePerson(m, state, true);
        }

        void LookBack(ScriptMachine& m, EngineState& state, ScriptObject& op, ScriptObject& camera) // 82AD87B0
        {
            const Members observer = Inside(m, op, u"PuzzleObserver");
            if (StateOf(m, op) == kShows || Inside(m, op, u"AnimData").Get<ScriptArray>(u"Stack").count > 0 || observer.Get<bool>(u"bDeactivating"))
                return;
            if (ScriptObject* const through = observer.Get<ScriptObject*>(u"CameraActor"))
            {
                LookAway(m, state, camera, through, {});
                FadePerson(m, state, true, 0.0f);
            }
            else if (observer.Get<ScriptObject*>(u"CameraMode"))
            {
                Freeze(m, camera, false);
                SetMode(m, state, camera, observer.Get<ScriptObject*>(u"OldCameraModeClass"), observer.Get<float>(u"BlendOutTime"));
                Freeze(m, camera, true);
            }
            else
                return;
            HidePerson(m, state, false);
            observer.Get<bool>(u"bDeactivating") = true;
        }
        void LookBack(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            if (ScriptObject* const camera = HasTargets(m, op) ? Camera(m, state) : nullptr)
                LookBack(m, state, op, *camera);
        }

        float WeightOf(ScriptMachine& m, ScriptObject& camera, const ScriptObject* through) // 82B492B0
        {
            const ScriptArray& all = Field<ScriptArray>(m, camera, u"CameraActors");
            float most = 0.0f;
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, camera, u"CameraActors", all, i); one.Get<ScriptObject*>(u"CameraActor") == through)
                    if (const float weight = one.Get<float>(u"Weight"); !(most - weight >= 0.0f))
                        most = weight;
            return most;
        }
        bool StillLooksBack(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD8968
        {
            const Members observer = Inside(m, op, u"PuzzleObserver");
            bool& busy = observer.Get<bool>(u"bDeactivating");
            ScriptObject* const camera = busy ? Camera(m, state) : nullptr;
            if (!camera)
                return false;
            ScriptObject*& through = observer.Get<ScriptObject*>(u"CameraActor");
            ScriptObject*& before = observer.Get<ScriptObject*>(u"OldCameraModeClass");
            if (through)
                busy = WeightOf(m, *camera, through) > 0.0f;
            else if (!before)
                return false;
            else
            {
                ScriptObject* const mode = ActiveMode(m, *camera);
                busy = mode && Field<ScriptObject*>(m, *mode, u"Class") == before && Field<float>(m, *mode, u"Weight") < 1.0f;
            }
            if (!busy)
            {
                before = observer.Get<ScriptObject*>(u"CameraMode") = through = nullptr;
                Freeze(m, *camera, false);
            }
            return busy;
        }

        // ---- The films that move it ----
        void StopFilm(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD8D98
        {
            const Members films = Inside(m, op, u"AnimData");
            ScriptObject*& now = films.Get<ScriptObject*>(u"Inst");
            if (!now)
                return;
            if (Camera(m, state))
                StopCameraFilm(m, state, *m.Use(now));
            std::u16string &group = films.Get<std::u16string>(u"Group"), &name = films.Get<std::u16string>(u"Name");
            if (!name.empty())
                FireNamedOf(m, op, group, name + u" Stop");
            group.clear(), name.clear();
            now = nullptr;
            ResizeArray(films.ElementOf(u"Stack"), films.Get<ScriptArray>(u"Stack"), 0);
        }
        void NextFilm(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD8B98
        {
            const Members films = Inside(m, op, u"AnimData");
            ScriptArray& stack = films.Get<ScriptArray>(u"Stack");
            const int32_t left = stack.count;
            if (!left)
                return LookBack(m, state, op);
            ScriptObject* const camera = HasTargets(m, op) ? Camera(m, state) : nullptr;
            if (!camera)
                return;
            CameraFilm how;
            while (stack.count > 0 && !how.film)
            {
                const Members one = films.InList(u"Stack", 0);
                how = { one.Get<ScriptObject*>(u"CameraAnim"), one.Get<float>(u"BlendInTime"), one.Get<float>(u"BlendOutTime"), left == 1 && StateOf(m, op) == kShows, one.Get<float>(u"Duration") };
                RemoveFromArray(films.ElementOf(u"Stack"), stack, 0, 1);
            }
            if (!how.film)
                return;
            std::u16string& name = films.Get<std::u16string>(u"Name");
            name = m.NameOf(how.film);
            films.Get<ScriptObject*>(u"Inst") = PlayCameraFilm(m, state, *camera, how);
            FireNamedOf(m, op, films.Get<std::u16string>(u"Group"), name + u" Start");
        }
        void StartFilms(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD8AB0
        {
            ScriptObject* const screen = ScreenIn(m, op);
            if (!screen || !HasTargets(m, op) || StateOf(m, op) == kSolvedSoon)
                return;
            StopFilm(m, state, op);
            const auto take = [&](const char16_t* group, const char16_t* list) {
                const Members films = Inside(m, op, u"AnimData");
                films.Get<std::u16string>(u"Group") = group;
                CopyValue(VariableOf(m, films.Type(), u"Stack"), reinterpret_cast<std::byte*>(&films.Get<ScriptArray>(u"Stack")), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, op, list)));
            };
            switch (StateOf(m, op))
            {
            case kSolved: take(u"Success Anims", Field<ScriptArray>(m, op, u"PuzzleSuccessCameraAnims").count ? u"PuzzleSuccessCameraAnims" : u"PuzzleLeaveCameraAnims"); break;
            case kClosed: take(u"Leave Anims", u"PuzzleLeaveCameraAnims"); break;
            case kShows:
                if (Field<bool>(m, *screen, u"bIsFocused"))
                    take(u"Entry Anims", u"PuzzleEntryCameraAnims");
                break;
            default: break;
            }
            NextFilm(m, state, op);
        }

        // ---- How it goes ----
        void SetState(ScriptMachine& m, EngineState& state, ScriptObject& op, uint8_t to, bool fires) // 82AD78D0
        {
            const uint8_t old = std::exchange(StateOf(m, op), to);
            if (old == to)
                return;
            if (to == kPutAside)
                SetFocus(m, state, op, false);
            else if (fires && old != kSolvedSoon)
                FireOfFirst(m, op, to == kSolvedSoon && old != kSolved ? int32_t(kSolved) : int32_t(to));
            StartFilms(m, state, op);
        }

        void Solve(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD7800
        {
            constexpr float kNow = 0x1.5798eep-27f; // 1e-8
            const bool now = std::fabs(Field<float>(m, op, u"SuccessDelay")) < kNow;
            if (StateOf(m, op) < kSolved)
                SetResult(m, op, Field<std::u16string>(m, op, u"Result"));
            if (now)
                SetFocus(m, state, op, false);
            SetState(m, state, op, now ? kSolved : kSolvedSoon, !Field<bool>(m, op, u"bSuccessful"));
        }

        void UnlockThings(ScriptMachine& m, EngineState& state, ScriptObject& pickups, int32_t code) // 82C3AD90
        {
            if (Field<bool>(m, pickups, u"m_Unlocked"))
                return;
            const ScriptArray& records = Field<ScriptArray>(m, pickups, u"m_UnlockableRecords");
            const auto record = [&](int32_t i) { return InList(m, pickups, u"m_UnlockableRecords", records, i); };
            for (int32_t i = 0; i < records.count; i++)
                record(i).Get<bool>(u"m_Unlocked") = record(i).Get<int32_t>(u"m_Code") == code;
            std::vector<ScriptObject*> places = ActorsOf(m, state, u"SHGame.SHPickupFactory");
            std::ranges::reverse(places);
            for (ScriptObject* const place : places)
            {
                ScriptObject* const what = m.Use(Field<ScriptObject*>(m, *place, u"m_ItemDef"));
                if (!what)
                    continue;
                const std::u16string id = Inside(m, *what, u"m_Data").Get<std::u16string>(u"m_ID");
                for (int32_t i = 0; i < records.count; i++)
                    if (record(i).Get<bool>(u"m_Unlocked") && Same(record(i).Get<std::u16string>(u"m_ID"), id))
                    {
                        AppearIn(m, state, *place, 0, false);
                        break;
                    }
            }
            Field<bool>(m, pickups, u"m_Unlocked") = true;
        }

        void Accomplished(ScriptMachine& m, EngineState& state, ScriptObject& op, const std::u16string& result) // function 456, 82AD7770 and 82AEE3B0
        {
            if (IsRedeem(m, op) && state.pickups)
            {
                const ScriptArray& codes = Field<ScriptArray>(m, op, u"PuzzleData");
                for (int32_t i = 0; i < codes.count; i++)
                    if (Same(InList(m, op, u"PuzzleData", codes, i).Get<std::u16string>(u"Value"), result))
                    {
                        UnlockThings(m, state, *state.pickups, i);
                        break;
                    }
            }
            if (StateOf(m, op) >= kSolved)
                return;
            Field<std::u16string>(m, op, u"Result") = result;
            Field<float>(m, op, u"SuccessDelay") = Field<bool>(m, op, u"bSuccessful") ? 0.0f : Field<float>(m, op, u"PuzzleSuccessDelay");
            Solve(m, state, op);
            Field<bool>(m, op, u"bSuccessful") = true;
            WriteSettings(m, state, op, Field<std::u16string>(m, op, u"Settings"));
        }

        void Closed(ScriptMachine& m, EngineState& state, ScriptObject& op) // function 452, 82AD76C0
        {
            if (Field<bool>(m, op, u"bSuccessful"))
                return Accomplished(m, state, op, std::u16string(Field<std::u16string>(m, op, u"Result")));
            if (StateOf(m, op) >= kClosed)
                return;
            SetFocus(m, state, op, false);
            SetState(m, state, op, kClosed, true);
        }

        // 82A38468: calls a function of its film
        void CallFilm(ScriptMachine& m, EngineState& state, ScriptObject& client, const std::u16string& name, Answers values)
        {
            ScriptObject* const screen = ScreenOf(m, client);
            ScriptObject* const movie = screen ? m.Use(Field<ScriptObject*>(m, *screen, u"Movie")) : nullptr;
            values.insert(values.begin(), Flash::Value(name));
            if (movie)
                TellFilm(m, state, *movie, u"call", values);
        }

        void ShowEffects(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD83F8
        {
            ScriptObject* const screen = ScreenIn(m, op);
            const Members effects = Inside(m, op, u"PuzzlePostProcess");
            ScriptObject* const chain = effects.Get<ScriptObject*>(u"PostProcess");
            ScriptObject* const pictures = screen && chain ? PicturesOnScreen(m, state) : nullptr;
            if (!pictures)
                return;
            if (Field<bool>(m, *screen, u"bIsFocused"))
                ShowPicture(m, state, *pictures, chain, effects.Get<float>(u"GlobalBlendTime"), false, false, 0);
            else
                EndPicture(m, state, *pictures, chain);
        }

        void FocusChanged(ScriptMachine& m, EngineState& state, ScriptObject& op, bool focused) // function 464, 82AD8040 and 82AEE488
        {
            if (IsRedeem(m, op) && focused && Field<bool>(m, op, u"bSuccessful"))
                if (ScriptObject* const screen = ScreenIn(m, op))
                    if (ScriptObject* const client = m.Use(Field<ScriptObject*>(m, *screen, u"Client")))
                        CallFilm(m, state, *client, u"DisableInput", {});
            ShowEffects(m, state, op);
            StartFilms(m, state, op);
            if (ScriptObject* const camera = HasTargets(m, op) ? Camera(m, state) : nullptr) // 82AD84C8
                focused ? LookAt(m, state, op, *camera) : LookBack(m, state, op, *camera);
            if (ScriptObject* const manager = Manager(m, state))
                if (std::u16string& active = Field<std::u16string>(m, *manager, u"ActivePuzzle"); active.empty() || Same(active, PathOf(m, &op)))
                {
                    active = focused ? PathOf(m, &op) : std::u16string();
                    Field<bool>(m, *manager, u"bCountTime") = focused && Field<bool>(m, PuzzleOf(m, op) ? *m.Use(PuzzleOf(m, op)) : throw ScriptError("a puzzle without its screen"), u"bCountIntoStats");
                }
            if (focused)
                state.forgets_pressed_keys = true;
        }

        void Forget(ScriptMachine& m, ScriptObject& op, bool latent) // 82AD8398
        {
            ScriptObject& usual = *m.DefaultObject(m.World().Refer(op.type->id.package, op.type->id.object));
            StateOf(m, op) = StateOf(m, usual);
            Field<float>(m, op, u"SuccessDelay") = Field<float>(m, usual, u"SuccessDelay");
            Field<std::u16string>(m, op, u"Result") = Field<std::u16string>(m, usual, u"Result");
            Field<uint8_t>(m, op, u"RequestedFocus") = Field<uint8_t>(m, usual, u"RequestedFocus");
            Field<bool>(m, op, u"bLatentExecution") = latent;
        }

        // What the screen tells, by its variables, and the functions here that hear it
        constexpr std::pair<const char16_t*, const char16_t*> kHears[] = { { u"__NotifyClose__Delegate", u"NotifyClose" }, { u"__NotifyAccomplished__Delegate", u"NotifyAccomplished" },
            { u"__NotifyCollectData__Delegate", u"NotifyCollectData" }, { u"__NotifyFocusChanged__Delegate", u"NotifyFocusChanged" }, { u"__NotifyFireEvent__Delegate", u"NotifyFireEvent" },
            { u"__NotifyReadSettings__Delegate", u"NotifyReadSettings" }, { u"__NotifyWriteSettings__Delegate", u"NotifyWriteSettings" } };

        void Start(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD79D0
        {
            // The others make room for it
            ScriptObject* const graph = !state.levels.empty() && !state.levels[0].graphs.empty() ? state.levels[0].graphs[0] : nullptr;
            for (ScriptObject* const other : graph ? AllInside(m, graph, u"SHGame.SeqAct_Puzzle") : std::vector<ScriptObject*>())
            {
                if (const uint8_t now = StateOf(m, *other); other == &op || now == kNone || now == kPutAside || now == kNever)
                    continue;
                StopFilm(m, state, *other);
                LookBack(m, state, *other);
                SetState(m, state, *other, kPutAside, true);
            }
            Forget(m, op, true);
            if (ScriptObject* const screens = Screens(m, state))
                Field<ScriptObject*>(m, op, u"Screen") = As(m, OpenScreen(m, state, *screens, PuzzleOf(m, op), nullptr), kScreen);
            ScriptObject* const screen = ScreenIn(m, op);
            if (!screen)
                return;
            for (const auto& [variable, function] : kHears)
                Field<ScriptDelegate>(m, *screen, variable) = { &op, m.NameFrom(function) };
            SetState(m, state, op, kShows, true); // function 448
        }

        void Activate(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD64B0
        {
            if (!Manager(m, state) || Inside(m, op, u"PuzzleObserver").Get<bool>(u"bDeactivating"))
                return;
            if (!PuzzleOf(m, op) || !HasInput(m, op, kShow))
            {
                Field<bool>(m, op, u"bActive") = false;
                return;
            }
            for (int32_t i = 0; i < Outputs(m, op); i++)
                Output(m, op, i).Get<bool>(u"bHasImpulse") = false;
            Start(m, state, op);
        }

        void EmptyData(ScriptMachine& m, ScriptObject& op) { ResizeArray(ElementOf(m, op, u"PuzzleData"), Field<ScriptArray>(m, op, u"PuzzleData"), 0); }
        void TakeCodes(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEE2A8
        {
            EmptyData(m, op);
            if (!state.pickups || Field<bool>(m, *state.pickups, u"m_Unlocked"))
                return;
            const ScriptArray& codes = Field<ScriptArray>(m, *state.pickups, u"m_UnlockingCodes");
            ScriptArray& data = Field<ScriptArray>(m, op, u"PuzzleData");
            InsertInArray(ElementOf(m, op, u"PuzzleData"), data, 0, codes.count + 1); // the last one stays empty
            for (int32_t i = 0; i < codes.count; i++)
            {
                const Members one = InList(m, op, u"PuzzleData", data, i);
                one.Get<std::u16string>(u"Name") = u"code" + Number(i + 1);
                one.Get<std::u16string>(u"Value") = TextIn(codes, i);
            }
        }

        bool MenuIsOpen(ScriptMachine& m, ScriptObject& screens) // 82ADE530 with 82AD7F28
        {
            const ScriptArray& pile = Field<ScriptArray>(m, screens, u"Screens");
            for (int32_t i = 0; i < pile.count; i++)
                if (As(m, InList(m, screens, u"Screens", pile, i).Get<ScriptObject*>(u"Screen"), u"SHGame.GuiScreen_Frontend"))
                    return true;
            return false;
        }
        void GainFocus(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD7F70
        {
            ScriptObject* const screens = Screens(m, state);
            if (!screens || MenuIsOpen(m, *screens))
                return;
            if (ScriptObject* const puzzle = m.Use(PuzzleOf(m, op)); puzzle && Field<bool>(m, *puzzle, u"bAutoReset"))
            {
                Forget(m, op, Field<bool>(m, op, u"bLatentExecution"));
                Field<bool>(m, op, u"bSuccessful") = false;
            }
            FocusScreen(m, *screens, PuzzleOf(m, op), true);
            SetState(m, state, op, kShows, false);
        }

        // 82AD6888: the level's script does something in the film, as soon as it is there
        void DoActions(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject *const puzzle = m.Use(PuzzleOf(m, op)), *const screen = ScreenIn(m, op);
            ScriptObject* const client = puzzle && screen ? m.Use(Field<ScriptObject*>(m, *screen, u"Client")) : nullptr;
            if (!client)
                return;
            ScriptArray& pending = Field<ScriptArray>(m, op, u"PendingActions");
            const ScriptArray& links = Field<ScriptArray>(m, *puzzle, u"ActionLinks");
            for (int32_t i = 0; i < links.count; i++)
                if (HasInputOf(m, op, u"Actions", TextIn(links, i)))
                {
                    InsertInArray(ElementOf(m, op, u"PendingActions"), pending, pending.count, 1);
                    TextIn(pending, pending.count - 1) = InSmallLetters(TextIn(links, i));
                }
            while (Field<bool>(m, *screen, u"bIsLoaded") && pending.count > 0)
            {
                CallFilm(m, state, *client, std::u16string(TextIn(pending, 0)), {});
                RemoveFromArray(ElementOf(m, op, u"PendingActions"), pending, 0, 1);
            }
        }

        bool Update(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds) // 82AD65F0
        {
            if (!Manager(m, state))
                return true;
            uint8_t& wanted = Field<uint8_t>(m, op, u"RequestedFocus");
            if (wanted == kNothing)
                wanted = HasInput(m, op, kGain) ? kGain : HasInput(m, op, kLose) ? kLose : kNothing;

            const Members films = Inside(m, op, u"AnimData");
            bool busy = false;
            if (ScriptObject* const now = m.Use(films.Get<ScriptObject*>(u"Inst")))
            {
                busy = !Field<bool>(m, *now, u"bFinished");
                if (!busy)
                {
                    // Ending one also drops those that would follow
                    StopFilm(m, state, op);
                    if (films.Get<ScriptArray>(u"Stack").count)
                        NextFilm(m, state, op), busy = true;
                    else
                        LookBack(m, state, op);
                }
            }
            if (!busy)
            {
                if (StillLooksBack(m, state, op))
                    return false;
                if (HasInput(m, op, kHide) && !HasInput(m, op, kShow))
                {
                    SetState(m, state, op, kPutAside, true);
                    return false;
                }
                if (HasInput(m, op, kShow) && StateOf(m, op) == kPutAside)
                {
                    StateOf(m, op) = kShows;
                    StartFilms(m, state, op);
                    return false;
                }
            }
            if (StateOf(m, op) == kPutAside)
                return !busy;
            if (wanted == kGain)
                GainFocus(m, state, op);
            else if (wanted == kLose)
                SetFocus(m, state, op, false);
            wanted = kNothing;
            DoActions(m, state, op);
            if (busy || StateOf(m, op) != kSolvedSoon)
                return false;
            if (float& left = Field<float>(m, op, u"SuccessDelay"); left > 0.0f)
            {
                const float then = left - seconds;
                left = -then >= 0.0f ? 0.0f : then;
            }
            else
                Solve(m, state, op);
            return false;
        }

        void End(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD7DD0
        {
            SetState(m, state, op, kNone, true);
            if (ScriptObject* const screen = ScreenIn(m, op))
                for (const auto& [variable, function] : kHears)
                    Field<ScriptDelegate>(m, *screen, variable) = {};
            if (ScriptObject* const screens = Screens(m, state))
                CloseScreen(m, state, *screens, PuzzleOf(m, op), true);
            Field<ScriptObject*>(m, op, u"Screen") = nullptr;
            Forget(m, op, false);
        }

        void FireAll(ScriptMachine& m, ScriptObject& op) // 826D4858
        {
            if (Field<bool>(m, op, u"bAutoActivateOutputLinks"))
                for (int32_t i = 0; i < Outputs(m, op); i++)
                    Fire(Output(m, op, i));
        }

        // ---- Puzzles without a film: only the time that they take is counted ----
        bool IsActive(ScriptMachine& m, ScriptObject& manager, ScriptObject& op) { return Same(Field<std::u16string>(m, manager, u"ActivePuzzle"), PathOf(m, &op)); }
        void StartCounting(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD6008
        {
            ScriptObject* const manager = HasInput(m, op, 0) ? Manager(m, state) : nullptr;
            if (manager && Field<std::u16string>(m, *manager, u"ActivePuzzle").empty())
            {
                Field<std::u16string>(m, *manager, u"ActivePuzzle") = PathOf(m, &op);
                Field<bool>(m, *manager, u"bCountTime") = true;
            }
            CallTargets(m, state, op);
        }
        bool HasCounted(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD6170
        {
            ScriptObject* const manager = HasInput(m, op, 1) ? nullptr : Manager(m, state);
            return !manager || !IsActive(m, *manager, op);
        }
        void EndCounting(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD60B8
        {
            if (ScriptObject* const manager = Manager(m, state); manager && IsActive(m, *manager, op))
            {
                Field<bool>(m, *manager, u"bCountTime") = false;
                Field<std::u16string>(m, *manager, u"ActivePuzzle").clear();
            }
            FireAll(m, op);
        }

        // ---- Books that lie around ----
        enum BookState : uint8_t
        {
            kShut,
            kOpen,
            kNotOpened,
        };
        uint8_t& BookStateOf(ScriptMachine& m, ScriptObject& op) { return Field<uint8_t>(m, op, u"BookState"); }

        ScriptObject& MakeBook(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEB638
        {
            constexpr uint64_t kOfOneRun = uint64_t(1) << 46;
            const auto make = [&](const char16_t* kind, ScriptObject& outer) -> ScriptObject& {
                ScriptObject* const cls = Field<ScriptObject*>(m, op, kind);
                ScriptObject* const made = cls ? m.MakeObject(cls->stored, &outer, {}, nullptr, kOfOneRun, nullptr, true) : nullptr;
                return made ? *made : throw ScriptError("a book of no kind");
            };
            ScriptObject& book = make(u"BookClass", op);
            if (const ScriptName name = Field<ScriptName>(m, op, u"Identifier"); Field<bool>(m, op, u"bUserCanKeep") && name != ScriptName{})
            {
                Field<ScriptName>(m, book, u"Identifier") = name;
                Field<uint8_t>(m, book, u"Type") = 1;
            }
            ScriptObject& content = make(u"BookContentClass", book);
            if (Is(m, content, u"SHGame.BookContent")) // function 360, 82AEB208
            {
                CopyValue(VariableOf(m, *content.type, u"Records"), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, content, u"Records")), reinterpret_cast<const std::byte*>(&Field<ScriptArray>(m, op, u"Data")));
                if (ScriptObject* const world = WorldInfo(state))
                    Field<int32_t>(m, content, u"TimeStamp") = int32_t(Field<float>(m, *world, u"RealTimeSeconds"));
                Field<bool>(m, content, u"bDirty") = true;
            }
            AddContent(m, state, book, &content);
            return book;
        }

        bool OpenBookOf(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEB4A8
        {
            ScriptObject* const shelf = ShelfOf(m, state);
            if (!shelf)
                return false;
            ScriptObject* found = FindBook(m, *shelf, Field<ScriptName>(m, op, u"Identifier"));
            Field<ScriptObject*>(m, op, u"Book") = found = found ? found : &MakeBook(m, state, op);
            const bool opens = AskForBook(m, state, *shelf, found, {});
            BookStateOf(m, op) = opens ? kOpen : kNotOpened;
            if (opens)
            {
                Field<ScriptDelegate>(m, *shelf, u"__NotifyClosed__Delegate") = { &op, m.NameFrom(u"OnBookClosed") };
                Field<ScriptDelegate>(m, *shelf, u"__NotifyOpenFailed__Delegate") = { &op, m.NameFrom(u"OnBookOpenFailed") };
            }
            return opens;
        }
        void StartReading(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEB270
        {
            Field<bool>(m, op, u"bLatentExecution") = false;
            if (HasInput(m, op, 0))
                Field<bool>(m, op, u"bLatentExecution") = OpenBookOf(m, state, op);
            else if (HasInput(m, op, 1))
                BookStateOf(m, op) = kShut;
            CallTargets(m, state, op);
        }
        void EndReading(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AEB308
        {
            FireAll(m, op);
            ScriptObject*& book = Field<ScriptObject*>(m, op, u"Book");
            ScriptObject* const shelf = ShelfOf(m, state);
            if (shelf)
            {
                Field<ScriptDelegate>(m, *shelf, u"__NotifyClosed__Delegate") = Field<ScriptDelegate>(m, *shelf, u"__NotifyOpenFailed__Delegate") = {};
                if (const ScriptName name = Field<ScriptName>(m, op, u"Identifier"); book)
                    CloseOnShelf(m, state, *shelf, book);
                else if (name != ScriptName{})
                    CloseOnShelf(m, state, *shelf, FindBook(m, *shelf, name)); // function 316, 82AE8B00
            }
            if (BookStateOf(m, op) == kNotOpened)
                FireIf(m, op, 2);
            else if (book && shelf)
                FireIf(m, op, HasBook(m, *shelf, Field<ScriptName>(m, *m.Use(book), u"Identifier")) ? 1 : 0);
            book = nullptr;
            BookStateOf(m, op) = kShut;
        }

        // ---- What its film asks for ----
        // The function that a variable of the screen names; whether there is one
        bool Say(ScriptMachine& m, ScriptObject& screen, const char16_t* variable, const std::function<void(const ScriptFunction&, std::byte*)>& fill, const std::function<void(const ScriptFunction&, const std::byte*)>& read = {})
        {
            return CallNamed(m, screen, Field<ScriptDelegate>(m, screen, variable), fill, read);
        }
        bool SayText(ScriptMachine& m, ScriptObject& screen, const char16_t* variable, const std::u16string& text)
        {
            return Say(m, screen, variable, [&](const ScriptFunction& f, std::byte* values) { *reinterpret_cast<std::u16string*>(values + f.parameters.at(0)->offset) = text; });
        }
        std::u16string DataText(ScriptMachine& m, ScriptObject& screen) // 82AD5760, 82AD5000
        {
            const ScriptFunction* const asks = m.FindFunction(screen, m.NameFrom(u"NotifyCollectData"));
            if (!asks)
                throw ScriptError("a puzzle whose screen cannot ask");
            DataList data(*asks->parameters.at(0));
            data.Use(m);
            if (const ScriptArray& names = Field<ScriptArray>(m, screen, u"DataLinks"); names.count > 0)
            {
                InsertInArray(*data.Variable().element, data.all, 0, names.count);
                for (int32_t i = 0; i < names.count; i++)
                    data[i].Get<std::u16string>(u"Name") = TextIn(names, i);
                Say(
                    m, screen, u"__NotifyCollectData__Delegate",
                    [&](const ScriptFunction& f, std::byte* values) { CopyValue(*f.parameters.at(0), values + f.parameters[0]->offset, reinterpret_cast<const std::byte*>(&data.all)); },
                    [&](const ScriptFunction& f, const std::byte* values) { CopyValue(data.Variable(), reinterpret_cast<std::byte*>(&data.all), values + f.parameters.at(0)->offset); });
            }
            std::u16string text;
            for (int32_t i = 0; i < data.all.count; i++)
                text += InSmallLetters(data[i].Get<std::u16string>(u"Name")) + u"=" + data[i].Get<std::u16string>(u"Value") + u"|";
            return text;
        }
        void Hint(ScriptMachine& m, EngineState& state, ScriptObject& client, const ScriptArray& names) // 82AD52A0
        {
            ScriptObject *const hud = Notices(m, state), *const screen = hud ? ScreenOf(m, client, kScreen) : nullptr;
            if (!screen)
                return;
            ScriptArray& hints = Field<ScriptArray>(m, *screen, u"Hints");
            ResizeArray(ElementOf(m, *screen, u"Hints"), hints, names.count);
            for (int32_t i = 0; i < names.count; i++)
                reinterpret_cast<ScriptName*>(hints.data)[i] = m.NameFrom(TextIn(names, i));
            if (const std::vector<Members> actions = PuzzleActions(m, *screen); !actions.empty())
            {
                ClearHudActions(m, *hud);
                GiveHudActions(m, *hud, actions);
            }
        }
    }

    // ---- The steps ----
    bool ActivatePuzzleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82AEE1D0: TakeCodes(m, state, op); [[fallthrough]]; // RedeemCode
        case 0x82AD64B0: Activate(m, state, op); return true;
        case 0x82AD6008: StartCounting(m, state, op); return true;
        case 0x82AEB270: StartReading(m, state, op); return true;
        default: return false;
        }
    }

    std::optional<bool> UpdatePuzzleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x82AD65F0: return Update(m, state, op, seconds);
        case 0x82AD6170: return HasCounted(m, state, op);
        case 0x82AEB460: return !Field<ScriptObject*>(m, op, u"Book") || HasInput(m, op, 1) || BookStateOf(m, op) != kOpen;
        default: return std::nullopt;
        }
    }

    bool DeactivatePuzzleStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82AEE218: EmptyData(m, op); [[fallthrough]]; // RedeemCode
        case 0x82AD65B0:
            FireAll(m, op);
            if (Manager(m, state))
                End(m, state, op);
            return true;
        case 0x82AD60B8: EndCounting(m, state, op); return true;
        case 0x82AEB308: EndReading(m, state, op); return true;
        default: return false;
        }
    }

    void PuzzleLoaded(ScriptMachine& m, EngineState& state, ScriptObject& op) { Recall(m, state, op); } // 82AD69E0
    void PuzzleGoes(ScriptMachine& m, EngineState& state, ScriptObject& op) // 82AD6A58, 82AEE268
    {
        if (IsRedeem(m, op))
            EmptyData(m, op);
        Keep(m, state, op);
    }

    // ---- The screen ----
    void PuzzleFocusChanged(ScriptMachine& m, EngineState& state, ScriptObject& screen, bool had, bool has)
    {
        ScriptObject* const client = Field<ScriptObject*>(m, screen, u"Movie") ? As(m, Field<ScriptObject*>(m, screen, u"Client"), u"SHGame.GuiClient_Puzzle") : nullptr;
        if (!client)
            return;
        CallFilm(m, state, *client, u"UpdateInputFocus", { Flash::Value(Field<bool>(m, screen, u"bCaptureInput")) });
        Field<bool>(m, screen, u"bIsFocused") = has;
        if (had != has)
            Say(m, screen, u"__NotifyFocusChanged__Delegate", [&](const ScriptFunction& f, std::byte* values) { *reinterpret_cast<bool*>(values + f.parameters.at(0)->offset) = has; });
    }

    bool PuzzleCommand(ScriptMachine& m, EngineState& state, ScriptObject& screen, const std::u16string& command, const std::u16string& values)
    {
        if (Same(command, u"Cancel"))
            return Say(m, screen, u"__NotifyClose__Delegate", [](const ScriptFunction&, std::byte*) {});
        if (!Same(command, u"Accomplished"))
            return false;
        int32_t& times = Field<int32_t>(m, screen, u"SolvedTimes");
        if (Field<bool>(m, screen, u"bCountIntoStats") && !times)
            if (ScriptObject* const all = Statistics(m, state))
                AddToWholeStatistic(m, *all, m.NameFrom(u"puzzles.accomplished"), 1);
        if (SayText(m, screen, u"__NotifyAccomplished__Delegate", values))
            return true;
        times++;
        return false;
    }

    std::vector<Members> PuzzleActions(ScriptMachine& m, ScriptObject& screen)
    {
        std::vector<Members> found;
        if (!Field<bool>(m, screen, u"bIsFocused"))
            return found;
        const ScriptArray &hints = Field<ScriptArray>(m, screen, u"Hints"), &all = Field<ScriptArray>(m, screen, u"Actions");
        for (int32_t i = 0; i < hints.count; i++)
            for (int32_t k = 0; k < all.count; k++)
                if (const Members one = InList(m, screen, u"Actions", all, k); one.Get<ScriptName>(u"Ident") == reinterpret_cast<const ScriptName*>(hints.data)[i])
                {
                    found.push_back(one);
                    break;
                }
        return found;
    }

    void RegisterPuzzles(ScriptMachine& machine, EngineState& state)
    {
        const auto step = [&](const char16_t* name, auto native) {
            for (const char16_t* cls : { u"SHGame.SeqAct_Puzzle.", u"SHGame.SeqAct_RedeemCode." })
                machine.Register(std::u16string(cls) + name, native);
        };
        step(u"NotifyOpen", [&state](NativeCall& call) { SetState(call.machine, state, *call.self, kShows, true); });
        step(u"NotifyClose", [&state](NativeCall& call) { Closed(call.machine, state, *call.self); });
        step(u"NotifyAccomplished", [&state](NativeCall& call) { Accomplished(call.machine, state, *call.self, std::u16string(call.Get<std::u16string>(0))); });
        step(u"NotifyCollectData", [](NativeCall& call) { CollectData(call.machine, *call.self, *call.function.parameters[0], call.Get<ScriptArray>(0)); });
        step(u"NotifyFocusChanged", [&state](NativeCall& call) { FocusChanged(call.machine, state, *call.self, call.Get<bool>(0)); });
        step(u"NotifyFireEvent", [](NativeCall& call) { FireNamedOf(call.machine, *call.self, u"Actions", call.Get<std::u16string>(0)); });
        step(u"NotifyReadSettings", [&state](NativeCall& call) { call.Get<std::u16string>(0) = ReadSettings(call.machine, state, *call.self); });
        step(u"NotifyWriteSettings", [&state](NativeCall& call) { WriteSettings(call.machine, state, *call.self, call.Get<std::u16string>(0)); });

        const auto book = [&](const char16_t* name, BookState then) {
            machine.Register(std::u16string(u"SHGame.SeqAct_Book.") + name, [then](NativeCall& call) { // 82AEB748, 82AEB760
                if (uint8_t& now = BookStateOf(call.machine, *call.self); now == kOpen)
                    now = then;
            });
        };
        book(u"OnBookClosed", kShut);
        book(u"OnBookOpenFailed", kNotOpened);

        const auto client = [&](const char16_t* name, auto native) { machine.Register(std::u16string(u"SHGame.GuiClient_Puzzle.") + name, native); };
        const auto its_screen = [](NativeCall& call) { return ScreenOf(call.machine, *call.self, kScreen); };
        client(u"IsFinalRelease", [](NativeCall& call) { call.Return(true); }); // 82A84CA8
        client(u"GetDifficulty", [&state](NativeCall& call) { // 82AD4F60
            ScriptObject* const world = WorldInfo(state);
            ScriptObject* const game = world ? As(call.machine, Field<ScriptObject*>(call.machine, *world, u"Game"), u"SHGame.SHGameInfo") : nullptr;
            Respond(call.machine, state, *call.self, call.Get<int32_t>(0), { Flash::Value(double(game ? AdventureDifficulty(call.machine, state, *game) : 0)) });
        });
        client(u"GetData", [&state, its_screen](NativeCall& call) {
            if (ScriptObject* const screen = its_screen(call))
                Respond(call.machine, state, *call.self, call.Get<int32_t>(0), { Flash::Value(DataText(call.machine, *screen)) });
        });
        client(u"Accomplished", [&state, its_screen](NativeCall& call) { // 82AD5180
            if (ScriptObject* const screen = its_screen(call))
                ScreenCommand(call.machine, state, *screen, Field<ScriptObject*>(call.machine, *screen, u"Movie"), u"Accomplished", std::u16string(call.Get<std::u16string>(0)));
        });
        client(u"FireEvent", [its_screen](NativeCall& call) { // 82AD5200
            if (ScriptObject* const screen = its_screen(call))
                SayText(call.machine, *screen, u"__NotifyFireEvent__Delegate", call.Get<std::u16string>(0));
        });
        client(u"UpdateHints", [&state](NativeCall& call) { Hint(call.machine, state, *call.self, call.Get<ScriptArray>(0)); });
        client(u"ReadSettings", [its_screen](NativeCall& call) { // 82AD5358
            std::u16string text;
            if (ScriptObject* const screen = its_screen(call))
                Say(
                    call.machine, *screen, u"__NotifyReadSettings__Delegate", [](const ScriptFunction&, std::byte*) {},
                    [&](const ScriptFunction& f, const std::byte* values) { text = *reinterpret_cast<const std::u16string*>(values + f.parameters.at(0)->offset); });
            call.Return(std::move(text));
        });
        client(u"WriteSettings", [its_screen](NativeCall& call) { // 82AD5448
            if (ScriptObject* const screen = its_screen(call))
                SayText(call.machine, *screen, u"__NotifyWriteSettings__Delegate", call.Get<std::u16string>(0));
        });
        client(u"PlaySound", [&state, its_screen](NativeCall& call) { // 82AD54E8
            ScriptObject* const screen = its_screen(call);
            if (screen && Field<bool>(call.machine, *screen, u"bCaptureInput"))
                PlayOfScreen(call.machine, state, *screen, call.machine.NameFrom(call.Get<std::u16string>(0)));
        });
    }
}
