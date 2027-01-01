// Part of script_test.cpp: what the original tells the console's sound library while it plays. A saved state has no such library, so that the voices are made up
// while `g_voices` is set, and what happens to them is written down. Otherwise the original's own functions run.

struct ToldVoices
{
    std::vector<std::string> said;
    std::vector<uint32_t> sources;           // the original's
    std::vector<std::vector<bool>> ends, comes; // by frame and voice: that a sound has been played to its end, or comes round
    std::vector<bool> fails;                 // that one cannot be played, by the number of times that one begins
    size_t frame = 0, begun = 0;
    uint32_t table = 0, voices = 0, buffer = 0;
    float ratio = 1, cutoff = 1, resonance = 1;

    uint32_t Voice(size_t i) const { return voices + 16 * uint32_t(i); }
    size_t OfSource(uint32_t source) const { return size_t(std::ranges::find(sources, source) - sources.begin()); }
    size_t OfVoice(uint32_t voice) const { return (voice - voices) / 16; }
    bool Fails() { return fails[begun++ % fails.size()]; }
    void Say(const std::string& what) { said.push_back(std::format("{}: {}", frame, what)); }
    template <typename Values> void Say(const std::string& what, const Values& values)
    {
        std::string all = what;
        for (const float value : values)
            all += std::format(" {:a}", value);
        Say(all);
    }
};
static ToldVoices* g_voices = nullptr;

#define SAID_INSTEAD(address, ...)                                        \
    extern "C" void __imp__sub_##address(PPCContext& ctx, uint8_t* base); \
    PPC_FUNC(sub_##address)                                               \
    {                                                                     \
        if (!g_voices)                                                    \
            return __imp__sub_##address(ctx, base);                       \
        const auto real = [](uint32_t at) { return std::bit_cast<float>(GuestMemory::Read32(at)); }; \
        (void)real;                                                       \
        __VA_ARGS__;                                                      \
    }

// Of the sound device
SAID_INSTEAD(829F81A0, // the sound file in the library's memory
    if (g_voices->Fails()) g_voices->Say("it cannot be played"), ctx.r3.u64 = 0;
    else
    {
        const uint32_t channels = GuestMemory::Read32(ctx.r4.u32 + 112); // one for each number of channels
        ctx.r3.u64 = g_voices->buffer + 96 * channels, GuestMemory::Write32(ctx.r3.u32 + 76, channels);
    })
SAID_INSTEAD(829FAE48, // a voice for it
    const size_t i = g_voices->OfSource(ctx.r3.u32);
    g_voices->Say(std::format("{} begins, echoes {}, radio {}, equalised {}", i, GuestMemory::Read32(ctx.r3.u32 + 20) != 0, GuestMemory::Read32(ctx.r3.u32 + 24) != 0, GuestMemory::Read32(GuestMemory::Read32(ctx.r3.u32 + 8) + 64) != 0));
    GuestMemory::Write32(ctx.r3.u32 + 56, g_voices->Voice(i)); ctx.r3.u64 = 1)
SAID_INSTEAD(829FA840, GuestMemory::Write32(ctx.r3.u32 + 56, 0)) // the voice goes
SAID_INSTEAD(829FB510, // how loud each speaker is
    std::vector<float> values{ g_voices->ratio, g_voices->cutoff, g_voices->resonance }; for (uint32_t i = 0; i < 8; i++) values.push_back(real(ctx.r4.u32 + 4 * i));
    g_voices->Say(std::format("{} sounds like", g_voices->OfSource(ctx.r3.u32)), values))
SAID_INSTEAD(829FB828, (void)ctx) // how loud it is where it echoes
SAID_INSTEAD(829FB930, (void)ctx) // and on the radio
SAID_INSTEAD(829FA4F8, std::vector<float> values; for (uint32_t i = 0; i < 13; i++) values.push_back(real(ctx.r4.u32 + 8 + 4 * i)); g_voices->Say("echo", values))
SAID_INSTEAD(829FA6A8, std::vector<float> values; for (uint32_t i = 0; i < 7; i++) values.push_back(real(ctx.r4.u32 + 8 + 4 * i)); g_voices->Say("equaliser", values))
// Of a made-up voice, in whose table these are
SAID_INSTEAD(829F9CC8, g_voices->ratio = float(ctx.f1.f64), ctx.r3.u64 = 0)
SAID_INSTEAD(829F7A40, g_voices->cutoff = real(ctx.r4.u32 + 4), g_voices->resonance = real(ctx.r4.u32 + 8), ctx.r3.u64 = 0)
SAID_INSTEAD(829F7B60, g_voices->Say(std::format("{} plays", g_voices->OfVoice(ctx.r3.u32))), ctx.r3.u64 = 0)
SAID_INSTEAD(829F8138, g_voices->Say(std::format("{} {}", g_voices->OfVoice(ctx.r3.u32), ctx.r4.u32 ? "stops" : "waits")), ctx.r3.u64 = 0)
SAID_INSTEAD(829F9B90, g_voices->Say(std::format("{} has its last round", g_voices->OfVoice(ctx.r3.u32))), ctx.r3.u64 = 0)
SAID_INSTEAD(829F8478, GuestMemory::Write32(ctx.r4.u32 + 4, g_voices->ends[g_voices->frame][g_voices->OfVoice(ctx.r3.u32)] ? 0 : 1), ctx.r3.u64 = 0)
#undef SAID_INSTEAD
