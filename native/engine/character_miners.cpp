// A miner on the ceiling: SHGame.AnimStateMinerJump (82BDAEB8 to 82BDB6E0) and -MinerCrawl (82BD83B8 to 82BD8E90); and the shadow mass, -MoveShadeMass (82BDBEB0, 82BDC338).
#include "monster_parts.h"

#include "components.h"
#include "mind_parts.h"
#include "player_turn.h"
#include "teleport.h"
#include "walks.h"
#include "world_checks.h"

namespace Native::Persons
{
    using namespace Monsters;
    using Minds::Needed;
    namespace
    {
        enum Physics : uint8_t { kNone = 0, kWalking = 1, kSpider = 8 };
        enum Stand : uint32_t { kStands = 19, kStandsLow, kCrouches, kOnCeiling, kTurning = 30 }; // states of a person
        constexpr Vector kDown{ 0.0f, 0.0f, -1.0f };

        Whose Monster(ScriptMachine& m, ScriptObject& state) { return WhoseIs(m, state, u"SHGame.SHPawn"); }
        ScriptObject* OwnTree(ScriptMachine& m, ScriptObject& state) { return BranchNamed(m, StageOf(m, state), Field<ScriptName>(m, state, u"m_Name")); }
        void SetState(ScriptMachine& m, ScriptObject& person, uint32_t which, bool on) { SetPawnState(m, person, which, on, nullptr); }

        Vector Seen(const Rotator& turn, const Vector& way) // 82343550: as somebody sees it who is turned like that
        {
            const Quaternion q = ToQuaternion(Matrix::FromRotationAndOrigin(turn, {}));
            return Turned({ -q.x, -q.y, -q.z, q.w }, way);
        }
        bool IsAhead(ScriptMachine& m, ScriptObject& state, const Vector& seen, const char16_t* widest, float* part = nullptr)
        {
            const float ahead = MulAdd(seen.y + seen.z, 0.0f, seen.x);
            if (part)
                *part = ahead;
            return ahead > float(Cos(double(float(double(Field<float>(m, state, widest)) * kDegree))));
        }
    }

    // ---- A jump to the ceiling or down from it ----

    namespace
    {
        enum Jump : uint8_t // MinerJumpState
        {
            kNotYet,
            kCrouching,
            kInTheAir,
            kLanding,
        };
        uint8_t& JumpNow(ScriptMachine& m, ScriptObject& state) { return Field<uint8_t>(m, state, u"MinerJumpState"); }

        void ShowJump(ScriptMachine& m, EngineState& engine, ScriptObject& state, const char16_t* plays, const char16_t* blends, float seconds)
        {
            ScriptObject* const tree = Field<ScriptObject*>(m, state, u"JumpTreeNode");
            if (!tree)
                throw ScriptError("a jump without its animations");
            if (const int32_t child = ChildNamed(m, *tree, Named(m, plays), false); child != -1)
                PlayOnBranch(m, engine, *tree, child, seconds, true, true, false);
            if (ScriptObject* blend = FirstBelow(m, *tree, ChildNamed(m, *tree, Named(m, blends), false), u"Engine.AnimNodeBlend"))
                SetBlendTarget(m, *blend, Field<float>(m, state, u"MinMaxBlendValue"), 0.0f);
        }

        void Fit(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& person) // another height, and the body hangs where it should
        {
            const float height = Field<float>(m, state, u"ResultingCylenderHeight");
            SwapHeight(m, engine, person, height);
            Field<Vector>(m, Needed(m, person, u"Mesh"), u"Translation") = { 0.0f, 0.0f, -height };
        }
    }

