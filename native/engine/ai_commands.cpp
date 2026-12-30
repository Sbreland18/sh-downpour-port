#include "ai_commands.h"
#include "sequences.h"

namespace Native
{
    using namespace Steps;

    namespace
    {
        bool IsJust(ScriptMachine& m, ScriptObject& o, const char16_t* cls) { return m.Use(&o)->type->id == m.Program().Find(cls); }

        void Take(ScriptMachine& m, const CommandPlace& place, ScriptObject* command) // 82A76138
        {
            place.command = command;
            if (place.counts = command && Field<bool>(m, *m.Use(command), u"m_ReferenceCountingEnabled"); place.counts)
                Field<int32_t>(m, *command, u"m_ReferencersNumber")++;
        }

        // ---- A command that consists of several ----
        CommandPlace PlaceAt(ScriptMachine& m, ScriptObject& several, const char16_t* list, int32_t i)
        {
            return CommandPlace(InList(m, several, list, Field<ScriptArray>(m, several, list), i).Inside(u"m_Command"));
        }
        int32_t CountOf(ScriptMachine& m, ScriptObject& several, const char16_t* list) { return Field<ScriptArray>(m, several, list).count; }

        void Append(ScriptMachine& m, ScriptObject& several, const char16_t* list, ScriptObject* command, CommandStatus status, bool master) // 82A82228
        {
            ScriptArray& all = Field<ScriptArray>(m, several, list);
            InsertInArray(ElementOf(m, several, list), all, all.count, 1);
            const CommandPlace place = PlaceAt(m, several, list, all.count - 1);
            place.status = status, Take(m, place, command);
            InList(m, several, list, all, all.count - 1).Get<bool>(u"m_Master") = master;
        }

        bool AnyMaster(ScriptMachine& m, ScriptObject& several, const char16_t* list)
        {
            const ScriptArray& all = Field<ScriptArray>(m, several, list);
            for (int32_t i = 0; i < all.count; i++)
                if (InList(m, several, list, all, i).Get<bool>(u"m_Master"))
                    return true;
            return false;
        }

        // 82A77F90: those that are over go where they belong
        void SortOut(ScriptMachine& m, ScriptObject& several)
        {
            for (int32_t i = CountOf(m, several, u"m_BeingProcessedCommands"); i-- > 0;)
            {
                ScriptArray& all = Field<ScriptArray>(m, several, u"m_BeingProcessedCommands");
                const bool master = InList(m, several, u"m_BeingProcessedCommands", all, i).Get<bool>(u"m_Master");
                const CommandPlace there = PlaceAt(m, several, u"m_BeingProcessedCommands", i);
                HeldCommand one(m, there.command, there.status);
                if (IsUnderWay(LookAfter(m, one.Place())))
                    continue;
                const CommandStatus how = LookAfter(m, one.Place());
                Append(m, several, how == CommandStatus::Done ? u"m_CompletedCommands" : u"m_FailedCommands", one.Place().command, how, master);
                LetGo(m, PlaceAt(m, several, u"m_BeingProcessedCommands", i));
                RemoveFromArray(ElementOf(m, several, u"m_BeingProcessedCommands"), all, i, 1);
            }
        }

        void EndSeveral(ScriptMachine& m, ScriptObject& several, bool well) // 82A78508, 82A78540, 82A780E8
        {
            SortOut(m, several);
            for (const char16_t* list : { u"m_BeingProcessedCommands", u"m_InputCommands" })
                for (int32_t i = CountOf(m, several, list); i-- > 0;)
                    GiveUp(m, PlaceAt(m, several, list, i));
            // The original also puts them among those that failed, and then empties that list as well.
            for (const char16_t* list : { u"m_BeingProcessedCommands", u"m_InputCommands", u"m_FailedCommands" })
                EmptyPlaces(m, several, list);
            Field<CommandStatus>(m, several, u"m_Status") = well ? CommandStatus::Done : CommandStatus::Failed;
        }

        enum class How { GoesOn, Done, Failed };

