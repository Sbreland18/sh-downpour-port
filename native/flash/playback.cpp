#include "playback.h"

#include "machine.h"
#include "scalar_math.h"

#include <algorithm>
#include <ranges>
#include <cmath>
#include <numbers>
#include <utility>

namespace Native::Flash
{
    namespace
    {
        constexpr int32_t kTimeline = -16384; // where the depths of a file begin
        constexpr double kRadians = 0.017453292519943295, kPixels = 0.05; // of a degree, and of a twip
        constexpr float kNoSize = 1e-4f;
        int32_t Whole(double x) { return !(x > -2147483648.0) ? INT32_MIN : x >= 2147483647.0 ? INT32_MAX : int32_t(x); } // fctiwz
        int32_t Rounded(double x) { return Whole(x > 0 ? x + 0.5 : x - 0.5); }

        enum ClipEvent : uint32_t
        {
            kLoad = 1, kEnterFrame = 2, kUnload = 4, kMouseMove = 8, kMouseDown = 0x10, kMouseUp = 0x20, kKeyDown = 0x40, kKeyUp = 0x80, kData = 0x100, kInitialize = 0x200, kPress = 0x400, kRelease = 0x800,
            kReleaseOutside = 0x1000, kRollOver = 0x2000, kRollOut = 0x4000, kDragOver = 0x8000, kDragOut = 0x10000, kKeyPress = 0x20000, kConstructEvent = 0x40000,
        };
        const std::pair<const char16_t*, uint32_t> kEvents[] = { { u"onLoad", kLoad }, { u"onEnterFrame", kEnterFrame }, { u"onUnload", kUnload }, { u"onMouseMove", kMouseMove }, { u"onMouseDown", kMouseDown },
            { u"onMouseUp", kMouseUp }, { u"onKeyDown", kKeyDown }, { u"onKeyUp", kKeyUp }, { u"onData", kData }, { u"onInitialize", kInitialize }, { u"onPress", kPress }, { u"onRelease", kRelease },
            { u"onReleaseOutside", kReleaseOutside }, { u"onRollOver", kRollOver }, { u"onRollOut", kRollOut }, { u"onDragOver", kDragOver }, { u"onDragOut", kDragOut }, { u"onConstruct", kConstructEvent } };

        const char16_t* const kProperties[] = { u"_x", u"_y", u"_xscale", u"_yscale", u"_currentframe", u"_totalframes", u"_alpha", u"_visible", u"_width", u"_height", u"_rotation", u"_target", u"_framesloaded", u"_name",
            u"_droptarget", u"_url", u"_highquality", u"_focusrect", u"_soundbuftime", u"_quality", u"_xmouse", u"_ymouse" };
        enum PropertyIndex { kX, kY, kScaleX, kScaleY, kCurrentFrame, kTotalFrames, kAlpha, kVisible, kWidth, kHeight, kRotation, kTarget, kFramesLoaded, kName, kDropTarget, kUrl, kHighQuality, kFocusRect, kSoundTime, kQuality, kMouseX, kMouseY };
        int32_t PropertyNamed(const std::u16string& name)
        {
            if (name.size() < 2 || name[0] != u'_')
                return -1;
            std::u16string small = name; // large letters are as good
            for (char16_t& c : small)
                c = c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c;
            for (int32_t i = 0; const char16_t* one : kProperties)
            {
                if (small == one)
                    return i;
                i++;
            }
            return -1;
        }
    }

    // ---- Places ----

