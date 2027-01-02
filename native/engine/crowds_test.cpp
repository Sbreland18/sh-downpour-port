// Characters that appear on their own around the player (crowds.h), with made-up areas, points and weather and no game data. The comparison with the
// original is native/parity/mind_parity.inl.

#include "crowds.h"

#include "ai_orders.h"
#include "mind_world.h"
#include "minds.h"
#include "newcomers.h"
#include "thinking.h"

#include <functional>
#include <utility>

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        enum Answer : uint8_t { kWaits, kDone, kFailed };
        static constexpr uint8_t kScreamer = 2; // a kind of monster with one look

        ScriptObject &crowd = Part(u"SHGameAI.SHAIGlobalServiceDynamicSpawning"), &shared = Part(u"SHGameAI.SHAIGlobalServiceMemory"), &loader = Make(u"SHGame.LoadingSubsystem");
        ScriptObject &wrapper = Make(u"OurGameAI.AIBrainWrapper");
        std::vector<std::pair<std::u16string, std::function<void(ScriptObject*)>>> reads;

        Test()
        {
            In(wrapper, u"m_Services") = for_all, In(crowd, u"m_BrainWrapper") = In(shared, u"m_BrainWrapper") = &wrapper;
            AddTo(*for_all, u"Memory", shared), AddTo(*for_all, u"DynamicSpawning", crowd);
            Whole(loader, u"m_FrameSpawnedPawnsLimit") = 2, state.subsystems = { &loader };
            state.load_package = [this](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { reads.emplace_back(package, then); };
            RegisterNewcomers(machine, state);
        }

        Members Setting(float despawns = 1000)
        {
            const Members one = More(crowd, u"m_WeatherLevelSetting");
            one.Get<int32_t>(u"m_MaximalGroupNumber") = 1, one.Get<float>(u"m_ChanceOfSpawn") = 1, one.Get<float>(u"m_MaximalVisibilityRange") = 300, one.Get<float>(u"m_DespawningRange") = despawns;
            one.Get<float>(u"m_MinimalRangeForSelection") = 100, one.Get<float>(u"m_MaximalRangeForSelection") = 2000;
            return one;
        }
        void Group(const Members& setting, float weight, std::initializer_list<uint8_t> kinds, int32_t count, bool alike)
        {
            ScriptArray& all = setting.Get<ScriptArray>(u"m_Groups");
            ResizeArray(setting.ElementOf(u"m_Groups"), all, all.count + 1);
            const Members group = setting.InList(u"m_Groups", all.count - 1);
            group.Get<float>(u"m_Weight") = weight, group.Get<bool>(u"m_KnowAboutPlayer") = true;
            ScriptArray& members = group.Get<ScriptArray>(u"m_GroupMembers");
            ResizeArray(group.ElementOf(u"m_GroupMembers"), members, 2); // the second is of no kind
            const Members member = group.InList(u"m_GroupMembers", 0);
            member.Get<bool>(u"m_MixedSelection") = alike;
            member.Inside(u"m_Number").Get<int32_t>(u"m_MinValue") = member.Inside(u"m_Number").Get<int32_t>(u"m_MaxValue") = count;
            ScriptArray& types = member.Get<ScriptArray>(u"m_MonsterType");
            ResizeArray(member.ElementOf(u"m_MonsterType"), types, int32_t(kinds.size()));
            std::ranges::copy(kinds, reinterpret_cast<uint8_t*>(types.data));
        }
        ScriptObject& Ask(ScriptObject* agent)
        {
            ScriptObject& one = Make(u"SHGameAI.SHAIServiceRequestAgentStatus");
            In(one, u"m_Agent") = agent, Put(crowd, u"m_NewRequests", { &one }), TidyCrowd(machine, state, crowd);
            return one;
        }
        std::vector<std::u16string> Names()
        {
            const ScriptArray& all = List(crowd, u"m_ArchetypeNamesToSpawn");
            const auto* const first = reinterpret_cast<const std::u16string*>(all.data);
            return { first, first + all.count };
        }
        void Weather(float how)
        {
            ScriptObject& level = Make(u"SHGameAI.SHAIHolderFloat");
            Real(level, u"m_Value") = how, KeepInMind(machine, state, shared, Name(u"AI_WeatherLevel"), &level);
        }

        void Requests()
        {
            Expect(WeatherInMind(machine, state, crowd) == 0 && WeatherInMind(machine, state, crowd) == 0, "nobody knows of any weather at first");
            ScriptObject &area = Make(u"SHGameAI.SHAISphereOfInfluenceSpawningZone"), &zone = Agent(&area, u"SHGameAI.AIAgentSpawningZone");
            Expect(Byte(Ask(&zone), u"m_Status") == kDone && Count(crowd, u"m_SpawnZones") == 1 && At(crowd, u"m_SpawnZones") == &zone && Count(crowd, u"m_NewRequests") == 0, "an area where characters may appear");
            ScriptObject &other = Make(u"SHGameAI.SHAIGlobalServiceDynamicSpawning"), &of_other = Agent(&other, u"SHGameAI.AIAgent");
            Real(other, u"m_NextRespawnDelay") = 5, More(other, u"m_WeatherLevelSetting").Get<int32_t>(u"m_MaximalGroupNumber") = 7;
            Expect(Byte(Ask(&of_other), u"m_Status") == kDone && Count(crowd, u"m_WeatherLevelSetting") == 1 && InList(machine, crowd, u"m_WeatherLevelSetting", List(crowd, u"m_WeatherLevelSetting"), 0).Get<int32_t>(u"m_MaximalGroupNumber") == 7, "other numbers of them");
            Expect(Byte(Ask(&Agent(&crowd, u"SHGameAI.AIAgent")), u"m_Status") == kDone && Count(crowd, u"m_WeatherLevelSetting") == 0, "its own numbers leave none");
            Expect(Byte(Ask(me), u"m_Status") == kFailed, "nothing else");
            ScriptObject &strange = Make(u"SHGameAI.SHAIServiceRequestExternal"), &over = Make(u"SHGameAI.SHAIServiceRequestAgentStatus");
            Byte(over, u"m_Status") = kFailed, Put(crowd, u"m_NewRequests", { &over, &strange }), TidyCrowd(machine, state, crowd);
            Expect(Byte(strange, u"m_Status") == kFailed && Count(crowd, u"m_NewRequests") == 0, "nor another request");
        }

        void Appearing()
        {
            KeepInMind(machine, state, shared, Name(u"AI_Player"), me);
            ScriptObject &area = Make(u"SHGameAI.SHAISphereOfInfluenceSpawningZone"), &ball = Make(u"SHGameAI.SHAIAreaCoveringSphere"), &zone = Agent(&area, u"SHGameAI.AIAgentSpawningZone");
            Yes(area, u"m_IsEnabled") = true, In(area, u"m_AreaCovering") = &ball, Real(ball, u"m_Radius") = 50, Way(area, u"Location") = { 500, 0, 0 }, Put(crowd, u"m_SpawnZones", { &zone });
            const auto point = [&](const Vector& at, const char16_t* kind = u"Engine.NavigationPoint") -> ScriptObject& {
                ScriptObject& one = Make(kind);
                Way(one, u"Location") = at;
                const Members known = Inside(machine, one, u"NavOctreeObject"), box = known.Inside(u"BoundingBox");
                known.Inside(u"OctreeNode").Get<int32_t>(u"Dummy") = 1, box.Get<Vector>(u"Min") = { at.x - 5, at.y - 5, at.z - 5 }, box.Get<Vector>(u"Max") = { at.x + 5, at.y + 5, at.z + 5 };
                In(one, u"nextNavigationPoint") = In(*info, u"NavigationPointList"), In(*info, u"NavigationPointList") = &one;
                Agent(&one, u"SHGameAI.AIAgentActor");
                return one;
            };
            ScriptObject &good = point({ 510, 0, 0 }), &outside = point({ 700, 0, 0 }), &unknown = point({ 505, 0, 0 });
            Inside(machine, unknown, u"NavOctreeObject").Inside(u"OctreeNode").Get<int32_t>(u"Dummy") = 0;

            const auto turn = [&] { TidyCrowd(machine, state, crowd), BringCrowd(machine, state, crowd); };
            turn();
            Expect(Count(crowd, u"m_SpawnedGroups") == 0, "without numbers nobody comes");
            Members setting = Setting();
            setting.Get<int32_t>(u"m_MaximalGroupNumber") = 0, turn();
            Expect(Real(crowd, u"m_RespawnPossibleSince") == 10 && Count(crowd, u"m_SpawnedGroups") == 0, "nor where no groups may be");
            setting.Get<int32_t>(u"m_MaximalGroupNumber") = 1, Real(*info, u"TimeSeconds") = 20;
            turn();
            Expect(Count(crowd, u"m_SpawnedGroups") == 0, "nor without kinds of groups");
            Group(setting, 1, { kScreamer }, 2, true);
            Real(crowd, u"m_NextRespawnDelay") = 100, turn();
            Expect(Count(crowd, u"m_SpawnedGroups") == 0, "nor before the time");
            Real(crowd, u"m_NextRespawnDelay") = 1, turn();
            const std::vector<std::u16string> both = Names();
            Expect(Count(crowd, u"m_SpawnedGroups") == 1 && both.size() == 2 && both[0] == ModelOfKind(machine, kScreamer) && both[1] == both[0] && reads.size() == 1 && Count(crowd, u"m_AsyncLoadingRequestsIDs") == 1, "a group is to come, and its looks are read");
            turn();
            Expect(Names().size() == 2 && reads.size() == 1, "it waits for them");

            // The looks are there
            ScriptObject& like = Make(u"SHGame.SHPawn", both[0]);
            reads[0].second(&like);
            Expect(Count(crowd, u"m_LoadedArchetypes") == 1 && Count(crowd, u"m_AsyncLoadingRequestsIDs") == 0, "the looks are there");
            ScriptObject* possessed = nullptr;
            machine.Register(u"Engine.Controller.Possess", [&](NativeCall& call) { possessed = call.Get<ScriptObject*>(0), In(*call.self, u"Pawn") = possessed, In(*possessed, u"Controller") = call.self; });
            machine.Register(u"Engine.Controller.SetTeam", [](NativeCall&) {}), machine.Register(u"Engine.GameInfo.AddDefaultInventory", [](NativeCall&) {});
            for (const char16_t* kind : { u"SHGame.SHPawn", u"SHGame.SHAIController" })
                Byte(Default(kind), u"Role") = 3;
            Byte(like, u"Role") = 3, state.levels[0].object = state.current = &Make(u"Engine.Object");
            const Members known = More(*manager, u"m_AgentsForClasses");
            known.Get<ScriptObject*>(u"m_ObjectClass") = Class(u"SHGame.SHPawn"), known.Get<ScriptObject*>(u"m_AgentClass") = Class(u"SHGameAI.AIAgentPawn");
            ScriptObject* const body = std::exchange(In(*me, u"m_WrappedObject"), nullptr);
            BringCrowd(machine, state, crowd);
            Expect(!possessed && Names().size() == 2, "nobody comes while the player has no body");
            In(*me, u"m_WrappedObject") = body;
            turn();
            Expect(possessed && Way(*possessed, u"Location") == Way(good, u"Location") && Names().size() == 1, "one of them appears at a point of the area that the player does not see");
            static_cast<void>(outside);
        }

        void Leaving()
        {
            KeepInMind(machine, state, shared, Name(u"AI_Player"), me);
            Put(crowd, u"m_SpawnedGroups", {}), ResizeArray(ElementOf(machine, crowd, u"m_ArchetypeNamesToSpawn"), List(crowd, u"m_ArchetypeNamesToSpawn"), 0);
            ScriptObject &near_one = Person(u"SHGame.SHPawn", { 100, 0, 0 }), &far_one = Person(u"SHGame.SHPawn", { 5000, 0, 0 }), &group = Make(u"SHGameAI.UtilArrayOfAgents");
            ScriptObject &near_agent = Agent(&near_one), &nobody = Agent(nullptr);
            Put(group, u"m_Array", { &near_agent, &nobody, &Agent(&far_one) }), Put(crowd, u"m_SpawnedGroups", { &group });
            TidyCrowd(machine, state, crowd);
            Expect(Count(group, u"m_Array") == 1 && At(group, u"m_Array") == &near_agent && Yes(far_one, u"m_ReadyToDestroy") && !Yes(near_one, u"m_ReadyToDestroy"), "who is far away from the player goes again");
            Way(near_one, u"Location") = { 9000, 0, 0 }, TidyCrowd(machine, state, crowd);
            Expect(Count(crowd, u"m_SpawnedGroups") == 0, "and a group of nobody is none");
        }
    };
}

int main()
{
    more_tasks = { { "SHAIGlobalServiceDynamicSpawning", "AsyncLoadComplete", "one: What About whole: Number", false }, { "Controller", "SetTeam", "whole: Which", false }, { "Controller", "Possess", "one: Who flag: Again", false },
        { "GameInfo", "AddDefaultInventory", "one: Who", false } };
    Test t;
    try
    {
        t.Requests(), t.Appearing(), t.Leaving();
    }
    catch (const std::exception& e)
    {
        t.Expect(false, e.what());
    }
    std::printf("%d failures\n", t.failures);
    return t.failures != 0;
}
