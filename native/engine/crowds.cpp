#include "crowds.h"

#include "ai_orders.h"
#include "aims.h"
#include "behaviour_parts.h"
#include "character_parts.h"
#include "conditions.h"
#include "level_steps.h"
#include "minds.h"
#include "newcomers.h"
#include "scalar_math.h"
#include "sequences.h"
#include "thinking.h"
#include "volumes.h"

#include <cmath>
#include <string>
#include <vector>

namespace Native
{
    using namespace Steps;
    using Behaviours::Needed;

    namespace
    {
        constexpr const char16_t *kSettings = u"m_WeatherLevelSetting", *kGroups = u"m_SpawnedGroups", *kNames = u"m_ArchetypeNamesToSpawn", *kLooks = u"m_LoadedArchetypes";
        enum Answer : uint8_t { kWaiting = 0, kDone = 1, kFailed = 2 }; // m_Status of a request
        constexpr uint8_t kNoTeam = 255;

        ScriptObject& The(ScriptMachine& m, ScriptObject* o) { return o ? *m.Use(o) : throw ScriptError("something that a crowd needs is not there"); }
        ScriptArray& List(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Field<ScriptArray>(m, o, name); }
        float Between(ScriptMachine& m, float low, float high) { return MulAdd(float(m.random.Next()) * (high - low), 0x1.0002p-15f, low); } // 82463C90
        int32_t Any(ScriptMachine& m, int32_t count) { return int32_t(float(m.random.Next()) * float(count) * 0x1p-15f); }                    // 82343E20

        ScriptObject& MemoryOf(ScriptMachine& m, ScriptObject& service) // 82D07650
        {
            ScriptObject& services = Needed(m, Needed(m, service, u"m_BrainWrapper"), u"m_Services");
            return The(m, As(m, ServiceOf(m, services, u"Memory"), u"SHGameAI.SHAIGlobalServiceMemory"));
        }
        ScriptObject* PlayerKnown(ScriptMachine& m, EngineState& state, ScriptObject& service) // 82D04E18
        {
            ScriptObject* const known = KeptInMind(m, state, MemoryOf(m, service), m.NameFrom(u"AI_Player"));
            return known ? As(m, known, u"SHGameAI.AIAgentPawn") : nullptr;
        }
        int32_t SettingFor(const ScriptArray& all, int32_t weather) { return weather < all.count ? weather : all.count - 1; } // -1: there is none

        // Adds some of the same text at a place of a list. 82308CE0, 82308D78
        void AddNames(ScriptMachine& m, ScriptObject& service, int32_t at, const std::u16string& name, int32_t count)
        {
            ScriptArray& names = List(m, service, kNames);
            for (int32_t i = 0; i < count; i++)
            {
                const int32_t place = at < 0 ? names.count : at;
                InsertInArray(ElementOf(m, service, kNames), names, place, 1);
                reinterpret_cast<std::u16string*>(names.data)[place] = name;
            }
        }

        // 82CF72C0: an area in which characters may appear, or other numbers of them than before
        void TakeRequest(ScriptMachine& m, ScriptObject& service, ScriptObject& asked)
        {
            uint8_t& answer = Field<uint8_t>(m, asked, u"m_Status");
            ScriptObject* const request = As(m, &asked, u"SHGameAI.SHAIServiceRequestAgentStatus");
            if (!request)
            {
                answer = kFailed;
                return;
            }
            ScriptObject& agent = Needed(m, *request, u"m_Agent");
            if (Is(m, agent, u"SHGameAI.AIAgentSpawningZone"))
            {
                Append(m, service, u"m_SpawnZones", &agent);
                answer = kDone;
                return;
            }
            ScriptObject* const other = As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGameAI.SHAIGlobalServiceDynamicSpawning");
            if (other && other != &service)
                CopyValue(VariableOf(m, *service.type, kSettings), reinterpret_cast<std::byte*>(&List(m, service, kSettings)), reinterpret_cast<const std::byte*>(&List(m, *other, kSettings)));
            else if (other) // it empties its own list first, and then there is nothing to take
                ResizeArray(ElementOf(m, service, kSettings), List(m, service, kSettings), 0);
            answer = other ? kDone : kFailed;
        }

