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

        bool IsStill(ScriptMachine& m, ScriptObject& cloud) { return Field<bool>(m, cloud, u"bInterpolationFinished"); } // function 360, 82C40788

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
            if (cloud)
                std::erase(Is(m, *cloud, u"SHGame.ViewportCloudComponent") ? state.drawn_in_view : state.drawn_before_interface, cloud); // 82C6C638, 82C6C2A8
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

        // 82AED3D8
        std::optional<Members> InfoOf(ScriptMachine& m, ScriptObject& clouds, ScriptName name)
        {
            const ScriptArray& all = Field<ScriptArray>(m, clouds, u"Clouds");
            for (int32_t i = 0; i < all.count && name != ScriptName{}; i++)
                if (const Members info = InList(m, clouds, u"Clouds", all, i); info.Get<ScriptName>(u"Name") == name)
                    return info;
            return std::nullopt;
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

    ScriptObject* AddCloud(ScriptMachine& m, EngineState& state, ScriptObject& clouds, ScriptName name, const CloudPlace& from, const CloudPlace& to, const char16_t* kind)
    {
        if (name == ScriptName{})
            return nullptr;
        ScriptArray& all = Field<ScriptArray>(m, clouds, u"Clouds");
        for (int32_t i = 0; i < all.count; i++)
            if (InList(m, clouds, u"Clouds", all, i).Get<ScriptName>(u"Name") == name)
            {
                TakeOut(m, state, clouds, CloudNamed(m, clouds, name)); // 82AED608
                RemoveFromArray(ElementOf(m, clouds, u"Clouds"), all, i, 1);
                break;
            }
        const DefinitionId cls = m.Program().Find(kind);
        const std::u16string text = m.World().Names().Text(name);
        ScriptObject* const cloud = m.MakeObject(cls, &clouds, text, nullptr); // in the place of an earlier one
        std::vector<ScriptObject*>& drawn = Is(m, *cloud, u"SHGame.ViewportCloudComponent") ? state.drawn_in_view : state.drawn_before_interface;
        if (std::find(drawn.begin(), drawn.end(), cloud) == drawn.end())
            drawn.push_back(cloud); // 82C6C5C0, 82C6C230
        Append(m, clouds, u"CloudComponents", cloud);
        // Function 340, 82C3FD20
        const auto data = [&](const char16_t* which) { return Members(m, *VariableOf(m, *cloud->type, which).structure, cloud->data + VariableOf(m, *cloud->type, which).offset); };
        const Members actual = data(u"ActualData");
        actual.Get<Vector>(u"Position") = actual.Get<Vector>(u"Scale") = data(u"DesiredState").Get<Vector>(u"Position") = Field<Vector>(m, *cloud, u"LastMoveVector") = {};
        actual.Get<float>(u"Intensity") = 0.0f, actual.Get<float>(u"Interp") = 1.0f, Field<float>(m, *cloud, u"LastUpdateTime") = 0.0f;
        Field<float>(m, *cloud, u"StartTime") = Field<float>(m, *WorldInfo(state), u"RealTimeSeconds");
        ScriptObject* const paint = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), cloud, {}, nullptr);
        Field<ScriptObject*>(m, *paint, u"Parent") = Field<ScriptObject*>(m, *cloud, u"CloudMatInst"), Field<ScriptObject*>(m, *cloud, u"UniqueCloudMat") = paint;

        InsertInArray(ElementOf(m, clouds, u"Clouds"), all, all.count, 1);
        const Members info = InList(m, clouds, u"Clouds", all, all.count - 1);
        info.Get<ScriptName>(u"Name") = name, info.Get<CloudPlace>(u"TopLeft") = from, info.Get<CloudPlace>(u"BottomRight") = to, info.Get<uint8_t>(u"State") = 0, info.Get<bool>(u"bVisible") = true;
        Show(m, state, clouds, info, 0.0f);
        return cloud;
    }

    bool ChangeCloud(ScriptMachine& m, ScriptObject& clouds, ScriptName name, const CloudPlace& from, const CloudPlace& to, float strength, float time)
    {
        const auto info = InfoOf(m, clouds, name);
        if (!info || info->Get<uint8_t>(u"State") == kLeaves)
            return false;
        info->Get<CloudPlace>(u"TopLeft") = from, info->Get<CloudPlace>(u"BottomRight") = to;
        info->Get<float>(u"Intensity") = strength < 0.0f ? Field<float>(m, clouds, u"DefaultIntensity") : strength;
        info->Get<float>(u"TransitionTime") = time < 0.0f ? Field<float>(m, clouds, u"DefaultTransitionTime") : time;
        info->Get<float>(u"UpdateTime") = 0.0f, info->Get<uint8_t>(u"State") = kAsked;
        return true;
    }

    void ReleaseCloud(ScriptMachine& m, const EngineState& state, ScriptObject& clouds, ScriptName name)
    {
        const auto info = InfoOf(m, clouds, name);
        if (!info)
            return;
        float& time = info->Get<float>(u"TransitionTime") = 0.0f;
        Show(m, state, clouds, *info, 0.0f);
        const float usual = Field<float>(m, clouds, u"DefaultTransitionTime");
        info->Get<uint8_t>(u"State") = kLeaves, info->Get<float>(u"UpdateTime") = usual - time >= 0.0f ? usual : time;
    }

    void ShowCloud(ScriptMachine& m, ScriptObject& clouds, ScriptName name, bool shown)
    {
        const auto info = InfoOf(m, clouds, name);
        if (!info)
            return;
        uint8_t& turn = info->Get<uint8_t>(u"State");
        if (turn == kLeaves || info->Get<bool>(u"bVisible") == shown)
            return;
        if (turn == kShown)
            info->Get<float>(u"TransitionTime") = 0.3f, info->Get<float>(u"UpdateTime") = 0.0f;
        turn = kAsked, info->Get<bool>(u"bVisible") = shown;
    }

    void TickClouds(ScriptMachine& m, EngineState& state, ScriptObject& clouds, float seconds)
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
                if (!IsStill(m, *cloud)) // it fades
                    continue;
                TakeOut(m, state, clouds, cloud);
                RemoveFromArray(ElementOf(m, clouds, u"Clouds"), all, i, 1);
            }
        }
    }

    void ShowClouds(ScriptMachine& m, EngineState& state, ScriptObject& clouds, bool shown)
    {
        ScriptArray& all = Field<ScriptArray>(m, clouds, u"Clouds");
        for (int32_t i = all.count; i-- > 0;)
        {
            const Members one = InList(m, clouds, u"Clouds", all, i);
            ScriptObject* const cloud = CloudNamed(m, clouds, one.Get<ScriptName>(u"Name"));
            if (std::fabs(one.Get<float>(u"Intensity")) >= 1e-8f && one.Get<uint8_t>(u"State") != kLeaves)
            {
                if (cloud)
                    Field<bool>(m, *cloud, u"bVisible") = shown; // function 376, 82C3FF00
                continue;
            }
            if (!cloud)
                throw ScriptError("a cloud over the screen that is not there");
            if (!IsStill(m, *cloud))
                continue;
            TakeOut(m, state, clouds, cloud);
            RemoveFromArray(ElementOf(m, clouds, u"Clouds"), all, i, 1);
        }
    }

    void BeCleaned(ScriptMachine& m, ScriptObject& game, ScriptObject* who)
    {
        ScriptArray& requests = Field<ScriptArray>(m, game, u"CleanRequesters");
        if (PlaceAmong(requests, who) < requests.count)
            return;
        InsertInArray(ElementOf(m, game, u"CleanRequesters"), requests, requests.count, 1);
        reinterpret_cast<ScriptDelegate*>(requests.data)[requests.count - 1] = { who, m.NameFrom(u"Clean") };
    }

    bool AskToBeCleaned(ScriptMachine& m, const EngineState& state, ScriptObject& who)
    {
        ScriptObject* const game = Game(m, state);
        if (!game)
            return false;
        BeCleaned(m, *game, &who);
        return true;
    }

    void ForgetToClean(ScriptMachine& m, const EngineState& state, const ScriptObject& who)
    {
        ScriptObject* const game = Game(m, state);
        if (!game)
            return;
        ScriptArray& requests = Field<ScriptArray>(m, *game, u"CleanRequesters");
        if (const int32_t place = PlaceAmong(requests, &who); place < requests.count)
            RemoveFromArray(ElementOf(m, *game, u"CleanRequesters"), requests, place, 1);
    }

    void RegisterScreenClouds(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.CloudManager.Initialize", [&state](NativeCall& call) { AskToBeCleaned(call.machine, state, *call.self); }); // 82AE04E0
        machine.Register(u"SHGame.CloudManager.Clean", [&state](NativeCall& call) { Clean(call.machine, state, *call.self); });
        machine.Register(u"SHGame.CloudManager.ForceCleanAndUnregister", [&state](NativeCall& call) { // 82AED6E8
            Clean(call.machine, state, *call.self);
            ForgetToClean(call.machine, state, *call.self);
        });
        machine.Register(u"SHGame.CloudManager.Tick", [&state](NativeCall& call) {
            ScriptObject& clouds = *call.self;
            Is(call.machine, clouds, u"SHGame.OnScreenTextManager") ? TickTexts(call.machine, state, clouds, call.Get<float>(0)) : TickClouds(call.machine, state, clouds, call.Get<float>(0));
        });
        RegisterScreenTexts(machine, state);
    }
}
