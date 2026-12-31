// How a character looks for a way through a level (ways.h): along points and the ways between them, with every rule, cost and guess that the game's
// characters have. With a made-up mind and no game data. The comparison with the original is native/parity/mind_parity.inl.

#include "../core/scalar_math.h"
#include "ai_orders.h"
#include "mind_world.h"
#include "minds.h"
#include "ways.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;

    // Four points: A, B and C stand in a line, D far beside it. One can go from A to C over B, or over D, which takes longer.
    struct Test : BehavingWorld
    {
        enum Result : uint8_t { kWaits = 0, kDone = 1, kFailed = 2 }; // m_Status of a request
        enum Compare : uint8_t { kLess = 0, kMore = 4 };
        using Objects = std::vector<ScriptObject*>;

        std::map<char, ScriptObject*> points;
        std::map<std::string, ScriptObject*> links;
        ScriptObject *usual = nullptr, *actual = nullptr, *algorithm = nullptr, *nearest = nullptr, *whatever = nullptr, *request = nullptr;

        Test()
        {
            const auto rule = [&] { ScriptObject& all = Make(u"SHGameAI.AIPathFindingRuleValidNP"); return In(all, u"m_SupportedNP") = whatever, &all; };
            whatever = &Make(u"SHGameAI.AIActorTypeWhatever"), nearest = &Make(u"SHGameAI.AIPathFindingGetNearestNPs");
            Real(*nearest, u"m_MaximumDistance") = 1000, Real(*nearest, u"m_ZAxisTolerance") = 100;
            usual = &Make(u"SHGameAI.AIPathFindingAlgorithmAStarSetting"), actual = &Make(u"SHGameAI.AIPathFindingAlgorithmAStarSetting");
            algorithm = &Part(u"SHGameAI.AIPathFindingAlgorithmAStar"), In(*algorithm, u"m_BasicSetting") = usual, In(*algorithm, u"m_ActualSetting") = actual, Real(*algorithm, u"m_MaximalTickTime") = 1000;
            ScriptObject& there = Make(u"SHGameAI.AIPathFindingRuleDestinationReached");
            Real(there, u"m_Tolerance") = 60;
            Put(*usual, u"m_RuleValidNP", { rule() }), Put(*usual, u"m_RuleSuccess", { &there }), Put(*usual, u"m_CostFunction", { &Make(u"SHGameAI.AIPathFindingCostFunctionEuclidean") });
            In(*usual, u"m_Heuristics") = &Make(u"SHGameAI.AIPathFindingHeuristicsEuclidean"), In(*usual, u"m_NearestNPs") = nearest;
            Yes(*ways, u"m_UseCustomPathFinding") = true, In(*ways, u"m_CustomAlgorithm") = algorithm, Way(*ways, u"m_ExtentForPathFinding") = { 10, 10, 10 };
            Point('A', { 0, 0, 0 }), Point('B', { 100, 0, 0 }), Point('C', { 200, 0, 0 }), Point('D', { 100, 300, 0 });
            Link("AB"), Link("BC"), Link("AD"), Link("DC");
            Stand(*murphy, {}, 20, 40), In(*murphy, u"CylinderComponent") = In(*murphy, u"CollisionComponent"), Yes(*murphy, u"bCanWalk") = true;
            Real(*murphy, u"MaxFallSpeed") = 100, Real(*murphy, u"AIMaxFallSpeedFactor") = 1;
        }
        void Point(char name, const Vector& at)
        {
            ScriptObject& point = Make(u"Engine.NavigationPoint");
            const Members known = Inside(machine, point, u"NavOctreeObject"), box = known.Inside(u"BoundingBox");
            Way(point, u"Location") = at, box.Get<Vector>(u"Min") = { at.x - 5, at.y - 5, at.z - 5 }, box.Get<Vector>(u"Max") = { at.x + 5, at.y + 5, at.z + 5 };
            known.Inside(u"OctreeNode").Get<int32_t>(u"Dummy") = 1;
            Agent(&point, u"SHGameAI.AIAgentActor");
            In(point, u"nextNavigationPoint") = In(*info, u"NavigationPointList"), In(*info, u"NavigationPointList") = points[name] = &point;
        }
        void Link(const std::string& name)
        {
            ScriptObject& way = *(links[name] = &Make(u"Engine.ReachSpec"));
            In(way, u"Start") = points[name[0]], Inside(machine, way, u"End").Get<ScriptObject*>(u"Actor") = points[name[1]];
            Whole(way, u"CollisionRadius") = Whole(way, u"CollisionHeight") = 100, Whole(way, u"reachFlags") = 1;
            Steps::Append(machine, *points[name[0]], u"PathList", &way);
        }
        ScriptObject& To(const Vector& place, const char16_t* kind = u"SHGameAI.AIReqSpecificPosition")
        {
            request = &Make(kind), In(*request, u"m_Path") = &Make(u"SHGameAI.AIPath");
            if (program.IsA(request->type->id, program.Find(u"SHGameAI.AIReqSpecificPosition")))
                Way(*request, u"m_TargetPosition") = place;
            return *request;
        }
        ScriptObject& Path() { return *In(*request, u"m_Path"); }
        uint8_t Go() { return FindWay(machine, state, *ways, *request), Byte(*request, u"m_Status"); }
        // The names of the points on the way, * for a place where none is; nothing if there is no way
        std::string Found()
        {
            if (Go() != kDone)
                return Byte(*request, u"m_Status") == kFailed ? "none" : "waits";
            std::string all;
            for (int32_t i = 0; i < Count(Path(), u"m_Points"); i++)
            {
                char name = '*';
                for (const auto& [letter, point] : points)
                    if (In(*At(Path(), u"m_Points", i), u"m_WrappedObject") == point)
                        name = letter;
                all += name;
            }
            return all;
        }
        std::string Usual() { return To({ 200, 10, 0 }), Found(); }
        float Length(char point) { return Real(*points[point], u"LastDetourWeight"); }
        bool Near(float a, float b) { return std::abs(a - b) < 0.01f; }

        ScriptObject& Rule(const char* kind) { return Make(u"SHGameAI.AIPathFindingRule" + std::u16string(kind, kind + std::strlen(kind))); }
        void Is(const std::string& found, const std::string& wanted, const char* what)
        {
            if (found != wanted)
                std::printf("      found %s instead of %s\n", found.c_str(), wanted.c_str());
            Expect(found == wanted, what);
        }

        void Ways()
        {
            const std::string plain = Usual();
            const bool ends = Way(Path(), u"m_Destination") == Vector{ 200, 10, 0 } && Way(*At(Path(), u"m_Points"), u"m_PseudoPosition") == Vector{} && Near(Length('C'), 200);
            Is(plain, "*ABC*", "the shortest way");
            Expect(ends, "where it begins and ends");
            ScriptObject &b = *points['B'], &way = *links["AB"];
            Yes(b, u"bBlocked") = true;
            Is(Usual(), "*ADC*", "around a point that is blocked");
            Yes(b, u"bBlocked") = false, Yes(way, u"bDisabled") = true;
            Is(Usual(), "*ADC*", "or a way that is closed");
            Yes(way, u"bDisabled") = false, Yes(*usual, u"m_CheckPawnDimensions") = true, Whole(way, u"CollisionRadius") = 10;
            Is(Usual(), "*ADC*", "or too narrow");
            Whole(way, u"CollisionRadius") = 100, Whole(way, u"CollisionHeight") = 39;
            Is(Usual(), "*ADC*", "or too low");
            Whole(way, u"CollisionHeight") = 100, Whole(way, u"reachFlags") = 1 | 8;
            const std::string jump = Usual();
            Yes(*murphy, u"bJumpCapable") = true;
            Is(jump + Usual(), "*ADC**ABC*", "or if somebody has to jump, and can or not");
            Whole(way, u"MaxLandingVelocity") = 101;
            Is(Usual(), "*ADC*", "or would fall too hard");
            Yes(*usual, u"m_CheckPawnDimensions") = false;
            Is(Usual(), "*ABC*", "if anybody asks");
            Put(*points['A'], u"PathList", {}), Is(Usual(), "none", "no way at all");
        }

        void Ends()
        {
            Yes(*nearest, u"m_UseLineCheck") = true;
            Way(*murphy, u"Location") = { 0, 100, 0 };
            Wall({ 0, 50, 0 });
            Is(Usual(), "*BC*", "the nearest point that one can go to straight away");
            // The end is checked too: somebody thinner may come through
            Wall({ 200, 40, 0 }), To({ 200, 58, 0 });
            Is(Found(), "none", "an end behind a wall");
            Real(*nearest, u"m_HowManyRadiaCanBeMissingToStartSecondCheck") = 100, Real(*nearest, u"m_RadiusMultiplierForSecondCheck") = 1, To({ 200, 58, 0 });
            const std::string wide = Found();
            Way(*points['C'], u"Location") = { 215, 0, 0 }, To({ 215, 58, 0 });
            const std::string still = Found();
            Real(*nearest, u"m_RadiusMultiplierForSecondCheck") = 0.1f, To({ 215, 58, 0 });
            Is(wide + still + Found(), "nonenone*BC*", "or only for those who are thin enough");
        }

        // Rules that allow a point
        void Rules()
        {
            const auto with = [&](ScriptObject& rule, bool negated = false) {
                Yes(rule, u"m_Negated") = negated, Put(*usual, u"m_RuleValidNP", { &rule });
                return Usual();
            };
            const auto value = [&](ScriptObject& rule, const char16_t* name, float v) { Inside(machine, rule, name).Get<float>(u"m_Value") = v; };
            Put(*usual, u"m_RuleValidStartNP", { At(*usual, u"m_RuleValidNP") });
            Way(*In(*body, u"m_PosBody"), u"m_Act") = {};
            ScriptObject& far = Rule("DistanceFromStart");
            value(far, u"m_DesiredValue", 250), Byte(far, u"m_Operation") = kLess;
            const std::string both = with(far);
            value(far, u"m_DesiredValue", 150);
            Is(both + with(far) + with(far, true), "*ABC*none*ADC*", "how far a point is from the beginning");

            ScriptObject &enemy = Person(u"SHGame.SHPawn", { 100, -30, 0 }), &his = Agent(&enemy), &close = Rule("EnemyDistance");
            value(close, u"m_DesiredValue", 50), Byte(close, u"m_Operation") = kMore;
            const std::string nobody = with(close);
            Yes(close, u"m_NoEnemyValue") = true;
            const std::string free = with(close);
            In(*memory, u"m_PriorityEnemy") = &his;
            Is(nobody + free + with(close), "none*ABC**ADC*", "not past the enemy");

            ScriptObject& pawns = Rule("PawnsDistance");
            enum Relation : uint8_t { kEnemy, kEnemies, kOthers, kAll };
            value(pawns, u"m_DesiredValue", 50), Byte(pawns, u"m_Operation") = kMore;
            std::string all;
            for (const uint8_t who : { kEnemy, kEnemies, kOthers, kAll })
                Byte(pawns, u"m_Relation") = who, Yes(pawns, u"m_NoPawnValue") = who == kOthers, all += with(pawns);
            Is(all, "*ADC*none*ABC*none", "or past those in mind, if there are any");
            ScriptObject &friend_ = Agent(&Person(u"SHGame.SHPawn", { 100, 330, 0 })), &other = Agent(&Person(u"SHGame.SHPawn", { 1000, 0, 0 }));
            Put(*memory, u"m_Friends", { &friend_ }), Put(*memory, u"m_Neutrals", { &other }), Put(*memory, u"m_AllAgents", { &his, &friend_ }), Put(*memory, u"m_Enemies", { &his });
            Byte(pawns, u"m_Relation") = kOthers, all = with(pawns);
            Byte(pawns, u"m_Relation") = kEnemies, Yes(pawns, u"m_UseFuturePositionRequired") = true, all += with(pawns);
            Byte(pawns, u"m_Relation") = kAll, all += with(pawns);
            Is(all, "*ABC**ADC*none", "the nearest of them counts");

            ScriptObject &inside = Rule("NPInVolume"), &volume = Make(u"Engine.PhysicsVolume");
            const std::string unset = with(inside);
            In(inside, u"m_SupportedVolumes") = whatever;
            const std::string none = with(inside);
            for (const char point : { 'C', 'D' })
                Put(*points[point], u"Touching", { &volume });
            Is(unset + none + with(inside), "nonenone*ADC*", "only through a volume");

            ScriptObject &when = Rule("AIState"), &always = Make(u"OurGameAI.AIStateAlwaysIn");
            const std::string never = with(when);
            In(when, u"m_State") = &always, Byte(always, u"m_Status") = 1;
            Is(never + with(when) + with(when, true), "none*ABC*none", "while something is so");

            ScriptObject& clause = Rule("Clause");
            Put(clause, u"m_Conditions", { &inside, &close });
            const std::string each = with(clause);
            Byte(clause, u"m_Operation") = 1;
            const std::string any = with(clause);
            Put(clause, u"m_Conditions", { nullptr });
            Is(each + any + with(clause), "*ADC**ADC*none", "several rules together");
            Is(with(Rule("")), "none", "a rule of no kind");
        }

        // Rules that end a search
        void Success()
        {
            const auto until = [&](ScriptObject& rule, bool to_place = true) {
                Put(*usual, u"m_RuleSuccess", { &rule });
                return to_place ? To({ 200, 10, 0 }) : To({}, u"SHGameAI.AIReqSpecificNPPosition"), Found();
            };
            ScriptObject &is_free = Rule("FreeDestinationNPExists"), &mine = Rule("SetMeReachable"), &his_way = Rule("EnemyReachable"), &there = Rule("DestinationReached");
            Real(is_free, u"m_Tolerance") = 60, Real(there, u"m_Tolerance") = 5;
            Is(until(is_free) + until(there) + until(there, false), "*A*nonenone", "a free point at the end, or none near enough");
            // Somebody notes how far all points are, and an enemy looks for one that is near them
            Is(until(mine), "none", "noting how far everything is ends nowhere");
            const bool noted = Whole(*points['C'], u"FearCost") == 200 && Whole(*points['D'], u"FearCost") == 316 && Whole(*points['D'], u"ExtraCost") == Whole(*me, u"m_MyPathFindingReachabilityID");
            const std::string nobody = until(his_way);
            In(*memory, u"m_PriorityEnemy") = me, Byte(his_way, u"m_Operation") = kMore, Inside(machine, his_way, u"m_Distance").Get<float>(u"m_Value") = 250;
            In(*usual, u"m_Heuristics") = &Make(u"SHGameAI.AIPathFindingHeuristicsConstant");
            const std::string found = until(his_way, false);
            Expect(noted, "how far they are");
            Is(nobody + found, "none*AD", "a point that is far from the enemy");
            Whole(*me, u"m_MyPathFindingReachabilityID") = 77;
            Is(until(his_way, false), "none", "if the enemy has been looking");
            Is(until(Rule("ValidNP")), "none", "a rule without what it needs");
        }

        // How long a way counts
        void Costs()
        {
            const auto cost = [&](const char* kind) -> ScriptObject& { return Make(u"SHGameAI.AIPathFindingCostFunction" + std::u16string(kind, kind + std::strlen(kind))); };
            const auto with = [&](ScriptObject& one) { return Put(*usual, u"m_CostFunction", { &one }), Usual(); };
            const auto kind = [&](const char16_t* cls) { ScriptObject& one = Make(u"SHGameAI.AIActorTypeDirect"); return Put(one, u"m_ActorType", { Class(cls) }), &one; };
            ScriptObject &prefers = cost("NPPrefered"), &between = cost("NPMultiPreference"), &both = cost("Clause"), &plain = cost("Euclidean");
            Point('T', { 100, 0, 50 }); // for the numbers of points only
            Is(with(prefers) + with(between), "nonenone", "costs without what they need");
            In(prefers, u"m_SpecificTypeNPFrom") = In(prefers, u"m_SpecificTypeNPTo") = kind(u"Engine.NavigationPoint");
            Real(prefers, u"m_SpecificTypesModificator") = 2, Real(prefers, u"m_OtherTypesModificator") = 5, Way(*murphy, u"Location") = { 0, -10, 0 };
            const std::string way = with(prefers);
            Expect(way == "*ABC*" && Near(Length('A'), 50) && Near(Length('C'), 450), "from points to points and from others");

            In(between, u"m_SpecificTypeNPA") = kind(u"Engine.NavigationPoint"), In(between, u"m_SpecificTypeNPB") = kind(u"SHGame.SHPawn");
            Real(between, u"m_AAModificator") = 1, Real(between, u"m_BAModificator") = 10;
            Expect(with(between).size() == 5 && Length('C') == 12, "between kinds of things");
            std::swap(In(between, u"m_SpecificTypeNPA"), In(between, u"m_SpecificTypeNPB")), Real(between, u"m_ABModificator") = 20, Real(between, u"m_BBModificator") = 3;
            const bool turned = with(between).size() == 5 && Length('C') == 26;
            In(between, u"m_SpecificTypeNPB") = kind(u"Engine.Volume"), Real(between, u"m_RestModificator") = 7;
            Expect(turned && with(between).size() == 5 && Length('C') == 21, "or others");

            Way(*murphy, u"Location") = {};
            Put(both, u"m_Costs", { &plain, &between }), Byte(both, u"m_GroupOperation") = 2;
            const bool sum = with(both) == "*ABC*" && Near(Length('C'), 221);
            Put(both, u"m_Costs", { &plain, nullptr });
            const std::string gap = with(both);
            Put(both, u"m_Costs", {});
            Expect(sum && gap == "none" && with(both).size() == 5 && Length('C') == 0, "several costs together");

            // A cost near the enemy, by a curve: 1000 at them, nothing from 100 on
            ScriptObject &close = cost("EnemyClose"), &curve = Curve({ { 0, 1000 }, { 100, 1 } });
            Put(close, u"m_Function", { nullptr });
            const std::string no_function = with(close);
            Put(close, u"m_Function", { &curve });
            const bool nobody = with(close).size() == 5 && Length('C') == 0;
            ScriptObject& his = Agent(&Person(u"SHGame.SHPawn", { 100, -10, 0 }));
            In(*memory, u"m_PriorityEnemy") = &his;
            Expect(no_function == "none" && nobody && with(close) == "*ADC*", "around an enemy");

            In(*usual, u"m_Heuristics") = &Make(u"SHGameAI.AIPathFindingHeuristicsConstant");
            ScriptObject& pawns = cost("PawnDistance");
            Put(pawns, u"m_Function", { &Curve({ { 0, 0 }, { 10, 10 } }) }), Byte(pawns, u"m_Relation") = 1, Real(pawns, u"m_NoPawnValue") = 3;
            const bool none = with(pawns).size() == 5 && Length('C') == 9;
            Put(*memory, u"m_Enemies", { &his });
            Expect(none && with(pawns) == "*ADC*", "or around all of them, if one comes nearer to them on the way");
            Put(*usual, u"m_CostFunction", { &cost("Clause") }), Is(with(cost("")), "none", "a cost of no kind");
            Real(plain, u"m_Randomization") = 0.5f;
            Expect(with(plain) == "*ABC*" && Length('C') >= 100 && Length('C') <= 300 && !Near(Length('C'), 200), "a cost with chance");
        }
        ScriptObject& Curve(std::initializer_list<std::pair<float, float>> all)
        {
            ScriptObject& one = Make(u"SHGameAI.AIUtilFunctionCurve");
            const Members curve = Inside(machine, one, u"m_Curve");
            for (const auto& [x, y] : all)
            {
                ScriptArray& list = curve.Get<ScriptArray>(u"m_Points");
                InsertInArray(curve.ElementOf(u"m_Points"), list, list.count, 1);
                const Members point = curve.InList(u"m_Points", list.count - 1);
                point.Get<float>(u"X") = x, point.Get<float>(u"Y") = y;
            }
            return one;
        }

        // What a way may still take: it leads the search, but the way stays the shortest one
        void Guesses()
        {
            const auto guess = [&](const char* kind) -> ScriptObject& { return Make(u"SHGameAI.AIPathFindingHeuristics" + std::u16string(kind, kind + std::strlen(kind))); };
            const auto with = [&](ScriptObject& one) { return In(*usual, u"m_Heuristics") = &one, Usual(); };
            ScriptObject &same = guess("Constant"), &enemy = guess("EnemyDistance"), &pawns = guess("PawnsDistance"), &all = guess("Clause"), &his = Agent(&Person(u"SHGame.SHPawn", { 200, 0, 0 }));
            Real(same, u"m_Constant") = 5, Byte(pawns, u"m_Relation") = 1;
            std::string ways_found = with(same) + with(enemy) + with(pawns);
            Put(all, u"m_Heuristics", { &same, &enemy }), Byte(all, u"m_GroupOperation") = 1, ways_found += with(all);
            In(*memory, u"m_PriorityEnemy") = &his, Put(*memory, u"m_Enemies", { &his });
            Is(ways_found + with(enemy) + with(pawns) + with(all), "*ABC**ABC**ABC**ABC**ABC**ABC**ABC*", "every guess leads to the shortest way");
            Put(all, u"m_Heuristics", { nullptr });
            Is(with(all) + with(guess("")), "nonenone", "but not without what it needs");
            To({}, u"SHGameAI.AIReqSpecificNPPosition"), In(*usual, u"m_Heuristics") = &guess("Euclidean");
            Is(Found(), "none", "how far it is to nowhere");
        }

        // A search that takes several frames
        void Pausing()
        {
            double clock = 0;
            state.chapter.clock = [&] { return clock += 1; };
            Real(*algorithm, u"m_MaximalTickTime") = 0.5f, To({ 200, 10, 0 });
            int32_t frames = 1;
            std::string found = Found();
            for (; found == "waits" && frames < 50; frames++)
                found = Found();
            Expect(found == "*ABC*" && frames > 4 && Whole(*request, u"m_TickCount") == frames && !Yes(*request, u"m_NextTickRequired") && Count(*request, u"m_IntermediateOpenListNP") == 0, "a little more in each frame");
            To({ 200, 10, 0 });
            while (Count(*request, u"m_IntermediateOpenListNP") == 0)
                Found();
            Put(*request, u"m_IntermediateOpenListNP", {});
            Expect(Refused([&] { Found(); }, "does not have"), "a list that lost its points");
        }

        // Rules of somebody's own
        void Settings()
        {
            ScriptObject &other = Make(u"SHGameAI.AIPathFindingAlgorithmAStarSetting"), &close = Rule("DistanceFromStart");
            Inside(machine, close, u"m_DesiredValue").Get<float>(u"m_Value") = 150, Put(other, u"m_RuleValidNP", { &close });
            Of<ScriptName>(*ways, u"m_CustomSettingOverrideMemoryTag") = Name(u"Mine"), KeepInMind(machine, state, *memory, Name(u"Mine"), &other);
            const std::string before = Usual();
            Yes(other, u"m_RuleValidNPOverride") = true;
            Is(before + Usual(), "*ABC*none", "rules that somebody has in mind");
            KeepInMind(machine, state, *memory, Name(u"Mine"), info);
            Is(Usual(), "*ABC*", "or something else");
        }

        void Requests()
        {
            To({}, u"SHGameAI.AIRequestPath"), Yes(*request, u"m_Suspended") = true;
            const bool waits = Go() == kWaits;
            Yes(*request, u"m_Suspended") = false;
            const bool plain = Go() == kFailed;
            request = &Make(u"OurGameAI.AIServiceRequest");
            Expect(waits && plain && Go() == kFailed, "requests that nobody can answer");
            const auto refuses = [&](const char16_t* kind, const char* why) { return To({}, kind), Refused([&] { Go(); }, why); };
            Expect(refuses(u"SHGameAI.AIReqRandomPosition", "a way to somewhere") && refuses(u"SHGameAI.SHAIReqInteraction", "can be used"), "what is not written");
            Yes(*ways, u"m_UseCustomPathFinding") = false;
            Expect(refuses(u"SHGameAI.AIReqSpecificPosition", "as the engine does it") && (To({}, u"SHGameAI.AIReqSpecificNPPosition"), Go()) == kFailed, "the engine's own way");
            Yes(*ways, u"m_UseCustomPathFinding") = true;

            // Along points that are given already, until something is in the way
            const auto agent = [&](char point) { return AgentOf(machine, state, points[point]); };
            const auto along = [&](const char16_t* kind) { To({ 200, 0, 0 }, kind), Put(Path(), u"m_Points", { agent('A'), agent('B'), agent('C') }); };
            along(u"SHGameAI.AIReqSpecificPosition");
            const std::string all = Found();
            const bool to = Way(Path(), u"m_Destination") == Vector{ 200, 0, 0 };
            ScriptObject& wall = Wall({ 150, 0, 0 });
            along(u"SHGameAI.AIReqSpecificPosition");
            const std::string part = Found();
            Way(*murphy, u"Location") = { 300, 0, 0 }, along(u"SHGameAI.AIReqSpecificPosition");
            Is(all + part + Found(), "ABCABnone", "along points");
            Expect(to, "to the last one");
            // To where something can be seen
            Way(*murphy, u"Location") = {}, Real(*In(wall, u"CollisionComponent"), u"CollisionHeight") = 200;
            const auto sees = [&](const Vector& target) {
                along(u"SHGameAI.AIReqSpecificPositionLineOfSightToTarget"), In(*request, u"m_LineOfSightTarget") = &Agent(&Person(u"SHGame.SHPawn", target));
                return Found();
            };
            Is(sees({ 50, 50, 0 }) + sees({ 400, 0, 0 }), "Anone", "as far as something can be seen from there");
            Way(*murphy, u"Location") = { 300, 0, 0 };
            Is(sees({ 50, 0, 0 }), "none", "or no way there");
            // To the ceiling
            Way(*murphy, u"Location") = {}, To({ 200, 0, 0 }, u"SHGameAI.AIReqSpecificPositionAbove"), Real(*request, u"m_MaximalUpDistance") = 500;
            const std::string sky = Found();
            Wall({ 200, 0, 270 }), To({ 200, 0, 0 }, u"SHGameAI.AIReqSpecificPositionAbove"), Real(*request, u"m_MaximalUpDistance") = 500;
            const std::string under = Found();
            Is(sky + under, "none*ABC*", "to a ceiling");
            Expect(std::abs(Way(*request, u"m_TargetPosition").z - 20) < 1, "a little below it");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Ways, &Test::Ends, &Test::Rules, &Test::Success, &Test::Costs, &Test::Guesses, &Test::Pausing, &Test::Settings, &Test::Requests })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