        // 82D00400: who belongs to a group
        std::vector<uint8_t> Draft(ScriptMachine& m, const Members& group)
        {
            std::vector<uint8_t> kinds;
            const ScriptArray& all = group.Get<ScriptArray>(u"m_GroupMembers");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Members member = group.InList(u"m_GroupMembers", i);
                const ScriptArray& types = member.Get<ScriptArray>(u"m_MonsterType");
                if (types.count <= 0)
                    continue;
                const int32_t count = Behaviours::DrawnNumber(m, member.Inside(u"m_Number"));
                const bool alike = member.Get<bool>(u"m_MixedSelection"); // rlwinm r9,r10,0,0,0 / bne: one draw for all of them. The name says the opposite
                uint8_t kind = alike ? uint8_t(types.data[Any(m, types.count)]) : uint8_t(0);
                for (int32_t k = 0; k < count; k++)
                {
                    if (!alike)
                        kind = uint8_t(types.data[Any(m, types.count)]);
                    kinds.push_back(kind);
                }
            }
            return kinds;
        }

        // What the player sees, from a little behind them
        struct Sight
        {
            Vector from, ahead;
            float least = 0, most = 0, clear = 0; // squares: not nearer, not further, and how far somebody can see who appears
            float edge = 0;                       // cosine of half of the picture's angle

            bool Allows(const Vector& place) const // 82CF6BB8
            {
                const float x = place.x - from.x, y = place.y - from.y, z = place.z - from.z;
                const float square = MulAdd(z, z, MulAdd(x, x, y * y));
                if (square <= least || square >= most)
                    return false;
                if (square > clear)
                    return true;
                float scale = 1.0f;
                if (square != 1.0f)
                    scale = square < 1e-8f ? 0.0f : float(1.0 / std::sqrt(double(square)));
                return MulAdd(ahead.x, scale * x, MulAdd(ahead.z, scale * z, ahead.y * (scale * y))) < edge;
            }
        };

