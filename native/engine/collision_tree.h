#pragma once
// Finds the things near a place or along a line: a cube of the world, cut into eight as it fills. The original's
// FPrimitiveOctree (GWorld + 292, functions at 0x821545D0). It knows boxes only; what is in them is the caller's matter.

#include "vector_math.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace Native
{
    class ScriptObject;

    // Half sizes around a centre.
    struct Box
    {
        Vector centre, extent;
        Vector Low() const { return { centre.x - extent.x, centre.y - extent.y, centre.z - extent.z }; }
        Vector High() const { return { centre.x + extent.x, centre.y + extent.y, centre.z + extent.z }; }
    };

    class CollisionTree
    {
    public:
        static constexpr float kHalfSize = 262144.0f; // of the world

        CollisionTree() = default;
        CollisionTree(const CollisionTree&) = delete;
        CollisionTree& operator=(const CollisionTree&) = delete;

        // Puts a component in, or moves it. Things that move sit in one place of the tree only (`in_one_place`), so that they leave it quickly;
        // others in every cube they reach. False, and not in the tree, for one outside of the world. `gathered` gets those that now sit in one place
        // because they would have had too many.
        bool Add(ScriptObject& component, const Box& bounds, bool in_one_place, std::vector<ScriptObject*>* gathered = nullptr);
        void Remove(const ScriptObject& component);
        bool Has(const ScriptObject& component) const { return m_items.contains(&component); }
        size_t Size() const { return m_items.size(); }
        void Clear();
        uint64_t Changes() const { return m_changes; } // goes up with each

        // Who sits where, which depends on all that came and left before. For a tree that has to be as another one is.
        struct Layout
        {
            std::vector<const ScriptObject*> here;
            std::vector<Layout> children; // none or eight
        };
        void Arrange(const Layout& layout); // the components must be in the tree already

        // The components whose boxes a line meets, roughly from its start on. `test` gives the time (0 start, 1 end) at which the line really
        // meets one; what lies behind the nearest so far is left out. True ends the search in that cube.
        struct Answer
        {
            std::optional<float> time;
            bool enough = false;
        };
        void AlongLine(const Vector& start, const Vector& end, const std::function<Answer(ScriptObject&)>& test);
        // The same for a box that moves along the line, near ones not first. True ends the search in that cube.
        void AlongLine(const Vector& start, const Vector& end, const Vector& extent, const std::function<bool(ScriptObject&)>& test);
        // The components whose boxes share a point with this one. True ends the search in that cube.
        void Within(const Vector& low, const Vector& high, const std::function<bool(ScriptObject&)>& test);

    private:
        struct Node;
        struct Item
        {
            ScriptObject* component = nullptr;
            Box bounds;
            bool in_one_place = false;
            uint32_t asked = 0; // the last search that came by
            std::vector<Node*> nodes;
        };
        struct Node
        {
            std::vector<Item*> items;
            std::unique_ptr<std::array<Node, 8>> children;
        };
        struct Cube
        {
            Vector centre;
            float half = 0;
            Cube Child(int i) const; // 4: the greater x, 2: y, 1: z
            Box Bounds() const { return { centre, { half, half, half } }; }
        };
        struct Line
        {
            Vector start, end, extent, direction, inverse, low, high;
            std::array<float, 3> mirrored{};
            int mirror = 0, parallel = 0;
            float nearest = 1.0f;
        };

        static int Children(const Cube& cube, const Vector& low, const Vector& high, std::array<int, 8>& list);
        void Arrange(Node& node, const Layout& layout);
        void Take(Item& item);
        void PutInOne(Node& node, Item& item, const Cube& cube, std::vector<Item*>& moved);
        bool PutInAll(Node& node, Item& item, const Cube& cube, std::vector<Item*>& moved);
        void Keep(Node& node, Item& item, const Cube& cube, std::vector<Item*>& moved);
        bool Ask(Item& item);

        void Walk(Node& node, const Cube& cube, Line& line, std::array<float, 3> in, std::array<float, 3> out, const std::function<Answer(ScriptObject&)>& test);
        void Walk(Node& node, const Cube& cube, const Line& line, const std::function<bool(ScriptObject&)>& test, bool& found);
        void Walk(Node& node, const Cube& cube, const Vector& low, const Vector& high, const std::function<bool(ScriptObject&)>& test);

        Node m_root;
        std::unordered_map<const ScriptObject*, std::unique_ptr<Item>> m_items;
        uint32_t m_search = 0;
        uint64_t m_changes = 0;
    };
}
