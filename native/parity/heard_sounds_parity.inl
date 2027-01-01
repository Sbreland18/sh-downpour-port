// Part of ParityTest (script_test.cpp): what is heard. Sounds start, fade and stop for a few frames while the player walks about, and everything that the
// original tells its voices is compared, and what it remembers of each sound.

        class SaidVoices : public Native::Voices
        {
        public:
            explicit SaidVoices(ToldVoices& told) : m_told(told), m_comes(32) {}
            void BeginFrame() { for (size_t i = 0; i < m_comes.size(); i++) m_comes[i] = m_comes[i] || m_told.comes[m_told.frame][i]; }
            bool Take(size_t i, const Native::HeardWave&, const Native::VoiceSound& sound) override
            {
                if (m_told.Fails())
                    return m_told.Say("it cannot be played"), false;
                m_told.Say(std::format("{} begins, echoes {}, radio {}, equalised {}", i, sound.echoes, sound.radio, sound.equalised));
                Change(i, sound);
                return true;
            }
            void Change(size_t i, const Native::VoiceSound& sound) override
            {
                std::vector<float> values{ sound.pitch, sound.cutoff, sound.resonance };
                values.insert(values.end(), sound.volumes.begin(), sound.volumes.end());
                m_told.Say(std::format("{} sounds like", i), values);
            }
            void Play(size_t i) override { m_told.Say(std::format("{} plays", i)), m_comes[i] = false; }
            void Pause(size_t i) override { m_told.Say(std::format("{} waits", i)); }
            void Stop(size_t i) override { m_told.Say(std::format("{} stops", i)), m_comes[i] = false; }
            Now How(size_t i) override
            {
                if (m_told.ends[m_told.frame][i])
                    return Now::Ended;
                return std::exchange(m_comes[i], char(false)) ? Now::CameRound : Now::Plays;
            }
            void LastRound(size_t i) override { m_told.Say(std::format("{} has its last round", i)); }
            float Seconds(size_t) override { return 0.0f; }
            void Tune(const Native::Echo& echo, const Native::Equaliser& equaliser) override { m_told.Say("echo", echo.settings), m_told.Say("equaliser", equaliser.settings); }

        private:
            ToldVoices& m_told;
            std::vector<char> m_comes;
        };

        static uint32_t SoundDevice() { return Read32(Read32(Read32(kEngine) + 1116) + 220); }
        // What the original's device and its components keep
        std::unique_ptr<Native::SoundPlayer> PlayerFrom(Native::Voices& out)
        {
            const auto real = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto vector = [&](uint32_t at) { return Native::Vector{ real(at), real(at + 4), real(at + 8) }; };
            const auto each = [](uint32_t map, const auto& what) {
                const uint32_t bits = Read32(map + 28) ? Read32(map + 28) : map + 12;
                for (uint32_t i = 0; i < Read32(map + 4); i++)
                    if (Read32(bits + 4 * (i / 32)) >> (i % 32) & 1)
                        what(Read32(map) + 16 * i);
            };
            const uint32_t device = SoundDevice(), effects = Read32(device + 572);
            auto player = std::make_unique<Native::SoundPlayer>(out, Read32(device + 108));
            std::map<uint32_t, std::shared_ptr<Native::HeardWave>> waves;
            std::map<uint32_t, ScriptObject*> by_number;
            for (ScriptObject* const node : m_live[m_program.Find(u"Engine.SoundNode")])
                by_number[Read32(m_to_guest.at(node) + 4)] = node;
            for (uint32_t c = 0; c < Read32(device + 96); c++)
            {
                const uint32_t component = Read32(Read32(device + 92) + 4 * c);
                if (!component)
                    continue;
                Native::HeardSound& heard = player->sounds[NativeAt(component)];
                each(component + 148, [&](uint32_t at) {
                    ScriptObject* const node = ObjectFrom(at);
                    const uint32_t data = Read32(component + 136) + Read32(at + 4);
                    Native::NodeMemory& memory = heard.nodes[node];
                    memory.begins = Read32(data) != 0;
                    const auto is = [&](const char16_t* kind) { return m_program.IsA(node->type->id, m_program.Find(kind)); };
                    if (is(u"Engine.SoundNodeAmbient") || is(u"Engine.SoundNodeModulator"))
                        memory.volume = real(data + 4), memory.pitch = real(data + 8);
                    if (is(u"Engine.SoundNodeAmbientNonLoop"))
                        memory.wait = real(data + 12), memory.index = int32_t(Read32(data + 16));
                    else if (is(u"Engine.SoundNodeLooping"))
                        memory.count = int32_t(Read32(data + 4)), memory.ended = int32_t(Read32(data + 8));
                    else if (is(u"Engine.SoundNodeDelay"))
                        memory.wait = real(data + 4), memory.since = real(data + 8);
                    else if (is(u"Engine.SoundNodeRandom") || is(u"Engine.SoundNodeConcatenator"))
                        memory.index = int32_t(Read32(data + 4));
                });
                for (uint32_t i = 0; i < Read32(component + 128); i++)
                {
                    const uint32_t at = Read32(Read32(component + 124) + 4 * i);
                    auto wave = waves[at] = std::make_shared<Native::HeardWave>();
                    const auto flag = [&](uint32_t offset) { return Read32(at + offset) != 0; };
                    wave->wave = ObjectFrom(at), wave->tells = ObjectFrom(at + 4), wave->sound = ObjectFrom(at + 8);
                    wave->volume = real(at + 12), wave->times = real(at + 16), wave->priority = real(at + 20), wave->centre = real(at + 24), wave->radio = real(at + 28);
                    wave->rounds = Native::HeardWave::Rounds(Read32(at + 32));
                    wave->started = flag(36), wave->ended = flag(40), wave->told = flag(44), wave->placed = flag(48), wave->begins_anew = flag(52);
                    wave->stereo = real(at + 56), wave->bass = real(at + 60);
                    wave->equalised = flag(64), wave->always = flag(68), wave->interface = flag(72), wave->music = flag(76), wave->echoes = flag(80);
                    wave->treble = real(at + 84), wave->pitch = real(at + 88), wave->place = vector(at + 104);
                    const auto by = by_number.find(Read32(at + 120));
                    wave->by = { by == by_number.end() ? nullptr : by->second, int32_t(Read32(at + 124)) };
                    heard.waves.push_back(wave);
                }
                each(component + 208, [&](uint32_t at) { heard.come_round.emplace_back(ObjectFrom(at), waves.at(Read32(at + 4))); });
            }
            player->free.clear();
            std::map<uint32_t, size_t> numbers;
            for (uint32_t i = 0; i < Read32(device + 108); i++)
            {
                const uint32_t source = Read32(Read32(device + 104) + 4 * i);
                numbers[source] = i;
                Native::SoundPlayer::Voice& voice = player->voices[i];
                voice.asked = Read32(source + 40), voice.heard = Read32(source + 44);
                if (const uint32_t wave = Read32(source + 8))
                {
                    voice.wave = waves.at(wave);
                    voice.plays = Read32(source + 12) != 0, voice.waits = Read32(source + 16) != 0, voice.echoes = Read32(source + 20) != 0, voice.radio = Read32(source + 24) != 0;
                }
            }
            for (uint32_t i = 0; i < Read32(device + 120); i++)
                player->free.push_back(numbers.at(Read32(Read32(device + 116) + 4 * i)));
            const auto echo = [&](uint32_t at) {
                Native::Echo one{ std::bit_cast<double>(uint64_t(Read32(at)) << 32 | Read32(at + 4)), {} };
                for (uint32_t i = 0; i < one.settings.size(); i++)
                    one.settings[i] = real(at + 8 + 4 * i);
                return one;
            };
            player->echo_kind = uint8_t(Read32(effects + 12)), player->echo_before = echo(effects + 16), player->echo_now = echo(effects + 76), player->echo_aimed = echo(effects + 136);
            const uint32_t ear = Read32(device + 192);
            player->ears = { { vector(ear + 4), vector(ear + 16), vector(ear + 28), vector(ear + 40) } };
            for (uint32_t i = 0; i < 16; i++)
                player->from_ear.m[i / 4][i % 4] = real(device + 864 + 4 * i);
            for (ScriptObject* const room : m_live[m_program.Find(u"Engine.ReverbVolume")])
                player->rooms[room] = int32_t(Read32(m_to_guest.at(room) + 4));
            player->turn = Read32(device + 208);
            return player;
        }
        std::vector<std::string> PlayerInWords(const Native::SoundPlayer& player)
        {
            std::vector<std::string> all;
            const auto path = [](const ScriptObject* o) { return o ? Plain(o->path) : std::string("none"); };
            const auto place = [](const Native::Vector& v) { return std::format("({:a} {:a} {:a})", v.x, v.y, v.z); };
            const auto in_words = [&](const Native::HeardWave& w) {
                return std::format("{} of {} by {} {}, tells {}: {:a} {:a} {:a} {:a} {:a} {:a} {:a} {:a} {:a} rounds {} flags {}{}{}{}{}{}{}{}{}{} at {}", path(w.wave), path(w.sound), path(w.by.first), w.by.second, path(w.tells), w.volume,
                    w.times, w.priority, w.centre, w.radio, w.stereo, w.bass, w.treble, w.pitch, int(w.rounds), int(w.started), int(w.ended), int(w.told), int(w.begins_anew), int(w.placed), int(w.equalised), int(w.always), int(w.interface),
                    int(w.music), int(w.echoes), place(w.place));
            };
            for (const auto& [sound, heard] : player.sounds)
            {
                const std::string of = path(sound) + ": ";
                for (size_t i = 0; i < heard.waves.size(); i++)
                    all.push_back(of + std::format("wave {} ", i) + in_words(*heard.waves[i]));
                for (const auto& [node, n] : heard.nodes)
                    all.push_back(of + path(node) + std::format(" {} {:a} {:a} {:a} {:a} {} {} {}", n.begins, n.volume, n.pitch, n.wait, n.since, n.count, n.ended, n.index));
                for (const auto& [node, wave] : heard.come_round)
                    all.push_back(of + path(node) + " heard of " + in_words(*wave));
            }
            for (size_t i = 0; i < player.voices.size(); i++)
                if (const auto& voice = player.voices[i]; voice.wave)
                    all.push_back(std::format("voice {} {} {} {}{}{}{} ", i, voice.asked, voice.heard, int(voice.plays), int(voice.waits), int(voice.echoes), int(voice.radio)) + in_words(*voice.wave));
            std::string free = "free:";
            for (const size_t i : player.free)
                free += " " + std::to_string(i);
            all.push_back(free);
            for (const auto& [name, echo] : { std::pair{ "before", &player.echo_before }, { "now", &player.echo_now }, { "aimed", &player.echo_aimed } })
            {
                std::string text = std::format("echo {} {} {:a}", name, player.echo_kind, echo->time);
                for (const float value : echo->settings)
                    text += std::format(" {:a}", value);
                all.push_back(text);
            }
            std::string ear = "ear:";
            for (const auto& row : player.from_ear.m)
                for (const float value : row)
                    ear += std::format(" {:a}", value);
            all.push_back(ear);
            std::ranges::sort(all);
            return all;
        }

        // Where the ears of somebody are who looks from some place. 82BF8D50
        void RunEars(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            using Native::Vector;
            std::mt19937 numbers(37);
            const auto any = [&](uint32_t several) { return uint32_t(numbers() % several); };
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            for (ScriptObject* const player : m_live[m_program.Find(u"SHGame.SHPlayerController")])
            {
                if (player->is_template || m_world.IsClassDefault(*player))
                    continue;
                ScriptObject* const camera = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(player), u"PlayerCamera"));
                ScriptObject* const mode = camera ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *camera, u"ActiveCameraMode")) : nullptr;
                ScriptObject* const cheats = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *player, u"CheatManager"));
                ScriptObject* const person = camera ? m_machine.Use(Native::Inside(m_machine, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target")) : nullptr;
                if (!person)
                    continue;
                for (uint32_t round = 0; round < m_rounds; round++)
                {
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *m_machine.Use(&to)->type->by_name.at({ m_world.Names().Index(name), 0 });
                        puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                        return puts.back().value->data;
                    };
                    if (mode)
                        As<float>(put(*mode, u"AudioListenerFixedDistance")) = any(3) ? between(0, 300) : 0.0f;
                    if (cheats)
                        As<float>(put(*cheats, u"OverrideAudioListener")) = any(3) ? 0.0f : between(-50, 400), As<bool>(put(*cheats, u"bFixAudioListenerCentre")) = any(4) != 0;
                    if (any(10) == 0)
                        As<ScriptObject*>(put(*player, u"Pawn")) = nullptr;
                    const Vector at = Native::Field<Vector>(m_machine, *person, u"Location");
                    const float width = any(2) ? 300.0f : 2000.0f;
                    const Vector from{ at.x + between(-width, width), at.y + between(-width, width), at.z + between(-width, width) * 0.5f };
                    const Native::Rotator turn{ int32_t(any(65536)), int32_t(any(65536)), any(2) ? 0 : int32_t(any(65536)) };
                    Native::Ear ours;
                    Vector theirs;
                    std::string why;
                    const int outcome = Both("the ears", std::format("{} {} {}, {} {} {}", from.x, from.y, from.z, turn.pitch, turn.yaw, turn.roll), *player, round, why, [&] { PutNatively(puts), ours = Native::EarsOf(m_machine, m_engine, *player, from, turn); }, [&] {
                        PutInOriginal(puts);
                        const uint32_t seen = Allocate(64);
                        const Native::Matrix turned = Native::Matrix::FromRotationAndOrigin(turn, from);
                        for (uint32_t i = 0; i < 16; i++)
                            Write32(seen + 4 * i, std::bit_cast<uint32_t>(turned.m[i / 4][i % 4]));
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = m_to_guest.at(player), ctx.r4.u64 = seen;
                        const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82BF8D50));
                        theirs = { std::bit_cast<float>(Read32(seen + 48)), std::bit_cast<float>(Read32(seen + 52)), std::bit_cast<float>(Read32(seen + 56)) };
                        return failed; }, [&](const Check&, const Differ& differ) {
                        if (!(ours.place == theirs))
                            differ("where they are", std::format("{} {} {}", theirs.x, theirs.y, theirs.z), std::format("{} {} {}", ours.place.x, ours.place.y, ours.place.z)); });
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
            }
            Report("where the ears are", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
        void RunHeardSounds(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            if (!m_engine.audible || !m_engine.audio)
                return;
            using Vector = Native::Vector;
            using ScriptName = Native::ScriptName;
            const auto live = [&](const char16_t* cls) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* const o : m_live[m_program.Find(cls)])
                    if (!o->is_template && !m_world.IsClassDefault(*o))
                        all.push_back(o);
                return all;
            };
            const std::vector<ScriptObject*> components = live(u"Engine.AudioComponent"), cues = live(u"Engine.SoundCue"), waves = live(u"Engine.SoundNodeWave"), rooms = live(u"Engine.ReverbVolume"), ambient = live(u"Engine.SoundNodeAmbient"),
                                             with_parameter = live(u"Engine.SoundNodeWaveParam");
            if (components.empty() || cues.empty())
                return;
            std::mt19937 numbers(31);
            const auto any = [&](uint32_t several) { return uint32_t(numbers() % several); };
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            const auto one_of = [&](const std::vector<ScriptObject*>& all) { return m_machine.Use(all[any(uint32_t(all.size()))]); };
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            constexpr uint32_t kSeconds = 0x83737500, kClock = 0x837A0FB8; // -31885:29952, -31878:4024
            const uint32_t device = SoundDevice();
            enum Kind { kStart, kHalt, kFadeIn, kFadeOut, kSilence, kWave, kKinds };
            struct Step
            {
                uint32_t frame;
                Kind kind;
                ScriptObject *sound, *wave;
                float seconds, volume;
                ScriptName name;
            };
            struct Frame
            {
                float seconds;
                bool goes_on;
                Native::Ear ear;
            };
            for (uint32_t round = 0; round < 4 * m_rounds; round++)
            {
                std::vector<Put> puts;
                const auto put = [&](ScriptObject& to, const char16_t* name) -> std::byte* {
                    const ObjectVariable& v = *m_machine.Use(&to)->type->by_name.at({ m_world.Names().Index(name), 0 });
                    puts.push_back({ &to, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                const auto flag = [&](ScriptObject& to, const char16_t* name, bool value) { As<bool>(put(to, name)) = value; };
                const auto real = [&](ScriptObject& to, const char16_t* name, float value) { As<float>(put(to, name)) = value; };
                const Vector centre = !rooms.empty() && any(2) ? Native::Field<Vector>(m_machine, *one_of(rooms), u"Location") : Vector{ between(-5000, 5000), between(-5000, 5000), between(-500, 500) };
                const auto close_by = [&](float most) { return Vector{ centre.x + between(-most, most), centre.y + between(-most, most), centre.z + between(-most, most) }; };

                std::vector<ScriptObject*> used;
                const uint32_t several = 1 + any(any(4) ? 6 : 40);
                for (uint32_t i = 0; i < several; i++)
                {
                    ScriptObject& sound = *one_of(components);
                    if (std::ranges::find(used, &sound) != used.end())
                        continue;
                    used.push_back(&sound);
                    flag(sound, u"bUseOwnerLocation", any(2)), flag(sound, u"bAllowSpatialization", any(6)), flag(sound, u"bShouldRemainActiveIfDropped", any(3) == 0);
                    As<Vector>(put(sound, u"Location")) = close_by(1500), As<Vector>(put(sound, u"ComponentLocation")) = close_by(1500);
                    real(sound, u"VolumeMultiplier", any(3) ? 1.0f : between(0, 1.5f)), real(sound, u"PitchMultiplier", any(3) ? 1.0f : between(0.3f, 2.2f)), real(sound, u"HighFrequencyGainMultiplier", any(3) ? 1.0f : between(0, 1));
                    if (any(3) == 0)
                        real(sound, u"AdjustVolumeStartTime", between(0, 0.1f)), real(sound, u"AdjustVolumeStopTime", between(0.1f, 0.5f)), real(sound, u"AdjustVolumeTargetVolume", between(0, 2)), real(sound, u"CurrAdjustVolumeTargetVolume", between(0, 2));
                    ScriptObject* cue = Native::Field<ScriptObject*>(m_machine, sound, u"SoundCue");
                    if (!Native::Field<bool>(m_machine, sound, u"bWasPlaying"))
                        As<ScriptObject*>(put(sound, u"SoundCue")) = cue = any(20) ? one_of(cues) : nullptr;
                    if (!cue)
                        continue;
                    ScriptObject* first = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(cue), u"FirstNode");
                    if (any(8) == 0)
                        if (const auto& from = any(2) ? ambient : with_parameter; !from.empty())
                            As<ScriptObject*>(put(*cue, u"FirstNode")) = first = one_of(from);
                    if (any(3) == 0)
                        real(*cue, u"Duration", any(2) ? 0.0f : between(0.01f, 0.3f));
                    As<int32_t>(put(*cue, u"MaxConcurrentPlayCount")) = any(4) ? 0 : 1;
                    if (!first)
                        continue;
                    for (ScriptObject* const node : Native::SoundNodesOf(m_machine, *first))
                    {
                        const auto is = [&](const char16_t* kind) { return m_program.IsA(node->type->id, m_program.Find(kind)); };
                        const bool placed = is(u"Engine.SoundNodeAmbient");
                        if (any(3) && (placed || is(u"Engine.SoundNodeAttenuation")))
                        {
                            real(*node, u"RadiusMin", any(3) ? between(0, 800) : 0.0f), real(*node, u"RadiusMax", between(800, 3000)), real(*node, u"dBAttenuationAtMax", between(-60, 0));
                            real(*node, u"LPFRadiusMin", between(0, 800)), real(*node, u"LPFRadiusMax", between(700, 3000));
                            for (const char16_t* const name : { u"bAttenuate", u"bSpatialize", u"bAttenuateWithLPF" })
                                flag(*node, name, any(4));
                            As<uint8_t>(put(*node, placed ? u"DistanceModel" : u"DistanceAlgorithm")) = uint8_t(any(5));
                            if (!placed)
                                As<uint8_t>(put(*node, u"DistanceType")) = uint8_t(any(4));
                        }
                        if (is(u"Engine.SoundNodeRandom"))
                            flag(*node, u"bRandomizeWithoutReplacement", any(2));
                        if (is(u"Engine.SoundNodeLooping"))
                            flag(*node, u"bLoopIndefinitely", any(2)), real(*node, u"LoopCountMin", float(any(3))), real(*node, u"LoopCountMax", float(any(4)));
                        if (is(u"Engine.SoundNodeDelay"))
                            real(*node, u"DelayMin", between(0, 0.1f)), real(*node, u"DelayMax", between(0, 0.3f));
                        if (is(u"Engine.SoundNodeAmbientNonLoop"))
                            real(*node, u"DelayMin", between(0, 0.1f)), real(*node, u"DelayMax", between(0, 0.2f));
                        if (is(u"Engine.SoundNodeModulator"))
                            real(*node, u"PitchMin", between(0.5f, 1)), real(*node, u"VolumeMin", between(0.2f, 1));
                    }
                }
                if (any(3) == 0)
                    As<int32_t>(put(*m_engine.audio, u"MaxChannels")) = int32_t(1 + any(8));
                flag(*m_engine.audio, u"bHeadphonesOutput", any(4) == 0), real(*m_engine.audio, u"HeadphonesMixRatio", between(0, 1)), real(*m_engine.audio, u"TransientMasterVolume", any(3) ? 1.0f : between(0, 1));
                flag(*m_engine.audio, u"bGameWasTicking", any(8));

                std::vector<Frame> frames(1 + any(10));
                std::vector<Step> steps;
                for (ScriptObject* const sound : used)
                    for (uint32_t i = 1 + any(3); i > 0; i--)
                        steps.push_back({ any(4) ? 0 : any(uint32_t(frames.size())), i == 1 ? kStart : Kind(any(kKinds)), sound, one_of(waves), any(3) ? between(0, 0.3f) : any(2) ? 0.0f : -1.0f, between(0, 1.5f),
                            with_parameter.empty() ? ScriptName{} : Native::Field<ScriptName>(m_machine, *one_of(with_parameter), u"WaveParameterName") });
                std::erase_if(steps, [&](const Step& s) { return s.kind == kSilence && any(4); });
                std::ranges::stable_sort(steps, {}, &Step::frame);
                for (Frame& f : frames)
                {
                    const Native::Matrix turned = Native::Matrix::FromRotationAndOrigin({ int32_t(any(65536)), int32_t(any(65536)), int32_t(any(65536)) }, {});
                    const auto axis = [&](int k) { return Vector{ turned.m[size_t(k)][0], turned.m[size_t(k)][1], turned.m[size_t(k)][2] }; };
                    f = { between(0.01f, 0.1f), any(8) != 0, { close_by(300), axis(2), axis(1), axis(0) } };
                }

                ToldVoices ours, theirs;
                ours.fails.resize(64);
                for (size_t i = 0; i < ours.fails.size(); i++)
                    ours.fails[i] = any(12) == 0;
                const uint32_t ends = 2 + any(20), comes = 1 + any(6);
                for (size_t f = 0; f < frames.size(); f++)
                {
                    ours.ends.emplace_back(32), ours.comes.emplace_back(32);
                    for (size_t i = 0; i < 32; i++)
                        ours.ends[f][i] = any(ends) == 0, ours.comes[f][i] = any(comes) == 0;
                }
                theirs = ours;
                for (uint32_t i = 0; i < Read32(device + 108); i++)
                    theirs.sources.push_back(Read32(Read32(device + 104) + 4 * i));
                const double clock = std::bit_cast<double>(uint64_t(Read32(kClock)) << 32 | Read32(kClock + 4));

                SaidVoices voices(ours);
                std::unique_ptr<Native::SoundPlayer> player, other;
                const auto native = [&] {
                    player = PlayerFrom(voices);
                    m_engine.sound_player = player.get();
                    PutNatively(puts);
                    double now = clock;
                    for (size_t f = 0, s = 0; f < frames.size(); f++)
                    {
                        ours.frame = f;
                        m_engine.mixer.clock = now += double(frames[f].seconds);
                        for (; s < steps.size() && steps[s].frame == f; s++)
                            switch (const Step& step = steps[s]; step.kind)
                            {
                            case kStart: Native::StartSound(m_machine, m_engine, *step.sound); break;
                            case kHalt: Native::HaltSound(m_machine, m_engine, *step.sound); break;
                            case kFadeIn: Native::FadeSoundIn(m_machine, m_engine, *step.sound, step.seconds, step.volume); break;
                            case kFadeOut: Native::FadeSoundOut(m_machine, m_engine, *step.sound, step.seconds, step.volume); break;
                            case kSilence: Native::StopSounds(m_machine, m_engine, step.volume > 0.5f); break;
                            default: Native::SetSoundWave(m_machine, *step.sound, step.name, step.wave);
                            }
                        Native::Listen(m_machine, m_engine, frames[f].ear);
                        voices.BeginFrame();
                        Native::UpdateSounds(m_machine, m_engine, frames[f].goes_on, frames[f].seconds);
                    }
                };
                const auto original = [&] {
                    uint32_t failed = 0;
                    const auto call = [&](uint32_t function, std::initializer_list<uint64_t> values, std::initializer_list<float> reals = {}) {
                        PPCContext& ctx = NewContext();
                        PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6 };
                        PPCRegister* const real[] = { &ctx.f1, &ctx.f2 };
                        size_t n = 0;
                        for (const uint64_t value : values)
                            registers[n++]->u64 = value;
                        n = 0;
                        for (const float value : reals)
                            real[n++]->f64 = value;
                        if (!failed)
                            failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        return ctx.r3.u32;
                    };
                    const auto seconds = [](uint32_t at, double value) {
                        const uint64_t bits = std::bit_cast<uint64_t>(value);
                        Write32(at, uint32_t(bits >> 32)), Write32(at + 4, uint32_t(bits));
                    };
                    theirs.table = Allocate(128), theirs.voices = Allocate(16 * 32), theirs.buffer = Allocate(96 * 9);
                    for (uint32_t i = 0; i < 32; i++)
                        Write32(theirs.table + 4 * i, 0x829F8478);
                    for (const auto& [slot, function] : { std::pair(32u, 0x829F7A40u), std::pair(76u, 0x829F7B60u), std::pair(80u, 0x829F8138u), std::pair(96u, 0x829F9B90u), std::pair(104u, 0x829F9CC8u) })
                        Write32(theirs.table + slot, function);
                    for (size_t i = 0; i < theirs.sources.size(); i++)
                    {
                        Write32(theirs.Voice(i), theirs.table), Write32(theirs.sources[i] + 176, 0), Write32(theirs.sources[i] + 180, 0);
                        if (const uint32_t wave = Read32(theirs.sources[i] + 8))
                        {
                            const uint32_t channels = Read32(Read32(wave) + 112), buffer = theirs.buffer + 96 * channels;
                            Write32(theirs.sources[i] + 56, theirs.Voice(i)), Write32(theirs.sources[i] + 88, buffer), Write32(buffer + 76, channels);
                        }
                    }
                    PutInOriginal(puts);
                    const uint32_t echo = Allocate(16), zone = Allocate(36), world = m_to_guest.at(m_live[m_program.Find(u"Engine.WorldInfo")].front());
                    (void)world;
                    g_voices = &theirs;
                    double now = clock;
                    for (size_t f = 0, s = 0; f < frames.size() && !failed; f++)
                    {
                        theirs.frame = f;
                        seconds(kClock, now += double(frames[f].seconds)), seconds(kSeconds, double(frames[f].seconds));
                        for (; s < steps.size() && steps[s].frame == f; s++)
                        {
                            const Step& step = steps[s];
                            const uint32_t sound = m_to_guest.at(step.sound);
                            switch (step.kind)
                            {
                            case kStart: call(0x8250BF20, { sound }); break;
                            case kHalt: call(0x8250C080, { sound }); break;
                            case kFadeIn: call(0x8250D048, { sound }, { step.seconds, step.volume }); break;
                            case kFadeOut: call(0x8250D0E8, { sound }, { step.seconds, step.volume }); break;
                            case kSilence: call(0x8250AD70, { device, step.volume > 0.5f }); break;
                            default: call(0x8250CF20, { sound, uint64_t(GuestIndex(m_world.Names().Text({ step.name.index, 0 }))) << 32 | uint32_t(step.name.number), m_to_guest.at(step.wave) });
                            }
                        }
                        const uint32_t ear = Read32(device + 192);
                        const auto put_vector = [](uint32_t at, const Vector& v) { Write32(at, std::bit_cast<uint32_t>(v.x)), Write32(at + 4, std::bit_cast<uint32_t>(v.y)), Write32(at + 8, std::bit_cast<uint32_t>(v.z)); };
                        put_vector(ear + 4, frames[f].ear.place), put_vector(ear + 16, frames[f].ear.up), put_vector(ear + 28, frames[f].ear.right), put_vector(ear + 40, frames[f].ear.front);
                        const uint32_t room = call(0x825FE2B0, { Read32(Read32(Read32(Read32(kWorld) + 80) + 60)), ear + 4, echo, zone }); // 82698D60: lwz r11,80(r11) / lwz r10,60(r11) / lwz r3,0(r10)
                        call(0x8250E770, { Read32(device + 572), echo }), call(0x82509C10, { device, room, zone });
                        for (size_t i = 0; i < theirs.sources.size(); i++)
                            if (theirs.comes[f][i])
                                Write32(theirs.sources[i] + 180, 1);
                        call(0x829F8E20, { device, frames[f].goes_on });
                    }
                    g_voices = nullptr;
                    if (!failed)
                        other = PlayerFrom(voices);
                    return failed;
                };
                std::string why;
                // What the original's device notes down in these is compared in words, and what it leaves in `Listener` is never read.
                m_unset_all = { u"Engine.AudioComponent.SoundNodeData", u"Engine.AudioComponent.WaveInstances", u"Engine.AudioComponent.SoundNodeOffsetMap", u"Engine.AudioComponent.Listener", u"Engine.AudioDevice.Listeners", u"Engine.AudioDevice.CurrentTick" };
                const int outcome = Both("what is heard", std::format("{} sounds for {} frames", used.size(), frames.size()), *used.front(), round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (ours.said != theirs.said)
                    {
                        size_t i = 0;
                        while (i < ours.said.size() && i < theirs.said.size() && ours.said[i] == theirs.said[i])
                            i++;
                        differ(std::format("what the voices are told, {} of {}", i, theirs.said.size()), i < theirs.said.size() ? theirs.said[i] : "nothing", i < ours.said.size() ? ours.said[i] : "nothing");
                    }
                    if (other)
                    {
                        const std::vector<std::string> a = PlayerInWords(*other), b = PlayerInWords(*player);
                        size_t shown = 0;
                        for (size_t i = 0, k = 0; (i < a.size() || k < b.size()) && shown < 6;)
                            if (k >= b.size() || (i < a.size() && a[i] < b[k]))
                                differ("remembered", a[i++], ""), shown++;
                            else if (i >= a.size() || b[k] < a[i])
                                differ("remembered", "", b[k++]), shown++;
                            else
                                i++, k++;
                    }
                });
                m_unset_all.clear();
                g_voices = nullptr, m_engine.sound_player = nullptr, m_engine.mixer = m_mixer;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            Report("what is heard", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
