#include "dialogs.h"

#include "film_texts.h"
#include "interface_clients.h"
#include "interface_films.h"
#include "interface_screens.h"
#include "level_steps.h"
#include "notices.h"
#include "saving.h"
#include "sequences.h"
#include "text.h"

#include <cstdlib>
#include <string>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr const char16_t* kDialog = u"SHGame.SHModalDialog";

        std::u16string InOneWord(const std::u16string& text) { return Replaced(text, u".", u"_"); }

        // Functions 324 and 328 of the screens' manager, 82AB8D20 and 82AB8DB8: while it knows of a window, its screens stand aside
        void TellScreens(ScriptMachine& m, EngineState& state, ScriptObject& dialog, bool opened)
        {
            ScriptObject* const player = FirstPlayer(m, state);
            ScriptObject* const manager = player ? As(m, ScreensOf(m, *player), u"SHGame.GuiManagerSH") : nullptr;
            if (!manager)
                return;
            const std::u16string name = InOneWord(PathOf(m, &dialog)); // function 440, 82AEBFB0
            ScriptArray& all = Field<ScriptArray>(m, *manager, u"Dialogs");
            const ObjectVariable& element = ElementOf(m, *manager, u"Dialogs");
            const auto at = [&](int32_t i) -> std::u16string& { return reinterpret_cast<std::u16string*>(all.data)[i]; };
            if (opened)
                InsertInArray(element, all, all.count, 1), at(all.count - 1) = name;
            else
                for (int32_t i = all.count; i-- > 0;)
                    if (Folded(at(i)) == Folded(name))
                        RemoveFromArray(element, all, i, 1);
            Field<bool>(m, *manager, u"bNeedAdjustScreensStates") = true;
        }

        void Clean(ScriptMachine& m, EngineState& state, ScriptObject& dialog) // function 436, 82AEC6C8
        {
            Field<ScriptObject*>(m, dialog, u"ExternalInterface") = nullptr;
            Field<ScriptDelegate>(m, dialog, u"__OnResult__Delegate") = {};
            m.Tell(dialog, u"ReleaseCloud");
            KeepObject(m, &dialog, false);
            TellScreens(m, state, dialog, false);
        }

        void Answer(ScriptMachine& m, EngineState& state, ScriptObject& dialog, const std::u16string& button) // 82AEC040: "action_1"
        {
            int32_t which = -1;
            if (const size_t line = button.rfind(u'_'); line != std::u16string::npos && line + 1 < button.size())
            {
                which = ParseInt(button.substr(line + 1));
                const ScriptArray& all = Field<ScriptArray>(m, dialog, u"ActionDefs");
                if (which >= 0 && which < all.count)
                    PlayInterfaceSound(m, state, InList(m, dialog, u"ActionDefs", all, which).Get<ScriptObject*>(u"Sound"));
            }
            TellDelegate(m, dialog, u"__OnResult__Delegate", which);
            CloseMovie(m, state, dialog, true);
        }

        std::u16string ButtonsOf(ScriptMachine& m, ScriptObject& dialog) // 82AEC368
        {
            const ScriptArray& all = Field<ScriptArray>(m, dialog, u"Actions");
            std::u16string out = u"[";
            for (int32_t i = 0; i < all.count; i++)
                out += Number(reinterpret_cast<const int32_t*>(all.data)[i]) + u",";
            return out + u"]";
        }
        void Describe(ScriptMachine& m, EngineState& state, ScriptObject& dialog, int32_t question) // function 428, 82AEC178
        {
            const auto line = [&](const char16_t* name) {
                const ScriptName which = Field<ScriptName>(m, dialog, name);
                return which == ScriptName{} ? std::u16string() : TextOf(m, state, which);
            };
            std::u16string about;
            Say(about, u"title", line(u"TitleId")), Say(about, u"text", line(u"TextID")), Say(about, u"actions", ButtonsOf(m, dialog));
            TellFilm(m, state, dialog, u"respond", { Flash::Value(double(question)), Flash::Value(about) });
        }
        void DescribePicture(ScriptMachine& m, EngineState& state, ScriptObject& viewer, int32_t question) // 82AEF7A0
        {
            std::u16string about;
            const int32_t which = Field<int32_t>(m, viewer, u"ImageIndex");
            ScriptObject* const film = m.Use(Field<ScriptObject*>(m, viewer, u"MovieInfo"));
            if (which >= 0)
                if (const ScriptArray& all = Field<ScriptArray>(m, film ? *film : throw ScriptError("a picture's window without a film"), u"UserReferences"); which < all.count)
                    Say(about, u"image", AddressOf(m, At(all, which)));
            Say(about, u"actions", ButtonsOf(m, viewer));
            TellFilm(m, state, viewer, u"respond", { Flash::Value(double(question)), Flash::Value(about) });
        }
        std::u16string ButtonText(ScriptMachine& m, EngineState& state, ScriptObject& dialog, int32_t which) // function 432, 82AEC508
        {
            const ScriptArray& all = Field<ScriptArray>(m, dialog, u"ActionDefs");
            if (which >= all.count)
                return {};
            const Members one = InList(m, dialog, u"ActionDefs", all, which >= 0 ? which : throw ScriptError("a button before the first one"));
            std::u16string out;
            Say(out, u"id", u"action_" + Number(which)), Say(out, u"text", TextOf(m, state, one.Get<ScriptName>(u"TextID"))), Say(out, u"visible", Number(1));
            const ScriptArray& keys = one.Get<ScriptArray>(u"Keys");
            const ScriptName* const first = reinterpret_cast<const ScriptName*>(keys.data);
            if (keys.count > 0)
                SayKeys(m, state, out, std::vector<ScriptName>(first, first + keys.count), true);
            return out;
        }
    }

    ScriptObject* UsualDialog(ScriptMachine& m)
    {
        const DefinitionId kind = m.Program().Find(u"SHGame.SHMessageBox");
        return m.World().Refer(kind.package, kind.object);
    }

    ScriptObject* AskPlayer(ScriptMachine& m, EngineState& state, const Question& question)
    {
        if (!question.kind || !m.Program().IsClass(question.kind->stored) || !m.Program().IsA(question.kind->stored, m.Program().Find(kDialog)))
            throw ScriptError("a window for a question that is none");
        if (m.Program().IsA(question.kind->stored, m.Program().Find(u"SHGame.SHDeathScreen"))) // it begins in its own way, 82AECB60
            throw NotWritten("the screen after the player's death");
        const std::u16string about = m.World().Names().Text(question.title == ScriptName{} ? question.text : question.title);
        ScriptObject* const dialog = m.MakeObject(question.kind->stored, m.World().Find(u"Transient"), InOneWord(about) + u"_" + Number(state.dialogs_made++), nullptr, 0, nullptr, true);
        if (!dialog)
            return nullptr;
        Field<ScriptName>(m, *dialog, u"TitleId") = question.title, Field<ScriptName>(m, *dialog, u"TextID") = question.text;
        if (question.buttons)
        {
            ScriptArray& all = Field<ScriptArray>(m, *dialog, u"Actions");
            ResizeArray(ElementOf(m, *dialog, u"Actions"), all, 0), ResizeArray(ElementOf(m, *dialog, u"Actions"), all, int32_t(question.buttons->size()));
            for (size_t i = 0; i < question.buttons->size(); i++)
                reinterpret_cast<int32_t*>(all.data)[i] = (*question.buttons)[i];
        }
        Field<ScriptDelegate>(m, *dialog, u"__OnResult__Delegate") = question.answer.function == ScriptName{} ? ScriptDelegate{} : question.answer;
        Field<bool>(m, *dialog, u"bCloseAsync") = false;
        if (!StartMovie(m, state, *dialog, false))
        {
            m.Tell(*dialog, u"Clean");
            return nullptr;
        }
        PlayInterfaceSound(m, state, Field<ScriptObject*>(m, *dialog, u"DisplaySound"));
        KeepObject(m, dialog, true);
        TellScreens(m, state, *dialog, true);
        if (Field<bool>(m, *dialog, u"bPauseGameWhileActive"))
            m.Tell(*dialog, u"PauseGame", FirstPlayer(m, state));
        return dialog;
    }

    void RegisterDialogs(ScriptMachine& machine, EngineState& state)
    {
        const auto dialog = [&](const char16_t* name, auto body) {
            machine.Register(std::u16string(kDialog) + u"." + name, [&state, body](NativeCall& call) { body(call, call.machine, state, *call.self); });
        };
        using C = NativeCall;
        using M = ScriptMachine;
        using S = EngineState;
        using O = ScriptObject;
        dialog(u"Show", [](C& call, M& m, S& s, O&) { // 82AEC750, 82AEBB80
            Question all{ call.Get<ScriptObject*>(0), call.Get<ScriptName>(1), call.Get<ScriptName>(2), call.Get<ScriptDelegate>(4), {} };
            if (!call.Get<bool>(3))
                all.buttons.emplace();
            call.Return(AskPlayer(m, s, all));
        });
        dialog(u"ShowCustomActions", [](C& call, M& m, S& s, O&) { // 82AEC8C0
            const ScriptArray& buttons = call.Get<ScriptArray>(3);
            const int32_t* const first = reinterpret_cast<const int32_t*>(buttons.data);
            call.Return(AskPlayer(m, s, { call.Get<ScriptObject*>(0), call.Get<ScriptName>(1), call.Get<ScriptName>(2), call.Get<ScriptDelegate>(4), std::vector<int32_t>(first, first + buttons.count) }));
        });
        dialog(u"PostAdvance", [](C&, M& m, S& s, O& self) { // 82AEBF80
            if (Field<bool>(m, self, u"bCloseAsync"))
                CloseMovie(m, s, self, true);
        });
        dialog(u"CloseAsync", [](C&, M& m, S&, O& self) { Field<bool>(m, self, u"bCloseAsync") = true; }); // 82AEBFA0
        dialog(u"SetResult", [](C& call, M& m, S& s, O& self) { Answer(m, s, self, call.Get<std::u16string>(0)); });
        dialog(u"GetData", [](C& call, M& m, S& s, O& self) { Describe(m, s, self, call.Get<int32_t>(0)); });
        dialog(u"GetActionInfo", [](C& call, M& m, S& s, O& self) { call.Return(ButtonText(m, s, self, call.Get<int32_t>(0))); });
        dialog(u"Clean", [](C&, M& m, S& s, O& self) { Clean(m, s, self); });
        machine.Register(u"SHGame.GalleryViewer.GetData", [&state](C& call) { DescribePicture(call.machine, state, *call.self, call.Get<int32_t>(0)); });
    }
}
