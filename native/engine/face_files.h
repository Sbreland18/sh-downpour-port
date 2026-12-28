// Writes the files of faces for tests (no game data): the other direction of ReadFace and ReadFaceSet.
#pragma once

#include "faces.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace
{
    struct FaceFile
    {
        std::vector<uint8_t> bytes;
        std::vector<std::string> names;
        uint32_t version = 1731, mark = 0x46414342;
        int32_t wrong_counts = 0;    // added to how many counts of keys there are
        uint32_t more_keys = 0;      // added to what a curve says it has

        void Whole(uint32_t x)
        {
            for (int by = 24; by >= 0; by -= 8)
                bytes.push_back(uint8_t(x >> by));
        }
        void Real(float x) { Whole(std::bit_cast<uint32_t>(x)); }
        void Text(const std::string& s) { Whole(uint32_t(s.size())), bytes.insert(bytes.end(), s.begin(), s.end()); }
        void Name(const std::string& s)
        {
            const auto it = std::find(names.begin(), names.end(), s);
            Whole(uint32_t(it - names.begin()));
            if (it == names.end())
                names.push_back(s);
        }
        void Turn(const Native::Quaternion& q) { Real(q.w), Real(q.x), Real(q.y), Real(q.z); }
        void Pose(const Native::FacePose& p) { Real(p.place.x), Real(p.place.y), Real(p.place.z), Turn(p.turn), Real(1), Real(1), Real(1); }
        void Animation(const Native::FaceAnimation& a)
        {
            Name(a.name), Whole(uint32_t(a.curves.size()));
            uint32_t keys = 0;
            for (const Native::FaceCurve& c : a.curves)
                Name(c.name), Whole(c.kind), keys += uint32_t(c.keys.size());
            Whole(keys);
            for (const Native::FaceCurve& c : a.curves)
                for (const Native::FaceCurve::Key& k : c.keys)
                    Real(k.time), Real(k.value), Real(k.slope_in), Real(k.slope_out);
            if (keys)
            {
                Whole(uint32_t(a.curves.size()) + uint32_t(wrong_counts));
                for (const Native::FaceCurve& c : a.curves)
                    Whole(uint32_t(c.keys.size()) + more_keys);
            }
            Real(0.25f), Real(0.75f);
            Whole(1), Name("a bone's part"), Real(1);
            Text("where"), Text("which"), Whole(a.sound);
        }
        void Group(const Native::FaceGroup& g)
        {
            Name(g.name), Whole(uint32_t(g.animations.size()));
            for (const Native::FaceAnimation& a : g.animations)
                Animation(a);
        }
        std::vector<uint8_t> Finish()
        {
            const std::vector<uint8_t> body = std::exchange(bytes, {});
            Whole(mark), Whole(version), Whole(0), Text("a studio"), Text("a game"), Whole(1000), bytes.push_back(0), bytes.push_back(1);
            Whole(2), Whole(0), Whole(0), Whole(3), Whole(1), Text("FxClass"), bytes.push_back(0), bytes.push_back(4);
            Whole(uint32_t(names.size()));
            for (const std::string& name : names)
                Text(name);
            Whole(77);
            bytes.insert(bytes.end(), body.begin(), body.end());
            return std::move(bytes);
        }

        std::vector<uint8_t> Set(const Native::FaceSet& set)
        {
            Name(set.name), Name(set.actor), Group(set.group);
            return Finish();
        }
        std::vector<uint8_t> Actor(const Native::FaceActor& face)
        {
            Name(face.name), Whole(uint32_t(face.bones.size()));
            for (const Native::FaceBone& b : face.bones)
            {
                Name(b.name), Pose(b.rest), Turn(b.back), Whole(7), Real(1), Whole(uint32_t(b.poses.size()));
                for (const auto& [node, pose] : b.poses)
                    Whole(node), Name(node < face.nodes.size() ? face.nodes[node].name : "nobody"), Pose(pose);
            }
            Whole(uint32_t(face.nodes.size()));
            for (const Native::FaceNode& n : face.nodes)
            {
                Whole(n.kind), Name(n.name), Real(n.least), Real(n.one_over_least), Real(n.most), Real(n.one_over_most), Whole(n.joins), Whole(uint32_t(n.links.size()));
                for (const Native::FaceNode::Link& l : n.links)
                {
                    Whole(l.from), Whole(l.function), Whole(uint32_t(l.numbers.size()));
                    for (const float x : l.numbers)
                        Real(x);
                }
                Whole(uint32_t(n.properties.size()));
                for (const Native::FaceNode::Property& p : n.properties)
                {
                    Name(p.name), Whole(0), Whole(uint32_t(p.number)), Real(p.real), Whole(uint32_t(p.texts.size()));
                    for (const std::string& text : p.texts)
                        Text(text);
                }
            }
            Whole(1), Whole(5), Whole(1), Text("found by its name"), Whole(0);
            Group(face.own), Whole(uint32_t(face.groups.size()));
            for (const Native::FaceGroup& g : face.groups)
                Group(g);
            return Finish();
        }
    };
}
