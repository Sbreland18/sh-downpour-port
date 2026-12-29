#include "screen_clouds.h"

#include "sequences.h"

#include <algorithm>

namespace Native
{
    using namespace Steps;

    namespace
    {
        enum Turn : uint8_t { kAsked = 1, kShown = 2, kLeaves = 3 }; // CloudInfo.State

        // 82AED440: only the first one of that name counts.
        ScriptObject* CloudNamed(ScriptMachine& m, ScriptObject& clouds, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, clouds, u"CloudComponents");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)); Field<ScriptName>(m, *one, u"Name") == name)
                    return As(m, one, u"SHGame.CloudComponent");
            return nullptr;
        }

        bool IsSeen(ScriptMachine& m, ScriptObject& cloud) { return Field<bool>(m, cloud, u"bVisible"); } // function 360, 82C40788

        // 82AED530
        void Show(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, const Members& info, float strength)
        {
            ScriptObject* const cloud = CloudNamed(m, clouds, info.Get<ScriptName>(u"Name"));
            if (!cloud)
                return;
            float time = info.Get<float>(u"TransitionTime");
            if (!info.Get<bool>(u"bVisible"))
            {
                const float usual = Field<float>(m, clouds, u"DefaultTransitionTime");
                time = usual - time >= 0.0f ? usual : time;
                strength = 0.0f;
            }
            Field<float>(m, *cloud, u"PlaneSizeCoefficient") = 1.5f;                                 // function 364, 82C40488
            Field<float>(m, *cloud, u"TransitionTime") = 0.001f - time >= 0.0f ? 0.001f : time;       // function 352, 82C40468
            using Place = std::array<float, 2>;
            MoveCloud(m, state, *cloud, strength, info.Get<Place>(u"TopLeft"), info.Get<Place>(u"BottomRight"), info.Get<float>(u"TransitionTime") < 0x1.a36e2eb1c432dp-14);
        }

        void TakeOut(ScriptMachine& m, EngineState& state, ScriptObject& clouds, ScriptObject* cloud)
        {
            if (cloud && (Is(m, *cloud, u"SHGame.PreUICloudComponent") || Is(m, *cloud, u"SHGame.ViewportCloudComponent")))
                std::erase(state.drawn_before_interface, cloud); // 82C6C638
            ScriptArray& all = Field<ScriptArray>(m, clouds, u"CloudComponents"); // 826E7DC8
            for (int32_t i = all.count; i-- > 0;)
                if (At(all, i) == cloud)
                    RemoveFromArray(ElementOf(m, clouds, u"CloudComponents"), all, i, 1);
        }

        // 82AED900, function 288
        void Clean(ScriptMachine& m, EngineState& state, ScriptObject& clouds)
        {
            ScriptArray& all = Field<ScriptArray>(m, clouds, u"Clouds");
            for (int32_t i = all.count; i-- > 0;)
            {
                const Members info = InList(m, clouds, u"Clouds", all, i);
                info.Get<float>(u"UpdateTime") = 0.1f, info.Get<uint8_t>(u"State") = kLeaves;
                Show(m, state, clouds, info, 0.0f);
                TakeOut(m, state, clouds, CloudNamed(m, clouds, info.Get<ScriptName>(u"Name"))); // 82AED608
                RemoveFromArray(ElementOf(m, clouds, u"Clouds"), all, i, 1);
            }
        }

        // 82AED7A8
        void Tick(ScriptMachine& m, EngineState& state, ScriptObject& clouds, float seconds)
        {
            ScriptArray& all = Field<ScriptArray>(m, clouds, u"Clouds");
            for (int32_t i = all.count; i-- > 0;)
            {
                const Members info = InList(m, clouds, u"Clouds", all, i);
                float& left = info.Get<float>(u"UpdateTime");
                uint8_t& turn = info.Get<uint8_t>(u"State");
                left -= seconds;
                if (left > 0.0f)
                    continue;
                if (turn == kAsked)
                {
                    Show(m, state, clouds, info, info.Get<float>(u"Intensity"));
                    turn = kShown;
                }
                else if (turn == kLeaves)
                {
                    ScriptObject* const cloud = CloudNamed(m, clouds, info.Get<ScriptName>(u"Name"));
                    if (!cloud)
                        throw ScriptError("a cloud that leaves the screen and is not there");
                    if (!IsSeen(m, *cloud))
                        continue;
                    TakeOut(m, state, clouds, cloud);
                    RemoveFromArray(ElementOf(m, clouds, u"Clouds"), all, i, 1);
                }
            }
        }

        // The game itself, if it is this one's kind. Objects ask it to call them when it ends.
        ScriptObject* Game(ScriptMachine& m, const EngineState& state)
        {
            ScriptObject* const info = state.world ? WorldInfo(state) : nullptr;
            return info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
        }

        int32_t PlaceAmong(const ScriptArray& requests, const ScriptObject* who)
        {
            const ScriptDelegate* const all = reinterpret_cast<const ScriptDelegate*>(requests.data);
            return int32_t(std::find_if(all, all + requests.count, [&](const ScriptDelegate& d) { return d.object == who; }) - all);
        }
    }

    void MoveCloud(ScriptMachine& m, const EngineState& state, ScriptObject& cloud, float strength, const std::array<float, 2>& from, const std::array<float, 2>& to, bool at_once)
    {
        ScriptObject* const info = WorldInfo(state);
        if (!info)
            throw ScriptError("a cloud on the screen without a world");
        bool& first = Field<bool>(m, cloud, u"bFirstInit");
        if (at_once)
            first = true;
        const ObjectVariable& kind = VariableOf(m, *cloud.type, u"DesiredState");
        const auto data = [&](const char16_t* name) { return Members(m, *kind.structure, cloud.data + VariableOf(m, *cloud.type, name).offset); };
        const Members wanted = data(u"DesiredState"), now = data(u"CurrentState"), actual = data(u"ActualData");
        const Vector size{ to[0] - from[0], to[1] - from[1], 0.0f };
        const Vector middle{ MulAdd(size.x, 0.5f, from[0]), MulAdd(size.y, 0.5f, from[1]), 0.0f };
        wanted.Get<Vector>(u"Position") = middle, wanted.Get<Vector>(u"Scale") = size;
        const float some = strength >= 0.0f ? strength : 0.0f;
        wanted.Get<float>(u"Intensity") = some - 1.0f >= 0.0f ? 1.0f : some, wanted.Get<float>(u"Interp") = 0.0f, wanted.Get<float>(u"TTime") = Field<float>(m, cloud, u"TransitionTime");
        Field<float>(m, cloud, u"StartTime") = Field<float>(m, *info, u"RealTimeSeconds");
        Field<Vector>(m, cloud, u"LastMoveVector") = Field<Vector>(m, cloud, u"MoveVector"), Field<Vector>(m, cloud, u"LastScale") = Field<Vector>(m, cloud, u"ActScale");
        CopyValue(kind, now.Data(), actual.Data());
        if (!first)
            return;
        CopyValue(kind, now.Data(), wanted.Data());
        actual.Get<Vector>(u"Position") = middle, first = false;
    }

    bool AskToBeCleaned(ScriptMachine& m, const EngineState& state, ScriptObject& who)
    {
        ScriptObject* const game = Game(m, state);
        if (!game)
            return false;
        ScriptArray& requests = Field<ScriptArray>(m, *game, u"CleanRequesters");
        if (PlaceAmong(requests, &who) < requests.count)
            return true;
        InsertInArray(ElementOf(m, *game, u"CleanRequesters"), requests, requests.count, 1);
        reinterpret_cast<ScriptDelegate*>(requests.data)[requests.count - 1] = { &who, m.NameFrom(u"Clean") };
        return true;
    }

    void RegisterScreenClouds(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.CloudManager.Initialize", [&state](NativeCall& call) { AskToBeCleaned(call.machine, state, *call.self); }); // 82AE04E0
        machine.Register(u"SHGame.CloudManager.Clean", [&state](NativeCall& call) { Clean(call.machine, state, *call.self); });
        machine.Register(u"SHGame.CloudManager.ForceCleanAndUnregister", [&state](NativeCall& call) { // 82AED6E8
            Clean(call.machine, state, *call.self);
            ScriptObject* const game = Game(call.machine, state);
            if (!game)
                return;
            ScriptArray& requests = Field<ScriptArray>(call.machine, *game, u"CleanRequesters");
            if (const int32_t place = PlaceAmong(requests, call.self); place < requests.count)
                RemoveFromArray(ElementOf(call.machine, *game, u"CleanRequesters"), requests, place, 1);
        });
        const auto tick = [&state](NativeCall& call) {
            Tick(call.machine, state, *call.self, call.Get<float>(0));
            if (Is(call.machine, *call.self, u"SHGame.OnScreenTextManager") && Field<ScriptArray>(call.machine, *call.self, u"ActiveTexts").count) // 82AEDAF0
                throw NotWritten("texts over the screen that change");
        };
        for (const char16_t* name : { u"SHGame.CloudManager.Tick", u"SHGame.OnScreenTextManager.Tick" })
            machine.Register(name, tick);
    }
}
