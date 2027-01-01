#include "heard_sounds.h"
#include "aims.h"
#include "light_environments.h"
#include "particle_numbers.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sorting.h"
#include "sounds.h"
#include "value_lines.h"
#include "volumes.h"
#include "world_checks.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr double kUnheard = 0x1.a36e2eb1c432dp-14; // what is less important than this gets no voice
        constexpr float kForEver = 10000.0f;               // seconds

        enum Node { kWave, kAttenuation, kAmbient, kAmbientNonLoop, kRandom, kLooping, kDelay, kConcatenator, kMixer, kModulator, kContinuous, kParameter };
        Node KindOf(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            const int kind = KindAmong(m, state, node, { u"Engine.SoundNodeWave", u"Engine.SoundNodeAttenuation", u"Engine.SoundNodeAmbient", u"Engine.SoundNodeAmbientNonLoop", u"Engine.SoundNodeRandom",
                                                         u"Engine.SoundNodeLooping", u"Engine.SoundNodeDelay", u"Engine.SoundNodeConcatenator", u"Engine.SoundNodeMixer", u"Engine.SoundNodeModulator",
                                                         u"Engine.SoundNodeModulatorContinuous", u"Engine.SoundNodeWaveParam" });
            if (kind < 0)
                throw NotWritten("a sound made by " + PlainText(node.path));
            return Node(kind);
        }

        // Any number from `low` to `high`
        float Between(EngineState& state, float low, float high) { return MulAdd(NextFraction(state.light_seed), low - high, high); }

        const float* Numbers(const ScriptArray& list) { return reinterpret_cast<const float*>(list.data); }

        // 825FE2B0: how it echoes at a place, and how what is outside sounds there: a room's, or that of the level whose surroundings count
        struct Room
        {
            ScriptObject* volume = nullptr;
            std::optional<Members> echo, zone;
        };
        Room RoomAt(ScriptMachine& m, const EngineState& state, const Vector& place)
        {
            ScriptObject* const info = WorldInfo(state);
            if (!info)
                throw ScriptError("sounds without a level");
            for (ScriptObject* room = m.Use(Field<ScriptObject*>(m, *info, u"HighestPriorityReverbVolume")); room; room = m.Use(Field<ScriptObject*>(m, *room, u"NextLowerPriorityVolume")))
                if (Field<bool>(m, *room, u"bEnabled") && IsInVolume(m, state, *room, place))
                    return { room, Inside(m, *room, u"Settings"), Inside(m, *room, u"AmbientZoneSettings") };
            ScriptObject& around = SurroundingsOf(m, state);
            return { nullptr, Inside(m, around, u"DefaultReverbSettings"), Inside(m, around, u"DefaultAmbientZoneSettings") };
        }
        // The original has the numbers of its objects for this, and -1 for none
        int32_t NumberOf(SoundPlayer& player, const ScriptObject* room)
        {
            if (!room)
                return -1;
            const auto [it, is_new] = player.rooms.try_emplace(room, 0);
            return is_new ? it->second = ++player.last_room : it->second;
        }

        // 82517368, 82517430: whether there is a node of a kind among a cue's
        bool Has(ScriptMachine& m, ScriptObject* node, const char16_t* kind)
        {
            if (!node)
                return false;
            if (Is(m, *m.Use(node), kind))
                return true;
            const ScriptArray& below = Field<ScriptArray>(m, *node, u"ChildNodes");
            for (int32_t i = 0; i < below.count; i++)
                if (Has(m, At(below, i), kind))
                    return true;
            return false;
        }
        // Function 296 of the nodes
        float Lasts(ScriptMachine& m, EngineState& state, ScriptObject& node)
        {
            const Node kind = KindOf(m, state, *m.Use(&node));
            const ScriptArray& below = Field<ScriptArray>(m, node, u"ChildNodes");
            const auto first = [&] { return At(below, 0) ? Lasts(m, state, *At(below, 0)) : 0.0f; };
            switch (kind)
            {
            case kWave: return Field<float>(m, node, u"Duration");
            case kAmbient:
            case kAmbientNonLoop: return kForEver;                                                                               // 82504A00
            case kParameter: return 0.0f;                                                                                        // 8230E1F0
            case kLooping: return Field<bool>(m, node, u"bLoopIndefinitely") ? kForEver : (Field<float>(m, node, u"LoopCountMax") + 1.0f) * first(); // 82511C18
            case kDelay: return Field<float>(m, node, u"DelayMax") + first();                                                     // 82513CB8
            default:;
            }
            float most = 0.0f, all = 0.0f; // 8250F468, 82513EF8
            for (int32_t i = 0; i < below.count; i++)
                if (ScriptObject* const one = At(below, i))
                {
                    const float seconds = Lasts(m, state, *one);
                    most = seconds - most >= 0.0f ? seconds : most, all = seconds + all;
                }
            return kind == kConcatenator ? all : most;
        }

        // 825132C0: one of an ambient sound's files, the more often the more it weighs
        int32_t ChooseSlot(ScriptMachine& m, ScriptObject& node)
        {
            const ScriptArray& slots = Field<ScriptArray>(m, node, u"SoundSlots");
            if (slots.count == 0)
                return 0;
            const auto weight = [&](int32_t i) { return InList(m, node, u"SoundSlots", slots, i).Get<float>(u"Weight"); };
            float sums[3]{};
            int32_t i = 0;
            if (slots.count >= 2)
                for (; i < slots.count - 1; i += 2)
                    sums[0] = weight(i) + sums[0], sums[1] = weight(i + 1) + sums[1];
            if (i < slots.count)
                sums[2] = weight(i);
            const float all = sums[0] + sums[1] + sums[2], wanted = float(m.random.Next()) * all * 0x1.0002p-15f;
            float so_far = 0.0f;
            for (i = 0; i < slots.count; i++)
                if (so_far = weight(i) + so_far; so_far >= wanted)
                    return i;
            return slots.count - 1;
        }

        // What an ambient sound that comes again and again is to be the next time
        void ChooseNext(ScriptMachine& m, EngineState& state, ScriptObject& node, NodeMemory& memory, float now)
        {
            const auto real = [&](const char16_t* name) { return Field<float>(m, node, name); };
            memory.volume = Between(state, real(u"VolumeMin"), real(u"VolumeMax"));
            memory.pitch = Between(state, real(u"PitchMin"), real(u"PitchMax"));
            memory.wait = MulAdd(NextFraction(state.light_seed), real(u"DelayMin") - real(u"DelayMax"), now) + real(u"DelayMax");
            memory.index = ChooseSlot(m, node);
        }

        // Asks the nodes of one component. Function 304 of the nodes
        class Reader
        {
        public:
            Reader(ScriptMachine& m, EngineState& state, ScriptObject& sound, HeardSound& heard, const Ear& ear, std::vector<std::shared_ptr<HeardWave>>& list)
                : m(m), state(state), sound(sound), heard(heard), ear(ear), list(list), now_at(Field<float>(m, sound, u"PlaybackTime"))
            {
            }
            struct Now // what the nodes on the way down have made of it
            {
                float volume = 1, pitch = 1, treble = 1;
                bool placed = false, rounds = false;
                ScriptObject* tells = nullptr;
            } now;
            struct // and what holds for the whole component
            {
                float volume = 1, pitch = 1, treble = 1, centre = 0, radio = 0;
                Vector place{};
            } all;
            bool anything = false; // it is not over yet

            void Read(ScriptObject& node, const ScriptObject* above, int32_t which);

        private:
            void ReadBelow(ScriptObject& node) // 8250F020
            {
                const ScriptArray& below = Field<ScriptArray>(m, node, u"ChildNodes");
                for (int32_t i = 0; i < below.count; i++)
                    if (ScriptObject* const one = At(below, i))
                        Read(*one, &node, i);
            }
            void ReadWave(ScriptObject& wave, const ScriptObject* above, int32_t which);
            float Distance() const
            {
                const float x = ear.place.x - all.place.x, y = ear.place.y - all.place.y, z = ear.place.z - all.place.z;
                return std::sqrt(MulAdd(x, x, MulAdd(z, z, y * y)));
            }
            void Weaken(ScriptObject& node, float distance, uint8_t how);
            void FadeAway(ScriptObject& node, float distance, uint8_t how);

            ScriptMachine& m;
            EngineState& state;
            ScriptObject& sound;
            HeardSound& heard;
            const Ear& ear;
            std::vector<std::shared_ptr<HeardWave>>& list;
            const float now_at;
        };

        // 8250F4F0: how loud it still is so far away
        void Reader::FadeAway(ScriptObject& node, float distance, uint8_t how)
        {
            const float least = Field<float>(m, node, u"RadiusMin"), most = Field<float>(m, node, u"RadiusMax");
            if (!(distance > least))
                return;
            const auto steepness = [&] { return least == 0.0f ? 0.25f : -1.0f / float(Log(least / most)); };
            switch (how)
            {
            case 0: now.volume = (1.0f - (distance - least) / (most - least)) * now.volume; break;
            case 1:
            {
                const float by = steepness(), x = -(float(Log(distance / most)) * by);
                now.volume = (x - 1.0f >= 0.0f ? 1.0f : x) * now.volume;
                break;
            }
            case 2:
            {
                const float x = 0.02f / (distance / most) * (least == 0.0f ? 1.0f : most / least);
                now.volume = (x - 1.0f >= 0.0f ? 1.0f : x) * now.volume;
                break;
            }
            case 3:
            {
                const float by = steepness(), x = LessMul(float(Log(1.0f / (1.0f - distance / most))), by, 1.0f);
                now.volume = (x >= 0.0f ? x : 0.0f) * now.volume;
                break;
            }
            case 4: now.volume = float(Exp(double(float(Log(10.0))) * double((distance - least) / (most - least) * Field<float>(m, node, u"dBAttenuationAtMax") * 0.05f))) * now.volume; break;
            default:;
            }
        }

        // The middle part of 82511400, 82512860 and 82512D80
        void Reader::Weaken(ScriptObject& node, float distance, uint8_t how)
        {
            if (Field<bool>(m, node, u"bAttenuate"))
            {
                if (distance < Field<float>(m, node, u"RadiusMax"))
                    FadeAway(node, distance, how);
                else
                    now.volume = 0.0f;
            }
            if (Field<bool>(m, node, u"bAttenuateWithLPF"))
            {
                const float least = Field<float>(m, node, u"LPFRadiusMin"), most = Field<float>(m, node, u"LPFRadiusMax");
                if (!(distance < most))
                    now.treble = 0.0f;
                else if (distance > least)
                    now.treble = 1.0f - (distance - least) / (most - least);
            }
            now.placed |= Field<bool>(m, node, u"bSpatialize");
        }

        // 82510C78
        void Reader::ReadWave(ScriptObject& wave, const ScriptObject* above, int32_t which)
        {
            now.volume = Field<float>(m, wave, u"Volume") * now.volume;
            now.pitch = Field<float>(m, wave, u"Pitch") * now.pitch;
            const std::pair<const ScriptObject*, int32_t> by{ above, which };
            const auto it = std::ranges::find_if(heard.waves, [&](const auto& one) { return one->wave == &wave && one->by == by; });
            std::shared_ptr<HeardWave> one = it == heard.waves.end() ? nullptr : *it;
            if (!one)
            {
                one = heard.waves.emplace_back(std::make_shared<HeardWave>());
                one->sound = &sound, one->by = by;
                if (Field<ScriptArray>(m, wave, u"Subtitles").count > 0)
                    throw NotWritten("subtitles of a sound file");
            }
            if (one->ended)
                return;
            const auto flag = [&](const char16_t* name) { return Field<bool>(m, sound, name); };
            one->volume = now.volume, one->times = all.volume;
            one->always = flag(u"bAlwaysPlay");
            one->priority = all.radio + (one->always ? 1.0f : 0.0f) + now.volume;
            one->pitch = all.pitch * now.pitch, one->treble = all.treble * now.treble;
            one->centre = all.centre, one->radio = all.radio;
            one->stereo = Field<float>(m, sound, u"StereoBleed"), one->bass = Field<float>(m, sound, u"LFEBleed");
            one->equalised = flag(u"bEQFilterApplied"), one->interface = flag(u"bIsUISound"), one->music = flag(u"bIsMusic"), one->echoes = flag(u"bNoReverb"); // it says the opposite of its name
            one->place = all.place, one->placed = now.placed;
            one->started = true, one->told = false;
            one->wave = &wave, one->tells = now.tells;
            one->rounds = now.rounds ? HeardWave::Rounds::WhileTold : HeardWave::Rounds::One;
            if (one->priority > kUnheard)
                list.push_back(one);
            anything = true;
        }

        void Reader::Read(ScriptObject& node, const ScriptObject* above, int32_t which)
        {
            const Node kind = KindOf(m, state, *m.Use(&node));
            const auto real = [&](const char16_t* name) { return Field<float>(m, node, name); };
            switch (kind)
            {
            case kWave: return ReadWave(node, above, which);
            case kAttenuation: // 82511400
            {
                if (!Field<bool>(m, sound, u"bAllowSpatialization"))
                    now.placed = false;
                else
                {
                    const uint8_t how = Field<uint8_t>(m, node, u"DistanceAlgorithm");
                    switch (Field<uint8_t>(m, node, u"DistanceType"))
                    {
                    case 1: Weaken(node, std::fabs(all.place.z - ear.place.z), how); break;
                    case 2: Weaken(node, std::fabs(all.place.y - ear.place.y), how); break;
                    case 3: Weaken(node, std::fabs(all.place.x - ear.place.x), how); break;
                    default: Weaken(node, Distance(), how); break;
                    }
                }
                return ReadBelow(node);
            }
            case kMixer: // 8250F728
            {
                now.rounds = false;
                const ScriptArray& below = Field<ScriptArray>(m, node, u"ChildNodes");
                for (int32_t i = 0; i < below.count; i++)
                    if (ScriptObject* const one = At(below, i))
                    {
                        const Now before = now;
                        now.volume = Numbers(Field<ScriptArray>(m, node, u"InputVolume"))[i] * now.volume;
                        Read(*one, &node, i);
                        now = before;
                    }
                return;
            }
            case kParameter: // 82513450
            {
                const ScriptName name = Field<ScriptName>(m, node, u"WaveParameterName");
                const ScriptArray& given = Field<ScriptArray>(m, sound, u"InstanceParameters");
                for (int32_t i = 0; i < given.count && name != ScriptName{}; i++)
                    if (const Members one = InList(m, sound, u"InstanceParameters", given, i); one.Get<ScriptName>(u"ParamName") == name)
                    {
                        if (ScriptObject* const wave = one.Get<ScriptObject*>(u"WaveParam"))
                            return Read(*wave, &node, -1);
                        break;
                    }
                return ReadBelow(node);
            }
            case kContinuous: // 82512490
            {
                const float volume = NumberAt(m, state, Inside(m, node, u"VolumeModulation"), now_at, &sound), pitch = NumberAt(m, state, Inside(m, node, u"PitchModulation"), now_at, &sound);
                now.volume = volume * now.volume, now.pitch = pitch * now.pitch;
                return ReadBelow(node);
            }
            default:;
            }

            NodeMemory& memory = heard.nodes[&node];
            const bool begins = std::exchange(memory.begins, false);
            switch (kind)
            {
            case kModulator: // 82512258
                if (begins)
                {
                    memory.volume = Between(state, real(u"VolumeMin"), real(u"VolumeMax"));
                    memory.pitch = Between(state, real(u"PitchMin"), real(u"PitchMax"));
                }
                now.volume = memory.volume * now.volume, now.pitch = memory.pitch * now.pitch;
                return ReadBelow(node);
            case kDelay: // 82513B60
                now.rounds = false;
                if (begins)
                    memory.wait = Between(state, real(u"DelayMin"), real(u"DelayMax")), memory.since = now_at;
                if (now_at - memory.since < memory.wait)
                {
                    anything = true;
                    return;
                }
                return ReadBelow(node);
            case kLooping: // 82511788
                if (begins)
                    memory.count = WholeNumber(Between(state, real(u"LoopCountMin"), real(u"LoopCountMax"))), memory.ended = 0;
                if (Field<bool>(m, node, u"bLoopIndefinitely") || memory.count > 0)
                    now.tells = &node, now.rounds = true;
                return ReadBelow(node);
            case kConcatenator: // 82513FD8
            {
                if (begins)
                    memory.index = 0;
                const ScriptArray& below = Field<ScriptArray>(m, node, u"ChildNodes");
                const int32_t i = memory.index;
                if (i >= below.count)
                    return;
                now.rounds = false;
                if (i < below.count - 1)
                    now.tells = &node;
                if (ScriptObject* const one = At(below, i))
                {
                    const Now before = now;
                    now.volume = Numbers(Field<ScriptArray>(m, node, u"InputVolume"))[i] * now.volume;
                    Read(*one, &node, i);
                    now = before;
                }
                return;
            }
            case kRandom: // 825136B8
            {
                now.rounds = false;
                const bool all_first = Field<bool>(m, node, u"bRandomizeWithoutReplacement"); // none comes again before all have come
                const ScriptArray &weights = Field<ScriptArray>(m, node, u"Weights"), &below = Field<ScriptArray>(m, node, u"ChildNodes");
                ScriptArray& used = Field<ScriptArray>(m, node, u"HasBeenUsed");
                int32_t& many = Field<int32_t>(m, node, u"NumRandomUsed");
                const ObjectVariable& element = ElementOf(m, node, u"HasBeenUsed");
                const auto was_used = [&](int32_t i) -> bool& { return *reinterpret_cast<bool*>(used.data + size_t(i) * element.element_size); };
                if (all_first && used.count != weights.count) // 82513630
                    ResizeArray(element, used, weights.count);
                if (begins)
                {
                    memory.index = 0;
                    float sum = 0.0f;
                    for (int32_t i = 0; i < weights.count; i++)
                        if (!all_first || !was_used(i))
                            sum = Numbers(weights)[i] + sum;
                    float wanted = float(m.random.Next()) * sum * 0x1.0002p-15f;
                    for (int32_t i = 0; i < below.count && i < weights.count; i++)
                    {
                        const float weight = Numbers(weights)[i];
                        if (weight >= wanted && !(all_first && was_used(i)))
                        {
                            if (all_first)
                                was_used(i) = true, many++;
                            memory.index = i;
                            break;
                        }
                        wanted = wanted - weight;
                    }
                }
                if (all_first && used.count > 0 && many >= used.count)
                {
                    for (int32_t i = 0; i < used.count; i++)
                        was_used(i) = false;
                    was_used(memory.index) = true, many = 1;
                }
                if (memory.index < below.count)
                    if (ScriptObject* const one = At(below, memory.index))
                        Read(*one, &node, memory.index);
                return;
            }
            case kAmbient: // 82512860
            {
                if (begins)
                {
                    memory.volume = Between(state, real(u"VolumeMin"), real(u"VolumeMax"));
                    memory.pitch = Between(state, real(u"PitchMin"), real(u"PitchMax"));
                }
                Weaken(node, Distance(), Field<uint8_t>(m, node, u"DistanceModel"));
                now.volume = memory.volume * now.volume, now.pitch = now.pitch * memory.pitch;
                now.tells = &node;
                const ScriptArray& slots = Field<ScriptArray>(m, node, u"SoundSlots");
                for (int32_t i = 0; i < slots.count; i++)
                {
                    const Members slot = InList(m, node, u"SoundSlots", slots, i);
                    ScriptObject* const wave = slot.Get<ScriptObject*>(u"Wave");
                    if (!wave)
                        continue;
                    const float volume = now.volume, pitch = now.pitch;
                    const size_t before = list.size();
                    now.volume = slot.Get<float>(u"VolumeScale") * volume, now.pitch = slot.Get<float>(u"PitchScale") * pitch;
                    Read(*wave, &node, i);
                    for (size_t k = before; k < list.size(); k++)
                        list[k]->rounds = HeardWave::Rounds::Endless;
                    now.volume = volume, now.pitch = pitch;
                }
                return;
            }
            case kAmbientNonLoop: // 82512D80
            {
                if (begins)
                    ChooseNext(m, state, node, memory, now_at);
                Weaken(node, Distance(), Field<uint8_t>(m, node, u"DistanceModel"));
                now.volume = now.volume * memory.volume, now.pitch = now.pitch * memory.pitch;
                const ScriptArray& slots = Field<ScriptArray>(m, node, u"SoundSlots");
                const auto slot = [&] { return InList(m, node, u"SoundSlots", slots, memory.index); };
                if (memory.index < slots.count)
                    now.volume = slot().Get<float>(u"VolumeScale") * now.volume, now.pitch = slot().Get<float>(u"PitchScale") * now.pitch;
                now.tells = &node, anything = true;
                if (now_at < memory.wait || memory.index >= slots.count)
                    return;
                if (ScriptObject* const wave = slot().Get<ScriptObject*>(u"Wave"))
                    return Read(*wave, &node, memory.index);
                memory.wait = Between(state, real(u"DelayMin"), real(u"DelayMax")) + now_at;
                memory.index = ChooseSlot(m, node);
                return;
            }
            default:;
            }
        }

        // 82511970: a node that repeats hears that a sound file has ended. All that are below it must have; then they begin again, if it is not enough. Whether it is
        bool ComesRound(ScriptMachine& m, EngineState& state, HeardSound& heard, ScriptObject& node, const std::shared_ptr<HeardWave>& wave)
        {
            NodeMemory& memory = heard.nodes[&node];
            if (!Field<bool>(m, node, u"bLoopIndefinitely") && memory.count <= 0)
                return false;
            memory.ended++;
            heard.come_round.emplace_back(&node, wave);
            const std::vector<ScriptObject*> below = SoundNodesOf(m, node);
            for (const auto& one : heard.waves)
                if (one->started && !one->ended && std::ranges::find(below, one->wave) != below.end())
                    return false;
            memory.ended = 0, memory.count--;
            for (size_t i = 1; i < below.size(); i++)
                if (const auto it = heard.nodes.find(below[i]); it != heard.nodes.end())
                    it->second.begins = true;
            std::erase_if(heard.come_round, [&](const auto& one) { // 8250F218
                if (one.first != &node)
                    return false;
                one.second->started = one.second->ended = false;
                return true;
            });
            (void)state;
            return memory.count == 0;
        }

        // Function 284 of the nodes
        bool Tell(ScriptMachine& m, EngineState& state, const std::shared_ptr<HeardWave>& wave)
        {
            ScriptObject& node = *wave->tells;
            HeardSound& heard = state.sound_player->sounds[wave->sound];
            switch (KindOf(m, state, node))
            {
            case kLooping: return ComesRound(m, state, heard, node, wave);
            case kAmbient: wave->started = true, wave->ended = false; break; // 82512C80
            case kConcatenator: wave->started = true, wave->ended = false, heard.nodes[&node].index++; break; // 82513E60
            case kAmbientNonLoop: // 82513138
                wave->started = true, wave->ended = false;
                ChooseNext(m, state, node, heard.nodes[&node], Field<float>(m, *m.Use(wave->sound), u"PlaybackTime"));
                break;
            default:;
            }
            return false;
        }
        // The part that 8250B7C0 and 829FC098 have in common. Whether it is enough
        bool End(ScriptMachine& m, EngineState& state, const std::shared_ptr<HeardWave>& wave)
        {
            if (wave->told)
                return false;
            wave->ended = wave->told = true;
            return wave->tells && wave->sound && Tell(m, state, wave);
        }

        SoundPlayer& PlayerOf(EngineState& state) { return *state.sound_player; }

        // 829FBE28, 8250B7C0
        void StopVoice(ScriptMachine& m, EngineState& state, size_t i)
        {
            SoundPlayer& player = PlayerOf(state);
            SoundPlayer::Voice& voice = player.voices[i];
            const std::shared_ptr<HeardWave> wave = voice.wave;
            if (!wave)
                return;
            player.out.Stop(i);
            voice.plays = voice.waits = false;
            if (std::ranges::find(player.free, i) == player.free.end())
                player.free.push_back(i);
            End(m, state, wave);
            wave->begins_anew = false;
            voice.wave = nullptr;
        }

        // 829FC098: whether a voice has nothing more to say
        bool IsOver(ScriptMachine& m, EngineState& state, size_t i)
        {
            SoundPlayer& player = PlayerOf(state);
            SoundPlayer::Voice& voice = player.voices[i];
            if (voice.waits)
                return false;
            if (!voice.wave)
                return true;
            switch (player.out.How(i))
            {
            case Voices::Now::Ended: End(m, state, voice.wave); return true;
            case Voices::Now::CameRound:
                if (voice.wave->rounds == HeardWave::Rounds::WhileTold && End(m, state, voice.wave))
                    player.out.LastRound(i);
                break;
            case Voices::Now::Plays: break;
            }
            return false;
        }

        size_t VoiceOf(const SoundPlayer& player, const HeardWave* wave) { return size_t(std::ranges::find_if(player.voices, [&](const auto& one) { return one.wave.get() == wave; }) - player.voices.begin()); }

        bool IsOfInterface(ScriptMachine& m, const HeardWave* wave) { return wave && wave->sound && Field<bool>(m, *m.Use(wave->sound), u"bIsUISound"); }

        // 8250E988: the echo of a room goes over into that of the next
        void PassEcho(EngineState& state)
        {
            SoundPlayer& player = PlayerOf(state);
            const double start = player.echo_before.time, lasts = player.echo_aimed.time - start;
            const float by = lasts > 0.0 ? float((state.mixer.clock - start) / lasts) : 1.0f;
            if (!(by < 1.0f))
                player.echo_now = player.echo_aimed;
            else if (!(by > 0.0f))
                player.echo_now = player.echo_before;
            else // 8250E0D0
            {
                player.echo_now.time = state.mixer.clock;
                for (size_t i = 0; i < player.echo_now.settings.size(); i++)
                    player.echo_now.settings[i] = MulAdd(player.echo_before.settings[i], 1.0f - by, player.echo_aimed.settings[i] * by);
            }
        }

        // 82509B98: how far it is, from when the player went into another room to `end`
        float SinceRoom(ScriptMachine& m, const EngineState& state, const char16_t* end)
        {
            const double start = MomentOf(m, *state.audio, u"InteriorStartTime"), to = MomentOf(m, *state.audio, end), now = state.mixer.clock;
            return now < start ? 0.0f : !(now < to) ? 1.0f : float((now - start) / (to - start));
        }

        // 8250C408: what is in another room than the player sounds as if from there
        void MuffleBy(ScriptMachine& m, EngineState& state, ScriptObject& sound, Reader& reader)
        {
            SoundPlayer& player = PlayerOf(state);
            ScriptObject& device = *m.Use(state.audio);
            const auto real = [&](ScriptObject& of, const char16_t* name) -> float& { return Field<float>(m, of, name); };
            const Vector &last = Field<Vector>(m, sound, u"LastLocation"), &place = reader.all.place;
            const float x = place.x - last.x, y = place.y - last.y, z = place.z - last.z;
            const Members settings = Inside(m, sound, u"LastInteriorSettings");
            int32_t& room = Field<int32_t>(m, sound, u"LastReverbVolumeIndex");
            if (MulAdd(y, y, MulAdd(x, x, z * z)) > kUnheard)
            {
                const Room at = RoomAt(m, state, place);
                CopyValues(settings.Type(), settings.Data(), at.zone->Data());
                room = NumberOf(player, at.volume);
            }
            if (MomentOf(m, sound, u"LastUpdateTime") < MomentOf(m, device, u"InteriorStartTime"))
            {
                real(sound, u"SourceInteriorVolume") = real(sound, u"CurrentInteriorVolume");
                real(sound, u"SourceInteriorLPF") = real(sound, u"CurrentInteriorLPF");
                SetMoment(m, sound, u"LastUpdateTime", state.mixer.clock);
            }
            const auto passes = [&](const char16_t* current, const char16_t* source, const char16_t* by, std::optional<float> to, float& times) {
                const float part = real(device, by), from = real(sound, source);
                real(sound, current) = to ? MulAdd(1.0f - part, from, *to * part) : MulAdd(1.0f - part, from, part);
                times = times * real(sound, current);
            };
            std::optional<float> volume, treble;
            bool outside = false;
            if (Field<int32_t>(m, device, u"ListenerVolumeIndex") != room)
            {
                outside = settings.Get<bool>(u"bIsWorldInfo");
                const Members from = outside ? Inside(m, device, u"ListenerInteriorSettings") : settings;
                volume = from.Get<float>(outside ? u"ExteriorVolume" : +u"InteriorVolume"), treble = from.Get<float>(outside ? u"ExteriorLPF" : +u"InteriorLPF");
            }
            passes(u"CurrentInteriorVolume", u"SourceInteriorVolume", outside ? u"ExteriorVolumeInterp" : +u"InteriorVolumeInterp", volume, reader.all.volume);
            passes(u"CurrentInteriorLPF", u"SourceInteriorLPF", outside ? u"ExteriorLPFInterp" : +u"InteriorLPFInterp", treble, reader.all.treble);
        }

        // 8250D2F8: how loud Engine.AudioComponent.AdjustVolume makes it
        float Adjusted(ScriptMachine& m, ScriptObject& sound)
        {
            const float at = Field<float>(m, sound, u"PlaybackTime"), stop = Field<float>(m, sound, u"AdjustVolumeStopTime"), target = Field<float>(m, sound, u"AdjustVolumeTargetVolume");
            float& current = Field<float>(m, sound, u"CurrAdjustVolumeTargetVolume");
            if (at > stop)
                return current = target;
            const float start = Field<float>(m, sound, u"AdjustVolumeStartTime");
            const auto part = [&](float way) { const float p = (at - start) / (stop - start) * way; return p < 0.0f ? 0.0f : p < 1.0f ? p : 1.0f; };
            return target < current ? current - part(current - target) : target > current ? current + part(target - current) : current;
        }
    }

    float LengthOf(ScriptMachine& m, EngineState& state, ScriptObject& cue)
    {
        float& seconds = Field<float>(m, cue, u"Duration");
        ScriptObject* const first = m.Use(Field<ScriptObject*>(m, cue, u"FirstNode"));
        if (seconds == 0.0f && first && (!Has(m, first, u"Engine.SoundNodeWaveParam") || Has(m, first, u"Engine.SoundNodeWave")))
            seconds = Lasts(m, state, *first);
        return seconds;
    }

    void ReadSoundNodes(ScriptMachine& m, EngineState& state, ScriptObject& sound, float seconds, std::vector<std::shared_ptr<HeardWave>>& list)
    {
        SoundPlayer& player = PlayerOf(state);
        ScriptObject* const cue = m.Use(Field<ScriptObject*>(m, sound, u"SoundCue"));
        ScriptObject* const first = Field<ScriptObject*>(m, sound, u"CueFirstNode");
        if (!first || !cue)
            return;
        float& time = Field<float>(m, sound, u"PlaybackTime");
        time = seconds + time;
        if (ScriptObject* const info = WorldInfo(state); info && Field<ScriptArray>(m, *info, u"PortalVolumes").count > 0)
            throw NotWritten("sound through portals");
        if (Field<float>(m, sound, u"OcclusionCheckInterval") > 0.0f) // 8250C278
            throw NotWritten("sound behind walls");
        Reader reader(m, state, sound, player.sounds[&sound], player.ears.at(0), list);
        auto& all = reader.all;
        all.place = Field<Vector>(m, sound, Field<bool>(m, sound, u"bUseOwnerLocation") ? u"ComponentLocation" : +u"Location");
        const auto real = [&](ScriptObject& of, const char16_t* name) { return Field<float>(m, of, name); };
        all.volume = Adjusted(m, sound) * FadedOut(m, sound) * FadedIn(m, sound) * real(*cue, u"VolumeMultiplier") * real(*state.audio, u"TransientMasterVolume") * real(sound, u"VolumeMultiplier");
        all.pitch = real(*cue, u"PitchMultiplier") * real(sound, u"PitchMultiplier");
        all.treble = real(sound, u"HighFrequencyGainMultiplier");
        all.centre = real(sound, u"CurrentVoiceCenterChannelVolume"), all.radio = real(sound, u"CurrentVoiceRadioVolume");
        if (const auto it = state.mixer.now.find(Field<ScriptName>(m, *cue, u"SoundClass")); it != state.mixer.now.end())
        {
            const ClassSound& its = it->second;
            all.volume = all.volume * its.volume, all.pitch = its.pitch * all.pitch;
            Field<float>(m, sound, u"CurrentVoiceCenterChannelVolume") = all.centre = its.voice_centre;
            Field<float>(m, sound, u"CurrentVoiceRadioVolume") = all.radio = its.voice_radio * all.volume;
            Field<float>(m, sound, u"StereoBleed") = its.stereo, Field<float>(m, sound, u"LFEBleed") = its.bass;
            const auto flag = [&](const char16_t* name) -> bool& { return Field<bool>(m, sound, name); };
            flag(u"bEQFilterApplied") = its.effects, flag(u"bAlwaysPlay") = its.always, flag(u"bNoReverb") = its.reverb;
            flag(u"bIsUISound") |= its.interface, flag(u"bIsMusic") |= its.music;
            if (its.zone && flag(u"bAllowSpatialization"))
                MuffleBy(m, state, sound, reader);
        }
        if (const float stop = Field<float>(m, sound, u"FadeOutStopTime"); stop == -1.0f || !(time > stop))
            reader.Read(*first, nullptr, 0);
        Field<Vector>(m, sound, u"CurrentLocation") = all.place;
        Field<float>(m, sound, u"CurrentVolumeMultiplier") = all.volume, Field<float>(m, sound, u"CurrentPitchMultiplier") = all.pitch, Field<float>(m, sound, u"CurrentHighFrequencyGainMultiplier") = all.treble;
        Field<float>(m, sound, u"CurrentVolume") = reader.now.volume, Field<float>(m, sound, u"CurrentPitch") = reader.now.pitch, Field<float>(m, sound, u"CurrentHighFrequencyGain") = reader.now.treble;
        Field<int32_t>(m, sound, u"CurrentUseSpatialization") = reader.now.placed, Field<int32_t>(m, sound, u"CurrentNotifyOnLoop") = reader.now.rounds;
        Field<ScriptObject*>(m, sound, u"CurrentNotifyBufferFinishedHook") = reader.now.tells;
        Field<bool>(m, sound, u"bFinished") = !reader.anything;
        if (!reader.anything)
            HaltSound(m, state, sound);
        Field<Vector>(m, sound, u"LastLocation") = all.place;
    }

    VoiceSound SoundOf(ScriptMachine& m, const EngineState& state, const HeardWave& wave, bool echoes, bool radio)
    {
        const SoundPlayer& player = *state.sound_player;
        VoiceSound sound;
        sound.echoes = echoes, sound.radio = radio, sound.equalised = wave.equalised;
        const float loud = wave.times * wave.volume, volume = loud < 0.0f ? 0.0f : loud < 1.0f ? loud : 1.0f;
        sound.pitch = wave.pitch < 0.4f ? 0.4f : wave.pitch < 2.0f ? wave.pitch : 2.0f;
        const float treble = wave.treble < 0.126f ? 0.126f : wave.treble < 1.0f ? wave.treble : 1.0f;
        if (treble < 0.9999)
        {
            sound.cutoff = float(Sin(double(float(double(treble) * 0.39269908169872414)))) * 2.0f;
            sound.resonance = Field<float>(m, *state.audio, u"LowPassFilterResonance");
        }

        auto& to = sound.volumes; // 829FB0E8
        const int32_t channels = Field<int32_t>(m, *m.Use(wave.wave), u"NumChannels");
        if (channels == 1)
        {
            Vector at{};
            if (wave.placed) // as the player's ears have it: up, to the right, and to the back
            {
                const auto& ear = player.from_ear.m;
                const Vector& p = wave.place;
                const auto by = [&](int k) { return MulAdd(p.y, ear[1][k], MulAdd(p.z, ear[2][k], p.x * ear[0][k])) + ear[3][k]; };
                const float right = by(1), back = by(2), up = MulAdd(p.x, ear[0][0], MulAdd(p.z, ear[2][0], ear[1][0] * p.y)) + ear[3][0];
                const float square = MulAdd(up, up, MulAdd(back, back, right * right));
                if (square > 0x1.5798eep-27f)
                {
                    const float less = float(1.0 / std::sqrt(double(square)));
                    at = { less * up, right * less, back * less };
                }
            }
            const std::array<float, 5> speakers = Spread({ at.y, at.x, -at.z });
            constexpr std::array kThere{ VoiceSound::FrontLeft, VoiceSound::FrontRight, VoiceSound::Centre, VoiceSound::BackLeft, VoiceSound::BackRight };
            for (size_t i = 0; i < speakers.size(); i++)
                to[kThere[i]] = speakers[i] * volume;
            if (echoes)
                to[VoiceSound::ToEcho] = volume * 0.5f;
            float &left = to[VoiceSound::FrontLeft], &right = to[VoiceSound::FrontRight], &back_left = to[VoiceSound::BackLeft], &back_right = to[VoiceSound::BackRight], &centre = to[VoiceSound::Centre];
            if (Field<bool>(m, *state.audio, u"bHeadphonesOutput"))
            {
                const float mix = Field<float>(m, *state.audio, u"HeadphonesMixRatio"), rest = 1.0f - mix, a = (back_left + right) * mix, b = (back_right + left) * mix;
                left = MulAdd(rest, left, a), right = MulAdd(rest, right, b), back_left = MulAdd(rest, back_left, b), back_right = MulAdd(rest, back_right, a);
            }
            if (radio && volume < wave.radio)
            {
                to = {};
                to[VoiceSound::ToRadio] = wave.radio;
                return sound;
            }
            to[VoiceSound::Bass] = wave.bass * volume;
            for (float* const side : { &left, &right })
                if (centre > *side)
                    *side = (centre + *side) * 0.5f;
            const float voice = wave.centre * volume, least = voice < 0.0f ? 0.0f : voice < 1.0f ? voice : 1.0f;
            centre = centre - least >= 0.0f ? centre : least;
        }
        else if (channels == 2)
        {
            to[VoiceSound::FrontLeft] = to[VoiceSound::FrontRight] = volume;
            to[VoiceSound::BackLeft] = to[VoiceSound::BackRight] = wave.stereo * volume;
            to[VoiceSound::Bass] = wave.bass * volume * 0.5f;
            if (echoes)
                to[VoiceSound::ToEcho] = volume;
            if (radio && volume < wave.radio)
                to[VoiceSound::ToRadio] = wave.radio;
        }
        else
            throw NotWritten("a sound file with more than two channels");
        return sound;
    }

    std::array<float, 13> EchoOf(uint8_t kind) // -31884:-25816
    {
        constexpr std::array<std::array<float, 13>, 23> kEchoes{ {
                { 0, 1, 1, 0, 0, 1, 0.5f, 0, 0.02f, 0, 0.04f, 1, 0 },
                { 0, 0.6f, 1, 0.6666f, 0.2511f, 1.49f, 0.54f, 0.6531f, 0.007f, 0.3055f, 0.011f, 0.95f, 0 },
                { 0, 1, 1, 0.3333f, 0.7079f, 2.31f, 0.64f, 0.4411f, 0.012f, 0.9089f, 0.017f, 0.994f, 0 },
                { 0, 1, 1, 0.6666f, 0.5781f, 4.32f, 0.59f, 0.4032f, 0.02f, 0.717f, 0.03f, 0.96f, 0 },
                { 0, 1, 1, 0.3f, 0.5623f, 3.92f, 0.7f, 0.2427f, 0.02f, 0.9977f, 0.029f, 0.994f, 0 },
                { 0, 1, 1, 0.5333f, 0.95f, 2.91f, 1.3f, 0.5f, 0.015f, 0.7063f, 0.022f, 0.96f, 0 },
                { 0, 1, 1, 0.4f, 0.7079f, 1.49f, 0.59f, 0.2458f, 0.007f, 0.6019f, 0.011f, 0.994f, 0 },
                { 0, 1, 1, 0.5f, 0.7612f, 2.7f, 0.79f, 0.2472f, 0.013f, 0.6346f, 0.02f, 0.99f, 0 },
                { 0, 1, 1, 0.6333f, 0.7328f, 1.49f, 0.86f, 0.25f, 0.007f, 0.9954f, 0.011f, 0.97f, 0 },
                { 0, 1, 0.79f, 1, 0.0224f, 1.49f, 0.54f, 0.0525f, 0.162f, 0.4937f, 0.088f, 0.94f, 0 },
                { 0, 1, 0.5f, 1, 0.3981f, 1.49f, 0.67f, 0.073f, 0.007f, 0.0779f, 0.011f, 0.97f, 0 },
                { 0, 1, 0.27f, 1, 0.0562f, 1.49f, 0.21f, 0.0407f, 0.3f, 0.0984f, 0.1f, 0.96f, 0 },
                { 0, 1, 1, 1, 0.3162f, 1.49f, 0.83f, 0, 0.061f, 0.5623f, 0.025f, 0.96f, 0 },
                { 0, 1, 0.21f, 1, 0.1f, 1.49f, 0.5f, 0.0585f, 0.179f, 0.0553f, 0.1f, 1, 0 },
                { 0, 1, 1, 0.8f, 0.95f, 1.65f, 1.5f, 0.2082f, 0.008f, 0.2652f, 0.012f, 0.97f, 0 },
                { 0, 0.6f, 0.8f, 0.6666f, 0.3162f, 2.81f, 0.14f, 1.6387f, 0.014f, 0.4742f, 0.021f, 0.94f, 0 },
                { 0, 1, 1, 1, 0.01f, 1.49f, 0.1f, 0.5963f, 0.007f, 0.1412f, 0.011f, 1, 0 },
                { 0, 1, 1, 0.6666f, 0.5011f, 1.1f, 0.83f, 0.631f, 0.005f, 0.5623f, 0.01f, 0.994f, 0 },
                { 0, 1, 1, 0.6666f, 0.5011f, 1.3f, 0.83f, 0.3162f, 0.01f, 0.7943f, 0.02f, 0.994f, 0 },
                { 0, 1, 1, 1, 0.5011f, 1.5f, 0.83f, 0.1585f, 0.02f, 0.3162f, 0.04f, 0.994f, 0 },
                { 0, 1, 1, 0.8666f, 0.5011f, 1.8f, 0.7f, 0.2239f, 0.015f, 0.3981f, 0.03f, 0.994f, 0 },
                { 0, 1, 1, 1, 0.5011f, 1.8f, 0.7f, 0.1f, 0.03f, 0.1885f, 0.06f, 0.994f, 0 },
                { 0, 0.75f, 1, 0.6666f, 0.7943f, 1.3f, 0.9f, 1, 0.002f, 1, 0.01f, 1, 0 },
        } };
        return kind < kEchoes.size() ? kEchoes[kind] : throw ScriptError("an echo of an unknown kind");
    }

    std::array<float, 5> Spread(const Vector& to)
    {
        std::array<float, 5> speakers{};
        const float length = std::sqrt(MulAdd(to.z, to.z, to.x * to.x));
        if (!(length > 0x1p-23f))
        {
            speakers.fill(0.2f);
            return speakers;
        }
        constexpr float kAround = 0x1.921fb6p+2f, kBack = 0x1.921fb6p+1f;
        constexpr std::array kAngles{ -0x1.921fb6p-1f, 0x1.921fb6p-1f, 0.0f, -0x1.2d97c8p+1f, 0x1.2d97c8p+1f }; // to the right of the front
        const float angle = float(Atan2(to.x, to.z));
        float before = -4.0f, after = 4.0f; // the nearest speaker on each side
        size_t first = kAngles.size(), second = first;
        for (size_t i = 0; i < kAngles.size(); i++)
        {
            float way = angle - kAngles[i];
            way = way > kBack ? way - kAround : way < -kBack ? way + kAround : way;
            if (!(way > 0.0f) && way > before)
                first = i, before = way;
            else if (!(way < 0.0f) && way < after)
                second = i, after = way;
        }
        before = before < 0.0f ? -before : before, after = after < 0.0f ? -after : after;
        if (first == kAngles.size() || second == kAngles.size())
            first = second = 0;
        if (before < 0x1p-23f)
            speakers[first] = 1.0f;
        else if (after < 0x1p-23f)
            speakers[second] = 1.0f;
        else
        {
            const float share = float(Tan(before * 0x1.921fb6p+0f / (after + before))), part = 1.0f / (share + 1.0f);
            speakers[first] += part, speakers[second] = MulAdd(share, part, speakers[second]);
        }
        if (!(length > 0x1.8p-22f))
        {
            const float by = (length - 0x1p-23f) / 0x1.8p-22f;
            for (float& one : speakers)
                one = MulAdd(1.0f - by, 0.2f, one * by);
        }
        return speakers;
    }

    void StartVoicesAnew(EngineState& state, const ScriptObject& sound)
    {
        if (!state.sound_player)
            return;
        if (const auto it = state.sound_player->sounds.find(&sound); it != state.sound_player->sounds.end())
            for (const auto& wave : it->second.waves)
                wave->started = wave->begins_anew = true, wave->ended = false;
    }

    void StopVoicesOf(ScriptMachine& m, EngineState& state, ScriptObject& sound)
    {
        if (!state.sound_player)
            return;
        SoundPlayer& player = PlayerOf(state);
        const auto it = player.sounds.find(&sound);
        if (it == player.sounds.end())
            return;
        const std::vector<std::shared_ptr<HeardWave>> waves = it->second.waves;
        for (const auto& wave : waves)
            if (const size_t i = VoiceOf(player, wave.get()); i < player.voices.size())
                StopVoice(m, state, i);
        player.sounds.erase(&sound);
    }

    void PauseSounds(ScriptMachine& m, EngineState& state, bool goes_on)
    {
        bool& went_on = Field<bool>(m, *m.Use(state.audio), u"bGameWasTicking");
        if (went_on != goes_on)
        {
            SoundPlayer& player = PlayerOf(state);
            for (size_t i = 0; i < player.voices.size(); i++)
            {
                SoundPlayer::Voice& voice = player.voices[i];
                if (!voice.wave || IsOfInterface(m, voice.wave.get()))
                    continue;
                goes_on ? player.out.Play(i) : player.out.Pause(i);
                voice.waits = !goes_on, voice.plays |= goes_on;
            }
        }
        went_on = goes_on;
    }

    Ear EarsOf(ScriptMachine& m, EngineState& state, ScriptObject& controller, const Vector& from, const Rotator& turn)
    {
        const Matrix seen = Matrix::FromRotationAndOrigin(turn, from);
        const auto axis = [&](size_t i) { return Vector{ seen.m[i][0], seen.m[i][1], seen.m[i][2] }; };
        Ear ear{ from, axis(2), axis(1), axis(0) };
        if (!Is(m, controller, u"SHGame.SHPlayerController"))
            return ear;
        ScriptObject* const camera = As(m, m.Use(Field<ScriptObject*>(m, controller, u"PlayerCamera")), u"SHGame.SHPlayerCamera");
        if (!camera)
            return ear;
        ScriptObject* const mode = m.Use(Field<ScriptObject*>(m, *camera, u"ActiveCameraMode"));
        float distance = mode ? Field<float>(m, *mode, u"AudioListenerFixedDistance") : 0.0f;
        bool beside = true;
        if (ScriptObject* const cheats = As(m, m.Use(Field<ScriptObject*>(m, controller, u"CheatManager")), u"SHGame.SHCheatManager"))
        {
            if (const float other = Field<float>(m, *cheats, u"OverrideAudioListener"); other != 0.0f)
                distance = other;
            beside = Field<bool>(m, *cheats, u"bFixAudioListenerCentre");
        }
        ScriptObject* const person = m.Use(Inside(m, *camera, u"ViewTarget").Get<ScriptObject*>(u"Target"));
        if (!person || (person != m.Use(Field<ScriptObject*>(m, controller, u"Pawn")) && person != &controller))
            return ear;
        const Vector at = Field<Vector>(m, *person, u"Location");
        // 82BF8C20: not through a wall
        const auto go = [&](const Vector& to) {
            const Vector here = ear.place;
            const LineHit wall = WorldLine(m, state, nullptr, here, to, { 5, 5, 5 }, 0x2086);
            ear.place = wall.actor ? Vector{ (to.x - here.x) * wall.time + here.x, (to.y - here.y) * wall.time + here.y, (to.z - here.z) * wall.time + here.z } : to;
        };
        if (distance > 0.1f)
        {
            Vector way = ear.front;
            if (const float square = MulAdd(way.z, way.z, MulAdd(way.x, way.x, way.y * way.y)); square > 1.0e-8f) // 82343A08
            {
                const float by = float(1.0 / std::sqrt(double(square)));
                way = { way.x * by, way.y * by, way.z * by };
            }
            const Vector& p = ear.place;
            const Vector near_person = NearestOnWay(p, { way.x * 10000.0f + p.x, way.y * 10000.0f + p.y, way.z * 10000.0f + p.z }, at);
            go({ near_person.x - way.x * distance, near_person.y - way.y * distance, near_person.z - way.z * distance });
        }
        if (beside)
        {
            const Vector &p = ear.place, &r = ear.right;
            go(NearestOnWay({ r.x * 300.0f + p.x, r.y * 300.0f + p.y, r.z * 300.0f + p.z }, { p.x - r.x * 300.0f, p.y - r.y * 300.0f, p.z - r.z * 300.0f }, at));
        }
        return ear;
    }

    void StopSounds(ScriptMachine& m, EngineState& state, bool interface_too)
    {
        SoundPlayer& player = PlayerOf(state);
        for (size_t i = 0; i < player.voices.size(); i++)
        {
            const std::shared_ptr<HeardWave> wave = player.voices[i].wave;
            if (!interface_too && IsOfInterface(m, wave.get()))
                continue;
            if (wave && wave->sound)
                HaltSound(m, state, *wave->sound);
            StopVoice(m, state, i);
        }
    }

    std::optional<float> WhereInSound(EngineState& state, const ScriptObject& sound)
    {
        if (!state.sound_player)
            return std::nullopt;
        SoundPlayer& player = PlayerOf(state);
        for (size_t i = 0; i < player.voices.size(); i++)
            if (player.voices[i].wave && player.voices[i].wave->sound == &sound)
                return player.out.Seconds(i);
        return std::nullopt;
    }

    void Listen(ScriptMachine& m, EngineState& state, const Ear& ear)
    {
        SoundPlayer& player = PlayerOf(state);
        player.ears.at(0) = ear;
        const Room room = RoomAt(m, state, ear.place);

        const uint8_t kind = room.echo->Get<uint8_t>(u"ReverbType"); // 8250E770
        if (room.echo->Get<bool>(u"bApplyReverb") && kind != player.echo_kind)
        {
            player.echo_before = player.echo_now, player.echo_before.time = state.mixer.clock;
            player.echo_aimed.settings = EchoOf(kind);
            player.echo_aimed.time = double(room.echo->Get<float>(u"FadeTime")) + state.mixer.clock;
            player.echo_aimed.settings[Echo::Volume] = kind == 0 ? 0.0f : room.echo->Get<float>(u"Volume");
            player.echo_kind = kind;
        }

        ScriptObject& device = *m.Use(state.audio); // 82509C10
        const int32_t number = NumberOf(player, room.volume);
        if (int32_t& known = Field<int32_t>(m, device, u"ListenerVolumeIndex"); number != known)
        {
            const Members before = Inside(m, device, u"ListenerInteriorSettings");
            const Members& times = room.zone->Get<bool>(u"bIsWorldInfo") ? before : *room.zone;
            SetMoment(m, device, u"InteriorStartTime", state.mixer.clock);
            for (const auto& [end, lasts] : { std::pair{ u"InteriorEndTime", u"InteriorTime" }, { u"ExteriorEndTime", +u"ExteriorTime" }, { u"InteriorLPFEndTime", +u"InteriorLPFTime" }, { u"ExteriorLPFEndTime", +u"ExteriorLPFTime" } })
                SetMoment(m, device, end, double(times.Get<float>(lasts)) + state.mixer.clock);
            known = number;
            CopyValues(before.Type(), before.Data(), room.zone->Data());
        }
    }

    void UpdateSounds(ScriptMachine& m, EngineState& state, bool goes_on, float seconds)
    {
        SoundPlayer& player = PlayerOf(state);
        ScriptObject& device = *m.Use(state.audio);
        player.turn++;
        PauseSounds(m, state, goes_on);
        PassEcho(state), PassEqualiser(state.mixer);
        player.out.Tune(player.echo_now, state.mixer.eq_now);
        PassMixing(m, state);
        for (const auto& [by, end] : { std::pair{ u"InteriorVolumeInterp", u"InteriorEndTime" }, { u"ExteriorVolumeInterp", +u"ExteriorEndTime" }, { +u"InteriorLPFInterp", +u"InteriorLPFEndTime" }, { +u"ExteriorLPFInterp", +u"ExteriorLPFEndTime" } })
            Field<float>(m, device, by) = SinceRoom(m, state, end);
        for (size_t i = 0; i < player.voices.size(); i++)
            if (IsOver(m, state, i))
                StopVoice(m, state, i);

        // 8250A5C8
        std::vector<std::shared_ptr<HeardWave>> list;
        for (size_t i = state.sounds.size(); i-- > 0;)
        {
            if (i >= state.sounds.size()) // others ended with one of them
                continue;
            ScriptObject* const sound = m.Use(state.sounds[i]);
            if (!sound)
            {
                state.sounds.erase(state.sounds.begin() + ptrdiff_t(i));
                continue;
            }
            ScriptObject* const cue = m.Use(Field<ScriptObject*>(m, *sound, u"SoundCue"));
            const float lasts = cue ? LengthOf(m, state, *cue) : 0.0f;
            if (!cue || (lasts < kForEver && Field<float>(m, *sound, u"PlaybackTime") > lasts * 2.5f))
                HaltSound(m, state, *sound);
            else
                ReadSoundNodes(m, state, *sound, goes_on || Field<bool>(m, *sound, u"bIsUISound") ? seconds : 0.0f, list);
        }
        SortAsEngine(list, [](const auto& a, const auto& b) { return a->priority > b->priority ? 1 : -1; }); // 82517000: none are equal
        const ptrdiff_t many = ptrdiff_t(list.size()), most = Field<int32_t>(m, device, u"MaxChannels");
        ptrdiff_t first = std::max<ptrdiff_t>(many - most, 0);
        while (first < many && !(list[size_t(first)]->priority > kUnheard))
            first++;

        // 8250A868: what is not wanted any more, or was not loud enough for 60 frames
        for (ptrdiff_t k = first; k < many; k++)
            if (const size_t i = VoiceOf(player, list[size_t(k)].get()); i < player.voices.size())
            {
                player.voices[i].asked = player.turn;
                if (list[size_t(k)]->priority > kUnheard)
                    player.voices[i].heard = player.turn;
            }
        for (size_t i = 0; i < player.voices.size(); i++)
            if (const SoundPlayer::Voice& voice = player.voices[i]; voice.wave && (voice.asked != player.turn || voice.heard + 60 < player.turn || voice.wave->begins_anew))
                StopVoice(m, state, i);
        const auto goes_unheard = [&](HeardWave& wave) { wave.ended = wave.rounds != HeardWave::Rounds::Endless && !(wave.sound && Field<bool>(m, *m.Use(wave.sound), u"bShouldRemainActiveIfDropped")); };
        for (ptrdiff_t k = 0; k < first; k++)
            goes_unheard(*list[size_t(k)]);

        // 8250AA08
        for (ptrdiff_t k = first; k < many; k++)
        {
            const std::shared_ptr<HeardWave>& wave = list[size_t(k)];
            if (!goes_on && !IsOfInterface(m, wave.get()))
                continue;
            size_t i = VoiceOf(player, wave.get());
            if (i < player.voices.size())
            {
                const SoundPlayer::Voice& voice = player.voices[i];
                if (!voice.waits)
                    player.out.Change(i, SoundOf(m, state, *wave, voice.echoes, voice.radio));
                continue;
            }
            if (player.free.empty())
                throw ScriptError("more sounds than voices");
            i = player.free.back(), player.free.pop_back();
            SoundPlayer::Voice& voice = player.voices[i]; // 829FAF88
            const int32_t channels = Field<int32_t>(m, *m.Use(wave->wave), u"NumChannels");
            voice.echoes = wave->echoes && !wave->music && channels <= 2;
            voice.radio = !wave->music && channels > 0 && channels < 3 && wave->radio > 0.0f;
            if (player.out.Take(i, *wave, SoundOf(m, state, *wave, voice.echoes, voice.radio)))
            {
                voice.wave = wave, voice.plays = true, voice.waits = false;
                player.out.Play(i);
            }
            else
                goes_unheard(*wave), player.free.push_back(i);
        }

        // 829F8E20: where the ears are counts from the next frame on
        const Ear& ear = player.ears[0];
        const Vector &u = ear.up, &r = ear.right;
        player.from_ear = Matrix{ { { { u.x, u.y, u.z, 0 }, { r.x, r.y, r.z, 0 }, { MulSub(r.z, u.y, r.y * u.z), MulSub(r.x, u.z, u.x * r.z), MulSub(u.x, r.y, r.x * u.y), 0 }, { ear.place.x, ear.place.y, ear.place.z, 1 } } } }.Inverse();
    }
}
