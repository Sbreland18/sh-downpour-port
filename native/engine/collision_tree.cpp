#include "collision_tree.h"

#include "scalar_math.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Native
{
    namespace
    {
        constexpr size_t kFull = 10;         // things in a cube before it is cut
        constexpr float kSmallestHalf = 100; // of the cubes that come from a cut
        constexpr size_t kMostPlaces = 1000; // for one thing
        constexpr float kFar = std::numeric_limits<float>::max();

        // 82403400
        bool Overlap(const Vector& low, const Vector& high, const Vector& other_low, const Vector& other_high)
        {
            return !(low.x > other_high.x) && !(other_low.x > high.x) && !(low.y > other_high.y) && !(other_low.y > high.y) && !(low.z > other_high.z) && !(other_low.z > high.z);
        }

        // 82917600: whether a line passes through a box.
        bool Meets(const Vector& centre, const Vector& extent, const Vector& start, const Vector& direction, const Vector& inverse)
        {
            float in = 0.0f, out = 1.0f;
            const auto axis = [&](float c, float e, float s, float d, float i) {
                const float from = s - c;
                if (d == 0.0f)
                    return !(std::fabs(from) > e);
                const float middle = i * from;
                const float first = -MulSub(std::fabs(i), e, -middle), last = MulSub(std::fabs(i), e, middle);
                if (first > in)
                    in = first;
                if (last < out)
                    out = last;
                return !(out < in);
            };
            return axis(centre.x, extent.x, start.x, direction.x, inverse.x) && axis(centre.y, extent.y, start.y, direction.y, inverse.y) &&
                   axis(centre.z, extent.z, start.z, direction.z, inverse.z);
        }

        Vector Sum(const Vector& a, const Vector& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    }

    // 826770C8
    CollisionTree::Cube CollisionTree::Cube::Child(int i) const
    {
        const float h = half * 0.5f;
        return { { MulAdd(i & 4 ? 1.0f : -1.0f, h, centre.x), MulAdd(i & 2 ? 1.0f : -1.0f, h, centre.y), MulAdd(i & 1 ? 1.0f : -1.0f, h, centre.z) }, h };
    }

    // 82689550: the parts of a cube that a box reaches, the greatest first.
    int CollisionTree::Children(const Cube& cube, const Vector& low, const Vector& high, std::array<int, 8>& list)
    {
        const Vector& c = cube.centre;
        int count = 0;
        for (int i = 7; i >= 0; i--)
            if ((i & 4 ? high.x > c.x : !(low.x > c.x)) && (i & 2 ? high.y > c.y : !(low.y > c.y)) && (i & 1 ? high.z > c.z : !(low.z > c.z)))
                list[size_t(count++)] = i;
        return count;
    }

    // 8267A0E0
    bool CollisionTree::Add(ScriptObject& component, const Box& bounds, bool in_one_place, std::vector<ScriptObject*>* gathered)
    {
        Remove(component);
        const Vector low = bounds.Low(), high = bounds.High();
        for (const auto& [least, most] : { std::pair(low.x, high.x), std::pair(low.y, high.y), std::pair(low.z, high.z) })
            if (most < -kHalfSize || least > kHalfSize)
                return false;
        m_changes++;
        auto& item = m_items[&component] = std::make_unique<Item>();
        item->component = &component;
        item->bounds = bounds;
        item->in_one_place = in_one_place;
        const Cube world{ {}, kHalfSize };
        std::vector<Item*> moved;
        if (in_one_place)
            PutInOne(m_root, *item, world, moved);
        else if (!PutInAll(m_root, *item, world, moved))
        {
            Take(*item);
            item->in_one_place = true;
            if (gathered)
                gathered->push_back(&component);
            PutInOne(m_root, *item, world, moved);
        }
        // Those that a cut would have put in too many places.
        for (size_t i = 0; i < moved.size(); i++)
        {
            Take(*moved[i]);
            moved[i]->in_one_place = true;
            if (gathered)
                gathered->push_back(moved[i]->component);
            PutInOne(m_root, *moved[i], world, moved);
        }
        return true;
    }

    // 8267A340
    void CollisionTree::Remove(const ScriptObject& component)
    {
        if (const auto it = m_items.find(&component); it != m_items.end())
        {
            m_changes++;
            Take(*it->second);
            m_items.erase(it);
        }
    }

    void CollisionTree::Clear()
    {
        m_changes++;
        m_items.clear();
        m_root = {};
    }

    void CollisionTree::Arrange(const Layout& layout)
    {
        m_changes++;
        m_root = {};
        for (auto& [component, item] : m_items)
            item->nodes.clear();
        Arrange(m_root, layout);
    }
    void CollisionTree::Arrange(Node& node, const Layout& layout)
    {
        for (const ScriptObject* component : layout.here)
        {
            Item& item = *m_items.at(component);
            node.items.push_back(&item);
            item.nodes.push_back(&node);
        }
        if (layout.children.empty())
            return;
        node.children = std::make_unique<std::array<Node, 8>>();
        for (size_t i = 0; i < 8; i++)
            Arrange((*node.children)[i], layout.children.at(i));
    }

    void CollisionTree::Take(Item& item)
    {
        for (Node* node : item.nodes)
            if (const auto at = std::find(node->items.begin(), node->items.end(), &item); at != node->items.end())
            {
                *at = node->items.back();
                node->items.pop_back();
            }
        item.nodes.clear();
    }

    // 82677460, 826896A0: the smallest cube that has all of it
    void CollisionTree::PutInOne(Node& node, Item& item, const Cube& cube, std::vector<Item*>& moved)
    {
        const Vector low = item.bounds.Low(), high = item.bounds.High(), &c = cube.centre;
        if (node.children && (low.x > c.x || !(high.x > c.x)) && (low.y > c.y || !(high.y > c.y)) && (low.z > c.z || !(high.z > c.z)))
        {
            const int child = (low.x > c.x ? 4 : 0) | (low.y > c.y ? 2 : 0) | (low.z > c.z ? 1 : 0);
            return PutInOne((*node.children)[size_t(child)], item, cube.Child(child), moved);
        }
        Keep(node, item, cube, moved);
    }

    // 82677570: all the smallest cubes that it reaches, or greater ones that it fills
    bool CollisionTree::PutInAll(Node& node, Item& item, const Cube& cube, std::vector<Item*>& moved)
    {
        const Vector low = item.bounds.Low(), high = item.bounds.High();
        const Vector from = cube.Bounds().Low(), to = cube.Bounds().High();
        if (node.children && (from.x < low.x || to.x > high.x || from.y < low.y || to.y > high.y || from.z < low.z || to.z > high.z))
        {
            std::array<int, 8> list;
            for (int i = 0, count = Children(cube, low, high, list); i < count; i++)
                if (!PutInAll((*node.children)[size_t(list[size_t(i)])], item, cube.Child(list[size_t(i)]), moved))
                    return false;
            return true;
        }
        if (item.nodes.size() >= kMostPlaces)
            return false;
        Keep(node, item, cube, moved);
        return true;
    }

    // 82677D98
    void CollisionTree::Keep(Node& node, Item& item, const Cube& cube, std::vector<Item*>& moved)
    {
        if (node.items.size() < kFull || node.children || !(cube.half * 0.5f > kSmallestHalf))
        {
            node.items.push_back(&item);
            item.nodes.push_back(&node);
            return;
        }
        node.children = std::make_unique<std::array<Node, 8>>();
        std::vector<Item*> all = std::move(node.items);
        all.push_back(&item);
        node.items.clear();
        for (Item* i : all)
        {
            if (const auto at = std::find(i->nodes.begin(), i->nodes.end(), &node); at != i->nodes.end())
            {
                *at = i->nodes.back();
                i->nodes.pop_back();
            }
            if (i->in_one_place)
                PutInOne(node, *i, cube, moved);
            else if (!PutInAll(node, *i, cube, moved))
                moved.push_back(i);
        }
    }

    bool CollisionTree::Ask(Item& item)
    {
        if (item.asked == m_search)
            return false;
        item.asked = m_search;
        return true;
    }

    // 8267A3F8, for a line without a thickness
    void CollisionTree::AlongLine(const Vector& start, const Vector& end, const std::function<Answer(ScriptObject&)>& test)
    {
        m_search++;
        Line line;
        line.start = start;
        line.direction = { end.x - start.x, end.y - start.y, end.z - start.z };
        line.inverse = { 1.0f / line.direction.x, 1.0f / line.direction.y, 1.0f / line.direction.z };
        // The walk only knows lines that go up in all three; others are mirrored at the middle of the world.
        const std::array<float, 3> from{ start.x, start.y, start.z }, by{ line.direction.x, line.direction.y, line.direction.z };
        std::array<float, 3> in, out;
        for (size_t a = 0; a < 3; a++)
        {
            const int bit = 4 >> a;
            const bool back = by[a] < 0.0f;
            line.mirrored[a] = back ? -from[a] : from[a];
            line.mirror |= back ? bit : 0;
            const float least = -kHalfSize - line.mirrored[a], most = kHalfSize - line.mirrored[a], d = back ? -by[a] : by[a];
            if (d > 0.0f)
            {
                const float scale = 1.0f / d;
                in[a] = least * scale;
                out[a] = most * scale;
            }
            else
            {
                line.parallel |= bit;
                in[a] = least > 0.0f ? kFar : -kFar;
                out[a] = most > 0.0f ? kFar : -kFar;
            }
        }
        if (std::max({ in[0], in[1], in[2] }) < std::min({ out[0], out[1], out[2] }))
            Walk(m_root, { {}, kHalfSize }, line, in, out, test);
    }

    // 82677FF8: `in` and `out` are the times at which the line passes the cube's planes.
    void CollisionTree::Walk(Node& node, const Cube& cube, Line& line, std::array<float, 3> in, std::array<float, 3> out, const std::function<Answer(ScriptObject&)>& test)
    {
        if (out[0] < 0.0f || out[1] < 0.0f || out[2] < 0.0f || in[0] > line.nearest || in[1] > line.nearest || in[2] > line.nearest)
            return;
        for (size_t i = 0; i < node.items.size(); i++)
        {
            Item& item = *node.items[i];
            if (!Ask(item) || !Meets(item.bounds.centre, item.bounds.extent, line.start, line.direction, line.inverse))
                continue;
            const Answer answer = test(*item.component);
            if (answer.time && *answer.time < line.nearest)
                line.nearest = *answer.time;
            if (answer.time && answer.enough)
                return;
        }
        if (!node.children)
            return;
        const std::array<float, 3> centre{ cube.centre.x, cube.centre.y, cube.centre.z };
        std::array<float, 3> middle;
        for (size_t a = 0; a < 3; a++)
            middle[a] = line.parallel & (4 >> a) ? (line.mirrored[a] < centre[a] ? kFar : -kFar) : (in[a] + out[a]) * 0.5f;

        // Through the plane that it passes last the line comes in; it is beyond the middle planes that it has passed by then.
        const size_t entry = in[0] > in[1] ? (in[0] > in[2] ? 0 : 2) : (in[1] > in[2] ? 1 : 2);
        int child = 0;
        for (size_t a = 0; a < 3; a++)
            if (a != entry && middle[a] < in[entry])
                child |= 4 >> a;
        while (child < 8)
        {
            std::array<float, 3> first, last;
            for (size_t a = 0; a < 3; a++)
            {
                const bool upper = (child & (4 >> a)) != 0;
                first[a] = upper ? middle[a] : in[a];
                last[a] = upper ? out[a] : middle[a];
            }
            const int real = child ^ line.mirror;
            Walk((*node.children)[size_t(real)], cube.Child(real), line, first, last, test);
            // 82677FC8: on through the plane that comes first
            const size_t exit = !(last[0] >= last[1]) && !(last[0] >= last[2]) ? 0 : last[0] >= last[1] && last[1] < last[2] ? 1 : 2;
            if (child & (4 >> exit))
                break;
            child |= 4 >> exit;
        }
    }

    // 8267A3F8, for a box
    void CollisionTree::AlongLine(const Vector& start, const Vector& end, const Vector& extent, const std::function<bool(ScriptObject&)>& test)
    {
        m_search++;
        Line line;
        line.start = start;
        line.extent = extent;
        line.direction = { end.x - start.x, end.y - start.y, end.z - start.z };
        line.inverse = { 1.0f / line.direction.x, 1.0f / line.direction.y, 1.0f / line.direction.z };
        const auto least = [](float a, float b) { return a - b >= 0.0f ? b : a; };
        const auto most = [](float a, float b) { return a - b >= 0.0f ? a : b; };
        line.low = { least(start.x, end.x) - extent.x, least(start.y, end.y) - extent.y, least(start.z, end.z) - extent.z };
        line.high = Sum({ most(start.x, end.x), most(start.y, end.y), most(start.z, end.z) }, extent);
        bool found = false;
        Walk(m_root, { {}, kHalfSize }, line, test, found);
    }

    // 826786D8
    void CollisionTree::Walk(Node& node, const Cube& cube, const Line& line, const std::function<bool(ScriptObject&)>& test, bool& found)
    {
        for (size_t i = 0; i < node.items.size(); i++)
        {
            Item& item = *node.items[i];
            if (Ask(item) && Meets(item.bounds.centre, Sum(item.bounds.extent, line.extent), line.start, line.direction, line.inverse) && test(*item.component))
            {
                found = true;
                return;
            }
        }
        if (!node.children)
            return;
        std::array<int, 8> list;
        for (int i = 0, count = Children(cube, line.low, line.high, list); i < count && !found; i++)
        {
            const Cube part = cube.Child(list[size_t(i)]);
            if (Meets(part.centre, { line.extent.x + part.half, line.extent.y + part.half, line.extent.z + part.half }, line.start, line.direction, line.inverse))
                Walk((*node.children)[size_t(list[size_t(i)])], part, line, test, found);
        }
    }

    // 82678DF8, 82678A80
    void CollisionTree::Within(const Vector& low, const Vector& high, const std::function<bool(ScriptObject&)>& test)
    {
        m_search++;
        Walk(m_root, { {}, kHalfSize }, low, high, test);
    }

    void CollisionTree::Walk(Node& node, const Cube& cube, const Vector& low, const Vector& high, const std::function<bool(ScriptObject&)>& test)
    {
        for (size_t i = 0; i < node.items.size(); i++)
        {
            Item& item = *node.items[i];
            if (Ask(item) && Overlap(item.bounds.Low(), item.bounds.High(), low, high) && test(*item.component))
                return;
        }
        if (!node.children)
            return;
        std::array<int, 8> list;
        for (int i = 0, count = Children(cube, low, high, list); i < count; i++)
            Walk((*node.children)[size_t(list[size_t(i)])], cube.Child(list[size_t(i)]), low, high, test);
    }
}
