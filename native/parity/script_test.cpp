// Runs the game's script functions in the original (recompiled) script machine and in the native one, on the same objects with
// the same parameters, and compares results, parameters that come back, the objects' variables and the number of warnings.
// The original works on a snapshot of the running game's memory; what a call changes there is put back afterwards.
//
// Usage: NativeScriptTest <default_unpacked.xex> <memory file of the reference build> [--rounds N] [--only TEXT] [--show N] [--list] <package>...
// --list also prints which instructions the runs that agree went through, and why each other function is not compared.
// tools/check_layouts.py makes the memory file and calls this. Inputs come from a fixed seed.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "guest_memory.h"
#include "host_compat.h"
#include "engine.h"
#include "player_settings.h"
#include "array_growth.h"
#include "animation_keys.h"
#include "animation_nodes.h"
#include "animation_notes.h"
#include "animation_poses.h"
#include "animation_stages.h"
#include "animation_trees.h"
#include "animation_turns.h"
#include "tree_copies.h"
#include "animations.h"
#include "blows.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "character_states.h"
#include "components.h"
#include "curves.h"
#include "mesh_places.h"
#include "root_motion.h"
#include "particles.h"
#include "camera_parts.h"
#include "player_camera.h"
#include "player_turn.h"
#include "poses.h"
#include "face_meshes.h"
#include "pushed_things.h"
#include "slides.h"
#include "solid_bodies.h"
#include "world_checks.h"
#include "weapon_breaks.h"
#include "hands.h"
#include "fields.h"
#include "frame.h"
#include "gadgets.h"
#include "graded_sounds.h"
#include "level_steps.h"
#include "light_environments.h"
#include "lightning.h"
#include "rain.h"
#include "weather.h"
#include "map_marks.h"
#include "notices.h"
#include "loading.h"
#include "loading_game.h"
#include "saved_games.h"
#include "saving.h"
#include "screen_pictures.h"
#include "sha1.h"
#include "reach.h"
#include "sequences.h"
#include "shots.h"
#include "statistics.h"
#include "thinking.h"
#include "machine.h"
#include "text.h"

#include <ppc_recomp_shared.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" void __imp__sub_8233FAD0(PPCContext& ctx, uint8_t* base); // UObject::CallFunction
extern "C" void __imp__sub_82869BC8(PPCContext& ctx, uint8_t* base); // the beginning of an emitter
extern "C" void __imp__sub_829A6580(PPCContext& ctx, uint8_t* base); // whether a film of the interface is the one that plays
extern "C" void __imp__sub_829A66F0(PPCContext& ctx, uint8_t* base); // whether it can be seen
extern "C" void __imp__sub_82374580(PPCContext& ctx, uint8_t* base); // StaticAllocateObject
extern "C" void __imp__sub_8236C428(PPCContext& ctx, uint8_t* base); // UObject::InitExecution
extern "C" void __imp__sub_826C4F60(PPCContext& ctx, uint8_t* base); // AActor::ProcessState
extern "C" void __imp__sub_831090C8(PPCContext& ctx, uint8_t* base); // NxActor::moveGlobalPose
extern "C" void __imp__sub_82B647A0(PPCContext& ctx, uint8_t* base); // SHGameEngine: loads a map
extern "C" void __imp__sub_827640A8(PPCContext& ctx, uint8_t* base); // the world: levels come and go
extern "C" void __imp__sub_82317090(PPCContext& ctx, uint8_t* base); // waits until everything is loaded
extern "C" void __imp__sub_82764A08(PPCContext& ctx, uint8_t* base); // whether some are still on their way out
extern "C" void __imp__sub_8250AD70(PPCContext& ctx, uint8_t* base); // the audio device: stops all sounds
extern "C" void __imp__sub_82A08370(PPCContext& ctx, uint8_t* base); // what shows films over the whole screen: begins one
extern "C" void __imp__sub_82A08830(PPCContext& ctx, uint8_t* base); // ends it
extern "C" void __imp__sub_82A082B0(PPCContext& ctx, uint8_t* base); // whether one of a kind plays
extern "C" void __imp__sub_82A096C0(PPCContext& ctx, uint8_t* base); // whether one plays
extern "C" void __imp__sub_82A09670(PPCContext& ctx, uint8_t* base); // whether none does
extern "C" void __imp__sub_82A08CE0(PPCContext& ctx, uint8_t* base); // a film waits
extern "C" void __imp__sub_82A08F20(PPCContext& ctx, uint8_t* base); // and goes on
extern "C" void __imp__sub_82FFDAE8(PPCContext& ctx, uint8_t* base); // the clock of the computer
extern "C" void __imp__sub_82759900(PPCContext& ctx, uint8_t* base); // adds a force to a body
extern "C" void __imp__sub_82770728(PPCContext& ctx, uint8_t* base); // the same, unless it sleeps

namespace
{
    using GuestMemory::Read32;
    using GuestMemory::Write32;
    using Native::ObjectVariable;
    using Native::ScriptArray;
    using Native::ScriptDelegate;
    using Native::ScriptName;
    using Native::ScriptObject;
    using Native::VariableType;

    // Guest addresses above the heap that nothing in the snapshot uses.
    constexpr uint32_t kThreadBlock = 0x7F000000, kStackTop = 0x7F400000, kArena = 0x7D000000, kArenaEnd = 0x7F000000;
    constexpr uint32_t kObjects = 0x837BEB38; // the engine's list of objects (tools/live_objects.py finds the same)
    constexpr uint32_t kNames = 0x837BEB08;   // lis r11,-31876 / lwz r11,-5368(r11)
    constexpr uint32_t kEngine = 0x837A9AFC, kWorld = 0x837AA1FC; // GEngine, GWorld: lis r10,-31877 / lwz r11,-25860(r10), -24068
    constexpr uint32_t kGameThread = 0x837A1024; // its number; 82467E10: lis r11,-31878 / lwz r11,4132(r11)
    constexpr uint32_t kFlags = 0x83790744;   // 8233FB10: lwz r11,1860(r10)

    uint32_t g_arena = kArena;
    uint32_t g_warnings = 0, g_warned_from = 0;
    Native::RandomNumbers g_guest_random;
    int32_t g_guest_numbers = 0, g_own_numbers = 0; // how many things got one of their own, which both sides count here instead of asking the clock
    std::array<int32_t, 4> OwnNumber(int32_t i) { return { 0x5EED, i, ~i, 1 }; }
    std::atomic<uint64_t> g_runs = 0;
    std::atomic<uint64_t> g_map_pairs = 0, g_map_shown = 0, g_map_missed = 0;
    std::string g_running;

    uint32_t Allocate(uint32_t size)
    {
        const uint32_t at = g_arena;
        g_arena = (g_arena + size + 31) & ~15u;
        if (g_arena > kArenaEnd)
            RaiseException(0xE0000001, 0, 0, nullptr);
        std::memset(GuestMemory::Base() + at, 0, size);
        return at;
    }
}

// The original's allocator, its warnings and its random numbers, for one thread and without anything to give back.
namespace { std::vector<uint32_t> g_new_objects; } // that the original makes, in order
extern "C" void __imp__sub_82869BC8(PPCContext&, uint8_t*);
PPC_FUNC(sub_82374580)
{
    const size_t place = g_new_objects.size(); // before those that it makes for itself
    g_new_objects.push_back(0);
    __imp__sub_82374580(ctx, base);
    if (ctx.r3.u32)
        g_new_objects[place] = ctx.r3.u32;
    else
        g_new_objects.erase(g_new_objects.begin() + std::ptrdiff_t(place));
}
// PhysX's NxActor::moveGlobalPose (52 bytes into its table): where the original leads its bodies, by the actor
namespace { std::map<uint32_t, std::array<float, 12>> g_led; }
PPC_FUNC(sub_831090C8)
{
    for (uint32_t i = 0; i < 12; i++)
        g_led[ctx.r3.u32][i] = std::bit_cast<float>(Read32(ctx.r4.u32 + 4 * i));
    __imp__sub_831090C8(ctx, base);
}
// The original's bodies take a push when time passes for them, which it does not here: it is given to them at once
// And a force lasts for a whole frame: those of one call are kept, and GiveForces gives them to the bodies after it
namespace
{
    bool g_keep_forces = false;
    std::vector<std::pair<uint32_t, std::array<float, 3>>> g_forces;
    void KeepForce(uint32_t body, uint32_t force)
    {
        auto& kept = g_forces.emplace_back(body, std::array<float, 3>{}).second;
        for (uint32_t i = 0; i < 3; i++)
            kept[i] = std::bit_cast<float>(Read32(force + 4 * i));
    }
}
PPC_FUNC(sub_82770728)
{
    if (!g_keep_forces)
        return __imp__sub_82770728(ctx, base);
    PPCContext call = ctx;
    call.r1.u64 = ctx.r1.u32 - 256;
    // Function 320 says that a body which was only just let loose sleeps until time passes; how long it stays awake (48 of what is in it) says what it will do
    const uint32_t inside = Read32(ctx.r3.u32 + 32);
    call.r3.u64 = inside, call.f1.f64 = 0.0;
    reinterpret_cast<PPCFunc*>(PPC_LOOKUP_FUNC(base, Read32(Read32(inside) + 48)))(call, base);
    if (call.f1.f64 > 0.0)
        KeepForce(ctx.r3.u32, ctx.r4.u32);
}
PPC_FUNC(sub_82759900)
{
    if (g_keep_forces && ctx.r5.u32 == 0)
        return KeepForce(ctx.r3.u32, ctx.r4.u32);
    const uint32_t body = ctx.r3.u32, push = ctx.r4.u32, way = ctx.r5.u32, functions = Read32(body);
    const bool wild = std::ranges::any_of(std::array{ 0u, 4u, 8u }, [&](uint32_t i) { return !std::isfinite(std::bit_cast<float>(Read32(push + i))); });
    if ((way != 1 && way != 2) || wild) // an impulse, or a speed
        return __imp__sub_82759900(ctx, base);
    PPCContext call = ctx;
    call.r1.u64 = ctx.r1.u32 - 256;
    const uint32_t speed = call.r1.u32 + 128;
    call.r3.u64 = body;
    reinterpret_cast<PPCFunc*>(PPC_LOOKUP_FUNC(base, Read32(functions + 184)))(call, base);
    const float by = way == 1 ? 1.0f / float(call.f1.f64) : 1.0f;
    call.r3.u64 = speed, call.r4.u64 = body;
    reinterpret_cast<PPCFunc*>(PPC_LOOKUP_FUNC(base, Read32(functions + 232)))(call, base);
    for (uint32_t i = 0; i < 12; i += 4)
        Write32(speed + i, std::bit_cast<uint32_t>(std::bit_cast<float>(Read32(speed + i)) + std::bit_cast<float>(Read32(push + i)) * by));
    call.r3.u64 = body, call.r4.u64 = speed;
    reinterpret_cast<PPCFunc*>(PPC_LOOKUP_FUNC(base, Read32(functions + 224)))(call, base);
}
// Begins an emitter of meshes. What the original does for its renderer after 82869BC8 (a component for each mesh, and copies of its materials:
// 8286E890) has no counterpart: whoever draws takes the mesh and the materials from the emitter
PPC_FUNC(sub_8286E890) { __imp__sub_82869BC8(ctx, base); }
PPC_FUNC(sub_829FD1A0) { (void)base; ctx.r3.u64 = Allocate(ctx.r4.u32); }
PPC_FUNC(sub_829FD210)
{
    const uint32_t from = ctx.r4.u32, size = ctx.r5.u32;
    const uint32_t to = size ? Allocate(size) : 0;
    if (from && to)
        std::memcpy(base + to, base + from, size); // reads past a shorter old block, which is harmless here
    ctx.r3.u64 = to;
}
PPC_FUNC(sub_829FD288) { (void)ctx, (void)base; }
PPC_FUNC(sub_82FE61C8) { (void)base; ctx.r3.u64 = Allocate(ctx.r3.u32); } // malloc and free of the C library
PPC_FUNC(sub_82FE6168) { (void)ctx, (void)base; }
PPC_FUNC(sub_82356AC0) { (void)base, g_warnings++, g_warned_from = uint32_t(ctx.lr); }
PPC_FUNC(sub_82356B70) { (void)base, g_warnings++, g_warned_from = uint32_t(ctx.lr); }
// Loading a package, and the rest of one. No files are read here: all that the game has loaded is there already, as in the native game.
PPC_FUNC(sub_823738C0)
{
    ctx.r3.u64 = ctx.r4.u32;
    sub_82372668(ctx, base);
}
PPC_FUNC(sub_82326338) { (void)ctx, (void)base; }
PPC_FUNC(sub_829C6860)
{
    (void)base;
    const auto number = OwnNumber(++g_guest_numbers);
    for (uint32_t i = 0; i < 4; i++)
        Write32(ctx.r3.u32 + 4 * i, uint32_t(number[i]));
}
// The clock, who plays, whether there is room for a saved game, and files: what the original writes goes nowhere else (saves_parity.inl)
namespace
{
    struct Written
    {
        uint32_t name, callback; // a text, and whom the original tells that it is written
        std::vector<uint8_t> bytes;
    };
    std::array<uint32_t, 8> g_clock = { 2012, 3, 5, 30, 1, 2, 3, 4 };
    std::vector<Written> g_written;
    bool g_room = false; // without it nothing is saved
    bool g_own_files = true;
}
PPC_FUNC(sub_829C66C8)
{
    (void)base;
    const uint32_t places[] = { ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32 };
    for (uint32_t i = 0; i < 8; i++)
        Write32(places[i], g_clock[i]);
}
// Nobody is signed in on the console, so that settings are not stored there (829EC090): the kernel's own answer is another
PPC_EXTERN_FUNC(__imp__XamUserGetSigninInfo);
namespace
{
    void NobodyIsThere(PPCContext& ctx, uint8_t*) { ctx.r3.u64 = 0x80070525; }
    void SignOut()
    {
        uint8_t* const from = reinterpret_cast<uint8_t*>(&__imp__XamUserGetSigninInfo);
        void (*const to)(PPCContext&, uint8_t*) = NobodyIsThere;
        DWORD before;
        if (!VirtualProtect(from, 12, PAGE_EXECUTE_READWRITE, &before))
            return;
        from[0] = 0x48, from[1] = 0xB8, std::memcpy(from + 2, &to, 8), from[10] = 0xFF, from[11] = 0xE0; // mov rax, to; jmp rax
        VirtualProtect(from, 12, before, &before);
    }
}
PPC_FUNC(sub_82C5DCE0) { (void)base; ctx.r3.u64 = g_room; }
PPC_FUNC(sub_82C65070) // a text in place of 8230E650's
{
    constexpr std::string_view kOwner = "00095EED00000001";
    const uint32_t text = Allocate(2 * uint32_t(kOwner.size()) + 2);
    for (uint32_t i = 0; i < kOwner.size(); i++)
        base[text + 2 * i + 1] = uint8_t(kOwner[i]);
    Write32(ctx.r3.u32, text), Write32(ctx.r3.u32 + 4, uint32_t(kOwner.size()) + 1), Write32(ctx.r3.u32 + 8, uint32_t(kOwner.size()) + 1);
}
PPC_FUNC(sub_82A60380) // the end of a file that is written: its list of bytes is at 144
{
    const uint32_t file = ctx.r3.u32, list = Read32(file + 144);
    const uint8_t* const from = base + Read32(list);
    g_written.push_back({ file + 128, Read32(file + 148), { from, from + Read32(list + 4) } });
}
// Loading a map, and what is on its way in and out before: nothing is loaded, only noted (RunLevels)
namespace
{
    bool g_no_maps = false;
    struct
    {
        std::vector<std::u16string> map; // and which chapter
        bool silent = false;
    } g_asked;
    std::u16string TextAt(uint32_t at)
    {
        std::u16string text;
        for (uint32_t i = 0; i + 1 < Read32(at + 4); i++)
            text += char16_t(GuestMemory::Read16(Read32(at) + 2 * i));
        return text;
    }
}
PPC_FUNC(sub_82B647A0)
{
    if (!g_no_maps)
        return __imp__sub_82B647A0(ctx, base);
    const uint32_t address = ctx.r4.u32;
    g_asked.map = { TextAt(address + 28) };
    for (uint32_t i = 0; i < Read32(address + 44); i++)
        g_asked.map.push_back(TextAt(Read32(address + 40) + 12 * i));
    ctx.r3.u64 = 1;
}
PPC_FUNC(sub_827640A8)
{
    if (!g_no_maps)
        __imp__sub_827640A8(ctx, base);
}
PPC_FUNC(sub_82317090)
{
    if (!g_no_maps)
        __imp__sub_82317090(ctx, base);
}
PPC_FUNC(sub_82764A08)
{
    if (!g_no_maps)
        return __imp__sub_82764A08(ctx, base);
    ctx.r3.u64 = 0;
}
PPC_FUNC(sub_8250AD70)
{
    if (!g_no_maps)
        return __imp__sub_8250AD70(ctx, base);
    g_asked.silent = true;
}
// Films while something is loaded: none is shown, only noted. One whose name nobody knows changes nothing.
namespace
{
    struct LoadingFilms
    {
        std::vector<std::u16string> known, shown;
        std::vector<std::tuple<float, bool, bool>> ended;
        std::vector<std::array<uint32_t, 3>> ways; // how each is shown
        bool plays = false, go_on = false; // whether it still plays after it was told to end
        uint32_t halted = 0;
        bool Show(const std::u16string& film, bool again = true, uint32_t skipped = 0, bool may_skip = false)
        {
            shown.push_back(film), ways.push_back({ again, skipped, may_skip });
            return plays |= std::find(known.begin(), known.end(), film) != known.end();
        }
        bool End(float after, bool to_the_end, bool at_once)
        {
            const bool did = plays;
            ended.push_back({ after, to_the_end, at_once });
            plays &= go_on;
            return did && plays;
        }
        bool operator==(const LoadingFilms&) const = default;
    } g_films;
    bool g_no_films = false;
    std::optional<uint64_t> g_ticks; // what the computer counts, instead of the real clock
}
PPC_FUNC(sub_82A08370)
{
    if (!g_no_films)
        return __imp__sub_82A08370(ctx, base);
    std::u16string film;
    for (uint32_t at = ctx.r5.u32; GuestMemory::Read16(at); at += 2)
        film += char16_t(GuestMemory::Read16(at));
    g_films.Show(film, (ctx.r4.u32 & 128) != 0, ctx.r6.u32, ctx.r8.u32 != 0);
}
PPC_FUNC(sub_82A08CE0)
{
    if (!g_no_films)
        return __imp__sub_82A08CE0(ctx, base);
    g_films.halted++;
}
PPC_FUNC(sub_82A08F20)
{
    if (!g_no_films)
        return __imp__sub_82A08F20(ctx, base);
    g_films.halted += 100;
}
PPC_FUNC(sub_82A09670)
{
    if (!g_no_films)
        return __imp__sub_82A09670(ctx, base);
    ctx.r3.u64 = !g_films.plays;
}
PPC_FUNC(sub_82FFDAE8)
{
    if (!g_ticks)
        return __imp__sub_82FFDAE8(ctx, base);
    GuestMemory::Write32(ctx.r3.u32, uint32_t(*g_ticks >> 32)), GuestMemory::Write32(ctx.r3.u32 + 4, uint32_t(*g_ticks));
    ctx.r3.u64 = 1;
}
PPC_FUNC(sub_82A08830)
{
    if (!g_no_films)
        return __imp__sub_82A08830(ctx, base);
    g_films.End(float(ctx.f1.f64), ctx.r5.u32 != 0, ctx.r6.u32 != 0);
}
PPC_FUNC(sub_82A082B0)
{
    if (!g_no_films)
        return __imp__sub_82A082B0(ctx, base);
    ctx.r3.u64 = g_films.plays;
}
namespace
{
    std::vector<uint32_t>* g_notices = nullptr; // what the film of the notices was to show, as its kind of layout, instead of being shown
}
extern "C" void __imp__sub_82AE2D00(PPCContext& ctx, uint8_t* base);
PPC_FUNC(sub_82AE2D00) // function 292 of the notices
{
    if (!g_notices)
        return __imp__sub_82AE2D00(ctx, base);
    g_notices->push_back(PPC_LOAD_U32(ctx.r3.u32 + 72));
}
PPC_FUNC(sub_82A096C0)
{
    if (!g_no_films)
        return __imp__sub_82A096C0(ctx, base);
    ctx.r3.u64 = g_films.plays;
}
PPC_FUNC(sub_82FE5058) { (void)base; ctx.r3.s64 = g_guest_random.Next(); }

namespace
{
    // What the original writes: pages are read-only until the first write, which keeps their old content.
    constexpr uint32_t kPage = 0x1000;
    std::unordered_map<uint32_t, std::vector<uint8_t>> g_changed;
    bool g_watching = false;

    LONG CALLBACK OnFault(EXCEPTION_POINTERS* e)
    {
        const auto& r = *e->ExceptionRecord;
        if (!g_watching || r.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || r.ExceptionInformation[0] != 1)
            return EXCEPTION_CONTINUE_SEARCH;
        const uint64_t at = r.ExceptionInformation[1] - reinterpret_cast<uint64_t>(GuestMemory::Base());
        if (at >= GuestMemory::kSize)
            return EXCEPTION_CONTINUE_SEARCH;
        const uint32_t page = uint32_t(at) & ~(kPage - 1);
        uint8_t* host = GuestMemory::Base() + page;
        auto& old = g_changed[page];
        if (!old.empty())
            return EXCEPTION_CONTINUE_SEARCH;
        old.assign(host, host + kPage);
        DWORD before;
        return VirtualProtect(host, kPage, PAGE_READWRITE, &before) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
    }

    void PutBack()
    {
        for (const auto& [page, old] : g_changed)
        {
            DWORD before;
            std::memcpy(GuestMemory::Base() + page, old.data(), kPage);
            VirtualProtect(GuestMemory::Base() + page, kPage, PAGE_READONLY, &before);
        }
        g_changed.clear();
    }

    void Unmapped(PPCContext& ctx, uint8_t*)
    {
        std::fprintf(stderr, "  call to no function, from %08X, with %08X, in %s\n", uint32_t(ctx.lr), ctx.r3.u32, g_running.c_str());
        RaiseException(0xE0000002, 0, 0, nullptr);
    }

    // The exception's code, or 0.
    uint32_t RunOriginal(PPCContext& ctx, PPCFunc* function = __imp__sub_8233FAD0)
    {
        __try
        {
            function(ctx, GuestMemory::Base());
            return 0;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return GetExceptionCode();
        }
    }

    std::string Plain(const std::u16string& s)
    {
        std::string out;
        for (const char16_t c : s)
        {
            char text[8];
            std::snprintf(text, sizeof(text), c >= 32 && c < 127 ? "%c" : "\\x%x", c);
            out += text;
        }
        return out;
    }

    using Native::Folded;

    template <typename T> T& As(std::byte* p) { return *reinterpret_cast<T*>(p); }

    // A value of the native machine, outside of any object.
    class Block
    {
    public:
        explicit Block(const Native::ObjectType& t) : m_type(&t) { Get(t.size, t.alignment), Native::ConstructValues(t, data); }
        explicit Block(const ObjectVariable& v) : m_variable(&v)
        {
            Get(v.element_size * v.count, v.alignment);
            for (uint32_t i = 0; i < v.count; i++)
                Native::ConstructValue(v, data + size_t(i) * v.element_size);
        }
        ~Block()
        {
            if (m_type)
                Native::DestroyValues(*m_type, data);
            else
                for (uint32_t i = 0; i < m_variable->count; i++)
                    Native::DestroyValue(*m_variable, data + size_t(i) * m_variable->element_size);
            ::operator delete(data, std::align_val_t(m_alignment));
        }
        Block(const Block&) = delete;
        Block& operator=(const Block&) = delete;
        std::byte* data = nullptr;

    private:
        void Get(size_t size, size_t alignment)
        {
            m_alignment = std::max<size_t>(alignment, 16);
            data = static_cast<std::byte*>(::operator new(std::max<size_t>(size, 1), std::align_val_t(m_alignment)));
            std::memset(data, 0, size);
        }
        size_t m_alignment = 16;
        const Native::ObjectType* m_type = nullptr;
        const ObjectVariable* m_variable = nullptr;
    };

    uint32_t g_part = 0, g_parts = 1;   // of the runs of some comparisons
    bool g_list_notes = false;          // --notes
    uint32_t g_from = 0; // the first round, so that several processes can each make rounds of their own
    uint32_t g_share = 0, g_shares = 1; // of everything that there is to compare, for several processes side by side

    class Comparison
    {
    public:
        Comparison(Native::ScriptProgram& program, uint32_t rounds, std::string only, uint32_t show, bool list)
            : m_program(program), m_world(program), m_machine(program, m_world), m_rounds(rounds), m_only(std::move(only)), m_show(show), m_list(list)
        {
            Native::RegisterObjectFunctions(m_machine);
            Native::RegisterEngineFunctions(m_machine, m_engine);
            m_machine.reached = &m_reached_objects;
        }

        void ReadSettings(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            m_stored_settings = Native::SettingsFiles::Parse(std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {}));
            m_settings = m_stored_settings;
            m_world.UseSettings(&m_settings);
        }

        int Run()
        {
            if (!MapObjects())
                return 1;
            std::vector<uint32_t> regions;
            Protect();
            SignOut();
            std::map<std::string, uint32_t> missing, left_out;
            uint32_t functions = 0, compared = 0, untested = 0, wrong = 0;
            uint64_t runs = 0, abandoned = 0;
            uint32_t next = 0;
            const auto mine = [&] { return next++ % g_shares == g_share; };
            for (const auto& [id, d] : m_program.All())
            {
                if (!std::holds_alternative<Native::FunctionDefinition>(d.what))
                    continue;
                const std::string name = Plain(m_program.Path(id));
                if (!m_only.empty() && (m_only == "tick" || name.find(m_only) == std::string::npos))
                    continue;
                const Native::ScriptFunction& f = m_machine.Function(id);
                // && and || need an instruction in front of their second operand; the scripts' own calls of them are compared.
                if (f.IsNative() && (!f.native || name.ends_with(".AndAnd_BoolBool") || name.ends_with(".OrOr_BoolBool")))
                    continue;
                // The original looks past the end of the text when a search from the right starts there.
                m_small_numbers = name.ends_with(".InStr");
                const std::vector<ScriptObject*> selves = SelvesFor(id);
                if (selves.empty() || !mine())
                    continue;
                m_about_states = name.starts_with("Core.Object.") && (name.ends_with("State") || name.ends_with("able"));
                functions++;
                g_running = name;
                m_shown = 0;
                uint32_t good = 0, bad = 0;
                std::string why;
                const uint32_t rounds = f.parameters.empty() && !(f.IsNative() && (name.starts_with("SHGame.Door.") || name.starts_with("SHGame.SHPickupFactory.") || name.starts_with("SHGame.SHPawnHitEffectBase."))) ? std::min(uint32_t(selves.size()), m_rounds) : f.IsNative() ? m_rounds * 10 : m_rounds;
                for (uint32_t i = 0; i < rounds; i++)
                {
                    g_runs++;
                    const int outcome = Try(f, *selves[i % selves.size()], name, uint32_t(i), why);
                    good += outcome == 1;
                    if (outcome == 1)
                        for (size_t k = 0; k < m_reached.size(); k++)
                            m_reached[k] += m_machine.ran[k];
                    bad += outcome == 0;
                    if (outcome < 0 && m_list && !m_only.empty())
                        left_out[why]++;
                    if (bad > 3)
                        break;
                }
                runs += good;
                abandoned += rounds - good - bad;
                if (bad)
                {
                    wrong++;
                    std::printf("DIFFERENT: %s (%u the same)\n", name.c_str(), good);
                }
                else if (good)
                {
                    compared++;
                    if (m_list && f.IsNative())
                        std::printf("engine function %s %u\n", name.c_str(), good);
                }
                else
                {
                    untested++;
                    if (m_list)
                        std::printf("not compared %s: %s\n", name.c_str(), why.c_str());
                    missing[why]++;
                }
            }
            if ((m_only.empty() || m_only == "state") && mine())
                RunStates(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "tick") && mine())
                RunTicks(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "pose") && mine())
                RunPoses(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "start") && mine())
                RunStarts(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "copy") && mine())
                RunCopies(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "attach" || m_only == "root" || m_only == "places") && mine())
                RunMeshes(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "faces") && mine())
                RunFaces(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "saves") && mine())
                RunSaves(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "saved") && mine())
                RunSavedGames(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "loads") && mine())
                RunLoads(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "levels") && mine())
                RunLevels(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "marks") && mine())
                RunMarks(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "sequence") && mine())
                RunSteps(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("loose")) && mine())
                RunLooseSteps(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("views")) && mine())
                RunViews(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("lights")) && mine())
                RunLights(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("turns")) && mine())
                RunTurns(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("frame")) && mine())
                RunFrames(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("solid")) && mine())
                RunSolids(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("particles")) && mine())
                RunParticles(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("effects")) && mine())
                RunEffects(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only.starts_with("moves")) && mine())
                RunMoves(functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "lines") && mine())
                RunLines(u"Engine.StaticMeshComponent", functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "lines" || m_only == "ground") && mine())
                RunLines(u"Engine.TerrainComponent", functions, compared, untested, wrong, runs, abandoned, missing);
            if ((m_only.empty() || m_only == "lines" || m_only == "bones") && mine())
                RunLines(u"Engine.SkeletalMeshComponent", functions, compared, untested, wrong, runs, abandoned, missing);
            for (ScriptObject* o : m_defaults)
                if (HasChanged(*o))
                {
                    std::printf("changed without being noticed: %s\n", Plain(o->path).c_str());
                    wrong++;
                }
            for (size_t k = 0; m_list && k < m_reached.size(); k++)
                if (m_reached[k])
                    std::printf("%s %02zx %llu\n", k < 256 ? "instruction" : "conversion", k & 0xFF, static_cast<unsigned long long>(m_reached[k]));
            std::vector<std::pair<uint32_t, std::string>> most;
            for (const auto& [what, count] : missing)
                most.emplace_back(count, what);
            std::sort(most.rbegin(), most.rend());
            for (size_t i = 0; i < most.size() && i < m_show; i++)
                std::printf("not compared: %5u functions: %s\n", most[i].first, most[i].second.c_str());
            for (const auto& [reason, count] : left_out)
                std::printf("left out: %5u runs: %s\n", count, reason.c_str());
            for (const auto& [name, count] : m_met)
                if (count)
                    std::printf("%s: %u times not zero\n", name.c_str(), count);
            std::printf("settings saved %llu times\n", static_cast<unsigned long long>(m_saved));
            std::printf("sounds of the weather that left: %u, frames of rain: %u\n", m_sounds_that_left, m_frames_of_rain);
            std::printf("%llu actors and %llu components made, %llu solid bodies compared, %llu of them led somewhere, %llu free\n", static_cast<unsigned long long>(m_made_actors), static_cast<unsigned long long>(m_made_parts), static_cast<unsigned long long>(m_bodies_compared), static_cast<unsigned long long>(m_bodies_led), static_cast<unsigned long long>(m_bodies_free));
            if (m_slides_joined)
                std::printf("%llu joints that keep somebody upright\n", static_cast<unsigned long long>(m_slides_joined));
            if (m_level_cameras)
                std::printf("%llu times with a level's camera that the sticks may turn, with %llu sounds\n", static_cast<unsigned long long>(m_level_cameras), static_cast<unsigned long long>(m_turning_sounds));
            if (g_map_pairs)
                std::printf("the player's map: %llu marks in areas compared, %llu shown, and %llu that the original misses\n", static_cast<unsigned long long>(g_map_pairs), static_cast<unsigned long long>(g_map_shown), static_cast<unsigned long long>(g_map_missed));
            if (m_marks_seen || m_marks_nowhere)
                std::printf("marks on surfaces: %zu of the original's found, %zu that it finds on nothing\n", m_marks_seen, m_marks_nowhere);
            std::printf("%u functions: %u the same in %llu runs, %u different, %u not compared; %llu runs left out\n", functions, compared,
                        static_cast<unsigned long long>(runs), wrong, untested, static_cast<unsigned long long>(abandoned));
            return wrong || !compared ? 1 : 0;
        }

    private:
        // ---- The snapshot's objects ----
        const char16_t *m_unset = nullptr, *m_unset_too = nullptr, *m_unset_three = nullptr, *m_unset_four = nullptr, *m_unset_five = nullptr; // variables that are not compared now
        // Places that come out of a solid body: Jolt keeps where the centre of mass is, in metres, and PhysX where the body is, so the last bit of a place may
        // differ (0.0005 some thousands of units from the middle, and with it the size of a box around it), and a body that sleeps has no speed at all in Jolt.
        bool m_from_bodies = false;
        uint64_t m_slides_joined = 0;
        float m_of_bodies = 1e-3f; // a place far from the middle of the world is known less exactly: what two of them are apart, too
        bool AsBodies(float a, float b) const { return std::fabs(a - b) <= 2.5e-7f * std::fabs(a) + m_of_bodies; }
        // In whole frames only what hangs on a body has this: a mesh whose bones its bodies lead, and the places of sockets, for which a speed is a place
        // divided by the time of a frame.
        std::map<const ScriptObject*, float> m_led;
        float m_led_time = 0; // of the frame
        bool m_vectors = false; // numbers too small for the vector unit count as zero
        uint32_t m_name_count = 0; // of the snapshot
        const std::u16string& GuestName(uint32_t index)
        {
            auto [it, added] = m_guest_names.try_emplace(index);
            if (!m_name_count)
                m_name_count = Read32(kNames + 4);
            if (added || index >= m_name_count) // a run's own names are gone after it
            {
                it->second.clear();
                const uint32_t entry = Read32(Read32(kNames) + 4 * index);
                const bool wide = (Read32(entry) & 1) != 0;
                for (uint32_t at = entry + 8;; at += wide ? 2 : 1)
                {
                    const char16_t c = wide ? char16_t(GuestMemory::Read16(at)) : char16_t(GuestMemory::Base()[at]);
                    if (!c)
                        break;
                    it->second += c;
                }
            }
            return it->second;
        }
        std::u16string GuestPath(uint32_t object)
        {
            std::u16string path;
            for (int depth = 0; object && depth < 32; object = Read32(object + 40), depth++)
            {
                std::u16string name = GuestName(Read32(object + 44));
                if (const uint32_t number = Read32(object + 48))
                    for (const char c : "_" + std::to_string(number - 1))
                        name += char16_t(c);
                path = path.empty() ? name : name + u"." + path;
            }
            return path;
        }

        bool MapObjects()
        {
            const uint32_t table = Read32(kObjects), count = Read32(kObjects + 4);
            if (count < 1000 || count > 1000000)
            {
                std::printf("no list of objects in the memory file\n");
                return false;
            }
            std::vector<std::pair<uint32_t, ScriptObject*>> objects;
            std::unordered_set<const ScriptObject*> shared; // by objects of the same name: a sound and what plays it, for example
            for (uint32_t i = 0; i < count; i++)
                if (const uint32_t object = Read32(table + 4 * i))
                {
                    const std::u16string path = Folded(GuestPath(object));
                    m_guest_objects.emplace(path, object);
                    if (const Native::DefinitionId id = m_program.FindObject(path))
                    {
                        ScriptObject* native = m_world.Refer(id.package, id.object);
                        m_to_native[object] = native;
                        if (!m_to_guest.emplace(native, object).second)
                            shared.insert(native);
                    }
                }
            for (const auto& [id, d] : m_program.All())
                if (std::holds_alternative<Native::ClassDefinition>(d.what))
                    if (const auto it = m_guest_objects.find(Folded(m_program.Path(id))); it != m_guest_objects.end())
                        m_world.LastNumber(id) = m_last_numbers[id] = int32_t(Read32(it->second + 208));
            size_t failures = 0;
            // Everything of a class with script gets its variables: what the packages store, and what the running game made.
            for (uint32_t i = 0; i < count; i++)
                if (const uint32_t object = Read32(table + 4 * i))
                {
                    // What plays the sounds, and what shakes the controller, are of classes that no package has; scripts see nothing of them but the engine's classes.
                    const std::u16string kind = GuestPath(Read32(object + 52));
                    const Native::DefinitionId cls = m_program.Find(kind == u"XAudio2.XAudio2Device" ? u"Engine.AudioDevice" : kind == u"XeDrv.XnaForceFeedbackManager" ? u"Engine.ForceFeedbackManager" : kind);
                    if (!cls || !std::holds_alternative<Native::ClassDefinition>(m_program.Get(cls).what))
                        continue;
                    ScriptObject*& native = m_to_native[object];
                    try
                    {
                        if (native)
                            m_world.Load(*native);
                    }
                    catch (const std::exception& e)
                    {
                        if (failures++ < m_show)
                            std::printf("not loaded: %s: %s\n", Plain(native->path).c_str(), e.what());
                        continue;
                    }
                    if (native && shared.contains(native))
                    {
                        if (native->type && native->type->id == cls)
                            m_to_guest[native] = object;
                        else
                            native = nullptr;
                    }
                    if (!native)
                    {
                        native = m_world.Create(cls, GuestPath(object));
                        m_to_guest[native] = object;
                    }
                    if (native->type && native->type->id == cls)
                        objects.emplace_back(object, native);
                }
            size_t defaults = 0;
            for (const auto& [guest, native] : objects)
            {
                try
                {
                    Import(*native, guest);
                }
                catch (const std::exception& e)
                {
                    if (failures++ < m_show)
                        std::printf("not taken over: %s: %s\n", Plain(native->path).c_str(), e.what());
                    continue;
                }
                native->is_template = (Read32(guest + 12) & Native::ObjectWorld::kTemplate) != 0;
                m_by_address[guest] = native;
                if (const uint32_t frame = Read32(guest + 24))
                    m_by_address[frame] = native;
                m_defaults.push_back(native);
                const bool is_default = native->path.find(u".Default__") != std::u16string::npos;
                defaults += is_default;
                if (!is_default)
                    for (const Native::ObjectType* t = native->type; t; t = t->parent)
                        m_live[t->id].push_back(native);
            }
            for (ScriptObject* o : m_defaults)
                Remember(*o);
            m_world.is_there = [this](const ScriptObject& o) { return m_to_guest.contains(&o); };
            // The running game numbered the parts that it made for its objects in its own order.
            m_world.FreeNames(m_world.is_there);
            m_engine.engine = ObjectFrom(kEngine);
            m_engine.new_number = [] { return OwnNumber(++g_own_numbers); };
            // 8250BB88: lwz r10,1116(r11) / its function 312, 82AC8D38: lwz r3,220(r3)
            if (const uint32_t client = Read32(Read32(kEngine) + 1116))
                m_engine.audible = Read32(client + 220) != 0;
            m_engine.sounds = m_sounds = SoundsFrom();
            // 82C0DDB4: lwz r3,-16356(r31) / 60: its packages, 24 bytes each, the name first and the package at 12
            if (const uint32_t texts = Read32(0x837AC01C))
                for (uint32_t i = 0; i < Read32(texts + 64); i++)
                    m_engine.texts.push_back({ TextFrom(Read32(texts + 60) + 24 * i), ObjectFrom(Read32(texts + 60) + 24 * i + 12) });
            if (const uint32_t texts = Read32(0x837AC01C))
                m_engine.language = TextFrom(texts + 180); // 82C537EC: lwz r5,180(r31)
            m_engine.entities = ObjectFrom(0x837AB7B4); // 82ACE310: lwz r3,-18508(r11)
            m_engine.presence = ObjectFrom(0x837AB8C4); // 82C11F90: lwz r31,-18236(r11)
            m_engine.thoughts = ObjectFrom(0x837AB0A8); // 82CD9F4C: lwz r11,-20312(r11)
            m_engine.world = ObjectFrom(kWorld);
            m_engine.animations_in_memory = [this](const std::u16string& name) -> ScriptObject* {
                for (ScriptObject* one : m_live[m_program.Find(u"Engine.AnimSet")])
                    if (const std::u16string& path = m_machine.Use(one)->path; Native::CompareText(path.substr(path.rfind(u'.') + 1), name) == 0)
                        return one;
                return nullptr;
            };
            m_engine.foot_steps = ObjectFrom(0x837ABEE8); // 82C134D0: lwz r3,-16664(r11)
            m_engine.touched = ObjectFrom(0x837AB5D4), m_engine.pickups = ObjectFrom(0x837ABF50); // 82B9580C: lwz r3,-18988(r11), 82B67478: lwz r31,-16560(r10)
            m_engine.saves = ObjectFrom(0x837AC070);                                              // 82C5E660: lwz r31,-16272(r11)
            m_engine.animations = ObjectFrom(0x837ABC54);                                         // 82C36534: lwz r11,-17324(r9)
            m_engine.impacts = ObjectFrom(0x837AB7E0), m_engine.noises = ObjectFrom(0x837AC114), m_engine.blows = ObjectFrom(0x837AB52C), m_engine.surfaces = ObjectFrom(0x837ABC4C);  // 82B67440: lwz r3,-18464(r11), 82B67458: lwz r3,-16108(r11)
            if (const uint32_t world = Read32(kWorld))
                m_engine.lines = ObjectFrom(world + 352); // 82B95904: lwz r3,352(r11)
            m_engine.transient = ObjectFrom(0x837A9130); // 82D02B58: lwz r4,-28368(r6)
            if (const uint32_t client = Read32(Read32(kEngine) + 1116))
                m_engine.audio = ObjectFrom(client + 220);
            m_engine.mixer = m_mixer = MixerFrom();
            // 82578868: lwz r3,1436(r3) / 8293BA98: four lists of 44-byte places, the subsystem at 32
            if (const uint32_t manager = Read32(Read32(kEngine) + 1436))
                for (uint32_t list = manager + 60; list < manager + 60 + 4 * 16; list += 16)
                    for (uint32_t i = 0; i < Read32(list + 4); i++)
                        m_engine.subsystems.push_back(ObjectFrom(Read32(list) + 44 * i + 32));
            m_engine.playing = Read32(0x837A0FEC) != 0; // 824A5958: lis r10,-31878 / lwz r10,4076(r10)
            // 823D0DB0: the world's levels at 68, a level's actors at 60, 296 the first that may move, 676 leaving; a switch
            // for the leaving ones' actors at 0x837A0FF8.
            m_engine.levels = m_levels = LevelsFrom();
            if (const uint32_t world = Read32(kWorld))
            {
                m_engine.current = ObjectFrom(world + 88);
                m_engine.ticked = Read32(world + 328) != 0;
                m_engine.bodies = Read32(world + 368) != 0;
                // 82604BA0's and 825262A8's two other lists of new actors, for a world that is being ticked or saved
                if (Read32(world + 324))
                    throw Native::ScriptError("a memory file from the middle of a tick");
            }
            FillTree(objects);
            FillBodies();
            FillLights();
            FillEffects();
            // Names to choose from: a few classes and states, and one that nothing has.
            for (const char16_t* name : { u"None", u"Actor", u"Object", u"Pawn", u"Controller", u"Idle", u"Auto", u"Dead", u"Engine", u"NoSuchName" })
                if (const uint32_t index = GuestIndex(name); index != ~0u)
                    m_names.push_back({ m_world.Names().Index(name), 0 });
            std::printf("%zu objects with variables, %zu of them defaults; %zu left out\n", m_defaults.size(), defaults, failures);
            return !m_defaults.empty();
        }

        std::vector<Native::Level> LevelsFrom()
        {
            std::vector<Native::Level> levels;
            for (uint32_t world = Read32(kWorld), i = 0; world && i < Read32(world + 72); i++)
            {
                const uint32_t level = Read32(Read32(world + 68) + 4 * i);
                Native::Level& l = levels.emplace_back();
                l.object = ObjectFrom(Read32(world + 68) + 4 * i);
                for (const auto& [list, at] : { std::pair(&l.actors, 60), std::pair(&l.graphs, 160), std::pair(&l.with_tick, 584), std::pair(&l.without_tick, 596) }) // 82761F68
                    for (uint32_t k = 0; k < Read32(level + at + 4); k++)
                        list->push_back(ObjectFrom(Read32(level + at) + 4 * k));
                l.first_dynamic = Read32(level + 296);
                l.leaving = Read32(level + 676) != 0 && Read32(0x837A0FF8) == 0;
                l.stored_light = StoredLightFrom(Read32(level + 620));
                if (const uint32_t model = Read32(level + 144)) // 8261B528: its nodes
                    l.has_walls = Read32(model + 68) != 0;
            }
            return levels;
        }

        // ---- Light ----
        static float Real(uint32_t at) { return std::bit_cast<float>(Read32(at)); }
        static Native::Vector VectorAt(uint32_t at) { return { Real(at), Real(at + 4), Real(at + 8) }; }
        // A level's light for points in the air: 82448920. A node: samples at 0 and 4, parts at 16, how many samples in all of it at 48
        std::shared_ptr<const Native::StoredLight> StoredLightFrom(uint32_t volume)
        {
            if (!volume || !Read32(volume))
                return nullptr;
            if (const auto known = m_stored_lights.find(volume); known != m_stored_lights.end())
                return known->second;
            auto stored = std::make_shared<Native::StoredLight>();
            const uint32_t tree = volume + 48;
            stored->centre = VectorAt(volume + 112), stored->extent = Real(volume + 128);
            const auto add = [&](const auto& again, uint32_t node) -> uint32_t {
                const uint32_t at = uint32_t(stored->cubes.size());
                stored->cubes.emplace_back();
                for (uint32_t i = 0, s = Read32(node); i < Read32(node + 4); i++, s += 36)
                {
                    Native::LightSample& sample = stored->cubes[at].samples.emplace_back();
                    sample.place = VectorAt(s), sample.radius = Real(s + 12);
                    const uint8_t* bytes = GuestMemory::Base() + s;
                    std::copy_n(bytes + 16, 4, sample.directions.begin());
                    for (uint32_t k = 0; k < 3; k++)
                        std::copy_n(bytes + 20 + 4 * k, 4, sample.colours[k].begin());
                    sample.in_shadow = bytes[32] != 0;
                }
                for (uint32_t k = 0; k < 8; k++)
                    if (const uint32_t part = Read32(node + 16 + 4 * k); part && Read32(part + 48))
                    {
                        const uint32_t made = again(again, part);
                        stored->cubes[at].parts[k] = made;
                    }
                return at;
            };
            add(add, tree);
            return m_stored_lights[volume] = stored;
        }
        // A list with holes: what is in it at 0 and 4, bits for the places in use at 12 (or where 28 says), the first free place at 40 and how many there are at 44
        Native::LightList LightListFrom(uint32_t list)
        {
            std::vector<ScriptObject*> all(Read32(list + 4));
            const uint32_t bits = Read32(list + 28) ? Read32(list + 28) : list + 12;
            for (uint32_t i = 0; i < all.size(); i++)
                if (Read32(bits + 4 * (i / 32)) >> (i % 32) & 1)
                    all[i] = ObjectFrom(Read32(list) + 4 * i);
            std::vector<size_t> free;
            for (uint32_t i = 0, at = Read32(list + 40); i < Read32(list + 44); i++, at = Read32(Read32(list) + 4 * at))
                free.insert(free.begin(), at);
            return { std::move(all), std::move(free) };
        }
        // 823DC640
        Native::Surroundings SurroundingsFrom(uint32_t state)
        {
            Native::Surroundings s;
            const auto waves = [](uint32_t at) {
                Native::ColourWaves w;
                for (Native::Waves* one : { &w.r, &w.g, &w.b })
                {
                    for (uint32_t i = 0; i < 9; i++)
                        one->of[i] = Real(at + 4 * i);
                    at += 48;
                }
                return w;
            };
            const auto colour = [](uint32_t at) { return Native::Colour{ Real(at), Real(at + 4), Real(at + 8), Real(at + 12) }; };
            const auto strongest = [&](uint32_t at) { return Native::Strongest{ VectorAt(at), Real(at + 12), colour(at + 16), colour(at + 32) }; };
            s.bounds = { VectorAt(state + 4), VectorAt(state + 16) }, s.radius = Real(state + 28), s.place = VectorAt(state + 32);
            s.channels = Read32(state + 44);
            if (const uint32_t package = Read32(state + 48))
                s.package = Folded(GuestPath(package));
            s.looked = Real(state + 52), s.between_unseen = Real(state + 56), s.between = Real(state + 60), s.looked_from = VectorAt(state + 64), s.factor = Real(state + 76);
            for (uint32_t i = 0; i < Read32(state + 84); i++)
                s.lights.push_back(ObjectFrom(Read32(state + 80) + 4 * i));
            s.still = waves(state + 96), s.still_shadow = waves(state + 240), s.strongest = strongest(state + 384);
            s.moving = waves(state + 432), s.moving_shadow = waves(state + 576), s.strongest_moving = strongest(state + 720);
            s.still_new = waves(state + 768), s.still_shadow_new = waves(state + 912), s.strongest_new = strongest(state + 1056);
            s.used = waves(state + 1104), s.used_shadow = waves(state + 1248), s.used_strongest = strongest(state + 1392);
            s.shadow = ObjectFrom(state + 1440);
            s.first = Read32(state + 1444) >> 31;
            for (uint32_t i = 0; i < Read32(state + 1452); i++)
                s.points.push_back(VectorAt(Read32(state + 1448) + 12 * i));
            return s;
        }
        // What is different, if anything
        static std::string SurroundingsDifference(const Native::Surroundings& a, const Native::Surroundings& b)
        {
            std::string what;
            const auto say = [&](const char* name, const std::string& original, const std::string& native) { what += std::format("{} {}: original {}, native {}", what.empty() ? "" : ";", name, original, native); };
            const auto real = [&](const std::string& name, float x, float y) {
                if (std::bit_cast<uint32_t>(x) != std::bit_cast<uint32_t>(y) && !BothNothing(x, y) && !(std::isnan(x) && std::isnan(y)))
                    say(name.c_str(), std::format("{:a}", x), std::format("{:a}", y));
            };
            const auto vector = [&](const std::string& name, const Native::Vector& x, const Native::Vector& y) { real(name + " x", x.x, y.x), real(name + " y", x.y, y.y), real(name + " z", x.z, y.z); };
            const auto waves = [&](const std::string& name, const Native::ColourWaves& x, const Native::ColourWaves& y) {
                for (size_t i = 0; i < 9; i++)
                    real(std::format("{} red {}", name, i), x.r.of[i], y.r.of[i]), real(std::format("{} green {}", name, i), x.g.of[i], y.g.of[i]), real(std::format("{} blue {}", name, i), x.b.of[i], y.b.of[i]);
            };
            const auto colour = [&](const std::string& name, const Native::Colour& x, const Native::Colour& y) { real(name + " r", x.r, y.r), real(name + " g", x.g, y.g), real(name + " b", x.b, y.b), real(name + " a", x.a, y.a); };
            const auto strongest = [&](const std::string& name, const Native::Strongest& x, const Native::Strongest& y, bool reach = true) {
                vector(name + " direction", x.direction, y.direction), colour(name + " colour", x.colour, y.colour), colour(name + " all", x.all, y.all);
                if (reach)
                    real(name + " reach", x.reach, y.reach);
            };
            vector("centre", a.bounds.centre, b.bounds.centre), vector("extent", a.bounds.extent, b.bounds.extent), real("radius", a.radius, b.radius), vector("place", a.place, b.place);
            if ((a.channels | 0x8000000F) != (b.channels | 0x8000000F))
                say("channels", std::format("{:08X}", a.channels), std::format("{:08X}", b.channels));
            if (a.package != b.package)
                say("package", Plain(a.package), Plain(b.package));
            real("looked", a.looked, b.looked), real("between unseen", a.between_unseen, b.between_unseen), real("between", a.between, b.between), vector("looked from", a.looked_from, b.looked_from), real("factor", a.factor, b.factor);
            if (a.lights != b.lights)
                say("lights", std::to_string(a.lights.size()), std::to_string(b.lights.size()));
            waves("still", a.still, b.still), waves("still shadow", a.still_shadow, b.still_shadow), waves("moving", a.moving, b.moving), waves("moving shadow", a.moving_shadow, b.moving_shadow);
            waves("still new", a.still_new, b.still_new), waves("still shadow new", a.still_shadow_new, b.still_shadow_new), waves("used", a.used, b.used), waves("used shadow", a.used_shadow, b.used_shadow);
            strongest("strongest", a.strongest, b.strongest), strongest("strongest moving", a.strongest_moving, b.strongest_moving, false), strongest("strongest new", a.strongest_new, b.strongest_new), strongest("used strongest", a.used_strongest, b.used_strongest);
            if (a.shadow != b.shadow)
                say("shadow", a.shadow ? "yes" : "no", b.shadow ? "yes" : "no");
            if (a.first != b.first)
                say("first", std::to_string(a.first), std::to_string(b.first));
            if (a.points.size() != b.points.size())
                say("points", std::to_string(a.points.size()), std::to_string(b.points.size()));
            for (size_t i = 0; i < std::min(a.points.size(), b.points.size()); i++)
                vector("point", a.points[i], b.points[i]);
            return what;
        }
        static constexpr uint32_t kLightSeed = 0x837A0FC8; // 823DEFxx: lis -31878 / 4040
        std::unordered_map<uint32_t, std::shared_ptr<const Native::StoredLight>> m_stored_lights;
        std::unordered_map<const ScriptObject*, Native::Surroundings> m_surroundings;
        Native::LightList m_still_lights, m_moving_lights;
        uint32_t m_light_seed = 0;
        static constexpr uint32_t kMarksMade = 0x8374560C;
        size_t m_marks_seen = 0, m_marks_nowhere = 0; // on what they lie for the original, and those that lie on something only for the native side
        uint64_t m_level_cameras = 0, m_turning_sounds = 0; // that the sticks turn, and what is heard of them
        void FillLights()
        {
            const uint32_t world = Read32(kWorld);
            if (!world)
                return;
            m_engine.still_lights = m_still_lights = LightListFrom(world + 416), m_engine.moving_lights = m_moving_lights = LightListFrom(world + 464);
            for (const auto& [guest, native] : m_to_native)
            {
                const std::u16string kind = GuestPath(Read32(guest + 52));
                if (kind == u"Core.Package" && (Read32(guest + 220) & 0x01000000) != 0)
                    m_engine.own_light.push_back(Folded(GuestPath(guest)));
                if (native->type && m_program.IsA(native->type->id, m_program.Find(u"Engine.DynamicLightEnvironmentComponent")))
                    if (const uint32_t state = Read32(guest + 112))
                        m_surroundings[native] = SurroundingsFrom(state);
            }
            m_engine.surroundings = m_surroundings;
            m_engine.light_seed = m_light_seed = Read32(kLightSeed);
            size_t samples = 0, stores = 0;
            for (const auto& [at, stored] : m_stored_lights)
            {
                stores++;
                for (const Native::LightCube& cube : stored->cubes)
                    samples += cube.samples.size();
            }
            std::printf("%zu and %zu lights, %zu light environments, %zu points of stored light in %zu levels, %zu packages with their own light\n", m_still_lights.All().size() - m_still_lights.Free().size(),
                        m_moving_lights.All().size() - m_moving_lights.Free().size(), m_surroundings.size(), samples, stores, m_engine.own_light.size());
        }
        void CompareLights(const std::function<void(const std::string&)>& differ_at)
        {
            const uint32_t world = Read32(kWorld);
            if (!world)
                return;
            if (!(LightListFrom(world + 416) == m_engine.still_lights) || !(LightListFrom(world + 464) == m_engine.moving_lights))
                differ_at("the lights of the world");
            if (Read32(kLightSeed) != m_engine.light_seed)
                differ_at("when light environments look again");
            for (const auto& [environment, native] : m_engine.surroundings)
            {
                const uint32_t state = Read32(m_to_guest.at(environment) + 112);
                if (!state)
                    differ_at(Plain(environment->path) + ": surroundings on the native side only");
                else if (const std::string what = SurroundingsDifference(SurroundingsFrom(state), native); !what.empty())
                    differ_at(Plain(environment->path) + ":" + what);
            }
        }

        // A mesh's triangles, as the original sorts them, and the materials of its parts.
        void FillShape(uint32_t mesh, Native::MeshShape& shape)
        {
            const auto vector = [](uint32_t at) { return Native::Vector{ std::bit_cast<float>(Read32(at)), std::bit_cast<float>(Read32(at + 4)), std::bit_cast<float>(Read32(at + 8)) }; };
            const auto half = [](uint32_t at) { return GuestMemory::Read16(at); };
            for (uint32_t i = 0, at = Read32(mesh + 116); i < Read32(mesh + 120); i++, at += 32)
                shape.nodes.push_back({ vector(at), vector(at + 12), Read32(at + 24) != 0, half(at + 28), half(at + 30) });
            uint32_t points = 0;
            for (uint32_t i = 0, at = Read32(mesh + 128); i < Read32(mesh + 132); i++, at += 8)
            {
                shape.triangles.push_back({ { half(at), half(at + 2), half(at + 4) }, half(at + 6) });
                points = std::max<uint32_t>({ points, half(at) + 1u, half(at + 2) + 1u, half(at + 4) + 1u });
            }
            if (Read32(mesh + 64) == 0)
                return;
            const uint32_t detail = Read32(Read32(mesh + 60));
            for (uint32_t i = 0; i < points; i++)
                shape.points.push_back(vector(Read32(detail + 76) + i * Read32(detail + 80)));
            for (uint32_t i = 0, at = Read32(detail + 220); i < Read32(detail + 224); i++, at += 64)
                shape.parts.push_back({ int32_t(Read32(at + 44)), ObjectFrom(at) });
        }

        // The components in the original's collision tree (300: the cubes that each is in), and the meshes' shapes.
        void FillTree(const std::vector<std::pair<uint32_t, ScriptObject*>>& objects)
        {
            const Native::DefinitionId primitive = m_program.Find(u"Engine.PrimitiveComponent");
            const auto number = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            // 8267A3F8: each search takes the next number and leaves it in the components that it has seen. The game went on while its
            // memory was saved, so a component may have a number that is still to come, and the original would pass over it.
            constexpr uint32_t kSearches = 0x83735E08;
            uint32_t last = Read32(kSearches);
            for (const auto& [guest, native] : objects)
                if (m_program.IsA(native->type->id, primitive))
                    last = std::max(last, Read32(guest + 204));
            Write32(kSearches, last);
            for (const auto& [guest, native] : objects)
                if (m_program.IsA(native->type->id, primitive) && Read32(guest + 304) != 0)
                {
                    const Native::Box box{ { number(guest + 220), number(guest + 224), number(guest + 228) }, { number(guest + 232), number(guest + 236), number(guest + 240) } };
                    m_tree.push_back({ native, box, (Read32(guest + 296) & 0x10) != 0 });
                    m_places.insert(m_program.IsA(native->type->id, m_program.Find(u"Engine.CylinderComponent")) ? m_places.begin() : m_places.end(), { box, native });
                }
            const auto kind_of = [&](uint32_t guest) { return GuestPath(Read32(guest + 52)); };
            for (const auto& [guest, native] : m_to_native)
                if (kind_of(guest) == u"OurGameInput.InputAliases") // 60: its sets, 128 bytes each, with 36 for each name after 8; 16 of these: the keys
                    for (uint32_t i = 0; i < Read32(guest + 64); i++)
                    {
                        auto& names = m_engine.named_keys[native].emplace_back();
                        const uint32_t list = Read32(guest + 60) + 128 * i + 8;
                        for (uint32_t k = 0; k < Read32(list + 4); k++)
                        {
                            const uint32_t one = Read32(list) + 36 * k;
                            for (uint32_t n = 0; n < Read32(one + 20); n++)
                                names[NameFrom(one)].push_back(NameFrom(Read32(one + 16) + 8 * n));
                        }
                    }
                else if (kind_of(guest) == u"SHGame.SHInputAvatars" && Read32(guest + 124) != 0)
                    throw std::runtime_error("pictures for the player's hints, which are not read");
            for (const auto& [guest, native] : m_to_native)
                if (GuestPath(Read32(guest + 52)) == u"Engine.StaticMesh")
                    m_engine.meshes[native] = { Read32(guest + 140) != 0, Read32(guest + 196) != 0, Read32(guest + 200) != 0, Read32(guest + 204) != 0, Read32(guest + 64) != 0 && int32_t(Read32(Read32(Read32(guest + 60)) + 128)) > 0,
                                                 { { { number(guest + 144), number(guest + 148), number(guest + 152) }, { number(guest + 156), number(guest + 160), number(guest + 164) } }, number(guest + 168) },
                                                 m_to_native.contains(Read32(guest + 140)) ? m_to_native.at(Read32(guest + 140)) : nullptr };
            for (auto& [native, shape] : m_engine.meshes)
            {
                FillShape(m_to_guest.at(native), shape);
                shape.can_come_loose = Read32(m_to_guest.at(native) + 224) != 0;
            }
            for (const auto& [guest, native] : m_to_native)
                if (GuestPath(Read32(guest + 52)) == u"Engine.SkeletalMesh") // 136: its bones, 80 bytes each, with the name first
                {
                    Native::Skeleton& s = m_engine.skeletons[native];
                    const auto bytes = [](uint32_t list) {
                        const uint8_t* first = GuestMemory::Base() + Read32(list);
                        return std::vector<uint8_t>(first, first + Read32(list + 4));
                    };
                    for (uint32_t i = 0; i < Read32(guest + 140); i++)
                    {
                        const uint32_t bone = Read32(guest + 136) + 80 * i;
                        s.bones.push_back(NameFrom(bone));
                        s.rest.push_back({ { number(bone + 16), number(bone + 20), number(bone + 24), number(bone + 28) }, { number(bone + 32), number(bone + 36), number(bone + 40) }, 1.0f });
                        s.parents.push_back(int32_t(Read32(bone + 64)));
                    }
                    for (uint32_t i = 0; i < Read32(guest + 216); i++) // its levels of detail; their other sets of weights are 144 bytes each
                    {
                        const uint32_t detail = Read32(Read32(guest + 212) + 4 * i);
                        s.details.push_back({ bytes(detail + 36), {}, false });
                        for (uint32_t k = 0; k < Read32(detail + 240); k++)
                            s.details.back().of_weights.push_back(bytes(Read32(detail + 236) + 144 * k + 128));
                        // 827090CC: lwz r6,140(r11) / stw r6,16(r8). The component's copy is a whole word, of which the scripts see the first byte.
                        s.details.back().whole_weights = Read32(detail + 240) && Read32(Read32(detail + 236) + 140) == 1;
                    }
                    s.each_with_triangles = Read32(guest + 328) != 0;
                }
            for (const auto& [guest, native] : m_to_native)
                if (GuestPath(Read32(guest + 52)) == u"Engine.Model") // 60: its Engine.Polys, with a list of polygons at 60, 328 bytes each
                    if (const uint32_t polygons = Read32(guest + 60); polygons && Read32(polygons + 64) != 0)
                    {
                        std::vector<Native::Vector>& corners = m_engine.brushes[native];
                        for (uint32_t i = 0; i < Read32(polygons + 64); i++)
                        {
                            const uint32_t polygon = Read32(polygons + 60) + 328 * i; // its corners at 48, or elsewhere if they are many
                            const uint32_t first = Read32(polygon + 240) ? Read32(polygon + 240) : polygon + 48;
                            for (uint32_t k = 0; k < Read32(polygon + 244); k++)
                                corners.push_back({ number(first + 12 * k), number(first + 12 * k + 4), number(first + 12 * k + 8) });
                        }
                    }
            FillGrounds();
            m_engine.scene = Read32(Read32(kWorld) + 64);
            PlantTree();
            std::printf("%zu components to run into, %zu meshes\n", m_engine.tree.Size(), m_engine.meshes.size());
        }

        // ---- Solid bodies ----
        // What is known of a body of the original, asked from its PhysX actor by its own functions
        struct BodyFacts
        {
            Native::Matrix place;
            float mass = 0;
            bool moves = false, led = false, solid = false, fast = false, awake = false;
            Native::Vector velocity, spin;
            uint32_t shapes = 0, is = 0, meets = 0;
        };
        static uint32_t AskBody(PPCContext& ctx, uint32_t of, uint32_t function)
        {
            const uint32_t address = Read32(Read32(of) + function);
            uint8_t* base = GuestMemory::Base();
            RunOriginal(ctx, PPC_LOOKUP_FUNC(base, address));
            return ctx.r3.u32;
        }
        static Native::Matrix PlaceFrom(const std::array<float, 12>& at) // 82770010, the other way
        {
            Native::Matrix r;
            for (size_t i = 0; i < 3; i++)
                for (size_t k = 0; k < 3; k++)
                    r.m[i][k] = at[3 * k + i];
            for (size_t k = 0; k < 3; k++)
                r.m[3][k] = at[9 + k] * 50.0f;
            r.m[3][3] = 1.0f;
            return r;
        }
        static std::string PlaceDifference(const char* what, const Native::Matrix& original, const Native::Matrix& native)
        {
            for (size_t i = 0; i < 4; i++)
                for (size_t k = 0; k < 3; k++)
                    if (const float a = original.m[i][k], b = native.m[i][k]; !(std::fabs(a - b) <= (i == 3 ? 0.02f + std::fabs(a) * 1e-6f : 1e-3f)))
                        return std::format(" {} {} {}: original {}, native {};", what, i, k, a, b);
            return "";
        }
        BodyFacts FactsOf(uint32_t actor)
        {
            const auto real = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const uint32_t space = kStackTop - 0x20000;
            const auto ask = [&](uint32_t of, uint32_t function, uint32_t argument) {
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = of, ctx.r4.u64 = argument;
                return AskBody(ctx, of, function);
            };
            const auto fill = [&](uint32_t of, uint32_t function) { // the answer goes to `space`
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = space, ctx.r4.u64 = of;
                AskBody(ctx, of, function);
            };
            BodyFacts r;
            fill(actor, 36); // 8278FD1C
            std::array<float, 12> place;
            for (uint32_t i = 0; i < 12; i++)
                place[i] = real(space + 4 * i);
            r.place = PlaceFrom(place);
            r.moves = ask(actor, 116, 0) & 0xFF; // 8277B530
            if (r.moves)
            {
                r.led = ask(actor, 364, 128) & 0xFF; // 8277B550
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = actor;
                AskBody(ctx, actor, 184); // 8277C5F0
                r.mass = float(ctx.f1.f64);
                PPCContext& how = NewContext(); // what 82AFC0D0 sets with function 248
                how.r3.u64 = actor;
                AskBody(how, actor, 252);
                r.fast = how.f1.f64 < 1e30;
                fill(actor, 232); // 8277B6B8, 8277B768. One that is led keeps it when it is let go
                r.velocity = { real(space) * 50.0f, real(space + 4) * 50.0f, real(space + 8) * 50.0f };
                fill(actor, 236);
                r.spin = { real(space), real(space + 4), real(space + 8) };
            }
            r.solid = !(ask(actor, 108, 1) & 0xFF);
            r.awake = r.moves && !(ask(actor, 320, 0) & 0xFF); // 8278EB60
            r.shapes = ask(actor, 76, 0);
            if (r.shapes)
            {
                fill(Read32(ask(actor, 80, 0)), 144);
                r.is = Read32(space), r.meets = Read32(space + 8);
            }
            return r;
        }
        void FillBodies()
        {
            const uint32_t scene = Read32(kWorld) ? Read32(Read32(kWorld) + 368) : 0;
            if (!scene)
                return;
            m_engine.solid_scene = int32_t(Read32(scene + 112));
            m_engine.spare_bodies = m_spare_bodies = SparesFrom(376), m_engine.spare_joints = m_spare_joints = SparesFrom(388);
            for (const auto& [guest, native] : m_to_native)
            {
                const std::u16string kind = GuestPath(Read32(guest + 52));
                if (kind == u"Engine.RB_BodyInstance" && Read32(guest + 96))
                    m_bodies[native] = FactsOf(Read32(guest + 96));
                if (kind == u"Engine.PhysicsAsset" && Read32(guest + 160))
                {
                    auto& apart = m_engine.apart[native];
                    EachPlace(Read32(guest + 160) + 92, 20, [&](uint32_t at) { apart.push_back({ int32_t(Read32(at)), int32_t(Read32(at + 4)) }); });
                }
            }
            m_engine.solid = std::make_shared<Native::SolidBodies>();
            m_engine.solid->adopt = [this](const ScriptObject& instance, Native::SolidBody& body) {
                using Kind = Native::SolidBody::Kind;
                const BodyFacts& facts = m_bodies.at(&instance);
                body.place = facts.place, body.solid = facts.solid, body.is = facts.is, body.meets = facts.meets;
                body.velocity = facts.velocity, body.spin = facts.spin, body.fast = facts.fast, body.awake = facts.awake;
                body.kind = !facts.moves ? Kind::Still : facts.led ? Kind::Led : Kind::Free;
                if (m_from_bodies || Native::Field<bool>(m_machine, const_cast<ScriptObject&>(instance), u"bPushBody")) // the person may have become narrower since; and a force does more to what is lighter
                    body.mass = facts.mass;
            };
            std::printf("%zu solid bodies, scene %d\n", m_bodies.size(), m_engine.solid_scene);
        }
        std::vector<ScriptObject*> SparesFrom(uint32_t list) // that the world keeps, 827A5AA0
        {
            std::vector<ScriptObject*> r;
            if (const uint32_t world = Read32(kWorld))
                for (uint32_t i = 0; i < Read32(world + list + 4); i++)
                    r.push_back(ObjectFrom(Read32(world + list) + 4 * i));
            return r;
        }
        void ForgetBodies()
        {
            m_engine.spare_bodies = m_spare_bodies, m_engine.spare_joints = m_spare_joints;
            if (!m_engine.solid)
                return;
            Native::SolidBodies& all = *m_engine.solid;
            for (const auto& [instance, id] : all.of)
                all.world.Remove(id);
            for (const auto& [instance, family] : all.families)
                all.world.Forget(family);
            all.of.clear(), all.families.clear(), all.joints.clear(), all.springs.clear(), all.pushes.clear(), all.slides.clear(); // the joints went with their bodies
        }
        // PhysX makes its own bodies with fewer faces out of these, whose volume is not worked out as finely here
        bool OfHulls(ScriptObject& instance)
        {
            ScriptObject* of = Native::Field<ScriptObject*>(m_machine, instance, u"OwnerComponent");
            if (!of || !m_program.IsA(of->type->id, m_program.Find(u"Engine.StaticMeshComponent")))
                return false;
            const auto mesh = m_engine.meshes.find(Native::Field<ScriptObject*>(m_machine, *of, u"StaticMesh"));
            return mesh != m_engine.meshes.end() && mesh->second.bodies && Native::Inside(m_machine, *mesh->second.bodies, u"AggGeom").Get<ScriptArray>(u"ConvexElems").count > 0;
        }
        // What is different about a body, if anything
        std::string BodyDifference(ScriptObject& instance)
        {
            const uint32_t actor = Read32(m_to_guest.at(&instance) + 96);
            const auto at = m_engine.solid->of.find(&instance);
            const bool native = Native::Inside(m_machine, instance, u"BodyData").Get<int32_t>(u"Dummy") != 0;
            if ((actor != 0) != native)
                return native ? "is there on the native side only" : "is there in the original only";
            if (!actor || at == m_engine.solid->of.end()) // or nothing asked for it
                return "";
            const BodyFacts facts = FactsOf(actor);
            const Native::SolidWorld& world = m_engine.solid->world;
            const Native::SolidWorld::Id id = at->second;
            std::string r = PlaceDifference("place", facts.place, world.PlaceOf(id));
            const auto led = g_led.find(actor);
            if (const auto goal = world.GoalOf(id); goal.has_value() != (led != g_led.end()))
                r += PlaceDifference("", facts.place, goal ? *goal : PlaceFrom(led->second)).empty() ? "" : // it is there already, but for the last bits
                          goal ? " only the native one goes somewhere;" : " only the original goes somewhere;";
            else if (goal)
                r += PlaceDifference("goal", PlaceFrom(led->second), *goal), m_bodies_led++;
            if (facts.moves == world.IsStill(id))
                r += facts.moves ? " only the original moves;" : " only the native one moves;";
            else if (facts.moves && facts.led == world.IsFree(id))
                r += facts.led ? " only the original is led;" : " only the native one is led;";
            else if (facts.moves && !facts.led)
            {
                const auto apart = [](const Native::Vector& a, const Native::Vector& b, float by) { return !(std::fabs(a.x - b.x) <= by && std::fabs(a.y - b.y) <= by && std::fabs(a.z - b.z) <= by); };
                // A spin around another place than the centre of mass gives speed, and the two libraries find centres that are a few thousandths of a unit apart
                const float turns = std::sqrt(facts.spin.x * facts.spin.x + facts.spin.y * facts.spin.y + facts.spin.z * facts.spin.z);
                if (const Native::Vector now = world.VelocityOf(id); apart(facts.velocity, now, 0.01f + 0.003f * turns))
                    r += std::format(" velocity: original {} {} {}, native {} {} {};", facts.velocity.x, facts.velocity.y, facts.velocity.z, now.x, now.y, now.z);
                if (const Native::Vector now = world.SpinOf(id); apart(facts.spin, now, 0.001f))
                    r += std::format(" spin: original {} {} {}, native {} {} {};", facts.spin.x, facts.spin.y, facts.spin.z, now.x, now.y, now.z);
                if (facts.fast != world.IsFast(id))
                    r += facts.fast ? " only the original is fast;" : " only the native one is fast;";
                m_bodies_free++;
            }
            if (facts.solid != world.IsSolid(id))
                r += facts.solid ? " only the original is solid;" : " only the native one is solid;";
            if (const float mass = world.MassOf(id); facts.moves && !world.IsStill(id) && !(std::fabs(mass - facts.mass) <= (OfHulls(instance) ? 0.1f : 0.01f) * facts.mass))
                r += std::format(" mass: original {}, native {};", facts.mass, mass);
            if (const auto [is, meets] = world.KindOf(id); is != facts.is || meets != facts.meets)
                r += std::format(" is and meets: original {:08X} {:08X}, native {:08X} {:08X};", facts.is, facts.meets, is, meets);
            m_bodies_compared++;
            return r;
        }

        // An Engine.Terrain: a byte for each place at 480, layers of 56 bytes at 552. An Engine.TerrainComponent: boxes of 40 bytes at 564, corners at 576
        void FillGrounds()
        {
            const auto number = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto vector = [&](uint32_t at) { return Native::Vector{ number(at), number(at + 4), number(at + 8) }; };
            const auto bytes = [](uint32_t list) {
                const uint8_t* first = GuestMemory::Base() + Read32(list);
                return std::vector<uint8_t>(first, first + Read32(list + 4));
            };
            for (const auto& [guest, native] : m_to_native)
                if (GuestPath(Read32(guest + 52)) == u"Engine.Terrain")
                {
                    Native::Ground& g = m_engine.grounds[native];
                    g.width = int32_t(Read32(guest + 620)), g.height = int32_t(Read32(guest + 624)), g.detail = int32_t(Read32(guest + 576));
                    g.places = bytes(guest + 480);
                    for (uint32_t i = 0; i < Read32(guest + 556); i++)
                    {
                        const uint32_t layer = Read32(guest + 552) + 56 * i;
                        g.layers.push_back({ ObjectFrom(layer + 44), int32_t(Read32(layer + 16)), bytes(layer + 4) });
                    }
                }
            for (const auto& [guest, native] : m_to_native)
                if (GuestPath(Read32(guest + 52)) == u"Engine.TerrainComponent")
                {
                    Native::GroundPart& part = m_engine.ground_parts[native];
                    if (const auto ground = m_engine.grounds.find(ObjectFrom(guest + 40)); ground != m_engine.grounds.end())
                        part.ground = &ground->second;
                    part.x = int32_t(Read32(guest + 508)), part.y = int32_t(Read32(guest + 512)), part.width = int32_t(Read32(guest + 524));
                    for (uint32_t i = 0; i < Read32(guest + 568); i++)
                    {
                        const uint32_t node = Read32(guest + 564) + 40 * i;
                        Native::GroundNode& made = part.nodes.emplace_back(Native::GroundNode{ vector(node), vector(node + 12), Read32(node + 28) != 0 });
                        for (uint32_t k = 0; k < 4; k++)
                            made.parts[k] = GuestMemory::Read16(node + 32 + 2 * k);
                    }
                    for (uint32_t i = 0; i < Read32(guest + 580); i++)
                        part.points.push_back(vector(Read32(guest + 576) + 12 * i));
                }
            std::printf("%zu pieces of ground in %zu parts\n", m_engine.grounds.size(), m_engine.ground_parts.size());
            LoadFaces();
        }

        // How often each statistic counted somebody: a map of names and numbers
        std::map<ScriptName, int32_t> CountsFrom(uint32_t map)
        {
            std::map<ScriptName, int32_t> counts;
            for (uint32_t i = 0, at = Read32(map); i < Read32(map + 4); i++, at += 20)
                counts[NameFrom(at)] = int32_t(Read32(at + 8));
            return counts;
        }

        void Replant()
        {
            if (!SameActors(m_engine.levels, m_levels))
                m_engine.levels = m_levels;
            if (m_engine.sounds != m_sounds)
                m_engine.sounds = m_sounds;
            if (m_engine.mixer != m_mixer)
                m_engine.mixer = m_mixer;
            m_engine.surroundings = m_surroundings, m_engine.still_lights = m_still_lights, m_engine.moving_lights = m_moving_lights, m_engine.light_seed = m_light_seed;
            if (!m_counted)
            {
                m_counted.emplace();
                for (const auto& [at, object] : m_by_address)
                    if (object->type && m_to_guest.contains(object) && m_to_guest.at(object) == at && !m_world.IsClassDefault(*object) && m_program.IsA(object->type->id, m_program.Find(u"SHGame.SHPawn")))
                        if (auto counts = CountsFrom(at + Guest(*object->type->by_name.at({ m_world.Names().Index(u"m_Statistics"), 0 })).offset); !counts.empty())
                            m_counted->emplace(object, std::move(counts));
            }
            m_engine.counted = *m_counted;
            m_engine.memories.clear(), m_engine.marks_on.clear(), m_engine.marks_made = int32_t(Read32(kMarksMade)), m_engine.controllers_made = m_engine.world ? int32_t(Read32(Read32(kWorld) + 344)) : 0; // 82541404: lwz r9,344(r3)
            if (m_engine.tree.Changes() != m_tree_as_planted)
                PlantTree();
            if (!m_loose_emitters)
                LoadEffects();
            PutFacesBack();
        }

        using Check = std::function<void(const ObjectVariable&, const std::string&, uint32_t, std::byte*)>;
        using Differ = std::function<void(const std::string&, const std::string&, const std::string&)>;

        // ---- Faces that move ----
        // FxName: what it refers to refers to its text (its letters at 8, how many at 16). 830294F0
        static std::string FaceNameAt(uint32_t at)
        {
            const uint32_t name = Read32(at), text = name ? Read32(name) : 0;
            return text ? std::string(reinterpret_cast<const char*>(GuestMemory::Base() + Read32(text + 8)), Read32(text + 16)) : std::string();
        }
        // The groups of a face as 8302CA88 looks through them, by where they are: 24664 its own, 24684 and 24692 the others, 24696 the mounted ones in a ring
        static std::vector<uint32_t> FaceGroupsAt(uint32_t face, bool mounted)
        {
            std::vector<uint32_t> groups;
            if (const uint32_t ring = Read32(face + 24696); mounted && ring)
                for (uint32_t one = Read32(ring + 20); one != ring; one = Read32(one + 20))
                    groups.push_back(one);
            if (!mounted)
            {
                groups.push_back(face + 24664);
                for (uint32_t i = 0; i < Read32(face + 24692); i++)
                    groups.push_back(Read32(face + 24684) + 20 * i);
            }
            return groups;
        }
        // Reads the files of the faces in memory from the packages, and looks whether the original made the same of them.
        void LoadFaces()
        {
            const auto real = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto bits = [](float x) { return std::bit_cast<uint32_t>(x); };
            size_t read = 0, animations = 0, keys = 0;
            for (const auto& [guest, native] : m_to_native)
            {
                const std::u16string kind = GuestPath(Read32(guest + 52));
                const bool is_face = kind == u"Engine.FaceFXAsset", is_set = kind == u"Engine.FaceFXAnimSet";
                const uint32_t there = is_face || is_set ? Read32(guest + 64) : 0;
                if (!there)
                    continue;
                const std::u16string path = Folded(GuestPath(guest));
                std::string wrong = "its file is in none of the packages";
                for (uint32_t p = 0; p < m_program.PackageCount() && !wrong.empty(); p++)
                {
                    const Native::Package& package = m_program.PackageAt(p);
                    for (size_t i = 0; i < package.Exports().size() && !wrong.empty(); i++)
                    {
                        if (package.ClassName(package.Exports()[i]) != kind.substr(7) || !path.ends_with(Folded(package.Path(int32_t(i) + 1))))
                            continue;
                        const std::span<const uint8_t> data = package.Data(package.Exports()[i]);
                        static constexpr uint8_t kMark[] = { 'F', 'A', 'C', 'B' };
                        const auto at = std::search(data.begin(), data.end(), std::begin(kMark), std::end(kMark));
                        if (at == data.end())
                            continue;
                        const auto file = data.subspan(size_t(at - data.begin()));
                        wrong.clear();
                        const auto differs = [&](bool differ, const std::string& what) {
                            if (differ && wrong.empty())
                                wrong = what;
                        };
                        const auto group = [&](const Native::FaceGroup& g, uint32_t place) {
                            differs(FaceNameAt(place + 4) != g.name || Read32(place + 16) != g.animations.size(), "group " + g.name);
                            for (size_t k = 0; k < g.animations.size() && wrong.empty(); k++)
                            {
                                const Native::FaceAnimation& a = g.animations[k];
                                const uint32_t one = Read32(place + 8) + 84 * uint32_t(k);
                                differs(FaceNameAt(one + 4) != a.name || Read32(one + 20) != a.curves.size() || real(one + 24) != a.begins || real(one + 28) != a.ends || Read32(one + 48) != 0, "animation " + a.name);
                                const uint32_t sound = Read32(one + 80), sounds = guest + (is_face ? 116 : 92);
                                differs(sound != (a.sound < Read32(sounds + 4) ? Read32(Read32(sounds) + 4 * a.sound) : 0), "the sound of " + a.name);
                                animations++;
                                for (size_t j = 0; j < a.curves.size() && wrong.empty(); j++)
                                {
                                    const Native::FaceCurve& c = a.curves[j];
                                    const uint32_t curve = Read32(one + 12) + 32 * uint32_t(j);
                                    differs(FaceNameAt(curve + 4) != c.name || Read32(curve + 20) != c.keys.size() || Read32(curve + 28) != c.kind || int32_t(Read32(curve + 24)) != c.last, "curve " + c.name + " of " + a.name);
                                    for (size_t n = 0; n < c.keys.size() && wrong.empty(); n++, keys++)
                                    {
                                        const uint32_t key = Read32(curve + 12) + 20 * uint32_t(n);
                                        differs(real(key) != c.keys[n].time || real(key + 4) != c.keys[n].value || real(key + 8) != c.keys[n].slope_in || real(key + 12) != c.keys[n].slope_out, "a key of " + c.name);
                                    }
                                }
                            }
                        };
                        try
                        {
                            if (is_set)
                            {
                                auto set = std::make_shared<Native::FaceSet>(Native::ReadFaceSet(file, native));
                                const uint32_t list = Read32(guest + 64);
                                m_face_set_group = 0; // 8302FFF8 says where its group is
                                PPCContext& ctx = NewContext();
                                ctx.r3.u64 = list;
                                RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FFF8));
                                m_face_set_group = ctx.r3.u32;
                                group(set->group, m_face_set_group);
                                Native::FacesOf(m_engine).sets[native] = set;
                            }
                            else
                            {
                                auto face = std::make_shared<Native::FaceActor>(Native::ReadFace(file, native));
                                differs(FaceNameAt(there + 4) != face->name || Read32(there + 24) != face->bones.size() || Read32(there + 68) != face->nodes.size() || Read32(there + 24692) != face->groups.size(), "how much there is of it");
                                const auto pose = [&](uint32_t place, const Native::FacePose& pose) {
                                    const std::array<float, 7> mine{ pose.place.x, pose.place.y, pose.place.z, pose.turn.w, pose.turn.x, pose.turn.y, pose.turn.z };
                                    for (uint32_t k = 0; k < 7; k++)
                                        differs(Read32(place + 4 * k) != bits(mine[k]), "a pose");
                                };
                                for (size_t k = 0; k < face->bones.size() && wrong.empty(); k++)
                                {
                                    const Native::FaceBone& b = face->bones[k];
                                    const uint32_t bone = Read32(there + 16) + 88 * uint32_t(k);
                                    differs(FaceNameAt(bone + 4) != b.name || Read32(bone + 84) != b.poses.size(), "bone " + b.name);
                                    pose(bone + 8, b.rest);
                                    differs(real(bone + 48) != b.back.w || real(bone + 52) != b.back.x || real(bone + 56) != b.back.y || real(bone + 60) != b.back.z, "how " + b.name + " is turned back");
                                    for (size_t n = 0; n < b.poses.size() && wrong.empty(); n++)
                                    {
                                        const uint32_t one = Read32(bone + 76) + 52 * uint32_t(n);
                                        differs(Read32(one) != b.poses[n].first, "a pose of another node");
                                        pose(one + 12, b.poses[n].second);
                                    }
                                }
                                for (size_t k = 0; k < face->nodes.size() && wrong.empty(); k++)
                                {
                                    const Native::FaceNode& n = face->nodes[k];
                                    const uint32_t node = Read32(there + 60) + 72 * uint32_t(k);
                                    differs(Read32(node) != n.kind || Read32(node + 36) != n.joins || real(node + 8) != n.least || real(node + 12) != n.one_over_least || real(node + 16) != n.most || real(node + 20) != n.one_over_most || Read32(node + 56) != n.links.size(), "node " + n.name);
                                    for (size_t j = 0; j < n.links.size() && wrong.empty(); j++)
                                    {
                                        const uint32_t link = Read32(node + 48) + 20 * uint32_t(j);
                                        differs(Read32(link) != n.links[j].from || Read32(link + 4) != n.links[j].function || Read32(link + 16) != n.links[j].numbers.size(), "a link to " + n.name);
                                        for (size_t q = 0; q < n.links[j].numbers.size() && wrong.empty(); q++)
                                            differs(real(Read32(link + 8) + 4 * uint32_t(q)) != n.links[j].numbers[q], "a link's number of " + n.name);
                                    }
                                }
                                const std::vector<uint32_t> groups = FaceGroupsAt(there, false);
                                group(face->own, groups[0]);
                                for (size_t k = 0; k < face->groups.size() && wrong.empty(); k++)
                                    group(face->groups[k], groups[k + 1]);
                                Native::FacesOf(m_engine).faces[native] = face;
                            }
                        }
                        catch (const std::exception& e)
                        {
                            wrong = e.what();
                        }
                    }
                }
                if (wrong.empty())
                    read++;
                else
                    std::printf("DIFFERENT: the face file %s: %s\n", Plain(GuestPath(guest)).c_str(), wrong.c_str());
            }
            for (const auto& [guest, native] : m_to_native)
                if (native->type && m_program.IsA(native->type->id, m_program.Find(u"Engine.SkeletalMeshComponent")) && m_to_guest.at(native) == guest)
                    if (const uint32_t worn = Read32(guest + 1424))
                        for (const auto& [asset, face] : Native::FacesOf(m_engine).faces)
                            if (Read32(m_to_guest.at(asset) + 64) == Read32(worn + 8))
                                m_faces_worn.emplace_back(native, face);
            std::printf("%zu face files with %zu animations of %zu keys, the same in memory\n", read, animations, keys);
            PutFacesBack();
        }
        uint32_t m_face_set_group = 0;
        std::vector<std::pair<const ScriptObject*, std::shared_ptr<Native::FaceActor>>> m_faces_worn;

        // As they are in memory now
        void PutFacesBack()
        {
            if (!m_engine.faces)
                return;
            Native::Faces& all = *m_engine.faces;
            for (const auto& [c, face] : all.worn)
                if (face.plays)
                    for (Native::FaceCurve& curve : face.plays->curves)
                        curve.last = -1;
            all.worn.clear(), all.registers.clear();
            for (const auto& [asset, face] : all.faces)
            {
                const uint32_t there = Read32(m_to_guest.at(asset) + 64);
                face->found = GuestMemory::Base()[there + 8] == 0;
                face->mounted.clear();
                for (Native::FaceNode& n : face->nodes)
                    n.value = n.led = n.asked = 0, n.how = 0;
                for (size_t i = 0; i < face->bones.size(); i++)
                    face->bones[i].bone = int32_t(Read32(Read32(there + 16) + 88 * uint32_t(i) + 64));
                for (const auto& [a, g] : m_face_played)
                    if (g == face.get())
                        for (Native::FaceCurve& c : a->curves)
                            c.last = -1;
            }
            m_face_played.clear();
            for (const auto& [c, face] : m_faces_worn)
                all.worn[c].Wear(face);
        }
        std::vector<std::pair<Native::FaceAnimation*, const Native::FaceActor*>> m_face_played;

        // What only the engine knows of a mesh's face, on both sides
        void CompareFace(uint32_t at, const ScriptObject& c, const Differ& differ)
        {
            const uint32_t there = Read32(at + 1424);
            const Native::WornFace* const face = Native::FaceOn(m_engine, c);
            if (!there != !face)
                return differ("the face", there ? "there" : "none", face ? "there" : "none");
            if (!face)
                return;
            const auto same = [&](const std::string& what, uint32_t place, auto native) {
                const uint32_t original = Read32(place), mine = std::bit_cast<uint32_t>(native);
                if (original != mine && !(std::is_same_v<decltype(native), float> && std::isnan(std::bit_cast<float>(original)) && std::isnan(std::bit_cast<float>(mine))))
                    differ("the face's " + what, std::format("{:08X} ({})", original, std::bit_cast<float>(original)), std::format("{:08X} ({})", mine, std::bit_cast<float>(mine)));
            };
            same("state", there + 48, face->state), same("time", there + 36, face->at), same("wait", there + 40, face->waits);
            const uint64_t since = std::bit_cast<uint64_t>(face->since);
            same("beginning", there + 28, uint32_t(since >> 32)), same("beginning's end", there + 32, uint32_t(since));
            const auto truth = [&](const std::string& what, uint32_t place, bool native) {
                if ((GuestMemory::Base()[place] != 0) != native)
                    differ("whether the face's " + what, std::to_string(GuestMemory::Base()[place]), std::to_string(native));
            };
            truth("sound has begun", there + 44, face->sounds), truth("animation begins at once", there + 45, face->at_once), truth("nodes know what was", there + 64, face->changed);
            for (const auto& [place, name] : { std::pair(there + 20, &face->animation), std::pair(there + 16, &face->group) })
                if (const std::string original = FaceNameAt(place); original != *name && !(original == "NAME_None" && name->empty()))
                    differ("what the face plays", original, *name);
            if ((Read32(there + 24) != 0) != (face->plays != nullptr))
                differ("whether the face plays anything", std::to_string(Read32(there + 24)), std::to_string(face->plays != nullptr));
            if (Read32(there + 60) != face->registers.size())
                return differ("the face's registers", std::to_string(Read32(there + 60)), std::to_string(face->registers.size()));
            const uint32_t actor = Read32(there + 8);
            for (uint32_t i = 0; i < face->registers.size(); i++)
            {
                const uint32_t r = Read32(there + 52) + 48 * i, n = Read32(actor + 60) + 72 * i;
                const Native::FaceRegister& mine = face->registers[i];
                const Native::FaceNode& node = face->actor->nodes[i];
                const std::string of = " of " + node.name;
                same("register's value" + of, r, mine.value), same("register's start" + of, r + 4, mine.from), same("register's end" + of, r + 8, mine.to), same("register's next end" + of, r + 12, mine.then);
                same("register's number" + of, r + 16, mine.now), same("register's speed" + of, r + 20, mine.speed), same("register's next speed" + of, r + 24, mine.next_speed), same("register's time" + of, r + 28, mine.since);
                same("change" + of, r + 32, mine.changes_by), same("register's way" + of, r + 36, mine.how), same("register's next way" + of, r + 40, mine.next);
                truth("register" + of + " has begun", r + 44, mine.begun);
                same("value" + of, n + 32, node.value), same("animation" + of, n + 24, node.led), same("number asked" + of, n + 28, node.asked);
            }
            for (uint32_t i = 0; i < face->actor->bones.size(); i++)
                same("bone " + face->actor->bones[i].name, Read32(actor + 16) + 88 * i + 64, face->actor->bones[i].bone);
            std::string original, native;
            for (const uint32_t group : FaceGroupsAt(actor, true))
                original += FaceNameAt(group + 4) + " ";
            for (const Native::FaceGroup& g : face->actor->mounted)
                native += g.name + " ";
            if (original != native)
                differ("the face's mounted animations", original, native);
        }

        void RunFaces(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr size_t kWays = 6;
            const char* const names[kWays] = { "faces that move", "faces that begin to play", "faces that stop", "faces' registers", "faces' animation sets", "faces of meshes that enter" };
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            const auto some = [&](const char16_t* cls) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* o : m_live[m_program.Find(cls)])
                    if (m_to_guest.contains(o))
                        all.push_back(o);
                return all;
            };
            const std::vector<ScriptObject*> sets = some(u"Engine.FaceFXAnimSet"), sounds = some(u"Engine.AudioComponent"), cues = some(u"Engine.SoundCue");
            for (ScriptObject* const object : some(u"Engine.SkeletalMeshComponent"))
            {
                const uint32_t at = m_to_guest.at(object), worn = Read32(at + 1424);
                if (!worn || !Read32(at + 496) || !Read32(at + 76))
                    continue;
                for (uint32_t i = 0; i < 60 * m_rounds; i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    const size_t way = i % 12 < 7 ? 0 : i % 12 - 6;
                    m_shown = bad[way] ? m_show : 0;
                    g_running = names[way] + std::string(" ") + Plain(object->path);
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    g_runs++;
                    ScriptObject* const o = m_machine.Use(object);
                    const auto part = [&] { return float(Pick(10001)) * 0.0001f; };
                    const auto maybe = [&](uint32_t one_of) { return Pick(one_of) == 0; };
                    const uint32_t actor = Read32(worn + 8);
                    const std::shared_ptr<Native::FaceActor> face = Native::FaceOn(m_engine, *o)->actor;
                    const float now = std::bit_cast<float>(Read32(Read32(Read32(at + 76) + 236) + 924));

                    // What it does already
                    const std::vector<uint32_t> groups = FaceGroupsAt(actor, false);
                    std::vector<uint32_t> full;
                    for (uint32_t k = 0; k < groups.size(); k++)
                        if (Read32(groups[k] + 16))
                            full.push_back(k);
                    const bool plays = !full.empty() && Pick(6);
                    const uint32_t group = plays ? full[Pick(uint32_t(full.size()))] : 0, which = plays ? Pick(Read32(groups[group] + 16)) : 0;
                    Native::FaceGroup& of = group ? face->groups[group - 1] : face->own;
                    Native::WornFace made;
                    made.Wear(face);
                    if (plays)
                    {
                        Native::FaceAnimation& a = of.animations[which];
                        made.plays = &a, made.animation = a.name, made.group = of.name, made.state = 1;
                        m_face_played.emplace_back(&a, face.get());
                        made.sounds = Pick(2), made.at_once = maybe(3);
                        if (Pick(8))
                        {
                            made.waits = maybe(2) ? 0.0f : part();
                            made.since = double(now) - double(made.waits) - double(a.begins + (a.ends - a.begins) * (part() * 1.2f - 0.1f));
                        }
                    }
                    for (Native::FaceRegister& r : made.registers)
                        if (maybe(8))
                        {
                            r = { part(), part(), 2 * part() - 0.5f, part(), part(), maybe(3) ? 0.0f : 0.5f + 5 * part(), maybe(2) ? 0.0f : 3 * part(), now - part(), part(), int32_t(Pick(4)), int32_t(Pick(8)) - 1, Pick(4) != 0 };
                        }
                    made.changed = Pick(2);
                    std::vector<std::array<float, 3>> values(face->nodes.size());
                    for (auto& v : values)
                        v = { maybe(3) ? part() * (maybe(4) ? -1.0f : 1.0f) : 0.0f, 0, 0 };
                    const bool found = maybe(2), alone = Pick(2), renews = maybe(2), untouched = maybe(4);
                    ScriptObject* const sound = !sounds.empty() && Pick(3) ? m_machine.Use(sounds[Pick(uint32_t(sounds.size()))]) : nullptr;
                    ScriptObject* const cue = !cues.empty() && Pick(3) ? m_machine.Use(cues[Pick(uint32_t(cues.size()))]) : nullptr;
                    ScriptObject* const set = !sets.empty() && Pick(4) ? m_machine.Use(sets[Pick(uint32_t(sets.size()))]) : nullptr;
                    ScriptObject* const before = !sets.empty() && Pick(2) ? m_machine.Use(sets[Pick(uint32_t(sets.size()))]) : nullptr;
                    const float played = maybe(3) ? 0.0f : 3 * part(), pitch = 0.5f + part();
                    const bool ended = maybe(3), stands = maybe(6);
                    const uint32_t asset = Read32(Read32(at + 496) + 340);
                    ScriptObject* const native_asset = m_machine.Use(m_to_native.at(asset));

                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                        puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                        return puts.back().value->data;
                    };
                    As<uint8_t>(put(*o, u"FaceFXBlendMode")) = alone;
                    As<int32_t>(put(*o, u"bDisableFaceFxTick")) = stands;
                    As<int32_t>(put(*o, u"bIgnoreControllers")) = 1;
                    As<bool>(put(*o, u"bDisableFaceFXMaterialInstanceCreation")) = maybe(3);
                    As<ScriptObject*>(put(*o, u"CachedFaceFXAudioComp")) = sound;
                    if (sound)
                    {
                        As<ScriptObject*>(put(*sound, u"SoundCue")) = maybe(4) ? nullptr : cue;
                        As<float>(put(*sound, u"PlaybackTime")) = played, As<float>(put(*sound, u"CurrentPitchMultiplier")) = pitch, As<bool>(put(*sound, u"bFinished")) = ended;
                    }
                    if (maybe(3)) // the mesh's own materials
                        As<Native::ScriptArray>(put(*o, u"Materials")) = {};

                    // What is asked for
                    std::string animation = "none_such", in_group = "none_such";
                    if (Pick(5))
                    {
                        const Native::FaceGroup* const from = set && Pick(2) ? &Native::FacesOf(m_engine).sets.at(set)->group : full.empty() ? nullptr : [&] {
                            const uint32_t g = full[Pick(uint32_t(full.size()))];
                            return g ? &face->groups[g - 1] : &face->own;
                        }();
                        if (from)
                            in_group = from->name, animation = from->animations.empty() || maybe(6) ? animation : from->animations[Pick(uint32_t(from->animations.size()))].name;
                    }
                    const std::string node = maybe(6) ? "none_such" : face->nodes[Pick(uint32_t(face->nodes.size()))].name;
                    const std::array<float, 4> numbers{ 2 * part() - 0.5f, maybe(3) ? 0.0f : part(), part(), maybe(3) ? 0.0f : part() };
                    const uint8_t how = uint8_t(Pick(5));
                    const bool declared = Pick(6), once = Pick(2), takes_away = Pick(2);
                    const auto wide = [](const std::string& s) { return std::u16string(s.begin(), s.end()); };
                    const auto text = [&](const std::string& s) {
                        const uint32_t string = Allocate(12), letters = Allocate(2 * uint32_t(s.size()) + 2);
                        for (uint32_t k = 0; k < s.size(); k++)
                            GuestMemory::Base()[letters + 2 * k + 1] = uint8_t(s[k]);
                        Write32(string, letters), Write32(string + 4, uint32_t(s.size()) + 1), Write32(string + 8, uint32_t(s.size()) + 1);
                        return string;
                    };
                    const uint32_t animation_there = text(animation), group_there = text(in_group), node_there = text(node), name_there = Allocate(8);
                    const uint32_t owner = Read32(at + 76), scene = Read32(at + 72), matrix = Allocate(64);
                    Native::Matrix parent;
                    for (uint32_t k = 0; k < 16; k++)
                        parent.m[k / 4][k % 4] = std::bit_cast<float>(Read32(at + 352 + 4 * k)), Write32(matrix + 4 * k, Read32(at + 352 + 4 * k));

                    ScriptObject* const its_owner = Native::Field<ScriptObject*>(m_machine, *o, u"Owner");
                    const auto native = [&] {
                        m_engine.search = int32_t(Read32(0x837A99EC));
                        PutNatively(puts);
                        Native::Field<float>(m_machine, *o, u"LastRenderTime") = 1.0e6f;
                        Native::Field<int32_t>(m_machine, *o, u"bRequiredBonesUpToDate") = 0;
                        if (!untouched)
                        {
                            *Native::FaceOn(m_engine, *o) = made;
                            for (size_t k = 0; k < values.size(); k++)
                                face->nodes[k].value = values[k][0];
                            if (found)
                                Native::FacesOf(m_engine).faces.at(native_asset)->found = true;
                        }
                        if (before)
                            Native::MountFaceSet(m_machine, m_engine, *native_asset, before);
                        const auto call = [&](const char16_t* name, const auto&... values) {
                            const Native::ScriptFunction* const f = m_machine.FindFunction(*o, m_machine.NameFrom(name));
                            m_machine.Event(*o, *f, [&](std::byte* block) {
                                size_t k = 0;
                                const auto give = [&]<typename T>(const T& value) { *reinterpret_cast<T*>(block + f->parameters[k++]->offset) = value; };
                                (give(values), ...);
                            });
                        };
                        switch (way)
                        {
                        case 0: Native::PoseMesh(m_machine, m_engine, *o, 0.02f, !stands); break;
                        case 1: m_face_answer = Native::PlayFace(m_machine, m_engine, *o, set, wide(animation), wide(in_group), cue); break;
                        case 2: Native::StopFace(m_machine, m_engine, *o); break;
                        case 3:
                            if (declared)
                                call(u"DeclareFaceFXRegister", wide(node));
                            once ? call(u"SetFaceFXRegister", wide(node), numbers[0], how, numbers[1]) : call(u"SetFaceFXRegisterEx", wide(node), how, numbers[0], numbers[1], numbers[2], numbers[3]);
                            break;
                        case 4: takes_away ? Native::TakeFaceSetAway(m_machine, m_engine, *native_asset, renews ? before : set) : Native::MountFaceSet(m_machine, m_engine, *native_asset, set); break;
                        default:
                            Native::DetachComponent(m_machine, m_engine, *o, renews);
                            Native::AttachComponent(m_machine, m_engine, *o, its_owner, parent);
                        }
                    };
                    uint32_t answer = 0;
                    const auto original = [&] {
                        const auto call = [&](uint32_t function, std::initializer_list<uint32_t> values, std::initializer_list<float> reals = {}) {
                            PPCContext& ctx = NewContext();
                            PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8 };
                            PPCRegister* const real[] = { &ctx.f1, &ctx.f2, &ctx.f3, &ctx.f4 };
                            size_t n = 0;
                            for (const uint32_t value : values)
                                registers[n++]->u64 = value;
                            n = 0;
                            for (const float value : reals)
                                real[n++]->f64 = value;
                            const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                            answer = ctx.r3.u32;
                            return failed;
                        };
                        PutInOriginal(puts);
                        Write32(at + 464, std::bit_cast<uint32_t>(1.0e6f)), Write32(at + 924, 0);
                        if (!untouched)
                        {
                            const auto real = [](uint32_t to, float x) { Write32(to, std::bit_cast<uint32_t>(x)); };
                            const uint64_t since = std::bit_cast<uint64_t>(made.since);
                            Write32(worn + 28, uint32_t(since >> 32)), Write32(worn + 32, uint32_t(since));
                            real(worn + 36, made.at), real(worn + 40, made.waits);
                            GuestMemory::Base()[worn + 44] = made.sounds, GuestMemory::Base()[worn + 45] = made.at_once, GuestMemory::Base()[worn + 64] = made.changed;
                            Write32(worn + 48, uint32_t(made.state));
                            if (plays)
                            {
                                const uint32_t a = Read32(groups[group] + 8) + 84 * which;
                                Write32(worn + 24, a), Write32(worn + 20, Read32(a + 4)), Write32(worn + 16, Read32(groups[group] + 4));
                                for (const uint32_t name : { Read32(a + 4), Read32(groups[group] + 4) }) // how many use it
                                    Write32(Read32(name) + 4, Read32(Read32(name) + 4) + 100);
                            }
                            for (uint32_t k = 0; k < made.registers.size(); k++)
                            {
                                const Native::FaceRegister& r = made.registers[k];
                                const uint32_t to = Read32(worn + 52) + 48 * k;
                                real(to, r.value), real(to + 4, r.from), real(to + 8, r.to), real(to + 12, r.then), real(to + 16, r.now), real(to + 20, r.speed), real(to + 24, r.next_speed), real(to + 28, r.since), real(to + 32, r.changes_by);
                                Write32(to + 36, uint32_t(r.how)), Write32(to + 40, uint32_t(r.next)), GuestMemory::Base()[to + 44] = r.begun;
                                real(Read32(actor + 60) + 72 * k + 32, values[k][0]);
                            }
                            if (found)
                                GuestMemory::Base()[actor + 8] = 0;
                        }
                        uint32_t failed = before ? call(0x82936F70, { asset, m_to_guest.at(before) }) : 0;
                        if (failed)
                            return failed;
                        switch (way)
                        {
                        case 0: return call(0x8270EBF8, { at, 0, !stands }, { 0.02f });
                        case 1: return call(0x8270D398, { at, set ? m_to_guest.at(set) : 0, animation_there, group_there, cue ? m_to_guest.at(cue) : 0 });
                        case 2: return call(0x8270D568, { at });
                        case 3:
                            if (declared)
                            {
                                failed = call(0x82362B38, { name_there, Read32(node_there), 0, 1, 1 });
                                failed = failed ? failed : call(0x82937CE8, { name_there });
                            }
                            if (failed)
                                return failed;
                            return once ? call(0x8270D5E0, { at, node_there, 0, how }, { numbers[0], numbers[1] }) : call(0x8270D6D8, { at, node_there, how }, { numbers[0], numbers[1], numbers[2], numbers[3] });
                        case 4: return call(takes_away ? 0x829370B8 : 0x82936F70, { asset, (takes_away && renews ? before : set) ? m_to_guest.at(takes_away && renews ? before : set) : 0 });
                        default:
                            failed = call(0x824ABCD0, { at, renews });
                            return failed ? failed : call(0x824ABBD0, { at, scene, owner, matrix });
                        }
                    };
                    std::string why;
                    m_vectors = true;
                    m_unset = u"Engine.SkeletalMeshComponent.LocalAtoms";
                    m_unset_too = u"Engine.AnimNode.CachedBoneAtoms";
                    const int outcome = Both(names[way], "way " + std::to_string(i) + (untouched ? " untouched" : "") + (found ? " found" : "") + (plays ? " plays" : "") + (before ? " mounted" : ""), *o, round, why, native, original, [&](const Check&, const Differ& differ) {
                        if (way == 1 && (answer != 0) != m_face_answer)
                            differ("whether it plays", std::to_string(answer), std::to_string(m_face_answer));
                    });
                    m_vectors = false;
                    m_unset = m_unset_too = nullptr;
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            }
            for (size_t i = 0; i < kWays; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }
        bool m_face_answer = false;
        // The audio device's list of components, at 92 (8250BF20: addi r3,r3,92 / bl 0x82581108)
        // What the thing that plays sounds keeps in maps (20 or 44 bytes for each thing, bits for those that are there at 12, or
        // elsewhere if there are many) and in its effects. 82509450, 8250E860
        Native::SoundMixer MixerFrom()
        {
            Native::SoundMixer mixer;
            const uint32_t client = Read32(Read32(kEngine) + 1116), device = client ? Read32(client + 220) : 0;
            if (!device)
                return mixer;
            const auto real = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto seconds = [](uint32_t at) { return std::bit_cast<double>(uint64_t(Read32(at)) << 32 | Read32(at + 4)); };
            const auto each = [&](uint32_t map, uint32_t size, const auto& what) {
                const uint32_t bits = Read32(map + 28) ? Read32(map + 28) : map + 12;
                for (uint32_t i = 0; i < Read32(map + 4); i++)
                    if (Read32(bits + 4 * (i / 32)) >> (i % 32) & 1)
                        what(NameFrom(Read32(map) + size * i), Read32(map) + size * i + 8);
            };
            const auto sounds = [&](uint32_t map) {
                Native::ClassSounds all;
                each(map, 44, [&](ScriptName name, uint32_t at) {
                    const uint32_t flags = Read32(at + 24);
                    all[name] = { real(at), real(at + 4), real(at + 8), real(at + 12), real(at + 16), real(at + 20), (flags >> 31) != 0, (flags >> 30 & 1) != 0, (flags >> 29 & 1) != 0,
                        (flags >> 28 & 1) != 0, (flags >> 27 & 1) != 0, (flags >> 26 & 1) != 0 };
                });
                return all;
            };
            const auto equaliser = [&](uint32_t at) {
                Native::Equaliser eq{ seconds(at), {} };
                for (uint32_t i = 0; i < eq.settings.size(); i++)
                    eq.settings[i] = real(at + 8 + 4 * i);
                return eq;
            };
            each(device + 212, 20, [&](ScriptName name, uint32_t at) { mixer.classes[name] = ObjectFrom(at); });
            each(device + 512, 20, [&](ScriptName name, uint32_t at) { mixer.modes[name] = ObjectFrom(at); });
            mixer.before = sounds(device + 272), mixer.now = sounds(device + 332), mixer.plain = sounds(device + 392), mixer.aimed = sounds(device + 452);
            if (const uint32_t effects = Read32(device + 572))
            {
                mixer.eq_mode = ObjectFrom(effects + 196);
                mixer.eq_before = equaliser(effects + 200), mixer.eq_now = equaliser(effects + 236), mixer.eq_aimed = equaliser(effects + 272);
            }
            mixer.clock = seconds(0x837A0FB8); // 82509510: lis r10,-31878 / lfd f0,4024(r10)
            return mixer;
        }
        std::vector<ScriptObject*> SoundsFrom()
        {
            std::vector<ScriptObject*> sounds;
            const uint32_t client = Read32(Read32(kEngine) + 1116), device = client ? Read32(client + 220) : 0;
            for (uint32_t i = 0; device && i < Read32(device + 96); i++)
                sounds.push_back(ObjectFrom(Read32(device + 92) + 4 * i));
            return sounds;
        }
        static bool SameActors(const std::vector<Native::Level>& a, const std::vector<Native::Level>& b)
        {
            return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                              [](const Native::Level& x, const Native::Level& y) { return x.actors == y.actors && x.with_tick == y.with_tick && x.without_tick == y.without_tick; });
        }
        // Which component sits where in the original's tree. A cube (16 bytes) has a list and, at 12, eight smaller ones. 82677FF8
        Native::CollisionTree::Layout LayoutFrom(uint32_t cube)
        {
            Native::CollisionTree::Layout layout;
            for (uint32_t i = 0; i < Read32(cube + 4); i++)
                if (const auto it = m_to_native.find(Read32(Read32(cube) + 4 * i)); it != m_to_native.end() && m_engine.tree.Has(*it->second))
                    layout.here.push_back(it->second);
            if (const uint32_t children = Read32(cube + 12))
                for (uint32_t i = 0; i < 8; i++)
                    layout.children.push_back(LayoutFrom(children + 16 * i));
            return layout;
        }
        void PlantTree()
        {
            m_engine.tree.Clear();
            for (const auto& [component, box, in_one_place] : m_tree)
                m_engine.tree.Add(*component, box, in_one_place);
            m_engine.tree.Arrange(LayoutFrom(Read32(Read32(Read32(kWorld) + 292) + 4)));
            m_tree_as_planted = m_engine.tree.Changes();
        }

        uint32_t GuestIndex(const std::u16string& text)
        {
            if (m_guest_name_index.empty())
                for (uint32_t i = 0, count = Read32(kNames + 4); i < count; i++)
                    if (Read32(Read32(kNames) + 4 * i))
                        m_guest_name_index.emplace(Folded(GuestName(i)), i);
            const auto it = m_guest_name_index.find(Folded(text));
            return it == m_guest_name_index.end() ? ~0u : it->second;
        }

        // Names that the original would only make now, so that what is made up can have them. They stay there
        void GiveNames(const std::vector<std::u16string>& all)
        {
            const uint32_t before_that = std::exchange(g_arena, m_names_arena);
            g_watching = true;
            for (const std::u16string& text : all)
            {
                const uint32_t name = Allocate(8), words = Allocate(uint32_t(2 * text.size() + 2));
                for (uint32_t k = 0; k < text.size(); k++)
                    GuestMemory::Base()[words + 2 * k] = uint8_t(text[k] >> 8), GuestMemory::Base()[words + 2 * k + 1] = uint8_t(text[k]);
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = name, ctx.r4.u64 = words, ctx.r5.u64 = 0, ctx.r6.u64 = 1, ctx.r7.u64 = 1;
                if (RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82362B38)))
                    throw std::runtime_error("the original gives no names");
            }
            g_watching = false;
            for (const auto& [page, old] : g_changed)
            {
                DWORD before;
                VirtualProtect(GuestMemory::Base() + page, kPage, PAGE_READONLY, &before);
            }
            g_changed.clear();
            m_guest_name_index.clear();
            m_names_arena = std::exchange(g_arena, before_that);
        }

        struct GuestVariable
        {
            uint32_t property = 0, offset = 0, element_size = 0, mask = 0;
        };
        const GuestVariable& Guest(const ObjectVariable& v)
        {
            GuestVariable& g = m_variables[v.id];
            if (!g.property)
            {
                const auto it = m_guest_objects.find(Folded(m_program.Path(v.id)));
                if (it == m_guest_objects.end())
                    throw Native::ScriptError("the original has no " + Plain(m_program.Path(v.id)));
                g.property = it->second;
                g.offset = Read32(g.property + 84);
                g.element_size = Read32(g.property + 68);
                g.mask = v.type == VariableType::Bool ? Read32(g.property + 116) : 0;
                if (g.mask && m_program.Path(v.id) == u"SHGame.SHPawnHitEffectBase.UsedHits.UsedHits") // the original writes 1 into this list, and asks for anything but zero
                    g.mask = 1;
            }
            return g;
        }

        ScriptName NameFrom(uint32_t at)
        {
            const uint32_t index = Read32(at);
            auto [it, added] = m_name_to_native.try_emplace(index);
            if (added || index >= m_name_count)
                it->second = m_world.Names().Index(GuestName(index));
            return { it->second, Read32(at + 4) };
        }
        ScriptObject* ObjectFrom(uint32_t at)
        {
            const uint32_t object = Read32(at);
            if (!object)
                return nullptr;
            ScriptObject*& native = m_to_native[object];
            if (!native)
            {
                if (!Read32(object + 40)) // a package
                {
                    native = m_world.Refer(Native::DefinitionId{}, GuestPath(object));
                    m_to_guest[native] = object;
                    return native;
                }
                // Made while the game runs. It can be passed on and compared, nothing else.
                m_foreign.emplace_back(std::make_unique<ScriptObject>());
                native = m_foreign.back().get();
                native->path = GuestPath(object);
                native->loaded = true;
                m_to_guest[native] = object;
            }
            return native;
        }
        std::u16string TextFrom(uint32_t at)
        {
            std::u16string text;
            const uint32_t data = Read32(at), count = Read32(at + 4);
            for (uint32_t i = 0; i + 1 < count && count < 0x100000; i++)
                text += char16_t(GuestMemory::Read16(data + 2 * i));
            return text;
        }

        // One value from the original's memory; `at` is where the element is.
        void Import(const ObjectVariable& v, std::byte* to, uint32_t at)
        {
            switch (v.type)
            {
            case VariableType::Byte: As<uint8_t>(to) = GuestMemory::Base()[at]; break;
            case VariableType::Int: As<int32_t>(to) = int32_t(Read32(at)); break;
            case VariableType::Float: As<float>(to) = std::bit_cast<float>(Read32(at)); break;
            case VariableType::Bool: As<bool>(to) = (Read32(at) & Guest(v).mask) != 0; break;
            case VariableType::Name: As<ScriptName>(to) = NameFrom(at); break;
            case VariableType::String: As<std::u16string>(to) = TextFrom(at); break;
            case VariableType::Map: break;
            case VariableType::Delegate: As<ScriptDelegate>(to) = { ObjectFrom(at), NameFrom(at + 4) }; break;
            case VariableType::Structure:
                if (m_world.Names().Text(v.name) == u"ActiveAliasSet") // points into its object's own list; the native code has the place there, from 1
                {
                    const Native::ObjectType& owner = m_world.Type(m_program.Find(u"OurGameInput.InputAliases"));
                    const auto& list = Guest(*owner.by_name.at({ m_world.Names().Index(u"AliasSets"), 0 }));
                    As<int32_t>(to) = Read32(at) ? int32_t((Read32(at) - Read32(at - Guest(v).offset + list.offset)) / Guest(*owner.by_name.at({ m_world.Names().Index(u"AliasSets"), 0 })->element).element_size) + 1 : 0;
                    break;
                }
                Import(*v.structure, to, at);
                break;
            case VariableType::Array:
            {
                const uint32_t data = Read32(at), count = Read32(at + 4), size = Guest(*v.element).element_size;
                Native::ResizeArray(*v.element, As<ScriptArray>(to), int32_t(count));
                for (uint32_t i = 0; i < count; i++)
                    Import(*v.element, As<ScriptArray>(to).data + size_t(i) * v.element->element_size, data + i * size);
                break;
            }
            default: As<ScriptObject*>(to) = ObjectFrom(at); break;
            }
        }
        void Import(const Native::ObjectType& type, std::byte* to, uint32_t at)
        {
            Each(type, [&](const ObjectVariable& v, uint32_t i) { Import(v, to + v.offset + size_t(i) * v.element_size, at + Guest(v).offset + i * Guest(v).element_size); });
        }
        void Import(ScriptObject& object, uint32_t at)
        {
            Import(*object.type, object.data, at);
            object.pending_kill = (Read32(at + 8) & 1u << 29) != 0;
            object.state.reset();
            if (const uint32_t f = Read32(at + 24))
                object.state = std::make_unique<Native::StateFrame>(StateFrom(f));
        }
        const Native::ScriptState* StateAt(uint32_t node)
        {
            return node ? &m_machine.State(m_program.FindObject(Folded(GuestPath(node)))) : nullptr;
        }
        size_t Statement(uint32_t node, uint32_t code)
        {
            if (!code)
                return Native::StateFrame::kNoCode;
            const Native::ScriptState& state = *StateAt(node);
            m_machine.Prepare(state);
            const uint32_t at = code - Read32(node + 76);
            for (size_t i = 0; i < state.body.code.size(); i++)
                if (state.body.code[i].address == at)
                    return i;
            throw Native::ScriptError("a state's code between two statements");
        }
        Native::StateFrame StateFrom(uint32_t f)
        {
            Native::StateFrame s;
            s.state = StateAt(Read32(f + 40));
            s.code = StateAt(Read32(f + 16));
            s.next = Statement(Read32(f + 16), Read32(f + 24));
            s.probe_mask = Read32(f + 44);
            s.latent_action = GuestMemory::Read16(f + 48);
            s.continued = GuestMemory::Base()[f + 50] != 0;
            for (uint32_t i = 0, data = Read32(f + 52); i < Read32(f + 56); i++, data += 12)
                s.stack.push_back({ StateAt(Read32(data)), StateAt(Read32(data + 4)), Statement(Read32(data + 4), Read32(data + 8)) });
            return s;
        }
        // Whether the same things are under the same names in a map of the original (elements of 20 bytes: name, object, next, chain) as in the lists that a part of a mind has natively.
        bool SameIndex(ScriptObject& o, const std::u16string& path, uint32_t map)
        {
            std::map<std::u16string, ScriptObject*> original, native;
            const auto text = [&](ScriptName n) { return Folded(m_world.Names().Text(n.index)) + u"_" + std::u16string(size_t(n.number), u'#'); };
            for (uint32_t i = 0, at = Read32(map); i < Read32(map + 4); i++, at += 20)
                original[text(NameFrom(at))] = ObjectFrom(at + 8);
            const auto lists = [&](const char16_t* names, const char16_t* things) {
                const ScriptArray &keys = Native::Field<ScriptArray>(m_machine, o, names), &all = Native::Field<ScriptArray>(m_machine, o, things);
                for (int32_t i = 0; i < keys.count && i < all.count; i++)
                    native[text(reinterpret_cast<const ScriptName*>(keys.data)[i])] = reinterpret_cast<ScriptObject* const*>(all.data)[i];
            };
            if (path.ends_with(u"m_ServiceContainer"))
                lists(u"m_ServiceNameBackup", u"m_ServiceBackup");
            else if (path.ends_with(u"m_CommandActionMapping"))
                lists(u"m_CommandBackUp", path.find(u"Complex") != std::u16string::npos ? u"m_StateBackUp" : u"m_ActionBackUp");
            else if (path.ends_with(u"m_DataStore"))
                for (const auto& [name, thing] : m_engine.memories[&o])
                    native[text(name)] = thing;
            else
                for (const char16_t* name : { u"Aiming", u"DirHands", u"DirHead", u"DirBody", u"Position", u"AnimHands", u"AnimHead", u"AnimBody", u"Speech", u"Move", u"Velocity", u"PosHead", u"PosHands", u"PosBody", u"AnimInjury" })
                    if (original.empty())
                        return true; // it did not begin
                    else if (const auto it = o.type->by_name.find({ m_world.Names().Index(u"m_" + std::u16string(name)), 0 }); it != o.type->by_name.end())
                        native[text({ m_world.Names().Index(name), 0 })] = As<ScriptObject*>(o.data + it->second->offset);
            return original == native;
        }
        std::string Show(const Native::StateFrame& f)
        {
            const auto name = [&](const Native::ScriptState* s) { return s ? Plain(m_program.Path(s->id)) : std::string("none"); };
            char text[96];
            std::snprintf(text, sizeof(text), " statement %lld events %08x waits for %u%s", static_cast<long long>(f.next), f.probe_mask, f.latent_action, f.continued ? " continued" : "");
            std::string s = name(f.state) + " code of " + name(f.code) + text;
            for (const auto& w : f.stack)
                s += "; over " + name(w.state) + "/" + name(w.code) + " " + std::to_string(static_cast<long long>(w.next));
            return s;
        }
        template <typename Use> void Each(const Native::ObjectType& type, Use use)
        {
            for (const Native::ObjectType* t = &type; t; t = t->parent)
                for (const ObjectVariable& v : t->variables)
                    for (uint32_t i = 0; i < v.count; i++)
                        use(v, i);
        }

        void Export(const ObjectVariable& v, std::byte* from, uint32_t at)
        {
            const auto put_name = [&](ScriptName n, uint32_t to) {
                Write32(to, GuestIndex(m_world.Names().Text(n.index)));
                Write32(to + 4, n.number);
            };
            const auto address = [&](ScriptObject* o) { return o ? m_to_guest.at(o) : 0; };
            switch (v.type)
            {
            case VariableType::Byte: GuestMemory::Base()[at] = As<uint8_t>(from); break;
            case VariableType::Int: Write32(at, uint32_t(As<int32_t>(from))); break;
            case VariableType::Float: Write32(at, std::bit_cast<uint32_t>(As<float>(from))); break;
            case VariableType::Bool: Write32(at, (Read32(at) & ~Guest(v).mask) | (As<bool>(from) ? Guest(v).mask : 0)); break;
            case VariableType::Name: put_name(As<ScriptName>(from), at); break;
            case VariableType::String:
                if (const std::u16string& s = As<std::u16string>(from); !s.empty())
                {
                    const uint32_t count = uint32_t(s.size()) + 1, data = Allocate(2 * count);
                    for (uint32_t i = 0; i < count; i++)
                        GuestMemory::Write16(data + 2 * i, uint16_t(s.c_str()[i]));
                    Write32(at, data), Write32(at + 4, count), Write32(at + 8, count);
                }
                break;
            case VariableType::Map: break;
            case VariableType::Delegate:
                Write32(at, address(As<ScriptDelegate>(from).object));
                put_name(As<ScriptDelegate>(from).function, at + 4);
                break;
            case VariableType::Structure:
                Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) { Export(m, from + m.offset + size_t(i) * m.element_size, at + Guest(m).offset + i * Guest(m).element_size); });
                break;
            case VariableType::Array:
                if (const ScriptArray& a = As<ScriptArray>(from); a.count)
                {
                    const uint32_t size = Guest(*v.element).element_size, data = Allocate(size * uint32_t(a.count));
                    for (int32_t i = 0; i < a.count; i++)
                        Export(*v.element, a.data + size_t(i) * v.element->element_size, data + uint32_t(i) * size);
                    Write32(at, data), Write32(at + 4, uint32_t(a.count)), Write32(at + 8, uint32_t(a.count));
                }
                break;
            default: Write32(at, address(As<ScriptObject*>(from))); break;
            }
        }

        std::string Show(const ObjectVariable& v, std::byte* p)
        {
            char text[96];
            switch (v.type)
            {
            case VariableType::Byte: return std::to_string(As<uint8_t>(p));
            case VariableType::Int: return std::to_string(As<int32_t>(p));
            case VariableType::Bool: return As<bool>(p) ? "true" : "false";
            case VariableType::Float: std::snprintf(text, sizeof(text), "%.9g(%a)", double(As<float>(p)), double(As<float>(p))); return text;
            case VariableType::Name: return "'" + Plain(m_world.Names().Text(As<ScriptName>(p))) + "'";
            case VariableType::String: return "\"" + Plain(As<std::u16string>(p)) + "\"";
            case VariableType::Delegate: return "delegate " + Plain(m_world.Names().Text(As<ScriptDelegate>(p).function));
            case VariableType::Map: return "map";
            case VariableType::Array:
            {
                std::string s = "[";
                for (int32_t i = 0; i < As<ScriptArray>(p).count && i < 60; i++)
                    s += (i ? ", " : "") + Show(*v.element, As<ScriptArray>(p).data + size_t(i) * v.element->element_size);
                return s + "]";
            }
            case VariableType::Structure:
            {
                std::string s = "{";
                Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) { s += (s.size() > 1 ? ", " : "") + Show(m, p + m.offset + size_t(i) * m.element_size); });
                return s + "}";
            }
            default: return As<ScriptObject*>(p) ? Plain(As<ScriptObject*>(p)->path) : "None";
            }
        }

        // Where two values part.
        std::string Difference(const ObjectVariable& v, std::byte* a, std::byte* b)
        {
            if (v.type == VariableType::Structure)
            {
                std::string s;
                Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) {
                    const size_t at = m.offset + size_t(i) * m.element_size;
                    if (s.empty() && !Same(m, a + at, b + at))
                        s = "." + Plain(m_world.Names().Text(m.name)) + Difference(m, a + at, b + at);
                });
                return s;
            }
            if (v.type == VariableType::Array && As<ScriptArray>(a).count == As<ScriptArray>(b).count)
                for (int32_t i = 0; i < As<ScriptArray>(a).count; i++)
                    if (std::byte *x = As<ScriptArray>(a).data + size_t(i) * v.element->element_size, *y = As<ScriptArray>(b).data + size_t(i) * v.element->element_size;
                        !Same(*v.element, x, y))
                        return "[" + std::to_string(i) + "]" + Difference(*v.element, x, y);
            return ": original " + Show(v, a) + ", native " + Show(v, b);
        }

        // Every bit of a number must be the same; text with its capitals.
        // The console's vector unit has no numbers below 1.2e-38: they become zero, and the native code keeps them. What they add to others
        // is the only difference that is let through, and only where the original works with vectors.
        std::unordered_map<uint64_t, std::u16string> m_paths; // making one takes longer than comparing two values
        // For what a saved game says. The path of what no package has and the native side knows nothing of is written with dots only.
        std::u16string SavedPath(ScriptObject* o)
        {
            try
            {
                return Native::PathOf(m_machine, o);
            }
            catch (const Native::NotWritten&)
            {
                return o->path;
            }
        }
        const std::u16string& PathOf(Native::DefinitionId id)
        {
            const auto [it, made] = m_paths.try_emplace(uint64_t(id.package) << 32 | uint32_t(id.object));
            if (made)
                it->second = m_program.Path(id);
            return it->second;
        }
        static bool BothNothing(float a, float b) { return std::fabs(a - b) < 1e-36f; }

        bool Same(const ObjectVariable& v, std::byte* a, std::byte* b)
        {
            switch (v.type)
            {
            case VariableType::Float:
                return std::bit_cast<uint32_t>(As<float>(a)) == std::bit_cast<uint32_t>(As<float>(b)) || (m_vectors && BothNothing(As<float>(a), As<float>(b))) || (m_from_bodies && AsBodies(As<float>(a), As<float>(b))) || (std::isnan(As<float>(a)) && std::isnan(As<float>(b)));
            case VariableType::String: return As<std::u16string>(a) == As<std::u16string>(b);
            case VariableType::Structure:
            {
                bool same = true;
                Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) {
                    const size_t at = m.offset + size_t(i) * m.element_size;
                    if (m_program.Path(m.id) == u"Engine.SequenceOp.SeqVarLink.CachedProperty") // the original's memory of a search by name
                        return;
                    same = same && Same(m, a + at, b + at);
                });
                return same;
            }
            case VariableType::Array:
            {
                const ScriptArray &x = As<ScriptArray>(a), &y = As<ScriptArray>(b);
                bool same = x.count == y.count;
                for (int32_t i = 0; same && i < x.count; i++)
                    same = Same(*v.element, x.data + size_t(i) * v.element->element_size, y.data + size_t(i) * v.element->element_size);
                return same;
            }
            default: return Native::EqualValues(v, a, b);
            }
        }

        // ---- What native calls change ----
        void Remember(ScriptObject& o)
        {
            auto& blocks = m_before[&o];
            blocks.clear();
            blocks.emplace_back(o.data, std::vector<std::byte>(o.data, o.data + o.type->size));
            m_state_before[&o] = o.state ? Show(*o.state) : "";
            Each(*o.type, [&](const ObjectVariable& v, uint32_t i) { RememberParts(v, o.data + v.offset + size_t(i) * v.element_size, blocks); });
        }
        // The memory that lists and long texts have for themselves. An earlier block holds the pointer to a later one.
        void RememberParts(const ObjectVariable& v, std::byte* p, std::vector<std::pair<const std::byte*, std::vector<std::byte>>>& blocks)
        {
            const auto add = [&](const void* data, size_t size) {
                const auto* bytes = static_cast<const std::byte*>(data);
                blocks.emplace_back(bytes, std::vector<std::byte>(bytes, bytes + size));
            };
            if (v.type == VariableType::Structure)
                Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) { RememberParts(m, p + m.offset + size_t(i) * m.element_size, blocks); });
            else if (v.type == VariableType::String && As<std::u16string>(p).size() > 7)
                add(As<std::u16string>(p).data(), As<std::u16string>(p).size() * 2);
            else if (v.type == VariableType::Array && As<ScriptArray>(p).count > 0)
            {
                const ScriptArray& a = As<ScriptArray>(p);
                add(a.data, size_t(a.count) * v.element->element_size);
                for (int32_t i = 0; i < a.count; i++)
                    RememberParts(*v.element, a.data + size_t(i) * v.element->element_size, blocks);
            }
        }
        bool HasChanged(ScriptObject& o)
        {
            for (const auto& [at, bytes] : m_before[&o])
                if (std::memcmp(at, bytes.data(), bytes.size()) != 0)
                    return true;
            return (o.state ? Show(*o.state) : "") != m_state_before[&o];
        }
        // Of the objects that the native machine reached; a look at all of them at the end shows whether that was enough.
        std::vector<ScriptObject*> ChangedNatively()
        {
            std::sort(m_reached_objects.begin(), m_reached_objects.end());
            m_reached_objects.erase(std::unique(m_reached_objects.begin(), m_reached_objects.end()), m_reached_objects.end());
            std::vector<ScriptObject*> changed;
            for (ScriptObject* o : m_reached_objects)
                if (m_before.contains(o) && HasChanged(*o))
                    changed.push_back(o);
            m_reached_objects.clear();
            return changed;
        }
        // Matches the new objects of both sides, so that references to them can be compared.
        std::string PairNewObjects()
        {
            // The original makes empty packages for the parts of a path that it does not find; nothing uses them.
            // One that is made anew in the place of an old one is no new one.
            // Function 12 of a place answers with an object that nobody keeps (82AF3950 only looks whether there is one). CanBegin says yes or no.
            if (Acts())
                std::erase_if(g_new_objects, [&](uint32_t o) { return Plain(GuestPath(Read32(o + 52))) == "SHGame.SHInteractionExecDesc"; });
            std::erase_if(g_new_objects, [&](uint32_t o) { return m_by_address.contains(o) || Plain(GuestPath(Read32(o + 52))) == "Core.Package"; });
            std::vector<ScriptObject*> made;
            for (const ScriptObject& o : m_world.Made())
                made.push_back(const_cast<ScriptObject*>(&o));
            for (size_t i = 0; i < made.size() && i < g_new_objects.size(); i++)
                if (const std::string theirs = Plain(GuestPath(Read32(g_new_objects[i] + 52))), own = Plain(m_program.Path(made[i]->type->id)); made[i]->type && theirs != own)
                {
                    if (m_list)
                        for (size_t k = 0; k < made.size() || k < g_new_objects.size(); k++)
                            std::printf("    %zu: %s | %s\n", k, k < g_new_objects.size() ? Plain(GuestPath(g_new_objects[k])).c_str() : "", k < made.size() ? Plain(made[k]->path).c_str() : "");
                    return "number " + std::to_string(i) + " is " + theirs + " in " + Plain(GuestPath(Read32(g_new_objects[i] + 40))) + ", native " + own;
                }
            for (size_t i = 0; i < made.size() && i < g_new_objects.size(); i++)
            {
                m_to_native[g_new_objects[i]] = made[i];
                m_to_guest[made[i]] = g_new_objects[i];
            }
            return made.size() == g_new_objects.size() ? "" : "original " + std::to_string(g_new_objects.size()) + ", native " + std::to_string(made.size());
        }
        void CountNamesAgain()
        {
            for (const Native::DefinitionId cls : m_world.TakeNamed())
                m_world.LastNumber(cls) = m_last_numbers[cls];
        }
        void ForgetNewObjects()
        {
            CountNamesAgain();
            for (const ScriptObject& o : m_world.Made())
                m_to_guest.erase(&o);
            for (const uint32_t object : g_new_objects)
                m_to_native.erase(object);
            g_new_objects.clear();
            m_world.ForgetMade();
        }
        void RestoreSettings()
        {
            if (m_settings.Changes() != m_stored_settings.Changes())
                m_settings = m_stored_settings;
        }
        std::u16string GuestText(uint32_t at)
        {
            std::u16string text;
            for (uint32_t i = 0; i + 1 < Read32(at + 4); i++)
                text += char16_t(GuestMemory::Read16(Read32(at) + 2 * i));
            return text;
        }
        // The original's TMap: places at 0, their count at 4, which are used at 12 or, for many, where 28 points to.
        template <typename Use> void EachPlace(uint32_t map, uint32_t size, Use use)
        {
            const uint32_t used = Read32(map + 28) ? Read32(map + 28) : map + 12;
            for (uint32_t i = 0; i < Read32(map + 4); i++)
                if (Read32(used + 4 * (i / 32)) >> (i % 32) & 1)
                    use(Read32(map) + i * size);
        }
        // The settings that the original has in memory, against the native ones. The order inside a list is not looked at here: the values
        // that the default objects read again show it.
        std::string SettingsDifference()
        {
            using Sections = std::map<std::u16string, std::multiset<std::u16string>>;
            Sections original, native;
            const uint32_t all = Read32(0x83790704); // 8236D880: lis r15,-31879 / lwz r3,1796(r15)
            EachPlace(all + 4, 92, [&](uint32_t file) {
                const std::u16string name = Folded(GuestText(file));
                if (name.ends_with(u".ini"))
                    EachPlace(file + 12, 84, [&](uint32_t section) {
                        auto& entries = original[name + u" [" + Folded(GuestText(section)) + u"]"];
                        EachPlace(section + 12, 28, [&](uint32_t entry) {
                            std::u16string key = GuestName(Read32(entry));
                            if (const uint32_t number = Read32(entry + 4))
                                key += u'_' + Native::WideText(std::to_string(number - 1));
                            entries.insert(Folded(key) + u"=" + GuestText(entry + 8));
                        });
                    });
            });
            for (const auto& file : m_settings.Files())
                if (const std::u16string name = Folded(file.name); name.ends_with(u".ini"))
                    for (const auto& [section, s] : file.sections)
                    {
                        auto& entries = native[name + u" [" + Folded(section) + u"]"];
                        for (const auto& [key, value] : s.Entries())
                            entries.insert(Folded(key) + u"=" + value);
                    }
            for (const auto& [a, b, who] : { std::tuple(&original, &native, "original"), std::tuple(&native, &original, "native") })
                for (const auto& [section, entries] : *a)
                {
                    const auto other = b->find(section);
                    if (other == b->end())
                        return Plain(section) + ": " + who + " only";
                    for (const std::u16string& entry : entries)
                        if (entries.count(entry) != other->second.count(entry))
                            return Plain(section) + " " + Plain(entry) + ": " + who + " " + std::to_string(entries.count(entry)) + ", other " + std::to_string(other->second.count(entry));
                }
            return "";
        }
        void Restore(const std::vector<ScriptObject*>& objects)
        {
            for (ScriptObject* o : objects)
            {
                Import(*o, m_to_guest.at(o));
                Remember(*o);
                o->singular = false;
            }
        }

        // ---- Parameters ----
        uint32_t Pick(uint32_t below) { return uint32_t(m_random() % below); }

        // The default object and up to 30 others, those that can be in a state first.
        std::vector<ScriptObject*> SelvesFor(Native::DefinitionId function)
        {
            const auto owner_of = [&](Native::DefinitionId id) {
                return m_program.Resolve(id.package, m_program.PackageAt(id.package).Exports()[size_t(id.object) - 1].outer);
            };
            Native::DefinitionId id = owner_of(function);
            const bool in_state = id && std::holds_alternative<Native::StateDefinition>(m_program.Get(id).what);
            if (in_state)
                id = owner_of(id);
            const auto* c = id ? std::get_if<Native::ClassDefinition>(&m_program.Get(id).what) : nullptr;
            if (!c || c->default_object == 0) // an interface
                return {};
            std::vector<ScriptObject*> selves;
            if (ScriptObject* o = m_world.Refer(id.package, c->default_object); m_before.contains(o))
                selves.push_back(o);
            const auto& live = m_live[id];
            for (const bool with_state : { true, false })
                for (ScriptObject* o : live)
                    if ((o->state != nullptr) == with_state && selves.size() < 31)
                        selves.push_back(o);
            // One object of every class with settings, made or default, in any order.
            if (m_program.Name(function).ends_with(u"SaveConfig") && m_program.Name(function) != u"SHSaveConfig")
            {
                std::map<Native::DefinitionId, ScriptObject*> by_class;
                const auto stands_in = [&](const ScriptObject* o) { // its class is the original's alone, and has settings of its own
                    return Folded(GuestPath(Read32(m_to_guest.at(o) + 52))) != Folded(m_program.Path(o->type->id));
                };
                for (ScriptObject* o : m_defaults)
                    if (std::get<Native::ClassDefinition>(m_program.Get(o->type->id).what).flags & 4 && !stands_in(o))
                        by_class[o->type->id] = o;
                std::erase_if(selves, stands_in);
                m_random.seed(1);
                for (const auto& [cls, o] : by_class)
                    selves.push_back(o);
                std::shuffle(selves.begin(), selves.end(), m_random);
            }
            return selves;
        }

        const std::vector<ScriptObject*>& Candidates(Native::DefinitionId cls)
        {
            const auto [it, added] = m_candidates.try_emplace(cls);
            if (added)
                for (ScriptObject* o : m_defaults)
                    if (m_program.IsA(o->type->id, cls))
                        it->second.push_back(o);
            return it->second;
        }

        // The path of an object or of a class, now and then in the other ways to write it.
        std::u16string PathToFind()
        {
            const ScriptObject& o = *m_defaults[Pick(uint32_t(m_defaults.size()))];
            m_to_find = Pick(3) ? &o : nullptr;
            std::u16string path = m_to_find ? o.path : m_program.Path(o.type->id);
            if (Pick(4) == 0)
                for (char16_t& c : path)
                    c = c >= u'a' && c <= u'z' ? char16_t(c - 32) : c;
            if (Pick(4) == 0)
                path = u"Thing'" + path + u"'";
            return path;
        }

        const ScriptObject* m_to_find = nullptr;

        // Classes at random are mostly ones that a script cannot make; three times out of four it is one that it can.
        void ChooseToMake(size_t parameter, const ObjectVariable& v, std::byte* to)
        {
            const auto flag = [&](ScriptObject& o, const char16_t* name) { return As<bool>(o.data + o.type->by_name.at({ m_world.Names().Index(name), 0 })->offset); };
            if (m_makeable.empty())
                for (const auto& [id, d] : m_program.All())
                    if (const auto* cls = std::get_if<Native::ClassDefinition>(&d.what); cls && !(cls->flags & 1) && m_program.IsA(id, m_program.Find(u"Engine.Actor")))
                        if (ScriptObject* o = m_world.Refer(id.package, cls->default_object); m_before.contains(o) && m_to_guest.contains(m_world.Refer(id.package, id.object)) && !flag(*o, u"bStatic") && !flag(*o, u"bNoDelete"))
                            m_makeable.push_back(o);
            if (parameter == 0)
                m_to_make = nullptr;
            if (parameter == 0 && Pick(4))
            {
                m_to_make = m_makeable[Pick(uint32_t(m_makeable.size()))];
                As<ScriptObject*>(to) = m_world.Refer(m_to_make->type->id.package, m_to_make->type->id.object);
            }
            else if (parameter == 5 && m_to_make && Pick(4)) // the template: none, or one of the same class
            {
                std::vector<ScriptObject*> same{ nullptr };
                for (ScriptObject* o : Candidates(m_to_make->type->id))
                    if (o->type == m_to_make->type)
                        same.push_back(o);
                As<ScriptObject*>(to) = same[Pick(uint32_t(same.size()))];
            }
            else if (v.type == VariableType::Bool && Pick(3))
                As<bool>(to) = true;
        }
        std::vector<ScriptObject*> m_makeable; // their default objects
        ScriptObject* m_to_make = nullptr;

        // The states of the object's class, their labels, and some of the engine's events.
        void ChooseStateNames(const ScriptObject& self)
        {
            m_state_names.clear();
            m_own_states.clear();
            for (const auto& [id, d] : m_program.All())
                    if (std::holds_alternative<Native::StateDefinition>(d.what) &&
                        m_program.IsA(self.type->id, m_program.Resolve(id.package, m_program.PackageAt(id.package).Exports()[size_t(id.object) - 1].outer)))
                    {
                        const Native::ScriptState& s = m_machine.State(id);
                        m_machine.Prepare(s);
                        m_state_names.push_back(s.name);
                        m_own_states.push_back(s.name);
                        for (const auto& [label, at] : s.labels)
                            m_state_names.push_back(label);
                    }
            for (const char16_t* event : { u"Tick", u"Touch", u"BeginState", u"EndState", u"SeePlayer" })
                m_state_names.push_back({ m_world.Names().Index(event), 0 });
            for (auto* names : { &m_state_names, &m_own_states })
                std::erase_if(*names, [&](ScriptName n) { return GuestIndex(m_world.Names().Text(n.index)) == ~0u; });
        }

        void Fill(const ObjectVariable& v, std::byte* to, int depth)
        {
            switch (v.type)
            {
            case VariableType::Byte: As<uint8_t>(to) = uint8_t(Pick(4) ? Pick(6) : Pick(256)); break;
            case VariableType::Int: As<int32_t>(to) = m_small_numbers || Pick(3) ? int32_t(Pick(14)) - 3 : Pick(2) ? int32_t(Pick(200000)) - 100000 : int32_t(m_random()); break;
            case VariableType::Bool: As<bool>(to) = Pick(2) != 0; break;
            case VariableType::Float:
            {
                static constexpr float kEdges[] = { 0.0f, -0.0f, 1.0f, -1.0f, 0.5f, 2.0f, 1e-5f, 1e9f };
                const uint32_t kind = Pick(8);
                const float size = kind < 3 ? 1.0f : kind < 5 ? 10.0f : 5000.0f;
                if (Pick(12) == 0) // one that lies in the middle between two texts
                {
                    As<float>(to) = float(int32_t(Pick(200000)) - 100000) / float(1 << Pick(11));
                    break;
                }
                As<float>(to) = kind == 7 ? kEdges[Pick(8)] : std::uniform_real_distribution<float>(-size, size)(m_random);
                break;
            }
            case VariableType::Name:
                if (m_about_states && Pick(4))
                {
                    const auto& names = m_state_names;
                    if (!names.empty())
                        As<ScriptName>(to) = names[Pick(uint32_t(names.size()))];
                    break;
                }
                // The player's input: what a layer or a set of commands is called
                if (const std::u16string& about = m_world.Names().Text(v.name.index); (about == u"LayerName" || about == u"SetName") && Pick(8))
                {
                    static constexpr const char16_t *kLayers[] = { u"Game", u"Gui", u"Interactions", u"Rules", u"System" }, *kSets[] = { u"Default", u"Pause", u"Cinematic", u"Respawn" };
                    As<ScriptName>(to) = { m_world.Names().Index(about == u"LayerName" ? kLayers[Pick(3) ? 0 : Pick(5)] : kSets[Pick(4)]), 0 };
                    break;
                }
                As<ScriptName>(to) = { m_names[Pick(uint32_t(m_names.size()))].index, Pick(5) ? 0 : Pick(3) }; break;
            case VariableType::String:
            {
                static constexpr char16_t kLetters[] = u"aAbBcC12.,- /\x00E4";
                std::u16string& s = As<std::u16string>(to);
                for (uint32_t i = Pick(4) ? Pick(4) : Pick(12); i > 0; i--)
                    s += kLetters[Pick(uint32_t(std::size(kLetters)) - 1)];
                if (Pick(6) == 0)
                    for (const char c : std::to_string(int32_t(Pick(3000)) - 1000) + (Pick(2) ? ".25" : ""))
                        s += char16_t(c);
                break;
            }
            case VariableType::Structure:
                // Now and then a place near something that can be run into.
                if (depth == 0 && !m_places.empty() && Pick(3) == 0 && m_program.Path(v.structure->id) == u"Core.Object.Vector" && m_world.Names().Text(v.name.index).find(u"xtent") == std::u16string::npos)
                {
                    const Native::Box& box = m_places[Pick(3) ? 0 : Pick(uint32_t(m_places.size()))].first;
                    std::uniform_real_distribution<float> side(-1.5f, 1.5f);
                    const float x = side(m_random), y = side(m_random), z = side(m_random);
                    As<Native::Vector>(to) = { box.centre.x + box.extent.x * x, box.centre.y + box.extent.y * y, box.centre.z + box.extent.z * z };
                    break;
                }
                Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) { Fill(m, to + m.offset + size_t(i) * m.element_size, depth + 1); });
                break;
            case VariableType::Array:
                if (depth < 3)
                {
                    Native::ResizeArray(*v.element, As<ScriptArray>(to), int32_t(Pick(4)));
                    for (int32_t i = 0; i < As<ScriptArray>(to).count; i++)
                        Fill(*v.element, As<ScriptArray>(to).data + size_t(i) * v.element->element_size, depth + 1);
                }
                break;
            case VariableType::Object: case VariableType::Component: case VariableType::Class:
            {
                if (Pick(4) == 0)
                    break;
                if (v.type == VariableType::Component && Pick(3) == 0 && !m_places.empty() && m_world.Names().Text(v.name.index) == u"InComponent")
                {
                    As<ScriptObject*>(to) = m_places[Pick(3) ? 0 : Pick(uint32_t(m_places.size()))].second;
                    break;
                }
                const auto& d = std::get<Native::VariableDefinition>(m_program.Get(v.id).what);
                const bool is_class = v.type == VariableType::Class;
                const Native::DefinitionId cls = m_program.Resolve(v.id.package, is_class ? d.second_detail : d.detail);
                if (!cls)
                    break;
                const auto& all = Candidates(cls);
                if (all.empty())
                    break;
                ScriptObject* o = all[Pick(uint32_t(all.size()))];
                if (is_class)
                    o = m_world.Refer(o->type->id.package, o->type->id.object);
                if (m_to_guest.contains(o))
                    As<ScriptObject*>(to) = o;
                break;
            }
            default: break; // interfaces, delegates and maps stay empty
            }
        }

        std::vector<std::pair<Native::Box, ScriptObject*>> m_places; // of the components in the collision tree, a cylinder first
        struct Planted
        {
            ScriptObject* component;
            Native::Box box;
            bool in_one_place;
        };
        std::vector<Native::Level> m_levels; // as the original has them
        std::vector<ScriptObject*> m_sounds;
        Native::SoundMixer m_mixer;
        std::vector<Planted> m_tree; // as the original has it
        uint64_t m_tree_as_planted = 0;
        std::map<std::string, uint32_t> m_met;
        std::optional<std::unordered_map<const ScriptObject*, std::map<ScriptName, int32_t>>> m_counted; // as in the memory, once it was needed
        uint64_t m_made_actors = 0, m_made_parts = 0;

        // ---- One call on both sides. 1: the same, 0: different, -1: cannot be compared, for the reason `why`. ----
        int Try(const Native::ScriptFunction& f, ScriptObject& self, const std::string& name, uint32_t round, std::string& why)
        {
            m_random.seed(std::hash<std::string>()(name) * 31 + round);
            Block block(*f.type);
            std::optional<Block> result;
            if (f.result)
                result.emplace(*f.result);
            uint64_t left_out = 0;
            if (m_about_states)
                ChooseStateNames(self);
            std::string shown;
            m_to_find = nullptr;
            g_arena = kArena;
            const uint32_t outer = Allocate(0x2000), code = Allocate(0x800), result_at = Allocate(0x800);
            uint32_t at = code;
            try
            {
                for (size_t i = 0; i < f.parameters.size(); i++)
                {
                    const ObjectVariable& v = *f.parameters[i];
                    const auto put = [&](uint8_t byte) { GuestMemory::Base()[at++] = byte; };
                    if ((v.flags & 0x10) != 0 && Pick(3) == 0)
                    {
                        left_out |= uint64_t(1) << i;
                        put(uint8_t(Native::Op::EmptyParameter));
                        shown += (i ? ", -" : "-");
                        continue;
                    }
                    for (uint32_t k = 0; k < v.count; k++)
                    {
                        Fill(v, block.data + v.offset + size_t(k) * v.element_size, 0);
                        if (v.type == VariableType::String && (name == "Core.Object.FindObject" || name == "Core.Object.DynamicLoadObject") && Pick(5))
                            As<std::u16string>(block.data + v.offset) = PathToFind();
                        if (v.type == VariableType::Class && m_to_find && Pick(4)) // a class that it is of
                        {
                            const Native::ObjectType* t = m_to_find->type;
                            for (uint32_t up = Pick(3); up && t->parent; up--)
                                t = t->parent;
                            As<ScriptObject*>(block.data + v.offset) = m_world.Refer(t->id.package, t->id.object);
                        }
                        if (name == "SHGame.SHPawnHitEffectBase.Initialize") // how many scars
                            As<int32_t>(block.data + v.offset) = int32_t(Pick(12)) - 2;
                        ScriptObject* const data = DataForSaving(name);
                        if ((name == "SHGame.Door.Save" || name == "SHGame.Door.Load") && Pick(8))
                        {
                            for (ScriptObject* o : m_defaults)
                                if (o->type->id == m_program.Find(u"SHGame.DoorSaveData"))
                                    As<ScriptObject*>(block.data + v.offset) = o;
                        }
                        else if (data && Pick(12))
                            As<ScriptObject*>(block.data + v.offset) = data;
                        if (name == "Engine.Actor.Spawn")
                            ChooseToMake(i, v, block.data + v.offset);
                        Export(v, block.data + v.offset + size_t(k) * v.element_size, outer + Guest(v).offset + k * Guest(v).element_size);
                    }
                    shown += (i ? ", " : "") + Show(v, block.data + v.offset);
                    if (v.type == VariableType::Bool)
                        put(uint8_t(Native::Op::BoolVariable));
                    put(uint8_t(Native::Op::LocalVariable));
                    for (int shift = 56; shift >= 0; shift -= 8) // 82329CD0: eight bytes in memory, of which the last four count
                        put(uint8_t(uint64_t(Guest(v).property) >> shift));
                }
                GuestMemory::Base()[at] = uint8_t(Native::Op::EndOfParameters);
            }
            catch (const std::exception& e)
            {
                why = e.what();
                return -1;
            }

            std::vector<Put> puts;
            const bool is_map = name == "SHGame.SHMapWorker.Load" || name == "SHGame.SHMap.Load";
            const bool is_save = name.starts_with("SHGame.") && name.ends_with(".Save"), saving = round % 2 != 0;
            if (name.starts_with("SHGame.SHPawnHitEffectBase.") && !m_world.IsClassDefault(self) && round % 5)
                VaryWounds(self, puts);
            if (is_save && round % 5)
                VarySaved(self, puts);
            if (ScriptObject* const data = name.ends_with(".Load") ? DataForSaving(name) : nullptr; data && round % 5)
            {
                if (Pick(2))
                    VarySaved(self, puts);
                VaryLoaded(self, *data, puts);
            }
            if (name.starts_with("SHGame.Door.") && !m_world.IsClassDefault(self) && round % 4)
                VaryDoor(self, puts);
            if (const std::vector<ScriptObject*> places = name.starts_with("SHGame.SHPickupFactory.") && !m_world.IsClassDefault(self) && round % 4 ? PickupPlaces() : std::vector<ScriptObject*>{}; std::find(places.begin(), places.end(), &self) != places.end())
                VaryPickupPlace(self, places, [&](ScriptObject& o, const char16_t* variable) {
                    const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(variable), 0 });
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    for (uint32_t i = 0; i < v.count; i++)
                        Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                    return puts.back().value->data;
                });

            // Every other time a state is put on top of the present one first, so that there is something to go back to.
            const bool pushed = m_about_states && round % 2 && self.state && !name.ends_with("PushState") && !m_own_states.empty();
            const Native::ScriptFunction& push = m_machine.Function(m_program.Find(u"Core.Object.PushState"));
            Block push_block(*push.type);
            const uint32_t push_outer = Allocate(0x100), push_code = Allocate(0x40);
            if (pushed)
            {
                const ObjectVariable& v = *push.parameters[0];
                As<ScriptName>(push_block.data + v.offset) = m_own_states[Pick(uint32_t(m_own_states.size()))];
                Export(v, push_block.data + v.offset, push_outer + Guest(v).offset);
                GuestMemory::Base()[push_code] = uint8_t(Native::Op::LocalVariable);
                Write32(push_code + 5, Guest(v).property);
                GuestMemory::Base()[push_code + 9] = uint8_t(Native::Op::EmptyParameter);
                GuestMemory::Base()[push_code + 10] = uint8_t(Native::Op::EndOfParameters);
                shown += " after PushState(" + Show(v, push_block.data + v.offset) + ")";
            }

            const auto native = [&] {
                if (is_save || is_map)
                {
                    ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                    m_engine.map_contents = MapContentsFrom(game ? Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker") : nullptr), m_engine.saving = is_save && saving;
                }
                PutNatively(puts);
                if (pushed)
                    m_machine.Call(self, push, push_block.data, nullptr, 2);
                m_machine.Call(self, f, block.data, result ? result->data : nullptr, left_out);
            };
            const auto original = [&] {
                if (is_map)
                    PutSavedInOriginal(puts);
                else if (is_save)
                    PutSavedInOriginal(puts), Write32(kSaving, saving);
                else
                    PutInOriginal(puts);
                const uint32_t failed = pushed ? CallOriginal(self, push, push_outer, push_code, result_at) : 0;
                return failed ? failed : CallOriginal(self, f, outer, code, result_at);
            };
            const auto results = [&](const Check& check, const Differ& differ) {
                if (is_map)
                {
                    ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                    auto here = m_engine.map_contents, there = MapContentsFrom(game ? Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker") : nullptr);
                    std::erase_if(here, [](const auto& one) { return one.second.empty(); });
                    std::string text;
                    for (const auto& [area, marks] : there)
                        text += std::to_string(area[0]) + ":" + std::to_string(marks.size()) + " ";
                    if (here != there)
                        differ("the marks in the areas of the map", text, std::to_string(here.size()) + " areas");
                }
                if (f.result && ((name.starts_with("Engine.Actor.") && (name.ends_with("Trace") || name.ends_with("Component"))) || name.ends_with("Object")))
                    m_met[name] += Read32(result_at) != 0;
                if (result && f.result->type == VariableType::Bool)
                {
                    if ((Read32(result_at) != 0) != As<bool>(result->data))
                        differ("result", Read32(result_at) ? "true" : "false", Show(*f.result, result->data));
                }
                else if (result)
                    for (uint32_t k = 0; k < f.result->count; k++)
                        check(*f.result, "result", result_at + k * Guest(*f.result).element_size, result->data + size_t(k) * f.result->element_size);
                for (size_t i = 0; i < f.parameters.size(); i++)
                    if (const ObjectVariable& v = *f.parameters[i]; (v.flags & 0x100) != 0 && !(left_out >> i & 1))
                        for (uint32_t k = 0; k < v.count; k++)
                            check(v, "parameter " + std::to_string(i), outer + Guest(v).offset + k * Guest(v).element_size, block.data + v.offset + size_t(k) * v.element_size);
            };
            // The original does not set the places of a mesh's new nodes (RunCopies).
            m_unset = name == "Engine.SkeletalMeshComponent.SetAnimTreeTemplate" ? u"Engine.SkeletalMeshComponent.AnimTickWeightsArray" : nullptr;
            const int outcome = Both(name, shown, self, round, why, native, original, results);
            m_unset = nullptr, m_engine.saving = false;
            return outcome;
        }

        // The parameters in the original's memory, and the code that hands them over.
        struct Handed
        {
            uint32_t locals, code;
        };
        Handed HandOver(const Native::ScriptFunction& f, Block& block, uint64_t left_out)
        {
            const Handed to{ Allocate(0x200), Allocate(0x100) };
            uint32_t at = to.code;
            const auto put = [&](Native::Op op) { GuestMemory::Base()[at++] = uint8_t(op); };
            for (size_t i = 0; i < f.parameters.size(); i++)
            {
                const ObjectVariable& v = *f.parameters[i];
                if (left_out >> i & 1)
                {
                    put(Native::Op::EmptyParameter);
                    continue;
                }
                Export(v, block.data + v.offset, to.locals + Guest(v).offset);
                if (v.type == VariableType::Bool)
                    put(Native::Op::BoolVariable);
                put(Native::Op::LocalVariable);
                Write32(at, 0), Write32(at + 4, Guest(v).property);
                at += 8;
            }
            put(Native::Op::EndOfParameters);
            return to;
        }

        // The code of every state: an object of a class that has it goes there, and then time passes.
        void RunStates(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const Native::DefinitionId actor = m_program.Find(u"Engine.Actor");
            const Native::ScriptFunction& go = m_machine.Function(m_program.Find(u"Core.Object.GotoState"));
            uint32_t waited = 0, without_code = 0;
            for (const auto& [id, d] : m_program.All())
            {
                if (!std::holds_alternative<Native::StateDefinition>(d.what) || !m_program.IsA(m_program.Resolve(id.package, m_program.PackageAt(id.package).Exports()[size_t(id.object) - 1].outer), actor))
                    continue;
                const Native::ScriptState& state = m_machine.State(id);
                const std::vector<ScriptObject*> selves = SelvesFor(id);
                if (state.definition->label_table == 0xFFFF || selves.empty())
                {
                    without_code++;
                    continue;
                }
                const std::string name = Plain(m_program.Path(id));
                functions++;
                g_running = name;
                m_shown = 0;
                uint32_t good = 0, bad = 0, left = 0;
                std::string why;
                for (uint32_t i = 0; i < std::min(uint32_t(selves.size()) * 3, m_rounds * 2) && bad <= 3; i++)
                {
                    g_runs++;
                    ScriptObject& self = *selves[i % selves.size()];
                    m_random.seed(std::hash<std::string>()(name) * 31 + i);
                    m_to_find = nullptr;
                    g_arena = kArena;
                    const uint32_t result_at = Allocate(0x40), ticks = Pick(6);
                    const float seconds = Pick(2) ? 0.033f : 0.7f;
                    Block block(*go.type);
                    const ObjectVariable &to = *go.parameters[0], &force = *go.parameters[2];
                    As<ScriptName>(block.data + to.offset) = state.name;
                    As<bool>(block.data + force.offset) = true;
                    const Handed there = HandOver(go, block, 2 | 8);
                    const bool starts = !self.state;
                    const auto flags = [&](ScriptObject& o) -> uint32_t& {
                        const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(u"ObjectFlags"), 0 });
                        return As<uint32_t>(o.data + v.offset + v.structure->by_name.at({ m_world.Names().Index(u"B"), 0 })->offset);
                    };
                    const auto native = [&] {
                        if (starts)
                        {
                            flags(self) &= ~0x200u; // the original gives a default object no states
                            m_machine.StartStates(self);
                        }
                        m_machine.Call(self, go, block.data, nullptr, 2 | 8);
                        for (uint32_t k = 0; k <= ticks; k++)
                        {
                            Native::RunState(m_machine, self, seconds);
                            waited += self.state && self.state->latent_action;
                        }
                    };
                    const auto original = [&] {
                        uint32_t failed = 0;
                        if (starts)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = m_to_guest.at(&self);
                            Write32(m_to_guest.at(&self) + 12, Read32(m_to_guest.at(&self) + 12) & ~0x200u);
                            failed = RunOriginal(ctx, __imp__sub_8236C428);
                        }
                        failed = failed ? failed : CallOriginal(self, go, there.locals, there.code, result_at);
                        for (uint32_t k = 0; k <= ticks && !failed; k++)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = m_to_guest.at(&self);
                            ctx.f1.f64 = seconds;
                            failed = RunOriginal(ctx, __imp__sub_826C4F60);
                        }
                        return failed;
                    };
                    const int outcome = Both(name, std::to_string(ticks + 1) + " times " + std::to_string(seconds), self, i, why, native, original, nullptr);
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                }
                runs += good, abandoned += left;
                if (bad)
                    wrong++, std::printf("DIFFERENT: state %s (%u the same)\n", name.c_str(), good);
                else if (good)
                    compared++;
                else
                    untested++, missing[why]++;
                if (m_list)
                    std::printf("state %s: %u the same, %u left out%s%s\n", name.c_str(), good, left, left ? ": " : "", left ? why.c_str() : "");
            }
            std::printf("state code waited after %u ticks; %u states without code or objects\n", waited, without_code);
        }

        // Time passes for every actor for which it does in the snapshot, by class.
        void RunTicks(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            struct Count
            {
                uint32_t good = 0, bad = 0, left = 0;
                std::string why;
            };
            std::map<std::string, Count> classes;
            uint32_t round = 0;
            for (const Native::Level& level : m_levels)
                for (ScriptObject* actor : level.with_tick)
                    for (uint32_t i = 0; actor && actor->type && i < 4; i++)
                    {
                        const std::string cls = Plain(m_program.Path(actor->type->id));
                        Count& c = classes[cls];
                        g_runs++;
                        m_shown = c.bad ? m_show : 0;
                        g_running = "tick of " + cls;
                        g_arena = kArena;
                        const uint32_t times = i ? i * i * 3 : 1; // 27 at most
                        const float seconds = i == 2 ? 0.7f : 0.033f;
                        // In the last two rounds with timers, and in the last with an end that it does not outlive.
                        m_random.seed(round);
                        const Native::ScriptFunction& set = m_machine.Function(m_program.Find(u"Engine.Actor.SetTimer"));
                        std::vector<std::unique_ptr<Block>> timers;
                        std::vector<Handed> there;
                        for (uint32_t k = 0; k < (i >= 2 ? 3u : 0u); k++)
                        {
                            Block& b = *timers.emplace_back(std::make_unique<Block>(*set.type));
                            constexpr float kRates[] = { 0.1f, 0.033f, 0.25f, 0.01f, 2.0f };
                            constexpr const char16_t* kFunctions[] = { u"Timer", u"ForceNetRelevant", u"Location" };
                            As<float>(b.data + set.parameters[0]->offset) = kRates[Pick(5)];
                            As<bool>(b.data + set.parameters[1]->offset) = Pick(3) != 0;
                            As<ScriptName>(b.data + set.parameters[2]->offset) = { m_world.Names().Index(kFunctions[Pick(3)]), 0 };
                            there.push_back(HandOver(set, b, 8));
                        }
                        const uint32_t result_at = Allocate(0x40);
                        const auto life = [&]() -> const ObjectVariable& { return *actor->type->by_name.at({ m_world.Names().Index(u"LifeSpan"), 0 }); };
                        const auto native = [&] {
                            for (const auto& b : timers)
                                m_machine.Call(*actor, set, b->data, nullptr, 8);
                            if (i == 3)
                                As<float>(actor->data + life().offset) = 0.5f;
                            for (uint32_t k = 0; k < times && !actor->pending_kill; k++)
                                Native::TickActor(m_machine, m_engine, *actor, seconds);
                        };
                        const auto original = [&] {
                            uint32_t failed = 0;
                            const uint32_t at = m_to_guest.at(actor), function = Read32(Read32(at) + 380);
                            for (const Handed& h : there)
                                failed = failed ? failed : CallOriginal(*actor, set, h.locals, h.code, result_at);
                            if (i == 3)
                                Write32(at + Guest(life()).offset, 0x3F000000);
                            for (uint32_t k = 0; k < times && !failed && !(Read32(at + 8) >> 29 & 1); k++)
                            {
                                PPCContext& ctx = NewContext();
                                ctx.r3.u64 = at;
                                ctx.f1.f64 = seconds;
                                ctx.r5.u64 = 2;
                                failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                            }
                            return failed;
                        };
                        const int outcome = Both("tick of " + cls, std::to_string(times) + " times " + std::to_string(seconds), *actor, round++, c.why, native, original, nullptr);
                        c.good += outcome == 1, c.bad += outcome == 0, c.left += outcome < 0;
                    }
            for (const auto& [cls, c] : classes)
            {
                functions++, runs += c.good, abandoned += c.left;
                if (c.bad)
                    wrong++, std::printf("DIFFERENT: tick of %s (%u the same)\n", cls.c_str(), c.good);
                else if (c.good)
                    compared++;
                else
                    untested++, missing[c.why]++;
                if (m_list)
                    std::printf("tick of %s: %u the same, %u different, %u left out%s%s\n", cls.c_str(), c.good, c.bad, c.left, c.left ? ": " : "", c.left ? c.why.c_str() : "");
            }
        }

        // The steps of the event graphs: each with every input, first for itself and then with all that follows from it.
        // Each film also runs along with the physics of its actors, from other positions and with other settings.
        // Which bones a mesh needs, and where they are, from a pose of random turns, places and sizes.
        void RunPoses(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const Native::DefinitionId kind = m_program.Find(u"Engine.SkeletalMeshComponent");
            constexpr uint32_t kRounds = 6;
            uint32_t good = 0, bad = 0, left = 0, round = 0;
            std::map<std::string, uint32_t> reasons;
            for (const auto& [address, o] : m_by_address)
            {
                if (!o->type || !m_program.IsA(o->type->id, kind) || m_world.IsClassDefault(*o))
                    continue;
                const uint32_t at = address, mesh = Read32(at + 496);
                const auto skeleton = mesh && m_to_native.contains(mesh) ? m_engine.skeletons.find(m_to_native.at(mesh)) : m_engine.skeletons.end();
                if (skeleton == m_engine.skeletons.end() || skeleton->second.details.empty() || skeleton->second.bones.empty())
                    continue;
                const uint32_t bones = uint32_t(skeleton->second.bones.size()), details = uint32_t(skeleton->second.details.size());
                for (uint32_t i = 0; i < kRounds; i++)
                {
                    g_runs++;
                    m_shown = bad ? m_show : 0;
                    g_running = "poses";
                    g_arena = kArena;
                    const uint32_t detail = i % details;
                    const bool rest = i == 1, without_controls = i >= 2;
                    m_random.seed(round);
                    std::vector<Native::BoneAtom> pose(bones);
                    std::vector<uint8_t> visible(bones, 1);
                    // In the later rounds fewer bones than the mesh asks for, others that a mirrored pose needs, some that come first or last,
                    // and a set of weights of its own.
                    std::vector<uint8_t> few;
                    std::vector<uint32_t> mirror, first, last;
                    for (uint32_t k = 0; i >= 3 && k < bones; k++)
                    {
                        if (Pick(4) == 0)
                            few.push_back(uint8_t(k));
                        if (i == 3)
                            mirror.push_back(Pick(bones));
                    }
                    for (uint32_t k = 0; i >= 4 && k < 3; k++)
                        first.push_back(Pick(bones)), last.push_back(Pick(bones));
                    ScriptObject* skin = m_to_native.at(mesh);
                    const uint32_t tree = Read32(at + 508), model = Read32(Read32(mesh + 212) + 4 * detail);
                    const bool branches = i >= 4 && tree && m_program.IsA(m_to_native.at(tree)->type->id, m_program.Find(u"Engine.AnimTree"));
                    const bool own_weights = i == 5 && detail < Read32(at + 976);
                    const auto any = [&](float size) { return (float(Pick(20001)) / 10000.0f - 1.0f) * size; };
                    for (uint32_t k = 0; k < bones; k++)
                    {
                        pose[k] = { { any(1), any(1), any(1), any(1) }, { any(50), any(50), any(50) }, i >= 4 ? 1.0f + any(0.5f) : 1.0f };
                        visible[k] = i != 5 || Pick(12) != 0;
                    }
                    const auto make = [&](ScriptObject& of, const char16_t* name, size_t count) -> std::pair<const ObjectVariable&, ScriptArray&> {
                        const ObjectVariable& v = *m_machine.Use(&of)->type->by_name.at({ m_world.Names().Index(name), 0 });
                        ScriptArray& a = As<ScriptArray>(of.data + v.offset);
                        Native::ResizeArray(*v.element, a, int32_t(count));
                        return { *v.element, a };
                    };
                    const auto list = [&](const char16_t* name, const void* from, size_t size) {
                        ScriptArray& a = make(*o, name, bones).second;
                        std::memcpy(a.data, from, size);
                    };
                    const auto native = [&] {
                        m_machine.Use(o);
                        list(u"LocalAtoms", pose.data(), pose.size() * sizeof(pose[0]));
                        list(u"SpaceBases", pose.data(), pose.size() * sizeof(pose[0]));
                        list(u"BoneVisibility", visible.data(), visible.size());
                        if (without_controls)
                            As<int32_t>(o->data + o->type->by_name.at({ m_world.Names().Index(u"bIgnoreControllers"), 0 })->offset) = 1;
                        if (!mirror.empty())
                        {
                            const auto [element, a] = make(*skin, u"SkelMirrorTable", bones);
                            for (uint32_t k = 0; k < bones; k++)
                                Native::InList(m_machine, *skin, u"SkelMirrorTable", a, int32_t(k)).Get<int32_t>(u"SourceIndex") = int32_t(mirror[k]);
                        }
                        for (const auto& [name, chosen] : { std::pair{ u"ComposePrePassBoneNames", &first }, std::pair{ u"ComposePostPassBoneNames", &last } })
                            for (size_t k = 0; branches && k < chosen->size(); k++)
                                As<ScriptName>(make(*m_to_native.at(tree), name, k + 1).second.data + k * sizeof(ScriptName)) = skeleton->second.bones[(*chosen)[k]];
                        if (own_weights)
                        {
                            const Native::Members one = Native::InList(m_machine, *o, u"LODInfo", Native::Field<ScriptArray>(m_machine, *o, u"LODInfo"), int32_t(detail));
                            one.Get<bool>(u"bAlwaysUseInstanceWeights") = true;
                            one.Get<int32_t>(u"InstanceWeightIdx") = 1;
                        }
                        Native::ChooseBones(m_machine, m_engine, *o, int32_t(detail));
                        if (rest)
                            Native::RestPose(m_machine, m_engine, *o);
                        Native::ComposePose(m_machine, m_engine, *o);
                    };
                    const auto original = [&] {
                        for (const uint32_t to : { 612u, 600u })
                        {
                            const uint32_t atoms = Allocate(32 * bones);
                            for (uint32_t k = 0; k < 8 * bones; k++)
                                Write32(atoms + 4 * k, std::bit_cast<uint32_t>(reinterpret_cast<const float*>(pose.data())[k]));
                            Write32(at + to, atoms), Write32(at + to + 4, bones), Write32(at + to + 8, bones);
                        }
                        const uint32_t seen = Allocate(bones);
                        std::memcpy(GuestMemory::Base() + seen, visible.data(), bones);
                        Write32(at + 1432, seen), Write32(at + 1436, bones), Write32(at + 1440, bones);
                        if (without_controls)
                            Write32(at + 900, 1);
                        const auto words = [&](uint32_t to, const std::vector<uint32_t>& what, uint32_t size, const std::function<void(uint32_t, uint32_t)>& write) {
                            const uint32_t there = Allocate(size * uint32_t(what.size()));
                            std::memset(GuestMemory::Base() + there, 0, size * what.size());
                            for (uint32_t k = 0; k < what.size(); k++)
                                write(there + size * k, what[k]);
                            Write32(to, there), Write32(to + 4, uint32_t(what.size())), Write32(to + 8, uint32_t(what.size()));
                        };
                        const auto bone_name = [&](uint32_t to, uint32_t bone) { std::memcpy(GuestMemory::Base() + to, GuestMemory::Base() + Read32(mesh + 136) + 80 * bone, 8); };
                        const auto bytes = [&](uint32_t to) {
                            const uint32_t there = Allocate(uint32_t(few.size()) + 1);
                            std::memcpy(GuestMemory::Base() + there, few.data(), few.size());
                            Write32(to, there), Write32(to + 4, uint32_t(few.size())), Write32(to + 8, uint32_t(few.size()));
                        };
                        if (i >= 3 && !own_weights)
                            bytes(model + 36);
                        if (own_weights)
                        {
                            const uint32_t weights = Allocate(288), one = Read32(at + 972) + 24 * detail;
                            std::memset(GuestMemory::Base() + weights, 0, 288);
                            bytes(weights + 144 + 128);
                            Write32(model + 236, weights), Write32(model + 240, 2);
                            Write32(one + 12, Read32(one + 12) | 0x40000000), Write32(one + 16, 1), Write32(one + 20, 1);
                        }
                        if (!mirror.empty())
                            words(mesh + 236, mirror, 8, [](uint32_t to, uint32_t bone) { Write32(to, bone); });
                        if (branches)
                            words(tree + 280, first, 8, bone_name), words(tree + 292, last, 8, bone_name);
                        const auto call = [&](uint32_t function, uint32_t r3, uint32_t r4, uint32_t r5) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = r3, ctx.r4.u64 = r4, ctx.r5.u64 = r5;
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        };
                        uint32_t failed = call(0x8270D8D8, at, detail, 0);
                        if (rest && !failed)
                            failed = call(0x824E9640, at + 612, at + 652, mesh + 136);
                        return failed ? failed : call(0x8270BE00, at, 0, 0);
                    };
                    const std::vector<Native::SkeletonDetail> before = skeleton->second.details;
                    if (own_weights)
                        skeleton->second.details[detail].of_weights = { {}, few }, skeleton->second.details[detail].whole_weights = true;
                    else if (i >= 3)
                        skeleton->second.details[detail].bones = few;
                    std::string why;
                    const int outcome = Both("poses", "round " + std::to_string(i), *o, round++, why, native, original, nullptr);
                    skeleton->second.details = before;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
            }
            Report("poses", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            RunKeys(functions, compared, untested, wrong, runs, abandoned, missing);
            RunNodes(functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Lines, moving boxes and boxes at rest against every mesh, or all ground, that something can run into.
        void RunLines(const char16_t* of, uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            struct Case
            {
                Native::Vector start, end, extent;
                uint32_t flags = 0;
                bool found = false;
                Native::LineHit hit;
            };
            constexpr size_t kCases = 40;
            const bool of_ground = of == std::u16string_view(u"Engine.TerrainComponent"), of_bones = of == std::u16string_view(u"Engine.SkeletalMeshComponent");
            const char* const lines = of_ground ? "ground: lines" : of_bones ? "bones: lines" : "lines";
            const char* const boxes = of_ground ? "ground: boxes" : of_bones ? "bones: boxes" : "boxes";
            for (const bool whole : { true, false }) // a line or a box that moves, a box at rest
            {
                uint32_t good = 0, bad = 0, left = 0, round = 0;
                uint64_t met = 0;
                std::map<std::string, uint32_t> reasons;
                for (const auto& [box, place] : m_places)
                {
                    ScriptObject& component = *place;
                    if (!m_program.IsA(component.type->id, m_program.Find(of)))
                        continue;
                    const std::vector<Native::Vector>* ground = of_ground ? &m_engine.ground_parts.at(&component).points : nullptr;
                    for (uint32_t i = 0; i < (of_ground || of_bones ? m_rounds * 4 : (m_rounds + 9) / 10); i++)
                    {
                        g_runs++;
                        g_running = whole ? lines : boxes;
                        g_arena = kArena;
                        m_random.seed(round + 1);
                        std::vector<Case> cases(kCases);
                        const auto number = [&](float low, float high) { return low + (high - low) * (float(Pick(10001)) / 10000.0f); };
                        for (Case& c : cases)
                        {
                            const auto somewhere = [&] {
                                if (ground && !ground->empty() && Pick(6) != 0)
                                {
                                    const Native::Vector p = (*ground)[Pick(uint32_t(ground->size()))];
                                    const float reach = Pick(3) ? 100.0f : 1000.0f;
                                    return Native::Vector{ p.x + number(-reach, reach), p.y + number(-reach, reach), p.z + number(-reach, reach) };
                                }
                                const auto one = [&](float middle, float half) { return middle + number(-1.3f, 1.3f) * (half + 5.0f); };
                                return Native::Vector{ one(box.centre.x, box.extent.x), one(box.centre.y, box.extent.y), one(box.centre.z, box.extent.z) };
                            };
                            c.start = c.end = somewhere();
                            if (const uint32_t kind = Pick(8); kind == 0)
                                (Pick(2) ? c.end.z : c.end.x) += number(-300.0f, 300.0f);
                            else if (kind == 1)
                                c.end.y += number(-1.0f, 1.0f);
                            else
                                c.end = somewhere();
                            if (whole ? Pick(2) != 0 : Pick(10) != 0)
                                c.extent = Pick(2) ? Native::Vector{ number(1.0f, 60.0f), number(1.0f, 60.0f), number(1.0f, 100.0f) } : Native::Vector{ 34.0f, 34.0f, 80.0f };
                            if (Pick(8) == 0) // as large as what tells maps and triggers
                                c.extent = { number(100.0f, 2000.0f), number(100.0f, 2000.0f), Pick(2) ? 1.0f : number(1.0f, 1000.0f) };
                            c.flags = 0x20DF & ~0x100u;
                            for (const uint32_t flag : { 0x200u, 0x20000u, 0x80000u, 0x100u })
                                if (Pick(3) == 0)
                                    c.flags |= flag;
                            if (ground && Pick(2))
                                c.flags |= 0x800;
                        }
                        const auto native = [&] {
                            for (Case& c : cases)
                                c.found = whole ? Native::ComponentLine(m_machine, m_engine, component, c.start, c.end, c.extent, c.flags, c.hit) : Native::ComponentOverlaps(m_machine, m_engine, component, c.start, c.extent, c.flags, &c.hit);
                        };
                        uint32_t block = 0;
                        const uint32_t at = m_to_guest.at(&component);
                        constexpr uint32_t kSize = 128;
                        const auto original = [&]() -> uint32_t {
                            block = Allocate(kSize * kCases);
                            std::memset(GuestMemory::Base() + block, 0, kSize * kCases);
                            for (uint32_t k = 0; k < kCases; k++)
                            {
                                const uint32_t to = block + k * kSize;
                                const auto put_vector = [](uint32_t there, const Native::Vector& v) { Write32(there, std::bit_cast<uint32_t>(v.x)), Write32(there + 4, std::bit_cast<uint32_t>(v.y)), Write32(there + 8, std::bit_cast<uint32_t>(v.z)); };
                                const Case& c = cases[k];
                                put_vector(to + 80, c.start), put_vector(to + 92, c.end), put_vector(to + 104, c.extent);
                                Write32(to + 32, 0x3F800000), Write32(to + 36, ~0u), Write32(to + 68, ~0u);
                                PPCContext& ctx = NewContext();
                                ctx.r3.u64 = at, ctx.r4.u64 = to;
                                if (whole)
                                    ctx.r5.u64 = to + 92, ctx.r6.u64 = to + 80, ctx.r7.u64 = to + 104, ctx.r8.u64 = c.flags;
                                else
                                    ctx.r5.u64 = to + 80, ctx.r6.u64 = to + 104, ctx.r7.u64 = c.flags;
                                if (const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(at) + (whole ? 392 : 388)))))
                                    return failed;
                                Write32(to + 116, ctx.r3.u32);
                            }
                            return 0;
                        };
                        std::string why;
                        const int outcome = Both(whole ? lines : boxes, "round " + std::to_string(round), component, round, why, native, original, [&](const Check&, const Differ& differ) {
                            for (uint32_t k = 0; k < kCases; k++)
                            {
                                const uint32_t to = block + k * kSize;
                                const Case& c = cases[k];
                                const auto text = [](uint32_t bits) { return std::format("{:08X} {}", bits, std::bit_cast<float>(bits)); };
                                const std::string shown = std::format("case {} flags {:X} extent {} {} {}", k, c.flags, c.extent.x, c.extent.y, c.extent.z);
                                const bool found = Read32(to + 116) == 0;
                                if (found != c.found)
                                    differ(shown, found ? "a hit, time " + text(Read32(to + 32)) : "none", c.found ? "a hit, time " + text(std::bit_cast<uint32_t>(c.hit.time)) : "none");
                                if (!found || !c.found)
                                    continue;
                                met++;
                                const float numbers[] = { c.hit.location.x, c.hit.location.y, c.hit.location.z, c.hit.normal.x, c.hit.normal.y, c.hit.normal.z, c.hit.time };
                                for (uint32_t n = 0; n < std::size(numbers); n++)
                                    if (const uint32_t bits = std::bit_cast<uint32_t>(numbers[n]); Read32(to + 8 + n * 4) != bits)
                                        differ(shown + " number " + std::to_string(n), text(Read32(to + 8 + n * 4)), text(bits));
                                ScriptObject* const objects[] = { c.hit.actor, c.hit.material, c.hit.phys_material, c.hit.component };
                                const uint32_t offsets[] = { 4, 40, 44, 48 };
                                if ((Read32(to + 72) != 0) != c.hit.inside)
                                    differ(shown + " starts inside", std::to_string(Read32(to + 72)), std::to_string(c.hit.inside));
                                if (of_bones && (Read32(to + 36) != uint32_t(c.hit.item) || NameFrom(to + 56) != c.hit.bone))
                                    differ(shown + " body", std::to_string(Read32(to + 36)), std::to_string(c.hit.item));
                                for (size_t n = 0; n < 4; n++)
                                    if (ObjectFrom(to + offsets[n]) != objects[n])
                                        differ(shown + " object " + std::to_string(n), std::to_string(Read32(to + offsets[n])), objects[n] ? Plain(objects[n]->path) : "none");
                            }
                        });
                        round++;
                        good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                        if (outcome < 0)
                            reasons[why]++;
                    }
                }
                std::printf("%s met something %llu times\n", whole ? lines : boxes, static_cast<unsigned long long>(met));
                Report(whole ? lines : boxes, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }

        // Every stored animation: some of its tracks at a few moments.
        // Actors that go somewhere, are put somewhere, push others and touch them
        void RunMoves(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto variable = [&](const Native::ObjectType& type, const char16_t* name) -> const ObjectVariable& { return *type.by_name.at({ m_world.Names().Index(name), 0 }); };
            const auto place_of = [](uint32_t there, const Native::Vector& v) { Write32(there, std::bit_cast<uint32_t>(v.x)), Write32(there + 4, std::bit_cast<uint32_t>(v.y)), Write32(there + 8, std::bit_cast<uint32_t>(v.z)); };
            std::vector<std::pair<Native::Box, ScriptObject*>> special; // near which there is more to do than near walls
            for (const auto& one : m_places)
                if (ScriptObject* owner = As<ScriptObject*>(one.second->data + variable(*one.second->type, u"Owner").offset))
                    for (const char16_t* cls : { u"Engine.Pawn", u"Engine.Volume", u"Engine.Trigger", u"Engine.InterpActor", u"Engine.DynamicSMActor" })
                        if (const auto id = m_program.Find(cls); id && m_program.IsA(owner->type->id, id))
                            special.push_back(one);
            enum Kind { kMove, kPut, kSlide, kSpot, kTouch, kPlace, kLine, kHits, kKinds };
            static constexpr const char* kNames[] = { "moves of actors", "moves to a place", "moves with sliding", "moves: free places", "moves: touching", "moves: what is at a place", "moves: lines", "moves: all along a line" };
            uint32_t round = 0;
            for (uint32_t which = m_only == "moves:hits" ? uint32_t(kHits) : 0u; which < kKinds; which++)
            {
                uint32_t good = 0, bad = 0, left = 0;
                uint64_t met = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t n = 0; n < m_rounds * 20; n++)
                {
                    g_runs++;
                    g_running = kNames[which];
                    m_shown = bad >= 3 ? m_show : 0; // three rounds in full
                    g_arena = kArena;
                    m_random.seed(++round);
                    if (m_only.size() > 6 && m_only != "moves:hits" && std::to_string(round) != m_only.substr(6))
                        continue;
                    static constexpr const char16_t* kMovers[] = { u"Engine.Pawn", u"SHGame.SHPawn", u"Engine.InterpActor", u"Engine.StaticMeshActor", u"Engine.Actor", u"Engine.DynamicSMActor", u"Engine.Trigger", u"Engine.Volume" };
                    const auto& all = m_live[m_program.Find(kMovers[Pick(uint32_t(std::size(kMovers)))])];
                    ScriptObject* actor = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                    if (!actor || !m_to_guest.contains(actor) || actor == m_engine.levels[0].actors[0])
                        continue;
                    const auto number = [&](float low, float high) { return low + (high - low) * (float(Pick(10001)) / 10000.0f); };
                    const auto& near_to = Pick(2) && !special.empty() ? special : m_places;
                    const Native::Box& box = near_to[Pick(uint32_t(near_to.size()))].first;
                    const float reach = Pick(2) ? 1.0f : 1.3f, further = Pick(2) ? 0.0f : 60.0f;
                    const auto one = [&](float middle, float half) { return middle + number(-reach, reach) * (half + further); };
                    const Native::Vector there{ one(box.centre.x, box.extent.x), one(box.centre.y, box.extent.y), one(box.centre.z, box.extent.z) };
                    // What it is like, on both sides
                    std::vector<std::pair<const ObjectVariable*, uint8_t>> puts;
                    const auto set = [&](const char16_t* name, bool to) { puts.push_back({ &variable(*actor->type, name), uint8_t(to) }); };
                    set(u"bStatic", false), set(u"bMovable", true);
                    for (const char16_t* flag : { u"bCollideActors", u"bCollideWorld", u"bBlockActors" })
                        if (Pick(2))
                            set(flag, Pick(3) != 0);
                    for (const char16_t* flag : { u"bCollideComplex", u"bNoEncroachCheck", u"bCollideAsEncroacher", u"bIgnoreEncroachers", u"bAlwaysEncroachCheck", u"bCollideWhenPlacing", u"bMoveIgnoresDestruction" })
                        if (Pick(5) == 0)
                            set(flag, Pick(3) != 0);
                    if (Pick(3) == 0)
                    {
                        static constexpr uint8_t kPhysics[] = { 0, 1, 2, 5, 7, 7, 7 };
                        puts.push_back({ &variable(*actor->type, u"Physics"), kPhysics[Pick(uint32_t(std::size(kPhysics)))] });
                    }
                    const Native::Vector location = As<Native::Vector>(actor->data + variable(*actor->type, u"Location").offset);
                    Native::Rotator turned = As<Native::Rotator>(actor->data + variable(*actor->type, u"Rotation").offset);
                    if (Pick(3) == 0)
                        turned.yaw += int32_t(Pick(65536)) - 32768;
                    if (Pick(8) == 0)
                        turned.pitch += int32_t(Pick(9000)) - 4500, turned.roll += int32_t(Pick(9000)) - 4500;
                    Native::Vector way{ there.x - location.x, there.y - location.y, there.z - location.z };
                    if (const uint32_t how = Pick(4); how == 0)
                        way = { number(-90.0f, 90.0f), number(-90.0f, 90.0f), number(-90.0f, 90.0f) };
                    else if (how == 1)
                        way = { 0.0f, 0.0f, Pick(3) ? 0.0f : number(-100.0f, 100.0f) };
                    const Native::Vector extent = Pick(8) ? Native::Vector{ number(1.0f, 60.0f), number(1.0f, 60.0f), number(1.0f, 100.0f) } : Native::Vector{};
                    const uint32_t flags = Pick(3) ? 0 : Pick(16), also = Pick(8);
                    const bool first = Pick(2) != 0;
                    const uint32_t kinds = (also > 3 ? 0x22C6 : 0x209F) | (first ? 0x20000 : 0) | (also == 0 ? 0x200 : 0);
                    const Native::Vector end{ there.x + (Pick(3) ? 0.0f : way.x), there.y, there.z + number(-200.0f, 200.0f) };
                    bool answer = false;
                    Native::LineHit hit;
                    std::vector<Native::LineHit> hits;
                    const Native::Vector close{ there.x + number(-100.0f, 100.0f), there.y + number(-100.0f, 100.0f), Pick(2) ? there.z : there.z + number(-20.0f, 20.0f) };
                    const uint32_t looks = Pick(2) ? 0x2097 : 0x22097;
                    Native::Vector place = there;
                    const auto native = [&] {
                        m_machine.Use(actor);
                        for (const auto& [v, to] : puts)
                            *reinterpret_cast<uint8_t*>(actor->data + v->offset) = to;
                        switch (which)
                        {
                        case kMove: answer = Native::MoveActor(m_machine, m_engine, *actor, way, turned, flags, hit); break;
                        case kPut: answer = Native::PutActor(m_machine, m_engine, *actor, there, also == 0, also < 3); break;
                        case kSlide: answer = Native::SlideActor(m_machine, m_engine, *actor, way); break;
                        case kSpot: answer = Native::FindSpot(m_machine, m_engine, extent, place, first); break;
                        case kTouch: Native::FindTouching(m_machine, m_engine, *actor); break;
                        case kPlace: hit = Native::WorldPlace(m_machine, m_engine, there, extent, kinds), answer = hit.actor != nullptr; break;
                        case kHits: hits = Native::WorldHits(m_machine, m_engine, actor, there, close, first ? extent : Native::Vector{}, looks); break;
                        case kLine: hit = Native::WorldLine(m_machine, m_engine, nullptr, there, end, first ? extent : Native::Vector{}, 0x2086), answer = hit.actor != nullptr; break;
                        }
                    };
                    uint32_t block = 0, result = 0;
                    const auto original = [&]() -> uint32_t {
                        const uint32_t at = m_to_guest.at(actor);
                        for (const auto& [v, to] : puts)
                            if (const auto& guest = Guest(*v); v->type == VariableType::Bool)
                                Write32(at + guest.offset, to ? Read32(at + guest.offset) | guest.mask : Read32(at + guest.offset) & ~guest.mask);
                            else
                                GuestMemory::Base()[at + guest.offset] = to;
                        block = Allocate(256);
                        std::memset(GuestMemory::Base() + block, 0, 256);
                        Write32(block + 32, 0x3F800000), Write32(block + 36, ~0u), Write32(block + 68, ~0u);
                        place_of(block + 80, which == kPut || which == kSpot || which == kPlace ? there : way), place_of(block + 104, extent);
                        Write32(block + 92, uint32_t(turned.pitch)), Write32(block + 96, uint32_t(turned.yaw)), Write32(block + 100, uint32_t(turned.roll));
                        PPCContext& ctx = NewContext();
                        const uint32_t world = Read32(0x837AA1FC);
                        uint32_t function = 0;
                        ctx.r3.u64 = world, ctx.r4.u64 = at, ctx.r5.u64 = block + 80;
                        switch (which)
                        {
                        case kMove: function = 0x825F8CD8, ctx.r6.u64 = block + 92, ctx.r7.u64 = flags, ctx.r8.u64 = block; break;
                        case kPut: function = 0x825F88E8, ctx.r6.u64 = 0, ctx.r7.u64 = also == 0, ctx.r8.u64 = also < 3; break;
                        case kSlide: function = 0x82689D00, ctx.r3.u64 = at, ctx.r4.u64 = block + 80; break;
                        case kSpot: function = 0x825F8528, ctx.r4.u64 = block + 104, ctx.r6.u64 = first; break;
                        case kTouch: function = 0x824A6390, ctx.r3.u64 = at; break;
                        case kLine:
                            place_of(block + 80, there), place_of(block + 116, end), place_of(block + 104, first ? extent : Native::Vector{});
                            function = 0x825FB318, ctx.r4.u64 = block, ctx.r5.u64 = 0, ctx.r6.u64 = block + 116, ctx.r7.u64 = block + 80, ctx.r8.u64 = 0x2086, ctx.r9.u64 = block + 104, ctx.r10.u64 = 0;
                            break;
                        case kHits:
                        case kPlace:
                        {
                            // A place on the engine's stack for passing memory, as 825FAF40 makes it
                            constexpr uint32_t kStack = 0x837376EC; // -31885:30444
                            const uint32_t mark = block + 128;
                            Write32(mark, kStack), Write32(mark + 4, Read32(kStack)), Write32(mark + 8, Read32(kStack + 12)), Write32(mark + 16, Read32(kStack + 16));
                            Write32(kStack + 24, Read32(kStack + 24) + 1), Write32(kStack + 16, mark);
                            function = 0x825FB018, ctx.r4.u64 = block + 80, ctx.r5.u64 = block + 104, ctx.r6.u64 = kinds;
                            if (which == kHits)
                            {
                                place_of(block + 80, there), place_of(block + 104, first ? extent : Native::Vector{}), place_of(block + 160, close);
                                function = 0x825FB420, ctx.r4.u64 = block + 160, ctx.r5.u64 = block + 80, ctx.r6.u64 = block + 104, ctx.r7.u64 = looks, ctx.r8.u64 = at, ctx.r9.u64 = 0;
                            }
                            break;
                        }
                        }
                        const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        result = ctx.r3.u32;
                        return failed;
                    };
                    std::string why;
                    const int outcome = Both(kNames[which], "round " + std::to_string(round), *actor, round, why, native, original, [&](const Check&, const Differ& differ) {
                        const auto text = [](uint32_t bits) { return std::format("{:08X} {}", bits, std::bit_cast<float>(bits)); };
                        const auto same = [&](const char* what, uint32_t from, const Native::Vector& v) {
                            const float numbers[] = { v.x, v.y, v.z };
                            for (uint32_t i = 0; i < 3; i++)
                                if (Read32(from + i * 4) != std::bit_cast<uint32_t>(numbers[i]))
                                    differ(std::string(what) + " " + std::to_string(i), text(Read32(from + i * 4)), text(std::bit_cast<uint32_t>(numbers[i])));
                        };
                        if (which == kHits)
                        {
                            const auto shown = [&](const ScriptObject* one, uint32_t time, bool inside) { return (one ? Plain(one->path) : "nobody") + " " + text(time) + (inside ? " inside; " : "; "); };
                            std::string theirs, ours;
                            for (uint32_t from = result; from; from = Read32(from), met++)
                                theirs += shown(Read32(from + 4) ? ObjectFrom(from + 4) : nullptr, Read32(from + 32), Read32(from + 72) != 0);
                            for (const Native::LineHit& one : hits)
                                ours += shown(one.actor, std::bit_cast<uint32_t>(one.time), one.inside);
                            if (theirs != ours)
                                differ(std::format("what it meets from {} {} {} to {} {} {}, {:X}", there.x, there.y, there.z, close.x, close.y, close.z, looks), theirs, ours);
                            return;
                        }
                        if (which != kTouch && which != kLine && (result != 0) != answer)
                            differ("the answer", std::to_string(result), std::to_string(answer));
                        if (which == kSpot)
                            same("place", block + 80, place);
                        const uint32_t from = which == kPlace ? result : block;
                        if ((which == kMove || which == kPlace || which == kLine) && from && Read32(from + 4))
                        {
                            met++;
                            if (Read32(from + 32) != std::bit_cast<uint32_t>(hit.time))
                                differ("the time", text(Read32(from + 32)), text(std::bit_cast<uint32_t>(hit.time)));
                            same("where", from + 8, hit.location), same("normal", from + 20, hit.normal);
                            if (ObjectFrom(from + 48) != hit.component)
                                differ("the component", std::to_string(Read32(from + 48)), hit.component ? Plain(hit.component->path) : "none");
                        }
                        if ((which == kMove || which == kPlace || which == kLine) && (from ? ObjectFrom(from + 4) : nullptr) != hit.actor)
                            differ("whom it meets", from && ObjectFrom(from + 4) ? Plain(ObjectFrom(from + 4)->path) : "none", hit.actor ? Plain(hit.actor->path) : "none");
                    });
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                    if (outcome == 0 && bad <= 3)
                    {
                        std::printf("    round %u: %s of class %s, way %g %g %g, to %g %g %g, flags %u %u\n", round, Plain(actor->path).c_str(), Plain(m_program.Path(actor->type->id)).c_str(), way.x, way.y, way.z, there.x, there.y, there.z, flags, also);
                        for (const auto& [v, to] : puts)
                            std::printf("    set: %s = %u\n", Plain(m_world.Names().Text(v->name.index)).c_str(), to);
                    }
                }
                std::printf("%s: met %llu\n", kNames[which], static_cast<unsigned long long>(met));
                Report(kNames[which], good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }

        void RunKeys(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            uint32_t good = 0, bad = 0, left = 0, round = 0;
            std::map<std::string, uint32_t> reasons;
            for (const auto& [address, o] : m_by_address)
            {
                if (!o->type || !m_program.IsA(o->type->id, m_program.Find(u"Engine.AnimSequence")) || m_world.IsClassDefault(*o))
                    continue;
                const uint32_t at = address, tracks = Read32(at + 192) / 4;
                const float length = std::bit_cast<float>(Read32(at + 104));
                for (uint32_t i = 0; i < 12 && tracks; i++)
                {
                    m_shown = bad ? m_show : 0;
                    g_running = "keys";
                    g_arena = kArena;
                    m_random.seed(round);
                    std::vector<std::tuple<uint32_t, float, bool>> moments;
                    for (uint32_t k = 0; k < 25; k++)
                    {
                        const uint32_t kind = Pick(20);
                        moments.emplace_back(Pick(tracks), kind == 0 ? 0.0f : kind == 1 ? length : kind == 2 ? -1.0f : float(Pick(100001)) / 100000.0f * length, Pick(2) != 0);
                    }
                    std::vector<Native::BoneAtom> atoms;
                    const uint32_t there = Allocate(32);
                    std::vector<std::array<uint32_t, 8>> originals;
                    const auto native = [&] {
                        const Native::AnimationKeys keys(m_machine, *m_machine.Use(o));
                        for (const auto& [track, seconds, loops] : moments)
                            atoms.push_back(keys.At(int32_t(track), seconds, loops));
                    };
                    const auto original = [&] {
                        uint32_t failed = 0;
                        for (const auto& [track, seconds, loops] : moments)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = there, ctx.r4.u64 = at, ctx.r5.u64 = track, ctx.r7.u64 = loops;
                            ctx.f1.f64 = seconds;
                            failed = failed ? failed : RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8238D240));
                            std::array<uint32_t, 8> words;
                            for (uint32_t k = 0; k < 8; k++)
                                words[k] = Read32(there + 4 * k);
                            originals.push_back(words);
                        }
                        return failed;
                    };
                    std::string why;
                    const int outcome = Both("keys", "round " + std::to_string(i), *o, round++, why, native, original, [&](const Check&, const Differ& differ) {
                        for (size_t k = 0; k < atoms.size(); k++)
                            if (std::memcmp(&atoms[k], originals[k].data(), 32) != 0)
                            {
                                const auto show = [](const void* p) {
                                    std::string s;
                                    for (uint32_t n = 0; n < 8; n++)
                                        s += std::to_string(static_cast<const float*>(p)[n]) + " ";
                                    return s;
                                };
                                differ("track " + std::to_string(std::get<0>(moments[k])) + " at " + std::to_string(std::get<1>(moments[k])), show(originals[k].data()), show(&atoms[k]));
                            }
                    });
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
            }
            Report("keys of animations", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Every node of an animation tree: its pose, with all the sequences of its mesh at other moments and other weights in the later rounds.
        void RunNodes(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto is = [&](const ScriptObject* o, const char16_t* cls) { return o->type && m_program.IsA(o->type->id, m_program.Find(cls)); };
            struct Kind
            {
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            };
            std::map<std::string, Kind> kinds;
            std::map<uint32_t, std::vector<std::pair<uint32_t, ScriptObject*>>> nodes; // by mesh
            for (const auto& [address, o] : m_by_address)
                if (is(o, u"Engine.AnimNode") && !m_world.IsClassDefault(*o) && Read32(address + 92) && address == m_to_guest.at(o))
                    nodes[Read32(address + 92)].emplace_back(address, o);
            uint32_t round = 0;
            for (const auto& [part, all] : nodes)
            {
                const auto mesh = m_to_native.find(Read32(part + 496));
                const auto skeleton = mesh == m_to_native.end() ? m_engine.skeletons.end() : m_engine.skeletons.find(mesh->second);
                if (skeleton == m_engine.skeletons.end() || skeleton->second.bones.empty())
                    continue;
                ScriptObject* const component = m_to_native.at(part);
                const uint32_t bones = uint32_t(skeleton->second.bones.size());
                for (const auto& node : all)
                    for (uint32_t i = 0; i < (is(node.second, u"SHGame.AnimNodeLook") || is(node.second, u"SHGame.AnimNodeLookMulti") ? 60u : 6u); i++)
                    {
                        if (round % g_parts != g_part) // another process does it
                        {
                            round++;
                            continue;
                        }
                        const uint32_t at = node.first;
                        ScriptObject* const o = node.second;
                        const std::string cls = Plain(m_program.Path(o->type->id));
                        Kind& kind = kinds[cls];
                        g_runs++;
                        m_shown = kind.bad ? m_show : 0;
                        g_running = "nodes";
                        g_arena = kArena;
                        std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                        m_random.seed(round);
                        std::vector<uint8_t> needed;
                        for (uint32_t k = 0; k < bones; k++)
                            if (i != 3 || Pick(3))
                                needed.push_back(uint8_t(k));
                        // What to write where, the same on both sides.
                        struct Change
                        {
                            uint32_t of, offset;
                            const char16_t* name;
                            uint32_t value;
                            enum class As { Word, Byte, Bit, Object, Three } as = As::Word; // of a bit, the offset's upper half says which
                        };
                        std::vector<Change> changes;
                        const auto set = [&](uint32_t of, uint32_t offset, const char16_t* name, uint32_t value, Change::As as = Change::As::Word) { changes.push_back({ of, offset, name, value, as }); };
                        std::vector<std::array<float, 5>> queue; // of the node itself: the sequences that it plays one after another
                        const auto flip = [&](uint32_t of, uint32_t offset, uint32_t bit, const char16_t* name) { set(of, offset | bit << 16, name, Pick(2), Change::As::Bit); };
                        const auto some = [&](float most) { return std::bit_cast<uint32_t>(float(Pick(10001)) / 10000.0f * most); };
                        if (i)
                            set(part, 916, u"CachedAtomsTag", Read32(part + 916) + 1); // nobody remembers a pose
                        for (const auto& [one, what] : all)
                            if (i && is(what, u"Engine.AnimNodeSequence") && Read32(one + 248))
                            {
                                const float length = std::bit_cast<float>(Read32(Read32(one + 248) + 104));
                                const uint32_t changes_time = some(length);
                                set(one, 240, u"CurrentTime", changes_time);
                                if (i < 2)
                                    continue;
                                if (i & 1)
                                    set(one, 152, u"CachedNumDesiredBones", 0, Change::As::Byte); // not even one that stands still
                                flip(one, 236, 0, u"bPlaying"), flip(one, 236, 1, u"bLooping");
                                if (i < 4)
                                    continue;
                                flip(one, 236, 4, u"bZeroRootRotation"), flip(one, 236, 5, u"bZeroRootTranslation"), flip(one, 96, 3, u"bDisableCaching");
                                // What moves its actor
                                if (Pick(2))
                                    for (const auto& [there, options] : { std::pair{ 296u, u"RootBoneOption" }, std::pair{ 299u, u"RootRotationOption" } })
                                    {
                                        const uint32_t all_axes = Pick(3), same = Pick(2);
                                        set(one, there, options, same ? all_axes * 0x10101 : Pick(3) | Pick(3) << 8 | Pick(3) << 16, Change::As::Three);
                                    }
                                if (Pick(4))
                                    set(one, 244, u"PreviousTime", some(length));
                                else
                                    set(one, 244, u"PreviousTime", changes_time);
                                if (Pick(3) == 0)
                                    set(one, 232, u"Rate", std::bit_cast<uint32_t>(-1.5f));
                                if (!is(what, u"OurGameAnim.AnimNodeCustomSequence"))
                                    continue;
                                flip(one, 332, 7, u"bKeepPreviousTime"), flip(one, 332, 1, u"bAbsoluteRootMotion"), flip(one, 332, 9, u"bAdditiveSequence");
                                if (Pick(2) && int32_t(Read32(one + 252)) >= 0)
                                {
                                    set(one, 356, u"OldAnimSeq", Read32(one + 248), Change::As::Object);
                                    set(one, 360, u"OldAnimLinkupIndex", Read32(one + 252));
                                    set(one, 336, u"SwitchAnimBlendTime", std::bit_cast<uint32_t>(0.4f)), set(one, 364, u"SwitchAnimBlendTime2Go", some(0.4f));
                                }
                                if (Pick(8) == 0)
                                    set(one, 252, u"AnimLinkupIndex", ~0u);
                                if (Pick(2) || one != at)
                                    continue;
                                set(one, 332 | 14 << 16, u"bUseBlendingQueue", 1, Change::As::Bit), set(one, 236 | 1 << 16, u"bLooping", 0, Change::As::Bit);
                                for (uint32_t k = Pick(4); k; k--)
                                    queue.push_back({ Pick(4) ? 0.5f : 0.0f, std::bit_cast<float>(some(0.5f)), std::bit_cast<float>(some(length)), std::bit_cast<float>(some(length)), Pick(2) ? 1.0f : 0.0f });
                            }
                        // A node that looks somewhere has no animations at this moment: some of the mesh's others take their place.
                        std::vector<std::pair<uint32_t, ScriptObject*>> donors; // of one set
                        const bool looks = is(o, u"SHGame.AnimNodeLook"), aims = is(o, u"SHGame.AnimNodeLookMulti");
                        int32_t donors_linkup = -1;
                        if (i && (looks || aims))
                            for (uint32_t k = 0, first = Pick(uint32_t(all.size())); k < all.size(); k++)
                            {
                                const auto& [one, what] = all[(first + k) % all.size()];
                                const uint32_t sequence = is(what, u"Engine.AnimNodeSequence") ? Read32(one + 248) : 0;
                                if (!sequence || int32_t(Read32(one + 252)) < 0 || !m_to_native.contains(sequence) || (!donors.empty() && Read32(sequence + 40) != Read32(donors[0].first + 40)))
                                    continue;
                                donors_linkup = int32_t(Read32(one + 252)), donors.emplace_back(sequence, m_to_native.at(sequence));
                            }
                        std::vector<Native::BoneAtom> square; // nine poses
                        std::vector<std::array<uint32_t, 9>> fan;   // yaw, down, up, three animations, their linkups
                        std::vector<uint32_t> nine;
                        ScriptName measured{};
                        const uint32_t person = Read32(part + 76);
                        if (!donors.empty())
                        {
                            const auto number = [&](float least, float most) { return std::bit_cast<uint32_t>(least + (most - least) * float(Pick(10001)) / 10000.0f); };
                            const auto donor = [&] { return donors[Pick(uint32_t(donors.size()))].first; };
                            set(at, 116, u"NodeTotalWeight", number(Pick(4) ? 0.1f : 0.0f, Pick(4) ? 1.0f : 0.0f));
                            if (Pick(2))
                                measured = skeleton->second.bones[Pick(bones)];
                            if (looks)
                            {
                                set(at, 304 | 4 << 16, u"m_Valid", Pick(8) != 0, Change::As::Bit), flip(at, 304, 2, u"bAdditiveBlend"), flip(at, 304, 7, u"bEnableCaching"), flip(at, 304, 3, u"bPosesOnly");
                                flip(at, 408, 0, u"bSetToZeroIfLimitExceeded"), flip(at, 408, 1, u"bAimFlipInProgress"), set(at, 384, u"LookType", Pick(2), Change::As::Byte);
                                set(at, 296, u"U", number(-1.1f, 1.1f)), set(at, 300, u"V", number(-1.1f, 1.1f)), set(at, 368, u"DeltaTime", number(0, 0.1f)), set(at, 404, u"InterpolationSpeed", number(0, 0.4f));
                                set(at, 388, u"LeftRightLookAngle", number(20, 170)), set(at, 392, u"UpDownLookAngle", number(20, 90)), set(at, 428, u"PreviousLongitude", number(-3, 3)), set(at, 432, u"PreviousAltitude", number(-1, 1));
                                set(at, 420, u"MaxAllowedHorizontalAngleChange", Pick(2) ? 0 : number(0, 180)), set(at, 424, u"MaxAllowedVerticalAngleChange", Pick(2) ? 0 : number(0, 90));
                                set(at, 356, u"m_AnimLinkupIndex", uint32_t(donors_linkup)), set(at, 360, u"m_MaxAnimSeqTime", number(1, 2)), set(at, 364, u"m_Time", number(0, 2));
                                for (uint32_t k = 0; k < 9; k++)
                                    nine.push_back(donor());
                                for (uint32_t k = 0; k < 9 * bones; k++)
                                {
                                    Native::BoneAtom a;
                                    const auto f = [&](float most) { return std::bit_cast<float>(number(-most, most)); };
                                    a.turn = { f(1), f(1), f(1), f(1) };
                                    const float by = 1.0f / std::sqrt(a.turn.x * a.turn.x + a.turn.y * a.turn.y + a.turn.z * a.turn.z + a.turn.w * a.turn.w + 0.0001f);
                                    a.turn = { a.turn.x * by, a.turn.y * by, a.turn.z * by, a.turn.w * by }, a.place = { f(50), f(50), f(50) }, a.scale = 1.0f + f(0.5f);
                                    square.push_back(a);
                                }
                            }
                            else
                            {
                                set(at, 236 | 2 << 16, u"bValid", Pick(8) != 0, Change::As::Bit), flip(at, 236, 4, u"bEnableCaching"), flip(at, 236, 5, u"bAdditive");
                                flip(at, 320, 0, u"bSetToZeroIfLimitExceeded"), flip(at, 320, 1, u"bAimFlipInProgress"), set(at, 304, u"LookType", Pick(2), Change::As::Byte);
                                set(at, 264, u"YawMin", number(-170, -20)), set(at, 268, u"YawMax", number(20, 170)), set(at, 272, u"PitchMin", number(-90, -10)), set(at, 276, u"PitchMax", number(10, 90));
                                set(at, 296, u"ValueU", number(-1, 1)), set(at, 300, u"ValueV", number(-1, 1)), set(at, 240, u"Time", number(0, 2)), set(at, 248, u"MaxAnimSeqLength", Pick(6) ? number(1, 2) : 0), set(at, 244, u"DeltaTime", number(0, 0.1f));
                                set(at, 316, u"InterpolationTime", number(0, 0.2f)), set(at, 332, u"MaxAllowedYawChange", Pick(2) ? 0 : number(0, 180)), set(at, 336, u"MaxAllowedPitchChange", Pick(2) ? 0 : number(0, 90));
                                set(at, 340, u"ActualYaw", number(-170, 170)), set(at, 344, u"ActualPitch", number(-90, 90)), set(at, 348, u"PreviousYaw", number(-170, 170)), set(at, 352, u"PreviousPitch", number(-90, 90));
                                set(at, 288, u"ReferenceAnimSeq", donor(), Change::As::Object), set(at, 292, u"ReferenceAnimLinkupIndex", Pick(4) ? uint32_t(donors_linkup) : ~0u);
                                float yaw = -150;
                                for (uint32_t k = 1 + Pick(5); k; k--)
                                {
                                    fan.push_back({ std::bit_cast<uint32_t>(yaw), Pick(6) ? number(-90, -10) : 0, Pick(6) ? number(10, 90) : 0, donor(), donor(), donor(), uint32_t(donors_linkup), uint32_t(donors_linkup), uint32_t(donors_linkup) });
                                    yaw += Pick(6) ? float(Pick(100)) : 0.0f;
                                }
                            }
                        }
                        const std::array<Native::Vector, 2> ways{ Native::Vector{ float(Pick(2001)) - 1000, float(Pick(2001)) - 1000, float(Pick(2001)) - 1000 }, Native::Vector{ float(Pick(3)) - 1, float(Pick(3)) - 1, float(Pick(3)) - 1 } };
                        const auto prepare_native = [&] {
                            if (donors.empty())
                                return;
                            Native::Field<ScriptName>(m_machine, *o, u"ReferenceBoneName") = measured;
                            if (ScriptObject& to = *m_to_native.at(person); is(&to, u"SHGame.SHPawn"))
                                Native::Field<Native::Vector>(m_machine, to, u"LookDirection") = ways[0], Native::Field<Native::Vector>(m_machine, to, u"AimDirection") = ways[1];
                            if (looks)
                            {
                                const auto& v = *o->type->by_name.at({ m_world.Names().Index(u"m_AnimSequences"), 0 });
                                for (uint32_t k = 0; k < 9; k++)
                                    *reinterpret_cast<ScriptObject**>(o->data + v.offset + k * v.element_size) = m_to_native.at(nine[k]);
                                ScriptArray& a = Native::Field<ScriptArray>(m_machine, *o, u"m_BoneAtoms");
                                Native::ResizeArray(Native::ElementOf(m_machine, *o, u"m_BoneAtoms"), a, int32_t(square.size()));
                                std::memcpy(a.data, square.data(), square.size() * sizeof(Native::BoneAtom));
                                return;
                            }
                            ScriptArray &a = Native::Field<ScriptArray>(m_machine, *o, u"Animations"), &sorted = Native::Field<ScriptArray>(m_machine, *o, u"SortedAnimations");
                            Native::ResizeArray(Native::ElementOf(m_machine, *o, u"Animations"), a, 0);
                            Native::ResizeArray(Native::ElementOf(m_machine, *o, u"Animations"), a, int32_t(fan.size())), Native::ResizeArray(Native::ElementOf(m_machine, *o, u"SortedAnimations"), sorted, int32_t(fan.size()));
                            for (size_t k = 0; k < fan.size(); k++)
                            {
                                reinterpret_cast<int32_t*>(sorted.data)[k] = int32_t(fan.size() - 1 - k); // the first is the last in the list
                                const Native::Members item = Native::InList(m_machine, *o, u"Animations", a, int32_t(fan.size() - 1 - k));
                                item.Get<uint32_t>(u"Yaw") = fan[k][0], item.Get<uint32_t>(u"PitchDown") = fan[k][1], item.Get<uint32_t>(u"PitchUp") = fan[k][2];
                                item.Get<ScriptObject*>(u"AnimSeqUp") = m_to_native.at(fan[k][3]), item.Get<ScriptObject*>(u"AnimSeqCenter") = m_to_native.at(fan[k][4]), item.Get<ScriptObject*>(u"AnimSeqDown") = m_to_native.at(fan[k][5]);
                                item.Get<uint32_t>(u"AnimLinkupIndexUp") = fan[k][6], item.Get<uint32_t>(u"AnimLinkupIndexCenter") = fan[k][7], item.Get<uint32_t>(u"AnimLinkupIndexDown") = fan[k][8];
                            }
                        };
                        const auto prepare_original = [&] {
                            if (donors.empty())
                                return;
                            const uint32_t there = at + (looks ? 412 : 324);
                            Write32(there, 0), Write32(there + 4, 0);
                            for (uint32_t k = 0; k < bones; k++)
                                if (skeleton->second.bones[k] == measured)
                                    std::memcpy(GuestMemory::Base() + there, GuestMemory::Base() + Read32(Read32(part + 496) + 136) + 80 * k, 8);
                            if (is(m_to_native.at(person), u"SHGame.SHPawn"))
                                for (uint32_t k = 0; k < 6; k++)
                                    Write32(person + 1744 + 4 * k, std::bit_cast<uint32_t>(k < 3 ? (&ways[0].x)[k] : (&ways[1].x)[k - 3]));
                            const auto list = [&](uint32_t to, uint32_t size, size_t count) {
                                const uint32_t items = Allocate(size * uint32_t(count));
                                std::memset(GuestMemory::Base() + items, 0, size * count);
                                Write32(to, items), Write32(to + 4, uint32_t(count)), Write32(to + 8, uint32_t(count));
                                return items;
                            };
                            if (looks)
                            {
                                for (uint32_t k = 0; k < 9; k++)
                                    Write32(at + 308 + 4 * k, nine[k]);
                                const uint32_t atoms_of = list(at + 344, 32, square.size());
                                for (uint32_t k = 0; k < 8 * square.size(); k++)
                                    Write32(atoms_of + 4 * k, std::bit_cast<uint32_t>(reinterpret_cast<const float*>(square.data())[k]));
                                return;
                            }
                            const uint32_t items = list(at + 224, 60, fan.size()), order = list(at + 252, 4, fan.size());
                            for (uint32_t k = 0; k < fan.size(); k++)
                            {
                                Write32(order + 4 * k, uint32_t(fan.size()) - 1 - k);
                                const uint32_t item = items + 60 * (uint32_t(fan.size()) - 1 - k);
                                for (uint32_t n = 0; n < 9; n++)
                                    Write32(item + (n < 3 ? 4 * n : 36 + 4 * (n - 3)), fan[k][n]);
                            }
                        };
                        std::vector<std::pair<uint32_t, float>> weights;
                        for (const auto& [one, what] : all)
                            if (i >= 2 && is(what, u"Engine.AnimNodeBlendBase"))
                                // The first always counts: without any the bones are left as they were in memory.
                                for (uint32_t k = 0; k < Read32(one + 228); k++)
                                    weights.emplace_back(Read32(one + 224) + 80 * k + 12, Pick(3) || !k ? float(Pick(1000) + 1) / 1000.0f : 0.0f);
                        const uint8_t eased = uint8_t(i >= 2 && is(o, u"Engine.AnimNodeBlendBase") ? Pick(7) : 0);
                        Native::Pose pose(bones);
                        pose.root = { { 0.5f, 0, 0, 0 }, {}, 2.0f }; // which some leave as it is
                        const auto native = [&] {
                            for (const auto& [of, offset, name, value, as] : changes)
                                if (ScriptObject& to = *m_to_native.at(of); as == Change::As::Byte)
                                    Native::Field<uint8_t>(m_machine, to, name) = uint8_t(value);
                                else if (as == Change::As::Three)
                                {
                                    const auto& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                                    for (uint32_t k = 0; k < 3; k++)
                                        reinterpret_cast<uint8_t*>(to.data)[v.offset + k * v.element_size] = uint8_t(value >> (8 * k));
                                }
                                else if (as == Change::As::Bit)
                                    Native::Field<bool>(m_machine, to, name) = value != 0;
                                else if (as == Change::As::Object)
                                    Native::Field<ScriptObject*>(m_machine, to, name) = m_to_native.at(value);
                                else
                                    Native::Field<uint32_t>(m_machine, to, name) = value;
                            if (!queue.empty())
                            {
                                ScriptArray& a = Native::Field<ScriptArray>(m_machine, *o, u"CustomSequenceQueue");
                                Native::ResizeArray(Native::ElementOf(m_machine, *o, u"CustomSequenceQueue"), a, int32_t(queue.size()));
                                for (size_t k = 0; k < queue.size(); k++)
                                {
                                    const Native::Members item = Native::InList(m_machine, *o, u"CustomSequenceQueue", a, int32_t(k));
                                    item.Get<float>(u"BlendTime") = queue[k][0], item.Get<float>(u"BlendTime2Go") = queue[k][1], item.Get<float>(u"CurrentTime") = queue[k][2];
                                    item.Get<float>(u"PreviousTime") = queue[k][3], item.Get<bool>(u"bPlaying") = queue[k][4] != 0;
                                }
                            }
                            size_t next = 0;
                            for (const auto& [one, what] : all)
                                if (i >= 2 && is(what, u"Engine.AnimNodeBlendBase"))
                                    for (uint32_t k = 0; k < Read32(one + 228); k++)
                                        Native::InList(m_machine, *m_machine.Use(what), u"Children", Native::Field<ScriptArray>(m_machine, *what, u"Children"), int32_t(k)).Get<float>(u"Weight") = weights[next++].second;
                            if (eased)
                                Native::Field<uint8_t>(m_machine, *o, u"BlendType") = eased;
                            prepare_native();
                            Native::PoseOf(m_machine, m_engine, *o, needed, pose);
                        };
                        const uint32_t block = Allocate(64), atoms = Allocate(32 * bones), root = Allocate(32), list = Allocate(bones);
                        const auto original = [&] {
                            for (const auto& [of, offset, name, value, as] : changes)
                                if (as == Change::As::Byte)
                                    GuestMemory::Base()[of + offset] = uint8_t(value);
                                else if (as == Change::As::Three)
                                    for (uint32_t k = 0; k < 3; k++)
                                        GuestMemory::Base()[of + offset + k] = uint8_t(value >> (8 * k));
                                else if (as == Change::As::Bit)
                                {
                                    const uint32_t there = of + (offset & 0xFFFF), mask = 0x80000000u >> (offset >> 16);
                                    Write32(there, value ? Read32(there) | mask : Read32(there) & ~mask);
                                }
                                else
                                    Write32(of + offset, value);
                            if (!queue.empty())
                            {
                                const uint32_t items = Allocate(20 * uint32_t(queue.size()));
                                for (uint32_t k = 0; k < queue.size(); k++)
                                    for (uint32_t n = 0; n < 5; n++)
                                        Write32(items + 20 * k + 4 * n, n < 4 ? std::bit_cast<uint32_t>(queue[k][n]) : queue[k][n] != 0 ? 0x80000000u : 0);
                                Write32(at + 392, items), Write32(at + 396, uint32_t(queue.size())), Write32(at + 400, uint32_t(queue.size()));
                            }
                            for (const auto& [there, value] : weights)
                                Write32(there, std::bit_cast<uint32_t>(value));
                            if (eased)
                                GuestMemory::Base()[at + 240] = eased;
                            prepare_original();
                            Write32(root, 0x3F000000), Write32(root + 28, 0x40000000);
                            std::memcpy(GuestMemory::Base() + list, needed.data(), needed.size());
                            Write32(block, atoms), Write32(block + 4, bones), Write32(block + 8, bones);
                            Write32(block + 12, list), Write32(block + 16, uint32_t(needed.size())), Write32(block + 20, bones);
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = at, ctx.r4.u64 = block, ctx.r5.u64 = block + 12, ctx.r6.u64 = root, ctx.r7.u64 = block + 24, ctx.r8.u64 = block + 28;
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(at) + 356)));
                        };
                        std::string why;
                        // With fewer bones, what is remembered of the others has never been set.
                        m_unset = needed.size() == bones ? nullptr : u"Engine.AnimNode.CachedBoneAtoms";
                        m_vectors = true;
                        const int outcome = Both(cls, "round " + std::to_string(i), *o, round++, why, native, original, [&](const Check&, const Differ& differ) {
                            const auto compare = [&](const std::string& what, uint32_t there, const Native::BoneAtom& mine) {
                                std::string theirs, ours;
                                bool same = true;
                                for (uint32_t n = 0; n < 8; n++)
                                {
                                    const float a = std::bit_cast<float>(Read32(there + 4 * n)), b = reinterpret_cast<const float*>(&mine)[n];
                                    same = same && (std::memcmp(&a, &b, 4) == 0 || BothNothing(a, b));
                                    char text[40];
                                    std::snprintf(text, sizeof(text), "%.9g ", a), theirs += text;
                                    std::snprintf(text, sizeof(text), "%.9g ", b), ours += text;
                                }
                                if (!same)
                                    differ(what, theirs, ours);
                            };
                            for (const uint8_t bone : needed)
                                compare("bone " + std::to_string(bone), Read32(block) + 32 * bone, pose.bones[bone]);
                            compare("root", root, pose.root);
                            if ((Read32(block + 24) != 0) != pose.moves_root)
                                differ("moves the root", std::to_string(Read32(block + 24)), std::to_string(pose.moves_root));
                        });
                        m_unset = nullptr, m_vectors = false;
                        kind.good += outcome == 1, kind.bad += outcome == 0, kind.left += outcome < 0;
                        if (outcome < 0)
                            kind.reasons[why]++;
                    }
            }
            for (const auto& [cls, kind] : kinds)
                Report(("poses of " + cls).c_str(), kind.good, kind.bad, kind.left, kind.reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // The start of each animation tree, and of each of its nodes alone; in the later rounds with other settings before it.
        void RunStarts(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto is = [&](const ScriptObject* o, const char16_t* cls) { return o->type && m_program.IsA(o->type->id, m_program.Find(cls)); };
            struct Kind
            {
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            };
            std::map<std::string, Kind> kinds;
            std::vector<std::pair<uint32_t, ScriptObject*>> all, sequences;
            for (const auto& [address, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && address == m_to_guest.at(o))
                {
                    if (is(o, u"Engine.SkeletalMeshComponent") ? Read32(address + 508) != 0 : is(o, u"Engine.AnimNode") && Read32(address + 92) != 0)
                        all.emplace_back(address, o);
                    if (is(o, u"Engine.AnimNodeSequence") && Read32(address + 248))
                        sequences.emplace_back(address, o);
                }
            const uint32_t search = 0x837A99EC; // -31877:-26132, how often trees were searched
            uint32_t round = 0;
            for (const auto& [at, object] : all)
                for (uint32_t i = 0; i < 12; i++)
                {
                    if (round % g_parts != g_part)
                    {
                        round++;
                        continue;
                    }
                    ScriptObject* const o = m_machine.Use(object);
                    const uint32_t there = at;
                    const bool tree = is(o, u"Engine.SkeletalMeshComponent");
                    const uint32_t part = tree ? at : Read32(at + 92);
                    if (!m_to_native.contains(part) || !m_to_native.at(part)->type)
                    {
                        round++;
                        continue;
                    }
                    ScriptObject& component = *m_to_native.at(part);
                    const std::string cls = (tree ? "start of the tree of a " : "start of ") + Plain(m_program.Path(o->type->id));
                    Kind& kind = kinds[cls];
                    m_shown = kind.bad ? m_show : 0;
                    g_running = "starts";
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    g_runs++;
                    std::vector<std::function<void()>> here, original_side;
                    const auto word = [&](uint32_t offset, const char16_t* name, uint32_t value) {
                        here.push_back([this, o, name, value] { Native::Field<uint32_t>(m_machine, *o, name) = value; });
                        original_side.push_back([there, offset, value] { Write32(there + offset, value); });
                    };
                    const auto flip = [&](uint32_t offset, uint32_t bit, const char16_t* name, bool on) {
                        here.push_back([this, o, name, on] { Native::Field<bool>(m_machine, *o, name) = on; });
                        original_side.push_back([there, offset, bit, on] { Write32(there + offset, on ? Read32(there + offset) | 0x80000000u >> bit : Read32(there + offset) & ~(0x80000000u >> bit)); });
                    };
                    const auto real = [&](float least, float most) { return std::bit_cast<uint32_t>(least + (most - least) * float(Pick(1001)) / 1000.0f); };
                    // The name of an animation that some node of the same mesh plays, or of any other
                    std::vector<std::pair<uint32_t, ScriptObject*>> known;
                    for (const auto& one : sequences)
                        if (Read32(one.first + 92) == part && (known.empty() || Read32(Read32(one.first + 248) + 40) == Read32(Read32(known[0].first + 248) + 40)))
                            known.push_back(one);
                    const auto name_of = [&](uint32_t offset, const std::function<ScriptName&()>& to) {
                        if (known.empty())
                            return;
                        const auto& [address, what] = known[Pick(uint32_t(known.size()))];
                        const uint32_t from = address + 224;
                        here.push_back([this, to, what] { to() = Native::Field<ScriptName>(m_machine, *what, u"AnimSeqName"); });
                        original_side.push_back([there, offset, from] { Write32(there + offset, Read32(from)), Write32(there + offset + 4, Read32(from + 4)); });
                    };
                    const auto name = [&](uint32_t offset, const char16_t* variable) { name_of(offset, [this, o, variable]() -> ScriptName& { return Native::Field<ScriptName>(m_machine, *o, variable); }); };
                    if (i && tree)
                        flip(940, 10, u"bAnimTreeInitialised", Pick(2) != 0);
                    if (i && !tree)
                    {
                        word(116, u"NodeTotalWeight", real(0, 1));
                        if (is(o, u"Engine.AnimNodeBlendBase"))
                            for (uint32_t k = 0; k < Read32(at + 228); k++)
                            {
                                const uint32_t value = i & 1 ? 0 : real(0, 1), child = Read32(at + 224) + 80 * k;
                                here.push_back([this, o, k, value] { Native::InList(m_machine, *o, u"Children", Native::Field<ScriptArray>(m_machine, *o, u"Children"), int32_t(k)).Get<uint32_t>(u"Weight") = value; });
                                original_side.push_back([child, value] { Write32(child + 12, value); });
                            }
                        if (is(o, u"Engine.AnimNodeBlendList"))
                            word(272, u"ActiveChildIndex", Pick(5) - 1), flip(276, 0, u"bPlayActiveChild", Pick(6) == 0);
                        if (is(o, u"Engine.AnimNodeRandom"))
                        {
                            word(304, u"PendingChildIndex", Pick(4) - 1);
                            if (Pick(3) == 0)
                                here.push_back([this, o] { Native::Field<ScriptObject*>(m_machine, *o, u"PlayingSeqNode") = nullptr; }), original_side.push_back([there] { Write32(there + 300, 0); });
                            for (uint32_t k = 0; k < Read32(at + 292); k++)
                            {
                                const uint32_t chance = Pick(4) ? real(0, 1) : 0, counts = Pick(3) << 24 | Pick(4) << 16, still = Pick(4) == 0 ? 0x80000000u : 0, left = Pick(3) ? 0 : Pick(3), slow = real(-0.5f, 1), fast = real(0, 2);
                                here.push_back([=, this] {
                                    const Native::Members info = Native::InList(m_machine, *o, u"RandomInfo", Native::Field<ScriptArray>(m_machine, *o, u"RandomInfo"), int32_t(k));
                                    info.Get<uint32_t>(u"Chance") = chance, info.Get<uint8_t>(u"LoopCountMin") = uint8_t(counts >> 24), info.Get<uint8_t>(u"LoopCountMax") = uint8_t(counts >> 16);
                                    info.Get<bool>(u"bStillFrame") = still != 0, info.Get<uint8_t>(u"LoopCount") = uint8_t(left), info.Get<std::array<uint32_t, 2>>(u"PlayRateRange") = { slow, fast };
                                });
                                const uint32_t info = Read32(at + 288) + 32 * k;
                                original_side.push_back([=] { Write32(info, chance), Write32(info + 4, counts), Write32(info + 12, slow), Write32(info + 16, fast), Write32(info + 20, still), Write32(info + 24, left << 24); });
                            }
                        }
                        if (is(o, u"OurGameAnim.AnimNodeBlendBy"))
                            word(272, u"ActiveChild", Pick(3)), word(268, u"TimeToBlend", real(0, 1)), flip(284, 1, u"bTickWhenZeroWeight", Pick(2) != 0);
                        if (is(o, u"Engine.AnimNodeSequence"))
                        {
                            if (Pick(3))
                                name(224, u"AnimSeqName");
                            word(240, u"CurrentTime", real(0, 1));
                        }
                        if (is(o, u"OurGameAnim.AnimNodeCustomSequence"))
                            word(320, u"AnimEndPct", real(-0.5f, 1.5f)), flip(332, 4, u"bTickWhenZeroWeight", Pick(2) != 0);
                        if (is(o, u"OurGameAnim.AnimSubTreeNode"))
                            for (uint32_t k = 0; k < Read32(at + 260); k++)
                                if (Pick(2))
                                {
                                    const bool on = Pick(2) != 0;
                                    const uint32_t info = Read32(at + 256) + 40 * k + 12;
                                    here.push_back([this, o, k, on] { Native::InList(m_machine, *o, u"SubTreeInfos", Native::Field<ScriptArray>(m_machine, *o, u"SubTreeInfos"), int32_t(k)).Get<bool>(u"bConnectFreeInputs") = on; });
                                    original_side.push_back([info, on] { Write32(info, on ? Read32(info) | 0x40000000u : Read32(info) & ~0x40000000u); });
                                }
                        if (is(o, u"OurGameAnim.AnimStageNode") && component.type && is(&component, u"SHGame.SHAnimSkelMeshComponent"))
                        {
                            // What the left hand holds on to, and the weapon of the person if there is one
                            const uint32_t flags = Pick(4), use = Pick(3), hands = Read32(Read32(part + 76) + 1652), points = Read32(hands + 72), old = Read32(points + 28 * 2 + 20);
                            ScriptObject *const mesh = &component, *const inventory = m_to_native.at(hands), *const weapon = Pick(4) && old ? m_to_native.at(old) : nullptr;
                            here.push_back([=, this] {
                                Native::Field<bool>(m_machine, *mesh, u"bIsAiming") = flags & 1, Native::Field<bool>(m_machine, *mesh, u"bIsLeftHandIK") = flags & 2;
                                Native::InList(m_machine, *inventory, u"m_AttachPoints", Native::Field<ScriptArray>(m_machine, *inventory, u"m_AttachPoints"), 0).Get<ScriptObject*>(u"m_Weapon") = weapon;
                                if (weapon)
                                    Native::Inside(m_machine, *Native::Field<ScriptObject*>(m_machine, *weapon, u"m_WeaponSpec"), u"m_20Animation").Get<uint8_t>(u"m_UseIK") = uint8_t(use);
                            });
                            original_side.push_back([=] {
                                Write32(part + 1696, (Read32(part + 1696) & ~0x0A000000u) | (flags & 1 ? 0x08000000u : 0) | (flags & 2 ? 0x02000000u : 0));
                                Write32(points + 20, weapon ? old : 0);
                                if (weapon)
                                    GuestMemory::Base()[Read32(old + 100) + 100] = uint8_t(use);
                            });
                        }
                        if (is(o, u"OurGameAnim.AnimNodeUV"))
                        {
                            uint32_t offset = 224;
                            for (const char16_t* one : { u"AnimNameLU", u"AnimNameLC", u"AnimNameLD", u"AnimNameCU", u"AnimNameCC", u"AnimNameCD", u"AnimNameRU", u"AnimNameRC", u"AnimNameRD" })
                                name(offset, one), offset += 8;
                            flip(304, 2, u"bAdditiveBlend", Pick(2) != 0), flip(304, 3, u"bPosesOnly", Pick(2) != 0), flip(304, 7, u"bEnableCaching", Pick(2) != 0), word(356, u"m_AnimLinkupIndex", 77);
                        }
                        if (is(o, u"SHGame.AnimNodeLook"))
                            word(436, u"StoredLeftRightLookAngle", real(20, 90)), word(440, u"StoredUpDownLookAngle", real(20, 90)), flip(408, 1, u"bAimFlipInProgress", Pick(2) != 0);
                        if (is(o, u"OurGameAnim.AnimNodeUVMulti"))
                        {
                            for (uint32_t k = 0; k < Read32(at + 228); k++)
                            {
                                const uint32_t entry = Read32(at + 224) + 60 * k;
                                const auto item = [this, o, k] { return Native::InList(m_machine, *o, u"Animations", Native::Field<ScriptArray>(m_machine, *o, u"Animations"), int32_t(k)); };
                                uint32_t offset = 12;
                                for (const char16_t* one : { u"AnimNameDown", u"AnimNameCenter", u"AnimNameUp" })
                                    name_of(entry - at + offset, [item, one]() -> ScriptName& { return item().Get<ScriptName>(one); }), offset += 8;
                                offset = 0;
                                for (const auto& [one, most] : { std::pair{ u"Yaw", 200.0f }, std::pair{ u"PitchDown", 100.0f }, std::pair{ u"PitchUp", 100.0f } })
                                {
                                    const uint32_t value = real(-most, most), to = entry + offset;
                                    here.push_back([item, one, value] { item().Get<uint32_t>(one) = value; });
                                    original_side.push_back([to, value] { Write32(to, value); });
                                    offset += 4;
                                }
                            }
                            flip(236, 5, u"bAdditive", Pick(2) != 0), name(280, u"ReferenceAnimName");
                        }
                    }
                    const auto native = [&] {
                        m_engine.search = int32_t(Read32(search));
                        for (const auto& change : here)
                            change();
                        tree ? Native::StartTree(m_machine, m_engine, component, i != 2) : Native::StartNode(m_machine, m_engine, component, *o);
                    };
                    const auto original = [&] {
                        for (const auto& change : original_side)
                            change();
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = at, ctx.r4.u64 = tree ? i != 2 : part, ctx.r5.u64 = 0;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), tree ? 0x82711A90 : Read32(Read32(at) + 316)));
                    };
                    std::string why;
                    m_vectors = true;
                    const int outcome = Both(cls, "round " + std::to_string(i), *o, round++, why, native, original, nullptr);
                    m_vectors = false;
                    kind.good += outcome == 1, kind.bad += outcome == 0, kind.left += outcome < 0;
                    if (outcome < 0)
                        kind.reasons[why]++;
                }
            for (const auto& [cls, kind] : kinds)
                Report(cls.c_str(), kind.good, kind.bad, kind.left, kind.reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Copies of all animation trees, and meshes that get one: that of their own template, another one or none.
        void RunCopies(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto is = [&](const ScriptObject* o, const char16_t* cls) { return o->type && m_program.IsA(o->type->id, m_program.Find(cls)); };
            std::vector<std::pair<uint32_t, ScriptObject*>> trees, meshes;
            for (const auto& [address, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && address == m_to_guest.at(o))
                {
                    if (is(o, u"Engine.AnimTree"))
                        trees.emplace_back(address, o);
                    if (is(o, u"Engine.SkeletalMeshComponent") && Read32(address + 496) && Read32(address + 76))
                        meshes.emplace_back(address, o);
                }
            uint32_t round = 0;
            uint32_t good[2] = {}, bad[2] = {}, left[2] = {};
            std::map<std::string, uint32_t> reasons[2];
            const auto run = [&](size_t what, uint32_t at, ScriptObject* object, uint32_t from, ScriptObject* tree) {
                if (round % g_parts != g_part)
                {
                    round++;
                    return;
                }
                m_shown = bad[what] ? m_show : 0;
                g_running = "copies";
                g_arena = kArena;
                std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                m_random.seed(round);
                g_runs++;
                ScriptObject* const o = m_machine.Use(object);
                const auto native = [&] {
                    m_engine.search = int32_t(Read32(0x837A99EC));
                    what == 0 ? void(Native::CopyTree(m_machine, m_engine, *o, nullptr)) : Native::GiveTree(m_machine, m_engine, *o, tree);
                };
                const auto original = [&] {
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = at, ctx.r4.u64 = what == 0 ? 0xFFFFFFFFu : from, ctx.r5.u64 = 0;
                    return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), what == 0 ? Read32(Read32(at) + 464) : 0x827118A0));
                };
                std::string why;
                m_vectors = true;
                m_unset = u"Engine.SkeletalMeshComponent.AnimTickWeightsArray"; // the original does not set the new ones
                const int outcome = Both(what == 0 ? "copy of a tree" : "a tree for a mesh", tree ? Plain(tree->path) : "none", *o, round++, why, native, original, nullptr);
                m_vectors = false;
                m_unset = nullptr;
                good[what] += outcome == 1, bad[what] += outcome == 0, left[what] += outcome < 0;
                if (outcome < 0)
                    reasons[what][why]++;
            };
            for (const auto& [at, o] : trees)
                run(0, at, o, 0, o);
            for (const auto& [at, o] : meshes)
            {
                const uint32_t own = Read32(at + 504);
                run(1, at, o, 0, nullptr);
                for (const auto& [from, tree] : trees)
                    if (from == own || Read32(at + 508) == from || round % 2 == 0)
                        run(1, at, o, from, tree);
                    else
                        round++;
            }
            const char* const names[] = { "copies of animation trees", "meshes that get an animation tree" };
            for (size_t i = 0; i < 2; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Meshes with bones: out of the world, in again, their pose now and what hangs on them.
        void RunMeshes(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr size_t kWays = 7;
            std::vector<ScriptObject*> meshes, actors, parts;
            for (const auto& [address, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && address == m_to_guest.at(o))
                {
                    const auto is = [&](const char16_t* cls) { return m_program.IsA(o->type->id, m_program.Find(cls)); };
                    if (is(u"Engine.SkeletalMeshComponent") && Read32(address + 496) && Read32(address + 604))
                        meshes.push_back(o);
                    if (is(u"Engine.SkeletalMeshComponent") || is(u"Engine.StaticMeshComponent"))
                        parts.push_back(o);
                    if (is(u"Engine.Actor") && Read32(address + 160) && std::ranges::any_of(m_engine.levels, [&](const Native::Level& l) { return std::ranges::find(l.actors, o) != l.actors.end(); }))
                        actors.push_back(o);
                }
            const char* const names[kWays] = { "meshes with bones that leave", "meshes with bones that enter", "whole poses", "meshes with bones that are renewed", "meshes with bones that move", "ways of a root bone", "places of people's meshes" };
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            for (const auto& [address, object] : m_by_address)
            {
                const uint32_t at = address;
                if (!object->type || m_world.IsClassDefault(*object) || at != m_to_guest.at(object) || !m_program.IsA(object->type->id, m_program.Find(u"Engine.SkeletalMeshComponent")) || !Read32(at + 496) || !Read32(at + 76))
                    continue;
                const bool of_pawn = m_program.IsA(m_to_native.at(Read32(at + 76))->type->id, m_program.Find(u"Engine.Pawn"));
                for (uint32_t i = 0; i < (of_pawn ? 900u : 120u); i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    const size_t way = i % kWays;
                    if ((m_only == "root" && way != 5) || (m_only == "places" && way != 6) || (way == 6 && (!m_program.IsA(object->type->id, m_program.Find(u"SHGame.SHAnimSkelMeshComponent")) || !of_pawn)))
                        continue;
                    m_shown = bad[way] ? m_show : 0;
                    g_running = names[way] + std::string(" ") + Plain(object->path);
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    g_runs++;
                    const uint32_t choice = i / kWays, matrix = Allocate(64), owner = Read32(at + 76), scene = Read32(at + 72);
                    // From somewhere else, or where its parent is now.
                    Native::Matrix parent;
                    for (uint32_t k = 0; k < 16; k++)
                    {
                        const uint32_t bits = Read32(at + 352 + 4 * k);
                        parent.m[k / 4][k % 4] = std::bit_cast<float>(bits) + (choice % 2 && k >= 12 && k < 15 ? float(Pick(200)) - 100.0f : 0.0f);
                        Write32(matrix + 4 * k, std::bit_cast<uint32_t>(parent.m[k / 4][k % 4]));
                    }
                    const bool seen = Pick(2) != 0, ignores = Pick(4) == 0, again = Pick(3) == 0, resized = way == 2 && Pick(4) == 0;
                    const float seconds = choice == 0 ? 0.0f : 1.0f / float(20 + Pick(100));
                    ScriptObject* const o = m_machine.Use(object);
                    const auto set = [&](const char16_t* flag, uint32_t word, uint32_t bit, bool value, bool is_native) {
                        if (is_native)
                            Native::Field<bool>(m_machine, *o, flag) = value;
                        else
                            Write32(at + word, value ? Read32(at + word) | bit : Read32(at + word) & ~bit);
                    };
                    // The memory holds few kinds of meshes, so that most of what matters is made up: the same on both sides.
                    std::vector<std::function<void(bool)>> changes;
                    const auto give = [&](ScriptObject& to, const char16_t* name, uint32_t offset, auto value) {
                        const uint32_t there = m_to_guest.at(&to) + offset;
                        changes.push_back([this, &to, name, there, value](bool is_native) {
                            using T = std::remove_const_t<decltype(value)>;
                            if (is_native)
                                Native::Field<T>(m_machine, to, name) = value;
                            else if constexpr (std::is_same_v<T, uint8_t>)
                                GuestMemory::Base()[there] = value;
                            else if constexpr (std::is_pointer_v<T>)
                                Write32(there, value ? m_to_guest.at(value) : 0);
                            else
                            {
                                std::array<uint32_t, sizeof(T) / 4> words;
                                std::memcpy(words.data(), &value, sizeof(T));
                                for (uint32_t k = 0; k < words.size(); k++)
                                    Write32(there + 4 * k, words[k]);
                            }
                        });
                    };
                    const auto flag = [&](ScriptObject& to, const char16_t* name, uint32_t offset, uint32_t bit, bool value) {
                        const uint32_t there = m_to_guest.at(&to) + offset;
                        changes.push_back([this, &to, name, there, bit, value](bool is_native) {
                            if (is_native)
                                Native::Field<bool>(m_machine, to, name) = value;
                            else
                                Write32(there, value ? Read32(there) | bit : Read32(there) & ~bit);
                        });
                    };
                    const auto real = [&](float most) { return (float(Pick(20001)) / 10000.0f - 1.0f) * most; };
                    const uint32_t mesh = Read32(at + 496), bones = Read32(mesh + 140);
                    const auto bone_name = [&](uint32_t bone) { return m_engine.skeletons.at(m_to_native.at(mesh)).bones[bone]; };
                    const auto name_there = [&](uint32_t to, uint32_t bone) { std::memcpy(GuestMemory::Base() + to, GuestMemory::Base() + Read32(mesh + 136) + 80 * bone, 8); };
                    const auto turn = [&] { return Native::Rotator{ int32_t(Pick(65536)), int32_t(Pick(65536)), int32_t(Pick(65536)) }; };
                    if (choice > 3)
                    {
                        const auto maybe = [&](uint32_t one_of) { return Pick(one_of) == 0; };
                        if (maybe(2))
                        {
                            give(*o, u"ForcedLodModel", 848, int32_t(Pick(4)));
                            give(*o, u"MinLodModel", 852, int32_t(Pick(4)));
                            give(*o, u"PredictedLODLevel", 856, int32_t(0));
                            give(*o, u"OldPredictedLODLevel", 860, int32_t(Pick(3)));
                        }
                        give(*o, u"MaxDistanceFactor", 864, real(1.0f));
                        give(*o, u"MinDistFactorForKinematicUpdate", 928, maybe(2) ? 0.0f : real(1.0f));
                        flag(*o, u"bUpdateSkelWhenNotRendered", 940, 0x20000000, maybe(2));
                        flag(*o, u"bNotUpdatingKinematicDueToDistance", 940, 0x04000000, maybe(2));
                        flag(*o, u"HiddenGame", 292, 0x20000000, maybe(3));
                        flag(*o, u"bIgnoreOwnerHidden", 292, 0x02000000, maybe(2));
                        flag(*o, u"bCastHiddenShadow", 292, 0x20, maybe(3));
                        flag(*m_to_native.at(owner), u"bHidden", 176, 0x40000000, maybe(3));
                        flag(*o, u"bHasHadPhysicsBlendedIn", 940, 0x8000, maybe(2));
                        flag(*o, u"bUpdatedFixedClothVerts", 956, 0x400000, maybe(2));
                        flag(*o, u"bForceDiscardRootMotion", 940, 0x02000000, maybe(4));
                        flag(*o, u"bSkipAllUpdateWhenPhysicsAsleep", 940, 0x80000000, maybe(4));
                        flag(*o, u"bAlwaysUseInstanceWeights", 956, 0x10000, maybe(2));
                        give(*o, u"FramesPhysicsAsleep", 932, int32_t(4 + Pick(4)));
                        give(*o, u"DetailMode", 282, uint8_t(Pick(4)));
                        give(*o, u"bForceRefpose", 872, int32_t(maybe(4)));
                        if (maybe(2))
                            give(*o, u"InitTag", 912, int32_t(Read32(at + 912) + 1));
                        if (maybe(2))
                        {
                            give(*o, u"RootMotionMode", 1412, uint8_t(Pick(5)));
                            give(*o, u"PreviousRMM", 1413, uint8_t(Pick(5)));
                            give(*o, u"PendingRMM", 1414, uint8_t(Pick(5)));
                            give(*o, u"OldPendingRMM", 1415, uint8_t(Pick(5)));
                            give(*o, u"bRMMOneFrameDelay", 1416, int32_t(Pick(2)));
                            give(*o, u"RootMotionVelocity", 1376, Native::Vector{ real(9), real(9), real(9) });
                            const uint32_t there = at + 1344;
                            const Native::Quaternion q{ 0.6f, 0.0f, 0.8f, 0.0f };
                            changes.push_back([this, there, o, q](bool is_native) {
                                if (is_native)
                                    Native::Inside(m_machine, *o, u"RootMotionDelta").Get<Native::Quaternion>(u"Rotation") = q, Native::Inside(m_machine, *o, u"RootMotionDelta").Get<Native::Vector>(u"Translation") = { 1, 2, 3 };
                                else
                                    for (uint32_t k = 0; k < 7; k++)
                                        Write32(there + 4 * k, std::bit_cast<uint32_t>(std::array<float, 7>{ q.x, q.y, q.z, q.w, 1, 2, 3 }[k]));
                            });
                        }
                        ScriptObject* const whose = owner ? m_machine.Use(m_to_native.at(owner)) : nullptr;
                        uint32_t below = 0;
                        const auto carries = [&](uint32_t what, uint32_t actor) { // or is it
                            while (actor && actor != what)
                                actor = Read32(actor + 160);
                            return actor != 0;
                        };
                        const bool pawn = whose && m_program.IsA(whose->type->id, m_program.Find(u"Engine.Pawn"));
                        if (way == 5 || maybe(2)) // its animations move the actor
                        {
                            std::set<uint32_t> known;
                            const std::function<void(uint32_t)> each = [&](uint32_t node) {
                                if (!node || !m_to_native.contains(node) || !known.insert(node).second)
                                    return;
                                ScriptObject* const one = m_machine.Use(m_to_native.at(node));
                                const auto is = [&](const char16_t* cls) { return m_program.IsA(one->type->id, m_program.Find(cls)); };
                                if (is(u"Engine.AnimNodeBlendBase"))
                                    for (uint32_t k = 0; k < Read32(node + 228); k++)
                                        each(Read32(Read32(node + 224) + 72 * k + 8));
                                if (!is(u"Engine.AnimNodeSequence") || !Read32(node + 248))
                                    return;
                                const float length = std::bit_cast<float>(Read32(Read32(node + 248) + 104));
                                give(*one, u"PreviousTime", 244, float(Pick(1001)) / 1000.0f * length);
                                for (const auto& [there, name] : { std::pair{ 296u, u"RootBoneOption" }, std::pair{ 299u, u"RootRotationOption" } })
                                    if (const uint8_t option = uint8_t(maybe(4) ? Pick(3) : 2); there == 296u || !maybe(3))
                                        changes.push_back([this, one, node, there, name, option](bool is_native) {
                                            std::memset(is_native ? reinterpret_cast<uint8_t*>(&Native::Field<uint8_t>(m_machine, *one, name)) : GuestMemory::Base() + node + there, option, 3);
                                        });
                            };
                            each(Read32(at + 504));
                            give(*o, u"RootMotionRotationMode", 1420, uint8_t(Pick(3)));
                            flag(*o, u"bRootMotionExtractedNotify", 940, 0x00800000, maybe(4));
                            flag(*o, u"bRootMotionModeChangeNotify", 940, 0x01000000, maybe(2));
                            if (maybe(3))
                                give(*o, u"RootMotionAccelScale", 1400, Native::Vector{ real(2), 1.0f, real(2) });
                            if (whose && maybe(2))
                                flag(*whose, u"bHardAttach", 180, 0x00400000, true);
                            if (whose && maybe(3) && !actors.empty())
                                if (const uint32_t base = m_to_guest.at(actors[Pick(uint32_t(actors.size()))]); !carries(owner, base))
                                    give(*whose, u"Base", 160, m_machine.Use(m_to_native.at(base))), below = base;
                            if (pawn)
                                flag(*whose, u"bLockDesiredRotation", 520, 0x100, maybe(4));
                        }
                        if (way == 6)
                        {
                            const auto part = [&](float most) { return float(Pick(10001)) / 10000.0f * most; };
                            Native::Vector here = Native::Field<Native::Vector>(m_machine, *whose, u"Location");
                            if (!maybe(4) && !actors.empty()) // near something else
                            {
                                here = Native::Field<Native::Vector>(m_machine, *m_machine.Use(actors[Pick(uint32_t(actors.size()))]), u"Location");
                                here = { here.x + real(60), here.y + real(60), here.z + real(60) };
                                give(*whose, u"Location", 84, here);
                            }
                            const Native::Vector jump = maybe(4) ? Native::Vector{ real(300), real(300), real(100) } : Native::Vector{ real(20), real(20), maybe(3) ? 0.0f : real(12) };
                            give(*o, u"PreviousPawnLocation", 1948, Native::Vector{ here.x + jump.x, here.y + jump.y, here.z + jump.z });
                            give(*o, u"MeshZLocation", 1940, here.z - 90.0f + real(60)), give(*o, u"TargetMeshZLocation", 1944, here.z - 90.0f + real(80));
                            give(*o, u"AimingItemType", 1936, uint8_t(Pick(6)));
                            flag(*o, u"bIsAiming", 1696, 0x08000000, !maybe(3)), flag(*o, u"bIsTeleport", 1696, 0x20000, maybe(2));
                            flag(*o, u"bTickedFromOtherMeshComp", 1696, 0x8000, maybe(6)), flag(*o, u"bMeshTraslationUpdated", 1696, 0x100000, maybe(2));
                            give(*o, u"ItemMeshDelta", 2012, maybe(3) ? Native::Vector{} : Native::Vector{ real(20), real(20), real(5) });
                            give(*o, u"ExternalTranslation", 1976, maybe(2) ? Native::Vector{} : Native::Vector{ real(5), real(5), real(5) });
                            give(*o, u"MeshTranslateMaxPawnSpeedZ", 1988, 50.0f + part(300)), give(*o, u"MeshTranslateMaxInterpTime", 1992, part(0.3f)), give(*o, u"MeshTranslateMinInterpTime", 1996, part(0.1f));
                            if (maybe(2))
                                give(*whose, u"Rotation", 96, Native::Rotator{ maybe(3) ? int32_t(Pick(8192)) : 0, int32_t(Pick(65536)), 0 });
                            const float about = part(6.28f);
                            give(*whose, u"AimDirection", 1756, Native::Vector{ std::cos(about), std::sin(about), real(0.3f) });
                        }
                        if (pawn && maybe(6)) // a curve moves it
                        {
                            const uint32_t points = Allocate(3 * 44), count = Pick(4);
                            std::array<Native::CurvePoint<Native::Vector>, 3> keys{};
                            for (uint32_t k = 0; k < 3; k++)
                            {
                                keys[k] = { float(k) * 0.05f, { real(20), real(20), real(3) }, { real(9), real(9), 0 }, { real(9), 0, real(9) }, uint8_t(Pick(3)) };
                                for (uint32_t w = 0; w < 10; w++)
                                    Write32(points + 44 * k + 4 * w, reinterpret_cast<const uint32_t*>(&keys[k])[w]);
                                GuestMemory::Base()[points + 44 * k + 40] = keys[k].mode;
                            }
                            flag(*whose, u"bRootMotionFromInterpCurve", 520, 0x20, true);
                            give(*whose, u"RootMotionInterpRate", 1088, 1.0f), give(*whose, u"RootMotionInterpCurrentTime", 1092, float(Pick(1000)) * 1e-4f);
                            give(*whose, u"RootMotionInterpCurveLastValue", 1096, maybe(5) ? keys[0].value : Native::Vector{ real(20), real(20), real(3) });
                            changes.push_back([this, whose, there = owner + 1068, points, count, keys](bool is_native) {
                                if (!is_native)
                                    return Write32(there, points), Write32(there + 4, count), Write32(there + 8, 3);
                                const Native::Members curve = Native::Inside(m_machine, *whose, u"RootMotionInterpCurve").Inside(u"Curve");
                                Native::ScriptArray& all = curve.Get<Native::ScriptArray>(u"Points");
                                Native::ResizeArray(curve.ElementOf(u"Points"), all, int32_t(count));
                                std::memcpy(all.data, keys.data(), count * sizeof(keys[0]));
                            });
                        }
                        if (maybe(3)) // these are made anew
                            changes.push_back([this, at, o](bool is_native) {
                                is_native ? void(Native::Field<Native::ScriptArray>(m_machine, *o, u"BoneVisibility").count = 0) : Write32(at + 1436, 0);
                                is_native ? void(Native::Field<Native::ScriptArray>(m_machine, *o, u"LODInfo").count = 0) : Write32(at + 976, 0);
                            });
                        if (maybe(3))
                        {
                            ScriptObject* other = meshes[Pick(uint32_t(meshes.size()))];
                            for (uint32_t k = 0; k < 50 && maybe(2) && Read32(m_to_guest.at(other) + 496) != mesh; k++)
                                other = meshes[Pick(uint32_t(meshes.size()))];
                            if (other != object)
                                give(*o, u"ParentAnimComponent", 676, m_machine.Use(other));
                        }
                        if (maybe(2) && !actors.empty() && bones) // an actor that stands on a bone
                        {
                            ScriptObject* const rider = m_machine.Use(actors[Pick(uint32_t(actors.size()))]);
                            const uint32_t list = Allocate(4), there = m_to_guest.at(rider), bone = Pick(bones);
                            if (there != owner && !carries(there, below ? below : owner))
                            {
                                give(*rider, u"Base", 160, m_to_native.at(owner));
                                give(*rider, u"BaseSkelComponent", 356, o);
                                give(*rider, u"RelativeLocation", 380, Native::Vector{ real(50), real(50), real(50) });
                                give(*rider, u"RelativeRotation", 392, turn());
                                flag(*rider, u"bIgnoreBaseRotation", 180, 0x200000, maybe(2));
                                changes.push_back([this, rider, list, there, bone, owner, name = bone_name(bone), name_there](bool is_native) {
                                    if (is_native)
                                    {
                                        ScriptObject& on = *m_machine.Use(m_to_native.at(owner));
                                        Native::ScriptArray& all = Native::Field<Native::ScriptArray>(m_machine, on, u"Attached");
                                        Native::ResizeArray(Native::ElementOf(m_machine, on, u"Attached"), all, 1);
                                        *reinterpret_cast<ScriptObject**>(all.data) = rider;
                                        Native::Field<ScriptName>(m_machine, *rider, u"BaseBoneName") = name;
                                        return;
                                    }
                                    Write32(list, there), Write32(owner + 368, list), Write32(owner + 372, 1), Write32(owner + 376, 1);
                                    name_there(there + 360, bone);
                                });
                            }
                        }
                        if (maybe(2) && bones) // something that hangs on a bone
                        {
                            ScriptObject* const part = m_machine.Use(parts[Pick(uint32_t(parts.size()))]);
                            const uint32_t list = Allocate(48), there = m_to_guest.at(part), bone = Pick(bones);
                            const Native::Vector place{ real(50), real(50), real(50) }, scale = maybe(3) ? Native::Vector{} : Native::Vector{ 1.0f + real(0.5f), 1.0f, 2.0f };
                            const Native::Rotator turned = turn();
                            if (part != o)
                                changes.push_back([this, o, at, part, there, list, bone, place, scale, turned, name = bone_name(bone), name_there](bool is_native) {
                                    if (is_native)
                                    {
                                        Native::ScriptArray& all = Native::Field<Native::ScriptArray>(m_machine, *o, u"Attachments");
                                        Native::ResizeArray(Native::ElementOf(m_machine, *o, u"Attachments"), all, 1);
                                        const Native::Members one = Native::InList(m_machine, *o, u"Attachments", all, 0);
                                        one.Get<ScriptObject*>(u"Component") = part, one.Get<ScriptName>(u"BoneName") = name;
                                        one.Get<Native::Vector>(u"RelativeLocation") = place, one.Get<Native::Vector>(u"RelativeScale") = scale, one.Get<Native::Rotator>(u"RelativeRotation") = turned;
                                        return;
                                    }
                                    Write32(at + 812, list), Write32(at + 816, 1), Write32(at + 820, 1), Write32(list, there);
                                    name_there(list + 4, bone);
                                    const std::array<float, 3> p{ place.x, place.y, place.z }, by{ scale.x, scale.y, scale.z };
                                    const std::array<int32_t, 3> r{ turned.pitch, turned.yaw, turned.roll };
                                    for (uint32_t k = 0; k < 3; k++)
                                        Write32(list + 12 + 4 * k, std::bit_cast<uint32_t>(p[k])), Write32(list + 24 + 4 * k, uint32_t(r[k])), Write32(list + 36 + 4 * k, std::bit_cast<uint32_t>(by[k]));
                                });
                        }
                    }
                    const auto prepare = [&](bool is_native) {
                        for (const auto& change : changes)
                            change(is_native);
                        const float now = seen ? 1.0e6f : -1.0e6f;
                        is_native ? void(Native::Field<float>(m_machine, *o, u"LastRenderTime") = now) : Write32(at + 464, std::bit_cast<uint32_t>(now));
                        is_native ? void(Native::Field<int32_t>(m_machine, *o, u"bIgnoreControllers") = ignores) : Write32(at + 900, ignores);
                        if (again)
                            is_native ? void(Native::Field<int32_t>(m_machine, *o, u"bRequiredBonesUpToDate") = 0) : Write32(at + 924, 0);
                        if (resized)
                            is_native ? void(Native::Field<Native::ScriptArray>(m_machine, *o, u"SpaceBases").count = 0) : Write32(at + 604, 0);
                        if (way >= 3)
                            set(u"bNeedsUpdateTransform", 80, 0x10000000, way == 4 || choice > 1, is_native), set(u"bNeedsReattach", 80, 0x20000000, way == 3 && choice % 2, is_native);
                    };
                    // How far an animation says that the root bone goes
                    const uint32_t root_there = Allocate(32), moves_there = Allocate(4);
                    Native::BoneAtom root{ { 0, 0, 0, 1 }, { real(30), real(30), Pick(2) ? 0.0f : real(30) }, 1 };
                    if (Pick(3))
                        root.turn = Native::ToQuaternion(Native::Matrix::FromRotationAndOrigin({ Pick(3) ? 0 : int32_t(Pick(65536)), int32_t(Pick(65536)), Pick(3) ? 0 : int32_t(Pick(65536)) }, {}));
                    if (Pick(6) == 0)
                        root.place = {};
                    const bool goes = Pick(8) != 0;
                    const auto native = [&] {
                        m_engine.search = int32_t(Read32(0x837A99EC));
                        prepare(true);
                        if (way == 5)
                        {
                            Native::BoneAtom way_there = root;
                            bool moves = goes;
                            return Native::MoveByRoot(m_machine, m_engine, *o, way_there, moves, seconds);
                        }
                        ScriptObject* const actor = Native::Field<ScriptObject*>(m_machine, *o, u"Owner");
                        if (way == 6)
                            return Native::PlaceMeshOfPerson(m_machine, m_engine, *o, seconds);
                        if (way < 2)
                            Native::DetachComponent(m_machine, m_engine, *o, choice > 1);
                        if (way == 1)
                            Native::AttachComponent(m_machine, m_engine, *o, actor, parent);
                        if (way == 2)
                            Native::PoseMesh(m_machine, m_engine, *o, seconds);
                        if (way > 2)
                            Native::RenewComponent(m_machine, m_engine, *o, actor, parent);
                    };
                    const auto original = [&] {
                        const auto call = [&](uint32_t function, std::initializer_list<uint32_t> values) {
                            PPCContext& ctx = NewContext();
                            PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7 };
                            size_t n = 0;
                            for (const uint32_t value : values)
                                registers[n++]->u64 = value;
                            ctx.f1.f64 = seconds;
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        };
                        prepare(false);
                        if (way == 5)
                        {
                            for (uint32_t k = 0; k < 8; k++)
                                Write32(root_there + 4 * k, reinterpret_cast<const uint32_t*>(&root)[k]);
                            Write32(moves_there, goes);
                            return call(0x8270DD50, { at, 0, root_there, moves_there });
                        }
                        if (way == 6)
                            return call(0x82BAE1B8, { at });
                        uint32_t failed = way < 2 ? call(0x824ABCD0, { at, choice > 1 }) : 0;
                        if (way == 1 && !failed)
                            failed = call(0x824ABBD0, { at, scene, owner, matrix });
                        if (way == 2)
                            failed = call(0x8270EBF8, { at, 0, 1 });
                        if (way > 2)
                            failed = call(0x824AC0A8, { at, scene, owner, matrix, 0 });
                        return failed;
                    };
                    std::string why;
                    m_vectors = true;
                    m_unset = u"Engine.SkeletalMeshComponent.LocalAtoms"; // the original leaves those of bones that are not needed as they were in memory
                    m_unset_too = u"Engine.AnimNode.CachedBoneAtoms";
                    const int outcome = Both(names[way], "way " + std::to_string(i), *o, round, why, native, original, nullptr);
                    m_vectors = false;
                    m_unset = m_unset_too = nullptr;
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            }
            for (size_t i = 0; i < kWays; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // What a comparison changes on both sides before it begins
        struct Put
        {
            ScriptObject* object;
            const ObjectVariable* variable;
            std::unique_ptr<Block> value;
        };
        void PutNatively(const std::vector<Put>& puts)
        {
            for (const Put& p : puts)
            {
                m_machine.Use(p.object);
                for (uint32_t i = 0; i < p.variable->count; i++)
                    Native::CopyValue(*p.variable, p.object->data + p.variable->offset + size_t(i) * p.variable->element_size, p.value->data + size_t(i) * p.variable->element_size);
            }
        }
        void PutInOriginal(const std::vector<Put>& puts)
        {
            for (const Put& p : puts)
            {
                const auto& guest = Guest(*p.variable);
                for (uint32_t i = 0; i < p.variable->count; i++)
                {
                    const uint32_t to = m_to_guest.at(p.object) + guest.offset + i * guest.element_size;
                    if (p.variable->type != VariableType::Bool)
                        std::memset(GuestMemory::Base() + to, 0, guest.element_size);
                    Export(*p.variable, p.value->data + size_t(i) * p.variable->element_size, to);
                    // The original goes on writing to an entry of this list after its animation has ended and perhaps started another. Its own lists have
                    // room for that one; without room the list would be elsewhere by then.
                    if (m_program.Path(p.variable->id) == u"OurGameAnim.AnimNodeCustomSequence.CustomSequenceQueue")
                        if (const uint32_t count = Read32(to + 4), size = Guest(*p.variable->element).element_size; count)
                        {
                            const uint32_t room = uint32_t(Native::ArrayCapacityFor(int32_t(count), 0, int32_t(size))), data = Allocate(room * size);
                            std::memcpy(GuestMemory::Base() + data, GuestMemory::Base() + Read32(to), size_t(count) * size);
                            Write32(to, data), Write32(to + 8, room);
                        }
                }
            }
        }
        // A door in any state, what may be done with it, and now and then the player near it
        void VaryDoor(ScriptObject& door, std::vector<Put>& puts)
        {
            const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(name), 0 });
                puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                return puts.back().value->data;
            };
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const auto live = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(cls)];
                ScriptObject* o = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            for (const char16_t* flag : { u"AllowCheck", u"AllowPeek", u"AllowOpen", u"AllowClose", u"AllowLock", u"AllowUnlock", u"WasChecked", u"PlayerInteracted", u"OpenToMin", u"UsedByPlayer", u"PeekingForward", u"IsPeeking", u"Autoclose" })
                As<bool>(put(door, flag)) = Pick(2) != 0;
            As<uint8_t>(put(door, u"WingState")) = uint8_t(Pick(3) ? 2 : Pick(4)), As<uint8_t>(put(door, u"LockState")) = uint8_t(Pick(2));
            As<float>(put(door, u"AnimationProgress")) = part(), As<float>(put(door, u"AutocloseTimeout")) = part();
            As<float>(put(door, u"TimeNotifyPlayDoorLatch")) = part(), As<float>(put(door, u"TimeNotifyPlayDoorClose")) = part(), As<float>(put(door, u"LastAnimTime")) = 2.0f * part();
            As<ScriptObject*>(put(door, u"m_CurrInteraction")) = Pick(4) ? nullptr : live(u"SHGame.SHInteraction");
            for (const char16_t* sound : { u"SoundLatch", u"SoundClose", u"SoundLock", u"SoundUnlock" })
                if (Pick(2))
                    As<ScriptObject*>(put(door, sound)) = Pick(4) ? live(u"Engine.SoundCue") : nullptr;
            if (Pick(4) == 0) // one sound for two occasions
            {
                ScriptObject* const cue = live(u"Engine.SoundCue");
                As<ScriptObject*>(put(door, u"SoundRelease")) = As<ScriptObject*>(put(door, Pick(2) ? u"SoundLock" : u"SoundUnlock")) = cue;
            }
            if (ScriptObject* mesh = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(&door), u"SkeletalMeshComponent"); mesh && m_to_guest.contains(mesh) && Pick(3) == 0) // one that leans
            {
                Native::Matrix& place = As<Native::Matrix>(put(*mesh, u"LocalToWorld"));
                place = Native::Field<Native::Matrix>(m_machine, *m_machine.Use(mesh), u"LocalToWorld");
                place.m[2][0] = part() * 0.3f, place.m[2][1] = part() * 0.3f;
            }
            for (const char16_t* sound : { u"AudioComponent", u"AudioComponentLatch", u"AudioComponentClose", u"AudioComponentRelease" }) // not made yet
                if (Pick(6) == 0)
                    As<ScriptObject*>(put(door, sound)) = nullptr;
            if (ScriptObject* squeak = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(&door), u"SoundEffectDoorPeek"); squeak && m_to_guest.contains(squeak))
                As<uint8_t>(put(*squeak, u"CurrentState")) = uint8_t(Pick(4)), As<float>(put(*squeak, u"StopTimeInterval")) = Pick(2) ? part() : 0.0f;
            if (Pick(3))
                for (ScriptObject* person : m_live[m_program.Find(u"SHGame.SHPlayerPawn")])
                    if (m_to_guest.contains(person) && !m_world.IsClassDefault(*person))
                    {
                        const Native::Vector& at = Native::Field<Native::Vector>(m_machine, door, u"Location");
                        const auto away = [&](float most) { return (2.0f * part() - 1.0f) * most; };
                        As<Native::Vector>(put(*person, u"Location")) = { at.x + away(250.0f), at.y + away(250.0f), at.z + away(130.0f) };
                    }
        }

        // What the forces of a frame do to the original's bodies.
        uint32_t GiveForces(float seconds)
        {
            for (const auto& [body, force] : g_forces)
            {
                const uint32_t speed = Allocate(16), functions = Read32(body);
                const auto ask = [&](uint32_t function, uint32_t to, uint32_t from) -> std::pair<uint32_t, float> {
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = to, ctx.r4.u64 = from;
                    const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(functions + function)));
                    return { failed, float(ctx.f1.f64) };
                };
                const auto [failed, mass] = ask(184, body, 0);
                if (failed)
                    return failed;
                if (const uint32_t wrong = ask(232, speed, body).first)
                    return wrong;
                for (uint32_t i = 0; i < 3; i++)
                    Write32(speed + 4 * i, std::bit_cast<uint32_t>(std::bit_cast<float>(Read32(speed + 4 * i)) + force[i] * seconds / mass));
                if (const uint32_t wrong = ask(224, body, speed).first)
                    return wrong;
            }
            return 0;
        }
        // A volume that slows down what falls in it, and bodies with a gravity of their own.
        void FillPull(std::vector<Put>& puts, ScriptObject& actor, ScriptObject& component, std::string& told)
        {
            const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                return puts.back().value->data;
            };
            ScriptObject* const volume = Native::Field<ScriptObject*>(m_machine, actor, u"PhysicsVolume");
            if (volume && m_to_guest.contains(volume) && Pick(4))
            {
                As<float>(put(*volume, u"RigidBodyDamping")) = std::array{ 0.0f, 0.5f, 3.0f, -1.0f }[Pick(4)];
                As<float>(put(*volume, u"MaxDampingForce")) = std::array{ 1000000.0f, 5.0f, 0.5f }[Pick(3)];
                As<Native::Vector>(put(*volume, u"ZoneVelocity")) = { float(Pick(200)), Pick(2) ? 0.0f : -90.0f, float(Pick(60)) };
                told += std::format(", slowed by {}", Plain(volume->type ? m_program.Path(volume->type->id) : u"?"));
            }
            const auto own = [&](ScriptObject* instance) {
                if (instance && m_to_guest.contains(instance) && Pick(3) == 0)
                    As<float>(put(*instance, u"CustomGravityFactor")) = std::array{ 0.0f, 0.5f, 2.0f }[Pick(3)], told += ", a gravity of its own";
            };
            own(Native::Field<ScriptObject*>(m_machine, component, u"BodyInstance"));
            if (m_program.IsA(component.type->id, m_program.Find(u"Engine.SkeletalMeshComponent")))
                if (ScriptObject* const all = Native::Field<ScriptObject*>(m_machine, component, u"PhysicsAssetInstance"))
                {
                    const ScriptArray& bodies = Native::Field<ScriptArray>(m_machine, *all, u"Bodies");
                    for (int32_t i = 0; i < bodies.count; i++)
                        own(reinterpret_cast<ScriptObject**>(bodies.data)[i]);
                }
        }

        // An actor that is not where its solid body is.
        void FillFollowed(std::vector<Put>& puts, ScriptObject& actor, ScriptObject& component, std::string& told)
        {
            const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                return puts.back().value->data;
            };
            const auto part = [&] { return 0.001f * float(int32_t(Pick(2001)) - 1000); };
            const auto off = [&](float most) { return Native::Vector{ most * part(), most * part(), most * part() }; };
            As<uint8_t>(put(actor, u"Physics")) = Pick(10) ? 10 : uint8_t(Pick(11));
            As<bool>(put(actor, u"bIsMoving")) = Pick(2), As<bool>(put(actor, u"bAlwaysEncroachCheck")) = Pick(4) == 0, As<bool>(put(actor, u"bPhysRigidBodyOutOfWorldCheck")) = Pick(2);
            As<Native::Vector>(put(actor, u"Velocity")) = off(300), As<Native::Vector>(put(actor, u"AngularVelocity")) = off(5);
            if (Pick(6) == 0)
                As<bool>(put(actor, u"bDeleteMe")) = true;
            if (Pick(6) == 0)
                As<ScriptObject*>(put(actor, u"CollisionComponent")) = nullptr;
            if (ScriptObject* const body = Native::Field<ScriptObject*>(m_machine, component, u"BodyInstance"); body && m_to_guest.contains(body))
                As<Native::Vector>(put(*body, u"Velocity")) = off(300);
            if (m_program.IsA(component.type->id, m_program.Find(u"Engine.SkeletalMeshComponent")))
                As<bool>(put(component, u"bSyncActorLocationToRootRigidBody")) = Pick(4) != 0;
            const uint32_t how = Pick(6);
            const float most = std::array{ 0.0f, 0.004f, 0.02f, 30.0f, 400.0f, 30.0f }[how];
            Native::Vector& at = As<Native::Vector>(put(actor, u"Location"));
            const Native::Vector by = off(most);
            at = at + by;
            if (how != 5) // else the component is not where it belongs in relation to its actor
            {
                Native::Matrix& there = As<Native::Matrix>(put(component, u"LocalToWorld"));
                there.m[3][0] += by.x, there.m[3][1] += by.y, there.m[3][2] += by.z;
            }
            if (Pick(3) == 0)
                As<Native::Rotator>(put(actor, u"Rotation")).yaw += int32_t(Pick(65536));
            if (ScriptObject* const info = Native::Steps::WorldInfo(m_engine); Pick(12) == 0 && m_to_guest.contains(info))
                As<float>(put(*info, u"KillZ")) = 100000.0f;
            told = std::format(", {} away {} {} {}", how, by.x, by.y, by.z);
        }

        // What actors with solid bodies do by themselves every frame (function 456).
        void RunSpecialTicks(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const std::string title = "special ticks of actors with bodies";
            if (!m_only.empty() && ("solid:" + title).find(m_only) == std::string::npos)
                return;
            uint32_t round = 0, good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            std::map<uint32_t, ScriptObject*> actors;
            for (const auto& [at, o] : m_by_address)
                if (const auto here = m_to_guest.find(o); here != m_to_guest.end() && here->second == at)
                {
                    const bool simple = m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHSimplePhysObject"));
                    const ScriptObject* const body = m_program.IsA(o->type->id, m_program.Find(u"Engine.Actor")) ? Native::Field<ScriptObject*>(m_machine, *o, u"CollisionComponent") : nullptr;
                    if (simple || (body && (m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHPickup")) || m_program.IsA(o->type->id, m_program.Find(u"Engine.InterpActor")) || m_program.IsA(o->type->id, m_program.Find(u"SHGame.SmashableActor")))))
                        actors.emplace(at, o);
                }
            for (const auto& [at, o] : actors)
                for (uint32_t i = 0; i < m_rounds; i++, round++)
                {
                    m_shown = bad ? m_show : 0;
                    g_arena = kArena;
                    g_runs++;
                    g_running = title + " " + Plain(o->path);
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round + g_from);
                    std::vector<Put> puts;
                    const auto put = [&](const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *o->type->by_name.at({ m_world.Names().Index(name), 0 });
                        puts.push_back({ o, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, o->data + v.offset);
                        return puts.back().value->data;
                    };
                    const float seconds = 0.01f * float(1 + Pick(5));
                    const bool real = o->path.find(u"Default__") == std::u16string::npos;
                    if (m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHSimplePhysObject")))
                        As<float>(put(u"m_LifeTime")) = real || Pick(2) ? 0.02f * float(Pick(4)) + (real ? 0.0f : 1.0f) : 0.0f, As<float>(put(u"m_PhysTime")) = 0.02f * float(Pick(4));
                    if (m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHPickup")))
                        As<bool>(put(u"m_LevelRemoved")) = Pick(4) == 0;
                    As<bool>(put(u"bCallRigidBodyWakeEvents")) = Pick(3) != 0, As<bool>(put(u"bRigidBodyWasAwake")) = Pick(2);
                    if (Pick(4) == 0)
                        As<bool>(put(u"bPendingDelete")) = true;
                    std::string why;
                    const int outcome = Both(title, Plain(o->path), *o, round, why, [&] { PutNatively(puts), Native::TickSpecial(m_machine, m_engine, *o, seconds); }, [&]() -> uint32_t {
                        PutInOriginal(puts);
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = at, ctx.f1.f64 = seconds;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(at) + 456)));
                    }, nullptr);
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
            Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Every solid body of the memory file: what happens to it when its component or actor makes, removes, holds, moves or changes it.
        void RunSolids(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kMade, kRemoved, kHeld, kBlocked, kKind, kLed, kBones, kRenewed, kPushes, kFollowed, kWays };
            static constexpr const char* kNames[] = { "solid bodies that are made", "solid bodies that are removed", "solid bodies that are held or free", "solid bodies that block or not", "solid bodies of another kind", "solid bodies that follow",
                "solid bodies that follow bones", "solid bodies of a whole actor", "solid bodies that push others", "solid bodies that their actors follow" };
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            const auto place = [&](ScriptObject& o, const char16_t* name) { // of a variable, in the original
                const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(name), 0 });
                return m_to_guest.at(&o) + Guest(v).offset;
            };
            std::set<std::pair<uint32_t, ScriptObject*>> components; // in the order of their places
            for (const auto& [instance, facts] : m_bodies)
                if (ScriptObject* of = ObjectFrom(m_to_guest.at(instance) + 60))
                    components.insert({ m_to_guest.at(of), of });
            const std::array<float, 3> none{};
            for (const auto& [at, component] : components)
                for (uint32_t i = 0; i < kWays * std::max(1u, m_rounds / 10); i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    const uint32_t way = i % kWays;
                    if (m_only.size() > 6 && std::string(kNames[way]).find(m_only.substr(6)) == std::string::npos)
                        continue;
                    ScriptObject& c = *m_machine.Use(component);
                    ScriptObject* const owner = Native::Field<ScriptObject*>(m_machine, c, u"Owner");
                    const bool bones = m_program.IsA(c.type->id, m_program.Find(u"Engine.SkeletalMeshComponent"));
                    if (!owner || (way == kBones && !bones) || (way == kPushes && !m_program.IsA(owner->type->id, m_program.Find(u"Engine.Pawn"))))
                        continue;
                    if (way == kFollowed && Native::Field<ScriptObject*>(m_machine, *owner, u"CollisionComponent") != component)
                        continue;
                    m_shown = bad[way] ? m_show : 0;
                    g_running = kNames[way] + std::string(" ") + Plain(c.path);
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round + g_from);
                    g_runs++;
                    const bool yes = Pick(2), also = Pick(2);
                    std::array<float, 3> by = none;
                    if ((way == kLed || way == kBones) && Pick(4))
                        for (float& x : by)
                            x = float(int32_t(Pick(2001)) - 1000) / 16.0f;
                    std::vector<Put> puts;
                    std::string told;
                    if (way == kFollowed)
                        FillFollowed(puts, *m_machine.Use(owner), c, told);
                    const bool falls = way == kFollowed && Pick(2);
                    const auto speed = [&](float most) { return Native::Vector{ most * 0.01f * float(int32_t(Pick(201)) - 100), most * 0.01f * float(int32_t(Pick(201)) - 100), most * 0.01f * float(int32_t(Pick(201)) - 100) }; };
                    const Native::Vector flies = speed(400), spins = speed(6);
                    const bool pulled = way == kFollowed && Pick(2);
                    const float seconds = 0.004f * float(1 + Pick(10));
                    m_from_bodies = way == kFollowed;
                    if (pulled)
                        FillPull(puts, *m_machine.Use(owner), c, told);
                    if (falls)
                        told += std::format(", flies {} {} {}, spins {} {} {}", flies.x, flies.y, flies.z, spins.x, spins.y, spins.z);
                    const uint8_t channel = uint8_t(Pick(20));
                    const uint32_t channels = uint32_t(m_random()) & 0xFFFFF000;
                    const auto native = [&] {
                        PutNatively(puts);
                        switch (way)
                        {
                        case kFollowed:
                            if (falls)
                                Native::HoldBody(m_machine, m_engine, c, false), m_machine.Tell(c, u"SetRBAngularVelocity", spins, false), m_machine.Tell(c, u"SetRBLinearVelocity", flies, false);
                            if (pulled)
                                Native::MoveWithBody(m_machine, m_engine, *owner, seconds);
                            else
                                Native::FollowBody(m_machine, m_engine, *owner);
                            break;
                        case kMade: Native::EndBody(m_machine, m_engine, c), Native::MakeBody(m_machine, m_engine, c, i < kWays || yes); break;
                        case kRemoved: Native::EndBody(m_machine, m_engine, c); break;
                        case kHeld: Native::HoldBody(m_machine, m_engine, c, i < kWays ? false : yes); break;
                        case kBlocked: Native::SetBlockBodies(m_machine, m_engine, c, yes); break;
                        case kKind:
                        {
                            Native::Field<uint8_t>(m_machine, c, u"RBChannel") = channel;
                            const Native::Members all = Native::Inside(m_machine, c, u"RBCollideWithChannels");
                            for (size_t k = 0; k < all.Type().variables.size() && k < 32; k++)
                                *reinterpret_cast<bool*>(all.Data() + all.Type().variables[k].offset) = channels >> (31 - k) & 1;
                            Native::RenewBodyKind(m_machine, m_engine, c);
                            break;
                        }
                        case kLed:
                        case kBones:
                        {
                            Native::Matrix& there = Native::Field<Native::Matrix>(m_machine, c, u"LocalToWorld");
                            for (size_t k = 0; k < 3; k++)
                                there.m[3][k] += by[k];
                            way == kLed ? Native::LeadBody(m_machine, m_engine, c) : Native::LeadBones(m_machine, m_engine, c, yes, also);
                            break;
                        }
                        case kRenewed: Native::EndBodies(m_machine, m_engine, *owner), Native::MakeBodies(m_machine, m_engine, *owner); break;
                        case kPushes: Native::MakePushBody(m_machine, m_engine, *owner, yes); break;
                        }
                    };
                    const auto call = [&](uint32_t of, uint32_t function, uint32_t argument) {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = of, ctx.r4.u64 = argument;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(of) + function)));
                    };
                    const uint32_t guest = at;
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        switch (way)
                        {
                        case kFollowed:
                            if (falls)
                            {
                                if (const uint32_t failed = call(guest, 328, 0))
                                    return failed;
                                const uint32_t vector = Allocate(16);
                                for (const auto& [function, v] : { std::pair(432u, spins), std::pair(428u, flies) })
                                {
                                    Write32(vector, std::bit_cast<uint32_t>(v.x)), Write32(vector + 4, std::bit_cast<uint32_t>(v.y)), Write32(vector + 8, std::bit_cast<uint32_t>(v.z));
                                    PPCContext& ctx = NewContext();
                                    ctx.r3.u64 = guest, ctx.r4.u64 = vector, ctx.r5.u64 = 0;
                                    if (const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(guest) + function))))
                                        return failed;
                                }
                            }
                            if (pulled)
                            {
                                PPCContext& ctx = NewContext();
                                ctx.r3.u64 = m_to_guest.at(owner), ctx.f1.f64 = seconds;
                                g_forces.clear(), g_keep_forces = true;
                                const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(m_to_guest.at(owner)) + 584)));
                                g_keep_forces = false;
                                return failed ? failed : GiveForces(seconds);
                            }
                            return call(m_to_guest.at(owner), 628, 0);
                        case kMade:
                            if (const uint32_t failed = call(guest, 332, 0))
                                return failed;
                            return call(guest, 324, i < kWays || yes);
                        case kRemoved: return call(guest, 332, 0);
                        case kHeld: return call(guest, 328, i < kWays ? false : yes);
                        case kBlocked: return call(guest, 460, yes);
                        case kKind:
                        {
                            GuestMemory::Base()[place(c, u"RBChannel")] = channel;
                            const uint32_t all = place(c, u"RBCollideWithChannels");
                            const Native::Members known = Native::Inside(m_machine, c, u"RBCollideWithChannels");
                            const uint32_t used = ~uint32_t((uint64_t(1) << (32 - known.Type().variables.size())) - 1);
                            Write32(all, channels & used);
                            return call(guest, 552, 0);
                        }
                        case kLed:
                        case kBones:
                        {
                            const uint32_t there = place(c, u"LocalToWorld");
                            for (uint32_t k = 0; k < 3; k++)
                                Write32(there + 48 + 4 * k, std::bit_cast<uint32_t>(std::bit_cast<float>(Read32(there + 48 + 4 * k)) + by[k]));
                            if (way == kLed)
                                return call(guest, 480, 0);
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = guest, ctx.r4.u64 = there, ctx.r5.u64 = yes, ctx.r6.u64 = also;
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82777F98));
                        }
                        case kRenewed:
                            if (const uint32_t failed = call(m_to_guest.at(owner), 600, 0))
                                return failed;
                            return call(m_to_guest.at(owner), 592, 0);
                        default: return call(m_to_guest.at(owner), 968, yes);
                        }
                    };
                    std::string why;
                    const int outcome = Both(kNames[way], std::format("{} {} of {}{}", yes, also, Plain(m_program.Path(owner->type->id)), told), c, round, why, native, original, nullptr);
                    m_from_bodies = false;
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            for (size_t i = 0; i < kWays; i++)
                Report(kNames[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
            RunSpecialTicks(functions, compared, untested, wrong, runs, abandoned, missing);
        }

#include "particles_parity.inl"
#include "saves_parity.inl"

        // Light environments worked out anew, as time passes, and out of the world and in again, with what they are told made up; and lights that leave and enter.
        void RunLights(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kRenewed, kTick, kLeft, kEntered, kLight, kWays };
            static constexpr const char* kNames[] = { "light environments worked out anew", "light environments as time passes", "light environments that leave", "light environments that enter", "lights that leave and enter" };
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            m_vectors = true;
            for (const auto& [address, object] : m_by_address)
            {
                const uint32_t at = address;
                if (!object->type || m_world.IsClassDefault(*object) || !m_to_guest.contains(object) || at != m_to_guest.at(object) || !Read32(at + 76))
                    continue;
                const bool environment = is(*object, u"Engine.DynamicLightEnvironmentComponent");
                if (!environment && !is(*object, u"Engine.LightComponent"))
                    continue;
                for (uint32_t i = 0; i < (environment ? 4 * m_rounds : std::max(1u, m_rounds / 5)); i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    const uint32_t way = environment ? i % 4 : kLight;
                    if (m_only.size() > 7 && std::string(kNames[way]).find(m_only.substr(7)) == std::string::npos)
                        continue;
                    if ((way == kRenewed || way == kTick) && !Read32(at + 112))
                        continue;
                    m_shown = bad[way] ? m_show : 0;
                    g_running = kNames[way] + std::string(" ") + Plain(object->path);
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    g_runs++;
                    ScriptObject& o = *m_machine.Use(object);
                    ScriptObject* const owner = Native::Field<ScriptObject*>(m_machine, o, u"Owner");
                    const uint32_t spare = Allocate(64), matrix = Allocate(64), scene = Read32(at + 72), guest_owner = Read32(at + 76), state = environment ? Read32(at + 112) : 0;
                    Native::Matrix parent;
                    for (size_t k = 0; k < 4; k++)
                        parent.m[k][k] = 1.0f;
                    if (way == kLight || way == kEntered)
                        parent = Native::ActorToWorld(m_machine, *owner);
                    const auto part = [&] { return float(Pick(1001)) * 0.001f; };
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                        puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                        return puts.back().value->data;
                    };
                    float seconds = 1.0f / 30.0f;
                    std::map<uint32_t, float> in_state; // of the original, at an offset
                    if (environment && i >= 4)
                    {
                        for (const char16_t* flag : { u"bCastShadows", u"bCompositeShadowsFromDynamicLights", u"bForceCompositeAllLights", u"bUseBooleanEnvironmentShadowing", u"bIsCharacterLightEnvironment", u"bSynthesizeDirectionalLight",
                                                      u"bSynthesizeSHLight", u"bForceAllowLightEnvSphericalHarmonicLights", u"bDynamic", u"bTraceFromClosestBoundsPoint", u"bForceNonCompositeDynamicLights", u"bAllowPreShadow", u"bTranslucencyShadowed",
                                                      u"bAllowDynamicShadowsOnTranslucency", u"bOverrideOwnerLightingChannels" })
                            if (Pick(3) == 0)
                                As<bool>(put(o, flag)) = Pick(2);
                        if (Pick(3) == 0)
                            As<uint8_t>(put(o, u"BoundsMethod")) = uint8_t(Pick(3));
                        for (const char16_t* one : { u"LightDesaturation", u"BouncedLightingFactor", u"DominantShadowFactor" })
                            if (Pick(3) == 0)
                                As<float>(put(o, one)) = part();
                        for (const auto& [one, most] : { std::pair(u"MinShadowAngle", 90.0f), std::pair(u"LightDistance", 4.0f), std::pair(u"ShadowDistance", 4.0f), std::pair(u"ShadowInterpolationSpeed", 0.1f) })
                            if (Pick(3) == 0)
                                As<float>(put(o, one)) = part() * most;
                        for (const char16_t* one : { u"AmbientGlow", u"AmbientShadowColor", u"MaxModulatedShadowColor" })
                            if (Pick(4) == 0)
                                As<Native::Colour>(put(o, one)) = { part(), part(), part(), part() };
                        if (Pick(3) == 0) // elsewhere
                        {
                            const auto& all = m_live[m_program.Find(u"Engine.PointLight")];
                            const uint32_t own = Pick(3);
                            Native::Vector place = own || all.empty() ? Native::Inside(m_machine, o, u"OverriddenBounds").Get<Native::Vector>(u"Origin") : Native::Field<Native::Vector>(m_machine, *m_machine.Use(all[Pick(uint32_t(all.size()))]), u"Location");
                            for (float* x : { &place.x, &place.y, &place.z })
                                *x += (part() - 0.5f) * 200.0f;
                            As<uint8_t>(put(o, u"BoundsMethod")) = 1;
                            std::byte* bounds = put(o, u"OverriddenBounds");
                            As<Native::Vector>(bounds) = place, As<Native::Vector>(bounds + 12) = { 20.0f + 60.0f * part(), 20.0f + 60.0f * part(), 20.0f + 60.0f * part() }, As<float>(bounds + 24) = 30.0f + 60.0f * part();
                        }
                        if (way == kTick && state)
                        {
                            seconds = part() * 0.1f;
                            const float now = Native::Field<float>(m_machine, *Native::Steps::WorldInfo(m_engine), u"TimeSeconds");
                            if (Pick(2))
                                in_state[52] = now - part() * 6.0f;
                            if (Pick(3) == 0)
                                in_state[32] = Real(state + 32) + 10.0f * part(); // it was elsewhere
                            if (Pick(3) == 0)
                                in_state[76] = part() * 1000.0f;
                            const ScriptArray& lit = Native::Field<ScriptArray>(m_machine, o, u"AffectedComponents");
                            for (int32_t k = 0; k < lit.count; k++)
                                if (ScriptObject* c = reinterpret_cast<ScriptObject**>(lit.data)[k]; c && m_to_guest.contains(c) && Pick(2))
                                    As<float>(put(*m_machine.Use(c), u"LastRenderTime")) = now - 2.0f * part();
                        }
                    }
                    if (way == kLight && i)
                    {
                        if (Pick(4) == 0)
                            As<bool>(put(o, u"bEnabled")) = Pick(2);
                        parent = Native::Matrix::FromRotationAndOrigin({ int32_t(Pick(65536)), int32_t(Pick(65536)), int32_t(Pick(65536)) }, { part() * 1000.0f, part() * 1000.0f, part() * 1000.0f });
                        for (size_t k = 0; k < 3; k++)
                            for (size_t n = 0; n < 3; n++)
                                parent.m[k][n] *= 1.0f + float(k) * 0.5f;
                    }
                    for (uint32_t k = 0; k < 16; k++)
                        Write32(matrix + 4 * k, std::bit_cast<uint32_t>(parent.m[k / 4][k % 4]));
                    const auto native = [&] {
                        PutNatively(puts);
                        if (way == kRenewed || way == kTick)
                        {
                            Native::Surroundings& s = m_engine.surroundings.at(&o);
                            for (const auto& [offset, value] : in_state)
                                (offset == 52 ? s.looked : offset == 32 ? s.place.x : s.factor) = value;
                            way == kRenewed ? Native::RenewSurroundings(m_machine, m_engine, o, s) : Native::TickSurroundings(m_machine, m_engine, o, seconds);
                            return;
                        }
                        Native::DetachComponent(m_machine, m_engine, o);
                        if (way != kLeft)
                            Native::AttachComponent(m_machine, m_engine, o, owner, parent);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        for (const auto& [offset, value] : in_state)
                            Write32(state + offset, std::bit_cast<uint32_t>(value));
                        PPCContext& ctx = NewContext();
                        if (way == kRenewed || way == kTick)
                        {
                            ctx.r3.u64 = way == kRenewed ? state : at, ctx.f1.f64 = double(seconds);
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), way == kRenewed ? 0x823DEB58 : 0x823E2768));
                        }
                        ctx.r3.u64 = at, ctx.r4.u64 = 0;
                        const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x824ABCD0));
                        if (failed || way == kLeft)
                            return failed;
                        PPCContext& next = NewContext();
                        next.r3.u64 = at, next.r4.u64 = scene, next.r5.u64 = guest_owner, next.r6.u64 = matrix;
                        return RunOriginal(next, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x824ABBD0));
                    };
                    std::string why;
                    const int outcome = Both(kNames[way], "way " + std::to_string(i), o, round, why, native, original, nullptr);
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            }
            m_vectors = false;
            for (size_t i = 0; i < kWays; i++)
                Report(kNames[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Whether the original finds a place in an area. What it writes stays until PutBack.
        bool OriginalIsInside(uint32_t area, const Native::Vector& at)
        {
            const uint32_t place = Allocate(16);
            g_watching = true;
            Write32(place, std::bit_cast<uint32_t>(at.x)), Write32(place + 4, std::bit_cast<uint32_t>(at.y)), Write32(place + 8, std::bit_cast<uint32_t>(at.z));
            PPCContext& ctx = NewContext();
            ctx.r3.u64 = area, ctx.r4.u64 = place;
            const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82ACE4E0));
            g_watching = false;
            if (failed)
                throw std::runtime_error("the original's check of an area failed");
            return ctx.r3.u32 != 0;
        }

        // Which places are in an area of the map. The original gives up on a few that are inside, mostly where two of their distances from the middle
        // are the same part of the box: its steps towards the place (82788EF8) go round in circles there. 23 of 445,503 in two levels.
        void RunMapAreas(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            uint32_t good = 0, bad = 0, inside = 0, missed = 0;
            for (const auto& [address, object] : m_by_address)
            {
                if (!object->type || m_world.IsClassDefault(*object) || !m_to_guest.contains(object) || m_to_guest.at(object) != address || !m_program.IsA(object->type->id, m_program.Find(u"SHGame.SHMapVolume")))
                    continue;
                ScriptObject& area = *m_machine.Use(object);
                const Native::Members bounds = Native::Inside(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, area, u"BrushComponent")), u"Bounds");
                const Native::Vector middle = bounds.Get<Native::Vector>(u"Origin"), extent = bounds.Get<Native::Vector>(u"BoxExtent");
                m_random.seed(address);
                for (uint32_t i = 0; i < 1000 * m_rounds; i++)
                {
                    const auto part = [&] { return 1.1f * (float(Pick(2000001)) * 0.000001f - 1.0f); };
                    const Native::Vector at{ middle.x + extent.x * part(), middle.y + extent.y * part(), middle.z + extent.z * part() };
                    g_arena = kArena;
                    const bool mine = Native::IsInside(m_machine, area, at), expected = OriginalIsInside(address, at);
                    PutBack();
                    inside += expected;
                    good += mine == expected, bad += expected && !mine, missed += mine && !expected;
                    if (mine != expected && bad + missed <= m_show)
                        std::printf("  %s: original %d, native %d at %.3f %.3f %.3f of %.1f %.1f %.1f\n", Plain(object->path).c_str(), expected, mine, (at.x - middle.x) / extent.x, (at.y - middle.y) / extent.y, (at.z - middle.z) / extent.z, extent.x, extent.y, extent.z);
                }
            }
            std::printf("places in areas of the map: %u the same (%u inside), %u different, and %u inside that the original misses\n", good, inside, bad, missed);
            if (missed > 1 + inside / 5000) // more than that is a mistake here
                bad += missed;
            Report("the areas of the map", good, bad, 0, {}, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Classes with work of their own in each frame, a few frames in a row, in states that the saved moments don't have.
        // Requests, agents and behaviours for the manager of the artificial intelligence, which has none of its own in the snapshots
        void MixThoughts(ScriptObject& manager, const std::function<std::byte*(ScriptObject&, const char16_t*)>& put)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const float now = Native::Field<float>(m_machine, *Native::Steps::WorldInfo(m_engine), u"TimeSeconds");
            const auto of = [&](const char16_t* cls) -> const std::vector<ScriptObject*>& { // those that only show what a class is like too
                auto& all = m_examples[cls];
                if (all.empty())
                    for (const auto& [address, object] : m_by_address)
                        if (object->type && m_program.IsA(object->type->id, m_program.Find(cls)) && m_to_guest.contains(object) && m_to_guest.at(object) == address)
                            all.push_back(object);
                return all;
            };
            const auto any = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = of(cls);
                return all.empty() ? nullptr : m_machine.Use(all[Pick(uint32_t(all.size()))]);
            };
            const auto there = [&](const char16_t* cls) -> ScriptObject* { // one that the level has
                const auto& all = m_live[m_program.Find(cls)];
                return all.empty() ? nullptr : m_machine.Use(all[Pick(uint32_t(all.size()))]);
            };
            const auto fill = [&](const Native::ObjectVariable& element, ScriptArray& list, int32_t count, const auto& make) {
                const int32_t before = list.count;
                Native::ResizeArray(element, list, std::max(before, count));
                for (int32_t i = before; i < count; i++)
                    reinterpret_cast<ScriptObject**>(list.data)[i] = make();
            };
            const auto list = [&](ScriptObject& to, const char16_t* name, int32_t count, const auto& make) {
                ScriptArray& all = As<ScriptArray>(put(to, name));
                fill(Native::ElementOf(m_machine, to, name), all, count, make);
            };
            const auto draw = [&](ScriptObject& to, const char16_t* name) {
                const Native::ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                const Native::Members chance(m_machine, *v.structure, put(to, name));
                chance.Get<float>(u"m_Value") = 2.0f * part(), chance.Get<float>(u"m_PM") = part(), chance.Get<bool>(u"m_TossOnce") = Pick(2), chance.Get<bool>(u"m_Tossed") = Pick(2), chance.Get<float>(u"m_TossedValue") = part();
            };
            const auto services = [&](const char16_t* cls) -> ScriptObject& {
                const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *Native::Field<ScriptObject*>(m_machine, manager, u"m_Services"), u"m_ServiceBackup");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* one = Native::Steps::As(m_machine, reinterpret_cast<ScriptObject**>(all.data)[i], cls))
                        return *one;
                throw Native::ScriptError("a service that is not there");
            };
            static constexpr const char16_t* kAgents[] = { u"SHGameAI.AIAgentPawn", u"SHGameAI.AIAgentZone", u"SHGameAI.AIAgentPseudoActor", u"SHGameAI.AIAgentActor" };
            const auto agent = [&]() -> ScriptObject* { // the title has none of its own
                const char16_t* cls = kAgents[Pick(4)];
                ScriptObject* one = there(cls);
                return one && Pick(8) ? one : any(cls);
            };

            // The same for requests, of all kinds
            static constexpr const char16_t* kOthers[] = { u"SHGameAI.AIAgentDoor", u"SHGameAI.AIAgentInteract", u"SHGameAI.AIAgentInteractCustomAction", u"SHGameAI.AIAgentInterestingPoint", u"SHGameAI.AIAgentAttacker", u"SHGameAI.AIAgentSpawningZone" };
            const auto anybody = [&]() -> ScriptObject* { return Pick(3) ? agent() : any(kOthers[Pick(6)]); };
            for (const char16_t* cls : kOthers)
                for (ScriptObject* one : of(cls))
                {
                    const auto has = [&](const char16_t* name) { return m_machine.Use(one)->type->by_name.contains({ m_world.Names().Index(name), 0 }); };
                    As<ScriptObject*>(put(*one, u"m_WrappedObject")) = Pick(5) == 0 ? nullptr : there(has(u"m_ForLookAt") ? u"SHGame.InterestingPoint" : u"SHGame.SHPawn");
                    if (has(u"m_InteractionId"))
                        As<uint8_t>(put(*one, u"m_InteractionId")) = uint8_t(20 + Pick(2));
                    if (has(u"m_User"))
                        As<ScriptObject*>(put(*one, u"m_User")) = Pick(4) ? agent() : nullptr;
                    if (has(u"m_AttackAction"))
                        As<ScriptObject*>(put(*one, u"m_AttackAction")) = Pick(3) ? nullptr : any(u"OurGameAI.AIAction");
                }

            // Whom an agent stands for: the player, or the only other body there is
            for (ScriptObject* one : of(u"SHGameAI.AIAgentPawn"))
                if (m_machine.Use(one)->type->id == m_program.Find(u"SHGameAI.AIAgentPawn") && (m_world.IsClassDefault(*one) || Pick(3) == 0))
                {
                    As<ScriptObject*>(put(*one, u"m_WrappedObject")) = Pick(3) ? m_world.Find(u"SHGame.Default__SHPawn") : there(u"SHGame.SHPawn");
                    As<uint8_t>(put(*one, u"m_AgentPawnType")) = uint8_t(Pick(3));
                }

            // People, things and places
            list(manager, u"m_ObjectAgents", Native::Field<ScriptArray>(m_machine, manager, u"m_ObjectAgents").count + int32_t(Pick(4)), agent);
            for (const char16_t* cls : { u"SHGameAI.AIAgentPawn", u"SHGameAI.AIAgentZone", u"SHGameAI.AIAgentActor" })
                for (ScriptObject* one : m_live[m_program.Find(cls)])
                    if (ScriptObject* actor = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(one), u"m_WrappedObject"); actor && m_machine.Use(actor)->type)
                    {
                        if (Pick(5) == 0)
                            As<bool>(put(*actor, u"bPendingDelete")) = true;
                        if (Native::Steps::Is(m_machine, *one, u"SHGameAI.AIAgentPawn"))
                        {
                            As<uint8_t>(put(*one, u"m_AgentPawnType")) = uint8_t(Pick(3));
                            As<float>(put(*one, u"m_SphereOfInfluenceRecalculationTime")) = now + (Pick(3) ? -part() : part());
                            if (Pick(4) == 0)
                                As<int32_t>(put(*actor, u"Health")) = int32_t(Pick(3)) - 1;
                            if (ScriptObject* controller = Native::Field<ScriptObject*>(m_machine, *actor, u"Controller"); controller && Pick(4) == 0)
                                As<bool>(put(*controller, u"bIsPlayer")) = Pick(2);
                        }
                    }
            const ScriptObject* somebody = there(u"SHGame.SHPawn");
            for (ScriptObject* area : m_live[m_program.Find(u"SHGameAI.SHAISphereOfInfluence")])
            {
                m_machine.Use(area);
                As<bool>(put(*area, u"m_IsEnabled")) = Pick(5);
                const int32_t kinds = int32_t(Pick(3));
                ScriptArray& affected = As<ScriptArray>(put(*area, u"m_AffectedMonsters"));
                Native::ResizeArray(Native::ElementOf(m_machine, *area, u"m_AffectedMonsters"), affected, kinds);
                for (int32_t i = 0; i < kinds; i++)
                    reinterpret_cast<ScriptObject**>(affected.data)[i] = Pick(4) ? m_world.Find(Pick(2) ? u"SHGame.SHPawn" : u"SHGame.SHPickup") : nullptr;
                if (Pick(2))
                {
                    static constexpr const char16_t* kShapes[] = { u"SHGameAI.SHAIAreaCoveringSphere", u"SHGameAI.SHAIAreaCoveringCylinder" };
                    ScriptObject& shape = *any(kShapes[Pick(2)]);
                    As<ScriptObject*>(put(*area, u"m_AreaCovering")) = &shape;
                    As<float>(put(shape, u"m_Radius")) = 200.0f * part();
                    if (shape.type->by_name.contains({ m_world.Names().Index(u"m_Height"), 0 }))
                        As<float>(put(shape, u"m_Height")) = 200.0f * part();
                    if (somebody)
                    {
                        const Native::Vector& at = *reinterpret_cast<const Native::Vector*>(somebody->data + somebody->type->by_name.at({ m_world.Names().Index(u"Location"), 0 })->offset);
                        As<Native::Vector>(put(*area, u"Location")) = { at.x + 200.0f * (part() - 0.5f), at.y + 200.0f * (part() - 0.5f), at.z + 200.0f * (part() - 0.5f) };
                    }
                }
                else if (ScriptObject* shape = Native::Field<ScriptObject*>(m_machine, *area, u"m_AreaCovering"); shape && somebody && Pick(2))
                    if (ScriptObject* volume = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(shape), u"m_CoveringVolume"))
                        list(*m_machine.Use(volume), u"Touching", Native::Field<ScriptArray>(m_machine, *volume, u"Touching").count + 1, [&] { return const_cast<ScriptObject*>(somebody); });
            }

            // Requests. Some are answered already.
            const auto requests = [&](const char16_t* cls, uint32_t open) {
                for (ScriptObject* one : of(cls))
                    As<uint8_t>(put(*m_machine.Use(one), u"m_Status")) = uint8_t(Pick(open) ? 0 : 1 + Pick(2));
            };
            for (const char16_t* cls : { u"SHGameAI.SHAIServiceRequestGroupAttacker", u"SHGameAI.SHAIServiceRequestGroupPosition", u"SHGameAI.AIRequestPath", u"SHGameAI.SHAIServiceRequestReserve", u"SHGameAI.SHAIServiceRequestSynchronizedCommands", u"SHGameAI.SHAIServiceRequestInformation", u"SHGameAI.SHAIServiceRequestAllowedInteractions" })
                requests(cls, 4);
            for (ScriptObject* one : of(u"SHGameAI.SHAIServiceRequestGroupBase"))
                As<ScriptObject*>(put(*one, u"m_Me")) = anybody(), As<ScriptObject*>(put(*one, u"m_Enemy")) = Pick(3) ? nullptr : anybody();
            for (ScriptObject* one : of(u"SHGameAI.SHAIServiceRequestGroupAttacker"))
            {
                As<float>(put(*one, u"m_WeightBase")) = part() - 0.3f, As<float>(put(*one, u"m_WeightIncrementPerSecond")) = part() - 0.3f, As<float>(put(*one, u"m_WeightMax")) = 2.0f * part(), As<bool>(put(*one, u"m_ForcedChange")) = Pick(2);
                draw(*one, u"m_ExclusiveTimeWhenSelected"), draw(*one, u"m_TimeAfterExclusive");
            }
            const auto other = [&] { return any(Pick(2) ? u"SHGameAI.SHAIServiceRequestReserve" : u"SHGameAI.SHAIServiceRequestInformationEntities"); };
            const auto groups = [&](ScriptObject& service, const char16_t* name, const char16_t* inner, const char16_t* cls) {
                list(service, u"m_NewRequests", int32_t(Pick(3)), [&] { return Pick(5) ? any(cls) : other(); });
                ScriptArray& all = As<ScriptArray>(put(service, name));
                Native::ResizeArray(Native::ElementOf(m_machine, service, name), all, int32_t(Pick(4)));
                for (int32_t i = 0; i < all.count; i++)
                {
                    const Native::Members group = Native::InList(m_machine, service, name, all, i);
                    fill(group.ElementOf(inner), group.Get<ScriptArray>(inner), 1 + int32_t(Pick(3)), [&] { return any(cls); });
                    if (cls[std::char_traits<char16_t>::length(cls) - 1] == u'r')
                        group.Get<float>(u"m_LastTimeStamp") = now - 3.0f * part(), group.Get<float>(u"m_ExclusiveTime") = part() - 0.5f, group.Get<float>(u"m_NormalTime") = 2.0f * part(), group.Get<bool>(u"m_UpdateNeeded") = Pick(2), group.Get<bool>(u"m_Forced") = Pick(2);
                }
            };
            ScriptObject &attack = services(u"SHGameAI.SHAIGlobalServiceAttackerSelection"), &room = services(u"SHGameAI.SHAIGlobalServiceSpaceDivision"), &memory = services(u"SHGameAI.SHAIGlobalServiceMemory"), &ways = services(u"SHGameAI.SHAIGlobalServiceNavigation");
            if (Pick(4))
                groups(attack, u"m_AttackerRequests", u"m_GroupAttackerRequests", u"SHGameAI.SHAIServiceRequestGroupAttacker");
            As<ScriptObject*>(put(attack, u"m_ActiveAttacker")) = Pick(5) ? anybody() : nullptr, As<float>(put(attack, u"m_StartingTime")) = now - 2.0f * part();
            if (Pick(2))
                groups(room, u"m_PositionRequests", u"m_GroupPositionRequests", u"SHGameAI.SHAIServiceRequestGroupPosition");
            As<bool>(put(room, u"m_ForcedUpdate")) = Pick(3) == 0;
            for (ScriptObject* one : m_live[m_program.Find(u"SHGameAI.SHAIGroupSpaceDivisionNonmovables")])
                As<float>(put(*m_machine.Use(one), u"m_NextRecalculationTime")) = now + part() - 0.1f;
            list(ways, u"m_Requests", int32_t(Pick(5)), [&] { return any(u"SHGameAI.AIRequestPath"); });
            As<int32_t>(put(ways, u"m_MaxPathFinds")) = int32_t(Pick(4));
            for (ScriptObject* one : of(u"SHGameAI.AIRequestPath"))
                As<bool>(put(*one, u"m_Suspended")) = true;
            list(memory, u"m_Reservation", int32_t(Pick(5)), [&] { return any(u"SHGameAI.SHAIServiceRequestReserve"); });
            list(memory, u"m_SynchroRequest", int32_t(Pick(3)), [&] { return any(u"SHGameAI.SHAIServiceRequestSynchronizedCommands"); });
            for (ScriptObject* one : of(u"SHGameAI.SHAIServiceRequestSynchronizedCommands"))
            {
                const Native::Members together(m_machine, *one->type->by_name.at({ m_world.Names().Index(u"m_Commands"), 0 })->structure, put(*one, u"m_Commands"));
                Native::ResizeArray(together.ElementOf(u"m_Commands"), together.Get<ScriptArray>(u"m_Commands"), int32_t(Pick(4)));
                for (int32_t i = 0; i < together.Get<ScriptArray>(u"m_Commands").count; i++)
                    together.InList(u"m_Commands", i).Inside(u"m_Command").Get<uint8_t>(u"m_Status") = uint8_t(Pick(3) ? 0 : Pick(5));
            }

            // Behaviours
            ScriptObject& brain = *Native::Field<ScriptObject*>(m_machine, manager, u"m_Brain");
            ScriptObject& holder = *Native::Field<ScriptObject*>(m_machine, *Native::Field<ScriptObject*>(m_machine, brain, u"m_TacticalLayer"), u"m_MainBehaviour");
            As<uint8_t>(put(holder, u"m_Operation")) = uint8_t(Pick(9)), As<uint8_t>(put(holder, u"m_Status")) = uint8_t(Pick(3) ? 2 : 1 + Pick(4));
            const ScriptArray& all = Native::Field<ScriptArray>(m_machine, holder, u"m_SubBehaviours");
            for (int32_t i = 0; i < all.count; i++)
            {
                ScriptObject& one = *m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[i]);
                As<uint8_t>(put(one, u"m_Status")) = uint8_t(Pick(6));
                for (const Native::ObjectVariable& v : one.type->variables)
                    for (uint32_t k = 0; k < v.count; k++)
                        reinterpret_cast<float*>(put(one, std::u16string(m_world.Names().Text(v.name)).c_str()))[k] = part();
            }
            const auto some = [&](ScriptObject& whose, const char16_t* name, int32_t count, ScriptObject* first) {
                ScriptArray& list = As<ScriptArray>(put(whose, name));
                Native::ResizeArray(Native::ElementOf(m_machine, whose, name), list, count + (first != nullptr));
                for (int32_t i = 0; i < list.count; i++)
                    reinterpret_cast<ScriptObject**>(list.data)[i] = i < count ? reinterpret_cast<ScriptObject**>(all.data)[i] : first;
                if (first && count && Pick(2))
                    std::swap(reinterpret_cast<ScriptObject**>(list.data)[0], reinterpret_cast<ScriptObject**>(list.data)[count]);
            };
            const auto amount = [&] { return int32_t(Pick(12) && all.count ? 1 + Pick(uint32_t(all.count)) : 0); };
            ScriptObject* const inner = Pick(2) ? m_world.Find(u"OurGameAI.Default__AIBehaviourBehaviourHolder") : nullptr; // a holder in the holder, which also begins and ends
            some(holder, u"m_SubBehavioursForTicking", amount(), inner);
            if (inner)
            {
                As<uint8_t>(put(*inner, u"m_Operation")) = uint8_t(Pick(9)), As<uint8_t>(put(*inner, u"m_Status")) = uint8_t(Pick(6));
                some(*inner, u"m_SubBehaviours", amount(), nullptr), some(*inner, u"m_SubBehavioursForTicking", amount(), nullptr);
            }
        }

        // A place for an action, which begins in many ways and offers many things
        void MixPlace(ScriptObject& place, ScriptObject& body, const auto& put, const auto& longer)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const auto usual = [&](const char16_t* cls) { return m_world.Find(std::u16string(u"SHGame.Default__") + cls); };
            const auto any_flag = [&](ScriptObject& one, std::initializer_list<const char16_t*> flags) {
                for (const char16_t* flag : flags)
                    As<bool>(put(one, flag)) = Pick(2);
            };
            ScriptObject* entry = m_machine.Use(Native::Field<ScriptObject*>(m_machine, place, u"m_Entry"));
            if (const uint32_t which = Pick(6); which < 3) // an object can be the beginning of one place only, so the last place has it
                if (ScriptObject* other = usual(which == 0 ? u"ActionPoint2Entry_None" : u"ActionPoint2Entry_Line"); other && !m_lent.contains(other))
                {
                    m_lent.insert(other);
                    As<ScriptObject*>(put(place, u"m_Entry")) = entry = other;
                    As<ScriptObject*>(put(*other, u"m_ActionPoint")) = &place;
                    if (which != 0)
                    {
                        As<uint8_t>(put(*other, u"m_EntryPos")) = uint8_t(Pick(3)), As<uint8_t>(put(*other, u"m_EntryDir")) = uint8_t(Pick(2));
                        any_flag(*other, { u"m_CheckEntry" });
                        As<float>(put(*other, u"m_Distance")) = 200.0f * part();
                        const ScriptArray& nodes = longer(*other, u"m_Nodes", 1 + int32_t(Pick(4)));
                        std::vector<ScriptObject*> points;
                        for (ScriptObject* one : { &place, &body })
                            points.push_back(one);
                        if (const auto& stops = m_live[m_program.Find(u"Engine.NavigationPoint")]; !stops.empty())
                            points.push_back(stops[Pick(uint32_t(stops.size()))]);
                        for (int32_t k = 0; k < nodes.count; k++)
                            reinterpret_cast<ScriptObject**>(nodes.data)[k] = points[Pick(uint32_t(points.size()))];
                    }
                }
            if (entry && m_program.IsA(entry->type->id, m_program.Find(u"SHGame.ActionPoint2Entry_Point")))
            {
                any_flag(*entry, { u"m_ForcePos", u"m_ForceDir", u"m_CheckEntry", u"m_FromIP" });
                if (Pick(3) == 0)
                    As<float>(put(*entry, u"m_Distance")) = 300.0f * part();
            }
            const ScriptArray& parts = Native::Field<ScriptArray>(m_machine, place, u"m_CompList");
            const int32_t now = Native::Field<int32_t>(m_machine, place, u"m_ActiveCompIndex");
            if (now < 0 || now >= parts.count)
                return;
            ScriptObject* way = m_machine.Use(reinterpret_cast<ScriptObject**>(parts.data)[now]);
            if (ScriptObject* hint = usual(u"ActionPoint2Component_BriefInfo"); Pick(8) == 0 && hint && !m_lent.contains(hint))
            {
                m_lent.insert(hint);
                As<ScriptObject*>(put(*hint, u"m_Owner")) = &place, way = hint;
                const ScriptArray& own = longer(place, u"m_CompList", parts.count);
                reinterpret_cast<ScriptObject**>(own.data)[now] = hint;
                As<int32_t>(put(*hint, u"m_NextMax")) = int32_t(Pick(3)) - 1;
            }
            if (!way)
                return;
            As<uint8_t>(put(*way, u"m_Xecution")) = uint8_t(Pick(4) ? 2 : Pick(3)), As<uint8_t>(put(*way, u"m_Type")) = uint8_t(Pick(3));
            const auto is = [&](const char16_t* cls) { return m_program.IsA(way->type->id, m_program.Find(cls)); };
            if (is(u"SHGame.ActionPoint2Component_UseItem"))
                any_flag(*way, { u"m_OnlyOnce", u"m_Used" });
            if (is(u"SHGame.ActionPoint2Component_Examine") || is(u"SHGame.ActionPoint2Component_BriefInfo"))
                As<int32_t>(put(*way, is(u"SHGame.ActionPoint2Component_Examine") ? u"m_ExecutionsNum" : u"m_ExecNum")) = int32_t(Pick(3));
            if (Pick(4) == 0)
            {
                ScriptObject* const condition = usual(Pick(2) ? u"ActionPoint2Condition_CurrentItem" : u"ActionPoint2Condition_PlayerMovesForward");
                As<ScriptObject*>(put(*way, u"m_Condition")) = condition;
                As<Native::Vector>(put(body, u"InputMove")) = { part(), part(), 0.0f };
            }
        }

        // The player's body somewhere near things that can be used, in each of some frames, and these things in many states
        void MixReach(ScriptObject& o, ScriptObject& body, Native::Vector (&stands)[6], Native::Rotator (&looks)[6], uint32_t (&fights)[6], const auto& put, const auto& longer)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const auto is = [&](const ScriptObject& one, const char16_t* cls) { return m_program.IsA(one.type->id, m_program.Find(cls)); };
            const Native::Vector home = Native::Field<Native::Vector>(m_machine, body, u"Location");
            std::vector<ScriptObject*> things, pickups;
            m_lent.clear();
            if (m_engine.entities)
            {
                const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *m_engine.entities, u"m_Interactions");
                for (int32_t k = 0; k < all.count; k++)
                    if (ScriptObject* one = m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[k]))
                    {
                        things.push_back(one);
                        if (is(*one, u"SHGame.SHPickup") || is(*one, u"SHGame.SHPickupFactory") || is(*one, u"SHGame.SHPickupStack") || is(*one, u"SHGame.SHTrigger"))
                            pickups.push_back(one);
                    }
                for (const char16_t* kind : { u"SHGame.SHPickup", u"SHGame.SHPickupFactory", u"SHGame.SHPickupStack", u"SHGame.SHTrigger" }) // those that are somewhere else, too
                    for (ScriptObject* one : m_live[m_program.Find(kind)])
                        if (Native::Field<bool>(m_machine, *m_machine.Use(one), u"bScriptInitialized") && std::ranges::find(pickups, one) == pickups.end())
                            things.push_back(one), pickups.push_back(one);
                ScriptArray& near_by = longer(*m_engine.entities, u"m_Interactions", int32_t(things.size()));
                std::copy(things.begin(), things.end(), reinterpret_cast<ScriptObject**>(near_by.data));
                if (!things.empty() && Pick(6) == 0)
                    reinterpret_cast<ScriptObject**>(near_by.data)[Pick(uint32_t(things.size()))] = nullptr;
            }
            ScriptObject* goal = nullptr;
            for (uint32_t k = 0; k < 6; k++)
            {
                if (k == 0 || Pick(3) == 0)
                    goal = !pickups.empty() && Pick(2) ? pickups[Pick(uint32_t(pickups.size()))] : things.empty() ? nullptr : things[Pick(uint32_t(things.size()))];
                const Native::Vector there = goal ? Native::Field<Native::Vector>(m_machine, *goal, u"Location") : home;
                const float far_away = Pick(3) == 0 ? 40.0f : Pick(3) ? 100.0f : 250.0f;
                const bool stays = k > 0 && Pick(3) == 0;
                stands[k] = stays ? stands[k - 1] : Native::Vector{ there.x + far_away * (2.0f * part() - 1.0f), there.y + far_away * (2.0f * part() - 1.0f), there.z + 100.0f * part() - 20.0f };
                const float towards = std::atan2(there.y - stands[k].y, there.x - stands[k].x) * 10430.378f;
                looks[k] = stays ? looks[k - 1] : Native::Rotator{ int32_t(Pick(8000)) - 6000, int32_t(towards) + (Pick(4) ? int32_t(Pick(12000)) - 6000 : int32_t(Pick(65536))), 0 };
                fights[k] = Pick(4) == 0 ? 1u << 28 : 0;
            }
            for (ScriptObject* one : pickups)
            {
                const bool heap = is(*one, u"SHGame.SHPickupStack"), thing = is(*one, u"SHGame.SHPickup");
                if (is(*one, u"SHGame.SHTrigger"))
                {
                    As<bool>(put(*one, u"m_OfferUse")) = Pick(6), As<bool>(put(*one, u"m_DistFromCenter")) = Pick(2);
                    continue;
                }
                As<bool>(put(*one, thing ? u"m_Pickable" : u"m_Enabled")) = Pick(8);
                if (heap)
                    As<bool>(put(*one, u"m_Valid")) = Pick(8);
                else if (thing || Native::Field<ScriptObject*>(m_machine, *one, u"m_Model")) // a factory that made nothing has nothing to show
                    As<uint8_t>(put(*one, u"m_State")) = uint8_t(Pick(6) ? 2 : Pick(5));
                if (is(*one, u"SHGame.SHPickupStack_Weapon"))
                    As<int32_t>(put(*one, u"m_NextIndex")) = 0;
                if (thing)
                    As<Native::Vector>(put(*one, u"Velocity")) = Pick(4) ? Native::Vector{} : Native::Vector{ 160.0f * part(), 160.0f * part(), 160.0f * part() };
            }
            for (ScriptObject* one : things)
            {
                for (const char16_t* flag : { u"bHidden", u"bPendingDelete", u"bDeleteMe" })
                    if (Pick(30) == 0)
                        As<bool>(put(*one, flag)) = true;
                if (is(*one, u"SHGame.EntityBaseInteractions"))
                {
                    if (ScriptObject* mark = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *one, u"m_MapComponent")); mark && Pick(3))
                        As<bool>(put(*mark, u"bIsExplored")) = Pick(4) == 0, As<uint8_t>(put(*mark, u"Visibility")) = uint8_t(Pick(3));
                    As<bool>(put(*one, u"m_IsEnabled")) = Pick(10);
                    if (Pick(20) == 0)
                        As<ScriptObject*>(put(*one, u"m_CurrInteraction")) = m_world.Find(u"SHGame.Default__SHInteraction");
                }
                if (is(*one, u"SHGame.Door"))
                {
                    As<uint8_t>(put(*one, u"WingState")) = uint8_t(Pick(3) ? 2 : Pick(5)), As<uint8_t>(put(*one, u"LockState")) = uint8_t(Pick(6) ? Pick(2) : 2);
                    for (const char16_t* flag : { u"AllowOpen", u"AllowClose", u"AllowLock", u"AllowUnlock", u"AllowPeek", u"AllowCheck" })
                        As<bool>(put(*one, flag)) = Pick(3);
                    for (const char16_t* flag : { u"WasChecked", u"PlayerInteracted", u"PeekNotOpen", u"UsedByPlayer", u"IsPeeking" })
                        As<bool>(put(*one, flag)) = Pick(2);
                    if (Pick(3) == 0)
                        As<float>(put(*one, u"MonsterTooCloseForClosing")) = Pick(2) ? -1.0f : 400.0f * part();
                }
                if (is(*one, u"SHGame.ActionPoint2"))
                    MixPlace(*one, body, put, longer);
            }
            const ScriptArray& keys = Native::Field<ScriptArray>(m_machine, o, u"m_InputRules");
            for (int32_t k = 0; k < keys.count; k++)
                if (ScriptObject* key = m_machine.Use(reinterpret_cast<ScriptObject**>(keys.data)[k]); key && Pick(2) == 0)
                {
                    static constexpr const char16_t* kKeys[] = { u"XboxTypeS_A", u"SIXAXIS_AccelX", u"input_Tilt_UpDown", u"input_Pause", u"input_Action02", u"input_ButtonX", u"Wasd" };
                    As<uint8_t>(put(*key, u"Transparency")) = uint8_t(Pick(3));
                    const Native::Members press(m_machine, *key->type->by_name.at({ m_world.Names().Index(u"Data"), 0 })->structure, put(*key, u"Data"));
                    press.Get<bool>(u"bShowHint") = Pick(5), press.Get<std::u16string>(u"InputAvatarSubtype") = Pick(3) ? u"" : u"Hold";
                    if (Pick(2))
                        press.Get<Native::ScriptName>(u"Alias") = { m_world.Names().Index(kKeys[Pick(uint32_t(std::size(kKeys)))]), 0 };
                }
            if (ScriptObject* game = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *Native::Steps::WorldInfo(m_engine), u"Game")); game && is(*game, u"SHGame.SHGameInfo"))
                As<uint8_t>(put(*game, u"SHAdventureDifficulty")) = uint8_t(Pick(4));
            if (Pick(6) == 0)
                As<uint8_t>(put(body, u"m_PawnType")) = uint8_t(Pick(6));
            As<uint8_t>(put(o, u"m_State")) = uint8_t(Pick(10) ? 0 : 1 + Pick(2)), As<int32_t>(put(o, u"m_FramesToEnable")) = int32_t(Pick(4));
            As<bool>(put(o, u"m_InCombat")) = Pick(4) == 0, As<bool>(put(o, u"m_CollectOnly")) = Pick(10) == 0, As<bool>(put(o, u"m_UseHighlighting")) = Pick(3);
            As<bool>(put(o, u"m_UseAltSignalization")) = Pick(2);
            if (Pick(4) == 0)
                As<float>(put(o, u"m_EnumRadius")) = 1500.0f * part();
            if (Pick(8) == 0)
                longer(o, u"m_Allowed", int32_t(Pick(20)));
            if (!things.empty())
            {
                if (Pick(3) == 0)
                {
                    const ScriptArray& always = longer(o, u"m_WhiteList", 1 + int32_t(Pick(3)));
                    for (int32_t k = 0; k < always.count; k++)
                        reinterpret_cast<ScriptObject**>(always.data)[k] = Pick(4) == 0 ? nullptr : goal && Pick(2) ? goal : things[Pick(uint32_t(things.size()))];
                }
                if (Pick(3) == 0)
                {
                    const Native::Members chosen(m_machine, *o.type->by_name.at({ m_world.Names().Index(u"m_Selected"), 0 })->structure, put(o, u"m_Selected"));
                    chosen.Get<ScriptObject*>(u"m_Actor") = things[Pick(uint32_t(things.size()))], chosen.Get<bool>(u"m_ForceUpdate") = Pick(2);
                }
            }
            ScriptObject& controller = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, body, u"Controller"));
            As<bool>(put(controller, u"bCinematicMode")) = Pick(6) == 0;
            if (ScriptObject* settings = m_machine.Use(Native::Field<ScriptObject*>(m_machine, controller, u"ProfileSettings")))
            {
                const ScriptArray& all = As<ScriptArray>(put(*settings, u"ProfileSettings"));
                for (int32_t k = 0; k < all.count; k++)
                    if (const Native::Members one = Native::InList(m_machine, *settings, u"ProfileSettings", all, k).Inside(u"ProfileSetting"); one.Get<int32_t>(u"PropertyId") == 59 || one.Get<int32_t>(u"PropertyId") == 55 || one.Get<int32_t>(u"PropertyId") == 42)
                    {
                        one.Inside(u"Data").Get<int32_t>(u"Value1") = Pick(4) ? 1 : int32_t(Pick(6)) - 1;
                        if (Pick(10) == 0)
                            one.Inside(u"Data").Get<uint8_t>(u"Type") = uint8_t(Pick(3));
                    }
            }
        }

        // A pawn somewhere in the level, on the ground or above it, and how its animations carry it
        template <typename PutIn> void MixMoves(ScriptObject& pawn, ScriptObject& mesh, Native::Vector (&steps)[6], const PutIn& put)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const auto field = [&](ScriptObject& of, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, of, name)); };
            const auto flag = [&](ScriptObject& of, const char16_t* name, uint32_t rare) { As<bool>(put(of, name)) = Pick(rare) == 0; };
            const float radians = 6.2831853f * part(), about = Pick(3) ? 12.0f * part() : 60.0f * part();
            for (Native::Vector& one : steps)
                one = Pick(8) ? Native::Vector{ about * std::cos(radians), about * std::sin(radians), Pick(3) ? 0.0f : 4.0f * part() - 2.0f } : Native::Vector{};
            Native::Vector& at = As<Native::Vector>(put(pawn, u"Location"));
            if (Pick(3))
            {
                static constexpr const char16_t* kPlaces[] = { u"Engine.NavigationPoint", u"SHGame.Door", u"SHGame.SHTriggerVolume", u"SHGame.ActionPoint2" };
                const auto& all = m_live[m_program.Find(kPlaces[Pick(4)])];
                if (!all.empty())
                {
                    const Native::Vector& there = Native::Field<Native::Vector>(m_machine, *all[Pick(uint32_t(all.size()))], u"Location");
                    at = { there.x + 200.0f * part() - 100.0f, there.y + 200.0f * part() - 100.0f, there.z + 100.0f * part() };
                }
            }
            else
                at = { at.x + 400.0f * part() - 200.0f, at.y + 400.0f * part() - 200.0f, at.z + (Pick(2) ? 0.0f : 150.0f * part()) };
            As<Native::Rotator>(put(pawn, u"Rotation")).yaw = int32_t(Pick(65536)) - 32768;
            const bool falls = Pick(2);
            As<uint8_t>(put(pawn, u"Physics")) = Pick(20) ? uint8_t(falls ? 2 : 1) : uint8_t(Pick(3) ? 0 : 5 + Pick(2));
            if (falls)
                As<ScriptObject*>(put(pawn, u"Base")) = nullptr;
            const auto speed = [&](float most) { return Native::Vector{ most * (2.0f * part() - 1.0f), most * (2.0f * part() - 1.0f), Pick(2) ? 0.0f : most * (2.0f * part() - 1.0f) }; };
            As<Native::Vector>(put(pawn, u"Velocity")) = Pick(4) ? speed(Pick(6) ? 500.0f : 3000.0f) : Native::Vector{};
            As<Native::Vector>(put(pawn, u"Acceleration")) = Pick(3) ? speed(2000.0f) : Native::Vector{};
            As<Native::Vector>(put(pawn, u"RMVelocity")) = speed(400.0f);
            As<uint8_t>(put(mesh, u"RootMotionMode")) = uint8_t(Pick(4) ? falls ? 1 + Pick(3) : 3 : Pick(4)), As<uint8_t>(put(mesh, u"PreviousRMM")) = uint8_t(Pick(4));
            for (const char16_t* name : { u"bForceRegularVelocity", u"bForceRMVelocity", u"bLimitFallAccel", u"bDirectHitWall", u"bCollideComplex", u"bCanCrouch" })
                flag(pawn, name, 4);
            As<float>(put(pawn, u"AirControl")) = Pick(3) ? part() : 0.05f, As<float>(put(pawn, u"MaxStepHeight")) = Pick(3) ? 35.0f : 60.0f * part();
            As<float>(put(pawn, u"WalkableFloorZ")) = Pick(3) ? 0.7f : 0.5f + 0.5f * part(), As<int32_t>(put(pawn, u"FailedLandingCount")) = Pick(3) ? 0 : 145 + int32_t(Pick(56));
            As<float>(put(pawn, u"JumpZ")) = Pick(3) ? 300.0f * part() : 0.0f, As<float>(put(pawn, u"LedgeCheckThreshold")) = 10.0f * part();
            As<int32_t>(put(pawn, u"Health")) = int32_t(Pick(8) * 10);
            if (Pick(4))
                As<ScriptObject*>(put(pawn, u"LandAction")) = nullptr;
            if (Pick(30) == 0)
                at.z -= 100000.0f;
            else if (Pick(30) == 0)
                at.x += 300000.0f;
            if (Pick(10) == 0)
                if (const auto& all = m_live[m_program.Find(u"SHGame.SHTriggerVolume")]; !all.empty())
                    As<ScriptObject*>(put(pawn, u"PendingTouch")) = all[Pick(uint32_t(all.size()))];
            if (ScriptObject* controller = field(pawn, u"Controller"))
            {
                for (const char16_t* name : { u"bNotifyApex", u"bNotifyPostLanded", u"bNotifyFallingHitWall" })
                    flag(*controller, name, 2);
                As<float>(put(*controller, u"MinHitWall")) = Pick(3) ? 2.0f * part() - 1.0f : -2.0f;
                if (Pick(6) == 0)
                    As<ScriptObject*>(put(pawn, u"Controller")) = nullptr, flag(pawn, u"bRunPhysicsWithNoController", 2);
            }
        }

        void RunTurns(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kDoor, kPlaceAtDoor, kSmashable, kUltraviolet, kAction, kGame, kGlow, kEnd, kThoughts, kPlayer, kBody, kReach, kMarks, kMoves, kWays };
            static constexpr const char* kNames[] = { "the turns of doors", "the turns of places at doors", "the turns of things to smash", "the turns of things in ultraviolet light",
                                                      "the turns of actions in use", "the turns of the game", "the turns of what glows", "the end of a turn", "how characters think", "the turns of the player's controls", "the turns of the player's body", "what is within reach", "how marks grow old", "how bodies walk and fall" };
            static constexpr const char16_t* kClasses[] = { u"SHGame.Door", u"SHGame.SHNavigationPointDoor", u"SHGame.SmashableActor", u"SHGame.SHUVLightActor",
                                                             u"SHGame.ActionPoint2", u"SHGame.SHGameInfo", u"SHGame.SHPostAsyncTicker", u"SHGame.SHPostUpdateTicker", u"SHGameAI.SHAIManager", u"SHGame.SHPlayerController", u"SHGame.SHPlayerPawn", u"SHGame.SHInteractionManager", u"Engine.DecalManager", u"SHGame.SHPlayerPawn" };
            constexpr uint32_t kMapTime = 0x837D7720; // 82ACED98: lfs f0,30496(r9)
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            for (const auto& [address, object] : m_by_address)
            {
                if (!object->type || m_world.IsClassDefault(*object) || !m_to_guest.contains(object) || m_to_guest.at(object) != address)
                    continue;
                uint32_t way = 0;
                while (way < kWays && (!is(*object, kClasses[way]) || (way == kBody && m_only.size() > 6 && std::string(kNames[kMoves]).find(m_only.substr(6)) != std::string::npos)))
                    way++;
                if (way == kWays || (way == kThoughts && object != m_engine.thoughts) || (m_only.size() > 6 && std::string(kNames[way]).find(m_only.substr(6)) == std::string::npos))
                    continue;
                const uint32_t at = address;
                for (uint32_t i = 0; i < (way < kAction ? 4 : way == kAction ? 1 : 40) * m_rounds; i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    m_shown = bad[way] ? m_show : 0;
                    g_running = kNames[way] + std::string(" ") + Plain(object->path);
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    g_runs++;
                    ScriptObject& o = *m_machine.Use(object);
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                        puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                        return puts.back().value->data;
                    };
                    const auto offset = [&](ScriptObject& of, const char16_t* name) { return m_to_guest.at(&of) + Guest(*of.type->by_name.at({ m_world.Names().Index(name), 0 })).offset; };
                    const float seconds = i % 2 ? 1.0f / 30.0f : 0.2f * part();
                    const uint32_t times = 1 + Pick(6);
                    ScriptObject* squeak = nullptr;
                    constexpr uint32_t kHealing = 0x837CFC44, kInputChecked = 0x837AC0B4; // 82C24820: lfs f0,-956(r9), 82B8DD28: lfs f0,-16204(r9)
                    const float healing = 1.2f * part(), input_checked = 599.0f * part();
                    float map_time = 0;
                    std::vector<uint32_t> map_flags; // of each area: explored, how it gets so, loaded
                    bool other_world = false;
                    float speeds[6]{}, light[6]{}, visible[6]{};
                    uint8_t states[6]{};
                    if (way == kDoor)
                    {
                        for (const char16_t* flag : { u"Autoclose", u"IsPeeking", u"AllowPeek", u"OpenToMin", u"AllowClose" })
                            if (Pick(2))
                                As<bool>(put(o, flag)) = Pick(flag[0] == u'I' ? 4 : 2) == 1;
                        As<uint8_t>(put(o, u"WingState")) = uint8_t(Pick(4) ? Pick(2) : Pick(4));
                        As<float>(put(o, u"AutocloseTimer")) = 0.3f * part(), As<float>(put(o, u"AutocloseTimeout")) = part();
                        if (Pick(2))
                            As<float>(put(o, u"AutoCloseDist")) = Pick(8) ? 1000.0f * part() : -1.0f;
                        const Native::Vector& here = Native::Field<Native::Vector>(m_machine, o, u"Location");
                        ScriptObject* const first = Native::Field<ScriptObject*>(m_machine, *Native::Steps::WorldInfo(m_engine), u"PawnList");
                        ScriptObject* const other = m_world.Find(u"SHGame.Default__SHPawn"); // the only other body there
                        if (first && other && !Native::Field<ScriptObject*>(m_machine, *first, u"NextPawn") && Pick(2))
                        {
                            As<ScriptObject*>(put(*first, u"NextPawn")) = other;
                            As<int32_t>(put(*other, u"Health")) = int32_t(Pick(3));
                            As<Native::Vector>(put(*other, u"Location")) = { here.x + 1600.0f * (part() - 0.5f), here.y + 1600.0f * (part() - 0.5f), here.z };
                        }
                        for (ScriptObject* one = first; one; one = Native::Field<ScriptObject*>(m_machine, *one, u"NextPawn"))
                        {
                            if (Pick(3))
                                As<Native::Vector>(put(*one, u"Location")) = { here.x + 1600.0f * (part() - 0.5f), here.y + 1600.0f * (part() - 0.5f), here.z + 200.0f * (part() - 0.5f) };
                            if (Pick(3) == 0)
                                As<int32_t>(put(*one, u"Health")) = int32_t(Pick(3)) - 1;
                        }
                        if (squeak = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"SoundEffectDoorPeek")); squeak)
                        {
                            for (const char16_t* name : { u"CurrentState", u"DesiredState" })
                                As<uint8_t>(put(*squeak, name)) = uint8_t(Pick(4));
                            As<float>(put(*squeak, u"StopTimeInterval")) = 0.2f * part(), As<float>(put(*squeak, u"StopTimer")) = 0.2f * part();
                            if (Pick(2))
                                As<float>(put(*squeak, u"ReverseDirPitch")) = part();
                            const float most = Native::Inside(m_machine, *squeak, u"HighSpeedDefinition").Get<float>(u"MaxSpeed");
                            for (uint32_t k = 0; k < 6; k++)
                                speeds[k] = most * (3.0f * part() - 1.5f) * (Pick(2) ? 1.0f : 0.2f), states[k] = uint8_t(Pick(2) ? 255 : 1 + Pick(3));
                        }
                    }
                    if (way == kPlaceAtDoor)
                    {
                        if (ScriptObject* door = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"m_Door")))
                            As<uint8_t>(put(*door, u"WingState")) = uint8_t(Pick(4));
                        As<bool>(put(o, u"bBlocked")) = Pick(2);
                    }
                    if (way == kSmashable)
                    {
                        As<int32_t>(put(o, u"CurrentSmashStep")) = int32_t(Pick(7)), As<uint8_t>(put(o, u"State")) = uint8_t(Pick(3));
                        ScriptObject* const whole = Native::Field<ScriptObject*>(m_machine, o, u"SkeletalMeshComponent");
                        if (Pick(4) == 0)
                            As<ScriptObject*>(put(o, u"SkeletalMeshComponentDestroyed")) = nullptr;
                        else if (ScriptObject* pieces = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"SkeletalMeshComponentDestroyed")); pieces && whole && Pick(2))
                            As<ScriptObject*>(put(*pieces, u"SkeletalMesh")) = Native::Field<ScriptObject*>(m_machine, *whole, u"SkeletalMesh");
                    }
                    if (way == kUltraviolet)
                    {
                        ScriptArray& events = As<ScriptArray>(put(o, u"GeneratedEvents"));
                        ScriptObject* const event = m_world.Find(u"SHGame.Default__SeqEvent_UVLightObjectVisible"); // the only one there
                        Native::ResizeArray(*o.type->by_name.at({ m_world.Names().Index(u"GeneratedEvents"), 0 })->element, events, 2);
                        reinterpret_cast<ScriptObject**>(events.data)[Pick(2)] = event;
                        As<float>(put(*event, u"PercentVisible")) = 100.0f * part(), As<float>(put(*event, u"TimeToTriggerEvent")) = 0.1f * part(), As<float>(put(*event, u"TimeVisible")) = 0.1f * part();
                        const auto& graphs = m_live[m_program.Find(u"Engine.Sequence")];
                        if (!graphs.empty())
                            As<ScriptObject*>(put(*event, u"ParentSequence")) = graphs[Pick(uint32_t(graphs.size()))];
                        As<bool>(put(o, u"bTriggered")) = Pick(4) == 0;
                        for (uint32_t k = 0; k < 6; k++)
                            light[k] = Pick(5) ? part() : 0.0002f * part(), visible[k] = part();
                    }
                    // A list with room for so many more
                    const auto longer = [&](ScriptObject& to, const char16_t* name, int32_t count) -> ScriptArray& {
                        ScriptArray& list = As<ScriptArray>(put(to, name));
                        Native::ResizeArray(Native::ElementOf(m_machine, to, name), list, count);
                        return list;
                    };
                    const auto any_of = [&](const char16_t* cls) -> ScriptObject* {
                        const auto& there = m_live[m_program.Find(cls)];
                        return there.empty() ? nullptr : m_machine.Use(there[Pick(uint32_t(there.size()))]);
                    };
                    if (way == kMarks)
                    {
                        const auto& meshes = m_live[m_program.Find(u"Engine.StaticMeshComponent")];
                        ScriptObject* const some[] = { nullptr, m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"DecalTemplate")), m_world.Find(u"Engine.Default__DecalComponent"), m_world.Find(u"SHGame.Default__SHDecalComponent") };
                        for (size_t k = 1; k < 4; k++)
                            if (const ScriptArray& on = some[k] ? longer(*some[k], u"DecalReceivers", int32_t(Pick(4) != 0)) : ScriptArray{}; on.count && !meshes.empty())
                                Native::InList(m_machine, *some[k], u"DecalReceivers", on, 0).Get<ScriptObject*>(u"Component") = m_machine.Use(meshes[Pick(uint32_t(meshes.size()))]);
                        const ScriptArray& shown = longer(o, u"ActiveDecals", int32_t(Pick(6)));
                        for (int32_t k = 0; k < shown.count; k++)
                        {
                            const Native::Members one = Native::InList(m_machine, o, u"ActiveDecals", shown, k);
                            one.Get<ScriptObject*>(u"Decal") = some[Pick(8) ? 1 + Pick(3) : 0], one.Get<float>(u"LifetimeRemaining") = Pick(6) ? 0.5f * part() : 0.0f;
                        }
                    }
                    if (way == kAction)
                    {
                        const ScriptArray& parts = Native::Field<ScriptArray>(m_machine, o, u"m_CompList");
                        const int32_t which = int32_t(Pick(uint32_t(parts.count) + 1)) - 1;
                        As<int32_t>(put(o, u"m_ActiveCompIndex")) = which;
                        if (which >= 0)
                        {
                            ScriptObject& condition = *m_world.Find(Pick(8) ? u"SHGame.Default__ActionPoint2Condition_PlayerMovesForward" : u"SHGame.Default__ActionPoint2Condition_CurrentItem");
                            As<ScriptObject*>(put(*m_machine.Use(reinterpret_cast<ScriptObject**>(parts.data)[which]), u"m_Condition")) = &condition;
                            if (condition.type->by_name.contains({ m_world.Names().Index(u"m_Records"), 0 }))
                            {
                                const ScriptArray& records = longer(condition, u"m_Records", int32_t(Pick(6)));
                                for (int32_t k = 0; k < records.count; k++)
                                {
                                    const Native::Members one = Native::InList(m_machine, condition, u"m_Records", records, k);
                                    one.Get<float>(u"m_Duration") = part(), one.Get<bool>(u"m_Valid") = Pick(2);
                                }
                            }
                        }
                    }
                    if (way == kGame)
                    {
                        if (Pick(2))
                            As<ScriptObject*>(put(o, u"m_AIManager")) = nullptr;
                        if (ScriptObject* maps = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"MapWorker")))
                            As<float>(put(*maps, u"UpdateDelay")) = 0.5f + part();
                        map_time = part();
                        if (ScriptObject* maps = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"MapWorker")))
                        {
                            const Native::Members areas = Native::Inside(m_machine, *maps, u"Volumes"), marks = Native::Inside(m_machine, *maps, u"Components");
                            for (int32_t k = 0; k < areas.Get<ScriptArray>(u"Infos").count; k++)
                                map_flags.push_back((Pick(8) ? 1 : 2 * Pick(2)) | (Pick(6) ? 4 : 0));
                            const ScriptArray& known = areas.Get<ScriptArray>(u"Registered");
                            const auto somewhere = [&](Native::Vector& at) { // in or near one of the areas
                                if (!known.count)
                                    return;
                                ScriptObject& area = *m_machine.Use(reinterpret_cast<ScriptObject**>(known.data)[Pick(uint32_t(known.count))]);
                                const Native::Members bounds = Native::Inside(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, area, u"BrushComponent")), u"Bounds");
                                const Native::Vector &middle = bounds.Get<Native::Vector>(u"Origin"), &extent = bounds.Get<Native::Vector>(u"BoxExtent");
                                at = { middle.x + extent.x * (2.2f * part() - 1.1f), middle.y + extent.y * (2.2f * part() - 1.1f), middle.z + extent.z * (2.2f * part() - 1.1f) };
                            };
                            for (int32_t k = 0; k < known.count; k++)
                                if (ScriptObject* area = m_machine.Use(reinterpret_cast<ScriptObject**>(known.data)[k]); area && Pick(6) == 0)
                                    As<bool>(put(*area, u"bHidden")) = true;
                            const ScriptArray& present = marks.Get<ScriptArray>(u"Registered");
                            for (int32_t k = 0; k < present.count; k++)
                            {
                                ScriptObject* const mark = m_machine.Use(reinterpret_cast<ScriptObject**>(present.data)[k]);
                                if (!mark || Pick(2))
                                    continue;
                                As<bool>(put(*mark, u"bIsExplored")) = Pick(3), As<bool>(put(*mark, u"bIsHidden")) = Pick(4) == 0;
                                As<uint8_t>(put(*mark, u"Visibility")) = uint8_t(Pick(3)), As<uint8_t>(put(*mark, u"DisplayIn")) = uint8_t(Pick(2));
                                if (is(*mark, u"SHGame.SHMapComponent_Door"))
                                {
                                    ScriptArray& when = As<ScriptArray>(put(*mark, u"ShowOnMapWhen"));
                                    for (int32_t n = 0; n < when.count; n++)
                                        reinterpret_cast<uint8_t*>(when.data)[n] = uint8_t(Pick(5));
                                }
                                if (ScriptObject* owner = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *mark, u"Owner")))
                                {
                                    As<bool>(put(*owner, u"bHidden")) = Pick(5) == 0;
                                    if (Pick(2) && !is(*owner, u"SHGame.Door"))
                                        somewhere(As<Native::Vector>(put(*owner, u"Location")));
                                }
                            }
                            if (ScriptObject* player = Native::FirstPlayer(m_machine, m_engine); player && Pick(3))
                                if (ScriptObject* body = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *player, u"Pawn")))
                                    somewhere(As<Native::Vector>(put(*body, u"Location")));
                            other_world = Pick(4) == 0;
                            As<uint8_t>(put(o, u"SHGameDifficulty")) = uint8_t(Pick(3));
                        }
                        if (ScriptObject* effects = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"SHSpecialEffects")))
                        {
                            const float now = Native::Field<float>(m_machine, *Native::Steps::WorldInfo(m_engine), u"TimeSeconds");
                            ScriptObject& wind = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *effects, u"SceneWindEffect"));
                            if (Pick(3))
                                As<float>(put(wind, u"TransitionBlendDuration")) = 5.0f * part(), As<float>(put(wind, u"CurrentTransitionStartTime")) = now - 7.0f * part();
                            for (const char16_t* name : { u"CurrentState", u"DesiredState" })
                                Native::Members(m_machine, Native::Inside(m_machine, wind, name).Type(), put(wind, name)).Get<float>(u"WindStrength") = part();
                            for (const char16_t* name : { u"Dissolve_StartValue", u"Dissolve_EndValue" })
                                if (Pick(2))
                                    As<float>(put(*effects, name)) = float(Pick(2)) + 0.2f * part();
                            if (Pick(2))
                                As<float>(put(*effects, u"Dissolve_Time")) = part();
                            const ScriptArray& numbers = As<ScriptArray>(put(*effects, u"GlobalParameterValues"));
                            for (int32_t k = 0; k < numbers.count; k++)
                                Native::InList(m_machine, *effects, u"GlobalParameterValues", numbers, k).Get<std::array<float, 4>>(u"Data")[3] = part(), Native::InList(m_machine, *effects, u"GlobalParameterValues", numbers, k).Get<int32_t>(u"NumAttemptsToChange") = int32_t(Pick(3));
                        }
                        As<float>(put(o, u"LastRealTickTime")) = 100.0f * part();
                        if (ScriptObject* pickups = m_engine.pickups)
                        {
                            As<float>(put(*pickups, u"m_TimeToSpawnAttempt")) = Pick(4) ? 0.2f * part() : -1.0f, As<float>(put(*pickups, u"m_TimeToGroundCheck")) = Pick(4) ? 0.2f * part() : 0.0f;
                            longer(*pickups, u"m_RemovedLevels", int32_t(Pick(3)));
                            const ScriptArray& later = longer(*pickups, u"m_SpawnRecords", int32_t(Pick(5)));
                            const float now = Native::Field<float>(m_machine, *Native::Steps::WorldInfo(m_engine), u"TimeSeconds");
                            for (int32_t k = 0; k < later.count; k++)
                            {
                                const Native::Members one = Native::InList(m_machine, *pickups, u"m_SpawnRecords", later, k);
                                ScriptObject* factory = Pick(5) ? any_of(u"SHGame.SHPickupFactory") : nullptr;
                                one.Get<ScriptObject*>(u"m_Factory") = factory, one.Get<float>(u"m_Time") = now - 30.0f * part();
                                if (factory && Pick(3))
                                    As<Native::Vector>(put(*factory, u"Location")).z = -1.0e6f;
                                if (factory && Pick(6) == 0)
                                    As<bool>(put(*factory, u"bDeleteMe")) = true;
                            }
                        }
                        if (ScriptObject* lists = m_engine.entities)
                        {
                            As<float>(put(*lists, u"m_TimeToUpdate")) = 0.2f * part();
                            for (const char16_t* name : { u"m_Interactions", u"m_HiddenSounds", u"m_Pickups", u"m_WTTargets" })
                            {
                                const int32_t before = Native::Field<ScriptArray>(m_machine, *lists, name).count;
                                const ScriptArray& list = longer(*lists, name, before + int32_t(Pick(6)));
                                for (int32_t k = 0; k < list.count; k++)
                                {
                                    ScriptObject*& one = reinterpret_cast<ScriptObject**>(list.data)[k];
                                    if (k >= before)
                                        one = Pick(4) ? any_of(name[2] == u'P' ? u"SHGame.SHPickup" : u"SHGame.ActionPoint2") : nullptr;
                                    if (one && Pick(4) == 0)
                                        As<bool>(put(*m_machine.Use(one), u"bDeleteMe")) = true;
                                    if (one && is(*one, u"SHGame.SHPickup"))
                                    {
                                        As<bool>(put(*one, u"m_Dynamic")) = Pick(3);
                                        if (Pick(2))
                                            As<Native::Vector>(put(*one, u"Location")).z = -1.0e6f;
                                    }
                                }
                            }
                        }
                    }
                    if (ScriptObject* touched = m_engine.touched; touched && way == kGlow)
                    {
                        static constexpr const char16_t* kGlows[] = { u"SHGame.Default__SHInteractionEffect_Pulsation", u"SHGame.Default__SHInteractionEffect_WeaponWearOut", u"SHGame.Default__SHInteractionEffect_InteractionSelection",
                                                                      u"SHGame.Default__SHInteractionEffect_EnvironmentHighlighting" };
                        std::vector<ScriptObject*> glows;
                        for (const char16_t* name : kGlows)
                            if (ScriptObject* glow = m_world.Find(name))
                                glows.push_back(m_machine.Use(glow));
                        std::ranges::shuffle(glows, m_random);
                        for (size_t k = 0; k < glows.size(); k++)
                        {
                            ScriptObject& glow = *glows[k];
                            As<bool>(put(glow, u"m_Active")) = Pick(3), As<ScriptObject*>(put(glow, u"m_PrevEffect")) = k + 1 < glows.size() && Pick(2) ? glows[k + 1] : nullptr;
                            const ScriptArray& materials = longer(glow, u"m_Materials", int32_t(Pick(3)));
                            for (int32_t n = 0; n < materials.count; n++)
                                reinterpret_cast<ScriptObject**>(materials.data)[n] = any_of(u"Engine.MaterialInstanceConstant");
                            for (const char16_t* name : { u"m_ColorMin", u"m_ColorMax" })
                                for (float& x : As<std::array<float, 4>>(put(glow, name)))
                                    x = 2.0f * part();
                            if (is(glow, u"SHGame.SHInteractionEffect_Pulsation"))
                                As<float>(put(glow, u"m_Duration")) = 0.01f + 0.4f * part(), As<float>(put(glow, u"m_Time")) = 0.5f * part() - 0.05f, As<int32_t>(put(glow, u"m_Phase")) = int32_t(Pick(2)), As<bool>(put(glow, u"m_Pulsate")) = Pick(2);
                            else
                                As<bool>(put(glow, u"m_Pickable")) = Pick(2), As<ScriptObject*>(put(glow, u"m_Instigator")) = Pick(2) ? any_of(u"SHGame.SHPawn") : nullptr;
                        }
                        const int32_t before = Native::Field<ScriptArray>(m_machine, *touched, u"m_Actors").count, meshes_before = Native::Field<ScriptArray>(m_machine, *touched, u"m_Meshes").count;
                        const ScriptArray& all = longer(*touched, u"m_Actors", before + int32_t(Pick(3)));
                        const ScriptArray& meshes = longer(*touched, u"m_Meshes", meshes_before + all.count - before);
                        for (int32_t k = 0; k < meshes.count; k++)
                        {
                            const Native::Members one = Native::InList(m_machine, *touched, u"m_Meshes", meshes, k);
                            if (k >= meshes_before)
                                one.Get<ScriptObject*>(u"m_Mesh") = any_of(u"Engine.StaticMeshComponent"), one.Get<int32_t>(u"m_RefCounter") = 1 + int32_t(Pick(2));
                            uint32_t mask = 0;
                            if (ScriptObject* mesh = one.Get<ScriptObject*>(u"m_Mesh"))
                            {
                                const ScriptArray& own = Native::Field<ScriptArray>(m_machine, *mesh, u"Materials");
                                for (int32_t n = 0; n < own.count; n++)
                                    if (reinterpret_cast<ScriptObject**>(own.data)[n] && Pick(2))
                                        mask |= 1u << n;
                            }
                            one.Get<int32_t>(u"m_Mask") = int32_t(mask);
                        }
                        for (int32_t k = 0, used = 0; k < all.count; k++)
                        {
                            const Native::Members one = Native::InList(m_machine, *touched, u"m_Actors", all, k);
                            if (k >= before)
                            {
                                one.Get<ScriptObject*>(u"m_Actor") = Pick(3) ? any_of(u"SHGame.EntityBase") : nullptr;
                                ScriptArray& own = one.Get<ScriptArray>(u"m_Components");
                                Native::ResizeArray(one.ElementOf(u"m_Components"), own, 1);
                                reinterpret_cast<int32_t*>(own.data)[0] = meshes_before + k - before;
                            }
                            if (ScriptObject* actor = one.Get<ScriptObject*>(u"m_Actor"); actor && Pick(4) == 0)
                                As<bool>(put(*m_machine.Use(actor), u"bDeleteMe")) = true;
                            if (used < int32_t(glows.size()) && Pick(3))
                                one.Get<ScriptObject*>(u"m_Effect") = glows[size_t(used++)];
                        }
                    }
                    if (way == kThoughts)
                        MixThoughts(o, put);
                    const auto way_to = [&](float most) { return Native::Vector{ most * (2.0f * part() - 1.0f), most * (2.0f * part() - 1.0f), Pick(2) ? 0.0f : most * (2.0f * part() - 1.0f) }; };
                    const auto turned = [&] { return Native::Rotator{ int32_t(Pick(65536)) - 32768, int32_t(Pick(65536)) - 32768, Pick(2) ? 0 : int32_t(Pick(65536)) }; };
                    if (ScriptObject* body = way == kPlayer ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"Pawn")) : nullptr)
                    {
                        As<Native::Vector>(put(*body, u"Velocity")) = Pick(6) ? way_to(Pick(2) ? 200.0f : 400.0f) : Native::Vector{};
                        As<Native::Vector>(put(*body, u"Location")).x += 10.0f * part();
                        As<int32_t>(put(*body, u"Health")) = int32_t(Pick(101)), As<uint8_t>(put(*body, u"Physics")) = 0;
                        static constexpr uint32_t kStates[] = { 26, 0, 2, 3, 15, 10, 32, 27, 1 };
                        uint32_t bits[2] = {};
                        if (Pick(2))
                        {
                            const uint32_t which = kStates[Pick(uint32_t(std::size(kStates)))];
                            bits[which < 32] |= 1u << (which & 31);
                        }
                        std::memcpy(put(*body, u"m_PawnState"), bits, sizeof(bits));
                        for (const char16_t* name : { u"InputMove", u"MoveVelocity" })
                            As<Native::Vector>(put(*body, name)) = Pick(4) ? Native::Vector{ 2.0f * part() - 1.0f, 2.0f * part() - 1.0f, 0 } : Native::Vector{};
                        As<Native::Rotator>(put(*body, u"ViewRotation")) = turned();
                        if (ScriptObject* input = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"PlayerInput")))
                            for (const char16_t* name : { u"aTurn", u"aLookUp", u"aForward", u"aStrafe", u"aBaseY", u"RawJoyUp", u"RawJoyRight", u"RawJoyLookRight", u"RawJoyLookUp" })
                                As<float>(put(*input, name)) = Pick(3) ? 2.0f * part() - 1.0f : 0.0f;
                        if (ScriptObject* camera = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"PlayerCamera")))
                        {
                            As<bool>(put(*camera, u"bViewRotationCut")) = Pick(2), As<Native::Rotator>(put(*camera, u"ViewRotationCut")) = turned();
                            if (Pick(4) == 0)
                                As<Native::Rotator>(put(*camera, u"Rotation")).roll = Pick(2) ? int32_t(Pick(8000)) - 4000 : int32_t(Pick(65536)) - 32768;
                            As<ScriptObject*>(put(*camera, u"CameraTarget")) = Pick(2) ? any_of(u"Engine.Actor") : nullptr;
                            const ScriptArray& modes = Native::Field<ScriptArray>(m_machine, *camera, u"CameraModes");
                            const ScriptArray& mixed = longer(*camera, u"CameraBlendList", 1 + int32_t(Pick(3)));
                            for (int32_t k = 0; k < mixed.count; k++)
                            {
                                const Native::Members one = Native::InList(m_machine, *camera, u"CameraBlendList", mixed, k);
                                ScriptObject* mode = m_machine.Use(reinterpret_cast<ScriptObject**>(modes.data)[Pick(uint32_t(modes.count))]);
                                one.Get<ScriptObject*>(u"CameraMode") = mode, one.Get<float>(u"Weight") = Pick(4) ? part() : 1.0f;
                                if (k == 0 || Pick(2))
                                    As<ScriptObject*>(put(*camera, u"ActiveCameraMode")) = mode;
                                As<Native::Rotator>(put(*mode, u"Rotation")) = turned();
                                if (Native::Steps::Is(m_machine, *mode, u"SHGame.CameraModeOrbit"))
                                {
                                    for (const char16_t* name : { u"bAllowInputRotation", u"bAllowInputRotationInStand", u"bDoNotRotateWhenOppositeMove" })
                                        As<bool>(put(*mode, name)) = Pick(4) != 0 ? name[6] != u'R' || Pick(2) : false;
                                    for (const char16_t* name : { u"InputRotationSpeed", u"AllowInputRotationDelay" })
                                        As<float>(put(*mode, name)) = Pick(3) ? part() : 0.0f;
                                    if (Pick(3) == 0)
                                        As<float>(put(*mode, u"InputRotationSpeedTime")) = 0.1f * part();
                                }
                                for (const char16_t* name : { u"LocalRotation", u"CameraRotation" })
                                    if (Native::Steps::Is(m_machine, *mode, u"SHGame.CameraModeDoorExt") || (name[0] == u'L' && (Native::Steps::Is(m_machine, *mode, u"SHGame.CameraModePushObject") || Native::Steps::Is(m_machine, *mode, u"SHGame.CameraModeTrajectory"))))
                                        As<Native::Rotator>(put(*mode, name)) = { int32_t(Pick(30000)) - 15000, int32_t(Pick(30000)) - 15000, 0 };
                                if (Native::Steps::Is(m_machine, *mode, u"SHGame.CameraModePushObject"))
                                    As<float>(put(*mode, u"LocalRotationZeroTimer")) = Pick(2) ? 0.0f : 0.1f * part();
                                if (Native::Steps::Is(m_machine, *mode, u"SHGame.CameraModeCombat"))
                                    As<bool>(put(*mode, u"bEnableFinishAttackFOV")) = Pick(4) == 0;
                            }
                        }
                        if (ScriptObject* camera = Pick(3) == 0 ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"PlayerCamera")) : nullptr)
                            if (ScriptObject* eye = any_of(u"SHGame.SHCameraActor")) // a level's camera that the sticks turn
                            {
                                const Native::Members one = Native::InList(m_machine, *camera, u"CameraActors", longer(*camera, u"CameraActors", 1), 0);
                                one.Get<ScriptObject*>(u"CameraActor") = eye, one.Get<float>(u"Weight") = part(), one.Get<bool>(u"bCinematicMode") = Pick(3) == 0;
                                one.Get<float>(u"TargetWeight") = Pick(2) ? 1.0f : 0.0f;
                                As<bool>(put(*eye, u"bRotationControlledByPlayerCamera")) = Pick(5) != 0, As<bool>(put(*eye, u"bHardAttach")) = Pick(2);
                                for (const char16_t* name : { u"LocalRotation", u"ControlledActorRotation", u"Rotation", u"RelativeRotation" })
                                    As<Native::Rotator>(put(*eye, name)) = turned();
                                for (const char16_t* name : { u"AngleUpLimit", u"AngleRightLimit", u"ControlledActorAngleUpLimit", u"ControlledActorAngleRightLimit" })
                                    As<float>(put(*eye, name)) = 180.0f * part();
                                for (const char16_t* name : { u"AngleDownLimit", u"AngleLeftLimit", u"ControlledActorAngleDownLimit", u"ControlledActorAngleLeftLimit" })
                                    As<float>(put(*eye, name)) = -180.0f * part();
                                As<ScriptObject*>(put(*eye, u"Base")) = Pick(2) ? any_of(u"Engine.StaticMeshActor") : nullptr;
                                ScriptObject* const led = Pick(2) ? any_of(u"Engine.InterpActor") : nullptr;
                                As<ScriptObject*>(put(*eye, u"ControlledActor")) = led, As<bool>(put(*eye, u"bAttachCameraToControlledActor")) = led && Pick(2);
                                As<Native::Vector>(put(*eye, u"LocalOffsetToControlledActor")) = way_to(100.0f);
                                for (const char16_t* name : { u"AudioComponent_TurnLeft", u"AudioComponent_TurnRight", u"AudioComponent_TurnUp", u"AudioComponent_TurnDown" })
                                    if (ScriptObject* sound = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *eye, name)))
                                    {
                                        As<bool>(put(*sound, u"bWasPlaying")) = Pick(2), As<bool>(put(*sound, u"bFinished")) = Pick(5) == 0, As<float>(put(*sound, u"PlaybackTime")) = 9.0f * part();
                                        if (Pick(3) == 0)
                                            As<float>(put(*sound, u"FadeOutStopTime")) = 9.0f * part();
                                        ++m_turning_sounds;
                                    }
                                ++m_level_cameras;
                            }
                        As<ScriptObject*>(put(o, u"m_BrainWrapper")) = nullptr;
                        As<bool>(put(o, u"bCinematicMode")) = Pick(8) == 0, As<uint8_t>(put(o, u"bRun")) = uint8_t(Pick(4) == 0);
                        As<float>(put(o, u"SightCounter")) = 0.3f * part() - 0.1f;
                        const ScriptArray& scares = longer(o, u"ScareImpulses", int32_t(Pick(5)));
                        for (int32_t k = 0; k < scares.count; k++)
                        {
                            const Native::Members one = Native::InList(m_machine, o, u"ScareImpulses", scares, k);
                            one.Get<float>(u"Value") = part(), one.Get<float>(u"DecayTime") = part(), one.Get<float>(u"Time2Go") = Pick(4) ? 2.0f * part() : seconds;
                        }
                        for (const char16_t* name : { u"ScareMinLevel", u"TargetScareMinLevel", u"ScareMinLevelTime2Go", u"ScareMaxLevel", u"TargetScareMaxLevel", u"ScareMaxLevelTime2Go" })
                            if (Pick(2))
                                As<float>(put(o, name)) = Pick(4) ? part() : 1.5f * part() - 0.2f;
                        for (const char16_t* name : { u"TargetViewRotation", u"BlendedTargetViewRotation" })
                            As<Native::Rotator>(put(o, name)) = turned();
                        if (Pick(2))
                        {
                            Native::Rotator& now = As<Native::Rotator>(put(o, u"BlendedTargetViewRotation"));
                            now = As<Native::Rotator>(puts[puts.size() - 2].value->data); // near where it goes
                            for (int32_t* angle : { &now.pitch, &now.yaw, &now.roll })
                                *angle = (*angle + int32_t(Pick(6000)) - 3000) & 0xFFFF;
                        }
                        if (ScriptObject* other = m_world.Find(u"SHGame.Default__SHPawn"); other && Pick(2))
                            As<ScriptObject*>(put(o, u"ViewTarget")) = m_machine.Use(other), As<bool>(put(*other, u"bSimulateGravity")) = Pick(2);
                        if (ScriptObject* all = Native::Statistics(m_machine, m_engine))
                        {
                            As<bool>(put(*all, u"bSuspended")) = Pick(8) == 0;
                            const ScriptArray& values = As<ScriptArray>(put(*all, u"Values"));
                            for (int32_t k = 0; k < values.count; k++)
                            {
                                const Native::Members one = Native::InList(m_machine, *all, u"Values", values, k);
                                one.Get<uint8_t>(u"Type") = uint8_t(Pick(3)), one.Get<int32_t>(u"Int") = int32_t(Pick(1000)), one.Get<float>(u"Float") = 1000.0f * part();
                            }
                        }
                        ScriptObject& game = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *Native::Steps::WorldInfo(m_engine), u"Game"));
                        if (ScriptObject* worlds = m_machine.Use(Native::Field<ScriptObject*>(m_machine, game, u"WorldState")))
                            Native::Members(m_machine, Native::Inside(m_machine, *worlds, u"WorldType").Type(), put(*worlds, u"WorldType")).Get<uint8_t>(u"Current") = uint8_t(Pick(5) ? Pick(2) : 2);
                        ScriptObject* const view = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_engine.engine, u"GameViewport"));
                        ScriptObject* const bag = m_machine.Use(Native::Field<ScriptObject*>(m_machine, game, u"Inventory"));
                        if (ScriptObject* screens = view ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *view, u"GuiManager")) : nullptr; screens && bag)
                        {
                            ScriptObject* const screen = Native::Field<ScriptObject*>(m_machine, *bag, u"ScreenTemplate");
                            const ScriptArray& open = longer(*screens, u"Screens", int32_t(Pick(3)));
                            for (int32_t k = 0; k < open.count; k++)
                                Native::InList(m_machine, *screens, u"Screens", open, k).Get<Native::ScriptName>(u"Identifier") = m_machine.NameFrom(screen && Pick(2) ? m_machine.NameOf(screen) : u"SHGame");
                        }
                    }
                    Native::Vector steps[6]{};
                    ScriptObject* const legs = way == kMoves ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"Mesh")) : nullptr;
                    if (legs)
                        MixMoves(o, *legs, steps, put);
                    if (way == kBody)
                    {
                        As<uint8_t>(put(o, u"Physics")) = 0, As<bool>(put(o, u"m_DoNotTick")) = Pick(12) == 0;
                        As<Native::Rotator>(put(o, u"Rotation")) = turned();
                        if (ScriptObject* attached = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"SocketDataInstances")))
                            longer(*attached, u"Instances", 0); // some that no script knows
                        if (ScriptObject* shower = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"ShowerEffect")))
                            As<float>(put(*shower, u"WaterIntensity")) = part() * (Pick(3) ? 0.6f : 1.0f);
                        if (ScriptObject* water = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"WaterEffect")))
                            for (const char16_t* name : { u"WaterBlendStrength", u"WaterBlendStrength2" })
                                As<float>(put(*water, name)) = part() * (Pick(3) ? 0.3f : 1.0f);
                        As<bool>(put(o, u"m_WasWet")) = Pick(2);
                        if (ScriptObject* manager = m_engine.foot_steps)
                        {
                            const ScriptArray& records = longer(*manager, u"m_FootStepRecords", int32_t(Pick(4)));
                            for (int32_t k = 0; k < records.count; k++)
                            {
                                const Native::Members one = Native::InList(m_machine, *manager, u"m_FootStepRecords", records, k);
                                one.Get<ScriptObject*>(u"m_Mesh") = Pick(2) ? Native::Field<ScriptObject*>(m_machine, o, u"Mesh") : any_of(u"Engine.SkeletalMeshComponent");
                                one.Get<int32_t>(u"m_Flags") = int32_t(Pick(4));
                            }
                            const ScriptArray& wet = longer(*manager, u"m_WetPawns", int32_t(Pick(4)));
                            for (int32_t k = 0; k < wet.count; k++)
                                reinterpret_cast<ScriptObject**>(wet.data)[k] = Pick(2) ? &o : nullptr;
                        }
                        for (const char16_t* name : { u"WaterHeight", u"WaterHeight2", u"WaterBlendStrength", u"WaterBlendStrength2" })
                            if (ScriptObject* water = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"WaterEffect")); water && Pick(3) == 0)
                                As<float>(put(*water, name)) = Pick(3) ? part() : 0.0f;
                        const int32_t health = int32_t(Pick(101));
                        As<int32_t>(put(o, u"Health")) = health;
                        if (ScriptObject* wounds = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"m_HitEffect")))
                            As<float>(put(*wounds, u"LastPlayersHealth")) = float(health), As<bool>(put(*wounds, u"DataInitialized")) = false, As<bool>(put(*wounds, u"bRenderHalfFrameRateSwitch")) = Pick(2);
                        if (ScriptObject* heart = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"HeartBeatEffect")))
                        {
                            for (const char16_t* name : { u"bDisabled", u"bPlaySound", u"bNormalActive", u"bShockActive", u"bFadeOut", u"bForceHeartBeat", u"ShockCheckStarted" })
                                As<bool>(put(*heart, name)) = Pick(name[1] == u'D' || name[1] == u'F' ? 4 : 2) == 1;
                            As<int32_t>(put(*heart, u"PawnHealth")) = int32_t(Pick(101)), As<int32_t>(put(*heart, u"ShockDamage")) = int32_t(Pick(60));
                            for (const char16_t* name : { u"CurrentInterval", u"CurrentVolume", u"CurrentShockDuration", u"FadeOutTime" })
                                As<float>(put(*heart, name)) = Pick(3) ? 0.5f * part() : 0.0f;
                            As<float>(put(*heart, u"ShockAccumTime")) = 5.0f * part();
                        }
                        As<bool>(put(o, u"bKilledByShadeMass")) = Pick(4) == 0, As<bool>(put(o, u"ChaseState")) = Pick(4) == 0;
                        As<float>(put(o, u"ChaseDistanceRatio")) = Pick(3) ? part() : 0.0f;
                        for (const char16_t* name : { u"m_Stamina", u"m_CombatStamina" })
                            As<float>(put(o, name)) = 100.0f * part();
                        As<Native::Vector>(put(o, u"Velocity")) = Pick(3) ? way_to(400.0f) : Native::Vector{};
                        As<float>(put(o, u"m_BlockedSlowdownTimer")) = Pick(2) ? 0.0f : 0.5f * part(), As<float>(put(o, u"m_BlockedSlowdownRecoveryTime")) = part();
                        if (ScriptObject* mesh = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"Mesh")))
                            As<float>(put(*mesh, u"AnimRateScale")) = Pick(3) ? part() : 1.0f, As<bool>(put(*mesh, u"CastShadow")) = Pick(2);
                        if (ScriptObject* light = m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"LightEnvironment")))
                            As<bool>(put(*light, u"bCastShadows")) = Pick(2);
                        As<float>(put(o, u"ZShadowFadingDistance")) = 100.0f * part() - 50.0f, As<bool>(put(o, u"DefaultShadowCastSettings")) = Pick(3);
                        As<float>(put(o, u"BreathTime")) = Pick(2) ? 0.0f : 0.3f * part();
                        if (Pick(8) == 0)
                            As<Native::Vector>(put(o, u"Location")).z += 3000.0f;
                    }
                    ScriptObject* const seeker = way == kReach ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"m_Pawn")) : nullptr;
                    ScriptObject* const eyes = seeker ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *seeker, u"Controller")), u"PlayerCamera")) : nullptr;
                    Native::Vector stands[6];
                    Native::Rotator looks[6]{};
                    uint32_t fights[6]{};
                    if (seeker)
                        MixReach(o, *seeker, stands, looks, fights, put, longer);
                    if (way == kEnd && m_engine.entities)
                    {
                        const ScriptArray& people = Native::Field<ScriptArray>(m_machine, *m_engine.entities, u"m_Pawns");
                        for (int32_t k = 0; k < people.count; k++)
                        {
                            ScriptObject* const body = m_machine.Use(reinterpret_cast<ScriptObject**>(people.data)[k]);
                            ScriptObject* const model = body && is(*body, u"SHGame.SHPawn") ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *body, u"m_DmgModel")) : nullptr;
                            if (!model)
                                continue;
                            ScriptObject& mesh = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *model, u"m_SkelMesh"));
                            if (Pick(2))
                                As<float>(put(mesh, u"Scale")) = 0.5f + part();
                            if (Pick(2))
                                As<float>(put(*body, u"DrawScale")) = 0.5f + part();
                            if (Pick(6) == 0)
                                As<Native::Vector>(put(mesh, u"Scale3D")) = { 1.0f, Pick(2) ? 1.0f : 1.2f, 1.1f };
                            if (Pick(6) == 0)
                                As<Native::Vector>(put(*body, u"DrawScale3D")) = { 1.0f, Pick(2) ? 1.0f : 1.2f, 1.1f };
                            for (float (&row)[4] : As<float[4][4]>(put(mesh, u"LocalToWorld")))
                                for (float& x : row)
                                    x += Pick(3) ? 0.0f : 0.2f * part() - 0.1f;
                            const ScriptArray& hits = As<ScriptArray>(put(*model, u"m_Data"));
                            for (int32_t n = 0; n < hits.count; n++)
                            {
                                const Native::Members one = Native::InList(m_machine, *model, u"m_Data", hits, n);
                                one.Get<bool>(u"m_Valid") = Pick(2);
                                if (Pick(3) == 0)
                                    one.Get<int32_t>(u"m_BoneIndex") = int32_t(Pick(60)) - 1;
                            }
                        }
                    }
                    // What the original keeps in SHMapVolumeInfo.Components (at 76 of 136 bytes): its pairs of 28 bytes, how many
                    using Contents = decltype(m_engine.map_contents);
                    const auto contents = [&] {
                        Contents all;
                        ScriptObject* maps = way == kGame ? Native::Field<ScriptObject*>(m_machine, o, u"MapWorker") : nullptr;
                        if (!maps)
                            return all;
                        const uint32_t areas = m_to_guest.at(maps) + Guest(*maps->type->by_name.at({ m_world.Names().Index(u"Volumes"), 0 })).offset;
                        for (uint32_t k = 0; k < Read32(areas + 4); k++)
                        {
                            const uint32_t area = Read32(areas) + 136 * k;
                            const auto number = [](uint32_t from) { return Native::EngineState::MapNumber{ int32_t(Read32(from)), int32_t(Read32(from + 4)), int32_t(Read32(from + 8)), int32_t(Read32(from + 12)) }; };
                            auto& pairs = all[number(area)];
                            for (uint32_t n = 0; n < Read32(area + 80); n++)
                                pairs.push_back({ number(Read32(area + 76) + 28 * n), int32_t(Read32(Read32(area + 76) + 28 * n + 16)) });
                        }
                        return all;
                    };
                    const auto native = [&] {
                        m_engine.map_contents = contents(), m_engine.followed = nullptr;
                        for (auto& [area, pairs] : m_engine.map_contents)
                            for (auto& [mark, shown] : pairs)
                                shown = mark[0] >> 3 & 1;
                        PutNatively(puts);
                        if (!map_flags.empty())
                        {
                            const Native::Members areas = Native::Inside(m_machine, *Native::Field<ScriptObject*>(m_machine, o, u"MapWorker"), u"Volumes");
                            for (size_t k = 0; k < map_flags.size(); k++)
                            {
                                const Native::Members area = areas.InList(u"Infos", int32_t(k));
                                area.Get<bool>(u"bIsExplored") = map_flags[k] & 1, area.Get<uint8_t>(u"ExploreType") = map_flags[k] >> 1 & 1, area.Get<bool>(u"bIsLoaded") = map_flags[k] >> 2 & 1;
                            }
                            Native::Inside(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, u"WorldState")), u"WorldType").Get<uint8_t>(u"Current") = other_world;
                        }
                        m_engine.map_time = map_time, m_engine.healing = healing, m_engine.input_checked = input_checked;
                        for (uint32_t k = 0; k < times; k++)
                        {
                            if (squeak)
                            {
                                Native::Field<float>(m_machine, *squeak, u"DesiredSpeed") = speeds[k];
                                if (states[k] != 255)
                                    Native::Field<uint8_t>(m_machine, *squeak, u"DesiredState") = states[k];
                            }
                            if (way == kUltraviolet)
                                Native::Field<float>(m_machine, o, u"UVLightIntensity") = light[k], Native::Field<float>(m_machine, o, u"UVLightVisibility") = visible[k];
                            if (seeker)
                            {
                                Native::Field<Native::Vector>(m_machine, *seeker, u"Location") = stands[k], Native::Field<Native::Rotator>(m_machine, *seeker, u"Rotation") = looks[k];
                                Native::Inside(m_machine, *eyes, u"CameraCache").Inside(u"POV").Get<Native::Rotator>(u"Rotation") = looks[k];
                                Native::Field<std::array<uint32_t, 2>>(m_machine, *seeker, u"m_PawnState") = { 0, fights[k] };
                            }
                            if (legs)
                            {
                                Native::Field<Native::BoneAtom>(m_machine, *legs, u"RootMotionDelta").place = steps[k];
                                Native::PerformPhysics(m_machine, m_engine, o, seconds);
                            }
                            else if (way == kThoughts)
                                Native::Think(m_machine, m_engine, o);
                            else if (way == kReach)
                                Native::UpdateReach(m_machine, m_engine, o);
                            else
                                Native::TickActor(m_machine, m_engine, o, seconds);
                        }
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        if (!map_flags.empty())
                        {
                            const uint32_t areas = Read32(offset(*Native::Field<ScriptObject*>(m_machine, o, u"MapWorker"), u"Volumes"));
                            for (uint32_t k = 0; k < map_flags.size(); k++)
                            {
                                const uint32_t area = areas + 136 * k, pairs = Read32(area + 76);
                                Write32(area + 16, (map_flags[k] & 4) << 29 | (map_flags[k] & 1) << 30);
                                GuestMemory::Base()[area + 64] = uint8_t(map_flags[k] >> 1 & 1);
                                for (uint32_t n = 0; n < Read32(area + 80); n++)
                                    Write32(pairs + 28 * n + 16, Read32(pairs + 28 * n) >> 3 & 1);
                            }
                            GuestMemory::Base()[offset(*Native::Field<ScriptObject*>(m_machine, o, u"WorldState"), u"WorldType")] = other_world;
                        }
                        Write32(kMapTime, std::bit_cast<uint32_t>(map_time)), Write32(kMapTime + 4, 1);
                        Write32(kHealing, std::bit_cast<uint32_t>(healing)), Write32(kInputChecked, std::bit_cast<uint32_t>(input_checked));
                        uint32_t failed = 0;
                        for (uint32_t k = 0; k < times && !failed; k++)
                        {
                            if (squeak)
                            {
                                Write32(offset(*squeak, u"DesiredSpeed"), std::bit_cast<uint32_t>(speeds[k]));
                                if (states[k] != 255)
                                    *(GuestMemory::Base() + offset(*squeak, u"DesiredState")) = states[k];
                            }
                            if (way == kUltraviolet)
                                Write32(offset(o, u"UVLightIntensity"), std::bit_cast<uint32_t>(light[k])), Write32(offset(o, u"UVLightVisibility"), std::bit_cast<uint32_t>(visible[k]));
                            if (seeker)
                            {
                                const uint32_t state = offset(*seeker, u"m_PawnState"), view = offset(*eyes, u"CameraCache") + 4 + 12; // when, and from where
                                for (uint32_t n = 0; n < 3; n++)
                                {
                                    Write32(offset(*seeker, u"Location") + 4 * n, std::bit_cast<uint32_t>((&stands[k].x)[n]));
                                    Write32(offset(*seeker, u"Rotation") + 4 * n, uint32_t((&looks[k].pitch)[n])), Write32(view + 4 * n, uint32_t((&looks[k].pitch)[n]));
                                }
                                Write32(state, 0), Write32(state + 4, fights[k]);
                            }
                            for (uint32_t n = 0; legs && n < 3; n++)
                                Write32(offset(*legs, u"RootMotionDelta") + 16 + 4 * n, std::bit_cast<uint32_t>((&steps[k].x)[n]));
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = at, ctx.f1.f64 = double(seconds), ctx.r5.u64 = 2;
                            failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), legs ? Read32(Read32(at) + 496) : way == kReach ? 0x82B12EC8 : way == kThoughts ? 0x82CDA580 : Read32(Read32(at) + 380)));
                        }
                        return failed;
                    };
                    std::string why;
                    const int outcome = Both(kNames[way], std::to_string(times) + " times, round " + std::to_string(round), o, round, why, native, original, [&](const auto&, const auto& differ) {
                        if (const float now = std::bit_cast<float>(Read32(kMapTime)); way == kGame && now != *m_engine.map_time)
                            differ("since the map was up to date", std::to_string(now), std::to_string(*m_engine.map_time));
                        if (const float now = std::bit_cast<float>(Read32(kHealing)); now != m_engine.healing)
                            differ("since the player got health back", std::to_string(now), std::to_string(m_engine.healing));
                        if (const float now = std::bit_cast<float>(Read32(kInputChecked)); now != m_engine.input_checked)
                            differ("since the inputs asked for the build", std::to_string(now), std::to_string(m_engine.input_checked));
                        const Contents expected = contents();
                        for (const auto& [area, pairs] : expected)
                        {
                            const auto& mine = m_engine.map_contents[area];
                            g_map_pairs += pairs.size(), g_map_shown += std::ranges::count(pairs, 1, [](const auto& one) { return one.second; });
                            const auto text = [](const auto& all) {
                                std::string s = std::to_string(all.size()) + ":";
                                for (const auto& [mark, shown] : all)
                                    s += " " + std::to_string(uint32_t(mark[0])) + "=" + std::to_string(shown);
                                return s;
                            };
                            // One that the original gave up on: not an error if only such ones are more
                            auto found = mine;
                            ScriptObject* const maps = Native::Field<ScriptObject*>(m_machine, o, u"MapWorker");
                            const Native::Members areas = Native::Inside(m_machine, *maps, u"Volumes"), marks = Native::Inside(m_machine, *maps, u"Components");
                            const size_t missed = mine == pairs ? 0 : std::erase_if(found, [&](const auto& one) {
                                if (std::ranges::find(pairs, one) != pairs.end())
                                    return false;
                                const ScriptArray& known = areas.Get<ScriptArray>(u"Registered");
                                for (int32_t n = 0; n < marks.Get<ScriptArray>(u"Infos").count; n++)
                                    for (int32_t j = 0; j < known.count; j++)
                                    {
                                        const Native::Members entry = marks.InList(u"Infos", n);
                                        ScriptObject* const there = reinterpret_cast<ScriptObject**>(known.data)[j];
                                        if (entry.Get<Native::EngineState::MapNumber>(u"ComponentID") != one.first || !there || Native::Field<Native::EngineState::MapNumber>(m_machine, *m_machine.Use(there), u"VolumeID") != area)
                                            continue;
                                        const Native::Vector& at = entry.Get<Native::Vector>(u"Location");
                                        return entry.Get<uint8_t>(u"DisplayIn") != 0 && Native::IsInside(m_machine, *there, at) && !OriginalIsInside(m_to_guest.at(there), at);
                                    }
                                return false;
                            });
                            g_map_missed += missed;
                            if (found != pairs)
                                differ("the marks in an area of the map", text(pairs), text(mine));
                        }
                    });
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            }
            if (m_only.size() <= 6 || std::string("the areas of the map").find(m_only.substr(6)) != std::string::npos)
                RunMapAreas(functions, compared, untested, wrong, runs, abandoned, missing);
            for (size_t i = 0; i < kWays; i++)
                Report(kNames[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // The turn of an actor's components, and whole frames with only a few actors: all five groups and what follows them, without
        // the solid bodies, the player's view and the rest of 8260B890.
        std::optional<std::pair<uint32_t, uint32_t>> m_drawn; // how the renderer showed the mesh, when that is made up

        bool ForNotes() const { return m_only.ends_with("=Note") || ForAttacks() || m_only.ends_with("=Hands") || Acts(); }
        bool Acts() const { return m_only.ends_with("=Act"); } // what somebody does with things, without the notes of an animation
        bool ForAttacks() const { return m_only.ends_with("=Throw") || Shots() || ForBlows(); }
        bool Shots() const { return m_only.ends_with("=Shot"); }
        bool ForBlows() const { return m_only.ends_with("=Blow") || Hits(); }
        bool Hits() const { return m_only.ends_with("=Hit") || Breaks(); } // a blow that goes on
        bool Breaks() const { return m_only.ends_with("=Break"); }       // and mostly breaks the weapon
        // Makes up what is in somebody's hands and bag, and for an action that does something with it, what
        void FillHands(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, ScriptObject& hands, ScriptObject& action)
        {
            ScriptObject* const bag = Native::Field<ScriptObject*>(m_machine, hands, u"m_InvManager");
            if (!bag)
                return;
            const auto is = [&](const char16_t* cls) { return m_program.IsA(action.type->id, m_program.Find(cls)); };
            const auto any_of = [&](const char16_t* cls) -> ScriptObject* {
                const auto& some = m_live[m_program.Find(cls)];
                return some.empty() ? nullptr : m_machine.Use(some[Pick(uint32_t(some.size()))]);
            };
            const auto inside = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, Native::Inside(m_machine, o, name).Type(), put(o, name)); };
            const auto is_a = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            std::vector<ScriptObject*> items;
            for (ScriptObject* one : m_live[m_program.Find(u"SHGame.SHInventory_Weapon")])
                if (one->type->id == m_program.Find(u"SHGame.SHInventory_Weapon") && std::find(items.begin(), items.end(), one) == items.end() && m_machine.Use(one)->path.find(u"Default__") == std::u16string::npos)
                    items.push_back(m_machine.Use(one));
            std::vector<ScriptObject*> weapons = items;
            if (ScriptObject* const some = m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(u"SHGame.SHInventory_Ammo")))); some && m_to_guest.contains(some))
            {
                As<ScriptObject*>(put(*some, u"m_Definition")) = any_of(u"SHGame.SHInventoryDef"), As<ScriptObject*>(put(*some, u"m_AmmoDef")) = any_of(u"SHGame.SHInventoryDef_Ammo");
                items.push_back(some);
            }
            for (ScriptObject* item : items)
            {
                if (item != items.back() && Pick(4))
                    As<ScriptObject*>(put(*item, u"m_Definition")) = any_of(u"SHGame.SHInventoryDef"), As<ScriptObject*>(put(*item, u"m_WeaponSpec")) = any_of(u"SHGame.SHInventoryDef_WeaponSpec");
                As<int32_t>(put(*item, u"m_Amount")) = int32_t(1 + Pick(4)), As<int32_t>(put(*item, u"m_Flags")) = Pick(6) ? 8 : 0, As<int32_t>(put(*item, u"m_AttachPointIndex")) = -1;
                As<bool>(put(*item, u"m_InHolster")) = Pick(2);
                if (item == items.back())
                    continue;
                As<float>(put(*item, u"m_Durability")) = 10.0f * float(Pick(9)), As<int32_t>(put(*item, u"m_Ammo")) = int32_t(Pick(7));
                if (Pick(6) == 0)
                    As<ScriptObject*>(put(*item, u"m_Mesh")) = nullptr;
                else if (ScriptObject* const mesh = Pick(2) ? Native::Field<ScriptObject*>(m_machine, *item, u"m_Mesh") : nullptr)
                {
                    std::vector<ScriptObject*> shapes; // of other weapons, whose form is not known yet
                    for (ScriptObject* data : m_live[m_program.Find(u"SHGame.SocketData_WeaponDamageModel")])
                        if (ScriptObject* const socket = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(data), u"Outer")); socket)
                            if (ScriptObject* const shape = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *socket, u"Outer")); shape && is_a(*shape, u"Engine.SkeletalMesh"))
                                shapes.push_back(shape);
                    if (!shapes.empty())
                        As<ScriptObject*>(put(*m_machine.Use(mesh), u"SkeletalMesh")) = shapes[Pick(uint32_t(shapes.size()))];
                    if (ScriptObject* const cache = m_engine.blows; cache && Pick(3) == 0)
                        As<int32_t>(put(*cache, u"m_OptimalCachedWeapons")) = int32_t(Pick(2));
                }
                if (ScriptObject* const spec = Native::Field<ScriptObject*>(m_machine, *item, u"m_WeaponSpec"))
                {
                    inside(*spec, u"m_40Destruction").Inside(u"m_BrokenVersion").Get<ScriptObject*>(u"m_Definition") = Pick(3) ? any_of(u"SHGame.SHInventoryDef") : nullptr;
                    inside(*spec, u"m_30Melee").Get<bool>(u"m_Stuck") = Pick(2), inside(*spec, u"m_30Fire").Get<uint8_t>(u"m_GunType") = uint8_t(Pick(3));
                }
            }
            if (Acts())
                for (const char16_t* cls : { u"SHGame.SHInventory_Medikit", u"SHGame.SHInventory_Puzzle" })
                    if (ScriptObject* const some = m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(cls)))); some && m_to_guest.contains(some))
                    {
                        As<ScriptObject*>(put(*some, u"m_Definition")) = any_of(u"SHGame.SHInventoryDef"), As<ScriptObject*>(put(*some, u"m_Owner")) = Pick(8) ? Native::Field<ScriptObject*>(m_machine, hands, u"m_Pawn") : nullptr;
                        As<int32_t>(put(*some, u"m_Amount")) = int32_t(1 + Pick(4)), As<int32_t>(put(*some, u"m_Flags")) = Pick(3) ? 8 : 0, As<int32_t>(put(*some, u"m_AttachPointIndex")) = -1;
                        if (is_a(*some, u"SHGame.SHInventory_Medikit"))
                        {
                            ScriptObject* const kit = any_of(u"SHGame.SHInventoryDef_Medikit");
                            As<ScriptObject*>(put(*some, u"m_MedikitDef")) = kit;
                            if (kit && Pick(3) == 0)
                                As<ScriptObject*>(put(*kit, u"m_Sound")) = nullptr;
                        }
                        items.push_back(some);
                    }
            for (ScriptObject* item : items) // which there are only a few of, and where they are worn
                if (ScriptObject* const kind = As<ScriptObject*>(put(*item, u"m_Definition")))
                {
                    const Native::Members data = inside(*kind, u"m_Data");
                    data.Get<int32_t>(u"m_MaxAmount") = Pick(3) ? int32_t(1 + Pick(12)) : 0;
                    data.Get<Native::ScriptName>(u"m_LinkSocket") = m_machine.NameFrom(std::initializer_list<const char16_t*>{ u"None", u"Pistol", u"Shotgun", u"Flashlight", u"Jaw" }.begin()[Pick(5)]);
                }

            // The bag, and what of it is in which hand
            std::vector<ScriptObject*> mixed = items;
            for (size_t i = mixed.size(); i > 1; i--)
                std::swap(mixed[i - 1], mixed[Pick(uint32_t(i))]);
            const int32_t count = int32_t(Pick(uint32_t(mixed.size()) + 1));
            put(*bag, u"m_Slots");
            ScriptArray& slots = As<ScriptArray>(put(*bag, u"m_Slots"));
            const ObjectVariable& slot = Native::ElementOf(m_machine, *bag, u"m_Slots");
            Native::ResizeArray(slot, slots, 0), Native::ResizeArray(slot, slots, count);
            for (int32_t i = 0; i < count; i++)
            {
                const Native::Members one(m_machine, *slot.structure, slots.data + size_t(i) * slot.element_size);
                one.Get<ScriptObject*>(u"m_Item") = mixed[size_t(i)], one.Get<int32_t>(u"m_Amount") = int32_t(1 + Pick(6));
            }
            As<ScriptObject*>(put(*bag, u"m_Hidden")) = Pick(3) || !count ? nullptr : mixed[Pick(uint32_t(count))];
            As<bool>(put(*bag, u"m_InformController")) = true, As<bool>(put(*bag, u"m_Sorted")) = Pick(2), As<bool>(put(hands, u"m_Blocking")) = Pick(4) == 0;
            const ScriptArray& points = As<ScriptArray>(put(hands, u"m_AttachPoints"));
            for (int32_t k = 0; k < points.count; k++)
            {
                const Native::Members point = Native::InList(m_machine, hands, u"m_AttachPoints", points, k);
                ScriptObject* const item = k < 2 && k < count && Pick(4) ? mixed[size_t(k)] : nullptr;
                ScriptObject* const weapon = item && std::find(weapons.begin(), weapons.end(), item) != weapons.end() ? item : nullptr;
                point.Get<ScriptObject*>(u"m_Item") = item, point.Get<ScriptObject*>(u"m_Weapon") = weapon, point.Get<int32_t>(u"m_Flags") = int32_t(Pick(8));
                if (item)
                    As<int32_t>(put(*item, u"m_AttachPointIndex")) = k, As<bool>(put(*item, u"m_InHolster")) = false;
                if (ScriptObject* const blow = point.Get<ScriptObject*>(u"m_AttackM"))
                {
                    As<ScriptObject*>(put(*blow, u"m_AttackAction")) = nullptr, As<ScriptObject*>(put(*blow, u"m_Weapon")) = weapon;
                    if (ScriptObject* const model = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *blow, u"m_DmgModel")))
                        As<bool>(put(*model, u"m_AddSpecSeg")) = Pick(4) == 0, As<bool>(put(*model, u"m_DbgDrawTrails")) = Pick(2);
                }
            }

            // What happens with it
            for (const char16_t* flag : { u"m_KeepInHand", u"m_Unequip", u"m_Hide", u"m_AllAtOnce" })
                if (action.type->by_name.contains({ m_world.Names().Index(flag), 0 }))
                    As<bool>(put(action, flag)) = Pick(2);
            if (action.type->by_name.contains({ m_world.Names().Index(u"m_AttachIndex"), 0 }))
                As<int32_t>(put(action, u"m_AttachIndex")) = int32_t(Pick(5) ? Pick(2) : Pick(4));
            if (is(u"SHGame.PawnActionReload"))
                As<int32_t>(put(action, u"m_AmmoAmout")) = int32_t(Pick(7));
            if (is(u"SHGame.PawnActionPickUp")) // mostly something that is not in the bag yet
                As<ScriptObject*>(put(action, u"m_Item")) = Pick(6) || !count ? mixed[size_t(count) < mixed.size() ? size_t(count) : 0] : mixed[Pick(uint32_t(count))];
            if (is(u"SHGame.PawnActionPickUp") && !m_uses.empty()) // out of the level: a pickup, a place for them, or anything else
            {
                ScriptObject& use = *m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]);
                As<ScriptObject*>(put(action, u"m_Desc")) = &use;
                As<ScriptObject*>(put(use, u"m_Instigator")) = Native::Field<ScriptObject*>(m_machine, hands, u"m_Pawn");
                ScriptObject* target = nullptr;
                const auto lying = [&](const char16_t* cls) {
                    for (ScriptObject* one : m_live[m_program.Find(cls)])
                        if (!m_world.IsClassDefault(*one))
                            target = m_machine.Use(one);
                };
                ScriptObject* const place = any_of(u"SHGame.SHPickupFactory");
                if (Pick(3))
                    lying(u"SHGame.SHPickup");
                if (target)
                {
                    if (Pick(3))
                        As<ScriptObject*>(put(*target, u"m_Item")) = As<ScriptObject*>(put(action, u"m_Item"));
                    As<ScriptObject*>(put(*target, u"m_Creater")) = Pick(2) ? place : nullptr;
                }
                else
                    target = Pick(6) ? place : Native::Field<ScriptObject*>(m_machine, hands, u"m_Pawn");
                As<ScriptObject*>(put(use, u"m_Target")) = target;
                if (place)
                    As<float>(put(*place, u"m_SpawnTime")) = std::initializer_list<float>{ 0.0f, 2.5f, -1.0f }.begin()[Pick(3)], As<uint8_t>(put(*place, u"m_State")) = uint8_t(Pick(5));
            }
            for (const char16_t* name : { u"m_ItemName", u"m_ItemID" })
                if (const auto variable = action.type->by_name.find({ m_world.Names().Index(name), 0 }); variable != action.type->by_name.end() && variable->second->type == VariableType::String)
                    if (ScriptObject* const kind = Pick(8) ? Native::Field<ScriptObject*>(m_machine, *mixed[Pick(uint32_t(mixed.size()))], u"m_Definition") : any_of(u"SHGame.SHInventoryDef"))
                        As<std::u16string>(put(action, name)) = Native::Inside(m_machine, *kind, u"m_Data").Get<std::u16string>(u"m_ID");
        }

        // What goes on with the things of a person, what waits, what comes now, and what is new in the bag
        struct Doings
        {
            ScriptObject *given = nullptr, *added = nullptr;
            bool shows = false;
            std::string told;
        };
        Doings FillActions(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, ScriptObject& hands)
        {
            Doings doings;
            ScriptObject* const bag = Native::Field<ScriptObject*>(m_machine, hands, u"m_InvManager");
            ScriptObject& person = *Native::Field<ScriptObject*>(m_machine, hands, u"m_Pawn");
            if (!bag)
                return doings;
            const auto any_of = [&](const char16_t* cls) -> ScriptObject* {
                const auto& some = m_live[m_program.Find(cls)];
                if (!some.empty())
                    return m_machine.Use(some[Pick(uint32_t(some.size()))]);
                ScriptObject* const like = m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(cls)))); // most actions are over at once, so that a level has none
                return like && m_to_guest.contains(like) ? like : nullptr;
            };
            const auto has = [&](const ScriptObject& o, const char16_t* name) { return o.type->by_name.contains({ m_world.Names().Index(name), 0 }); };
            const ScriptArray &slots = As<ScriptArray>(put(*bag, u"m_Slots")), &points = As<ScriptArray>(put(hands, u"m_AttachPoints"));
            const auto thing = [&](uint32_t i) { return m_machine.Use(Native::InList(m_machine, *bag, u"m_Slots", slots, int32_t(i)).Get<ScriptObject*>(u"m_Item")); };
            const auto some_id = [&](int32_t at = -1) {
                if (at < 0 || at >= slots.count)
                    at = slots.count ? int32_t(Pick(uint32_t(slots.count))) : -1;
                ScriptObject* const kind = at != -1 && Pick(8) ? As<ScriptObject*>(put(*thing(uint32_t(at)), u"m_Definition")) : any_of(u"SHGame.SHInventoryDef");
                return kind ? Native::Inside(m_machine, *kind, u"m_Data").Get<std::u16string>(u"m_ID") : std::u16string();
            };
            std::vector<ScriptObject*> used;
            const auto make = [&](const char16_t* cls) -> ScriptObject* { // each only once
                ScriptObject* const action = any_of(cls);
                if (!action || std::find(used.begin(), used.end(), action) != used.end())
                    return nullptr;
                used.push_back(action);
                As<int32_t>(put(*action, u"m_Status")) = int32_t(Pick(3) ? 2 : Pick(5));
                for (const char16_t* flag : { u"m_KeepInHand", u"m_Unequip", u"m_Hide", u"m_Instant", u"m_AllAtOnce", u"m_ChangeGrasp" })
                    if (has(*action, flag))
                        As<bool>(put(*action, flag)) = Pick(3);
                if (has(*action, u"m_AttachIndex"))
                    As<int32_t>(put(*action, u"m_AttachIndex")) = points.count ? int32_t(Pick(5) ? 0 : Pick(uint32_t(points.count))) : 0;
                for (const char16_t* name : { u"m_ItemName", u"m_ItemID" })
                    if (const auto variable = action->type->by_name.find({ m_world.Names().Index(name), 0 }); variable != action->type->by_name.end() && variable->second->type == VariableType::String)
                        As<std::u16string>(put(*action, name)) = some_id();
                if (std::u16string_view(cls) == u"SHGame.PawnActionWeaponChanged")
                {
                    As<ScriptObject*>(put(*action, u"m_Weapon")) = any_of(u"SHGame.SHInventory_Weapon");
                    ScriptObject* const weapon = points.count ? Native::InList(m_machine, hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Weapon") : nullptr;
                    As<ScriptObject*>(put(*action, u"m_WeaponModel")) = weapon && Pick(3) ? Native::Field<ScriptObject*>(m_machine, *weapon, u"m_Mesh") : nullptr;
                }
                if (std::u16string_view(cls) == u"SHGame.PawnActionDamage")
                {
                    const Native::Members harm(m_machine, Native::Inside(m_machine, *action, u"m_PawnDamageInfo").Type(), put(*action, u"m_PawnDamageInfo"));
                    harm.Get<bool>(u"m_Blocked") = Pick(4), harm.Get<int32_t>(u"m_WearOut") = int32_t(Pick(12));
                }
                if (std::u16string_view(cls) == u"SHGame.PawnActionInventory")
                {
                    As<Native::ScriptName>(put(*action, u"m_ID")) = m_machine.NameFrom(std::initializer_list<const char16_t*>{ u"Use", u"Use", u"Use", u"Reload", u"Reload", u"Switch_on", u"Switch_off", u"None" }.begin()[Pick(8)]);
                    ScriptArray& places = As<ScriptArray>(put(*action, u"m_Indices"));
                    Native::ResizeArray(Native::ElementOf(m_machine, *action, u"m_Indices"), places, int32_t(Pick(12) ? 1 + Pick(3) / 2 : 0));
                    for (int32_t i = 0; i < places.count; i++)
                        reinterpret_cast<int32_t*>(places.data)[i] = Pick(12) ? int32_t(Pick(uint32_t(std::max(1, slots.count)))) : int32_t(Pick(9)) - 1;
                    if (Pick(2) && !m_uses.empty()) // the bag is open because a place asks for something
                    {
                        ScriptObject &use = *m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]), &data = *any_of(u"SHGame.SHInteractionData_OpenInventory"), &opened = *any_of(u"SHGame.PawnActionOpenInventory");
                        reinterpret_cast<ScriptObject**>(put(person, u"m_PawnStateData"))[14] = &opened;
                        As<ScriptObject*>(put(opened, u"m_Desc")) = &use;
                        As<uint8_t>(put(use, u"m_ID")) = Pick(8) ? 17 : 5, As<ScriptObject*>(put(use, u"m_Data")) = &data, As<ScriptObject*>(put(use, u"m_Instigator")) = &person;
                        const auto& all_places = m_live[m_program.Find(u"SHGame.ActionPoint2")]; // real ones only: a default object is nowhere
                        ScriptObject* const place = Pick(3) && !all_places.empty() ? m_machine.Use(all_places[Pick(uint32_t(all_places.size()))]) : &person;
                        As<ScriptObject*>(put(use, u"m_Target")) = place;
                        if (place && place != &person && Pick(5))
                            As<bool>(put(*place, u"m_IsEnabled")) = true;
                        ScriptArray& sets = As<ScriptArray>(put(data, u"m_Sets"));
                        Native::ResizeArray(Native::ElementOf(m_machine, data, u"m_Sets"), sets, int32_t(Pick(4)));
                        for (int32_t i = 0; i < sets.count; i++)
                        {
                            const Native::Members set = Native::InList(m_machine, data, u"m_Sets", sets, i);
                            ScriptArray& names = set.Get<ScriptArray>(u"m_Items");
                            Native::ResizeArray(set.ElementOf(u"m_Items"), names, int32_t(Pick(4) ? 1 : Pick(3)));
                            for (int32_t k = 0; k < names.count; k++)
                            {
                                const int32_t at = places.count ? reinterpret_cast<int32_t*>(places.data)[0] : -1; // mostly what is offered
                                reinterpret_cast<std::u16string*>(names.data)[k] = some_id(Pick(3) ? at : -1);
                            }
                            set.Get<bool>(u"m_Remove") = Pick(3);
                        }
                    }
                }
                return action;
            };
            static constexpr const char16_t* kKinds[] = { u"SHGame.PawnActionPickUp", u"SHGame.PawnActionDrop", u"SHGame.PawnActionEquip", u"SHGame.PawnActionEquipInstant", u"SHGame.PawnActionUnequip", u"SHGame.PawnActionUnequipInstant",
                u"SHGame.PawnActionStartStun", u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionDamage", u"SHGame.PawnActionReload", u"SHGame.PawnActionWeaponChanged", u"SHGame.PawnActionWeaponChanged", u"SHGame.PawnActionInventory",
                u"SHGame.PawnActionInventory", u"SHGame.PawnActionInventory", u"SHGame.PawnActionInventory", u"SHGame.PawnActionOpenInventory", u"SHGame.PawnActionGunOutOfAmmo", u"SHGame.PawnActionSwapItem", u"SHGame.PawnActionSwapItem",
                u"SHGame.PawnActionLooseItem", u"SHGame.PawnActionUseMedikit", u"SHGame.PawnActionUseMedikit", u"SHGame.PawnActionSwapModelNotify", u"SHGame.PawnActionStandUp" };
            const ScriptArray& kinds = As<ScriptArray>(put(hands, u"m_Actions"));
            const auto lies_in = [&](const ScriptObject& action, const char16_t* list) {
                for (int32_t i = 0; i < kinds.count; i++)
                {
                    const Native::Members kind = Native::InList(m_machine, hands, u"m_Actions", kinds, i);
                    if (ScriptObject* const cls = m_machine.Use(kind.Get<ScriptObject*>(u"m_Class")); !cls || !m_program.IsA(action.type->id, cls->stored))
                        continue;
                    ScriptArray& all = kind.Get<ScriptArray>(list);
                    Native::ResizeArray(kind.ElementOf(list), all, all.count + 1);
                    reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = const_cast<ScriptObject*>(&action);
                    return;
                }
            };
            const auto tell = [&](const char* how, ScriptObject& action) { doings.told += std::string(doings.told.empty() ? "" : ", ") + how + " " + Plain(m_program.Path(action.type->id)) + " " + std::to_string(As<int32_t>(put(action, u"m_Status"))); };
            for (uint32_t n = 1 + Pick(3); n-- > 0;)
                if (ScriptObject* const action = make(kKinds[Pick(uint32_t(std::size(kKinds)))]))
                {
                    const bool now = Pick(2);
                    if (now)
                        As<int32_t>(put(*action, u"m_Status")) = int32_t(Pick(4) ? 3 + Pick(2) : 2);
                    if (now && m_program.IsA(action->type->id, m_program.Find(u"SHGame.PawnActionAttackStandard")) && points.count && Pick(3)) // the blow that it is
                        if (ScriptObject* const blow = Native::InList(m_machine, hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_AttackM"))
                            if (ScriptObject* const model = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *blow, u"m_DmgModel")); model && Native::Field<ScriptArray>(m_machine, *model, u"m_NData").count >= 2) // without the two ends of it the original counts on and on
                                As<ScriptObject*>(put(*blow, u"m_AttackAction")) = action;
                    lies_in(*action, now ? u"m_Active" : u"m_Buffered");
                    tell(now ? "ends" : "waits", *action);
                }
            if (Pick(2) && (doings.given = make(kKinds[Pick(uint32_t(std::size(kKinds)))])))
                tell("given", *doings.given);
            if (Pick(3) == 0)
            {
                static constexpr const char16_t* kThings[] = { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Ammo", u"SHGame.SHInventory_Medikit", u"SHGame.SHInventory_Puzzle" };
                doings.added = any_of(kThings[Pick(5)]), doings.shows = Pick(2);
                if (doings.added && !Native::Field<ScriptObject*>(m_machine, *doings.added, u"m_Definition"))
                    doings.added = nullptr;
            }
            return doings;
        }

        // A weapon in the first hand that somebody throws
        void FillThrow(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, ScriptObject& hands, ScriptObject& action, ScriptObject& note)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            As<uint8_t>(put(note, u"m_ID")) = Pick(10) ? 6 : 7, As<uint8_t>(put(action, u"m_Type")) = 2;
            As<float>(put(note, u"m_Time")) = Pick(8) ? 1.2f * part() : 0.0f;
            As<Native::Vector>(put(action, u"m_ThrowProjectileVelocity")) = Pick(8) ? Native::Vector{ 900.0f * part() - 450.0f, 900.0f * part() - 450.0f, 300.0f * part() } : Pick(2) ? Native::Vector{ 0, 1, 0 } : Native::Vector{};
            const ScriptArray& points = As<ScriptArray>(put(hands, u"m_AttachPoints"));
            const Native::Members point = Native::InList(m_machine, hands, u"m_AttachPoints", points, 0);
            const auto& all = m_live[m_program.Find(u"SHGame.SHInventory_Weapon")];
            ScriptObject*& weapon = point.Get<ScriptObject*>(u"m_Weapon");
            for (int tries = 0; tries < 10 && !weapon && !all.empty(); tries++)
                if (ScriptObject* const one = m_machine.Use(all[Pick(uint32_t(all.size()))]); one && Native::Field<ScriptObject*>(m_machine, *one, u"m_Mesh") && Native::Field<ScriptObject*>(m_machine, *one, u"m_WeaponSpec"))
                {
                    weapon = point.Get<ScriptObject*>(u"m_Item") = one, As<int32_t>(put(*one, u"m_AttachPointIndex")) = 0;
                    if (ScriptObject* const blow = point.Get<ScriptObject*>(u"m_AttackM"))
                        As<ScriptObject*>(put(*blow, u"m_Weapon")) = one;
                }
            const auto& follows = m_live[m_program.Find(u"SHGame.SHSocketRTimeData")];
            ScriptObject* const body = Native::Field<ScriptObject*>(m_machine, *Native::Field<ScriptObject*>(m_machine, hands, u"m_Pawn"), u"Mesh");
            ScriptObject* const shape = body ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *body, u"SkeletalMesh")) : nullptr;
            if (shape && !follows.empty() && Pick(5)) // how the hand moves is known
            {
                const ScriptArray &sockets = Native::Field<ScriptArray>(m_machine, *shape, u"Sockets"), &data = As<ScriptArray>(put(*body, u"SocketsData"));
                for (int32_t i = 0; i < sockets.count && i < data.count; i++)
                    if (ScriptObject* const socket = m_machine.Use(reinterpret_cast<ScriptObject**>(sockets.data)[i]); socket && Native::Field<Native::ScriptName>(m_machine, *socket, u"SocketName") == point.Get<Native::ScriptName>(u"m_Socket"))
                    {
                        ScriptObject& moves = *(reinterpret_cast<ScriptObject**>(data.data)[i] = m_machine.Use(follows[Pick(uint32_t(follows.size()))]));
                        As<int32_t>(put(moves, u"Index")) = i, As<int32_t>(put(moves, u"BoneIndex")) = Native::BoneNamed(m_engine, shape, Native::Field<Native::ScriptName>(m_machine, *socket, u"BoneName"));
                        As<Native::Vector>(put(moves, u"CurrAngVel")) = Native::Vector{ 60.0f * part() - 30.0f, 60.0f * part() - 30.0f, 60.0f * part() - 30.0f };
                        As<Native::Vector>(put(moves, u"CurrPos")) = Native::Vector{ 600.0f * part(), 300.0f, 100.0f };
                        As<Native::Quaternion>(put(moves, u"CurrRot")) = Pick(3) ? Native::Quaternion{ 0.6f, 0, 0, 0.8f } : Native::Quaternion{ 0, 0, 0, 1 };
                    }
            }
            if (ScriptObject* const spec = weapon ? Native::Field<ScriptObject*>(m_machine, *weapon, u"m_WeaponSpec") : nullptr)
                Native::Members(m_machine, Native::Inside(m_machine, *spec, u"m_30Throw").Type(), put(*spec, u"m_30Throw")).Get<float>(u"m_Dispersion") = Pick(3) ? 10.0f * part() : 0.0f;
            // Mostly so near that it can be hit with animations in which the hand is slow
            if (ScriptObject* const thing = weapon ? Native::Field<ScriptObject*>(m_machine, *weapon, u"m_Mesh") : nullptr; thing && Pick(4))
            {
                const auto& lies = Native::Field<Native::Matrix>(m_machine, *thing, u"LocalToWorld").m[3];
                const float far_off = std::initializer_list<float>{ 5.0f, 20.0f, 60.0f, 200.0f }.begin()[Pick(4)];
                const Native::Vector near_it{ lies[0] + far_off * (2.0f * part() - 1.0f), lies[1] + far_off * (2.0f * part() - 1.0f), lies[2] + far_off * (part() - 0.5f) };
                ScriptObject* const target = Native::Field<ScriptObject*>(m_machine, action, u"m_Target");
                As<Native::Vector>(put(target ? *target : action, target ? u"Location" : u"m_TargetPosition")) = near_it;
            }
            if (ScriptObject* const target = Native::Field<ScriptObject*>(m_machine, action, u"m_Target"); target && Pick(3))
                As<Native::Vector>(put(*target, u"Velocity")) = Pick(4) ? Native::Vector{ 400.0f * part() - 200.0f, 400.0f * part() - 200.0f, 0 } : Native::Vector{ 3000.0f * part(), 2000.0f, 0 };
        }

        // A blow that begins or ends to hurt: with notes at other places of an animation of the same set, and sometimes with a body as its own weapon
        std::vector<Native::Vector> m_strikes_at;
        std::optional<Native::Vector> m_strikes_from; // where the weapon may be at first, and where its person is then
        // Somebody stands before something that can be hit, and what a hit shows is mostly not of a kind that is not written yet
        void FillHits(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, ScriptObject& person, ScriptObject& blow, ScriptObject& action)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            As<float>(put(action, u"m_PowerAttackCharge")) = part(), As<float>(put(blow, u"m_PowerAttackThreshold")) = part();
            As<bool>(put(action, u"m_Finishing")) = Pick(4) == 0;
            const ScriptArray& kinds = As<ScriptArray>(put(blow, u"m_TargetsDef"));
            std::vector<ScriptObject*> some;
            for (int tries = 0; tries < 60 && kinds.count; tries++)
            {
                const Native::Members kind = Native::InList(m_machine, blow, u"m_TargetsDef", kinds, int32_t(Pick(uint32_t(kinds.count))));
                ScriptObject* const cls = kind.Get<ScriptObject*>(u"m_Class");
                if (!cls)
                    continue;
                for (const auto& [type, live] : m_live)
                    if (!live.empty() && m_program.IsA(type, cls->stored))
                        some.push_back(m_machine.Use(live[Pick(uint32_t(live.size()))]));
                if (!some.empty())
                    break;
            }
            if (some.empty() || Pick(10) == 0)
                return;
            ScriptObject& target = *some[Pick(uint32_t(some.size()))];
            Native::Vector at = Native::Field<Native::Vector>(m_machine, target, u"Location"), extent{ 60.0f, 60.0f, 60.0f };
            const ScriptArray& parts = Native::Field<ScriptArray>(m_machine, target, u"Components");
            for (int tries = 0; tries < 8 && parts.count; tries++)
                if (ScriptObject* const one = m_machine.Use(reinterpret_cast<ScriptObject**>(parts.data)[Pick(uint32_t(parts.count))]); one && m_program.IsA(one->type->id, m_program.Find(u"Engine.PrimitiveComponent")))
                {
                    const Native::Box box = Native::BoundsOf(m_machine, *one);
                    at = box.centre, extent = box.extent;
                    break;
                }
            // Where some line around it meets something, an arm's length away from there
            for (int tries = 0; tries < 30; tries++)
            {
                const auto around = [&](float centre, float half) { return centre + (2.0f * part() - 1.0f) * (std::min(half, 2000.0f) + 60.0f); };
                const Native::Vector from{ around(at.x, extent.x), around(at.y, extent.y), around(at.z, extent.z) }, to{ around(at.x, extent.x), around(at.y, extent.y), around(at.z, extent.z) };
                const Native::LineHit hit = Native::WorldLine(m_machine, m_engine, &person, from, to, {}, 0x22C04);
                if (!hit.actor && !hit.component)
                    continue;
                const float away = 25.0f * part();
                const auto off = [&] { return 30.0f * part() - 15.0f; };
                m_strikes_at.push_back({ hit.location.x + hit.normal.x * away + off(), hit.location.y + hit.normal.y * away + off(), hit.location.z + hit.normal.z * away + off() });
            }
            if (Pick(4) == 0)
                As<ScriptObject*>(put(action, u"m_Target")) = Pick(2) ? &target : &person;
            As<bool>(put(person, u"CanBeInjured")) = Pick(4) != 0;
            if (Pick(3) == 0) // it blocks
                reinterpret_cast<uint32_t*>(put(person, u"m_PawnState"))[1] |= 1u << 2;
            if (Pick(3) == 0)
                As<ScriptObject*>(put(person, u"m_DmgModel")) = nullptr;
            FillMarks(put, false);
            // How much the weapon still lasts
            if (ScriptObject* const weapon = As<ScriptObject*>(put(blow, u"m_Weapon")))
            {
                ScriptObject* const spec = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *weapon, u"m_WeaponSpec"));
                ScriptObject* const kind = spec ? m_machine.Use(Native::Inside(m_machine, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")) : nullptr;
                As<float>(put(*weapon, u"m_Durability")) = Pick(3) ? 10.0f + 100.0f * part() : 10.0f * part();
                if (kind)
                {
                    As<int32_t>(put(*kind, u"m_Durability")) = int32_t(Pick(4) ? 100 : 0);
                    const Native::Members power(m_machine, Native::Inside(m_machine, *kind, u"m_XMelee").Type(), put(*kind, u"m_XMelee"));
                    for (const char16_t* way : { u"m_Attack", u"m_PowerAttack" })
                        power.Inside(way).Get<int32_t>(u"m_HitDamage") = int32_t(Pick(80)), power.Inside(way).Get<int32_t>(u"m_WearOut") = int32_t(Pick(30));
                }
                if (Breaks() && kind && spec)
                {
                    ScriptObject* now = spec;
                    if (const auto& specs = m_live[m_program.Find(u"SHGame.SHInventoryDef_WeaponSpec")]; Pick(4))
                        for (int tries = 0; tries < 10; tries++)
                            if (ScriptObject* const other = m_machine.Use(specs[Pick(uint32_t(specs.size()))]); !other->is_template)
                            {
                                As<ScriptObject*>(put(*weapon, u"m_WeaponSpec")) = now = other;
                                break;
                            }
                    if (ScriptObject* const its = m_machine.Use(Native::Inside(m_machine, *now, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")))
                        As<int32_t>(put(*its, u"m_Durability")) = 100;
                    As<float>(put(*weapon, u"m_Durability")) = Pick(8) ? part() : 60.0f * part();
                    As<int32_t>(put(*weapon, u"m_Flags")) = int32_t(Pick(32));
                    if (Pick(3) == 0) // particles of any kind, or none
                    {
                        const auto& systems = m_live[m_program.Find(u"Engine.ParticleSystem")];
                        const Native::Members effects = Native::Members(m_machine, Native::Inside(m_machine, *now, u"m_40Destruction").Type(), put(*now, u"m_40Destruction")).Inside(u"m_XEffects");
                        for (const char16_t* one : { u"m_Particle", u"m_WearOutParticle" })
                            effects.Get<ScriptObject*>(one) = Pick(3) && !systems.empty() ? systems[Pick(uint32_t(systems.size()))] : nullptr;
                    }
                    Native::Members(m_machine, Native::Inside(m_machine, *now, u"m_30Melee").Type(), put(*now, u"m_30Melee")).Get<bool>(u"m_Stuck") = Pick(20) == 0;
                }
                else if (spec && Pick(3))
                    Native::Members(m_machine, Native::Inside(m_machine, *spec, u"m_30Melee").Type(), put(*spec, u"m_30Melee")).Get<bool>(u"m_Stuck") = true;
            }
            if (m_program.IsA(target.type->id, m_program.Find(u"SHGame.SHPawn")))
                As<bool>(put(target, u"CanBeInjured")) = Pick(4) != 0;
        }

        // Makes up a weapon that shoots, what it is loaded with, and what is before it. Gives what is loaded into the hand meanwhile.
        // Which marks blows or bullets leave, and one that is there already
        void FillMarks(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, bool bullets)
        {
            const bool none = Pick(8) == 0;
            for (ScriptObject* one : m_live[m_program.Find(u"SHGame.SHSemanticMaterial2Def_Standard")])
            {
                ScriptObject& known = *m_machine.Use(one);
                const auto choose = [&](const Native::Members& of) {
                    if (none || Pick(3))
                        of.Get<int32_t>(u"m_Decal") = none ? -1 : int32_t(Pick(18)) - 1;
                    if (Pick(3))
                        of.Get<float>(u"m_DecalSizeMin") = float(Pick(30)), of.Get<float>(u"m_DecalSizeMax") = float(Pick(60));
                };
                const char16_t* const usual = bullets ? u"m_Bullet" : u"m_Melee";
                choose(Native::Members(m_machine, Native::Inside(m_machine, known, usual).Type(), put(known, usual)));
                if (bullets)
                    continue;
                const ScriptArray& special = As<ScriptArray>(put(known, u"m_MeleeSpec"));
                for (int32_t i = 0; i < special.count; i++)
                    choose(Native::InList(m_machine, known, u"m_MeleeSpec", special, i));
            }
            for (ScriptObject* one : m_live[m_program.Find(u"Engine.DecalManager")])
            {
                ScriptObject& manager = *m_machine.Use(one);
                ScriptObject* const spare = manager.is_template ? nullptr : m_machine.Use(Native::Field<ScriptObject*>(m_machine, manager, u"DecalTemplate"));
                if (!spare)
                    continue;
                As<int32_t>(put(manager, u"MaxActiveDecals")) = int32_t(Pick(3));
                if (Pick(4) == 0)
                {
                    ScriptArray& resting = As<ScriptArray>(put(manager, u"PoolDecals"));
                    Native::ResizeArray(Native::ElementOf(m_machine, manager, u"PoolDecals"), resting, 1 + int32_t(Pick(2)));
                    for (int32_t i = 0; i < resting.count; i++)
                        reinterpret_cast<ScriptObject**>(resting.data)[i] = i ? nullptr : spare;
                }
                else if (Pick(2))
                {
                    ScriptArray& shown = As<ScriptArray>(put(manager, u"ActiveDecals"));
                    Native::ResizeArray(Native::ElementOf(m_machine, manager, u"ActiveDecals"), shown, 1);
                    const Native::Members first = Native::InList(m_machine, manager, u"ActiveDecals", shown, 0);
                    first.Get<ScriptObject*>(u"Decal") = spare, first.Get<float>(u"LifetimeRemaining") = Pick(2) ? 100.0f : 0.001f;
                    ScriptArray& on = As<ScriptArray>(put(*spare, u"DecalReceivers"));
                    Native::ResizeArray(Native::ElementOf(m_machine, *spare, u"DecalReceivers"), on, int32_t(Pick(3) != 0));
                    const auto& meshes = m_live[m_program.Find(u"Engine.StaticMeshComponent")];
                    if (on.count && !meshes.empty())
                        Native::InList(m_machine, *spare, u"DecalReceivers", on, 0).Get<ScriptObject*>(u"Component") = m_machine.Use(meshes[Pick(uint32_t(meshes.size()))]);
                }
            }
        }

        std::vector<std::pair<ScriptObject*, ScriptObject*>> FillShot(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, ScriptObject& hands, ScriptObject& action, ScriptObject& note)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const auto field = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto inside = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, Native::Inside(m_machine, o, name).Type(), put(o, name)); };
            const auto any_of = [&](const char16_t* cls) -> ScriptObject* {
                const auto& some = m_live[m_program.Find(cls)];
                for (int tries = 0; tries < 20 && !some.empty(); tries++)
                    if (ScriptObject* const one = m_machine.Use(some[Pick(uint32_t(some.size()))]); !one->is_template)
                        return one;
                return nullptr;
            };
            const auto near_it = [&](const Native::Vector& at, float most) { return Native::Vector{ at.x + most * (2.0f * part() - 1.0f), at.y + most * (2.0f * part() - 1.0f), at.z + most * (part() - 0.5f) }; };
            As<uint8_t>(put(note, u"m_ID")) = Pick(3) ? 8 : 10, As<uint8_t>(put(action, u"m_Type")) = Pick(12) ? 0 : uint8_t(Pick(4));
            As<float>(put(action, u"m_FireDispersion")) = Pick(3) ? 10.0f * part() : 0.0f;
            ScriptObject& person = *field(hands, u"m_Pawn");
            const Native::Members point = Native::InList(m_machine, hands, u"m_AttachPoints", As<ScriptArray>(put(hands, u"m_AttachPoints")), 0);
            ScriptObject* const shot = m_machine.Use(point.Get<ScriptObject*>(u"m_AttackF"));
            ScriptObject* weapon = nullptr;
            for (int tries = 0; tries < 20 && !(weapon && field(*weapon, u"m_Mesh") && field(*weapon, u"m_WeaponSpec")); tries++)
                weapon = any_of(u"SHGame.SHInventory_Weapon");
            if (!shot || !weapon)
                return {};
            if (Pick(20))
                point.Get<ScriptObject*>(u"m_Item") = point.Get<ScriptObject*>(u"m_Weapon") = weapon;
            As<ScriptObject*>(put(*weapon, u"m_Mesh")) = field(*weapon, u"m_Mesh");
            As<ScriptObject*>(put(*weapon, u"m_Owner")) = &person, As<int32_t>(put(*weapon, u"m_Ammo")) = int32_t(Pick(5));
            ScriptObject& spec = *(As<ScriptObject*>(put(*weapon, u"m_WeaponSpec")) = Pick(3) ? any_of(u"SHGame.SHInventoryDef_WeaponSpec") : field(*weapon, u"m_WeaponSpec"));
            ScriptObject* const kind = m_machine.Use(Native::Inside(m_machine, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition"));
            if (!kind)
                return {};
            const Native::Members shots = inside(*kind, u"m_XFire"), fire = inside(spec, u"m_30Fire"), effects = fire.Inside(u"m_XEffects"), ammo = fire.Inside(u"m_XAmmo");
            shots.Get<bool>(u"m_Allowed") = Pick(12) != 0, shots.Get<int32_t>(u"m_ProjNum") = Pick(2) ? 1 : 1 + int32_t(Pick(8)), shots.Get<int32_t>(u"m_Range") = int32_t(100 + Pick(5000));
            shots.Get<int32_t>(u"m_HitDamage") = int32_t(Pick(120)), shots.Get<int32_t>(u"m_WearOut") = int32_t(Pick(4));
            As<int32_t>(put(*kind, u"m_Durability")) = Pick(4) ? 100 : 0, As<float>(put(*weapon, u"m_Durability")) = Pick(6) ? 100.0f * part() : 2.0f;
            fire.Get<float>(u"m_DamageCoef") = 2.0f * part(), fire.Get<float>(u"m_Dispersion") = Pick(3) ? 20.0f * part() : 0.0f;
            if (const Native::DefinitionId harm = m_program.Find(Pick(2) ? u"SHGame.SHDamageType" : u"SHGame.SHDamageType_BogeymanHammer"); !fire.Get<ScriptObject*>(u"m_DamageType"))
                fire.Get<ScriptObject*>(u"m_DamageType") = m_world.Refer(harm.package, harm.object);
            effects.Get<ScriptObject*>(u"m_AttackSound") = Pick(4) ? any_of(u"Engine.SoundCue") : nullptr, effects.Get<ScriptObject*>(u"m_AttackParticle") = Pick(4) ? any_of(u"Engine.ParticleSystem") : nullptr;
            // Two of the points of its mesh are where the bullets and the shells come from
            ScriptObject* const mesh = field(*weapon, u"m_Mesh");
            ScriptObject* const shape = mesh ? field(*mesh, u"SkeletalMesh") : nullptr;
            const ScriptArray sockets = shape ? Native::Field<ScriptArray>(m_machine, *shape, u"Sockets") : ScriptArray{};
            for (int32_t i = 0; i < sockets.count && i < 2; i++)
            {
                ScriptObject* const socket = m_machine.Use(reinterpret_cast<ScriptObject**>(sockets.data)[i]);
                if (!socket || Pick(12) == 0)
                    continue;
                As<Native::ScriptName>(put(*socket, u"SocketName")) = m_machine.NameFrom(i ? u"Shell" : u"Fire");
                As<Native::Vector>(put(*socket, u"RelativeLocation")) = near_it({}, 30.0f), As<Native::Rotator>(put(*socket, u"RelativeRotation")) = Native::Rotator{ int32_t(Pick(65536)), int32_t(Pick(65536)), int32_t(Pick(65536)) };
            }
            ammo.Get<ScriptObject*>(u"m_ShellMesh") = Pick(10) ? shape : nullptr, ammo.Get<ScriptObject*>(u"m_ShellPhyAsset") = Pick(10) ? field(*mesh, u"PhysicsAsset") : nullptr;
            FillMarks(put, true);

            // Under way already
            As<ScriptObject*>(put(*shot, u"m_Weapon")) = Pick(60) ? weapon : nullptr, As<bool>(put(*shot, u"m_ValidWeapon")) = Pick(12) != 0, As<bool>(put(*shot, u"m_EjectShell")) = Pick(8) != 0;
            As<int32_t>(put(*shot, u"m_ProjNum")) = int32_t(1 + Pick(3)), As<float>(put(*shot, u"m_ShootingDelay")) = Pick(2) ? 0.0f : 0.1f * part();
            As<float>(put(*shot, u"m_LightTime")) = Pick(2) ? 0.1f * part() : -1.0f, As<ScriptObject*>(put(*shot, u"m_Sound")) = Pick(4) ? any_of(u"Engine.SoundCue") : nullptr;
            if (ScriptObject* const light = field(*shot, u"m_Light"))
                As<bool>(put(*light, u"bEnabled")) = Pick(2);
            if (ScriptObject* const particle = field(*shot, u"m_Particle"); particle && Pick(4))
                As<ScriptObject*>(put(*particle, u"Template")) = any_of(u"Engine.ParticleSystem");
            for (const char16_t* one : { u"m_FFPistol", u"m_FFShotgun" })
                As<ScriptObject*>(put(*shot, one)) = any_of(u"Engine.ForceFeedbackWaveform");
            As<std::array<uint32_t, 2>>(put(person, u"m_PawnState"))[1] = Pick(2);

            // What is before it: somebody, or anything
            ScriptObject* const other = Pick(3) ? any_of(Pick(3) ? u"SHGame.SHPawn" : u"Engine.Actor") : nullptr;
            const Native::Vector here = Native::Field<Native::Vector>(m_machine, person, u"Location");
            const Native::Vector to = near_it(other && other != &person ? Native::Field<Native::Vector>(m_machine, *other, u"Location") : here, Pick(2) ? 40.0f : 300.0f);
            As<ScriptObject*>(put(action, u"m_Target")) = other && Pick(2) ? other : nullptr, As<Native::Vector>(put(action, u"m_TargetPosition")) = to;
            if (other && m_program.IsA(other->type->id, m_program.Find(u"SHGame.SHPawn")))
                As<bool>(put(*other, u"CanBeInjured")) = Pick(4) != 0, As<bool>(put(*other, u"m_DmgModelUsedForProjectiles")) = Pick(2);
            if (Pick(3)) // bullets that fly now
            {
                As<uint8_t>(put(note, u"m_ID")) = 9; // and nothing else
                As<float>(put(*shot, u"m_Time2Shooting")) = 0.0f;
                const Native::Vector from = near_it(to, 400.0f), way{ to.x - from.x, to.y - from.y, to.z - from.z };
                const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z) + 0.001f;
                As<Native::Vector>(put(*shot, u"m_ProjOrigin")) = from, As<Native::Vector>(put(*shot, u"m_ProjDirection")) = { way.x / length, way.y / length, way.z / length };
            }
            else
                As<float>(put(*shot, u"m_Time2Shooting")) = -1.0f;
            std::vector<std::pair<ScriptObject*, ScriptObject*>> loads;
            if (Pick(4) == 0)
                loads.push_back({ shot, Pick(3) ? weapon : nullptr });
            return loads;
        }

        bool m_body_strikes = false;
        void FillBlow(const std::function<std::byte*(ScriptObject&, const char16_t*)>& put, ScriptObject& hands, ScriptObject& action, ScriptObject& note, ScriptObject& node)
        {
            const auto part = [&] { return float(Pick(1001)) * 0.001f; };
            const auto field = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto in = [&](ScriptObject& o, const char16_t* list, int32_t i) { return Native::InList(m_machine, o, list, As<ScriptArray>(put(o, list)), i); };
            const Native::Members point = in(hands, u"m_AttachPoints", int32_t(Pick(2)) % std::max(1, As<ScriptArray>(put(hands, u"m_AttachPoints")).count));
            ScriptObject* const blow = m_machine.Use(point.Get<ScriptObject*>(u"m_AttackM"));
            ScriptObject* const model = blow ? field(*blow, u"m_DmgModel") : nullptr;
            ScriptObject& person = *field(hands, u"m_Pawn");
            ScriptObject* const body = field(person, u"Mesh");
            ScriptObject* const shape = body ? field(*body, u"SkeletalMesh") : nullptr;
            if (!model || !shape)
                return;
            const std::string bone = Plain(m_world.Names().Text(point.Get<Native::ScriptName>(u"m_Socket").index));
            const uint8_t first = bone == "LeftHand" ? 19 : 15;
            As<uint8_t>(put(note, u"m_ID")) = uint8_t(first + (Pick(Hits() ? 30 : 6) ? Pick(2) : 2 + (Pick(5) == 0)));
            const bool ends = As<uint8_t>(put(note, u"m_ID")) >= first + 2;
            As<ScriptObject*>(put(*blow, u"m_AttackAction")) = (ends ? Pick(8) : Pick(30) == 0) ? &action : nullptr;

            // Another animation of the set, with notes of its own
            ScriptObject* sequence = field(node, u"AnimSeq");
            ScriptObject* const set = sequence ? field(*sequence, u"Outer") : nullptr;
            if (!set)
                return;
            const ScriptArray all = Native::Field<ScriptArray>(m_machine, *set, u"Sequences");
            const auto inventory = m_program.Find(u"SHGame.SHInventoryAnimNotify");
            for (int tries = 0; tries < 30; tries++)
                if (ScriptObject* const one = all.count ? m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[Pick(uint32_t(all.count))]) : nullptr; one && Native::Field<ScriptArray>(m_machine, *one, u"Notifies").count >= 2)
                {
                    sequence = one;
                    break;
                }
            As<ScriptObject*>(put(node, u"AnimSeq")) = sequence, As<Native::ScriptName>(put(node, u"AnimSeqName")) = Native::Field<Native::ScriptName>(m_machine, *sequence, u"SequenceName");
            const float length = std::min(Native::Field<float>(m_machine, *sequence, u"SequenceLength"), 2.0f);
            const auto& notes = m_live[inventory];
            float now = part() * length;
            if (ScriptArray& marks = As<ScriptArray>(put(*sequence, u"Notifies")); marks.count >= 2 && !notes.empty() && Pick(12))
            {
                float at = 0.5f * part() * length;
                const uint32_t order = Pick(10); // sometimes they do not go together
                for (int32_t i = 0; i < marks.count; i++)
                {
                    const Native::Members mark = in(*sequence, u"Notifies", i);
                    if (i >= 4 && Pick(2))
                        continue;
                    ScriptObject& one = i == 0 ? note : *m_machine.Use(notes[Pick(uint32_t(notes.size()))]);
                    mark.Get<ScriptObject*>(u"Notify") = &one, mark.Get<float>(u"Time") = at;
                    if (&one != &note)
                        As<uint8_t>(put(one, u"m_ID")) = uint8_t(first + (order == 0 ? Pick(4) : i % 2 ? 2 : Pick(2)));
                    if (i == 0)
                        As<float>(put(note, u"m_Time")) = Pick(12) ? at : at + 0.3f * part() - 0.15f, now = at + (Pick(3) ? 0.05f * part() - 0.01f : 0.0f);
                    at += (order == 1 ? -0.1f : 0.3f) * part();
                }
            }
            As<float>(put(node, u"CurrentTime")) = now;
            if (m_program.IsA(node.type->id, m_program.Find(u"OurGameAnim.AnimNodeCustomSequence")))
                As<float>(put(node, u"CurrentMoveDelta")) = Pick(3) ? 0.0f : 0.05f * part();

            const auto& weapons = m_live[m_program.Find(u"SHGame.SHInventory_Weapon")];
            ScriptObject*& weapon = As<ScriptObject*>(put(*blow, u"m_Weapon"));
            if (!weapon && !weapons.empty() && Pick(6))
                weapon = m_machine.Use(weapons[Pick(uint32_t(weapons.size()))]);
            if (Breaks())
                for (int tries = 0; tries < 30 && !(weapon && field(*weapon, u"m_Mesh") && field(*weapon, u"m_WeaponSpec")); tries++)
                    weapon = m_machine.Use(weapons[Pick(uint32_t(weapons.size()))]);
            if (weapon && Breaks()) // the hand and the bag have it too
            {
                As<ScriptObject*>(put(*weapon, u"m_Owner")) = &person;
                for (const char16_t* kind : { u"SHGame.SHPickupFactory_Weapon", u"SHGame.SHPickupStack_Weapon" }) // where it came from
                    if (const auto& places = m_live[m_program.Find(kind)]; !places.empty() && Pick(3) == 0)
                    {
                        ScriptObject& place = *m_machine.Use(places[Pick(uint32_t(places.size()))]);
                        if (place.is_template)
                            continue;
                        As<ScriptObject*>(put(*weapon, u"m_Creater")) = &place;
                        ScriptArray& all = As<ScriptArray>(put(place, u"m_Spawned"));
                        Native::ResizeArray(Native::ElementOf(m_machine, place, u"m_Spawned"), all, int32_t(Pick(4)));
                        for (int32_t i = 0; i < all.count; i++)
                        {
                            const Native::Members record = in(place, u"m_Spawned", i);
                            ScriptArray& items = record.Get<ScriptArray>(u"m_Items");
                            Native::ResizeArray(record.ElementOf(u"m_Items"), items, int32_t(Pick(4)));
                            for (int32_t k = 0; k < items.count; k++)
                                reinterpret_cast<ScriptObject**>(items.data)[k] = Pick(2) ? weapon : m_machine.Use(weapons[Pick(uint32_t(weapons.size()))]);
                            record.Get<int32_t>(u"m_Updated") = int32_t(Pick(5));
                        }
                    }
                const auto& follows = m_live[m_program.Find(u"SHGame.SHSocketRTimeData")];
                ScriptObject* const thing = field(*weapon, u"m_Mesh");
                if (ScriptObject* const its = thing ? field(*thing, u"SkeletalMesh") : nullptr; its && !follows.empty() && m_program.IsA(thing->type->id, m_program.Find(u"SHGame.SHAnimSkelMeshComponent")) && Pick(6)) // how it moves is known
                {
                    ScriptArray& data = As<ScriptArray>(put(*thing, u"SocketsData"));
                    Native::ResizeArray(Native::ElementOf(m_machine, *thing, u"SocketsData"), data, Native::Field<ScriptArray>(m_machine, *its, u"Sockets").count);
                    for (int32_t i = 0; i < data.count; i++)
                    {
                        ScriptObject& moves = *(reinterpret_cast<ScriptObject**>(data.data)[i] = m_machine.Use(follows[Pick(uint32_t(follows.size()))]));
                        As<int32_t>(put(moves, u"Index")) = i, As<Native::Vector>(put(moves, u"CurrLinVel")) = Native::Vector{ 600.0f * part() - 300.0f, 600.0f * part() - 300.0f, 600.0f * part() - 300.0f };
                    }
                }
                point.Get<ScriptObject*>(u"m_Item") = point.Get<ScriptObject*>(u"m_Weapon") = weapon;
                if (ScriptObject* const bag = field(hands, u"m_InvManager"); bag && Pick(12))
                {
                    ScriptArray& slots = As<ScriptArray>(put(*bag, u"m_Slots"));
                    bool there = false;
                    for (int32_t i = 0; i < slots.count; i++)
                        there = there || in(*bag, u"m_Slots", i).Get<ScriptObject*>(u"m_Item") == weapon;
                    if (!there && slots.count)
                        in(*bag, u"m_Slots", int32_t(Pick(uint32_t(slots.count)))).Get<ScriptObject*>(u"m_Item") = weapon;
                }
            }
            const auto& forms = m_live[m_program.Find(u"SHGame.MeleeAttackCache_WpnRecord")];
            ScriptObject*& form = As<ScriptObject*>(put(*model, u"m_WpnCacheRec"));
            if (!form && !forms.empty() && Pick(10))
                form = m_machine.Use(forms[Pick(uint32_t(forms.size()))]);
            if (form && !form->is_template)
            {
                const Native::Members kept(m_machine, Native::Inside(m_machine, *form, u"m_DmgModel").Type(), put(*form, u"m_DmgModel"));
                const int32_t count = kept.Get<ScriptArray>(u"m_Nodes").count;
                const ScriptArray& sockets = Native::Field<ScriptArray>(m_machine, *shape, u"Sockets");
                if (count > 2 && sockets.count && Pick(4) == 0) // the body itself strikes
                {
                    As<ScriptObject*>(put(*form, u"m_WpnModel")) = shape, m_body_strikes = true;
                    for (int32_t i = 0; i < count - 2; i++)
                    {
                        const int32_t socket = int32_t(Pick(uint32_t(sockets.count)));
                        const int32_t at = Native::BoneNamed(m_engine, shape, Native::Field<Native::ScriptName>(m_machine, *m_machine.Use(reinterpret_cast<ScriptObject**>(sockets.data)[socket]), u"BoneName"));
                        if (at >= 0)
                            kept.InList(u"m_Nodes", i).Get<int32_t>(u"m_SocketIndex") = socket, kept.InList(u"m_Nodes", i).Get<int32_t>(u"m_BoneIndex") = at;
                    }
                }
                Native::ResizeArray(Native::ElementOf(m_machine, *model, u"m_NData"), As<ScriptArray>(put(*model, u"m_NData")), count);
                Native::ResizeArray(Native::ElementOf(m_machine, *model, u"m_SData"), As<ScriptArray>(put(*model, u"m_SData")), kept.Get<ScriptArray>(u"m_Segments").count);
                for (int32_t i = 0; Hits() && i < kept.Get<ScriptArray>(u"m_Segments").count; i++)
                    kept.InList(u"m_Segments", i).Get<float>(u"m_Extent") = Pick(3) ? 6.0f * part() : 8.0f + 12.0f * part(); // thick ones are treated in another way
            }
            As<float>(put(*model, u"m_HitAccuracy")) = 3.0f + 20.0f * part();
            As<bool>(put(*model, u"m_AddSpecSeg")) = false;
            if (Pick(3) == 0 && !m_body_strikes) // the original does not find out where a body is that strikes
                As<bool>(put(*model, u"m_AddSpecSeg")) = true, As<Native::ScriptName>(put(*model, u"m_SocketNameSpec")) = m_machine.NameFrom(u"LeftHand");

            if (ends) // something was under way
            {
                const auto& motions = m_live[m_program.Find(u"SHGame.MeleeAttackCache_AnimRecord")];
                As<ScriptObject*>(put(*model, u"m_AnimNodeSeq")) = Pick(5) ? &node : nullptr;
                As<ScriptObject*>(put(*model, u"m_AnimCacheRec")) = Pick(3) && !motions.empty() ? m_machine.Use(motions[Pick(uint32_t(motions.size()))]) : nullptr;
                ScriptArray &places = As<ScriptArray>(put(*model, u"m_DbgTrailsS")), &found = As<ScriptArray>(put(*blow, u"m_Targets"));
                Native::ResizeArray(Native::ElementOf(m_machine, *model, u"m_DbgTrailsS"), places, int32_t(Pick(3))), Native::ResizeArray(Native::ElementOf(m_machine, *blow, u"m_Targets"), found, int32_t(Pick(3)));
                const ScriptArray& nodes = As<ScriptArray>(put(*model, u"m_NData"));
                if (nodes.count < 2) // the original would go on without end; a weapon that was swung has a form
                    As<ScriptObject*>(put(*blow, u"m_AttackAction")) = nullptr;
                for (int32_t i = 0; i < nodes.count; i++)
                    in(*model, u"m_NData", i).Get<Native::Vector>(u"m_Pos") = { part(), part(), part() };
                if (Hits()) // or the way from there would be too long for the memory of the original
                    for (int32_t i = 0; i < nodes.count; i++)
                    {
                        Native::Vector& one = in(*model, u"m_NData", i).Get<Native::Vector>(u"m_Pos");
                        const Native::Vector here = As<Native::Vector>(put(person, u"Location"));
                        one = { here.x + one.x, here.y + one.y, here.z + one.z };
                    }
            }

            // Who is near
            const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
            As<Native::Vector>(put(person, u"m_MeleeAttackTargetEnum_Center")) = Native::Vector{ at.x + 100.0f * part() - 50.0f, at.y + 100.0f * part() - 50.0f, at.z + 50.0f * part() };
            const float reach = std::initializer_list<float>{ 60.0f, 150.0f, 400.0f, 1000.0f }.begin()[Pick(4)];
            As<float>(put(person, u"m_MeleeAttackTargetEnum_Radius")) = reach;
            As<float>(put(*blow, u"m_TargetsEnumSqrRad")) = reach * reach * part();
            ScriptArray& kinds = As<ScriptArray>(put(*blow, u"m_TargetsDef"));
            for (int32_t i = 0; i < kinds.count; i++)
            {
                in(*blow, u"m_TargetsDef", i).Get<float>(u"m_WearOutCoef") = part();
                if (Pick(20) == 0)
                    in(*blow, u"m_TargetsDef", i).Get<ScriptObject*>(u"m_Class") = nullptr;
            }
            if (Hits())
                FillHits(put, person, *blow, action);
            if (ScriptObject* const cache = m_engine.blows; cache && Pick(3) == 0)
                As<int32_t>(put(*cache, u"m_OptimalCachedAnimations")) = int32_t(Pick(3));
        }

        // Makes up what the nodes of a mesh's animation tree know, and what its person does.
        std::map<Native::DefinitionId, std::vector<ScriptObject*>> m_actions; // of each class
        std::string m_acts; // what FillActions made up
        std::vector<ScriptObject*> m_uses; // SHGame.SHInteraction: what somebody does with a thing
        void ShakeMesh(ScriptObject& mesh, uint32_t round, std::vector<Put>& puts, uint32_t drawn)
        {
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            const auto put = [&](ScriptObject& to, const ObjectVariable& v) -> std::byte* {
                for (const Put& one : puts)
                    if (one.object == &to && one.variable == &v)
                        return one.value->data;
                puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                return puts.back().value->data;
            };
            const auto named = [&](ScriptObject& to, const char16_t* name) -> std::byte* { return put(to, *to.type->by_name.at({ m_world.Names().Index(name), 0 })); };
            const auto part = [&] { return 0.1f * float(Pick(11)); };
            const uint32_t much = 2 + round % 12; // how rarely something changes
            const auto text = [&](ScriptName name) { return m_world.Names().Text(name.index); };
            const auto shake = [&](ScriptObject& to, uint32_t rare) {
                for (const auto& [name, variable] : to.type->by_name)
                {
                    if (!name.number && Pick(rare))
                        continue;
                    const ObjectVariable& v = *variable;
                    const std::u16string field(text(v.name));
                    if (v.id.package == m_program.Find(u"Core.Object").package || field.starts_with(u"Node") || field.starts_with(u"bEditor") || field == u"bUseSavedPose") // there is no saved pose
                        continue;
                    const bool angle = field.find(u"Angle") != std::u16string::npos;
                    for (uint32_t k = 0; k < v.count; k++)
                    {
                        const auto real = [&] { return angle ? float(Pick(90)) : Pick(4) ? part() : Pick(2) ? -part() : 3.0f * part(); };
                        if (v.type == VariableType::Float)
                            As<float>(put(to, v) + k * v.element_size) = real();
                        else if (v.type == VariableType::Bool)
                            As<bool>(put(to, v) + k * v.element_size) = Pick(2);
                        else if (v.type == VariableType::Structure && (m_program.Path(v.structure->id) == u"Core.Object.Vector" || m_program.Path(v.structure->id) == u"Core.Object.Quat"))
                            for (uint32_t n = 0; n < v.element_size / 4; n++)
                                As<float>(put(to, v) + k * v.element_size + 4 * n) = real();
                        else if (v.type == VariableType::Byte && v.names && !v.names->names.empty())
                            As<uint8_t>(put(to, v) + k) = uint8_t(Pick(uint32_t(v.names->names.size()) - 1));
                        else if (v.type == VariableType::Array && v.element->type == VariableType::Float)
                        {
                            const ScriptArray& list = As<ScriptArray>(put(to, v));
                            for (int32_t n = 0; n < list.count; n++)
                                As<float>(list.data + 4 * n) = real();
                        }
                    }
                }
            };
            if (drawn && Pick(3) == 0)
                m_drawn = { Pick(4), std::bit_cast<uint32_t>(part()) };
            const float now = Native::Field<float>(m_machine, *Native::Steps::WorldInfo(m_engine), u"TimeSeconds");
            if (Pick(4))
                As<float>(named(mesh, u"LastRenderTime")) = now - 0.3f * float(Pick(4));
            for (const char16_t* name : { u"bTickAnimNodesWhenNotRendered", u"bUpdateSkelWhenNotRendered", u"bForceUpdateAttachmentsInTick", u"bPauseAnims", u"bUseRawData" })
                if (Pick(8) == 0)
                    As<bool>(named(mesh, name)) = Pick(2);
            for (const char16_t* name : { u"bForceRefpose", u"bOldForceRefPose", u"bDisableFaceFxTick", u"FramesPhysicsAsleep", u"ForcedLodModel" })
                if (Pick(12) == 0)
                    As<int32_t>(named(mesh, name)) = int32_t(Pick(2));
            if (Pick(3) == 0)
                As<bool>(named(mesh, u"bNeedsUpdateTransform")) = true;
            if (Pick(3) == 0)
                As<float>(named(mesh, u"GlobalAnimRateScale")) = 0.5f * float(Pick(4));

            ScriptObject* const tree = m_machine.Use(Native::Field<ScriptObject*>(m_machine, mesh, u"Animations"));
            const ScriptArray nodes = Native::Field<ScriptArray>(m_machine, mesh, u"AnimTickArray");
            std::vector<ScriptObject*> all, played;
            for (int32_t i = 0; i < nodes.count; i++)
                if (ScriptObject* node = As<ScriptObject*>(nodes.data + sizeof(ScriptObject*) * size_t(i)); node && m_to_guest.contains(node))
                {
                    all.push_back(m_machine.Use(node));
                    if (is(*node, u"Engine.AnimNodeSequence"))
                        played.push_back(node);
                }
            const ScriptArray& relevant = As<ScriptArray>(named(mesh, u"AnimTickRelevancyArray"));
            for (int32_t i = 0; i < relevant.count; i++)
                if (Pick(much) == 0)
                    As<int32_t>(relevant.data + 4 * i) = int32_t(Pick(2));
            // One or two groups of animations that go on together
            const ScriptName together{ m_world.Names().Index(u"Engine"), 0 };
            const bool groups = Pick(2) && tree && is(*tree, u"Engine.AnimTree");
            if (groups)
            {
                const ObjectVariable& v = *tree->type->by_name.at({ m_world.Names().Index(u"AnimGroups"), 0 });
                ScriptArray& list = As<ScriptArray>(put(*tree, v));
                Native::ResizeArray(*v.element, list, list.count + 1);
                const Native::Members group(m_machine, *v.element->structure, list.data + size_t(list.count - 1) * v.element->element_size);
                group.Get<ScriptName>(u"GroupName") = together, group.Get<float>(u"RateScale") = 0.5f * float(Pick(4)), group.Get<float>(u"SynchPctPosition") = part();
                for (const char16_t* one : { u"SynchMaster", u"NotifyMaster" })
                    if (Pick(2) && !played.empty())
                        group.Get<ScriptObject*>(one) = played[Pick(uint32_t(played.size()))];
            }
            for (ScriptObject* node : all)
            {
                shake(*node, 3 * much);
                const auto has = [&](const char16_t* name) { return node->type->by_name.contains({ m_world.Names().Index(name), 0 }); };
                const auto number = [&](const char16_t* name, int32_t least, int32_t most) {
                    if (has(name) && node->type->by_name.at({ m_world.Names().Index(name), 0 })->type == VariableType::Int && Pick(much) == 0)
                        As<int32_t>(named(*node, name)) = least + int32_t(Pick(uint32_t(std::max(1, most - least + 1))));
                };
                int32_t count = 0;
                if (has(u"Children"))
                {
                    const ObjectVariable& v = *node->type->by_name.at({ m_world.Names().Index(u"Children"), 0 });
                    count = As<ScriptArray>(node->data + v.offset).count;
                    if (Pick(much) == 0 && count && !is(*node, u"Engine.AnimTree")) // without any weight the whole tree has no pose
                    {
                        const ScriptArray& children = As<ScriptArray>(put(*node, v));
                        for (int32_t k = 0; k < children.count; k++)
                            if (Pick(2))
                                Native::Members(m_machine, *v.element->structure, children.data + size_t(k) * v.element->element_size).Get<float>(u"Weight") = part();
                    }
                }
                number(u"ActiveChildIndex", 0, count - 1), number(u"PendingChildIndex", 0, count - 1), number(u"LastChannel", 0, count - 1), number(u"ActiveChild", 0, count - 1);
                number(u"CurrentStrafeZone", -1, 3), number(u"NodeInitTag", 0, 3);
                if (has(u"PreviousPawnRotation") && Pick(2))
                    As<Native::Rotator>(named(*node, u"PreviousPawnRotation")) = { int32_t(Pick(2000)), int32_t(Pick(65536)), 0 };
                if (has(u"LocomotionStyle") && Pick(2))
                    As<ScriptObject*>(named(*node, u"LocomotionStyle")) = nullptr;
                if (has(u"SynchGroupName") && groups && Pick(2))
                    As<ScriptName>(named(*node, u"SynchGroupName")) = together;
                if (ScriptObject* sequence = has(u"AnimSeq") ? Native::Field<ScriptObject*>(m_machine, *node, u"AnimSeq") : nullptr; sequence && Pick(3))
                {
                    const float length = Native::Field<float>(m_machine, *m_machine.Use(sequence), u"SequenceLength");
                    As<float>(named(*node, u"CurrentTime")) = Pick(3) ? length * part() : Pick(2) ? 0.0f : length - 0.01f;
                    As<bool>(named(*node, u"bPlaying")) = Pick(4) != 0;
                    if (Pick(3) == 0)
                        As<float>(named(*node, u"Rate")) = 0.5f * float(Pick(6)) - 1.0f;
                }
                if (has(u"CustomSequenceQueue") && Pick(3) == 0)
                {
                    const ObjectVariable& v = *node->type->by_name.at({ m_world.Names().Index(u"CustomSequenceQueue"), 0 });
                    ScriptArray& list = As<ScriptArray>(put(*node, v));
                    Native::ResizeArray(*v.element, list, int32_t(Pick(4)));
                    for (int32_t k = 0; k < list.count; k++)
                    {
                        const Native::Members one(m_machine, *v.element->structure, list.data + size_t(k) * v.element->element_size);
                        one.Get<float>(u"CurrentTime") = part(), one.Get<float>(u"PreviousTime") = part(), one.Get<bool>(u"bPlaying") = Pick(4) != 0, one.Get<float>(u"BlendTime2Go") = 0.02f * float(Pick(6));
                    }
                    As<bool>(named(*node, u"bUseBlendingQueue")) = true;
                }
                if (has(u"OldAnimSeq") && Pick(6) == 0)
                    As<ScriptObject*>(named(*node, u"OldAnimSeq")) = Native::Field<ScriptObject*>(m_machine, *node, u"AnimSeq");
                if (is(*node, u"OurGameAnim.AnimStageNode") && Pick(2))
                {
                    const ObjectVariable& v = *node->type->by_name.at({ m_world.Names().Index(u"ActiveChild"), 0 });
                    ScriptArray& list = As<ScriptArray>(put(*node, v));
                    if (Pick(2) || !list.count)
                        Native::ResizeArray(*v.element, list, int32_t(Pick(5)));
                    const ScriptArray branches = Native::Field<ScriptArray>(m_machine, *node, u"Children");
                    for (int32_t k = 0; k < list.count; k++)
                    {
                        const Native::Members one(m_machine, *v.element->structure, list.data + size_t(k) * v.element->element_size);
                        std::vector<std::pair<int32_t, int32_t>> there;
                        for (int32_t b = 0; b < branches.count; b++)
                            if (ScriptObject* branch = Native::InList(m_machine, *node, u"Children", branches, b).Get<ScriptObject*>(u"Anim"); branch && is(*m_machine.Use(branch), u"OurGameAnim.AnimSubTreeNode"))
                                for (int32_t n = 0; n < Native::Field<ScriptArray>(m_machine, *branch, u"Children").count; n++)
                                    there.push_back({ b, n });
                        if (there.empty())
                            break;
                        std::tie(one.Get<int32_t>(u"Index"), one.Get<int32_t>(u"LinkIndex")) = there[Pick(uint32_t(there.size()))];
                        one.Get<float>(u"BlendTime") = 0.03f * float(Pick(8)), one.Get<float>(u"BlendWeight") = part(), one.Get<float>(u"TargetWeight") = Pick(3) ? 1.0f : 0.0f, one.Get<uint8_t>(u"BlendType") = uint8_t(Pick(7));
                    }
                }
            }
            const ScriptArray controls = Native::Field<ScriptArray>(m_machine, mesh, u"SkelControlTickArray");
            for (int32_t i = 0; i < controls.count; i++)
                if (ScriptObject* one = As<ScriptObject*>(controls.data + sizeof(ScriptObject*) * size_t(i)); one && m_to_guest.contains(one))
                    shake(*m_machine.Use(one), 2 * much);
            if (ScriptObject* person = Native::Field<ScriptObject*>(m_machine, mesh, u"Owner"); person && m_to_guest.contains(person) && is(*m_machine.Use(person), u"Engine.Pawn"))
            {
                if (Pick(2))
                    As<Native::Vector>(named(*person, u"Velocity")) = { 60.0f * part() - 200.0f, 80.0f * part() * 10.0f - 300.0f, 0.0f };
                if (Pick(3) == 0)
                    As<Native::Vector>(named(*person, u"Acceleration")) = { 600.0f * part(), 80.0f * part(), 0.0f };
                if (Pick(2))
                    As<Native::Rotator>(named(*person, u"Rotation")) = { 0, int32_t(Pick(65536)), 0 };
                if (Pick(3) == 0)
                    As<int32_t>(named(*person, u"Health")) = int32_t(Pick(120));
                if (is(*person, u"SHGame.SHPawn"))
                {
                    if (Pick(4))
                        As<Native::Vector>(named(*person, u"MoveVelocity")) = { 400.0f * part() - 200.0f, 400.0f * part() - 200.0f, 10.0f * part() };
                    if (Pick(4) == 0)
                        As<bool>(named(*person, u"bNormalizedMoveVelocity")) = Pick(2);
                    for (const char16_t* name : { u"m_Stamina", u"m_CombatStamina", u"ScareLevel" })
                        if (Pick(2))
                            As<float>(named(*person, name)) = part();
                }
            }
        }

        decltype(Native::EngineState::strikes) m_strikes{}; // as the game thought them up
        struct Deed
        {
            ScriptObject *action = nullptr, *stage = nullptr, *branch = nullptr, *node = nullptr; // what is asked of a person, and an animation that is over
            ScriptObject* attack = nullptr; // a state that moves its person after all else
            bool with_bones = false, at_door = false, at_point = false, shoots = false, fights = false, on_path = false, rides = false, pushes = false;
            ScriptObject* pushed = nullptr; // a heavy thing, which has a frame of its own
            ScriptObject *hurt = nullptr, *blow = nullptr;
            ScriptObject* hands = nullptr; // whose blow goes on
            Doings doings;
            uint32_t turns = 0;
            std::vector<ScriptObject*> strikes; // the blows of both hands
            struct Wearing
            {
                int32_t hand;
                ScriptObject* weapon;
                Native::Wear wear;
            };
            std::vector<std::pair<ScriptObject*, ScriptObject*>> loads; // what shoots, and a weapon for it
            std::vector<Wearing> wears; // weapons that wear off without a blow
            bool at_self = false, stops = false; // it is made to look for its own person, and to stop when it hits
            ScriptObject *note = nullptr, *noted = nullptr; // a note in an animation, and the node that comes to it
            std::vector<std::pair<ScriptObject*, ScriptObject*>> brought; // states, and the actions whose animation sets they play
            std::string told;
        };
        // A person who stands or moves, with everything that their states look at made up
        Deed MixStates(ScriptObject& mesh, uint32_t round, std::vector<Put>& puts)
        {
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                for (const Put& one : puts)
                    if (one.object == &to && one.variable == &v)
                        return one.value->data;
                puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                return puts.back().value->data;
            };
            const auto field = [&](ScriptObject& o, const char16_t* name) { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, o, name)); };
            const auto part = [&] { return 0.1f * float(Pick(11)); };
            const auto way_to = [&](float most) { return Native::Vector{ most * (2.0f * part() - 1.0f), most * (2.0f * part() - 1.0f), Pick(4) ? 0.0f : most * part() }; };
            const auto direction = [&] {
                const float angle = 0.1f * float(Pick(63));
                return Native::Vector{ std::cos(angle), std::sin(angle), 0.0f };
            };
            const auto class_of = [&](const char16_t* name) {
                const Native::DefinitionId id = m_program.Find(name);
                return m_world.Refer(id.package, id.object);
            };
            if (m_actions.empty())
                for (const auto& [address, object] : m_by_address)
                {
                    if (!object->type || !m_to_guest.contains(object) || m_to_guest.at(object) != address)
                        continue;
                    if (is(*object, u"OurGameFramework.ActorAction"))
                        m_actions[object->type->id].push_back(object);
                    else if (is(*object, u"SHGame.SHInteraction"))
                        m_uses.push_back(object);
                }
            const auto any_action = [&](const char16_t* cls) -> ScriptObject* {
                std::vector<const std::vector<ScriptObject*>*> all;
                for (const auto& [type, objects] : m_actions)
                    if (m_program.IsA(type, m_program.Find(cls)))
                        all.push_back(&objects);
                if (all.empty())
                    return nullptr;
                const auto& some = *all[Pick(uint32_t(all.size()))];
                ScriptObject* const one = m_machine.Use(some[Pick(uint32_t(some.size()))]);
                if (std::any_of(puts.begin(), puts.end(), [&](const Put& before) { return before.object == one; }))
                    return nullptr; // nobody is asked twice for the same
                As<int32_t>(put(*one, u"m_Status")) = Pick(3) ? 0 : int32_t(Pick(5));
                return one;
            };
            ScriptObject& person = *field(mesh, u"Owner");
            const auto weapon_name = [&] { // as sets of animations are called
                static constexpr const char16_t* kNames[] = { u"None", u"NoWeapon", u"DefaultWeapon", u"FlashlightOff" };
                const ScriptArray* const known = m_engine.animations ? &Native::Field<ScriptArray>(m_machine, *m_engine.animations, u"m_ItemRecords") : nullptr;
                if (!known || !known->count || Pick(4) == 0)
                    return m_machine.NameFrom(kNames[Pick(uint32_t(std::size(kNames)))]);
                return m_machine.NameFrom(Native::InList(m_machine, *m_engine.animations, u"m_ItemRecords", *known, int32_t(Pick(uint32_t(known->count)))).Get<std::u16string>(u"m_ItemID"));
            };
            const auto any_item = [&]() -> ScriptObject* {
                static constexpr const char16_t* kItems[] = { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_WeaponFlashlight", u"SHGame.SHInventory" };
                std::vector<ScriptObject*> items;
                for (ScriptObject* one : m_live[m_program.Find(kItems[Pick(3)])])
                    if (field(*m_machine.Use(one), u"m_Definition"))
                        items.push_back(one);
                return items.empty() || Pick(4) == 0 ? nullptr : items[Pick(uint32_t(items.size()))];
            };
            // A set of animations and the name of one of them
            const auto movement = [&](ScriptObject& to, const char16_t* list, std::initializer_list<const char16_t*> names) {
                std::vector<ScriptObject*> sets; // mostly those that the mesh knows already
                const auto add = [&](const ScriptArray& all) {
                    for (int32_t k = 0; k < all.count; k++)
                        if (ScriptObject* one = reinterpret_cast<ScriptObject**>(all.data)[k])
                            sets.push_back(one);
                };
                if (Pick(6) == 0)
                    sets = m_live[m_program.Find(u"Engine.AnimSet")];
                else
                    add(Native::Field<ScriptArray>(m_machine, mesh, u"AnimSets"));
                ScriptObject* const set = sets.empty() ? nullptr : m_machine.Use(sets[Pick(uint32_t(sets.size()))]);
                const bool brings = list && Pick(4);
                if (list)
                {
                    As<ScriptArray>(put(to, list));
                    const Put& last = *std::find_if(puts.begin(), puts.end(), [&](const Put& one) { return one.object == &to && one.variable == to.type->by_name.at({ m_world.Names().Index(list), 0 }); });
                    ScriptArray& all = As<ScriptArray>(last.value->data);
                    Native::ResizeArray(*last.variable->element, all, brings ? int32_t(1 + Pick(2)) : 0);
                    for (int32_t k = 0; k < all.count; k++)
                        reinterpret_cast<ScriptObject**>(all.data)[k] = k ? nullptr : set;
                }
                for (const char16_t* name : names)
                {
                    const ScriptArray* const all = set ? &Native::Field<ScriptArray>(m_machine, *set, u"Sequences") : nullptr;
                    ScriptObject* const one = all && all->count ? m_machine.Use(reinterpret_cast<ScriptObject**>(all->data)[Pick(uint32_t(all->count))]) : nullptr;
                    As<Native::ScriptName>(put(to, name)) = one && Pick(8) ? Native::Field<Native::ScriptName>(m_machine, *one, u"SequenceName") : Native::ScriptName{};
                }
            };
            // Whom somebody fights with. No level has a second character awake, so it is a pattern for one, with the tree of the pattern of a mesh.
            const auto enemy = [&]() -> ScriptObject* {
                ScriptObject* const pattern = m_machine.Use(m_machine.DefaultObject(class_of(m_program.Path(person.type->id).c_str())));
                ScriptObject* const body = pattern ? field(*pattern, u"Mesh") : nullptr;
                std::vector<ScriptObject*> trees;
                for (ScriptObject* one : m_live[m_program.Find(u"OurGameAnim.CustomAnimTree")])
                    if (one != field(mesh, u"Animations"))
                        trees.push_back(m_machine.Use(one));
                if (!body || trees.empty())
                    return nullptr;
                ScriptObject& tree = *trees[Pick(uint32_t(trees.size()))];
                As<ScriptObject*>(put(*body, u"Animations")) = &tree, As<ScriptObject*>(put(*body, u"Owner")) = pattern;
                As<Native::Vector>(put(*pattern, u"Location")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(100.0f);
                As<Native::Rotator>(put(*pattern, u"Rotation")) = { 0, int32_t(Pick(65536)) - 32768, 0 };
                return pattern;
            };
            const auto fill = [&](ScriptObject& to, const char16_t* list, const std::vector<ScriptObject*>& with) {
                put(to, list);
                const Put& last = *std::find_if(puts.begin(), puts.end(), [&](const Put& one) { return one.object == &to && one.variable == to.type->by_name.at({ m_world.Names().Index(list), 0 }); });
                ScriptArray& all = As<ScriptArray>(last.value->data);
                Native::ResizeArray(*last.variable->element, all, int32_t(with.size()));
                std::copy(with.begin(), with.end(), reinterpret_cast<ScriptObject**>(all.data));
            };
            // Things with bones that may move together with the person
            const auto things = [&] {
                std::vector<ScriptObject*> found, all;
                for (ScriptObject* one : m_live[m_program.Find(u"OurGameAnim.AnimSkelMeshComponent")])
                    if (ScriptObject* const owner = one == &mesh ? nullptr : field(*m_machine.Use(one), u"Owner"); owner && is(*m_machine.Use(owner), u"SHGame.SHSkeletalMeshActor") && m_to_guest.contains(owner))
                        all.push_back(one);
                for (uint32_t k = all.empty() || Pick(2) ? 0 : 1 + Pick(2); k; k--)
                    found.push_back(all[Pick(uint32_t(all.size()))]);
                return found;
            };
            Deed deed;
            // A heavy thing to push. No level that was looked at has one, so it is their pattern, without its mesh: solid bodies are another library's here.
            const auto pushable = [&]() -> ScriptObject* {
                ScriptObject* const thing = m_machine.Use(m_machine.DefaultObject(class_of(u"SHGame.PushableObject")));
                const auto& sounds = m_live[m_program.Find(u"SHGame.SHAudioComponent")];
                if (!thing || !m_to_guest.contains(thing) || sounds.empty())
                    return nullptr;
                if (deed.pushed)
                    return thing;
                deed.pushed = thing;
                As<ScriptObject*>(put(*thing, u"m_SkelMesh")) = nullptr;
                ScriptObject& sound = *m_machine.Use(sounds[Pick(uint32_t(sounds.size()))]);
                As<ScriptObject*>(put(*thing, u"m_AudioComponent")) = &sound;
                for (const char16_t* flag : { u"bWasPlaying", u"bFinished" })
                    As<bool>(put(sound, flag)) = Pick(2);
                As<float>(put(sound, u"PitchMultiplier")) = 0.5f + part();
                for (const char16_t* flag : { u"m_IsRolling", u"m_WasDisabled", u"m_IsMoving", u"m_IsRotating", u"bPhysMoveEnabled" })
                    As<bool>(put(*thing, flag)) = Pick(3) == 0;
                As<float>(put(*thing, u"m_MaterialCheckTime")) = 0.1f * part(), As<float>(put(*thing, u"m_SpeedCoef")) = 1.5f * part() - 0.1f;
                const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
                As<Native::Vector>(put(*thing, u"Location")) = at + way_to(150.0f) + Native::Vector{ 0.0f, 0.0f, -80.0f }, As<Native::Vector>(put(*thing, u"PrevLocation")) = at + way_to(150.0f);
                As<Native::Rotator>(put(*thing, u"Rotation")) = { Pick(3) ? 0 : int32_t(Pick(4000)) - 2000, int32_t(Pick(65536)) - 32768, Pick(3) ? 0 : int32_t(Pick(4000)) - 2000 };
                As<Native::Vector>(put(*thing, u"Velocity")) = Pick(4) ? way_to(Pick(2) ? 100.0f : 3.0f) : Native::Vector{};
                const Native::Members ways(m_machine, Native::Inside(m_machine, *thing, u"m_Movenment").Type(), put(*thing, u"m_Movenment"));
                for (const char16_t* flag : { u"m_Rotation", u"m_TranslationX", u"m_TranslationY" })
                    ways.Get<bool>(flag) = Pick(3) != 0;
                ways.Get<float>(u"m_AnimSpeed") = Pick(4) ? 2.0f * part() : 6.0f;
                return thing;
            };
            const auto with_details = [&](ScriptObject* one) -> ScriptObject* {
                if (!one)
                    return nullptr;
                if (is(*one, u"SHGame.PawnActionWeaponChanged"))
                    As<ScriptObject*>(put(*one, u"m_Weapon")) = any_item();
                if (is(*one, u"SHGame.PawnActionPickUp"))
                {
                    ScriptObject* const item = As<ScriptObject*>(put(*one, u"m_Item")) = any_item();
                    const auto& places = m_live[m_program.Find(u"Engine.Actor")];
                    if (item && Pick(4))
                        As<ScriptObject*>(put(*item, u"m_Owner")) = Pick(3) ? places[Pick(uint32_t(places.size()))] : &person;
                    As<int32_t>(put(*one, u"m_AttachIndex")) = int32_t(Pick(2));
                    for (const char16_t* flag : { u"m_KeepInHand", u"m_Unequip", u"m_KeepAnimSet" })
                        As<bool>(put(*one, flag)) = Pick(3) == 0;
                }
                for (const char16_t* text : { u"m_ItemName", u"m_ItemID" }) // equipping, or changing for another thing
                    if (const auto found = one->type->by_name.find({ m_world.Names().Index(text), 0 }); found == one->type->by_name.end() || found->second->type != VariableType::String)
                        continue;
                    else if (ScriptObject* item = any_item(); item && Pick(2))
                        As<std::u16string>(put(*one, text)) = Native::Inside(m_machine, *field(*item, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID");
                    else
                        As<std::u16string>(put(*one, text)) = m_world.Names().Text(weapon_name());
                if (is(*one, u"SHGame.PawnActionActionPointUse"))
                {
                    if (m_uses.empty())
                        return nullptr;
                    ScriptObject& use = *m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]);
                    As<ScriptObject*>(put(*one, u"m_Desc")) = &use;
                    const auto& places = m_live[m_program.Find(Pick(4) ? u"SHGame.ActionPoint2" : u"SHGame.SHPickup")];
                    ScriptObject* const place = As<ScriptObject*>(put(use, u"m_Target")) = places.empty() || Pick(6) == 0 ? nullptr : m_machine.Use(places[Pick(uint32_t(places.size()))]);
                    As<ScriptObject*>(put(use, u"m_Instigator")) = Pick(6) ? &person : nullptr, As<uint8_t>(put(use, u"m_ID")) = uint8_t(Pick(3) ? 1 + Pick(6) : Pick(24));
                    if (place && place->type->by_name.contains({ m_world.Names().Index(u"m_ActiveCompIndex"), 0 }))
                    {
                        const ScriptArray& list = Native::Field<ScriptArray>(m_machine, *place, u"m_CompList");
                        const int32_t parts = list.count;
                        for (int32_t k = 0; k < parts; k++)
                            if (ScriptObject* const one_way = m_machine.Use(reinterpret_cast<ScriptObject**>(list.data)[k]); one_way && !field(*one_way, u"m_Owner"))
                                return nullptr;
                        As<ScriptObject*>(put(*place, u"m_CurrInteraction")) = Pick(5) && parts ? &use : nullptr;
                        As<int32_t>(put(*place, u"m_ActiveCompIndex")) = parts ? int32_t(Pick(uint32_t(parts))) : -1;
                    }
                    movement(*one, u"m_AnimSets", { u"AnimName", u"CustomIdle" });
                    if (Pick(3) == 0)
                        As<Native::ScriptName>(put(*one, Pick(3) ? u"CustomIdle" : u"AnimName")) = {};
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
                    As<Native::Vector>(put(*one, u"m_StartPos")) = at + way_to(Pick(3) == 0 ? 6.0f : Pick(2) ? 60.0f : 300.0f) + Native::Vector{ 0.0f, 0.0f, Pick(2) ? -84.0f : -80.0f };
                    const float ahead = float(As<Native::Rotator>(put(person, u"Rotation")).yaw) * 0x1.921fb6p-14f;
                    As<Native::Vector>(put(*one, u"m_StartDir")) = Pick(3) ? direction() : Native::Vector{ std::cos(ahead), std::sin(ahead), 0.0f };
                    for (const char16_t* flag : { u"bDoNotFinish", u"SnapToTerrain", u"DisableActorCollision", u"DisableWorldCollision", u"bActivateRightHandAnim" })
                        As<bool>(put(*one, flag)) = Pick(2);
                    As<bool>(put(*one, u"InstantTeleportOnEntryPosition")) = Pick(5) == 0;
                    for (const char16_t* time : { u"AnimationBlendTime", u"AnimationIdleBlendTime" })
                        As<float>(put(*one, time)) = Pick(3) ? 0.5f * part() : 0.0f;
                    As<float>(put(*one, u"ApproachSpeed")) = Pick(3) ? 200.0f * part() + 1.0f : 0.0f, As<float>(put(*one, u"NewPawnCylinderRadius")) = Pick(4) ? 30.0f * part() : 0.0f, As<float>(put(*one, u"StartAnimRate")) = part();
                    fill(*one, u"OtherMeshes", things());
                }
                else if (is(*one, u"SHGame.PawnActionRideEnter"))
                {
                    std::vector<ScriptObject*> rides; // things with bones
                    for (ScriptObject* other : m_live[m_program.Find(u"Engine.SkeletalMeshActor")])
                        rides.push_back(other);
                    if (rides.empty())
                        return nullptr;
                    ScriptObject& ride = *m_machine.Use(rides[Pick(uint32_t(rides.size()))]);
                    As<ScriptObject*>(put(*one, u"m_RideActor")) = &ride;
                    Native::ScriptName& point = As<Native::ScriptName>(put(*one, u"m_RideActorSocketName")) = Pick(6) ? weapon_name() : Native::ScriptName{};
                    if (ScriptObject *const body = field(ride, u"CollisionComponent"), *const shape = body && is(*body, u"Engine.SkeletalMeshComponent") ? field(*body, u"SkeletalMesh") : nullptr; shape && Pick(8))
                    {
                        const ScriptArray& sockets = Native::Field<ScriptArray>(m_machine, *m_machine.Use(shape), u"Sockets");
                        const auto& bones = Native::SkeletonOf(m_engine, shape).bones;
                        if (sockets.count && Pick(2))
                            point = Native::Field<Native::ScriptName>(m_machine, *m_machine.Use(reinterpret_cast<ScriptObject**>(sockets.data)[Pick(uint32_t(sockets.count))]), u"SocketName");
                        else if (!bones.empty())
                            point = bones[Pick(uint32_t(bones.size()))];
                    }
                    if (const ScriptArray& sets = Native::Field<ScriptArray>(m_machine, mesh, u"AnimSets"); Pick(2) && sets.count)
                        fill(*one, u"m_AnimSets", { reinterpret_cast<ScriptObject**>(sets.data)[Pick(uint32_t(sets.count))] });
                }
                else if (is(*one, u"SHGame.PawnActionTrajectoryEnter"))
                {
                    const auto& places = m_live[m_program.Find(u"SHGame.ActionPoint2_Trajectory")];
                    if (m_uses.empty() || places.empty())
                        return nullptr;
                    ScriptObject& use = *m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]);
                    As<ScriptObject*>(put(*one, u"m_Desc")) = &use;
                    ScriptObject& place = *m_machine.Use(places[Pick(uint32_t(places.size()))]);
                    As<ScriptObject*>(put(use, u"m_Target")) = &place, As<bool>(put(place, u"m_XCamUse")) = Pick(4) != 0;
                    std::vector<ScriptObject*> points;
                    for (ScriptObject* other : places)
                        if (other == &place || Pick(2))
                        {
                            const ScriptArray& path = Native::Field<ScriptArray>(m_machine, *m_machine.Use(other), u"m_Path");
                            for (int32_t k = 0; k < path.count; k++)
                                points.push_back(m_machine.Use(reinterpret_cast<ScriptObject**>(path.data)[k]));
                        }
                    fill(*one, u"m_Path", points);
                    Native::Vector next = As<Native::Vector>(put(person, u"Location")) + way_to(80.0f) + Native::Vector{ 0.0f, 0.0f, Pick(3) ? -84.0f : 100.0f * part() - 100.0f }, way = direction();
                    if (points.empty())
                        return nullptr;
                    if (Pick(3) == 0) // where the level has it
                        As<Native::Vector>(put(person, u"Location")) = Native::Field<Native::Vector>(m_machine, *points[0], u"Location") + way_to(60.0f) + Native::Vector{ 0.0f, 0.0f, 84.0f };
                    else
                        for (ScriptObject* point : points)
                        {
                            const float length = 200.0f * part() * part();
                            As<Native::Vector>(put(*point, u"Location")) = next, As<Native::Rotator>(put(*point, u"Rotation")) = { 0, int32_t(Pick(65536)) - 32768, 0 };
                            next = next + Native::Vector{ way.x * length, way.y * length, 20.0f * part() - 10.0f }, way = Pick(2) ? way : direction();
                        }
                    for (ScriptObject* point : points)
                        As<bool>(put(*point, u"bBalancingSegmentPart")) = Pick(5) != 0;
                    movement(*one, u"m_AnimSets", { u"m_Enter", u"m_Idle", u"m_IdleLeft", u"m_IdleRight", u"m_Forward", u"m_ForwardLeft", u"m_ForwardRight", u"m_Backward", u"m_BackwardLeft", u"m_BackwardRight", u"m_FallLeft", u"m_FallRight", u"m_Death" });
                    for (const char16_t* flag : { u"m_FixRightHand", u"m_SnapToTerrain", u"m_TeleportOnEntryPosition", u"m_CollideWithActors", u"m_CollideWithWorld" })
                        As<bool>(put(*one, flag)) = Pick(2);
                    As<bool>(put(*one, u"m_ShouldBalance")) = Pick(4) != 0;
                    As<Native::Vector>(put(*one, u"m_StartPos")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(60.0f) + Native::Vector{ 0.0f, 0.0f, -80.0f }, As<Native::Vector>(put(*one, u"m_StartDir")) = direction();
                    As<float>(put(*one, u"m_NewPawnCylinderRadius")) = Pick(4) ? 30.0f * part() : 0.0f, As<float>(put(*one, u"m_NewPawnCylinderHeight")) = Pick(4) ? 90.0f * part() : 0.0f;
                    As<float>(put(*one, u"m_BalanceChangeSpeed")) = 2.0f * part(), As<float>(put(*one, u"m_BalanceChangeMinTime")) = part(), As<float>(put(*one, u"m_BalanceChangeMaxTime")) = 1.0f + part(), As<float>(put(*one, u"m_FallTimeout")) = part();
                }
                else if (is(*one, u"SHGame.PawnActionPushStart"))
                {
                    ScriptObject* const thing = pushable();
                    if (m_uses.empty() || !thing)
                        return nullptr;
                    ScriptObject& use = *m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]);
                    As<ScriptObject*>(put(*one, u"m_Desc")) = &use, As<ScriptObject*>(put(use, u"m_Target")) = thing, As<ScriptObject*>(put(use, u"m_Instigator")) = &person;
                    As<Native::Vector>(put(*one, u"m_StartPos")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(60.0f) + Native::Vector{ 0.0f, 0.0f, -80.0f };
                    As<Native::Vector>(put(*one, u"m_StartDir")) = direction();
                }
                else if (is(*one, u"SHGame.PawnActionInteraction"))
                {
                    const auto& doors = m_live[m_program.Find(u"SHGame.Door")];
                    if (m_uses.empty() || doors.empty())
                        return nullptr;
                    ScriptObject& use = *m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]);
                    As<ScriptObject*>(put(*one, u"m_Desc")) = &use;
                    ScriptObject& door = *m_machine.Use(As<ScriptObject*>(put(use, u"m_Target")) = doors[Pick(uint32_t(doors.size()))]);
                    As<uint8_t>(put(door, u"LockState")) = uint8_t(Pick(4) ? 1 : 0);
                    if (Pick(2)) // the person is there already
                        As<Native::Vector>(put(person, u"Location")) = Native::Field<Native::Vector>(m_machine, door, u"Location") + way_to(90.0f) + Native::Vector{ 0.0f, 0.0f, 90.0f };
                    As<Native::Vector>(put(*one, u"m_StartPos")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(60.0f) + Native::Vector{ 0.0f, 0.0f, -80.0f };
                    As<Native::Vector>(put(*one, u"m_StartDir")) = direction();
                    for (const char16_t* kind : { u"m_OpenType", u"m_CloseType" })
                        if (one->type->by_name.contains({ m_world.Names().Index(kind), 0 }))
                            As<uint8_t>(put(*one, kind)) = uint8_t(Pick(6) ? 1 + Pick(2) : 0);
                }
                if (is(*one, u"SHGame.PawnActionTrajectoryLeave"))
                    movement(*one, nullptr, { u"m_AnimLeave" });
                if (is(*one, u"SHGame.PawnActionPeek"))
                    As<float>(put(*one, u"m_Progress")) = part();
                if (is(*one, u"SHGame.PawnActionSwapItem"))
                    As<bool>(put(*one, u"m_Instant")) = Pick(3) == 0;
                if (is(*one, u"SHGame.PawnActionReload"))
                    As<bool>(put(*one, u"m_AllAtOnce")) = Pick(2), As<int32_t>(put(*one, u"m_AmmoAmout")) = int32_t(1 + Pick(4));
                if (is(*one, u"SHGame.PawnActionStartStun"))
                    As<uint8_t>(put(*one, u"m_StunType")) = uint8_t(Pick(2)), As<bool>(put(*one, u"bWeaponDropped")) = Pick(2);
                if (is(*one, u"SHGame.PawnActionSetProgress"))
                    As<float>(put(*one, u"m_Progress")) = 2.0f * part() - 0.5f, As<int32_t>(put(*one, u"m_Phase")) = int32_t(Pick(3));
                if (is(*one, u"SHGame.PawnActionStartProgress"))
                {
                    movement(*one, nullptr, { u"ProgressAnim0", u"ProgressAnim1", u"ProgressIdle0", u"ProgressIdle1" });
                    As<uint8_t>(put(*one, u"AnimProgressType")) = uint8_t(Pick(4)), As<uint8_t>(put(*one, u"AttachmentType")) = uint8_t(Pick(3));
                    static constexpr const char16_t* kBones[] = { u"RightHand", u"LeftHand", u"Hips", u"None" };
                    As<Native::ScriptName>(put(*one, u"AttachmentBone")) = m_machine.NameFrom(kBones[Pick(4)]);
                    fill(*one, u"OtherMeshes", things());
                }
                if (is(*one, u"SHGame.PawnActionStartCloseCombat"))
                    As<ScriptObject*>(put(*one, u"m_Enemy")) = enemy();
                if (is(*one, u"SHGame.PawnActionStopCloseCombat"))
                    As<uint8_t>(put(*one, u"Status")) = uint8_t(Pick(2)), As<uint8_t>(put(*one, u"CloseCombatEnd")) = uint8_t(Pick(6) == 0);
                if (is(*one, u"SHGame.PawnActionGesture"))
                    movement(*one, u"m_AnimSets", { u"m_Animation" }), As<bool>(put(*one, u"bDoNotFinish")) = Pick(2), As<bool>(put(*one, u"bFullBodyAnim")) = Pick(2);
                if (is(*one, u"SHGame.PawnActionHidespotEnter"))
                {
                    movement(*one, u"m_AnimSets", { u"m_AnimName", u"m_AnimNameIdle" });
                    As<Native::Vector>(put(*one, u"m_StartPos")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(100.0f);
                    As<Native::Vector>(put(*one, u"m_StartDir")) = way_to(1.0f), As<bool>(put(*one, u"m_SnapToTerrain")) = Pick(2);
                }
                if (is(*one, u"SHGame.PawnActionHidespotLeave") || is(*one, u"SHGame.PawnActionHidespotTakenOut"))
                    movement(*one, nullptr, { u"m_AnimName" });
                for (const char16_t* name : { u"m_DesiredDirection", u"m_Direction" })
                    if (one->type->by_name.contains({ m_world.Names().Index(name), 0 }))
                        As<Native::Vector>(put(*one, name)) = Pick(6) ? direction() : way_to(3.0f);
                if (is(*one, u"SHGame.PawnActionAttackStandard"))
                {
                    const auto& others = m_live[m_program.Find(Pick(2) ? u"SHGame.SHPawn" : u"Engine.Actor")];
                    As<uint8_t>(put(*one, u"m_Type")) = uint8_t(Pick(3)), As<float>(put(*one, u"m_PredictionTime")) = part();
                    As<ScriptObject*>(put(*one, u"m_Target")) = Pick(3) && !others.empty() ? others[Pick(uint32_t(others.size()))] : nullptr;
                    As<Native::Vector>(put(*one, u"m_TargetPosition")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(Pick(3) ? 300.0f : 5000.0f);
                    if (ScriptObject* const target = As<ScriptObject*>(put(*one, u"m_Target")); target && target != &person && Pick(4)) // near by
                        As<Native::Vector>(put(*target, u"Location")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(200.0f);
                    for (const char16_t* flag : { u"m_SwingPhase", u"m_IsBeingProcessed", u"m_Finishing" })
                        As<bool>(put(*one, flag)) = Pick(4) == 0;
                    for (const char16_t* by : { u"m_AnimSpeedCoef", u"m_AnimShiftCoef" })
                        As<float>(put(*one, by)) = Pick(4) ? 0.5f + part() : 0.0f;
                    As<float>(put(*one, u"m_WpnReachDiff")) = 60.0f * part() - 30.0f, As<float>(put(*one, u"m_PowerAttackCharge")) = part();
                }
                if (is(*one, u"SHGame.PawnActionAttack"))
                    As<bool>(put(*one, u"m_BreakableByDamage")) = Pick(2), As<bool>(put(*one, u"m_StoppedDueToCollision")) = Pick(12) == 0;
                if (is(*one, u"SHGame.PawnActionSetLocomotionStyle"))
                    As<ScriptObject*>(put(*one, u"Style")) = AnyStyle();
                if (is(*one, u"SHGame.PawnActionLookAt"))
                    As<bool>(put(*one, u"m_Enable")) = Pick(2);
                if (is(*one, u"SHGame.PawnActionDamage"))
                {
                    As<bool>(put(*one, u"bKill")) = Pick(3) == 0;
                    const Native::Members info(m_machine, Native::Inside(m_machine, *one, u"m_PawnDamageInfo").Type(), put(*one, u"m_PawnDamageInfo"));
                    static constexpr const char16_t* kKinds[] = { u"SHGame.SHDamageType", u"Engine.DamageType", u"Engine.KillZDamageType" };
                    info.Get<ScriptObject*>(u"m_DamageType") = Pick(4) ? class_of(m_only.ends_with("=Ride") && Pick(3) ? u"SHGame.SHDamageType_Stalactite" : kKinds[Pick(3)]) : nullptr;
                    const auto& others = m_live[m_program.Find(Pick(3) ? u"SHGame.SHPawn" : u"Engine.Actor")];
                    info.Get<ScriptObject*>(u"m_Instigator") = Pick(4) && !others.empty() ? others[Pick(uint32_t(others.size()))] : nullptr;
                    info.Get<int32_t>(u"m_Reaction") = Pick(3) ? int32_t(Pick(8)) - 1 : 3, info.Get<int32_t>(u"m_Damage") = int32_t(Pick(50)), info.Get<uint8_t>(u"m_AttackType") = uint8_t(Pick(6));
                    info.Get<Native::Vector>(u"m_Location") = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(100.0f), info.Get<bool>(u"m_Blocked") = Pick(5) == 0;
                    for (const char16_t* flag : { u"bPermanentKnockDown", u"bHasBeenHandled" })
                        As<bool>(put(*one, flag)) = Pick(4) == 0;
                    info.Get<Native::ScriptName>(u"m_Animation") = {}, info.Get<ScriptObject*>(u"m_AnimSet") = nullptr;
                    if (const ScriptArray& sets = Native::Field<ScriptArray>(m_machine, mesh, u"AnimSets"); Pick(6) == 0 && sets.count)
                        if (ScriptObject* set = m_machine.Use(reinterpret_cast<ScriptObject**>(sets.data)[Pick(uint32_t(sets.count))]))
                            if (const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *set, u"Sequences"); all.count)
                            {
                                info.Get<Native::ScriptName>(u"m_Animation") = Native::Field<Native::ScriptName>(m_machine, *m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[Pick(uint32_t(all.count))]), u"SequenceName");
                                info.Get<ScriptObject*>(u"m_AnimSet") = Pick(2) ? set : nullptr;
                            }
                }
                return one;
            };
            static constexpr const char16_t* kDoorActions[] = { u"SHGame.PawnActionOpen", u"SHGame.PawnActionClose", u"SHGame.PawnActionPeek", u"SHGame.PawnActionCheck" };
            static constexpr const char16_t* kFightActions[] = { u"SHGame.PawnActionStopCloseCombat", u"SHGame.PawnActionSetProgress", u"SHGame.PawnActionSetProgress", u"SHGame.PawnActionDamage" };
            static constexpr const char16_t* kFireActions[] = { u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionAttackName", u"SHGame.PawnActionSetLocomotionStyle", u"SHGame.PawnActionDamage", u"SHGame.PawnActionStartCloseCombat" };
            static constexpr const char16_t* kRideActions[] = { u"SHGame.PawnActionRideLeave", u"SHGame.PawnActionRideLeave", u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionDamage", u"SHGame.PawnActionDamage" };
            static constexpr const char16_t* kPushActions[] = { u"SHGame.PawnActionPushStop", u"SHGame.PawnActionPushStop", u"SHGame.PawnActionDamage", u"SHGame.PawnActionPushStart" };
            static constexpr const char16_t* kPathActions[] = { u"SHGame.PawnActionTrajectoryLeave", u"SHGame.PawnActionTrajectoryLeave", u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionDamage", u"SHGame.PawnActionOpen" };
            static constexpr const char16_t* kPointActions[] = { u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionStartProgress", u"SHGame.PawnActionSetProgress", u"SHGame.PawnActionStopActionPointUse", u"SHGame.PawnActionDamage", u"SHGame.PawnActionSetLocomotionStyle" };
            const auto likely_action = [&](const char16_t* only = nullptr) -> ScriptObject* {
                static constexpr const char16_t* kLikely[] = { u"SHGame.PawnActionOpen", u"SHGame.PawnActionClose", u"SHGame.PawnActionCheck", u"SHGame.PawnActionPeek", u"SHGame.PawnActionTurn", u"SHGame.PawnActionBlockStart", u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionSetLocomotionStyle", u"SHGame.PawnActionMove",
                                                               u"SHGame.PawnActionStand", u"SHGame.PawnActionLookAt", u"SHGame.PawnActionDamage", u"SHGame.PawnActionStartCloseCombat", u"SHGame.PawnActionExternalControlStart",
                                                               u"SHGame.PawnActionExternalControlStop", u"SHGame.PawnActionEquipInstant", u"SHGame.PawnActionWeaponChanged", u"SHGame.PawnActionReload",
                                                               u"SHGame.PawnActionDrop", u"SHGame.PawnActionStartStun", u"SHGame.PawnActionStopStun", u"SHGame.PawnActionSetProgress", u"SHGame.PawnActionGesture",
                                                               u"SHGame.PawnActionHidespotEnter", u"SHGame.PawnActionHidespotLeave", u"SHGame.PawnActionHidespotTakenOut",
                                                               u"SHGame.PawnActionPickUp", u"SHGame.PawnActionPickUp", u"SHGame.PawnActionEquip", u"SHGame.PawnActionUnequip", u"SHGame.PawnActionUnequipInstant",
                                                               u"SHGame.PawnActionSwapItem", u"SHGame.PawnActionGadgetUse", u"SHGame.PawnActionSwitchFlashLight", u"SHGame.PawnActionDamage", u"SHGame.PawnActionDamage",
                                                               u"SHGame.PawnActionStandUp", u"SHGame.PawnActionAttackName", u"SHGame.PawnActionPushStart", u"SHGame.PawnActionAttackReleased", u"SHGame.PawnActionHit", u"SHGame.PawnActionBlocked", u"SHGame.PawnActionAttackStandard", u"SHGame.PawnActionStopCloseCombat",
                                                               u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionActionPointUse", u"SHGame.PawnActionStartProgress", u"SHGame.PawnActionStopActionPointUse" };
                return with_details(any_action(only ? only : Pick(5) ? kLikely[Pick(uint32_t(std::size(kLikely)))] : u"OurGameFramework.ActorAction"));
            };

            As<bool>(put(mesh, u"bStopAnimate")) = As<bool>(put(mesh, u"bStopAnimateWhenTerminated")) = true;
            As<bool>(put(mesh, u"bRequestedWeaponName")) = Pick(6) == 0;
            for (const char16_t* name : { u"ActualWeaponName", u"RequestedWeaponName" })
                if (Pick(2))
                    As<Native::ScriptName>(put(mesh, name)) = weapon_name();
            As<float>(put(mesh, u"AnimRateScale")) = Pick(3) ? 1.0f : 2.0f * part(), As<float>(put(mesh, u"ForcedDeltaTime")) = Pick(6) ? 0.0f : 0.1f * part();
            As<ScriptObject*>(put(mesh, u"LocomotionStyle")) = AnyStyle();
            if (Pick(2))
                As<ScriptObject*>(put(mesh, u"WantedLocomotionStyle")) = AnyStyle();
            else
                As<ScriptObject*>(put(mesh, u"WantedLocomotionStyle")) = As<ScriptObject*>(put(mesh, u"LocomotionStyle"));
            for (const char16_t* name : { u"bIsAiming", u"bIsLooking", u"bIsLookingOld" })
                As<bool>(put(mesh, name)) = Pick(2);
            for (const char16_t* name : { u"bForceDisableAiming", u"bForceEnableAiming", u"bReverseCamera", u"bDisableLookAtLimits" })
                As<bool>(put(mesh, name)) = Pick(4) == 0;
            for (const char16_t* name : { u"bTerminated", u"bTerminationRequested", u"bStopStates" })
                As<bool>(put(mesh, name)) = Pick(16) == 0;
            As<bool>(put(mesh, u"bActivateTerminalState")) = Pick(2);
            const bool dies = m_only.ends_with("=Death"), begins_to_die = dies && Pick(3);
            if (dies)
            {
                As<bool>(put(mesh, u"bTerminated")) = !begins_to_die, As<bool>(put(mesh, u"bTerminationRequested")) = begins_to_die, As<bool>(put(mesh, u"bActivateTerminalState")) = true, As<bool>(put(mesh, u"bStopStates")) = false;
                As<bool>(put(mesh, u"bDoNotStartRagdoll")) = true; // its solid bodies are those of another library
                As<bool>(put(person, u"bIsDissolvableBody")) = Pick(3) == 0, As<bool>(put(person, u"bUseDissolveCloud")) = Pick(2);
                As<float>(put(person, u"DissolveDuration")) = 5.0f * part(), As<float>(put(person, u"TimeUntilDissolvingStarts")) = 9.0f * part();
                ScriptObject* const blow = Pick(12) ? likely_action(u"SHGame.PawnActionDamage") : nullptr;
                As<ScriptObject*>(put(mesh, u"TerminalAction")) = blow;
                if (blow)
                {
                    const Native::Members info(m_machine, Native::Inside(m_machine, *blow, u"m_PawnDamageInfo").Type(), put(*blow, u"m_PawnDamageInfo"));
                    if (Pick(5))
                        info.Get<Native::ScriptName>(u"m_Animation") = {};
                    if (Pick(5) == 0)
                    {
                        const Native::DefinitionId cls = m_program.Find(u"SHGame.DmgType_Fell").object ? m_program.Find(u"SHGame.DmgType_Fell") : m_program.Find(u"Engine.DmgType_Fell");
                        info.Get<ScriptObject*>(u"m_DamageType") = m_world.Refer(cls.package, cls.object);
                    }
                    if (ScriptObject* const type = info.Get<ScriptObject*>(u"m_DamageType"))
                        if (ScriptObject* const like = m_machine.Use(m_machine.DefaultObject(type)); is(*like, u"SHGame.SHDamageType"))
                        {
                            for (const char16_t* flag : { u"DisableCamera", u"DisableRagdoll" })
                                As<bool>(put(*like, flag)) = Pick(4) == 0;
                            As<bool>(put(*like, u"UseRagdoll")) = false, As<int32_t>(put(*like, u"HitReaction")) = Pick(6) ? 0 : -1;
                        }
                    info.Get<uint8_t>(u"m_AttackType") = uint8_t(Pick(6));
                }
                uint32_t& lies = reinterpret_cast<uint32_t*>(put(person, u"m_PawnState"))[1];
                lies = Pick(5) ? lies & ~(1u << 11) : lies | 1u << 11;
            }

            As<Native::Rotator>(put(person, u"Rotation")) = { Pick(5) ? 0 : int32_t(Pick(2000)), int32_t(Pick(140000)) - 70000, 0 };
            Native::Vector& wish = As<Native::Vector>(put(person, u"MoveVelocity"));
            const bool normalized = As<bool>(put(person, u"bNormalizedMoveVelocity")) = Pick(2);
            wish = Pick(3) ? way_to(normalized ? 1.0f : 300.0f) : Pick(3) ? Native::Vector{} : way_to(normalized ? 0.05f : 6.0f);
            As<Native::Vector>(put(person, u"BodyDirection")) = Pick(8) ? direction() : Native::Vector{};
            As<Native::Vector>(put(person, u"LookDirection")) = way_to(1.0f);
            As<Native::Vector>(put(person, u"Velocity")) = way_to(300.0f), As<Native::Vector>(put(person, u"Velocity")).z = -400.0f * part();
            As<uint8_t>(put(person, u"Physics")) = uint8_t(Pick(6) ? 1 : 2);
            if (Pick(3) == 0) // near a wall, perhaps, or in the air
                As<Native::Vector>(put(person, u"Location")) = As<Native::Vector>(put(person, u"Location")) + (Pick(2) ? way_to(120.0f) : Native::Vector{ 0.0f, 0.0f, 300.0f * part() });
            As<float>(put(person, u"AnimatedTurnAngleLimit")) = 20.0f * float(Pick(8)), As<float>(put(person, u"FallingThreshold")) = 300.0f * part();
            As<int32_t>(put(person, u"Health")) = Pick(5) ? 50 : 0, As<bool>(put(person, u"bAfterHitInDamage")) = Pick(2);
            ScriptObject* const controller = field(person, u"Controller");
            if (Pick(8) == 0)
                As<ScriptObject*>(put(person, u"Controller")) = nullptr;
            else if (controller)
            {
                As<bool>(put(*controller, u"bIsPlayer")) = Pick(3);
                if (ScriptObject* camera = field(*controller, u"PlayerCamera"); camera && is(*camera, u"SHGame.SHPlayerCamera"))
                {
                    static constexpr const char16_t* kOften[] = { u"SHGame.CameraModeReverse", u"SHGame.CameraModeStrafe", u"SHGame.CameraModeStrafeLighter", u"SHGame.CameraModeMove" };
                    const auto& modes = m_live[m_program.Find(Pick(2) ? kOften[Pick(4)] : u"SHGame.CameraMode")];
                    As<ScriptObject*>(put(*camera, u"ActiveCameraMode")) = Pick(12) && !modes.empty() ? modes[Pick(uint32_t(modes.size()))] : nullptr;
                    const Native::Members cache(m_machine, Native::Inside(m_machine, *camera, u"CameraCache").Type(), put(*camera, u"CameraCache"));
                    cache.Inside(u"POV").Get<Native::Vector>(u"Location") = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(300.0f);
                }
            }
            if (ScriptObject* hands = field(person, u"m_InventoryController"))
            {
                const ScriptArray& points = As<ScriptArray>(put(*hands, u"m_AttachPoints"));
                static constexpr const char16_t* kItems[] = { u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_GadgetFlashUV", u"SHGame.SHInventory_GadgetLighter", u"SHGame.SHInventory" };
                const auto& items = m_live[m_program.Find(kItems[Pick(4)])];
                if (points.count)
                {
                    ScriptObject* const item = Pick(4) && !items.empty() ? m_machine.Use(items[Pick(uint32_t(items.size()))]) : nullptr;
                    Native::InList(m_machine, *hands, u"m_AttachPoints", points, 0).Get<ScriptObject*>(u"m_Item") = item;
                    if (ScriptObject* spec = item && is(*item, u"SHGame.SHInventory_Weapon") ? field(*item, u"m_WeaponSpec") : nullptr)
                    {
                        const Native::Members fire(m_machine, Native::Inside(m_machine, *spec, u"m_30Fire").Type(), put(*spec, u"m_30Fire"));
                        fire.Get<uint8_t>(u"m_GunType") = uint8_t(Pick(5));
                        if (ScriptObject* what = m_machine.Use(Native::Inside(m_machine, *spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")))
                            Native::Members(m_machine, Native::Inside(m_machine, *what, u"m_XFire").Type(), put(*what, u"m_XFire")).Get<bool>(u"m_Allowed") = Pick(3);
                    }
                    if (item && is(*item, u"SHGame.SHInventory_Gadget"))
                        As<bool>(put(*item, u"m_Enabled")) = Pick(3);
                }
            }

            ScriptObject& tree = *field(mesh, u"Animations");
            for (const char16_t* list : { u"AnimGroups" })
            {
                const ScriptArray& groups = As<ScriptArray>(put(tree, list));
                for (int32_t k = 0; k < groups.count; k++)
                    Native::InList(m_machine, tree, list, groups, k).Get<float>(u"SynchPctPosition") = part();
            }
            Native::EachControl(m_machine, mesh, [&](ScriptObject& one, Native::ScriptName) {
                if (Pick(3) == 0)
                    As<float>(put(one, u"ControlStrength")) = part(), As<float>(put(one, u"BlendTimeToGo")) = 0.1f * part(), As<float>(put(one, u"StrengthTarget")) = float(Pick(2));
            });
            for (ScriptObject* stage = Native::FirstStage(m_machine, mesh); stage; stage = Native::StageBelow(m_machine, *stage))
                if (ScriptObject* const graph = field(*stage, u"m_AnimGraph"))
                    for (ScriptObject* one : Native::StatesOf(m_machine, *graph, false))
                        if (is(*m_machine.Use(one), u"SHGame.AnimStatePickUp"))
                        {
                            As<float>(put(*one, u"MinDistanceToWalk")) = Pick(2) ? 1e6f : 80.0f, As<float>(put(*one, u"RotationTime")) = 0.1f * float(Pick(4));
                            As<bool>(put(*one, u"bEnableSliding")) = Pick(5) != 0;
                        }
            // A stage that is in one of the states that a person leaves again, somewhere in the middle of it. False if it has none.
            const auto leaves_again = [&](ScriptObject& stage) {
                struct Stay
                {
                    const char16_t *state, *action, *branch;
                    std::initializer_list<const char16_t*> children;
                };
                static const Stay kStays[] = {
                    { u"SHGame.AnimStateWeaponChange", u"SHGame.PawnActionWeaponChanged", u"Item", { u"Swap", u"Drop" } },
                    { u"SHGame.AnimStateReload", u"SHGame.PawnActionReload", u"Item", { u"Reload", u"Reload", u"Drop" } },
                    { u"SHGame.AnimStateDrop", u"SHGame.PawnActionDrop", u"Item", { u"Drop", u"Drop", u"Swap" } },
                    { u"SHGame.AnimStateStun", u"SHGame.PawnActionStartStun", u"Stun", { u"DeafennedStunStart", u"DeafennedStunLoop", u"DeafennedStunStop", u"OnKneeStunStart", u"OnKneeStunLoop", u"OnKneeStunStop" } },
                    { u"SHGame.AnimStateGesture", u"SHGame.PawnActionGesture", u"Gesture", { u"Gesture", u"GestureEx" } },
                    { u"SHGame.AnimStateHide", u"SHGame.PawnActionHidespotEnter", u"Hide", { u"Enter", u"Leave", u"PullOut", u"Idle" } },
                    { u"SHGame.AnimStatePickUp", u"SHGame.PawnActionPickUp", u"Item", { u"PickUpLow", u"PickUpMid", u"PickUpHighLeft", u"Drop" } },
                    { u"SHGame.AnimStatePickUp", u"SHGame.PawnActionEquip", u"Item", { u"Equip", u"Equip", u"Unequip" } },
                    { u"SHGame.AnimStatePickUp", u"SHGame.PawnActionUnequip", u"Item", { u"Unequip", u"Unequip", u"Equip" } },
                    { u"SHGame.AnimStatePickUp", u"SHGame.PawnActionSwapItem", u"Item", { u"Unequip", u"Equip", u"SetFire" } },
                    { u"SHGame.AnimStatePickUp", u"SHGame.PawnActionSwitchFlashLight", u"Item", { u"SetFire", u"PickUpLowLeft" } },
                    { u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage", u"Damage", { u"Hit Front From Left Soft", u"Hit Back From Right Medium", u"Hit Front From Right Strong", u"BlockedFull" } },
                    { u"SHGame.AnimStateDamage", u"SHGame.PawnActionDamage", u"Damage", { u"Hit Front From Left Superstrong", u"Hit Back From Right Superstrong", u"HitOnGroundFront", u"FinishedFront", u"FinishedBack", u"HitOnGroundBack" } },
                    { u"SHGame.AnimStateAttack", u"SHGame.PawnActionAttackStandard", u"Combat", { u"AttackForwardLeftToLeft", u"AttackForwardRightToLeft", u"AttackPlus90LeftToRight", u"AttackMinus180RightToRight" } },
                    { u"SHGame.AnimStateAttack", u"SHGame.PawnActionAttackStandard", u"Combat", { u"AttackFinish", u"AttackSmash", u"AttackThrow", u"AttackThrow" } },
                    { u"SHGame.AnimStateDoor", u"SHGame.PawnActionOpen", u"Door", { u"DoorFrontBegin", u"DoorBackBegin", u"DoorFrontBegin", u"DoorBackBegin", u"DoorFrontFinish", u"DoorBackFinish", u"JogDoorLeft", u"JogDoorRight" } },
                    { u"SHGame.AnimStateDoor", u"SHGame.PawnActionOpen", u"Door", { u"DoorFrontPeek", u"DoorBackPeek", u"DoorFrontFinish", u"DoorBackFinish" } },
                    { u"SHGame.AnimStateDoor", u"SHGame.PawnActionPeek", u"Door", { u"DoorFrontPeek", u"DoorBackPeek" } },
                    { u"SHGame.AnimStateDoor", u"SHGame.PawnActionPeek", u"Door", { u"DoorFrontPeek", u"DoorBackPeek" } },
                    { u"SHGame.AnimStateDoor", u"SHGame.PawnActionClose", u"Door", { u"CloseLeftFront", u"CloseLeftBack", u"CloseRightFront", u"CloseRightBack", u"DoorFrontPeek" } },
                    { u"SHGame.AnimStateDoor", u"SHGame.PawnActionCheck", u"Door", { u"JogDoorLeft", u"JogDoorRight" } },
                    { u"SHGame.AnimStateCloseCombat", u"SHGame.PawnActionStartCloseCombat", u"CloseCombat", { u"Grab", u"GrabBiteProgress" } },
                    { u"SHGame.AnimStateCloseCombat", u"SHGame.PawnActionStopCloseCombat", u"CloseCombat", { u"GrabBiteSuccess", u"GrabBiteFail" } },
                    { u"SHGame.AnimStateActionPoint", u"SHGame.PawnActionActionPointUse", u"ActionPoint", { u"MainAnim1", u"MainAnim2", u"IdleAnim1", u"IdleAnim2" } },
                    { u"SHGame.AnimStateActionPoint", u"SHGame.PawnActionActionPointUse", u"ActionPoint", { u"MainAnim1", u"MainAnim2" } },
                    { u"SHGame.AnimStateActionPoint", u"SHGame.PawnActionStartProgress", u"ActionPoint", { u"ProgressBlend1", u"ProgressBlend2" } },
                    { u"SHGame.AnimStateActionPoint", u"SHGame.PawnActionStartProgress", u"ActionPoint", { u"ProgressRate1", u"ProgressRate2" } },
                    { u"SHGame.AnimStateFire", u"SHGame.PawnActionAttackStandard", u"Fire", { u"Fire", u"BlindFire", u"Reload" } },
                    { u"SHGame.AnimStateRide", u"SHGame.PawnActionRideEnter", u"Ride", { u"RideCenter", u"RideLeft", u"RideRight" } },
                    { u"SHGame.AnimStateTrajectory", u"SHGame.PawnActionTrajectoryEnter", u"Trajectory", { u"Enter" } },
                    { u"SHGame.AnimStateTrajectory", u"SHGame.PawnActionTrajectoryEnter", u"Trajectory", { u"MoveForward", u"MoveBackward", u"Idle" } },
                    { u"SHGame.AnimStateTrajectory", u"SHGame.PawnActionTrajectoryEnter", u"Trajectory", { u"MoveForward", u"MoveBackward", u"Idle", u"Idle", u"FallLeft", u"FallRight" } },
                    { u"SHGame.AnimStateTrajectory", u"SHGame.PawnActionTrajectoryLeave", u"Trajectory", { u"Leave" } },
                    { u"SHGame.AnimStateLocomotionStyle", u"SHGame.PawnActionSetLocomotionStyle", u"Stand", { u"Stand", u"Turn", u"Turn" } },
                    { u"SHGame.AnimStateBlock", u"SHGame.PawnActionBlockStart", u"Stand", { u"Turn" } },
                    { u"SHGame.AnimStatePush", u"SHGame.PawnActionPushStart", u"Push", { u"Idle", u"Push", u"Pull", u"Left", u"Right" } },
                    { u"SHGame.AnimStatePush", u"SHGame.PawnActionPushStop", u"Push", { u"Idle", u"Push" } },
                    { u"SHGame.AnimStateSlide", u"SHGame.PawnActionSlideStart", u"Slide", { u"SlideStart", u"Slide", u"Slide", u"SlideFalling" } },
                    { u"SHGame.AnimStateDeath", u"SHGame.PawnActionDamage", u"Death", { u"Hit Front From Left", u"Hit Back From Right", u"Ragdoll", u"Finished Front" } },
                };
                const bool only_stay = m_only.find('=') != std::string::npos && !ForNotes(); // "frame:states=Attack"
                static constexpr std::u16string_view kListening[] = { u"SHGame.AnimStateDamage", u"SHGame.AnimStateAttack", u"SHGame.AnimStateFire", u"SHGame.AnimStateActionPoint", u"SHGame.AnimStatePickUp", u"SHGame.AnimStateDrop",
                    u"SHGame.AnimStateReload", u"SHGame.AnimStateLocomotionStyle", u"SHGame.AnimStateBlock" };
                const bool throws = ForAttacks(), hears = ForNotes() && (throws || Pick(8)), uses_hands = m_only.ends_with("=Hands") || Acts();
                static constexpr std::u16string_view kHanding[] = { u"SHGame.AnimStatePickUp", u"SHGame.AnimStatePickUp", u"SHGame.AnimStateDrop", u"SHGame.AnimStateReload" };
                std::vector<std::pair<ScriptObject*, const Stay*>> all;
                ScriptObject *after = nullptr, *const graph = field(stage, u"m_AnimGraph");
                if (!graph)
                    return false;
                std::vector<ScriptObject*> states = Native::StatesOf(m_machine, *graph, false);
                if (dies && &stage == Native::FirstStage(m_machine, mesh))
                    states.push_back(field(mesh, u"TerminalState"));
                for (ScriptObject* one : states)
                {
                    for (const Stay& stay : kStays)
                        if (only_stay && !std::u16string_view(stay.state).ends_with(std::u16string(m_only.begin() + ptrdiff_t(m_only.find('=')) + 1, m_only.end())))
                            continue;
                        else if (hears && !std::ranges::count(kListening, std::u16string_view(stay.state)))
                            continue;
                        else if (throws && std::u16string_view(stay.state) != u"SHGame.AnimStateAttack")
                            continue;
                        else if (hears && uses_hands && !std::ranges::count(kHanding, std::u16string_view(stay.state)))
                            continue;
                        else if (m_program.Path(one->type->id) == stay.state)
                            all.push_back({ m_machine.Use(one), &stay });
                    if (const std::u16string& cls = m_program.Path(one->type->id); cls == u"SHGame.AnimStateStand" || cls == u"OurGameAnim.AnimStateVolatile")
                        after = after && Pick(2) ? after : m_machine.Use(one);
                }
                if (all.empty())
                    return false;
                const auto [state, stay] = all[Pick(uint32_t(all.size()))];
                const bool way = is(*state, u"OurGameAnim.AnimStateTransition");
                const bool has_action = std::u16string_view(stay->branch) == u"Damage" || std::u16string_view(stay->branch) == u"Combat" || std::u16string_view(stay->branch) == u"Door" || std::u16string_view(stay->branch) == u"CloseCombat" || std::u16string_view(stay->branch) == u"ActionPoint" || std::u16string_view(stay->branch) == u"Fire" || std::u16string_view(stay->branch) == u"Trajectory" || std::u16string_view(stay->branch) == u"Push"; // always, in the game
                const bool ends_stun = std::u16string_view(stay->branch) == u"Stun" && Pick(4) == 0;
                ScriptObject*& busy = As<ScriptObject*>(put(stage, u"m_ActiveAction"));
                busy = nullptr;
                for (int32_t tries = has_action ? 50 : Pick(10) ? 1 : 0; tries > 0 && !busy; tries--)
                    busy = likely_action(ends_stun ? u"SHGame.PawnActionStopStun" : stay->action);
                if (has_action && !busy)
                    return false;
                As<ScriptObject*>(put(stage, u"m_ActiveState")) = way ? nullptr : state;
                As<ScriptObject*>(put(stage, u"m_TransitionState")) = way ? state : nullptr, As<ScriptObject*>(put(stage, u"m_PendingState")) = way ? after : nullptr;
                ScriptObject* const branch = Native::BranchNamed(m_machine, stage, m_machine.NameFrom(stay->branch));
                if (!branch)
                    return true;
                branch->type->by_name.contains({ m_world.Names().Index(u"ActiveChildIndex"), 0 }) && (As<int32_t>(put(*branch, u"ActiveChildIndex")) = int32_t(Pick(4)) - 1);
                const char16_t* const name = stay->children.begin()[Pick(uint32_t(stay->children.size()))];
                const int32_t child = Native::ChildNamed(m_machine, *branch, m_machine.NameFrom(name), false);
                ScriptObject* node = nullptr;
                if (child >= 0)
                    for (ScriptObject* one : Native::NodesBelow(m_machine, Native::Children(m_machine, *branch).Node(child)))
                        if (one && is(*one, u"Engine.AnimNodeSequence") && (!node || Pick(2)))
                            node = m_machine.Use(one);
                const auto has = [&](const char16_t* what) { return state->type->by_name.contains({ m_world.Names().Index(what), 0 }); };
                m_from_bodies = has(u"SlideTree"); // the bones are where the bodies are
                m_of_bodies = m_from_bodies ? 5e-3f : 1e-3f;
                if (m_from_bodies)
                {
                    As<int32_t>(put(mesh, u"bIgnoreControllers")) = 1; // which are not written yet
                    // No level that was looked at has anybody sliding, so what they need is taken from others, or is a class's pattern
                    As<ScriptObject*>(put(*state, u"SlideTree")) = branch, As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(5) ? child : -1;
                    for (const char16_t* flag : { u"bInRagdoll", u"bFalling", u"bContactWithWetSurface", u"bContactWithDrySurface" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    if (Pick(4))
                        As<bool>(put(*state, u"bInRagdoll")) = true;
                    As<bool>(put(*state, u"bBoneLengthsSet")) = false;
                    As<float>(put(*state, u"SlideDurationTime")) = 1.5f * part(), As<float>(put(*state, u"GlobalMass")) = 60.0f + 30.0f * part();
                    for (const char16_t* time : { u"ImpulseDelayTime", u"NoContactTimer", u"SplashGenDelay" })
                        As<float>(put(*state, time)) = 0.3f * part();
                    As<float>(put(*state, u"MinimalSlideVelocity")) = Pick(2) ? 100.0f * part() : 0.0f, As<float>(put(*state, u"AutoDestructionSpeed")) = Pick(4) ? 0.0f : 25.0f;
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
                    Native::Vector up = way_to(0.6f);
                    up.z = 1.0f, up.Normalize();
                    As<Native::Matrix>(put(*state, u"FloorMatrix")) = Native::SlopeAt(up, at + way_to(60.0f) + Native::Vector{ 0.0f, 0.0f, Pick(4) ? 60.0f * part() - 120.0f : 60.0f });
                    ScriptObject *const lens = m_machine.Use(m_machine.DefaultObject(class_of(u"SHGame.WetLensCameraComponent"))), *const wet = m_machine.Use(m_machine.DefaultObject(class_of(u"OurEngine.WetLensPostProcessEffect")));
                    if (!lens || !wet || !m_to_guest.contains(lens) || !m_to_guest.contains(wet))
                        return false;
                    As<ScriptObject*>(put(*state, u"WetLensCameraComponent")) = lens, As<ScriptObject*>(put(*lens, u"PPEffect")) = wet;
                    As<float>(put(*wet, u"LastSplashStrength")) = part(), As<int32_t>(put(*wet, u"ComponentRefCount")) = int32_t(1 + Pick(2));
                    const auto from = [&](const char16_t* name, const char16_t* kind) {
                        const auto& known = m_live[m_program.Find(kind)];
                        return As<ScriptObject*>(put(*state, name)) = known.empty() || Pick(6) == 0 ? nullptr : m_machine.Use(known[Pick(uint32_t(known.size()))]);
                    };
                    for (const char16_t* effect : { u"Slide_PSC", u"SlideRH_PSC", u"SlideLH_PSC" })
                        for (int32_t tries = 5; tries-- && !from(effect, u"Engine.ParticleSystemComponent");)
                            ;
                    for (const char16_t* sound : { u"AudioComp_SlideOnWetSurface", u"AudioComp_SlideOnDrySurface", u"AudioComp_HitWetSurface", u"AudioComp_HitDrySurface", u"AudioComp_Dying" })
                        if (ScriptObject* const one = from(sound, u"Engine.AudioComponent"))
                            for (const char16_t* flag : { u"bWasPlaying", u"bFinished" })
                                As<bool>(put(*one, flag)) = Pick(2);
                    if (ScriptObject* const player = field(person, u"Controller"); player && is(*player, u"SHGame.SHPlayerController"))
                        if (ScriptObject* const input = field(*player, u"PlayerInput"))
                            As<float>(put(*input, u"RawJoyRight")) = Pick(3) ? 2.0f * part() - 1.0f : 0.0f;
                }
                if (has(u"DeathAnimTimer"))
                {
                    for (const char16_t* flag : { u"bRotatePawn", u"bDeathAnim", u"bAllStagesCleared", u"bDoNotPlayRagdoll" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    As<Native::Vector>(put(*state, u"RotateDirection")) = direction(), As<float>(put(*state, u"DeathAnimTimer")) = 0.1f * part(), As<float>(put(mesh, u"PhysicsWeight")) = Pick(3) ? 1.0f : 0.0f;
                }
                else if (has(u"RotateDirection"))
                {
                    const auto& others = m_live[m_program.Find(u"SHGame.SHPawn")];
                    for (const char16_t* flag : { u"bDamageFinished", u"bRotatePawn", u"bAfterHit", u"bKnockdownSequence", u"bInKnockdown", u"bPawnKilled", u"bDoNotCheckKnockdown" })
                        As<bool>(put(*state, flag)) = Pick(3) == 0;
                    As<ScriptObject*>(put(*state, u"DamageTreeNode")) = branch, As<ScriptObject*>(put(*state, u"Attacker")) = Pick(2) && !others.empty() ? others[Pick(uint32_t(others.size()))] : nullptr;
                    As<Native::Vector>(put(*state, u"RotateDirection")) = direction(), As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(5) ? child : -1;
                    for (const char16_t* time : { u"AfterHitAnimRate", u"AfterHitAnimRateHoldTime", u"AfterHitAnimRateRecoveryTime" })
                        As<float>(put(*state, time)) = Pick(3) ? 0.1f * part() : 0.0f;
                }
                if (has(u"AttackLocalDirection"))
                {
                    deed.attack = state;
                    for (const char16_t* flag : { u"bAttackFinished", u"bNextAttackActionRefused", u"bWeaponLost", u"bFromLeftLeg", u"bToLeftLeg", u"bAttackReleased", u"bAttackAnimFinished", u"bIsFinishingAttack", u"bIsSmashAttack", u"bAfterHit",
                                                  u"bAttackUpdatePerformed", u"bAttackBlocked" })
                        As<bool>(put(*state, flag)) = Pick(4) == 0;
                    const Native::Rotator turn = Native::Field<Native::Rotator>(m_machine, person, u"Rotation");
                    for (const char16_t* to : { u"AttackRotation", u"PawnStartRotation", u"TargetAttackRotation" })
                        As<Native::Rotator>(put(*state, to)) = { 0, turn.yaw + int32_t(Pick(2) ? Pick(16384) : Pick(65536)) - 8192, 0 };
                    static constexpr Native::Vector kWays[] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { -1, 0, 0 } };
                    As<Native::Vector>(put(*state, u"AttackLocalDirection")) = kWays[Pick(4)];
                    As<uint8_t>(put(*state, u"AttackAnimDirection")) = uint8_t(1 + Pick(6)), As<int32_t>(put(*state, u"AttackActionCounter")) = int32_t(Pick(4));
                    As<float>(put(*state, u"TargetFollowRotationRate")) = Pick(4) ? 300.0f * part() : 0.0f, As<float>(put(*state, u"AccumulatedAttackShift")) = 40.0f * part();
                    for (const char16_t* time : { u"AfterHitAnimRate", u"AfterHitAnimRateHoldTime", u"AfterHitAnimRateRecoveryTime", u"AfterThrowWaitTime", u"BlockPlayForwardTime", u"BlockPlayForwardRate", u"BlockPlayBackwardTime", u"BlockPlayBackwardRate" })
                        As<float>(put(*state, time)) = Pick(3) ? 0.1f * part() : 0.0f;
                    for (const char16_t* index : { u"PrevAttackLinkIndex", u"PrevSeqNodeIndex" })
                        As<int32_t>(put(*state, index)) = Pick(2) ? child : int32_t(Pick(4));
                    As<ScriptObject*>(put(*state, u"ActiveSequenceNode")) = Pick(10) ? node : nullptr;
                    As<ScriptObject*>(put(*state, u"NextAttackAction")) = Pick(3) == 0 ? likely_action(u"SHGame.PawnActionAttackStandard") : nullptr;
                    As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(5) ? child : -1;
                    if (ScriptObject* const sequence = node ? m_machine.Use(field(*node, u"AnimSeq")) : nullptr)
                    {
                        const float length = Native::Field<float>(m_machine, *sequence, u"SequenceLength"), now = length * part();
                        As<float>(put(*node, u"CurrentTime")) = now, As<float>(put(*node, u"PreviousTime")) = std::max(0.0f, now - 0.05f * part()), As<bool>(put(*node, u"bPlaying")) = Pick(8) != 0;
                    }
                    if (Pick(4) == 0)
                        As<float>(put(person, u"MaxTimeToChangeAttack")) = 2.0f * part();
                    As<bool>(put(person, u"bAfterHitInAttack")) = Pick(2);
                }
                if (has(u"DoorTreeNode"))
                {
                    deed.at_door = true;
                    const bool looks = is(*busy, u"SHGame.PawnActionPeek"), closes = is(*busy, u"SHGame.PawnActionClose"), begins = std::u16string_view(name).ends_with(u"Begin") || !std::u16string_view(name).starts_with(u"Door");
                    uint8_t& phase = As<uint8_t>(put(*state, u"InternalState")) = begins ? 1 : std::u16string_view(name).ends_with(u"Finish") ? 5 : closes ? 3 : looks || Pick(2) ? 2 : 4;
                    if (Pick(12) == 0)
                        phase = uint8_t(Pick(6));
                    As<ScriptObject*>(put(*state, u"DoorTreeNode")) = branch, As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(8) ? child : -1;
                    ScriptObject* const use = looks ? nullptr : As<ScriptObject*>(put(*busy, u"m_Desc"));
                    const auto& doors = m_live[m_program.Find(u"SHGame.Door")];
                    ScriptObject* const door = use ? As<ScriptObject*>(put(*use, u"m_Target")) : doors.empty() ? nullptr : m_machine.Use(doors[Pick(uint32_t(doors.size()))]);
                    As<ScriptObject*>(put(*state, u"Door")) = is(*busy, u"SHGame.PawnActionCheck") || Pick(12) == 0 ? nullptr : door;
                    if (door && Pick(3))
                        As<bool>(put(*door, u"AllowPeek")) = true;
                    for (const char16_t* flag : { u"bFront", u"bInterpolating" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    As<bool>(put(*state, u"bUpdatePeeking")) = looks && Pick(3);
                    As<float>(put(*state, u"InterpTime2Go")) = Pick(3) ? 0.1f * part() : 0.0f;
                    As<Native::Vector>(put(*state, u"SafeLocation")) = Native::Field<Native::Vector>(m_machine, person, u"Location") + way_to(100.0f);
                    const auto &modes = m_live[m_program.Find(u"SHGame.CameraMode")], &own = m_live[m_program.Find(u"SHGame.CameraModeDoorExt")];
                    As<ScriptObject*>(put(*state, u"PreviousCameraMode")) = Pick(4) && !modes.empty() ? modes[Pick(uint32_t(modes.size()))] : nullptr;
                    if (ScriptObject *const player = field(person, u"Controller"), *const camera = player ? field(*player, u"PlayerCamera") : nullptr; camera && is(*camera, u"SHGame.SHPlayerCamera"))
                    {
                        if (Pick(2) && !own.empty())
                            As<ScriptObject*>(put(*camera, u"ActiveCameraMode")) = own[0];
                        if (ScriptObject* const mode = field(*camera, u"ActiveCameraMode"))
                            As<float>(put(*mode, u"Weight")) = Pick(2) ? 1.0f : part();
                        As<bool>(put(*camera, u"bCameraStateFrozen")) = Pick(2), As<float>(put(*camera, u"DistanceInterpTime")) = part();
                    }
                    if (door && Pick(3))
                    {
                        const ScriptArray& ignored = As<ScriptArray>(put(mesh, u"IgnoreBlockingActors"));
                        Native::ResizeArray(*puts.back().variable->element, const_cast<ScriptArray&>(ignored), 1);
                        reinterpret_cast<ScriptObject**>(ignored.data)[0] = door;
                    }
                }
                if (has(u"PrevCameraModeRotation"))
                {
                    deed.fights = true;
                    ScriptObject* const other = As<ScriptObject*>(put(*state, u"OtherPawn")) = Pick(12) ? enemy() : nullptr;
                    As<uint8_t>(put(*state, u"InternalState")) = uint8_t(Pick(8) ? (std::u16string_view(name) == u"Grab" ? 1 + Pick(2) : is(*busy, u"SHGame.PawnActionStopCloseCombat") ? 4 : 3) : Pick(5));
                    As<bool>(put(*state, u"bIsAttacker")) = Pick(5) == 0, As<float>(put(*state, u"InterpTime")) = Pick(3) ? 0.2f * part() : 0.0f;
                    As<Native::Rotator>(put(*state, u"PrevCameraModeRotation")) = { int32_t(Pick(4000)) - 2000, int32_t(Pick(65536)), 0 };
                    As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(8) ? child : -1;
                    const auto& own = m_live[m_program.Find(u"SHGame.CameraModeContest")];
                    if (ScriptObject *const player = field(person, u"Controller"), *const camera = player ? field(*player, u"PlayerCamera") : nullptr; camera && is(*camera, u"SHGame.SHPlayerCamera"))
                    {
                        if (Pick(2) && !own.empty())
                            As<ScriptObject*>(put(*camera, u"ActiveCameraMode")) = own[Pick(uint32_t(own.size()))];
                        const auto& modes = m_live[m_program.Find(u"SHGame.CameraMode")];
                        As<ScriptObject*>(put(*camera, u"PreviousCameraMode")) = Pick(6) && !modes.empty() ? modes[Pick(uint32_t(modes.size()))] : nullptr;
                    }
                    if (other && Pick(3))
                        for (const char16_t* list : { u"IgnoreBlockingActors", u"MeshesToTick" })
                        {
                            const ScriptArray& all = As<ScriptArray>(put(mesh, list));
                            Native::ResizeArray(*puts.back().variable->element, const_cast<ScriptArray&>(all), 1);
                            reinterpret_cast<ScriptObject**>(all.data)[0] = std::u16string_view(list) == u"MeshesToTick" ? field(*other, u"Mesh") : other;
                        }
                }
                if (has(u"ShotStatus"))
                {
                    deed.shoots = true;
                    if (Pick(12))
                        As<uint8_t>(put(*busy, u"m_Type")) = 0;
                    for (const char16_t* flag : { u"bAttackFinished", u"bAllowLocomotionStyleChange", u"bAllowLeftHandIKChange", u"bUseLocalAimDirection", u"bReloadAvailable" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    As<uint8_t>(put(*state, u"ShotStatus")) = uint8_t(Pick(3)), As<uint8_t>(put(*state, u"ReloadStatus")) = uint8_t(Pick(2) ? 0 : Pick(4));
                    As<ScriptObject*>(put(*state, u"OrigLocomotionStyle")) = Pick(3) ? AnyStyle() : nullptr, As<ScriptObject*>(put(*state, u"LocomotionStyleWhenFire")) = Pick(3) ? AnyStyle() : nullptr;
                    As<Native::Vector>(put(*state, u"LocalAimDirection")) = direction(), As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(6) ? child : -1;
                    if (ScriptObject* const aim = Native::AnyBranchNamed(m_machine, mesh, m_machine.NameFrom(u"Aim")))
                    {
                        put(*aim, u"Children");
                        Native::Children(m_machine, *m_machine.Use(aim))[0].Get<float>(u"Weight") = Pick(3) ? float(Pick(2)) : part();
                    }
                    if (Pick(3) == 0) // nothing of it is seen any more
                    {
                        put(stage, u"ActiveChild");
                        Native::ResizeArray(Native::ElementOf(m_machine, stage, u"ActiveChild"), Native::Field<ScriptArray>(m_machine, stage, u"ActiveChild"), 0);
                    }
                }
                if (has(u"InterpGroupActorTM"))
                {
                    deed.rides = true;
                    for (const char16_t* flag : { u"bLeaveTrain", u"bEnableDodging", u"bEnableDamage" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
                    As<Native::Vector>(put(*state, u"PawnLocation")) = at + way_to(30.0f), As<Native::Vector>(put(*state, u"PawnVelocity")) = way_to(300.0f);
                    As<Native::Vector>(put(*state, u"PreviousVelocity")) = way_to(100.0f), As<Native::Vector>(put(*state, u"DeltaVelocity")) = way_to(Pick(2) ? 100.0f : 20.0f);
                    As<float>(put(*state, u"MaxDeltaVelocity")) = 40.0f + 60.0f * part(), As<float>(put(*state, u"DeltaVelocityInterpTime")) = Pick(5) ? 0.25f * part() : 0.0f;
                    As<ScriptObject*>(put(*state, u"DamageAction")) = Pick(3) == 0 ? likely_action(u"SHGame.PawnActionDamage") : nullptr;
                    As<ScriptObject*>(put(*state, u"LastHitVolume")) = nullptr;
                    const auto& waters = m_live[m_program.Find(u"SHGame.SHWaterVolume")];
                    if (!waters.empty() && Pick(2)) // what hangs from the roof: volumes that a quick ride goes to
                    {
                        const Native::DefinitionId cls = m_program.Find(u"SHGame.SHDamageType_Stalactite");
                        ScriptObject* const hurts = m_world.Refer(cls.package, cls.object);
                        for (ScriptObject* one : waters)
                            As<ScriptObject*>(put(*m_machine.Use(one), u"DamageType")) = Pick(6) ? hurts : nullptr;
                        As<int32_t>(put(*m_machine.DefaultObject(hurts), u"Damage")) = int32_t(Pick(50));
                        ScriptObject& to = *m_machine.Use(waters[Pick(uint32_t(waters.size()))]);
                        if (ScriptObject* const brush = field(to, u"CollisionComponent"))
                        {
                            const Native::Vector& middle = Native::Inside(m_machine, *brush, u"Bounds").Get<Native::Vector>(u"Origin");
                            const float beyond = 1.0f + 0.2f * part();
                            As<Native::Vector>(put(*state, u"PawnLocation")) = { at.x - (middle.x - at.x) * beyond, at.y - (middle.y - at.y) * beyond, at.z - (middle.z - at.z - 70.0f) * beyond };
                            As<bool>(put(*state, u"bEnableDamage")) = Pick(6) != 0, As<ScriptObject*>(put(*state, u"LastHitVolume")) = Pick(4) ? nullptr : &to;
                        }
                    }
                    if (Pick(4))
                    {
                        As<ScriptObject*>(put(person, u"CollisionComponent")) = &mesh, As<uint8_t>(put(person, u"Physics")) = 0;
                        for (const char16_t* flag : { u"bCollideWorld", u"bBlockActors" })
                            As<bool>(put(person, flag)) = false;
                    }
                    if (ScriptObject *const player = field(person, u"Controller"), *const input = player && is(*player, u"Engine.PlayerController") ? field(*player, u"PlayerInput") : nullptr; input)
                        As<float>(put(*input, u"RawJoyRight")) = 2.4f * part() - 1.2f;
                    if (child >= 0)
                        As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(6) ? child : -1;
                    const auto choose_film = [&] { // which one it is, and what of it moves the person
                        As<ScriptObject*>(put(*state, u"SeqInterp")) = As<ScriptObject*>(put(*state, u"InterpGroupInst")) = As<ScriptObject*>(put(*state, u"InterpActor")) = nullptr;
                        std::vector<ScriptObject*> parts, tracks;
                        for (ScriptObject* one : m_live[m_program.Find(u"Engine.InterpGroupInst")])
                            if (ScriptObject* const outer = field(*one, u"Outer"); outer && is(*outer, u"Engine.SeqAct_Interp") && field(*one, u"GroupActor"))
                                parts.push_back(m_machine.Use(one));
                        for (ScriptObject* one : m_live[m_program.Find(u"Engine.InterpTrackAnimControl")])
                            if (Native::Field<ScriptArray>(m_machine, *one, u"AnimSeqs").count)
                                tracks.push_back(m_machine.Use(one));
                        if (parts.empty() || tracks.empty())
                            return;
                        ScriptObject& instance = *parts[Pick(uint32_t(parts.size()))];
                        ScriptObject& step = *m_machine.Use(field(instance, u"Outer"));
                        const uint32_t how = Pick(4);
                        if (how == 0) // it has to be looked for
                        {
                            if (ScriptObject* const below = m_machine.Use(field(instance, u"GroupActor")); below != &person && !field(*below, u"Base"))
                                As<ScriptObject*>(put(person, u"Base")) = below;
                        }
                        else if (how == 1)
                            As<ScriptObject*>(put(instance, u"GroupActor")) = &person;
                        else
                            As<ScriptObject*>(put(*state, u"SeqInterp")) = &step, As<ScriptObject*>(put(*state, u"InterpGroupInst")) = &instance, As<ScriptObject*>(put(*state, u"InterpActor")) = Pick(5) ? &person : m_machine.Use(field(instance, u"GroupActor"));
                        ScriptObject& track = *tracks[Pick(uint32_t(tracks.size()))];
                        ScriptObject& group = *m_machine.Use(field(track, u"Outer"));
                        if (Pick(8))
                            As<ScriptObject*>(put(instance, u"Group")) = &group;
                        // A moment at which its animation is seen, though not always also a little before and after
                        const ScriptArray& clips = Native::Field<ScriptArray>(m_machine, track, u"AnimSeqs");
                        const Native::Members clip = Native::InList(m_machine, track, u"AnimSeqs", clips, int32_t(Pick(uint32_t(clips.count))));
                        ScriptObject* const sequence = m_machine.Use(Native::SequenceNamed(m_machine, Native::Field<ScriptArray>(m_machine, group, u"GroupAnimSets"), clip.Get<Native::ScriptName>(u"AnimSeqName")));
                        const float length = sequence ? Native::Field<float>(m_machine, *sequence, u"SequenceLength") : 3.0f;
                        As<float>(put(step, u"Position")) = clip.Get<float>(u"StartTime") + (Pick(4) ? 0.34f + std::max(0.0f, length - 1.02f) * part() : length * part());
                        As<Native::Matrix>(put(*state, u"InterpGroupActorTM")) = Native::Matrix::FromRotationAndOrigin({ 0, int32_t(Pick(65536)) - 32768, 0 }, way_to(1000.0f));
                        ScriptObject* const shape = field(mesh, u"SkeletalMesh");
                        if (shape && Pick(10))
                        {
                            const auto& skeleton = Native::SkeletonOf(m_engine, shape);
                            int32_t bone = int32_t(Pick(uint32_t(skeleton.bones.size())));
                            for (uint32_t up = Pick(3) ? Pick(12) : 0; up > 0 && bone > 0; up--)
                                bone = skeleton.parents[size_t(bone)];
                            As<Native::ScriptName>(put(*state, u"TrainBoneName")) = skeleton.bones[size_t(std::max(bone, 0))];
                        }
                    };
                    choose_film();
                }
                if (has(u"WaitForFullBlendTime"))
                {
                    deed.pushes = true;
                    As<ScriptObject*>(put(*state, u"Object")) = Pick(12) ? pushable() : nullptr, As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(8) ? child : -1;
                    for (const char16_t* speed : { u"MoveSpeedX", u"MoveSpeedY", u"ActMoveSpeedX", u"ActMoveSpeedY" })
                        As<float>(put(*state, speed)) = Pick(4) ? 60.0f * part() - 30.0f : 0.0f;
                    for (const char16_t* most : { u"MaxSpeedLeft", u"MaxSpeedRight", u"MaxSpeedPush", u"MaxSpeedPull" })
                        As<float>(put(*state, most)) = 10.0f + 60.0f * part();
                    As<float>(put(*state, u"TurnSpeed")) = Pick(3) ? 90.0f * part() - 45.0f : 0.0f, As<float>(put(*state, u"AnimRate")) = 2.0f * part(), As<float>(put(*state, u"SpeedInterpTime")) = Pick(4) ? part() : 0.0f;
                    As<float>(put(*state, u"WaitForFullBlendTime")) = Pick(2) ? 0.05f * part() : 0.0f, As<uint8_t>(put(*state, u"OldPhysics")) = uint8_t(Pick(3)), As<uint8_t>(put(person, u"Physics")) = 0;
                    As<Native::Vector>(put(person, u"InputMove")) = Pick(4) ? way_to(1.0f) : Native::Vector{};
                    const auto& own = m_live[m_program.Find(u"SHGame.CameraModePushObject")];
                    if (ScriptObject *const player = field(person, u"Controller"), *const camera = player ? field(*player, u"PlayerCamera") : nullptr; camera && is(*camera, u"SHGame.SHPlayerCamera") && !own.empty())
                    {
                        if (Pick(2))
                            As<ScriptObject*>(put(*camera, u"ActiveCameraMode")) = own[0];
                        As<float>(put(*m_machine.Use(own[0]), u"Weight")) = Pick(2) ? 0.0f : part();
                    }
                }
                if (has(u"TrajectoryTreeNode"))
                {
                    deed.on_path = true;
                    const std::u16string_view which = name;
                    uint8_t& phase = As<uint8_t>(put(*state, u"InternalState")) = uint8_t(which == u"Enter" ? 1 : which == u"Leave" ? 3 : which.starts_with(u"Fall") ? 6 : which == u"Idle" ? 5 : 4);
                    if (Pick(8) == 0)
                        phase = uint8_t(Pick(8));
                    As<ScriptObject*>(put(*state, u"TrajectoryTreeNode")) = branch, As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(8) ? child : -1;
                    for (const char16_t* flag : { u"bDisableLeftHandIK", u"bDisableItemAdditiveAnim" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location") + Native::Vector{ 0.0f, 0.0f, -84.0f };
                    Native::Vector on = at + way_to(20.0f);
                    if (is(*busy, u"SHGame.PawnActionTrajectoryEnter"))
                    {
                        const ScriptArray& path = As<ScriptArray>(put(*busy, u"m_Path"));
                        const uint32_t part_of = Pick(uint32_t(path.count - 1));
                        const auto end = [&](uint32_t k) { return Native::Field<Native::Vector>(m_machine, *m_machine.Use(reinterpret_cast<ScriptObject**>(path.data)[part_of + k]), u"Location"); };
                        const Native::Vector a = end(0), b = end(1);
                        const float to = part();
                        on = { a.x + (b.x - a.x) * to, a.y + (b.y - a.y) * to, a.z + (b.z - a.z) * to };
                        if (Pick(4))
                            As<Native::Vector>(put(person, u"Location")) = on + Native::Vector{ 0.0f, 0.0f, 84.0f };
                    }
                    As<Native::Vector>(put(*state, u"PointOnTrajectory")) = on, As<Native::Vector>(put(*state, u"BasePointOnTrajectory")) = way_to(100.0f);
                    const auto& bases = m_live[m_program.Find(u"Engine.Actor")];
                    As<ScriptObject*>(put(*state, u"Base")) = Pick(3) ? nullptr : m_machine.Use(bases[Pick(uint32_t(bases.size()))]);
                    if (ScriptObject* const below = bases[Pick(uint32_t(bases.size()))]; Pick(3) == 0 && below != &person && !field(*m_machine.Use(below), u"Base")) // nothing that stands on the person itself
                        As<ScriptObject*>(put(person, u"Base")) = below;
                    As<float>(put(*state, u"ForwardSpeed")) = Pick(6) ? 100.0f * part() : 0.0f, As<float>(put(*state, u"BackwardSpeed")) = Pick(6) ? 60.0f * part() : 0.0f;
                    As<float>(put(*state, u"Balance")) = Pick(5) == 0 ? 0.0f : Pick(2) ? 2.0f * part() - 1.0f : (Pick(2) ? -1.0f : 1.0f) * (0.9f + 0.1f * part());
                    As<float>(put(*state, u"BalanceDeltaSpeed")) = 3.0f * part() - 1.5f, As<float>(put(*state, u"BalanceChangeTimer")) = 0.1f * part(), As<float>(put(*state, u"FallDownTimer")) = Pick(3) ? 0.05f * part() : part();
                    As<float>(put(*state, u"EnterPointTime2Go")) = Pick(3) ? 0.2f * part() : 0.0f, As<Native::Vector>(put(*state, u"EnterPointLocationDelta")) = way_to(40.0f);
                    As<Native::Rotator>(put(*state, u"EnterPointRotationDelta")) = { int32_t(Pick(400)) - 200, int32_t(Pick(65536)) - 32768, 0 };
                    As<float>(put(*state, u"PreviousCylinderHeight")) = 60.0f + 30.0f * part(), As<float>(put(*state, u"PreviousCylinderRadius")) = 20.0f + 20.0f * part();
                    if (Pick(2))
                        As<float>(put(*state, u"ExpCoef")) = 3.0f * part();
                    if (const ScriptArray& sets = Native::Field<ScriptArray>(m_machine, mesh, u"AnimSets"); Pick(3) && sets.count)
                        fill(*state, u"AnimSets", { reinterpret_cast<ScriptObject**>(sets.data)[Pick(uint32_t(sets.count))] });
                    As<Native::Vector>(put(person, u"InputMove")) = Pick(4) ? way_to(1.0f) : Native::Vector{};
                    if (child >= 0 && Pick(2))
                    {
                        put(*branch, u"Children");
                        Native::Children(m_machine, *m_machine.Use(branch))[child].Get<float>(u"Weight") = Pick(3) ? part() : 0.0f;
                    }
                    const auto& own = m_live[m_program.Find(u"SHGame.CameraModeTrajectory")];
                    if (ScriptObject *const player = field(person, u"Controller"), *const camera = player ? field(*player, u"PlayerCamera") : nullptr; camera && is(*camera, u"SHGame.SHPlayerCamera") && Pick(4) && !own.empty())
                        As<ScriptObject*>(put(*camera, u"ActiveCameraMode")) = own[Pick(uint32_t(own.size()))];
                    if (person.type->by_name.contains({ m_world.Names().Index(u"HeartBeatEffect"), 0 }))
                        if (ScriptObject* const heart = field(person, u"HeartBeatEffect"))
                            As<bool>(put(*heart, u"bDisabled")) = Pick(4) == 0;
                    if (ScriptObject* const sequence = node ? m_machine.Use(field(*node, u"AnimSeq")) : nullptr)
                        As<float>(put(*node, u"CurrentTime")) = Native::Field<float>(m_machine, *sequence, u"SequenceLength") * part();
                }
                if (has(u"APTurnInfo"))
                {
                    deed.at_point = true;
                    const bool second = std::u16string_view(name).ends_with(u"2"), progress = std::u16string_view(name).starts_with(u"Progress");
                    As<int32_t>(put(*state, u"ActiveLinkId")) = Pick(12) ? int32_t(second) : int32_t(!second), As<int32_t>(put(*branch, u"ActiveChildIndex")) = Pick(6) ? child : -1;
                    for (const char16_t* flag : { u"bWalkToTarget", u"bSlideToTarget", u"bDisableRootMotion", u"bTeleported", u"bEnableRateChange", u"bEnableInputCheck", u"bAnimStarted" })
                        As<bool>(put(*state, flag)) = Pick(3) == 0;
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, person, u"Location");
                    As<Native::Vector>(put(*state, u"EndPos")) = at + way_to(150.0f), As<Native::Vector>(put(*state, u"EndDir")) = direction(), As<Native::Vector>(put(*state, u"SafeLocation")) = at + way_to(100.0f);
                    As<float>(put(*state, u"MoveTime2Go")) = Pick(4) ? 0.2f * part() : 0.0f, As<Native::Vector>(put(*state, u"MoveDelta")) = way_to(10.0f), As<float>(put(*state, u"AnimRate")) = part();
                    As<Native::Vector>(put(*state, u"SlideDeltaLocation")) = way_to(50.0f), As<Native::Rotator>(put(*state, u"SlideDeltaRotation")) = { int32_t(Pick(400)) - 200, int32_t(Pick(65536)) - 32768, 0 };
                    const Native::Members turn(m_machine, Native::Inside(m_machine, *state, u"APTurnInfo").Type(), put(*state, u"APTurnInfo"));
                    turn.Get<uint8_t>(u"TurnState") = uint8_t(Pick(2) ? 0 : Pick(6)), turn.Get<Native::Rotator>(u"TargetRotation") = { 0, int32_t(Pick(70000)), 0 }, turn.Get<float>(u"TurnTime2Go") = 0.2f * part();
                    turn.Get<Native::ScriptName>(u"TurnTreeName") = m_machine.NameFrom(u"Stand"), turn.Get<Native::ScriptName>(u"TurnLinkName") = m_machine.NameFrom(u"Turn");
                    As<float>(put(*state, u"PreviousCylinderRadius")) = 20.0f + 20.0f * part(), As<uint8_t>(put(*state, u"PawnPhysics")) = uint8_t(Pick(3)), As<uint8_t>(put(person, u"Physics")) = uint8_t(Pick(3));
                    As<uint8_t>(put(*state, u"InternalState")) = uint8_t(Pick(2) ? 0 : progress ? 2 + Pick(2) : 1);
                    As<uint8_t>(put(*state, u"AttachmentType")) = uint8_t(Pick(3));
                    As<Native::ScriptName>(put(*state, u"AttachmentBone")) = m_machine.NameFrom(Pick(4) ? u"RightHand" : u"Hips");
                    As<ScriptObject*>(put(*state, u"ActionToFinish")) = Pick(4) == 0 ? likely_action(u"SHGame.PawnActionSetProgress") : nullptr;
                    const std::vector<ScriptObject*> others = things();
                    fill(*state, u"OtherMeshes", others);
                    if (Pick(4))
                        fill(mesh, u"MeshesToTick", others);
                    if (Pick(3) == 0)
                    {
                        const ScriptArray& sets = Native::Field<ScriptArray>(m_machine, mesh, u"AnimSets");
                        if (sets.count)
                            fill(*state, u"AnimSets", { reinterpret_cast<ScriptObject**>(sets.data)[Pick(uint32_t(sets.count))] });
                    }
                }
                if (has(u"LocoTurnInfo"))
                {
                    const Native::Members turn(m_machine, Native::Inside(m_machine, *state, u"LocoTurnInfo").Type(), put(*state, u"LocoTurnInfo"));
                    turn.Get<uint8_t>(u"TurnState") = uint8_t(Pick(6)), turn.Get<Native::Rotator>(u"TargetRotation") = { 0, int32_t(Pick(70000)), 0 }, turn.Get<float>(u"TurnTime2Go") = 0.2f * part();
                    turn.Get<Native::ScriptName>(u"TurnTreeName") = m_machine.NameFrom(Pick(8) ? u"Stand" : u"Turn"), turn.Get<Native::ScriptName>(u"TurnLinkName") = m_machine.NameFrom(Pick(8) ? u"Turn" : u"Stand");
                    std::vector<ScriptObject*> before;
                    for (ScriptObject* one : Native::StatesOf(m_machine, *graph, false))
                        if (is(*m_machine.Use(one), u"SHGame.AnimStateStand") || is(*one, u"SHGame.AnimStateMove"))
                            before.push_back(one);
                    if (!before.empty())
                        As<ScriptObject*>(put(*state, u"m_PrevState")) = before[Pick(uint32_t(before.size()))];
                }
                for (const char16_t* flag : { u"bTransitionFinished", u"bPlayingDrop", u"bStunTerminated" })
                    if (has(flag))
                        As<bool>(put(*state, flag)) = Pick(4) == 0;
                if (has(u"DelayTime2Go"))
                    As<float>(put(*state, u"DelayTime2Go")) = 0.1f * part(), As<int32_t>(put(*state, u"DelayTick2Go")) = int32_t(Pick(3));
                if (has(u"OrigItemName"))
                {
                    for (const char16_t* flag : { u"bEnableSliding", u"bWalkToItem", u"bFlashlightInHand", u"bDisableLocomotionStyleChange", u"bDisableItemAdditiveAnimChange" })
                        As<bool>(put(*state, flag)) = Pick(2);
                    for (const char16_t* time : { u"TimeToRotate", u"TimeToMove" })
                        As<float>(put(*state, time)) = Pick(3) ? 0.1f * part() : 0.0f;
                    As<Native::Rotator>(put(*state, u"TargetRotation")) = { 0, int32_t(Pick(65536)) - 32768, 0 }, As<Native::Vector>(put(*state, u"MoveDelta")) = way_to(30.0f);
                    As<Native::ScriptName>(put(*state, u"OrigItemName")) = weapon_name();
                }
                if (has(u"LoopCounter"))
                {
                    As<int32_t>(put(*state, u"LoopCounter")) = int32_t(Pick(3)), As<ScriptObject*>(put(*state, u"PlayingSeqNode")) = node, As<ScriptObject*>(put(*state, u"ItemTreeNode")) = branch;
                    As<float>(put(*state, u"LoopStartTime")) = part(), As<float>(put(*state, u"LoopEndTime")) = part();
                    As<Native::ScriptName>(put(*state, u"WeaponName")) = Pick(4) ? As<Native::ScriptName>(put(mesh, u"ActualWeaponName")) : weapon_name();
                }
                if (has(u"StunLinkIdx"))
                    As<ScriptObject*>(put(*state, u"StunTreeNode")) = branch, As<int32_t>(put(*state, u"StunLinkIdx")) = Pick(6) ? child : 0, As<float>(put(*state, u"MinLoopRate")) = part(), As<float>(put(*state, u"MaxLoopRate")) = 3.0f * part();
                if (has(u"AnimSetArrayPtr") && busy && Pick(8))
                    deed.brought.push_back({ state, busy });
                if (node && Pick(3) == 0)
                {
                    deed.stage = &stage, deed.branch = branch, deed.node = node;
                    As<float>(put(*node, u"NodeTotalWeight")) = Pick(5) ? 0.5f : 0.0f;
                }
                return true;
            };
            uint32_t number = 0;
            for (ScriptObject* stage = Native::FirstStage(m_machine, mesh); stage; stage = Native::StageBelow(m_machine, *stage), number++)
            {
                if (Pick(4) == 0 || number == 0)
                {
                    if (Pick(3) == 0)
                    {
                        const ScriptArray& queue = As<ScriptArray>(put(*stage, u"m_ActionQueue"));
                        Native::ResizeArray(*puts.back().variable->element, As<ScriptArray>(put(*stage, u"m_ActionQueue")), int32_t(1 + Pick(3)));
                        for (int32_t k = 0; k < queue.count; k++)
                        {
                            ScriptObject* one = likely_action();
                            while (!one) // the original cannot end a queue with a gap in it, and never makes one
                                one = likely_action();
                            reinterpret_cast<ScriptObject**>(As<ScriptArray>(put(*stage, u"m_ActionQueue")).data)[k] = one;
                        }
                    }
                    ScriptObject* const busy = Pick(2) ? likely_action() : nullptr;
                    As<ScriptObject*>(put(*stage, u"m_ActiveAction")) = busy;
                }
                if (begins_to_die)
                    continue;
                if ((Pick(3) == 0 || (m_only.find('=') != std::string::npos && (!(m_only.ends_with("=Trajectory") || m_only.ends_with("=Ride") || ForNotes()) || number || Pick(4)))) && leaves_again(*stage))
                    continue;
                if (number)
                    continue;
                const bool stands = Pick(3) != 0;
                ScriptObject* state = nullptr;
                for (ScriptObject* one : Native::StatesOf(m_machine, *field(*stage, u"m_AnimGraph"), false))
                    if (m_program.Path(one->type->id) == (stands ? u"SHGame.AnimStateStand" : u"SHGame.AnimStateMove"))
                        state = m_machine.Use(one);
                if (!state)
                    continue;
                if (Pick(8) == 0) // on the way somewhere
                {
                    std::vector<ScriptObject*> ways;
                    for (ScriptObject* one : Native::StatesOf(m_machine, *field(*stage, u"m_AnimGraph"), false))
                        if (is(*one, u"OurGameAnim.AnimStatePlay"))
                            ways.push_back(m_machine.Use(one));
                    if (!ways.empty())
                    {
                        ScriptObject& way = *ways[Pick(uint32_t(ways.size()))];
                        As<ScriptObject*>(put(*stage, u"m_ActiveState")) = nullptr;
                        As<ScriptObject*>(put(*stage, u"m_TransitionState")) = &way, As<ScriptObject*>(put(*stage, u"m_PendingState")) = state;
                        for (const char16_t* name : { u"bSetSuccessToAction", u"bRejectActions", u"bFailActions", u"bAnimFinished" })
                            As<bool>(put(way, name)) = Pick(2);
                        for (const char16_t* name : { u"RootMotionMode", u"RootMotionRotationMode", u"CollideWorld", u"CollideActors" })
                            As<uint8_t>(put(way, name)) = uint8_t(Pick(3));
                        if (ScriptObject* const branch = Pick(2) ? Native::BranchNamed(m_machine, *stage, As<Native::ScriptName>(put(way, u"SubTreeName"))) : nullptr)
                        {
                            As<ScriptObject*>(put(way, u"AnimSubTreeNode")) = branch;
                            const Native::Children children(m_machine, *branch);
                            for (int32_t k = 0; k < children.Count() && !deed.node; k++)
                                if (children[k].Get<Native::ScriptName>(u"Name") == As<Native::ScriptName>(put(way, u"LinkName")))
                                    for (ScriptObject* one : Native::NodesBelow(m_machine, children.Node(k)))
                                        if (one && is(*one, u"Engine.AnimNodeSequence"))
                                            deed.stage = stage, deed.branch = branch, deed.node = m_machine.Use(one);
                            if (deed.node)
                                As<float>(put(*deed.node, u"NodeTotalWeight")) = Pick(5) ? 0.5f : 0.0f;
                        }
                        continue;
                    }
                }
                As<ScriptObject*>(put(*stage, u"m_ActiveState")) = state;
                if (!stands)
                {
                    As<float>(put(*state, u"RotationRate")) = 0.3f * part();
                    continue;
                }
                As<float>(put(*state, u"TurnTime")) = 2.0f * part(), As<float>(put(*state, u"PawnMovingTime")) = part();
                As<bool>(put(*state, u"bAllowSlidingTurn")) = Pick(2), As<bool>(put(*state, u"bTurnEndNotify")) = Pick(3) == 0;
                ScriptObject* const legs = Native::BranchNamed(m_machine, *stage, m_machine.NameFrom(u"Stand"));
                if (!legs)
                    continue;
                As<ScriptObject*>(put(*state, u"StandTreeNode")) = legs;
                if (Pick(2))
                    As<int32_t>(put(*legs, u"ActiveChildIndex")) = int32_t(Pick(3));
                const Native::Members turn(m_machine, Native::Inside(m_machine, *state, u"StandTurnInfo").Type(), put(*state, u"StandTurnInfo"));
                turn.Get<uint8_t>(u"TurnState") = uint8_t(Pick(6)), turn.Get<Native::Rotator>(u"TargetRotation") = { 0, int32_t(Pick(70000)), 0 };
                turn.Get<float>(u"TurnTime2Go") = 0.2f * part();
                turn.Get<Native::ScriptName>(u"TurnTreeName") = m_machine.NameFrom(Pick(8) ? u"Stand" : u"Turn"), turn.Get<Native::ScriptName>(u"TurnLinkName") = m_machine.NameFrom(Pick(8) ? u"Turn" : u"Stand");
                if (Pick(3) == 0)
                {
                    const int32_t child = Native::ChildNamed(m_machine, *legs, m_machine.NameFrom(Pick(8) ? u"Turn" : u"Stand"));
                    std::vector<ScriptObject*> nodes;
                    if (child >= 0)
                        for (ScriptObject* one : Native::NodesBelow(m_machine, Native::Children(m_machine, *legs).Node(child)))
                            if (one && is(*one, u"Engine.AnimNodeSequence"))
                                nodes.push_back(one);
                    if (!nodes.empty())
                    {
                        deed.stage = stage, deed.branch = legs, deed.node = m_machine.Use(nodes[Pick(uint32_t(nodes.size()))]);
                        As<float>(put(*deed.node, u"NodeTotalWeight")) = Pick(5) ? 0.5f : 0.0f;
                    }
                }
            }
            if (ScriptObject* move = Native::FirstStage(m_machine, mesh) ? Native::BranchNamed(m_machine, *Native::FirstStage(m_machine, mesh), m_machine.NameFrom(u"Move")) : nullptr)
                if (Pick(2))
                    As<float>(put(*move, u"NodeTotalWeight")) = Pick(2) ? 0.0f : 0.5f, As<int32_t>(put(*move, u"ActiveChildIndex")) = int32_t(Pick(2));
            if (round > 1 && Pick(2))
                deed.action = (deed.at_door || m_only.ends_with("=Door")) && Pick(4) ? likely_action(kDoorActions[Pick(4)]) : deed.shoots && Pick(4) ? likely_action(kFireActions[Pick(6)]) : deed.on_path && Pick(4) ? likely_action(kPathActions[Pick(5)]) : m_only.ends_with("=Trajectory") ? likely_action(u"SHGame.PawnActionTrajectoryEnter") : deed.rides && Pick(4) ? likely_action(kRideActions[Pick(5)]) : m_only.ends_with("=Ride") ? likely_action(u"SHGame.PawnActionRideEnter") : deed.pushes && Pick(4) ? likely_action(kPushActions[Pick(4)]) : m_only.ends_with("=Push") ? likely_action(u"SHGame.PawnActionPushStart") : deed.at_point && Pick(4) ? likely_action(kPointActions[Pick(6)]) : deed.fights && Pick(4) ? likely_action(kFightActions[Pick(4)]) : likely_action();
            if (m_only.ends_with("=Harm") && round && Pick(6)) // the person is hurt
                if (ScriptObject* const blow = likely_action(u"SHGame.PawnActionDamage"))
                {
                    deed.hurt = &person, deed.blow = blow;
                    const Native::Members info(m_machine, Native::Inside(m_machine, *blow, u"m_PawnDamageInfo").Type(), put(*blow, u"m_PawnDamageInfo"));
                    info.Get<bool>(u"m_Blocked") = Pick(3) != 0;
                    if (ScriptObject* const type = info.Get<ScriptObject*>(u"m_DamageType"))
                        if (ScriptObject* const like = m_machine.Use(m_machine.DefaultObject(type)); is(*like, u"SHGame.SHDamageType"))
                            As<bool>(put(*like, u"CanBeBlocked")) = Pick(4) != 0;
                    ScriptObject* const hands = field(person, u"m_InventoryController");
                    const auto& weapons = m_live[m_program.Find(u"SHGame.SHInventory_Weapon")];
                    if (hands && !weapons.empty())
                    {
                        const ScriptArray& points = As<ScriptArray>(put(*hands, u"m_AttachPoints"));
                        for (int32_t k = 0; k < points.count; k++)
                        {
                            ScriptObject* const weapon = Pick(3) ? m_machine.Use(weapons[Pick(uint32_t(weapons.size()))]) : nullptr;
                            ScriptObject* const spec = weapon ? field(*weapon, u"m_WeaponSpec") : nullptr;
                            Native::InList(m_machine, *hands, u"m_AttachPoints", points, k).Get<ScriptObject*>(u"m_Weapon") = spec ? weapon : nullptr;
                            if (!spec)
                                continue;
                            const Native::Members block(m_machine, Native::Inside(m_machine, *spec, u"m_15Block").Type(), put(*spec, u"m_15Block"));
                            block.Get<float>(u"m_Reduction") = 1.6f * part() - 0.3f, block.Get<uint8_t>(u"m_Quality") = uint8_t(Pick(4)), block.Get<int32_t>(u"m_WearOut") = int32_t(Pick(9));
                        }
                    }
                }
            if (ForNotes() && Pick(12)) // an animation comes to a note
            {
                const auto any_of = [&](const char16_t* cls) -> ScriptObject* {
                    const auto& some = m_live[m_program.Find(cls)];
                    return some.empty() ? nullptr : m_machine.Use(some[Pick(uint32_t(some.size()))]);
                };
                const auto one_of = [&](std::initializer_list<const char16_t*> names) { return m_machine.NameFrom(names.begin()[Pick(uint32_t(names.size()))]); };
                static constexpr const char16_t* kNotes[] = { u"SHGame.AnimNotifySHInfo", u"SHGame.AnimNotifySHInfo", u"SHGame.AnimNotifySHInfo", u"SHGame.SHInventoryAnimNotify", u"SHGame.SHInventoryAnimNotify", u"SHGame.SHSoundAnimNotify",
                    u"SHGame.SHSoundAnimNotify", u"SHGame.AnimNotifyToggleSkelControl", u"SHGame.SHInteractionAnimNotify", u"SHGame.AnimNotifyEntityBase", u"Engine.AnimNotify_Kismet", u"SHGame.SHAnimNotify_Pawn" };
                const bool throws = ForAttacks(), uses_hands = throws || m_only.ends_with("=Hands") || Acts();
                const uint32_t which = uses_hands ? 3 : Pick(4) ? Pick(5) : Pick(uint32_t(std::size(kNotes))); // mostly those that the states and the hands listen to
                g_running = "note " + std::to_string(which);
                ScriptObject* const note = any_of(kNotes[which]);
                ScriptObject* node = deed.node && Pick(4) ? deed.node : nullptr;
                if (!node && which != 9)
                {
                    std::vector<ScriptObject*> nodes;
                    const auto does = [&](ScriptObject& one) {
                        ScriptObject* const state = field(one, u"m_ActiveState");
                        return state && !is(*state, u"SHGame.AnimStateMove") && !is(*state, u"OurGameAnim.AnimStateVolatile");
                    };
                    bool some = false; // a stage where somebody does something in particular
                    for (ScriptObject* one = Native::FirstStage(m_machine, mesh); one; one = Native::StageBelow(m_machine, *one))
                        some |= does(*one);
                    some = some && Pick(8);
                    for (ScriptObject* one = Native::FirstStage(m_machine, mesh); one; one = Native::StageBelow(m_machine, *one))
                        if (some && !does(*one))
                            continue;
                        else if (ScriptObject* branch = Native::LastBranch(m_machine, *one); branch && Pick(3))
                            for (ScriptObject* below : Native::NodesBelow(m_machine, branch))
                                if (below && is(*below, u"Engine.AnimNodeSequence") && m_to_guest.contains(below))
                                    nodes.push_back(below);
                    if (!nodes.empty())
                        node = m_machine.Use(nodes[Pick(uint32_t(nodes.size()))]);
                }
                if (which >= 9 && which <= 10 && (!node || Pick(2))) // something else that is animated
                    node = any_of(u"Engine.AnimNodeSequence");
                if (which == 9)
                    for (int tries = 0; tries < 40; tries++)
                        if (ScriptObject* const c = node ? field(*node, u"SkelComponent") : nullptr; !c || !field(*c, u"Owner") || !is(*field(*c, u"Owner"), u"SHGame.Door"))
                            node = any_of(u"Engine.AnimNodeSequence");
                ScriptObject* const from = node ? field(*node, u"SkelComponent") : nullptr;
                ScriptObject* const owner = from ? field(*from, u"Owner") : nullptr;
                if (note && from)
                {
                    deed.note = note, deed.noted = node;
                    if (Pick(4))
                        deed.node = nullptr;
                    if (Pick(4))
                        As<float>(put(*node, u"NodeTotalWeight")) = std::initializer_list<float>{ 0.0f, 0.00005f, 0.5f, 0.85f, 0.95f, 1.0f, 1.0f }.begin()[Pick(7)];
                    const auto events = [&](const char16_t* cls, const char16_t* field_name, Native::ScriptName name) {
                        for (ScriptObject* actor : { owner, &person })
                            if (actor && Pick(4))
                            {
                                ScriptArray& list = As<ScriptArray>(put(*actor, u"GeneratedEvents"));
                                Native::ResizeArray(Native::ElementOf(m_machine, *actor, u"GeneratedEvents"), list, int32_t(Pick(3)));
                                for (int32_t k = 0; k < list.count; k++)
                                {
                                    ScriptObject* const event = any_of(cls);
                                    reinterpret_cast<ScriptObject**>(list.data)[k] = event;
                                    if (!event)
                                        continue;
                                    As<Native::ScriptName>(put(*event, field_name)) = Pick(4) ? name : Native::ScriptName{};
                                    As<bool>(put(*event, u"bEnabled")) = Pick(6), As<bool>(put(*event, u"bPlayerOnly")) = Pick(3) == 0;
                                    As<int32_t>(put(*event, u"MaxTriggerCount")) = int32_t(Pick(3)), As<int32_t>(put(*event, u"TriggerCount")) = int32_t(Pick(2));
                                }
                            }
                    };
                    if (which < 3)
                    {
                        // Mostly what the state listens to
                        using Infos = std::vector<uint8_t>;
                        ScriptObject* const stage = Native::Persons::StageOn(m_machine, *node);
                        ScriptObject* const way = stage ? As<ScriptObject*>(put(*stage, u"m_TransitionState")) : nullptr;
                        ScriptObject* const state = way ? way : stage ? As<ScriptObject*>(put(*stage, u"m_ActiveState")) : nullptr;
                        const auto in = [&](const char16_t* cls) { return state && is(*state, cls); };
                        const Infos infos = in(u"SHGame.AnimStateActionPoint") ? Infos{ 2, 3, 20, 21, 21 } : in(u"SHGame.AnimStateDamage") ? Infos{ 8, 8, 8, 7 } : in(u"SHGame.AnimStateAttack") ? Infos{ 3, 7, 7 } :
                            in(u"SHGame.AnimStateFire") ? Infos{ 16, 16, 15 } : Infos{ 2, 2, 2, 3 };
                        As<uint8_t>(put(*note, u"Info")) = Pick(8) ? infos[Pick(uint32_t(infos.size()))] : uint8_t(Pick(26));
                        for (const char16_t* turns : { u"BlockTurnInfo", u"LocoTurnInfo", u"APTurnInfo", u"StandTurnInfo" })
                            if (state && Pick(4) && state->type->by_name.contains({ m_world.Names().Index(turns), 0 }))
                                Native::Members(m_machine, Native::Inside(m_machine, *state, turns).Type(), put(*state, turns)).Get<uint8_t>(u"TurnState") = uint8_t(1 + Pick(4));
                        if (in(u"SHGame.AnimStateAttack"))
                            As<ScriptObject*>(put(*state, u"ActiveSequenceNode")) = Pick(5) ? node : nullptr;
                        if (in(u"SHGame.AnimStateDamage"))
                            As<bool>(put(*state, u"bKnockdownSequence")) = Pick(5), As<bool>(put(*state, u"bDoNotCheckKnockdown")) = Pick(5) == 0;
                        if (in(u"SHGame.AnimStateActionPoint"))
                            As<bool>(put(*state, u"bWalkToTarget")) = Pick(2);
                    }
                    else if (which < 5)
                    {
                        // Mostly what is due during such an action
                        ScriptObject* const stage = Native::Persons::StageOn(m_machine, *node);
                        ScriptObject* busy = stage ? As<ScriptObject*>(put(*stage, u"m_ActiveAction")) : nullptr;
                        if (stage && (Hits() || Shots() || (ForBlows() && busy)) && !(busy && is(*busy, u"SHGame.PawnActionAttackStandard")))
                            if (ScriptObject* const attack = any_of(u"SHGame.PawnActionAttackStandard"))
                                busy = As<ScriptObject*>(put(*stage, u"m_ActiveAction")) = attack;
                        if ((ForBlows() || Shots()) && busy)
                            As<int32_t>(put(*busy, u"m_Status")) = Pick(20) ? 2 : int32_t(Pick(6));
                        const auto does = [&](const char16_t* cls) { return busy && is(*busy, cls); };
                        using Ids = std::vector<uint8_t>;
                        const Ids ids = does(u"SHGame.PawnActionAttackStandard") ? Ids{ 6, 7, 8, 10, 15, 16, 17, 18, 19, 20, 21, 22 } : does(u"SHGame.PawnActionReload") ? Ids{ 9, 9, 10 } : does(u"SHGame.PawnActionDrop") ? Ids{ 2, 2, 3 } :
                            does(u"SHGame.PawnActionEquip") ? Ids{ 4 } : does(u"SHGame.PawnActionSwapItem") ? Ids{ 4, 5, 5 } : does(u"SHGame.PawnActionPickUp") ? Ids{ 1, 1, 5 } : Ids{ 5, 3 };
                        As<uint8_t>(put(*note, u"m_ID")) = Pick(8) ? ids[Pick(uint32_t(ids.size()))] : uint8_t(Pick(36));
                        if (Pick(2))
                            As<float>(put(*note, u"m_Time")) = -1.0f;
                        if (!uses_hands && Pick(2) && field(person, u"m_InventoryController")) // what the hands would do is a comparison of its own
                            As<ScriptObject*>(put(person, u"m_InventoryController")) = nullptr;
                        if (ScriptObject* const hands = uses_hands ? field(person, u"m_InventoryController") : nullptr; hands && busy)
                        {
                            FillHands(put, *hands, *busy);
                            if (Acts())
                            {
                                deed.action = deed.attack = deed.node = deed.note = nullptr, deed.blow = nullptr;
                                deed.hands = hands, deed.turns = 1 + Pick(2), deed.doings = FillActions(put, *hands);
                                m_acts = "; " + deed.doings.told + (deed.doings.added ? ", new " + Plain(deed.doings.added->path) : "") + "; ";
                            }
                            if (Shots())
                            {
                                deed.action = deed.attack = deed.node = nullptr, deed.blow = nullptr;
                                deed.hands = hands, deed.turns = Pick(4);
                                if (does(u"SHGame.PawnActionAttackStandard") && Pick(12))
                                    deed.loads = FillShot(put, *hands, *busy, *note);
                                deed.told += "; shoots, " + std::to_string(deed.turns) + " turns, note " + std::to_string(As<uint8_t>(put(*note, u"m_ID")));
                            }
                            else if (Hits())
                            {
                                m_strikes_at.clear(), deed.action = deed.attack = deed.node = nullptr, deed.blow = nullptr; // only the blow
                                deed.hands = hands, deed.turns = 1 + Pick(4), deed.at_self = Pick(3) == 0, deed.stops = Pick(3) == 0;
                                const ScriptArray& points = As<ScriptArray>(put(*hands, u"m_AttachPoints"));
                                for (int32_t i = 0; i < points.count; i++)
                                    if (ScriptObject* const one = m_machine.Use(Native::InList(m_machine, *hands, u"m_AttachPoints", points, i).Get<ScriptObject*>(u"m_AttackM")); one)
                                        deed.strikes.push_back(one);
                            }
                            if (throws && !Shots() && does(u"SHGame.PawnActionAttackStandard") && Pick(12))
                                ForBlows() ? FillBlow(put, *hands, *busy, *note, *node) : FillThrow(put, *hands, *busy, *note);
                            if (Breaks() && Pick(4))
                                for (int32_t i = 0; i < As<ScriptArray>(put(*hands, u"m_AttachPoints")).count; i++)
                                    if (ScriptObject* const weapon = m_machine.Use(Native::InList(m_machine, *hands, u"m_AttachPoints", As<ScriptArray>(put(*hands, u"m_AttachPoints")), i).Get<ScriptObject*>(u"m_Weapon")))
                                    {
                                        ScriptObject* const blow = m_machine.Use(Native::InList(m_machine, *hands, u"m_AttachPoints", As<ScriptArray>(put(*hands, u"m_AttachPoints")), i).Get<ScriptObject*>(u"m_AttackM"));
                                        ScriptObject* const model = blow ? field(*blow, u"m_DmgModel") : nullptr;
                                        if (blow && As<ScriptObject*>(put(*blow, u"m_AttackAction")) && model && As<ScriptArray>(put(*model, u"m_NData")).count < 2)
                                            continue; // the original would end that blow without an end
                                        deed.wears.push_back({ i, weapon, { 10.0f * part(), Pick(4) ? way_to(1.0f) : Native::Vector{}, Pick(3) ? Native::Vector{} : way_to(500.0f) } });
                                    }
                        }
                    }
                    else if (which < 7)
                    {
                        for (const char16_t* name : { u"m_PlayIfHidden", u"m_AllowOverlaps", u"m_StopPrevious", u"bShouldRemainActiveIfDropped" })
                            As<bool>(put(*note, name)) = Pick(2);
                        for (const char16_t* name : { u"m_FTimeOnDestroy", u"m_FTimeOnFailure", u"m_FTimeOnStop" })
                            As<float>(put(*note, name)) = Pick(3) ? 0.2f * float(Pick(4)) : -1.0f;
                        As<Native::ScriptName>(put(*note, u"m_BoneName")) = one_of({ u"None", u"RightHand", u"Head", u"Actor" });
                        if (owner && Pick(6) == 0)
                            As<bool>(put(*owner, u"bHidden")) = true;
                    }
                    else if (which == 7)
                    {
                        As<uint8_t>(put(*note, u"Operation")) = uint8_t(Pick(3)), As<bool>(put(*note, u"bEnableOnlyWhenAiming")) = Pick(2);
                        std::vector<ScriptObject*> controls;
                        Native::EachControl(m_machine, mesh, [&](ScriptObject& one, Native::ScriptName) { controls.push_back(m_machine.Use(&one)); });
                        Native::ScriptName name = one_of({ u"LeftHandIK", u"LeftHandIK", u"None", u"RightHandIK" });
                        if (!controls.empty() && Pick(2))
                        {
                            ScriptObject& control = *controls[Pick(uint32_t(controls.size()))];
                            name = Native::Field<Native::ScriptName>(m_machine, control, u"ControlName");
                            As<float>(put(control, u"ControlStrength")) = part(), As<bool>(put(control, u"bPropagateSetActive")) = Pick(2);
                            As<float>(put(control, u"BlendInTime")) = 0.5f * part(), As<float>(put(control, u"BlendOutTime")) = Pick(3) ? 0.5f * part() : 0.0f;
                        }
                        As<Native::ScriptName>(put(*note, u"SkelControlName")) = name;
                        As<bool>(put(mesh, u"bIsAiming")) = Pick(2);
                    }
                    else if (which == 8)
                    {
                        const Native::ScriptName name = one_of({ u"PlayDoorClose", u"PlayDoorLatch", u"PlayDoorRelease", u"PlayDoorOpen", u"Slam", u"NotifyOpenStart", u"NotifyPeekStart", u"NotifyOpenFromPeekStart", u"NotifyUnpeekStart",
                            u"NotifyCloseFrontLeft", u"NotifyCloseFrontRight", u"NotifyCloseBackLeft", u"NotifyCloseBackRight", u"StartOfAnimPlayback", u"Idle", u"None" });
                        As<Native::ScriptName>(put(*note, u"Id")) = name;
                        ScriptObject* const use = m_uses.empty() ? nullptr : m_machine.Use(m_uses[Pick(uint32_t(m_uses.size()))]);
                        ScriptObject* const target = any_of(std::initializer_list<const char16_t*>{ u"SHGame.Door", u"SHGame.Door", u"SHGame.ActionPoint2", u"SHGame.SHPickupStack_Weapon" }.begin()[Pick(4)]);
                        if (use && target)
                        {
                            As<ScriptObject*>(put(*use, u"m_Target")) = Pick(8) ? target : nullptr, As<ScriptObject*>(put(*use, u"m_Instigator")) = &person;
                            if (is(*target, u"SHGame.EntityBaseInteractions"))
                                As<ScriptObject*>(put(*target, u"m_CurrInteraction")) = Pick(4) ? use : nullptr;
                            if (ScriptObject* const action = Pick(6) ? likely_action(kDoorActions[Pick(4)]) : nullptr)
                            {
                                if (is(*action, u"SHGame.PawnActionInteraction"))
                                    As<ScriptObject*>(put(*action, u"m_Desc")) = use;
                                reinterpret_cast<ScriptObject**>(put(person, u"m_PawnStateData"))[14] = action;
                            }
                        }
                        events(u"SHGame.SeqEvent_InteractionAnimNotify", u"m_NotifyID", name);
                    }
                    else if (which == 9)
                        As<Native::ScriptName>(put(*note, u"Id")) = one_of({ u"PlayDoorCheck", u"Check", u"PlayDoorClose", u"PlayDoorClose", u"PlayDoorLatch", u"Latch", u"PlayDoorLock", u"PlayDoorOpen", u"PlayDoorSlam", u"PlayDoorRelease", u"PlayDoorUnlock", u"None" });
                    else if (which == 10)
                    {
                        const Native::ScriptName name = one_of({ u"Actor", u"Idle", u"None" });
                        As<Native::ScriptName>(put(*note, u"NotifyName")) = name;
                        events(u"Engine.SeqEvent_AnimNotify", u"NotifyName", name);
                    }
                    else
                    {
                        As<Native::ScriptName>(put(*note, u"m_ID")) = one_of({ u"HideHolsteredItems", u"ShowHolsteredItems", u"Idle" });
                        for (ScriptObject* item : m_live[m_program.Find(u"SHGame.SHInventory_Weapon")])
                        {
                            As<bool>(put(*m_machine.Use(item), u"m_InHolster")) = Pick(2);
                            if (ScriptObject* const c = field(*item, u"m_Mesh"))
                                As<bool>(put(*c, u"HiddenGame")) = Pick(2);
                        }
                    }
                }
                if (m_engine.noises && Pick(2)) // sounds that notes started before
                {
                    put(*m_engine.noises, u"m_Records");
                    ScriptArray& records = As<ScriptArray>(puts.back().value->data);
                    const ObjectVariable& element = Native::ElementOf(m_machine, *m_engine.noises, u"m_Records");
                    Native::ResizeArray(element, records, int32_t(Pick(4)));
                    for (int32_t k = 0; k < records.count; k++)
                    {
                        const Native::Members record(m_machine, *element.structure, records.data + size_t(k) * element.element_size);
                        record.Get<ScriptObject*>(u"m_Actor") = Pick(3) ? &person : Pick(2) ? owner : nullptr;
                        record.Get<ScriptObject*>(u"m_Action") = Pick(3) ? As<ScriptObject*>(put(*Native::FirstStage(m_machine, mesh), u"m_ActiveAction")) : nullptr;
                        ScriptArray& sounds = record.Get<ScriptArray>(u"m_Sounds");
                        Native::ResizeArray(record.ElementOf(u"m_Sounds"), sounds, int32_t(Pick(4)));
                        for (int32_t n = 0; n < sounds.count; n++)
                        {
                            const Native::Members one = record.InList(u"m_Sounds", n);
                            ScriptObject* const sound = Pick(8) ? any_of(Pick(2) ? u"SHGame.SHAudioComponent" : u"Engine.AudioComponent") : nullptr;
                            one.Get<ScriptObject*>(u"m_Sound") = sound, one.Get<int32_t>(u"m_Status") = int32_t(Pick(4)), one.Get<bool>(u"m_AllowOverlaps") = Pick(5);
                            for (const char16_t* name : { u"m_FTimeOnDestroy", u"m_FTimeOnFailure", u"m_FTimeOnStop" })
                                one.Get<float>(name) = Pick(3) ? 0.2f * float(Pick(4)) : -1.0f;
                            if (!sound)
                                continue;
                            As<bool>(put(*sound, u"bWasPlaying")) = Pick(4), As<bool>(put(*sound, u"bFinished")) = Pick(4) == 0, As<bool>(put(*sound, u"bAutoDestroy")) = Pick(2);
                            As<float>(put(*sound, u"FadeOutTargetVolume")) = Pick(4) ? 1.0f : 0.0f;
                        }
                    }
                }
            }
            const auto kind = [&](ScriptObject* o) { return o && o->type ? Plain(m_program.Path(o->type->id)) : std::string("none"); };
            const auto set = [&](ScriptObject& o, const char16_t* name) { return As<ScriptObject*>(put(o, name)); };
            ScriptObject* const stage = Native::FirstStage(m_machine, mesh);
            ScriptObject* const camera = controller ? field(*controller, u"PlayerCamera") : nullptr;
            char wishes[160];
            std::snprintf(wishes, sizeof(wishes), "wish %.3f %.3f, normalized %d, physics %d, player %d", double(wish.x), double(wish.y), int(normalized), int(As<uint8_t>(put(person, u"Physics"))),
                          controller && set(person, u"Controller") ? 1 + int(As<bool>(put(*controller, u"bIsPlayer"))) : 0);
            deed.told = std::exchange(m_acts, {}) + "in " + kind(set(*stage, u"m_ActiveState")) + "/" + kind(set(*stage, u"m_TransitionState")) + " busy " + kind(set(*stage, u"m_ActiveAction")) + " asked " + kind(deed.action) + (deed.action ? " " + std::to_string(As<int32_t>(put(*deed.action, u"m_Status"))) : "") + (deed.node ? " and an animation ends, " : ", ") + wishes + ", mode " +
                        (camera ? kind(set(*camera, u"ActiveCameraMode")) : "none") + ", style " + (set(mesh, u"LocomotionStyle") ? Plain(set(mesh, u"LocomotionStyle")->path) : "none");
            if (deed.note)
            {
                const char16_t* const what = is(*deed.note, u"SHGame.AnimNotifySHInfo") ? u"Info" : is(*deed.note, u"SHGame.SHInventoryAnimNotify") ? u"m_ID" : nullptr;
                deed.told += ", note " + kind(deed.note) + (what ? " " + std::to_string(int(As<uint8_t>(put(*deed.note, what)))) : "") + " at " + Plain(deed.noted->path);
            }
            for (ScriptObject* one = Native::StageBelow(m_machine, *stage); one; one = Native::StageBelow(m_machine, *one))
                if (set(*one, u"m_TransitionState") || set(*one, u"m_ActiveAction"))
                    deed.told += ", " + Plain(one->path) + " in " + kind(set(*one, u"m_ActiveState")) + "/" + kind(set(*one, u"m_TransitionState")) + " busy " + kind(set(*one, u"m_ActiveAction"));
            return deed;
        }
        // A class of ways to walk, as meshes and actions name them; or none
        ScriptObject* AnyStyle()
        {
            static constexpr const char16_t* kStyles[] = { u"Normal", u"BlindFire", u"Block", u"Charge", u"Combat", u"ScaredDown", u"ScaredNormal", u"Strafe" };
            if (Pick(20) == 0)
                return nullptr;
            const Native::DefinitionId id = m_program.Find(u"SHGame.LocomotionStyle" + std::u16string(kStyles[Pick(uint32_t(std::size(kStyles)))]));
            return m_world.Refer(id.package, id.object);
        }

        void RunFrames(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kParts, kAlone, kTogether, kNew, kSound, kMesh, kTree, kForm, kState, kWays };
            static constexpr const char* kNames[] = { "the turns of components", "frames with one actor", "frames with several actors", "the first turns of new actors", "sounds that slide", "meshes with bones", "animation trees", "forms of weapons", "states of characters" };
            uint32_t round = g_from, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            const uint32_t world = Read32(kWorld), world_ticked = Read32(world + 328);
            const auto is = [&](const ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            const auto list_of = [&](ScriptObject& o, const char16_t* name) {
                const ScriptArray& list = Native::Field<ScriptArray>(m_machine, o, name);
                return std::vector<ScriptObject*>(reinterpret_cast<ScriptObject**>(list.data), reinterpret_cast<ScriptObject**>(list.data) + list.count);
            };
            std::vector<ScriptObject*> all, known;
            for (const Native::Level& level : m_levels)
                for (ScriptObject* actor : level.with_tick)
                    if (actor && actor->type && m_to_guest.contains(actor))
                        all.push_back(actor);
            if (ForNotes()) // names that the game's code would only give now, so that notes can have them
            {
                GiveNames({ u"NotifyOpenStart", u"NotifyPeekStart", u"NotifyOpenFromPeekStart", u"NotifyUnpeekStart", u"NotifyCloseFrontLeft", u"NotifyCloseFrontRight", u"NotifyCloseBackLeft", u"NotifyCloseBackRight",
                            u"HideHolsteredItems", u"ShowHolsteredItems", u"PlayDoorCheck", u"PlayDoorClose", u"PlayDoorLatch", u"PlayDoorLock", u"PlayDoorOpen", u"PlayDoorSlam", u"PlayDoorRelease", u"PlayDoorUnlock", u"Check", u"Latch", u"Slam" });
            }
            constexpr uint32_t kLists = 0x837C5610; // who waits, 24 bytes for each group: the actors, and at 12 the components
            m_vectors = true;
            const auto run = [&](Way way, std::vector<ScriptObject*> actors, uint32_t i) {
                m_shown = bad[way] >= 5 ? m_show : 0; // five of them in full
                g_running = kNames[way] + std::string(" ") + Plain(actors[0]->path);
                g_arena = kArena;
                std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                m_random.seed(round);
                g_runs++;
                const float seconds = i ? 0.001f * float(1 + Pick(100)) : 1.0f / 30.0f;
                std::vector<Put> puts;
                const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                    const ObjectVariable& v = *to.type->by_name.at({ m_world.Names().Index(name), 0 });
                    puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                    Native::CopyValue(v, puts.back().value->data, to.data + v.offset);
                    return puts.back().value->data;
                };
                if (i && way < kSound)
                    for (ScriptObject* actor : actors)
                    {
                        if (way != kParts)
                        {
                            if (Pick(12) == 0)
                                As<bool>(put(*actor, u"bDeleteMe")) = true;
                            if (Pick(2))
                                As<uint8_t>(put(*actor, u"TickGroup")) = uint8_t(Pick(5));
                            if (Pick(3) == 0)
                                As<float>(put(*actor, u"CustomTimeDilation")) = 0.25f * float(1 + Pick(8));
                            if (Pick(6) == 0) // it had its turn already
                                As<bool>(put(*actor, u"bTicked")) = world_ticked != 0;
                        }
                        for (ScriptObject* c : list_of(*actor, u"AllComponents"))
                        {
                            if (!c || !m_to_guest.contains(c))
                                continue;
                            m_machine.Use(c);
                            if (Pick(3) == 0)
                                As<uint8_t>(put(*c, u"TickGroup")) = uint8_t(Pick(5));
                            if (Pick(10) == 0)
                                As<bool>(put(*c, Pick(2) ? u"bNeedsUpdateTransform" : u"bNeedsReattach")) = true;
                            if (Pick(12) == 0)
                                As<bool>(put(*c, u"bAttached")) = false;
                        }
                    }
                if (way == kSound)
                {
                    puts.clear();
                    if (is(*actors[0], u"SHGame.SHAudioComponent"))
                    {
                        for (const char16_t* name : { u"PlaybackTime", u"m_SrcPitchValue", u"m_SrcPitchTime", u"m_DstPitchValue", u"m_DstPitchTime" })
                            As<float>(put(*actors[0], name)) = 0.25f * float(Pick(9));
                        if (Pick(6) == 0)
                            As<float>(put(*actors[0], u"m_DstPitchTime")) = -1.0f;
                    }
                    else
                        for (const char16_t* name : { u"ActualGrade", u"LastGrade" })
                        {
                            const auto& sounds = m_live[m_program.Find(u"Engine.AudioComponent")];
                            const Native::Members grade(m_machine, Native::Inside(m_machine, *actors[0], name).Type(), put(*actors[0], name));
                            grade.Get<ScriptObject*>(u"Sound") = Pick(8) && !sounds.empty() ? sounds[Pick(uint32_t(sounds.size()))] : nullptr;
                            grade.Get<float>(u"FinalBlendVolume") = 0.1f * float(Pick(11)), grade.Get<float>(u"RemainingBlendTime") = 0.02f * float(Pick(8)), grade.Get<bool>(u"bFadeOutAnhdStop") = Pick(2);
                        }
                }
                ScriptName form_socket{};
                if (way == kForm)
                {
                    puts.clear();
                    const auto one_of = [&](const char16_t* cls) -> ScriptObject* {
                        const auto& some = m_live[m_program.Find(cls)];
                        return some.empty() ? nullptr : m_machine.Use(some[Pick(uint32_t(some.size()))]);
                    };
                    ScriptObject* shape = nullptr;
                    for (int tries = 0; tries < 20 && !shape; tries++) // mostly of a weapon
                        if (ScriptObject* const data = one_of(u"SHGame.SocketData_WeaponDamageModel"); data && Pick(12))
                        {
                            ScriptObject* const socket = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *data, u"Outer"));
                            shape = socket ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *socket, u"Outer")) : nullptr;
                            if (!shape || !is(*shape, u"Engine.SkeletalMesh"))
                            {
                                shape = nullptr;
                                continue;
                            }
                            ScriptArray& segments = As<ScriptArray>(put(*data, u"m_Segments"));
                            const ScriptArray& sockets = Native::Field<ScriptArray>(m_machine, *shape, u"Sockets");
                            Native::ResizeArray(Native::ElementOf(m_machine, *data, u"m_Segments"), segments, int32_t(Pick(10) ? 1 + Pick(6) : 0));
                            const auto socket_name = [&] { return Native::Field<ScriptName>(m_machine, *m_machine.Use(reinterpret_cast<ScriptObject**>(sockets.data)[Pick(uint32_t(sockets.count))]), u"SocketName"); };
                            for (int32_t k = 0; k < segments.count; k++)
                            {
                                const Native::Members one = Native::InList(m_machine, *data, u"m_Segments", segments, k);
                                one.Get<float>(u"m_Extent") = 0.5f * float(Pick(20));
                                one.Get<ScriptName>(u"m_SocketA") = Pick(40) ? socket_name() : ScriptName{}, one.Get<ScriptName>(u"m_SocketB") = Pick(40) ? socket_name() : ScriptName{};
                            }
                            for (int32_t k = 0; k < sockets.count; k++)
                                if (Pick(3))
                                    As<Native::Vector>(put(*m_machine.Use(reinterpret_cast<ScriptObject**>(sockets.data)[k]), u"RelativeLocation")) = { float(Pick(60)) - 30.0f, float(Pick(60)) - 30.0f, float(Pick(60)) - 30.0f };
                            if (Pick(4) == 0)
                                form_socket = Pick(2) ? Native::Field<ScriptName>(m_machine, *socket, u"SocketName") : socket_name();
                        }
                    if (shape)
                        As<ScriptObject*>(put(*actors[0], u"SkeletalMesh")) = shape;
                    ScriptObject& cache = *m_engine.blows;
                    As<int32_t>(put(cache, u"m_OptimalCachedWeapons")) = Pick(2) ? 0 : 8;
                    for (const char16_t* list : { u"m_WpnRecords", u"m_AnmRecords" }) // sometimes with one that is the class's own, for want of others
                    {
                        const bool weapons = list == std::u16string_view(u"m_WpnRecords");
                        ScriptArray& known = As<ScriptArray>(put(cache, list));
                        ScriptObject* const spare = m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(weapons ? u"SHGame.MeleeAttackCache_WpnRecord" : u"SHGame.MeleeAttackCache_AnimRecord")));
                        if (spare && m_to_guest.contains(spare) && Pick(2))
                        {
                            Native::ResizeArray(Native::ElementOf(m_machine, cache, list), known, known.count + 1);
                            reinterpret_cast<ScriptObject**>(known.data)[known.count - 1] = spare;
                        }
                        for (int32_t k = 0; k < known.count; k++)
                            if (ScriptObject* const one = m_machine.Use(reinterpret_cast<ScriptObject**>(known.data)[k]))
                            {
                                As<int32_t>(put(*one, u"m_RefCount")) = int32_t(Pick(3));
                                if (weapons && Pick(2))
                                    As<ScriptObject*>(put(*one, u"m_WpnModel")) = Pick(4) ? shape : nullptr, As<ScriptName>(put(*one, u"m_Socket")) = Pick(2) ? form_socket : ScriptName{};
                                else if (!weapons)
                                    As<ScriptObject*>(put(*one, u"m_WpnRecord")) = one_of(u"SHGame.MeleeAttackCache_WpnRecord");
                            }
                    }
                }
                const uint32_t drawn = way == kMesh ? Read32(m_to_guest.at(actors[0]) + 592) : 0;
                m_drawn.reset();
                Deed deed;
                if (way == kState && m_strikes.order.empty())
                {
                    for (uint32_t k = 0; k < Read32(0x837CE024); k++)
                        m_strikes.order.push_back(int32_t(Read32(Read32(0x837CE020) + 4 * k)));
                    m_strikes.now = int32_t(Read32(0x837CE02C));
                }
                if (way == kState)
                {
                    deed = MixStates(*actors[0], i, puts);
                    if (deed.attack && Pick(4) == 0) // with its bones, which an attack moves
                    {
                        deed.with_bones = true, deed.told += ", with its bones";
                        const ObjectVariable& stops = *actors[0]->type->by_name.at({ m_world.Names().Index(u"bStopAnimate"), 0 });
                        puts.push_back({ actors[0], &stops, std::make_unique<Block>(stops) });
                    }
                    g_running += " " + deed.told;
                }
                else if (i && way >= kMesh)
                    ShakeMesh(*actors[0], i, puts, drawn);
                if (way < kSound) // what lies far from the middle of the world and is led by its bodies: PhysX and Jolt are a rounding apart, 0.002 at 41,000
                    for (ScriptObject* mesh : m_live[m_program.Find(u"Engine.SkeletalMeshComponent")])
                        if (mesh && Native::Field<ScriptObject*>(m_machine, *m_machine.Use(mesh), u"PhysicsAssetInstance") && Native::Field<float>(m_machine, *mesh, u"PhysicsWeight") > 0.0f)
                        {
                            m_led[mesh] = 5e-3f, m_led_time = 0.25f * seconds; // time goes four times slower for some
                            for (ScriptObject* place : m_live[m_program.Find(u"SHGame.SHSocketRTimeData")])
                                m_led[place] = 5e-3f;
                        }
                const uint32_t new_in = Pick(5), scratch = Allocate(64), list = Allocate(uint32_t(4 * actors.size() + 256));
                const auto native = [&] {
                    PutNatively(puts);
                    if (way == kParts)
                        return Native::TickComponents(m_machine, m_engine, *actors[0], seconds, nullptr);
                    if (way == kState)
                    {
                        ScriptObject& mesh = *actors[0];
                        m_engine.brought = { deed.brought.begin(), deed.brought.end() };
                        m_engine.strikes = m_strikes;
                        if (deed.action)
                            Native::DoAction(m_machine, m_engine, mesh, deed.action);
                        if (deed.blow)
                            Native::Persons::HurtPerson(m_machine, m_engine, *deed.hurt, [&](const Native::Members& harm) {
                                const ObjectVariable& all = *deed.blow->type->by_name.at({ m_world.Names().Index(u"m_PawnDamageInfo"), 0 });
                                Native::CopyValue(all, harm.Data(), deed.blow->data + all.offset);
                            });
                        if (deed.note && !Native::HearNote(m_machine, m_engine, *deed.note, *deed.noted))
                            throw std::runtime_error("a note of a kind that is not known");
                        m_strikes_from.reset();
                        for (ScriptObject* strike : deed.strikes) // the way of the weapon was found out by where the mesh is; now somebody gets to where it may meet something
                            if (Native::Field<ScriptObject*>(m_machine, *strike, u"m_AttackAction") && !m_strikes_at.empty() && !deed.at_self)
                                if (ScriptObject* const its = Native::Field<ScriptObject*>(m_machine, *strike, u"m_DmgModel"))
                                {
                                    ScriptObject& model = *its;
                                    const Native::Vector here = Native::Field<Native::Vector>(m_machine, *Native::Field<ScriptObject*>(m_machine, *strike, u"m_Pawn"), u"Location");
                                    if (const ScriptArray& all = Native::Field<ScriptArray>(m_machine, model, u"m_NData"); all.count)
                                    {
                                        const Native::Vector one = Native::InList(m_machine, model, u"m_NData", all, 0).Get<Native::Vector>(u"m_Pos");
                                        for (const Native::Vector& at : m_strikes_at) // where nothing is between the eyes and the weapon, if there is such a place
                                        {
                                            m_strikes_from = { at.x + here.x - one.x, at.y + here.y - one.y, at.z + here.z - one.z };
                                            const Native::LineHit between = Native::WorldLine(m_machine, m_engine, Native::Field<ScriptObject*>(m_machine, *strike, u"m_Pawn"), { m_strikes_from->x, m_strikes_from->y, m_strikes_from->z + 80.0f }, at, {}, 0x2097);
                                            if (!between.actor && !between.component)
                                                break;
                                        }
                                    }
                                }
                        for (ScriptObject* strike : deed.strikes)
                        {
                            Native::Field<bool>(m_machine, *strike, u"m_StopOnHit") = deed.stops;
                            if (m_strikes_from && !deed.at_self)
                            {
                                Native::Vector& at = Native::Field<Native::Vector>(m_machine, *Native::Field<ScriptObject*>(m_machine, *strike, u"m_Pawn"), u"Location");
                                ScriptObject& model = *Native::Field<ScriptObject*>(m_machine, *strike, u"m_DmgModel");
                                const ScriptArray& nodes = Native::Field<ScriptArray>(m_machine, model, u"m_NData");
                                for (int32_t i = 0; i < nodes.count; i++)
                                {
                                    Native::Vector& one = Native::InList(m_machine, model, u"m_NData", nodes, i).Get<Native::Vector>(u"m_Pos");
                                    one = { one.x + (m_strikes_from->x - at.x), one.y + (m_strikes_from->y - at.y), one.z + (m_strikes_from->z - at.z) };
                                }
                                if (strike == deed.strikes.back())
                                    at = *m_strikes_from;
                            }
                            if (const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *strike, u"m_Targets"); deed.at_self && all.count)
                                Native::InList(m_machine, *strike, u"m_Targets", all, 0).Get<ScriptObject*>(u"m_Actor") = Native::Field<ScriptObject*>(m_machine, *strike, u"m_Pawn"), Native::InList(m_machine, *strike, u"m_Targets", all, 0).Get<ScriptObject*>(u"m_Component") = nullptr;
                        }
                        for (const auto& [shot, weapon] : deed.loads)
                            Native::ReadyToShoot(m_machine, m_engine, *shot, weapon);
                        for (const auto& one : deed.wears)
                            if (Native::Broken left; Native::WearWeapon(m_machine, m_engine, *one.weapon, one.wear, left))
                                Native::ChangeWeapon(m_machine, m_engine, *deed.hands, one.hand, left.weapon ? 1 : 2, left.weapon, left.model);
                        if (deed.doings.given)
                            Native::DoWithHands(m_machine, m_engine, *deed.hands, deed.doings.given);
                        if (deed.doings.added)
                            Native::PutInBag(m_machine, m_engine, Native::Field<ScriptObject*>(m_machine, *deed.hands, u"m_InvManager"), deed.doings.added, deed.doings.shows);
                        for (uint32_t k = 0; deed.hands && k < deed.turns; k++)
                            Native::TickHands(m_machine, m_engine, *deed.hands, seconds);
                        if (ForNotes() && m_engine.noises)
                            Native::TickNoteSounds(m_machine, m_engine, *m_engine.noises);
                        if (deed.node)
                            Native::StatesHearOfEnd(m_machine, m_engine, mesh, *deed.stage, *deed.branch, *deed.node);
                        Native::Field<bool>(m_machine, mesh, u"bStopAnimateWhenTerminated") = !deed.with_bones; // the bones have a comparison of their own
                        if (!deed.hands)
                            Native::TickMesh(m_machine, m_engine, mesh, seconds);
                        if (deed.pushed)
                            Native::TickPushed(m_machine, m_engine, *deed.pushed, seconds);
                        if (deed.attack && !deed.with_bones)
                            Native::Persons::MoveByAttack(m_machine, m_engine, *deed.attack, seconds);
                        return;
                    }
                    if (way == kTree)
                        return Native::TickTree(m_machine, m_engine, *actors[0], seconds), Native::TickControls(m_machine, *actors[0], seconds);
                    if (way == kForm)
                        return void(Native::FormOf(m_machine, m_engine, *actors[0], form_socket));
                    if (way >= kSound)
                        return Native::TickComponent(m_machine, m_engine, *actors[0], seconds);
                    for (Native::Level& level : m_engine.levels)
                        level.with_tick.clear();
                    m_engine.levels[0].with_tick = actors;
                    Native::BeginFrame(m_engine);
                    if (way == kNew)
                    {
                        m_engine.tick_group = uint8_t(new_in), m_engine.made_meanwhile = actors;
                        return Native::TickNewActors(m_machine, m_engine, seconds);
                    }
                    for (const Native::TickTurn turn : { Native::TickTurn::Before, Native::TickTurn::During, Native::TickTurn::AfterBodies })
                        Native::TickGroup(m_machine, m_engine, turn, seconds);
                    Native::RenewComponents(m_machine, m_engine);
                    for (const Native::TickTurn turn : { Native::TickTurn::AfterUpdate, Native::TickTurn::Effects })
                        Native::TickGroup(m_machine, m_engine, turn, seconds);
                };
                const uint32_t form_index = way == kForm ? GuestIndex(std::u16string(m_world.Names().Text(form_socket.index))) : 0;
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    if (m_drawn)
                        Write32(drawn + 16, m_drawn->first), Write32(drawn + 20, m_drawn->second);
                    uint32_t failed = 0;
                    uint64_t result = 0;
                    const auto call = [&](uint32_t function, uint32_t self, uint32_t second, uint32_t third) {
                        if (failed)
                            return;
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = self, ctx.r4.u64 = second, ctx.r5.u64 = third, ctx.r6.u64 = 0, ctx.f1.f64 = double(seconds);
                        failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        result = ctx.r3.u64;
                    };
                    if (way == kParts)
                    {
                        call(0x8260A908, m_to_guest.at(actors[0]), 0, 2);
                        return failed;
                    }
                    if (way == kState)
                    {
                        const uint32_t mesh = m_to_guest.at(actors[0]), functions = Read32(mesh);
                        const auto offset = [&](const ScriptObject& o, const char16_t* name) { return Guest(*o.type->by_name.at({ m_world.Names().Index(name), 0 })).offset; };
                        for (const auto& [state, action] : deed.brought)
                            Write32(m_to_guest.at(state) + offset(*state, u"AnimSetArrayPtr"), m_to_guest.at(action) + offset(*action, u"m_AnimSets"));
                        for (const Put& one : puts)
                            if (one.variable->name == Native::ScriptName{ m_world.Names().Index(u"m_Path"), 0 } && is(*one.object, u"SHGame.PawnActionTrajectoryEnter"))
                            {
                                ScriptObject* const use = Native::Field<ScriptObject*>(m_machine, *one.object, u"m_Desc");
                                ScriptObject* const place = Native::Field<ScriptObject*>(m_machine, *use, u"m_Target"); // whose cameras the action has the address of
                                if (place && is(*place, u"SHGame.ActionPoint2_Trajectory")) // or another action took the same use for something else
                                    Write32(m_to_guest.at(one.object) + offset(*one.object, u"m_CamSettings"), m_to_guest.at(place) + offset(*place, u"m_CamSettings"));
                            }
                        if (deed.action)
                            call(Read32(functions + 660), mesh, m_to_guest.at(deed.action), 0);
                        if (deed.blow && !failed) // function 1448
                            call(Read32(Read32(m_to_guest.at(deed.hurt)) + 1448), m_to_guest.at(deed.hurt), m_to_guest.at(deed.blow) + offset(*deed.blow, u"m_PawnDamageInfo"), 0);
                        if (deed.note)
                            call(Read32(Read32(m_to_guest.at(deed.note)) + 284), m_to_guest.at(deed.note), m_to_guest.at(deed.noted), 0);
                        for (ScriptObject* strike : failed ? std::vector<ScriptObject*>{} : deed.strikes)
                        {
                            const uint32_t blow = m_to_guest.at(strike);
                            const auto& flag = Guest(*strike->type->by_name.at({ m_world.Names().Index(u"m_StopOnHit"), 0 }));
                            Write32(blow + flag.offset, deed.stops ? Read32(blow + flag.offset) | flag.mask : Read32(blow + flag.offset) & ~flag.mask);
                            if (m_strikes_from && !deed.at_self)
                            {
                                const uint32_t at = Read32(blow + offset(*strike, u"m_Pawn")) + 84, model = Read32(blow + offset(*strike, u"m_DmgModel"));
                                const ScriptObject& its = *Native::Field<ScriptObject*>(m_machine, *strike, u"m_DmgModel");
                                const uint32_t nodes = model + offset(its, u"m_NData");
                                for (uint32_t k = 0; k < 3; k++)
                                {
                                    const float to = (&m_strikes_from->x)[k], off = to - std::bit_cast<float>(Read32(at + 4 * k));
                                    for (uint32_t i = 0; i < Read32(nodes + 4); i++) // 16 bytes each, the place first
                                        Write32(Read32(nodes) + 16 * i + 4 * k, std::bit_cast<uint32_t>(std::bit_cast<float>(Read32(Read32(nodes) + 16 * i + 4 * k)) + off));
                                    if (strike == deed.strikes.back())
                                        Write32(at + 4 * k, std::bit_cast<uint32_t>(to));
                                }
                            }
                            const uint32_t all = blow + offset(*strike, u"m_Targets");
                            if (deed.at_self && Read32(all + 4))
                                Write32(Read32(all), Read32(blow + offset(*strike, u"m_Pawn"))), Write32(Read32(all) + 4, 0);
                        }
                        for (const auto& [shot, weapon] : deed.loads)
                            call(0x82B076A8, m_to_guest.at(shot), weapon ? m_to_guest.at(weapon) : 0, 0);
                        for (const auto& one : deed.wears)
                        {
                            const uint32_t left = Allocate(64), record = Allocate(64);
                            for (uint32_t i = 0; i < 64; i += 4)
                                Write32(left + i, 0), Write32(record + i, 0);
                            Write32(record, std::bit_cast<uint32_t>(one.wear.amount));
                            for (uint32_t i = 0; i < 3; i++)
                                Write32(record + 20 + 4 * i, std::bit_cast<uint32_t>((&one.wear.way.x)[i])), Write32(record + 32 + 4 * i, std::bit_cast<uint32_t>((&one.wear.push.x)[i]));
                            call(0x82B00890, m_to_guest.at(one.weapon), record, left);
                            if (failed || !(result & 0xFF))
                                continue;
                            PPCContext& ctx = NewContext();
                            const uint32_t weapon = Read32(left), model = Read32(left + 40);
                            ctx.r3.u64 = m_to_guest.at(deed.hands), ctx.r4.u64 = uint32_t(one.hand), ctx.r5.u64 = weapon ? 1 : 2, ctx.r6.u64 = model != 0, ctx.r7.u64 = weapon, ctx.r8.u64 = model;
                            failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82AF36C8));
                        }
                        if (deed.doings.given)
                            call(Read32(Read32(m_to_guest.at(deed.hands)) + 292), m_to_guest.at(deed.hands), m_to_guest.at(deed.doings.given), 0);
                        if (deed.doings.added)
                            call(0x82AF5290, Read32(m_to_guest.at(deed.hands) + offset(*deed.hands, u"m_InvManager")), m_to_guest.at(deed.doings.added), deed.doings.shows);
                        for (uint32_t k = 0; deed.hands && k < deed.turns; k++) // function 288
                            call(Read32(Read32(m_to_guest.at(deed.hands)) + 288), m_to_guest.at(deed.hands), 0, 0);
                        if (ForNotes() && m_engine.noises)
                            call(0x82C6A878, m_to_guest.at(m_engine.noises), 0, 0);
                        if (deed.node && !failed)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = mesh, ctx.r4.u64 = m_to_guest.at(deed.stage), ctx.r5.u64 = m_to_guest.at(deed.branch), ctx.r6.u64 = m_to_guest.at(deed.node), ctx.f1.f64 = ctx.f2.f64 = 0.0;
                            failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(functions + 680)));
                        }
                        const auto& flag = Guest(*actors[0]->type->by_name.at({ m_world.Names().Index(u"bStopAnimateWhenTerminated"), 0 }));
                        Write32(mesh + flag.offset, deed.with_bones ? Read32(mesh + flag.offset) & ~flag.mask : Read32(mesh + flag.offset) | flag.mask);
                        if (!deed.hands)
                            call(Read32(functions + 308), mesh, 0, 0);
                        if (deed.pushed)
                            call(Read32(Read32(m_to_guest.at(deed.pushed)) + 908), m_to_guest.at(deed.pushed), 0, 0);
                        if (deed.attack && !deed.with_bones)
                            call(Read32(Read32(m_to_guest.at(deed.attack)) + 316), m_to_guest.at(deed.attack), 0, 0);
                        return failed;
                    }
                    if (way == kTree)
                    {
                        call(0x82708B08, m_to_guest.at(actors[0]), 0, 0), call(0x8270C160, m_to_guest.at(actors[0]), 0, 0);
                        return failed;
                    }
                    if (way == kForm)
                    {
                        const uint32_t name = Allocate(8);
                        Write32(name, form_index), Write32(name + 4, form_socket.number);
                        call(0x82B0F280, m_to_guest.at(m_engine.blows), m_to_guest.at(actors[0]), name);
                        return failed;
                    }
                    if (way >= kSound)
                    {
                        const uint32_t c = m_to_guest.at(actors[0]);
                        call(Read32(Read32(c) + 308), c, 0, 0);
                        return failed;
                    }
                    for (uint32_t k = 0; k < Read32(world + 72); k++)
                        Write32(Read32(Read32(world + 68) + 4 * k) + 588, 0);
                    const uint32_t level = Read32(Read32(world + 68));
                    Write32(level + 584, list), Write32(level + 588, uint32_t(actors.size())), Write32(level + 592, uint32_t(actors.size()) + 64);
                    for (size_t k = 0; k < actors.size(); k++)
                        Write32(list + uint32_t(4 * k), m_to_guest.at(actors[k]));
                    Write32(world + 324, 1);
                    call(0x82605FC0, scratch, 0, 0);
                    if (way == kNew)
                    {
                        Write32(world + 332, new_in), Write32(world + 312, list), Write32(world + 316, uint32_t(actors.size())), Write32(world + 320, 0);
                        call(new_in == 1 ? 0x8260AC18 : 0x8260AAE0, world, 0, 2);
                        Write32(world + 312, 0), Write32(world + 324, 0), Write32(world + 332, 0);
                        return failed;
                    }
                    constexpr uint32_t kGroups[] = { 0x826152E0, 0x826154D0, 0x826156C8, 0x826158C0, 0x82615AB8 };
                    for (uint32_t group = 0; group < 5 && !failed; group++)
                    {
                        if (group == 3) // 8260C330
                        {
                            Write32(world + 336, 1);
                            for (uint32_t k = 0; k < Read32(level + 588) && !failed; k++)
                                if (const uint32_t actor = Read32(Read32(level + 584) + 4 * k); actor && !(Read32(actor + 176) >> 28 & 1) && !(Read32(actor + 8) >> 29 & 1) && !(Read32(actor + 12) & 0x600))
                                    call(Read32(Read32(actor) + 792), actor, 0, 0);
                            Write32(world + 336, 0);
                        }
                        Write32(world + 332, group);
                        call(kGroups[group], world, 0, 2);
                        const uint32_t components = kLists + 24 * (group - 1) + 12;
                        for (uint32_t k = 0; group && k < Read32(components + 4) && !failed; k++)
                        {
                            const uint32_t c = Read32(Read32(components) + 4 * k);
                            call(Read32(Read32(c) + 48), c, 0, 0);
                            if (!uint32_t(result) && Read32(c + 80) >> 31)
                                call(Read32(Read32(c) + 308), c, 0, 0);
                        }
                    }
                    Write32(world + 324, 0), Write32(world + 332, 0);
                    return failed;
                };
                std::string why;
                constexpr const char16_t* kWeights = u"Engine.SkeletalMeshComponent.AnimTickWeightsArray";
                if (std::any_of(puts.begin(), puts.end(), [&](const Put& one) { return way == kState && m_world.Names().Text(one.variable->name) == u"OtherMeshes"; }))
                    m_unset = kWeights; // things may get another tree; the original does not set the new ones
                m_unset_five = Hits() ? kWeights : nullptr;
                if (m_body_strikes) // what the original keeps of the last two points has no meaning; the others show in m_DbgTrailsN
                    m_unset = u"SHGame.MeleeAttackCache_AnimRecord.m_AnimData";
                if (ForNotes()) // the original makes room and leaves in it what was there
                    m_unset_too = u"SHGame.SHMeleeWeaponDamageModel.m_NData", m_unset_three = u"SHGame.SHMeleeWeaponDamageModel.m_SData";
                m_unset_four = ForNotes() ? u"SHGame.PlayerAnimCache.m_AnimSetRecords" : nullptr; // in no order: compared below
                const int outcome = Both(kNames[way], (way == kState ? deed.told : std::to_string(actors.size()) + " actors") + ", round " + std::to_string(round), *actors[0], round, why, native, original,
                                         way == kParts || way >= kSound ? std::function<void(const Check&, const Differ&)>() : [&](const Check&, const Differ& differ) {
                                             if (ForNotes())
                                                 CompareAnimSets(differ);
                                             for (uint32_t k = 0; k < 8; k++)
                                             {
                                                 const std::vector<ScriptObject*>& own = k % 2 ? m_engine.later[k / 2].components : m_engine.later[k / 2].actors;
                m_unset = nullptr;
                                                 std::string theirs, ours;
                                                 for (uint32_t n = 0, at = kLists + 12 * k; n < Read32(at + 4); n++)
                                                     theirs += Plain(ObjectFrom(Read32(at) + 4 * n)->path) + " ";
                                                 for (const ScriptObject* o : own)
                                                     ours += Plain(o->path) + " ";
                                                 if (theirs != ours)
                                                     differ(std::string(k % 2 ? "components" : "actors") + " that wait for group " + std::to_string(k / 2 + 1), theirs, ours);
                                             }
                                         });
                m_unset_too = m_unset_three = m_unset_four = m_unset_five = nullptr, m_body_strikes = false;
                m_drawn.reset();
                m_led.clear();
                m_engine.ticking = m_engine.ticked_late = false, m_engine.tick_group = 0, m_engine.made_meanwhile.clear();
                for (auto& later : m_engine.later)
                    later = {};
                good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                if (g_list_notes && way == kState && deed.note)
                {
                    ScriptObject* const on = Native::Persons::StageOn(m_machine, *deed.noted);
                    std::printf("NOTE %s | %s\n", outcome == 1 ? "same" : outcome == 0 ? "bad" : why.c_str(), (deed.told + (on ? " on " + Plain(on->path) : " on none")).c_str());
                }
                if (outcome < 0)
                    reasons[way][why]++;
                return outcome;
            };
            const auto wanted = [&](Way way) { return m_only.size() <= 6 || std::string(kNames[way]).find(m_only.substr(6, m_only.find('=') - 6)) != std::string::npos; };
            if (m_only.size() > 6)
                all.clear();
            for (ScriptObject* actor : all)
            {
                bool always = true; // whether nothing in its turns was left out
                for (uint32_t i = 0; i < std::max(2u, m_rounds / 5); i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    run(kParts, { actor }, i);
                    always &= run(kAlone, { actor }, i) == 1;
                }
                if (always)
                    known.push_back(actor);
            }
            for (uint32_t i = 0; i < 4 * m_rounds && known.size() > 1; i++, round++)
            {
                m_random.seed(round);
                std::vector<ScriptObject*> some = known;
                std::shuffle(some.begin(), some.end(), m_random);
                some.resize(std::min<size_t>(some.size(), 2 + i % 30));
                run(kTogether, some, i % 5);
                run(kNew, some, 1 + i);
            }
            for (const auto& [address, object] : m_by_address)
                if (object->type && m_to_guest.contains(object) && m_to_guest.at(object) == address && (is(*object, u"SHGame.SHAudioComponent") || is(*object, u"SHGame.SHGradedAudioComponent")))
                    for (uint32_t i = 0; wanted(kSound) && i < 4 * m_rounds; i++, round++)
                        run(kSound, { m_machine.Use(object) }, 1 + i);
            for (const auto& [address, object] : m_by_address)
                if (object->type && m_to_guest.contains(object) && m_to_guest.at(object) == address && !m_world.IsClassDefault(*object) && is(*object, u"Engine.SkeletalMeshComponent") && Read32(address + 508) && Read32(address + 80) >> 31)
                    for (uint32_t i = 0; i < 4 * m_rounds * (is(*object, u"SHGame.SHAnimSkelMeshComponent") ? 10 : 1); i++, round++) // these have the title's own nodes
                        for (const Way way : { kMesh, kTree })
                            if (round % g_parts == g_part && wanted(way))
                                run(way, { m_machine.Use(object) }, i);
            for (ScriptObject* mesh : m_live[m_program.Find(u"Engine.SkeletalMeshComponent")])
                if (mesh && m_to_guest.contains(mesh) && !m_world.IsClassDefault(*mesh) && m_engine.blows)
                    for (uint32_t i = 0; wanted(kForm) && i < 4 * m_rounds; i++, round++)
                        if (round % g_parts == g_part)
                            run(kForm, { m_machine.Use(mesh) }, 1 + i);
            if (wanted(kState))
                std::printf("states from round %u\n", round); // to make one of them again: --from
            if (wanted(kState))
                for (ScriptObject* person : m_live[m_program.Find(u"SHGame.SHPlayerPawn")])
                    if (ScriptObject* mesh = m_to_guest.contains(person) && !m_world.IsClassDefault(*person) ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(person), u"Mesh") : nullptr; mesh && m_to_guest.contains(mesh))
                        if (ScriptObject* tree = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(mesh), u"Animations"); tree && is(*m_machine.Use(tree), u"OurGameAnim.CustomAnimTree"))
                            for (uint32_t i = 0; i < 100 * m_rounds; i++, round++)
                                if (round % g_parts == g_part)
                                    run(kState, { mesh }, 1 + i);
            m_vectors = m_from_bodies = false, m_of_bodies = 1e-3f;
            for (size_t i = 0; i < kWays; i++)
                Report(kNames[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Marks on the player's map: out of the world, and in again, with what they say of themselves made up.
        void RunMarks(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const char* const names[] = { "marks that leave the map", "marks that enter the map" };
            uint32_t round = 0, good[2] = {}, bad[2] = {}, left[2] = {};
            std::map<std::string, uint32_t> reasons[2];
            for (const auto& [address, object] : m_by_address)
            {
                const uint32_t at = address;
                if (!object->type || m_world.IsClassDefault(*object) || at != m_to_guest.at(object) || !m_program.IsA(object->type->id, m_program.Find(u"SHGame.SHMapComponent")) || !Read32(at + 76))
                    continue;
                for (uint32_t i = 0; i < 24; i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    const size_t way = i % 2;
                    m_shown = bad[way] ? m_show : 0;
                    g_running = names[way] + std::string(" ") + Plain(object->path);
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round);
                    g_runs++;
                    const uint32_t matrix = Allocate(64), owner = Read32(at + 76), scene = Read32(at + 72);
                    Native::Matrix parent;
                    for (uint32_t k = 0; k < 16; k++)
                        Write32(matrix + 4 * k, std::bit_cast<uint32_t>(parent.m[k / 4][k % 4] = k % 5 ? 0.0f : 1.0f));
                    ScriptObject* const o = m_machine.Use(object);
                    ScriptObject* const actor = Native::Field<ScriptObject*>(m_machine, *o, u"Owner");
                    std::vector<std::function<void(bool)>> changes;
                    const auto change = [&](ScriptObject& to, const char16_t* name, uint32_t value) {
                        const auto found = to.type->by_name.find({ m_world.Names().Index(name), 0 });
                        if (found == to.type->by_name.end())
                            return;
                        const auto* const v = found->second;
                        const uint32_t there = m_to_guest.at(&to) + Guest(*v).offset, mask = Guest(*v).mask;
                        changes.push_back([this, &to, name, v, there, mask, value](bool is_native) {
                            if (Guest(*v).element_size == 4)
                                is_native ? void(Native::Field<bool>(m_machine, to, name) = value & 1) : Write32(there, value & 1 ? Read32(there) | mask : Read32(there) & ~mask);
                            else
                                (is_native ? *reinterpret_cast<uint8_t*>(&Native::Field<uint8_t>(m_machine, to, name)) : GuestMemory::Base()[there]) = uint8_t(value);
                        });
                    };
                    if (i > 1)
                    {
                        for (const char16_t* flag : { u"bIsExplored", u"bIsHidden", u"bNeedsSave" })
                            if (Pick(2))
                                change(*o, flag, Pick(2));
                        change(*o, u"Visibility", Pick(3)), change(*o, u"DisplayIn", Pick(4)), change(*o, u"ZOrder", Pick(8));
                        if (m_program.IsA(actor->type->id, m_program.Find(u"SHGame.SmashableActor")))
                            change(*actor, u"State", Pick(4));
                    }
                    std::vector<Put> puts;
                    if (i > 1 && m_program.IsA(actor->type->id, m_program.Find(u"SHGame.Door")))
                        VaryDoor(*actor, puts), change(*o, u"bShowEvenNotUsedByPlayer", Pick(2));
                    const bool returns = Pick(3) == 0;
                    const auto native = [&] {
                        m_engine.search = int32_t(Read32(0x837A99EC));
                        PutNatively(puts);
                        for (const auto& one : changes)
                            one(true);
                        Native::DetachComponent(m_machine, m_engine, *o, returns);
                        if (way == 1)
                            Native::AttachComponent(m_machine, m_engine, *o, actor, parent);
                    };
                    const auto original = [&] {
                        PutInOriginal(puts);
                        for (const auto& one : changes)
                            one(false);
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = at, ctx.r4.u64 = returns;
                        uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x824ABCD0));
                        if (way == 1 && !failed)
                        {
                            PPCContext& next = NewContext();
                            next.r3.u64 = at, next.r4.u64 = scene, next.r5.u64 = owner, next.r6.u64 = matrix;
                            failed = RunOriginal(next, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x824ABBD0));
                        }
                        return failed;
                    };
                    std::string why;
                    const int outcome = Both(names[way], "way " + std::to_string(i), *o, round, why, native, original, nullptr);
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            }
            for (size_t i = 0; i < 2; i++)
                Report(names[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        void Report(const char* what, uint32_t good, uint32_t bad, uint32_t left, const std::map<std::string, uint32_t>& reasons, uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong,
                    uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            if (!(good + bad + left))
                return;
            functions++, runs += good, abandoned += left;
            if (bad)
                wrong++, std::printf("DIFFERENT: %s (%u the same)\n", what, good);
            else if (good)
                compared++;
            else
                untested++, missing[reasons.begin()->first]++;
            if (m_list)
            {
                std::printf("%s: %u the same, %u different, %u left out\n", what, good, bad, left);
                for (const auto& [reason, count] : reasons)
                    std::printf("    %u left out: %s\n", count, reason.c_str());
            }
        }

        void RunSteps(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            struct Count
            {
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> why;
            };
            constexpr uint32_t kFilms = 6;
            std::map<std::string, Count> classes;
            const auto place = [&]<typename T>(ScriptObject& o, const char16_t* name, T) -> T& {
                return As<T>(o.data + o.type->by_name.at({ m_world.Names().Index(name), 0 })->offset);
            };
            const auto list = [&](ScriptObject& o, const char16_t* name) -> std::pair<const ObjectVariable&, ScriptArray&> {
                const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(name), 0 });
                return { *v.element, As<ScriptArray>(o.data + v.offset) };
            };
            ScriptObject* info = m_engine.levels.empty() ? nullptr : m_engine.levels[0].actors[0];
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            std::vector<ScriptObject*> steps;
            for (const auto& [at, o] : m_by_address)
                if (o->type && m_program.IsA(o->type->id, kind(u"Engine.SequenceOp")) && !m_world.IsClassDefault(*o) && place(*o, u"ParentSequence", (ScriptObject*)nullptr))
                    steps.push_back(o);
            uint32_t round = 0;
            for (ScriptObject* op : steps)
                for (uint32_t way = 2 + (m_program.IsA(op->type->id, kind(u"Engine.SeqAct_Interp")) ? kFilms : 0); info && way-- > 0;)
                    for (int32_t input = 0; input < std::max(1, list(*op, u"InputLinks").second.count); input++)
                    {
                        const uint32_t alone = way > 0, film = way > 1 ? way - 1 : 0;
                        ScriptObject& graph = *place(*op, u"ParentSequence", (ScriptObject*)nullptr);
                        if (!graph.type)
                            continue;
                        const std::string cls = (film ? "film as " : alone ? "step " : "steps from ") + Plain(m_program.Path(op->type->id));
                        Count& c = classes[cls];
                        g_runs++;
                        m_shown = c.bad ? m_show : 0;
                        g_running = cls;
                        g_arena = kArena;
                        const uint32_t times = film ? 6 : alone ? 3 : 8;
                        // What a film is set to: where it is, how fast it goes, some of its flags, and its second input.
                        ScriptObject* data = nullptr;
                        if (film)
                            if (const auto links = list(*op, u"VariableLinks"); links.second.count > 0)
                            {
                                const ScriptArray& v = As<ScriptArray>(links.second.data + links.first.structure->by_name.at({ m_world.Names().Index(u"LinkedVariables"), 0 })->offset);
                                ScriptObject* o = v.count > 0 ? As<ScriptObject*>(v.data) : nullptr;
                                data = o && o->type && m_program.IsA(o->type->id, kind(u"Engine.InterpData")) ? o : nullptr;
                            }
                        const float length = data ? place(*data, u"InterpLength", 0.0f) : 1.0f;
                        const struct
                        {
                            float at, rate;
                            bool looping, rewind, keep_places, force, back;
                            int32_t then;
                        } set[kFilms + 1] = {
                            {},
                            { 0.0f, 1.0f, false, false, false, false, false, 3 },
                            { length * 0.35f, length * 0.2f, false, false, false, false, false, 4 },
                            { length * 0.8f, length * 0.3f, true, false, true, false, false, -1 },
                            { length * 0.6f, length * 0.4f, true, true, false, false, true, -1 },
                            { length * 0.5f, length * 0.7f, false, false, false, true, false, 0 },
                            { length * 0.9f, length * 0.05f, false, true, true, false, false, 2 },
                        };
                        constexpr const char16_t* kSettings[] = { u"bLooping", u"bRewindOnPlay", u"bNoResetOnRewind", u"bForceStartPos", u"bReversePlayback" };
                        constexpr uint32_t kSettingBits[] = { 0x10000000, 0x8000000, 0x4000000, 0x400000, 0x1000000 };
                        const bool settings[] = { set[film].looping, set[film].rewind, set[film].keep_places, set[film].force, set[film].back };
                        const float seconds = round % 3 ? 0.033f : 0.6f;
                        const auto later = [&](float& time) { time += seconds; };
                        const auto native = [&] {
                            m_machine.Use(op), m_machine.Use(&graph), m_machine.Use(info);
                            for (const char16_t* name : { u"ActiveSequenceOps", u"DelayedActivatedOps", u"NestedSequences" })
                                if (alone || name[0] == u'A')
                                {
                                    const auto [element, a] = list(graph, name);
                                    Native::ResizeArray(element, a, 0);
                                }
                            const auto [element, next] = list(graph, u"ActiveSequenceOps");
                            Native::InsertInArray(element, next, 0, 1);
                            As<ScriptObject*>(next.data) = op;
                            place(graph, u"bEnabled", false) = true;
                            const auto member = [&](const std::pair<const ObjectVariable&, ScriptArray&>& of, int32_t i, const char16_t* name) -> std::pair<const ObjectVariable&, std::byte*> {
                                const ObjectVariable& v = *of.first.structure->by_name.at({ m_world.Names().Index(name), 0 });
                                return { v, of.second.data + size_t(i) * of.first.element_size + v.offset };
                            };
                            if (const auto inputs = list(*op, u"InputLinks"); input < inputs.second.count)
                                As<bool>(member(inputs, input, u"bHasImpulse").second) = true;
                            const auto outputs = list(*op, u"OutputLinks");
                            for (int32_t i = 0; alone && i < outputs.second.count; i++)
                            {
                                const auto [v, at] = member(outputs, i, u"Links");
                                Native::ResizeArray(*v.element, As<ScriptArray>(at), 0);
                            }
                            if (film)
                            {
                                place(*op, u"Position", 0.0f) = set[film].at;
                                place(*op, u"ForceStartPosition", 0.0f) = length * 0.25f;
                                place(*op, u"PlayRate", 0.0f) = set[film].rate;
                                for (size_t i = 0; i < std::size(settings); i++)
                                    place(*op, kSettings[i], false) = settings[i];
                            }
                            for (uint32_t k = 0; k < times; k++)
                            {
                                if (film && k == 3 && set[film].then >= 0)
                                    As<bool>(member(list(*op, u"InputLinks"), set[film].then, u"bHasImpulse").second) = true;
                                later(place(*info, u"TimeSeconds", 0.0f));
                                Native::UpdateSequence(m_machine, m_engine, graph, seconds);
                                if (const auto actors = film ? list(*op, u"LatentActors").second : ScriptArray{}; actors.count > 0)
                                    for (int32_t i = 0; i < list(*op, u"LatentActors").second.count; i++)
                                        if (ScriptObject* actor = reinterpret_cast<ScriptObject**>(list(*op, u"LatentActors").second.data)[i])
                                            Native::PerformPhysics(m_machine, m_engine, *actor, seconds);
                            }
                        };
                        const auto original = [&] {
                            const uint32_t at = m_to_guest.at(op), g = m_to_guest.at(&graph), time = m_to_guest.at(info) + 916, next = Allocate(64);
                            if (alone)
                                Write32(g + 260 + 4, 0), Write32(g + 236 + 4, 0);
                            Write32(next, at);
                            Write32(g + 224, next), Write32(g + 224 + 4, 1), Write32(g + 224 + 8, 16);
                            Write32(g + 272, Read32(g + 272) | 0x80000000);
                            if (input < int32_t(Read32(at + 148)))
                                Write32(Read32(at + 144) + 40 * input + 12, Read32(Read32(at + 144) + 40 * input + 12) | 0x80000000);
                            for (uint32_t i = 0; alone && i < Read32(at + 160); i++)
                                Write32(Read32(at + 156) + 48 * i + 4, 0);
                            if (film)
                            {
                                Write32(at + 372, std::bit_cast<uint32_t>(set[film].at));
                                Write32(at + 376, std::bit_cast<uint32_t>(length * 0.25f));
                                Write32(at + 368, std::bit_cast<uint32_t>(set[film].rate));
                                for (size_t i = 0; i < std::size(settings); i++)
                                    Write32(at + 380, (Read32(at + 380) & ~kSettingBits[i]) | (settings[i] ? kSettingBits[i] : 0));
                            }
                            uint32_t failed = 0;
                            for (uint32_t k = 0; k < times && !failed; k++)
                            {
                                if (film && k == 3 && set[film].then >= 0)
                                    Write32(Read32(at + 144) + 40 * set[film].then + 12, Read32(Read32(at + 144) + 40 * set[film].then + 12) | 0x80000000);
                                float now = std::bit_cast<float>(Read32(time));
                                later(now);
                                Write32(time, std::bit_cast<uint32_t>(now));
                                PPCContext& ctx = NewContext();
                                ctx.r3.u64 = g;
                                ctx.f1.f64 = seconds;
                                failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(g) + 380)));
                                for (uint32_t i = 0; film && !failed && i < Read32(at + 236); i++)
                                    if (const uint32_t actor = Read32(Read32(at + 232) + 4 * i))
                                    {
                                        PPCContext& moving = NewContext();
                                        moving.r3.u64 = actor;
                                        moving.f1.f64 = seconds;
                                        failed = RunOriginal(moving, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(actor) + 496)));
                                    }
                            }
                            return failed;
                        };
                        std::string why;
                        const int outcome = Both(cls, "input " + std::to_string(input), *op, round++, why, native, original, nullptr);
                        c.good += outcome == 1, c.bad += outcome == 0, c.left += outcome < 0;
                        if (outcome < 0)
                            c.why[why]++;
                    }
            for (const auto& [cls, c] : classes)
            {
                functions++, runs += c.good, abandoned += c.left;
                const auto most = std::max_element(c.why.begin(), c.why.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
                if (c.bad)
                    wrong++, std::printf("DIFFERENT: %s (%u the same)\n", cls.c_str(), c.good);
                else if (c.good)
                    compared++;
                else
                    untested++, missing[most->first]++;
                if (m_list)
                {
                    std::printf("%s: %u the same, %u different, %u left out\n", cls.c_str(), c.good, c.bad, c.left);
                    for (const auto& [reason, count] : c.why)
                        std::printf("    %u left out: %s\n", count, reason.c_str());
                }
            }
        }

        // What the steps of game_steps.cpp are about, so that they mostly find something to do
        std::vector<ScriptObject*> PickupPlaces()
        {
            std::vector<ScriptObject*> places;
            for (const auto& [at, o] : m_by_address)
                if (m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHPickupFactory")) && !m_world.IsClassDefault(*o) && Native::Field<ScriptObject*>(m_machine, *o, u"m_ItemDef"))
                    places.push_back(o);
            return places;
        }
        // What is in the player's diary and on the screen already, and what a step adds to them. `set`: a copy of a variable, to be written over
        // What the player has found and won, their settings, and a value for one of these
        template <typename S> void VaryCollectibles(ScriptObject& op, const S& set)
        {
            ScriptObject* things = nullptr;
            for (ScriptObject* one : m_engine.subsystems)
                if (one && m_program.Name(one->type->id) == u"Collectibles")
                    things = one;
            const auto list = [&](ScriptObject& o, const char16_t* name) -> ScriptArray& { return As<ScriptArray>(set(o, name, true)); };
            if (things)
            {
                const ScriptArray& all = list(*things, u"Items");
                const uint32_t most = Pick(4);
                std::vector<std::u16string> names;
                for (int32_t i = 0; i < all.count; i++)
                {
                    const Native::Members one = Native::InList(m_machine, *things, u"Items", all, i);
                    one.Get<bool>(u"bUnlocked") = Pick(4) < most;
                    for (const char16_t* end : { u".label", u".text" })
                        names.push_back(one.Get<std::u16string>(u"TextID") + end);
                }
                if (!std::exchange(m_collectible_names, true))
                    GiveNames(names);
            }
            if (op.type->by_name.contains({ m_world.Names().Index(u"CollectibleItem"), 0 }))
                As<uint8_t>(set(op, u"CollectibleItem", false)) = uint8_t(Pick(11));
            if (m_engine.pickups)
                for (int32_t i = 0; i < list(*m_engine.pickups, u"m_UnlockableRecords").count; i++)
                    Native::InList(m_machine, *m_engine.pickups, u"m_UnlockableRecords", Native::Field<ScriptArray>(m_machine, *m_engine.pickups, u"m_UnlockableRecords"), i).Get<bool>(u"m_Unlocked") = Pick(2);
            ScriptObject* const settings = Native::SettingsOfPlayer(m_machine, m_engine);
            if (!settings)
                return;
            const ScriptArray &kinds = list(*settings, u"ProfileMappings"), &all = list(*settings, u"ProfileSettings");
            for (int32_t i = 0; i < all.count; i++)
            {
                const Native::Members data = Native::InList(m_machine, *settings, u"ProfileSettings", all, i).Inside(u"ProfileSetting").Inside(u"Data");
                uint8_t& type = data.Get<uint8_t>(u"Type");
                if (type != 4 && Pick(3) == 0)
                    type = uint8_t(Pick(4)), data.Get<int32_t>(u"Value1") = int32_t(Pick(3)) - 1;
            }
            Native::Inside(m_machine, *settings, u"SaveInProgress").Get<bool>(u"bInProgress"); // that there is one
            Native::Members(m_machine, *Native::VariableOf(m_machine, *settings->type, u"SaveInProgress").structure, set(*settings, u"SaveInProgress", false)).Get<bool>(u"bInProgress") = Pick(6) != 0;
            if (!op.type->by_name.contains({ m_world.Names().Index(u"ValueName"), 0 }))
                return;
            if (Pick(8))
                As<ScriptName>(set(op, u"ValueName", false)) = Native::InList(m_machine, *settings, u"ProfileMappings", kinds, int32_t(Pick(uint32_t(kinds.count)))).Get<ScriptName>(u"Name");
            ScriptObject* values[2] = {};
            for (int i = 0; i < 2; i++)
                if (const auto& them = m_live[m_program.Find(i ? u"Engine.SeqVar_Float" : u"Engine.SeqVar_Int")]; !them.empty())
                    values[i] = them[Pick(uint32_t(them.size()))];
            if (values[0])
                As<int32_t>(set(*values[0], u"IntValue", false)) = int32_t(Pick(9)) - 2;
            if (values[1])
                As<float>(set(*values[1], u"FloatValue", false)) = float(Pick(9)) * 0.3f;
            ScriptArray& links = As<ScriptArray>(set(op, u"VariableLinks", false));
            Native::ResizeArray(Native::ElementOf(m_machine, op, u"VariableLinks"), links, int32_t(1 + Pick(3)));
            for (int32_t i = 0; i < links.count; i++)
            {
                const Native::Members link = Native::InList(m_machine, op, u"VariableLinks", links, i);
                link.Get<std::u16string>(u"LinkDesc") = Pick(4) ? u"Value" : Pick(2) ? u"VALUE" : u"Other";
                ScriptArray& to = link.Get<ScriptArray>(u"LinkedVariables");
                Native::ResizeArray(link.ElementOf(u"LinkedVariables"), to, int32_t(Pick(5) ? 1 + Pick(2) : 0));
                for (int32_t k = 0; k < to.count; k++)
                    reinterpret_cast<ScriptObject**>(to.data)[k] = Pick(9) ? values[Pick(2)] : Pick(2) ? &op : nullptr;
            }
        }

        // Small steps: whom and what they are about, and how that is at first
        // What the player's mind knows, and conditions about it
        template <typename S, typename L, typename E, typename T> void VaryMinds(ScriptObject& op, bool watches, const S& set, const L& live, const E& there, const T& thing)
        {
            const auto field = [&](ScriptObject* o, const char16_t* name) -> ScriptObject* { return o ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(o), name) : nullptr; };
            const auto has = [&](ScriptObject& o, const char16_t* name) { return o.type->by_name.contains({ m_world.Names().Index(name), 0 }); };
            const auto fill = [&](ScriptObject& o, const char16_t* name, uint32_t most, const auto& make) {
                ScriptArray& list = As<ScriptArray>(set(o, name));
                Native::ResizeArray(Native::ElementOf(m_machine, o, name), list, int32_t(Pick(most)));
                for (int32_t i = 0; i < list.count; i++)
                    reinterpret_cast<ScriptObject**>(list.data)[i] = make();
            };
            ScriptObject* const player = there(u"SHGame.SHPlayerController");
            ScriptObject* const mind = field(player, u"m_BrainWrapper");
            const auto service = [&](const char16_t* name) { return mind ? Native::ServiceOf(m_machine, *m_machine.Use(field(mind, u"m_Services")), name) : nullptr; };
            ScriptObject *const state = service(u"State"), *const memory = service(u"Memory"), *const input = service(u"Input"), *const resources = service(u"Resources");
            const auto enemy = [&]() -> ScriptObject* { return Pick(5) ? there(u"SHGameAI.AIAgentPawn") : nullptr; };
            for (int i = 0; i < 2; i++) // whom the agents stand for
                if (ScriptObject* const agent = there(u"SHGameAI.AIAgentPawn"))
                    As<ScriptObject*>(set(*agent, u"m_WrappedObject")) = Pick(6) ? there(Pick(2) ? u"SHGame.SHPawn" : u"SHGame.SHPlayerPawn") : thing();
            for (int i = 0; i < 2; i++)
                if (ScriptObject* const person = there(i ? u"SHGame.SHPawn" : u"SHGame.SHPlayerPawn"))
                    for (int k = 0; k < 2; k++)
                        reinterpret_cast<uint32_t*>(set(*person, u"m_PawnState"))[k] = uint32_t(m_random()) & uint32_t(m_random());
            if (mind)
                As<uint8_t>(set(*mind, u"m_Status")) = Pick(12) ? 2 : uint8_t(Pick(5));
            if (state)
            {
                static constexpr const char16_t* kFlags[] = { u"m_InCombat", u"m_InStrafeMode", u"m_WeaponReady", u"m_ThrowWeaponReady", u"m_FireWeaponReady", u"m_ScriptDriven", u"m_PlayerDriven", u"m_Stunned", u"m_KnockedDown",
                                                              u"m_Blocking", u"m_Interacting", u"m_LookAtEnabled", u"m_CinematicMode", u"m_LocomotionStyleFrozen", u"m_Attacker", u"m_GameReady" };
                for (const char16_t* name : kFlags)
                    As<bool>(set(*state, name)) = Pick(2) != 0;
                As<float>(set(*state, u"m_HealthPercentage")) = float(Pick(5)) * 0.25f;
                As<int32_t>(set(*state, u"m_FireWeaponAmmoActual")) = int32_t(Pick(3)) - 1, As<int32_t>(set(*state, u"m_FireWeaponAmmoAvailable")) = int32_t(Pick(3)) - 1;
                As<uint8_t>(set(*state, u"m_AdventureDifficulty")) = uint8_t(Pick(3)), As<uint8_t>(set(*state, u"m_GameDifficulty")) = uint8_t(Pick(3));
                As<ScriptObject*>(set(*state, u"m_Me")) = Pick(8) ? there(u"SHGameAI.AIAgentPawn") : nullptr;
                As<ScriptObject*>(set(*state, u"m_CloseCombatEnemy")) = enemy();
                As<ScriptObject*>(set(*state, u"m_PushedObject")) = enemy(), As<ScriptObject*>(set(*state, u"m_DoorPeeked")) = enemy();
            }
            if (memory)
            {
                As<ScriptObject*>(set(*memory, u"m_PriorityEnemy")) = enemy(), As<ScriptObject*>(set(*memory, u"m_Leader")) = Pick(2) ? enemy() : nullptr;
                fill(*memory, u"m_MyEnemies", 4, [&] { return there(u"SHGameAI.AIAgentPawn"); });
            }
            if (input)
            {
                for (const char16_t* name : { u"m_CameraStatic", u"m_CameraFrozen", u"m_CameraZoomingDesired", u"m_CameraRevertingDesired", u"m_StrafingDesired", u"m_RunningDesired", u"m_BlockingDesired" })
                    As<bool>(set(*input, name)) = Pick(2) != 0;
                for (const char16_t* name : { u"m_InputMoveGlobal", u"m_CameraRotation", u"m_CameraInputVector", u"m_LastMoveGlobal" })
                    As<Native::Vector>(set(*input, name)) = Pick(4) ? Native::Vector{ float(Pick(100)) * 0.01f, float(Pick(100)) * -0.01f, float(Pick(100)) * 0.01f } : Native::Vector{};
            }
            if (resources)
            {
                for (const char16_t* name : { u"m_Blocking", u"m_Running", u"m_Strafing", u"m_CameraReverting", u"m_CameraZooming" })
                    if (ScriptObject* const holder = has(*resources, name) ? field(resources, name) : nullptr)
                        As<bool>(set(*holder, u"m_Act")) = Pick(2) != 0;
                if (ScriptObject *const place = field(resources, u"m_Position"), *const person = there(Pick(2) ? u"SHGame.SHPawn" : u"SHGame.SHPlayerPawn"); place && person)
                {
                    Native::Vector at = Native::Field<Native::Vector>(m_machine, *m_machine.Use(person), u"Location");
                    at.x += float(Pick(1000)), at.y -= float(Pick(1000)), at.z += float(Pick(200));
                    As<Native::Vector>(set(*place, u"m_Act")) = at;
                }
                if (Pick(3) == 0)
                    As<ScriptObject*>(set(*resources, u"m_AttackInProgress")) = nullptr, As<ScriptObject*>(set(*resources, u"m_DamageInProgress")) = nullptr;
                else if (ScriptObject *const attack = there(u"SHGame.ScreamerActionAttack"), *const agent = there(u"SHGameAI.AIAgentActor"); attack && agent)
                {
                    As<ScriptObject*>(set(*resources, u"m_AttackInProgress")) = agent, As<ScriptObject*>(set(*resources, u"m_DamageInProgress")) = Pick(2) ? agent : nullptr;
                    As<ScriptObject*>(set(*agent, u"m_WrappedObject")) = Pick(6) ? attack : thing();
                    As<uint8_t>(set(*attack, u"m_AttackType")) = uint8_t(Pick(4) ? 1 : Pick(4)), As<bool>(set(*attack, u"m_CloseCombatInitPhasePossible")) = Pick(4) != 0;
                }
                for (const char16_t* name : { u"m_AnimBody", u"m_AnimHands" })
                    if (ScriptObject* const holder = field(resources, name))
                        for (const char16_t* which : { u"m_Req", u"m_Act" })
                            if (ScriptObject* const action = there(u"OurGameAI.AIBehaviourEmpty"))
                                As<ScriptObject*>(set(*holder, which)) = Pick(4) ? action : nullptr, As<uint8_t>(set(*action, u"m_Status")) = uint8_t(Pick(3));
            }
            // Conditions of all kinds; those with others of their own have none of the kinds that have others, so that none is its own
            static constexpr const char16_t* kOften[] = { u"SHGameAI.SHAIStateHealthPercentage", u"SHGameAI.SHAIStateMy", u"SHGameAI.SHAIStateEnemyClose", u"SHGameAI.SHAIStateReceivedDamage", u"SHGameAI.SHAIStatePlayer" };
            static constexpr const char16_t* kSome[] = {
                u"OurGameAI.AIStateAlwaysIn", u"SHGameAI.SHAIStateEnemy", u"SHGameAI.SHAIStateHasEnemy", u"SHGameAI.SHAIStateHasLeader", u"SHGameAI.SHAIStateHasWeapon", u"SHGameAI.SHAIStateAdventureDifficulty",
                u"SHGameAI.SHAIStateGameDifficulty", u"SHGameAI.SHAIStateLocomotion", u"SHGameAI.SHAIStateIsInCloseCombat", u"SHGameAI.SHAIStateIsPushingObject", u"SHGameAI.SHAIStateIsPeeking", u"SHGameAI.SHAIStateIsBeingInjured",
                u"SHGameAI.SHAIStatePotentialCloseCombatInitiation", u"SHGameAI.SHAIStatePlayingBodyAnimation", u"SHGameAI.SHAIStatePlayingHandAnimation", u"SHGameAI.SHAIStatePlayerInput", u"SHGameAI.SHAIStateIsMoving",
                u"SHGameAI.SHAIStateCameraFrozen", u"SHGameAI.SHAIStateStaticCamera", u"SHGameAI.SHAIStateBlocking", u"SHGameAI.SHAIStateCameraReverted", u"SHGameAI.SHAIStateCameraZoomed", u"SHGameAI.SHAIStateRunning", u"SHGameAI.SHAIStateStrafing",
                u"SHGameAI.SHAIStateCinematicMode", u"SHGameAI.SHAIStateGameReady", u"SHGameAI.SHAIStateHasWeaponFire", u"SHGameAI.SHAIStateIAmAttacker", u"SHGameAI.SHAIStateIsBlocking", u"SHGameAI.SHAIStateIsInCombat", u"SHGameAI.SHAIStateIsInStrafeMode",
                u"SHGameAI.SHAIStateIsInteracting", u"SHGameAI.SHAIStateIsKnockedDown", u"SHGameAI.SHAIStateIsLookAtEnabled", u"SHGameAI.SHAIStateIsStunned", u"SHGameAI.SHAIStateLocomotionFrozen", u"SHGameAI.SHAIStateScriptDriven" };
            std::vector<ScriptObject*> used;
            const auto vary = [&](ScriptObject& o) {
                used.push_back(&o);
                for (const char16_t* name : { u"m_Negated", u"m_LowerOrEqual", u"m_UnknownEnemyCheckRequired", u"m_PlayerRequest", u"m_ReceivedNow", u"m_Throw", u"m_Melee", u"m_Fire", u"m_FireAmmoLoaded", u"m_FireAmmoAvailable" })
                    if (has(o, name))
                        As<bool>(set(o, name)) = Pick(2) != 0;
                for (const char16_t* name : { u"m_PawnState", u"m_Difficulty", u"m_DifficultyCompare", u"m_Direction", u"m_Operation" })
                    if (has(o, name))
                        As<uint8_t>(set(o, name)) = uint8_t(Pick(name[2] == u'P' ? 66 : name[2] == u'O' ? 3 : 5));
                for (const char16_t* name : { u"m_HealthPercentage", u"m_MinimalHealthPercentageLost", u"m_LastHealthState", u"m_DeadZone" })
                    if (has(o, name))
                        As<float>(set(o, name)) = float(Pick(5)) * 0.25f;
                if (has(o, u"m_Distance"))
                    As<float>(set(o, u"m_Distance")) = float(Pick(2000));
                if (has(o, u"m_SpecificPawn") && Pick(2))
                    As<ScriptObject*>(set(o, u"m_SpecificPawn")) = nullptr;
                if (has(o, u"m_LocomotionStyleType") && Pick(2))
                    As<ScriptObject*>(set(o, u"m_LocomotionStyleType")) = field(state, u"m_LocomotionStyle");
                if (has(o, u"m_EnemyType") && Pick(4) == 0)
                {
                    ScriptObject *const type = there(u"SHGameAI.AIActorTypePawn"), *const about = there(u"SHGameAI.SHAIStateHealthPercentage");
                    As<ScriptObject*>(set(o, u"m_EnemyType")) = type;
                    if (type && about)
                        As<ScriptObject*>(set(*type, u"m_State")) = about, As<bool>(set(*type, u"m_Negated")) = Pick(2) != 0;
                }
                else if (has(o, u"m_EnemyType"))
                    if (ScriptObject* const type = As<ScriptObject*>(set(o, u"m_EnemyType")) = Pick(3) ? there(u"SHGameAI.AIActorTypeDirect") : nullptr)
                    {
                        As<bool>(set(*type, u"m_Negated")) = Pick(2) != 0, As<uint8_t>(set(*type, u"m_Operation")) = uint8_t(Pick(3));
                        static constexpr const char16_t* kClasses[] = { u"SHGame.SHPawn", u"SHGame.SHPlayerPawn", u"Engine.Actor", u"Engine.Controller" };
                        fill(*type, u"m_ActorType", 4, [&]() -> ScriptObject* {
                            const Native::DefinitionId id = m_program.Find(kClasses[Pick(4)]);
                            ScriptObject* const cls = Pick(6) ? m_world.Refer(id.package, id.object) : nullptr;
                            return cls && m_to_guest.contains(cls) ? cls : nullptr;
                        });
                    }
            };
            const auto one = [&]() -> ScriptObject* {
                for (int tries = 0; tries < 8; tries++)
                    if (ScriptObject* const o = there(Pick(2) ? kOften[Pick(uint32_t(std::size(kOften)))] : kSome[Pick(uint32_t(std::size(kSome)))]))
                    {
                        vary(*o);
                        return o;
                    }
                return nullptr;
            };
            const auto condition = [&]() -> ScriptObject* {
                static constexpr const char16_t* kMany[] = { u"OurGameAICommon.AIStateAnd", u"OurGameAICommon.AIStateOr", u"SHGameAI.SHAIStateClause" };
                ScriptObject* const many = Pick(3) ? nullptr : there(kMany[Pick(3)]);
                if (!many)
                    return one();
                vary(*many);
                fill(*many, u"m_MyStates", 4, one);
                return many;
            };
            const auto wish = [&]() -> ScriptObject* {
                ScriptObject* const o = there(u"OurGameAI.AIDesireEnvelopeIsInState");
                ScriptObject *const inner = there(u"OurGameAI.AIDesireSimple"), *const nothing = there(u"OurGameAI.AIBehaviourEmpty");
                if (!o || !inner || !nothing)
                    return nullptr;
                fill(*o, u"m_MyStates", 4, condition);
                As<float>(set(*o, u"m_BaseDesirability")) = Pick(6) ? 1.0f : float(Pick(3)) - 1.0f;
                As<float>(set(*o, u"m_ActualDesirability")) = float(Pick(3)) - 1.0f;
                As<ScriptObject*>(set(*o, u"m_InnerDesire")) = inner, As<ScriptObject*>(set(*inner, u"m_AssociatedBehaviour")) = nothing;
                As<float>(set(*inner, u"m_BaseDesirability")) = Pick(6) ? 1.0f : float(Pick(3)) - 1.0f;
                for (ScriptObject* thought : { o, inner, nothing })
                    used.push_back(thought), As<uint8_t>(set(*thought, u"m_Status")) = Pick(4) ? 2 : uint8_t(Pick(5));
                return Pick(6) ? o : inner;
            };
            if (watches)
            {
                const auto whom = [&]() -> ScriptObject* { return Pick(6) ? (Pick(2) ? player : field(player, u"Pawn")) : Pick(2) ? there(u"SHGame.SHPawn") : thing(); };
                As<ScriptObject*>(set(op, u"m_DesireToCheck")) = wish();
                As<ScriptObject*>(set(op, u"m_Target")) = whom();
                used.clear();
                ScriptObject* const old = Pick(2) ? wish() : nullptr;
                As<ScriptObject*>(set(op, u"m_ActualDesire")) = old;
                As<ScriptObject*>(set(op, u"m_ActualPawn")) = old ? (Pick(5) ? field(player, u"Pawn") : there(u"SHGame.SHPawn")) : nullptr;
                if (old)
                    for (ScriptObject* const part : used) // all of it belongs to the mind
                        As<ScriptObject*>(set(*part, u"m_BrainWrapper")) = mind;
            }
            else
            {
                As<ScriptObject*>(set(op, u"m_StateToCheck")) = Pick(10) ? condition() : nullptr;
                As<ScriptObject*>(set(op, u"m_CommandToExecute")) = Pick(10) ? there(u"SHGameAI.SHAICommandDamage") : nullptr;
                As<uint8_t>(set(op, u"m_CommandPriority")) = uint8_t(Pick(4));
            }
        }

        template <typename S, typename L, typename A, typename T> void VarySmallStep(ScriptObject& op, const std::string& step, const S& set, const L& live, const A& about, const T& thing)
        {
            const auto there = [&](const char16_t* cls) -> ScriptObject* {
                if (ScriptObject* const one = live(cls))
                    return one;
                const std::u16string name = cls;
                ScriptObject* const pattern = m_world.Find(name.substr(0, name.find(u'.') + 1) + u"Default__" + name.substr(name.find(u'.') + 1));
                return pattern && m_to_guest.contains(pattern) ? pattern : nullptr;
            };
            const auto mostly = [&](const char16_t* cls) -> ScriptObject* { return Pick(8) ? there(cls) : thing(); };
            const auto person = [&]() -> ScriptObject* {
                ScriptObject* const who = there(Pick(3) ? u"SHGame.SHPawn" : u"SHGame.SHPlayerPawn");
                return who && Pick(4) == 0 ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(who), u"Controller") : who;
            };
            const auto list = [&](ScriptObject& o, const char16_t* name) -> ScriptArray& { return As<ScriptArray>(set(o, name, true)); };
            if (step == "SeqAct_SetRadioTracklist")
            {
                As<int32_t>(set(op, u"m_TracklistIndex")) = int32_t(Pick(5)) - 1;
                if (ScriptObject* const radio = there(u"SHGame.Radio"))
                    As<int32_t>(set(*radio, u"CurrentTrackListIndex")) = int32_t(Pick(4)) - 1;
                about([&] { return mostly(u"SHGame.Radio"); });
                if (ScriptArray& outputs = list(op, u"OutputLinks"); outputs.count == 0)
                    Native::ResizeArray(Native::ElementOf(m_machine, op, u"OutputLinks"), outputs, int32_t(Pick(3)));
            }
            else if (step == "SeqAct_DetectableByWalkieTalkie")
            {
                about([&] { return Pick(8) ? person() : thing(); });
                for (const char16_t* cls : { u"SHGame.SHPlayerPawn", u"SHGame.SHPawn", u"SHGame.SHPawn", u"SHGame.SHPawn" })
                    if (ScriptObject* const who = there(cls))
                    {
                        As<bool>(set(*who, u"m_Detectable", true)) = Pick(3) != 0;
                        As<int32_t>(set(*who, u"Health")) = int32_t(Pick(4)) * 20 - 10;
                        reinterpret_cast<uint32_t*>(set(*who, u"m_PawnState", true))[1] ^= uint32_t(Pick(2)) << 11;
                    }
            }
            else if (step == "SeqAct_AIPawnFactory")
            {
                static constexpr const char16_t* kLooks[] = { u"MonsterArchetype_ShadowDoll.DollA.Default", u"MonsterArchetype_ShadowDoll.DollB.Default", u"MonsterArchetype_ShadowDoll.DollC.Default" };
                As<ScriptObject*>(set(op, u"m_PawnArchetype")) = Pick(6) ? m_world.Find(kLooks[Pick(3)]) : nullptr;
                As<std::u16string>(set(op, u"m_PawnArchetypeName")) = Pick(6) ? kLooks[Pick(3)] : u"";
                As<ScriptObject*>(set(op, u"m_SpawnPoint")) = Pick(10) ? (Pick(3) ? there(u"Engine.NavigationPoint") : there(u"Engine.Actor")) : nullptr;
                As<bool>(set(op, u"m_TurnAIOn")) = Pick(2) != 0, As<bool>(set(op, u"m_SaveAutomatially")) = Pick(3) == 0, As<bool>(set(op, u"m_CountIntoStatistics")) = Pick(2) != 0;
                As<bool>(set(op, u"m_Preloaded")) = Pick(2) != 0, As<bool>(set(op, u"m_Spawned")) = Pick(3) == 0;
                As<uint8_t>(set(op, u"m_EnemySetting")) = uint8_t(Pick(4)), As<uint8_t>(set(op, u"m_PawnType")) = uint8_t(Pick(33));
                if (ScriptObject* const loader = there(u"SHGame.LoadingSubsystem"))
                    As<int32_t>(set(*loader, u"m_FrameSpawnedPawnsLimit")) = Pick(8) ? 3 : 0;
                // An event of the level that waits for people: anybody, the new one, or another
                ScriptObject* const event = m_world.Find(u"SHGame.Default__SeqEvent_PawnLoaded"); // the only one there
                ScriptObject* const graph = m_engine.levels.empty() || m_engine.levels[0].graphs.empty() ? nullptr : m_engine.levels[0].graphs[0];
                if (event && graph && Pick(4))
                {
                    if (const ScriptArray& all = list(*graph, u"SequenceObjects"); all.count)
                        reinterpret_cast<ScriptObject**>(all.data)[Pick(uint32_t(all.count))] = event;
                    As<ScriptObject*>(set(*event, u"ParentSequence")) = graph;
                    As<bool>(set(*event, u"bEnabled")) = Pick(6) != 0, As<bool>(set(*event, u"bPlayerOnly")) = Pick(6) == 0;
                    As<int32_t>(set(*event, u"MaxTriggerCount")) = int32_t(Pick(3)), As<int32_t>(set(*event, u"TriggerCount")) = int32_t(Pick(2));
                    ScriptObject* waits = Pick(3) ? there(u"Engine.SeqVar_Object") : nullptr;
                    ScriptArray& own = list(op, u"VariableLinks");
                    for (int32_t i = 0; i < own.count; i++)
                        if (const Native::Members link = Native::InList(m_machine, op, u"VariableLinks", own, i); link.Get<std::u16string>(u"LinkDesc") == u"Spawned" && waits && Pick(2))
                        {
                            ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables"); // the same that gets the new one
                            Native::ResizeArray(link.ElementOf(u"LinkedVariables"), variables, 1);
                            reinterpret_cast<ScriptObject**>(variables.data)[0] = waits;
                        }
                    ScriptArray& links = list(*event, u"VariableLinks");
                    for (int32_t i = 0; i < links.count; i++)
                        if (const Native::Members link = Native::InList(m_machine, *event, u"VariableLinks", links, i); link.Get<std::u16string>(u"LinkDesc") == u"Pawn")
                        {
                            ScriptArray& variables = link.Get<ScriptArray>(u"LinkedVariables");
                            Native::ResizeArray(link.ElementOf(u"LinkedVariables"), variables, waits != nullptr);
                            if (waits)
                                reinterpret_cast<ScriptObject**>(variables.data)[0] = waits;
                        }
                }
            }
            else if (step == "SeqAct_SetMapVisibility")
            {
                As<uint8_t>(set(op, u"Display")) = uint8_t(Pick(4));
                if (ScriptObject* const place = there(u"SHGame.EntityBase"))
                    As<ScriptObject*>(set(*place, u"m_MapComponent")) = Pick(4) ? there(u"SHGame.SHMapComponent") : nullptr;
                about([&] { return mostly(u"SHGame.EntityBase"); });
            }
            else if (step == "SeqCond_DoesObjectiveExist")
            {
                ScriptObject* const wanted = Pick(8) ? there(u"SHGame.SHObjective") : nullptr;
                As<ScriptObject*>(set(op, u"Objective")) = wanted;
                about([&] { return Pick(8) ? there(u"SHGame.SHObjective") : nullptr; });
                for (ScriptObject* page : m_live[m_program.Find(u"SHGame.Objectives")])
                    if (m_to_guest.contains(page))
                    {
                        ScriptArray& all = list(*page, u"Records");
                        Native::ResizeArray(Native::ElementOf(m_machine, *page, u"Records"), all, int32_t(Pick(5)));
                        for (int32_t i = 0; i < all.count; i++)
                            if (ScriptObject* const one = there(u"SHGame.SHObjective"))
                                Native::InList(m_machine, *page, u"Records", all, i).Get<ScriptName>(u"TitleId") = Native::Inside(m_machine, *one, u"Record").Get<ScriptName>(u"TitleId");
                    }
            }
            else if (step == "SeqAct_OurAchievementUnlock")
            {
                As<ScriptObject*>(set(op, u"Achievement")) = Pick(8) ? there(u"SHGame.SHAchievement") : nullptr;
                for (ScriptObject* one : m_engine.subsystems)
                    if (one && m_program.IsA(one->type->id, m_program.Find(u"OurGameOnlineSubsystem.OurAchievements")))
                    {
                        ScriptArray& all = list(*one, u"Achievements");
                        Native::ResizeArray(Native::ElementOf(m_machine, *one, u"Achievements"), all, 48);
                        const int32_t first = int32_t(Pick(3)) - 1;
                        for (int32_t i = 0; i < all.count; i++)
                        {
                            const Native::Members entry = Native::InList(m_machine, *one, u"Achievements", all, i);
                            entry.Get<int32_t>(u"Id") = first + i / (1 + (first & 1)), entry.Get<uint8_t>(u"State") = uint8_t(Pick(3));
                        }
                    }
            }
            else if (step == "SeqAct_ActivateInputLayer")
            {
                static constexpr const char16_t* kLayers[] = { u"InputLayer_Application", u"InputLayer_Game", u"InputLayer_Gui", u"InputLayer_Rules", u"None" };
                std::vector<ScriptName> names;
                for (const char16_t* name : kLayers)
                    names.push_back(m_machine.NameFrom(name));
                for (ScriptObject* layer : m_live[m_program.Find(u"OurGameInput.InputLayer")])
                    if (layer && layer->path.find(u"Default__") == std::u16string::npos)
                        names.push_back(m_machine.NameFrom(m_machine.NameOf(layer)));
                As<ScriptName>(set(op, u"LayerName")) = names[Pick(uint32_t(names.size()))];
                about([&] { return mostly(u"SHGame.SHPlayerController"); });
            }
            else if (step == "SeqAct_ObjectCaster")
            {
                As<bool>(set(op, u"m_LoopValid", true)) = Pick(8) != 0;
                for (float& time : *reinterpret_cast<std::array<float, 3>*>(set(op, u"m_LoopData")))
                    time = float(Pick(9)) * 0.5f;
                if (ScriptObject* const caster = there(u"SHGame.ObjectCaster"))
                {
                    As<bool>(set(*caster, u"m_IsEnabled", true)) = Pick(4) != 0;
                    As<bool>(set(*caster, u"m_LoopInProgress", true)) = Pick(2);
                    As<float>(set(*caster, u"m_TimeToCast")) = Pick(3) ? -1.0f : float(Pick(3));
                }
                about([&] { return mostly(u"SHGame.ObjectCaster"); });
            }
            else if (step == "SeqAct_GetPawnType")
            {
                about([&] { return Pick(8) ? person() : thing(); });
                std::vector<ScriptObject*> kinds;
                for (const char16_t* cls : { u"SHGame.SHPlayerPawn", u"SHGame.SHPawn", u"SHGame.SHPawn", u"SHGame.SHPawn", u"SHGame.SHPawn" })
                    if (ScriptObject* const who = there(cls))
                        if (ScriptObject* const type = m_world.Refer(who->type->id.package, who->type->id.object); type && m_to_guest.contains(type))
                            kinds.push_back(type);
                if (kinds.empty())
                    return;
                const auto any = [&] { return kinds[Pick(uint32_t(kinds.size()))]; };
                ScriptArray& wanted = As<ScriptArray>(set(op, u"PawnTypes"));
                Native::ResizeArray(Native::ElementOf(m_machine, op, u"PawnTypes"), wanted, int32_t(Pick(4)));
                for (int32_t i = 0; i < wanted.count; i++)
                    reinterpret_cast<ScriptObject**>(wanted.data)[i] = Pick(6) ? any() : nullptr;
                ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
                if (ScriptObject* const game = info ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *info, u"Game")) : nullptr)
                {
                    ScriptArray& before = list(*game, u"CurrentPawnClasses");
                    Native::ResizeArray(Native::ElementOf(m_machine, *game, u"CurrentPawnClasses"), before, int32_t(Pick(4)));
                    for (int32_t i = 0; i < before.count; i++)
                        reinterpret_cast<std::u16string*>(before.data)[i] = Pick(6) ? Native::PathOf(m_machine, any()) : u"";
                }
                ScriptArray& outputs = list(op, u"OutputLinks");
                const int32_t each = 3;
                Native::ResizeArray(Native::ElementOf(m_machine, op, u"OutputLinks"), outputs, 2 * each);
                for (int32_t i = 0; i < outputs.count; i++)
                    Native::InList(m_machine, op, u"OutputLinks", outputs, i).Get<std::u16string>(u"LinkDesc") = std::u16string(Pick(9) == 0 ? u"other" : i < each ? u"Current " : u"Previous ") + (i % each == 0 ? std::u16string(u"Not Found") : Native::PathOf(m_machine, any()));
                ScriptArray& groups = list(op, u"Groups");
                Native::ResizeArray(Native::ElementOf(m_machine, op, u"Groups"), groups, int32_t(2 - Pick(8) / 7));
                for (int32_t i = 0; i < groups.count; i++)
                {
                    const Native::Members group = Native::InList(m_machine, op, u"Groups", groups, i);
                    group.Get<std::u16string>(u"m_Name") = i ? u"Previous" : u"Current";
                    group.Get<int32_t>(u"m_ILinkFirst") = 0, group.Get<int32_t>(u"m_ILinksNum") = 1;
                    group.Get<int32_t>(u"m_OLinkFirst") = i * each, group.Get<int32_t>(u"m_OLinksNum") = each;
                }
            }
            else if (step == "SeqAct_SwapModel")
            {
                As<ScriptObject*>(set(op, u"SkelMesh")) = Pick(10) ? there(u"Engine.SkeletalMesh") : nullptr;
                As<bool>(set(op, u"ReplaceAnimSets", true)) = Pick(2);
                ScriptArray& sets = list(op, u"AnimSets");
                Native::ResizeArray(Native::ElementOf(m_machine, op, u"AnimSets"), sets, int32_t(Pick(3)));
                for (int32_t i = 0; i < sets.count; i++)
                    reinterpret_cast<ScriptObject**>(sets.data)[i] = there(u"Engine.AnimSet");
                about([&]() -> ScriptObject* {
                    if (Pick(12) == 0)
                        return thing();
                    if (Pick(2))
                        return there(u"Engine.SkeletalMeshActor");
                    ScriptObject* const who = there(Pick(4) ? u"SHGame.SHPawn" : u"SHGame.SHPlayerPawn");
                    return who ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(who), u"Controller") : nullptr;
                });
                if (ScriptArray& outputs = list(op, u"OutputLinks"); outputs.count == 0)
                    Native::ResizeArray(Native::ElementOf(m_machine, op, u"OutputLinks"), outputs, int32_t(Pick(3)));
            }
            else if (step == "SeqEvent_PawnAIState" || step == "SeqAct_AllMonstersCommand")
                VaryMinds(op, step == "SeqEvent_PawnAIState", set, live, there, thing);
            else if (step == "SeqAct_LinkPawnHealthToAnotherPawn")
            {
                if (ScriptObject* const shadow = there(u"SHGame.SHPawnShadowBase"))
                    if (ScriptObject* const mind = there(u"SHGame.SHPlayerController"); mind && Pick(3))
                        As<ScriptObject*>(set(*shadow, u"Controller")) = mind;
                As<ScriptObject*>(set(op, u"m_Slave")) = Pick(8) ? (Pick(6) ? there(u"SHGame.SHPawnShadowBase") : person()) : thing();
                As<ScriptObject*>(set(op, u"m_Master")) = Pick(8) ? person() : thing();
                about([&] { return Pick(3) ? there(u"SHGame.SHPawnShadowBase") : person(); });
            }
        }

        template <typename S> void VaryDiary(ScriptObject& op, const S& set)
        {
            const auto field = [&]<typename T>(ScriptObject& o, const char16_t* name, T value) {
                if (o.type->by_name.contains({ m_world.Names().Index(name), 0 }))
                    As<T>(set(o, name, false)) = value;
            };
            const auto object = [&](ScriptObject& o, const char16_t* name) { return Native::Field<ScriptObject*>(m_machine, *m_machine.Use(&o), name); };
            const auto any = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(cls)];
                ScriptObject* const one = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return one && m_to_guest.contains(one) ? one : nullptr;
            };
            if (!std::exchange(m_diary_names, true))
            {
                std::vector<std::u16string> all{ u"Loc_No.such_line", u"NoSuchLine", u"Diary", u"Book", u"Map", u"Mood", u"Town", u"Monastery", u"Letters", u"Quest", u"Police" };
                for (const auto& [name, package] : m_engine.texts)
                    if (ScriptObject* const table = package ? object(*package, u"mLocalizationTable") : nullptr)
                        for (int32_t i = 0, count = Native::Field<ScriptArray>(m_machine, *m_machine.Use(table), u"Chunks").count; i < count; i++)
                        {
                            const std::u16string token = m_world.Names().Text(Native::InList(m_machine, *table, u"Chunks", Native::Field<ScriptArray>(m_machine, *table, u"Chunks"), i).Get<ScriptName>(u"Token"));
                            all.push_back(token), all.push_back(name.substr(4) + u"." + token);
                        }
                for (const char16_t* cls : { u"GFxUI.SwfMovie", u"Engine.Texture2D" })
                    for (ScriptObject* one : m_live[m_program.Find(cls)])
                        if (one) // mysteries are known by their films' names
                            all.push_back(m_machine.Use(one)->path), all.push_back(one->stored ? Native::PathOf(m_machine, one) : one->path);
                GiveNames(all);
            }
            // Lines of the game's texts: of few packages, so that some come again
            const auto line = [&]() -> ScriptName {
                if (Pick(12) == 0)
                    return Pick(2) ? ScriptName{} : m_machine.NameFrom(Pick(2) ? u"Loc_No.such_line" : u"NoSuchLine");
                for (int tries = 0; tries < 20; tries++)
                {
                    const auto& [name, package] = m_engine.texts[Pick(uint32_t(m_engine.texts.size()))];
                    ScriptObject* const table = package ? object(*package, u"mLocalizationTable") : nullptr;
                    if (!table)
                        continue;
                    const ScriptArray& lines = Native::Field<ScriptArray>(m_machine, *m_machine.Use(table), u"Chunks");
                    if (!lines.count)
                        continue;
                    const Native::Members one = Native::InList(m_machine, *table, u"Chunks", lines, int32_t(Pick(Pick(2) ? std::min(lines.count, 12) : lines.count)));
                    const std::u16string token = m_world.Names().Text(one.Get<ScriptName>(u"Token"));
                    return m_machine.NameFrom(Pick(3) ? name.substr(4) + u"." + token : token);
                }
                return {};
            };
            for (const char16_t* name : { u"TipBriefText", u"TipFullText", u"RecordID", u"TextID" })
                field(op, name, line());
            for (const char16_t* name : { u"bTipNotify", u"bTipOpenDiary", u"bRecordNotify", u"bRecordOpenDiary", u"bNotifyPlayer", u"bOpenDiary" })
                field(op, name, Pick(2) != 0);
            field(op, u"DisplayFor", float(Pick(100)) * 0.1f);
            const auto fill_names = [&](ScriptArray& all, const ObjectVariable& element, uint32_t most, const std::function<ScriptName()>& make) {
                Native::ResizeArray(element, all, int32_t(Pick(most + 1)));
                for (int32_t i = 0; i < all.count; i++)
                    reinterpret_cast<ScriptName*>(all.data)[i] = make();
            };
            static constexpr const char16_t* kTags[] = { u"Mood", u"Town", u"Monastery", u"Letters", u"Quest", u"Police" };
            const std::function<ScriptName()> tag = [&] { return m_machine.NameFrom(kTags[Pick(6)]); };
            const std::function<ScriptName()> any_line = line;
            const bool mystery = op.type->by_name.contains({ m_world.Names().Index(u"RecordTags"), 0 });
            if (mystery)
            {
                fill_names(As<ScriptArray>(set(op, u"RecordTags", false)), Native::ElementOf(m_machine, op, u"RecordTags"), 4, tag);
                field(op, u"RecordRenderer", Pick(10) ? any(Pick(2) ? u"GFxUI.SwfMovie" : u"Engine.Texture2D") : nullptr);
            }
            ScriptObject* const game = m_engine.levels.empty() ? nullptr : object(*m_engine.levels[0].actors[0], u"Game");
            if (!game)
                return;
            if (ScriptObject* const screen = object(*game, u"HUD"))
            {
                if (Pick(20) == 0)
                    field(*game, u"HUD", static_cast<ScriptObject*>(nullptr));
                if (Pick(8) == 0)
                    field(*screen, u"Movie", static_cast<ScriptObject*>(nullptr));
                field(*screen, u"NotifyDelay", float(Pick(10)) * 0.1f), field(*screen, u"NotifyAfter", 0.0f);
                ScriptObject* const subtitles = object(*screen, u"Subtitles");
                const ObjectVariable& tracks = Native::VariableOf(m_machine, *subtitles->type, u"Tracks");
                std::byte* const at = set(*subtitles, u"Tracks", false);
                std::vector<ScriptName*> same_line;
                for (uint32_t i = 0; i < tracks.count; i++)
                {
                    const Native::Members track(m_machine, *tracks.structure, at + size_t(i) * tracks.element_size);
                    track.Get<float>(u"Elapsed") = float(Pick(50)) * 0.1f, track.Get<ScriptName>(u"TextID") = line();
                    ScriptArray& parts = track.Get<ScriptArray>(u"Subtitles");
                    Native::ResizeArray(track.ElementOf(u"Subtitles"), parts, int32_t(Pick(4)));
                    for (int32_t k = 0; k < parts.count; k++)
                    {
                        const Native::Members one = track.InList(u"Subtitles", k);
                        one.Get<std::u16string>(u"Text") = u"Before", one.Get<float>(u"Duration") = float(Pick(9)), one.Get<bool>(u"bIsSpeech") = Pick(2), one.Get<bool>(u"bTrimLeft") = Pick(2);
                    }
                    if (op.type->by_name.contains({ m_world.Names().Index(u"TextID"), 0 }) && Pick(2))
                        same_line.push_back(&track.Get<ScriptName>(u"TextID"));
                }
                if (!same_line.empty()) // subtitles of the line that the step is about
                {
                    const ScriptName wanted = line();
                    field(op, u"TextID", wanted);
                    for (ScriptName* one : same_line)
                        *one = wanted;
                }
            }
            if (ScriptObject* const keeper = object(*game, u"MapWorker"); keeper && op.type->by_name.contains({ m_world.Names().Index(u"Maps"), 0 }))
            {
                std::byte* const maps = set(op, u"Maps", false);
                Native::ResizeArray(Native::ElementOf(m_machine, op, u"Maps"), As<ScriptArray>(maps), int32_t(Pick(4)));
                ScriptArray& all = As<ScriptArray>(set(*keeper, u"CollectedMaps", false));
                Native::ResizeArray(Native::ElementOf(m_machine, *keeper, u"CollectedMaps"), all, 5);
                ScriptObject* some[4] = {};
                for (int32_t i = 0; i < 4; i++)
                    if ((some[i] = any(Pick(2) ? u"GFxUI.SwfMovie" : u"Engine.Texture2D")))
                        Native::InList(m_machine, *keeper, u"CollectedMaps", all, i + 1).Get<std::u16string>(u"PathName") = Native::Folded(m_machine.Use(some[i])->path);
                field(op, u"Map", Pick(4) ? some[3] : nullptr);
                for (int32_t i = 0; i < As<ScriptArray>(maps).count; i++)
                    reinterpret_cast<ScriptObject**>(As<ScriptArray>(maps).data)[i] = Pick(8) ? some[i] : nullptr;
                field(*keeper, u"bForceUpdate", false);
            }
            ScriptObject* const shelf = object(*game, u"BookCase");
            if (!shelf)
                return;
            fill_names(As<ScriptArray>(set(*shelf, u"ForbiddenBooks", false)), Native::ElementOf(m_machine, *shelf, u"ForbiddenBooks"), 5, [&] { return m_machine.NameFrom(Pick(2) ? u"Diary" : Pick(2) ? u"Book" : u"Map"); });
            const ScriptArray& books = Native::Field<ScriptArray>(m_machine, *shelf, u"Books");
            for (int32_t i = 0; i < books.count; i++)
            {
                ScriptObject* const book = reinterpret_cast<ScriptObject**>(books.data)[i];
                if (!book)
                    continue;
                field(*shelf, u"CurrentBook", Pick(2) ? book : nullptr);
                const ScriptArray parts = Native::Field<ScriptArray>(m_machine, *m_machine.Use(book), u"Contents");
                for (int32_t k = 0; k < parts.count; k++)
                {
                    ScriptObject* const part = m_machine.Use(reinterpret_cast<ScriptObject**>(parts.data)[k]);
                    if (!part)
                        continue;
                    field(*part, u"bDirty", false), field(*part, u"TimeStamp", int32_t(0));
                    const auto is = [&](const char16_t* cls) { return m_program.IsA(part->type->id, m_program.Find(cls)); };
                    if (is(u"SHGame.Notes"))
                    {
                        fill_names(As<ScriptArray>(set(*part, u"Records", false)), Native::ElementOf(m_machine, *part, u"Records"), 5, any_line);
                        if (Pick(3) == 0)
                            fill_names(As<ScriptArray>(set(*part, u"Records", false)), Native::ElementOf(m_machine, *part, u"Records"), 3, [&] { return m_machine.NameFrom(u"Quest"); }), field(op, u"RecordID", m_machine.NameFrom(u"Quest"));
                    }
                    if (is(u"SHGame.Tips"))
                    {
                        ScriptArray& all = As<ScriptArray>(set(*part, u"Records", false));
                        const ObjectVariable& element = Native::ElementOf(m_machine, *part, u"Records");
                        Native::ResizeArray(element, all, int32_t(Pick(5)));
                        const bool known = Pick(4) == 0;
                        for (int32_t r = 0; r < all.count; r++)
                        {
                            const Native::Members one = Native::InList(m_machine, *part, u"Records", all, r);
                            one.Get<ScriptName>(u"BriefTextID") = line(), one.Get<ScriptName>(u"FullTextID") = line();
                            if (known)
                                field(op, u"TipBriefText", one.Get<ScriptName>(u"BriefTextID"));
                        }
                    }
                    if (is(u"SHGame.Mysteries"))
                    {
                        ScriptArray& all = As<ScriptArray>(set(*part, u"Records", false));
                        const ObjectVariable& element = Native::ElementOf(m_machine, *part, u"Records");
                        Native::ResizeArray(element, all, int32_t(Pick(6)));
                        const bool known = Pick(4) == 0;
                        for (int32_t r = 0; r < all.count; r++)
                        {
                            const Native::Members one = Native::InList(m_machine, *part, u"Records", all, r);
                            ScriptObject* const film = any(u"GFxUI.SwfMovie");
                            one.Get<ScriptObject*>(u"Renderer") = film, one.Get<ScriptName>(u"Identifier") = film ? m_machine.NameFrom(m_machine.Use(film)->path) : ScriptName{};
                            fill_names(one.Get<ScriptArray>(u"Tags"), one.ElementOf(u"Tags"), 3, tag);
                            if (known && mystery)
                                field(op, u"RecordRenderer", film);
                        }
                    }
                }
            }
            field(*game, u"SHAdventureDifficulty", uint8_t(Pick(4)));
            ScriptObject* player = nullptr;
            for (ScriptObject* one : m_live[m_program.Find(u"SHGame.SHPlayerController")])
                if (!m_world.IsClassDefault(*one))
                    player = one;
            if (ScriptObject* const settings = player ? object(*player, u"ProfileSettings") : nullptr)
            {
                const ScriptArray& all = As<ScriptArray>(set(*settings, u"ProfileSettings", true));
                for (int32_t k = 0; k < all.count; k++)
                    if (const Native::Members one = Native::InList(m_machine, *settings, u"ProfileSettings", all, k).Inside(u"ProfileSetting"); one.Get<int32_t>(u"PropertyId") == 50)
                        one.Inside(u"Data").Get<int32_t>(u"Value1") = Pick(5) ? 1 : int32_t(Pick(3)) - 1;
            }
        }

        // Whether something appears there, what, and what became of what appeared before. `set`: a copy of a variable, to be written over
        template <typename S> void VaryPickupPlace(ScriptObject& place, const std::vector<ScriptObject*>& places, const S& set)
        {
            const auto inside = [&](const char16_t* name) { return Native::Members(m_machine, Native::Inside(m_machine, place, name).Type(), set(place, name)); };
            *set(place, u"m_SpawnType") = std::byte(Pick(10) == 0 ? 3 : Pick(3)), *set(place, u"m_SpawnEvent") = std::byte(Pick(4) != 0), *set(place, u"m_State") = std::byte(Pick(8) == 0 ? 5 : Pick(5));
            As<bool>(set(place, u"m_Valid")) = Pick(10), As<bool>(set(place, u"m_Enabled")) = Pick(10);
            const Native::Members on = inside(u"m_SpawnDifficulty"), how = inside(u"m_RenderStuff");
            on.Get<uint8_t>(u"m_BasedOn") = uint8_t(Pick(2));
            for (const char16_t* name : { u"m_On1Easy", u"m_On2Normal", u"m_On3Hard" })
                on.Get<bool>(name) = Pick(2);
            how.Get<float>(u"m_DrawDist") = float(Pick(3)) * 500.0f, how.Get<bool>(u"m_CastShadows") = Pick(2);
            if (Pick(5) == 0)
                As<ScriptObject*>(set(place, u"m_ItemDef")) = Native::Field<ScriptObject*>(m_machine, *places[Pick(uint32_t(places.size()))], u"m_ItemDef");
            const auto live = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(cls)];
                ScriptObject* const one = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return one && m_to_guest.contains(one) && !m_world.IsClassDefault(*one) ? one : nullptr;
            };
            // The time until it comes again
            ScriptArray& timers = As<ScriptArray>(set(place, u"Timers"));
            Native::ResizeArray(Native::ElementOf(m_machine, place, u"Timers"), timers, int32_t(Pick(3)));
            for (int32_t i = 0; i < timers.count; i++)
            {
                const Native::Members one = Native::InList(m_machine, place, u"Timers", timers, i);
                one.Get<ScriptName>(u"FuncName") = m_machine.NameFrom(Pick(4) ? u"ReSpawnItem" : u"Tick"), one.Get<ScriptObject*>(u"TimerObj") = Pick(6) ? &place : live(u"SHGame.SHPawn");
                one.Get<bool>(u"bPaused") = Pick(2), one.Get<float>(u"Rate") = 5.0f;
            }
            if (Pick(3) == 0)
                return;
            As<float>(set(place, u"m_SpawnTime")) = float(Pick(3)) - 1.0f, As<int32_t>(set(place, u"m_SpawnedLimit")) = int32_t(Pick(4));
            ScriptArray& records = As<ScriptArray>(set(place, u"m_Spawned"));
            Native::ResizeArray(Native::ElementOf(m_machine, place, u"m_Spawned"), records, 0);
            Native::ResizeArray(Native::ElementOf(m_machine, place, u"m_Spawned"), records, int32_t(Pick(4)));
            for (int32_t i = 0; i < records.count; i++)
            {
                const Native::Members record = Native::InList(m_machine, place, u"m_Spawned", records, i);
                ScriptArray& items = record.Get<ScriptArray>(u"m_Items");
                record.Get<int32_t>(u"m_Updated") = int32_t(Pick(3));
                Native::ResizeArray(record.ElementOf(u"m_Items"), items, int32_t(Pick(3)));
                for (int32_t k = 0; k < items.count; k++)
                {
                    ScriptObject* const item = Pick(6) ? live(u"SHGame.SHInventory") : nullptr;
                    reinterpret_cast<ScriptObject**>(items.data)[k] = item;
                    if (item)
                        As<ScriptObject*>(set(*item, u"m_Owner")) = Pick(5) == 0 ? nullptr : live(Pick(3) ? u"SHGame.SHPickup" : u"SHGame.SHPawn");
                }
            }
        }

        // The player is somebody else from now on
        template <typename S, typename L> void VaryChange(ScriptObject& op, const S& set, const L& live)
        {
            const auto class_of = [&](ScriptObject* o) -> ScriptObject* {
                ScriptObject* const cls = o ? m_world.Refer(o->type->id.package, o->type->id.object) : nullptr;
                return cls && m_to_guest.contains(cls) ? cls : nullptr;
            };
            ScriptObject* const player = m_machine.Use(live(u"SHGame.SHPlayerController"));
            ScriptObject* const played = player ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *player, u"Pawn")) : nullptr;
            ScriptObject* const own = class_of(played);
            ScriptObject* const other = class_of(live(u"SHGame.SHPawn"));
            As<ScriptObject*>(set(op, u"m_AffectedPawn")) = Pick(4) == 0 ? player : Pick(8) ? played : Pick(2) ? live(u"SHGame.SHPawn") : nullptr;
            As<ScriptObject*>(set(op, u"m_NewPawnClass")) = Pick(3) ? own : Pick(4) ? other : nullptr;
            As<bool>(set(op, u"m_TransferInventory")) = Pick(3) != 0, As<bool>(set(op, u"m_AllowRestorePreviousPawn")) = Pick(3) != 0, As<bool>(set(op, u"m_AllowHealthTransfer")) = Pick(2) != 0;
            *reinterpret_cast<uint8_t*>(set(op, u"m_State")) = uint8_t(Pick(2) ? 2 : Pick(3));
            As<ScriptObject*>(set(op, u"m_LastController")) = Pick(5) ? player : nullptr;
            As<ScriptObject*>(set(op, u"m_Lastpawn")) = Pick(3) ? played : nullptr;
            if (player && m_to_guest.contains(player))
            {
                As<bool>(set(*player, u"bOnlyChangingPawn")) = Pick(3) == 0;
                if (Pick(2)) // nobody has to go
                    As<ScriptObject*>(set(*player, u"Pawn")) = nullptr;
            }
            if (played && m_to_guest.contains(played))
                As<int32_t>(set(*played, u"Health")) = int32_t(Pick(100));
            if (ScriptObject* const game = Native::GameOf(m_machine, m_engine); game && m_to_guest.contains(game))
            {
                ScriptArray& before = As<ScriptArray>(set(*game, u"CurrentPawnClasses"));
                Native::ResizeArray(Native::ElementOf(m_machine, *game, u"CurrentPawnClasses"), before, int32_t(Pick(4) ? 3 : Pick(3)));
                for (int32_t i = 0; i < before.count; i++)
                    reinterpret_cast<std::u16string*>(before.data)[i] = i == 2 ? (Pick(2) ? u"SHGame" : u"") : Pick(4) == 0 ? u"Nothing.There" : own && Pick(2) ? own->path : other ? other->path : u"";
                As<std::u16string>(set(*game, u"m_DefaultPawnClassPackage")) = Pick(2) ? u"SomePackage" : u"";
            }
        }

        // Chapters, the ending and the main menu
        template <typename S, typename L> void VaryChapter(ScriptObject& op, const std::string& step, const std::vector<ScriptObject*>& donors, const S& set, const L& live)
        {
            const auto of = [&](const Native::ObjectType& type, const char16_t* name) -> const ObjectVariable& { return *type.by_name.at({ m_world.Names().Index(name), 0 }); };
            const auto within = [&](ScriptObject& o, const char16_t* what, std::byte* at, const char16_t* name) { return at + of(*of(*o.type, what).structure, name).offset; };
            if (step == "SeqAct_GetURLParam")
                As<std::u16string>(set(op, u"ParamName")) = Pick(3) == 0 ? u"Chapter" : Pick(2) ? u"team" : Pick(2) ? u"" : u"nothing";
            if (step == "SeqAct_FrontendTransitionInfo")
                *reinterpret_cast<uint8_t*>(set(op, u"State")) = uint8_t(Pick(6));
            if (step == "SeqAct_ForceMaximumStereoscopy")
            {
                As<float>(set(op, u"MaximumStereoscopy")) = float(Pick(10)) * 0.1f;
                ScriptObject* const pictures = Native::PicturesOnScreen(m_machine, m_engine);
                ScriptObject* const chain = pictures ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *pictures, u"GlobalPostProcessChain")) : nullptr;
                for (ScriptObject* const o : m_defaults)
                    if (chain && m_to_guest.contains(chain) && o->type->id == m_program.Find(u"Engine.DepthSimulationPostProcess") && m_to_guest.contains(o))
                    {
                        ScriptArray& all = As<ScriptArray>(set(*chain, u"Effects"));
                        Native::ResizeArray(*of(*chain->type, u"Effects").element, all, int32_t(1 + Pick(3)));
                        for (int32_t i = 0; i < all.count; i++)
                            reinterpret_cast<ScriptObject**>(all.data)[i] = Pick(3) ? o : nullptr;
                    }
            }
            if (step == "SeqAct_SHMenuDynamicEffects")
                for (ScriptObject* const o : m_defaults)
                    if (o->type->id == m_program.Find(u"SHGame.SHMenuFluidSurfaceActor") && m_world.IsClassDefault(*o) && m_to_guest.contains(o))
                    {
                        As<ScriptObject*>(set(op, u"FluidActor")) = Pick(6) ? o : nullptr;
                        Native::ResizeArray(*of(*o->type, u"WavesState").element, As<ScriptArray>(set(*o, u"WavesState")), int32_t(Pick(4)));
                    }
            if (step == "SeqCond_IsRedeemCodeUnlocked" && m_engine.pickups && m_to_guest.contains(m_engine.pickups))
                As<bool>(set(*m_engine.pickups, u"m_Unlocked")) = Pick(2) != 0;
            if (step == "SeqAct_DeduceEnding" && GuestIndex(u"jp.decision") == ~0u) // the game makes these only when it asks for them
                GiveNames({ u"ravine.decision", u"jp.decision", u"enemy.spawned.SHPawnMiner_0", u"enemy.killed.melee.SHPawnMiner_0", u"enemy.killed.firearm.SHPawnScreamer_0", u"enemy.incapacitatednotkilled.melee.SHPawnMiner_0" });
            if (step == "SeqAct_DeduceEnding")
                if (ScriptObject* const all = Native::Statistics(m_machine, m_engine); all && m_to_guest.contains(all))
                {
                    static constexpr const char16_t* kNames[] = { u"ravine.decision", u"jp.decision", u"vatragames", u"enemy.spawned.SHPawnMiner_0", u"enemy.killed.melee.SHPawnMiner_0", u"enemy.killed.firearm.SHPawnScreamer_0", u"enemy.incapacitatednotkilled.melee.SHPawnMiner_0" };
                    std::byte *const keys = set(*all, u"Keys"), *const values = set(*all, u"Values");
                    const uint32_t first = Pick(3), count = Pick(uint32_t(std::size(kNames)) + 1 - first);
                    Native::ResizeArray(*of(*all->type, u"Keys").element, As<ScriptArray>(keys), int32_t(count)), Native::ResizeArray(*of(*all->type, u"Values").element, As<ScriptArray>(values), int32_t(count));
                    const ObjectVariable& element = *of(*all->type, u"Values").element;
                    for (uint32_t i = 0; i < count; i++)
                    {
                        reinterpret_cast<ScriptName*>(As<ScriptArray>(keys).data)[i] = m_machine.NameFrom(kNames[first + i]);
                        std::byte* const at = As<ScriptArray>(values).data + size_t(i) * element.element_size;
                        *reinterpret_cast<uint8_t*>(at + of(*element.structure, u"Type").offset) = uint8_t(Pick(3));
                        As<int32_t>(at + of(*element.structure, u"Int").offset) = int32_t(Pick(first + i < 3 ? 2 : 9));
                        As<float>(at + of(*element.structure, u"Float").offset) = float(Pick(20)) * 0.4f;
                        As<std::u16string>(at + of(*element.structure, u"String").offset) = Pick(2) ? u"7" : u"";
                    }
                }
            // Which saved games there are
            ScriptObject* const manager = step == "SeqAct_SHLoadGame" || step == "SeqAct_ChapterTravel" ? Native::SaveManager(m_machine, m_engine) : nullptr;
            ScriptObject* const known = manager ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Savelist")) : nullptr;
            ScriptObject* some = nullptr;
            for (ScriptObject* const o : m_defaults)
                if (o->type->id == m_program.Find(u"SHGame.SHGameSaveDetails") && m_world.IsClassDefault(*o))
                    some = o;
            g_room = Pick(12) != 0, g_own_files = Pick(5) != 0;
            if (known && some && m_to_guest.contains(known) && m_to_guest.contains(some))
            {
                ScriptArray& all = As<ScriptArray>(set(*known, u"List"));
                Native::ResizeArray(*of(*known->type, u"List").element, all, 1 + int32_t(Pick(2)));
                for (int32_t i = 0; i < all.count; i++)
                    reinterpret_cast<ScriptObject**>(all.data)[i] = i || all.count == 1 || step == "SeqAct_SHLoadGame" ? some : nullptr;
                As<std::u16string>(set(*some, u"save_name")) = Pick(4) ? u"Some" : u"Another", As<std::u16string>(set(*some, u"save_path_short")) = u"20120101010101_07";
                As<uint8_t>(set(*some, u"save_type")) = uint8_t(Pick(4) ? 0 : Pick(3)), As<int32_t>(set(*some, u"save_seq_no")) = 3;
                if (Pick(5) == 0)
                    As<bool>(set(*manager, Pick(2) ? u"SaveInProgress" : u"LoadInProgress")) = true;
                if (Pick(8) == 0)
                    As<ScriptObject*>(set(*manager, u"LastSaveDetails")) = some;
            }
            if (step == "SeqAct_SHLoadGame")
                As<std::u16string>(set(op, u"Filename")) = Pick(3) ? u"some" : u"Other";
            if (!step.starts_with("SeqAct_Chapter"))
                return;
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const game = info ? Native::Field<ScriptObject*>(m_machine, *info, u"Game") : nullptr;
            if (game && m_to_guest.contains(game))
            {
                As<int32_t>(within(*game, u"m_ChapterTransitionData", set(*game, u"m_ChapterTransitionData"), u"m_EntryID")) = int32_t(Pick(9));
                As<int32_t>(set(*game, u"TownTravel")) = int32_t(Pick(3));
            }
            if (step == "SeqAct_ChapterEntryLocation")
                return;
            const auto parts = [&] {
                std::vector<ScriptObject*> all;
                const ScriptArray& list = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
                for (int32_t i = 0; i < list.count; i++)
                    if (ScriptObject* const o = m_machine.Use(reinterpret_cast<ScriptObject**>(list.data)[i]); o && m_to_guest.contains(o))
                        all.push_back(o);
                return all;
            }();
            std::byte* const data = set(op, u"m_Data");
            static constexpr const char16_t* kChapters[] = { u"00_pe_radiostation", u"00_PE_rds_otw", u"00_pe_monastery", u"t00_pe_town", u"T00_PE_Town", u"00_pe_diner", u"" };
            As<std::u16string>(within(op, u"m_Data", data, u"m_Chapter")) = kChapters[Pick(uint32_t(std::size(kChapters)))];
            As<int32_t>(within(op, u"m_Data", data, u"m_EntryID")) = int32_t(Pick(9)), As<bool>(within(op, u"m_Data", data, u"m_Teleport")) = Pick(2) != 0;
            ScriptObject* const between = !parts.empty() && Pick(3) ? parts[Pick(uint32_t(parts.size()))] : nullptr;
            As<std::u16string>(within(op, u"m_Data", data, u"m_Entry")) = between ? m_world.Names().Text(Native::Field<ScriptName>(m_machine, *between, u"PackageName")) : Pick(2) ? u"Nowhere" : u"";
            As<bool>(set(op, u"m_Invalid")) = Pick(10) == 0;
            if (between && Pick(4))
                As<bool>(set(*between, u"bIsVisible")) = Native::Field<ScriptObject*>(m_machine, *between, u"LoadedLevel") != nullptr;
            if (step != "SeqAct_ChapterTravel")
                return;
            As<std::u16string>(set(op, u"SaveName")) = Pick(2) ? u"Some" : u"";
            for (const char16_t* const delay : { u"InitialUpdateDelay", u"TravelUpdateDelay", u"StreamUpdateDelay", u"SaveUpdateDelay" })
                As<float>(set(op, delay)) = float(Pick(3)) * 0.03f;
            As<uint8_t>(set(op, u"ChapterTravelState")) = uint8_t(Pick(6)), As<float>(set(op, u"SaveFinished")) = Pick(2) ? float(Pick(20)) : 0.0f;
            if (Pick(2)) // on the way already
            {
                As<bool>(set(op, u"bActive")) = As<bool>(set(op, u"bLatentExecution")) = true;
                As<uint8_t>(set(op, u"ChapterTravelState")) = uint8_t(2 + Pick(2));
            }
            // The player is somewhere where parts of the world are wanted
            const std::vector<ScriptObject*> areas = Native::Steps::ActorsOf(m_machine, m_engine, u"Engine.LevelStreamingVolume");
            ScriptObject* const player = Native::FirstPlayer(m_machine, m_engine);
            ScriptObject* const person = player ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *player, u"Pawn")) : nullptr;
            if (!areas.empty() && person && m_to_guest.contains(person) && Pick(4))
            {
                ScriptObject& area = *areas[Pick(uint32_t(areas.size()))];
                if (ScriptObject* const shape = m_machine.Use(Native::Field<ScriptObject*>(m_machine, area, u"BrushComponent")))
                    As<Native::Vector>(set(*person, u"Location")) = Native::Inside(m_machine, *shape, u"Bounds").Get<Native::Vector>(u"Origin");
                if (m_to_guest.contains(&area))
                    As<bool>(set(area, u"bDisabled")) = Pick(4) == 0;
            }
            for (ScriptObject* const part : parts)
                if (Pick(4) == 0)
                    As<bool>(set(*part, u"bHasUnloadRequestPending")) = Pick(2) != 0;
        }

        template <typename P, typename L, typename T> void VaryGameStep(ScriptObject& op, const std::string& path, const std::vector<ScriptObject*>& donors, const P& put_in, const L& live_of, const T& thing)
        {
            const std::string step = path.substr(path.rfind('.') + 1);
            const auto of = [&](const Native::ObjectType& type, const char16_t* name) -> const ObjectVariable& { return *type.by_name.at({ m_world.Names().Index(name), 0 }); };
            const auto set = [&](ScriptObject& o, const char16_t* name, bool keep = false) { return put_in(o, of(*o.type, name), keep); };
            const auto now = [&](ScriptObject& o, const char16_t* name) { return o.data + of(*o.type, name).offset; };
            const auto live = [&](const char16_t* cls) { return live_of(m_program.Find(cls)); };
            const auto is = [&](ScriptObject* o, const char16_t* cls) { return o && m_program.IsA(o->type->id, m_program.Find(cls)); };
            const auto part = [&](ScriptObject& o, const char16_t* list, std::byte* at, int32_t i, const char16_t* name) {
                const ObjectVariable& element = *of(*o.type, list).element;
                return As<ScriptArray>(at).data + size_t(i) * element.element_size + of(*element.structure, name).offset;
            };
            const auto length = [&](ScriptObject& o, const char16_t* list, std::byte* at, uint32_t count) {
                Native::ResizeArray(*of(*o.type, list).element, As<ScriptArray>(at), int32_t(count));
                return As<ScriptArray>(at).count;
            };
            const auto objects = [&](std::byte* at) { return reinterpret_cast<ScriptObject**>(As<ScriptArray>(at).data); };
            const auto about = [&](const auto& what) { // what the step's own link brings
                for (ScriptObject* donor : donors)
                    if (donor->type->by_name.contains({ m_world.Names().Index(u"ObjValue"), 0 }))
                        As<ScriptObject*>(set(*donor, u"ObjValue")) = what();
            };
            const auto one_of = [&](std::initializer_list<const char*> names) { return std::any_of(names.begin(), names.end(), [&](const char* n) { return step == n; }); };

            ScriptObject* const player = live(u"SHGame.SHPlayerPawn");
            const auto person = [&]() -> ScriptObject* {
                ScriptObject* const who = Pick(3) ? player : live(u"SHGame.SHPawn");
                return Pick(10) == 0 ? thing() : who && Pick(5) == 0 ? As<ScriptObject*>(now(*who, u"Controller")) : who;
            };
            if (one_of({ "SeqAct_RemoveInventory", "SeqAct_RemoveInventoryAll", "SeqAct_GetCurrAmmo", "SeqAct_GetCurrInventory", "SeqAct_DamageWeapon", "SeqAct_DealDamage", "SeqAct_ModifyDynamicLightEnvironment", "SeqAct_SetPawnMaterialScalarParameter",
                    "SeqAct_SetPawnMaterialTextureParameter", "SeqAct_AttachToEvent", "SeqAct_PutDownInventory" }) || step.starts_with("SeqAct_AddInventory"))
            {
                about(person);
                for (const char16_t* name : { u"m_Pawn", u"m_Target", u"Instigator" })
                    if (op.type->by_name.contains({ m_world.Names().Index(name), 0 }))
                        As<ScriptObject*>(set(op, name)) = person();
            }

            // Things in the player's bag and hands
            std::vector<ScriptObject*> things;
            for (const char16_t* cls : { u"SHGame.SHInventory", u"SHGame.SHInventory_Weapon", u"SHGame.SHInventory_Ammo" })
                for (ScriptObject* o : m_live[m_program.Find(cls)])
                    if (m_to_guest.contains(o) && As<ScriptObject*>(now(*o, u"m_Definition")) && (!is(o, u"SHGame.SHInventory_Weapon") || As<ScriptObject*>(now(*o, u"m_WeaponSpec"))))
                        things.push_back(o);
            const auto id_of = [&](ScriptObject& definition) {
                const ObjectVariable& data = of(*definition.type, u"m_Data");
                return As<std::u16string>(definition.data + data.offset + of(*data.structure, u"m_ID").offset);
            };
            const auto any_id = [&]() -> std::u16string { return things.empty() || Pick(5) == 0 ? u"Nothing" : id_of(*As<ScriptObject*>(now(*things[Pick(uint32_t(things.size()))], u"m_Definition"))); };
            const bool carried = one_of({ "SeqAct_RemoveInventory", "SeqAct_RemoveInventoryAll", "SeqAct_GetCurrAmmo", "SeqAct_GetCurrInventory", "SeqAct_DamageWeapon", "SeqCond_IsItemInVolume", "SeqAct_SpawnInventoryManaged", "SeqAct_PutDownInventory" }) || step.starts_with("SeqAct_AddInventory");
            if (carried && player && !things.empty())
            {
                if (ScriptObject* bag = As<ScriptObject*>(now(*player, u"m_InventoryManager")); bag && Pick(4))
                {
                    std::byte* const slots = set(*bag, u"m_Slots");
                    std::shuffle(things.begin(), things.end(), m_random);
                    const int32_t count = length(*bag, u"m_Slots", slots, Pick(uint32_t(std::min<size_t>(things.size(), 6)) + 1));
                    for (int32_t i = 0; i < count; i++)
                        As<ScriptObject*>(part(*bag, u"m_Slots", slots, i, u"m_Item")) = things[size_t(i)], As<int32_t>(part(*bag, u"m_Slots", slots, i, u"m_Amount")) = 1 + int32_t(Pick(9));
                    for (int32_t i = 0; i < count; i++)
                        if (is(things[size_t(i)], u"SHGame.SHInventory_Weapon"))
                            As<int32_t>(set(*things[size_t(i)], u"m_Ammo")) = int32_t(Pick(7));
                }
                if (ScriptObject* hands = As<ScriptObject*>(now(*player, u"m_InventoryController")); hands && Pick(4))
                {
                    std::byte* const points = set(*hands, u"m_AttachPoints", true);
                    std::vector<ScriptObject*> weapons;
                    for (ScriptObject* o : things)
                        if (is(o, u"SHGame.SHInventory_Weapon"))
                            weapons.push_back(o);
                    if (As<ScriptArray>(points).count && !weapons.empty())
                    {
                        ScriptObject* const weapon = weapons[Pick(uint32_t(weapons.size()))];
                        const int32_t hand = Pick(3) ? 0 : int32_t(Pick(uint32_t(As<ScriptArray>(points).count)));
                        As<ScriptObject*>(part(*hands, u"m_AttachPoints", points, hand, u"m_Item")) = Pick(6) ? weapon : nullptr;
                        As<ScriptObject*>(part(*hands, u"m_AttachPoints", points, hand, u"m_Weapon")) = weapon;
                        As<float>(set(*weapon, u"m_Durability")) = float(Pick(200));
                        As<ScriptObject*>(set(*weapon, u"m_Owner")) = player;
                    }
                }
            }
            if (one_of({ "SeqAct_RemoveInventory" }))
            {
                const std::u16string id = any_id();
                As<std::u16string>(set(op, u"m_ItemID")) = id;
                for (ScriptObject* donor : donors)
                    if (donor->type->by_name.contains({ m_world.Names().Index(u"StrValue"), 0 }))
                        As<std::u16string>(set(*donor, u"StrValue")) = id;
            }
            if (step == "SeqAct_RemoveInventoryAll")
            {
                std::byte* const classes = set(op, u"m_Classes");
                const int32_t count = length(op, u"m_Classes", classes, Pick(4));
                for (int32_t i = 0; i < count; i++)
                    if (ScriptObject* cls = Pick(6) == 0 || things.empty() ? nullptr : m_world.Refer(things[size_t(Pick(uint32_t(things.size())))]->type->id.package, things[Pick(uint32_t(things.size()))]->type->id.object); !cls || m_to_guest.contains(cls))
                        objects(classes)[i] = cls && m_program.Path(cls->stored).starts_with(u"SHGame.SHInventory") ? cls : nullptr;
            }
            if (step == "SeqAct_ToggleSceneLightning")
            {
                about([&] { return Pick(8) ? live(u"Engine.Light") : thing(); });
                for (std::byte* const settings = set(op, u"SceneRainLightningSettings"); float& x : *reinterpret_cast<std::array<float, 2>*>(settings))
                    x = float(Pick(200)) * (Pick(2) ? 0.001f : 0.2f); // how long until it strikes, how bright
                ScriptObject* const effects = live(u"SHGame.SHSpecialEffectsManager");
                ScriptObject* const rain = m_world.Find(u"SHGame.Default__SHSceneRainActor");
                if (effects && rain && m_to_guest.contains(rain))
                    As<ScriptObject*>(set(*effects, u"SceneRainEffect")) = Pick(5) ? rain : nullptr;
            }
            if (one_of({ "SeqAct_AddTip", "SeqAct_AddNote", "SeqAct_AddMystery", "SeqAct_InsertMapToDiary", "SeqAct_SetDiaryEnabled", "SeqAct_Subtitle" }))
                VaryDiary(op, set);
            if (one_of({ "SeqAct_UnlockCollectibleItem", "SeqCond_IsCollectibleItemUnlocked", "SeqAct_SetProfileSettingsValue", "SeqAct_GetProfileSettingsValue" }))
                VaryDiary(op, set), VaryCollectibles(op, set);
            VarySmallStep(op, step, set, live, about, thing);
            if (one_of({ "SeqAct_ToggleSceneRain", "SeqAct_ToggleWeatherSystem" }))
            {
                const auto real = [&](float most) { return float(Pick(1001)) * 0.001f * most; };
                const auto put_real = [&](ScriptObject& o, std::initializer_list<const char16_t*> names, float most) {
                    for (const char16_t* name : names)
                        As<float>(set(o, name)) = Pick(6) ? real(most) : 0.0f;
                };
                about([&]() -> ScriptObject* { return Pick(3) ? live(u"Engine.Light") : Pick(3) ? live(u"Engine.CameraActor") : thing(); });
                std::byte* const planes = set(op, u"SceneRainPlanes");
                for (int32_t i = 0, count = length(op, u"SceneRainPlanes", planes, Pick(5)); i < count; i++)
                {
                    const auto plane = [&](const char16_t* name) { return part(op, u"SceneRainPlanes", planes, i, name); };
                    As<uint8_t>(plane(u"Orientation")) = uint8_t(Pick(9) / 4);
                    As<float>(plane(u"RelativeFrustumPosition")) = real(2.4f) - 1.2f;
                    As<float>(plane(u"Intensity")) = real(2.0f), As<float>(plane(u"Opacity")) = real(1.0f), As<float>(plane(u"OcclusionIntensity")) = Pick(3) ? 0.0f : real(1.0f);
                    As<ScriptObject*>(plane(u"TextureParameter")) = Pick(4) ? live(u"Engine.Texture2D") : nullptr;
                    As<ScriptObject*>(plane(u"RainMaterialInstance")) = Pick(4) ? nullptr : live(u"Engine.MaterialInstanceConstant");
                    As<bool>(plane(u"AffectedByCameraFogVolumes")) = Pick(2);
                }
                if (ScriptObject* const effects = live(u"SHGame.SHSpecialEffectsManager"))
                {
                    std::byte* const shelters = set(*effects, u"SHRainOcclusionActors");
                    for (int32_t i = 0, count = length(*effects, u"SHRainOcclusionActors", shelters, Pick(4)); i < count; i++)
                        if (ScriptObject* const one = objects(shelters)[i] = Pick(60) ? live(u"SHGame.SHRainOcclusionActor") : nullptr)
                            As<bool>(set(*one, u"bHidden")) = Pick(2);
                }
                for (const char16_t* name : { u"SHGame.Default__SHDynamicRainSound", u"SHGame.Default__SHDynamicThunderSound", u"SHGame.Default__SHDynamicWindSound" })
                    if (ScriptObject* const like = m_world.Find(name); like && m_to_guest.contains(like))
                    {
                        As<bool>(set(*like, u"bNoDelete")) = false, As<bool>(set(*like, u"bStatic")) = false;
                        As<bool>(set(*like, u"bAutoPlay")) = Pick(3) != 0, As<bool>(set(*like, u"bImmediateMode")) = Pick(4) == 0;
                        if (ScriptObject* const sounds = As<ScriptObject*>(now(*like, u"GradeAudioComponent")); sounds && m_to_guest.contains(sounds))
                        {
                            std::byte* const grades = set(*sounds, u"Grades");
                            float until = 0.0f;
                            for (int32_t i = 0, count = length(*sounds, u"Grades", grades, Pick(4)); i < count; i++)
                            {
                                As<float>(part(*sounds, u"Grades", grades, i, u"GradeValue")) = until += real(0.5f);
                                As<ScriptObject*>(part(*sounds, u"Grades", grades, i, u"SoundCue")) = live(u"Engine.SoundCue");
                                As<float>(part(*sounds, u"Grades", grades, i, u"Volume")) = real(2.0f), As<float>(part(*sounds, u"Grades", grades, i, u"Pitch")) = 0.5f + real(1.0f);
                            }
                        }
                    }
                const auto flash = [&](std::byte* at) { As<bool>(at) = Pick(2), As<float>(at + 4) = real(4.0f), As<float>(at + 8) = real(20.0f); };
                if (step == "SeqAct_ToggleSceneRain")
                    put_real(op, { u"SceneRainBlendInTime", u"SceneRainBlendOutTime" }, 3.0f), flash(set(op, u"SceneRainLightningSettings"));
                else
                {
                    const int32_t levels = int32_t(Pick(5)); // the fifth link says which level it is to be
                    As<int32_t>(set(op, u"WeatherLevelsNum")) = levels;
                    std::byte* const links = set(op, u"VariableLinks", true);
                    const int32_t count = length(op, u"VariableLinks", links, uint32_t(levels) + 1 + Pick(2));
                    for (int32_t i = 0; i < count; i++)
                    {
                        const bool chooses = i == levels;
                        const std::string number = std::to_string(i + (Pick(12) == 0));
                        const std::u16string name = u"WS level " + std::u16string(number.begin(), number.end());
                        As<std::u16string>(part(op, u"VariableLinks", links, i, u"LinkDesc")) = chooses ? (Pick(9) ? u"Level To Set" : u"Level") : i < levels ? std::u16string(u"WS level ") + char16_t(u'1' + i) : name;
                        ScriptArray& to = As<ScriptArray>(part(op, u"VariableLinks", links, i, u"LinkedVariables"));
                        Native::ResizeArray(*of(*of(*op.type, u"VariableLinks").element->structure, u"LinkedVariables").element, to, 1);
                        ScriptObject* one = live(chooses ? u"Engine.SeqVar_Int" : u"SHGame.SeqVar_WeatherSystemLevelInfo");
                        if (ScriptObject* const usual = m_world.Find(u"SHGame.Default__SeqVar_WeatherSystemLevelInfo"); !one && !chooses && usual && m_to_guest.contains(usual))
                            one = usual;
                        objects(reinterpret_cast<std::byte*>(&to))[0] = one;
                        if (one && chooses)
                            As<int32_t>(set(*one, u"IntValue")) = int32_t(Pick(6));
                        if (!one || chooses)
                            continue;
                        put_real(*one, { u"SceneRainBlendInTime", u"SceneRainTime", u"SceneRainBlendOutTime", u"LethalLightningDelay" }, 3.0f);
                        put_real(*one, { u"Opacity", u"Intensity", u"OcclusionIntensity", u"UShift", u"VShift", u"AnimationSpeed", u"RainStrength", u"WindStrength", u"WindBlendInTimeRatio", u"CharactersMaximumWetState" }, 1.0f);
                        As<int32_t>(set(*one, u"MaxSplashCount")) = int32_t(Pick(300)), As<int32_t>(set(*one, u"AILevel")) = int32_t(Pick(5));
                        flash(set(*one, u"SceneRainLightningSettings"));
                    }
                }
            }
            m_engine.game_was_loaded = step == "SeqAct_StartedFromSave" && Pick(3), m_engine.chapter_was_chosen = (step == "SeqAct_StartedFromSave" || step == "SeqAct_ChapterEntryLocation") && Pick(3) == 0;
            VaryChapter(op, step, donors, set, live);
            if (step == "SeqAct_ChangePawn")
                VaryChange(op, set, live);
            if (ScriptObject* const traces = step.starts_with("SeqAct_FootSteps") ? live(u"SHGame.SHPawnFootStepsManager") : nullptr)
            {
                std::byte* const records = set(*traces, u"m_FootStepRecords");
                for (int32_t i = 0, count = length(*traces, u"m_FootStepRecords", records, Pick(6)); i < count; i++)
                    As<ScriptObject*>(part(*traces, u"m_FootStepRecords", records, i, u"m_Mesh")) = player && Pick(2) ? As<ScriptObject*>(now(*player, u"Mesh")) : live(u"Engine.SkeletalMeshComponent"),
                    As<int32_t>(part(*traces, u"m_FootStepRecords", records, i, u"m_Steps")) = i + 1;
                std::vector<ScriptObject*> marks;
                for (int i = 0; i < 4; i++)
                    if (ScriptObject* const mark = live(u"Engine.DecalActorBase"); mark && std::find(marks.begin(), marks.end(), mark) == marks.end())
                    {
                        marks.push_back(mark);
                        As<bool>(set(*mark, u"bDeleteMe")) = Pick(8) == 0;
                        const int32_t turn[] = { int32_t(Pick(65536)), int32_t(Pick(65536)), int32_t(Pick(65536)) };
                        std::memcpy(set(*mark, u"Rotation"), turn, sizeof turn);
                    }
                std::byte* const puddles = set(*traces, u"m_Splashes");
                for (int32_t i = 0, count = length(*traces, u"m_Splashes", puddles, Pick(5)); i < count; i++)
                    As<ScriptObject*>(part(*traces, u"m_Splashes", puddles, i, u"m_Decal")) = marks.empty() || Pick(3) == 0 ? live(u"Engine.DecalComponent") : As<ScriptObject*>(now(*marks[Pick(uint32_t(marks.size()))], u"Decal")),
                    As<int32_t>(part(*traces, u"m_Splashes", puddles, i, u"m_Flags")) = i + 1;
                if (step == "SeqAct_FootSteps_Splashes")
                {
                    std::byte* const data = set(op, u"m_Data");
                    for (int32_t i = 0, count = length(op, u"m_Data", data, Pick(5)); i < count; i++)
                    {
                        As<ScriptObject*>(part(op, u"m_Data", data, i, u"m_Actor")) = marks.empty() || Pick(8) == 0 ? nullptr : marks[Pick(uint32_t(marks.size()))];
                        for (const char16_t* name : { u"m_ShrinkW", u"m_ShrinkH" })
                            As<float>(part(op, u"m_Data", data, i, name)) = (float(Pick(400)) - 200.0f) * (Pick(4) ? 0.3f : 2.0f);
                    }
                }
                else
                    about(person);
            }
            if (step.starts_with("SeqAct_SetPawnMaterial") && Pick(2))
                about([&] { return live(u"Engine.SkeletalMeshActor"); });
            if (ScriptObject* game = step == "SeqAct_DamageWeapon" ? live(u"SHGame.SHGameInfo") : nullptr)
            {
                float* const factors = reinterpret_cast<float*>(set(*game, u"m_WeaponDurabilityMultiplier"));
                factors[0] = float(Pick(8)) * 0.3f, factors[1] = float(Pick(8)) * 0.3f, factors[2] = float(Pick(8)) * 0.3f;
            }
            if (one_of({ "SeqAct_SpawnInventory", "SeqAct_SpawnInventoryManaged" }))
            {
                const std::vector<ScriptObject*> places = PickupPlaces();
                about([&] { return places.empty() || Pick(12) == 0 ? thing() : places[Pick(uint32_t(places.size()))]; });
                for (ScriptObject* place : places)
                    VaryPickupPlace(*place, places, [&](ScriptObject& o, const char16_t* name) { return set(o, name, true); });
                if (op.type->by_name.contains({ m_world.Names().Index(u"m_Pawn"), 0 }))
                    As<ScriptObject*>(set(op, u"m_Pawn")) = person(), As<int32_t>(set(op, u"ActivateCount")) = int32_t(Pick(3));
                if (ScriptObject* pickups = live(u"SHGame.SHPickupsManager"); pickups && !places.empty())
                {
                    std::byte* const locked = set(*pickups, u"m_UnlockableRecords", true);
                    if (Pick(3) == 0)
                        for (int32_t i = 0, count = As<ScriptArray>(locked).count; i < count; i++)
                            As<std::u16string>(part(*pickups, u"m_UnlockableRecords", locked, i, u"m_ID")) = id_of(*As<ScriptObject*>(now(*places[Pick(uint32_t(places.size()))], u"m_ItemDef"))), As<bool>(part(*pickups, u"m_UnlockableRecords", locked, i, u"m_Unlocked")) = Pick(2);
                    if (ScriptObject* table = As<ScriptObject*>(now(*pickups, u"m_SupplyTable")))
                    {
                        std::byte* const records = set(*table, u"m_Records", true);
                        for (int32_t i = 0, count = As<ScriptArray>(records).count; i < count; i++)
                        {
                            if (Pick(3) == 0)
                                As<std::u16string>(part(*table, u"m_Records", records, i, u"m_ID")) = id_of(*As<ScriptObject*>(now(*places[Pick(uint32_t(places.size()))], u"m_ItemDef")));
                            for (const char16_t* name : { u"m_OnEasy", u"m_OnNormal", u"m_OnHard" })
                                As<int32_t>(part(*table, u"m_Records", records, i, name)) = int32_t(Pick(6));
                        }
                    }
                }
            }
            if (step == "SeqAct_PutDownInventory")
            {
                As<bool>(set(op, u"m_DropCurrent")) = Pick(3);
                std::byte* const records = set(op, u"m_RecList");
                for (int32_t i = 0, count = length(op, u"m_RecList", records, Pick(4)); i < count; i++)
                {
                    As<std::u16string>(part(op, u"m_RecList", records, i, u"m_ItemID")) = any_id(), As<bool>(part(op, u"m_RecList", records, i, u"m_Dynamic")) = Pick(2);
                    As<ScriptObject*>(part(op, u"m_RecList", records, i, u"m_Proxy")) = Pick(6) ? live(Pick(2) ? u"Engine.StaticMeshActor" : u"SHGame.SHPawn") : nullptr;
                }
                if (ScriptObject* bag = player ? As<ScriptObject*>(now(*player, u"m_InventoryManager")) : nullptr; bag && !things.empty())
                    As<ScriptObject*>(set(*bag, u"m_Hidden")) = Pick(2) ? things[Pick(uint32_t(things.size()))] : nullptr;
            }
            if (step == "SeqAct_AddInventory_Gadget")
            {
                // Mostly one that has a mark for the light on it
                std::vector<ScriptObject*> definitions, fitting, classes;
                for (ScriptObject* one : m_live[m_program.Find(u"SHGame.SHInventoryDef")])
                    if (m_to_guest.contains(one) && !m_world.IsClassDefault(*one))
                    {
                        definitions.push_back(one);
                        if (Plain(one->path).find("lashlight") != std::string::npos)
                            fitting.push_back(one);
                    }
                for (const char16_t* one : { u"SHGame.SHInventory_Gadget", u"SHGame.SHInventory_GadgetFlashUV", u"SHGame.SHInventory_GadgetFlashlight", u"SHGame.SHInventory_GadgetUVLight", u"SHGame.SHInventory_GadgetLighter",
                                             u"SHGame.SHInventory_GadgetRecorder", u"SHGame.SHInventory_GadgetWalkieTalkie" })
                    if (const Native::DefinitionId id = m_program.Find(one))
                        if (ScriptObject* const cls = m_world.Refer(id.package, id.object); m_to_guest.contains(cls))
                            classes.push_back(cls);
                ScriptObject* const definition = fitting.empty() || Pick(4) == 0 ? definitions.empty() ? nullptr : definitions[Pick(uint32_t(definitions.size()))] : fitting[Pick(uint32_t(fitting.size()))];
                const Native::Members data(m_machine, Native::Inside(m_machine, op, u"m_Data").Type(), set(op, u"m_Data"));
                data.Get<ScriptObject*>(u"m_ItemDef") = definition, data.Get<ScriptObject*>(u"m_GadgetClass") = classes.empty() ? nullptr : classes[Pick(uint32_t(classes.size()))];
                if (definition && Pick(4))
                    As<ScriptObject*>(Native::Members(m_machine, Native::Inside(m_machine, *definition, u"m_Desc").Type(), set(*definition, u"m_Desc", true)).Data() + of(Native::Inside(m_machine, *definition, u"m_Desc").Type(), u"m_Picture").offset) = nullptr;
                if (player)
                {
                    As<Native::Vector>(set(*player, u"Velocity")) = { float(Pick(300)), float(Pick(300)), 0.0f };
                    As<int32_t>(set(*player, u"Health")) = int32_t(1 + Pick(100));
                    ScriptObject* const heard = live(u"SHGame.WalkieTalkieTarget");
                    if (heard && m_engine.entities)
                    {
                        const Native::Vector at = As<Native::Vector>(now(*player, u"Location"));
                        const auto away = [&] { return float(Pick(2000)) - 1000.0f; };
                        As<Native::Vector>(set(*heard, u"Location")) = { at.x + away(), at.y + away(), at.z + away() };
                        As<bool>(set(*heard, u"m_IsEnabled")) = Pick(4) != 0;
                    }
                }
            }
            if (step == "SeqAct_GetCurrAmmo")
                *set(op, u"m_GunType") = std::byte(Pick(5));
            if (step == "SeqAct_GetCurrInventory")
                *set(op, u"m_ItemAPoint") = std::byte(Pick(3) ? Pick(3) : Pick(6));
            if (step == "SeqAct_DamageWeapon")
                As<int32_t>(set(op, u"m_DamageVal")) = int32_t(Pick(40)) - 4, As<int32_t>(set(op, u"m_DamagePct")) = Pick(2) ? int32_t(Pick(110)) : 0;
            if (step == "SeqCond_IsItemInVolume")
            {
                std::byte* const ids = set(op, u"m_ItemID");
                const int32_t count = length(op, u"m_ItemID", ids, Pick(4));
                std::vector<ScriptObject*> inside;
                for (const char16_t* cls : { u"SHGame.SHPickup", u"SHGame.SHPickupFactory", u"SHGame.SHPickupFactory", u"SHGame.SHPlayerPawn", u"SHGame.SHPawn", u"Engine.Actor" })
                    if (ScriptObject* o = Pick(2) ? live(cls) : nullptr)
                        inside.push_back(o);
                for (int32_t i = 0; i < count; i++)
                    reinterpret_cast<std::u16string*>(As<ScriptArray>(ids).data)[i] = any_id();
                for (ScriptObject* o : inside)
                {
                    ScriptObject* definition = nullptr;
                    if (is(o, u"SHGame.SHPickupFactory"))
                        definition = As<ScriptObject*>(now(*o, u"m_ItemDef")), *set(*o, u"m_State") = std::byte(Pick(4) ? 2 : Pick(6));
                    else if (is(o, u"SHGame.SHPickup"))
                    {
                        ScriptObject* item = As<ScriptObject*>(now(*o, u"m_Item"));
                        if (!item && !things.empty())
                            As<ScriptObject*>(set(*o, u"m_Item")) = item = things[0];
                        definition = item ? As<ScriptObject*>(now(*item, u"m_Definition")) : nullptr;
                    }
                    if (definition && count && Pick(3) == 0)
                        reinterpret_cast<std::u16string*>(As<ScriptArray>(ids).data)[0] = id_of(*definition);
                }
                ScriptObject* const room = Pick(10) ? live(u"Engine.Volume") : thing();
                about([&] { return room; });
                As<ScriptObject*>(set(op, u"m_Volume")) = room;
                As<bool>(set(op, u"m_CheckPlayer")) = Pick(3) != 0, As<bool>(set(op, u"m_CheckMonster")) = Pick(2) != 0;
                if (is(room, u"Engine.Volume"))
                {
                    std::byte* const touching = set(*room, u"Touching");
                    length(*room, u"Touching", touching, uint32_t(inside.size()));
                    std::copy(inside.begin(), inside.end(), objects(touching));
                }
            }
            if (step == "SeqAct_DealDamage")
            {
                const ObjectVariable& harm = of(*op.type, u"DamageInfo");
                std::byte* const at = put_in(op, harm, false);
                As<int32_t>(at + of(*harm.structure, u"m_Damage").offset) = int32_t(Pick(60));
                *(at + of(*harm.structure, u"m_AttackType").offset) = std::byte(Pick(8));
            }
            if (step == "SeqAct_ActivatePostProcess" || step == "SeqAct_ActivatePriorityPostProcess")
            {
                about([&] { return Pick(4) ? live(u"Engine.PlayerController") : thing(); });
                if (step == "SeqAct_ActivatePostProcess")
                {
                    std::byte* const pictures = set(op, u"PostProcesses");
                    const int32_t count = length(op, u"PostProcesses", pictures, Pick(6) ? uint32_t(As<ScriptArray>(now(op, u"InputLinks")).count - 1) : Pick(4));
                    for (int32_t i = 0; i < count; i++)
                        objects(pictures)[i] = Pick(6) ? live(u"Engine.PostProcessChain") : nullptr;
                    *set(op, u"PostProcessChannel") = std::byte(Pick(4) == 0);
                }
                if (ScriptObject* shown = live(u"OurEngine.OurPostProcessManager"); shown && Pick(2))
                    As<ScriptObject*>(set(*shown, u"KismetPostProcessChain")) = live(u"Engine.PostProcessChain");
            }
            if (step == "SeqAct_AttachToSocket")
            {
                ScriptObject* const target = person();
                As<ScriptObject*>(set(op, u"m_Target")) = target;
                about([&] { return Pick(2) ? target : live(u"Engine.Actor"); });
                ScriptObject* const body = is(target, u"Engine.Pawn") ? As<ScriptObject*>(now(*target, u"Mesh")) : nullptr;
                ScriptObject* const shape = body ? As<ScriptObject*>(now(*body, u"SkeletalMesh")) : nullptr;
                if (const ScriptArray* sockets = shape ? &As<ScriptArray>(now(*shape, u"Sockets")) : nullptr; sockets && sockets->count && Pick(5))
                    if (ScriptObject* const socket = reinterpret_cast<ScriptObject**>(sockets->data)[Pick(uint32_t(sockets->count))])
                        As<ScriptName>(set(op, u"m_Socket")) = As<ScriptName>(now(*socket, u"SocketName"));
                std::byte* const actors = set(op, u"m_Actors");
                const int32_t count = length(op, u"m_Actors", actors, 1 + Pick(3));
                for (int32_t i = 0; i < count; i++)
                {
                    ScriptObject* const actor = objects(actors)[i] = Pick(3) ? live(u"Engine.SkeletalMeshActor") : live(u"Engine.StaticMeshActor");
                    if (is(actor, u"Engine.Actor") && is(target, u"Engine.Actor") && Pick(2) && actor != target)
                        As<ScriptObject*>(set(*actor, u"Base")) = target;
                }
            }
            if (step == "SeqAct_AttachToEvent")
            {
                std::byte* const links = set(op, u"EventLinks", true);
                for (int32_t i = 0; i < As<ScriptArray>(links).count; i++)
                {
                    std::byte* const events = part(op, u"EventLinks", links, i, u"LinkedEvents");
                    const ObjectVariable& element = *of(*of(*op.type, u"EventLinks").element->structure, u"LinkedEvents").element;
                    Native::ResizeArray(element, As<ScriptArray>(events), int32_t(Pick(4)));
                    for (int32_t k = 0; k < As<ScriptArray>(events).count; k++)
                        objects(events)[k] = live(u"Engine.SequenceEvent");
                }
            }
            if (step == "SeqAct_SetCameraTarget")
                about([&] { return Pick(4) ? live(u"Engine.Actor") : live(u"Core.Object"); });
            if (step == "SeqAct_TeleportToPlayerView")
            {
                ScriptObject* const seen = live(u"SHGame.SHPlayerController");
                As<ScriptObject*>(set(op, u"Player")) = Pick(10) ? seen : thing();
                As<ScriptObject*>(set(op, u"Target")) = Pick(4) ? live(u"SHGame.SHPawn") : thing();
                As<float>(set(op, u"DistanceFromPlayer")) = float(Pick(600)), As<float>(set(op, u"HeightOffset")) = float(Pick(100));
                about([&] { return Pick(2) ? seen : live(u"SHGame.SHPawn"); });
            }
            if (step == "SeqAct_StoreVariable" || step == "SeqAct_RetrieveVariable")
            {
                static constexpr const char16_t* kNames[] = { u"Trigger", u"None", u"Location", u"Player" };
                const auto any = [&] { return m_machine.NameFrom(kNames[Pick(4)]); };
                As<ScriptName>(set(op, u"VariableName")) = any();
                if (ScriptObject* game = live(u"OurGameFramework.OurGameInfo"); game && Pick(6))
                {
                    std::byte* const all = set(*game, u"StoredKismetVariables");
                    const int32_t count = length(*game, u"StoredKismetVariables", all, Pick(4));
                    for (int32_t i = 0; i < count; i++)
                    {
                        const auto at = [&](const char16_t* name) { return part(*game, u"StoredKismetVariables", all, i, name); };
                        As<ScriptName>(at(u"VariableName")) = any(), As<std::u16string>(at(u"StringValue")) = Pick(2) ? u"kept" : u"";
                        As<float>(at(u"FloatValue")) = float(Pick(9)), As<int32_t>(at(u"IntValue")) = int32_t(Pick(9)), As<bool>(at(u"BoolValue")) = Pick(2) != 0;
                        As<ScriptObject*>(at(u"ObjectValue")) = thing();
                    }
                }
            }
            if (step == "SeqAct_ModifyProperty")
            {
                static constexpr const char16_t* kChanges[][2] = { { u"Health", u"37" }, { u"bHidden", u"True" }, { u"DrawScale", u"1.5" }, { u"Tag", u"Player" }, { u"Location", u"(X=1,Y=2.5,Z=-3)" }, { u"GroundSpeed", u"250" },
                    { u"Health", u"nothing" }, { u"Trigger", u"1" }, { u"Rotation", u"(Yaw=16384)" }, { u"Physics", u"PHYS_Falling" } };
                about([&] { return Pick(3) ? person() : thing(); });
                std::byte* const changes = set(op, u"Properties");
                const int32_t count = length(op, u"Properties", changes, 1 + Pick(4));
                for (int32_t i = 0; i < count; i++)
                {
                    const auto& change = kChanges[Pick(uint32_t(std::size(kChanges)))];
                    As<ScriptName>(part(op, u"Properties", changes, i, u"PropertyName")) = m_machine.NameFrom(change[0]);
                    As<std::u16string>(part(op, u"Properties", changes, i, u"PropertyValue")) = change[1];
                    As<bool>(part(op, u"Properties", changes, i, u"bModifyProperty")) = Pick(5) != 0;
                }
            }
        }

        // Steps of every kind, also those that no level of the snapshot has: a class's default object as part of a graph, with
        // values at random, variables of the snapshot at its links, and something arriving at some of its inputs.
        // The player's camera in a frame: each of its ways to look, several that fade, paths, cameras of the level and films that shake it.
        void RunViews(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            const auto live = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[kind(cls)];
                ScriptObject* o = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            ScriptObject *const camera = live(u"SHGame.SHPlayerCamera"), *const person = camera ? Native::Field<ScriptObject*>(m_machine, *Native::Field<ScriptObject*>(m_machine, *camera, u"PCOwner"), u"Pawn") : nullptr;
            if (!camera || !person || !m_to_guest.contains(person))
                return;
            const uint32_t at = m_to_guest.at(camera);
            std::vector<ScriptObject*> modes;
            for (ScriptObject* o : m_defaults)
                if (m_world.IsClassDefault(*o) && m_program.IsA(o->type->id, kind(u"SHGame.CameraMode")) && m_to_guest.contains(o))
                    modes.push_back(o);
            const auto templates = [&](const char16_t* cls) -> ScriptObject* {
                for (ScriptObject* o : m_defaults)
                    if (m_world.IsClassDefault(*o) && o->type->id == kind(cls) && m_to_guest.contains(o))
                        return o;
                return nullptr;
            };
            static constexpr uint32_t kFilms = 1028, kShaking = 1208; // ActiveAnims, ShakeCameraAnimInst
            uint32_t round = 0;
            for (ScriptObject* mode : modes)
            {
                const std::string title = "views " + Plain(m_program.Path(mode->type->id));
                if (m_only.starts_with("views:") && title.find(m_only.substr(6)) == std::string::npos)
                    continue;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t n = 0; n < m_rounds; n++, round++)
                {
                    m_shown = bad ? m_show : 0;
                    g_arena = kArena;
                    g_runs++;
                    g_running = title;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round + g_from);
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(name), 0 });
                        for (Put& p : puts) // set before
                            if (p.object == &o && p.variable == &v)
                                return p.value->data;
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        for (uint32_t i = 0; i < v.count; i++)
                            Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                        return puts.back().value->data;
                    };
                    const auto part = [&] { return float(Pick(1001)) * 0.001f; };
                    const auto between = [&](float a, float b) { return a + (b - a) * part(); };
                    const auto off = [&](float most) { return Native::Vector{ between(-most, most), between(-most, most), between(-most, most) }; };
                    const auto turn = [&](int32_t most) { return Native::Rotator{ int32_t(Pick(uint32_t(most))) - most / 2, int32_t(Pick(65536)) - 32768, Pick(3) ? 0 : int32_t(Pick(uint32_t(most))) - most / 2 }; };
                    const Native::Vector where = Native::Field<Native::Vector>(m_machine, *m_machine.Use(person), u"Location");
                    const auto real = [&](ScriptObject& o, const char16_t* name, float value) { As<float>(put(o, name)) = value; };
                    const auto flag = [&](ScriptObject& o, const char16_t* name, bool value) { As<bool>(put(o, name)) = value; };
                    const auto refer = [&](ScriptObject& o, const char16_t* name, ScriptObject* value) { As<ScriptObject*>(put(o, name)) = value; };
                    const float seconds = std::array{ 0.016f, 0.033f, 0.1f, 0.35f }[Pick(4)];
                    ScriptObject* path = live(u"SHGame.CameraModePath");
                    ScriptObject* const film = path ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(path), u"CameraPath") : nullptr;

                    // A mode with other numbers than the title's
                    const auto vary = [&](ScriptObject& o) {
                        refer(o, u"Camera", camera);
                        for (const Native::ObjectType* t = o.type; t && t->id != kind(u"Core.Object"); t = t->parent)
                            for (const ObjectVariable& v : t->variables)
                            {
                                const std::u16string name = m_program.Path(v.id).substr(m_program.Path(v.id).rfind(u'.') + 1);
                                const auto has = [&](const char16_t* text) { return name.find(text) != std::u16string::npos; };
                                if (name == u"Camera" || name == u"UpdateTag" || (Pick(3) && !has(u"Matrix") && !has(u"Quat") && !has(u"LineLocation")))
                                    continue;
                                if (v.type == VariableType::Float)
                                    for (uint32_t i = 0; i < v.count; i++)
                                    {
                                        float& to = As<float>(put(o, name.c_str()) + size_t(i) * sizeof(float));
                                        to = has(u"Time") || has(u"Duration") ? (Pick(4) ? between(0.0f, 1.0f) : 0.0f) : has(u"Multiplier") ? between(0.5f, 2.0f) : has(u"FOV") ? between(40.0f, 110.0f)
                                           : has(u"Weight") ? 1.0f : has(u"YawRatio") || has(u"Balance") ? between(-1.1f, 1.1f) : has(u"Ratio") ? part() : has(u"Rate") ? between(0.0f, 3.0f)
                                           : has(u"bFinish") ? float(Pick(2)) : has(u"Limit") ? between(-90.0f, 90.0f) : has(u"MinDistance") ? between(0.0f, 200.0f) : has(u"Distance") ? between(0.0f, 600.0f)
                                           : has(u"Speed") ? between(-150.0f, 150.0f) : has(u"Velocity") ? between(0.0f, Pick(2) ? 900.0f : 9000.0f) : has(u"Exp") ? between(0.5f, 3.0f) : has(u"Roll") ? between(-30.0f, 30.0f) : between(0.0f, 90.0f);
                                    }
                                else if (v.type == VariableType::Bool)
                                    As<bool>(put(o, name.c_str())) = Pick(2) != 0;
                                else if (v.type == VariableType::Structure && v.structure->id == kind(u"Core.Object.Vector"))
                                    for (uint32_t i = 0; i < v.count; i++)
                                        As<Native::Vector>(put(o, name.c_str()) + size_t(i) * v.element_size) = has(u"LineLocation") || name == u"CameraLocation" || name == u"BoneLocation" || has(u"AttackLocation") ? where + off(300.0f) : off(has(u"Camera") ? 250.0f : 60.0f);
                                else if (v.type == VariableType::Structure && v.structure->id == kind(u"Core.Object.Rotator"))
                                    As<Native::Rotator>(put(o, name.c_str())) = turn(8000);
                                else if (name == u"CameraMatrix")
                                    As<Native::Matrix>(put(o, name.c_str())) = Native::Matrix::FromRotationAndOrigin(turn(6000), { between(-300.0f, -20.0f), between(-60.0f, 60.0f), between(-40.0f, 60.0f) });
                                else if (name == u"RefMatrix")
                                    As<Native::Matrix>(put(o, name.c_str())) = Native::Matrix::FromRotationAndOrigin(turn(6000), Pick(2) ? Native::Vector{} : off(50.0f));
                                else if (name == u"RefQuat")
                                    As<Native::Quaternion>(put(o, name.c_str())) = Native::ToQuaternion(Native::Matrix::FromRotationAndOrigin(turn(6000), {}));
                                else if (name == u"LinePointIdx")
                                    As<int32_t>(put(o, name.c_str())) = int32_t(Pick(5)) - 1;
                                else if (name == u"CameraAnim")
                                    refer(o, name.c_str(), Native::Field<ScriptObject*>(m_machine, *m_machine.Use(camera), std::array{ u"Shake_Light", u"Shake_Medium", u"Shake_Big" }[Pick(3)]));
                                else if (name == u"Actor" || name == u"ReferenceActor" || name == u"Base")
                                    refer(o, name.c_str(), Pick(4) ? live(u"Engine.Actor") : nullptr);
                            }
                        if (m_program.IsA(o.type->id, kind(u"SHGame.CameraModePath")))
                            refer(o, u"CameraPath", Pick(8) ? film : nullptr);
                        if (m_program.IsA(o.type->id, kind(u"SHGame.CameraModeTrajectory")) && Pick(2))
                            refer(o, u"Base", Native::Field<ScriptObject*>(m_machine, *m_machine.Use(person), u"Base"));
                        if (o.type->by_name.contains({ m_world.Names().Index(u"BoneName"), 0 }) && Pick(3))
                            As<ScriptName>(put(o, u"BoneName")) = m_machine.NameFrom(Pick(4) ? u"Hips" : u"Head");
                        if (m_program.IsA(o.type->id, kind(u"SHGame.CameraModeDeath")))
                            refer(o, u"Pawn", Pick(6) ? person : nullptr);
                    };
                    vary(*mode);
                    refer(*camera, u"ActiveCameraMode", mode);

                    // A path near the player, with moments to stop at and its own widths
                    ScriptObject* const group = film ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(film), u"CameraPathInterpGroup") : nullptr;
                    if (group && m_to_guest.contains(group) && Pick(3))
                    {
                        ScriptArray& tracks = As<ScriptArray>(put(*group, u"InterpTracks"));
                        const ObjectVariable& track = *group->type->by_name.at({ m_world.Names().Index(u"InterpTracks"), 0 })->element;
                        std::vector<float> times{ 0.0f };
                        for (uint32_t k = 0, many = 1 + Pick(6); k < many; k++)
                            times.push_back(times.back() + 0.1f + part() * (Pick(2) ? 0.5f : 2.0f));
                        const auto points = [&](ScriptObject& o, const char16_t* curve, const auto& what) {
                            const ObjectVariable& v = *o.type->by_name.at({ m_world.Names().Index(curve), 0 });
                            const ObjectVariable& list = *v.structure->by_name.at({ m_world.Names().Index(u"Points"), 0 });
                            ScriptArray& all = As<ScriptArray>(put(o, curve) + list.offset);
                            Native::ResizeArray(*list.element, all, Pick(8) ? int32_t(times.size()) : int32_t(Pick(2)));
                            for (int32_t k = 0; k < all.count; k++)
                            {
                                const Native::Members one(m_machine, *list.element->structure, all.data + size_t(k) * list.element->element_size);
                                one.Get<float>(u"InVal") = times[size_t(k)];
                                one.Get<uint8_t>(u"InterpMode") = uint8_t(Pick(5));
                                what(one, k);
                            }
                        };
                        const int32_t before = tracks.count;
                        ScriptObject *const widths = templates(u"Engine.InterpTrackFloatProp"), *const moments = templates(u"Engine.InterpTrackEvent");
                        const auto add = [&](ScriptObject* o) {
                            Native::ResizeArray(track, tracks, tracks.count + 1);
                            reinterpret_cast<ScriptObject**>(tracks.data)[tracks.count - 1] = o;
                        };
                        for (int32_t k = 0; k < before; k++)
                            if (ScriptObject* const o = reinterpret_cast<ScriptObject**>(tracks.data)[k]; o && m_program.IsA(o->type->id, kind(u"Engine.InterpTrackMove")))
                            {
                                Native::Vector there = where + off(150.0f);
                                if (m_program.IsA(mode->type->id, kind(u"SHGame.CameraModePath")) && Pick(2)) // the camera is at one of its points
                                    As<Native::Vector>(put(*mode, u"LineLocation")) = there, As<int32_t>(put(*mode, u"LinePointIdx")) = 0;
                                points(*o, u"PosTrack", [&](const Native::Members& one, int32_t) { one.Get<Native::Vector>(u"OutVal") = there, there = there + off(Pick(2) ? 40.0f : 200.0f); });
                                points(*o, u"EulerTrack", [&](const Native::Members& one, int32_t) { one.Get<Native::Vector>(u"OutVal") = off(60.0f); });
                            }
                        if (widths && Pick(3))
                        {
                            As<ScriptName>(put(*widths, u"PropertyName")) = m_machine.NameFrom(Pick(6) ? u"FOVAngle" : u"DrawScale");
                            points(*widths, u"FloatTrack", [&](const Native::Members& one, int32_t) { one.Get<float>(u"OutVal") = between(40.0f, 100.0f); });
                            add(widths);
                        }
                        if (moments && Pick(4))
                        {
                            const ObjectVariable& v = *moments->type->by_name.at({ m_world.Names().Index(u"EventTrack"), 0 });
                            ScriptArray& all = As<ScriptArray>(put(*moments, u"EventTrack"));
                            Native::ResizeArray(*v.element, all, 0);
                            for (const float time : times)
                                if (Pick(4))
                                {
                                    Native::ResizeArray(*v.element, all, all.count + 1);
                                    Native::Members(m_machine, *v.element->structure, all.data + size_t(all.count - 1) * v.element->element_size).Get<float>(u"Time") = time + (Pick(4) ? 0.0f : 0.0005f);
                                }
                            add(moments);
                        }
                    }

                    // What fades
                    const auto list = [&](const char16_t* name, int32_t count, const auto& what) {
                        ScriptArray& all = As<ScriptArray>(put(*camera, name));
                        const ObjectVariable& element = *camera->type->by_name.at({ m_world.Names().Index(name), 0 })->element;
                        Native::ResizeArray(element, all, 0);
                        Native::ResizeArray(element, all, count);
                        for (int32_t i = 0; i < count; i++)
                        {
                            const Native::Members one(m_machine, *element.structure, all.data + size_t(i) * element.element_size);
                            const float target = name[6] == u'B' || Pick(3) ? 1.0f : 0.0f;
                            one.Get<float>(u"Weight") = Pick(4) == 0 ? target : std::array{ 0.0f, 1.0f, part(), part() }[Pick(4)];
                            one.Get<float>(u"TargetWeight") = target;
                            one.Get<float>(u"BlendTime2Go") = Pick(4) ? between(0.0f, 1.0f) : 0.0f;
                            one.Get<float>(u"BlendExponent") = between(0.5f, 4.0f);
                            one.Get<uint8_t>(u"BlendType") = uint8_t(Pick(8));
                            one.Get<float>(u"HoldTime") = Pick(3) ? 0.0f : part() * 0.2f;
                            one.Get<bool>(u"bBlended") = Pick(2) != 0;
                            one.Get<Native::Rotator>(u"SrcRotation") = turn(6000), one.Get<Native::Rotator>(u"DstRotation") = turn(6000);
                            what(one, i);
                        }
                    };
                    std::set<ScriptObject*> used{ mode };
                    const auto other = [&](bool of_path) -> ScriptObject* {
                        for (int tries = 0; tries < 60; tries++)
                            if (ScriptObject* const o = modes[Pick(uint32_t(modes.size()))]; m_program.IsA(o->type->id, kind(u"SHGame.CameraModePath")) == of_path && o->type->id != kind(u"SHGame.CameraMode") && used.insert(o).second)
                                return vary(*o), o;
                        return nullptr;
                    };
                    const bool on_path = m_program.IsA(mode->type->id, kind(u"SHGame.CameraModePath")) && mode->type->id != kind(u"SHGame.CameraModePath");
                    const int32_t many = Pick(3) ? 1 : 2 + int32_t(Pick(3));
                    list(u"CameraBlendList", many, [&](const Native::Members& one, int32_t i) {
                        ScriptObject* const o = i == many - 1 ? mode : other(false);
                        one.Get<ScriptObject*>(u"CameraMode") = o;
                        if (many == 1)
                            one.Get<float>(u"Weight") = 1.0f;
                        if (o)
                            real(*o, u"Weight", one.Get<float>(u"Weight"));
                    });
                    const int32_t paths = film && (on_path || Pick(4) == 0) ? 1 + int32_t(Pick(3)) : 0;
                    list(u"CameraPaths", paths, [&](const Native::Members& one, int32_t i) { one.Get<ScriptObject*>(u"CameraMode") = i == paths - 1 && on_path ? mode : other(true); });
                    list(u"CameraActors", Pick(3) ? 0 : 1 + int32_t(Pick(3)), [&](const Native::Members& one, int32_t) {
                        ScriptObject* const actor = Pick(3) ? live(u"SHGame.SHCameraActor") : templates(Pick(2) ? u"SHGame.SHCameraActor" : u"Engine.CameraActor");
                        one.Get<ScriptObject*>(u"CameraActor") = Pick(12) ? actor : nullptr;
                        if (!actor)
                            return;
                        flag(*actor, u"bConstrainAspectRatio", Pick(2) != 0);
                        if (!m_program.IsA(actor->type->id, kind(u"SHGame.SHCameraActor")))
                            return;
                        for (const char16_t* name : { u"bRotationControlledByPlayerCamera", u"bTracePlayer", u"bEnableZoom", u"bEnableTranslation", u"bMatineeAnimated", u"bHardAttach" })
                            flag(*actor, name, Pick(2) != 0);
                        real(*actor, u"ZoomSpeedRatio", between(-4.0f, 4.0f)), real(*actor, u"MinZoomAngle", between(20.0f, 60.0f)), real(*actor, u"MaxZoomAngle", between(60.0f, 100.0f)), real(*actor, u"TranslationTime", part() * 0.3f);
                        real(*actor, u"AngleUpLimit", between(0.0f, 60.0f)), real(*actor, u"AngleDownLimit", between(-60.0f, 0.0f)), real(*actor, u"AngleRightLimit", between(0.0f, 90.0f)), real(*actor, u"AngleLeftLimit", between(-90.0f, 0.0f));
                        for (const char16_t* name : { u"PlayerTracePointOffset", u"InputTranslation", u"AppliedInputTranslation" })
                            As<Native::Vector>(put(*actor, name)) = off(40.0f);
                        for (const char16_t* name : { u"InitRotation", u"LocalRotation" })
                            As<Native::Rotator>(put(*actor, name)) = turn(5000);
                        for (const char16_t* name : { u"MinTranslation", u"MaxTranslation" })
                            As<std::array<float, 2>>(put(*actor, name)) = { between(0.0f, 50.0f), between(0.0f, 50.0f) };
                        refer(*actor, u"Base", Pick(3) ? nullptr : live(u"Engine.StaticMeshActor"));
                    });
                    if (ScriptObject* const input = live(u"SHGame.SHPlayerInput"))
                        for (const char16_t* name : { u"RawJoyUp", u"RawJoyRight" })
                            real(*input, name, Pick(3) ? between(-1.0f, 1.0f) : 0.0f);

                    // The camera itself
                    for (const auto& [value, target, time, most] : { std::tuple{ u"CameraOffsetModifier", u"TargetCameraOffsetModifier", u"CameraOffsetModifierInterpTime2Go", 2.0f },
                                                                     std::tuple{ u"CameraFOVModifier", u"TargetCameraFOVModifier", u"CameraFOVModifierInterpTime2Go", 1.5f }, std::tuple{ u"RollAngle", u"TargetRollAngle", u"Time2TargetRollAngle", 40.0f } })
                        if (Pick(3) == 0)
                            real(*camera, value, between(0.5f, most)), real(*camera, target, between(0.5f, most)), real(*camera, time, Pick(3) ? part() * 0.3f : 0.0f);
                    if (Pick(2))
                    {
                        real(*camera, u"PreviousDistance", between(0.0f, 300.0f)), real(*camera, u"DistanceInterpTime", part()), real(*camera, u"MeshShift", between(0.0f, 30.0f));
                        real(*camera, u"MeshShiftTestDistance", between(50.0f, 300.0f)), real(*camera, u"MeshShiftMaxDistance", between(5.0f, 60.0f)), real(*camera, u"MeshShiftInterpTime", part());
                        real(*camera, u"CameraRadius", between(5.0f, 30.0f)), flag(*camera, u"bCamActorBlendRotSet", Pick(2) != 0);
                    }
                    if (Pick(3) == 0)
                    {
                        ScriptArray& wider = As<ScriptArray>(put(*camera, u"CameraFOVModifierClasses"));
                        const ObjectVariable& element = *camera->type->by_name.at({ m_world.Names().Index(u"CameraFOVModifierClasses"), 0 })->element;
                        Native::ResizeArray(element, wider, 1);
                        reinterpret_cast<ScriptObject**>(wider.data)[0] = m_world.Refer(mode->type->id.package, mode->type->id.object);
                        if (Pick(2))
                            reinterpret_cast<ScriptObject**>(wider.data)[0] = m_world.Refer(kind(u"SHGame.CameraModeDoorExt").package, kind(u"SHGame.CameraModeDoorExt").object);
                        real(*camera, u"CameraFOVModifier", between(0.7f, 1.3f));
                    }
                    if (ScriptObject* const game = Pick(8) ? nullptr : live(u"SHGame.SHGameInfo")) // through to the other world
                        if (ScriptObject* const world = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(game), u"WorldState"); world && m_to_guest.contains(world))
                        {
                            const ObjectVariable& v = *world->type->by_name.at({ m_world.Names().Index(u"WorldType"), 0 });
                            uint8_t& now = Native::Members(m_machine, *v.structure, put(*world, u"WorldType")).Get<uint8_t>(u"Current");
                            now = now == 1 ? 0 : 1;
                        }
                    if (Pick(8) == 0 && m_program.IsA(mode->type->id, kind(u"SHGame.CameraModeOrbit"))) // neither turns nor goes
                        As<Native::Rotator>(put(*mode, u"PrevRotation")) = As<Native::Rotator>(put(*mode, u"Rotation")), As<Native::Vector>(put(*person, u"Velocity")) = {};
                    if (Pick(8) == 0)
                        As<Native::Vector>(put(*mode, u"SafeLocation")) = { 0.0f, 0.0f, between(50.0f, 130.0f) };
                    if (ScriptObject* const usual = templates(u"Engine.CameraAnimInst"); usual && Pick(2))
                    {
                        *put(*usual, u"PlaySpace") = std::byte(Pick(3));
                        for (ScriptObject* one : m_live[kind(u"Engine.CameraAnimInst")])
                            if (m_to_guest.contains(one))
                                As<Native::Matrix>(put(*one, u"UserPlaySpaceMatrix")) = Native::Matrix::FromRotationAndOrigin(turn(9000), {});
                    }
                    for (const char16_t* name : { u"Shake_Light", u"Shake_Medium", u"Shake_Big" })
                        if (ScriptObject* const anim = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(camera), name); anim && m_to_guest.contains(anim) && Pick(2))
                            real(*anim, u"AnimLength", 0.05f + part() * 0.4f);
                    Native::Matrix& frame = As<Native::Matrix>(put(*camera, u"PawnMatrix"));
                    frame.m[3][2] += between(-60.0f, 80.0f);

                    // Whom it looks at
                    As<Native::Rotator>(put(*person, u"Rotation")).yaw += int32_t(Pick(3) ? Pick(65536) : 0);
                    if (Pick(2))
                    {
                        As<Native::Vector>(put(*person, u"Velocity")) = { between(-300.0f, 300.0f), between(-300.0f, 300.0f), Pick(3) ? 0.0f : between(-100.0f, 100.0f) };
                        As<Native::Vector>(put(*person, u"MoveVelocity")) = { between(-1.5f, 1.5f), between(-1.5f, 1.5f), 0.0f };
                        As<Native::Vector>(put(*person, u"InputMove")) = off(1.2f);
                        flag(*person, u"bNormalizedMoveVelocity", Pick(3) != 0);
                        As<Native::Vector>(put(*person, u"BodyDirection")) = off(1.0f);
                    }
                    if (m_program.IsA(mode->type->id, kind(u"SHGame.CameraModeTrajectory")) && Pick(2))
                        flag(*mode, u"bOnDeath", true), real(*mode, u"TraceTime", Pick(4) ? part() : 0.0f);
                    if (Pick(6) == 0 || (m_program.IsA(mode->type->id, kind(u"SHGame.CameraModeDeath")) && Pick(2)))
                        As<int32_t>(put(*person, u"Health")) = 0;
                    if (ScriptObject* const mesh = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(person), u"Mesh"); mesh && m_to_guest.contains(mesh))
                    {
                        if (Pick(3) == 0)
                            for (const char16_t* style : { u"SHGame.LocomotionStyleBlock" })
                                if (ScriptObject* const cls = m_world.Refer(kind(style).package, kind(style).object); m_to_guest.contains(cls))
                                    refer(*mesh, u"LocomotionStyle", cls);
                        ScriptObject* const tree = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(mesh), u"Animations");
                        const ScriptArray* const children = tree && m_program.IsA(tree->type->id, kind(u"OurGameAnim.CustomAnimTree")) ? &Native::Field<ScriptArray>(m_machine, *tree, u"Children") : nullptr;
                        if (children && children->count)
                            if (ScriptObject* const node = Native::InList(m_machine, *tree, u"Children", *children, 0).Get<ScriptObject*>(u"Anim"); node && m_to_guest.contains(node) && m_program.IsA(node->type->id, kind(u"OurGameAnim.AnimStageNode")))
                            {
                                if (ScriptObject* const attack = Pick(3) == 0 ? templates(Pick(6) ? u"SHGame.PawnActionAttackStandard" : u"SHGame.PawnActionAttack") : nullptr)
                                {
                                    refer(*node, u"m_ActiveAction", attack);
                                    if (m_program.IsA(attack->type->id, kind(u"SHGame.PawnActionAttackStandard")))
                                        As<Native::Vector>(put(*attack, u"m_TargetPosition")) = where + off(200.0f), refer(*attack, u"m_Target", Pick(2) ? nullptr : live(u"SHGame.SHPawn"));
                                    if (attack->type->by_name.contains({ m_world.Names().Index(u"m_SHPawn"), 0 }))
                                        refer(*attack, u"m_SHPawn", person);
                                }
                                if (ScriptObject* const moves = Pick(3) == 0 ? templates(u"SHGame.AnimStateMove") : nullptr)
                                    refer(*node, Pick(2) ? u"m_ActiveState" : u"m_TransitionState", moves);
                            }
                    }

                    // Films, and what shakes without one
                    const uint32_t shaking = Pick(3) ? 0 : 1 + Pick(2), strength = Pick(4), times = 1 + Pick(4);
                    if (shaking)
                    {
                        for (const auto& [name, most] : { std::pair{ u"ShakeDuration", 0.3f }, std::pair{ u"ShakeBlendOut", 0.2f }, std::pair{ u"ShakeBlendWeight", 1.0f }, std::pair{ u"ShakeBlendTime2Go", 0.3f }, std::pair{ u"ShakeMaxDistance", 900.0f },
                                                          std::pair{ u"ShakeMinDistanceScale", 1.5f }, std::pair{ u"ShakeMaxDistanceScale", 1.5f }, std::pair{ u"ShakeMinDistanceRate", 2.0f }, std::pair{ u"ShakeMaxDistanceRate", 2.0f } })
                            real(*camera, name, Pick(3) ? most * part() : 0.0f);
                        real(*camera, u"ShakeBlendTargetWeight", Pick(2) ? 0.0f : 1.0f);
                        for (const char16_t* name : { u"ShakeMinLeftAmplitude", u"ShakeMaxLeftAmplitude", u"ShakeMinRightAmplitude", u"ShakeMaxRightAmplitude" })
                            *put(*camera, name) = std::byte(Pick(200));
                        refer(*camera, u"ShakeCameraTarget", Pick(3) ? live(u"Engine.Actor") : nullptr);
                    }
                    if (ScriptObject* const modifier = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(camera), u"CameraShakeCamMod"), *const source = templates(u"Engine.CameraShake"); modifier && source && m_to_guest.contains(modifier) && Pick(3) == 0)
                    {
                        real(*modifier, u"AlphaInTime", Pick(3) ? part() * 0.3f : 0.0f), real(*modifier, u"AlphaOutTime", Pick(3) ? part() * 0.3f : 0.0f), real(*modifier, u"Alpha", part());
                        flag(*modifier, u"bPendingDisable", Pick(4) == 0), flag(*modifier, u"bDisabled", Pick(8) == 0);
                        real(*source, u"OscillationBlendInTime", part() * 0.3f), real(*source, u"OscillationBlendOutTime", part() * 0.3f);
                        for (const char16_t* name : { u"LocOscillation", u"RotOscillation", u"FOVOscillation" })
                        {
                            const ObjectVariable& v = *source->type->by_name.at({ m_world.Names().Index(name), 0 });
                            const auto swing = [&](const Native::Members& one) { one.Get<float>(u"Amplitude") = Pick(5) ? between(0.0f, name[0] == u'R' ? 500.0f : 10.0f) : 0.0f, one.Get<float>(u"Frequency") = between(0.0f, 30.0f); };
                            const Native::Members all(m_machine, *v.structure, put(*source, name));
                            if (name[0] == u'F')
                                swing(all);
                            else
                                for (const char16_t* axis : { name[0] == u'L' ? u"X" : u"Pitch", name[0] == u'L' ? u"Y" : u"Yaw", name[0] == u'L' ? u"Z" : u"Roll" })
                                    swing(all.Inside(axis));
                        }
                        ScriptArray& all = As<ScriptArray>(put(*modifier, u"ActiveShakes"));
                        const ObjectVariable& element = *modifier->type->by_name.at({ m_world.Names().Index(u"ActiveShakes"), 0 })->element;
                        Native::ResizeArray(element, all, int32_t(Pick(4)));
                        for (int32_t i = 0; i < all.count; i++)
                        {
                            const Native::Members one(m_machine, *element.structure, all.data + size_t(i) * element.element_size);
                            one.Get<ScriptObject*>(u"SourceShake") = Pick(8) ? source : nullptr;
                            one.Get<float>(u"OscillatorTimeRemaining") = Pick(4) ? part() * 0.5f : 0.0f;
                            one.Get<bool>(u"bBlendingIn") = Pick(2) != 0, one.Get<bool>(u"bBlendingOut") = Pick(3) == 0;
                            one.Get<float>(u"CurrentBlendInTime") = part() * 0.2f, one.Get<float>(u"CurrentBlendOutTime") = part() * 0.2f;
                            one.Get<float>(u"Scale") = between(0.0f, 2.0f);
                            one.Get<Native::Vector>(u"LocSinOffset") = off(3.0f), one.Get<Native::Vector>(u"RotSinOffset") = off(3.0f), one.Get<float>(u"FOVSinOffset") = part();
                            one.Get<uint8_t>(u"PlaySpace") = uint8_t(Pick(3));
                            one.Get<Native::Matrix>(u"UserPlaySpaceMatrix") = Native::Matrix::FromRotationAndOrigin(turn(9000), {});
                        }
                    }

                    std::string why;
                    const auto native = [&] {
                        PutNatively(puts);
                        if (shaking)
                        {
                            Native::ShakeCamera(m_machine, m_engine, *camera, int32_t(strength));
                            if (ScriptArray& films = Native::Field<ScriptArray>(m_machine, *camera, u"ActiveAnims"); shaking == 2 && films.count) // as the one that a step plays
                            {
                                Native::Field<ScriptObject*>(m_machine, *camera, u"ShakeCameraAnimInst") = Native::Steps::At(films, films.count - 1);
                                Native::RemoveFromArray(Native::ElementOf(m_machine, *camera, u"ActiveAnims"), films, films.count - 1, 1);
                            }
                        }
                        for (uint32_t i = 0; i < times; i++)
                            Native::CameraParts::UpdateView(m_machine, m_engine, *camera, Native::Inside(m_machine, *camera, u"ViewTarget"), seconds);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        const auto call = [&](uint32_t function, uint32_t second, float time) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = at, ctx.r4.u64 = second, ctx.f1.f64 = time;
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(at) + function)));
                        };
                        if (shaking)
                        {
                            if (const uint32_t failed = call(948, strength, 0.0f))
                                return failed;
                            if (const uint32_t count = Read32(at + kFilms + 4); shaking == 2 && count)
                                Write32(at + kShaking, Read32(Read32(at + kFilms) + 4 * (count - 1))), Write32(at + kFilms + 4, count - 1);
                        }
                        for (uint32_t i = 0; i < times; i++)
                        {
                            std::memset(GuestMemory::Base() + kStackTop - 0x4100, 0, 0x4000); // without a camera of the level to look through it uses what was there
                            if (const uint32_t failed = call(960, at + 824, seconds))
                                return failed;
                        }
                        return 0;
                    };
                    const int outcome = Both(title, std::format("round {}: {} times {}, {} modes, {} paths, shaking {}", round, times, seconds, many, paths, shaking), *camera, round, why, native, original, nullptr);
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                    if (bad > 5)
                        break;
                }
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }

        void RunLooseSteps(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto kind = [&](const char16_t* cls) { return m_program.Find(cls); };
            const auto variable = [&](const Native::ObjectType& type, const char16_t* name) -> const ObjectVariable* {
                const auto it = type.by_name.find({ m_world.Names().Index(name), 0 });
                return it == type.by_name.end() ? nullptr : it->second;
            };
            const auto live = [&](Native::DefinitionId cls) -> ScriptObject* {
                const auto& all = m_live[cls];
                ScriptObject* o = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            ScriptObject* info = m_engine.levels.empty() ? nullptr : m_engine.levels[0].actors[0];
            ScriptObject* graph = nullptr;
            for (ScriptObject* o : m_live[kind(u"Engine.Sequence")])
                if (!graph && o->type->id == kind(u"Engine.Sequence"))
                    graph = o;
            if (!info || !graph)
                return;
            std::vector<ScriptObject*> steps;
            const std::string wanted = m_only.starts_with("loose:") ? m_only.substr(6) : "";
            for (ScriptObject* o : m_defaults)
                if (m_world.IsClassDefault(*o) && !m_program.IsA(o->type->id, kind(u"Engine.SeqAct_Interp")) && (m_program.IsA(o->type->id, kind(u"Engine.SequenceAction")) || m_program.IsA(o->type->id, kind(u"Engine.SequenceCondition")) || o->type->id == kind(u"SHGame.SeqEvent_PawnAIState")) &&
                    Plain(m_program.Path(o->type->id)).find(wanted) != std::string::npos)
                    steps.push_back(o);
            uint32_t round = 0;
            for (ScriptObject* op : steps)
            {
                const std::string cls = "loose step " + Plain(m_program.Path(op->type->id));
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t n = 0; n < m_rounds; n++)
                {
                    g_runs++;
                    g_running = cls;
                    m_shown = bad ? m_show : 0;
                    g_arena = kArena;
                    m_random.seed(++round);
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& o, const ObjectVariable& v, bool from_object) -> std::byte* {
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        for (uint32_t i = 0; from_object && i < v.count; i++)
                            Native::CopyValue(v, puts.back().value->data + size_t(i) * v.element_size, o.data + v.offset + size_t(i) * v.element_size);
                        return puts.back().value->data;
                    };
                    // Anything, but what is alive, and mostly people and what a step may be about
                    const auto thing = [&]() -> ScriptObject* {
                        static constexpr const char16_t* kKinds[] = { u"SHGame.SHPawn", u"SHGame.SHPawn", u"Engine.Controller", u"SHGame.EntityBase", u"Engine.Actor", u"Engine.StaticMeshActor", u"Core.Object", u"SHGame.ActionPoint2" };
                        return Pick(8) ? live(kind(kKinds[Pick(uint32_t(std::size(kKinds)))])) : nullptr;
                    };
                    const auto choose = [&](const auto& self, const ObjectVariable& v, std::byte* at, int depth) -> void {
                        if (v.type == VariableType::Object || v.type == VariableType::Component)
                        {
                            const auto& d = std::get<Native::VariableDefinition>(m_program.Get(v.id).what);
                            const Native::DefinitionId c = m_program.Resolve(v.id.package, d.detail);
                            As<ScriptObject*>(at) = !c || !Pick(6) ? nullptr : c == kind(u"Core.Object") || c == kind(u"Engine.Actor") ? thing() : live(c);
                            if (ScriptObject* o = As<ScriptObject*>(at); o && c && !m_program.IsA(o->type->id, c))
                                As<ScriptObject*>(at) = nullptr;
                        }
                        else if (v.type == VariableType::Structure && m_program.Path(v.structure->id) != u"Core.Object.Vector")
                            Each(*v.structure, [&](const ObjectVariable& m, uint32_t i) { self(self, m, at + m.offset + size_t(i) * m.element_size, depth + 1); });
                        else if (v.type == VariableType::Array)
                        {
                            Native::ResizeArray(*v.element, As<ScriptArray>(at), depth < 3 ? int32_t(Pick(4)) : 0);
                            for (int32_t i = 0; i < As<ScriptArray>(at).count; i++)
                                self(self, *v.element, As<ScriptArray>(at).data + size_t(i) * v.element->element_size, depth + 1);
                        }
                        else
                            Fill(v, at, depth);
                    };
                    m_small_numbers = Pick(4) != 0;
                    As<ScriptObject*>(put(*op, *variable(*op->type, u"ParentSequence"), false)) = graph;
                    // What only this kind of step has
                    for (const Native::ObjectType* t = op->type; t && t->id != kind(u"Engine.SequenceAction") && t->id != kind(u"Engine.SequenceCondition") && t->id != kind(u"Engine.SequenceEvent"); t = t->parent)
                        for (const ObjectVariable& v : t->variables)
                            if (t->id != kind(u"Engine.SeqAct_Latent") && t->id != kind(u"SHGame.SHSequenceAction") && t->id != kind(u"SHGameAI.ScriptControl_Base") && Pick(5))
                            {
                                std::byte* at = put(*op, v, false);
                                for (uint32_t i = 0; i < v.count; i++)
                                    choose(choose, v, at + size_t(i) * v.element_size, 0);
                            }
                    if (op->type->id == kind(u"SHGame.SeqCond_PlayerInRange"))
                    {
                        const auto set = [&](ScriptObject& o, const char16_t* name) { return put(o, *variable(*o.type, name), false); };
                        const auto real = [&](ScriptObject& o, const char16_t* name, float value) { As<float>(set(o, name)) = value; };
                        ScriptObject *player = live(kind(u"SHGame.SHPlayerController")), *person = live(kind(u"SHGame.SHPlayerPawn"));
                        ScriptObject *camera = live(kind(u"SHGame.SHPlayerCamera")), *what = live(kind(u"Engine.Actor"));
                        ScriptObject *watch = live(kind(u"Engine.SceneCapture2DActor")), *other = live(kind(u"SHGame.SHCameraActor"));
                        if (!watch || Pick(2))
                            for (ScriptObject* o : m_defaults)
                                if (m_world.IsClassDefault(*o) && o->type->id == kind(u"SHGame.SHSceneCapture2DActor") && m_to_guest.contains(o))
                                    watch = o;
                        const uint8_t from = uint8_t(Pick(6));
                        *set(*op, u"DirectionSpecifier") = std::byte(from);
                        ScriptObject* who = Pick(12) == 0 ? thing() : from == 3 ? watch : player;
                        ScriptArray& targets = As<ScriptArray>(set(*op, u"Targets"));
                        Native::ResizeArray(*variable(*op->type, u"Targets")->element, targets, Pick(20) ? 1 : 0);
                        if (targets.count)
                            *reinterpret_cast<ScriptObject**>(targets.data) = who;
                        As<ScriptObject*>(set(*op, u"Object")) = Pick(20) ? what : nullptr;
                        As<ScriptObject*>(set(*op, u"Player")) = nullptr, As<ScriptObject*>(set(*op, u"Capture2D")) = nullptr;
                        real(*op, u"LookAtTime", float(Pick(4)) * 0.2f), real(*op, u"ZoomRatio", float(Pick(100)));
                        As<bool>(set(*op, u"MustZoom")) = Pick(4) == 0;
                        const ObjectVariable& range = *variable(*op->type, u"RangeNew");
                        const float sizes[] = { 100.0f + float(Pick(900)), 40.0f + float(Pick(320)), 800.0f + float(Pick(1500)), 20.0f + float(Pick(340)), 50.0f + float(Pick(800)) };
                        std::memcpy(put(*op, range, false), sizes, sizeof sizes);
                        if (ScriptObject* lamp = nullptr; person)
                        {
                            for (ScriptObject* o : m_live[kind(u"SHGame.SHInventory_GadgetFlashUV")])
                                if (m_to_guest.contains(o) && (!lamp || Pick(2)))
                                    lamp = o;
                            if (lamp)
                            {
                                As<bool>(set(*lamp, u"m_Enabled")) = Pick(4) != 0;
                                *set(*lamp, u"LightState") = std::byte(Pick(6) ? (from == 5 ? 2 : 1) : Pick(3));
                                if (!As<ScriptObject*>(lamp->data + variable(*lamp->type, u"m_Mesh")->offset))
                                    As<ScriptObject*>(set(*lamp, u"m_Mesh")) = live(kind(u"Engine.SkeletalMeshComponent"));
                                if (ScriptObject* hands = As<ScriptObject*>(person->data + variable(*person->type, u"m_InventoryController")->offset); hands && Pick(4))
                                {
                                    const ObjectVariable& points = *variable(*hands->type, u"m_AttachPoints");
                                    if (ScriptArray& list = As<ScriptArray>(put(*hands, points, true)); list.count)
                                        As<ScriptObject*>(list.data + variable(*points.element->structure, u"m_Item")->offset) = lamp;
                                }
                                else if (ScriptObject* bag = As<ScriptObject*>(person->data + variable(*person->type, u"m_InventoryManager")->offset))
                                {
                                    const ObjectVariable& slots = *variable(*bag->type, u"m_Slots");
                                    ScriptArray& list = As<ScriptArray>(put(*bag, slots, true));
                                    if (!list.count)
                                        Native::ResizeArray(*slots.element, list, 1);
                                    As<ScriptObject*>(list.data + size_t(list.count - 1) * slots.element->element_size + variable(*slots.element->structure, u"m_Item")->offset) = lamp;
                                }
                            }
                        }
                        if (camera && other && Pick(3) == 0)
                        {
                            const ObjectVariable& view = *variable(*camera->type, u"ViewTarget");
                            As<ScriptObject*>(put(*camera, view, true) + variable(*view.structure, u"Target")->offset) = other;
                            real(*other, u"FOVAngle", 30.0f + float(Pick(60))), real(*other, u"MinZoomAngle", 30.0f), real(*other, u"MaxZoomAngle", 90.0f);
                        }
                        for (ScriptObject* eye : { person, camera, other, watch })
                            if (eye && what && eye != what) // somewhere around the thing, and turned towards it more or less
                            {
                                const Native::Vector middle = As<Native::Vector>(what->data + variable(*what->type, u"Location")->offset);
                                const auto away = [&](float size) { return float(int32_t(Pick(2000)) - 1000) * size; };
                                const float x = away(1.0f), y = away(1.0f), z = away(0.6f);
                                As<Native::Vector>(set(*eye, u"Location")) = { middle.x + x, middle.y + y, middle.z + z };
                                const int32_t turns[] = { int32_t(Pick(6000)) - 3000, int32_t(std::atan2(-y, -x) * 10430.378f) + int32_t(Pick(20000)) - 10000, 0 };
                                std::memcpy(set(*eye, u"Rotation"), turns, sizeof turns);
                            }
                    }
                    std::vector<std::u16string> exits; // of a step whose template has no inputs and exits
                    if (op->type->id == kind(u"SHGame.SeqAct_StaticCamera"))
                    {
                        const auto set = [&](ScriptObject& o, const char16_t* name) { return put(o, *variable(*o.type, name), false); };
                        const auto inside = [&](std::byte* at, const ObjectVariable& v, const char16_t* name) { return at + variable(*v.structure, name)->offset; };
                        const uint8_t state = uint8_t(Pick(3) ? 0 : Pick(6));
                        As<uint8_t>(set(*op, u"State")) = state, As<uint8_t>(set(*op, u"PendingState")) = Pick(3) ? state : uint8_t(Pick(6)), As<uint8_t>(set(*op, u"Mode")) = uint8_t(state ? Pick(4) : 0);
                        As<bool>(set(*op, u"bCaptureInput")) = Pick(12) == 0, As<bool>(set(*op, u"bHidePlayerPawn")) = Pick(2) != 0;
                        As<float>(set(*op, u"AutoDeactivateDelay")) = Pick(2) ? float(Pick(20)) * 0.01f : 0.0f;
                        const ObjectVariable& picture = *variable(*op->type, u"PostProcess");
                        As<ScriptObject*>(inside(put(*op, picture, false), picture, u"Chain")) = nullptr;
                        // A camera to look through, which another step may look through already
                        ScriptObject *camera = live(kind(u"SHGame.SHPlayerCamera")), *through = live(kind(u"SHGame.SHCameraActor"));
                        if (!through)
                            for (ScriptObject* o : m_defaults)
                                if (o->type->id == kind(u"SHGame.SHCameraActor") && m_to_guest.contains(o))
                                    through = o;
                        if (Pick(3) == 0)
                            through = Pick(2) ? live(kind(u"Engine.Actor")) : nullptr;
                        As<ScriptObject*>(set(*op, u"Observer")) = through;
                        if (through && m_program.IsA(through->type->id, kind(u"SHGame.SHCameraActor")))
                            for (const char16_t* name : { u"bUseBlendOutType", u"bUseBlendInType", u"bResetPlayerCamera", u"bSetCameraActorAnglesToPlayerCamera", u"BlendOutTimeFromPlayerCamera", u"BlendOutExponent", u"BlendOutType", u"BlendInType", u"BlendInTimeToPlayerCamera", u"BlendInExponent",
                                                          u"HoldTime", u"ResetPlayerCameraHorAngle", u"ResetPlayerCameraVerAngle" })
                                if (const ObjectVariable* v = variable(*through->type, name); v && Pick(2))
                                    choose(choose, *v, put(*through, *v, false), 0);
                        if (camera && through && Pick(2))
                        {
                            const ObjectVariable& v = *variable(*camera->type, u"CameraActors");
                            ScriptArray& list = As<ScriptArray>(put(*camera, v, false));
                            Native::ResizeArray(*v.element, list, int32_t(Pick(4)));
                            for (int32_t i = 0; i < list.count; i++)
                            {
                                std::byte* const at = list.data + size_t(i) * v.element->element_size;
                                for (const char16_t* number : { u"Weight", u"TargetWeight", u"BlendTime2Go" })
                                    As<float>(at + variable(*v.element->structure, number)->offset) = float(Pick(3)) * 0.5f;
                                As<ScriptObject*>(at + variable(*v.element->structure, u"CameraActor")->offset) = Pick(3) && m_program.IsA(through->type->id, kind(u"Engine.CameraActor")) ? through : nullptr;
                            }
                        }
                        if (camera)
                            As<bool>(set(*camera, u"bCameraStateFrozen")) = Pick(6) == 0;
                        const auto part_of = [&](ScriptObject* o, const char16_t* name) { return o ? As<ScriptObject*>(o->data + variable(*o->type, name)->offset) : nullptr; };
                        if (through && m_program.IsA(through->type->id, kind(u"SHGame.SHCameraActor")))
                        {
                            const int32_t turn[] = { int32_t(Pick(20000)), int32_t(Pick(60000)), int32_t(Pick(2)) * 100 };
                            std::memcpy(set(*through, u"Rotation"), turn, sizeof turn);
                            for (const char16_t* name : { u"AudioComponent_TurnRight", u"AudioComponent_TurnLeft", u"AudioComponent_TurnUp", u"AudioComponent_TurnDown", u"AudioComponent_ZoomIn", u"AudioComponent_ZoomOut" })
                                if (ScriptObject* sound = Pick(3) ? nullptr : live(kind(u"Engine.AudioComponent")))
                                {
                                    As<ScriptObject*>(set(*through, name)) = sound;
                                    As<bool>(set(*sound, u"bWasPlaying")) = Pick(3) != 0, As<bool>(set(*sound, u"bFinished")) = Pick(3) == 0;
                                    As<ScriptObject*>(set(*sound, u"SoundCue")) = Pick(5) ? live(kind(u"Engine.SoundCue")) : nullptr;
                                }
                        }
                        if (ScriptObject* player = live(kind(u"SHGame.SHPlayerController")))
                            As<bool>(set(*player, u"bCinematicMode")) = Pick(2) != 0;
                        // What the player's person is made of, for its fading
                        if (ScriptObject *person = live(kind(u"SHGame.SHPlayerPawn")), *fading = part_of(person, u"DitherEffect"); fading && m_to_guest.contains(fading))
                            for (ScriptObject* o : { fading, part_of(person, u"Mesh") })
                                if (o && Pick(2))
                                {
                                    const ObjectVariable& v = *variable(*o->type, u"Materials");
                                    ScriptArray& list = As<ScriptArray>(put(*o, v, false));
                                    Native::ResizeArray(*v.element, list, int32_t(Pick(4)));
                                    for (int32_t i = 0; i < list.count; i++)
                                        reinterpret_cast<ScriptObject**>(list.data)[i] = live(kind(u"Engine.MaterialInstanceConstant"));
                                }
                        // Its films, and one that is under way
                        const bool without = Pick(3) == 0;
                        std::vector<std::u16string> films_named{ u"Film" };
                        for (const char16_t* name : { u"EntryCameraAnims", u"LeaveCameraAnims" })
                        {
                            const ObjectVariable& v = *variable(*op->type, name);
                            ScriptArray& list = As<ScriptArray>(put(*op, v, false));
                            Native::ResizeArray(*v.element, list, without || Pick(2) ? 0 : int32_t(Pick(4)));
                            for (int32_t i = 0; i < list.count; i++)
                            {
                                std::byte* const at = list.data + size_t(i) * v.element->element_size;
                                As<ScriptObject*>(at + variable(*v.element->structure, u"CameraAnim")->offset) = Pick(5) ? live(kind(u"Engine.CameraAnim")) : nullptr;
                                if (ScriptObject* film = As<ScriptObject*>(at + variable(*v.element->structure, u"CameraAnim")->offset); film && films_named.size() < 3)
                                    films_named.push_back(m_world.Names().Text(As<Native::ScriptName>(film->data + variable(*film->type, u"Name")->offset)));
                                for (const char16_t* number : { u"Duration", u"BlendInTime", u"BlendOutTime" })
                                    As<float>(at + variable(*v.element->structure, number)->offset) = Pick(3) ? float(Pick(10)) * 0.1f : 0.0f;
                            }
                        }
                        const ObjectVariable& films = *variable(*op->type, u"AnimData");
                        std::byte* const under_way = put(*op, films, false);
                        if (state && camera && Pick(2))
                        {
                            As<ScriptObject*>(inside(under_way, films, u"Camera")) = Pick(5) ? camera : nullptr;
                            // Mostly one of the camera's own that wait to be used
                            const ScriptArray& own = As<ScriptArray>(camera->data + variable(*camera->type, u"FreeAnims")->offset);
                            ScriptObject* film = own.count && Pick(4) ? reinterpret_cast<ScriptObject**>(own.data)[Pick(uint32_t(own.count))] : live(kind(u"Engine.CameraAnimInst"));
                            As<ScriptObject*>(inside(under_way, films, u"Inst")) = film;
                            if (film)
                                As<bool>(set(*film, u"bFinished")) = Pick(2) != 0;
                            if (Pick(3) == 0) // with others to come
                                Native::CopyValue(*variable(*films.structure, u"Stack"), inside(under_way, films, u"Stack"), puts[puts.size() - (film ? 3 : 2)].value->data);
                            As<std::u16string>(inside(under_way, films, u"Group")) = Pick(2) ? u"Entry Anims" : u"Leave Anims", As<std::u16string>(inside(under_way, films, u"Name")) = Pick(3) ? u"Film" : u"";
                        }
                        // Its exits, in groups: when it shows and ends, and when films begin and end
                        const ObjectVariable& groups = *variable(*op->type, u"Groups");
                        ScriptArray& list = As<ScriptArray>(put(*op, groups, false));
                        Native::ResizeArray(*groups.element, list, Pick(8) ? 3 : int32_t(Pick(3)));
                        exits = { u"Activated", u"Finished" };
                        for (int32_t i = 0; i < list.count; i++)
                        {
                            const auto part = [&](const char16_t* name) { return list.data + size_t(i) * groups.element->element_size + variable(*groups.element->structure, name)->offset; };
                            As<std::u16string>(part(u"m_Name")) = i == 0 ? u"Camera" : (i == 1) == (Pick(4) != 0) ? u"entry anims" : u"Leave Anims";
                            As<int32_t>(part(u"m_ILinksNum")) = i == 0 ? 2 : 0;
                            As<int32_t>(part(u"m_OLinkFirst")) = i == 0 ? 0 : int32_t(exits.size());
                            if (i)
                                for (const std::u16string& film : films_named)
                                    if (Pick(4))
                                        exits.push_back(film + (Pick(2) ? u" Start" : u" start")), exits.push_back(film + u" Stop");
                            As<int32_t>(part(u"m_OLinksNum")) = i == 0 ? int32_t(Pick(8) ? 2 : Pick(3)) : int32_t(exits.size()) - As<int32_t>(part(u"m_OLinkFirst"));
                        }
                    }
                    if (op->type->id == kind(u"SHGame.SeqAct_PlayerCamera"))
                    {
                        const auto modes = [&](const char16_t* parent) {
                            std::vector<ScriptObject*> r;
                            for (ScriptObject* o : m_defaults)
                                if (m_world.IsClassDefault(*o) && m_program.IsA(o->type->id, kind(parent)))
                                    if (ScriptObject* c = m_world.Refer(o->type->id.package, o->type->id.object); m_to_guest.contains(c))
                                        r.push_back(c);
                            return r;
                        };
                        const auto all = modes(u"SHGame.CameraMode");
                        for (const char16_t* name : { u"CameraMode", u"PreviousCameraMode" })
                            As<ScriptObject*>(put(*op, *variable(*op->type, name), false)) = !all.empty() && (name[0] == u'C' || Pick(3) == 0) ? all[Pick(uint32_t(all.size()))] : nullptr;
                        if (ScriptObject* camera = live(kind(u"SHGame.SHPlayerCamera"))) // its state, too
                            for (const char16_t* name : { u"bCameraStateFrozen", u"bZoomEnabled", u"bOtherWorld", u"CameraOffsetModifier" })
                                if (const ObjectVariable* v = variable(*camera->type, name); v && Pick(2))
                                {
                                    if (std::byte* at = put(*camera, *v, false); v->type == VariableType::Bool)
                                        As<bool>(at) = Pick(3) == 0;
                                    else
                                        As<float>(at) = Pick(2) ? 1.0f : 1.7f;
                                }
                        // Every kind of path: the title's level has only one of them, so the templates of the others borrow a path.
                        std::vector<ScriptObject*> paths, borrowed;
                        for (ScriptObject* path : m_live[kind(u"SHGame.CameraModePath")])
                            if (m_to_guest.contains(path))
                                paths.push_back(path);
                        borrowed = paths;
                        for (ScriptObject* o : m_defaults)
                            if (m_world.IsClassDefault(*o) && m_program.IsA(o->type->id, kind(u"SHGame.CameraModePath")) && m_to_guest.contains(o) && !borrowed.empty())
                            {
                                const ObjectVariable& v = *variable(*o->type, u"CameraPath");
                                As<ScriptObject*>(put(*o, v, false)) = As<ScriptObject*>(borrowed[Pick(uint32_t(borrowed.size()))]->data + v.offset);
                                paths.push_back(o);
                            }
                        for (ScriptObject* path : paths)
                            for (const char16_t* name : { u"bUseRotationFromAnim", u"bLimitCameraRotation", u"bSetPlayerCameraRotation", u"HoldDistance", u"TargetPointOffset", u"RotationUpLimit", u"RotationLeftLimit", u"RotationDownLimit", u"RotationRightLimit" })
                                if (const ObjectVariable* v = variable(*path->type, name); v && Pick(3) == 0)
                                    choose(choose, *v, put(*path, *v, false), 0);
                        for (ScriptObject* path : paths) // so far away that a path is reached somewhere
                            if (const ObjectVariable* v = variable(*path->type, u"HoldDistance"); v && Pick(3))
                                As<float>(put(*path, *v, false)) = 50.0f + float(Pick(1000)) * (Pick(2) ? 1.5f : 20.0f);
                        // Moments on a path, which no path in these levels has
                        ScriptObject* moments = nullptr;
                        for (ScriptObject* o : m_defaults)
                            if (o->type->id == kind(u"Engine.InterpTrackEvent") && m_world.IsClassDefault(*o))
                                moments = o;
                        std::set<ScriptObject*> groups;
                        for (ScriptObject* mode : borrowed)
                            if (ScriptObject* path = As<ScriptObject*>(mode->data + variable(*mode->type, u"CameraPath")->offset))
                                groups.insert(As<ScriptObject*>(path->data + variable(*path->type, u"CameraPathInterpGroup")->offset));
                        if (ScriptObject* group = groups.empty() ? nullptr : *groups.begin(); group && moments && m_to_guest.contains(group) && m_to_guest.contains(moments) && Pick(4))
                        {
                            const ObjectVariable &tracks = *variable(*group->type, u"InterpTracks"), &events = *variable(*moments->type, u"EventTrack");
                            ScriptArray& all = As<ScriptArray>(put(*group, tracks, true));
                            const float last = 20.0f;
                            std::vector<float> times;
                            for (int32_t i = 0; i < all.count; i++)
                                if (ScriptObject* track = reinterpret_cast<ScriptObject**>(all.data)[i]; track && m_program.IsA(track->type->id, kind(u"Engine.InterpTrackMove")))
                                {
                                    const ObjectVariable& curve = *variable(*track->type, u"PosTrack");
                                    const ObjectVariable& points = *variable(*curve.structure, u"Points");
                                    ScriptArray& of = As<ScriptArray>(put(*track, curve, true) + points.offset);
                                    if (ScriptObject* person = live(kind(u"SHGame.SHPlayerPawn")); person && Pick(4)) // around the player
                                    {
                                        const Native::Vector middle = As<Native::Vector>(person->data + variable(*person->type, u"Location")->offset);
                                        const int32_t before = of.count;
                                        Native::ResizeArray(*points.element, of, 1 + int32_t(Pick(6)));
                                        for (int32_t k = 0; k < of.count; k++)
                                        {
                                            std::byte* const at = of.data + size_t(k) * points.element->element_size;
                                            const auto part = [&](const char16_t* name) { return at + variable(*points.element->structure, name)->offset; };
                                            const auto away = [&](float from) { return from + float(int32_t(Pick(1200)) - 600); };
                                            As<Native::Vector>(part(u"OutVal")) = Pick(8) || !k ? Native::Vector{ away(middle.x), away(middle.y), away(middle.z) } : As<Native::Vector>(part(u"OutVal") - points.element->element_size);
                                            if (k >= before || k)
                                                As<float>(part(u"InVal")) = As<float>(part(u"InVal") - (k ? points.element->element_size : 0)) + 0.5f + float(Pick(100)) * 0.03f;
                                        }
                                        if (ScriptObject* camera = live(kind(u"SHGame.SHPlayerCamera")); camera && Pick(2)) // and the paths are at a distance that they reach
                                            for (ScriptObject* path : paths)
                                                if (const ObjectVariable* v = variable(*path->type, u"HoldDistance"))
                                                    As<float>(put(*path, *v, false)) = 50.0f + float(Pick(600));
                                    }
                                    for (int32_t k = 0; k < of.count; k++)
                                        if (Pick(3))
                                            times.push_back(As<float>(of.data + size_t(k) * points.element->element_size + variable(*points.element->structure, u"InVal")->offset) + (Pick(4) ? 0.0f : 0.0005f));
                                }
                            if (Pick(4) == 0)
                                times.push_back(last);
                            if (Pick(3))
                            {
                                Native::ResizeArray(*tracks.element, all, all.count + 1);
                                reinterpret_cast<ScriptObject**>(all.data)[all.count - 1] = moments;
                            }
                            ScriptArray& list = As<ScriptArray>(put(*moments, events, false));
                            Native::ResizeArray(*events.element, list, int32_t(times.size()));
                            for (size_t i = 0; i < times.size(); i++)
                                As<float>(list.data + i * events.element->element_size + variable(*events.element->structure, u"Time")->offset) = times[i];
                        }
                        if (ScriptObject* person = live(kind(u"SHGame.SHPlayerPawn"))) // somebody to struggle with
                            As<ScriptObject*>(put(*person, *variable(*person->type, u"Contest_Enemy"), false)) = Pick(4) ? live(kind(u"SHGame.SHPawn")) : nullptr;
                        if (!paths.empty() && Pick(3))
                            for (const char16_t* name : { u"CameraModePath", u"ActivatedCameraModePath" })
                                As<ScriptObject*>(put(*op, *variable(*op->type, name), false)) = Pick(4) ? paths[Pick(uint32_t(paths.size()))] : nullptr;
                        if (ScriptObject* camera = live(kind(u"SHGame.SHPlayerCamera"))) // between which views it is
                        {
                            const ScriptArray& own = As<ScriptArray>(camera->data + variable(*camera->type, u"CameraModes")->offset);
                            const auto any_mode = [&] { return own.count ? reinterpret_cast<ScriptObject**>(own.data)[Pick(uint32_t(own.count))] : nullptr; };
                            if (own.count && Pick(3) == 0)
                                As<ScriptObject*>(put(*camera, *variable(*camera->type, u"ActiveCameraMode"), false)) = any_mode();
                            for (const char16_t* name : { u"CameraBlendList", u"CameraPaths" })
                                if (own.count && Pick(3) == 0)
                                {
                                    const ObjectVariable& v = *variable(*camera->type, name);
                                    ScriptArray& list = As<ScriptArray>(put(*camera, v, false));
                                    Native::ResizeArray(*v.element, list, int32_t(name[6] == u'B' ? 4 + Pick(3) : Pick(4)));
                                    for (int32_t i = 0; i < list.count; i++)
                                    {
                                        std::byte* const at = list.data + size_t(i) * v.element->element_size;
                                        for (const char16_t* number : { u"Weight", u"TargetWeight", u"BlendTime2Go" })
                                            if (const ObjectVariable* n = variable(*v.element->structure, number))
                                                As<float>(at + n->offset) = float(Pick(3)) * 0.5f;
                                        As<ScriptObject*>(at + variable(*v.element->structure, u"CameraMode")->offset) = name[6] == u'B' ? any_mode() : paths.empty() ? nullptr : paths[Pick(uint32_t(paths.size()))];
                                    }
                                }
                        }
                    }
                    const auto member = [&](const ObjectVariable& list, std::byte* at, int32_t i, const char16_t* name) -> std::pair<const ObjectVariable&, std::byte*> {
                        const ObjectVariable& v = *variable(*list.element->structure, name);
                        return { v, As<ScriptArray>(at).data + size_t(i) * list.element->element_size + v.offset };
                    };
                    const ObjectVariable &inputs = *variable(*op->type, u"InputLinks"), &outputs = *variable(*op->type, u"OutputLinks"), &links = *variable(*op->type, u"VariableLinks");
                    {
                        std::byte* at = put(*op, inputs, true);
                        if (!exits.empty())
                            Native::ResizeArray(*inputs.element, As<ScriptArray>(at), 2);
                        const uint32_t count = uint32_t(As<ScriptArray>(at).count);
                        for (uint32_t i = 0; i < count; i++)
                            As<bool>(member(inputs, at, int32_t(i), u"bHasImpulse").second) = Pick(4) == 0;
                        if (count)
                            As<bool>(member(inputs, at, int32_t(Pick(count)), u"bHasImpulse").second) = true;
                        at = put(*op, outputs, true);
                        if (!exits.empty())
                        {
                            Native::ResizeArray(*outputs.element, As<ScriptArray>(at), int32_t(exits.size()));
                            for (size_t i = 0; i < exits.size(); i++)
                                As<std::u16string>(member(outputs, at, int32_t(i), u"LinkDesc").second) = exits[i];
                        }
                        if (const ObjectVariable* own = variable(*op->type, u"Indices"); own && Pick(2)) // a switch has more outputs than its class
                            if (const int32_t had = As<ScriptArray>(at).count; had > 0)
                            {
                                Native::ResizeArray(*outputs.element, As<ScriptArray>(at), had + int32_t(Pick(5)));
                                for (int32_t i = had; i < As<ScriptArray>(at).count; i++)
                                    Native::CopyValue(*outputs.element, As<ScriptArray>(at).data + size_t(i) * outputs.element->element_size, As<ScriptArray>(at).data);
                            }
                        for (int32_t i = 0; i < As<ScriptArray>(at).count; i++)
                        {
                            const auto [v, to] = member(outputs, at, i, u"Links");
                            Native::ResizeArray(*v.element, As<ScriptArray>(to), 0);
                            As<bool>(member(outputs, at, i, u"bDisabled").second) = Pick(8) == 0;
                        }
                    }
                    std::byte* const at_links = put(*op, links, true);
                    std::vector<ScriptObject*> donors;
                    for (int32_t i = 0; i < As<ScriptArray>(at_links).count; i++)
                    {
                        ScriptObject* expected = As<ScriptObject*>(member(links, at_links, i, u"ExpectedType").second);
                        const auto [v, to] = member(links, at_links, i, u"LinkedVariables");
                        Native::ResizeArray(*v.element, As<ScriptArray>(to), 0);
                        if (!expected || !expected->stored)
                            continue;
                        const Native::DefinitionId wants = m_program.Resolve(expected->stored.package, expected->stored.object);
                        for (uint32_t k = Pick(4) ? 1 + Pick(2) * Pick(3) : 0; k > 0; k--)
                        {
                            ScriptObject* donor = live(wants);
                            if (!donor && !Candidates(wants).empty())
                                donor = Candidates(wants)[0];
                            if (!donor || !m_to_guest.contains(donor))
                                continue;
                            const int32_t count = As<ScriptArray>(to).count;
                            Native::ResizeArray(*v.element, As<ScriptArray>(to), count + 1);
                            reinterpret_cast<ScriptObject**>(As<ScriptArray>(to).data)[count] = donor;
                            if (std::find(donors.begin(), donors.end(), donor) != donors.end())
                                continue;
                            donors.push_back(donor);
                            for (const char16_t* name : { u"FloatValue", u"IntValue", u"bValue", u"VectValue", u"StrValue", u"ObjValue", u"ObjList" })
                                if (const ObjectVariable* value = variable(*donor->type, name))
                                {
                                    std::byte* at = put(*donor, *value, false);
                                    if (name == std::u16string_view(u"bValue"))
                                        As<int32_t>(at) = int32_t(Pick(2));
                                    else
                                        choose(choose, *value, at, 0);
                                }
                        }
                    }
                    // Steps for people and places get some
                    if (op->type->id == kind(u"SHGame.SeqAct_Door"))
                        for (ScriptObject* donor : donors)
                            if (const ObjectVariable* value = variable(*donor->type, u"ObjValue"))
                            {
                                ScriptObject* const door = Pick(10) == 0 ? thing() : live(kind(u"SHGame.Door"));
                                As<ScriptObject*>(put(*donor, *value, false)) = door;
                                if (door && m_program.IsA(door->type->id, kind(u"SHGame.Door")))
                                    VaryDoor(*door, puts);
                            }
                    const bool people = op->type->id == kind(u"SHGame.SeqAct_TogglePawn");
                    if (const bool places = op->type->id == kind(u"SHGame.SeqAct_AP2SetActiveComponent"); people || places)
                    {
                        const auto whom = [&]() -> ScriptObject* { return Pick(8) == 0 ? thing() : live(kind(places ? u"SHGame.ActionPoint2" : Pick(3) ? u"SHGame.SHPawn" : u"Engine.Controller")); };
                        for (ScriptObject* donor : donors)
                            if (const ObjectVariable* value = variable(*donor->type, u"ObjValue"))
                                As<ScriptObject*>(put(*donor, *value, false)) = whom();
                        if (places)
                        {
                            As<int32_t>(put(*op, *variable(*op->type, u"m_CompIndex"), false)) = int32_t(Pick(8)) / 6 - (Pick(10) == 0);
                            for (ScriptObject* o : m_live[kind(u"SHGame.ActionPoint2")])
                                if (m_to_guest.contains(o))
                                {
                                    As<ScriptObject*>(put(*o, *variable(*o->type, u"m_CurrInteraction"), false)) = Pick(5) ? nullptr : live(kind(u"SHGame.SHInteraction"));
                                    if (const ObjectVariable& list = *variable(*o->type, u"m_CompList"); Pick(2) && As<ScriptArray>(o->data + list.offset).count == 1) // two parts
                                    {
                                        ScriptArray& parts = As<ScriptArray>(put(*o, list, true));
                                        Native::ResizeArray(*list.element, parts, 2);
                                        reinterpret_cast<ScriptObject**>(parts.data)[1] = *reinterpret_cast<ScriptObject**>(parts.data);
                                    }
                                }
                        }
                        else if (ScriptObject* one = live(kind(u"SHGame.SHPawn")); one && Pick(4)) // whom it does not have to put into the world again
                        {
                            const uint8_t type = uint8_t(*(one->data + variable(*one->type, u"CollisionType")->offset));
                            *put(*op, *variable(*op->type, u"CollisionType"), false) = std::byte(type);
                            As<float>(put(*op, *variable(*op->type, u"Radius"), false)) = Pick(3) ? float(Pick(6000)) : -1.0f;
                            for (ScriptObject* o : m_live[kind(u"SHGame.SHPawn")])
                                if (m_to_guest.contains(o))
                                    As<bool>(put(*o, *variable(*o->type, u"bHidden"), false)) = Pick(3) == 0;
                        }
                    }
                    VaryGameStep(*op, Plain(m_program.Path(op->type->id)), donors, put, live, thing);
                    if (op->type->id == kind(u"SHGame.SeqAct_AreKeywordsDefined"))
                    {
                        static constexpr const char16_t* kWords[] = { u"Trigger", u"None", u"Location", u"Actor", u"Player" };
                        for (const char16_t* name : { u"Keywords", u"UserKeywords" })
                        {
                            ScriptArray& list = As<ScriptArray>(put(*op, *variable(*op->type, name), false));
                            Native::ResizeArray(*variable(*op->type, name)->element, list, int32_t(Pick(4)));
                            for (int32_t i = 0; i < list.count; i++)
                                reinterpret_cast<ScriptName*>(list.data)[i] = m_machine.NameFrom(kWords[Pick(5)]);
                        }
                        ScriptArray& out = As<ScriptArray>(put(*op, outputs, true));
                        const int32_t count = 2 + int32_t(Pick(4));
                        const int32_t had = out.count;
                        Native::ResizeArray(*outputs.element, out, count);
                        for (int32_t i = 0; i < count; i++)
                        {
                            if (i >= had && had)
                                Native::CopyValue(*outputs.element, out.data + size_t(i) * outputs.element->element_size, out.data);
                            As<std::u16string>(member(outputs, reinterpret_cast<std::byte*>(&out), i, u"LinkDesc").second) = i ? kWords[Pick(5)] : u"No match!";
                            As<bool>(member(outputs, reinterpret_cast<std::byte*>(&out), i, u"bHasImpulse").second) = Pick(3) == 0;
                            As<bool>(member(outputs, reinterpret_cast<std::byte*>(&out), i, u"bDisabled").second) = Pick(8) == 0;
                        }
                        const ObjectVariable& groups = *variable(*op->type, u"Groups");
                        ScriptArray& all = As<ScriptArray>(put(*op, groups, false));
                        Native::ResizeArray(*groups.element, all, Pick(10) ? 1 : 0);
                        if (all.count)
                            As<int32_t>(member(groups, reinterpret_cast<std::byte*>(&all), 0, u"m_OLinksNum").second) = count - int32_t(Pick(3) == 0);
                    }
                    LoadingFilms films;
                    ScriptObject* const engine = m_engine.engine;
                    const bool of_loading = op->type->id == kind(u"OurEngine.SeqAct_LoadingScreen") && engine && m_to_guest.contains(engine);
                    const bool of_travel = cls.ends_with("SeqAct_ChapterTravel"), of_films = of_loading || of_travel || cls.ends_with("SeqAct_PlayFullscreenMovie");
                    if (of_films && !of_loading)
                        films.plays = Pick(3) == 0, films.go_on = Pick(2) != 0, films.known = { u"SomeFilm", u"SHSuper", u"shsuper", u"SHEntry" };
                    if (cls.ends_with("SeqAct_PlayFullscreenMovie"))
                    {
                        const auto now = [&](const char16_t* name) { return put(*op, *variable(*op->type, name), false); };
                        As<std::u16string>(now(u"MovieName")) = Pick(3) ? u"SomeFilm" : Pick(2) ? u"" : u"Other";
                        *reinterpret_cast<uint8_t*>(now(u"MovieMode")) = uint8_t(Pick(3) ? 0 : Pick(5));
                        As<int32_t>(now(u"Loops")) = int32_t(Pick(3)), As<int32_t>(now(u"SkipFrames")) = int32_t(Pick(3));
                        As<float>(now(u"DelayInSeconds")) = float(Pick(4)) * 0.5f;
                    }
                    if (of_loading)
                    {
                        const ObjectVariable& address = *variable(*engine->type, u"LastURL");
                        std::byte* const at = put(*engine, address, false);
                        As<std::u16string>(at + variable(*address.structure, u"Map")->offset) = Pick(6) ? u"SomeLevel" : u"";
                        const ObjectVariable& options = *variable(*address.structure, u"Op");
                        ScriptArray& all = As<ScriptArray>(at + options.offset);
                        Native::ResizeArray(*options.element, all, int32_t(Pick(4)));
                        for (int32_t i = 0; i < all.count; i++)
                        {
                            static constexpr const char16_t* kOptions[] = { u"chapter=2", u"Chapter=Two", u"chapter=", u"chapter", u"chapters=3", u"Name=chapter=4", u"" };
                            reinterpret_cast<std::u16string*>(all.data)[i] = kOptions[Pick(uint32_t(std::size(kOptions)))];
                        }
                        for (const char16_t* name : { u"SomeLevel.2", u"SomeLevel.Two", u"SomeLevel", u"CommonLoader", u"" })
                            if (Pick(2))
                                films.known.push_back(name);
                        films.plays = Pick(3) == 0, films.go_on = Pick(2) != 0;
                        if (ScriptObject* const device = m_engine.audio; device && m_to_guest.contains(device)) // indoors or out, for a while
                            for (const char16_t* name : { u"InteriorStartTime", u"InteriorEndTime", u"ExteriorEndTime", u"InteriorLPFEndTime", u"ExteriorLPFEndTime", u"InteriorVolumeInterp", u"InteriorLPFInterp", u"ExteriorVolumeInterp", u"ExteriorLPFInterp" })
                            {
                                const ObjectVariable& v = *variable(*device->type, name);
                                choose(choose, v, put(*device, v, false), 0);
                            }
                    }
                    m_small_numbers = false;
                    const float seconds = round % 3 ? 0.033f : 0.6f;
                    const uint32_t again = Pick(6), input = Pick(4);
                    // Which outputs it fires is only seen by what follows them: here the step itself, much later, so that the graph's list of waiting steps tells.
                    const auto chosen = [&](const ObjectVariable& v) { return std::find_if(puts.rbegin(), puts.rend(), [&](const Put& p) { return p.object == op && p.variable == &v; })->value->data; };
                    std::byte* const at_inputs = chosen(inputs);
                    std::byte* const at_outputs = chosen(outputs);
                    if (As<ScriptArray>(at_inputs).count == 0)
                        Native::ResizeArray(*inputs.element, As<ScriptArray>(at_inputs), 1);
                    if (const int32_t count = As<ScriptArray>(at_inputs).count)
                        for (int32_t i = 0; i < As<ScriptArray>(at_outputs).count; i++)
                        {
                            const auto [v, to] = member(outputs, at_outputs, i, u"Links");
                            Native::ResizeArray(*v.element, As<ScriptArray>(to), 1);
                            As<ScriptObject*>(member(v, to, 0, u"LinkedOp").second) = op;
                            As<int32_t>(member(v, to, 0, u"InputLinkIdx").second) = i % count;
                            As<float>(member(outputs, at_outputs, i, u"ActivateDelay").second) = 1000.0f + 10.0f * float(i);
                        }
                    const std::vector<GadgetWork> work = cls.ends_with("SeqAct_AddInventory_Gadget") ? PlanGadgetWork() : std::vector<GadgetWork>{};
                    const bool wet = cls.ends_with("SeqAct_ToggleSceneRain") || cls.ends_with("SeqAct_ToggleWeatherSystem");
                    const std::vector<WeatherWork> weather = wet || cls.ends_with("SeqAct_ToggleSceneLightning") ? PlanWeatherWork(wet) : std::vector<WeatherWork>{};
                    const auto native = [&] {
                        m_engine.cameras.clear();
                        m_machine.Use(op), m_machine.Use(graph), m_machine.Use(info);
                        PutNatively(puts);
                        if (of_loading) // sounds are quieter than they are meant to be
                            for (auto& [name, sound] : m_engine.mixer.now)
                                sound.volume = 0.25f;
                        const auto list = [&](const char16_t* name) -> std::pair<const ObjectVariable&, ScriptArray&> {
                            const ObjectVariable& v = *variable(*graph->type, name);
                            return { *v.element, As<ScriptArray>(graph->data + v.offset) };
                        };
                        for (const char16_t* name : { u"ActiveSequenceOps", u"DelayedActivatedOps", u"NestedSequences" })
                            Native::ResizeArray(list(name).first, list(name).second, 0);
                        const auto [element, next] = list(u"ActiveSequenceOps");
                        Native::InsertInArray(element, next, 0, 1);
                        As<ScriptObject*>(next.data) = op;
                        As<bool>(graph->data + variable(*graph->type, u"bEnabled")->offset) = true;
                        for (uint32_t k = 0; k < 4; k++)
                        {
                            if (std::byte* at = op->data + inputs.offset; k == again && int32_t(input) < As<ScriptArray>(at).count)
                                As<bool>(member(inputs, at, int32_t(input), u"bHasImpulse").second) = true;
                            As<float>(info->data + variable(*info->type, u"TimeSeconds")->offset) += seconds;
                            Native::UpdateSequence(m_machine, m_engine, *graph, seconds);
                        }
                        if (ScriptObject* const picture = !wet ? nullptr : Native::Field<ScriptObject*>(m_machine, *m_machine.Use(m_world.Find(u"OurEngine.Default__WetLensPostProcessEffect")), u"RenderTarget"))
                            Native::Inside(m_machine, *m_machine.Use(picture), u"Resource").Get<int32_t>(u"Dummy") = 0; // see below
                        WorkGadgetNatively(work, *info);
                        WorkWeatherNatively(weather, *op, *info, *graph);
                    };
                    LoadingFilms own = films;
                    const bool of_chapter = cls.find("SeqAct_Chapter") != std::string::npos;
                    std::vector<uint32_t> heard; // sounds that are played now, as guest addresses of their components
                    if (of_chapter)
                    {
                        g_ticks = (uint64_t(1) << 30) + Pick(1u << 30);
                        const double seconds_now = double(*g_ticks) * std::bit_cast<double>(uint64_t(Read32(0x83798748)) << 32 | Read32(0x8379874C));
                        m_engine.chapter = { int32_t(Pick(5)), Pick(2) != 0, Pick(2) != 0, 0.0, [seconds_now] { return seconds_now; } };
                        m_engine.heard.clear();
                        for (uint32_t i = Pick(4); i > 0; i--)
                            if (ScriptObject* const sound = live(kind(u"Engine.AudioComponent")); sound && m_to_guest.contains(sound))
                                m_engine.heard.push_back(sound), heard.push_back(m_to_guest.at(sound));
                        m_engine.saved.present.assign(Pick(3), ScriptName{});
                    }
                    constexpr uint32_t kWorldOfAll = 0x837AA1FC; // -31877:-24068
                    const auto call_with = [&](uint32_t function, uint32_t a, uint32_t b) {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = a, ctx.r4.u64 = b;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                    };
                    // Saving and loading, which RunSavedGames and RunLoads follow to the end
                    const bool of_saves = cls.ends_with("SeqAct_ChapterTravel") || cls.ends_with("SeqAct_SHLoadGame");
                    std::u16string fetched, stored;
                    bool own_silence = false;
                    if (of_saves)
                    {
                        Native::EngineState::SavedGames& s = m_engine.saved;
                        m_engine.setting_texts.clear(), m_engine.clear_up = false;
                        s.branch = int32_t(Pick(900)), s.branch_base = u"", s.named = Pick(300), s.made = int32_t(Pick(50));
                        s.now = [] { return Native::EngineState::SavedGames::Time{ int32_t(g_clock[0]), int32_t(g_clock[1]), int32_t(g_clock[2]), int32_t(g_clock[3]), int32_t(g_clock[4]), int32_t(g_clock[5]), int32_t(g_clock[6]), int32_t(g_clock[7]) }; };
                        s.owner = [] { return std::u16string(u"00095EED00000001"); };
                        s.ready = [] { return g_room; }, s.stored = [] { return false; };
                        s.is_own = [](const std::u16string&) { return g_own_files; };
                        s.silence = [&] { own_silence = true; };
                        s.fetch = [&](const std::u16string& which) { fetched = which; };
                        s.store = [&](const std::u16string& as, const std::vector<std::byte>&) { stored = as; };
                        if (ScriptObject* const manager = Native::SaveManager(m_machine, m_engine))
                            if (ScriptObject* const list = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist")))
                            {
                                const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *list, u"List");
                                for (int32_t i = 0; i < all.count; i++)
                                {
                                    const Native::Members entry = Native::InList(m_machine, *list, u"List", all, i);
                                    s.parts.push_back({ entry.Get<int32_t>(u"save_type"), entry.Get<std::u16string>(u"Path"), std::vector<std::byte>(16) });
                                }
                            }
                        if (ScriptObject* const game = Native::GameOf(m_machine, m_engine))
                            m_engine.map_contents = MapContentsFrom(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker"));
                    }
                    const uint32_t named_before = m_engine.saved.named, made_before = uint32_t(m_engine.saved.made), branch_before = uint32_t(m_engine.saved.branch);
                    std::u16string their_setting;
                    const auto chapter_before = std::tuple(m_engine.chapter.entry, m_engine.chapter.arrives, m_engine.chapter.is_saved, uint32_t(m_engine.saved.present.size()));
                    g_films = films, g_no_films = of_films;
                    std::vector<uint32_t> shown_by_them, shown_by_us;
                    g_notices = cls.ends_with("SeqAct_ChangePawn") ? &shown_by_them : nullptr;
                    m_engine.show_notices = [&](ScriptObject& screen, float) { shown_by_us.push_back(uint32_t(Native::Inside(m_machine, screen, u"LayoutType").Get<int32_t>(u"PendingType"))); };
                    m_engine.loading_films.show = [&own](const std::u16string& film) { return own.Show(film); };
                    m_engine.loading_films.play = [&own](const std::u16string& film, bool again, int32_t skipped, bool may_skip) { return own.Show(film, again, uint32_t(skipped), may_skip); };
                    m_engine.loading_films.halt = [&own] { own.halted++; };
                    m_engine.loading_films.go_on = [&own] { own.halted += 100; };
                    m_engine.loading_films.plays = [&own] { return own.plays; };
                    m_engine.loading_films.stop = [&own](float after, bool to_the_end, bool at_once) { return own.End(after, to_the_end, at_once); };
                    std::pair<uint32_t, uint32_t> sources_before{};
                    const auto original = [&] {
                        const uint32_t at = m_to_guest.at(op), g = m_to_guest.at(graph), time = m_to_guest.at(info) + 916, next = Allocate(64);
                        PutInOriginal(puts);
                        uint32_t last_saved = 0, setting_before = 0;
                        if (of_saves)
                        {
                            g_written.clear(), g_asked = {};
                            Write32(0x837CE53C + 4, 0), Write32(0x83790144, named_before), Write32(0x83790178, made_before), Write32(0x837CE514, branch_before); // as in RunSavedGames
                            for (uint32_t i = 0; i < 12; i += 4)
                                Write32(0x837CE518 + i, 0);
                            Write32(Read32(kWorldOfAll) + 404, 0), g_no_maps = true;
                            const uint32_t files = ReaderForOriginal();
                            PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FE08) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = g_own_files; }; // 68: whether a file was made by who plays
                            Write32(Read32(files) + 68, 0x8302FE08), Write32(0x83790190, files);
                            if (ScriptObject* const settings = Native::SettingsOfPlayer(m_machine, m_engine))
                            {
                                const uint32_t list = m_to_guest.at(settings) + 64;
                                for (uint32_t i = 0; i < Read32(list + 4) && !last_saved; i++)
                                    if (Read32(Read32(list) + 24 * i + 4) == 54)
                                        last_saved = Read32(list) + 24 * i + 16, setting_before = Read32(last_saved);
                            }
                        }
                        if (of_chapter)
                        {
                            const auto& [entry, arrives, is_saved, present] = chapter_before;
                            if (!Read32(0x83790190)) // the title screen has none yet
                                Write32(0x83790190, ReaderForOriginal());
                            Write32(0x837ABD2C, arrives), Write32(0x837ABD34, is_saved), Write32(0x837ABD38, uint32_t(entry)), Write32(0x837ABD40, 0), Write32(0x837ABD44, 0);
                            Write32(0x837CE530, Allocate(32)), Write32(0x837CE534, present), Write32(0x837CE538, 4);
                            if (m_engine.audio && m_to_guest.contains(m_engine.audio))
                            {
                                const uint32_t sources = Allocate(4 * uint32_t(heard.size()) + 4), device = m_to_guest.at(m_engine.audio);
                                for (uint32_t i = 0; i < heard.size(); i++)
                                {
                                    const uint32_t source = Allocate(32), wave = Allocate(32);
                                    Write32(sources + 4 * i, source), Write32(source + 8, wave), Write32(source + 12, 1), Write32(wave + 8, heard[i]);
                                }
                                sources_before = { Read32(device + 104), Read32(device + 108) };
                                Write32(device + 104, sources), Write32(device + 108, uint32_t(heard.size()));
                            }
                        }
                        if (of_loading && m_engine.audio && m_to_guest.contains(m_engine.audio))
                        {
                            const uint32_t now = m_to_guest.at(m_engine.audio) + 332, bits = Read32(now + 28) ? Read32(now + 28) : now + 12;
                            for (uint32_t i = 0; i < Read32(now + 4); i++)
                                if (Read32(bits + 4 * (i / 32)) >> (i % 32) & 1)
                                    Write32(Read32(now) + 44 * i + 8, 0x3E800000);
                        }
                        if (ScriptObject* const lens = !wet ? nullptr : m_world.Find(u"OurEngine.Default__WetLensPostProcessEffect"); lens && m_to_guest.contains(lens))
                            if (const uint32_t picture = Read32(m_to_guest.at(lens) + 104)) // no thread draws here that the original could wait for (82A14B68)
                                Write32(picture + 188, 0);
                        Write32(g + 260 + 4, 0), Write32(g + 236 + 4, 0);
                        Write32(next, at);
                        Write32(g + 224, next), Write32(g + 224 + 4, 1), Write32(g + 224 + 8, 16);
                        Write32(g + 272, Read32(g + 272) | 0x80000000);
                        uint32_t failed = 0;
                        for (uint32_t k = 0; k < 4 && !failed; k++)
                        {
                            if (k == again && input < Read32(at + 148))
                                Write32(Read32(at + 144) + 40 * input + 12, Read32(Read32(at + 144) + 40 * input + 12) | 0x80000000);
                            float now = std::bit_cast<float>(Read32(time));
                            now += seconds;
                            Write32(time, std::bit_cast<uint32_t>(now));
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = g;
                            ctx.f1.f64 = seconds;
                            failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(g) + 380)));
                        }
                        failed = failed ? failed : WorkGadgetOfOriginal(work, m_to_guest.at(info));
                        failed = failed ? failed : WorkWeatherOfOriginal(weather, at, m_to_guest.at(info), g);
                        for (const uint32_t made : g_new_objects)
                            if (wet && GuestPath(Read32(made + 52)).ends_with(u".InstancedComponent"))
                                for (uint32_t i = 0; i < Read32(made + 104); i++)
                                    if (const uint32_t one = Read32(made + 100) + 96 * i; Read32(one + 84) == 0xFFFFFFFF) // not drawn yet
                                        Write32(one + 88, 0); // it leaves an actorInstanceIndex as it was on its stack
                        if (of_saves)
                        {
                            const uint32_t messages = g_warnings, done = Allocate(64);
                            const std::vector<Written> parts = g_written;
                            for (const Written& part : parts)
                                failed = failed ? failed : call_with(0x82C75100, part.callback, done);
                            g_warnings = messages, g_no_maps = false;
                        }
                        if (last_saved && Read32(last_saved) != setting_before)
                        {
                            for (uint32_t letter = Read32(last_saved); GuestMemory::Read16(letter); letter += 2)
                                their_setting += char16_t(GuestMemory::Read16(letter));
                            Write32(last_saved, setting_before);
                        }
                        if (sources_before.first)
                            Write32(m_to_guest.at(m_engine.audio) + 104, sources_before.first), Write32(m_to_guest.at(m_engine.audio) + 108, sources_before.second);
                        // The step for rain leaves the strength of the wind (WindStrength) and of the rain, and how wet people get (RainStrength, bUseWaterEffect, CharactersMaximumWetState,
                        // MaximumCharacterWatering) as they were on its stack; the native one takes 0.
                        if (cls.ends_with("SeqAct_ToggleSceneRain"))
                        {
                            const auto forget = [](uint32_t strength) {
                                if (const uint32_t v = Read32(strength); v == 0x837B0000 || v == 0x83730000 || v == 0x7F3FFCD0)
                                    Write32(strength, 0);
                            };
                            const uint32_t game = Read32(m_to_guest.at(info) + 1044), effects = game ? Read32(game + 1036) : 0;
                            if (effects)
                                forget(effects + 136);
                            if (const uint32_t wind = effects ? Read32(effects + 152) : 0)
                                forget(wind + 60 + 12), forget(wind + 76 + 12), forget(wind + 92 + 12);
                            for (const uint32_t made : g_new_objects)
                            {
                                const std::u16string kind = GuestPath(Read32(made + 52));
                                for (const uint32_t offset : kind.ends_with(u".SHSceneRainActor") ? std::vector<uint32_t>{ 468, 520 } : kind.ends_with(u".SHFxSceneRainSurfaceComponent") ? std::vector<uint32_t>{ 672 } : std::vector<uint32_t>{})
                                {
                                    forget(made + offset + 12), forget(made + offset + 48);
                                    if (Read32(made + offset + 44) & 0x7FFFFFFF) // bUseWaterEffect: one that was set has no other bits
                                        Write32(made + offset + 44, 0);
                                }
                            }
                        }
                        return failed;
                    };
                    std::string why;
                    m_unset_four = u"SHGame.PlayerAnimCache.m_AnimSetRecords"; // in no order
                    const int outcome = Both(cls, "round " + std::to_string(n), *op, round, why, native, original, [&](const Check&, const Differ& differ) {
                        CompareAnimSets(differ);
                        if (shown_by_them != shown_by_us)
                            differ("how often the notices are shown", std::to_string(shown_by_them.size()), std::to_string(shown_by_us.size()));
                        if (g_films != own)
                            differ("films over the whole screen", std::to_string(g_films.shown.size()) + " " + std::to_string(g_films.ended.size()), std::to_string(own.shown.size()) + " " + std::to_string(own.ended.size()));
                        if (of_saves)
                        {
                            if (const std::u16string own_setting = m_engine.setting_texts.empty() ? u"" : m_engine.setting_texts.begin()->second; their_setting != own_setting)
                                differ("the setting with the name of the file", Plain(their_setting), Plain(own_setting));
                            if (Read32(0x83790144) != m_engine.saved.named || Read32(0x83790178) != uint32_t(m_engine.saved.made))
                                differ("how many saved games there were", std::format("{} {}", Read32(0x83790144), Read32(0x83790178)), std::format("{} {}", m_engine.saved.named, m_engine.saved.made));
                            if ((Read32(Read32(kWorldOfAll) + 404) != 0) != m_engine.clear_up)
                                differ("whether what is not needed goes", std::to_string(Read32(Read32(kWorldOfAll) + 404)), std::to_string(m_engine.clear_up));
                            if (g_asked.silent != own_silence)
                                differ("whether all is silent", std::to_string(g_asked.silent), std::to_string(own_silence));
                        }
                        if (!of_chapter)
                            return;
                        const auto& way = m_engine.chapter;
                        const auto told = [&](const char* what, uint32_t theirs, uint32_t ours) {
                            if (theirs != ours)
                                differ(what, std::to_string(theirs), std::to_string(ours));
                        };
                        told("whether the next chapter is entered", Read32(0x837ABD2C), way.arrives), told("whether a chapter was chosen", Read32(0x837ABD30), m_engine.chapter_was_chosen);
                        told("whether the way there is saved", Read32(0x837ABD34), way.is_saved), told("the entry", Read32(0x837ABD38), uint32_t(way.entry));
                        told("when the last chapter was left", Read32(0x837ABD40), uint32_t(std::bit_cast<uint64_t>(way.since) >> 32)), told("and exactly", Read32(0x837ABD44), uint32_t(std::bit_cast<uint64_t>(way.since)));
                        told("the levels that are there", Read32(0x837CE530 + 4), uint32_t(m_engine.saved.present.size()));
                    });
                    g_notices = nullptr, m_engine.show_notices = nullptr, m_unset_four = nullptr, g_no_films = false, m_engine.loading_films = {}, g_ticks.reset(), m_engine.chapter = {}, m_engine.heard.clear();
                    if (of_chapter || of_saves)
                        m_engine.saved = {}, m_engine.saving = false;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                    if (outcome == 0 && bad == 1)
                        for (const Put& p : puts)
                            std::printf("    set: %s %s = %s\n", Plain(p.object->path).c_str(), Plain(m_world.Names().Text(p.variable->name.index)).c_str(), Show(*p.variable, p.value->data).c_str());
                }
                Report(cls.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }


        // What is done with the weather after a step about it
        struct WeatherWork
        {
            enum Kind
            {
                kTick,
                kStart,
                kStop,
                kForce,
                kVolumes,
                kBox,
                kWind,
                kCalm,
                kStrength,
                kPlay,
                kGraph,  // the level's script goes on
                kRain,   // the numbers are those of an SFxObject.SceneRainInfo
                kDry,
                kSound,  // a sound of the weather comes into the level
                kToggle, // one of these is switched
                kLeave,  // the part of one that sounds is taken off it
                kFall,   // a frame of each rain that there is
                kLook,   // the player looks somewhere else, or is where somebody else is
                kFog,    // there is fog around the curtains of rain
            } kind = kTick;
            float seconds = 0.0f;
            std::array<float, 28> numbers{};
            uint32_t which = 0;
            ScriptObject* thing = nullptr;
        };
        struct SoundGrade // SHGame.SHGradedAudioComponent.SoundGradeDefinition
        {
            float until;
            ScriptObject* cue;
            float volume, pitch;
        };
        std::vector<SoundGrade> m_grades;
        uint32_t m_sounds_that_left = 0;
        ScriptObject* m_grades_owner = nullptr;
        std::vector<WeatherWork> PlanWeatherWork(bool rain)
        {
            std::vector<WeatherWork> work;
            const auto part = [this] { return float(Pick(1000)) * 0.001f; };
            const auto any = [&](const char16_t* kind) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(kind)];
                ScriptObject* const one = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return one && m_to_guest.contains(one) ? one : nullptr;
            };
            m_grades.clear();
            for (uint32_t i = Pick(5); i > 0; i--)
                m_grades.push_back({ (m_grades.empty() ? 0.0f : m_grades.back().until) + 0.4f * part(), Pick(6) ? any(u"Engine.SoundCue") : nullptr, 2.0f * part(), 0.5f + part() });
            m_grades_owner = any(Pick(2) ? u"SHGame.SHPawn" : u"Engine.StaticMeshActor");
            for (uint32_t i = Pick(80); i-- > 0;)
            {
                WeatherWork one{ .seconds = Pick(3) ? 0.033f : 0.4f };
                if (Pick(2))
                {
                    static constexpr WeatherWork::Kind kKinds[] = { WeatherWork::kStart, WeatherWork::kStop, WeatherWork::kForce, WeatherWork::kForce, WeatherWork::kVolumes, WeatherWork::kVolumes, WeatherWork::kBox, WeatherWork::kWind,
                                                                    WeatherWork::kCalm, WeatherWork::kStrength, WeatherWork::kStrength, WeatherWork::kStrength, WeatherWork::kPlay };
                    static constexpr WeatherWork::Kind kOfRain[] = { WeatherWork::kGraph, WeatherWork::kGraph, WeatherWork::kGraph, WeatherWork::kRain, WeatherWork::kRain, WeatherWork::kDry, WeatherWork::kSound, WeatherWork::kToggle, WeatherWork::kLeave, WeatherWork::kWind, WeatherWork::kCalm,
                                                                      WeatherWork::kFall, WeatherWork::kFall, WeatherWork::kFall, WeatherWork::kFall, WeatherWork::kFall, WeatherWork::kFall, WeatherWork::kLook, WeatherWork::kLook, WeatherWork::kFog };
                    one.kind = rain ? kOfRain[Pick(uint32_t(std::size(kOfRain)))] : kKinds[Pick(uint32_t(std::size(kKinds)))];
                    one.which = Pick(1000);
                    one.seconds = Pick(3) ? part() : 0.0f;
                    for (float& x : one.numbers)
                        x = one.kind == WeatherWork::kVolumes ? 12000.0f * part() - 6000.0f : 1.4f * part() - 0.2f;
                    if (one.kind == WeatherWork::kVolumes)
                        for (size_t k = 6; k < one.numbers.size(); k += 7)
                            one.numbers[k] = Pick(2) ? part() : 0.0f;
                    if (one.kind == WeatherWork::kFall && Pick(4))
                        one.seconds = 0.033f;
                    if (one.kind == WeatherWork::kBox)
                        one.thing = any(u"Engine.Volume");
                }
                work.push_back(one);
            }
            return work;
        }
        static constexpr const char16_t* kWeatherSounds[] = { u"SHGame.SHDynamicRainSound", u"SHGame.SHDynamicThunderSound", u"SHGame.SHDynamicWindSound" };
        void WorkWeatherNatively(const std::vector<WeatherWork>& work, ScriptObject& op, ScriptObject& info, ScriptObject& graph)
        {
            if (work.empty())
                return;
            ScriptObject& effects = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, info, u"Game")), u"SHSpecialEffects"));
            const auto lightning = [&] { return m_machine.Use(Native::Field<ScriptObject*>(m_machine, effects, u"SceneRainLightning")); };
            ScriptObject& sounds = *m_machine.MakeObject(m_program.Find(u"SHGame.SHGradedAudioComponent"), m_engine.transient, {}, nullptr);
            Native::Field<ScriptObject*>(m_machine, sounds, u"Owner") = m_grades_owner ? m_machine.Use(m_grades_owner) : nullptr;
            ScriptArray& grades = Native::Field<ScriptArray>(m_machine, sounds, u"Grades");
            Native::ResizeArray(Native::ElementOf(m_machine, sounds, u"Grades"), grades, int32_t(m_grades.size()));
            for (int32_t i = 0; i < grades.count; i++)
            {
                const Native::Members one = Native::InList(m_machine, sounds, u"Grades", grades, i);
                one.Get<float>(u"GradeValue") = m_grades[i].until, one.Get<ScriptObject*>(u"SoundCue") = m_grades[i].cue, one.Get<float>(u"Volume") = m_grades[i].volume, one.Get<float>(u"Pitch") = m_grades[i].pitch;
            }
            std::vector<ScriptObject*> actors;
            for (const WeatherWork& w : work)
                switch (w.kind)
                {
                case WeatherWork::kTick:
                    Native::Field<float>(m_machine, info, u"RealTimeSeconds") += w.seconds, Native::Field<float>(m_machine, info, u"TimeSeconds") += w.seconds;
                    if (ScriptObject* const one = lightning())
                        Native::TickLightning(m_machine, m_engine, *one, w.seconds);
                    for (size_t i = 0; i < m_world.Made().size(); i++)
                        if (ScriptObject& one = const_cast<ScriptObject&>(m_world.Made()[i]); one.type && m_program.IsA(one.type->id, m_program.Find(u"SHGame.SHFxLightningBoltComponent")))
                            Native::TickBolt(m_machine, m_engine, one);
                    Native::TickGrades(m_machine, m_engine, sounds, w.seconds);
                    break;
                case WeatherWork::kStart:
                    Native::StartLightning(m_machine, m_engine, effects, Native::Field<ScriptArray>(m_machine, op, u"SceneRainLightningTextures"), Native::Field<ScriptObject*>(m_machine, op, u"SceneRainLightningSound"), w.seconds, {});
                    break;
                case WeatherWork::kStop: Native::StopLightning(m_machine, m_engine, effects); break;
                case WeatherWork::kForce:
                    if (ScriptObject* const one = lightning())
                        Native::ForceLightning(m_machine, *one);
                    break;
                case WeatherWork::kVolumes:
                    if (ScriptObject* const one = lightning())
                    {
                        ScriptArray& all = Native::Field<ScriptArray>(m_machine, *one, u"LightningVolumes");
                        Native::ResizeArray(Native::ElementOf(m_machine, *one, u"LightningVolumes"), all, 4);
                        std::memcpy(all.data, w.numbers.data(), sizeof(w.numbers));
                    }
                    break;
                case WeatherWork::kBox:
                    if (w.thing)
                    {
                        const Native::Corner where = Native::WhereBoltsAre(m_machine, *m_machine.Use(w.thing));
                        for (const float x : { where.high.x, where.high.y, where.high.z, where.low.x, where.low.y, where.low.z })
                            m_gadget_answers[1] += std::to_string(std::bit_cast<uint32_t>(x)) + " ";
                    }
                    break;
                case WeatherWork::kWind:
                {
                    std::array<float, 4> wind{ w.numbers[0], w.numbers[1], w.numbers[2], w.numbers[3] };
                    const Native::Members like = Native::Inside(m_machine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, effects, u"SceneWindEffect")), u"DesiredState");
                    Native::StartWind(m_machine, m_engine, effects, Native::Members(m_machine, like.Type(), reinterpret_cast<std::byte*>(wind.data())));
                    break;
                }
                case WeatherWork::kCalm: Native::StopWind(m_machine, m_engine, effects); break;
                case WeatherWork::kStrength: Native::ChangeGrade(m_machine, m_engine, sounds, w.numbers[0], w.seconds); break;
                case WeatherWork::kPlay: Native::PlayGrades(m_machine, m_engine, sounds, w.seconds); break;
                case WeatherWork::kGraph: Native::Field<float>(m_machine, info, u"TimeSeconds") += w.seconds, Native::UpdateSequence(m_machine, m_engine, graph, w.seconds); break;
                case WeatherWork::kRain:
                {
                    std::array<float, 13> rain{};
                    std::copy_n(w.numbers.begin(), rain.size(), rain.begin());
                    rain[10] = std::bit_cast<float>(w.which);
                    const auto& kind = m_program.Find(u"SHGame.SHSceneRainActor");
                    const Native::Members info_of(m_machine, Native::Inside(m_machine, *m_machine.DefaultObject(m_world.Refer(kind.package, kind.object)), u"DesiredState").Type(), reinterpret_cast<std::byte*>(rain.data()));
                    rain[11] = 0.0f;
                    info_of.Get<bool>(u"bUseWaterEffect") = w.which % 2 != 0;
                    Native::StartRain(m_machine, m_engine, effects, Native::Field<ScriptArray>(m_machine, op, u"SceneRainPlanes"), info_of, nullptr);
                    break;
                }
                case WeatherWork::kDry: Native::StopRain(m_machine, m_engine, effects); break;
                case WeatherWork::kSound:
                {
                    const auto& kind = m_program.Find(kWeatherSounds[w.which % 3]);
                    if (ScriptObject* const made = Native::MakeActor(m_machine, m_engine, m_world.Refer(kind.package, kind.object), nullptr, {}, {}, {}, nullptr, false, nullptr))
                        actors.push_back(made);
                    break;
                }
                case WeatherWork::kToggle:
                    if (!actors.empty())
                        Native::ToggleDynamicSound(m_machine, m_engine, *actors[w.which % actors.size()], op);
                    break;
                case WeatherWork::kLeave:
                    if (!actors.empty())
                        if (ScriptObject& one = *actors[w.which % actors.size()]; ScriptObject* const part = m_machine.Use(Native::Field<ScriptObject*>(m_machine, one, u"GradeAudioComponent")))
                            Native::DetachFrom(m_machine, m_engine, one, *part);
                    break;
                case WeatherWork::kFall:
                    Native::Field<float>(m_machine, info, u"TimeSeconds") += w.seconds, Native::Field<float>(m_machine, info, u"RealTimeSeconds") += w.seconds;
                    for (size_t i = 0; i < m_world.Made().size(); i++)
                        if (ScriptObject& one = const_cast<ScriptObject&>(m_world.Made()[i]); one.type && m_program.IsA(one.type->id, m_program.Find(u"SHGame.SHSceneRainActor")) && !Native::Field<bool>(m_machine, one, u"bDeleteMe"))
                        {
                            if (ScriptObject* const depth = w.which % 4 ? nullptr : m_machine.Use(Native::Field<ScriptObject*>(m_machine, one, u"DepthCaptureComponent")))
                                Native::Field<float>(m_machine, *depth, u"LastUpdateTime") = Native::Field<float>(m_machine, info, u"TimeSeconds"); // as if it had just seen something
                            Native::TickRain(m_machine, m_engine, one, w.seconds), m_frames_of_rain++;
                            if (ScriptObject* const curtains = m_machine.Use(Native::Field<ScriptObject*>(m_machine, one, u"RainSurfacesComponent")))
                                Native::TickCurtains(m_machine, m_engine, *curtains, w.seconds);
                        }
                    break;
                case WeatherWork::kLook:
                    if (ScriptObject* const camera = PlayerCamera())
                    {
                        const Native::Members view = Native::Inside(m_machine, *m_machine.Use(camera), u"CameraCache").Inside(u"POV");
                        view.Get<Native::Rotator>(u"Rotation") = { TurnOf(w, 0), TurnOf(w, 1), 0 };
                        Native::Vector& at = view.Get<Native::Vector>(u"Location");
                        at = { at.x + ShiftOf(w, 2), at.y + ShiftOf(w, 3), at.z + ShiftOf(w, 4) };
                        view.Get<float>(u"FOV") = 40.0f + float(w.which % 50);
                        if (const std::vector<ScriptObject*> people = People(); w.which % 3 && !people.empty())
                        {
                            auto& person = Native::Field<Native::Matrix>(m_machine, *camera, u"PawnMatrix").m;
                            const Native::Vector there = Native::Field<Native::Vector>(m_machine, *m_machine.Use(people[w.which % people.size()]), u"Location");
                            person[3][0] = there.x, person[3][1] = there.y, person[3][2] = there.z;
                        }
                        if (ScriptObject* const mode = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *camera, u"ActiveCameraMode")))
                            Native::Field<Native::Vector>(m_machine, *mode, u"PivotLocation") = { ShiftOf(w, 2), ShiftOf(w, 3), ShiftOf(w, 4) };
                    }
                    break;
                case WeatherWork::kFog:
                    for (size_t i = 0; i < m_world.Made().size(); i++)
                        if (ScriptObject& one = const_cast<ScriptObject&>(m_world.Made()[i]); one.type && m_program.IsA(one.type->id, m_program.Find(u"SHGame.SHFxSceneRainSurfaceComponent")))
                        {
                            Native::ScriptArray &fog = Native::Field<Native::ScriptArray>(m_machine, one, u"FogVolumes"), &which = Native::Field<Native::ScriptArray>(m_machine, one, u"FogSurfacesInfo");
                            const auto type = [&](const char16_t* name) -> const Native::ObjectVariable& { return *Native::VariableOf(m_machine, *one.type, name).element; };
                            Native::ResizeArray(type(u"FogVolumes"), fog, 2), Native::ResizeArray(type(u"FogSurfacesInfo"), which, 1);
                            reinterpret_cast<int32_t*>(which.data)[0] = 0;
                            const auto& at = Native::Field<Native::Matrix>(m_machine, one, u"LocalToWorld").m[3];
                            for (int32_t k = 0; k < 2; k++)
                            {
                                const Native::Members in = Native::InList(m_machine, one, u"FogVolumes", fog, k);
                                float* const box = reinterpret_cast<float*>(&in.Get<Native::Corner>(u"CenterAndExtents"));
                                for (uint32_t j = 0; j < 6; j++)
                                    box[j] = FogOf(w, uint32_t(k), j, j < 3 ? at[j] : 0);
                                in.Get<bool>(u"bUseRadialIntensity") = w.which % 4 != 0;
                                in.Get<float>(u"BlendSpeed") = 1 + w.numbers[3], in.Get<float>(u"MaxIntensity") = 2 * w.numbers[4];
                            }
                        }
                    break;
                }
        }
        uint32_t m_frames_of_rain = 0;
        // Boxes of fog around `at`: the first one does not reach it
        static float FogOf(const WeatherWork& w, uint32_t k, uint32_t j, float at) { return j < 3 ? at + (k ? ShiftOf(w, j) : j == w.which % 3 ? 900.0f : 0.0f) : 120.0f + 300.0f * w.numbers[j - 3]; }
        std::vector<ScriptObject*> People()
        {
            std::vector<ScriptObject*> all;
            for (const auto& [at, o] : m_by_address)
                if (m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHPawn")) && !m_world.IsClassDefault(*o))
                    all.push_back(o);
            return all;
        }
        static int32_t TurnOf(const WeatherWork& w, size_t i) { return int32_t(w.numbers[i] * 32768.0f); }
        static float ShiftOf(const WeatherWork& w, size_t i) { return (w.numbers[i] - 0.5f) * 200.0f; }
        uint32_t WorkWeatherOfOriginal(const std::vector<WeatherWork>& work, uint32_t op, uint32_t info, uint32_t graph)
        {
            if (work.empty())
                return 0;
            const uint32_t effects = Read32(Read32(info + 1044) + 1036);
            const uint32_t planes_at = GuestPath(Read32(op + 52)).ends_with(u"Rain") ? 264 : 244;
            uint32_t answer = 0;
            const auto call = [&](uint32_t function, std::initializer_list<uint32_t> given, float number = 0.0f, float second = 0.0f) {
                PPCContext& ctx = NewContext();
                PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10 };
                size_t i = 0;
                for (const uint32_t x : given)
                    registers[i++]->u64 = x;
                ctx.f1.f64 = number, ctx.f2.f64 = second;
                for (uint32_t at = 80; at < 112; at += 4) // the ninth argument and those after it
                    Write32(ctx.r1.u32 + at, 0);
                const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                answer = ctx.r3.u32;
                return failed;
            };
            const auto of = [](uint32_t object, uint32_t function) { return Read32(Read32(object) + function); };
            const auto bits = [](float x) { return std::bit_cast<uint32_t>(x); };
            constexpr uint32_t kMake = 0x82375448, kTransient = 0x837A9130, kErrors = 0x837906FC; // -31877:-28368, -31879:1788
            const auto& kind = m_program.Find(u"SHGame.SHGradedAudioComponent");
            if (const uint32_t failed = call(kMake, { m_to_guest.at(m_world.Refer(kind.package, kind.object)), Read32(kTransient), 0, 0, 0, Read32(kErrors), 0, 0 }))
                return failed;
            const uint32_t sounds = answer, grades = Allocate(uint32_t(16 * m_grades.size() + 16));
            Write32(sounds + 76, m_grades_owner ? m_to_guest.at(m_grades_owner) : 0);
            Write32(sounds + 88, grades), Write32(sounds + 92, uint32_t(m_grades.size())), Write32(sounds + 96, uint32_t(m_grades.size()));
            for (uint32_t i = 0; i < m_grades.size(); i++)
                Write32(grades + 16 * i, bits(m_grades[i].until)), Write32(grades + 16 * i + 4, m_grades[i].cue ? m_to_guest.at(m_grades[i].cue) : 0), Write32(grades + 16 * i + 8, bits(m_grades[i].volume)), Write32(grades + 16 * i + 12, bits(m_grades[i].pitch));
            std::vector<uint32_t> actors;
            for (const WeatherWork& w : work)
            {
                uint32_t failed = 0;
                const uint32_t lightning = Read32(effects + 148);
                switch (w.kind)
                {
                case WeatherWork::kTick:
                    for (const uint32_t at : { info + 920, info + 916 })
                        Write32(at, bits(std::bit_cast<float>(Read32(at)) + w.seconds));
                    if (lightning)
                        failed = call(of(lightning, 308), { lightning }, w.seconds);
                    for (size_t i = 0; i < g_new_objects.size() && !failed; i++)
                        if (const Native::DefinitionId cls = m_program.FindObject(Folded(GuestPath(Read32(g_new_objects[i] + 52)))); cls && m_program.IsA(cls, m_program.Find(u"SHGame.SHFxLightningBoltComponent")))
                            failed = call(of(g_new_objects[i], 308), { g_new_objects[i] }, w.seconds);
                    failed = failed ? failed : call(of(sounds, 308), { sounds }, w.seconds);
                    break;
                case WeatherWork::kStart: failed = call(of(effects, 388), { effects, op + 240, Read32(op + 252), 0, Allocate(16) }, w.seconds); break;
                case WeatherWork::kStop: failed = call(of(effects, 392), { effects }); break;
                case WeatherWork::kForce: failed = lightning ? call(of(lightning, 292), { lightning }) : 0; break;
                case WeatherWork::kVolumes:
                    if (lightning)
                    {
                        const uint32_t to = Allocate(sizeof(w.numbers));
                        for (uint32_t i = 0; i < w.numbers.size(); i++)
                            Write32(to + 4 * i, bits(w.numbers[i]));
                        Write32(lightning + 136, to), Write32(lightning + 140, 4), Write32(lightning + 144, 4);
                    }
                    break;
                case WeatherWork::kBox:
                    if (w.thing)
                    {
                        const uint32_t to = Allocate(32);
                        failed = call(0x82C3DEC8, { to, m_to_guest.at(w.thing) });
                        for (uint32_t i = 0; i < 6; i++)
                            m_gadget_answers[0] += std::to_string(Read32(to + 4 * i)) + " ";
                    }
                    break;
                case WeatherWork::kWind:
                {
                    const uint32_t from = Allocate(16);
                    for (uint32_t i = 0; i < 4; i++)
                        Write32(from + 4 * i, bits(w.numbers[i]));
                    failed = call(of(effects, 396), { effects, from });
                    break;
                }
                case WeatherWork::kCalm: failed = call(of(effects, 400), { effects }); break;
                case WeatherWork::kStrength: failed = call(0x82C69D18, { sounds }, w.numbers[0], w.seconds); break;
                case WeatherWork::kPlay: failed = call(0x82C69C40, { sounds }, w.seconds); break;
                case WeatherWork::kGraph:
                    Write32(info + 916, bits(std::bit_cast<float>(Read32(info + 916)) + w.seconds));
                    failed = call(of(graph, 380), { graph }, w.seconds);
                    break;
                case WeatherWork::kRain:
                {
                    const uint32_t from = Allocate(52);
                    for (uint32_t i = 0; i < 13; i++)
                        Write32(from + 4 * i, i == 10 ? w.which : i == 11 ? (w.which % 2) << 31 : bits(w.numbers[i]));
                    failed = call(of(effects, 380), { effects, op + planes_at, from, 0 });
                    break;
                }
                case WeatherWork::kDry: failed = call(of(effects, 384), { effects }); break;
                case WeatherWork::kSound:
                {
                    const auto& what = m_program.Find(kWeatherSounds[w.which % 3]);
                    const uint32_t nowhere = Allocate(32);
                    failed = call(0x825F7170, { Read32(0x837AA1FC), m_to_guest.at(m_world.Refer(what.package, what.object)), 0, nowhere, nowhere, 0, 0, 0 });
                    if (answer)
                        actors.push_back(answer);
                    break;
                }
                case WeatherWork::kToggle:
                    if (!actors.empty())
                        failed = call(of(actors[w.which % actors.size()], 888), { actors[w.which % actors.size()], op });
                    break;
                case WeatherWork::kLeave:
                    if (!actors.empty())
                        if (const uint32_t one = actors[w.which % actors.size()], part = Read32(one + 472); part)
                            failed = call(0x826C8AD8, { one, part }), m_sounds_that_left += (Read32(part + 108) || Read32(part + 128)) ? 1 : 0;
                    break;
                case WeatherWork::kFall:
                    for (const uint32_t at : { info + 916, info + 920 })
                        Write32(at, bits(std::bit_cast<float>(Read32(at)) + w.seconds));
                    for (size_t i = 0; i < g_new_objects.size() && !failed; i++)
                    {
                        const uint32_t one = g_new_objects[i];
                        if (!GuestPath(Read32(one + 52)).ends_with(u".SHSceneRainActor") || (Read32(one + 176) & 0x10000000))
                            continue;
                        if (w.which % 4 == 0 && Read32(one + 584))
                            Write32(Read32(one + 584) + 192, Read32(info + 916));
                        failed = call(of(one, 380), { one }, w.seconds);
                        if (const uint32_t curtains = Read32(one + 588); curtains && !failed)
                            failed = call(of(curtains, 308), { curtains }, w.seconds);
                    }
                    break;
                case WeatherWork::kLook:
                    if (ScriptObject* const camera = PlayerCamera())
                    {
                        const uint32_t view = m_to_guest.at(camera) + 764;
                        for (uint32_t i = 0; i < 3; i++)
                            Write32(view + 4 * i, bits(std::bit_cast<float>(Read32(view + 4 * i)) + ShiftOf(w, 2 + i)));
                        Write32(view + 12, uint32_t(TurnOf(w, 0))), Write32(view + 16, uint32_t(TurnOf(w, 1))), Write32(view + 20, 0);
                        Write32(view + 24, bits(40.0f + float(w.which % 50)));
                        if (const std::vector<ScriptObject*> people = People(); w.which % 3 && !people.empty())
                            for (uint32_t i = 0; i < 3; i++)
                                Write32(m_to_guest.at(camera) + 1344 + 48 + 4 * i, Read32(m_to_guest.at(people[w.which % people.size()]) + 84 + 4 * i));
                        if (const uint32_t mode = Read32(m_to_guest.at(camera) + 1084))
                            for (uint32_t i = 0; i < 3; i++)
                                Write32(mode + 76 + 4 * i, bits(ShiftOf(w, 2 + i)));
                    }
                    break;
                case WeatherWork::kFog:
                    for (size_t i = 0; i < g_new_objects.size(); i++)
                        if (const uint32_t one = g_new_objects[i]; GuestPath(Read32(one + 52)).ends_with(u".SHFxSceneRainSurfaceComponent"))
                        {
                            const uint32_t fog = Allocate(72), which = Allocate(16);
                            Write32(which, 0);
                            for (uint32_t k = 0; k < 2; k++)
                            {
                                for (uint32_t j = 0; j < 6; j++)
                                    Write32(fog + 36 * k + 4 * j, bits(FogOf(w, k, j, j < 3 ? std::bit_cast<float>(Read32(one + 112 + 48 + 4 * j)) : 0)));
                                Write32(fog + 36 * k + 24, w.which % 4 != 0 ? 0x80000000 : 0);
                                Write32(fog + 36 * k + 28, bits(1 + w.numbers[3])), Write32(fog + 36 * k + 32, bits(2 * w.numbers[4]));
                            }
                            Write32(one + 496, fog), Write32(one + 500, 2), Write32(one + 504, 2);
                            Write32(one + 508, which), Write32(one + 512, 1), Write32(one + 516, 1);
                        }
                    break;
                }
                if (failed)
                    return failed;
            }
            return 0;
        }

        // What is done with a gadget that a step has made: its functions, by their places in its table
        struct GadgetWork
        {
            uint32_t function = 0; // 0: the camera turns
            int32_t a = 0, b = 0;
            float seconds = 0.0f;
        };
        std::string m_gadget_answers[2];
        std::vector<GadgetWork> PlanGadgetWork()
        {
            std::vector<GadgetWork> work;
            for (uint32_t i = Pick(24); i-- > 0;)
            {
                GadgetWork one{ 320, 0, 0, Pick(3) ? 0.033f : 0.4f };
                if (Pick(3) == 0)
                {
                    static constexpr uint32_t kPlain[] = { 284, 328, 332, 336, 340, 340, 360, 364, 292, 0, 0, 1512, 1512 }, kLamp[] = { 380, 384, 408, 408, 412 };
                    one = { Pick(3) ? kPlain[Pick(uint32_t(std::size(kPlain)))] : kLamp[Pick(uint32_t(std::size(kLamp)))], int32_t(Pick(2)), int32_t(Pick(2)), 0.0f };
                    if (one.function == 408)
                        one.seconds = float(1 + Pick(10)) * 0.1f, one.a = int32_t(10 + Pick(30));
                    if (one.function == 1512) // of who has it
                        one.a = int32_t(Pick(3));
                    if (one.function == 0)
                        one.a = int32_t(Pick(65536)), one.b = int32_t(Pick(8000)) - 4000;
                }
                work.push_back(one);
            }
            return work;
        }
        ScriptObject* PlayerCamera()
        {
            for (const auto& [at, o] : m_by_address)
                if (m_program.IsA(o->type->id, m_program.Find(u"SHGame.SHPlayerCamera")) && !m_world.IsClassDefault(*o))
                    return o;
            return nullptr;
        }
        void WorkGadgetNatively(const std::vector<GadgetWork>& work, ScriptObject& info)
        {
            m_gadget_answers[0].clear(), m_gadget_answers[1].clear();
            ScriptObject* made = nullptr;
            for (const ScriptObject& o : m_world.Made())
                if (o.type && m_program.IsA(o.type->id, m_program.Find(u"SHGame.SHInventory_Gadget")))
                    made = const_cast<ScriptObject*>(&o);
            if (!made)
                return;
            ScriptObject& item = *made;
            const bool lamp = m_program.IsA(item.type->id, m_program.Find(u"SHGame.SHInventory_GadgetFlashUV"));
            for (const GadgetWork& w : work)
                switch (w.function)
                {
                case 0:
                    if (ScriptObject* const camera = PlayerCamera())
                        Native::Field<Native::Rotator>(m_machine, *m_machine.Use(camera), u"Rotation") = { w.b, w.a, 0 };
                    break;
                case 284: Native::ShowItem(m_machine, m_engine, item, w.a); break;
                case 292: m_gadget_answers[1] += Native::IsGadgetOn(m_machine, item) ? '1' : '0'; break;
                case 320:
                    Native::Field<float>(m_machine, *m_machine.Use(&info), u"RealTimeSeconds") += w.seconds;
                    Native::TickGadget(m_machine, m_engine, item, w.seconds);
                    break;
                case 328: Native::MoveItem(m_machine, m_engine, item, Native::Goes::Down); break;
                case 332: Native::MoveItem(m_machine, m_engine, item, Native::Goes::Hand, w.a); break;
                case 336: Native::MoveItem(m_machine, m_engine, item, Native::Goes::Bag, -1, w.a); break;
                case 340: Native::UseGadget(m_machine, m_engine, item); break;
                case 360:
                case 364: Native::SwitchGadget(m_machine, m_engine, item, w.function == 360); break;
                case 380: lamp ? Native::ToggleLamp(m_machine, m_engine, item, w.a) : void(); break;
                case 384: lamp ? Native::SwitchLamp(m_machine, m_engine, item, w.a, w.b) : void(); break;
                case 408: lamp ? Native::StartFlicker(m_machine, item, w.seconds, w.a) : void(); break;
                case 412: lamp ? Native::StopFlicker(m_machine, item) : void(); break;
                case 1512:
                    if (ScriptObject* const owner = m_machine.Use(Native::Field<ScriptObject*>(m_machine, item, u"m_Owner")); owner && m_program.IsA(owner->type->id, m_program.Find(u"SHGame.SHPlayerPawn")))
                        m_gadget_answers[1] += Native::SwitchLampOf(m_machine, m_engine, *owner, uint8_t(w.a)) ? 'h' : 'b';
                    break;
                }
        }
        uint32_t WorkGadgetOfOriginal(const std::vector<GadgetWork>& work, uint32_t info)
        {
            uint32_t item = 0;
            for (const uint32_t o : g_new_objects)
                if (const Native::DefinitionId cls = m_program.FindObject(Folded(GuestPath(Read32(o + 52)))); cls && m_program.IsA(cls, m_program.Find(u"SHGame.SHInventory_Gadget")))
                    item = o;
            if (!item)
                return 0;
            const bool lamp = m_program.IsA(m_program.FindObject(Folded(GuestPath(Read32(item + 52)))), m_program.Find(u"SHGame.SHInventory_GadgetFlashUV"));
            for (const GadgetWork& w : work)
            {
                if (!w.function)
                {
                    if (ScriptObject* const camera = PlayerCamera())
                        for (uint32_t i = 0; i < 3; i++)
                            Write32(m_to_guest.at(camera) + 96 + 4 * i, uint32_t(i == 0 ? w.b : i == 1 ? w.a : 0));
                    continue;
                }
                if (w.function == 1512)
                {
                    const uint32_t owner = Read32(item + 60);
                    if (!owner || !m_program.IsA(m_program.FindObject(Folded(GuestPath(Read32(owner + 52)))), m_program.Find(u"SHGame.SHPlayerPawn")))
                        continue;
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = owner, ctx.r4.u64 = uint32_t(w.a);
                    if (const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(owner) + w.function))))
                        return failed;
                    m_gadget_answers[0] += ctx.r3.u32 ? 'h' : 'b';
                    continue;
                }
                if (w.function >= 380 && !lamp)
                    continue;
                if (w.function == 320)
                    Write32(info + 920, std::bit_cast<uint32_t>(std::bit_cast<float>(Read32(info + 920)) + w.seconds));
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = item, ctx.r4.u64 = uint32_t(w.a), ctx.r5.u64 = uint32_t(w.function == 408 ? w.a : w.b), ctx.f1.f64 = w.seconds;
                if (const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(item) + w.function))))
                    return failed;
                if (w.function == 292)
                    m_gadget_answers[0] += (ctx.r3.u32 & 0xFF) ? '1' : '0';
            }
            return 0;
        }

        // The sets of animations that the game keeps are in no order that means something: the original's follows the numbers of their names.
        void CompareAnimSets(const Differ& differ)
        {
            if (!m_engine.animations)
                return;
            std::set<std::string> theirs, ours; // name, animations, how soon, how often, whether they were missed
            const auto entry = [](const std::u16string& name, const ScriptObject* set, uint32_t priority, int32_t times, bool missed) {
                return Plain(name) + " " + (set ? Plain(set->path) : "none") + " " + std::to_string(priority) + " " + std::to_string(times) + (missed ? " missed; " : "; ");
            };
            const uint32_t cache = m_to_guest.at(m_engine.animations);
            for (uint32_t n = 0, at = Read32(cache + 76); n < Read32(cache + 80); n++, at += 24)
                theirs.insert(entry(m_world.Names().Text(NameFrom(at).index), Read32(at + 8) ? ObjectFrom(at + 8) : nullptr, Read32(at + 12) >> 24, int32_t(Read32(at + 16)), Read32(at + 20) >> 31));
            const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *m_engine.animations, u"m_AnimSetRecords");
            for (int32_t n = 0; n < all.count; n++)
            {
                const Native::Members one = Native::InList(m_machine, *m_engine.animations, u"m_AnimSetRecords", all, n);
                ours.insert(entry(m_world.Names().Text(one.Get<Native::ScriptName>(u"m_Name").index), one.Get<ScriptObject*>(u"m_AnimSet"), one.Get<uint8_t>(u"m_Priority"), one.Get<int32_t>(u"m_RefCount"), one.Get<bool>(u"m_NotFound")));
            }
            if (theirs != ours)
            {
                const auto only = [](const std::set<std::string>& in, const std::set<std::string>& other) {
                    std::string all_of;
                    for (const std::string& one : in)
                        if (!other.contains(one))
                            all_of += one;
                    return all_of;
                };
                differ("sets of animations that are kept", only(theirs, ours), only(ours, theirs));
            }
        }

        // A script function through 8233FAD0, with its parameters at `locals`.
        uint32_t CallOriginal(ScriptObject& self, const Native::ScriptFunction& what, uint32_t locals, uint32_t arguments, uint32_t result_at)
        {
            const uint32_t function = m_guest_objects.at(Folded(m_program.Path(what.id))), frame = Allocate(64);
            Write32(frame + 16, function);
            Write32(frame + 20, m_to_guest.at(&self));
            Write32(frame + 24, arguments);
            Write32(frame + 28, locals);
            PPCContext& ctx = NewContext();
            ctx.r3.u64 = m_to_guest.at(&self);
            ctx.r4.u64 = frame;
            ctx.r5.u64 = result_at;
            ctx.r6.u64 = function;
            return RunOriginal(ctx);
        }
        PPCContext& NewContext()
        {
            PPCContext& ctx = *m_ctx;
            ctx = PPCContext{};
            ctx.fpscr.loadFromHost();
            ctx.r1.u64 = kStackTop - 0x100;
            ctx.r13.u64 = kThreadBlock;
            return ctx;
        }

        // The same steps on both sides, from the snapshot's state, which is put back afterwards.
        int Both(const std::string& name, const std::string& shown, ScriptObject& self, uint32_t round, std::string& why, const std::function<void()>& run_native, const std::function<uint32_t()>& run_original, const std::function<void(const Check&, const Differ&)>& results)
        {
            // The native side first: only when it knows everything may the original run.
            m_machine.ClearWarnings();
            m_machine.limit = 100000;
            m_machine.random.seed = round + 1, g_own_numbers = 0;
            m_machine.ran.fill(0);
            CountNamesAgain(); // what the comparison made before the first run
            constexpr uint32_t kNearPlane = 0x837374F4; // -31885:29940
            m_engine.near_plane = std::bit_cast<float>(Read32(kNearPlane));
            m_engine.lamp_flicker = m_engine.flame_flicker = {}, m_engine.lamp_turn = {}, m_engine.lamp_was_on = false; // as in the memory files
            m_engine.film_shows = [this](ScriptObject& film) {
                if (!m_to_guest.contains(&film))
                    return false;
                for (PPCFunc* const asks : { __imp__sub_829A6580, __imp__sub_829A66F0 }) // of the library that shows it
                {
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = m_to_guest.at(&film);
                    if (RunOriginal(ctx, asks) || !ctx.r3.u32)
                        return false;
                }
                return true;
            };
            m_engine.seen = [this](ScriptObject& mesh) {
                if (!m_to_guest.contains(&mesh))
                    return Native::EngineState::Seen{};
                const uint32_t drawn = Read32(m_to_guest.at(&mesh) + 592); // MeshObject; its level of detail has a correction that is the same for all
                if (Native::Field<uint32_t>(m_machine, mesh, u"MeshObject") != drawn) // a new one, that nothing has drawn yet
                    return Native::EngineState::Seen{};
                const auto [detail, size] = m_drawn ? *m_drawn : std::pair(Read32(drawn + 16), Read32(drawn + 20));
                return Native::EngineState::Seen{ int32_t(detail + Read32(0x837C0000 + 1676 + 112)), std::bit_cast<float>(size) };
            };
            try
            {
                run_native();
            }
            catch (const std::exception& e)
            {
                why = e.what();
                ForgetBodies();
                Restore(ChangedNatively());
                RestoreSettings();
                Replant();
                ForgetNewObjects();
                return -1;
            }
            const std::vector<ScriptObject*> changed = ChangedNatively();

            g_guest_random.seed = round + 1, g_guest_numbers = 0;
            g_warnings = 0;
            g_led.clear();
            // The game's own thread, which has done nothing yet, so that a run does not depend on those before it.
            std::memset(GuestMemory::Base() + kThreadBlock, 0, 0x10000);
            Write32(kThreadBlock + 256, kThreadBlock + 0x1000); // 82FFE4A0: lwz r11,256(r13) / lwz r3,332(r11)
            Write32(kThreadBlock + 0x1000 + 332, Read32(kGameThread));
            std::memset(GuestMemory::Base() + kStackTop - 0x40000, 0, 0x40000);
            g_watching = true;
            Write32(0x837ABDF8, m_engine.game_was_loaded), Write32(0x837ABD30, m_engine.chapter_was_chosen); // 82C0FBD0: lwz r11,-16904(r11), lwz r11,-17104(r11)
            const uint32_t failed = run_original();
            g_watching = false;

            bool same = true;
            const auto differ_at = [&](const std::string& what) {
                if (same && m_shown++ < m_show)
                    std::printf("  %s(%s) on %s:\n", name.c_str(), shown.c_str(), Plain(self.path).c_str());
                if (m_shown <= m_show)
                    std::printf("    %s\n", what.c_str());
                same = false;
            };
            const auto differ = [&](const std::string& what, const std::string& original, const std::string& native) {
                differ_at(what + ": original " + original + ", native " + native);
            };
            if (failed)
            {
                char text[32];
                std::snprintf(text, sizeof(text), "%08X", failed);
                differ("it ends with", text, "an ordinary return");
            }
            else
            {
                if (const float near_plane = std::bit_cast<float>(Read32(kNearPlane)); near_plane != m_engine.near_plane)
                    differ("how close to the eye things are drawn", std::to_string(near_plane), std::to_string(m_engine.near_plane));
                if (const std::string counts = PairNewObjects(); !counts.empty())
                    differ_at("new objects: " + counts);
                const auto same_number = [&](const char* what, uint32_t at, float native) {
                    if (const float theirs = std::bit_cast<float>(Read32(at)); theirs != native)
                        differ(what, std::format("{:a}", theirs), std::format("{:a}", native));
                };
                const auto same_flicker = [&](const char* what, uint32_t at, uint32_t range, const Native::EngineState::Flicker& own) {
                    same_number(what, at, own.since), same_number(what, range, own.range.value_or(0.0f));
                    if (Read32(at + 4) != own.count)
                        differ(what, std::to_string(Read32(at + 4)), std::to_string(own.count));
                };
                same_flicker("how lamps flicker", 0x837CFC18, 0x837D2048, m_engine.lamp_flicker), same_flicker("how flames flicker", 0x837CFC20, 0x837D2040, m_engine.flame_flicker);
                same_number("how long the lamp turns", 0x837CFC0C, m_engine.lamp_turn.time);
                if (int32_t(Read32(0x837CFC10)) != m_engine.lamp_turn.last || (Read32(0x837CFC14) != 0) != m_engine.lamp_turn.turns)
                    differ("where the lamp turns", std::to_string(int32_t(Read32(0x837CFC10))), std::to_string(m_engine.lamp_turn.last));
                if ((Read32(0x837CFC40) != 0) != m_engine.lamp_was_on)
                    differ_at("whether the lamp was on");
                if (m_gadget_answers[0] != m_gadget_answers[1])
                    differ("whether it is on, each time", m_gadget_answers[0], m_gadget_answers[1]);
                for (const ScriptObject& o : m_world.Made())
                    if (o.type)
                        m_made_actors += m_program.IsA(o.type->id, m_program.Find(u"Engine.Actor")), m_made_parts += m_program.IsA(o.type->id, m_program.Find(u"Core.Component"));
                const auto check = [&](const ObjectVariable& v, const std::string& what, uint32_t guest, std::byte* native) {
                    if (v.type == VariableType::Map)
                        return;
                    Block expected(v);
                    Import(v, expected.data, guest);
                    if (!Same(v, expected.data, native))
                        differ_at(what + Difference(v, expected.data, native));
                };
                if (results)
                    results(check, differ);
                std::unordered_set<ScriptObject*> objects(changed.begin(), changed.end());
                for (const uint32_t o : g_new_objects)
                    if (const auto it = m_to_native.find(o); it != m_to_native.end() && it->second->type)
                        objects.insert(it->second);
                for (const auto& [page, old] : g_changed)
                {
                    auto it = m_by_address.upper_bound(page + kPage - 1);
                    while (it != m_by_address.begin())
                    {
                        --it;
                        objects.insert(it->second);
                        if (it->first <= page) // the one that begins before the page is the last that can reach into it
                            break;
                    }
                }
                if (m_engine.solid)
                    for (const auto& [instance, id] : std::map(m_engine.solid->of.begin(), m_engine.solid->of.end()))
                        if (m_to_guest.contains(instance))
                            objects.insert(const_cast<ScriptObject*>(instance));
                for (ScriptObject* o : objects)
                {
                    if (m_engine.solid && m_program.Path(o->type->id) == u"Engine.RB_BodyInstance")
                        if (const std::string what = BodyDifference(*o); !what.empty())
                            differ_at(Plain(o->path) + ": the body " + what);
                    const uint32_t f = Read32(m_to_guest.at(o) + 24);
                    const std::string expected = f ? Show(StateFrom(f)) : "", native = o->state ? Show(*o->state) : "";
                    if (expected != native)
                        differ(Plain(o->path) + " state", expected, native);
                    const bool is_new = !m_before.contains(o);
                    if (m_program.IsA(o->type->id, m_program.Find(u"Engine.PrimitiveComponent")) && (Read32(m_to_guest.at(o) + 304) != 0) != m_engine.tree.Has(*o))
                        differ_at(Plain(o->path) + " in the collision tree: " + (m_engine.tree.Has(*o) ? "native only" : "original only"));
                    const auto led = m_led.find(o);
                    const std::pair exactly(m_from_bodies, m_of_bodies);
                    Each(*o->type, [&](const ObjectVariable& v, uint32_t k) {
                        const std::u16string& path = PathOf(v.id);
                        if (led != m_led.end())
                        {
                            const std::u16string_view name = m_world.Names().Text(v.name.index);
                            m_from_bodies = true, m_of_bodies = name == u"CurrLinVel" || name == u"CurrAngVel" ? led->second / m_led_time : led->second;
                        }
                        // The number of the last search that came by, places in the tree, and what the renderer and its thread note down; the playing sounds are compared below.
                        for (const char16_t* name : { u"Engine.PrimitiveComponent.Tag", u"Engine.MaterialInterface.ParentRefFence", u"Engine.PrimitiveComponent.OctreeNodes", u"Engine.PrimitiveComponent.SceneInfo", u"Engine.PrimitiveComponent.DetachFence",
                                                      u"Engine.PrimitiveComponent.LastSubmitTime", u"Engine.Actor.DetachFence", u"Engine.Actor.OverlapTag", u"Core.Object.StateFrame", u"Engine.AnimNode.SearchTag", u"SHGameAI.SHAIManager.m_FastPoolSearch", u"Engine.AudioDevice.AudioComponents",
                                                      u"Engine.RB_BodySetup.CollisionGeom", u"Engine.RB_BodySetup.CollisionGeomScale3D", m_unset, m_unset_too, m_unset_three, m_unset_four, m_unset_five,
                                                      u"Engine.EmitterPool.FreeSMComponents", u"Engine.EmitterPool.FreeMatInstConsts", u"Engine.ParticleSystemComponent.EmitterInstances", u"Engine.ParticleSystemComponent.SMComponents", u"Engine.ParticleSystemComponent.SMMaterialInterfaces", u"Engine.ParticleSystemComponent.CachedViewRelevanceFlags", // emitters are compared below; what only the picture needs
                                                      u"Engine.LightComponent.SceneInfo", u"Engine.LightComponent.LightGuid", u"Engine.LightComponent.LightmapGuid", // numbers from chance
                                                      u"OurGameAnim.AnimSkelMeshComponent.SupportedActions", u"OurGameAnim.AnimSkelMeshComponent.IgnoredActions" }) // natively found when they are needed
                            if (name && path == name)
                                return;
                        // Which triangles a mark covers is the renderer's matter. The original only counts those on which it finds one.
                        if (path == u"Engine.PrimitiveComponent.DecalList" || path == u"Engine.PrimitiveComponent.DecalsToReattach" || path == u"Engine.DecalComponent.ReleaseResourcesFence")
                            return;
                        if (path == u"Engine.DecalComponent.DecalReceivers")
                        {
                            const uint32_t at = m_to_guest.at(o) + Guest(v).offset, count = Read32(at + 4);
                            const ScriptArray& ours = As<ScriptArray>(o->data + v.offset);
                            for (uint32_t i = 0; i < count; i++)
                            {
                                const uint32_t on = Read32(Read32(at) + i * 8);
                                bool found = false;
                                for (int32_t j = 0; j < ours.count; j++)
                                    if (ScriptObject* const c = Native::InList(m_machine, *o, u"DecalReceivers", ours, j).Get<ScriptObject*>(u"Component"); c && m_to_guest.contains(c))
                                        found = found || m_to_guest.at(c) == on;
                                if (!found)
                                    differ_at(Plain(o->path) + " lies on " + Plain(GuestPath(on)) + " in the original only");
                                m_marks_seen++;
                            }
                            m_marks_nowhere += !count && ours.count;
                            return;
                        }
                        // The renderer's copy of a mesh, and how its face is, which only the original has: whether there is one.
                        if (m_world.Names().Text(v.name.index) == u"AnimSetArrayPtr" || path == u"SHGame.PawnActionTrajectoryEnter.m_CamSettings") // where the original keeps a list; EngineState::brought here
                            return;
                        if (path == u"Engine.SkeletalMeshComponent.MeshObject" || path == u"Engine.SkeletalMeshComponent.FaceFXActorInstance")
                        {
                            const bool original = Read32(m_to_guest.at(o) + Guest(v).offset) != 0, native = *reinterpret_cast<const uint32_t*>(o->data + v.offset) != 0;
                            if (original != native)
                                differ_at(Plain(o->path) + "'s " + Plain(m_world.Names().Text(v.name.index)) + (native ? " is there" : " is not there") + " on the native side only");
                            return;
                        }
                        // Of a bone that the mesh does not ask for the original stores what its memory held before.
                        if (path == u"Engine.SkeletalMeshComponent.LocalAtoms" || path == u"Engine.AnimNode.CachedBoneAtoms")
                            if (ScriptObject* const mesh = m_program.IsA(o->type->id, m_program.Find(u"Engine.AnimNode")) ? Native::Field<ScriptObject*>(m_machine, *o, u"SkelComponent") : o; mesh && mesh->data)
                            {
                                Block original(v);
                                Import(v, original.data, m_to_guest.at(o) + Guest(v).offset);
                                const ScriptArray &theirs = As<ScriptArray>(original.data), &ours = As<ScriptArray>(o->data + v.offset), &asked = Native::Field<ScriptArray>(m_machine, *mesh, u"RequiredBones");
                                if (theirs.count == ours.count)
                                {
                                    const size_t one = v.element->element_size;
                                    for (int32_t bone = 0; bone < ours.count; bone++)
                                        if (std::find(asked.data, asked.data + asked.count, std::byte(bone)) == asked.data + asked.count)
                                            std::memcpy(theirs.data + one * size_t(bone), ours.data + one * size_t(bone), one);
                                    if (!Same(v, original.data, o->data + v.offset))
                                        differ_at(Plain(o->path) + ":" + Plain(m_world.Names().Text(v.name.index)) + Difference(v, original.data, o->data + v.offset));
                                    return;
                                }
                            }
                        if (path == u"Engine.DynamicLightEnvironmentComponent.State") // compared below
                        {
                            if (Read32(m_to_guest.at(o) + Guest(v).offset) && !m_engine.surroundings.contains(o))
                                differ_at(Plain(o->path) + ": surroundings on the original side only");
                            return;
                        }
                        if (path == u"Engine.RB_BodyInstance.BodyData") // compared above
                            return;
                        if (path == u"Engine.PhysicsAssetInstance.CollisionDisableTable") // `apart` of the engine's state has this
                            return;
                        for (size_t i = 0; const char16_t* name : { u"SHGame.AnimStateSlide.RootBoneJoint1", u"SHGame.AnimStateSlide.RootBoneJoint2", u"SHGame.AnimStateSlide.DistJoint" })
                        {
                            if (path == name)
                            {
                                const auto ours = m_engine.solid ? m_engine.solid->slides.find(o) : decltype(m_engine.solid->slides.end()){};
                                const bool native = m_engine.solid && ours != m_engine.solid->slides.end() && ours->second[i], original = Read32(m_to_guest.at(o) + Guest(v).offset) != 0;
                                m_slides_joined += native && original;
                                if (native != original)
                                    differ_at(Plain(o->path) + ": what keeps them upright is there on one side only");
                                return;
                            }
                            i++;
                        }
                        if (path == u"Engine.RB_ConstraintInstance.ConstraintData") // whether there is a joint
                        {
                            if ((Read32(m_to_guest.at(o) + Guest(v).offset) != 0) != (*reinterpret_cast<const uint32_t*>(o->data + v.offset) != 0))
                                differ_at(Plain(o->path) + ": a joint on one side only");
                            return;
                        }
                        // Of what a flag gives to a variable only whether it is 0: the original stores the flag's own bit.
                        if (path == u"Engine.SeqVar_Bool.bValue")
                        {
                            if (Read32(m_to_guest.at(o) + Guest(v).offset) != 0 != (As<int32_t>(o->data + v.offset) != 0))
                                differ_at(Plain(o->path) + ": a flag");
                            return;
                        }
                        // Meshes that an effect made for the picture lose their materials when the pool gets them back.
                        if (path == u"Engine.MeshComponent.Materials")
                            if (ScriptObject* const outer = Native::Field<ScriptObject*>(m_machine, *o, u"Outer"); outer && outer->type && m_program.IsA(outer->type->id, m_program.Find(u"Engine.EmitterPool")))
                                return;
                        if (path == u"SHGame.SHPawn.m_Statistics")
                        {
                            const auto own = m_engine.counted.find(o);
                            if (CountsFrom(m_to_guest.at(o) + Guest(v).offset) != (own != m_engine.counted.end() ? own->second : std::map<ScriptName, int32_t>{}))
                                differ_at(Plain(o->path) + ": how often it was counted");
                            return;
                        }
                        // What a mind's parts keep under names, which natively are lists.
                        if (path == u"OurGameAI.AIServiceLayerSimple.m_ServiceContainer" || path == u"OurGameAI.AIActionLayerComplexMapping.m_CommandActionMapping" || path == u"OurGameAI.AIActionLayerSimpleMapping.m_CommandActionMapping" ||
                            path == u"OurGameAI.AIServiceResources.m_ResourcesContainer" || path.ends_with(u".m_DataStore"))
                        {
                            if (is_new && !SameIndex(*o, path, m_to_guest.at(o) + Guest(v).offset))
                                differ_at(Plain(o->path) + ": what is under the names of " + Plain(path));
                            if (is_new)
                                return;
                        }
                        // The original leaves a matrix of a new model of wounds as it finds it, until the first blow.
                        if (is_new && path == u"SHGame.SHPawnDamageModel.m_Data")
                        {
                            const uint32_t list = m_to_guest.at(o) + Guest(v).offset, size = Guest(*v.element).element_size;
                            const ScriptArray& own = As<ScriptArray>(o->data + v.offset);
                            if (Read32(list + 4) != uint32_t(own.count))
                                return differ("wounds", std::to_string(Read32(list + 4)), std::to_string(own.count));
                            for (uint32_t i = 0; i < uint32_t(own.count); i++)
                                Each(*v.element->structure, [&](const ObjectVariable& part, uint32_t) {
                                    if (const std::u16string& called = m_world.Names().Text(part.name.index); called != u"m_BoneMatrix")
                                        check(part, Plain(o->path) + ":wound " + std::to_string(i) + "." + Plain(called), Read32(list) + i * size + Guest(part).offset, own.data + size_t(i) * v.element->element_size + part.offset);
                                });
                            return;
                        }
                        // Where the original keeps a new object among the others, and pointers of the engine.
                        if (is_new && (m_world.Names().Text(v.name.index) == u"ObjectInternalInteger" || (v.structure && Plain(m_program.Path(v.structure->id)) == "Core.Object.Pointer")))
                            return;
                        check(v, Plain(o->path) + ":" + Plain(m_world.Names().Text(v.name)), m_to_guest.at(o) + Guest(v).offset + k * Guest(v).element_size,
                              o->data + v.offset + size_t(k) * v.element_size);
                    });
                    std::tie(m_from_bodies, m_of_bodies) = exactly;
                }
                if (m_settings.Changes() != m_stored_settings.Changes())
                {
                    m_saved++;
                    if (const std::string what = SettingsDifference(); !what.empty())
                        differ_at("settings: " + what);
                }
                if (!SameActors(LevelsFrom(), m_engine.levels))
                    differ_at("the levels' lists of actors");
                for (const auto& [at, list] : { std::pair(376, &m_engine.spare_bodies), std::pair(388, &m_engine.spare_joints) })
                    if (SparesFrom(uint32_t(at)) != *list)
                        differ("spare instances", std::to_string(SparesFrom(uint32_t(at)).size()), std::to_string(list->size()));
                CompareLights(differ_at);
                if (!m_loose_emitters)
                    CompareEffects(differ);
                for (const auto& [c, face] : m_faces_worn)
                    CompareFace(m_to_guest.at(c), *c, differ);
                if (SoundsFrom() != m_engine.sounds)
                    differ_at("the list of playing sounds");
                if (const Native::SoundMixer mixer = MixerFrom(); mixer != m_engine.mixer)
                {
                    const Native::SoundMixer& own = m_engine.mixer;
                    differ_at(std::string("how sounds are mixed:") + (mixer.before != own.before ? " before" : "") + (mixer.now != own.now ? " now" : "") + (mixer.plain != own.plain ? " plain" : "") +
                              (mixer.aimed != own.aimed ? " aimed" : "") + (mixer.eq_before != own.eq_before ? " eq before" : "") + (mixer.eq_now != own.eq_now ? " eq now" : "") +
                              (mixer.eq_aimed != own.eq_aimed ? " eq aimed" : "") + (mixer.eq_mode != own.eq_mode ? " eq mode" : ""));
                    for (const auto& [name, sound] : mixer.aimed)
                        if (const auto it = own.aimed.find(name); it == own.aimed.end() || !(it->second == sound))
                            differ(Plain(m_world.Names().Text(name)), std::format("{:a} {:a} {:a}", sound.volume, sound.pitch, sound.voice_centre),
                                   it == own.aimed.end() ? "none" : std::format("{:a} {:a} {:a}", it->second.volume, it->second.pitch, it->second.voice_centre));
                }
                if (g_warnings != m_machine.Warnings().size())
                    differ("warnings", std::to_string(g_warnings) + (g_warnings ? std::format(" (the last from {:08X})", g_warned_from) : ""), std::to_string(m_machine.Warnings().size()) + (m_machine.Warnings().empty() ? "" : " (" + m_machine.Warnings()[0] + ")"));
            }
            PutBack();
            ForgetBodies();
            Restore(changed);
            RestoreSettings();
            Replant();
            ForgetNewObjects();
            return same ? 1 : 0;
        }

        void Protect()
        {
            DWORD before;
            for (const auto& [address, size] : m_blocks)
                VirtualProtect(GuestMemory::Base() + (address & ~(kPage - 1)), size + (address & (kPage - 1)), PAGE_READONLY, &before);
        }

    public:
        bool LoadMemory(const char* path)
        {
            FILE* f = nullptr;
            if (fopen_s(&f, path, "rb") != 0 || !f)
                return false;
            uint8_t head[8];
            bool ok = true;
            while (ok && std::fread(head, 1, sizeof(head), f) == sizeof(head))
            {
                const auto word = [&](int i) { return uint32_t(head[i]) << 24 | uint32_t(head[i + 1]) << 16 | uint32_t(head[i + 2]) << 8 | head[i + 3]; };
                const uint32_t address = word(0), size = word(4);
                ok = uint64_t(address) + size <= GuestMemory::kSize && std::fread(GuestMemory::Base() + address, 1, size, f) == size;
                m_blocks.emplace_back(address, size);
            }
            std::fclose(f);
            return ok && !m_blocks.empty();
        }

    private:
        Native::ScriptProgram& m_program;
        Native::ObjectWorld m_world;
        Native::ScriptMachine m_machine;
        Native::SettingsFiles m_settings, m_stored_settings; // the second as the title has them
        uint64_t m_saved = 0;
        Native::EngineState m_engine;
        uint32_t m_rounds;
        std::string m_only;
        uint32_t m_show, m_shown = 0;
        bool m_list, m_small_numbers = false, m_about_states = false;
        std::vector<ScriptName> m_state_names, m_own_states;
        std::array<uint64_t, 512> m_reached{};
        std::unique_ptr<PPCContext> m_ctx = std::make_unique<PPCContext>();
        std::mt19937_64 m_random;
        std::vector<std::pair<uint32_t, uint32_t>> m_blocks;
        std::unordered_map<uint32_t, std::u16string> m_guest_names;
        uint32_t m_names_arena = kArena + 0x400000;
        bool m_diary_names = false, m_collectible_names = false;
        std::unordered_map<std::u16string, uint32_t> m_guest_name_index, m_guest_objects;
        std::unordered_map<uint32_t, uint32_t> m_name_to_native;
        std::unordered_map<uint32_t, ScriptObject*> m_to_native;
        std::unordered_map<const ScriptObject*, uint32_t> m_to_guest;
        std::map<uint32_t, ScriptObject*> m_by_address;
        std::map<Native::DefinitionId, GuestVariable> m_variables;
        std::map<Native::DefinitionId, std::vector<ScriptObject*>> m_candidates;
        std::vector<ScriptObject*> m_defaults;
        std::unordered_map<const ScriptObject*, BodyFacts> m_bodies;
        std::vector<ScriptObject*> m_spare_bodies, m_spare_joints;
        uint64_t m_bodies_compared = 0, m_bodies_led = 0, m_bodies_free = 0;
        std::unordered_map<const ScriptObject*, std::vector<std::pair<const std::byte*, std::vector<std::byte>>>> m_before;
        std::vector<std::unique_ptr<ScriptObject>> m_foreign;
        std::vector<ScriptName> m_names;
        std::map<Native::DefinitionId, int32_t> m_last_numbers; // of the names that the original has made up for each class
        std::unordered_map<const ScriptObject*, std::string> m_state_before;
        std::vector<ScriptObject*> m_reached_objects;
        std::map<Native::DefinitionId, std::vector<ScriptObject*>> m_live; // by class
        std::set<ScriptObject*> m_lent; // default objects that stand in for something this time
        std::map<std::u16string, std::vector<ScriptObject*>> m_examples; // by class, with the default objects
    };
}

int main(int argc, char** argv)
{
    uint32_t rounds = 10, show = 20;
    std::string only;
    bool list = false;
    std::vector<std::string> files;
    for (int i = 1; i < argc; i++)
    {
        if (!std::strcmp(argv[i], "--rounds") && i + 1 < argc)
            rounds = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--show") && i + 1 < argc)
            show = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--only") && i + 1 < argc)
            only = argv[++i];
        else if (!std::strcmp(argv[i], "--part") && i + 2 < argc) // K N: every Nth pose of a node from the Kth on
            g_part = uint32_t(std::strtoul(argv[++i], nullptr, 10)), g_parts = std::max(1u, uint32_t(std::strtoul(argv[++i], nullptr, 10)));
        else if (!std::strcmp(argv[i], "--share") && i + 2 < argc) // K N: every Nth thing to compare from the Kth on
            g_share = uint32_t(std::strtoul(argv[++i], nullptr, 10)), g_shares = std::max(1u, uint32_t(std::strtoul(argv[++i], nullptr, 10)));
        else if (!std::strcmp(argv[i], "--from") && i + 1 < argc) // N: other numbers thought up, for frames and solid bodies
            g_from = uint32_t(std::strtoul(argv[++i], nullptr, 10));
        else if (!std::strcmp(argv[i], "--notes")) // how each run with a note of an animation went
            g_list_notes = true;
        else if (!std::strcmp(argv[i], "--list"))
            list = true;
        else
            files.emplace_back(argv[i]);
    }
    if (files.size() < 3)
    {
        std::printf("usage: NativeScriptTest <xex> <memory file> <package>...\n");
        return 77;
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 4096);
    Native::ScriptProgram program;
    for (size_t i = 2; i < files.size(); i++)
    {
        std::string error;
        const std::filesystem::path path(files[i]);
        auto package = Native::Package::Load(path, error);
        if (!package || !program.Add(path.stem().u16string(), std::move(*package), error))
        {
            std::printf("%s: %s\n", files[i].c_str(), error.c_str());
            return 1;
        }
    }
    if (!GuestMemory::Init() || !GuestMemory::LoadXex(files[0]))
        return 1;
    GuestMemory::InstallFunctionTable(PPCFuncMappings, Unmapped);
    Comparison comparison(program, rounds, only, show, list);
    if (!comparison.LoadMemory(files[1].c_str()))
    {
        std::printf("cannot read %s\n", files[1].c_str());
        return 1;
    }
    AddVectoredExceptionHandler(1, OnFault);
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* e) -> LONG {
        const auto& r = *e->ExceptionRecord;
        std::printf("access %llu at guest %llX, %s\n", static_cast<unsigned long long>(r.ExceptionInformation[0]),
                    static_cast<unsigned long long>(r.ExceptionInformation[1] - reinterpret_cast<uint64_t>(GuestMemory::Base())), g_watching ? "in the original" : "outside of it");
        std::printf("crash %08lX at +%llX in %s\n", e->ExceptionRecord->ExceptionCode,
                    static_cast<unsigned long long>(reinterpret_cast<uint64_t>(e->ExceptionRecord->ExceptionAddress) - reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr))),
                    g_running.c_str());
        void* from[24];
        for (USHORT i = 0, count = CaptureStackBackTrace(0, 24, from, nullptr); i < count; i++)
            std::printf(" +%llX", static_cast<unsigned long long>(reinterpret_cast<uint64_t>(from[i]) - reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr))));
        std::printf("\n");
        std::fflush(stdout);
        TerminateProcess(GetCurrentProcess(), 1);
        return EXCEPTION_EXECUTE_HANDLER;
    });
    // A call that never returns ends the test.
    std::thread([] {
        for (uint64_t last = ~0ull;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(20));
            if (g_runs == last)
            {
                std::printf("no end: %s\n", g_running.c_str());
                std::fflush(stdout);
                TerminateProcess(GetCurrentProcess(), 1);
            }
            last = g_runs;
        }
    }).detach();
    int code = 1;
    try
    {
        comparison.ReadSettings(std::filesystem::path(files[2]).parent_path() / "Coalesced_INT.bin");
        code = comparison.Run();
    }
    catch (const std::exception& e)
    {
        std::printf("%s (%s)\n", e.what(), g_running.c_str());
    }
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), UINT(code));
}
