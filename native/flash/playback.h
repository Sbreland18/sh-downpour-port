#pragma once
// A Flash movie that plays: what is on its stage, how its timelines go on, what its scripts are told, and what it shows.

#include "script.h"

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Native::Flash
{
    class Playback;
    struct Clip;

    // Where a thing in a movie is: its number, and the movie that has it (another one for what is imported)
    struct Origin
    {
        std::shared_ptr<const Movie> movie;
        uint16_t id = 0;
        const Character* Get() const { return movie ? movie->Find(id) : nullptr; }
        bool operator==(const Origin&) const = default;
    };

    // Something on the stage
    struct Item : Object
    {
        explicit Item(Playback& p) : play(p) { own.Hold({ u"__proto__" }); }
        void Mark(Marker& marker) override;
        bool IsGone() const override { return gone; }
        bool AreSpecialFirst() const override { return true; }
        const char16_t* KindName() const override { return u"object"; }
        virtual Box Bounds() const { return {}; } // in its own coordinates, in twips
        virtual Box BoundsIn(const Placing& to) const; // in those that `to` leads to; as narrow as can be when that turns it
        Placing ToStage() const;
        virtual void SetPlacing(const Placing& p); // from the timeline
        // `placing` again from the first one, by the scales and the turn that scripts have set. 82E9ACC0
        void Rebuild(double across, double down); // of these parts of the first scales
        std::array<double, 2> FirstScales() const; // 82E7FAE0, 82E7FAF8

        Playback& play;
        Clip* within = nullptr;
        Origin origin;
        std::u16string name;
        int32_t depth = 0; // what the timeline puts there is below 0
        Placing placing, first; // `first`: as it was before scripts moved it
        int32_t x = 0, y = 0;   // where it is for scripts, in whole twips
        Tint tint;
        uint16_t ratio = 0;
        int32_t clip_depth = 0; // it hides what is up to there except where it is; 0: it does not
        uint8_t blend = 0;
        std::vector<Filter> filters;
        bool visible = true, gone = false, by_timeline = false, by_script = false; // `by_script`: the timeline no longer moves it
        double scale_x = 100, scale_y = 100, turn = 0;                               // as scripts see them
        uint32_t placed = 0; // the frame, and the step in it, that put it there
        uint64_t number = 0;                                                         // the order in which they came
        std::optional<Box> grid;
    };

    struct Drawing : Item // a shape, a fixed text or a picture
    {
        using Item::Item;
        Box Bounds() const override;
        Box BoundsIn(const Placing& to) const override;
    };

    // What scripts draw themselves
    struct Sketch
    {
        Outline outline;
        Point at;
        int32_t fill = 0, line = 0;
        Point from; // where the filled part began
    };

    struct Clip : Item
    {
        using Item::Item;
        const char16_t* KindName() const override { return u"movieclip"; }
        void Mark(Marker& marker) override;
        Box Bounds() const override;
        Box BoundsIn(const Placing& to) const override; // of everything in it
        bool GetSpecial(Machine&, const std::u16string& name, Value& out) override;
        bool SetSpecial(Machine&, const std::u16string& name, const Value& v) override;
        void NamesOf(Machine&, std::vector<std::u16string>& out) override;
        Item* Named(const std::u16string& name) const;
        Item* At(int32_t depth) const;

        const Timeline* timeline = nullptr;
        std::shared_ptr<const Movie> movie; // that the timeline is in
        std::vector<Item*> items;           // the lowest first
        std::vector<KeyCode> events;        // onClipEvent
        int32_t frame = -1;                 // from 0
        bool playing = true, loaded = false, lock_root = false;
        std::unique_ptr<Sketch> sketch;
        Item* mask = nullptr;     // of setMask
        Clip* mask_of = nullptr;  // which it is that of
    };

    struct TextLook // of a letter
    {
        std::u16string font;
        float size = 12;
        Color color;
        bool bold = false, italic = false, underlined = false, kerning = false;
        float spacing = 0;
        std::u16string url, picture; // <img src>
        float picture_width = 0, picture_height = 0, picture_up = 0; // the last in dots of the picture itself: how much higher than its foot the line is
        bool operator==(const TextLook&) const = default;
    };
    struct ParagraphLook
    {
        uint8_t align = 0; // left, right, center, justify
        float left = 0, right = 0, indent = 0, block_indent = 0, leading = 0;
        bool bullet = false, spaced = false; // spaced: its leading is given, and that of its letters doesn't count
        uint8_t given = 0; // which others are, also as 0; scripts see nothing for the rest. 1 left, 2 right, 4 indent, 8 block_indent
        bool operator==(const ParagraphLook&) const = default;
    };
    struct TextRun // letters that look the same
    {
        std::u16string text;
        TextLook look;
    };
    struct Paragraph
    {
        std::vector<TextRun> runs;
        ParagraphLook look;
        std::optional<TextLook> blank{}; // what letters in it would look like, if it has none
    };

    struct FontUse // a font of a movie, or one that the host gives
    {
        std::shared_ptr<const Movie> movie;
        const Font* font = nullptr;
    };
    struct PlacedLetter
    {
        FontUse font;
        int32_t glyph = -1;
        float x = 0, y = 0, size = 0; // where it stands, in pixels of the field
        Color color;
        std::u16string picture;
        float width = 0, height = 0, down = 0; // of a picture, which reaches `down` below the line
    };
    struct TextLine
    {
        size_t first = 0, count = 0; // letters of the text
        float x = 0, y = 0, width = 0, height = 0, ascent = 0, descent = 0, leading = 0;
        size_t letters_from = 0, letters_to = 0;
    };

    struct Field : Item
    {
        using Item::Item;
        void Mark(Marker& marker) override;
        Box Bounds() const override { const_cast<Field*>(this)->Lay(); return box; }
        void SetPlacing(const Placing& p) override { Item::SetPlacing(p), known.reset(); }
        bool GetSpecial(Machine&, const std::u16string& name, Value& out) override;
        bool SetSpecial(Machine&, const std::u16string& name, const Value& v) override;

        std::u16string Text() const;
        void SetText(const std::u16string& text); // looks as a new letter does
        void SetHtml(const std::u16string& html);
        std::u16string Html() const;
        size_t Length() const;
        // The looks from one letter to another, each changed; and those that a new letter or paragraph has
        void Change(size_t from, size_t to, const std::function<void(TextLook&)>& look, const std::function<void(ParagraphLook&)>& paragraph);
        void Replace(size_t from, size_t to, const std::u16string& text); // the new letters look as the first of those that go
        const TextLook& LookAt(size_t at) const;
        const ParagraphLook& ParagraphAt(size_t at) const;
        int32_t Lines(); // as many as are seen at once
        int32_t MostScroll();
        void Lay();     // finds the places of the letters, if anything changed
        void Changed() { is_laid = false; }

        Box box;
        std::optional<std::array<int32_t, 2>> known; // where it is for scripts, from when one asks until it gets another size
        std::vector<Paragraph> paragraphs{ 1 };
        TextLook usual;
        ParagraphLook usual_paragraph;
        std::u16string variable;
        bool html = false, wraps = false, multiline = false, password = false, selectable = true, input = false, embedded = true, border = false, filled = false, translates = true, condenses = false;
        Color border_color{ 0, 0, 0, 255 }, fill_color{ 255, 255, 255, 255 };
        uint8_t auto_size = 0;     // none, left, right, center
        uint8_t vertical = 0;      // top, center, bottom
        bool closed = false;      // its HTML ended with the end of a paragraph, which its text has too
        bool auto_height = false; // with auto_size, until a script says how the height goes
        uint8_t vertical_size = 0; // none, top, center, bottom
        uint8_t fits = 0;          // none, shrink, fit
        int32_t most = 0, scroll = 1, scroll_across = 0;
        size_t caret = 0, selected_from = 0;

        // As laid out
        std::vector<PlacedLetter> letters;
        std::vector<TextLine> lines;
        float text_width = 0, text_height = 0;
        bool is_laid = false;
    };

    struct Transformer : Object // flash.geom.Transform
    {
        Item* of = nullptr;
        void Mark(Marker& marker) override;
        bool GetSpecial(Machine&, const std::u16string& name, Value& out) override;
        bool SetSpecial(Machine&, const std::u16string& name, const Value& v) override;
    };

    // What the game gives to a movie
    struct Host
    {
        std::function<std::shared_ptr<const Movie>(const std::u16string& file, const std::shared_ptr<const Movie>& by)> load; // another movie, by the name that this one has for it
        std::function<Value(Playback&, const std::u16string& method, std::span<const Value> values)> call;                    // ExternalInterface.call
        std::function<void(const std::u16string& command, const std::u16string& with)> command;                              // fscommand
        std::function<bool(const std::u16string& key, std::u16string& out)> translate;                                       // a text that begins with $
        std::function<std::u16string(const std::u16string& name, bool bold, bool italic)> font;                              // the font that is meant by a name
        std::function<double()> random;
        std::function<void(const std::string&)> warn;
        std::vector<std::shared_ptr<const Movie>> fonts; // movies with the letters for all others
    };

    enum class MouseEvent : uint8_t { Move, Down, Up, Wheel };

    class Playback final : public Stage
    {
    public:
        Playback(std::shared_ptr<const Movie> movie, Host host, bool begins = true);
        void Begin(); // the first frame; if not before, when time first goes on
        ~Playback() override;

        // Goes on by some seconds: timers, frames, and what they bring about
        void Advance(double seconds);
        void KeyChanged(int32_t code, char16_t letter, bool down, uint8_t controller = 0);
        void MouseChanged(MouseEvent event, float x, float y, int32_t button_or_delta = 0, uint8_t mouse = 0);
        // The same, but the scripts hear it when time goes on next, after the timers. Of more than a hundred the oldest are forgotten, and of
        // moves of the mouse only the last counts.
        struct Input
        {
            enum Kind : uint8_t { Key, Mouse } kind = Key;
            int32_t what = 0;       // the key, the button or how far the wheel turned
            uint8_t who = 0;        // the controller or mouse
            bool down = false;
            char16_t letter = 0;
            MouseEvent event = MouseEvent::Move;
            float x = 0, y = 0;
            bool operator==(const Input&) const = default;
        };
        void Enter(const Input& input); // 82EDC420
        const std::deque<Input>& Entered() const { return m_entered; }

        Machine& Scripts() { return m_machine; }
        Clip& Root() { return *m_root; }
        const std::shared_ptr<const Movie>& Main() const { return m_movie; }
        Host& Outside() { return m_host; }

        // Variables and functions by their ways: "_root.menu.title"
        Value GetVariable(const std::u16string& way);
        std::optional<Value> FindVariable(const std::u16string& way); // one may be there and yet be undefined
        bool SetVariable(const std::u16string& way, const Value& v);
        Value Invoke(const std::u16string& way, std::span<const Value> values);
        bool Answers(const std::u16string& way); // whether Invoke finds something
        void Offer(const std::u16string& name, const Value& self, const Value& function); // ExternalInterface.addCallback: goes before what the film has with this name

        // How large the picture is on the screen; the stage is fitted into it
        void SetView(float width, float height) { m_view_width = width, m_view_height = height, StageResized(); }
        enum class Fit : uint8_t { None, ShowAll, ExactFit, NoBorder };
        void SetFit(Fit fit, int32_t align = -1) { m_fit = fit, m_align = align < 0 ? m_align : uint8_t(align), StageResized(); }
        void SetAlign(uint8_t align) { SetFit(m_fit, align); }
        Box Seen() const;       // the same in twips
        Placing ToView() const; // from twips of the stage to pixels
        Box Visible() const;    // the part of the stage that is seen, in pixels of it
        std::optional<Box> safe; // the part that every television shows (Stage.safeRect); without it, what is seen
        std::function<void(Marker&)> in_use; // what somebody outside still has of the scripts' things

        // ---- What runs in it ----
        void Play(Object* clip, bool play) override;
        void Go(Object* clip, const Value& frame, bool play) override;
        Value GetProperty(Object* clip, int32_t index) override;
        void SetProperty(Object* clip, int32_t index, const Value& v) override;
        Object* Root(Object* clip) override;
        Object* Parent(Object* clip) override;
        Object* Level(int32_t number) override;
        Object* Target(Object* clip, const std::u16string& path) override;
        std::u16string PathOf(Object* clip) override;
        Object* Present(Object* gone) override;
        Object* Child(Object* from, const std::u16string& path) override;
        void GetUrl(const std::u16string& url, const std::u16string& target) override;

        // ---- The stage ----
        Origin Resolve(const std::shared_ptr<const Movie>& movie, uint16_t id); // through what is imported
        Origin Exported(const std::shared_ptr<const Movie>& movie, const std::u16string& name);
        Origin PictureNamed(const std::shared_ptr<const Movie>& movie, const std::u16string& name); // one in a text: of the movie, or from elsewhere ("img://..."). 82F28790
        Item* Create(const Origin& origin, Clip& in, const std::u16string& name, int32_t depth, bool by_timeline);
        Clip* MakeClip(Clip& in, const std::u16string& name, int32_t depth); // an empty one
        Field* MakeField(Clip& in, const std::u16string& name, int32_t depth, const Box& box);
        void Put(Clip& in, Item& item, int32_t depth);
        void Remove(Item& item);
        void Swap(Item& item, int32_t depth);
        Clip* Attach(Clip& in, const std::u16string& id, const std::u16string& name, int32_t depth, Object* with);
        void GoTo(Clip& clip, int32_t frame);
        void Load(Clip& clip, const std::u16string& file, Object* hears = nullptr); // another movie in its place, after the scripts of this frame; empty: none. `hears` is a MovieClipLoader
        void Unload(Clip& clip);
        int32_t NextDepth(const Clip& clip) const;

        // ---- What happens ----
        enum Order : uint8_t { kFirst, kBegin, kConstruct, kFrame, kLoaded, kOrders };
        void Queue(Order order, Item* item, std::function<void()> what);
        void RunQueue();
        void Tell(Item& item, const std::u16string& event, std::span<const Value> values = {}); // onLoad …: the functions of these names, and the code of onClipEvent
        int32_t SetTimer(Value function, Value self, std::u16string method, double interval, std::vector<Value> values, bool once);
        void StopTimer(int32_t id);
        void Broadcast(Object* from, const std::u16string& event, std::span<const Value> values);
        void SetFocus(Item* item, uint8_t controller = 0);
        Item* Focus(uint8_t controller = 0) const { return m_focus[controller % m_focus.size()]; }
        Item* Topmost(float x, float y, bool any); // in pixels of the stage; `any`: also what hears no mouse
        Point MousePlace(const Item& item) const;  // in pixels of its own coordinates
        FontUse FindFont(const std::shared_ptr<const Movie>& movie, const std::u16string& name, bool bold, bool italic);
        std::u16string FontName(const std::shared_ptr<const Movie>& movie, uint16_t id);
        void Drag(Item* item, bool centered, std::optional<Box> within);
        void StageResized();
        void Warn(const std::string& what);

        std::map<std::u16string, Function*> classes; // Object.registerClass
        Object *key = nullptr, *mouse = nullptr, *stage_object = nullptr, *selection = nullptr;
        Object *clip_prototype = nullptr, *field_prototype = nullptr;
        std::array<bool, 256> keys{};
        int32_t last_key = 0;
        char16_t last_letter = 0;

    private:
        struct Queued
        {
            Item* item;
            std::function<void()> what;
        };
        struct Timer
        {
            int32_t id;
            Value function, self;
            std::u16string method;
            double interval, next;
            std::vector<Value> values;
            bool once;
        };
        void AdvanceFrame();
        void AdvanceClip(Clip& clip);
        void Begin(Item& item, bool now, Object* with = nullptr);
        void ShowFrame(Clip& clip, int32_t frame);
        Item* TakePlace(Clip& clip, const Place& step, uint32_t placed); // what is new, not begun yet
        void Follow(Item& item, const Place& step);
        void BeginMovie(const std::shared_ptr<const Movie>& movie, Clip& clip); // the scripts that run once, of those that it imports first
        void RunBegin(const std::shared_ptr<const Movie>& movie, const BeginScript& script, Clip& clip);
        void MakeClasses(); // playback_classes.cpp
        void MakeTextClasses();
        void MarkAll(Marker& marker);
        void MoveDragged();
        void HearEntered();

        std::shared_ptr<const Movie> m_movie;
        Host m_host;
        Machine m_machine;
        Clip* m_root = nullptr;
        std::array<std::vector<Queued>, kOrders> m_queue;
        std::vector<Timer> m_timers;
        struct Loading { Clip* clip; std::u16string file; Object* hears; };
        std::vector<Loading> m_loading; // the first comes first
        void LoadWaiting();
        std::map<std::u16string, std::pair<Value, Value>> m_offered; // see Offer: on whom, and what
        std::map<std::u16string, std::shared_ptr<const Movie>> m_loaded;
        std::map<std::pair<const Movie*, uint16_t>, bool> m_begun; // whose scripts that run once have run
        std::map<const Movie*, bool> m_begun_movies;
        std::array<Item*, 4> m_focus{};
        Item *m_over = nullptr, *m_pressed = nullptr, *m_dragged = nullptr;
        bool m_drag_centered = false;
        Point m_drag_from;
        std::optional<Box> m_drag_within;
        std::deque<Input> m_entered;
        std::array<std::optional<Input>, 4> m_moved;
        Point m_mouse{}; // in pixels of the stage
        double m_time = 0, m_frame_time = 0;
        uint64_t m_numbers = 0;
        int32_t m_next_timer = 1, m_next_name = 1;
        float m_view_width = 0, m_view_height = 0;
        Fit m_fit = Fit::ShowAll;
        uint8_t m_align = 0;
        size_t m_objects_kept = 0;
        bool m_runs = false;
        uint32_t m_running = 0;
        friend struct Clip;
    };

    Box Transformed(const Placing& p, const Box& box);
    Box Joined(const Box& a, const Box& b); // an empty box adds nothing
    bool IsEmpty(const Box& box);
    std::optional<Placing> Inverse(const Placing& p);
}