        How SeveralNow(ScriptMachine& m, ScriptObject& several)
        {
            enum Together : uint8_t { kMasters, kAll }; // m_ParallelType
            const CommandStatus& status = Field<CommandStatus>(m, several, u"m_Status");
            const bool in_turn = IsJust(m, several, u"OurGameAI.AICommandSerial");
            if (!in_turn && !IsJust(m, several, u"OurGameAI.AICommandParallel"))
                return How::Failed; // 82882AD0, 82A84CA8
            // 82A78BE8, 82A787A8
            if (status != CommandStatus::GoesOn)
                return status == CommandStatus::Done ? How::Done : status == CommandStatus::Failed ? How::Failed : How::GoesOn;
            SortOut(m, several);
            const bool none_waits = CountOf(m, several, u"m_InputCommands") == 0, none_goes_on = CountOf(m, several, u"m_BeingProcessedCommands") == 0, failed = AnyMaster(m, several, u"m_FailedCommands");
            const uint8_t type = in_turn ? uint8_t(kMasters) : Field<uint8_t>(m, several, u"m_ParallelType");
            bool done = false, fails = false;
            if (in_turn)
                done = none_waits && none_goes_on && !failed, fails = failed;
            else if (type == kMasters)
                done = none_waits && !failed && !AnyMaster(m, several, u"m_BeingProcessedCommands"), fails = failed;
            else if (type == kAll)
                done = none_waits && none_goes_on;
            else
                fails = true;
            if (done || fails) // 82A78CD0, 82A78900
                EndCommand(m, several, done);
            return done ? How::Done : fails ? How::Failed : How::GoesOn;
        }

        // Functions 304, 308 and 312
        How Now(ScriptMachine& m, ScriptObject& command)
        {
            if (Is(m, command, u"OurGameAI.AICommandNot")) // 82A785B8, 82A78608
            {
                const CommandStatus how = LookAfter(m, CommandPlace(Inside(m, command, u"m_SubCommand")));
                return IsUnderWay(how) ? How::GoesOn : how == CommandStatus::Failed || how == CommandStatus::New ? How::Done : How::Failed;
            }
            if (Is(m, command, u"OurGameAI.AICommandMulti")) // 82A77DD0
                return SeveralNow(m, command);
            if (!Is(m, command, u"OurGameAI.AICommandSimple"))
                return How::Failed; // 82882AD0
            const CommandStatus how = Field<CommandStatus>(m, command, u"m_Status"); // 82A78ED8, 82A78EF0
            return how == CommandStatus::GoesOn ? How::GoesOn : how == CommandStatus::Done ? How::Done : How::Failed;
        }
    }

    HeldCommand::HeldCommand(ScriptMachine& machine, ScriptObject* command, CommandStatus status) : m(machine), m_status(status) { Take(m, Place(), command); }
    HeldCommand::~HeldCommand()
    {
        if (m_counts) // it was there when it was taken
            Field<int32_t>(m, *m_command, u"m_ReferencersNumber")--;
    }

    void LetGo(ScriptMachine& m, const CommandPlace& place)
    {
        if (!place.counts)
            return; // it even stays known
        if (!place.command)
            throw ScriptError("a counted place without a command"); // the original then counts at address 100
        Field<int32_t>(m, *m.Use(place.command), u"m_ReferencersNumber")--;
        place.command = nullptr, place.counts = false;
    }

    void Hold(ScriptMachine& m, const CommandPlace& place, ScriptObject* command, CommandStatus status)
    {
        LetGo(m, place), Take(m, place, command), place.status = status;
    }

    CommandStatus LookAfter(ScriptMachine& m, const CommandPlace& place)
    {
        if (!place.command)
            return place.status;
        const How how = Now(m, *m.Use(place.command));
        place.status = how == How::GoesOn ? CommandStatus::GoesOn : how == How::Done ? CommandStatus::Done : CommandStatus::Failed;
        if (how != How::GoesOn)
            LetGo(m, place);
        return place.status;
    }

    bool GoesOn(ScriptMachine& m, ScriptObject& command) { return Now(m, command) == How::GoesOn; }

    void GiveUp(ScriptMachine& m, const CommandPlace& place)
    {
        if (!place.command)
            return;
        EndCommand(m, *m.Use(place.command), false);
        LetGo(m, place), place.status = CommandStatus::Failed;
    }

