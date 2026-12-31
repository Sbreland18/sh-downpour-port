#include "faces.h"

#include "byte_reader.h"
#include "scalar_math.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace Native
{
    namespace
    {
        constexpr float kTiny = 0x1p-23f, kLargest = std::numeric_limits<float>::max();
        bool IsTiny(float x) { return x < kTiny && x > -kTiny; }

        class FaceReader : public ByteReader
        {
        public:
            explicit FaceReader(std::span<const uint8_t> bytes, const ScriptObject* owner) : ByteReader(bytes), m_owner(owner)
            {
                if (U32() != 0x46414342) // "FACB"
                    throw FormatError("this is no file of a face");
                if (const uint32_t version = U32(); version != 1731)
                    throw FormatError("a face of version " + std::to_string(version));
                Skip(4);
                Text(), Text(); // for whom, and for which game
                Skip(4 + 2);
                for (uint32_t many = Count(8); many; many--) // the classes in it, with their versions
                {
                    Skip(4);
                    for (uint32_t k = Count(6); k; k--)
                        Text(), Skip(2);
                }
                m_names.resize(Count(4));
                for (std::string& name : m_names)
                    name = Text();
                Skip(4); // how many objects
            }

            std::string Text()
            {
                const auto letters = Take(U32());
                return { letters.begin(), letters.end() };
            }
            const std::string& Name()
            {
                const uint32_t i = U32();
                if (i >= m_names.size())
                    throw FormatError("a face's name that is not in its list");
                return m_names[i];
            }
            float Real() { return std::bit_cast<float>(U32()); }
            Vector Place()
            {
                const float x = Real(), y = Real(), z = Real();
                return { x, y, z };
            }
            Quaternion Turn()
            {
                const float w = Real(), x = Real(), y = Real(), z = Real();
                return { x, y, z, w };
            }
            FacePose Pose()
            {
                const Vector place = Place();
                const Quaternion turn = Turn();
                Skip(12); // its size, which the game does not use
                return { place, turn };
            }

            FaceAnimation Animation()
            {
                FaceAnimation a;
                a.name = Name();
                a.curves.resize(Count(8));
                for (FaceCurve& c : a.curves)
                    c.name = Name(), c.kind = U32();
                if (const uint32_t keys = Count(16)) // all of them one after another, then how many each curve has
                {
                    std::vector<FaceCurve::Key> all(keys);
                    for (FaceCurve::Key& k : all)
                        k.time = Real(), k.value = Real(), k.slope_in = Real(), k.slope_out = Real();
                    if (U32() != a.curves.size())
                        throw FormatError("a face's animation with other counts than curves");
                    auto next = all.begin();
                    for (FaceCurve& c : a.curves)
                    {
                        const uint32_t count = U32();
                        if (count > size_t(all.end() - next))
                            throw FormatError("a face's curve with too many keys");
                        c.keys.assign(next, next + count), next += count;
                    }
                }
                Skip(8); // how long it takes to come and go, for mixing, which the game does not do
                for (uint32_t many = Count(8); many; many--) // how much each bone counts, for the same
                    Name(), Skip(4);
                Text(), Text(); // the sound's place where the game was made
                a.sound = U32();
                Measure(a);
                return a;
            }
            FaceGroup Group()
            {
                FaceGroup g;
                g.owner = m_owner;
                g.name = Name();
                g.animations.resize(Count(36));
                for (FaceAnimation& a : g.animations)
                    a = Animation();
                return g;
            }
            FaceBone Bone()
            {
                FaceBone b;
                b.name = Name();
                b.rest = Pose();
                b.back = Turn();
                Skip(8); // which of the mesh's bones it was, and how much it counts
                b.poses.resize(Count(48));
                for (auto& [node, pose] : b.poses)
                    node = U32(), Name(), pose = Pose();
                return b;
            }
            FaceNode Node()
            {
                FaceNode n;
                n.kind = U32();
                n.name = Name();
                n.least = Real(), n.one_over_least = Real(), n.most = Real(), n.one_over_most = Real();
                n.joins = U32();
                n.links.resize(Count(12));
                for (FaceNode::Link& l : n.links)
                {
                    l.from = U32(), l.function = U32();
                    l.numbers.resize(Count(4));
                    for (float& x : l.numbers)
                        x = Real();
                }
                n.properties.resize(Count(20));
                for (FaceNode::Property& p : n.properties)
                {
                    p.name = Name();
                    Skip(4); // whether it is a number or a text
                    p.number = I32(), p.real = Real();
                    p.texts.resize(Count(4));
                    for (std::string& text : p.texts)
                        text = Text();
                }
                return n;
            }

        private:
            static void Measure(FaceAnimation& a) // 8302A598, 83030840
            {
                constexpr float kSmallest = std::numeric_limits<float>::min();
                a.begins = kLargest, a.ends = kSmallest;
                for (const FaceCurve& c : a.curves)
                {
                    float first = c.keys.empty() ? kLargest : c.keys.front().time, last = c.keys.empty() ? kSmallest : c.keys.back().time;
                    if (first == kLargest && last == kSmallest)
                        first = last = 0;
                    a.begins = first < a.begins ? first : a.begins;
                    a.ends = last > a.ends ? last : a.ends;
                }
                if (a.begins == kLargest && a.ends == kSmallest)
                    a.begins = 0, a.ends = 1;
            }

            const ScriptObject* m_owner;
            std::vector<std::string> m_names;
        };

        // What a link makes of the node's number that it comes from
        float ThroughLink(const FaceNode::Link& link, float x)
        {
            const auto& n = link.numbers;
            const auto times = [&](float y) { return n.size() == 1 ? y * n[0] : y; };
            const auto sign = [&] { return x >= 0.0f ? 1.0f : -1.0f; };
            switch (link.function)
            {
            case 1: return n.size() == 2 ? MulAdd(x, n[0], n[1]) : times(x);
            case 2: return times(x * x * sign());
            case 3: return times(x * x * x);
            case 4: return x == 0.0f ? 0.0f : times(std::sqrt(std::fabs(x)) * sign());
            case 5: return -x;
            case 6: return IsTiny(x) ? 0.0f : 1.0f / x;
            case 7: return x > 1.0f ? 1.0f / x : 1.0f;
            case 8: return n.empty() ? 1.0f : n[0];
            case 9: return n.empty() ? 0.0f : n[0];
            case 10: // a line that begins at a point, to one side of it
                if (n.size() == 4)
                    return (n[3] > 0.0f ? x > n[1] : x < n[1]) ? MulAdd(n[0], x, LessMul(n[0], n[1], n[2])) : n[2];
                return n.size() != 1 ? x : x > 0.0f ? x * n[0] : 0.0f;
            default: return 0.0f;
            }
        }

        // Shows what the register asks of its node now
        void Lead(FaceRegister& r, float time)
        {
            if (r.how == FaceRegister::kNot)
                return;
            if (!r.begun)
                r.since = time, r.begun = true;
            const auto goes_on = [&] {
                r.since = time;
                r.from = r.next >= 3 && r.next <= 5 ? r.value : r.to;
                r.to = r.then, r.speed = r.next_speed;
                r.how = r.next == 0 || r.next == 3 ? FaceRegister::kAdd : r.next == 1 || r.next == 4 ? FaceRegister::kMultiply : r.next == 2 || r.next == 5 ? FaceRegister::kReplace : FaceRegister::kNot; // 8302BF58
                r.next = FaceRegister::kNothingNext, r.then = r.next_speed = 0;
            };
            if (IsTiny(r.speed))
            {
                r.now = r.to;
                if (time - r.since > 0.0f && r.next != FaceRegister::kNothingNext)
                    goes_on();
                return;
            }
            float part = (time - r.since) * r.speed;
            if (r.next != FaceRegister::kNothingNext && !(part < 1.0f))
                goes_on(), part = 0;
            part = part - 1.0f >= 0.0f ? 1.0f : part;
            part = part >= 0.0f ? part : 0.0f;
            const float three = MulSub(r.to, 3.0f, r.from * 3.0f), two = MulSub(r.from, 2.0f, r.to * 2.0f);
            r.now = MulAdd(MulAdd(two, part, three) * part, part, r.from);
        }
    }

    std::string FaceName(const std::u16string& text)
    {
        std::string name;
        for (const char16_t c : text.substr(0, 512))
            name += c == u' ' || c == u'|' ? '_' : c == u'"' ? '\'' : char(c);
        return name;
    }

    float FaceCurve::At(float time)
    {
        if (keys.empty())
            return 0;
        if (!(time > keys[0].time))
            return keys[0].value;
        if (!(time < keys.back().time))
            return keys.back().value;
        if (keys.size() == 1)
            return keys[0].value;
        const size_t end = keys.size() - 1;
        size_t i = last != -1 && !(keys[size_t(last)].time > time) ? size_t(last) : 0;
        while (i < end && (keys[i].time > time || !(time < keys[i + 1].time)))
            i++;
        last = int32_t(i);
        const Key &a = keys[i == end ? i - 1 : i], &b = keys[i == end ? i : i + 1];
        const float whole = b.time - a.time, part = (time - a.time) / whole;
        if (kind == 0)
        {
            const float out = whole * a.slope_out, in = b.slope_in * whole;
            const float twice = MulSub(a.value, 2.0f, b.value * 2.0f), thrice = MulSub(b.value, 3.0f, a.value * 3.0f);
            const float cube = twice + in + out, square = LessMul(out, 2.0f, thrice) - in;
            return MulAdd(MulAdd(MulAdd(cube, part, square), part, out), part, a.value);
        }
        return kind == 1 ? MulAdd(part, b.value - a.value, a.value) : 0.0f;
    }

    FaceActor ReadFace(std::span<const uint8_t> bytes, const ScriptObject* owner)
    {
        FaceReader r(bytes, owner);
        FaceActor face;
        face.name = r.Name();
        face.bones.resize(r.Count(72));
        for (FaceBone& b : face.bones)
            b = r.Bone();
        face.nodes.resize(r.Count(36));
        for (uint32_t i = 0; i < face.nodes.size(); i++)
        {
            face.nodes[i] = r.Node();
            face.by_name.emplace(face.nodes[i].name, i);
        }
        for (uint32_t many = r.Count(8); many; many--) // the same as by_name
        {
            r.Skip(4);
            for (uint32_t k = r.Count(8); k; k--)
                r.Text(), r.Skip(4);
        }
        for (const FaceBone& b : face.bones)
            for (const auto& [node, pose] : b.poses)
                if (node >= face.nodes.size())
                    throw FormatError("a face's bone with a pose for a node that is not there");
        for (const FaceNode& n : face.nodes)
            for (const FaceNode::Link& l : n.links)
                if (l.from >= face.nodes.size() || (l.function == 9 && l.numbers.empty()))
                    throw FormatError("a link between a face's nodes that leads nowhere");
        face.own = r.Group();
        face.groups.resize(r.Count(8));
        for (FaceGroup& g : face.groups)
            g = r.Group();
        return face; // what follows is which sounds of a language move which nodes, for making animations
    }

    FaceSet ReadFaceSet(std::span<const uint8_t> bytes, const ScriptObject* owner)
    {
        FaceReader r(bytes, owner);
        FaceSet set;
        set.name = r.Name(), set.actor = r.Name();
        set.group = r.Group();
        return set;
    }

    int32_t FaceActor::NodeNamed(const std::string& node) const
    {
        const auto it = by_name.find(node);
        return it == by_name.end() ? -1 : int32_t(it->second);
    }

    FaceGroup* FaceActor::GroupNamed(const std::string& group)
    {
        const auto is = [&](const FaceGroup& g) { return g.name == group; };
        if (const auto it = std::find_if(mounted.begin(), mounted.end(), is); it != mounted.end())
            return &*it;
        if (const auto it = std::find_if(groups.begin(), groups.end(), is); it != groups.end())
            return &*it;
        return is(own) ? &own : nullptr;
    }

    void FaceActor::Work(float time, std::vector<FaceRegister>& registers, bool& before)
    {
        for (size_t i = 0; i < nodes.size(); i++)
        {
            FaceNode& n = nodes[i];
            FaceRegister& r = registers.at(i);
            Lead(r, time);
            n.how = uint32_t(r.how), n.asked = r.now;
            if (n.kind == FaceNode::kChange)
            {
                n.value = 0;
                if (!n.links.empty())
                {
                    const float now = ThroughLink(n.links[0], nodes[n.links[0].from].value);
                    if (before)
                        n.value = now - r.changes_by;
                    r.changes_by = now;
                }
            }
            else if (n.kind == FaceNode::kTime)
            {
                n.value = n.how == 0 ? r.now + time : n.how == 1 ? r.now * time : n.how == 2 ? r.now : time;
                n.asked = 0;
            }
            else
            {
                float all = n.links.empty() || n.joins > FaceNode::kLeast ? 0.0f : std::array{ 0.0f, 1.0f, -kLargest, kLargest }[n.joins], less = 0;
                for (const FaceNode::Link& link : n.links)
                {
                    const FaceNode& from = nodes[link.from];
                    if (link.function == 9) // the more there is of that node, the less of this one
                    {
                        const float up = from.one_over_most * from.value, down = -(from.one_over_least * from.value);
                        less = MulAdd(up - down >= 0.0f ? up : down, link.numbers[0], less);
                        less = 1.0f - less >= 0.0f ? less : 1.0f;
                        continue;
                    }
                    const float x = ThroughLink(link, from.value);
                    switch (n.joins)
                    {
                    case FaceNode::kSum: all = x + all; break;
                    case FaceNode::kProduct: all = x * all; break;
                    case FaceNode::kMost: all = x - all >= 0.0f ? x : all; break;
                    case FaceNode::kLeast: all = x - all >= 0.0f ? all : x; break;
                    default: break;
                    }
                }
                all = all + n.led;
                all = n.how == 0 ? n.asked + all : n.how == 1 ? n.asked * all : n.how == 2 ? n.asked : all;
                all = (1.0f - less) * all;
                all = all - n.most >= 0.0f ? n.most : all;
                n.value = all - n.least >= 0.0f ? all : n.least;
                n.led = n.asked = 0;
            }
            r.value = n.value;
        }
        before = true;
    }

    void WornFace::Wear(std::shared_ptr<FaceActor> face)
    {
        actor = std::move(face);
        registers.assign(actor ? actor->nodes.size() : 0, {});
    }

    void WornFace::Stop()
    {
        animation = group = {};
        plays = nullptr;
        sounds = at_once = false;
        since = kNever, at = waits = float(kNever);
        state = kRests;
    }

    bool WornFace::Play(const std::string& name, const std::string& of, bool now)
    {
        Stop();
        if (FaceGroup* const g = actor->GroupNamed(of))
            for (FaceAnimation& a : g->animations)
                if (a.name == name)
                {
                    plays = &a;
                    animation = name, group = of;
                    at_once = now, state = kPlays;
                    return true;
                }
        return false;
    }

    void WornFace::Show(const std::string& name, const std::string& of, float after)
    {
        Play(name, of, false);
        for (FaceRegister& r : registers) // 8302C300
        {
            r.from = r.now;
            r.to = r.then = r.speed = r.next_speed = r.since = 0;
            r.begun = false;
            r.how = FaceRegister::kNot, r.next = FaceRegister::kNothingNext;
        }
        const float time = plays ? plays->begins + after : after;
        if (plays)
            for (FaceCurve& c : plays->curves)
                if (const int32_t i = actor->NodeNamed(c.name); i >= 0)
                    actor->nodes[size_t(i)].led = c.At(time);
        actor->Work(time, registers, changed);
        Stop();
    }

    int32_t WornFace::Tick(double time, float heard)
    {
        if (state == kRests || !plays)
            return state;
        if (state == kPlays)
        {
            if (const double gone = since - kNever; gone < double(kTiny) && gone > -double(kTiny))
                waits = plays->begins < 0.0f && !at_once ? std::fabs(plays->begins) : 0.0f, since = time;
            if (heard < 0.0f)
                at = float(time - since) - waits;
            else
                at = heard, since = time - double(heard) - double(waits);
            for (FaceCurve& c : plays->curves)
                if (const int32_t i = actor->NodeNamed(c.name); i >= 0)
                    actor->nodes[size_t(i)].led = c.At(at);
        }
        actor->Work(float(time), registers, changed);
        if (state == kPlays && !(at < plays->ends))
            Stop();
        if (state == kPlays && !sounds && !(at < 0.0f))
        {
            sounds = true;
            return kSoundBegins;
        }
        return state;
    }

    bool WornFace::Ask(const std::string& node, float to, float seconds, float then, float next_seconds, int32_t how, int32_t next)
    {
        const int32_t i = actor->NodeNamed(node);
        if (i < 0)
            return false;
        const auto speed = [](float s) { return s == 0.0f ? 0.0f : 1.0f / s; };
        FaceRegister& r = registers[size_t(i)];
        r.from = r.now;
        r.to = to, r.then = then;
        r.speed = speed(seconds), r.next_speed = speed(next_seconds);
        r.since = 0, r.begun = false;
        r.how = how, r.next = next;
        return true;
    }

    float WornFace::Answer(const std::string& node) const
    {
        const int32_t i = actor->NodeNamed(node);
        return i < 0 ? 0.0f : registers[size_t(i)].value;
    }

    FacePose PoseOfFaceBone(const FaceActor& face, const FaceBone& bone, bool alone)
    {
        Vector place = bone.rest.place;
        Quaternion q = bone.rest.turn, rest = q;
        for (const auto& [node, pose] : bone.poses)
        {
            const float v = face.nodes[node].value;
            if (IsTiny(v))
                continue;
            const Quaternion& p = pose.turn;
            place = { pose.place.x * v + place.x, pose.place.y * v + place.y, pose.place.z * v + place.z };

            // The shorter way to it. Once turned around, the start stays so for the other nodes.
            const auto length = [](float w, float x, float y, float z) { return MulAdd(x, x, MulAdd(y, y, MulAdd(w, w, z * z))); };
            if (length(rest.w - p.w, rest.x - p.x, rest.y - p.y, rest.z - p.z) > length(p.w + rest.w, rest.x + p.x, rest.y + p.y, rest.z + p.z))
                rest = { -rest.x, -rest.y, -rest.z, -rest.w };
            const float along = alone ? MulAdd(p.w, rest.w, MulAdd(rest.z, p.z, MulAdd(rest.x, p.x, rest.y * p.y)))
                                      : MulAdd(rest.z, p.z, MulAdd(rest.y, p.y, MulAdd(p.w, rest.w, rest.x * p.x)));
            Quaternion r;
            if (along > 0x1.19999ap-1f)
            {
                const float left = 1.0f - v;
                r = { MulAdd(rest.x, left, p.x * v), MulAdd(rest.y, left, p.y * v), MulAdd(rest.z, left, p.z * v), MulAdd(p.w, v, rest.w * left) };
            }
            else
            {
                const float angle = float(Acos(double(along))), by = 1.0f / float(Sin(double(angle)));
                const float left = float(Sin(double((1.0f - v) * angle))) * by, part = float(Sin(double(angle * v))) * by;
                r = { MulAdd(rest.x, left, p.x * part), MulAdd(rest.y, left, p.y * part), MulAdd(rest.z, left, p.z * part), MulAdd(p.w, part, rest.w * left) };
            }

            // Without the turn at rest: only what this node adds
            const Quaternion& b = bone.back;
            const float dx = LessMul(r.y, b.z, MulAdd(r.x, b.w, MulAdd(b.x, r.w, r.z * b.y)));
            const float dy = MulAdd(r.x, b.z, MulAdd(b.y, r.w, MulSub(r.y, b.w, r.z * b.x)));
            const float dz = MulAdd(b.z, r.w, LessMul(r.x, b.y, MulAdd(r.y, b.x, r.z * b.w)));
            const float dw = LessMul(r.z, b.z, LessMul(r.y, b.y, MulSub(b.w, r.w, r.x * b.x)));

            const Quaternion a = q;
            q.y = alone ? MulAdd(dw, a.y, MulAdd(dx, a.z, MulSub(dy, a.w, dz * a.x))) : MulAdd(dx, a.z, MulAdd(dw, a.y, MulSub(dy, a.w, dz * a.x)));
            q.x = alone ? LessMul(dy, a.z, MulAdd(dw, a.x, MulAdd(dx, a.w, dz * a.y))) : LessMul(dy, a.z, MulAdd(dz, a.y, MulAdd(dx, a.w, dw * a.x)));
            q.w = LessMul(dz, a.z, LessMul(dy, a.y, MulSub(dw, a.w, dx * a.x)));
            q.z = alone ? MulAdd(dw, a.z, LessMul(dx, a.y, MulAdd(dy, a.x, dz * a.w))) : MulAdd(dw, a.z, LessMul(dx, a.y, MulAdd(dz, a.w, dy * a.x)));
        }
        const float squares = MulAdd(q.w, q.w, MulAdd(q.z, q.z, MulAdd(q.x, q.x, q.y * q.y)));
        if (!IsTiny(squares - 1.0f))
        {
            const float length = std::sqrt(squares);
            if (length < kTiny)
                q = { 0, 0, 0, 1 };
            else
            {
                const float by = 1.0f / length;
                q = { by * q.x, by * q.y, by * q.z, by * q.w };
            }
        }
        return { place, q };
    }
}