    bool IsEmpty(const Box& box) { return !(box.right > box.left) && !(box.bottom > box.top); }
    Box Joined(const Box& a, const Box& b)
    {
        if (IsEmpty(a))
            return b;
        if (IsEmpty(b))
            return a;
        return { std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom) };
    }
    Box Transformed(const Placing& p, const Box& box)
    {
        if (IsEmpty(box))
            return {};
        // 82E7FE70, each rounded where the original rounds
        const float x0 = MulAdd(p.a, box.left, p.c * box.top) + p.tx, x1 = MulAdd(p.a, box.right, p.c * box.top) + p.tx, x2 = MulAdd(p.c, box.bottom, p.a * box.right) + p.tx, x3 = MulAdd(p.c, box.bottom, p.a * box.left) + p.tx;
        const float y0 = MulAdd(p.b, box.left, p.d * box.top) + p.ty, y1 = MulAdd(p.b, box.right, p.d * box.top) + p.ty, y2 = MulAdd(p.d, box.bottom, p.b * box.right) + p.ty, y3 = MulAdd(p.d, box.bottom, p.b * box.left) + p.ty;
        const Point corners[] = { { x0, y0 }, { x1, y1 }, { x2, y2 }, { x3, y3 } };
        Box out{ corners[0].x, corners[0].y, corners[0].x, corners[0].y };
        for (const Point& one : corners)
            out = { std::min(out.left, one.x), std::min(out.top, one.y), std::max(out.right, one.x), std::max(out.bottom, one.y) };
        return out;
    }
    std::optional<Placing> Inverse(const Placing& p)
    {
        const float det = MulAdd(p.a, p.d, -(p.c * p.b)); // 82E7F9F8
        if (det == 0)
            return std::nullopt;
        const float by = 1.0f / det;
        Placing out{ p.d * by, -(p.b * by), -(p.c * by), p.a * by, 0, 0 };
        out.tx = -MulAdd(p.tx, out.a, p.ty * out.c), out.ty = -MulAdd(p.ty, out.d, p.tx * out.b);
        return out;
    }

    void Item::Mark(Marker& marker) { Object::Mark(marker), marker(within); }
    Placing Item::ToStage() const
    {
        Placing all = placing;
        for (const Clip* at = within; at; at = at->within)
            all = at->placing * all;
        return all;
    }
    void Item::SetPlacing(const Placing& p)
    {
        placing = p, x = WholeNumber(p.tx), y = WholeNumber(p.ty); // 82E9BB68
        if (!by_script)
            first = p;
        const Placing before = std::exchange(first, p);
        const std::array<double, 2> scales = FirstScales();
        first = before;
        scale_x = scales[0] * 100, scale_y = scales[1] * 100, turn = Atan2(p.b, p.a) * 0.3183098861837907 * 180.0;
    }
    std::array<double, 2> Item::FirstScales() const
    {
        const auto length = [](float a, float b) { return std::sqrt(double(a) * double(a) + double(b) * double(b)); };
        return { length(first.a, first.b), length(first.c, first.d) };
    }
    void Item::Rebuild(double across, double down)
    {
        by_script = true;
        placing.a = first.a, placing.b = first.b, placing.c = first.c, placing.d = first.d;
        const float wide = float(across), high = float(down), by = float(turn * kRadians - Atan2(first.b, first.a));
        if (!(std::fabs(wide) > kNoSize) || !(std::fabs(high) > kNoSize)) // what is squeezed to nothing has its first size instead
            return;
        const float turned = float(Cos(by)), up = float(Sin(by));
        const Placing now{ MulAdd(first.a, turned, -(first.b * up)) * wide, MulAdd(first.a, up, first.b * turned) * wide, MulAdd(first.c, turned, -(first.d * up)) * high, MulAdd(first.c, up, first.d * turned) * high, placing.tx, placing.ty };
        if (std::isfinite(now.a) && std::isfinite(now.b) && std::isfinite(now.c) && std::isfinite(now.d))
            placing = now;
    }

    Box Item::BoundsIn(const Placing& to) const { return Transformed(to, Bounds()); }
    Box Drawing::BoundsIn(const Placing& to) const
    {
        const Shape* const shape = std::get_if<Shape>(origin.Get());
        if (!shape || (to.b == 0 && to.c == 0) || shape->outline.edges.empty())
            return Transformed(to, Bounds());
        // Turned: around the lines and curves themselves, not around the corners of the box
        Box all{ 1e30f, 1e30f, -1e30f, -1e30f };
        for (const Edge& edge : shape->outline.edges)
        {
            const float wide = edge.line > 0 && size_t(edge.line) <= shape->outline.lines.size() ? float(shape->outline.lines[size_t(edge.line) - 1].width) / 2 : 0;
            const Point a = to(edge.from), b = to(edge.by), c = to(edge.to);
            const auto take = [&](float from, float by, float end, float& least, float& most) {
                least = std::min({ least, from - wide, end - wide }), most = std::max({ most, from + wide, end + wide });
                if (const float bend = from - 2 * by + end, at = bend != 0 ? (from - by) / bend : 0; edge.curved && at > 0 && at < 1)
                {
                    const float top = (1 - at) * (1 - at) * from + 2 * at * (1 - at) * by + at * at * end;
                    least = std::min(least, top - wide), most = std::max(most, top + wide);
                }
            };
            take(a.x, b.x, c.x, all.left, all.right), take(a.y, b.y, c.y, all.top, all.bottom);
        }
        return all;
    }
    Box Drawing::Bounds() const
    {
        const Character* const what = origin.Get();
        if (!what)
            return {};
        if (const Shape* const shape = std::get_if<Shape>(what))
            return shape->bounds;
        if (const Morph* const morph = std::get_if<Morph>(what))
        {
            const float part = float(ratio) / 65535.0f;
            const auto mix = [&](float a, float b) { return a + (b - a) * part; };
            const Box &a = morph->from_bounds, &b = morph->to_bounds;
            return { mix(a.left, b.left), mix(a.top, b.top), mix(a.right, b.right), mix(a.bottom, b.bottom) };
        }
        if (const FixedText* const text = std::get_if<FixedText>(what))
            return text->bounds;
        return {};
    }

    void Clip::Mark(Marker& marker)
    {
        Item::Mark(marker);
        for (Item* const one : items)
            marker(one);
        marker(mask), marker(mask_of);
    }
    Box Clip::BoundsIn(const Placing& to) const
    {
        Box all;
        for (const Item* const one : items)
        {
            const Placing p = to * one->placing;
            all = Joined(all, one->BoundsIn(p));
        }
        if (sketch)
            for (const Edge& edge : sketch->outline.edges)
                for (const Point p : { to(edge.from), to(edge.by), to(edge.to) })
                    all = Joined(all, { p.x, p.y, p.x + 0.001f, p.y + 0.001f });
        return all;
    }
    Box Clip::Bounds() const { return BoundsIn({}); }
    Item* Clip::Named(const std::u16string& what) const
    {
        for (Item* const one : items)
            if (one->name == what && !what.empty())
                return one;
        return nullptr;
    }
    Item* Clip::At(int32_t where) const
    {
        const auto one = std::lower_bound(items.begin(), items.end(), where, [](const Item* a, int32_t b) { return a->depth < b; });
        return one != items.end() && (*one)->depth == where ? *one : nullptr;
    }

    // ---- What scripts see of a clip ----

    bool Clip::GetSpecial(Machine& m, const std::u16string& what, Value& out)
    {
        if (!what.empty() && what[0] == u'_')
        {
            if (const int32_t i = PropertyNamed(what); i >= 0)
                return i != kFocusRect ? (out = play.GetProperty(this, i), true) : Own(what) ? false : (out = Value::Nothing(), true);
            if (what == u"_parent")
                return out = within ? Value(within) : Value(), true;
            if (what == u"_root")
                return out = play.Root(this), true;
            if (what == u"_global")
                return out = m.global, true;
            if (what == u"_level0")
                return out = play.Level(0), true;
            if (what == u"_lockroot")
                return out = lock_root, true;
        }
        if (what == u"transform")
        {
            Transformer* const one = m.Make<Transformer>();
            one->parent = m.PrototypeOf(u"flash.geom.Transform"), one->of = this;
            return out = one, true;
        }
        if (Own(what))
            return false;
        if (Item* const one = Named(what); one && !dynamic_cast<Drawing*>(one))
            return out = one, true;
        return false;
    }
    bool Clip::SetSpecial(Machine& m, const std::u16string& what, const Value& v)
    {
        if (!what.empty() && what[0] == u'_')
        {
            if (const int32_t i = PropertyNamed(what); i >= 0 && i != kFocusRect)
                return play.SetProperty(this, i, v), true;
            if (what == u"_lockroot")
                return lock_root = m.ToBool(v), true;
        }
        if (what == u"transform")
        {
            const auto set = [&](const char16_t* name) { Transformer one; one.of = this, one.SetSpecial(m, name, m.Get(v, name)); };
            return set(u"matrix"), set(u"colorTransform"), true;
        }
        if (what == u"scale9Grid")
        {
            const auto twips = [&](const char16_t* name) { return float(m.ToNumber(m.Get(v, name)) * kTwips); };
            if (!v.AsObject())
                grid.reset();
            else
                grid = Box{ twips(u"x"), twips(u"y"), twips(u"x") + twips(u"width"), twips(u"y") + twips(u"height") };
            return false; // kept too
        }
        return false;
    }
    void Clip::NamesOf(Machine&, std::vector<std::u16string>& out)
    {
        for (size_t i = items.size(); i-- > 0;)
            if (!items[i]->name.empty() && !dynamic_cast<Drawing*>(items[i]))
                out.push_back(items[i]->name);
    }

    Value Playback::GetProperty(Object* object, int32_t index)
    {
        Item* const item = dynamic_cast<Item*>(object);
        if (!item)
            return {};
        const Clip* const clip = dynamic_cast<Clip*>(item);
        Field* const field = dynamic_cast<Field*>(item);
        const auto size = [&] { return item->BoundsIn(item->placing); };
        switch (index)
        {
        case kX:
        case kY:
        {
            if (!field)
                return (index == kX ? item->x : item->y) * kPixels;
            const Box b = field->Bounds(); // 82F2F4D0: the corner of its room, but where it was asked to be as long as that is known
            const Placing& p = item->placing;
            const auto at = [&](float a, float c, float t) { return Rounded(double(b.left) * a + double(b.top) * c + t); };
            if (!field->known)
                field->known = { at(p.a, p.c, p.tx), at(p.b, p.d, p.ty) };
            return (*field->known)[index == kY] * kPixels;
        }
        case kScaleX: return item->scale_x;
        case kScaleY: return item->scale_y;
        case kCurrentFrame: return clip ? Value(std::max(clip->frame, 0) + 1) : Value();
        case kTotalFrames:
        case kFramesLoaded: return clip ? Value(int32_t(clip->timeline ? std::max<size_t>(clip->timeline->frames.size(), 1) : 1)) : Value();
        case kAlpha: return item->tint.by[3] * 100;
        case kVisible: return item->visible;
        case kWidth: { const Box b = size(); return std::floor(b.right - b.left) * kPixels; } // in whole twips, which matters to what scripts round up
        case kHeight: { const Box b = size(); return std::floor(b.bottom - b.top) * kPixels; }
        case kRotation: return item->turn;
        case kTarget:
        {
            std::u16string path;
            for (const Item* at = item; at->within; at = at->within)
                path = u"/" + at->name + path;
            return path.empty() ? std::u16string(u"/") : path;
        }
        case kName: return item->name;
        case kDropTarget: return u"";
        case kUrl: return u"";
        case kHighQuality: return true;
        case kSoundTime: return 0;
        case kQuality: return u"HIGH";
        case kMouseX: return MousePlace(*item).x;
        case kMouseY: return MousePlace(*item).y;
        default: return {};
        }
    }

    void Playback::SetProperty(Object* object, int32_t index, const Value& v)
    {
        Item* const item = dynamic_cast<Item*>(object);
        if (!item || v.IsUndefined())
            return;
        Field* const field = dynamic_cast<Field*>(item);
        if (index == kName)
        {
            item->name = m_machine.ToText(v);
            return;
        }
        if (index == kVisible)
        {
            item->visible = m_machine.ToBool(v);
            return;
        }
        const double number = m_machine.ToNumber(v);
        if (std::isnan(number))
            return;
        const std::array<double, 2> scales = item->FirstScales();
        const auto part = [&](double scale, double first) { return scale / (first * 100); };
        if (field && (index == kScaleX || index == kScaleY || index == kWidth || index == kHeight || index == kRotation))
            field->known.reset(); // function 352, 82F2D920
        switch (index)
        {
        case kX: // 82EA15F0, and of a field 82F2E178
        case kY:
        {
            const bool across = index == kX;
            double to = std::isinf(number) ? 0 : number;
            if (field)
            {
                const float wanted = float(to * kTwips);
                const Placing back = Inverse(item->placing).value_or(Placing{ 1, 0, 0, 1, -item->placing.tx, -item->placing.ty });
                const Box room = field->Bounds();
                Point p = back({ across ? wanted : 0, wanted });
                (across ? p.x : p.y) -= across ? room.left : room.top;
                p = item->placing(p);
                to = (across ? p.x : p.y) * 0.05f; // rounded, so that it may end up one twip away from what is asked for
            }
            const int32_t twips = Whole(std::floor(to * kTwips));
            (across ? item->x : item->y) = twips, (across ? item->placing.tx : item->placing.ty) = float(twips), item->by_script = true;
            if (field && field->known)
                (*field->known)[!across] = Rounded(number * kTwips);
            break;
        }
        case kScaleX:
        case kScaleY:
        {
            if (std::isinf(number))
                break;
            const bool across = index == kScaleX;
            const double first = scales[!across];
            (across ? item->scale_x : item->scale_y) = number;
            const double by = first == 0 || number > 1e16 ? 0 : part(number, first);
            across ? item->Rebuild(by, part(item->scale_y, scales[1])) : item->Rebuild(part(item->scale_x, scales[0]), by);
            break;
        }
        case kAlpha: item->tint.by[3] = float(number / 100), item->by_script = true; break;
        case kRotation:
        {
            const double turn = std::fmod(number, 360.0);
            item->turn = turn > 180 ? turn - 360 : turn < -180 ? turn + 360 : turn;
            item->Rebuild(part(item->scale_x, scales[0]), part(item->scale_y, scales[1]));
            break;
        }
        case kWidth:
        case kHeight:
        {
            const bool across = index == kWidth;
            if (field) // more room, not larger letters
            {
                const float &from = across ? field->box.left : field->box.top;
                (across ? field->box.right : field->box.bottom) = float(number * kTwips) + from, field->Changed();
                break;
            }
            // As large as it is with its first scales, turned as it is now
            const float turn = float(item->turn * kRadians - Atan2(item->first.b, item->first.a)), turned = float(Cos(turn)), up = float(Sin(turn));
            Placing whole = item->first;
            whole.tx = item->placing.tx, whole.ty = item->placing.ty;
            const Box now = item->BoundsIn(Placing{ turned, up, -up, turned, 0, 0 } * whole);
            const float before = across ? now.right - now.left : now.bottom - now.top;
            const double first = scales[!across], by = std::fabs(before) > 1e-6f ? float((std::isinf(number) ? 0 : number) * kTwips) / before : 0.0f;
            double& scale = across ? item->scale_x : item->scale_y;
            scale = by * first * 100;
            const double own = first == 0 ? 0 : std::fabs(part(scale, first));
            across ? item->Rebuild(own, std::fabs(part(item->scale_y, scales[1]))) : item->Rebuild(std::fabs(part(item->scale_x, scales[0])), own);
            item->scale_x = std::fabs(item->scale_x), item->scale_y = std::fabs(item->scale_y);
            break;
        }
        default: break;
        }
    }

    // ---- What is on the stage ----

    Playback::Playback(std::shared_ptr<const Movie> movie, Host host, bool begins) : m_movie(std::move(movie)), m_host(std::move(host))
    {
        m_machine.stage = this;
        m_machine.now = [this] { return m_time * 1000; };
        m_machine.random = m_host.random;
        m_machine.marks = [this](Marker& marker) { MarkAll(marker); };
        MakeClasses(), MakeTextClasses();
        m_root = m_machine.Make<Clip>(*this);
        m_root->parent = clip_prototype, m_root->movie = m_movie, m_root->timeline = &m_movie->timeline, m_root->origin = { m_movie, 0 }, m_root->number = ++m_numbers, m_root->name = u"_level0";
        m_root->Put(u"$version", u"WIN 10,0,2,54");
        m_view_width = (m_movie->bounds.right - m_movie->bounds.left) / kTwips, m_view_height = (m_movie->bounds.bottom - m_movie->bounds.top) / kTwips;
        m_objects_kept = m_machine.Count();
        if (begins)
            Begin();
    }

    void Playback::Begin()
    {
        if (std::exchange(m_runs, true))
            return;
        BeginMovie(m_movie, *m_root);
        Begin(*m_root, false);
        RunQueue();
        m_objects_kept = m_machine.Count();
    }
    Playback::~Playback() = default;

    void Playback::Warn(const std::string& what)
    {
        if (m_host.warn)
            m_host.warn(what);
    }

    void Playback::MarkAll(Marker& marker)
    {
        marker(m_root), marker(key), marker(mouse), marker(stage_object), marker(selection), marker(clip_prototype), marker(field_prototype), marker(m_over), marker(m_pressed), marker(m_dragged);
        for (const auto& [name, cls] : classes)
            marker(cls);
        if (in_use)
            in_use(marker);
        for (const auto& [name, one] : m_offered)
            marker(one.first), marker(one.second);
        for (const Timer& one : m_timers)
        {
            marker(one.function), marker(one.self);
            for (const Value& v : one.values)
                marker(v);
        }
        for (const Loading& one : m_loading)
            marker(one.clip), marker(one.hears);
        for (const auto& queue : m_queue)
            for (const Queued& one : queue)
                marker(one.item);
        for (Item* const one : m_focus)
            marker(one);
    }

    Origin Playback::Resolve(const std::shared_ptr<const Movie>& movie, uint16_t id)
    {
        for (const Import& one : movie->imports)
            if (one.as == id)
            {
                const auto [known, is_new] = m_loaded.try_emplace(one.file);
                if (is_new)
                {
                    known->second = m_host.load ? m_host.load(one.file, movie) : nullptr;
                    if (!known->second)
                        Warn("a movie without the one that it takes things from: " + std::string(one.file.begin(), one.file.end()));
                }
                return known->second ? Exported(known->second, one.name) : Origin{};
            }
        return { movie, id };
    }
    Origin Playback::Exported(const std::shared_ptr<const Movie>& movie, const std::u16string& name)
    {
        if (const auto one = movie->exports.find(name); one != movie->exports.end())
            return Resolve(movie, one->second);
        return {};
    }

    Origin Playback::PictureNamed(const std::shared_ptr<const Movie>& movie, const std::u16string& name)
    {
        constexpr std::u16string_view kElsewhere = u"img://";
        Origin found;
        if (!std::ranges::equal(name | std::views::take(kElsewhere.size()), kElsewhere, {}, [](char16_t c) { return c >= u'A' && c <= u'Z' ? char16_t(c + 32) : c; }))
            found = Exported(movie, name);
        else
        {
            std::shared_ptr<const Movie>& known = m_loaded[name];
            if (!known && m_host.load)
                known = m_host.load(name, movie);
            if (known && !known->exports.empty())
                found = { known, known->exports.begin()->second };
        }
        const Character* const what = found.Get();
        return what && (std::holds_alternative<Picture>(*what) || std::holds_alternative<PictureCrop>(*what)) ? found : Origin{};
    }

    Item* Playback::Create(const Origin& from, Clip& in, const std::u16string& name, int32_t depth, bool by_timeline)
    {
        const Origin origin = from.movie ? Resolve(from.movie, from.id) : Origin{};
        const Character* const what = origin.Get();
        if (!what)
            return nullptr;
        Item* item = nullptr;
        if (const Sprite* const sprite = std::get_if<Sprite>(what))
        {
            Clip* const clip = m_machine.Make<Clip>(*this);
            clip->timeline = &sprite->timeline, clip->movie = origin.movie, clip->grid = sprite->grid, clip->parent = clip_prototype;
            item = clip;
        }
        else if (const FieldText* const text = std::get_if<FieldText>(what))
        {
            Field* const field = m_machine.Make<Field>(*this);
            field->parent = field_prototype, field->box = text->bounds;
            field->html = text->html, field->wraps = text->wraps, field->multiline = text->multiline, field->password = text->password, field->selectable = text->selectable, field->input = !text->read_only;
            field->border = field->filled = text->border, field->auto_size = text->auto_size ? 1 : 0, field->auto_height = text->auto_size, field->most = text->most, field->variable = text->variable, field->embedded = text->outlines;
            field->usual.font = FontName(origin.movie, text->font), field->usual.size = text->height / kTwips, field->usual.color = text->color;
            if (const Font* const font = Resolve(origin.movie, text->font).movie ? std::get_if<Font>(Resolve(origin.movie, text->font).Get()) : nullptr)
                field->usual.bold = font->bold, field->usual.italic = font->italic;
            field->usual_paragraph = { .align = uint8_t(text->align == 1 ? 1 : text->align), .left = text->left / kTwips, .right = text->right / kTwips, .indent = text->indent / kTwips, .block_indent = 0, .leading = text->leading / kTwips, .bullet = false, .spaced = text->spaced, .given = uint8_t(text->spaced ? 7 : 0) };
            item = field;
        }
        else
            item = m_machine.Make<Drawing>(*this);
        item->origin = origin, item->name = name, item->by_timeline = by_timeline, item->number = ++m_numbers;
        if (item->name.empty() && !dynamic_cast<Drawing*>(item))
        {
            const std::u16string number = Machine::NumberText(m_next_name++);
            item->name = u"instance" + number;
        }
        if (Field* const field = dynamic_cast<Field*>(item))
        {
            const FieldText& text = std::get<FieldText>(*what);
            text.html ? field->SetHtml(text.text) : field->SetText(text.text);
        }
        Put(in, *item, depth);
        return item;
    }

    Clip* Playback::MakeClip(Clip& in, const std::u16string& name, int32_t depth)
    {
        Clip* const clip = m_machine.Make<Clip>(*this);
        clip->parent = clip_prototype, clip->movie = in.movie, clip->name = name, clip->number = ++m_numbers, clip->frame = 0, clip->loaded = true;
        Put(in, *clip, depth);
        return clip;
    }
    Field* Playback::MakeField(Clip& in, const std::u16string& name, int32_t depth, const Box& box)
    {
        Field* const field = m_machine.Make<Field>(*this);
        field->parent = field_prototype, field->name = name, field->number = ++m_numbers, field->origin.movie = in.movie, field->embedded = false;
        field->box = { 0, 0, box.right - box.left, box.bottom - box.top };
        field->SetPlacing({ 1, 0, 0, 1, box.left, box.top });
        field->usual.font = u"Times New Roman", field->usual.color = {};
        Put(in, *field, depth);
        return field;
    }

    void Playback::Put(Clip& in, Item& item, int32_t depth)
    {
        if (Item* const before = in.At(depth); before && before != &item)
            Remove(*before);
        item.within = &in, item.depth = depth;
        const auto at = std::lower_bound(in.items.begin(), in.items.end(), depth, [](const Item* a, int32_t b) { return a->depth < b; });
        in.items.insert(at, &item);
    }

    void Playback::Remove(Item& item)
    {
        if (item.gone || !item.within)
            return;
        if (Clip* const clip = dynamic_cast<Clip*>(&item))
        {
            while (!clip->items.empty())
                Remove(*clip->items.back());
            Tell(*clip, u"onUnload");
            if (clip->mask_of)
                clip->mask_of->mask = nullptr;
            if (Clip* const masked = dynamic_cast<Clip*>(clip->mask))
                masked->mask_of = nullptr;
        }
        std::erase(item.within->items, &item);
        item.gone = true;
        for (Item*& focus : m_focus)
            if (focus == &item)
                focus = nullptr;
        for (Item** const one : { &m_over, &m_pressed, &m_dragged })
            if (*one == &item)
                *one = nullptr;
    }

    void Playback::Swap(Item& item, int32_t depth)
    {
        Clip* const in = item.within;
        if (!in || item.depth == depth)
            return;
        Item* const other = in->At(depth);
        if (other)
            other->depth = item.depth, other->by_script = true;
        item.depth = depth, item.by_script = true;
        std::stable_sort(in->items.begin(), in->items.end(), [](const Item* a, const Item* b) { return a->depth < b->depth; });
    }
    int32_t Playback::NextDepth(const Clip& clip) const { return clip.items.empty() ? 0 : std::max(clip.items.back()->depth + 1, 0); }

    Clip* Playback::Attach(Clip& in, const std::u16string& id, const std::u16string& name, int32_t depth, Object* with)
    {
        Origin origin;
        // What the clip's own movie exports, or that of what is around it
        for (const Clip* at = &in; at && !origin.movie; at = at->within)
            if (at->movie)
                origin = Exported(at->movie, id);
        for (const auto& [file, movie] : m_loaded)
            if (!origin.movie && movie)
                origin = Exported(movie, id);
        if (!origin.movie || !std::holds_alternative<Sprite>(*origin.Get()))
        {
            Warn("a clip that no movie has: " + std::string(id.begin(), id.end()));
            return nullptr;
        }
        Clip* const clip = static_cast<Clip*>(Create(origin, in, name, depth, false));
        Begin(*clip, true, with);
        return clip;
    }

    // Its first frame, its class's constructor, and what it is told
    void Playback::Begin(Item& item, bool now, Object* with)
    {
        Clip* const clip = dynamic_cast<Clip*>(&item);
        if (!clip)
            return;
        // Its class may only be registered by the scripts that run first
        const auto join = [this, clip]() -> Function* {
            if (clip->origin.movie && clip != m_root)
                for (const auto& [name, id] : clip->origin.movie->exports)
                    if (id == clip->origin.id)
                        if (const auto one = classes.find(name); one != classes.end())
                            return clip->parent = m_machine.Get(one->second, u"prototype").AsObject(), one->second;
            return nullptr;
        };
        const auto construct = [this, clip, join] {
            Function* const cls = join();
            Tell(*clip, u"onConstruct");
            if (cls)
                m_machine.Construct(clip, cls);
        };
        if (!now)
            Queue(kBegin, clip, [this, clip] { Tell(*clip, u"onInitialize"); }), Queue(kConstruct, clip, construct);
        Queue(kLoaded, clip, [this, clip] { Tell(*clip, u"onLoad"); }); // after the scripts of all first frames, which say what it begins with
        if (now)
            join();
        if (clip->timeline)
            ShowFrame(*clip, 0);
        if (with)
        {
            const std::vector<std::u16string> names = m_machine.Names(with);
            for (size_t i = names.size(); i-- > 0;) // as they lie
                m_machine.Set(clip, names[i], m_machine.Get(with, names[i]));
        }
        if (now)
            Tell(*clip, u"onInitialize"), construct();
    }

    // The scripts that run once; first those of the movies that it takes things from
    void Playback::BeginMovie(const std::shared_ptr<const Movie>& movie, Clip& clip)
    {
        if (!m_begun_movies.insert({ movie.get(), true }).second)
            return;
        for (const Import& one : movie->imports)
            if (Resolve(movie, one.as).movie)
                BeginMovie(m_loaded[one.file], clip);
        if (movie != clip.movie) // those of the clip's own movie run with its frames
            for (const auto& frame : movie->timeline.frames)
                for (const Step& step : frame)
                    if (const BeginScript* const script = std::get_if<BeginScript>(&step))
                        RunBegin(movie, *script, clip);
    }
    void Playback::RunBegin(const std::shared_ptr<const Movie>& movie, const BeginScript& script, Clip& clip)
    {
        if (m_begun.insert({ { movie.get(), script.sprite }, true }).second)
            Queue(kFirst, &clip, [this, movie, code = script.code, &clip] { m_machine.RunCode(movie, code, &clip); });
    }

    // ---- Timelines ----

    void Playback::Follow(Item& item, const Place& step)
    {
        if (!item.by_script)
        {
            if (step.placing)
                item.SetPlacing(*step.placing);
            if (step.tint)
                item.tint = *step.tint;
        }
        if (step.ratio)
            item.ratio = *step.ratio;
        if (step.clip_depth)
            item.clip_depth = *step.clip_depth + kTimeline;
        if (step.filters)
            item.filters = *step.filters;
        if (step.blend)
            item.blend = *step.blend;
    }

    Item* Playback::TakePlace(Clip& clip, const Place& step, uint32_t placed)
    {
        const int32_t depth = int32_t(step.depth) + kTimeline;
        Item* const before = clip.At(depth);
        if (!step.character)
        {
            if (before)
                Follow(*before, step);
            return nullptr;
        }
        const Placing where = before ? before->placing : Placing();
        const Tint tint = before ? before->tint : Tint();
        const std::u16string name = step.name ? *step.name : before && step.moves ? before->name : std::u16string();
        Item* const item = Create({ clip.movie, *step.character }, clip, name, depth, true);
        if (!item)
            return nullptr;
        item->placed = placed;
        if (step.moves)
            item->SetPlacing(where), item->tint = tint;
        Follow(*item, step);
        if (Clip* const one = dynamic_cast<Clip*>(item))
            one->events = step.events;
        return item;
    }

    // What the timeline has in a frame; what is there already and belongs there stays
    void Playback::ShowFrame(Clip& clip, int32_t frame)
    {
        if (!clip.timeline || clip.timeline->frames.empty())
        {
            clip.frame = 0;
            return;
        }
        const auto& frames = clip.timeline->frames;
        frame = std::clamp(frame, 0, int32_t(frames.size()) - 1);
        const auto scripts = [&](int32_t i, bool only_begin) {
            for (const Step& step : frames[size_t(i)])
                if (const BeginScript* const one = std::get_if<BeginScript>(&step))
                    RunBegin(clip.movie, *one, clip);
                else if (const Script* const code = std::get_if<Script>(&step); code && !only_begin)
                    Queue(kFrame, &clip, [this, movie = clip.movie, run = code->code, &clip] { m_machine.RunCode(movie, run, &clip); });
        };
        const auto number = [](int32_t i, size_t step) { return uint32_t(i) << 16 | uint32_t(step & 0xFFFF); };
        if (frame == clip.frame + 1) // simply goes on
        {
            clip.frame = frame;
            // All that is new gets its name before what is in it
            std::vector<Item*> made(frames[size_t(frame)].size());
            for (size_t i = 0; i < made.size(); i++)
            {
                const Step& step = frames[size_t(frame)][i];
                if (const Place* const place = std::get_if<Place>(&step))
                    made[i] = TakePlace(clip, *place, number(frame, i));
                else if (const Flash::Remove* const remove = std::get_if<Flash::Remove>(&step))
                    if (Item* const item = clip.At(int32_t(remove->depth) + kTimeline))
                        Remove(*item);
            }
            for (size_t i = 0; i < made.size(); i++)
            {
                const Step& step = frames[size_t(frame)][i];
                if (made[i] && !made[i]->gone)
                    Begin(*made[i], false);
                else if (const BeginScript* const one = std::get_if<BeginScript>(&step))
                    RunBegin(clip.movie, *one, clip);
                else if (const Script* const code = std::get_if<Script>(&step))
                    Queue(kFrame, &clip, [this, movie = clip.movie, run = code->code, &clip] { m_machine.RunCode(movie, run, &clip); });
            }
            return;
        }

        struct Wanted
        {
            Place place;
            uint32_t placed;
        };
        std::map<uint16_t, Wanted> wanted;
        for (int32_t k = 0; k <= frame; k++)
            for (size_t i = 0; i < frames[size_t(k)].size(); i++)
            {
                const Step& step = frames[size_t(k)][i];
                if (const Flash::Remove* const remove = std::get_if<Flash::Remove>(&step))
                    wanted.erase(remove->depth);
                const Place* const place = std::get_if<Place>(&step);
                if (!place)
                    continue;
                const auto one = wanted.find(place->depth);
                if (!place->moves || one == wanted.end())
                {
                    if (place->character)
                        wanted.insert_or_assign(place->depth, Wanted{ *place, number(k, i) });
                    continue;
                }
                Place& all = one->second.place;
                if (place->character)
                    all.character = place->character, all.events = place->events, one->second.placed = number(k, i);
                const auto take = [](auto& to, const auto& from) { if (from) to = from; };
                take(all.placing, place->placing), take(all.tint, place->tint), take(all.ratio, place->ratio), take(all.name, place->name), take(all.clip_depth, place->clip_depth), take(all.filters, place->filters), take(all.blend, place->blend);
            }
        for (int32_t k = std::max(clip.frame, -1) + 1; k < frame; k++)
            scripts(k, true);
        clip.frame = frame;
        const std::vector<Item*> now = clip.items;
        for (Item* const item : now)
        {
            if (!item->by_timeline || item->gone || item->depth >= 0)
                continue;
            const auto one = wanted.find(uint16_t(item->depth - kTimeline));
            if (one == wanted.end() || one->second.placed != item->placed)
            {
                Remove(*item);
                continue;
            }
            Place place = one->second.place;
            if (!place.placing)
                place.placing = Placing();
            if (!place.tint)
                place.tint = Tint();
            Follow(*item, place), wanted.erase(one);
        }
        std::vector<Item*> made;
        for (auto& [depth, one] : wanted)
            one.place.moves = false, made.push_back(TakePlace(clip, one.place, one.placed));
        for (Item* const one : made)
            if (one)
                Begin(*one, false);
        scripts(frame, false);
    }

    void Playback::GoTo(Clip& clip, int32_t frame)
    {
        if (!clip.timeline)
            return;
        frame = std::clamp(frame, 0, std::max(int32_t(clip.timeline->frames.size()) - 1, 0));
        if (frame != clip.frame)
            ShowFrame(clip, frame);
    }
    void Playback::Play(Object* object, bool play)
    {
        if (Clip* const clip = dynamic_cast<Clip*>(object))
            clip->playing = play;
    }
    void Playback::Go(Object* object, const Value& to, bool play)
    {
        Clip* const clip = dynamic_cast<Clip*>(object);
        if (!clip || clip->gone)
            return;
        const double number = to.IsText() ? Machine::ParseNumber(*to.text) : m_machine.ToNumber(to);
        if (!std::isnan(number))
            GoTo(*clip, m_machine.ToInt(number) - 1);
        else if (clip->timeline)
        {
            const auto label = clip->timeline->labels.find(m_machine.ToText(to));
            if (label == clip->timeline->labels.end())
                return; // stays as it is
            GoTo(*clip, label->second);
        }
        clip->playing = play;
    }

    void Playback::AdvanceClip(Clip& clip)
    {
        Queue(kFrame, &clip, [this, &clip] { Tell(clip, u"onEnterFrame"); });
        if (clip.playing && clip.timeline && clip.timeline->frames.size() > 1)
        {
            const int32_t next = clip.frame + 1;
            ShowFrame(clip, next < int32_t(clip.timeline->frames.size()) ? next : 0);
        }
    }
    void Playback::AdvanceFrame()
    {
        std::vector<Clip*> all;
        const auto collect = [&](auto&& self, Clip& clip) -> void {
            all.push_back(&clip);
            for (Item* const one : clip.items)
                if (Clip* const inner = dynamic_cast<Clip*>(one))
                    self(self, *inner);
        };
        collect(collect, *m_root);
        std::sort(all.begin(), all.end(), [](const Clip* a, const Clip* b) { return a->number > b->number; });
        for (Clip* const clip : all)
            if (!clip->gone)
                AdvanceClip(*clip);
        RunQueue();
    }

    void Playback::Advance(double seconds)
    {
        constexpr int32_t kMostFrames = 8; // at once, after a long time
        if (!m_runs)
            Begin(), LoadWaiting();
        m_time += seconds, m_frame_time += seconds;
        for (size_t i = 0; i < m_timers.size(); i++)
        {
            if (m_timers[i].next > m_time)
                continue;
            const Timer timer = m_timers[i];
            if (timer.once)
                m_timers.erase(m_timers.begin() + std::ptrdiff_t(i--));
            else
                m_timers[i].next = std::max(timer.next + timer.interval, m_time);
            if (timer.function.AsObject())
                m_machine.Run(timer.function, timer.self, timer.values);
            else
                m_machine.RunMethod(timer.self, timer.method, timer.values);
        }
        RunQueue();
        HearEntered();
        const double frame = 1.0 / std::max(1.0, double(m_movie->rate));
        for (int32_t i = 0; m_frame_time >= frame; i++)
        {
            m_frame_time -= frame;
            if (i < kMostFrames)
                AdvanceFrame(), LoadWaiting();
        }
        LoadWaiting();
        // What is no longer in use, when there is much more than after the last time
        constexpr size_t kMore = 20000;
        if (m_machine.Count() > m_objects_kept + kMore)
            m_machine.Clean(), m_objects_kept = m_machine.Count();
    }

    // ---- What happens ----

    void Playback::Queue(Order order, Item* item, std::function<void()> what) { m_queue[order].push_back({ item, std::move(what) }); }
    void Playback::RunQueue()
    {
        if (m_running)
            return;
        struct Running
        {
            uint32_t& count;
            explicit Running(uint32_t& c) : count(c) { count++; }
            ~Running() { count--; }
        } const running(m_running);
        while (true)
        {
            const auto queue = std::find_if(m_queue.begin(), m_queue.end(), [](const auto& one) { return !one.empty(); });
            if (queue == m_queue.end())
                return;
            const Queued one = std::move(queue->front());
            queue->erase(queue->begin());
            if (one.item && one.item->gone)
                continue;
            std::exception_ptr missing; // thrown on from outside the handler: inside of one, the memory checks of Windows fail
            try
            {
                one.what();
            }
            catch (const NotWritten&)
            {
                missing = std::current_exception();
            }
            catch (const ScriptError& e)
            {
                Warn(e.what());
            }
            if (missing)
                std::rethrow_exception(missing);
        }
    }

    void Playback::Tell(Item& item, const std::u16string& event, std::span<const Value> values)
    {
        if (const Clip* const clip = dynamic_cast<Clip*>(&item))
        {
            uint32_t bit = 0;
            for (const auto& [name, one] : kEvents)
                if (event == name)
                    bit = one;
            const std::vector<KeyCode> codes = clip->events;
            // The place's own code belongs to the movie of the clip that it is in
            for (const KeyCode& one : codes)
                if (one.events & bit && item.within)
                    m_machine.RunCode(item.within->movie, one.code, &item);
        }
        if (event != u"onInitialize" && event != u"onConstruct")
            m_machine.RunMethod(&item, event, values);
    }

    int32_t Playback::SetTimer(Value function, Value self, std::u16string method, double interval, std::vector<Value> values, bool once)
    {
        const double seconds = std::max(interval, 0.0) / 1000;
        m_timers.push_back({ m_next_timer, std::move(function), std::move(self), std::move(method), seconds, m_time + seconds, std::move(values), once });
        return m_next_timer++;
    }
    void Playback::StopTimer(int32_t id)
    {
        std::erase_if(m_timers, [&](const Timer& one) { return one.id == id; });
    }

    void Playback::Broadcast(Object* from, const std::u16string& event, std::span<const Value> values)
    {
        const List* const listeners = dynamic_cast<List*>(m_machine.Get(from, u"_listeners").AsObject());
        if (!listeners)
            return;
        const std::vector<Value> all = listeners->values;
        for (const Value& one : all)
            if (one.AsObject() && !one.object->IsGone())
                m_machine.RunMethod(one, event, values);
    }

    void Playback::SetFocus(Item* item, uint8_t controller)
    {
        Item*& now = m_focus[controller % m_focus.size()];
        if (now == item)
            return;
        Item* const before = now;
        now = item;
        const auto value = [](Item* v) { return v ? Value(v) : Value::Nothing(); };
        const Value values[] = { value(before), value(item), double(controller) };
        if (before)
            m_machine.RunMethod(before, u"onKillFocus", std::span(values).subspan(1));
        if (item)
        {
            const Value of_item[] = { value(before), double(controller) };
            m_machine.RunMethod(item, u"onSetFocus", of_item);
        }
        Broadcast(selection, u"onSetFocus", values);
    }

    void Playback::KeyChanged(int32_t code, char16_t letter, bool down, uint8_t controller)
    {
        if (code >= 0 && size_t(code) < keys.size())
            keys[size_t(code)] = down;
        last_key = code, last_letter = letter;
        const std::u16string event = down ? u"onKeyDown" : u"onKeyUp";
        const Value values[] = { double(controller) };
        // Clips hear a key by their own functions only while they have the focus; code of the place hears each
        const auto placed = [&](auto&& self, Clip& clip) -> void {
            for (const KeyCode& one : clip.events)
                if (one.events & (down ? kKeyDown : kKeyUp) && clip.within)
                    Queue(kFrame, &clip, [this, movie = clip.within->movie, code = one.code, &clip] { m_machine.RunCode(movie, code, &clip); });
            for (Item* const one : clip.items)
                if (Clip* const inner = dynamic_cast<Clip*>(one))
                    self(self, *inner);
        };
        placed(placed, *m_root);
        if (Item* const focus = Focus(controller))
            m_machine.RunMethod(focus, event, values);
        Broadcast(key, event, values);
        RunQueue();
    }

    void Playback::Enter(const Input& input)
    {
        constexpr size_t kMost = 100;
        if (input.kind == Input::Mouse && input.event == MouseEvent::Move)
        {
            m_moved[input.who % m_moved.size()] = input;
            return;
        }
        if (input.kind == Input::Key && input.what >= 0 && size_t(input.what) < keys.size())
            keys[size_t(input.what)] = input.down; // what a script asks for is so at once
        if (input.kind == Input::Mouse) // 82ED92B8: it says where the mouse is
            m_moved[input.who % m_moved.size()].reset();
        if (m_entered.size() == kMost)
            m_entered.pop_front();
        m_entered.push_back(input);
    }

    // 82EEA7C8, 82ED93A0: the moves are heard when nothing else is left
    void Playback::HearEntered()
    {
        const auto hear = [&](const Input& one) {
            if (one.kind == Input::Key)
                KeyChanged(one.what, one.letter, one.down, one.who);
            else
                MouseChanged(one.event, one.x, one.y, one.what, one.who);
        };
        while (!m_entered.empty())
        {
            const Input one = m_entered.front();
            m_entered.pop_front();
            hear(one);
        }
        for (std::optional<Input>& moved : m_moved)
            if (const std::optional<Input> one = std::exchange(moved, std::nullopt))
                hear(*one);
    }

    // ---- The mouse ----

    Point Playback::MousePlace(const Item& item) const
    {
        const auto back = Inverse(item.ToStage());
        if (!back)
            return {};
        const Point p = (*back)({ m_mouse.x * kTwips, m_mouse.y * kTwips });
        return { p.x / kTwips, p.y / kTwips };
    }

    Item* Playback::Topmost(float x, float y, bool any)
    {
        [[maybe_unused]] static const char16_t* const kHeard[] = { u"onPress", u"onRelease", u"onReleaseOutside", u"onRollOver", u"onRollOut", u"onDragOver", u"onDragOut" };
        constexpr uint32_t kHeardEvents = kPress | kRelease | kReleaseOutside | kRollOver | kRollOut | kDragOver | kDragOut;
        const auto inside = [&](const Item& item, const Placing& p) {
            const auto back = Inverse(p);
            if (!back)
                return false;
            const Point at = (*back)({ x * kTwips, y * kTwips });
            const Box box = item.Bounds();
            return at.x >= box.left && at.x < box.right && at.y >= box.top && at.y < box.bottom;
        };
        const auto find = [&](auto&& self, Clip& clip, const Placing& to) -> Item* {
            for (size_t i = clip.items.size(); i-- > 0;)
            {
                Item& one = *clip.items[i];
                const Placing p = to * one.placing;
                if (!one.visible || one.clip_depth)
                    continue;
                bool hidden = false;
                for (const Item* const mask : clip.items)
                    hidden |= mask->clip_depth && mask->depth < one.depth && mask->clip_depth >= one.depth && !(dynamic_cast<const Clip*>(mask) ? inside(*mask, to * mask->placing) : inside(*mask, to * mask->placing));
                if (hidden)
                    continue;
                if (Clip* const inner = dynamic_cast<Clip*>(&one))
                {
                    if (inner->mask_of || (inner->mask && !inside(*inner->mask, inner->mask->ToStage())))
                        continue;
                    bool hears = any && !m_machine.ToBool(m_machine.Get(inner, u"hitTestDisable"));
                    if (!any)
                    {
                        for (const char16_t* event : kHeard)
                            hears |= m_machine.Get(inner, event).AsObject() != nullptr;
                        for (const KeyCode& code : inner->events)
                            hears |= (code.events & kHeardEvents) != 0;
                        const Value enabled = m_machine.Get(inner, u"enabled");
                        hears &= enabled.IsUndefined() || m_machine.ToBool(enabled);
                    }
                    if (m_machine.ToBool(m_machine.Get(inner, u"hitTestDisable")))
                        continue;
                    if (hears && !any)
                    {
                        const Clip* const area = dynamic_cast<Clip*>(m_machine.Get(inner, u"hitArea").AsObject());
                        if (area ? inside(*area, area->ToStage()) : inside(*inner, p))
                            return inner;
                        continue;
                    }
                    if (Item* const found = self(self, *inner, p))
                        return found;
                }
                else if (inside(one, p) && (any || (dynamic_cast<Field*>(&one) && dynamic_cast<Field*>(&one)->selectable)))
                    return any && !dynamic_cast<Field*>(&one) ? static_cast<Item*>(&clip) : &one;
            }
            return nullptr;
        };
        return find(find, *m_root, m_root->placing);
    }

    void Playback::Drag(Item* item, bool centered, std::optional<Box> limits)
    {
        m_dragged = item, m_drag_centered = centered, m_drag_within = limits;
        if (item)
        {
            const auto back = item->within ? Inverse(item->within->ToStage()) : Inverse({});
            const Point p = back ? (*back)({ m_mouse.x * kTwips, m_mouse.y * kTwips }) : Point();
            m_drag_from = centered ? Point() : Point{ item->placing.tx - p.x, item->placing.ty - p.y };
            MoveDragged();
        }
    }
    void Playback::MoveDragged()
    {
        if (!m_dragged)
            return;
        const auto back = m_dragged->within ? Inverse(m_dragged->within->ToStage()) : Inverse({});
        if (!back)
            return;
        Point p = (*back)({ m_mouse.x * kTwips, m_mouse.y * kTwips });
        p = { p.x + m_drag_from.x, p.y + m_drag_from.y };
        if (m_drag_within)
            p = { std::clamp(p.x, m_drag_within->left, std::max(m_drag_within->left, m_drag_within->right)), std::clamp(p.y, m_drag_within->top, std::max(m_drag_within->top, m_drag_within->bottom)) };
        m_dragged->placing.tx = p.x, m_dragged->placing.ty = p.y, m_dragged->x = WholeNumber(p.x), m_dragged->y = WholeNumber(p.y), m_dragged->by_script = true;
    }

    void Playback::MouseChanged(MouseEvent event, float x, float y, int32_t what, uint8_t index)
    {
        if (const auto back = Inverse(ToView()))
        {
            const Point p = (*back)({ x, y });
            m_mouse = { p.x / kTwips, p.y / kTwips };
        }
        MoveDragged();
        Item* const under = Topmost(m_mouse.x, m_mouse.y, false);
        const Value who[] = { double(index) };
        const auto tell = [&](Item* item, const char16_t* name) { if (item && !item->gone) Tell(*item, name, who); };
        const char16_t* const names[] = { u"onMouseMove", u"onMouseDown", u"onMouseUp", u"onMouseWheel" };
        const Value values[] = { event == MouseEvent::Wheel ? Value(double(what)) : Value(double(index)), under ? Value(m_machine.ToText(under)) : Value(), double(index), double(what), double(m_mouse.x), double(m_mouse.y) };
        Broadcast(mouse, names[size_t(event)], values);
        if (under != m_over)
        {
            Item* const before = m_over;
            m_over = under;
            if (m_pressed)
                tell(before == m_pressed ? before : nullptr, u"onDragOut"), tell(under == m_pressed ? under : nullptr, u"onDragOver");
            else
                tell(before, u"onRollOut"), tell(under, u"onRollOver");
        }
        if (event == MouseEvent::Down && what == 0)
            m_pressed = under, tell(under, u"onPress");
        else if (event == MouseEvent::Up && what == 0)
        {
            Item* const pressed = m_pressed;
            m_pressed = nullptr;
            tell(pressed, pressed == under ? u"onRelease" : u"onReleaseOutside");
            if (under && under != pressed)
                tell(under, u"onRollOver");
        }
        RunQueue();
    }

    // ---- How the stage lies in the picture ----

    // 82EDBBB8: where the picture lies on the stage. With all of the stage or none of the picture left out it is always in the middle.
    Box Playback::Seen() const
    {
        const float stage_width = m_movie->bounds.right - m_movie->bounds.left, stage_height = m_movie->bounds.bottom - m_movie->bounds.top;
        const float view_width = m_view_width * kTwips, view_height = m_view_height * kTwips;
        const bool wider = view_width / stage_width > view_height / stage_height, narrower = view_width / stage_width < view_height / stage_height;
        switch (m_fit)
        {
        case Fit::ExactFit: return { 0, 0, stage_width, stage_height };
        case Fit::ShowAll:
        case Fit::NoBorder:
        {
            if (m_fit == Fit::ShowAll ? narrower : wider)
            {
                const float height = stage_width / view_width * view_height, top = MulSub(stage_height, 0.5f, height * 0.5f);
                return { 0, top, stage_width, top + height };
            }
            const float width = 1.0f / view_height * view_width * stage_height, left = MulSub(stage_width, 0.5f, width * 0.5f);
            return { left, 0, left + width, stage_height };
        }
        case Fit::None: break;
        }
        // Center, then the four sides, then the corners: of GFx's Align_...
        enum { kCenter, kTop, kBottom, kLeft, kRight, kTopLeft, kTopRight, kBottomLeft, kBottomRight };
        const bool at_left = m_align == kLeft || m_align == kTopLeft || m_align == kBottomLeft, at_right = m_align == kRight || m_align == kTopRight || m_align == kBottomRight;
        const bool at_top = m_align == kTop || m_align == kTopLeft || m_align == kTopRight, at_bottom = m_align == kBottom || m_align == kBottomLeft || m_align == kBottomRight;
        constexpr float kPixel = 0.05f;
        const auto middle = [](float stage, float view) { return std::trunc(MulSub(stage, 0.5f, view * 0.5f) * kPixel) * kTwips; }; // at a whole pixel
        const float left = at_left ? 0 : at_right ? stage_width - view_width : middle(stage_width, view_width), top = at_top ? 0 : at_bottom ? stage_height - view_height : middle(stage_height, view_height);
        return { left, top, left + view_width, top + view_height };
    }
    Placing Playback::ToView() const
    {
        const Box seen = Seen();
        const float width = seen.right - seen.left, height = seen.bottom - seen.top;
        if (!(width > 0) || !(height > 0))
            return {};
        const float x = m_view_width / width, y = m_view_height / height;
        return { x, 0, 0, y, x * -seen.left, y * -seen.top };
    }
    Box Playback::Visible() const
    {
        constexpr float kPixel = 0.05f; // 82EE9C00
        const Box seen = Seen();
        return { seen.left * kPixel, seen.top * kPixel, seen.right * kPixel, seen.bottom * kPixel };
    }
    void Playback::StageResized()
    {
        if (stage_object)
            Broadcast(stage_object, u"onResize", {});
    }

    // ---- Ways ----

    Object* Playback::Root(Object* object)
    {
        Item* at = dynamic_cast<Item*>(object);
        while (at && at->within && !(dynamic_cast<Clip*>(at) && static_cast<Clip*>(at)->lock_root))
            at = at->within;
        return at ? at : m_root;
    }
    Object* Playback::Parent(Object* object)
    {
        const Item* const item = dynamic_cast<Item*>(object);
        return item ? item->within : nullptr;
    }
    Object* Playback::Level(int32_t number) { return number == 0 ? m_root : nullptr; }

    Object* Playback::Target(Object* from, const std::u16string& path)
    {
        Item* at = dynamic_cast<Item*>(from);
        if (!at)
            at = m_root;
        size_t i = 0;
        if (path.empty())
            return at;
        if (path[0] == u'/')
            at = m_root, i = 1;
        else if (path[0] == u'.' && !path.starts_with(u".."))
            return nullptr;
        while (i < path.size() && at)
        {
            size_t end = path.find_first_of(u"/.:", i);
            if (path.compare(i, 2, u"..") == 0)
                end = i + 2;
            end = std::min(end, path.size());
            const std::u16string part = path.substr(i, end - i);
            i = end + 1;
            if (part.empty())
                continue;
            if (part == u"..")
                at = at->within;
            else if (part == u"_root")
                at = static_cast<Item*>(Root(at));
            else if (part == u"_level0")
                at = m_root;
            else if (part != u"this")
                at = dynamic_cast<Item*>(m_machine.Get(at, part).AsObject());
        }
        return at;
    }
    Object* Playback::Child(Object* from, const std::u16string& path)
    {
        Item* at = from ? dynamic_cast<Item*>(from) : m_root;
        size_t i = 0;
        if (!path.empty() && path[0] == u'/')
            at = m_root, i = 1;
        while (i < path.size() && at)
        {
            size_t end = path.find_first_of(u"/.:", i);
            if (path.compare(i, 2, u"..") == 0)
                end = i + 2;
            end = std::min(end, path.size());
            const std::u16string part = path.substr(i, end - i);
            i = end + 1;
            if (part == u".." || part == u"_parent")
                at = at->within;
            else if (part == u"_root")
                at = static_cast<Item*>(Root(at));
            else if (part == u"_level0")
                at = m_root;
            else if (!part.empty() && part != u"this")
            {
                const Clip* const clip = dynamic_cast<Clip*>(at);
                at = clip ? clip->Named(part) : nullptr;
            }
        }
        return dynamic_cast<Drawing*>(at) ? nullptr : at;
    }
    Object* Playback::Present(Object* gone)
    {
        const Item* const item = dynamic_cast<Item*>(gone);
        return item && item->within ? Child(m_root, PathOf(gone)) : nullptr;
    }
    std::u16string Playback::PathOf(Object* object)
    {
        const Item* const item = dynamic_cast<Item*>(object);
        if (!item)
            return {};
        std::u16string path;
        const Item* at = item;
        for (; at->within; at = at->within)
            path = u"." + at->name + path;
        return u"_level0" + path;
    }
    void Playback::GetUrl(const std::u16string& url, const std::u16string& target)
    {
        constexpr std::u16string_view kCommand = u"FSCommand:";
        const bool is_command = url.size() >= kCommand.size() && std::equal(kCommand.begin(), kCommand.end(), url.begin(), [](char16_t a, char16_t b) { return (a | 0x20) == (b | 0x20); });
        if (!is_command)
            return Warn("a movie asks for another page: " + std::string(url.begin(), url.end()));
        if (m_host.command)
            m_host.command(url.substr(kCommand.size()), target);
    }

    Value Playback::GetVariable(const std::u16string& way) { return FindVariable(way).value_or(Value()); }
    std::optional<Value> Playback::FindVariable(const std::u16string& way)
    {
        const auto member = [this](const Value& of, const std::u16string& name) -> std::optional<Value> {
            if (Value out; of.AsObject() && m_machine.Find(of.AsObject(), name, out))
            {
                if (out.AsObject() && out.object->IsGone())
                    if (Object* const now = Present(out.object))
                        return now;
                return out;
            }
            if (of.IsText() && name == u"length")
                return m_machine.Get(of, name);
            return std::nullopt;
        };
        if (const size_t last = way.find_last_of(u"/:"); last != std::u16string::npos) // the older way of writing one
        {
            Object* const of = last ? Target(m_root, way.substr(0, last)) : m_root;
            return !of ? std::nullopt : last + 1 == way.size() ? std::optional<Value>(of) : member(of, way.substr(last + 1));
        }
        Value at = m_root;
        for (size_t from = 0; from <= way.size();)
        {
            const bool is_first = from == 0;
            const size_t end = std::min(way.find(u'.', from), way.size());
            const std::u16string part = way.substr(from, end - from);
            from = end + 1;
            std::optional<Value> next = part == u"_global" && at.AsObject() == m_root ? std::optional<Value>(m_machine.global) : member(at, part);
            if (!next && is_first)
                next = member(m_machine.global, part);
            if (!next)
                return std::nullopt;
            at = *next;
        }
        return at;
    }
    bool Playback::SetVariable(const std::u16string& way, const Value& v)
    {
        const size_t dot = way.find_last_of(u"./:");
        const Value of = dot == std::u16string::npos ? Value(m_root) : way[dot] == u'.' ? GetVariable(way.substr(0, dot)) : Value(Target(m_root, way.substr(0, dot)));
        if (!of.AsObject())
            return false;
        m_machine.Set(of, way.substr(dot == std::u16string::npos ? 0 : dot + 1), v);
        return true;
    }
    void Playback::Offer(const std::u16string& name, const Value& self, const Value& function) { m_offered.insert_or_assign(name, std::pair(self, function)); }
    bool Playback::Answers(const std::u16string& way) { return m_offered.contains(way) || FindVariable(way); }
    Value Playback::Invoke(const std::u16string& way, std::span<const Value> values)
    {
        if (const auto offered = m_offered.find(way); offered != m_offered.end())
        {
            const auto [self, function] = offered->second;
            const Value out = m_machine.Run(function, self, values);
            RunQueue();
            return out;
        }
        const size_t dot = way.find_last_of(u'.');
        const Value of = dot == std::u16string::npos ? Value(m_root) : GetVariable(way.substr(0, dot));
        const std::u16string name = way.substr(dot == std::u16string::npos ? 0 : dot + 1);
        if (!of.AsObject())
            return {};
        const Value out = m_machine.RunMethod(of, name, values);
        RunQueue();
        return out;
    }

    // ---- Other movies ----

    void Playback::Unload(Clip& clip)
    {
        while (!clip.items.empty())
            Remove(*clip.items.back());
        clip.timeline = nullptr, clip.frame = 0;
    }
    void Playback::Load(Clip& clip, const std::u16string& file, Object* hears) { m_loading.push_back({ &clip, file, hears }); } // 82EE1E08, 82EE1BE0

    // 82EEA608, 82EE9DB0
    void Playback::LoadWaiting()
    {
        while (!m_loading.empty())
        {
            const Loading one = std::move(m_loading.front());
            m_loading.erase(m_loading.begin());
            Clip& clip = *one.clip;
            if (clip.gone)
                continue;
            Unload(clip);
            if (one.file.empty())
                continue;
            const auto [known, is_new] = m_loaded.try_emplace(one.file);
            if (is_new || !known->second)
                known->second = m_host.load ? m_host.load(one.file, clip.movie) : nullptr;
            const std::shared_ptr<const Movie> movie = known->second;
            const Value who[] = { &clip };
            if (!movie)
            {
                const Value why[] = { &clip, u"URLNotFound", 0 };
                if (one.hears)
                    Broadcast(one.hears, u"onLoadError", why);
                continue;
            }
            // That it is there is told before anything of it stands in the clip
            clip.movie = movie, clip.timeline = &movie->timeline, clip.frame = -1, clip.loaded = false, clip.playing = true;
            if (one.hears)
            {
                const double size = double(movie->bytes.size());
                const Value how[] = { &clip, size, size };
                Broadcast(one.hears, u"onLoadStart", who), Broadcast(one.hears, u"onLoadProgress", how), Broadcast(one.hears, u"onLoadComplete", who);
            }
            if (!clip.gone && clip.movie == movie && clip.timeline)
                BeginMovie(movie, clip), ShowFrame(clip, 0), Queue(kLoaded, &clip, [this, &clip] { Tell(clip, u"onLoad"); });
            RunQueue();
            if (one.hears)
                Broadcast(one.hears, u"onLoadInit", who);
        }
    }
}