        Sight SightOf(ScriptMachine& m, ScriptObject& player, const Members& setting)
        {
            Sight s;
            const float least = setting.Get<float>(u"m_MinimalRangeForSelection"), most = setting.Get<float>(u"m_MaximalRangeForSelection"), clear = setting.Get<float>(u"m_MaximalVisibilityRange");
            s.least = least * least, s.most = most * most, s.clear = clear * clear;
            s.from = PlaceOf(m, player), s.ahead = WhereLooks(m, player);
            float angle = 75.0f;
            ScriptObject& person = The(m, As(m, Field<ScriptObject*>(m, player, u"m_WrappedObject"), u"SHGame.SHPawn"));
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, person, u"Controller"), u"SHGame.SHPlayerController");
            if (ScriptObject* const camera = controller ? As(m, Field<ScriptObject*>(m, *controller, u"PlayerCamera"), u"SHGame.SHPlayerCamera") : nullptr)
            {
                const Members seen = Inside(m, *camera, u"CameraCache").Inside(u"POV");
                s.ahead = Persons::Ahead(seen.Get<Rotator>(u"Rotation")), s.from = seen.Get<Vector>(u"Location"), angle = seen.Get<float>(u"FOV");
            }
            constexpr float kBehind = 200.0f;
            s.from = { s.from.x - s.ahead.x * kBehind, s.from.y - s.ahead.y * kBehind, s.from.z - s.ahead.z * kBehind };
            s.edge = float(Cos(float(double(angle) * 0.017453292519943295))); // the whole angle to each side
            return s;
        }

        // Function 312 of what an area covers: the points of paths in it
        std::vector<ScriptObject*> PointsIn(ScriptMachine& m, EngineState& state, ScriptObject& area)
        {
            std::vector<ScriptObject*> found;
            ScriptObject& shape = Needed(m, area, u"m_AreaCovering");
            const Vector middle = Field<Vector>(m, area, u"Location");
            Vector low, high;
            float round = 0;
            const bool volume = Is(m, shape, u"SHGameAI.SHAIAreaCoveringVolume"), cylinder = Is(m, shape, u"SHGameAI.SHAIAreaCoveringCylinder"); // 82CB8350, 82CB7DE8
            if (volume)
            {
                ScriptObject* const held = m.Use(Field<ScriptObject*>(m, shape, u"m_CoveringVolume"));
                if (!held)
                    return found;
                const Members bounds = Inside(m, Needed(m, *held, u"BrushComponent"), u"Bounds"); // function 308 of the volume
                const Vector origin = bounds.Get<Vector>(u"Origin"), extent = bounds.Get<Vector>(u"BoxExtent");
                low = { origin.x - extent.x, origin.y - extent.y, origin.z - extent.z }, high = { origin.x + extent.x, origin.y + extent.y, origin.z + extent.z };
            }
            else if (cylinder)
            {
                const float radius = Field<float>(m, shape, u"m_Radius"), height = Field<float>(m, shape, u"m_Height");
                round = std::sqrt(MulAdd(radius, radius, height * height));
            }
            else if (Is(m, shape, u"SHGameAI.SHAIAreaCoveringSphere")) // 82CB8008
                round = Field<float>(m, shape, u"m_Radius");
            else // 82A0BD40
                return found;

            // The original asks its tree of the level's paths, which gives them in another order
            for (ScriptObject* point = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"NavigationPointList")); point; point = m.Use(Field<ScriptObject*>(m, *point, u"nextNavigationPoint")))
            {
                const Members known = Inside(m, *point, u"NavOctreeObject"), box = known.Inside(u"BoundingBox");
                if (known.Inside(u"OctreeNode").Get<int32_t>(u"Dummy") == 0)
                    continue;
                const Vector &least = box.Get<Vector>(u"Min"), &most = box.Get<Vector>(u"Max");
                if (volume) // 8267CB50
                {
                    if (least.x > high.x || low.x > most.x || least.y > high.y || low.y > most.y || least.z > high.z || low.z > most.z)
                        continue;
                }
                else // 825B1E00
                {
                    const auto beyond = [](float v, float from, float to) { return v < from ? v - from : v > to ? v - to : 0.0f; };
                    const float x = beyond(middle.x, least.x, most.x), y = beyond(middle.y, least.y, most.y), z = beyond(middle.z, least.z, most.z);
                    if (x * x + y * y + z * z > round * round || !CoversPlace(m, state, shape, middle, Field<Vector>(m, *point, u"Location")))
                        continue;
                }
                found.push_back(&The(m, AgentOf(m, state, point)));
            }
            return found;
        }

        // 82CB7818: somebody with a mind
        ScriptObject* Bring(ScriptMachine& m, EngineState& state, ScriptObject& like, const Vector& at, const Vector& ahead)
        {
            const Rotator turned = ToRotator(ahead);
            ScriptObject* const person = As(m, MakeActor(m, state, Persons::ClassObject(m, like.type->id), nullptr, {}, at, turned, &like, false, nullptr), u"SHGame.SHPawn");
            if (!person)
                return nullptr;
            CountInFrame(m, state, *person);
            ScriptObject* const mind = MakeActor(m, state, Persons::ClassObject(m, m.Program().Find(u"SHGame.SHAIController")), nullptr, {}, at, turned, nullptr, false, nullptr);
            if (!mind)
            {
                RemoveActor(m, state, *person);
                return nullptr;
            }
            m.Tell(*mind, u"SetTeam", int32_t(kNoTeam));
            m.Tell(*mind, u"Possess", person, false);
            if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, *WorldInfo(state), u"Game")))
                m.Tell(*game, u"AddDefaultInventory", person);
            return person;
        }

        // 82CF7C80: one of those who are to come appears, if their looks are in memory and there is a good place
        void BringOne(ScriptMachine& m, EngineState& state, ScriptObject& service)
        {
            const ScriptArray &looks = List(m, service, kLooks), &names = List(m, service, kNames);
            ScriptObject* like = nullptr;
            int32_t which = -1;
            while (looks.count > 0 && !like)
            {
                ScriptObject* const first = m.Use(At(looks, 0));
                const std::u16string path = first ? first->path : u"None";
                for (which = 0; which < names.count && CompareText(path, reinterpret_cast<const std::u16string*>(names.data)[which]) != 0;)
                    which++;
                if (which < names.count)
                    like = first;
                if (!like)
                    RemoveFromArray(ElementOf(m, service, kLooks), List(m, service, kLooks), 0, 1);
            }
            if (!like)
                return;
            WeatherInMind(m, state, service);
            const ScriptArray& settings = List(m, service, kSettings);
            const int32_t at = SettingFor(settings, Field<int32_t>(m, service, u"m_LastWeatherLevel"));
            if (at < 0)
                return;
            ScriptObject& player = The(m, PlayerKnown(m, state, service));
            if (!As(m, Field<ScriptObject*>(m, player, u"m_WrappedObject"), u"SHGame.SHPawn"))
                return; // 82CF7C80 reads through a null pointer here. Nobody comes until the player has a body again (docs/phase8-baseline.md)
            const Sight sight = SightOf(m, player, InList(m, service, kSettings, settings, at));

            std::vector<ScriptObject*> areas;
            const ScriptArray& zones = List(m, service, u"m_SpawnZones");
            for (int32_t i = 0; i < zones.count; i++)
            {
                ScriptObject& zone = The(m, At(zones, i));
                ScriptObject* const area = As(m, Field<ScriptObject*>(m, zone, u"m_WrappedObject"), u"SHGameAI.SHAISphereOfInfluence");
                if (area && Field<bool>(m, *area, u"m_IsEnabled") && sight.Allows(PlaceOf(m, zone)))
                    areas.push_back(&zone);
            }
            if (areas.empty())
                return;
            ScriptObject* const area = As(m, Field<ScriptObject*>(m, *areas[size_t(Any(m, int32_t(areas.size())))], u"m_WrappedObject"), u"SHGameAI.SHAISphereOfInfluenceSpawningZone");
            std::vector<ScriptObject*> points;
            if (area && Field<bool>(m, *area, u"m_IsEnabled")) // function 952, 82D00268
                points = PointsIn(m, state, *area);
            ScriptObject* chosen = nullptr;
            while (!points.empty()) // all of them are drawn; the last good one is taken
            {
                const auto next = points.begin() + Any(m, int32_t(points.size()));
                ScriptObject& point = **next;
                points.erase(next);
                ScriptObject* const what = IsThere(m, point) ? Field<ScriptObject*>(m, point, u"m_WrappedObject") : nullptr;
                if (what && !As(m, what, u"SHGame.SHNavigationPointDoor") && !As(m, what, u"SHGame.SHNavigationPointRoof") && sight.Allows(PlaceOf(m, point)))
                    chosen = &point;
            }
            ScriptObject* const person = chosen ? Bring(m, state, *like, PlaceOf(m, *chosen), WhereLooks(m, *chosen)) : nullptr;
            if (!person)
                return;
            GiveOrder(m, *person, EnemyRequest(m, state, &player));
            const auto agent = [&] { return As(m, AgentOf(m, state, person), u"SHGameAI.AIAgentPawn"); };
            GiveOrder(m, *person, MemoryRequest(m, state, m.NameFrom(u"DynamicallySpawned"), agent()));
            if (Field<bool>(m, service, u"m_SpawnedKnowAboutPlayer"))
                if (ScriptObject* const mind = As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"OurGameAI.AIControllerBase"))
                    m.Event(*mind, u"SeePlayer", As(m, Field<ScriptObject*>(m, player, u"m_WrappedObject"), u"SHGame.SHPawn")); // 825B1A20
            const ScriptArray& groups = List(m, service, kGroups);
            if (groups.count <= 0)
                throw ScriptError("somebody of no group");
            Append(m, The(m, At(groups, groups.count - 1)), u"m_Array", agent());
            RemoveFromArray(ElementOf(m, service, kNames), List(m, service, kNames), which, 1);
        }
    }

    int32_t WeatherInMind(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        ScriptObject& memory = MemoryOf(m, service);
        const ScriptName name = m.NameFrom(u"AI_WeatherLevel");
        if (ScriptObject* const known = As(m, KeptInMind(m, state, memory, name), u"SHGameAI.SHAIHolderFloat"))
            return int32_t(Field<float>(m, *known, u"m_Value"));
        ScriptObject& calm = MakeThought(m, state, u"SHGameAI.SHAIHolderFloat");
        Field<float>(m, calm, u"m_Value") = 0;
        KeepInMind(m, state, memory, name, &calm);
        return 0;
    }

    void TidyCrowd(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        ScriptArray& asked = List(m, service, u"m_NewRequests");
        for (int32_t i = asked.count; i-- > 0;) // 82D056B0
            if (Field<uint8_t>(m, The(m, At(asked, i)), u"m_Status") != kWaiting)
                RemoveFromArray(ElementOf(m, service, u"m_NewRequests"), asked, i, 1);
        for (int32_t i = 0; i < asked.count; i++)
            TakeRequest(m, service, The(m, At(asked, i)));
        ResizeArray(ElementOf(m, service, u"m_NewRequests"), asked, 0);

        ScriptObject* const player = PlayerKnown(m, state, service);
        const ScriptArray& settings = List(m, service, kSettings);
        float range = 20250000.0f;
        if (const int32_t at = SettingFor(settings, Field<int32_t>(m, service, u"m_LastWeatherLevel")); at >= 0)
        {
            const float far_away = InList(m, service, kSettings, settings, at).Get<float>(u"m_DespawningRange");
            range = far_away * far_away;
        }
        ScriptArray& groups = List(m, service, kGroups);
        for (int32_t i = 0; i < groups.count; i++)
        {
            ScriptObject& group = The(m, At(groups, i));
            ScriptArray& all = List(m, group, u"m_Array");
            const ObjectVariable& element = ElementOf(m, group, u"m_Array");
            for (int32_t k = all.count; k-- > 0;) // 82D076E0
                if (!IsThere(m, The(m, At(all, k))))
                    RemoveFromArray(element, all, k, 1);
            for (int32_t k = 0; k < all.count; k++)
            {
                ScriptObject& agent = The(m, As(m, At(all, k), u"SHGameAI.AIAgentPawn"));
                bool leaves = !IsThere(m, agent);
                if (!leaves && player)
                {
                    const Vector here = PlaceOf(m, agent), there = PlaceOf(m, *player);
                    const float x = there.x - here.x, y = there.y - here.y, z = there.z - here.z;
                    leaves = MulAdd(x, x, MulAdd(z, z, y * y)) > range;
                    if (leaves)
                        Field<bool>(m, The(m, As(m, Field<ScriptObject*>(m, agent, u"m_WrappedObject"), u"SHGame.SHPawn")), u"m_ReadyToDestroy") = true;
                }
                if (leaves)
                    RemoveFromArray(element, all, k--, 1);
            }
            if (List(m, service, kNames).count == 0 && all.count == 0)
                RemoveFromArray(ElementOf(m, service, kGroups), groups, i--, 1);
        }
    }

    void BringCrowd(ScriptMachine& m, EngineState& state, ScriptObject& service)
    {
        const int32_t weather = WeatherInMind(m, state, service);
        const ScriptArray& settings = List(m, service, kSettings);
        int32_t& last = Field<int32_t>(m, service, u"m_LastWeatherLevel");
        float &since = Field<float>(m, service, u"m_RespawnPossibleSince"), &pause = Field<float>(m, service, u"m_NextRespawnDelay");
        const int32_t at = SettingFor(settings, last);
        if (at < 0)
            return;
        const Members setting = InList(m, service, kSettings, settings, at); // also if the weather changes now
        const Members wait = setting.Inside(u"m_PotentialRespawnTime");
        if (weather != last)
            last = weather, pause = Draw(m, wait);
        const float now = Field<float>(m, The(m, WorldInfo(state)), u"TimeSeconds");
        ScriptObject* const player = PlayerKnown(m, state, service);
        const auto again = [&] { since = now, pause = Draw(m, wait); };
        if (List(m, service, kNames).count > 0)
        {
            ScriptObject* const loader = LoaderOf(m, state); // 82CB7A40
            if (!loader || List(m, *loader, u"m_ThisFrameSpawnedPawns").count < Field<int32_t>(m, *loader, u"m_FrameSpawnedPawnsLimit"))
                BringOne(m, state, service);
            if (List(m, service, kNames).count == 0)
                again();
            return;
        }
        if (List(m, service, kGroups).count >= setting.Get<int32_t>(u"m_MaximalGroupNumber") || !player || !IsThere(m, *player))
        {
            since = now;
            return;
        }
        if (pause + since < now)
        {
            const float chance = setting.Get<float>(u"m_ChanceOfSpawn");
            if (Between(m, 0.0f, chance) > chance)
                return again();
        }
        if (pause + since >= now || List(m, service, u"m_SpawnZones").count <= 0)
            return;
        const int32_t with = SettingFor(settings, weather);
        const Members chosen = InList(m, service, kSettings, settings, with);
        const ScriptArray& groups = chosen.Get<ScriptArray>(u"m_Groups");
        if (groups.count <= 0)
            return;
        const auto weight = [&](int32_t i) { return std::fabs(chosen.InList(u"m_Groups", i).Get<float>(u"m_Weight")); };
        float even = 0, odd = 0, rest = 0; // added up in pairs
        for (int32_t i = 0; i + 1 < groups.count; i += 2)
            even += weight(i), odd += weight(i + 1);
        if (groups.count % 2)
            rest = weight(groups.count - 1);
        float left = Between(m, 0.0f, even + odd + rest);
        int32_t which = 0;
        for (; which < groups.count; which++)
            if (left -= weight(which); left < 0.0f)
                break;
        if (which == groups.count)
            throw ScriptError("no group was drawn for a crowd");
        const Members group = chosen.InList(u"m_Groups", which);
        Field<bool>(m, service, u"m_SpawnedKnowAboutPlayer") = group.Get<bool>(u"m_KnowAboutPlayer");
        std::vector<uint8_t> kinds = Draft(m, group);
        ScriptObject* const band = m.MakeObject(m.Program().Find(u"SHGameAI.UtilArrayOfAgents"), state.transient, {}, nullptr);
        Append(m, service, kGroups, &The(m, band));
        while (!kinds.empty())
        {
            const uint8_t kind = kinds.front();
            const int32_t count = int32_t(std::erase(kinds, kind)); // 82D01150
            const std::u16string name = ModelOfKind(m, kind);
            if (ScriptObject* const like = m.Use(FindObject(m, name, Persons::ClassObject(m, m.Program().Find(u"SHGame.SHPawn")), false)))
            {
                InsertInArray(ElementOf(m, service, kLooks), List(m, service, kLooks), 0, 1);
                reinterpret_cast<ScriptObject**>(List(m, service, kLooks).data)[0] = like;
                AddNames(m, service, 0, name, count);
            }
            else if (ScriptObject* const loader = LoaderOf(m, state))
            {
                const int32_t number = AskForObject(m, state, *loader, name, { &service, m.NameFrom(u"AsyncLoadComplete") }, nullptr);
                ScriptArray& wanted = List(m, service, u"m_AsyncLoadingRequestsIDs");
                InsertInArray(ElementOf(m, service, u"m_AsyncLoadingRequestsIDs"), wanted, wanted.count, 1);
                reinterpret_cast<int32_t*>(wanted.data)[wanted.count - 1] = number;
                AddNames(m, service, -1, name, count);
            }
        }
    }

    void RegisterCrowds(ScriptMachine& machine, EngineState&)
    {
        machine.Register(u"SHGameAI.SHAIGlobalServiceDynamicSpawning.AsyncLoadComplete", [](NativeCall& call) { // 82CF7C18
            ScriptMachine& m = call.machine;
            ScriptArray& wanted = List(m, *call.self, u"m_AsyncLoadingRequestsIDs");
            for (int32_t i = wanted.count; i-- > 0;)
                if (reinterpret_cast<const int32_t*>(wanted.data)[i] == call.Get<int32_t>(2))
                    RemoveFromArray(ElementOf(m, *call.self, u"m_AsyncLoadingRequestsIDs"), wanted, i, 1);
            if (ScriptObject* const like = As(m, call.Get<ScriptObject*>(0), u"SHGame.SHPawn"))
                Append(m, *call.self, kLooks, like);
        });
    }
}
