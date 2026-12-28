// Faces that move, made here (no game data): their files, curves, nodes, registers, and how they turn bones.

#include "face_files.h"

#include "byte_reader.h"
#include "faces.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <random>
#include <span>

namespace
{
    using namespace Native;
    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    bool Near(float a, float b, float by = 1e-5f)
    {
        const bool ok = std::fabs(a - b) <= by;
        if (!ok)
            std::printf("      %g, not %g\n", double(a), double(b));
        return ok;
    }
    bool Near(const Vector& a, const Vector& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }
    bool Near(const Quaternion& a, const Quaternion& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z) && Near(a.w, b.w); }

    FaceNode Node(const char* name, float least = -100, float most = 100)
    {
        FaceNode n;
        n.name = name, n.least = least, n.one_over_least = 1 / least, n.most = most, n.one_over_most = 1 / most;
        return n;
    }
    FaceCurve Line(const char* name, std::vector<FaceCurve::Key> keys, uint32_t kind = 1)
    {
        FaceCurve c;
        c.name = name, c.kind = kind, c.keys = std::move(keys);
        return c;
    }
    FaceActor With(std::vector<FaceNode> nodes)
    {
        FaceActor face;
        face.nodes = std::move(nodes);
        for (uint32_t i = 0; i < face.nodes.size(); i++)
            face.by_name.emplace(face.nodes[i].name, i);
        return face;
    }
    Quaternion Turn(float x, float y, float z, float degrees)
    {
        const float half = degrees * std::numbers::pi_v<float> / 360;
        return { x * std::sin(half), y * std::sin(half), z * std::sin(half), std::cos(half) };
    }
    Quaternion Back(const Quaternion& q) { return { -q.x, -q.y, -q.z, q.w }; }

    // A small face with everything that a file can hold
    FaceActor Example()
    {
        FaceActor face = With({ Node("open"), Node("smile", -2, 4), Node("wrinkle") });
        face.name = "somebody";
        face.nodes[1].kind = FaceNode::kBones, face.nodes[1].joins = FaceNode::kMost;
        face.nodes[2].kind = FaceNode::kMaterial, face.nodes[2].links = { { 0, 1, { 2, 0.5f } }, { 1, 9, { 0.75f } } };
        face.nodes[2].properties = { { "Material_Slot_Id", 3, 0.5f, {} }, { "Parameter_Name", 0, 0, { "right eye", "" } } };
        FaceBone jaw;
        jaw.name = "Jaw", jaw.rest = { { 1, 2, 3 }, { 0.1f, 0.2f, 0.3f, 0.4f } }, jaw.back = { -0.1f, -0.2f, -0.3f, 0.5f };
        jaw.poses = { { 1, { { 4, 5, 6 }, { 0.6f, 0.7f, 0.8f, 0.9f } } } };
        face.bones = { jaw, {} };
        face.bones[1].name = "Hair";
        face.own.name = "default";
        face.own.animations.resize(2);
        FaceAnimation& talk = face.own.animations[0];
        talk.name = "talk", talk.sound = 5;
        talk.curves = { Line("open", { { 0.5f, 1, 2, 3 }, { 2, 4, 5, 6 } }, 0), Line("smile", {}), Line("wrinkle", { { -0.25f, 7, 8, 9 } }) };
        face.own.animations[1].name = "nothing";
        face.groups.resize(1), face.groups[0].name = "cries", face.groups[0].animations.resize(1);
        face.groups[0].animations[0].name = "sob", face.groups[0].animations[0].curves = { Line("open", {}) };
        return face;
    }

    bool Same(const FaceAnimation& a, const FaceAnimation& b)
    {
        bool same = a.name == b.name && a.sound == b.sound && a.curves.size() == b.curves.size();
        for (size_t i = 0; same && i < a.curves.size(); i++)
        {
            const FaceCurve &x = a.curves[i], &y = b.curves[i];
            same = x.name == y.name && x.kind == y.kind && x.keys.size() == y.keys.size();
            for (size_t k = 0; same && k < x.keys.size(); k++)
                same = x.keys[k].time == y.keys[k].time && x.keys[k].value == y.keys[k].value && x.keys[k].slope_in == y.keys[k].slope_in && x.keys[k].slope_out == y.keys[k].slope_out;
        }
        return same;
    }

    bool Refuses(const std::vector<uint8_t>& file, const char* why)
    {
        try
        {
            ReadFace(file, nullptr);
        }
        catch (const FormatError& e)
        {
            if (std::string(e.what()).find(why) != std::string::npos)
                return true;
            std::printf("      it says: %s\n", e.what());
        }
        return false;
    }

    void Files()
    {
        const FaceActor face = Example();
        const std::vector<uint8_t> file = FaceFile{}.Actor(face);
        const ScriptObject* const owner = reinterpret_cast<const ScriptObject*>(&face);
        const FaceActor read = ReadFace(file, owner);
        Expect(read.name == "somebody" && read.bones.size() == 2 && read.nodes.size() == 3 && read.groups.size() == 1 && read.mounted.empty() && !read.found, "a face is read from its file");
        const FaceBone& jaw = read.bones[0];
        Expect(jaw.name == "Jaw" && Near(jaw.rest.place, { 1, 2, 3 }) && Near(jaw.rest.turn, { 0.1f, 0.2f, 0.3f, 0.4f }) && Near(jaw.back, { -0.1f, -0.2f, -0.3f, 0.5f }) && jaw.bone == FaceBone::kNone && jaw.poses.size() == 1 &&
                   jaw.poses[0].first == 1 && Near(jaw.poses[0].second.place, { 4, 5, 6 }) && Near(jaw.poses[0].second.turn, { 0.6f, 0.7f, 0.8f, 0.9f }) && read.bones[1].name == "Hair" && read.bones[1].poses.empty(),
            "its bones with their poses");
        const FaceNode &smile = read.nodes[1], &wrinkle = read.nodes[2];
        Expect(smile.kind == FaceNode::kBones && smile.name == "smile" && smile.least == -2 && smile.one_over_least == -0.5f && smile.most == 4 && smile.one_over_most == 0.25f && smile.joins == FaceNode::kMost && smile.links.empty() &&
                   wrinkle.links.size() == 2 && wrinkle.links[0].from == 0 && wrinkle.links[0].function == 1 && wrinkle.links[0].numbers == std::vector<float>{ 2, 0.5f } && wrinkle.links[1].from == 1 && wrinkle.links[1].function == 9,
            "its nodes with their links");
        Expect(wrinkle.properties.size() == 2 && wrinkle.properties[0].name == "Material_Slot_Id" && wrinkle.properties[0].number == 3 && wrinkle.properties[0].real == 0.5f && wrinkle.properties[1].texts == std::vector<std::string>{ "right eye", "" },
            "and what a node says about itself");
        Expect(read.NodeNamed("open") == 0 && read.NodeNamed("wrinkle") == 2 && read.NodeNamed("Wrinkle") == -1, "nodes are found by their names, where capitals matter");
        Expect(read.own.name == "default" && read.own.owner == owner && read.own.animations.size() == 2 && Same(read.own.animations[0], face.own.animations[0]) && Same(read.own.animations[1], face.own.animations[1]) && read.groups[0].name == "cries" &&
                   read.groups[0].owner == owner && Same(read.groups[0].animations.at(0), face.groups[0].animations[0]),
            "its animations, each curve with its own keys");
        Expect(read.own.animations[0].begins == -0.25f && read.own.animations[0].ends == 2 && read.own.animations[1].begins == 0 && read.own.animations[1].ends == 1 && read.groups[0].animations[0].begins == 0 && read.groups[0].animations[0].ends < 1e-30f,
            "an animation lasts from the first of the keys to the last; a second without curves, and nothing with empty ones");

        bool all = true;
        for (size_t size = 0; size < file.size(); size++)
            all &= Refuses({ file.begin(), file.begin() + int64_t(size) }, "");
        Expect(all, "a file that ends too early is refused, wherever it ends");
        const auto changed = [&](const auto& change, const char* why) {
            FaceActor other = Example();
            FaceFile writer;
            change(other, writer);
            return Refuses(writer.Actor(other), why);
        };
        Expect(changed([](FaceActor&, FaceFile& f) { f.mark++; }, "no file of a face") && changed([](FaceActor&, FaceFile& f) { f.version = 1730; }, "version 1730"), "so is what is something else, or of another version");
        Expect(changed([](FaceActor&, FaceFile& f) { f.wrong_counts = 1; }, "other counts") && changed([](FaceActor&, FaceFile& f) { f.more_keys = 1; }, "too many keys"), "and one whose keys do not add up");
        Expect(changed([](FaceActor& a, FaceFile&) { a.bones[0].poses[0].first = 3; }, "pose for a node") && changed([](FaceActor& a, FaceFile&) { a.nodes[2].links[0].from = 3; }, "leads nowhere") &&
                   changed([](FaceActor& a, FaceFile&) { a.nodes[2].links[1].numbers.clear(); }, "leads nowhere"),
            "and one with nodes that are not there");
        FaceFile nameless;
        nameless.Whole(4);
        Expect(Refuses(nameless.Finish(), "not in its list"), "or with names that are not");

        FaceSet set{ "more", "somebody", face.own };
        const FaceSet again = ReadFaceSet(FaceFile{}.Set(set), owner);
        Expect(again.name == "more" && again.actor == "somebody" && again.group.name == "default" && again.group.owner == owner && Same(again.group.animations.at(0), face.own.animations[0]), "a set of more animations is read, too");
        Expect(FaceName(u"What \"a\" |day") == "What_'a'__day" && FaceName(std::u16string(600, u'x')).size() == 512, "names are kept without spaces, bars and double quotes, and not longer than 512 letters");
    }

    void Curves()
    {
        FaceCurve line = Line("x", { { 0, 1, 0, 0 }, { 2, 5, 0, 0 }, { 3, 6, 0, 0 } });
        Expect(line.At(1) == 3 && line.At(2.5f) == 5.5f && line.At(0.5f) == 2 && line.At(2) == 5, "between two keys a value lies on a line");
        Expect(line.At(-1) == 1 && line.At(0) == 1 && line.At(3) == 6 && line.At(9) == 6 && line.At(std::numeric_limits<float>::quiet_NaN()) == 1, "before the first and after the last it stays");
        Expect(Line("x", {}).At(1) == 0 && Line("x", { { 1, 7, 0, 0 } }).At(0) == 7 && Line("x", { { 1, 7, 0, 0 } }).At(2) == 7, "a single key is always the value, none is nothing");
        FaceCurve bend = Line("x", { { 0, 1, 0, 0 }, { 2, 5, 0, 0 } }, 0);
        Expect(bend.At(0.5f) == 1.625f && bend.At(1) == 3 && Line("x", { { 0, 0, 0, 2 }, { 2, 4, 2, 0 } }, 0).At(0.5f) == 1, "or on a curve that has the slopes of its keys");
        Expect(Line("x", { { 0, 0, 9, 1 }, { 2, 0, 0, 9 } }, 0).At(1) == 0.25f && Line("x", { { 0, 0, 9, 0 }, { 2, 0, 1, 9 } }, 0).At(1) == -0.25f, "the first with which one leaves it, the second with which one comes to it");
        Expect(Line("x", { { 0, 1, 0, 0 }, { 2, 5, 0, 0 } }, 2).At(1) == 0, "other kinds are nothing");
        FaceCurve mixed = Line("x", { { 0, 0, 0, 0 }, { 1, 10, 0, 0 }, { 5, 50, 0, 0 }, { 2, 20, 0, 0 }, { 3, 40, 0, 0 } });
        const bool first = mixed.At(2.5f) == 25 && mixed.last == 1;
        mixed.last = 3;
        const bool later = mixed.At(2.5f) == 30 && mixed.last == 3;
        mixed.last = 2;
        Expect(first && later && mixed.At(2.5f) == 25, "where the keys are not in order it depends on where one was before");
    }

    void Nodes()
    {
        struct Case { uint32_t function; std::vector<float> numbers; float from, to; };
        bool all = true;
        for (const Case& c : std::vector<Case>{ { 1, {}, 3, 3 }, { 1, { 2 }, 3, 6 }, { 1, { 2, 1 }, 3, 7 }, { 2, {}, 3, 9 }, { 2, { 2 }, -3, -18 }, { 3, {}, -2, -8 }, { 3, { 0.5f }, 2, 4 }, { 4, {}, 4, 2 }, { 4, { 3 }, -4, -6 }, { 4, {}, 0, 0 }, { 5, { 9 }, 3, -3 },
                 { 6, {}, 4, 0.25f }, { 6, {}, 0, 0 }, { 7, {}, 4, 0.25f }, { 7, {}, 0.5f, 1 }, { 7, {}, 1, 1 }, { 8, {}, 3, 1 }, { 8, { 5 }, 3, 5 }, { 10, { 2, 1, 3, 1 }, 2, 5 }, { 10, { 2, 1, 3, 1 }, 0.5f, 3 }, { 10, { 2, 1, 3, 1 }, 1, 3 },
                 { 10, { 2, 1, 3, -1 }, 0.5f, 2 }, { 10, { 2, 1, 3, -1 }, 2, 3 }, { 10, { 3 }, 2, 6 }, { 10, { 3 }, -2, 0 }, { 10, {}, -2, -2 }, { 11, { 3 }, 2, 0 }, { 0, { 3 }, 2, 0 } })
        {
            FaceActor face = With({ Node("a"), Node("b") });
            face.nodes[1].links = { { 0, c.function, c.numbers } }, face.nodes[0].led = c.from;
            std::vector<FaceRegister> registers(2);
            bool before = false;
            face.Work(0, registers, before);
            if (face.nodes[1].value != c.to || !before || registers[1].value != c.to)
                all = false, std::printf("      function %u of %g is %g, not %g\n", c.function, double(c.from), double(face.nodes[1].value), double(c.to));
        }
        Expect(all, "a link makes a node's number from another's in one of ten ways");

        FaceActor face = With({ Node("a"), Node("b"), Node("c") });
        std::vector<FaceRegister> registers(3);
        bool before = false;
        const auto joined = [&](uint32_t how, float a, float b, float led = 0) {
            face.nodes[2].joins = how, face.nodes[2].links = { { 0, 1, {} }, { 1, 1, {} } };
            face.nodes[0].led = a, face.nodes[1].led = b, face.nodes[2].led = led;
            face.Work(0, registers, before);
            return face.nodes[2].value;
        };
        Expect(joined(FaceNode::kSum, 3, 4) == 7 && joined(FaceNode::kProduct, 3, 4) == 12 && joined(FaceNode::kMost, 3, 4) == 4 && joined(FaceNode::kMost, -3, -4) == -3 && joined(FaceNode::kLeast, 3, 4) == 3 && joined(FaceNode::kLeast, 4, 3) == 3 &&
                   joined(4, 3, 4) == 0 && joined(FaceNode::kSum, 3, 4, 10) == 17,
            "several are added, multiplied, or the most or least of them counts; what an animation says is added");
        Expect(joined(FaceNode::kSum, 0, 0) == 0, "that is for one time only");
        face.nodes[2].most = 5, face.nodes[2].least = -6;
        Expect(joined(FaceNode::kSum, 3, 4) == 5 && joined(FaceNode::kSum, -3, -4) == -6, "no node goes beyond its limits");
        face.nodes[2].most = 100, face.nodes[2].least = -100;
        const auto less = [&](float value, float by, float led) {
            face.nodes[0].most = 10, face.nodes[0].one_over_most = 0.1f, face.nodes[0].least = -10, face.nodes[0].one_over_least = 0.1f;
            face.nodes[2].joins = FaceNode::kSum, face.nodes[2].links = { { 0, 9, { by } } };
            face.nodes[0].led = value, face.nodes[2].led = led;
            face.Work(0, registers, before);
            return face.nodes[2].value;
        };
        Expect(Near(less(5, 1, 4), 2) && Near(less(-5, 1, 4), 2) && Near(less(5, 0.5f, 4), 3) && less(10, 3, 4) == 0, "a node can leave less of another, down to nothing");
        const auto asked = [&](int32_t how) {
            face.nodes[2].links = {}, face.nodes[2].led = 4;
            registers[2] = {}, registers[2].how = how, registers[2].to = 3;
            face.Work(0, registers, before);
            return std::pair(face.nodes[2].value, registers[2].value);
        };
        Expect(asked(FaceRegister::kAdd) == std::pair(7.0f, 7.0f) && asked(FaceRegister::kMultiply).first == 12 && asked(FaceRegister::kReplace).first == 3 && asked(FaceRegister::kNot).first == 4, "a program's number is added, multiplied, or taken in place of it");

        FaceActor timed = With({ Node("a"), Node("change"), Node("time"), Node("alone") });
        timed.nodes[1].kind = timed.nodes[3].kind = FaceNode::kChange, timed.nodes[2].kind = FaceNode::kTime, timed.nodes[1].links = { { 0, 1, { 2 } } };
        registers.assign(4, {}), before = false, timed.nodes[3].value = 8;
        timed.nodes[0].led = 3, timed.Work(5, registers, before);
        const bool none = timed.nodes[1].value == 0 && timed.nodes[2].value == 5 && timed.nodes[3].value == 0;
        timed.nodes[0].led = 4, timed.Work(6, registers, before);
        Expect(none && timed.nodes[1].value == 2 && timed.nodes[2].value == 6, "some nodes are how much another one changed, or the time");
        const auto time = [&](int32_t how) {
            registers[2] = {}, registers[2].how = how, registers[2].to = 3;
            timed.Work(6, registers, before);
            return timed.nodes[2].value;
        };
        Expect(time(FaceRegister::kAdd) == 9 && time(FaceRegister::kMultiply) == 18 && time(FaceRegister::kReplace) == 3 && timed.nodes[2].asked == 0, "with a program's number, too");
    }

    void Registers()
    {
        WornFace worn;
        worn.Wear(std::make_shared<FaceActor>(With({ Node("a"), Node("b") })));
        const auto at = [&](float time) { return worn.actor->Work(time, worn.registers, worn.changed), worn.Answer("b"); };
        Expect(worn.registers.size() == 2 && at(1) == 0 && worn.Answer("c") == 0 && !worn.Ask("c", 1, 1, 1, 1, 0, 0), "who has no such node cannot be asked for it");
        const bool there = worn.Ask("b", 4, 2, 0, 0, FaceRegister::kAdd, FaceRegister::kNothingNext);
        const float start = at(10), quarter = at(10.5f), half = at(11), end = at(12), long_after = at(20);
        Expect(there && start == 0 && quarter == 0.625f && half == 2 && end == 4 && long_after == 4, "a number is reached in its time, slowly at first and at last");
        worn.Ask("b", 1, 0, 0, 0, FaceRegister::kAdd, FaceRegister::kNothingNext);
        Expect(at(21) == 1 && at(22) == 1, "or at once");
        worn.Ask("b", 3, 0, 5, 2, FaceRegister::kAdd, FaceRegister::kAdd);
        const float first = at(30), second = at(31), between = at(32), last = at(33);
        Expect(first == 3 && second == 3 && between == 4 && last == 5 && worn.registers[1].next == FaceRegister::kNothingNext, "and then a second one");
        worn.Ask("b", 1, 1, 3, 2, FaceRegister::kAdd, FaceRegister::kMultiply);
        const float from = at(40), there_now = at(41.5f);
        worn.actor->nodes[1].led = 10;
        Expect(from == 5 && there_now == 0 && at(42.5f) == 20 && worn.registers[1].how == FaceRegister::kMultiply && worn.registers[1].since == 41.5f, "which can count in another way");
        bool ways = true;
        for (const auto& [next, how, value] : { std::tuple(3, 0, 7.0f), std::tuple(4, 1, 7.0f), std::tuple(5, 2, 7.0f), std::tuple(2, 2, 3.0f), std::tuple(0, 0, 3.0f), std::tuple(6, 3, 3.0f) })
        {
            worn.registers[1] = {}, worn.Ask("b", 3, 1, 9, 2, FaceRegister::kAdd, next);
            at(50), worn.registers[1].value = 7, at(51);
            ways &= worn.registers[1].how == how && worn.registers[1].from == value;
        }
        Expect(ways, "it begins where the first one ended, or where the node is");
    }

    void Playing()
    {
        FaceActor made = With({ Node("a"), Node("b") });
        made.own.name = "own", made.own.animations.resize(2), made.groups.resize(1), made.groups[0].name = "other", made.groups[0].animations.resize(1);
        FaceAnimation& talk = made.own.animations[1];
        talk.name = "talk", talk.begins = -0.5f, talk.ends = 1, talk.curves = { Line("b", { { -0.5f, 0, 0, 0 }, { 1, 3, 0, 0 } }), Line("nobody", { { 0, 1, 0, 0 } }) };
        made.own.animations[0].name = "still", made.own.animations[0].ends = 1;
        made.groups[0].animations[0] = talk;
        WornFace worn;
        worn.Wear(std::make_shared<FaceActor>(made));
        FaceNode& b = worn.actor->nodes[1];
        Expect(worn.state == WornFace::kRests && worn.Tick(1, -1) == WornFace::kRests && !worn.changed, "a face rests at first");
        Expect(!worn.Play("talk", "nowhere", false) && !worn.Play("nothing", "own", false) && worn.state == WornFace::kRests && worn.animation.empty(), "and still does if there is no such animation");
        Expect(worn.Play("talk", "own", false) && worn.state == WornFace::kPlays && worn.plays == &worn.actor->own.animations[1] && worn.animation == "talk" && worn.group == "own", "it plays one of a group");
        const int32_t first = worn.Tick(10, -1);
        const bool begins = first == WornFace::kPlays && worn.at == -0.5f && b.value == 0 && worn.waits == 0.5f;
        const int32_t second = worn.Tick(10.25, -1), third = worn.Tick(10.5, -1);
        const bool speaks = second == WornFace::kPlays && third == WornFace::kSoundBegins && worn.at == 0 && b.value == 1;
        Expect(begins && speaks && worn.Tick(10.625, -1) == WornFace::kPlays, "the sound begins once, where the animation has its 0");
        Expect(worn.Tick(11, 0.25f) == WornFace::kPlays && worn.at == 0.25f && b.value == 1.5f && worn.since == 10.25, "from then on the animation goes with what is heard");
        Expect(worn.Tick(11.25, -1) == WornFace::kPlays && worn.at == 0.5f, "and goes on without it");
        Expect(worn.Tick(12, -1) == WornFace::kRests && b.value == 3 && worn.animation.empty() && !worn.plays && worn.since == WornFace::kNever, "until it is over");
        worn.Play("talk", "other", true);
        Expect(worn.Tick(20, -1) == WornFace::kSoundBegins && worn.at == 0 && worn.waits == 0 && worn.sounds, "it can begin at its 0");
        worn.Play("still", "own", false);
        Expect(!worn.sounds && worn.Tick(30, -1) == WornFace::kSoundBegins && worn.waits == 0, "one that begins there does not wait");
        FaceGroup more;
        more.name = "own";
        worn.actor->mounted.push_back(more);
        Expect(worn.actor->GroupNamed("own") == &worn.actor->mounted.front() && worn.actor->GroupNamed("other") == &worn.actor->groups[0] && !worn.actor->GroupNamed("none"), "animations from a set come first");
    }

    void Bones()
    {
        FaceActor face = With({ Node("a"), Node("b") });
        const Quaternion straight{ 0, 0, 0, 1 };
        const auto now = [&](const FaceBone& bone, float a, float b) {
            face.nodes[0].value = a, face.nodes[1].value = b;
            const FacePose one = PoseOfFaceBone(face, bone, true), other = PoseOfFaceBone(face, bone, false);
            if (!Near(one.turn, other.turn) || !Near(one.place, other.place))
                std::printf("      the two ways are not alike\n"), g_failures++;
            return one;
        };
        FaceBone jaw;
        jaw.rest = { { 1, 2, 3 }, straight }, jaw.back = straight;
        jaw.poses = { { 0, { { 10, 20, 30 }, Turn(0, 0, 1, 90) } }, { 1, { { 1, 0, 0 }, Turn(0, 0, 1, 20) } } };
        const FacePose none = now(jaw, 0, 0), half = now(jaw, 0.5f, 0), both = now(jaw, 1, 1);
        Expect(Near(none.place, { 1, 2, 3 }) && Near(none.turn, straight) && Near(half.place, { 6, 12, 18 }) && Near(half.turn, Turn(0, 0, 1, 45)) && Near(both.place, { 12, 22, 33 }) && Near(both.turn, Turn(0, 0, 1, 110)),
            "a bone goes to its poses as far as their nodes say, and what they add comes together");
        const float x = 0.25f * std::sin(std::numbers::pi_v<float> / 4), w = 0.75f + 0.25f * std::cos(std::numbers::pi_v<float> / 4), size = std::sqrt(x * x + w * w);
        jaw.poses[1].second.turn = Turn(1, 0, 0, 140);
        Expect(Near(now(jaw, 0.25f, 0).turn, { 0, 0, x / size, w / size }) && Near(now(jaw, 0, 0.25f).turn, Turn(1, 0, 0, 35)), "small turns go straight there, wide ones evenly");
        const Quaternion q = Turn(0, 0, 1, 90);
        jaw.poses[0].second.turn = { -q.x, -q.y, -q.z, -q.w };
        const Quaternion there = now(jaw, 0.5f, 0).turn, way = Turn(0, 0, 1, 45);
        Expect(Near(std::fabs(there.x * way.x + there.y * way.y + there.z * way.z + there.w * way.w), 1), "always the shorter way");

        // Any turns, against the same in a plainer way
        std::mt19937 random(7);
        const auto any = [&] { return double(random() % 20001) / 10000 - 1; };
        const auto any_turn = [&] {
            const double x = any(), y = any(), z = any(), w = any(), by = 1 / std::sqrt(x * x + y * y + z * z + w * w);
            return std::array{ x * by, y * by, z * by, w * by };
        };
        const auto times = [](const auto& a, const auto& b) {
            return std::array{ a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0], a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] };
        };
        const auto single = [](const auto& a) { return Quaternion{ float(a[0]), float(a[1]), float(a[2]), float(a[3]) }; };
        bool all = true;
        for (int i = 0; i < 300 && all; i++)
        {
            FaceBone bone;
            auto rest = any_turn(), turn = rest;
            const std::array back{ -rest[0], -rest[1], -rest[2], rest[3] };
            bone.rest.turn = single(rest), bone.back = single(back);
            std::array<double, 2> values{};
            for (uint32_t k = 0; k < 2; k++)
            {
                const auto to = any_turn();
                const double v = values[k] = double(float(std::fabs(any())));
                bone.poses.push_back({ k, { {}, single(to) } });
                double along = 0;
                for (size_t n = 0; n < 4; n++)
                    along += rest[n] * to[n];
                if (along < 0)
                    along = -along, rest = { -rest[0], -rest[1], -rest[2], -rest[3] };
                const double angle = std::acos(along), before = along > 0.55 ? 1 - v : std::sin((1 - v) * angle) / std::sin(angle), after = along > 0.55 ? v : std::sin(v * angle) / std::sin(angle);
                std::array<double, 4> part{};
                for (size_t n = 0; n < 4; n++)
                    part[n] = rest[n] * before + to[n] * after;
                turn = times(turn, times(back, part));
            }
            const double by = 1 / std::sqrt(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]);
            all = Near(now(bone, float(values[0]), float(values[1])).turn, single(std::array{ turn[0] * by, turn[1] * by, turn[2] * by, turn[3] * by }));
        }
        Expect(all, "with any turns, one node after another");

        FaceBone other;
        other.rest.turn = Turn(1, 0, 0, 90), other.back = Back(other.rest.turn);
        const Quaternion pose{ 0.5f, 0.5f, -0.5f, 0.5f };
        other.poses = { { 0, { {}, pose } } };
        Expect(Near(now(other, 0, 0).turn, other.rest.turn) && Near(now(other, 1, 0).turn, pose), "from however it is at rest");
        other.poses.clear(), other.rest.turn = { 0, 0, 0, 2 };
        const bool shorter = Near(now(other, 0, 0).turn, straight);
        other.rest.turn = {};
        Expect(shorter && Near(now(other, 0, 0).turn, straight), "and the turn stays one");
    }
}

int main()
{
    Files(), Curves(), Nodes(), Registers(), Playing(), Bones();
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
