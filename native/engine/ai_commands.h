#pragma once
// Commands of the artificial intelligence (OurGameAI.AICommand): what a mind wants its body to do. A mind keeps them in places (OurGameAI.AIUtilities.TAICommand)
// that also say how far each has come. Commands count how many places have them, since used ones are given out again.

#include "fields.h"

#include <list>

namespace Native
{
    enum class CommandStatus : uint8_t { New = 0, GoesOn = 1, Waits = 2, Done = 3, Failed = 4 };
    inline bool IsUnderWay(CommandStatus s) { return s == CommandStatus::GoesOn || s == CommandStatus::Waits; }

    // A place for a command
    struct CommandPlace
    {
        ScriptObject*& command;
        CommandStatus& status;
        bool& counts;
        explicit CommandPlace(const Members& place)
            : command(place.Get<ScriptObject*>(u"m_AICommand")), status(place.Get<CommandStatus>(u"m_Status")), counts(place.Get<bool>(u"m_ReferenceCountingEnabled")) {}
        CommandPlace(ScriptObject*& c, CommandStatus& s, bool& n) : command(c), status(s), counts(n) {}
    };

    // One that lasts only as long as a function
    class HeldCommand
    {
    public:
        HeldCommand(ScriptMachine& m, ScriptObject* command, CommandStatus status = CommandStatus::New);
        ~HeldCommand();
        HeldCommand(const HeldCommand&) = delete;
        HeldCommand& operator=(const HeldCommand&) = delete;
        CommandPlace Place() { return CommandPlace(m_command, m_status, m_counts); }

    private:
        ScriptMachine& m;
        ScriptObject* m_command = nullptr;
        CommandStatus m_status;
        bool m_counts = false;
    };

    void LetGo(ScriptMachine& m, const CommandPlace& place);                                              // 82A761A0
    void Hold(ScriptMachine& m, const CommandPlace& place, ScriptObject* command, CommandStatus status = CommandStatus::New); // 82A6A320, with letting go what was there
    CommandStatus LookAfter(ScriptMachine& m, const CommandPlace& place);                                 // 82A6A450: how far it is now; one that is over is let go
    bool GoesOn(ScriptMachine& m, ScriptObject& command);                                                 // function 304
    void GiveUp(ScriptMachine& m, const CommandPlace& place);                                             // 82A6A3F8
    void Succeed(ScriptMachine& m, const CommandPlace& place);                                            // 82A6A3A0
    void EndCommand(ScriptMachine& m, ScriptObject& command, bool well);                                  // functions 296 and 300

    // Another part of a command with several. `master`: the whole depends on it. Function 324, 82A77ED8
    void AddCommand(ScriptMachine& m, ScriptObject& several, ScriptObject& part, bool master, CommandStatus status = CommandStatus::New);

    // Those parts of a command with several that are to begin now: all of them, or only the next one. Function 332, 82A78738 and 82A78B20
    void HandOut(ScriptMachine& m, ScriptObject& several, std::list<HeldCommand>& to);

    // One more at the end of a list of places. 82A81EB0
    void AddPlace(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject* command, CommandStatus status);

    // To all commands in a list of places: they fail, or it only forgets them
    void EmptyPlaces(ScriptMachine& m, ScriptObject& o, const char16_t* list); // 82A81F38, 82A82498, 82A822B8
}
