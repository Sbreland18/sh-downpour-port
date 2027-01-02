// The classes that Flash gives to a movie's scripts: MovieClip, Key, Mouse, Stage, Selection, flash.geom, ExternalInterface and others, with what
// Scaleform adds to them as far as this game's movies use it.

#include "playback.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace Native::Flash
{
    namespace
    {
        Clip* ClipOf(const Value& v)
        {
            Clip* const clip = dynamic_cast<Clip*>(v.AsObject());
            return clip && !clip->gone ? clip : nullptr;
        }
        float Real(Call& c, size_t i, float otherwise = 0)
        {
            const double v = c[i].IsUndefined() ? double(otherwise) : c.machine.ToNumber(c[i]);
            return std::isnan(v) ? otherwise : float(v);
        }
        float RealOf(Machine& m, const Value& of, const char16_t* name, float otherwise = 0)
        {
            const double v = m.ToNumber(m.Get(of, name));
            return std::isnan(v) ? otherwise : float(v);
        }
        Color Rgb(uint32_t v, float alpha = 100) { return { uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), uint8_t(std::clamp(alpha, 0.0f, 100.0f) * 2.55f) }; }

        // addListener and its like, of an AsBroadcaster
        void Broadcasts(Playback& play, Object* one)
        {
            Machine& m = play.Scripts();
            one->Put(u"_listeners", m.MakeList(), Property::Hidden);
            m.Method(one, u"removeListener", [](Call& c) -> Value {
                List* const all = dynamic_cast<List*>(c.machine.Get(c.self, u"_listeners").AsObject());
                return all && std::erase_if(all->values, [&](const Value& v) { return Machine::AreSame(v, c[0]); });
            });
            m.Method(one, u"addListener", [](Call& c) -> Value {
                List* const all = dynamic_cast<List*>(c.machine.Get(c.self, u"_listeners").AsObject());
                if (!all)
                    return false;
                std::erase_if(all->values, [&](const Value& v) { return Machine::AreSame(v, c[0]); });
                return all->values.push_back(c[0]), true;
            });
            m.Method(one, u"broadcastMessage", [&play](Call& c) -> Value {
                if (c.self.AsObject() && c.Count())
                    play.Broadcast(c.self.object, c.machine.ToText(c[0]), c.values.subspan(1));
                return {};
            });
        }

        // ---- MovieClip ----

        Sketch& SketchOf(Clip& clip)
        {
            if (!clip.sketch)
                clip.sketch = std::make_unique<Sketch>();
            return *clip.sketch;
        }
        void Draw(Sketch& s, Point to, std::optional<Point> by)
        {
            Edge edge;
            edge.from = s.at, edge.to = to, edge.curved = by.has_value(), edge.by = by ? *by : Point{ (s.at.x + to.x) / 2, (s.at.y + to.y) / 2 };
            edge.right = s.fill, edge.line = s.line;
            s.outline.edges.push_back(edge), s.at = to;
        }
        void Close(Sketch& s)
        {
            if (s.fill && s.at != s.from)
            {
                const int32_t line = std::exchange(s.line, 0);
                Draw(s, s.from, std::nullopt), s.line = line;
            }
        }

        void MakeClips(Playback& play)
        {
            Machine& m = play.Scripts();
            Function* const cls = m.MakeClass(m.global, u"MovieClip", [](Call&) -> Value { return {}; });
            Object* const prototype = play.clip_prototype = m.Get(cls, u"prototype").AsObject();
            const auto method = [&](const char16_t* name, auto code) {
                m.Method(prototype, name, [&play, code](Call& c) -> Value {
                    Clip* const clip = ClipOf(c.self);
                    return clip ? code(play, *clip, c) : Value();
                });
            };
            method(u"play", [](Playback& p, Clip& clip, Call&) -> Value { return p.Play(&clip, true), Value(); });
            method(u"stop", [](Playback& p, Clip& clip, Call&) -> Value { return p.Play(&clip, false), Value(); });
            method(u"gotoAndPlay", [](Playback& p, Clip& clip, Call& c) -> Value { return p.Go(&clip, c[0], true), Value(); });
            method(u"gotoAndStop", [](Playback& p, Clip& clip, Call& c) -> Value { return p.Go(&clip, c[0], false), Value(); });
            method(u"nextFrame", [](Playback& p, Clip& clip, Call&) -> Value { return p.GoTo(clip, clip.frame + 1), p.Play(&clip, false), Value(); });
            method(u"prevFrame", [](Playback& p, Clip& clip, Call&) -> Value { return p.GoTo(clip, clip.frame - 1), p.Play(&clip, false), Value(); });
            method(u"attachMovie", [](Playback& p, Clip& clip, Call& c) -> Value {
                Clip* const made = p.Attach(clip, c.machine.ToText(c[0]), c.machine.ToText(c[1]), c.machine.ToInt(c[2]), c[3].AsObject());
                return made ? Value(made) : Value();
            });
            method(u"createEmptyMovieClip", [](Playback& p, Clip& clip, Call& c) -> Value { return p.MakeClip(clip, c.machine.ToText(c[0]), c.machine.ToInt(c[1])); });
            method(u"createTextField", [](Playback& p, Clip& clip, Call& c) -> Value {
                const float x = Real(c, 2) * kTwips, y = Real(c, 3) * kTwips;
                return p.MakeField(clip, c.machine.ToText(c[0]), c.machine.ToInt(c[1]), { x, y, x + Real(c, 4) * kTwips, y + Real(c, 5) * kTwips });
            });
            method(u"removeMovieClip", [](Playback& p, Clip& clip, Call&) -> Value { return clip.depth >= 0 ? p.Remove(clip) : void(), Value(); });
            method(u"unloadMovie", [](Playback& p, Clip& clip, Call&) -> Value { return p.Unload(clip), Value(); });
            method(u"loadMovie", [](Playback& p, Clip& clip, Call& c) -> Value { return p.Load(clip, c.machine.ToText(c[0])), Value(); });
            method(u"swapDepths", [](Playback& p, Clip& clip, Call& c) -> Value {
                const Item* const other = dynamic_cast<Item*>(c[0].AsObject());
                if (other && other->within != clip.within)
                    return {};
                return p.Swap(clip, other ? other->depth : c.machine.ToInt(c[0])), Value();
            });
            method(u"getDepth", [](Playback&, Clip& clip, Call&) -> Value { return clip.depth; });
            method(u"getNextHighestDepth", [](Playback& p, Clip& clip, Call&) -> Value { return p.NextDepth(clip); });
            method(u"getInstanceAtDepth", [](Playback&, Clip& clip, Call& c) -> Value { Item* const one = clip.At(c.machine.ToInt(c[0])); return one ? Value(one) : Value(); });
            method(u"getBytesLoaded", [](Playback&, Clip& clip, Call&) -> Value { return clip.movie ? double(clip.movie->bytes.size()) : 0.0; });
            method(u"getBytesTotal", [](Playback&, Clip& clip, Call&) -> Value { return clip.movie ? double(clip.movie->bytes.size()) : 0.0; });
            method(u"setMask", [](Playback&, Clip& clip, Call& c) -> Value {
                if (Clip* const before = dynamic_cast<Clip*>(clip.mask))
                    before->mask_of = nullptr;
                clip.mask = ClipOf(c[0]);
                if (Clip* const mask = dynamic_cast<Clip*>(clip.mask))
                    mask->mask_of = &clip;
                return clip.mask != nullptr;
            });
            for (const bool out : { true, false })
                method(out ? u"localToGlobal" : u"globalToLocal", [out](Playback&, Clip& clip, Call& c) -> Value {
                    const Placing to = clip.ToStage();
                    const auto way = out ? std::optional(to) : Inverse(to);
                    if (!c[0].AsObject() || !way)
                        return {};
                    const Point p = (*way)({ RealOf(c.machine, c[0], u"x") * kTwips, RealOf(c.machine, c[0], u"y") * kTwips });
                    return c.machine.Set(c[0], u"x", p.x / kTwips), c.machine.Set(c[0], u"y", p.y / kTwips), Value();
                });
            for (const char16_t* const name : { u"getBounds", u"getRect" })
                method(name, [](Playback&, Clip& clip, Call& c) -> Value {
                    const Item* const in = c[0].AsObject() ? dynamic_cast<Item*>(c[0].object) : &clip;
                    if (!in)
                        return {};
                    const auto back = Inverse(in->ToStage());
                    const Box box = clip.BoundsIn(in == &clip || !back ? Placing() : *back * clip.ToStage());
                    Object* const out = c.machine.MakeObject();
                    const bool none = IsEmpty(box);
                    for (const auto& [side, v] : { std::pair{ u"xMin", box.left }, { u"xMax", box.right }, { u"yMin", box.top }, { u"yMax", box.bottom } })
                        out->Put(side, none ? 6710886.35 : double(v / kTwips)); // as Flash has it for nothing
                    return out;
                });
            method(u"hitTest", [](Playback&, Clip& clip, Call& c) -> Value {
                const Box mine = Transformed(clip.within ? clip.within->ToStage() : Placing(), Transformed(clip.placing, clip.Bounds()));
                if (c.Count() >= 2 && !c[0].AsObject())
                {
                    const float x = Real(c, 0) * kTwips, y = Real(c, 1) * kTwips;
                    if (x < mine.left || x >= mine.right || y < mine.top || y >= mine.bottom)
                        return false;
                    if (!c.machine.ToBool(c[2]))
                        return true;
                    // Whether something in it is there: by the bounds of each part
                    const auto inside = [&](auto&& self, const Clip& at, const Placing& to) -> bool {
                        for (const Item* const one : at.items)
                        {
                            const Placing p = to * one->placing;
                            const auto back = Inverse(p);
                            if (!one->visible || !back)
                                continue;
                            const Point local = (*back)({ x, y });
                            const Clip* const inner = dynamic_cast<const Clip*>(one);
                            const Box box = one->Bounds();
                            if (inner ? self(self, *inner, p) : local.x >= box.left && local.x < box.right && local.y >= box.top && local.y < box.bottom)
                                return true;
                        }
                        return false;
                    };
                    return inside(inside, clip, clip.ToStage());
                }
                const Item* const other = dynamic_cast<Item*>(c[0].AsObject());
                if (!other)
                    return false;
                const Box theirs = Transformed(other->ToStage(), other->Bounds());
                return mine.left < theirs.right && theirs.left < mine.right && mine.top < theirs.bottom && theirs.top < mine.bottom;
            });
            method(u"startDrag", [](Playback& p, Clip& clip, Call& c) -> Value {
                std::optional<Box> within;
                if (c.Count() >= 5)
                    within = Box{ Real(c, 1) * kTwips, Real(c, 2) * kTwips, Real(c, 3) * kTwips, Real(c, 4) * kTwips };
                return p.Drag(&clip, c.machine.ToBool(c[0]), within), Value();
            });
            method(u"stopDrag", [](Playback& p, Clip&, Call&) -> Value { return p.Drag(nullptr, false, std::nullopt), Value(); });

            method(u"clear", [](Playback&, Clip& clip, Call&) -> Value { return clip.sketch.reset(), Value(); });
            method(u"beginFill", [](Playback&, Clip& clip, Call& c) -> Value {
                Sketch& s = SketchOf(clip);
                Close(s);
                Fill fill;
                fill.color = Rgb(uint32_t(c.machine.ToInt(c[0])), Real(c, 1, 100));
                return s.outline.fills.push_back(fill), s.fill = int32_t(s.outline.fills.size()), s.from = s.at, Value();
            });
            method(u"endFill", [](Playback&, Clip& clip, Call&) -> Value { Sketch& s = SketchOf(clip); return Close(s), s.fill = 0, Value(); });
            method(u"lineStyle", [](Playback&, Clip& clip, Call& c) -> Value {
                Sketch& s = SketchOf(clip);
                if (c[0].IsUndefined())
                    return s.line = 0, Value();
                Line line;
                line.width = uint16_t(std::clamp(Real(c, 0), 0.0f, 255.0f) * kTwips), line.color = Rgb(uint32_t(c.machine.ToInt(c[1])), Real(c, 2, 100));
                return s.outline.lines.push_back(line), s.line = int32_t(s.outline.lines.size()), Value();
            });
            method(u"moveTo", [](Playback&, Clip& clip, Call& c) -> Value { Sketch& s = SketchOf(clip); return Close(s), s.at = s.from = { Real(c, 0) * kTwips, Real(c, 1) * kTwips }, Value(); });
            method(u"lineTo", [](Playback&, Clip& clip, Call& c) -> Value { return Draw(SketchOf(clip), { Real(c, 0) * kTwips, Real(c, 1) * kTwips }, std::nullopt), Value(); });
            method(u"curveTo", [](Playback&, Clip& clip, Call& c) -> Value { return Draw(SketchOf(clip), { Real(c, 2) * kTwips, Real(c, 3) * kTwips }, Point{ Real(c, 0) * kTwips, Real(c, 1) * kTwips }), Value(); });

            m.Method(m.Get(m.global, u"Object").AsObject(), u"registerClass", [&play](Call& c) -> Value {
                const std::u16string name = c.machine.ToText(c[0]);
                Function* const made = dynamic_cast<Function*>(c[1].AsObject());
                if (made)
                    play.classes[name] = made;
                else
                    play.classes.erase(name);
                return true;
            });

            Function* const loader = m.MakeClass(m.global, u"MovieClipLoader", [&play](Call& c) -> Value {
                Broadcasts(play, c.self.AsObject());
                if (List* const all = dynamic_cast<List*>(c.machine.Get(c.self, u"_listeners").AsObject()))
                    all->values.push_back(c.self);
                return {};
            });
            Object* const loads = m.Get(loader, u"prototype").AsObject();
            const auto target = [&play](Call& c, size_t i) { return ClipOf(c[i].AsObject() ? c[i] : Value(play.Target(&play.Root(), c.machine.ToText(c[i])))); };
            m.Method(loads, u"loadClip", [&play, target](Call& c) -> Value {
                Clip* const clip = target(c, 1);
                if (!clip)
                    return false;
                Object* const self = c.self.AsObject();
                play.Load(*clip, c.machine.ToText(c[0]));
                const bool there = clip->timeline != nullptr;
                play.Queue(Playback::kFrame, clip, [&play, self, clip, there] {
                    const Value who[] = { clip };
                    if (!there)
                    {
                        const Value why[] = { clip, u"URLNotFound", 0 };
                        return play.Broadcast(self, u"onLoadError", why);
                    }
                    const double size = double(clip->movie->bytes.size());
                    const Value how[] = { clip, size, size };
                    play.Broadcast(self, u"onLoadStart", who), play.Broadcast(self, u"onLoadProgress", how), play.Broadcast(self, u"onLoadComplete", who), play.Broadcast(self, u"onLoadInit", who);
                });
                return true;
            });
            m.Method(loads, u"unloadClip", [&play, target](Call& c) -> Value {
                Clip* const clip = target(c, 0);
                return clip ? (play.Unload(*clip), true) : false;
            });
            m.Method(loads, u"getProgress", [target](Call& c) -> Value {
                const Clip* const clip = target(c, 0);
                Object* const out = c.machine.MakeObject();
                const double size = clip && clip->timeline ? double(clip->movie->bytes.size()) : 0.0;
                return out->Put(u"bytesLoaded", size), out->Put(u"bytesTotal", size), out;
            });

            Function* const color = m.MakeClass(m.global, u"Color", [](Call& c) -> Value { 
                Value of = c[0];
                if (of.IsText())
                    of = c.machine.stage->Child(nullptr, *of.text);
                return c.self.object->Put(u"$target", of, Property::Hidden), Value(); // no script sees it
            });
            Object* const colors = m.Get(color, u"prototype").AsObject();
            const auto item = [](Call& c) { return dynamic_cast<Item*>(c.machine.Get(c.self, u"$target").AsObject()); };
            m.Method(colors, u"setRGB", [item](Call& c) -> Value {
                const uint32_t v = uint32_t(c.machine.ToInt(c[0]));
                if (Item* const one = item(c))
                    for (int32_t i = 0; i < 3; i++)
                        one->tint.by[size_t(i)] = 0, one->tint.plus[size_t(i)] = float(v >> (16 - 8 * i) & 0xFF);
                return {};
            });
            m.Method(colors, u"getRGB", [item](Call& c) -> Value {
                const Item* const one = item(c);
                const auto byte = [&](size_t i) { return uint32_t(int32_t(one->tint.plus[i])) & 0xFF; };
                return one ? Value(double(byte(0) << 16 | byte(1) << 8 | byte(2))) : Value();
            });
            m.Method(colors, u"setTransform", [item](Call& c) -> Value {
                Item* const one = item(c);
                constexpr const char16_t* kBy[] = { u"ra", u"ga", u"ba", u"aa" }, *kPlus[] = { u"rb", u"gb", u"bb", u"ab" };
                for (size_t i = 0; one && i < 4; i++)
                    one->tint.by[i] = RealOf(c.machine, c[0], kBy[i], one->tint.by[i] * 100) * 0.01f, one->tint.plus[i] = RealOf(c.machine, c[0], kPlus[i], one->tint.plus[i]);
                return {};
            });
            m.Method(colors, u"getTransform", [item](Call& c) -> Value {
                const Item* const one = item(c);
                Object* const out = c.machine.MakeObject();
                constexpr const char16_t* kBy[] = { u"ra", u"ga", u"ba", u"aa" }, *kPlus[] = { u"rb", u"gb", u"bb", u"ab" };
                for (const size_t i : { 0, 3, 1, 6, 2, 5, 4, 7 }) // in the order in which the original makes them
                    if (one)
                        out->Put(i < 4 ? kBy[i] : kPlus[i - 4], i < 4 ? one->tint.by[i] * 100 : one->tint.plus[i - 4]);
                return out;
            });
        }

        // ---- flash.geom ----

        void MakeGeometry(Playback& play, Object* flash)
        {
            Machine& m = play.Scripts();
            Object* const geom = m.MakeObject();
            flash->Put(u"geom", geom);
            const auto make = [&](const char16_t* name, std::vector<std::pair<const char16_t*, double>> members) {
                return m.Get(m.MakeClass(geom, name, [members](Call& c) -> Value {
                    // Given in part: a color counts as not given, a matrix takes the rest from the usual one, and of others the rest is undefined
                    for (size_t i = 0; i < members.size(); i++)
                        c.self.object->Put(members[i].first, c.Count() && (members.size() == 8 ? c.Count() >= 8 : members.size() != 6 || i < c.Count()) ? c[i] : Value(members[i].second));
                    return {};
                }), u"prototype").AsObject();
            };
            const auto written = [&](Object* prototype, std::vector<const char16_t*> members) {
                m.Method(prototype, u"toString", [members](Call& c) -> Value {
                    std::u16string text;
                    for (const char16_t* const one : members)
                    {
                        const Value v = c.machine.Get(c.self, one);
                        text += (text.empty() ? u"(" : u", ") + std::u16string(one) + u"=";
                        char six[40]; // what is no whole number, in six digits
                        if (v.kind == Value::Number && std::isfinite(v.number) && v.number != std::trunc(v.number))
                            text.append(six, six + std::snprintf(six, sizeof six, "%g", v.number));
                        else
                            text += c.machine.ToText(v);
                    }
                    return text + u")";
                });
            };
            const auto copy = [&](Object* prototype, const char16_t* name, std::vector<const char16_t*> members) {
                m.Method(prototype, u"clone", [members, path = std::u16string(u"flash.geom.") + name, &play](Call& c) -> Value {
                    std::vector<Value> values;
                    for (const char16_t* const one : members)
                        values.push_back(c.machine.Get(c.self, one));
                    return c.machine.New(play.GetVariable(u"_global." + path), values);
                });
                written(prototype, members);
            };
            // Scripts see what these classes have, in the order in which the original makes it
            const auto show = [](Object* prototype, std::initializer_list<const char16_t*> names) {
                Members anew;
                anew.Hold({ u"__proto__" }), anew.Add(u"constructor") = *prototype->Own(u"constructor");
                for (const char16_t* const name : names)
                    (anew.Add(name) = *prototype->Own(name)).flags = 0;
                prototype->own = std::move(anew);
            };
            const auto number = [](Call& c, const Value& of, const char16_t* name) { return c.machine.ToNumber(c.machine.Get(of, name)); };
            // All of these members are the same as those of another thing of the same class
            const auto equals = [&](const char16_t* name, Object* prototype, std::vector<const char16_t*> members) {
                m.Method(prototype, u"equals", [members, cls = m.Get(geom, name)](Call& c) -> Value {
                    return c.machine.IsA(c[0], cls) && std::all_of(members.begin(), members.end(), [&](const char16_t* one) { return Machine::AreSame(c.machine.Get(c.self, one), c.machine.Get(c[0], one)); });
                });
            };
            Object* const point = make(u"Point", { { u"x", 0 }, { u"y", 0 } });
            equals(u"Point", point, { u"x", u"y" });
            copy(point, u"Point", { u"x", u"y" });
            for (const bool add : { true, false })
                m.Method(point, add ? u"add" : u"subtract", [add, &play](Call& c) -> Value {
                    const double by = add ? 1 : -1;
                    const Value both[] = { c.machine.ToNumber(c.machine.Get(c.self, u"x")) + by * c.machine.ToNumber(c.machine.Get(c[0], u"x")), c.machine.ToNumber(c.machine.Get(c.self, u"y")) + by * c.machine.ToNumber(c.machine.Get(c[0], u"y")) };
                    return c.machine.New(play.GetVariable(u"_global.flash.geom.Point"), both);
                });
            point->Put(u"length", {}, Property::Hidden);
            point->Own(u"length")->getter = m.MakeFunction([](Call& c) -> Value { return std::hypot(c.machine.ToNumber(c.machine.Get(c.self, u"x")), c.machine.ToNumber(c.machine.Get(c.self, u"y"))); });
            m.Method(point, u"offset", [](Call& c) -> Value {
                for (const auto& [name, i] : { std::pair{ u"x", 0 }, { u"y", 1 } })
                    c.machine.Set(c.self, name, c.machine.ToNumber(c.machine.Get(c.self, name)) + c.machine.ToNumber(c[size_t(i)]));
                return {};
            });
            m.Method(point, u"normalize", [](Call& c) -> Value {
                const double x = c.machine.ToNumber(c.machine.Get(c.self, u"x")), y = c.machine.ToNumber(c.machine.Get(c.self, u"y")), length = std::hypot(x, y);
                c.machine.Set(c.self, u"x", x * c.machine.ToNumber(c[0]) / length), c.machine.Set(c.self, u"y", y * c.machine.ToNumber(c[0]) / length);
                return {};
            });
            show(point, { u"clone", u"toString", u"equals", u"length", u"offset", u"add", u"subtract", u"normalize" });
            Object* const point_class = m.Get(geom, u"Point").AsObject();
            m.Method(point_class, u"distance", [](Call& c) -> Value {
                return std::hypot(c.machine.ToNumber(c.machine.Get(c[0], u"x")) - c.machine.ToNumber(c.machine.Get(c[1], u"x")), c.machine.ToNumber(c.machine.Get(c[0], u"y")) - c.machine.ToNumber(c.machine.Get(c[1], u"y")));
            });
            m.Method(point_class, u"interpolate", [&play](Call& c) -> Value {
                const double part = c.machine.ToNumber(c[2]);
                const auto mix = [&](const char16_t* name) { const double b = c.machine.ToNumber(c.machine.Get(c[1], name)); return b + (c.machine.ToNumber(c.machine.Get(c[0], name)) - b) * part; };
                const Value both[] = { mix(u"x"), mix(u"y") };
                return c.machine.New(play.GetVariable(u"_global.flash.geom.Point"), both);
            });
            m.Method(point_class, u"polar", [&play](Call& c) -> Value {
                const double length = c.machine.ToNumber(c[0]), turn = c.machine.ToNumber(c[1]);
                const Value both[] = { length * std::cos(turn), length * std::sin(turn) };
                return c.machine.New(play.GetVariable(u"_global.flash.geom.Point"), both);
            });

            Object* const box = make(u"Rectangle", { { u"x", 0 }, { u"y", 0 }, { u"width", 0 }, { u"height", 0 } });
            copy(box, u"Rectangle", { u"x", u"y", u"width", u"height" });
            for (const auto& [name, from, size] : { std::tuple{ u"right", u"x", u"width" }, { u"bottom", u"y", u"height" } })
            {
                box->Put(name, {}, Property::Hidden);
                box->Own(name)->getter = m.MakeFunction([from, size](Call& c) -> Value { return c.machine.ToNumber(c.machine.Get(c.self, from)) + c.machine.ToNumber(c.machine.Get(c.self, size)); });
                box->Own(name)->setter = m.MakeFunction([from, size](Call& c) -> Value { return c.machine.Set(c.self, size, c.machine.ToNumber(c[0]) - c.machine.ToNumber(c.machine.Get(c.self, from))), Value(); });
            }
            for (const auto& [name, from, size] : { std::tuple{ u"left", u"x", u"width" }, { u"top", u"y", u"height" } })
            {
                box->Put(name, {}, Property::Hidden);
                box->Own(name)->getter = m.MakeFunction([from](Call& c) -> Value { return c.machine.Get(c.self, from); });
                box->Own(name)->setter = m.MakeFunction([from, size](Call& c) -> Value {
                    const double by = c.machine.ToNumber(c[0]) - c.machine.ToNumber(c.machine.Get(c.self, from));
                    return c.machine.Set(c.self, from, c.machine.ToNumber(c[0])), c.machine.Set(c.self, size, c.machine.ToNumber(c.machine.Get(c.self, size)) - by), Value();
                });
            }
            equals(u"Rectangle", box, { u"x", u"y", u"width", u"height" });
            const auto sides = [number](Call& c, const Value& of) { return std::array{ number(c, of, u"x"), number(c, of, u"y"), number(c, of, u"width"), number(c, of, u"height") }; };
            const auto given = [](Call& c, const Value& of, const std::array<double, 4>& to) {
                for (size_t i = 0; const char16_t* const name : { u"x", u"y", u"width", u"height" })
                    c.machine.Set(of, name, to[i++]);
            };
            // The corners and the size, as points
            for (const auto& [name, x, y] : { std::tuple{ u"topLeft", u"left", u"top" }, { u"bottomRight", u"right", u"bottom" }, { u"size", u"width", u"height" } })
            {
                box->Put(name, {}, Property::Hidden);
                box->Own(name)->getter = m.MakeFunction([x, y, &play](Call& c) -> Value {
                    const Value both[] = { c.machine.Get(c.self, x), c.machine.Get(c.self, y) };
                    return c.machine.New(play.GetVariable(u"_global.flash.geom.Point"), both);
                });
                box->Own(name)->setter = m.MakeFunction([x, y](Call& c) -> Value { return c.machine.Set(c.self, x, c.machine.Get(c[0], u"x")), c.machine.Set(c.self, y, c.machine.Get(c[0], u"y")), Value(); });
            }
            m.Method(box, u"containsPoint", [sides, number](Call& c) -> Value {
                const auto [left, top, width, height] = sides(c, c.self);
                const double x = number(c, c[0], u"x"), y = number(c, c[0], u"y");
                return x >= left && x < left + width && y >= top && y < top + height;
            });
            m.Method(box, u"containsRectangle", [sides](Call& c) -> Value {
                const auto a = sides(c, c.self), b = sides(c, c[0]);
                return b[0] >= a[0] && b[1] >= a[1] && b[0] + b[2] <= a[0] + a[2] && b[1] + b[3] <= a[1] + a[3];
            });
            for (const bool common : { true, false })
                m.Method(box, common ? u"intersection" : u"union", [sides, common, &play](Call& c) -> Value {
                    const auto a = sides(c, c.self), b = sides(c, c[0]);
                    std::array<double, 4> to{};
                    for (size_t i = 0; i < 2; i++)
                    {
                        to[i] = common ? std::max(a[i], b[i]) : std::min(a[i], b[i]);
                        to[i + 2] = (common ? std::min(a[i] + a[i + 2], b[i] + b[i + 2]) : std::max(a[i] + a[i + 2], b[i] + b[i + 2])) - to[i];
                    }
                    if (common && (to[2] <= 0 || to[3] <= 0))
                        to = {};
                    const Value all[] = { to[0], to[1], to[2], to[3] };
                    return c.machine.New(play.GetVariable(u"_global.flash.geom.Rectangle"), all);
                });
            for (const bool grows : { true, false })
                for (const bool by_point : { true, false })
                    m.Method(box, grows ? by_point ? u"inflatePoint" : +u"inflate" : by_point ? u"offsetPoint" : +u"offset", [=](Call& c) -> Value {
                        const double x = by_point ? number(c, c[0], u"x") : c.machine.ToNumber(c[0]), y = by_point ? number(c, c[0], u"y") : c.machine.ToNumber(c[1]);
                        const auto [left, top, width, height] = sides(c, c.self);
                        return given(c, c.self, grows ? std::array{ left - x, top - y, width + 2 * x, height + 2 * y } : std::array{ left + x, top + y, width, height }), Value();
                    });
            m.Method(box, u"setEmpty", [given](Call& c) -> Value { return given(c, c.self, {}), Value(); });
            m.Method(box, u"isEmpty", [sides](Call& c) -> Value { const auto a = sides(c, c.self); return a[2] <= 0 || a[3] <= 0; });
            m.Method(box, u"contains", [](Call& c) -> Value {
                const float x = Real(c, 0), y = Real(c, 1), left = RealOf(c.machine, c.self, u"x"), top = RealOf(c.machine, c.self, u"y");
                return x >= left && x < left + RealOf(c.machine, c.self, u"width") && y >= top && y < top + RealOf(c.machine, c.self, u"height");
            });
            m.Method(box, u"intersects", [](Call& c) -> Value {
                const auto side = [&](const Value& of, const char16_t* name) { return RealOf(c.machine, of, name); };
                const float ax = side(c.self, u"x"), ay = side(c.self, u"y"), bx = side(c[0], u"x"), by = side(c[0], u"y");
                return side(c.self, u"width") > 0 && side(c.self, u"height") > 0 && side(c[0], u"width") > 0 && side(c[0], u"height") > 0 && ax < bx + side(c[0], u"width") && bx < ax + side(c.self, u"width") && ay < by + side(c[0], u"height") && by < ay + side(c.self, u"height");
            });

            show(box, { u"equals", u"bottom", u"inflatePoint", u"containsRectangle", u"clone", u"contains", u"intersects", u"offsetPoint", u"size", u"inflate", u"offset", u"setEmpty", u"union", u"intersection", u"left", u"topLeft", u"isEmpty", u"top", u"containsPoint", u"bottomRight", u"toString", u"right" });

            Object* const colors = make(u"ColorTransform", { { u"redMultiplier", 1 }, { u"greenMultiplier", 1 }, { u"blueMultiplier", 1 }, { u"alphaMultiplier", 1 }, { u"redOffset", 0 }, { u"greenOffset", 0 }, { u"blueOffset", 0 }, { u"alphaOffset", 0 } });
            written(colors, { u"redMultiplier", u"greenMultiplier", u"blueMultiplier", u"alphaMultiplier", u"redOffset", u"greenOffset", u"blueOffset", u"alphaOffset" });
            colors->Put(u"rgb", {}, Property::Hidden);
            colors->Own(u"rgb")->getter = m.MakeFunction([](Call& c) -> Value {
                return double(uint32_t(c.machine.ToInt(c.machine.Get(c.self, u"redOffset"))) << 16 | uint32_t(c.machine.ToInt(c.machine.Get(c.self, u"greenOffset"))) << 8 | uint32_t(c.machine.ToInt(c.machine.Get(c.self, u"blueOffset"))));
            });
            colors->Own(u"rgb")->setter = m.MakeFunction([](Call& c) -> Value {
                const uint32_t v = uint32_t(c.machine.ToInt(c[0]));
                for (const char16_t* const name : { u"redMultiplier", u"greenMultiplier", u"blueMultiplier" })
                    c.machine.Set(c.self, name, 0);
                return c.machine.Set(c.self, u"redOffset", v >> 16 & 0xFF), c.machine.Set(c.self, u"greenOffset", v >> 8 & 0xFF), c.machine.Set(c.self, u"blueOffset", v & 0xFF), Value();
            });

            m.Method(colors, u"concat", [number](Call& c) -> Value { // the other one first, then this one
                for (const auto& [by, plus] : { std::pair{ u"redMultiplier", u"redOffset" }, { u"greenMultiplier", u"greenOffset" }, { u"blueMultiplier", u"blueOffset" }, { u"alphaMultiplier", u"alphaOffset" } })
                {
                    const double scale = number(c, c.self, by);
                    c.machine.Set(c.self, plus, number(c, c.self, plus) + scale * number(c, c[0], plus)), c.machine.Set(c.self, by, scale * number(c, c[0], by));
                }
                return {};
            });

            Object* const matrix = make(u"Matrix", { { u"a", 1 }, { u"b", 0 }, { u"c", 0 }, { u"d", 1 }, { u"tx", 0 }, { u"ty", 0 } });
            copy(matrix, u"Matrix", { u"a", u"b", u"c", u"d", u"tx", u"ty" });
            const auto read = [](Machine& machine, const Value& of) { return Placing{ RealOf(machine, of, u"a", 1), RealOf(machine, of, u"b"), RealOf(machine, of, u"c"), RealOf(machine, of, u"d", 1), RealOf(machine, of, u"tx"), RealOf(machine, of, u"ty") }; };
            const auto write = [](Machine& machine, const Value& of, const Placing& p) {
                for (const auto& [name, v] : { std::pair{ u"a", p.a }, { u"b", p.b }, { u"c", p.c }, { u"d", p.d }, { u"tx", p.tx }, { u"ty", p.ty } })
                    machine.Set(of, name, v);
            };
            m.Method(matrix, u"identity", [write](Call& c) -> Value { return write(c.machine, c.self, {}), Value(); });
            m.Method(matrix, u"concat", [read, write](Call& c) -> Value { return write(c.machine, c.self, read(c.machine, c[0]) * read(c.machine, c.self)), Value(); });
            m.Method(matrix, u"invert", [read, write](Call& c) -> Value { return write(c.machine, c.self, Inverse(read(c.machine, c.self)).value_or(Placing())), Value(); });
            m.Method(matrix, u"translate", [read, write](Call& c) -> Value { return c.Count() < 2 ? Value() : (write(c.machine, c.self, Placing{ 1, 0, 0, 1, Real(c, 0), Real(c, 1) } * read(c.machine, c.self)), Value()); });
            m.Method(matrix, u"scale", [read, write](Call& c) -> Value { return c.Count() < 2 ? Value() : (write(c.machine, c.self, Placing{ Real(c, 0), 0, 0, Real(c, 1), 0, 0 } * read(c.machine, c.self)), Value()); });
            for (const bool gradient : { true, false }) // one for a gradient: from a square of 1638.4 into this width and height, its place being the corner
                m.Method(matrix, gradient ? u"createGradientBox" : u"createBox", [write, gradient](Call& c) -> Value {
                    const float x = gradient ? Real(c, 0) / 1638.4f : Real(c, 0), y = gradient ? Real(c, 1) / 1638.4f : Real(c, 1), s = std::sin(Real(c, 2)), k = std::cos(Real(c, 2));
                    return write(c.machine, c.self, Placing{ x * k, y * s, 0 - x * s, y * k, Real(c, 3) + (gradient ? Real(c, 0) / 2 : 0), Real(c, 4) + (gradient ? Real(c, 1) / 2 : 0) }), Value();
                });
            m.Method(matrix, u"rotate", [read, write](Call& c) -> Value {
                const float s = std::sin(Real(c, 0)), k = std::cos(Real(c, 0));
                return write(c.machine, c.self, Placing{ k, s, -s, k, 0, 0 } * read(c.machine, c.self)), Value();
            });
            m.Method(matrix, u"transformPoint", [read, &play](Call& c) -> Value {
                const Point p = read(c.machine, c.self)({ RealOf(c.machine, c[0], u"x"), RealOf(c.machine, c[0], u"y") });
                const Value both[] = { p.x, p.y };
                return c.machine.New(play.GetVariable(u"_global.flash.geom.Point"), both);
            });

            m.Method(matrix, u"deltaTransformPoint", [read, &play](Call& c) -> Value { // without the place
                Placing p = read(c.machine, c.self);
                p.tx = p.ty = 0;
                const Point to = p({ RealOf(c.machine, c[0], u"x"), RealOf(c.machine, c[0], u"y") });
                const Value both[] = { to.x, to.y };
                return c.machine.New(play.GetVariable(u"_global.flash.geom.Point"), both);
            });

            Function* const transform = m.MakeClass(geom, u"Transform", [](Call& c) -> Value {
                if (Transformer* const one = dynamic_cast<Transformer*>(c.self.AsObject()))
                    one->of = dynamic_cast<Item*>(c[0].AsObject());
                return {};
            });
            transform->make = [](Machine& machine) -> Object* { return machine.Make<Transformer>(); };

            Object* const filters = m.MakeObject();
            flash->Put(u"filters", filters);
            const auto filter = [&](const char16_t* name, std::vector<const char16_t*> members) {
                Function* const cls = m.MakeClass(filters, name, [members](Call& c) -> Value {
                    for (size_t i = 0; i < members.size() && i < c.Count(); i++)
                        c.machine.Set(c.self, members[i], c[i]);
                    return {};
                });
                m.Get(cls, u"prototype").AsObject()->Put(u"$kind", name, Property::Hidden);
            };
            filter(u"ColorMatrixFilter", { u"matrix" });
            filter(u"BlurFilter", { u"blurX", u"blurY", u"quality" });
            filter(u"GlowFilter", { u"color", u"alpha", u"blurX", u"blurY", u"strength", u"quality", u"inner", u"knockout" });
            filter(u"DropShadowFilter", { u"distance", u"angle", u"color", u"alpha", u"blurX", u"blurY", u"strength", u"quality", u"inner", u"knockout", u"hideObject" });
        }

        // ---- Key, Mouse, Stage, Selection, System ----

        bool HearsFocus(Machine& m, Item& item)
        {
            if (!item.visible || item.gone)
                return false;
            const Value focus = m.Get(&item, u"focusEnabled"), tab = m.Get(&item, u"tabEnabled");
            if (const Field* const field = dynamic_cast<Field*>(&item))
                return field->input && (tab.IsUndefined() || m.ToBool(tab));
            return m.ToBool(focus) || m.ToBool(tab);
        }

        void MakeInput(Playback& play)
        {
            Machine& m = play.Scripts();
            const auto single = [&](const char16_t* name) {
                Object* const one = m.MakeObject();
                m.global->Put(name, one, Property::Hidden), Broadcasts(play, one);
                return one;
            };
            Object* const key = play.key = single(u"Key");
            for (const auto& [name, code] : { std::pair{ u"ALT", 18 }, { u"BACKSPACE", 8 }, { u"CAPSLOCK", 20 }, { u"CONTROL", 17 }, { u"DELETEKEY", 46 }, { u"DOWN", 40 }, { u"END", 35 }, { u"ENTER", 13 }, { u"ESCAPE", 27 }, { u"HOME", 36 }, { u"INSERT", 45 },
                     { u"LEFT", 37 }, { u"PGDN", 34 }, { u"PGUP", 33 }, { u"RIGHT", 39 }, { u"SHIFT", 16 }, { u"SPACE", 32 }, { u"TAB", 9 }, { u"UP", 38 } })
                key->Put(name, code, Property::Hidden);
            m.Method(key, u"getCode", [&play](Call&) -> Value { return play.last_key; });
            m.Method(key, u"getAscii", [&play](Call&) -> Value { return int32_t(play.last_letter); });
            m.Method(key, u"isDown", [&play](Call& c) -> Value { const int32_t code = c.machine.ToInt(c[0]); return code >= 0 && size_t(code) < play.keys.size() && play.keys[size_t(code)]; });
            m.Method(key, u"isToggled", [](Call&) -> Value { return false; });

            Object* const mouse = play.mouse = single(u"Mouse");
            m.Method(mouse, u"hide", [](Call&) -> Value { return 1; });
            m.Method(mouse, u"show", [](Call&) -> Value { return 0; });
            m.Method(mouse, u"getTopMostEntity", [&play](Call& c) -> Value {
                const bool any = c[0].IsUndefined() || c[0].kind != Value::Bool || c[0].number != 0;
                const Point p = play.MousePlace(play.Root());
                Item* const one = play.Topmost(p.x, p.y, any);
                return one ? Value(one) : Value();
            });

            Object* const stage = play.stage_object = single(u"Stage");
            const auto shown = [&](const char16_t* name, auto get) { stage->Put(name, {}, 0), stage->Own(name)->getter = m.MakeFunction([&play, get](Call& c) -> Value { return get(play, c.machine); }); };
            const auto box = [](Playback& p, Machine& machine, const Box& b) {
                const Value sides[] = { b.left, b.top, b.right - b.left, b.bottom - b.top };
                return machine.New(p.GetVariable(u"_global.flash.geom.Rectangle"), sides);
            };
            shown(u"width", [](Playback& p, Machine&) -> Value { const Box& b = p.Main()->bounds; return (b.right - b.left) / kTwips; });
            shown(u"height", [](Playback& p, Machine&) -> Value { const Box& b = p.Main()->bounds; return (b.bottom - b.top) / kTwips; });
            shown(u"originalRect", [box](Playback& p, Machine& machine) -> Value { const Box& b = p.Main()->bounds; return box(p, machine, { b.left / kTwips, b.top / kTwips, b.right / kTwips, b.bottom / kTwips }); });
            shown(u"visibleRect", [box](Playback& p, Machine& machine) -> Value { return box(p, machine, p.Visible()); });
            shown(u"safeRect", [box](Playback& p, Machine& machine) -> Value { return box(p, machine, p.safe.value_or(p.Visible())); });
            stage->Put(u"scaleMode", u"showAll"), stage->Put(u"align", u"");
            const auto fits = [&](const char16_t* name, auto set) {
                Property& one = *stage->Own(name);
                const auto kept = std::make_shared<Value>(one.value);
                one.getter = m.MakeFunction([kept](Call&) -> Value { return *kept; });
                one.setter = m.MakeFunction([&play, kept, set](Call& c) -> Value { const std::u16string v = c.machine.ToText(c[0]); return *kept = v, set(play, v), Value(); });
            };
            fits(u"scaleMode", [](Playback& p, const std::u16string& v) { p.SetFit(v == u"noScale" ? Playback::Fit::None : v == u"exactFit" ? Playback::Fit::ExactFit : v == u"noBorder" ? Playback::Fit::NoBorder : Playback::Fit::ShowAll); });
            fits(u"align", [](Playback&, const std::u16string&) {});

            Object* const system = m.MakeObject();
            Object* const can = m.MakeObject();
            m.global->Put(u"System", system, Property::Hidden), system->Put(u"capabilities", can);
            for (const auto& [name, v] : std::initializer_list<std::pair<const char16_t*, Value>>{ { u"os", u"Xbox 360" }, { u"version", u"WIN 10,0,2,54" }, { u"language", u"en" }, { u"numControllers", 1 }, { u"screenResolutionX", 1280 }, { u"screenResolutionY", 720 } })
                can->Put(name, v);
        }

        void MakeSelection(Playback& play)
        {
            Machine& m = play.Scripts();
            Object* const selection = play.selection = m.MakeObject();
            m.global->Put(u"Selection", selection, Property::Hidden), Broadcasts(play, selection);
            const auto controller = [](Call& c, size_t i) { return uint8_t(std::clamp(c[i].IsUndefined() ? 0 : c.machine.ToInt(c[i]), 0, 3)); };
            m.Method(selection, u"getFocus", [&play, controller](Call& c) -> Value {
                Item* const one = play.Focus(controller(c, 0));
                return one ? Value(play.PathOf(one)) : Value::Nothing();
            });
            m.Method(selection, u"setFocus", [&play, controller](Call& c) -> Value {
                Item* const item = c[0].AsObject() ? dynamic_cast<Item*>(c[0].object) : c[0].IsText() ? dynamic_cast<Item*>(play.Target(&play.Root(), *c[0].text)) : nullptr;
                return play.SetFocus(item, controller(c, 1)), true;
            });
            m.Method(selection, u"getControllerFocusGroup", [](Call&) -> Value { return 0; });
            m.Method(selection, u"getControllerMaskByFocusGroup", [](Call& c) -> Value { return c.machine.ToInt(c[0]) == 0 ? 1 : 0; });
            m.Method(selection, u"setControllerFocusGroup", [](Call&) -> Value { return true; });
            m.Method(selection, u"numFocusGroups", [](Call&) -> Value { return 1; });
            const auto field = [&play, controller](Call& c, size_t i) { return dynamic_cast<Field*>(play.Focus(controller(c, i))); };
            m.Method(selection, u"getCaretIndex", [field](Call& c) -> Value { const Field* const one = field(c, 0); return one && one->selectable ? double(one->caret) : -1.0; });
            m.Method(selection, u"getBeginIndex", [field](Call& c) -> Value { const Field* const one = field(c, 0); return one ? double(std::min(one->caret, one->selected_from)) : -1.0; });
            m.Method(selection, u"getEndIndex", [field](Call& c) -> Value { const Field* const one = field(c, 0); return one ? double(std::max(one->caret, one->selected_from)) : -1.0; });
            m.Method(selection, u"setSelection", [field](Call& c) -> Value {
                if (Field* const one = field(c, 2); one && one->selectable)
                {
                    const int32_t length = int32_t(one->Text().size());
                    one->selected_from = size_t(std::clamp(c.machine.ToInt(c[0]), 0, length)), one->caret = size_t(std::clamp(c.machine.ToInt(c[1]), 0, length));
                }
                return {};
            });
            // The next thing in a direction: findFocus(way, within, around, from, also those with focusEnabled, controller)
            m.Method(selection, u"findFocus", [&play, controller](Call& c) -> Value {
                const std::u16string way = c.machine.ToText(c[0]);
                Clip* const within = dynamic_cast<Clip*>(c[1].AsObject());
                Item* const from = c[3].AsObject() ? dynamic_cast<Item*>(c[3].object) : play.Focus(controller(c, 5));
                const bool around = c.machine.ToBool(c[2]);
                std::vector<Item*> all;
                const auto collect = [&](auto&& self, Clip& clip) -> void {
                    for (Item* const one : clip.items)
                    {
                        if (HearsFocus(c.machine, *one))
                            all.push_back(one);
                        else if (Clip* const inner = dynamic_cast<Clip*>(one); inner && inner->visible && (c.machine.Get(inner, u"tabChildren").IsUndefined() || c.machine.ToBool(c.machine.Get(inner, u"tabChildren"))))
                            self(self, *inner);
                    }
                };
                collect(collect, within ? *within : play.Root());
                if (all.empty())
                    return Value::Nothing();
                const auto middle = [](const Item& one) { const Box b = Transformed(one.ToStage(), one.Bounds()); return Point{ (b.left + b.right) / 2, (b.top + b.bottom) / 2 }; };
                if (way == u"tab" || way == u"shifttab")
                {
                    std::stable_sort(all.begin(), all.end(), [&](const Item* a, const Item* b) { const Point p = middle(*a), q = middle(*b); return p.y != q.y ? p.y < q.y : p.x < q.x; });
                    const auto at = std::find(all.begin(), all.end(), from);
                    const std::ptrdiff_t count = std::ptrdiff_t(all.size()), i = at == all.end() ? -1 : at - all.begin(), next = way == u"tab" ? i + 1 : at == all.end() ? count - 1 : i - 1;
                    if (next < 0 || next >= count)
                        return around ? Value(all[size_t((next + count) % count)]) : Value::Nothing();
                    return all[size_t(next)];
                }
                const Point along = way == u"up" ? Point{ 0, -1 } : way == u"down" ? Point{ 0, 1 } : way == u"left" ? Point{ -1, 0 } : Point{ 1, 0 };
                const Point start = from ? middle(*from) : Point();
                Item* best = nullptr;
                float least = 0;
                for (const bool behind : { false, true })
                {
                    for (Item* const one : all)
                    {
                        if (one == from)
                            continue;
                        const Point p = middle(*one);
                        const float forward = (p.x - start.x) * along.x + (p.y - start.y) * along.y, beside = std::fabs((p.x - start.x) * along.y) + std::fabs((p.y - start.y) * along.x);
                        if (behind ? forward >= 0 : forward <= 0)
                            continue;
                        const float cost = (behind ? forward : forward) + 2 * beside;
                        if (!best || cost < least)
                            best = one, least = cost;
                    }
                    if (best || !around)
                        break;
                }
                return best ? Value(best) : Value::Nothing();
            });
        }

        void MakeOutside(Playback& play, Object* flash)
        {
            Machine& m = play.Scripts();
            Object* const external = m.MakeObject();
            flash->Put(u"external", external);
            Function* const cls = m.MakeClass(external, u"ExternalInterface", [](Call&) -> Value { return {}; });
            cls->Put(u"available", true);
            m.Method(cls, u"call", [&play](Call& c) -> Value {
                if (!play.Outside().call || !c.Count())
                    return {};
                return play.Outside().call(play, c.machine.ToText(c[0]), c.values.subspan(1));
            });
            m.Method(cls, u"addCallback", [&play](Call& c) -> Value {
                if (!dynamic_cast<Function*>(c[2].AsObject()))
                    return false;
                play.Offer(c.machine.ToText(c[0]), c[1], c[2]);
                return true;
            });

            for (const bool once : { false, true })
                m.Method(m.global, once ? u"setTimeout" : u"setInterval", [&play, once](Call& c) -> Value {
                    // (function, time, …) or (object, "method", time, …)
                    const bool of_object = !dynamic_cast<Function*>(c[0].AsObject());
                    const size_t time = of_object ? 2 : 1;
                    if (!c[0].AsObject() || c.Count() <= time)
                        return {};
                    std::vector<Value> values(c.values.begin() + std::ptrdiff_t(time) + 1, c.values.end());
                    return play.SetTimer(of_object ? Value() : c[0], of_object ? c[0] : Value(), of_object ? c.machine.ToText(c[1]) : std::u16string(), c.machine.ToNumber(c[time]), std::move(values), once);
                });
            for (const char16_t* const name : { u"clearInterval", u"clearTimeout" })
                m.Method(m.global, name, [&play](Call& c) -> Value { return play.StopTimer(c.machine.ToInt(c[0])), Value(); });
            m.global->Put(u"updateAfterEvent", m.MakeFunction([](Call&) -> Value { return {}; }), Property::Hidden);
            m.Method(m.global, u"trace", [](Call& c) -> Value { return c.machine.trace ? c.machine.trace(c.machine.ToText(c[0])) : void(), Value(); });

            Object* const broadcaster = m.MakeObject();
            m.global->Put(u"AsBroadcaster", broadcaster, Property::Hidden);
            m.Method(broadcaster, u"initialize", [&play](Call& c) -> Value { return c[0].AsObject() ? Broadcasts(play, c[0].object) : void(), Value(); });
        }
    }

    void Transformer::Mark(Marker& marker) { Object::Mark(marker), marker(of); }

    bool Transformer::GetSpecial(Machine& m, const std::u16string& name, Value& out)
    {
        if (!of)
            return false;
        const auto make = [&](const char16_t* cls, std::span<const Value> values) { return m.New(m.Get(m.Get(m.Get(m.global, u"flash"), u"geom"), cls), values); };
        const auto matrix = [&](const Placing& p) {
            const Value v[] = { p.a, p.b, p.c, p.d, p.tx / kTwips, p.ty / kTwips };
            return make(u"Matrix", v);
        };
        if (name == u"matrix")
            return out = matrix(of->placing), true;
        if (name == u"concatenatedMatrix")
            return out = matrix(of->ToStage()), true;
        if (name == u"colorTransform" || name == u"concatenatedColorTransform")
        {
            const Tint& t = of->tint;
            const Value v[] = { t.by[0], t.by[1], t.by[2], t.by[3], t.plus[0], t.plus[1], t.plus[2], t.plus[3] };
            return out = make(u"ColorTransform", v), true;
        }
        if (name == u"pixelBounds")
        {
            const Box b = Transformed(of->ToStage(), of->Bounds());
            const Value v[] = { b.left / kTwips, b.top / kTwips, (b.right - b.left) / kTwips, (b.bottom - b.top) / kTwips };
            return out = make(u"Rectangle", v), true;
        }
        return false;
    }
    bool Transformer::SetSpecial(Machine& m, const std::u16string& name, const Value& v)
    {
        if (!of || !v.AsObject())
            return false;
        if (name == u"matrix")
        {
            of->SetPlacing({ RealOf(m, v, u"a", 1), RealOf(m, v, u"b"), RealOf(m, v, u"c"), RealOf(m, v, u"d", 1), RealOf(m, v, u"tx") * kTwips, RealOf(m, v, u"ty") * kTwips });
            return of->by_script = true;
        }
        if (name == u"colorTransform")
        {
            constexpr const char16_t* kBy[] = { u"redMultiplier", u"greenMultiplier", u"blueMultiplier", u"alphaMultiplier" }, *kPlus[] = { u"redOffset", u"greenOffset", u"blueOffset", u"alphaOffset" };
            for (size_t i = 0; i < 4; i++)
                of->tint.by[i] = RealOf(m, v, kBy[i], 1), of->tint.plus[i] = RealOf(m, v, kPlus[i]);
            return of->by_script = true;
        }
        return false;
    }

    void Playback::MakeClasses()
    {
        Object* const flash = m_machine.MakeObject();
        m_machine.global->Put(u"flash", flash, Property::Hidden);
        MakeClips(*this), MakeGeometry(*this, flash), MakeInput(*this), MakeSelection(*this), MakeOutside(*this, flash);
    }
}