    void Succeed(ScriptMachine& m, const CommandPlace& place)
    {
        if (!place.command)
            return;
        EndCommand(m, *m.Use(place.command), true);
        LetGo(m, place), place.status = CommandStatus::Done;
    }

    void EndCommand(ScriptMachine& m, ScriptObject& command, bool well)
    {
        if (Is(m, command, u"OurGameAI.AICommandNot")) // 82A78688, 82A786E0
        {
            const CommandPlace sub(Inside(m, command, u"m_SubCommand"));
            if (sub.command)
                EndCommand(m, *m.Use(sub.command), !well), LetGo(m, sub), sub.status = well ? CommandStatus::Failed : CommandStatus::Done;
            return;
        }
        if (Is(m, command, u"OurGameAI.AICommandMulti"))
            return EndSeveral(m, command, well);
        if (!Is(m, command, u"OurGameAI.AICommandSimple"))
            return; // 82A0BD40
        if (Is(m, command, u"SHGameAI.SHAICommandScriptedInput")) // 82CD92A8, 82CD9300
            ResizeArray(ElementOf(m, command, u"m_AnimSets"), Field<ScriptArray>(m, command, u"m_AnimSets"), 0);
        if (Is(m, command, u"SHGameAI.SHAICommandGesture")) // 82CD9218, 82CD9230
            Field<ScriptObject*>(m, command, u"m_AnimSet") = nullptr;
        Field<CommandStatus>(m, command, u"m_Status") = well ? CommandStatus::Done : CommandStatus::Failed; // 82A78F20, 82A78F30
        if (Is(m, command, u"SHGameAI.SHAICommandDamage")) // 82C9A770, 82C9A7B0
            Field<ScriptObject*>(m, command, u"m_DamageInfo") = nullptr;
    }

    void AddCommand(ScriptMachine& m, ScriptObject& several, ScriptObject& part, bool master, CommandStatus status) { Append(m, several, u"m_InputCommands", &part, status, master); }

    void HandOut(ScriptMachine& m, ScriptObject& several, std::list<HeldCommand>& to)
    {
        const bool in_turn = IsJust(m, several, u"OurGameAI.AICommandSerial");
        if (!in_turn && !IsJust(m, several, u"OurGameAI.AICommandParallel"))
            return; // 82A0BD40
        const auto count = [&] { return CountOf(m, several, u"m_InputCommands"); };
        if (in_turn)
        {
            SortOut(m, several);
            if (CountOf(m, several, u"m_BeingProcessedCommands") != 0)
                return;
        }
        for (int32_t left = in_turn ? std::min(count(), 1) : count(); left > 0; left--)
        {
            const CommandPlace first = PlaceAt(m, several, u"m_InputCommands", 0);
            ScriptArray& all = Field<ScriptArray>(m, several, u"m_InputCommands");
            const bool master = InList(m, several, u"m_InputCommands", all, 0).Get<bool>(u"m_Master");
            to.emplace_back(m, first.command, first.status);
            Append(m, several, u"m_BeingProcessedCommands", first.command, first.status, master);
            LetGo(m, first);
            RemoveFromArray(ElementOf(m, several, u"m_InputCommands"), all, 0, 1);
        }
    }

    void AddPlace(ScriptMachine& m, ScriptObject& o, const char16_t* list, ScriptObject* command, CommandStatus status)
    {
        ScriptArray& all = Field<ScriptArray>(m, o, list);
        InsertInArray(ElementOf(m, o, list), all, all.count, 1);
        const CommandPlace place(InList(m, o, list, all, all.count - 1));
        place.status = status, Take(m, place, command);
    }

    void EmptyPlaces(ScriptMachine& m, ScriptObject& o, const char16_t* list)
    {
        ScriptArray& all = Field<ScriptArray>(m, o, list);
        for (int32_t i = 0; i < all.count; i++)
        {
            const Members one = InList(m, o, list, all, i);
            LetGo(m, CommandPlace(one.Type().by_name.contains({ m.World().Names().Index(u"m_Command"), 0 }) ? one.Inside(u"m_Command") : one));
        }
        ResizeArray(ElementOf(m, o, list), all, 0);
    }
}
