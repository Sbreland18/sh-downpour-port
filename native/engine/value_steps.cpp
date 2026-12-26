#include "aims.h"
#include "level_steps.h"
#include "scalar_math.h"
#include "sequences.h"
#include "text.h"

#include <cmath>
#include <numeric>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr float kNearlyNothing = 0x1.a36e2ep-14f;

        // An impulse even at an output that is closed: many simple steps do not look.
        void FireAnyway(ScriptMachine& m, ScriptObject& op, int32_t output) { Output(m, op, output).Get<bool>(u"bHasImpulse") = true; }

        // 82FE4C88 and fctiwz: the nearest whole number
        int32_t Nearest(float value) { return WholeNumber(float(Floor(double(value + 0.5f)))); }

        // 826CBF98, 826CCFC8, 826CC760, 826CC418 and those for whole numbers: both kinds of result
        void Answer(ScriptMachine& m, ScriptObject& op, float result)
        {
            Field<float>(m, op, u"FloatResult") = result;
            Field<int32_t>(m, op, u"IntResult") = Nearest(result);
            FireAnyway(m, op, 0);
        }

        float Length(const Vector& v) { return std::sqrt(MulAdd(v.x, v.x, MulAdd(v.y, v.y, v.z * v.z))); }
        std::array<float*, 3> Parts(Vector& v) { return { &v.x, &v.y, &v.z }; }

        std::vector<ScriptObject**> ObjectsAt(ScriptMachine& m, EngineState& state, ScriptObject& op, const std::u16string& link) { return Objects(m, state, op, &link); }

        // An actor, or the pawn that a controller has
        ScriptObject* Body(ScriptMachine& m, ScriptObject* o)
        {
            o = As(m, o, u"Engine.Actor");
            ScriptObject* pawn = As(m, o, u"Engine.Controller") ? Field<ScriptObject*>(m, *o, u"Pawn") : nullptr;
            return pawn ? pawn : o;
        }

        // 826E7650: one of the outputs that are open, by chance
        void SwitchByChance(ScriptMachine& m, ScriptObject& op)
        {
            constexpr const char16_t* kClosed = u"AutoDisabledIndices";
            ScriptArray& closed = Field<ScriptArray>(m, op, kClosed);
            const auto open_again = [&](std::vector<int32_t>* open) {
                for (int32_t i = 0; i < closed.count; i++)
                {
                    const int32_t output = reinterpret_cast<const int32_t*>(closed.data)[i];
                    Output(m, op, output).Get<bool>(u"bDisabled") = false;
                    if (open)
                        open->push_back(output);
                }
                ResizeArray(ElementOf(m, op, kClosed), closed, 0);
            };
            if (Links(m, op, u"InputLinks").count > 1 && HasImpulse(m, op, 1))
                open_again(nullptr);
            if (!HasImpulse(m, op, 0))
                return;
            std::vector<int32_t> open;
            for (int32_t i = 0; i < Outputs(m, op); i++)
                if (!Output(m, op, i).Get<bool>(u"bDisabled"))
                    open.push_back(i);
            const bool closes = Field<bool>(m, op, u"bAutoDisableLinks");
            if (Field<bool>(m, op, u"bLooping") && closes && open.empty())
                open_again(&open);
            if (open.empty())
                return;
            const int32_t output = open[size_t(m.random.Next()) % open.size()];
            FireAnyway(m, op, output);
            if (closes)
            {
                InsertInArray(ElementOf(m, op, kClosed), closed, closed.count, 1);
                reinterpret_cast<int32_t*>(closed.data)[closed.count - 1] = output;
                Output(m, op, output).Get<bool>(u"bDisabled") = true;
            }
            const ScriptArray& indices = Field<ScriptArray>(m, op, u"Indices");
            std::fill_n(reinterpret_cast<int32_t*>(indices.data), indices.count, output + 1);
        }

        // 82A58B98: an output for each number from the least to the most; the first and the last also for those beyond
        void SwitchByNumber(ScriptMachine& m, ScriptObject& op)
        {
            const int32_t least = Field<int32_t>(m, op, u"Min"), most = Field<int32_t>(m, op, u"Max");
            for (const int32_t* v : Named(Ints, m, op, u"Value"))
                FireAnyway(m, op, *v < least ? 0 : *v > most ? Outputs(m, op) - 1 : *v - least + 1);
        }

        // 826CBC10: the outputs of all ranges that a number is in
        void SwitchByRange(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& ranges = Field<ScriptArray>(m, op, u"Ranges");
            for (const int32_t* v : Named(Ints, m, op, u"Index"))
                for (int32_t i = 0; i < ranges.count; i++)
                    if (const Members range = InList(m, op, u"Ranges", ranges, i); *v >= range.Get<int32_t>(u"Min") && *v <= range.Get<int32_t>(u"Max"))
                        Fire(Output(m, op, i));
        }

        // 82C0B260: how many of the flags at the links are set
        void CompareFlags(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            int32_t flags = 0, set = 0;
            for (int32_t i = 0; i < links.count; i++)
            {
                const ScriptArray& variables = InList(m, op, u"VariableLinks", links, i).Get<ScriptArray>(u"LinkedVariables");
                if (ScriptObject* v = variables.count > 0 ? As(m, At(variables, 0), u"Engine.SeqVar_Bool") : nullptr)
                    flags++, set += Field<int32_t>(m, *v, u"bValue") != 0;
            }
            if (flags == 0)
                return;
            const uint8_t how = Inside(m, op, u"m_Settings").Get<uint8_t>(u"m_Condition");
            const bool yes = how == 0 ? set == flags : how == 1 ? set == 0 : how == 2 ? set != 0 : how == 3 ? set != flags : true;
            FireIf(m, op, yes ? 0 : 1);
        }

        // 82C22A78
        void CompareVectors(ScriptMachine& m, ScriptObject& op)
        {
            const Vector a = Field<Vector>(m, op, u"ValueA"), b = Field<Vector>(m, op, u"ValueB");
            if (std::fabs(a.x - b.x) < kNearlyNothing && std::fabs(a.y - b.y) < kNearlyNothing && std::fabs(a.z - b.z) < kNearlyNothing)
                return FireAnyway(m, op, 0);
            FireAnyway(m, op, 1);
            const float length_a = Length(a), length_b = Length(b);
            if (length_a < length_b)
                FireAnyway(m, op, 2);
            else if (length_a > length_b)
                FireAnyway(m, op, 3);
        }

        // 826DFBA8: whether each of the first is each of the second; a controller stands for its pawn
        void CompareObjects(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const std::vector<ScriptObject**> first = ObjectsAt(m, state, op, u"A"), second = ObjectsAt(m, state, op, u"B");
            bool same = true;
            for (size_t i = 0; same && i < first.size(); i++)
            {
                ScriptObject* a = *first[i];
                for (size_t k = 0; same && k < second.size(); k++)
                {
                    ScriptObject* const b = *second[k];
                    if (same = a == b; same)
                        continue;
                    if (As(m, a, u"Engine.Controller"))
                        same = (a = Field<ScriptObject*>(m, *a, u"Pawn")) == b;
                    else if (As(m, b, u"Engine.Controller"))
                        same = Field<ScriptObject*>(m, *b, u"Pawn") == a;
                }
            }
            Fire(Output(m, op, same ? 0 : 1));
        }

        // 826E1EC8
        void SetPlace(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            ScriptObject* target = As(m, Field<ScriptObject*>(m, op, u"Target"), u"Engine.Actor");
            if (!target)
                return;
            const std::u16string place = u"Location", turn = u"Rotation";
            const std::vector<Vector*> to = Vectors(m, op, &place);
            if (!to.empty())
                Field<Vector>(m, op, u"LocationValue") = *to[0];
            if (!to.empty() || Field<bool>(m, op, u"bSetLocation"))
                PlaceActor(m, state, *target, Field<Vector>(m, op, u"LocationValue"));
            const bool turns = Field<bool>(m, op, u"bSetRotation");
            const std::vector<Vector*> towards = Vectors(m, op, &turn);
            if (!towards.empty())
                Field<Rotator>(m, op, u"RotationValue") = ToRotator(*towards[0]);
            if (!towards.empty() || turns)
                MoveActor(m, state, *target, {}, Field<Rotator>(m, op, u"RotationValue"), false);
        }

        // 826E2A08
        void SumVelocities(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            float& speed = Field<float>(m, op, u"VelocityMag") = 0.0f;
            Vector& sum = Field<Vector>(m, op, u"VelocityVect") = {};
            for (ScriptObject** o : ObjectsAt(m, state, op, u"Target"))
                if (ScriptObject* body = Body(m, *o))
                {
                    const Vector v = Field<Vector>(m, *body, u"Velocity");
                    speed = std::sqrt(MulAdd(v.z, v.z, MulAdd(v.x, v.x, v.y * v.y))) + speed;
                    sum = sum + v;
                }
        }

        // 82C21F98
        void VelocityOf(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            if (targets.count == 0)
                throw ScriptError("the velocity of nothing");
            ScriptObject* body = Body(m, At(targets, 0));
            if (!body)
                return FireAnyway(m, op, 1);
            Vector v = Field<Vector>(m, *body, u"Velocity");
            if (Field<bool>(m, op, u"bGetDeltaVelocity"))
            {
                const float seconds = Field<float>(m, *WorldInfo(state), u"DeltaSeconds");
                v = { v.x * seconds, v.y * seconds, v.z * seconds };
            }
            Field<Vector>(m, op, u"Velocity") = v;
            FireAnyway(m, op, 0);
        }

        // 826E2760: from the middle of some to the middle of others
        void Measure(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const std::vector<ScriptObject**> first = ObjectsAt(m, state, op, u"A"), second = ObjectsAt(m, state, op, u"B");
            if (first.empty() || second.empty())
                return;
            const auto middle = [&](const std::vector<ScriptObject**>& of) {
                Vector sum;
                int32_t count = 0;
                for (ScriptObject** o : of)
                    if (ScriptObject* body = Body(m, *o))
                        sum = Field<Vector>(m, *body, u"Location") + sum, count++;
                const float part = 1.0f / float(count);
                return count > 0 ? Vector{ part * sum.x, sum.y * part, sum.z * part } : sum;
            };
            const Vector a = middle(first), b = middle(second), d{ a.x - b.x, a.y - b.y, a.z - b.z };
            Field<float>(m, op, u"Distance") = std::sqrt(MulAdd(d.x, d.x, MulAdd(d.z, d.z, d.y * d.y)));
        }

        // 82A65570: a value that goes from what it is now to another
        void StartChange(ScriptMachine& m, ScriptObject& op)
        {
            float& interval = Field<float>(m, op, u"TimeInterval");
            if (!(interval > 0.0f))
                interval = kNearlyNothing;
            bool& active = Field<bool>(m, op, u"Active");
            if (HasImpulse(m, op, 0))
            {
                active = true;
                Field<float>(m, op, u"Timer") = 0.0f;
                Field<Vector>(m, op, u"VectorStart") = Field<Vector>(m, op, u"VectorData");
                Field<int32_t>(m, op, u"IntStart") = Field<int32_t>(m, op, u"IntData");
                Field<float>(m, op, u"FloatStart") = Field<float>(m, op, u"FloatData");
                FireIf(m, op, 0);
            }
            if (HasImpulse(m, op, 1))
            {
                active = false;
                FireIf(m, op, 1);
            }
        }
        // 82A65668
        bool GoOnChanging(ScriptMachine& m, EngineState& state, ScriptObject& op, float seconds)
        {
            bool& active = Field<bool>(m, op, u"Active");
            if (!active)
                return true;
            float& timer = Field<float>(m, op, u"Timer");
            const float interval = Field<float>(m, op, u"TimeInterval");
            timer = timer + seconds;
            float part = timer / interval;
            part = part < 0.0f ? 0.0f : part < 1.0f ? part : 1.0f;
            const float rest = 1.0f - part;
            Vector from = Field<Vector>(m, op, u"VectorStart"), to = Field<Vector>(m, op, u"VectorValue"), now;
            for (size_t i = 0; i < 3; i++)
                *Parts(now)[i] = *Parts(from)[i] * rest + part * *Parts(to)[i];
            Field<Vector>(m, op, u"VectorData") = now;
            Field<float>(m, op, u"FloatData") = MulAdd(Field<float>(m, op, u"FloatStart"), rest, Field<float>(m, op, u"FloatValue") * part);
            Field<int32_t>(m, op, u"IntData") = WholeNumber(MulAdd(float(Field<int32_t>(m, op, u"IntStart")), rest, float(Field<int32_t>(m, op, u"IntValue")) * part));
            ExchangeAll(m, state, op, true);
            if (HasImpulse(m, op, 1))
                FireIf(m, op, 1);
            else if (timer > interval)
                FireIf(m, op, 2);
            else
                return false;
            active = false;
            return true;
        }

        // 826DCB98, 826DCC50: puts objects into the lists of a graph, takes them out, or empties the lists
        void ChangeList(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const std::u16string list_name = u"ObjectListVar";
            int32_t what = 0;
            while (what < 3 && !HasImpulse(m, op, what))
                what++;
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            for (int32_t i = 0; what < 3 && i < links.count; i++)
            {
                const Members link = InList(m, op, u"VariableLinks", links, i);
                if (Folded(link.Get<std::u16string>(u"LinkDesc")) != Folded(list_name))
                    continue;
                const ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                for (int32_t k = 0; k < variables.count; k++)
                {
                    ScriptObject* list = As(m, At(variables, k), u"Engine.SeqVar_ObjectList");
                    if (!list)
                        continue;
                    ScriptArray& all = Field<ScriptArray>(m, *list, u"ObjList");
                    const ObjectVariable& element = ElementOf(m, *list, u"ObjList");
                    if (what == 2)
                    {
                        ResizeArray(element, all, 0);
                        continue;
                    }
                    std::vector<ScriptObject*> given;
                    for (ScriptObject** o : ObjectsAt(m, state, op, u"ObjectRef"))
                        given.push_back(*o);
                    for (ScriptObject* o : given)
                        if (what == 0)
                            AppendNew(m, *list, u"ObjList", o);
                        else
                            for (int32_t n = all.count; n-- > 0;)
                                if (At(all, n) == o)
                                    RemoveFromArray(element, all, n, 1);
                }
            }
            Field<int32_t>(m, op, u"ListEntriesCount") = int32_t(Objects(m, state, op, &list_name).size());
        }

        // 826DCE88: one of a list, by chance, the first, the last, or by its number
        void ReadList(ScriptMachine& m, ScriptObject& op)
        {
            const ScriptArray& links = Links(m, op, u"VariableLinks");
            const ScriptArray variables = links.count > 0 ? InList(m, op, u"VariableLinks", links, 0).Get<ScriptArray>(u"LinkedVariables") : ScriptArray{};
            ScriptObject* list = variables.count > 0 ? As(m, At(variables, 0), u"Engine.SeqVar_ObjectList") : nullptr;
            if (!list)
                throw ScriptError("a step that reads a list without one");
            const ScriptArray& all = Field<ScriptArray>(m, *list, u"ObjList");
            ScriptObject*& found = Field<ScriptObject*>(m, op, u"OutputObject");
            if (all.count == 0)
                found = nullptr;
            else if (HasImpulse(m, op, 0))
                found = At(all, WholeNumber(float(Floor(double(float(m.random.Next()) * 0x1.0002p-15f * float(all.count - 1) + 0.5f)))));
            else if (HasImpulse(m, op, 1))
                found = At(all, 0);
            else if (HasImpulse(m, op, 2))
                found = At(all, all.count - 1);
            else if (HasImpulse(m, op, 3))
            {
                const int32_t i = Field<int32_t>(m, op, u"ObjectIndex");
                found = i >= 0 && i < all.count ? At(all, i) : nullptr;
            }
        }

        // 826DCFC8: as the original does it, what it says about the last object counts
        void LookInList(ScriptMachine& m, EngineState& state, ScriptObject& op)
        {
            const std::vector<ScriptObject**> list = ObjectsAt(m, state, op, u"ObjectListVar"), objects = ObjectsAt(m, state, op, u"Object(s)ToTest");
            const bool all = Field<bool>(m, op, u"bCheckForAllObjects");
            bool found = false;
            for (ScriptObject** o : objects)
                for (size_t i = 0; i < list.size(); i++)
                    if (found = *list[i] == *o; found != all) // 826DD028, 826DD170
                        break;
            Field<bool>(m, op, u"bObjectFound") = found;
        }

        // 826CA928, 826CA9F8: one output after the other
        void StartOneByOne(ScriptMachine& m, ScriptObject& op)
        {
            Field<int32_t>(m, op, u"CurrentIdx") = 0;
            float& delay = Field<float>(m, op, u"SwitchDelay") = 0.0f;
            for (const float* v : Named(Floats, m, op, u"Delay"))
                delay = delay + *v;
            Field<float>(m, op, u"NextLinkTime") = delay;
        }
        bool GoOnOneByOne(ScriptMachine& m, ScriptObject& op, float seconds)
        {
            int32_t& index = Field<int32_t>(m, op, u"CurrentIdx");
            float& next = Field<float>(m, op, u"NextLinkTime");
            if (next > 0.0f)
                next = next - seconds;
            else
            {
                if (index < Outputs(m, op) && !Output(m, op, index).Get<bool>(u"bDisabled"))
                {
                    Fire(Output(m, op, index));
                    index++;
                    for (int32_t* v : Named(Ints, m, op, u"Active Link"))
                        *v = index;
                }
                next = Field<float>(m, op, u"SwitchDelay");
            }
            return index >= Outputs(m, op);
        }
    }

    bool ActivateValueStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function)
    {
        const auto real = [&](const char16_t* name) -> float& { return Field<float>(m, op, name); };
        const auto whole = [&](const char16_t* name) -> int32_t& { return Field<int32_t>(m, op, name); };
        const auto vector = [&](const char16_t* name) -> Vector& { return Field<Vector>(m, op, name); };
        const auto wrapped = [](int32_t a, int32_t b, int32_t sign) { return int32_t(uint32_t(a) + uint32_t(sign) * uint32_t(b)); };
        constexpr const char16_t* kA = u"ValueA";
        constexpr const char16_t* kB = u"ValueB";
        switch (function)
        {
        case 0x826CCAF8: // SetFloat
        {
            const ScriptArray& values = Field<ScriptArray>(m, op, u"Value");
            const float* first = reinterpret_cast<const float*>(values.data);
            real(u"Target") = std::accumulate(first, first + values.count, 0.0f);
            return true;
        }
        case 0x826CCF28: Field<std::u16string>(m, op, u"Target") = Field<std::u16string>(m, op, u"Value"); return true; // SetString
        case 0x826E1E78:                                                                                                 // SetObject
        {
            ScriptObject*& value = Field<ScriptObject*>(m, op, u"Value");
            value = value ? value : Field<ScriptObject*>(m, op, u"DefaultValue");
            const ScriptArray& targets = Field<ScriptArray>(m, op, u"Targets");
            std::fill_n(reinterpret_cast<ScriptObject**>(targets.data), targets.count, value);
            return true;
        }
        case 0x826CBF98: Answer(m, op, real(kA) + real(kB)); return true;
        case 0x826CCFC8: Answer(m, op, real(kA) - real(kB)); return true;
        case 0x826CC760: Answer(m, op, real(kB) * real(kA)); return true;
        case 0x826CC418: // DivideFloat
            real(kB) = real(kB) == 0.0f ? 1.0f : real(kB);
            Answer(m, op, real(kA) / real(kB));
            return true;
        case 0x826CC0B8: Answer(m, op, float(wrapped(whole(kA), whole(kB), 1))); return true;
        case 0x826CD0E8: Answer(m, op, float(wrapped(whole(kA), whole(kB), -1))); return true;
        case 0x826CC880: Answer(m, op, float(whole(kA)) * float(whole(kB))); return true;
        case 0x826CC550: // DivideInt
            whole(kB) = whole(kB) == 0 ? 1 : whole(kB);
            Answer(m, op, float(whole(kA)) / float(whole(kB)));
            return true;
        case 0x826CC1F0: real(u"FloatResult") = float(whole(u"Value")), FireAnyway(m, op, 0); return true; // CastToFloat
        case 0x826CC2D0: // CastToInt
            whole(u"IntResult") = Field<bool>(m, op, u"bTruncate") ? WholeNumber(real(u"Value")) : Nearest(real(u"Value"));
            FireAnyway(m, op, 0);
            return true;
        case 0x82C22140: vector(u"VectorResult") = vector(kA) + vector(kB), FireAnyway(m, op, 0); return true; // AddVector
        case 0x826CA180: // GetVectorComponents
        {
            const Vector v = vector(u"InVector");
            real(u"X") = v.x, real(u"Y") = v.y, real(u"Z") = v.z;
            FireAnyway(m, op, 0);
            return true;
        }
        case 0x826CD220: vector(u"OutVector") = { real(u"X"), real(u"Y"), real(u"Z") }, FireAnyway(m, op, 0); return true; // SetVectorComponents
        case 0x826CE108: // IncrementFloat
        {
            const float a = real(kA) = real(u"IncrementAmount") + real(kA), b = real(kB);
            const bool results[] = { !(a > b), a > b, a == b, a < b, !(a < b) };
            for (int32_t i = 0; i < 5; i++)
                if (results[i])
                    FireAnyway(m, op, i);
            return true;
        }
        case 0x82C0B260: CompareFlags(m, op); return true;
        case 0x82C22A78: CompareVectors(m, op); return true;
        case 0x826DFBA8: CompareObjects(m, state, op); return true;
        case 0x826E7650: SwitchByChance(m, op); return true;
        case 0x82A58B98: SwitchByNumber(m, op); return true;
        case 0x826CBC10: SwitchByRange(m, op); return true;
        case 0x826CA928: StartOneByOne(m, op); return true;
        case 0x82A65570: StartChange(m, op); return true;
        case 0x826DCB98: ChangeList(m, state, op); return true;
        case 0x826DCE88: ReadList(m, op); return true;
        case 0x826DCFC8: LookInList(m, state, op); return true;
        case 0x826E1EC8: SetPlace(m, state, op); return true;
        case 0x826E2A08: SumVelocities(m, state, op); return true;
        case 0x82C21F98: VelocityOf(m, state, op); return true;
        case 0x826E2760: Measure(m, state, op); return true;
        case 0x826CD778: real(u"Time") = 0.0f, real(u"ActivationTime") = Now(m, state); return true; // Timer
        default: return false;
        }
    }

    std::optional<bool> UpdateValueStep(ScriptMachine& m, EngineState& state, ScriptObject& op, uint32_t function, float seconds)
    {
        switch (function)
        {
        case 0x82A65668: return GoOnChanging(m, state, op, seconds);
        case 0x826CA9F8: return GoOnOneByOne(m, op, seconds);
        case 0x826CD7B0: // Timer
        {
            float& time = Field<float>(m, op, u"Time");
            if (HasImpulse(m, op, 1))
            {
                time = Now(m, state) - Field<float>(m, op, u"ActivationTime");
                return true;
            }
            time = time + seconds;
            ExchangeAll(m, state, op, true);
            return false;
        }
        default: return std::nullopt;
        }
    }

    bool DeactivateValueStep(ScriptMachine& m, ScriptObject& op, uint32_t function)
    {
        switch (function)
        {
        case 0x82A65658: Field<bool>(m, op, u"Active") = false; return true; // InterpolateVariable
        case 0x826DCE38:                                                    // lists of objects
            for (int32_t i = 0; i < Outputs(m, op); i++)
                Fire(Output(m, op, i));
            return true;
        case 0x826DD2B8: Fire(Output(m, op, Field<bool>(m, op, u"bObjectFound") ? 0 : 1)); return true; // IsInObjectList
        default: return false;
        }
    }
}
