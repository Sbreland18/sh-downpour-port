#include "reach.h"

#include "ai_orders.h"
#include "components.h"
#include "game_turn.h"
#include "input_sets.h"
#include "level_steps.h"
#include "offers.h"
#include "player_settings.h"
#include "scalar_math.h"
#include "sequences.h"
#include "text.h"
#include "thinking.h"
#include "world_checks.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr uint8_t kByItself = 0, kOnItsOwn = 1; // of SHInteraction.E_InteractionExecution: without asking, by what the player does or by an order

        void Clear(ScriptMachine& m, ScriptObject& o, const char16_t* list) { ResizeArray(ElementOf(m, o, list), Field<ScriptArray>(m, o, list), 0); }
        template <typename T> void Add(const ObjectVariable& element, ScriptArray& list, const T& one)
        {
            InsertInArray(element, list, list.count, 1);
            reinterpret_cast<T*>(list.data)[list.count - 1] = one;
        }
        bool Has(const ScriptArray& list, const ScriptObject* one)
        {
            ScriptObject** const all = reinterpret_cast<ScriptObject**>(list.data);
            return std::find(all, all + list.count, one) != all + list.count;
        }

        Vector Ahead(const Rotator& turn) // 8234FF38
        {
            const Matrix axes = Matrix::FromRotationAndOrigin(turn, {});
            return { axes.m[0][0], axes.m[0][1], axes.m[0][2] };
        }
        Vector AheadOf(ScriptMachine& m, ScriptObject& who) { return Ahead(Field<Rotator>(m, who, u"Rotation")); }

        // 82B13070: from where and which way the player looks
        void ViewOf(ScriptMachine& m, ScriptObject& who, Vector& eyes, Vector& ahead)
        {
            eyes = Field<Vector>(m, who, u"Location"); // function 1208, 824DC098
            eyes.z += Field<float>(m, who, u"BaseEyeHeight");
            ahead = AheadOf(m, who);
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, who, u"Controller"), u"SHGame.SHPlayerController");
            if (!controller)
                return;
            ahead = Ahead(ViewpointOf(m, *controller).turn);
        }

        // 82B23B98: something that is used without asking is used once as long as it stays near
        bool IsNew(ScriptMachine& m, ScriptObject& reach, uint8_t id, ScriptObject& what)
        {
            ScriptArray& all = Field<ScriptArray>(m, reach, u"m_AutoExecution");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, reach, u"m_AutoExecution", all, i); one.Get<ScriptObject*>(u"m_Actor") == &what && one.Get<uint8_t>(u"m_ActionID") == id)
                    return one.Get<bool>(u"m_Valid") = true, false;
            InsertInArray(ElementOf(m, reach, u"m_AutoExecution"), all, all.count, 1);
            const Members one = InList(m, reach, u"m_AutoExecution", all, all.count - 1);
            one.Get<ScriptObject*>(u"m_Actor") = &what, one.Get<uint8_t>(u"m_ActionID") = id, one.Get<ScriptObject*>(u"m_Request") = nullptr, one.Get<bool>(u"m_Valid") = true;
            return true;
        }

        // In 82B134A8, from 82B135F0: gives the player's body the order to use something
        void UseAtOnce(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who, ScriptObject& way, ScriptObject& what)
        {
            ScriptObject* const user = AgentOf(m, state, &who); // only an action of its own kind needs to know the user, but the ones asked for most come first
            ScriptObject* const target = m.Use(Field<ScriptObject*>(m, way, u"m_Target"));
            const uint8_t id = Field<uint8_t>(m, way, u"m_ID");
            ScriptObject* request = nullptr;
            if (Field<uint8_t>(m, way, u"m_Execution") == kOnItsOwn)
            {
                ScriptObject* const known = As(m, AgentOf(m, state, target), u"SHGameAI.AIAgentActor");
                if (!known)
                    throw ScriptError("a thing that the artificial intelligence does not know");
                ScriptObject& agent = AgentFor(m, state, As(m, Field<ScriptObject*>(m, *known, u"m_WrappedObject"), u"Engine.Actor"), id, user);
                ScriptObject& command = MakeThought(m, state, u"SHGameAI.SHAICommandInteractSpecial"); // 82B1E670
                Field<ScriptObject*>(m, command, u"m_Interaction") = &agent;
                request = &RequestFor(m, state, command, 1);
            }
            else // 82B12810
            {
                request = &MakeThought(m, state, u"SHGame.SHAIServiceRequestInputInteract");
                Field<ScriptObject*>(m, *request, u"m_InteractionAgent") = &AgentFor(m, state, target, id, user);
                const ScriptArray& all = Field<ScriptArray>(m, reach, u"m_AutoExecution");
                for (int32_t i = 0; i < all.count; i++)
                    if (const Members one = InList(m, reach, u"m_AutoExecution", all, i); one.Get<ScriptObject*>(u"m_Actor") == &what && one.Get<uint8_t>(u"m_ActionID") == id)
                    {
                        one.Get<ScriptObject*>(u"m_Request") = request;
                        break;
                    }
            }
            GiveOrder(m, who, *request);
        }

        // 82B134A8: something near, how it can be used, and how good a choice it is
        void Consider(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who, const Vector& eyes, const Vector& ahead, ScriptObject& what)
        {
            if (!CanBeUsed(m, what))
                return;
            if (!Field<bool>(m, reach, u"m_CollectOnly") && GlowsNearby(m, what))
                Append(m, reach, u"m_CurrInRange", &what);
            std::vector<ScriptObject*> found;
            OffersOf(m, state, what, who, found);
            const int32_t first = Field<ScriptArray>(m, reach, u"m_EnumIList").count;
            float best = 1000000.0f;
            Vector place = Field<Vector>(m, what, u"Location");
            for (size_t i = found.size(); i-- > 0;)
            {
                const uint8_t execution = Field<uint8_t>(m, *found[i], u"m_Execution");
                const ScriptArray& allowed = Field<ScriptArray>(m, reach, execution == kOnItsOwn ? u"m_AllowedForced" : u"m_Allowed");
                const uint8_t *const ids = reinterpret_cast<const uint8_t*>(allowed.data), id = Field<uint8_t>(m, *found[i], u"m_ID");
                const bool may = std::find(ids, ids + allowed.count, id) != ids + allowed.count;
                if (!may || execution == kByItself || execution == kOnItsOwn)
                {
                    if (may && IsNew(m, reach, id, what))
                        UseAtOnce(m, state, reach, who, *found[i], what);
                    found.erase(found.begin() + ptrdiff_t(i));
                    continue;
                }
                const ScriptArray& points = Field<ScriptArray>(m, *found[i], u"m_TargetPoints");
                for (int32_t k = points.count; k-- > 0;)
                {
                    const Vector& at = reinterpret_cast<Vector*>(points.data)[k];
                    const Vector way{ at.x - eyes.x, at.y - eyes.y, at.z - eyes.z };
                    const float squared = MulAdd(way.y, way.y, MulAdd(way.z, way.z, way.x * way.x));
                    Vector to = way;
                    if (squared < 0x1.5798eep-27f)
                        to = {};
                    else if (squared != 1.0f)
                    {
                        const float by = float(1.0 / std::sqrt(double(squared)));
                        to = { by * way.x, by * way.y, by * way.z };
                    }
                    const float same = MulAdd(ahead.z, to.z, MulAdd(ahead.y, to.y, ahead.x * to.x));
                    const float value = same > 0.0f ? (1.0f - same) * squared : squared * 2.0f; // what is behind counts as far
                    if (value < best)
                        best = value, place = at;
                }
            }
            if (found.empty())
                return;
            for (ScriptObject* one : found)
                Append(m, reach, u"m_EnumIList", one);
            ScriptArray& all = Field<ScriptArray>(m, reach, u"m_EnumAList");
            InsertInArray(ElementOf(m, reach, u"m_EnumAList"), all, all.count, 1);
            const Members one = InList(m, reach, u"m_EnumAList", all, all.count - 1);
            one.Get<ScriptObject*>(u"m_Actor") = &what, one.Get<int32_t>(u"m_Idx") = first, one.Get<int32_t>(u"m_Num") = int32_t(found.size());
            one.Get<float>(u"m_Value") = best, one.Get<Vector>(u"m_TargetPoint") = place;
            Add(ElementOf(m, reach, u"m_DbgCurrList"), Field<ScriptArray>(m, reach, u"m_DbgCurrList"), place);
        }

        // 82B534D8: what is near of the things that can be used; the list loses those that are gone. The last found is the first of the list.
        std::vector<ScriptObject*> Near(ScriptMachine& m, ScriptObject& lists, const Vector& at, float distance)
        {
            std::vector<ScriptObject*> near_by;
            ScriptArray& all = Field<ScriptArray>(m, lists, u"m_Interactions");
            for (int32_t i = all.count; i-- > 0;)
            {
                ScriptObject* const one = m.Use(At(all, i));
                if (!one || IsLeaving(m, *one))
                {
                    reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1);
                    RemoveFromArray(ElementOf(m, lists, u"m_Interactions"), all, all.count - 1, 1);
                    continue;
                }
                const Vector& there = Field<Vector>(m, *one, u"Location");
                const float x = there.x - at.x, y = there.y - at.y, z = there.z - at.z;
                if (MulAdd(z, z, MulAdd(x, x, y * y)) < distance * distance)
                    near_by.push_back(one);
            }
            return near_by;
        }

        // 82B13190
        void Collect(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who, const Vector& eyes, const Vector& ahead)
        {
            ScriptArray &now = Field<ScriptArray>(m, reach, u"m_CurrInRange"), &before = Field<ScriptArray>(m, reach, u"m_PrevInRange");
            ResizeArray(ElementOf(m, reach, u"m_PrevInRange"), before, now.count);
            std::copy(now.data, now.data + size_t(now.count) * sizeof(ScriptObject*), before.data);
            Clear(m, reach, u"m_CurrInRange");
            ScriptArray& used = Field<ScriptArray>(m, reach, u"m_AutoExecution");
            const auto of_used = [&](int32_t i) { return InList(m, reach, u"m_AutoExecution", used, i); };
            const ptrdiff_t size = ptrdiff_t(ElementOf(m, reach, u"m_AutoExecution").element_size);
            const auto forget = [&](int32_t i) { // the last takes its place
                if (i != used.count - 1)
                    CopyValue(ElementOf(m, reach, u"m_AutoExecution"), used.data + ptrdiff_t(i) * size, used.data + ptrdiff_t(used.count - 1) * size);
                RemoveFromArray(ElementOf(m, reach, u"m_AutoExecution"), used, used.count - 1, 1);
            };
            for (int32_t i = used.count; i-- > 0;)
                if (ScriptObject* request = m.Use(of_used(i).Get<ScriptObject*>(u"m_Request")); request && Field<uint8_t>(m, *request, u"m_Status") == 2) // it failed
                    forget(i);
                else
                    of_used(i).Get<bool>(u"m_Valid") = false;
            const auto there = [&](ScriptObject* one) {
                return one && one != &who && !Field<bool>(m, *m.Use(one), u"bHidden") && !Field<bool>(m, *one, u"bPendingDelete") && Field<bool>(m, *one, u"bScriptInitialized");
            };
            const ScriptArray& always = Field<ScriptArray>(m, reach, u"m_WhiteList");
            if (state.entities)
            {
                const std::vector<ScriptObject*> near_by = Near(m, *state.entities, Field<Vector>(m, who, u"Location"), Field<float>(m, reach, u"m_EnumRadius"));
                for (size_t i = near_by.size(); i-- > 0;)
                    if (there(near_by[i]) && !Has(always, near_by[i]))
                        Consider(m, state, reach, who, eyes, ahead, *near_by[i]);
            }
            for (int32_t i = always.count; i-- > 0;)
                if (there(At(always, i)))
                    Consider(m, state, reach, who, eyes, ahead, *At(always, i));
            for (int32_t i = used.count; i-- > 0;)
                if (!of_used(i).Get<bool>(u"m_Valid"))
                    forget(i);
            if (!state.touched || !Field<bool>(m, reach, u"m_UseHighlighting"))
                return;
            for (int32_t i = now.count; i-- > 0;)
                if (!Has(before, At(now, i)))
                    StartGlow(m, *state.touched, *At(now, i), &who, Glow::Near);
            for (int32_t i = before.count; i-- > 0;)
                if (!Has(now, At(before, i)))
                    EndGlow(m, *state.touched, At(before, i), false);
        }

        // 82ADAA18, 82A43090: the hints about what can be used
        ScriptObject* HintsOf(ScriptMachine& m, ScriptObject& who)
        {
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, who, u"Controller"), u"Engine.PlayerController");
            ScriptObject* const input = controller ? As(m, Field<ScriptObject*>(m, *controller, u"PlayerInput"), u"SHGame.SHPlayerInput") : nullptr;
            return As(m, LayerOfInput(m, input, m.NameFrom(u"Interactions")), u"OurGameInput.InputLayer_Rules");
        }

        // The game itself, if it is this one's kind
        ScriptObject* GameOf(ScriptMachine& m, const EngineState& state)
        {
            ScriptObject* const info = state.world ? WorldInfo(state) : nullptr;
            return info ? As(m, Field<ScriptObject*>(m, *info, u"Game"), u"SHGame.SHGameInfo") : nullptr;
        }

        // 82B13F60: the key for one way to use something
        ScriptObject& HintFor(ScriptMachine& m, ScriptObject& reach, ScriptObject& way)
        {
            const ScriptArray& rules = Field<ScriptArray>(m, reach, u"m_InputRules");
            const uint8_t which = Field<uint8_t>(m, way, u"m_Execution"), kind = Field<uint8_t>(m, way, u"m_Type");
            ScriptObject* const rule = which < rules.count ? m.Use(At(rules, which)) : nullptr;
            if (!rule)
                throw ScriptError("a way to use something without a key for it");
            Inside(m, *rule, u"Data").Get<ScriptName>(u"ActionTextID") = Field<ScriptName>(m, way, u"m_Hint");
            constexpr const char16_t* kEvents = u"AcceptableEvents";
            if ((kind == 1 && Field<bool>(m, reach, u"m_InCombat")) || kind == 2)
                Clear(m, *rule, kEvents);
            else
                CopyValue(*rule->type->by_name.at({ m.World().Names().Index(kEvents), 0 }), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, *rule, kEvents)), reinterpret_cast<std::byte*>(&Field<ScriptArray>(m, *m.DefaultObject(m.World().Refer(rule->type->id.package, rule->type->id.object)), kEvents)));
            ScriptArray& told = Field<ScriptArray>(m, *rule, u"RuleStateDelegates"); // 82A3C8B0
            const ScriptDelegate tell{ &reach, m.NameFrom(u"OnInputRuleStateChange") };
            const ScriptDelegate* const all = reinterpret_cast<const ScriptDelegate*>(told.data);
            if (std::none_of(all, all + told.count, [&](const ScriptDelegate& one) { return one.object == tell.object && one.function == tell.function; }))
                Add(ElementOf(m, *rule, u"RuleStateDelegates"), told, tell);
            return *rule;
        }

        // 82B13E00
        void ShowHints(ScriptMachine& m, ScriptObject& reach, ScriptObject& who)
        {
            ScriptObject* const hints = HintsOf(m, who);
            if (!hints)
                return;
            RemoveRules(m, *hints);
            const ScriptArray& ways = Inside(m, reach, u"m_Selected").Get<ScriptArray>(u"m_Interactions");
            for (int32_t i = 0; i < ways.count; i++)
                AddRule(m, *hints, HintFor(m, reach, *m.Use(At(ways, i))));
        }

        // 82B13CD8: nothing is chosen any more
        void LetGoOf(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who, bool at_once)
        {
            const Members chosen = Inside(m, reach, u"m_Selected");
            ScriptObject*& what = chosen.Get<ScriptObject*>(u"m_Actor");
            if (!Field<bool>(m, reach, u"m_CollectOnly"))
            {
                EndChoice(m, *m.Use(what));
                if (GlowsWhenChosen(m, *what) && state.touched)
                    EndGlow(m, *state.touched, what, at_once);
                RaiseEvents(m, state, *what, u"SHGame.SeqEvent_InteractionSelection", &who, 1);
                if (Field<uint8_t>(m, reach, u"m_State") != 1) // 82B13EE0
                    if (ScriptObject* const hints = HintsOf(m, who))
                        RemoveRules(m, *hints);
            }
            what = nullptr, chosen.Get<bool>(u"m_ForceUpdate") = false;
            ResizeArray(chosen.ElementOf(u"m_Interactions"), chosen.Get<ScriptArray>(u"m_Interactions"), 0);
            Clear(m, reach, u"m_DbgCurrList");
        }

        // 82B13A10
        void Choose(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who, const Members& best)
        {
            const Members chosen = Inside(m, reach, u"m_Selected");
            ScriptObject* const before = chosen.Get<ScriptObject*>(u"m_Actor");
            ScriptObject* const what = best.Get<ScriptObject*>(u"m_Actor");
            bool changed = true;
            if (before == what)
                changed = chosen.Get<bool>(u"m_ForceUpdate");
            else if (before)
                LetGoOf(m, state, reach, who, false);
            const ScriptArray& all = Field<ScriptArray>(m, reach, u"m_EnumIList");
            ScriptObject** const from = reinterpret_cast<ScriptObject**>(all.data) + best.Get<int32_t>(u"m_Idx");
            const int32_t count = best.Get<int32_t>(u"m_Num");
            ScriptArray& ways = chosen.Get<ScriptArray>(u"m_Interactions");
            if (!changed)
            {
                const auto same = [&](ScriptObject& a, ScriptObject& b) {
                    const auto byte = [&](const char16_t* name) { return Field<uint8_t>(m, a, name) == Field<uint8_t>(m, b, name); };
                    return byte(u"m_ID") && byte(u"m_Type") && byte(u"m_Execution") && Field<ScriptName>(m, a, u"m_Hint") == Field<ScriptName>(m, b, u"m_Hint");
                };
                changed = count != ways.count;
                for (int32_t i = 0; i < count && !changed; i++)
                    changed = !same(*m.Use(from[i]), *m.Use(At(ways, i)));
                changed |= Field<bool>(m, reach, u"m_WasInCombat") && !Field<bool>(m, reach, u"m_InCombat");
            }
            chosen.Get<ScriptObject*>(u"m_Actor") = what;
            ResizeArray(chosen.ElementOf(u"m_Interactions"), ways, count);
            std::copy(from, from + count, reinterpret_cast<ScriptObject**>(ways.data));
            if (Field<bool>(m, reach, u"m_CollectOnly"))
                return;
            if (changed)
                ShowHints(m, reach, who);
            if (before != what)
            {
                BeginChoice(m, *what);
                if (GlowsWhenChosen(m, *what) && state.touched)
                    StartGlow(m, *state.touched, *what, &who, Glow::Chosen);
                RaiseEvents(m, state, *what, u"SHGame.SeqEvent_InteractionSelection", &who, 0);
            }
            chosen.Get<Vector>(u"m_TargetPoint") = best.Get<Vector>(u"m_TargetPoint");
            chosen.Get<bool>(u"m_ForceUpdate") = false;
        }

        // 82B14228: whether things glow as long as they are near is one of the player's settings; not in scenes that play by themselves
        void SwitchGlow(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who)
        {
            constexpr int32_t kHighlighting = 59;
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
            ScriptObject* const controller = As(m, Field<ScriptObject*>(m, who, u"Controller"), u"SHGame.SHPlayerController");
            const bool wanted = game && PlayerSetting(m, state, kHighlighting) > 0; // 82B67E30
            bool& on = Field<bool>(m, reach, u"m_UseHighlighting");
            const bool before = on;
            on = wanted && !(controller && Field<bool>(m, *controller, u"bCinematicMode")); // function 1244, 82BF7BB8: what the player is doing; 5 stands for this
            if (on == before || !state.touched)
                return;
            const ScriptArray& near_by = Field<ScriptArray>(m, reach, u"m_CurrInRange");
            for (int32_t i = near_by.count; i-- > 0;)
                if (on)
                    StartGlow(m, *state.touched, *At(near_by, i), &who, Glow::Near);
                else
                    EndGlow(m, *state.touched, At(near_by, i), true);
        }
    }

    namespace
    {
        uint8_t Difficulty(ScriptMachine& m, EngineState& state, ScriptObject& game, const char16_t* name, int32_t setting, uint8_t otherwise)
        {
            constexpr uint8_t kFromSettings = 3; // of SHGame.SHGameInfo.E_AdventureDifficulty and E_GameDifficulty
            const uint8_t own = Field<uint8_t>(m, game, name);
            if (own != kFromSettings)
                return own;
            const uint8_t chosen = uint8_t(PlayerSetting(m, state, setting));
            return chosen < kFromSettings ? chosen : otherwise;
        }
    }

    uint8_t AdventureDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& game) { return Difficulty(m, state, game, u"SHAdventureDifficulty", 42, 0); }
    uint8_t GameDifficulty(ScriptMachine& m, EngineState& state, ScriptObject& game) { return Difficulty(m, state, game, u"SHGameDifficulty", 12, 1); }

    Viewpoint ViewpointOf(ScriptMachine& m, ScriptObject& controller)
    {
        const ScriptFunction* const f = m.FindFunction(controller, m.NameFrom(u"GetPlayerViewPoint"));
        if (!f || f->parameters.size() < 2)
            throw ScriptError("a player who does not know where they look");
        const uint32_t place = f->parameters[0]->offset, turn = f->parameters[1]->offset;
        Viewpoint now;
        m.Event(controller, *f, {}, [&](const std::byte* values) { now = { *reinterpret_cast<const Vector*>(values + place), *reinterpret_cast<const Rotator*>(values + turn) }; });
        return now;
    }

    Vector EyesOf(ScriptMachine& m, ScriptObject& body)
    {
        constexpr uint32_t kHangs = 22;
        Vector at = Field<Vector>(m, body, u"Location");
        if (!Is(m, body, u"SHGame.SHPawnMinerBase") || !HasState(m, body, kHangs))
            at.z += Field<float>(m, body, u"EyeHeight");
        return at;
    }

    bool HasState(ScriptMachine& m, ScriptObject& body, uint32_t which)
    {
        const std::array<uint32_t, 2> bits = Field<std::array<uint32_t, 2>>(m, body, u"m_PawnState");
        return ((uint64_t(bits[0]) << 32 | bits[1]) >> which & 1) != 0;
    }

    namespace
    {
        // 82B14150: whether it hears of changed settings. Only the player's does.
        void Listen(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& who, bool on)
        {
            ScriptObject* const game = As(m, Field<ScriptObject*>(m, who, u"Controller"), u"Engine.PlayerController") ? GameOf(m, state) : nullptr;
            if (!game)
                return;
            const ObjectVariable& element = ElementOf(m, *game, u"ConfigChangedDelegates");
            ScriptArray& all = Field<ScriptArray>(m, *game, u"ConfigChangedDelegates");
            const ScriptDelegate own{ &reach, m.NameFrom(u"HandleConfigChanges") };
            int32_t place = 0; // 82A4B270
            for (; place < all.count; place++)
                if (const ScriptDelegate& there = reinterpret_cast<const ScriptDelegate*>(all.data)[place]; there.object == own.object && there.function == own.function)
                    break;
            if (on && place == all.count)
                Add(element, all, own);
            else if (!on && place < all.count)
                RemoveFromArray(element, all, place, 1);
        }
    }

    void BeginReach(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject* person)
    {
        if (!person)
            throw ScriptError("the reach of nobody");
        Field<ScriptObject*>(m, reach, u"m_Pawn") = m.Use(person);
        Field<uint8_t>(m, reach, u"m_State") = 0;
        Field<int32_t>(m, reach, u"m_FramesToEnable") = -1;
        const Members chosen = Inside(m, reach, u"m_Selected");
        chosen.Get<ScriptObject*>(u"m_Actor") = nullptr, chosen.Get<bool>(u"m_ForceUpdate") = false;
        const bool player = As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"Engine.PlayerController") != nullptr;
        Field<bool>(m, reach, u"m_CollectOnly") = !player;
        Field<bool>(m, reach, u"m_UseHighlighting") = Field<bool>(m, reach, u"m_UseAltSignalization") = false;
        if (ScriptObject* const game = player ? GameOf(m, state) : nullptr)
            Field<bool>(m, reach, u"m_UseAltSignalization") = !HintsWanted(m, state, *game, false);
        Listen(m, state, reach, *person, true);
    }

    void EndReach(ScriptMachine& m, EngineState& state, ScriptObject& reach)
    {
        ScriptObject*& person = Field<ScriptObject*>(m, reach, u"m_Pawn");
        if (!person)
            return;
        Listen(m, state, reach, *m.Use(person), false);
        if (ScriptObject* const hints = HintsOf(m, *person)) // 82B13EE0
            RemoveRules(m, *hints);
        person = nullptr;
        const Members chosen = Inside(m, reach, u"m_Selected");
        chosen.Get<ScriptObject*>(u"m_Actor") = nullptr, chosen.Get<bool>(u"m_ForceUpdate") = false;
        ResizeArray(chosen.ElementOf(u"m_Interactions"), chosen.Get<ScriptArray>(u"m_Interactions"), 0);
        for (const char16_t* list : { u"m_WhiteList", u"m_EnumAList", u"m_EnumIList", u"m_PrevInRange", u"m_CurrInRange", u"m_AutoExecution" })
            Clear(m, reach, list);
    }

    void UseChosen(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& rule)
    {
        constexpr uint8_t kFinished = 1, kSucceeded = 3; // of InputRule.ERuleState and ERuleResult
        if (Field<uint8_t>(m, rule, u"State") != kFinished || Field<uint8_t>(m, rule, u"Result") != kSucceeded)
            return;
        const ScriptArray& ways = Inside(m, reach, u"m_Selected").Get<ScriptArray>(u"m_Interactions");
        ScriptObject* const way = ways.count > 0 ? m.Use(At(ways, 0)) : nullptr; // the first, whichever key it was
        if (!way)
            return;
        ScriptObject& request = MakeThought(m, state, u"SHGame.SHAIServiceRequestInputInteract"); // 82B12810
        Field<ScriptObject*>(m, request, u"m_InteractionAgent") = &AgentFor(m, state, m.Use(Field<ScriptObject*>(m, *way, u"m_Target")), Field<uint8_t>(m, *way, u"m_ID"), nullptr);
        ScriptObject* const who = m.Use(Field<ScriptObject*>(m, reach, u"m_Pawn"));
        GiveOrder(m, who ? *who : throw ScriptError("the reach of nobody"), request);
    }

    void HintSettingsChanged(ScriptMachine& m, EngineState& state, ScriptObject& reach, ScriptObject& game)
    {
        const bool shown = HintsWanted(m, state, game, false);
        bool& other_way = Field<bool>(m, reach, u"m_UseAltSignalization");
        if (other_way != shown)
            return;
        ScriptObject* const user = m.Use(Field<ScriptObject*>(m, reach, u"m_Pawn"));
        if (!user)
            throw ScriptError("hints for nobody");
        ScriptObject& who = *user;
        if (ScriptObject* const hints = HintsOf(m, who)) // 82B13EE0
            RemoveRules(m, *hints);
        other_way = !shown;
        if (Inside(m, reach, u"m_Selected").Get<ScriptObject*>(u"m_Actor"))
            ShowHints(m, reach, who);
    }

    void SetReachState(ScriptMachine& m, EngineState& state, ScriptObject& reach, uint8_t to)
    {
        enum : uint8_t { kLooks, kWaits, kRests };
        uint8_t& now = Field<uint8_t>(m, reach, u"m_State");
        if (to == now)
            return;
        int32_t& wait = Field<int32_t>(m, reach, u"m_FramesToEnable");
        wait = -1;
        const Members chosen = Inside(m, reach, u"m_Selected");
        if (chosen.Get<ScriptObject*>(u"m_Actor"))
        {
            ScriptObject* const person = m.Use(Field<ScriptObject*>(m, reach, u"m_Pawn"));
            if (!person)
                throw ScriptError("something is chosen for nobody");
            ScriptObject& who = *person;
            if (to == kLooks)
            {
                if (const int32_t delay = Field<int32_t>(m, reach, u"m_EnableDelay"); now == kWaits && delay > 0)
                    to = now, wait = delay;
                chosen.Get<bool>(u"m_ForceUpdate") = true;
            }
            else if (to == kWaits) // 82B13EE0
            {
                if (ScriptObject* const hints = HintsOf(m, who))
                    RemoveRules(m, *hints);
            }
            else if (to == kRests)
                LetGoOf(m, state, reach, who, false);
        }
        now = to;
    }

    void UpdateReach(ScriptMachine& m, EngineState& state, ScriptObject& reach)
    {
        constexpr uint32_t kFights = 28;
        ScriptObject* const who = m.Use(Field<ScriptObject*>(m, reach, u"m_Pawn"));
        if (!who)
            return;
        Field<bool>(m, reach, u"m_WasInCombat") = Field<bool>(m, reach, u"m_InCombat");
        Field<bool>(m, reach, u"m_InCombat") = HasState(m, *who, kFights);
        ScriptObject* const& chosen = Inside(m, reach, u"m_Selected").Get<ScriptObject*>(u"m_Actor");
        if (chosen && Field<bool>(m, *m.Use(chosen), u"bPendingDelete"))
            LetGoOf(m, state, reach, *who, true);
        if (int32_t& wait = Field<int32_t>(m, reach, u"m_FramesToEnable"); wait > 0 && --wait == 0)
            Field<uint8_t>(m, reach, u"m_State") = 0;
        if (!Field<bool>(m, reach, u"m_CollectOnly"))
            SwitchGlow(m, state, reach, *who);
        if (Field<uint8_t>(m, reach, u"m_State") != 0)
            return;
        for (const char16_t* list : { u"m_EnumIList", u"m_EnumAList", u"m_DbgCurrList" })
            Clear(m, reach, list);
        ScriptArray& always = Field<ScriptArray>(m, reach, u"m_WhiteList"); // 824ACC50
        for (int32_t i = always.count; i-- > 0;)
            if (!At(always, i))
                RemoveFromArray(ElementOf(m, reach, u"m_WhiteList"), always, i, 1);
        Vector eyes, ahead;
        ViewOf(m, *who, eyes, ahead);
        Collect(m, state, reach, *who, eyes, ahead);
        const ScriptArray& all = Field<ScriptArray>(m, reach, u"m_EnumAList");
        if (all.count == 0)
        {
            if (chosen)
                LetGoOf(m, state, reach, *who, false);
            return;
        }
        int32_t best = 0; // 82B13938
        const auto value = [&](int32_t i) { return InList(m, reach, u"m_EnumAList", all, i).Get<float>(u"m_Value"); };
        for (int32_t i = 1; i < all.count; i++)
            if (value(best) > value(i))
                best = i;
        Choose(m, state, reach, *who, InList(m, reach, u"m_EnumAList", all, best));
    }
}