    void EnterMinerJump(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BDAF20
    {
        constexpr uint8_t kMoves = 3;
        Flag(m, state, u"bTransitionFinished") = false;
        const Whose who = Monster(m, state);
        if (!who)
            return;
        Field<uint8_t>(m, *who.mesh, u"RootMotionMode") = kMoves, JumpNow(m, state) = kNotYet;
        const ScriptName name = Field<ScriptName>(m, state, u"m_Name");
        if (ScriptObject* now = LastBranch(m, *who.stage); now && Field<ScriptName>(m, *now, u"NodeName") == name)
            return;
        ScriptObject* const tree = Field<ScriptObject*>(m, state, u"JumpTreeNode") = BranchNamed(m, *who.stage, name);
        if (!tree)
            return;
        ScriptObject* const action = As(m, ActionOf(m, *who.stage), u"SHGame.MinerActionJump");
        if (!action)
            throw ScriptError("a miner who jumps without an action");
        float up = Field<Vector>(m, *action, u"m_Destination").z - Field<Vector>(m, *who.person, u"Location").z;
        if (!Flag(m, state, u"JumpUp"))
            up = -up;
        const float least = Field<float>(m, state, u"MinJummpHeight");
        Field<float>(m, state, u"MinMaxBlendValue") = MulSub(LessMul(Field<float>(m, state, u"ResultingCylenderHeight"), 0.5f, up), 0.01f, least) / (Field<float>(m, state, u"MaxJummpHeight") - least);
        ShowJump(m, engine, state, u"Jump1", u"Jump1", 0.25f);
        JumpNow(m, state) = kCrouching;
    }

    void LeaveMinerJump(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BDB120
    {
        Finish(m, ActionOf(m, StageOf(m, state)));
        const Whose who = Monster(m, state);
        if (!who)
            throw ScriptError("nobody ends a jump");
        const bool up = Flag(m, state, u"JumpUp");
        SetState(m, *who.person, up ? kStands : kOnCeiling, false);
        SetState(m, *who.person, up ? kOnCeiling : kStands, true);
    }

    void MinerJumpHearsOfEnd(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject&) // 82BDB1F0
    {
        constexpr uint32_t kCeiling = 0x24DE;
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || Field<ScriptName>(m, branch, u"NodeName") != Field<ScriptName>(m, state, u"m_Name"))
            return;
        const Whose who = Monster(m, state);
        if (!who)
            return;
        ScriptObject& person = *who.person;
        const bool up = Flag(m, state, u"JumpUp");
        uint8_t& now = JumpNow(m, state);
        if (now == kCrouching)
        {
            ShowJump(m, engine, state, u"Jump2", u"Jump2", 0.0f);
            now = kInTheAir;
            SetPhysics(m, engine, person, kNone);
            SetRootMotion(m, *who.mesh, 0, 1);
            if (up)
                Fit(m, engine, state, person);
            MarkComponent(m, engine, Needed(m, person, u"Mesh"), Change::Place);
        }
        else if (now == kInTheAir)
        {
            ShowJump(m, engine, state, u"Jump3", u"Jump4", 0.0f); // lis r10,-31875 / addi r4,r10,-10392: the blend is looked for under another name than what plays
            float& eyes = Field<float>(m, person, u"BaseEyeHeight");
            if (up)
            {
                SetPhysics(m, engine, person, kSpider);
                const Vector from = Field<Vector>(m, person, u"Location");
                const float reach = Field<float>(m, Needed(m, person, u"CylinderComponent"), u"CollisionHeight") + Field<float>(m, person, u"MaxStepHeight");
                const LineHit hit = WorldLine(m, engine, nullptr, from, { from.x, from.y, from.z + reach }, ActorExtent(m, person), kCeiling);
                const bool there = hit.time < 1.0f;
                SetBase(m, engine, person, there ? hit.actor : nullptr, there ? hit.normal : kDown, nullptr, {}, true);
                eyes = 0.0f;
            }
            else
            {
                Fit(m, engine, state, person);
                SetPhysics(m, engine, person, kWalking);
                eyes = Field<float>(m, *m.DefaultObject(ClassObject(m, m.Program().Find(u"Engine.Pawn"))), u"BaseEyeHeight");
            }
            now = kLanding;
        }
        else
            now = kNotYet, Flag(m, state, u"bTransitionFinished") = true;
    }

    // ---- Along the ceiling ----

    namespace
    {
        enum Crawl : uint8_t // CrawlState
        {
            kUndecided,
            kRests,
            kTurns,
            kCrawls,
        };

        void StepAlong(ScriptMachine& m, EngineState& engine, ScriptObject& state, const Whose& who, float seconds) // 82BD85F8
        {
            ScriptObject &person = *who.person, &tree = Needed(m, state, u"CrawlTreeNode");
            uint8_t& now = Field<uint8_t>(m, state, u"CrawlState");
            const auto lasts = [&](const char16_t* name) { return Field<float>(m, state, name); };
            const Rotator turn = Field<Rotator>(m, person, u"Rotation");
            Vector way = Field<Vector>(m, person, u"InputMove");
            way.z = 0.0f; // stfs f31,96(r1)
            const bool wishes = Shorten(way);
            bool looks = wishes;
            if (!wishes)
                if (ScriptObject* attack = Field<ScriptObject*>(m, state, u"AttackAction")) // first towards the enemy
                {
                    Vector there = Towards(m, engine, person, *attack);
                    looks = Shorten(there);
                    way = Seen(turn, there);
                }
            float part = 0.0f;
            if (looks && !IsAhead(m, state, way, u"StopTurnAngle", &part))
            {
                if (now == kTurns)
                    return;
                Flag(m, state, u"BlockRequest") = true, now = kTurns;
                PlayOnBranch(m, engine, tree, ChildNamed(m, tree, Named(m, u"Turn"), false), lasts(u"TurnBlendTime"), true, false, false);
                return SetState(m, person, kTurning, true);
            }
            const int32_t forward = looks ? ChildNamed(m, tree, Named(m, u"MoveForward"), false) : -1;
            if (wishes && forward != -1)
            {
                if (now != kCrawls)
                {
                    PlayOnBranch(m, engine, tree, forward, lasts(u"ForwardBlendTime"), true, true, false);
                    SetState(m, person, kTurning, false);
                    now = kCrawls, Flag(m, state, u"BlockRequest") = false;
                }
                if (part >= 0.99f)
                    return;
                const Vector to = Turned(ToQuaternion(Matrix::FromRotationAndOrigin(turn, {})), way), from = Ahead(turn);
                const float all = lasts(u"MoveRotationRate") * seconds, by = 1.0f - all >= 0.0f ? all : 1.0f, rest = 1.0f - by;
                Vector next{ rest * from.x + to.x * by, from.y * rest + to.y * by, from.z * rest + to.z * by };
                Shorten(next);
                return TurnTo(m, engine, person, ToRotator(next));
            }
            if (now == kRests)
                return;
            if (const int32_t idle = ChildNamed(m, tree, Named(m, u"Idle"), false); idle != -1)
                PlayOnBranch(m, engine, tree, idle, lasts(u"IdleBlendTime"), true, true, false);
            SetState(m, person, kTurning, false);
            now = kRests, Flag(m, state, u"BlockRequest") = false;
        }
    }

    void EnterMinerCrawl(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BD84B8
    {
        const Whose who = Monster(m, state);
        if (!who)
            return;
        for (const uint32_t one : { kStands, kStandsLow, kCrouches })
            SetState(m, *who.person, one, false);
        SetState(m, *who.person, kOnCeiling, true);
        Finish(m, ActionOf(m, *who.stage));
        Field<ScriptObject*>(m, state, u"CrawlTreeNode") = OwnTree(m, state);
        SetRootMotion(m, *who.mesh, 3, 1);
        Field<uint8_t>(m, state, u"CrawlState") = kUndecided, Field<ScriptObject*>(m, state, u"AttackAction") = nullptr, Flag(m, state, u"BlockRequest") = false;
        StepAlong(m, engine, state, who, 0.0f);
    }

    void TickMinerCrawl(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BD83B8
    {
        const Whose who = Monster(m, state);
        if (!who)
            return;
        if (Field<uint8_t>(m, *who.person, u"Physics") != kSpider)
            SetPhysics(m, engine, *who.person, kSpider), Field<Vector>(m, *who.person, u"Floor") = kDown;
        SetRootMotion(m, *who.mesh, 3, 1);
        if (const uint8_t now = Field<uint8_t>(m, state, u"CrawlState"); now == kRests || now == kUndecided || now == kCrawls)
            StepAlong(m, engine, state, who, seconds);
    }

    void LeaveMinerCrawl(ScriptMachine& m, EngineState&, ScriptObject& state) // 82BD8A48
    {
        const Whose who = Monster(m, state);
        if (!who.mesh)
            return;
        if (!who.person)
            throw ScriptError("nobody crawls any more");
        SetRootMotion(m, *who.mesh, 3, 1);
        SetState(m, *who.person, kTurning, false);
    }

    void MinerCrawlHearsOfEnd(ScriptMachine& m, EngineState&, ScriptObject& state, ScriptObject& stage, ScriptObject& branch, ScriptObject&) // 82BD8AC0
    {
        if (&stage != Field<ScriptObject*>(m, state, u"m_AnimStageNode") || &branch != Field<ScriptObject*>(m, state, u"CrawlTreeNode"))
            return;
        const int32_t shown = ShownChild(m, branch);
        const auto among = [&](std::initializer_list<const char16_t*> names) {
            return std::ranges::any_of(names, [&](const char16_t* name) { return ChildNamed(m, branch, Named(m, name), false) == shown; });
        };
        if (among({ u"Turn", u"TurnLeft180", u"TurnRight180", u"TurnLeft90", u"TurnRight90" }))
            Field<uint8_t>(m, state, u"CrawlState") = kUndecided, Flag(m, state, u"BlockRequest") = false;
        else if (!among({ u"Idle", u"MoveForward" }))
            Field<uint8_t>(m, state, u"CrawlState") = kUndecided;
    }

    WalkerSays MinerCrawlAnswers(ScriptMachine& m, EngineState& engine, ScriptObject& state, ScriptObject* action) // 82BD8C90
    {
        constexpr uint8_t kAnywhere = 3; // MinerActionAttack.m_AttackType
        if (Flag(m, state, u"BreakOnDamage") && action && Is(m, *action, u"SHGame.PawnActionDamage"))
            return WalkerSays::Ask;
        if (Flag(m, state, u"BlockRequest"))
            return WalkerSays::Later;
        ScriptObject* const attack = As(m, action, u"SHGame.MinerActionAttack");
        if (!attack || Field<uint8_t>(m, *attack, u"m_AttackType") == kAnywhere)
            return WalkerSays::Ask;
        const Whose who = Monster(m, state);
        if (!who)
            throw ScriptError("nobody on the ceiling attacks");
        Vector way = Towards(m, engine, *who.person, *attack);
        Shorten(way);
        const bool ahead = IsAhead(m, state, Seen(Field<Rotator>(m, *who.person, u"Rotation"), way), u"MaximumAttackAngle");
        Field<ScriptObject*>(m, state, u"AttackAction") = ahead ? nullptr : attack;
        return ahead ? WalkerSays::Ask : WalkerSays::Later;
    }

    // ---- The shadow mass ----

    void EnterMoveShadeMass(ScriptMachine& m, EngineState& engine, ScriptObject& state) // 82BDC338
    {
        const Whose who = WhoseIs(m, state, u"Engine.Pawn");
        if (!who)
            return;
        SetRootMotion(m, *who.mesh, 2, 0);
        SetPhysics(m, engine, *who.person, kNone);
    }

    void TickMoveShadeMass(ScriptMachine& m, EngineState& engine, ScriptObject& state, float seconds) // 82BDBEB0
    {
        const Whose who = Monster(m, state);
        if (!who)
            return;
        ScriptObject& person = *who.person;
        if (Field<uint8_t>(m, person, u"Physics") != kNone)
            SetPhysics(m, engine, person, kNone);
        const Vector wish = Field<Vector>(m, person, u"MoveVelocity");
        const bool moves = wish.x != 0.0f || wish.y != 0.0f || wish.z != 0.0f;
        ScriptObject* const tree = TreeOf(m, state, moves ? u"Move" : u"Stand");
        Vector way;
        if (moves)
        {
            if (tree && ShownChild(m, *tree) != 0)
                PlayOnBranch(m, engine, *tree, 0, 0.1f, true, false, false);
            way = FlatUnit(wish);
        }
        else
        {
            if (tree && !IsCalled(m, *tree, ShownChild(m, *tree), u"Stand"))
                PlayOnBranch(m, engine, *tree, ChildNamed(m, *tree, Named(m, u"Stand"), false), 0.1f, true, false, false);
            way = Ahead({ 0, Field<Rotator>(m, person, u"ViewRotation").yaw, 0 });
        }

        const Matrix turned = Matrix::FromRotationAndOrigin(Field<Rotator>(m, person, u"Rotation"), Field<Vector>(m, person, u"Location"));
        const auto& a = turned.m;
        const auto along = [&](int i) { return MulAdd(a[i][0], way.x, MulAdd(a[i][1], way.y, a[i][2] * way.z)); };
        const float angle = float(Atan2(double(along(1)), double(along(0))));
        const float time = float(double(std::fabs(angle) * Field<float>(m, state, u"RotationRate")) * 0x1.45f306dc9c883p-2), part = seconds < time ? seconds / time : 1.0f;
        const Vector to = FromAngle(part * angle);
        const auto back = [&](int i) { return MulAdd(a[3][i], 0.0f, MulAdd(to.x, a[0][i], MulAdd(to.y, a[1][i], to.z * a[2][i]))); };
        TurnTo(m, engine, person, ToRotator(Vector{ back(0), back(1), back(2) }));

        const Vector by{ wish.x * seconds, wish.y * seconds, wish.z * seconds };
        if (by.x != 0.0f || by.y != 0.0f || by.z != 0.0f)
        {
            const Vector at = Field<Vector>(m, person, u"Location");
            PutAt(m, engine, person, { at.x + by.x, at.y + by.y, at.z + by.z });
        }
    }
}
