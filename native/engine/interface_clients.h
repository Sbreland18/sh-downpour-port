#pragma once
// What the clients of the interface's screens (OurGameGFx.GuiClient) have in common: their films ask them questions by number, and get answers as texts.

#include "fields.h"
#include "script.h"

#include <string>
#include <vector>

namespace Native
{
    using Answers = std::vector<Flash::Value>;

    ScriptObject* PictureAt(ScriptMachine& m, ScriptObject& known, const std::u16string& path); // 82A36278 (function 288 of an OurGameGFx.AvatarCache)
    ScriptObject* ScreenOf(ScriptMachine& m, ScriptObject& client, const char16_t* kind = u"OurGameGFx.GuiScreen"); // 82A3AC78, 82ADA6D0, 82AF7268, 82AF7100, 82ADC668
    void TellFilm(ScriptMachine& m, EngineState& state, ScriptObject& player, const std::u16string& function, const Answers& values); // calls one of its film's
    ScriptObject* PictureOfKeys(ScriptMachine& m, EngineState& state, ScriptName what); // 82ABC5B8: of the key for something, on a gamepad if it is on one
    void PlayOfScreen(ScriptMachine& m, EngineState& state, ScriptObject& screen, ScriptName name); // 82AB72C8, 82C6F408: a sound of a SHGame.GuiScreenSH
    void Respond(ScriptMachine& m, EngineState& state, ScriptObject& client, int32_t question, Answers answers);    // 82A38528
    std::u16string ActionText(ScriptMachine& m, EngineState& state, const Members& action);                         // 82ABCBF8: a SHGame.GuiScreenSH.GuiAction for a film

    void SayKeys(ScriptMachine& m, EngineState& state, std::u16string& to, const std::vector<ScriptName>& keys, bool shows); // for a film: their picture, and which they are

    // Some SHGame.GuiScreenSH.GuiAction that are no screen's
    class GuiActions
    {
    public:
        explicit GuiActions(const ObjectVariable& list) : m_list(list), m_element(*list.element) {} // the variable of such a list
        ~GuiActions() { DestroyValue(m_list, reinterpret_cast<std::byte*>(&m_all)); }
        GuiActions(GuiActions&& from) noexcept : m_list(from.m_list), m_element(from.m_element), m_all(std::exchange(from.m_all, {})) {}
        GuiActions& operator=(GuiActions&&) = delete;
        Members Add(ScriptMachine& m, const Members& like)
        {
            InsertInArray(m_element, m_all, m_all.count, 1);
            std::byte* const place = m_all.data + size_t(m_all.count - 1) * m_element.element_size;
            CopyValue(m_element, place, like.Data());
            return Members(m, *m_element.structure, place);
        }
        std::vector<Members> All(ScriptMachine& m) const
        {
            std::vector<Members> out;
            for (int32_t i = 0; i < m_all.count; i++)
                out.push_back(Members(m, *m_element.structure, m_all.data + size_t(i) * m_element.element_size));
            return out;
        }

    private:
        const ObjectVariable &m_list, &m_element;
        ScriptArray m_all{};
    };

    GuiActions BookActions(ScriptMachine& m, EngineState& state, ScriptObject& client, ScriptObject& screen); // function 400, 82AE9F80: what one can do with the open book
    void RegisterBookClients(ScriptMachine& machine, EngineState& state);                                     // book_clients.cpp
}
