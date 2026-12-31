#include "ways.h"
#include "../core/scalar_math.h"
#include "ai_orders.h"
#include "behaviour_parts.h"
#include "chapters.h"
#include "conditions.h"
#include "mind_parts.h"
#include "minds.h"
#include "sequences.h"
#include "thinking.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace Native
{
    using namespace Steps;
    using namespace Minds;

    namespace
    {
        constexpr uint32_t kWalls = 9438; // what a line for a way stops at
        enum Phase : uint8_t { kBegins, kStarts, kEnds, kSearches }; // m_Phase of a request

        Vector Location(ScriptMachine& m, ScriptObject& actor) { return Field<Vector>(m, actor, u"Location"); }
        // The sums of squares in the orders of the original
        float YZX(const Vector& a, const Vector& b) { const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z; return MulAdd(x, x, MulAdd(z, z, y * y)); }
        float XZY(const Vector& a, const Vector& b) { const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z; return MulAdd(y, y, MulAdd(z, z, x * x)); }
        float ZXY(const Vector& a, const Vector& b) { const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z; return MulAdd(y, y, MulAdd(x, x, z * z)); }

        float FromLine(const Vector& p, const Vector& a, const Vector& b) // how far it is to the nearest place between two others. 82351D10
        {
            const Vector way{ b.x - a.x, b.y - a.y, b.z - a.z }, off{ p.x - a.x, p.y - a.y, p.z - a.z };
            const float along = MulAdd(off.x, way.x, MulAdd(off.z, way.z, off.y * way.y));
            if (!(along > 0.0f))
                return std::sqrt(MulAdd(off.x, off.x, MulAdd(off.z, off.z, off.y * off.y)));
            const float all = MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x));
            if (!(all > along))
                return std::sqrt(YZX(p, b));
            const float part = along / all;
            return std::sqrt(YZX(p, { a.x + way.x * part, part * way.y + a.y, a.z + way.z * part }));
        }

        void AppendTo(ScriptMachine& m, ScriptObject& path, ScriptObject* point, int32_t at)
        {
            ScriptArray& all = Field<ScriptArray>(m, path, u"m_Points");
            InsertInArray(ElementOf(m, path, u"m_Points"), all, at, 1);
            reinterpret_cast<ScriptObject**>(all.data)[at] = point;
        }
        ScriptObject& InTheAir(ScriptMachine& m, EngineState& state, const Vector& place) // 82CB1848: a place where nothing is
        {
            ScriptObject& there = MakeThought(m, state, u"SHGameAI.AIAgentPseudoActor");
            Field<ScriptObject*>(m, there, u"m_WrappedObject") = nullptr, Field<Vector>(m, there, u"m_PseudoPosition") = place;
            return there;
        }

        // One search with its rules
        struct Search
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& algorithm;
            ScriptObject& request;
            ScriptObject& person;
            double began = ChapterClock(state);
            ScriptObject& setting = Needed(m, algorithm, u"m_ActualSetting");
            Mind mind{ m, algorithm };

            template <typename T> T& Of(ScriptObject& o, const char16_t* name) const { return Field<T>(m, o, name); }
            const ScriptArray& List(ScriptObject& o, const char16_t* name) const { return Of<ScriptArray>(o, name); }
            bool Is(ScriptObject& o, const char16_t* cls) const { return IsJust(m, o, cls); }
            bool TookLong() const { return ChapterClock(state) - began > double(Of<float>(algorithm, u"m_MaximalTickTime")); }
            ScriptObject* Enemy() const { return m.Use(Of<ScriptObject*>(mind.Memory(), u"m_PriorityEnemy")); }
            void Join(ScriptObject& part) const { JoinMind(m, part, Of<ScriptObject*>(algorithm, u"m_BrainWrapper")); }
            ScriptObject* Kind(ScriptObject& o, const char16_t* name) const // of actor, if it has all that it needs
            {
                ScriptObject* const kind = m.Use(Of<ScriptObject*>(o, name));
                return kind && IsComplete(m, *kind) ? kind : nullptr;
            }
            bool IsKind(ScriptObject& o, const char16_t* name, ScriptObject& what) const { return IsOfKind(m, state, Needed(m, o, name), &what); }

            // ---- Those that somebody has in mind (m_InterestingPawns) ----

            void Gather(ScriptObject& o) const // 82CF58F0
            {
                enum Relation : uint8_t { kEnemy, kEnemies, kOthers, kAll }; // m_Relation
                Empty(m, o, u"m_InterestingPawns");
                ScriptObject& memory = mind.Memory();
                const auto add = [&](const char16_t* list) {
                    for (int32_t i = 0; i < List(memory, list).count; i++)
                        Append(m, o, u"m_InterestingPawns", At(List(memory, list), i));
                };
                switch (Of<uint8_t>(o, u"m_Relation"))
                {
                case kEnemies: add(u"m_Enemies"); break;
                case kOthers: add(u"m_Friends"), add(u"m_Neutrals"); break;
                case kEnemy:
                    if (ScriptObject* const enemy = Enemy())
                        Append(m, o, u"m_InterestingPawns", enemy);
                    break;
                case kAll: add(u"m_AllAgents"); break;
                }
            }
            // How far each of them is, put together to one number
            template <typename Measure> float OfAll(ScriptObject& o, const Measure& measure) const
            {
                const ScriptArray& all = List(o, u"m_InterestingPawns");
                const auto far = [&](int32_t i) {
                    ScriptObject& one = The(m, At(all, i));
                    if (!Of<bool>(o, u"m_UseFuturePositionRequired"))
                        return measure(PlaceOf(m, one));
                    ScriptObject* const who = As(m, Of<ScriptObject*>(one, u"m_WrappedObject"), u"SHGame.SHPawn"); // 82CBC360 knows no other place either
                    return measure(who ? Location(m, *who) : Vector{});
                };
                float value = far(0);
                for (int32_t i = 1; i < all.count; i++)
                    value = Behaviours::Combined(Of<uint8_t>(o, u"m_GroupOperation"), value, far(i));
                return value;
            }
            float Converted(ScriptObject& o, float value) const // 82CB7068
            {
                for (int32_t i = 0; i < List(o, u"m_Function").count; i++)
                    value = Behaviours::Converted(m, The(m, At(List(o, u"m_Function"), i)), value);
                return value;
            }
            bool JoinAll(ScriptObject& o, const char16_t* list) const
            {
                for (int32_t i = 0; i < List(o, list).count; i++)
                    if (ScriptObject* const one = At(List(o, list), i))
                        Join(*m.Use(one));
                    else
                        return false;
                return true;
            }

            // ---- Rules (SHGameAI.AIPathFindingRule) ----

            // Function 320, before a search. `ends`: the points near where the way is to lead
            bool BeginRule(ScriptObject& rule, const std::vector<ScriptObject*>& ends) const
            {
                Join(rule);
                const auto draw = [&] { return Of<float>(rule, u"m_ChosenValue") = Draw(m, Inside(m, rule, u"m_DesiredValue")), true; };
                if (Is(rule, u"SHGameAI.AIPathFindingRuleValidNP")) // 82D0E480
                {
                    ScriptObject* const kind = Kind(rule, u"m_SupportedNP");
                    return kind ? Join(*kind), true : false;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleDestinationReached") || Is(rule, u"SHGameAI.AIPathFindingRuleFreeDestinationNPExists")) // 82D0DFB0
                {
                    ScriptObject* const place = As(m, &request, u"SHGameAI.AIReqSpecificPosition");
                    if (!place)
                        return false;
                    std::vector<ScriptObject*>& open = state.points_wanted[&rule];
                    open.clear();
                    const Vector to = Of<Vector>(*place, u"m_TargetPosition");
                    const float most = Of<float>(rule, u"m_Tolerance");
                    for (ScriptObject* const point : ends)
                        if (XZY(Location(m, The(m, point)), to) < most * most && std::find(open.begin(), open.end(), point) == open.end())
                            open.push_back(point);
                    return true;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleSetMeReachable")) // 82D0E3C0
                    return Of<int32_t>(Needed(m, mind.State(), u"m_Me"), u"m_MyPathFindingReachabilityID") = Of<int32_t>(rule, u"m_MyID") = ++state.reach_searches, true;
                if (Is(rule, u"SHGameAI.AIPathFindingRuleEnemyReachable")) // 82D0DEC8
                {
                    ScriptObject* const enemy = Enemy();
                    return enemy ? Of<int32_t>(rule, u"m_EnemyReachabilityID") = Of<int32_t>(*enemy, u"m_MyPathFindingReachabilityID"), true : false;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleClause")) // 82D0DAE0
                {
                    const ScriptArray& all = List(rule, u"m_Conditions");
                    for (int32_t i = 0; i < all.count; i++)
                        if (!At(all, i) || !BeginRule(*m.Use(At(all, i)), ends))
                            return false;
                    return true;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleDistanceFromStart") || Is(rule, u"SHGameAI.AIPathFindingRuleEnemyDistance")) // 82D0DD18, 82D0DDE8
                    return draw();
                if (Is(rule, u"SHGameAI.AIPathFindingRulePawnsDistance")) // 82D0E1C8
                    return draw(), Gather(rule), true;
                if (Is(rule, u"SHGameAI.AIPathFindingRuleNPInVolume")) // 82D0E0E8
                    return Kind(rule, u"m_SupportedVolumes") != nullptr;
                if (Is(rule, u"SHGameAI.AIPathFindingRuleAIState")) // 82D0D9B8
                {
                    ScriptObject*& condition = Of<ScriptObject*>(rule, u"m_State");
                    if (condition && IsComplete(m, *m.Use(condition)))
                        return Join(*condition), true;
                    return condition = nullptr, false;
                }
                return false; // 82882AD0
            }

            // Function 324, whether it is so at a point; as it is asked for if the rule is negated
            bool Holds(ScriptObject& rule, ScriptObject& point) const { return Fits(rule, point) != Of<bool>(rule, u"m_Negated"); }
            bool Fits(ScriptObject& rule, ScriptObject& point) const
            {
                const auto compares = [&](float far) { return Compares(far, Of<uint8_t>(rule, u"m_Operation"), Of<float>(rule, u"m_ChosenValue")); };
                if (Is(rule, u"SHGameAI.AIPathFindingRuleValidNP")) // 82D0E510
                    return IsKind(rule, u"m_SupportedNP", point);
                if (const bool any = Is(rule, u"SHGameAI.AIPathFindingRuleFreeDestinationNPExists"); any || Is(rule, u"SHGameAI.AIPathFindingRuleDestinationReached")) // 82D0E0A0, 82D0DCE8
                {
                    std::vector<ScriptObject*>& open = state.points_wanted[&rule];
                    const auto it = std::find(open.begin(), open.end(), &point);
                    const bool was = it != open.end();
                    if (was)
                        open.erase(it); // it counts only once
                    return any ? !open.empty() : was;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleSetMeReachable")) // 82D0E420: only notes how far it is, for those who look for this one
                {
                    Of<int32_t>(point, u"ExtraCost") = Of<int32_t>(rule, u"m_MyID");
                    Of<int32_t>(point, u"FearCost") = WholeNumber(float(std::floor(double(Of<float>(point, u"LastDetourWeight") + 0.5f))));
                    return false;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleEnemyReachable")) // 82D0DF28
                {
                    if (Of<int32_t>(point, u"ExtraCost") != Of<int32_t>(rule, u"m_EnemyReachabilityID"))
                        return false;
                    const float wanted = Draw(m, Inside(m, rule, u"m_Distance"));
                    return Compares(float(Of<int32_t>(point, u"FearCost")), Of<uint8_t>(rule, u"m_Operation"), wanted);
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleClause")) // 82D0DBA0
                {
                    constexpr uint8_t kAny = 1;
                    const bool any = Of<uint8_t>(rule, u"m_Operation") == kAny;
                    const ScriptArray& all = List(rule, u"m_Conditions");
                    bool holds = !any;
                    for (int32_t i = 0; i < all.count && holds != any; i++)
                        holds = Holds(The(m, At(all, i)), point);
                    return holds;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleDistanceFromStart")) // 82D0DD50
                    return compares(std::sqrt(YZX(Of<Vector>(Needed(m, mind.Resources(), u"m_PosBody"), u"m_Act"), Location(m, point))));
                if (Is(rule, u"SHGameAI.AIPathFindingRuleEnemyDistance")) // 82D0DE20
                {
                    ScriptObject* const enemy = Enemy();
                    return enemy ? compares(std::sqrt(YZX(PlaceOf(m, *enemy), Location(m, point)))) : Of<bool>(rule, u"m_NoEnemyValue");
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRulePawnsDistance")) // 82D0E238
                {
                    if (List(rule, u"m_InterestingPawns").count <= 0)
                        return Of<bool>(rule, u"m_NoPawnValue");
                    const Vector here = Location(m, point);
                    return compares(OfAll(rule, [&](const Vector& place) { return std::sqrt(YZX(place, here)); }));
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleNPInVolume")) // 82D0E138
                {
                    const ScriptArray& touched = List(point, u"Touching");
                    for (int32_t i = 0; i < touched.count; i++)
                        if (IsKind(rule, u"m_SupportedVolumes", The(m, At(touched, i))))
                            return true;
                    return false;
                }
                if (Is(rule, u"SHGameAI.AIPathFindingRuleAIState")) // 82D0DA48
                {
                    ScriptObject* const condition = m.Use(Of<ScriptObject*>(rule, u"m_State"));
                    if (!condition)
                        return false;
                    BeginThought(m, state, *condition), GoOnThinking(m, state, *condition);
                    const bool holds = HoldsAsWanted(m, state, *condition);
                    return Finish(m, state, *condition), holds;
                }
                return true; // 82A84CA8
            }
            bool AnyHolds(const char16_t* rules, ScriptObject& point) const // 82D0B0A8
            {
                const ScriptArray& all = List(setting, rules);
                for (int32_t i = 0; i < all.count; i++)
                    if (Holds(The(m, At(all, i)), point))
                        return true;
                return false;
            }
            bool BeginRules(const char16_t* rules, const std::vector<ScriptObject*>& ends) const
            {
                for (int32_t i = 0; i < List(setting, rules).count; i++)
                    if (!BeginRule(The(m, At(List(setting, rules), i)), ends))
                        return false;
                return true;
            }

            // ---- How long a way counts (SHGameAI.AIPathFindingCostFunction) and what may be left of it (SHGameAI.AIPathFindingHeuristics) ----

            // Function 324 of both
            bool BeginCost(ScriptObject& cost) const
            {
                Join(cost);
                const auto both = [&](const char16_t* one, const char16_t* other) { // 82D0EF88
                    if (!Kind(cost, one) || !Kind(cost, other))
                        return false;
                    return Join(Needed(m, cost, one)), Join(Needed(m, cost, other)), true;
                };
                const bool left = Is(cost, u"SHGameAI.AIPathFindingHeuristicsClause");
                if (left || Is(cost, u"SHGameAI.AIPathFindingCostFunctionClause")) // 82D0EA48
                {
                    const ScriptArray& all = List(cost, left ? u"m_Heuristics" : u"m_Costs");
                    for (int32_t i = 0; i < all.count; i++)
                        if (!At(all, i) || !BeginCost(*m.Use(At(all, i))))
                            return false;
                    return true;
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionEuclidean") || Is(cost, u"SHGameAI.AIPathFindingHeuristicsConstant")) // 82A84CA8
                    return true;
                if (Is(cost, u"SHGameAI.AIPathFindingHeuristicsEuclidean")) // 82D0E758
                {
                    ScriptObject* const place = As(m, &request, u"SHGameAI.AIReqSpecificPosition");
                    return place ? Of<Vector>(cost, u"m_Destination") = Of<Vector>(*place, u"m_TargetPosition"), true : false;
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionEnemyClose") || Is(cost, u"SHGameAI.AIPathFindingHeuristicsEnemyDistance")) // 82D0E628
                    return JoinAll(cost, u"m_Function");
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionPawnDistance") || Is(cost, u"SHGameAI.AIPathFindingHeuristicsPawnsDistance")) // 82D0E800
                    return Gather(cost), JoinAll(cost, u"m_Function");
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionNPMultiPreference"))
                    return both(u"m_SpecificTypeNPA", u"m_SpecificTypeNPB");
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionNPPrefered"))
                    return both(u"m_SpecificTypeNPFrom", u"m_SpecificTypeNPTo");
                return false; // 82882AD0
            }

            // Function 320 of a cost: from a place (and who or what is there) to a point
            float Cost(ScriptObject& cost, const Vector& a, const Vector& b, ScriptObject& from, ScriptObject& to) const
            {
                constexpr float kLittle = 0x1.47ae14p-7f; // 0.01
                const auto number = [&](const char16_t* name) { return Of<float>(cost, name); };
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionEuclidean")) // 82D0EC70
                {
                    const float by = number(u"m_Randomization"), low = 1.0f - by, high = by + 1.0f;
                    return MulAdd(float(m.random.Next()) * (high - low), 0x1.0002p-15f, low) * std::sqrt(ZXY(a, b)); // 82463C90
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionClause")) // 82D0EB00
                {
                    const ScriptArray& all = List(cost, u"m_Costs");
                    float value = all.count > 0 ? Cost(The(m, At(all, 0)), a, b, from, to) : 0.0f;
                    for (int32_t i = 1; i < all.count; i++)
                        value = Behaviours::Combined(Of<uint8_t>(cost, u"m_GroupOperation"), value, Cost(The(m, At(all, i)), a, b, from, to));
                    return value;
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionEnemyClose")) // 82D0EBF8
                {
                    ScriptObject* const enemy = Enemy();
                    return enemy ? Converted(cost, FromLine(PlaceOf(m, *enemy), a, b)) : 0.0f;
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionNPMultiPreference")) // 82D0ECF8
                {
                    const bool from_a = IsKind(cost, u"m_SpecificTypeNPA", from), from_b = IsKind(cost, u"m_SpecificTypeNPB", from);
                    const bool to_a = IsKind(cost, u"m_SpecificTypeNPA", to), to_b = IsKind(cost, u"m_SpecificTypeNPB", to);
                    return number(from_a && to_b   ? u"m_ABModificator"
                                  : from_b && to_a ? u"m_BAModificator"
                                  : from_a && to_a ? u"m_AAModificator"
                                  : from_b && to_b ? u"m_BBModificator"
                                                   : u"m_RestModificator");
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionNPPrefered")) // 82D0EE88
                {
                    const bool one = IsKind(cost, u"m_SpecificTypeNPFrom", from), other = IsKind(cost, u"m_SpecificTypeNPTo", to);
                    return number(one && other ? u"m_SpecificTypesModificator" : u"m_OtherTypesModificator") * std::sqrt(XZY(a, b));
                }
                if (Is(cost, u"SHGameAI.AIPathFindingCostFunctionPawnDistance")) // 82D0F050: more if somebody is nearer to the way than to its beginning
                {
                    if (List(cost, u"m_InterestingPawns").count <= 0)
                        return number(u"m_NoPawnValue");
                    return Converted(cost, OfAll(cost, [&](const Vector& place) { return (std::sqrt(YZX(a, place)) + kLittle) / (FromLine(place, a, b) + kLittle); }));
                }
                throw NotWritten("how long a way is to " + Behaviours::NameOf(m, cost));
            }
            float Costs(const Vector& a, const Vector& b, ScriptObject& from, ScriptObject& to) const // 82D0B148
            {
                const ScriptArray& all = List(setting, u"m_CostFunction");
                float sum = 0.0f;
                for (int32_t i = 0; i < all.count; i++)
                    sum = Cost(The(m, At(all, i)), a, b, from, to) + sum;
                return sum;
            }

            // Function 320 of a guess
            float Left(ScriptObject& guess, const Vector& at) const
            {
                if (Is(guess, u"SHGameAI.AIPathFindingHeuristicsEuclidean")) // 82D0E7C8
                    return std::sqrt(ZXY(at, Of<Vector>(guess, u"m_Destination")));
                if (Is(guess, u"SHGameAI.AIPathFindingHeuristicsConstant")) // 82D0E620
                    return Of<float>(guess, u"m_Constant");
                if (Is(guess, u"SHGameAI.AIPathFindingHeuristicsClause")) // 82D0E568
                {
                    const ScriptArray& all = List(guess, u"m_Heuristics");
                    float value = all.count > 0 ? Left(The(m, At(all, 0)), at) : 0.0f;
                    for (int32_t i = 1; i < all.count; i++)
                        value = Behaviours::Combined(Of<uint8_t>(guess, u"m_GroupOperation"), value, Left(The(m, At(all, i)), at));
                    return value;
                }
                if (Is(guess, u"SHGameAI.AIPathFindingHeuristicsEnemyDistance")) // 82D0E6B0
                {
                    ScriptObject* const enemy = Enemy();
                    return enemy ? Converted(guess, std::sqrt(XZY(PlaceOf(m, *enemy), at))) : 0.0f;
                }
                if (Is(guess, u"SHGameAI.AIPathFindingHeuristicsPawnsDistance")) // 82D0E8C8
                {
                    if (List(guess, u"m_InterestingPawns").count <= 0)
                        return Of<float>(guess, u"m_NoPawnValue");
                    return Converted(guess, OfAll(guess, [&](const Vector& place) { return std::sqrt(YZX(place, at)); }));
                }
                throw NotWritten("how long a way may be to " + Behaviours::NameOf(m, guess));
            }

            // ---- The points where a way can begin or end (SHGameAI.AIPathFindingGetNearestNPs) ----

            std::vector<ScriptObject*> PointsNear(const Vector& place) const // 82D0D660: the furthest first
            {
                ScriptObject& nearest = Needed(m, setting, u"m_NearestNPs");
                const float most = Of<float>(nearest, u"m_MaximumDistance"), height = Of<float>(nearest, u"m_ZAxisTolerance");
                std::vector<ScriptObject*> found;
                for (ScriptObject* point = m.Use(Of<ScriptObject*>(*WorldInfo(state), u"NavigationPointList")); point; point = m.Use(Of<ScriptObject*>(*point, u"nextNavigationPoint")))
                {
                    const Members known = Inside(m, *point, u"NavOctreeObject"), box = known.Inside(u"BoundingBox");
                    if (known.Inside(u"OctreeNode").Get<int32_t>(u"Dummy") == 0)
                        continue;
                    const Vector &low = box.Get<Vector>(u"Min"), &high = box.Get<Vector>(u"Max"); // 825B1E00, 8267C900
                    const auto beyond = [](float v, float least, float greatest) { return v < least ? v - least : v > greatest ? v - greatest : 0.0f; };
                    const float x = beyond(place.x, low.x, high.x), y = beyond(place.y, low.y, high.y), z = beyond(place.z, low.z, high.z);
                    if (x * x + y * y + z * z > most * most)
                        continue;
                    if (!Of<bool>(*point, u"bBlocked") && !Steps::Is(m, *point, u"Engine.Teleporter") && std::fabs(place.z - Location(m, *point).z) < height)
                        found.push_back(point);
                }
                for (int32_t last = int32_t(found.size()) - 1; last > 0;) // 82D0FB48
                {
                    int32_t changed = 0;
                    for (int32_t i = 0; i < last; i++)
                        if (XZY(Location(m, *found[size_t(i)]), place) < XZY(Location(m, *found[size_t(i) + 1]), place))
                            std::swap(found[size_t(i)], found[size_t(i) + 1]), changed = i;
                    last = changed;
                }
                return found;
            }
            bool IsReachable(ScriptObject& point, const Vector& place, const char16_t* rules) const // 82D0D7B0: straight away, between a place and a point
            {
                ScriptObject& nearest = Needed(m, setting, u"m_NearestNPs");
                const Vector extent = Of<Vector>(mind.Navigation(), u"m_ExtentForPathFinding");
                if (!AnyHolds(rules, point))
                    return false;
                if (!Of<bool>(nearest, u"m_UseLineCheck"))
                    return true;
                const Vector there = Location(m, point);
                if (Of<uint8_t>(nearest, u"m_Phase") == 0)
                    return !WorldLine(m, state, &person, place, there, extent, kWalls).actor;
                const LineHit hit = WorldLine(m, state, &person, there, place, extent, kWalls);
                if (!hit.actor)
                    return true;
                // Somebody thinner may come through if only the end of the line does not fit
                const float far = std::sqrt(YZX(there, place));
                if (!(MulAdd(Of<float>(nearest, u"m_HowManyRadiaCanBeMissingToStartSecondCheck"), extent.x, hit.time * far) > far))
                    return false;
                const float by = Of<float>(nearest, u"m_RadiusMultiplierForSecondCheck");
                return !WorldLine(m, state, &person, there, place, { by * extent.x, by * extent.y, extent.z }, kWalls).actor;
            }

            // ---- The search ----

            void TakeSetting(ScriptObject* other) const // 82D0D0B0: the usual one, but for what another one sets
            {
                ScriptObject& usual = Needed(m, algorithm, u"m_BasicSetting");
                const auto take = [&](ScriptObject& from, const char16_t* name) {
                    const ObjectVariable& v = VariableOf(m, *setting.type, name);
                    CopyValue(v, setting.data + v.offset, from.data + VariableOf(m, *from.type, name).offset);
                };
                constexpr struct { const char16_t *name, *flag; } kAll[] = {
                    { u"m_RuleValidStartNP", u"m_RuleValidStartNPOverride" }, { u"m_RuleValidNP", u"m_RuleValidNPOverride" }, { u"m_RuleSuccess", u"m_RuleSuccessOverride" },
                    { u"m_RuleFail", u"m_RuleFailOverride" }, { u"m_Heuristics", u"m_HeuristicsOverride" }, { u"m_NearestNPs", u"m_NearestNPsOverride" },
                    { u"m_CostFunction", u"m_CostFunctionOverride" }, { u"m_CheckPawnDimensions", u"m_CheckPawnDimensionsOverride" },
                };
                m.MakeAgain(setting, usual); // 8236FC10: with rules of its own
                setting.object_template = Of<ScriptObject*>(setting, u"ObjectArchetype") = &usual;
                if (!other || !Steps::Is(m, *other, u"SHGameAI.AIPathFindingAlgorithmAStarSetting"))
                    return;
                for (const auto& one : kAll)
                    if (Of<bool>(*other, one.flag))
                        take(*other, one.name);
            }

            // What is still to be looked at, the most promising first; those that are equal in the order in which they came
            using Open = std::multimap<float, ScriptObject*>;

            void Pause(const Open& open, ScriptObject* best) const // goes on in the next frame
            {
                Of<bool>(request, u"m_NextTickRequired") = true;
                for (const auto& [cost, point] : open)
                {
                    ScriptArray& costs = Of<ScriptArray>(request, u"m_IntermediateOpenListCost");
                    InsertInArray(ElementOf(m, request, u"m_IntermediateOpenListCost"), costs, costs.count, 1);
                    reinterpret_cast<float*>(costs.data)[costs.count - 1] = cost;
                    Append(m, request, u"m_IntermediateOpenListNP", point);
                }
                Of<ScriptObject*>(request, u"m_BestTemporaryResult") = best;
            }
            void Reach(Open& open, ScriptObject& point, float cost, ScriptObject* before) const
            {
                Of<float>(point, u"LastDetourWeight") = cost, Of<ScriptObject*>(point, u"previousPath") = before;
                Of<int32_t>(point, u"TransientCost") = state.way_searches;
                open.emplace(Left(Needed(m, setting, u"m_Heuristics"), Location(m, point)) + cost, &point);
            }

            bool Run(const Vector& start) // 82D0B1E8
            {
                ScriptObject& body = Needed(m, person, u"CylinderComponent");
                const int32_t height = WholeNumber(Of<float>(body, u"CollisionHeight")), radius = WholeNumber(Of<float>(body, u"CollisionRadius"));
                const auto can = [&](const char16_t* what) { return int32_t(Of<bool>(person, what)); };
                const int32_t moves = can(u"bJumpCapable") * 8 + can(u"bCanSwim") * 4 + can(u"bCanFly") * 2 + can(u"bCanWalk"); // function 1112, 826A5540
                const int32_t fall = WholeNumber(Of<float>(person, u"AIMaxFallSpeedFactor") * Of<float>(person, u"MaxFallSpeed"));
                uint8_t& phase = Of<uint8_t>(request, u"m_Phase");
                Of<int32_t>(request, u"m_TickCount")++;
                Open open;
                ScriptObject* best = nullptr;
                if (phase == kBegins)
                    phase = kStarts, state.way_searches++;
                else
                {
                    const ScriptArray &costs = List(request, u"m_IntermediateOpenListCost"), &points = List(request, u"m_IntermediateOpenListNP");
                    for (int32_t i = 0; i < costs.count; i++)
                    {
                        if (i >= points.count)
                            throw ScriptError("a search that goes on with a point that it does not have");
                        if (ScriptObject* const point = At(points, i))
                            open.emplace(reinterpret_cast<const float*>(costs.data)[i], m.Use(point));
                    }
                    Of<bool>(request, u"m_NextTickRequired") = false;
                    best = m.Use(Of<ScriptObject*>(request, u"m_BestTemporaryResult"));
                    Empty(m, request, u"m_IntermediateOpenListCost"), Empty(m, request, u"m_IntermediateOpenListNP");
                    Of<ScriptObject*>(request, u"m_BestTemporaryResult") = nullptr;
                }
                const auto remove = [&](const char16_t* list, int32_t at, int32_t count) { RemoveFromArray(ElementOf(m, request, list), Of<ScriptArray>(request, list), at, count); };
                const char16_t *const starts = u"m_IntermediateStartNPs", *const ends = u"m_IntermediateEndNPs";
                if (phase == kStarts) // the nearest point that somebody can go to
                {
                    Of<uint8_t>(Needed(m, setting, u"m_NearestNPs"), u"m_Phase") = 0;
                    for (int32_t i = List(request, starts).count - 1; i >= 0 && open.empty(); i--)
                    {
                        ScriptObject* const point = m.Use(At(List(request, starts), i));
                        if (point && IsReachable(*point, start, u"m_RuleValidStartNP"))
                            if (const float cost = Costs(start, Location(m, *point), person, *point); !(cost < 0.0f))
                                Reach(open, *point, cost, nullptr);
                        remove(starts, i, 1);
                        if (TookLong())
                            return Pause(open, best), true;
                    }
                    Empty(m, request, starts);
                    phase = kEnds, Of<int32_t>(request, u"m_IntermediateIndex") = List(request, ends).count - 1;
                }
                if (phase == kEnds) // the nearest point from which they can go to the end, and those further away
                {
                    if (ScriptObject* const place = As(m, &request, u"SHGameAI.AIReqSpecificPosition"))
                    {
                        Of<uint8_t>(Needed(m, setting, u"m_NearestNPs"), u"m_Phase") = 1;
                        for (int32_t& i = Of<int32_t>(request, u"m_IntermediateIndex"); i >= 0;)
                        {
                            ScriptObject* const point = m.Use(At(List(request, ends), i));
                            if (point && IsReachable(*point, Of<Vector>(*place, u"m_TargetPosition"), u"m_RuleValidNP"))
                            {
                                remove(ends, 0, i), i = -1;
                                break;
                            }
                            remove(ends, i, 1), i--;
                            if (TookLong())
                                return Pause(open, best), true;
                        }
                    }
                    const ScriptArray& all = List(request, ends);
                    const std::vector<ScriptObject*> wanted(reinterpret_cast<ScriptObject**>(all.data), reinterpret_cast<ScriptObject**>(all.data) + all.count);
                    if (!BeginRules(u"m_RuleSuccess", wanted) || !BeginRules(u"m_RuleFail", wanted))
                        return false;
                    phase = kSearches;
                    if (TookLong())
                        return Pause(open, best), true;
                }
                if (phase != kSearches)
                    return false;
                while (!open.empty())
                {
                    ScriptObject& now = *open.begin()->second;
                    open.erase(open.begin());
                    const auto length = [&](ScriptObject& point) -> float& { return Of<float>(point, u"LastDetourWeight"); };
                    if (AnyHolds(u"m_RuleSuccess", now) && (!best || !(length(*best) <= length(now))))
                        best = &now;
                    if (best && (open.empty() || length(*best) <= open.begin()->first)) // nothing can be shorter
                        return Found(best), true;
                    const ScriptArray& ways = List(now, u"PathList");
                    for (int32_t i = 0; i < ways.count; i++)
                    {
                        ScriptObject* const way = m.Use(At(ways, i));
                        ScriptObject* const other = way ? m.Use(Inside(m, *way, u"End").Get<ScriptObject*>(u"Actor")) : nullptr;
                        if (!other || Steps::Is(m, *way, u"Engine.ProscribedReachSpec") || Of<bool>(*way, u"bDisabled")) // function 300
                            continue;
                        const auto number = [&](const char16_t* name) { return Of<int32_t>(*way, name); };
                        if (Of<bool>(setting, u"m_CheckPawnDimensions"))
                            if (number(u"CollisionRadius") < radius || number(u"CollisionHeight") < height || (number(u"reachFlags") & moves) != number(u"reachFlags") || number(u"MaxLandingVelocity") > fall)
                                continue;
                        if (Of<bool>(*other, u"bBlocked") || !AnyHolds(u"m_RuleValidNP", *other))
                            continue;
                        const float cost = Costs(Location(m, now), Location(m, *other), now, *other);
                        if (cost < 0.0f)
                            continue;
                        const float all = length(now) + cost;
                        if (Of<int32_t>(*other, u"TransientCost") == state.way_searches && all >= length(*other))
                            continue;
                        Reach(open, *other, all, &now);
                    }
                    if (TookLong())
                        return Pause(open, best), true;
                }
                return false;
            }
            void Found(ScriptObject* last) const // 82D0BFB8
            {
                ScriptObject& path = Needed(m, request, u"m_Path");
                for (ScriptObject* point = last; point; point = m.Use(Of<ScriptObject*>(*point, u"previousPath")))
                    AppendTo(m, path, As(m, AgentOf(m, state, point), u"SHGameAI.AIAgentActor"), 0);
            }

            bool Begin(ScriptObject* place) // the first half of 82D0C1A8
            {
                const Vector start = Location(m, person);
                if (!BeginRules(u"m_RuleValidNP", {}) || !BeginRules(u"m_RuleValidStartNP", {}))
                    return false;
                if (List(setting, u"m_RuleValidStartNP").count <= 0)
                    for (int32_t i = 0; i < List(setting, u"m_RuleValidNP").count; i++)
                        Append(m, setting, u"m_RuleValidStartNP", At(List(setting, u"m_RuleValidNP"), i));
                ScriptObject& nearest = Needed(m, setting, u"m_NearestNPs");
                Join(nearest);
                uint8_t& which = Of<uint8_t>(nearest, u"m_Phase");
                which = 0;
                const std::vector<ScriptObject*> starts = PointsNear(start);
                std::vector<ScriptObject*> ends;
                if (place)
                    which = 1, ends = PointsNear(Of<Vector>(*place, u"m_TargetPosition"));
                if (!BeginCost(Needed(m, setting, u"m_Heuristics")))
                    return false;
                for (int32_t i = 0; i < List(setting, u"m_CostFunction").count; i++)
                    if (!BeginCost(The(m, At(List(setting, u"m_CostFunction"), i))))
                        return false;
                for (ScriptObject* const point : starts)
                    Append(m, request, u"m_IntermediateStartNPs", point);
                for (ScriptObject* const point : ends)
                    Append(m, request, u"m_IntermediateEndNPs", point);
                return true;
            }
            bool Work(ScriptObject* other) // 82D0C1A8
            {
                const auto waits = [&] { return Of<bool>(request, u"m_NextTickRequired"); };
                if (!waits())
                    TakeSetting(other);
                ScriptObject* const place = As(m, &request, u"SHGameAI.AIReqSpecificPosition");
                if (!place && !As(m, &request, u"SHGameAI.AIReqSpecificNPPosition"))
                    return false;
                const Vector start = Location(m, person), to = place ? Of<Vector>(*place, u"m_TargetPosition") : Vector{};
                if ((!waits() && !Begin(place)) || !Run(start))
                    return false;
                ScriptObject& path = Needed(m, request, u"m_Path");
                const ScriptArray& points = List(path, u"m_Points");
                if (!waits())
                {
                    AppendTo(m, path, &InTheAir(m, state, start), 0);
                    if (place)
                        AppendTo(m, path, &InTheAir(m, state, to), points.count);
                    Of<Vector>(path, u"m_Destination") = place ? to : PlaceOf(m, The(m, At(points, points.count - 1)));
                }
                for (int32_t i = 0; i < points.count; i++) // 82CDFA88
                    if (!IsThere(m, The(m, At(points, i))))
                        return false;
                return true;
            }
        };

        // ---- Requests ----

        struct Request
        {
            ScriptMachine& m;
            EngineState& state;
            ScriptObject& service;
            ScriptObject& request;
            Mind mind{ m, service };
            ScriptObject& person = Needed(m, mind.Bridge(), u"m_Pawn");

            template <typename T> T& Of(ScriptObject& o, const char16_t* name) const { return Field<T>(m, o, name); }
            ScriptObject& Path() const { return Needed(m, request, u"m_Path"); }
            const ScriptArray& Points() const { return Of<ScriptArray>(Path(), u"m_Points"); }

            void SearchOwn() const // 82D0B020
            {
                ScriptObject* const other = KeptInMind(m, state, mind.Memory(), Of<ScriptName>(service, u"m_CustomSettingOverrideMemoryTag")); // 82C1FB30
                Search search{ m, state, Needed(m, service, u"m_CustomAlgorithm"), request, person };
                if (!search.Work(other))
                    Status(m, request) = kFailed;
                else if (!Of<bool>(request, u"m_NextTickRequired"))
                    Status(m, request) = kDone;
            }
            void ToPlace() const // 82CFB098
            {
                if (!Of<bool>(service, u"m_UseCustomPathFinding"))
                    throw NotWritten("a character looks for a way as the engine does it");
                SearchOwn();
            }
            void AlongPoints() const // 82CFB248: as far as each point can be seen from the last one
            {
                std::vector<ScriptObject*> points;
                for (int32_t i = 0; i < Points().count; i++)
                    points.push_back(At(Points(), i));
                Empty(m, Path(), u"m_Points");
                const Vector extent = Of<Vector>(service, u"m_ExtentForPathFinding");
                const auto is_free = [&](const Vector& from, const Vector& to) { return !WorldLine(m, state, &person, from, to, extent, kWalls).actor; };
                const auto place = [&](size_t i) { return PlaceOf(m, The(m, points[i])); };
                const auto add = [&](ScriptObject* point) { AppendTo(m, Path(), point, Points().count); }; // 823BC520
                if (points.empty())
                    throw ScriptError("a path without points"); // 82CFB248 asks its first one
                if (!is_free(Location(m, person), place(0)))
                {
                    Status(m, request) = kFailed;
                    return;
                }
                add(points[0]);
                for (size_t i = 1; i < points.size(); i++)
                {
                    if (!is_free(place(i - 1), place(i)))
                        break;
                    add(points[i]);
                }
                End();
            }
            void End() const // where its last point is
            {
                Of<Vector>(Path(), u"m_Destination") = PlaceOf(m, The(m, At(Points(), Points().count - 1)));
                Status(m, request) = kDone;
            }
            void InSight() const // 82CFB510: and only to a point from which the target can be seen
            {
                AlongPoints();
                if (Status(m, request) != kDone)
                    return;
                constexpr float kWide = 60.0f;
                ScriptArray& all = Of<ScriptArray>(Path(), u"m_Points");
                for (int32_t i = all.count - 1; i >= 0; i--)
                {
                    ScriptObject& target = Needed(m, request, u"m_LineOfSightTarget");
                    ScriptObject* const hit = WorldLine(m, state, &person, PlaceOf(m, target), PlaceOf(m, The(m, At(all, i))), { kWide, kWide, kWide }, kWalls).actor;
                    if (!hit || As(m, Of<ScriptObject*>(target, u"m_WrappedObject"), u"Engine.Actor") == hit)
                        break;
                    RemoveFromArray(ElementOf(m, Path(), u"m_Points"), all, i, 1);
                }
                if (all.count > 0)
                    End();
                else
                    Status(m, request) = kFailed;
            }
            void Above() const // 82CFB6D0: to the ceiling above a place
            {
                Vector extent = ActorExtent(m, person);
                extent.z = 0.0f;
                Vector& to = Of<Vector>(request, u"m_TargetPosition");
                const LineHit hit = WorldLine(m, state, &person, to, { to.x, to.y, to.z + Of<float>(request, u"m_MaximalUpDistance") }, extent, kWalls);
                if (!hit.actor)
                {
                    Status(m, request) = kFailed;
                    return;
                }
                to = { hit.location.x, hit.location.y, hit.location.z - 50.0f };
                ToPlace();
            }
            void Work() const
            {
                const auto is = [&](const char16_t* cls) { return Is(m, request, cls); };
                if (is(u"SHGameAI.AIReqSpecificPositionLineOfSightToTarget"))
                    InSight();
                else if (is(u"SHGameAI.AIReqSpecificPositionAbove"))
                    Above();
                else if (is(u"SHGameAI.AIReqRandomPosition")) // 82CFA918
                    throw NotWritten("a way to somewhere");
                else if (is(u"SHGameAI.SHAIReqInteraction")) // 82CFACA8
                    throw NotWritten("a way to something that can be used");
                else if (is(u"SHGameAI.AIReqSpecificPosition"))
                    Points().count == 0 ? ToPlace() : AlongPoints();
                else if (is(u"SHGameAI.AIReqSpecificNPPosition") && Of<bool>(service, u"m_UseCustomPathFinding"))
                    SearchOwn();
                else
                    Status(m, request) = kFailed;
            }
        };
    }

    void FindWay(ScriptMachine& m, EngineState& state, ScriptObject& service, ScriptObject& request)
    {
        if (!Is(m, request, u"SHGameAI.AIRequestPath"))
            Status(m, request) = kFailed;
        else if (!Field<bool>(m, request, u"m_Suspended"))
            Request{ m, state, service, request }.Work();
    }
}
